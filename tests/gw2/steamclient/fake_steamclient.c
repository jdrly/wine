/* gw2 (jdrly/gw2-on-mac#627): a made-up macOS Steam library for the Linux fixtures. Each callback it
 * lends ends right before a page that can't be read, and is overwritten once it is freed. It counts
 * every call that isn't as the real one needs it: another thread, a second fetch over a loan, swapped
 * handles, a method nobody should call. */
#define _GNU_SOURCE
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "fake.h"

#define PAGE 4096
#define MAX_POSTS 1024

struct post { int64_t due; int user, id, size, null_data; unsigned char data[32]; };

static struct fake fake = { .lock = PTHREAD_MUTEX_INITIALIZER };
static struct post posts[MAX_POSTS];
static int first_post, post_count;
static unsigned char *page;
static bool leased, have_pipe, have_user;
static uint32_t next_handle = 0x7e570000;

static int64_t now( void )
{
    struct timespec ts;
    clock_gettime( CLOCK_MONOTONIC, &ts );
    return ts.tv_sec * 1000ll + ts.tv_nsec / 1000000;
}

static void bad( const char *what )
{
    fprintf( stderr, "fake steamclient: %s\n", what );
    fake.errors++;
}

/* every entry point runs under the lock and on one thread */
static void enter( void )
{
    pthread_mutex_lock( &fake.lock );
    if (!fake.owner) fake.owner = gettid();
    if (fake.owner != (uint64_t)gettid() || gettid() == getpid()) bad( "a call from another thread" );
}
static void leave( void ) { pthread_mutex_unlock( &fake.lock ); }

static void post( int64_t due, int user, int id, const void *data, int size )
{
    struct post *p = &posts[(first_post + post_count++) % MAX_POSTS];

    memset( p, 0, sizeof(*p) );
    p->due = due;
    p->user = user;
    p->id = id;
    p->size = size;
    if (data) memcpy( p->data, data, size );
    else p->null_data = 1;
}
static void post_163( int64_t due, int user, uint32_t handle, int result, int size )
{
    uint32_t data[3] = { handle, result, 0 };
    post( due, user, 163, data, size );
}

struct fake *fake_state( void ) { return &fake; }
void fake_post( int user, int id, const void *data, int size )
{
    pthread_mutex_lock( &fake.lock );
    post( 0, user, id, data, size );
    pthread_mutex_unlock( &fake.lock );
}

typedef void (*method)( void );
struct object { method *vtbl; };
static void nobody( void ) { enter(); bad( "a method that isn't expected" ); leave(); }

/* ---- the user */
static int32_t user_handle( void *this ) { int32_t r; enter(); r = fake.wrong_handle ? FAKE_PIPE : FAKE_USER; leave(); return r; }
static bool user_logged_on( void *this )
{
    bool r;

    enter();
    r = !fake.signed_out;
    while (fake.stall) { leave(); usleep( 1000 ); enter(); }
    leave();
    return r;
}
static uint64_t user_steam_id( void *this ) { enter(); leave(); return FAKE_STEAMID; }
static uint32_t user_ticket( void *this, void *buffer, int size, uint32_t *length, const void *identity )
{
    uint32_t handle;
    int64_t t = now();
    int i;

    enter();
    fake.tickets++;
    if (size != 4096 || identity || *length) bad( "ticket arguments" );
    for (i = 0; i < size; i++) if (((char *)buffer)[i]) { bad( "ticket memory not cleared" ); break; }
    fake.last_handle = handle = ++next_handle;
    for (i = 0; i < 264; i++) ((char *)buffer)[i] = FAKE_TICKET[i % (sizeof(FAKE_TICKET) - 1)];
    *length = 264;
    switch (fake.mode)
    {
    case TICKET_OK:          post_163( 0, FAKE_USER, handle, 1, 8 ); break;
    case TICKET_DELAYED:     post_163( t + fake.delay_ms, FAKE_USER, handle, 1, 8 ); break;
    case TICKET_LATE:        post_163( t + fake.delay_ms, FAKE_USER, handle, 1, 8 ); break;
    case TICKET_LOST:        break;
    case TICKET_WRONG_USER:  post_163( 0, FAKE_USER + 1, handle, 1, 8 ); break;
    case TICKET_REFUSED:     post_163( 0, FAKE_USER, handle, 2, 8 ); break;
    case TICKET_SHORT_DATA:  post_163( 0, FAKE_USER, handle, 1, 4 ); break;
    case TICKET_LONG_DATA:   post_163( 0, FAKE_USER, handle, 1, 12 ); break;
    case TICKET_NO_DATA:     post( 0, FAKE_USER, 163, NULL, 8 ); break;
    case TICKET_STALE_FIRST: post_163( 0, FAKE_USER, handle - 1, 1, 8 ); post_163( 0, FAKE_USER, handle, 1, 8 ); break;
    case TICKET_STALE_ONLY:  post_163( 0, FAKE_USER, handle - 1, 1, 8 ); break;
    case TICKET_NO_HANDLE:   handle = 0; break;
    case TICKET_EMPTY:       *length = 0; break;
    case TICKET_TOO_LONG:    *length = 5000; break;
    case TICKET_DISCONNECT:  post( 0, FAKE_USER, 103, "\3\0\0", 4 ); break;
    case TICKET_FLOOD:       break;  /* get_callback never runs out of others */
    case TICKET_STALL:
        while (fake.stall) { leave(); usleep( 1000 ); enter(); }
        post_163( 0, FAKE_USER, handle, 1, 8 );
        break;
    }
    leave();
    return handle;
}
static void user_cancel( void *this, uint32_t handle ) { enter(); fake.cancels++; fake.last_cancel = handle; leave(); }

