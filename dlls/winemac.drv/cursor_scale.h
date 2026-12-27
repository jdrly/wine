/*
 * Mac driver: a program's own cursors at a larger size
 *
 * Ported from SWTOR on Mac's winemac-cursor-scale.patch (docs/gw2/adr/0044). In Retina mode a Windows
 * pixel is half a point, so a 32x32 cursor is 16x16 points and hard to find on a 4K display. The
 * CursorScale option enlarges the cursors a program draws itself, and CursorScaleFilter says how.
 *
 * This header has the options and the pixels, without a Wine or Cocoa type, so
 * tests/gw2/native/cursor_scale.c builds it into a native test. The CoreGraphics side is in
 * cursor_scale_frames.h.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#ifndef __WINE_MACDRV_CURSOR_SCALE_H
#define __WINE_MACDRV_CURSOR_SCALE_H

#include <math.h>
#include <stdint.h>

#include "gcmouse_scale.h"

#define CURSOR_SCALE_MAX 4.0
#define CURSOR_SCALE_MAX_SIZE 256  /* pixels a side; a cursor that would get larger keeps its size */

enum cursor_scale_filter
{
    CURSOR_SCALE_NEAREST,  /* each pixel a sharp block */
    CURSOR_SCALE_SMOOTH,   /* CoreGraphics' high quality interpolation */
    CURSOR_SCALE_XBR,      /* 2xBR, then Lanczos-3 down to a size between its steps */
};

/* (Declared here and not in macdrv_cocoa.h for the reason in nativefs.h.) CursorScale, 1 unless set, and
   CursorScaleFilter, both read once by setup_options (macdrv_main.c) */
extern double cursor_scale;
extern enum cursor_scale_filter cursor_scale_filter;

/* A registry string as ASCII. False if it has another character or doesn't fit. */
static inline bool cursor_scale_ascii(const unsigned short *str, char *buffer, int size)
{
    int i;

    for (i = 0; i < size; i++)
    {
        if (str[i] >= 0x80) return false;
        if (!(buffer[i] = str[i])) return true;
    }
    return false;
}

/* CursorScale: a decimal number as gcmouse_parse_scale takes it, kept between 1 and CURSOR_SCALE_MAX.
   False, and the factor stays, for anything else. */
static inline bool cursor_scale_parse(const unsigned short *str, double *scale)
{
    char number[32];

    if (!cursor_scale_ascii(str, number, sizeof(number)) || !gcmouse_parse_scale(number, scale)) return false;
    *scale = fmin(fmax(*scale, 1), CURSOR_SCALE_MAX);
    return true;
}

/* CursorScaleFilter: nearest, smooth or xbr. False, and the filter stays, for anything else. */
static inline bool cursor_scale_parse_filter(const unsigned short *str, enum cursor_scale_filter *filter)
{
    char name[16];

    if (!cursor_scale_ascii(str, name, sizeof(name))) return false;
    if (!strcmp(name, "nearest")) *filter = CURSOR_SCALE_NEAREST;
    else if (!strcmp(name, "smooth")) *filter = CURSOR_SCALE_SMOOTH;
    else if (!strcmp(name, "xbr")) *filter = CURSOR_SCALE_XBR;
    else return false;
    return true;
}

/* The size of a scaled cursor. False when it keeps its size. */
static inline bool cursor_scale_size(double scale, size_t w, size_t h, int *scaled_w, int *scaled_h)
{
    if (!(scale > 1) || !w || !h || w > CURSOR_SCALE_MAX_SIZE || h > CURSOR_SCALE_MAX_SIZE) return false;
    *scaled_w = lround(w * scale);
    *scaled_h = lround(h * scale);
    return *scaled_w <= CURSOR_SCALE_MAX_SIZE && *scaled_h <= CURSOR_SCALE_MAX_SIZE;
}

/* The hot spot on one axis: the first pixel of what the hot pixel was scaled to. It goes by the two
   sizes, since a rounded size isn't exactly the factor's. */
static inline int cursor_scale_hot_spot(int hot, int size, int scaled_size)
{
    return hot * scaled_size / size;
}

static inline int cursor_scale_clamp(int value, int size)
{
    return value < 0 ? 0 : value < size ? value : size - 1;
}

