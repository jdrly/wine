/*
 * Prepared evaluation of a shader's constants for d3dx9's effects
 *
 * d3dx_param_eval_set_shader_constants() runs for both shaders of every BeginPass() and
 * CommitChanges(). It used to look every constant's parameter up through the effect's own copy of a
 * shared parameter, work out each upload's shape again, and interpret the preshader's operands. A
 * plan holds the answers. It is made when an evaluator is first used, and never changes what the
 * device or the state manager sees: the same calls, in the same order, with the same data. What a
 * plan can't express keeps the original code.
 *
 * Only preshader.c includes this file.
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

#ifndef __WINE_SWTOR_EVAL_H
#define __WINE_SWTOR_EVAL_H

#include "swtor_batch.h"

/* a set of dirty constants is a bit mask */
#define PLAN_MAX_SETS 64

enum plan_kind
{
    PLAN_GENERIC,       /* stage_const_set() */
    PLAN_COPY,          /* bytes of them */
    PLAN_TRANSPOSE4,    /* a 4x4 matrix's columns, as four registers */
    PLAN_TRANSPOSE3,    /* the first three of them */
    PLAN_INT,           /* bytes / 4 integers to floats */
    PLAN_BOOL,          /* bytes / 4 booleans to floats */
    PLAN_PRESHADER,     /* staged by the preshader */
};

struct plan_set
{
    const void *src;
    void *dst;
    unsigned int bytes;
    enum plan_kind kind;
};

struct plan_range
{
    enum pres_reg_tables table;
    unsigned int start, count;
};

/* One component of a preshader instruction. Every operand is an index into the doubles in regs: the
 * immediates, the inputs, the temporaries, which hold what a float keeps, and three constants. A
 * result goes to a temporary and to a float of the output table; one of the two is a spare.
 *
 * Which instruction comes next is hard to predict, so the common ones share one path without a
 * branch. mov, neg, add and mul are a * b + c with 1, -1 or -0 for what they don't have. That is
 * exact, whether or not the compiler fuses it, except for a NaN's sign and payload: those come from
 * the instruction's own function. */
enum plan_op_kind
{
    PLAN_OP_MAD,
    PLAN_OP_CMP,        /* a >= 0 ? b : c */
    PLAN_OP_FUNC,       /* pres_op_info's function of a, b and c */
    PLAN_OP_CALL,       /* more operands, or not a float's result: temp is the instruction, out the component */
};

struct plan_op
{
    BYTE kind, op;      /* enum plan_op_kind, enum pres_ops */
    WORD a, b, c;
    WORD temp, out;
};

/* at the end of regs */
enum plan_constant {PLAN_ONE, PLAN_MINUS_ONE, PLAN_MINUS_ZERO, PLAN_SPARE, PLAN_CONSTANTS};

struct eval_plan
{
    ULONG64 generation;             /* of the versions' addresses */
    UINT64 pres_outputs;            /* the sets the preshader writes */
    unsigned int pres_count, set_count, run_count, op_count;
    unsigned int const_base, temp_base; /* the first double of the inputs and of the temporaries */
    BOOL pure, evaluated;           /* the same inputs give the same outputs; there are outputs */
    BOOL repeatable;                /* evaluating the same values again leaves the registers as they are */
    const ULONG64 **pres_versions;  /* of each preshader input */
    const ULONG64 **versions;       /* of each set's parameter */
    struct plan_set *pres_sets, *sets;
    struct plan_range *ranges, *runs; /* of each set, and of a full upload */
    double *regs;
    float *out;                     /* the float output table */
    struct plan_op *ops;
};

typedef float plan_vec4 __attribute__((vector_size(16)));

