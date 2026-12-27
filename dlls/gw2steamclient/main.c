/*
 * GW2 on Mac: the macOS Steam client for GW2's own steam_api64.dll (jdrly/gw2-on-mac#627)
 *
 * GW2's Steam library loads the DLL that HKCU\Software\Valve\Steam\ActiveProcess names in
 * SteamClientDll64. Named there, this one answers with the player's macOS Steam instead of a Windows
 * one. It has the few methods GW2 uses, written for that purpose. Everything native happens on one
 * thread of the unix side (session.c).
 *
 * This side has the Windows calling convention, runs what belongs on the guest's threads, and lends
 * the callbacks from memory of its own. The caller writes to that memory: it clears a callback after
 * it has run the handlers.
 *
 * Nothing here logs a ticket, a Steam ID, a handle or an order. docs/gw2/adr/0037 has the design.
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

#include <stdarg.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "wine/debug.h"
#include "wine/unixlib.h"

#include "unixlib.h"

WINE_DEFAULT_DEBUG_CHANNEL(gw2steam);

/* what Steam's methods return as a C++ bool, one byte */
typedef unsigned char steam_bool;

struct callback_message
{
    int   user;
    int   id;
    void *data;
    int   size;
};
C_ASSERT( sizeof(struct callback_message) == (sizeof(void *) == 8 ? 24 : 16) );

struct iface
{
    void * const *vtbl;
};

/* More than any of these interfaces has, so a method I don't know is a warning and never a call into
 * nothing */
#define SLOT_COUNT 64

static void *client_vtbl[SLOT_COUNT], *user_vtbl[SLOT_COUNT], *utils_vtbl[SLOT_COUNT], *apps_vtbl[SLOT_COUNT];
static struct iface client_iface = { client_vtbl };
static struct iface user_iface   = { user_vtbl };
static struct iface utils_iface  = { utils_vtbl };
static struct iface apps_iface   = { apps_vtbl };

static const struct steam_shared *shared;
static HMODULE module;

/* the session's handles, for the calls the game makes on every frame */
static LONG current_pipe, current_user;

/* the guest's function that says whether a callback ID has a handler */
static UINT (WINAPI *callback_registered)( int id );

/* The one callback the guest has at a time. event_leased in session.c guards it. */
static union
{
    UINT64 align;
    BYTE   data[64];
} lease;
C_ASSERT( sizeof(((struct steam_event *)0)->data) <= sizeof(lease) );

static const char *reason_name( int reason )
{
    static const char * const names[] =
    {
#define X(name) #name,
        STEAM_REASONS(X)
#undef X
    };
    return reason >= 0 && reason < ARRAY_SIZE(names) ? names[reason] : "unknown";
}

static UINT64 call_steam( enum steam_op op, int pipe, int user, UINT arg, const char *version )
{
    struct steam_call_params params = { op, pipe, user, arg, version };

    if (WINE_UNIX_CALL( unix_call, &params )) return 0;
    if (params.reason)
    {
        if (op == OP_CREATE_PIPE || op == OP_CONNECT_USER) ERR( "no Steam session: %s\n", reason_name( params.reason ));
        else WARN( "operation %d: %s\n", op, reason_name( params.reason ));
    }
    return params.result;
}

/***********************************************************************
 * Methods GW2 isn't known to call
 */

static UINT64 unsupported( struct iface *iface, int slot )
{
    static struct iface * const ifaces[] = { &client_iface, &user_iface, &utils_iface, &apps_iface };
    static const char * const names[] = { STEAM_CLIENT_VERSION, STEAM_USER_VERSION, STEAM_UTILS_VERSION, STEAM_APPS_VERSION };
    static LONG logged[ARRAY_SIZE(ifaces)][SLOT_COUNT];
    int i;

    for (i = 0; i < ARRAY_SIZE(ifaces); i++)
        if (iface == ifaces[i] && !InterlockedExchange( &logged[i][slot], 1 ))
            FIXME( "%s method %d isn't supported\n", names[i], slot );
    return 0;
}

#define SLOTS8(X,n)  X(n##0) X(n##1) X(n##2) X(n##3) X(n##4) X(n##5) X(n##6) X(n##7)
#define SLOTS64(X) \
    SLOTS8(X,00) SLOTS8(X,01) SLOTS8(X,02) SLOTS8(X,03) SLOTS8(X,04) SLOTS8(X,05) SLOTS8(X,06) SLOTS8(X,07)
