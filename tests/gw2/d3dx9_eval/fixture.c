/* gw2 (docs/gw2/adr/0036): d3dx9's prepared evaluation of shader constants (dlls/d3dx9_36/swtor_eval.h),
 * its batches of state manager calls (swtor_manager.h) and its x64 hot setters (swtor_batch_x64.c)
 * against the code they stand in for. run.sh builds effect.c, preshader.c, shader.c and
 * swtor_batch_x64.c with gcc for Linux.
 *
 *   fixture <first seed> <seeds> <operations>
 *   fixture <case>
 *
 * A case is a small effect for one bug of Wine's own code (docs/gw2/adr/0036).
 *
 * Each seed makes eight effects from random parameters, shaders, preshaders and samplers, some of them
 * in a pool, and makes the same random calls on two sets of them. The evaluators of the first set get no
 * plan and look at their samplers in every commit, as before the change, and without a plan there is no
 * batch. An effect has a state manager that RtlIsEcCode() calls x64 code, one it calls ARM64EC code, or
 * none. After each call both sets have to
 * have returned the same and made the same calls on the device and the state manager, in the same order
 * and with the same bytes. A quarter of the seeds each has calls that fail, callbacks that set parameters,
 * replace the state manager, begin or commit a pass or create an effect in the pool, both, or neither.
 *
 * At the end every kind of plan, operation, fallback and end of a batch has to have come up, or the seeds prove too little.
 * Prints "gw2 test d3dx9_eval: passed" and exits 0, or names the first difference and exits 1. */
#include <stdio.h>
#include <stdlib.h>

#define INITGUID /* the interfaces' GUIDs are here */
#include <objbase.h>

/* preshader.c's compare function has the Windows calling convention */
static int WINAPI (*sort_compare)(const void *, const void *);
static int sort_call(const void *a, const void *b) { return sort_compare(a, b); }
static void sort(void *base, size_t count, size_t size, int WINAPI (*compare)(const void *, const void *))
{
    sort_compare = compare;
    if (count)
        (qsort)(base, count, size, sort_call);
}
#define qsort sort
#include PRESHADER /* preshader.c, from run.sh */
#undef qsort
#include "swtor_batch.h"

#define FAIL(...) do { \
        printf("gw2 test d3dx9_eval: failed: "); \
        printf(__VA_ARGS__); \
        printf("\n"); \
        exit(1); \
    } while (0)

HRESULT WINAPI D3DXCreateEffectEx(struct IDirect3DDevice9 *device, const void *data, UINT size, const D3DXMACRO *defines,
        ID3DXInclude *include, const char *skip, DWORD flags, ID3DXEffectPool *pool, ID3DXEffect **effect,
        ID3DXBuffer **errors);

static unsigned long long state;

static unsigned int rnd(unsigned int n)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (unsigned int)((state * 0x2545f4914f6cdd1dull) >> 32) % n;
}

static unsigned int mix(unsigned long long a, unsigned long long b)
{
    unsigned long long x = (a ^ b * 0x9e3779b97f4a7c15ull) * 0xbf58476d1ce4e5b9ull;

    x = (x ^ x >> 31) * 0x94d049bb133111ebull;
    return x >> 32;
}

/* the number types' awkward values and plain ones */
static DWORD number(D3DXPARAMETER_TYPE type)
{
    static const DWORD floats[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x7fc00000, 0x7f800000, 0xff800000, 1,
            0x7fc01234, 0xffc00000, 0x4f000000, 0x3effffff, 0x7f7fffff, 0x00800000, 0x7f801234, 0x40490fdb};
    static const DWORD ints[] = {0x7fffffff, 0x80000000, 1 << 24, (1 << 24) + 1, 65536, 0xffffffff, 0x3f800000, 255};
    float f;
    DWORD v;

    if (type == D3DXPT_BOOL)
        return rnd(8) ? rnd(2) : ints[rnd(ARRAY_SIZE(ints))];
    if (type == D3DXPT_INT)
        return rnd(8) ? rnd(12) - 3 : ints[rnd(ARRAY_SIZE(ints))];
    if (!rnd(8))
        return floats[rnd(ARRAY_SIZE(floats))];
    f = rnd(2) ? (int)rnd(12) - 4.0f : rnd(1 << 20) / 262144.0f - 2.0f;
    memcpy(&v, &f, sizeof(v));
    return v;
}

/* ---- the parameters. Shared ones have the same shape in every effect of a seed */

#define PARAMS 56
#define NUMERIC 48
#define SHARED(i) ((i) % 2)

struct shape
{
    D3DXPARAMETER_CLASS class;
    D3DXPARAMETER_TYPE type;
    UINT rows, columns, elements, members;
    char name[40];
    struct shape *member;
};
static struct shape shapes[PARAMS], members[PARAMS][3];

static void leaf_shape(struct shape *s, const char *name, unsigned int i)
{
    static const D3DXPARAMETER_TYPE types[] = {D3DXPT_FLOAT, D3DXPT_FLOAT, D3DXPT_FLOAT, D3DXPT_FLOAT, D3DXPT_INT, D3DXPT_BOOL};
    static const D3DXPARAMETER_CLASS classes[] = {D3DXPC_SCALAR, D3DXPC_VECTOR, D3DXPC_VECTOR, D3DXPC_MATRIX_ROWS,
            D3DXPC_MATRIX_ROWS, D3DXPC_MATRIX_COLUMNS};

    snprintf(s->name, sizeof(s->name), "%s%u", name, i);
    s->class = classes[rnd(ARRAY_SIZE(classes))];
    s->type = types[rnd(ARRAY_SIZE(types))];
    s->rows = s->class == D3DXPC_SCALAR || s->class == D3DXPC_VECTOR ? 1 : rnd(3) ? 4 : 1 + rnd(4);
    s->columns = s->class == D3DXPC_SCALAR ? 1 : rnd(3) ? 4 : 1 + rnd(4);
    s->elements = rnd(5) ? 0 : 2 + rnd(4);
    s->members = 0;
}

static void make_shapes(void)
{
    unsigned int i, j;

    for (i = 0; i < NUMERIC; ++i)
    {
        leaf_shape(&shapes[i], "p", i);
        if (i % 8 == 7)
        {
            shapes[i].class = D3DXPC_STRUCT;
            shapes[i].type = D3DXPT_VOID;
            shapes[i].rows = shapes[i].columns = 1;
            shapes[i].members = 2 + rnd(2);
            shapes[i].member = members[i];
            for (j = 0; j < shapes[i].members; ++j)
                leaf_shape(&members[i][j], "m", j);
        }
    }
    for (; i < PARAMS; ++i)
    {
        shapes[i] = (struct shape){D3DXPC_OBJECT, D3DXPT_TEXTURE};
        snprintf(shapes[i].name, sizeof(shapes[i].name), "t%u", i);
    }
}

static UINT shape_bytes(const struct shape *s)
{
    UINT i, bytes = 4 * s->rows * s->columns;

    if (s->members)
        for (bytes = i = 0; i < s->members; ++i)
            bytes += shape_bytes(&s->member[i]);
    return bytes * max(s->elements, 1);
}

/* ---- an effect in the format d3dx_parse_effect() reads */

struct buffer
{
    DWORD data[24576];
    UINT count;
};

static UINT put(struct buffer *b, DWORD value)
{
    if (b->count == ARRAY_SIZE(b->data))
        FAIL("an effect is longer than its buffer");
    b->data[b->count] = value;
    return b->count++ * sizeof(DWORD);
}

static UINT put_bytes(struct buffer *b, const void *data, UINT size)
{
    UINT i, start = b->count * sizeof(DWORD);

    for (i = 0; i < size; i += sizeof(DWORD))
    {
        DWORD value = 0;

        memcpy(&value, (const char *)data + i, min(sizeof(value), size - i));
        put(b, value);
    }
    return start;
}

static UINT put_string(struct buffer *b, const char *string)
{
    return put_bytes(b, string, strlen(string) + 1);
}

static UINT put_name(struct buffer *b, const char *name)
{
    UINT start = put(b, strlen(name) + 1);

    put_string(b, name);
    return start;
}

static void put_comment(struct buffer *b, DWORD fourcc, const struct buffer *content)
{
    put(b, (content->count + 1) << 16 | 0xfffe);
    put(b, fourcc);
    put_bytes(b, content->data, content->count * sizeof(DWORD));
}

struct constant
{
    const struct shape *shape;
    D3DXREGISTER_SET set;
    UINT index, count;
    BOOL other_class; /* a matrix the shader wants the other way round */
};

static UINT register_count(const struct shape *s, D3DXREGISTER_SET set, BOOL other_class)
{
    UINT i, count = 1;

    if (s->members)
        for (count = i = 0; i < s->members; ++i)
            count += register_count(&s->member[i], set, other_class);
    else if (set == D3DXRS_BOOL)
        count = s->rows * s->columns;
    else if (s->class == D3DXPC_MATRIX_ROWS || s->class == D3DXPC_MATRIX_COLUMNS)
        count = (s->class == D3DXPC_MATRIX_ROWS) != other_class ? s->rows : s->columns;
    return count * max(s->elements, 1);
}

static UINT put_type(struct buffer *b, const struct shape *s, BOOL other_class)
{
    D3DXPARAMETER_CLASS class = s->class;
    UINT i, start, info = 0, names[3], types[3];

    if (other_class && class == D3DXPC_MATRIX_ROWS)
        class = D3DXPC_MATRIX_COLUMNS;
    else if (other_class && class == D3DXPC_MATRIX_COLUMNS)
        class = D3DXPC_MATRIX_ROWS;
    for (i = 0; i < s->members; ++i)
    {
        names[i] = put_string(b, s->member[i].name);
        types[i] = put_type(b, &s->member[i], other_class);
    }
    for (i = 0; i < s->members; ++i)
    {
        start = put(b, names[i]);
        put(b, types[i]);
        if (!i)
            info = start;
    }
    start = put(b, MAKELONG(class, s->type));
    put(b, MAKELONG(s->rows, s->columns));
    put(b, MAKELONG(max(s->elements, 1), s->members));
    put(b, info);
    return start;
}

static void put_constant_table(struct buffer *b, DWORD version, const struct constant *constants, UINT count)
{
    static struct buffer table;
    UINT i, info = 7, name, type;

    table.count = 0;
    for (i = 0; i < info + 5 * count; ++i)
        put(&table, 0);
    table.data[0] = 7 * sizeof(DWORD);
    table.data[2] = version;
    table.data[3] = count;
    table.data[4] = info * sizeof(DWORD);
    for (i = 0; i < count; ++i, info += 5)
    {
        name = put_string(&table, constants[i].shape->name);
        type = put_type(&table, constants[i].shape, constants[i].other_class);
        table.data[info] = name;
        table.data[info + 1] = MAKELONG(constants[i].set, constants[i].index);
        table.data[info + 2] = constants[i].count;
        table.data[info + 3] = type;
    }
    put_comment(b, MAKEFOURCC('C', 'T', 'A', 'B'), &table);
}

/* An operand of n components in a table of so many registers. Relative addressing goes through the
 * constants' first component. */
static void put_operand(struct buffer *b, UINT n, UINT literals, UINT inputs, UINT temps, BOOL relative)
{
    UINT table, size;

    do table = rnd(3); while (!(size = table == 0 ? literals : table == 1 ? inputs : temps));
    if (relative && inputs && !rnd(4))
    {
        put(b, 1);
        put(b, 2);
        put(b, 0);
        table = 1;
        size = inputs;
    }
    else
        put(b, 0);
    put(b, table == 0 ? 1 : table == 1 ? 2 : 7);
    put(b, rnd(4) ? 4 * rnd(size) + rnd(5 - n) : rnd(4 * size - n + 1));
}

/* The preshader writes float registers from first on, and one register of booleans and of integers. Its inputs
 * are all floats when matching. */
