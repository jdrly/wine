/*
 * Mac driver: which windows above the game's fullscreen Space the pointer looks through
 *
 * macOS keeps invisible windows along the top of a fullscreen Space (docs/gw2/adr/0026). The driver took
 * one of those for the window under the pointer, so there was no Wine window there, and the arrow
 * replaced the game's cursor. This header has the decision, without a Wine or Cocoa type, so
 * tests/gw2/native/mouse_replay.c builds it into a native test. nativefs_app_methods.h collects the facts.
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

#ifndef __WINE_MACDRV_NATIVEFS_POINTER_H
#define __WINE_MACDRV_NATIVEFS_POINTER_H

#include <stdbool.h>

/* a bound on the windows looked through at one point */
#define NFS_POINTER_MAX_SKIPS 16

struct nfs_pointer_scene
{
    bool app_active;
    bool menu_bar_gone;  /* the presentation is fullscreen with HideMenuBar, as only the driver's Space
                            has it. The bar can't drop down then */
    bool game_below;     /* a Wine window in fullscreen on the active Space covers the point */
    bool tracking;       /* a menu or a drag has the mouse */
    bool modal;          /* a modal window is up */
};

struct nfs_pointer_window
{
    bool own;      /* of this process, and no WineWindow */
    bool chrome;   /* own: AppKit's NSToolbarFullScreenWindow */
    bool dialog;   /* own: a panel, a sheet, the key window, or as high as a menu */
    bool clear;    /* another process's: its opacity is 0 */
    bool has_app;  /* another process's: that process is an application, and not the window server */
};

/* Whether anything may be looked through at all */
static inline bool nfs_pointer_looks_through(const struct nfs_pointer_scene *scene)
{
    return scene->app_active && scene->menu_bar_gone && scene->game_below && !scene->tracking && !scene->modal;
}

/* Whether the pointer looks through this window, which isn't a WineWindow */
static inline bool nfs_pointer_skips(const struct nfs_pointer_window *window)
{
    if (window->own) return window->chrome || !window->dialog;
    return window->clear || !window->has_app;
}

#endif /* __WINE_MACDRV_NATIVEFS_POINTER_H */
