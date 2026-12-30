/* gw2: whole mouse-looks with a hidden cursor, played without Wine or a Mac (docs/gw2/adr/0035).
 *
 * A game that turns its camera by WM_MOUSEMOVE hides the cursor while a button is down, adds the cursor's
 * distance from the centre to its camera at each move, and puts the cursor back with SetCursorPos once a
 * frame. mouse_scale.c checks the arithmetic of one move. This plays the whole of it: the mouse, the main
 * thread and its queue, the server's cursor and its messages, the thread that reads them and the game, a
 * millisecond at a time. What to send, hold and drop, and whom to wake, is the driver's own code from
 * swtor_mouse.h. The functions named after the methods in swtor_mouse_methods.h only repeat the order of
 * their steps, so a change there has to come here too.
 *
 * The server is as server/queue.c has it: a SetCursorPos queues a move of its own, a move merges into the last
 * message when that is a move too, and a message stays queued while the reading thread takes its copy. A move
 * merged into it in that time is lost. The reading thread asks the driver only after a wake.
 *
 * At the end the same steps run on real threads. Lint builds this for TSan too.
 *
 * It also sweeps the pointer over the windows macOS keeps above the game's fullscreen Space
 * (nativefs_pointer.h, docs/gw2/adr/0026).
 *
 * The controls play the driver's rules from before, and have to fail.
 * It needs no Mac: gcc -std=gnu2x builds it too.
 *
 * Prints "gw2 test mouse_replay: passed" and exits 0, or names each case that failed and exits 1. */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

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
    int dx, dy;     /* MOVE: what the driver sent of it */
    bool counts;    /* MOVE: sent under the hold, so the game has to count it once */
};

struct messages
{
    struct message list[1024];
    int count;
};

struct block        /* on the main thread's queue */
{
    enum { HIDE, SHOW } kind;
};

struct replay
{
    /* the test's choices */
    int frame, latency;     /* milliseconds a frame takes, and between the main thread's turns */
    int reading;            /* milliseconds between two reads */
    int ignore;             /* the moves the game ignores at the start of a look */
    bool main_sends;        /* the control: the main thread sends, also while a message is being read */
    bool release_sends;     /* the control: a release sends what is held, whatever waits */
    bool press_resets;      /* the control: a second button ends the hold too */

    int ms;
    /* the server */
    int x, y;
    struct messages queue;
    long lost;              /* movement merged into a message on its way out, or replaced by a SetCursorPos before
                               a read, both axes, without a sign */
    /* the driver */
    struct block blocks[256];
    int block_count;
    struct swtor_mouse mouse;
    bool woken;             /* the reading thread has to ask the driver */
    bool main_due;          /* main_sends: the main thread has to send */
    int wakes;
    double timer_at;        /* 0 without one */
    bool hidden, visible;
    double mac_x, mac_y;
    int down;
    int sends;              /* relative moves, over all looks */
    struct swtor_mouse_log last;  /* the log of the last look that ended */
    int early_reveals;      /* the cursor showed before it was in place */
    /* the game */
    struct messages read;   /* what its window's thread has read since the last frame */
    bool look, moved;
    int buttons, ignored, saved_x, saved_y;
    long camera_x, camera_y;
    long over;              /* what the camera counted more than once, both axes, without a sign */
};

static struct replay *playing;  /* for the two calls out of swtor_mouse.h */
static int thread;              /* its address stands for the game's queue */

static double now( const struct replay *r )
{
    return r->ms / 1000.0;
}

static void wake( void *queue )
{
    check( queue == &thread, "the wake goes to another thread's queue" );
    playing->wakes++;
    if (playing->main_sends) playing->main_due = true;
    else playing->woken = true;
}

static void later( double seconds )
{
    check( !playing->timer_at, "a second timer is on its way" );
    playing->timer_at = now( playing ) + seconds;
}

