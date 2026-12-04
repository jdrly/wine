/* gw2 (jdrly/gw2-on-mac#453): WINE_HEAT_GAME_PRIO=1 raises the main thread's Mach
 * THREAD_PRECEDENCE_POLICY importance to 9 (Wine's HIGHEST, above ABOVE_NORMAL's 5) at start and
 * keeps it at least there across ThreadBasePriority and ThreadPriorityBoost changes, from the
 * thread itself or through a real handle, while leaving ABOVE_NORMAL workers at 5 and never
 * lowering a thread that asks for something higher. Unset, the main thread stays untouched.
 *
 * Prints "gw2 test gameprio: passed" and exits 0, or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static const char *phase = "startup";

#define FAIL(...) do { \
        printf( "gw2 test gameprio: %s failed, line %d: ", phase, __LINE__ ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        fflush( stdout ); \
        exit( 1 ); \
    } while (0)

static BOOL env_is( const char *name, const char *want )
{
    char buf[64];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n > 0 && n < sizeof(buf) && !_stricmp( buf, want );
}

static char log_text[1 << 18];

/* this process's heat-<pid>.log into log_text; the "seconds" of its header, -1 if none yet */
static double load_log( const char *dir )
{
    char path[MAX_PATH * 2];
    const char *p;
    WIN32_FIND_DATAA fd;
    HANDLE find;
    size_t len = 0;
    FILE *f;

    snprintf( path, sizeof(path), "Z:%s/heat-*.log", dir );
    if ((find = FindFirstFileA( path, &fd )) == INVALID_HANDLE_VALUE) return -1;
    do
    {
        if (!strncmp( fd.cFileName, "heat-requests-", 14 )) continue;
        snprintf( path, sizeof(path), "Z:%s/%s", dir, fd.cFileName );
        if (!(f = fopen( path, "r" ))) continue;
        len = fread( log_text, 1, sizeof(log_text) - 1, f );
        fclose( f );
        break;
    } while (FindNextFileA( find, &fd ));
    FindClose( find );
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

static HANDLE worker_ready, cross_go, cross_done, worker_stop, main_handle;
static volatile DWORD worker_tid;

static DWORD WINAPI worker_proc( void *arg )
{
    LARGE_INTEGER q;

    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL ))
        FAIL( "worker SetThreadPriority(ABOVE_NORMAL) failed (%lu)", GetLastError() );
    worker_tid = GetCurrentThreadId();
    QueryPerformanceCounter( &q );
    SetEvent( worker_ready );

    if (WaitForSingleObject( cross_go, 60000 ) != WAIT_OBJECT_0)
        FAIL( "worker timed out waiting for cross_go" );
    if (!SetThreadPriority( main_handle, THREAD_PRIORITY_NORMAL ))
        FAIL( "worker SetThreadPriority(main_handle, NORMAL) failed (%lu)", GetLastError() );
    SetEvent( cross_done );

    if (WaitForSingleObject( worker_stop, 60000 ) != WAIT_OBJECT_0)
        FAIL( "worker timed out waiting for worker_stop" );
    return 0;
}

