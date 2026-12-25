/*
 * GW2 on Mac: the native Steam session behind gw2steamclient (jdrly/gw2-on-mac#627)
 *
 * One native thread, the owner, makes every call into Steam's steamclient.dylib, from dlopen to the
 * last release. Wine doesn't know the thread, and it never runs guest code. The guest's threads
 * leave a request in a queue and wait for it with a deadline, holding no lock of Wine's. A request
 * whose caller has given up stays the owner's until the native call returns, and the owner then
 * undoes what the call did.
 *
 * Steam's callbacks are copied into the guest's layout while Steam lends them, freed once each, and
 * kept in order in a queue until the PE side takes them.
 *
 * Wine's debug functions need a Wine thread, so nothing here logs. A failure is a word of
 * STEAM_REASONS, which the PE side prints.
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

#ifndef _GNU_SOURCE
#define _GNU_SOURCE  /* dladdr */
#endif
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include "session.h"

/* The fixtures build this file with shorter times */
#ifndef STEAM_TICKET_MS
#define STEAM_TICKET_MS   30000
#endif
#ifndef STEAM_LOAD_MS
#define STEAM_LOAD_MS     30000  /* codesign reads the whole of Steam.app */
#endif
#ifndef STEAM_CALL_MS
#define STEAM_CALL_MS     5000
#endif
#define STEAM_EXIT_MS     1000
#define TICKET_BEAT_MS    10     /* how often I poll Steam while a ticket is pending */
#define IDLE_BEAT_MS      100    /* and otherwise */
#define PUMP_BATCH        64
#define QUEUE_SIZE        64

/* The versions this GW2 asks for at start. Another list means another Steam SDK, whose methods I
 * haven't checked, so any version not in here is unknown and GW2's login fails with an error. */
static const char * const manifest[] =
{
    "SteamUtils010",
    "SteamNetworkingUtils004",
    "STEAMAPPS_INTERFACE_VERSION009",
    "SteamController008",
    "SteamFriends018",
    "STEAMHTMLSURFACE_INTERFACE_VERSION_005",
    "STEAMHTTP_INTERFACE_VERSION003",
    "SteamInput006",
    "STEAMINVENTORY_INTERFACE_V003",
    "SteamMatchMakingServers002",
    "SteamMatchMaking009",
    "STEAMMUSIC_INTERFACE_VERSION001",
    "SteamNetworkingMessages002",
    "SteamNetworkingSockets012",
    "SteamNetworking006",
    "STEAMPARENTALSETTINGS_INTERFACE_VERSION001",
    "SteamParties002",
    "STEAMREMOTEPLAY_INTERFACE_VERSION004",
    "STEAMREMOTESTORAGE_INTERFACE_VERSION016",
    "STEAMSCREENSHOTS_INTERFACE_VERSION003",
    "STEAMUGC_INTERFACE_VERSION021",
    "STEAMUSERSTATS_INTERFACE_VERSION013",
    "SteamUser023",
    "STEAMVIDEO_INTERFACE_V007",
};
#define MANIFEST_COUNT (sizeof(manifest) / sizeof(manifest[0]))
_Static_assert( MANIFEST_COUNT == 24, "the list has 24 versions" );

/* macOS packs a callback message to 4 bytes */
#pragma pack(push,4)
struct native_message
{
    int32_t user;
    int32_t id;
    const uint8_t *data;
    int32_t size;
};
#pragma pack(pop)
_Static_assert( sizeof(struct native_message) == 20, "native message size" );

struct native_api
{
    void *client;
    bool (*get_callback)( int32_t pipe, struct native_message *message, int32_t *call );
    bool (*free_callback)( int32_t pipe );
    void (*release_tls)( int thread_exit );
};

