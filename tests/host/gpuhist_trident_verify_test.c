/* SPDX-License-Identifier: MIT
 * Actual client packets against an independent kernel decoder. No hardware,
 * execution provider, owner lease or H1 result is implied by this test. */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../../sdk/mesa-historical/trident_render.h"
#include "../../src/kernel/drivers/video/historical/trident_verify.h"
#include "../../src/kernel/drivers/video/historical/trident_3d_owner.h"

static struct gpuhist_trident_binding binding(unsigned device, unsigned cpp)
{
    return (struct gpuhist_trident_binding){
        .owner = 17, .generation = 7, .device = device,
        .width = 32, .height = 32, .framebuffer_bytes = 12288, .x2 = 32, .y2 = 32,
        .colour = {.owner = 17, .generation = 7, .pitch = 32 * cpp,
                   .cpp = cpp, .bytes = 32 * 32 * cpp},
        .depth = {.owner = 17, .generation = 7, .offset = 4096,
                  .pitch = 128, .cpp = 4, .bytes = 4096}
    };
}

static unsigned encode(const struct gpuhist_trident_binding *b,
                       struct gpuhist_trident_pair *out)
{
    struct gpuhist_trident_target t = {.device = b->device,
        .width = b->width, .height = b->height,
        .pitch_pixels = b->colour.pitch / b->colour.cpp, .cpp = b->colour.cpp,
        .offset = b->colour.offset, .depth_offset = b->depth.offset,
        .depth_pitch_pixels = b->depth.pitch / b->depth.cpp,
        .framebuffer_bytes = b->framebuffer_bytes,
        .x1 = b->x1, .y1 = b->y1, .x2 = b->x2, .y2 = b->y2};
    const struct gpuhist_trident_vertex v[3] = {
        {4, 4, .25, 0xff804040}, {28, 4, .5, 0xff406040}, {4, 28, .75, 0xff404080}
    };
    struct gpuhist_pair p[23];
    int n = b->device == 0x8500 ? gpuhist_trident_i1_packet(&t, v, p, 23) :
                                gpuhist_trident_xp_packet(&t, v, p, 23);
    assert(n == (b->device == 0x8500 ? 15 : 23));
    for (int i = 0; i < n; ++i)
        out[i] = (struct gpuhist_trident_pair){p[i].reg, p[i].value, p[i].width};
    return (unsigned)n;
}

static uint32_t bits(float x) { uint32_t n; memcpy(&n, &x, 4); return n; }
static float value(uint32_t n) { float x; memcpy(&x, &n, 4); return x; }

/* Independent host-FP oracle for every accepted mutated packet. Reserved
 * state, access widths and order are exercised separately below. */
static void accepted(const struct gpuhist_trident_binding *b,
                     const struct gpuhist_trident_pair *p)
{
    float x[3], y[3];
    unsigned c[3];
    for (unsigned i = 0; i < 3; ++i) {
        const struct gpuhist_trident_pair *v = p + (b->device == 0x8500 ? 6 + i * 3 : 11 + i * 4);
        x[i] = value(v[b->device == 0x8500 ? 1 : 0].value);
        y[i] = value(v[b->device == 0x8500 ? 2 : 1].value);
        c[i] = v[b->device == 0x8500 ? 0 : 3].value;
        assert(isfinite(x[i]) && x[i] >= 0 && x[i] <= b->width);
        assert(isfinite(y[i]) && y[i] >= 0 && y[i] <= b->height + .125);
        if (b->device == 0x9910) {
            float z = value(v[2].value);
            assert(isfinite(z) && z >= 0 && z <= 1);
        }
    }
    /* fx-tridentxp round 3, lead decision 1: no setup-limit gate on the
     * Blade engine; the coordinates above stay inside the surface. */
    (void)c;
}

