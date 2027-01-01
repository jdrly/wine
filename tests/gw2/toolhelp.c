/* gw2 (docs/gw2/adr/0045): CreateToolhelp32Snapshot's module list, of our own process and of another one.
 * My kernel32.dll reads our own process directly. The engine's opens a handle to it even then, and with a
 * handle each read is a wineserver call. SWTOR makes such a list every two seconds or so.
 *
 * The checks, in order:
 * 1. The list for pid 0, for our own pid and for a child's has the program, kernel32.dll and ntdll.dll, our
 *    own with their addresses. For our own pid it prints how long a snapshot takes.
 * 2. Our own pid works after the process let nobody open it any more, which only a call without a handle can.
 *
 * Prints "gw2 test toolhelp: passed" and exits 0, or names what failed and exits 1. Under the engine's
 * kernel32.dll only the last check fails. */
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <windows.h>
#include <tlhelp32.h>

#define FAIL(...) do { \
        printf( "gw2 test toolhelp: failed: " ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        exit( 1 ); \
    } while (0)

static HANDLE child;

/* a test that ended early leaves no process */
static void end_child(void)
{
    if (!child) return;
    TerminateProcess( child, 0 );
    WaitForSingleObject( child, 10000 );
}

static int check_modules( const char *what, DWORD pid, BOOL own )
{
    static const WCHAR *const names[] = {L"toolhelp.exe", L"kernel32.dll", L"ntdll.dll"};
    HANDLE snapshot = CreateToolhelp32Snapshot( TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid );
    MODULEENTRY32W entry = { .dwSize = sizeof(entry) };
    BOOL found[3] = {0}, more;
    int i, count = 0;

    if (snapshot == INVALID_HANDLE_VALUE) FAIL( "%s: no snapshot, error %lu", what, GetLastError() );
    for (more = Module32FirstW( snapshot, &entry ); more; more = Module32NextW( snapshot, &entry ))
    {
        count++;
        if (entry.th32ProcessID != (pid ? pid : GetCurrentProcessId()))
            FAIL( "%s: a module of process %lu", what, entry.th32ProcessID );
        for (i = 0; i < 3; i++)
        {
            if (_wcsicmp( entry.szModule, names[i] )) continue;
            if (own && entry.hModule != GetModuleHandleW( i ? names[i] : NULL ))
                FAIL( "%s: %ls is at %p", what, names[i], entry.hModule );
            found[i] = TRUE;
        }
    }
    CloseHandle( snapshot );
    for (i = 0; i < 3; i++) if (!found[i]) FAIL( "%s: no %ls in %d modules", what, names[i], count );
    return count;
}

int main( int argc, char **argv )
{
    static const WCHAR ready_name[] = L"gw2_toolhelp_ready";
    SID_IDENTIFIER_AUTHORITY world = {SECURITY_WORLD_SID_AUTHORITY};
    STARTUPINFOW si = { .cb = sizeof(si) };
    PROCESS_INFORMATION pi;
    SECURITY_DESCRIPTOR sd;
    LARGE_INTEGER freq, start, end;
    WCHAR path[MAX_PATH], command[] = L"toolhelp.exe child";
    BYTE acl[256];
    HANDLE ready, process;
    PSID everyone;
    int i, count;

    setvbuf( stdout, NULL, _IONBF, 0 );
    if (!(ready = CreateEventW( NULL, TRUE, FALSE, ready_name ))) FAIL( "CreateEvent, error %lu", GetLastError() );
    if (argc > 1 && !strcmp( argv[1], "child" ))
    {
        SetEvent( ready );
        Sleep( 60000 );
        return 0;
    }

    /* 1 */
    check_modules( "pid 0", 0, TRUE );
    check_modules( "our own pid", GetCurrentProcessId(), TRUE );
    QueryPerformanceFrequency( &freq );
    QueryPerformanceCounter( &start );
    for (i = 0; i < 100; i++) CloseHandle( CreateToolhelp32Snapshot( TH32CS_SNAPMODULE, GetCurrentProcessId() ) );
    QueryPerformanceCounter( &end );
    count = check_modules( "our own pid again", GetCurrentProcessId(), TRUE );
    printf( "gw2 test toolhelp: our own pid: %d modules, %.0f us a snapshot\n", count,
            (end.QuadPart - start.QuadPart) * 1e4 / freq.QuadPart );

    GetModuleFileNameW( NULL, path, MAX_PATH );
    if (!CreateProcessW( path, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi ))
        FAIL( "CreateProcess, error %lu", GetLastError() );
    child = pi.hProcess;
    atexit( end_child );
    if (WaitForSingleObject( ready, 30000 )) FAIL( "the child didn't start" );
    check_modules( "a child", pi.dwProcessId, FALSE );

    /* 2 */
    if (!AllocateAndInitializeSid( &world, 1, SECURITY_WORLD_RID, 0, 0, 0, 0, 0, 0, 0, &everyone ) ||
        !InitializeAcl( (ACL *)acl, sizeof(acl), ACL_REVISION ) ||
        !AddAccessAllowedAce( (ACL *)acl, ACL_REVISION, SYNCHRONIZE, everyone ) ||
        !InitializeSecurityDescriptor( &sd, SECURITY_DESCRIPTOR_REVISION ) ||
        !SetSecurityDescriptorDacl( &sd, TRUE, (ACL *)acl, FALSE ) ||
        !SetKernelObjectSecurity( GetCurrentProcess(), DACL_SECURITY_INFORMATION, &sd ))
        FAIL( "the process's security, error %lu", GetLastError() );
    if ((process = OpenProcess( PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, GetCurrentProcessId() )))
        FAIL( "the process can still be opened, so check 2 shows nothing" );
    check_modules( "our own pid, which nobody may open", GetCurrentProcessId(), TRUE );

    printf( "gw2 test toolhelp: passed\n" );
    return 0;
}
