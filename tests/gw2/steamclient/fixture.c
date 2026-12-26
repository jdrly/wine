/* gw2 (jdrly/gw2-on-mac#627, #636): gw2steamclient against a made-up Steam, on Linux and without Wine.
 *
 * The real main.c, unixlib.c, session.c and trust.c, with Win64's calling convention on the guest's
 * side, and the Mac driver's steam_overlay.c, which has trust.c in it. What Wine would give them is
 * at the end of the first part. Each case runs in a process of its own with a watchdog, and "20
 * cycles" runs twenty different faults in one process.
 *
 *   fixture <work folder>          every case
 *   fixture <work folder> --real   the ticket limit at its real 30 s, for a build without the short times
 */
#define _GNU_SOURCE
#include <asm/prctl.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <stdbool.h>
#include <sys/mman.h>
#include <sys/syscall.h>

#define STEAM_SEALED_SHA256 "afdc6982bb850d77dcb60bf9211734c89c72b494e04366f29776956cf8b77f91"
static void driver_log( const char *fmt, ... ) __attribute__((format(printf, 1, 2)));
#define ERR(...) driver_log( "err " __VA_ARGS__ )
#define TRACE(...) driver_log( "trace " __VA_ARGS__ )
#include "../../../dlls/winemac.drv/steam_overlay.c"
#include "fake.h"

#ifndef STEAM_TICKET_MS
#define STEAM_TICKET_MS 30000
#endif
#ifndef STEAM_CALL_MS
#define STEAM_CALL_MS 5000
#endif

#define WINAPI __attribute__((ms_abi))

/***********************************************************************
 * What Wine gives the two halves
 */

typedef int (*unix_entry)( void * );
extern const unix_entry __wine_unix_call_funcs[];
extern WINAPI int DllMain( void *instance, unsigned int reason, void *reserved );

static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static char log_text[65536];
static int pinned;

static WINAPI int dispatcher( uint64_t handle, unsigned int code, void *args )
{
    return __wine_unix_call_funcs[code]( args );
}
uint64_t __wine_unixlib_handle;
WINAPI int (*__wine_unix_call_dispatcher)( uint64_t, unsigned int, void * ) = dispatcher;
WINAPI int __wine_init_unix_call( void ) { return 0; }
WINAPI int DisableThreadLibraryCalls( void *instance ) { return 1; }
WINAPI int IsBadStringPtrA( const char *str, uint64_t max ) { return !str; }
WINAPI int GetModuleHandleExW( unsigned int flags, const void *name, void **ret )
{
    pinned = flags == 5;
    return 1;
}
WINAPI unsigned char __wine_dbg_get_channel_flags( void *channel ) { return 0xf; }
WINAPI const char *__wine_dbg_strdup( const char *str )
{
    static __thread char buffer[256];
    return strncpy( buffer, str, 255 );
}
WINAPI int __wine_dbg_output( const char *str )
{
    pthread_mutex_lock( &log_lock );
    strncat( log_text, str, sizeof(log_text) - strlen( log_text ) - 1 );
    pthread_mutex_unlock( &log_lock );
    return strlen( str );
}
static void driver_log( const char *fmt, ... )
{
    char line[1024];
    va_list args;

    va_start( args, fmt );
    vsnprintf( line, sizeof(line), fmt, args );
    va_end( args );
    __wine_dbg_output( line );
}
WINAPI int __wine_dbg_header( int cls, void *channel, const char *function ) { return 0; }

/* Wine's headers read the thread's ID from the TEB, which gs points to */
static void guest_thread( void )
{
    uint64_t *teb = calloc( 1, 4096 );
    static __thread uint64_t *keep;

    teb[6] = (uint64_t)teb;
    teb[9] = gettid();
    keep = teb;
    (void)keep;
    syscall( SYS_arch_prctl, ARCH_SET_GS, teb );
}

/***********************************************************************
 * The guest: the exports and methods as steam_api64.dll calls them
 */

struct message { int user, id; void *data; int size, pad; };
_Static_assert( sizeof(struct message) == 24, "Win64 message" );

extern WINAPI void *CreateInterface( const char *version, int *code );
extern WINAPI unsigned char Steam_BGetCallback( int pipe, struct message *msg, int *call );
extern WINAPI unsigned char Steam_FreeLastCallback( int pipe );
extern WINAPI unsigned char Steam_GetAPICallResult( int pipe, uint64_t call, void *data, int size, int id, unsigned char *failed );
extern WINAPI unsigned char Steam_IsKnownInterface( const char *version );
extern WINAPI void Steam_NotifyMissingInterface( int pipe, const char *version );
extern WINAPI void Steam_ReleaseThreadLocalMemory( int thread_exit );

struct object { void **vtbl; };
#define CALL(ret,obj,slot,types,...) (((ret (WINAPI *) types)((struct object *)(obj))->vtbl[slot])( obj, ##__VA_ARGS__ ))
#define create_pipe()       CALL( int, client, 0, (void *) )
#define release_pipe(p)     CALL( unsigned char, client, 1, (void *, int), p )
#define connect_user(p)     CALL( int, client, 2, (void *, int), p )
#define release_user(p,u)   CALL( void, client, 4, (void *, int, int), p, u )
#define get_user(a,b,v)     CALL( void *, client, 5, (void *, int, int, const char *), a, b, v )
#define get_utils(p,v)      CALL( void *, client, 9, (void *, int, const char *), p, v )
#define get_generic(u,p,v)  CALL( void *, client, 12, (void *, int, int, const char *), u, p, v )
#define get_apps(u,p,v)     CALL( void *, client, 15, (void *, int, int, const char *), u, p, v )
#define no_pipe_left()      CALL( unsigned char, client, 22, (void *) )
#define set_registered(f)   CALL( void, client, 30, (void *, void *), f )
#define logged_on()         CALL( unsigned char, user, 1, (void *) )
#define app_id()            CALL( unsigned int, utils, 9, (void *) )

static int failures;
static const char *current;
static struct fake *fake;
static fake_post_fn fake_post;
static void *client, *user, *utils;
static int pipe_handle, user_handle_;
static __thread bool on_guest;
static bool registered_163;
static int registered_calls;

