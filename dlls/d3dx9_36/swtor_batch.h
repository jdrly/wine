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

/* Only d3dx9_43's Makefile.in has the x64 code. tests/gw2/d3dx9_eval defines this for Linux. */
#if defined(__arm64ec__) && D3DX_SDK_VERSION == 43
#define SWTOR_MANAGER_BATCH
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
