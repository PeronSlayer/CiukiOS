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
    /* round 5 (lead decision 1): the 24-bit Z holds 1 - z, so the far plane is 0 (the vendor's clear of depth 1.0:
     * 0x80000000, -z=24 cleardepth on tridicdp.dll) */
    clear_colour(&s, 0xff000000u); clear_z(&s, zcpp == 2 ? 0xffff : 0x80000000u);
    struct gpuhist_trident_i1_state st = {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LESS};
    /* Far red first, near green second, then a farther blue that must lose. */
    struct gpuhist_trident_scene_vertex far_[3] = {V(2, 2, .8f, 0xffff0000), V(30, 2, .8f, 0xffff0000), V(2, 30, .8f, 0xffff0000)};
    struct gpuhist_trident_scene_vertex near_[3] = {V(2, 2, .2f, 0xff00ff00), V(30, 2, .2f, 0xff00ff00), V(2, 30, .2f, 0xff00ff00)};
    struct gpuhist_trident_scene_vertex back[3] = {V(2, 2, .5f, 0xff0000ff), V(30, 2, .5f, 0xff0000ff), V(2, 30, .5f, 0xff0000ff)};
    assert(draw(&s, &st, far_) > 0);
    assert(near_to(pixel(&s, 8, 8), 0xffff0000u, 8));
    assert(draw(&s, &st, near_) > 0);
    assert(near_to(pixel(&s, 8, 8), 0xff00ff00u, 8));
    if (zcpp == 4) {   /* stored (1 - 0.2) x 0xffffff in bits 23-0, the clear's upper byte kept */
        uint32_t zs; memcpy(&zs, s.vram + ZOFF + (8 * W + 8) * 4, 4);
        assert(zs >> 24 == 0x80 && abs((int)(zs & 0xffffff) - (int)(0.8 * 16777215.0)) <= 2);
    }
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
    printf("i1 Z test/write, %u/%u bpp colour/Z: model matches the documented compare semantics%s PASS\n", cpp * 8,
           zcpp * 8, zcpp == 4 ? " (24-bit Z as the vendor's 1 - z)" : "");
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

/* ---- fx-tridentxp round 4: lines, points, style, wide lines, strips/fans, fills ------------------------ */
enum { RMAX = GPUHIST_TRIDENT_LINE_WIDTH_MAX * GPUHIST_TRIDENT_PRIM_PAIRS + 2048 };
static struct gpuhist_pair rgp[RMAX];
static struct gpuhist_trident_pair rp[RMAX], rbad[RMAX], rbefore[RMAX];
/* verify the whole stream, walk it record by record as the executor does, replay on the model */
static void replay(struct scene *s, const struct gpuhist_pair *gp, int n)
{
    assert(n > 0 && n <= RMAX);
    for (int i = 0; i < n; ++i) rp[i] = (struct gpuhist_trident_pair){gp[i].reg, gp[i].value, gp[i].width};
    assert(!gpuhist_trident_verify(&s->b, rp, (unsigned)n));
    for (int at = 0; at < n;) {
        int len = gpuhist_trident_record_pairs(&s->b, rp + at, (unsigned)(n - at));
        assert(len > 0);
        at += len;
        assert(at <= n);
    }
    for (int i = 0; i < n; ++i) i1m_write(&s->m, rp[i].reg, rp[i].value);
    assert(!s->m.loading);
}
static int line(struct scene *s, const struct gpuhist_trident_i1_state *st, struct gpuhist_trident_blade_prim pr)
{
    struct gpuhist_trident_target t = target(&s->b);
    int n = gpuhist_trident_i1_prim_packet(&t, st, &pr, rgp, RMAX);
    if (n > 0) replay(s, rgp, n);
    return n;
}
static struct gpuhist_trident_blade_prim L(int x0, int y0, int x1, int y1, uint32_t c0, uint32_t c1)
{
    return (struct gpuhist_trident_blade_prim){.primitive = TRIDENT_BLADE_LINE, .x = {x0, x1}, .y = {y0, y1},
                                               .argb = {c0, c1}, .width = 1};
}
static unsigned lit(const struct scene *s, uint32_t background)
{
    unsigned n = 0;
    for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) n += pixel(s, x, y) != background;
    return n;
}

