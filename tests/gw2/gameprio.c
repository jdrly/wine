/* gw2 (jdrly/gw2-on-mac#453): WINE_HEAT_GAME_PRIO=1 raises the main thread's Mach
 * THREAD_PRECEDENCE_POLICY importance to 9 (Wine's HIGHEST, above ABOVE_NORMAL's 5) at start and
 * keeps it at least there across in-process ThreadPriority, ThreadBasePriority and
 * ThreadPriorityBoost changes, from the thread itself or through a real handle, while leaving
 * ABOVE_NORMAL workers at 5 and never lowering a thread that asks for something higher. Unset,
 * the main thread stays untouched.
 *
 * GW2_TEST_GAMEPRIO must be set to on, off, count_only, nocount or smoke. With on or off
 * (WINE_HEAT_COUNT=1,prio), WINE_HEAT_LOG must be set to an empty directory containing exactly one
 * heat-<pid>.log, whose per-thread prio field reads Mach THREAD_PRECEDENCE_POLICY importance
 * directly via thread_policy_get() (unaffected by the runner's task priority cap, which clamps
 * proc_pidinfo's pth_priority to 20). With count_only (WINE_HEAT_COUNT=1, WINE_HEAT_GAME_PRIO
 * unset), the test verifies ordinary counting has no game_prio header or prio row fields. With
 * nocount or smoke, the program exercises all priority APIs and exits 0.
 *
 * Prints "gw2 test gameprio: passed" and exits 0, or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

static LONG (WINAPI *pNtSetInformationThread)( HANDLE, ULONG, const void *, ULONG );

static BOOL env_is( const char *name, const char *want )
{
    char buf[64];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n > 0 && n < sizeof(buf) && !_stricmp( buf, want );
}

static char log_text[1 << 18];

/* Exactly one heat-<pid>.log in dir (excluding heat-requests-*.log). Returns header seconds, or -1 if none yet. */
static double load_log( const char *dir )
{
    char path[MAX_PATH * 2], found_path[MAX_PATH * 2] = "";
    const char *p;
    WIN32_FIND_DATAA fd;
    HANDLE find;
    int matches = 0;
    size_t len = 0;
    FILE *f;

    snprintf( path, sizeof(path), "Z:%s/heat-*.log", dir );
    if ((find = FindFirstFileA( path, &fd )) == INVALID_HANDLE_VALUE) return -1;
    do
    {
        if (!strncmp( fd.cFileName, "heat-requests-", 14 )) continue;
        matches++;
        if (matches == 1) snprintf( found_path, sizeof(found_path), "Z:%s/%s", dir, fd.cFileName );
    } while (FindNextFileA( find, &fd ));
    FindClose( find );

    if (!matches) return -1;
    if (matches > 1) FAIL( "expected 1 heat-*.log in %s, found %d", dir, matches );
    if (!(f = fopen( found_path, "r" ))) return -1;
    len = fread( log_text, 1, sizeof(log_text) - 1, f );
    fclose( f );
    log_text[len] = 0;
    if (!len || log_text[len - 1] != '\n') return -1;
    return (p = strstr( log_text, " seconds " )) && strstr( log_text, "\ntotal " ) ? atof( p + 9 ) : -1;
}

/* Wait for two new dumps after an action so the last one is guaranteed to have started its
 * thread_policy_get() reads strictly after the action finished. */
static void wait_fresh_dump( const char *dir )
{
    double t1, t2, t3;
    DWORD start = GetTickCount();

    while ((t1 = load_log( dir )) < 0)
    {
        if (GetTickCount() - start > 15000) FAIL( "no counters in %s after 15 s", dir );
        Sleep( 50 );
    }
    while ((t2 = load_log( dir )) <= t1)
    {
        if (GetTickCount() - start > 25000) FAIL( "no second dump in %s (stuck at %.1f)", dir, t1 );
        Sleep( 50 );
    }
    while ((t3 = load_log( dir )) <= t2)
    {
        if (GetTickCount() - start > 35000) FAIL( "no third dump in %s (stuck at %.1f)", dir, t2 );
        Sleep( 50 );
    }
}