/* the numbers are octal */
#define X(n) static UINT64 WINAPI unsupported_##n( struct iface *iface ) { return unsupported( iface, n ); }
SLOTS64(X)
#undef X
static void * const unsupported_slots[] =
{
#define X(n) unsupported_##n,
    SLOTS64(X)
#undef X
};
C_ASSERT( ARRAY_SIZE(unsupported_slots) == SLOT_COUNT );

/***********************************************************************
 * SteamUser023
 */

static int WINAPI user_GetHSteamUser( struct iface *iface )
{
    return current_user;
}

static steam_bool WINAPI user_BLoggedOn( struct iface *iface )
{
    return !!call_steam( OP_LOGGED_ON, 0, 0, 0, NULL );
}

/* A Steam ID is a C++ class, which Windows returns through a pointer the caller passes, also from a
 * method and whatever its size */
static UINT64 * WINAPI user_GetSteamID( struct iface *iface, UINT64 *ret )
{
    *ret = call_steam( OP_STEAM_ID, 0, 0, 0, NULL );
    return ret;
}

/* GW2 waits for callback 163 without a limit once it has a handle. So the wait with a limit is in
 * here: a handle goes out only with its genuine 163 in the queue, and otherwise it is 0, which is
 * Steam's own answer for a ticket it couldn't issue. */
static UINT WINAPI user_GetAuthSessionTicket( struct iface *iface, void *buffer, int capacity, UINT *length,
                                              const void *identity )
{
    struct steam_ticket_params params = { 0 };

    if (length) *length = 0;
    if (!buffer || !length || capacity <= 0) return 0;
    if (identity)
    {
        FIXME( "a ticket for a named service isn't supported\n" );
        return 0;
    }
    params.capacity = min( capacity, STEAM_TICKET_MAX );
    /* also faults here, and not on the unix side, when the caller can't write to it */
    memset( buffer, 0, params.capacity );
    params.buffer = buffer;
    params.thread = GetCurrentThreadId();
    if (WINE_UNIX_CALL( unix_get_ticket, &params )) return 0;
    if (params.reason)
    {
        ERR( "no ticket: %s\n", reason_name( params.reason ));
        return 0;
    }
    *length = params.length;
    return params.handle;
}

static void WINAPI user_CancelAuthTicket( struct iface *iface, UINT handle )
{
    call_steam( OP_CANCEL_TICKET, 0, 0, handle, NULL );
}

/***********************************************************************
 * SteamUtils010
 */

static UINT WINAPI utils_GetAppID( struct iface *iface )
{
    return call_steam( OP_APP_ID, 0, 0, 0, NULL );
}

/* The owner thread runs Steam's frame each time it polls, so the game's has nothing left to do */
static void WINAPI utils_RunFrame( struct iface *iface )
{
}

static steam_bool WINAPI utils_IsOverlayEnabled( struct iface *iface )
{
    return !!call_steam( OP_OVERLAY_ENABLED, 0, 0, 0, NULL );
}

/***********************************************************************
 * STEAMAPPS_INTERFACE_VERSION009
 */

static steam_bool WINAPI apps_BIsSubscribedApp( struct iface *iface, UINT app )
{
    return !!call_steam( OP_SUBSCRIBED, 0, 0, app, NULL );
}

/***********************************************************************
 * SteamClient023
 */

static int WINAPI client_CreateSteamPipe( struct iface *iface )
{
    int pipe = call_steam( OP_CREATE_PIPE, 0, 0, 0, NULL );

    if (pipe) InterlockedExchange( &current_pipe, pipe );
    return pipe;
}

static steam_bool WINAPI client_BReleaseSteamPipe( struct iface *iface, int pipe )
{
    if (pipe && pipe == current_pipe)
    {
        InterlockedExchange( &current_user, 0 );
        InterlockedExchange( &current_pipe, 0 );
    }
    return !!call_steam( OP_RELEASE_PIPE, pipe, 0, 0, NULL );
}

static int WINAPI client_ConnectToGlobalUser( struct iface *iface, int pipe )
{
    int user = call_steam( OP_CONNECT_USER, pipe, 0, 0, NULL );

    if (user) InterlockedExchange( &current_user, user );
    return user;
}

static void WINAPI client_ReleaseUser( struct iface *iface, int pipe, int user )
{
    if (user && user == current_user) InterlockedExchange( &current_user, 0 );
    call_steam( OP_RELEASE_USER, pipe, user, 0, NULL );
}

