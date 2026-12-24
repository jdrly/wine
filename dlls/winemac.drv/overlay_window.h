/*
 * Mac driver: click-through overlay windows with a see-through Metal view
 *
 * GW2 on Mac (jdrly/gw2-on-mac#592). An overlay such as Blish HUD's is a top-level window with both
 * WS_EX_LAYERED and WS_EX_TRANSPARENT that draws with Direct3D. On Windows the mouse goes through
 * it to whatever is below, other programs included, and what it leaves clear shows the window
 * below. window.c includes this for sync_window_overlay(), and cocoa_window.m once, after
 * WineWindow's class extension, for the rest. A window that never had both styles never gets past
 * the first test of any of it.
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

#ifndef __WINE_MACDRV_OVERLAY_WINDOW_H
#define __WINE_MACDRV_OVERLAY_WINDOW_H

extern void macdrv_set_cocoa_window_overlay(WineWindow *window, bool click_through, bool overlay);

#ifndef __OBJC__

/***********************************************************************
 *              sync_window_overlay
 *
 * Tell the Cocoa window whether the mouse goes through it, for which the
 * server takes both styles too, and whether it also has the attributes of
 * SetLayeredWindowAttributes.  The content UpdateLayeredWindow gives a
 * window has to stay in view, so such a window is click-through only.
 */
static void sync_window_overlay(struct macdrv_win_data *data)
{
    DWORD ex_style = NtUserGetWindowLongW(data->hwnd, GWL_EXSTYLE);
    bool click_through = (ex_style & WS_EX_LAYERED) && (ex_style & WS_EX_TRANSPARENT);

    macdrv_set_cocoa_window_overlay(data->cocoa_window, click_through,
                                    click_through && data->layered && !data->ulw_layered);
}

#else  /* __OBJC__ */

@interface WineWindow ()

@property (nonatomic) BOOL clickThrough;  /* has both styles */
@property (nonatomic) BOOL overlay;       /* ... and SetLayeredWindowAttributes' attributes */
@property (nonatomic) BOOL overlayClear;  /* ... and a Metal view: only that view shows */

    - (void) checkTransparency;

@end


@implementation WineMetalView (WineOverlay)

    /* Only an overlay's layer has no background color, so this leaves the
       layer of any other window alone. */
    - (void) updateOverlay
    {
        CALayer* layer = [self layer];
        BOOL clear = ((WineWindow*)[self window]).overlay;

        /* AppKit may have made a clear layer opaque again */
        if (!clear && layer.backgroundColor) return;
        layer.backgroundColor = clear ? NULL : CGColorGetConstantColor(kCGColorBlack);
        layer.opaque = !clear;
    }

    - (void) viewDidMoveToWindow
    {
        [super viewDidMoveToWindow];
        [self updateOverlay];
    }

@end


/* Bring every Metal view below a view in line with its window, and return one that isn't hidden,
   nil when there is none.  A hidden client view doesn't hide its Metal view here: a GDI flush hides
   it until the next present, and the window must not turn black for that long. */
static WineMetalView* overlay_update_metal_views(NSView* view)
{
    WineMetalView* found = nil;
    /* already NO while the last Metal view is being removed */
    BOOL counts = [view isKindOfClass:[WineContentView class]] && [(WineContentView*)view hasMetalView];

    for (NSView* subview in [view subviews])
    {
        WineMetalView* metalView;

        if ([subview isKindOfClass:[WineMetalView class]])
        {
            [(WineMetalView*)subview updateOverlay];
            metalView = (counts && ![subview isHidden]) ? (WineMetalView*)subview : nil;
        }
        else
            metalView = overlay_update_metal_views(subview);
        if (!found) found = metalView;
    }
    return found;
}


@implementation WineWindow (WineOverlay)

    - (void) updateOverlay:(BOOL)changed
    {
        WineMetalView* metalView = overlay_update_metal_views([self contentView]);
        BOOL clear = self.overlay && metalView;

        if (self.overlayClear != clear)
        {
            self.overlayClear = clear;
            [[self contentView] setNeedsDisplay:YES];
            [self checkTransparency];
            changed = YES;
        }

        /* what Cocoa has, not what I asked for: tests/gw2/winemac.zsh reads this line */
        if (changed)
            TRACE("overlay win %p/%p click_through=%d clear=%d ignores_mouse=%d opaque=%d metal_opaque=%d\n",
                  self.hwnd, self, self.clickThrough, clear, [self ignoresMouseEvents], [self isOpaque],
                  metalView ? ([metalView isOpaque] || [[metalView layer] isOpaque]) : -1);
    }

    - (void) setClickThrough:(BOOL)clickThrough overlay:(BOOL)overlay
    {
        BOOL changed = self.clickThrough != clickThrough;

        self.overlay = overlay;
        if (changed)
        {
            self.clickThrough = clickThrough;
            /* Once this was called, AppKit no longer lets clicks through a window's clear pixels
               by itself, so it is only called for a window that has or had both styles. */
            [self setIgnoresMouseEvents:clickThrough];
            /* an ordinary window now, which gives its process a Dock tile */
            if (!clickThrough && [self isVisible])
                [[WineApplicationController sharedController] transformProcessToForeground:NO];
        }
        [self updateOverlay:changed];
    }

    /* A Metal view or a client view came, went, or was hidden or shown.  This is called while AppKit
       is still adding or removing the view, when the view may have no window yet and its layer isn't
       settled, so the update waits until AppKit is done. */
    - (void) overlayViewsChanged
    {
        if (!self.overlay) return;
        dispatch_async(dispatch_get_main_queue(), ^{
            if (self.overlay && !self.closing)
                [self updateOverlay:NO];
        });
    }

    /* orderBelow:orAbove:activate: returns whether the window is click-through, which must neither
       activate its process nor give it a Dock tile.  It still needs what the driver does for a
       process with a Dock tile against App Nap. */
    - (BOOL) overlayOrderIn
    {
        static BOOL awake;

        if (!self.clickThrough) return NO;

        if ([NSApp isHidden])
            [NSApp unhideWithoutActivation];
        if (!awake && !enable_app_nap)
        {
            awake = YES;
            [[[NSProcessInfo processInfo] beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep
                                                            reason:@"Running Windows program"] retain]; // intentional leak
        }
        return YES;
    }

@end


/***********************************************************************
 *              macdrv_set_cocoa_window_overlay
 *
 * Only this changes the two properties, and its callers hold the window
 * data lock, so it can read them here.  Any other window costs no call to
 * the main thread.
 */
void macdrv_set_cocoa_window_overlay(WineWindow *window, bool click_through, bool overlay)
{
@autoreleasepool
{
    if (window.clickThrough == click_through && window.overlay == overlay) return;

    OnMainThread(^{
        [window setClickThrough:click_through overlay:overlay];
    });
}
}

#endif /* __OBJC__ */

#endif /* __WINE_MACDRV_OVERLAY_WINDOW_H */
