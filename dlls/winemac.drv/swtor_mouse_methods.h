/*
 * Mac driver: mouse-look with a hidden cursor, WineApplicationController's methods
 *
 * cocoa_app.m includes this inside @implementation WineApplicationController (see swtor_mouse.h and
 * docs/gw2/adr/0035). Only the hooks there call these, each after testing raw_mouse_when_cursor_hidden.
 * The methods run on the main thread, and the functions at the end on any. What the threads share is in
 * swtor_mouse, under its lock.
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

    WINE_DECLARE_DEBUG_CHANNEL(rawmouse);

    static double swtor_mouse_seconds(void)
    {
        return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
    }

    static void swtor_mouse_wake_queue(void *queue)
    {
        [(WineEventQueue*)queue signalEventAvailable];
    }

    static void swtor_mouse_later(double seconds);

    static struct swtor_mouse swtor_mouse =
        { .lock = PTHREAD_MUTEX_INITIALIZER, .wake = swtor_mouse_wake_queue, .later = swtor_mouse_later };

    static void swtor_mouse_later(double seconds)
    {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(seconds * NSEC_PER_SEC)),
                       dispatch_get_main_queue(), ^{ swtor_mouse_timer_fired(&swtor_mouse, swtor_mouse_seconds()); });
    }

    static WineEventQueue* swtor_mouse_queue;  /* keeps swtor_mouse.target.queue alive */
    static CGPoint swtor_mouse_before_warp;
    static CGPoint swtor_mouse_warped;       /* how far warps moved the cursor since the last mouse move */
    /* for warn+rawmouse, since its last line about a look */
    static unsigned int swtor_mouse_clips;   /* changes of the cursor clip */
    static unsigned int swtor_mouse_capture_us;  /* the longest macdrv_set_mouse_capture_window; any thread */
    static const char* swtor_mouse_refused;  /* why a hidden cursor has no relative mode, once said */

    - (CGPoint) swtorMouseLocation
    {
        return NSPointToCGPoint([self flippedMouseLocation:[NSEvent mouseLocation]]);
    }

    /* A warp comes without an event, but macOS adds its distance to the deltas of the next mouse move.
       In relative mode that would turn the camera, so I add up the warps and take them off that move. */
    - (void) swtorMouseWillWarp
    {
        swtor_mouse_before_warp = [self swtorMouseLocation];
    }

    - (void) swtorMouseDidWarp:(CGPoint)pos
    {
        swtor_mouse_warped.x += pos.x - swtor_mouse_before_warp.x;
        swtor_mouse_warped.y += pos.y - swtor_mouse_before_warp.y;
    }

    /* Why there is no relative mode now, or NULL when there should be. */
    - (const char*) swtorMouseRefusal
    {
        if (!clientWantsCursorHidden) return "cursor shown";
        if (!lastTargetWindow) return "no window under the pointer";
        if (![NSApp isActive]) return "application inactive";
        if (![lastTargetWindow isVisible]) return "window hidden";
        if (![lastTargetWindow isOnActiveSpace]) return "window on another Space";
        if ([windowsBeingDragged count]) return "window dragged";
        /* The event tap's clipping has the mouse and the cursor apart itself. */
        if (self.clippingCursor && [clipCursorHandler isKindOfClass:[WineEventTapClipCursorHandler class]])
            return "event tap clips the cursor";
        return NULL;
    }

    - (BOOL) swtorMouseWantsRelative
    {
        return ![self swtorMouseRefusal];
    }

    - (void) swtorMouseSayRefused:(const char*)why error:(CGError)error
    {
        if (why == swtor_mouse_refused) return;
        swtor_mouse_refused = why;
        WARN_(rawmouse)("no relative mode: %s, error %d, win %p, capture %p, skipped %d %s\n", why, error,
                        macdrv_get_window_hwnd(lastTargetWindow), macdrv_get_window_hwnd(mouseCaptureWindow),
                        nfs_pointer_skipped, nfs_pointer_skipped_name);
    }

    - (void) swtorMouseBegin
    {
        CGError error = CGAssociateMouseAndMouseCursorPosition(false);
        CGPoint pos;

        if (error != kCGErrorSuccess)
        {
            [self swtorMouseSayRefused:"the mouse stays with the cursor" error:error];
            return;
        }

        TRACE("relative mode begins\n");
        swtor_mouse_refused = NULL;
        pos = [self swtorMouseLocation];
        swtor_mouse_begin(&swtor_mouse, pos.x, pos.y);
    }

    /* The window clicks and scrolls go to while the pointer stands still and none has the capture: the look's
       own, wherever the Mac's cursor is. Otherwise nil. */
    - (WineWindow*) swtorMouseWindow
    {
        return swtor_mouse_is_on(&swtor_mouse) && !mouseCaptureWindow ? lastTargetWindow : nil;
    }

    /* One line for a look, at its end or when it seems to have lost an axis. */
    - (void) swtorMouseSay:(const char*)what why:(const char*)why error:(CGError)error
    {
        struct swtor_mouse_look look;
        const struct swtor_mouse_log* log = &look.log;

        if (!WARN_ON(rawmouse)) return;
        pthread_mutex_lock(&swtor_mouse.lock);
        look = swtor_mouse.look;
        pthread_mutex_unlock(&swtor_mouse.lock);
        WARN_(rawmouse)("%s: %s, error %d, win %p, active Space %d, capture %p, got %.1f,%.1f sent %ld,%ld "
                        "held %.1f,%.1f dropped %.1f,%.1f, %u moves %u sends %u SetCursorPos, slowest %.1f ms, "
                        "lost axis %u, clips %u, capture call %.1f ms, skipped %d %s\n",
                        what, why, error, macdrv_get_window_hwnd(lastTargetWindow), [lastTargetWindow isOnActiveSpace],
                        macdrv_get_window_hwnd(mouseCaptureWindow),
                        log->got_x, log->got_y, log->sent_x, log->sent_y, look.sum_x,
                        look.sum_y, log->dropped_x, log->dropped_y, log->moves, log->sends,
                        log->recentres, log->slowest * 1000, log->locks, swtor_mouse_clips,
                        __atomic_load_n(&swtor_mouse_capture_us, __ATOMIC_SEQ_CST) / 1000.0, nfs_pointer_skipped,
                        nfs_pointer_skipped_name);
    }

    /* Gives the pointer back, where the Windows cursor is. Safe to call at any time. */
    - (void) swtorMouseEnd
    {
        const char* why;
        CGError error;
        CGPoint pos;
        BOOL warped;

        if (!swtor_mouse_is_on(&swtor_mouse)) return;
        why = [self swtorMouseRefusal];

        TRACE("relative mode ends\n");
        [self swtorMouseWillWarp];
        pthread_mutex_lock(&swtor_mouse.lock);
        pos = CGPointMake(swtor_mouse.x, swtor_mouse.y);
        /* the interval as in setCursorPosition: */
        CGSetLocalEventsSuppressionInterval(0);
        warped = CGWarpMouseCursorPosition(pos) == kCGErrorSuccess;
        CGSetLocalEventsSuppressionInterval(0.25);
        /* after the warp, so that a thread that asks for the position finds the cursor in place */
        swtor_mouse_end(&swtor_mouse);
        pthread_mutex_unlock(&swtor_mouse.lock);

        if (warped) [self swtorMouseDidWarp:pos];
        [swtor_mouse_queue autorelease];
        swtor_mouse_queue = nil;
        error = CGAssociateMouseAndMouseCursorPosition(true);
        lastSetCursorPositionTime = [[NSProcessInfo processInfo] systemUptime];
        forceNextMouseMoveAbsolute = TRUE;

        [self swtorMouseSay:"look ends" why:why ? why : "clip, menu or window change" error:error];
        swtor_mouse_clips = 0;
        __atomic_store_n(&swtor_mouse_capture_us, 0, __ATOMIC_SEQ_CST);
    }

    - (void) swtorMouseUpdate
    {
        const char* why;

        /* A warp brings the pointer over a window without a mouse move, so the program can hide the
           cursor before the driver knows the window. */
        if (!lastTargetWindow && clientWantsCursorHidden && [NSApp isActive] &&
            (lastTargetWindow = [self wineWindowUnderPoint:[NSEvent mouseLocation]]))
            [self updateCursorLocationAssistance];

        why = [self swtorMouseRefusal];
        if (!why)
        {
            if (!swtor_mouse_is_on(&swtor_mouse)) [self swtorMouseBegin];
            return;
        }
        [self swtorMouseEnd];
        if (clientWantsCursorHidden) [self swtorMouseSayRefused:why error:kCGErrorSuccess];
        else swtor_mouse_refused = NULL;
    }

    /* The window went to another Space while the application stays active. The button's release goes
       elsewhere, so I give up the capture too, as deactivation does, and the arrow comes back. */
    - (void) swtorMouseLeftSpace
    {
        [self swtorMouseEnd];
        [self releaseMouseCapture];
        lastTargetWindow = nil;
        [self updateCursorLocationAssistance];
        [self updateCursor:FALSE];
    }

    /* What can take the window away from the pointer without a mouse move. Hiding a window has no
       notification, so windowWillOrderOut: has a hook. */
    - (void) swtorMouseObserve
    {
        NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];

        TRACE("RawMouseWhenCursorHidden is on\n");
        [nc addObserverForName:NSApplicationDidResignActiveNotification object:nil queue:nil
                    usingBlock:^(NSNotification *note){
            [self swtorMouseEnd];
            /* the next mouse move may be another application's */
            swtor_mouse_warped = CGPointZero;
        }];
        [nc addObserverForName:NSMenuDidBeginTrackingNotification object:nil queue:nil
                    usingBlock:^(NSNotification *note){ [self swtorMouseEnd]; }];
        for (NSNotificationName name in @[NSWindowWillCloseNotification, NSWindowWillMiniaturizeNotification,
                                          NSWindowDidMiniaturizeNotification])
            [nc addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification *note){
                /* the driver's own observer may have cleared lastTargetWindow by now */
                if (!lastTargetWindow || [note object] == lastTargetWindow) [self swtorMouseEnd];
            }];
        [[[NSWorkspace sharedWorkspace] notificationCenter]
            addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification object:nil queue:nil
                    usingBlock:^(NSNotification *note){
            if (swtor_mouse_is_on(&swtor_mouse) && ![lastTargetWindow isOnActiveSpace]) [self swtorMouseLeftSpace];
        }];
    }

    /* handleMouseMove: in relative mode. Returns TRUE when the move is dealt with here. */
    - (BOOL) swtorMouseTakesMove:(NSEvent*)event
    {
        struct swtor_mouse_target target = { .pixels = retina_on ? 2 : 1 };
        CGRect bounds = CGRectNull;
        CGPoint warped = swtor_mouse_warped;
        const CGRect* rects;
        NSUInteger count, i;
        WineWindow* window;

        swtor_mouse_warped = CGPointZero;
        if (!swtor_mouse_is_on(&swtor_mouse)) return FALSE;
        if (![lastTargetWindow isOnActiveSpace])
        {
            [self swtorMouseLeftSpace];
            return TRUE;
        }
        if (![self swtorMouseWantsRelative])
        {
            [self swtorMouseEnd];
            return FALSE;
        }

        /* The pointer stands still, so the window under it says nothing: the moves stay with the one
           the mode began over. */
        window = mouseCaptureWindow ? mouseCaptureWindow : lastTargetWindow;
        if (window.queue != swtor_mouse_queue)
        {
            /* not released yet: until the new target is in, a SetCursorPos may still wake the old queue */
            [swtor_mouse_queue autorelease];
            swtor_mouse_queue = [window.queue retain];
        }

        if (self.clippingCursor)
            bounds = clipCursorHandler.cursorClipRect;
        else
        {
            /* fills screenFrameCGRects if necessary */
            [self primaryScreenHeight];
            rects = [screenFrameCGRects bytes];
            count = [screenFrameCGRects length] / sizeof(rects[0]);
            for (i = 0; i < count; i++) bounds = CGRectUnion(bounds, rects[i]);
        }
        if (!CGRectIsEmpty(bounds))
        {
            target.left = CGRectGetMinX(bounds);
            target.top = CGRectGetMinY(bounds);
            target.right = CGRectGetMaxX(bounds);
            target.bottom = CGRectGetMaxY(bounds);
        }
        target.queue = swtor_mouse_queue;
        target.window = macdrv_get_window_hwnd(window);
        target.time = [self ticksForEventTime:[event timestamp]];
        if (swtor_mouse_moved(&swtor_mouse, &target, [event deltaX] - warped.x, [event deltaY] - warped.y,
                              gcmouse_scale, swtor_mouse_seconds()))
            [self swtorMouseSay:"look goes on" why:"moves on one axis only" error:kCGErrorSuccess];
        [self updateCursor:FALSE];
        return TRUE;
    }

    bool macdrv_swtor_mouse_keeps_position(void)
    {
        return swtor_mouse_is_on(&swtor_mouse);
    }

    /* macdrv_ProcessEvents, on the thread that is about to read its messages */
    void macdrv_swtor_mouse_send(void *queue)
    {
        struct swtor_mouse_target target;
        int x, y;

        if (swtor_mouse_take(&swtor_mouse, queue, swtor_mouse_seconds(), &target, &x, &y))
            macdrv_send_mouse_input(target.window, MOUSEEVENTF_MOVE_NOCOALESCE, x, y, 0, target.time, false, NULL);
    }

    /* macdrv_get_cursor_position on the calling thread. Quartz's y axis points down from the top of
       the primary screen, as flippedMouseLocation: makes Cocoa's. */
    static BOOL swtor_mouse_get_position(CGPoint *pos)
    {
    @autoreleasepool
    {
        CGEventRef event = CGEventCreate(NULL);

        if (!event) return FALSE;
        *pos = cgpoint_win_from_mac(CGEventGetLocation(event));
        CFRelease(event);
        return TRUE;
    }
    }

    /* Setting the cursor's position in relative mode, on the calling thread. The Mac's cursor goes there when
       the mode ends. A program that has just hidden the cursor finds no relative mode here until the main
       thread has taken the hide, and then waits for it there. */
    static BOOL swtor_mouse_takes_position(CGPoint pos)
    {
        return swtor_mouse_set_position(&swtor_mouse, pos.x, pos.y, swtor_mouse_seconds());
    }

    /* macdrv_set_mouse_capture_window on the calling thread, which waits for the main thread there */
    static void swtor_mouse_capture_took(double seconds)
    {
        unsigned int us = seconds * 1e6;

        if (us > __atomic_load_n(&swtor_mouse_capture_us, __ATOMIC_SEQ_CST))
            __atomic_store_n(&swtor_mouse_capture_us, us, __ATOMIC_SEQ_CST);
    }