/* The native methods I call, by their place in the interface */
#define SLOT(object,index) ((*(void ***)(object))[index])
#define client_create_pipe(o)          ((int32_t (*)(void *))SLOT( o, 0 ))( o )
#define client_release_pipe(o,p)       ((bool (*)(void *, int32_t))SLOT( o, 1 ))( o, p )
#define client_connect(o,p)            ((int32_t (*)(void *, int32_t))SLOT( o, 2 ))( o, p )
#define client_release_user(o,p,u)     ((void (*)(void *, int32_t, int32_t))SLOT( o, 4 ))( o, p, u )
#define client_user(o,u,p,v)           ((void *(*)(void *, int32_t, int32_t, const char *))SLOT( o, 5 ))( o, u, p, v )
#define client_utils(o,p,v)            ((void *(*)(void *, int32_t, const char *))SLOT( o, 9 ))( o, p, v )
#define client_generic(o,u,p,v)        ((void *(*)(void *, int32_t, int32_t, const char *))SLOT( o, 12 ))( o, u, p, v )
#define client_apps(o,u,p,v)           ((void *(*)(void *, int32_t, int32_t, const char *))SLOT( o, 15 ))( o, u, p, v )
#define user_handle(o)                 ((int32_t (*)(void *))SLOT( o, 0 ))( o )
#define user_logged_on(o)              ((bool (*)(void *))SLOT( o, 1 ))( o )
/* A Steam ID is a trivially copyable class of 8 bytes, which arm64 macOS returns in a register */
#define user_steam_id(o)               ((uint64_t (*)(void *))SLOT( o, 2 ))( o )
#define user_get_ticket(o,b,c,l)       ((uint32_t (*)(void *, void *, int, uint32_t *, const void *))SLOT( o, 13 ))( o, b, c, l, NULL )
#define user_cancel_ticket(o,h)        ((void (*)(void *, uint32_t))SLOT( o, 17 ))( o, h )
#define utils_app_id(o)                ((uint32_t (*)(void *))SLOT( o, 9 ))( o )
#define utils_run_frame(o)             ((void (*)(void *))SLOT( o, 14 ))( o )
#define utils_overlay_enabled(o)       ((bool (*)(void *))SLOT( o, 17 ))( o )
#define apps_subscribed(o,a)           ((bool (*)(void *, uint32_t))SLOT( o, 6 ))( o, a )

struct request
{
    struct request *next;
    enum steam_op op;
    int32_t  pipe;
    int32_t  user;
    uint32_t arg;
    char     version[64];
    int64_t  deadline;
    uint64_t result;
    enum steam_reason reason;
    bool     done;          /* under the lock: the owner is through with it */
    bool     abandoned;     /* under the lock: the caller has given up, and the owner frees it */
    /* OP_TICKET */
    uint32_t thread;
    uint32_t handle;
    uint32_t length;
    uint32_t capacity;
    uint8_t  ticket[STEAM_TICKET_MAX];
};

struct queued_event
{
    struct steam_event event;
    uint32_t thread;        /* 163: the thread that asked for the ticket */
    uint32_t handle;
};

struct steam_shared steam_shared;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static pthread_cond_t work, done;

/* under the lock */
static struct request *first_request, *last_request;
static bool owner_started;
static bool owner_overdue;  /* a caller gave up on a native call that hasn't returned yet */
static struct queued_event events[QUEUE_SIZE];
static unsigned int event_first, event_count;
static uint64_t last_serial;
static int32_t event_pipe;  /* the guest's pipe the queue belongs to, 0 without a session */
static bool event_leased;

/* the owner's */
static struct native_api api_storage;
static const struct native_api *published;  /* set once, when all of api_storage is there */
static struct
{
    uint32_t generation;
    int32_t  pipe, user;                /* Steam's */
    int32_t  guest_pipe, guest_user;
    void    *steam_user, *utils, *apps;
    uint32_t known;                     /* a bit for each version of the manifest Steam has too */
    bool     lost;
} session;
static struct request *ticket;          /* the one waiting for its callback */

static void init_conditions(void)
{
    pthread_condattr_t attr;

    pthread_condattr_init( &attr );
#ifndef __APPLE__
    pthread_condattr_setclock( &attr, CLOCK_MONOTONIC );
#endif
    pthread_cond_init( &work, &attr );
    pthread_cond_init( &done, &attr );
    pthread_condattr_destroy( &attr );
}

