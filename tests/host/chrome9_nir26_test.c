/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 5 (lead decision F3): host tests of the Mesa 26.2.2
 * nir_opt_shrink_vectors back-ported onto the CiukiOS Mesa 21.3.9 core
 * (third_party/mesa-26.2.2-nir/src/compiler/nir/nir_opt_shrink_vectors.c
 * with sdk/gallium/chrome9/patches/nir26/nir_opt_shrink_vectors.c.patch:
 * the libchrome9 entry point chrome9_nir_opt_shrink_vectors, which
 * sdk/gallium/chrome9/mesa26.h, forced into this file as into the driver,
 * names nir_opt_shrink_vectors).
 *
 * Part one, "upstream-*": the seven cases of Mesa 26.2.2
 * src/compiler/nir/tests/opt_shrink_vectors_tests.cpp (Copyright © 2022
 * Pavel Ondračka; MIT, the notice below), translated from gtest to C with
 * the same shaders and the same expectations. They meet the 21.3.9
 * interfaces as the pass does (third_party/via-chrome9-f27a5925/PATCHES.md
 * "fx-chromeh6 part 5"): a value's instruction member is spelled with
 * 21.3.9's path (phi->dest.ssa for 26.2.2 phi->def); where a case sets an
 * ALU result's component count it also sets the 21.3.9 write mask, which
 * 21.3.9 nir_validate requires to lie within the components and which
 * 26.2.2 does not have; 26.2.2 nir_build_alu1/nir_build_alu2 are 21.3.9
 * nir_build_alu with the unused sources NULL.
 *
 * Part two, "ciuki-*": the paths of the pass the upstream file does not
 * reach, each also run through the 21.3.9 pass of the same name (which the
 * core keeps for its own callers) on the same shader, to record where the
 * two releases differ: a vector split (nir_opt_shrink_vectors.c:191-287),
 * a load's leading components with shrink_start (81-155: the COMPONENT
 * index, and the offset source through nir_add_io_offset and the 26.2.2
 * offset-source table restated in mesa26.h), a load read by an intrinsic,
 * sparse texture and image results (157-189, 409-426), undef, a store
 * (26.2.2 leaves stores alone; 21.3.9 trims them to the write mask) and the
 * driver's fixpoint (chrome9_context.c 8155-8159, chrome9_fs_split.c
 * 721-725: shrink, copy propagation, dead code to no progress).
 *
 * Part three (fx-chromeh6 part 6, review r1 findings 1, 4, 7, 9, 10, 11):
 * the other ported units and compatibility pieces, nir_opt_loop
 * (loop-register_chase, loop-peel_exit_phi), the do-while mark across the
 * driver's nir_shader_clone (clone-do_while), the driver's nir_opt_if on
 * 26.2.2's scope (if-scope), nir_opt_peephole_select
 * (select-expensive_alu_tex, select-discard_fddx), nir_lower_tex_shadow
 * (shadow-compare) and nir_rematerialize_deref_in_use_blocks
 * (deref-phi_src); the cases whose shader computes a value are also run
 * through the reference evaluator chrome9_nir_eval.h before and after the
 * pass. Findings 8 and 15: the restated nir_alu_has_trivial_src and
 * nir_foreach_function_impl (restated-helpers).
 *
 * Every shader is validated by 21.3.9 nir_validate.c, which
 * tests/host/test_chrome9_nir26.py compiles without NDEBUG into this binary
 * together with the patched pass and chrome9_nir26.c (the module's own
 * objects are NDEBUG builds, as the oracle's release build), so the pass's
 * assertions run too.
 *
 * The upstream test file's notice:
 *
 * Copyright © 2022 Pavel Ondračka
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */
#ifdef NDEBUG
#error "built without NDEBUG: nir_validate_shader and the pass's assertions must run"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nir.h"
#include "nir_builder.h"

/* 21.3.9's own pass of the same name (nir.h; the core's callers keep it),
 * reached under its own name for the comparison rows of part two. */
#pragma push_macro("nir_opt_shrink_vectors")
#undef nir_opt_shrink_vectors
static bool
core_21_3_9_shrink_vectors(nir_shader *shader)
{
   return nir_opt_shrink_vectors(shader, false);
}
#pragma pop_macro("nir_opt_shrink_vectors")

/* ---- the fixture (26.2.2 tests/nir_test.h and the test class) -------------- */
static nir_shader_compiler_options options;

struct nir_test {
   const char *name;
   nir_builder _b;
   nir_builder *b;
   nir_def *in_def;
   nir_variable *out_var;
};
static struct nir_test *current;

static void
fail(int line, const char *what)
{
   printf("FAIL %s (line %d): %s\n", current ? current->name : "?", line, what);
   if (current) {
      printf("\nShader from the failed test:\n\n");
      nir_print_shader(current->b->shader, stdout);
   }
   fflush(stdout);
   exit(1);
}
#define ASSERT_TRUE(c) do { if (!(c)) fail(__LINE__, #c); } while (0)
#define ASSERT_FALSE(c) ASSERT_TRUE(!(c))

static void
test_begin(struct nir_test *t, const char *name, gl_shader_stage stage)
{
   memset(t, 0, sizeof(*t));
   t->name = name;
   glsl_type_singleton_init_or_ref();
   t->_b = nir_builder_init_simple_shader(stage, &options, "%s", name);
   t->b = &t->_b;
   t->b->shader->info.next_stage = MESA_SHADER_NONE;
   t->b->shader->info.internal = false;
   current = t;
}

/* nir_opt_shrink_vectors_test::nir_opt_shrink_vectors_test() */
static void
upstream_begin(struct nir_test *t, const char *name)
{
   test_begin(t, name, MESA_SHADER_COMPUTE);
   nir_variable *var = nir_variable_create(t->b->shader, nir_var_shader_in, glsl_vec_type(2), "in");
   t->in_def = nir_load_var(t->b, var);

   t->out_var = nir_variable_create(t->b->shader, nir_var_shader_out, glsl_vec_type(1), "out");
}

static void
test_end(struct nir_test *t)
{
   ralloc_free(t->b->shader);
   glsl_type_singleton_decref();
   current = NULL;
   printf("PASS %s\n", t->name);
}

/* 26.2.2 nir_builder.h nir_build_alu1/nir_build_alu2. */
static nir_def *
nir_build_alu1(nir_builder *b, nir_op op, nir_def *src0)
{
   return nir_build_alu(b, op, src0, NULL, NULL, NULL);
}
static nir_def *
nir_build_alu2(nir_builder *b, nir_op op, nir_def *src0, nir_def *src1)
{
   return nir_build_alu(b, op, src0, src1, NULL, NULL);
}

/* 21.3.9: an SSA ALU destination's write mask covers its components. */
static void
set_components(nir_def *def, unsigned n)
{
   def->num_components = n;
   nir_def_as_alu(def)->dest.write_mask = BITFIELD_MASK(n);
}

static unsigned translate_swizzle(char swz)
{
   const char *swizzles_dict = "xyzw";
   const char *extended_swizzles_dict = "abcdefghijklmnop";

   const char *ptr = strchr(swizzles_dict, swz);
   if (ptr)
      return ptr - swizzles_dict;
   else
      return strchr(extended_swizzles_dict, swz) - extended_swizzles_dict;
}

static void set_swizzle(nir_alu_src * src, const char * swizzle)
{
   unsigned i = 0;
   while (swizzle[i]) {
      src->swizzle[i] = translate_swizzle(swizzle[i]);
      i++;
   }
}

static void check_swizzle(nir_alu_src * src, const char * swizzle)
{
   unsigned i = 0;
   while (swizzle[i]) {
      ASSERT_TRUE(src->swizzle[i] == translate_swizzle(swizzle[i]));
      i++;
   }
}

/* ---- part one: Mesa 26.2.2 opt_shrink_vectors_tests.cpp --------------------- */

static void
upstream_load_const_trailing_component_only(void)
{
   struct nir_test t;
   upstream_begin(&t, "upstream-load_const_trailing_component_only");
   nir_builder *b = t.b;

   nir_def *imm_vec = nir_imm_vec4(b, 1.0, 2.0, 3.0, 4.0);

   nir_def *alu_result = nir_build_alu1(b, nir_op_mov, imm_vec);
   nir_alu_instr *alu_instr = nir_def_as_alu(alu_result);
   set_swizzle(&alu_instr->src[0], "x");
   set_components(alu_result, 1);

   nir_store_var(b, t.out_var, alu_result, 1);

   ASSERT_TRUE(nir_opt_shrink_vectors(b->shader, true));

   nir_validate_shader(b->shader, NULL);

   ASSERT_TRUE(imm_vec->num_components == 1);
   nir_load_const_instr *imm_vec_instr = nir_def_as_load_const(imm_vec);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[0], 32) == 1.0);

   ASSERT_FALSE(nir_opt_shrink_vectors(b->shader, true));
   test_end(&t);
}

static void
upstream_alu_trailing_component_only(void)
{
   struct nir_test t;
   upstream_begin(&t, "upstream-alu_trailing_component_only");
   nir_builder *b = t.b;

   nir_def *alu_result = nir_build_alu1(b, nir_op_mov, t.in_def);
   nir_alu_instr *alu_instr = nir_def_as_alu(alu_result);
   set_components(alu_result, 4);
   set_swizzle(&alu_instr->src[0], "xyxx");

   nir_def *alu2_result = nir_build_alu1(b, nir_op_mov, alu_result);
   nir_alu_instr *alu2_instr = nir_def_as_alu(alu2_result);
   set_swizzle(&alu2_instr->src[0], "x");
   set_components(alu2_result, 1);

   nir_store_var(b, t.out_var, alu2_result, 1);

   ASSERT_TRUE(nir_opt_shrink_vectors(b->shader, true));

   nir_validate_shader(b->shader, NULL);

   check_swizzle(&alu_instr->src[0], "x");
   ASSERT_TRUE(alu_result->num_components == 1);

   ASSERT_FALSE(nir_opt_shrink_vectors(b->shader, true));
   test_end(&t);
}

