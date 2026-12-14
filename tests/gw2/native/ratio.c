/* gw2 (jdrly/gw2-on-mac#159, #503): I test Wine's make_ratio() with the server's
 * struct ratio. Wine 12 uses int for both terms, so even the modes that overflowed
 * the old 16-bit fields must come back exactly in lowest terms. */
#include <stdio.h>

typedef unsigned int UINT;

#include "make_ratio.c"

static int failed;

static void exact( const char *what, UINT num, UINT den, int want_num, int want_den )
{
    struct ratio r = make_ratio( num, den );

    if ((r.num != want_num || r.den != want_den) && failed++ < 20)
        printf( "gw2 test ratio: %s: %u/%u gave %d/%d, expected %d/%d\n",
                what, num, den, r.num, r.den, want_num, want_den );
}

static int reduced( const char *what, UINT num, UINT den )
{
    UINT a = num, b = den;

    while (b)
    {
        UINT t = a % b;
        a = b;
        b = t;
    }
    exact( what, num, den, num / a, den / a );
    return num / a > 0xffff || den / a > 0xffff;
}

int main( void )
{
    static const struct { const char *what; UINT width, height, dpi, mode_width, mode_height; } issue[] =
    {
        { "1366x768 on 3840x2160", 3840, 2160, 192, 1366, 768 },
        { "1366x768 on 3456x2234", 3456, 2234, 192, 1366, 768 },
        { "1366x768 on 3024x1964", 3024, 1964, 192, 1366, 768 },
        { "1512x982 on 3840x2160", 3840, 2160, 192, 1512, 982 },
        { "1728x1117 on 3840x2160", 3840, 2160, 192, 1728, 1117 },
        { "1800x1169 on 3840x2160", 3840, 2160, 192, 1800, 1169 },
        { "2056x1329 on 3840x2160", 3840, 2160, 192, 2056, 1329 },
    };
    static const UINT displays[][2] =
    {
        { 3840, 2160 }, { 3456, 2234 }, { 3024, 1964 }, { 2560, 1600 }, { 1920, 1080 }, { 5120, 2880 }, { 6016, 3384 },
    };
    static const UINT dpis[] = { 96, 120, 144, 192, 288 };
    unsigned int i, j, w, h, terms = 0, wide = 0;

    setvbuf( stdout, NULL, _IONBF, 0 );

    exact( "1168x730 on 3456x2234, height", 214464, 365, 214464, 365 );
    exact( "the same unreduced", 192 * 2234, 730, 214464, 365 );
    exact( "its reciprocal", 365, 214464, 365, 214464 );
    for (i = 0; i < sizeof(issue) / sizeof(issue[0]); i++)
    {
        reduced( issue[i].what, issue[i].dpi * issue[i].width, issue[i].mode_width );
        reduced( issue[i].what, issue[i].dpi * issue[i].height, issue[i].mode_height );
        reduced( issue[i].what, issue[i].mode_width, issue[i].dpi * issue[i].width );
        reduced( issue[i].what, issue[i].mode_height, issue[i].dpi * issue[i].height );
    }

    exact( "the physical mode", 192 * 3840, 3840, 192, 1 );
    exact( "1920x1080 on 3840x2160", 192 * 3840, 1920, 384, 1 );
    exact( "1440x900 on 2560x1600", 96 * 2560, 1440, 512, 3 );
    exact( "1728x1117 on 3456x2234", 192 * 2234, 1117, 384, 1 );
    exact( "6/4", 6, 4, 3, 2 );
    exact( "0/5", 0, 5, 0, 1 );
    exact( "65535/1", 65535, 1, 65535, 1 );
    exact( "1/65535", 1, 65535, 1, 65535 );
    exact( "65535/65534 times 3", 65535 * 3, 65534 * 3, 65535, 65534 );

    for (i = 0; i < sizeof(displays) / sizeof(displays[0]); i++)
        for (j = 0; j < sizeof(dpis) / sizeof(dpis[0]); j++)
        {
            for (w = 320; w <= displays[i][0]; w++, terms++)
                wide += reduced( "width", dpis[j] * displays[i][0], w );
            for (h = 200; h <= displays[i][1]; h++, terms++)
                wide += reduced( "height", dpis[j] * displays[i][1], h );
        }
    printf( "gw2 test ratio: %u of %u mode terms exceed 16 bits in lowest terms\n", wide, terms );
    if (!wide || terms != 188060) return 1;
    if (failed) return 1;
    printf( "gw2 test ratio: passed\n" );
    return 0;
}
