/* GW2 on Mac (jdrly/gw2-on-mac#519, #527, #532, #550, #695): native tests for heatsem.h's wait-free
 * direct handoff: a parked sleeper gets no wake call, overflow and prev_count, the cancel's race with
 * a handoff, a handoff that a second watch overtakes, the warm test and the rest after a miss, a spin
 * that ends when sem->count rises, no credit lost or doubled under concurrent releases of one and
 * more, and the ISB spin's time. */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#define WALL_CLOCK CLOCK_UPTIME_RAW  /* in ns; CLOCK_MONOTONIC counts in us there */
#else
#define WALL_CLOCK CLOCK_MONOTONIC
#endif

typedef int BOOL;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define YieldProcessor() ((void)0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
/* as in heat.h */
#define HEAT_SEM_WARM_NS 250000u
#define HEAT_SEM_BACK_NS 100000u
#define HEAT_SEM_REST_NS 1000000u

enum
{
    HEAT_COUNT = 1,
    HC_SEM1_CLAIM,
    HC_SEM1_HIT,
    HC_SEM1_MISS,
    HC_SEM1_SKIP_WAKE,
    HC_SEM1_POSTED,
    HT_SEM1,
    HEAT_SPIN_ISB = 8
};

static int heat_mode = HEAT_COUNT;
static unsigned int heat_sem_one_ns = 10000;
static unsigned long long heat_sem_one_ticks;
static unsigned long long heat_sem_warm_span = HEAT_SEM_WARM_NS;
static unsigned long long heat_sem_back_span = HEAT_SEM_BACK_NS;
static unsigned long long heat_sem_rest_span = HEAT_SEM_REST_NS;
static int counters[HT_SEM1], paused;
static unsigned long long last_elapsed_ns;
static __thread unsigned long long now = 10000000;
struct thread_data { int stop; };
static __thread struct thread_data self;
static struct thread_data *get_thread_data(void) { return &self; }
static __thread int reads;
static unsigned long long heat_now(void) { reads++; return now; }

#include "../../../dlls/ntdll/unix/heatspin.h"

static void heat_count( int id ) { __atomic_fetch_add( &counters[id], 1, __ATOMIC_RELAXED ); }
static void heat_add_ns( int id, int timer, unsigned long long ns )
{
    assert( timer == HT_SEM1 );
    __atomic_store_n( &last_elapsed_ns, ns, __ATOMIC_RELAXED );
    heat_count( id );
}

static struct semaphore { int count, max, refcount, multiple_waiters; } sem = { 0, 100, 2, 0 };

static void test_pause( BOOL isb );
static void before_cas(void);
#define heat_pause test_pause
#define __atomic_compare_exchange_n(...) (before_cas(), __atomic_compare_exchange_n( __VA_ARGS__ ))
#include "../../../dlls/ntdll/unix/heatsem.h"
#undef __atomic_compare_exchange_n
#undef heat_pause

/* what a spin's pause does in this thread, self.stop */
enum
{
    PAUSE_STEP,   /* the clock moves on by 125 ns */
    PAUSE_HOLD,   /* the spin stays where it is until the thread is cancelled */
    PAUSE_RACE,   /* the budget ends at the 16th turn, and with <race_inject> a producer hands over
                   * a credit after that turn's look at the state, so only the cancel's CAS sees it */
    PAUSE_TICK,   /* the clock moves on by 1 ns */
    PAUSE_POST,   /* at turn <inject_turn> a release of <inject_count> raises sem.count */
    PAUSE_REWATCH,  /* the watch says it is on, and goes on once the producer lets it */
};

#define SLOT 7
static int race_inject, inject_turn, inject_count, pauses;

/* run_rewatch_test()'s steps: the first watch is on, the producer has read the count and is about to
 * hand over, the second watch is on */
enum { REWATCH_FIRST = 1, REWATCH_DRAIN, REWATCH_SECOND };
static int rewatch_step;
static __thread BOOL rewatch_producer;

static void rewatch_await( int step )
{
    while (__atomic_load_n( &rewatch_step, __ATOMIC_ACQUIRE ) < step) sched_yield();
}

static void before_cas(void)
{
    if (!rewatch_producer) return;
    rewatch_producer = FALSE;
    __atomic_store_n( &rewatch_step, REWATCH_DRAIN, __ATOMIC_RELEASE );
    rewatch_await( REWATCH_SECOND );
}

static void test_pause( BOOL isb )
{
    unsigned int prior = 99;

    if (isb)
    {
        heat_pause( TRUE );
        return;
    }
    switch (self.stop)
    {
    case PAUSE_HOLD:
        __atomic_store_n( &paused, 1, __ATOMIC_RELEASE );
        for (;;) pthread_testcancel();
    case PAUSE_RACE:
        if (++pauses < 16) break;
        now += heat_sem_one_ns;
        if (!race_inject) break;
        race_inject = 0;
        assert( heat_sem_try_handoff( SLOT, &sem, &prior ) && prior == (unsigned int)sem.count );
        break;
    case PAUSE_TICK:
        now += 1;
        break;
    case PAUSE_POST:
        now += 125;
        if (++pauses == inject_turn) __atomic_fetch_add( &sem.count, inject_count, __ATOMIC_SEQ_CST );
        break;
    case PAUSE_REWATCH:
        if (__atomic_load_n( &rewatch_step, __ATOMIC_ACQUIRE ) >= REWATCH_DRAIN)
            __atomic_store_n( &rewatch_step, REWATCH_SECOND, __ATOMIC_RELEASE );
        else
        {
            __atomic_store_n( &rewatch_step, REWATCH_FIRST, __ATOMIC_RELEASE );
            rewatch_await( REWATCH_DRAIN );
        }
        sched_yield();
        break;
    default:
        now += 125;
        break;
    }
}

/* two takes 5 us apart: the slot is warm for this thread, which is back at once */
static void warm( unsigned int slot )
{
    heat_sem_taken( slot );
    now += 5000;
    heat_sem_taken( slot );
}

/* the same once the bucket has rested */
static void rested( unsigned int slot )
{
    now += HEAT_SEM_REST_NS;
    warm( slot );
}

/* sem.count's own take, as msync_wait_objs has it */
static BOOL take( struct semaphore *s, unsigned int slot )
{
    int cur, next = __atomic_load_n( &s->count, __ATOMIC_SEQ_CST );

    while ((cur = next))
    {
        assert( cur > 0 && cur <= s->max );
        if ((next = __sync_val_compare_and_swap( &s->count, cur, cur - 1 )) != cur) continue;
        heat_sem_taken( slot );
        return TRUE;
    }
    return FALSE;
}

/* nobody holds or watches <slot>'s bucket */
static void check_free( unsigned int slot )
{
    assert( heat_sem_bucket( slot )->state == HEAT_SEM_STATE_IDLE && !heat_sem_bucket( slot )->owner );
}

static void abort_wait( void *arg )
{
    heat_sem_abort( arg );
}

static void *claimant( void *arg )
{
    (void)arg;
    warm( SLOT );
    self.stop = PAUSE_HOLD;
    pthread_cleanup_push( abort_wait, &self );
    heat_sem_watch( SLOT, &sem );
    pthread_cleanup_pop( 1 );
    return NULL;
}

/* Parked-sleeper 0-wake-call test: a sleeper is parked on the semaphore while a spinner watches.
 * Single releases hand off directly with 0 wake calls and 0 spurious wakes. With count > 1 the
 * spin ends at once and leaves the credits in sem->count. */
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
    self.stop = PAUSE_TICK;
    warm( PARK_SLOT );
    for (i = 0; i < PARK_HANDOFFS; i++)
    {
        while (heat_sem_watch( PARK_SLOT, &park_sem ) != HEAT_SEM_TAKEN)
        {
            rested( PARK_SLOT );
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

    /* 3 credits by the normal path: the spin takes none of them itself */
    memset( heat_sem_bucket( PARK_SLOT ), 0, sizeof(struct heat_sem_bucket) );
    self.stop = PAUSE_STEP;
    warm( PARK_SLOT );
    __atomic_store_n( &park_sem.count, 3, __ATOMIC_SEQ_CST );
    assert( heat_sem_watch( PARK_SLOT, &park_sem ) == HEAT_SEM_POSTED );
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

/* Two producers, one releasing single credits and one 2 or 3 at a time, against two waiters that
 * take as msync_wait_objs does. The maximum is small, so both producers run into it. */
#define STRESS_SLOT 42
#define STRESS_SINGLES 20000
#define STRESS_BATCHES 4000
static struct semaphore stress_sem;
static int stress_done, stress_direct, stress_normal, stress_consumed, stress_handed, stress_posted, stress_full;

static void stress_release( int count )
{
    unsigned int prior;
    int cur;

    for (;;)
    {
        if (count == 1 && heat_sem_try_handoff( STRESS_SLOT, &stress_sem, &prior ))
        {
            assert( prior < (unsigned int)stress_sem.max );
            __atomic_fetch_add( &stress_direct, 1, __ATOMIC_RELAXED );
            return;
        }
        cur = __atomic_load_n( &stress_sem.count, __ATOMIC_RELAXED );
        while (cur + count <= stress_sem.max)
        {
            int seen = __sync_val_compare_and_swap( &stress_sem.count, cur, cur + count );
            if (seen == cur)
            {
                __atomic_fetch_add( &stress_normal, count, __ATOMIC_RELAXED );
                return;
            }
            cur = seen;
        }
        __atomic_fetch_add( &stress_full, 1, __ATOMIC_RELAXED );
        sched_yield();
    }
}

static void *stress_singles( void *arg )
{
    int i;
    (void)arg;
    for (i = 0; i < STRESS_SINGLES; i++)
    {
        stress_release( 1 );
        if (!(i & 31)) sched_yield();
    }
    return NULL;
}

static void *stress_batches( void *arg )
{
    int i;
    (void)arg;
    for (i = 0; i < STRESS_BATCHES; i++)
    {
        stress_release( 2 + (i & 1) );
        if (!(i & 7)) sched_yield();
    }
    return NULL;
}

static void *stress_waiter( void *arg )
{
    (void)arg;
    self.stop = PAUSE_TICK;
    for (;;)
    {
        if (take( &stress_sem, STRESS_SLOT ))
        {
            __atomic_fetch_add( &stress_consumed, 1, __ATOMIC_RELAXED );
            continue;
        }
        switch (heat_sem_watch( STRESS_SLOT, &stress_sem ))
        {
        case HEAT_SEM_TAKEN:
            __atomic_fetch_add( &stress_consumed, 1, __ATOMIC_RELAXED );
            __atomic_fetch_add( &stress_handed, 1, __ATOMIC_RELAXED );
            break;
        case HEAT_SEM_POSTED:
            __atomic_fetch_add( &stress_posted, 1, __ATOMIC_RELAXED );
            break;
        case HEAT_SEM_SLEEP:
            if (__atomic_load_n( &stress_done, __ATOMIC_ACQUIRE ) &&
                !__atomic_load_n( &stress_sem.count, __ATOMIC_SEQ_CST ))
                return NULL;
            rested( STRESS_SLOT );
            sched_yield();
            break;
        }
    }
}

static void run_stress(void)
{
    pthread_t singles, batches, waiters[2];
    int i, produced = STRESS_SINGLES + STRESS_BATCHES / 2 * 5;

    memset( heat_sem_bucket( STRESS_SLOT ), 0, sizeof(struct heat_sem_bucket) );
    stress_sem = (struct semaphore){ 0, 8, 2, 0 };
    for (i = 0; i < 2; i++) assert( !pthread_create( &waiters[i], NULL, stress_waiter, NULL ) );
    assert( !pthread_create( &singles, NULL, stress_singles, NULL ) );
    assert( !pthread_create( &batches, NULL, stress_batches, NULL ) );
    assert( !pthread_join( singles, NULL ) );
    assert( !pthread_join( batches, NULL ) );
    __atomic_store_n( &stress_done, 1, __ATOMIC_RELEASE );
    for (i = 0; i < 2; i++) assert( !pthread_join( waiters[i], NULL ) );
    assert( !stress_sem.count );
    check_free( STRESS_SLOT );
    assert( stress_direct + stress_normal == produced && stress_consumed == produced );
    assert( stress_direct > 0 && stress_handed == stress_direct );
    printf( "I ran %d credits (%d handed over, %d through the count, %d spins ended by the count, full %d times), "
            "0 lost and 0 doubled.\n", produced, stress_direct, stress_normal, stress_posted, stress_full );
}

/* the warm test and the rest after a miss */
static void run_warm_test(void)
{
    struct heat_sem_bucket *bucket = heat_sem_bucket( SLOT );
    int i, claims = counters[HC_SEM1_CLAIM];

    memset( bucket, 0, sizeof(*bucket) );
    memset( &heat_sem_history, 0, sizeof(heat_sem_history) );
    self.stop = PAUSE_STEP;
    sem = (struct semaphore){ 0, 100, 2, 0 };

    /* a thread that never took the slot, or took it once, doesn't read the clock for a spin */
    reads = 0;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP && !reads );
    heat_sem_taken( SLOT );
    reads = 0;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP && !reads );
    /* credits further apart than the warm span never claim, however many come */
    for (i = 0; i < 100; i++)
    {
        now += HEAT_SEM_WARM_NS + 1;
        heat_sem_taken( SLOT );
        assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP );
    }
    /* a warm slot says nothing of another, in its own bucket or in the same */
    warm( SLOT );
    assert( heat_sem_watch( SLOT + 1, &sem ) == HEAT_SEM_SLEEP );
    assert( heat_sem_watch( SLOT + ARRAY_SIZE(heat_sem_buckets), &sem ) == HEAT_SEM_SLEEP );
    /* back too late */
    now += HEAT_SEM_BACK_NS + 1;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP );
    assert( counters[HC_SEM1_CLAIM] == claims );

    /* the last ns of both spans claims, and misses */
    now += HEAT_SEM_REST_NS;
    heat_sem_taken( SLOT );
    now += HEAT_SEM_WARM_NS;
    heat_sem_taken( SLOT );
    now += HEAT_SEM_BACK_NS;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP && counters[HC_SEM1_CLAIM] == ++claims );
    check_free( SLOT );
    assert( bucket->rest_until == now + HEAT_SEM_REST_NS );

    /* one miss rests the bucket, warm or not, to the ns */
    for (i = 0; i < 100; i++)
    {
        warm( SLOT );
        assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP );
    }
    now = bucket->rest_until - 5001;
    warm( SLOT );
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP && counters[HC_SEM1_CLAIM] == claims );
    now++;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP && counters[HC_SEM1_CLAIM] == ++claims );
}

