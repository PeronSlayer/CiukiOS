/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4: Mesa 26.2.2 NIR helpers that the Chrome9 driver and
 * the ported 26.2.2 passes (third_party/mesa-26.2.2-nir) call and the
 * CiukiOS 21.3.9 core lacks, restated on 21.3.9 NIR.  Sources, Mesa 26.2.2
 * (MIT, the Mesa authors): nir.c:2107 nir_cf_node_cf_tree_prev, :2959
 * nir_instr_can_speculate, :4013 nir_block_contains_work;
 * nir_opt_remove_phis.c:190 nir_remove_single_src_phis_block;
 * nir_deref.c:782-848 nir_rematerialize_deref_in_use_blocks;
 * nir_search_helpers.h:594 is_only_used_by_fadd; nir_range_analysis.h:44-76
 * fp_class (answered from 21.3.9 nir_analyze_range); nir.h nir_loop.do_while
 * (kept in a side table, copied by the driver's nir_shader_clone as
 * nir_clone.c:619 copies the field, part 6); nir_lower_io.c:104-205
 * nir_add_io_offset (fx-chromeh6 part 5, for the ported
 * nir_opt_shrink_vectors).  Compiled with mesa26.h like the driver; the
 * definitions carry chrome9_ names (part 6, review r1 finding 14). */
#include <assert.h>
#include <stdalign.h>
#include <string.h>

#include "nir.h"
#include "nir_builder.h"
#include "nir_range_analysis.h"
#include "util/hash_table.h"
#include "util/ralloc.h"
#include "util/set.h"
#include "util/simple_mtx.h"

nir_block *
chrome9_nir_cf_node_cf_tree_prev(nir_cf_node *node)
{
   if (node->type == nir_cf_node_block)
      return nir_block_cf_tree_prev(nir_cf_node_as_block(node));
   else if (node->type == nir_cf_node_function)
      return NULL;
   else
      return nir_cf_node_as_block(nir_cf_node_prev(node));
}

bool
chrome9_nir_block_contains_work(nir_block *block)
{
   if (!nir_cf_node_is_last(&block->cf_node))
      return true;

   nir_foreach_instr(instr, block) {
      if (instr->type == nir_instr_type_phi)
         continue;
      if (instr->type != nir_instr_type_alu ||
          !(nir_op_is_vec(nir_instr_as_alu(instr)->op) ||
            nir_instr_as_alu(instr)->op == nir_op_mov))
         return true;
   }

   return false;
}

/* 21.3.9 tex instructions have no can_speculate flag (26.2.2 sets it only
 * where a frontend proves the fetch safe): never speculated, as an unset
 * 26.2.2 flag reads. */
bool
chrome9_nir_instr_can_speculate(nir_instr *instr)
{
   nir_intrinsic_instr *intr;

   switch (instr->type) {
   case nir_instr_type_ssa_undef:
   case nir_instr_type_load_const:
   case nir_instr_type_alu:
   case nir_instr_type_deref:
      return true;

   case nir_instr_type_tex:
      return false;

   case nir_instr_type_intrinsic:
      intr = nir_instr_as_intrinsic(instr);

      if (!nir_intrinsic_can_reorder(intr))
         return false;

      /* 26.2.2 reads ACCESS_CAN_SPECULATE here; 21.3.9 has no such access
       * bit (shader_enums.h ends at ACCESS_STREAM_CACHE_POLICY), so an
       * access-qualified intrinsic reads as the unset flag: not
       * speculatable. */
      if (nir_intrinsic_has_access(intr))
         return false;

      /* Intrinsics without ACCESS are speculatable if they can be reordered. */
      return true;

   case nir_instr_type_call:
   case nir_instr_type_jump:
   case nir_instr_type_phi:
   default:
      return false;
   }
}