static FORCEINLINE void plan_transpose(float *out, const float *in, BOOL four)
{
    plan_vec4 a, b, c, d, ac_lo, ac_hi, bd_lo, bd_hi, r;

    __builtin_memcpy(&a, in, 16);
    __builtin_memcpy(&b, in + 4, 16);
    __builtin_memcpy(&c, in + 8, 16);
    __builtin_memcpy(&d, in + 12, 16);
    ac_lo = __builtin_shufflevector(a, c, 0, 4, 1, 5);
    ac_hi = __builtin_shufflevector(a, c, 2, 6, 3, 7);
    bd_lo = __builtin_shufflevector(b, d, 0, 4, 1, 5);
    bd_hi = __builtin_shufflevector(b, d, 2, 6, 3, 7);
    r = __builtin_shufflevector(ac_lo, bd_lo, 0, 4, 1, 5);
    __builtin_memcpy(out, &r, 16);
    r = __builtin_shufflevector(ac_lo, bd_lo, 2, 6, 3, 7);
    __builtin_memcpy(out + 4, &r, 16);
    r = __builtin_shufflevector(ac_hi, bd_hi, 0, 4, 1, 5);
    __builtin_memcpy(out + 8, &r, 16);
    if (!four)
        return;
    r = __builtin_shufflevector(ac_hi, bd_hi, 2, 6, 3, 7);
    __builtin_memcpy(out + 12, &r, 16);
}

static FORCEINLINE UINT64 plan_dirty(const ULONG64 *const *versions, unsigned int count, ULONG64 since)
{
    UINT64 mask = 0;
    unsigned int i;

    for (i = 0; i < count; ++i)
        mask |= (UINT64)(since < *versions[i]) << i;
    return mask;
}

static FORCEINLINE void plan_stage(struct d3dx_regstore *rs, const struct plan_set *set,
        const struct d3dx_const_param_eval_output *const_set)
{
    unsigned int i;

    switch (set->kind)
    {
        case PLAN_COPY:
            d3dx_copy(set->dst, set->src, set->bytes);
            return;
        case PLAN_TRANSPOSE4:
            plan_transpose(set->dst, set->src, TRUE);
            return;
        case PLAN_TRANSPOSE3:
            plan_transpose(set->dst, set->src, FALSE);
            return;
        case PLAN_INT:
            for (i = 0; i < set->bytes / 4; ++i)
                ((float *)set->dst)[i] = ((const int *)set->src)[i];
            return;
        case PLAN_BOOL:
            for (i = 0; i < set->bytes / 4; ++i)
                ((float *)set->dst)[i] = !!((const BOOL *)set->src)[i];
            return;
        case PLAN_GENERIC:
            stage_const_set(rs, const_set);
            return;
        case PLAN_PRESHADER:
            return;
    }
}

/* ---- making a plan */

static void plan_describe_set(struct d3dx_regstore *rs, const struct d3dx_const_param_eval_output *const_set,
        struct plan_set *set)
{
    struct d3dx_parameter *param = const_set->param;
    struct const_upload_info info;
    unsigned int count;

    set->kind = PLAN_GENERIC;
    if (!param)
    {
        set->kind = PLAN_PRESHADER;
        return;
    }
    set->src = param->data;
    set->dst = (DWORD *)rs->tables[const_set->table]
            + get_offset_reg(const_set->table, const_set->register_index);
    if (const_set->direct_copy)
    {
        set->kind = PLAN_COPY;
        set->bytes = get_offset_reg(const_set->table, const_set->register_count) * sizeof(DWORD);
        return;
    }
    if (table_info[const_set->table].type != PRES_VT_FLOAT || const_set->element_count != 1)
        return;
    if (const_set->constant_class == D3DXPC_SCALAR || const_set->constant_class == D3DXPC_VECTOR)
    {
        count = max(param->rows, param->columns);
        set->bytes = count * sizeof(DWORD);
        if (param->type == D3DXPT_FLOAT)
            set->kind = PLAN_COPY;
        else if (param->type == D3DXPT_INT)
            set->kind = PLAN_INT;
        else if (param->type == D3DXPT_BOOL)
            set->kind = PLAN_BOOL;
        return;
    }
    get_const_upload_info(const_set, &info);
    if (param->type == D3DXPT_FLOAT && param->rows == 4 && param->columns == 4 && info.transpose
            && !info.minor_remainder && (info.major_count == 3 || info.major_count == 4))
        set->kind = info.major_count == 4 ? PLAN_TRANSPOSE4 : PLAN_TRANSPOSE3;
}

/* stage_const_set() converts a matrix's registers in place, also the components it doesn't fill, and those
 * come out different each time. */
static BOOL plan_set_repeatable(const struct d3dx_const_param_eval_output *const_set, const struct plan_set *set)
{
    return set->kind != PLAN_GENERIC || const_set->constant_class == D3DXPC_SCALAR
            || const_set->constant_class == D3DXPC_VECTOR
            || table_info[const_set->table].type == table_type_from_param_type(const_set->param->type);
}