static BOOL is_session( int user, int pipe )
{
    return user && pipe && user == current_user && pipe == current_pipe;
}

/* The game's library passes these two the other way round when it starts, and the right way
 * elsewhere. My two numbers always differ, so the pair is accepted in either order, here only. */
static struct iface * WINAPI client_GetISteamUser( struct iface *iface, int user, int pipe, const char *version )
{
    if (!version || strcmp( version, STEAM_USER_VERSION )) return NULL;
    return is_session( user, pipe ) || is_session( pipe, user ) ? &user_iface : NULL;
}

static struct iface * WINAPI client_GetISteamUtils( struct iface *iface, int pipe, const char *version )
{
    if (!version || strcmp( version, STEAM_UTILS_VERSION )) return NULL;
    return is_session( current_user, pipe ) ? &utils_iface : NULL;
}

static struct iface * WINAPI client_GetISteamApps( struct iface *iface, int user, int pipe, const char *version )
{
    if (!version || strcmp( version, STEAM_APPS_VERSION )) return NULL;
    return is_session( user, pipe ) ? &apps_iface : NULL;
}

static struct iface * WINAPI client_GetISteamGenericInterface( struct iface *iface, int user, int pipe,
                                                               const char *version )
{
    if (!version) return NULL;
    /* asked for on every frame. Without them the caller skips their frames, and GW2 uses neither. */
    if (!strcmp( version, "SteamInput006" ) || !strcmp( version, "SteamController008" )) return NULL;
    if (!strcmp( version, STEAM_UTILS_VERSION )) return client_GetISteamUtils( iface, pipe, version );
    if (!strcmp( version, STEAM_USER_VERSION )) return is_session( user, pipe ) ? &user_iface : NULL;
    if (!strcmp( version, STEAM_APPS_VERSION )) return client_GetISteamApps( iface, user, pipe, version );
    FIXME( "%s isn't supported\n", debugstr_a( version ));
    return NULL;
}

static steam_bool WINAPI client_BShutdownIfAllPipesClosed( struct iface *iface )
{
    return !!call_steam( OP_NO_PIPE, 0, 0, 0, NULL );
}

/* The function is the guest's, so it stays on this side and never reaches the unix one */
static void WINAPI client_SetCallbackRegistered( struct iface *iface, void *func )
{
    InterlockedExchangePointer( (void **)&callback_registered, func );
}

static void init_vtbls(void)
{
    memcpy( client_vtbl, unsupported_slots, sizeof(client_vtbl) );
    memcpy( user_vtbl, unsupported_slots, sizeof(user_vtbl) );
    memcpy( utils_vtbl, unsupported_slots, sizeof(utils_vtbl) );
    memcpy( apps_vtbl, unsupported_slots, sizeof(apps_vtbl) );

    client_vtbl[0]  = client_CreateSteamPipe;
    client_vtbl[1]  = client_BReleaseSteamPipe;
    client_vtbl[2]  = client_ConnectToGlobalUser;
    client_vtbl[4]  = client_ReleaseUser;
    client_vtbl[5]  = client_GetISteamUser;
    client_vtbl[9]  = client_GetISteamUtils;
    client_vtbl[12] = client_GetISteamGenericInterface;
    client_vtbl[15] = client_GetISteamApps;
    client_vtbl[22] = client_BShutdownIfAllPipesClosed;
    client_vtbl[30] = client_SetCallbackRegistered;

    user_vtbl[0]  = user_GetHSteamUser;
    user_vtbl[1]  = user_BLoggedOn;
    user_vtbl[2]  = user_GetSteamID;
    user_vtbl[13] = user_GetAuthSessionTicket;
    user_vtbl[17] = user_CancelAuthTicket;

    utils_vtbl[9]  = utils_GetAppID;
    utils_vtbl[14] = utils_RunFrame;
    utils_vtbl[17] = utils_IsOverlayEnabled;

    apps_vtbl[6] = apps_BIsSubscribedApp;
}

/***********************************************************************
 *           CreateInterface (gw2steamclient.@)
 */