bool
chrome9_nir_remove_single_src_phis_block(nir_block *block)
{
   assert(nir_block_num_preds(block) <= 1);
   bool progress = false;
   nir_foreach_phi_safe(phi, block) {
      nir_def *def = NULL;
      nir_foreach_phi_src(src, phi) {
         def = src->src.ssa;
         break;
      }

      if (!def) {
         nir_builder b = nir_builder_create(nir_cf_node_get_function(&block->cf_node));
         b.cursor = nir_after_phis(block);
         def = nir_undef(&b, phi->dest.ssa.num_components, phi->dest.ssa.bit_size);
      }

      nir_def_replace(&phi->dest.ssa, def);
      progress = true;
   }
   return progress;
}

struct rematerialize_deref_state {
   bool progress;
   nir_builder builder;
   nir_block *block;
};

static nir_deref_instr *
rematerialize_deref_in_block(nir_deref_instr *deref,
                             struct rematerialize_deref_state *state)
{
   if (deref->instr.block == state->block)
      return deref;

   nir_builder *b = &state->builder;
   nir_instr *new_instr = nir_instr_clone(b->shader, &deref->instr);
   nir_deref_instr *new_deref = nir_instr_as_deref(new_instr);

   if (deref->deref_type != nir_deref_type_var) {
      nir_deref_instr *parent = nir_src_as_deref(deref->parent);
      if (parent) {
         parent = rematerialize_deref_in_block(parent, state);
         new_deref->parent = nir_src_for_ssa(&parent->dest.ssa);
      }
   }

   nir_builder_instr_insert(b, new_instr);

   return new_deref;
}

static bool
rematerialize_deref_src(nir_src *src, void *_state)
{
   struct rematerialize_deref_state *state = _state;

   nir_deref_instr *deref = nir_src_as_deref(*src);
   if (!deref)
      return true;

   nir_deref_instr *block_deref = rematerialize_deref_in_block(deref, state);
   if (block_deref != deref) {
      nir_src_rewrite(src, &block_deref->dest.ssa);
      nir_deref_instr_remove_if_unused(deref);
      state->progress = true;
   }

   return true;
}

bool
chrome9_nir_rematerialize_deref_in_use_blocks(nir_deref_instr *instr)
{
   if (nir_deref_instr_remove_if_unused(instr))
      return true;

   struct rematerialize_deref_state state = {
      .builder = nir_builder_create(nir_cf_node_get_function(&instr->instr.block->cf_node))
   };

   nir_foreach_use_including_if_safe(use, &instr->dest.ssa) {
      state.block = nir_src_get_block(use);
      state.builder.cursor = nir_before_src(use);
      rematerialize_deref_src(use, &state);
   }

   return state.progress;
}

bool
chrome9_is_only_used_by_fadd(const nir_alu_instr *instr)
{
   nir_foreach_use(src, &instr->dest.dest.ssa) {
      const nir_instr *const user_instr = src->parent_instr;
      if (user_instr->type != nir_instr_type_alu)
         return false;

      const nir_alu_instr *const user_alu = nir_instr_as_alu(user_instr);
      assert(instr != user_alu);

      if (user_alu->op == nir_op_fneg || user_alu->op == nir_op_fabs) {
         if (!chrome9_is_only_used_by_fadd(user_alu))
            return false;
      } else if (user_alu->op != nir_op_fadd) {
         return false;
      }
   }

   /* 26.2.2 iterates the non-if uses only (nir_foreach_use); an if use is
    * not an fadd. */
   return list_is_empty(&instr->dest.dest.ssa.if_uses);
}

/* 26.2.2 nir_loop.do_while: set by nir_opt_loop's initial-break peel so the
 * rotated loop is not peeled again.  21.3.9 nir_loop has no spare field (its
 * control is compared for equality and divergent starts true), so the
 * rotated loops are kept in a process-wide set; a ralloc destructor on the
 * loop drops the entry when the loop is freed.  A nir_loop is ralloc'd with
 * no destructor of its own (21.3.9 nir.c nir_loop_create). */
static simple_mtx_t chrome9_do_while_lock = _SIMPLE_MTX_INITIALIZER_NP;
static struct set *chrome9_do_while_loops;

