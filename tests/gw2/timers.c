/* gw2 (jdrly/gw2-on-mac#99): heat.c's timed sleeps and wakes, the event counters, the waits by
 * timeout, the request log's three threads and the threads' names.
 *
 * The main thread first releases a semaphore of its own RELEASES times, so that it is the game
 * thread (the most releases). With counting on, it waits for the dumper's first block, then runs
 * the cases, each on threads of its own, so that each thread's row holds that case's counts only:
 *
 * 1. requests: two threads ask the server for their own exit code 3,000 and 2,000 times while the
 *    main thread does it 1,000 times (get_thread_info). The request log has blocks for all three,
 *    each with at least its count of get_thread_info, and the counters lines of the main thread's
 *    blocks add up to its RELEASES releases. Each of the two has a start routine of its own.
 * 2. lock: a holder takes a critical section, waits until the sleeper's EnterCriticalSection has
 *    raised its lock count, yields 200 times so the sleeper can go to sleep, and leaves, 50 rounds.
 *    The sleepers' rows: lock_sleep and lock_ms above 0, and their five lock_ buckets add up to
 *    lock_sleep. The holders': at least one alert that made the wake call, and alert_ms above 0.
 *    Since jdrly/gw2-on-mac#365 both start in locker(), the only start routine two threads share
 *    (cases 3 and 4 have a start routine per batch),
 *    and each stays after its rounds until two more blocks are in the request log, so a dump has
 *    read its CPU time. Since jdrly/gw2-on-mac#483 lock_enter() calls EnterCriticalSection through
 *    an x86-64 stub outside the exe that leaves two stale .text pointers (after NOPs and after an
 *    FF /4 jmp) below the real return address, and the sleeper alternates sleep_enter_a() and
 *    sleep_enter_b() into lock_enter(): the counters file has no stale pointer on any site line,
 *    and has separate lock_site pairs for (lock_enter, sleep_enter_a) and (lock_enter,
 *    sleep_enter_b), plus wake_site for (lock_leave, hold_leave). The main thread also runs a
 *    contended lock batch against an ABOVE_NORMAL partner while it is the active game thread, and
 *    game_lock_site / game_wake_site carry its (lock_enter, game_sleep_enter) and (lock_leave,
 *    game_wake_leave) pairs without the locker() workers' pairs. On each of the
 *    case's threads lock_wait is at least lock_sleep_guest and cpu_sys_ms is above 0, and the
 *    sleepers' lock_guest_ buckets add up to lock_sleep_guest. Every workers row of the request
 *    log starts at locker(), the last has the case's threads, and the rows' lock_sleep,
 *    lock_sleep_guest, alert_wake and server add up to the case's rows' in the counters file.
 * 3. events: a thread sets and resets an auto-reset event nobody waits on 1,000 times: event_set
 *    1,000, event_wake_none 1,000, event_wake 0, wake_none 0, wake_ms above 0. Then a setter sets an
 *    event 20 times, each time after its waiter said it is about to wait and 200 yields: event_set
 *    and event_wake with event_wake_none 20 a batch, wake_none 0, and event_wake above 0.
 * 4. waits: a thread waits on a semaphore at 0 1,000 times with a zero timeout and 100 times with
 *    1 ms: wait_poll 1,000 and wait_timed 100 a batch, wait_sleep and wait_ms above 0, its five
 *    wait_ buckets add up to wait_sleep, and its row's name is "-".
 * 5. name: a thread calls SetThreadDescription( L"gw2 timers name" ): its row ends in
 *    "start <its start routine> name gw2_timers_name".
 * 6. yield (jdrly/gw2-on-mac#342): a thread calls NtYieldExecution 1,000 times and
 *    NtDelayExecution with a zero timeout 100 times, each of which has to return STATUS_SUCCESS or
 *    STATUS_NO_YIELD_PERFORMED, then Sleep( 1 ) 500 times. Its row: yield at least 1,100, its five
 *    yield_ buckets add up to it, yield_ms above 0, and fewer than 500 yields more than 1,100.
 *    Since WineHQ's 48d67d3 a sleep with a timeout above 0 doesn't yield, and before it each
 *    Sleep( 1 ) yielded once.
 *
 * Then it waits for two more blocks in heat-requests-*.log, so that the second dump began after
 * the cases ended, and reads both files. Nothing a program can see says that a thread is asleep,
 * or that a timed wait reached its sleep before the deadline (a preempted one returns without it,
 * an interrupted one sleeps twice). So the counts that need a sleep or a wake are checked as above
 * 0, and a case whose counters don't show one yet runs again on new threads, a batch, up to
 * BATCHES in all; the checks add up the rows of all of a case's threads. Without counting it runs
 * each case once and checks only what the program itself sees.
 *
 * Prints "gw2 test timers: passed" and exits 0, or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <winternl.h>

#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0x00000000)
#endif
#ifndef STATUS_NO_YIELD_PERFORMED
#define STATUS_NO_YIELD_PERFORMED ((NTSTATUS)0x40000024)
#endif

#define RELEASES     20000
#define REQ_GAME     1000
#define REQ_A        3000
#define REQ_B        2000
#define LOCK_ROUNDS  50
#define YIELDS       200
#define NO_WAITER    1000
#define WAKE_ROUNDS  20
#define POLLS        1000
#define TIMED        100
#define NAME         L"gw2 timers name"
#define NAME_IN_LOG  "gw2_timers_name"
#define YIELD_CALLS  1000
#define ZERO_SLEEPS  100
#define SLEEPS       500
#define LIMIT_MS     10000
#define BATCHES      4

#define FAIL(...) do { \
        printf( "gw2 test timers: failed, line %d: ", __LINE__ ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        exit( 1 ); \
    } while (0)

static BOOL env_is( const char *name, const char *value )
{
    char buf[256];
    DWORD n = GetEnvironmentVariableA( name, buf, sizeof(buf) );
    return n && n < sizeof(buf) && !_stricmp( buf, value );
}

static HANDLE thread( LPTHREAD_START_ROUTINE func, void *arg, DWORD *tid )
{
    HANDLE h = CreateThread( NULL, 0, func, arg, 0, tid );
    if (!h) FAIL( "CreateThread: error %lu", GetLastError() );
    return h;
}

static HANDLE thread_above_normal( LPTHREAD_START_ROUTINE func, void *arg, DWORD *tid )
{
    HANDLE h = CreateThread( NULL, 0, func, arg, CREATE_SUSPENDED, tid );
    if (!h) FAIL( "CreateThread: error %lu", GetLastError() );
    if (!SetThreadPriority( h, THREAD_PRIORITY_ABOVE_NORMAL ))
        FAIL( "SetThreadPriority(ABOVE_NORMAL): error %lu", GetLastError() );
    if (ResumeThread( h ) == (DWORD)-1) FAIL( "ResumeThread: error %lu", GetLastError() );
    return h;
}

static void join( HANDLE h, const char *what )
{
    DWORD code;
    if (WaitForSingleObject( h, 30000 ) != WAIT_OBJECT_0) FAIL( "%s didn't end in 30 s", what );
    if (!GetExitCodeThread( h, &code ) || code) FAIL( "%s ended with %lu", what, code );
    CloseHandle( h );
}

/* yields until *value is want; FALSE after LIMIT_MS (a guard: the other side is stuck) */
static BOOL until( volatile LONG *value, LONG want )
{
    DWORD start = GetTickCount();
    while (*value != want)
    {
        SwitchToThread();
        if (GetTickCount() - start > LIMIT_MS) return FALSE;
    }
    return TRUE;
}