static void check_header( BOOL want_on )
{
    const char *eol = strchr( log_text, '\n' ), *mode, *sec, *gp;
    char head[512];
    size_t len;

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
}

static int row_prio( DWORD tid )
{
    char want[32];
    const char *line, *eol, *p;
    char *end;
    long v;

    snprintf( want, sizeof(want), "\nthread %04lx ", tid );
    if (!(line = strstr( log_text, want ))) FAIL( "no row for thread %04lx", tid );
    line++;
    eol = strchr( line, '\n' );
    if (!(p = strstr( line, " prio " )) || (eol && p >= eol))
        FAIL( "no prio field in row for thread %04lx", tid );
    v = strtol( p + 6, &end, 10 );
    if (end == p + 6 || (*end != ' ' && *end != '\n' && *end != 0))
        FAIL( "bad prio field in row for thread %04lx", tid );
    return (int)v;
}

static void check_prios( const char *dir, DWORD main_tid, DWORD worker_tid, int want_main, int want_worker, BOOL must_outrank )
{
    int mp, wp;

    wait_fresh_dump( dir );
    mp = row_prio( main_tid );
    wp = row_prio( worker_tid );
    printf( "gw2 test gameprio: %s: main=%d worker=%d\n", phase, mp, wp );
    if (wp != want_worker) FAIL( "worker prio %d, expected %d", wp, want_worker );
    if (mp != want_main) FAIL( "main prio %d, expected %d", mp, want_main );
    if (must_outrank && mp <= wp) FAIL( "main prio %d did not exceed worker prio %d", mp, wp );
}

static void check_count_only_log( const char *dir )
{
    const char *p;

    wait_fresh_dump( dir );
    check_header( FALSE );
    for (p = strstr( log_text, "\nthread " ); p; p = strstr( p + 1, "\nthread " ))
    {
        const char *row_end = strchr( p + 1, '\n' );
        const char *bad = strstr( p + 1, " prio " );
        if (bad && (!row_end || bad < row_end))
            FAIL( "unexpected prio field in plain WINE_HEAT_COUNT=1 thread row" );
    }
}

static HANDLE worker_ready, cross_go, cross_done, race_go, race_done, stop_all;
static HANDLE main_handle, worker_handle;
static volatile DWORD worker_tid;
static volatile LONG race_stop;

