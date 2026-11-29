/* SPDX-License-Identifier: MIT
 * fx-tridentxp round 2: Blade XP scene records, builder -> independent kernel
 * verifier -> command-DMA executor -> independent chip model. First
 * triangle, feature scene (Z test/write/function, alpha test, blending,
 * 565/8888, Z16/Z32), executor sequence and faults, binding faults, and a
 * single-bit mutation sweep whose accepted mutants replay without a write
 * outside the owned surfaces. Output is bounded: counters only. */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../sdk/mesa-historical/trident_xp.h"
#include "../../src/kernel/drivers/video/historical/trident_xp_dma.h"
#include "gpuhist_trident_xpmodel.h"

#define W 64
#define H 64
#define VRAM (2u << 20)
#define FRONT 0x10000u
#define BACK  0x30000u
#define DEPTH 0x50000u
#define TEXHEAP 0x80000u   /* round 5: the owner's texture surface */
#define TEXBYTES 0x10000u

static struct xpm model;
static uint32_t dma_buf[8192];
static uint64_t clock_us;
static unsigned writes, stall;

static int io_read(void *ctx, unsigned off, uint32_t *v)
{
    (void)ctx;
    ++clock_us;
    if (stall && off == 0x2800) { *v = 0; return 0; }
    return xpm_read(&model, off, v);
}
static int io_write(void *ctx, unsigned off, uint32_t v) { (void)ctx; ++writes; return xpm_write(&model, off, v); }
static uint64_t io_now(void *ctx) { (void)ctx; return clock_us; }
static const struct gpuhist_trident_xp_io io = {.read32 = io_read, .write32 = io_write, .now_us = io_now};
static const struct gpuhist_trident_xp_dma dma = {.cpu = dma_buf, .bus = 0x40000000u,
    .capacity_words = sizeof(dma_buf) / 4, .length_shift = 13, .agp = 0};

static void reset_model(void)
{
    unsigned char *v = model.vram;
    memset(&model, 0, sizeof(model));
    model.vram = v; model.vram_bytes = VRAM;
    model.bus_view = dma_buf; model.bus_base = dma.bus; model.bus_words = sizeof(dma_buf) / 4;
    memset(model.vram, 0, VRAM);
    writes = 0;
}

static struct gpuhist_trident_target target(unsigned cpp, unsigned zcpp)
{
    return (struct gpuhist_trident_target){.device = 0x9910, .width = W, .height = H, .pitch_pixels = W,
        .cpp = cpp, .offset = FRONT, .depth_offset = DEPTH, .depth_pitch_pixels = W, .framebuffer_bytes = VRAM,
        .x2 = W, .y2 = H, .depth_cpp = zcpp};
}
static struct gpuhist_trident_binding binding(unsigned cpp, unsigned zcpp)
{
    return (struct gpuhist_trident_binding){.owner = 3, .generation = 5, .device = 0x9910, .width = W,
        .height = H, .framebuffer_bytes = VRAM, .x2 = W, .y2 = H,
        .colour = {3, 5, FRONT, W * cpp * H, W * cpp, cpp},
        .back = {3, 5, BACK, W * cpp * H, W * cpp, cpp},
        .depth = {3, 5, DEPTH, W * zcpp * H, W * zcpp, zcpp}};
}
static const struct gpuhist_trident_vertex tri[3] = {
    {8, 8, .25f, 0xffff0000u}, {56, 8, .5f, 0xff00ff00u}, {32, 56, .75f, 0xff0000ffu}};

static int submit(const struct gpuhist_trident_binding *b, const uint32_t *w, unsigned n)
{
    return gpuhist_trident_xp_submit(&io, &dma, b, w, n, 100000);
}

static uint32_t pixel(unsigned cpp, unsigned base, unsigned x, unsigned y)
{
    uint32_t v = 0;
    memcpy(&v, model.vram + base + (y * W + x) * cpp, cpp);
    return v;
}

static void first_triangle(void)
{
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) {
        struct gpuhist_trident_target t = target(cpp, 2);
        struct gpuhist_trident_binding b = binding(cpp, 2);
        struct gpuhist_trident_xp_state st = {0};
        uint32_t w[GPUHIST_TRIDENT_XP_RECORD_MAX];
        int n = gpuhist_trident_xp_scene_words(&t, &st, tri, w, GPUHIST_TRIDENT_XP_RECORD_MAX);
        assert(n == 12 + 2 + 9);
        assert(!gpuhist_trident_xp_verify(&b, w, (unsigned)n));
        reset_model();
        assert(!submit(&b, w, (unsigned)n));
        assert(model.kicks == 1 && model.triangles == 1 && model.pixels > 500 && !model.unsupported);
        assert(model.write_lo >= FRONT && model.write_hi <= FRONT + W * cpp * H);
        /* Interior pixel near the red vertex, nothing at a corner. */
        uint32_t p = pixel(cpp, FRONT, 12, 10), c = pixel(cpp, FRONT, 1, 62);
        assert(cpp == 2 ? (p >> 11) > 20 : ((p >> 16) & 255) > 160);
        assert(!c);
        /* 23 dwords -> 1 pad to 24: 12 qwords; executor wrote 5 DMA registers. */
        assert(writes == 5 && dma_buf[23] == 0xff800000u && model.r[0x34c / 4] == (11u << 13));
    }
    puts("XP first triangle (565, 8888): builder -> verifier -> command DMA -> chip model PASS");
}

static void feature_scene(void)
{
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) for (unsigned zcpp = 2; zcpp <= 4; zcpp += 2) {
        struct gpuhist_trident_target t = target(cpp, zcpp);
        struct gpuhist_trident_binding b = binding(cpp, zcpp);
        uint32_t s[4 * GPUHIST_TRIDENT_XP_RECORD_MAX];
        unsigned n = 0;
        reset_model();
        /* Z buffer cleared to far by a Z-always pass. */
        struct gpuhist_trident_xp_state st = {.z_test = 1, .z_write = 1, .z_function = 7};
        struct gpuhist_trident_vertex full[3] = {{0, 0, 1, 0xff000000u}, {64, 0, 1, 0xff000000u}, {0, 64, 1, 0xff000000u}};
        int k = gpuhist_trident_xp_scene_words(&t, &st, full, s + n, GPUHIST_TRIDENT_XP_RECORD_MAX); assert(k > 0); n += (unsigned)k;
        /* Near triangle with LESS, then a far one that must fail. */
        st.z_function = 1;
        struct gpuhist_trident_vertex nearv[3] = {{8, 8, .2f, 0xffff0000u}, {56, 8, .2f, 0xffff0000u}, {32, 56, .2f, 0xffff0000u}};
        k = gpuhist_trident_xp_scene_words(&t, &st, nearv, s + n, GPUHIST_TRIDENT_XP_RECORD_MAX); assert(k > 0); n += (unsigned)k;
        struct gpuhist_trident_vertex farv[3] = {{8, 8, .8f, 0xff00ff00u}, {56, 8, .8f, 0xff00ff00u}, {32, 56, .8f, 0xff00ff00u}};
        k = gpuhist_trident_xp_scene_words(&t, &st, farv, s + n, GPUHIST_TRIDENT_XP_RECORD_MAX); assert(k > 0); n += (unsigned)k;
        /* Blended half-transparent blue over it, alpha test GREATER 0x40. */
        struct gpuhist_trident_xp_state bs = {.blend = 1, .src_factor = TRIDENT_XP_BF_SRC_ALPHA,
            .dst_factor = TRIDENT_XP_BF_ONE_MINUS_SRC_ALPHA, .alpha_test = 1, .alpha_function = 4, .alpha_reference = 0x40};
        struct gpuhist_trident_vertex bv[3] = {{8, 8, 0, 0x800000ffu}, {56, 8, 0, 0x800000ffu}, {32, 56, 0, 0x800000ffu}};
        k = gpuhist_trident_xp_scene_words(&t, &bs, bv, s + n, GPUHIST_TRIDENT_XP_RECORD_MAX); assert(k > 0); n += (unsigned)k;
        assert(!gpuhist_trident_xp_verify(&b, s, n));
        assert(!submit(&b, s, n));
        assert(model.triangles == 4 && model.zfails > 300 && !model.afails && !model.unsupported);
        uint32_t p = pixel(cpp, FRONT, 32, 20);
        if (cpp == 4) assert((p >> 16 & 255) > 100 && (p >> 16 & 255) < 150 && (p & 255) > 100 && !(p >> 8 & 255));
        else assert((p >> 11) > 12 && (p >> 11) < 20 && (p & 31) > 12 && !((p >> 5) & 63));
        assert(model.write_lo >= FRONT && model.write_hi <= DEPTH + W * zcpp * H);
        /* Alpha below the reference: discarded everywhere. */
        reset_model();
        bv[0].argb = bv[1].argb = bv[2].argb = 0x200000ffu;
        n = (unsigned)gpuhist_trident_xp_scene_words(&t, &bs, bv, s, GPUHIST_TRIDENT_XP_RECORD_MAX);
        assert(!submit(&b, s, n) && model.afails > 500 && !model.pixels);
    }
    puts("XP feature scene: Z always/less with write, blending SRC_ALPHA/1-SRC_ALPHA, alpha test, 565/8888 x Z16/Z32 PASS");
}

static void executor_faults(void)
{
    struct gpuhist_trident_target t = target(2, 2);
    struct gpuhist_trident_binding b = binding(2, 2);
    struct gpuhist_trident_xp_state st = {0};
    uint32_t w[GPUHIST_TRIDENT_XP_RECORD_MAX];
    int n = gpuhist_trident_xp_scene_words(&t, &st, tri, w, GPUHIST_TRIDENT_XP_RECORD_MAX);
    reset_model();
    uint32_t bad[GPUHIST_TRIDENT_XP_RECORD_MAX];
    memcpy(bad, w, sizeof(bad)); bad[1] = BACK + 16;
    assert(submit(&b, bad, (unsigned)n) == -EINVAL && !writes && !model.kicks);
    assert(submit(&b, w, 0) == -EINVAL && !writes);
    struct gpuhist_trident_xp_dma small = dma; small.capacity_words = (unsigned)n;
    assert(gpuhist_trident_xp_submit(&io, &small, &b, w, (unsigned)n, 1000) == -ENOSPC && !writes);
    small = dma; small.length_shift = 12;
    assert(gpuhist_trident_xp_submit(&io, &small, &b, w, (unsigned)n, 1000) == -EINVAL && !writes);
    small = dma; small.bus = 0x40000008u;
    assert(gpuhist_trident_xp_submit(&io, &small, &b, w, (unsigned)n, 1000) == -EINVAL && !writes);
    stall = 1;
    assert(gpuhist_trident_xp_submit(&io, &dma, &b, w, (unsigned)n, 1000) == -ETIMEDOUT && !writes);
    stall = 0;
    /* A whole-16-byte stream still gets four pad dwords, as the driver does. */
    struct gpuhist_trident_xp_state zs = {.z_test = 1, .z_write = 1, .z_function = 3, .alpha_test = 1,
                                          .alpha_function = 7, .blend = 1, .src_factor = 1, .dst_factor = 0};
    uint32_t z[GPUHIST_TRIDENT_XP_RECORD_MAX];
    int m = gpuhist_trident_xp_scene_words(&t, &zs, tri, z, GPUHIST_TRIDENT_XP_RECORD_MAX);
    assert(m == 34);
    uint32_t two[68]; memcpy(two, z, 34 * 4); memcpy(two + 34, z, 34 * 4);
    reset_model();
    assert(!submit(&b, two, 68) && dma_buf[68] == 0xff800000u && dma_buf[71] == 0xff800000u &&
           model.r[0x34c / 4] == (35u << 13) && model.triangles == 2);
    puts("XP command DMA executor: refusal writes nothing, capacity, shift, alignment, stalled idle, driver padding PASS");
}

