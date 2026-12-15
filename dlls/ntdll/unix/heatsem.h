#include "heatspin.h"

struct heat_sem_bucket
{
    struct thread_data *owner;
    unsigned int watching;
    unsigned long long start, next;
};

static struct heat_sem_bucket heat_sem_buckets[1024];
static __thread struct
{
    unsigned int slot;
    unsigned long long last;
    BOOL warm;
} heat_sem_history;

static inline struct heat_sem_bucket *heat_sem_bucket( unsigned int slot )
{
    return &heat_sem_buckets[slot % ARRAY_SIZE(heat_sem_buckets)];
}

static void heat_sem_abort( struct thread_data *data )
{
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(heat_sem_buckets); i++)
    {
        struct heat_sem_bucket *bucket = &heat_sem_buckets[i];
        if (__atomic_load_n( &bucket->owner, __ATOMIC_RELAXED ) != data) continue;
        __atomic_store_n( &bucket->watching, 0, __ATOMIC_RELAXED );
        __atomic_store_n( &bucket->owner, NULL, __ATOMIC_RELEASE );
    }
}

static BOOL heat_sem_local( const struct semaphore *sem )
{
    return __atomic_load_n( &sem->refcount, __ATOMIC_RELAXED ) <= 2 &&
           !__atomic_load_n( &sem->multiple_waiters, __ATOMIC_SEQ_CST );
}

static BOOL heat_sem_watching( unsigned int slot )
{
    return __atomic_load_n( &heat_sem_bucket( slot )->watching, __ATOMIC_RELAXED ) == slot + 1;
}

static BOOL heat_sem_consumed( const struct semaphore *sem )
{
    if (!heat_sem_local( sem ) || __atomic_load_n( &sem->count, __ATOMIC_SEQ_CST )) return FALSE;
    heat_count( HC_SEM1_SKIP_WAKE );
    return TRUE;
}

static void heat_sem_finish( unsigned int slot, BOOL hit )
{
    struct heat_sem_bucket *bucket = heat_sem_bucket( slot );
    unsigned long long now = heat_now(), start = bucket->start, rest = 3 * (now - start);

    if (!hit && rest < 1000000) rest = 1000000;
    bucket->next = now + rest;
    __atomic_store_n( &bucket->watching, 0, __ATOMIC_RELAXED );
    __atomic_store_n( &bucket->owner, NULL, __ATOMIC_RELEASE );
    if (heat_mode & HEAT_COUNT) heat_time( hit ? HC_SEM1_HIT : HC_SEM1_MISS, HT_SEM1, start );
}

static void heat_sem_taken( unsigned int slot, BOOL claimed )
{
    unsigned long long now = heat_now();

    heat_sem_history.warm = heat_sem_history.slot == slot && now - heat_sem_history.last <= 250000;
    heat_sem_history.slot = slot;
    heat_sem_history.last = now;
    if (claimed) heat_sem_finish( slot, TRUE );
}

static BOOL heat_sem_watch( unsigned int slot, const struct semaphore *sem )
{
    struct heat_sem_bucket *bucket = heat_sem_bucket( slot );
    struct thread_data *empty = NULL;
    struct heat_spin_clock clock;
    unsigned int turn = 0;

    if (!heat_sem_history.warm || heat_sem_history.slot != slot || !heat_sem_local( sem )) return FALSE;
    clock = heat_spin_begin( heat_sem_one_ns );
    if (clock.start - heat_sem_history.last > 100000 ||
        !__atomic_compare_exchange_n( &bucket->owner, &empty, get_thread_data(), FALSE,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED )) return FALSE;
    if (clock.start < bucket->next)
    {
        __atomic_store_n( &bucket->owner, NULL, __ATOMIC_RELEASE );
        return FALSE;
    }
    bucket->next = clock.start + 4 * heat_sem_one_ns;
    bucket->start = clock.start;
    __atomic_store_n( &bucket->watching, slot + 1, __ATOMIC_RELAXED );
    heat_count( HC_SEM1_CLAIM );
    do
    {
        if (__atomic_load_n( &sem->count, __ATOMIC_ACQUIRE )) return TRUE;
        heat_pause( clock.isb );
    } while ((++turn & 15) || !heat_spin_expired( &clock ));
    heat_sem_finish( slot, FALSE );
    return FALSE;
}