int main( void )
{
    BOOL counting = env_is( "WINE_HEAT_COUNT", "1" ) && env_is( "WINE_HEAT_EXE", "gameprio.exe" );
    BOOL want_on = env_is( "WINE_HEAT_GAME_PRIO", "1" );
    char dir[MAX_PATH] = "";
    DWORD main_tid = GetCurrentThreadId(), code;
    LARGE_INTEGER q;
    HANDLE worker;

    setvbuf( stdout, NULL, _IONBF, 0 );
    if (counting && !GetEnvironmentVariableA( "WINE_HEAT_LOG", dir, sizeof(dir) ))
        FAIL( "WINE_HEAT_LOG isn't set" );

    if (!(worker_ready = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(cross_go = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(cross_done = CreateEventW( NULL, TRUE, FALSE, NULL )) ||
        !(worker_stop = CreateEventW( NULL, TRUE, FALSE, NULL )))
        FAIL( "CreateEventW failed (%lu)", GetLastError() );

    if (!DuplicateHandle( GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &main_handle,
                          THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, 0 ))
        FAIL( "DuplicateHandle(main) failed (%lu)", GetLastError() );

    QueryPerformanceCounter( &q );
    if (!(worker = CreateThread( NULL, 0, worker_proc, NULL, 0, NULL )))
        FAIL( "CreateThread failed (%lu)", GetLastError() );
    if (WaitForSingleObject( worker_ready, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't become ready" );

    /* 1. Startup: before any SetThreadPriority call on the main thread */
    phase = "startup";
    if (counting)
    {
        check_prios( dir, main_tid, worker_tid, want_on ? 9 : 0, 5, want_on );
        check_header( want_on );
    }

    /* 2. Main thread sets THREAD_PRIORITY_NORMAL (wineserver maps first thread + boost -> 5) */
    phase = "set_normal";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL ))
        FAIL( "SetThreadPriority(NORMAL) failed (%lu)", GetLastError() );
    if (GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_NORMAL)
        FAIL( "GetThreadPriority != NORMAL (%d)", GetThreadPriority( GetCurrentThread() ) );
    if (counting) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 5, 5, want_on );

    /* 3. Main thread sets THREAD_PRIORITY_HIGHEST (first thread + boost -> 14): never downgrade */
    phase = "set_highest";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_HIGHEST ))
        FAIL( "SetThreadPriority(HIGHEST) failed (%lu)", GetLastError() );
    if (GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_HIGHEST)
        FAIL( "GetThreadPriority != HIGHEST (%d)", GetThreadPriority( GetCurrentThread() ) );
    if (counting) check_prios( dir, main_tid, worker_tid, 14, 5, TRUE );

    /* 4. Main thread sets THREAD_PRIORITY_BELOW_NORMAL (first thread + boost -> 0) */
    phase = "set_below_normal";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL ))
        FAIL( "SetThreadPriority(BELOW_NORMAL) failed (%lu)", GetLastError() );
    if (GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_BELOW_NORMAL)
        FAIL( "GetThreadPriority != BELOW_NORMAL (%d)", GetThreadPriority( GetCurrentThread() ) );
    if (counting) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 0, 5, want_on );

    /* 5. Main thread sets NORMAL then disables priority boost (wineserver -> 0) */
    phase = "disable_boost";
    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL ))
        FAIL( "SetThreadPriority(NORMAL) before boost failed (%lu)", GetLastError() );
    if (!SetThreadPriorityBoost( GetCurrentThread(), TRUE ))
        FAIL( "SetThreadPriorityBoost(TRUE) failed (%lu)", GetLastError() );
    if (counting) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 0, 5, want_on );
    if (!SetThreadPriorityBoost( GetCurrentThread(), FALSE ))
        FAIL( "SetThreadPriorityBoost(FALSE) failed (%lu)", GetLastError() );

    /* 6. Worker thread sets main thread to NORMAL via a real handle */
    phase = "cross_thread_normal";
    SetEvent( cross_go );
    if (WaitForSingleObject( cross_done, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't finish cross-thread SetThreadPriority" );
    if (counting) check_prios( dir, main_tid, worker_tid, want_on ? 9 : 5, 5, want_on );

    phase = "teardown";
    SetEvent( worker_stop );
    if (WaitForSingleObject( worker, 30000 ) != WAIT_OBJECT_0)
        FAIL( "worker didn't exit" );
    if (!GetExitCodeThread( worker, &code ) || code)
        FAIL( "worker exited with %lu", code );

    CloseHandle( worker );
    CloseHandle( main_handle );
    CloseHandle( worker_ready );
    CloseHandle( cross_go );
    CloseHandle( cross_done );
    CloseHandle( worker_stop );
    printf( "gw2 test gameprio: passed\n" );
    return 0;
}
