/* gw2 (jdrly/gw2-on-mac#559): the Cocoa side of WINE_MAC_APP_ICON=/path, dlls/winemac.drv/
 * app_icon_file.h, built natively with AppKit and run without Wine.
 *
 *   app_icon <work dir>
 *
 * Writes <work dir>/app_icon.icns, a magenta square, locked.icns, the same without the right to
 * read it, and broken.icns, which is no image, and has the driver's function set them on this
 * process. A good file has to become applicationIcon and NSApp's icon, also once more through the
 * line transformProcessToForeground: has, and before there is an NSApp. A missing, broken or
 * unreadable file has to leave both alone. And nil through that line, which is what
 * WINE_MAC_APP_ICON=bundle leaves there, has to give the process its own icon and not an empty one.
 * The workflow then gives app_icon.icns to Wine.
 *
 * Prints one line per failed check, then "<n> checks, <m> failed", and exits 1 if any failed. */
#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#include <stdio.h>
#include <sys/stat.h>

#define ERR(...) printf( __VA_ARGS__ )
#define debugstr_a(str) (str)

@interface WineApplicationController : NSObject
@property (retain, nonatomic) NSImage* applicationIcon;
+ (WineApplicationController*) sharedController;
@end

@implementation WineApplicationController
+ (WineApplicationController*) sharedController
{
    static WineApplicationController* controller;
    if (!controller) controller = [[self alloc] init];
    return controller;
}
@end

static void OnMainThreadWithoutQueries( dispatch_block_t block ) { block(); }

#include "../../../dlls/winemac.drv/app_icon_file.h"

static int failures, checks;

#define CHECK(cond, what) do { checks++; if (!(cond)) { failures++; printf( "FAIL line %d: %s\n", __LINE__, what ); } } while (0)

/* whether the middle of <image> is the magenta of app_icon.icns; -1 when <image> draws nothing */
static int is_ours( NSImage *image )
{
    unsigned char pixels[32 * 32 * 4] = {0}, *p = pixels + (16 * 32 + 16) * 4;
    CGColorSpaceRef space = CGColorSpaceCreateWithName( kCGColorSpaceSRGB );
    CGContextRef context = CGBitmapContextCreate( pixels, 32, 32, 8, 32 * 4, space,
                                                  (CGBitmapInfo)kCGImageAlphaPremultipliedLast );
    size_t i;

    CGColorSpaceRelease( space );
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithCGContext:context flipped:NO]];
    [image drawInRect:NSMakeRect( 0, 0, 32, 32 )];
    [NSGraphicsContext restoreGraphicsState];
    CGContextRelease( context );
    for (i = 3; i < sizeof(pixels) && !pixels[i]; i += 4) {}
    if (i >= sizeof(pixels)) return -1;
    return p[0] > 200 && p[1] < 80 && p[2] > 200;
}

static BOOL write_icns( const char *path )
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName( kCGColorSpaceSRGB );
    CGContextRef context = CGBitmapContextCreate( NULL, 512, 512, 8, 0, space,
                                                  (CGBitmapInfo)kCGImageAlphaPremultipliedLast );
    CGImageDestinationRef dest;
    CGImageRef image;
    BOOL ret;

    CGContextSetRGBFillColor( context, 1, 0, 1, 1 );
    CGContextFillRect( context, CGRectMake( 0, 0, 512, 512 ) );
    image = CGBitmapContextCreateImage( context );
    dest = CGImageDestinationCreateWithURL( (CFURLRef)[NSURL fileURLWithPath:@(path)], CFSTR("com.apple.icns"), 1, NULL );
    if (dest) CGImageDestinationAddImage( dest, image, NULL );
    ret = dest && CGImageDestinationFinalize( dest );
    if (dest) CFRelease( dest );
    CGImageRelease( image );
    CGContextRelease( context );
    CGColorSpaceRelease( space );
    return ret;
}

int main( int argc, char **argv )
{
    @autoreleasepool
    {
        WineApplicationController *controller = [WineApplicationController sharedController];
        char good[1024], locked[1024], broken[1024], missing[1024];
        NSImage *kept;
        FILE *file;

        setvbuf( stdout, NULL, _IONBF, 0 );
        if (argc != 2)
        {
            fprintf( stderr, "usage: app_icon <work dir>\n" );
            return 2;
        }
        snprintf( good, sizeof(good), "%s/app_icon.icns", argv[1] );
        snprintf( locked, sizeof(locked), "%s/locked.icns", argv[1] );
        snprintf( broken, sizeof(broken), "%s/broken.icns", argv[1] );
        snprintf( missing, sizeof(missing), "%s/missing.icns", argv[1] );
        unlink( locked );
        unlink( broken );
        if (!write_icns( good ) || !write_icns( locked ) || chmod( locked, 0 ) || !(file = fopen( broken, "w" )))
        {
            printf( "FAIL the test's own files can't be written to %s\n", argv[1] );
            return 1;
        }
        fputs( "icns, but not really\n", file );
        fclose( file );

        /* before there is an NSApp: kept for transformProcessToForeground: */
        CHECK( !NSApp, "no NSApp yet" );
        CHECK( macdrv_set_application_icon_file( good ), "without an NSApp: a good file" );
        CHECK( is_ours( controller.applicationIcon ) == 1, "without an NSApp: applicationIcon is the file's" );
        controller.applicationIcon = nil;

        [NSApplication sharedApplication];
        CHECK( is_ours( [NSApp applicationIconImage] ) == 0, "the process's own icon" );

        CHECK( macdrv_set_application_icon_file( good ), "a good file" );
        kept = controller.applicationIcon;
        CHECK( is_ours( kept ) == 1, "a good file: applicationIcon is the file's" );
        CHECK( is_ours( [NSApp applicationIconImage] ) == 1, "a good file: NSApp's icon is the file's" );
        [NSApp setApplicationIconImage:controller.applicationIcon];
        CHECK( is_ours( [NSApp applicationIconImage] ) == 1, "set again in transformProcessToForeground:" );

        CHECK( !macdrv_set_application_icon_file( missing ), "a missing file is refused" );
        CHECK( !macdrv_set_application_icon_file( broken ), "a broken file is refused" );
        CHECK( !macdrv_set_application_icon_file( argv[1] ), "a folder is refused" );
        CHECK( !macdrv_set_application_icon_file( locked ), "an unreadable file is refused" );
        CHECK( controller.applicationIcon == kept, "a refused file leaves applicationIcon alone" );
        CHECK( is_ours( [NSApp applicationIconImage] ) == 1, "a refused file leaves NSApp's icon alone" );

        [NSApp setApplicationIconImage:nil];
        CHECK( is_ours( [NSApp applicationIconImage] ) == 0, "nil gives the process its own icon back" );

        unlink( locked );
        printf( "%d checks, %d failed\n", checks, failures );
        return failures != 0;
    }
}
