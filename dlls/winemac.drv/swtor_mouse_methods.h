/*
 * Mac driver: mouse-look with a hidden cursor, WineApplicationController's methods
 *
 * cocoa_app.m includes this inside @implementation WineApplicationController (see swtor_mouse.h and
 * docs/gw2/adr/0035). Only the hooks there call these, each after testing raw_mouse_when_cursor_hidden.
 * It runs on the main thread, except for the three functions at the end, which run on any.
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

    static bool swtor_mouse_relative;        /* relative mode is on; other threads read it */
    static int swtor_mouse_queued;           /* SetCursorPos calls the main thread hasn't taken yet */
    static CGPoint swtor_mouse_position;     /* the Windows cursor in relative mode, y down, in points */
    static struct swtor_mouse swtor_mouse;   /* the movement not sent yet and its generation */
    static HWND swtor_mouse_hwnd;            /* the window it is for */
    static NSTimeInterval swtor_mouse_time;  /* its last event's timestamp */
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

        if (error != kCGErrorSuccess)
        {
            [self swtorMouseSayRefused:"the mouse stays with the cursor" error:error];
            return;
        }

        TRACE("relative mode begins\n");
        swtor_mouse_refused = NULL;
        swtor_mouse_position = [self swtorMouseLocation];
        swtor_mouse_begin(&swtor_mouse);
        __atomic_store_n(&swtor_mouse_relative, true, __ATOMIC_SEQ_CST);
    }

    /* Sends the movement so far as one relative move. */
    - (void) swtorMouseSend
    {
        double pixels = retina_on ? 2 : 1;
        CGRect bounds = CGRectNull;
        const CGRect* rects;
        NSUInteger count, i;
        int x, y;

        if (!swtor_mouse_relative) return;
        if (!swtor_mouse_take_move(&swtor_mouse.look, [[NSProcessInfo processInfo] systemUptime], &x, &y)) return;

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
            swtor_mouse_position.x = swtor_mouse_follow(swtor_mouse_position.x, x, pixels,
                                                        CGRectGetMinX(bounds), CGRectGetMaxX(bounds));
            swtor_mouse_position.y = swtor_mouse_follow(swtor_mouse_position.y, y, pixels,
                                                        CGRectGetMinY(bounds), CGRectGetMaxY(bounds));
        }
        macdrv_send_mouse_input(swtor_mouse_hwnd, MOUSEEVENTF_MOVE_NOCOALESCE, x, y, 0,
                                [self ticksForEventTime:swtor_mouse_time], NULL);
    }

    /* Sends the movement if it is due, and otherwise comes back when the hold is over. */
    - (void) swtorMouseSendDue
    {
        unsigned int generation = swtor_mouse.generation;
        double wait;

        if (!swtor_mouse_relative) return;
        if (swtor_mouse_send_now(&swtor_mouse, __atomic_load_n(&swtor_mouse_queued, __ATOMIC_SEQ_CST),
                                 [[NSProcessInfo processInfo] systemUptime], &wait))
            [self swtorMouseSend];
        else if (wait)
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(wait * NSEC_PER_SEC)),
                           dispatch_get_main_queue(), ^{
                if (swtor_mouse_timer_fired(&swtor_mouse, generation)) [self swtorMouseSendDue];
            });
    }

    /* Ahead of a button's release. A second move before the game has re-centred would count the first one
       again and twitch the camera, so that one stays held while another button is down, and the last
       button's release drops it. */
    - (void) swtorMouseRelease:(BOOL)last
    {
        if (!swtor_mouse_relative) return;
        if (swtor_mouse_release_sends(&swtor_mouse, __atomic_load_n(&swtor_mouse_queued, __ATOMIC_SEQ_CST)))
            [self swtorMouseSend];
        if (last) swtor_mouse_released(&swtor_mouse);
    }

    /* One line for a look, at its end or when it seems to have lost an axis. */
    - (void) swtorMouseSay:(const char*)what why:(const char*)why error:(CGError)error
    {
        const struct swtor_mouse_log* log = &swtor_mouse.look.log;

        if (!WARN_ON(rawmouse)) return;
        WARN_(rawmouse)("%s: %s, error %d, win %p, active Space %d, capture %p, got %.1f,%.1f sent %ld,%ld "
                        "held %.1f,%.1f dropped %.1f,%.1f, %u moves %u sends %u SetCursorPos, slowest %.1f ms, "
                        "lost axis %u, clips %u, capture call %.1f ms, skipped %d %s\n",
                        what, why, error, macdrv_get_window_hwnd(lastTargetWindow), [lastTargetWindow isOnActiveSpace],
                        macdrv_get_window_hwnd(mouseCaptureWindow),
                        log->got_x, log->got_y, log->sent_x, log->sent_y, swtor_mouse.look.sum_x,
                        swtor_mouse.look.sum_y, log->dropped_x, log->dropped_y, log->moves, log->sends,
                        log->recentres, log->slowest * 1000, log->locks, swtor_mouse_clips,
                        __atomic_load_n(&swtor_mouse_capture_us, __ATOMIC_SEQ_CST) / 1000.0, nfs_pointer_skipped,
                        nfs_pointer_skipped_name);
    }

    /* Gives the pointer back, where the Windows cursor is. Safe to call at any time. */
    - (void) swtorMouseEnd
    {
        const char* why;
        CGError error;

        if (!swtor_mouse_relative) return;
        why = [self swtorMouseRefusal];

        TRACE("relative mode ends\n");
        /* ahead of the warp, which goes where this move leaves the Windows cursor */
        [self swtorMouseSend];
        [self swtorMouseWillWarp];
        /* the interval as in setCursorPosition: */
        CGSetLocalEventsSuppressionInterval(0);
        if (CGWarpMouseCursorPosition(swtor_mouse_position) == kCGErrorSuccess)
            [self swtorMouseDidWarp:swtor_mouse_position];
        CGSetLocalEventsSuppressionInterval(0.25);
        error = CGAssociateMouseAndMouseCursorPosition(true);
        lastSetCursorPositionTime = [[NSProcessInfo processInfo] systemUptime];
        forceNextMouseMoveAbsolute = TRUE;
        swtor_mouse_next_generation(&swtor_mouse);
        /* after the warp, so that a thread that reads it finds the cursor in place */
        __atomic_store_n(&swtor_mouse_relative, false, __ATOMIC_SEQ_CST);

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
            if (!swtor_mouse_relative) [self swtorMouseBegin];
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
            if (swtor_mouse_relative && ![lastTargetWindow isOnActiveSpace]) [self swtorMouseLeftSpace];
        }];
    }

    /* setCursorPosition: in relative mode. The server has the position already, and the Mac's cursor
       goes there when the mode ends. What the mouse moved since the last move goes out from there, unless
       the call is from an earlier look. */
    - (BOOL) swtorMouseTakesPosition:(CGPoint)pos generation:(unsigned int)generation
    {
        if (!swtor_mouse_relative) return FALSE;
        swtor_mouse_position = pos;
        if (swtor_mouse_position_taken(&swtor_mouse, generation, __atomic_load_n(&swtor_mouse_queued, __ATOMIC_SEQ_CST),
                                       [[NSProcessInfo processInfo] systemUptime]))
            [self swtorMouseSend];
        return TRUE;
    }

    - (BOOL) swtorMouseTakesPosition:(CGPoint)pos
    {
        return [self swtorMouseTakesPosition:pos generation:swtor_mouse.generation];
    }

    /* handleMouseMove: in relative mode. Returns TRUE when the move is dealt with here. */
    - (BOOL) swtorMouseTakesMove:(NSEvent*)event
    {
        WineWindow* window;
        CGPoint warped = swtor_mouse_warped;

        swtor_mouse_warped = CGPointZero;
        if (!swtor_mouse_relative) return FALSE;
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
        swtor_mouse_hwnd = macdrv_get_window_hwnd(window);
        swtor_mouse_time = [event timestamp];
        if (swtor_mouse_add_move(&swtor_mouse.look, [event deltaX] - warped.x, [event deltaY] - warped.y,
                                 retina_on ? 2 : 1, gcmouse_scale))
            [self swtorMouseSay:"look goes on" why:"moves on one axis only" error:kCGErrorSuccess];
        [self swtorMouseSendDue];
        [self updateCursor:FALSE];
        return TRUE;
    }

    bool macdrv_swtor_mouse_keeps_position(void)
    {
        return __atomic_load_n(&swtor_mouse_relative, __ATOMIC_SEQ_CST) ||
               __atomic_load_n(&swtor_mouse_queued, __ATOMIC_SEQ_CST);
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

    /* macdrv_set_cursor_position in relative mode, where the main thread only stores the position, so
       the caller needn't wait. The main thread takes its blocks in order: this one comes after the hide
       that began the mode and before a show that follows. Where the mode has ended by then, it warps
       the cursor. */
    static BOOL swtor_mouse_queue_position(CGPoint pos)
    {
        /* first, so that a look which begins just now doesn't take a call from before it */
        unsigned int generation = __atomic_load_n(&swtor_mouse.generation, __ATOMIC_SEQ_CST);

        if (!__atomic_load_n(&swtor_mouse_relative, __ATOMIC_SEQ_CST)) return FALSE;

        __atomic_add_fetch(&swtor_mouse_queued, 1, __ATOMIC_SEQ_CST);
        OnMainThreadAsync(^{
            WineApplicationController* controller = [WineApplicationController sharedController];
            CGPoint point = cgpoint_mac_from_win(pos);

            @try
            {
                if (![controller swtorMouseTakesPosition:point generation:generation])
                    [controller setCursorPosition:point];
            }
            @finally
            {
                __atomic_sub_fetch(&swtor_mouse_queued, 1, __ATOMIC_SEQ_CST);
            }
            /* It answered nothing, but the count may have kept back a move that is due without it. */
            if (generation != swtor_mouse.generation) [controller swtorMouseSendDue];
        });
        return TRUE;
    }

    static double swtor_mouse_seconds(void)
    {
        return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
    }

    /* macdrv_set_mouse_capture_window on the calling thread, which waits for the main thread there */
    static void swtor_mouse_capture_took(double seconds)
    {
        unsigned int us = seconds * 1e6;

        if (us > __atomic_load_n(&swtor_mouse_capture_us, __ATOMIC_SEQ_CST))
            __atomic_store_n(&swtor_mouse_capture_us, us, __ATOMIC_SEQ_CST);
    }