/* How far two pixels are apart in Y, U, V and alpha */
static inline void cursor_xbr_diff(uint32_t p, uint32_t q, int diff[4])
{
    int i, yuva[2][4];

    for (i = 0; i < 2; i++)
    {
        uint32_t pixel = i ? q : p;
        int r = (pixel >> 16) & 0xff, g = (pixel >> 8) & 0xff, b = pixel & 0xff;

        yuva[i][0] = (77 * r + 150 * g + 29 * b) >> 8;
        yuva[i][1] = (-43 * r - 85 * g + 128 * b) >> 8;
        yuva[i][2] = (128 * r - 107 * g - 21 * b) >> 8;
        yuva[i][3] = pixel >> 24;
    }
    for (i = 0; i < 4; i++) diff[i] = abs(yuva[0][i] - yuva[1][i]);
}

static inline int cursor_xbr_distance(uint32_t p, uint32_t q)
{
    int diff[4];

    cursor_xbr_diff(p, q, diff);
    return diff[0] + diff[1] + diff[2] + diff[3];
}

/* Whether two pixels count as equal, with hq2x's thresholds */
static inline bool cursor_xbr_equal(uint32_t p, uint32_t q)
{
    int diff[4];

    cursor_xbr_diff(p, q, diff);
    return diff[0] <= 48 && diff[1] <= 7 && diff[2] <= 6 && diff[3] <= 48;
}

/* <dst> moved towards <src> by <weight>/256. Each channel rounds towards <dst>, so no colour gets above
   its alpha when none was before. */
static inline uint32_t cursor_xbr_blend(uint32_t dst, uint32_t src, int weight)
{
    uint32_t ret = 0;
    int shift;

    for (shift = 0; shift < 32; shift += 8)
    {
        int d = (dst >> shift) & 0xff, s = (src >> shift) & 0xff;
        ret |= (uint32_t)(d + (s - d) * weight / 256) << shift;
    }
    return ret;
}

/* 2xBR (Hyllian's xBR level 2) on premultiplied 0xAARRGGBB pixels, <w> x <h> to twice that: smooths an
   edge along its direction and leaves flat areas sharp. Beyond the image its edge pixels repeat. */
static inline void cursor_xbr_2x(const uint32_t *src, int w, int h, uint32_t *dst)
{
    int x, y, sx, sy;

    for (y = 0; y < h; y++)
    for (x = 0; x < w; x++)
    {
        uint32_t out[2][2];

        out[0][0] = out[0][1] = out[1][0] = out[1][1] = src[y * w + x];
        /* each output corner: the bottom right one's rule, mirrored */
        for (sy = -1; sy <= 1; sy += 2)
        for (sx = -1; sx <= 1; sx += 2)
        {
#define P(dx, dy) src[cursor_scale_clamp(y + sy * (dy), h) * w + cursor_scale_clamp(x + sx * (dx), w)]
            uint32_t E = P(0, 0), B = P(0, -1), C = P(1, -1), D = P(-1, 0), F = P(1, 0);
            uint32_t G = P(-1, 1), H = P(0, 1), I = P(1, 1), F4 = P(2, 0), I4 = P(2, 1);
            uint32_t H5 = P(0, 2), I5 = P(1, 2);
#undef P
            int cx = sx > 0, cy = sy > 0, e, i;
            uint32_t *n3 = &out[cy][cx], *n2 = &out[cy][!cx], *n1 = &out[!cy][cx], px;

            if (cursor_xbr_equal(E, H) || cursor_xbr_equal(E, F)) continue;
            e = cursor_xbr_distance(E, C) + cursor_xbr_distance(E, G) + cursor_xbr_distance(I, H5) +
                cursor_xbr_distance(I, F4) + 4 * cursor_xbr_distance(H, F);
            i = cursor_xbr_distance(H, D) + cursor_xbr_distance(H, I5) + cursor_xbr_distance(F, I4) +
                cursor_xbr_distance(F, B) + 4 * cursor_xbr_distance(E, I);
            px = cursor_xbr_distance(E, F) <= cursor_xbr_distance(E, H) ? F : H;
            if (e < i && ((!cursor_xbr_equal(F, B) && !cursor_xbr_equal(H, D)) ||
                          (cursor_xbr_equal(E, I) && !cursor_xbr_equal(F, I4) && !cursor_xbr_equal(H, I5)) ||
                          cursor_xbr_equal(E, G) || cursor_xbr_equal(E, C)))
            {
                int ke = cursor_xbr_distance(F, G), ki = cursor_xbr_distance(H, C);
                bool left = 2 * ke <= ki && !cursor_xbr_equal(E, G) && !cursor_xbr_equal(D, G);
                bool up = ke >= 2 * ki && !cursor_xbr_equal(E, C) && !cursor_xbr_equal(B, C);

                *n3 = cursor_xbr_blend(*n3, px, left && up ? 224 : left || up ? 192 : 128);
                if (left) *n2 = cursor_xbr_blend(*n2, px, 64);
                if (up) *n1 = left ? *n2 : cursor_xbr_blend(*n1, px, 64);
            }
            else if (e <= i)
                *n3 = cursor_xbr_blend(*n3, px, 128);
        }
        dst[2 * y * 2 * w + 2 * x] = out[0][0];
        dst[2 * y * 2 * w + 2 * x + 1] = out[0][1];
        dst[(2 * y + 1) * 2 * w + 2 * x] = out[1][0];
        dst[(2 * y + 1) * 2 * w + 2 * x + 1] = out[1][1];
    }
}

