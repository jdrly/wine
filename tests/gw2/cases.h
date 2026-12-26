/* gw2 (jdrly/gw2-on-mac#695): what wakes.c, evpool.c and spin.c share, programs of several named cases.
 * Each defines TEST_NAME and includes <windows.h> first. */
#include <stdio.h>
#include <stdlib.h>

static const char *current = "startup";

#define FAIL(...) do { \
        printf( "gw2 test " TEST_NAME ": %s failed, line %d: ", current, __LINE__ ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        fflush( stdout ); \
        exit( 1 ); \
    } while (0)

static inline void start( const char *name )
{
    current = name;
    printf( "gw2 test " TEST_NAME ": %s\n", name );
    fflush( stdout );
}

static inline HANDLE thread( LPTHREAD_START_ROUTINE func, void *arg )
{
    HANDLE h = CreateThread( NULL, 0, func, arg, 0, NULL );
    if (!h) FAIL( "CreateThread: error %lu", GetLastError() );
    return h;
}

static inline void join( HANDLE h, DWORD ms )
{
    DWORD code;
    if (WaitForSingleObject( h, ms ) != WAIT_OBJECT_0) FAIL( "a thread didn't end within %lu ms", ms );
    if (!GetExitCodeThread( h, &code ) || code) FAIL( "a thread ended with %lu", code );
    CloseHandle( h );
}
