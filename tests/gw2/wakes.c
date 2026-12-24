/* gw2 (jdrly/gw2-on-mac#40): the semaphore wake policy's tests, 0.1.x's cases
 * (gw2-on-mac's docs/research/heat-locks-2026-10-29.md, heat-r7-2026-11-04.md). They pass in
 * every mode of WINE_HEAT_WAKE (off, one, skip, one,skip), and under the engine's own ntdll.so.
 *
 *   13  20,000 single jobs to 7 workers that sleep between them, all taken. A producer that
 *       outpaces its consumer for a minute (the semaphore reaches its maximum), every release
 *       taken, no stall. GW2_TEST_PRODUCER_SECONDS shortens the minute: matrix.zsh keeps it for
 *       block 1's one run in each mode and gives block 2's runs 20 seconds, and all of
 *       them 8 when GW2_MATRIX_FULL is 0.
 *   14  A waiter on a duplicated handle and a release through it. A named semaphore opened
 *       twice. A semaphore duplicated into a child process, released by the parent after
 *       300 ms: the child wakes (with a real handle to this process and with the pseudo-handle,
 *       and duplicated by the child itself out of this process).
 *   15  A wait-all on a semaphore and an event against a single waiter on the same semaphore,
 *       200 rounds. 20,000 releases to waiters with 1 ms timeouts, each taken once.
 *
 * Where a case needs a waiter asleep when the release comes, the waiter says it is about to wait,
 * the release comes well after that, and the waiter's own clock shows it spent that time in the
 * wait. A case retries when it didn't, and fails when it never did.
 *   16  A release with no waiter, a million times, on a thread of its own. With
 *       WINE_HEAT_COUNT=1 in this process, that thread's counters must say: with skip,
 *       wake_skipped equals the releases and wake_none is 0; without, every release made a wake
 *       call that found no waiter. Then 10,000 such releases on another thread, of a semaphore
 *       that a second handle of this process has looked up too, so msync counts this process
 *       twice: with skip, wake_shared equals that thread's releases and wake_skipped is 0
 *       (jdrly/gw2-on-mac#249). wake_shared is 0 on every other row this test reads.
 *
 * With GW2_TEST_SEM_ONE=1 it runs only the cases of WINE_HEAT_SEM_ONE_SPIN, for matrix.zsh's block
 * 4: jobs in bursts to one worker, one credit a release and two, and to four; three producers at
 * once, one of them two credits a release; and a cold semaphore (jdrly/gw2-on-mac#519, #532, #550).
 *
 * Each case prints its name first; a stall shows as the run's time limit with the last name
 * printed. Prints "gw2 test wakes: passed" and exits 0, or names what failed and exits 1.
 * "wakes.exe child" is the child of 14. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define WORKERS 7
#define JOBS 20000
#define PRODUCER_SECONDS 60
#define ROUNDS 200
#define NO_WAITER 1000000
#define SHARED 10000
#define PAIRS 5000
#define COLD 200

static const char *current = "startup";
static BOOL sem_one;

#define FAIL(...) do { \
        printf( "gw2 test wakes: %s failed, line %d: ", current, __LINE__ ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        fflush( stdout ); \
        exit( 1 ); \
    } while (0)

static void start( const char *name )
{
    current = name;
    printf( "gw2 test wakes: %s\n", name );
    fflush( stdout );
}

static HANDLE thread( LPTHREAD_START_ROUTINE func, void *arg )
{
    HANDLE h = CreateThread( NULL, 0, func, arg, 0, NULL );
    if (!h) FAIL( "CreateThread: error %lu", GetLastError() );
    return h;
}

static void join( HANDLE h, DWORD ms )
{
    DWORD code;
    if (WaitForSingleObject( h, ms ) != WAIT_OBJECT_0) FAIL( "a thread didn't end within %lu ms", ms );
    if (!GetExitCodeThread( h, &code ) || code) FAIL( "a thread ended with %lu", code );
    CloseHandle( h );
}

static HANDLE private_semaphore( LONG max )
{
    HANDLE h = CreateSemaphoreW( NULL, 0, max, NULL );
    if (!h) FAIL( "CreateSemaphore: error %lu", GetLastError() );
    return h;
}

static void release( HANDLE sem, LONG count )
{
    if (!ReleaseSemaphore( sem, count, NULL )) FAIL( "ReleaseSemaphore: error %lu", GetLastError() );
}

/* waits until *value reaches want, or fails after ms */
static void await( volatile LONG *value, LONG want, DWORD ms )
{
    DWORD t0 = GetTickCount();
    while (*value < want)
    {
        if (GetTickCount() - t0 > ms) FAIL( "%ld of %ld taken after %lu ms", *value, want, ms );
        Sleep( 1 );
    }
}

