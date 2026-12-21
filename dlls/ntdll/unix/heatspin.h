#ifndef __NTDLL_UNIX_HEATSPIN_H
#define __NTDLL_UNIX_HEATSPIN_H

#ifdef __APPLE__
#include <mach/mach_time.h>
extern mach_timebase_info_data_t heat_timebase __attribute__((visibility("hidden")));
#endif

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

static inline unsigned long long heat_spin_ticks( unsigned int ns, unsigned int numer, unsigned int denom )
{
    return ((unsigned long long)ns * denom + numer - 1) / numer;
}

static inline unsigned long long heat_ticks_to_ns( unsigned long long ticks, unsigned int numer, unsigned int denom )
{
    if (!denom) return 0;
    return (ticks / denom) * numer + (ticks % denom) * numer / denom;
}

static inline void heat_timebase_ratio( unsigned int *numer, unsigned int *denom )
{
#ifdef __APPLE__
    *numer = heat_timebase.numer;
    *denom = heat_timebase.denom;
#elif defined(__aarch64__)
    unsigned long long freq;
    __asm__ __volatile__( "mrs %0, cntfrq_el0" : "=r"(freq) );
    *numer = 1000000000;
    *denom = (unsigned int)freq;
#else
    *numer = 1;
    *denom = 1;
#endif
}

#ifdef __aarch64__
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
    {
        unsigned int numer, denom;
        heat_timebase_ratio( &numer, &denom );
        if (numer && denom)
            return heat_spin_begin_ticks( budget_ns, heat_spin_ticks( budget_ns, numer, denom ) );
    }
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
    if (clock->isb)
    {
        unsigned long long ticks = heat_counter_ticks() - clock->start;
        unsigned int numer, denom;

        heat_timebase_ratio( &numer, &denom );
        return heat_ticks_to_ns( ticks, numer, denom );
    }
#endif
    return heat_now() - clock->start;
}

#endif