static DWORD WINAPI worker_proc( void *arg )
{
    LARGE_INTEGER q;

    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL ))
        WORKER_FAIL( "worker", "SetThreadPriority(ABOVE_NORMAL) failed (%lu)", GetLastError() );
    worker_tid = GetCurrentThreadId();
    QueryPerformanceCounter( &q );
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
    BOOL check_log = FALSE, check_plain_count = FALSE, want_on = FALSE;
    DWORD mode_len, main_tid = GetCurrentThreadId(), code, abs_prio;
    HANDLE worker_t;
    LARGE_INTEGER q;
    int i;

    setvbuf( stdout, NULL, _IONBF, 0 );

    pNtSetInformationThread = (void *)GetProcAddress( GetModuleHandleA( "ntdll.dll" ), "NtSetInformationThread" );
    if (!pNtSetInformationThread) FAIL( "ntdll.dll has no NtSetInformationThread" );

    mode_len = GetEnvironmentVariableA( "GW2_TEST_GAMEPRIO", mode_buf, sizeof(mode_buf) );
    if (!mode_len || mode_len >= sizeof(mode_buf))
        FAIL( "GW2_TEST_GAMEPRIO must be set to on, off, count_only, nocount or smoke" );
    if (!strcmp( mode_buf, "on" ))
    {
        check_log = TRUE;
        want_on = TRUE;
        if (!env_is( "WINE_HEAT_GAME_PRIO", "1" ) || !env_is( "WINE_HEAT_COUNT", "1,prio" ) ||
            !env_is( "WINE_HEAT_EXE", "gameprio.exe" ))
            FAIL( "GW2_TEST_GAMEPRIO=on requires WINE_HEAT_GAME_PRIO=1, WINE_HEAT_COUNT=1,prio, WINE_HEAT_EXE=gameprio.exe" );
    }
    else if (!strcmp( mode_buf, "off" ))
    {
        check_log = TRUE;
        want_on = FALSE;
        if (GetEnvironmentVariableA( "WINE_HEAT_GAME_PRIO", NULL, 0 ) != 0 ||
            !env_is( "WINE_HEAT_COUNT", "1,prio" ) || !env_is( "WINE_HEAT_EXE", "gameprio.exe" ))
            FAIL( "GW2_TEST_GAMEPRIO=off requires WINE_HEAT_GAME_PRIO unset, WINE_HEAT_COUNT=1,prio, WINE_HEAT_EXE=gameprio.exe" );
    }
    else if (!strcmp( mode_buf, "count_only" ))
    {
        check_plain_count = TRUE;
        if (GetEnvironmentVariableA( "WINE_HEAT_GAME_PRIO", NULL, 0 ) != 0 ||
            !env_is( "WINE_HEAT_COUNT", "1" ) || !env_is( "WINE_HEAT_EXE", "gameprio.exe" ))
            FAIL( "GW2_TEST_GAMEPRIO=count_only requires WINE_HEAT_GAME_PRIO unset, WINE_HEAT_COUNT=1, WINE_HEAT_EXE=gameprio.exe" );
    }
    else if (!strcmp( mode_buf, "nocount" ))
    {
        if (!env_is( "WINE_HEAT_GAME_PRIO", "1" ) || GetEnvironmentVariableA( "WINE_HEAT_COUNT", NULL, 0 ) != 0 ||
            !env_is( "WINE_HEAT_EXE", "gameprio.exe" ))
            FAIL( "GW2_TEST_GAMEPRIO=nocount requires WINE_HEAT_GAME_PRIO=1, WINE_HEAT_COUNT unset, WINE_HEAT_EXE=gameprio.exe" );
    }
    else if (strcmp( mode_buf, "smoke" ))
    {
        FAIL( "unknown GW2_TEST_GAMEPRIO=%s", mode_buf );
    }

    if ((check_log || check_plain_count) && !GetEnvironmentVariableA( "WINE_HEAT_LOG", dir, sizeof(dir) ))
        FAIL( "WINE_HEAT_LOG isn't set" );

    if (!(worker_ready = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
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
    if (!(worker_t = CreateThread( NULL, 0, worker_proc, NULL, 0, NULL )))
        FAIL( "CreateThread failed (%lu)", GetLastError() );

    if (!DuplicateHandle( GetCurrentProcess(), worker_t, GetCurrentProcess(), &worker_handle,
                          THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, 0 ))
        FAIL( "DuplicateHandle(worker) failed (%lu)", GetLastError() );

    if (WaitForSingleObject( worker_ready, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't become ready" );

    /* 1. Startup: before any SetThreadPriority call on the main thread */
    phase = "startup";
    if (check_log)
    {
        check_prios( dir, main_tid, worker_tid, want_on ? 9 : 0, 5, want_on );
        check_header( want_on );
    }
    else if (check_plain_count)
    {
        check_count_only_log( dir );
    }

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
    if (check_log) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 5, 5, want_on );

    /* 3. Direct NtSetInformationThread(ThreadPriority): 8 (with boost -> 5) and 7 (with boost -> 0) */
    phase = "direct_thread_priority_8";
    abs_prio = 8;
    if (pNtSetInformationThread( GetCurrentThread(), THREAD_PRIORITY_CLASS_INFO, &abs_prio, sizeof(abs_prio) ))
        FAIL( "NtSetInformationThread(ThreadPriority=8) failed" );
    if (check_log) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 5, 5, want_on );

    phase = "direct_thread_priority_7";
    abs_prio = 7;
    if (pNtSetInformationThread( GetCurrentThread(), THREAD_PRIORITY_CLASS_INFO, &abs_prio, sizeof(abs_prio) ))
        FAIL( "NtSetInformationThread(ThreadPriority=7) failed" );
    if (check_log) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 0, 5, want_on );

    /* 4. ThreadBasePriority: HIGHEST (first thread + boost -> 14): never downgrade */
    phase = "set_highest";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_HIGHEST ))
        FAIL( "SetThreadPriority(HIGHEST) failed (%lu)", GetLastError() );
    if (GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_HIGHEST)
        FAIL( "GetThreadPriority != HIGHEST (%d)", GetThreadPriority( GetCurrentThread() ) );
    if (check_log) check_prios( dir, main_tid, worker_tid, 14, 5, TRUE );

    /* 5. ThreadBasePriority: BELOW_NORMAL (first thread + boost -> 0) */
    phase = "set_below_normal";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL ))
        FAIL( "SetThreadPriority(BELOW_NORMAL) failed (%lu)", GetLastError() );
    if (GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_BELOW_NORMAL)
        FAIL( "GetThreadPriority != BELOW_NORMAL (%d)", GetThreadPriority( GetCurrentThread() ) );
    if (check_log) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 0, 5, want_on );

    /* 6. ThreadPriorityBoost: disable boost at NORMAL (wineserver -> 0) */
    phase = "disable_boost";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL ))
        FAIL( "SetThreadPriority(NORMAL) before boost failed (%lu)", GetLastError() );
    if (!SetThreadPriorityBoost( GetCurrentThread(), TRUE ))
        FAIL( "SetThreadPriorityBoost(TRUE) failed (%lu)", GetLastError() );
    if (check_log) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 0, 5, want_on );
    if (!SetThreadPriorityBoost( GetCurrentThread(), FALSE ))
        FAIL( "SetThreadPriorityBoost(FALSE) failed (%lu)", GetLastError() );

    /* 7. Cross-thread SetThreadPriority(main_handle, NORMAL) via real handle */
    phase = "cross_thread_normal";
    SetEvent( cross_go );
    if (WaitForSingleObject( cross_done, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't finish cross-thread SetThreadPriority" );
    if (check_log) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 5, 5, want_on );

    /* 8. Concurrent real-handle setters must not clobber main thread's HIGHEST back to 9 */
    phase = "concurrent_setters";
    SetEvent( race_go );
    for (i = 0; i < 50; i++)
    {
        if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL ))
            FAIL( "race SetThreadPriority(NORMAL) failed (%lu)", GetLastError() );
        if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_HIGHEST ))
            FAIL( "race SetThreadPriority(HIGHEST) failed (%lu)", GetLastError() );
        if (check_log && (i == 24 || i == 49))
            check_prios( dir, main_tid, worker_tid, 14, 5, TRUE );
    }
    InterlockedExchange( &race_stop, 1 );
    if (WaitForSingleObject( race_done, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't finish race" );
    if (check_log) check_prios( dir, main_tid, worker_tid, 14, 5, TRUE );

    phase = "teardown";
    SetEvent( stop_all );
    if (WaitForSingleObject( worker_t, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't exit" );
    if (!GetExitCodeThread( worker_t, &code ) || code)
        FAIL( "worker exited with %lu", code );

    CloseHandle( worker_t );
    CloseHandle( worker_handle );
    CloseHandle( main_handle );
    CloseHandle( worker_ready );
    CloseHandle( cross_go );
    CloseHandle( cross_done );
    CloseHandle( race_go );
    CloseHandle( race_done );
    CloseHandle( stop_all );
    printf( "gw2 test gameprio: passed\n" );
    return 0;
}
