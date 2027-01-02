/*
 * Several calls of a state manager in one transition to x64 code
 *
 * A program's ID3DXEffectStateManager is x64 code, and each of its methods called from ARM64EC code
 * goes through the emulator and back. A batch lists the calls that set a shader with its constants and
 * samplers, and x64 code in this DLL (swtor_batch_x64.c) makes them. swtor_manager.h prepares it.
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

#ifndef __WINE_SWTOR_BATCH_H
#define __WINE_SWTOR_BATCH_H

/* Only d3dx9_43's Makefile.in has the x64 code. tests/gw2/d3dx9_eval defines these for Linux. */
#if defined(__arm64ec__) && D3DX_SDK_VERSION == 43
#define SWTOR_MANAGER_BATCH
#define SWTOR_X64_SETTERS
#endif

#ifdef SWTOR_X64_SETTERS
#define SWTOR_SETTER_LINKAGE
#else
#define SWTOR_SETTER_LINKAGE static
#endif

/* Sizes and field offsets the x64 setters read, filled with sizeof/offsetof on each side so a layout
 * mismatch between the ARM64EC and x64 compiles falls back to the ARM64EC vtable instead of corrupting
 * memory. */
struct d3dx_x64_layout
{
    SIZE_T effect_size;
    SIZE_T effect_current_parameter_block;
    SIZE_T effect_scene;
    SIZE_T scene_scale;
    SIZE_T scene_target_size;
    SIZE_T scene_screen_size;
    SIZE_T scene_shadow_dither;
    SIZE_T param_size;
    SIZE_T param_magic_string;
    SIZE_T param_top_level_param;
    SIZE_T param_data;
    SIZE_T param_class;
    SIZE_T param_type;
    SIZE_T param_rows;
    SIZE_T param_columns;
    SIZE_T param_element_count;
    SIZE_T param_bytes;
    SIZE_T top_size;
    SIZE_T top_param;
    SIZE_T top_update_version;
    SIZE_T top_versions;
    SIZE_T top_shared_data;
    SIZE_T versions_counter;
    SIZE_T shared_update_version;
};

#define D3DX_X64_LAYOUT_INIT \
    { \
        sizeof(struct d3dx_effect), \
        offsetof(struct d3dx_effect, current_parameter_block), \
        offsetof(struct d3dx_effect, scene), \
        offsetof(struct d3dx_scene, scale), \
        offsetof(struct d3dx_scene, target_size), \
        offsetof(struct d3dx_scene, screen_size), \
        offsetof(struct d3dx_scene, shadow_dither), \
        sizeof(struct d3dx_parameter), \
        offsetof(struct d3dx_parameter, magic_string), \
        offsetof(struct d3dx_parameter, top_level_param), \
        offsetof(struct d3dx_parameter, data), \
        offsetof(struct d3dx_parameter, class), \
        offsetof(struct d3dx_parameter, type), \
        offsetof(struct d3dx_parameter, rows), \
        offsetof(struct d3dx_parameter, columns), \
        offsetof(struct d3dx_parameter, element_count), \
        offsetof(struct d3dx_parameter, bytes), \
        sizeof(struct d3dx_top_level_parameter), \
        offsetof(struct d3dx_top_level_parameter, param), \
        offsetof(struct d3dx_top_level_parameter, update_version), \
        offsetof(struct d3dx_top_level_parameter, versions), \
        offsetof(struct d3dx_top_level_parameter, shared_data), \
        offsetof(struct d3dx_versions, counter), \
        offsetof(struct d3dx_shared_data, update_version), \
    }

#if defined(SWTOR_X64_SETTERS) || defined(__arm64ec_x64__)
extern const struct d3dx_x64_layout d3dx_x64_layout;

HRESULT WINAPI d3dx_effect_SetInt(ID3DXEffect *iface, D3DXHANDLE parameter, INT n);
HRESULT WINAPI d3dx_effect_SetFloat(ID3DXEffect *iface, D3DXHANDLE parameter, float f);
HRESULT WINAPI d3dx_effect_SetVector(ID3DXEffect *iface, D3DXHANDLE parameter, const D3DXVECTOR4 *vector);
HRESULT WINAPI d3dx_effect_SetMatrix(ID3DXEffect *iface, D3DXHANDLE parameter, const D3DXMATRIX *matrix);

HRESULT WINAPI d3dx_effect_SetInt_x64(ID3DXEffect *iface, D3DXHANDLE parameter, INT n);
HRESULT WINAPI d3dx_effect_SetFloat_x64(ID3DXEffect *iface, D3DXHANDLE parameter, float f);
HRESULT WINAPI d3dx_effect_SetVector_x64(ID3DXEffect *iface, D3DXHANDLE parameter, const D3DXVECTOR4 *vector);
HRESULT WINAPI d3dx_effect_SetMatrix_x64(ID3DXEffect *iface, D3DXHANDLE parameter, const D3DXMATRIX *matrix);
#endif

#ifndef BATCH_MAX_CALLS /* the test has a lower one */
#define BATCH_MAX_CALLS 64
#endif

/* The methods in a batch have up to three arguments, all integers or pointers. Each goes in a register of
 * its own, so one signature fits them all, and a method doesn't look at those it doesn't have. */
struct manager_call
{
    SIZE_T method; /* its offset in ID3DXEffectStateManagerVtbl */
    ULONG64 args[3];
};

struct manager_batch
{
    const ULONG64 *counter;     /* the effect's, or its pool's */
    ULONG64 version;            /* its value when the constants were evaluated */
    ULONG64 *evaluated[2];      /* where that is written down, once the shader is set */
    unsigned int count;
    struct manager_call calls[BATCH_MAX_CALLS]; /* the first one sets the shader */
};

static FORCEINLINE HRESULT call_manager(ID3DXEffectStateManager *manager, const struct manager_call *call)
{
    typedef HRESULT (WINAPI *method)(ID3DXEffectStateManager *, ULONG64, ULONG64, ULONG64);

    return (*(const method *)((const char *)manager->lpVtbl + call->method))(manager,
            call->args[0], call->args[1], call->args[2]);
}

/* Makes the calls in order. Returns the index of the first one that failed, or that changed a parameter
 * or the state manager, with its result in hr. The caller has to make the rest. Otherwise returns count. */
unsigned int CDECL d3dx_run_manager_batch(ID3DXEffectStateManager *manager, const struct manager_batch *batch,
        HRESULT *hr);

/* Evaluates a shader's constants and adds the calls that set all of them. FALSE when the batch can't have
 * them, and then nothing has changed for d3dx_param_eval_set_shader_constants(). */
BOOL d3dx_param_eval_prepare_batch(struct d3dx_param_eval *peval, struct manager_batch *batch);

#endif /* __WINE_SWTOR_BATCH_H */
