/* gw2 (docs/gw2/adr/0036): what an ID3DXEffect of d3dx9_43.dll uploads for the values a program
 * sets, for SWTOR on Mac. Nothing is drawn: the device is a stub, and an ID3DXEffectStateManager
 * records the vertex shader constants. The effect is a binary one this program puts together, one
 * pass with a vertex shader, a parameter for each size d3dx_copy() and d3dx_equal() treat on their
 * own, one of 256 and one of 272 bytes, and four that reach their registers through a preshader, three
 * of them those the scene scale changes.
 *
 * The checks, in order, each on the registers uploaded and the bytes in them:
 * 1. BeginPass uploads every constant, and CommitChanges without a set none.
 * 2. After a change of any byte of a parameter, CommitChanges uploads that parameter and no other.
 * 3. The array of 272 bytes, over the limit of the compare, is uploaded when set to the value it
 *    holds.
 * 4. A parameter block changes nothing while it is recorded. Applied, it sets what was recorded, also
 *    a value the parameter held at the time.
 * 5. The next BeginPass uploads everything again.
 * 6. renderTargetSize, screenSize and shadowDitherCinematicMutiplier, set with 40 sizes of the
 *    backbuffer, arrive as set. With D9MT_SCENE_SCALE=0.6666667 in the environment they arrive as d9mt
 *    draws the scene, and as set for a multisampled backbuffer, for a target of another size and from a
 *    parameter block. An effect asks for the backbuffer once for each.
 * 7. After setting a parameter of up to 256 bytes to the value it holds, CommitChanges uploads nothing.
 * 8. On ARM64EC (where kernel32 exports RtlIsEcCode), SetInt, SetFloat, SetVector and SetMatrix live in
 *    x64 code, and edge cases (NULL handle, NULL value on wrong class, -0.0f vs +0.0f) behave cleanly.
 *
 * With GW2_D3DX9_FUZZ=<seeds>:<ops> (24:12000 = 288,000 ops), runs a deterministic differential fuzz
 * across all four hot setters, getters, parameter blocks, clones, shared pools, annotations, arrays,
 * structs, partial matrices and preshaders, printing one FNV-1a digest per seed so d3dx9.zsh can
 * compare my d3dx9_43.dll byte-for-byte against the engine's own.
 *
 * Prints "gw2 test d3dx9_effect: passed" and exits 0, or names what failed and exits 1. The engine's
 * d3dx9_43.dll passes 1 to 6 without the variable and fails at 7, with "SetBool of the value held uploaded 1 registers". */
#define COBJMACROS
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <d3dx9.h>

#define FAIL(...) do { \
        printf( "gw2 test d3dx9_effect: failed: " ); \
        printf( __VA_ARGS__ ); \
        printf( "\n" ); \
        exit( 1 ); \
    } while (0)

#define CHECK(call) do { \
        HRESULT hr_ = (call); \
        if (hr_ != D3D_OK) FAIL( "%s returned 0x%08lx", #call, hr_ ); \
    } while (0)

enum { FLAG, SCALE, PAIR, TRIPLE, QUAD, ROWS, MATRIX, EDGE, BONES, SOURCE, TARGET, SCREEN, DITHER, PARAMS };

#define ALL ((1u << PARAMS) - 1)
/* the preshader's inputs. It writes all of its registers again when one of them is newer */
#define PRESHADER (ALL & ~((1u << SOURCE) - 1))
#define REGISTERS 49

static const struct
{
    const char *name, *setter;
    D3DXPARAMETER_CLASS class;
    D3DXPARAMETER_TYPE type;
    UINT rows, columns, elements, reg, reg_count;
}
params[PARAMS] =
{
    [FLAG]   = { "flag",   "SetBool",        D3DXPC_SCALAR,      D3DXPT_BOOL,  1, 1, 0,  0,  1 },
    [SCALE]  = { "scale",  "SetValue",       D3DXPC_SCALAR,      D3DXPT_FLOAT, 1, 1, 0,  1,  1 },
    [PAIR]   = { "pair",   "SetFloatArray",  D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 2, 0,  2,  1 },
    [TRIPLE] = { "triple", "SetValue",       D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 3, 0,  3,  1 },
    [QUAD]   = { "quad",   "SetVector",      D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 4, 0,  4,  1 },
    [ROWS]   = { "rows",   "SetVectorArray", D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 4, 3,  5,  3 },
    [MATRIX] = { "world",  "SetMatrix",      D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 4, 4, 0,  8,  4 },
    [EDGE]   = { "edge",   "SetVectorArray", D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 4, 16, 12, 16 },
    [BONES]  = { "bones",  "SetVectorArray", D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 4, 17, 28, 17 },
    /* the preshader's inputs. It moves them to c45 to c48 */
    [SOURCE] = { "source", "SetVector",      D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 4, 0,  45, 1 },
    [TARGET] = { "renderTargetSize", "SetVector", D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 4, 0,  46, 1 },
    [SCREEN] = { "screenSize", "SetValue",   D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 4, 0,  47, 1 },
    [DITHER] = { "shadowDitherCinematicMutiplier", "SetVector",
                                             D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 4, 0,  48, 1 },
};

static UINT param_bytes( UINT i )
{
    return params[i].rows * params[i].columns * max( params[i].elements, 1 ) * sizeof(DWORD);
}

/* the effect, in the format d3dx_parse_effect() in dlls/d3dx9_36/effect.c reads */

struct buffer
{
    DWORD data[1024];
    UINT count;
};

static UINT put( struct buffer *b, DWORD value )
{
    if (b->count == ARRAYSIZE(b->data)) FAIL( "the effect is longer than its buffer" );
    b->data[b->count] = value;
    return b->count++ * sizeof(DWORD);
}

static UINT put_string( struct buffer *b, const char *string )
{
    UINT i, start = b->count * sizeof(DWORD), size = strlen( string ) + 1;

    for (i = 0; i < size; i += sizeof(DWORD))
    {
        DWORD value = 0;
        memcpy( &value, string + i, min( sizeof(value), size - i ) );
        put( b, value );
    }
    return start;
}

static void put_buffer( struct buffer *b, const struct buffer *from )
{
    UINT i;

    for (i = 0; i < from->count; i++) put( b, from->data[i] );
}

/* a shader comment: its length, a four-character code and its content */
static void put_comment( struct buffer *b, DWORD fourcc, const struct buffer *content )
{
    put( b, (content->count + 1) << 16 | 0xfffe );
    put( b, fourcc );
    put_buffer( b, content );
}

/* the constant table of parameters first to last, a register each from reg on when it isn't ~0u */
static void put_constant_table( struct buffer *b, DWORD version, UINT first, UINT last, UINT reg )
{
    UINT i, count = last - first + 1, info = 7, type = info + 5 * count;
    struct buffer ctab = { { 0 }, type + 4 * count };

    ctab.data[0] = 7 * sizeof(DWORD);
    ctab.data[2] = version;
    ctab.data[3] = count;
    ctab.data[4] = info * sizeof(DWORD);
    for (i = first; i <= last; i++, info += 5, type += 4)
    {
        ctab.data[info] = put_string( &ctab, params[i].name );
        ctab.data[info + 1] = MAKELONG( D3DXRS_FLOAT4, reg == ~0u ? params[i].reg : reg + i - first );
        ctab.data[info + 2] = params[i].reg_count;
        ctab.data[info + 3] = type * sizeof(DWORD);
        ctab.data[type] = MAKELONG( params[i].class, params[i].type );
        ctab.data[type + 1] = MAKELONG( params[i].rows, params[i].columns );
        ctab.data[type + 2] = max( params[i].elements, 1 );
    }
    put_comment( b, MAKEFOURCC( 'C', 'T', 'A', 'B' ), &ctab );
}