/* the versions' addresses: in the pool for a shared parameter, which can move them */
static void plan_bind(struct eval_plan *plan, struct d3dx_param_eval *peval)
{
    static const ULONG64 never;
    unsigned int i;

    for (i = 0; i < plan->pres_count; ++i)
        plan->pres_versions[i] = param_update_version(peval->pres.inputs.const_set[i].param);
    for (i = 0; i < plan->set_count; ++i)
        plan->versions[i] = peval->shader_inputs.const_set[i].param
                ? param_update_version(peval->shader_inputs.const_set[i].param) : &never;
    plan->generation = peval->versions->generation;
}

/* where an operand's component is among the doubles, or ~0u */
static unsigned int plan_operand(const struct eval_plan *plan, const struct d3dx_regstore *rs,
        const struct d3dx_pres_operand *opr, unsigned int comp)
{
    enum pres_reg_tables table = opr->reg.table;

    if (opr->index_reg.table != PRES_REGTAB_COUNT
            || (table != PRES_REGTAB_IMMED && table != PRES_REGTAB_CONST && table != PRES_REGTAB_TEMP)
            || get_reg_offset(table, opr->reg.offset + comp) >= rs->table_sizes[table])
        return ~0u;
    return (table == PRES_REGTAB_IMMED ? 0 : table == PRES_REGTAB_CONST ? plan->const_base : plan->temp_base)
            + opr->reg.offset + comp;
}

/* The preshader's instructions, one op for each component. FALSE leaves them to execute_preshader(). */
static BOOL plan_ops(struct eval_plan *plan, struct d3dx_preshader *pres, unsigned int constants,
        unsigned int spare_out, BYTE *written)
{
    struct d3dx_regstore *rs = &pres->regs;
    struct plan_op *op = plan->ops;
    unsigned int i, j, k, src[3], reg;

    plan->pure = TRUE;
    for (i = 0; i < pres->ins_count; ++i)
    {
        const struct d3dx_pres_ins *ins = &pres->ins[i];
        const struct op_info *oi = &pres_op_info[ins->op];
        unsigned int comps = oi->func_all_comps ? 1 : ins->component_count;

        if (oi->func_all_comps && oi->input_count * ins->component_count > ARGS_ARRAY_SIZE)
            return FALSE;
        for (j = 0; j < comps; ++j, ++op)
        {
            BOOL call = oi->func_all_comps || oi->input_count > 3 || ins->output.reg.table == PRES_REGTAB_OBCONST
                    || ins->output.reg.table == PRES_REGTAB_OICONST;

            memset(op, 0, sizeof(*op));
            op->op = ins->op;
            op->kind = call ? PLAN_OP_CALL : PLAN_OP_FUNC;
            src[0] = src[1] = src[2] = 0;
            for (k = 0; k < oi->input_count; ++k)
            {
                unsigned int n = oi->func_all_comps && !(ins->scalar_op && !k) ? ins->component_count : 1, m;

                for (m = 0; m < n; ++m)
                {
                    reg = plan_operand(plan, rs, &ins->inputs[k], (ins->scalar_op && !k ? 0 : j) + m);
                    if (reg == ~0u)
                        return FALSE;
                    if (reg >= plan->temp_base && !written[reg - plan->temp_base])
                        plan->pure = FALSE;
                    if (!m && k < 3)
                        src[k] = reg;
                }
            }
            op->a = src[0];
            op->b = src[1];
            op->c = src[2];
            op->temp = constants + PLAN_SPARE;
            op->out = spare_out;
            if (ins->output.reg.table == PRES_REGTAB_TEMP)
            {
                op->temp = plan->temp_base + ins->output.reg.offset + j;
                written[ins->output.reg.offset + j] = 1;
            }
            else if (ins->output.reg.table == PRES_REGTAB_OCONST)
                op->out = ins->output.reg.offset + j;
            else if (ins->output.reg.table != PRES_REGTAB_OBCONST && ins->output.reg.table != PRES_REGTAB_OICONST)
                return FALSE;
            if (call)
            {
                /* plan_execute() reads a, b and c for every kind */
                op->a = op->b = op->c = 0;
                op->temp = i;
                op->out = j;
                continue;
            }
            switch (ins->op)
            {
                case PRESHADER_OP_MOV:
                case PRESHADER_OP_NEG:
                    op->kind = PLAN_OP_MAD;
                    op->b = constants + (ins->op == PRESHADER_OP_MOV ? PLAN_ONE : PLAN_MINUS_ONE);
                    op->c = constants + PLAN_MINUS_ZERO;
                    break;
                case PRESHADER_OP_ADD:
                    op->kind = PLAN_OP_MAD;
                    op->c = op->b;
                    op->b = constants + PLAN_ONE;
                    break;
                case PRESHADER_OP_MUL:
                    op->kind = PLAN_OP_MAD;
                    op->c = constants + PLAN_MINUS_ZERO;
                    break;
                case PRESHADER_OP_CMP:
                    op->kind = PLAN_OP_CMP;
                    break;
                default:
                    break;
            }
        }
    }
    plan->op_count = op - plan->ops;
    return TRUE;
}