static void
upstream_simple(void)
{
   struct nir_test t;
   upstream_begin(&t, "upstream-simple");
   nir_builder *b = t.b;

   nir_def *imm_vec = nir_imm_vec4(b, 3.0, 1.0, 2.0, 1.0);

   nir_def *alu_result = nir_build_alu2(b, nir_op_fadd, t.in_def, imm_vec);
   nir_alu_instr *alu_instr = nir_def_as_alu(alu_result);
   set_components(alu_result, 4);
   set_swizzle(&alu_instr->src[0], "xxxy");
   set_swizzle(&alu_instr->src[1], "ywyz");

   nir_def *alu2_result = nir_build_alu2(b, nir_op_fdot3, alu_result, alu_result);
   nir_alu_instr *alu2_instr = nir_def_as_alu(alu2_result);
   set_swizzle(&alu2_instr->src[0], "xzw");
   set_swizzle(&alu2_instr->src[1], "xzw");

   nir_store_var(b, t.out_var, alu2_result, 1);

   ASSERT_TRUE(nir_opt_shrink_vectors(b->shader, true));

   nir_validate_shader(b->shader, NULL);

   ASSERT_TRUE(imm_vec->num_components == 2);
   nir_load_const_instr *imm_vec_instr = nir_def_as_load_const(imm_vec);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[0], 32) == 1.0);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[1], 32) == 2.0);

   ASSERT_TRUE(alu_result->num_components == 2);
   check_swizzle(&alu_instr->src[0], "xy");
   check_swizzle(&alu_instr->src[1], "xy");

   check_swizzle(&alu2_instr->src[0], "xxy");
   check_swizzle(&alu2_instr->src[1], "xxy");

   ASSERT_FALSE(nir_opt_shrink_vectors(b->shader, true));

   nir_validate_shader(b->shader, NULL);
   test_end(&t);
}

static void
upstream_vec8(void)
{
   struct nir_test t;
   upstream_begin(&t, "upstream-vec8");
   nir_builder *b = t.b;

   nir_const_value v[8] = {
      nir_const_value_for_float(1.0, 32),
      nir_const_value_for_float(1.0, 32),
      nir_const_value_for_float(2.0, 32),
      nir_const_value_for_float(3.0, 32),
      nir_const_value_for_float(4.0, 32),
      nir_const_value_for_float(5.0, 32),
      nir_const_value_for_float(2.0, 32),
      nir_const_value_for_float(6.0, 32),
   };
   nir_def *imm_vec = nir_build_imm(b, 8, 32, v);

   nir_def *alu_result = nir_build_alu2(b, nir_op_fadd, t.in_def, imm_vec);
   nir_alu_instr *alu_instr = nir_def_as_alu(alu_result);
   set_components(alu_result, 8);
   set_swizzle(&alu_instr->src[0], "xxxxxxxy");
   set_swizzle(&alu_instr->src[1], "afhdefgh");

   nir_def *alu2_result = nir_build_alu2(b, nir_op_fdot8, alu_result, alu_result);
   nir_alu_instr *alu2_instr = nir_def_as_alu(alu2_result);
   set_swizzle(&alu2_instr->src[0], "accdefgh");
   set_swizzle(&alu2_instr->src[1], "accdefgh");

   nir_store_var(b, t.out_var, alu2_result, 1);

   ASSERT_TRUE(nir_opt_shrink_vectors(b->shader, true));

   nir_validate_shader(b->shader, NULL);

   ASSERT_TRUE(imm_vec->num_components == 8);
   nir_load_const_instr *imm_vec_instr = nir_def_as_load_const(imm_vec);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[0], 32) == 1.0);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[1], 32) == 3.0);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[2], 32) == 4.0);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[3], 32) == 5.0);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[4], 32) == 2.0);
   ASSERT_TRUE(nir_const_value_as_float(imm_vec_instr->value[5], 32) == 6.0);

   ASSERT_TRUE(alu_result->num_components == 8);
   check_swizzle(&alu_instr->src[0], "xxxxxxy");
   check_swizzle(&alu_instr->src[1], "afbcdef");

   check_swizzle(&alu2_instr->src[0], "abbcdefg");
   check_swizzle(&alu2_instr->src[1], "abbcdefg");

   ASSERT_FALSE(nir_opt_shrink_vectors(b->shader, true));

   nir_validate_shader(b->shader, NULL);
   test_end(&t);
}

/* The loop of opt_shrink_phis_loop_simple and opt_shrink_phis_loop_phi_out
 * (shared here; the upstream cases build it inline):
 *
 *    v = vec4(0.0, 0.0, 0.0, 0.0);
 *    while (v.y < 3) {
 *       v.y += 1.0;
 *    }
 */
struct phi_loop {
   nir_phi_instr *phi;
   nir_def *phi_def;
   nir_alu_instr *fge_alu_instr, *fadd_alu_instr;
   nir_loop *loop;
};

static void
build_phi_loop_simple(nir_builder *b, struct phi_loop *l, bool phi_out)
{
   nir_def *v = nir_imm_vec4(b, 0.0, 0.0, 0.0, 0.0);
   nir_def *increment = nir_imm_float(b, 1.0);
   nir_def *loop_max = nir_imm_float(b, 3.0);

   nir_phi_instr *const phi = nir_phi_instr_create(b->shader);
   nir_def *phi_def = &phi->dest.ssa;

   nir_loop *loop = nir_push_loop(b);

   nir_def_init(&phi->instr, &phi->dest.ssa, v->num_components, v->bit_size);

   nir_phi_instr_add_src(phi, nir_def_block(v), v);

   nir_def *fge = nir_fge(b, phi_def, loop_max);
   nir_alu_instr *fge_alu_instr = nir_def_as_alu(fge);
   set_components(fge, 1);
   fge_alu_instr->src[0].swizzle[0] = 1;

   nir_if *nif = nir_push_if(b, fge);
   {
      nir_jump_instr *jump = nir_jump_instr_create(b->shader, nir_jump_break);
      nir_builder_instr_insert(b, &jump->instr);
   }
   nir_pop_if(b, nif);

   nir_def *fadd = nir_fadd(b, phi_def, increment);
   nir_alu_instr *fadd_alu_instr = nir_def_as_alu(fadd);
   set_components(fadd, 1);
   fadd_alu_instr->src[0].swizzle[0] = 1;

   nir_scalar srcs[4] = {{0}};
   for (unsigned i = 0; i < 4; i++) {
      srcs[i] = nir_get_scalar(phi_def, i);
   }
   srcs[1] = nir_get_scalar(fadd, 0);
   nir_def *vec = nir_vec_scalars(b, srcs, 4);

   nir_phi_instr_add_src(phi, nir_def_block(vec), vec);

   nir_pop_loop(b, loop);

   if (phi_out) {
      nir_variable *out_var = nir_variable_create(b->shader,
                                                  nir_var_shader_out,
                                                  glsl_vec_type(4), "out4");

      nir_store_var(b, out_var, phi_def, BITFIELD_MASK(4));
   }

   b->cursor = nir_before_block(nir_loop_first_block(loop));
   nir_builder_instr_insert(b, &phi->instr);

   l->phi = phi;
   l->phi_def = phi_def;
   l->fge_alu_instr = fge_alu_instr;
   l->fadd_alu_instr = fadd_alu_instr;
   l->loop = loop;
}

static void
upstream_phis_loop_simple(void)
{
   struct nir_test t;
   struct phi_loop l;
   upstream_begin(&t, "upstream-phis_loop_simple");
   build_phi_loop_simple(t.b, &l, false);

   nir_validate_shader(t.b->shader, NULL);

   ASSERT_TRUE(nir_opt_shrink_vectors(t.b->shader, true));
   ASSERT_TRUE(l.phi_def->num_components == 1);
   check_swizzle(&l.fge_alu_instr->src[0], "x");
   check_swizzle(&l.fadd_alu_instr->src[0], "x");

   nir_validate_shader(t.b->shader, NULL);
   test_end(&t);
}

static void
upstream_phis_loop_swizzle(void)
{
   struct nir_test t;
   upstream_begin(&t, "upstream-phis_loop_swizzle");
   nir_builder *b = t.b;

   /*    v = vec4(0.0, 0.0, 0.0, 0.0);
    *    while (v.z < 3) {
    *       v = vec4(v.x, v.z + 1, v.y, v.w};
    *    }
    */
   nir_def *v = nir_imm_vec4(b, 0.0, 0.0, 0.0, 0.0);
   nir_def *increment = nir_imm_float(b, 1.0);
   nir_def *loop_max = nir_imm_float(b, 3.0);

   nir_phi_instr *const phi = nir_phi_instr_create(b->shader);
   nir_def *phi_def = &phi->dest.ssa;

   nir_loop *loop = nir_push_loop(b);

   nir_def_init(&phi->instr, &phi->dest.ssa, v->num_components, v->bit_size);

   nir_phi_instr_add_src(phi, nir_def_block(v), v);

   nir_def *fge = nir_fge(b, phi_def, loop_max);
   nir_alu_instr *fge_alu_instr = nir_def_as_alu(fge);
   set_components(fge, 1);
   fge_alu_instr->src[0].swizzle[0] = 2;

   nir_if *nif = nir_push_if(b, fge);

      nir_jump_instr *jump = nir_jump_instr_create(b->shader, nir_jump_break);
      nir_builder_instr_insert(b, &jump->instr);

   nir_pop_if(b, nif);

   nir_def *fadd = nir_fadd(b, phi_def, increment);
   nir_alu_instr *fadd_alu_instr = nir_def_as_alu(fadd);
   set_components(fadd, 1);
   fadd_alu_instr->src[0].swizzle[0] = 2;

   nir_scalar srcs[4] = {{0}};
   srcs[0] = nir_get_scalar(phi_def, 0);
   srcs[1] = nir_get_scalar(fadd, 0);
   srcs[2] = nir_get_scalar(phi_def, 1);
   srcs[3] = nir_get_scalar(phi_def, 3);
   nir_def *vec = nir_vec_scalars(b, srcs, 4);

   nir_phi_instr_add_src(phi, nir_def_block(vec), vec);

   nir_pop_loop(b, loop);

   b->cursor = nir_before_block(nir_loop_first_block(loop));
   nir_builder_instr_insert(b, &phi->instr);

   nir_validate_shader(b->shader, NULL);

   ASSERT_TRUE(nir_opt_shrink_vectors(b->shader, true));
   ASSERT_TRUE(phi_def->num_components == 2);

   check_swizzle(&fge_alu_instr->src[0], "y");
   check_swizzle(&fadd_alu_instr->src[0], "y");

   nir_validate_shader(b->shader, NULL);
   test_end(&t);
}

