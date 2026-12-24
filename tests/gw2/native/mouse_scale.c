/* gw2 (jdrly/gw2-on-mac#59): the Mac driver's speed factor for the GameController mouse's counts
 * (dlls/winemac.drv/gcmouse_scale.h), built natively for macOS and run without Wine. The driver
 * scales each report before it adds it to the sum not yet posted and takes the whole counts out of
 * that sum when it posts, so no fraction of a scaled count gets lost.
 *
 * It also checks the arithmetic of mouse-look with a hidden cursor (swtor_mouse.h, docs/gw2/adr/0035),
 * which goes through the same sum.
 *
 * Prints "gw2 test mouse_scale: passed" and exits 0, or names each case that failed and exits 1. */
#include <stdio.h>
#include <string.h>

#include "../../../dlls/winemac.drv/swtor_mouse.h"

double gcmouse_scale = 1;

static int failed;

static void fail( const char *what )
{
    printf( "gw2 test mouse_scale: %s\n", what );
    failed++;
}

/* <n> reports of <dx>, <dy> at <scale>, posted after every <every>-th report and at the end, as
   cocoa_gcmouse.m posts them; returns the counts posted and leaves the sums' fractions */
static void move( int n, float dx, float dy, double scale, int every, long *x, long *y,
                  double *sum_x, double *sum_y )
{
    int i;

    *x = *y = 0;
    *sum_x = *sum_y = 0;
    for (i = 1; i <= n; i++)
    {
        gcmouse_add_movement( sum_x, sum_y, dx, dy, scale );
        if (i % every && i < n) continue;
        *x += gcmouse_take_counts( sum_x );
        *y += gcmouse_take_counts( sum_y );
    }
}

static void check_sum( int every )
{
    double sum_x, sum_y;
    long x, y;
    char what[160];

    /* test 5: 1,000 reports of 0.3 counts at 1.5 are 450 counts, whichever reports the posts
       fall after */
    move( 1000, 0.3f, 0.3f, 1.5, every, &x, &y, &sum_x, &sum_y );
    if (x == 450 && y == -450 && sum_x >= 0 && sum_x < 1 && sum_y <= 0 && sum_y > -1) return;
    snprintf( what, sizeof(what), "1,000 reports of 0.3 at 1.5, a post every %d: %ld, %ld counts posted, "
              "%g, %g left, expected 450, -450", every, x, y, sum_x, sum_y );
    fail( what );
}

static void check_one( void )
{
    double sum_x = 0, sum_y = 0;
    float engine_x = 0, engine_y = 0;
    unsigned int seed = 59;
    int i;

    for (i = 0; i < 100000; i++)
    {
        float dx, dy;

        /* deltas of every size GameController reports, both signs, fractions included */
        seed = seed * 1103515245 + 12345;
        dx = (float)(int)(seed >> 8 & 0xffff) / 997 - 32;
        seed = seed * 1103515245 + 12345;
        dy = (float)(int)(seed >> 8 & 0xffff) / 61 - 500;
        if (i % 3 == 0) dx /= 4096;
        gcmouse_add_movement( &sum_x, &sum_y, dx, dy, 1 );
        engine_x += dx;
        engine_y -= dy;
        if (sum_x != engine_x || sum_y != engine_y)
        {
            fail( "at 1 a sum differs from the engine's" );
            return;
        }

        if (gcmouse_take_counts( &sum_x ) != (int)engine_x ||
            gcmouse_take_counts( &sum_y ) != (int)engine_y)
        {
            fail( "at 1 the counts posted differ from the engine's" );
            return;
        }
        engine_x -= (int)engine_x;
        engine_y -= (int)engine_y;
    }
}

static void check_parse( const char *str, bool ok, double want )
{
    double scale = 1;
    char what[160];

    if (gcmouse_parse_scale( str, &scale ) == ok && scale == (ok ? want : 1)) return;
    snprintf( what, sizeof(what), "\"%s\": %s, %g, expected %s", str, ok ? "refused" : "taken", scale,
              ok ? "taken" : "refused, the factor kept" );
    fail( what );
}

/* <n> mouse events of <dx>, <dy> points, at the pixels a point has and the factor */
static void check_look( int n, double dx, double dy, double pixels, double scale, long want_x, long want_y )
{
    double sum_x = 0, sum_y = 0;
    long total_x = 0, total_y = 0;
    char what[160];
    int i, x, y;

    for (i = 0; i < n; i++)
    {
        swtor_mouse_take_move( &sum_x, &sum_y, dx, dy, pixels, scale, &x, &y );
        total_x += x;
        total_y += y;
    }
    if (total_x == want_x && total_y == want_y && sum_x > -1 && sum_x < 1 && sum_y > -1 && sum_y < 1) return;
    snprintf( what, sizeof(what), "mouse-look, %d events of %g, %g at %g pixels and %g: %ld, %ld pixels, "
              "expected %ld, %ld", n, dx, dy, pixels, scale, total_x, total_y, want_x, want_y );
    fail( what );
}

/* the Windows cursor at <pos> points after <moved> pixels, on a screen from <first> to <end> */
static void check_follow( double pos, int moved, double pixels, double first, double end, double want )
{
    double got = swtor_mouse_follow( pos, moved, pixels, first, end );
    char what[160];

    if (got == want) return;
    snprintf( what, sizeof(what), "the cursor at %g after %d pixels at %g a point: %g, expected %g",
              pos, moved, pixels, got, want );
    fail( what );
}

int main( void )
{
    static const int every[] = { 1, 2, 3, 7, 1000 };
    int i;

    for (i = 0; i < sizeof(every) / sizeof(every[0]); i++) check_sum( every[i] );
    check_one();

    check_parse( "1.5", true, 1.5 );
    check_parse( "1", true, 1 );
    check_parse( "0.25", true, 0.25 );
    check_parse( "100", true, 100 );
    check_parse( "", false, 0 );
    check_parse( "0", false, 0 );
    check_parse( "-1.5", false, 0 );
    check_parse( "100.5", false, 0 );
    check_parse( ".5", true, 0.5 );
    check_parse( "1e3", false, 0 );
    check_parse( "1e1", false, 0 );
    check_parse( "0x10", false, 0 );
    check_parse( "0x1p0", false, 0 );
    check_parse( "+1.5", false, 0 );
    check_parse( " 1.5", false, 0 );
    check_parse( "1.5.2", false, 0 );
    check_parse( ".", false, 0 );
    check_parse( "1,5", false, 0 );
    check_parse( "1.5x", false, 0 );
    check_parse( "fast", false, 0 );
    check_parse( "nan", false, 0 );
    check_parse( "inf", false, 0 );

    /* whole points keep their direction, y down as in Windows, and a point has two pixels in Retina
       mode; a slow move's fractions add up, and the factor counts once */
    check_look( 1, 3, -5, 1, 1, 3, -5 );
    check_look( 1, 3, -5, 2, 1, 6, -10 );
    check_look( 1000, 0.25, -0.25, 1, 1, 250, -250 );
    check_look( 1000, 0.25, -0.25, 2, 1.5, 750, -750 );
    check_look( 3, 1, 1, 1, 0.5, 1, 1 );

    check_follow( 500, 10, 1, 0, 1920, 510 );
    check_follow( 500, -11, 2, 0, 1920, 494.5 );
    check_follow( 500, 4000, 2, 0, 1920, 1919 );
    check_follow( -500, -4000, 2, -1280, 1920, -1280 );

    if (failed) return 1;
    printf( "gw2 test mouse_scale: passed\n" );
    return 0;
}
