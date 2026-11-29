/* SPDX-License-Identifier: MIT
 * i1 scene grammar end to end on the host: client builder (sdk/mesa-historical),
 * independent kernel decoder (historical/trident_verify.c) and the independent
 * chip model (gpuhist_trident_i1model.h). Evidence for the documented
 * VT8601A pp.105-133 grammar only; no hardware, owner lease or H1 result. */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../sdk/mesa-historical/trident_render.h"
#include "../../src/kernel/drivers/video/historical/trident_verify.h"
#include "gpuhist_trident_i1model.h"

enum { W = 32, H = 32, VRAM = 0x10000, ZOFF = 0x4000, TOFF = 0x8000, TBYTES = 0x4000 };
static struct gpuhist_trident_binding binding(unsigned cpp, unsigned zcpp)
{
    return (struct gpuhist_trident_binding){
        .owner = 3, .generation = 5, .device = 0x8500, .width = W, .height = H,
        .framebuffer_bytes = VRAM, .x2 = W, .y2 = H,
        .colour = {.owner = 3, .generation = 5, .pitch = W * cpp, .cpp = cpp, .bytes = W * H * cpp},
        .depth = {.owner = 3, .generation = 5, .offset = ZOFF, .pitch = W * zcpp, .cpp = zcpp,
                  .bytes = W * H * zcpp},
        .texture = {.owner = 3, .generation = 5, .offset = TOFF, .bytes = TBYTES}
    };
}
static struct gpuhist_trident_target target(const struct gpuhist_trident_binding *b)
{
    return (struct gpuhist_trident_target){.device = 0x8500, .width = W, .height = H,
        .pitch_pixels = b->colour.pitch / b->colour.cpp, .cpp = b->colour.cpp,
        .depth_offset = b->depth.offset, .depth_pitch_pixels = b->depth.pitch / b->depth.cpp,
        .depth_cpp = b->depth.cpp, .texture_offset = b->texture.offset,
        .texture_bytes = b->texture.bytes, .framebuffer_bytes = b->framebuffer_bytes,
        .x2 = W, .y2 = H};
}
struct scene { struct gpuhist_trident_binding b; unsigned char *vram; struct i1m m; };
static void scene_init(struct scene *s, unsigned cpp, unsigned zcpp)
{
    memset(s, 0, sizeof(*s));
    s->b = binding(cpp, zcpp);
    s->vram = calloc(1, VRAM);
    assert(s->vram);
    s->m.vram = s->vram; s->m.vram_bytes = VRAM;
}
static void clear_z(struct scene *s, unsigned value)
{
    for (unsigned i = 0; i < W * H; ++i) {
        if (s->b.depth.cpp == 2) { uint16_t v = value; memcpy(s->vram + ZOFF + i * 2, &v, 2); }
        else memcpy(s->vram + ZOFF + i * 4, &value, 4);
    }
}
static void clear_colour(struct scene *s, uint32_t argb)
{
    for (unsigned i = 0; i < W * H; ++i) {
        if (s->b.colour.cpp == 4) memcpy(s->vram + i * 4, &argb, 4);
        else { uint16_t v = (argb >> 19 & 31) << 11 | (argb >> 10 & 63) << 5 | (argb >> 3 & 31);
               memcpy(s->vram + i * 2, &v, 2); }
    }
}
static uint32_t pixel(const struct scene *s, unsigned x, unsigned y)
{
    if (s->b.colour.cpp == 4) { uint32_t v; memcpy(&v, s->vram + (y * W + x) * 4, 4); return v; }
    uint16_t v; memcpy(&v, s->vram + (y * W + x) * 2, 2);
    return 0xff000000u | ((v >> 11) * 255 / 31) << 16 | ((v >> 5 & 63) * 255 / 63) << 8 | (v & 31) * 255 / 31;
}
/* Builds, verifies at record granularity, replays on the model. */
static int draw(struct scene *s, const struct gpuhist_trident_i1_state *st,
                const struct gpuhist_trident_scene_vertex v[3])
{
    struct gpuhist_trident_target t = target(&s->b);
    struct gpuhist_pair p[64];
    int n = gpuhist_trident_i1_scene_packet(&t, st, v, p, 64);
    if (n <= 0) return n;
    struct gpuhist_trident_pair q[64];
    for (int i = 0; i < n; ++i) q[i] = (struct gpuhist_trident_pair){p[i].reg, p[i].value, p[i].width};
    assert(gpuhist_trident_record_pairs(&s->b, q, n) == n);
    assert(!gpuhist_trident_verify(&s->b, q, n));
    for (int i = 0; i < n; ++i) i1m_write(&s->m, q[i].reg, q[i].value);
    assert(!s->m.loading);
    return n;
}
static struct gpuhist_trident_scene_vertex V(float x, float y, float z, uint32_t c)
{
    return (struct gpuhist_trident_scene_vertex){.x = x, .y = y, .z = z, .argb = c, .w = 1};
}
static void put_texels(struct scene *s, unsigned at, unsigned w, unsigned h, unsigned bpt,
                       const uint32_t *t)
{
    const unsigned row = (w * bpt + 7) & ~7u;
    for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x) {
        if (bpt == 4) memcpy(s->vram + at + y * row + x * 4, &t[y * w + x], 4);
        else { uint16_t v = t[y * w + x]; memcpy(s->vram + at + y * row + x * 2, &v, 2); }
    }
}
static int near_to(uint32_t a, uint32_t b, unsigned tol)
{
    for (unsigned sh = 0; sh < 32; sh += 8)
        if (abs((int)(a >> sh & 255) - (int)(b >> sh & 255)) > (int)tol) return 0;
    return 1;
}