/* 13: jobs to sleeping workers */

static HANDLE jobs_sem;
static volatile LONG jobs_taken, jobs_done;

static DWORD WINAPI job_worker( void *arg )
{
    LONG n;
    for (;;)
    {
        if (WaitForSingleObject( jobs_sem, sem_one ? INFINITE : 10000 ) != WAIT_OBJECT_0) return 1;
        if (jobs_done) return 0;
        n = InterlockedIncrement( &jobs_taken );
        if (!sem_one && !(n % 64)) Sleep( 1 );
    }
}

static void test_jobs(void)
{
    HANDLE workers[WORKERS];
    int i;

    start( "13 jobs" );
    jobs_sem = private_semaphore( JOBS + WORKERS );
    for (i = 0; i < WORKERS; i++) workers[i] = thread( job_worker, NULL );
    for (i = 0; i < JOBS; i++)
    {
        release( jobs_sem, 1 );
        if (!(i % 50)) Sleep( 1 );  /* the workers go back to sleep on the semaphore */
    }
    await( &jobs_taken, JOBS, 30000 );
    jobs_done = 1;
    release( jobs_sem, WORKERS );
    for (i = 0; i < WORKERS; i++) join( workers[i], 10000 );
    if (jobs_taken != JOBS) FAIL( "%ld taken, not %d", jobs_taken, JOBS );
    CloseHandle( jobs_sem );
}

/* 13: a producer faster than its consumer */

static HANDLE fast_sem;
static volatile LONG fast_taken, fast_done;

/* a millisecond's pause every 100 jobs keeps it behind the producer */
static DWORD WINAPI slow_consumer( void *arg )
{
    LONG n;
    for (;;)
    {
        if (WaitForSingleObject( fast_sem, 5000 ) != WAIT_OBJECT_0) return 1;
        if (fast_done) return 0;
        n = InterlockedIncrement( &fast_taken );
        if (!(n % 100)) Sleep( 1 );
    }
}

static void test_producer(void)
{
    LONG released = 0, full = 0;
    DWORD t0, n, seconds = PRODUCER_SECONDS;
    HANDLE consumer;
    char buf[16];

    n = GetEnvironmentVariableA( "GW2_TEST_PRODUCER_SECONDS", buf, sizeof(buf) );
    if (n && n < sizeof(buf) && atoi( buf ) > 0) seconds = atoi( buf );  /* n >= size: buf wasn't written */

    start( "13 producer" );
    fast_sem = private_semaphore( 1000 );
    consumer = thread( slow_consumer, NULL );
    for (t0 = GetTickCount(); GetTickCount() - t0 < seconds * 1000;)
    {
        if (ReleaseSemaphore( fast_sem, 1, NULL )) released++;
        else if (GetLastError() == ERROR_TOO_MANY_POSTS)
        {
            full++;  /* 1,000 jobs waiting: the producer is ahead */
            SwitchToThread();
        }
        else FAIL( "ReleaseSemaphore: error %lu", GetLastError() );
        if (WaitForSingleObject( consumer, 0 ) == WAIT_OBJECT_0) FAIL( "the consumer stopped after %ld", fast_taken );
    }
    if (!full) FAIL( "the producer never got ahead of the consumer" );
    await( &fast_taken, released, 10000 );
    fast_done = 1;
    release( fast_sem, 1 );
    join( consumer, 10000 );
    if (fast_taken != released) FAIL( "%ld taken of %ld released", fast_taken, released );
    printf( "gw2 test wakes: %ld releases in %lu s, the semaphore full %ld times\n", released, seconds, full );
    CloseHandle( fast_sem );
}