static void
upstream_phis_loop_phi_out(void)
{
   struct nir_test t;
   struct phi_loop l;
   upstream_begin(&t, "upstream-phis_loop_phi_out");
   build_phi_loop_simple(t.b, &l, true);

   nir_validate_shader(t.b->shader, NULL);

   ASSERT_FALSE(nir_opt_shrink_vectors(t.b->shader, true));
   ASSERT_TRUE(l.phi_def->num_components == 4);
   test_end(&t);
}

/* ---- part two: the paths upstream's file does not reach ---------------------- */

/* A value read by one ALU instruction per given component (nir_channel's
 * swizzled mov, an ALU use) and summed into the scalar "out". */
static nir_def *
sum_channels(nir_builder *b, nir_def *def, unsigned mask)
{
   nir_def *sum = NULL;
   u_foreach_bit(c, mask) {
      nir_def *lane = nir_channel(b, def, c);
      sum = sum ? nir_fadd(b, sum, lane) : lane;
   }
   return sum;
}

static void
store_out(struct nir_test *t, nir_def *scalar)
{
   nir_variable *out = nir_variable_create(t->b->shader, nir_var_shader_out, glsl_float_type(), "out");
   nir_store_var(t->b, out, scalar, 1);
}

/* Each part-two case builds its shader twice: once for the ported pass
 * (checked), once for 21.3.9's (its outcome printed and checked as the
 * difference this case records). */
typedef void (*case_fn)(bool ported);

static void
run_case(const char *name, case_fn fn)
{
   (void)name;
   fn(true);
   fn(false);
}

static bool
shrink(struct nir_test *t, bool ported)
{
   bool progress = ported ? nir_opt_shrink_vectors(t->b->shader, true)
                          : core_21_3_9_shrink_vectors(t->b->shader);
   nir_validate_shader(t->b->shader, ported ? "after the 26.2.2 pass" : "after the 21.3.9 pass");
   return progress;
}

/* opt_shrink_or_split_vector/create_smaller_vec: a vec4 whose uses read
 * .xy and .zw apart becomes two vec2s of the resolved scalars (through the
 * movs nir_channel made); 21.3.9 sees all four components read. */
static void
ciuki_split_vector(bool ported)
{
   struct nir_test t;
   upstream_begin(&t, ported ? "ciuki-split_vector" : "ciuki-split_vector[21.3.9 pass]");
   nir_builder *b = t.b;

   nir_def *s0 = nir_channel(b, t.in_def, 0);
   nir_def *s1 = nir_channel(b, t.in_def, 1);
   nir_def *s2 = nir_fmul(b, s0, s1);
   nir_def *s3 = nir_fadd(b, s0, s1);
   nir_def *vec = nir_vec4(b, s0, s1, s2, s3);
   nir_def *lo = nir_channels(b, vec, 0x3);
   nir_def *hi = nir_channels(b, vec, 0xc);
   nir_alu_instr *lo_mov = nir_def_as_alu(lo), *hi_mov = nir_def_as_alu(hi);
   nir_store_var(b, t.out_var, nir_fdot2(b, lo, hi), 1);
   nir_validate_shader(b->shader, NULL);

   bool progress = shrink(&t, ported);
   if (ported) {
      ASSERT_TRUE(progress);
      nir_def *lo_src = lo_mov->src[0].src.ssa, *hi_src = hi_mov->src[0].src.ssa;
      ASSERT_TRUE(lo_src != vec && hi_src != vec && lo_src != hi_src);
      ASSERT_TRUE(lo_src->num_components == 2 && hi_src->num_components == 2);
      nir_alu_instr *lo_vec = nir_def_as_alu(lo_src), *hi_vec = nir_def_as_alu(hi_src);
      ASSERT_TRUE(lo_vec->op == nir_op_vec2 && hi_vec->op == nir_op_vec2);
      /* .x and .y resolve through nir_channel's movs to the input load */
      ASSERT_TRUE(lo_vec->src[0].src.ssa == t.in_def && lo_vec->src[0].swizzle[0] == 0);
      ASSERT_TRUE(lo_vec->src[1].src.ssa == t.in_def && lo_vec->src[1].swizzle[0] == 1);
      ASSERT_TRUE(hi_vec->src[0].src.ssa == s2 && hi_vec->src[1].src.ssa == s3);
      check_swizzle(&lo_mov->src[0], "xy");
      check_swizzle(&hi_mov->src[0], "xy");
      ASSERT_TRUE(list_is_empty(&vec->uses));
      ASSERT_FALSE(shrink(&t, ported));
   } else {
      ASSERT_FALSE(progress);
      ASSERT_TRUE(lo_mov->src[0].src.ssa == vec && hi_mov->src[0].src.ssa == vec);
      printf("  21.3.9 pass: no progress (the vec4 keeps its four read components)\n");
   }
   test_end(&t);
}

/* shrink_dest_to_read_mask with shrink_start, the COMPONENT index:
 * load_interpolated_input read at .zw becomes a vec2 at component 2 and its
 * readers are reswizzled; 21.3.9 trims trailing components only. */
static void
ciuki_start_component(bool ported)
{
   struct nir_test t;
   test_begin(&t, ported ? "ciuki-start_component" : "ciuki-start_component[21.3.9 pass]", MESA_SHADER_FRAGMENT);
   nir_builder *b = t.b;

   nir_def *bary = nir_load_barycentric_pixel(b, 32, .interp_mode = INTERP_MODE_SMOOTH);
   nir_def *in = nir_load_interpolated_input(b, 4, 32, bary, nir_imm_int(b, 0), .base = 0, .component = 0,
                                             .dest_type = nir_type_float32);
   nir_intrinsic_instr *load = nir_def_as_intrinsic(in);
   nir_def *z = nir_channel(b, in, 2), *w = nir_channel(b, in, 3);
   store_out(&t, nir_fadd(b, z, w));
   nir_validate_shader(b->shader, NULL);

   bool progress = shrink(&t, ported);
   if (ported) {
      ASSERT_TRUE(progress);
      ASSERT_TRUE(in->num_components == 2 && load->num_components == 2);
      ASSERT_TRUE(nir_intrinsic_component(load) == 2);
      ASSERT_TRUE(nir_def_as_alu(z)->src[0].swizzle[0] == 0);
      ASSERT_TRUE(nir_def_as_alu(w)->src[0].swizzle[0] == 1);
      ASSERT_FALSE(shrink(&t, ported));
   } else {
      ASSERT_FALSE(progress);
      ASSERT_TRUE(in->num_components == 4 && nir_intrinsic_component(load) == 0);
      printf("  21.3.9 pass: no progress (vec4 at component 0: the leading .xy stay)\n");
   }
   test_end(&t);
}

/* shrink_start through the offset source (nir_add_io_offset): load_ubo read
 * at .yz becomes a vec2 four bytes further on, its alignment offset moved
 * with it; 21.3.9 trims .w only. */
static void
ciuki_start_offset_ubo(bool ported)
{
   struct nir_test t;
   test_begin(&t, ported ? "ciuki-start_offset_ubo" : "ciuki-start_offset_ubo[21.3.9 pass]", MESA_SHADER_FRAGMENT);
   nir_builder *b = t.b;

   nir_def *offset = nir_imm_int(b, 16);
   nir_def *ubo = nir_load_ubo(b, 4, 32, nir_imm_int(b, 0), offset, .align_mul = 16, .align_offset = 0,
                               .range_base = 0, .range = 64);
   nir_intrinsic_instr *load = nir_def_as_intrinsic(ubo);
   nir_def *y = nir_channel(b, ubo, 1), *z = nir_channel(b, ubo, 2);
   store_out(&t, nir_fadd(b, y, z));
   nir_validate_shader(b->shader, NULL);

   bool progress = shrink(&t, ported);
   ASSERT_TRUE(progress);
   if (ported) {
      ASSERT_TRUE(ubo->num_components == 2 && load->num_components == 2);
      ASSERT_TRUE(nir_intrinsic_align_mul(load) == 16 && nir_intrinsic_align_offset(load) == 4);
      nir_alu_instr *add = nir_src_as_alu_instr(load->src[1]);
      ASSERT_TRUE(add && add->op == nir_op_iadd && add->src[0].src.ssa == offset);
      ASSERT_TRUE(nir_src_is_const(add->src[1].src) && nir_src_as_uint(add->src[1].src) == 4);
      ASSERT_TRUE(nir_def_as_alu(y)->src[0].swizzle[0] == 0);
      ASSERT_TRUE(nir_def_as_alu(z)->src[0].swizzle[0] == 1);
      ASSERT_FALSE(shrink(&t, ported));
   } else {
      ASSERT_TRUE(ubo->num_components == 3 && load->src[1].ssa == offset);
      printf("  21.3.9 pass: vec3 at byte offset 16 (trailing .w only)\n");
   }
   test_end(&t);
}