/* jdrly/gw2-on-mac#365: <f>_starts[], a start routine per batch for the cases that may run again.
 * Their threads then don't pile up on one start, and case 2's are the only ones that share a
 * start: the request log's workers row follows them. Each routine stores its batch's number
 * before it calls <f>, so no two have the same code and a linker can't fold them into one. The
 * store is interlocked: a case's two threads may make theirs at once. */
static volatile LONG batch_started;
#define BATCH_STARTS(f) \
    static DWORD WINAPI f##_1( void *arg ) { InterlockedExchange( &batch_started, 1 ); return f( arg ); } \
    static DWORD WINAPI f##_2( void *arg ) { InterlockedExchange( &batch_started, 2 ); return f( arg ); } \
    static DWORD WINAPI f##_3( void *arg ) { InterlockedExchange( &batch_started, 3 ); return f( arg ); } \
    static DWORD WINAPI f##_4( void *arg ) { InterlockedExchange( &batch_started, 4 ); return f( arg ); } \
    static const LPTHREAD_START_ROUTINE f##_starts[BATCHES] = { f##_1, f##_2, f##_3, f##_4 };
typedef char batch_starts_are_four[BATCHES == 4 ? 1 : -1];

static void yields(void)
{
    int i;
    for (i = 0; i < YIELDS; i++) SwitchToThread();
}

/* 1: requests */

static BOOL ask( int n )
{
    DWORD code;
    while (n--) if (!GetExitCodeThread( GetCurrentThread(), &code ) || code != STILL_ACTIVE) return FALSE;
    return TRUE;
}

/* a start routine each, so that only case 2's threads share one (jdrly/gw2-on-mac#365) */
static DWORD WINAPI requester_a( void *arg )
{
    return !ask( REQ_A );
}

static DWORD WINAPI requester_b( void *arg )
{
    return !ask( REQ_B );
}

static DWORD req_a, req_b;

static void test_requests(void)
{
    HANDLE a = thread( requester_a, NULL, &req_a ), b = thread( requester_b, NULL, &req_b );

    if (!ask( REQ_GAME )) FAIL( "GetExitCodeThread: error %lu", GetLastError() );
    join( a, "requester A" );
    join( b, "requester B" );
}

/* 2: lock, a batch at a time */

static CRITICAL_SECTION cs, game_cs;
static volatile LONG lock_go, lock_done, lock_finished;
static volatile LONG game_go, game_done;
static DWORD lock_holders[BATCHES], lock_sleepers[BATCHES];
static int lock_batches, game_lock_batches;
static HANDLE lock_park;              /* with counting: set once two dumps ran after a batch's rounds */
static char req_log[MAX_PATH * 2];    /* with counting: heat-requests-<pid>.log */

static void await_dumps( const char *path, int count );

/* jdrly/gw2-on-mac#483: pointers into .text whose preceding bytes are NOT an x86-64 call
 * instruction (8 NOPs, and an FF /4 jmp rax). heat_site() must skip both. */
static __attribute__((noinline)) const void *stale_nop_ptr(void)
{
    const void *p;
    __asm__(
        "jmp 1f\n\t"
        ".byte 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90\n"
        "0:\n\t"
        "nop\n"
        "1:\n\t"
        "lea 0b(%%rip), %0"
        : "=r"(p)
    );
    return p;
}

static __attribute__((noinline)) const void *stale_jmp_ptr(void)
{
    const void *p;
    __asm__(
        "jmp 1f\n\t"
        ".byte 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0xff, 0xe0\n"
        "0:\n\t"
        "nop\n"
        "1:\n\t"
        "lea 0b(%%rip), %0"
        : "=r"(p)
    );
    return p;
}

typedef void (WINAPI *enter_cs_fn)( CRITICAL_SECTION * );
typedef void (*enter_stub_fn)( CRITICAL_SECTION *, enter_cs_fn, const void *, const void * );

/* x86-64 stub copied into a VirtualAlloc'd page (outside the exe's code section, like an addon's
 * critical-section hook): leaves two stale .text pointers below the real return address before
 * calling EnterCriticalSection(rcx). Win64 ABI: rcx=cs, rdx=fn, r8=stale1, r9=stale2. */
static const unsigned char enter_stub_code[] = {
    0x48, 0x83, 0xec, 0x38,        /* sub rsp, 0x38 (shadow + 2 locals + 16-byte align) */
    0x4c, 0x89, 0x44, 0x24, 0x20,  /* mov [rsp+0x20], r8  (stale_nop) */
    0x4c, 0x89, 0x4c, 0x24, 0x28,  /* mov [rsp+0x28], r9  (stale_jmp) */
    0xff, 0xd2,                    /* call rdx            (EnterCriticalSection) */
    0x48, 0x83, 0xc4, 0x38,        /* add rsp, 0x38 */
    0xc3                           /* ret */
};
static enter_stub_fn enter_stub;
static enter_cs_fn pEnterCriticalSection;
static const void *stale_nop, *stale_jmp;

static void init_enter_stub(void)
{
    void *mem = VirtualAlloc( NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE );

    if (!mem) FAIL( "VirtualAlloc: error %lu", GetLastError() );
    memcpy( mem, enter_stub_code, sizeof(enter_stub_code) );
    FlushInstructionCache( GetCurrentProcess(), mem, sizeof(enter_stub_code) );
    enter_stub = (enter_stub_fn)mem;
    pEnterCriticalSection = (enter_cs_fn)GetProcAddress( GetModuleHandleA( "kernel32.dll" ), "EnterCriticalSection" );
    if (!pEnterCriticalSection) FAIL( "kernel32 has no EnterCriticalSection" );
    stale_nop = stale_nop_ptr();
    stale_jmp = stale_jmp_ptr();
}

/* Clears 256 bytes of unused stack below the caller's frame so no stale valid return address from
 * an earlier sibling call sits in lock_enter()'s/lock_leave()'s uninitialized shadow space. */
static __attribute__((noinline)) void scrub_stack(void)
{
    volatile ULONG_PTR buf[32];
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(buf); i++) buf[i] = 0;
    __asm__ __volatile__( "" : : "r"(buf) : "memory" );
}

#define LOCK_FUNC_SIZE 128  /* each aligned(128) site function below fits well within 128 bytes */

static volatile LONG site_tag;

/* Each call into the critical section and each caller wrapper has an aligned(128) function of its
 * own, so the log's two-address sites can be told apart cleanly (jdrly/gw2-on-mac#365, #483). The
 * empty asm after each call keeps the return address in the function: no tail call. */
static __attribute__((noinline, aligned(128))) void lock_enter( CRITICAL_SECTION *c )
{
    enter_stub( c, pEnterCriticalSection, stale_nop, stale_jmp );
    __asm__ __volatile__( "" ::: "memory" );
}

static __attribute__((noinline, aligned(128))) void lock_leave( CRITICAL_SECTION *c )
{
    LeaveCriticalSection( c );
    __asm__ __volatile__( "" ::: "memory" );
}