/* Waits for up to a second, so a Mac that slept meanwhile doesn't stretch a deadline by more */
static void wait_until( pthread_cond_t *cond, int64_t deadline )
{
    int64_t ms = deadline - steam_now_ms();
    struct timespec ts;

    if (ms <= 0) return;
    if (ms > 1000) ms = 1000;
#ifdef __APPLE__
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = ms % 1000 * 1000000;
    pthread_cond_timedwait_relative_np( cond, &lock, &ts );
#else
    ms += steam_now_ms();
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = ms % 1000 * 1000000;
    pthread_cond_timedwait( cond, &lock, &ts );
#endif
}

static void wipe( void *ptr, size_t size )
{
    volatile uint8_t *p = ptr;

    while (size--) *p++ = 0;
}

static void free_request( struct request *req )
{
    if (req->op == OP_TICKET) wipe( req->ticket, sizeof(req->ticket) );
    free( req );
}

/***********************************************************************
 * The callback queue, under the lock
 */

static void set_queued(void)
{
    __atomic_store_n( &steam_shared.queued, (int32_t)event_count, __ATOMIC_RELEASE );
}

static void clear_events( int32_t guest_pipe )
{
    event_first = event_count = 0;
    event_leased = false;
    event_pipe = guest_pipe;
    set_queued();
}

static void push_event( const struct queued_event *event )
{
    struct queued_event *slot = &events[(event_first + event_count) % QUEUE_SIZE];

    *slot = *event;
    slot->event.serial = ++last_serial;
    event_count++;
    set_queued();
}

/* Drops the undelivered 163s of a ticket that is cancelled, or of a thread that asks for another */
static void drop_ticket_events( uint32_t handle, uint32_t thread )
{
    unsigned int i, kept = 0;

    for (i = 0; i < event_count; i++)
    {
        struct queued_event event = events[(event_first + i) % QUEUE_SIZE];

        if (event.event.id == CALLBACK_AUTH_TICKET &&
            ((handle && event.handle == handle) || (thread && event.thread == thread))) continue;
        events[(event_first + kept++) % QUEUE_SIZE] = event;
    }
    event_count = kept;
    set_queued();
}

static struct queued_event *head_event( const struct steam_event_params *params )
{
    struct queued_event *head = &events[event_first];

    if (!event_count || event_leased || params->pipe != event_pipe) return NULL;
    /* GW2 registers for 163 only after GetAuthSessionTicket returned, and then waits for it on the
     * same thread without a limit. Another thread's pump would use it up before. */
    if (head->event.id == CALLBACK_AUTH_TICKET && head->thread != params->thread) return NULL;
    return head;
}

bool steam_peek_event( struct steam_event_params *params )
{
    struct queued_event *head;

    pthread_mutex_lock( &lock );
    if ((head = head_event( params )))
    {
        params->event.serial = head->event.serial;
        params->event.id = head->event.id;
    }
    pthread_mutex_unlock( &lock );
    return head != NULL;
}

bool steam_take_event( struct steam_event_params *params )
{
    struct queued_event *head;
    bool ret = false;

    pthread_mutex_lock( &lock );
    if ((head = head_event( params )) && head->event.serial == params->event.serial)
    {
        params->event = head->event;
        event_first = (event_first + 1) % QUEUE_SIZE;
        event_count--;
        event_leased = true;
        set_queued();
        ret = true;
    }
    pthread_mutex_unlock( &lock );
    return ret;
}

bool steam_free_event( int32_t pipe )
{
    bool ret;

    pthread_mutex_lock( &lock );
    ret = event_leased && pipe == event_pipe;
    if (ret) event_leased = false;
    pthread_mutex_unlock( &lock );
    return ret;
}

/***********************************************************************
 * The owner thread
 */

/* Returns false when the caller has given up. What the request did is then to be undone. */
static bool complete( struct request *req, enum steam_reason reason, uint64_t result )
{
    bool wanted;

    pthread_mutex_lock( &lock );
    if ((wanted = !req->abandoned))
    {
        req->reason = reason;
        req->result = result;
        req->done = true;
        pthread_cond_broadcast( &done );
    }
    pthread_mutex_unlock( &lock );
    if (!wanted) free_request( req );
    return wanted;
}

