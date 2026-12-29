/* gw2: whole mouse-looks with a hidden cursor, played without Wine or a Mac (docs/gw2/adr/0035).
 *
 * A game that turns its camera by WM_MOUSEMOVE hides the cursor while a button is down, adds the cursor's
 * distance from the centre to its camera at each move, and puts the cursor back with SetCursorPos once a
 * frame. mouse_scale.c checks the arithmetic of one move. This plays the whole of it: the mouse, the main
 * thread and its queue, the server's cursor, the messages and the game, a millisecond at a time. What to
 * send, hold and drop is the driver's own code from swtor_mouse.h. The functions named after the methods
 * in swtor_mouse_methods.h only repeat the order of their steps, so a change there has to come here too.
 *
 * It also sweeps the pointer over the windows macOS keeps above the game's fullscreen Space
 * (nativefs_pointer.h, docs/gw2/adr/0026).
 *
 * The controls play the driver's rules from before, and have to fail.
 * It needs no Mac: gcc -std=gnu2x builds it too.
 *
 * Prints "gw2 test mouse_replay: passed" and exits 0, or names each case that failed and exits 1. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../../dlls/winemac.drv/swtor_mouse.h"
#include "../../../dlls/winemac.drv/nativefs_pointer.h"

static int failed;

static void check( bool ok, const char *what )
{
    if (ok) return;
    printf( "gw2 test mouse_replay: %s\n", what );
    failed++;
}

enum { LEFT = 1, RIGHT = 2 };
enum { CENTRE_X = 960, CENTRE_Y = 540 };

struct message
{
    enum { MOVE, DOWN, UP } kind;
    int x, y;       /* the server's cursor, or the button in x */
    int dx, dy;     /* MOVE: what the driver sent */
    bool counts;    /* MOVE: sent under the hold, so the game has to count it once */
};

struct block        /* on the main thread's queue */
{
    enum { HIDE, SHOW, POSITION } kind;
    int x, y;
    unsigned int generation;
};

struct replay
{
    /* the test's choices */
    int frame, latency;     /* milliseconds a frame takes, and between the main thread's turns */
    int ignore;             /* the moves the game ignores at the start of a look */
    bool release_sends;     /* the control: a release sends what is held, whatever waits */
    bool no_generations;    /* the control: a late SetCursorPos counts for the current look */

    int ms;
    /* the server */
    int x, y;
    struct message messages[1024];
    int message_count;
    /* the driver */
    struct block blocks[256];
    int block_count;
    struct swtor_mouse mouse;
    int queued;
    bool hidden, relative, visible;
    int position_x, position_y;
    double mac_x, mac_y;
    int down;
    struct { unsigned int generation; double at; } timers[64];
    int timer_count;
    int sends;              /* relative moves, over all looks */
    struct swtor_mouse_log last;  /* the log of the last look that ended */
    int early_reveals;      /* the cursor showed before it was in place */
    /* the game */
    bool look, moved;
    int buttons, ignored, saved_x, saved_y;
    long camera_x, camera_y;
    long over;              /* what the camera counted more than once, both axes, without a sign */
    unsigned int late_generation;  /* when its other thread began its SetCursorPos at the last unlock */
};

static double now( const struct replay *r )
{
    return r->ms / 1000.0;
}

static void post( struct replay *r, struct message message )
{
    if (r->message_count == sizeof(r->messages) / sizeof(r->messages[0])) check( false, "too many messages" );
    else r->messages[r->message_count++] = message;
}

static void queue( struct replay *r, struct block block )
{
    if (r->block_count == sizeof(r->blocks) / sizeof(r->blocks[0])) check( false, "too many blocks" );
    else r->blocks[r->block_count++] = block;
}

/* the driver's main thread */