static void add( struct messages *messages, struct message message )
{
    if (messages->count == sizeof(messages->list) / sizeof(messages->list[0])) check( false, "too many messages" );
    else messages->list[messages->count++] = message;
}

static void queue( struct replay *r, struct block block )
{
    if (r->block_count == sizeof(r->blocks) / sizeof(r->blocks[0])) check( false, "too many blocks" );
    else r->blocks[r->block_count++] = block;
}

/* the server gets a move: to a position, or by <dx>, <dy> from the driver. <reading> says that the first
   message is on its way out. */
static void server_move( struct replay *r, int x, int y, int dx, int dy, bool counts, bool reading )
{
    struct message *last = r->queue.count ? &r->queue.list[r->queue.count - 1] : NULL;

    r->x = x, r->y = y;
    if (!last || last->kind != MOVE)
    {
        add( &r->queue, (struct message){ MOVE, x, y, dx, dy, counts } );
        return;
    }
    if (!dx && !dy)  /* a SetCursorPos, and what nobody has read of the moves before is gone */
    {
        r->lost += labs( last->dx ) + labs( last->dy );
        last->dx = last->dy = 0;
    }
    last->x = x, last->y = y;
    last->dx += dx, last->dy += dy;
    last->counts = counts;
    if (reading && r->queue.count == 1) r->lost += labs( dx ) + labs( dy );
}

/* the driver */

/* what macdrv_swtor_mouse_send does, <on_main> for the control */
static void mouse_send( struct replay *r, bool on_main )
{
    struct swtor_mouse_look *look = &r->mouse.look;
    bool counts = look->recentring && !(look->waiting && swtor_mouse_hold_left( look, now( r ) ) <= 0);
    struct swtor_mouse_target target;
    int x, y;

    if (!swtor_mouse_take( &r->mouse, &thread, now( r ), &target, &x, &y )) return;
    r->sends++;
    server_move( r, r->x + x, r->y + y, x, y, counts, on_main );
}

static void main_turn( struct replay *r )
{
    if (r->main_due) mouse_send( r, true );
    r->main_due = false;
}

static void mouse_end( struct replay *r )
{
    const struct swtor_mouse_log *log = &r->mouse.look.log;

    if (!swtor_mouse_is_on( &r->mouse )) return;
    pthread_mutex_lock( &r->mouse.lock );
    r->mac_x = r->mouse.x, r->mac_y = r->mouse.y;
    swtor_mouse_end( &r->mouse );
    pthread_mutex_unlock( &r->mouse.lock );
    r->last = *log;
    check( fabs( log->got_x - log->sent_x - log->dropped_x ) < 0.01 &&
           fabs( log->got_y - log->sent_y - log->dropped_y ) < 0.01, "a look's log doesn't add up" );
}

static void run_blocks( struct replay *r )
{
    int i;

    for (i = 0; i < r->block_count; i++)
    {
        switch (r->blocks[i].kind)
        {
        case HIDE:
            r->hidden = true;
            r->visible = false;
            if (!swtor_mouse_is_on( &r->mouse )) swtor_mouse_begin( &r->mouse, floor( r->mac_x ), floor( r->mac_y ) );
            break;
        case SHOW:
            r->hidden = false;
            mouse_end( r );
            if (r->mac_x != r->mouse.x || r->mac_y != r->mouse.y) r->early_reveals++;
            r->visible = true;
            break;
        }
    }
    r->block_count = 0;
}

static void run_timer( struct replay *r )
{
    if (!r->timer_at || r->timer_at > now( r )) return;
    r->timer_at = 0;
    swtor_mouse_timer_fired( &r->mouse, now( r ) );
}

