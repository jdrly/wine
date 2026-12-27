/* gw2 (jdrly/swtor-on-mac#20, docs/gw2/adr/0044): the options, sizes, hot spots and pixels of the Mac
 * driver's CursorScale (dlls/winemac.drv/cursor_scale.h), built natively and run without Wine. The images
 * are allocated to the byte, so AddressSanitizer sees a read or write past one. It needs no Mac, and
 * Lint runs it on Linux.
 *
 * Prints "gw2 test cursor_scale: passed" and exits 0, or names each case that failed and exits 1. */
#include <stdarg.h>
#include <stdio.h>

#include "../../../dlls/winemac.drv/cursor_scale.h"

#define ARRAY_SIZE(x) ((int)(sizeof(x) / sizeof((x)[0])))
#define WHITE 0xffffffffu
#define BLACK 0xff000000u

static int failed;

static void __attribute__((format(printf, 2, 3))) check( bool ok, const char *format, ... )
{
    va_list args;

    if (ok) return;
    va_start( args, format );
    printf( "gw2 test cursor_scale: " );
    vprintf( format, args );
    printf( "\n" );
    va_end( args );
    failed++;
}

static uint32_t *image( int w, int h )
{
    uint32_t *pixels = calloc( w * h, sizeof(*pixels) );

    if (!pixels) exit( 2 );
    return pixels;
}

/* <want> 0 for a value that has to be refused */
static void check_parse( const unsigned short *str, const char *name, double want )
{
    double scale = 1.25;
    bool ok = cursor_scale_parse( str, &scale );

    check( ok == !!want && scale == (want ? want : 1.25), "CursorScale \"%s\": %s, %g, expected %g", name,
           ok ? "taken" : "refused", scale, want );
}
#define PARSE(str, want) check_parse( u##str, str, want )

static void check_filter( const unsigned short *str, const char *name, int want )
{
    enum cursor_scale_filter filter = CURSOR_SCALE_XBR;
    bool ok = cursor_scale_parse_filter( str, &filter );

    check( ok == (want >= 0) && filter == (want >= 0 ? want : CURSOR_SCALE_XBR), "CursorScaleFilter \"%s\": %s, %d",
           name, ok ? "taken" : "refused", filter );
}
#define FILTER(str, want) check_filter( u##str, str, want )

/* <want_w> 0 for a cursor that has to keep its size */
static void check_size( double scale, int w, int h, int want_w, int want_h )
{
    int scaled_w = 0, scaled_h = 0;
    bool ok = cursor_scale_size( scale, w, h, &scaled_w, &scaled_h );

    check( ok == !!want_w && (!ok || (scaled_w == want_w && scaled_h == want_h)), "%dx%d at %g: %s, %dx%d", w, h,
           scale, ok ? "scaled" : "kept", scaled_w, scaled_h );
}

static void check_hot_spot( int hot, int size, int scaled_size, int want )
{
    int got = cursor_scale_hot_spot( hot, size, scaled_size );

    check( got == want, "the hot spot %d of %d in %d: %d, expected %d", hot, size, scaled_size, got, want );
}

/* <src> through the xbr filter, or NULL when the cursor keeps its size. The caller frees it. */
static uint32_t *scale_image( const uint32_t *src, int w, int h, double scale, int *scaled_w, int *scaled_h )
{
    uint32_t *dst;

    if (!cursor_scale_size( scale, w, h, scaled_w, scaled_h )) return NULL;
    dst = image( *scaled_w, *scaled_h );
    check( cursor_scale_xbr( src, w, h, dst, *scaled_w, *scaled_h ), "%dx%d at %g failed", w, h, scale );
    return dst;
}