static void mouse_send( struct replay *r )
{
    struct swtor_mouse_look *look = &r->mouse.look;
    bool counts = look->recentring && !(look->waiting && swtor_mouse_hold_left( look, now( r ) ) <= 0);
    int x, y;

    if (!r->relative || !swtor_mouse_take_move( look, now( r ), &x, &y )) return;
    r->sends++;
    r->position_x += x, r->position_y += y;
    r->x += x, r->y += y;
    post( r, (struct message){ MOVE, r->x, r->y, x, y, counts } );
}

static void mouse_send_due( struct replay *r )
{
    double wait;

    if (!r->relative) return;
    if (swtor_mouse_send_now( &r->mouse, r->queued, now( r ), &wait )) mouse_send( r );
    else if (wait)
    {
        if (r->timer_count == sizeof(r->timers) / sizeof(r->timers[0])) { check( false, "too many timers" ); return; }
        r->timers[r->timer_count].generation = r->mouse.generation;
        r->timers[r->timer_count++].at = now( r ) + wait;
    }
}

static void mouse_begin( struct replay *r )
{
    r->position_x = floor( r->mac_x ), r->position_y = floor( r->mac_y );
    swtor_mouse_begin( &r->mouse );
    r->relative = true;
}

static void mouse_end( struct replay *r )
{
    if (!r->relative) return;
    mouse_send( r );
    r->mac_x = r->position_x, r->mac_y = r->position_y;
    swtor_mouse_next_generation( &r->mouse );
    r->relative = false;
    r->last = r->mouse.look.log;
    check( fabs( r->last.got_x - r->last.sent_x - r->last.dropped_x - r->mouse.look.sum_x ) < 0.01 &&
           fabs( r->last.got_y - r->last.sent_y - r->last.dropped_y - r->mouse.look.sum_y ) < 0.01,
           "a look's log doesn't add up" );
}

static bool mouse_takes_position( struct replay *r, int x, int y, unsigned int generation )
{
    if (!r->relative) return false;
    r->position_x = x, r->position_y = y;
    if (swtor_mouse_position_taken( &r->mouse, r->no_generations ? r->mouse.generation : generation, r->queued, now( r ) ))
        mouse_send( r );
    return true;
}

static void set_cursor_position( struct replay *r, int x, int y, unsigned int generation )
{
    if (!mouse_takes_position( r, x, y, generation )) r->mac_x = x, r->mac_y = y;
}

static void run_blocks( struct replay *r )
{
    int i;

    for (i = 0; i < r->block_count; i++)
    {
        const struct block *block = &r->blocks[i];

        switch (block->kind)
        {
        case HIDE:
            r->hidden = true;
            r->visible = false;
            if (!r->relative) mouse_begin( r );
            break;
        case SHOW:
            r->hidden = false;
            mouse_end( r );
            if (r->mac_x != r->position_x || r->mac_y != r->position_y) r->early_reveals++;
            r->visible = true;
            break;
        case POSITION:
            set_cursor_position( r, block->x, block->y, block->generation );
            r->queued--;
            if (block->generation != r->mouse.generation) mouse_send_due( r );
            break;
        }
    }
    r->block_count = 0;
}

static void run_timers( struct replay *r )
{
    int i, count = r->timer_count;

    for (i = 0; i < count; i++)
    {
        unsigned int generation = r->timers[i].generation;

        if (r->timers[i].at > now( r )) continue;
        r->timers[i--] = r->timers[--count];
        r->timers[count] = r->timers[--r->timer_count];
        if (swtor_mouse_timer_fired( &r->mouse, generation )) mouse_send_due( r );
    }
}

static void mouse_moves( struct replay *r, double dx, double dy )
{
    if (r->relative)
    {
        swtor_mouse_add_move( &r->mouse.look, dx, dy, 1, 1 );
        mouse_send_due( r );
        return;
    }
    r->mac_x += dx, r->mac_y += dy;
    r->x = floor( r->mac_x ), r->y = floor( r->mac_y );
    post( r, (struct message){ MOVE, r->x, r->y } );
}

