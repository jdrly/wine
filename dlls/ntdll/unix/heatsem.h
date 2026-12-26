/* GW2 on Mac (jdrly/gw2-on-mac#519, #532, #550, #695): wait-free direct atomic handoff for one spinning
 * waiter per local semaphore bucket.
 *
 * Who spins. A thread spins on a slot only while the slot is warm for it: it took the slot's last
 * two credits within HEAT_SEM_WARM_NS of each other, and it is back within HEAT_SEM_BACK_NS of the
 * second. A miss rests the bucket for HEAT_SEM_REST_NS, for every thread. A hit doesn't. So a cold
 * semaphore costs no spin, and one that goes quiet costs at most one budget a rest.
 *
 * How a spin ends. The state goes IDLE -> WATCHING -> IDLE, or HANDED in between when a release of
 * one credit gives it to the spinner. Whatever ends the spin, the spinner leaves WATCHING with one
 * CAS, and where that fails a producer handed it a credit first, which it takes. It never takes from
 * sem->count here: when the count rises, from a release of more than one or one that came before
 * WATCHING, it stops and goes back to the wait's own CAS, as a thread that had just arrived would.
 *
 * When a handoff happens. No CAS covers both the state and sem->count, so the state's upper half
 * numbers the bucket's watches. A producer reads the state, then sem->count, then hands over with a
 * CAS from the state it read. When that succeeds, the same watch was on all along, also when the
 * count was read. The release and the wait it ends both count from that read: the credit comes and
 * goes at once, on top of a count below the maximum, which is the previous count the release reports.
 * What other threads do to sem->count after the read comes after both. */
#include "heatspin.h"

#define HEAT_SEM_STATE_IDLE       0ull
#define HEAT_SEM_STATE_WATCHING   1ull
#define HEAT_SEM_STATE_HANDED     2ull
/* the lower half of the state */
#define HEAT_SEM_WATCHING(slot)   ((((unsigned long long)(slot) + 1) << 2) | HEAT_SEM_STATE_WATCHING)
#define HEAT_SEM_HANDED(slot)     ((((unsigned long long)(slot) + 1) << 2) | HEAT_SEM_STATE_HANDED)

enum heat_sem_result
{
    HEAT_SEM_SLEEP,   /* no spin, or a miss: sleep as before */
    HEAT_SEM_TAKEN,   /* a producer handed this thread a credit: the wait is over */
    HEAT_SEM_POSTED,  /* sem->count rose: try to take from it */
};

struct heat_sem_bucket
{
    unsigned long long  state;
    struct thread_data *owner;
    unsigned long long  rest_until;  /* in the spin clock's unit */
    unsigned int        watches;     /* the state's upper half; only the owner changes it */
} __attribute__((aligned(128)));

static struct heat_sem_bucket heat_sem_buckets[1024];

/* this thread's last take on a wait that may spin */
static __thread struct
{
    unsigned long long last;  /* in the spin clock's unit */
    unsigned int       slot;
    BOOL               warm;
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
        __atomic_exchange_n( &bucket->state, HEAT_SEM_STATE_IDLE, __ATOMIC_ACQ_REL );
        __atomic_store_n( &bucket->owner, NULL, __ATOMIC_RELEASE );
    }
}

static inline BOOL heat_sem_local( const struct semaphore *sem )
{
    return __atomic_load_n( &sem->refcount, __ATOMIC_RELAXED ) <= 2 &&
           !__atomic_load_n( &sem->multiple_waiters, __ATOMIC_SEQ_CST );
}

static inline BOOL heat_sem_watching( unsigned int slot )
{
    return (unsigned int)__atomic_load_n( &heat_sem_bucket( slot )->state, __ATOMIC_ACQUIRE ) == HEAT_SEM_WATCHING( slot );
}

/* Producer side (count == 1): wait-free direct handoff to a watching waiter on <slot>.
 * Preserves exact max-count overflow checking and <*out_current> reporting without touching
 * sem->count or waking parked sleepers. */
static BOOL heat_sem_try_handoff( unsigned int slot, const struct semaphore *sem, unsigned int *out_current )
{
    struct heat_sem_bucket *bucket = heat_sem_bucket( slot );
    /* acquire: sem->count is read after the state, or the read could be from before the watch */
    unsigned long long watching = __atomic_load_n( &bucket->state, __ATOMIC_ACQUIRE );
    unsigned long long handed = watching - HEAT_SEM_WATCHING( slot ) + HEAT_SEM_HANDED( slot );
    unsigned int current;

    if ((unsigned int)watching != HEAT_SEM_WATCHING( slot ))
        return FALSE;
    if (!heat_sem_local( sem ))
        return FALSE;

    current = (unsigned int)__atomic_load_n( &sem->count, __ATOMIC_SEQ_CST );
    if (sem->max <= 0 || current >= (unsigned int)sem->max)
        return FALSE;
    if (!__atomic_compare_exchange_n( &bucket->state, &watching, handed, FALSE,
                                      __ATOMIC_SEQ_CST, __ATOMIC_RELAXED ))
        return FALSE;

    heat_count( HC_SEM1_SKIP_WAKE );
    *out_current = current;
    return TRUE;
}

