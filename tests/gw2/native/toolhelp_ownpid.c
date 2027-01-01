/* gw2 (docs/gw2/adr/0045): CreateToolhelp32Snapshot's module list (dlls/kernel32/toolhelp.c) over a
 * made-up process, built natively for x86_64 and run without Wine. The Windows calls toolhelp.c makes are
 * here, and they count handles and allocations and can fail one. Allocations are malloc's, so
 * AddressSanitizer sees a write past one. It needs no Mac, and Lint runs it on Linux.
 *
 *   toolhelp_ownpid [<case>...]     own-pid, remote, wow64, out-of-memory, or all four
 *
 * Prints "gw2 test toolhelp_ownpid: passed" and exits 0, or names each check that failed and exits 1. */
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

/* Wine's own code isn't held to -Wextra */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include <ntstatus.h>
#include <windef.h>
#include <winbase.h>

#define OWN_PID 0x120

/* winbase.h's own read the thread's TEB, which Linux doesn't have */
static DWORD last_error;
#define GetCurrentProcessId() OWN_PID
#define GetProcessHeap() ((HANDLE)0x3000)
#define GetLastError() last_error
#define SetLastError(error) ((void)(last_error = (error)))
#include "../../../dlls/kernel32/toolhelp.c"
#pragma GCC diagnostic pop

#define REMOTE_PID 0x240
#define PROCESS_HANDLE ((HANDLE)0x1000)
#define SECTION_HANDLE ((HANDLE)0x2000)
#define MODULES 150
#define COUNT(array) (sizeof(array) / sizeof((array)[0]))
#define BOTH (TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32)

static int failed;

#define CHECK(ok, ...) do { \
        if (!(ok)) \
        { \
            printf( "gw2 test toolhelp_ownpid: line %d: ", __LINE__ ); \
            printf( __VA_ARGS__ ); \
            printf( "\n" ); \
            failed++; \
        } \
    } while (0)

/* ---- the process whose modules are listed. 32-bit code points at it too, so it is below 4 GB */

static struct
{
    PEB peb;
    PEB_LDR_DATA ldr;
    LDR_DATA_TABLE_ENTRY entry[MODULES];
    PEB32 peb32;
    PEB_LDR_DATA32 ldr32;
    LDR_DATA_TABLE_ENTRY32 entry32[MODULES];
    WCHAR names[2 * MODULES][2][MAX_PATH];
} *target;

static const WCHAR system32_dir[] = L"C:\\windows\\system32", syswow64_dir[] = L"C:\\windows\\syswow64";

static unsigned int length( const WCHAR *str )
{
    unsigned int len = 0;

    while (str[len]) len++;
    return len;
}

static BOOL equal( const WCHAR *a, const WCHAR *b )
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

static void print_name( WCHAR *dst, const char *format, ... )
{
    char buffer[MAX_PATH];
    unsigned int i;
    va_list args;

    va_start( args, format );
    vsnprintf( buffer, sizeof(buffer), format, args );
    va_end( args );
    for (i = 0; (dst[i] = buffer[i]); i++) ;
}