static void press( struct replay *r, int button )
{
    r->down |= button;
    swtor_mouse_press( &r->mouse.look );
    post( r, (struct message){ DOWN, button } );
}

static void release( struct replay *r, int button )
{
    r->down &= ~button;
    if (r->relative)
    {
        if (r->release_sends || swtor_mouse_release_sends( &r->mouse, r->queued )) mouse_send( r );
        if (!r->down && !r->release_sends) swtor_mouse_released( &r->mouse );
    }
    post( r, (struct message){ UP, button } );
}

/* the game's calls */

static void SetCursorPos( struct replay *r, int x, int y )
{
    unsigned int generation = r->mouse.generation;

    if (r->x == x && r->y == y) return;  /* the driver isn't asked when nothing changes */
    r->x = x, r->y = y;
    if (r->relative)
    {
        r->queued++;
        queue( r, (struct block){ POSITION, x, y, generation } );
        return;
    }
    /* this one waits for the main thread, after what is queued */
    run_blocks( r );
    set_cursor_position( r, x, y, r->mouse.generation );
}

static void game_frame( struct replay *r )
{
    int i;

    for (i = 0; i < r->message_count; i++)
    {
        const struct message *m = &r->messages[i];
        int x = m->x - CENTRE_X, y = m->y - CENTRE_Y;

        switch (m->kind)
        {
        case DOWN:
            r->buttons |= m->x;
            if (r->look) break;
            r->look = true;
            r->moved = false;
            r->ignored = 0;
            r->saved_x = r->x, r->saved_y = r->y;
            queue( r, (struct block){ HIDE } );
            SetCursorPos( r, CENTRE_X, CENTRE_Y );
            break;
        case UP:
            r->buttons &= ~m->x;
            if (r->buttons || !r->look) break;
            r->look = false;
            SetCursorPos( r, CENTRE_X, CENTRE_Y );
            SetCursorPos( r, r->saved_x, r->saved_y );
            r->late_generation = r->mouse.generation;
            queue( r, (struct block){ SHOW } );
            break;
        case MOVE:
            if (!r->look || r->ignored++ < r->ignore) break;
            r->camera_x += x, r->camera_y += y;
            if (m->counts) r->over += labs( (long)x - m->dx ) + labs( (long)y - m->dy );
            r->moved = true;
            break;
        }
    }
    r->message_count = 0;
    if (r->look && r->moved) SetCursorPos( r, CENTRE_X, CENTRE_Y );
    r->moved = false;
}

/* The game restores the cursor from two threads. The second one began its call at the unlock, and it gets
   to the main thread only now. In a new look the server already has the centre again. */
static void late_restore( struct replay *r )
{
    if (!r->look) r->x = r->saved_x, r->y = r->saved_y;
    r->queued++;
    queue( r, (struct block){ POSITION, r->saved_x, r->saved_y, r->late_generation } );
}

/* one millisecond, in which the mouse moves by <dx>, <dy> */
static void tick( struct replay *r, double dx, double dy )
{
    r->ms++;
    if (dx || dy) mouse_moves( r, dx, dy );
    run_timers( r );
    if (r->ms % r->latency == 0) run_blocks( r );
    if (r->ms % r->frame == 0) game_frame( r );
}

static void ticks( struct replay *r, int count, double dx, double dy )
{
    while (count--) tick( r, dx, dy );
}

/* 60 frames a second, and the cursor somewhere that isn't the centre */
static struct replay start( void )
{
    return (struct replay){ .frame = 16, .latency = 1, .x = 300, .y = 200, .mac_x = 300, .mac_y = 200, .visible = true };
}