static void binding_and_builder_faults(void)
{
    struct gpuhist_trident_target t = target(2, 2);
    struct gpuhist_trident_binding b = binding(2, 2), x;
    struct gpuhist_trident_xp_state st = {.z_test = 1, .z_write = 1, .z_function = 1};
    uint32_t w[GPUHIST_TRIDENT_XP_RECORD_MAX];
    int n = gpuhist_trident_xp_scene_words(&t, &st, tri, w, GPUHIST_TRIDENT_XP_RECORD_MAX);
    assert(n > 0 && !gpuhist_trident_xp_verify(&b, w, (unsigned)n));
    unsigned refused = 0;
#define BAD(field, val) do { x = b; x.field = (val); assert(gpuhist_trident_xp_verify(&x, w, (unsigned)n) < 0); ++refused; } while (0)
    BAD(owner, 0); BAD(generation, 0); BAD(device, 0x8500); BAD(device, 0x9880); BAD(device, 0x2100);
    BAD(width, 0); BAD(width, 2048); BAD(height, 2048); BAD(x2, 65); BAD(y1, 64);
    BAD(colour.owner, 4); BAD(colour.generation, 6); BAD(colour.offset, FRONT + 8); BAD(colour.offset, 0x800000);
    BAD(colour.pitch, 120); BAD(colour.cpp, 3); BAD(colour.bytes, 0); BAD(framebuffer_bytes, 4096);
    BAD(depth.offset, FRONT); BAD(depth.bytes, 0); BAD(depth.cpp, 4); BAD(back.offset, FRONT + 0x1000);
#undef BAD
    /* Back buffer as destination; the XPAi1 shares the grammar. */
    uint32_t v[GPUHIST_TRIDENT_XP_RECORD_MAX];
    struct gpuhist_trident_target tb = t; tb.offset = BACK; tb.device = 0x8820;
    int nb = gpuhist_trident_xp_scene_words(&tb, &st, tri, v, GPUHIST_TRIDENT_XP_RECORD_MAX);
    x = b; x.device = 0x8820;
    assert(nb == n && !gpuhist_trident_xp_verify(&x, v, (unsigned)nb));
    /* Builder refusals leave the output untouched. */
    uint32_t canary[GPUHIST_TRIDENT_XP_RECORD_MAX];
    memset(v, 0xa5, sizeof(v)); memcpy(canary, v, sizeof(v));
    struct gpuhist_trident_target bt = t; bt.device = 0x8500;
    assert(gpuhist_trident_xp_scene_words(&bt, &st, tri, v, 34) == -EOPNOTSUPP);
    bt = t; bt.offset = 8; assert(gpuhist_trident_xp_scene_words(&bt, &st, tri, v, 34) == -EINVAL);
    bt = t; bt.depth_offset = FRONT; assert(gpuhist_trident_xp_scene_words(&bt, &st, tri, v, 34) == -EINVAL);
    struct gpuhist_trident_xp_state bs = st; bs.blend = 1; bs.src_factor = TRIDENT_XP_BF_SRC_COLOR;
    assert(gpuhist_trident_xp_scene_words(&t, &bs, tri, v, 34) == -EINVAL);
    bs.src_factor = 1; bs.dst_factor = TRIDENT_XP_BF_SRC_ALPHA_SATURATE;
    assert(gpuhist_trident_xp_scene_words(&t, &bs, tri, v, 34) == -EINVAL);
    struct gpuhist_trident_vertex nanv[3]; memcpy(nanv, tri, sizeof(nanv)); nanv[1].x = NAN;
    assert(gpuhist_trident_xp_scene_words(&t, &st, nanv, v, 34) == -EINVAL);
    nanv[1] = tri[1]; nanv[1].z = 1.5f;
    assert(gpuhist_trident_xp_scene_words(&t, &st, nanv, v, 34) == -EINVAL);
    assert(gpuhist_trident_xp_scene_words(&t, &st, tri, v, (unsigned)n - 1) == -ENOSPC);
    assert(!memcmp(v, canary, sizeof(v)));
    nanv[1] = nanv[0];
    assert(gpuhist_trident_xp_scene_words(&t, &st, nanv, v, 34) == 0);
    /* Truncation and a hostile suffix refuse the whole stream. */
    uint32_t two[2 * GPUHIST_TRIDENT_XP_RECORD_MAX];
    memcpy(two, w, (size_t)n * 4); memcpy(two + n, w, (size_t)n * 4);
    assert(!gpuhist_trident_xp_verify(&b, two, 2 * (unsigned)n));
    assert(gpuhist_trident_xp_verify(&b, two, 2 * (unsigned)n - 1) == -EINVAL);
    two[2 * n - 1] = 0x7f88000fu;
    assert(gpuhist_trident_xp_verify(&b, two, 2 * (unsigned)n) == 0); /* colour word: any ARGB */
    two[n + 10] = GPUHIST_TRIDENT_XP_TAG(0x2350);
    assert(gpuhist_trident_xp_verify(&b, two, 2 * (unsigned)n) == -EINVAL);
    printf("XP binding/builder faults: %u binding refusals, back buffer, XPAi1, untouched output on refusal, "
           "truncation and hostile suffix PASS\n", refused);
}

static int outside_clean(unsigned cpp, unsigned zcpp)
{
    const unsigned c = W * cpp * H, z = W * zcpp * H;
    for (unsigned i = 0; i < VRAM; ++i) {
        if ((i >= FRONT && i < FRONT + c) || (i >= BACK && i < BACK + c) || (i >= DEPTH && i < DEPTH + z) ||
            (i >= TEXHEAP && i < TEXHEAP + TEXBYTES)) continue;   /* round 5: the texture heap holds texels */
        if (model.vram[i]) return 0;
    }
    return 1;
}

static void mutation_sweep(void)
{
    unsigned refused = 0, accepted = 0;
    for (unsigned cfg = 0; cfg < 4; ++cfg) {
        const unsigned cpp = cfg & 1 ? 4 : 2, zcpp = cfg & 2 ? 4 : 2;
        struct gpuhist_trident_target t = target(cpp, zcpp);
        struct gpuhist_trident_binding b = binding(cpp, zcpp);
        struct gpuhist_trident_xp_state st = {.z_test = 1, .z_write = 1, .z_function = cfg + 1, .alpha_test = cfg & 1,
            .alpha_function = 6, .alpha_reference = 0x30, .blend = (cfg >> 1) & 1,
            .src_factor = TRIDENT_XP_BF_SRC_ALPHA, .dst_factor = TRIDENT_XP_BF_ONE_MINUS_SRC_ALPHA};
        uint32_t w[GPUHIST_TRIDENT_XP_RECORD_MAX], m[GPUHIST_TRIDENT_XP_RECORD_MAX];
        int n = gpuhist_trident_xp_scene_words(&t, &st, tri, w, GPUHIST_TRIDENT_XP_RECORD_MAX);
        assert(n > 0);
        for (int i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
            memcpy(m, w, (size_t)n * 4);
            m[i] ^= 1u << bit;
            int e = gpuhist_trident_xp_verify(&b, m, (unsigned)n);
            if (e) { assert(e == -EINVAL); ++refused; continue; }
            ++accepted;
            reset_model();
            assert(!submit(&b, m, (unsigned)n) && !model.unsupported);
            /* Only owned front/back/depth bytes may change. */
            assert(outside_clean(cpp, zcpp));
        }
    }
    printf("XP verifier: %u single-bit mutations refused with -EINVAL, %u accepted and replayed without a write "
           "outside the owned surfaces PASS\n", refused, accepted);
}

/* fx-tridentxp round 3: the vendor's one-pixel lines and points (C:lines, C:points) and per-vertex fog
 * (C:fog, C:fog2, C:fogexp2) through builder -> verifier -> command DMA -> chip model, builder refusals, and a
 * single-bit sweep over the new records (bounded: counters only). */
static void lines_points_fog(void)
{
    unsigned refused = 0, accepted = 0;
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) {
        struct gpuhist_trident_target t = target(cpp, 2);
        struct gpuhist_trident_binding b = binding(cpp, 2);
        uint32_t s[4 * GPUHIST_TRIDENT_XP_RECORD_MAX];
        unsigned n = 0;
        struct gpuhist_trident_xp_state st = {0};
        /* a point at GL (10, 10) and a line (4, 4)-(60, 40), in the vendor's coordinates (x, H - 1 - y) */
        const struct gpuhist_trident_vertex pt[1] = {{10, 53, 0, 0xffff00ffu}};
        const struct gpuhist_trident_vertex ln[2] = {{4, 59, 0, 0xffffff00u}, {60, 23, 0, 0xffffff00u}};
        int k = gpuhist_trident_xp_prim_words(&t, &st, TRIDENT_XP_POINT, pt, NULL, s + n, GPUHIST_TRIDENT_XP_RECORD_MAX);
        assert(k == 12 + 2 + 3); n += (unsigned)k;
        assert(s[n - 5] == 0xffc32000u && s[n - 4] == 0xffe08081u);
        const unsigned point_words = n;
        k = gpuhist_trident_xp_prim_words(&t, &st, TRIDENT_XP_LINE, ln, NULL, s + n, GPUHIST_TRIDENT_XP_RECORD_MAX);
        assert(k == 12 + 2 + 6); n += (unsigned)k;
        assert(s[n - 8] == 0xffc32010u && s[n - 7] == 0xffe88081u);
        /* fog: linear start 0.25 end 2.0, colour (A 0x80, R 0x20, G 0xbf, B 0xff) as C:fog2 */
        struct gpuhist_trident_xp_state fs = {.fog = 1, .fog_colour = 0x8020bfffu, .fog_start = 0x3e800000u,
                                              .fog_scale = 0x3f124925u};
        const uint8_t fog[3] = {0, 0, 0};       /* factor 0: the fog colour alone */
        k = gpuhist_trident_xp_prim_words(&t, &fs, TRIDENT_XP_TRIANGLE, tri, fog, s + n, GPUHIST_TRIDENT_XP_RECORD_MAX);
        assert(k == 12 + 6 + 2 + 3 * 4); n += (unsigned)k;
        assert(!gpuhist_trident_xp_verify(&b, s, n));
        reset_model();
        assert(!submit(&b, s, n));
        assert(model.points == 1 && model.lines == 1 && model.triangles == 1 && !model.unsupported);
        assert(model.write_lo >= FRONT && model.write_hi <= FRONT + W * cpp * H);
        uint32_t pp = pixel(cpp, FRONT, 10, 53), lp = pixel(cpp, FRONT, 4, 59), fp = pixel(cpp, FRONT, 32, 30);
        if (cpp == 4) assert(pp == 0xffff00ffu && lp == 0xffffff00u && (fp & 0xffffff) == 0x20bfffu);
        else assert(pp == 0xf81fu && lp == 0xffe0u && fp == (uint16_t)((0x20 * 31 + 127) / 255 << 11 |
                                                                      (0xbf * 63 + 127) / 255 << 5 | 31));
        /* the line's last vertex pixel is excluded (one pixel per step of the major axis) */
        assert(!pixel(cpp, FRONT, 60, 23));
        /* builder refusals, output untouched */
        uint32_t v[GPUHIST_TRIDENT_XP_RECORD_MAX], canary[GPUHIST_TRIDENT_XP_RECORD_MAX];
        memset(v, 0x5a, sizeof(v)); memcpy(canary, v, sizeof(v));
        assert(gpuhist_trident_xp_prim_words(&t, &fs, TRIDENT_XP_TRIANGLE, tri, NULL, v, 44) == -EINVAL);
        assert(gpuhist_trident_xp_prim_words(&t, &st, 3, tri, NULL, v, 44) == -EINVAL);
        struct gpuhist_trident_xp_state bad = fs; bad.fog_scale = 0x7f800000u;
        assert(gpuhist_trident_xp_prim_words(&t, &bad, TRIDENT_XP_TRIANGLE, tri, fog, v, 44) == -EINVAL);
        bad = fs; bad.fog = 2;
        assert(gpuhist_trident_xp_prim_words(&t, &bad, TRIDENT_XP_TRIANGLE, tri, fog, v, 44) == -EINVAL);
        struct gpuhist_trident_vertex far[1] = {{65, 3, 0, 0}};
        assert(gpuhist_trident_xp_prim_words(&t, &st, TRIDENT_XP_POINT, far, NULL, v, 44) == -EINVAL);
        assert(gpuhist_trident_xp_prim_words(&t, &st, TRIDENT_XP_LINE, ln, NULL, v, 19) == -ENOSPC);
        assert(!memcmp(v, canary, sizeof(v)));
        /* the verifier refuses specular bits in a fog dword, a point drawn with the line word, Inf fog scale */
        uint32_t m[4 * GPUHIST_TRIDENT_XP_RECORD_MAX];
        memcpy(m, s, n * 4); m[n - 1] |= 1;
        assert(gpuhist_trident_xp_verify(&b, m, n) == -EINVAL);
        memcpy(m, s, n * 4); m[point_words - 4] = 0xffe88081u;
        assert(gpuhist_trident_xp_verify(&b, m, n) == -EINVAL);
        memcpy(m, s, n * 4); m[point_words + 20 + 17] = 0xff800000u;   /* fog scale of the third record */
        assert(m[point_words + 20 + 16] == GPUHIST_TRIDENT_XP_TAG(0x2c14) && gpuhist_trident_xp_verify(&b, m, n) == -EINVAL);
        /* single-bit sweep over the three records: refused, or replayed without a write outside the planes */
        for (unsigned i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
            memcpy(m, s, n * 4);
            m[i] ^= 1u << bit;
            int e = gpuhist_trident_xp_verify(&b, m, n);
            if (e) { assert(e == -EINVAL); ++refused; continue; }
            ++accepted;
            reset_model();
            assert(!submit(&b, m, n) && !model.unsupported);
            assert(outside_clean(cpp, 2));
        }
    }
    printf("XP lines, points, fog (vendor words): first pixels, fog colour, refusals; sweep %u refused / %u accepted "
           "and replayed inside the owned planes PASS\n", refused, accepted);
}

/* ---- fx-tridentxp round 4: line stipple, polygon stipple, strips/fans, 2D fills ------------------------ */
static uint32_t r4[2048], r4m[2048];
static unsigned sweep_words(const struct gpuhist_trident_binding *b, const uint32_t *w, unsigned n, unsigned cpp,
                            unsigned zcpp, unsigned *refused)
{
    unsigned accepted = 0;
    assert(n <= sizeof(r4m) / 4 && !gpuhist_trident_xp_verify(b, w, n));
    for (unsigned i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
        memcpy(r4m, w, n * 4);
        r4m[i] ^= 1u << bit;
        int e = gpuhist_trident_xp_verify(b, r4m, n);
        if (e) { assert(e == -EINVAL); ++*refused; continue; }
        ++accepted;
        reset_model();
        assert(!submit(b, r4m, n) && !model.unsupported);
        assert(outside_clean(cpp, zcpp));
    }
    return accepted;
}
static int gl_stipple_bit(const uint8_t mask[128], unsigned x, unsigned ygl)
{
    return mask[(ygl & 31) * 4 + (x & 31) / 8] >> (7 - (x & 7)) & 1;
}