static void put_preshader(struct buffer *b, UINT first, UINT outputs, BOOL matching)
{
    static const struct {UINT code, inputs;} ops[] = {{0x100, 1}, {0x101, 1}, {0x103, 1}, {0x104, 1}, {0x105, 1},
            {0x106, 1}, {0x107, 1}, {0x108, 1}, {0x109, 1}, {0x10a, 1}, {0x10b, 1}, {0x10c, 1}, {0x200, 2}, {0x201, 2},
            {0x202, 2}, {0x203, 2}, {0x204, 2}, {0x205, 2}, {0x206, 2}, {0x208, 2}, {0x300, 3}, {0x500, 2}, {0x70e, 6}, {0x70e, 8}};
    static struct buffer code, literals;
    struct constant inputs[8];
    UINT i, j, op, n, count = rnd(20) ? 1 + rnd(5) : 0, registers = 0, temps = 0, literal_count = 4 * rnd(3), instructions;
    BOOL simple = rnd(4), relative = !rnd(6), whole = rnd(3); /* only whole temporaries, none read before it's set */

    for (i = 0; i < count; ++i)
    {
        UINT p;

        do
        {
            p = rnd(NUMERIC);
            for (j = 0; j < i && inputs[j].shape != &shapes[p]; ++j) ;
        } while (j < i || (simple && (shapes[p].elements || shapes[p].members))
                || (matching && shapes[p].type != D3DXPT_FLOAT));
        inputs[i] = (struct constant){&shapes[p], D3DXRS_FLOAT4, registers, 0, !rnd(3)};
        registers += inputs[i].count = register_count(&shapes[p], D3DXRS_FLOAT4, inputs[i].other_class);
    }
    if (!registers && !literal_count)
        literal_count = 4;

    literals.count = code.count = 0;
    put(&literals, literal_count);
    for (i = 0; i < literal_count; ++i)
    {
        double v = rnd(6) ? (int)rnd(9) - 4 + rnd(4) * 0.3 : rnd(2) ? 0.0 : INFINITY;

        put_bytes(&literals, &v, sizeof(v));
    }
    /* some have more instructions than registers */
    instructions = outputs + rnd(3 * outputs + 4) + (rnd(8) ? 0 : 60);
    put(&code, instructions);
    for (i = 0; i < instructions; ++i)
    {
        /* the last ones write the outputs */
        BOOL output = i >= instructions - outputs;
        UINT table = output ? 4 : rnd(12) ? 7 : 5 + rnd(2), index;

        op = rnd(2) ? 16 + rnd(2) : rnd(ARRAY_SIZE(ops));
        n = ops[op].code == 0x70e || table == 5 ? 1 : 1 + rnd(4);
        if (whole && table == 7)
        {
            op = min(op, 20);
            n = 4;
        }
        put(&code, ops[op].code << 20 | n | (rnd(5) ? 0 : 0x80000000));
        put(&code, ops[op].inputs);
        for (j = 0; j < ops[op].inputs; ++j)
            put_operand(&code, n, literal_count / 4, registers, temps, relative);
        put(&code, 0);
        put(&code, table);
        if (ops[op].code == 0x500)
            n = 1;
        index = output ? first + i - (instructions - outputs) : table == 7 ? rnd(min(temps + 1, 6)) : 0;
        put(&code, table == 5 ? 4 * rnd(3) : 4 * index + rnd(5 - n));
        if (table == 7)
            temps = max(temps, index + 1);
    }
    put(b, 0x46580201);
    put_constant_table(b, 0x46580201, inputs, count);
    put_comment(b, MAKEFOURCC('C', 'L', 'I', 'T'), &literals);
    put_comment(b, MAKEFOURCC('F', 'X', 'L', 'C'), &code);
}

static void put_shader(struct buffer *b, BOOL vs, UINT samplers)
{
    static const struct shape sampler_shapes[] = {{D3DXPC_OBJECT, D3DXPT_SAMPLER2D, 1, 1, 0, 0, "s0"},
            {D3DXPC_OBJECT, D3DXPT_SAMPLER2D, 1, 1, 0, 0, "s1"}};
    static const D3DXREGISTER_SET sets[] = {D3DXRS_FLOAT4, D3DXRS_FLOAT4, D3DXRS_FLOAT4, D3DXRS_FLOAT4, D3DXRS_INT4, D3DXRS_BOOL};
    static struct buffer preshader;
    struct constant constants[NUMERIC + 2];
    /* the preshader has the registers from 0, or some in the middle */
    UINT i, p, count = 0, outputs = rnd(4) ? 1 + rnd(4) : 0, first = rnd(2) * 6, next[3] = {4, 4, 0};
    UINT want = rnd(10) ? 1 + rnd(10) : NUMERIC, start = rnd(NUMERIC);
    BOOL overlap = !rnd(6), matching = rnd(2);
    DWORD version = vs ? D3DVS_VERSION(3, 0) : D3DPS_VERSION(3, 0);

    if (outputs && !first)
        next[2] = outputs;
    for (i = 0; i < want; ++i)
    {
        struct constant *c = &constants[count];

        p = (start + i * 7) % NUMERIC;
        c->shape = &shapes[p];
        if (matching && c->shape->members)
            continue;
        /* half of the shaders have a parameter in registers of its type. Any other matrix rules out a batch */
        c->set = !matching ? sets[rnd(ARRAY_SIZE(sets))] : c->shape->type == D3DXPT_INT ? D3DXRS_INT4
                : c->shape->type == D3DXPT_BOOL ? D3DXRS_BOOL : D3DXRS_FLOAT4;
        c->other_class = !rnd(3);
        c->count = register_count(c->shape, c->set, c->other_class);
        /* fewer registers than the parameter fills */
        if (c->count > 1 && !rnd(4))
            c->count -= 1 + rnd(c->count - 1);
        c->index = next[c->set];
        if (c->set == D3DXRS_FLOAT4 && outputs && !overlap && c->index < first + outputs && c->index + c->count > first)
            c->index = first + outputs;
        /* two in the same registers, where converting a matrix also changes what the other one left */
        if (!matching && c->set != D3DXRS_BOOL && count && c[-1].set == c->set && !rnd(3))
            c->index = c[-1].index;
        next[c->set] = max(next[c->set], c->index + c->count + (rnd(3) ? 0 : 1));
        ++count;
    }
    for (i = 0; i < samplers; ++i)
        constants[count++] = (struct constant){&sampler_shapes[i], D3DXRS_SAMPLER, i, 1};

    put(b, version);
    if (outputs)
    {
        preshader.count = 0;
        put_preshader(&preshader, first, outputs, matching);
        put_comment(b, MAKEFOURCC('P', 'R', 'E', 'S'), &preshader);
    }
    put_constant_table(b, version, constants, count);
    put(b, D3DSIO_END);
}

static UINT put_typedef(struct buffer *b, const struct shape *s)
{
    UINT i, start, name, names[4];

    name = put_name(b, s->name);
    for (i = 0; i < s->members; ++i)
        names[i] = put_name(b, s->member[i].name);
    start = put(b, s->type);
    put(b, s->class);
    put(b, name);
    put(b, 0);
    put(b, s->elements);
    if (s->members)
        put(b, s->members);
    else if (s->class != D3DXPC_OBJECT)
    {
        put(b, s->class == D3DXPC_VECTOR ? s->columns : s->rows);
        put(b, s->class == D3DXPC_VECTOR ? s->rows : s->columns);
    }
    for (i = 0; i < s->members; ++i)
    {
        const struct shape *m = &s->member[i];

        put(b, m->type);
        put(b, m->class);
        put(b, names[i]);
        put(b, 0);
        put(b, m->elements);
        put(b, m->class == D3DXPC_VECTOR ? m->columns : m->rows);
        put(b, m->class == D3DXPC_VECTOR ? m->rows : m->columns);
    }
    return start;
}

enum {VERTEX_SHADER = 0x92, PIXEL_SHADER = 0x93, VERTEX_CONSTANT = 0x98, TEXTURE = 0xa4, ADDRESS_U = 0xa5}; /* in effect.c's state_table */
#define PASSES 3
#define SAMPLERS 2

/* Shared ones only this effect has, so that a pool in use has to grow: the first effect has 32 shared
 * parameters, and that many fit before a pool grows again. */
#define OWN 2
/* All parameters, two samplers, and a technique of three passes with a vertex and a pixel shader each. The
 * last pass has them from two shared parameters, which another effect in the pool makes dirty. */
static void make_effect(struct buffer *b, UINT index)
{
    static const struct shape texture = {D3DXPC_OBJECT, D3DXPT_TEXTURE}, integer = {D3DXPC_SCALAR, D3DXPT_INT, 1, 1},
            vertex = {D3DXPC_OBJECT, D3DXPT_VERTEXSHADER}, pixel = {D3DXPC_OBJECT, D3DXPT_PIXELSHADER},
            sampler = {D3DXPC_OBJECT, D3DXPT_SAMPLER2D}, string = {D3DXPC_OBJECT, D3DXPT_STRING};
    static const char *const shader_names[2] = {"vs", "ps"};
    static struct buffer body, resources, strings, shader;
    UINT i, j, types[PARAMS], values[PARAMS], sampler_type[SAMPLERS], sampler_value[SAMPLERS];
    UINT texture_type, integer_type, string_type, shader_type[2], value[PASSES][2], object = 1, resource_count = 0, tech_name;
    struct shape named = sampler, own = integer, shader_shapes[2] = {vertex, pixel};
    UINT own_type[OWN], shader_param[2], shader_value[2];

    body.count = resources.count = strings.count = 0;
    put(&body, 0);
    tech_name = put_name(&body, "tech0");
    for (i = 0; i < PARAMS; ++i)
    {
        types[i] = put_typedef(&body, &shapes[i]);
        values[i] = body.count * sizeof(DWORD);
        if (i >= NUMERIC)
            put(&body, object++);
        else
            for (j = 0; j < shape_bytes(&shapes[i]); j += sizeof(DWORD))
                put(&body, number(shapes[i].members ? D3DXPT_FLOAT : shapes[i].type));
    }
    texture_type = put_typedef(&body, &texture);
    integer_type = put_typedef(&body, &integer);
    string_type = put_typedef(&body, &string);
    shader_type[0] = put_typedef(&body, &vertex);
    shader_type[1] = put_typedef(&body, &pixel);
    for (i = 0; i < SAMPLERS; ++i)
    {
        /* a texture from a parameter, a state, and now and then a state from a numeric parameter */
        UINT texture_object = put(&body, object), mode = put(&body, 1 + rnd(4)), numeric_object = 0;
        const struct shape *s = NULL;
        const char *names[2] = {shapes[NUMERIC + rnd(PARAMS - NUMERIC)].name};

        ++object;
        for (j = rnd(3) ? NUMERIC : 0; j < NUMERIC && !s; ++j)
            if (shapes[j].class == D3DXPC_SCALAR && shapes[j].type == D3DXPT_INT && !shapes[j].elements)
                s = &shapes[j];
        if (s)
        {
            numeric_object = put(&body, object++);
            names[1] = s->name;
        }
        snprintf(named.name, sizeof(named.name), "s%u", i);
        sampler_type[i] = put_typedef(&body, &named);
        sampler_value[i] = put(&body, s ? 3 : 2);
        put(&body, TEXTURE);
        put(&body, 0);
        put(&body, texture_type);
        put(&body, texture_object);
        put(&body, ADDRESS_U);
        put(&body, 0);
        put(&body, integer_type);
        put(&body, mode);
        if (s)
        {
            put(&body, ADDRESS_U + 1);
            put(&body, 0);
            put(&body, string_type);
            put(&body, numeric_object);
        }
        for (j = 0; j < (s ? 2 : 1); ++j)
        {
            put(&resources, ~0u);
            put(&resources, PARAMS + i);
            put(&resources, ~0u);
            put(&resources, 2 * j);
            put(&resources, 1);
            put(&resources, strlen(names[j]) + 1);
            put_string(&resources, names[j]);
            ++resource_count;
        }
    }
    for (i = 0; i < OWN; ++i)
    {
        snprintf(own.name, sizeof(own.name), "o%u_%u", index, i);
        own_type[i] = put_typedef(&body, &own);
    }
    for (i = 0; i < 2; ++i)
    {
        strcpy(shader_shapes[i].name, shader_names[i]);
        shader_param[i] = put_typedef(&body, &shader_shapes[i]);
        shader_value[i] = put(&body, object++);
    }
    for (i = 0; i < PASSES; ++i)
    {
        for (j = 0; j < 2; ++j)
        {
            value[i][j] = put(&body, object++);
            shader.count = 0;
            put_shader(&shader, !j, j ? 1 + rnd(SAMPLERS) : rnd(SAMPLERS + 1));
            if (i == PASSES - 1)
            {
                put(&strings, body.data[shader_value[j] / sizeof(DWORD)]);
                put(&strings, shader.count * sizeof(DWORD));
                put_bytes(&strings, shader.data, shader.count * sizeof(DWORD));
                put(&resources, 0);
                put(&resources, i);
                put(&resources, ~0u);
                put(&resources, j);
                put(&resources, 1);
                put(&resources, strlen(shader_names[j]) + 1);
                put_string(&resources, shader_names[j]);
                ++resource_count;
                continue;
            }
            put(&resources, 0);
            put(&resources, i);
            put(&resources, ~0u);
            put(&resources, j);
            put(&resources, 0);
            put(&resources, shader.count * sizeof(DWORD));
            put_bytes(&resources, shader.data, shader.count * sizeof(DWORD));
            ++resource_count;
        }
    }

    b->count = 0;
    put(b, 0xfeff0901);
    put(b, body.count * sizeof(DWORD));
    put_bytes(b, body.data, body.count * sizeof(DWORD));
    put(b, PARAMS + SAMPLERS + OWN + 2);
    put(b, 1);
    put(b, 2 * PASSES);
    put(b, object);
    for (i = 0; i < PARAMS + SAMPLERS; ++i)
    {
        put(b, i < PARAMS ? types[i] : sampler_type[i - PARAMS]);
        put(b, i < PARAMS ? values[i] : sampler_value[i - PARAMS]);
        put(b, i < PARAMS && SHARED(i));
        /* Put annotations on parameter 0 so the fuzz also exercises top_level_param == NULL. */
        if (!i)
        {
            put(b, 2);
            put(b, integer_type);
            put(b, 0);
            put(b, types[0]);
            put(b, values[0]);
        }
        else
            put(b, 0);
    }
    for (i = 0; i < OWN; ++i)
    {
        put(b, own_type[i]);
        put(b, 0);
        put(b, 1);
        put(b, 0);
    }
    for (i = 0; i < 2; ++i)
    {
        put(b, shader_param[i]);
        put(b, shader_value[i]);
        put(b, 1);
        put(b, 0);
    }
    put(b, tech_name);
    put(b, 0);
    put(b, PASSES);
    for (i = 0; i < PASSES; ++i)
    {
        put(b, 0);
        put(b, 0);
        put(b, 2);
        for (j = 0; j < 2; ++j)
        {
            put(b, j ? PIXEL_SHADER : VERTEX_SHADER);
            put(b, 0);
            put(b, shader_type[j]);
            put(b, value[i][j]);
        }
    }
    put(b, 2);
    put(b, resource_count);
    put_bytes(b, strings.data, strings.count * sizeof(DWORD));
    put_bytes(b, resources.data, resources.count * sizeof(DWORD));
}