/* everything is over: the cursor shows where the game left it, and nothing is on its way */
static void check_over( const struct replay *r, const char *what )
{
    char text[200];

    if (!r->relative && !r->hidden && r->visible && !r->queued && !r->block_count && !r->early_reveals &&
        floor( r->mac_x ) == r->x && floor( r->mac_y ) == r->y) return;
    snprintf( text, sizeof(text), "%s: at the end relative %d, hidden %d, %d SetCursorPos queued, %d early "
              "reveals, the cursor at %g,%g and the server's at %d,%d", what, r->relative, r->hidden, r->queued,
              r->early_reveals, r->mac_x, r->mac_y, r->x, r->y );
    check( false, text );
}

/* a look in which the game re-centres already, and a move of 10 pixels waits for the next SetCursorPos */
static struct replay waiting_look( void )
{
    struct replay r = start();

    press( &r, RIGHT );
    ticks( &r, 40, 0, 0 );
    tick( &r, 3, 0 );
    while (!r.mouse.look.recentring) tick( &r, 0, 0 );
    while (r.ms % r.frame) tick( &r, 0, 0 );
    ticks( &r, 2, 0, 0 );
    tick( &r, 10, 0 );
    check( r.mouse.look.waiting && !r.queued, "no move waits for its SetCursorPos" );
    return r;
}

/* (1) a button goes down, the game ignores the first move, and then it turns with a steady mouse */
static void check_steady( int frame, int ignore )
{
    struct replay r = start();
    long camera_x, camera_y, sent_x, sent_y;
    char what[200];
    int recentres;

    r.frame = frame;
    r.ignore = ignore;
    press( &r, RIGHT );
    ticks( &r, 2 * frame, 0, 0 );
    check( r.relative && !r.visible, "the look doesn't begin" );
    while (!r.mouse.look.recentring && r.ms < 1000) tick( &r, 2, -1 );
    check( r.ms < 1000, "the game never re-centres" );
    while (r.message_count || r.block_count) tick( &r, 0, 0 );
    camera_x = r.camera_x, camera_y = r.camera_y;
    sent_x = r.mouse.look.log.sent_x, sent_y = r.mouse.look.log.sent_y;
    recentres = r.mouse.look.log.recentres;
    ticks( &r, 500, 2, -1 );
    ticks( &r, 200, -3, 0.25 );
    ticks( &r, 100, 0, 0 );

    if (r.over || r.camera_x - camera_x != r.mouse.look.log.sent_x - sent_x ||
        r.camera_y - camera_y != r.mouse.look.log.sent_y - sent_y ||
        fabs( r.mouse.look.sum_x ) >= 1 || fabs( r.mouse.look.sum_y ) >= 1 ||
        r.mouse.look.log.recentres - recentres < 700 / frame - 2)
    {
        snprintf( what, sizeof(what), "a steady turn at %d ms a frame, %d moves ignored: %ld counted twice, the "
                  "camera turned %ld,%ld and the driver sent %ld,%ld", frame, ignore, r.over, r.camera_x - camera_x,
                  r.camera_y - camera_y, r.mouse.look.log.sent_x - sent_x, r.mouse.look.log.sent_y - sent_y );
        check( false, what );
    }
    release( &r, RIGHT );
    ticks( &r, 100, 0, 0 );
    check( !r.last.dropped_x, "a release after a rest drops whole pixels" );
    check_over( &r, "a steady turn" );
}