static void round4(void)
{
    unsigned refused = 0, accepted = 0;
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) {
        struct gpuhist_trident_target t = target(cpp, cpp);
        struct gpuhist_trident_binding b = binding(cpp, cpp);
        /* line stipple: mask 0x00ff, factor 1, restart on the first segment, continue on the second */
        struct gpuhist_trident_xp_state ls = {.line_stipple = 1, .stipple_reset = 1, .stipple_factor = 1,
                                              .stipple_pattern = 0x00ff};
        const struct gpuhist_trident_vertex a[2] = {{0, 5, 0, 0xffffffffu}, {4, 5, 0, 0xffffffffu}};
        const struct gpuhist_trident_vertex c[2] = {{4, 5, 0, 0xffffffffu}, {16, 5, 0, 0xffffffffu}};
        unsigned n = 0;
        int k = gpuhist_trident_xp_prim_words(&t, &ls, TRIDENT_XP_LINE, a, NULL, r4, 64);
        assert(k > 0 && r4[k - 7] == 0xfff88081u && r4[k - 9] == 0xff0001u && r4[k - 10] == GPUHIST_TRIDENT_XP_TAG(0x2c8c) && r4[11] == (0x028400c0u | 1u << 11));
        n += (unsigned)k;
        ls.stipple_reset = 0;
        k = gpuhist_trident_xp_prim_words(&t, &ls, TRIDENT_XP_LINE, c, NULL, r4 + n, 64);
        assert(k > 0 && r4[n + k - 7] == 0xffe88081u);
        n += (unsigned)k;
        reset_model();
        assert(!gpuhist_trident_xp_verify(&b, r4, n) && !submit(&b, r4, n) && !model.unsupported);
        for (unsigned x = 0; x < 16; ++x) assert(!!pixel(cpp, FRONT, x, 5) == (x < 8));
        accepted += sweep_words(&b, r4, n, cpp, cpp, &refused);
        /* refusals: stipple on a triangle or point, factor 0, both stipples, bit 20 without the line stipple */
        uint32_t v[64];
        assert(gpuhist_trident_xp_prim_words(&t, &ls, TRIDENT_XP_TRIANGLE, tri, NULL, v, 64) == -EINVAL);
        ls.stipple_factor = 0;
        assert(gpuhist_trident_xp_prim_words(&t, &ls, TRIDENT_XP_LINE, a, NULL, v, 64) == -EINVAL);
        struct gpuhist_trident_xp_state plain = {0};
        k = gpuhist_trident_xp_prim_words(&t, &plain, TRIDENT_XP_LINE, a, NULL, v, 64);
        v[k - 7] |= 1u << 20;
        assert(gpuhist_trident_xp_verify(&b, v, (unsigned)k) == -EINVAL);
        /* polygon stipple: the table record and a stippled triangle, against the GL mask (H = 64) */
        uint8_t mask[128];
        for (unsigned i = 0; i < 128; ++i) mask[i] = (uint8_t)(i * 37 + 11);
        n = (unsigned)gpuhist_trident_xp_stipple_words(mask, r4, 128);
        assert(n == GPUHIST_TRIDENT_XP_STIPPLE_WORDS && r4[1] == 0x30000u &&
               r4[65] == ((uint32_t)mask[0] << 24 | (uint32_t)mask[1] << 16 | (uint32_t)mask[2] << 8 | mask[3]));
        struct gpuhist_trident_xp_state ps = {.polygon_stipple = 1};
        k = gpuhist_trident_xp_prim_words(&t, &ps, TRIDENT_XP_TRIANGLE, tri, NULL, r4 + n, 64);
        assert(k > 0); n += (unsigned)k;
        reset_model();
        assert(!submit(&b, r4, n) && model.stipple_skips > 0);
        unsigned checked = 0;
        for (unsigned y = 12; y < 30; ++y) for (unsigned x = 24; x < 40; ++x) {   /* inside the triangle */
            const int on = gl_stipple_bit(mask, x, H - 1 - y);
            assert(!!pixel(cpp, FRONT, x, y) == on);
            ++checked;
        }
        assert(checked);
        accepted += sweep_words(&b, r4, n, cpp, cpp, &refused);
        assert(gpuhist_trident_xp_prim_words(&t, &ps, TRIDENT_XP_LINE, a, NULL, v, 64) == -EINVAL);
        /* strips and fans: one record = the independent triangles in the engine's slot order */
        struct gpuhist_trident_xp_state zs = {.z_test = 1, .z_write = 1, .z_function = 3};
        struct gpuhist_trident_vertex sv[9];
        for (unsigned fan = 0; fan <= 1; ++fan) {
            const unsigned count = fan ? 7 : 9;
            for (unsigned i = 0; i < count; ++i) {
                const uint32_t col = 0xff000000u | (i * 29 & 255) << 16 | (i * 71 & 255) << 8 | (i * 113 & 255);
                sv[i] = fan ? (i ? (struct gpuhist_trident_vertex){32 + 28 * cosf((float)i * .9f),
                                                                   32 + 28 * sinf((float)i * .9f), .1f * (float)i, col}
                                 : (struct gpuhist_trident_vertex){32, 32, .05f, col})
                            : (struct gpuhist_trident_vertex){4 + 7 * (float)i, (i & 1) ? 57.5f : 6.25f, .1f * (float)i, col};
            }
            k = gpuhist_trident_xp_strip_words(&t, &zs, sv, NULL, count, fan, r4, 2048);
            assert(k > 0);
            reset_model();
            assert(!gpuhist_trident_xp_verify(&b, r4, (unsigned)k) && !submit(&b, r4, (unsigned)k));
            assert(model.triangles == count - 2 && model.continuations == count - 3 && !model.unsupported);
            unsigned char *strip = malloc(VRAM);
            memcpy(strip, model.vram, VRAM);
            reset_model();
            unsigned sl[3] = {0, 1, 2}, m = 0;
            for (unsigned i = 2; i < count; ++i) {
                if (i > 2) {
                    const int keep_ac = fan || !(i & 1);     /* 0x3881: (a, c, new); 0x7081: (c, b, new) */
                    const unsigned a0 = sl[0], b0 = sl[1], c0 = sl[2];
                    sl[0] = keep_ac ? a0 : c0; sl[1] = keep_ac ? c0 : b0; sl[2] = i;
                }
                const struct gpuhist_trident_vertex one[3] = {sv[sl[0]], sv[sl[1]], sv[sl[2]]};
                int q = gpuhist_trident_xp_prim_words(&t, &zs, TRIDENT_XP_TRIANGLE, one, NULL, r4m + m, 64);
                assert(q > 0); m += (unsigned)q;
                /* GL's strip order: the slots hold exactly this triangle's vertices */
                const unsigned set[3] = {fan ? 0 : i - 2, i - 1, i};
                for (unsigned u = 0; u < 3; ++u) assert(sl[0] == set[u] || sl[1] == set[u] || sl[2] == set[u]);
            }
            assert(!submit(&b, r4m, m));
            assert(!memcmp(strip, model.vram, VRAM));
            free(strip);
            if (!fan) accepted += sweep_words(&b, r4, (unsigned)k, cpp, cpp, &refused);
        }
        assert(gpuhist_trident_xp_strip_words(&t, &zs, sv, NULL, 2, 0, r4, 2048) == -EINVAL);
        assert(gpuhist_trident_xp_strip_words(&t, &zs, sv, NULL, 5, 0, r4, 20) == -ENOSPC);
        /* 2D fills of the colour plane and the Z plane */
        const uint32_t colour = cpp == 4 ? 0xff336699u : 0x3333u, zval = cpp == 4 ? 0xffffffffu : 0xffffffffu;
        n = (unsigned)gpuhist_trident_xp_fill_words(&t, 0, colour, 3, 4, 8, 9, r4, 64);
        assert(n == GPUHIST_TRIDENT_XP_FILL_WORDS);
        k = gpuhist_trident_xp_fill_words(&t, 1, zval, 0, 0, W, H, r4 + n, 64);
        assert(k == 22); n += 22;
        reset_model();
        assert(!gpuhist_trident_xp_verify(&b, r4, n) && !submit(&b, r4, n) && model.fills == 6);
        for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) {
            const int in = x >= 3 && x < 11 && y >= 4 && y < 13;
            assert(pixel(cpp, FRONT, x, y) == (in ? colour : 0));
            assert(pixel(cpp, DEPTH, x, y) == (cpp == 4 ? 0xffffffffu : 0xffffu));
        }
        accepted += sweep_words(&b, r4, n, cpp, cpp, &refused);
        struct gpuhist_trident_binding narrow = b;
        narrow.x2 = W - 1;
        assert(gpuhist_trident_xp_verify(&narrow, r4, n) == -EINVAL);
        assert(gpuhist_trident_xp_fill_words(&t, 0, colour, 60, 0, 5, 1, v, 64) == -EINVAL);
        assert(gpuhist_trident_xp_fill_words(&t, 0, colour, 0, 0, 0, 1, v, 64) == -EINVAL);
        assert(gpuhist_trident_xp_fill_words(&t, 0, colour, 0, 0, 1, 1, v, 21) == -ENOSPC);
        if (cpp == 2) assert(gpuhist_trident_xp_fill_words(&t, 0, 0x12345678u, 0, 0, 1, 1, v, 64) == -EINVAL);
    }
    printf("XP round 4: line stipple with restart/continue, polygon-stipple table = GL mask, strips/fans = slot-order "
           "triangles, 2D colour/Z fills, refusals; sweep %u refused / %u accepted and replayed inside the owned "
           "planes PASS\n", refused, accepted);
}

/* fx-tridentxp round 5. (1) Lead decision 1: the 32-bit Z (0x2c28 bit 17) holds z x 0xffffffff, as the ICD's glClear
 * writes it (-bpp=32 / -z=32 clearsc: 0.5 -> 0x7fffffff); a fill of that value is the plane a triangle at 0.5
 * meets. (2) Lead decision 2: 2D fills at bases above 4 MiB, up to the card's 16 MiB; the 3D registers keep bases
 * below 8 MiB. The model's VRAM is swapped for a 16 MiB one for (2). */
static void round5(void)
{
    {
        struct gpuhist_trident_target t = target(4, 4);
        struct gpuhist_trident_binding b = binding(4, 4);
        uint32_t w[2 * GPUHIST_TRIDENT_XP_RECORD_MAX];
        reset_model();
        int n = gpuhist_trident_xp_fill_words(&t, 1, 0x7fffffffu, 0, 0, W, H, w, 64);
        assert(n == 22);
        struct gpuhist_trident_xp_state st = {.z_test = 1, .z_write = 1, .z_function = 1};   /* LESS */
        const struct gpuhist_trident_vertex nearv[3] = {{0, 0, .25f, 0xffff0000u}, {32, 0, .25f, 0xffff0000u},
                                                        {0, 32, .25f, 0xffff0000u}};
        const struct gpuhist_trident_vertex farv[3] = {{0, 0, .75f, 0xff00ff00u}, {32, 0, .75f, 0xff00ff00u},
                                                       {0, 32, .75f, 0xff00ff00u}};
        int k = gpuhist_trident_xp_scene_words(&t, &st, nearv, w + n, GPUHIST_TRIDENT_XP_RECORD_MAX); assert(k > 0); n += k;
        k = gpuhist_trident_xp_scene_words(&t, &st, farv, w + n, GPUHIST_TRIDENT_XP_RECORD_MAX); assert(k > 0); n += k;
        assert(!gpuhist_trident_xp_verify(&b, w, (unsigned)n) && !submit(&b, w, (unsigned)n));
        assert(pixel(4, FRONT, 4, 4) == 0xffff0000u && model.zfails > 100);
        const uint32_t z = pixel(4, DEPTH, 4, 4), zfar = pixel(4, DEPTH, 60, 60);
        assert(z == (uint32_t)(0.25 * 4294967295.0 + .5) && zfar == 0x7fffffffu);
    }
    unsigned char *small = model.vram;
    unsigned char *big = calloc(1, 16u << 20);
    assert(big);
    const unsigned bases[3] = {0x400000u, 0x9c0000u, (16u << 20) - 4096u - W * 4u * H};
    unsigned fills = 0;
    for (unsigned i = 0; i < 3; ++i) {
        struct gpuhist_trident_target t = target(4, 4);
        struct gpuhist_trident_binding b = binding(4, 4);
        t.framebuffer_bytes = b.framebuffer_bytes = 16u << 20;
        t.depth_offset = b.depth.offset = bases[i] & ~15u;
        uint32_t w[64];
        assert(gpuhist_trident_xp_fill_words(&t, 1, 0x12345678u, 2, 3, 5, 7, w, 64) == 22);
        assert(w[1] == ((uint32_t)W * 4u << 18 | t.depth_offset >> 4));
        model.vram = big;
        memset(&model.r, 0, sizeof(model.r));
        model.vram_bytes = 16u << 20; model.bus_view = dma_buf; model.bus_base = dma.bus;
        model.bus_words = sizeof(dma_buf) / 4; model.fills = 0;
        memset(big, 0, 16u << 20);
        assert(!gpuhist_trident_xp_verify(&b, w, 22) && !submit(&b, w, 22) && model.fills == 3);
        fills += model.fills;
        for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) {
            uint32_t v; memcpy(&v, big + t.depth_offset + (y * W + x) * 4, 4);
            const int in = x >= 2 && x < 7 && y >= 3 && y < 10;
            assert(v == (in ? 0x12345678u : 0));
        }
        /* a Z-tested triangle on that plane: the 3D register 0x2c24 keeps its base below 8 MiB */
        struct gpuhist_trident_xp_state st = {.z_test = 1, .z_write = 1, .z_function = 7};
        int k = gpuhist_trident_xp_scene_words(&t, &st, tri, w, 64);
        if (t.depth_offset >= 0x800000u) assert(k == -EINVAL);
        else assert(k > 0 && !gpuhist_trident_xp_verify(&b, w, (unsigned)k));
        model.vram = small; model.vram_bytes = VRAM;
    }
    struct gpuhist_trident_target t = target(4, 4);
    t.framebuffer_bytes = 32u << 20; t.depth_offset = 16u << 20;   /* beyond the card's 16 MiB */
    uint32_t w[64];
    assert(gpuhist_trident_xp_fill_words(&t, 1, 0, 0, 0, 1, 1, w, 64) == -EINVAL);
    free(big);
    printf("XP round 5: 32-bit Z as z x 0xffffffff (fill and triangles agree), 2D fills at 4, 9.75 and 16 MiB - 4 KiB "
           "(%u fill commands) with 3D bases still below 8 MiB PASS\n", fills);
}

