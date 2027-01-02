/* gw2 (jdrly/gw2-on-mac#219, #730): a wait-all that takes an object and then has to put it back must
 * wake the threads that looked at the object meanwhile, and must leave an event reset that was reset
 * or pulsed meanwhile.
 *
 * P polls a wait-all on {T, S, L} with a zero timeout. T is the token under test: a semaphore with one
 * count, an auto-reset event, or a mutex. S are 62 semaphores that never run out. L is an auto-reset
 * event that a thread of its own sets and resets all the time. msync's wait-all looks at every object
 * first and then takes them one by one, so P often sees L set, takes T and S, finds L gone and puts
 * them all back. W takes T and gives it back in a loop. Whenever W looks while P has T, W goes to sleep
 * on it, and P's put-back has to wake it. msync put T back without a wake call, so W slept on with T
 * free and its wait ran into the timeout. A pass that gets L too completes, and P then gives T back
 * with a wake call, which would hide a lost one. So P makes no pass while W waits for a T that P
 * doesn't have.
 *
 * The engine's own ntdll.so failed this up to Mach9 0.8.1 and wakes them since 0.9.0. Mine has to pass
 * it with WINE_HEAT_WAKE unset, one,skip and eventcount. Each kind of T runs until P has put it back
 * PUT_BACKS times after W found it gone, SECONDS at most, or until the first violation.
 *
 * Two rules are new in the engine's ntdll.so of Mach9 0.9.2, and Windows has both: it refuses a wait-all
 * with two handles to one object, which P's used to be, and a put-back sets no event that was reset or
 * pulsed after the wait-all took it.
 * Prints "gw2 test putback: passed" and exits 0, or names what failed and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

#define PUT_BACKS 2000
#define RESETS 10000
#define SECONDS 20
#define STALL_MS 500  /* P has T for microseconds at a time: after this long W was not woken */
#define LATE_MS 90    /* a wait that got T only after this long was not woken either */
#define STALLS_MAX 20 /* such waits of W's that pass: a runner may stall P, or W itself */

enum kind { SEMAPHORE, EVENT, MUTEX, KINDS };
static const char * const kind_names[KINDS] = { "a semaphore", "an auto-reset event", "a mutex" };

static enum kind kind;
static HANDLE objs[MAXIMUM_WAIT_OBJECTS];  /* T, S and L */
static HANDLE * const token = &objs[0], * const last = &objs[MAXIMUM_WAIT_OBJECTS - 1];
static volatile LONG stop, waiting, lost, bad_wait, bad_give;
static volatile DWORD bad_result;
static volatile LONG64 passes, gone, put_backs, takes, held, late;

static void give(void)
{
    BOOL ok;

    switch (kind)
    {
    case SEMAPHORE: ok = ReleaseSemaphore( *token, 1, NULL ); break;
    case EVENT:     ok = SetEvent( *token ); break;
    default:        ok = ReleaseMutex( *token ); break;
    }
    if (ok) return;
    bad_result = GetLastError();
    bad_give = stop = 1;
}

/* P: the wait-all. <gives> is NULL when T, once taken, stays gone. */
static DWORD WINAPI poller( void *gives )
{
    LONG64 seen;
    DWORD r;

    while (!stop)
    {
        InterlockedIncrement64( &passes );
        r = WaitForMultipleObjects( MAXIMUM_WAIT_OBJECTS, objs, TRUE, 0 );
        if (r == WAIT_OBJECT_0)
        {
            if (gives) give();
        }
        else if (r == WAIT_TIMEOUT)
        {
            /* W found T gone during this pass, and the pass didn't keep it */
            if (gone == passes) InterlockedIncrement64( &put_backs );
            for (seen = takes; waiting && takes == seen && !stop;) YieldProcessor();
        }
        else
        {
            bad_result = r;
            bad_wait = stop = 1;
        }
    }
    return 0;
}

/* L: there one moment, gone the next */
static DWORD WINAPI toggler( void *arg )
{
    while (!stop)
    {
        SetEvent( *last );
        ResetEvent( *last );
    }
    return 0;
}