static inline double cursor_lanczos3(double x)
{
    static const double pi = 3.14159265358979323846;

    if (!x) return 1;
    if (fabs(x) >= 3) return 0;
    return 3 * sin(pi * x) * sin(pi * x / 3) / (pi * pi * x * x);
}

/* Resamples <h> rows of <w> pixels, four channels each, to <scaled_w> with Lanczos-3, and writes them as
   columns, so a second pass does the other axis and turns the image back. <out> is zeroed. */
static inline void cursor_lanczos_pass(const double *in, int w, int h, double *out, int scaled_w)
{
    double step = (double)w / scaled_w;
    int i, j, y, k;

    for (i = 0; i < scaled_w; i++, out += h * 4)
    {
        double center = (i + 0.5) * step, total = 0;

        for (j = floor(center - 3 * step); j <= ceil(center + 3 * step); j++)
        {
            double weight = cursor_lanczos3((j + 0.5 - center) / step);
            const double *column = in + cursor_scale_clamp(j, w) * 4;

            total += weight;
            for (y = 0; y < h; y++)
                for (k = 0; k < 4; k++) out[y * 4 + k] += weight * column[y * w * 4 + k];
        }
        for (k = 0; k < h * 4; k++) out[k] /= total;
    }
}

/* Premultiplied 0xAARRGGBB pixels down to a smaller size. Lanczos-3 rings, so each channel is clamped,
   and a colour to its alpha. False if out of memory. */
static inline bool cursor_lanczos_down(const uint32_t *src, int w, int h, uint32_t *dst, int scaled_w, int scaled_h)
{
    double *in = malloc(w * h * 4 * sizeof(*in));
    double *turned = calloc(scaled_w * h * 4, sizeof(*turned));
    double *out = calloc(scaled_w * scaled_h * 4, sizeof(*out));
    bool ok = in && turned && out;
    int i, k;

    if (ok)
    {
        for (i = 0; i < w * h; i++)
            for (k = 0; k < 4; k++) in[i * 4 + k] = (src[i] >> (8 * k)) & 0xff;
        cursor_lanczos_pass(in, w, h, turned, scaled_w);
        cursor_lanczos_pass(turned, h, scaled_w, out, scaled_h);
        for (i = 0; i < scaled_w * scaled_h; i++)
        {
            uint32_t alpha = lround(fmin(fmax(out[i * 4 + 3], 0), 255));

            dst[i] = alpha << 24;
            for (k = 0; k < 3; k++) dst[i] |= (uint32_t)lround(fmin(fmax(out[i * 4 + k], 0), alpha)) << (8 * k);
        }
    }
    free(in);
    free(turned);
    free(out);
    return ok;
}

/* The xbr filter, for a size from cursor_scale_size: 2xBR until the image is at least that large, then
   Lanczos-3 down to it. False if out of memory. */
static inline bool cursor_scale_xbr(const uint32_t *src, int w, int h, uint32_t *dst, int scaled_w, int scaled_h)
{
    uint32_t *pixels = NULL;
    bool ok = true;

    while (w < scaled_w || h < scaled_h)
    {
        uint32_t *larger = malloc(4 * w * h * sizeof(*larger));

        if (larger) cursor_xbr_2x(src, w, h, larger);
        free(pixels);
        if (!larger) return false;
        src = pixels = larger;
        w *= 2;
        h *= 2;
    }
    if (w == scaled_w && h == scaled_h) memcpy(dst, src, w * h * sizeof(*dst));
    else ok = cursor_lanczos_down(src, w, h, dst, scaled_w, scaled_h);
    free(pixels);
    return ok;
}

#endif /* __WINE_MACDRV_CURSOR_SCALE_H */