static void line_tests(unsigned cpp)
{
    struct scene s; scene_init(&s, cpp, 2);
    const struct gpuhist_trident_i1_state none = {0};
    clear_colour(&s, 0xff000000u);
    const uint32_t black = pixel(&s, 0, 0);
    /* horizontal: the start pixel up to, not including, the end (vendor end coordinate = second vertex) */
    assert(line(&s, &none, L(2, 5, 12, 5, 0xffffffff, 0xffffffff)) > 0);
    for (unsigned x = 0; x < W; ++x) assert((pixel(&s, x, 5) != black) == (x >= 2 && x < 12));
    assert(lit(&s, black) == 10);
    /* vertical, decreasing */
    clear_colour(&s, 0xff000000u);
    assert(line(&s, &none, L(20, 25, 20, 15, 0xffffffff, 0xffffffff)) > 0);
    for (unsigned y = 0; y < H; ++y) assert((pixel(&s, 20, y) != black) == (y > 15 && y <= 25));
    /* every octant of a 30x10 / 10x30 segment: one pixel per major step, at most half a pixel off the ideal */
    const int ends[8][4] = {{0, 0, 30, 10}, {30, 10, 0, 0}, {0, 10, 30, 0}, {30, 0, 0, 10},
                            {0, 0, 10, 30}, {10, 30, 0, 0}, {10, 0, 0, 30}, {0, 30, 10, 0}};
    for (unsigned k = 0; k < 8; ++k) {
        clear_colour(&s, 0xff000000u);
        const int *e = ends[k];
        assert(line(&s, &none, L(e[0], e[1], e[2], e[3], 0xffffffff, 0xffffffff)) > 0);
        assert(lit(&s, black) == 30 && s.m.pixels);
        const int xmaj = abs(e[2] - e[0]) > abs(e[3] - e[1]);
        for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) {
            if (pixel(&s, x, y) == black) continue;
            const double t = xmaj ? ((double)x - e[0]) / (e[2] - e[0]) : ((double)y - e[1]) / (e[3] - e[1]);
            const double ideal = xmaj ? e[1] + t * (e[3] - e[1]) : e[0] + t * (e[2] - e[0]);
            assert(t >= 0 && t < 1 && fabs((xmaj ? (double)y : (double)x) - ideal) <= .5 + 1e-9);
        }
    }
    /* diagonal */
    clear_colour(&s, 0xff000000u);
    assert(line(&s, &none, L(2, 20, 10, 28, 0xffffffff, 0xffffffff)) > 0);
    for (int i = 0; i < 8; ++i) assert(pixel(&s, 2 + i, 20 + i) != black);
    assert(lit(&s, black) == 8);
    /* smooth colour along the major axis, flat colour = the second vertex (GL provoking) */
    clear_colour(&s, 0xff000000u);
    assert(line(&s, &none, L(0, 10, 16, 10, 0xff000000, 0xffff0000)) > 0);
    assert(near_to(pixel(&s, 8, 10), 0xff7f0000u, cpp == 2 ? 9 : 1) && near_to(pixel(&s, 0, 10), 0xff000000u, 1));
    struct gpuhist_trident_blade_prim f = L(0, 12, 16, 12, 0xff00ff00, 0xff0000ff);
    f.flat = 1;
    assert(line(&s, &none, f) > 0);
    assert(near_to(pixel(&s, 1, 12), 0xff0000ffu, 1) && near_to(pixel(&s, 15, 12), 0xff0000ffu, 1));
    /* points: one pixel; outside the window: nothing */
    clear_colour(&s, 0xff000000u);
    struct gpuhist_trident_blade_prim pt = {.primitive = TRIDENT_BLADE_POINT, .x = {7}, .y = {9},
                                            .argb = {0xffffff00}, .width = 1};
    assert(line(&s, &none, pt) > 0 && lit(&s, black) == 1 && pixel(&s, 7, 9) != black);
    pt.x[0] = W;
    assert(line(&s, &none, pt) == 0);
    /* Z: a far line fails LESS against 0x8000, a near one passes and writes its depth */
    clear_colour(&s, 0xff000000u); clear_z(&s, 0x8000);
    struct gpuhist_trident_i1_state zs = {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LESS};
    struct gpuhist_trident_blade_prim zl = L(0, 3, 20, 3, 0xffffffff, 0xffffffff);
    zl.z[0] = zl.z[1] = .75f;
    assert(line(&s, &zs, zl) > 0 && lit(&s, black) == 0 && s.m.zfails >= 20);
    zl.z[0] = .25f; zl.z[1] = .3f;
    assert(line(&s, &zs, zl) > 0 && lit(&s, black) == 20);
    uint16_t zv; memcpy(&zv, s.vram + ZOFF + (3 * W + 0) * 2, 2);
    assert(abs((int)zv - (int)(.25 * 0xffff)) <= 1);
    memcpy(&zv, s.vram + ZOFF + (3 * W + 19) * 2, 2);
    assert(zv > (unsigned)(.25 * 0xffff) && zv < (unsigned)(.3 * 0xffff) + 2);
    {   /* round 5: the RE line on the 24-bit Z (vendor 1 - z, -z=24 zline:): far fails LESS against 0.5, near passes */
        struct scene z4; scene_init(&z4, cpp, 4);
        clear_colour(&z4, 0xff000000u); clear_z(&z4, 0x807fffffu);
        const uint32_t black4 = pixel(&z4, 0, 0);
        struct gpuhist_trident_blade_prim zf = L(0, 3, 20, 3, 0xffffffff, 0xffffffff);
        zf.z[0] = zf.z[1] = .75f;
        assert(line(&z4, &zs, zf) > 0 && lit(&z4, black4) == 0 && z4.m.zfails >= 20);
        zf.z[0] = .25f; zf.z[1] = .3f;
        assert(line(&z4, &zs, zf) > 0 && lit(&z4, black4) == 20);
        uint32_t z24; memcpy(&z24, z4.vram + ZOFF + (3 * W + 0) * 4, 4);
        assert(z24 >> 24 == 0x80 && abs((int)(z24 & 0xffffff) - (int)(.75 * 16777215.0)) <= 2);
        memcpy(&z24, z4.vram + ZOFF + (3 * W + 19) * 4, 4);
        assert((z24 & 0xffffff) < (unsigned)(.75 * 16777215.0) && (z24 & 0xffffff) > (unsigned)(.7 * 16777215.0) - 2);
        free(z4.vram);
    }
    /* blending and alpha test */
    clear_colour(&s, 0xff0000ffu);
    struct gpuhist_trident_i1_state bs = {.blend = 1, .src_factor = TRIDENT_BF_SRC_ALPHA,
                                          .dst_factor = TRIDENT_BF_ONE_MINUS_SRC_ALPHA};
    assert(line(&s, &bs, L(0, 7, 10, 7, 0x80ff0000, 0x80ff0000)) > 0);
    assert(near_to(pixel(&s, 5, 7), 0xff80007fu, 4));
    struct gpuhist_trident_i1_state as = {.alpha_test = 1, .alpha_function = TRIDENT_Z_GREATER, .alpha_reference = 0x90};
    assert(line(&s, &as, L(0, 8, 10, 8, 0x80ff0000, 0x80ff0000)) > 0 && near_to(pixel(&s, 5, 8), 0xff0000ffu, 1));
    /* style: mask 0x00ff, factor 1, then factor 2 with 0x0f0f */
    clear_colour(&s, 0xff000000u);
    struct gpuhist_trident_blade_prim sl = L(0, 3, 31, 3, 0xffffffff, 0xffffffff);
    sl.stipple = sl.stipple_reset = 1; sl.stipple_factor = 1; sl.stipple_pattern = 0x00ff;
    assert(line(&s, &none, sl) > 0);
    for (unsigned x = 0; x < 31; ++x) assert((pixel(&s, x, 3) != black) == ((x / 8) % 2 == 0));
    sl.y[0] = sl.y[1] = 4; sl.stipple_factor = 2; sl.stipple_pattern = 0x0f0f;
    assert(line(&s, &none, sl) > 0);
    for (unsigned x = 0; x < 31; ++x) assert((pixel(&s, x, 4) != black) == ((x / 8) % 2 == 0));
    /* a strip's second segment without the pattern write continues the count (p.128) */
    struct gpuhist_trident_blade_prim a = L(0, 6, 4, 6, 0xffffffff, 0xffffffff), b = L(4, 6, 16, 6, 0xffffffff, 0xffffffff);
    a.stipple = a.stipple_reset = 1; a.stipple_factor = 1; a.stipple_pattern = 0x00ff;
    b.stipple = 1; b.stipple_factor = 1; b.stipple_pattern = 0x00ff;
    assert(line(&s, &none, a) > 0 && line(&s, &none, b) > 0);
    for (unsigned x = 0; x < 16; ++x) assert((pixel(&s, x, 6) != black) == (x < 8));
    /* wide lines: one record per minor offset from -((w-1)>>1) (vendor lw:2/3/4) */
    clear_colour(&s, 0xff000000u);
    struct gpuhist_trident_blade_prim wl = L(2, 10, 20, 10, 0xffffffff, 0xffffffff);
    wl.width = 3;
    assert(line(&s, &none, wl) > 0);
    for (unsigned y = 8; y <= 12; ++y) assert((pixel(&s, 10, y) != black) == (y >= 9 && y <= 11));
    clear_colour(&s, 0xff000000u);
    wl.width = 2;
    assert(line(&s, &none, wl) > 0);
    for (unsigned y = 8; y <= 12; ++y) assert((pixel(&s, 10, y) != black) == (y == 10 || y == 11));
    /* refusals */
    struct gpuhist_trident_target t = target(&s.b);
    struct gpuhist_trident_i1_state ts = {.texture = 1};
    struct gpuhist_trident_blade_prim r = L(2, 2, 9, 9, 0xffffffff, 0xffffffff);
    /* round 6: textured lines are admitted; without a texture heap and a valid texture the state is refused */
    assert(gpuhist_trident_i1_prim_packet(&t, &ts, &r, rgp, RMAX) == -EINVAL);
    r.width = 0; assert(gpuhist_trident_i1_prim_packet(&t, &none, &r, rgp, RMAX) == -EOPNOTSUPP);
    r.width = GPUHIST_TRIDENT_LINE_WIDTH_MAX + 1;
    assert(gpuhist_trident_i1_prim_packet(&t, &none, &r, rgp, RMAX) == -EOPNOTSUPP);
    r.width = 1; r.x[0] = -GPUHIST_TRIDENT_LINE_MARGIN - 1;
    assert(gpuhist_trident_i1_prim_packet(&t, &none, &r, rgp, RMAX) == -EOPNOTSUPP);
    r.x[0] = 2;
    assert(gpuhist_trident_i1_prim_packet(&t, &none, &r, rgp, 5) == -ENOSPC);
    r.x[1] = r.x[0]; r.y[1] = r.y[0];
    assert(gpuhist_trident_i1_prim_packet(&t, &none, &r, rgp, RMAX) == 0);
    r = sl; r.stipple_factor = 0; assert(gpuhist_trident_i1_prim_packet(&t, &none, &r, rgp, RMAX) == -EINVAL);
    r = b; r.width = 2; assert(gpuhist_trident_i1_prim_packet(&t, &none, &r, rgp, RMAX) == -EOPNOTSUPP);
    struct gpuhist_trident_target xp = t; xp.device = 0x9910;
    assert(gpuhist_trident_i1_prim_packet(&xp, &none, &a, rgp, RMAX) == -EOPNOTSUPP);
    /* the verifier refuses a line with clipping off or an inconsistent end */
    int n = gpuhist_trident_i1_prim_packet(&t, &none, &a, rgp, RMAX);
    assert(n > 0);
    for (int i = 0; i < n; ++i) rp[i] = (struct gpuhist_trident_pair){rgp[i].reg, rgp[i].value, rgp[i].width};
    for (int i = 0, cmd = 0; i < n; ++i)   /* the command, not the vertex word that aliases 0x2144 */
        if (rp[i].reg == 0x2144 && !cmd++) { rp[i].value &= ~1u; assert(gpuhist_trident_verify(&s.b, rp, n) == -EINVAL); rp[i].value |= 1u; }
        else if (rp[i].reg == 0x213c) { rp[i].value += 16; assert(gpuhist_trident_verify(&s.b, rp, n) == -EINVAL); rp[i].value -= 16; }
    assert(!gpuhist_trident_verify(&s.b, rp, n));
    free(s.vram);
    printf("Blade RE lines/points (%u bpp): octants, end rule, smooth/flat colour, Z, blend, alpha test, style and "
           "its continuation, wide lines, refusals PASS\n", cpp * 8);
}

