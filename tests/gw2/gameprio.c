/* gw2 (jdrly/gw2-on-mac#453): WINE_HEAT_GAME_PRIO=1 raises the main thread's Mach
 * THREAD_PRECEDENCE_POLICY importance to 9 (Wine's HIGHEST, above ABOVE_NORMAL's 5) at start and
 * keeps it at least there across ThreadPriority, ThreadBasePriority and ThreadPriorityBoost
 * changes, from the thread itself or through a real handle, while leaving ABOVE_NORMAL workers at
 * 5 and never lowering a thread that asks for something higher. Unset, the main thread stays
 * untouched and heat-<pid>.log keeps its baseline format.
 *
 * GW2_TEST_GAMEPRIO must be set to on, off, nocount or smoke. With on, off or nocount,
 * GW2_TEST_THREADPRIO must name the built tests/gw2/native/threadprio helper so each phase reads
 * the kernel's pth_priority directly via proc_pidinfo without altering heat-<pid>.log when unset.
 * With on or off, WINE_HEAT_LOG must be set to an empty directory and contain exactly one
 * heat-<pid>.log. With smoke (matrix block 2), the program exercises the priority APIs and exits 0.
 *
 * Prints "gw2 test gameprio: passed" and exits 0, or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>

#define THREAD_PRIORITY_CLASS_INFO 2 /* ThreadPriority in enum _THREADINFOCLASS */

static const char *phase = "startup";

#define FAIL(...) do { \
        printf( "gw2 test gameprio: %s failed, line %d: ", phase, __LINE__ ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        fflush( stdout ); \
        exit( 1 ); \
    } while (0)

#define WORKER_FAIL(who, ...) do { \
        printf( "gw2 test gameprio: %s failed, line %d: ", (who), __LINE__ ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        fflush( stdout ); \
        exit( 1 ); \
    } while (0)

static LONG (WINAPI *p__wine_unix_spawnvp)( char * const argv[], int wait );
static char * (CDECL *pwine_get_unix_file_name)( const WCHAR *path );
static HRESULT (WINAPI *pSetThreadDescription)( HANDLE, const WCHAR * );
static LONG (WINAPI *pNtSetInformationThread)( HANDLE, ULONG, const void *, ULONG );

static BOOL env_is( const char *name, const char *want )
{
    char buf[64];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n > 0 && n < sizeof(buf) && !_stricmp( buf, want );
}

static void set_name( const char *who, const WCHAR *name )
{
    HRESULT hr;
    if (!pSetThreadDescription) WORKER_FAIL( who, "kernel32.dll has no SetThreadDescription" );
    if (FAILED( (hr = pSetThreadDescription( GetCurrentThread(), name )) ))
        WORKER_FAIL( who, "SetThreadDescription failed (%#lx)", (unsigned long)hr );
}

static char helper_path[MAX_PATH];
static WCHAR out_wpath[MAX_PATH];
static char *out_unix_path;

static void check_prios( int want_main, int want_worker, BOOL must_outrank )
{
    char *argv[] = { helper_path, out_unix_path, "gw2-gp-main", "gw2-gp-worker", "gw2-gp-normal", NULL };
    int raw_main = 0, raw_worker = 0, raw_normal = 0, mp, wp;
    LONG status;
    FILE *f;

    if ((status = p__wine_unix_spawnvp( argv, 1 )))
        FAIL( "threadprio exited with status %#lx", (unsigned long)status );
    if (!(f = _wfopen( out_wpath, L"r" )))
        FAIL( "cannot open threadprio output" );
    if (fscanf( f, "%d %d %d", &raw_main, &raw_worker, &raw_normal ) != 3)
    {
        fclose( f );
        FAIL( "malformed threadprio output" );
    }
    fclose( f );

    mp = raw_main - raw_normal;
    wp = raw_worker - raw_normal;
    printf( "gw2 test gameprio: %s: raw=(%d,%d,%d) imp=(main=%d,worker=%d)\n",
            phase, raw_main, raw_worker, raw_normal, mp, wp );
    if (wp != want_worker) FAIL( "worker imp %d, expected %d", wp, want_worker );
    if (mp != want_main) FAIL( "main imp %d, expected %d", mp, want_main );
    if (must_outrank && mp <= wp) FAIL( "main imp %d did not exceed worker imp %d", mp, wp );
}

