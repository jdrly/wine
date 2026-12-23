/*
 * Mac driver: the application icon from a file
 *
 * GW2 on Mac (jdrly/gw2-on-mac#559). The Cocoa side of WINE_MAC_APP_ICON=/path (app_icon.h).
 * cocoa_app.m includes this once, and tests/gw2/native/app_icon.m builds it with AppKit alone.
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

#ifndef __WINE_MACDRV_APP_ICON_FILE_H
#define __WINE_MACDRV_APP_ICON_FILE_H

#include <unistd.h>

#include "app_icon.h"

/***********************************************************************
 *              macdrv_set_application_icon_file
 *
 * Set the application icon to the image in a file.  Returns false and
 * leaves the icon alone if the file can't be read or has no valid image.
 *
 * transformProcessToForeground: sets applicationIcon again when the process
 * gets its Dock tile, so it is kept as well as handed to NSApp.  The caller
 * is inside a pthread_once, so no query may run while it waits.
 */
bool macdrv_set_application_icon_file(const char *path)
{
    __block bool ret = false;

    if (access(path, R_OK)) return false;

    OnMainThreadWithoutQueries(^{
        CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8*)path, strlen(path), false);
        NSImage* image = url ? [[NSImage alloc] initWithContentsOfURL:(NSURL*)url] : nil;

        if ([image isValid])
        {
            [WineApplicationController sharedController].applicationIcon = image;
            if (NSApp) [NSApp setApplicationIconImage:image];
            ret = true;
        }
        [image release];
        if (url) CFRelease(url);
    });

    return ret;
}

#endif /* __WINE_MACDRV_APP_ICON_FILE_H */