/* every input of the preshader has one set of constants, so the sets' parameters are the inputs */
static BOOL plan_inputs_match(const struct d3dx_const_tab *tab)
{
    unsigned int i, j;

    if (tab->const_set_count != tab->input_count)
        return FALSE;
    for (i = 0; i < tab->input_count; ++i)
    {
        if (!tab->const_set[i].param || tab->const_set[i].table != PRES_REGTAB_CONST)
            return FALSE;
        for (j = 0; j < tab->input_count; ++j)
            if (tab->const_set[j].param && &tab->const_set[j].param->top_level_param->param == tab->inputs_param[i])
                break;
        if (j == tab->input_count)
            return FALSE;
    }
    return TRUE;
}

static void plan_create(struct d3dx_param_eval *peval)
{
    struct d3dx_const_tab *in = &peval->pres.inputs, *tab = &peval->shader_inputs;
    unsigned int i, ops = 0, regs, temps, outs, size, end = 0;
    struct d3dx_regstore *rs = &peval->pres.regs;
    BOOL overlap = FALSE;
    struct eval_plan *plan;
    BYTE *p, *written;

    peval->plan_tried = TRUE;
    if (tab->const_set_count > PLAN_MAX_SETS || in->const_set_count > PLAN_MAX_SETS || !plan_inputs_match(in))
        return;
    for (i = 0; i < peval->pres.ins_count; ++i)
        ops += peval->pres.ins[i].component_count;

    temps = get_offset_reg(PRES_REGTAB_TEMP, rs->table_sizes[PRES_REGTAB_TEMP]);
    outs = get_offset_reg(PRES_REGTAB_OCONST, rs->table_sizes[PRES_REGTAB_OCONST]);
    regs = get_offset_reg(PRES_REGTAB_CONST, rs->table_sizes[PRES_REGTAB_IMMED] + rs->table_sizes[PRES_REGTAB_CONST])
            + temps + PLAN_CONSTANTS;
    if (regs > 0xffff || outs > 0xffff || peval->pres.ins_count > 0xffff)
        return;

    size = sizeof(*plan) + (in->const_set_count + tab->const_set_count) * (sizeof(ULONG64 *) + sizeof(struct plan_set))
            + 2 * tab->const_set_count * sizeof(struct plan_range) + regs * sizeof(double)
            + ops * sizeof(struct plan_op) + temps;
    if (!(p = calloc(1, size)))
        return;
    plan = (struct eval_plan *)p;
    p += sizeof(*plan);
    plan->pres_count = in->const_set_count;
    plan->set_count = tab->const_set_count;
    plan->const_base = get_offset_reg(PRES_REGTAB_IMMED, rs->table_sizes[PRES_REGTAB_IMMED]);
    plan->temp_base = regs - PLAN_CONSTANTS - temps;
    plan->out = rs->tables[PRES_REGTAB_OCONST];
    plan->pres_versions = (const ULONG64 **)p;
    p += plan->pres_count * sizeof(ULONG64 *);
    plan->versions = (const ULONG64 **)p;
    p += plan->set_count * sizeof(ULONG64 *);
    plan->pres_sets = (struct plan_set *)p;
    p += plan->pres_count * sizeof(struct plan_set);
    plan->sets = (struct plan_set *)p;
    p += plan->set_count * sizeof(struct plan_set);
    plan->regs = (double *)p;
    p += regs * sizeof(double);
    plan->ranges = (struct plan_range *)p;
    p += plan->set_count * sizeof(struct plan_range);
    plan->runs = (struct plan_range *)p;
    p += plan->set_count * sizeof(struct plan_range);
    plan->ops = (struct plan_op *)p;
    p += ops * sizeof(struct plan_op);
    written = p;

    plan->repeatable = TRUE;
    for (i = 0; i < plan->pres_count; ++i)
    {
        plan_describe_set(rs, &in->const_set[i], &plan->pres_sets[i]);
        plan->repeatable &= plan_set_repeatable(&in->const_set[i], &plan->pres_sets[i]);
    }
    for (i = 0; i < plan->set_count; ++i)
    {
        const struct d3dx_const_param_eval_output *set = &tab->const_set[i];
        struct plan_range *range = &plan->ranges[i], *run = &plan->runs[plan->run_count];

        plan_describe_set(rs, set, &plan->sets[i]);
        plan->repeatable &= plan_set_repeatable(set, &plan->sets[i]);
        if (!set->param)
            plan->pres_outputs |= (UINT64)1 << i;
        range->table = set->table;
        range->start = set->register_index;
        range->count = set->register_count * set->element_count;
        /* the sets are in order of their table and first register */
        if (i && range[-1].table != range->table)
            end = 0;
        overlap |= range->start < end;
        end = max(end, range->start + range->count);
        if (plan->run_count && run[-1].table == range->table && run[-1].start + run[-1].count == range->start)
            run[-1].count += range->count;
        else
        {
            *run = *range;
            ++plan->run_count;
        }
    }
    if (peval->pres.ins_count && plan->out)
    {
        const double *immed = rs->tables[PRES_REGTAB_IMMED];

        for (i = 0; i < plan->const_base; ++i)
            plan->regs[i] = immed[i];
        plan->regs[regs - PLAN_CONSTANTS + PLAN_ONE] = 1.0;
        plan->regs[regs - PLAN_CONSTANTS + PLAN_MINUS_ONE] = -1.0;
        plan->regs[regs - PLAN_CONSTANTS + PLAN_MINUS_ZERO] = -0.0;
        if (!plan_ops(plan, &peval->pres, regs - PLAN_CONSTANTS, outs, written))
            plan->op_count = 0;
        /* a parameter in a register of the preshader's: only another run brings the output back */
        plan->pure &= !overlap;
    }
    /* an impure preshader sees the temporaries of the run before */
    if (peval->pres.ins_count)
        plan->repeatable &= plan->op_count && plan->pure;
    plan_bind(plan, peval);
    peval->plan = plan;
}

