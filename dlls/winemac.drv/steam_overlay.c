/*
 * Mac driver: Steam's overlay in the game's window
 *
 * GW2 on Mac (jdrly/gw2-on-mac#636, docs/gw2/adr/0038). Steam puts its overlay's library into a
 * native game as it starts the game. Wine isn't started by Steam, so with WINE_MAC_STEAM_OVERLAY=1
 * I load the player's own copy myself, after the same checks gw2steamclient makes before it opens
 * Steam's client library: trust.c is compiled into both. Whatever fails, the game goes on without
 * the overlay, and the log has one word for the reason.
 *
 * tests/gw2/steamclient/fixture.c builds this file on Linux.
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

#if 0
#pragma makedep unix
#endif

#ifndef STEAM_FIXTURE
#include "config.h"
#endif

#if 0  /* makedep takes trust.c's "unixlib.h" for the driver's own, the compiler for gw2steamclient's */
#pragma makedep depend ../gw2steamclient/unixlib.h
#endif

/* before Wine's headers, whose macros the system's don't expect */
#include "../gw2steamclient/trust.c"

#include <dlfcn.h>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <mach-o/getsect.h>
#endif

#ifndef STEAM_FIXTURE
#include "windef.h"
#include "winbase.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(macdrv);
#endif

#include "steam_overlay.h"

struct interpose
{
    const void *replacement;
    const void *replacee;
};

static struct steam_trust *overlay_trust;  /* what was checked, NULL when there is nothing to load */
static bool overlay_ready;                 /* the library is loaded and may be announced */

static const char *reason_name( enum steam_reason reason )
{
    static const char * const names[] =
    {
#define X(name) #name,
        STEAM_REASONS(X)
#undef X
    };
    return names[reason];
}

/* What the interpose table of the library that starts at <image> has in place of <replacee>, NULL
 * when it has nothing or something outside that library */
static const void *find_replacement( const uint8_t *table, size_t size, const void *image, const void *replacee )
{
    struct interpose entry;
    Dl_info info;

    for (; size >= sizeof(entry); table += sizeof(entry), size -= sizeof(entry))
    {
        memcpy( &entry, table, sizeof(entry) );
        if (entry.replacee == replacee && dladdr( entry.replacement, &info ) && info.dli_fbase == image)
            return entry.replacement;
    }
    return NULL;
}

#ifdef __APPLE__

/* dyld applies an __interpose table only to a library that is there at launch. For one that comes
 * later I make the one call that starts the overlay: the game's first look at its run loop. No
 * source has this mode, so it returns at once. */
static bool announce( const char *path )
{
    static const char * const segments[] = { "__DATA", "__DATA_CONST", "__AUTH_CONST" };
    CFRunLoopRunResult (*run_in_mode)( CFRunLoopMode, CFTimeInterval, Boolean ) = NULL;
    const struct mach_header_64 *image = NULL;
    const uint8_t *table = NULL;
    unsigned long size = 0;
    const char *name;
    unsigned int i;

    for (i = 0; !image && i < _dyld_image_count(); i++)
        if ((name = _dyld_get_image_name( i )) && !strcmp( name, path ))
            image = (const struct mach_header_64 *)_dyld_get_image_header( i );
    if (!image) return false;
    for (i = 0; !table && i < sizeof(segments) / sizeof(segments[0]); i++)
        table = getsectiondata( image, segments[i], "__interpose", &size );
    if (table) run_in_mode = (void *)find_replacement( table, size, image, (const void *)CFRunLoopRunInMode );
    if (!run_in_mode) return false;
    run_in_mode( CFSTR("GW2OnMacSteamOverlay"), 0, false );
    return true;
}

#else
static bool announce( const char *path );  /* the fixture's */
#endif

/***********************************************************************
 *              steam_overlay_check
 *
 * Reads WINE_MAC_STEAM_OVERLAY and, with it on, checks the player's Steam.
 */
bool steam_overlay_check(void)
{
    const char *value = getenv( "WINE_MAC_STEAM_OVERLAY" );
    enum steam_reason reason;
    struct steam_trust *trust;

    if (!value || !*value) return false;
    if (strcmp( value, "1" ))
    {
        ERR( "WINE_MAC_STEAM_OVERLAY is not 1, ignoring it\n" );
        return false;
    }
    if (!(trust = calloc( 1, sizeof(*trust) ))) reason = REASON_no_memory;
    else if (!(reason = steam_trust_check( trust, true ))) reason = steam_running_check( trust );
    if (!reason)
    {
        overlay_trust = trust;
        return true;
    }
    ERR( "no Steam overlay: %s\n", reason_name( reason ));
    free( trust );
    return false;
}

/***********************************************************************
 *              steam_overlay_load
 */
void steam_overlay_load(void)
{
    struct steam_trust *trust = overlay_trust;
    enum steam_reason reason = REASON_ok;

    if (!trust) return;
    if (!steam_trust_images( trust )) reason = REASON_unexpected_image;
    else if (!steam_trust_unchanged( trust )) reason = REASON_changed_during_check;
    else
    {
        /* Steam takes the app from the environment when it didn't start the program itself */
        setenv( "SteamAppId", "1284210", 1 );
        setenv( "SteamGameId", "1284210", 1 );
        setenv( "SteamOverlayGameId", "1284210", 1 );
        if (!dlopen( trust->renderer, RTLD_NOW | RTLD_GLOBAL )) reason = REASON_dlopen_failed;
        else if (!steam_trust_images( trust ) || !steam_trust_unchanged( trust )) reason = REASON_unexpected_image;
    }
    if (reason) ERR( "no Steam overlay: %s\n", reason_name( reason ));
    else overlay_ready = true;
}

/***********************************************************************
 *              steam_overlay_announce
 */
void steam_overlay_announce(void)
{
    if (overlay_ready)
    {
        if (announce( overlay_trust->renderer )) TRACE( "Steam's overlay is loaded\n" );
        else ERR( "no Steam overlay: %s\n", reason_name( REASON_export_missing ));
    }
    free( overlay_trust );
    overlay_trust = NULL;
    overlay_ready = false;
}
