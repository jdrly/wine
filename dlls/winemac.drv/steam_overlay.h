/*
 * Mac driver: Steam's overlay in the game's window
 *
 * GW2 on Mac (jdrly/gw2-on-mac#636, docs/gw2/adr/0038). cocoa_main.m calls these three, in this
 * order. Without WINE_MAC_STEAM_OVERLAY=1 the first does nothing, and then neither do the others.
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

#ifndef __WINE_MACDRV_STEAM_OVERLAY_H
#define __WINE_MACDRV_STEAM_OVERLAY_H

#include <stdbool.h>

/* On the thread that starts the driver, before the main thread gets to work. Says whether there is
 * an overlay to load. */
extern bool steam_overlay_check(void);
/* On the main thread, before there is an NSApplication */
extern void steam_overlay_load(void);
/* On the main thread, right after the NSApplication is made and before the first Metal view */
extern void steam_overlay_announce(void);

#endif /* __WINE_MACDRV_STEAM_OVERLAY_H */
