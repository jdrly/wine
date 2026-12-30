/*
 * Mac driver: mouse-look for a game that hides the cursor and re-centres it
 *
 * Ported from SWTOR on Mac's winemac-swgl-relative-mouse.patch and winemac-swtor-mouse.patch
 * (docs/gw2/adr/0035). SWTOR turns its camera by WM_MOUSEMOVE: it hides the cursor, and after each
 * move it puts it back with SetCursorPos. The driver warps the Mac's cursor for each of those calls
 * and drops the moves that were on their way. With the RawMouseWhenCursorHidden option on, the driver
 * holds the Mac's cursor still while the program hides it and sends the mouse's own movement.
 *
 * This header has the arithmetic, without a Wine or Cocoa type, so tests/gw2/native/mouse_scale.c
 * and mouse_replay.c build it into native tests, and what mouse.c, cocoa_app.m and macdrv_main.c share.
 * The Cocoa side is in swtor_mouse_methods.h.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#ifndef __WINE_MACDRV_SWTOR_MOUSE_H
#define __WINE_MACDRV_SWTOR_MOUSE_H

#include <pthread.h>

#include "gcmouse_scale.h"

/* (Declared here and not in macdrv_cocoa.h for the reason in nativefs.h.) RawMouseWhenCursorHidden, off
   unless set, read once by setup_options (macdrv_main.c) */
extern bool raw_mouse_when_cursor_hidden;

/* Whether the server's cursor position counts and not the Mac's: in relative mode. Any thread may ask. */
extern bool macdrv_swtor_mouse_keeps_position(void);

/* Sends the movement that is due for a window of the calling thread, whose WineEventQueue is <queue> */
extern void macdrv_swtor_mouse_send(void *queue);

#ifdef __OBJC__
@interface WineEventQueue (SwtorMouse)  /* cocoa_event.m has it, without a declaration */

    - (void) signalEventAvailable;

@end
#endif

/* The game counts the cursor's distance from the centre at every move, and it re-centres once a frame. So
   it would count the first of a frame's moves again with each later one, and turn faster at 60 frames a
   second than at 120. I send one move after each SetCursorPos and hold what follows until the next one
   (jdrly/swtor-on-mac#212), but no longer than this many seconds, in case the game stalls or stops
   re-centring. A game may ignore the first moves after it hides the cursor or a button goes down, and no
   SetCursorPos answers those. So I hold nothing until one has followed a move. */
#define SWTOR_MOUSE_HOLD_MAX 0.05

/* What a look did, for warn+rawmouse. What came in is what went out, what is held and what was dropped. */
struct swtor_mouse_log
{
    double got_x, got_y;          /* pixels from the mouse */
    long   sent_x, sent_y;
    double dropped_x, dropped_y;  /* not sent by the last button's release or the look's end */
    unsigned int moves, sends, recentres;
    double slowest;               /* the longest wait of a move for its SetCursorPos, in seconds */
    unsigned int run_x, run_y;    /* the moves in a row on one axis only, up to now */
    unsigned int locks;           /* the runs that got to SWTOR_MOUSE_LOCK_RUN */
};

/* This many moves in a row of 2 points or more on one axis and none on the other look like a lost axis */
#define SWTOR_MOUSE_LOCK_RUN 20

struct swtor_mouse_look
{
    double sum_x, sum_y;  /* pixels not sent yet, fractions included */
    double sent;          /* when the last move went out, in seconds */
    bool   moved;         /* a move went out since the mode began or a button went down */
    bool   recentring;    /* a SetCursorPos followed one, so the next move waits for the next call */
    bool   waiting;       /* a move went out while recentring, and no SetCursorPos since */
    struct swtor_mouse_log log;
};

/* Adds one mouse event's deltas (points, y down) to the sums, in Windows pixels and times
   WINE_MACDRV_MOUSE_SCALE. <pixels> is the Windows pixels in a point. Returns true when this look seems to
   have lost an axis, once a look. */
static inline bool swtor_mouse_add_move(struct swtor_mouse_look *look, double delta_x, double delta_y,
                                        double pixels, double scale)
{
    /* gcmouse_add_movement takes GameController's y axis, which points up */
    gcmouse_add_movement(&look->sum_x, &look->sum_y, delta_x * pixels, -delta_y * pixels, scale);

    look->log.moves++;
    look->log.got_x += delta_x * pixels * scale;
    look->log.got_y += delta_y * pixels * scale;
    look->log.run_x = (delta_x >= 2 || delta_x <= -2) && !delta_y ? look->log.run_x + 1 : 0;
    look->log.run_y = (delta_y >= 2 || delta_y <= -2) && !delta_x ? look->log.run_y + 1 : 0;
    if (look->log.run_x != SWTOR_MOUSE_LOCK_RUN && look->log.run_y != SWTOR_MOUSE_LOCK_RUN) return false;
    return ++look->log.locks == 1;
}