/* ---- the two sets, and the device and state manager of each */

#define EFFECTS 8
#define CALLS 4096

struct call
{
    char who, method;
    UINT start, count;
    HRESULT hr;
    unsigned long long hash;
};

struct object
{
    void *const *vtbl;
    struct set *set;
    UINT id;
};

struct set
{
    struct object device, manager, native_manager, textures[4];
    ID3DXEffectPool *pool;
    ID3DXEffect *effect[EFFECTS];
    D3DXHANDLE block[EFFECTS];
    struct call calls[CALLS];
    UINT call_count, total, depth;
    UINT current, pass; /* the effect of the operation, and its pass */
    BOOL committing, beginning; /* it is CommitChanges(), or BeginPass() */
    const struct d3dx_versions *pool_versions;
};

static struct set sets[2]; /* the original code's, and the plans' */
static BOOL original;
static unsigned int seed, fail_every, callback_every;
static struct buffer blobs[EFFECTS];
static struct {unsigned int calls, failures, callbacks, created, moved;} seen;
/* the calls BeginPass() makes of the state manager that is x64 code, and how often d3dx9 entered x64 code for
 * them, on the set with plans */
static unsigned int x64_calls, x64_entries;
static BOOL in_batch;
static struct set *creating; /* the set that is adding an effect to its pool */
static BOOL early, committing; /* a commit with many calls, where the pool grows at first */
static char moved_in; /* the method whose callback moved the pool's data in this commit */

static void add_effect(struct set *set, UINT i, BOOL pool, UINT manager);
static void set_parameter(ID3DXEffect *effect, struct set *set, D3DXHANDLE handle, UINT p, UINT how, UINT part);
static void set_manager(ID3DXEffect *effect, struct set *set, UINT which);
static DWORD values[1280]; /* the longest parameter is five structs of three times five matrices */

/* More of the calls that set a shader fail or use the effects, since the constants come after them. */
static BOOL often(char method)
{
    return method == 'V' || method == 'P';
}

/* a state manager's callback that uses the effects, the same one in both sets */
static void callback(struct set *set, char method)
{
    unsigned int r = mix(set->total, seed), i, p;
    BOOL grow = early && committing, outer;

    if (!callback_every || set->depth || r % (grow ? 3 : often(method) ? 6 : callback_every))
        return;
    ++set->depth;
    ++seen.callbacks;
    outer = in_batch;
    in_batch = FALSE;
    r = mix(r, 1);
    i = r % EFFECTS;
    for (p = 0; p < EFFECTS && set->effect[i] && (grow || r & 0x100000); ++p)
        i = (i + 1) % EFFECTS;
    if (!set->effect[i] && (grow || !early))
    {
        ULONG64 generation = set->pool_versions ? set->pool_versions->generation : 0;

        ++seen.created;
        add_effect(set, i, TRUE, r >> 8 & 1);
        if (committing && set->pool_versions->generation != generation)
            moved_in = method;
    }
    for (p = r >> 16 & 3; set->effect[i] && p < PARAMS; p += 4)
    {
        D3DXHANDLE cb_handle = (r ^ p) & 1 ? shapes[p].name
                : set->effect[i]->lpVtbl->GetParameterByName(set->effect[i], NULL, shapes[p].name);

        set_parameter(set->effect[i], set, cb_handle, p, mix(r, p) % 24, mix(r, p + 1));
    }
    r = mix(r, 2);
    if (r & 3)
        i = set->current;
    if (set->effect[i])
        switch (r >> 2 & 7)
        {
            case 0: set_manager(set->effect[i], set, r >> 8); break;
            case 1: set->effect[i]->lpVtbl->BeginPass(set->effect[i], (r >> 8) % PASSES); break;
            /* the shaders whose registers the state manager may be getting */
            case 3:
            case 4: set->effect[i]->lpVtbl->BeginPass(set->effect[i], set->pass); break;
            case 2: set->effect[i]->lpVtbl->CommitChanges(set->effect[i]); break;
            default: break;
        }
    in_batch = outer;
    --set->depth;
}

static HRESULT record(void *iface, char method, UINT start, UINT count, const void *data, UINT size)
{
    struct object *object = iface;
    struct set *set = object->set;
    struct call *call = &set->calls[set->call_count];
    const BYTE *bytes = data;
    UINT i, r = mix(++set->total, seed + 1000);

    if (set->call_count == CALLS)
        FAIL("seed %u: an operation made more than %u calls", seed, CALLS);
    ++set->call_count;
    ++seen.calls;
    if (object == &sets[1].manager && set->beginning && !set->depth)
    {
        ++x64_calls;
        x64_entries += !in_batch;
    }
    if (moved_in == method && !set->depth)
    {
        ++seen.moved;
        moved_in = 0;
    }
    call->who = object == &set->manager ? 'm' : object == &set->native_manager ? 'n' : 'd';
    call->method = method;
    call->start = start;
    call->count = count;
    call->hash = 0xcbf29ce484222325ull;
    for (i = 0; i < size; ++i)
        call->hash = (call->hash ^ bytes[i]) * 0x100000001b3ull;
    call->hr = D3D_OK;
    if (fail_every && !(r % (often(method) ? set->depth ? 2 : 6 : fail_every)))
    {
        ++seen.failures;
        call->hr = r & 0x10000 ? E_FAIL : D3DERR_INVALIDCALL;
    }
    i = call->hr;
    if (call->who != 'd')
        callback(set, method);
    return i;
}

static HRESULT WINAPI unexpected(void)
{
    FAIL("d3dx9 called a method the fixture doesn't have");
}
static HRESULT WINAPI ok(void) { return 1; }
static UINT object_id(void *object) { return object ? ((struct object *)object)->id : 0; }

#define CONSTANTS(name, method, type, bytes) \
    static HRESULT WINAPI name(void *iface, UINT start, const type *data, UINT count) \
    { \
        return record(iface, method, start, count, data, count * bytes); \
    }
CONSTANTS(VertexF, 'F', float, 16)
CONSTANTS(VertexI, 'I', int, 16)
CONSTANTS(VertexB, 'B', BOOL, 4)
CONSTANTS(PixelF, 'f', float, 16)
CONSTANTS(PixelI, 'i', int, 16)
CONSTANTS(PixelB, 'b', BOOL, 4)
static HRESULT WINAPI SetVertexShader(void *iface, void *shader) { return record(iface, 'V', 0, 0, NULL, 0); }
static HRESULT WINAPI SetPixelShader(void *iface, void *shader) { return record(iface, 'P', 0, 0, NULL, 0); }
static HRESULT WINAPI SetTexture(void *iface, DWORD unit, void *texture)
{
    return record(iface, 'T', unit, object_id(texture), NULL, 0);
}
static HRESULT WINAPI NativeSetTexture(void *iface, DWORD unit, void *texture)
{
    return SetTexture(iface, unit, texture);
}
static HRESULT WINAPI SetSamplerState(void *iface, DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value)
{
    return record(iface, 'S', sampler << 8 | type, value, NULL, 0);
}

/* what tells d3dx9 a state manager's kind */
BOOLEAN WINAPI RtlIsEcCode(ULONG_PTR address)
{
    return address == (ULONG_PTR)NativeSetTexture;
}

static void *object_vtbl[8] = {unexpected, ok, ok, ok, ok, ok, ok, ok};
static struct object shader_object = {object_vtbl};

static HRESULT WINAPI CreateShader(void *iface, const DWORD *code, void **out)
{
    *out = &shader_object;
    return D3D_OK;
}
static HRESULT WINAPI BeginStateBlock(void *iface) { return record(iface, '[', 0, 0, NULL, 0); }
static HRESULT WINAPI EndStateBlock(void *iface, void **out)
{
    *out = &shader_object;
    return record(iface, ']', 0, 0, NULL, 0) & 0;
}

static D3DSURFACE_DESC test_backbuffer = { .Format = D3DFMT_X8R8G8B8, .Type = D3DRTYPE_SURFACE, .Width = 1920, .Height = 1080 };
static HRESULT WINAPI SurfaceGetDesc(void *iface, D3DSURFACE_DESC *desc)
{
    *desc = test_backbuffer;
    return D3D_OK;
}
static HRESULT WINAPI DeviceGetBackBuffer(void *iface, UINT chain, UINT index, D3DBACKBUFFER_TYPE type, void **out)
{
    static void *surface_vtbl[sizeof(IDirect3DSurface9Vtbl) / sizeof(void *)];
    static struct object surface = {surface_vtbl};
    UINT i;

    if (!surface_vtbl[0])
    {
        for (i = 0; i < ARRAY_SIZE(surface_vtbl); ++i)
            surface_vtbl[i] = unexpected;
        surface_vtbl[offsetof(IDirect3DSurface9Vtbl, Release) / sizeof(void *)] = ok;
        surface_vtbl[offsetof(IDirect3DSurface9Vtbl, GetDesc) / sizeof(void *)] = SurfaceGetDesc;
    }
    *out = &surface;
    return D3D_OK;
}

#define COMMON(vtbl, type) \
    vtbl[offsetof(type, AddRef) / sizeof(void *)] = ok; \
    vtbl[offsetof(type, Release) / sizeof(void *)] = ok; \
    vtbl[offsetof(type, SetVertexShader) / sizeof(void *)] = SetVertexShader; \
    vtbl[offsetof(type, SetPixelShader) / sizeof(void *)] = SetPixelShader; \
    vtbl[offsetof(type, SetVertexShaderConstantF) / sizeof(void *)] = VertexF; \
    vtbl[offsetof(type, SetVertexShaderConstantI) / sizeof(void *)] = VertexI; \
    vtbl[offsetof(type, SetVertexShaderConstantB) / sizeof(void *)] = VertexB; \
    vtbl[offsetof(type, SetPixelShaderConstantF) / sizeof(void *)] = PixelF; \
    vtbl[offsetof(type, SetPixelShaderConstantI) / sizeof(void *)] = PixelI; \
    vtbl[offsetof(type, SetPixelShaderConstantB) / sizeof(void *)] = PixelB; \
    vtbl[offsetof(type, SetTexture) / sizeof(void *)] = SetTexture; \
    vtbl[offsetof(type, SetSamplerState) / sizeof(void *)] = SetSamplerState

static void init_set(struct set *set)
{
    static void *device[sizeof(IDirect3DDevice9Vtbl) / sizeof(void *)];
    static void *manager[sizeof(ID3DXEffectStateManagerVtbl) / sizeof(void *)];
    static void *native_manager[ARRAY_SIZE(manager)];
    UINT i;

    for (i = 0; i < ARRAY_SIZE(device); ++i)
        device[i] = unexpected;
    for (i = 0; i < ARRAY_SIZE(manager); ++i)
        manager[i] = unexpected;
    COMMON(device, IDirect3DDevice9Vtbl);
    COMMON(manager, ID3DXEffectStateManagerVtbl);
    memcpy(native_manager, manager, sizeof(manager));
    native_manager[offsetof(ID3DXEffectStateManagerVtbl, SetTexture) / sizeof(void *)] = NativeSetTexture;
    device[offsetof(IDirect3DDevice9Vtbl, CreateVertexShader) / sizeof(void *)] = CreateShader;
    device[offsetof(IDirect3DDevice9Vtbl, CreatePixelShader) / sizeof(void *)] = CreateShader;
    device[offsetof(IDirect3DDevice9Vtbl, BeginStateBlock) / sizeof(void *)] = BeginStateBlock;
    device[offsetof(IDirect3DDevice9Vtbl, EndStateBlock) / sizeof(void *)] = EndStateBlock;
    device[offsetof(IDirect3DDevice9Vtbl, GetBackBuffer) / sizeof(void *)] = DeviceGetBackBuffer;

    memset(set, 0, sizeof(*set));
    set->device = (struct object){device, set};
    set->manager = (struct object){manager, set};
    set->native_manager = (struct object){native_manager, set};
    for (i = 0; i < ARRAY_SIZE(set->textures); ++i)
        set->textures[i] = (struct object){object_vtbl, set, i + 1};
    if (D3DXCreateEffectPool(&set->pool) != D3D_OK)
        FAIL("D3DXCreateEffectPool");
}

/* ---- the linker sends d3dx9's evaluators through here */

static unsigned int kinds[PLAN_PRESHADER + 1], op_kinds[PLAN_OP_CALL + 1], ops_seen[ARRAY_SIZE(pres_op_info)];
static struct {unsigned int plans, pure, impure, overlap, interpreted, no_plan, simple, other;} coverage;

/* how the batches ended: with all calls made, or at the shader, a constant or a sampler, which failed or
 * changed something, and how many calls of each method they had */
enum batch_part {AT_SHADER, AT_CONSTANT, AT_SAMPLER, BATCH_PARTS};
static struct {unsigned int complete, failed[BATCH_PARTS], changed[BATCH_PARTS], nested, commit, longest, too_long;} batches;

HRESULT __real_d3dx_create_param_eval(struct d3dx_parameters_store *parameters, void *byte_code, unsigned int size,
        D3DXPARAMETER_TYPE type, struct d3dx_param_eval **out, struct d3dx_versions *versions,
        const char **skip, unsigned int skip_count);
HRESULT __wrap_d3dx_create_param_eval(struct d3dx_parameters_store *parameters, void *byte_code, unsigned int size,
        D3DXPARAMETER_TYPE type, struct d3dx_param_eval **out, struct d3dx_versions *versions,
        const char **skip, unsigned int skip_count)
{
    HRESULT hr = __real_d3dx_create_param_eval(parameters, byte_code, size, type, out, versions, skip, skip_count);

    if (creating)
        creating->pool_versions = versions;
    if (SUCCEEDED(hr) && *out && original)
    {
        (*out)->plan_tried = TRUE;
        (*out)->samplers = SAMPLERS_OTHER;
    }
    return hr;
}

