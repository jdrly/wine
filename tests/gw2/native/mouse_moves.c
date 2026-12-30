/* gw2 (docs/gw2/adr/0035): window.exe's helper for a mouse-look. It posts two seconds of movement to macOS, a
 * thousand events of two points to the right each second, as a mouse makes them. The pointer's place in them is
 * where it is, so only their deltas move anything. macOS takes them from a process with the Accessibility
 * permission alone, and drops them without a word otherwise. */
#include <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <unistd.h>

int main( void )
{
    CGEventRef event = CGEventCreate( NULL );
    CGPoint point = CGEventGetLocation( event );
    int i;

    CFRelease( event );
    if (!CGPreflightPostEventAccess()) printf( "gw2 test window: this process may not post events\n" );
    for (i = 0; i < 2000; i++)
    {
        event = CGEventCreateMouseEvent( NULL, kCGEventMouseMoved, point, kCGMouseButtonLeft );
        CGEventSetIntegerValueField( event, kCGMouseEventDeltaX, 2 );
        CGEventPost( kCGHIDEventTap, event );
        CFRelease( event );
        usleep( 1000 );
    }
    return 0;
}
