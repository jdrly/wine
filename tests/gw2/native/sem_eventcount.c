/* GW2 on Mac: native tests for heatevc.h, the private eventcount of WINE_HEAT_WAKE=eventcount.
 *
 * The steps between a waiter's look at the count and its sleep are single ones here: a hook runs a
 * release in the middle of them, so a wrong order loses its wake on every run and every host. The
 * control does that with a waiter that looks first and arms after, and has to lose it. The order of
 * the barriers can't fail on x86 by itself, so a trace checks that both sides have theirs. The
 * stress runs, one consumer and three, are for a real arm64 Mac.
 *
 * On Linux futexes stand in for __ulock_wait2 and __ulock_wake. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifndef __APPLE__
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

typedef int BOOL;
typedef int NTSTATUS;
typedef unsigned long long ULONGLONG;
#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_TIMEOUT 0x102
#define STATUS_PENDING 0x103
#define MSYNC_SEMAPHORE 1
#define MSYNC_MUTEX 2
#define ULF_WAKE_ALL 0x00000100
#define ULF_NO_ERRNO 0x01000000
#define HEAT_WAKE_EVC 1
#define HEAT_EVC_SLOTS 8

/* as in msync.c */
struct semaphore
{
    int count;
    int max;
    unsigned short msync_type;
    unsigned short refcount;
    int multiple_waiters;
};
struct deadline { ULONGLONG end; };  /* in ns here */

enum { HC_EVC_WAKE, HC_WAKE_NONE, HC_NB };
static int heat_mode = HEAT_WAKE_EVC, counters[HC_NB];
static unsigned int words[HEAT_EVC_SLOTS], *heat_evc = words;
static void heat_add( int c ) { __atomic_fetch_add( &counters[c], 1, __ATOMIC_RELAXED ); }
static unsigned long long heat_start(void) { return 1; }
static void heat_wait_slept( unsigned long long start ) { (void)start; }
static void heat_wake_done( BOOL event, BOOL found, unsigned long long start )
{
    assert( !event && start );
    if (!found) heat_add( HC_WAKE_NONE );
}

