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
 * builds it into a native test, and what mouse.c, cocoa_app.m and macdrv_main.c share. The Cocoa side
 * is in swtor_mouse_methods.h.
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

struct swtor_mouse_look
{
    double sum_x, sum_y;  /* pixels not sent yet, fractions included */
    double sent;          /* when the last move went out, in seconds */
    bool   moved;         /* a move went out since the mode began or a button went down */
    bool   recentring;    /* a SetCursorPos followed one, so the next move waits for the next call */
    bool   waiting;       /* a move went out while recentring, and no SetCursorPos since */
};

/* Adds one mouse event's deltas (points, y down) to the sums, in Windows pixels and times
   WINE_MACDRV_MOUSE_SCALE. <pixels> is the Windows pixels in a point. */
static inline void swtor_mouse_add_move(struct swtor_mouse_look *look, double delta_x, double delta_y,
                                        double pixels, double scale)
{
    /* gcmouse_add_movement takes GameController's y axis, which points up */
    gcmouse_add_movement(&look->sum_x, &look->sum_y, delta_x * pixels, -delta_y * pixels, scale);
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

#endif /* __WINE_MACDRV_SWTOR_MOUSE_H */