#define ok(cond,...) do { if (!(cond)) { failures++; \
    fprintf( stderr, "%s:%d: %s:", current, __LINE__, #cond ); fprintf( stderr, " " __VA_ARGS__ ); fputc( '\n', stderr ); } } while (0)

static WINAPI unsigned int registered( int id )
{
    ok( on_guest, "the guest's function ran on a native thread" );
    __atomic_add_fetch( &registered_calls, 1, __ATOMIC_RELAXED );
    return id != 163 || __atomic_load_n( &registered_163, __ATOMIC_ACQUIRE );
}
static void set_163( bool on ) { __atomic_store_n( &registered_163, on, __ATOMIC_RELEASE ); }

static void set_fake( enum fake_ticket mode )
{
    pthread_mutex_lock( &fake->lock );
    fake->mode = mode;
    pthread_mutex_unlock( &fake->lock );
}
#define with_fake(statement) do { pthread_mutex_lock( &fake->lock ); statement; pthread_mutex_unlock( &fake->lock ); } while (0)
static int read_fake( int *field )
{
    int ret;
    with_fake( ret = *field );
    return ret;
}

static char library[1200];

static void find_fake( void )
{
    void *lib = dlopen( library, RTLD_NOW | RTLD_LOCAL );

    if (!lib) { fprintf( stderr, "%s\n", dlerror() ); exit( 2 ); }
    fake = ((fake_state_fn)dlsym( lib, "fake_state" ))();
    fake_post = (fake_post_fn)dlsym( lib, "fake_post" );
}

static void attach( void )
{
    guest_thread();
    on_guest = true;
    ok( DllMain( &pinned, 1, NULL ) );
}

/* as SteamAPI_Init does it */
static bool start_session( void )
{
    int code = -1;

    if (!(client = CreateInterface( "SteamClient023", &code ))) { ok( code == 1 ); return false; }
    ok( !code && pinned );
    if (!(pipe_handle = create_pipe())) return false;
    if (!(user_handle_ = connect_user( pipe_handle ))) return false;
    set_registered( registered );
    ok( pipe_handle != user_handle_, "a mixed up pair wouldn't show" );
    user = get_user( pipe_handle, user_handle_, "SteamUser023" );
    utils = get_generic( 0, pipe_handle, "SteamUtils010" );
    ok( user && utils );
    return user && utils;
}
static void end_session( void )
{
    release_user( pipe_handle, user_handle_ );
    ok( release_pipe( pipe_handle ) );
    ok( no_pipe_left() );
}
static void start( void )
{
    attach();
    find_fake();
    if (!start_session()) { fprintf( stderr, "%s: no session: %s\n", current, log_text ); exit( 1 ); }
}

/* one callback as SteamAPI_RunCallbacks takes it, with the clearing after the handler */
static bool pump_one( struct message *msg, unsigned char *copy )
{
    struct message second;
    int call = -1;

    if (!Steam_BGetCallback( pipe_handle, msg, &call )) return false;
    ok( msg->user == user_handle_ && !call && msg->size <= 32 );
    memcpy( copy, msg->data, msg->size );
    ok( !Steam_BGetCallback( pipe_handle, &second, NULL ), "two callbacks lent at once" );
    memset( msg->data, 0, msg->size );
    ok( Steam_FreeLastCallback( pipe_handle ) );
    ok( !Steam_FreeLastCallback( pipe_handle ), "freed twice" );
    return true;
}
static bool wait_one( struct message *msg, unsigned char *copy )
{
    int64_t end = steam_now_ms() + 5000;

    while (steam_now_ms() < end)
    {
        CALL( void, utils, 14, (void *) );
        if (pump_one( msg, copy )) return true;
        usleep( 2000 );
    }
    return false;
}
static int drain( void )
{
    unsigned char copy[32];
    struct message msg;
    int n = 0;

    while (pump_one( &msg, copy )) n++;
    return n;
}

/* the ticket memory ends at a page nobody can touch */
static unsigned char *ticket_page;
static unsigned int get_ticket( int capacity, unsigned int *length )
{
    unsigned char *buffer;
    unsigned int ret, i;

    if (!ticket_page)
    {
        ticket_page = mmap( NULL, 3 * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
        mprotect( ticket_page + 2 * 4096, 4096, PROT_NONE );
    }
    buffer = ticket_page + 2 * 4096 - capacity;
    memset( ticket_page, 0xaa, 2 * 4096 );
    *length = 77;
    set_163( false );
    ret = CALL( unsigned int, user, 13, (void *, void *, int, unsigned int *, const void *), buffer, capacity, length, NULL );
    if (ret)
    {
        ok( *length == 264 && !memcmp( buffer, FAKE_TICKET, strlen( FAKE_TICKET ) ), "length %u", *length );
        for (i = 264; i < (unsigned int)capacity; i++) if (buffer[i]) break;
        ok( i == (unsigned int)capacity );
    }
    else
    {
        ok( !*length, "length %u without a ticket", *length );
        for (i = 0; i < (unsigned int)capacity; i++) if (buffer[i]) break;
        ok( i == (unsigned int)capacity, "ticket bytes left behind" );
    }
    for (i = 0; i < 2 * 4096u - capacity; i++) if (ticket_page[i] != 0xaa) break;
    ok( i == 2 * 4096u - capacity, "wrote before the buffer" );
    return ret;
}

/* what GW2 does once it has a handle */
static void take_163( unsigned int handle )
{
    unsigned char copy[32];
    struct message msg;
    uint32_t data[2];

    ok( !Steam_BGetCallback( pipe_handle, &msg, NULL ), "163 before its handler is registered" );
    set_163( true );
    if (!pump_one( &msg, copy )) { ok( 0, "no 163 right after the handle" ); return; }
    memcpy( data, copy, 8 );
    ok( msg.id == 163 && msg.size == 8 && data[0] == handle && data[1] == 1 );
    set_163( false );
}
static void good_ticket( void )
{
    unsigned int length, handle;

    set_fake( TICKET_OK );
    handle = get_ticket( 4096, &length );
    ok( handle, "no ticket" );
    if (handle) take_163( handle );
}

/* nothing secret is in what the module printed */
static void check_log( void )
{
    static const char *const secrets[] = { FAKE_TICKET, "76561198", "5a5a01", "5a5a77", "5921281", "5921399", "2119630848",
                                           "7e57", "81985529216486896", "cba987", "/tmp/", "Application Support" };
    unsigned int i;

    for (i = 0; i < sizeof(secrets) / sizeof(secrets[0]); i++)
        ok( !strcasestr( log_text, secrets[i] ), "the log has %s:\n%s", secrets[i], log_text );
}

static void finish( void )
{
    if (fake)
    {
        ok( !read_fake( &fake->errors ) );
        ok( !read_fake( &fake->pipes ) && !read_fake( &fake->users ) );
        ok( read_fake( &fake->fetches ) == read_fake( &fake->frees ), "each callback is freed once" );
    }
    check_log();
}

/***********************************************************************
 * Cases
 */

static void test_surface( void )
{
    static const char *const more[] = { "SteamFriends018", "SteamInput006", "SteamController008", "STEAMVIDEO_INTERFACE_V007" };
    unsigned char failed = 9;
    uint64_t id[3] = { 1, 2, 3 }, *ret;
    void *apps;
    unsigned int i;
    int code = 0;

    attach();
    ok( !CreateInterface( "SteamClient017", &code ) && code == 1 );
    ok( !CreateInterface( "SteamClient024", NULL ) && !CreateInterface( NULL, NULL ) );
    ok( !Steam_IsKnownInterface( "SteamUser023" ), "known without a session" );
    find_fake();
    ok( start_session() );
    ok( read_fake( &fake->pipes ) == 1 && read_fake( &fake->users ) == 1 );
    ok( !create_pipe(), "a second session" );

    ok( get_user( user_handle_, pipe_handle, "SteamUser023" ) == user );
    ok( !get_user( user_handle_, user_handle_, "SteamUser023" ) && !get_user( pipe_handle, pipe_handle, "SteamUser023" ) );
    ok( !get_user( user_handle_, pipe_handle, "SteamUser024" ) );
    ok( get_generic( user_handle_, pipe_handle, "SteamUser023" ) == user );
    ok( !get_generic( pipe_handle, user_handle_, "SteamUser023" ), "only GetISteamUser takes both orders" );
    ok( get_utils( pipe_handle, "SteamUtils010" ) == utils && !get_utils( user_handle_, "SteamUtils010" ) );
    apps = get_apps( user_handle_, pipe_handle, "STEAMAPPS_INTERFACE_VERSION009" );
    ok( apps && !get_apps( pipe_handle, user_handle_, "STEAMAPPS_INTERFACE_VERSION009" ) );
    for (i = 0; i < 4; i++) ok( !get_generic( user_handle_, pipe_handle, more[i] ) );

    ret = CALL( uint64_t *, user, 2, (void *, uint64_t *), &id[1] );
    ok( ret == &id[1] && id[0] == 1 && id[1] == FAKE_STEAMID && id[2] == 3, "GetSteamID's hidden pointer" );
    ok( CALL( int, user, 0, (void *) ) == user_handle_ && logged_on() == 1 );
    ok( app_id() == 1284210 && CALL( unsigned char, utils, 17, (void *) ) == 1 );
    ok( CALL( unsigned char, apps, 6, (void *, unsigned int), 1284210 ) == 1 );
    ok( CALL( unsigned char, apps, 6, (void *, unsigned int), 480 ) == 0 );
    for (i = 0; i < 64; i++) if (i != 6) ok( !CALL( uint64_t, apps, i, (void *) ) );
    ok( !CALL( uint64_t, client, 63, (void *) ) && !CALL( uint64_t, user, 3, (void *) ) );
    ok( strstr( log_text, "SteamUser023 method 3 isn't supported" ) != NULL );
    ok( strstr( log_text, "SteamClient023 method 63 isn't supported" ) != NULL );

    ok( !Steam_GetAPICallResult( pipe_handle, 1, id, 8, 703, &failed ) && !failed );
    Steam_ReleaseThreadLocalMemory( 1 );
    Steam_NotifyMissingInterface( pipe_handle, "SteamUser099" );
    ok( strstr( log_text, "SteamUser099" ) != NULL );
    end_session();
    ok( !logged_on() && !app_id() );
    finish();
}

static void test_versions( void )
{
    static const char *const versions[] = { "SteamUtils010", "SteamNetworkingUtils004", "STEAMAPPS_INTERFACE_VERSION009",
        "SteamController008", "SteamFriends018", "STEAMHTMLSURFACE_INTERFACE_VERSION_005", "STEAMHTTP_INTERFACE_VERSION003",
        "SteamInput006", "STEAMINVENTORY_INTERFACE_V003", "SteamMatchMakingServers002", "SteamMatchMaking009",
        "STEAMMUSIC_INTERFACE_VERSION001", "SteamNetworkingMessages002", "SteamNetworkingSockets012", "SteamNetworking006",
        "STEAMPARENTALSETTINGS_INTERFACE_VERSION001", "SteamParties002", "STEAMREMOTEPLAY_INTERFACE_VERSION004",
        "STEAMREMOTESTORAGE_INTERFACE_VERSION016", "STEAMSCREENSHOTS_INTERFACE_VERSION003", "STEAMUGC_INTERFACE_VERSION021",
        "STEAMUSERSTATS_INTERFACE_VERSION013", "SteamUser023", "STEAMVIDEO_INTERFACE_V007" };
    char longer[300];
    int i;

    attach();
    find_fake();
    strcpy( fake->missing, "STEAMUGC_INTERFACE_VERSION021" );
    ok( start_session() );
    for (i = 0; i < 24; i++)
        ok( Steam_IsKnownInterface( versions[i] ) == !!strcmp( versions[i], fake->missing ), "%s", versions[i] );
    memset( longer, 'x', 299 );
    longer[299] = 0;
    ok( !Steam_IsKnownInterface( "SteamUser024" ) && !Steam_IsKnownInterface( "steamuser023" ) );
    ok( !Steam_IsKnownInterface( "" ) && !Steam_IsKnownInterface( NULL ) && !Steam_IsKnownInterface( longer ) );
    end_session();
    ok( !Steam_IsKnownInterface( versions[0] ) );
    finish();
}

static void test_refused_sessions( void )
{
    static const struct { size_t field; const char *word; } faults[] =
    {
        { offsetof( struct fake, no_client ), "client_missing" },
        { offsetof( struct fake, no_pipe ), "pipe_failed" },
        { offsetof( struct fake, no_user ), "user_failed" },
        { offsetof( struct fake, no_apps ), "interface_missing" },
        { offsetof( struct fake, wrong_handle ), "wrong_user" },
        { offsetof( struct fake, wrong_app ), "wrong_app" },
        { offsetof( struct fake, signed_out ), "not_logged_on" },
        { offsetof( struct fake, no_licence ), "not_subscribed" },
    };
    unsigned int i;

    attach();
    find_fake();
    for (i = 0; i < sizeof(faults) / sizeof(faults[0]); i++)
    {
        int *field = (int *)((char *)fake + faults[i].field);

        log_text[0] = 0;
        with_fake( *field = 1 );
        pipe_handle = 0;
        ok( !start_session(), "%s", faults[i].word );
        ok( strstr( log_text, faults[i].word ) != NULL, "%s: %s", faults[i].word, log_text );
        ok( !read_fake( &fake->users ), "%s left a user", faults[i].word );
        if (pipe_handle) ok( release_pipe( pipe_handle ) );
        with_fake( *field = 0 );
    }
    ok( start_session(), "nothing of a failed start is kept" );
    good_ticket();
    end_session();
    finish();
}

static void test_cycles( void )
{
    static const struct { enum fake_ticket mode; int delay; bool good, cancelled; } faults[20] =
    {
        { TICKET_OK, 0, true }, { TICKET_DELAYED, STEAM_TICKET_MS / 2, true }, { TICKET_LOST, 0, false, true },
        { TICKET_WRONG_USER, 0, false, true }, { TICKET_REFUSED, 0, false, true }, { TICKET_SHORT_DATA, 0, false, true },
        { TICKET_LONG_DATA, 0, false, true }, { TICKET_NO_DATA, 0, false, true }, { TICKET_STALE_FIRST, 0, true },
        { TICKET_STALE_ONLY, 0, false, true }, { TICKET_NO_HANDLE, 0, false }, { TICKET_EMPTY, 0, false, true },
        { TICKET_TOO_LONG, 0, false, true }, { TICKET_DISCONNECT, 0, false, true }, { TICKET_FLOOD, 0, false, true },
        { TICKET_LATE, STEAM_TICKET_MS + 60, false, true }, { TICKET_REFUSED, 0, false, true }, { TICKET_DELAYED, 30, true },
        { TICKET_LOST, 0, false, true }, { TICKET_OK, 0, true },
    };
    int i, cancels, first_pipe = 0;
    unsigned int handle, length;
    struct message msg;
    int64_t took;

    attach();
    find_fake();
    for (i = 0; i < 20; i++)
    {
        if (!start_session()) { ok( 0, "cycle %d has no session", i ); return; }
        ok( pipe_handle != first_pipe );
        if (first_pipe) ok( !release_pipe( first_pipe ), "an old pipe still works" );
        first_pipe = pipe_handle;
        cancels = read_fake( &fake->cancels );
        with_fake( fake->delay_ms = faults[i].delay );
        set_fake( faults[i].mode );
        took = steam_now_ms();
        handle = get_ticket( 4096, &length );
        took = steam_now_ms() - took;
        ok( !!handle == faults[i].good, "cycle %d", i );
        ok( took < STEAM_TICKET_MS + 1000, "cycle %d took %d ms", i, (int)took );
        if (handle) take_163( handle );
        else
        {
            set_163( true );
            ok( !Steam_BGetCallback( pipe_handle, &msg, NULL ), "cycle %d: a 163 without a handle", i );
            if (faults[i].mode == TICKET_LATE)
            {
                usleep( 400000 );
                ok( !Steam_BGetCallback( pipe_handle, &msg, NULL ), "a late 163 came through" );
            }
        }
        /* the next ticket of the same session, which also waits for the owner to have cancelled */
        good_ticket();
        ok( read_fake( &fake->cancels ) == cancels + faults[i].cancelled, "cycle %d: cancelled once if at all", i );
        ok( drain() == 0 );
        end_session();
    }
    finish();
}

static void test_callbacks( void )
{
    unsigned char copy[32], txn[24] = { 0 }, overlay[16] = { 0 }, expect[32];
    uint32_t app = 1284210, pid = 0x11223344;
    uint64_t order = 0xfedcba9876543210ull;
    struct message msg;
    int i;

    start();
    memcpy( txn, &app, 4 );
    memcpy( txn + 4, &order, 8 );
    for (i = 0; i < 2; i++)
    {
        txn[12] = i;
        txn[13] = txn[14] = txn[15] = 0x99;  /* padding, which isn't to reach the game */
        fake_post( FAKE_USER, 152, txn, 16 );
        ok( wait_one( &msg, copy ) && msg.id == 152 && msg.size == 24 );
        memset( expect, 0, 32 );
        memcpy( expect, &app, 4 );
        memcpy( expect + 8, &order, 8 );
        expect[16] = i;
        ok( !memcmp( copy, expect, 24 ), "152 with %d", i );

        overlay[0] = i;
        overlay[1] = !i;
        overlay[2] = overlay[3] = 0x99;
        memcpy( overlay + 4, &app, 4 );
        memcpy( overlay + 8, &pid, 4 );
        fake_post( FAKE_USER, 331, overlay, 12 );
        ok( wait_one( &msg, copy ) && msg.id == 331 && msg.size == 16 );
        memset( expect, 0, 32 );
        expect[0] = i;
        expect[1] = !i;
        memcpy( expect + 4, &app, 4 );
        memcpy( expect + 8, &pid, 4 );
        ok( !memcmp( copy, expect, 16 ), "331 with %d", i );
    }

    /* whatever isn't exactly what I know is dropped, counted, and freed */
    log_text[0] = 0;
    fake_post( FAKE_USER, 152, txn, 24 );
    fake_post( FAKE_USER, 152, txn, 12 );
    fake_post( FAKE_USER, 152, NULL, 16 );
    fake_post( FAKE_USER + 1, 152, txn, 16 );
    fake_post( FAKE_USER, 331, overlay, 16 );
    fake_post( FAKE_USER, 331, overlay, 8 );
    app = 480;
    memcpy( txn, &app, 4 );
    fake_post( FAKE_USER, 152, txn, 16 );
    fake_post( FAKE_USER, 163, txn, 8 );      /* nobody's ticket */
    fake_post( FAKE_USER, 703, txn, 16 );     /* an ID the game has no handler for */
    fake_post( FAKE_USER, 331, overlay, 12 );
    ok( wait_one( &msg, copy ) && msg.id == 331, "the good one after the bad ones" );
    ok( !drain() );
    ok( strstr( log_text, "refused 7 callbacks" ) != NULL, "%s", log_text );
    end_session();
    ok( !Steam_BGetCallback( pipe_handle, &msg, NULL ) );
    finish();
}

static void test_queue( void )
{
    unsigned char copy[32], txn[16] = { 0 };
    unsigned int handle, length;
    uint32_t app = 1284210;
    struct message msg;
    uint64_t i, order;

    start();
    memcpy( txn, &app, 4 );
    for (i = 0; i < 500; i++)
    {
        memcpy( txn + 4, &i, 8 );
        fake_post( FAKE_USER, 152, txn, 16 );
    }
    usleep( 400000 );
    ok( read_fake( &fake->fetches ) == 64, "a full queue leaves the rest with Steam" );
    for (i = 0; i < 500; i++)
    {
        if (!wait_one( &msg, copy )) { ok( 0, "purchase %d is lost", (int)i ); break; }
        memcpy( &order, copy + 8, 8 );
        ok( msg.id == 152 && order == i, "purchase %d", (int)i );
        if (failures) break;
    }
    ok( !drain() );

    /* a ticket's 163 stays behind the purchases that came before it */
    for (i = 0; i < 5; i++)
    {
        memcpy( txn + 4, &i, 8 );
        fake_post( FAKE_USER, 152, txn, 16 );
    }
    set_fake( TICKET_OK );
    ok( (handle = get_ticket( 264, &length )) );
    set_163( true );
    for (i = 0; i < 5; i++) ok( pump_one( &msg, copy ) && msg.id == 152 );
    ok( pump_one( &msg, copy ) && msg.id == 163 );

    /* a buffer too small for the ticket, and arguments that make no sense */
    ok( !get_ticket( 263, &length ) );
    ok( !CALL( unsigned int, user, 13, (void *, void *, int, unsigned int *, const void *), copy, 0, &length, NULL ) );
    ok( !CALL( unsigned int, user, 13, (void *, void *, int, unsigned int *, const void *), NULL, 32, &length, NULL ) );
    ok( !CALL( unsigned int, user, 13, (void *, void *, int, unsigned int *, const void *), copy, 32, NULL, NULL ) );
    ok( !CALL( unsigned int, user, 13, (void *, void *, int, unsigned int *, const void *), copy, 32, &length, copy ) );

    /* a ticket the game cancels before it saw the 163, and one it forgets */
    set_163( false );
    handle = get_ticket( 4096, &length );
    CALL( void, user, 17, (void *, unsigned int), handle );
    set_163( true );
    ok( !drain() );
    with_fake( ok( fake->last_cancel == handle ) );
    handle = get_ticket( 4096, &length );
    handle = get_ticket( 4096, &length );
    set_163( true );
    ok( pump_one( &msg, copy ) && !memcmp( copy, &handle, 4 ) && !drain(), "the forgotten ticket's 163" );
    end_session();
    finish();
}

static volatile int stop_threads;

static void *pump_thread( void *arg )
{
    struct message msg;
    int *stolen = arg;

    guest_thread();
    on_guest = true;
    while (!__atomic_load_n( &stop_threads, __ATOMIC_ACQUIRE ))
    {
        CALL( void, utils, 14, (void *) );
        if (Steam_BGetCallback( pipe_handle, &msg, NULL ))
        {
            if (msg.id == 163) ++*stolen;
            memset( msg.data, 0, msg.size );
            Steam_FreeLastCallback( pipe_handle );
        }
        sched_yield();
    }
    return NULL;
}
static void *call_thread( void *arg )
{
    uint64_t id;

    guest_thread();
    on_guest = true;
    while (!__atomic_load_n( &stop_threads, __ATOMIC_ACQUIRE ))
    {
        CALL( uint64_t *, user, 2, (void *, uint64_t *), &id );
        ok( id == FAKE_STEAMID && app_id() == 1284210 );
    }
    return NULL;
}

static void test_threads( void )
{
    pthread_t threads[4];
    unsigned int length, handle, i;
    int stolen[2] = { 0 }, taken = 0;
    unsigned char copy[32];
    struct message msg;

    start();
    set_163( true );
    for (i = 0; i < 2; i++) pthread_create( &threads[i], NULL, pump_thread, &stolen[i] );
    for (; i < 4; i++) pthread_create( &threads[i], NULL, call_thread, NULL );
    set_fake( TICKET_OK );
    for (i = 0; i < 20; i++)
    {
        int64_t end;

        if (!(handle = get_ticket( 4096, &length ))) { ok( 0, "no ticket %u", i ); continue; }
        set_163( true );
        /* two other threads pump all the time, and only this one may get it */
        for (end = steam_now_ms() + 3000; steam_now_ms() < end; )
        {
            if (!Steam_BGetCallback( pipe_handle, &msg, NULL )) continue;
            memcpy( copy, msg.data, msg.size );
            memset( msg.data, 0, msg.size );
            Steam_FreeLastCallback( pipe_handle );
            if (msg.id == 163 && !memcmp( copy, &handle, 4 )) { taken++; break; }
        }
    }
    __atomic_store_n( &stop_threads, 1, __ATOMIC_RELEASE );
    for (i = 0; i < 4; i++) pthread_join( threads[i], NULL );
    ok( taken == 20 && !stolen[0] && !stolen[1], "taken %d, stolen %d and %d", taken, stolen[0], stolen[1] );
    end_session();
    finish();
}

/* Steam's code doesn't come back from a call */
static void test_stall( void )
{
    unsigned int length;
    struct message msg;
    int64_t t;

    start();
    with_fake( fake->stall = 1 );
    set_fake( TICKET_STALL );
    t = steam_now_ms();
    ok( !get_ticket( 4096, &length ) );
    t = steam_now_ms() - t;
    ok( t >= STEAM_TICKET_MS && t < STEAM_TICKET_MS + 500, "%d ms", (int)t );
    ok( !logged_on() );
    t = steam_now_ms();
    ok( !app_id() && !logged_on() && !Steam_BGetCallback( pipe_handle, &msg, NULL ) );
    ok( steam_now_ms() - t < STEAM_CALL_MS, "waited again for an owner that is stuck" );
    with_fake( fake->stall = 0 );
    for (t = steam_now_ms() + 3000; steam_now_ms() < t && !app_id(); ) usleep( 10000 );
    ok( app_id() == 1284210, "the owner is back" );
    ok( read_fake( &fake->cancels ) == 1 );
    set_163( true );
    ok( !drain(), "the lost ticket's 163" );
    good_ticket();

    /* a connection whose caller has gone is undone */
    release_user( pipe_handle, user_handle_ );
    with_fake( fake->stall = 1 );
    ok( !connect_user( pipe_handle ) );
    with_fake( fake->stall = 0 );
    for (t = steam_now_ms() + 3000; steam_now_ms() < t && read_fake( &fake->users ); ) usleep( 10000 );
    ok( !read_fake( &fake->users ) );
    ok( (user_handle_ = connect_user( pipe_handle )) );
    user = get_user( user_handle_, pipe_handle, "SteamUser023" );
    good_ticket();
    end_session();
    finish();
}

static void test_steam_quits( void )
{
    unsigned char copy[32], overlay[12] = { 1 };
    unsigned int length;
    struct message msg;
    int frames;

    start();
    fake_post( FAKE_USER, 331, overlay, 12 );
    fake_post( FAKE_USER, 117, copy, 4 );
    ok( wait_one( &msg, copy ) && msg.id == 331, "what came before it" );
    usleep( 250000 );
    frames = read_fake( &fake->frames );
    usleep( 250000 );
    ok( read_fake( &fake->frames ) == frames, "polled a Steam that is gone" );
    ok( !get_ticket( 4096, &length ) && !read_fake( &fake->tickets ) );
    end_session();
    ok( start_session() );
    good_ticket();
    end_session();
    finish();
}

static void test_exit( void )
{
    int64_t t;

    start();
    good_ticket();
    t = steam_now_ms();
    ok( DllMain( &pinned, 0, &t ) );  /* the process ends without SteamAPI_Shutdown */
    ok( steam_now_ms() - t < 1500 );
    ok( DllMain( &pinned, 0, &t ) );
    finish();
}
static void test_exit_unused( void )
{
    attach();
    ok( DllMain( &pinned, 0, &pinned ) );
    finish();
}

static void test_real_limit( void )
{
    unsigned int length;
    int64_t t;

    start();
    set_fake( TICKET_LOST );
    t = steam_now_ms();
    ok( !get_ticket( 4096, &length ) );
    t = steam_now_ms() - t;
    ok( t >= 30000 && t < 31500, "%d ms", (int)t );
    printf( "      a ticket whose 163 never comes took %d ms\n", (int)t );
    good_ticket();
    end_session();
    finish();
}

/***********************************************************************
 * The made-up Steam's files, and whether they are trusted
 */

static char root[512], dir[1024];
static const char header[] = "// a made-up header\n#define FIXTURE 1\n";
static const char header_crlf[] = "// a made-up header\r\n#define FIXTURE 1\r\n";
static const char *self_dir;

static void sh( const char *fmt, ... )
{
    char cmd[4096];
    va_list args;

    va_start( args, fmt );
    vsnprintf( cmd, sizeof(cmd), fmt, args );
    va_end( args );
    if (system( cmd )) { fprintf( stderr, "failed: %s\n", cmd ); exit( 2 ); }
}
static void put( const char *folder, const char *name, const void *data, size_t size )
{
    char path[1600];
    FILE *f;

    snprintf( path, sizeof(path), "%s/%s", folder, name );
    if (!(f = fopen( path, "w" )) || fwrite( data, 1, size, f ) != size || fclose( f )) { perror( path ); exit( 2 ); }
}
static size_t put32( unsigned char *p, uint32_t v, bool big )
{
    int i;
    for (i = 0; i < 4; i++) p[i] = v >> (big ? 24 - 8 * i : 8 * i);
    return 4;
}

/* an arm64 library that loads <deps>, alone or as the second half of a universal file */
static size_t macho( unsigned char *out, const char *const *deps, bool universal )
{
    unsigned char *p = out, *start;
    uint32_t count = 0;
    size_t pos = 32;

    memset( out, 0, 4096 );
    if (universal) p += 48;
    start = p;
    for (; *deps; deps++, count++)
    {
        uint32_t size = (24 + strlen( *deps ) + 8) & ~7;

        put32( p + pos, 0xc, false );
        put32( p + pos + 4, size, false );
        put32( p + pos + 8, 24, false );
        strcpy( (char *)p + pos + 24, *deps );
        pos += size;
    }
    put32( p, 0xfeedfacf, false );
    put32( p + 4, CPU_ARM64, false );
    put32( p + 16, count, false );
    if (!universal) return pos;
    p = out;
    p += put32( p, 0xcafebabe, true );
    p += put32( p, 2, true );
    p += put32( p, 0x01000007, true ); p += put32( p, 3, true ); p += put32( p, 0, true ); p += put32( p, 8, true ); p += put32( p, 0, true );
    p += put32( p, CPU_ARM64, true ); p += put32( p, 0, true ); p += put32( p, 48, true ); p += put32( p, pos, true ); p += put32( p, 0, true );
    /* the two entries are 40 bytes after the first 8 */
    (void)start;
    return 48 + pos;
}

#define SYSTEM "/usr/lib/libSystem.B.dylib"
static const char *const client_deps[] = { "@loader_path/libtier0_s.dylib", "@loader_path/libvstdlib_s.dylib",
                                           "@loader_path/libaudio.dylib", SYSTEM, NULL };

/* the running Steam as the kernel would describe it. After the first look at it comes <later>. */
static const uint8_t arm64_cdhash[CDHASH_SIZE] = { 0xf0, 0x04, 0x41, 0x69, 0x62, 0x27, 0xf2, 0x9a, 0x11, 0x8c,
                                                   0x66, 0x78, 0xa6, 0xa2, 0xca, 0xe4, 0x7d, 0x69, 0xa8, 0xb6 };
static const uint8_t x86_64_cdhash[CDHASH_SIZE] = { 0xe3, 0x7d, 0x6b, 0xed, 0xd9, 0x52, 0x72, 0x7e, 0xde, 0x8c,
                                                    0xec, 0xe1, 0x2e, 0xf9, 0xb4, 0x90, 0x68, 0x59, 0xb4, 0xae };
static struct { struct process first, later; bool exits; int looks; } steam;

static int list_processes( pid_t *pids, int size )
{
    steam.looks = 0;
    if (!getenv( "STEAM_FIXTURE_RUNNING" )) return 0;
    pids[0] = 1234;
    return sizeof(pids[0]);
}
static bool read_process( pid_t pid, struct process *process )
{
    *process = steam.looks ? steam.later : steam.first;
    return !steam.looks++ || !steam.exits;
}
static void steam_runs( const char *folder )
{
    memset( &steam, 0, sizeof(steam) );
    snprintf( steam.first.path, sizeof(steam.first.path), "%s/steam_osx", folder );
    steam.first.start_sec = 1000;
    steam.first.flags = 0x20000000 | CS_VALID;  /* CS_SIGNED */
    memcpy( steam.first.cdhash, arm64_cdhash, CDHASH_SIZE );
    steam.later = steam.first;
}
static void fresh_tree( const char *tree )
{
    static const char *const tier0[] = { "@loader_path/crashhandler.dylib", SYSTEM, NULL };
    static const char *const sibling[] = { "@loader_path/libtier0_s.dylib", "/System/Library/Frameworks/CoreAudio.framework/CoreAudio", NULL };
    static const char *const crash[] = { "@loader_path/" BREAKPAD_DIR "Breakpad", NULL };
    static const char *const breakpad[] = { "@loader_path/Resources/breakpadUtilities.dylib", NULL };
    static const char *const util[] = { SYSTEM, NULL };
    static const char *const *const deps[OBJECT_COUNT] = { client_deps, tier0, sibling, sibling, crash, util, breakpad, tier0 };
    unsigned char image[4096];
    char name[256];
    unsigned int i;

    sh( "rm -rf '%s'; mkdir -p '%s/Applications/Steam.app/Contents/MacOS' '%s/" BREAKPAD_DIR "Headers' '%s/" BREAKPAD_DIR "Resources' '%s/"
        BREAKPAD_DIR "_CodeSignature'; chmod -R go-w '%s'", root, root, dir, dir, dir, root );
    sh( "cp '%s/libfake.so' '%s/steamclient.dylib'; rm -f '%s/asked'; cp '%s/codesign.sh' '%s/codesign'", self_dir, dir, root, self_dir, root );
    for (i = 0; i < OBJECT_COUNT; i++)
    {
        if (i) put( dir, objects[i].file, "x", 1 );
        snprintf( name, sizeof(name), "%s.macho", objects[i].file );
        put( dir, name, image, macho( image, deps[i], !i ) );
    }
    sh( "cp '%s/libfake_nofree.so' '%s/gameoverlayrenderer.dylib'", self_dir, dir );
    put( dir, BREAKPAD_DIR "_CodeSignature/CodeResources", "seal", 4 );
    if (!strcmp( tree, "signed_header" )) put( dir, BREAKPAD_DIR "Headers/Breakpad.h", header, sizeof(header) - 1 );
    else put( dir, BREAKPAD_DIR "Headers/Breakpad.h", header_crlf, sizeof(header_crlf) - 1 );
    put( dir, "steam_osx", "x", 1 );
    sh( "cp '%s/steam_osx' '%s/Applications/Steam.app/Contents/MacOS/'", dir, root );
    steam_runs( dir );
    put( root, "header", header_crlf, sizeof(header_crlf) - 1 );
    put( root, "tree", tree, strlen( tree ) );
    setenv( "STEAM_FIXTURE_RUNNING", "1", 1 );
}

static char marker[600];

/* expects a refusal with <word>, before anything of the library ran */
static void refuse( const char *word )
{
    int code = 0;

    remove( marker );
    log_text[0] = 0;
    ok( !CreateInterface( "SteamClient023", &code ) && code == 1, "%s", word );
    ok( strstr( log_text, word ) != NULL, "wanted %s: %s", word, log_text );
    ok( access( marker, F_OK ), "%s: the library was loaded", word );
}

static void test_trust( void )
{
    static const struct { const char *tree, *word; } trees[] =
    {
        { "app_bad", "app_signature" }, { "sibling_bad", "library_signature" }, { "binary_bad", "library_signature" },
        { "second_resource", "library_signature" }, { "added_resource", "library_signature" },
        { "new_words", "library_signature" }, { "other_arch", "library_signature" },
    };
    static const char *const foreign[] = { "/opt/evil.dylib", NULL }, *const outside[] = { "@loader_path/../evil.dylib", NULL },
                      *const unknown[] = { "@loader_path/evil.dylib", NULL }, *const rpath[] = { "@rpath/libtier0_s.dylib", NULL };
    const char *const *const bad_deps[] = { foreign, outside, unknown, rpath };
    unsigned char image[4096];
    char name[2048];
    unsigned int i;

    attach();
    setenv( "STEAM_FIXTURE_LOADED", marker, 1 );
    for (i = 0; i < sizeof(trees) / sizeof(trees[0]); i++) { fresh_tree( trees[i].tree ); refuse( trees[i].word ); }

    fresh_tree( "" );
    put( dir, BREAKPAD_DIR "Headers/Breakpad.h", "// another header\r\n", 19 );
    refuse( "library_signature" );
    fresh_tree( "changing" );
    refuse( "library_signature" );
    for (i = 0; i < 4; i++)
    {
        fresh_tree( "" );
        put( dir, "steamclient.dylib.macho", image, macho( image, bad_deps[i], i & 1 ) );
        refuse( "dependency" );
    }
    for (i = 0; i < OBJECT_RENDERER; i++)
    {
        fresh_tree( "" );
        snprintf( name, sizeof(name), "%s/%s", dir, objects[i].file );
        remove( name );
        refuse( "library_missing" );
        ok( !symlink( "/etc/hosts", name ) );
        refuse( "library_missing" );
    }
    fresh_tree( "" );
    sh( "chmod o+w '%s'", dir );
    refuse( "owner_or_mode" );
    fresh_tree( "" );
    sh( "mv '%s/Applications/Steam.app' '%s/x'; ln -s '%s/x' '%s/Applications/Steam.app'", root, root, root, root );
    refuse( "app_signature" );
    fresh_tree( "" );
    unsetenv( "STEAM_FIXTURE_RUNNING" );
    refuse( "steam_not_running" );
    check_log();

    /* the header as Valve ships it is the one exception, and one that is signed right needs none.
     * An overlay that isn't loaded doesn't matter. */
    fresh_tree( "renderer_bad" );
    log_text[0] = 0;
    ok( CreateInterface( "SteamClient023", NULL ) != NULL, "%s", log_text );
    ok( !access( marker, F_OK ) );
    check_log();
}
static void test_trust_signed( void )
{
    fresh_tree( "signed_header" );
    start();
    good_ticket();
    end_session();
    finish();
}

/* the running Steam: the kernel's flags and hash, codesign's report, and what changes in between */
static void test_running( void )
{
    static const char *const bad_trees[] = { "steam_bad", "steam_swapped", "steam_long" };
    static const uint32_t bad_flags[] = { 0, CS_ADHOC, CS_VALID | CS_ADHOC, CS_VALID | CS_LINKER_SIGNED,
                                          CS_VALID | CS_DEBUGGED, 0x20000000 };
#define HASH "f00441696227f29a118c6678a6a2cae47d69a8b6"
    static const struct { const char *report; bool good; } reports[] =
    {
        { "CDHash=" HASH "\n", true }, { "Page size=16384\nCDHash=" HASH "\nAuthority=x\n", true },
        { "", false }, { "CDHash=", false }, { "CDHash=\n", false }, { "CDHash=" HASH, false },
        { "CDHash=f00441696227f29a118c6678a6a2cae47d69a8b\n", false }, { "CDHash=" HASH "00\n", false },
        { "CDHash=" HASH " \n", false }, { "CDHash= " HASH "\n", false },
        { "CDHash=F00441696227F29A118C6678A6A2CAE47D69A8B6\n", false },
        { "CDHash=g00441696227f29a118c6678a6a2cae47d69a8b6\n", false },
        { "CDHash=f00441696227f29a118c6678a6a2cae47d69a8b7\n", false },
        { "CandidateCDHash sha256=" HASH "\n", false }, { "xCDHash=" HASH "\n", false },
        { "CDHash=" HASH "\nCDHash=" HASH "\n", false }, { "CDHash=x\nCDHash=" HASH "\n", false },
    };
#undef HASH
    struct steam_trust trust;
    char app[600], other[1200];
    unsigned int i;

    for (i = 0; i < sizeof(reports) / sizeof(reports[0]); i++)
    {
        char *copy = strdup( reports[i].report );
        ok( report_has_cdhash( copy, arm64_cdhash ) == reports[i].good, "report %u", i );
        free( copy );
    }

    memset( &trust, 0, sizeof(trust) );
    ok( set_places( &trust ) );
    ok( steam_running_check( &trust ) == REASON_ok && steam.looks == 2 );
    snprintf( app, sizeof(app), "%s/Applications/Steam.app/Contents/MacOS", root );
    steam_runs( app );
    ok( steam_running_check( &trust ) == REASON_ok );
    for (i = 0; i < 2; i++)
    {
        fresh_tree( i ? "steam_thin" : "" );
        memcpy( steam.first.cdhash, x86_64_cdhash, CDHASH_SIZE );
        steam.later = steam.first;
        ok( steam_running_check( &trust ) == REASON_ok, "x86_64, %u", i );
    }

#define UNTRUSTED(...) ok( steam_running_check( &trust ) == REASON_steam_process_untrusted, __VA_ARGS__ )
    for (i = 0; i < sizeof(bad_trees) / sizeof(bad_trees[0]); i++)
    {
        fresh_tree( bad_trees[i] );
        UNTRUSTED( "%s", bad_trees[i] );
    }
    fresh_tree( "" );
    for (i = 0; i < 2 * sizeof(bad_flags) / sizeof(bad_flags[0]); i++)
    {
        steam_runs( dir );
        *(i & 1 ? &steam.later.flags : &steam.first.flags) = bad_flags[i / 2];
        UNTRUSTED( "flags %08x, look %u", bad_flags[i / 2], i & 1 );
    }
    steam_runs( dir );
    steam.first.cdhash[CDHASH_SIZE - 1] ^= 1;
    steam.later = steam.first;
    UNTRUSTED( "another program's hash" );
    steam_runs( dir );
    memcpy( steam.later.cdhash, x86_64_cdhash, CDHASH_SIZE );
    UNTRUSTED( "a hash that changed" );
    steam_runs( dir );
    steam.later.start_sec++;
    UNTRUSTED( "a pid that went to another process" );
    steam_runs( dir );
    snprintf( steam.later.path, sizeof(steam.later.path), "%s/steam_osx", app );
    UNTRUSTED( "a pid that runs another file" );
    steam_runs( dir );
    steam.exits = true;
    UNTRUSTED( "Steam quit during the check" );

    steam_runs( dir );
    snprintf( other, sizeof(other), "%s/steam_osx", dir );
    sh( "mv '%s' '%s/x'; ln -s '%s/x' '%s'", other, root, root, other );
    UNTRUSTED( "a link" );
#undef UNTRUSTED
    steam_runs( root );
    ok( steam_running_check( &trust ) == REASON_steam_not_running, "a steam_osx from elsewhere" );
}

/* the library stands in for the overlay's, and its place in the process is a real one */
static void load_image( const char *folder, const char *name )
{
    char path[1200];

    snprintf( path, sizeof(path), "%s/%s", folder, name );
    ok( dlopen( path, RTLD_NOW | RTLD_LOCAL ) != NULL, "%s", dlerror() );
}
static void test_overlay_images( void )
{
    static const char *const foreign[] = { "/opt/evil.dylib", NULL };
    struct steam_trust trust;
    unsigned char image[4096];

    ok( !steam_overlay_loaded() );
    load_image( dir, "gameoverlayrenderer.dylib" );
    ok( steam_overlay_loaded() );
    ok( !steam_trust_check( &trust, false ) && !steam_trust_images( &trust ), "an overlay I didn't check" );
    ok( !steam_trust_check( &trust, true ) && steam_trust_images( &trust ) );

    attach();
    setenv( "STEAM_FIXTURE_LOADED", marker, 1 );
    fresh_tree( "renderer_bad" );
    refuse( "library_signature" );
    fresh_tree( "" );
    put( dir, "gameoverlayrenderer.dylib.macho", image, macho( image, foreign, false ) );
    refuse( "dependency" );
    fresh_tree( "" );
    sh( "mv '%s/gameoverlayrenderer.dylib' '%s/x'", dir, root );
    refuse( "library_missing" );
    sh( "ln -s '%s/x' '%s/gameoverlayrenderer.dylib'", root, dir );
    refuse( "library_missing" );

    fresh_tree( "" );
    log_text[0] = 0;
    ok( CreateInterface( "SteamClient023", NULL ) != NULL, "%s", log_text );
    check_log();
}
static void test_overlay_elsewhere( void )
{
    sh( "cp '%s/libfake.so' '%s/gameoverlayrenderer.dylib'", self_dir, root );
    load_image( root, "gameoverlayrenderer.dylib" );
    attach();
    setenv( "STEAM_FIXTURE_LOADED", marker, 1 );
    refuse( "unexpected_image" );
}
static void test_unknown_image( void )
{
    sh( "cp '%s/libfake.so' '%s/extra.dylib'", self_dir, dir );
    load_image( dir, "extra.dylib" );
    attach();
    setenv( "STEAM_FIXTURE_LOADED", marker, 1 );
    refuse( "unexpected_image" );
}

/* the Mac driver's side. <announced>: what the driver would have started */
static char announced[1200];
static bool announce( const char *path )
{
    snprintf( announced, sizeof(announced), "%s", path );
    return true;
}
static bool asked( void )
{
    char path[600];

    snprintf( path, sizeof(path), "%s/asked", root );
    return !access( path, F_OK );
}
static void driver_start( const char *value )
{
    if (value) setenv( "WINE_MAC_STEAM_OVERLAY", value, 1 );
    else unsetenv( "WINE_MAC_STEAM_OVERLAY" );
    remove( marker );
    log_text[0] = announced[0] = 0;
    steam_overlay_check();
    steam_overlay_load();
    steam_overlay_announce();
}
static void no_overlay( const char *word )
{
    ok( strstr( log_text, word ) != NULL, "wanted %s: %s", word, log_text );
    ok( !announced[0] && access( marker, F_OK ) && !steam_overlay_loaded(), "%s", word );
    ok( !getenv( "SteamOverlayGameId" ), "%s", word );
    check_log();
}
static void test_overlay_switch( void )
{
    static const char *const off[] = { NULL, "", "0", "yes", "11" };
    unsigned int i;

    setenv( "STEAM_FIXTURE_LOADED", marker, 1 );
    unsetenv( "SteamAppId" );
    for (i = 0; i < sizeof(off) / sizeof(off[0]); i++)
    {
        driver_start( off[i] );
        no_overlay( off[i] && *off[i] ? "ignoring it" : "" );
        ok( !asked() && !getenv( "SteamAppId" ), "off, and it looked at Steam" );
        if (i < 2) ok( !log_text[0], "%s", log_text );
    }

    fresh_tree( "renderer_bad" );
    driver_start( "1" );
    no_overlay( "library_signature" );
    fresh_tree( "app_bad" );
    driver_start( "1" );
    no_overlay( "app_signature" );
    fresh_tree( "" );
    unsetenv( "STEAM_FIXTURE_RUNNING" );
    driver_start( "1" );
    no_overlay( "steam_not_running" );

    /* changed between the check and the main thread's turn */
    fresh_tree( "" );
    remove( marker );
    log_text[0] = 0;
    ok( steam_overlay_check() );
    sh( "cp '%s/libfake.so' '%s/gameoverlayrenderer.dylib'", self_dir, dir );
    steam_overlay_load();
    steam_overlay_announce();
    no_overlay( "changed_during_check" );

    fresh_tree( "" );
    driver_start( "1" );
    ok( ends_with( announced, "/gameoverlayrenderer.dylib" ) && steam_overlay_loaded(), "%s", log_text );
    ok( getenv( "SteamOverlayGameId" ) && !strstr( log_text, "err " ), "%s", log_text );
    ok( !overlay_trust && !overlay_ready );
    check_log();
    /* and then the login */
    start();
    good_ticket();
    end_session();
    finish();
}
static void test_interpose( void )
{
    static const int replaced, other;
    struct interpose *table;
    const void *mine, *theirs;
    Dl_info info;
    size_t i;

    find_fake();
    mine = (const void *)fake_post;
    theirs = (const void *)find_fake;
    ok( dladdr( mine, &info ) );
    /* of the exact size, so that a read past it shows */
    table = malloc( 3 * sizeof(*table) );
    table[0] = (struct interpose){ mine, &other };
    table[1] = (struct interpose){ theirs, &replaced };
    table[2] = (struct interpose){ mine, &replaced };
    for (i = 0; i <= 3 * sizeof(*table); i++)
    {
        uint8_t *copy = malloc( i ? i : 1 );

        memcpy( copy, table, i );
        ok( find_replacement( copy, i, info.dli_fbase, &replaced ) == (i < 3 * sizeof(*table) ? NULL : mine),
            "%d bytes", (int)i );
        free( copy );
    }
    free( table );
}
static void test_missing_export( void )
{
    int code = 0;

    sh( "cp '%s/libfake_nofree.so' '%s'", self_dir, library );
    attach();
    log_text[0] = 0;
    ok( !CreateInterface( "SteamClient023", &code ) && code == 1 );
    ok( strstr( log_text, "export_missing" ) != NULL, "%s", log_text );
    ok( !CreateInterface( "SteamClient023", &code ) && code == 1, "a partial start was kept" );
}

/* the parsers on known answers and on damaged files. A copy of the exact size shows an overread. */
static void test_parsers( void )
{
    static const struct { const char *text, *hash; } sums[] =
    {
        { "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
        { "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
        { "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
    };
    unsigned char image[4096];
    char hash[65];
    size_t size, i, k;

    for (i = 0; i < 3; i++)
    {
        sha256_hex( (const uint8_t *)sums[i].text, strlen( sums[i].text ), hash );
        ok( !strcmp( hash, sums[i].hash ) );
    }
    size = macho( image, client_deps, true );
    for (i = 0; i <= size + 20000; i++)
    {
        struct buffer copy = { malloc( size + 1 ), i <= size ? i : size };

        free( copy.data );
        copy.data = malloc( copy.size ? copy.size : 1 );
        memcpy( copy.data, image, copy.size );
        if (i > size) for (k = 0; k < 4; k++) copy.data[rand() % size] = rand();
        if (i == size) ok( dependencies_allowed( "steamclient.dylib", copy ) );
        else if (i < size) ok( !dependencies_allowed( "steamclient.dylib", copy ), "cut at %d", (int)i );
        else dependencies_allowed( "steamclient.dylib", copy );
        free( copy.data );
    }
}

static const struct { const char *name; void (*run)( void ); bool real; } cases[] =
{
    { "20 cycles, a fault in each", test_cycles },
    { "exports and methods", test_surface },
    { "interface versions", test_versions },
    { "refused sessions", test_refused_sessions },
    { "callback layouts", test_callbacks },
    { "queue", test_queue },
    { "threads", test_threads },
    { "a stuck call", test_stall },
    { "Steam quits", test_steam_quits },
    { "process exit", test_exit },
    { "process exit without Steam", test_exit_unused },
    { "trust", test_trust },
    { "trust, a header that is signed right", test_trust_signed },
    { "the running Steam", test_running },
    { "the overlay's library", test_overlay_images },
    { "an overlay from elsewhere", test_overlay_elsewhere },
    { "an unknown library", test_unknown_image },
    { "the Mac driver's overlay switch", test_overlay_switch },
    { "the overlay's table", test_interpose },
    { "a missing export", test_missing_export },
    { "parsers", test_parsers },
    { "the real 30 s limit", test_real_limit, true },
};

/* each case has a Steam of its own, so they run side by side */
static void set_places_of( unsigned int i )
{
    snprintf( root, sizeof(root), "%s/root%u", self_dir, i );
    snprintf( dir, sizeof(dir), "%s/home" LIBRARY_DIR, root );
    snprintf( library, sizeof(library), "%s/steamclient.dylib", dir );
    snprintf( marker, sizeof(marker), "%s/loaded%u", self_dir, i );
    setenv( "STEAM_FIXTURE_ROOT", root, 1 );
}

#define CASE_COUNT (sizeof(cases) / sizeof(cases[0]))
#define SIDE_BY_SIDE 3

int main( int argc, char **argv )
{
    bool real = argc > 2 && !strcmp( argv[2], "--real" );
    int64_t started[CASE_COUNT];
    pid_t pids[CASE_COUNT] = { 0 }, pid;
    int status, bad = 0, ran = 0, running = 0;
    unsigned int i = 0, k;

    if (argc < 2 || !(self_dir = realpath( argv[1], NULL ))) return 2;
    setvbuf( stdout, NULL, _IOLBF, 0 );

    while (i < CASE_COUNT || running)
    {
        if (i < CASE_COUNT && running < SIDE_BY_SIDE)
        {
            if (cases[i].real == real)
            {
                started[i] = steam_now_ms();
                if (!(pids[i] = fork()))
                {
                    set_places_of( i );
                    fresh_tree( "" );
                    current = cases[i].name;
                    alarm( 90 );
                    cases[i].run();
                    fflush( NULL );
                    _exit( failures ? 1 : 0 );
                }
                running++;
                ran++;
            }
            i++;
            continue;
        }
        if ((pid = wait( &status )) < 0) return 2;
        for (k = 0; k < CASE_COUNT && pids[k] != pid; k++) {}
        printf( "%s  %s (%d ms)\n", status ? "FAIL" : "ok  ", cases[k].name, (int)(steam_now_ms() - started[k]) );
        if (status) bad++;
        running--;
    }
    printf( "%d cases, %d failed\n", ran, bad );
    return bad || !ran;
}