/* (2) the button goes up while a move waits for its SetCursorPos and the mouse still moves */
static void check_moving_release( void )
{
    struct replay r = waiting_look(), old;
    long camera = r.camera_x;
    int sends;

    tick( &r, 6.5, 0 );
    check( r.mouse.look.sum_x == 6.5 && r.timer_count, "movement isn't held, or has no timer" );
    old = r;

    sends = r.sends;
    release( &r, RIGHT );
    check( r.sends == sends, "a release sends a second move before SetCursorPos" );
    check( r.mouse.look.log.dropped_x == 6.5 && !r.mouse.look.sum_x, "a release keeps or doesn't count the rest" );
    ticks( &r, 200, 0, 0 );
    check( r.sends == sends, "the timer, a restore or the look's end sends what a release dropped" );
    check( r.camera_x - camera == 10 && !r.over, "the camera turned by more than the last move" );
    check_over( &r, "a moving release" );

    /* the control: the driver before sent it, and the game counted the 10 pixels again */
    old.release_sends = true;
    release( &old, RIGHT );
    ticks( &old, 200, 0, 0 );
    check( old.camera_x - camera == 26 && old.over == 10, "the control, a release that sends, counts nothing twice" );

    /* a game that stalls for longer than the hold makes no difference to the release itself */
    r = waiting_look();
    swtor_mouse_add_move( &r.mouse.look, 6, 0, 1, 1 );
    r.ms += 100;
    sends = r.sends;
    release( &r, RIGHT );
    check( r.sends == sends && r.mouse.look.log.dropped_x == 6, "a release after 50 ms sends a second move" );

    /* with a SetCursorPos on its way the move would count from the wrong place */
    r = waiting_look();
    r.latency = 1000;
    while (!r.queued) tick( &r, 0, 0 );
    r.mouse.look.waiting = false;
    swtor_mouse_add_move( &r.mouse.look, 6, 0, 1, 1 );
    sends = r.sends;
    release( &r, RIGHT );
    check( r.sends == sends && r.mouse.look.log.dropped_x == 6, "a release sends ahead of a queued SetCursorPos" );

    /* and what nothing waits for goes out, without its fraction */
    r = waiting_look();
    ticks( &r, 40, 0, 0 );
    swtor_mouse_add_move( &r.mouse.look, 6.25, 0, 1, 1 );
    sends = r.sends;
    release( &r, RIGHT );
    check( r.sends == sends + 1 && r.mouse.look.log.dropped_x == 0.25, "a release drops a move that is due" );

    /* the mouse goes on after the release: the pointer's movement, which the camera doesn't get */
    r = waiting_look();
    camera = r.camera_x;
    tick( &r, 6, 0 );
    release( &r, RIGHT );
    ticks( &r, 5, 3, 0 );
    ticks( &r, 200, 0, 0 );
    check( r.camera_x - camera == 10 && !r.over, "movement after the release turns the camera" );
    check_over( &r, "movement after the release" );
}

/* (3) the button goes up with the mouse at rest */
static void check_still_release( void )
{
    struct replay r = waiting_look();
    long camera;
    int sends;

    ticks( &r, 100, 0, 0 );
    camera = r.camera_x, sends = r.sends;
    release( &r, RIGHT );
    ticks( &r, 200, 0, 0 );
    check( r.sends == sends && r.camera_x == camera && !r.last.dropped_x, "a release at rest sends or drops a move" );
    check( r.x == 300 && r.y == 200, "the cursor isn't back where the button went down" );
    check_over( &r, "a release at rest" );
}

/* (4) left and right to run: one goes up and the look goes on, whichever it is */
static void check_chord( int first )
{
    struct replay r = start();
    long camera;
    int sends;

    press( &r, RIGHT );
    ticks( &r, 5, 0, 0 );
    press( &r, LEFT );
    ticks( &r, 40, 0, 0 );
    tick( &r, 3, 0 );
    while (!r.mouse.look.recentring) tick( &r, 0, 0 );
    ticks( &r, 40, 0, 0 );
    while (r.ms % r.frame != 2) tick( &r, 0, 0 );
    camera = r.camera_x;
    tick( &r, 10, 0 );
    tick( &r, 6, 0 );
    sends = r.sends;
    release( &r, first );
    check( r.sends == sends && r.mouse.look.sum_x == 6 && !r.mouse.look.log.dropped_x,
           "one button of two sends or drops what is held" );
    ticks( &r, 40, 0, 0 );
    check( r.relative && r.camera_x - camera == 16 && !r.over, "one button of two loses movement or counts it twice" );

    while (r.ms % r.frame != 2) tick( &r, 0, 0 );
    tick( &r, 4, 0 );
    tick( &r, 7, 0 );
    release( &r, LEFT + RIGHT - first );
    check( r.mouse.look.log.dropped_x == 7, "the last button keeps what is held" );
    ticks( &r, 200, 0, 0 );
    check( r.camera_x - camera == 20 && !r.over, "the camera turned by more than what went out before the last button" );
    check_over( &r, "a chord" );
}

