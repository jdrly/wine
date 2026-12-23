/* gw2 (jdrly/gw2-on-mac#564): WINE_MAC_APP_NAME, WINE_MAC_APP_BUNDLE and WINE_MAC_APP_BUNDLE_ID,
 * built natively with AppKit and run without Wine.
 *
 *   app_identity <work dir>
 *
 * Runs the driver's own transformProcessToForeground:, which app_identity.zsh cuts out of
 * dlls/winemac.drv/cocoa_app.m into transform.m, on dlls/winemac.drv/app_identity.h. NSApp is a
 * stand-in that notes when the activation policy becomes regular, and dlopen, dlsym and dlclose are
 * stand-ins that hand out a LaunchServices noting what it is given. So one list shows what was set
 * and that it came before the policy. The menu is AppKit's.
 *
 * At the end the same method runs once on the real LaunchServices, which has to have the three
 * symbols, take all three values and give the name back. No Dock tile appears, since the policy is
 * still the stand-in's.
 *
 * Prints one line per failed check, then "<n> checks, <m> failed", and exits 1 if any failed. */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../../dlls/winemac.drv/macdrv_res.h"

static int failures, checks;

#define CHECK(cond, what) do { checks++; if (!(cond)) { failures++; printf( "FAIL line %d: %s\n", __LINE__, what ); } } while (0)

/* what the driver did, in order: "<key>=<value>" for LaunchServices and "regular" for the policy */
static NSMutableArray *events;
static int errors, opens, closes;

/* what the stand-in for LaunchServices lacks or refuses */
static BOOL real, not_loaded, no_library, no_asn;
static const char *no_symbol;
static OSStatus refusal;

static CFStringRef name_key = CFSTR("the display name");
static char asn, library;

static CFTypeRef get_asn( void )
{
    return no_asn ? NULL : (CFTypeRef)&asn;
}

static OSStatus set_item( int session, CFTypeRef which, CFStringRef key, CFTypeRef value, CFDictionaryRef *info )
{
    CHECK( session == -2 && which == (CFTypeRef)&asn && !info, "LaunchServices is asked about this process" );
    [events addObject:[NSString stringWithFormat:@"%@=%@", (NSString *)key, (NSString *)value]];
    return refusal;
}

static void *test_dlopen( const char *path, int mode )
{
    void *handle = (void *)&library;

    if (real) handle = dlopen( path, mode );
    else if (no_library || (not_loaded && (mode & RTLD_NOLOAD))) handle = NULL;
    if (handle) opens++;
    return handle;
}

static void *test_dlsym( void *handle, const char *symbol )
{
    if (real) return dlsym( handle, symbol );
    if (no_symbol && !strcmp( symbol, no_symbol )) return NULL;
    if (!strcmp( symbol, "_LSGetCurrentApplicationASN" )) return (void *)get_asn;
    if (!strcmp( symbol, "_LSSetApplicationInformationItem" )) return (void *)set_item;
    if (!strcmp( symbol, "_kLSDisplayNameKey" )) return (void *)&name_key;
    CHECK( 0, symbol );
    return NULL;
}

static int test_dlclose( void *handle )
{
    closes++;
    return real ? dlclose( handle ) : 0;
}

#define ERR(...) (errors++, printf( "  the driver says: " __VA_ARGS__ ))
#define debugstr_a(str) (str)
#define dlopen test_dlopen
#define dlsym test_dlsym
#define dlclose test_dlclose
#include "../../../dlls/winemac.drv/app_identity.h"
#undef dlopen
#undef dlsym
#undef dlclose

@interface TestApp : NSObject
@property (nonatomic) NSApplicationActivationPolicy activationPolicy;
@property (retain, nonatomic) NSMenu *mainMenu;
@property (retain, nonatomic) NSMenu *windowsMenu;
@property (retain, nonatomic) NSImage *applicationIconImage;
@end

@implementation TestApp
@synthesize activationPolicy, mainMenu, windowsMenu, applicationIconImage;
- (void) setActivationPolicy:(NSApplicationActivationPolicy)policy
{
    if (policy == NSApplicationActivationPolicyRegular) [events addObject:@"regular"];
    activationPolicy = policy;
}
@end

static TestApp *test_app;
static bool enable_app_nap = true;

static NSString *WineLocalizedString( unsigned int string )
{
    switch (string)
    {
    case STRING_MENU_ITEM_HIDE_APPNAME: return @"Hide %@";
    case STRING_MENU_ITEM_HIDE: return @"Hide";
    case STRING_MENU_ITEM_QUIT_APPNAME: return @"Quit %@";
    case STRING_MENU_ITEM_QUIT: return @"Quit";
    default: return @"another";
    }
}

