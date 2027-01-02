/* gw2: fullscreen minimize, Stage Manager level, and covering-window display-change guards,
 * built natively with AppKit and run without Wine.
 *
 * Runs the driver's own methods cut from dlls/winemac.drv/cocoa_window.m by mouse_clip.zsh into
 * window_methods.m, with stand-ins for NSApp, WineApplicationController, NSScreen and NSWindow.
 *
 * Prints one line per failed check, then "<n> checks, <m> failed", and exits 1 if any failed. */
#import <AppKit/AppKit.h>
#include <stdbool.h>
#include <stdio.h>

static int checks, failures;

#define CHECK(cond, what) do { checks++; if (!(cond)) { failures++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

#define TRACE(...) do {} while (0)

enum {
    REASSERT_WINDOW_POSITION = 1,
    TOP_NONE = 0,
    TOPMOST_FLOAT_INACTIVE_ALL = 1,
    TOPMOST_FLOAT_INACTIVE_NONFULLSCREEN = 2,
};

typedef struct {
    int type;
    void *window;
} macdrv_event;

static int topmost_float_inactive = TOP_NONE;
static bool native_fullscreen;
static BOOL fake_stage_manager;
static BOOL fake_app_active;
static BOOL fake_displays_captured;
static int clip_cursor_null_calls;

static BOOL stage_manager_enabled(void) { return fake_stage_manager; }
static void NtUserClipCursor(void *p) { if (!p) clip_cursor_null_calls++; }

static macdrv_event *macdrv_create_event(int type, id window)
{
    macdrv_event *ev = calloc(1, sizeof(*ev));
    ev->type = type;
    ev->window = (__bridge void *)window;
    return ev;
}

static void macdrv_release_event(macdrv_event *ev) { free(ev); }

@interface FakeScreen : NSObject
@property (nonatomic) NSRect frame;
@end
@implementation FakeScreen
@synthesize frame;
@end

static NSArray *fake_screens;
static id screen_covered_by_rect(NSRect rect, NSArray *screens)
{
    for (FakeScreen *s in screens)
        if (NSContainsRect(rect, s.frame))
            return s;
    return nil;
}

@interface FakeApp : NSObject
- (BOOL) isActive;
@end
@implementation FakeApp
- (BOOL) isActive { return fake_app_active; }
@end

static FakeApp *fake_app;

@interface WineEventQueue : NSObject
@property (retain, nonatomic) NSMutableArray *posted;
- (void) postEvent:(macdrv_event *)event;
@end
@implementation WineEventQueue
@synthesize posted;
- (id) init
{
    self = [super init];
    if (self) posted = [[NSMutableArray alloc] init];
    return self;
}
- (void) dealloc
{
    [posted release];
    [super dealloc];
}
- (void) postEvent:(macdrv_event *)event
{
    [posted addObject:@(event->type)];
}
@end

@class WineWindow;

@interface WineApplicationController : NSObject
@property (nonatomic) int prepareToMiniaturizeCount;
@property (nonatomic) int updateFullscreenWindowsCount;
@property (nonatomic) int adjustWindowLevelsCount;
@property (nonatomic) int updateFullscreenPresentationCount;
@property (nonatomic) BOOL anyWineWindowVisible;
+ (WineApplicationController *) sharedController;
- (BOOL) areDisplaysCaptured;
- (void) prepareToMiniaturize;
- (void) updateFullscreenWindows;
- (void) adjustWindowLevels;
- (void) updateFullscreenPresentation:(BOOL)active;
- (void) windowWillOrderOut:(WineWindow *)window;
- (void) reassertCursorSoon;
- (BOOL) isAnyWineWindowVisible;
@end

static WineApplicationController *shared_controller;

@implementation WineApplicationController
@synthesize prepareToMiniaturizeCount, updateFullscreenWindowsCount, adjustWindowLevelsCount,
            updateFullscreenPresentationCount, anyWineWindowVisible;
+ (WineApplicationController *) sharedController { return shared_controller; }
- (BOOL) areDisplaysCaptured { return fake_displays_captured; }
- (void) prepareToMiniaturize { prepareToMiniaturizeCount++; }
- (void) updateFullscreenWindows { updateFullscreenWindowsCount++; }
- (void) adjustWindowLevels { adjustWindowLevelsCount++; }
- (void) updateFullscreenPresentation:(BOOL)active { (void)active; updateFullscreenPresentationCount++; }
- (void) windowWillOrderOut:(WineWindow *)window { (void)window; }
- (void) reassertCursorSoon {}
- (BOOL) isAnyWineWindowVisible { return anyWineWindowVisible; }
@end