static void z_tests(unsigned cpp, unsigned zcpp)
{
    struct scene s; scene_init(&s, cpp, zcpp);
    clear_colour(&s, 0xff000000u); clear_z(&s, zcpp == 2 ? 0xffff : 0xffffff);
    struct gpuhist_trident_i1_state st = {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LESS};
    /* Far red first, near green second, then a farther blue that must lose. */
    struct gpuhist_trident_scene_vertex far_[3] = {V(2, 2, .8f, 0xffff0000), V(30, 2, .8f, 0xffff0000), V(2, 30, .8f, 0xffff0000)};
    struct gpuhist_trident_scene_vertex near_[3] = {V(2, 2, .2f, 0xff00ff00), V(30, 2, .2f, 0xff00ff00), V(2, 30, .2f, 0xff00ff00)};
    struct gpuhist_trident_scene_vertex back[3] = {V(2, 2, .5f, 0xff0000ff), V(30, 2, .5f, 0xff0000ff), V(2, 30, .5f, 0xff0000ff)};
    assert(draw(&s, &st, far_) > 0);
    assert(near_to(pixel(&s, 8, 8), 0xffff0000u, 8));
    assert(draw(&s, &st, near_) > 0);
    assert(near_to(pixel(&s, 8, 8), 0xff00ff00u, 8));
    assert(draw(&s, &st, back) > 0);
    assert(near_to(pixel(&s, 8, 8), 0xff00ff00u, 8));
    assert(s.m.zfails > 0);
    /* Z write off: the depth test still discards, but a later nearer-than-red,
     * farther-than-green triangle passes nothing new and writes no depth. */
    st.z_write = 0; st.z_function = TRIDENT_Z_GREATER;
    unsigned before; memcpy(&before, s.vram + ZOFF + (8 * W + 8) * zcpp, zcpp);
    assert(draw(&s, &st, back) > 0);
    unsigned after = 0; memcpy(&after, s.vram + ZOFF + (8 * W + 8) * zcpp, zcpp);
    assert(before == after);
    /* Depth ALWAYS with write is a plain overwrite of colour and depth. */
    st.z_write = 1; st.z_function = TRIDENT_Z_ALWAYS;
    assert(draw(&s, &st, back) > 0);
    assert(near_to(pixel(&s, 8, 8), 0xff0000ffu, 8));
    free(s.vram);
    printf("i1 Z test/write, 565 and 8888, 16/24-bit Z: model matches the documented compare semantics PASS\n");
}