static __attribute__((noinline, aligned(128))) void sleep_enter_a( CRITICAL_SECTION *c )
{
    InterlockedExchange( &site_tag, 1 );
    scrub_stack();
    lock_enter( c );
    __asm__ __volatile__( "" ::: "memory" );
}

static __attribute__((noinline, aligned(128))) void sleep_enter_b( CRITICAL_SECTION *c )
{
    InterlockedExchange( &site_tag, 2 );
    scrub_stack();
    lock_enter( c );
    __asm__ __volatile__( "" ::: "memory" );
}

static __attribute__((noinline, aligned(128))) void hold_leave( CRITICAL_SECTION *c )
{
    InterlockedExchange( &site_tag, 3 );
    scrub_stack();
    lock_leave( c );
    __asm__ __volatile__( "" ::: "memory" );
}

static __attribute__((noinline, aligned(128))) void game_sleep_enter( CRITICAL_SECTION *c )
{
    InterlockedExchange( &site_tag, 4 );
    scrub_stack();
    lock_enter( c );
    __asm__ __volatile__( "" ::: "memory" );
}

static __attribute__((noinline, aligned(128))) void game_wake_leave( CRITICAL_SECTION *c )
{
    InterlockedExchange( &site_tag, 5 );
    scrub_stack();
    lock_leave( c );
    __asm__ __volatile__( "" ::: "memory" );
}

static DWORD hold(void)
{
    DWORD start;
    LONG r;

    for (r = 1; r <= LOCK_ROUNDS; r++)
    {
        lock_enter( &cs );
        InterlockedExchange( &lock_go, r );
        /* the sleeper's EnterCriticalSection raised the count: it waits for this thread */
        for (start = GetTickCount(); *(volatile LONG *)&cs.LockCount < 1;)
        {
            SwitchToThread();
            if (GetTickCount() - start > LIMIT_MS) return 2;
        }
        yields();
        hold_leave( &cs );
        if (!until( &lock_done, r )) return 3;
    }
    return 0;
}

static DWORD sleep_on(void)
{
    LONG r;

    for (r = 1; r <= LOCK_ROUNDS; r++)
    {
        if (!until( &lock_go, r )) return 2;
        if (r & 1) sleep_enter_a( &cs );
        else sleep_enter_b( &cs );
        lock_leave( &cs );
        InterlockedExchange( &lock_done, r );
    }
    return 0;
}

/* The holder (<arg> not NULL) and the sleeper start here, so that the request log's workers row
 * follows the two. Both run at ABOVE_NORMAL (like GW2's job workers) so WINE_HEAT_GAME_PRIO's rule
 * leaves them out of game_lock_site/game_wake_site. With counting each stays after its rounds
 * until a dump has read its CPU time. */
static DWORD WINAPI locker( void *arg )
{
    DWORD ret = arg ? hold() : sleep_on();

    InterlockedIncrement( &lock_finished );
    if (lock_park && WaitForSingleObject( lock_park, 60000 ) != WAIT_OBJECT_0) return 4;
    return ret;
}

static void lock_batch(void)
{
    DWORD start;
    HANDLE h, s;

    lock_go = lock_done = lock_finished = 0;
    InitializeCriticalSection( &cs );
    if (lock_park) ResetEvent( lock_park );
    h = thread_above_normal( locker, (void *)1, &lock_holders[lock_batches] );
    s = thread_above_normal( locker, NULL, &lock_sleepers[lock_batches] );
    if (lock_park)
    {
        for (start = GetTickCount(); lock_finished < 2; Sleep( 1 ))
            if (GetTickCount() - start > 30000) FAIL( "the lock case's threads didn't end their rounds in 30 s" );
        await_dumps( req_log, 2 );
        SetEvent( lock_park );
    }
    join( h, "the holder" );
    join( s, "the sleeper" );
    DeleteCriticalSection( &cs );
    lock_batches++;
}

/* Partner for the game-thread lock batch: runs at ABOVE_NORMAL with a start routine per batch so
 * it neither competes for game_tid nor creates a workers row. */
static DWORD WINAPI game_lock_partner( void *arg )
{
    DWORD start;
    LONG r;

    /* phase 1: partner holds game_cs so the main (game) thread sleeps in game_sleep_enter() */
    for (r = 1; r <= LOCK_ROUNDS; r++)
    {
        EnterCriticalSection( &game_cs );
        InterlockedExchange( &game_go, r );
        for (start = GetTickCount(); *(volatile LONG *)&game_cs.LockCount < 1;)
        {
            SwitchToThread();
            if (GetTickCount() - start > LIMIT_MS) return 2;
        }
        yields();
        LeaveCriticalSection( &game_cs );
        if (!until( &game_done, r )) return 3;
    }
    /* phase 2: main (game) thread holds game_cs and wakes partner in game_wake_leave() */
    for (r = LOCK_ROUNDS + 1; r <= 2 * LOCK_ROUNDS; r++)
    {
        if (!until( &game_go, r )) return 4;
        EnterCriticalSection( &game_cs );
        LeaveCriticalSection( &game_cs );
        InterlockedExchange( &game_done, r );
    }
    return 0;
}

BATCH_STARTS(game_lock_partner)

static BOOL successor;

static void game_lock_batch( BOOL counting )
{
    DWORD start;
    HANDLE p;
    LONG r;

    /* On a retry batch after earlier helper threads exited, burn a short burst of CPU and wait
     * past one 500 ms watcher tick so main is definitely selected as the active game thread. */
    if (counting && game_lock_batches > 0)
    {
        LARGE_INTEGER freq, t0, t1;
        QueryPerformanceFrequency( &freq );
        QueryPerformanceCounter( &t0 );
        do { QueryPerformanceCounter( &t1 ); } while ((t1.QuadPart - t0.QuadPart) * 1000 < freq.QuadPart * 25);
        Sleep( 600 );
    }

    game_go = game_done = 0;
    InitializeCriticalSection( &game_cs );
    p = thread_above_normal( game_lock_partner_starts[game_lock_batches], NULL, NULL );
    for (r = 1; r <= LOCK_ROUNDS; r++)
    {
        if (!until( &game_go, r )) FAIL( "game_lock phase 1 timed out at round %ld", r );
        if (successor) sleep_enter_a( &game_cs );
        else game_sleep_enter( &game_cs );
        LeaveCriticalSection( &game_cs );
        InterlockedExchange( &game_done, r );
    }
    for (r = LOCK_ROUNDS + 1; r <= 2 * LOCK_ROUNDS; r++)
    {
        EnterCriticalSection( &game_cs );
        InterlockedExchange( &game_go, r );
        for (start = GetTickCount(); *(volatile LONG *)&game_cs.LockCount < 1;)
        {
            SwitchToThread();
            if (GetTickCount() - start > LIMIT_MS) FAIL( "game_lock phase 2 timed out waiting for partner at round %ld", r );
        }
        yields();
        if (successor) hold_leave( &game_cs );
        else game_wake_leave( &game_cs );
        if (!until( &game_done, r )) FAIL( "game_lock phase 2 timed out waiting for done at round %ld", r );
    }
    join( p, "the game-lock partner" );
    DeleteCriticalSection( &game_cs );
    game_lock_batches++;
}

/* 3: events */

static HANDLE wake_event;
static volatile LONG wake_ready, wake_done;
static DWORD event_alone, event_setters[BATCHES];
static int wake_batches;