void __real_d3dx_free_param_eval(struct d3dx_param_eval *peval);
void __wrap_d3dx_free_param_eval(struct d3dx_param_eval *peval)
{
    struct eval_plan *plan;
    unsigned int i;

    if (peval && !original && peval->plan_tried)
    {
        coverage.simple += peval->samplers == SAMPLERS_SIMPLE;
        coverage.other += peval->samplers == SAMPLERS_OTHER;
        if ((plan = peval->plan))
        {
            ++coverage.plans;
            batches.too_long += plan->repeatable && 1 + plan->run_count + peval->sampler_call_count > BATCH_MAX_CALLS;
            for (i = 0; i < plan->set_count; ++i)
                ++kinds[plan->sets[i].kind];
            for (i = 0; i < plan->op_count; ++i)
            {
                const struct plan_op *op = &plan->ops[i];

                /* the loop reads all three before it looks at the kind */
                if (max(op->a, max(op->b, op->c)) >= (double *)plan->ranges - plan->regs)
                    FAIL("an operand of operation %u is outside the plan's registers", i);
                ++op_kinds[op->kind];
                ++ops_seen[plan->ops[i].op];
            }
            for (i = 1; i < plan->set_count; ++i)
                coverage.overlap += plan->ranges[i].table == plan->ranges[i - 1].table
                        && plan->ranges[i].start < plan->ranges[i - 1].start + plan->ranges[i - 1].count
                        && plan->op_count;
            coverage.pure += plan->op_count && plan->pure;
            coverage.impure += plan->op_count && !plan->pure;
            coverage.interpreted += peval->pres.ins_count && !plan->op_count;
        }
        else
            ++coverage.no_plan;
    }
    __real_d3dx_free_param_eval(peval);
}

static unsigned int batch_methods[sizeof(ID3DXEffectStateManagerVtbl) / sizeof(void *)];

static unsigned long long hash_registers(const struct d3dx_regstore *rs)
{
    unsigned long long hash = 0xcbf29ce484222325ull;
    unsigned int table, i;

    for (table = PRES_REGTAB_OCONST; table <= PRES_REGTAB_OICONST; ++table)
        for (i = 0; i < get_offset_reg(table, rs->table_sizes[table]); ++i)
            hash = (hash ^ ((const DWORD *)rs->tables[table])[i]) * 0x100000001b3ull;
    return hash;
}

/* What d3dx9 does when the shader's own call stops a batch. The seeds seldom have that with a shader where
 * it would matter, so I do it before each batch. */
static void evaluate_again(const struct manager_batch *batch)
{
    struct d3dx_param_eval *peval = CONTAINING_RECORD(batch->evaluated[1], struct d3dx_param_eval, shader_inputs.update_version);
    unsigned long long hash = hash_registers(&peval->pres.regs);
    struct eval_plan *plan = peval->plan;
    UINT64 dirty;

    if ((dirty = plan_dirty(plan->pres_versions, plan->pres_count, peval->pres.inputs.update_version)))
        plan_preshader(plan, &peval->pres, dirty);
    plan_stage_dirty(plan, peval, plan_dirty(plan->versions, plan->set_count, peval->shader_inputs.update_version));
    if (hash_registers(&peval->pres.regs) != hash)
        FAIL("seed %u: a shader in a batch has other constants when they are evaluated again", seed);
}

unsigned int CDECL __real_d3dx_run_manager_batch(ID3DXEffectStateManager *manager, const struct manager_batch *batch,
        HRESULT *hr);
unsigned int CDECL __wrap_d3dx_run_manager_batch(ID3DXEffectStateManager *manager, const struct manager_batch *batch,
        HRESULT *hr)
{
    struct set *set = ((struct object *)manager)->set;
    unsigned int i, done;
    enum batch_part part;
    SIZE_T method;

    if (set != &sets[1] || manager != (void *)&set->manager)
        FAIL("a batch for a state manager that isn't x64 code");
    for (i = 0; i < batch->count; ++i)
        ++batch_methods[batch->calls[i].method / sizeof(void *)];
    batches.nested += !!set->depth;
    batches.commit += set->committing && !set->depth;
    batches.longest = max(batches.longest, batch->count);
    evaluate_again(batch);
    x64_entries += set->beginning && !set->depth;
    in_batch = TRUE;
    done = __real_d3dx_run_manager_batch(manager, batch, hr);
    in_batch = FALSE;
    if (done == batch->count)
    {
        ++batches.complete;
        return done;
    }
    method = batch->calls[done].method;
    part = !done ? AT_SHADER : method == offsetof(ID3DXEffectStateManagerVtbl, SetTexture)
            || method == offsetof(ID3DXEffectStateManagerVtbl, SetSamplerState) ? AT_SAMPLER : AT_CONSTANT;
    ++(FAILED(*hr) ? batches.failed : batches.changed)[part];
    return done;
}

/* ---- the linker sends the x64 setters and their native fallbacks through here */

enum x64_setter_kind {SETTER_INT, SETTER_FLOAT, SETTER_VECTOR, SETTER_MATRIX, X64_SETTER_COUNT};
static struct {unsigned int total[X64_SETTER_COUNT], fallback[X64_SETTER_COUNT];} x64_setters;
static BOOL in_x64_setter;

#define WRAP_SETTER(name, kind, arg_type) \
    HRESULT WINAPI __real_d3dx_effect_##name(ID3DXEffect *iface, D3DXHANDLE parameter, arg_type val); \
    HRESULT WINAPI __wrap_d3dx_effect_##name(ID3DXEffect *iface, D3DXHANDLE parameter, arg_type val) \
    { \
        if (in_x64_setter) \
            ++x64_setters.fallback[kind]; \
        return __real_d3dx_effect_##name(iface, parameter, val); \
    } \
    HRESULT WINAPI __real_d3dx_effect_##name##_x64(ID3DXEffect *iface, D3DXHANDLE parameter, arg_type val); \
    HRESULT WINAPI __wrap_d3dx_effect_##name##_x64(ID3DXEffect *iface, D3DXHANDLE parameter, arg_type val) \
    { \
        HRESULT hr; \
        if (original) \
            return __real_d3dx_effect_##name(iface, parameter, val); \
        ++x64_setters.total[kind]; \
        in_x64_setter = TRUE; \
        hr = __real_d3dx_effect_##name##_x64(iface, parameter, val); \
        in_x64_setter = FALSE; \
        return hr; \
    }

WRAP_SETTER(SetInt, SETTER_INT, INT)
WRAP_SETTER(SetFloat, SETTER_FLOAT, float)
WRAP_SETTER(SetVector, SETTER_VECTOR, const D3DXVECTOR4 *)
WRAP_SETTER(SetMatrix, SETTER_MATRIX, const D3DXMATRIX *)
#undef WRAP_SETTER

/* ---- the calls */

/* half the time the one that is x64 code */
static void set_manager(ID3DXEffect *effect, struct set *set, UINT which)
{
    struct object *const managers[] = {&set->manager, &set->manager, &set->native_manager, NULL};

    effect->lpVtbl->SetStateManager(effect, (ID3DXEffectStateManager *)managers[which % ARRAY_SIZE(managers)]);
}

/* manager: 0 is none, 1 or 2 the one that is x64 code, 3 the other */
static void add_effect(struct set *set, UINT i, BOOL pool, UINT manager)
{
    HRESULT hr;

    original = set == &sets[0];
    creating = pool ? set : NULL;
    hr = D3DXCreateEffectEx((IDirect3DDevice9 *)&set->device, blobs[i].data, blobs[i].count * sizeof(DWORD), NULL, NULL,
            NULL, 0, pool ? set->pool : NULL, &set->effect[i], NULL);
    creating = NULL;
    if (hr != D3D_OK)
        FAIL("seed %u: creating effect %u returned %#x", seed, i, (unsigned int)hr);
    set->block[i] = NULL;
    if (manager)
        set_manager(set->effect[i], set, manager - 1);
}

static HRESULT set_result;

/* handle is a name or a handle of parameter p of shapes. how picks the setter, and part a member or an element. */
static void set_parameter(ID3DXEffect *effect, struct set *set, D3DXHANDLE handle, UINT p, UINT how, UINT part)
{
    const ID3DXEffectVtbl *vtbl = effect->lpVtbl;
    const struct shape *s = &shapes[p];
    UINT bytes = shape_bytes(s), elements = max(s->elements, 1);
    HRESULT hr;

    if (p >= NUMERIC)
    {
        set_result = vtbl->SetTexture(effect, handle, part % 5 == 4 ? NULL
                : (IDirect3DBaseTexture9 *)&set->textures[part % 5]);
        return;
    }
    if (s->elements && part & 1)
    {
        handle = vtbl->GetParameterElement(effect, handle, part / 2 % s->elements);
        bytes /= elements;
        elements = 1;
    }
    if (s->members && part & 2 && elements == 1 && !(s->elements && !(part & 1)))
    {
        s = &s->member[part / 16 % s->members];
        handle = vtbl->GetParameterByName(effect, handle, s->name);
        bytes = shape_bytes(s);
        elements = max(s->elements, 1);
    }
    if (how == 20)
        hr = vtbl->SetInt(effect, handle, (INT)values[0]);
    else if (how == 21)
        hr = vtbl->SetFloat(effect, handle, *(float *)values);
    else if (how == 22)
        hr = vtbl->SetVector(effect, handle, (D3DXVECTOR4 *)values);
    else if (how == 23)
        hr = vtbl->SetMatrix(effect, handle, (D3DXMATRIX *)values);
    else if (how < 3 || s->members)
        hr = vtbl->SetValue(effect, handle, values, bytes);
    else if (how == 3)
        hr = vtbl->SetRawValue(effect, handle, values, 0, bytes);
    else if (s->class == D3DXPC_SCALAR)
        switch (how % 5)
        {
            case 0: hr = vtbl->SetBool(effect, handle, values[0]); break;
            case 1: hr = vtbl->SetInt(effect, handle, values[0] % 1000); break;
            case 2: hr = vtbl->SetFloat(effect, handle, *(float *)values); break;
            case 3: hr = vtbl->SetIntArray(effect, handle, (int *)values, elements); break;
            default: hr = vtbl->SetFloatArray(effect, handle, (float *)values, elements); break;
        }
    else if (s->class == D3DXPC_VECTOR)
        switch (how % 4)
        {
            case 0: hr = vtbl->SetVector(effect, handle, (D3DXVECTOR4 *)values); break;
            case 1: hr = vtbl->SetVectorArray(effect, handle, (D3DXVECTOR4 *)values, elements); break;
            case 2: hr = vtbl->SetBoolArray(effect, handle, (BOOL *)values, bytes / 4); break;
            default: hr = vtbl->SetFloatArray(effect, handle, (float *)values, bytes / 4); break;
        }
    else
        switch (how % 4)
        {
            case 0: hr = vtbl->SetMatrix(effect, handle, (D3DXMATRIX *)values); break;
            case 1: hr = vtbl->SetMatrixTranspose(effect, handle, (D3DXMATRIX *)values); break;
            case 2: hr = vtbl->SetMatrixArray(effect, handle, (D3DXMATRIX *)values, elements); break;
            default: hr = vtbl->SetMatrixTransposeArray(effect, handle, (D3DXMATRIX *)values, elements); break;
        }
    set_result = hr;
}

enum operation {SET, BEGIN, BEGIN_PASS, COMMIT, END_PASS, END, RECORD, RECORD_END, APPLY, MANAGER, CLONE, RELEASE, OPERATIONS};

struct step
{
    enum operation op;
    UINT effect, p, how, part, r;
    BOOL early;
};