/* any image, of any size: no access outside it, and no colour above its alpha */
static void check_random( void )
{
    static const double scales[] = { 1.01, 1.1, 1.5, 1.75, 2, 2.5, 3, 3.9, 4 };
    static const int sizes[][2] = { {1, 1}, {1, 2}, {2, 1}, {1, 64}, {64, 1}, {3, 5}, {31, 17}, {32, 32}, {48, 32} };
    unsigned int seed = 20;
    int i, j, k, n, w, h, scaled_w, scaled_h;

    for (i = 0; i < ARRAY_SIZE(scales); i++)
    for (j = 0; j < ARRAY_SIZE(sizes); j++)
    for (n = 0; n < 4; n++)
    {
        uint32_t *src = image( w = sizes[j][0], h = sizes[j][1] ), *dst;
        int bad = 0;

        for (k = 0; k < w * h; k++)
        {
            uint32_t alpha, pixel;
            int shift;

            seed = seed * 1103515245 + 12345;
            /* half the images have only clear and opaque pixels, the hardest edges */
            alpha = n & 1 ? (seed >> 16 & 1) * 255 : seed >> 16 & 0xff;
            pixel = alpha << 24;
            for (shift = 0; shift < 24; shift += 8)
            {
                seed = seed * 1103515245 + 12345;
                pixel |= (seed >> 16 & 0xff) * alpha / 255 << shift;
            }
            src[k] = pixel;
        }
        if ((dst = scale_image( src, w, h, scales[i], &scaled_w, &scaled_h )))
            for (k = 0; k < scaled_w * scaled_h; k++)
            {
                uint32_t p = dst[k], alpha = p >> 24;
                if ((p >> 16 & 0xff) > alpha || (p >> 8 & 0xff) > alpha || (p & 0xff) > alpha) bad++;
            }
        check( dst && !bad, "%dx%d at %g: %d pixels with a colour above their alpha", w, h, scales[i], bad );
        free( src );
        free( dst );
    }
}

/* one colour stays that colour, clear, half clear or opaque */
static void check_flat( double scale )
{
    static const uint32_t colours[] = { 0, WHITE, BLACK, 0x80402010 };
    int i, k, scaled_w, scaled_h;

    for (i = 0; i < ARRAY_SIZE(colours); i++)
    {
        uint32_t *src = image( 32, 20 ), *dst;
        int bad = 0;

        for (k = 0; k < 32 * 20; k++) src[k] = colours[i];
        dst = scale_image( src, 32, 20, scale, &scaled_w, &scaled_h );
        for (k = 0; k < scaled_w * scaled_h; k++) bad += dst[k] != colours[i];
        check( !bad, "%08x at %g: %d pixels have another colour", colours[i], scale, bad );
        free( src );
        free( dst );
    }
}

/* An arrow's tip: opaque from the hot spot down and to the right, below the diagonal. The image isn't
   square and the hot spot not on the diagonal, so swapped axes show. */
static void check_arrow( double scale )
{
    const int w = 32, h = 24, hot_x = 10, hot_y = 4;
    uint32_t *src = image( w, h ), *dst;
    int x, y, scaled_w, scaled_h, tip_x, tip_y, edge = 0, wrong = 0;

    for (y = hot_y; y < h; y++)
        for (x = hot_x; x < w && x - hot_x <= y - hot_y; x++) src[y * w + x] = WHITE;
    dst = scale_image( src, w, h, scale, &scaled_w, &scaled_h );
    tip_x = cursor_scale_hot_spot( hot_x, w, scaled_w );
    tip_y = cursor_scale_hot_spot( hot_y, h, scaled_h );

    for (y = 0; y < scaled_h; y++)
        for (x = 0; x < scaled_w; x++)
        {
            /* the middle of this pixel, in the source's pixels from the tip */
            double from_x = (x + 0.5) * w / scaled_w - hot_x, from_y = (y + 0.5) * h / scaled_h - hot_y;
            uint32_t alpha = dst[y * scaled_w + x] >> 24;

            if (from_x > 3 && from_y - from_x > 3) wrong += alpha < 250;
            else if (from_x < -3 || from_y < -3 || from_x - from_y > 4) wrong += alpha > 5;
            else if (from_x > 3 && from_y < h - hot_y - 3 && alpha > 40 && alpha < 215) edge++;
        }
    check( !wrong, "the arrow at %g: %d pixels are on the wrong side of its edge", scale, wrong );
    check( edge > 10, "the arrow at %g: only %d pixels smooth its diagonal", scale, edge );
    /* one source pixel below the hot spot, since the filter rounds the tip itself */
    y = tip_y + lround( scale );
    check( dst[y * scaled_w + tip_x] >> 24 > 215 && dst[y * scaled_w + tip_x - 1] >> 24 < 40 &&
           dst[(tip_y - 1) * scaled_w + tip_x] >> 24 < 40, "the arrow at %g: the tip isn't at the hot spot", scale );
    free( src );
    free( dst );
}