/* 14: duplicated and named semaphores */

#define ASLEEP 2  /* a waiter's exit code: it took the count, but too soon to have slept */

struct waiter
{
    HANDLE sem;
    HANDLE ready;    /* set right before the wait */
    DWORD  min_ms;   /* the wait has to take this long to count as asleep */
};

static DWORD WINAPI wait_one( void *arg )
{
    struct waiter *w = arg;
    DWORD t0;

    SetEvent( w->ready );
    t0 = GetTickCount();
    if (WaitForSingleObject( w->sem, 5000 ) != WAIT_OBJECT_0) return 1;
    return GetTickCount() - t0 < w->min_ms ? ASLEEP : 0;
}

static HANDLE ready_event(void)
{
    HANDLE h = CreateEventW( NULL, FALSE, FALSE, NULL );
    if (!h) FAIL( "CreateEvent: error %lu", GetLastError() );
    return h;
}

/* a thread waits on <wait>, and once it has gone to sleep the release goes through <signal> */
static void wake_through( HANDLE wait, HANDLE signal )
{
    struct waiter w = { wait, ready_event(), 25 };
    HANDLE waiter;
    DWORD code;
    int tries;

    for (tries = 0; tries < 3; tries++)
    {
        waiter = thread( wait_one, &w );
        if (WaitForSingleObject( w.ready, 5000 ) != WAIT_OBJECT_0) FAIL( "the waiter didn't start" );
        Sleep( 50 );
        release( signal, 1 );
        if (WaitForSingleObject( waiter, 10000 ) != WAIT_OBJECT_0) FAIL( "the waiter didn't wake" );
        GetExitCodeThread( waiter, &code );
        CloseHandle( waiter );
        if (!code) break;
        if (code != ASLEEP) FAIL( "the waiter's wait failed" );
    }
    if (tries == 3) FAIL( "the waiter never was asleep when the release came" );
    CloseHandle( w.ready );
}

static void test_duplicates(void)
{
    WCHAR name[64];
    HANDLE sem, dup, named, opened;

    start( "14 duplicated handle" );
    sem = private_semaphore( 10 );
    if (!DuplicateHandle( GetCurrentProcess(), sem, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS ))
        FAIL( "DuplicateHandle: error %lu", GetLastError() );
    wake_through( sem, dup );
    wake_through( dup, sem );
    CloseHandle( dup );
    CloseHandle( sem );

    start( "14 named semaphore" );
    swprintf( name, ARRAYSIZE(name), L"gw2-wakes-%lu", GetCurrentProcessId() );
    if (!(named = CreateSemaphoreW( NULL, 0, 10, name ))) FAIL( "CreateSemaphore: error %lu", GetLastError() );
    if (!(opened = OpenSemaphoreW( SYNCHRONIZE | SEMAPHORE_MODIFY_STATE, FALSE, name )))
        FAIL( "OpenSemaphore: error %lu", GetLastError() );
    wake_through( opened, named );
    wake_through( named, opened );
    CloseHandle( opened );
    CloseHandle( named );
}

/* 14: into a child process. The child reads from its stdin how it gets the semaphore, sets the
 * parent's ready event right before it waits, and exits with 0 when it woke after sleeping. */

enum dup_how { DUP_PSEUDO, DUP_REAL, DUP_BY_CHILD };

struct child_msg
{
    DWORD  how;
    DWORD  parent;  /* the parent's process id */
    HANDLE sem;     /* in the child, or with DUP_BY_CHILD in the parent */
};