void * CDECL CreateInterface( const char *version, int *code )
{
    struct steam_call_params params = { OP_LOAD };
    HMODULE pinned;

    if (code) *code = 1;
    /* The library also asks for SteamClient017, whose methods I don't have. It does without. */
    if (!version || strcmp( version, STEAM_CLIENT_VERSION ))
    {
        TRACE( "%s: no\n", debugstr_a( version ));
        return NULL;
    }
    /* the owner thread never ends, so its code can't go. SteamAPI_Shutdown frees this DLL. */
    if (!GetModuleHandleExW( GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                             (const WCHAR *)module, &pinned )) return NULL;
    if (WINE_UNIX_CALL( unix_call, &params )) return NULL;
    if (params.reason)
    {
        ERR( "Steam can't be used: %s\n", reason_name( params.reason ));
        return NULL;
    }
    if (code) *code = 0;
    return &client_iface;
}

/***********************************************************************
 *           Steam_BGetCallback (gw2steamclient.@)
 */
steam_bool CDECL Steam_BGetCallback( int pipe, struct callback_message *message, int *call )
{
    static LONG logged_rejected;
    UINT (WINAPI *registered)( int id );
    struct steam_event_params params = { pipe, GetCurrentThreadId() };
    int rejected = __atomic_load_n( &shared->rejected, __ATOMIC_RELAXED );

    if (rejected != logged_rejected && InterlockedExchange( &logged_rejected, rejected ) != rejected)
        ERR( "refused %d callbacks whose layout I don't know\n", rejected );
    if (!message || !__atomic_load_n( &shared->queued, __ATOMIC_ACQUIRE )) return FALSE;

    if (WINE_UNIX_CALL( unix_peek_event, &params )) return FALSE;
    /* The function takes the library's own lock, so I call it with none of mine held. Without a
     * handler the callback would be used up, and GW2 would wait for it for good. */
    if (params.event.id == CALLBACK_AUTH_TICKET &&
        (registered = InterlockedCompareExchangePointer( (void **)&callback_registered, NULL, NULL )) &&
        !registered( CALLBACK_AUTH_TICKET )) return FALSE;
    if (WINE_UNIX_CALL( unix_take_event, &params )) return FALSE;

    memset( &lease, 0, sizeof(lease) );
    memcpy( lease.data, params.event.data, params.event.size );
    memset( message, 0, sizeof(*message) );
    message->user = params.event.user;
    message->id   = params.event.id;
    message->data = lease.data;
    message->size = params.event.size;
    if (call) *call = params.event.call;
    TRACE( "callback %d, %d bytes\n", message->id, message->size );
    return TRUE;
}

/***********************************************************************
 *           Steam_FreeLastCallback (gw2steamclient.@)
 */
steam_bool CDECL Steam_FreeLastCallback( int pipe )
{
    return !WINE_UNIX_CALL( unix_free_event, &pipe );
}

/***********************************************************************
 *           Steam_GetAPICallResult (gw2steamclient.@)
 *
 * None of the methods here starts a call that has a result.
 */
steam_bool CDECL Steam_GetAPICallResult( int pipe, UINT64 call, void *result, int size, int id, steam_bool *failed )
{
    if (failed) *failed = FALSE;
    return FALSE;
}

/***********************************************************************
 *           Steam_IsKnownInterface (gw2steamclient.@)
 */
steam_bool CDECL Steam_IsKnownInterface( const char *version )
{
    return version && call_steam( OP_KNOWN_VERSION, 0, 0, 0, version );
}

/***********************************************************************
 *           Steam_NotifyMissingInterface (gw2steamclient.@)
 */
void CDECL Steam_NotifyMissingInterface( int pipe, const char *version )
{
    ERR( "%s is missing: this GW2 needs another version of this DLL, or of Steam\n", debugstr_a( version ));
}

/***********************************************************************
 *           Steam_ReleaseThreadLocalMemory (gw2steamclient.@)
 *
 * The guest's threads never enter Steam, so it keeps no memory for them. The owner frees its own.
 */
void CDECL Steam_ReleaseThreadLocalMemory( int thread_exit )
{
}

/***********************************************************************
 *           DllMain
 */
BOOL WINAPI DllMain( HINSTANCE instance, DWORD reason, void *reserved )
{
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
        module = instance;
        DisableThreadLibraryCalls( instance );
        if (__wine_init_unix_call() || WINE_UNIX_CALL( unix_attach, &shared )) return FALSE;
        init_vtbls();
        break;
    case DLL_PROCESS_DETACH:
        if (reserved) WINE_UNIX_CALL( unix_detach, NULL );
        break;
    }
    return TRUE;
}