static WineWindow *causing_becomeKeyWindow;
static WineWindow *keyLostToUndoneMinimize;

@interface TestBaseWindow : NSObject
{
@public
    NSRect frameRect;
    NSUInteger mask;
    BOOL visible;
    BOOL miniaturized;
    BOOL onActiveSpace;
    int superMiniaturizeCount;
    int superOrderOutCount;
    void (^onDisplayChanged)(id);
}
- (NSRect) frame;
- (NSUInteger) styleMask;
- (void) setStyleMask:(NSUInteger)m;
- (BOOL) isVisible;
- (BOOL) isMiniaturized;
- (BOOL) isOnActiveSpace;
- (id) screen;
- (NSRect) contentRectForFrameRect:(NSRect)r;
- (id) _displayChanged;
- (void) miniaturize:(id)sender;
- (void) deminiaturize:(id)sender;
- (void) orderOut:(id)sender;
@end

@implementation TestBaseWindow
- (NSRect) frame { return frameRect; }
- (NSUInteger) styleMask { return mask; }
- (void) setStyleMask:(NSUInteger)m { mask = m; }
- (BOOL) isVisible { return visible; }
- (BOOL) isMiniaturized { return miniaturized; }
- (BOOL) isOnActiveSpace { return onActiveSpace; }
- (id) screen { return [fake_screens firstObject]; }
- (NSRect) contentRectForFrameRect:(NSRect)r { return r; }
- (id) _displayChanged
{
    if (onDisplayChanged) onDisplayChanged(self);
    return nil;
}
- (void) miniaturize:(id)sender { (void)sender; superMiniaturizeCount++; }
- (void) deminiaturize:(id)sender { (void)sender; }
- (void) orderOut:(id)sender { (void)sender; visible = NO; superOrderOutCount++; }
@end

@interface FakeScreensProxy : NSObject
+ (NSArray *) screens;
@end
@implementation FakeScreensProxy
+ (NSArray *) screens { return fake_screens; }
@end

#undef NSApp
#define NSApp fake_app
#define NSScreen FakeScreensProxy

@interface WineWindow : TestBaseWindow
{
@public
    BOOL floating;
    BOOL clickThrough;
    BOOL overlayDroppedFlag;
    BOOL nfsOwnsFrameFlag;
    BOOL shaped;
    BOOL fullscreen;
    BOOL miniaturizing;
    BOOL restoreWhenMiniaturized;
    BOOL orderedOutForMinimize;
    BOOL ignore_windowDeminiaturize;
    BOOL enteringFullScreen;
    BOOL exitingFullScreen;
    BOOL adjustingToScreen;
    NSRect screenChangeFrame;
    NSRect screenChangeOldFrame;
    NSRect screenChangeContentRect;
    void *hwnd;
    WineEventQueue *queue;
    NSMutableArray *children;
}
@property (nonatomic) BOOL floating;
@property (nonatomic) BOOL clickThrough;
@property (nonatomic) void *hwnd;
- (BOOL) overlayDropped;
- (BOOL) nfsOwnsFrame;
- (BOOL) isShaped;
- (NSRect) wine_fractionalFrame;
- (NSArray *) childWineWindows;
- (void) endWindowDragging;
- (void) becameIneligibleParentOrChild;
- (NSInteger) minimumLevelForActive:(BOOL)active;
- (BOOL) coversMenuBarScreen;
- (NSRect) contentRectForCovering;
- (void) updateFullscreen;
- (NSArray *) windowsMovingAlong;
- (void) willAdjustToScreen;
- (void) didAdjustToScreen;
- (void) orderOutForMinimize;
- (void) miniaturizeForWin32;
- (void) windowDidMiniaturize:(NSNotification *)notification;
@end

@implementation WineWindow
@synthesize floating, clickThrough, hwnd;

- (id) init
{
    self = [super init];
    if (self)
    {
        queue = [[WineEventQueue alloc] init];
        children = [[NSMutableArray alloc] init];
    }
    return self;
}

- (void) dealloc
{
    [queue release];
    [children release];
    [super dealloc];
}

- (BOOL) overlayDropped { return overlayDroppedFlag; }
- (BOOL) nfsOwnsFrame { return nfsOwnsFrameFlag; }
- (BOOL) isShaped { return shaped; }
- (NSRect) wine_fractionalFrame { return frameRect; }
- (NSArray *) childWineWindows { return children; }
- (void) endWindowDragging {}
- (void) becameIneligibleParentOrChild {}

#include "window_methods.m"

@end

