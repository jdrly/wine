/*
 * The x64 code for d3dx9's effects: batched state manager calls and hot setters (swtor_batch.h)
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

#if 0
#pragma makedep arm64ec_x64
#endif

#include "d3dx9_private.h"
#include "swtor_batch.h"

/* empty in the ARM64 half of the DLL, and on every other architecture */
#ifdef __arm64ec_x64__

_Static_assert(offsetof(struct d3dx_effect, ID3DXEffect_iface) == 0,
        "ID3DXEffect_iface must start struct d3dx_effect");
_Static_assert(offsetof(struct d3dx_parameter, magic_string) == 0,
        "magic_string must start struct d3dx_parameter");
_Static_assert(sizeof(((struct d3dx_parameter *)0)->magic_string) == 4,
        "magic_string must be 4 bytes");
_Static_assert(offsetof(struct d3dx_top_level_parameter, param) == 0,
        "param must start struct d3dx_top_level_parameter");
_Static_assert(sizeof(D3DXVECTOR4) == 16, "D3DXVECTOR4 must be 16 bytes");
_Static_assert(sizeof(D3DXMATRIX) == 64, "D3DXMATRIX must be 64 bytes");
_Static_assert(sizeof(DWORD) == 4 && sizeof(float) == 4 && sizeof(INT) == 4,
        "scalar value types must be 4 bytes");
_Static_assert(sizeof(ULONG64) == 8, "ULONG64 must be 8 bytes");
_Static_assert(_Alignof(struct d3dx_parameter) >= 4
        && (_Alignof(struct d3dx_parameter) & (_Alignof(struct d3dx_parameter) - 1)) == 0,
        "struct d3dx_parameter alignment must be a power of two >= 4");

const struct d3dx_x64_layout d3dx_x64_layout = D3DX_X64_LAYOUT_INIT;

unsigned int CDECL d3dx_run_manager_batch(ID3DXEffectStateManager *manager, const struct manager_batch *batch,
        HRESULT *hr)
{
    unsigned int i;

    for (i = 0; i < batch->count; ++i)
    {
        *hr = call_manager(manager, &batch->calls[i]);
        if (FAILED(*hr) || *batch->counter != batch->version)
            break;
        /* here and not before: a manager can commit the pass again while it sets the shader */
        if (!i)
            *batch->evaluated[0] = *batch->evaluated[1] = batch->version;
    }
    return i;
}

/* Short-circuit bytewise check so a short parameter name never reads past its NUL terminator. */
static FORCEINLINE BOOL is_x64_parameter_handle(D3DXHANDLE handle)
{
    const unsigned char *p = (const unsigned char *)handle;

    return p && !((ULONG_PTR)p & (_Alignof(struct d3dx_parameter) - 1))
            && p[0] == '@' && p[1] == '!' && p[2] == '#' && p[3] == 0xff;
}

static FORCEINLINE void touch_parameter(struct d3dx_top_level_parameter *top)
{
    ULONG64 version = ++top->versions->counter;

    if (top->shared_data)
        top->shared_data->update_version = version;
    else
        top->update_version = version;
}

static FORCEINLINE UINT64 x64_diff64(const void *a, const void *b, unsigned int size)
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

HRESULT WINAPI d3dx_effect_SetMatrix_x64(ID3DXEffect *iface, D3DXHANDLE parameter, const D3DXMATRIX *matrix)
{
    struct d3dx_effect *effect = (struct d3dx_effect *)iface;
    struct d3dx_parameter *param;
    struct d3dx_top_level_parameter *top;
    void *data;

    if (!matrix || !is_x64_parameter_handle(parameter))
        return d3dx_effect_SetMatrix(iface, parameter, matrix);

    param = (struct d3dx_parameter *)parameter;
    if (param->class != D3DXPC_MATRIX_ROWS || param->type != D3DXPT_FLOAT
            || param->rows != 4 || param->columns != 4 || param->element_count
            || param->bytes < sizeof(D3DXMATRIX) || effect->current_parameter_block
            || !(data = param->data) || !(top = param->top_level_param)
            || !top->versions || top->param.class == D3DXPC_OBJECT)
        return d3dx_effect_SetMatrix(iface, parameter, matrix);

    if (!x64_diff64(data, matrix, sizeof(D3DXMATRIX)))
        return D3D_OK;

    __builtin_memcpy(data, matrix, sizeof(D3DXMATRIX));
    touch_parameter(top);
    return D3D_OK;
}