static void put_shader( struct buffer *b )
{
    static const DWORD version = D3DVS_VERSION( 3, 0 ), preshader_version = 0x46580201; /* "FX", 2.1 */
    static const struct buffer no_literals = { { 0 }, 1 };
    struct buffer preshader = { { 0 } }, code = { { 0 } };
    UINT i;

    put( &code, PARAMS - SOURCE ); /* instructions, each mov oc<reg>, c<i - SOURCE> */
    for (i = SOURCE; i < PARAMS; i++)
    {
        put( &code, 0x10000004 );
        put( &code, 1 );
        put( &code, 0 );
        put( &code, 2 );
        put( &code, (i - SOURCE) * 4 );
        put( &code, 0 );
        put( &code, 4 );
        put( &code, params[i].reg * 4 );
    }
    put( &preshader, preshader_version );
    put_constant_table( &preshader, preshader_version, SOURCE, DITHER, 0 );
    put_comment( &preshader, MAKEFOURCC( 'C', 'L', 'I', 'T' ), &no_literals );
    put_comment( &preshader, MAKEFOURCC( 'F', 'X', 'L', 'C' ), &code );

    put( b, version );
    put_comment( b, MAKEFOURCC( 'P', 'R', 'E', 'S' ), &preshader );
    put_constant_table( b, version, FLAG, BONES, ~0u );
    put( b, D3DSIO_END );
}

static void put_effect( struct buffer *b )
{
    static const UINT vertex_shader_state = 0x92; /* its index in effect.c's state_table */
    UINT i, zeros, type, object, names[PARAMS], types[PARAMS];
    struct buffer body = { { 0 } }, shader = { { 0 } };

    /* offsets count from the start of body. The one at 0 is an empty name */
    zeros = put( &body, 0 );
    for (i = 0; i < param_bytes( BONES ); i += sizeof(DWORD)) put( &body, 0 );
    for (i = 0; i < PARAMS; i++)
    {
        names[i] = put( &body, strlen( params[i].name ) + 1 );
        put_string( &body, params[i].name );
    }
    for (i = 0; i < PARAMS; i++)
    {
        BOOL vector = params[i].class == D3DXPC_VECTOR;

        types[i] = put( &body, params[i].type );
        put( &body, params[i].class );
        put( &body, names[i] );
        put( &body, zeros );
        put( &body, params[i].elements );
        put( &body, vector ? params[i].columns : params[i].rows );
        put( &body, vector ? params[i].rows : params[i].columns );
    }
    type = put( &body, D3DXPT_VERTEXSHADER );
    put( &body, D3DXPC_OBJECT );
    put( &body, zeros );
    put( &body, zeros );
    put( &body, 0 );
    object = put( &body, 1 );

    put( b, 0xfeff0901 );
    put( b, body.count * sizeof(DWORD) );
    put_buffer( b, &body );
    put( b, PARAMS );
    put( b, 1 ); /* techniques */
    put( b, 1 ); /* shaders */
    put( b, 2 ); /* objects, of which 0 is none */
    for (i = 0; i < PARAMS; i++)
    {
        put( b, types[i] );
        put( b, zeros );
        put( b, 0 ); /* flags */
        put( b, 0 ); /* annotations */
    }
    put( b, zeros ); /* the technique: name, annotations, passes */
    put( b, 0 );
    put( b, 1 );
    put( b, zeros ); /* the pass: name, annotations, states */
    put( b, 0 );
    put( b, 1 );
    put( b, vertex_shader_state );
    put( b, 0 );
    put( b, type );
    put( b, object );
    put( b, 0 ); /* strings */
    put( b, 1 ); /* resources */
    put( b, 0 ); /* the shader's: technique, pass, element, state, usage */
    put( b, 0 );
    put( b, ~0u );
    put( b, 0 );
    put( b, 0 );
    put_shader( &shader );
    put( b, shader.count * sizeof(DWORD) );
    put_buffer( b, &shader );
}

/* the device, its shader and the state manager */

struct object
{
    void *const *vtbl;
};

static DWORD uploaded[REGISTERS][4];
static BOOL touched[REGISTERS];

static HRESULT WINAPI unexpected( void )
{
    FAIL( "d3dx9_43.dll called a method this program doesn't have" );
}

static HRESULT WINAPI ok( void )
{
    return D3D_OK;
}

static HRESULT WINAPI SetVertexShaderConstantF( void *iface, UINT start, const float *data, UINT count )
{
    UINT i;

    if (start >= REGISTERS || count > REGISTERS - start) FAIL( "an upload of %u registers from c%u", count, start );
    memcpy( uploaded[start], data, count * sizeof(uploaded[0]) );
    for (i = 0; i < count; i++) touched[start + i] = TRUE;
    return D3D_OK;
}

static HRESULT WINAPI CreateVertexShader( void *iface, const DWORD *code, void **out )
{
    static void *const vtbl[] = { unexpected, ok, ok };
    static struct object shader = { vtbl };

    *out = &shader;
    return D3D_OK;
}

static D3DSURFACE_DESC backbuffer = { .Format = D3DFMT_X8R8G8B8, .Type = D3DRTYPE_SURFACE };
static UINT backbuffer_queries;

static HRESULT WINAPI GetDesc( void *iface, D3DSURFACE_DESC *desc )
{
    *desc = backbuffer;
    return D3D_OK;
}

#define METHODS(vtbl) (sizeof(vtbl) / sizeof(void *))
#define METHOD(vtbl, name) (offsetof( vtbl, name ) / sizeof(void *))

static HRESULT WINAPI GetBackBuffer( void *iface, UINT chain, UINT index, D3DBACKBUFFER_TYPE type, void **out )
{
    static void *vtbl[METHODS( IDirect3DSurface9Vtbl )];
    static struct object surface = { vtbl };
    UINT i;

    if (chain || index || type != D3DBACKBUFFER_TYPE_MONO) FAIL( "GetBackBuffer for buffer %u of chain %u", index, chain );
    for (i = 0; i < ARRAYSIZE(vtbl); i++) vtbl[i] = unexpected;
    vtbl[METHOD( IDirect3DSurface9Vtbl, Release )] = ok;
    vtbl[METHOD( IDirect3DSurface9Vtbl, GetDesc )] = GetDesc;
    backbuffer_queries++;
    *out = &surface;
    return D3D_OK;
}

static struct object *create_device( void )
{
    static void *vtbl[METHODS( IDirect3DDevice9Vtbl )];
    static struct object device = { vtbl };
    UINT i;

    for (i = 0; i < ARRAYSIZE(vtbl); i++) vtbl[i] = unexpected;
    vtbl[METHOD( IDirect3DDevice9Vtbl, AddRef )] = ok;
    vtbl[METHOD( IDirect3DDevice9Vtbl, Release )] = ok;
    vtbl[METHOD( IDirect3DDevice9Vtbl, CreateVertexShader )] = CreateVertexShader;
    vtbl[METHOD( IDirect3DDevice9Vtbl, GetBackBuffer )] = GetBackBuffer;
    return &device;
}

static struct object *create_manager( void )
{
    static void *vtbl[METHODS( ID3DXEffectStateManagerVtbl )];
    static struct object manager = { vtbl };
    UINT i;