static HRESULT run_step(struct set *set, const struct step *step)
{
    ID3DXEffect *effect = set->effect[step->effect], *clone;
    D3DXHANDLE handle, block;
    HRESULT hr;
    UINT p;

    original = set == &sets[0];
    set->current = step->effect;
    set->committing = step->op == COMMIT;
    set->beginning = step->op == BEGIN_PASS;
    early = step->early;
    if (!effect)
    {
        /* with callbacks, at first only the callbacks add to the first effect, so that the pool grows in one */
        if (step->early && callback_every ? step->effect : step->r >> 3 & 7)
            return D3D_OK;
        add_effect(set, step->effect, step->r & 1 || step->early, step->r >> 1 & 3);
        return D3D_OK;
    }
    switch (step->op)
    {
        case SET:
        {
            if (!(step->r & 0x3f))
            {
                /* Exercise NULL handle, unknown names, and annotations on the 4 hot setters. */
                D3DXHANDLE h = NULL;
                switch (step->r >> 6 & 3)
                {
                    case 0: h = NULL; break;
                    case 1: h = "no_such_param"; break;
                    case 2: h = effect->lpVtbl->GetAnnotation(effect, effect->lpVtbl->GetParameter(effect, NULL, 0), 0); break;
                    default: h = effect->lpVtbl->GetAnnotation(effect, effect->lpVtbl->GetParameter(effect, NULL, 0), 1); break;
                }
                switch (step->how & 3)
                {
                    case 0: return effect->lpVtbl->SetInt(effect, h, (INT)values[0]);
                    case 1: return effect->lpVtbl->SetFloat(effect, h, *(float *)values);
                    case 2: return effect->lpVtbl->SetVector(effect, h, !h && (step->part & 1) ? NULL : (D3DXVECTOR4 *)values);
                    default: return effect->lpVtbl->SetMatrix(effect, h, !h && (step->part & 1) ? NULL : (D3DXMATRIX *)values);
                }
            }
            /* by name at any alignment, with nothing behind it, or by handle */
            char *buffer = malloc(step->r % 4 + strlen(shapes[step->p].name) + 1), *name = buffer + step->r % 4;

            strcpy(name, shapes[step->p].name);
            handle = !(step->r & 48) ? name : effect->lpVtbl->GetParameterByName(effect, NULL, name);
            set_parameter(effect, set, handle, step->p, step->how, step->part);
            free(buffer);
            return set_result;
        }
        case BEGIN: return effect->lpVtbl->Begin(effect, NULL, step->r % 5 ? D3DXFX_DONOTSAVESTATE : 0);
        case BEGIN_PASS: return effect->lpVtbl->BeginPass(effect, set->pass = step->r % PASSES);
        case COMMIT:
            /* only between two calls does a plan look whether the pool moved */
            if ((committing = step->early && callback_every && !(step->r & 7)))
                for (p = 0; p < NUMERIC; ++p)
                    set_parameter(effect, set, shapes[p].name, p, step->how, 0);
            hr = effect->lpVtbl->CommitChanges(effect);
            committing = FALSE;
            moved_in = 0;
            return hr;
        case END_PASS: return effect->lpVtbl->EndPass(effect);
        case END: return effect->lpVtbl->End(effect);
        case RECORD: return effect->lpVtbl->BeginParameterBlock(effect);
        case RECORD_END:
            if (!(block = effect->lpVtbl->EndParameterBlock(effect)))
                return E_FAIL;
            if (set->block[step->effect])
                effect->lpVtbl->DeleteParameterBlock(effect, set->block[step->effect]);
            set->block[step->effect] = block;
            return D3D_OK;
        case APPLY:
            block = set->block[step->effect];
            return block ? effect->lpVtbl->ApplyParameterBlock(effect, block) : D3D_OK;
        case MANAGER:
            set_manager(effect, set, step->r);
            return D3D_OK;
        case CLONE:
            if (FAILED(hr = effect->lpVtbl->CloneEffect(effect, (IDirect3DDevice9 *)&set->device, &clone)))
                return hr;
            effect->lpVtbl->Release(effect);
            set->effect[step->effect] = clone;
            set->block[step->effect] = NULL;
            return D3D_OK;
        case RELEASE:
            effect->lpVtbl->Release(effect);
            set->effect[step->effect] = NULL;
            return D3D_OK;
        default:
            return E_NOTIMPL;
    }
}

static void print_call(const char *who, const struct call *call)
{
    printf("  %s: %c%c start %u count %u hash %016llx result %#x\n", who, call->who, call->method, call->start, call->count,
            call->hash, (unsigned int)call->hr);
}

static void run_seed(unsigned int operations)
{
    static const char *const op_names[] = {"set", "Begin", "BeginPass", "CommitChanges", "EndPass", "End", "BeginParameterBlock",
            "EndParameterBlock", "ApplyParameterBlock", "SetStateManager", "clone", "release"};
    struct progress {BOOL started, pass;} in_pass[EFFECTS] = {{FALSE}};
    UINT i, j, last = 0;
    HRESULT hr[2];

    state = seed * 0x9e3779b97f4a7c15ull | 1;
    fail_every = seed & 1 ? 30 : 0;
    callback_every = seed & 2 ? 25 : 0;
    make_shapes();
    for (i = 0; i < EFFECTS; ++i)
        make_effect(&blobs[i], i);
    for (i = 0; i < 2; ++i)
        init_set(&sets[i]);

    for (i = 0; i < operations; ++i)
    {
        /* mostly sets and commits, as in a frame */
        UINT r = rnd(1000);
        struct step step = {SET, rnd(4) ? last : rnd(EFFECTS), rnd(PARAMS), rnd(24), rnd(256), rnd(1 << 16), i < operations / 2};

        step.op = r < 460 ? SET : r < 800 ? COMMIT : r < 840 ? BEGIN : r < 930 ? END_PASS : r < 940 ? END
                : r < 950 ? RECORD : r < 965 ? RECORD_END : r < 980 ? APPLY : r < 988 ? MANAGER : r < 994 ? CLONE : RELEASE;
        if (step.op == COMMIT && sets[0].effect[step.effect])
        {
            const struct progress *active = &in_pass[step.effect];

            step.op = !active->started ? BEGIN : !active->pass ? BEGIN_PASS : COMMIT;
        }
        last = step.effect;
        if (rnd(4))
            for (j = 0; j < ARRAY_SIZE(values); ++j)
                values[j] = number(step.p < NUMERIC && !shapes[step.p].members ? shapes[step.p].type : D3DXPT_FLOAT);
        for (j = 0; j < 2; ++j)
        {
            sets[j].call_count = 0;
            hr[j] = run_step(&sets[j], &step);
        }
        for (j = 0; j < min(sets[0].call_count, sets[1].call_count); ++j)
            if (memcmp(&sets[0].calls[j], &sets[1].calls[j], sizeof(struct call)))
                break;
        if (step.op == BEGIN || step.op == END || step.op == CLONE || step.op == RELEASE)
            in_pass[step.effect] = (struct progress){step.op == BEGIN};
        else if (step.op == BEGIN_PASS || step.op == END_PASS)
            in_pass[step.effect].pass = step.op == BEGIN_PASS;
        if (hr[0] != hr[1] || j != sets[0].call_count || j != sets[1].call_count)
        {
            printf("seed %u, operation %u, %s of effect %u: call %u of %u and %u\n", seed, i, op_names[step.op], step.effect,
                    j, sets[0].call_count, sets[1].call_count);
            if (j < sets[0].call_count)
                print_call("the original code", &sets[0].calls[j]);
            if (j < sets[1].call_count)
                print_call("with a plan", &sets[1].calls[j]);
            FAIL("the results are %#x and %#x", (unsigned int)hr[0], (unsigned int)hr[1]);
        }
        /* Read back the modified numeric parameter periodically to catch silent write corruption even before commit. */
        if (step.op == SET && step.p < NUMERIC && !(step.r & 3) && sets[0].effect[step.effect] && sets[1].effect[step.effect])
        {
            static DWORD readback[2][1280];
            UINT bytes = shape_bytes(&shapes[step.p]);
            HRESULT r0, r1;

            memset(readback, 0x5a, sizeof(readback));
            r0 = sets[0].effect[step.effect]->lpVtbl->GetValue(sets[0].effect[step.effect], shapes[step.p].name, readback[0], bytes);
            r1 = sets[1].effect[step.effect]->lpVtbl->GetValue(sets[1].effect[step.effect], shapes[step.p].name, readback[1], bytes);
            if (r0 != r1 || (r0 == D3D_OK && memcmp(readback[0], readback[1], bytes)))
                FAIL("seed %u, operation %u: GetValue(%s) differed (%#x vs %#x)",
                        seed, i, shapes[step.p].name, (unsigned int)r0, (unsigned int)r1);
        }
    }
    for (i = 0; i < 2; ++i)
    {
        original = !i;
        for (j = 0; j < EFFECTS; ++j)
            if (sets[i].effect[j])
                sets[i].effect[j]->lpVtbl->Release(sets[i].effect[j]);
        sets[i].pool->lpVtbl->Release(sets[i].pool);
    }
}

/* ---- the cases */

#define CASE_FLOATS 9

/* A pass that sets a vertex shader with the constant c, or without one sets the value to a state. */
struct small
{
    struct shape param; /* of floats, all 1 */
    struct constant c;
    BOOL preshader; /* moves c0 to oc0 and has no literals */
    UINT state;
    const char *skip;
};