/* load_ubo_vec4 has a COMPONENT index in both releases: read at .yw it
 * becomes a vec3 at component 1; 21.3.9's pass does not visit load_ubo_vec4. */
static void
ciuki_start_ubo_vec4(bool ported)
{
   struct nir_test t;
   test_begin(&t, ported ? "ciuki-start_ubo_vec4" : "ciuki-start_ubo_vec4[21.3.9 pass]", MESA_SHADER_FRAGMENT);
   nir_builder *b = t.b;

   nir_def *ubo = nir_load_ubo_vec4(b, 4, 32, nir_imm_int(b, 0), nir_imm_int(b, 1), .component = 0);
   nir_intrinsic_instr *load = nir_def_as_intrinsic(ubo);
   nir_def *y = nir_channel(b, ubo, 1), *w = nir_channel(b, ubo, 3);
   store_out(&t, nir_fadd(b, y, w));
   nir_validate_shader(b->shader, NULL);

   bool progress = shrink(&t, ported);
   if (ported) {
      ASSERT_TRUE(progress);
      ASSERT_TRUE(ubo->num_components == 3 && load->num_components == 3);
      ASSERT_TRUE(nir_intrinsic_component(load) == 1);
      ASSERT_TRUE(nir_src_is_const(load->src[1]) && nir_src_as_uint(load->src[1]) == 1);
      ASSERT_TRUE(nir_def_as_alu(y)->src[0].swizzle[0] == 0);
      ASSERT_TRUE(nir_def_as_alu(w)->src[0].swizzle[0] == 2);
      ASSERT_FALSE(shrink(&t, ported));
   } else {
      ASSERT_FALSE(progress);
      ASSERT_TRUE(ubo->num_components == 4);
      printf("  21.3.9 pass: no progress (load_ubo_vec4 is not in its list)\n");
   }
   test_end(&t);
}

/* load_constant: 26.2.2 names its offset source (nir_lower_io.c:1013,
 * restated in mesa26.h), 21.3.9's table does not, so only the ported pass
 * moves its start: read at .zw it becomes a vec2 eight bytes on. */
static void
ciuki_start_offset_table(bool ported)
{
   struct nir_test t;
   test_begin(&t, ported ? "ciuki-start_offset_table" : "ciuki-start_offset_table[21.3.9 pass]",
              MESA_SHADER_FRAGMENT);
   nir_builder *b = t.b;

   nir_def *offset = nir_imm_int(b, 0);
   nir_def *c = nir_load_constant(b, 4, 32, offset, .base = 0, .range = 16, .align_mul = 16, .align_offset = 0);
   nir_intrinsic_instr *load = nir_def_as_intrinsic(c);
   store_out(&t, sum_channels(b, c, 0xc));
   nir_validate_shader(b->shader, NULL);

   ASSERT_TRUE(nir_get_io_offset_src(load) == &load->src[0]);

   bool progress = shrink(&t, ported);
   if (ported) {
      ASSERT_TRUE(progress);
      ASSERT_TRUE(c->num_components == 2 && load->num_components == 2);
      ASSERT_TRUE(nir_intrinsic_align_offset(load) == 8);
      nir_alu_instr *add = nir_src_as_alu_instr(load->src[0]);
      ASSERT_TRUE(add && add->op == nir_op_iadd && add->src[0].src.ssa == offset);
      ASSERT_TRUE(nir_src_is_const(add->src[1].src) && nir_src_as_uint(add->src[1].src) == 8);
      ASSERT_FALSE(shrink(&t, ported));
   } else {
      ASSERT_FALSE(progress);
      ASSERT_TRUE(c->num_components == 4 && load->src[0].ssa == offset);
      printf("  21.3.9 pass: no progress (its offset table names no load_constant source)\n");
   }
   test_end(&t);
}

/* A load read by an intrinsic keeps every component in both passes. */
static void
ciuki_intrinsic_use_keeps(bool ported)
{
   struct nir_test t;
   test_begin(&t, ported ? "ciuki-intrinsic_use_keeps" : "ciuki-intrinsic_use_keeps[21.3.9 pass]",
              MESA_SHADER_FRAGMENT);
   nir_builder *b = t.b;

   nir_def *ubo = nir_load_ubo(b, 4, 32, nir_imm_int(b, 0), nir_imm_int(b, 32), .align_mul = 16,
                               .align_offset = 0, .range_base = 0, .range = 64);
   nir_variable *out = nir_variable_create(b->shader, nir_var_shader_out, glsl_vec_type(4), "out4");
   nir_store_var(b, out, ubo, 0x6);
   nir_validate_shader(b->shader, NULL);

   ASSERT_FALSE(shrink(&t, ported));
   ASSERT_TRUE(ubo->num_components == 4);
   test_end(&t);
}

/* opt_shrink_vectors_tex: a sparse sample whose residency code is unread
 * becomes a plain vec4 sample; 21.3.9's pass does not visit tex. */
static void
ciuki_sparse_tex(bool ported)
{
   struct nir_test t;
   test_begin(&t, ported ? "ciuki-sparse_tex" : "ciuki-sparse_tex[21.3.9 pass]", MESA_SHADER_FRAGMENT);
   nir_builder *b = t.b;

   nir_variable *coord_var = nir_variable_create(b->shader, nir_var_shader_in, glsl_vec_type(2), "coord");
   nir_def *coord = nir_load_var(b, coord_var);
   nir_tex_instr *tex = nir_tex_instr_create(b->shader, 1);
   tex->op = nir_texop_tex;
   tex->sampler_dim = GLSL_SAMPLER_DIM_2D;
   tex->dest_type = nir_type_float32;
   tex->coord_components = 2;
   tex->is_sparse = true;
   tex->texture_index = 0;
   tex->sampler_index = 0;
   tex->src[0].src_type = nir_tex_src_coord;
   tex->src[0].src = nir_src_for_ssa(coord);
   nir_ssa_dest_init(&tex->instr, &tex->dest, nir_tex_instr_dest_size(tex), 32, NULL);
   nir_builder_instr_insert(b, &tex->instr);
   ASSERT_TRUE(tex->dest.ssa.num_components == 5);
   store_out(&t, sum_channels(b, &tex->dest.ssa, 0x3));
   nir_validate_shader(b->shader, NULL);

   bool progress = shrink(&t, ported);
   if (ported) {
      ASSERT_TRUE(progress);
      ASSERT_TRUE(!tex->is_sparse && tex->dest.ssa.num_components == 4);
      ASSERT_TRUE(nir_tex_instr_dest_size(tex) == 4);
      ASSERT_FALSE(shrink(&t, ported));
   } else {
      ASSERT_FALSE(progress);
      ASSERT_TRUE(tex->is_sparse && tex->dest.ssa.num_components == 5);
      printf("  21.3.9 pass: no progress (sparse sample kept)\n");
   }
   test_end(&t);
}

/* shrink_intrinsic_to_non_sparse: a sparse image load whose residency code
 * is unread becomes the plain load; 21.3.9's pass does not visit it. */
static void
ciuki_sparse_image(bool ported)
{
   struct nir_test t;
   test_begin(&t, ported ? "ciuki-sparse_image" : "ciuki-sparse_image[21.3.9 pass]", MESA_SHADER_FRAGMENT);
   nir_builder *b = t.b;

   nir_def *texel = nir_bindless_image_sparse_load(b, 5, 32, nir_imm_int(b, 7), nir_imm_ivec4(b, 1, 2, 0, 0),
                                                   nir_imm_int(b, 0), nir_imm_int(b, 0),
                                                   .image_dim = GLSL_SAMPLER_DIM_2D,
                                                   .format = PIPE_FORMAT_R32G32B32A32_FLOAT,
                                                   .dest_type = nir_type_float32);
   nir_intrinsic_instr *load = nir_def_as_intrinsic(texel);
   store_out(&t, sum_channels(b, texel, 0x1));
   nir_validate_shader(b->shader, NULL);

   bool progress = shrink(&t, ported);
   if (ported) {
      ASSERT_TRUE(progress);
      ASSERT_TRUE(load->intrinsic == nir_intrinsic_bindless_image_load);
      ASSERT_TRUE(texel->num_components == 4 && load->num_components == 4);
      ASSERT_FALSE(shrink(&t, ported));
   } else {
      ASSERT_FALSE(progress);
      ASSERT_TRUE(load->intrinsic == nir_intrinsic_bindless_image_sparse_load && texel->num_components == 5);
      printf("  21.3.9 pass: no progress (sparse image load kept)\n");
   }
   test_end(&t);
}

/* opt_shrink_vectors_ssa_undef: trailing components only (shrink_start is
 * false for undef), the same result in both passes. */
static void
ciuki_undef(bool ported)
{
   struct nir_test t;
   upstream_begin(&t, ported ? "ciuki-undef" : "ciuki-undef[21.3.9 pass]");
   nir_builder *b = t.b;

   nir_def *u = nir_undef(b, 4, 32);
   nir_store_var(b, t.out_var, sum_channels(b, u, 0x2), 1);
   nir_validate_shader(b->shader, NULL);

   ASSERT_TRUE(shrink(&t, ported));
   ASSERT_TRUE(u->num_components == 2);
   ASSERT_FALSE(shrink(&t, ported));
   test_end(&t);
}