static void make_target( unsigned int count, unsigned int count32 )
{
    unsigned int i;

    memset( target, 0, sizeof(*target) );
    target->peb.LdrData = &target->ldr;
    target->ldr.InLoadOrderModuleList.Flink = count ? &target->entry[0].InLoadOrderLinks : &target->ldr.InLoadOrderModuleList;
    for (i = 0; i < count; i++)
    {
        LDR_DATA_TABLE_ENTRY *entry = &target->entry[i];
        WCHAR (*name)[MAX_PATH] = target->names[i];

        print_name( name[0], "mod%u.dll", i );
        print_name( name[1], "C:\\windows\\system32\\mod%u.dll", i );
        entry->InLoadOrderLinks.Flink = i + 1 < count ? &entry[1].InLoadOrderLinks : &target->ldr.InLoadOrderModuleList;
        entry->DllBase = (void *)(ULONG_PTR)(0x10000 * (i + 1));
        entry->BaseDllName.Buffer = name[0];
        entry->BaseDllName.Length = length( name[0] ) * sizeof(WCHAR);
        entry->FullDllName.Buffer = name[1];
        entry->FullDllName.Length = length( name[1] ) * sizeof(WCHAR);
    }

    target->peb32.LdrData = PtrToUlong( &target->ldr32 );
    target->ldr32.InLoadOrderModuleList.Flink =
        PtrToUlong( count32 ? &target->entry32[0].InLoadOrderLinks : &target->ldr32.InLoadOrderModuleList );
    for (i = 0; i < count32; i++)
    {
        LDR_DATA_TABLE_ENTRY32 *entry = &target->entry32[i];
        WCHAR (*name)[MAX_PATH] = target->names[MODULES + i];

        print_name( name[0], "wow%u.dll", i );
        print_name( name[1], i % 2 ? "C:\\game\\wow%u.dll" : "C:\\Windows\\System32\\wow%u.dll", i );
        entry->InLoadOrderLinks.Flink =
            PtrToUlong( i + 1 < count32 ? &entry[1].InLoadOrderLinks : &target->ldr32.InLoadOrderModuleList );
        entry->DllBase = 0x10000 * (i + 1);
        entry->BaseDllName.Buffer = PtrToUlong( name[0] );
        entry->BaseDllName.Length = length( name[0] ) * sizeof(WCHAR);
        entry->FullDllName.Buffer = PtrToUlong( name[1] );
        entry->FullDllName.Length = length( name[1] ) * sizeof(WCHAR);
    }
}

/* ---- the calls toolhelp.c makes */

static struct
{
    BOOL caller_wow64, target_wow64;
    /* what fails: these calls, or the nth of these, counted from 1 */
    BOOL open_fails, wow64_fails, query_fails;
    unsigned int read_fails, alloc_fails, array_fails;
    /* what was called */
    unsigned int opens, closes, pseudo_closes, reads, pseudo_reads, allocs, reallocs, arrays;
    int live;
    char *section;
} fake;

static void reset(void)
{
    memset( &fake, 0, sizeof(fake) );
    last_error = 0;
}

ULONG WINAPI RtlNtStatusToDosError( NTSTATUS status ) { return status ? ERROR_ACCESS_DENIED : 0; }

HANDLE WINAPI OpenProcess( DWORD access, BOOL inherit, DWORD pid )
{
    (void)access, (void)inherit;
    CHECK( pid == REMOTE_PID || pid == OWN_PID, "OpenProcess of %#x", (unsigned int)pid );
    if (fake.open_fails)
    {
        last_error = ERROR_ACCESS_DENIED;
        return 0;
    }
    fake.opens++;
    return PROCESS_HANDLE;
}

BOOL WINAPI CloseHandle( HANDLE handle )
{
    if (handle == GetCurrentProcess()) fake.pseudo_closes++;
    else if (handle == PROCESS_HANDLE) fake.closes++;
    else if (handle == SECTION_HANDLE)
    {
        free( fake.section );
        fake.section = NULL;
    }
    else CHECK( FALSE, "CloseHandle of %p", handle );
    return TRUE;
}

/* an own or an open handle */
static void check_handle( HANDLE process )
{
    CHECK( process == GetCurrentProcess() || (process == PROCESS_HANDLE && fake.opens == fake.closes + 1),
           "a call with the handle %p, which isn't open", process );
}

BOOL WINAPI IsWow64Process( HANDLE process, BOOL *wow64 )
{
    check_handle( process );
    if (process == GetCurrentProcess()) *wow64 = fake.caller_wow64;
    else if (fake.wow64_fails) return FALSE;
    else *wow64 = fake.target_wow64;
    return TRUE;
}

NTSTATUS WINAPI NtQueryInformationProcess( HANDLE process, PROCESSINFOCLASS class, void *info, ULONG size, ULONG *ret )
{
    (void)size, (void)ret;
    check_handle( process );
    if (fake.query_fails) return STATUS_ACCESS_DENIED;
    if (class == ProcessWow64Information) *(PEB32 **)info = &target->peb32;
    else ((PROCESS_BASIC_INFORMATION *)info)->PebBaseAddress = &target->peb;
    return STATUS_SUCCESS;
}