static void mouse_moves( struct replay *r, double dx, double dy )
{
    static const struct swtor_mouse_target target = { .queue = &thread, .pixels = 1, .left = -1e6, .top = -1e6,
                                                      .right = 1e6, .bottom = 1e6 };

    if (swtor_mouse_is_on( &r->mouse ))
    {
        swtor_mouse_moved( &r->mouse, &target, dx, dy, 1, now( r ) );
        return;
    }
    r->mac_x += dx, r->mac_y += dy;
    server_move( r, floor( r->mac_x ), floor( r->mac_y ), 0, 0, false, false );
}

static void press( struct replay *r, int button )
{
    r->down |= button;
    swtor_mouse_button_down( &r->mouse, r->press_resets ? button : r->down, button );
    add( &r->queue, (struct message){ DOWN, button } );
}

static void release( struct replay *r, int button )
{
    r->down &= ~button;
    if (r->release_sends)
    {
        r->mouse.look.waiting = false;
        mouse_send( r, false );
    }
    else swtor_mouse_button_up( &r->mouse, r->down );
    add( &r->queue, (struct message){ UP, button } );
}

/* the thread that reads the game's messages: macdrv_ProcessEvents ahead of each read, as PeekMessage has it */
static void pump( struct replay *r )
{
    for (;;)
    {
        struct message message;

        if (r->woken)
        {
            r->woken = false;
            mouse_send( r, false );
        }
        if (!r->queue.count) return;
        message = r->queue.list[0];
        main_turn( r );  /* it can come between the copy and the removal */
        memmove( r->queue.list, r->queue.list + 1, --r->queue.count * sizeof(message) );
        add( &r->read, message );
    }
}

/* the game's calls */

static void SetCursorPos( struct replay *r, int x, int y )
{
    if (r->x == x && r->y == y) return;  /* the driver isn't asked when nothing changes */
    server_move( r, x, y, 0, 0, false, false );
    if (swtor_mouse_set_position( &r->mouse, x, y, now( r ) )) return;
    /* this one waits for the main thread, after what is queued */
    run_blocks( r );
    if (!swtor_mouse_set_position( &r->mouse, x, y, now( r ) )) r->mac_x = r->mouse.x = x, r->mac_y = r->mouse.y = y;
}

static void game_frame( struct replay *r )
{
    int i;

    for (i = 0; i < r->read.count; i++)
    {
        const struct message *m = &r->read.list[i];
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
            queue( r, (struct block){ SHOW } );
            break;
        case MOVE:
            if (!r->look) break;
            if ((m->dx || m->dy) && r->ignored++ < r->ignore) break;
            r->camera_x += x, r->camera_y += y;
            if (m->counts) r->over += labs( (long)x - m->dx ) + labs( (long)y - m->dy );
            r->moved = true;
            break;
        }
    }
    r->read.count = 0;
    if (r->look && r->moved)
    {
        SetCursorPos( r, CENTRE_X, CENTRE_Y );
        pump( r );  /* its other thread reads on right away */
    }
    r->moved = false;
}

/* one millisecond, in which the mouse moves by <dx>, <dy> */
static void tick( struct replay *r, double dx, double dy )
{
    playing = r;
    r->ms++;
    if (dx || dy) mouse_moves( r, dx, dy );
    run_timer( r );
    main_turn( r );
    if (r->ms % r->latency == 0) run_blocks( r );
    if (r->ms % r->reading == 0) pump( r );
    if (r->ms % r->frame == 0) game_frame( r );
}

static void ticks( struct replay *r, int count, double dx, double dy )
{
    while (count--) tick( r, dx, dy );
}

/* 60 frames a second, and the cursor somewhere that isn't the centre */
static struct replay start( void )
{
    return (struct replay){ .frame = 16, .latency = 1, .reading = 1, .x = 300, .y = 200, .mac_x = 300, .mac_y = 200,
                            .visible = true,
                            .mouse = { .lock = PTHREAD_MUTEX_INITIALIZER, .wake = wake, .later = later, .x = 300, .y = 200 } };
}