static void packet_tests(unsigned device, unsigned cpp)
{
    struct gpuhist_trident_binding b = binding(device, cpp), saved = b;
    struct gpuhist_trident_pair p[46] = {{0}}, bad[46], before[46];
    unsigned n = encode(&b, p), refused = 0, valid = 0;
    assert(!gpuhist_trident_verify(&b, p, n));
    assert(gpuhist_trident_verify(NULL, p, n) == -EINVAL);
    assert(gpuhist_trident_verify(&b, NULL, n) == -EINVAL);
    assert(gpuhist_trident_verify(&b, p, 0) == -EINVAL);
    assert(gpuhist_trident_verify(&b, p, GPUHIST_TRIDENT_MAX_PAIRS + 1) == -EINVAL);
    for (unsigned i = 1; i < n; ++i) assert(gpuhist_trident_verify(&b, p, i) == -EINVAL);
    memcpy(p + n, p, n * sizeof(*p));
    assert(!gpuhist_trident_verify(&b, p, 2 * n));
    p[2 * n - 1].reg ^= 4;
    assert(gpuhist_trident_verify(&b, p, 2 * n) == -EINVAL); /* valid prefix, hostile suffix */
    p[2 * n - 1].reg ^= 4;
    /* All address/width bits are significant, including setup-load aliases. */
    for (unsigned i = 0; i < n; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
        memcpy(bad, p, sizeof(p)); bad[i].reg ^= 1u << bit;
        assert(gpuhist_trident_verify(&b, bad, n) == -EINVAL); ++refused;
        memcpy(bad, p, sizeof(p)); bad[i].width ^= 1u << bit;
        assert(gpuhist_trident_verify(&b, bad, n) == -EINVAL); ++refused;
        if (i < (device == 0x8500 ? 6u : 11u)) {
            memcpy(bad, p, sizeof(p)); bad[i].value ^= 1u << bit;
            assert(gpuhist_trident_verify(&b, bad, n) == -EINVAL); ++refused;
        }
    }
#define BAD(field, val) do { b = saved; b.field = (val); \
    assert(gpuhist_trident_verify(&b, p, n) < 0); ++refused; } while (0)
    BAD(owner, 0); BAD(owner, 18); BAD(generation, 0); BAD(generation, 8);
    /* Chips without an admitted grammar; the other engine's grammar. Blade-
     * engine IDs (9880, 8400/8420, 8500/8520, 8600/8620) share the i1 grammar
     * (round 2) and are checked to accept below. */
    BAD(device, 0x2100); BAD(device, 0x2200); BAD(device, 0x9540); BAD(device, 0x8820);
    BAD(device, device == 0x8500 ? 0x9910u : 0x9880u);
    BAD(width, 0); BAD(width, 4096); BAD(height, 0); BAD(height, 4096);
    BAD(framebuffer_bytes, 1); BAD(x1, 32); BAD(y1, 32); BAD(x2, 33); BAD(y2, 33);
    BAD(colour.owner, 0); BAD(colour.owner, 18); BAD(colour.generation, 8);
    BAD(colour.offset, 1); BAD(colour.offset, UINT32_MAX); BAD(colour.offset, 0x800000);
    BAD(colour.bytes, 0); BAD(colour.bytes, 32 * 32 * cpp - 1); BAD(colour.bytes, UINT32_MAX);
    BAD(colour.pitch, 0); BAD(colour.pitch, 31 * cpp); BAD(colour.pitch, UINT32_MAX);
    BAD(colour.cpp, 0); BAD(colour.cpp, 3);
    if (device == 0x9910) {
        BAD(depth.owner, 18); BAD(depth.generation, 8); BAD(depth.cpp, 2);
        BAD(depth.offset, 0); BAD(depth.offset, 4097); BAD(depth.offset, 0x100000);
        BAD(depth.bytes, 4095); BAD(depth.pitch, 0); BAD(depth.pitch, UINT32_MAX);
        BAD(width, 2048); BAD(height, 2048); BAD(x1, 1); BAD(y1, 1);
        BAD(colour.cpp, 2);
    }
