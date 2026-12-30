/* gw2 (docs/gw2/adr/0035): window.exe's helper for a mouse-look. It posts two seconds of movement to macOS, a
 * thousand events of two points to the right each second, as a mouse makes them. The pointer's place in them is
 * where it is, so only their deltas move anything. macOS takes them from a process with the Accessibility
 * permission alone, and drops them without a word otherwise. With the argument settle it posts a single event
 * that moves nothing. */
#include <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main( int argc, char *argv[] )
{
    int i, settle = argc > 1 && !strcmp( argv[1], "settle" );
    CGEventRef event = CGEventCreate( NULL );
    CGPoint point;

    if (!event) return 1;
    point = CGEventGetLocation( event );
    CFRelease( event );
    if (!CGPreflightPostEventAccess()) printf( "gw2 test window: this process may not post events\n" );
    for (i = 0; i < (settle ? 1 : 2000); i++)
    {
        event = CGEventCreateMouseEvent( NULL, kCGEventMouseMoved, point, kCGMouseButtonLeft );
        if (!event) return 1;
        CGEventSetIntegerValueField( event, kCGMouseEventDeltaX, settle ? 0 : 2 );
        CGEventPost( kCGHIDEventTap, event );
        CFRelease( event );
        usleep( 1000 );
    }
    return 0;
}