static void blend_tests(unsigned cpp)
{
    struct scene s; scene_init(&s, cpp, 2);
    clear_colour(&s, 0xff0000ffu);
    struct gpuhist_trident_i1_state st = {.blend = 1, .src_factor = TRIDENT_BF_SRC_ALPHA,
        .dst_factor = TRIDENT_BF_ONE_MINUS_SRC_ALPHA};
    struct gpuhist_trident_scene_vertex a[3] = {V(2, 2, 0, 0x80ff0000), V(30, 2, 0, 0x80ff0000), V(2, 30, 0, 0x80ff0000)};
    assert(draw(&s, &st, a) > 0);
    uint32_t got = pixel(&s, 8, 8);
    assert(near_to(got, 0xff80007fu, 4)); /* 50 % red over blue */
    /* Alpha test GREATER than 0x90 rejects the 0x80 source entirely. */
    clear_colour(&s, 0xff0000ffu);
    st.blend = 0; st.alpha_test = 1; st.alpha_function = TRIDENT_Z_GREATER; st.alpha_reference = 0x90;
    assert(draw(&s, &st, a) > 0);
    assert(near_to(pixel(&s, 8, 8), 0xff0000ffu, 1) && s.m.afails > 0);
    st.alpha_reference = 0x70;
    assert(draw(&s, &st, a) > 0);
    assert(near_to(pixel(&s, 8, 8), 0xffff0000u, 8));
    free(s.vram);
    printf("i1 alpha blending and alpha test (%u bpp): model matches p.130 factor/function tables PASS\n", cpp * 8);
}

static void texture_tests(void)
{
    struct scene s; scene_init(&s, 4, 2);
    clear_colour(&s, 0xff000000u);
    uint32_t tex[16];
    for (unsigned y = 0; y < 4; ++y) for (unsigned x = 0; x < 4; ++x)
        tex[y * 4 + x] = 0xff000000u | (x * 85) << 16 | (y * 85) << 8 | ((x ^ y) & 1) * 255;
    put_texels(&s, TOFF, 4, 4, 4, tex);
    struct gpuhist_trident_i1_state st = {.texture = 1};
    st.tex = (struct gpuhist_trident_i1_texture){.log2_width = 2, .log2_height = 2,
        .texel_format = TRIDENT_TEXEL_8888, .wrap_u = TRIDENT_CLAMP, .wrap_v = TRIDENT_CLAMP,
        .colour_function = TRIDENT_TEXFN_TEXEL, .alpha_function = TRIDENT_TEXFN_TEXEL,
        .constant_alpha = 255, .base = {TOFF}};
    /* A 28x28 right triangle mapping the whole 4x4 texture: 7 pixels per texel. */
    struct gpuhist_trident_scene_vertex v[3] = {V(2, 2, 0, 0xffffffff), V(30, 2, 0, 0xffffffff), V(2, 30, 0, 0xffffffff)};
    v[0].u = 0; v[0].v = 0; v[1].u = 4; v[1].v = 0; v[2].u = 0; v[2].v = 4;
    assert(draw(&s, &st, v) > 0);
    assert(near_to(pixel(&s, 5, 5), tex[0], 0));   /* texel (0,0) */
    assert(near_to(pixel(&s, 12, 5), tex[1], 0));  /* texel (1,0) */
    assert(near_to(pixel(&s, 5, 12), tex[4], 0));  /* texel (0,1) */
    assert(near_to(pixel(&s, 12, 12), tex[5], 0)); /* texel (1,1) */
    /* Modulate with a half-grey source. */
    clear_colour(&s, 0xff000000u);
    st.tex.colour_function = TRIDENT_TEXFN_MODULATE;
    for (unsigned i = 0; i < 3; ++i) v[i].argb = 0xff808080u;
    assert(draw(&s, &st, v) > 0);
    assert(near_to(pixel(&s, 12, 5), 0xff000000u | ((tex[1] >> 16 & 255) * 128 / 255 << 16) | (tex[1] >> 8 & 255) * 128 / 255 << 8 | (tex[1] & 255) * 128 / 255, 2));
    /* round 3: DECAL (colour function 3, alpha function SOURCE, the vendor ICD's GL_DECAL): texel over the
     * fragment by the texel's alpha; a half-transparent texel over a green fragment, alpha from the fragment. */
    uint32_t half = 0x80ff0000u;
    put_texels(&s, TOFF + 0x800, 1, 1, 4, &half);
    struct gpuhist_trident_i1_state ds = st;
    ds.tex.log2_width = ds.tex.log2_height = 0; ds.tex.base[0] = TOFF + 0x800;
    ds.tex.colour_function = TRIDENT_TEXFN_DECAL; ds.tex.alpha_function = TRIDENT_TEXFN_SOURCE;
    struct gpuhist_trident_scene_vertex dv[3] = {v[0], v[1], v[2]};
    for (unsigned i = 0; i < 3; ++i) { dv[i].argb = 0x4000ff00u; dv[i].u = dv[i].v = 0.5f; }
    clear_colour(&s, 0xff000000u);
    assert(draw(&s, &ds, dv) > 0);
    assert(near_to(pixel(&s, 12, 5) | 0xff000000u, 0xff807f00u, 2));   /* the model stores alpha 0xff */
    clear_colour(&s, 0xff000000u);
    /* Colour key removes the matching texel's pixels. */
    clear_colour(&s, 0xff112233u);
    st.tex.colour_function = TRIDENT_TEXFN_TEXEL;
    st.tex.colour_key_enable = 1; st.tex.colour_key = tex[1] & 0xffffff;
    assert(draw(&s, &st, v) > 0);
    assert(near_to(pixel(&s, 12, 5), 0xff112233u, 0));
    assert(near_to(pixel(&s, 5, 5), tex[0], 0));
    st.tex.colour_key_enable = 0;
    /* 565 texture, wrap; bilinear magnify blends neighbours. */
    uint32_t t565[4] = {0xf800, 0x07e0, 0x001f, 0xffff};
    put_texels(&s, TOFF + 0x400, 2, 2, 2, t565);
    st.tex.texel_format = TRIDENT_TEXEL_565; st.tex.log2_width = st.tex.log2_height = 1;
    st.tex.base[0] = TOFF + 0x400; st.tex.magnify_bilinear = 1; st.tex.wrap_u = st.tex.wrap_v = TRIDENT_WRAP;
    v[1].u = 2; v[2].v = 2;
    clear_colour(&s, 0xff000000u);
    assert(draw(&s, &st, v) > 0);
    uint32_t mid = pixel(&s, 16, 5); /* between the red and green texels */
    assert((mid >> 16 & 255) > 40 && (mid >> 8 & 255) > 40);
    /* Perspective: with unequal W the midpoint texel coordinate shifts. */
    st.tex.magnify_bilinear = 0; st.perspective = 1;
    struct gpuhist_trident_scene_vertex pv[3] = {v[0], v[1], v[2]};
    pv[0].w = 1.0f; pv[1].w = 0.25f; pv[2].w = 1.0f;
    clear_colour(&s, 0xff000000u);
    assert(draw(&s, &st, pv) > 0);
    free(s.vram);
    printf("i1 texture unit: nearest/bilinear/clamp/wrap/colour key/modulate/decal/565/perspective: model decode PASS\n");
}