#undef BAD
    if (device == 0x8500) {
        /* Same engine, same grammar (round 2): the identical stream verifies. */
        const unsigned blade[] = {0x9880, 0x8400, 0x8420, 0x8520, 0x8600, 0x8620};
        for (unsigned i = 0; i < sizeof(blade) / sizeof(*blade); ++i) {
            b = saved; b.device = blade[i];
            assert(!gpuhist_trident_verify(&b, p, n));
        }
    }
    b = saved;
    const uint32_t malformed[] = {0x7f800000, 0xff800000, 0x7fffffff, 0x7f800001,
        0xbf800000, 0xffffffff, 0x80000001, bits(4096)};
    for (unsigned i = 0; i < 3; ++i) for (unsigned axis = 0; axis < (device == 0x8500 ? 2u : 3u); ++axis)
        for (unsigned j = 0; j < sizeof(malformed) / sizeof(*malformed); ++j) {
            unsigned at = device == 0x8500 ? 7 + i * 3 + axis : 11 + i * 4 + axis;
            memcpy(bad, p, sizeof(p)); bad[at].value = malformed[j];
            assert(gpuhist_trident_verify(&b, bad, n) == -EINVAL); ++refused;
        }
    /* Check exact finite maxima, the next representable value, and tiny
     * positive coordinates without FP in the kernel decoder. */
    for (unsigned axis = 0; axis < (device == 0x8500 ? 2u : 3u); ++axis) {
        unsigned at = (device == 0x8500 ? 7 : 11) + axis;
        uint32_t limit = bits(axis == 0 ? 32 : axis == 1 ? 32.125 : 1);
        for (unsigned i = 0; i < 6; ++i) {
            memcpy(bad, p, sizeof(p));
            bad[at].value = i == 0 ? 0 : i == 1 ? 1 : i == 2 ? 0x007fffff :
                           i == 3 ? 0x80000000u : i == 4 ? limit : limit + 1;
            assert((gpuhist_trident_verify(&b, bad, n) == 0) == (i != 5));
        }
    }
    uint32_t seed = 0x54524456;
    for (unsigned i = 0; i < 20000; ++i) {
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        memcpy(bad, p, sizeof(p));
        bad[i % n].value = seed;
        memcpy(before, bad, sizeof(bad));
        int e = gpuhist_trident_verify(&b, bad, n);
        assert(!memcmp(before, bad, sizeof(bad)) && !memcmp(&b, &saved, sizeof(b)));
        if (!e) { accepted(&b, bad); ++valid; } else { assert(e == -EINVAL); ++refused; }
    }
    printf("Trident %04x/%u kernel grammar: %u refusals, %u accepted mutations checked independently PASS\n",
           device, cpp, refused, valid);
}

static void surface_boundaries(void)
{
    const unsigned chips[] = {0x8500, 0x9910};
    for (unsigned i = 0; i < 2; ++i) {
        struct gpuhist_trident_binding b = binding(chips[i], 4);
        b.colour.offset = i ? 0xffff0 : 0x7ffff8;
        b.depth.offset = 0;
        b.framebuffer_bytes = b.colour.offset + b.colour.bytes + 4096;
        if (!i) { b.x1 = b.y1 = 1; b.x2 = b.y2 = 31; }
        struct gpuhist_trident_pair p[23];
        unsigned n = encode(&b, p);
        assert(!gpuhist_trident_verify(&b, p, n));
        --b.framebuffer_bytes;
        assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
        ++b.framebuffer_bytes;
        ++b.colour.bytes;
        assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
        --b.colour.bytes;
        b.colour.offset += i ? 16 : 8;
        assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
    }
    puts("Trident surface base limits, exact allocation ends, independent depth and inclusive clips PASS");
}

static void cursor_boundaries(void)
{
    const unsigned chips[] = {0x8500, 0x8500, 0x9910};
    const unsigned formats[] = {2, 4, 4};
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned depth = 0; depth < (i == 2 ? 2u : 1u); ++depth) {
            struct gpuhist_trident_binding b = binding(chips[i], formats[i]);
            b.framebuffer_bytes = 16384;
            if (depth) b.depth.offset = 8192;
            else b.colour.offset = 12288 - b.colour.bytes;
            struct gpuhist_trident_pair p[23], before[23];
            unsigned n = encode(&b, p);
            memcpy(before, p, n * sizeof(*p));
            assert(!gpuhist_trident_verify(&b, p, n));
            const struct gpuhist_trident_binding saved = b;
            for (unsigned fault = 0; fault < 7; ++fault) {
                b = saved;
                struct gpuhist_trident_surface *s = depth ? &b.depth : &b.colour;
                switch (fault) {
                case 0: --b.framebuffer_bytes; break;
                case 1: ++s->bytes; break; /* descriptor crosses; triangle stays small */
                case 2: b.framebuffer_bytes = 0; break;
                case 3: b.framebuffer_bytes = 4095; break;
                case 4: b.framebuffer_bytes = 4096; break;
                case 5: s->bytes = UINT32_MAX; break;
                case 6: s->offset = UINT32_MAX; break;
                }
                assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
                assert(!memcmp(p, before, n * sizeof(*p)));
            }
            b = saved;
            assert(!gpuhist_trident_verify(&b, p, n));
        }
    }
    puts("Trident kernel cursor reservation: i1 565/8888, XP colour/depth exact ends, retained descriptor crossings, small VRAM and overflow PASS");
}