static HANDLE ready_name( DWORD parent, BOOL create )
{
    WCHAR name[64];
    swprintf( name, ARRAYSIZE(name), L"gw2-wakes-ready-%lu", parent );
    return create ? CreateEventW( NULL, FALSE, FALSE, name ) : OpenEventW( EVENT_MODIFY_STATE, FALSE, name );
}

static int child(void)
{
    struct child_msg msg;
    HANDLE parent, ready;
    DWORD got, t0;

    if (!ReadFile( GetStdHandle( STD_INPUT_HANDLE ), &msg, sizeof(msg), &got, NULL ) || got != sizeof(msg))
        return 3;
    if (msg.how == DUP_BY_CHILD &&
        (!(parent = OpenProcess( PROCESS_DUP_HANDLE, FALSE, msg.parent )) ||
         !DuplicateHandle( parent, msg.sem, GetCurrentProcess(), &msg.sem, 0, FALSE, DUPLICATE_SAME_ACCESS )))
        return 3;
    if (!(ready = ready_name( msg.parent, FALSE ))) return 3;
    if (sem_one && (WaitForSingleObject( msg.sem, INFINITE ) || WaitForSingleObject( msg.sem, INFINITE ))) return 1;
    SetEvent( ready );
    t0 = GetTickCount();
    if (WaitForSingleObject( msg.sem, sem_one ? INFINITE : 1500 ) != WAIT_OBJECT_0) return 1;
    return GetTickCount() - t0 < 100 ? ASLEEP : 0;
}

static const char * const dup_names[] =
{
    "14 duplicated into a child, pseudo-handle",
    "14 duplicated into a child, real handle",
    "14 duplicated by the child out of this process",
};

static void test_child( enum dup_how how )
{
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    WCHAR cmd[MAX_PATH + 16];
    struct child_msg msg = { how, GetCurrentProcessId() };
    HANDLE sem, in_read, in_write, self = GetCurrentProcess(), ready;
    DWORD written, code = 0, t0;
    int tries;

    start( dup_names[how] );
    sem = private_semaphore( 10 );
    if (!(ready = ready_name( msg.parent, TRUE ))) FAIL( "CreateEvent: error %lu", GetLastError() );
    if (how == DUP_REAL && !(self = OpenProcess( PROCESS_DUP_HANDLE, FALSE, GetCurrentProcessId() )))
        FAIL( "OpenProcess: error %lu", GetLastError() );
    cmd[0] = '"';
    GetModuleFileNameW( NULL, cmd + 1, MAX_PATH );
    wcscat( cmd, L"\" child" );

    for (tries = 0; tries < 3; tries++)
    {
        if (!CreatePipe( &in_read, &in_write, &sa, 0 )) FAIL( "CreatePipe: error %lu", GetLastError() );
        SetHandleInformation( in_write, HANDLE_FLAG_INHERIT, 0 );
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = in_read;
        si.hStdOutput = GetStdHandle( STD_OUTPUT_HANDLE );
        si.hStdError = GetStdHandle( STD_ERROR_HANDLE );
        if (!CreateProcessW( NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi ))
            FAIL( "CreateProcess: error %lu", GetLastError() );
        CloseHandle( in_read );

        msg.sem = sem;
        if (how != DUP_BY_CHILD &&
            !DuplicateHandle( self, sem, pi.hProcess, &msg.sem, 0, FALSE, DUPLICATE_SAME_ACCESS ))
            FAIL( "DuplicateHandle: error %lu", GetLastError() );
        if (sem_one) release( sem, 2 );
        if (!WriteFile( in_write, &msg, sizeof(msg), &written, NULL )) FAIL( "WriteFile: error %lu", GetLastError() );
        if (WaitForSingleObject( ready, 10000 ) != WAIT_OBJECT_0) FAIL( "the child didn't get to its wait" );

        Sleep( 300 );
        t0 = GetTickCount();
        release( sem, 1 );
        if (WaitForSingleObject( pi.hProcess, 5000 ) != WAIT_OBJECT_0) FAIL( "the child didn't end" );
        GetExitCodeProcess( pi.hProcess, &code );
        CloseHandle( in_write );
        CloseHandle( pi.hThread );
        CloseHandle( pi.hProcess );
        if (!code) break;
        if (code != ASLEEP) FAIL( "the child ended with %lu, %lu ms after the release", code, GetTickCount() - t0 );
    }
    if (tries == 3) FAIL( "the child never was asleep when the release came" );
    if (how == DUP_REAL) CloseHandle( self );
    CloseHandle( ready );
    CloseHandle( sem );
}