/* ---- using it */

/* One of the few instructions the loop below doesn't know. */
static DECLSPEC_NOINLINE void plan_call(struct eval_plan *plan, struct d3dx_preshader *pres, const struct plan_op *op)
{
    const struct d3dx_pres_ins *ins = &pres->ins[op->temp];
    const struct op_info *oi = &pres_op_info[ins->op];
    unsigned int i, j, count = oi->func_all_comps ? ins->component_count : 1;
    double args[ARGS_ARRAY_SIZE], res;

    for (i = 0; i < oi->input_count; ++i)
        for (j = 0; j < count; ++j)
            args[i * count + j] = plan->regs[plan_operand(plan, &pres->regs, &ins->inputs[i],
                    ins->scalar_op && !i ? 0 : op->out + j)];
    res = oi->func(args, ins->component_count);
    if (ins->output.reg.table == PRES_REGTAB_TEMP)
        plan->regs[plan->temp_base + ins->output.reg.offset + op->out] = (float)res;
    else
        regstore_set_double(&pres->regs, ins->output.reg.table, ins->output.reg.offset + op->out, res);
}

/* an operation by its own function */
static double plan_function(const struct plan_op *op, const double *r)
{
    double args[3] = {r[op->a], r[op->b], r[op->c]};

    /* add's second operand is where the shared path has its last */
    if (op->op == PRESHADER_OP_ADD)
        args[1] = args[2];
    switch (op->op)
    {
        case PRESHADER_OP_RCP: return pres_rcp(args, 1);
        case PRESHADER_OP_MAX: return pres_max(args, 1);
        case PRESHADER_OP_MIN: return pres_min(args, 1);
        case PRESHADER_OP_FRC: return pres_frc(args, 1);
        default: return pres_op_info[op->op].func(args, 1);
    }
}