/* ---- fx-tridentxp round 5: the XP texture unit ---------------------------------------------------------- */
static uint32_t tx[4096], txm[4096];
/* A w x h level of `format` at heap offset `off`: texel (x, y) = a distinct pattern per format. */
static uint32_t texel_value(unsigned format, unsigned x, unsigned y, unsigned level)
{
    const unsigned i = (y * 7 + x * 3 + level * 5) & 15;
    switch (format) {
    case TRIDENT_XP_TEX_ARGB4444: return (i | 8) << 12 | i << 8 | (15 - i) << 4 | (i ^ 5);
    case TRIDENT_XP_TEX_RGB565: return (i * 2) << 11 | (63 - i * 4) << 5 | (i ^ 9);
    case TRIDENT_XP_TEX_ARGB1555: return (i & 1) << 15 | (i * 2) << 10 | (31 - i) << 5 | (i ^ 3);
    case TRIDENT_XP_TEX_AL88: return (i * 16 + 15) << 8 | (255 - i * 16);
    default: return i * 16 + 8;   /* A8, L8, I8 */
    }
}
static void put_levels(const struct gpuhist_trident_xp_texture *x)
{
    const unsigned bpt = gpuhist_trident_xp_texel_bytes(x->format);
    for (unsigned l = 0; l < x->levels; ++l) {
        const unsigned lw = 1u << (x->log2_width > l ? x->log2_width - l : 0), lh = 1u << (x->log2_height > l ? x->log2_height - l : 0);
        for (unsigned y = 0; y < lh; ++y) for (unsigned xx = 0; xx < lw; ++xx) {
            const uint32_t v = texel_value(x->format, xx, y, l);
            memcpy(model.vram + x->base[l] + (y * lw + xx) * bpt, &v, bpt);
        }
    }
}
static struct gpuhist_trident_binding tex_binding(unsigned cpp)
{
    struct gpuhist_trident_binding b = binding(cpp, cpp);
    b.texture = (struct gpuhist_trident_surface){3, 5, TEXHEAP, TEXBYTES, 0, 0};
    return b;
}
static struct gpuhist_trident_xp_texture make_tex(unsigned format, unsigned env, unsigned lw, unsigned lh, unsigned mip)
{
    struct gpuhist_trident_xp_texture x = {.format = format, .env = env, .log2_width = lw, .log2_height = lh,
        .levels = mip ? (lw > lh ? lw : lh) + 1 : 1, .mipmap = mip};
    unsigned at = TEXHEAP;
    for (unsigned l = 0; l < x.levels; ++l) {
        x.base[l] = at;
        const unsigned w = 1u << (lw > l ? lw - l : 0), h = 1u << (lh > l ? lh - l : 0);
        at += (w * h * gpuhist_trident_xp_texel_bytes(format) + 15) & ~15u;
    }
    return x;
}
/* The GL result of one nearest texel under an environment (OpenGL 1.1 table 3.18), fragment colour f (ARGB). */
static uint32_t gl_env(unsigned format, unsigned env, uint32_t t, uint32_t f)
{
    unsigned A = 255, R, G, B;
    switch (format) {
    case TRIDENT_XP_TEX_ARGB4444: A = (t >> 12) * 17; R = (t >> 8 & 15) * 17; G = (t >> 4 & 15) * 17; B = (t & 15) * 17; break;
    case TRIDENT_XP_TEX_RGB565: R = (t >> 11) * 255 / 31; G = (t >> 5 & 63) * 255 / 63; B = (t & 31) * 255 / 31; break;
    case TRIDENT_XP_TEX_ARGB1555: A = (t >> 15) * 255; R = (t >> 10 & 31) * 255 / 31; G = (t >> 5 & 31) * 255 / 31; B = (t & 31) * 255 / 31; break;
    case TRIDENT_XP_TEX_A8: A = t; R = G = B = 0; break;
    case TRIDENT_XP_TEX_L8: R = G = B = t; break;
    case TRIDENT_XP_TEX_AL88: A = t >> 8; R = G = B = t & 255; break;
    default: A = R = G = B = t;
    }
    const unsigned T[4] = {A, R, G, B}, F[4] = {f >> 24, f >> 16 & 255, f >> 8 & 255, f & 255};
    const int alpha = format != TRIDENT_XP_TEX_RGB565 && format != TRIDENT_XP_TEX_L8, colour = format != TRIDENT_XP_TEX_A8;
    unsigned o[4];
    for (unsigned q = 1; q < 4; ++q)
        o[q] = env == TRIDENT_XP_ENV_MODULATE ? (colour ? (T[q] * F[q] + 127) / 255 : F[q]) :
               env == TRIDENT_XP_ENV_REPLACE ? T[q] : (alpha ? (F[q] * (255 - T[0]) + T[q] * T[0] + 127) / 255 : T[q]);
    o[0] = env == TRIDENT_XP_ENV_DECAL || !alpha ? F[0] : env == TRIDENT_XP_ENV_REPLACE ? T[0] : (T[0] * F[0] + 127) / 255;
    return o[0] << 24 | o[1] << 16 | o[2] << 8 | o[3];
}
static void round5_texture(void)
{
    unsigned refused = 0, accepted = 0, cases = 0, swept = 0;
    static const unsigned envs[3] = {TRIDENT_XP_ENV_MODULATE, TRIDENT_XP_ENV_DECAL, TRIDENT_XP_ENV_REPLACE};
    const uint32_t frag = 0xc0a06040u;
    for (unsigned format = 0; format < TRIDENT_XP_TEX_FORMATS; ++format) for (unsigned e = 0; e < 3; ++e) {
        const unsigned env = envs[e];
        struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(format, env, 3, 2, 0)};
        struct gpuhist_trident_target t = target(4, 4);
        const int admitted = !(env == TRIDENT_XP_ENV_DECAL && format != TRIDENT_XP_TEX_ARGB4444 &&
                               format != TRIDENT_XP_TEX_RGB565 && format != TRIDENT_XP_TEX_ARGB1555) &&
                             !(env == TRIDENT_XP_ENV_REPLACE && format == TRIDENT_XP_TEX_A8);
        /* an 8 x 4 texture once over a 32 x 16 rectangle (two triangles): texel (x / 4, y / 4) per pixel */
        const struct gpuhist_trident_vertex v0[3] = {{0, 0, 0, frag}, {32, 0, 0, frag}, {0, 16, 0, frag}};
        const struct gpuhist_trident_vertex v1[3] = {{32, 0, 0, frag}, {32, 16, 0, frag}, {0, 16, 0, frag}};
        const struct gpuhist_trident_xp_texcoord c0[3] = {{1, 0, 0, 0, 0}, {1, 1, 0, 0, 0}, {1, 0, 1, 0, 0}},
            c1[3] = {{1, 1, 0, 0, 0}, {1, 1, 1, 0, 0}, {1, 0, 1, 0, 0}};
        int k = gpuhist_trident_xp_tex_words(&t, &st, v0, c0, NULL, tx, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        if (!admitted) { assert(k == -EINVAL); continue; }
        assert(k == 12 + 104 + 2 + 3 * 6);
        int k2 = gpuhist_trident_xp_tex_words(&t, &st, v1, c1, NULL, tx + k, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k2 == k);
        const unsigned n = (unsigned)(k + k2);
        struct gpuhist_trident_binding b = tex_binding(4);
        assert(!gpuhist_trident_xp_verify(&b, tx, n));
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, tx, n) && model.triangles == 2 && model.texels > 400 && !model.unsupported);
        assert(model.tex_lo >= TEXHEAP && model.tex_hi <= TEXHEAP + 8 * 4 * gpuhist_trident_xp_texel_bytes(format));
        for (unsigned y = 1; y < 15; y += 3) for (unsigned x = 1; x < 31; x += 3) {
            const uint32_t want = gl_env(format, env, texel_value(format, x / 4, y / 4, 0), frag), got = pixel(4, FRONT, x, y);
            for (unsigned sh = 0; sh < 32; sh += 8) assert(abs((int)(want >> sh & 255) - (int)(got >> sh & 255)) <= 2);
        }
        ++cases;
        /* the record without the heap, with a level outside it, or with a non-vendor environment word: refused */
        struct gpuhist_trident_binding nb = b; nb.texture.bytes = 0;
        assert(gpuhist_trident_xp_verify(&nb, tx, n) == -EINVAL);
        nb = b; nb.texture.offset += 16; nb.texture.bytes -= 16;
        assert(gpuhist_trident_xp_verify(&nb, tx, n) == -EINVAL);
        nb = b; nb.texture.generation = 6;
        assert(gpuhist_trident_xp_verify(&nb, tx, n) == -EINVAL);
        memcpy(txm, tx, n * 4); txm[12 + 5] ^= 0x10;                      /* 0x2d04 */
        assert(gpuhist_trident_xp_verify(&b, txm, n) == -EINVAL);
        if (format == TRIDENT_XP_TEX_RGB565 && env == TRIDENT_XP_ENV_MODULATE) {
            /* single-bit sweep of one textured record: refused, or replayed with writes inside the planes and texel
             * reads inside the heap */
            for (unsigned i = 0; i < (unsigned)k; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
                memcpy(txm, tx, (size_t)k * 4);
                txm[i] ^= 1u << bit;
                int r = gpuhist_trident_xp_verify(&b, txm, (unsigned)k);
                if (r) { assert(r == -EINVAL); ++refused; continue; }
                ++accepted;
                reset_model(); put_levels(&st.tex);
                assert(!submit(&b, txm, (unsigned)k) && !model.unsupported);
                assert(outside_clean(4, 4) && (!model.texels || (model.tex_lo >= TEXHEAP && model.tex_hi <= TEXHEAP + TEXBYTES)));
            }
            swept = 1;
        }
    }
    assert(swept);
    /* mipmaps: a 16 x 16 chain minified onto 4 x 4 pixels reads level 2 (nearest-mipmap-nearest), level 0 at 1:1 */
    for (unsigned mag = 0; mag < 2; ++mag) {
        struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(TRIDENT_XP_TEX_RGB565, TRIDENT_XP_ENV_REPLACE, 4, 4,
                                                                          TRIDENT_XP_MIP_NEAREST)};
        st.tex.magnify_linear = mag;
        struct gpuhist_trident_target t = target(2, 2);
        struct gpuhist_trident_binding b = tex_binding(2);
        const float size = mag ? 16.f : 4.f;
        const struct gpuhist_trident_vertex v[3] = {{0, 0, 0, 0xffffffffu}, {2 * size, 0, 0, 0xffffffffu}, {0, 2 * size, 0, 0xffffffffu}};
        const struct gpuhist_trident_xp_texcoord c[3] = {{1, 0, 0, 0, 0}, {1, 2, 0, 0, 0}, {1, 0, 2, 0, 0}};
        int k = gpuhist_trident_xp_tex_words(&t, &st, v, c, NULL, tx, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k > 0 && !gpuhist_trident_xp_verify(&b, tx, (unsigned)k));
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, tx, (unsigned)k) && model.texels);
        const unsigned level = mag ? 0 : 2;
        assert(model.tex_lo >= st.tex.base[level] && model.tex_hi <= st.tex.base[level] + (16u >> level) * (16u >> level) * 2);
        /* a chain with a missing level, or levels beyond the chain: refused by builder and verifier */
        struct gpuhist_trident_xp_state bad = st; bad.tex.levels = 4;
        assert(gpuhist_trident_xp_tex_words(&t, &bad, v, c, NULL, txm, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX) == -EINVAL);
        memcpy(txm, tx, (size_t)k * 4);
        txm[12 + 2 * 14 + 1] = 0;                                          /* level-4 base -> 0 with its fields kept */
        assert(gpuhist_trident_xp_verify(&b, txm, (unsigned)k) == -EINVAL);
    }
    /* textured strips: continuation vertices carry W, U, V */
    {
        struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(TRIDENT_XP_TEX_ARGB4444, TRIDENT_XP_ENV_MODULATE, 2, 2, 0)};
        struct gpuhist_trident_target t = target(2, 2);
        struct gpuhist_trident_binding b = tex_binding(2);
        const struct gpuhist_trident_vertex v[5] = {{0, 0, 0, 0xffffffffu}, {0, 20, 0, 0xffffffffu}, {20, 0, 0, 0xffffffffu},
                                                    {20, 20, 0, 0xffffffffu}, {40, 0, 0, 0xffffffffu}};
        const struct gpuhist_trident_xp_texcoord c[5] = {{1, 0, 0, 0, 0}, {1, 0, 1, 0, 0}, {1, 1, 0, 0, 0}, {1, 1, 1, 0, 0}, {1, 2, 0, 0, 0}};
        int k = gpuhist_trident_xp_tex_strip_words(&t, &st, v, c, NULL, 5, 0, tx, 1024);
        assert(k == 12 + 104 + 2 + 3 * 6 + 2 * 7 && !gpuhist_trident_xp_verify(&b, tx, (unsigned)k));
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, tx, (unsigned)k) && model.triangles == 3 && model.continuations == 2 && model.texels > 500);
        assert(gpuhist_trident_xp_strip_words(&t, &st, v, NULL, 5, 0, tx, 1024) == -EINVAL);   /* coordinates required */
        assert(gpuhist_trident_xp_prim_words(&t, &st, TRIDENT_XP_TRIANGLE, v, NULL, tx, 1024) == -EINVAL);
    }
    printf("XP round 5 texture unit: %u environment x format cases (MODULATE/DECAL/REPLACE, 4444/565/1555/A8/L8/A8L8/I8) "
           "= GL table 3.18 on the chip model, heap/generation/word refusals, mipmap level selection, textured strips; "
           "sweep %u refused / %u accepted with writes in the planes and texel reads in the heap PASS\n",
           cases, refused, accepted);
}