/* (5) the unlock with its restores from two threads, and the next look right after it */
static void check_relock( bool no_generations )
{
    struct replay r = waiting_look();
    unsigned int recentres;
    long camera;

    r.no_generations = no_generations;
    tick( &r, 6, 0 );
    release( &r, RIGHT );
    while (r.look) tick( &r, 0, 0 );
    check( r.queued == 2 && r.blocks[r.block_count - 1].kind == SHOW, "the unlock isn't two restores and a show" );
    tick( &r, 0, 0 );
    check( r.visible && !r.relative && r.mac_x == 300 && r.mac_y == 200 && !r.queued && !r.early_reveals,
           "the cursor isn't back in place when it shows" );

    /* the next look, up to a move that waits */
    press( &r, RIGHT );
    while (!r.relative) tick( &r, 0, 0 );
    tick( &r, 3, 0 );
    while (!r.mouse.look.recentring) tick( &r, 0, 0 );
    ticks( &r, 2, 0, 0 );
    camera = r.camera_x;
    tick( &r, 10, 0 );
    tick( &r, 6, 0 );
    check( r.mouse.look.waiting && r.mouse.look.sum_x == 6, "the second look holds nothing" );

    recentres = r.mouse.look.log.recentres;
    late_restore( &r );
    run_blocks( &r );
    if (no_generations)
    {
        ticks( &r, 40, 0, 0 );
        check( r.over > 0, "the control, a late restore that counts, counts nothing twice" );
        return;
    }
    check( r.mouse.look.waiting && r.mouse.look.sum_x == 6 && r.mouse.look.log.recentres == recentres,
           "a restore of the look before answers a move of this one" );
    check( !r.queued, "a restore of the look before stays queued" );
    ticks( &r, 40, 0, 0 );
    check( r.camera_x - camera == 16 && !r.over, "a late restore loses movement or counts it twice" );
    release( &r, RIGHT );
    ticks( &r, 200, 0, 0 );
    check( r.x == 300 && r.y == 200, "the cursor isn't back after the second look" );
    check_over( &r, "a rapid second look" );

    /* late, but with no look on: it still puts the cursor back */
    r.mac_x = r.x = 310;
    late_restore( &r );
    ticks( &r, 2, 0, 0 );
    check( r.mac_x == 300, "a late restore doesn't move a cursor that shows" );
    check_over( &r, "a late restore" );
}

/* a move that only waits for a late restore to leave the queue goes out when it has */
static void check_late_queue( void )
{
    struct replay r = start();

    press( &r, RIGHT );
    ticks( &r, 40, 0, 0 );
    r.latency = 1000;
    r.late_generation = r.mouse.generation - 1;
    late_restore( &r );
    tick( &r, 5, 0 );
    check( !r.sends, "a move goes out ahead of a queued SetCursorPos" );
    run_blocks( &r );
    check( r.sends == 1 && !r.queued && !r.mouse.look.sum_x, "a move is stuck behind a late SetCursorPos" );

    /* a timer of the look before does nothing here, and doesn't keep this look from its own */
    r = waiting_look();
    tick( &r, 6, 0 );
    release( &r, RIGHT );
    r.latency = r.frame = 1000;
    tick( &r, 3, 0 );
    check( r.timer_count == 2, "a hold has no timer of its own" );
    check( !swtor_mouse_timer_fired( &r.mouse, r.timers[0].generation ), "the timer of the look before counts" );
    ticks( &r, 60, 0, 0 );
    check( r.mouse.look.log.sent_x == 3 + 10 + 3 && !r.timer_count, "movement after a release is stuck" );
}