    for (i = 0; i < ARRAYSIZE(vtbl); i++) vtbl[i] = unexpected;
    vtbl[METHOD( ID3DXEffectStateManagerVtbl, AddRef )] = ok;
    vtbl[METHOD( ID3DXEffectStateManagerVtbl, Release )] = ok;
    vtbl[METHOD( ID3DXEffectStateManagerVtbl, SetVertexShader )] = ok;
    vtbl[METHOD( ID3DXEffectStateManagerVtbl, SetVertexShaderConstantF )] = SetVertexShaderConstantF;
    return &manager;
}

/* the checks */

static ID3DXEffect *effect;
static D3DXHANDLE handles[PARAMS];
/* the bytes each parameter holds */
static union
{
    DWORD dw[17 * 4];
    BYTE byte[17 * 16];
    float f[17 * 4];
    BOOL b;
    D3DXVECTOR4 vector[17];
    D3DXMATRIX matrix;
} held[PARAMS];

/* set parameter i to the bytes in held */
static void set( UINT i )
{
    switch (i)
    {
    case FLAG:
        CHECK( effect->lpVtbl->SetBool( effect, handles[i], held[i].b ) );
        break;
    case SCALE:
    case TRIPLE:
    case SCREEN:
        CHECK( effect->lpVtbl->SetValue( effect, handles[i], held[i].byte, param_bytes( i ) ) );
        break;
    case PAIR:
        CHECK( effect->lpVtbl->SetFloatArray( effect, handles[i], held[i].f, 2 ) );
        break;
    case QUAD:
    case SOURCE:
    case TARGET:
    case DITHER:
        CHECK( effect->lpVtbl->SetVector( effect, handles[i], held[i].vector ) );
        break;
    case MATRIX:
        CHECK( effect->lpVtbl->SetMatrix( effect, handles[i], &held[i].matrix ) );
        break;
    default:
        CHECK( effect->lpVtbl->SetVectorArray( effect, handles[i], held[i].vector, params[i].elements ) );
        break;
    }
}

/* The uploads since the last call have to be the registers of the parameters in mask, with the bytes
 * those hold. A register a parameter doesn't fill ends in zeros. */
static void check_uploads( UINT mask, const char *what, const char *after )
{
    UINT i, r, count = 0;

    if (mask & PRESHADER) mask |= PRESHADER;
    for (r = 0; r < REGISTERS; r++) count += touched[r];
    if (!mask && count) FAIL( "%s%s uploaded %u registers", what, after, count );
    for (i = 0; i < PARAMS; i++)
    {
        for (r = 0; r < params[i].reg_count; r++)
        {
            UINT reg = params[i].reg + r;
            DWORD want[4] = { 0 };
            float flag = held[i].b ? 1.0f : 0.0f;

            if (touched[reg] != (mask >> i & 1))
                FAIL( "%s%s: c%u of %s was%s uploaded", what, after, reg, params[i].name, touched[reg] ? "" : "n't" );
            if (!touched[reg]) continue;
            if (i == FLAG) memcpy( want, &flag, sizeof(flag) );
            else memcpy( want, held[i].dw + r * 4, params[i].columns * sizeof(DWORD) );
            if (memcmp( uploaded[reg], want, sizeof(want) ))
                FAIL( "%s%s: c%u of %s is %08lx %08lx %08lx %08lx, not %08lx %08lx %08lx %08lx", what, after, reg,
                      params[i].name, uploaded[reg][0], uploaded[reg][1], uploaded[reg][2], uploaded[reg][3],
                      want[0], want[1], want[2], want[3] );
        }
    }
    memset( touched, 0, sizeof(touched) );
}

static void commit( UINT mask, const char *what, const char *after )
{
    CHECK( effect->lpVtbl->CommitChanges( effect ) );
    check_uploads( mask, what, after );
}

/* 6 */

/* sizes of the backbuffer, and of the scene d9mt's computeSceneScaleDims() (driver/mtl/mtl_metalfx.h)
 * gives for 0.6666667 */
static const struct
{
    UINT width, height, scaled_width, scaled_height;
}
sizes[] =
{
    { 1280, 720, 864, 486 }, { 1280, 800, 848, 530 }, { 1280, 960, 856, 642 }, { 1280, 1024, 850, 680 },
    { 1281, 721, 854, 480 }, { 1344, 840, 896, 560 }, { 1360, 768, 906, 512 }, { 1366, 768, 910, 512 },
    { 1440, 900, 960, 600 }, { 1470, 956, 980, 638 }, { 1512, 945, 1008, 630 }, { 1512, 949, 1008, 632 },
    { 1512, 982, 1008, 654 }, { 1600, 900, 1056, 594 }, { 1600, 1200, 1064, 798 }, { 1680, 1050, 1120, 700 },
    { 1710, 1112, 1140, 742 }, { 1728, 1117, 1152, 744 }, { 1800, 1125, 1200, 750 }, { 1800, 1169, 1200, 780 },
    { 1919, 1079, 1280, 720 }, { 1920, 1080, 1280, 720 }, { 1920, 1200, 1280, 800 }, { 2048, 1152, 1376, 774 },
    { 2056, 1285, 1376, 860 }, { 2056, 1329, 1370, 886 }, { 2304, 1296, 1536, 864 }, { 2560, 1080, 1664, 702 },
    { 2560, 1440, 1696, 954 }, { 2560, 1600, 1712, 1070 }, { 2560, 1664, 1720, 1118 }, { 2880, 1800, 1920, 1200 },
    { 2880, 1864, 1920, 1242 }, { 3024, 1964, 2016, 1310 }, { 3440, 1440, 2322, 972 }, { 3456, 2234, 2304, 1490 },
    { 3840, 1600, 2568, 1070 }, { 3840, 2160, 2560, 1440 }, { 5120, 2880, 3424, 1926 }, { 6016, 3384, 4000, 2250 },
};

/* Set the three parameters for a target of width x height and commit. scene is what has to arrive, a
 * size of the table by its index, or ~0u for the values as they were set. */
static void commit_scene( UINT width, UINT height, UINT scene, const char *after )
{
    /* a texel's size and half of it, and a filter that differs between any two calls */
    static float filter = 1.5f;
    const D3DXVECTOR4 target = { width, height, 0.5f / width, 0.5f / height };
    const D3DXVECTOR4 screen = { width, height, 1.0f / width, 1.0f / height };
    const D3DXVECTOR4 dither = { 1.0f, filter, 1.0f, filter + 0.25f };

    held[TARGET].vector[0] = target;
    held[SCREEN].vector[0] = screen;
    held[DITHER].vector[0] = dither;
    set( TARGET );
    set( SCREEN );
    set( DITHER );
    if (scene != ~0u)
    {
        const float w = sizes[scene].scaled_width, h = sizes[scene].scaled_height;
        const D3DXVECTOR4 scaled_target = { w, h, target.z * target.x / w, target.w * target.y / h };
        const D3DXVECTOR4 scaled_screen = { w, h, screen.z * screen.x / w, screen.w * screen.y / h };
        const D3DXVECTOR4 no_dither = { 0.0f, dither.y * (0.85f / 1.5f), 0.0f, dither.w * (0.85f / 1.5f) };

        held[TARGET].vector[0] = scaled_target;
        held[SCREEN].vector[0] = scaled_screen;
        held[DITHER].vector[0] = no_dither;
    }
    commit( 1u << TARGET | 1u << SCREEN | 1u << DITHER, "the scene's parameters", after );
    filter += 0.5f;
}

