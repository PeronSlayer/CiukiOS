/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4 (owner decision D1, 2026-12-21): the Mesa 26.2.2 names
 * the Chrome9 Gallium driver (rxrbln/via-chrome9 f27a5925,
 * mesa/src/gallium/drivers/chrome9) uses, spelled on the CiukiOS Gallium
 * 21.3.9 core. Forced (-include) into every unit of libchrome9 by
 * sdk/gallium/build.py (CHROME9); never into a core unit.
 *
 * Each definition below restates a Mesa 26.2.2 interface (MIT, The Mesa
 * authors) on the 21.3.9 one it replaces, with the 26.2.2 source line it
 * follows; where 26.2.2 renamed a 21.3.9 interface without changing it the
 * name is mapped. Interfaces whose 21.3.9 shape differs (members, framebuffer
 * surfaces, caps, ALU fast-math flags, derivative intrinsics) are not mapped
 * here: they are the adapted hunks of sdk/gallium/chrome9/patches, listed in
 * third_party/via-chrome9-f27a5925/PATCHES.md with the 26.2.2 interface each
 * replaces. Sources: archive.mesa3d.org mesa-26.2.2.tar.xz (SHA-256
 * eeb29ca7e56cfaa8e8a79538dcf834e3b18e501c31bef5145e959ea437cc4216) and
 * mesa-21.3.9.tar.xz (third_party/mesa-21.3.9/UPSTREAM.json). */
#ifndef CHROME9_MESA26_H
#define CHROME9_MESA26_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* ---- src/util ---------------------------------------------------------------- */
#include "util/u_dynarray.h"
#include "util/u_math.h"
/* 26.2.2 src/util/u_dynarray.h:218-243: the element type is the value's
 * (21.3.9 u_dynarray.h:171 names it as the second argument). */
#define util_dynarray_append_typed(buf, type, v)                                   \
   do {                                                                           \
      type __v = (v);                                                             \
      memcpy(util_dynarray_grow_bytes((buf), 1, sizeof(type)), &__v, sizeof(type)); \
   } while (0)
#define util_dynarray_append_array(buf, type, v, count)                            \
   do {                                                                           \
      memcpy(util_dynarray_grow_bytes((buf), count, sizeof(type)), v,             \
             sizeof(type) * (count));                                             \
   } while (0)
#undef util_dynarray_append
#define util_dynarray_append(buf, v) util_dynarray_append_typed(buf, __typeof__(v), v)

/* ---- src/compiler: shader stages and primitive types ------------------------- */
#include "compiler/shader_enums.h"
/* 26.2.2 shader_enums.h: gl_shader_stage became mesa_shader_stage. */
typedef gl_shader_stage mesa_shader_stage;
#include "pipe/p_defines.h"
/* 26.2.2 shader_enums.h enum mesa_prim: 21.3.9's enum pipe_prim_type
 * (p_defines.h) with the same values (PIPE_PRIM_POINTS 0 ...). */
#define mesa_prim pipe_prim_type
#define MESA_PRIM_POINTS PIPE_PRIM_POINTS
#define MESA_PRIM_LINES PIPE_PRIM_LINES
#define MESA_PRIM_LINE_LOOP PIPE_PRIM_LINE_LOOP
#define MESA_PRIM_LINE_STRIP PIPE_PRIM_LINE_STRIP
#define MESA_PRIM_TRIANGLES PIPE_PRIM_TRIANGLES
#define MESA_PRIM_TRIANGLE_STRIP PIPE_PRIM_TRIANGLE_STRIP
#define MESA_PRIM_TRIANGLE_FAN PIPE_PRIM_TRIANGLE_FAN
#define MESA_PRIM_QUADS PIPE_PRIM_QUADS
#define MESA_PRIM_QUAD_STRIP PIPE_PRIM_QUAD_STRIP
#define MESA_PRIM_POLYGON PIPE_PRIM_POLYGON

/* ---- src/compiler/nir --------------------------------------------------------- */
#include "compiler/nir/nir.h"
#include "compiler/nir/nir_builder.h"

/* 26.2.2 nir.h:1357-1368: nir_op_is_vec answers vec2..vec16 only (not mov:
 * "Returns false for nir_op_mov") and nir_op_is_vec_or_mov adds mov.
 * 21.3.9's nir_op_is_vec of the same name (nir.h:1246-1260) also answers
 * mov, and 21.3.9 has no nir_op_is_vec_or_mov. The driver chases one source
 * per component of a vec (chrome9_context.c chrome9_fs_pack_varyings), which
 * a multi-component mov does not have. No 21.3.9 header included after this
 * point calls nir_op_is_vec. */
static inline bool
chrome9_nir_op_is_vec26(nir_op op)
{
   return op != nir_op_mov && nir_op_is_vec(op);
}
#define nir_op_is_vec(op) chrome9_nir_op_is_vec26(op)
#define nir_op_is_vec_or_mov(op) ((op) == nir_op_mov || chrome9_nir_op_is_vec26(op))

/* 26.2.2 nir.h:5264-5285 NIR_PASS: `_` as the progress argument discards it
 * (a local `UNUSED bool _` in the pass's block); otherwise 21.3.9's
 * NIR_PASS (nir.h:4536-4547). */