BOOL WINAPI ReadProcessMemory( HANDLE process, const void *addr, void *buffer, SIZE_T size, SIZE_T *ret )
{
    (void)ret;
    check_handle( process );
    if (process == GetCurrentProcess()) fake.pseudo_reads++;
    if (++fake.reads == fake.read_fails) return FALSE;
    CHECK( (char *)addr >= (char *)target && (char *)addr + size <= (char *)(target + 1), "a read of %p", addr );
    memcpy( buffer, addr, size );
    return TRUE;
}

/* the array of modules is the only allocation in whole entries. No name here is that long */
static BOOL alloc_fails( SIZE_T size )
{
    BOOL array = size && !(size % sizeof(LDR_DATA_TABLE_ENTRY));

    return ++fake.allocs == fake.alloc_fails || (array && ++fake.arrays == fake.array_fails);
}

void * WINAPI HeapAlloc( HANDLE heap, DWORD flags, SIZE_T size )
{
    void *ptr;

    (void)heap;
    if (alloc_fails( size )) return NULL;
    if (!(ptr = malloc( size ))) exit( 2 );
    memset( ptr, flags & HEAP_ZERO_MEMORY ? 0 : 0xa5, size );
    fake.live++;
    return ptr;
}

BOOL WINAPI HeapFree( HANDLE heap, DWORD flags, void *ptr )
{
    (void)heap, (void)flags;
    if (ptr) fake.live--;
    free( ptr );
    return TRUE;
}

/* always moves the block, and a failed one leaves it */
void * WINAPI HeapReAlloc( HANDLE heap, DWORD flags, void *ptr, SIZE_T size )
{
    SIZE_T old = malloc_usable_size( ptr );
    void *ret;

    fake.reallocs++;
    if (!(ret = HeapAlloc( heap, flags, size ))) return NULL;
    memcpy( ret, ptr, min( old, size ) );
    HeapFree( heap, 0, ptr );
    return ret;
}

UINT WINAPI GetSystemDirectoryW( WCHAR *path, UINT count )
{
    (void)count;
    memcpy( path, system32_dir, sizeof(system32_dir) );
    return ARRAY_SIZE(system32_dir) - 1;
}

UINT WINAPI GetSystemWow64DirectoryW( WCHAR *path, UINT count )
{
    (void)count;
    memcpy( path, syswow64_dir, sizeof(syswow64_dir) );
    return ARRAY_SIZE(syswow64_dir) - 1;
}

static WCHAR lower( WCHAR c ) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

INT WINAPI CompareStringW( LCID lcid, DWORD flags, const WCHAR *a, INT len_a, const WCHAR *b, INT len_b )
{
    (void)lcid, (void)flags;
    CHECK( len_a == len_b, "CompareStringW of %d and %d", len_a, len_b );
    while (len_a--) if (lower( *a++ ) != lower( *b++ )) return CSTR_LESS_THAN;
    return CSTR_EQUAL;
}

void WINAPI RtlCopyUnicodeString( UNICODE_STRING *dst, const UNICODE_STRING *src )
{
    dst->Length = min( src->Length, dst->MaximumLength );
    memcpy( dst->Buffer, src->Buffer, dst->Length );
}

HANDLE WINAPI CreateFileMappingW( HANDLE file, SECURITY_ATTRIBUTES *sa, DWORD protect, DWORD high, DWORD low, const WCHAR *name )
{
    (void)file, (void)sa, (void)protect, (void)high, (void)name;
    CHECK( !fake.section, "a second section" );
    if (!(fake.section = calloc( 1, low + 4 ))) exit( 2 );
    return SECTION_HANDLE;
}

/* 4 bytes in, since Wine puts the entries 36 bytes into a snapshot and they hold pointers */
void * WINAPI MapViewOfFile( HANDLE section, DWORD access, DWORD high, DWORD low, SIZE_T size )
{
    (void)access, (void)high, (void)low, (void)size;
    CHECK( section == SECTION_HANDLE && fake.section, "a view of %p", section );
    return fake.section + 4;
}

BOOL WINAPI UnmapViewOfFile( const void *view ) { (void)view; return TRUE; }

/* only for snapshots of processes and threads, and for the ANSI calls */
NTSTATUS WINAPI NtQuerySystemInformation( SYSTEM_INFORMATION_CLASS class, void *info, ULONG size, ULONG *ret )
{
    (void)class, (void)info, (void)size, (void)ret;
    return STATUS_NOT_IMPLEMENTED;
}

