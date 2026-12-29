/*
 * Mac driver: native fullscreen, the decision
 *
 * GW2 on Mac (jdrly/gw2-on-mac#422), ported from SWTOR on Mac's winemac-native-fullscreen.patch.
 * With the NativeFullscreen option on, the driver moves the game's borderless window that covers
 * one screen into a fullscreen Space of its own and takes it out again. This header is the
 * decision, plain C over a struct of facts the window recorded, with no Wine or Cocoa type, so
 * tests/gw2/native/nativefs.c builds it into a native test. nativefs_window.h is the window's side.
 *
 * Every event (a frame or style request from Wine, show and hide, activation, a Space change, a
 * display change, the end of a transition, a timer) only records the window's facts and calls
 * nfs_step(); the window carries out what it returns. nfs_step() is the only place that decides
 * to start a transition.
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

#ifndef __WINE_MACDRV_NATIVEFS_H
#define __WINE_MACDRV_NATIVEFS_H

#include <stdbool.h>
#include <string.h>

/* NativeFullscreen under HKCU\Software\Wine\Mac Driver or AppDefaults\<exe>\Mac Driver, off
   unless set, read once by setup_options (macdrv_main.c) */
extern bool native_fullscreen;
/* warn+nativefs, for the Cocoa side (macdrv_main.c sets it before the Cocoa app starts) */
extern bool macdrv_nativefs_warn_on;
/* MonitorBelowHousing under HKCU\Software\Wine\Mac Driver, for the whole prefix and off unless
   set, read once by setup_options (jdrly/gw2-on-mac#548) */
extern bool monitor_below_housing;
/* WINE_MACDRV_FAKE_HOUSING, only the tests' */
extern int fake_housing;
/* In nativefs_display.h: the largest strip seen for a display at a size in points, this one
   counted in. 0 with MonitorBelowHousing off. Any thread may ask. */
extern int macdrv_housing_strip(unsigned int display, int width, int height, int strip);
#ifdef __WINE_MACDRV_COCOA_H
/* (Declared here and not in macdrv_cocoa.h: every object includes that one, and compare.py holds
   an object to the engine's build only while none of its headers changed.) In nativefs_window.h,
   from the window's thread: the frame a program chose inside the delivery of the Space's. */
extern void macdrv_nativefs_frame_kept(WineWindow *window, CGRect frame);
#endif
#ifdef __OBJC__
@class NSScreen;
/* In nativefs_display.h: the part of the screen's frame below its strip, the whole frame
   without one */
extern NSRect macdrv_screen_frame(NSScreen* screen);
#endif
/* In nativefs_window.h. The first says "on" on the nativefs channel, from any thread. The
   other two run on the main thread: every window asks the decision again, or after a display
   change settles first. */
extern void macdrv_nativefs_start(void);
extern void macdrv_nativefs_reconcile_all(void);
extern void macdrv_nativefs_displays_changed(void);
/* The display has the user's mode while the application is inactive, and then whether the program's
   could be set again.  Main thread. */
extern void macdrv_nativefs_mode_given_back(unsigned int display);
extern void macdrv_nativefs_mode_set(unsigned int display, bool set);

#define NFS_ENTER_STABLE    0.300   /* qualifying this long before entering */
#define NFS_EXIT_STABLE     0.150   /* not qualifying (or another screen) this long before leaving */
#define NFS_ENTER_BACKOFF   2.0     /* after a failed entry */
#define NFS_ENTER_TRIES     3
#define NFS_EXIT_RETRY      1.0     /* after a failed exit, once */
#define NFS_SETTLE          1.0     /* after a real display change */
#define NFS_FIGHT_COUNT     3       /* more than this many corrections ... */
#define NFS_FIGHT_WINDOW    2.0     /* ... in this many seconds is a fight */

/* The strip at the top of a screen that a fullscreen Space leaves out for the camera housing
   (jdrly/gw2-on-mac#548), in whole points. safe_top is the screen's safe area inset and
   visible_top how far its visible frame starts below its top. The Space starts a point below the
   safe area, where the visible frame starts on the desktop. In the Space, and with a menu bar that
   hides itself, the visible frame starts higher, so safe_top + 1 is the least. */