/* ---- fx-tridentxp round 6 ----------------------------------------------------------------------------------- */
/* lead decision 3: the texture blocks once per state change and submission (C:texture, texquad:); BLEND with the
 * environment colour (texenvcolor:); GL_CLAMP (tex:..:0x2900:..); lead decision 4: triangles at the vendor's
 * positions, half a pixel below GL's (C:triangle). */
static uint32_t r6[4096], r6m[4096];
static void round6(void)
{
    unsigned refused = 0, accepted = 0;
    const uint32_t frag = 0xc0a06040u;
    const struct gpuhist_trident_vertex v0[3] = {{-.5f, -.5f, 0, frag}, {31.5f, -.5f, 0, frag}, {-.5f, 15.5f, 0, frag}};
    const struct gpuhist_trident_vertex v1[3] = {{31.5f, -.5f, 0, frag}, {31.5f, 15.5f, 0, frag}, {-.5f, 15.5f, 0, frag}};
    const struct gpuhist_trident_xp_texcoord c0[3] = {{1, 0, 0, 0, 0}, {1, 1, 0, 0, 0}, {1, 0, 1, 0, 0}},
        c1[3] = {{1, 1, 0, 0, 0}, {1, 1, 1, 0, 0}, {1, 0, 1, 0, 0}};
    /* 1. the texture load once: a quad as a full textured record and a resident one; the resident record alone, or
     *    after a stream that loaded nothing, is refused; the image equals the two full records' */
    {
        struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(TRIDENT_XP_TEX_RGB565, TRIDENT_XP_ENV_MODULATE, 3, 2, 0)};
        struct gpuhist_trident_target t = target(4, 4);
        struct gpuhist_trident_binding b = tex_binding(4);
        int k = gpuhist_trident_xp_tex_words(&t, &st, v0, c0, NULL, r6, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k == 12 + 104 + 2 + 3 * 6);
        struct gpuhist_trident_xp_state rs = st; rs.texture_resident = 1;
        int k2 = gpuhist_trident_xp_tex_words(&t, &rs, v1, c1, NULL, r6 + k, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k2 == 12 + 2 + 3 * 6);
        const unsigned n = (unsigned)(k + k2);
        assert(!gpuhist_trident_xp_verify(&b, r6, n));
        assert(gpuhist_trident_xp_verify(&b, r6 + k, (unsigned)k2) == -EINVAL);           /* nothing loaded */
        assert(gpuhist_trident_xp_record_words(&b, r6 + k, (unsigned)k2) == -EINVAL);     /* one record: stateless */
        assert(gpuhist_trident_xp_record_words(&b, r6, n) == k);
        /* an untextured record and a fill in between keep the load; a stream that starts with the resident record
         * does not inherit another stream's load */
        uint32_t plain[GPUHIST_TRIDENT_XP_RECORD_MAX];
        struct gpuhist_trident_xp_state ps = {0};
        int kp = gpuhist_trident_xp_scene_words(&t, &ps, tri, plain, GPUHIST_TRIDENT_XP_RECORD_MAX);
        int kf = gpuhist_trident_xp_fill_words(&t, 0, 0, 0, 0, 4, 4, r6m, 64);
        assert(kp > 0 && kf == 22);
        memcpy(txm, r6, (size_t)k * 4);
        memcpy(txm + k, plain, (size_t)kp * 4);
        memcpy(txm + k + kp, r6m, 22 * 4);
        memcpy(txm + k + kp + 22, r6 + k, (size_t)k2 * 4);
        assert(!gpuhist_trident_xp_verify(&b, txm, n + (unsigned)kp + 22));
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, r6, n) && model.triangles == 2 && !model.unsupported);
        static unsigned char once[W * H * 4];
        memcpy(once, model.vram + FRONT, sizeof(once));
        int f2 = gpuhist_trident_xp_tex_words(&t, &st, v1, c1, NULL, r6m, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(f2 == k);
        memcpy(txm, r6, (size_t)k * 4); memcpy(txm + k, r6m, (size_t)f2 * 4);
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, txm, (unsigned)(k + f2)) && !memcmp(once, model.vram + FRONT, sizeof(once)));
        /* lead decision 4: GL pixel (x, y) is sampled at the vendor's (x, y): the 32 x 16 quad covers exactly
         * pixels 0..31 x 0..15 */
        unsigned lit = 0;
        for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x)
            if (pixel(4, FRONT, x, y)) { ++lit; assert(x < 32 && y < 16); }
        assert(lit >= 32 * 16 - 32 - 16 && lit <= 32 * 16);   /* the shared diagonal and outer edges: no silicon rule */
        /* single-bit sweep over [full][resident] */
        for (unsigned i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
            memcpy(r6m, r6, n * 4);
            r6m[i] ^= 1u << bit;
            int e = gpuhist_trident_xp_verify(&b, r6m, n);
            if (e) { assert(e == -EINVAL); ++refused; continue; }
            ++accepted;
            reset_model(); put_levels(&st.tex);
            assert(!submit(&b, r6m, n) && !model.unsupported);
            assert(outside_clean(4, 4) && (!model.texels || (model.tex_lo >= TEXHEAP && model.tex_hi <= TEXHEAP + TEXBYTES)));
        }
    }
    /* 2. BLEND (4444, 1555, 565, L8; round 7: A8L8 and I8 with the vendor's fragment alpha; not A8) = GL table 3.18
     *    colour with the environment colour, 16 and 32 bpp */
    unsigned blends = 0;
    for (unsigned cpp = 2; cpp <= 4; cpp += 2)
        for (unsigned format = 0; format < TRIDENT_XP_TEX_FORMATS; ++format) {
            struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(format, TRIDENT_XP_ENV_BLEND, 3, 2, 0)};
            const unsigned ec[4] = {0x99, 0x1a, 0xe6, 0x54};   /* A, R, G, B: texenvcolor:0.1:0.9:0.33:0.6 at 32 bpp */
            st.tex.env_colour = cpp == 4 ? ec[0] << 24 | ec[1] << 16 | ec[2] << 8 | ec[3] : 0x9903390au;
            struct gpuhist_trident_target t = target(cpp, cpp);
            int k = gpuhist_trident_xp_tex_words(&t, &st, v0, c0, NULL, r6, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
            /* round 7: A8L8 and I8 with the vendor's own words (fragment alpha); A8 stays refused (the glue sends
             * GL's equal MODULATE record) */
            const int admitted = format != TRIDENT_XP_TEX_A8;
            const int frag_alpha = format == TRIDENT_XP_TEX_AL88 || format == TRIDENT_XP_TEX_I8;
            if (!admitted) { assert(k == -EINVAL); continue; }
            assert(k > 0 && r6[12 + 7] == st.tex.env_colour && r6[12 + 15] == st.tex.env_colour);   /* 0x2d08, 0x2d2c */
            struct gpuhist_trident_binding b = tex_binding(cpp);
            assert(!gpuhist_trident_xp_verify(&b, r6, (unsigned)k));
            memcpy(r6m, r6, (size_t)k * 4); r6m[12 + 15] ^= 1;                    /* 0x2d2c != 0x2d08 */
            assert(gpuhist_trident_xp_verify(&b, r6m, (unsigned)k) == -EINVAL);
            reset_model(); put_levels(&st.tex);
            assert(!submit(&b, r6, (unsigned)k) && model.texels > 100 && !model.unsupported);
            /* the engine's colour: 32 bpp exact bytes, 16 bpp R5 G6 B5 (the vendor's encoding) */
            const double Cc[3] = {cpp == 4 ? ec[1] : 3 * 255 / 31., cpp == 4 ? ec[2] : 57 * 255 / 63., cpp == 4 ? ec[3] : 10 * 255 / 31.};
            for (unsigned y = 1; y < 15; y += 4) for (unsigned x = 1; x < 15 - y; x += 4) {
                const uint32_t tv = texel_value(format, x / 4, y / 4, 0);
                const uint32_t tex_rgba = gl_env(format, TRIDENT_XP_ENV_REPLACE, tv, 0xff000000u);   /* the texel */
                const unsigned F[4] = {frag >> 24, frag >> 16 & 255, frag >> 8 & 255, frag & 255};
                unsigned want[4];
                const unsigned Ta = format == TRIDENT_XP_TEX_RGB565 || format == TRIDENT_XP_TEX_L8 ? 255 : tex_rgba >> 24;
                want[0] = frag_alpha ? F[0] : (F[0] * Ta + 127) / 255;
                for (unsigned q = 1; q < 4; ++q) {
                    const unsigned Tq = tex_rgba >> (24 - 8 * q) & 255;
                    want[q] = (unsigned)floor((F[q] * (255 - Tq) + Cc[q - 1] * Tq) / 255 + .5);
                }
                const uint32_t got = pixel(cpp, FRONT, x, y);
                if (cpp == 4) for (unsigned q = 0; q < 4; ++q) assert(abs((int)want[q] - (int)(got >> (24 - 8 * q) & 255)) <= 2);
                else {
                    assert(abs((int)(want[1] * 31 + 127) / 255 - (int)(got >> 11)) <= 1);
                    assert(abs((int)(want[2] * 63 + 127) / 255 - (int)(got >> 5 & 63)) <= 1);
                    assert(abs((int)(want[3] * 31 + 127) / 255 - (int)(got & 31)) <= 1);
                }
            }
            ++blends;
        }
    /* MODULATE keeps the environment colour in 0x2d08 only (texenvcolor: with MODULATE) */
    {
        struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(TRIDENT_XP_TEX_ARGB4444, TRIDENT_XP_ENV_MODULATE, 3, 2, 0)};
        st.tex.env_colour = 0xff082017u;
        struct gpuhist_trident_target t = target(2, 2);
        struct gpuhist_trident_binding b = tex_binding(2);
        int k = gpuhist_trident_xp_tex_words(&t, &st, v0, c0, NULL, r6, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k > 0 && r6[12 + 7] == 0xff082017u && r6[12 + 15] == 0 && !gpuhist_trident_xp_verify(&b, r6, (unsigned)k));
        r6[12 + 15] = 0xff082017u;
        assert(gpuhist_trident_xp_verify(&b, r6, (unsigned)k) == -EINVAL);
    }
    /* 3. GL_CLAMP: 0x2d00 bits 1 (s) and 4 (t); texture coordinates 0..2 over the quad show the edge texels */
    unsigned clamps = 0;
    for (unsigned cs = 0; cs < 2; ++cs) for (unsigned ct = 0; ct < 2; ++ct) {
        struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(TRIDENT_XP_TEX_RGB565, TRIDENT_XP_ENV_REPLACE, 3, 2, 0)};
        st.tex.clamp_s = cs; st.tex.clamp_t = ct;
        struct gpuhist_trident_target t = target(2, 2);
        struct gpuhist_trident_binding b = tex_binding(2);
        const struct gpuhist_trident_xp_texcoord d0[3] = {{1, 0, 0, 0, 0}, {1, 2, 0, 0, 0}, {1, 0, 2, 0, 0}},
            d1[3] = {{1, 2, 0, 0, 0}, {1, 2, 2, 0, 0}, {1, 0, 2, 0, 0}};
        int k = gpuhist_trident_xp_tex_words(&t, &st, v0, d0, NULL, r6, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        int k2 = gpuhist_trident_xp_tex_words(&t, &st, v1, d1, NULL, r6 + k, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k > 0 && k2 == k && (r6[12 + 1] & 0xff) == (0x09u | cs << 1 | ct << 4));
        assert(!gpuhist_trident_xp_verify(&b, r6, (unsigned)(k + k2)));
        memcpy(r6m, r6, (size_t)k * 4); r6m[12 + 1] |= 0x04;                  /* an unknown low-byte bit */
        assert(gpuhist_trident_xp_verify(&b, r6m, (unsigned)k) == -EINVAL);
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, r6, (unsigned)(k + k2)));
        /* pixel (20, 10) samples s = 20.5 / 16, t = 10.5 / 8: texel (2, 1) repeated, (7, 3) clamped to the edge */
        const uint32_t got = pixel(2, FRONT, 20, 10), want = texel_value(TRIDENT_XP_TEX_RGB565, cs ? 7 : 2, ct ? 3 : 1, 0);
        if (got != want) {
            fprintf(stderr, "clamp cs=%u ct=%u got %04x want %04x;", cs, ct, got, want);
            for (unsigned yy = 0; yy < 8; ++yy) for (unsigned xx = 0; xx < 8; ++xx)
                if (texel_value(TRIDENT_XP_TEX_RGB565, xx, yy, 0) == got) fprintf(stderr, " texel(%u,%u)", xx, yy);
            fprintf(stderr, "\n");
        }
        assert(got == want);
        ++clamps;
    }
    /* GL_CLAMP with a linear minification filter: 0x2d10 bits 15 (s) / 14 (t) in both blocks, nothing else */
    {
        struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(TRIDENT_XP_TEX_RGB565, TRIDENT_XP_ENV_REPLACE, 3, 2, 0)};
        st.tex.clamp_s = 1; st.tex.minify_linear = 1;
        struct gpuhist_trident_target t = target(2, 2);
        struct gpuhist_trident_binding b = tex_binding(2);
        int k = gpuhist_trident_xp_tex_words(&t, &st, v0, c0, NULL, r6, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k > 0 && r6[12 + 11] == 0xc0008000u && r6[12 + 91] == 0xc0008000u);   /* 0x2d10 of blocks 1 and 2 */
        assert(!gpuhist_trident_xp_verify(&b, r6, (unsigned)k));
        r6[12 + 11] |= 0x4000u; r6[12 + 91] |= 0x4000u;                           /* t not clamped */
        assert(gpuhist_trident_xp_verify(&b, r6, (unsigned)k) == -EINVAL);
        st.tex.minify_linear = 0;
        k = gpuhist_trident_xp_tex_words(&t, &st, v0, c0, NULL, r6, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k > 0 && r6[12 + 11] == 0xc0000000u);
        r6[12 + 11] |= 0x8000u; r6[12 + 91] |= 0x8000u;                           /* nearest minification */
        assert(gpuhist_trident_xp_verify(&b, r6, (unsigned)k) == -EINVAL);
    }
    /* 4. placement bounds: -0.5 - 2^-11 admitted on triangles and strips, not below; lines and points keep >= 0 */
    {
        struct gpuhist_trident_target t = target(2, 2);
        struct gpuhist_trident_binding b = binding(2, 2);
        struct gpuhist_trident_xp_state st = {0};
        const float m = GPUHIST_TRIDENT_XP_TRI_MIN;
        struct gpuhist_trident_vertex v[3] = {{m, m, 0, frag}, {20, m, 0, frag}, {m, 20, 0, frag}};
        int k = gpuhist_trident_xp_scene_words(&t, &st, v, r6, GPUHIST_TRIDENT_XP_RECORD_MAX);
        assert(k > 0 && !gpuhist_trident_xp_verify(&b, r6, (unsigned)k));
        const float below = GPUHIST_TRIDENT_XP_TRI_MIN - 1.f / 4096;
        uint32_t bits; memcpy(&bits, &below, 4);
        r6[14] = bits;                                                         /* first vertex x */
        assert(gpuhist_trident_xp_verify(&b, r6, (unsigned)k) == -EINVAL);
        v[0].x = below;
        assert(gpuhist_trident_xp_scene_words(&t, &st, v, r6, GPUHIST_TRIDENT_XP_RECORD_MAX) == -EINVAL);
        struct gpuhist_trident_vertex l[2] = {{-.5f, 4, 0, frag}, {20, 4, 0, frag}};
        assert(gpuhist_trident_xp_prim_words(&t, &st, TRIDENT_XP_LINE, l, NULL, r6, 64) == -EINVAL);
        l[0].x = 0;
        k = gpuhist_trident_xp_prim_words(&t, &st, TRIDENT_XP_LINE, l, NULL, r6, 64);
        assert(k > 0);
        const float half = -.5f; memcpy(&bits, &half, 4);
        r6[14] = bits;
        assert(gpuhist_trident_xp_verify(&b, r6, (unsigned)k) == -EINVAL);   /* a line vertex below 0 */
    }
    printf("XP round 6: texture blocks once per submission (resident records refused without a verified load in the "
           "stream, image identical), %u BLEND cases = GL table 3.18 with the vendor's colour encodings, %u GL_CLAMP "
           "cases, -0.5 triangle placement; sweep %u refused / %u accepted with writes in the planes and texel reads "
           "in the heap PASS\n", blends, clamps, refused, accepted);
}