/* Ends the pending ticket without success: Steam cancels it, and its late 163 finds nobody */
static void fail_ticket( enum steam_reason reason )
{
    struct request *req = ticket;

    if (!req) return;
    ticket = NULL;
    user_cancel_ticket( session.steam_user, req->handle );
    wipe( req->ticket, sizeof(req->ticket) );
    complete( req, reason, 0 );
}

/* Hands the ticket to its caller and queues its 163, both or neither */
static void finish_ticket( const struct queued_event *event )
{
    struct request *req = ticket;
    bool ok;

    pthread_mutex_lock( &lock );
    ok = !req->abandoned && steam_now_ms() < req->deadline;
    if (ok)
    {
        push_event( event );
        req->reason = REASON_ok;
        req->result = req->handle;
        req->done = true;
        pthread_cond_broadcast( &done );
    }
    pthread_mutex_unlock( &lock );
    if (ok) ticket = NULL;
    else fail_ticket( REASON_timeout );
}

/* The signals stay blocked only while dyld may hold its lock (docs/gw2/adr/0020). The faults a
 * thread causes itself can't be. */
static void block_signals( sigset_t *old )
{
    sigset_t set;

    sigfillset( &set );
    sigdelset( &set, SIGSEGV );
    sigdelset( &set, SIGBUS );
    sigdelset( &set, SIGILL );
    sigdelset( &set, SIGFPE );
    sigdelset( &set, SIGTRAP );
    sigdelset( &set, SIGABRT );
    pthread_sigmask( SIG_BLOCK, &set, old );
}

static enum steam_reason load_library( const struct steam_trust *trust )
{
    static const char * const names[] =
    {
        "CreateInterface",
        "Steam_BGetCallback",
        "Steam_FreeLastCallback",
        "Steam_GetAPICallResult",
        "Steam_ReleaseThreadLocalMemory",
    };
    enum { count = sizeof(names) / sizeof(names[0]) };
    void *(*create_interface)( const char *version, int *code );
    void *lib, *funcs[count];
    bool all = true, ours = true;
    unsigned int i;
    sigset_t old;
    Dl_info info;

    if (!steam_trust_images( trust )) return REASON_unexpected_image;
    if (!steam_trust_unchanged( trust )) return REASON_changed_during_check;

    /* Steam takes the app from the environment when it didn't start the program itself */
    setenv( "SteamAppId", "1284210", 1 );
    setenv( "SteamGameId", "1284210", 1 );

    block_signals( &old );
    if ((lib = dlopen( trust->client, RTLD_NOW | RTLD_LOCAL )))
    {
        for (i = 0; i < count; i++)
        {
            if (!(funcs[i] = dlsym( lib, names[i] ))) all = false;
            else if (!dladdr( funcs[i], &info ) || !info.dli_fname || strcmp( info.dli_fname, trust->client ))
                ours = false;
        }
        if (!steam_trust_images( trust )) ours = false;
    }
    pthread_sigmask( SIG_SETMASK, &old, NULL );

    /* A library that was opened stays open whatever comes next: its threads may run already */
    if (!lib) return REASON_dlopen_failed;
    if (!ours || !steam_trust_unchanged( trust )) return REASON_unexpected_image;
    if (!all) return REASON_export_missing;

    create_interface = funcs[0];
    if (!(api_storage.client = create_interface( STEAM_CLIENT_VERSION, NULL ))) return REASON_client_missing;
    api_storage.get_callback = funcs[1];
    api_storage.free_callback = funcs[2];
    api_storage.release_tls = funcs[4];
    __atomic_store_n( &published, &api_storage, __ATOMIC_RELEASE );
    return REASON_ok;
}

static enum steam_reason load(void)
{
    struct steam_trust *trust;
    enum steam_reason reason;

    if (published) return REASON_ok;
    if (!(trust = calloc( 1, sizeof(*trust) ))) return REASON_no_memory;
    if (!(reason = steam_trust_check( trust, steam_overlay_loaded() )) && !(reason = steam_running_check( trust )))
        reason = load_library( trust );
    free( trust );
    return reason;
}

