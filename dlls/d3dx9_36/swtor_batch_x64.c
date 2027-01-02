/*
 * The x64 code that calls a program's state manager for d3dx9's effects (swtor_batch.h)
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

#endif
