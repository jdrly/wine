/* gw2: the functions of d3dcompiler.h that effect.c and shader.c call. The fixture has no source effect. */
#ifndef GW2_TEST_D3DCOMPILER_H
#define GW2_TEST_D3DCOMPILER_H

#include "d3dcommon.h"

#define D3DCOMPILER_DLL_A "d3dcompiler_43.dll"
#define D3DCOMPILE_ENABLE_BACKWARDS_COMPATIBILITY 0x1000
#define D3D_DISASM_ENABLE_COLOR_CODE 1

HRESULT WINAPI D3DCompile(const void *data, SIZE_T size, const char *name, const D3D_SHADER_MACRO *defines,
        ID3DInclude *include, const char *entry, const char *target, UINT flags, UINT effect_flags,
        ID3DBlob **code, ID3DBlob **errors);
HRESULT WINAPI D3DPreprocess(const void *data, SIZE_T size, const char *name, const D3D_SHADER_MACRO *defines,
        ID3DInclude *include, ID3DBlob **code, ID3DBlob **errors);
HRESULT WINAPI D3DDisassemble(const void *data, SIZE_T size, UINT flags, const char *comments, ID3DBlob **out);

#endif
