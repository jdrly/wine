/* GW2 on Mac (jdrly/gw2-on-mac#519, #527, #532): native tests for heatsem.h wait-free direct
 * atomic handoff, parked-sleeper 0-wake-call check, overflow/prev_count semantics, timeout
 * cancel race safety, miss-streak backoff, and single-counter ISB timing. */
#include <assert.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach_time.h>
#endif

typedef int BOOL;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define YieldProcessor() ((void)0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define HEAT_SEM_COOLDOWN_NS 150000u

enum
{
    HEAT_COUNT = 1,
    HC_SEM1_CLAIM,
    HC_SEM1_HIT,
    HC_SEM1_MISS,
    HC_SEM1_SKIP_WAKE,
    HT_SEM1,
    HEAT_SPIN_ISB = 8
};

static int heat_mode = HEAT_COUNT;
static unsigned int heat_sem_one_ns = 10000;
static unsigned long long heat_sem_one_ticks;
static unsigned long long heat_sem_cooldown_ticks;
static int counters[HT_SEM1], paused;
static unsigned long long last_elapsed_ns;
static __thread unsigned long long now = 10000000;
struct thread_data { int stop; };
static __thread struct thread_data self;
static struct thread_data *get_thread_data(void) { return &self; }
static __thread int reads;
static unsigned long long heat_now(void) { reads++; return now; }

#include "../../../dlls/ntdll/unix/heatspin.h"
#ifdef __APPLE__
mach_timebase_info_data_t heat_timebase;
#endif

static void heat_count( int id ) { __atomic_fetch_add( &counters[id], 1, __ATOMIC_RELAXED ); }
static void heat_add_ns( int id, int timer, unsigned long long ns )
{
    assert( timer == HT_SEM1 );
    __atomic_store_n( &last_elapsed_ns, ns, __ATOMIC_RELAXED );
    heat_count( id );
}

static struct semaphore { int count, max, refcount, multiple_waiters; } sem = { 0, 100, 2, 0 };

static void test_pause( BOOL isb );
#define heat_pause test_pause
#include "../../../dlls/ntdll/unix/heatsem.h"
#undef heat_pause

static unsigned int race_slot;
static int race_inject;

static void test_pause( BOOL isb )
{
    if (isb)
    {
        heat_pause( TRUE );
        return;
    }
    if (self.stop == 1)
    {
        __atomic_store_n( &paused, 1, __ATOMIC_RELEASE );
        for (;;) pthread_testcancel();
    }
    if (self.stop == 3)
    {
        /* Deterministic timeout-vs-handoff race: advance past budget AND hand off right before cancel CAS. */
        now += heat_sem_one_ns + 1000;
        if (race_inject)
        {
            unsigned int prior = 99;
            race_inject = 0;
            assert( heat_sem_try_handoff( race_slot, &sem, &prior ) );
            assert( prior == 0 );
        }
        return;
    }
    if (self.stop == 4)
    {
        now += 1;
        return;
    }
    now += self.stop == 2 ? 100000 : 125;
}

static void abort_wait( void *arg )
{
    heat_sem_abort( arg );
}

static void *claimant( void *arg )
{
    (void)arg;
    self.stop = 1;
    pthread_cleanup_push( abort_wait, &self );
    heat_sem_watch( 7, &sem );
    pthread_cleanup_pop( 1 );
    return NULL;
}

/* Parked-sleeper 0-wake-call test: a sleeper is parked on the semaphore while a spinner watches.
 * Single releases hand off directly with 0 wake calls and 0 spurious wakes; count > 1 posts to
 * sem->count without the spinner stealing credits while wakes are in flight. */
#define PARK_SLOT 19
#define PARK_HANDOFFS 100
static struct semaphore park_sem = { 0, 100, 2, 0 };
static pthread_mutex_t park_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t park_cv = PTHREAD_COND_INITIALIZER;
static int park_asleep, park_stop, park_wakes, park_spurious, park_taken, park_watcher_hits;

static void *parked_sleeper( void *arg )
{
    (void)arg;
    pthread_mutex_lock( &park_mu );
    for (;;)
    {
        int cur, next;
        next = __atomic_load_n( &park_sem.count, __ATOMIC_SEQ_CST );
        while ((cur = next))
        {
            if ((next = __sync_val_compare_and_swap( &park_sem.count, cur, cur - 1 )) == cur)
            {
                park_taken++;
                goto next_round;
            }
        }
        if (park_stop) break;
        park_asleep = 1;
        pthread_cond_wait( &park_cv, &park_mu );
        park_asleep = 0;
        if (!park_stop && !__atomic_load_n( &park_sem.count, __ATOMIC_SEQ_CST ))
            park_spurious++;
    next_round:
        ;
    }
    pthread_mutex_unlock( &park_mu );
    return NULL;
}

static void *park_watcher( void *arg )
{
    int i;
    (void)arg;
    now = 10000000;
    self.stop = 4;
    for (i = 0; i < PARK_HANDOFFS; i++)
    {
        while (!heat_sem_watch( PARK_SLOT, &park_sem ))
        {
            now += 10000;
            sched_yield();
        }
        __atomic_fetch_add( &park_watcher_hits, 1, __ATOMIC_RELEASE );
    }
    return NULL;
}

static void run_parked_test(void)
{
    pthread_t sleeper, watcher;
    unsigned int prior;
    int i, waited;

    memset( heat_sem_bucket( PARK_SLOT ), 0, sizeof(struct heat_sem_bucket) );
    park_sem.count = 0;
    park_sem.max = 100;
    park_sem.refcount = 2;
    park_sem.multiple_waiters = 0;
    park_asleep = park_stop = park_wakes = park_spurious = park_taken = park_watcher_hits = 0;

    assert( !pthread_create( &sleeper, NULL, parked_sleeper, NULL ) );
    for (waited = 0; waited < 2000; waited++)
    {
        int asleep;
        pthread_mutex_lock( &park_mu );
        asleep = park_asleep;
        pthread_mutex_unlock( &park_mu );
        if (asleep) break;
        usleep( 1000 );
    }
    assert( waited < 2000 );

    assert( !pthread_create( &watcher, NULL, park_watcher, NULL ) );
    for (i = 0; i < PARK_HANDOFFS; i++)
    {
        prior = 99;
        while (!heat_sem_try_handoff( PARK_SLOT, &park_sem, &prior ))
            sched_yield();
        assert( prior == 0 && park_sem.count == 0 );
        while (__atomic_load_n( &park_watcher_hits, __ATOMIC_ACQUIRE ) < i + 1) sched_yield();
    }
    assert( !pthread_join( watcher, NULL ) );
    assert( park_wakes == 0 && park_spurious == 0 && park_taken == 0 && park_sem.count == 0 );

    /* Now verify count > 1 (normal path) does not lose credits to a watching spinner:
     * put 3 credits in sem.count while a watcher spins; watcher times out without touching sem.count. */
    memset( heat_sem_bucket( PARK_SLOT ), 0, sizeof(struct heat_sem_bucket) );
    self.stop = 0;
    now = 10000000;
    __atomic_store_n( &park_sem.count, 3, __ATOMIC_SEQ_CST );
    assert( !heat_sem_watch( PARK_SLOT, &park_sem ) );
    assert( __atomic_load_n( &park_sem.count, __ATOMIC_SEQ_CST ) == 3 );

    /* Wake the parked sleeper to drain the 3 credits cleanly with 0 spurious wakes. */
    pthread_mutex_lock( &park_mu );
    park_wakes++;
    pthread_cond_signal( &park_cv );
    pthread_mutex_unlock( &park_mu );
    for (waited = 0; waited < 2000; waited++)
    {
        int taken;
        pthread_mutex_lock( &park_mu );
        taken = park_taken;
        pthread_mutex_unlock( &park_mu );
        if (taken == 3) break;
        usleep( 1000 );
    }
    assert( waited < 2000 );

    pthread_mutex_lock( &park_mu );
    park_stop = 1;
    pthread_cond_signal( &park_cv );
    pthread_mutex_unlock( &park_mu );
    assert( !pthread_join( sleeper, NULL ) );
    assert( park_taken == 3 && park_spurious == 0 && park_sem.count == 0 );
    printf( "I ran %d direct handoffs past a parked sleeper with 0 wake calls and 0 spurious wakes.\n",
            PARK_HANDOFFS );
}

/* Multi-threaded stress test: count == 1 direct handoff + count > 1 normal path + timeout cancel race safety. */
#define STRESS_SLOT 42
#define STRESS_RELEASES 4000
static struct semaphore stress_sem = { 0, 10000, 2, 0 };
static int stress_produced, stress_consumed, stress_done, stress_wakes, stress_direct;

static void *stress_waiter( void *arg )
{
    int id = *(int *)arg;
    (void)id;

    now = 10000000;
    self.stop = 4;
    for (;;)
    {
        int cur, next;

        next = __atomic_load_n( &stress_sem.count, __ATOMIC_SEQ_CST );
        while ((cur = next))
        {
            if ((next = __sync_val_compare_and_swap( &stress_sem.count, cur, cur - 1 )) == cur)
            {
                __atomic_fetch_add( &stress_consumed, 1, __ATOMIC_RELAXED );
                goto again;
            }
        }
        if (heat_sem_watch( STRESS_SLOT, &stress_sem ))
        {
            __atomic_fetch_add( &stress_consumed, 1, __ATOMIC_RELAXED );
            continue;
        }
        if (__atomic_load_n( &stress_done, __ATOMIC_ACQUIRE ) &&
            !__atomic_load_n( &stress_sem.count, __ATOMIC_SEQ_CST ))
            break;
        now += 10000;
        sched_yield();
    again:
        ;
    }
    return NULL;
}

static void run_stress(void)
{
    pthread_t w1, w2;
    int id1 = 1, id2 = 2, i;

    memset( heat_sem_bucket( STRESS_SLOT ), 0, sizeof(struct heat_sem_bucket) );
    stress_sem.count = 0;
    stress_sem.max = 10000;
    stress_sem.refcount = 2;
    stress_sem.multiple_waiters = 0;
    stress_produced = stress_consumed = stress_done = stress_wakes = stress_direct = 0;

    assert( !pthread_create( &w1, NULL, stress_waiter, &id1 ) );
    assert( !pthread_create( &w2, NULL, stress_waiter, &id2 ) );

    for (i = 0; i < STRESS_RELEASES; i++)
    {
        unsigned int count = (i % 5 == 0) ? 3u : 1u;
        unsigned int prior = 0;

        if (count == 1 && heat_sem_try_handoff( STRESS_SLOT, &stress_sem, &prior ))
        {
            stress_direct++;
        }
        else
        {
            int cur;
            do
            {
                cur = __atomic_load_n( &stress_sem.count, __ATOMIC_RELAXED );
            } while (__sync_val_compare_and_swap( &stress_sem.count, cur, cur + (int)count ) != cur);
            stress_wakes += (int)count;
        }
        stress_produced += (int)count;
        if ((i & 31) == 0) sched_yield();
    }
    __atomic_store_n( &stress_done, 1, __ATOMIC_RELEASE );
    assert( !pthread_join( w1, NULL ) );
    assert( !pthread_join( w2, NULL ) );
    assert( stress_sem.count == 0 );
    assert( stress_consumed == stress_produced );
    assert( stress_direct > 0 );
    assert( !heat_sem_watching( STRESS_SLOT ) );
    printf( "I ran %d tokens through wait-free handoff (%d direct, %d fallback wakes), 0 lost.\n",
            stress_produced, stress_direct, stress_wakes );
}

#ifdef __aarch64__
static unsigned long long wall_ns(void)
{
    struct timespec ts;
    assert( !clock_gettime( CLOCK_MONOTONIC, &ts ) );
    return ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static void check_budget( unsigned int ns )
{
    unsigned long long start, elapsed, best = ~0ull;
    unsigned int numer, denom;
    int i;

    heat_timebase_ratio( &numer, &denom );
    heat_sem_one_ns = ns;
    heat_sem_one_ticks = heat_spin_ticks( ns, numer, denom );
    heat_sem_cooldown_ticks = heat_spin_ticks( HEAT_SEM_COOLDOWN_NS, numer, denom );
    for (i = 0; i < 8; i++)
    {
        memset( heat_sem_bucket( 7 ), 0, sizeof(struct heat_sem_bucket) );
        reads = 0;
        start = wall_ns();
        assert( !heat_sem_watch( 7, &sem ) );
        elapsed = wall_ns() - start;
        assert( reads == 0 && elapsed + 100 >= ns && !heat_sem_watching( 7 ) );
        assert( last_elapsed_ns + 100 >= ns );
        if (elapsed < best) best = elapsed;
    }
    printf( "I measured %llu ns for a %u ns ISB spin with 0 heat_now() reads.\n", best, ns );
    assert( best <= ns + 5000 );
}
#endif

int main(void)
{
    pthread_t thread;
    void *result;
    unsigned int prior;
    int i;

    alarm( 15 );
    /* 128-byte cache-line alignment (no false sharing on Apple Silicon). */
    assert( sizeof(struct heat_sem_bucket) == 128 );
    assert( __alignof__(struct heat_sem_bucket) == 128 );
    assert( ((uintptr_t)&heat_sem_buckets[1] - (uintptr_t)&heat_sem_buckets[0]) == 128 );

    /* Exclusion and wait-free abort cleanup. */
    assert( !pthread_create( &thread, NULL, claimant, NULL ) );
    for (i = 0; i < 2000 && !__atomic_load_n( &paused, __ATOMIC_ACQUIRE ); i++) usleep( 1000 );
    assert( i < 2000 && heat_sem_watching( 7 ) );
    reads = 0;
    assert( !heat_sem_watch( 7, &sem ) && counters[HC_SEM1_CLAIM] == 1 && reads == 0 );
    heat_sem_abort( &self );
    assert( heat_sem_watching( 7 ) );
    assert( !pthread_cancel( thread ) && !pthread_join( thread, &result ) && result == PTHREAD_CANCELED );
    assert( !heat_sem_watching( 7 ) );
    assert( heat_sem_bucket( 7 )->owner == NULL );

    /* Shared and multiple_waiters rejection on both waiter and producer sides. */
    sem.refcount = 3;
    assert( !heat_sem_watch( 7, &sem ) );
    heat_sem_bucket( 7 )->state = HEAT_SEM_WATCHING( 7 );
    assert( !heat_sem_try_handoff( 7, &sem, &prior ) );
    sem.refcount = 2;
    sem.multiple_waiters = 1;
    assert( !heat_sem_watch( 7, &sem ) );
    assert( !heat_sem_try_handoff( 7, &sem, &prior ) );
    sem.multiple_waiters = 0;
    heat_sem_bucket( 7 )->state = HEAT_SEM_STATE_IDLE;

    /* Direct atomic handoff (count == 1): zero sem->count touch, exact prev_count, overflow rejection. */
    sem.count = 0;
    sem.max = 2;
    heat_sem_bucket( 7 )->state = HEAT_SEM_WATCHING( 7 );
    prior = 99;
    assert( heat_sem_try_handoff( 7, &sem, &prior ) );
    assert( prior == 0 && sem.count == 0 );
    assert( heat_sem_bucket( 7 )->state == HEAT_SEM_HANDED( 7 ) );
    assert( counters[HC_SEM1_SKIP_WAKE] == 1 );
    /* Overflow (sem.count == sem.max) must not hand off. */
    sem.count = 2;
    heat_sem_bucket( 7 )->state = HEAT_SEM_WATCHING( 7 );
    assert( !heat_sem_try_handoff( 7, &sem, &prior ) );
    assert( heat_sem_bucket( 7 )->state == HEAT_SEM_WATCHING( 7 ) );
    /* Non-zero prior count < max preserves exact prev_count. */
    sem.count = 1;
    prior = 99;
    assert( heat_sem_try_handoff( 7, &sem, &prior ) );
    assert( prior == 1 && sem.count == 1 );
    assert( counters[HC_SEM1_SKIP_WAKE] == 2 );
    heat_sem_bucket( 7 )->state = HEAT_SEM_STATE_IDLE;

    /* Deterministic timeout-vs-handoff race: producer wins HANDED right as waiter times out -> 0 lost tokens. */
    sem.count = 0;
    sem.max = 100;
    memset( heat_sem_bucket( 7 ), 0, sizeof(struct heat_sem_bucket) );
    race_slot = 7;
    race_inject = 1;
    self.stop = 3;
    assert( heat_sem_watch( 7, &sem ) );
    assert( sem.count == 0 && !heat_sem_watching( 7 ) );
    assert( heat_sem_bucket( 7 )->misses == 0 && heat_sem_bucket( 7 )->cooldown_until == 0 );
    assert( counters[HC_SEM1_HIT] == 1 );

    /* Zero rest on hit: immediate second handoff succeeds with no time advance. */
    race_inject = 1;
    assert( heat_sem_watch( 7, &sem ) );
    assert( sem.count == 0 && counters[HC_SEM1_HIT] == 2 );
    assert( heat_sem_bucket( 7 )->misses == 0 && heat_sem_bucket( 7 )->cooldown_until == 0 );
    self.stop = 0;

    /* Miss-streak backoff: 3 consecutive misses leave cooldown off, 4th triggers 150 us cooldown. */
    for (i = 1; i <= 3; i++)
    {
        assert( !heat_sem_watch( 7, &sem ) );
        assert( heat_sem_bucket( 7 )->misses == (unsigned int)i );
        assert( heat_sem_bucket( 7 )->cooldown_until == 0 );
    }
    assert( !heat_sem_watch( 7, &sem ) );
    assert( heat_sem_bucket( 7 )->misses == 0 );
    assert( heat_sem_bucket( 7 )->cooldown_until != 0 );
    /* During cooldown: relaxed pre-check rejects with 1 clock read and 0 claims. */
    {
        int claims_before = counters[HC_SEM1_CLAIM];
        now += HEAT_SEM_COOLDOWN_NS - 1000;
        reads = 0;
        assert( !heat_sem_watch( 7, &sem ) );
        assert( reads == 1 && counters[HC_SEM1_CLAIM] == claims_before );
        /* Past cooldown: claims again! */
        now += 1000;
        assert( !heat_sem_watch( 7, &sem ) );
        assert( counters[HC_SEM1_CLAIM] == claims_before + 1 );
    }

    /* Tick conversion and wrap-around helpers. */
    assert( heat_spin_ticks( 100, 125, 3 ) == 3 );
    assert( heat_spin_ticks( 1000000, 1, 0xffffffffu ) == 4294967295000000ull );
    assert( heat_spin_ticks( 1000000, 125, 3 ) == 24000 );
    heat_sem_cooldown_ticks = heat_spin_ticks( HEAT_SEM_COOLDOWN_NS, 125, 3 );
    assert( heat_sem_cooldown_ticks == 3600 );
    assert( heat_ticks_to_ns( 24000, 125, 3 ) == 1000000 );
    assert( heat_ticks_to_ns( 240, 125, 3 ) == 10000 );
    assert( heat_ticks_to_ns( 25, 125, 3 ) == 1041 );
    assert( !heat_spin_reached( ~0ull, 2 ) && !heat_spin_reached( 1, 2 ) );
    assert( heat_spin_reached( 2, 2 ) && heat_spin_reached( 0, ~0ull ) );

    /* Parked-sleeper 0-wake-call check and multi-threaded stress test. */
    run_parked_test();
    run_stress();

#ifdef __aarch64__
#ifdef __APPLE__
    assert( !mach_timebase_info( &heat_timebase ) );
#endif
    self.stop = 0;
    heat_mode |= HEAT_SPIN_ISB;
    alarm( 5 );
    check_budget( 1000 );
    check_budget( 40000 );
    check_budget( 100000 );
    alarm( 0 );
#endif
    puts( "I checked alignment, exclusion, abort, wait-free handoff, parked sleeper, overflow, race safety, backoff and ISB." );
    return 0;
}