#undef NSScreen
#undef NSApp

static WineWindow *make_window(NSRect frame)
{
    WineWindow *w = [[[WineWindow alloc] init] autorelease];
    w->frameRect = frame;
    w->visible = YES;
    w->onActiveSpace = YES;
    return w;
}

static void test_miniaturize_for_win32(void)
{
    WineWindow *w;

    /* inactive non-nativeFS window with Stage Manager off: order out without touching Dock */
    fake_app_active = NO;
    fake_stage_manager = NO;
    shared_controller.prepareToMiniaturizeCount = 0;
    w = make_window(NSMakeRect(0, 0, 1920, 1080));
    [w miniaturizeForWin32];
    CHECK(w->orderedOutForMinimize == YES, "inactive minimize orders out");
    CHECK(shared_controller.prepareToMiniaturizeCount == 0, "inactive order-out leaves presentation options alone");
    CHECK(w->superMiniaturizeCount == 0, "inactive order-out skips super miniaturize:");

    /* active window: must call prepareToMiniaturize before super miniaturize: */
    fake_app_active = YES;
    shared_controller.prepareToMiniaturizeCount = 0;
    w = make_window(NSMakeRect(0, 0, 1920, 1080));
    [w miniaturizeForWin32];
    CHECK(w->orderedOutForMinimize == NO, "active minimize does not order out");
    CHECK(shared_controller.prepareToMiniaturizeCount == 1, "active minimize calls prepareToMiniaturize");
    CHECK(w->superMiniaturizeCount == 1, "active minimize calls super miniaturize:");

    /* inactive window under Stage Manager: calls prepareToMiniaturize before super miniaturize: */
    fake_app_active = NO;
    fake_stage_manager = YES;
    shared_controller.prepareToMiniaturizeCount = 0;
    w = make_window(NSMakeRect(0, 0, 1920, 1080));
    [w miniaturizeForWin32];
    CHECK(w->orderedOutForMinimize == NO, "Stage Manager minimize does not order out");
    CHECK(shared_controller.prepareToMiniaturizeCount == 1, "Stage Manager minimize calls prepareToMiniaturize");
    CHECK(w->superMiniaturizeCount == 1, "Stage Manager minimize calls super miniaturize:");

    /* inactive window in native fullscreen: falls through to prepareToMiniaturize */
    fake_app_active = NO;
    fake_stage_manager = NO;
    shared_controller.prepareToMiniaturizeCount = 0;
    w = make_window(NSMakeRect(0, 0, 1920, 1080));
    w->mask = NSWindowStyleMaskFullScreen;
    [w miniaturizeForWin32];
    CHECK(shared_controller.prepareToMiniaturizeCount == 1, "native fullscreen minimize calls prepareToMiniaturize");
    CHECK(w->superMiniaturizeCount == 1, "native fullscreen minimize calls super miniaturize:");
}

static void test_stage_manager_level(void)
{
    WineWindow *w = make_window(NSMakeRect(0, 0, 1920, 1080));

    fake_displays_captured = NO;
    native_fullscreen = false;
    topmost_float_inactive = TOP_NONE;

    w->fullscreen = YES;
    fake_stage_manager = YES;
    CHECK([w minimumLevelForActive:YES] == NSNormalWindowLevel + 1, "active fullscreen under Stage Manager rises by 1");
    CHECK([w minimumLevelForActive:NO] == NSNormalWindowLevel, "inactive fullscreen under Stage Manager stays normal");

    fake_stage_manager = NO;
    CHECK([w minimumLevelForActive:YES] == NSNormalWindowLevel, "active fullscreen without Stage Manager stays normal");

    fake_stage_manager = YES;
    w->fullscreen = NO;
    CHECK([w minimumLevelForActive:YES] == NSNormalWindowLevel, "active windowed under Stage Manager stays normal");

    /* #610 click-through overlay stays intact */
    w->fullscreen = YES;
    w.floating = YES;
    w.clickThrough = YES;
    w->overlayDroppedFlag = NO;
    CHECK([w minimumLevelForActive:YES] == NSFloatingWindowLevel, "active floating overlay keeps NSFloatingWindowLevel");
    w->overlayDroppedFlag = YES;
    CHECK([w minimumLevelForActive:YES] == NSNormalWindowLevel, "dropped floating overlay returns NSNormalWindowLevel");

    /* #422 native fullscreen Space keeps normal level */
    w.floating = NO;
    w.clickThrough = NO;
    native_fullscreen = true;
    w->nfsOwnsFrameFlag = YES;
    CHECK([w minimumLevelForActive:YES] == NSNormalWindowLevel, "native fullscreen Space keeps NSNormalWindowLevel");
    native_fullscreen = false;
    w->nfsOwnsFrameFlag = NO;

    /* captured displays still shield */
    fake_displays_captured = YES;
    CHECK([w minimumLevelForActive:YES] == CGShieldingWindowLevel() + 1, "captured displays keep shield level");
    fake_displays_captured = NO;
}