static void make_small(struct buffer *b, const struct small *small)
{
    static const struct shape texture = {D3DXPC_OBJECT, D3DXPT_TEXTURE, 0, 0, 0, 0, "t"}, vertex = {D3DXPC_OBJECT, D3DXPT_VERTEXSHADER};
    static const DWORD move[] = {1, 0x10000004, 1, 0, 2, 0, 0, 4, 0};
    static const float ones[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    static struct buffer body, shader, preshader, code;
    UINT type, value, texture_type, texture_value, state_type, state_value;

    body.count = shader.count = preshader.count = code.count = b->count = 0;
    put(&body, 0);
    type = put_typedef(&body, &small->param);
    value = put_bytes(&body, ones, shape_bytes(&small->param));
    texture_type = put_typedef(&body, &texture);
    texture_value = put(&body, 1);
    state_type = small->state ? type : put_typedef(&body, &vertex);
    state_value = small->state ? value : put(&body, 2);

    if (small->preshader)
    {
        put(&preshader, 0x46580201);
        put_constant_table(&preshader, 0x46580201, &small->c, 1);
        put_bytes(&code, move, sizeof(move));
        put_comment(&preshader, MAKEFOURCC('F', 'X', 'L', 'C'), &code);
    }
    if (!small->state)
    {
        put(&shader, D3DVS_VERSION(3, 0));
        if (small->preshader)
            put_comment(&shader, MAKEFOURCC('P', 'R', 'E', 'S'), &preshader);
        put_constant_table(&shader, D3DVS_VERSION(3, 0), &small->c, !small->preshader);
        put(&shader, D3DSIO_END);
    }

    put(b, 0xfeff0901);
    put(b, body.count * sizeof(DWORD));
    put_bytes(b, body.data, body.count * sizeof(DWORD));
    {
        const DWORD rest[] = {2, 1, 1, 3, /* parameters, techniques, shaders, objects */
                type, value, 0, 0, texture_type, texture_value, 0, 0,
                0, 0, 1, /* the technique */
                0, 0, 1, small->state ? small->state : VERTEX_SHADER, 0, state_type, state_value, /* its pass */
                0, !small->state}; /* strings, resources */
        const DWORD resource[] = {0, 0, ~0u, 0, 0, shader.count * sizeof(DWORD)};

        put_bytes(b, rest, sizeof(rest));
        if (!small->state)
        {
            put_bytes(b, resource, sizeof(resource));
            put_bytes(b, shader.data, shader.count * sizeof(DWORD));
        }
    }
}

static ID3DXEffect *create_small(struct set *set, const struct small *small)
{
    ID3DXEffect *effect;
    HRESULT hr;

    make_small(&blobs[0], small);
    hr = D3DXCreateEffectEx((IDirect3DDevice9 *)&set->device, blobs[0].data, blobs[0].count * sizeof(DWORD), NULL, NULL,
            small->skip, 0, NULL, &effect, NULL);
    if (hr != D3D_OK)
        FAIL("creating the effect returned %#x", (unsigned int)hr);
    return effect;
}

static UINT uploaded_start, uploaded_count;
static DWORD uploaded[4 * CASE_FLOATS];
static HRESULT WINAPI keep_floats(void *iface, UINT start, const float *data, UINT count)
{
    uploaded_start = start;
    memcpy(uploaded, data, (uploaded_count = 4 * count) * sizeof(DWORD));
    return D3D_OK;
}
static HRESULT WINAPI keep_bools(void *iface, UINT start, const BOOL *data, UINT count)
{
    uploaded_start = start;
    memcpy(uploaded, data, (uploaded_count = count) * sizeof(DWORD));
    return D3D_OK;
}

/* The pass has to upload these numbers from register 0 on. */
static void check_upload(struct set *set, const struct small *small, const DWORD *expected, UINT count)
{
    ID3DXEffect *effect = create_small(set, small);
    UINT i;

    uploaded_count = 0;
    if (effect->lpVtbl->Begin(effect, NULL, D3DXFX_DONOTSAVESTATE) != D3D_OK || effect->lpVtbl->BeginPass(effect, 0) != D3D_OK)
        FAIL("the pass didn't begin");
    if (uploaded_start || uploaded_count != count)
        FAIL("%u numbers from register %u went up, not %u from 0", uploaded_count, uploaded_start, count);
    for (i = 0; i < count; ++i)
        if (uploaded[i] != expected[i])
            FAIL("number %u of %u is %#x, not %#x", i, count, (unsigned int)uploaded[i], (unsigned int)expected[i]);
    effect->lpVtbl->EndPass(effect);
    effect->lpVtbl->End(effect);
    effect->lpVtbl->Release(effect);
}

#define ONE 0x3f800000
#define FLOATS(class, rows, columns, elements) {class, D3DXPT_FLOAT, rows, columns, elements, 0, "p"}

static int run_case(const char *name)
{
    static const struct shape scalar = FLOATS(D3DXPC_SCALAR, 1, 1, 0), nine = FLOATS(D3DXPC_SCALAR, 1, 1, 9),
            vector = FLOATS(D3DXPC_VECTOR, 1, 4, 0), vectors = FLOATS(D3DXPC_VECTOR, 1, 4, 2),
            shorter = FLOATS(D3DXPC_VECTOR, 1, 3, 2), matrix = FLOATS(D3DXPC_MATRIX_ROWS, 2, 2, 0);
    static const DWORD bools[] = {1, 1, 1, 1, 1, 1}, first[12] = {ONE}, first_vector[12] = {ONE, ONE, ONE, ONE},
            all[4] = {ONE, ONE, ONE, ONE};
    void **vtbl;
    UINT i;

    for (i = 0; i < 2; ++i)
    {
        struct set *set = &sets[i];
        ID3DXEffect *effect, *clone;
        D3DXHANDLE block;

        original = !i;
        init_set(set);
        vtbl = (void **)set->device.vtbl;
        vtbl[offsetof(IDirect3DDevice9Vtbl, SetVertexShaderConstantF) / sizeof(void *)] = keep_floats;
        vtbl[offsetof(IDirect3DDevice9Vtbl, SetVertexShaderConstantB) / sizeof(void *)] = keep_bools;

        if (!strcmp(name, "bool-vector")) /* floats in fewer boolean registers than they have components */
        {
            check_upload(set, &(struct small){vector, {&vector, D3DXRS_BOOL, 0, 2}}, bools, 2);
            check_upload(set, &(struct small){vectors, {&vectors, D3DXRS_BOOL, 0, 6}}, bools, 6);
            check_upload(set, &(struct small){vectors, {&shorter, D3DXRS_BOOL, 0, 6}}, bools, 6);
        }
        else if (!strcmp(name, "bool-matrix")) /* the registers end within a row */
            check_upload(set, &(struct small){matrix, {&matrix, D3DXRS_BOOL, 0, 3}}, bools, 3);
        else if (!strcmp(name, "no-literals"))
            check_upload(set, &(struct small){vector, {&vector, D3DXRS_FLOAT4, 0, 1}, TRUE}, all, 4);
        else if (!strcmp(name, "constant-state")) /* native only sets the first vector of a longer value */
        {
            check_upload(set, &(struct small){scalar, .state = VERTEX_CONSTANT}, first, 4);
            check_upload(set, &(struct small){vectors, .state = VERTEX_CONSTANT}, first_vector, 8);
            check_upload(set, &(struct small){nine, .state = VERTEX_CONSTANT}, first_vector, 12);
        }
        else if (!strcmp(name, "source-leak"))
        {
            effect = create_small(set, &(struct small){scalar, .state = VERTEX_CONSTANT, .skip = "none"});
            effect->lpVtbl->Release(effect);
        }
        else if (!strcmp(name, "clone-without-pool"))
        {
            effect = create_small(set, &(struct small){scalar, .state = VERTEX_CONSTANT});
            if (effect->lpVtbl->CloneEffect(effect, (IDirect3DDevice9 *)&set->device, &clone) != D3D_OK)
                FAIL("CloneEffect");
            clone->lpVtbl->Release(clone);
            effect->lpVtbl->Release(effect);
        }
        else if (!strcmp(name, "parameter-block")) /* a pointer after a value of 4 bytes */
        {
            IDirect3DBaseTexture9 *texture = NULL;
            float f = 0;

            effect = create_small(set, &(struct small){scalar, .state = VERTEX_CONSTANT});
            effect->lpVtbl->BeginParameterBlock(effect);
            effect->lpVtbl->SetFloat(effect, "p", 2.0f);
            effect->lpVtbl->SetTexture(effect, "t", (IDirect3DBaseTexture9 *)&set->textures[0]);
            block = effect->lpVtbl->EndParameterBlock(effect);
            if (effect->lpVtbl->ApplyParameterBlock(effect, block) != D3D_OK
                    || effect->lpVtbl->GetFloat(effect, "p", &f) != D3D_OK || f != 2.0f
                    || effect->lpVtbl->GetTexture(effect, "t", &texture) != D3D_OK || texture != (void *)&set->textures[0])
                FAIL("the block didn't set its parameters");
            effect->lpVtbl->DeleteParameterBlock(effect, block);
            effect->lpVtbl->Release(effect);
        }
        else
            FAIL("no case has this name");
        set->pool->lpVtbl->Release(set->pool);
    }
    printf("ok %s\n", name);
    return 0;
}

static void check_x64_edges(void)
{
    static const struct d3dx_x64_layout expected_layout = D3DX_X64_LAYOUT_INIT;
    static const struct shape struct_members[4] = {
        {D3DXPC_SCALAR, D3DXPT_FLOAT, 1, 1, 0, 0, "sf"},
        {D3DXPC_SCALAR, D3DXPT_INT, 1, 1, 0, 0, "si"},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 3, 0, 0, "sv3"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 4, 4, 0, 0, "sm4"},
    };
    static const struct shape edge_params[] = {
        {D3DXPC_SCALAR, D3DXPT_FLOAT, 1, 1, 0, 0, "s"},
        {D3DXPC_SCALAR, D3DXPT_INT, 1, 1, 0, 0, "n"},
        {D3DXPC_SCALAR, D3DXPT_BOOL, 1, 1, 0, 0, "b"},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 2, 0, 0, "v2"},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 3, 0, 0, "v3"},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 4, 0, 0, "v4"},
        {D3DXPC_VECTOR, D3DXPT_INT, 1, 4, 0, 0, "iv4"},
        {D3DXPC_VECTOR, D3DXPT_BOOL, 1, 4, 0, 0, "bv4"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 4, 4, 0, 0, "m44"},
        {D3DXPC_MATRIX_COLUMNS, D3DXPT_FLOAT, 4, 4, 0, 0, "mc44"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 3, 3, 0, 0, "m33"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 4, 3, 0, 0, "m43"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 3, 4, 0, 0, "m34"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 1, 4, 0, 0, "m14"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 4, 1, 0, 0, "m41"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 2, 1, 0, 0, "m21"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_INT, 4, 4, 0, 0, "mi44"},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 4, 3, 0, "arrv"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 4, 4, 2, 0, "arrm"},
        {D3DXPC_STRUCT, D3DXPT_VOID, 1, 1, 0, 4, "st", (struct shape *)struct_members},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 4, 0, 0, "shv4"},
        {D3DXPC_MATRIX_ROWS, D3DXPT_FLOAT, 4, 4, 0, 0, "shm44"},
    };
    static const struct shape vertex = {D3DXPC_OBJECT, D3DXPT_VERTEXSHADER};
    static struct buffer body, shader, blob;
    UINT i, j, types[ARRAY_SIZE(edge_params)], values_off[ARRAY_SIZE(edge_params)], vtype, vval, tech_name, reg = 0;
    struct constant c[ARRAY_SIZE(edge_params)];
    UINT ccount = 0;
    ID3DXEffect *e[2], *peer[2], *laa[2];
    D3DXHANDLE h[2][ARRAY_SIZE(edge_params)];

    if (memcmp(&d3dx_x64_layout, &expected_layout, sizeof(expected_layout)))
        FAIL("x64-setters-edges: d3dx_x64_layout mismatch");

    body.count = shader.count = blob.count = 0;
    put(&body, 0);
    tech_name = put_name(&body, "t0");
    for (i = 0; i < ARRAY_SIZE(edge_params); ++i)
    {
        types[i] = put_typedef(&body, &edge_params[i]);
        values_off[i] = body.count * sizeof(DWORD);
        for (j = 0; j < shape_bytes(&edge_params[i]); j += sizeof(DWORD))
            put(&body, 0);
        if (edge_params[i].class != D3DXPC_STRUCT && edge_params[i].class != D3DXPC_MATRIX_COLUMNS)
        {
            c[ccount] = (struct constant){&edge_params[i], D3DXRS_FLOAT4, reg, register_count(&edge_params[i], D3DXRS_FLOAT4, FALSE), FALSE};
            reg += c[ccount].count;
            ++ccount;
        }
    }
    vtype = put_typedef(&body, &vertex);
    vval = put(&body, 1);
    put(&shader, D3DVS_VERSION(3, 0));
    put_constant_table(&shader, D3DVS_VERSION(3, 0), c, ccount);
    put(&shader, D3DSIO_END);

    put(&blob, 0xfeff0901);
    put(&blob, body.count * sizeof(DWORD));
    put_bytes(&blob, body.data, body.count * sizeof(DWORD));
    put(&blob, ARRAY_SIZE(edge_params));
    put(&blob, 1);
    put(&blob, 1);
    put(&blob, 2);
    for (i = 0; i < ARRAY_SIZE(edge_params); ++i)
    {
        put(&blob, types[i]);
        put(&blob, values_off[i]);
        put(&blob, i >= ARRAY_SIZE(edge_params) - 2 ? 1 : 0);
        if (!i)
        {
            /* Annotations of float, int, float4, float4x4 on parameter 0 (top_level_param == NULL). */
            put(&blob, 4);
            put(&blob, types[0]); put(&blob, values_off[0]);
            put(&blob, types[1]); put(&blob, values_off[1]);
            put(&blob, types[5]); put(&blob, values_off[5]);
            put(&blob, types[8]); put(&blob, values_off[8]);
        }
        else
            put(&blob, 0);
    }
    put(&blob, tech_name); put(&blob, 0); put(&blob, 1);
    put(&blob, tech_name); put(&blob, 0); put(&blob, 1);
    put(&blob, VERTEX_SHADER); put(&blob, 0); put(&blob, vtype); put(&blob, vval);
    put(&blob, 0); put(&blob, 1);
    put(&blob, 0); put(&blob, 0); put(&blob, ~0u); put(&blob, 0); put(&blob, 0);
    put(&blob, shader.count * sizeof(DWORD));
    put_bytes(&blob, shader.data, shader.count * sizeof(DWORD));

    memset(&x64_setters, 0, sizeof(x64_setters));
    for (i = 0; i < 2; ++i)
    {
        original = !i;
        init_set(&sets[i]);
        if (D3DXCreateEffectEx((IDirect3DDevice9 *)&sets[i].device, blob.data, blob.count * sizeof(DWORD),
                NULL, NULL, NULL, 0, sets[i].pool, &e[i], NULL) != D3D_OK)
            FAIL("x64-setters-edges: create e[%u]", i);
        if (D3DXCreateEffectEx((IDirect3DDevice9 *)&sets[i].device, blob.data, blob.count * sizeof(DWORD),
                NULL, NULL, NULL, 0, sets[i].pool, &peer[i], NULL) != D3D_OK)
            FAIL("x64-setters-edges: create peer[%u]", i);
        if (D3DXCreateEffectEx((IDirect3DDevice9 *)&sets[i].device, blob.data, blob.count * sizeof(DWORD),
                NULL, NULL, NULL, D3DXFX_LARGEADDRESSAWARE, NULL, &laa[i], NULL) != D3D_OK)
            FAIL("x64-setters-edges: create laa[%u]", i);
        for (j = 0; j < ARRAY_SIZE(edge_params); ++j)
            h[i][j] = e[i]->lpVtbl->GetParameterByName(e[i], NULL, edge_params[j].name);
        e[i]->lpVtbl->Begin(e[i], NULL, D3DXFX_DONOTSAVESTATE);
        e[i]->lpVtbl->BeginPass(e[i], 0);
        peer[i]->lpVtbl->Begin(peer[i], NULL, D3DXFX_DONOTSAVESTATE);
        peer[i]->lpVtbl->BeginPass(peer[i], 0);
    }

    /* 1. NULL handles, NULL value pointers on invalid/wrong-class params, and short unaligned string names. */
    {
        static const char *const bad_names[] = {"", "s", "@!", "@!#", "unknown_param"};
        D3DXVECTOR4 vec = {1.0f, 2.0f, 3.0f, 4.0f};
        D3DXMATRIX mat = {.m = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {13, 14, 15, 16}}};
        UINT fb_before = x64_setters.fallback[SETTER_INT] + x64_setters.fallback[SETTER_FLOAT]
                + x64_setters.fallback[SETTER_VECTOR] + x64_setters.fallback[SETTER_MATRIX];
        UINT total_before = x64_setters.total[SETTER_INT] + x64_setters.total[SETTER_FLOAT]
                + x64_setters.total[SETTER_VECTOR] + x64_setters.total[SETTER_MATRIX];

        for (i = 0; i < 2; ++i)
        {
            D3DXHANDLE tech = e[i]->lpVtbl->GetTechnique(e[i], 0);
            D3DXHANDLE pass = e[i]->lpVtbl->GetPass(e[i], tech, 0);
            D3DXHANDLE blk;

            original = !i;
            e[i]->lpVtbl->BeginParameterBlock(e[i]);
            blk = e[i]->lpVtbl->EndParameterBlock(e[i]);

            if (e[i]->lpVtbl->SetInt(e[i], NULL, 7) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetFloat(e[i], NULL, 1.0f) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetVector(e[i], NULL, &vec) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetVector(e[i], NULL, NULL) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetMatrix(e[i], NULL, &mat) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetMatrix(e[i], NULL, NULL) != D3DERR_INVALIDCALL)
                FAIL("x64-setters-edges: NULL handle didn't return INVALIDCALL");

            /* NULL value pointer on wrong-class and array handles must fall back cleanly without crashing. */
            if (e[i]->lpVtbl->SetVector(e[i], h[i][8], NULL) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetVector(e[i], h[i][17], NULL) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetMatrix(e[i], h[i][5], NULL) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetMatrix(e[i], h[i][18], NULL) != D3DERR_INVALIDCALL)
                FAIL("x64-setters-edges: NULL value ptr on wrong class/array didn't return INVALIDCALL");

            /* Non-parameter handles (parameter block, technique, pass) must fall back and fail. */
            if (e[i]->lpVtbl->SetInt(e[i], blk, 1) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetFloat(e[i], tech, 1.0f) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetVector(e[i], pass, &vec) != D3DERR_INVALIDCALL
                    || e[i]->lpVtbl->SetMatrix(e[i], blk, &mat) != D3DERR_INVALIDCALL)
                FAIL("x64-setters-edges: non-parameter handle accepted");
            e[i]->lpVtbl->DeleteParameterBlock(e[i], blk);

            /* Short string names allocated to exact length (ASan guards every byte past NUL) at alignments 0..3. */
            for (j = 0; j < ARRAY_SIZE(bad_names); ++j)
            {
                UINT align;
                for (align = 0; align < 4; ++align)
                {
                    char *buf = malloc(align + strlen(bad_names[j]) + 1);
                    char *name = buf + align;
                    HRESULT want = !strcmp(bad_names[j], "s") ? D3D_OK : D3DERR_INVALIDCALL;

                    strcpy(name, bad_names[j]);
                    if (e[i]->lpVtbl->SetFloat(e[i], name, 3.25f) != want)
                        FAIL("x64-setters-edges: short name '%s' align %u", bad_names[j], align);
                    free(buf);
                }
            }

            /* D3DXFX_LARGEADDRESSAWARE rejects string names but accepts handles. */
            if (laa[i]->lpVtbl->SetFloat(laa[i], "s", 1.5f) != D3DERR_INVALIDCALL
                    || laa[i]->lpVtbl->SetVector(laa[i], "v4", &vec) != D3DERR_INVALIDCALL
                    || laa[i]->lpVtbl->SetMatrix(laa[i], "m44", &mat) != D3DERR_INVALIDCALL
                    || laa[i]->lpVtbl->SetInt(laa[i], "n", 9) != D3DERR_INVALIDCALL)
                FAIL("x64-setters-edges: LARGEADDRESSAWARE accepted name");
        }
        if ((x64_setters.total[SETTER_INT] + x64_setters.total[SETTER_FLOAT]
                + x64_setters.total[SETTER_VECTOR] + x64_setters.total[SETTER_MATRIX] - total_before)
                != (x64_setters.fallback[SETTER_INT] + x64_setters.fallback[SETTER_FLOAT]
                + x64_setters.fallback[SETTER_VECTOR] + x64_setters.fallback[SETTER_MATRIX] - fb_before))
            FAIL("x64-setters-edges: an invalid/name call didn't fall back");
    }

    /* 2. Bitwise float/int fast path (-0.0f vs +0.0f, NaN payloads, INT_MIN/INT_MAX) and equal skip. */
    {
        DWORD neg_zero = 0x80000000u, pos_zero = 0, nan1 = 0x7fc01234u, nan2 = 0x7fc05678u;
        float f_nz, f_pz, f_n1, f_n2;
        UINT fb_f = x64_setters.fallback[SETTER_FLOAT], fb_i = x64_setters.fallback[SETTER_INT];

        memcpy(&f_nz, &neg_zero, 4); memcpy(&f_pz, &pos_zero, 4);
        memcpy(&f_n1, &nan1, 4); memcpy(&f_n2, &nan2, 4);
        for (i = 0; i < 2; ++i)
        {
            original = !i;
            sets[i].call_count = 0;
            e[i]->lpVtbl->SetFloat(e[i], h[i][0], f_pz);
            e[i]->lpVtbl->CommitChanges(e[i]);
            sets[i].call_count = 0;
            /* -0.0f has different bits from +0.0f, so it must dirty and upload. */
            e[i]->lpVtbl->SetFloat(e[i], h[i][0], f_nz);
            e[i]->lpVtbl->CommitChanges(e[i]);
            if (sets[i].call_count != 1)
                FAIL("x64-setters-edges: -0.0f didn't dirty after +0.0f");
            sets[i].call_count = 0;
            e[i]->lpVtbl->SetFloat(e[i], h[i][0], f_nz);
            e[i]->lpVtbl->CommitChanges(e[i]);
            if (sets[i].call_count != 0)
                FAIL("x64-setters-edges: repeated -0.0f dirtied");
            e[i]->lpVtbl->SetFloat(e[i], h[i][0], f_n1);
            e[i]->lpVtbl->CommitChanges(e[i]);
            if (sets[i].call_count != 1)
                FAIL("x64-setters-edges: nan1 didn't dirty");
            sets[i].call_count = 0;
            e[i]->lpVtbl->SetFloat(e[i], h[i][0], f_n1);
            e[i]->lpVtbl->CommitChanges(e[i]);
            if (sets[i].call_count != 0)
                FAIL("x64-setters-edges: repeated nan1 dirtied");
            e[i]->lpVtbl->SetFloat(e[i], h[i][0], f_n2);
            e[i]->lpVtbl->CommitChanges(e[i]);
            if (sets[i].call_count != 1)
                FAIL("x64-setters-edges: nan2 didn't dirty");

            sets[i].call_count = 0;
            e[i]->lpVtbl->SetInt(e[i], h[i][1], (INT)0x80000000u);
            e[i]->lpVtbl->CommitChanges(e[i]);
            if (sets[i].call_count != 1)
                FAIL("x64-setters-edges: INT_MIN didn't dirty");
            sets[i].call_count = 0;
            e[i]->lpVtbl->SetInt(e[i], h[i][1], (INT)0x80000000u);
            e[i]->lpVtbl->CommitChanges(e[i]);
            if (sets[i].call_count != 0)
                FAIL("x64-setters-edges: repeated INT_MIN dirtied");
            e[i]->lpVtbl->SetInt(e[i], h[i][1], 0x7fffffff);
            e[i]->lpVtbl->CommitChanges(e[i]);
            if (sets[i].call_count != 1)
                FAIL("x64-setters-edges: INT_MAX didn't dirty");
        }
        if (x64_setters.fallback[SETTER_FLOAT] != fb_f || x64_setters.fallback[SETTER_INT] != fb_i)
            FAIL("x64-setters-edges: scalar float/int fast path unexpectedly fell back");
    }

    /* 3. Cross-type conversions, color fixups, partial/col-major matrices, vec2/vec3/vec4, arrays, structs, annotations. */
    {
        D3DXVECTOR4 v = {0.25f, 0.5f, 0.75f, 1.0f};
        D3DXMATRIX m = {.m = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {13, 14, 15, 16}}};
        DWORD rb[2][32];
        HRESULT hr0, hr1;

        for (j = 0; j < ARRAY_SIZE(edge_params); ++j)
        {
            UINT setter;
            for (setter = 0; setter < 4; ++setter)
            {
                HRESULT r[2];
                for (i = 0; i < 2; ++i)
                {
                    original = !i;
                    sets[i].call_count = 0;
                    switch (setter)
                    {
                        case 0: r[i] = e[i]->lpVtbl->SetInt(e[i], h[i][j], 0x11223344); break;
                        case 1: r[i] = e[i]->lpVtbl->SetFloat(e[i], h[i][j], 2.75f); break;
                        case 2: r[i] = e[i]->lpVtbl->SetVector(e[i], h[i][j], &v); break;
                        default: r[i] = e[i]->lpVtbl->SetMatrix(e[i], h[i][j], &m); break;
                    }
                    e[i]->lpVtbl->CommitChanges(e[i]);
                }
                if (r[0] != r[1] || sets[0].call_count != sets[1].call_count
                        || (sets[0].call_count && memcmp(sets[0].calls, sets[1].calls, sets[0].call_count * sizeof(struct call))))
                    FAIL("x64-setters-edges: setter %u on %s diverged (%#x vs %#x)", setter, edge_params[j].name, (unsigned int)r[0], (unsigned int)r[1]);
                if (shape_bytes(&edge_params[j]) <= sizeof(rb[0]))
                {
                    memset(rb, 0xaa, sizeof(rb));
                    hr0 = e[0]->lpVtbl->GetValue(e[0], h[0][j], rb[0], shape_bytes(&edge_params[j]));
                    hr1 = e[1]->lpVtbl->GetValue(e[1], h[1][j], rb[1], shape_bytes(&edge_params[j]));
                    if (hr0 != hr1 || (hr0 == D3D_OK && memcmp(rb[0], rb[1], shape_bytes(&edge_params[j]))))
                        FAIL("x64-setters-edges: GetValue after setter %u on %s diverged", setter, edge_params[j].name);
                }
            }
        }

        /* Array elements and struct members take fast path and dirty parent; annotations fall back cleanly. */
        {
            UINT fb_v = x64_setters.fallback[SETTER_VECTOR], fb_m = x64_setters.fallback[SETTER_MATRIX];
            D3DXVECTOR4 v2 = {9.0f, 8.0f, 7.0f, 6.0f};
            D3DXMATRIX m2 = {.m = {{16, 15, 14, 13}, {12, 11, 10, 9}, {8, 7, 6, 5}, {4, 3, 2, 1}}};

            for (i = 0; i < 2; ++i)
            {
                D3DXHANDLE elem_v = e[i]->lpVtbl->GetParameterElement(e[i], h[i][17], 1);
                D3DXHANDLE elem_m = e[i]->lpVtbl->GetParameterElement(e[i], h[i][18], 1);
                D3DXHANDLE mem_v3 = e[i]->lpVtbl->GetParameterByName(e[i], h[i][19], "sv3");
                D3DXHANDLE mem_m4 = e[i]->lpVtbl->GetParameterByName(e[i], h[i][19], "sm4");

                original = !i;
                sets[i].call_count = 0;
                if (e[i]->lpVtbl->SetVector(e[i], elem_v, &v2) != D3D_OK
                        || e[i]->lpVtbl->SetMatrix(e[i], elem_m, &m2) != D3D_OK
                        || e[i]->lpVtbl->SetVector(e[i], mem_v3, &v2) != D3D_OK
                        || e[i]->lpVtbl->SetMatrix(e[i], mem_m4, &m2) != D3D_OK)
                    FAIL("x64-setters-edges: element/member set failed");
                e[i]->lpVtbl->CommitChanges(e[i]);
            }
            if (x64_setters.fallback[SETTER_VECTOR] != fb_v || x64_setters.fallback[SETTER_MATRIX] != fb_m)
                FAIL("x64-setters-edges: array element / struct member fell back");
            if (sets[0].call_count != sets[1].call_count || !sets[0].call_count
                    || memcmp(sets[0].calls, sets[1].calls, sets[0].call_count * sizeof(struct call)))
                FAIL("x64-setters-edges: array element / struct member commit diverged");

            /* Annotations (top_level_param == NULL) must fall back and match GetValue. */
            for (j = 0; j < 4; ++j)
            {
                DWORD arb[2][16];
                UINT abytes = j == 3 ? 64 : j == 2 ? 16 : 4;
                for (i = 0; i < 2; ++i)
                {
                    D3DXHANDLE ann = e[i]->lpVtbl->GetAnnotation(e[i], h[i][0], j);
                    original = !i;
                    switch (j)
                    {
                        case 0: e[i]->lpVtbl->SetFloat(e[i], ann, 4.5f); break;
                        case 1: e[i]->lpVtbl->SetInt(e[i], ann, 42); break;
                        case 2: e[i]->lpVtbl->SetVector(e[i], ann, &v2); break;
                        default: e[i]->lpVtbl->SetMatrix(e[i], ann, &m2); break;
                    }
                    memset(arb[i], 0x55, sizeof(arb[i]));
                    e[i]->lpVtbl->GetValue(e[i], ann, arb[i], abytes);
                }
                if (memcmp(arb[0], arb[1], abytes))
                    FAIL("x64-setters-edges: annotation %u readback diverged", j);
            }
        }

        /* 4. Shared parameter set on effect A via x64 fast path dirties peer effect B in the same pool. */
        {
            D3DXVECTOR4 sv = {42.0f, 43.0f, 44.0f, 45.0f};
            D3DXMATRIX sm = {.m = {{2, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 4, 0}, {0, 0, 0, 5}}};
            UINT fb_v = x64_setters.fallback[SETTER_VECTOR], fb_m = x64_setters.fallback[SETTER_MATRIX];

            for (i = 0; i < 2; ++i)
            {
                original = !i;
                peer[i]->lpVtbl->CommitChanges(peer[i]);
                sets[i].call_count = 0;
                e[i]->lpVtbl->SetVector(e[i], h[i][ARRAY_SIZE(edge_params) - 2], &sv);
                e[i]->lpVtbl->SetMatrix(e[i], h[i][ARRAY_SIZE(edge_params) - 1], &sm);
                peer[i]->lpVtbl->CommitChanges(peer[i]);
            }
            if (x64_setters.fallback[SETTER_VECTOR] != fb_v || x64_setters.fallback[SETTER_MATRIX] != fb_m)
                FAIL("x64-setters-edges: shared param fell back");
            if (!sets[0].call_count || sets[0].call_count != sets[1].call_count
                    || memcmp(sets[0].calls, sets[1].calls, sets[0].call_count * sizeof(struct call)))
                FAIL("x64-setters-edges: shared param commit on peer diverged");
        }

        /* 5. Parameter block recording must fall back even for equal values and not mutate live state. */
        {
            D3DXVECTOR4 cur_v = {42.0f, 43.0f, 44.0f, 45.0f}, tmp_v = {1.0f, 1.0f, 1.0f, 1.0f};
            D3DXMATRIX cur_m = {.m = {{2, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 4, 0}, {0, 0, 0, 5}}}, tmp_m = {{{0}}};
            D3DXHANDLE pb[2];

            for (i = 0; i < 2; ++i)
            {
                original = !i;
                e[i]->lpVtbl->BeginParameterBlock(e[i]);
                e[i]->lpVtbl->SetVector(e[i], h[i][ARRAY_SIZE(edge_params) - 2], &cur_v);
                e[i]->lpVtbl->SetMatrix(e[i], h[i][ARRAY_SIZE(edge_params) - 1], &cur_m);
                pb[i] = e[i]->lpVtbl->EndParameterBlock(e[i]);
                e[i]->lpVtbl->SetVector(e[i], h[i][ARRAY_SIZE(edge_params) - 2], &tmp_v);
                e[i]->lpVtbl->SetMatrix(e[i], h[i][ARRAY_SIZE(edge_params) - 1], &tmp_m);
                e[i]->lpVtbl->CommitChanges(e[i]);
                sets[i].call_count = 0;
                e[i]->lpVtbl->ApplyParameterBlock(e[i], pb[i]);
                e[i]->lpVtbl->CommitChanges(e[i]);
                e[i]->lpVtbl->DeleteParameterBlock(e[i], pb[i]);
            }
            if (!sets[0].call_count || sets[0].call_count != sets[1].call_count
                    || memcmp(sets[0].calls, sets[1].calls, sets[0].call_count * sizeof(struct call)))
                FAIL("x64-setters-edges: parameter block apply diverged");
        }
    }

    for (i = 0; i < 2; ++i)
    {
        original = !i;
        e[i]->lpVtbl->EndPass(e[i]); e[i]->lpVtbl->End(e[i]); e[i]->lpVtbl->Release(e[i]);
        peer[i]->lpVtbl->EndPass(peer[i]); peer[i]->lpVtbl->End(peer[i]); peer[i]->lpVtbl->Release(peer[i]);
        laa[i]->lpVtbl->Release(laa[i]);
        sets[i].pool->lpVtbl->Release(sets[i].pool);
    }
    printf("ok x64-setters-edges\n");
}

