/* GW2 on Mac (jdrly/gw2-on-mac#517, #532). I share the alert word with the lock spin and FEX. */
#define HEAT_ALERT_PARKING 8

static inline BOOL heat_alert_send( LONG *word, LONG source, BOOL park )
{
    LONG previous = __atomic_fetch_or( word, source, __ATOMIC_SEQ_CST );
    return previous == (park ? HEAT_ALERT_PARKING : 0);
}

static NTSTATUS heat_alert_wait( LONG *word, const ULONGLONG *end, BOOL emulator, BOOL *deferred )
{
    struct timespec timeout;
    unsigned long long start;
    LONG alerts;
    int ret;

    for (;;)
    {
        LONG idle = 0;

        if (end)
        {
            LONGLONG left;
            if (__atomic_load_n( word, __ATOMIC_RELAXED )) goto drain;
            left = update_timeout( *end );
            if (!left)
            {
                if (!emulator && __atomic_load_n( deferred, __ATOMIC_RELAXED ))
                {
                    *deferred = FALSE;
                    return STATUS_ALERTED;
                }
                if (__atomic_load_n( word, __ATOMIC_SEQ_CST )) goto drain;
                return STATUS_TIMEOUT;
            }
            timeout.tv_sec = left / (ULONGLONG)TICKSPERSEC;
            timeout.tv_nsec = (left % TICKSPERSEC) * 100;
        }
        if (__atomic_compare_exchange_n( word, &idle, HEAT_ALERT_PARKING, FALSE,
                                         __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST ))
        {
            if (!emulator && __atomic_load_n( deferred, __ATOMIC_RELAXED ))
            {
                *deferred = FALSE;
                __atomic_fetch_and( word, ~HEAT_ALERT_PARKING, __ATOMIC_SEQ_CST );
                return STATUS_ALERTED;
            }
            start = heat_start();
            ret = futex_wait( word, HEAT_ALERT_PARKING, end ? &timeout : NULL );
            if (start) heat_lock_slept( start );
            if (ret == -1 && errno == ETIMEDOUT)
            {
                __atomic_fetch_and( word, ~HEAT_ALERT_PARKING, __ATOMIC_SEQ_CST );
                return STATUS_TIMEOUT;
            }
        }
    drain:
        alerts = __atomic_exchange_n( word, 0, __ATOMIC_SEQ_CST );
        if (alerts & (TID_ALERT_FROM_PROGRAM | TID_ALERT_FROM_EMULATOR))
        {
            if (emulator && (alerts & TID_ALERT_FROM_PROGRAM)) *deferred = TRUE;
            return STATUS_ALERTED;
        }
    }
}
