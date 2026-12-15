#include <assert.h>
#include <pthread.h>
#include <stdio.h>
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
enum { HEAT_COUNT = 1, HC_SEM1_CLAIM, HC_SEM1_HIT, HC_SEM1_MISS, HC_SEM1_SKIP_WAKE, HT_SEM1, HEAT_SPIN_ISB = 8 };
static int heat_mode = HEAT_COUNT;
static unsigned int heat_sem_one_ns = 10000;
static int counters[HT_SEM1], paused;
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
static void heat_time( int id, int timer, unsigned long long start )
{
    assert( timer == HT_SEM1 && (self.stop == 2 || now - start <= heat_sem_one_ns) );
    heat_count( id );
}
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
    now += self.stop == 2 ? 100000 : 125;
}

static struct semaphore { int count, refcount, multiple_waiters; } sem = { 0, 2, 0 };
#define heat_pause test_pause
#include "../../../dlls/ntdll/unix/heatsem.h"
#undef heat_pause

static void warm(void)
{
    heat_sem_taken( 7, FALSE );
    now += 5000;
    heat_sem_taken( 7, FALSE );
}

static void abort_wait( void *arg )
{
    heat_sem_abort( arg );
}

static void *claimant( void *arg )
{
    warm();
    self.stop = 1;
    pthread_cleanup_push( abort_wait, &self );
    heat_sem_watch( 7, &sem );
    pthread_cleanup_pop( 1 );
    return NULL;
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
    int i;

    heat_sem_one_ns = ns;
    for (i = 0; i < 8; i++)
    {
        now += 2000000;
        warm();
        reads = 0;
        start = wall_ns();
        assert( !heat_sem_watch( 7, &sem ) );
        elapsed = wall_ns() - start;
        assert( reads == 2 && elapsed + 100 >= ns && !heat_sem_watching( 7 ) );
        if (elapsed < best) best = elapsed;
    }
    printf( "I measured %llu ns for a %u ns spin.\n", best, ns );
    assert( best <= ns + 5000 );
}
#endif

int main(void)
{
    pthread_t thread;
    void *result;
    int i;

    assert( !pthread_create( &thread, NULL, claimant, NULL ) );
    for (i = 0; i < 2000 && !__atomic_load_n( &paused, __ATOMIC_ACQUIRE ); i++) usleep( 1000 );
    assert( i < 2000 && heat_sem_watching( 7 ) );
    now += 2000000;
    warm();
    assert( !heat_sem_watch( 7, &sem ) && counters[HC_SEM1_CLAIM] == 1 );
    heat_sem_abort( &self );
    assert( heat_sem_watching( 7 ) );
    assert( !pthread_cancel( thread ) && !pthread_join( thread, &result ) && result == PTHREAD_CANCELED );
    assert( !heat_sem_watching( 7 ) );

    sem.refcount++;
    assert( !heat_sem_watch( 7, &sem ) && !heat_sem_consumed( &sem ) );
    sem.refcount--;
    sem.multiple_waiters++;
    assert( !heat_sem_watch( 7, &sem ) && !heat_sem_consumed( &sem ) );
    sem.multiple_waiters--;
    sem.count = 1;
    assert( heat_sem_watch( 7, &sem ) && !heat_sem_consumed( &sem ) );
    assert( __sync_val_compare_and_swap( &sem.count, 1, 0 ) == 1 && heat_sem_consumed( &sem ) );
    now += 5000;
    heat_sem_taken( 7, TRUE );
    now += 14000;
    assert( !heat_sem_watch( 7, &sem ) && counters[HC_SEM1_CLAIM] == 2 );
    now += 1000;
    reads = 0;
    assert( !heat_sem_watch( 7, &sem ) && counters[HC_SEM1_MISS] == 1 );
    assert( reads == 7 );
    for (i = 0; i < 100; i++)
    {
        now += 5000;
        heat_sem_taken( 7, FALSE );
        assert( !heat_sem_watch( 7, &sem ) );
    }
    for (i = 0; i < 100; i++)
    {
        now += 2000000;
        heat_sem_taken( 7, FALSE );
        assert( !heat_sem_watch( 7, &sem ) );
    }
    assert( counters[HC_SEM1_CLAIM] == 3 && counters[HC_SEM1_MISS] == 1 );
    warm();
    self.stop = 2;
    assert( !heat_sem_watch( 7, &sem ) && counters[HC_SEM1_MISS] == 2 && !heat_sem_watching( 7 ) );
    assert( heat_spin_ticks( 100, 125, 3 ) == 3 );
    assert( heat_spin_ticks( 1000000, 1, 0xffffffffu ) == 4294967295000000ull );
    assert( heat_spin_ticks( 1000000, 125, 3 ) == 24000 );
    assert( !heat_spin_reached( ~0ull, 2 ) && !heat_spin_reached( 1, 2 ) );
    assert( heat_spin_reached( 2, 2 ) && heat_spin_reached( 0, ~0ull ) );
#ifdef __aarch64__
#ifdef __APPLE__
    assert( !mach_timebase_info( &heat_timebase ) );
#endif
    now = heat_sem_bucket( 7 )->next;
    self.stop = 0;
    heat_mode |= HEAT_SPIN_ISB;
    alarm( 5 );
    check_budget( 1000 );
    check_budget( 40000 );
    check_budget( 100000 );
    alarm( 0 );
#endif
    puts( "I checked exclusion, cancellation, reuse, shared waits, duty, idle gaps and preemption." );
    return 0;
}