/* W: takes the token and gives it back */
static DWORD WINAPI waiter( void *arg )
{
    LARGE_INTEGER freq, start, end;
    BOOL look = FALSE;
    LONG64 pass;
    DWORD r;

    QueryPerformanceFrequency( &freq );
    while (!stop && put_backs < PUT_BACKS)
    {
        /* Every other time W looks before it waits, which counts the put-backs it sees. When it waits
         * at once it is asleep sooner: T is away for about 1 us when the put-backs make no wake call. */
        look = !look;
        pass = passes;
        r = look ? WaitForSingleObject( *token, 0 ) : WAIT_TIMEOUT;
        if (r == WAIT_TIMEOUT)
        {
            if (look && pass == passes) gone = pass;
            waiting = 1;
            QueryPerformanceCounter( &start );
            r = WaitForSingleObject( *token, STALL_MS );
            QueryPerformanceCounter( &end );
            /* Not every lost wake is a timeout: msync takes an event by itself when the time is up, and
             * the sleep of WINE_HEAT_WAKE=eventcount ends after 100 ms to look at the semaphore again. */
            if (r == WAIT_OBJECT_0 && end.QuadPart - start.QuadPart >= freq.QuadPart * LATE_MS / 1000 &&
                InterlockedIncrement64( &late ) > STALLS_MAX) lost = stop = 1;
        }
        if (r == WAIT_TIMEOUT)
        {
            /* P makes no pass while this thread waits for a T that is back, so T is free after a lost wake */
            r = WaitForSingleObject( *token, 0 );
            if (r == WAIT_OBJECT_0)
            {
                lost = stop = 1;
                give();
                return 0;
            }
            if (r == WAIT_TIMEOUT)
            {
                if (InterlockedIncrement64( &held ) > STALLS_MAX) stop = 1;
                continue;
            }
        }
        if (r != WAIT_OBJECT_0)
        {
            bad_result = r;
            bad_wait = stop = 1;
            return 0;
        }
        InterlockedIncrement64( &takes );
        waiting = 0;
        give();
    }
    return 0;
}

static HANDLE start( LPTHREAD_START_ROUTINE proc, void *arg )
{
    HANDLE thread = CreateThread( NULL, 0, proc, arg, 0, NULL );

    if (!thread) exit( 3 );
    return thread;
}

/* whether all <threads> ended, now that stop is set */
static BOOL ended( HANDLE *threads, int count )
{
    int i;

    stop = 1;
    for (i = 0; i < count; i++)
    {
        if (WaitForSingleObject( threads[i], 10000 ) != WAIT_OBJECT_0) return FALSE;
        CloseHandle( threads[i] );
    }
    return TRUE;
}

static int run_kind(void)
{
    HANDLE threads[3];
    DWORD t0, ms;

    stop = waiting = lost = bad_wait = bad_give = 0;
    passes = gone = put_backs = takes = held = late = 0;
    switch (kind)
    {
    case SEMAPHORE: *token = CreateSemaphoreW( NULL, 1, 1, NULL ); break;
    case EVENT:     *token = CreateEventW( NULL, FALSE, TRUE, NULL ); break;
    default:        *token = CreateMutexW( NULL, FALSE, NULL ); break;
    }
    if (!*token) return 3;
    threads[0] = start( poller, objs );
    threads[1] = start( toggler, NULL );
    threads[2] = start( waiter, NULL );
    for (t0 = GetTickCount(); !stop && put_backs < PUT_BACKS && GetTickCount() - t0 < SECONDS * 1000;) Sleep( 10 );
    ms = GetTickCount() - t0;
    if (!ended( threads, 3 ))
    {
        printf( "gw2 test putback: failed: %s: a thread didn't end\n", kind_names[kind] );
        return 1;
    }

    printf( "gw2 test putback: %s: put back %lld times under the waiter's eyes, %lld takes, %lld wait-alls, %lld waits with the token gone, %lld late ones, %lu ms\n",
            kind_names[kind], put_backs, takes, passes, held, late, ms );
    if (lost)
    {
        printf( "gw2 test putback: failed: %s: the waiter slept on with the token put back, after %lld takes\n",
                kind_names[kind], takes );
        return 1;
    }
    if (bad_wait)
    {
        printf( "gw2 test putback: failed: %s: a wait returned %#lx\n", kind_names[kind], bad_result );
        return 1;
    }
    if (bad_give)
    {
        printf( "gw2 test putback: failed: %s: giving the token back failed (error %lu)\n", kind_names[kind], bad_result );
        return 1;
    }
    if (held > STALLS_MAX)
    {
        printf( "gw2 test putback: failed: %s: the token stayed away for %d waits of %d ms\n", kind_names[kind], STALLS_MAX + 1, STALL_MS );
        return 1;
    }
    if (put_backs <= STALLS_MAX)  /* a broken file could have passed */
    {
        printf( "gw2 test putback: failed: %s: only %lld put-backs in %d s\n", kind_names[kind], put_backs, SECONDS );
        return 1;
    }
    CloseHandle( *token );
    return 0;
}