@interface WineApplicationController : NSObject
@property (retain, nonatomic) NSImage *applicationIcon;
- (void) transformProcessToForeground:(BOOL)activateIfTransformed;
- (void) tryToActivateIgnoringOtherApps:(BOOL)ignore;
@end

#define NSApp test_app

@implementation WineApplicationController
@synthesize applicationIcon;
- (void) tryToActivateIgnoringOtherApps:(BOOL)ignore {}
#include "transform.m"
@end

static WineApplicationController *controller;

static void set_variable( const char *variable, const char *value )
{
    if (value) setenv( variable, value, 1 );
    else unsetenv( variable );
}

/* has the driver make this process a foreground one with the three variables set */
static void transform( const char *name, const char *bundle, const char *identifier )
{
    set_variable( "WINE_MAC_APP_NAME", name );
    set_variable( "WINE_MAC_APP_BUNDLE", bundle );
    set_variable( "WINE_MAC_APP_BUNDLE_ID", identifier );
    [events removeAllObjects];
    errors = opens = closes = 0;
    test_app.activationPolicy = NSApplicationActivationPolicyProhibited;
    test_app.mainMenu = nil;
    [controller transformProcessToForeground:NO];
}

/* the application menu has "Hide <name>" and "Quit <name>", for no <name> with the bundle's name as upstream */
static BOOL menu_has( NSString *name )
{
    NSMenu *menu = [[test_app.mainMenu itemAtIndex:0] submenu];

    if (!name) name = [[NSBundle mainBundle] objectForInfoDictionaryKey:(NSString *)kCFBundleNameKey];
    return [menu indexOfItemWithTitle:[name length] ? [@"Hide " stringByAppendingString:name] : @"Hide"] >= 0 &&
           [menu indexOfItemWithTitle:[name length] ? [@"Quit " stringByAppendingString:name] : @"Quit"] >= 0;
}

/* <set>: what LaunchServices has to get, before the policy. <menu>: the menu's name, nil for upstream's.
 * <complaints>: how many errors the driver logs. <opened>: whether it opens LaunchServices */
static void expect( const char *what, NSArray *set, NSString *menu, int complaints, BOOL opened )
{
    NSArray *want = [set arrayByAddingObject:@"regular"];

    checks++;
    if ([events isEqualToArray:want] && menu_has( menu ) && errors == complaints && opens == opened && closes == opens)
        return;
    failures++;
    printf( "FAIL %s: did (%s), wanted (%s), the menu is %s, %d errors for %d, opened %d for %d, closed %d\n", what,
            [[events componentsJoinedByString:@", "] UTF8String], [[want componentsJoinedByString:@", "] UTF8String],
            menu_has( menu ) ? "right" : "wrong", errors, complaints, opens, opened, closes );
}

static void expect_real( const char *bundle )
{
    CFTypeRef (*copy_item)( int, CFTypeRef, CFStringRef ) = dlsym( RTLD_DEFAULT, "_LSCopyApplicationInformationItem" );
    CFTypeRef (*real_asn)( void ) = dlsym( RTLD_DEFAULT, "_LSGetCurrentApplicationASN" );
    CFStringRef *real_key = dlsym( RTLD_DEFAULT, "_kLSDisplayNameKey" );
    CFTypeRef name, path, identifier;

    real = YES;
    transform( "Guild Wars 2", bundle, "org.example.gw2-test" );
    real = NO;
    expect( "the real LaunchServices takes all three", @[], @"Guild Wars 2", 0, YES );
    if (!copy_item || !real_asn || !real_key)
    {
        CHECK( 0, "the real LaunchServices has the symbols to read the name back" );
        return;
    }
    name = copy_item( -2, real_asn(), *real_key );
    path = copy_item( -2, real_asn(), CFSTR("LSBundlePath") );
    identifier = copy_item( -2, real_asn(), CFSTR("CFBundleIdentifier") );
    CHECK( [(id)name isEqual:@"Guild Wars 2"], "the real LaunchServices gives the name back" );
    /* a report: what the Dock makes of these two is a check on my Mac */
    printf( "LaunchServices has the name %s, the bundle %s and the identifier %s\n", [[(id)name description] UTF8String],
            [[(id)path description] UTF8String], [[(id)identifier description] UTF8String] );
    if (name) CFRelease( name );
    if (path) CFRelease( path );
    if (identifier) CFRelease( identifier );
}