/* execute_preshader() */
static void plan_execute(struct eval_plan *plan, struct d3dx_preshader *pres)
{
    const struct plan_op *op = plan->ops, *end = op + plan->op_count;
    double *r = plan->regs;
    float *out = plan->out;

    for (; op < end; ++op)
    {
        const double a = r[op->a], b = r[op->b], c = r[op->c];
        const double mad = a * b + c, cmp = a >= 0.0 ? b : c;
        double v = op->kind == PLAN_OP_MAD ? mad : cmp;

        if (__builtin_expect(op->kind > PLAN_OP_CMP || v != v, 0))
        {
            if (op->kind == PLAN_OP_CALL)
            {
                plan_call(plan, pres, op);
                continue;
            }
            v = plan_function(op, r);
        }
        out[op->out] = v;
        r[op->temp] = (float)v;
    }
}

/* The dirty inputs of the preshader, and the preshader. */
static HRESULT plan_preshader(struct eval_plan *plan, struct d3dx_preshader *pres, UINT64 dirty)
{
    typedef double vec4d __attribute__((vector_size(32)));
    typedef UINT64 bits4 __attribute__((vector_size(32)));
    bits4 changed = {0};

    for (; dirty; dirty &= dirty - 1)
    {
        unsigned int i = __builtin_ctzll(dirty), j, count;
        const struct d3dx_const_param_eval_output *set = &pres->inputs.const_set[i];
        const float *in;
        double *regs;

        plan_stage(&pres->regs, &plan->pres_sets[i], set);
        if (!plan->op_count)
            continue;
        in = (const float *)pres->regs.tables[PRES_REGTAB_CONST] + set->register_index * 4;
        regs = plan->regs + plan->const_base + set->register_index * 4;
        count = set->register_count * set->element_count;
        for (j = 0; j < count; ++j)
        {
            plan_vec4 f;
            vec4d d, old;

            __builtin_memcpy(&f, in + j * 4, sizeof(f));
            __builtin_memcpy(&old, regs + j * 4, sizeof(old));
            d = __builtin_convertvector(f, vec4d);
            changed |= (bits4)d ^ (bits4)old;
            __builtin_memcpy(regs + j * 4, &d, sizeof(d));
        }
    }
    if (!plan->op_count)
        return execute_preshader(pres);
    if (!plan->pure || !plan->evaluated || (changed[0] | changed[1] | changed[2] | changed[3]))
        plan_execute(plan, pres);
    plan->evaluated = TRUE;
    return D3D_OK;
}

static FORCEINLINE HRESULT plan_send(ID3DXEffectStateManager *manager, struct IDirect3DDevice9 *device,
        D3DXPARAMETER_TYPE type, struct d3dx_regstore *rs, const struct plan_range *run)
{
    return set_constants_device(manager, device, type, run->table,
            (DWORD *)rs->tables[run->table] + get_offset_reg(run->table, run->start), run->start, run->count);
}

/* The dirty constants' values, into the registers. */
static FORCEINLINE void plan_stage_dirty(struct eval_plan *plan, struct d3dx_param_eval *peval, UINT64 dirty)
{
    unsigned int i;

    for (; dirty; dirty &= dirty - 1)
    {
        i = __builtin_ctzll(dirty);
        plan_stage(&peval->pres.regs, &plan->sets[i], &peval->shader_inputs.const_set[i]);
    }
}

/* set_constants() for the shader's own constants */
static HRESULT plan_upload(struct eval_plan *plan, struct d3dx_param_eval *peval, ULONG64 new_update_version,
        ID3DXEffectStateManager *manager, struct IDirect3DDevice9 *device, BOOL update_all, BOOL pres_dirty)
{
    struct d3dx_const_tab *tab = &peval->shader_inputs;
    struct d3dx_regstore *rs = &peval->pres.regs;
    ULONG64 update_version = tab->update_version;
    UINT64 dirty = plan_dirty(plan->versions, plan->set_count, update_version), mask;
    struct plan_range run = {PRES_REGTAB_COUNT};
    HRESULT hr, result = D3D_OK;
    unsigned int i;

    plan_stage_dirty(plan, peval, dirty);
    tab->update_version = new_update_version;

    if (update_all)
    {
        for (i = 0; i < plan->run_count; ++i)
            if (FAILED(hr = plan_send(manager, device, peval->param_type, rs, &plan->runs[i])))
                result = hr;
        return result;
    }

    mask = pres_dirty ? dirty | plan->pres_outputs : dirty;
    while (mask)
    {
        const struct plan_range *range;

        i = __builtin_ctzll(mask);
        mask &= mask - 1;
        range = &plan->ranges[i];
        if (range->table == run.table && run.start + run.count == range->start)
        {
            run.count += range->count;
            continue;
        }
        if (run.count)
        {
            if (FAILED(hr = plan_send(manager, device, peval->param_type, rs, &run)))
                result = hr;
            /* a state manager that set a parameter meanwhile, or created an effect in the pool */
            if (plan->generation != peval->versions->generation)
                plan_bind(plan, peval);
            if (peval->versions->counter != new_update_version)
                mask |= plan_dirty(plan->versions, plan->set_count, update_version) & ~(UINT64)0 << i << 1;
        }
        run = *range;
    }
    if (run.count && FAILED(hr = plan_send(manager, device, peval->param_type, rs, &run)))
        result = hr;
    return result;
}