static inline int nfs_housing_strip(double safe_top, double visible_top)
{
    double top;
    int strip;

    if (safe_top <= 0) return 0;
    top = visible_top > safe_top + 1 ? visible_top : safe_top + 1;
    strip = (int)top;
    return strip < top ? strip + 1 : strip;
}

/* The largest strip seen for each display and size in points, so a mode keeps its height while
   another one is set and no Space changes it. Only screens with a strip take a place. */
#define NFS_STRIPS 32
struct nfs_strips
{
    int count;
    struct { unsigned int display; int width, height, strip; } seen[NFS_STRIPS];
};

static inline int nfs_keep_strip(struct nfs_strips *s, unsigned int display, int width, int height, int strip)
{
    int i;

    for (i = 0; i < s->count; i++)
    {
        if (s->seen[i].display != display || s->seen[i].width != width || s->seen[i].height != height) continue;
        if (s->seen[i].strip < strip) s->seen[i].strip = strip;
        return s->seen[i].strip;
    }
    if (strip > 0 && s->count < NFS_STRIPS)
    {
        s->seen[s->count].display = display;
        s->seen[s->count].width = width;
        s->seen[s->count].height = height;
        s->seen[s->count++].strip = strip;
    }
    return strip;
}

/* WINE_MACDRV_FAKE_HOUSING's value: a safe area inset of 1 to 200 points in decimal digits, or 0
   for anything else */
static inline int nfs_parse_housing(const char *str)
{
    int value = 0;

    for (; *str; str++)
    {
        if (*str < '0' || *str > '9') return 0;
        value = value * 10 + *str - '0';
        if (value > 200) return 0;
    }
    return value;
}

/* Whether a window fills the mode that is stored for its display until the application is active, whose
   monitor Windows has already while the screen is still another size.  The window's content is in
   Windows pixels from the display's top left corner, the mode without the Retina scale, and strip the
   mode's own (0 without a housing).  No stored mode is 0x0.  Two pixels, a point in Retina mode, are
   Cocoa's rounding. */
static inline int nfs_fills_stored_mode(double left, double top, double right, double bottom,
                                        int width, int height, int strip)
{
    return width > 0 && height > strip && left <= 2 && top <= strip + 2 && right >= width - 2 && bottom >= height - 2;
}

/* The displays whose program mode the driver gave back when the application was deactivated.  A Space
   there has the size of the user's mode, which the program never asked for.  The hold ends NFS_SETTLE
   after the program's mode is set again, the last display change and the last change of Space. */
#define NFS_HOLDS 32
struct nfs_holds
{
    int count;
    struct { unsigned int display; double until; } held[NFS_HOLDS]; /* until 0: not set again yet */
};

static inline int nfs_hold_index(const struct nfs_holds *h, unsigned int display)
{
    int i;

    for (i = 0; i < h->count; i++) if (h->held[i].display == display) return i;
    return -1;
}

static inline void nfs_hold(struct nfs_holds *h, unsigned int display)
{
    int i = nfs_hold_index(h, display);

    if (i < 0)
    {
        if (h->count == NFS_HOLDS) return;
        i = h->count++;
        h->held[i].display = display;
    }
    h->held[i].until = 0;
}

static inline void nfs_unhold(struct nfs_holds *h, unsigned int display)
{
    int i = nfs_hold_index(h, display);

    if (i >= 0) h->held[i] = h->held[--h->count];
}

/* The program's mode is set again, or can't be: then nothing is left to wait for. */
static inline void nfs_hold_mode_set(struct nfs_holds *h, unsigned int display, int set, double now)
{
    int i = nfs_hold_index(h, display);

    if (i < 0) return;
    if (set) h->held[i].until = now + NFS_SETTLE;
    else nfs_unhold(h, display);
}

/* Something moved: the holds that are ending start their wait again.  Returns whether any is. */
static inline int nfs_holds_settle(struct nfs_holds *h, double now)
{
    int i, ending = 0;

    for (i = 0; i < h->count; i++)
    {
        if (!h->held[i].until) continue;
        h->held[i].until = now + NFS_SETTLE;
        ending = 1;
    }
    return ending;
}

/* Ends a display's hold when its time has come, and returns 1 then.  AppKit may give a Space its new
   size only once it is the active one, so a window in a Space that isn't keeps the hold. */