/* ---- the others */
static uint32_t utils_app( void *this ) { uint32_t r; enter(); r = fake.wrong_app ? 480 : 1284210; leave(); return r; }
static void utils_frame( void *this ) { enter(); fake.frames++; leave(); }
static bool utils_overlay( void *this ) { enter(); leave(); return true; }
static bool apps_subscribed( void *this, uint32_t app ) { bool r; enter(); r = app == 1284210 && !fake.no_licence; leave(); return r; }

static method user_methods[64], utils_methods[64], apps_methods[64], client_methods[64];
static struct object user = { user_methods }, utils = { utils_methods }, apps = { apps_methods }, client = { client_methods };

/* ---- the client */
static int32_t client_pipe( void *this )
{
    int32_t r;

    enter();
    if (have_pipe) bad( "a second pipe" );
    if ((r = fake.no_pipe ? 0 : FAKE_PIPE)) { have_pipe = true; fake.pipes++; }
    leave();
    return r;
}
static bool client_release_pipe( void *this, int32_t pipe )
{
    enter();
    if (pipe != FAKE_PIPE || !have_pipe || have_user || leased) bad( "released the pipe" );
    have_pipe = false;
    fake.pipes--;
    post_count = 0;
    leave();
    return true;
}
static int32_t client_connect( void *this, int32_t pipe )
{
    int32_t r;

    enter();
    if (pipe != FAKE_PIPE || !have_pipe || have_user) bad( "connected" );
    if ((r = fake.no_user ? 0 : FAKE_USER)) { have_user = true; fake.users++; }
    leave();
    return r;
}
static void client_release_user( void *this, int32_t pipe, int32_t u )
{
    enter();
    if (pipe != FAKE_PIPE || u != FAKE_USER || !have_user) bad( "released the user" );
    have_user = false;
    fake.users--;
    leave();
}
static void *client_user( void *this, int32_t u, int32_t pipe, const char *version )
{
    enter();
    if (u != FAKE_USER || pipe != FAKE_PIPE || strcmp( version, "SteamUser023" )) bad( "GetISteamUser's arguments" );
    leave();
    return &user;
}
static void *client_utils( void *this, int32_t pipe, const char *version )
{
    enter();
    if (pipe != FAKE_PIPE || strcmp( version, "SteamUtils010" )) bad( "GetISteamUtils' arguments" );
    leave();
    return &utils;
}
static void *client_apps( void *this, int32_t u, int32_t pipe, const char *version )
{
    void *r;

    enter();
    if (u != FAKE_USER || pipe != FAKE_PIPE || strcmp( version, "STEAMAPPS_INTERFACE_VERSION009" )) bad( "GetISteamApps' arguments" );
    r = fake.no_apps ? NULL : &apps;
    leave();
    return r;
}
static void *client_generic( void *this, int32_t u, int32_t pipe, const char *version )
{
    bool global = !strcmp( version, "SteamUtils010" ) || !strcmp( version, "SteamNetworkingUtils004" );
    void *r;

    enter();
    if ((u && u != FAKE_USER) || pipe != FAKE_PIPE) bad( "GetISteamGenericInterface's arguments" );
    r = !strcmp( version, fake.missing ) || global != !u ? NULL : &utils;
    leave();
    return r;
}