static char log_text[1 << 18];

/* Exactly one heat-<pid>.log in dir (excluding heat-requests-*.log). Returns 1 once complete, 0 if none yet. */
static BOOL load_log( const char *dir )
{
    char path[MAX_PATH * 2], found_path[MAX_PATH * 2] = "";
    WIN32_FIND_DATAA fd;
    HANDLE find;
    int matches = 0;
    size_t len = 0;
    FILE *f;

    snprintf( path, sizeof(path), "Z:%s/heat-*.log", dir );
    if ((find = FindFirstFileA( path, &fd )) == INVALID_HANDLE_VALUE) return FALSE;
    do
    {
        if (!strncmp( fd.cFileName, "heat-requests-", 14 )) continue;
        matches++;
        if (matches == 1) snprintf( found_path, sizeof(found_path), "Z:%s/%s", dir, fd.cFileName );
    } while (FindNextFileA( find, &fd ));
    FindClose( find );

    if (!matches) return FALSE;
    if (matches > 1) FAIL( "expected 1 heat-*.log in %s, found %d", dir, matches );
    if (!(f = fopen( found_path, "r" ))) return FALSE;
    len = fread( log_text, 1, sizeof(log_text) - 1, f );
    fclose( f );
    log_text[len] = 0;
    return len > 0 && log_text[len - 1] == '\n' && strstr( log_text, "\ntotal " ) != NULL;
}

static void check_log( const char *dir, BOOL want_on )
{
    DWORD start = GetTickCount();
    const char *eol, *mode, *sec, *gp, *p;
    char head[512];
    size_t len;

    while (!load_log( dir ))
    {
        if (GetTickCount() - start > 15000) FAIL( "no complete heat-*.log in %s after 15 s", dir );
        Sleep( 50 );
    }

    eol = strchr( log_text, '\n' );
    if (strncmp( log_text, "heat pid ", 9 ) || !eol) FAIL( "missing heat header line" );
    len = (size_t)(eol - log_text);
    if (len >= sizeof(head)) len = sizeof(head) - 1;
    memcpy( head, log_text, len );
    head[len] = 0;
    printf( "gw2 test gameprio: %s\n", head );

    if (!(mode = strstr( head, " mode " )) || !(sec = strstr( mode, " seconds " )))
        FAIL( "header has no mode/seconds: %s", head );
    gp = strstr( mode, " game_prio" );
    if (want_on)
    {
        if (!gp || gp >= sec) FAIL( "mode lacks game_prio: %s", head );
        if (!strstr( sec, " game_prio 9" )) FAIL( "header lacks applied precedence (game_prio 9): %s", head );
    }
    else
    {
        if (gp) FAIL( "unexpected game_prio in header when unset: %s", head );
    }

    /* Row format stays baseline whether the switch is on or off. */
    for (p = strstr( log_text, "\nthread " ); p; p = strstr( p + 1, "\nthread " ))
    {
        const char *row_end = strchr( p + 1, '\n' );
        const char *bad = strstr( p + 1, " prio " );
        if (bad && (!row_end || bad < row_end))
            FAIL( "unexpected prio field in thread row" );
    }
}

static HANDLE normal_ready, worker_ready, cross_go, cross_done, race_go, race_done, stop_all;
static HANDLE main_handle, worker_handle;
static volatile LONG race_stop;

static DWORD WINAPI normal_proc( void *arg )
{
    set_name( "normal_worker", L"gw2-gp-normal" );
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL ))
        WORKER_FAIL( "normal_worker", "SetThreadPriority(NORMAL) failed (%lu)", GetLastError() );
    SetEvent( normal_ready );
    WaitForSingleObject( stop_all, INFINITE );
    return 0;
}

