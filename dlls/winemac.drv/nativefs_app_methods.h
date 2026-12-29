/*
 * Mac driver: native fullscreen, WineApplicationController's methods
 *
 * cocoa_app.m includes this inside @implementation WineApplicationController (see nativefs_pointer.h and
 * docs/gw2/adr/0026). All of it runs on the main thread.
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

#include "nativefs_pointer.h"

    /* the windows the last nfsWindow:number:at: looked through, and the last one's class or owner */
    static int nfs_pointer_skipped;
    static const char* nfs_pointer_skipped_name = "";

    - (struct nfs_pointer_scene) nfsPointerSceneAt:(NSPoint)point
    {
        const NSApplicationPresentationOptions gone = NSApplicationPresentationFullScreen |
                                                      NSApplicationPresentationHideMenuBar;
        struct nfs_pointer_scene scene = {0};

        scene.app_active = [NSApp isActive];
        scene.menu_bar_gone = ([NSApp presentationOptions] & gone) == gone;
        scene.tracking = [[[NSRunLoop mainRunLoop] currentMode] isEqualToString:NSEventTrackingRunLoopMode];
        scene.modal = [NSApp modalWindow] != nil;
        for (NSWindow* window in [NSApp windows])
        {
            if ([window isKindOfClass:[WineWindow class]] && ([window styleMask] & NSWindowStyleMaskFullScreen) &&
                [window isVisible] && [window isOnActiveSpace] && NSMouseInRect(point, [window frame], NO))
            {
                scene.game_below = true;
                break;
            }
        }
        return scene;
    }

    - (struct nfs_pointer_window) nfsPointerWindow:(NSWindow*)window number:(NSInteger)number
    {
        struct nfs_pointer_window facts = {0};
        CFArrayRef list;
        NSDictionary* info;

        if (window)
        {
            facts.own = true;
            facts.chrome = [window isKindOfClass:NSClassFromString(@"NSToolbarFullScreenWindow")];
            facts.dialog = [window isKindOfClass:[NSPanel class]] || [window isSheet] || [window isKeyWindow] ||
                           [window level] >= NSPopUpMenuWindowLevel;
            return facts;
        }

        /* the owner and the opacity need no permission to record the screen */
        list = CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow, (CGWindowID)number);
        info = [(NSArray*)list firstObject];
        facts.has_app = !info || [NSRunningApplication runningApplicationWithProcessIdentifier:
                                     [info[(NSString*)kCGWindowOwnerPID] intValue]];
        facts.clear = info[(NSString*)kCGWindowAlpha] && [info[(NSString*)kCGWindowAlpha] doubleValue] <= 0;
        if (list) CFRelease(list);
        return facts;
    }

    /* wineWindowUnderPoint: <window> is the topmost window at the point, nil when it is another process's.
       Returns the Wine window below when nothing but macOS's own invisible windows is above it, and
       otherwise <window>. */
    - (WineWindow*) nfsWindow:(WineWindow*)window number:(NSInteger)number at:(NSPoint)point
    {
        NSWindow* below = window;
        struct nfs_pointer_scene scene;
        struct nfs_pointer_window facts;
        int skipped;

        nfs_pointer_skipped = 0;
        nfs_pointer_skipped_name = "";
        if ([window isKindOfClass:[WineWindow class]]) return window;
        scene = [self nfsPointerSceneAt:point];
        if (!nfs_pointer_looks_through(&scene)) return window;

        for (skipped = 0; skipped < NFS_POINTER_MAX_SKIPS && number > 0; skipped++)
        {
            facts = [self nfsPointerWindow:below number:number];
            if (!nfs_pointer_skips(&facts)) break;
            nfs_pointer_skipped_name = below ? object_getClassName(below) : "of another process";
            nfs_pointer_skipped = skipped + 1;

            number = [NSWindow windowNumberAtPoint:point belowWindowWithWindowNumber:number];
            below = [NSApp windowWithWindowNumber:number];
            if ([below isKindOfClass:[WineWindow class]]) return (WineWindow*)below;
        }
        return window;
    }

    /* warn+nativefs, after a request to become the active application. A game that stays inactive doesn't
       get its Space, so this says who is in front a second later, once for the requests in between. */
    - (void) nfsCheckActivation
    {
        static BOOL checking;

        if (checking) return;
        checking = TRUE;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            NSRunningApplication* front;

            checking = FALSE;
            if ([NSApp isActive]) return;
            front = [[NSWorkspace sharedWorkspace] frontmostApplication];
            fprintf(stderr, "warn:nativefs:tryToActivateIgnoringOtherApps NATIVEFS: still inactive, frontmost=%s pid=%d\n",
                    front.bundleIdentifier ? [front.bundleIdentifier UTF8String] : "(none)", front.processIdentifier);
        });
    }