/* A button went down: the program may ignore moves again. What isn't sent yet stays. */
static inline void swtor_mouse_press(struct swtor_mouse_look *look)
{
    look->moved = look->recentring = look->waiting = false;
}

/* A SetCursorPos came. One ahead of the first move answers none. */
static inline void swtor_mouse_recentred(struct swtor_mouse_look *look)
{
    look->recentring = look->moved;
    look->waiting = false;
    look->log.recentres++;
}

/* The seconds until held movement has to go out without a SetCursorPos; 0 or less when it is due */
static inline double swtor_mouse_hold_left(const struct swtor_mouse_look *look, double now)
{
    return look->waiting ? look->sent + SWTOR_MOUSE_HOLD_MAX - now : 0;
}

/* Whether movement may go out now */
static inline bool swtor_mouse_due(const struct swtor_mouse_look *look, double now)
{
    return swtor_mouse_hold_left(look, now) <= 0;
}

/* Whether there is a whole pixel to send */
static inline bool swtor_mouse_held(const struct swtor_mouse_look *look)
{
    return look->sum_x >= 1 || look->sum_x <= -1 || look->sum_y >= 1 || look->sum_y <= -1;
}

/* Takes the whole pixels to send, if there are any. The fractions stay for the next move. */
static inline bool swtor_mouse_take_move(struct swtor_mouse_look *look, double now, int *x, int *y)
{
    *x = gcmouse_take_counts(&look->sum_x);
    *y = gcmouse_take_counts(&look->sum_y);
    if (!*x && !*y) return false;
    /* the last move got no answer in time */
    if (look->waiting && swtor_mouse_hold_left(look, now) <= 0) look->recentring = false;
    look->sent = now;
    look->moved = true;
    look->waiting = look->recentring;
    look->log.sends++;
    look->log.sent_x += *x;
    look->log.sent_y += *y;
    return true;
}

/* Where the Windows cursor is on one axis, in points, after <moved> pixels were sent. It stays in
   [<first>, <end>), as the server keeps it. */
static inline double swtor_mouse_follow(double pos, int moved, double pixels, double first, double end)
{
    pos += moved / pixels;
    if (pos > end - 1) pos = end - 1;
    if (pos < first) pos = first;
    return pos;
}

/* Where a look's movement goes, as of its last mouse event */
struct swtor_mouse_target
{
    void *queue;           /* the WineEventQueue of the window's thread */
    void *window;
    unsigned long time;    /* the event's, in ticks */
    double pixels;         /* Windows pixels in a point */
    double left, top, right, bottom;  /* where the cursor can go, in points. Empty when I don't know */
};

/* A look, shared by three kinds of threads. The main thread gets the mouse's events and only adds them up.
   The thread that reads the window's messages sends the sum, just ahead of a read. The server merges a new
   move into the last one of its queue, also into one the reading thread has a copy of and is about to
   remove, and then the new move is lost with it. That can't happen when one thread does both. And any thread
   may call SetCursorPos. The steps below take the lock, so swtor_mouse_methods.h and
   tests/gw2/native/mouse_replay.c go by the same ones. */
struct swtor_mouse
{
    pthread_mutex_t lock;  /* for everything here */
    void (*wake)(void *queue);     /* has the queue's thread ask the driver. With the lock held */
    void (*later)(double seconds); /* has swtor_mouse_timer_fired called after that time. The same */
    bool on;               /* relative mode is on. The main thread sets it, and any may read it without the lock */
    bool timer;            /* a timer is on its way */
    double x, y;           /* the Windows cursor, y down, in points */
    struct swtor_mouse_target target;
    struct swtor_mouse_look look;
};

static inline bool swtor_mouse_is_on(const struct swtor_mouse *mouse)
{
    return __atomic_load_n(&mouse->on, __ATOMIC_SEQ_CST);
}

/* With the lock held: wakes the reading thread when there is movement that is due, and comes back when the
   hold is over if it isn't. A wake that finds nothing due costs a read, so each new move may wake again. */
static inline void swtor_mouse_wake(struct swtor_mouse *mouse, double now)
{
    double left = swtor_mouse_hold_left(&mouse->look, now);

    if (!mouse->on || !swtor_mouse_held(&mouse->look)) return;
    if (left <= 0) mouse->wake(mouse->target.queue);
    else if (!mouse->timer)
    {
        mouse->timer = true;
        mouse->later(left);
    }
}

/* The timer may be from an earlier look, and then it asks a little early */
static inline void swtor_mouse_timer_fired(struct swtor_mouse *mouse, double now)
{
    pthread_mutex_lock(&mouse->lock);
    mouse->timer = false;
    swtor_mouse_wake(mouse, now);
    pthread_mutex_unlock(&mouse->lock);
}