static void
chrome9_do_while_release(void *loop)
{
   simple_mtx_lock(&chrome9_do_while_lock);
   if (chrome9_do_while_loops)
      _mesa_set_remove_key(chrome9_do_while_loops, loop);
   simple_mtx_unlock(&chrome9_do_while_lock);
}

bool
chrome9_nir_loop_do_while(const nir_loop *loop)
{
   bool found;

   simple_mtx_lock(&chrome9_do_while_lock);
   found = chrome9_do_while_loops &&
           _mesa_set_search(chrome9_do_while_loops, loop);
   simple_mtx_unlock(&chrome9_do_while_lock);
   return found;
}

void
chrome9_nir_loop_set_do_while(nir_loop *loop)
{
   simple_mtx_lock(&chrome9_do_while_lock);
   if (!chrome9_do_while_loops)
      chrome9_do_while_loops = _mesa_pointer_set_create(NULL);
   if (chrome9_do_while_loops &&
       !_mesa_set_search(chrome9_do_while_loops, loop)) {
      _mesa_set_add(chrome9_do_while_loops, loop);
      ralloc_set_destructor(loop, chrome9_do_while_release);
   }
   simple_mtx_unlock(&chrome9_do_while_lock);
}

/* 26.2.2 nir_clone.c:619 clone_loop: "nloop->do_while = loop->do_while".
 * The clone has the source's control-flow tree node for node
 * (nir_clone.c clone_cf_list), so the marks are copied by walking both
 * trees together (fx-chromeh6 part 6, review r1 finding 10).  The 21.3.9
 * core's own clones (nir_opt_loop_unroll's copies of a loop body holding a
 * nested loop, nir_inline_functions) do not pass through here: a nested
 * loop copied there loses its mark, and nir_opt_loop may peel the copy
 * once more, which is a valid rotation that marks the copy again. */
static void
chrome9_copy_do_while_cf_list(const struct exec_list *src, struct exec_list *dst)
{
   struct exec_node *copy_node = exec_list_get_head(dst);

   foreach_list_typed(nir_cf_node, node, node, src) {
      nir_cf_node *copy = exec_node_data(nir_cf_node, copy_node, node);
      assert(!exec_node_is_tail_sentinel(copy_node) && copy->type == node->type);
      switch (node->type) {
      case nir_cf_node_if:
         chrome9_copy_do_while_cf_list(&nir_cf_node_as_if(node)->then_list,
                                       &nir_cf_node_as_if(copy)->then_list);
         chrome9_copy_do_while_cf_list(&nir_cf_node_as_if(node)->else_list,
                                       &nir_cf_node_as_if(copy)->else_list);
         break;
      case nir_cf_node_loop:
         if (chrome9_nir_loop_do_while(nir_cf_node_as_loop(node)))
            chrome9_nir_loop_set_do_while(nir_cf_node_as_loop(copy));
         chrome9_copy_do_while_cf_list(&nir_cf_node_as_loop(node)->body,
                                       &nir_cf_node_as_loop(copy)->body);
         break;
      default:
         break;
      }
      copy_node = copy_node->next;
   }
}

nir_shader *
chrome9_nir_shader_clone(void *mem_ctx, const nir_shader *s)
{
   nir_shader *clone = (nir_shader_clone)(mem_ctx, s);
   const struct exec_node *copy_node = exec_list_get_head_const(&clone->functions);

   foreach_list_typed(nir_function, function, node, &s->functions) {
      const nir_function *copy = exec_node_data(nir_function, copy_node, node);
      assert(!exec_node_is_tail_sentinel(copy_node) && !function->impl == !copy->impl);
      if (function->impl)
         chrome9_copy_do_while_cf_list(&function->impl->body, &copy->impl->body);
      copy_node = copy_node->next;
   }
   return clone;
}

/* 26.2.2 nir_range_analysis fp classes, answered from 21.3.9
 * nir_analyze_range (nir_range_analysis.h:37-56): the 21.3.9 result is a
 * sign range plus is_integral, is_a_number and is_finite, so the class
 * mask returned is the superset of every class that result admits.  The
 * driver only uses a cleared bit as proof, so a superset proves less, never
 * something false. */