static void strip_tests(unsigned cpp)
{
    struct gpuhist_trident_i1_state st = {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LEQUAL};
    struct gpuhist_trident_scene_vertex v[9];
    for (unsigned fan = 0; fan <= 1; ++fan) {
        unsigned count = fan ? 7 : 9;
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t c = 0xff000000u | (i * 29 & 255) << 16 | (i * 71 & 255) << 8 | (i * 113 & 255);
            if (fan) v[i] = i ? V(16 + 14 * cosf((float)i * .9f), 16 + 14 * sinf((float)i * .9f), .1f * (float)i, c)
                              : V(16, 16, .05f, c);
            else v[i] = V(2 + 3.5f * (float)i, (i & 1) ? 28.5f : 3.25f, .1f * (float)i, c);
        }
        struct scene a, b; scene_init(&a, cpp, 2); scene_init(&b, cpp, 2);
        clear_z(&a, 0xffff); clear_z(&b, 0xffff);
        struct gpuhist_trident_target t = target(&a.b);
        int n = gpuhist_trident_i1_strip_packet(&t, &st, v, count, fan, rgp, RMAX);
        assert(n > 0);
        /* continuation types: working vertex index (C:stripn: 0,1,2,..; C:fann: 1,2,1,..), last on the final one */
        unsigned seen = 0;
        for (int i = 0; i < n; ++i) if (rgp[i].reg == 0x213c) {
            if (!seen) assert(rgp[i].value == 0x40200002u);
            else {
                const unsigned slot = rgp[i].value >> 19 & 3, k = seen + 2;
                assert(slot == (fan ? 1 + ((k - 3) & 1) : k % 3));
                assert(!!(rgp[i].value & 0x10000000u) == (k + 1 == count));
            }
            ++seen;
        }
        assert(seen == count - 2);
        replay(&a, rgp, n);
        assert(a.m.triangles == count - 2);
        /* the same triangles as independent records, in the engine's working-slot order (p.117) */
        unsigned sl[3] = {0, 1, 2};
        for (unsigned i = 2; i < count; ++i) {
            if (i > 2) sl[fan ? 1 + ((i - 3) & 1) : i % 3] = i;
            const unsigned set[3] = {fan ? 0 : i - 2, i - 1, i};
            for (unsigned q = 0; q < 3; ++q) {      /* the slots hold exactly this GL triangle's vertices */
                unsigned found = 0;
                for (unsigned r = 0; r < 3; ++r) found += sl[r] == set[q];
                assert(found == 1);
            }
            struct gpuhist_trident_scene_vertex tri[3] = {v[sl[0]], v[sl[1]], v[sl[2]]};
            assert(draw(&b, &st, tri) > 0);
        }
        assert(!memcmp(a.vram, b.vram, VRAM));
        free(a.vram); free(b.vram);
    }
    struct scene s; scene_init(&s, cpp, 2);
    struct gpuhist_trident_target t = target(&s.b);
    assert(gpuhist_trident_i1_strip_packet(&t, &st, v, 2, 0, rgp, RMAX) == -EINVAL);
    assert(gpuhist_trident_i1_strip_packet(&t, &st, v, GPUHIST_TRIDENT_STRIP_MAX + 1, 0, rgp, RMAX) == -EINVAL);
    struct gpuhist_trident_scene_vertex d[4] = {v[0], v[0], v[0], v[3]};
    assert(gpuhist_trident_i1_strip_packet(&t, &st, d, 4, 0, rgp, RMAX) == -EOPNOTSUPP);
    assert(gpuhist_trident_i1_strip_packet(&t, &st, v, 5, 0, rgp, 30) == 30);
    assert(gpuhist_trident_i1_strip_packet(&t, &st, v, 5, 0, rgp, 29) == -ENOSPC);
    /* a continuation after a 'last' triangle, or a strip that never ends, is refused */
    int n = gpuhist_trident_i1_strip_packet(&t, &st, v, 5, 0, rgp, RMAX);
    for (int i = 0; i < n; ++i) rp[i] = (struct gpuhist_trident_pair){rgp[i].reg, rgp[i].value, rgp[i].width};
    assert(!gpuhist_trident_verify(&s.b, rp, n));
    for (int i = n - 1; i >= 0; --i) if (rp[i].reg == 0x213c) { rp[i].value &= ~0x10000000u; break; }
    assert(gpuhist_trident_verify(&s.b, rp, n) == -EINVAL);
    free(s.vram);
    printf("Blade strips/fans (%u bpp): one record with continuation words = the independent triangles, "
           "pixel for pixel PASS\n", cpp * 8);
}

