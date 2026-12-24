/*
 * SWTOR on Mac: inline copies and compares for d3dx9's effect setters and shader constants
 *
 * Ported from SWTOR on Mac's d3dx9-fixed-copies.patch and d3dx9-equal-sets.patch. Only effect.c and
 * preshader.c include this file, and not d3dx9_private.h, so no other object of the DLL changes.
 * docs/gw2/adr/0036 has the rest.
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

#ifndef __WINE_SWTOR_D3DX9_H
#define __WINE_SWTOR_D3DX9_H

/* The largest value param_set_data() in effect.c compares with the one held. For a longer one, an
 * array of bone matrices for instance, the compare costs more than the upload it can save. */
#define D3DX_EQUAL_MAX_BYTES 256

/* memcpy. A size known only at run time is a call into ucrtbase, so the common sizes are inline. */
static FORCEINLINE void d3dx_copy(void *dst, const void *src, unsigned int size)
{
    switch (size)
    {
        case 4: __builtin_memcpy(dst, src, 4); return;
        case 8: __builtin_memcpy(dst, src, 8); return;
        case 12: __builtin_memcpy(dst, src, 12); return;
        case 16: __builtin_memcpy(dst, src, 16); return;
        case 32: __builtin_memcpy(dst, src, 32); return;
        case 48: __builtin_memcpy(dst, src, 48); return;
        case 64: __builtin_memcpy(dst, src, 64); return;
        default: __builtin_memcpy(dst, src, size); return;
    }
}

/* The bits a and b differ in, over size bytes, a multiple of 8. */
static FORCEINLINE UINT64 d3dx_diff64(const void *a, const void *b, unsigned int size)
{
    UINT64 x, y, diff = 0;
    unsigned int i;

    for (i = 0; i < size; i += 8)
    {
        __builtin_memcpy(&x, (const char *)a + i, 8);
        __builtin_memcpy(&y, (const char *)b + i, 8);
        diff |= x ^ y;
    }
    return diff;
}

/* !memcmp, with the common sizes inline. XORs, since the compiler turns compares back into a call. */
static FORCEINLINE BOOL d3dx_equal(const void *a, const void *b, unsigned int size)
{
    DWORD x, y;

    switch (size)
    {
        case 4:
            __builtin_memcpy(&x, a, 4);
            __builtin_memcpy(&y, b, 4);
            return x == y;
        case 8: return !d3dx_diff64(a, b, 8);
        case 12:
            __builtin_memcpy(&x, (const char *)a + 8, 4);
            __builtin_memcpy(&y, (const char *)b + 8, 4);
            return x == y && !d3dx_diff64(a, b, 8);
        case 16: return !d3dx_diff64(a, b, 16);
        case 64: return !d3dx_diff64(a, b, 64);
        default: return !memcmp(a, b, size);
    }
}

#endif /* __WINE_SWTOR_D3DX9_H */