/* the sides of a rectangle stay sharp at 2 and 4, where nothing is resampled */
static void check_sides( int scale )
{
    uint32_t *src = image( 32, 24 ), *dst;
    int x, y, scaled_w, scaled_h, bad = 0;

    for (y = 6; y < 18; y++)
        for (x = 8; x < 28; x++) src[y * 32 + x] = WHITE;
    dst = scale_image( src, 32, 24, scale, &scaled_w, &scaled_h );
    for (y = 0; y < scaled_h; y++)
        for (x = 0; x < scaled_w; x++)
        {
            int from_x = x / scale, from_y = y / scale;

            if ((from_x < 10 || from_x > 25) && (from_y < 8 || from_y > 15)) continue; /* a corner */
            bad += dst[y * scaled_w + x] != src[from_y * 32 + from_x];
        }
    check( !bad, "a rectangle at %d: %d pixels of its sides aren't sharp", scale, bad );
    free( src );
    free( dst );
}

int main( void )
{
    static const double scales[] = { 1.5, 2, 3, 4 };
    int i;

    PARSE( "1", 1 );
    PARSE( "1.5", 1.5 );
    PARSE( "2", 2 );
    PARSE( "4", 4 );
    PARSE( "0.5", 1 );
    PARSE( "4.5", 4 );
    PARSE( "100", 4 );
    PARSE( "", 0 );
    PARSE( "0", 0 );
    PARSE( "-2", 0 );
    PARSE( "1,5", 0 );
    PARSE( "2x", 0 );
    PARSE( "nan", 0 );
    PARSE( "inf", 0 );
    PARSE( "1000", 0 );
    PARSE( "\u0662", 0 );
    PARSE( "\u0132", 0 );  /* '2' in its low byte */
    PARSE( "2.0000000000000000000000000000000", 0 );  /* too long for the buffer */

    FILTER( "nearest", CURSOR_SCALE_NEAREST );
    FILTER( "smooth", CURSOR_SCALE_SMOOTH );
    FILTER( "xbr", CURSOR_SCALE_XBR );
    FILTER( "", -1 );
    FILTER( "Nearest", -1 );
    FILTER( "nearest-neighbour", -1 );

    check_size( 1, 32, 32, 0, 0 );
    check_size( 0.5, 32, 32, 0, 0 );
    check_size( 0, 32, 32, 0, 0 );
    check_size( -2, 32, 32, 0, 0 );
    check_size( NAN, 32, 32, 0, 0 );
    check_size( 2, 0, 32, 0, 0 );
    check_size( 1.5, 32, 32, 48, 48 );
    check_size( 2, 32, 48, 64, 96 );
    check_size( 1.3, 32, 32, 42, 42 );
    check_size( 1.01, 1, 1, 1, 1 );
    check_size( 2, 128, 128, 256, 256 );
    check_size( 2, 129, 32, 0, 0 );
    check_size( 1.5, 1 << 30, 32, 0, 0 );

    check_hot_spot( 5, 32, 32, 5 );
    check_hot_spot( 0, 32, 48, 0 );
    check_hot_spot( 5, 32, 48, 7 );
    check_hot_spot( 10, 32, 48, 15 );
    check_hot_spot( 31, 32, 48, 46 );
    check_hot_spot( 5, 32, 64, 10 );
    check_hot_spot( 31, 32, 64, 62 );
    check_hot_spot( 255, 256, 256, 255 );
    check_hot_spot( 10, 32, 35, 10 );  /* at 1.1, where the factor alone gives 11 */

    check_random();
    for (i = 0; i < ARRAY_SIZE(scales); i++)
    {
        check_flat( scales[i] );
        check_arrow( scales[i] );
    }
    check_sides( 2 );
    check_sides( 4 );

    if (failed) return 1;
    printf( "gw2 test cursor_scale: passed\n" );
    return 0;
}
