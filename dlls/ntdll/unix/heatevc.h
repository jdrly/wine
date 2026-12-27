/* GW2 on Mac: the private eventcount of WINE_HEAT_WAKE=eventcount, for msync.c
 *
 * With skip alone a release makes a wake call for as long as heat_waiters counts a sleeper, and a
 * woken thread leaves that count only once it runs. Every release until then enters the kernel for
 * nothing. Here the first release after a thread went to sleep claims the wake, and the ones after
 * it see that there is nothing left to do.
 *
 * Who sleeps here: a wait on one semaphore, not alertable, with a finite timeout, while msync's
 * reference count is at most 2 (the server's and this process's). Every other wait sleeps on the
 * shared word as before, and skip, which this mode turns on, decides about those.
 *
 * heat_evc has one word a slot, private to this process. Its lowest bit says that a thread may be
 * asleep on the word, and the rest counts the claims:
 *
 *   waiter (heat_evc_wait)                     releaser (heat_evc_wake)
 *   set the bit, and keep the word             change the semaphore's count (CAS)
 *   full barrier                               full barrier
 *   read the semaphore's count, and            read the word, and if the bit is set
 *   sleep only if it is 0 and the word         add 1, which clears the bit and carries
 *   is still the one it kept                   into the count of claims, and wake all
 *
 * Why no wake is lost. Each side writes, passes a full barrier (dmb ish on arm64) and reads what the
 * other wrote, so a releaser that doesn't see the bit is one whose credit the waiter sees. When it
 * does see the bit, either its claim comes before the kernel's compare, which then fails, or the
 * waiter is asleep and the wake ends its sleep. A claim that another releaser won is as good: the
 * waiter sets the bit again after that claim, behind its barrier, and sees both credits.
 *
 * Why the word counts and isn't a plain flag. Waiter A sets the bit and finds no credit. A release
 * of two clears it, B sets it again and takes one. A flag would read the same to A's compare as
 * before the release, and A would sleep beside the second credit. It takes 2^31 claims inside one
 * such window to bring the same word back.
 *
 * The bit stays set after a timeout and after a wait that found a credit, since another thread may
 * be asleep on it. That costs the next release one wake call which finds nobody.
 *
 * Another process. A release always looks at the word, whatever the reference count is by then, so
 * a second handle in this process changes nothing. A release by another process can't see it, and
 * that process counts only from its first use of the semaphore, which may come after a thread went to
 * sleep here. So no sleep is longer than HEAT_EVC_MAX_NS, and the wait then looks at the semaphore's
 * count and the reference count again: that is the longest such a release can go unseen. */

#define UL_COMPARE_AND_WAIT 0x1  /* private to the process */
#define HEAT_EVC_ARMED      1u
#define HEAT_EVC_MAX_NS     100000000u

/* msync_wait_objs, for a single, non-alertable wait with a timeout: TRUE to sleep in heat_evc_wait() */
static inline BOOL heat_evc_local( unsigned int slot, const struct semaphore *sem )
{
    return (heat_mode & HEAT_WAKE_EVC) && slot < HEAT_EVC_SLOTS && sem->msync_type == MSYNC_SEMAPHORE &&
           __atomic_load_n( &sem->refcount, __ATOMIC_RELAXED ) <= 2;
}

/* STATUS_TIMEOUT only when the time was up on entry, right after the caller failed to take a credit.
 * A sleep that times out returns STATUS_PENDING, so the caller tries once more. */
static NTSTATUS heat_evc_wait( unsigned int slot, const struct semaphore *sem, const struct deadline *end )
{
    ULONGLONG left = update_timeout( end );  /* 100 ns */
    unsigned long long start;
    unsigned int word;
    int ret;

    if (!left) return STATUS_TIMEOUT;
    word = __atomic_fetch_or( &heat_evc[slot], HEAT_EVC_ARMED, __ATOMIC_SEQ_CST ) | HEAT_EVC_ARMED;
    __atomic_thread_fence( __ATOMIC_SEQ_CST );  /* before the count is read */
    if (__atomic_load_n( &sem->count, __ATOMIC_RELAXED )) return STATUS_PENDING;

    start = heat_start();
    ret = ulock_wait( UL_COMPARE_AND_WAIT | ULF_NO_ERRNO, &heat_evc[slot], word,
                      left < HEAT_EVC_MAX_NS / 100 ? left * 100 : HEAT_EVC_MAX_NS );
    if (start) heat_wait_slept( start );
    return ret < 0 ? STATUS_PENDING : STATUS_SUCCESS;
}

/* signal_all, after the count changed */
static void heat_evc_wake( unsigned int slot, const struct semaphore *sem )
{
    unsigned long long start;
    unsigned int word;
    int ret;

    if (slot >= HEAT_EVC_SLOTS || sem->msync_type != MSYNC_SEMAPHORE) return;
    __atomic_thread_fence( __ATOMIC_SEQ_CST );  /* after the count changed */
    word = __atomic_load_n( &heat_evc[slot], __ATOMIC_RELAXED );
    if (!(word & HEAT_EVC_ARMED)) return;
    if (!__atomic_compare_exchange_n( &heat_evc[slot], &word, word + 1, FALSE, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED ))
        return;

    start = heat_start();
    ret = __ulock_wake( UL_COMPARE_AND_WAIT | ULF_WAKE_ALL | ULF_NO_ERRNO, &heat_evc[slot], 0 );
    if (!start) return;
    heat_add( HC_EVC_WAKE );
    heat_wake_done( FALSE, ret != -ENOENT, start );
}