/* On the main thread, with the cursor at <x>, <y> */
static inline void swtor_mouse_begin(struct swtor_mouse *mouse, double x, double y)
{
    pthread_mutex_lock(&mouse->lock);
    memset(&mouse->look, 0, sizeof(mouse->look));
    mouse->x = x;
    mouse->y = y;
    __atomic_store_n(&mouse->on, true, __ATOMIC_SEQ_CST);
    pthread_mutex_unlock(&mouse->lock);
}

/* What isn't sent, fractions included, never goes out. With the lock held. */
static inline void swtor_mouse_drop(struct swtor_mouse_look *look)
{
    look->log.dropped_x += look->sum_x;
    look->log.dropped_y += look->sum_y;
    look->sum_x = look->sum_y = 0;
}

/* On the main thread, with the lock held since before it put the Mac's cursor at <x>, <y>: a SetCursorPos
   from another thread comes either ahead of that or warps the cursor itself. A move after it would leave the
   Windows cursor somewhere else than the Mac's. */
static inline void swtor_mouse_end(struct swtor_mouse *mouse)
{
    swtor_mouse_drop(&mouse->look);
    memset(&mouse->target, 0, sizeof(mouse->target));
    __atomic_store_n(&mouse->on, false, __ATOMIC_SEQ_CST);
}

/* On the main thread, for each mouse event. Returns what swtor_mouse_add_move does. */
static inline bool swtor_mouse_moved(struct swtor_mouse *mouse, const struct swtor_mouse_target *target,
                                     double delta_x, double delta_y, double scale, double now)
{
    bool lost_axis;

    pthread_mutex_lock(&mouse->lock);
    mouse->target = *target;
    lost_axis = swtor_mouse_add_move(&mouse->look, delta_x, delta_y, target->pixels, scale);
    swtor_mouse_wake(mouse, now);
    pthread_mutex_unlock(&mouse->lock);
    return lost_axis;
}

/* On the main thread: a button went down. <down> and <pressed> are masks, the first of all buttons that are
   down now. Only the first one starts a new look for the game. With another one down already it goes on
   re-centring, and moves sent without the hold would count twice. */
static inline void swtor_mouse_button_down(struct swtor_mouse *mouse, unsigned long long down,
                                           unsigned long long pressed)
{
    if (down != pressed) return;
    pthread_mutex_lock(&mouse->lock);
    swtor_mouse_press(&mouse->look);
    pthread_mutex_unlock(&mouse->lock);
}

/* On the main thread: a button went up, and <down> are the ones still down. A move now could count the last one
   again and twitch the camera, so what isn't sent waits as before, and the last button's release drops it. */
static inline void swtor_mouse_button_up(struct swtor_mouse *mouse, unsigned long long down)
{
    if (down) return;
    pthread_mutex_lock(&mouse->lock);
    swtor_mouse_drop(&mouse->look);
    pthread_mutex_unlock(&mouse->lock);
}

/* A SetCursorPos, on any thread, once the server has the position. Returns false when no look is on. It only
   wakes the reading thread: two calls without a read between them would lose a move sent here. */
static inline bool swtor_mouse_set_position(struct swtor_mouse *mouse, double x, double y, double now)
{
    bool on;

    pthread_mutex_lock(&mouse->lock);
    if ((on = mouse->on))
    {
        mouse->x = x;
        mouse->y = y;
        if (mouse->look.waiting && now - mouse->look.sent > mouse->look.log.slowest)
            mouse->look.log.slowest = now - mouse->look.sent;
        swtor_mouse_recentred(&mouse->look);
        swtor_mouse_wake(mouse, now);
    }
    pthread_mutex_unlock(&mouse->lock);
    return on;
}

/* On the thread of <queue>, ahead of a read: takes the move to send now, if there is one for its window */
static inline bool swtor_mouse_take(struct swtor_mouse *mouse, void *queue, double now,
                                    struct swtor_mouse_target *target, int *x, int *y)
{
    bool ret;

    if (!swtor_mouse_is_on(mouse)) return false;
    pthread_mutex_lock(&mouse->lock);
    if ((ret = mouse->on && queue == mouse->target.queue && swtor_mouse_due(&mouse->look, now) &&
               swtor_mouse_take_move(&mouse->look, now, x, y)))
    {
        *target = mouse->target;
        if (target->left < target->right && target->top < target->bottom)
        {
            mouse->x = swtor_mouse_follow(mouse->x, *x, target->pixels, target->left, target->right);
            mouse->y = swtor_mouse_follow(mouse->y, *y, target->pixels, target->top, target->bottom);
        }
    }
    pthread_mutex_unlock(&mouse->lock);
    return ret;
}

#endif /* __WINE_MACDRV_SWTOR_MOUSE_H */
