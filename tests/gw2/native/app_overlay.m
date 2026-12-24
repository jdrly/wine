/* gw2 (jdrly/gw2-on-mac#592): layered.exe's helper for the overlay test. tests/gw2/layered.c runs it
 * through ntdll's __wine_unix_spawnvp, so its parent is the Wine process with the overlay.
 *
 *   app_overlay <x> <y> <width of the lower window>
 *   app_overlay <x> <y> native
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
 * level=<of the parent's window, or -1> policy=<NSApplication's number, or -1> front=0|1
 * pixel=lower|other|unknown click=posted|refused".
 * Exits 0 unless it can't ask at all.
 *
 * With "native" it stands for Command-Tab to a Mac application (jdrly/gw2-on-mac#610): it puts an
 * ordinary window of its own at the point, brings Finder to the front, and waits up to 5 s for the
 * parent's window to be at the normal level and below its own. The window isn't Finder's, since a
 * window that is ordered in at the front goes behind the frontmost application's key window anyway.
 * Prints "gw2 test layered: overlay: native: front=finder|other own=above|below|none level=<number>". */
#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

/* the first of the two windows in macOS's list of those on the screen, which goes from front to back,
   and the level of the parent's, -1 without one */
static const char *top( CGPoint point, int lower_width, int *level )
{
    const char *found = NULL;
    NSArray *windows = [(NSArray *)CGWindowListCopyWindowInfo( kCGWindowListOptionOnScreenOnly, kCGNullWindowID )
                        autorelease];

    for (NSDictionary *info in windows)
    {
        CGRect bounds;

        if (!CGRectMakeWithDictionaryRepresentation( (CFDictionaryRef)info[(NSString *)kCGWindowBounds], &bounds ) ||
            !CGRectContainsPoint( bounds, point ))
            continue;
        if ([info[(NSString *)kCGWindowOwnerPID] intValue] == getppid())
        {
            *level = [info[(NSString *)kCGWindowLayer] intValue];
            return found ? found : "own";
        }
        if (bounds.size.width == lower_width) found = "lower";
    }
    return found ? found : "none";
}

/* where the parent's window is to this process's own one, and its level */
static const char *order( CGPoint point, int *level )
{
    NSArray *windows = [(NSArray *)CGWindowListCopyWindowInfo( kCGWindowListOptionOnScreenOnly, kCGNullWindowID )
                        autorelease];
    BOOL below = NO;

    for (NSDictionary *info in windows)
    {
        int pid = [info[(NSString *)kCGWindowOwnerPID] intValue];
        CGRect bounds;

        if (!CGRectMakeWithDictionaryRepresentation( (CFDictionaryRef)info[(NSString *)kCGWindowBounds], &bounds ) ||
            !CGRectContainsPoint( bounds, point ))
            continue;
        if (pid == getpid()) below = YES;
        if (pid != getppid()) continue;
        *level = [info[(NSString *)kCGWindowLayer] intValue];
        return below ? "below" : "above";
    }
    return "none";
}

/* a turn of the run loop, which takes NSWorkspace's notices but returns at once without a source, so
   the sleep paces it */
static void turn( void )
{
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    usleep( 100000 );
}

static int native( CGPoint point )
{
    CGFloat height = CGDisplayBounds( CGMainDisplayID() ).size.height;
    NSString *finder = @"com.apple.finder";
    const char *own = "none";
    NSTask *task = [[[NSTask alloc] init] autorelease];
    BOOL front = NO;
    NSTimeInterval deadline;
    NSWindow *window;
    int level = -1;

    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect( point.x - 50, height - point.y - 50, 100, 100 )
                                         styleMask:NSWindowStyleMaskBorderless
                                           backing:NSBackingStoreBuffered
                                             defer:NO];
    [window orderFrontRegardless];
    turn();
    task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/open"];
    task.arguments = @[ @"-b", finder ];
    if (![task launchAndReturnError:NULL]) return 1;

    for (deadline = [[NSProcessInfo processInfo] systemUptime] + 5; [[NSProcessInfo processInfo] systemUptime] < deadline;)
    {
        turn();
        front = [[[NSWorkspace sharedWorkspace] frontmostApplication].bundleIdentifier isEqualToString:finder];
        own = order( point, &level );
        if (front && level == 0 && !strcmp( own, "below" )) break;
    }
    printf( "gw2 test layered: overlay: native: front=%s own=%s level=%d\n", front ? "finder" : "other", own, level );
    return 0;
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
        int policy, front, level = -1;

        if (argc != 4) return 2;
        setvbuf( stdout, NULL, _IONBF, 0 );
        [NSApplication sharedApplication];
        point = CGPointMake( atoi( argv[1] ), atoi( argv[2] ) );
        if (!strcmp( argv[3], "native" )) return native( point );
        /* before the click, which may change them */
        parent = [NSRunningApplication runningApplicationWithProcessIdentifier:getppid()];
        policy = parent ? (int)parent.activationPolicy : -1;
        front = parent.active;
        hit_window = hit( point, atoi( argv[3] ) );
        top_window = top( point, atoi( argv[3] ), &level );
        color = pixel( point );
        printf( "gw2 test layered: overlay: hit=%s top=%s level=%d policy=%d front=%d pixel=%s click=%s\n",
                hit_window, top_window, level, policy, front, color, click( point ) );
        return 0;
    }
}