/* 15: a wait-all waiter and a single waiter on one semaphore */

static HANDLE mix_sem, mix_event, all_ready;

static DWORD WINAPI wait_all( void *arg )
{
    HANDLE objs[2] = { mix_sem, mix_event };
    SetEvent( all_ready );
    return WaitForMultipleObjects( 2, objs, TRUE, sem_one ? INFINITE : 5000 ) != WAIT_OBJECT_0;
}

static void test_wait_all(void)
{
    struct waiter w;
    HANDLE all, single;
    DWORD code;
    int i, asleep = 0, rounds = sem_one ? 10 : ROUNDS;

    start( "15 wait-all against a single waiter" );
    mix_sem = private_semaphore( 10 );
    if (!(mix_event = CreateEventW( NULL, FALSE, FALSE, NULL ))) FAIL( "CreateEvent: error %lu", GetLastError() );
    all_ready = ready_event();
    w.sem = mix_sem;
    w.ready = ready_event();
    w.min_ms = 10;
    for (i = 0; i < rounds; i++)
    {
        all = thread( wait_all, NULL );
        single = thread( wait_one, &w );
        if (WaitForSingleObject( all_ready, 5000 ) || WaitForSingleObject( w.ready, 5000 )) FAIL( "round %d: a waiter didn't start", i );
        Sleep( 20 );  /* both asleep */
        /* the single waiter needs this count; the wait-all waiter can't take it without the event */
        release( mix_sem, 1 );
        if (WaitForSingleObject( single, 3000 ) != WAIT_OBJECT_0) FAIL( "round %d: the single waiter missed the release", i );
        GetExitCodeThread( single, &code );
        CloseHandle( single );
        if (code == ASLEEP) code = 0;
        else asleep++;
        if (code) FAIL( "round %d: the single waiter's wait failed", i );
        SetEvent( mix_event );
        release( mix_sem, 1 );
        join( all, 5000 );
    }
    if (asleep < rounds / 2) FAIL( "the single waiter was asleep at the release in only %d of %d rounds", asleep, rounds );
    if (WaitForSingleObject( mix_sem, 0 ) != WAIT_TIMEOUT) FAIL( "a count was left" );
    printf( "gw2 test wakes: the single waiter was asleep in %d of %d rounds\n", asleep, rounds );
    CloseHandle( w.ready );
    CloseHandle( all_ready );
    CloseHandle( mix_event );
    CloseHandle( mix_sem );
}

/* 15: waiters with 1 ms timeouts */

static HANDLE short_sem;
static volatile LONG short_taken, short_done;

static DWORD WINAPI short_waiter( void *arg )
{
    while (!short_done)
        if (WaitForSingleObject( short_sem, 1 ) == WAIT_OBJECT_0) InterlockedIncrement( &short_taken );
    return 0;
}

static void test_short_timeouts(void)
{
    HANDLE waiters[4];
    int i;

    start( "15 1 ms timeouts" );
    short_sem = private_semaphore( JOBS );
    for (i = 0; i < ARRAYSIZE(waiters); i++) waiters[i] = thread( short_waiter, NULL );
    for (i = 0; i < JOBS; i++)
    {
        release( short_sem, 1 );
        if (!(i % 50)) Sleep( 1 );
    }
    await( &short_taken, JOBS, 30000 );
    short_done = 1;
    for (i = 0; i < ARRAYSIZE(waiters); i++) join( waiters[i], 10000 );
    if (short_taken != JOBS) FAIL( "%ld taken of %d", short_taken, JOBS );
    if (WaitForSingleObject( short_sem, 0 ) != WAIT_TIMEOUT) FAIL( "a count was left" );
    CloseHandle( short_sem );
}