/* a release of more than one during the spin */
static void run_posted_test(void)
{
    struct heat_sem_bucket *bucket = heat_sem_bucket( SLOT );
    int posted = counters[HC_SEM1_POSTED], misses = counters[HC_SEM1_MISS];
    unsigned long long start;

    memset( bucket, 0, sizeof(*bucket) );
    sem = (struct semaphore){ 0, 100, 2, 0 };
    warm( SLOT );
    self.stop = PAUSE_POST;
    pauses = 0;
    inject_turn = 3;
    inject_count = 2;
    start = now;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_POSTED );
    /* at the next look, not at the budget's end, and with both credits left for the wait's CAS */
    assert( now - start == 3 * 125 && last_elapsed_ns == 3 * 125 && now - start < heat_sem_one_ns );
    assert( sem.count == 2 );
    check_free( SLOT );
    assert( counters[HC_SEM1_POSTED] == posted + 1 && counters[HC_SEM1_MISS] == misses && !bucket->rest_until );
    /* the wait takes them, and its next spin needs no rest */
    assert( take( &sem, SLOT ) && take( &sem, SLOT ) && !take( &sem, SLOT ) );
    pauses = 0;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_POSTED && sem.count == 2 );
    /* credits there before the spin: it ends before its first pause */
    pauses = 0;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_POSTED && !pauses && sem.count == 2 );
    sem.count = 0;
    self.stop = PAUSE_STEP;
}

