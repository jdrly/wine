/*
 * Mac driver: where a process's icon in the Dock and Cmd+Tab comes from
 *
 * GW2 on Mac (jdrly/gw2-on-mac#559). Upstream takes the Windows icon out of the exe. It fills its
 * whole square, so macOS 26 and later show it larger than their own icons, and it replaces the
 * icon of the bundle the process runs from. With WINE_MAC_APP_ICON=bundle the process keeps the
 * bundle's, and with an absolute path it shows that file's image. window.c includes this once,
 * after its debug channel. tests/gw2/native/app_icon.c builds it into a native test.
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

#ifndef __WINE_MACDRV_APP_ICON_H
#define __WINE_MACDRV_APP_ICON_H

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* app_icon_file.h: false, with the icon as it was, when <path> has no image */
extern bool macdrv_set_application_icon_file(const char *path);

/* Whether WINE_MAC_APP_ICON has settled the icon. False when it is unset or empty, and also when
   its value can't be used, so that the process still gets the exe's. set_app_icon calls this once. */
static inline bool app_icon_settled(void)
{
    const char *value = getenv("WINE_MAC_APP_ICON");

    if (!value || !*value) return false;
    if (!strcmp(value, "bundle")) return true;
    if (*value != '/')
        ERR("WINE_MAC_APP_ICON=%s is neither bundle nor an absolute path, using the exe's icon\n", debugstr_a(value));
    else if (macdrv_set_application_icon_file(value))
        return true;
    else
        ERR("WINE_MAC_APP_ICON=%s has no image I can read, using the exe's icon\n", debugstr_a(value));
    return false;
}

#endif /* __WINE_MACDRV_APP_ICON_H */