/* 26.2.2 visits no store (its intrinsic list holds loads only); 21.3.9
 * trims a store's value to its write mask. */
static void
ciuki_store_kept(bool ported)
{
   struct nir_test t;
   test_begin(&t, ported ? "ciuki-store_kept" : "ciuki-store_kept[21.3.9 pass]", MESA_SHADER_FRAGMENT);
   nir_builder *b = t.b;

   nir_variable *in_var = nir_variable_create(b->shader, nir_var_shader_in, glsl_vec_type(4), "in4");
   nir_def *value = nir_fmul_imm(b, nir_load_var(b, in_var), 2.0);
   nir_store_output(b, value, nir_imm_int(b, 0), .base = 0, .write_mask = 0x3, .component = 0,
                    .src_type = nir_type_float32);
   nir_intrinsic_instr *store = nir_instr_as_intrinsic(nir_block_last_instr(nir_cursor_current_block(b->cursor)));
   ASSERT_TRUE(store->intrinsic == nir_intrinsic_store_output);
   nir_validate_shader(b->shader, NULL);

   bool progress = shrink(&t, ported);
   if (ported) {
      ASSERT_FALSE(progress);
      ASSERT_TRUE(store->num_components == 4 && store->src[0].ssa == value);
   } else {
      ASSERT_TRUE(progress);
      ASSERT_TRUE(store->num_components == 2 && store->src[0].ssa->num_components == 2);
      printf("  21.3.9 pass: the store trimmed to its write mask (vec2)\n");
   }
   test_end(&t);
}

/* The driver's loop (chrome9_context.c 8155-8159, chrome9_fs_split.c
 * 721-725): shrink, copy propagation and dead code until no progress, on
 * the loop of opt_shrink_phis_loop_simple. The 26.2.2 pass narrows the phi
 * to its one read component and the loop settles; 21.3.9's keeps the vec4
 * phi. */
static void
ciuki_driver_fixpoint(bool ported)
{
   struct nir_test t;
   struct phi_loop l;
   upstream_begin(&t, ported ? "ciuki-driver_fixpoint" : "ciuki-driver_fixpoint[21.3.9 pass]");
   build_phi_loop_simple(t.b, &l, false);
   nir_validate_shader(t.b->shader, NULL);

   unsigned rounds = 0;
   for (bool progress = true; progress; rounds++) {
      ASSERT_TRUE(rounds < 16);
      progress = shrink(&t, ported);
      progress |= nir_opt_copy_prop(t.b->shader);
      progress |= nir_opt_dce(t.b->shader);
      nir_validate_shader(t.b->shader, "driver fixpoint round");
   }
   nir_phi_instr *phi = NULL;
   nir_foreach_instr(instr, nir_loop_first_block(l.loop)) {
      if (instr->type == nir_instr_type_phi) {
         ASSERT_TRUE(!phi);
         phi = nir_instr_as_phi(instr);
      }
   }
   ASSERT_TRUE(phi);
   if (ported)
      ASSERT_TRUE(phi->dest.ssa.num_components == 1);
   else
      ASSERT_TRUE(phi->dest.ssa.num_components == 4);
   printf("  %s pass: settled after %u rounds, loop phi vec%u\n", ported ? "26.2.2" : "21.3.9", rounds,
          phi->dest.ssa.num_components);
   test_end(&t);
}

/* ---- fx-chromeh6 part 6: the other ported units (review r1 findings 1, 4,
 * 7, 9, 10, 11) ---------------------------------------------------------------
 *
 * Each case builds a shader, runs the libchrome9 pass (the 26.2.2 name,
 * bound by mesa26.h), validates it and, where the shader computes a value,
 * checks the value through the reference evaluator (chrome9_nir_eval.h)
 * before and after the pass. tests/host/test_chrome9_nir26.py --controls
 * builds the same binary with one hunk reverted at a time and requires the
 * case named for that hunk to fail. */
#include "chrome9_nir_eval.h"

/* 21.3.9's own nir_opt_if (nir.h; the core's callers keep it), beside the
 * libchrome9 pass the driver's nir_opt_if(nir, 0) binds to. */
#pragma push_macro("nir_opt_if")
#undef nir_opt_if
static bool
core_21_3_9_opt_if(nir_shader *shader)
{
   return nir_opt_if(shader, false);
}
#pragma pop_macro("nir_opt_if")

/* The input values every evaluated case runs with (in.x; in.y is 0.25). */
static const float eval_inputs[] = { 0.2f, 0.5f, 0.9f, 1.5f, 2.0f, 4.0f };
#define EVAL_RUNS ARRAY_SIZE(eval_inputs)

static float
eval_out(nir_shader *shader, float x, const float *texel)
{
   const float in[4] = { x, 0.25f, 0.0f, 0.0f };
   return eval_f(eval_shader(shader, in, texel, "out", fail).c[0]);
}

static void
eval_all(nir_shader *shader, const float *texel, float out[EVAL_RUNS])
{
   for (unsigned i = 0; i < EVAL_RUNS; i++)
      out[i] = eval_out(shader, eval_inputs[i], texel);
}

static void
check_same_results(nir_shader *shader, const float *texel, const float before[EVAL_RUNS],
                   const char *what)
{
   float after[EVAL_RUNS];
   eval_all(shader, texel, after);
   for (unsigned i = 0; i < EVAL_RUNS; i++) {
      if (after[i] != before[i]) {
         char msg[160];
         snprintf(msg, sizeof(msg), "%s: in.x %g gives %g, %g before the pass", what,
                  eval_inputs[i], after[i], before[i]);
         fail(__LINE__, msg);
      }
   }
}

/* A loop-header phi: created after nir_push_loop, its pre-loop source
 * `init` (defined in the block before the loop); finished with the
 * back-edge source `back`, defined in the loop's last block, and inserted
 * at the top of the header (as build_phi_loop_simple above). */
static nir_phi_instr *
loop_phi_begin(nir_builder *b, nir_def *init)
{
   nir_phi_instr *phi = nir_phi_instr_create(b->shader);
   nir_def_init(&phi->instr, &phi->dest.ssa, init->num_components, init->bit_size);
   nir_phi_instr_add_src(phi, nir_def_block(init), init);
   return phi;
}

static void
loop_phi_end(nir_builder *b, nir_loop *loop, nir_phi_instr *phi, nir_block *pred, nir_def *back)
{
   nir_phi_instr_add_src(phi, pred, back);
   nir_cursor saved = b->cursor;
   b->cursor = nir_before_block(nir_loop_first_block(loop));
   nir_builder_instr_insert(b, &phi->instr);
   b->cursor = saved;
}

static void
push_break_if(nir_builder *b, nir_def *cond)
{
   nir_if *nif = nir_push_if(b, cond);
   nir_jump(b, nir_jump_break);
   nir_pop_if(b, nif);
}

/* loop { p = phi(pre: init, back: 1.0); [q = p * 2.0;] if (p >= 0.5) break; }
 * The constant loop-carried value makes nir_opt_loop peel the initial break
 * (26.2.2 nir_opt_loop.c should_peel_initial_break, has_phi_with_constant_src). */
static nir_loop *
build_const_phi_loop(nir_builder *b, nir_def *init, nir_phi_instr **phi_out, nir_def **q_out)
{
   nir_loop *loop = nir_push_loop(b);
   nir_phi_instr *phi = loop_phi_begin(b, init);
   if (q_out)
      *q_out = nir_fmul(b, &phi->dest.ssa, nir_imm_float(b, 2.0));
   push_break_if(b, nir_fge(b, &phi->dest.ssa, nir_imm_float(b, 0.5)));
   nir_def *one = nir_imm_float(b, 1.0);
   loop_phi_end(b, loop, phi, nir_def_block(one), one);
   nir_pop_loop(b, loop);
   *phi_out = phi;
   return loop;
}

/* Finding 1: loop A is peeled (constant loop-carried value); loop B is not
 * a do-while, has work after its if, and its exit condition reads A's exit
 * value, which after A's peel is a mov from the 21.3.9 register the lowered
 * LCSSA phi became.  The pass must decline B (its condition cannot be
 * constant-folded) instead of chasing the register source as SSA (21.3.9
 * nir.h:2790 asserts; a release build reads the register pointer as a
 * def).  B must be reached in the same run, before the registers are
 * turned back into SSA: nir_opt_loop walks a list with
 * foreach_list_typed_safe, and a peel of a loop that is followed by a block
 * in the same list stitches that block away (nir_cf_extract), which ends
 * the walk of that list.  So A sits in the then branch of an if whose else
 * ends in continue, inside an outer loop: the walk of the outer body goes
 * on after the if, and A's value reaches B without a phi (the block after
 * the if has the then branch as its only predecessor).
 *
 *    loop {                                        (outer, runs once)
 *       if (in.x >= 0.0) {
 *          loop { a = phi(in.x, 1.0); if (a >= 0.5) break; }       (A)
 *       } else {
 *          continue;
 *       }
 *       loop { b = phi(0.0, b + 1.0); if (a < b) break; b + 1.0 } (B)
 *       break;
 *    }
 *    out = b
 */
