/*
 * A shader with its constants and samplers in one batch for d3dx9's effects (swtor_batch.h)
 *
 * The state manager gets the calls d3dx9_apply_state() would have made, in the same order and with the
 * same arguments, also when one fails or when the manager uses the effect from a call. All this looks at
 * is whether the manager is x64 code.
 *
 * Only effect.c includes this file.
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

#ifndef __WINE_SWTOR_MANAGER_H
#define __WINE_SWTOR_MANAGER_H

#include "swtor_batch.h"

#ifdef SWTOR_MANAGER_BATCH

/* one state of a shader's samplers, with the place of its value */
struct sampler_call
{
    const void *data;
    unsigned int unit, op;
    BOOL texture;
};

/* the calls of a shader with simple samplers, in d3dx_set_shader_constants()'s order */
static BOOL get_sampler_calls(struct d3dx_param_eval *peval)
{
    const struct d3dx_const_tab *tab = &peval->shader_inputs;
    struct sampler_call *call = NULL;
    unsigned int i, j, k, count;

    if (peval->sampler_calls)
        return TRUE;
    if (!has_simple_samplers(peval))
        return FALSE;
    for (;;)
    {
        count = 0;
        for (i = 0; i < tab->input_count; ++i)
        {
            const struct d3dx_parameter *param = tab->inputs_param[i];

            if (!param || param->class != D3DXPC_OBJECT || !is_param_type_sampler(param->type))
                continue;
            for (j = 0; j < tab->inputs[i].RegisterCount; ++j)
            {
                const struct d3dx_sampler *sampler = param->element_count ? param->members[j].data : param->data;

                for (k = 0; k < sampler->state_count; ++k, ++count)
                {
                    const struct d3dx_state *state = &sampler->states[k];

                    if (!call)
                        continue;
                    call[count].data = state->type == ST_PARAMETER ? state->referenced_param->data : state->parameter.data;
                    call[count].unit = tab->inputs[i].RegisterIndex + j
                            + (peval->param_type == D3DXPT_VERTEXSHADER ? D3DVERTEXTEXTURESAMPLER0 : 0);
                    call[count].op = state_table[state->operation].op;
                    call[count].texture = state_table[state->operation].class == SC_TEXTURE;
                }
            }
        }
        if (call)
            break;
        /* one more, since NULL is a list that isn't made yet */
        if (!(call = calloc(count + 1, sizeof(*call))))
            return FALSE;
    }
    peval->sampler_calls = call;
    peval->sampler_call_count = count;
    return TRUE;
}

static void prepare_sampler_call(const struct sampler_call *sampler, struct manager_call *call)
{
    call->args[0] = sampler->unit;
    if (sampler->texture)
    {
        call->method = offsetof(ID3DXEffectStateManagerVtbl, SetTexture);
        call->args[1] = (ULONG_PTR)*(IDirect3DBaseTexture9 **)sampler->data;
        call->args[2] = 0;
        return;
    }
    call->method = offsetof(ID3DXEffectStateManagerVtbl, SetSamplerState);
    call->args[1] = sampler->op;
    call->args[2] = *(DWORD *)sampler->data;
}

/* What is left after call number done of a batch stopped it with the result hr, as
 * d3dx_set_shader_constants() has it: a failed constant keeps the samplers from being set, and otherwise
 * the last failure is the result. manager is the one the constants began with. */
static HRESULT finish_batch(struct d3dx_effect *effect, ID3DXEffectStateManager *manager,
        const struct d3dx_param_eval *peval, const struct manager_batch *batch, unsigned int done, HRESULT hr)
{
    unsigned int i, samplers = batch->count - peval->sampler_call_count;
    HRESULT ret = FAILED(hr) ? hr : D3D_OK;

    for (i = done + 1; i < samplers; ++i)
        if (FAILED(hr = call_manager(manager, &batch->calls[i])))
            ret = hr;
    if (done < samplers && FAILED(ret))
        return ret;
    for (; i < batch->count; ++i)
    {
        const struct sampler_call *sampler = &peval->sampler_calls[i - samplers];

        if (sampler->texture)
            hr = SET_D3D_STATE(effect, SetTexture, sampler->unit, *(IDirect3DBaseTexture9 **)sampler->data);
        else
            hr = SET_D3D_STATE(effect, SetSamplerState, sampler->unit, sampler->op, *(DWORD *)sampler->data);
        if (FAILED(hr))
            ret = hr;
    }
    return ret;
}

/* Sets a shader, all of its constants and its samplers. FALSE when it takes d3dx9_apply_state()'s own way,
 * and then nothing has happened. */