static DWORD WINAPI set_alone( void *arg )
{
    HANDLE ev = CreateEventW( NULL, FALSE, FALSE, NULL );
    int i;

    if (!ev) return 2;
    for (i = 0; i < NO_WAITER; i++) if (!SetEvent( ev ) || !ResetEvent( ev )) return 3;
    CloseHandle( ev );
    return 0;
}

static void test_alone(void)
{
    join( thread( set_alone, NULL, &event_alone ), "the setter without a waiter" );
}

static DWORD WINAPI event_waiter( void *arg )
{
    LONG r;

    for (r = 1; r <= WAKE_ROUNDS; r++)
    {
        InterlockedExchange( &wake_ready, r );
        if (WaitForSingleObject( wake_event, LIMIT_MS ) != WAIT_OBJECT_0) return 2;
        InterlockedExchange( &wake_done, r );
    }
    return 0;
}

static DWORD WINAPI set_waited( void *arg )
{
    LONG r;

    for (r = 1; r <= WAKE_ROUNDS; r++)
    {
        if (!until( &wake_ready, r )) return 2;
        yields();  /* the waiter can go to sleep */
        if (!SetEvent( wake_event )) return 3;
        if (!until( &wake_done, r )) return 4;
    }
    return 0;
}

BATCH_STARTS(event_waiter)
BATCH_STARTS(set_waited)

static void wake_batch(void)
{
    HANDLE w, s;

    wake_ready = wake_done = 0;
    if (!(wake_event = CreateEventW( NULL, FALSE, FALSE, NULL ))) FAIL( "CreateEvent: error %lu", GetLastError() );
    w = thread( event_waiter_starts[wake_batches], NULL, NULL );
    s = thread( set_waited_starts[wake_batches], NULL, &event_setters[wake_batches] );
    join( w, "the event's waiter" );
    join( s, "the setter with a waiter" );
    CloseHandle( wake_event );
    wake_batches++;
}

/* 4: waits */

static DWORD waiters[BATCHES];
static int wait_batches;

static DWORD WINAPI waiter( void *arg )
{
    HANDLE sem = CreateSemaphoreW( NULL, 0, 1, NULL );
    int i;

    if (!sem) return 2;
    for (i = 0; i < POLLS; i++) if (WaitForSingleObject( sem, 0 ) != WAIT_TIMEOUT) return 3;
    for (i = 0; i < TIMED; i++) if (WaitForSingleObject( sem, 1 ) != WAIT_TIMEOUT) return 4;
    CloseHandle( sem );
    return 0;
}

BATCH_STARTS(waiter)

static void wait_batch(void)
{
    join( thread( waiter_starts[wait_batches], NULL, &waiters[wait_batches] ), "the waiter" );
    wait_batches++;
}

/* 5: name */

static DWORD name_tid;

static DWORD WINAPI named( void *arg )
{
    HRESULT (WINAPI *set)( HANDLE, const WCHAR * ) =
        (void *)GetProcAddress( GetModuleHandleW( L"kernel32.dll" ), "SetThreadDescription" );

    if (!set) return 2;
    return FAILED( set( GetCurrentThread(), NAME ) ) ? 3 : 0;
}

static void test_name(void)
{
    join( thread( named, NULL, &name_tid ), "the named thread" );
}

/* 6: yield */

static NTSTATUS (WINAPI *pNtYieldExecution)(void);
static NTSTATUS (WINAPI *pNtDelayExecution)( BOOLEAN, const LARGE_INTEGER * );
static DWORD yielder_tid;
static int yields_done, yields_none;  /* STATUS_SUCCESS and STATUS_NO_YIELD_PERFORMED */
static NTSTATUS yield_other;          /* the first status that is neither */

static BOOL yield_status( NTSTATUS status )
{
    if (status == STATUS_SUCCESS) yields_done++;
    else if (status == STATUS_NO_YIELD_PERFORMED) yields_none++;
    else
    {
        yield_other = status;
        return FALSE;
    }
    return TRUE;
}

static DWORD WINAPI yielder( void *arg )
{
    LARGE_INTEGER zero;
    int i;

    zero.QuadPart = 0;
    for (i = 0; i < YIELD_CALLS; i++) if (!yield_status( pNtYieldExecution() )) return 2;
    for (i = 0; i < ZERO_SLEEPS; i++) if (!yield_status( pNtDelayExecution( FALSE, &zero ) )) return 3;
    for (i = 0; i < SLEEPS; i++) Sleep( 1 );
    return 0;
}

static void test_yield(void)
{
    HMODULE ntdll = GetModuleHandleA( "ntdll.dll" );
    HANDLE h;
    DWORD code;

    pNtYieldExecution = (void *)GetProcAddress( ntdll, "NtYieldExecution" );
    pNtDelayExecution = (void *)GetProcAddress( ntdll, "NtDelayExecution" );
    if (!pNtYieldExecution || !pNtDelayExecution) FAIL( "ntdll has no NtYieldExecution or NtDelayExecution" );
    h = thread( yielder, NULL, &yielder_tid );
    if (WaitForSingleObject( h, 30000 ) != WAIT_OBJECT_0) FAIL( "the yielder didn't end in 30 s" );
    if (!GetExitCodeThread( h, &code )) FAIL( "GetExitCodeThread: error %lu", GetLastError() );
    CloseHandle( h );
    printf( "gw2 test timers: yield: %d of %d calls returned STATUS_SUCCESS, %d STATUS_NO_YIELD_PERFORMED\n",
            yields_done, YIELD_CALLS + ZERO_SLEEPS, yields_none );
    if (code == 2 || code == 3)
        FAIL( "%s returned %#lx", code == 2 ? "NtYieldExecution" : "NtDelayExecution with a zero timeout",
              (unsigned long)yield_other );
    if (code) FAIL( "the yielder ended with %lu", code );
}

/* the logs */

static char heat_text[1 << 20];

/* $WINE_HEAT_LOG/<pattern>'s first match into <path>; with <skip>, matches starting with it don't count */
static BOOL find_log( const char *pattern, const char *skip, char *path, size_t size )
{
    char dir[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE find;
    BOOL found = FALSE;

    if (!GetEnvironmentVariableA( "WINE_HEAT_LOG", dir, sizeof(dir) )) FAIL( "WINE_HEAT_LOG isn't set" );
    snprintf( path, size, "Z:%s/%s", dir, pattern );
    if ((find = FindFirstFileA( path, &fd )) == INVALID_HANDLE_VALUE) return FALSE;
    do
    {
        if (skip && !strncmp( fd.cFileName, skip, strlen( skip ) )) continue;
        snprintf( path, size, "Z:%s/%s", dir, fd.cFileName );
        found = TRUE;
    } while (!found && FindNextFileA( find, &fd ));
    FindClose( find );
    return found;
}

static DWORD log_size( const char *path )
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExA( path, GetFileExInfoStandard, &data )) FAIL( "can't read %s: error %lu", path, GetLastError() );
    return data.nFileSizeLow;
}

/* With two blocks I know the second dump began after the cases ended. */
static void await_dumps( const char *path, int count )
{
    DWORD size = log_size( path ), start = GetTickCount();
    int n;

    for (n = 0; n < count; n++)
    {
        DWORD before = size;
        while ((size = log_size( path )) == before)
        {
            if (GetTickCount() - start > 20000) FAIL( "%d new blocks in %s after 20 s, wanted %d", n, path, count );
            Sleep( 20 );
        }
    }
}