__attribute__((constructor)) static void init( void )
{
    const char *marker = getenv( "STEAM_FIXTURE_LOADED" );
    FILE *f;
    int i;

    /* leaves a file, so a fixture sees that nothing of the library ran */
    if (marker && (f = fopen( marker, "w" ))) fclose( f );
    for (i = 0; i < 64; i++) client_methods[i] = user_methods[i] = utils_methods[i] = apps_methods[i] = nobody;
    client_methods[0] = (method)client_pipe;
    client_methods[1] = (method)client_release_pipe;
    client_methods[2] = (method)client_connect;
    client_methods[4] = (method)client_release_user;
    client_methods[5] = (method)client_user;
    client_methods[9] = (method)client_utils;
    client_methods[12] = (method)client_generic;
    client_methods[15] = (method)client_apps;
    user_methods[0] = (method)user_handle;
    user_methods[1] = (method)user_logged_on;
    user_methods[2] = (method)user_steam_id;
    user_methods[13] = (method)user_ticket;
    user_methods[17] = (method)user_cancel;
    utils_methods[9] = (method)utils_app;
    utils_methods[14] = (method)utils_frame;
    utils_methods[17] = (method)utils_overlay;
    apps_methods[6] = (method)apps_subscribed;
    page = mmap( NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
    mprotect( page + PAGE, PAGE, PROT_NONE );
}

void *CreateInterface( const char *version, int *code )
{
    void *r;

    enter();
    if (strcmp( version, "SteamClient023" )) bad( "another client version" );
    if (!getenv( "SteamAppId" ) || strcmp( getenv( "SteamAppId" ), "1284210" )) bad( "no app in the environment" );
    r = fake.no_client ? NULL : &client;
    leave();
    return r;
}

#pragma pack(push,4)
struct message { int32_t user, id; void *data; int32_t size; };
#pragma pack(pop)

bool Steam_BGetCallback( int32_t pipe, struct message *msg, int32_t *call )
{
    static const uint32_t other[3] = { 1, 2, 3 };
    struct post *p = &posts[first_post];
    bool ret = false;

    enter();
    if (pipe != FAKE_PIPE || !have_user) bad( "polled without a session" );
    if (leased) bad( "fetched over a loan" );
    if (!post_count && fake.mode == TICKET_FLOOD) post( 0, FAKE_USER, 304, other, 12 );
    if (post_count && p->due <= now())
    {
        memset( page, 0xee, PAGE );
        msg->user = p->user;
        msg->id = p->id;
        msg->size = p->size;
        msg->data = p->null_data ? NULL : memcpy( page + PAGE - p->size, p->data, p->size );
        *call = 0;
        first_post = (first_post + 1) % MAX_POSTS;
        post_count--;
        fake.fetches++;
        ret = leased = true;
    }
    leave();
    return ret;
}
#ifndef FAKE_NO_FREE
bool Steam_FreeLastCallback( int32_t pipe )
{
    enter();
    if (pipe != FAKE_PIPE || !leased) bad( "freed nothing" );
    leased = false;
    memset( page, 0xdd, PAGE );
    fake.frees++;
    leave();
    return true;
}
#endif
bool Steam_GetAPICallResult( int32_t pipe, uint64_t call, void *data, int size, int id, bool *failed ) { nobody(); return false; }
void Steam_ReleaseThreadLocalMemory( int thread_exit ) { enter(); if (leased) bad( "a loan at the end" ); leave(); }
