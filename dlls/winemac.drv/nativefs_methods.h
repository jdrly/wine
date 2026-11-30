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

    - (BOOL) nfsOwnsFrame
    {
        return native_fullscreen && (nfsInSpace || nfsTransition);
    }

    /* A transition the driver started or took over: tell the game nothing on the way. */
    - (BOOL) nfsQuiet
    {
        return native_fullscreen && nfsTransition;
    }

    /* No query to the game's window thread: in a quiet transition, or with the window settled in
       the driver's Space (AppKit owns its frame there, and asks again after a transition). */
    - (BOOL) nfsNoQueries
    {
        return [self nfsQuiet] || (native_fullscreen && nfsInSpace);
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
            f.space_screen = nativefs_screen_id([self screen]);
        return f;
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
                [self nfsTellWineRealFrame];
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
        NSRect frame = [screen frame];

        nfsTransition = TRUE;
        nfsExitRequested = FALSE;
        nfsTransitionStart = [[NSProcessInfo processInfo] systemUptime];
        [self adjustFullScreenBehavior:[self collectionBehavior]];
        nativefs_log("reconcile", @"enter screen=%u frame=%.0fx%.0fpt scale=%g safeTop=%g request=%@",
                     nativefs_screen_id(screen), NSWidth(frame), NSHeight(frame), [screen backingScaleFactor],
                     [screen safeAreaInsets].top, nativefs_wine_rect([self nfsRequest]));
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
        struct nfs_facts f = [self nfsFacts];
        NSScreen* screen = [self screen];
        NSRect frame = [screen frame];

        if (!nfs_is_game_fullscreen(&f)) return;
        nfs_taken_over(&nfs);
        nfsTransition = TRUE;
        nfsExitRequested = FALSE;
        nfsTransitionStart = [[NSProcessInfo processInfo] systemUptime];
        [self nfsWatchTransition];
        nativefs_log("windowWillEnterFullScreen", @"enter screen=%u frame=%.0fx%.0fpt scale=%g safeTop=%g request=%@ (by hand)",
                     nativefs_screen_id(screen), NSWidth(frame), NSHeight(frame), [screen backingScaleFactor],
                     [screen safeAreaInsets].top, nativefs_wine_rect([self nfsRequest]));
    }

    - (void) nfsDidEnter
    {
        NSRect content = [self contentRectForFrameRect:[self frame]];
        CGFloat scale = [self backingScaleFactor];

        nfsTransition = FALSE;
        nfsInSpace = TRUE;
        nativefs_log("windowDidEnterFullScreen", @"entered content=%.0fx%.0fpt (%.0fx%.0fpx) in %.0f ms",
                     NSWidth(content), NSHeight(content), NSWidth(content) * scale, NSHeight(content) * scale,
                     ([[NSProcessInfo processInfo] systemUptime] - nfsTransitionStart) * 1000);
        [[WineApplicationController sharedController] windowDidChangeNativeFullscreen:self];
        [self nfsReconcile];
    }

    /* The window leaves: for the driver's reasons, or the player's. Its frame afterwards is
       Wine's latest request, never the one saved at entry, and Wine isn't told any other. */
    - (void) nfsWillExit
    {
        NSUInteger style;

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
    }

    - (void) nfsDidExit
    {
        nfsTransition = FALSE;
        nfsInSpace = FALSE;
        nfsKeepFrameUntil = [[NSProcessInfo processInfo] systemUptime] + 1.0;
        [self nfsApplyRequests];
        nativefs_log("windowDidExitFullScreen", @"exited frame=%@ in %.0f ms",
                     nativefs_wine_rect([self contentRectForFrameRect:[self frame]]),
                     ([[NSProcessInfo processInfo] systemUptime] - nfsTransitionStart) * 1000);
        [[WineApplicationController sharedController] windowDidChangeNativeFullscreen:self];
        [self nfsReconcile];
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

    /* In the Space, Wine's request differs from the window's real content (a notch, a menu bar
       that stays): Wine is told the real frame, once per distinct request. */
    - (void) nfsTellWineRealFrame
    {
        NSRect request = [self nfsRequest];
        NSRect content = [self contentRectForFrameRect:[self frame]];

        if (NSIsEmptyRect(request) || nativefs_rects_close(request, content))
        {
            nfsToldFor = NSZeroRect; /* Wine has it */
            return;
        }
        if (NSEqualRects(request, nfsToldFor)) return;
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
        [self nfsReconcile];
    }