static void release_user(void)
{
    if (!session.user) return;
    fail_ticket( REASON_disconnected );
    pthread_mutex_lock( &lock );
    clear_events( session.guest_pipe );
    pthread_mutex_unlock( &lock );
    published->release_tls( 0 );
    client_release_user( published->client, session.pipe, session.user );
    session.user = session.guest_user = 0;
    session.steam_user = session.utils = session.apps = NULL;
    session.known = 0;
    session.lost = false;
}

static bool release_pipe(void)
{
    bool ret;

    if (!session.pipe) return false;
    release_user();
    pthread_mutex_lock( &lock );
    clear_events( 0 );
    pthread_mutex_unlock( &lock );
    ret = client_release_pipe( published->client, session.pipe );
    session.pipe = session.guest_pipe = 0;
    return ret;
}

static enum steam_reason create_pipe(void)
{
    if (!published) return REASON_client_missing;
    if (session.pipe) return REASON_bad_handle;  /* one session at a time */
    if (!(session.pipe = client_create_pipe( published->client ))) return REASON_pipe_failed;
    /* The guest gets numbers of my own: two that differ, so that a caller who mixes them up shows,
     * and new ones for each session, so that an old one is refused */
    session.generation++;
    session.guest_pipe = session.generation * 2 + 1;
    pthread_mutex_lock( &lock );
    clear_events( session.guest_pipe );
    pthread_mutex_unlock( &lock );
    return REASON_ok;
}

static enum steam_reason check_session(void)
{
    void *client = published->client;
    int32_t pipe = session.pipe, user = session.user;
    unsigned int i;

    session.steam_user = client_user( client, user, pipe, STEAM_USER_VERSION );
    session.utils = client_utils( client, pipe, STEAM_UTILS_VERSION );
    session.apps = client_apps( client, user, pipe, STEAM_APPS_VERSION );
    if (!session.steam_user || !session.utils || !session.apps) return REASON_interface_missing;
    if (user_handle( session.steam_user ) != user) return REASON_wrong_user;
    if (utils_app_id( session.utils ) != STEAM_APP_ID) return REASON_wrong_app;
    if (!user_logged_on( session.steam_user )) return REASON_not_logged_on;
    if (!apps_subscribed( session.apps, STEAM_APP_ID )) return REASON_not_subscribed;
    /* the macOS library has no Steam_IsKnownInterface, so I ask it for each interface. Some belong
     * to the pipe alone and have no user. */
    for (i = 0; i < MANIFEST_COUNT; i++)
        if (client_generic( client, user, pipe, manifest[i] ) || client_generic( client, 0, pipe, manifest[i] ))
            session.known |= 1u << i;
    return REASON_ok;
}

static enum steam_reason connect_user(void)
{
    enum steam_reason reason;

    if (session.user) return REASON_bad_handle;
    if (!(session.user = client_connect( published->client, session.pipe ))) return REASON_user_failed;
    session.guest_user = session.guest_pipe + 1;
    if ((reason = check_session())) release_user();
    return reason;
}

static bool known_version( const char *version )
{
    unsigned int i;

    for (i = 0; i < MANIFEST_COUNT; i++)
        if (!strcmp( version, manifest[i] )) return (session.known >> i) & 1;
    return false;
}

static void start_ticket( struct request *req )
{
    enum steam_reason reason = REASON_ok;
    bool abandoned;

    pthread_mutex_lock( &lock );
    abandoned = ticket && ticket->abandoned;
    pthread_mutex_unlock( &lock );
    if (abandoned) fail_ticket( REASON_timeout );

    if (!session.user || session.lost) reason = REASON_disconnected;
    else if (ticket) reason = REASON_ticket_busy;
    if (reason)
    {
        complete( req, reason, 0 );
        return;
    }
    pthread_mutex_lock( &lock );
    drop_ticket_events( 0, req->thread );
    pthread_mutex_unlock( &lock );

    req->handle = user_get_ticket( session.steam_user, req->ticket, STEAM_TICKET_MAX, &req->length );
    ticket = req;
    if (!req->handle)
    {
        ticket = NULL;
        complete( req, REASON_ticket_invalid, 0 );
    }
    else if (!req->length || req->length > req->capacity) fail_ticket( REASON_ticket_invalid );
}

