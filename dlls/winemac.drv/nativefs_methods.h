/*
 * Mac driver: native fullscreen, WineWindow's methods
 *
 * GW2 on Mac (jdrly/gw2-on-mac#422), ported from SWTOR on Mac's winemac-native-fullscreen.patch.
 * cocoa_window.m includes this inside @implementation WineWindow, and nativefs_window.h at file
 * scope before it. Only the hooks in cocoa_window.m and cocoa_app.m call these, each after testing
 * native_fullscreen.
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

    /* createWindowWithFeatures: the first style and frame Wine asked for (the content rect in
       Cocoa's coordinates, flipped back to Wine's top-down ones) */
    - (void) nfsStartWithFeatures:(const struct macdrv_window_features*)wf contentRect:(NSRect)rect
    {
        nfsRequestBorderless = !wf->title_bar;
        nfsRequestNoActivate = wf->prevents_app_activation;
        [[WineApplicationController sharedController] flipRect:&rect];
        nfsRequestWine = rect;
    }

    /* setWindowFeatures: records Wine's style request.  Never changes the style of a window
       AppKit holds in a Space: returns YES, and the way out applies it. */
    - (BOOL) nfsHoldFeatures:(const struct macdrv_window_features*)wf
    {
        nfsRequestBorderless = !wf->title_bar;
        nfsRequestNoActivate = wf->prevents_app_activation;
        nfsPendingFeaturesValid = FALSE;
        if (![self nfsOwnsFrame]) return NO;
        nfsPendingFeatures = *wf;
        nfsPendingFeaturesValid = TRUE;
        [self nfsReconcile];
        return YES;
    }

    /* setFrameFromWine: records Wine's frame request (content, Wine's top-down space).  Never
       sets the frame of a window AppKit holds in a Space: returns YES, and the way out applies
       it. */
    - (BOOL) nfsHoldFrame:(NSRect)contentRect
    {
        nfsRequestWine = contentRect;
        if (![self nfsOwnsFrame]) return NO;
        nfsRequestCame = TRUE;
        [self nfsReconcile];
        return YES;
    }

    /* doOrderOut: hidden in the driver's Space, the window is closed (an order-out would leave
       its Space empty), which takes it out of the Space as the driver's own exit; the end of
       that transition applies Wine's latest requests. */
    - (void) nfsWillOrderOut
    {
        if (!nfsInSpace || nfsTransition) return;
        nativefs_log("doOrderOut", @"exit reason=hidden");
        nfsTransition = TRUE;
        nfsExitRequested = TRUE;
        nfsTransitionStart = [[NSProcessInfo processInfo] systemUptime];
        [self nfsWatchTransition];
    }

    /* windowDidResize:skipSizeMove: with the window's frame as Windows has it.  Returns YES when
       Wine hears nothing of this resize: in a quiet transition (Wine hears the result once, at
       the end), in the Space (AppKit moved the window there, after a display change: the
       decision says whether it stays, and Wine is told the real frame, or leaves), and for
       AppKit's own frame just after the window left (leaving a Space that isn't the active one
       ends that way), where the window keeps Wine's request. */
    - (BOOL) nfsTakesResize:(NSRect)frame
    {
        if (nfsTransition) return YES;
        if (nfsInSpace)
        {
            [self nfsReconcile];
            return YES;
        }
        if ([[NSProcessInfo processInfo] systemUptime] < nfsKeepFrameUntil && ![self inLiveResize] &&
            !NSIsEmptyRect(nfsRequestWine) &&
            !nativefs_rects_close([self contentRectForFrameRect:frame], [self nfsRequest]))
        {
            [self setFrameAndWineFrame:[self frameRectForContentRect:[self nfsRequest]]];
            return YES;
        }
        return NO;
    }

    - (BOOL) nfsOwnsFrame
    {
        return native_fullscreen && (nfsInSpace || nfsTransition);
    }

    /* No query to the game's window thread: in a quiet transition, or with the window settled in
       the driver's Space (AppKit owns its frame there, and asks again after a transition). */
    - (BOOL) nfsNoQueries
    {
        return [self nfsOwnsFrame];
    }

    - (NSRect) nfsRequest
    {
        NSRect rect = nfsRequestWine;
        [[WineApplicationController sharedController] flipRect:&rect];
        return rect;
    }

    /* Leaving the Space: Wine's latest request, unless its display went away; then the request's
       size where AppKit put the window (its screen), and Wine is told that. */
    - (void) nfsKeepRequestOnScreen
    {
        NSRect request = [self nfsRequest];
        NSRect screen = [[self screen] frame];

        if (NSIsEmptyRect(request) || NSIsEmptyRect(screen) || frame_intersects_screens(request, [NSScreen screens]))
            return;
        request.origin.x = NSMinX(screen);
        request.origin.y = NSMaxY(screen) - NSHeight(request);
        [[WineApplicationController sharedController] flipRect:&request];
        nfsRequestWine = request;
    }

    - (struct nfs_facts) nfsFacts
    {
        struct nfs_facts f;
        NSRect request = [self nfsRequest];

        memset(&f, 0, sizeof(f));
        f.option = native_fullscreen;
        f.top_level = !self.parentWindow && !self.latentParentWindow;
        f.ordered_in = [self isOrderedIn];
        f.minimized = [self isMiniaturized];
        f.disabled = self.disabled;
        f.no_foreground = self.noForeground;
        f.maximized = maximized;
        f.see_through = [self nfsSeeThrough];
        f.no_activate = nfsRequestNoActivate;
        f.borderless = nfsRequestBorderless;
        f.screen = NSIsEmptyRect(request) ? 0 : nativefs_screen_for_rect(request);
        f.in_space = nfsInSpace;
        f.request_is_content = nfsInSpace && nativefs_rects_close(request, [self contentRectForFrameRect:[self frame]]);
        f.request_off_screens = !NSIsEmptyRect(request) && !frame_intersects_screens(request, [NSScreen screens]);
        f.displays_captured = [[WineApplicationController sharedController] areDisplaysCaptured];
        f.separate_spaces = [NSScreen screensHaveSeparateSpaces];
        f.screens = (int)[[NSScreen screens] count];
        f.app_active = [NSApp isActive];
        f.on_active_space = [self isOnActiveSpace];
        f.in_transition = nfsTransition;
        f.in_other_space = !nfsInSpace && !nfsTransition && ([self styleMask] & NSWindowStyleMaskFullScreen);
        if (nfsInSpace)
        {
            f.space_screen = nativefs_screen_id([self screen]);
            f.mode_given_back = nfs_hold_index(&nativefs_holds, f.space_screen) >= 0;
        }
        return f;
    }

    - (BOOL) nfsInInactiveSpaceOn:(unsigned int)display
    {
        return nfsInSpace && ![self isOnActiveSpace] && nativefs_screen_id([self screen]) == display;
    }

    /* FullScreenPrimary while the window is in the driver's Space or could be. */
    - (BOOL) nfsWantsPrimary
    {
        struct nfs_facts f;

        if (!native_fullscreen) return FALSE;
        if (nfsInSpace || nfsTransition) return TRUE;
        f = [self nfsFacts];
        return nfs_is_game_fullscreen(&f);
    }

    - (BOOL) nfsSeeThrough
    {
        return [self needsTransparency] || [self alphaValue] < 1;
    }

    /* checkTransparency and macdrv_set_window_alpha (jdrly/gw2-on-mac#435): a shape, per-pixel
       alpha or an opacity arrive after the frame and style, often with a flush, and no other event
       asks the decision again.  It is asked when the window became see-through or stopped being
       so since it last was. */
    - (void) nfsTransparencyChanged
    {
        if (!nfs.have_last || nfs.last.see_through != [self nfsSeeThrough])
            [self nfsReconcile];
    }

    /* validateMenuItem: and toggleFullScreen: refuse a maximized window the Space.  The game's
       maximized fullscreen window (jdrly/gw2-on-mac#435) enters and leaves by hand all the same:
       the Window menu and its shortcut work for it. */
    - (BOOL) nfsTakesToggle
    {
        return !self.disabled && [self nfsWantsPrimary];
    }

    /* warn+nativefs (jdrly/gw2-on-mac#435): a facts line each time the facts change for a
       top-level window that has asked for a frame, so a session that doesn't enter says why.  At
       most one a second per window; a change within the second is said at its end. */
    - (void) nfsLogFacts
    {
        struct nfs_facts f;
        NSTimeInterval now;
        NSScreen* screen;
        NSRect request = nfsRequestWine;

        if (!macdrv_nativefs_warn_on || closing) return;
        f = [self nfsFacts];
        if (!f.top_level || NSIsEmptyRect(request)) return;
        if (nfsFactsLoggedValid && nfs_facts_equal(&f, &nfsFactsLogged) && nfsFactsLoggedDeclined == nfs.declined)
            return;
        now = [[NSProcessInfo processInfo] systemUptime];
        if (now < nfsFactsNextLog)
        {
            if (nfsFactsLogPending) return;
            nfsFactsLogPending = TRUE;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((nfsFactsNextLog - now) * NSEC_PER_SEC) + 1000000),
                           dispatch_get_main_queue(), ^{
                nfsFactsLogPending = FALSE;
                [self nfsLogFacts];
            });
            return;
        }
        nfsFactsLogged = f;
        nfsFactsLoggedDeclined = nfs.declined;
        nfsFactsLoggedValid = TRUE;
        nfsFactsNextLog = now + 1.0;
        screen = [self screen];
        if (!screen) screen = [[NSScreen screens] firstObject];
        nativefs_log("reconcile", @"facts hwnd=%#lx qualifies=%d declined=%d top=%d shown=%d minimized=%d "
                     "disabled=%d nofg=%d noactivate=%d maximized=%d seethrough=%d borderless=%d screen=%u "
                     "requestiscontent=%d offscreens=%d captured=%d separate=%d screens=%d active=%d "
                     "activespace=%d transition=%d space=%d spacescreen=%u givenback=%d otherspace=%d "
                     "request=%@pt %@px windowscreen=%u frame=%@pt visible=%@pt level=%ld style=%#lx "
                     "presentation=%#lx",
                     (unsigned long)(uintptr_t)self.hwnd, nfs_qualifies(&f, &nfs), nfs.declined, f.top_level,
                     f.ordered_in, f.minimized, f.disabled, f.no_foreground, f.no_activate, f.maximized,
                     f.see_through, f.borderless, f.screen, f.request_is_content, f.request_off_screens,
                     f.displays_captured, f.separate_spaces, f.screens, f.app_active, f.on_active_space,
                     f.in_transition, f.in_space, f.space_screen, f.mode_given_back, f.in_other_space, nativefs_rect(request),
                     nativefs_rect(NSRectFromCGRect(cgrect_win_from_mac(NSRectToCGRect(request)))),
                     screen ? nativefs_screen_id(screen) : 0, nativefs_wine_rect([screen frame]),
                     nativefs_wine_rect([screen visibleFrame]), (long)[self level],
                     (unsigned long)[self styleMask], (unsigned long)[NSApp presentationOptions]);
    }

    - (void) nfsReconcileAt:(NSTimeInterval)at
    {
        NSTimeInterval now = [[NSProcessInfo processInfo] systemUptime];

        if (nfsTimerAt && nfsTimerAt <= at) return; /* an earlier one asks again anyway */
        nfsTimerAt = at;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((at - now) * NSEC_PER_SEC) + 1000000),
                       dispatch_get_main_queue(), ^{
            if (nfsTimerAt != at) return;
            nfsTimerAt = 0;
            [self nfsReconcile];
        });
    }

    /* The only caller of the transition. */
    - (void) nfsReconcile
    {
        struct nfs_facts f;
        struct nfs_decision d;

        if (!native_fullscreen || closing) return;
        f = [self nfsFacts];
        d = nfs_step(&nfs, &f, [[NSProcessInfo processInfo] systemUptime]);
        [self nfsLogFacts];

        if (d.skipped != nfsSkipped)
        {
            if (d.skipped)
                nativefs_log("reconcile", @"skipped (%s)", d.skipped);
            nfsSkipped = d.skipped;
        }

        switch (d.action)
        {
        case NFS_WAIT:
            [self nfsReconcileAt:d.at];
            break;
        case NFS_ENTER:
            [self nfsEnter];
            break;
        case NFS_EXIT:
            [self nfsExit:d.reason retry:d.retry];
            break;
        case NFS_NOTHING:
            if (nfsInSpace && !nfsTransition)
                [self nfsTellWineRealFrame:&f];
            break;
        }
    }

    /* Ends a transition AppKit never reported on (refused without a word). */
    - (void) nfsWatchTransition
    {
        unsigned int serial = ++nfsTransitionSerial;

        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            if (!nfsTransition || nfsTransitionSerial != serial) return;
            if (nfsExitRequested)
            {
                if ([self styleMask] & NSWindowStyleMaskFullScreen)
                    [self windowDidFailToExitFullScreen:self];
                else
                    [self windowDidExitFullScreen:[NSNotification notificationWithName:NSWindowDidExitFullScreenNotification object:self]];
            }
            else
            {
                if ([self styleMask] & NSWindowStyleMaskFullScreen)
                    [self windowDidEnterFullScreen:[NSNotification notificationWithName:NSWindowDidEnterFullScreenNotification object:self]];
                else
                    [self windowDidFailToEnterFullScreen:self];
            }
        });
    }

    - (void) nfsEnter
    {
        NSScreen* screen = [self screen];
        NSRect request = [self nfsRequest];
        NSRect frame;

        if (!screen || !nativefs_rects_close([self contentRectForFrameRect:[self frame]], request))
        {
            /* A smaller display mode can leave the window above the screen or partly on it, although
               Wine's request covers the screen.  Without a screen AppKit would enter an empty Space. */
            nativefs_log("reconcile", @"frame at %@, set again", nativefs_wine_rect([self frame]));
            [self setFrameAndWineFrame:[self frameRectForContentRect:request]];
            screen = [self screen];
        }
        if (!screen)
        {
            nativefs_log("reconcile", @"enter failed, no screen (try %d/%d)",
                         nfs_enter_failed(&nfs, [[NSProcessInfo processInfo] systemUptime]), NFS_ENTER_TRIES);
            [self nfsReconcile]; /* waits for the next try, or gives up after the last */
            return;
        }

        /* A frame from before the mode change may still be queued.  Wine would take it during the
           transition and ask for it, which ends the Space, so this one replaces it. */
        [self postWindowFrameChanged:self.wine_fractionalFrame fullscreen:FALSE resizing:FALSE skipSizeMove:TRUE];

        frame = [screen frame];
        nfsTransition = TRUE;
        nfsExitRequested = FALSE;
        nfsTransitionStart = [[NSProcessInfo processInfo] systemUptime];
        [self adjustFullScreenBehavior:[self collectionBehavior]];
        nativefs_log("reconcile", @"enter screen=%u frame=%.0fx%.0fpt scale=%g safeTop=%g request=%@",
                     nativefs_screen_id(screen), NSWidth(frame), NSHeight(frame), [screen backingScaleFactor],
                     [screen safeAreaInsets].top, nativefs_wine_rect(request));
        [self nfsWatchTransition];
        [super toggleFullScreen:nil];
    }

    - (void) nfsExit:(enum nfs_reason)reason retry:(int)retry
    {
        if (!retry)
            nativefs_log("reconcile", @"exit reason=%s", nfs_reason_name(reason));
        else
            nativefs_log("reconcile", @"exit failed, retry");
        nfsTransition = TRUE;
        nfsExitRequested = TRUE;
        nfsTransitionStart = [[NSProcessInfo processInfo] systemUptime];
        [self nfsWatchTransition];
        [super toggleFullScreen:nil];
    }

    /* The player enters a Space by hand (the Window menu, the shortcut): with the game's
       fullscreen window that is the driver's Space from now on, else the stock path's. */
    - (void) nfsPlayerEntering
    {
        struct nfs_facts f;
        NSScreen* screen;
        NSRect frame;

        if (nfsTransition) return;
        f = [self nfsFacts];
        if (!nfs_is_game_fullscreen(&f)) return;
        screen = [self screen];
        frame = [screen frame];
        nfs_taken_over(&nfs);
        nfsTransition = TRUE;
        nfsExitRequested = FALSE;
        nfsTransitionStart = [[NSProcessInfo processInfo] systemUptime];
        [self nfsWatchTransition];
        nativefs_log("windowWillEnterFullScreen", @"enter screen=%u frame=%.0fx%.0fpt scale=%g safeTop=%g request=%@ (by hand)",
                     nativefs_screen_id(screen), NSWidth(frame), NSHeight(frame), [screen backingScaleFactor],
                     [screen safeAreaInsets].top, nativefs_wine_rect([self nfsRequest]));
    }

    /* windowDidEnterFullScreen: the driver's entry, or the player's it took over, ended */
    - (void) nfsDidEnter
    {
        NSRect content;
        CGFloat scale;

        if (!nfsTransition || nfsExitRequested) return;
        content = [self contentRectForFrameRect:[self frame]];
        scale = [self backingScaleFactor];
        nfsTransition = FALSE;
        nfsInSpace = TRUE;
        nativefs_log("windowDidEnterFullScreen", @"entered content=%.0fx%.0fpt (%.0fx%.0fpx) in %.0f ms",
                     NSWidth(content), NSHeight(content), NSWidth(content) * scale, NSHeight(content) * scale,
                     ([[NSProcessInfo processInfo] systemUptime] - nfsTransitionStart) * 1000);
        [[WineApplicationController sharedController] windowDidChangeNativeFullscreen:self];
        [self nfsReconcile];
    }

    /* windowWillExitFullScreen: the window leaves the driver's Space, for the driver's reasons or
       the player's (else NO: the stock path's Space).  Its frame afterwards is Wine's latest
       request, never the one saved at entry, and Wine isn't told any other. */
    - (BOOL) nfsWillExit
    {
        NSUInteger style;

        if (!nfsTransition && !nfsInSpace) return NO;
        if (!nfsTransition || !nfsExitRequested)
        {
            nfs_declined(&nfs);
            nativefs_log("windowWillExitFullScreen", @"exit reason=user");
            nativefs_log("windowWillExitFullScreen", @"declined by user");
            nfsTransitionStart = [[NSProcessInfo processInfo] systemUptime];
            nfsTransition = TRUE;
            nfsExitRequested = TRUE;
            [self nfsWatchTransition];
        }
        nfsTransition = TRUE;
        nfsExitRequested = TRUE;
        [self nfsKeepRequestOnScreen];
        style = nfsPendingFeaturesValid ? style_mask_for_features(&nfsPendingFeatures)
                                        : ([self styleMask] & ~NSWindowStyleMaskFullScreen);
        if (!NSIsEmptyRect(nfsRequestWine))
            nonFullscreenFrame = [NSWindow frameRectForContentRect:[self nfsRequest] styleMask:style];
        return YES;
    }

    /* windowDidExitFullScreen: the window is out of the driver's Space (else NO: the stock path's
       Space) */
    - (BOOL) nfsDidExit
    {
        if (!nfsTransition && !nfsInSpace) return NO;
        nfsTransition = FALSE;
        nfsInSpace = FALSE;
        nfsKeepFrameUntil = [[NSProcessInfo processInfo] systemUptime] + 1.0;
        [self nfsApplyRequests];
        nativefs_log("windowDidExitFullScreen", @"exited frame=%@ in %.0f ms",
                     nativefs_wine_rect([self contentRectForFrameRect:[self frame]]),
                     ([[NSProcessInfo processInfo] systemUptime] - nfsTransitionStart) * 1000);
        [[WineApplicationController sharedController] windowDidChangeNativeFullscreen:self];
        [self nfsReconcile];
        if (pendingOrderOut)
            [self doOrderOut];
        return YES;
    }

    /* windowDidFailToEnterFullScreen: AppKit refused the driver's entry */
    - (void) nfsDidFailToEnter
    {
        if (!nfsTransition || nfsExitRequested) return;
        nfsTransition = FALSE;
        nativefs_log("windowDidFailToEnterFullScreen", @"enter failed (try %d/%d)",
                     nfs_enter_failed(&nfs, [[NSProcessInfo processInfo] systemUptime]), NFS_ENTER_TRIES);
        [self nfsApplyRequests];
        [[WineApplicationController sharedController] windowDidChangeNativeFullscreen:self];
    }

    /* windowDidFailToExitFullScreen: the window stays in the driver's Space for now (else NO).
       Leaving a Space that isn't the active one reports this, and the window comes out a moment
       later anyway: windowDidExitFullScreen: then ends it.  "exit failed, retry" is said when the
       retry starts, in nfsExit:retry:, so such an exit leaves no failure in the log. */
    - (BOOL) nfsDidFailToExit
    {
        if (!nfsTransition && !nfsInSpace) return NO;
        nfsTransition = FALSE;
        nfsInSpace = TRUE;
        if (nfs_exit_failed(&nfs, [[NSProcessInfo processInfo] systemUptime]) == 2)
            nativefs_log("windowDidFailToExitFullScreen", @"stuck");
        if (pendingOrderOut)
            [self doOrderOut];
        [self nfsReconcile];
        return YES;
    }

    /* Out of the Space: the pending style first, then the frame of Wine's latest request. */
    - (void) nfsApplyRequests
    {
        if (nfsPendingFeaturesValid)
        {
            struct macdrv_window_features wf = nfsPendingFeatures;
            nfsPendingFeaturesValid = FALSE;
            [self setWindowFeatures:&wf];
        }
        nfsToldFor = NSZeroRect;
        if (!NSIsEmptyRect(nfsRequestWine))
        {
            /* (from the frame AppKit left, so the request applies even where it equals the
               frame saved before the transition) */
            [self setFrameAndWineFrame:[self frame]];
            [self setFrameFromWine:nfsRequestWine];
        }
        /* Wine hears the final frame even where AppKit had already put the window at the
           request (it may hold the Space's shorter frame from a correction); a frame Wine has
           already is ignored there, so the game gets nothing new.  The frame is the one Windows
           has, as windowDidResize: posts it. */
        if ([self isOrderedIn])
            [self postWindowFrameChanged:self.wine_fractionalFrame fullscreen:FALSE resizing:FALSE skipSizeMove:TRUE];
    }

    /* Whether Wine has yet to take a frame off the window's queue: in the Space, the correction. */
    - (BOOL) nfsCorrectionQueued
    {
        __block BOOL queued = FALSE;

        [queue discardEventsPassingTest:^BOOL (macdrv_event* event){
            if (event->type == WINDOW_FRAME_CHANGED && event->window == self) queued = TRUE;
            return NO; /* only a look */
        }];
        return queued;
    }

    /* In the Space, Wine's request differs from the window's real content (a notch, a menu bar
       that stays): Wine is told the real frame, once per distinct request.  The same request again
       is the game's refusal (jdrly/gw2-on-mac#548): it draws at a size and place the window doesn't
       have, so the window leaves the Space and stays out.  One that comes while the correction is
       still queued isn't: Wine sends its frame along with every change of order or focus.  While
       the screen has the user's mode (mode_given_back) Wine hears nothing. */
    - (void) nfsTellWineRealFrame:(const struct nfs_facts*)f
    {
        NSRect request = [self nfsRequest];
        NSRect content = [self contentRectForFrameRect:[self frame]];
        BOOL came = nfsRequestCame;

        nfsRequestCame = FALSE;
        if (NSIsEmptyRect(request)) return;
        switch (nfs_tell_wine(f, NSEqualRects(request, nfsToldFor), came))
        {
        case NFS_TELL_NOTHING:
            return;
        case NFS_TELL_REFUSED:
            if ([self nfsCorrectionQueued]) return;
            nativefs_log("reconcile", @"fight (request=%@ again)", nativefs_wine_rect(request));
            nfs_refuse(&nfs);
            [self nfsReconcile];
            return;
        case NFS_TELL_FRAME:
            break;
        }
        nfsToldFor = request;
        [self postWindowFrameChanged:[self frame] fullscreen:TRUE resizing:FALSE skipSizeMove:TRUE];
        nativefs_log("reconcile", @"resize told wine=%@ (request=%@)", nativefs_wine_rect(content), nativefs_wine_rect(request));
        if (nfs_correction(&nfs, [[NSProcessInfo processInfo] systemUptime]))
        {
            nativefs_log("reconcile", @"fight");
            [self nfsReconcile];
        }
    }

    /* A display was reconfigured (the controller's CGDisplay reconfiguration callback). */
    - (void) nfsDisplaysChanged
    {
        if (!native_fullscreen) return;
        nfs_displays_changed(&nfs, [[NSProcessInfo processInfo] systemUptime]);
        nfsToldFor = NSZeroRect; /* the Space's content may be another one now */
        [self nfsReconcile];
    }
