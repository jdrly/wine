/*
 * GW2 on Mac: the Wine entry points of gw2steamclient.so (jdrly/gw2-on-mac#627)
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
#pragma makedep unix
#endif

#include "config.h"

#include <stdarg.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "wine/unixlib.h"

#include "session.h"

static NTSTATUS attach( void *args )
{
    *(const struct steam_shared **)args = &steam_shared;
    return STATUS_SUCCESS;
}

static NTSTATUS detach( void *args )
{
    steam_process_exit();
    return STATUS_SUCCESS;
}

static NTSTATUS call( void *args )
{
    steam_call( args );
    return STATUS_SUCCESS;
}

static NTSTATUS get_ticket( void *args )
{
    steam_get_ticket( args );
    return STATUS_SUCCESS;
}

static NTSTATUS peek_event( void *args )
{
    return steam_peek_event( args ) ? STATUS_SUCCESS : STATUS_NO_MORE_ENTRIES;
}

static NTSTATUS take_event( void *args )
{
    return steam_take_event( args ) ? STATUS_SUCCESS : STATUS_NO_MORE_ENTRIES;
}

static NTSTATUS free_event( void *args )
{
    return steam_free_event( *(const int32_t *)args ) ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

const unixlib_entry_t __wine_unix_call_funcs[] =
{
    attach,
    detach,
    call,
    get_ticket,
    peek_event,
    take_event,
    free_event,
};

C_ASSERT( ARRAYSIZE(__wine_unix_call_funcs) == unix_funcs_count );