static bool is_cleanup( enum steam_op op )
{
    return op == OP_RELEASE_USER || op == OP_RELEASE_PIPE || op == OP_CANCEL_TICKET;
}

static void execute( struct request *req )
{
    enum steam_reason reason = REASON_ok;
    enum steam_op op = req->op;
    uint64_t result = 0;
    bool abandoned;

    pthread_mutex_lock( &lock );
    abandoned = req->abandoned;
    pthread_mutex_unlock( &lock );
    if (abandoned && !is_cleanup( op ))
    {
        free_request( req );
        return;
    }

    switch (op)
    {
    case OP_LOAD:
        reason = load();
        break;
    case OP_CREATE_PIPE:
        reason = create_pipe();
        result = session.guest_pipe;
        break;
    case OP_NO_PIPE:
        result = !session.pipe;
        break;
    case OP_CONNECT_USER:
    case OP_RELEASE_USER:
    case OP_RELEASE_PIPE:
        if (!session.pipe || req->pipe != session.guest_pipe) reason = REASON_bad_handle;
        else if (op == OP_CONNECT_USER)
        {
            reason = connect_user();
            result = session.guest_user;
        }
        else if (op == OP_RELEASE_PIPE) result = release_pipe();
        else if (!session.user || req->user != session.guest_user) reason = REASON_bad_handle;
        else release_user();
        break;
    case OP_TICKET:
        start_ticket( req );
        return;
    default:
        if (!session.user) reason = REASON_disconnected;
        else if (op == OP_KNOWN_VERSION) result = known_version( req->version );
        else if (op == OP_STEAM_ID) result = user_steam_id( session.steam_user );
        else if (op == OP_LOGGED_ON) result = user_logged_on( session.steam_user );
        else if (op == OP_APP_ID) result = utils_app_id( session.utils );
        else if (op == OP_OVERLAY_ENABLED) result = utils_overlay_enabled( session.utils );
        else if (op == OP_SUBSCRIBED) result = apps_subscribed( session.apps, req->arg );
        else if (op == OP_CANCEL_TICKET && req->arg)
        {
            pthread_mutex_lock( &lock );
            drop_ticket_events( req->arg, 0 );
            pthread_mutex_unlock( &lock );
            user_cancel_ticket( session.steam_user, req->arg );
        }
        break;
    }
    if (reason) result = 0;
    if (!complete( req, reason, result ) && !reason)
    {
        /* nobody has the handle this made, so nobody would release it */
        if (op == OP_CREATE_PIPE) release_pipe();
        else if (op == OP_CONNECT_USER) release_user();
    }
}

enum verdict { EVENT_IGNORE, EVENT_REJECT, EVENT_QUEUE, EVENT_TICKET_OK, EVENT_TICKET_FAILED };

/* Reads a callback Steam lends me, and never more of it than the size I know */
static enum verdict convert( const struct native_message *msg, struct queued_event *out, enum steam_reason *reason )
{
    uint32_t handle, app;
    int32_t result;

    memset( out, 0, sizeof(*out) );
    out->event.id = msg->id;
    out->event.user = session.guest_user;

