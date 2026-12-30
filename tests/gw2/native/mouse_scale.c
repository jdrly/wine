/* gw2 (jdrly/gw2-on-mac#59): the Mac driver's speed factor for the GameController mouse's counts
 * (dlls/winemac.drv/gcmouse_scale.h), built natively for macOS and run without Wine. The driver
 * scales each report before it adds it to the sum not yet posted and takes the whole counts out of
 * that sum when it posts, so no fraction of a scaled count gets lost.
 *
 * It also checks the arithmetic of mouse-look with a hidden cursor (swtor_mouse.h, docs/gw2/adr/0035),
 * which goes through the same sum, and that one move goes out per SetCursorPos (jdrly/swtor-on-mac#212).
 * mouse_replay.c plays whole looks, with the buttons and the calls of a game.
 * It needs no Mac: gcc -std=gnu2x builds it too.
 *
 * Prints "gw2 test mouse_scale: passed" and exits 0, or names each case that failed and exits 1. */
#include <stdio.h>
#include <string.h>

#include "../../../dlls/winemac.drv/swtor_mouse.h"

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

/* GCMouse reports that have no whole count yet send nothing, and their fractions go out later */
static void check_report( void )
{
    double sum_x = 0, sum_y = 0;
    long total_x = 0, total_y = 0;
    int i, x, y, sent = 0;

    if (gcmouse_take_report( &sum_x, &sum_y, 0, 0, 1, &x, &y )) fail( "an empty report is sent" );
    for (i = 0; i < 100; i++)
    {
        if (!gcmouse_take_report( &sum_x, &sum_y, 1, -1, 0.25, &x, &y )) continue;
        sent++;
        total_x += x;
        total_y += y;
    }
    if (sent != 25 || total_x != 25 || total_y != 25) fail( "100 reports of a quarter count aren't 25 of one" );
    if (!gcmouse_take_report( &sum_x, &sum_y, 0, 3, 1, &x, &y ) || x || y != -3) fail( "a report on one axis isn't sent" );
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
    struct swtor_mouse_look look = {0};
    long total_x = 0, total_y = 0;
    char what[160];
    int i, x, y;

    for (i = 0; i < n; i++)
    {
        swtor_mouse_add_move( &look, dx, dy, pixels, scale );
        swtor_mouse_take_move( &look, 0, &x, &y );
        total_x += x;
        total_y += y;
    }
    if (total_x == want_x && total_y == want_y && look.sum_x > -1 && look.sum_x < 1 &&
        look.sum_y > -1 && look.sum_y < 1) return;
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

/* A game that turns its camera as SWTOR does, and the driver's steps from swtor_mouse_methods.h. The
   mouse reports every millisecond. The game adds the cursor's distance from the centre to its camera at
   each move, and re-centres after a frame that had one. It ignores the first <ignore> moves, so no
   SetCursorPos answers those. */
enum rule
{
    SEND_ALL,     /* every report at once, as before jdrly/swtor-on-mac#212 */
    HOLD_ALWAYS,  /* each move waits for a SetCursorPos, also before the game's first */
    HOLD,         /* the driver's rule */
};

struct game
{
    struct swtor_mouse_look look;
    enum rule rule;
    int ignore;
    int sent;
    double second;  /* when the second move went out */
    long cursor, camera;
    bool moved;
};

static void game_send( struct game *game, double now )
{
    int x, y;

    if (!swtor_mouse_take_move( &game->look, now, &x, &y )) return;
    if (game->rule == HOLD_ALWAYS) game->look.waiting = true;
    if (++game->sent == 2) game->second = now;
    game->cursor += x;
    if (game->sent <= game->ignore) return;
    game->camera += game->cursor;
    game->moved = true;
}

static void game_recentre( struct game *game, double now )
{
    game->cursor = 0;
    game->moved = false;
    swtor_mouse_recentred( &game->look );
    if (game->rule != SEND_ALL) game_send( game, now );
}

/* a second of the mouse, a turn to the right and part of the way back, at <fps> frames a second, and
   then a second of rest. Returns how far the camera turned after the game's first SetCursorPos, <raw> is
   how far the mouse moved from there, and <second> is when the second move went out. */
static long turn( enum rule rule, int ignore, int fps, long *raw, double *second )
{
    struct game game = { .rule = rule, .ignore = ignore };
    bool started = false;
    int ms, frame = 0;

    *raw = 0;
    for (ms = 1; ms <= 2000; ms++)
    {
        double now = ms / 1000.0;
        int dx = ms > 1000 ? 0 : ms > 700 ? -2 : 1 + ms % 5;

        *raw += dx;
        swtor_mouse_add_move( &game.look, dx, 0, 1, 1 );
        if (rule == SEND_ALL || swtor_mouse_due( &game.look, now )) game_send( &game, now );
        if (ms * fps / 1000 == frame) continue;
        frame = ms * fps / 1000;
        if (!game.moved) continue;
        if (!started)
        {
            started = true;
            game.camera = 0;
            *raw = game.look.sum_x;
        }
        game_recentre( &game, now );
    }
    *second = game.second;
    return game.camera;
}

static void check_turn( int ignore )
{
    long raw_60, raw_120, at_60, at_120;
    double second_60, second_120;
    char what[200];

    at_60 = turn( HOLD, ignore, 60, &raw_60, &second_60 );
    at_120 = turn( HOLD, ignore, 120, &raw_120, &second_120 );
    if (at_60 != raw_60 || at_120 != raw_120)
    {
        snprintf( what, sizeof(what), "%d moves ignored, a turn of %ld pixels at 60 frames a second and %ld "
                  "at 120: %ld and %ld, expected the same", ignore, raw_60, raw_120, at_60, at_120 );
        fail( what );
    }
    if (second_60 != 0.002 || second_120 != 0.002)
    {
        snprintf( what, sizeof(what), "%d moves ignored, the second move goes out at %g ms at 60 frames a "
                  "second and %g at 120, expected 2", ignore, second_60 * 1000, second_120 * 1000 );
        fail( what );
    }

    /* the control: without the hold the same turn has to come out too long, and longer at 60 */
    at_60 = turn( SEND_ALL, ignore, 60, &raw_60, &second_60 );
    at_120 = turn( SEND_ALL, ignore, 120, &raw_120, &second_120 );
    if (at_120 < 2 * raw_120 || at_60 < at_120 * 3 / 2)
    {
        snprintf( what, sizeof(what), "the control, a turn of %ld pixels with every report sent: %ld at 60 "
                  "frames a second, %ld at 120, expected too many", raw_60, at_60, at_120 );
        fail( what );
    }
}

/* the control for an ignored first move: a hold from the start keeps the second one for 50 ms */
static void check_ignored_control( void )
{
    double second_60, second_120;
    char what[160];
    long raw;

    turn( HOLD_ALWAYS, 1, 60, &raw, &second_60 );
    turn( HOLD_ALWAYS, 1, 120, &raw, &second_120 );
    if (second_60 >= 0.05 && second_120 >= 0.05) return;
    snprintf( what, sizeof(what), "the control, a hold from the first move on: the second goes out at %g ms "
              "at 60 frames a second and %g at 120, expected 50 or later", second_60 * 1000, second_120 * 1000 );
    fail( what );
}

static void check( bool ok, const char *what )
{
    if (!ok) fail( what );
}

/* one report of <dx> pixels at <now>; returns whether it goes out at once */
static bool goes_out( struct swtor_mouse_look *look, int dx, double now )
{
    int x, y;

    swtor_mouse_add_move( look, dx, 0, 1, 1 );
    return swtor_mouse_due( look, now ) && swtor_mouse_take_move( look, now, &x, &y );
}

static void check_hold( void )
{
    struct swtor_mouse_look look = {0};
    int x, y;

    /* the first move goes out at once */
    swtor_mouse_add_move( &look, 3, -2, 1, 1 );
    check( swtor_mouse_due( &look, 1 ), "the first move of a mouse-look is held" );
    check( swtor_mouse_take_move( &look, 1, &x, &y ) && x == 3 && y == -2, "the first move isn't whole" );

    /* once a SetCursorPos has followed it, each move waits for the next one */
    swtor_mouse_recentred( &look );
    check( goes_out( &look, 1, 1.001 ), "the first move after SetCursorPos is held" );
    swtor_mouse_add_move( &look, 4, 1, 1, 1 );
    swtor_mouse_add_move( &look, 5, 1, 1, 1 );
    check( !swtor_mouse_due( &look, 1.002 ), "a second move goes out before SetCursorPos" );

    /* and at most 50 ms from the last move, when none comes; then nothing waits until the next one */
    check( !swtor_mouse_due( &look, 1.05 ), "held movement goes out before 50 ms" );
    check( swtor_mouse_due( &look, 1.052 ), "held movement is stuck after 50 ms" );
    check( swtor_mouse_take_move( &look, 1.052, &x, &y ) && x == 9 && y == 2, "the held movement isn't whole" );
    check( goes_out( &look, 1, 1.053 ) && goes_out( &look, 1, 1.054 ),
           "a move is held after 50 ms without SetCursorPos" );
    swtor_mouse_recentred( &look );
    check( goes_out( &look, 1, 1.055 ) && !goes_out( &look, 1, 1.056 ),
           "SetCursorPos doesn't start the hold again after 50 ms without one" );

    /* a move takes all there is, once */
    check( swtor_mouse_take_move( &look, 1.06, &x, &y ) && x == 1 && y == 0, "a move leaves some movement" );
    check( !swtor_mouse_take_move( &look, 1.06, &x, &y ) && !x && !y && !look.sum_x && !look.sum_y,
           "movement is left for the next mouse-look" );

    /* a button's release sent that move, which waits; the next press ends the wait and keeps the movement */
    check( !goes_out( &look, 2, 1.061 ), "a move goes out before SetCursorPos after a release" );
    swtor_mouse_press( &look );
    check( swtor_mouse_due( &look, 1.062 ) && swtor_mouse_take_move( &look, 1.062, &x, &y ) && x == 2,
           "the first move after a press is held or isn't whole" );
    check( goes_out( &look, 1, 1.063 ), "a move is held after a press when the first one was ignored" );

    /* a SetCursorPos ahead of the first move answers none, so it starts no hold */
    memset( &look, 0, sizeof(look) );
    swtor_mouse_recentred( &look );
    check( goes_out( &look, 1, 2 ) && goes_out( &look, 1, 2.001 ),
           "a SetCursorPos ahead of the first move starts the hold" );

    /* movement that cancels out is no move, so it starts no wait */
    swtor_mouse_recentred( &look );
    swtor_mouse_add_move( &look, 2, 0, 1, 1 );
    swtor_mouse_add_move( &look, -2, 0, 1, 1 );
    check( !swtor_mouse_take_move( &look, 2.002, &x, &y ) && !look.waiting, "no movement counts as a move" );
}

/* <n> moves of <dx>, <dy>; returns how often the lost axis is reported */
static int moves( struct swtor_mouse_look *look, int n, double dx, double dy )
{
    int said = 0;

    while (n--) said += swtor_mouse_add_move( look, dx, dy, 2, 1 );
    return said;
}

static void check_lost_axis( void )
{
    struct swtor_mouse_look look = {0};

    check( !moves( &look, 19, -2, 0 ) && !moves( &look, 1, 3, 1 ) && !moves( &look, 19, 2, 0 ),
           "19 moves on one axis are a lost axis" );
    check( moves( &look, 30, 2, 0 ) == 1 && look.log.locks == 1, "20 moves to the side aren't reported once" );
    check( !moves( &look, 40, 0, -2 ) && look.log.locks == 2, "a second run is reported again or not counted" );
    memset( &look, 0, sizeof(look) );
    check( moves( &look, 20, 0, 2 ) == 1, "20 moves down aren't reported" );
    memset( &look, 0, sizeof(look) );
    check( !moves( &look, 100, 1, 0 ) && !moves( &look, 100, 0, 0 ), "slow moves are a lost axis" );
}

int main( void )
{
    static const int every[] = { 1, 2, 3, 7, 1000 };
    int i;

    for (i = 0; i < sizeof(every) / sizeof(every[0]); i++) check_sum( every[i] );
    check_one();
    check_report();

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

    check_turn( 0 );
    check_turn( 1 );
    check_ignored_control();
    check_hold();
    check_lost_axis();

    if (failed) return 1;
    printf( "gw2 test mouse_scale: passed\n" );
    return 0;
}