/* the counters file, whole: heat.c truncates and rewrites it every 5 s */
static void load_heat(void)
{
    char path[MAX_PATH * 2];
    DWORD start = GetTickCount();
    size_t len;
    FILE *f;

    for (;;)
    {
        if (!find_log( "heat-*.log", "heat-requests-", path, sizeof(path) )) FAIL( "no heat-<pid>.log" );
        len = 0;
        if ((f = fopen( path, "r" )))
        {
            len = fread( heat_text, 1, sizeof(heat_text) - 1, f );
            fclose( f );
        }
        heat_text[len] = 0;
        if (len && heat_text[len - 1] == '\n' && strstr( heat_text, "\ntotal " )) return;
        if (GetTickCount() - start > 10000) FAIL( "no complete %s in 10 s", path );
        Sleep( 20 );
    }
}

/* thread <tid>'s line in the counters file, up to its newline */
static const char *row( DWORD tid, size_t *len )
{
    char want[32];
    const char *line;

    snprintf( want, sizeof(want), "\nthread %04lx ", tid );
    if (!(line = strstr( heat_text, want ))) FAIL( "no row for thread %04lx", tid );
    line++;
    *len = strcspn( line, "\n" );
    return line;
}

/* the text after " <name> " in <line> of <len>, or NULL */
static const char *value( const char *line, size_t len, const char *name )
{
    char key[64];
    size_t n = snprintf( key, sizeof(key), " %s ", name );
    const char *p = strstr( line, key );

    return p && p < line + len ? p + n : NULL;
}

static long long counter( DWORD tid, const char *name )
{
    size_t len;
    const char *line = row( tid, &len ), *v = value( line, len, name );
    if (!v) FAIL( "no %s in the row of thread %04lx", name, tid );
    return _atoi64( v );
}

static double timer( DWORD tid, const char *name )
{
    size_t len;
    const char *line = row( tid, &len ), *v = value( line, len, name );
    if (!v) FAIL( "no %s in the row of thread %04lx", name, tid );
    return atof( v );
}

/* <prefix>_5us ... <prefix>_long of thread <tid>, added up */
static long long buckets( DWORD tid, const char *prefix )
{
    static const char * const lengths[] = { "5us", "20us", "100us", "1ms", "long" };
    char name[32];
    long long sum = 0;
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(lengths); i++)
    {
        snprintf( name, sizeof(name), "%s_%s", prefix, lengths[i] );
        sum += counter( tid, name );
    }
    return sum;
}

/* counter <name>, timer <name> and the <prefix>_ buckets of the <n> threads <tids>, added up */
static long long sum( const DWORD *tids, int n, const char *name )
{
    long long total = 0;
    while (n--) total += counter( tids[n], name );
    return total;
}

static double sum_ms( const DWORD *tids, int n, const char *name )
{
    double total = 0;
    while (n--) total += timer( tids[n], name );
    return total;
}

static long long sum_buckets( const DWORD *tids, int n, const char *prefix )
{
    long long total = 0;
    while (n--) total += buckets( tids[n], prefix );
    return total;
}

/* sum of counts on "<kind> <addr> <caller> <n>" lines whose <addr> is inside <func> and whose
 * <caller> is inside <caller_func> (any caller when <caller_func> is NULL) */
static long long site_pair( const char *kind, const void *func, const void *caller_func )
{
    ULONG_PTR lo = (ULONG_PTR)func, clo = (ULONG_PTR)caller_func, addr, caller;
    const char *p = heat_text;
    char key[32], *end;
    size_t n = snprintf( key, sizeof(key), "\n%s ", kind );
    long long total = 0;

    while ((p = strstr( p, key )))
    {
        p += n;
        addr = (ULONG_PTR)_strtoui64( p, &end, 16 );
        if (end == p || *end != ' ') FAIL( "bad %s line (addr)", kind );
        p = end + 1;
        caller = (ULONG_PTR)_strtoui64( p, &end, 16 );
        if (end == p || *end != ' ') FAIL( "bad %s line (caller)", kind );
        if (addr >= lo && addr < lo + LOCK_FUNC_SIZE &&
            (!caller_func || (caller >= clo && caller < clo + LOCK_FUNC_SIZE)))
            total += _atoi64( end + 1 );
    }
    return total;
}

/* whether the counters show the sleeps and wakes each case needs */
static BOOL lock_seen(void)
{
    return sum( lock_sleepers, lock_batches, "lock_sleep" ) > 0 && sum_ms( lock_sleepers, lock_batches, "lock_ms" ) > 0 &&
           sum( lock_holders, lock_batches, "alert_wake" ) > 0 && sum_ms( lock_holders, lock_batches, "alert_ms" ) > 0 &&
           site_pair( "lock_site", lock_enter, sleep_enter_a ) > 0 &&
           site_pair( "lock_site", lock_enter, sleep_enter_b ) > 0 &&
           site_pair( "wake_site", lock_leave, hold_leave ) > 0;
}

static BOOL game_lock_seen(void)
{
    return site_pair( "game_lock_site", lock_enter, game_sleep_enter ) > 0 &&
           site_pair( "game_wake_site", lock_leave, game_wake_leave ) > 0;
}

static BOOL wake_seen(void)
{
    return sum( event_setters, wake_batches, "event_wake" ) > 0;
}

static BOOL wait_seen(void)
{
    return sum( waiters, wait_batches, "wait_sleep" ) > 0 && sum_ms( waiters, wait_batches, "wait_ms" ) > 0;
}

/* the start and name at the end of thread <tid>'s row */
static void start_and_name( DWORD tid, ULONG_PTR *start, char *name, size_t size )
{
    size_t len;
    const char *line = row( tid, &len ), *s = value( line, len, "start" ), *n = value( line, len, "name" );

    if (!s || !n) FAIL( "no start or name in the row of thread %04lx", tid );
    if (n + strcspn( n, " \n" ) != line + len) FAIL( "the row of thread %04lx doesn't end in its name", tid );
    *start = (ULONG_PTR)_strtoui64( s, NULL, 16 );
    snprintf( name, size, "%.*s", (int)strcspn( n, " \n" ), n );
}

/* Prints every site line, checks its 3-field format, and rejects stale code pointers (#483). */
static void check_site_lines(void)
{
    static const char * const kinds[] = { "lock_site", "wake_site", "game_lock_site", "game_wake_site" };
    const char *p;
    unsigned int k;

    for (p = heat_text; (p = strstr( p, "\n" )) && *++p;)
    {
        for (k = 0; k < ARRAYSIZE(kinds); k++)
        {
            size_t kn = strlen( kinds[k] );
            ULONG_PTR addr, caller;
            long long count;
            char *end;
            const char *q;

            if (strncmp( p, kinds[k], kn ) || p[kn] != ' ') continue;
            printf( "gw2 test timers: %.*s\n", (int)strcspn( p, "\n" ), p );
            q = p + kn + 1;
            addr = (ULONG_PTR)_strtoui64( q, &end, 16 );
            if (end == q || *end != ' ' || !addr) FAIL( "bad %s addr: %.*s", kinds[k], (int)strcspn( p, "\n" ), p );
            q = end + 1;
            caller = (ULONG_PTR)_strtoui64( q, &end, 16 );
            if (end == q || *end != ' ') FAIL( "bad %s caller: %.*s", kinds[k], (int)strcspn( p, "\n" ), p );
            q = end + 1;
            count = strtoll( q, &end, 10 );
            if (end == q || (*end != '\n' && *end != '\0') || count <= 0)
                FAIL( "bad %s count: %.*s", kinds[k], (int)strcspn( p, "\n" ), p );
            if (addr == (ULONG_PTR)stale_nop || caller == (ULONG_PTR)stale_nop ||
                addr == (ULONG_PTR)stale_jmp || caller == (ULONG_PTR)stale_jmp)
                FAIL( "%s logged stale code pointer %#llx / %#llx (stale_nop=%p stale_jmp=%p)",
                      kinds[k], (unsigned long long)addr, (unsigned long long)caller, stale_nop, stale_jmp );
            break;
        }
    }
}