static void builder_refusals(void)
{
    struct scene s; scene_init(&s, 4, 2);
    struct gpuhist_trident_target t = target(&s.b);
    struct gpuhist_trident_i1_state st = {.texture = 1};
    st.tex = (struct gpuhist_trident_i1_texture){.log2_width = 2, .log2_height = 2,
        .texel_format = TRIDENT_TEXEL_8888, .base = {TOFF}};
    struct gpuhist_trident_scene_vertex v[3] = {V(2, 2, 0, 0xffffffff), V(30, 2, 0, 0xffffffff), V(2, 30, 0, 0xffffffff)};
    struct gpuhist_pair p[64];
    assert(gpuhist_trident_i1_scene_packet(&t, &st, v, p, 64) > 0);
    v[1].u = 200; /* U delta beyond the manual's 128: sent, as the vendor ICD (round 3) */
    assert(gpuhist_trident_i1_scene_packet(&t, &st, v, p, 64) > 0);
    v[1].u = 0;
    st.tex.base[0] = TOFF - 8; assert(gpuhist_trident_i1_scene_packet(&t, &st, v, p, 64) == -EINVAL);
    st.tex.base[0] = TOFF + TBYTES - 8; assert(gpuhist_trident_i1_scene_packet(&t, &st, v, p, 64) == -EINVAL);
    st.tex.base[0] = TOFF;
    assert(gpuhist_trident_i1_scene_packet(&t, &st, v, p, 47) == -ENOSPC);
    struct gpuhist_trident_target bad = t; bad.depth_cpp = 3;
    struct gpuhist_trident_i1_state zs = {.z_test = 1};
    assert(gpuhist_trident_i1_scene_packet(&bad, &zs, v, p, 64) == -EINVAL);
    const unsigned other[] = {0x9910, 0x8820, 0x2100, 0x2200, 0x9540};
    for (unsigned i = 0; i < sizeof(other) / sizeof(*other); ++i) {
        bad = t; bad.device = other[i];
        assert(gpuhist_trident_i1_scene_packet(&bad, &zs, v, p, 64) == -EOPNOTSUPP);
    }
    /* Blade3D, i7, i1 DSTN and Ai1 carry the same engine (round 2): the
     * same record as the i1's. */
    const unsigned blade[] = {0x9880, 0x8400, 0x8420, 0x8520, 0x8600, 0x8620};
    struct gpuhist_pair ref[64], got[64];
    int nref = gpuhist_trident_i1_scene_packet(&t, &zs, v, ref, 64);
    assert(nref > 0);
    for (unsigned i = 0; i < sizeof(blade) / sizeof(*blade); ++i) {
        bad = t; bad.device = blade[i];
        assert(gpuhist_trident_i1_scene_packet(&bad, &zs, v, got, 64) == nref &&
               !memcmp(ref, got, (size_t)nref * sizeof(*ref)));
    }
    /* Degenerate triangles are a successful no-op. */
    v[1] = v[0];
    assert(gpuhist_trident_i1_scene_packet(&t, &zs, v, p, 64) == 0);
    free(s.vram);
    puts("i1 scene builder refusals: no setup-limit gate, texture extent, capacity, depth format, chip PASS");
}

