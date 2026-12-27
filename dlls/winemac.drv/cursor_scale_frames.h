/*
 * Mac driver: a program's own cursors at a larger size, the CoreGraphics side
 *
 * What it does and where it comes from is in cursor_scale.h and docs/gw2/adr/0044. mouse.c includes
 * this once, after its debug channel, and calls it only with CursorScale above 1.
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

#ifndef __WINE_MACDRV_CURSOR_SCALE_FRAMES_H
#define __WINE_MACDRV_CURSOR_SCALE_FRAMES_H

#include "cursor_scale.h"

/* A clear bitmap of premultiplied 0xAARRGGBB pixels, without padding between its rows */
static CGContextRef create_cursor_bitmap(int width, int height)
{
    CGColorSpaceRef colorspace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context;

    if (!colorspace) return NULL;
    context = CGBitmapContextCreate(NULL, width, height, 8, width * 4, colorspace,
                                    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(colorspace);
    return context;
}

static CGImageRef create_scaled_cursor_image(CGImageRef image, int width, int height, int scaled_width, int scaled_height)
{
    CGContextRef source, scaled = create_cursor_bitmap(scaled_width, scaled_height);
    CGImageRef ret = NULL;
    BOOL ok = FALSE;

    if (!scaled) return NULL;
    if (cursor_scale_filter == CURSOR_SCALE_XBR)
    {
        if ((source = create_cursor_bitmap(width, height)))
        {
            CGContextDrawImage(source, CGRectMake(0, 0, width, height), image);
            ok = cursor_scale_xbr(CGBitmapContextGetData(source), width, height,
                                  CGBitmapContextGetData(scaled), scaled_width, scaled_height);
            CGContextRelease(source);
        }
    }
    else
    {
        CGContextSetInterpolationQuality(scaled, cursor_scale_filter == CURSOR_SCALE_NEAREST ?
                                                 kCGInterpolationNone : kCGInterpolationHigh);
        CGContextDrawImage(scaled, CGRectMake(0, 0, scaled_width, scaled_height), image);
        ok = TRUE;
    }
    if (ok) ret = CGBitmapContextCreateImage(scaled);
    CGContextRelease(scaled);
    return ret;
}

/* One of create_color_cursor's frames with its image and hot spot scaled, or NULL */
static CFDictionaryRef create_scaled_cursor_frame(CFDictionaryRef frame)
{
    CGImageRef scaled_image, image = (CGImageRef)CFDictionaryGetValue(frame, CFSTR("image"));
    int width = CGImageGetWidth(image), height = CGImageGetHeight(image), scaled_width, scaled_height;
    CFMutableDictionaryRef scaled_frame = NULL;
    CFDictionaryRef hot_spot_dict;
    CGPoint hot_spot;

    if (!cursor_scale_size(cursor_scale, width, height, &scaled_width, &scaled_height)) return NULL;
    if (!CGPointMakeWithDictionaryRepresentation(CFDictionaryGetValue(frame, CFSTR("hotSpot")), &hot_spot)) return NULL;
    hot_spot = CGPointMake(cursor_scale_hot_spot(hot_spot.x, width, scaled_width),
                           cursor_scale_hot_spot(hot_spot.y, height, scaled_height));

    scaled_image = create_scaled_cursor_image(image, width, height, scaled_width, scaled_height);
    hot_spot_dict = CGPointCreateDictionaryRepresentation(hot_spot);
    if (scaled_image && hot_spot_dict && (scaled_frame = CFDictionaryCreateMutableCopy(NULL, 0, frame)))
    {
        CFDictionarySetValue(scaled_frame, CFSTR("image"), scaled_image);
        CFDictionarySetValue(scaled_frame, CFSTR("hotSpot"), hot_spot_dict);
        TRACE("%dx%d -> %dx%d, hot spot %g,%g\n", width, height, scaled_width, scaled_height, hot_spot.x, hot_spot.y);
    }
    if (hot_spot_dict) CFRelease(hot_spot_dict);
    CGImageRelease(scaled_image);
    return scaled_frame;
}

/***********************************************************************
 *              scale_cursor_frames
 *
 * Take a cursor's frames and return them scaled by CursorScale. When one
 * can't be, the cursor keeps its own.
 */
static CFArrayRef scale_cursor_frames(CFArrayRef frames)
{
    CFIndex i, count = CFArrayGetCount(frames);
    CFMutableArrayRef scaled_frames = CFArrayCreateMutable(NULL, count, &kCFTypeArrayCallBacks);

    if (!scaled_frames) return frames;
    for (i = 0; i < count; i++)
    {
        CFDictionaryRef frame = create_scaled_cursor_frame(CFArrayGetValueAtIndex(frames, i));

        if (!frame)
        {
            WARN("the cursor isn't scaled by %g\n", cursor_scale);
            CFRelease(scaled_frames);
            return frames;
        }
        CFArrayAppendValue(scaled_frames, frame);
        CFRelease(frame);
    }
    CFRelease(frames);
    return scaled_frames;
}

#endif /* __WINE_MACDRV_CURSOR_SCALE_FRAMES_H */