    switch (msg->id)
    {
    case CALLBACK_SERVERS_DISCONNECTED:
    case CALLBACK_IPC_FAILURE:
        if (msg->id == CALLBACK_IPC_FAILURE) session.lost = true;
        *reason = REASON_disconnected;
        return EVENT_TICKET_FAILED;

    case CALLBACK_AUTH_TICKET:  /* uint32 ticket, int32 result */
        if (!msg->data || msg->size != 8)
        {
            *reason = REASON_ticket_mismatch;
            return ticket ? EVENT_TICKET_FAILED : EVENT_REJECT;
        }
        memcpy( &handle, msg->data, 4 );
        memcpy( &result, msg->data + 4, 4 );
        /* an earlier ticket's, which was cancelled */
        if (!ticket || handle != ticket->handle) return EVENT_IGNORE;
        *reason = REASON_ticket_mismatch;
        if (msg->user != session.user) return EVENT_TICKET_FAILED;
        *reason = REASON_ticket_refused;
        if (result != 1) return EVENT_TICKET_FAILED;
        memcpy( out->event.data, msg->data, 8 );
        out->event.size = 8;
        out->thread = ticket->thread;
        out->handle = handle;
        return EVENT_TICKET_OK;

    case CALLBACK_MICRO_TXN:  /* uint32 app, uint64 order, uint8 authorized: 16 bytes here, 24 in Windows */
        if (!msg->data || msg->size != 16 || msg->user != session.user) return EVENT_REJECT;
        memcpy( &app, msg->data, 4 );
        if (app != STEAM_APP_ID) return EVENT_REJECT;
        memcpy( out->event.data, msg->data, 4 );
        memcpy( out->event.data + 8, msg->data + 4, 8 );
        out->event.data[16] = msg->data[12];
        out->event.size = 24;
        return EVENT_QUEUE;

    case CALLBACK_OVERLAY_ACTIVATED:  /* uint8 active, uint8 by the user, uint32 app, uint32 pid */
        if (!msg->data || msg->size != 12 || msg->user != session.user) return EVENT_REJECT;
        memcpy( out->event.data, msg->data, 2 );
        memcpy( out->event.data + 4, msg->data + 4, 8 );
        out->event.size = 16;  /* what GW2's own type has, the last 4 bytes 0 */
        return EVENT_QUEUE;
    }
    return EVENT_IGNORE;
}

static void pump(void)
{
    struct native_message msg;
    struct queued_event event;
    enum steam_reason reason;
    enum verdict verdict;
    unsigned int i;
    int32_t call;
    bool full, stop;

    utils_run_frame( session.utils );
    for (i = 0; i < PUMP_BATCH && !session.lost; i++)
    {
        pthread_mutex_lock( &lock );
        full = event_count == QUEUE_SIZE;
        stop = ticket && (ticket->abandoned || steam_now_ms() >= ticket->deadline);
        pthread_mutex_unlock( &lock );
        if (stop) fail_ticket( REASON_timeout );
        if (full) break;  /* the rest stays with Steam until the game takes some */

        memset( &msg, 0, sizeof(msg) );
        call = 0;
        if (!published->get_callback( session.pipe, &msg, &call )) break;
        reason = REASON_ok;
        verdict = convert( &msg, &event, &reason );
        event.event.call = call;
        published->free_callback( session.pipe );

        if (verdict == EVENT_TICKET_OK) finish_ticket( &event );
        else if (verdict == EVENT_TICKET_FAILED) fail_ticket( reason );
        else if (verdict == EVENT_REJECT) __atomic_add_fetch( &steam_shared.rejected, 1, __ATOMIC_RELAXED );
        else if (verdict == EVENT_QUEUE)
        {
            pthread_mutex_lock( &lock );
            push_event( &event );
            pthread_mutex_unlock( &lock );
        }
    }
    if (session.lost) fail_ticket( REASON_disconnected );
}

static void *owner( void *arg )
{
    int64_t beat = 0;

    for (;;)
    {
        struct request *req;
        bool polling = session.user && !session.lost;

        pthread_mutex_lock( &lock );
        owner_overdue = false;
        while (!first_request)
        {
            if (!polling) pthread_cond_wait( &work, &lock );
            else if (steam_now_ms() < beat) wait_until( &work, beat );
            else break;
        }
        if ((req = first_request) && !(first_request = req->next)) last_request = NULL;
        pthread_mutex_unlock( &lock );

        if (req)
        {
            bool connect = req->op == OP_CONNECT_USER, get_ticket = req->op == OP_TICKET;

            execute( req );
            if (connect || (get_ticket && ticket)) beat = 0;
        }
        if (session.user && !session.lost && steam_now_ms() >= beat)
        {
            pump();
            beat = steam_now_ms() + (ticket ? TICKET_BEAT_MS : IDLE_BEAT_MS);
        }
    }
    return arg;
}

