/* gw2 (jdrly/gw2-on-mac#513): I release all launchers together so their children
 * send their Mach ports to the same wineserver at the same time. */
#include <stdio.h>
#include <windows.h>

#define LAUNCHERS 12

static HANDLE start;
static WCHAR image[MAX_PATH];

static DWORD WINAPI launch( void *arg )
{
    STARTUPINFOW si = { .cb = sizeof(si) };
    PROCESS_INFORMATION pi;
    WCHAR command[] = L"startup.exe child";
    DWORD code;

    if (WaitForSingleObject( start, 30000 ) != WAIT_OBJECT_0) return 1;
    if (!CreateProcessW( image, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi ))
    {
        printf( "gw2 test startup: CreateProcess failed, error %lu\n", GetLastError() );
        return 1;
    }
    CloseHandle( pi.hThread );
    if (WaitForSingleObject( pi.hProcess, 30000 ) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess( pi.hProcess, &code ) || code)
    {
        printf( "gw2 test startup: child %lu did not exit cleanly\n", pi.dwProcessId );
        CloseHandle( pi.hProcess );
        return 1;
    }
    CloseHandle( pi.hProcess );
    return 0;
}

int main( int argc, char **argv )
{
    HANDLE threads[LAUNCHERS];
    DWORD code, len;
    int i;

    if (argc > 1) return 0;
    len = GetModuleFileNameW( NULL, image, MAX_PATH );
    if (!len || len == MAX_PATH) return 1;
    if (!(start = CreateEventW( NULL, TRUE, FALSE, NULL ))) return 1;
    for (i = 0; i < LAUNCHERS; i++)
        if (!(threads[i] = CreateThread( NULL, 0, launch, NULL, 0, NULL ))) return 1;
    if (!SetEvent( start )) return 1;
    if (WaitForMultipleObjects( LAUNCHERS, threads, TRUE, 45000 ) != WAIT_OBJECT_0) return 1;
    for (i = 0; i < LAUNCHERS; i++)
    {
        if (!GetExitCodeThread( threads[i], &code ) || code) return 1;
        CloseHandle( threads[i] );
    }
    CloseHandle( start );
    printf( "gw2 test startup: %d children exited cleanly\n", LAUNCHERS );
    printf( "gw2 test startup: passed\n" );
    return 0;
}
