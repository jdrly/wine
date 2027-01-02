/* gw2: what d3d9.h and d3dx9.h need of COM. Wine's own objbase.h includes headers widl makes in a build. */
#ifndef GW2_TEST_OBJBASE_H
#define GW2_TEST_OBJBASE_H

#include <stdlib.h>
#include <strings.h>
#include <windef.h>
#include <winbase.h>

typedef double DOUBLE;

#define interface struct
#define PURE
#define THIS_ INTERFACE *This,
#define THIS INTERFACE *This
#define STDMETHOD(method) HRESULT (STDMETHODCALLTYPE *method)
#define STDMETHOD_(type, method) type (STDMETHODCALLTYPE *method)
#define DECLARE_INTERFACE(iface) \
    typedef struct iface { const struct iface##Vtbl *lpVtbl; } iface; \
    typedef struct iface##Vtbl iface##Vtbl; \
    struct iface##Vtbl
#define DECLARE_INTERFACE_(iface, base) DECLARE_INTERFACE(iface)
#define DECLARE_INTERFACE_IID_(iface, base, iid) DECLARE_INTERFACE(iface)

#undef INTERFACE
#define INTERFACE IUnknown
DECLARE_INTERFACE(IUnknown)
{
    STDMETHOD(QueryInterface)(THIS_ REFIID riid, void **out);
    STDMETHOD_(ULONG, AddRef)(THIS);
    STDMETHOD_(ULONG, Release)(THIS);
};
#undef INTERFACE
#define IUnknown_AddRef(p) (p)->lpVtbl->AddRef(p)
#define IUnknown_Release(p) (p)->lpVtbl->Release(p)

typedef struct IStream IStream;
extern const GUID IID_IUnknown;

#define stricmp strcasecmp
void *_recalloc(void *mem, size_t count, size_t size);

#endif