/***********************************************************************
 * The guest's threads
 */

static bool start_owner(void)
{
    pthread_attr_t attr;
    pthread_t thread;

    if (owner_started) return true;
    pthread_attr_init( &attr );
    pthread_attr_setdetachstate( &attr, PTHREAD_CREATE_DETACHED );
    pthread_attr_setstacksize( &attr, 8 << 20 );
    owner_started = !pthread_create( &thread, &attr, owner, NULL );
    pthread_attr_destroy( &attr );
    return owner_started;
}

static struct request *new_request( enum steam_op op, int timeout )
{
    struct request *req = calloc( 1, sizeof(*req) );

    if (!req) return NULL;
    req->op = op;
    req->deadline = steam_now_ms() + timeout;
    return req;
}

/* Takes the lock and leaves <req> to the owner. Returns true when it is done. Otherwise it is the
 * owner's, and the caller has to forget it. */
static bool submit( struct request *req, enum steam_reason *reason )
{
    bool ret = false, wait = true;

    pthread_once( &once, init_conditions );
    pthread_mutex_lock( &lock );
    if (!start_owner() || (owner_overdue && !is_cleanup( req->op )))
    {
        *reason = owner_started ? REASON_owner_stuck : REASON_no_thread;
        pthread_mutex_unlock( &lock );
        free_request( req );
        return false;
    }
    if (owner_overdue) wait = false;

    if (last_request) last_request->next = req;
    else first_request = req;
    last_request = req;
    pthread_cond_signal( &work );

    while (wait && !req->done && steam_now_ms() < req->deadline) wait_until( &done, req->deadline );
    if (!(ret = req->done))
    {
        req->abandoned = true;
        /* a ticket that didn't come says nothing about the owner */
        if (req->op != OP_TICKET) owner_overdue = true;
        *reason = REASON_timeout;
    }
    pthread_mutex_unlock( &lock );
    return ret;
}

void steam_call( struct steam_call_params *params )
{
    struct request *req = new_request( params->op, params->op == OP_LOAD ? STEAM_LOAD_MS : STEAM_CALL_MS );
    enum steam_reason reason = REASON_no_memory;

    params->result = 0;
    if (req)
    {
        req->pipe = params->pipe;
        req->user = params->user;
        req->arg = params->arg;
        /* a longer name than any in the manifest is cut, and then matches none */
        if (params->version) strncpy( req->version, params->version, sizeof(req->version) - 1 );
        if (submit( req, &reason ))
        {
            params->result = req->result;
            reason = req->reason;
            free_request( req );
        }
    }
    params->reason = reason;
}

void steam_get_ticket( struct steam_ticket_params *params )
{
    struct request *req = new_request( OP_TICKET, STEAM_TICKET_MS );
    enum steam_reason reason = REASON_no_memory;

    params->length = params->handle = 0;
    if (req)
    {
        req->thread = params->thread;
        req->capacity = params->capacity;
        if (submit( req, &reason ))
        {
            if (!(reason = req->reason))
            {
                memcpy( params->buffer, req->ticket, req->length );
                params->length = req->length;
                params->handle = req->handle;
            }
            free_request( req );
        }
    }
    params->reason = reason;
}

/* Steam's own exit handlers run in this process after this, so I end the session before them, for a
 * second at most. The other threads are gone already, and one may have had the lock. */
void steam_process_exit(void)
{
    struct request *req;
    int64_t deadline = steam_now_ms() + STEAM_EXIT_MS;
    enum steam_reason reason;
    int32_t pipe;

    while (pthread_mutex_trylock( &lock ))
    {
        struct timespec ts = { 0, 1000000 };

        if (steam_now_ms() >= deadline) return;
        nanosleep( &ts, NULL );
    }
    pipe = owner_started && !owner_overdue ? event_pipe : 0;
    pthread_mutex_unlock( &lock );
    if (!pipe || !(req = new_request( OP_RELEASE_PIPE, deadline - steam_now_ms() ))) return;
    req->pipe = pipe;
    if (submit( req, &reason )) free_request( req );
}
