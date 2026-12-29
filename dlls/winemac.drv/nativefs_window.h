/*
 * Mac driver: native fullscreen, the window's side
 *
 * GW2 on Mac (jdrly/gw2-on-mac#422), ported from SWTOR on Mac's winemac-native-fullscreen.patch.
 * cocoa_window.m includes this once, before its own WineWindow extension, and
 * nativefs_methods.h inside @implementation WineWindow. The decision is nativefs.h.
 *
 * While a window is entering, in or leaving the driver's Space, AppKit owns its frame: Wine's
 * frame and style requests are recorded, not applied, and read by the decision as "stay" or
 * "leave". With NativeFullscreen off none of this runs: every hook in cocoa_window.m and
 * cocoa_app.m tests native_fullscreen first.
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

#ifndef __WINE_MACDRV_NATIVEFS_WINDOW_H
#define __WINE_MACDRV_NATIVEFS_WINDOW_H

#include "nativefs.h"

bool macdrv_nativefs_warn_on;

/* A NATIVEFS line on the nativefs channel, with warn+nativefs. */

static void nativefs_log(const char* func, NSString* format, ...)
{
    va_list args;
    NSString* message;

    if (!macdrv_nativefs_warn_on) return;
    va_start(args, format);
    message = [[NSString alloc] initWithFormat:format arguments:args];
    va_end(args);
    fprintf(stderr, "warn:nativefs:%s NATIVEFS: %s\n", func, [message UTF8String]);
    [message release];
}

/* Within a point on every edge (Wine's rects are whole pixels, AppKit's points may not be). */
static BOOL nativefs_rects_close(NSRect a, NSRect b)
{
    return fabs(NSMinX(a) - NSMinX(b)) <= 1 && fabs(NSMinY(a) - NSMinY(b)) <= 1 &&
           fabs(NSMaxX(a) - NSMaxX(b)) <= 1 && fabs(NSMaxY(a) - NSMaxY(b)) <= 1;
}

static unsigned int nativefs_screen_id(NSScreen* screen)
{
    return [[[screen deviceDescription] objectForKey:@"NSScreenNumber"] unsignedIntValue];
}

/* The screen whose frame the content rect (Cocoa coordinates) covers exactly, or 0.  The part of
   the frame below a camera housing counts as well as the whole (jdrly/gw2-on-mac#548). */
static unsigned int nativefs_screen_for_rect(NSRect rect)
{
    for (NSScreen* screen in [NSScreen screens])
        if (nativefs_rects_close(rect, [screen frame]) || nativefs_rects_close(rect, macdrv_screen_frame(screen)))
            return nativefs_screen_id(screen);
    return 0;
}

/* Whether the content rect (Cocoa coordinates) fills the mode stored for a screen while the application
   is inactive. */
static BOOL nativefs_fills_stored_mode(NSRect rect)
{
    for (NSScreen* screen in [NSScreen screens])
    {
        NSRect frame = [screen frame];
        unsigned int display = nativefs_screen_id(screen);
        CGDisplayModeRef mode = macdrv_copy_latent_display_mode(display);
        int width, height, strip;
        CGRect win;

        if (!mode) continue;
        width = CGDisplayModeGetWidth(mode);
        height = CGDisplayModeGetHeight(mode);
        CGDisplayModeRelease(mode);
        strip = macdrv_housing_strip(display, width, height, 0);
        win = cgrect_win_from_mac(CGRectMake(NSMinX(rect) - NSMinX(frame), NSMaxY(frame) - NSMaxY(rect),
                                             NSWidth(rect), NSHeight(rect)));
        if (nfs_fills_stored_mode(CGRectGetMinX(win), CGRectGetMinY(win), CGRectGetMaxX(win), CGRectGetMaxY(win),
                                  width, height, strip))
            return TRUE;
    }
    return FALSE;
}

/* A rect as "(left,top)-(right,bottom)". */
static NSString* nativefs_rect(NSRect rect)
{
    return [NSString stringWithFormat:@"(%.0f,%.0f)-(%.0f,%.0f)", NSMinX(rect), NSMinY(rect), NSMaxX(rect), NSMaxY(rect)];
}

/* A Cocoa content rect as Wine's rect, "(left,top)-(right,bottom)". */
static NSString* nativefs_wine_rect(NSRect rect)
{
    [[WineApplicationController sharedController] flipRect:&rect];
    return nativefs_rect(rect);
}