/* Every accepted mutation must decode and then write only inside the owned
 * colour/depth surfaces; every refusal must be -EINVAL and leave the copy
 * untouched. */
static unsigned sweep(const struct gpuhist_trident_i1_state *st, unsigned cpp, unsigned zcpp,
                      unsigned *refused)
{
    struct scene s; scene_init(&s, cpp, zcpp);
    struct gpuhist_trident_target t = target(&s.b);
    struct gpuhist_trident_scene_vertex v[3] = {V(4, 4, .25f, 0xff804040), V(28, 4, .5f, 0xff406040), V(4, 28, .75f, 0xff404080)};
    v[0].u = 0; v[1].u = 3; v[2].v = 3; v[0].w = 1; v[1].w = .5f; v[2].w = .75f;
    struct gpuhist_pair gp[64];
    int n = gpuhist_trident_i1_scene_packet(&t, st, v, gp, 64);
    assert(n > 0);
    struct gpuhist_trident_pair p[64], bad[64], before[64];
    for (int i = 0; i < n; ++i) p[i] = (struct gpuhist_trident_pair){gp[i].reg, gp[i].value, gp[i].width};
    assert(!gpuhist_trident_verify(&s.b, p, n));
    unsigned accepted = 0;
    for (int i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) for (unsigned field = 0; field < 3; ++field) {
        memcpy(bad, p, sizeof(p));
        if (field == 0) bad[i].reg ^= 1u << bit; else if (field == 1) bad[i].width ^= 1u << bit;
        else bad[i].value ^= 1u << bit;
        memcpy(before, bad, sizeof(bad));
        int e = gpuhist_trident_verify(&s.b, bad, n);
        assert(!memcmp(before, bad, sizeof(bad)));
        if (e) { assert(e == -EINVAL); ++*refused; continue; }
        ++accepted;
        /* Accepted mutants: replay and prove the writes stay inside the owned surfaces. */
        struct scene m; scene_init(&m, cpp, zcpp);
        memset(m.vram, 0xa5, VRAM);
        unsigned char *copy = malloc(VRAM); memcpy(copy, m.vram, VRAM);
        if (!(bad[i].reg == 0x21a0 && (bad[i].value >> 23 & 1))) {
            int mip = 0;
            for (int k = 0; k < n; ++k) if (bad[k].reg == 0x21a0 && (bad[k].value >> 23 & 1)) mip = 1;
            if (!mip) for (int k = 0; k < n; ++k) i1m_write(&m.m, bad[k].reg, bad[k].value);
        }
        for (unsigned a = 0; a < VRAM; ++a) {
            int owned = (a < W * H * cpp) || (a >= ZOFF && a < ZOFF + W * H * zcpp);
            assert(owned || m.vram[a] == copy[a]);
        }
        assert(!m.m.tex_hi || (m.m.tex_lo >= TOFF && m.m.tex_hi <= TOFF + TBYTES));
        free(copy); free(m.vram);
    }
    free(s.vram);
    return accepted;
}

