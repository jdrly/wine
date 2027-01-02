/*
 * Mac driver: the monitor below the camera housing
 *
 * GW2 on Mac (jdrly/gw2-on-mac#548). A fullscreen Space starts below the camera housing of a
 * notched display, and its window can't have the display's whole height. With MonitorBelowHousing
 * on, Windows is told a monitor that starts there too, so a game that sizes itself from its
 * monitor asks for the Space's own size. cocoa_display.m includes this once. The strip itself is
 * computed in nativefs.h.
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

#ifndef __WINE_MACDRV_NATIVEFS_DISPLAY_H
#define __WINE_MACDRV_NATIVEFS_DISPLAY_H

#include <pthread.h>

#include "nativefs.h"

/***********************************************************************
 *              macdrv_housing_strip
 */
int macdrv_housing_strip(unsigned int display, int width, int height, int strip)
{
    static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    static struct nfs_strips strips;

    if (!monitor_below_housing) return 0;
    pthread_mutex_lock(&mutex);
    strip = nfs_keep_strip(&strips, display, width, height, strip);
    pthread_mutex_unlock(&mutex);
    return strip;
}

/* The strip of a screen, in points. `display` is the display it stands for: itself, or one
   that mirrors it. */
static int nativefs_strip_of_screen(NSScreen* screen, CGDirectDisplayID display)
{
    NSRect frame = [screen frame];
    CGFloat safe_top;

    if (!monitor_below_housing) return 0;
    safe_top = fake_housing ? fake_housing : [screen safeAreaInsets].top;
    return macdrv_housing_strip(display, NSWidth(frame), NSHeight(frame),
                                nfs_housing_strip(safe_top, NSMaxY(frame) - NSMaxY([screen visibleFrame])));
}

/***********************************************************************
 *              macdrv_screen_frame
 */
NSRect macdrv_screen_frame(NSScreen* screen)
{
    NSRect frame = [screen frame];

    if (!monitor_below_housing || !screen) return frame;
    /* (Cocoa's rects start at the bottom: the top edge comes down) */
    frame.size.height -= nativefs_strip_of_screen(screen, [[screen deviceDescription][@"NSScreenNumber"] unsignedIntValue]);
    return frame;
}

/* macdrv_get_monitors: takes the screen's strip off the top of the monitor, whose rects are
   Wine's already */
static void nativefs_lower_monitor(struct macdrv_monitor* monitor, NSScreen* screen)
{
    int strip = cgsize_win_from_mac(CGSizeMake(0, nativefs_strip_of_screen(screen, monitor->id))).height;

    if (!strip) return;
    monitor->rc_monitor.origin.y += strip;
    monitor->rc_monitor.size.height -= strip;
    /* a menu bar that hides itself leaves the work area at the top */
    monitor->rc_work = CGRectIntersection(monitor->rc_work, monitor->rc_monitor);
}

#endif /* __WINE_MACDRV_NATIVEFS_DISPLAY_H */
