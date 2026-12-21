/* GW2 on Mac (jdrly/gw2-on-mac#517). I interrupt the real wait loop at its kernel boundary. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <os/os_sync_wait_on_address.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

typedef int BOOL, LONG, NTSTATUS;
typedef long long LONGLONG;
typedef unsigned long long ULONGLONG;
#ifndef FALSE
#define FALSE 0
#define TRUE 1
#endif
enum { STATUS_ALERTED = 0x101, STATUS_TIMEOUT = 0x102 };
enum { TID_ALERT_FROM_EMULATOR = 1, TID_ALERT_FROM_PROGRAM = 2, TICKSPERSEC = 10000000 };

static const ULONGLONG deadline = 3 * TICKSPERSEC;
static LONG word;
static BOOL deferred;
static int waits, elapsed, ready, woke;
static enum { GAP, PARKED, LATE, NESTED, INTERRUPTED } scenario;

static LONGLONG update_timeout( ULONGLONG end )
{
    assert( end == deadline );
    return end - elapsed * TICKSPERSEC;
}

static int futex_wait( LONG *addr, int value, struct timespec *timeout );
#define heat_start() 0
#define heat_lock_slept(start) ((void)(start))
#include "../../../dlls/ntdll/unix/heatalert.h"

static int futex_wait( LONG *addr, int value, struct timespec *timeout )
{
    assert( addr == &word && value == HEAT_ALERT_PARKING );
    assert( timeout && timeout->tv_sec == 3 - elapsed && !timeout->tv_nsec );
    assert( ++waits <= 3 );
    switch (scenario)
    {
    case GAP:
        assert( heat_alert_send( addr, TID_ALERT_FROM_PROGRAM, TRUE ) );
        assert( !heat_alert_send( addr, TID_ALERT_FROM_EMULATOR, TRUE ) );
        assert( *addr != value );
        break;
    case PARKED:
        __atomic_store_n( &ready, 1, __ATOMIC_RELEASE );
        break;
    case LATE:
        assert( heat_alert_send( addr, TID_ALERT_FROM_PROGRAM, TRUE ) );
        errno = ETIMEDOUT;
        return -1;
    case NESTED:
        if (waits == 1)
        {
            assert( heat_alert_wait( addr, &deadline, TRUE, &deferred ) == STATUS_ALERTED );
            assert( deferred && !*addr );
            errno = EINTR;
            return -1;
        }
        assert( waits == 2 && heat_alert_send( addr, TID_ALERT_FROM_PROGRAM, TRUE ) );
        return 0;
    case INTERRUPTED:
        elapsed++;
        errno = waits == 1 ? EINTR : ETIMEDOUT;
        return -1;
    }
    return os_sync_wait_on_address_with_timeout( addr, value, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE,
                                                 OS_CLOCK_MACH_ABSOLUTE_TIME, 2000000000 );
}

static void *send_parked( void *arg )
{
    while (!__atomic_load_n( &ready, __ATOMIC_ACQUIRE )) usleep( 100 );
    usleep( 1000 );
    assert( heat_alert_send( &word, TID_ALERT_FROM_EMULATOR, TRUE ) );
    if (!os_sync_wake_by_address_any( &word, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE )) woke++;
    else assert( errno == ENOENT );
    return NULL;
}

int main(void)
{
    pthread_t sender;
    int i;

    alarm( 15 );
    assert( !heat_alert_send( &word, TID_ALERT_FROM_PROGRAM, TRUE ) );
    assert( heat_alert_wait( &word, NULL, FALSE, &deferred ) == STATUS_ALERTED && !waits && !word );

    scenario = GAP;
    assert( heat_alert_wait( &word, &deadline, FALSE, &deferred ) == STATUS_ALERTED && !word && waits == 1 );

    scenario = PARKED;
    for (i = 0; i < 10 && !woke; i++)
    {
        ready = waits = 0;
        assert( !pthread_create( &sender, NULL, send_parked, NULL ) );
        assert( heat_alert_wait( &word, &deadline, FALSE, &deferred ) == STATUS_ALERTED );
        assert( !pthread_join( sender, NULL ) && !word );
    }
    assert( woke == 1 );

    elapsed = waits = 0;
    scenario = LATE;
    assert( heat_alert_wait( &word, &deadline, FALSE, &deferred ) == STATUS_TIMEOUT );
    assert( word == TID_ALERT_FROM_PROGRAM );
    assert( heat_alert_wait( &word, NULL, FALSE, &deferred ) == STATUS_ALERTED && !word && waits == 1 );

    waits = 0;
    scenario = NESTED;
    assert( heat_alert_wait( &word, &deadline, FALSE, &deferred ) == STATUS_ALERTED );
    assert( !deferred && !word && waits == 2 );

    waits = 0;
    scenario = INTERRUPTED;
    assert( heat_alert_wait( &word, &deadline, FALSE, &deferred ) == STATUS_TIMEOUT );
    assert( !word && waits == 2 );

    /* Zero-timeout poll with pending alert, idle word, and deferred alert (jdrly/gw2-on-mac#532). */
    elapsed = 3;
    waits = 0;
    assert( !heat_alert_send( &word, TID_ALERT_FROM_PROGRAM, TRUE ) );
    assert( heat_alert_wait( &word, &deadline, FALSE, &deferred ) == STATUS_ALERTED );
    assert( !word && !waits );
    assert( heat_alert_wait( &word, &deadline, FALSE, &deferred ) == STATUS_TIMEOUT );
    assert( !word && !waits );
    deferred = TRUE;
    assert( heat_alert_wait( &word, &deadline, FALSE, &deferred ) == STATUS_ALERTED );
    assert( !deferred && !word && !waits );

    puts( "gw2 test alert: passed" );
    return 0;
}