/* case 2's lines of jdrly/gw2-on-mac#365 and #483: sites, game sites, CPU time, and lock_wait */
static void check_lock_365(void)
{
    long long lock_a, lock_b, lock_game, wake_hold, wake_game;
    long long game_lock, game_lock_a, game_lock_b, game_wake, game_wake_hold;
    long long wait, guest;
    double user, sys;
    int i, j;

    check_site_lines();
    lock_a = site_pair( "lock_site", lock_enter, sleep_enter_a );
    lock_b = site_pair( "lock_site", lock_enter, sleep_enter_b );
    lock_game = site_pair( "lock_site", lock_enter, game_sleep_enter );
    wake_hold = site_pair( "wake_site", lock_leave, hold_leave );
    wake_game = site_pair( "wake_site", lock_leave, game_wake_leave );
    game_lock = site_pair( "game_lock_site", lock_enter, game_sleep_enter );
    game_lock_a = site_pair( "game_lock_site", lock_enter, sleep_enter_a );
    game_lock_b = site_pair( "game_lock_site", lock_enter, sleep_enter_b );
    game_wake = site_pair( "game_wake_site", lock_leave, game_wake_leave );
    game_wake_hold = site_pair( "game_wake_site", lock_leave, hold_leave );
    printf( "gw2 test timers: lock sites: lock_enter(%p) from a(%p)=%lld b(%p)=%lld game(%p)=%lld; "
            "wake_site lock_leave(%p) from hold(%p)=%lld game(%p)=%lld; "
            "game_lock_site game=%lld a=%lld b=%lld; game_wake_site game=%lld hold=%lld; "
            "stale_nop=%p stale_jmp=%p; "
            "the sleepers' lock_sleep_guest %lld buckets %lld lock_guest_ms %.3f\n",
            lock_enter, sleep_enter_a, lock_a, sleep_enter_b, lock_b, game_sleep_enter, lock_game,
            lock_leave, hold_leave, wake_hold, game_wake_leave, wake_game,
            game_lock, game_lock_a, game_lock_b, game_wake, game_wake_hold, stale_nop, stale_jmp,
            sum( lock_sleepers, lock_batches, "lock_sleep_guest" ), sum_buckets( lock_sleepers, lock_batches, "lock_guest" ),
            sum_ms( lock_sleepers, lock_batches, "lock_guest_ms" ) );
    if (!lock_a) FAIL( "no lock_site pair (lock_enter, sleep_enter_a)" );
    if (!lock_b) FAIL( "no lock_site pair (lock_enter, sleep_enter_b)" );
    if (!lock_game) FAIL( "no lock_site pair (lock_enter, game_sleep_enter)" );
    if (!wake_hold) FAIL( "no wake_site pair (lock_leave, hold_leave)" );
    if (!wake_game) FAIL( "no wake_site pair (lock_leave, game_wake_leave)" );
    if (!game_lock) FAIL( "no game_lock_site pair (lock_enter, game_sleep_enter)" );
    if (game_lock_a || game_lock_b) FAIL( "worker lock_site leaked into game_lock_site (a=%lld b=%lld)", game_lock_a, game_lock_b );
    if (!game_wake) FAIL( "no game_wake_site pair (lock_leave, game_wake_leave)" );
    if (game_wake_hold) FAIL( "worker wake_site leaked into game_wake_site (hold=%lld)", game_wake_hold );
    if (sum_buckets( lock_sleepers, lock_batches, "lock_guest" ) != sum( lock_sleepers, lock_batches, "lock_sleep_guest" ))
        FAIL( "the lock_guest buckets don't add up to lock_sleep_guest" );
    for (i = 0; i < lock_batches; i++)
    {
        const DWORD two[2] = { lock_holders[i], lock_sleepers[i] };

        for (j = 0; j < 2; j++)
        {
            wait = counter( two[j], "lock_wait" );
            guest = counter( two[j], "lock_sleep_guest" );
            user = timer( two[j], "cpu_user_ms" );
            sys = timer( two[j], "cpu_sys_ms" );
            printf( "gw2 test timers: lock, batch %d, the %s %04lx: lock_wait %lld lock_sleep_guest %lld lock_sleep %lld "
                    "cpu_user_ms %.3f cpu_sys_ms %.3f\n", i + 1, j ? "sleeper" : "holder", two[j], wait, guest,
                    counter( two[j], "lock_sleep" ), user, sys );
            if (wait < guest) FAIL( "thread %04lx: lock_wait %lld under lock_sleep_guest %lld", two[j], wait, guest );
            if (sys <= 0) FAIL( "thread %04lx: cpu_sys_ms %.3f", two[j], sys );
        }
    }
}

static long long field( const char *line, const char *name );

/* the request log's workers rows: all of locker(), and together what the case's rows have
 * (jdrly/gw2-on-mac#365) */
static void check_workers( const char *path )
{
    static const char * const names[] = { "lock_sleep", "lock_sleep_guest", "alert_wake", "server" };
    static char line[16384];
    long long rows = 0, threads = 0, got[ARRAYSIZE(names)] = {0}, want;
    ULONG_PTR start;
    double sys = 0;
    unsigned int k;
    const char *p;
    FILE *f;

    if (!(f = fopen( path, "r" ))) FAIL( "can't open %s", path );
    while (fgets( line, sizeof(line), f ))
    {
        if (strncmp( line, "workers start ", 14 )) continue;
        start = (ULONG_PTR)_strtoui64( line + 14, NULL, 16 );
        if (start != (ULONG_PTR)locker)
            FAIL( "a workers row starts at %#llx, not at locker() %p: %s", (unsigned long long)start, locker, line );
        rows++;
        threads = field( line, "threads" );
        for (k = 0; k < ARRAYSIZE(names); k++) got[k] += field( line, names[k] );
        if ((p = strstr( line, " cpu_sys_ms " ))) sys += atof( p + 12 );
    }
    fclose( f );
    printf( "gw2 test timers: workers: %lld rows, the last with %lld threads; lock_sleep %lld lock_sleep_guest %lld "
            "alert_wake %lld server %lld cpu_sys_ms %.3f\n", rows, threads, got[0], got[1], got[2], got[3], sys );
    if (!rows) FAIL( "no workers row in %s", path );
    if (threads != 2 * lock_batches) FAIL( "the last workers row has %lld threads, not %d", threads, 2 * lock_batches );
    for (k = 0; k < ARRAYSIZE(names); k++)
    {
        want = sum( lock_holders, lock_batches, names[k] ) + sum( lock_sleepers, lock_batches, names[k] );
        if (got[k] != want) FAIL( "the workers rows add up to %s %lld, the case's rows to %lld", names[k], got[k], want );
    }
    if (sys <= 0) FAIL( "the workers rows have no cpu_sys_ms" );
}