int main( int argc, char **argv )
{
    static const char * const symbols[] =
        { "_LSGetCurrentApplicationASN", "_LSSetApplicationInformationItem", "_kLSDisplayNameKey" };
    static const char gw2_id[] = "org.example.gw2-test";

    @autoreleasepool
    {
        char bundle[1024], missing[1024], file[1024], locked[1024];
        NSString *gw2 = @"Guild Wars 2", *set_name = @"the display name=Guild Wars 2";
        NSString *set_bundle, *set_id = @"CFBundleIdentifier=org.example.gw2-test";
        FILE *f;
        size_t i;

        setvbuf( stdout, NULL, _IONBF, 0 );
        if (argc != 2 || argv[1][0] != '/')
        {
            fprintf( stderr, "usage: app_identity <absolute work dir>\n" );
            return 2;
        }
        snprintf( bundle, sizeof(bundle), "%s/Guild Wars 2.app", argv[1] );
        snprintf( missing, sizeof(missing), "%s/missing.app", argv[1] );
        snprintf( file, sizeof(file), "%s/file.app", argv[1] );
        snprintf( locked, sizeof(locked), "%s/locked.app", argv[1] );
        mkdir( bundle, 0755 );
        rmdir( locked );
        /* the file is executable, so only the check for a folder refuses it */
        if (access( bundle, R_OK | X_OK ) || mkdir( locked, 0 ) || !(f = fopen( file, "w" )) || fclose( f ) ||
            chmod( file, 0755 ) || chdir( argv[1] ))
        {
            printf( "FAIL the test's own files can't be written to %s\n", argv[1] );
            return 1;
        }
        set_bundle = [@"LSBundlePath=" stringByAppendingString:@(bundle)];

        [NSApplication sharedApplication];
        events = [[NSMutableArray alloc] init];
        test_app = [[TestApp alloc] init];
        controller = [[WineApplicationController alloc] init];

        transform( NULL, NULL, NULL );
        expect( "all unset", @[], nil, 0, NO );
        transform( "", "", "" );
        expect( "all empty", @[], nil, 0, NO );
        transform( "Guild Wars 2", NULL, NULL );
        expect( "the name alone", @[set_name], gw2, 0, YES );
        transform( NULL, bundle, NULL );
        expect( "the bundle alone", @[set_bundle], nil, 0, YES );
        transform( NULL, bundle, gw2_id );
        expect( "the bundle and its identifier", @[set_bundle, set_id], nil, 0, YES );
        transform( "Guild Wars 2", bundle, gw2_id );
        expect( "all three", @[set_name, set_bundle, set_id], gw2, 0, YES );

        [events removeAllObjects];
        [controller transformProcessToForeground:NO];
        CHECK( ![events count], "a process that is in the foreground already is left alone" );

        /* a refused bundle takes the identifier with it, and leaves the name */
        transform( "Guild Wars 2", "Guild Wars 2.app", gw2_id );
        expect( "a relative path to a good bundle", @[set_name], gw2, 2, YES );
        transform( "Guild Wars 2", missing, gw2_id );
        expect( "a missing bundle", @[set_name], gw2, 2, YES );
        transform( "Guild Wars 2", file, gw2_id );
        expect( "a file for a bundle", @[set_name], gw2, 2, YES );
        if (geteuid())
        {
            transform( "Guild Wars 2", locked, gw2_id );
            expect( "a bundle I can't read", @[set_name], gw2, 2, YES );
        }
        transform( NULL, missing, gw2_id );
        expect( "a missing bundle without a name", @[], nil, 2, NO );
        transform( NULL, NULL, gw2_id );
        expect( "the identifier alone", @[], nil, 1, NO );
        transform( "\xff", bundle, gw2_id );
        expect( "a name that isn't UTF-8", @[set_bundle, set_id], nil, 1, YES );

        not_loaded = YES;
        transform( "Guild Wars 2", bundle, gw2_id );
        expect( "LaunchServices isn't loaded yet", @[set_name, set_bundle, set_id], gw2, 0, YES );
        not_loaded = NO;
        no_library = YES;
        transform( "Guild Wars 2", bundle, gw2_id );
        expect( "no LaunchServices", @[], gw2, 1, NO );
        no_library = NO;
        for (i = 0; i < sizeof(symbols) / sizeof(symbols[0]); i++)
        {
            no_symbol = symbols[i];
            transform( "Guild Wars 2", bundle, gw2_id );
            expect( no_symbol, @[], gw2, 1, YES );
        }
        no_symbol = NULL;
        no_asn = YES;
        transform( "Guild Wars 2", bundle, gw2_id );
        expect( "a process LaunchServices doesn't know", @[], gw2, 1, YES );
        no_asn = NO;
        refusal = -50;
        transform( "Guild Wars 2", bundle, gw2_id );
        expect( "LaunchServices refuses each value", @[set_name, set_bundle, set_id], gw2, 3, YES );
        refusal = 0;

        expect_real( bundle );

        rmdir( locked );
        printf( "%d checks, %d failed\n", checks, failures );
        return failures != 0;
    }
}