static void
loop_register_chase(void)
{
   struct nir_test t;
   upstream_begin(&t, "loop-register_chase");
   nir_builder *b = t.b;
   nir_def *x = nir_channel(b, t.in_def, 0);
   nir_loop *outer = nir_push_loop(b);
   nir_if *nif = nir_push_if(b, nir_fge(b, x, nir_imm_float(b, 0.0)));
   nir_def *init = nir_mov(b, x);
   nir_phi_instr *pa;
   nir_loop *la = build_const_phi_loop(b, init, &pa, NULL);
   nir_push_else(b, nif);
   nir_jump(b, nir_jump_continue);
   nir_pop_if(b, nif);

   nir_def *zero = nir_imm_float(b, 0.0);
   nir_loop *lb = nir_push_loop(b);
   nir_phi_instr *pb = loop_phi_begin(b, zero);
   push_break_if(b, nir_flt(b, &pa->dest.ssa, &pb->dest.ssa));
   nir_def *next = nir_fadd(b, &pb->dest.ssa, nir_imm_float(b, 1.0));
   loop_phi_end(b, lb, pb, nir_def_block(next), next);
   nir_pop_loop(b, lb);
   nir_jump(b, nir_jump_break);
   nir_pop_loop(b, outer);
   nir_store_var(b, t.out_var, &pb->dest.ssa, 1);
   nir_validate_shader(b->shader, "loop-register_chase input");

   float before[EVAL_RUNS];
   eval_all(b->shader, NULL, before);
   /* B counts to the first integer above A's exit value (in.x when it is
    * at least 0.5, else 1.0). */
   for (unsigned i = 0; i < EVAL_RUNS; i++) {
      float a = eval_inputs[i] >= 0.5f ? eval_inputs[i] : 1.0f;
      ASSERT_TRUE(before[i] == floorf(a) + 1.0f);
   }

   ASSERT_TRUE(nir_opt_loop(b->shader));
   nir_validate_shader(b->shader, "after nir_opt_loop");
   ASSERT_TRUE(chrome9_nir_loop_do_while(la));
   ASSERT_FALSE(chrome9_nir_loop_do_while(lb));
   check_same_results(b->shader, NULL, before, "loop-register_chase");
   printf("  loop A peeled (do-while), loop B declined; %u inputs evaluate as before\n",
          (unsigned)EVAL_RUNS);
   test_end(&t);
}

/* Finding 4: the initial-break peel of a loop whose header values are read
 * after the loop through LCSSA phis in the exit block (the reordered hunk of
 * patches/nir26/nir_opt_loop.c.patch: the exit block's phis are lowered to
 * registers before the header's defs, whose uses those phis are). */
static void
loop_peel_exit_phi(void)
{
   struct nir_test t;
   upstream_begin(&t, "loop-peel_exit_phi");
   nir_builder *b = t.b;
   nir_phi_instr *p;
   nir_def *q;
   nir_loop *loop = build_const_phi_loop(b, nir_channel(b, t.in_def, 0), &p, &q);
   nir_store_var(b, t.out_var, nir_fadd(b, q, &p->dest.ssa), 1);
   nir_validate_shader(b->shader, "loop-peel_exit_phi input");

   float before[EVAL_RUNS];
   eval_all(b->shader, NULL, before);
   for (unsigned i = 0; i < EVAL_RUNS; i++) {
      float a = eval_inputs[i] >= 0.5f ? eval_inputs[i] : 1.0f;
      ASSERT_TRUE(before[i] == a * 2.0f + a);
   }

   ASSERT_TRUE(nir_opt_loop(b->shader));
   nir_validate_shader(b->shader, "after nir_opt_loop");
   ASSERT_TRUE(chrome9_nir_loop_do_while(loop));
   /* The peeled header is before the loop: the loop now sits in the else of
    * the peeled break. */
   ASSERT_TRUE(loop->cf_node.parent->type == nir_cf_node_if);
   check_same_results(b->shader, NULL, before, "loop-peel_exit_phi");
   printf("  peeled with two exit values; %u inputs evaluate as before\n", (unsigned)EVAL_RUNS);
   test_end(&t);
}

/* Finding 10: the do-while mark survives the driver's nir_shader_clone
 * (mesa26.h binds the name to chrome9_nir_shader_clone).  A marked loop is
 * not peeled again; the core's clone, called under its own name, drops the
 * mark, and the same loop in that copy is peeled. */
static nir_loop *
first_loop(nir_shader *shader)
{
   nir_function_impl *impl = nir_shader_get_entrypoint(shader);
   foreach_list_typed(nir_cf_node, node, node, &impl->body) {
      if (node->type == nir_cf_node_loop)
         return nir_cf_node_as_loop(node);
   }
   return NULL;
}

static void
clone_do_while(void)
{
   struct nir_test t;
   upstream_begin(&t, "clone-do_while");
   nir_builder *b = t.b;
   nir_phi_instr *p;
   nir_loop *loop = build_const_phi_loop(b, nir_channel(b, t.in_def, 0), &p, NULL);
   nir_store_var(b, t.out_var, &p->dest.ssa, 1);
   chrome9_nir_loop_set_do_while(loop);
   ASSERT_FALSE(nir_opt_loop(b->shader));

   nir_shader *copy = nir_shader_clone(NULL, b->shader);
   nir_loop *copy_loop = first_loop(copy);
   ASSERT_TRUE(copy_loop && copy_loop != loop);
   ASSERT_TRUE(chrome9_nir_loop_do_while(copy_loop));
   ASSERT_FALSE(nir_opt_loop(copy));
   ralloc_free(copy);

   nir_shader *core_copy = (nir_shader_clone)(NULL, b->shader);
   nir_loop *core_loop = first_loop(core_copy);
   ASSERT_TRUE(core_loop && !chrome9_nir_loop_do_while(core_loop));
   ASSERT_TRUE(nir_opt_loop(core_copy));
   nir_validate_shader(core_copy, "core clone after nir_opt_loop");
   ralloc_free(core_copy);
   printf("  marked loop kept by the driver's clone (no peel); the core clone drops it (peeled)\n");
   test_end(&t);
}

/* Finding 11: the driver's nir_opt_if(nir, 0) runs the 21.3.9
 * implementations of the transforms 26.2.2's nir_opt_if keeps (part 7,
 * review r2 finding 3: 26.2.2's opt_if_phi_src_unused and either_branch
 * evaluation are not back-ported) and not 21.3.9's loop terminator and
 * last-continue rewrites (26.2.2 moved them to nir_opt_loop, which the
 * driver's TCL pipeline does not run); 21.3.9's pass, which the core keeps,
 * rewrites both shapes. */
static unsigned
block_instr_count(nir_block *block)
{
   return exec_list_length(&block->instr_list);
}

/* loop { p = phi(pre: in.x, back: w); if (p >= 3.0) { break; } else { w = p + 1.0; } } */
static nir_if *
build_terminator_loop(struct nir_test *t)
{
   nir_builder *b = t->b;
   nir_def *x = nir_channel(b, t->in_def, 0);
   nir_loop *loop = nir_push_loop(b);
   nir_phi_instr *p = loop_phi_begin(b, x);
   nir_if *nif = nir_push_if(b, nir_fge(b, &p->dest.ssa, nir_imm_float(b, 3.0)));
   nir_jump(b, nir_jump_break);
   nir_push_else(b, nif);
   nir_def *w = nir_fadd(b, &p->dest.ssa, nir_imm_float(b, 1.0));
   nir_pop_if(b, nif);
   loop_phi_end(b, loop, p, nir_loop_last_block(loop), w);
   nir_pop_loop(b, loop);
   nir_store_var(b, t->out_var, &p->dest.ssa, 1);
   nir_validate_shader(b->shader, "terminator loop input");
   return nif;
}

/* loop { p = phi(pre: in.x, continue: q, back: w); if (p >= 3.0) break;
 *        q = p + 2.0; if (p < 1.0) { continue; } w = p + 1.0; } */
static nir_if *
build_last_continue_loop(struct nir_test *t)
{
   nir_builder *b = t->b;
   nir_def *x = nir_channel(b, t->in_def, 0);
   nir_loop *loop = nir_push_loop(b);
   nir_phi_instr *p = loop_phi_begin(b, x);
   push_break_if(b, nir_fge(b, &p->dest.ssa, nir_imm_float(b, 3.0)));
   nir_def *q = nir_fadd(b, &p->dest.ssa, nir_imm_float(b, 2.0));
   nir_if *nif = nir_push_if(b, nir_flt(b, &p->dest.ssa, nir_imm_float(b, 1.0)));
   nir_jump(b, nir_jump_continue);
   nir_pop_if(b, nif);
   nir_def *w = nir_fadd(b, &p->dest.ssa, nir_imm_float(b, 1.0));
   nir_phi_instr_add_src(p, nir_if_last_then_block(nif), q);
   loop_phi_end(b, loop, p, nir_loop_last_block(loop), w);
   nir_pop_loop(b, loop);
   nir_store_var(b, t->out_var, &p->dest.ssa, 1);
   nir_validate_shader(b->shader, "last-continue loop input");
   return nif;
}

