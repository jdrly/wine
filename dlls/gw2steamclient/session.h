/*
 * GW2 on Mac: the unix side of gw2steamclient (jdrly/gw2-on-mac#627)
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

#ifndef __WINE_GW2STEAMCLIENT_SESSION_H
#define __WINE_GW2STEAMCLIENT_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>
#include <time.h>

#include "unixlib.h"

/* session.c, called on the guest's threads */
extern struct steam_shared steam_shared;
extern void steam_call( struct steam_call_params *params );
extern void steam_get_ticket( struct steam_ticket_params *params );
extern bool steam_peek_event( struct steam_event_params *params );
extern bool steam_take_event( struct steam_event_params *params );
extern bool steam_free_event( int32_t pipe );
extern void steam_process_exit(void);

/* trust.c, called on the owner thread only, and in the Mac driver as it starts */
struct steam_trust
{
    char app[1024];
    char dir[1024];
    char client[1024];
    char renderer[1024];     /* the overlay's library, empty when it wasn't checked */
    char codesign[1024];
    unsigned int objects;    /* how many of trust.c's objects[] were checked */
    unsigned int count;
    struct { char path[1024]; struct stat st; } marks[16];
};
extern enum steam_reason steam_trust_check( struct steam_trust *trust, bool overlay );
extern bool steam_trust_unchanged( const struct steam_trust *trust );
extern bool steam_trust_images( const struct steam_trust *trust );
extern bool steam_overlay_loaded(void);
extern enum steam_reason steam_running_check( const struct steam_trust *trust );

static inline int64_t steam_now_ms(void)
{
    struct timespec ts;

    clock_gettime( CLOCK_MONOTONIC, &ts );
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

#endif /* __WINE_GW2STEAMCLIENT_SESSION_H */
