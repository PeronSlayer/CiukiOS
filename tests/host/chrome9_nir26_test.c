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

static const struct {
   const char *name;
   void (*upstream)(void);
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
      if (cases[i].upstream)
         cases[i].upstream();
      else
         run_case(cases[i].name, cases[i].ciuki);
      ran++;
   }
   if (!ran) {
      fprintf(stderr, "no such case\n");
      return 2;
   }
   printf("PASS chrome9 nir26 shrink_vectors: %u cases\n", ran);
   return 0;
}