/* 16: releases with no waiter, and what the counters say about them */

static BOOL env_is( const char *name, const char *value )
{
    char buf[256];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n && n < sizeof(buf) && !_stricmp( buf, value );
}

/* until the dumper has written once more: its period (WINE_HEAT_DUMP_MS, 5 s unless set) and a
 * second */
static DWORD dump_wait(void)
{
    char buf[16];
    DWORD n = GetEnvironmentVariableA( "WINE_HEAT_DUMP_MS", buf, sizeof(buf) );

    return (n && n < sizeof(buf) && atoi( buf ) >= 100 ? atoi( buf ) : 5000) + 1000;
}

static BOOL env_has( const char *name, const char *word )
{
    char buf[256], *p;
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    if (!n || n >= sizeof(buf)) return FALSE;
    for (p = strtok( buf, "," ); p; p = strtok( NULL, "," )) if (!strcmp( p, word )) return TRUE;
    return FALSE;
}

/* this thread's counter <name> in heat.c's log, -1 if it isn't there */
static long long counter( const char *line, const char *name )
{
    char key[64];
    const char *p;
    snprintf( key, sizeof(key), " %s ", name );
    return (p = strstr( line, key )) ? _atoi64( p + strlen( key ) ) : -1;
}

struct row { long long release, skipped, none, one, shared; };

/* thread <tid>'s counters from the heat-*.log in <dir> that has its row */
static void read_row( const char *dir, DWORD tid, struct row *row )
{
    char path[MAX_PATH * 2], want[32], line[4096];
    WIN32_FIND_DATAA fd;
    BOOL found = FALSE;
    HANDLE find;
    FILE *f;

    /* this process's file is the one with that thread's row; the child's of 14 is there too */
    snprintf( want, sizeof(want), "thread %04lx ", tid );
    snprintf( path, sizeof(path), "Z:%s/heat-*.log", dir );
    if ((find = FindFirstFileA( path, &fd )) == INVALID_HANDLE_VALUE) FAIL( "no heat-*.log in %s", dir );
    do
    {
        snprintf( path, sizeof(path), "Z:%s/%s", dir, fd.cFileName );
        if (!(f = fopen( path, "r" ))) continue;
        while (!found && fgets( line, sizeof(line), f ))
        {
            if (strncmp( line, want, strlen( want ) )) continue;
            found = TRUE;
            row->release = counter( line, "release" );
            row->skipped = counter( line, "wake_skipped" );
            row->none = counter( line, "wake_none" );
            row->one = counter( line, "wake_one" );
            row->shared = counter( line, "wake_shared" );
        }
        fclose( f );
    } while (!found && FindNextFileA( find, &fd ));
    FindClose( find );
    if (!found) FAIL( "no row for thread %04lx in %s", tid, dir );
}

static DWORD WINAPI no_waiter( void *arg )
{
    HANDLE sem = private_semaphore( 0x7fffffff );
    int i;

    for (i = 0; i < NO_WAITER; i++) release( sem, 1 );
    CloseHandle( sem );
    return 0;
}

/* the same through one of two handles, each of which a zero wait has looked up */
static DWORD WINAPI shared_no_waiter( void *arg )
{
    HANDLE sem = private_semaphore( 0x7fffffff ), dup;
    int i;

    if (!DuplicateHandle( GetCurrentProcess(), sem, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS ))
        FAIL( "DuplicateHandle: error %lu", GetLastError() );
    if (WaitForSingleObject( sem, 0 ) != WAIT_TIMEOUT || WaitForSingleObject( dup, 0 ) != WAIT_TIMEOUT)
        FAIL( "a zero wait on the empty semaphore didn't time out" );
    for (i = 0; i < SHARED; i++) release( sem, 1 );
    CloseHandle( dup );
    CloseHandle( sem );
    return 0;
}