HRESULT WINAPI d3dx_effect_SetVector_x64(ID3DXEffect *iface, D3DXHANDLE parameter, const D3DXVECTOR4 *vector)
{
    struct d3dx_effect *effect = (struct d3dx_effect *)iface;
    struct d3dx_parameter *param;
    struct d3dx_top_level_parameter *top;
    void *data;
    DWORD x, y;

    if (!vector || !is_x64_parameter_handle(parameter))
        return d3dx_effect_SetVector(iface, parameter, vector);

    param = (struct d3dx_parameter *)parameter;
    if (param->type != D3DXPT_FLOAT
            || (param->class != D3DXPC_SCALAR && param->class != D3DXPC_VECTOR)
            || param->element_count || effect->current_parameter_block
            || !(data = param->data) || !(top = param->top_level_param)
            || !top->versions || top->param.class == D3DXPC_OBJECT)
        return d3dx_effect_SetVector(iface, parameter, vector);

    if (effect->scene.scale != 0.0f && (param == effect->scene.target_size
            || param == effect->scene.screen_size || param == effect->scene.shadow_dither))
        return d3dx_effect_SetVector(iface, parameter, vector);

    switch (param->columns)
    {
        case 4:
            if (param->bytes < 16)
                return d3dx_effect_SetVector(iface, parameter, vector);
            if (!x64_diff64(data, vector, 16))
                return D3D_OK;
            __builtin_memcpy(data, vector, 16);
            break;
        case 3:
            if (param->bytes < 12)
                return d3dx_effect_SetVector(iface, parameter, vector);
            __builtin_memcpy(&x, (const char *)data + 8, 4);
            __builtin_memcpy(&y, (const char *)vector + 8, 4);
            if (x == y && !x64_diff64(data, vector, 8))
                return D3D_OK;
            __builtin_memcpy(data, vector, 8);
            __builtin_memcpy((char *)data + 8, (const char *)vector + 8, 4);
            break;
        case 2:
            if (param->bytes < 8)
                return d3dx_effect_SetVector(iface, parameter, vector);
            if (!x64_diff64(data, vector, 8))
                return D3D_OK;
            __builtin_memcpy(data, vector, 8);
            break;
        default:
            return d3dx_effect_SetVector(iface, parameter, vector);
    }

    touch_parameter(top);
    return D3D_OK;
}

HRESULT WINAPI d3dx_effect_SetFloat_x64(ID3DXEffect *iface, D3DXHANDLE parameter, float f)
{
    struct d3dx_effect *effect = (struct d3dx_effect *)iface;
    struct d3dx_parameter *param;
    struct d3dx_top_level_parameter *top;
    void *data;
    DWORD value, cur;

    if (!is_x64_parameter_handle(parameter))
        return d3dx_effect_SetFloat(iface, parameter, f);

    param = (struct d3dx_parameter *)parameter;
    if (param->type != D3DXPT_FLOAT || param->rows != 1 || param->columns != 1
            || param->element_count || param->bytes < sizeof(DWORD)
            || effect->current_parameter_block || !(data = param->data)
            || !(top = param->top_level_param) || !top->versions
            || top->param.class == D3DXPC_OBJECT)
        return d3dx_effect_SetFloat(iface, parameter, f);

    __builtin_memcpy(&value, &f, sizeof(value));
    __builtin_memcpy(&cur, data, sizeof(cur));
    if (value == cur)
        return D3D_OK;

    __builtin_memcpy(data, &value, sizeof(value));
    touch_parameter(top);
    return D3D_OK;
}

HRESULT WINAPI d3dx_effect_SetInt_x64(ID3DXEffect *iface, D3DXHANDLE parameter, INT n)
{
    struct d3dx_effect *effect = (struct d3dx_effect *)iface;
    struct d3dx_parameter *param;
    struct d3dx_top_level_parameter *top;
    void *data;
    DWORD value, cur;

    if (!is_x64_parameter_handle(parameter))
        return d3dx_effect_SetInt(iface, parameter, n);

    param = (struct d3dx_parameter *)parameter;
    if (param->type != D3DXPT_INT || param->rows != 1 || param->columns != 1
            || param->element_count || param->bytes < sizeof(DWORD)
            || effect->current_parameter_block || !(data = param->data)
            || !(top = param->top_level_param) || !top->versions
            || top->param.class == D3DXPC_OBJECT)
        return d3dx_effect_SetInt(iface, parameter, n);

    value = (DWORD)n;
    __builtin_memcpy(&cur, data, sizeof(cur));
    if (value == cur)
        return D3D_OK;

    __builtin_memcpy(data, &value, sizeof(value));
    touch_parameter(top);
    return D3D_OK;
}

#endif
