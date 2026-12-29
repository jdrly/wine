/* gw2: the types of d3dcommon.idl that effect.c and shader.c use */
#ifndef GW2_TEST_D3DCOMMON_H
#define GW2_TEST_D3DCOMMON_H

#include <objbase.h>

typedef struct D3D_SHADER_MACRO { const char *Name, *Definition; } D3D_SHADER_MACRO;
typedef struct ID3DInclude ID3DInclude;

#define INTERFACE ID3D10Blob
DECLARE_INTERFACE(ID3D10Blob)
{
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **out);
    STDMETHOD_(ULONG, AddRef)(THIS);
    STDMETHOD_(ULONG, Release)(THIS);
    STDMETHOD_(void *, GetBufferPointer)(THIS);
    STDMETHOD_(SIZE_T, GetBufferSize)(THIS);
};
#undef INTERFACE
typedef ID3D10Blob ID3DBlob;
#define ID3D10Blob_Release(p) (p)->lpVtbl->Release(p)
#define ID3D10Blob_GetBufferPointer(p) (p)->lpVtbl->GetBufferPointer(p)
#define ID3D10Blob_GetBufferSize(p) (p)->lpVtbl->GetBufferSize(p)

#endif