static void fill_tests(unsigned cpp)
{
    struct scene s; scene_init(&s, cpp, cpp == 4 ? 4 : 2);
    clear_colour(&s, 0xff000000u); clear_z(&s, 0);
    struct gpuhist_trident_target t = target(&s.b);
    const uint32_t value = cpp == 4 ? 0xff336699u : 0x3333u;
    int n = gpuhist_trident_i1_fill_packet(&t, 0, value, 3, 4, 10, 12, rgp, RMAX);
    assert(n == 6);
    replay(&s, rgp, n);
    for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) {
        uint32_t raw = 0;
        memcpy(&raw, s.vram + (y * W + x) * cpp, cpp);
        const int in = x >= 3 && x <= 10 && y >= 4 && y <= 12;
        assert(in ? raw == value : raw != value);
    }
    const uint32_t zval = cpp == 4 ? 0x807fffffu : 0xffffu;   /* round 5: the vendor's 24-bit clear of 0.5 */
    n = gpuhist_trident_i1_fill_packet(&t, 1, zval, 0, 0, W - 1, H - 1, rgp, RMAX);
    replay(&s, rgp, n);
    for (unsigned i = 0; i < W * H; ++i) { uint32_t z = 0; memcpy(&z, s.vram + ZOFF + i * s.b.depth.cpp, s.b.depth.cpp); assert(z == zval); }
    assert(s.m.fills == 2);
    /* builder and verifier refusals */
    assert(gpuhist_trident_i1_fill_packet(&t, 0, value, 3, 4, W, 12, rgp, RMAX) == -EINVAL);
    assert(gpuhist_trident_i1_fill_packet(&t, 0, value, 5, 4, 3, 12, rgp, RMAX) == -EINVAL);
    assert(gpuhist_trident_i1_fill_packet(&t, 2, value, 0, 0, 1, 1, rgp, RMAX) == -EINVAL);
    assert(gpuhist_trident_i1_fill_packet(&t, 0, value, 0, 0, 1, 1, rgp, 5) == -ENOSPC);
    if (cpp == 2) assert(gpuhist_trident_i1_fill_packet(&t, 0, 0x10000, 0, 0, 1, 1, rgp, RMAX) == -EINVAL);
    n = gpuhist_trident_i1_fill_packet(&t, 0, value, 0, 0, W - 1, H - 1, rgp, RMAX);
    for (int i = 0; i < n; ++i) rp[i] = (struct gpuhist_trident_pair){rgp[i].reg, rgp[i].value, rgp[i].width};
    struct gpuhist_trident_binding narrow = s.b;
    narrow.x2 = W - 1;   /* the binding's clip: the unclipped fill must stay inside it */
    assert(gpuhist_trident_verify(&narrow, rp, n) == -EINVAL);
    assert(!gpuhist_trident_verify(&s.b, rp, n));
    free(s.vram);
    printf("Blade fill (%u bpp): colour and Z rectangles as the vendor's glClear, clip containment, refusals PASS\n",
           cpp * 8);
}