static inline int nfs_hold_over(struct nfs_holds *h, unsigned int display, int space_inactive, double now)
{
    int i = nfs_hold_index(h, display);

    if (i < 0 || !h->held[i].until || now < h->held[i].until || space_inactive) return 0;
    nfs_unhold(h, display);
    return 1;
}

/* What the window knows when it asks (no times in here: a change of any of these restarts the
   stability clock). */
struct nfs_facts
{
    int option;             /* NativeFullscreen */
    int top_level;          /* no parent window, latent or not */
    int ordered_in;         /* shown (minimized windows are ordered in too) */
    int minimized;
    int disabled;
    int no_foreground;
    int maximized;
    int see_through;        /* shaped, per-pixel alpha or an opacity below 1 (a layered window) */
    int no_activate;        /* WS_EX_NOACTIVATE: an overlay's, never the game's */
    int borderless;         /* Wine's last style request has no title bar */
    unsigned int screen;    /* the screen whose frame Wine's last request covers (within 1 pt), 0: none */
    int request_is_content; /* in a Space: the request equals the window's content there (within 1 pt) */
    int request_off_screens; /* the request lies on no screen (its display went away) */
    int displays_captured;
    int separate_spaces;    /* "Displays have separate Spaces" */
    int screens;
    int app_active;
    int on_active_space;
    int in_transition;      /* a transition the driver started (or took over) is under way */
    int in_space;           /* in the driver's Space */
    int in_other_space;     /* in a Space the player entered by hand, not the driver's */
    unsigned int space_screen; /* in the driver's Space: its screen */
    int mode_given_back;    /* in the driver's Space: its screen is held (struct nfs_holds) */
};

/* What the decision keeps between calls. */
struct nfs_state
{
    struct nfs_facts last;
    int have_last;
    double changed_at;      /* the facts last changed then */
    double settle_until;    /* a real display change: nothing starts before this */
    double retry_at;        /* a failed entry: no entry before this */
    int failed_enters;
    int declined;           /* the player left the Space by hand, or a fight: stay out */
    int refused;            /* declined for a fight: the game's 1x1 on the way to its next size doesn't end it */
    int fight_pending;      /* leave for a fight */
    double corrections[NFS_FIGHT_COUNT + 1];
    int exit_failures;      /* 1: retry once at exit_retry_at; 2: stuck */
    double exit_retry_at;
};

enum nfs_action { NFS_NOTHING, NFS_WAIT, NFS_ENTER, NFS_EXIT };

enum nfs_reason
{
    NFS_REASON_NONE,
    NFS_REASON_WINDOWED,
    NFS_REASON_HIDDEN,
    NFS_REASON_OTHER_SCREEN,
    NFS_REASON_DISPLAY_CHANGE,
    NFS_REASON_FIGHT,
    NFS_REASON_OTHER,
};

struct nfs_decision
{
    enum nfs_action action;
    enum nfs_reason reason; /* NFS_EXIT */
    int retry;              /* NFS_EXIT: the retry of a failed exit (its reason is logged already) */
    double at;              /* NFS_WAIT: ask again then */
    const char *skipped;    /* qualifies but for this (logged once by the window), or NULL */
};

static inline const char *nfs_reason_name(enum nfs_reason reason)
{
    switch (reason)
    {
    case NFS_REASON_WINDOWED: return "windowed";
    case NFS_REASON_HIDDEN: return "hidden";
    case NFS_REASON_OTHER_SCREEN: return "other-screen";
    case NFS_REASON_DISPLAY_CHANGE: return "display-change";
    case NFS_REASON_FIGHT: return "fight";
    case NFS_REASON_OTHER: return "other";
    default: return "none";
    }
}

/* The window is a fullscreen game window that could have a Space of its own: everything but
   the player's choice and the displays.  A maximized window counts too when it is opaque and can
   activate the app (jdrly/gw2-on-mac#435): I take GW2's DX11 Fullscreen to be its borderless
   window maximized, which win32u puts at the monitor's rect.  A maximized window with a title bar
   is windowed, and a see-through or no-activate one is a launcher's or an overlay's. */
static inline int nfs_is_game_fullscreen(const struct nfs_facts *f)
{
    return f->option && f->top_level && f->ordered_in && !f->minimized && !f->disabled &&
           !f->no_foreground && (!f->maximized || (!f->see_through && !f->no_activate)) && f->borderless &&
           (f->screen || (f->in_space && f->request_is_content));
}