static DWORD WINAPI worker_proc( void *arg )
{
    set_name( "worker", L"gw2-gp-worker" );
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL ))
        WORKER_FAIL( "worker", "SetThreadPriority(ABOVE_NORMAL) failed (%lu)", GetLastError() );
    SetEvent( worker_ready );

    WaitForSingleObject( cross_go, INFINITE );
    if (!SetThreadPriority( main_handle, THREAD_PRIORITY_NORMAL ))
        WORKER_FAIL( "worker", "SetThreadPriority(main_handle, NORMAL) failed (%lu)", GetLastError() );
    SetEvent( cross_done );

    WaitForSingleObject( race_go, INFINITE );
    while (!InterlockedCompareExchange( &race_stop, 0, 0 ))
    {
        if (!SetThreadPriority( worker_handle, THREAD_PRIORITY_ABOVE_NORMAL ))
            WORKER_FAIL( "worker", "SetThreadPriority(worker_handle, ABOVE_NORMAL) failed (%lu)", GetLastError() );
    }
    SetEvent( race_done );

    WaitForSingleObject( stop_all, INFINITE );
    return 0;
}

int main( void )
{
    char mode_buf[32] = "", dir[MAX_PATH] = "";
    BOOL strict = FALSE, want_on = FALSE, check_heat_log = FALSE;
    DWORD mode_len, code, abs_prio;
    HANDLE normal_t, worker_t;
    LARGE_INTEGER q;
    int i;

    setvbuf( stdout, NULL, _IONBF, 0 );

    pSetThreadDescription = (void *)GetProcAddress( GetModuleHandleW( L"kernel32.dll" ), "SetThreadDescription" );
    pNtSetInformationThread = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "NtSetInformationThread" );
    if (!pNtSetInformationThread) FAIL( "ntdll.dll has no NtSetInformationThread" );

    mode_len = GetEnvironmentVariableA( "GW2_TEST_GAMEPRIO", mode_buf, sizeof(mode_buf) );
    if (!mode_len || mode_len >= sizeof(mode_buf))
        FAIL( "GW2_TEST_GAMEPRIO must be set to on, off, nocount or smoke" );
    if (!strcmp( mode_buf, "smoke" ))
    {
        strict = FALSE;
    }
    else
    {
        strict = TRUE;
        if (!strcmp( mode_buf, "on" ))
        {
            want_on = TRUE;
            check_heat_log = TRUE;
            if (!env_is( "WINE_HEAT_GAME_PRIO", "1" ) || !env_is( "WINE_HEAT_COUNT", "1" ) ||
                !env_is( "WINE_HEAT_EXE", "gameprio.exe" ))
                FAIL( "GW2_TEST_GAMEPRIO=on requires WINE_HEAT_GAME_PRIO=1, WINE_HEAT_COUNT=1, WINE_HEAT_EXE=gameprio.exe" );
        }
        else if (!strcmp( mode_buf, "off" ))
        {
            want_on = FALSE;
            check_heat_log = TRUE;
            if (GetEnvironmentVariableA( "WINE_HEAT_GAME_PRIO", NULL, 0 ) != 0 ||
                !env_is( "WINE_HEAT_COUNT", "1" ) || !env_is( "WINE_HEAT_EXE", "gameprio.exe" ))
                FAIL( "GW2_TEST_GAMEPRIO=off requires WINE_HEAT_GAME_PRIO unset, WINE_HEAT_COUNT=1, WINE_HEAT_EXE=gameprio.exe" );
        }
        else if (!strcmp( mode_buf, "nocount" ))
        {
            want_on = TRUE;
            check_heat_log = FALSE;
            if (!env_is( "WINE_HEAT_GAME_PRIO", "1" ) || GetEnvironmentVariableA( "WINE_HEAT_COUNT", NULL, 0 ) != 0 ||
                !env_is( "WINE_HEAT_EXE", "gameprio.exe" ))
                FAIL( "GW2_TEST_GAMEPRIO=nocount requires WINE_HEAT_GAME_PRIO=1, WINE_HEAT_COUNT unset, WINE_HEAT_EXE=gameprio.exe" );
        }
        else
        {
            FAIL( "unknown GW2_TEST_GAMEPRIO=%s", mode_buf );
        }

        if (!GetEnvironmentVariableA( "GW2_TEST_THREADPRIO", helper_path, sizeof(helper_path) ))
            FAIL( "GW2_TEST_THREADPRIO isn't set" );
        if (check_heat_log && !GetEnvironmentVariableA( "WINE_HEAT_LOG", dir, sizeof(dir) ))
            FAIL( "WINE_HEAT_LOG isn't set" );

        if (!(p__wine_unix_spawnvp = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "__wine_unix_spawnvp" )))
            FAIL( "ntdll.dll has no __wine_unix_spawnvp" );
        if (!(pwine_get_unix_file_name = (void *)GetProcAddress( GetModuleHandleA( "kernel32.dll" ), "wine_get_unix_file_name" )))
            FAIL( "kernel32.dll has no wine_get_unix_file_name" );
        DWORD tn = GetTempPathW( MAX_PATH - 40, out_wpath );
        if (!tn || tn >= MAX_PATH - 40)
            FAIL( "GetTempPathW failed (%lu)", GetLastError() );
        swprintf( out_wpath + tn, 40, L"gw2-gameprio-%lu.txt", GetCurrentProcessId() );
        DeleteFileW( out_wpath );
        if (!(out_unix_path = pwine_get_unix_file_name( out_wpath )))
            FAIL( "wine_get_unix_file_name failed" );
    }

    set_name( "main", L"gw2-gp-main" );

    if (!(normal_ready = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(worker_ready = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(cross_go = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(cross_done = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(race_go = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(race_done = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(stop_all = CreateEventW( NULL, TRUE, FALSE, NULL )))
        FAIL( "CreateEventW failed (%lu)", GetLastError() );

    if (!DuplicateHandle( GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &main_handle,
                          THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, 0 ))
        FAIL( "DuplicateHandle(main) failed (%lu)", GetLastError() );

    QueryPerformanceCounter( &q );
    if (!(normal_t = CreateThread( NULL, 0, normal_proc, NULL, 0, NULL )) ||
        !(worker_t = CreateThread( NULL, 0, worker_proc, NULL, 0, NULL )))
        FAIL( "CreateThread failed (%lu)", GetLastError() );

    if (!DuplicateHandle( GetCurrentProcess(), worker_t, GetCurrentProcess(), &worker_handle,
                          THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, 0 ))
        FAIL( "DuplicateHandle(worker) failed (%lu)", GetLastError() );

    if (WaitForSingleObject( normal_ready, 30000 ) != WAIT_OBJECT_0 ||
        WaitForSingleObject( worker_ready, 30000 ) != WAIT_OBJECT_0)
        FAIL( "workers didn't become ready" );

    /* 1. Startup: before any SetThreadPriority call on the main thread */
    phase = "startup";
    if (strict) check_prios( want_on ? 9 : 0, 5, want_on );

    /* Unreadable input buffer must fault before locking heat_game_prio_mutex */
    phase = "invalid_buffer";
    if (pNtSetInformationThread( GetCurrentThread(), 3 /* ThreadBasePriority */, NULL, sizeof(DWORD) ) != (LONG)0xc0000005)
        FAIL( "NtSetInformationThread(NULL) did not return STATUS_ACCESS_VIOLATION" );

    /* 2. ThreadBasePriority: NORMAL (first thread + boost -> 5) */
    phase = "set_normal";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL ))
        FAIL( "SetThreadPriority(NORMAL) failed (%lu)", GetLastError() );
    if (GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_NORMAL)
        FAIL( "GetThreadPriority != NORMAL (%d)", GetThreadPriority( GetCurrentThread() ) );
    if (strict) check_prios( want_on ? 9 : 5, 5, want_on );

    /* 3. Direct NtSetInformationThread(ThreadPriority): 8 (with boost -> 5) and 7 (with boost -> 0) */
    phase = "direct_thread_priority_8";
    abs_prio = 8;
    if (pNtSetInformationThread( GetCurrentThread(), THREAD_PRIORITY_CLASS_INFO, &abs_prio, sizeof(abs_prio) ))
        FAIL( "NtSetInformationThread(ThreadPriority=8) failed" );
    if (strict) check_prios( want_on ? 9 : 5, 5, want_on );

    phase = "direct_thread_priority_7";
    abs_prio = 7;
    if (pNtSetInformationThread( GetCurrentThread(), THREAD_PRIORITY_CLASS_INFO, &abs_prio, sizeof(abs_prio) ))
        FAIL( "NtSetInformationThread(ThreadPriority=7) failed" );
    if (strict) check_prios( want_on ? 9 : 0, 5, want_on );

    /* 4. ThreadBasePriority: HIGHEST (first thread + boost -> 14): never downgrade */
    phase = "set_highest";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_HIGHEST ))
        FAIL( "SetThreadPriority(HIGHEST) failed (%lu)", GetLastError() );
    if (GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_HIGHEST)
        FAIL( "GetThreadPriority != HIGHEST (%d)", GetThreadPriority( GetCurrentThread() ) );
    if (strict) check_prios( 14, 5, TRUE );

    /* 5. ThreadBasePriority: BELOW_NORMAL (first thread + boost -> 0) */
    phase = "set_below_normal";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL ))
        FAIL( "SetThreadPriority(BELOW_NORMAL) failed (%lu)", GetLastError() );
    if (GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_BELOW_NORMAL)
        FAIL( "GetThreadPriority != BELOW_NORMAL (%d)", GetThreadPriority( GetCurrentThread() ) );
    if (strict) check_prios( want_on ? 9 : 0, 5, want_on );

    /* 6. ThreadPriorityBoost: disable boost at NORMAL (wineserver -> 0) */
    phase = "disable_boost";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL ))
        FAIL( "SetThreadPriority(NORMAL) before boost failed (%lu)", GetLastError() );
    if (!SetThreadPriorityBoost( GetCurrentThread(), TRUE ))
        FAIL( "SetThreadPriorityBoost(TRUE) failed (%lu)", GetLastError() );
    if (strict) check_prios( want_on ? 9 : 0, 5, want_on );
    if (!SetThreadPriorityBoost( GetCurrentThread(), FALSE ))
        FAIL( "SetThreadPriorityBoost(FALSE) failed (%lu)", GetLastError() );

    /* 7. Cross-thread SetThreadPriority(main_handle, NORMAL) via real handle */
    phase = "cross_thread_normal";
    SetEvent( cross_go );
    if (WaitForSingleObject( cross_done, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't finish cross-thread SetThreadPriority" );
    if (strict) check_prios( want_on ? 9 : 5, 5, want_on );

    /* 8. Concurrent real-handle setters must not clobber main thread's HIGHEST back to 9 */
    phase = "concurrent_setters";
    SetEvent( race_go );
    for (i = 0; i < 50; i++)
    {
        if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL ))
            FAIL( "race SetThreadPriority(NORMAL) failed (%lu)", GetLastError() );
        if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_HIGHEST ))
            FAIL( "race SetThreadPriority(HIGHEST) failed (%lu)", GetLastError() );
        if (strict && (i % 10) == 9) check_prios( 14, 5, TRUE );
    }
    InterlockedExchange( &race_stop, 1 );
    if (WaitForSingleObject( race_done, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't finish race" );
    if (strict) check_prios( 14, 5, TRUE );

    /* 9. Verify heat-<pid>.log startup header and untouched row format when counting */
    phase = "heat_log";
    if (check_heat_log) check_log( dir, want_on );

    phase = "teardown";
    SetEvent( stop_all );
    if (WaitForSingleObject( worker_t, 30000 ) != WAIT_OBJECT_0 ||
        WaitForSingleObject( normal_t, 30000 ) != WAIT_OBJECT_0)
        FAIL( "workers didn't exit" );
    if (!GetExitCodeThread( worker_t, &code ) || code)
        FAIL( "worker exited with %lu", code );
    if (!GetExitCodeThread( normal_t, &code ) || code)
        FAIL( "normal_worker exited with %lu", code );

    if (strict) DeleteFileW( out_wpath );
    CloseHandle( worker_t );
    CloseHandle( normal_t );
    CloseHandle( worker_handle );
    CloseHandle( main_handle );
    CloseHandle( normal_ready );
    CloseHandle( worker_ready );
    CloseHandle( cross_go );
    CloseHandle( cross_done );
    CloseHandle( race_go );
    CloseHandle( race_done );
    CloseHandle( stop_all );
    printf( "gw2 test gameprio: passed\n" );
    return 0;
}
