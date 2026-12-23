/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 6 (review r1 findings 1, 4, 10, 11): a reference
 * evaluator for the small Mesa 21.3.9 NIR shaders of
 * tests/host/chrome9_nir26_test.c, so that a pass's result is checked by
 * what the shader computes and not only by its shape.  It runs one
 * invocation of the entrypoint: structured control flow (if, loop, break,
 * continue), phis by the predecessor block the walk came from, 21.3.9
 * registers (nir_register sources and destinations, as a peel leaves them
 * before nir_lower_regs_to_ssa_impl), load_const, undef (zero), the scalar
 * 32-bit float/int ALU opcodes the cases use (any other opcode fails the
 * case), load_deref/store_deref of whole variables, and texture
 * instructions, which return the texel the case supplies.  Loops are bounded
 * (EVAL_MAX_STEPS block executions), so a miscompiled loop fails instead of
 * hanging. */
#ifndef CHROME9_NIR_EVAL_H
#define CHROME9_NIR_EVAL_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nir.h"

#define EVAL_MAX_STEPS 4096u
#define EVAL_MAX_VARS 8u

struct eval_value {
   uint32_t c[NIR_MAX_VEC_COMPONENTS];
};

struct eval {
   struct eval_value *ssa;
   struct eval_value *reg;
   unsigned ssa_count, reg_count;
   const nir_variable *var[EVAL_MAX_VARS];
   struct eval_value var_value[EVAL_MAX_VARS];
   unsigned vars;
   float texel[4];
   nir_block *prev;
   int jump; /* 0, nir_jump_break or nir_jump_continue + 1 */
   unsigned steps;
   const char *error;
};

static inline float
eval_f(uint32_t u)
{
   float f;
   memcpy(&f, &u, sizeof(f));
   return f;
}

static inline uint32_t
eval_u(float f)
{
   uint32_t u;
   memcpy(&u, &f, sizeof(u));
   return u;
}

static struct eval_value *
eval_var(struct eval *e, const nir_variable *var)
{
   for (unsigned i = 0; i < e->vars; i++) {
      if (e->var[i] == var)
         return &e->var_value[i];
   }
   if (e->vars == EVAL_MAX_VARS) {
      e->error = "too many variables";
      return &e->var_value[0];
   }
   e->var[e->vars] = var;
   memset(&e->var_value[e->vars], 0, sizeof(e->var_value[0]));
   return &e->var_value[e->vars++];
}

/* A source's value: an SSA def's or a register's. */
static const struct eval_value *
eval_src(struct eval *e, const nir_src *src)
{
   if (src->is_ssa) {
      if (src->ssa->index >= e->ssa_count) {
         e->error = "SSA index out of range";
         return &e->ssa[0];
      }
      return &e->ssa[src->ssa->index];
   }
   if (src->reg.indirect || src->reg.reg->index >= e->reg_count) {
      e->error = "unsupported register source";
      return &e->reg[0];
   }
   return &e->reg[src->reg.reg->index];
}

static void
eval_write(struct eval *e, const nir_dest *dest, unsigned write_mask, const struct eval_value *v)
{
   if (dest->is_ssa) {
      e->ssa[dest->ssa.index] = *v;
      return;
   }
   if (dest->reg.indirect || dest->reg.reg->index >= e->reg_count) {
      e->error = "unsupported register destination";
      return;
   }
   for (unsigned c = 0; c < NIR_MAX_VEC_COMPONENTS; c++) {
      if (write_mask & (1u << c))
         e->reg[dest->reg.reg->index].c[c] = v->c[c];
   }
}

