/* gw2 (docs/gw2/adr/0036): what an ID3DXEffect of d3dx9_43.dll uploads for the values a program
 * sets, for SWTOR on Mac. Nothing is drawn: the device is a stub, and an ID3DXEffectStateManager
 * records the vertex shader constants. The effect is a binary one this program puts together, one
 * pass with a vertex shader, a parameter for each size d3dx_copy() and d3dx_equal() treat on their
 * own, one of 256 and one of 272 bytes, and one that reaches its register through a preshader.
 *
 * The checks, in order, each on the registers uploaded and the bytes in them:
 * 1. BeginPass uploads every constant, and CommitChanges without a set none.
 * 2. After a change of any byte of a parameter, CommitChanges uploads that parameter and no other.
 * 3. The array of 272 bytes, over the limit of the compare, is uploaded when set to the value it
 *    holds.
 * 4. A parameter block changes nothing while it is recorded. Applied, it sets what was recorded, also
 *    a value the parameter held at the time.
 * 5. The next BeginPass uploads everything again.
 * 6. After setting a parameter of up to 256 bytes to the value it holds, CommitChanges uploads nothing.
 *
 * Prints "gw2 test d3dx9_effect: passed" and exits 0, or names what failed and exits 1. The engine's
 * d3dx9_43.dll passes 1 to 5 and fails at 6, with "SetBool of the value held uploaded 1 registers". */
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

enum { FLAG, SCALE, PAIR, TRIPLE, QUAD, ROWS, MATRIX, EDGE, BONES, SOURCE, PARAMS };

#define ALL ((1u << PARAMS) - 1)
#define REGISTERS 46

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
    /* the preshader's input. It moves it to c45 */
    [SOURCE] = { "source", "SetVector",      D3DXPC_VECTOR,      D3DXPT_FLOAT, 1, 4, 0,  45, 1 },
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

/* the constant table of parameters first to last, from register reg on when it isn't ~0u */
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
        ctab.data[info + 1] = MAKELONG( D3DXRS_FLOAT4, reg == ~0u ? params[i].reg : reg );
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
    /* one instruction, mov oc45, c0 */
    static const struct buffer code = { { 1, 0x10000004, 1, 0, 2, 0, 0, 4, 45 * 4 }, 9 };
    static const struct buffer no_literals = { { 0 }, 1 };
    struct buffer preshader = { { 0 } };

    put( &preshader, preshader_version );
    put_constant_table( &preshader, preshader_version, SOURCE, SOURCE, 0 );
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

#define METHODS(vtbl) (sizeof(vtbl) / sizeof(void *))
#define METHOD(vtbl, name) (offsetof( vtbl, name ) / sizeof(void *))

static struct object *create_device( void )
{
    static void *vtbl[METHODS( IDirect3DDevice9Vtbl )];
    static struct object device = { vtbl };
    UINT i;

    for (i = 0; i < ARRAYSIZE(vtbl); i++) vtbl[i] = unexpected;
    vtbl[METHOD( IDirect3DDevice9Vtbl, AddRef )] = ok;
    vtbl[METHOD( IDirect3DDevice9Vtbl, Release )] = ok;
    vtbl[METHOD( IDirect3DDevice9Vtbl, CreateVertexShader )] = CreateVertexShader;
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
        CHECK( effect->lpVtbl->SetValue( effect, handles[i], held[i].byte, param_bytes( i ) ) );
        break;
    case PAIR:
        CHECK( effect->lpVtbl->SetFloatArray( effect, handles[i], held[i].f, 2 ) );
        break;
    case QUAD:
    case SOURCE:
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

int main( void )
{
    HRESULT (WINAPI *create_effect)( IDirect3DDevice9 *, const void *, UINT, const D3DXMACRO *, ID3DXInclude *,
                                     DWORD, ID3DXEffectPool *, ID3DXEffect **, ID3DXBuffer ** );
    static struct buffer blob;
    D3DXVECTOR4 recorded;
    D3DXHANDLE block;
    HMODULE module;
    UINT i, k, changes = 0;

    setvbuf( stdout, NULL, _IONBF, 0 );
    if (!(module = LoadLibraryW( L"d3dx9_43.dll" ))) FAIL( "LoadLibrary(d3dx9_43.dll), error %lu", GetLastError() );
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

    /* 2: a bit of each byte in turn. The preshader computes, so its input stays a plain number */
    for (i = 0; i < PARAMS; i++)
    {
        for (k = 0; k < param_bytes( i ); k++, changes++)
        {
            if (i == FLAG) held[i].b = !held[i].b;
            else if (i == SOURCE) held[i].f[k / sizeof(float)] += 1.0f;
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

    /* 6 */
    for (i = 0; i < PARAMS; i++)
    {
        if (param_bytes( i ) > 256) continue;
        set( i );
        commit( 0, params[i].setter, " of the value held" );
    }
    printf( "gw2 test d3dx9_effect: no value a parameter held already was uploaded\n" );

    CHECK( effect->lpVtbl->EndPass( effect ) );
    CHECK( effect->lpVtbl->End( effect ) );
    effect->lpVtbl->Release( effect );
    printf( "gw2 test d3dx9_effect: passed\n" );
    return 0;
}
