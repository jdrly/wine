/* gw2 (jdrly/gw2-on-mac#550): heatspin.h's clock. A spin with WINE_HEAT_SPIN_ISB reads cntvct_el0,
 * and up to #550 its ticks went through Mach's timebase, a clock of another rate on my M5 Max
 * (cntvct_el0 1 GHz, mach_absolute_time() 24 MHz): 20 us lasted 0.48 us and was logged as 20.
 *
 * 1. The conversions, both ways, against 128-bit arithmetic, at 24 MHz, 1 GHz and other rates.
 * 2. On arm64, real ISB spins against the system's clock, which has to agree with the budget and
 *    with the time the spin logs.
 *
 * On a Mac whose two clocks both run at 24 MHz, the second can't tell one from the other. So the
 * names of Mach's clock are poisoned below: heatspin.h can't use them for a spin and still build
 * here, whatever Mac or Linux box runs this. */
#include <stdio.h>
#include <time.h>
#ifdef __APPLE__
#include <mach/mach_time.h>
#define WALL_CLOCK CLOCK_UPTIME_RAW  /* mach_absolute_time() in ns; CLOCK_MONOTONIC counts in us */
#else
#define WALL_CLOCK CLOCK_MONOTONIC
#endif

typedef int BOOL;
#define TRUE 1
#define FALSE 0
#define YieldProcessor() ((void)0)
#define HEAT_SPIN_ISB 1

static unsigned int heat_mode = HEAT_SPIN_ISB;
static int failed, now_reads;

static unsigned long long wall_ns( void )
{
    struct timespec ts;
    if (clock_gettime( WALL_CLOCK, &ts )) { perror( "clock_gettime" ); failed++; }
    return ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static unsigned long long heat_now( void )
{
    now_reads++;
    return wall_ns();
}

#pragma GCC poison mach_timebase_info mach_timebase_info_data_t mach_absolute_time heat_timebase
#include "../../../dlls/ntdll/unix/heatspin.h"

#define CHECK(cond, ...) do { \
        if (!(cond) && failed++ < 20) { printf( "gw2 test spin_clock: line %d: ", __LINE__ ); printf( __VA_ARGS__ ); puts( "" ); } \
    } while (0)

static void convert( unsigned long long v, unsigned int freq )
{
    unsigned __int128 up = ((unsigned __int128)v * freq + 999999999) / 1000000000;
    unsigned __int128 down = (unsigned __int128)v * 1000000000 / freq;

    if (up == (unsigned long long)up)
        CHECK( heat_ns_to_ticks( v, freq ) == up, "%llu ns at %u Hz gave %llu ticks", v, freq, heat_ns_to_ticks( v, freq ) );
    if (down == (unsigned long long)down)
        CHECK( heat_ticks_to_ns( v, freq ) == down, "%llu ticks at %u Hz gave %llu ns", v, freq, heat_ticks_to_ns( v, freq ) );
}

static void conversions( void )
{
    /* 24 MHz and 1 GHz are Apple's; the others are rates of other ARMv8 and v9 chips, and the ends */
    static const unsigned int freqs[] = { 24000000, 1000000000, 1, 19200000, 25000000, 31250000, 38400000, 50000000,
                                          54000000, 62500000, 100000000, 200000000, 999999937, 1050000000, ~0u };
    static const unsigned int budgets[] = { 1000, 20000, 30000, 40000, 100000, 250000, 1000000 };
    unsigned long long ns, v;
    unsigned int i, j;

    CHECK( heat_ns_to_ticks( 20000, 24000000 ) == 480, "20 us at 24 MHz" );
    CHECK( heat_ns_to_ticks( 20000, 1000000000 ) == 20000, "20 us at 1 GHz" );
    CHECK( heat_ticks_to_ns( 480, 24000000 ) == 20000, "480 ticks at 24 MHz" );
    CHECK( heat_ticks_to_ns( 20000, 1000000000 ) == 20000, "20,000 ticks at 1 GHz" );
    CHECK( heat_ns_to_ticks( 100, 24000000 ) == 3, "a budget rounds up" );
    CHECK( heat_ticks_to_ns( 25, 24000000 ) == 1041, "an elapsed time rounds down" );
    CHECK( !heat_ns_to_ticks( 0, 24000000 ) && !heat_ticks_to_ns( 0, 24000000 ), "0" );
    CHECK( !heat_ticks_to_ns( 480, 0 ), "a counter that states no rate" );
    /* the bug: a budget by one rate on a counter of the other is 41.67 times off */
    ns = heat_ticks_to_ns( heat_ns_to_ticks( 20000, 24000000 ), 1000000000 );
    CHECK( ns == 480, "24 MHz ticks on a 1 GHz counter took %llu ns", ns );
    ns = heat_ticks_to_ns( heat_ns_to_ticks( 20000, 1000000000 ), 24000000 );
    CHECK( ns == 833333, "1 GHz ticks on a 24 MHz counter took %llu ns", ns );

    for (i = 0; i < sizeof(freqs) / sizeof(freqs[0]); i++)
    {
        for (j = 0; j < 64; j++)
        {
            convert( 1ull << j, freqs[i] );
            convert( (1ull << j) - 1, freqs[i] );
            convert( ~0ull - (1ull << j), freqs[i] );
        }
        convert( freqs[i], freqs[i] );
        convert( freqs[i] - 1, freqs[i] );
        for (v = 999999990; v < 1000000010; v++) convert( v, freqs[i] );
        /* there and back: not shorter, and longer by less than one tick */
        for (j = 0; j < sizeof(budgets) / sizeof(budgets[0]); j++)
        {
            ns = heat_ticks_to_ns( heat_ns_to_ticks( budgets[j], freqs[i] ), freqs[i] );
            CHECK( ns + 1 >= budgets[j] && ns <= budgets[j] + 1000000000ull / freqs[i] + 1,
                   "%u ns at %u Hz came back as %llu", budgets[j], freqs[i], ns );
        }
    }
    CHECK( !heat_spin_reached( ~0ull, 2 ) && !heat_spin_reached( 1, 2 ), "a deadline past the wrap" );
    CHECK( heat_spin_reached( 2, 2 ) && heat_spin_reached( 0, ~0ull ), "a deadline before the wrap" );
}