static void i1_limits(void)
{
    struct gpuhist_trident_binding b = binding(0x8500, 4);
    b.width = b.height = 256; b.x2 = b.y2 = 256;
    b.colour.pitch = 1024; b.colour.bytes = 256 * 1024;
    b.framebuffer_bytes = b.colour.bytes + 4096;
    struct gpuhist_trident_pair p[23];
    unsigned n = encode(&b, p);
    /* Round 3, lead decision 1 (vendor ICD): the VT8601A p.110 extent and
     * colour-delta limits are not a gate; a full-surface triangle with full
     * colour swings verifies, coordinates beyond the surface still refuse. */
    p[7].value = p[8].value = bits(0);
    p[10].value = bits(256); p[11].value = bits(0);
    p[13].value = bits(0); p[14].value = bits(256);
    p[6].value = 0; p[9].value = 0xffffffffu; p[12].value = 0x80808080u;
    assert(!gpuhist_trident_verify(&b, p, n));
    p[10].value = bits(256.125);
    assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
    p[10].value = bits(256);
    /* Huge forged surfaces must not overflow extent arithmetic. */
    b.colour.pitch = UINT32_MAX - 3;
    b.colour.bytes = b.framebuffer_bytes = UINT32_MAX;
    assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
    puts("Trident i1 setup limits not gated (vendor ICD), surface bounds and overflow refusal PASS");
}

/* Round 19 (decision 1): the screen plane of a windowed client. The client packet encoder programs the clip the
 * target names (x1,y1,x2,y2: its window, in screen pixels); the verifier admits it when it lies inside one of the
 * desktop's boxes and refuses everything else, before any hardware write. */
static void window_clip(void)
{
    static const int32_t boxes[2][4] = {{4, 2, 20, 30}, {20, 2, 30, 12}};
    struct gpuhist_trident_pair p[23];
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) {
        struct gpuhist_trident_binding b = binding(0x8500, cpp);
        assert(!gpuhist_clip_load(&b.clip, boxes, 2, 32, 32));
        /* the clip the packet programs: inside box 0, the box itself, inside box 1, straddling, outside, whole screen */
        const struct { unsigned x1, y1, x2, y2; int ok; } cases[] = {
            {6, 4, 18, 28, 1}, {4, 2, 20, 30, 1}, {22, 4, 30, 12, 1}, {18, 4, 22, 10, 0}, {0, 0, 32, 32, 0},
            {3, 2, 20, 30, 0}, {4, 2, 21, 30, 0}, {4, 1, 20, 30, 0}, {4, 2, 20, 31, 0}, {20, 2, 31, 12, 0},
        };
        for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
            struct gpuhist_trident_binding t = b;
            t.x1 = cases[i].x1; t.y1 = cases[i].y1; t.x2 = cases[i].x2; t.y2 = cases[i].y2;
            unsigned n = encode(&t, p);
            /* the vertices sit inside the window of the case, so only the clip can refuse the stream */
            assert((gpuhist_trident_verify(&b, p, n) == 0) == cases[i].ok);
        }
        /* inactive set: exactly the binding's own clip, a smaller window clip is refused */
        struct gpuhist_trident_binding whole = binding(0x8500, cpp), small = whole;
        small.x1 = 6; small.y1 = 4; small.x2 = 18; small.y2 = 28;
        unsigned n = encode(&small, p);
        assert(gpuhist_trident_verify(&whole, p, n) == -EINVAL);
        /* a window with nothing visible: every screen write is refused */
        struct gpuhist_trident_binding none = b;
        assert(!gpuhist_clip_load(&none.clip, NULL, 0, 32, 32));
        n = encode(&b, p);
        assert(gpuhist_trident_verify(&none, p, n) == -EINVAL);
        /* the client's own back buffer is not the screen: the whole-surface rule stays, the boxes are not read */
        struct gpuhist_trident_binding back = b;
        back.colour.offset = 8192 / 2 * 0 + 8192; back.framebuffer_bytes = 65536;
        back.depth.offset = 16384;
        n = encode(&back, p);
        assert(!gpuhist_trident_verify(&back, p, n));
        /* reserved bits and an inverted or off-surface clip in the registers */
        struct gpuhist_trident_binding w = b;
        w.x1 = 6; w.y1 = 4; w.x2 = 18; w.y2 = 28;
        n = encode(&w, p);
        assert(!gpuhist_trident_verify(&b, p, n));
        uint32_t lo = p[1].value, hi = p[2].value;
        p[1].value = hi; p[2].value = lo; assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
        p[1].value = lo | 0x8000u; p[2].value = hi; assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
        p[1].value = lo; p[2].value = hi | 0x10000000u; assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
        p[2].value = hi; p[1].width = 16; assert(gpuhist_trident_verify(&b, p, n) == -EINVAL);
        p[1].width = 32; assert(!gpuhist_trident_verify(&b, p, n));
    }
    /* XP has no clip registers: a windowed screen-plane client is not admitted */
    struct gpuhist_trident_binding xp = binding(0x9910, 4);
    assert(!gpuhist_clip_load(&xp.clip, boxes, 2, 32, 32));
    unsigned n = encode(&xp, p);
    assert(gpuhist_trident_verify(&xp, p, n) == -EOPNOTSUPP);
    puts("Trident windowed clip authority PASS");
}

