#ifndef __NTDLL_UNIX_HEATSPIN_H
#define __NTDLL_UNIX_HEATSPIN_H

struct heat_spin_clock
{
    unsigned long long start, deadline;
    BOOL isb;
};

static inline void heat_pause( BOOL isb )
{
#ifdef __aarch64__
    if (isb) __asm__ __volatile__( "isb" ::: "memory" );
    else __asm__ __volatile__( "yield" ::: "memory" );
#else
    YieldProcessor();
#endif
}

/* cntvct_el0 ticks and nanoseconds, by the rate cntfrq_el0 states and nothing else. Mach's timebase
 * is another clock's: on my M5 Max mach_absolute_time() runs at 24 MHz and cntvct_el0 at 1 GHz
 * (jdrly/gw2-on-mac#156, #550). CNTFRQ_EL0 has 32 bits and both remainders stay below 2^30 or the
 * rate, so no product passes 2^63. I round a budget up, so a spin isn't shorter than asked, and
 * an elapsed time down. */
static inline unsigned long long heat_ns_to_ticks( unsigned long long ns, unsigned int freq )
{
    return ns / 1000000000 * freq + (ns % 1000000000 * freq + 999999999) / 1000000000;
}

static inline unsigned long long heat_ticks_to_ns( unsigned long long ticks, unsigned int freq )
{
    if (!freq) return 0;
    return ticks / freq * 1000000000 + ticks % freq * 1000000000 / freq;
}

#ifdef __aarch64__
static inline unsigned int heat_counter_freq(void)
{
    unsigned long long freq;
    __asm__ __volatile__( "mrs %0, cntfrq_el0" : "=r"(freq) );
    return freq;
}

static inline unsigned long long heat_counter_ticks(void)
{
    unsigned long long ticks;
    __asm__ __volatile__( "mrs %0, cntvct_el0" : "=r"(ticks) :: "memory" );
    return ticks;
}
#endif

static inline unsigned long long heat_spin_clock_now( BOOL isb )
{
#ifdef __aarch64__
    if (isb) return heat_counter_ticks();
#endif
    return heat_now();
}

static inline struct heat_spin_clock heat_spin_begin_ticks( unsigned long long budget_ns,
                                                            unsigned long long budget_ticks )
{
    struct heat_spin_clock clock;

#ifdef __aarch64__
    if ((heat_mode & HEAT_SPIN_ISB) && budget_ticks)
    {
        unsigned long long now = heat_counter_ticks();
        clock.start = now;
        clock.deadline = now + budget_ticks;
        clock.isb = TRUE;
        return clock;
    }
#endif
    clock.start = heat_now();
    clock.deadline = budget_ns;
    clock.isb = FALSE;
    return clock;
}

static inline struct heat_spin_clock heat_spin_begin( unsigned long long budget_ns )
{
#ifdef __aarch64__
    if (heat_mode & HEAT_SPIN_ISB)
        return heat_spin_begin_ticks( budget_ns, heat_ns_to_ticks( budget_ns, heat_counter_freq() ) );
#endif
    return heat_spin_begin_ticks( budget_ns, 0 );
}

static inline BOOL heat_spin_reached( unsigned long long now, unsigned long long deadline )
{
    return now - deadline < (1ull << 63);
}

static inline BOOL heat_spin_expired( const struct heat_spin_clock *clock )
{
#ifdef __aarch64__
    if (clock->isb) return heat_spin_reached( heat_counter_ticks(), clock->deadline );
#endif
    return heat_now() - clock->start >= clock->deadline;
}

static inline unsigned long long heat_spin_elapsed_ns( const struct heat_spin_clock *clock )
{
#ifdef __aarch64__
    if (clock->isb) return heat_ticks_to_ns( heat_counter_ticks() - clock->start, heat_counter_freq() );
#endif
    return heat_now() - clock->start;
}

#endif