/* any mouse, buttons, frame rate and main thread: nothing counts twice under the hold, nothing is stuck,
   and the cursor comes back */
static unsigned int seed;

static int pick( int count )
{
    seed = seed * 1103515245 + 12345;
    return (seed >> 16) % count;
}

static bool play_random( unsigned int number, bool release_sends )
{
    static const int frames[] = { 7, 8, 11, 16, 33 };
    struct replay r = start();
    int before = failed, i, late = 0;
    char what[120];

    seed = number;
    r.frame = frames[pick( 5 )];
    r.latency = 1 + pick( 8 );
    r.ignore = pick( 3 );
    r.release_sends = release_sends;
    snprintf( what, sizeof(what), "random play %u", number );
    for (i = 0; i < 3000; i++)
    {
        bool look = r.look;
        int button = 1 + pick( 2 );

        if (!pick( 60 ))
        {
            if (r.down & button) release( &r, button );
            else press( &r, button );
        }
        tick( &r, pick( 3 ) ? pick( 41 ) / 4.0 - 5 : 0, pick( 3 ) ? pick( 41 ) / 4.0 - 5 : 0 );
        if (look && !r.look) late = 1 + pick( 60 );
        if (late && !--late) late_restore( &r );
        if (pick( 500 )) continue;
        ticks( &r, 120, 0, 0 );
        if (fabs( r.mouse.look.sum_x ) >= 1 || fabs( r.mouse.look.sum_y ) >= 1) check( false, what );
    }
    if (r.down & LEFT) release( &r, LEFT );
    if (r.down & RIGHT) release( &r, RIGHT );
    ticks( &r, 200, 0, 0 );
    if (release_sends) return r.over != 0;
    if (r.over) printf( "gw2 test mouse_replay: %s: %ld pixels counted twice\n", what, r.over ), failed++;
    check_over( &r, what );
    return failed == before;
}

static void check_random( void )
{
    int i, over = 0;

    for (i = 1; i <= 500; i++) if (!play_random( i, false )) return;
    for (i = 1; i <= 500; i++) over += play_random( i, true );
    check( over > 400, "the control, releases that send, counts nothing twice in random play" );
}

/* (6) the pointer over the windows above the game */

struct window
{
    const char *name;
    int top, bottom;  /* in percent of the screen's height, from its top */
    bool wine, fullscreen;
    struct nfs_pointer_window facts;
};

/* wineWindowUnderPoint: with <windows> from the front to the back; returns the Wine window or NULL */
static const struct window *under( const struct window *windows, int count, struct nfs_pointer_scene scene, int y )
{
    const struct window *hit = NULL;
    int i, skipped = 0;

    for (i = 0; i < count; i++)
        if (windows[i].fullscreen && y >= windows[i].top && y < windows[i].bottom) scene.game_below = true;
    for (i = 0; i < count; i++)
    {
        if (y < windows[i].top || y >= windows[i].bottom) continue;
        hit = &windows[i];
        if (hit->wine) return hit;
        if (skipped == NFS_POINTER_MAX_SKIPS || !nfs_pointer_looks_through( &scene ) || !nfs_pointer_skips( &hit->facts )) return NULL;
        skipped++;
    }
    return NULL;
}

/* the game's cursor all the way up the screen, except between <top> and <bottom> percent */
static void sweep( const struct window *windows, int count, struct nfs_pointer_scene scene, int top, int bottom,
                   const char *what )
{
    char text[160];
    int y;

    for (y = 99; y >= 0; y--)
    {
        const struct window *window = under( windows, count, scene, y );

        if (!window == (y >= top && y < bottom)) continue;
        snprintf( text, sizeof(text), "%s: %s at %d%% from the top", what, window ? "the game's cursor" : "the arrow", y );
        check( false, text );
        return;
    }
}