static void set_backbuffer( UINT width, UINT height, D3DMULTISAMPLE_TYPE samples )
{
    backbuffer.Width = width;
    backbuffer.Height = height;
    backbuffer.MultiSampleType = samples;
    backbuffer_queries = 0;
}

static void check_queries( UINT count, const char *after )
{
    if (backbuffer_queries != count)
        FAIL( "the effect asked for the backbuffer %u times%s, not %u", backbuffer_queries, after, count );
}

static void check_scene( BOOL scaled )
{
    const UINT last = ARRAYSIZE(sizes) - 1;
    char after[64];
    D3DXHANDLE block;
    UINT i;

    for (i = 0; i <= last; i++)
    {
        snprintf( after, sizeof(after), " for %ux%u", sizes[i].width, sizes[i].height );
        CHECK( effect->lpVtbl->OnLostDevice( effect ) );
        set_backbuffer( sizes[i].width, sizes[i].height, D3DMULTISAMPLE_NONE );
        commit_scene( sizes[i].width, sizes[i].height, scaled ? i : ~0u, after );
        commit_scene( sizes[i].width, sizes[i].height, scaled ? i : ~0u, after );
        check_queries( scaled, after );
    }
    if (!scaled)
    {
        printf( "gw2 test d3dx9_effect: the scene's parameters arrived as set for %u sizes\n", i );
        return;
    }

    /* a new size without OnLostDevice */
    set_backbuffer( sizes[0].width, sizes[0].height, D3DMULTISAMPLE_NONE );
    commit_scene( sizes[0].width, sizes[0].height, 0, " for a new size" );
    check_queries( 1, " for a new size" );

    /* a shadow map's size, which leaves the dither scaled */
    held[TARGET].f[0] = held[TARGET].f[1] = 1024.0f;
    set( TARGET );
    commit( 1u << TARGET, "a target of 1024x1024", "" );
    check_queries( 1, " for a target of 1024x1024" );

    /* a parameter block takes the values as they are */
    CHECK( effect->lpVtbl->BeginParameterBlock( effect ) );
    held[TARGET].f[0] = sizes[0].width;
    held[TARGET].f[1] = sizes[0].height;
    set( TARGET );
    if (!(block = effect->lpVtbl->EndParameterBlock( effect ))) FAIL( "EndParameterBlock returned no block" );
    CHECK( effect->lpVtbl->ApplyParameterBlock( effect, block ) );
    commit( 1u << TARGET, "a parameter block with renderTargetSize", "" );

    /* OnResetDevice is a stub in Wine and returns E_NOTIMPL */
    effect->lpVtbl->OnResetDevice( effect );
    set_backbuffer( sizes[0].width, sizes[0].height, D3DMULTISAMPLE_4_SAMPLES );
    commit_scene( sizes[0].width, sizes[0].height, ~0u, " with multisampling" );
    check_queries( 1, " with multisampling" );

    /* too small for d9mt. What the parameters hold now is what was set, for check 7 */
    CHECK( effect->lpVtbl->OnLostDevice( effect ) );
    set_backbuffer( 1279, 720, D3DMULTISAMPLE_NONE );
    commit_scene( 1279, 720, ~0u, " for 1279x720" );
    printf( "gw2 test d3dx9_effect: the scene's parameters arrived scaled for %u sizes\n", i );
}

/* 8: x64 hot setter vtable and edge checks (after check 7 so the engine's DLL still fails at 7) */
static void check_x64_setters( void )
{
    BOOLEAN (WINAPI *p_RtlIsEcCode)( ULONG_PTR );
    DWORD nz_bits = 0x80000000u, pz_bits = 0u;
    float f_nz, f_pz;
    D3DXVECTOR4 vec = { 1.0f, 2.0f, 3.0f, 4.0f };
    D3DXMATRIX mat;

    memset( &mat, 0, sizeof(mat) );
    memcpy( &f_nz, &nz_bits, 4 );
    memcpy( &f_pz, &pz_bits, 4 );

    p_RtlIsEcCode = (void *)GetProcAddress( GetModuleHandleW( L"kernel32.dll" ), "RtlIsEcCode" );
    if (p_RtlIsEcCode)
    {
        if (p_RtlIsEcCode( (ULONG_PTR)effect->lpVtbl->SetInt )
                || p_RtlIsEcCode( (ULONG_PTR)effect->lpVtbl->SetFloat )
                || p_RtlIsEcCode( (ULONG_PTR)effect->lpVtbl->SetVector )
                || p_RtlIsEcCode( (ULONG_PTR)effect->lpVtbl->SetMatrix ))
            FAIL( "an x64 hot setter vtable entry is ARM64EC code, not x64" );
        if (!p_RtlIsEcCode( (ULONG_PTR)effect->lpVtbl->CommitChanges ))
            FAIL( "CommitChanges is not ARM64EC code" );
    }

    if (effect->lpVtbl->SetInt( effect, NULL, 1 ) != D3DERR_INVALIDCALL
            || effect->lpVtbl->SetFloat( effect, NULL, 1.0f ) != D3DERR_INVALIDCALL
            || effect->lpVtbl->SetVector( effect, NULL, &vec ) != D3DERR_INVALIDCALL
            || effect->lpVtbl->SetVector( effect, NULL, NULL ) != D3DERR_INVALIDCALL
            || effect->lpVtbl->SetMatrix( effect, NULL, &mat ) != D3DERR_INVALIDCALL
            || effect->lpVtbl->SetMatrix( effect, NULL, NULL ) != D3DERR_INVALIDCALL
            || effect->lpVtbl->SetVector( effect, handles[MATRIX], NULL ) != D3DERR_INVALIDCALL
            || effect->lpVtbl->SetMatrix( effect, handles[QUAD], NULL ) != D3DERR_INVALIDCALL
            || effect->lpVtbl->SetFloat( effect, "no_such_param", 1.0f ) != D3DERR_INVALIDCALL)
        FAIL( "x64 hot setter accepted an invalid handle or NULL pointer" );

    /* -0.0f vs +0.0f on SetFloat must dirty and upload; repeated -0.0f must not */
    held[SCALE].f[0] = f_pz;
    CHECK( effect->lpVtbl->SetFloat( effect, handles[SCALE], f_pz ) );
    commit( 1u << SCALE, "SetFloat(+0.0f)", "" );
    held[SCALE].f[0] = f_nz;
    CHECK( effect->lpVtbl->SetFloat( effect, handles[SCALE], f_nz ) );
    commit( 1u << SCALE, "SetFloat(-0.0f)", " after +0.0f" );
    CHECK( effect->lpVtbl->SetFloat( effect, handles[SCALE], f_nz ) );
    commit( 0, "SetFloat(-0.0f)", " repeated" );
    printf( "gw2 test d3dx9_effect: x64 hot setters and edge cases passed%s\n",
            p_RtlIsEcCode ? " (verified x64 via RtlIsEcCode)" : "" );
}

/* Live differential fuzz (GW2_D3DX9_FUZZ=<seeds>:<ops>, default 24:12000 = 288,000 ops).
 * Compares patched d3dx9_43.dll against the engine's stock file by hashing every setter/getter HRESULT,
 * every getter readback byte, and the shadow GPU constant registers after every BeginPass/CommitChanges. */

#define FUZZ_REGS 96
static DWORD fuzz_regs[2][FUZZ_REGS][4];
static unsigned long long fuzz_rng;

struct fuzz_manager
{
    void *const *vtbl;
    UINT idx;
};