static uint32_t
eval_alu_component(struct eval *e, const nir_alu_instr *alu, unsigned comp)
{
   uint32_t s[4] = { 0 };
   const nir_op_info *info = &nir_op_infos[alu->op];

   for (unsigned i = 0; i < info->num_inputs; i++) {
      unsigned swz = info->input_sizes[i] ? alu->src[i].swizzle[0] : alu->src[i].swizzle[comp];
      uint32_t v = eval_src(e, &alu->src[i].src)->c[swz];
      if (nir_alu_type_get_base_type(info->input_types[i]) == nir_type_float) {
         float f = eval_f(v);
         if (alu->src[i].abs)
            f = fabsf(f);
         if (alu->src[i].negate)
            f = -f;
         v = eval_u(f);
      } else if (alu->src[i].negate) {
         v = -v;
      }
      s[i] = v;
   }
   float a = eval_f(s[0]), b = eval_f(s[1]), c = eval_f(s[2]);
   switch (alu->op) {
   case nir_op_mov: return s[0];
   case nir_op_vec2:
   case nir_op_vec3:
   case nir_op_vec4: return eval_src(e, &alu->src[comp].src)->c[alu->src[comp].swizzle[0]];
   case nir_op_fadd: return eval_u(a + b);
   case nir_op_fsub: return eval_u(a - b);
   case nir_op_fmul: return eval_u(a * b);
   case nir_op_ffma: return eval_u(fmaf(a, b, c));
   case nir_op_fneg: return eval_u(-a);
   case nir_op_fabs: return eval_u(fabsf(a));
   case nir_op_fsat: return eval_u(a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a);
   case nir_op_fmin: return eval_u(fminf(a, b));
   case nir_op_fmax: return eval_u(fmaxf(a, b));
   case nir_op_frcp: return eval_u(1.0f / a);
   case nir_op_fsqrt: return eval_u(sqrtf(a));
   case nir_op_flt: return a < b;
   case nir_op_fge: return a >= b;
   case nir_op_feq: return a == b;
   case nir_op_fneu: return a != b;
   case nir_op_bcsel: return s[0] ? s[1] : s[2];
   case nir_op_b2f32: return eval_u(s[0] ? 1.0f : 0.0f);
   case nir_op_iadd: return s[0] + s[1];
   case nir_op_iand: return s[0] & s[1];
   case nir_op_ior: return s[0] | s[1];
   case nir_op_inot: return alu->dest.dest.is_ssa && alu->dest.dest.ssa.bit_size == 1 ? !s[0] : ~s[0];
   case nir_op_ilt: return (int32_t)s[0] < (int32_t)s[1];
   case nir_op_ige: return (int32_t)s[0] >= (int32_t)s[1];
   case nir_op_ieq: return s[0] == s[1];
   case nir_op_ine: return s[0] != s[1];
   default:
      e->error = nir_op_infos[alu->op].name;
      return 0;
   }
}

static void
eval_instr(struct eval *e, nir_instr *instr)
{
   struct eval_value v;
   memset(&v, 0, sizeof(v));

   switch (instr->type) {
   case nir_instr_type_alu: {
      nir_alu_instr *alu = nir_instr_as_alu(instr);
      unsigned n = alu->dest.dest.is_ssa ? alu->dest.dest.ssa.num_components
                                         : alu->dest.dest.reg.reg->num_components;
      for (unsigned c = 0; c < n; c++) {
         if (alu->dest.dest.is_ssa || (alu->dest.write_mask & (1u << c)))
            v.c[c] = eval_alu_component(e, alu, c);
      }
      if (alu->dest.saturate) {
         for (unsigned c = 0; c < n; c++) {
            float f = eval_f(v.c[c]);
            v.c[c] = eval_u(f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f);
         }
      }
      eval_write(e, &alu->dest.dest, alu->dest.write_mask, &v);
      break;
   }
   case nir_instr_type_load_const: {
      nir_load_const_instr *lc = nir_instr_as_load_const(instr);
      for (unsigned c = 0; c < lc->def.num_components; c++)
         v.c[c] = lc->def.bit_size == 1 ? lc->value[c].b : lc->value[c].u32;
      e->ssa[lc->def.index] = v;
      break;
   }
   case nir_instr_type_ssa_undef:
      e->ssa[nir_instr_as_ssa_undef(instr)->def.index] = v;
      break;
   case nir_instr_type_deref:
      break;
   case nir_instr_type_intrinsic: {
      nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
      switch (intr->intrinsic) {
      case nir_intrinsic_load_deref: {
         nir_deref_instr *deref = nir_src_as_deref(intr->src[0]);
         if (deref->deref_type != nir_deref_type_var) {
            e->error = "load of a non-variable deref";
            return;
         }
         eval_write(e, &intr->dest, ~0u, eval_var(e, deref->var));
         break;
      }
      case nir_intrinsic_store_deref: {
         nir_deref_instr *deref = nir_src_as_deref(intr->src[0]);
         if (deref->deref_type != nir_deref_type_var) {
            e->error = "store to a non-variable deref";
            return;
         }
         struct eval_value *dst = eval_var(e, deref->var);
         const struct eval_value *val = eval_src(e, &intr->src[1]);
         unsigned mask = nir_intrinsic_write_mask(intr);
         for (unsigned c = 0; c < NIR_MAX_VEC_COMPONENTS; c++) {
            if (mask & (1u << c))
               dst->c[c] = val->c[c];
         }
         break;
      }
      default:
         e->error = nir_intrinsic_infos[intr->intrinsic].name;
         return;
      }
      break;
   }
   case nir_instr_type_tex: {
      nir_tex_instr *tex = nir_instr_as_tex(instr);
      for (unsigned c = 0; c < 4; c++)
         v.c[c] = eval_u(e->texel[c]);
      eval_write(e, &tex->dest, ~0u, &v);
      break;
   }
   case nir_instr_type_jump: {
      nir_jump_instr *jump = nir_instr_as_jump(instr);
      if (jump->type != nir_jump_break && jump->type != nir_jump_continue) {
         e->error = "unsupported jump";
         return;
      }
      e->jump = (int)jump->type + 1;
      break;
   }
   case nir_instr_type_phi:
      break; /* read at block entry */
   default:
      e->error = "unsupported instruction";
      break;
   }
}