chrome9_fp_class_state
chrome9_create_fp_analysis_state(nir_function_impl *impl)
{
   chrome9_fp_class_state state = {
      .range_ht = _mesa_pointer_hash_table_create(NULL),
   };

   (void)impl;
   return state;
}

void
chrome9_free_fp_analysis_state(chrome9_fp_class_state *state)
{
   _mesa_hash_table_destroy(state->range_ht, NULL);
   state->range_ht = NULL;
}

uint16_t
chrome9_analyze_fp_class(chrome9_fp_class_state *state, const nir_def *def)
{
   /* nir_analyze_range() answers for an ALU source: wrap the value in an
    * unlinked float operation on the stack (fneg reads a float source; its
    * own result is not analysed and it joins no use list). */
   alignas(nir_alu_instr) unsigned char storage[sizeof(nir_alu_instr) +
                                                sizeof(nir_alu_src)];
   nir_alu_instr *probe = (nir_alu_instr *)storage;
   uint16_t mask = 0;

   memset(storage, 0, sizeof(storage));
   probe->instr.type = nir_instr_type_alu;
   probe->op = nir_op_fneg;
   probe->dest.write_mask = 1;
   probe->dest.dest.is_ssa = true;
   probe->dest.dest.ssa.num_components = 1;
   probe->dest.dest.ssa.bit_size = def->bit_size;
   probe->src[0].src = nir_src_for_ssa((nir_def *)def);
   for (unsigned c = 0; c < def->num_components; c++) {
      struct ssa_result_range r;
      uint16_t m;

      probe->src[0].swizzle[0] = c;
      r = nir_analyze_range(state->range_ht, probe, 0);
      switch (r.range) {
      case lt_zero:
         m = CHROME9_FP_CLASS_ANY_NEG;
         break;
      case le_zero:
         m = CHROME9_FP_CLASS_ANY_NEG | CHROME9_FP_CLASS_ANY_ZERO;
         break;
      case gt_zero:
         m = CHROME9_FP_CLASS_ANY_POS;
         break;
      case ge_zero:
         m = CHROME9_FP_CLASS_ANY_POS | CHROME9_FP_CLASS_ANY_ZERO;
         break;
      case eq_zero:
         m = CHROME9_FP_CLASS_ANY_ZERO;
         break;
      case ne_zero:
         m = CHROME9_FP_CLASS_ANY_NEG | CHROME9_FP_CLASS_ANY_POS;
         break;
      default:
         m = CHROME9_FP_CLASS_ANY_NUMBER;
         break;
      }
      if (!r.is_a_number)
         m |= CHROME9_FP_CLASS_NAN;
      if (!r.is_integral)
         m |= CHROME9_FP_CLASS_NON_INTEGRAL;
      if (r.is_finite)
         m &= ~CHROME9_FP_CLASS_ANY_INF;
      mask |= m;
   }
   return mask;
}

/* Mesa 26.2.2 nir_lower_tex.c:196-264 lower_1d(), run as nir_lower_tex
 * runs it with only lower_1d set (nir_lower_tex.c:1636-1640: every 1D
 * sampler op).  21.3.9 names: tex->def is tex->dest.ssa. */