static ULONGLONG now_ns(void)
{
    struct timespec ts;
    assert( !clock_gettime( CLOCK_MONOTONIC, &ts ) );
    return ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static ULONGLONG update_timeout( const struct deadline *end )
{
    ULONGLONG now = now_ns();
    return now < end->end ? (end->end - now + 99) / 100 : 0;
}

/* one-shot hooks of this thread's next wait: before it sets the bit, before the kernel's compare and
 * after the kernel's return */
typedef void (*hook)(void);
static __thread hook before_arm, before_sleep, after_sleep;
static void run( hook *h )
{
    hook f = *h;
    *h = NULL;
    if (f) f();
}

/* the steps the header takes, while tracing: a arm, f barrier, c count, w word, x claim, k wake, s sleep */
static __thread BOOL tracing;
static __thread char trace[16];
static void step( char c )
{
    size_t n = strlen( trace );
    if (!tracing) return;
    assert( n < sizeof(trace) - 1 );
    trace[n] = c;
    trace[n + 1] = 0;
}

#define NO_SLEEP INT_MIN
static __thread int last_wait;            /* the last sleep's result */
static __thread unsigned int slept_word;  /* and the word it was on */
static int releasing, lost, sleeping;

static int sleep_on( uint32_t op, void *addr, uint64_t value, uint64_t ns )
{
    assert( op == (0x1 | ULF_NO_ERRNO) && ns );  /* 0 would be no timeout at all */
#ifdef __APPLE__
    extern int __ulock_wait2( uint32_t, void *, uint64_t, uint64_t, uint64_t );
    return __ulock_wait2( op, addr, value, ns, 0 );
#else
    struct timespec ts = { ns / 1000000000, ns % 1000000000 };
    if (!syscall( SYS_futex, addr, FUTEX_WAIT_PRIVATE, (uint32_t)value, &ts, NULL, 0 )) return 0;
    return errno == EAGAIN ? 0 : -errno;  /* XNU returns no error when the word differs */
#endif
}

static int ulock_wait( uint32_t op, void *addr, uint64_t value, uint64_t ns )
{
    step( 's' );
    slept_word = value;
    run( &before_sleep );
    __atomic_fetch_add( &sleeping, 1, __ATOMIC_SEQ_CST );
    last_wait = sleep_on( op, addr, value, ns );
    __atomic_fetch_sub( &sleeping, 1, __ATOMIC_SEQ_CST );
    run( &after_sleep );
    return last_wait;
}

static int wake_all( uint32_t op, void *addr )
{
#ifdef __APPLE__
    extern int __ulock_wake( uint32_t, void *, uint64_t );
    return __ulock_wake( op, addr, 0 );
#else
    (void)op;
    return syscall( SYS_futex, addr, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0 ) ? 0 : -ENOENT;
#endif
}

static int ulock_wake( uint32_t op, void *addr, uint64_t value )
{
    step( 'k' );
    assert( op == (0x1 | ULF_WAKE_ALL | ULF_NO_ERRNO) && !value );
    return wake_all( op, addr );
}

/* the header's own steps, through the hooks and the trace */
#define __ulock_wake ulock_wake
#define __atomic_fetch_or(p, v, o) (run( &before_arm ), step( 'a' ), __atomic_fetch_or( p, v, o ))
#define __atomic_thread_fence(o) (step( (o) == __ATOMIC_SEQ_CST ? 'f' : '?' ), __atomic_thread_fence( o ))
#define __atomic_load_n(p, o) (step( (const void *)(p) == (const void *)&heat_evc[slot] ? 'w' : 'c' ), __atomic_load_n( p, o ))
#define __atomic_compare_exchange_n(p, e, v, w, s, f) (step( 'x' ), __atomic_compare_exchange_n( p, e, v, w, s, f ))
#include "../../../dlls/ntdll/unix/heatevc.h"
#undef __ulock_wake
#undef __atomic_fetch_or
#undef __atomic_thread_fence
#undef __atomic_load_n
#undef __atomic_compare_exchange_n

#define SLOT 5
static struct semaphore sem;

static int credits(void) { return __atomic_load_n( &sem.count, __ATOMIC_SEQ_CST ); }
static unsigned int word_now(void) { return __atomic_load_n( &words[SLOT], __ATOMIC_SEQ_CST ); }

static void reset(void)
{
    sem = (struct semaphore){ 0, INT_MAX, MSYNC_SEMAPHORE, 2, 0 };
    memset( words, 0, sizeof(words) );
    memset( counters, 0, sizeof(counters) );
    last_wait = NO_SLEEP;
}

/* the take of msync_wait_objs, and the release of msync_release_semaphore_obj with signal_all */
static BOOL take(void)
{
    int seen, cur = credits();
    while (cur)
    {
        if ((seen = __sync_val_compare_and_swap( &sem.count, cur, cur - 1 )) == cur) return TRUE;
        cur = seen;
    }
    return FALSE;
}

static void release( int n )
{
    __atomic_fetch_add( &releasing, 1, __ATOMIC_SEQ_CST );
    __sync_fetch_and_add( &sem.count, n );
    heat_evc_wake( SLOT, &sem );
    __atomic_fetch_sub( &releasing, 1, __ATOMIC_SEQ_CST );
}

/* the loop of msync_wait_objs: TRUE when it took a credit */
static BOOL wait_sem( ULONGLONG ns )
{
    struct deadline end = { now_ns() + ns };
    for (;;)
    {
        NTSTATUS ret;

        if (take()) return TRUE;
        if (!heat_evc_local( SLOT, &sem )) continue;  /* run_refcount_test, whose credit is there */
        last_wait = NO_SLEEP;
        ret = heat_evc_wait( SLOT, &sem, &end );
        if (ret == STATUS_TIMEOUT) return FALSE;
        /* A lost wake: a sleep that ran out beside a credit whose release is over, and no release
         * claimed the word it was on. In this order the three reads prove it, on a busy host too. */
        if (last_wait == -ETIMEDOUT && credits() && !__atomic_load_n( &releasing, __ATOMIC_SEQ_CST ) &&
            word_now() == slept_word)
            __atomic_fetch_add( &lost, 1, __ATOMIC_SEQ_CST );
    }
}

#define SECOND 1000000000ull

static void release_one(void) { release( 1 ); }

static void run_trace_test(void)
{
    struct deadline end = { now_ns() + 1000000 };

    reset();
    tracing = TRUE;
    assert( heat_evc_wait( SLOT, &sem, &end ) == STATUS_PENDING );
    assert( !strcmp( trace, "afcs" ) );
    trace[0] = 0;
    __sync_fetch_and_add( &sem.count, 1 );
    heat_evc_wake( SLOT, &sem );  /* the bit is still set after the timeout */
    assert( !strcmp( trace, "fwxk" ) && counters[HC_EVC_WAKE] == 1 && counters[HC_WAKE_NONE] == 1 );
    trace[0] = 0;
    heat_evc_wake( SLOT, &sem );  /* claimed already */
    assert( !strcmp( trace, "fw" ) && counters[HC_EVC_WAKE] == 1 );
    tracing = FALSE;
    end.end = 1;
    assert( heat_evc_wait( SLOT, &sem, &end ) == STATUS_TIMEOUT );
    printf( "ok    each side has its barrier, and a second release makes no wake call\n" );
}

static void run_scope_test(void)
{
    reset();
    assert( heat_evc_local( SLOT, &sem ) && !heat_evc_local( HEAT_EVC_SLOTS, &sem ) );
    sem.refcount = 3;
    assert( !heat_evc_local( SLOT, &sem ) );
    sem.refcount = 2;
    sem.msync_type = MSYNC_MUTEX;
    assert( !heat_evc_local( SLOT, &sem ) );
    words[SLOT] = 1;
    heat_evc_wake( SLOT, &sem );
    heat_evc_wake( HEAT_EVC_SLOTS, &sem );
    assert( words[SLOT] == 1 && !counters[HC_EVC_WAKE] );
    sem.msync_type = MSYNC_SEMAPHORE;
    heat_mode = 0;
    assert( !heat_evc_local( SLOT, &sem ) );
    heat_mode = HEAT_WAKE_EVC;
    printf( "ok    only a local semaphore, and only with the mode on\n" );
}

/* a release between two steps of the waiter */
static void run_step_tests(void)
{
    /* before it arms: no wake call, and the look after arming finds the credit without a sleep */
    reset();
    before_arm = release_one;
    assert( wait_sem( 20 * SECOND ) && last_wait == NO_SLEEP && !counters[HC_EVC_WAKE] );
    /* after that look: the kernel's compare fails, so the sleep ends at once */
    reset();
    before_sleep = release_one;
    assert( wait_sem( 20 * SECOND ) && last_wait >= 0 && counters[HC_EVC_WAKE] == 1 );
    /* once the sleep has timed out: the credit is taken, not left behind a STATUS_TIMEOUT */
    reset();
    after_sleep = release_one;
    assert( wait_sem( 1000000 ) && last_wait == -ETIMEDOUT && !credits() );
    /* no release at all */
    assert( !wait_sem( 1000000 ) );
    printf( "ok    a release at each step of the waiter ends the wait\n" );
}

/* A release of two before the kernel's compare, and another waiter that arms again and takes one:
 * with a plain flag the first waiter's compare would hold, beside the second credit. */
static void release_two_and_take(void)
{
    struct deadline end = { now_ns() + SECOND };
    release( 2 );
    assert( heat_evc_wait( SLOT, &sem, &end ) == STATUS_PENDING && (word_now() & HEAT_EVC_ARMED) );
    assert( take() && credits() == 1 );
}

static void run_rearm_test(void)
{
    reset();
    before_sleep = release_two_and_take;
    assert( wait_sem( 20 * SECOND ) && last_wait >= 0 && !credits() );
    printf( "ok    a waiter that arms again hides no credit from another\n" );
}

/* the control: the same primitive, but it looks at the count first and arms after */
static NTSTATUS misordered_wait( uint64_t ns )
{
    unsigned int word;

    if (credits()) return STATUS_PENDING;
    run( &before_arm );
    word = __atomic_fetch_or( &heat_evc[SLOT], HEAT_EVC_ARMED, __ATOMIC_SEQ_CST ) | HEAT_EVC_ARMED;
    return ulock_wait( UL_COMPARE_AND_WAIT | ULF_NO_ERRNO, &heat_evc[SLOT], word, ns ) < 0 ? STATUS_PENDING : STATUS_SUCCESS;
}

static void run_control(void)
{
    int i;
    for (i = 0; i < 10; i++)
    {
        reset();
        before_arm = release_one;
        assert( misordered_wait( 1000000 ) == STATUS_PENDING );
        assert( last_wait == -ETIMEDOUT && credits() == 1 && !counters[HC_EVC_WAKE] );
    }
    printf( "ok    the misordered control slept beside its credit in 10 of 10 runs\n" );
}

/* the reference count rises while a thread sleeps privately */
static void *one_wait( void *arg )
{
    (void)arg;
    assert( wait_sem( 20 * SECOND ) );
    return NULL;
}

static void run_refcount_test(void)
{
    pthread_t waiter;

    reset();
    assert( !pthread_create( &waiter, NULL, one_wait, NULL ) );
    while (!(word_now() & HEAT_EVC_ARMED) || !__atomic_load_n( &sleeping, __ATOMIC_SEQ_CST )) sched_yield();
    nanosleep( &(struct timespec){ 0, 5000000 }, NULL );
    __atomic_fetch_add( &releasing, 1, __ATOMIC_SEQ_CST );
    __sync_fetch_and_add( &sem.count, 1 );
    __atomic_store_n( &sem.refcount, 3, __ATOMIC_SEQ_CST );
    assert( !heat_evc_local( SLOT, &sem ) );
    heat_evc_wake( SLOT, &sem );
    __atomic_fetch_sub( &releasing, 1, __ATOMIC_SEQ_CST );
    assert( !pthread_join( waiter, NULL ) );
    assert( counters[HC_EVC_WAKE] == 1 && !credits() && !lost );
    printf( "ok    a release still wakes the private sleeper once the reference count is 3\n" );
}

static int taken, timeouts, done;
static ULONGLONG max_wait;

static unsigned int next( unsigned int *seed )
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    return *seed ^= *seed << 5;
}