static void check_x64_scene_scale(void)
{
    static const struct shape scene_params[4] = {
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 4, 0, 0, "renderTargetSize"},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 4, 0, 0, "screenSize"},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 4, 0, 0, "shadowDitherCinematicMutiplier"},
        {D3DXPC_VECTOR, D3DXPT_FLOAT, 1, 4, 0, 0, "plainVec"},
    };
    static const struct shape vertex = {D3DXPC_OBJECT, D3DXPT_VERTEXSHADER};
    static struct buffer body, shader, blob;
    struct constant c[4];
    UINT i, j, types[4], vals[4], vtype, vval;
    ID3DXEffect *e[2];
    D3DXHANDLE h[2][4];
    D3DXVECTOR4 target = {1920.0f, 1080.0f, 0.5f / 1920.0f, 0.5f / 1080.0f};
    D3DXVECTOR4 screen = {1920.0f, 1080.0f, 1.0f / 1920.0f, 1.0f / 1080.0f};
    D3DXVECTOR4 dither = {1.0f, 1.5f, 1.0f, 1.5f};
    D3DXVECTOR4 plain = {1920.0f, 1080.0f, 0.25f, 0.5f};
    D3DXVECTOR4 out[2][4];
    UINT fb_before;

    body.count = shader.count = blob.count = 0;
    put(&body, 0);
    for (i = 0; i < 4; ++i)
    {
        types[i] = put_typedef(&body, &scene_params[i]);
        vals[i] = body.count * sizeof(DWORD);
        for (j = 0; j < 4; ++j) put(&body, 0);
        c[i] = (struct constant){&scene_params[i], D3DXRS_FLOAT4, i, 1, FALSE};
    }
    vtype = put_typedef(&body, &vertex);
    vval = put(&body, 1);
    put(&shader, D3DVS_VERSION(3, 0));
    put_constant_table(&shader, D3DVS_VERSION(3, 0), c, 4);
    put(&shader, D3DSIO_END);

    put(&blob, 0xfeff0901);
    put(&blob, body.count * sizeof(DWORD));
    put_bytes(&blob, body.data, body.count * sizeof(DWORD));
    put(&blob, 4); put(&blob, 1); put(&blob, 1); put(&blob, 2);
    for (i = 0; i < 4; ++i) { put(&blob, types[i]); put(&blob, vals[i]); put(&blob, 0); put(&blob, 0); }
    put(&blob, 0); put(&blob, 0); put(&blob, 1);
    put(&blob, 0); put(&blob, 0); put(&blob, 1);
    put(&blob, VERTEX_SHADER); put(&blob, 0); put(&blob, vtype); put(&blob, vval);
    put(&blob, 0); put(&blob, 1);
    put(&blob, 0); put(&blob, 0); put(&blob, ~0u); put(&blob, 0); put(&blob, 0);
    put(&blob, shader.count * sizeof(DWORD));
    put_bytes(&blob, shader.data, shader.count * sizeof(DWORD));

    memset(&x64_setters, 0, sizeof(x64_setters));
    for (i = 0; i < 2; ++i)
    {
        original = !i;
        init_set(&sets[i]);
        if (D3DXCreateEffectEx((IDirect3DDevice9 *)&sets[i].device, blob.data, blob.count * sizeof(DWORD),
                NULL, NULL, NULL, 0, NULL, &e[i], NULL) != D3D_OK)
            FAIL("x64-setters-scene-scale: create e[%u]", i);
        for (j = 0; j < 4; ++j)
            h[i][j] = e[i]->lpVtbl->GetParameterByName(e[i], NULL, scene_params[j].name);
    }

    /* The 3 scene-scale parameters must fall back to native and produce scaled values. */
    fb_before = x64_setters.fallback[SETTER_VECTOR];
    for (i = 0; i < 2; ++i)
    {
        original = !i;
        e[i]->lpVtbl->SetVector(e[i], h[i][0], &target);
        e[i]->lpVtbl->SetVector(e[i], h[i][1], &screen);
        e[i]->lpVtbl->SetVector(e[i], h[i][2], &dither);
        for (j = 0; j < 3; ++j)
            e[i]->lpVtbl->GetVector(e[i], h[i][j], &out[i][j]);
    }
    if (x64_setters.fallback[SETTER_VECTOR] != fb_before + 3)
        FAIL("x64-setters-scene-scale: expected 3 fallbacks for scaled params, got %u",
                x64_setters.fallback[SETTER_VECTOR] - fb_before);
    if (out[1][0].x != 1280.0f || out[1][0].y != 720.0f || out[1][1].x != 1280.0f || out[1][2].x != 0.0f)
        FAIL("x64-setters-scene-scale: scaled values wrong (target %.1fx%.1f)", out[1][0].x, out[1][0].y);
    for (j = 0; j < 3; ++j)
        if (memcmp(&out[0][j], &out[1][j], sizeof(D3DXVECTOR4)))
            FAIL("x64-setters-scene-scale: scaled param %u differed from native", j);

    /* A regular float4 parameter must still take the x64 fast path even when D9MT_SCENE_SCALE is set. */
    fb_before = x64_setters.fallback[SETTER_VECTOR];
    for (i = 0; i < 2; ++i)
    {
        original = !i;
        e[i]->lpVtbl->SetVector(e[i], h[i][3], &plain);
        e[i]->lpVtbl->GetVector(e[i], h[i][3], &out[i][3]);
    }
    if (x64_setters.fallback[SETTER_VECTOR] != fb_before)
        FAIL("x64-setters-scene-scale: plain float4 unexpectedly fell back");
    if (memcmp(&out[0][3], &out[1][3], sizeof(D3DXVECTOR4)) || out[1][3].x != 1920.0f)
        FAIL("x64-setters-scene-scale: plain float4 value differed");

    for (i = 0; i < 2; ++i)
    {
        original = !i;
        e[i]->lpVtbl->Release(e[i]);
        sets[i].pool->lpVtbl->Release(sets[i].pool);
    }
    printf("ok x64-setters-scene-scale\n");
}