INT WINAPI WideCharToMultiByte( UINT cp, DWORD flags, const WCHAR *src, INT srclen, char *dst, INT dstlen,
                                const char *def, BOOL *used )
{
    (void)cp, (void)flags, (void)src, (void)srclen, (void)dst, (void)dstlen, (void)def, (void)used;
    return 0;
}

/* ---- the checks */

/* a snapshot of <pid>, closed again. Returns the number of its modules, or -1 when there is none, and the
 * last ones in <last> and <first> */
static int snapshot( DWORD pid, MODULEENTRY32W *first, MODULEENTRY32W *last )
{
    MODULEENTRY32W entry = { .dwSize = sizeof(entry) };
    HANDLE handle = CreateToolhelp32Snapshot( BOTH, pid );
    BOOL more;
    int count = 0;

    CHECK( !fake.pseudo_closes, "the handle of our own process was closed" );
    CHECK( fake.opens == fake.closes, "%u handles opened, %u closed", fake.opens, fake.closes );
    CHECK( !fake.live, "%d allocations left", fake.live );
    if (handle == INVALID_HANDLE_VALUE) return -1;
    for (more = Module32FirstW( handle, &entry ); more; more = Module32NextW( handle, &entry ))
    {
        CHECK( entry.th32ProcessID == (pid ? pid : OWN_PID), "a module of process %#x", (unsigned int)entry.th32ProcessID );
        if (!count++ && first) *first = entry;
        if (last) *last = entry;
    }
    CloseHandle( handle );
    return count;
}

static void own_pid(void)
{
    static const DWORD pids[] = {0, OWN_PID};
    MODULEENTRY32W first, last;
    unsigned int i;
    int count;

    make_target( MODULES, 0 );
    for (i = 0; i < COUNT(pids); i++)
    {
        reset();
        count = snapshot( pids[i], &first, &last );
        CHECK( count == MODULES, "pid %#x: %d modules, not %d", (unsigned int)pids[i], count, MODULES );
        CHECK( !fake.opens, "pid %#x: %u OpenProcess calls", (unsigned int)pids[i], fake.opens );
        CHECK( fake.reads && fake.pseudo_reads == fake.reads, "pid %#x: %u of %u reads are wineserver calls",
               (unsigned int)pids[i], fake.reads - fake.pseudo_reads, fake.reads );
        CHECK( fake.reallocs <= 4, "pid %#x: %u reallocations for %d modules", (unsigned int)pids[i], fake.reallocs, MODULES );
        if (count != MODULES) continue;
        CHECK( equal( first.szModule, L"mod0.dll" ) && equal( last.szModule, L"mod149.dll" ), "the wrong names" );
        CHECK( equal( last.szExePath, L"C:\\windows\\system32\\mod149.dll" ), "the wrong path" );
        CHECK( last.modBaseAddr == (BYTE *)(0x10000 * MODULES), "the wrong address" );
    }
}

static void remote(void)
{
    unsigned int n;
    int count;

    make_target( MODULES, 0 );
    reset();
    count = snapshot( REMOTE_PID, NULL, NULL );
    CHECK( count == MODULES && fake.opens == 1 && !fake.pseudo_reads, "%d modules, %u handles", count, fake.opens );

    reset();
    fake.open_fails = TRUE;
    CHECK( snapshot( REMOTE_PID, NULL, NULL ) == -1 && last_error == ERROR_ACCESS_DENIED, "no handle, but a snapshot" );
    reset();
    fake.wow64_fails = TRUE;
    CHECK( snapshot( REMOTE_PID, NULL, NULL ) == -1 && fake.opens == 1, "IsWow64Process failed, but a snapshot" );
    reset();
    fake.caller_wow64 = TRUE;
    CHECK( snapshot( REMOTE_PID, NULL, NULL ) == -1 && last_error == ERROR_PARTIAL_COPY, "64-bit modules for a 32-bit caller" );
    reset();
    fake.query_fails = TRUE;
    snapshot( REMOTE_PID, NULL, NULL );
    CHECK( fake.opens == 1, "%u handles", fake.opens );

    /* each read in turn, in the 64-bit list and the 32-bit one */
    make_target( 3, 3 );
    for (n = 1; n < 100; n++)
    {
        reset();
        fake.target_wow64 = TRUE;
        fake.read_fails = n;
        snapshot( REMOTE_PID, NULL, NULL );
        if (fake.reads < n) break;
    }
    CHECK( n > 20 && n < 100, "%u reads for 6 modules", n - 1 );
}