static inline int nfs_displays_allow(const struct nfs_facts *f)
{
    return !f->displays_captured && (f->separate_spaces || f->screens == 1);
}

/* Q1-Q8 */
static inline int nfs_qualifies(const struct nfs_facts *f, const struct nfs_state *s)
{
    return nfs_is_game_fullscreen(f) && nfs_displays_allow(f) && !s->declined;
}

static inline enum nfs_reason nfs_exit_reason(const struct nfs_facts *f, const struct nfs_state *s)
{
    if (s->fight_pending) return NFS_REASON_FIGHT;
    if (!f->ordered_in || f->minimized) return NFS_REASON_HIDDEN;
    if (f->borderless && !f->screen && !f->request_is_content && f->request_off_screens)
        return NFS_REASON_DISPLAY_CHANGE;
    if (!f->borderless || !(f->screen || f->request_is_content)) return NFS_REASON_WINDOWED;
    if (!nfs_displays_allow(f)) return NFS_REASON_DISPLAY_CHANGE;
    return NFS_REASON_OTHER;
}

static inline int nfs_facts_equal(const struct nfs_facts *a, const struct nfs_facts *b)
{
    return a->option == b->option && a->top_level == b->top_level && a->ordered_in == b->ordered_in &&
           a->minimized == b->minimized && a->disabled == b->disabled && a->no_foreground == b->no_foreground &&
           a->maximized == b->maximized && a->see_through == b->see_through &&
           a->no_activate == b->no_activate &&
           a->borderless == b->borderless && a->screen == b->screen &&
           a->request_is_content == b->request_is_content && a->request_off_screens == b->request_off_screens &&
           a->displays_captured == b->displays_captured &&
           a->separate_spaces == b->separate_spaces && a->screens == b->screens &&
           a->app_active == b->app_active && a->on_active_space == b->on_active_space &&
           a->in_transition == b->in_transition && a->in_space == b->in_space &&
           a->in_other_space == b->in_other_space && a->space_screen == b->space_screen &&
           a->mode_given_back == b->mode_given_back;
}

static inline struct nfs_decision nfs_wait_until(double at)
{
    struct nfs_decision d = { NFS_WAIT, NFS_REASON_NONE, 0, at, NULL };
    return d;
}

/* Record the facts at `now` and decide. */
static inline struct nfs_decision nfs_step(struct nfs_state *s, const struct nfs_facts *f, double now)
{
    struct nfs_decision none = { NFS_NOTHING, NFS_REASON_NONE, 0, 0, NULL };
    struct nfs_decision d = none;

    if (!f->option) return none;

    if (!s->have_last || !nfs_facts_equal(&s->last, f))
    {
        s->last = *f;
        s->have_last = 1;
        s->changed_at = now;
    }
    /* The player's exit and the failed tries hold until the game leaves its fullscreen mode
       (the next mode switch) or the window goes away.  A refusal takes a title bar or a hidden
       window: a game that insists on its size also resizes its borderless window on the way. */
    if (!f->borderless || !f->ordered_in) s->refused = 0;
    if (!nfs_is_game_fullscreen(f))
    {
        s->declined = s->refused;
        s->fight_pending = 0;
        s->failed_enters = 0;
        s->retry_at = 0;
    }
    if (!f->in_space)
    {
        s->exit_failures = 0;
        s->exit_retry_at = 0;
    }

    if (f->in_transition) return none;  /* its end asks again */
    if (f->in_other_space) return none; /* the stock path's, never ours */
    if (now < s->settle_until) return nfs_wait_until(s->settle_until);

    if (f->in_space)
    {
        int qualifies = nfs_qualifies(f, s);
        int other_screen = qualifies && f->screen && f->screen != f->space_screen;

        /* the screen's size isn't the program's, so nothing but a hidden window leaves */
        if (f->mode_given_back && f->ordered_in && !f->minimized) return none;
        if (!s->fight_pending && qualifies && !other_screen)
        {
            s->exit_failures = 0; /* nothing to leave for (any more) */
            return none;          /* stay */
        }
        d.action = NFS_EXIT;
        d.reason = other_screen ? NFS_REASON_OTHER_SCREEN : nfs_exit_reason(f, s);
        if (s->exit_failures >= 2) return none; /* stuck: logged, nothing more to try */
        if (s->exit_failures == 1)
        {
            if (now < s->exit_retry_at) return nfs_wait_until(s->exit_retry_at);
            d.retry = 1;
            return d;
        }
        if (s->fight_pending) return d;
        if (now < s->changed_at + NFS_EXIT_STABLE) return nfs_wait_until(s->changed_at + NFS_EXIT_STABLE);
        return d;
    }

    if (!nfs_is_game_fullscreen(f) || s->declined) return none;
    if (f->displays_captured) { d.skipped = "displays captured"; return d; }
    if (!nfs_displays_allow(f)) { d.skipped = "displays share one Space"; return d; }
    if (s->failed_enters >= NFS_ENTER_TRIES) return none;
    if (now < s->retry_at) return nfs_wait_until(s->retry_at);
    /* Entering from the background would pull the player to another Space. */
    if (!f->app_active || !f->on_active_space) return none;
    if (now < s->changed_at + NFS_ENTER_STABLE) return nfs_wait_until(s->changed_at + NFS_ENTER_STABLE);
    d.action = NFS_ENTER;
    return d;
}