/* fx-gpuhist round 23 (lead decision 3): windowed hardware 3D on a 16-bit desktop for the Trident owner as merged. The binding
 * is the one the REAL owner builds for a 16 bpp desktop (Mesa 6.5.3 trident_state.c tridentPackColor: cpp 2 is
 * TRIDENTPACKCOLOR565, the chip renders R5G6B5 at the desktop's own depth) with the desktop's boxes, and the real verifier
 * decides the client's packets (the clip it programs must lie inside one box; the back plane is not the screen). */
static void owner_window16(void)
{
    static const int32_t boxes[2][4] = {{100, 50, 300, 250}, {300, 50, 420, 150}};
    struct gpuhist_trident_3d s;
    memset(&s, 0, sizeof(s));
    const struct gpuhist_dri_physical phys = {.generation = 7, .registers = 0xe1000000u, .register_bytes = 0x20000,
        .framebuffer = 0xe0000000u, .framebuffer_bytes = 0x800000u, .visible_bytes = 640 * 2 * 480,
        .width = 640, .height = 480, .pitch = 1280, .bpp = 16, .device = 0x8500};
    assert(!gpuhist_trident_3d_plan(&s, &phys) && s.layout.cpp == 2);
    assert(!gpuhist_trident_3d_set_window(&s, boxes, 2));
    struct gpuhist_trident_binding b;
    assert(!gpuhist_trident_3d_binding(&s, 9, 7, false, &b) && b.colour.cpp == 2 && b.colour.offset == 0 && b.clip.active);
    struct gpuhist_trident_pair p[23];
    const struct { unsigned x1, y1, x2, y2; int ok; } cases[] = {
        {110, 60, 290, 240, 1}, {100, 50, 300, 250, 1}, {300, 50, 420, 150, 1}, {310, 60, 410, 140, 1},
        {290, 60, 310, 100, 0}, {0, 0, 640, 480, 0}, {99, 50, 300, 250, 0}, {100, 50, 301, 250, 0}, {100, 49, 300, 250, 0},
        {100, 50, 300, 251, 0}, {300, 50, 421, 150, 0}, {420, 150, 430, 160, 0},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        struct gpuhist_trident_binding t = b;
        t.x1 = cases[i].x1; t.y1 = cases[i].y1; t.x2 = cases[i].x2; t.y2 = cases[i].y2;
        unsigned n = encode(&t, p);
        assert((gpuhist_trident_verify(&b, p, n) == 0) == cases[i].ok);
    }
    /* no visible box (window fully covered): every screen write is refused */
    struct gpuhist_trident_binding none;
    assert(!gpuhist_trident_3d_set_window(&s, NULL, 0) && !gpuhist_trident_3d_binding(&s, 9, 7, false, &none));
    struct gpuhist_trident_binding t = b;
    t.x1 = 110; t.y1 = 60; t.x2 = 290; t.y2 = 240;
    assert(gpuhist_trident_verify(&none, p, encode(&t, p)) == -EINVAL);
    /* the client's own back plane (16 bpp, planner's extents): the whole-surface rule, the boxes are not read */
    assert(!gpuhist_trident_3d_set_window(&s, boxes, 2) && !gpuhist_trident_3d_binding(&s, 9, 7, true, &b));
    assert(b.colour.cpp == 2 && b.colour.offset == s.layout.back && b.colour.bytes == s.layout.buffer_bytes);
    assert(gpuhist_trident_verify(&b, p, encode(&b, p)) == 0);
    puts("Trident owner on a 16 bpp desktop: windowed binding, clip authority through the real verifier, back plane PASS");
}

int main(void)
{
    window_clip();
    owner_window16();
    packet_tests(0x8500, 2); packet_tests(0x8500, 4); packet_tests(0x9910, 4);
    i1_limits();
    surface_boundaries();
    cursor_boundaries();
    return 0;
}
