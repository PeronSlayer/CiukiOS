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
        if ((i >= FRONT && i < FRONT + c) || (i >= BACK && i < BACK + c) || (i >= DEPTH && i < DEPTH + z)) continue;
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
    free(model.vram);
    return 0;
}