/* every case's checks, on the counters file as load_heat() read it last */
static void check_heat(void)
{
    long long sleeps, alerts, woke, set, wake, none, n;
    char name[64];
    ULONG_PTR start;

    /* 2 */
    sleeps = sum( lock_sleepers, lock_batches, "lock_sleep" );
    alerts = sum( lock_holders, lock_batches, "alert" );
    woke = sum( lock_holders, lock_batches, "alert_wake" );
    printf( "gw2 test timers: lock, %d batches: the sleepers' lock_sleep %lld lock_ms %.3f buckets %lld; the holders' "
            "alert %lld alert_wake %lld alert_ms %.3f\n", lock_batches, sleeps, sum_ms( lock_sleepers, lock_batches, "lock_ms" ),
            sum_buckets( lock_sleepers, lock_batches, "lock" ), alerts, woke, sum_ms( lock_holders, lock_batches, "alert_ms" ) );
    if (sum_buckets( lock_sleepers, lock_batches, "lock" ) != sleeps) FAIL( "the lock buckets don't add up to lock_sleep" );
    if (alerts < woke) FAIL( "the holders: alert %lld, alert_wake %lld", alerts, woke );
    if (!lock_seen()) FAIL( "no lock sleep with its time, or no alert wake with its time, in %d batches", lock_batches );
    check_lock_365();

    /* 3 */
    set = sum( event_setters, wake_batches, "event_set" );
    wake = sum( event_setters, wake_batches, "event_wake" );
    none = sum( event_setters, wake_batches, "event_wake_none" );
    printf( "gw2 test timers: events: alone event_set %lld event_wake %lld event_wake_none %lld wake_none %lld wake_ms %.3f; "
            "with a waiter, %d batches: event_set %lld event_wake %lld event_wake_none %lld wake_none %lld\n",
            counter( event_alone, "event_set" ), counter( event_alone, "event_wake" ), counter( event_alone, "event_wake_none" ),
            counter( event_alone, "wake_none" ), timer( event_alone, "wake_ms" ), wake_batches, set, wake, none,
            sum( event_setters, wake_batches, "wake_none" ) );
    if (counter( event_alone, "event_set" ) != NO_WAITER || counter( event_alone, "event_wake_none" ) != NO_WAITER ||
        counter( event_alone, "event_wake" ) || counter( event_alone, "wake_none" ))
        FAIL( "the event without a waiter" );
    if (timer( event_alone, "wake_ms" ) <= 0) FAIL( "no wake_ms" );
    if (set != WAKE_ROUNDS * wake_batches || wake + none != set || sum( event_setters, wake_batches, "wake_none" ))
        FAIL( "the event with a waiter" );
    if (!wake_seen()) FAIL( "no set woke the waiter in %d batches", wake_batches );

    /* 4 */
    sleeps = sum( waiters, wait_batches, "wait_sleep" );
    printf( "gw2 test timers: waits, %d batches: wait %lld wait_poll %lld wait_timed %lld wait_sleep %lld buckets %lld "
            "wait_ms %.3f\n", wait_batches, sum( waiters, wait_batches, "wait" ), sum( waiters, wait_batches, "wait_poll" ),
            sum( waiters, wait_batches, "wait_timed" ), sleeps, sum_buckets( waiters, wait_batches, "wait" ),
            sum_ms( waiters, wait_batches, "wait_ms" ) );
    if (sum( waiters, wait_batches, "wait_poll" ) != POLLS * wait_batches ||
        sum( waiters, wait_batches, "wait_timed" ) != TIMED * wait_batches)
        FAIL( "the waits by timeout" );
    if (sum( waiters, wait_batches, "wait" ) < (POLLS + TIMED) * wait_batches) FAIL( "too few waits" );
    if (sum_buckets( waiters, wait_batches, "wait" ) != sleeps) FAIL( "the wait buckets don't add up to wait_sleep" );
    if (!wait_seen()) FAIL( "no wait sleep with its time in %d batches", wait_batches );
    start_and_name( waiters[0], &start, name, sizeof(name) );
    if (strcmp( name, "-" )) FAIL( "the waiter's name is %s, not -", name );

    /* 5 */
    start_and_name( name_tid, &start, name, sizeof(name) );
    printf( "gw2 test timers: name: start %#llx (named() is at %p) name %s\n", (unsigned long long)start, named, name );
    if (strcmp( name, NAME_IN_LOG )) FAIL( "the named thread's name is %s, not " NAME_IN_LOG, name );
    if (start != (ULONG_PTR)named) FAIL( "the named thread's start is %#llx, not %p", (unsigned long long)start, named );

    /* 6 */
    n = counter( yielder_tid, "yield" );
    printf( "gw2 test timers: yield: yield %lld buckets %lld yield_ms %.3f, after %d calls and %d sleeps of 1 ms\n", n,
            buckets( yielder_tid, "yield" ), timer( yielder_tid, "yield_ms" ), YIELD_CALLS + ZERO_SLEEPS, SLEEPS );
    if (n < YIELD_CALLS + ZERO_SLEEPS) FAIL( "%lld yields counted, not %d or more", n, YIELD_CALLS + ZERO_SLEEPS );
    if (buckets( yielder_tid, "yield" ) != n) FAIL( "the yield buckets don't add up to yield" );
    if (timer( yielder_tid, "yield_ms" ) <= 0) FAIL( "no yield_ms" );
    if (n - (YIELD_CALLS + ZERO_SLEEPS) >= SLEEPS)
        FAIL( "%lld yields more than the calls: the sleeps of 1 ms yielded", n - (YIELD_CALLS + ZERO_SLEEPS) );
}

/* the number after " <name> " in a counters line, or 0 */
static long long field( const char *line, const char *name )
{
    char key[64];
    const char *p;
    snprintf( key, sizeof(key), " %s ", name );
    return (p = strstr( line, key )) ? _atoi64( p + strlen( key ) ) : 0;
}

static void check_requests( const char *path )
{
    static char line[16384];
    DWORD tids[3] = { GetCurrentThreadId(), req_a, req_b };
    const long long want[3] = { REQ_GAME, REQ_A, REQ_B };
    long long blocks[3] = {0}, asked[3] = {0}, released = 0, server_a = 0, worker_alerts = 0;
    char head[64];
    int who = -1, i;
    FILE *f;

    if (!(f = fopen( path, "r" ))) FAIL( "can't open %s", path );
    while (fgets( line, sizeof(line), f ))
    {
        if (!strncmp( line, "requests thread ", 16 ))
        {
            for (who = -1, i = 0; i < 3; i++)
            {
                snprintf( head, sizeof(head), "requests thread %04lx ", tids[i] );
                if (!strncmp( line, head, strlen( head ) )) who = i;
            }
            if (who >= 0) blocks[who]++;
            continue;
        }
        if (!strncmp( line, "producer workers ", 17 ))
            worker_alerts += field( line, "alert_woke" ) + field( line, "alert_empty" ) + field( line, "alert_error" );
        if (who < 0) continue;
        if (!strncmp( line, "req get_thread_info ", 20 )) asked[who] += _atoi64( line + 20 );
        else if (!strncmp( line, "counters", 8 ))
        {
            if (who == 0) released += field( line, "release" );
            if (who == 1) server_a += field( line, "server" );
        }
    }
    fclose( f );

    printf( "gw2 test timers: requests: blocks %lld %lld %lld, get_thread_info %lld %lld %lld; the game thread's counters "
            "lines: release %lld; A's: server %lld\n", blocks[0], blocks[1], blocks[2], asked[0], asked[1], asked[2],
            released, server_a );
    for (i = 0; i < 3; i++)
    {
        if (!blocks[i]) FAIL( "no block of thread %04lx", tids[i] );
        if (asked[i] < want[i]) FAIL( "thread %04lx: %lld get_thread_info, not %lld or more", tids[i], asked[i], want[i] );
    }
    if (released != RELEASES) FAIL( "the game thread's counters lines add up to %lld releases, not %d", released, RELEASES );
    if (!worker_alerts) FAIL( "no worker alert outcomes" );
    if (server_a < REQ_A) FAIL( "A's counters lines add up to %lld server calls, not %d or more", server_a, REQ_A );
}