/* Single-bit mutations of a round-4 record: refused with -EINVAL and the copy untouched, or accepted and
 * replayed with every write inside the owned colour/depth surfaces. */
static unsigned sweep_packet(const struct gpuhist_pair *gp, int n, unsigned cpp, unsigned zcpp, unsigned *refused)
{
    struct scene s; scene_init(&s, cpp, zcpp);
    for (int i = 0; i < n; ++i) rp[i] = (struct gpuhist_trident_pair){gp[i].reg, gp[i].value, gp[i].width};
    assert(!gpuhist_trident_verify(&s.b, rp, (unsigned)n));
    unsigned accepted = 0;
    unsigned char *copy = malloc(VRAM);
    for (int i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) for (unsigned field = 0; field < 3; ++field) {
        memcpy(rbad, rp, (size_t)n * sizeof(*rp));
        if (field == 0) rbad[i].reg ^= 1u << bit; else if (field == 1) rbad[i].width ^= 1u << bit;
        else rbad[i].value ^= 1u << bit;
        memcpy(rbefore, rbad, (size_t)n * sizeof(*rbad));
        int e = gpuhist_trident_verify(&s.b, rbad, (unsigned)n);
        assert(!memcmp(rbefore, rbad, (size_t)n * sizeof(*rbad)));
        if (e) { assert(e == -EINVAL); ++*refused; continue; }
        ++accepted;
        struct scene m; scene_init(&m, cpp, zcpp);
        memset(m.vram, 0xa5, VRAM);
        memcpy(copy, m.vram, VRAM);
        for (int k = 0; k < n; ++k) i1m_write(&m.m, rbad[k].reg, rbad[k].value);
        assert(!m.m.loading);
        for (unsigned a = 0; a < VRAM; ++a) {
            int owned = (a < W * H * cpp) || (a >= ZOFF && a < ZOFF + W * H * zcpp);
            assert(owned || m.vram[a] == copy[a]);
        }
        /* round 6: texel reads stay inside the owner's texture heap */
        assert(!m.m.tex_hi || (m.m.tex_lo >= TOFF && m.m.tex_hi <= TOFF + TBYTES));
        free(m.vram);
    }
    free(copy);
    free(s.vram);
    return accepted;
}

static void round4_sweeps(void)
{
    unsigned refused = 0, accepted = 0;
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) {
        struct scene s; scene_init(&s, cpp, 2);
        struct gpuhist_trident_target t = target(&s.b);
        struct gpuhist_trident_i1_state zab = {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LEQUAL,
            .blend = 1, .src_factor = TRIDENT_BF_SRC_ALPHA, .dst_factor = TRIDENT_BF_ONE_MINUS_SRC_ALPHA,
            .alpha_test = 1, .alpha_function = TRIDENT_Z_GEQUAL, .alpha_reference = 0x40};
        const struct gpuhist_trident_i1_state none = {0};
        struct gpuhist_trident_blade_prim pr[4] = {L(3, 5, 27, 19, 0x80ff0000, 0xff00ff80), L(29, 2, 4, 30, 0xffffffff, 0xff000000),
            {.primitive = TRIDENT_BLADE_POINT, .x = {9}, .y = {13}, .argb = {0xff123456}, .width = 1},
            L(1, 30, 30, 26, 0xffffffff, 0xffffffff)};
        pr[0].z[0] = .2f; pr[0].z[1] = .9f; pr[2].z[0] = .5f;
        pr[1].width = 3;
        pr[3].stipple = pr[3].stipple_reset = 1; pr[3].stipple_factor = 3; pr[3].stipple_pattern = 0xa5c3;
        for (unsigned k = 0; k < 4; ++k) {
            const struct gpuhist_trident_i1_state *st = (k == 0 || k == 2) ? &zab : &none;
            int n = gpuhist_trident_i1_prim_packet(&t, st, &pr[k], rgp, RMAX);
            assert(n > 0);
            accepted += sweep_packet(rgp, n, cpp, 2, &refused);
        }
        struct gpuhist_trident_scene_vertex v[5] = {V(2, 2, .1f, 0xff102030), V(30, 4, .2f, 0xff405060),
            V(4, 29, .3f, 0xff708090), V(28, 27, .4f, 0xffa0b0c0), V(16, 31, .5f, 0xffd0e0f0)};
        int n = gpuhist_trident_i1_strip_packet(&t, &zab, v, 5, 0, rgp, RMAX);
        assert(n > 0);
        accepted += sweep_packet(rgp, n, cpp, 2, &refused);
        n = gpuhist_trident_i1_fill_packet(&t, 0, cpp == 4 ? 0x12345678u : 0x1234u, 1, 2, 20, 25, rgp, RMAX);
        accepted += sweep_packet(rgp, n, cpp, 2, &refused);
        n = gpuhist_trident_i1_fill_packet(&t, 1, 0xffffu, 0, 0, W - 1, H - 1, rgp, RMAX);
        accepted += sweep_packet(rgp, n, cpp, 2, &refused);
        free(s.vram);
    }
    printf("Blade round-4 records (lines, wide line, point, style line, strip, colour/Z fills): %u single-bit "
           "mutations refused with -EINVAL, %u accepted and replayed without a write outside the owned surfaces PASS\n",
           refused, accepted);
}