static bool
chrome9_lower_1d(nir_builder *b, nir_tex_instr *tex, void *data)
{
   (void)data;
   if (tex->sampler_dim != GLSL_SAMPLER_DIM_1D)
      return false;

   b->cursor = nir_before_instr(&tex->instr);

   nir_def *coords = nir_steal_tex_src(tex, nir_tex_src_coord);
   nir_def *offset = nir_steal_tex_src(tex, nir_tex_src_offset);
   nir_def *ddx = nir_steal_tex_src(tex, nir_tex_src_ddx);
   nir_def *ddy = nir_steal_tex_src(tex, nir_tex_src_ddy);

   /* Add in 2D sources to become a 2D operation */
   tex->sampler_dim = GLSL_SAMPLER_DIM_2D;

   if (coords) {
      /* We want to fetch texel 0 along the Y-axis. To do so, we sample at 0.5
       * to get texel 0 with correct handling of wrap modes.
       */
      nir_def *y = nir_imm_floatN_t(b, tex->op == nir_texop_txf ? 0.0 : 0.5,
                                    coords->bit_size);

      tex->coord_components++;

      if (tex->is_array && tex->op != nir_texop_lod) {
         assert(tex->coord_components == 3);

         nir_def *x = nir_channel(b, coords, 0);
         nir_def *idx = nir_channel(b, coords, 1);
         coords = nir_vec3(b, x, y, idx);
      } else {
         assert(tex->coord_components == 2);
         coords = nir_vec2(b, coords, y);
      }

      nir_tex_instr_add_src(tex, nir_tex_src_coord, coords);
   }

   if (offset) {
      nir_tex_instr_add_src(tex, nir_tex_src_offset,
                            nir_pad_vector_imm_int(b, offset, 0, 2));
   }

   if (ddx || ddy) {
      nir_tex_instr_add_src(tex, nir_tex_src_ddx,
                            nir_pad_vector_imm_int(b, ddx, 0, 2));

      nir_tex_instr_add_src(tex, nir_tex_src_ddy,
                            nir_pad_vector_imm_int(b, ddy, 0, 2));
   }

   /* Handle destination component mismatch for txs. */
   if (tex->op == nir_texop_txs) {
      b->cursor = nir_after_instr(&tex->instr);

      nir_def *dst;
      if (tex->is_array) {
         assert(tex->dest.ssa.num_components == 2);
         tex->dest.ssa.num_components = 3;

         /* For array, we take .xz to skip the newly added height */
         dst = nir_channels(b, &tex->dest.ssa, (1 << 0) | (1 << 2));
      } else {
         assert(tex->dest.ssa.num_components == 1);
         tex->dest.ssa.num_components = 2;

         dst = nir_channel(b, &tex->dest.ssa, 0);
      }

      nir_def_rewrite_uses_after(&tex->dest.ssa, dst);
   }
   return true;
}

bool
chrome9_nir_lower_tex_1d(nir_shader *shader)
{
   return nir_shader_tex_pass(shader, chrome9_lower_1d,
                              nir_metadata_block_index |
                              nir_metadata_dominance, NULL);
}

/* 26.2.2 nir_lower_io.c:104-205: nir_add_io_offset = nir_set_io_offset(intr,
 * nir_io_offset_iadd(b, intr, offset_diff_bytes)).  No 21.3.9 intrinsic has
 * the OFFSET_SHIFT index (26.2.2 nir_intrinsics.py: ssbo loads, stores and
 * atomics, the *_offset global forms; absent from 21.3.9 nir_intrinsics.py),
 * so nir_intrinsic_has_offset_shift is false for every 21.3.9 intrinsic and
 * both functions take their offset_shift-0 branches: the difference is
 * added in bytes (nir_iadd_imm of nir_ishl_imm(base, 0), which is the base
 * itself, 26.2.2 nir_builder.h:1249-1257) and the offset source is
 * rewritten to the sum.  The offset source is 26.2.2's
 * (nir_get_io_offset_src, mesa26.h). */
void
chrome9_nir_add_io_offset(nir_builder *b, nir_intrinsic_instr *intr,
                  int offset_diff_bytes)
{
   unsigned offset_diff = offset_diff_bytes;
   nir_src *base_offset_src = nir_get_io_offset_src(intr);
   assert(base_offset_src);

   nir_def *base_offset = base_offset_src->ssa;
   nir_def *offset = nir_iadd_imm(b, base_offset, offset_diff);

   /* nir_set_io_offset (a 21.3.9 SSA source has is_ssa set with its
    * value; an unset source is neither, as 26.2.2's NULL ssa). */
   nir_src *offset_src = nir_get_io_offset_src(intr);
   assert(offset_src);

   if (offset_src->is_ssa && offset_src->ssa) {
      nir_src_rewrite(offset_src, offset);
   } else {
      *offset_src = nir_src_for_ssa(offset);
   }
}
