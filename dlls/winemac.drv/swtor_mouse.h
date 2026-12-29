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

#include "gcmouse_scale.h"

/* (Declared here and not in macdrv_cocoa.h for the reason in nativefs.h.) RawMouseWhenCursorHidden, off
   unless set, read once by setup_options (macdrv_main.c) */
extern bool raw_mouse_when_cursor_hidden;

/* Whether the server's cursor position counts and not the Mac's: in relative mode, and until the main
   thread has taken the last SetCursorPos that didn't wait for it. Any thread may ask. */
extern bool macdrv_swtor_mouse_keeps_position(void);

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
    double dropped_x, dropped_y;  /* not sent by the last button's release */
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

/* Whether movement may go out now. <queued> counts the SetCursorPos calls the server has and the main
   thread hasn't taken: a move sent ahead of one would count as the move before that re-centre. */
static inline bool swtor_mouse_due(const struct swtor_mouse_look *look, int queued, double now)
{
    return !queued && swtor_mouse_hold_left(look, now) <= 0;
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

/* A look and what is on its way for it. The steps below decide, and swtor_mouse_methods.h and
   tests/gw2/native/mouse_replay.c both send, wait and warp by them. All run on the main thread. */
struct swtor_mouse
{
    struct swtor_mouse_look look;
    unsigned int generation;  /* changes when a look begins or ends and when the last button goes up, so a
                                 SetCursorPos or a timer from before shows. Any thread may read it */
    unsigned int timer;       /* the generation with a timer on its way */
};

static inline void swtor_mouse_next_generation(struct swtor_mouse *mouse)
{
    __atomic_add_fetch(&mouse->generation, 1, __ATOMIC_SEQ_CST);
}

static inline void swtor_mouse_begin(struct swtor_mouse *mouse)
{
    memset(&mouse->look, 0, sizeof(mouse->look));
    swtor_mouse_next_generation(mouse);
}

/* The mouse moved, or a queued SetCursorPos is gone. Returns true when the movement goes out now. Otherwise
   <wait> is the seconds until a timer has to ask again, or 0 for no timer: a queued SetCursorPos sends the
   rest itself. */
static inline bool swtor_mouse_send_now(struct swtor_mouse *mouse, int queued, double now, double *wait)
{
    *wait = 0;
    if (swtor_mouse_due(&mouse->look, queued, now)) return true;
    if (mouse->timer == mouse->generation) return false;
    *wait = swtor_mouse_hold_left(&mouse->look, now);
    if (*wait > 0) mouse->timer = mouse->generation;
    else *wait = 0;
    return false;
}

/* The timer set in <generation> fired. Returns true when there is movement to ask about. */
static inline bool swtor_mouse_timer_fired(struct swtor_mouse *mouse, unsigned int generation)
{
    if (generation != mouse->generation) return false;  /* what it was for is gone */
    mouse->timer = 0;
    return mouse->look.sum_x >= 1 || mouse->look.sum_x <= -1 || mouse->look.sum_y >= 1 || mouse->look.sum_y <= -1;
}

/* The main thread takes a SetCursorPos that was called in <generation>. Returns true when it answers the last
   move, and the movement held for it goes out. One from an earlier look answers nothing. With another one
   queued behind it, which <queued> counts too, the server's position is already that one's. */
static inline bool swtor_mouse_position_taken(struct swtor_mouse *mouse, unsigned int generation, int queued,
                                              double now)
{
    if (generation != mouse->generation || queued > 1) return false;
    if (mouse->look.waiting && now - mouse->look.sent > mouse->look.log.slowest)
        mouse->look.log.slowest = now - mouse->look.sent;
    swtor_mouse_recentred(&mouse->look);
    return true;
}

/* Whether held movement goes out ahead of a button's release. Not while the last move waits for its
   SetCursorPos, however long: the game would count that move again. */
static inline bool swtor_mouse_release_sends(const struct swtor_mouse *mouse, int queued)
{
    return !queued && !mouse->look.waiting;
}

/* The last button went up: what isn't sent, fractions included, never goes out. */
static inline void swtor_mouse_released(struct swtor_mouse *mouse)
{
    mouse->look.log.dropped_x += mouse->look.sum_x;
    mouse->look.log.dropped_y += mouse->look.sum_y;
    mouse->look.sum_x = mouse->look.sum_y = 0;
    swtor_mouse_next_generation(mouse);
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

#endif /* __WINE_MACDRV_SWTOR_MOUSE_H */