#undef NIR_PASS
#define NIR_PASS(progress, nir, pass, ...) _PASS(pass, nir,                 \
   nir_metadata_set_validation_flag(nir);                                   \
   if (should_print_nir(nir))                                               \
      printf("%s\n", #pass);                                                \
   if (pass(nir, ##__VA_ARGS__)) {                                          \
      nir_validate_shader(nir, "after " #pass);                             \
      UNUSED bool _;                                                        \
      progress = true;                                                      \
      if (should_print_nir(nir))                                            \
         nir_print_shader(nir, stdout);                                     \
      nir_metadata_check_validation_flag(nir);                              \
   }                                                                        \
)

/* 26.2.2 renamed nir_ssa_def to nir_def and nir_ssa_scalar to nir_scalar
 * (nir.h); the structures are the 21.3.9 ones. */
#define nir_def nir_ssa_def
#define nir_scalar nir_ssa_scalar
#define nir_undef_instr nir_ssa_undef_instr
#define nir_instr_type_undef nir_instr_type_ssa_undef
#define nir_instr_as_undef nir_instr_as_ssa_undef
#define nir_undef nir_ssa_undef
#define nir_def_rewrite_uses nir_ssa_def_rewrite_uses
#define nir_def_components_read nir_ssa_def_components_read
/* 26.2.2 nir.c nir_def_init initialises the instruction's own def. In
 * 21.3.9 the def of an ALU, phi, tex, intrinsic or deref instruction lives
 * in its nir_dest, whose is_ssa flag only nir_ssa_dest_init sets (21.3.9
 * nir.c:1608-1639; nir_ssa_def_init leaves it false, so nir_instr_insert
 * would take the def's bytes for a register destination: add_reg_def_cb
 * nir.c:1018-1025, and nir_foreach_src would visit its "indirect"), and an
 * ALU destination's write mask is the creator's (21.3.9
 * nir_opt_peephole_select.c sets it after nir_ssa_dest_init; 26.2.2 has no
 * write mask). Only load_const and undef carry a plain def. */
static inline void
chrome9_def_init(nir_instr *instr, nir_ssa_def *def, unsigned num_components, unsigned bit_size)
{
   switch (instr->type) {
   case nir_instr_type_alu: {
      nir_alu_instr *alu = nir_instr_as_alu(instr);
      assert(def == &alu->dest.dest.ssa);
      nir_ssa_dest_init(instr, &alu->dest.dest, num_components, bit_size, NULL);
      alu->dest.write_mask = BITFIELD_MASK(num_components);
      return;
   }
   case nir_instr_type_phi:
   case nir_instr_type_tex:
   case nir_instr_type_intrinsic:
   case nir_instr_type_deref:
      nir_ssa_dest_init(instr, container_of(def, nir_dest, ssa), num_components, bit_size, NULL);
      return;
   default:
      nir_ssa_def_init(instr, def, num_components, bit_size);
      return;
   }
}
#define nir_def_init chrome9_def_init

/* 26.2.2 util/hash_table.c:862-881 _mesa_hash_table_u64_create allocates the
 * table on mem_ctx (rzalloc; on 32-bit hosts a ralloc destructor frees its
 * keys), so freeing mem_ctx frees it whole; 21.3.9 hash_table.c:767-790
 * callocs the table and (on 32-bit hosts) every key, freed only by
 * _mesa_hash_table_u64_destroy (815-823). chrome9_compat.c ties the 21.3.9
 * table to mem_ctx with a ralloc destructor. The driver destroys only
 * tables it created without a context (chrome9_swfb.c). */
struct hash_table_u64;
struct hash_table_u64 *chrome9_hash_table_u64_create(void *mem_ctx);
#define _mesa_hash_table_u64_create(mem_ctx) chrome9_hash_table_u64_create(mem_ctx)

#define nir_opt_copy_prop nir_copy_prop
#define nir_instr_def nir_instr_ssa_def
#define nir_scalar_is_const nir_ssa_scalar_is_const
#define nir_scalar_as_const_value nir_ssa_scalar_as_const_value
#define nir_scalar_as_int nir_ssa_scalar_as_int
#define nir_scalar_as_uint nir_ssa_scalar_as_uint
#define nir_scalar_as_bool nir_ssa_scalar_as_bool
#define nir_scalar_as_float nir_ssa_scalar_as_float
#define nir_scalar_is_alu nir_ssa_scalar_is_alu
#define nir_scalar_alu_op nir_ssa_scalar_alu_op
#define nir_scalar_chase_alu_src nir_ssa_scalar_chase_alu_src
#define nir_scalar_chase_movs nir_ssa_scalar_chase_movs
#define nir_scalar_resolved nir_ssa_scalar_resolved
/* 26.2.2 nir.h nir_metadata_control_flow = block_index | dominance. */
#define nir_metadata_control_flow ((nir_metadata)(nir_metadata_block_index | nir_metadata_dominance))

/* 26.2.2 nir.h:3056-3075 nir_def_instr: the defining instruction. */
#define nir_def_instr(def) ((def)->parent_instr)

/* 26.2.2 nir.h:3148-3190 NIR_DEFINE_DEF_AS_INSTR. 21.3.9 already has
 * nir_src_is_const, nir_src_is_undef (nir.h:973-985), nir_ssa_scalar_is_const
 * and nir_ssa_scalar_is_alu (nir.h:2738, 2767) with the same meaning. */
#define CHROME9_DEF_AS_INSTR(instr_type, suffix, cast, type_name)                        \
   static inline instr_type *nir_def_as_##cast(const nir_ssa_def *def)                  \
   {                                                                                    \
      return nir_instr_as_##type_name(def->parent_instr);                               \
   }                                                                                    \
   static inline bool nir_def_is_##suffix(const nir_ssa_def *def)                       \
   {                                                                                    \
      return def->parent_instr->type == nir_instr_type_##type_name;                     \
   }                                                                                    \
   static inline instr_type *nir_def_as_##cast##_or_null(const nir_ssa_def *def)        \
   {                                                                                    \
      return nir_def_is_##suffix(def) ? nir_def_as_##cast(def) : NULL;                  \
   }                                                                                    \
   static inline instr_type *chrome9_scalar_as_##cast(nir_ssa_scalar s)                 \
   {                                                                                    \
      return nir_def_is_##suffix(s.def) ? nir_def_as_##cast(s.def) : NULL;              \
   }
#define CHROME9_SRC_IS(suffix)                                                           \
   static inline bool nir_src_is_##suffix(nir_src src)                                  \
   {                                                                                    \
      return src.is_ssa && nir_def_is_##suffix(src.ssa);                               \
   }
#define CHROME9_SCALAR_IS(suffix)                                                        \
   static inline bool chrome9_scalar_is_##suffix(nir_ssa_scalar s)                      \
   {                                                                                    \
      return nir_def_is_##suffix(s.def);                                                \
   }
CHROME9_DEF_AS_INSTR(nir_alu_instr, alu, alu, alu)
CHROME9_DEF_AS_INSTR(nir_intrinsic_instr, intrinsic, intrinsic, intrinsic)
CHROME9_DEF_AS_INSTR(nir_tex_instr, tex, tex, tex)
CHROME9_DEF_AS_INSTR(nir_phi_instr, phi, phi, phi)
CHROME9_DEF_AS_INSTR(nir_deref_instr, deref, deref, deref)
CHROME9_DEF_AS_INSTR(nir_load_const_instr, const, load_const, load_const)
CHROME9_DEF_AS_INSTR(nir_ssa_undef_instr, undef, undef, ssa_undef)
CHROME9_SRC_IS(alu)
CHROME9_SRC_IS(intrinsic)
CHROME9_SRC_IS(tex)
CHROME9_SRC_IS(phi)
CHROME9_SRC_IS(deref)
CHROME9_SCALAR_IS(intrinsic)
CHROME9_SCALAR_IS(tex)
CHROME9_SCALAR_IS(phi)
CHROME9_SCALAR_IS(deref)
CHROME9_SCALAR_IS(undef)
#undef CHROME9_DEF_AS_INSTR
#undef CHROME9_SRC_IS
#undef CHROME9_SCALAR_IS
#define nir_scalar_as_alu chrome9_scalar_as_alu
#define nir_scalar_as_intrinsic chrome9_scalar_as_intrinsic
#define nir_scalar_as_tex chrome9_scalar_as_tex
#define nir_scalar_as_phi chrome9_scalar_as_phi
#define nir_scalar_as_deref chrome9_scalar_as_deref
#define nir_scalar_as_load_const chrome9_scalar_as_load_const
#define nir_scalar_is_intrinsic chrome9_scalar_is_intrinsic
#define nir_scalar_is_tex chrome9_scalar_is_tex
#define nir_scalar_is_phi chrome9_scalar_is_phi
#define nir_scalar_is_deref chrome9_scalar_is_deref
#define nir_scalar_is_undef chrome9_scalar_is_undef
/* 26.2.2 nir.h:3174-3177 nir_src_as_alu (NULL unless an ALU result). */
static inline nir_alu_instr *
nir_src_as_alu(nir_src src)
{
   return nir_src_is_alu(src) ? nir_def_as_alu(src.ssa) : NULL;
}

/* 26.2.2 nir.h:3269-3273, 3308-3326. */
static inline nir_intrinsic_op
nir_scalar_intrinsic_op(nir_ssa_scalar s)
{
   return nir_def_as_intrinsic(s.def)->intrinsic;
}
static inline nir_ssa_scalar
nir_get_scalar(nir_ssa_def *def, unsigned channel)
{
   nir_ssa_scalar s = { def, channel };
   return s;
}
static inline bool
nir_scalar_equal(nir_ssa_scalar s1, nir_ssa_scalar s2)
{
   return s1.def == s2.def && s1.comp == s2.comp;
}

/* 26.2.2 nir.h:1101-1122: a source's user. 21.3.9's nir_src has no tag: a
 * condition is a use on its value's if_uses list (nir.h nir_ssa_def.if_uses,
 * nir_if.condition), every other use is on uses. */
static inline bool
nir_src_is_if(const nir_src *src)
{
   if (!src->is_ssa)
      return false;
   list_for_each_entry(nir_src, use, &src->ssa->if_uses, use_link) {
      if (use == src)
         return true;
   }
   return false;
}
static inline nir_instr *
nir_src_use_instr(const nir_src *src)
{
   assert(!nir_src_is_if(src));
   return src->parent_instr;
}
static inline nir_if *
nir_src_use_if(const nir_src *src)
{
   assert(nir_src_is_if(src));
   return src->parent_if;
}
/* 26.2.2 nir.h:1157-1158: every use of a value, if conditions included. 21.3.9
 * keeps the if uses on their own list (nir.h nir_ssa_def.if_uses): the
 * instruction uses first, then the if uses, one loop (a break leaves it). */
static inline nir_src *
chrome9_use_first(nir_ssa_def *def)
{
   if (!list_is_empty(&def->uses))
      return list_first_entry(&def->uses, nir_src, use_link);
   return list_is_empty(&def->if_uses) ? NULL : list_first_entry(&def->if_uses, nir_src, use_link);
}
static inline nir_src *
chrome9_use_next(nir_ssa_def *def, nir_src *src)
{
   struct list_head *next = src->use_link.next;
   if (!nir_src_is_if(src)) {
      if (next != &def->uses)
         return LIST_ENTRY(nir_src, next, use_link);
      return list_is_empty(&def->if_uses) ? NULL : list_first_entry(&def->if_uses, nir_src, use_link);
   }
   return next != &def->if_uses ? LIST_ENTRY(nir_src, next, use_link) : NULL;
}
#define nir_foreach_use_including_if(src, def) \
   for (nir_src *src = chrome9_use_first(def); src != NULL; src = chrome9_use_next((def), src))
/* 26.2.2 nir.h nir_foreach_use_including_if_safe: the successor is taken
 * before the body may unlink the current use. */
#define nir_foreach_use_including_if_safe(src, def)                              \
   for (nir_src *src = chrome9_use_first(def),                                    \
                *src##_next = src ? chrome9_use_next((def), src) : NULL;          \
        src != NULL;                                                              \
        src = src##_next, src##_next = src ? chrome9_use_next((def), src) : NULL)
/* 26.2.2 nir.h:1180-1186. */
static inline bool
nir_def_used_by_if(const nir_ssa_def *def)
{
   return !list_is_empty(&def->if_uses);
}
/* 26.2.2 nir.h:4873-4880: point a use at another value. */
static inline void
nir_src_rewrite(nir_src *src, nir_ssa_def *new_ssa)
{
   if (nir_src_is_if(src))
      nir_if_rewrite_condition_ssa(src->parent_if, src, new_ssa);
   else
      nir_instr_rewrite_src_ssa(src->parent_instr, src, new_ssa);
}
/* 26.2.2 nir.h:4936-4946. */
static inline void
nir_def_rewrite_uses_after(nir_ssa_def *def, nir_ssa_def *new_ssa)
{
   nir_ssa_def_rewrite_uses_after(def, new_ssa, new_ssa->parent_instr);
}
static inline void
nir_def_replace(nir_ssa_def *def, nir_ssa_def *new_ssa)
{
   nir_ssa_def_rewrite_uses(def, new_ssa);
   nir_instr_remove_v(def->parent_instr);
}

/* 26.2.2 nir.h:3495-3498. 21.3.9 keeps the predecessors in a set. */
static inline unsigned
nir_block_num_preds(const nir_block *block)
{
   return block->predecessors->entries;
}
/* 26.2.2 nir.h:3608-3610 nir_foreach_phi: the phis lead their block. */
static inline nir_phi_instr *
chrome9_phi_at(nir_instr *instr)
{
   return instr && instr->type == nir_instr_type_phi ? nir_instr_as_phi(instr) : NULL;
}
#define nir_foreach_phi(phi, block)                                                       \
   for (nir_phi_instr *phi = chrome9_phi_at(nir_block_first_instr(block)); phi != NULL;  \
        phi = chrome9_phi_at(nir_instr_next(&phi->instr)))
/* 26.2.2 nir.h:4722-4731. */
static inline nir_cursor
nir_before_impl(nir_function_impl *impl)
{
   return nir_before_cf_list(&impl->body);
}
static inline nir_cursor
nir_after_impl(nir_function_impl *impl)
{
   return nir_after_cf_list(&impl->body);
}
/* 26.2.2 nir.h nir_foreach_function_impl / _with_impl: one loop over the
 * functions that have an implementation (fx-chromeh6 part 6, review r1
 * finding 15: a single for, so a break in the body leaves the walk as
 * 26.2.2's does). */
static inline nir_function *
chrome9_function_with_impl(const struct exec_node *node)
{
   for (; node && !exec_node_is_tail_sentinel(node); node = node->next) {
      nir_function *function = exec_node_data(nir_function, node, node);
      if (function->impl)
         return function;
   }
   return NULL;
}
static inline nir_function_impl *
chrome9_function_impl_with_impl(const struct exec_node *node)
{
   nir_function *function = chrome9_function_with_impl(node);
   return function ? function->impl : NULL;
}
#define nir_foreach_function_impl(impl, shader)                                           \
   for (nir_function_impl *impl =                                                         \
           chrome9_function_impl_with_impl(exec_list_get_head_const(&(shader)->functions)); \
        impl != NULL;                                                                     \
        impl = chrome9_function_impl_with_impl(impl->function->node.next))

/* 26.2.2 nir.h:2854-2888, nir_builder.h:2187-2193: texture sources. */
static inline nir_ssa_def *
nir_get_tex_src(nir_tex_instr *tex, nir_tex_src_type type_)
{
   int idx = nir_tex_instr_src_index(tex, type_);
   return idx < 0 ? NULL : tex->src[idx].src.ssa;
}
static inline nir_ssa_def *
nir_steal_tex_src(nir_tex_instr *tex, nir_tex_src_type type_)
{
   int idx = nir_tex_instr_src_index(tex, type_);
   if (idx < 0)
      return NULL;
   nir_ssa_def *ssa = tex->src[idx].src.ssa;
   nir_tex_instr_remove_src(tex, idx);
   return ssa;
}
/* 26.2.2 nir.h nir_tex_instr_add_src takes the value; 21.3.9's
 * (nir.c nir_tex_instr_add_src) takes a nir_src. */
static inline void
chrome9_tex_instr_add_src(nir_tex_instr *tex, nir_tex_src_type src_type,
                          nir_ssa_def *def)
{
   nir_tex_instr_add_src(tex, src_type, nir_src_for_ssa(def));
}
#define nir_tex_instr_add_src chrome9_tex_instr_add_src
/* 26.2.2 nir_lower_tex.c:196-264 lower_1d (nir_lower_tex_options.lower_1d,
 * absent from 21.3.9 nir_lower_tex): chrome9_nir26.c. */
bool chrome9_nir_lower_tex_1d(nir_shader *shader);
static inline nir_tex_src
nir_tex_src_for_ssa(nir_tex_src_type src_type, nir_ssa_def *def)
{
   nir_tex_src src;
   src.src = nir_src_for_ssa(def);
   src.src_type = src_type;
   return src;
}

/* 26.2.2 nir.c:1754-1769. */
static inline bool
nir_instr_is_before(nir_instr *first, nir_instr *second)
{
   if (first->block != second->block)
      return false;
   while (second != nir_block_first_instr(second->block)) {
      second = nir_instr_prev(second);
      if (first == second)
         return true;
   }
   return false;
}

/* 26.2.2 nir.h nir_loop_has_continue_construct: 21.3.9 loops have no
 * continue construct (nir.h nir_loop: body only). */
static inline bool
nir_loop_has_continue_construct(const nir_loop *loop)
{
   (void)loop;
   return false;
}

/* 26.2.2 nir.c nir_progress: preserve `preserved` after progress, all
 * metadata otherwise. */
static inline bool
nir_progress(bool progress, nir_function_impl *impl, nir_metadata preserved)
{
   nir_metadata_preserve(impl, progress ? preserved : nir_metadata_all);
   return progress;
}

/* 26.2.2 nir.c nir_variable_set_name. */
static inline void
nir_variable_set_name(nir_shader *shader, nir_variable *var, const char *name)
{
   (void)shader;
   ralloc_free(var->name);
   var->name = ralloc_strdup(var, name);
}

/* 26.2.2 glsl_types.h:613-616. */
static inline bool
glsl_type_is_integer_32(const struct glsl_type *t)
{
   return glsl_get_base_type(t) == GLSL_TYPE_UINT || glsl_get_base_type(t) == GLSL_TYPE_INT;
}

/* ---- nir_builder ------------------------------------------------------------------ */
/* 26.2.2 nir_builder.h:51-70. */
static inline nir_builder
nir_builder_create(nir_function_impl *impl)
{
   nir_builder b;
   nir_builder_init(&b, impl);
   return b;
}
static inline nir_builder
nir_builder_at(nir_cursor cursor)
{
   nir_block *block = nir_cursor_current_block(cursor);
   nir_builder b = nir_builder_create(nir_cf_node_get_function(&block->cf_node));
   b.cursor = cursor;
   return b;
}
/* 26.2.2 nir_builder.h:918-921, 1042-1052, 1189-1192 and the immediate
 * comparisons of nir_builder.h (nir_fneu_imm, nir_ilt_imm). */
static inline nir_ssa_def *
nir_mov_scalar(nir_builder *b, nir_ssa_scalar scalar)
{
   return nir_channel(b, scalar.def, scalar.comp);
}
static inline nir_ssa_def *
nir_replicate(nir_builder *b, nir_ssa_def *scalar, unsigned num_components)
{
   nir_ssa_def *copies[NIR_MAX_VEC_COMPONENTS] = { NULL };
   assert(scalar->num_components == 1);
   for (unsigned i = 0; i < num_components; ++i)
      copies[i] = scalar;
   return nir_vec(b, copies, num_components);
}
static inline nir_ssa_def *
nir_fsub_imm(nir_builder *build, double x, nir_ssa_def *y)
{
   return nir_fsub(build, nir_imm_floatN_t(build, x, y->bit_size), y);
}
static inline nir_ssa_def *
nir_fneu_imm(nir_builder *build, nir_ssa_def *x, double y)
{
   return nir_fneu(build, x, nir_imm_floatN_t(build, y, x->bit_size));
}
static inline nir_ssa_def *
nir_ilt_imm(nir_builder *build, nir_ssa_def *x, int64_t y)
{
   return nir_ilt(build, x, nir_imm_intN_t(build, y, x->bit_size));
}
/* 26.2.2 nir_builder.c:403-424 nir_vec_scalars. */
static inline nir_ssa_def *
nir_vec_scalars(nir_builder *build, nir_ssa_scalar *comp, unsigned num_components)
{
   nir_op op = nir_op_vec(num_components);
   nir_alu_instr *instr = nir_alu_instr_create(build->shader, op);
   if (!instr)
      return NULL;
   for (unsigned i = 0; i < num_components; i++) {
      instr->src[i].src = nir_src_for_ssa(comp[i].def);
      instr->src[i].swizzle[0] = comp[i].comp;
   }
   instr->dest.write_mask = (1u << num_components) - 1;
   nir_ssa_dest_init(&instr->instr, &instr->dest.dest, num_components, comp[0].def->bit_size, NULL);
   nir_builder_instr_insert(build, &instr->instr);
   return &instr->dest.dest.ssa;
}

/* 26.2.2 nir_builder.h nir_shader_{intrinsics,alu,tex}_pass: the typed
 * forms of nir_shader_instructions_pass (21.3.9 nir_builder.h:95). */
typedef bool (*nir_intrinsic_pass_cb)(struct nir_builder *, nir_intrinsic_instr *, void *);
typedef bool (*nir_alu_pass_cb)(struct nir_builder *, nir_alu_instr *, void *);
typedef bool (*nir_tex_pass_cb)(struct nir_builder *, nir_tex_instr *, void *);
struct chrome9_typed_pass {
   nir_instr_type type;
   void *pass;
   void *data;
};
static inline bool
chrome9_typed_pass_cb(nir_builder *b, nir_instr *instr, void *data)
{
   struct chrome9_typed_pass *p = (struct chrome9_typed_pass *)data;
   if (instr->type != p->type)
      return false;
   switch (p->type) {
   case nir_instr_type_intrinsic:
      return ((nir_intrinsic_pass_cb)p->pass)(b, nir_instr_as_intrinsic(instr), p->data);
   case nir_instr_type_alu:
      return ((nir_alu_pass_cb)p->pass)(b, nir_instr_as_alu(instr), p->data);
   case nir_instr_type_tex:
      return ((nir_tex_pass_cb)p->pass)(b, nir_instr_as_tex(instr), p->data);
   default:
      return false;
   }
}
static inline bool
nir_shader_intrinsics_pass(nir_shader *shader, nir_intrinsic_pass_cb pass, nir_metadata preserved, void *cb_data)
{
   struct chrome9_typed_pass p = { nir_instr_type_intrinsic, (void *)pass, cb_data };
   return nir_shader_instructions_pass(shader, chrome9_typed_pass_cb, preserved, &p);
}
static inline bool
nir_shader_alu_pass(nir_shader *shader, nir_alu_pass_cb pass, nir_metadata preserved, void *cb_data)
{
   struct chrome9_typed_pass p = { nir_instr_type_alu, (void *)pass, cb_data };
   return nir_shader_instructions_pass(shader, chrome9_typed_pass_cb, preserved, &p);
}
static inline bool
nir_shader_tex_pass(nir_shader *shader, nir_tex_pass_cb pass, nir_metadata preserved, void *cb_data)
{
   struct chrome9_typed_pass p = { nir_instr_type_tex, (void *)pass, cb_data };
   return nir_shader_instructions_pass(shader, chrome9_typed_pass_cb, preserved, &p);
}

/* ---- further 26.2.2 nir.h helpers ------------------------------------------------- */
/* 26.2.2 nir.h nir_def_block / nir_def_instr_type. */
#define nir_def_block(def) ((def)->parent_instr->block)
#define nir_def_instr_type(def) ((def)->parent_instr->type)
/* 26.2.2 util/macros.h UNREACHABLE: 21.3.9 spells it unreachable. */
#define UNREACHABLE(msg) unreachable(msg)
/* 26.2.2 nir.c:1066 nir_undef_instr_create. */
#define nir_undef_instr_create nir_ssa_undef_instr_create
/* 26.2.2 nir.c:1052 nir_phi_instr_add_src takes the value; 21.3.9's takes a
 * nir_src (nir.c:814).  Neither links the use (the caller does). */
#define nir_phi_instr_add_src(phi, pred, def) \
   nir_phi_instr_add_src((phi), (pred), nir_src_for_ssa(def))
/* 26.2.2 lowers phis to register intrinsics and back
 * (nir_lower_phis_to_regs_block(block, place_writes_in_imm_preds),
 * nir_lower_reg_intrinsics_to_ssa_impl); 21.3.9 to nir_register and back
 * (nir_lower_phis_to_regs_block(block), nir_lower_regs_to_ssa_impl), as its
 * own nir_opt_if does.  false places the writes in the predecessors, which
 * is what 21.3.9 does.  A 21.3.9 register replaces its def's uses with
 * register sources, phi sources too, so phis are lowered before the defs
 * they read (patches/nir26/nir_opt_loop.c.patch, the initial-break peel). */
#define nir_lower_phis_to_regs_block(block, place_writes_in_imm_preds) \
   nir_lower_phis_to_regs_block(block)
#define nir_lower_reg_intrinsics_to_ssa_impl nir_lower_regs_to_ssa_impl
/* 26.2.2 nir.h nir_no_progress(impl). */
static inline bool
nir_no_progress(nir_function_impl *impl)
{
   nir_metadata_preserve(impl, nir_metadata_all);
   return false;
}
/* 26.2.2 ports in sdk/gallium/chrome9/chrome9_nir26.c, defined under
 * chrome9_ names so that no libchrome9 symbol takes a name of Mesa's
 * (fx-chromeh6 part 6, review r1 finding 14). */
bool chrome9_nir_block_contains_work(nir_block *block);
#define nir_block_contains_work chrome9_nir_block_contains_work
nir_block *chrome9_nir_cf_node_cf_tree_prev(nir_cf_node *node);
#define nir_cf_node_cf_tree_prev chrome9_nir_cf_node_cf_tree_prev
bool chrome9_nir_remove_single_src_phis_block(nir_block *block);
#define nir_remove_single_src_phis_block chrome9_nir_remove_single_src_phis_block
bool chrome9_nir_rematerialize_deref_in_use_blocks(nir_deref_instr *instr);
#define nir_rematerialize_deref_in_use_blocks \
   chrome9_nir_rematerialize_deref_in_use_blocks
/* 26.2.2 nir.h:6988-6996: nir_opt_peephole_select with an options record
 * (21.3.9 takes limit, indirect_load_ok, expensive_alu_ok and has no
 * discard_ok).  The 26.2.2 pass is ported (third_party/mesa-26.2.2-nir) under
 * a chrome9_ name, so the 21.3.9 core keeps its own. */
typedef struct nir_opt_peephole_select_options {
   unsigned limit; /* Set to max to flatten all control flow. */
   bool indirect_load_ok;
   bool expensive_alu_ok;
   bool discard_ok;
} nir_opt_peephole_select_options;
bool chrome9_nir_opt_peephole_select(nir_shader *shader,
                                     const nir_opt_peephole_select_options *options);
#define nir_opt_peephole_select chrome9_nir_opt_peephole_select
/* 26.2.2 nir.h:6909 nir_opt_loop (ported, as above). */
bool chrome9_nir_opt_loop(nir_shader *shader);
#define nir_opt_loop chrome9_nir_opt_loop
/* 26.2.2 nir.h:6892-6896 nir_opt_if(shader, nir_opt_if_options).  21.3.9's
 * nir_opt_if(shader, aggressive_last_continue) also rewrites loop
 * terminators and last continues, which 26.2.2 moved to nir_opt_loop
 * (fx-chromeh6 part 6, review r1 finding 11): the driver's call binds to
 * chrome9_nir_opt_if, 21.3.9's pass without those two rewrites
 * (sdk/gallium/chrome9/patches/nir21/nir_opt_if.c.patch), which refuses the
 * two 26.2.2 options 21.3.9 has no transform for (the driver passes 0). */
typedef enum {
   nir_opt_if_optimize_phi_true_false = (1 << 0),
   nir_opt_if_avoid_64bit_phis = (1 << 1),
} nir_opt_if_options;
bool chrome9_nir_opt_if(nir_shader *shader, unsigned options);
#define nir_opt_if chrome9_nir_opt_if
/* 26.2.2 nir.h:6430-6442 nir_lower_tex_shadow (ported, as above; 21.3.9 has
 * no such pass). */
typedef struct nir_lower_tex_shadow_swizzle {
   unsigned swizzle_r : 3;
   unsigned swizzle_g : 3;
   unsigned swizzle_b : 3;
   unsigned swizzle_a : 3;
} nir_lower_tex_shadow_swizzle;
bool chrome9_nir_lower_tex_shadow(nir_shader *s, unsigned n_states,
                                  enum compare_func *compare_func,
                                  nir_lower_tex_shadow_swizzle *tex_swizzles,
                                  bool is_fixed_point_format);
#define nir_lower_tex_shadow chrome9_nir_lower_tex_shadow
/* 26.2.2 nir.h:7031 nir_opt_shrink_vectors(shader, shrink_start) (ported,
 * as above, fx-chromeh6 part 5, lead decision F3). 21.3.9's pass of the same
 * name (nir.h, second argument shrink_image_store) is another pass: it
 * neither shrinks phis, sparse tex results or a load's leading components
 * nor splits vectors (26.2.2 nir_opt_shrink_vectors.c:81-155, 191-287,
 * 409-426, 492-582), and it trims stores by their write mask, which 26.2.2
 * does not; the 21.3.9 core keeps it for its own callers. */
bool chrome9_nir_opt_shrink_vectors(nir_shader *shader, bool shrink_start);
#define nir_opt_shrink_vectors chrome9_nir_opt_shrink_vectors
/* 26.2.2 nir.h:129-133 nir_round_up_components and 141-146
 * nir_component_mask (absent from 21.3.9; nir_num_components_valid is the
 * same in both, 26.2.2 nir_defines.h:270-276, 21.3.9 nir.h:73-79). */
static inline unsigned
nir_round_up_components(unsigned n)
{
   return (n > 5) ? util_next_power_of_two(n) : n;
}
static inline nir_component_mask_t
nir_component_mask(unsigned num_components)
{
   assert(nir_num_components_valid(num_components));
   return (1u << num_components) - 1;
}
/* 26.2.2 nir.c:651-668 nir_alu_has_trivial_src: the source reads its value
 * whole, in order. 21.3.9's nearest, nir_alu_src_is_trivial_ssa(alu, srcn)
 * (nir.c:426-436), also requires an SSA source without abs/negate
 * modifiers, which 26.2.2 does not have; restated without them.  A 21.3.9
 * source may be a register (26.2.2 sources are always SSA), which is not
 * trivial (fx-chromeh6 part 6, review r1 finding 8). */
static inline bool
nir_alu_has_trivial_src(const nir_alu_instr *alu, unsigned srcn)
{
   static const uint8_t trivial_swizzle[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
   const nir_alu_src *src = &alu->src[srcn];
   unsigned num_components = nir_ssa_alu_instr_src_components(alu, srcn);

   return src->src.is_ssa && src->src.ssa->num_components == num_components &&
          memcmp(src->swizzle, trivial_swizzle, num_components) == 0;
}
/* 26.2.2 nir_lower_io.c:1000-1144 nir_get_io_offset_src: the offset source
 * of a load or store. For seventeen intrinsics both releases define, with
 * the offset at the same source position (load/store_buffer_amd: 21.3.9
 * names it the base address), 21.3.9's table (nir_lower_io.c:2442-2516)
 * has no entry where 26.2.2 names one (load_constant 0, load_push_constant
 * 0, load_ubo_vec4 1, the AMD, Intel block and ir3 forms below); every
 * other intrinsic both releases define has the same entry (checked against
 * the generated 21.3.9 nir_intrinsics.h), and the 21.3.9-only ones (the
 * per-operation atomics 26.2.2 merged) keep 21.3.9's. */
static inline nir_src *
chrome9_nir_get_io_offset_src26(nir_intrinsic_instr *instr)
{
   switch (instr->intrinsic) {
   case nir_intrinsic_load_constant:
   case nir_intrinsic_load_push_constant:
   case nir_intrinsic_load_global_block_intel:
   case nir_intrinsic_load_shared_block_intel:
   case nir_intrinsic_load_shared_ir3:
      return &instr->src[0];
   case nir_intrinsic_load_ubo_vec4:
   case nir_intrinsic_load_buffer_amd:
   case nir_intrinsic_load_global_constant_bounded:
   case nir_intrinsic_load_global_constant_offset:
   case nir_intrinsic_load_ssbo_block_intel:
   case nir_intrinsic_store_global_block_intel:
   case nir_intrinsic_store_shared_block_intel:
   case nir_intrinsic_store_shared_ir3:
      return &instr->src[1];
   case nir_intrinsic_load_ssbo_ir3:
   case nir_intrinsic_store_buffer_amd:
   case nir_intrinsic_store_ssbo_block_intel:
      return &instr->src[2];
   case nir_intrinsic_store_ssbo_ir3:
      return &instr->src[3];
   default:
      return nir_get_io_offset_src(instr);
   }
}
#define nir_get_io_offset_src(instr) chrome9_nir_get_io_offset_src26(instr)
/* 26.2.2 nir_lower_io.c:104-205 nir_add_io_offset (with nir_io_offset_iadd
 * and nir_set_io_offset): chrome9_nir26.c. */
void chrome9_nir_add_io_offset(nir_builder *b, nir_intrinsic_instr *intr, int offset_diff_bytes);
#define nir_add_io_offset chrome9_nir_add_io_offset

/* 26.2.2 nir_range_analysis.h:44-76 fp classes, answered from 21.3.9
 * nir_analyze_range by chrome9_nir26.c (a superset of the classes). */
#define CHROME9_FP_CLASS_NEG_INF (1u << 0)
#define CHROME9_FP_CLASS_LT_NEG_ONE (1u << 1)
#define CHROME9_FP_CLASS_NEG_ONE (1u << 2)
#define CHROME9_FP_CLASS_LT_ZERO_GT_NEG_ONE (1u << 3)
#define CHROME9_FP_CLASS_NEG_ZERO (1u << 4)
#define CHROME9_FP_CLASS_POS_ZERO (1u << 5)
#define CHROME9_FP_CLASS_GT_ZERO_LT_POS_ONE (1u << 6)
#define CHROME9_FP_CLASS_POS_ONE (1u << 7)
#define CHROME9_FP_CLASS_GT_POS_ONE (1u << 8)
#define CHROME9_FP_CLASS_POS_INF (1u << 9)
#define CHROME9_FP_CLASS_NAN (1u << 10)
#define CHROME9_FP_CLASS_NON_INTEGRAL (1u << 11)
#define CHROME9_FP_CLASS_UNKNOWN ((1u << 12) - 1)
#define CHROME9_FP_CLASS_ANY_ZERO (CHROME9_FP_CLASS_NEG_ZERO | CHROME9_FP_CLASS_POS_ZERO)
#define CHROME9_FP_CLASS_ANY_INF (CHROME9_FP_CLASS_NEG_INF | CHROME9_FP_CLASS_POS_INF)
#define CHROME9_FP_CLASS_ANY_NEG_FINITE (CHROME9_FP_CLASS_LT_ZERO_GT_NEG_ONE | CHROME9_FP_CLASS_NEG_ONE | CHROME9_FP_CLASS_LT_NEG_ONE)
#define CHROME9_FP_CLASS_ANY_NEG (CHROME9_FP_CLASS_ANY_NEG_FINITE | CHROME9_FP_CLASS_NEG_INF)
#define CHROME9_FP_CLASS_ANY_POS_FINITE (CHROME9_FP_CLASS_GT_ZERO_LT_POS_ONE | CHROME9_FP_CLASS_POS_ONE | CHROME9_FP_CLASS_GT_POS_ONE)
#define CHROME9_FP_CLASS_ANY_POS (CHROME9_FP_CLASS_ANY_POS_FINITE | CHROME9_FP_CLASS_POS_INF)
#define CHROME9_FP_CLASS_ANY_FINITE (CHROME9_FP_CLASS_ANY_NEG_FINITE | CHROME9_FP_CLASS_ANY_ZERO | CHROME9_FP_CLASS_ANY_POS_FINITE)
#define CHROME9_FP_CLASS_ANY_NUMBER (CHROME9_FP_CLASS_ANY_FINITE | CHROME9_FP_CLASS_ANY_INF)
#define FP_CLASS_NEG_INF CHROME9_FP_CLASS_NEG_INF
#define FP_CLASS_LT_NEG_ONE CHROME9_FP_CLASS_LT_NEG_ONE
#define FP_CLASS_NEG_ONE CHROME9_FP_CLASS_NEG_ONE
#define FP_CLASS_LT_ZERO_GT_NEG_ONE CHROME9_FP_CLASS_LT_ZERO_GT_NEG_ONE
#define FP_CLASS_NEG_ZERO CHROME9_FP_CLASS_NEG_ZERO
#define FP_CLASS_POS_ZERO CHROME9_FP_CLASS_POS_ZERO
#define FP_CLASS_GT_ZERO_LT_POS_ONE CHROME9_FP_CLASS_GT_ZERO_LT_POS_ONE
#define FP_CLASS_POS_ONE CHROME9_FP_CLASS_POS_ONE
#define FP_CLASS_GT_POS_ONE CHROME9_FP_CLASS_GT_POS_ONE
#define FP_CLASS_POS_INF CHROME9_FP_CLASS_POS_INF
#define FP_CLASS_NAN CHROME9_FP_CLASS_NAN
#define FP_CLASS_NON_INTEGRAL CHROME9_FP_CLASS_NON_INTEGRAL
#define FP_CLASS_UNKNOWN CHROME9_FP_CLASS_UNKNOWN
#define FP_CLASS_ANY_ZERO CHROME9_FP_CLASS_ANY_ZERO
#define FP_CLASS_ANY_INF CHROME9_FP_CLASS_ANY_INF
#define FP_CLASS_ANY_NEG_FINITE CHROME9_FP_CLASS_ANY_NEG_FINITE
#define FP_CLASS_ANY_NEG CHROME9_FP_CLASS_ANY_NEG
#define FP_CLASS_ANY_POS_FINITE CHROME9_FP_CLASS_ANY_POS_FINITE
#define FP_CLASS_ANY_POS CHROME9_FP_CLASS_ANY_POS
#define FP_CLASS_ANY_FINITE CHROME9_FP_CLASS_ANY_FINITE
#define FP_CLASS_ANY_NUMBER CHROME9_FP_CLASS_ANY_NUMBER
typedef uint16_t fp_class_mask;
typedef struct chrome9_fp_class_state {
   struct hash_table *range_ht;
} chrome9_fp_class_state;
typedef chrome9_fp_class_state nir_fp_analysis_state;
chrome9_fp_class_state chrome9_create_fp_analysis_state(nir_function_impl *impl);
void chrome9_free_fp_analysis_state(chrome9_fp_class_state *state);
uint16_t chrome9_analyze_fp_class(chrome9_fp_class_state *state, const nir_def *def);
#define nir_create_fp_analysis_state chrome9_create_fp_analysis_state
#define nir_free_fp_analysis_state chrome9_free_fp_analysis_state
#define nir_analyze_fp_class(state, def) \
   chrome9_analyze_fp_class((state), (def))
/* 26.2.2 nir.c:2959, nir_search_helpers.h:594 (chrome9_nir26.c). */
bool chrome9_nir_instr_can_speculate(nir_instr *instr);
#define nir_instr_can_speculate chrome9_nir_instr_can_speculate
bool chrome9_is_only_used_by_fadd(const nir_alu_instr *instr);
#define is_only_used_by_fadd chrome9_is_only_used_by_fadd
/* 26.2.2 nir.h nir_loop.do_while (chrome9_nir26.c side table). */
bool chrome9_nir_loop_do_while(const nir_loop *loop);
void chrome9_nir_loop_set_do_while(nir_loop *loop);
/* 26.2.2 nir_clone.c:619 clone_loop copies nir_loop.do_while; the driver's
 * nir_shader_clone copies the side table's marks onto the clone's loops
 * (chrome9_nir26.c; fx-chromeh6 part 6, review r1 finding 10). */
nir_shader *chrome9_nir_shader_clone(void *mem_ctx, const nir_shader *s);
#define nir_shader_clone(mem_ctx, s) chrome9_nir_shader_clone((mem_ctx), (s))
/* 26.2.2 nir.h nir_foreach_phi_safe: the successor is taken before the
 * body may remove the current phi. */
#define nir_foreach_phi_safe(phi, block)                                         \
   for (nir_phi_instr *phi = chrome9_phi_at(nir_block_first_instr(block)),       \
                      *phi##_next = phi ? chrome9_phi_at(nir_instr_next(&phi->instr)) : NULL; \
        phi != NULL;                                                             \
        phi = phi##_next,                                                        \
        phi##_next = phi ? chrome9_phi_at(nir_instr_next(&phi->instr)) : NULL)
/* 26.2.2 nir.c:1654-1662 nir_src_get_block: the block of a use (an if
 * condition is used at the end of the block before the if, a phi source at
 * the end of its predecessor; fx-chromeh6 part 6, review r1 finding 7). */
static inline nir_block *
nir_src_get_block(nir_src *src)
{
   if (nir_src_is_if(src))
      return nir_cf_node_as_block(nir_cf_node_prev(&nir_src_use_if(src)->cf_node));
   if (nir_src_use_instr(src)->type == nir_instr_type_phi)
      return exec_node_data(nir_phi_src, src, src)->pred;
   return nir_src_use_instr(src)->block;
}
/* 26.2.2 nir_builder.h nir_before_src(src): 21.3.9 asks whether the use is
 * an if condition (nir.h nir_before_src(src, is_if_condition)). */
#define nir_before_src(src) nir_before_src((src), nir_src_is_if(src))
/* 26.2.2 nir_opcodes.py fmulz: no 21.3.9 producer. */
#define nir_op_fmulz ((nir_op)(nir_num_opcodes + 2))

/* ---- ALU floating-point controls ---------------------------------------------- */
/* 26.2.2 nir.h:1553-1605 nir_fp_math_ctrl and nir_alu_instr.fp_math_ctrl.
 * 21.3.9 NIR records only nir_alu_instr.exact (nir.h:1436).  The driver reads
 * the 26.2.2 field through chrome9_fp_math_ctrl() and writes it through
 * chrome9_set_fp_math_ctrl() (adapted hunks).  The read reproduces what
 * 26.2.2 glsl_to_nir.cpp assigns: exact (precise/invariant) assignments get
 * nir_fp_exact | preserve_nan | preserve_inf (glsl_to_nir.cpp:1899-1902),
 * and fneg, fabs, flt, fge get preserve_inf, fsat, fmin, fmax, feq, fneu and
 * the vector equalities preserve_nan | preserve_inf (glsl_to_nir.cpp:
 * 2152-2537).  Bits the driver's own passes write on a float operation
 * (the factored products of chrome9_context.c) ride on that operation's
 * no_signed_wrap (preserve_inf) and no_unsigned_wrap (preserve_nan) flags,
 * which 21.3.9 defines only for integer arithmetic (nir.h:1438-1448) and
 * which clone, serialize and CSE carry.  An operation is a float one when its
 * result or any of its sources is a float (fx-chromeh6 part 6, review r1
 * finding 13).  21.3.9's nir_opt_algebraic and constant folding honour only
 * exact (nir_search.c, nir_alu_instr.exact); the other bits are read by the
 * driver's own passes alone. */
enum {
   nir_fp_preserve_signed_zero = 1u << 0,
   nir_fp_preserve_inf = 1u << 1,
   nir_fp_preserve_nan = 1u << 2,
   nir_fp_no_contract = 1u << 3,
   nir_fp_no_reassoc = 1u << 4,
   nir_fp_no_transform = 1u << 5,
   nir_fp_exact = (1u << 3) | (1u << 4) | (1u << 5),
   nir_fp_preserve_sz_inf_nan = (1u << 0) | (1u << 1) | (1u << 2),
   nir_fp_fast_math = 0,
};
static inline bool
chrome9_alu_is_float(const nir_alu_instr *alu)
{
   const nir_op_info *info = &nir_op_infos[alu->op];

   if (nir_alu_type_get_base_type(info->output_type) == nir_type_float)
      return true;
   for (unsigned i = 0; i < info->num_inputs; i++) {
      if (nir_alu_type_get_base_type(info->input_types[i]) == nir_type_float)
         return true;
   }
   return false;
}
static inline unsigned
chrome9_fp_math_ctrl(const nir_alu_instr *alu)
{
   unsigned ctrl = 0;

   if (!chrome9_alu_is_float(alu))
      return 0;
   if (alu->exact)
      ctrl |= nir_fp_exact | nir_fp_preserve_nan | nir_fp_preserve_inf;
   switch (alu->op) {
   case nir_op_fneg:
   case nir_op_fabs:
   case nir_op_flt:
   case nir_op_fge:
      ctrl |= nir_fp_preserve_inf;
      break;
   case nir_op_fsat:
   case nir_op_fmin:
   case nir_op_fmax:
   case nir_op_feq:
   case nir_op_fneu:
   case nir_op_ball_fequal2:
   case nir_op_ball_fequal3:
   case nir_op_ball_fequal4:
   case nir_op_bany_fnequal2:
   case nir_op_bany_fnequal3:
   case nir_op_bany_fnequal4:
      ctrl |= nir_fp_preserve_nan | nir_fp_preserve_inf;
      break;
   default:
      break;
   }
   if (alu->no_signed_wrap)
      ctrl |= nir_fp_preserve_inf;
   if (alu->no_unsigned_wrap)
      ctrl |= nir_fp_preserve_nan;
   return ctrl;
}
static inline void
chrome9_set_fp_math_ctrl(nir_alu_instr *alu, unsigned ctrl)
{
   alu->exact = !!(ctrl & nir_fp_exact);
   alu->no_signed_wrap = !!(ctrl & nir_fp_preserve_inf);
   alu->no_unsigned_wrap = !!(ctrl & nir_fp_preserve_nan);
}
/* 26.2.2 nir.h:1682 */
#define nir_alu_instr_no_reassoc(alu) \
   (chrome9_fp_math_ctrl(alu) & nir_fp_no_reassoc)

/* ---- 26.2.2 names with no 21.3.9 producer ---------------------------------------- */
/* 26.2.2 nir_opcodes.py fmad (unfused multiply-add) and ffma_weak (fused or
 * unfused): 21.3.9 NIR has neither; its fuse_ffma32 forms ffma, which the
 * driver lowers as it lowers fmad (chrome9_screen.c).  Values no 21.3.9
 * instruction carries, so the driver's cases for them never match. */
#define nir_op_fmad ((nir_op)nir_num_opcodes)
#define nir_op_ffma_weak ((nir_op)(nir_num_opcodes + 1))
/* 26.2.2 nir_intrinsics.py load_front_face_fsign (made only by
 * nir_opt_intrinsics with optimize_load_front_face_fsign, which the driver
 * does not set, or from SYSTEM_VALUE_FRONT_FACE_FSIGN): absent from
 * 21.3.9; a value no 21.3.9 instruction carries. */
#define nir_intrinsic_load_front_face_fsign ((nir_intrinsic_op)nir_num_intrinsics)
/* 26.2.2 nir_intrinsics.py:1313 load_ubo_vec4 has a BASE index (vec4
 * units, added to the offset); 21.3.9's (nir_intrinsics.py:906) has none and
 * nir_lower_uniforms_to_ubo folds the base into the offset source.  The
 * driver reads BASE from such loads: 0 there. */
static inline int
chrome9_intrinsic_base(const nir_intrinsic_instr *instr)
{
   if (!nir_intrinsic_infos[instr->intrinsic].index_map[NIR_INTRINSIC_BASE])
      return 0;
   return nir_intrinsic_base(instr);
}
#define nir_intrinsic_base(instr) chrome9_intrinsic_base(instr)
/* 26.2.2 GLSL discard: glsl_to_nir.cpp:812-825 calls nir_discard[_if],
 * which nir_builder.h:2366-2383 emits as terminate[_if] (demote[_if] only
 * with discard_is_demote, which the driver does not set); 26.2.2 has no
 * discard intrinsic.  21.3.9 glsl_to_nir.cpp:807-820 emits discard[_if],
 * the same operation (terminate[_if] there come only from SPIR-V
 * OpTerminateInvocation, which no CiukiOS GL path reaches).  The driver's
 * terminate names therefore name 21.3.9's discard. */
#define nir_intrinsic_terminate nir_intrinsic_discard
#define nir_intrinsic_terminate_if nir_intrinsic_discard_if
#undef nir_terminate
#undef nir_terminate_if
#define nir_terminate nir_build_discard
#define nir_terminate_if nir_build_discard_if
/* 26.2.2 p_defines.h PIPE_BIND_VERTEX_STATE (create_vertex_state buffers):
 * a 21.3.9 frontend never requests it. */
#define PIPE_BIND_VERTEX_STATE 0
/* Upstream patches/mesa-dri-backbuffer.patch p_defines.h hunk: the window
 * back buffer usage bit (free in 21.3.9, p_defines.h:475-516). */
#define PIPE_BIND_BACKBUFFER (1 << 29)

/* ---- the Chrome9 screen ------------------------------------------------------------ */
struct pipe_screen;
/* 26.2.2 p_screen.h:105 pipe_screen.get_screen_fd: the driver installs
 * chrome9_screen_fd there (chrome9_screen.c); the 21.3.9 pipe_screen has no
 * such hook, so its callers call the function (adapted hunks). */
int chrome9_screen_fd(struct pipe_screen *screen);
/* 26.2.2 p_screen.h pipe_screen.caps: kept in struct chrome9_screen
 * (chrome9_screen.c), read here by the other units. */
#include "chrome9_pipe_caps.h"
const struct pipe_caps *chrome9_screen_caps(struct pipe_screen *screen);

/* ---- gallium auxiliary ------------------------------------------------------------- */
/* Upstream patches/mesa-draw-wide-points.patch adds draw_wide_point_gl() to
 * draw_context.h; the CiukiOS port (sdk/gallium/patches/0002) defines it in
 * draw_pipe_wide_point.c and leaves the vendored header unchanged. */
struct draw_context;
void draw_wide_point_gl(struct draw_context *draw, bool gl);
/* Upstream builds the draw module with LLVM (via-chrome9 README.md:63-64,
 * -Dllvm=enabled), where draw_create_fragment_shader scans a NIR fragment
 * shader with nir_tgsi_scan_shader (draw_fs.c; upstream
 * patches/mesa-draw-fs-texcoord.patch passes the screen's tgsi_texcoord cap,
 * as sdk/gallium/patches/0004 does). Upstream compiles that scan only with
 * draw LLVM (21.3.9 and 26.2.2 nir_to_tgsi_info.h: an empty inline
 * otherwise), and this build has none, so the wide point, clip, flat shade
 * and unfilled stages would see a fragment shader without inputs: no sprite
 * coordinate is generated (fx-chromeh6 part 6, sprite scenario). The
 * driver's call binds to chrome9_draw_create_fragment_shader
 * (chrome9_compat.c), which adds the scan with 21.3.9's nir_to_tgsi_info.c
 * compiled into libchrome9 as chrome9_nir_tgsi_scan_shader
 * (sdk/gallium/chrome9/patches/nir21/nir_to_tgsi_info.c.patch). */
#include "draw/draw_context.h"
struct tgsi_shader_info;
void chrome9_nir_tgsi_scan_shader(const struct nir_shader *nir, struct tgsi_shader_info *info,
                                  bool need_texcoord);
struct draw_fragment_shader *chrome9_draw_create_fragment_shader(struct draw_context *draw,
                                                                 const struct pipe_shader_state *shader);
#define draw_create_fragment_shader(draw, shader) chrome9_draw_create_fragment_shader((draw), (shader))

/* 26.2.2 util/u_upload_mgr.c:331-345 u_upload_data_ref: 21.3.9's
 * u_upload_data already returns a referenced buffer (u_upload_mgr.c
 * u_upload_alloc: pipe_resource_reference(outbuf, upload->buffer)). */
#define u_upload_data_ref u_upload_data

#endif
