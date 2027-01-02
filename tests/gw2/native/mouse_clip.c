/* gw2: Retina cursor clipping right and bottom edge, without Wine or AppKit.
 * It runs the driver's own clip_cursor_location(), which mouse_clip.zsh cuts out of
 * dlls/winemac.drv/cocoa_cursorclipping.m into clip_cursor_location.c.
 *
 * Prints one line per failed check, then "<n> checks, <m> failed", and exits 1 if any failed. */
#include <stdbool.h>
#include <stdio.h>

typedef double CGFloat;
typedef struct { CGFloat x, y; } CGPoint;
typedef struct { CGFloat width, height; } CGSize;
typedef struct { CGPoint origin; CGSize size; } CGRect;

static inline CGFloat CGRectGetMinX(CGRect r) { return r.origin.x; }
static inline CGFloat CGRectGetMinY(CGRect r) { return r.origin.y; }
static inline CGFloat CGRectGetMaxX(CGRect r) { return r.origin.x + r.size.width; }
static inline CGFloat CGRectGetMaxY(CGRect r) { return r.origin.y + r.size.height; }

static bool retina_on;

#include "clip_cursor_location.c"

static int checks, failures;

static void check(const char *what, bool retina, CGRect rect, CGPoint in, CGPoint want)
{
    CGPoint got = in;

    retina_on = retina;
    clip_cursor_location(rect, &got);
    checks++;
    if (got.x == want.x && got.y == want.y) return;
    failures++;
    printf("FAIL %s: retina=%d in=(%.2f, %.2f) got=(%.2f, %.2f) want=(%.2f, %.2f)\n",
           what, retina, in.x, in.y, got.x, got.y, want.x, want.y);
}

int main(void)
{
    CGRect full_1x = { { 0, 0 }, { 1920, 1080 } };
    CGRect full_2x = { { 0, 0 }, { 1280, 720 } };
    CGRect frac = { { 10.5, 20.5 }, { 100.5, 50.5 } };
    CGRect left_mon = { { -1440, -900 }, { 1440, 900 } };

    /* non-Retina: one point is one pixel */
    check("1x right/bottom edge", false, full_1x, (CGPoint){ 1920, 1080 }, (CGPoint){ 1919, 1079 });
    check("1x subpixel past last pixel", false, full_1x, (CGPoint){ 1919.5, 1079.5 }, (CGPoint){ 1919, 1079 });
    check("1x last pixel", false, full_1x, (CGPoint){ 1919, 1079 }, (CGPoint){ 1919, 1079 });
    check("1x top/left clamp", false, full_1x, (CGPoint){ -5, -10 }, (CGPoint){ 0, 0 });
    check("1x interior", false, full_1x, (CGPoint){ 500.25, 300.75 }, (CGPoint){ 500.25, 300.75 });
    check("1x negative origin edge", false, left_mon, (CGPoint){ 0, 0 }, (CGPoint){ -1, -1 });
    check("1x negative origin min", false, left_mon, (CGPoint){ -1500, -950 }, (CGPoint){ -1440, -900 });

    /* Retina: half a point is the last pixel */
    check("2x right/bottom edge", true, full_2x, (CGPoint){ 1280, 720 }, (CGPoint){ 1279.5, 719.5 });
    check("2x last pixel stays", true, full_2x, (CGPoint){ 1279.5, 719.5 }, (CGPoint){ 1279.5, 719.5 });
    check("2x past last pixel clamps to half point", true, full_2x, (CGPoint){ 1279.75, 719.75 }, (CGPoint){ 1279.5, 719.5 });
    check("2x previous pixel untouched", true, full_2x, (CGPoint){ 1279, 719 }, (CGPoint){ 1279, 719 });
    check("2x top/left clamp", true, full_2x, (CGPoint){ -1, -1 }, (CGPoint){ 0, 0 });
    check("2x fractional clip right/bottom", true, frac, (CGPoint){ 111, 71 }, (CGPoint){ 110.5, 70.5 });
    check("2x fractional clip top/left", true, frac, (CGPoint){ 10, 20 }, (CGPoint){ 10.5, 20.5 });
    check("2x negative origin edge", true, left_mon, (CGPoint){ 0, 0 }, (CGPoint){ -0.5, -0.5 });

    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
