/*
 * GW2 on Mac: what the two halves of gw2steamclient share (jdrly/gw2-on-mac#627)
 *
 * session.c includes this too, and the Linux fixtures build that without Wine's headers, so only
 * stdint types are used here. docs/gw2/adr/0037 has the design.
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

#ifndef __WINE_GW2STEAMCLIENT_UNIXLIB_H
#define __WINE_GW2STEAMCLIENT_UNIXLIB_H

#include <stdint.h>

#define STEAM_APP_ID          1284210
#define STEAM_TICKET_MAX      4096
#define STEAM_CLIENT_VERSION  "SteamClient023"
#define STEAM_USER_VERSION    "SteamUser023"
#define STEAM_UTILS_VERSION   "SteamUtils010"
#define STEAM_APPS_VERSION    "STEAMAPPS_INTERFACE_VERSION009"

enum steam_callback
{
    CALLBACK_SERVERS_DISCONNECTED = 103,
    CALLBACK_IPC_FAILURE          = 117,
    CALLBACK_MICRO_TXN            = 152,
    CALLBACK_AUTH_TICKET          = 163,
    CALLBACK_OVERLAY_ACTIVATED    = 331,
};

/* Why a call failed. Only these words are ever logged, never a path, a handle, a Steam ID, an
 * order or anything of a ticket. */
#define STEAM_REASONS(X) \
    X(ok) X(no_memory) X(no_thread) X(owner_stuck) X(timeout) \
    X(app_signature) X(library_folder) X(owner_or_mode) X(library_missing) X(dependency) \
    X(library_signature) X(changed_during_check) X(export_missing) \
    X(steam_not_running) X(steam_process_untrusted) X(dlopen_failed) X(unexpected_image) \
    X(client_missing) X(pipe_failed) X(user_failed) X(interface_missing) X(wrong_user) \
    X(wrong_app) X(not_logged_on) X(not_subscribed) X(bad_handle) X(unknown_version) \
    X(ticket_busy) X(ticket_invalid) X(ticket_refused) X(ticket_mismatch) X(disconnected)

enum steam_reason
{
#define X(name) REASON_##name,
    STEAM_REASONS(X)
#undef X
};

/* What the PE side reads on each tick without a call into the unix side */
struct steam_shared
{
    int32_t queued;      /* callbacks waiting in the queue */
    int32_t rejected;    /* callbacks of a known ID whose size or content I refused */
};

enum steam_op
{
    OP_LOAD,             /* check and open the library, and publish its functions */
    OP_CREATE_PIPE,
    OP_CONNECT_USER,
    OP_RELEASE_USER,
    OP_RELEASE_PIPE,
    OP_NO_PIPE,          /* whether every pipe is closed */
    OP_KNOWN_VERSION,
    OP_STEAM_ID,
    OP_LOGGED_ON,
    OP_CANCEL_TICKET,
    OP_APP_ID,
    OP_OVERLAY_ENABLED,
    OP_SUBSCRIBED,
    OP_TICKET,
};

/* pipe and user are always the guest's own values, never the native ones */
struct steam_call_params
{
    int32_t  op;
    int32_t  pipe;
    int32_t  user;
    uint32_t arg;
    const char *version;
    uint64_t result;
    int32_t  reason;
};

struct steam_ticket_params
{
    void    *buffer;     /* the caller has zeroed <capacity> bytes, which is at most STEAM_TICKET_MAX */
    int32_t  capacity;
    uint32_t thread;
    uint32_t length;
    uint32_t handle;
    int32_t  reason;
};

/* A callback in the guest's layout */
struct steam_event
{
    uint64_t serial;
    int32_t  user;
    int32_t  id;
    int32_t  call;
    int32_t  size;
    uint8_t  data[24];
};

struct steam_event_params
{
    int32_t  pipe;
    uint32_t thread;
    struct steam_event event;  /* unix_take_event: serial is unix_peek_event's */
};

enum steam_unix_funcs
{
    unix_attach,
    unix_detach,
    unix_call,
    unix_get_ticket,
    unix_peek_event,
    unix_take_event,
    unix_free_event,
    unix_funcs_count,
};

#endif /* __WINE_GW2STEAMCLIENT_UNIXLIB_H */
