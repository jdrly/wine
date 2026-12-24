/* gw2 (jdrly/gw2-on-mac#592): layered.exe's helper for the overlay test. tests/gw2/layered.c runs it
 * through ntdll's __wine_unix_spawnvp, so its parent is the Wine process with the overlay.
 *
 *   app_overlay <x> <y> <width of the lower window>
 *
 * The wineserver sends a mouse message for a click-through window on to the window below it, even
 * without the driver's part, so what a program receives doesn't show which window macOS hit. This
 * asks macOS from outside Wine: which window a mouse-down at the point would hit, which one is on top
 * there, the parent's activation policy and whether it is frontmost, and the color on the screen. Then
 * it clicks there. A window that lets clicks through and is clear looks like none at all, so only the
 * one on top shows that it is on the screen.
 * A system may refuse a process without its privacy permission the click or the color. layered.exe's
 * first step, with nothing over the lower window, tells tests/gw2/winemac.zsh whether this one does.
 *
 * Prints one line: "gw2 test layered: overlay: hit=own|lower|other|none top=own|lower|none
 * policy=<NSApplication's number, or -1> front=0|1 pixel=lower|other|unknown click=posted|refused".
 * Exits 0 unless it can't ask at all. */
#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static const char *hit( CGPoint point, int lower_width )
{
    CGFloat height = CGDisplayBounds( CGMainDisplayID() ).size.height;
    NSInteger number = [NSWindow windowNumberAtPoint:NSMakePoint( point.x, height - point.y )
                         belowWindowWithWindowNumber:0];
    NSDictionary *info;
    CGRect bounds;

    if (number <= 0) return "none";
    info = [(NSArray *)CGWindowListCopyWindowInfo( kCGWindowListOptionIncludingWindow, (CGWindowID)number )
            autorelease].firstObject;
    if ([info[(NSString *)kCGWindowOwnerPID] intValue] == getppid()) return "own";
    if (CGRectMakeWithDictionaryRepresentation( (CFDictionaryRef)info[(NSString *)kCGWindowBounds], &bounds ) &&
        bounds.size.width == lower_width)
        return "lower";
    printf( "gw2 test layered: overlay: hit %s\n", [[info description] UTF8String] );
    return "other";
}

/* the first of the two windows in macOS's list of those on the screen, which goes from front to back */
static const char *top( CGPoint point, int lower_width )
{
    NSArray *windows = [(NSArray *)CGWindowListCopyWindowInfo( kCGWindowListOptionOnScreenOnly, kCGNullWindowID )
                        autorelease];

    for (NSDictionary *info in windows)
    {
        CGRect bounds;

        if (!CGRectMakeWithDictionaryRepresentation( (CFDictionaryRef)info[(NSString *)kCGWindowBounds], &bounds ) ||
            !CGRectContainsPoint( bounds, point ))
            continue;
        if ([info[(NSString *)kCGWindowOwnerPID] intValue] == getppid()) return "own";
        if (bounds.size.width == lower_width) return "lower";
    }
    return "none";
}

/* the lower window is green, the overlay's own content and the Metal view's background aren't */
static const char *pixel( CGPoint point )
{
    NSString *path = [NSTemporaryDirectory() stringByAppendingPathComponent:
                      [NSString stringWithFormat:@"gw2-overlay-%d.png", getpid()]];
    NSString *rect = [NSString stringWithFormat:@"%d,%d,4,4", (int)point.x, (int)point.y];
    NSTask *task = [[[NSTask alloc] init] autorelease];
    NSBitmapImageRep *image;
    NSColor *color;

    if (!CGPreflightScreenCaptureAccess()) return "unknown"; /* screencapture would put up a dialog */
    task.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/screencapture"];
    task.arguments = @[ @"-x", @"-R", rect, path ];
    if (![task launchAndReturnError:NULL]) return "unknown";
    [task waitUntilExit];
    image = [NSBitmapImageRep imageRepWithData:[NSData dataWithContentsOfFile:path]];
    unlink( [path fileSystemRepresentation] );
    color = [[image colorAtX:1 y:1] colorUsingColorSpace:[NSColorSpace sRGBColorSpace]];
    if (!color) return "unknown";
    return color.greenComponent > 0.6 && color.greenComponent > 2 * color.redComponent &&
           color.greenComponent > 2 * color.blueComponent ? "lower" : "other";
}

static const char *click( CGPoint point )
{
    static const CGEventType types[] = { kCGEventMouseMoved, kCGEventLeftMouseDown, kCGEventLeftMouseUp };
    int i;

    if (!CGPreflightPostEventAccess()) return "refused";
    for (i = 0; i < 3; i++)
    {
        CGEventRef event = CGEventCreateMouseEvent( NULL, types[i], point, kCGMouseButtonLeft );

        CGEventPost( kCGHIDEventTap, event );
        CFRelease( event );
        usleep( 100000 );
    }
    return "posted";
}

int main( int argc, char **argv )
{
    @autoreleasepool
    {
        NSRunningApplication *parent;
        CGPoint point;
        const char *hit_window, *top_window, *color;
        int policy, front;

        if (argc != 4) return 2;
        setvbuf( stdout, NULL, _IONBF, 0 );
        [NSApplication sharedApplication];
        point = CGPointMake( atoi( argv[1] ), atoi( argv[2] ) );
        /* before the click, which may change them */
        parent = [NSRunningApplication runningApplicationWithProcessIdentifier:getppid()];
        policy = parent ? (int)parent.activationPolicy : -1;
        front = parent.active;
        hit_window = hit( point, atoi( argv[3] ) );
        top_window = top( point, atoi( argv[3] ) );
        color = pixel( point );
        printf( "gw2 test layered: overlay: hit=%s top=%s policy=%d front=%d pixel=%s click=%s\n",
                hit_window, top_window, policy, front, color, click( point ) );
        return 0;
    }
}