static void test_no_waiter(void)
{
    char dir[MAX_PATH];
    HANDLE releaser;
    BOOL skip;
    struct row mine, shared;
    DWORD tid, shared_tid;

    start( "16 releases with no waiter" );
    releaser = thread( no_waiter, NULL );
    tid = GetThreadId( releaser );
    join( releaser, 60000 );
    releaser = thread( shared_no_waiter, NULL );
    shared_tid = GetThreadId( releaser );
    join( releaser, 60000 );

    /* counting: WINE_HEAT_COUNT=1 or detail, and WINE_HEAT_EXE names this program */
    if ((!env_is( "WINE_HEAT_COUNT", "1" ) && !env_is( "WINE_HEAT_COUNT", "detail" ) &&
         !env_is( "WINE_HEAT_COUNT", "1,detail" )) || !env_is( "WINE_HEAT_EXE", "wakes.exe" )) return;
    if (!GetEnvironmentVariableA( "WINE_HEAT_LOG", dir, sizeof(dir) )) FAIL( "WINE_HEAT_LOG isn't set" );
    skip = env_has( "WINE_HEAT_WAKE", "skip" );
    Sleep( dump_wait() );  /* until the counters are written again */
    read_row( dir, tid, &mine );
    read_row( dir, shared_tid, &shared );

    printf( "gw2 test wakes: the releasing thread: release %lld wake_skipped %lld wake_none %lld wake_one %lld wake_shared %lld\n",
            mine.release, mine.skipped, mine.none, mine.one, mine.shared );
    printf( "gw2 test wakes: the thread with two handles: release %lld wake_skipped %lld wake_none %lld wake_one %lld wake_shared %lld\n",
            shared.release, shared.skipped, shared.none, shared.one, shared.shared );
    if (mine.release < NO_WAITER) FAIL( "%lld releases counted, fewer than %d", mine.release, NO_WAITER );
    if (shared.release < SHARED) FAIL( "%lld releases counted with two handles, fewer than %d", shared.release, SHARED );
    if (mine.shared) FAIL( "wake_shared must be 0 for a semaphore with one handle" );
    if (skip && (mine.skipped != mine.release || mine.none)) FAIL( "with skip, wake_skipped must equal the releases and wake_none be 0" );
    if (!skip && (mine.skipped || mine.none + mine.one != mine.release)) FAIL( "without skip, every release makes a wake call" );
    if (skip && (shared.shared != shared.release || shared.skipped))
        FAIL( "with skip and two handles, wake_shared must equal the releases and wake_skipped be 0" );
    if (!skip && (shared.shared || shared.skipped)) FAIL( "without skip, wake_shared and wake_skipped stay 0" );
    if (shared.none + shared.one != shared.release) FAIL( "with two handles, every release makes a wake call" );
}

/* jobs one after another, each release of <arg> credits once the last one's are taken */
static DWORD WINAPI burst_producer( void *arg )
{
    LARGE_INTEGER freq, start, taken, now;
    int i, fast = 0, prior = jobs_taken, credits = (int)(INT_PTR)arg, rounds = credits > 1 ? PAIRS : JOBS;

    QueryPerformanceFrequency( &freq );
    QueryPerformanceCounter( &start );
    for (i = 0; i < rounds; i++)
    {
        release( jobs_sem, credits );
        while (jobs_taken < prior + (i + 1) * credits) YieldProcessor();
        QueryPerformanceCounter( &taken );
        do QueryPerformanceCounter( &now );
        while ((now.QuadPart - taken.QuadPart) * 1000000 < 4 * freq.QuadPart);
        if ((now.QuadPart - start.QuadPart) * 1000000 <= 10 * freq.QuadPart) fast++;
        start = now;
    }
    printf( "gw2 test wakes: %d gaps up to 10 us of %d releases of %d\n", fast, rounds, credits );
    return 0;
}

/* jdrly/gw2-on-mac#550: a semaphore that gets a credit every 2 ms or so is cold, and its worker
 * doesn't spin on it. matrix.zsh reads the worker's row in the counters' log by its name. */
static HANDLE cold_sem;