static void
eval_block(struct eval *e, nir_block *block)
{
   if (++e->steps > EVAL_MAX_STEPS) {
      e->error = "step bound reached (non-terminating loop?)";
      return;
   }
   /* Every phi reads its source from the block the walk came from, all
    * before any of them is written. */
   struct eval_value phis[16];
   nir_phi_instr *phi_of[16];
   unsigned nphi = 0;
   nir_foreach_instr(instr, block) {
      if (instr->type != nir_instr_type_phi)
         break;
      nir_phi_instr *phi = nir_instr_as_phi(instr);
      const nir_phi_src *from = NULL;
      nir_foreach_phi_src(src, phi) {
         if (src->pred == e->prev)
            from = src;
      }
      if (!from || nphi == 16) {
         e->error = "phi without a source from the predecessor walked";
         return;
      }
      phis[nphi] = *eval_src(e, &from->src);
      phi_of[nphi++] = phi;
   }
   for (unsigned i = 0; i < nphi; i++)
      e->ssa[phi_of[i]->dest.ssa.index] = phis[i];

   nir_foreach_instr(instr, block) {
      if (e->error)
         return;
      eval_instr(e, instr);
      if (e->jump)
         break;
   }
   e->prev = block;
}

static void
eval_cf_list(struct eval *e, struct exec_list *list)
{
   foreach_list_typed(nir_cf_node, node, node, list) {
      if (e->error || e->jump)
         return;
      switch (node->type) {
      case nir_cf_node_block:
         eval_block(e, nir_cf_node_as_block(node));
         break;
      case nir_cf_node_if: {
         nir_if *nif = nir_cf_node_as_if(node);
         bool cond = eval_src(e, &nif->condition)->c[0] != 0;
         eval_cf_list(e, cond ? &nif->then_list : &nif->else_list);
         break;
      }
      case nir_cf_node_loop: {
         nir_loop *loop = nir_cf_node_as_loop(node);
         for (;;) {
            eval_cf_list(e, &loop->body);
            if (e->error)
               return;
            if (e->jump == (int)nir_jump_break + 1) {
               e->jump = 0;
               break;
            }
            e->jump = 0;
         }
         break;
      }
      default:
         e->error = "unsupported control flow";
         return;
      }
   }
}

/* Runs the entrypoint with `in` (the variable named "in", components
 * in[0..3]) and the texel; returns the value of the output variable named
 * `out_name`, or fails the case through `fail_fn` with the evaluator's
 * error. */
static struct eval_value
eval_shader(nir_shader *shader, const float in[4], const float texel[4], const char *out_name,
            void (*fail_fn)(int line, const char *what))
{
   nir_function_impl *impl = nir_shader_get_entrypoint(shader);
   nir_index_ssa_defs(impl);
   nir_index_local_regs(impl);

   struct eval e;
   memset(&e, 0, sizeof(e));
   e.ssa_count = impl->ssa_alloc ? impl->ssa_alloc : 1;
   e.reg_count = impl->reg_alloc ? impl->reg_alloc : 1;
   e.ssa = calloc(e.ssa_count, sizeof(*e.ssa));
   e.reg = calloc(e.reg_count, sizeof(*e.reg));
   if (!e.ssa || !e.reg)
      fail_fn(__LINE__, "out of memory");
   if (texel)
      memcpy(e.texel, texel, sizeof(e.texel));

   const nir_variable *out = NULL;
   nir_foreach_variable_in_shader(var, shader) {
      if (var->name && !strcmp(var->name, "in") && in) {
         struct eval_value *v = eval_var(&e, var);
         for (unsigned c = 0; c < 4; c++)
            v->c[c] = eval_u(in[c]);
      }
      if (var->name && !strcmp(var->name, out_name))
         out = var;
   }
   if (!out)
      fail_fn(__LINE__, "no output variable");

   e.prev = NULL;
   eval_cf_list(&e, &impl->body);
   struct eval_value result = *eval_var(&e, out);
   const char *error = e.error;
   free(e.ssa);
   free(e.reg);
   if (error) {
      char what[160];
      snprintf(what, sizeof(what), "evaluator: %s", error);
      fail_fn(__LINE__, what);
   }
   return result;
}

#endif