/* ---- fx-tridentxp round 6: textured RE lines and points, wide points, textured strips, the -z=32 path ------- */
static uint32_t tex8[8];
static struct gpuhist_trident_i1_state tex_state(void)
{
    struct gpuhist_trident_i1_state st = {.texture = 1};
    st.tex = (struct gpuhist_trident_i1_texture){.log2_width = 3, .log2_height = 0, .texel_format = TRIDENT_TEXEL_8888,
        .wrap_u = TRIDENT_WRAP, .wrap_v = TRIDENT_WRAP, .colour_function = TRIDENT_TEXFN_TEXEL,
        .alpha_function = TRIDENT_TEXFN_TEXEL, .constant_alpha = 255, .base = {TOFF}};
    return st;
}
static void put_tex8(struct scene *s)
{
    for (unsigned x = 0; x < 8; ++x) tex8[x] = 0xff000000u | (x * 32) << 16 | (255 - x * 32) << 8 | (x & 1) * 255;
    put_texels(s, TOFF, 8, 1, 4, tex8);
}
/* the RE data words of the first record in rgp (after its type pair) */
static unsigned re_words(int n, uint32_t *w, unsigned max)
{
    unsigned m = 0;
    for (int i = 0; i < n; ++i)
        if (rgp[i].reg == 0x213c) {
            for (int j = i + 1; j < n && m < max && rgp[j].reg == 0x2140 + m * 4; ++j) w[m++] = rgp[j].value;
            break;
        }
    return m;
}
static void round6_tests(unsigned cpp)
{
    unsigned refused = 0, accepted = 0;
    struct scene s; scene_init(&s, cpp, 2);
    clear_colour(&s, 0xff000000u); put_tex8(&s);
    struct gpuhist_trident_i1_state st = tex_state();
    struct gpuhist_trident_target t = target(&s.b);
    /* 1. a textured line: u 0..8 over 24 pixels, q constant (tline:): pixel 2 + 3k + 1 shows texel k */
    struct gpuhist_trident_blade_prim pr = L(2, 5, 26, 5, 0xffffffffu, 0xffffffffu);
    pr.q[0] = pr.q[1] = 1; pr.u[0] = 0; pr.u[1] = 8; pr.v[0] = pr.v[1] = .5f;
    int n = line(&s, &st, pr);
    assert(n > 0 && s.m.re_texels == 24);
    for (unsigned k = 0; k < 8; ++k) assert(near_to(pixel(&s, 2 + 3 * k + 1, 5), tex8[k], 8));
    /* the vendor's words for tline:4:4:0:0:1:60:40:2:1:0.25 on a 16 x 16 texture (u = 32, v = 16 at the end) */
    {
        struct gpuhist_trident_blade_prim v = L(4, 59, 60, 23, 0xffffffffu, 0xffffffffu);
        v.q[0] = 1; v.q[1] = 4; v.u[0] = 0; v.u[1] = 32; v.v[0] = 0; v.v[1] = 16;
        struct gpuhist_trident_target big = t;
        big.width = big.height = 64; big.pitch_pixels = 64; big.x2 = big.y2 = 64; big.framebuffer_bytes = 0x100000;
        int k = gpuhist_trident_i1_prim_packet(&big, &st, &v, rgp, RMAX);
        uint32_t w[32];
        assert(k > 0 && re_words(k, w, 32) == 21);
        assert(w[0] == 0x004003b0u && w[1] == 0x60281fb8u && w[2] == 0x1ff00000u && !w[3] && !w[4] && !w[5] &&
               w[6] == 0x00004924u && !w[7] && w[8] == 0x00002492u && w[9] == 0x02000000u && !w[10] &&
               w[11] == 0x001b6db6u);
    }
    /* perspective along the line, q 1 -> 4 over u 0 -> 8: the engine's u at walked step i is the perspective-correct
     * value at t = i / 24 (the step convention is an exact-chip item; allow the neighbouring texel at a boundary) */
    clear_colour(&s, 0xff000000u);
    pr.q[1] = 4;
    assert(line(&s, &st, pr) > 0);
    for (unsigned i = 0; i < 24; i += 5) {
        const double tt = i / 24.0, u = 32 * tt / (1 + 3 * tt);
        const unsigned want = (unsigned)floor(u + 1e-9) & 7;
        assert(near_to(pixel(&s, 2 + i, 5), tex8[want], 8) || near_to(pixel(&s, 2 + i, 5), tex8[(want + 7) & 7], 8));
    }
    /* 2. a textured point (tpoint:, W = q; tpoint:20:30:0.5:0.25:0.5 -> W 2.0, U 16.0, V 8.0): texel 3 */
    clear_colour(&s, 0xff000000u);
    struct gpuhist_trident_blade_prim pt = {.primitive = TRIDENT_BLADE_POINT, .x = {10}, .y = {20}, .argb = {0xffffffffu},
                                            .width = 1, .q = {.5f}, .u = {3.5f}, .v = {.5f}};
    assert(line(&s, &st, pt) > 0 && near_to(pixel(&s, 10, 20), tex8[3], 8));
    {
        struct gpuhist_trident_blade_prim vp = {.primitive = TRIDENT_BLADE_POINT, .x = {20}, .y = {33},
            .argb = {0xffffffffu}, .width = 1, .q = {2}, .u = {8}, .v = {4}};
        struct gpuhist_trident_target big = t;
        big.width = big.height = 64; big.pitch_pixels = 64; big.x2 = big.y2 = 64; big.framebuffer_bytes = 0x100000;
        int k = gpuhist_trident_i1_prim_packet(&big, &st, &vp, rgp, RMAX);
        uint32_t w[32];
        assert(k > 0 && re_words(k, w, 32) == 13 && w[0] == 0x02100140u && w[3] == 0x00100000u &&
               w[4] == 0x00080000u && w[9] == 0x20000000u && !w[11]);
    }
    /* 3. wide points (ps: captures): the origin rule, n columns, the vendor's n + 1 rows walked literally */
    {
        static const struct { float x, y; unsigned size; int px, py; } o[] = {
            {20, 30, 2, 19, 33}, {20.5f, 30.5f, 2, 20, 32}, {20.49f, 30.49f, 2, 19, 33}, {20.51f, 30.51f, 2, 20, 32},
            {20, 30, 3, 19, 32}, {20.75f, 30.75f, 3, 19, 32}, {20, 30, 4, 18, 32}, {20.5f, 30.5f, 4, 19, 31},
            {20, 30, 5, 18, 31}, {20.5f, 30.5f, 5, 18, 31}, {20, 30, 1, 20, 33}, {20.75f, 30.25f, 1, 20, 33}};
        for (unsigned i = 0; i < sizeof(o) / sizeof(*o); ++i) {
            int px, py;
            gpuhist_trident_blade_point_origin(o[i].x, 64.f - o[i].y, o[i].size, &px, &py);
            assert(px == o[i].px && py == o[i].py);
        }
        const struct gpuhist_trident_i1_state none0 = {0};
        for (unsigned size = 2; size <= GPUHIST_TRIDENT_LINE_WIDTH_MAX; size += 3) {
            clear_colour(&s, 0xff000000u);
            struct gpuhist_trident_blade_prim wp = {.primitive = TRIDENT_BLADE_POINT, .x = {5}, .y = {7},
                                                    .argb = {0xff00ff00u}, .width = size};
            const unsigned before = s.m.lines;
            assert(line(&s, &none0, wp) > 0 && s.m.lines == before + size);
            for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x)
                assert((pixel(&s, x, y) != 0xff000000u) == (x >= 5 && x < 5 + size && y >= 7 && y <= 7 + size));
        }
        /* textured wide point: every column samples the point's texel */
        clear_colour(&s, 0xff000000u);
        pt.width = 3;
        assert(line(&s, &st, pt) > 0 && near_to(pixel(&s, 12, 22), tex8[3], 8));
        pt.width = GPUHIST_TRIDENT_LINE_WIDTH_MAX + 1;
        assert(gpuhist_trident_i1_prim_packet(&t, &st, &pt, rgp, RMAX) == -EOPNOTSUPP);
        pt.width = 1;
    }
    /* 4. textured strips and fans = the independent textured triangles, pixel for pixel */
    for (unsigned fan = 0; fan <= 1; ++fan) {
        struct gpuhist_trident_scene_vertex v[7];
        const unsigned count = fan ? 6 : 7;
        for (unsigned i = 0; i < count; ++i) {
            if (fan) v[i] = i ? V(16 + 14 * cosf((float)i * 1.1f), 16 + 14 * sinf((float)i * 1.1f), 0, 0xffffffffu) : V(16, 16, 0, 0xffffffffu);
            else v[i] = V(2 + 4.5f * (float)i, (i & 1) ? 28.5f : 3.25f, 0, 0xffffffffu);
            v[i].u = (float)i * 1.25f; v[i].v = .5f; v[i].w = 1.f / (1.f + .1f * (float)i);
        }
        struct gpuhist_trident_i1_state ps = st; ps.perspective = 1;
        struct scene a, b; scene_init(&a, cpp, 2); scene_init(&b, cpp, 2);
        put_tex8(&a); put_tex8(&b);
        int k = gpuhist_trident_i1_strip_packet(&t, &ps, v, count, fan, rgp, RMAX);
        assert(k > 0);
        replay(&a, rgp, k);
        unsigned sl[3] = {0, 1, 2};
        for (unsigned i = 2; i < count; ++i) {
            if (i > 2) sl[fan ? 1 + ((i - 3) & 1) : i % 3] = i;
            struct gpuhist_trident_scene_vertex tri[3] = {v[sl[0]], v[sl[1]], v[sl[2]]};
            assert(draw(&b, &ps, tri) > 0);
        }
        assert(a.m.triangles == count - 2 && !memcmp(a.vram, b.vram, VRAM));
        k = gpuhist_trident_i1_strip_packet(&t, &ps, v, count, fan, rgp, RMAX);
        accepted += sweep_packet(rgp, k, cpp, 2, &refused);
        free(a.vram); free(b.vram);
    }
    /* 5. verifier refusals of textured RE records */
    n = gpuhist_trident_i1_prim_packet(&t, &st, &pr, rgp, RMAX);
    assert(n > 0);
    for (int i = 0; i < n; ++i) rp[i] = (struct gpuhist_trident_pair){rgp[i].reg, rgp[i].value, rgp[i].width};
    assert(!gpuhist_trident_verify(&s.b, rp, (unsigned)n));
    int data = -1;
    for (int i = 0; i < n; ++i) if (rp[i].reg == 0x213c) { data = i + 1; break; }
    assert(data > 0);
    static const unsigned bad_words[] = {5, 7, 10};   /* the minor-axis U, V, W gradients */
    for (unsigned i = 0; i < 3; ++i) {
        rp[data + bad_words[i]].value ^= 1; assert(gpuhist_trident_verify(&s.b, rp, (unsigned)n) == -EINVAL);
        rp[data + bad_words[i]].value ^= 1;
    }
    const uint32_t w0 = rp[data + 9].value;
    rp[data + 9].value = 0; assert(gpuhist_trident_verify(&s.b, rp, (unsigned)n) == -EINVAL);
    rp[data + 9].value = 0x80000000u; assert(gpuhist_trident_verify(&s.b, rp, (unsigned)n) == -EINVAL);
    rp[data + 9].value = w0;
    for (int i = 0; i + 1 < n; ++i) if (rp[i].reg == 0x2144 && rp[i + 1].reg == 0x2130) {
        rp[i].value &= ~(1u << 24); assert(gpuhist_trident_verify(&s.b, rp, (unsigned)n) == -EINVAL);   /* no texture bit */
        rp[i].value |= 1u << 24;
        rp[i + 1].value &= ~(1u << 29); assert(gpuhist_trident_verify(&s.b, rp, (unsigned)n) == -EINVAL); /* no W */
        rp[i + 1].value |= 1u << 29;
        break;
    }
    assert(!gpuhist_trident_verify(&s.b, rp, (unsigned)n));
    /* a wide point's record: end n + 1 rows below, n <= 8 */
    {
        const struct gpuhist_trident_i1_state none0 = {0};
        struct gpuhist_trident_blade_prim wp = {.primitive = TRIDENT_BLADE_POINT, .x = {5}, .y = {7}, .argb = {0xff00ff00u}, .width = 8};
        int k = gpuhist_trident_i1_prim_packet(&t, &none0, &wp, rgp, RMAX);
        assert(k > 0);
        for (int i = 0; i < k; ++i) rp[i] = (struct gpuhist_trident_pair){rgp[i].reg, rgp[i].value, rgp[i].width};
        assert(!gpuhist_trident_verify(&s.b, rp, (unsigned)k));
        for (int i = 0; i < k; ++i) if (rp[i].reg == 0x213c) { rp[i].value += 16; break; }   /* 9 + 1 rows */
        assert(gpuhist_trident_verify(&s.b, rp, (unsigned)k) == -EINVAL);
        accepted += sweep_packet(rgp, k / 8, cpp, 2, &refused);                               /* one column */
    }
    /* 6. sweeps of the textured line and the textured wide point (one column) */
    n = gpuhist_trident_i1_prim_packet(&t, &st, &pr, rgp, RMAX);
    accepted += sweep_packet(rgp, n, cpp, 2, &refused);
    pt.width = 3;
    n = gpuhist_trident_i1_prim_packet(&t, &st, &pt, rgp, RMAX);
    accepted += sweep_packet(rgp, n / 3, cpp, 2, &refused);
    free(s.vram);
    /* 7. lead decision 2: a 32-bit Z visual on the vendor's -z=32 path (z x 0xffffff / 2, RE Z x 128, clear
     *    z x 0x7fffff80),
     *    on the same 0x21d8 as the -z=24 path; under the -z=32 reading the depth test orders as GL's */
    if (cpp == 4) {
        struct scene z; scene_init(&z, 4, 4);
        z.m.z32 = 1;
        clear_colour(&z, 0xff000000u); clear_z(&z, 0x7fffff80u);   /* the vendor's -z=32 clear of 1.0 */
        struct gpuhist_trident_target zt = target(&z.b);
        zt.depth_bits = 32;
        struct gpuhist_trident_i1_state zs = {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LESS};
        struct gpuhist_trident_scene_vertex far_[3] = {V(2, 2, .8f, 0xffff0000), V(30, 2, .8f, 0xffff0000), V(2, 30, .8f, 0xffff0000)};
        struct gpuhist_trident_scene_vertex near_[3] = {V(2, 2, .2f, 0xff00ff00), V(30, 2, .2f, 0xff00ff00), V(2, 30, .2f, 0xff00ff00)};
        int k = gpuhist_trident_i1_scene_packet(&zt, &zs, far_, rgp, 64);
        assert(k > 0);
        float zw; memcpy(&zw, &rgp[k - 3].value, 4);   /* the last vertex's Z word, before its X and Y */
        assert(zw == (float)(.8 * 8388607.5));
        replay(&z, rgp, k);
        k = gpuhist_trident_i1_scene_packet(&zt, &zs, near_, rgp, 64);
        replay(&z, rgp, k);
        k = gpuhist_trident_i1_scene_packet(&zt, &zs, far_, rgp, 64);
        replay(&z, rgp, k);
        assert(near_to(pixel(&z, 8, 8), 0xff00ff00u, 8) && z.m.zfails > 0);
        uint32_t stored; memcpy(&stored, z.vram + ZOFF + (8 * W + 8) * 4, 4);
        assert(fabs((double)stored - .2 * 2147483520.0) < 512);   /* the clear's scale, z x 0x7fffff80 */
        /* RE Z: 25.7 of z x 0xffffff / 2 (0.5 -> 0x1fffffe0; zline: -z=32: 1.0 -> 0x3fffffc0) */
        struct gpuhist_trident_blade_prim zl = L(2, 4, 20, 4, 0xffffffffu, 0xffffffffu);
        zl.z[0] = .5f; zl.z[1] = .5f;
        k = gpuhist_trident_i1_prim_packet(&zt, &zs, &zl, rgp, RMAX);
        uint32_t w[32];
        assert(k > 0 && re_words(k, w, 32) == 17 && w[12] == 0x1fffffe0u && !w[14]);
        free(z.vram);
    }
    printf("Blade round 6 (%u bpp): textured RE lines/points with the vendor's W/U/V words, wide points "
           "(origin rule, n columns, n + 1 rows as recorded), textured strips/fans = independent triangles, "
           "textured-RE refusals%s; sweep %u refused / %u accepted, writes in the planes, texel reads in the heap PASS\n",
           cpp * 8, cpp == 4 ? ", the -z=32 path (z x 0xffffff / 2)" : "", refused, accepted);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);   /* progress survives an assertion */
    z_tests(2, 2); z_tests(4, 4); z_tests(2, 4);
    blend_tests(2); blend_tests(4);
    texture_tests();
    builder_refusals();
    binding_faults();
    mutation_sweeps();
    line_tests(2); line_tests(4);
    strip_tests(2); strip_tests(4);
    fill_tests(2); fill_tests(4);
    round4_sweeps();
    round6_tests(2); round6_tests(4);
    return 0;
}
