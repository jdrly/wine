/*
 * SWTOR on Mac: inline copies and compares for d3dx9's effect setters and shader constants, and the
 * scene's size for effects under D9MT_SCENE_SCALE
 *
 * Ported from SWTOR on Mac's d3dx9-fixed-copies.patch, d3dx9-equal-sets.patch and
 * d3dx9-scene-scale.patch. Only effect.c and preshader.c include this file, and not
 * d3dx9_private.h, so no other object of the DLL changes.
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

/* The scene scale. With D9MT_SCENE_SCALE d9mt draws the scene into targets smaller than the
 * backbuffer, and the game goes on setting the backbuffer's size. An effect's preshader computes
 * from those values, so d3dx9 is the last place that knows them by name. */
struct d3dx_scene
{
    float scale; /* 0 when off */
    const struct d3dx_parameter *target_size, *screen_size, *shadow_dither;
    LONG generation; /* of d3dx_scene_generation() when I last asked for the backbuffer, or 0 */
    UINT width, height; /* the backbuffer's */
    UINT scaled_width, scaled_height; /* the scene's, 0 when d9mt doesn't scale it */
};

/* Changes when a backbuffer may have. No effect trusts the size it kept from before that. */
static inline LONG *d3dx_scene_generation(void)
{
    static LONG generation = 1;
    return &generation;
}

/* getenv and strtof as in d9mt's parseSceneScale(). The engine's d3dx9_43.dll doesn't import strtof,
 * and pe.zsh holds mine to its imports. */
static inline BOOL WINAPI d3dx_scene_read_scale(INIT_ONCE *once, void *scale, void **context)
{
    float (__cdecl *p_strtof)(const char *, char **);
    const char *value = getenv("D9MT_SCENE_SCALE");
    char *end;
    float f;

    if (!value || !(p_strtof = (void *)GetProcAddress(GetModuleHandleW(L"ucrtbase.dll"), "strtof")))
        return TRUE;
    f = p_strtof(value, &end);
    if (!*end && f >= 0.5f && f <= 0.9f)
        *(float *)scale = f;
    return TRUE;
}

static inline const struct d3dx_parameter *d3dx_scene_parameter(struct d3dx_parameters_store *params,
        const char *name)
{
    const struct d3dx_parameter *param = get_parameter_by_name(params, NULL, name);

    if (param && param->class == D3DXPC_VECTOR && param->type == D3DXPT_FLOAT && !param->element_count
            && param->bytes == sizeof(D3DXVECTOR4))
        return param;
    return NULL;
}

/* for a new effect, once its parameters are read */
static inline void d3dx_scene_init(struct d3dx_scene *scene, struct d3dx_parameters_store *params)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    static float scale;

    InitOnceExecuteOnce(&once, d3dx_scene_read_scale, &scale, NULL);
    if (!(scene->scale = scale))
        return;
    scene->target_size = d3dx_scene_parameter(params, "renderTargetSize");
    scene->screen_size = d3dx_scene_parameter(params, "screenSize");
    scene->shadow_dither = d3dx_scene_parameter(params, "shadowDitherCinematicMutiplier");
    InterlockedIncrement(d3dx_scene_generation());
}

static inline UINT d3dx_scene_even(UINT n, float scale)
{
    UINT rounded = 2 * (UINT)((double)n * scale / 2 + 0.5), min_even = 2 * ((n + 3) / 4);

    return max(rounded, min_even);
}

/* d9mt's computeSceneScaleDims(), driver/mtl/mtl_metalfx.h. The two have to give the same size. */
static inline void d3dx_scene_scale_size(struct d3dx_scene *scene)
{
    UINT w = scene->width, h = scene->height, gcd = w, b = h, rw, rh, factor, pairs;

    scene->scaled_width = scene->scaled_height = 0;
    if (w < 1280 || h < 720)
        return;
    while (b)
    {
        UINT remainder = gcd % b;
        gcd = b;
        b = remainder;
    }
    rw = w / gcd;
    rh = h / gcd;
    if (rw <= 64 && rh <= 64)
    {
        pairs = max((319 + rw) / rw, (179 + rh) / rh);
        factor = d3dx_scene_even(gcd, scene->scale);
        factor = max(2 * pairs, factor);
        scene->scaled_width = rw * factor;
        scene->scaled_height = rh * factor;
        return;
    }
    w = d3dx_scene_even(w, scene->scale);
    h = d3dx_scene_even(h, scene->scale);
    scene->scaled_width = min(max(w, 640), scene->width - 2);
    scene->scaled_height = min(max(h, 360), scene->height - 2);
}

static inline BOOL d3dx_scene_read_backbuffer(struct d3dx_scene *scene, IDirect3DDevice9 *device)
{
    LONG generation = ReadAcquire(d3dx_scene_generation());
    IDirect3DSurface9 *backbuffer;
    D3DSURFACE_DESC desc;
    HRESULT hr;

    scene->generation = 0;
    if (FAILED(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer)))
        return FALSE;
    hr = IDirect3DSurface9_GetDesc(backbuffer, &desc);
    IDirect3DSurface9_Release(backbuffer);
    if (FAILED(hr))
        return FALSE;

    scene->width = desc.Width;
    scene->height = desc.Height;
    d3dx_scene_scale_size(scene);
    /* d9mt doesn't scale a multisampled scene */
    if (desc.MultiSampleType != D3DMULTISAMPLE_NONE)
        scene->scaled_width = scene->scaled_height = 0;
    scene->generation = generation;
    return TRUE;
}

/* What to store for the four floats in data: *value with the scene's values when param is one of the
 * three parameters and d9mt scales the scene, data itself otherwise. */
static inline const void *d3dx_scene_value(struct d3dx_scene *scene, IDirect3DDevice9 *device,
        const struct d3dx_parameter *param, const void *data, D3DXVECTOR4 *value)
{
    BOOL dither = param == scene->shadow_dither;

    if (!dither && param != scene->target_size && param != scene->screen_size)
        return data;
    __builtin_memcpy(value, data, sizeof(*value));
    /* shadow maps and the like, without a call into the device */
    if (!dither && !(value->x >= 1280.0f && value->y >= 720.0f))
        return data;

    /* a size that isn't the backbuffer's may be a new backbuffer's */
    if ((scene->generation != ReadAcquire(d3dx_scene_generation())
            || (!dither && (value->x != scene->width || value->y != scene->height)))
            && !d3dx_scene_read_backbuffer(scene, device))
        return data;
    if (!scene->scaled_width)
        return data;

    if (dither)
    {
        /* no jitter and a narrower filter: upscaling would sharpen the dither into a checkerboard */
        value->x = 0.0f;
        value->y *= 0.85f / 1.5f;
        value->z = 0.0f;
        value->w *= 0.85f / 1.5f;
        return value;
    }
    if (value->x != scene->width || value->y != scene->height)
        return data;
    /* z and w are a texel's size, or half of it */
    value->z = value->z * value->x / scene->scaled_width;
    value->w = value->w * value->y / scene->scaled_height;
    value->x = scene->scaled_width;
    value->y = scene->scaled_height;
    return value;
}

#endif /* __WINE_SWTOR_D3DX9_H */