/* everything is over: the cursor shows where the game left it, and nothing is on its way */
static void check_over( const struct replay *r, const char *what )
{
    char text[200];

    if (!swtor_mouse_is_on( &r->mouse ) && !r->hidden && r->visible && !r->block_count && !r->early_reveals &&
        !r->queue.count && floor( r->mac_x ) == r->x && floor( r->mac_y ) == r->y) return;
    snprintf( text, sizeof(text), "%s: at the end relative %d, hidden %d, %d messages, %d early reveals, the cursor "
              "at %g,%g and the server's at %d,%d", what, swtor_mouse_is_on( &r->mouse ), r->hidden, r->queue.count,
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
    check( r.mouse.look.waiting && !r.queue.count, "no move waits for its SetCursorPos" );
    return r;
}

/* (1) a button goes down, the game ignores the first move, and then it turns with a steady mouse */
static void check_steady( int frame, int ignore, int reading )
{
    struct replay r = start();
    long camera_x, camera_y, sent_x, sent_y;
    char what[240];
    int recentres;

    r.frame = frame;
    r.ignore = ignore;
    r.reading = reading;
    press( &r, RIGHT );
    ticks( &r, 2 * frame, 0, 0 );
    check( swtor_mouse_is_on( &r.mouse ) && !r.visible, "the look doesn't begin" );
    while (!r.mouse.look.recentring && r.ms < 1000) tick( &r, 2, -1 );
    check( r.ms < 1000, "the game never re-centres" );
    ticks( &r, 4 * frame, 0, 0 );
    camera_x = r.camera_x, camera_y = r.camera_y;
    sent_x = r.mouse.look.log.sent_x, sent_y = r.mouse.look.log.sent_y;
    recentres = r.mouse.look.log.recentres;
    ticks( &r, 500, 2, -1 );
    ticks( &r, 200, -3, 0.25 );
    ticks( &r, 100, 0, 0 );

    if (r.over || r.lost || r.camera_x - camera_x != 400 || r.camera_y - camera_y != -450 ||
        r.mouse.look.log.sent_x - sent_x != 400 || r.mouse.look.log.sent_y - sent_y != -450 ||
        r.mouse.look.log.recentres - recentres < 700 / frame - 2)
    {
        snprintf( what, sizeof(what), "a steady turn at %d ms a frame, %d moves ignored, a read each %d ms: %ld "
                  "counted twice, %ld lost, the camera turned %ld,%ld and the driver sent %ld,%ld", frame, ignore,
                  reading, r.over, r.lost, r.camera_x - camera_x, r.camera_y - camera_y,
                  r.mouse.look.log.sent_x - sent_x, r.mouse.look.log.sent_y - sent_y );
        check( false, what );
    }
    release( &r, RIGHT );
    ticks( &r, 100, 0, 0 );
    check( !r.last.dropped_x, "a release after a rest drops whole pixels" );
    check_over( &r, "a steady turn" );
}

/* the control: the main thread sends the move that SetCursorPos lets go, while the reading thread has a copy
   of the one that call queued. It is lost, the game sees a move of nothing and re-centres, and so on. */
static void check_main_sends( void )
{
    struct replay r = start();
    long camera;

    r.main_sends = true;
    press( &r, RIGHT );
    ticks( &r, 40, 0, 0 );
    while (!r.mouse.look.recentring) tick( &r, 2, 0 );
    camera = r.camera_x;
    ticks( &r, 1000, 2, 0 );
    check( r.lost > 1800 && r.camera_x - camera < 200, "the control, moves from the main thread, loses nothing" );
}

/* (2) the button goes up while a move waits for its SetCursorPos and the mouse still moves */
static void check_moving_release( void )
{
    struct replay r = waiting_look(), old;
    long camera = r.camera_x;
    int sends, wakes = r.wakes;

    tick( &r, 6.5, 0 );
    check( r.mouse.look.sum_x == 6.5 && r.timer_at, "movement isn't held, or has no timer" );
    check( r.wakes == wakes, "held movement wakes the reading thread" );
    old = r;

    sends = r.sends;
    release( &r, RIGHT );
    check( r.mouse.look.log.dropped_x == 6.5 && !r.mouse.look.sum_x, "a release keeps or doesn't count the rest" );
    ticks( &r, 200, 0, 0 );
    check( r.sends == sends, "the release, the timer, a restore or the look's end sends what was held" );
    check( r.camera_x - camera == 10 && !r.over, "the camera turned by more than the last move" );
    check_over( &r, "a moving release" );

    /* the control: an earlier driver sent it, and the game counted the 10 pixels again */
    old.release_sends = true;
    playing = &old;
    release( &old, RIGHT );
    ticks( &old, 200, 0, 0 );
    check( old.camera_x - camera == 26 && old.over == 10, "the control, a release that sends, counts nothing twice" );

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
    check( swtor_mouse_is_on( &r.mouse ) && r.camera_x - camera == 16 && !r.over,
           "one button of two loses movement or counts it twice" );

    while (r.ms % r.frame != 2) tick( &r, 0, 0 );
    tick( &r, 4, 0 );
    tick( &r, 7, 0 );
    release( &r, LEFT + RIGHT - first );
    check( r.mouse.look.log.dropped_x == 7, "the last button keeps what is held" );
    ticks( &r, 200, 0, 0 );
    check( r.camera_x - camera == 20 && !r.over, "the camera turned by more than what went out before the last button" );
    check_over( &r, "a chord" );
}

/* a click with the left button during a look: the hold goes on, so the move that waits counts once */
static void check_second_button( bool press_resets )
{
    struct replay r = waiting_look();
    long camera = r.camera_x;

    r.press_resets = press_resets;
    tick( &r, 6, 0 );
    press( &r, LEFT );
    check( r.mouse.look.waiting == !press_resets, "a second button ends the hold, or in the control doesn't" );
    ticks( &r, 3, 1, 0 );
    ticks( &r, 40, 0, 0 );
    if (press_resets) check( r.camera_x - camera > 19, "the control, a second button that ends the hold, counts nothing twice" );
    else check( r.camera_x - camera == 19 && !r.over, "a click during a look loses movement or counts it twice" );

    /* and the first button of a new look does end it */
    r = waiting_look();
    release( &r, RIGHT );
    press( &r, RIGHT );
    check( !r.mouse.look.waiting && !r.mouse.look.recentring, "the first button doesn't end the hold" );
}

/* (5) the unlock with a restore from another thread, and the next look right after it */
static void check_relock( void )
{
    struct replay r = waiting_look();
    long camera;

    tick( &r, 6, 0 );
    release( &r, RIGHT );
    while (r.look) tick( &r, 0, 0 );
    check( r.block_count == 1 && r.mouse.x == 300 && r.mouse.y == 200, "the restore waits for the main thread" );
    /* the other thread's call, still ahead of the show */
    SetCursorPos( &r, 310, 210 );
    tick( &r, 0, 0 );
    check( r.visible && !swtor_mouse_is_on( &r.mouse ) && r.mac_x == 310 && r.mac_y == 210 && !r.early_reveals,
           "the cursor isn't back in place when it shows" );

    /* the next look, while the timer of the first is on its way */
    press( &r, RIGHT );
    while (!swtor_mouse_is_on( &r.mouse )) tick( &r, 0, 0 );
    ticks( &r, 2, 0, 0 );
    tick( &r, 3, 0 );
    while (!r.mouse.look.recentring) tick( &r, 0, 0 );
    ticks( &r, 2, 0, 0 );
    camera = r.camera_x;
    tick( &r, 10, 0 );
    tick( &r, 6, 0 );
    check( r.mouse.look.waiting && r.mouse.look.sum_x == 6, "the second look holds nothing" );
    ticks( &r, 40, 0, 0 );
    check( r.camera_x - camera == 16 && !r.over, "the second look loses movement or counts it twice" );
    release( &r, RIGHT );
    ticks( &r, 200, 0, 0 );
    check( r.x == 310 && r.y == 210, "the cursor isn't back after the second look" );
    check_over( &r, "a rapid second look" );

    /* with no look on, a restore still moves the cursor */
    SetCursorPos( &r, 300, 200 );
    ticks( &r, 2, 0, 0 );
    check( r.mac_x == 300, "a restore doesn't move a cursor that shows" );
    check_over( &r, "a late restore" );
}

/* a game that stops re-centring gets what is held after 50 ms, and a timer from before keeps nobody waiting */
static void check_stall( void )
{
    struct replay r = waiting_look();
    double sent = r.mouse.look.sent;
    int sends = r.sends, wakes = r.wakes, ms;

    r.frame = 100000;
    tick( &r, 6, 0 );
    for (ms = 0; ms < 200 && r.sends == sends; ms++) tick( &r, 0, 0 );
    check( r.sends == sends + 1 && r.mouse.look.sent - sent >= SWTOR_MOUSE_HOLD_MAX &&
           r.mouse.look.sent - sent < SWTOR_MOUSE_HOLD_MAX + 0.003, "held movement doesn't go out after 50 ms" );
    check( r.wakes == wakes + 1, "a hold wakes the reading thread more than once" );
    ticks( &r, 200, 0, 0 );
    check( r.wakes == wakes + 1 && !r.timer_at, "a rest wakes the reading thread" );

    /* a release and a new hold, with the first one's timer still on its way */
    r = waiting_look();
    r.frame = 100000;
    tick( &r, 6, 0 );
    release( &r, RIGHT );
    ticks( &r, 20, 0, 0 );
    tick( &r, 3, 0 );
    ticks( &r, 60, 0, 0 );
    check( r.mouse.look.log.sent_x == 3 + 10 + 3 && !r.timer_at, "movement after a release is stuck" );
}

/* the driver's thread without the look's window gets nothing, and one move goes to one place */
static void check_take( void )
{
    struct swtor_mouse_target target = { .queue = &thread, .window = &failed, .time = 7, .pixels = 2, .left = 0,
                                         .top = 0, .right = 100, .bottom = 100 }, got;
    struct replay r = start();
    int x, y, other;

    playing = &r;
    check( !swtor_mouse_take( &r.mouse, &thread, 1, &got, &x, &y ) && !swtor_mouse_set_position( &r.mouse, 1, 1, 1 ),
           "there is a move or a position without a look" );
    swtor_mouse_begin( &r.mouse, 50, 50 );
    swtor_mouse_moved( &r.mouse, &target, 3, -30, 1, 1 );
    check( !swtor_mouse_take( &r.mouse, &other, 1, &got, &x, &y ), "another thread sends the look's move" );
    check( swtor_mouse_take( &r.mouse, &thread, 1, &got, &x, &y ) && x == 6 && y == -60 && got.window == &failed &&
           got.time == 7 && r.mouse.x == 53 && r.mouse.y == 20, "the move or where it leaves the cursor is wrong" );
    check( !swtor_mouse_take( &r.mouse, &thread, 1, &got, &x, &y ), "a move is sent twice" );
    swtor_mouse_moved( &r.mouse, &target, 0, -300, 1, 1 );
    check( swtor_mouse_take( &r.mouse, &thread, 1, &got, &x, &y ) && r.mouse.y == 0, "the cursor leaves the screen" );
}

/* any mouse, buttons, frame rate and main thread: nothing is lost, nothing counts twice under the hold, nothing
   is stuck, and the cursor comes back */
static unsigned int seed;

static int pick( int count )
{
    seed = seed * 1103515245 + 12345;
    return (seed >> 16) % count;
}

enum control { NONE, RELEASE_SENDS, MAIN_SENDS, PRESS_RESETS };

/* returns whether it went as it should */
static bool play_random( unsigned int number, enum control control )
{
    static const int frames[] = { 7, 8, 11, 16, 33 };
    struct replay r = start();
    int before = failed, i;
    char what[120];

    seed = number;
    r.frame = frames[pick( 5 )];
    r.latency = 1 + pick( 8 );
    r.reading = 1 + pick( 4 );
    r.ignore = pick( 3 );
    r.release_sends = control == RELEASE_SENDS;
    r.main_sends = control == MAIN_SENDS;
    r.press_resets = control == PRESS_RESETS;
    snprintf( what, sizeof(what), "random play %u", number );
    for (i = 0; i < 3000; i++)
    {
        int button = 1 + pick( 2 );

        if (!pick( 60 ))
        {
            if (r.down & button) release( &r, button );
            else press( &r, button );
        }
        tick( &r, pick( 3 ) ? pick( 41 ) / 4.0 - 5 : 0, pick( 3 ) ? pick( 41 ) / 4.0 - 5 : 0 );
        if (pick( 500 )) continue;
        ticks( &r, 120, 0, 0 );
        if (swtor_mouse_held( &r.mouse.look )) check( false, what );
    }
    if (r.down & LEFT) release( &r, LEFT );
    if (r.down & RIGHT) release( &r, RIGHT );
    ticks( &r, 200, 0, 0 );
    if (control != NONE) return !r.over && !r.lost;
    if (r.over || r.lost)
    {
        printf( "gw2 test mouse_replay: %s: %ld pixels counted twice, %ld lost\n", what, r.over, r.lost );
        failed++;
    }
    check_over( &r, what );
    return failed == before;
}

static void check_random( void )
{
    int i, release = 0, main = 0;

    for (i = 1; i <= 500; i++) if (!play_random( i, NONE )) return;
    for (i = 1; i <= 100; i++)
    {
        release += !play_random( i, RELEASE_SENDS );
        main += !play_random( i, MAIN_SENDS );
    }
    check( release > 80, "the control, releases that send, counts nothing twice in random play" );
    check( main > 80, "the control, moves from the main thread, loses nothing in random play" );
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

/* (7) the same steps on real threads: the main thread moves the mouse and begins and ends looks, a second one
   has the timers, and the third reads, sleeps until it is woken, and mostly re-centres */
static struct
{
    struct swtor_mouse mouse;
    pthread_mutex_t lock;   /* for what follows. Taken with the mouse's lock held, and never the other way round */
    pthread_cond_t cond;
    bool woken, over;
    double timer_at;
    long x, sent;           /* the server's cursor, and all moves together. The reading thread's alone */
} live = { .lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER };

static double clock_now( void )
{
    struct timespec ts;

    clock_gettime( CLOCK_REALTIME, &ts );  /* pthread_cond_timedwait's */
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void live_wake( void *queue )
{
    pthread_mutex_lock( &live.lock );
    live.woken = true;
    pthread_cond_broadcast( &live.cond );
    pthread_mutex_unlock( &live.lock );
}

static void live_later( double seconds )
{
    pthread_mutex_lock( &live.lock );
    live.timer_at = clock_now() + seconds;
    pthread_cond_broadcast( &live.cond );
    pthread_mutex_unlock( &live.lock );
}

static void *live_timers( void *arg )
{
    pthread_mutex_lock( &live.lock );
    while (!live.over)
    {
        double at = live.timer_at;
        struct timespec ts = { at, (at - (time_t)at) * 1e9 };

        if (!at) pthread_cond_wait( &live.cond, &live.lock );
        else if (clock_now() < at) pthread_cond_timedwait( &live.cond, &live.lock, &ts );
        else
        {
            live.timer_at = 0;
            pthread_mutex_unlock( &live.lock );
            swtor_mouse_timer_fired( &live.mouse, clock_now() );
            pthread_mutex_lock( &live.lock );
        }
    }
    pthread_mutex_unlock( &live.lock );
    return NULL;
}

static void *live_reader( void *arg )
{
    struct swtor_mouse_target target;
    int x, y, moves = 0;

    for (;;)
    {
        pthread_mutex_lock( &live.lock );
        while (!live.woken && !live.over) pthread_cond_wait( &live.cond, &live.lock );
        if (!live.woken) break;
        live.woken = false;
        pthread_mutex_unlock( &live.lock );

        if (!swtor_mouse_take( &live.mouse, &thread, clock_now(), &target, &x, &y )) continue;
        live.x += x;
        live.sent += x;
        if (!(++moves % 100)) continue;  /* a stall: what is held has to go out by the timer */
        live.x = 0;
        swtor_mouse_set_position( &live.mouse, 0, 0, clock_now() );
    }
    pthread_mutex_unlock( &live.lock );
    return NULL;
}

static void check_threads( void )
{
    static const struct swtor_mouse_target target = { .queue = &thread, .pixels = 1, .left = -1e6, .top = -1e6,
                                                      .right = 1e6, .bottom = 1e6 };
    enum { LOOKS = 20, MOVES = 2000 };
    pthread_t threads[2];
    long moved = 0, dropped = 0;
    int i, j, wait;

    live.mouse = (struct swtor_mouse){ .lock = PTHREAD_MUTEX_INITIALIZER, .wake = live_wake, .later = live_later };
    pthread_create( &threads[0], NULL, live_reader, NULL );
    pthread_create( &threads[1], NULL, live_timers, NULL );
    for (i = 0; i < LOOKS; i++)
    {
        swtor_mouse_begin( &live.mouse, 0, 0 );
        for (j = 0; j < MOVES; j++)
        {
            swtor_mouse_moved( &live.mouse, &target, 1, 0, 1, clock_now() );
            moved++;
            if (!(j % 50)) nanosleep( &(struct timespec){ 0, 100000 }, NULL );
        }
        /* every other look ends at rest, when all of it has to be out, and the rest in the middle of a move */
        for (wait = 0; i % 2 && wait < 2000; wait++)
        {
            bool held;

            pthread_mutex_lock( &live.mouse.lock );
            held = swtor_mouse_held( &live.mouse.look );
            pthread_mutex_unlock( &live.mouse.lock );
            if (!held) break;
            nanosleep( &(struct timespec){ 0, 1000000 }, NULL );
        }
        check( wait < 2000, "on real threads movement is stuck" );
        pthread_mutex_lock( &live.mouse.lock );
        swtor_mouse_end( &live.mouse );
        dropped += live.mouse.look.log.dropped_x;
        pthread_mutex_unlock( &live.mouse.lock );
        if (failed) break;
    }
    pthread_mutex_lock( &live.lock );
    live.over = true;
    pthread_cond_broadcast( &live.cond );
    pthread_mutex_unlock( &live.lock );
    for (i = 0; i < 2; i++) pthread_join( threads[i], NULL );
    check( live.sent && live.sent + dropped == moved, "on real threads movement is lost or sent twice" );
}

int main( void )
{
    static const int frames[] = { 7, 8, 16, 33 };
    int i, ignore, reading;

    for (i = 0; i < 4; i++)
        for (ignore = 0; ignore <= 2; ignore++)
            for (reading = 1; reading <= 5; reading += 4) check_steady( frames[i], ignore, reading );
    check_main_sends();
    check_moving_release();
    check_still_release();
    check_chord( LEFT );
    check_chord( RIGHT );
    check_second_button( false );
    check_second_button( true );
    check_relock();
    check_stall();
    check_take();
    check_random();
    check_strip();
    check_threads();

    if (failed) return 1;
    printf( "gw2 test mouse_replay: passed\n" );
    return 0;
}