static unsigned int await_game( DWORD tid )
{
    char marker[80], header[64], expected[80], line[4096];
    DWORD start = GetTickCount();
    unsigned int epoch;
    const char *p;
    FILE *f;

    snprintf( marker, sizeof(marker), "\ngame tid %04lx epoch ", tid );
    snprintf( header, sizeof(header), "requests thread %04lx ", tid );
    do
    {
        await_dumps( req_log, 2 );
        load_heat();
        if (!(p = strstr( heat_text, marker )) || !(epoch = atoi( p + strlen(marker) ))) continue;
        snprintf( expected, sizeof(expected), "game tid %04lx epoch %u\n", tid, epoch );
        if (!(f = fopen( req_log, "r" ))) FAIL( "can't open %s", req_log );
        while (fgets( line, sizeof(line), f ))
        {
            if (strcmp( expected, line )) continue;
            if (!fgets( line, sizeof(line), f ) || strncmp( line, header, strlen(header) ))
                FAIL( "wrong first request block for %s", line );
            fclose( f );
            return epoch;
        }
        fclose( f );
    } while (GetTickCount() - start < LIMIT_MS);
    FAIL( "no matching game epoch for %04lx", tid );
}

static unsigned int first_epoch;

static DWORD WINAPI posting_worker( void *arg )
{
    if (!ReleaseSemaphore( arg, 1, NULL )) return 1;
    Sleep( 650 );
    return 0;
}

static DWORD WINAPI highest( void *arg )
{
    DWORD tid = GetCurrentThreadId();
    unsigned int epoch;
    int i;

    if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_HIGHEST )) return 1;
    for (i = 0; i < 1000; i++) if (!ReleaseSemaphore( arg, 2, NULL )) return 2;
    epoch = await_game( tid );
    if (epoch <= first_epoch) return 3;
    if (site_pair( "game_lock_site", lock_enter, game_sleep_enter ) ||
        site_pair( "game_wake_site", lock_leave, game_wake_leave )) FAIL( "sites survived handoff" );
    join( thread_above_normal( posting_worker, arg, NULL ), "ABOVE_NORMAL producer" );
    if (await_game( tid ) != epoch) FAIL( "a worker took over the game sites" );
    successor = TRUE;
    game_lock_batches = 0;
    do
    {
        game_lock_batch( FALSE );
        if (await_game( tid ) != epoch) FAIL( "lost the active producer" );
        check_site_lines();
        if (counter( tid, "prio" ) != 9 || GetThreadPriority( GetCurrentThread() ) != THREAD_PRIORITY_HIGHEST)
            FAIL( "the producer lost HIGHEST" );
        if (site_pair( "game_lock_site", lock_enter, sleep_enter_a ) &&
            site_pair( "game_wake_site", lock_leave, hold_leave )) return 0;
    } while (game_lock_batches < BATCHES);
    return 4;
}

int main(void)
{
    BOOL counting = env_is( "WINE_HEAT_COUNT", "1" ) && env_is( "WINE_HEAT_EXE", "timers.exe" );
    BOOL handoff = env_is( "WINE_HEAT_COUNT", "1,prio" ) && env_is( "WINE_HEAT_EXE", "timers.exe" );
    char path[MAX_PATH * 2];
    DWORD start;
    HANDLE sem;
    int i;

    setvbuf( stdout, NULL, _IONBF, 0 );
    init_enter_stub();
    if (!(sem = CreateSemaphoreW( NULL, 0, 0x7fffffff, NULL ))) FAIL( "CreateSemaphore: error %lu", GetLastError() );
    for (i = 0; i < RELEASES; i++)
        if (!ReleaseSemaphore( sem, 1, NULL )) FAIL( "ReleaseSemaphore: error %lu", GetLastError() );
    if (counting || handoff)
    {
        for (start = GetTickCount(); !find_log( "heat-requests-*.log", NULL, path, sizeof(path) ) || !log_size( path ); Sleep( 20 ))
            if (GetTickCount() - start > 15000) FAIL( "the dumper wrote no heat-requests-*.log in 15 s" );
        /* jdrly/gw2-on-mac#365 */
        snprintf( req_log, sizeof(req_log), "%s", path );
        if (handoff)
        {
            if (!SetThreadPriority( GetCurrentThread(), THREAD_PRIORITY_NORMAL )) FAIL( "main priority" );
            do
            {
                game_lock_batch( FALSE );
                first_epoch = await_game( GetCurrentThreadId() );
            } while (!game_lock_seen() && game_lock_batches < BATCHES);
            if (!game_lock_seen() || counter( GetCurrentThreadId(), "prio" ) != 5) FAIL( "initial game sites or priority" );
            join( thread( highest, sem, NULL ), "HIGHEST producer" );
            printf( "gw2 test timers: passed\n" );
        }
    }
    CloseHandle( sem );
    if (handoff) return 0;

    test_requests();
    if (counting)
    {
        await_dumps( path, 1 );
        if (!(lock_park = CreateEventW( NULL, TRUE, FALSE, NULL ))) FAIL( "CreateEvent: error %lu", GetLastError() );
    }
    game_lock_batch( counting );
    test_alone();
    test_name();
    lock_batch();
    wake_batch();
    wait_batch();
    test_yield();
    printf( "gw2 test timers: the cases ran\n" );

    if (counting)
    {
        for (;;)
        {
            BOOL lock, game_lock, wake, wait;

            await_dumps( path, 2 );
            load_heat();
            lock = lock_seen() || lock_batches == BATCHES;
            game_lock = game_lock_seen() || game_lock_batches == BATCHES;
            wake = wake_seen() || wake_batches == BATCHES;
            wait = wait_seen() || wait_batches == BATCHES;
            if (lock && game_lock && wake && wait) break;
            printf( "gw2 test timers: another batch of%s%s%s%s\n", lock ? "" : " lock",
                    game_lock ? "" : " game_lock", wake ? "" : " events", wait ? "" : " waits" );
            if (!lock) lock_batch();
            if (!game_lock) game_lock_batch( counting );
            if (!wake) wake_batch();
            if (!wait) wait_batch();
        }
        check_requests( path );
        check_heat();
        check_workers( path );
    }
    printf( "gw2 test timers: passed\n" );
    return 0;
}