static DWORD WINAPI cold_worker( void *arg )
{
    HRESULT (WINAPI *pSetThreadDescription)( HANDLE, const WCHAR * );
    int i;

    pSetThreadDescription = (void *)GetProcAddress( GetModuleHandleW( L"kernel32.dll" ), "SetThreadDescription" );
    if (!pSetThreadDescription || FAILED( pSetThreadDescription( GetCurrentThread(), L"gw2-cold" ) ))
        FAIL( "SetThreadDescription" );
    for (i = 0; i < COLD; i++) if (WaitForSingleObject( cold_sem, INFINITE ) != WAIT_OBJECT_0) return 1;
    return 0;
}

static void test_cold(void)
{
    HANDLE worker;
    int i;

    start( "cold semaphore" );
    cold_sem = private_semaphore( COLD );
    worker = thread( cold_worker, NULL );
    for (i = 0; i < COLD; i++)
    {
        Sleep( 2 );
        release( cold_sem, 1 );
    }
    join( worker, 10000 );
    CloseHandle( cold_sem );
}

static DWORD WINAPI concurrent_producer( void *arg )
{
    int i;
    for (i = 0; i < JOBS / 2; i++) release( jobs_sem, 1 );
    return 0;
}

static DWORD WINAPI multi_producer( void *arg )
{
    int i;
    for (i = 0; i < 5000; i++)
    {
        release( jobs_sem, 2 );
        if (!(i % 16)) Sleep( 0 );
    }
    return 0;
}

/* two bursts and the concurrent producers' singles, multi_producer's pairs, the burst's pairs */
#define TAKES (3 * JOBS + 2 * 5000 + 2 * PAIRS)

static void test_sem_one(void)
{
    HANDLE workers[4], first, second, multi;
    unsigned int i;

    start( "single claimant" );
    jobs_sem = private_semaphore( TAKES + WORKERS );
    for (i = 0; i < ARRAYSIZE(workers); i++)
    {
        workers[i] = thread( job_worker, NULL );
        if (!i || i + 1 == ARRAYSIZE(workers))
        {
            Sleep( 20 );
            join( thread( burst_producer, (void *)1 ), 10000 );
        }
        /* jdrly/gw2-on-mac#550: pairs of credits, which no release hands over, to the one worker */
        if (!i) join( thread( burst_producer, (void *)2 ), 10000 );
    }
    first = thread( concurrent_producer, NULL );
    second = thread( concurrent_producer, NULL );
    multi = thread( multi_producer, NULL );
    join( first, 10000 );
    join( second, 10000 );
    join( multi, 10000 );
    await( &jobs_taken, TAKES, 10000 );
    InterlockedExchange( &jobs_done, 1 );
    release( jobs_sem, ARRAYSIZE(workers) );
    for (i = 0; i < ARRAYSIZE(workers); i++) join( workers[i], 10000 );
    if (jobs_taken != TAKES || WaitForSingleObject( jobs_sem, 0 ) != WAIT_TIMEOUT)
        FAIL( "%ld jobs taken or credits left over", jobs_taken );
    CloseHandle( jobs_sem );
    test_cold();
    Sleep( dump_wait() );
}

int main( int argc, char **argv )
{
    sem_one = env_is( "GW2_TEST_SEM_ONE", "1" );
    if (argc == 2 && !strcmp( argv[1], "child" )) return child();
    setvbuf( stdout, NULL, _IONBF, 0 );

    if (sem_one)
    {
        if (env_is( "WINE_HEAT_SEM_ONE_SPIN", "40" ))
        {
            test_child( DUP_PSEUDO );
            test_wait_all();
        }
        test_sem_one();
        printf( "gw2 test wakes: passed\n" );
        return 0;
    }
    test_jobs();
    test_producer();
    test_duplicates();
    test_child( DUP_PSEUDO );
    test_child( DUP_REAL );
    test_child( DUP_BY_CHILD );
    test_wait_all();
    test_short_timeouts();
    test_no_waiter();

    printf( "gw2 test wakes: passed\n" );
    return 0;
}