static void
if_scope(void)
{
   for (unsigned shape = 0; shape < 2; shape++) {
      for (unsigned core = 0; core < 2; core++) {
         struct nir_test t;
         upstream_begin(&t, shape ? "if-scope (last continue)" : "if-scope (loop terminator)");
         nir_if *nif = shape ? build_last_continue_loop(&t) : build_terminator_loop(&t);
         nir_block *after = nir_cf_node_as_block(nir_cf_node_next(&nif->cf_node));
         unsigned else_before = block_instr_count(nir_if_first_else_block(nif));
         unsigned after_before = block_instr_count(after);
         float before[EVAL_RUNS];
         eval_all(t.b->shader, NULL, before);

         bool progress = core ? core_21_3_9_opt_if(t.b->shader) : nir_opt_if(t.b->shader, 0);
         nir_validate_shader(t.b->shader, core ? "after 21.3.9 nir_opt_if" : "after chrome9_nir_opt_if");
         if (core) {
            /* 21.3.9 moves the else's work after the if (terminator) or the
             * work after the if into the else (last continue). */
            ASSERT_TRUE(progress);
         } else {
            ASSERT_FALSE(progress);
            ASSERT_TRUE(block_instr_count(nir_if_first_else_block(nif)) == else_before);
            ASSERT_TRUE(block_instr_count(nir_cf_node_as_block(nir_cf_node_next(&nif->cf_node))) ==
                        after_before);
         }
         check_same_results(t.b->shader, NULL, before, "if-scope");
         printf("  %s: %s pass %s\n", shape ? "last continue" : "loop terminator",
                core ? "21.3.9" : "libchrome9", progress ? "rewrote it" : "left it");
         test_end(&t);
      }
   }

   /* 26.2.2's scope is kept: if (c) {} else { work } is inverted
    * (opt_if_simplification, nir_opt_if.c:741 in 26.2.2). */
   struct nir_test t;
   upstream_begin(&t, "if-scope (simplification kept)");
   nir_builder *b = t.b;
   nir_def *x = nir_channel(b, t.in_def, 0);
   nir_if *nif = nir_push_if(b, nir_flt(b, x, nir_imm_float(b, 0.5)));
   nir_push_else(b, nif);
   nir_def *y = nir_fadd(b, x, nir_imm_float(b, 1.0));
   nir_pop_if(b, nif);
   nir_store_var(b, t.out_var, nir_if_phi(b, x, y), 1);
   float before[EVAL_RUNS];
   eval_all(b->shader, NULL, before);
   ASSERT_TRUE(nir_opt_if(b->shader, 0));
   nir_validate_shader(b->shader, "after chrome9_nir_opt_if");
   ASSERT_TRUE(block_instr_count(nir_if_first_then_block(nif)) == 2);
   ASSERT_TRUE(block_instr_count(nir_if_first_else_block(nif)) == 0);
   check_same_results(b->shader, NULL, before, "if-scope simplification");
   printf("  if simplification: libchrome9 pass inverted the empty then\n");
   test_end(&t);
}

/* Findings 4 and 9: nir_opt_peephole_select.  An if around an expensive
 * ALU operation is flattened only with expensive_alu_ok; one around a
 * texture fetch only by the flatten-all limit (26.2.2
 * nir_opt_peephole_select.c:59-100, 247-288). */
static nir_def *
build_select(struct nir_test *t, bool texture)
{
   nir_builder *b = t->b;
   nir_def *x = nir_channel(b, t->in_def, 0);
   nir_if *nif = nir_push_if(b, nir_flt(b, x, nir_imm_float(b, 1.0)));
   nir_def *v;
   if (texture) {
      nir_tex_instr *tex = nir_tex_instr_create(b->shader, 2);
      tex->op = nir_texop_txl;
      tex->sampler_dim = GLSL_SAMPLER_DIM_2D;
      tex->dest_type = nir_type_float32;
      tex->coord_components = 2;
      tex->src[0].src_type = nir_tex_src_coord;
      tex->src[0].src = nir_src_for_ssa(t->in_def);
      tex->src[1].src_type = nir_tex_src_lod;
      tex->src[1].src = nir_src_for_ssa(nir_imm_float(b, 0.0));
      nir_def_init(&tex->instr, &tex->dest.ssa, 4, 32);
      nir_builder_instr_insert(b, &tex->instr);
      v = nir_channel(b, &tex->dest.ssa, 0);
   } else {
      v = nir_frcp(b, x);
   }
   nir_pop_if(b, nif);
   nir_def *phi = nir_if_phi(b, v, x);
   nir_store_var(b, t->out_var, phi, 1);
   nir_validate_shader(b->shader, "select input");
   return phi;
}

static bool
has_if(nir_shader *shader)
{
   foreach_list_typed(nir_cf_node, node, node, &nir_shader_get_entrypoint(shader)->body) {
      if (node->type == nir_cf_node_if)
         return true;
   }
   return false;
}

static void
select_expensive_alu_tex(void)
{
   static const float texel[4] = { 0.75f, 0.5f, 0.25f, 1.0f };
   for (unsigned texture = 0; texture < 2; texture++) {
      for (unsigned allow = 0; allow < 2; allow++) {
         struct nir_test t;
         upstream_begin(&t, texture ? "select-texture" : "select-expensive_alu");
         build_select(&t, texture);
         float before[EVAL_RUNS];
         eval_all(t.b->shader, texel, before);
         nir_opt_peephole_select_options opts = {
            .limit = texture && allow ? ~0u : 8, .indirect_load_ok = false,
            .expensive_alu_ok = !texture && allow, .discard_ok = false,
         };
         bool progress = nir_opt_peephole_select(t.b->shader, &opts);
         nir_validate_shader(t.b->shader, "after nir_opt_peephole_select");
         ASSERT_TRUE(progress == !!allow);
         ASSERT_TRUE(has_if(t.b->shader) == !allow);
         check_same_results(t.b->shader, texel, before, "select");
         printf("  %s, %s: %s\n", texture ? "texture fetch" : "frcp",
                texture ? (allow ? "flatten-all limit" : "limit 8")
                        : (allow ? "expensive_alu_ok" : "not expensive_alu_ok"),
                progress ? "flattened to a bcsel" : "branch kept");
         test_end(&t);
      }
   }
}

/* Finding 9: with the flatten-all limit (the driver's chrome9_flatten), an
 * if holding a discard and a derivative stays a branch (26.2.2 refuses the
 * ddx intrinsics, which are not CAN_REORDER); the same if without the
 * derivative is flattened. */
static void
select_discard_fddx(void)
{
   for (unsigned derivative = 0; derivative < 2; derivative++) {
      struct nir_test t;
      test_begin(&t, derivative ? "select-discard_fddx" : "select-discard_fddx (no derivative)",
                 MESA_SHADER_FRAGMENT);
      nir_builder *b = t.b;
      nir_variable *in = nir_variable_create(b->shader, nir_var_shader_in, glsl_vec_type(2), "in");
      in->data.location = VARYING_SLOT_VAR0;
      nir_variable *out = nir_variable_create(b->shader, nir_var_shader_out, glsl_float_type(), "out");
      out->data.location = FRAG_RESULT_DATA0;
      nir_def *x = nir_channel(b, nir_load_var(b, in), 0);
      nir_if *nif = nir_push_if(b, nir_flt(b, x, nir_imm_float(b, 0.5)));
      nir_discard(b);
      nir_def *v = derivative ? nir_fddx(b, x) : nir_fadd(b, x, x);
      nir_pop_if(b, nif);
      nir_store_var(b, out, nir_if_phi(b, v, x), 1);
      nir_validate_shader(b->shader, "discard input");
      nir_opt_peephole_select_options opts = {
         .limit = ~0u, .indirect_load_ok = true, .expensive_alu_ok = true, .discard_ok = true,
      };
      bool progress = nir_opt_peephole_select(b->shader, &opts);
      nir_validate_shader(b->shader, "after nir_opt_peephole_select");
      ASSERT_TRUE(progress == !derivative);
      ASSERT_TRUE(has_if(b->shader) == !!derivative);
      printf("  discard %s: %s\n", derivative ? "and fddx" : "and fadd",
             progress ? "flattened" : "branch kept");
      test_end(&t);
   }
}

/* Finding 4: nir_lower_tex_shadow.  A new-style shadow fetch becomes a
 * plain fetch, a comparison of the reference with the texel's red channel
 * by the sampler's compare function, b2f32 and the swizzle (26.2.2
 * nir_lower_tex_shadow.c:76-150). */
static void
shadow_compare(void)
{
   static const struct {
      enum compare_func func;
      unsigned swizzle; /* swizzle_r: 0 the result, 5 one */
      float expect_low, expect_high; /* reference 0.25 and 0.75 against a texel red of 0.5 */
   } runs[] = {
      { COMPARE_FUNC_LESS, 0, 1.0f, 0.0f },
      { COMPARE_FUNC_GEQUAL, 0, 0.0f, 1.0f },
      { COMPARE_FUNC_LESS, 5, 1.0f, 1.0f },
   };
   for (unsigned r = 0; r < ARRAY_SIZE(runs); r++) {
      struct nir_test t;
      test_begin(&t, "shadow-compare", MESA_SHADER_FRAGMENT);
      nir_builder *b = t.b;
      nir_variable *in = nir_variable_create(b->shader, nir_var_shader_in, glsl_vec_type(2), "in");
      in->data.location = VARYING_SLOT_VAR0;
      nir_variable *out = nir_variable_create(b->shader, nir_var_shader_out, glsl_float_type(), "out");
      out->data.location = FRAG_RESULT_DATA0;
      nir_def *coord = nir_load_var(b, in);
      nir_tex_instr *tex = nir_tex_instr_create(b->shader, 2);
      tex->op = nir_texop_tex;
      tex->sampler_dim = GLSL_SAMPLER_DIM_2D;
      tex->dest_type = nir_type_float32;
      tex->is_shadow = true;
      tex->is_new_style_shadow = true;
      tex->coord_components = 2;
      tex->src[0].src_type = nir_tex_src_coord;
      tex->src[0].src = nir_src_for_ssa(coord);
      tex->src[1].src_type = nir_tex_src_comparator;
      tex->src[1].src = nir_src_for_ssa(nir_channel(b, coord, 0));
      nir_def_init(&tex->instr, &tex->dest.ssa, 1, 32);
      nir_builder_instr_insert(b, &tex->instr);
      nir_store_var(b, out, &tex->dest.ssa, 1);
      nir_validate_shader(b->shader, "shadow input");

      enum compare_func func = runs[r].func;
      nir_lower_tex_shadow_swizzle swizzle = { runs[r].swizzle, 1, 2, 3 };
      ASSERT_TRUE(nir_lower_tex_shadow(b->shader, 1, &func, &swizzle, false));
      nir_validate_shader(b->shader, "after nir_lower_tex_shadow");
      ASSERT_FALSE(tex->is_shadow);
      ASSERT_TRUE(nir_tex_instr_src_index(tex, nir_tex_src_comparator) < 0);
      ASSERT_TRUE(tex->dest.ssa.num_components == 4);
      static const float texel[4] = { 0.5f, 0.0f, 0.0f, 0.0f };
      const float low = eval_out(b->shader, 0.25f, texel), high = eval_out(b->shader, 0.75f, texel);
      ASSERT_TRUE(low == runs[r].expect_low && high == runs[r].expect_high);
      printf("  compare func %u, swizzle_r %u: reference 0.25 -> %g, 0.75 -> %g (texel red 0.5)\n",
             (unsigned)func, runs[r].swizzle, low, high);
      test_end(&t);
   }
}