static void test_covering_window_display_changed(void)
{
    NSRect full = NSMakeRect(0, 0, 1920, 1080);
    NSRect belowMenu = NSMakeRect(0, 0, 1920, 1055);
    NSRect small = NSMakeRect(100, 100, 800, 600);
    WineWindow *owner = make_window(full);
    WineWindow *child = make_window(full);
    WineWindow *grandchild = make_window(small);
    __block BOOL nestedCovers = NO;
    __block BOOL nestedFullscreen = NO;
    __block NSUInteger childEventsDuringMove = 0;
    __block NSUInteger grandchildEventsDuringMove = 0;

    [owner->children addObject:child];
    [child->children addObject:grandchild];
    owner->fullscreen = YES;
    child->fullscreen = YES;
    shared_controller.updateFullscreenWindowsCount = 0;

    owner->onDisplayChanged = ^(id selfObj) {
        WineWindow *win = (WineWindow *)selfObj;
        childEventsDuringMove = [child->queue.posted count];
        grandchildEventsDuringMove = [grandchild->queue.posted count];
        win->frameRect = belowMenu;
        child->frameRect = belowMenu;
        [win updateFullscreen];
        nestedCovers = [win coversMenuBarScreen];
        nestedFullscreen = win->fullscreen;
    };

    [owner _displayChanged];
    CHECK(nestedFullscreen == YES, "covering window stays fullscreen during _displayChanged move");
    CHECK(nestedCovers == YES, "covering window still covers menu bar screen during _displayChanged move");
    CHECK(shared_controller.updateFullscreenWindowsCount == 0, "no nested updateFullscreenWindows thrash during move");
    CHECK([owner->queue.posted count] == 1 && [owner->queue.posted[0] intValue] == REASSERT_WINDOW_POSITION,
          "owner gets REASSERT_WINDOW_POSITION");
    CHECK(childEventsDuringMove == 1 && [child->queue.posted[0] intValue] == REASSERT_WINDOW_POSITION,
          "child gets REASSERT_WINDOW_POSITION before parent moves");
    CHECK(grandchildEventsDuringMove == 1 && [grandchild->queue.posted[0] intValue] == REASSERT_WINDOW_POSITION,
          "grandchild gets REASSERT_WINDOW_POSITION before parent moves");

    /* After _displayChanged, while still at Cocoa's displaced frame, covering state persists */
    [owner updateFullscreen];
    CHECK(owner->fullscreen == YES, "covering window stays fullscreen while at screenChangeFrame");
    CHECK([owner coversMenuBarScreen] == YES, "coversMenuBarScreen stays YES while at screenChangeFrame");
    CHECK(NSEqualRects([child contentRectForCovering], full), "child keeps pre-move content rect while displaced");

    /* Any other move ends screenChangeFrame preservation */
    owner->frameRect = small;
    [owner updateFullscreen];
    CHECK(owner->fullscreen == NO, "non-screenChange move updates fullscreen to NO");

    /* orderOutForMinimize clears screenChangeFrame */
    child->visible = YES;
    child->frameRect = belowMenu;
    [child orderOutForMinimize];
    CHECK(NSIsEmptyRect(child->screenChangeFrame), "orderOutForMinimize clears screenChangeFrame");
    CHECK(NSEqualRects([child contentRectForCovering], belowMenu), "cleared screenChangeFrame returns real frame");

    /* windowDidMiniaturize clears screenChangeFrame */
    child->screenChangeFrame = belowMenu;
    [child windowDidMiniaturize:nil];
    CHECK(NSIsEmptyRect(child->screenChangeFrame), "windowDidMiniaturize clears screenChangeFrame");
}

int main(void)
{
    @autoreleasepool
    {
        FakeScreen *s = [[[FakeScreen alloc] init] autorelease];
        s.frame = NSMakeRect(0, 0, 1920, 1080);
        fake_screens = @[s];
        fake_app = [[FakeApp alloc] init];
        shared_controller = [[WineApplicationController alloc] init];

        test_miniaturize_for_win32();
        test_stage_manager_level();
        test_covering_window_display_changed();

        [shared_controller release];
        [fake_app release];
    }

    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
