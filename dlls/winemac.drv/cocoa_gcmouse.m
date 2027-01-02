/*
 * MACDRV GameController mouse support
 *
 * Copyright 2026 Elvin Hayatov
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

#import "config.h"
#import "macdrv.h"
#import "gcmouse_scale.h"  /* jdrly/gw2-on-mac#59 */

#include <AvailabilityMacros.h>
#ifdef MAC_OS_VERSION_11_0
#import <AppKit/AppKit.h>
#import <GameController/GameController.h>


static NSMutableSet<GCMouse *> *configured_mice;
static unsigned int configured_count;  /* the same for other threads (docs/gw2/adr/0035) */


static void configure_mouse(GCMouse *mouse)
{
    __block double remainder_x = 0, remainder_y = 0;
    GCMouseInput *input;

    if (!mouse || [configured_mice containsObject:mouse]) return;

    if (!(input = [mouse mouseInput])) return;

    [input setMouseMovedHandler:^(GCMouseInput *input, float delta_x, float delta_y) {
        struct raw_mouse raw;
        int x, y;

        if (!gcmouse_take_report(&remainder_x, &remainder_y, delta_x, delta_y, gcmouse_scale, &x, &y)) return;
        raw.data[0].x = x;
        raw.data[0].y = y;
        raw.count = 1;
        macdrv_send_mouse_input(NULL, 0, 0, 0, 0, NtGetTickCount(), false, &raw);
    }];

    [configured_mice addObject:mouse];
    __atomic_store_n(&configured_count, [configured_mice count], __ATOMIC_SEQ_CST);
}


static void remove_mouse(GCMouse *mouse)
{
    if (!mouse || ![configured_mice containsObject:mouse]) return;

    [[mouse mouseInput] setMouseMovedHandler:nil];
    [configured_mice removeObject:mouse];
    __atomic_store_n(&configured_count, [configured_mice count], __ATOMIC_SEQ_CST);
}


static void start_gcmouse_input(void)
{
    NSNotificationCenter *center;
    GCMouse *mouse;

    if (@available(macOS 14.0, *))
    {
        center = [NSNotificationCenter defaultCenter];
        configured_mice = [[NSMutableSet alloc] init];

        [center addObserverForName:GCMouseDidConnectNotification
                            object:nil
                             queue:nil
                        usingBlock:^(NSNotification *notification) {
            configure_mouse([notification object]);
        }];
        [center addObserverForName:GCMouseDidDisconnectNotification
                            object:nil
                             queue:nil
                        usingBlock:^(NSNotification *notification) {
            remove_mouse([notification object]);
        }];

        for (mouse in [GCMouse mice])
            configure_mouse(mouse);
    }
}

#endif

void macdrv_start_gcmouse_input(void)
{
#ifdef MAC_OS_VERSION_11_0
    dispatch_async(dispatch_get_main_queue(), ^{ start_gcmouse_input(); });
#endif
}


bool macdrv_gcmouse_input_active(void)
{
#ifdef MAC_OS_VERSION_11_0
    return __atomic_load_n(&configured_count, __ATOMIC_SEQ_CST) != 0;
#else
    return false;
#endif
}