/* Finding 7: nir_rematerialize_deref_in_use_blocks (26.2.2 nir_deref.c:
 * 782-848, restated in chrome9_nir26.c) places a copy of a deref in the
 * block of each use, and a phi source is used at the end of its
 * predecessor (26.2.2 nir.c:1654-1662 nir_src_get_block).  A deref in a loop
 * header read by the header phi through the back edge is copied into the
 * loop's last block; a deref in a branch read by the phi after the if
 * already is in its use block and is left alone. */
static unsigned
deref_count(nir_shader *shader)
{
   unsigned n = 0;
   nir_foreach_block(block, nir_shader_get_entrypoint(shader)) {
      nir_foreach_instr(instr, block)
         n += instr->type == nir_instr_type_deref;
   }
   return n;
}

static void
deref_phi_src(void)
{
   struct nir_test t;
   upstream_begin(&t, "deref-phi_src");
   nir_builder *b = t.b;
   nir_function_impl *impl = nir_shader_get_entrypoint(b->shader);
   nir_variable *va = nir_local_variable_create(impl, glsl_float_type(), "a");
   nir_variable *vb = nir_local_variable_create(impl, glsl_float_type(), "b");
   nir_def *x = nir_channel(b, t.in_def, 0);

   /* The back edge. */
   nir_deref_instr *d0 = nir_build_deref_var(b, va);
   nir_loop *loop = nir_push_loop(b);
   nir_phi_instr *p = loop_phi_begin(b, &d0->dest.ssa);
   nir_deref_instr *d1 = nir_build_deref_var(b, vb);
   push_break_if(b, nir_fge(b, x, nir_imm_float(b, 0.5)));
   loop_phi_end(b, loop, p, nir_loop_last_block(loop), &d1->dest.ssa);
   nir_pop_loop(b, loop);

   /* A branch. */
   nir_if *nif = nir_push_if(b, nir_flt(b, x, nir_imm_float(b, 0.5)));
   nir_deref_instr *d2 = nir_build_deref_var(b, vb);
   nir_push_else(b, nif);
   nir_deref_instr *d3 = nir_build_deref_var(b, va);
   nir_pop_if(b, nif);
   nir_def *merged = nir_if_phi(b, &d2->dest.ssa, &d3->dest.ssa);
   (void)merged;
   nir_store_var(b, t.out_var, x, 1);
   nir_validate_shader(b->shader, "deref-phi_src input");

   unsigned count = deref_count(b->shader);
   ASSERT_FALSE(nir_rematerialize_deref_in_use_blocks(d2));
   ASSERT_TRUE(deref_count(b->shader) == count);

   ASSERT_TRUE(nir_rematerialize_deref_in_use_blocks(d1));
   nir_validate_shader(b->shader, "after rematerializing the header deref");
   /* The copy replaces the header deref, which has no use left and is
    * removed (26.2.2 nir_deref.c:813-826 rematerialize_deref_src,
    * nir_deref_instr_remove_if_unused). */
   ASSERT_TRUE(deref_count(b->shader) == count);
   nir_phi_src *back = nir_phi_get_src_from_block(p, nir_loop_last_block(loop));
   ASSERT_TRUE(back->src.ssa != &d1->dest.ssa);
   ASSERT_TRUE(back->src.ssa->parent_instr->type == nir_instr_type_deref);
   ASSERT_TRUE(back->src.ssa->parent_instr->block == nir_loop_last_block(loop));
   printf("  back-edge use copied into the loop's last block; branch use left in place\n");
   test_end(&t);
}

/* Review r1 findings 8 and 15: two helpers mesa26.h restates, with the
 * input each finding names. No ported pass case reaches them with it.
 * Finding 13 (chrome9_alu_is_float over every source) has no case: no
 * 21.3.9 opcode has a non-float result and first source but a later float
 * source (nir_opcodes.py), so the first-source and every-source definitions
 * agree on the whole 21.3.9 table. */
static void
restated_helpers(void)
{
   struct nir_test t;
   upstream_begin(&t, "restated-helpers");
   nir_builder *b = t.b;

   /* Finding 15: a break in the body of nir_foreach_function_impl leaves
    * the walk, as 26.2.2's single for does; a function without an
    * implementation is skipped. */
   nir_function_create(b->shader, "declared");
   nir_function_impl_create(nir_function_create(b->shader, "second"));
   unsigned walked = 0, before_break = 0;
   nir_foreach_function_impl(impl, b->shader)
      walked++;
   nir_foreach_function_impl(impl, b->shader) {
      before_break++;
      break;
   }
   ASSERT_TRUE(walked == 2);
   ASSERT_TRUE(before_break == 1);

   /* Finding 8: an SSA source in order is trivial; a register source is
    * not, and is never read as SSA. The register stands in an 8-byte
    * block, so reading the source's union as a nir_ssa_def (num_components
    * past byte 8) is an AddressSanitizer report. */
   nir_def *x = nir_channel(b, t.in_def, 0);
   nir_alu_instr *add = nir_instr_as_alu(nir_fadd(b, x, x)->parent_instr);
   ASSERT_TRUE(nir_alu_has_trivial_src(add, 0));
   nir_alu_instr *reg_add = nir_alu_instr_create(b->shader, nir_op_fadd);
   nir_ssa_dest_init(&reg_add->instr, &reg_add->dest.dest, 1, 32, NULL);
   reg_add->dest.write_mask = 1;
   void *reg = calloc(1, 8);
   ASSERT_TRUE(reg != NULL);
   for (unsigned s = 0; s < 2; s++) {
      reg_add->src[s].src = (nir_src){ .is_ssa = false, .reg = { .reg = (nir_register *)reg } };
      reg_add->src[s].swizzle[0] = 0;
   }
   ASSERT_FALSE(nir_alu_has_trivial_src(reg_add, 0));
   free(reg);
   printf("  break leaves the impl walk after 1 of 2; register source not trivial, not read as SSA\n");
   test_end(&t);
}

/* Each case is either one function that builds, checks and ends its own
 * shaders (`whole`: Mesa 26.2.2's translated cases and the part 6 cases)
 * or a ciuki-* body run twice, through the ported pass and through 21.3.9's
 * (`ciuki`). */
static const struct {
   const char *name;
   void (*whole)(void);
   case_fn ciuki;
} cases[] = {
   { "upstream-load_const_trailing_component_only", upstream_load_const_trailing_component_only, NULL },
   { "upstream-alu_trailing_component_only", upstream_alu_trailing_component_only, NULL },
   { "upstream-simple", upstream_simple, NULL },
   { "upstream-vec8", upstream_vec8, NULL },
   { "upstream-phis_loop_simple", upstream_phis_loop_simple, NULL },
   { "upstream-phis_loop_swizzle", upstream_phis_loop_swizzle, NULL },
   { "upstream-phis_loop_phi_out", upstream_phis_loop_phi_out, NULL },
   { "ciuki-split_vector", NULL, ciuki_split_vector },
   { "ciuki-start_component", NULL, ciuki_start_component },
   { "ciuki-start_offset_ubo", NULL, ciuki_start_offset_ubo },
   { "ciuki-start_ubo_vec4", NULL, ciuki_start_ubo_vec4 },
   { "ciuki-start_offset_table", NULL, ciuki_start_offset_table },
   { "ciuki-intrinsic_use_keeps", NULL, ciuki_intrinsic_use_keeps },
   { "ciuki-sparse_tex", NULL, ciuki_sparse_tex },
   { "ciuki-sparse_image", NULL, ciuki_sparse_image },
   { "ciuki-undef", NULL, ciuki_undef },
   { "ciuki-store_kept", NULL, ciuki_store_kept },
   { "ciuki-driver_fixpoint", NULL, ciuki_driver_fixpoint },
   { "loop-register_chase", loop_register_chase, NULL },
   { "loop-peel_exit_phi", loop_peel_exit_phi, NULL },
   { "clone-do_while", clone_do_while, NULL },
   { "if-scope", if_scope, NULL },
   { "select-expensive_alu_tex", select_expensive_alu_tex, NULL },
   { "select-discard_fddx", select_discard_fddx, NULL },
   { "shadow-compare", shadow_compare, NULL },
   { "deref-phi_src", deref_phi_src, NULL },
   { "restated-helpers", restated_helpers, NULL },
};

int
main(int argc, char **argv)
{
   unsigned ran = 0;
   for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) {
      bool selected = argc < 2;
      for (int a = 1; a < argc; a++)
         selected |= !strcmp(argv[a], cases[i].name);
      if (!selected)
         continue;
      if (cases[i].whole)
         cases[i].whole();
      else
         run_case(cases[i].name, cases[i].ciuki);
      ran++;
   }
   if (!ran) {
      fprintf(stderr, "no such case\n");
      return 2;
   }
   printf("PASS chrome9 nir26: %u cases\n", ran);
   return 0;
}