int main(int argc, char **argv)
{
#define METHOD(name) offsetof(ID3DXEffectStateManagerVtbl, name)
    static const SIZE_T methods[] = {METHOD(SetVertexShader), METHOD(SetVertexShaderConstantF), METHOD(SetVertexShaderConstantI),
            METHOD(SetVertexShaderConstantB), METHOD(SetPixelShader), METHOD(SetPixelShaderConstantF),
            METHOD(SetPixelShaderConstantI), METHOD(SetPixelShaderConstantB), METHOD(SetTexture), METHOD(SetSamplerState)};
    unsigned int first, count, operations, i;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 2)
    {
        if (!strcmp(argv[1], "x64-setters-edges"))
        {
            check_x64_edges();
            return 0;
        }
        if (!strcmp(argv[1], "x64-setters-scene-scale"))
        {
            check_x64_scene_scale();
            return 0;
        }
        return run_case(argv[1]);
    }
    if (argc != 4)
        return 2;
    first = atoi(argv[1]);
    count = atoi(argv[2]);
    operations = atoi(argv[3]);
    for (seed = first; seed < first + count; ++seed)
        run_seed(operations);

    printf("gw2 test d3dx9_eval: seeds %u to %u, %u operations each: %u calls, %u failed, %u callbacks, %u effects created in one,"
            " %u pools moved in a commit with more to come\n",
            first, first + count - 1, operations, seen.calls / 2, seen.failures / 2, seen.callbacks / 2, seen.created / 2, seen.moved / 2);
    printf("gw2 test d3dx9_eval: %u plans, preshaders: %u pure, %u not, %u overlapped, %u interpreted; %u without a plan;"
            " samplers: %u simple, %u not\n", coverage.plans, coverage.pure, coverage.impure, coverage.overlap,
            coverage.interpreted, coverage.no_plan, coverage.simple, coverage.other);
    printf("gw2 test d3dx9_eval: BeginPass entered x64 code %u times for %u calls of its state manager\n",
            x64_entries, x64_calls);
    printf("gw2 test d3dx9_eval: %u batches made all their calls, the longest %u; %u were made in a callback and %u in a"
            " commit, and %u shaders had too many calls; at the"
            " shader, a constant and a sampler %u, %u and %u failed, and %u, %u and %u changed something\n",
            batches.complete, batches.longest, batches.nested, batches.commit, batches.too_long, batches.failed[AT_SHADER], batches.failed[AT_CONSTANT],
            batches.failed[AT_SAMPLER], batches.changed[AT_SHADER], batches.changed[AT_CONSTANT], batches.changed[AT_SAMPLER]);
    printf("gw2 test d3dx9_eval: x64 setters (fast / fallback): SetInt %u/%u, SetFloat %u/%u, SetVector %u/%u, SetMatrix %u/%u\n",
            x64_setters.total[SETTER_INT] - x64_setters.fallback[SETTER_INT], x64_setters.fallback[SETTER_INT],
            x64_setters.total[SETTER_FLOAT] - x64_setters.fallback[SETTER_FLOAT], x64_setters.fallback[SETTER_FLOAT],
            x64_setters.total[SETTER_VECTOR] - x64_setters.fallback[SETTER_VECTOR], x64_setters.fallback[SETTER_VECTOR],
            x64_setters.total[SETTER_MATRIX] - x64_setters.fallback[SETTER_MATRIX], x64_setters.fallback[SETTER_MATRIX]);
    for (i = 0; i < X64_SETTER_COUNT; ++i)
        if (!x64_setters.fallback[i] || x64_setters.total[i] <= x64_setters.fallback[i])
            FAIL("x64 setter %u did not hit both fast path and fallback (%u/%u)",
                    i, x64_setters.total[i] - x64_setters.fallback[i], x64_setters.fallback[i]);
    for (i = 0; i < ARRAY_SIZE(methods); ++i)
        if (!batch_methods[methods[i] / sizeof(void *)])
            FAIL("no batch called the method at %#x", (unsigned int)methods[i]);
    for (i = 0; i < BATCH_PARTS; ++i)
        if (!batches.failed[i] || !batches.changed[i])
            FAIL("no batch failed or changed something in part %u", i);
    for (i = 0; i < ARRAY_SIZE(kinds); ++i)
        if (!kinds[i])
            FAIL("no constant of kind %u came up", i);
    for (i = 0; i < ARRAY_SIZE(op_kinds); ++i)
        if (!op_kinds[i])
            FAIL("no operation of kind %u came up", i);
    for (i = PRESHADER_OP_MOV; i < ARRAY_SIZE(ops_seen); ++i)
        if (!ops_seen[i])
            FAIL("no instruction %s came up", pres_op_info[i].mnem);
    if (!coverage.pure || !coverage.impure || !coverage.overlap || !coverage.interpreted || !coverage.no_plan
            || !coverage.simple || !coverage.other || !seen.failures || !seen.callbacks || !seen.created || !seen.moved
            || !batches.complete || !batches.nested || !batches.commit || !batches.too_long)
        FAIL("something above came up zero times");
    printf("gw2 test d3dx9_eval: passed\n");
    return 0;
}

/* ---- what the three files need of Wine */

const GUID IID_IUnknown;
int __cdecl __wine_dbg_header(enum __wine_debug_class class, struct __wine_debug_channel *channel, const char *function) { return -1; }
int __cdecl __wine_dbg_output(const char *string) { return 0; }
const char * __cdecl __wine_dbg_strdup(const char *string) { return string; }
void not_here(void) { FAIL("d3dx9 called a function of Windows the fixture doesn't have"); }

D3DXMATRIX * WINAPI D3DXMatrixTranspose(D3DXMATRIX *out, const D3DXMATRIX *in)
{
    const D3DXMATRIX m = *in;
    unsigned int i, j;

    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            out->m[i][j] = m.m[j][i];
    return out;
}

/* always at a new address, so a stale pointer into the old block is a use after free */
void *_recalloc(void *mem, size_t count, size_t size)
{
    extern size_t malloc_usable_size(void *mem);
    void *out = calloc(count, size);

    if (out && mem)
    {
        memcpy(out, mem, min(malloc_usable_size(mem), count * size));
        free(mem);
    }
    return out;
}

BOOL WINAPI InitOnceExecuteOnce(INIT_ONCE *once, PINIT_ONCE_FN func, void *param, void **context)
{
    if (!once->Ptr)
        func(once, param, context);
    once->Ptr = once;
    return TRUE;
}

HMODULE WINAPI GetModuleHandleW(const WCHAR *name)
{
    static int ucrtbase_marker;
    return name ? (HMODULE)&ucrtbase_marker : NULL;
}

static float __cdecl host_strtof(const char *s, char **end)
{
    return strtof(s, end);
}

FARPROC WINAPI GetProcAddress(HMODULE module, const char *name)
{
    if (module && name && !strcmp(name, "strtof"))
        return (FARPROC)(void *)host_strtof;
    not_here();
    return NULL;
}
