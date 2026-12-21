/* GW2 on Mac (jdrly/gw2-on-mac#519, #532): wait-free direct atomic handoff for one spinning
 * waiter per local semaphore bucket. */
#include "heatspin.h"

#define HEAT_SEM_STATE_IDLE       0ull
#define HEAT_SEM_STATE_WATCHING   1ull
#define HEAT_SEM_STATE_HANDED     2ull
#define HEAT_SEM_WATCHING(slot)   ((((unsigned long long)(slot) + 1) << 2) | HEAT_SEM_STATE_WATCHING)
#define HEAT_SEM_HANDED(slot)     ((((unsigned long long)(slot) + 1) << 2) | HEAT_SEM_STATE_HANDED)

#define HEAT_SEM_MISS_STREAK      4u

struct heat_sem_bucket
{
    unsigned long long  state;
    struct thread_data *owner;
    unsigned long long  cooldown_until;
    unsigned int        misses;
} __attribute__((aligned(128)));

static struct heat_sem_bucket heat_sem_buckets[1024];

static inline struct heat_sem_bucket *heat_sem_bucket( unsigned int slot )
{
    return &heat_sem_buckets[slot % ARRAY_SIZE(heat_sem_buckets)];
}

static inline BOOL heat_sem_isb_active(void)
{
#ifdef __aarch64__
    return (heat_mode & HEAT_SPIN_ISB) && heat_sem_one_ticks;
#else
    return FALSE;
#endif
}

static inline unsigned long long heat_sem_cooldown_span( BOOL isb )
{
#ifdef __aarch64__
    if (isb && heat_sem_cooldown_ticks) return heat_sem_cooldown_ticks;
#endif
    return HEAT_SEM_COOLDOWN_NS;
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
    return __atomic_load_n( &heat_sem_bucket( slot )->state, __ATOMIC_ACQUIRE ) == HEAT_SEM_WATCHING( slot );
}

/* Producer side (count == 1): wait-free direct handoff to a watching waiter on <slot>.
 * Preserves exact max-count overflow checking and <*out_current> reporting without touching
 * sem->count or waking parked sleepers. */
static BOOL heat_sem_try_handoff( unsigned int slot, const struct semaphore *sem, unsigned int *out_current )
{
    struct heat_sem_bucket *bucket = heat_sem_bucket( slot );
    unsigned long long watching = HEAT_SEM_WATCHING( slot );
    unsigned long long handed = HEAT_SEM_HANDED( slot );
    unsigned long long expected = watching;
    unsigned int current;

    if (__atomic_load_n( &bucket->state, __ATOMIC_RELAXED ) != watching)
        return FALSE;
    if (!heat_sem_local( sem ))
        return FALSE;

    current = (unsigned int)__atomic_load_n( &sem->count, __ATOMIC_SEQ_CST );
    if (sem->max <= 0 || current >= (unsigned int)sem->max)
        return FALSE;
    if (!__atomic_compare_exchange_n( &bucket->state, &expected, handed, FALSE,
                                      __ATOMIC_SEQ_CST, __ATOMIC_RELAXED ))
        return FALSE;

    heat_count( HC_SEM1_SKIP_WAKE );
    *out_current = current;
    return TRUE;
}

/* Waiter side: claim the bucket if idle and not in cooldown, spin for a direct handoff
 * (never stealing from sem->count while wakes may be in flight), and return TRUE when a
 * credit was handed off directly (WAIT_0). */
static BOOL heat_sem_watch( unsigned int slot, const struct semaphore *sem )
{
    struct heat_sem_bucket *bucket = heat_sem_bucket( slot );
    struct thread_data *empty = NULL;
    unsigned long long watching = HEAT_SEM_WATCHING( slot );
    unsigned long long handed = HEAT_SEM_HANDED( slot );
    unsigned long long until;
    struct heat_spin_clock clock;
    BOOL isb = heat_sem_isb_active();
    BOOL hit = FALSE;
    unsigned int turn;

    if (!heat_sem_local( sem )) return FALSE;
    if (__atomic_load_n( &bucket->owner, __ATOMIC_RELAXED )) return FALSE;
    if ((until = __atomic_load_n( &bucket->cooldown_until, __ATOMIC_RELAXED )) &&
        !heat_spin_reached( heat_spin_clock_now( isb ), until ))
        return FALSE;

    if (!__atomic_compare_exchange_n( &bucket->owner, &empty, get_thread_data(), FALSE,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED ))
        return FALSE;

    if ((until = __atomic_load_n( &bucket->cooldown_until, __ATOMIC_RELAXED )))
    {
        if (!heat_spin_reached( heat_spin_clock_now( isb ), until ))
        {
            __atomic_store_n( &bucket->owner, NULL, __ATOMIC_RELEASE );
            return FALSE;
        }
        __atomic_store_n( &bucket->cooldown_until, 0, __ATOMIC_RELAXED );
    }

    clock = heat_spin_begin_ticks( heat_sem_one_ns, heat_sem_one_ticks );
    __atomic_store_n( &bucket->state, watching, __ATOMIC_SEQ_CST );
    heat_count( HC_SEM1_CLAIM );

    for (turn = 1;; turn++)
    {
        if (__atomic_load_n( &bucket->state, __ATOMIC_ACQUIRE ) == handed)
        {
            hit = TRUE;
            break;
        }
        heat_pause( clock.isb );
        if (!(turn & 15) && heat_spin_expired( &clock ))
            break;
    }

    if (hit)
    {
        __atomic_store_n( &bucket->state, HEAT_SEM_STATE_IDLE, __ATOMIC_RELEASE );
    }
    else
    {
        unsigned long long expected = watching;
        if (!__atomic_compare_exchange_n( &bucket->state, &expected, HEAT_SEM_STATE_IDLE,
                                          FALSE, __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE ))
        {
            /* Producer won WATCHING -> HANDED before cancel: consume it so 0 tokens are lost. */
            __atomic_store_n( &bucket->state, HEAT_SEM_STATE_IDLE, __ATOMIC_RELEASE );
            hit = TRUE;
        }
    }

    if (hit)
    {
        bucket->misses = 0;
        __atomic_store_n( &bucket->cooldown_until, 0, __ATOMIC_RELAXED );
    }
    else if (++bucket->misses >= HEAT_SEM_MISS_STREAK)
    {
        unsigned long long next = heat_spin_clock_now( clock.isb ) + heat_sem_cooldown_span( clock.isb );
        if (!next) next = 1;
        bucket->misses = 0;
        __atomic_store_n( &bucket->cooldown_until, next, __ATOMIC_RELAXED );
    }
    __atomic_store_n( &bucket->owner, NULL, __ATOMIC_RELEASE );
    if (heat_mode & HEAT_COUNT)
        heat_add_ns( hit ? HC_SEM1_HIT : HC_SEM1_MISS, HT_SEM1, heat_spin_elapsed_ns( &clock ) );
    return hit;
}
