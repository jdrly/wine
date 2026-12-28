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

    static bool swtor_mouse_relative;        /* relative mode is on; other threads read it */
    static int swtor_mouse_queued;           /* SetCursorPos calls the main thread hasn't taken yet */
    static CGPoint swtor_mouse_position;     /* the Windows cursor in relative mode, y down, in points */
    static struct swtor_mouse_look swtor_mouse_look;     /* the movement not sent yet */
    static HWND swtor_mouse_hwnd;            /* the window it is for */
    static NSTimeInterval swtor_mouse_time;  /* its last event's timestamp */
    static BOOL swtor_mouse_timer;           /* a swtorMouseSendDue is on its way */
    static CGPoint swtor_mouse_before_warp;
    static CGPoint swtor_mouse_warped;       /* how far warps moved the cursor since the last mouse move */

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

    /* The event tap's clipping has the mouse and the cursor apart itself. */
    - (BOOL) swtorMouseWantsRelative
    {
        return clientWantsCursorHidden && lastTargetWindow && [NSApp isActive] &&
               [lastTargetWindow isVisible] && [lastTargetWindow isOnActiveSpace] &&
               ![windowsBeingDragged count] &&
               !(self.clippingCursor && [clipCursorHandler isKindOfClass:[WineEventTapClipCursorHandler class]]);
    }

    - (void) swtorMouseBegin
    {
        if (CGAssociateMouseAndMouseCursorPosition(false) != kCGErrorSuccess) return;

        TRACE("relative mode begins\n");
        swtor_mouse_position = [self swtorMouseLocation];
        memset(&swtor_mouse_look, 0, sizeof(swtor_mouse_look));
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
        if (!swtor_mouse_take_move(&swtor_mouse_look, [[NSProcessInfo processInfo] systemUptime], &x, &y)) return;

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
        NSTimeInterval now = [[NSProcessInfo processInfo] systemUptime];
        double left;

        if (!swtor_mouse_relative) return;
        if (swtor_mouse_due(&swtor_mouse_look, __atomic_load_n(&swtor_mouse_queued, __ATOMIC_SEQ_CST), now))
        {
            [self swtorMouseSend];
            return;
        }

        /* a queued SetCursorPos sends the rest itself, so it needs no timer */
        left = swtor_mouse_hold_left(&swtor_mouse_look, now);
        if (left <= 0 || swtor_mouse_timer) return;
        swtor_mouse_timer = TRUE;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(left * NSEC_PER_SEC)),
                       dispatch_get_main_queue(), ^{
            swtor_mouse_timer = FALSE;
            if (fabs(swtor_mouse_look.sum_x) >= 1 || fabs(swtor_mouse_look.sum_y) >= 1)
                [self swtorMouseSendDue];
        });
    }

    /* Gives the pointer back, where the Windows cursor is. Safe to call at any time. */
    - (void) swtorMouseEnd
    {
        if (!swtor_mouse_relative) return;

        TRACE("relative mode ends\n");
        /* ahead of the warp, which goes where this move leaves the Windows cursor */
        [self swtorMouseSend];
        [self swtorMouseWillWarp];
        /* the interval as in setCursorPosition: */
        CGSetLocalEventsSuppressionInterval(0);
        if (CGWarpMouseCursorPosition(swtor_mouse_position) == kCGErrorSuccess)
            [self swtorMouseDidWarp:swtor_mouse_position];
        CGSetLocalEventsSuppressionInterval(0.25);
        CGAssociateMouseAndMouseCursorPosition(true);
        lastSetCursorPositionTime = [[NSProcessInfo processInfo] systemUptime];
        forceNextMouseMoveAbsolute = TRUE;
        /* after the warp, so that a thread that reads it finds the cursor in place */
        __atomic_store_n(&swtor_mouse_relative, false, __ATOMIC_SEQ_CST);
    }

    - (void) swtorMouseUpdate
    {
        BOOL want;

        /* A warp brings the pointer over a window without a mouse move, so the program can hide the
           cursor before the driver knows the window. */
        if (!lastTargetWindow && clientWantsCursorHidden && [NSApp isActive] &&
            (lastTargetWindow = [self wineWindowUnderPoint:[NSEvent mouseLocation]]))
            [self updateCursorLocationAssistance];

        want = [self swtorMouseWantsRelative];
        if (want && !swtor_mouse_relative) [self swtorMouseBegin];
        else if (!want) [self swtorMouseEnd];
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
       goes there when the mode ends. What the mouse moved since the last move goes out from there. */
    - (BOOL) swtorMouseTakesPosition:(CGPoint)pos
    {
        if (!swtor_mouse_relative) return FALSE;
        swtor_mouse_position = pos;
        /* with another call queued behind this one, the server's position is already that one's */
        if (__atomic_load_n(&swtor_mouse_queued, __ATOMIC_SEQ_CST) <= 1)
        {
            swtor_mouse_recentred(&swtor_mouse_look);
            [self swtorMouseSend];
        }
        return TRUE;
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
        swtor_mouse_add_move(&swtor_mouse_look, [event deltaX] - warped.x, [event deltaY] - warped.y,
                             retina_on ? 2 : 1, gcmouse_scale);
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
        if (!__atomic_load_n(&swtor_mouse_relative, __ATOMIC_SEQ_CST)) return FALSE;

        __atomic_add_fetch(&swtor_mouse_queued, 1, __ATOMIC_SEQ_CST);
        OnMainThreadAsync(^{
            @try
            {
                [[WineApplicationController sharedController] setCursorPosition:cgpoint_mac_from_win(pos)];
            }
            @finally
            {
                __atomic_sub_fetch(&swtor_mouse_queued, 1, __ATOMIC_SEQ_CST);
            }
        });
        return TRUE;
    }