static HRESULT plan_constants(struct eval_plan *plan, struct d3dx_param_eval *peval, ULONG64 new_update_version,
        ID3DXEffectStateManager *manager, struct IDirect3DDevice9 *device, BOOL update_all, BOOL pres_dirty)
{
    BOOL uploading = peval->uploading;
    HRESULT hr;

    peval->uploading = TRUE;
    hr = plan_upload(plan, peval, new_update_version, manager, device, update_all, pres_dirty);
    peval->uploading = uploading;
    return hr;
}

#ifdef SWTOR_MANAGER_BATCH

static SIZE_T plan_method(D3DXPARAMETER_TYPE type, enum pres_reg_tables table)
{
    BOOL vs = type == D3DXPT_VERTEXSHADER;

    if (table == PRES_REGTAB_OCONST)
        return vs ? offsetof(ID3DXEffectStateManagerVtbl, SetVertexShaderConstantF)
                : offsetof(ID3DXEffectStateManagerVtbl, SetPixelShaderConstantF);
    if (table == PRES_REGTAB_OICONST)
        return vs ? offsetof(ID3DXEffectStateManagerVtbl, SetVertexShaderConstantI)
                : offsetof(ID3DXEffectStateManagerVtbl, SetPixelShaderConstantI);
    return vs ? offsetof(ID3DXEffectStateManagerVtbl, SetVertexShaderConstantB)
            : offsetof(ID3DXEffectStateManagerVtbl, SetPixelShaderConstantB);
}

BOOL d3dx_param_eval_prepare_batch(struct d3dx_param_eval *peval, struct manager_batch *batch)
{
    struct d3dx_preshader *pres = &peval->pres;
    struct eval_plan *plan;
    unsigned int i;
    UINT64 dirty;

    if (!peval->plan_tried)
        plan_create(peval);
    /* When the shader can't be set, or the manager sets a parameter meanwhile, the constants are evaluated
     * a second time. A manager that begins a pass while it gets these registers would see the values of a
     * shader that can't be set. */
    if (peval->uploading || !(plan = peval->plan) || !plan->repeatable || !plan->run_count
            || batch->count + plan->run_count + peval->sampler_call_count > BATCH_MAX_CALLS)
        return FALSE;

    batch->counter = &peval->versions->counter;
    batch->version = next_update_version(peval->versions);
    batch->evaluated[0] = &pres->inputs.update_version;
    batch->evaluated[1] = &peval->shader_inputs.update_version;
    if (plan->generation != peval->versions->generation)
        plan_bind(plan, peval);
    if ((dirty = plan_dirty(plan->pres_versions, plan->pres_count, pres->inputs.update_version)))
        plan_preshader(plan, pres, dirty);
    plan_stage_dirty(plan, peval, plan_dirty(plan->versions, plan->set_count, peval->shader_inputs.update_version));

    for (i = 0; i < plan->run_count; ++i)
    {
        const struct plan_range *run = &plan->runs[i];
        struct manager_call *call = &batch->calls[batch->count++];

        call->method = plan_method(peval->param_type, run->table);
        call->args[0] = run->start;
        call->args[1] = (ULONG_PTR)((DWORD *)pres->regs.tables[run->table] + get_offset_reg(run->table, run->start));
        call->args[2] = run->count;
    }
    return TRUE;
}

#endif /* SWTOR_MANAGER_BATCH */

#endif /* __WINE_SWTOR_EVAL_H */
