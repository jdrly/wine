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

#ifdef __aarch64__
static inline unsigned long long heat_counter_ticks(void)
{
    unsigned long long ticks;
    __asm__ __volatile__( "mrs %0, cntvct_el0" : "=r"(ticks) :: "memory" );
    return ticks;
}
#endif

static inline struct heat_spin_clock heat_spin_begin( unsigned long long budget )
{
    struct heat_spin_clock clock = { heat_now(), budget, FALSE };

#ifdef __aarch64__
    if (heat_mode & HEAT_SPIN_ISB)
    {
#ifdef __APPLE__
        unsigned int numer = heat_timebase.numer, denom = heat_timebase.denom;
#else
        unsigned long long freq;
        unsigned int numer = 1000000000, denom;
        __asm__ __volatile__( "mrs %0, cntfrq_el0" : "=r"(freq) );
        denom = freq;
#endif
        if (numer && denom)
        {
            clock.isb = TRUE;
            clock.deadline = heat_counter_ticks() + heat_spin_ticks( budget, numer, denom );
        }
    }
#endif
    return clock;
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

#endif