/* ---- fx-tridentxp round 7 ----------------------------------------------------------------------------------- */
/* tline:, tpoint: (textured lines and points, the triangle's vertex layout), enable:0x0B24 with tline: (a stippled
 * textured line), ps:N,point: and ps:3,tpoint: (a wide point as the vendor's grid of one-pixel points). */
static uint32_t r7[4096], r7m[4096];
static unsigned sweep7(const struct gpuhist_trident_binding *b, const struct gpuhist_trident_xp_texture *tex,
                       unsigned n, unsigned cpp, unsigned *refused)
{
    unsigned accepted = 0;
    assert(n <= sizeof(r7m) / 4 && !gpuhist_trident_xp_verify(b, r7, n));
    for (unsigned i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
        memcpy(r7m, r7, n * 4);
        r7m[i] ^= 1u << bit;
        int e = gpuhist_trident_xp_verify(b, r7m, n);
        if (e) { assert(e == -EINVAL); ++*refused; continue; }
        ++accepted;
        reset_model(); if (tex) put_levels(tex);
        assert(!submit(b, r7m, n) && !model.unsupported);
        assert(outside_clean(cpp, cpp) && (!model.texels || (model.tex_lo >= TEXHEAP && model.tex_hi <= TEXHEAP + TEXBYTES)));
    }
    return accepted;
}
static void round7(void)
{
    unsigned refused = 0, accepted = 0, lines = 0, points = 0;
    const uint32_t frag = 0xffffffffu;
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) {
        struct gpuhist_trident_target t = target(cpp, cpp);
        struct gpuhist_trident_binding b = tex_binding(cpp);
        struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(TRIDENT_XP_TEX_RGB565, TRIDENT_XP_ENV_REPLACE, 3, 2, 0)};
        /* 1. a textured line 0..32 on row 4, s 0 -> 1, t 0.6: texel (k / 4, 2) at pixel k */
        const struct gpuhist_trident_vertex l[2] = {{0, 4, 0, frag}, {32, 4, 0, frag}};
        struct gpuhist_trident_xp_texcoord lc[2] = {{1, 0, .6f, 0, 0}, {1, 1, .6f, 0, 0}};
        int k = gpuhist_trident_xp_tex_prim_words(&t, &st, TRIDENT_XP_LINE, l, lc, NULL, r7, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k == 12 + 104 + 2 + 2 * 6 && r7[12 + 104] == 0xffc36c10u && r7[12 + 105] == 0xffe88081u);
        assert(gpuhist_trident_xp_prim_words(&t, &st, TRIDENT_XP_LINE, l, NULL, r7m, 256) == -EINVAL);   /* no coords */
        assert(!gpuhist_trident_xp_verify(&b, r7, (unsigned)k));
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, r7, (unsigned)k) && model.lines == 1 && model.texels == 32 && !model.unsupported);
        for (unsigned x = 0; cpp == 2 && x < 32; ++x)   /* REPLACE on 565 at 16 bpp: the texel's bits */
            assert(pixel(2, FRONT, x, 4) == texel_value(TRIDENT_XP_TEX_RGB565, x / 4, 2, 0));
        if (cpp == 2) ++lines;
        /* perspective along the line (W 1 -> 0.25): at the middle s = 0.125 / 0.625 = 0.2, texel 1 */
        lc[1].w = .25f;
        k = gpuhist_trident_xp_tex_prim_words(&t, &st, TRIDENT_XP_LINE, l, lc, NULL, r7, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k > 0 && !gpuhist_trident_xp_verify(&b, r7, (unsigned)k));
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, r7, (unsigned)k));
        if (cpp == 2) assert(pixel(2, FRONT, 16, 4) == texel_value(TRIDENT_XP_TEX_RGB565, 1, 2, 0));
        /* a W of zero or a NaN coordinate is refused by builder and verifier */
        lc[1].w = 0;
        assert(gpuhist_trident_xp_tex_prim_words(&t, &st, TRIDENT_XP_LINE, l, lc, NULL, r7m, 256) == -EINVAL);
        lc[1].w = 1;
        /* 2. a stippled textured line (the vendor's 0x2c04 bits 11, 8, 10 and draw bit 20) */
        struct gpuhist_trident_xp_state ss = st;
        ss.line_stipple = 1; ss.stipple_reset = 1; ss.stipple_factor = 1; ss.stipple_pattern = 0x00ff;
        k = gpuhist_trident_xp_tex_prim_words(&t, &ss, TRIDENT_XP_LINE, l, lc, NULL, r7, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k > 0 && (r7[11] & 0xd00u) == 0xd00u && r7[k - 13] == 0xfff88081u);
        assert(!gpuhist_trident_xp_verify(&b, r7, (unsigned)k));
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, r7, (unsigned)k) && model.stipple_skips == 16 && model.texels == 16);
        if (cpp == 2) ++lines;
        /* 3. a textured point: s 0.3, t 0.6 -> texel (2, 2) */
        const struct gpuhist_trident_vertex pt = {10, 20, 0, frag};
        const struct gpuhist_trident_xp_texcoord pc = {.5f, .3f, .6f, 0, 0};
        k = gpuhist_trident_xp_tex_prim_words(&t, &st, TRIDENT_XP_POINT, &pt, &pc, NULL, r7, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k == 12 + 104 + 2 + 6 && r7[12 + 104] == 0xffc36c00u);
        assert(!gpuhist_trident_xp_verify(&b, r7, (unsigned)k));
        reset_model(); put_levels(&st.tex);
        assert(!submit(&b, r7, (unsigned)k) && model.points == 1 && model.texels == 1);
        if (cpp == 2) { assert(pixel(2, FRONT, 10, 20) == texel_value(TRIDENT_XP_TEX_RGB565, 2, 2, 0)); ++points; }
        /* 4. wide points: the vendor's grid, n x n one-pixel points from the top-left pixel, rows then columns */
        for (unsigned n = 1; n <= GPUHIST_TRIDENT_XP_POINT_SIZE_MAX; ++n) {
            struct gpuhist_trident_xp_state ps = {0};
            const struct gpuhist_trident_vertex o = {20, 30, 0, 0xff00ff00u};
            k = gpuhist_trident_xp_point_grid_words(&t, &ps, &o, NULL, NULL, n, r7, GPUHIST_TRIDENT_XP_POINT_GRID_MAX);
            assert(k == 12 + (int)(n * n) * 5);
            /* point 1 of the grid is (21, 30) for n > 1, point n is (20, 31): ps:2,point: order */
            if (n > 1) { float x; memcpy(&x, &r7[12 + 5 + 2], 4); assert(x == 21.f && r7[12 + 5] == 0xffc32000u); }
            assert(!gpuhist_trident_xp_verify(&b, r7, (unsigned)k));
            reset_model();
            assert(!submit(&b, r7, (unsigned)k) && model.points == n * n);
            unsigned lit = 0;
            for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x)
                if (pixel(cpp, FRONT, x, y)) { ++lit; assert(x >= 20 && x < 20 + n && y >= 30 && y < 30 + n); }
            assert(lit == n * n);
            ++points;
        }
        /* a textured grid: every point the same texel; with Z and fog the same words per point */
        {
            struct gpuhist_trident_xp_state ps = st;
            const struct gpuhist_trident_vertex o = {40, 10, 0, frag};
            k = gpuhist_trident_xp_point_grid_words(&t, &ps, &o, &pc, NULL, 3, r7, GPUHIST_TRIDENT_XP_POINT_GRID_MAX);
            assert(k == 12 + 104 + 9 * 8 && !gpuhist_trident_xp_verify(&b, r7, (unsigned)k));
            reset_model(); put_levels(&st.tex);
            assert(!submit(&b, r7, (unsigned)k) && model.texels == 9);
            if (cpp == 2)
                for (unsigned y = 10; y < 13; ++y) for (unsigned x = 40; x < 43; ++x)
                    assert(pixel(2, FRONT, x, y) == texel_value(TRIDENT_XP_TEX_RGB565, 2, 2, 0));
            accepted += sweep7(&b, &st.tex, (unsigned)k, cpp, &refused);
            /* refusals: a continuation with another format word or draw word, a 65th point, a grid past the window */
            memcpy(r7m, r7, (size_t)k * 4); r7m[12 + 104 + 8] ^= 0x8000u;      /* second point's format with Z */
            assert(gpuhist_trident_xp_verify(&b, r7m, (unsigned)k) == -EINVAL);
            memcpy(r7m, r7, (size_t)k * 4); r7m[12 + 104 + 9] = 0xffe88081u;   /* second point's draw: a line's */
            assert(gpuhist_trident_xp_verify(&b, r7m, (unsigned)k) == -EINVAL);
            struct gpuhist_trident_xp_state us = {0};
            const struct gpuhist_trident_vertex o8 = {0, 0, 0, frag};
            int k8 = gpuhist_trident_xp_point_grid_words(&t, &us, &o8, NULL, NULL, 8, r7m, GPUHIST_TRIDENT_XP_POINT_GRID_MAX);
            assert(k8 == 12 + 64 * 5 && !gpuhist_trident_xp_verify(&b, r7m, (unsigned)k8));
            memcpy(r7m + k8, r7m + k8 - 5, 5 * 4);                               /* point 65 */
            assert(gpuhist_trident_xp_verify(&b, r7m, (unsigned)k8 + 5) == -EINVAL);
            const struct gpuhist_trident_vertex edge = {W - 2, 0, 0, frag};
            assert(gpuhist_trident_xp_point_grid_words(&t, &us, &edge, NULL, NULL, 4, r7m, GPUHIST_TRIDENT_XP_POINT_GRID_MAX) == -EINVAL);
            assert(gpuhist_trident_xp_point_grid_words(&t, &us, &o8, NULL, NULL, 9, r7m, GPUHIST_TRIDENT_XP_POINT_GRID_MAX) == -EINVAL);
            assert(gpuhist_trident_xp_point_grid_words(&t, &us, &o8, &pc, NULL, 2, r7m, GPUHIST_TRIDENT_XP_POINT_GRID_MAX) == -EINVAL);
        }
        /* 5. single-bit sweeps over a textured line and a stippled textured line */
        k = gpuhist_trident_xp_tex_prim_words(&t, &st, TRIDENT_XP_LINE, l, lc, NULL, r7, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        accepted += sweep7(&b, &st.tex, (unsigned)k, cpp, &refused);
        k = gpuhist_trident_xp_tex_prim_words(&t, &ss, TRIDENT_XP_LINE, l, lc, NULL, r7, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        accepted += sweep7(&b, &st.tex, (unsigned)k, cpp, &refused);
    }
    /* 6. BLEND: the vendor's A8L8 and I8 pairs (bit 28, 0x04d01212), A8 refused */
    {
        struct gpuhist_trident_target t = target(2, 2);
        struct gpuhist_trident_binding b = tex_binding(2);
        const struct gpuhist_trident_vertex v0[3] = {{-.5f, -.5f, 0, frag}, {31.5f, -.5f, 0, frag}, {-.5f, 15.5f, 0, frag}};
        const struct gpuhist_trident_xp_texcoord c0[3] = {{1, 0, 0, 0, 0}, {1, 1, 0, 0, 0}, {1, 0, 1, 0, 0}};
        static const unsigned fmt[2] = {TRIDENT_XP_TEX_AL88, TRIDENT_XP_TEX_I8};
        static const uint32_t word[2] = {0x10002809u, 0x10003009u};
        for (unsigned i = 0; i < 2; ++i) {
            struct gpuhist_trident_xp_state st = {.texture = 1, .tex = make_tex(fmt[i], TRIDENT_XP_ENV_BLEND, 3, 2, 0)};
            st.tex.env_colour = 0x9903390au;
            int k = gpuhist_trident_xp_tex_words(&t, &st, v0, c0, NULL, r7, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
            assert(k > 0 && r7[13] == word[i] && r7[17] == 0x04d01212u && !gpuhist_trident_xp_verify(&b, r7, (unsigned)k));
            r7[13] ^= 0x10200000u;                                               /* bit 21 instead of 28 */
            assert(gpuhist_trident_xp_verify(&b, r7, (unsigned)k) == -EINVAL);
        }
        struct gpuhist_trident_xp_state a8 = {.texture = 1, .tex = make_tex(TRIDENT_XP_TEX_A8, TRIDENT_XP_ENV_BLEND, 3, 2, 0)};
        assert(gpuhist_trident_xp_tex_words(&t, &a8, v0, c0, NULL, r7, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX) == -EINVAL);
    }
    printf("XP round 7: %u textured line cases (texel per pixel, perspective, stippled), %u point cases (textured, "
           "grids 1..8 covering exactly n x n pixels, textured grid), BLEND on A8L8/I8 with the vendor's words; sweep "
           "%u refused / %u accepted with writes in the planes and texel reads in the heap PASS\n",
           lines, points, refused, accepted);
}


/* ---- fx-tridentxp round 8 ----------------------------------------------------------------------------------- */
/* GL_ARB_multitexture's second unit as the Blade XP ICD drives it (mtri:, mprim:, texdef: captures): two-unit blocks
 * with the shared level slots, 0x2c04 bit 9, the second U/V pair, draw bit 4. */
static uint32_t r8[8192], r8m[8192];
/* A texture at heap offset `at` (levels packed, 16-byte aligned); returns the next free offset. */
static unsigned place_tex(struct gpuhist_trident_xp_texture *x, unsigned at)
{
    for (unsigned l = 0; l < x->levels; ++l) {
        x->base[l] = at;
        const unsigned w = 1u << (x->log2_width > l ? x->log2_width - l : 0), h = 1u << (x->log2_height > l ? x->log2_height - l : 0);
        at += (w * h * gpuhist_trident_xp_texel_bytes(x->format) + 15) & ~15u;
    }
    return at;
}
static void put_levels2(const struct gpuhist_trident_xp_texture *x, unsigned salt)
{
    const unsigned bpt = gpuhist_trident_xp_texel_bytes(x->format);
    for (unsigned l = 0; l < x->levels; ++l) {
        const unsigned lw = 1u << (x->log2_width > l ? x->log2_width - l : 0), lh = 1u << (x->log2_height > l ? x->log2_height - l : 0);
        for (unsigned y = 0; y < lh; ++y) for (unsigned xx = 0; xx < lw; ++xx) {
            const uint32_t v = texel_value(x->format, xx + salt, y, l + salt);
            memcpy(model.vram + x->base[l] + (y * lw + xx) * bpt, &v, bpt);
        }
    }
}
static unsigned sweep8(const struct gpuhist_trident_binding *b, const struct gpuhist_trident_xp_state *st, unsigned n,
                       unsigned cpp, unsigned *refused)
{
    unsigned accepted = 0;
    assert(n <= sizeof(r8m) / 4 && !gpuhist_trident_xp_verify(b, r8, n));
    for (unsigned i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
        memcpy(r8m, r8, n * 4);
        r8m[i] ^= 1u << bit;
        int e = gpuhist_trident_xp_verify(b, r8m, n);
        if (e) { assert(e == -EINVAL); ++*refused; continue; }
        ++accepted;
        reset_model(); put_levels2(&st->tex, 0); put_levels2(&st->tex1, 1);
        assert(!submit(b, r8m, n) && !model.unsupported);
        assert(outside_clean(cpp, cpp) && (!model.texels || (model.tex_lo >= TEXHEAP && model.tex_hi <= TEXHEAP + TEXBYTES)));
    }
    return accepted;
}
static int admitted1(unsigned format, unsigned env)
{
    return !(env == TRIDENT_XP_ENV_DECAL && format != TRIDENT_XP_TEX_ARGB4444 && format != TRIDENT_XP_TEX_RGB565 &&
             format != TRIDENT_XP_TEX_ARGB1555) &&
           !(format == TRIDENT_XP_TEX_A8 && (env == TRIDENT_XP_ENV_REPLACE || env == TRIDENT_XP_ENV_BLEND));
}
static void round8(void)
{
    unsigned refused = 0, accepted = 0, cases = 0, layouts = 0, prims = 0;
    const uint32_t frag = 0xc0a06040u;
    /* 1. every admitted unit-1 environment x format over a MODULATE 4444 unit 0: GL's two stages (table 3.18 twice, the
     *    first stage's result as the second's fragment colour) on the chip model, 16 and 32 bpp */
    static const unsigned envs[4] = {TRIDENT_XP_ENV_MODULATE, TRIDENT_XP_ENV_DECAL, TRIDENT_XP_ENV_REPLACE, TRIDENT_XP_ENV_BLEND};
    for (unsigned cpp = 2; cpp <= 4; cpp += 2)
        for (unsigned format = 0; format < TRIDENT_XP_TEX_FORMATS; ++format) for (unsigned e = 0; e < 4; ++e) {
            const unsigned env = envs[e];
            struct gpuhist_trident_xp_state st = {.texture = 1, .texture1 = 1,
                .tex = make_tex(TRIDENT_XP_TEX_ARGB4444, TRIDENT_XP_ENV_MODULATE, 3, 2, 0)};
            st.tex1 = (struct gpuhist_trident_xp_texture){.format = format, .env = env, .log2_width = 2, .log2_height = 2,
                                                          .levels = 1};
            place_tex(&st.tex1, TEXHEAP + 0x1000);
            struct gpuhist_trident_target t = target(cpp, cpp);
            struct gpuhist_trident_binding b = tex_binding(cpp);
            /* unit 0: an 8 x 4 texture once over 32 x 16 (texel x / 4, y / 4); unit 1: 4 x 4 twice (texel x / 4 % 4, y / 4) */
            const struct gpuhist_trident_vertex v0[3] = {{-.5f, -.5f, 0, frag}, {31.5f, -.5f, 0, frag}, {-.5f, 15.5f, 0, frag}};
            const struct gpuhist_trident_vertex v1[3] = {{31.5f, -.5f, 0, frag}, {31.5f, 15.5f, 0, frag}, {-.5f, 15.5f, 0, frag}};
            const struct gpuhist_trident_xp_texcoord c0[3] = {{1, 0, 0, 0, 0}, {1, 1, 0, 2, 0}, {1, 0, 1, 0, 1}};
            const struct gpuhist_trident_xp_texcoord c1[3] = {{1, 1, 0, 2, 0}, {1, 1, 1, 2, 1}, {1, 0, 1, 0, 1}};
            int k = gpuhist_trident_xp_tex_words(&t, &st, v0, c0, NULL, r8, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
            if (!admitted1(format, env)) { assert(k == -EINVAL); continue; }
            assert(k == 12 + 104 + 2 + 3 * 8 && (r8[11] & 0x700u) == 0x700u && r8[12 + 104] == 0xffc36f20u &&
                   r8[12 + 105] == 0xffe08091u);
            struct gpuhist_trident_xp_state rs = st; rs.texture_resident = 1;
            int k2 = gpuhist_trident_xp_tex_words(&t, &rs, v1, c1, NULL, r8 + k, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
            assert(k2 == k - 104);
            const unsigned n = (unsigned)(k + k2);
            assert(!gpuhist_trident_xp_verify(&b, r8, n));
            reset_model(); put_levels2(&st.tex, 0); put_levels2(&st.tex1, 1);
            assert(!submit(&b, r8, n) && model.triangles == 2 && model.texels1 > 400 && !model.unsupported);
            assert(model.tex_lo >= TEXHEAP && model.tex_hi <= TEXHEAP + 0x1000 + 16 * gpuhist_trident_xp_texel_bytes(format));
            for (unsigned y = 1; y < 15; y += 3) for (unsigned x = 1; x < 31; x += 3) {
                const uint32_t s0 = gl_env(TRIDENT_XP_TEX_ARGB4444, TRIDENT_XP_ENV_MODULATE,
                                           texel_value(TRIDENT_XP_TEX_ARGB4444, x / 4, y / 4, 0), frag);
                uint32_t want;
                const uint32_t t1 = texel_value(format, (x / 4) % 4 + 1, y / 4, 1);
                if (env == TRIDENT_XP_ENV_BLEND) {
                    /* C = Cp (1 - Ct) + Cc Ct with Cc = 0 (both units' colour 0, as the glue requires them equal) */
                    const uint32_t m1 = gl_env(format, TRIDENT_XP_ENV_MODULATE, t1, s0);
                    unsigned o[4];
                    o[0] = m1 >> 24;
                    for (unsigned q = 1; q < 4; ++q) {
                        const unsigned tt = format == TRIDENT_XP_TEX_RGB565 || format == TRIDENT_XP_TEX_ARGB4444 ||
                                            format == TRIDENT_XP_TEX_ARGB1555 ?
                            gl_env(format, TRIDENT_XP_ENV_REPLACE, t1, 0) >> (24 - 8 * q) & 255 :
                            gl_env(format, TRIDENT_XP_ENV_REPLACE, t1, 0xff000000u) >> (24 - 8 * q) & 255;
                        o[q] = ((s0 >> (24 - 8 * q) & 255) * (255 - tt) + 127) / 255;
                    }
                    if (format == TRIDENT_XP_TEX_AL88 || format == TRIDENT_XP_TEX_I8) o[0] = s0 >> 24;   /* the vendor's alpha */
                    want = o[0] << 24 | o[1] << 16 | o[2] << 8 | o[3];
                } else want = gl_env(format, env, t1, s0);
                const uint32_t got = pixel(cpp, FRONT, x, y);
                if (cpp == 4)
                    for (unsigned sh = 0; sh < 32; sh += 8) assert(abs((int)(want >> sh & 255) - (int)(got >> sh & 255)) <= 3);
                else {
                    const int r = (int)(got >> 11) * 255 / 31, g = (int)(got >> 5 & 63) * 255 / 63, bb = (int)(got & 31) * 255 / 31;
                    assert(abs(r - (int)(want >> 16 & 255)) <= 10 && abs(g - (int)(want >> 8 & 255)) <= 6 &&
                           abs(bb - (int)(want & 255)) <= 10);
                }
            }
            ++cases;
            /* refusals: unit 1's level outside the heap, its triple changed, enables without bit 9, the blocks of one unit
             * under two-unit enables, a two-unit record without blocks after a one-unit load */
            memcpy(r8m, r8, n * 4); r8m[12 + 2 * 11 + 1] = TEXHEAP + TEXBYTES;            /* 0x2d54: unit 1's base */
            assert(gpuhist_trident_xp_verify(&b, r8m, n) == -EINVAL);
            memcpy(r8m, r8, n * 4); r8m[12 + 2 * 46 + 1] ^= 0x100u;                       /* 0x2d14 */
            assert(gpuhist_trident_xp_verify(&b, r8m, n) == -EINVAL);
            memcpy(r8m, r8, n * 4); r8m[11] &= ~0x200u;                                   /* 0x2c04 bit 9 */
            assert(gpuhist_trident_xp_verify(&b, r8m, n) == -EINVAL);
            if (format == TRIDENT_XP_TEX_RGB565 && env == TRIDENT_XP_ENV_MODULATE) {
                struct gpuhist_trident_xp_state one = st; one.texture1 = 0;
                int k1 = gpuhist_trident_xp_tex_words(&t, &one, v0, c0, NULL, r8m, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
                assert(k1 == 12 + 104 + 2 + 3 * 6 && !gpuhist_trident_xp_verify(&b, r8m, (unsigned)k1));
                r8m[11] |= 0x200u;                                                        /* one-unit blocks, bit 9 */
                assert(gpuhist_trident_xp_verify(&b, r8m, (unsigned)k1) == -EINVAL);
                r8m[11] &= ~0x200u;
                memcpy(r8m + k1, r8 + k, (size_t)k2 * 4);                                  /* then a resident two-unit record */
                assert(gpuhist_trident_xp_verify(&b, r8m, (unsigned)(k1 + k2)) == -EINVAL);
                accepted += sweep8(&b, &st, (unsigned)k, cpp, &refused);                  /* the textured record */
            }
        }
    /* 2. the shared slots: unit 0 and unit 1 mipmapped (16x16 + 8x8: offset 5), the vendor's shrink (64x64 + 64x64: six
     *    levels each), the non-mip full layout (unit 1 GL_LINEAR minification), the quirk pair (verifier admits it) */
    {
        struct { unsigned lw0, mip0, minl0, lw1, mip1, minl1, magl1, offset, keep0, keep1; } L[] = {
            {4, 1, 0, 3, 1, 0, 0, 5, 5, 4}, {6, 2, 1, 6, 2, 1, 0, 6, 6, 6}, {4, 0, 0, 3, 0, 1, 0, 5, 1, 1},
            {4, 0, 0, 3, 0, 0, 1, 5, 1, 1}, {2, 0, 0, 2, 0, 0, 0, 1, 1, 1}, {6, 1, 0, 5, 1, 0, 0, 6, 6, 5}};
        for (unsigned i = 0; i < sizeof(L) / sizeof(*L); ++i) {
            struct gpuhist_trident_xp_state st = {.texture = 1, .texture1 = 1};
            st.tex = (struct gpuhist_trident_xp_texture){.format = TRIDENT_XP_TEX_RGB565, .env = TRIDENT_XP_ENV_REPLACE,
                .log2_width = L[i].lw0, .log2_height = L[i].lw0, .levels = L[i].mip0 ? L[i].lw0 + 1 : 1, .mipmap = L[i].mip0,
                .minify_linear = L[i].minl0};
            st.tex1 = (struct gpuhist_trident_xp_texture){.format = TRIDENT_XP_TEX_L8, .env = TRIDENT_XP_ENV_MODULATE,
                .log2_width = L[i].lw1, .log2_height = L[i].lw1, .levels = L[i].mip1 ? L[i].lw1 + 1 : 1, .mipmap = L[i].mip1,
                .minify_linear = L[i].minl1, .magnify_linear = L[i].magl1};
            place_tex(&st.tex1, place_tex(&st.tex, TEXHEAP));
            struct gpuhist_trident_xp_slots s;
            assert(!gpuhist_trident_xp_unit_slots(&st.tex, &st.tex1, &s) && s.offset == L[i].offset &&
                   s.keep0 == L[i].keep0 && s.keep1 == L[i].keep1);
            struct gpuhist_trident_target t = target(2, 2);
            struct gpuhist_trident_binding b = tex_binding(2);
            /* minified 4:1 on both units (s, t 0..4 over 16 pixels on a 16-texel side) */
            const struct gpuhist_trident_vertex v[3] = {{-.5f, -.5f, 0, frag}, {31.5f, -.5f, 0, frag}, {-.5f, 31.5f, 0, frag}};
            const float r0 = (float)(1u << L[i].lw0) / 8.f, r1 = (float)(1u << L[i].lw1) / 8.f;
            const struct gpuhist_trident_xp_texcoord c[3] = {{1, 0, 0, 0, 0}, {1, r0, 0, r1, 0}, {1, 0, r0, 0, r1}};
            int k = gpuhist_trident_xp_tex_words(&t, &st, v, c, NULL, r8, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
            assert(k > 0 && !gpuhist_trident_xp_verify(&b, r8, (unsigned)k));
            assert((r8[12 + 2 * 9 + 1] >> 24) == L[i].offset);                             /* 0x2d38 */
            reset_model(); put_levels2(&st.tex, 0); put_levels2(&st.tex1, 1);
            assert(!submit(&b, r8, (unsigned)k) && model.texels1 && !model.unsupported);
            assert(model.tex_lo >= TEXHEAP && model.tex_hi <= TEXHEAP + TEXBYTES);
            /* every slot outside the layout empty; a unit-1 level moved one slot: refused */
            memcpy(r8m, r8, (size_t)k * 4);
            const unsigned last = L[i].offset + L[i].keep1;
            if (last < 12) {
                r8m[12 + 2 * (10 + last) + 1] = r8m[12 + 2 * (10 + last - 1) + 1];
                assert(gpuhist_trident_xp_verify(&b, r8m, (unsigned)k) == -EINVAL);
            }
            memcpy(r8m, r8, (size_t)k * 4); r8m[12 + 2 * 9 + 1] += 1u << 24;              /* offset + 1 */
            assert(gpuhist_trident_xp_verify(&b, r8m, (unsigned)k) == -EINVAL);
            if (L[i].magl1 && !L[i].minl1) {   /* the quirk pair: 0x90000 in both filters, as the vendor */
                assert((r8[12 + 2 * 8 + 1] & 0x90000u) == 0x90000u && (r8[12 + 2 * 48 + 1] & 0x90000u) == 0x90000u);
                memcpy(r8m, r8, (size_t)k * 4); r8m[12 + 2 * 48 + 1] &= ~0x90000u;         /* the literal pair: never sent */
                assert(gpuhist_trident_xp_verify(&b, r8m, (unsigned)k) == -EINVAL);
            }
            if (i == 1) accepted += sweep8(&b, &st, (unsigned)k, 2, &refused);
            ++layouts;
        }
    }
    /* 3. strips, fans, lines, stippled lines, points and the point grid with both units; refusals of a unit 1 without
     *    unit 0, of one-pair continuations */
    {
        struct gpuhist_trident_target t = target(2, 2);
        struct gpuhist_trident_binding b = tex_binding(2);
        struct gpuhist_trident_xp_state st = {.texture = 1, .texture1 = 1,
            .tex = make_tex(TRIDENT_XP_TEX_RGB565, TRIDENT_XP_ENV_REPLACE, 2, 2, 0)};
        st.tex1 = (struct gpuhist_trident_xp_texture){.format = TRIDENT_XP_TEX_L8, .env = TRIDENT_XP_ENV_MODULATE,
                                                      .log2_width = 2, .log2_height = 2, .levels = 1};
        place_tex(&st.tex1, TEXHEAP + 0x1000);
        const struct gpuhist_trident_vertex v[5] = {{0, 0, 0, frag}, {0, 20, 0, frag}, {20, 0, 0, frag}, {20, 20, 0, frag},
                                                    {40, 0, 0, frag}};
        const struct gpuhist_trident_xp_texcoord c[5] = {{1, 0, 0, 0, 0}, {1, 0, 1, 0, 2}, {1, 1, 0, 2, 0}, {1, 1, 1, 2, 2},
                                                         {1, 2, 0, 4, 0}};
        for (unsigned fan = 0; fan < 2; ++fan) {
            int k = gpuhist_trident_xp_tex_strip_words(&t, &st, v, c, NULL, 5, fan, r8, 1024);
            assert(k == 12 + 104 + 2 + 3 * 8 + 2 * 9 && !gpuhist_trident_xp_verify(&b, r8, (unsigned)k));
            assert(r8[12 + 104 + 2 + 24] == (fan ? 0xffe03891u : 0xffe07091u));
            reset_model(); put_levels2(&st.tex, 0); put_levels2(&st.tex1, 1);
            assert(!submit(&b, r8, (unsigned)k) && model.triangles == 3 && model.continuations == 2 && model.texels1 > 300);
            memcpy(r8m, r8, (size_t)k * 4); r8m[12 + 104 + 2 + 24] &= ~0x10u;              /* continuation without bit 4 */
            assert(gpuhist_trident_xp_verify(&b, r8m, (unsigned)k) == -EINVAL);
            if (!fan) accepted += sweep8(&b, &st, (unsigned)k, 2, &refused);
            ++prims;
        }
        /* a line (texel per pixel from both units), a stippled line, a point, a 3 x 3 grid */
        const struct gpuhist_trident_vertex l[2] = {{0, 4, 0, frag}, {32, 4, 0, frag}};
        const struct gpuhist_trident_xp_texcoord lc[2] = {{1, 0, .6f, 0, .1f}, {1, 1, .6f, 2, .1f}};
        int k = gpuhist_trident_xp_tex_prim_words(&t, &st, TRIDENT_XP_LINE, l, lc, NULL, r8, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k == 12 + 104 + 2 + 2 * 8 && r8[12 + 104] == 0xffc36f10u && r8[12 + 105] == 0xffe88091u);
        assert(!gpuhist_trident_xp_verify(&b, r8, (unsigned)k));
        reset_model(); put_levels2(&st.tex, 0); put_levels2(&st.tex1, 1);
        assert(!submit(&b, r8, (unsigned)k) && model.lines == 1 && model.texels1 == 32);
        for (unsigned x = 0; x < 32; x += 5) {   /* REPLACE 565 then MODULATE by L8: the texel colour times the luminance */
            const uint32_t s0 = gl_env(TRIDENT_XP_TEX_RGB565, TRIDENT_XP_ENV_REPLACE, texel_value(TRIDENT_XP_TEX_RGB565, x / 8, 2, 0), frag);
            const uint32_t want = gl_env(TRIDENT_XP_TEX_L8, TRIDENT_XP_ENV_MODULATE, texel_value(TRIDENT_XP_TEX_L8, (x / 4) % 4 + 1, 0, 1), s0);
            const uint32_t got = pixel(2, FRONT, x, 4);
            assert(abs((int)(got >> 11) * 255 / 31 - (int)(want >> 16 & 255)) <= 10);
        }
        ++prims;
        struct gpuhist_trident_xp_state ss = st;
        ss.line_stipple = 1; ss.stipple_reset = 1; ss.stipple_factor = 1; ss.stipple_pattern = 0x00ff;
        k = gpuhist_trident_xp_tex_prim_words(&t, &ss, TRIDENT_XP_LINE, l, lc, NULL, r8, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k > 0 && r8[k - 17] == 0xfff88091u && !gpuhist_trident_xp_verify(&b, r8, (unsigned)k));
        reset_model(); put_levels2(&st.tex, 0); put_levels2(&st.tex1, 1);
        assert(!submit(&b, r8, (unsigned)k) && model.stipple_skips == 16 && model.texels1 == 16);
        ++prims;
        const struct gpuhist_trident_vertex pt = {10, 20, 0, frag};
        const struct gpuhist_trident_xp_texcoord pc = {.5f, .3f, .6f, .9f, .1f};
        k = gpuhist_trident_xp_tex_prim_words(&t, &st, TRIDENT_XP_POINT, &pt, &pc, NULL, r8, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
        assert(k == 12 + 104 + 2 + 8 && r8[12 + 104] == 0xffc36f00u && !gpuhist_trident_xp_verify(&b, r8, (unsigned)k));
        reset_model(); put_levels2(&st.tex, 0); put_levels2(&st.tex1, 1);
        assert(!submit(&b, r8, (unsigned)k) && model.points == 1 && model.texels1 == 1);
        ++prims;
        k = gpuhist_trident_xp_point_grid_words(&t, &st, &pt, &pc, NULL, 3, r8, GPUHIST_TRIDENT_XP_POINT_GRID_MAX);
        assert(k == 12 + 104 + 9 * 10 && !gpuhist_trident_xp_verify(&b, r8, (unsigned)k));
        reset_model(); put_levels2(&st.tex, 0); put_levels2(&st.tex1, 1);
        assert(!submit(&b, r8, (unsigned)k) && model.points == 9 && model.texels1 == 9);
        ++prims;
        /* refusals by the builder: unit 1 without unit 0, a NaN unit-1 coordinate, an untextured call with unit 1 */
        struct gpuhist_trident_xp_state no0 = st; no0.texture = 0;
        assert(gpuhist_trident_xp_tex_prim_words(&t, &no0, TRIDENT_XP_POINT, &pt, &pc, NULL, r8m, 512) == -EINVAL);
        assert(gpuhist_trident_xp_prim_words(&t, &no0, TRIDENT_XP_POINT, &pt, NULL, r8m, 512) == -EINVAL);
        struct gpuhist_trident_xp_texcoord bad = pc; bad.v1 = NAN;
        assert(gpuhist_trident_xp_tex_prim_words(&t, &st, TRIDENT_XP_POINT, &pt, &bad, NULL, r8m, 512) == -EINVAL);
        struct gpuhist_trident_xp_state a8 = st; a8.tex1.format = TRIDENT_XP_TEX_A8; a8.tex1.env = TRIDENT_XP_ENV_REPLACE;
        assert(gpuhist_trident_xp_tex_prim_words(&t, &a8, TRIDENT_XP_POINT, &pt, &pc, NULL, r8m, 512) == -EINVAL);
    }
    printf("XP round 8 (unit 1): %u environment x format x depth cases = GL's two stages on the chip model, %u slot layouts "
           "(mip + mip, the vendor's shrink, non-mip full, the filter quirk pair), %u two-unit primitives (strip, fan, line, "
           "stippled line, point, grid); sweep %u refused / %u accepted with writes in the planes and texel reads in the "
           "heap PASS\n", cases, layouts, prims, refused, accepted);
}

int main(void)
{
    model.vram = calloc(1, VRAM);
    assert(model.vram);
    first_triangle();
    feature_scene();
    executor_faults();
    binding_and_builder_faults();
    mutation_sweep();
    lines_points_fog();
    round4();
    round5();
    round5_texture();
    round6();
    round7();
    round8();
    free(model.vram);
    return 0;
}