/* Waiter side: this thread took a credit of <slot>, from the count or from a producer's hand. */
static void heat_sem_taken( unsigned int slot )
{
    unsigned long long now = heat_spin_clock_now( !!(heat_mode & HEAT_SPIN_ISB) );

    heat_sem_history.warm = heat_sem_history.slot == slot && now - heat_sem_history.last <= heat_sem_warm_span;
    heat_sem_history.slot = slot;
    heat_sem_history.last = now;
}

/* Waiter side: on a warm slot, claim the bucket if it is free and rested, and spin until a producer
 * hands over a credit, sem->count rises or the budget ends. The rules are at the top. */
static enum heat_sem_result heat_sem_watch( unsigned int slot, const struct semaphore *sem )
{
    struct heat_sem_bucket *bucket = heat_sem_bucket( slot );
    struct thread_data *empty = NULL;
    unsigned long long watching, expected;
    enum heat_sem_result ret = HEAT_SEM_SLEEP;
    struct heat_spin_clock clock;
    unsigned int turn;

    if (!heat_sem_history.warm || heat_sem_history.slot != slot || !heat_sem_local( sem )) return HEAT_SEM_SLEEP;
    if (__atomic_load_n( &bucket->owner, __ATOMIC_RELAXED )) return HEAT_SEM_SLEEP;

    clock = heat_spin_begin_ticks( heat_sem_one_ns, heat_sem_one_ticks );
    if (clock.start - heat_sem_history.last > heat_sem_back_span ||
        !heat_spin_reached( clock.start, __atomic_load_n( &bucket->rest_until, __ATOMIC_RELAXED ) ))
        return HEAT_SEM_SLEEP;
    if (!__atomic_compare_exchange_n( &bucket->owner, &empty, get_thread_data(), FALSE,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED ))
        return HEAT_SEM_SLEEP;
    /* another thread's miss may have ended between the two */
    if (!heat_spin_reached( clock.start, __atomic_load_n( &bucket->rest_until, __ATOMIC_RELAXED ) ))
    {
        __atomic_store_n( &bucket->owner, NULL, __ATOMIC_RELEASE );
        return HEAT_SEM_SLEEP;
    }

    expected = watching = (unsigned long long)++bucket->watches << 32 | HEAT_SEM_WATCHING( slot );
    __atomic_store_n( &bucket->state, watching, __ATOMIC_SEQ_CST );
    heat_count( HC_SEM1_CLAIM );

    for (turn = 1; __atomic_load_n( &bucket->state, __ATOMIC_ACQUIRE ) == watching; turn++)
    {
        if (__atomic_load_n( &sem->count, __ATOMIC_ACQUIRE ) > 0)
        {
            ret = HEAT_SEM_POSTED;
            break;
        }
        heat_pause( clock.isb );
        if (!(turn & 15) && heat_spin_expired( &clock )) break;
    }

    if (!__atomic_compare_exchange_n( &bucket->state, &expected, HEAT_SEM_STATE_IDLE,
                                      FALSE, __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE ))
    {
        /* HANDED, during the spin or just before my CAS: the credit is mine, so 0 are lost */
        __atomic_store_n( &bucket->state, HEAT_SEM_STATE_IDLE, __ATOMIC_RELEASE );
        ret = HEAT_SEM_TAKEN;
    }

    if (ret == HEAT_SEM_TAKEN) heat_sem_taken( slot );
    else if (ret == HEAT_SEM_SLEEP)
        __atomic_store_n( &bucket->rest_until, heat_spin_clock_now( clock.isb ) + heat_sem_rest_span, __ATOMIC_RELAXED );
    __atomic_store_n( &bucket->owner, NULL, __ATOMIC_RELEASE );
    if (heat_mode & HEAT_COUNT)
        heat_add_ns( ret == HEAT_SEM_TAKEN ? HC_SEM1_HIT : ret == HEAT_SEM_POSTED ? HC_SEM1_POSTED : HC_SEM1_MISS,
                     HT_SEM1, heat_spin_elapsed_ns( &clock ) );
    return ret;
}