static UINT fuzz_rand( UINT n )
{
    fuzz_rng ^= fuzz_rng << 13;
    fuzz_rng ^= fuzz_rng >> 7;
    fuzz_rng ^= fuzz_rng << 17;
    return (UINT)((fuzz_rng * 0x2545f4914f6cdd1dull) >> 32) % n;
}

static unsigned long long fnv_bytes( unsigned long long h, const void *data, size_t n )
{
    const unsigned char *p = data;
    size_t i;

    for (i = 0; i < n; i++)
        h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

static DWORD fuzz_num( D3DXPARAMETER_TYPE type )
{
    static const DWORD floats[] = { 0u, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x3effffffu, 0x40490fdbu, 0x42c80000u };
    static const DWORD ints[] = { 0u, 1u, 0xffffffffu, 0x7fffffffu, 0x80000000u, 0x11223344u, 255u };
    float f;
    DWORD v;

    if (type == D3DXPT_BOOL) return fuzz_rand( 4 ) ? fuzz_rand( 2 ) : ints[fuzz_rand( ARRAYSIZE(ints) )];
    if (type == D3DXPT_INT) return fuzz_rand( 4 ) ? (DWORD)((int)fuzz_rand( 20 ) - 10) : ints[fuzz_rand( ARRAYSIZE(ints) )];
    if (!fuzz_rand( 4 )) return floats[fuzz_rand( ARRAYSIZE(floats) )];
    f = (int)fuzz_rand( 64 ) - 32.0f + fuzz_rand( 16 ) * 0.0625f;
    memcpy( &v, &f, 4 );
    return v;
}

static HRESULT WINAPI fuzz_SetVertexShaderConstantF( void *iface, UINT start, const float *data, UINT count )
{
    struct fuzz_manager *mgr = iface;

    if (start >= FUZZ_REGS || count > FUZZ_REGS - start)
        FAIL( "fuzz upload out of range: c%u count %u", start, count );
    memcpy( fuzz_regs[mgr->idx][start], data, count * sizeof(fuzz_regs[0][0]) );
    return D3D_OK;
}

struct fuzz_desc
{
    const char *name;
    D3DXPARAMETER_CLASS class;
    D3DXPARAMETER_TYPE type;
    UINT rows, cols, elems, reg, reg_count;
    BOOL shared;
};

static const struct fuzz_desc fuzz_params[] =
{
    { "f_sc",   D3DXPC_SCALAR,         D3DXPT_FLOAT, 1, 1, 0,  0,  1, FALSE },
    { "i_sc",   D3DXPC_SCALAR,         D3DXPT_INT,   1, 1, 0,  1,  1, FALSE },
    { "b_sc",   D3DXPC_SCALAR,         D3DXPT_BOOL,  1, 1, 0,  2,  1, FALSE },
    { "v2",     D3DXPC_VECTOR,         D3DXPT_FLOAT, 1, 2, 0,  3,  1, FALSE },
    { "v3",     D3DXPC_VECTOR,         D3DXPT_FLOAT, 1, 3, 0,  4,  1, FALSE },
    { "v4",     D3DXPC_VECTOR,         D3DXPT_FLOAT, 1, 4, 0,  5,  1, FALSE },
    { "iv4",    D3DXPC_VECTOR,         D3DXPT_INT,   1, 4, 0,  6,  1, FALSE },
    { "bv4",    D3DXPC_VECTOR,         D3DXPT_BOOL,  1, 4, 0,  7,  1, FALSE },
    { "m44",    D3DXPC_MATRIX_ROWS,    D3DXPT_FLOAT, 4, 4, 0,  8,  4, FALSE },
    { "mc44",   D3DXPC_MATRIX_COLUMNS, D3DXPT_FLOAT, 4, 4, 0, 12,  4, FALSE },
    { "m33",    D3DXPC_MATRIX_ROWS,    D3DXPT_FLOAT, 3, 3, 0, 16,  3, FALSE },
    { "m43",    D3DXPC_MATRIX_ROWS,    D3DXPT_FLOAT, 4, 3, 0, 19,  4, FALSE },
    { "m34",    D3DXPC_MATRIX_ROWS,    D3DXPT_FLOAT, 3, 4, 0, 23,  3, FALSE },
    { "m14",    D3DXPC_MATRIX_ROWS,    D3DXPT_FLOAT, 1, 4, 0, 26,  1, FALSE },
    { "m41",    D3DXPC_MATRIX_ROWS,    D3DXPT_FLOAT, 4, 1, 0, 27,  4, FALSE },
    { "mi44",   D3DXPC_MATRIX_ROWS,    D3DXPT_INT,   4, 4, 0, 31,  4, FALSE },
    { "arr_v4", D3DXPC_VECTOR,         D3DXPT_FLOAT, 1, 4, 3, 35,  3, FALSE },
    { "arr_m4", D3DXPC_MATRIX_ROWS,    D3DXPT_FLOAT, 4, 4, 2, 38,  8, FALSE },
    { "sh_f",   D3DXPC_SCALAR,         D3DXPT_FLOAT, 1, 1, 0, 46,  1, TRUE  },
    { "sh_i",   D3DXPC_SCALAR,         D3DXPT_INT,   1, 1, 0, 47,  1, TRUE  },
    { "sh_v4",  D3DXPC_VECTOR,         D3DXPT_FLOAT, 1, 4, 0, 48,  1, TRUE  },
    { "sh_m44", D3DXPC_MATRIX_ROWS,    D3DXPT_FLOAT, 4, 4, 0, 49,  4, TRUE  },
    { "pre_v4", D3DXPC_VECTOR,         D3DXPT_FLOAT, 1, 4, 0, 53,  1, TRUE  },
    { "pre_f",  D3DXPC_SCALAR,         D3DXPT_FLOAT, 1, 1, 0, 54,  1, FALSE },
};
#define FUZZ_PARAMS ARRAYSIZE(fuzz_params)
#define FUZZ_PRE_FIRST (FUZZ_PARAMS - 2)

static UINT fuzz_bytes( UINT i )
{
    return fuzz_params[i].rows * fuzz_params[i].cols * max( fuzz_params[i].elems, 1 ) * sizeof(DWORD);
}

struct fuzz_buf
{
    DWORD data[4096];
    UINT count;
};

static UINT fput( struct fuzz_buf *b, DWORD v )
{
    if (b->count == ARRAYSIZE(b->data)) FAIL( "fuzz effect buffer overflow" );
    b->data[b->count] = v;
    return b->count++ * sizeof(DWORD);
}

static UINT fput_str( struct fuzz_buf *b, const char *s )
{
    UINT i, start = b->count * sizeof(DWORD), len = strlen( s ) + 1;
    for (i = 0; i < len; i += 4)
    {
        DWORD v = 0;
        memcpy( &v, s + i, min( 4u, len - i ) );
        fput( b, v );
    }
    return start;
}

static void fput_buf( struct fuzz_buf *b, const struct fuzz_buf *src )
{
    UINT i;
    for (i = 0; i < src->count; i++) fput( b, src->data[i] );
}

static void fput_comment( struct fuzz_buf *b, DWORD fourcc, const struct fuzz_buf *c )
{
    fput( b, (c->count + 1) << 16 | 0xfffe );
    fput( b, fourcc );
    fput_buf( b, c );
}

static void fput_ctab( struct fuzz_buf *b, DWORD ver, UINT first, UINT last, UINT base_reg )
{
    UINT i, count = last - first + 1, info = 7, type = info + 5 * count;
    struct fuzz_buf ctab = { { 0 }, type + 4 * count };

    ctab.data[0] = 7 * sizeof(DWORD);
    ctab.data[2] = ver;
    ctab.data[3] = count;
    ctab.data[4] = info * sizeof(DWORD);
    for (i = first; i <= last; i++, info += 5, type += 4)
    {
        ctab.data[info] = fput_str( &ctab, fuzz_params[i].name );
        ctab.data[info + 1] = MAKELONG( D3DXRS_FLOAT4, base_reg == ~0u ? fuzz_params[i].reg : base_reg + i - first );
        ctab.data[info + 2] = fuzz_params[i].reg_count;
        ctab.data[info + 3] = type * sizeof(DWORD);
        ctab.data[type] = MAKELONG( fuzz_params[i].class, fuzz_params[i].type );
        ctab.data[type + 1] = MAKELONG( fuzz_params[i].rows, fuzz_params[i].cols );
        ctab.data[type + 2] = max( fuzz_params[i].elems, 1 );
    }
    fput_comment( b, MAKEFOURCC( 'C', 'T', 'A', 'B' ), &ctab );
}

static void build_fuzz_effect( struct fuzz_buf *b )
{
    static const UINT vs_state = 0x92;
    static const DWORD vs_ver = D3DVS_VERSION( 3, 0 ), pre_ver = 0x46580201;
    struct fuzz_buf body = { { 0 } }, shader = { { 0 } }, pres = { { 0 } }, clit = { { 0 } }, code = { { 0 } };
    UINT i, zeros, tname, pname, vtype, vobj, names[FUZZ_PARAMS], types[FUZZ_PARAMS];
    double lit = 2.0;

    zeros = fput( &body, 0 );
    for (i = 0; i < 32; i++) fput( &body, 0 );
    tname = fput( &body, 3 ); fput_str( &body, "t0" );
    pname = fput( &body, 3 ); fput_str( &body, "p0" );
    for (i = 0; i < FUZZ_PARAMS; i++)
    {
        names[i] = fput( &body, strlen( fuzz_params[i].name ) + 1 );
        fput_str( &body, fuzz_params[i].name );
    }
    for (i = 0; i < FUZZ_PARAMS; i++)
    {
        BOOL vec = fuzz_params[i].class == D3DXPC_VECTOR;
        types[i] = fput( &body, fuzz_params[i].type );
        fput( &body, fuzz_params[i].class );
        fput( &body, names[i] );
        fput( &body, zeros );
        fput( &body, fuzz_params[i].elems );
        fput( &body, vec ? fuzz_params[i].cols : fuzz_params[i].rows );
        fput( &body, vec ? fuzz_params[i].rows : fuzz_params[i].cols );
    }
    vtype = fput( &body, D3DXPT_VERTEXSHADER );
    fput( &body, D3DXPC_OBJECT );
    fput( &body, zeros );
    fput( &body, zeros );
    fput( &body, 0 );
    vobj = fput( &body, 1 );

    /* Preshader with a literal (safe on the engine's file) multiplying pre_v4 by 2.0 into c53 and copying pre_f into c54. */
    fput( &clit, 4 );
    for (i = 0; i < 4; i++)
    {
        DWORD d[2];
        memcpy( d, &lit, 8 );
        fput( &clit, d[0] );
        fput( &clit, d[1] );
    }
    fput( &code, 2 );
    /* mul oc53.xyzw, c0.xyzw, l0.xyzw */
    fput( &code, 0x20100004 ); fput( &code, 2 );
    fput( &code, 0 ); fput( &code, 2 ); fput( &code, 0 );
    fput( &code, 0 ); fput( &code, 1 ); fput( &code, 0 );
    fput( &code, 0 ); fput( &code, 4 ); fput( &code, 53 * 4 );
    /* mov oc54.x, c1.x */
    fput( &code, 0x10000001 ); fput( &code, 1 );
    fput( &code, 0 ); fput( &code, 2 ); fput( &code, 4 );
    fput( &code, 0 ); fput( &code, 4 ); fput( &code, 54 * 4 );

    fput( &pres, pre_ver );
    fput_ctab( &pres, pre_ver, FUZZ_PRE_FIRST, FUZZ_PARAMS - 1, 0 );
    fput_comment( &pres, MAKEFOURCC( 'C', 'L', 'I', 'T' ), &clit );
    fput_comment( &pres, MAKEFOURCC( 'F', 'X', 'L', 'C' ), &code );

    fput( &shader, vs_ver );
    fput_comment( &shader, MAKEFOURCC( 'P', 'R', 'E', 'S' ), &pres );
    fput_ctab( &shader, vs_ver, 0, FUZZ_PRE_FIRST - 1, ~0u );
    fput( &shader, D3DSIO_END );

    b->count = 0;
    fput( b, 0xfeff0901 );
    fput( b, body.count * sizeof(DWORD) );
    fput_buf( b, &body );
    fput( b, FUZZ_PARAMS );
    fput( b, 1 ); fput( b, 1 ); fput( b, 2 );
    for (i = 0; i < FUZZ_PARAMS; i++)
    {
        fput( b, types[i] );
        fput( b, zeros );
        fput( b, fuzz_params[i].shared ? 1 : 0 );
        if (!i)
        {
            /* 4 annotations on parameter 0 (float, int, float4, float4x4) to test top_level_param == NULL. */
            fput( b, 4 );
            fput( b, types[0] ); fput( b, zeros );
            fput( b, types[1] ); fput( b, zeros );
            fput( b, types[5] ); fput( b, zeros );
            fput( b, types[8] ); fput( b, zeros );
        }
        else
            fput( b, 0 );
    }
    fput( b, tname ); fput( b, 0 ); fput( b, 1 );
    fput( b, pname ); fput( b, 0 ); fput( b, 1 );
    fput( b, vs_state ); fput( b, 0 ); fput( b, vtype ); fput( b, vobj );
    fput( b, 0 ); fput( b, 1 );
    fput( b, 0 ); fput( b, 0 ); fput( b, ~0u ); fput( b, 0 ); fput( b, 0 );
    fput( b, shader.count * sizeof(DWORD) );
    fput_buf( b, &shader );
}

static int run_fuzz( HMODULE module, const char *spec )
{
    HRESULT (WINAPI *create_effect)( IDirect3DDevice9 *, const void *, UINT, const D3DXMACRO *, ID3DXInclude *,
                                     DWORD, ID3DXEffectPool *, ID3DXEffect **, ID3DXBuffer ** );
    HRESULT (WINAPI *create_pool)( ID3DXEffectPool ** );
    static void *fuzz_mgr_vtbl[METHODS( ID3DXEffectStateManagerVtbl )];
    static struct fuzz_manager fuzz_mgr[2] = { { fuzz_mgr_vtbl, 0 }, { fuzz_mgr_vtbl, 1 } };
    static struct fuzz_buf fblob;
    struct object *dev = create_device();
    UINT seeds = 24, ops = 12000, s, op, i;

    if (sscanf( spec, "%u:%u", &seeds, &ops ) < 1)
        FAIL( "bad GW2_D3DX9_FUZZ spec: %s", spec );
    create_effect = (void *)GetProcAddress( module, "D3DXCreateEffect" );
    create_pool = (void *)GetProcAddress( module, "D3DXCreateEffectPool" );
    if (!create_effect || !create_pool)
        FAIL( "d3dx9_43.dll lacks D3DXCreateEffect or D3DXCreateEffectPool" );

    for (i = 0; i < ARRAYSIZE(fuzz_mgr_vtbl); i++) fuzz_mgr_vtbl[i] = unexpected;
    fuzz_mgr_vtbl[METHOD( ID3DXEffectStateManagerVtbl, AddRef )] = ok;
    fuzz_mgr_vtbl[METHOD( ID3DXEffectStateManagerVtbl, Release )] = ok;
    fuzz_mgr_vtbl[METHOD( ID3DXEffectStateManagerVtbl, SetVertexShader )] = ok;
    fuzz_mgr_vtbl[METHOD( ID3DXEffectStateManagerVtbl, SetVertexShaderConstantF )] = fuzz_SetVertexShaderConstantF;

    build_fuzz_effect( &fblob );

    for (s = 1; s <= seeds; s++)
    {
        ID3DXEffectPool *pool = NULL;
        ID3DXEffect *fx[2] = { NULL, NULL };
        D3DXHANDLE handles_f[2][FUZZ_PARAMS];
        D3DXHANDLE anns[2][4];
        D3DXHANDLE block[2] = { NULL, NULL };
        BOOL recording[2] = { FALSE, FALSE }, in_pass[2] = { FALSE, FALSE };
        unsigned long long digest = 0xcbf29ce484222325ull;
        DWORD vals[32];

        fuzz_rng = (unsigned long long)s * 0x9e3779b97f4a7c15ull | 1ull;
        memset( fuzz_regs, 0, sizeof(fuzz_regs) );
        memset( vals, 0, sizeof(vals) );

        CHECK( create_pool( &pool ) );
        for (i = 0; i < 2; i++)
        {
            UINT k;
            CHECK( create_effect( (IDirect3DDevice9 *)dev, fblob.data, fblob.count * sizeof(DWORD),
                                  NULL, NULL, 0, pool, &fx[i], NULL ) );
            CHECK( fx[i]->lpVtbl->SetStateManager( fx[i], (ID3DXEffectStateManager *)&fuzz_mgr[i] ) );
            for (k = 0; k < FUZZ_PARAMS; k++)
                handles_f[i][k] = fx[i]->lpVtbl->GetParameterByName( fx[i], NULL, fuzz_params[k].name );
            for (k = 0; k < 4; k++)
                anns[i][k] = fx[i]->lpVtbl->GetAnnotation( fx[i], handles_f[i][0], k );
            CHECK( fx[i]->lpVtbl->Begin( fx[i], NULL, D3DXFX_DONOTSAVESTATE ) );
            CHECK( fx[i]->lpVtbl->BeginPass( fx[i], 0 ) );
            in_pass[i] = TRUE;
        }

        for (op = 0; op < ops; op++)
        {
            UINT e = fuzz_rand( 2 ), r = fuzz_rand( 1000 ), p = fuzz_rand( FUZZ_PARAMS );
            HRESULT hr = D3D_OK;

            if (fuzz_rand( 3 ))
                for (i = 0; i < 16; i++) vals[i] = fuzz_num( fuzz_params[p].type );

            if (r < 680)
            {
                D3DXHANDLE h;
                UINT sel = fuzz_rand( 32 );
                UINT kind = fuzz_rand( 10 );

                if (sel == 0) h = NULL;
                else if (sel == 1) h = "no_such_param";
                else if (sel == 2) h = anns[e][fuzz_rand( 4 )];
                else if (sel < 6) h = fuzz_params[p].name;
                else
                {
                    h = handles_f[e][p];
                    if (fuzz_params[p].elems && fuzz_rand( 2 ))
                        h = fx[e]->lpVtbl->GetParameterElement( fx[e], h, fuzz_rand( fuzz_params[p].elems ) );
                }

                if (kind < 2)
                    hr = fx[e]->lpVtbl->SetInt( fx[e], h, (INT)vals[0] );
                else if (kind < 4)
                    hr = fx[e]->lpVtbl->SetFloat( fx[e], h, *(float *)vals );
                else if (kind < 7)
                {
                    BOOL bad = !h || (sel == 1) || (sel >= 6 && fuzz_params[p].class == D3DXPC_MATRIX_ROWS);
                    hr = fx[e]->lpVtbl->SetVector( fx[e], h, bad && !fuzz_rand( 4 ) ? NULL : (D3DXVECTOR4 *)vals );
                }
                else if (kind < 9)
                {
                    BOOL bad = !h || (sel == 1) || (sel >= 6 && fuzz_params[p].class == D3DXPC_VECTOR);
                    hr = fx[e]->lpVtbl->SetMatrix( fx[e], h, bad && !fuzz_rand( 4 ) ? NULL : (D3DXMATRIX *)vals );
                }
                else
                    hr = fx[e]->lpVtbl->SetValue( fx[e], h, vals, fuzz_bytes( p ) );

                digest = fnv_bytes( digest, &hr, sizeof(hr) );
            }
            else if (r < 790)
            {
                DWORD rb[32];
                memset( rb, 0x5a, sizeof(rb) );
                switch (fuzz_rand( 5 ))
                {
                case 0: hr = fx[e]->lpVtbl->GetInt( fx[e], handles_f[e][p], (INT *)rb ); digest = fnv_bytes( digest, rb, 4 ); break;
                case 1: hr = fx[e]->lpVtbl->GetFloat( fx[e], handles_f[e][p], (float *)rb ); digest = fnv_bytes( digest, rb, 4 ); break;
                case 2: hr = fx[e]->lpVtbl->GetVector( fx[e], handles_f[e][p], (D3DXVECTOR4 *)rb ); digest = fnv_bytes( digest, rb, 16 ); break;
                case 3: hr = fx[e]->lpVtbl->GetMatrix( fx[e], handles_f[e][p], (D3DXMATRIX *)rb ); digest = fnv_bytes( digest, rb, 64 ); break;
                default: hr = fx[e]->lpVtbl->GetValue( fx[e], handles_f[e][p], rb, fuzz_bytes( p ) ); digest = fnv_bytes( digest, rb, fuzz_bytes( p ) ); break;
                }
                digest = fnv_bytes( digest, &hr, sizeof(hr) );
            }
            else if (r < 920)
            {
                if (!in_pass[e])
                {
                    CHECK( fx[e]->lpVtbl->Begin( fx[e], NULL, D3DXFX_DONOTSAVESTATE ) );
                    CHECK( fx[e]->lpVtbl->BeginPass( fx[e], 0 ) );
                    in_pass[e] = TRUE;
                }
                else
                    CHECK( fx[e]->lpVtbl->CommitChanges( fx[e] ) );
                digest = fnv_bytes( digest, fuzz_regs, sizeof(fuzz_regs) );
            }
            else if (r < 955)
            {
                if (in_pass[e])
                {
                    CHECK( fx[e]->lpVtbl->EndPass( fx[e] ) );
                    CHECK( fx[e]->lpVtbl->BeginPass( fx[e], 0 ) );
                    digest = fnv_bytes( digest, fuzz_regs, sizeof(fuzz_regs) );
                }
            }
            else if (r < 975)
            {
                if (!recording[e])
                {
                    CHECK( fx[e]->lpVtbl->BeginParameterBlock( fx[e] ) );
                    recording[e] = TRUE;
                }
                else
                {
                    D3DXHANDLE nb = fx[e]->lpVtbl->EndParameterBlock( fx[e] );
                    recording[e] = FALSE;
                    if (block[e]) fx[e]->lpVtbl->DeleteParameterBlock( fx[e], block[e] );
                    block[e] = nb;
                }
            }
            else if (r < 990)
            {
                if (block[e] && !recording[e])
                {
                    hr = fx[e]->lpVtbl->ApplyParameterBlock( fx[e], block[e] );
                    digest = fnv_bytes( digest, &hr, sizeof(hr) );
                }
            }
            else
            {
                if (!recording[e])
                {
                    ID3DXEffect *cloned = NULL;
                    UINT k;
                    if (in_pass[e]) { CHECK( fx[e]->lpVtbl->EndPass( fx[e] ) ); CHECK( fx[e]->lpVtbl->End( fx[e] ) ); in_pass[e] = FALSE; }
                    CHECK( fx[e]->lpVtbl->CloneEffect( fx[e], (IDirect3DDevice9 *)dev, &cloned ) );
                    fx[e]->lpVtbl->Release( fx[e] );
                    fx[e] = cloned;
                    block[e] = NULL;
                    CHECK( fx[e]->lpVtbl->SetStateManager( fx[e], (ID3DXEffectStateManager *)&fuzz_mgr[e] ) );
                    for (k = 0; k < FUZZ_PARAMS; k++)
                        handles_f[e][k] = fx[e]->lpVtbl->GetParameterByName( fx[e], NULL, fuzz_params[k].name );
                    for (k = 0; k < 4; k++)
                        anns[e][k] = fx[e]->lpVtbl->GetAnnotation( fx[e], handles_f[e][0], k );
                    CHECK( fx[e]->lpVtbl->Begin( fx[e], NULL, D3DXFX_DONOTSAVESTATE ) );
                    CHECK( fx[e]->lpVtbl->BeginPass( fx[e], 0 ) );
                    in_pass[e] = TRUE;
                    digest = fnv_bytes( digest, fuzz_regs, sizeof(fuzz_regs) );
                }
            }
        }

        for (i = 0; i < 2; i++)
        {
            if (recording[i])
            {
                D3DXHANDLE nb = fx[i]->lpVtbl->EndParameterBlock( fx[i] );
                if (nb) fx[i]->lpVtbl->DeleteParameterBlock( fx[i], nb );
            }
            if (block[i]) fx[i]->lpVtbl->DeleteParameterBlock( fx[i], block[i] );
            if (in_pass[i]) { fx[i]->lpVtbl->EndPass( fx[i] ); fx[i]->lpVtbl->End( fx[i] ); }
            fx[i]->lpVtbl->Release( fx[i] );
        }
        pool->lpVtbl->Release( pool );
        printf( "gw2 test d3dx9_effect: fuzz seed %02u: ops=%u hash=%016llx\n", s, ops, digest );
    }

    printf( "gw2 test d3dx9_effect: passed\n" );
    return 0;
}

int main( void )
{
    HRESULT (WINAPI *create_effect)( IDirect3DDevice9 *, const void *, UINT, const D3DXMACRO *, ID3DXInclude *,
                                     DWORD, ID3DXEffectPool *, ID3DXEffect **, ID3DXBuffer ** );
    const char *scale = getenv( "D9MT_SCENE_SCALE" );
    const char *fuzz = getenv( "GW2_D3DX9_FUZZ" );
    static struct buffer blob;
    D3DXVECTOR4 recorded;
    D3DXHANDLE block;
    HMODULE module;
    UINT i, k, changes = 0;

    setvbuf( stdout, NULL, _IONBF, 0 );
    if (scale && strcmp( scale, "0.6666667" )) FAIL( "D9MT_SCENE_SCALE is %s, and I know the sizes for 0.6666667", scale );
    if (!(module = LoadLibraryW( L"d3dx9_43.dll" ))) FAIL( "LoadLibrary(d3dx9_43.dll), error %lu", GetLastError() );
    if (fuzz && *fuzz) return run_fuzz( module, fuzz );
    create_effect = (void *)GetProcAddress( module, "D3DXCreateEffect" );
    if (!create_effect) FAIL( "d3dx9_43.dll has no D3DXCreateEffect" );

    put_effect( &blob );
    CHECK( create_effect( (IDirect3DDevice9 *)create_device(), blob.data, blob.count * sizeof(DWORD),
                          NULL, NULL, 0, NULL, &effect, NULL ) );
    CHECK( effect->lpVtbl->SetStateManager( effect, (ID3DXEffectStateManager *)create_manager() ) );
    for (i = 0; i < PARAMS; i++)
    {
        if (!(handles[i] = effect->lpVtbl->GetParameterByName( effect, NULL, params[i].name )))
            FAIL( "the effect has no parameter %s", params[i].name );
        for (k = 0; k < param_bytes( i ) / sizeof(float); k++) held[i].f[k] = 100.0f * (i + 1) + k;
    }
    held[FLAG].b = TRUE;

    /* 1 */
    for (i = 0; i < PARAMS; i++) set( i );
    CHECK( effect->lpVtbl->Begin( effect, &k, D3DXFX_DONOTSAVESTATE ) );
    CHECK( effect->lpVtbl->BeginPass( effect, 0 ) );
    check_uploads( ALL, "BeginPass", "" );
    commit( 0, "CommitChanges", " without a set" );
    printf( "gw2 test d3dx9_effect: BeginPass uploaded all %u registers\n", REGISTERS );

    /* 2: a bit of each byte in turn. The preshader computes, so its inputs stay plain numbers */
    for (i = 0; i < PARAMS; i++)
    {
        for (k = 0; k < param_bytes( i ); k++, changes++)
        {
            if (i == FLAG) held[i].b = !held[i].b;
            else if (i >= SOURCE) held[i].f[k / sizeof(float)] += 1.0f;
            else held[i].byte[k] ^= 1 << k % 8;
            set( i );
            commit( 1u << i, params[i].setter, " of a new value" );
        }
    }
    printf( "gw2 test d3dx9_effect: each of %u changes was uploaded, and nothing else\n", changes );

    /* 3 */
    set( BONES );
    commit( 1u << BONES, params[BONES].setter, " of the 272 bytes held" );

    /* 4: the vector it holds and a new matrix */
    recorded = held[QUAD].vector[0];
    CHECK( effect->lpVtbl->BeginParameterBlock( effect ) );
    set( QUAD );
    held[MATRIX].f[5] = 5.0f;
    set( MATRIX );
    if (!(block = effect->lpVtbl->EndParameterBlock( effect ))) FAIL( "EndParameterBlock returned no block" );
    commit( 0, "CommitChanges", " after recording a parameter block" );
    held[QUAD].f[0] = 4.0f;
    set( QUAD );
    commit( 1u << QUAD, params[QUAD].setter, " after recording a parameter block" );
    CHECK( effect->lpVtbl->ApplyParameterBlock( effect, block ) );
    held[QUAD].vector[0] = recorded;
    commit( 1u << QUAD | 1u << MATRIX, "ApplyParameterBlock", "" );
    printf( "gw2 test d3dx9_effect: the parameter block's two values were uploaded once it was applied\n" );

    /* 5 */
    CHECK( effect->lpVtbl->EndPass( effect ) );
    CHECK( effect->lpVtbl->BeginPass( effect, 0 ) );
    check_uploads( ALL, "the second BeginPass", "" );

    check_scene( scale != NULL );

    /* 7 */
    for (i = 0; i < PARAMS; i++)
    {
        if (param_bytes( i ) > 256) continue;
        set( i );
        commit( 0, params[i].setter, " of the value held" );
    }
    printf( "gw2 test d3dx9_effect: no value a parameter held already was uploaded\n" );

    check_x64_setters();

    CHECK( effect->lpVtbl->EndPass( effect ) );
    CHECK( effect->lpVtbl->End( effect ) );
    effect->lpVtbl->Release( effect );
    printf( "gw2 test d3dx9_effect: passed\n" );
    return 0;
}