static void check_strip( void )
{
    static const struct window game = { "game", 0, 100, .wine = true, .fullscreen = true };
    static const struct window desktop_game = { "game", 0, 100, .wine = true };
    static const struct window chrome = { "chrome", 0, 5, .facts = { .own = true, .chrome = true } };
    static const struct window panel_chrome = { "chrome", 0, 5, .facts = { .own = true, .chrome = true, .dialog = true } };
    static const struct window hud = { "HUD", 0, 8, .facts = { .own = true } };
    static const struct window server = { "window server", 0, 3 };
    static const struct window clear = { "clear", 0, 5, .facts = { .has_app = true, .clear = true } };
    static const struct window dialog = { "dialog", 30, 60, .facts = { .own = true, .dialog = true } };
    static const struct window foreign = { "application", 0, 5, .facts = { .has_app = true } };
    const struct nfs_pointer_scene space = { .app_active = true, .menu_bar_gone = true };
    struct nfs_pointer_scene scene;
    struct window many[NFS_POINTER_MAX_SKIPS + 2];
    int i;

    /* the game's cursor stays, whatever macOS has above */
    sweep( (struct window[]){ chrome, game }, 2, space, 0, 0, "AppKit's fullscreen window" );
    sweep( (struct window[]){ panel_chrome, game }, 2, space, 0, 0, "AppKit's fullscreen window as a panel" );
    sweep( (struct window[]){ hud, game }, 2, space, 0, 0, "a HUD" );
    sweep( (struct window[]){ hud, server, clear, chrome, game }, 5, space, 0, 0, "all of them" );

    /* the player's own business keeps the arrow */
    scene = space, scene.tracking = true;
    sweep( (struct window[]){ hud, chrome, game }, 3, scene, 0, 8, "an open menu" );
    scene = space, scene.modal = true;
    sweep( (struct window[]){ chrome, game }, 2, scene, 0, 5, "a modal window" );
    scene = space, scene.menu_bar_gone = false;
    sweep( (struct window[]){ chrome, game }, 2, scene, 0, 5, "a Space whose menu bar can drop down" );
    scene = space, scene.app_active = false;
    sweep( (struct window[]){ foreign, game }, 2, scene, 0, 5, "another application in front" );
    sweep( (struct window[]){ chrome, game }, 2, scene, 0, 5, "AppKit's window while inactive" );
    sweep( (struct window[]){ foreign, game }, 2, space, 0, 5, "another application's window above the game" );
    sweep( (struct window[]){ chrome, foreign, game }, 3, space, 0, 5, "another application's window below AppKit's" );
    sweep( (struct window[]){ dialog, chrome, game }, 3, space, 30, 60, "a dialog above the game" );
    sweep( (struct window[]){ chrome, desktop_game }, 2, space, 0, 5, "a game in no Space" );

    /* and it stops looking at some point */
    for (i = 0; i <= NFS_POINTER_MAX_SKIPS; i++) many[i] = hud;
    many[i] = game;
    sweep( many + 1, NFS_POINTER_MAX_SKIPS + 1, space, 0, 0, "as many windows as it looks through" );
    sweep( many, NFS_POINTER_MAX_SKIPS + 2, space, 0, 8, "one window more" );
}

int main( void )
{
    static const int frames[] = { 7, 8, 16, 33 };
    int i, ignore;

    for (i = 0; i < 4; i++)
        for (ignore = 0; ignore <= 2; ignore++) check_steady( frames[i], ignore );
    check_moving_release();
    check_still_release();
    check_chord( LEFT );
    check_chord( RIGHT );
    check_relock( false );
    check_relock( true );
    check_late_queue();
    check_random();
    check_strip();

    if (failed) return 1;
    printf( "gw2 test mouse_replay: passed\n" );
    return 0;
}