/* An entry failed; returns the try it was (1-3). */
static inline int nfs_enter_failed(struct nfs_state *s, double now)
{
    s->failed_enters++;
    s->retry_at = now + NFS_ENTER_BACKOFF;
    return s->failed_enters;
}

/* An exit failed; returns 1 for "retry once", 2 for "stuck". */
static inline int nfs_exit_failed(struct nfs_state *s, double now)
{
    if (s->exit_failures < 2) s->exit_failures++;
    s->exit_retry_at = now + NFS_EXIT_RETRY;
    return s->exit_failures;
}

/* The player left the driver's Space by hand: stay out until the game leaves its fullscreen
   mode (or the player enters again by hand). */
static inline void nfs_declined(struct nfs_state *s)
{
    s->declined = 1;
}

/* The player entered a Space by hand with a window that is the game's fullscreen: it is the
   driver's from now on. */
static inline void nfs_taken_over(struct nfs_state *s)
{
    s->declined = 0;
    s->refused = 0;
    s->fight_pending = 0;
    s->failed_enters = 0;
    s->retry_at = 0;
}

/* The game insists on a size the Space doesn't have: the window leaves (reason fight) and stays
   out. */
static inline void nfs_refuse(struct nfs_state *s)
{
    s->declined = 1;
    s->refused = 1;
    s->fight_pending = 1;
    memset(s->corrections, 0, sizeof(s->corrections));
}

/* Wine was told the Space's real frame because its request differs; returns 1 when that makes
   more than NFS_FIGHT_COUNT corrections within NFS_FIGHT_WINDOW: the game insists on its size,
   so the window leaves (reason fight) and stays out. */
static inline int nfs_correction(struct nfs_state *s, double now)
{
    int i, n = 0;

    memmove(s->corrections + 1, s->corrections, NFS_FIGHT_COUNT * sizeof(s->corrections[0]));
    s->corrections[0] = now;
    for (i = 0; i <= NFS_FIGHT_COUNT; i++)
        if (s->corrections[i] > 0 && now - s->corrections[i] < NFS_FIGHT_WINDOW) n++;
    if (n <= NFS_FIGHT_COUNT) return 0;
    nfs_refuse(s);
    return 1;
}

enum nfs_tell { NFS_TELL_NOTHING, NFS_TELL_FRAME, NFS_TELL_REFUSED };

/* Settled in the Space, whether Wine hears the window's real frame.  told: it was told for this
   request already.  came: the request came (again) since the last look. */
static inline enum nfs_tell nfs_tell_wine(const struct nfs_facts *f, int told, int came)
{
    if (f->mode_given_back || f->request_is_content) return NFS_TELL_NOTHING;
    if (!told) return NFS_TELL_FRAME;
    return came ? NFS_TELL_REFUSED : NFS_TELL_NOTHING;
}

/* A real display change (not EDR noise): start nothing for NFS_SETTLE. */
static inline void nfs_displays_changed(struct nfs_state *s, double now)
{
    s->settle_until = now + NFS_SETTLE;
}

#endif /* __WINE_MACDRV_NATIVEFS_H */