@interface WineWindow ()
{
    struct nfs_state nfs;
    BOOL nfsInSpace;               /* in the driver's Space */
    BOOL nfsTransition;            /* a transition the driver started, or took over from the player */
    BOOL nfsExitRequested;         /* the current transition is the driver's exit */
    unsigned int nfsTransitionSerial;
    NSTimeInterval nfsTransitionStart;
    BOOL nfsRequestBorderless;     /* Wine's last style request has no title bar */
    BOOL nfsRequestNoActivate;     /* ... and has WS_EX_NOACTIVATE (jdrly/gw2-on-mac#435) */
    NSRect nfsRequestWine;         /* Wine's last frame request (content, Wine's top-down space) */
    BOOL nfsPendingFeaturesValid;  /* a style request recorded while AppKit owned the window */
    struct macdrv_window_features nfsPendingFeatures;
    NSRect nfsToldFor;             /* the request Wine was last told the Space's real frame for */
    BOOL nfsRequestCame;           /* a frame request the correction hasn't looked at yet (jdrly/gw2-on-mac#548) */
    NSTimeInterval nfsTimerAt;
    NSTimeInterval nfsKeepFrameUntil; /* just out of the Space: AppKit's own late frames don't count */
    const char* nfsSkipped;
    struct nfs_facts nfsFactsLogged; /* the facts the last facts line had (jdrly/gw2-on-mac#435) */
    int nfsFactsLoggedDeclined;
    BOOL nfsFactsLoggedValid;
    BOOL nfsFactsLogPending;
    NSTimeInterval nfsFactsNextLog;
}

    - (void) nfsReconcile;
    - (void) nfsDisplaysChanged;
    - (BOOL) nfsHoldFrame:(NSRect)contentRect;
    - (BOOL) nfsOwnsFrame;
    - (BOOL) nfsInInactiveSpaceOn:(unsigned int)display;

@end

static struct nfs_holds nativefs_holds; /* main thread */

static void nativefs_ask_windows(void)
{
    for (WineWindow* window in [NSApp windows])
        if ([window isKindOfClass:[WineWindow class]])
            [window nfsReconcile];
}

static BOOL nativefs_space_inactive(unsigned int display)
{
    for (WineWindow* window in [NSApp windows])
        if ([window isKindOfClass:[WineWindow class]] && [window nfsInInactiveSpaceOn:display])
            return TRUE;
    return FALSE;
}

/* Restarts the wait of the holds that are ending, and asks the windows again once one is over.  One
   that an inactive Space keeps gets its next look from the next change of Space. */
static void nativefs_settle_holds(void)
{
    if (!nfs_holds_settle(&nativefs_holds, [[NSProcessInfo processInfo] systemUptime])) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(NFS_SETTLE * NSEC_PER_SEC) + 1000000),
                   dispatch_get_main_queue(), ^{
        NSTimeInterval now = [[NSProcessInfo processInfo] systemUptime];
        BOOL over = FALSE;
        int i;

        for (i = nativefs_holds.count - 1; i >= 0; i--)
        {
            unsigned int display = nativefs_holds.held[i].display;
            if (nfs_hold_over(&nativefs_holds, display, nativefs_space_inactive(display), now)) over = TRUE;
        }
        if (over) nativefs_ask_windows();
    });
}


/***********************************************************************
 *              macdrv_nativefs_start
 *
 * NativeFullscreen is on: say so on the nativefs channel (the proof that this driver read it).
 */
void macdrv_nativefs_start(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        nativefs_log("macdrv_nativefs_start", @"on (variant=A separateSpaces=%d screens=%lu)",
                     [NSScreen screensHaveSeparateSpaces], (unsigned long)[[NSScreen screens] count]);
    });
}

/***********************************************************************
 *              macdrv_nativefs_reconcile_all
 *
 * Activation, deactivation, a Space change: every window asks the decision again.
 */
void macdrv_nativefs_reconcile_all(void)
{
    nativefs_settle_holds();
    nativefs_ask_windows();
}

/***********************************************************************
 *              macdrv_nativefs_mode_given_back
 */
void macdrv_nativefs_mode_given_back(unsigned int display)
{
    nfs_hold(&nativefs_holds, display);
}

/***********************************************************************
 *              macdrv_nativefs_mode_set
 *
 * The caller asks the windows again (macdrv_nativefs_reconcile_all).
 */
void macdrv_nativefs_mode_set(unsigned int display, bool set)
{
    nfs_hold_mode_set(&nativefs_holds, display, set, [[NSProcessInfo processInfo] systemUptime]);
}

/***********************************************************************
 *              macdrv_nativefs_displays_changed
 *
 * A display was reconfigured: every window starts nothing for a second, then decides.
 */
void macdrv_nativefs_displays_changed(void)
{
    nativefs_settle_holds();
    for (WineWindow* window in [NSApp windows])
        if ([window isKindOfClass:[WineWindow class]])
            [window nfsDisplaysChanged];
}

/***********************************************************************
 *              macdrv_nativefs_frame_kept
 *
 * jdrly/gw2-on-mac#548: a program answered the Space's real frame with a frame of its own while
 * Wine was still delivering it, and Wine sends Cocoa no frame then.  In the driver's Space that is
 * a request like any other.
 */
void macdrv_nativefs_frame_kept(WineWindow* window, CGRect frame)
{
    OnMainThread(^{
        /* (out of the Space again, Wine is told the frame the window has there) */
        if ([window nfsOwnsFrame])
            [window nfsHoldFrame:NSRectFromCGRect(cgrect_mac_from_win(frame))];
    });
}

#endif /* __WINE_MACDRV_NATIVEFS_WINDOW_H */