static void *rewatch_waiter( void *arg )
{
    (void)arg;
    warm( SLOT );
    self.stop = PAUSE_REWATCH;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_POSTED );
    assert( take( &sem, SLOT ) && take( &sem, SLOT ) && !take( &sem, SLOT ) );
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_TAKEN );
    return NULL;
}

/* jdrly/gw2-on-mac#695: a producer reads a count of 2 and stops before its CAS. The watch ends, the
 * waiter takes both credits, finds the count at 0 and watches the same slot again. A handoff to that
 * second watch would report the 2, which the count hasn't been since before it began. */
static void run_rewatch_test(void)
{
    pthread_t waiter;
    unsigned int prior = 99;

    memset( heat_sem_bucket( SLOT ), 0, sizeof(struct heat_sem_bucket) );
    sem = (struct semaphore){ 0, 3, 2, 0 };
    assert( !pthread_create( &waiter, NULL, rewatch_waiter, NULL ) );
    rewatch_await( REWATCH_FIRST );
    __atomic_store_n( &sem.count, 2, __ATOMIC_SEQ_CST );
    rewatch_producer = TRUE;
    assert( !heat_sem_try_handoff( SLOT, &sem, &prior ) && prior == 99 );
    assert( heat_sem_try_handoff( SLOT, &sem, &prior ) && prior == 0 );
    assert( !pthread_join( waiter, NULL ) && !sem.count );
    check_free( SLOT );
}