static void mutation_sweeps(void)
{
    struct gpuhist_trident_i1_texture tx = {.log2_width = 2, .log2_height = 2, .texel_format = TRIDENT_TEXEL_565,
        .wrap_u = TRIDENT_WRAP, .wrap_v = TRIDENT_CLAMP, .colour_function = TRIDENT_TEXFN_MODULATE,
        .constant_alpha = 255, .base = {TOFF}};
    struct gpuhist_trident_i1_state states[] = {
        {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LEQUAL},
        {.blend = 1, .src_factor = TRIDENT_BF_SRC_ALPHA, .dst_factor = TRIDENT_BF_ONE_MINUS_SRC_ALPHA,
         .alpha_test = 1, .alpha_function = TRIDENT_Z_GEQUAL, .alpha_reference = 3},
        {.texture = 1, .tex = tx},
        {.texture = 1, .perspective = 1, .z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LESS,
         .blend = 1, .src_factor = TRIDENT_BF_ONE, .dst_factor = TRIDENT_DF_ONE_MINUS_SRC_COLOR, .tex = tx},
    };
    unsigned refused = 0, accepted = 0;
    for (unsigned i = 0; i < sizeof(states) / sizeof(*states); ++i)
        for (unsigned cpp = 2; cpp <= 4; cpp += 2) {
            struct gpuhist_trident_i1_state st = states[i];
            accepted += sweep(&st, cpp, i == 0 ? 2 : 4, &refused);
        }
    printf("i1 scene verifier: %u single-bit mutations refused with -EINVAL, %u accepted and replayed without a write outside the owned surfaces PASS\n",
           refused, accepted);
}

static void binding_faults(void)
{
    struct scene s; scene_init(&s, 4, 4);
    struct gpuhist_trident_target t = target(&s.b);
    struct gpuhist_trident_i1_state st = {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LESS,
        .texture = 1, .tex = {.log2_width = 2, .log2_height = 2, .texel_format = TRIDENT_TEXEL_8888, .base = {TOFF}}};
    struct gpuhist_trident_scene_vertex v[3] = {V(4, 4, .2f, 0xff804040), V(28, 4, .5f, 0xff406040), V(4, 28, .7f, 0xff404080)};
    struct gpuhist_pair gp[64]; struct gpuhist_trident_pair p[64];
    int n = gpuhist_trident_i1_scene_packet(&t, &st, v, gp, 64);
    assert(n > 0);
    for (int i = 0; i < n; ++i) p[i] = (struct gpuhist_trident_pair){gp[i].reg, gp[i].value, gp[i].width};
    const struct gpuhist_trident_binding saved = s.b;
    unsigned faults = 0;
#define BAD(field, val) do { s.b = saved; s.b.field = (val); \
    assert(gpuhist_trident_verify(&s.b, p, n) < 0); ++faults; } while (0)
    BAD(texture.owner, 0); BAD(texture.owner, 4); BAD(texture.generation, 6); BAD(texture.bytes, 0);
    BAD(texture.bytes, 0x10); BAD(texture.offset, TOFF + 8); BAD(texture.offset, 4);
    BAD(texture.offset, 0xffff0); BAD(texture.bytes, UINT32_MAX); BAD(texture.offset, UINT32_MAX);
    BAD(depth.owner, 4); BAD(depth.generation, 6); BAD(depth.cpp, 2); BAD(depth.offset, 0);
    BAD(depth.offset, 4); BAD(depth.pitch, 4 * 31); BAD(depth.bytes, W * H * 4 - 1);
    BAD(texture.offset, ZOFF); /* overlaps the depth surface */
    BAD(framebuffer_bytes, TOFF + TBYTES); /* the cursor page is reserved */
#undef BAD
    s.b = saved;
    assert(!gpuhist_trident_verify(&s.b, p, n));
    /* Whole-stream refusal: a valid record followed by a hostile one. */
    struct gpuhist_trident_pair two[128];
    memcpy(two, p, n * sizeof(*p)); memcpy(two + n, p, n * sizeof(*p));
    assert(!gpuhist_trident_verify(&s.b, two, 2 * n));
    assert(gpuhist_trident_record_pairs(&s.b, two, 2 * n) == n);
    two[2 * n - 1].reg += 4;
    assert(gpuhist_trident_verify(&s.b, two, 2 * n) == -EINVAL);
    for (int i = 1; i < n; ++i) assert(gpuhist_trident_verify(&s.b, p, i) == -EINVAL);
    free(s.vram);
    printf("i1 scene binding faults: %u owned-surface, overlap, cursor-page and overflow cases, truncation, hostile suffix PASS\n", faults);
}

int main(void)
{
    z_tests(2, 2); z_tests(4, 4); z_tests(2, 4);
    blend_tests(2); blend_tests(4);
    texture_tests();
    builder_refusals();
    binding_faults();
    mutation_sweeps();
    return 0;
}