static void *consumer( void *arg )
{
    unsigned int seed = (unsigned int)(uintptr_t)arg * 2654435761u;
    while (!__atomic_load_n( &done, __ATOMIC_SEQ_CST ))
    {
        /* from 1 ns, so that many run out right as a credit comes */
        if (wait_sem( max_wait == SECOND ? SECOND : 1 + next( &seed ) % max_wait ))
            __atomic_fetch_add( &taken, 1, __ATOMIC_SEQ_CST );
        else
            __atomic_fetch_add( &timeouts, 1, __ATOMIC_SEQ_CST );
    }
    return NULL;
}

/* Bursts of releases, and after each burst the queue runs dry, so that no later release can hide a
 * wake that an earlier one lost. */
static void stress( const char *name, int consumers, int bursts, ULONGLONG longest )
{
    pthread_t threads[3];
    unsigned int seed = 1;
    int i, j, n, sent = 0, releases = 0;

    reset();
    taken = timeouts = done = 0;
    max_wait = longest;
    for (i = 0; i < consumers; i++) assert( !pthread_create( &threads[i], NULL, consumer, (void *)(uintptr_t)(i + 1) ) );
    for (i = 0; i < bursts; i++)
    {
        for (j = next( &seed ) % 4 + 1; j; j--)
        {
            volatile unsigned int spin = next( &seed ) % 400;
            n = next( &seed ) % 3 + 1;
            while (spin) spin = spin - 1;
            release( n );
            sent += n;
            releases++;
        }
        while (__atomic_load_n( &taken, __ATOMIC_SEQ_CST ) != sent) sched_yield();
    }
    __atomic_store_n( &done, 1, __ATOMIC_SEQ_CST );
    release( consumers );
    for (i = 0; i < consumers; i++) assert( !pthread_join( threads[i], NULL ) );
    printf( "%s    %s: %d credits in %d releases, %d wake calls, %d of them empty, %d waits timed out, %d wakes lost\n",
            lost ? "FAIL" : "ok", name, sent, releases, counters[HC_EVC_WAKE], counters[HC_WAKE_NONE], timeouts, lost );
    assert( !lost && taken + credits() == sent + consumers );
}

int main(void)
{
    setvbuf( stdout, NULL, _IONBF, 0 );
    run_trace_test();
    run_scope_test();
    run_step_tests();
    run_rearm_test();
    run_control();
    run_refcount_test();
    stress( "one consumer", 1, 50000, SECOND );
    stress( "three consumers", 3, 50000, SECOND );
    stress( "timeouts against releases", 3, 50000, 20000 );
    printf( "sem_eventcount: passed\n" );
    return 0;
}