static BOOL set_shader_batched(struct d3dx_effect *effect, struct d3dx_pass *pass, struct d3dx_parameter *param,
        void *shader, BOOL vs, HRESULT *ret)
{
    ID3DXEffectStateManager *manager = effect->manager;
    struct d3dx_param_eval *peval = param->param_eval;
    struct manager_batch batch;
    unsigned int i, done;
    HRESULT hr = D3D_OK;

    if (!manager || !effect->manager_x64 || !shader || !peval
            || peval->param_type != (vs ? D3DXPT_VERTEXSHADER : D3DXPT_PIXELSHADER)
            || !get_sampler_calls(peval))
        return FALSE;

    batch.calls[0].method = vs ? offsetof(ID3DXEffectStateManagerVtbl, SetVertexShader)
            : offsetof(ID3DXEffectStateManagerVtbl, SetPixelShader);
    batch.calls[0].args[0] = (ULONG_PTR)shader;
    batch.calls[0].args[1] = batch.calls[0].args[2] = 0;
    batch.count = 1;
    if (!d3dx_param_eval_prepare_batch(peval, &batch))
        return FALSE;
    for (i = 0; i < peval->sampler_call_count; ++i)
        prepare_sampler_call(&peval->sampler_calls[i], &batch.calls[batch.count++]);

    peval->uploading = TRUE;
    done = d3dx_run_manager_batch(manager, &batch, &hr);
    if (done == batch.count)
        *ret = D3D_OK;
    else if (done)
        *ret = finish_batch(effect, manager, peval, &batch, done, hr);
    else if (SUCCEEDED(hr))
        /* the constants were evaluated before SetVertexShader() or SetPixelShader() changed something */
        *ret = d3dx_set_shader_constants(effect, pass, param, vs, TRUE);
    else
    {
        ERR("Could not set %s shader, hr %#lx.\n", vs ? "vertex" : "pixel", hr);
        *ret = hr;
    }
    peval->uploading = FALSE;
    return TRUE;
}

static void state_manager_changed(struct d3dx_effect *effect)
{
    effect->manager_x64 = effect->manager && !RtlIsEcCode((ULONG_PTR)effect->manager->lpVtbl->SetTexture);
    /* a batch of the old one stops */
    next_effect_update_version(effect);
}

#else

static inline BOOL set_shader_batched(struct d3dx_effect *effect, struct d3dx_pass *pass, struct d3dx_parameter *param,
        void *shader, BOOL vs, HRESULT *ret)
{
    return FALSE;
}

static inline void state_manager_changed(struct d3dx_effect *effect)
{
}

#endif /* SWTOR_MANAGER_BATCH */

#ifdef SWTOR_X64_SETTERS

_Static_assert(offsetof(struct d3dx_effect, ID3DXEffect_iface) == 0,
        "ID3DXEffect_iface must start struct d3dx_effect");
_Static_assert(offsetof(struct d3dx_parameter, magic_string) == 0,
        "magic_string must start struct d3dx_parameter");
_Static_assert(sizeof(((struct d3dx_parameter *)0)->magic_string) == 4,
        "magic_string must be 4 bytes");
_Static_assert(offsetof(struct d3dx_top_level_parameter, param) == 0,
        "param must start struct d3dx_top_level_parameter");

static BOOL d3dx_x64_layout_matches(void)
{
    static const struct d3dx_x64_layout expected = D3DX_X64_LAYOUT_INIT;

    return !memcmp(&d3dx_x64_layout, &expected, sizeof(expected));
}

static struct ID3DXEffectVtbl swtor_x64_effect_vtbl;

static BOOL WINAPI swtor_init_effect_vtbl(INIT_ONCE *once, void *param, void **context)
{
    swtor_x64_effect_vtbl = *(const struct ID3DXEffectVtbl *)param;
    if (d3dx_x64_layout_matches())
    {
        swtor_x64_effect_vtbl.SetInt = d3dx_effect_SetInt_x64;
        swtor_x64_effect_vtbl.SetFloat = d3dx_effect_SetFloat_x64;
        swtor_x64_effect_vtbl.SetVector = d3dx_effect_SetVector_x64;
        swtor_x64_effect_vtbl.SetMatrix = d3dx_effect_SetMatrix_x64;
    }
    return TRUE;
}

static inline const struct ID3DXEffectVtbl *swtor_effect_vtbl(const struct ID3DXEffectVtbl *base)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;

    InitOnceExecuteOnce(&once, swtor_init_effect_vtbl, (void *)base, NULL);
    return &swtor_x64_effect_vtbl;
}

#else

static inline const struct ID3DXEffectVtbl *swtor_effect_vtbl(const struct ID3DXEffectVtbl *base)
{
    return base;
}

#endif /* SWTOR_X64_SETTERS */

#endif /* __WINE_SWTOR_MANAGER_H */