/* T is an event that I set, and reset or pulse while P may have it. Once P's pass is over, nothing may
 * have set it again. */
static int run_reset(void)
{
    LARGE_INTEGER freq, set, now;
    unsigned int rounds;
    HANDLE threads[2];
    DWORD t0;
    LONG64 pass;

    stop = waiting = bad_wait = 0;
    if (!(*token = CreateEventW( NULL, FALSE, FALSE, NULL ))) return 3;
    QueryPerformanceFrequency( &freq );
    threads[0] = start( poller, NULL );
    threads[1] = start( toggler, NULL );
    for (rounds = 0, t0 = GetTickCount(); !stop && rounds < RESETS && GetTickCount() - t0 < SECONDS * 1000; rounds++)
    {
        LONGLONG wait = freq.QuadPart * (rand() % 30) / 1000000;

        SetEvent( *token );
        QueryPerformanceCounter( &set );
        do QueryPerformanceCounter( &now ); while (now.QuadPart - set.QuadPart < wait);
        if (rounds & 1) PulseEvent( *token );
        else ResetEvent( *token );
        for (pass = passes; passes == pass && !stop;) YieldProcessor();
        if (WaitForSingleObject( *token, 0 ) == WAIT_TIMEOUT) continue;
        printf( "gw2 test putback: failed: an event was set again after a %s, round %u\n", rounds & 1 ? "pulse" : "reset", rounds );
        return 1;
    }
    if (!ended( threads, 2 ) || bad_wait)
    {
        printf( "gw2 test putback: failed: the reset's wait-all returned %#lx or didn't end\n", bad_result );
        return 1;
    }
    if (rounds < RESETS)
    {
        printf( "gw2 test putback: failed: only %u resets in %d s\n", rounds, SECONDS );
        return 1;
    }
    printf( "gw2 test putback: an event stayed reset in %u rounds\n", rounds );
    CloseHandle( *token );
    return 0;
}

/* The event isn't set, so that an ntdll.so that allows such a wait-all returns from it. */
static int run_twice(void)
{
    HANDLE twice[2];
    DWORD r, error;

    if (!(twice[0] = CreateEventW( NULL, FALSE, FALSE, NULL ))) return 3;
    if (!DuplicateHandle( GetCurrentProcess(), twice[0], GetCurrentProcess(), &twice[1], 0, FALSE, DUPLICATE_SAME_ACCESS ))
        return 3;
    SetLastError( ERROR_SUCCESS );
    r = WaitForMultipleObjects( 2, twice, TRUE, 0 );
    error = GetLastError();
    CloseHandle( twice[0] );
    CloseHandle( twice[1] );
    if (r == WAIT_FAILED && error == ERROR_INVALID_PARAMETER) return 0;
    printf( "gw2 test putback: failed: a wait-all on two handles to one event returned %#lx (error %lu)\n", r, error );
    return 1;
}

int main(void)
{
    int i, ret;

    setvbuf( stdout, NULL, _IONBF, 0 );
    printf( "gw2 test putback: P polls a wait-all that often has to put T back, W takes T and gives it back\n" );
    for (i = 1; i < MAXIMUM_WAIT_OBJECTS - 1; i++)
        if (!(objs[i] = CreateSemaphoreW( NULL, MAXLONG, MAXLONG, NULL ))) return 3;
    if (!(*last = CreateEventW( NULL, FALSE, FALSE, NULL ))) return 3;
    for (kind = SEMAPHORE; kind < KINDS; kind++)
        if ((ret = run_kind())) return ret;
    if ((ret = run_reset()) || (ret = run_twice())) return ret;
    printf( "gw2 test putback: passed\n" );
    return 0;
}