#ifdef __aarch64__
static unsigned long long wall_ns(void)
{
    struct timespec ts;
    assert( !clock_gettime( WALL_CLOCK, &ts ) );
    return ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

/* spin_clock.c tests the clock itself; this is heat_sem_watch() on it, a miss each time */
static void check_budget( unsigned int ns )
{
    unsigned long long start, elapsed, rest, best = ~0ull;
    unsigned int freq = heat_counter_freq();
    int i;

    heat_sem_one_ns = ns;
    heat_sem_one_ticks = heat_ns_to_ticks( ns, freq );
    heat_sem_warm_span = heat_ns_to_ticks( HEAT_SEM_WARM_NS, freq );
    heat_sem_rest_span = heat_ns_to_ticks( HEAT_SEM_REST_NS, freq );
    /* a preemption may not make a claim late here */
    heat_sem_back_span = heat_ns_to_ticks( 1000000000, freq );
    for (i = 0; i < 8; i++)
    {
        memset( heat_sem_bucket( SLOT ), 0, sizeof(struct heat_sem_bucket) );
        heat_sem_taken( SLOT );
        heat_sem_history.warm = TRUE;
        last_elapsed_ns = 0;
        reads = 0;
        start = wall_ns();
        assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP );
        elapsed = wall_ns() - start;
        assert( reads == 0 && elapsed + 100 >= ns && !heat_sem_watching( SLOT ) );
        assert( last_elapsed_ns + 1 >= ns && last_elapsed_ns <= elapsed + 100 );
        if (elapsed < best) best = elapsed;
        /* the bucket rests 1 ms of the counter's time from the spin's end */
        rest = heat_sem_bucket( SLOT )->rest_until;
        assert( heat_ticks_to_ns( rest - heat_sem_history.last, freq ) + 1 >= ns + HEAT_SEM_REST_NS );
        assert( rest <= heat_counter_ticks() + heat_sem_rest_span );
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

    alarm( 60 );
    /* 128-byte cache-line alignment (no false sharing on Apple Silicon). */
    assert( sizeof(struct heat_sem_bucket) == 128 );
    assert( __alignof__(struct heat_sem_bucket) == 128 );
    assert( ((uintptr_t)&heat_sem_buckets[1] - (uintptr_t)&heat_sem_buckets[0]) == 128 );

    /* Exclusion and wait-free abort cleanup. */
    assert( !pthread_create( &thread, NULL, claimant, NULL ) );
    for (i = 0; i < 2000 && !__atomic_load_n( &paused, __ATOMIC_ACQUIRE ); i++) usleep( 1000 );
    assert( i < 2000 && heat_sem_watching( 7 ) );
    warm( SLOT );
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
    assert( counters[HC_SEM1_CLAIM] == 1 );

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

    /* The budget ends and a producer wins WATCHING -> HANDED before the cancel's CAS: the credit is
     * the spinner's, and with no rest after it the next spin is on at once. Each hit is a take, so
     * the slot stays warm for as long as they come: 200 us here. */
    memset( heat_sem_bucket( SLOT ), 0, sizeof(struct heat_sem_bucket) );
    sem = (struct semaphore){ 0, 100, 2, 0 };
    warm( SLOT );
    self.stop = PAUSE_RACE;
    for (i = 1; i <= 20; i++)
    {
        pauses = 0;
        race_inject = 1;
        assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_TAKEN );
        assert( pauses == 16 && !race_inject && !sem.count && counters[HC_SEM1_HIT] == i );
        check_free( SLOT );
        assert( !heat_sem_bucket( SLOT )->rest_until );
    }
    /* no producer: a miss */
    pauses = 0;
    assert( heat_sem_watch( SLOT, &sem ) == HEAT_SEM_SLEEP && pauses == 16 && counters[HC_SEM1_MISS] == 1 );
    check_free( SLOT );

    run_warm_test();
    run_posted_test();
    run_rewatch_test();

    /* Parked-sleeper 0-wake-call check and multi-threaded stress test. */
    run_parked_test();
    run_stress();

#ifdef __aarch64__
    self.stop = PAUSE_STEP;
    sem = (struct semaphore){ 0, 100, 2, 0 };
    heat_mode |= HEAT_SPIN_ISB;
    alarm( 5 );
    check_budget( 1000 );
    check_budget( 40000 );
    check_budget( 100000 );
    alarm( 0 );
#endif
    assert( counters[HC_SEM1_CLAIM] == counters[HC_SEM1_HIT] + counters[HC_SEM1_MISS] + counters[HC_SEM1_POSTED] + 1 );
    puts( "I checked exclusion, abort, handoff, the cancel's race, a second watch, overflow, the warm test, the rest, the count and a parked sleeper." );
    return 0;
}