static void wow64(void)
{
    MODULEENTRY32W first, last;
    int count;

    make_target( 1, 3 );
    reset();
    fake.target_wow64 = TRUE;
    count = snapshot( REMOTE_PID, &first, &last );
    CHECK( count == 4, "%d modules, not 4", count );
    CHECK( equal( last.szExePath, L"C:\\windows\\syswow64\\wow2.dll" ), "a 32-bit module's path isn't in syswow64" );

    /* a path that is the folder's own leaves no room for the NUL but the allocation's */
    make_target( 1, 1 );
    memcpy( target->names[MODULES][1], system32_dir, sizeof(system32_dir) );
    target->entry32[0].FullDllName.Length = sizeof(system32_dir) - sizeof(WCHAR);
    reset();
    fake.target_wow64 = TRUE;
    count = snapshot( REMOTE_PID, &first, &last );
    CHECK( count == 2 && equal( last.szExePath, syswow64_dir ), "the folder itself, %d modules", count );

    /* an "old" WoW64 process has no 64-bit list, and its main module comes twice */
    make_target( 0, 3 );
    target->peb.LdrData = NULL;
    reset();
    fake.target_wow64 = TRUE;
    count = snapshot( REMOTE_PID, &first, &last );
    CHECK( count == 4 && equal( first.szModule, L"wow0.dll" ), "old WoW64: %d modules", count );
}

/* fails each allocation of a snapshot in turn */
static void fail_allocations( const char *what, DWORD pid, BOOL target_wow64 )
{
    unsigned int n;
    int count;

    for (n = 1; n < 2000; n++)
    {
        reset();
        fake.target_wow64 = target_wow64;
        fake.alloc_fails = n;
        snapshot( pid, NULL, NULL );
        if (fake.allocs < n) break;
    }
    CHECK( n > 5 && n < 2000, "%s: %u allocations", what, n - 1 );
    for (n = 1; n < 100; n++)
    {
        reset();
        fake.target_wow64 = target_wow64;
        fake.array_fails = n;
        count = snapshot( pid, NULL, NULL );
        if (fake.arrays < n) break;
        CHECK( count == -1 && last_error == ERROR_NOT_ENOUGH_MEMORY, "%s: no memory for the array's size %u, but %d modules",
               what, n, count );
    }
    CHECK( n > 1 && n < 100, "%s: the array had %u sizes", what, n - 1 );
}

static void out_of_memory(void)
{
    make_target( MODULES, 0 );
    fail_allocations( "own process", OWN_PID, FALSE );
    fail_allocations( "remote process", REMOTE_PID, FALSE );
    make_target( 10, MODULES );
    fail_allocations( "WoW64 process", REMOTE_PID, TRUE );
    make_target( 0, 10 );
    target->peb.LdrData = NULL;
    fail_allocations( "old WoW64 process", REMOTE_PID, TRUE );
}

int main( int argc, char **argv )
{
    static const struct { const char *name; void (*func)(void); } cases[] =
    {
        {"own-pid", own_pid}, {"remote", remote}, {"wow64", wow64}, {"out-of-memory", out_of_memory},
    };
    unsigned int i, ran = 0;
    int j, before;

    setvbuf( stdout, NULL, _IONBF, 0 );
    target = mmap( NULL, sizeof(*target), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0 );
    if (target == MAP_FAILED) return 2;
    for (i = 0; i < COUNT(cases); i++)
    {
        for (j = 1; j < argc && strcmp( argv[j], cases[i].name ); j++) ;
        if (argc > 1 && j == argc) continue;
        before = failed;
        cases[i].func();
        if (failed == before) printf( "ok    %s\n", cases[i].name );
        ran++;
    }
    if (failed || ran != (argc > 1 ? (unsigned int)argc - 1 : COUNT(cases))) return 1;
    printf( "gw2 test toolhelp_ownpid: passed\n" );
    return 0;
}