#ifdef __aarch64__
/* The spin's loop as heatspin.c and msync.c have it. No run may be shorter than the budget, in
 * the wall's time or its own; a preempted one is longer, so only the shortest has an upper bound. */
static void spin( unsigned int budget, BOOL clamped )
{
    unsigned long long t0, wall, logged, best_wall = ~0ull, best_logged = ~0ull;
    struct heat_spin_clock clock;
    unsigned int turn;
    int i;

    for (i = 0; i < 50; i++)
    {
        t0 = wall_ns();
        clock = clamped ? heat_spin_begin( budget )
                        : heat_spin_begin_ticks( budget, heat_ns_to_ticks( budget, heat_counter_freq() ) );
        CHECK( clock.isb, "the spin doesn't use the counter" );
        for (turn = 1;; turn++)
        {
            heat_pause( clock.isb );
            if (!(turn & 15) && heat_spin_expired( &clock )) break;
        }
        logged = heat_spin_elapsed_ns( &clock );
        wall = wall_ns() - t0;
        /* the wall's own tick is up to 42 ns */
        CHECK( wall + 100 >= budget, "a %u ns spin lasted %llu ns", budget, wall );
        CHECK( logged + 1 >= budget && logged <= wall + 100, "a %u ns spin of %llu ns logged %llu ns", budget, wall, logged );
        if (wall < best_wall) best_wall = wall;
        if (logged < best_logged) best_logged = logged;
    }
    printf( "gw2 test spin_clock: %u ns%s: the shortest of 50 spins lasted %llu ns and logged %llu ns\n",
            budget, clamped ? " cut to a deadline" : "", best_wall, best_logged );
    CHECK( best_wall <= budget + budget / 10 + 5000, "every %u ns spin lasted %llu ns or more", budget, best_wall );
    CHECK( best_logged <= budget + budget / 10 + 5000, "every %u ns spin logged %llu ns or more", budget, best_logged );
}

/* the rate cntfrq_el0 states is the one the counter keeps, over 20 ms; the best of five, as a
 * preemption between two reads makes one worse */
static void rate( void )
{
    struct timespec ms20 = { 0, 20000000 };
    unsigned long long t0, c0, wall = 0, ns = 0;
    int i;

    for (i = 0; i < 5; i++)
    {
        t0 = wall_ns();
        c0 = heat_counter_ticks();
        nanosleep( &ms20, NULL );
        ns = heat_ticks_to_ns( heat_counter_ticks() - c0, heat_counter_freq() );
        wall = wall_ns() - t0;
        if (ns >= wall - wall / 100 && ns <= wall + wall / 100) break;
    }
    printf( "gw2 test spin_clock: cntfrq_el0 %u Hz, %llu ns by the counter in %llu ns\n", heat_counter_freq(), ns, wall );
    CHECK( i < 5, "the counter is off by more than 1%%" );
}
#endif

int main( void )
{
    conversions();
#ifdef __aarch64__
    rate();
    spin( 1000, FALSE );
    spin( 20000, FALSE );
    spin( 20000, TRUE );
    spin( 30000, FALSE );
    spin( 1000000, FALSE );
    CHECK( !now_reads, "an ISB spin read heat_now() %d times", now_reads );
#else
    (void)heat_mode;
    (void)now_reads;
    puts( "gw2 test spin_clock: not arm64, so I only ran the arithmetic" );
#endif
    if (failed) printf( "gw2 test spin_clock: %d checks failed\n", failed );
    else puts( "gw2 test spin_clock: passed" );
    return !!failed;
}
