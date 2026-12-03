/* CiukiOS host test: Intel740 3D verifier, executor, owner, chip model and
 * verifier mutation sweep (fx-i740 round 2). Streams are built with the
 * renderer's encoder (sdk/mesa-historical/i740/i740_hw.h). fx-i740win: the
 * windowed session's planner, window present stream, checker and owner. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include "../../src/kernel/drivers/video/i740/i740_3d_owner.h"
#include "../../sdk/mesa-historical/i740/i740_hw.h"
#include "i740_3d_model.h"
#include <ciuki/system_settings.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

enum { W = 320, H = 200, PITCH = 640, LOCAL = 2u << 20, TEXBUS = 0x10000000u, TEXBYTES = 1u << 20 };
static struct i740_3d_layout layout;
static struct i740_3d_binding bind;
static uint8_t *local, *texmem;

static void setup(void)
{
    CHECK(i740_3d_plan(W, H, 16, PITCH, 0, 0, LOCAL, TEXBUS, TEXBYTES, &layout) == 0);
    bind = (struct i740_3d_binding){.owner = 7, .generation = 1, .width = W, .height = H, .pitch = PITCH,
        .front = layout.front, .back = layout.back, .depth = layout.depth, .local_bytes = LOCAL,
        .texture_bus = TEXBUS, .texture_bytes = TEXBYTES};
    local = calloc(1, LOCAL);
    texmem = calloc(1, TEXBYTES);
}

static int verify(const uint32_t *p, unsigned n)
{
    struct i740_3d_state s = {0};
    return i740_3d_verify(&bind, &s, p, n);
}

/* A whole frame: clear colour and depth, surfaces, two depth-tested triangles,
 * a blended triangle, a textured quad (ARGB4444, palette-free), a fogged
 * triangle, a stippled triangle and a line, then the swap copy. */
static unsigned feature_scene(uint32_t *buf, unsigned room, int textures)
{
    struct i740_emit e;
    uint32_t *v;
    i740_emit_init(&e, buf, room);
    i740_emit_flush(&e);
    i740_emit_colour(&e, layout.back, PITCH, H);
    i740_emit_depth(&e, layout.depth, PITCH);
    i740_emit_fill(&e, PITCH, layout.back, 0x0010, W, H);          /* dark blue */
    i740_emit_fill(&e, PITCH, layout.depth, 0xffff, W, H);
    i740_emit_reg(&e, I740_R_ZTEST, 1);
    i740_emit_reg(&e, I740_R_ZMODE, 3);
    i740_emit_reg(&e, I740_R_ZFUNC, I740_CMP_LESS);
    v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 2);
    if (v) {
        i740_vertex(v + 0, 20, 20, 0.5f, 1, 0x00ff0000u, 0xff000000u, 0, 0);   /* red, far */
        i740_vertex(v + 8, 120, 20, 0.5f, 1, 0x00ff0000u, 0xff000000u, 0, 0);
        i740_vertex(v + 16, 20, 120, 0.5f, 1, 0x00ff0000u, 0xff000000u, 0, 0);
        i740_vertex(v + 24, 40, 40, 0.25f, 1, 0x0000ff00u, 0xff000000u, 0, 0); /* green, near */
        i740_vertex(v + 32, 80, 40, 0.25f, 1, 0x0000ff00u, 0xff000000u, 0, 0);
        i740_vertex(v + 40, 40, 80, 0.25f, 1, 0x0000ff00u, 0xff000000u, 0, 0);
    }
    i740_emit_reg(&e, I740_R_ZTEST, 0);
    i740_emit_reg(&e, I740_R_ZMODE, 2);
    i740_emit_reg(&e, I740_R_BLEND, 1);
    i740_emit_reg(&e, I740_R_SRCBLEND, I740_BF_SRCALPHA);
    i740_emit_reg(&e, I740_R_DSTBLEND, I740_BF_INVSRCALPHA);
    v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1);
    if (v) {
        i740_vertex(v + 0, 150, 20, 0, 1, 0x80ffffffu, 0xff000000u, 0, 0);
        i740_vertex(v + 8, 250, 20, 0, 1, 0x80ffffffu, 0xff000000u, 0, 0);
        i740_vertex(v + 16, 150, 120, 0, 1, 0x80ffffffu, 0xff000000u, 0, 0);
    }
    i740_emit_reg(&e, I740_R_BLEND, 0);
    if (textures) {
        uint32_t bus = TEXBUS;
        i740_emit_texture(&e, 1, I740_TF_ARGB4444, I740_TL_WIDE, 3, 3, &bus);
        i740_emit_reg(&e, I740_R_TEXTURE, 1);
        i740_emit_reg(&e, I740_R_TEXBLEND, I740_TB_REPLACE);
        v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 2);
        if (v) {
            i740_vertex(v + 0, 260, 20, 0, 1, 0xffffffffu, 0xff000000u, 0, 0);
            i740_vertex(v + 8, 316, 20, 0, 1, 0xffffffffu, 0xff000000u, 1, 0);
            i740_vertex(v + 16, 316, 76, 0, 1, 0xffffffffu, 0xff000000u, 1, 1);
            i740_vertex(v + 24, 260, 20, 0, 1, 0xffffffffu, 0xff000000u, 0, 0);
            i740_vertex(v + 32, 316, 76, 0, 1, 0xffffffffu, 0xff000000u, 1, 1);
            i740_vertex(v + 40, 260, 76, 0, 1, 0xffffffffu, 0xff000000u, 0, 1);
        }
        i740_emit_reg(&e, I740_R_TEXTURE, 0);
        i740_emit_reg(&e, I740_R_TEXBLEND, I740_TB_MODULATE);
    }
    i740_emit_fog_colour(&e, 0x00ffff00u);
    i740_emit_reg(&e, I740_R_FOG, 1);
    v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1);
    if (v) {
        i740_vertex(v + 0, 20, 140, 0, 1, 0x000000ffu, 0x00000000u, 0, 0);    /* fully fogged */
        i740_vertex(v + 8, 100, 140, 0, 1, 0x000000ffu, 0x00000000u, 0, 0);
        i740_vertex(v + 16, 20, 190, 0, 1, 0x000000ffu, 0x00000000u, 0, 0);
    }
    i740_emit_reg(&e, I740_R_FOG, 0);
    {
        uint32_t rows[32];
        for (int i = 0; i < 32; ++i) rows[i] = (i & 1) ? 0x55555555u : 0xaaaaaaaau;
        i740_emit_stipple(&e, rows);
    }
    i740_emit_reg(&e, I740_R_STIPPLE, 1);
    v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1);
    if (v) {
        i740_vertex(v + 0, 150, 140, 0, 1, 0x00ffffffu, 0xff000000u, 0, 0);
        i740_vertex(v + 8, 230, 140, 0, 1, 0x00ffffffu, 0xff000000u, 0, 0);
        i740_vertex(v + 16, 150, 190, 0, 1, 0x00ffffffu, 0xff000000u, 0, 0);
    }
    i740_emit_reg(&e, I740_R_STIPPLE, 0);
    v = i740_emit_prim(&e, I740_KIND_LINES, 1);
    if (v) {
        i740_vertex(v + 0, 240, 100, 0, 1, 0x00ffff00u, 0xff000000u, 0, 0);
        i740_vertex(v + 8, 310, 190, 0, 1, 0x00ffff00u, 0xff000000u, 0, 0);
    }
    i740_emit_flush(&e);
    i740_emit_copy(&e, PITCH, layout.back, layout.front, W, H);
    return e.overflow ? 0 : e.n;
}

static uint16_t px(uint32_t base, int x, int y) { uint16_t v; memcpy(&v, local + base + (uint32_t)y * PITCH + (uint32_t)x * 2, 2); return v; }

static void test_layout_and_info(void)
{
    /* the vendor's three captured colour records (docs: State records 81) */
    CHECK(i740_3d_colour_info(136, 64) == 0x04221e10u);
    CHECK(i740_3d_colour_info(208, 52) == 0x04341819u);
    CHECK(i740_3d_colour_info(72, 200) == 0x04126208u);
    CHECK(i740_colour_info(136, 64) == i740_3d_colour_info(136, 64));
    /* vendor mip chain of a 64x64 ARGB4444 texture: +0x2000 +0x800 +0x400 +0x200 +0x100 +0x100 */
    static const uint32_t step[6] = { 0x2000, 0x800, 0x400, 0x200, 0x100, 0x100 };
    for (unsigned l = 0; l < 6; ++l) {
        CHECK(i740_3d_level_bytes(I740_3D_TEX_ARGB4444, 6, 6, l) == step[l]);
        CHECK(i740_tex_level_bytes(16, 6, 6, l) == step[l]);
    }
    /* captured strip layout of a 16x16 RGB565 texture: (4,0) at byte 0x100, (0,1) at 8 */
    CHECK(i740_tex_byte(16, 16, 4, 0) == 0x100 && i740_tex_byte(16, 16, 0, 1) == 8);
    CHECK(i740_tex_byte(16, 4, 4, 0) == 0x100);  /* 32x4: strip stride 256 */
    struct i740_3d_layout l;
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 0, 4u << 20, TEXBUS, TEXBYTES, &l) == 0 && l.back == 0x96000 && l.depth == 0x12c000);
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 1u << 20, 4u << 20, TEXBUS, TEXBYTES, &l) == 0 && l.back == 0x100000 && l.depth == 0x196000);
    /* the DDX's cursor page after the scanout pushes the planes up one page */
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 0x97000, 4u << 20, TEXBUS, TEXBYTES, &l) == 0 && l.back == 0x97000);
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 0, 1u << 20, TEXBUS, TEXBYTES, &l) == -ENOSPC);
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 3u << 20, 4u << 20, TEXBUS, TEXBYTES, &l) == -ENOSPC);
    CHECK(i740_3d_plan(640, 480, 32, 2560, 0, 0, 8u << 20, TEXBUS, TEXBYTES, &l) == -EOPNOTSUPP);
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 0, 4u << 20, TEXBUS, 4096, &l) == -EINVAL);
    /* no AGP: a session without texture range; the verifier refuses texture records */
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 0, 4u << 20, 0, 0, &l) == 0 && !l.texture_bytes);
}

static void test_verifier_rules(void)
{
    uint32_t b[256];
    unsigned n;
    struct i740_emit e;
    uint32_t *v;
#define START() (i740_emit_init(&e, b, 256), i740_emit_colour(&e, layout.back, PITCH, H))
#define TRI() do { v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1); i740_vertex(v, 1, 1, 0, 1, 0, 0, 0, 0); \
        i740_vertex(v + 8, 9, 1, 0, 1, 0, 0, 0, 0); i740_vertex(v + 16, 1, 9, 0, 1, 0, 0, 0, 0); } while (0)
    START(); TRI(); CHECK(verify(b, e.n) == 0);
    /* no colour buffer yet */
    i740_emit_init(&e, b, 256); TRI(); CHECK(verify(b, e.n) == -EINVAL);
    /* colour buffer not the owner's, or a forged info word */
    i740_emit_init(&e, b, 256); i740_emit_colour(&e, layout.depth, PITCH, H); TRI(); CHECK(verify(b, e.n) == -EINVAL);
    i740_emit_init(&e, b, 256); i740_emit_colour(&e, layout.back, PITCH, H + 64); TRI(); CHECK(verify(b, e.n) == -EINVAL);
    /* Z test without a depth record */
    START(); i740_emit_reg(&e, I740_R_ZTEST, 1); TRI(); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_depth(&e, layout.depth, PITCH); i740_emit_reg(&e, I740_R_ZTEST, 1); TRI(); CHECK(verify(b, e.n) == 0);
    START(); i740_emit_depth(&e, layout.back, PITCH); CHECK(verify(b, e.n) == -EINVAL);
    /* register values outside the documented sets */
    START(); i740_emit_reg(&e, I740_R_ZFUNC, 9); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_reg(&e, I740_R_SRCBLEND, 0); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_reg(&e, 0x17, 0); CHECK(verify(b, e.n) == -EINVAL);      /* undocumented: default only */
    START(); i740_emit_reg(&e, 0x17, 1); CHECK(verify(b, e.n) == 0);
    START(); i740_emit_reg(&e, 0x27, 0); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_word(&e, 0x21030001u); CHECK(verify(b, e.n) == -EINVAL); /* reserved bits 28:24 */
    /* parser instructions: only the flush */
    START(); i740_emit_word(&e, 0x80020000u); i740_emit_word(&e, 0); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_word(&e, 0x80000001u); i740_emit_word(&e, 0); i740_emit_word(&e, 0); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_word(&e, 0xA0000000u); i740_emit_word(&e, 0x80080000u); CHECK(verify(b, e.n) == 0);
    START(); i740_emit_word(&e, 0xA0000001u); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_word(&e, 0xC0000000u); CHECK(verify(b, e.n) == -EINVAL);
    /* vertices: outside the surface, NaN, z out of [0,1], negative rhw, a wrong count word */
    START(); TRI(); v[8] = i740_f2u((float)W + 2); CHECK(verify(b, e.n) == -EINVAL);
    START(); TRI(); v[1] = 0x7fc00000u; CHECK(verify(b, e.n) == -EINVAL);
    START(); TRI(); v[2] = i740_f2u(1.5f); CHECK(verify(b, e.n) == -EINVAL);
    START(); TRI(); v[3] = i740_f2u(-1.f); CHECK(verify(b, e.n) == -EINVAL);
    START(); TRI(); v[-1] = 1; CHECK(verify(b, e.n) == -EINVAL);
    START(); TRI(); v[-2] |= 0x20000; CHECK(verify(b, e.n) == -EINVAL);          /* kind 2 */
    START(); TRI(); CHECK(verify(b, e.n - 1) == -EINVAL);                       /* truncated */
    /* textures: inside the granted range, every level, known formats only */
    {
        uint32_t bus[4] = { TEXBUS, TEXBUS + 0x2000, TEXBUS + 0x2800, TEXBUS + 0x2c00 };
        START(); i740_emit_texture(&e, 4, I740_TF_RGB565, I740_TL_WIDE, 6, 6, bus); CHECK(verify(b, e.n) == 0);
        bus[3] = TEXBUS + TEXBYTES - 0x100; START(); i740_emit_texture(&e, 4, I740_TF_RGB565, I740_TL_WIDE, 6, 6, bus);
        CHECK(verify(b, e.n) == -EINVAL);
        bus[3] = TEXBUS - 0x1000; START(); i740_emit_texture(&e, 4, I740_TF_RGB565, I740_TL_WIDE, 6, 6, bus);
        CHECK(verify(b, e.n) == -EINVAL);
        bus[3] = TEXBUS + 0x2c00; START(); i740_emit_texture(&e, 4, 0x0295, I740_TL_WIDE, 6, 6, bus); CHECK(verify(b, e.n) == -EINVAL);
        START(); i740_emit_texture(&e, 4, I740_TF_RGB565, 0x0200, 6, 6, bus); CHECK(verify(b, e.n) == -EINVAL);
        START(); i740_emit_texture(&e, 4, I740_TF_RGB565, I740_TL_WIDE, 6, 7, bus); CHECK(verify(b, e.n) == -EINVAL);
        /* paletted texture enabled without a palette */
        START(); i740_emit_texture(&e, 1, I740_TF_CI8_565, I740_TL_WIDE, 4, 4, bus); i740_emit_reg(&e, I740_R_TEXTURE, 1); TRI();
        CHECK(verify(b, e.n) == -EINVAL);
        uint16_t pal[4] = { 1, 2, 3, 4 };
        START(); i740_emit_texture(&e, 1, I740_TF_CI8_565, I740_TL_WIDE, 4, 4, bus); i740_emit_palette(&e, pal, 4);
        i740_emit_reg(&e, I740_R_TEXTURE, 1); TRI(); CHECK(verify(b, e.n) == 0);
        START(); i740_emit_reg(&e, I740_R_TEXTURE, 1); TRI(); CHECK(verify(b, e.n) == -EINVAL);  /* no texture */
    }
    /* 2D packets: fills inside one surface, the back-to-front copy, nothing else */
    START(); i740_emit_fill(&e, PITCH, layout.back + 2 * PITCH + 4, 7, 10, 10); CHECK(verify(b, e.n) == 0);
    START(); i740_emit_fill(&e, PITCH, layout.back + (H - 1) * PITCH, 7, 1, 2); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_fill(&e, PITCH, layout.back + 600, 7, 30, 1); CHECK(verify(b, e.n) == -EINVAL); /* row overrun */
    START(); i740_emit_fill(&e, PITCH, layout.depth + layout.depth, 7, 1, 1); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_copy(&e, PITCH, layout.back, layout.front, W, H); CHECK(verify(b, e.n) == 0);
    START(); i740_emit_copy(&e, PITCH, layout.front, layout.back, W, H); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_copy(&e, PITCH, layout.back + 2, layout.front, 4, 4); CHECK(verify(b, e.n) == -EINVAL);
    START(); i740_emit_fill(&e, PITCH, layout.back, 7, 4, 4); b[e.n - 7] = 0x000000CCu ^ 0x100u; CHECK(verify(b, e.n) == -EINVAL);
    /* a refused stream leaves the state untouched */
    {
        struct i740_3d_state s = {0};
        START(); CHECK(i740_3d_verify(&bind, &s, b, e.n) == 0 && s.colour);
        struct i740_3d_state before = s;
        i740_emit_init(&e, b, 256); i740_emit_reg(&e, I740_R_ZTEST, 1); i740_emit_reg(&e, 0x30, 0);
        CHECK(i740_3d_verify(&bind, &s, b, e.n) == -EINVAL && !memcmp(&s, &before, sizeof s));
        i740_emit_init(&e, b, 256); TRI(); CHECK(i740_3d_verify(&bind, &s, b, e.n) == 0);  /* colour retained */
    }
    n = 0; (void)n;
#undef START
#undef TRI
}

/* fx-i740 round 3: no texture range, and the one-buffer instruction cap */
static void test_round3_rules(void)
{
    static uint32_t b[4096];
    struct i740_emit e;
    struct i740_3d_state s;
    struct i740_3d_binding plain = bind;
    plain.texture_bus = 0; plain.texture_bytes = 0;
    i740_emit_init(&e, b, 4096); i740_emit_colour(&e, layout.back, PITCH, H);
    { const uint32_t bus[1] = { TEXBUS }; i740_emit_texture(&e, 1, I740_TF_RGB565, 0x0100u, 3, 3, bus); }
    memset(&s, 0, sizeof s); CHECK(i740_3d_verify(&bind, &s, b, e.n) == 0);
    memset(&s, 0, sizeof s); CHECK(i740_3d_verify(&plain, &s, b, e.n) == -EINVAL);
    i740_emit_init(&e, b, 4096); i740_emit_colour(&e, layout.back, PITCH, H);
    memset(&s, 0, sizeof s); CHECK(i740_3d_verify(&plain, &s, b, e.n) == 0); /* untextured streams still verify */
    for (unsigned tris = 85; tris <= 86; ++tris) {
        i740_emit_init(&e, b, 4096); i740_emit_colour(&e, layout.back, PITCH, H);
        uint32_t *v = i740_emit_prim(&e, I740_KIND_TRIANGLES, tris);
        for (unsigned k = 0; k < tris * 3u; ++k) i740_vertex(v + k * 8u, 1 + (k % 3u) * 4, 1 + (k % 2u) * 4, 0, 1, 0, 0, 0, 0);
        memset(&s, 0, sizeof s);
        /* 85 triangles: 2042 dwords (fits); 86: 2066 (no 8 KiB buffer holds it) */
        CHECK(i740_3d_verify(&bind, &s, b, e.n) == (tris == 85 ? 0 : -EINVAL));
        CHECK(i740_3d_insn_dwords(b + 3, e.n - 3) == tris * 24u + 2u);
    }
}

/* ---- executor ---- */
/* The fake chip: LP FIFO entries, then the batch chain the kick names, read
 * from the fake system memory with every length, alignment and tail checked
 * as docs/design/i740-3d-commands.md "Transport" describes it. */
#define BATCH_BUS 0x00400000u
#define FENCE_BUS (BATCH_BUS + I740_3D_BATCH_BYTES)
static uint32_t batch_mem[I740_3D_BATCH_BYTES / 4 + 1024];
struct fake_io {
    uint32_t written[16384]; unsigned n;   /* the instruction words the chip executed */
    uint32_t kick[2]; unsigned kicks, fifo_words, buffers;
    unsigned stall_fifo, drop_fence, used, publishes, chain_errors, kernel_flushes;
    int idle_rc; uint64_t clock; uint32_t fence;
};
static struct i740_3d_batch test_batch = { batch_mem, BATCH_BUS, &batch_mem[I740_3D_BATCH_BYTES / 4], FENCE_BUS };
static void chip_run(struct fake_io *f)
{
    uint32_t q = (f->kick[0] & 0xffffu) + 1u, bus = f->kick[1];
    if ((f->kick[0] & 0xffff0000u) != I740_3D_BATCH) { f->chain_errors++; return; }
    for (unsigned hops = 0; hops < I740_3D_BUFFERS + 1; ++hops) {
        if (bus < BATCH_BUS || (bus & 7u) || bus - BATCH_BUS + q * 8u > I740_3D_BATCH_BYTES) { f->chain_errors++; return; }
        const uint32_t *b = batch_mem + (bus - BATCH_BUS) / 4u;
        unsigned len = q * 2u, at = 0;
        f->buffers++;
        bus = 0;
        while (at < len) {
            unsigned k = i740_3d_insn_dwords(b + at, len - at);
            if (!k) { f->chain_errors++; return; }
            if (b[at] >> 16 == I740_3D_BATCH >> 16) {
                if (at + 2u != len || (at & 1u)) { f->chain_errors++; return; } /* last, qword aligned */
                q = (b[at] & 0xffffu) + 1u; bus = b[at + 1];
            } else if (b[at] == I740_3D_STORE) {
                /* the kernel's closing flush precedes its fence: not a client word */
                if (f->n && f->written[f->n - 1] == I740_3D_FLUSH && at && b[at - 1] == I740_3D_FLUSH) { f->n--; f->kernel_flushes++; }
                if (b[at + 1] == FENCE_BUS && !f->drop_fence) f->fence = b[at + 2];
            } else if (b[at] != I740_3D_NOP) {
                for (unsigned i = 0; i < k && f->n < 16384; ++i) f->written[f->n++] = b[at + i];
            }
            at += k;
        }
        if (!bus) return;
    }
    f->chain_errors++;
}
static uint8_t fio_read8(void *c, uint32_t off)
{
    struct fake_io *f = c;
    if (off != I740_3D_LP_FIFO_COUNT) abort();
    if (f->stall_fifo) return 15;
    f->used = 0; /* drains as soon as it is read */
    return (uint8_t)f->used;
}
static void fio_write32(void *c, uint32_t off, uint32_t v)
{
    struct fake_io *f = c;
    if (off != I740_3D_LP_FIFO) abort();
    if (++f->used > 15) abort(); /* overflow of the 16-entry FIFO */
    f->kick[f->fifo_words++ & 1u] = v;
    if (!(f->fifo_words & 1u)) { f->kicks++; chip_run(f); }
}
static uint64_t fio_now(void *c) { struct fake_io *f = c; return f->clock += 10; }
static int fio_idle(void *c) { struct fake_io *f = c; return f->idle_rc; }
static void fio_publish(void *c) { struct fake_io *f = c; f->publishes++; }
static uint32_t fio_fence(void *c) { struct fake_io *f = c; return f->fence; }
static unsigned pauses;
static void fio_pause(void *c) { (void)c; pauses++; }
#define FAKE_IO(f) { &(f), fio_read8, fio_write32, fio_now, fio_idle, fio_publish, fio_fence, fio_pause }

static void test_executor(void)
{
    static struct fake_io f;
    static uint32_t big[I740_3D_MAX_DWORDS];
    struct i740_3d_io io = FAKE_IO(f);
    uint32_t words[40], kick[2];
    for (unsigned i = 0; i < 40; ++i) words[i] = 0x20000000u | i;
    memset(&f, 0, sizeof f);
    CHECK(i740_3d_execute(&io, &test_batch, words, 40, 5, 100000) == 0 && f.n == 40 &&
          !memcmp(f.written, words, sizeof words) && f.fence == 5 && f.kicks == 1 && f.buffers == 1 &&
          f.publishes == 1 && !f.chain_errors && f.kernel_flushes == 1);
    /* one buffer: 40 words, fence (3), pad to a qword: 44 dwords = 22 qwords */
    CHECK(f.kick[0] == (I740_3D_BATCH | 21u) && f.kick[1] == BATCH_BUS);
    memset(&f, 0, sizeof f); f.stall_fifo = 1;
    CHECK(i740_3d_execute(&io, &test_batch, words, 40, 6, 1000) == -EBUSY && f.fifo_words == 0);
    memset(&f, 0, sizeof f); f.drop_fence = 1; pauses = 0;
    CHECK(i740_3d_execute(&io, &test_batch, words, 40, 7, 1000) == -EBUSY && f.kicks == 1 && pauses > 0);
    memset(&f, 0, sizeof f); f.idle_rc = -EIO;
    CHECK(i740_3d_execute(&io, &test_batch, words, 40, 8, 100000) == -EIO && f.n == 40);
    CHECK(i740_3d_execute(&io, &test_batch, words, 0, 9, 1000) == -EINVAL);
    CHECK(i740_3d_execute(&io, &test_batch, words, 40, 0, 1000) == -EINVAL);
    /* a full stream of one-dword instructions: five chained buffers, every word in order */
    for (unsigned i = 0; i < I740_3D_MAX_DWORDS; ++i) big[i] = 0x20000000u | (i & 0xffffu);
    memset(&f, 0, sizeof f);
    CHECK(i740_3d_execute(&io, &test_batch, big, I740_3D_MAX_DWORDS, 10, 100000) == 0 &&
          f.n == I740_3D_MAX_DWORDS && !memcmp(f.written, big, sizeof big) && f.buffers == 5 && !f.chain_errors);
    /* worst packing: 1023-dword instructions, one per buffer; odd and even counts both chain */
    for (unsigned k = 0; k < 8; ++k) {
        big[k * 1023u] = I740_3D_PRIM(I740_3D_KIND_TRIANGLES, 1021u);
        for (unsigned i = 1; i < 1023u; ++i) big[k * 1023u + i] = k * 4096u + i;
    }
    memset(&f, 0, sizeof f);
    CHECK(i740_3d_execute(&io, &test_batch, big, 8u * 1023u, 11, 100000) == 0 && f.n == 8u * 1023u &&
          !memcmp(f.written, big, 8u * 1023u * 4u) && f.buffers == 8 && !f.chain_errors && f.fence == 11);
    big[0] = I740_3D_PRIM(I740_3D_KIND_TRIANGLES, 1022u); /* 1024 + 1023: still one per buffer */
    CHECK(i740_3d_batch_build(&test_batch, big, 1024u, 12, kick) == 1);
    big[0] = I740_3D_PRIM(I740_3D_KIND_TRIANGLES, 2043u); /* 2045 dwords: no buffer holds it */
    CHECK(i740_3d_batch_build(&test_batch, big, 2045u, 12, kick) == 0);
    struct i740_3d_batch odd = test_batch; odd.bus += 4u;
    CHECK(i740_3d_batch_build(&odd, words, 40, 12, kick) == 0);
}

/* ---- owner ---- */
static struct fake_io ofio;
static int reset_calls, quarantines;
static int copy_ok(void *ctx, void *k, const void *c, unsigned bytes) { (void)ctx; memcpy(k, c, bytes); return 0; }
static int reset_ok(void *ctx) { (void)ctx; reset_calls++; return 0; }
static void quarantine(void *ctx, const char *why) { (void)ctx; (void)why; quarantines++; }

static void test_owner(void)
{
    static struct i740_3d_owner o;
    static uint32_t frame[4096];
    struct i740_3d_owner_ops ops = { .ctx = 0, .io = FAKE_IO(ofio), .batch = test_batch,
        .copy_from = copy_ok, .reset_graphics = reset_ok, .quarantine = quarantine };
    unsigned gen = 0, n = feature_scene(frame, 4096, 1);
    CHECK(n > 0);
    memset(&o, 0, sizeof o);
    CHECK(i740_3d_owner_open(&o, &layout, &ops, 9, &gen) == 0 && gen == 1);
    CHECK(i740_3d_owner_open(&o, &layout, &ops, 9, &gen) == -EBUSY);
    memset(&ofio, 0, sizeof ofio);
    CHECK(i740_3d_owner_submit(&o, 8, gen, frame, n) == -EPERM);
    CHECK(i740_3d_owner_submit(&o, 9, gen + 1, frame, n) == -ESTALE);
    CHECK(i740_3d_owner_submit(&o, 9, gen, frame, n) == 0);
    /* the prologue went first: flush, 39 registers at their defaults, flush */
    CHECK(ofio.n == I740_3D_PROLOGUE_DWORDS + n && ofio.written[0] == I740_3D_FLUSH && ofio.written[1] == 0x2000000fu &&
          ofio.written[I740_3D_PROLOGUE_DWORDS - 1] == I740_3D_FLUSH && ofio.written[I740_3D_PROLOGUE_DWORDS] == frame[0]);
    unsigned before = ofio.n;
    frame[5] ^= 0x40u; /* forge the depth offset: refused, nothing written */
    CHECK(i740_3d_owner_submit(&o, 9, gen, frame, n) == -EINVAL && ofio.n == before && o.refusals == 1);
    frame[5] ^= 0x40u;
    CHECK(i740_3d_owner_submit(&o, 9, gen, frame, n) == 0 && ofio.n == before + n);
    CHECK(o.fence_seq == 3 && ofio.fence == 3 && !ofio.chain_errors);
    /* a lost fence quarantines; later submissions are refused until revoke proves idle */
    ofio.drop_fence = 1;
    CHECK(i740_3d_owner_submit(&o, 9, gen, frame, n) == -EBUSY && o.quarantined && quarantines == 1);
    CHECK(i740_3d_owner_submit(&o, 9, gen, frame, n) == -EIO);
    ofio.drop_fence = 0;
    CHECK(i740_3d_owner_close(&o) == -EBUSY);
    CHECK(i740_3d_owner_revoke(&o) == 0 && !o.quarantined);
    CHECK(i740_3d_owner_submit(&o, 9, gen, frame, n) == -ESTALE);
    CHECK(i740_3d_owner_restore2d(&o) == 0 && reset_calls == 1);
    CHECK(i740_3d_owner_close(&o) == 0 && o.state == I740_3D_CLOSED);
    CHECK(i740_3d_owner_open(&o, &layout, &ops, 9, &gen) == 0 && gen == 2);
    /* a layout that is not the planner's is not the owner's */
    struct i740_3d_layout forged = layout;
    forged.depth += 4096;
    static struct i740_3d_owner o2;
    CHECK(i740_3d_owner_open(&o2, &forged, &ops, 9, &gen) == -EINVAL);
}

/* ---- chip model ---- */
static void store_test_texture(void)
{
    uint16_t img[64];
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) img[y * 8 + x] = ((x ^ y) & 1) ? 0xff00u : 0xf0f0u; /* opaque red / opaque green */
    i740_tex_store(I740_TF_ARGB4444, 8, 8, img, texmem);
}

static void test_model(void)
{
    static uint32_t frame[4096];
    struct i740_model m;
    struct i740_emit e;
    uint32_t *v;
    memset(local, 0, LOCAL);
    store_test_texture();
    /* first triangle: smooth red/green/blue */
    i740_emit_init(&e, frame, 4096);
    i740_emit_colour(&e, layout.back, PITCH, H);
    v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1);
    i740_vertex(v, 10, 10, 0, 1, 0x00ff0000u, 0, 0, 0);
    i740_vertex(v + 8, 110, 10, 0, 1, 0x0000ff00u, 0, 0, 0);
    i740_vertex(v + 16, 10, 110, 0, 1, 0x000000ffu, 0, 0, 0);
    CHECK(verify(frame, e.n) == 0);
    model_init(&m, &bind, local, texmem);
    CHECK(model_run(&m, frame, e.n) == 0 && m.violations == 0);
    CHECK(m.pixels > 4900 && m.pixels < 5100);   /* area 5000 */
    CHECK(px(layout.back, 11, 11) >> 11 > 28);    /* near the red vertex */
    CHECK(((px(layout.back, 105, 12) >> 5) & 63) > 56);
    CHECK((px(layout.back, 12, 105) & 31) > 28);
    CHECK(px(layout.back, 100, 100) == 0);        /* outside: untouched */
    printf("i740 model: first triangle %u pixels, centre %04x\n", m.pixels, px(layout.back, 40, 40));

    /* feature scene */
    unsigned n = feature_scene(frame, 4096, 1);
    CHECK(n && verify(frame, n) == 0);
    memset(local, 0, LOCAL);
    model_init(&m, &bind, local, texmem);
    CHECK(model_run(&m, frame, n) == 0 && m.violations == 0);
    CHECK(px(layout.front, 300, 5) == 0x0010);                 /* cleared, then copied to front */
    CHECK(px(layout.front, 30, 30) >> 11 == 31);               /* red, behind nothing */
    CHECK(((px(layout.front, 50, 50) >> 5) & 63) == 63 && px(layout.front, 50, 50) >> 11 == 0); /* green wins Z */
    uint16_t blended = px(layout.front, 160, 30);              /* white at alpha 0.5 over dark blue */
    CHECK((blended >> 11) >= 15 && (blended >> 11) <= 16 && (blended & 31) >= 23 && (blended & 31) <= 24);
    uint16_t t0 = px(layout.front, 262, 22), t1 = px(layout.front, 270, 22);
    CHECK(t0 != t1 && (t0 == 0xf800 || t0 == 0x07e0) && (t1 == 0xf800 || t1 == 0x07e0)); /* checker texels */
    CHECK(px(layout.front, 25, 145) == 0xffe0);                /* fog colour (yellow) */
    CHECK(px(layout.front, 160, 150) != px(layout.front, 161, 150)); /* stipple alternates */
    CHECK(px(layout.front, 308, 188) == 0xffe0 && px(layout.front, 310, 190) == 0xffe0); /* the yellow line */
    CHECK(px(layout.depth >= layout.back ? layout.depth : 0, 50, 50) == (uint16_t)(0.25f * 65535.f + 0.5f));
    printf("i740 model: feature scene %u dwords, %u fragments, %u instructions\n", n, m.pixels, m.instructions);
}

/* ---- fx-i740 round 5: the model's LOD and fill rules from Intel's driver ----
 * A 16x16 RGB565 texture with five solid levels (16, 8, 4, 2, 1 texels: red, green,
 * blue, white, yellow), drawn as axis-aligned squares whose size fixes the LOD:
 * 16/size texels per pixel. Register 0x13 is the bias (0x78 nearest mip, 0x70 linear
 * mip, as Intel's OpenGL layer writes them); the D3D HAL's 16 (bias - 1) maps 0x70 to
 * Direct3D's bias 0. */
static const uint16_t level_colour[5] = {0xf800, 0x07e0, 0x001f, 0xffff, 0xffe0};
static uint16_t lod_square(float size, unsigned minf, unsigned mipmode, unsigned bias, float u0)
{
    static uint32_t frame[512];
    uint32_t bus[5], at = 0;
    struct i740_emit e;
    struct i740_model m;
    for (unsigned l = 0; l < 5; ++l) {
        unsigned n = 16u >> l;
        static uint16_t img[256];
        for (unsigned i = 0; i < n * n; ++i) img[i] = level_colour[l];
        bus[l] = TEXBUS + at;
        i740_tex_store(I740_TF_RGB565, n, n, img, texmem + at);
        at += i740_tex_level_bytes(16, 4, 4, l);
    }
    memset(local, 0, LOCAL);
    i740_emit_init(&e, frame, 512);
    i740_emit_colour(&e, layout.back, PITCH, H);
    i740_emit_texture(&e, 5, I740_TF_RGB565, I740_TL_WIDE, 4, 4, bus);
    i740_emit_reg(&e, I740_R_TEXTURE, 1);
    i740_emit_reg(&e, I740_R_TEXBLEND, I740_TB_REPLACE);
    i740_emit_reg(&e, I740_R_MINF, minf);
    i740_emit_reg(&e, I740_R_MIPMODE, mipmode);
    i740_emit_reg(&e, I740_R_MIPAUX, bias);
    uint32_t *v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 2);
    float x0 = 100, y0 = 50, x1 = x0 + size, y1 = y0 + size;
    i740_vertex(v + 0, x0, y0, 0, 1, 0xffffffffu, 0xff000000u, u0, 0);
    i740_vertex(v + 8, x1, y0, 0, 1, 0xffffffffu, 0xff000000u, u0 + 1, 0);
    i740_vertex(v + 16, x1, y1, 0, 1, 0xffffffffu, 0xff000000u, u0 + 1, 1);
    i740_vertex(v + 24, x0, y0, 0, 1, 0xffffffffu, 0xff000000u, u0, 0);
    i740_vertex(v + 32, x1, y1, 0, 1, 0xffffffffu, 0xff000000u, u0 + 1, 1);
    i740_vertex(v + 40, x0, y1, 0, 1, 0xffffffffu, 0xff000000u, u0, 1);
    /* fx-i740 round 6: the verifier admits the whole 7-bit bias (and the HAL's
     * sign-extended form, test_lod_bias_register) */
    CHECK((verify(frame, e.n) == 0) == (bias <= 0x7fu || bias >= 0xffc0u));
    model_init(&m, &bind, local, texmem);
    CHECK(model_run(&m, frame, e.n) == 0 && m.violations == 0);
    return px(layout.back, 100, 50);
}
static void test_model_lod_and_fill(void)
{
    /* nearest mip (minf 3, mip mode 4, bias 0x78): the nearest level, OpenGL's rule */
    CHECK(lod_square(64, 3, 4, 0x78, 0) == level_colour[0]);    /* LOD -2: magnified, level 0 */
    CHECK(lod_square(16, 3, 4, 0x78, 0) == level_colour[0]);    /* LOD 0 */
    CHECK(lod_square(8, 3, 4, 0x78, 0) == level_colour[1]);     /* LOD 1 */
    CHECK(lod_square(4, 3, 4, 0x78, 0) == level_colour[2]);     /* LOD 2 */
    CHECK(lod_square(6.06f, 3, 4, 0x78, 0) == level_colour[1]); /* LOD 1.40: rounds down */
    CHECK(lod_square(5.28f, 3, 4, 0x78, 0) == level_colour[2]); /* LOD 1.60: rounds up */
    CHECK(lod_square(1, 3, 4, 0x78, 0) == level_colour[4]);     /* LOD 4: the last level */
    /* register 0x13 as Direct3D's bias: 0x70 truncates (LOD 1.6 -> level 1), 0x00 is +1 level */
    CHECK(lod_square(5.28f, 3, 4, 0x70, 0) == level_colour[1]);
    CHECK(lod_square(8, 3, 4, 0x00, 0) == level_colour[2]);
    CHECK(lod_square(4, 3, 4, 0x60, 0) == level_colour[1]);     /* -32: one level down */
    /* linear mip (mip mode 0, bias 0x70): LOD 1.5 blends green and blue half and half */
    uint16_t mix = lod_square(5.657f, 3, 0, 0x70, 0);
    CHECK(((mix >> 5) & 63) >= 30 && ((mix >> 5) & 63) <= 33 && (mix & 31) >= 15 && (mix & 31) <= 16 && !(mix >> 11));
    /* minification without mip levels (minf 1) stays on level 0 */
    CHECK(lod_square(4, 1, 4, 0x78, 0) == level_colour[0]);
    /* top-left rule: two triangles sharing the diagonal of a square cover its 64 pixels
     * once each; the right column and bottom row (x = 108, y = 58) are outside */
    {
        static uint32_t frame[256];
        struct i740_emit e;
        struct i740_model m;
        memset(local, 0, LOCAL);
        i740_emit_init(&e, frame, 256);
        i740_emit_colour(&e, layout.back, PITCH, H);
        i740_emit_reg(&e, I740_R_BLEND, 1);
        i740_emit_reg(&e, I740_R_SRCBLEND, I740_BF_ONE);
        i740_emit_reg(&e, I740_R_DSTBLEND, I740_BF_ONE);
        uint32_t *v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 2);
        i740_vertex(v + 0, 100, 50, 0, 1, 0x00100000u, 0xff000000u, 0, 0);
        i740_vertex(v + 8, 108, 50, 0, 1, 0x00100000u, 0xff000000u, 0, 0);
        i740_vertex(v + 16, 108, 58, 0, 1, 0x00100000u, 0xff000000u, 0, 0);
        i740_vertex(v + 24, 100, 50, 0, 1, 0x00100000u, 0xff000000u, 0, 0);
        i740_vertex(v + 32, 108, 58, 0, 1, 0x00100000u, 0xff000000u, 0, 0);
        i740_vertex(v + 40, 100, 58, 0, 1, 0x00100000u, 0xff000000u, 0, 0);
        CHECK(verify(frame, e.n) == 0);
        model_init(&m, &bind, local, texmem);
        CHECK(model_run(&m, frame, e.n) == 0 && m.violations == 0 && m.pixels == 64);
        unsigned once = 0;
        for (int y = 50; y < 58; ++y) for (int x = 100; x < 108; ++x) once += px(layout.back, x, y) == px(layout.back, 100, 50);
        CHECK(once == 64 && px(layout.back, 100, 50) && !px(layout.back, 108, 54) && !px(layout.back, 104, 58));
    }
    printf("i740 model: LOD with register 0x13 bias (nearest/linear mip), top-left fill rule PASS\n");
}

/* ---- fx-i740 round 6: register 13 as the LOD bias over its whole range ----
 * The renderer's GL_EXT_texture_lod_bias value (i740_lod_bias: base -16 linear
 * mip, -8 otherwise, plus truncated 16 x bias, clamped to -64..63 as Intel's
 * HAL clamps D3DRENDERSTATE_MIPMAPLODBIAS); the verifier's admitted forms (7-bit,
 * and the HAL's 0xFFC0..0xFFFF); the model takes bits 6:0 of either form. */
static void test_lod_bias_register(void)
{
    static const struct { int base; float bias; uint16_t r; } cases[] = {
        {-16, 0.0f, 0x70}, {-8, 0.0f, 0x78}, {-8, 1.0f, 0x08}, {-16, 1.0f, 0x00}, {-16, -1.0f, 0x60},
        {-16, 4.0f, 0x30}, {-8, 4.0f, 0x38}, {-16, 4.9375f, 0x3f}, {-16, 6.0f, 0x3f},
        {-16, -3.0f, 0x40}, {-16, -4.0f, 0x40}, {-8, -3.5f, 0x40}, {-8, -3.0f, 0x48},
        {-8, 0.53f, 0x00},   /* -8 + 8.48 truncates to 0 */
        {-8, -0.53f, 0x70},  /* -8 - 8.48 truncates toward zero to -16 */
        {-16, 0.03f, 0x71},  /* -15.52 truncates toward zero to -15, as the HAL's ftol of 16 (bias - 1) */
        {-16, -0.03f, 0x70}, /* -16.48 truncates to -16 */
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (i740_lod_bias(cases[i].base, cases[i].bias) != cases[i].r)
            fprintf(stderr, "lod bias %d %+.4f -> %#x, expected %#x\n", cases[i].base, (double)cases[i].bias,
                    i740_lod_bias(cases[i].base, cases[i].bias), cases[i].r);
        CHECK(i740_lod_bias(cases[i].base, cases[i].bias) == cases[i].r);
    }
    float nan; uint32_t bits = 0x7fc00000u; memcpy(&nan, &bits, 4);
    CHECK(i740_lod_bias(-8, nan) == 0x78 && i740_lod_bias(-16, nan) == 0x70);
    static const struct { uint16_t v; int ok; } forms[] = {
        {0x0000, 1}, {0x003f, 1}, {0x0040, 1}, {0x007f, 1}, {0x0080, 0}, {0x00ff, 0}, {0x7fff, 0},
        {0x8000, 0}, {0xffbf, 0}, {0xffc0, 1}, {0xfff0, 1}, {0xffff, 1},
    };
    for (unsigned i = 0; i < sizeof(forms) / sizeof(forms[0]); ++i) {
        uint32_t frame[4];
        struct i740_emit e;
        i740_emit_init(&e, frame, 4);
        i740_emit_reg(&e, I740_R_MIPAUX, forms[i].v);
        CHECK((verify(frame, e.n) == 0) == forms[i].ok);
    }
    /* the HAL's 0xFFF0 (D3D bias 0) selects as the GL layer's 0x70; 0xFFE0 one level down */
    CHECK(lod_square(5.28f, 3, 4, 0xfff0, 0) == level_colour[1]);
    CHECK(lod_square(4, 3, 4, 0xffe0, 0) == level_colour[1]);
    /* GL bias +1 over the nearest-mip base (0x08): LOD 1 draws level 2 */
    CHECK(lod_square(8, 3, 4, i740_lod_bias(-8, 1.0f), 0) == level_colour[2]);
    printf("i740 register 13: GL LOD bias as the HAL computes it (17 cases), verifier forms (12), model PASS\n");
}

/* ---- mutation sweep: every accepted mutant touches only owned memory ---- */
static void test_mutations(void)
{
    static uint32_t frame[4096], mutant[4096];
    static const unsigned bits[] = { 0, 1, 2, 3, 4, 7, 8, 12, 15, 16, 17, 20, 23, 24, 26, 28, 29, 30, 31 };
    unsigned n = feature_scene(frame, 4096, 1), tried = 0, accepted = 0, refused = 0;
    struct i740_model m;
    CHECK(n > 0);
    for (unsigned i = 0; i < n; ++i)
        for (unsigned k = 0; k < sizeof bits / sizeof bits[0]; ++k) {
            memcpy(mutant, frame, n * 4);
            mutant[i] ^= 1u << bits[k];
            tried++;
            if (verify(mutant, n)) { refused++; continue; }
            accepted++;
            model_init(&m, &bind, local, texmem);
            if (model_run(&m, mutant, n) || m.violations) {
                fprintf(stderr, "mutant word %u bit %u accepted but touched foreign memory (%u)\n", i, bits[k], m.violations);
                failures++;
            }
        }
    /* truncations at every position */
    for (unsigned cut = 1; cut < n; ++cut) {
        tried++;
        if (verify(frame, cut)) { refused++; continue; }
        accepted++;
        model_init(&m, &bind, local, texmem);
        CHECK(model_run(&m, frame, cut) == 0 && m.violations == 0);
    }
    printf("i740 mutation sweep: %u mutants, %u accepted (all inside owned memory), %u refused\n", tried, accepted, refused);
    CHECK(refused > accepted / 4);
}

/* fx-i740 round 4: Intel's AGP command (VGARTD.VXD), texture budget (gfxdd32.dll,
 * GFX.vxd IOCTL 0x13) and the display3d.cfg agp family default. */
static unsigned fake_agp_setting = SYSTEM_AGP_AUTO;
unsigned system_agp_setting(void) { return fake_agp_setting; }
static unsigned fake_agp_rate = SYSTEM_AGP_RATE_AUTO;
unsigned system_agp_rate_setting(void) { return fake_agp_rate; }
static void test_round4_agp(void)
{
    const uint32_t bx = 0x1f000203u, i740 = 0x07000203u;      /* 440BX: RQ 32, SBA, 2x|1x; i740: RQ 8, SBA, 2x|1x */
    CHECK(i740_agp_mode(bx, i740, false) == 0x07000202u);     /* 2x, SBA, the smaller request depth */
    CHECK(i740_agp_mode(bx, i740, true) == 0x07000201u);      /* Force1XRate */
    CHECK(i740_agp_mode(0x1f000201u, i740, false) == 0x07000201u);  /* a 1x-only bridge */
    CHECK(i740_agp_mode(bx, 0x07000003u, false) == 0x07000002u);    /* no SBA on the device */
    CHECK(i740_agp_mode(0x1f000217u, i740, false) == 0x07000202u);  /* 4x and FW on the bridge: neither used */
    CHECK(i740_agp_mode(0x1f000217u, 0x07000217u, false) == 0x07000202u); /* 1x/2x bits only, FW never */
    CHECK(i740_agp_mode(0x03000203u, i740, false) == 0x03000202u);  /* the bridge's smaller depth */
    CHECK(!i740_agp_mode(0x1f000a1bu, i740, false));          /* AGP 3.0 mode bridge */
    CHECK(!i740_agp_mode(bx, 0, false) && !i740_agp_mode(0x1f000204u, i740, false)); /* no common 1x/2x rate */
    const uint32_t M = 1u << 20;
    CHECK(i740_agp_texture_budget(16384, 64 * M, 0) == 52 * M);     /* 64 MiB RAM less 12 MiB */
    CHECK(i740_agp_texture_budget(16383, 64 * M, 0) == 52 * M);     /* total rounded up to a MiB first */
    CHECK(i740_agp_texture_budget(32768, 64 * M, 0) == 64 * M);     /* the aperture caps it */
    CHECK(i740_agp_texture_budget(16384, 64 * M, 28 * M) == 28 * M); /* agpgart's agp_find_max for 64 MiB */
    CHECK(i740_agp_texture_budget(2048, 64 * M, 0) == 2 * M);       /* 8 MiB RAM: the 2 MiB floor */
    CHECK(i740_agp_texture_budget(131072, 256 * M, 0) == 256 * M);
    CHECK(i740_agp_texture_budget(262144, 0x80000000u, 0) == I740_AGP_TEXTURE_MAX);
    CHECK(i740_agp_texture_budget(65536, 4 * M, 0) == 4 * M);
    CHECK(i740_agp_texture_budget(65536, 64 * M, 0x180000u) == M);  /* rounded down to the commit unit */
    CHECK(!i740_agp_texture_budget(65536, 64 * M, 32768u) && !i740_agp_texture_budget(65536, 0, 0));
    CHECK(i740_agp_texture_budget(65536, 0x180000u, 0) == M);       /* 1.5 MiB aperture: 1 MiB */
    fake_agp_setting = SYSTEM_AGP_AUTO; CHECK(system_agp_family(true) && !system_agp_family(false));
    fake_agp_setting = SYSTEM_AGP_ON;   CHECK(system_agp_family(true) && system_agp_family(false));
    fake_agp_setting = SYSTEM_AGP_OFF;  CHECK(!system_agp_family(true) && !system_agp_family(false));
    /* fx-i740 round 5: display3d.cfg agp_rate=1x is VGARTD's Force1XRate. */
    fake_agp_rate = SYSTEM_AGP_RATE_AUTO; CHECK(!system_agp_force_1x() && i740_agp_mode(bx, i740, system_agp_force_1x()) == 0x07000202u);
    fake_agp_rate = SYSTEM_AGP_RATE_1X;   CHECK(system_agp_force_1x() && i740_agp_mode(bx, i740, system_agp_force_1x()) == 0x07000201u);
    CHECK(i740_agp_mode(0x1f000201u, i740, system_agp_force_1x()) == 0x07000201u);
    CHECK(!i740_agp_mode(0x1f000202u, i740, system_agp_force_1x()));   /* a 2x-only bridge forced to 1x: no common rate */
    fake_agp_rate = SYSTEM_AGP_RATE_AUTO;
    printf("i740 round 4: VGARTD AGP command, gfxdd32 texture budget, agp family default, agp_rate PASS\n");
}

/* ---- fx-i740win: the windowed session and its window present ------------
 * A 320x240 window drawable at 100,50 on a 640x480 RGB565 scanout at local
 * offset 0 (pitch 1280), its lower right part covered: two visible boxes. The
 * planes are private (i740_3d_plan_window); the present is one
 * xf86-video-i740 screen-to-screen copy packet per box (i740_3d_window_blits),
 * checked by i740_3d_verify_window and run on the chip model, whose screen
 * region the fixture names (model_screen). */
enum { WW = 320, WH = 240, SW = 640, SH = 480, SPITCH = 1280, CURSOR_END = 0x97000 };
static const struct i740_3d_screen wscreen = {.offset = 0, .pitch = SPITCH, .width = SW, .height = SH};
static const int32_t wboxes[2][4] = {{100, 50, 260, 290}, {260, 50, 420, 170}};
static struct i740_3d_layout wlayout;
static struct i740_3d_binding wbind;
static uint16_t wpattern(unsigned x, unsigned y, unsigned plane) { return (uint16_t)((x * 7u + y * 13u + 1u) ^ (plane << 14)); }
static void wfill(void)
{
    memset(local, 0, LOCAL);
    for (unsigned y = 0; y < SH; ++y)
        for (unsigned x = 0; x < SW; ++x) { uint16_t v = 0xaaaau; memcpy(local + y * SPITCH + x * 2u, &v, 2); }
    for (unsigned y = 0; y < WH; ++y)
        for (unsigned x = 0; x < WW; ++x) {
            uint16_t f = wpattern(x, y, 1), b = wpattern(x, y, 2);
            memcpy(local + wlayout.front + y * wlayout.pitch + x * 2u, &f, 2);
            memcpy(local + wlayout.back + y * wlayout.pitch + x * 2u, &b, 2);
        }
}
static int winside(const int32_t (*boxes)[4], unsigned count, unsigned x, unsigned y)
{
    for (unsigned i = 0; i < count; ++i)
        if ((int32_t)x >= boxes[i][0] && (int32_t)x < boxes[i][2] && (int32_t)y >= boxes[i][1] && (int32_t)y < boxes[i][3])
            return 1;
    return 0;
}
/* every screen pixel: the plane's pixel (moved by the origin) inside a box, the untouched desktop elsewhere */
static unsigned wscreen_errors(const int32_t (*boxes)[4], unsigned count, int32_t ox, int32_t oy, unsigned plane)
{
    unsigned errors = 0;
    for (unsigned y = 0; y < SH; ++y)
        for (unsigned x = 0; x < SW; ++x) {
            uint16_t v;
            memcpy(&v, local + y * SPITCH + x * 2u, 2);
            uint16_t want = winside(boxes, count, x, y) ? wpattern(x - (unsigned)ox, y - (unsigned)oy, plane) : 0xaaaau;
            errors += v != want;
        }
    return errors;
}
static void window_model(struct i740_model *m)
{
    model_init(m, &wbind, local, texmem);
    model_screen(m, wscreen.offset, wscreen.pitch, wscreen.width, wscreen.height);
}

static void test_window_plan(void)
{
    struct i740_3d_layout l;
    CHECK(i740_3d_plan_window(WW, WH, &wscreen, 16, CURSOR_END, 4u << 20, TEXBUS, TEXBYTES, &wlayout) == 0);
    /* the planes follow the DDX's cursor page, each of the window's size, page aligned, pitch 640 */
    CHECK(wlayout.windowed == 1 && wlayout.width == WW && wlayout.height == WH && wlayout.pitch == 640 &&
          wlayout.front == CURSOR_END && wlayout.back == 0xbd000 && wlayout.depth == 0xe3000 &&
          wlayout.screen.offset == 0 && wlayout.screen.pitch == SPITCH && wlayout.screen.width == SW &&
          wlayout.screen.height == SH && wlayout.texture_bus == TEXBUS && wlayout.texture_bytes == TEXBYTES);
    /* without a reservation the planes still start after the screen; the qword pitch of a linear surface */
    CHECK(i740_3d_plan_window(WW, WH, &wscreen, 16, 0, 4u << 20, 0, 0, &l) == 0 && l.front == 0x96000);
    CHECK(i740_3d_plan_window(317, 3, &wscreen, 16, 0, 4u << 20, 0, 0, &l) == 0 && l.pitch == 640);
    /* The record's height is in groups of four: at 241 rows a 640-byte
     * pitch needs 244 physical rows, which exceed the old page-alignment gap. */
    CHECK(i740_3d_plan_window(WW, 241, &wscreen, 16, 0, 4u << 20, 0, 0, &l) == 0 && l.height == 241);
    CHECK((((i740_3d_colour_info(l.pitch, l.height) >> 9) & 0xffu) + 1u) * 4u == 244u);
    CHECK(l.back >= l.front + l.pitch * 244u && l.depth >= l.back + l.pitch * 244u);
    unsigned physical_end = l.depth + l.pitch * 244u, logical_end = l.depth + l.pitch * l.height;
    CHECK(i740_3d_plan_window(WW, 241, &wscreen, 16, 0, logical_end, 0, 0, &l) == -ENOSPC);
    CHECK(i740_3d_plan_window(WW, 241, &wscreen, 16, 0, physical_end, 0, 0, &l) == 0);
    CHECK(i740_3d_plan_window(1, 1, &wscreen, 16, 0, 4u << 20, 0, 0, &l) == 0 && l.pitch == 8);
    CHECK(i740_3d_plan_window(SW, SH, &wscreen, 16, 0, 4u << 20, 0, 0, &l) == 0 && l.depth + 1280u * 480u <= (4u << 20));
    CHECK(i740_3d_plan_window(SW + 1, 10, &wscreen, 16, 0, 4u << 20, 0, 0, &l) == -EOPNOTSUPP);
    CHECK(i740_3d_plan_window(10, SH + 1, &wscreen, 16, 0, 4u << 20, 0, 0, &l) == -EOPNOTSUPP);
    CHECK(i740_3d_plan_window(0, 10, &wscreen, 16, 0, 4u << 20, 0, 0, &l) == -EOPNOTSUPP);
    CHECK(i740_3d_plan_window(WW, WH, &wscreen, 32, 0, 4u << 20, 0, 0, &l) == -EOPNOTSUPP);
    CHECK(i740_3d_plan_window(SW, SH, &wscreen, 16, 0, 2u << 20, 0, 0, &l) == -ENOSPC);
    CHECK(i740_3d_plan_window(WW, WH, &wscreen, 16, 0, 4u << 20, TEXBUS, 4096, &l) == -EINVAL);
    /* the colour record's 8-bit height field: no window taller than 1024 rows, even on a 1600x1200 screen */
    const struct i740_3d_screen big = {.offset = 0, .pitch = 3200, .width = 1600, .height = 1200};
    CHECK(i740_3d_plan_window(64, 1024, &big, 16, 0, 8u << 20, 0, 0, &l) == 0);
    CHECK(i740_3d_plan_window(64, 1025, &big, 16, 0, 8u << 20, 0, 0, &l) == -EOPNOTSUPP);
    CHECK(i740_3d_colour_info(64 * 2, 1024) >> 17 == ((((128u + 7u) | 0x1000u) >> 3)));  /* bit 17 not reached */
    /* a screen the lease planner refuses is no window's screen either */
    struct i740_3d_screen odd = wscreen; odd.pitch = 1284;
    CHECK(i740_3d_plan_window(WW, WH, &odd, 16, 0, 4u << 20, 0, 0, &l) == -EOPNOTSUPP);
    odd = wscreen; odd.offset = 4;
    CHECK(i740_3d_plan_window(WW, WH, &odd, 16, 0, 4u << 20, 0, 0, &l) == -EOPNOTSUPP);
    CHECK(i740_3d_plan_window(WW, WH, NULL, 16, 0, 4u << 20, 0, 0, &l) == -EINVAL);
    /* the lease planner describes its own screen: the front plane */
    CHECK(i740_3d_plan(SW, SH, 16, SPITCH, 0, 0, 4u << 20, 0, 0, &l) == 0 && !l.windowed && l.screen.offset == l.front &&
          l.screen.pitch == SPITCH && l.screen.width == SW && l.screen.height == SH);
    wbind = (struct i740_3d_binding){.owner = 7, .generation = 1, .width = WW, .height = WH, .pitch = wlayout.pitch,
        .front = wlayout.front, .back = wlayout.back, .depth = wlayout.depth, .local_bytes = 4u << 20,
        .texture_bus = TEXBUS, .texture_bytes = TEXBYTES};
    printf("i740 window planner: private window-sized planes after the screen and the DDX's reservation, pitch "
           "(width * 2 + 7) & ~7, sizes, height field, screen and texture refusals PASS\n");
}

static void test_window_blits(void)
{
    static uint32_t w[512];
    unsigned n = i740_3d_window_blits(&wlayout, wlayout.front, wboxes, 2, 100, 50, w, 512);
    CHECK(n == 26 && w[0] == I740_3D_FLUSH && w[25] == I740_3D_FLUSH);
    /* box 0: i740_accel.c's twelve dwords, BR00 = screen pitch << 16 | plane pitch */
    const uint32_t first[12] = {0x6000000Au, (SPITCH << 16) | 640u, 0, 0, 0, 0x000000CCu, 0,
                                wlayout.front, 50u * SPITCH + 100u * 2u, 0, 0, (240u << 16) | 320u};
    CHECK(!memcmp(w + 1, first, sizeof first));
    /* box 1: its source is 160 pixels into the plane */
    CHECK(w[13] == I740_3D_BLT && w[20] == wlayout.front + 160u * 2u && w[21] == 50u * SPITCH + 260u * 2u &&
          w[24] == ((120u << 16) | 320u));
    CHECK(i740_3d_verify_window(&wbind, &wscreen, wlayout.front, wboxes, 2, 100, 50, w, n) == 0);
    /* executed on the chip model: the two boxes and nothing else */
    struct i740_model m;
    wfill(); window_model(&m);
    CHECK(model_run(&m, w, n) == 0 && !m.violations && m.screen_writes == 240u * 160u + 120u * 160u);
    CHECK(wscreen_errors(wboxes, 2, 100, 50, 1) == 0);
    /* BACK, and a window partly off the left edge of the screen: its source starts inside the plane */
    const int32_t left[1][4] = {{0, 10, 200, 100}};
    n = i740_3d_window_blits(&wlayout, wlayout.back, left, 1, -20, 10, w, 512);
    CHECK(n == 14 && w[8] == wlayout.back + 20u * 2u && w[9] == 10u * SPITCH);
    CHECK(i740_3d_verify_window(&wbind, &wscreen, wlayout.back, left, 1, -20, 10, w, n) == 0);
    wfill(); window_model(&m);
    CHECK(model_run(&m, w, n) == 0 && !m.violations && wscreen_errors(left, 1, -20, 10, 2) == 0);
    /* overlapping boxes copy the same pixels twice: the union, nothing else */
    const int32_t overlap[2][4] = {{100, 50, 300, 200}, {200, 100, 420, 290}};
    n = i740_3d_window_blits(&wlayout, wlayout.front, overlap, 2, 100, 50, w, 512);
    CHECK(n == 26 && i740_3d_verify_window(&wbind, &wscreen, wlayout.front, overlap, 2, 100, 50, w, n) == 0);
    wfill(); window_model(&m);
    CHECK(model_run(&m, w, n) == 0 && !m.violations && wscreen_errors(overlap, 2, 100, 50, 1) == 0);
    /* the builder refuses a box outside the window or the screen, an empty one, a lease layout, a short buffer */
    int32_t bad[1][4] = {{99, 50, 200, 100}};
    CHECK(!i740_3d_window_blits(&wlayout, wlayout.front, bad, 1, 100, 50, w, 512));      /* left of the window */
    bad[0][0] = 100; bad[0][2] = 421;
    CHECK(!i740_3d_window_blits(&wlayout, wlayout.front, bad, 1, 100, 50, w, 512));      /* past its right edge */
    bad[0][2] = 200; bad[0][3] = 50;
    CHECK(!i740_3d_window_blits(&wlayout, wlayout.front, bad, 1, 100, 50, w, 512));      /* empty */
    const int32_t past[1][4] = {{600, 400, 641, 410}};
    CHECK(!i740_3d_window_blits(&wlayout, wlayout.front, past, 1, 500, 300, w, 512));    /* past the screen */
    struct i740_3d_layout lease;
    CHECK(i740_3d_plan(SW, SH, 16, SPITCH, 0, 0, 4u << 20, 0, 0, &lease) == 0);
    CHECK(!i740_3d_window_blits(&lease, lease.back, wboxes, 2, 100, 50, w, 512));
    CHECK(!i740_3d_window_blits(&wlayout, wlayout.front, wboxes, 2, 100, 50, w, 25));
    CHECK(!i740_3d_window_blits(&wlayout, wlayout.front, wboxes, I740_3D_WINDOW_BOXES + 1u, 100, 50, w, 512));
    /* the checker: the words must be the boxes' own, the plane the client's front or back, the screen apart */
    n = i740_3d_window_blits(&wlayout, wlayout.front, wboxes, 2, 100, 50, w, 512);
    CHECK(i740_3d_verify_window(&wbind, &wscreen, wlayout.depth, wboxes, 2, 100, 50, w, n) == -EINVAL);
    CHECK(i740_3d_verify_window(&wbind, &wscreen, wlayout.back, wboxes, 2, 100, 50, w, n) == -EINVAL);
    CHECK(i740_3d_verify_window(&wbind, &wscreen, wlayout.front, wboxes, 1, 100, 50, w, n) == -EINVAL);
    CHECK(i740_3d_verify_window(&wbind, &wscreen, wlayout.front, wboxes, 2, 101, 50, w, n) == -EINVAL);
    CHECK(i740_3d_verify_window(&wbind, &wscreen, wlayout.front, wboxes, 2, 100, 50, w, n - 1) == -EINVAL);
    struct i740_3d_screen inside = wscreen; inside.offset = wlayout.back - 1280u;   /* overlaps the back plane */
    CHECK(i740_3d_verify_window(&wbind, &inside, wlayout.front, wboxes, 2, 100, 50, w, n) == -EINVAL);
    struct i740_3d_screen overflow = wscreen; overflow.width = 0x80000140u;   /* width * 2 would wrap to 640 */
    CHECK(i740_3d_verify_window(&wbind, &overflow, wlayout.front, wboxes, 2, 100, 50, w, n) == -EINVAL);
    struct i740_3d_binding lease_bind = wbind; lease_bind.front = 0;                 /* a lease: the screen is its front */
    CHECK(i740_3d_verify_window(&lease_bind, &wscreen, 0, wboxes, 2, 100, 50, w, n) == -EINVAL);
    printf("i740 window blits: two boxes of a window at 100,50 (i740_accel.c packet, split BR00 pitches), FRONT/BACK, a "
           "window off the left edge, overlapping boxes, every screen pixel compared; builder and checker refusals PASS\n");
}

/* The client's streams in a windowed session: the binding is the private planes, so nothing names the screen. */
static void test_window_client_bounds(void)
{
    uint32_t b[64];
    struct i740_emit e;
    struct i740_3d_state s;
#define WVERIFY(n) (memset(&s, 0, sizeof s), i740_3d_verify(&wbind, &s, b, (n)))
    i740_emit_init(&e, b, 64); i740_emit_colour(&e, wlayout.back, wlayout.pitch, WH);
    i740_emit_fill(&e, wlayout.pitch, wlayout.back, 0x1234, WW, WH);
    i740_emit_copy(&e, wlayout.pitch, wlayout.back, wlayout.front, WW, WH);   /* the swap into the private front */
    CHECK(!e.overflow && WVERIFY(e.n) == 0);
    i740_emit_init(&e, b, 64); i740_emit_colour(&e, 0, SPITCH, SH);          /* the screen as a colour buffer */
    CHECK(WVERIFY(e.n) == -EINVAL);
    i740_emit_init(&e, b, 64); i740_emit_colour(&e, 0, wlayout.pitch, WH);
    CHECK(WVERIFY(e.n) == -EINVAL);
    i740_emit_init(&e, b, 64); i740_emit_fill(&e, SPITCH, 0, 0x1234, 16, 16); /* a fill of the screen */
    CHECK(WVERIFY(e.n) == -EINVAL);
    i740_emit_init(&e, b, 64); i740_emit_fill(&e, wlayout.pitch, 50u * SPITCH, 0x1234, 16, 16);
    CHECK(WVERIFY(e.n) == -EINVAL);
    i740_emit_init(&e, b, 64); i740_emit_copy(&e, wlayout.pitch, wlayout.back, 0, WW, WH);   /* a copy onto the screen */
    CHECK(WVERIFY(e.n) == -EINVAL);
    i740_emit_init(&e, b, 64); i740_emit_copy(&e, SPITCH, wlayout.back, 0, WW, WH);
    CHECK(WVERIFY(e.n) == -EINVAL);
    i740_emit_init(&e, b, 64); i740_emit_copy(&e, wlayout.pitch, wlayout.back, wlayout.front + wlayout.pitch, WW, WH);
    CHECK(WVERIFY(e.n) == -EINVAL);   /* past the private front's last row */
    /* a primitive in the window's own coordinates, its vertices bounded by the window's size */
    i740_emit_init(&e, b, 64); i740_emit_colour(&e, wlayout.back, wlayout.pitch, WH);
    uint32_t *v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1);
    i740_vertex(v, 10, 10, 0, 1, 0x00ff0000u, 0, 0, 0); i740_vertex(v + 8, 300, 10, 0, 1, 0x00ff0000u, 0, 0, 0);
    i740_vertex(v + 16, 10, 230, 0, 1, 0x00ff0000u, 0, 0, 0);
    CHECK(WVERIFY(e.n) == 0);
    i740_vertex(v + 8, 330, 10, 0, 1, 0x00ff0000u, 0, 0, 0);   /* beyond the window's width plus one */
    CHECK(WVERIFY(e.n) == -EINVAL);
#undef WVERIFY
    printf("i740 windowed client: colour records, fills and copies only inside the private planes (the screen, a screen "
           "pitch and the screen's offset refused), vertices bounded by the window PASS\n");
}

static void test_window_owner(void)
{
    static struct i740_3d_owner o, lease_owner;
    static uint32_t w[512];
    struct i740_3d_owner_ops ops = { .ctx = 0, .io = FAKE_IO(ofio), .batch = test_batch,
        .copy_from = copy_ok, .reset_graphics = reset_ok, .quarantine = quarantine };
    unsigned gen = 0;
    int q0 = quarantines;
    memset(&o, 0, sizeof o); memset(&ofio, 0, sizeof ofio);
    CHECK(i740_3d_owner_open(&o, &wlayout, &ops, 9, &gen) == 0 && o.binding.front == wlayout.front &&
          o.binding.width == WW && o.binding.pitch == wlayout.pitch);
    /* a forged windowed layout is not the planner's */
    struct i740_3d_layout forged = wlayout;
    static struct i740_3d_owner o2;
    forged.front = 0; CHECK(i740_3d_owner_open(&o2, &forged, &ops, 9, &gen) == -EINVAL);
    forged = wlayout; forged.pitch = SPITCH; CHECK(i740_3d_owner_open(&o2, &forged, &ops, 9, &gen) == -EINVAL);
    forged = wlayout; forged.screen.offset = wlayout.back; CHECK(i740_3d_owner_open(&o2, &forged, &ops, 9, &gen) == -EINVAL);
    forged = wlayout; forged.windowed = 0; CHECK(i740_3d_owner_open(&o2, &forged, &ops, 9, &gen) == -EINVAL);
    /* FRONT: the checked stream, then the kernel's flush and fence */
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == 0);
    unsigned n = i740_3d_window_blits(&wlayout, wlayout.front, wboxes, 2, 100, 50, w, 512);
    CHECK(ofio.n == n && !memcmp(ofio.written, w, n * 4u) && ofio.kicks == 1 && ofio.fence == o.fence_seq &&
          !ofio.chain_errors && o.presents == 1 && !o.prologue_done);
    struct i740_model m;
    wfill(); window_model(&m);
    CHECK(model_run(&m, ofio.written, ofio.n) == 0 && !m.violations && wscreen_errors(wboxes, 2, 100, 50, 1) == 0);
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_BACK, wboxes, 2, 100, 50) == 0 && ofio.n == 2u * n &&
          ofio.written[n + 8] == wlayout.back);
    /* refusals before the chip: nothing kicked */
    unsigned kicks = ofio.kicks, refusals = o.refusals;
    const int32_t outside[1][4] = {{99, 50, 200, 100}};
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_DEPTH, wboxes, 2, 100, 50) == -EINVAL);
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, outside, 1, 100, 50) == -EINVAL);
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, wboxes, I740_3D_WINDOW_BOXES + 1u, 100, 50) == -EINVAL);
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, NULL, 2, 100, 50) == -EINVAL);
    CHECK(i740_3d_owner_present_window(&o, 8, gen, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == -EPERM);
    CHECK(i740_3d_owner_present_window(&o, 9, gen + 1, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == -ESTALE);
    CHECK(ofio.kicks == kicks && o.refusals == refusals + 1 && !o.quarantined);
    /* nothing visible: the idle proof alone; its failure quarantines */
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, NULL, 0, 100, 50) == 0 && ofio.kicks == kicks);
    /* a lease session has no window present */
    memset(&lease_owner, 0, sizeof lease_owner);
    unsigned lgen = 0;
    CHECK(i740_3d_owner_open(&lease_owner, &layout, &ops, 9, &lgen) == 0);
    CHECK(i740_3d_owner_present_window(&lease_owner, 9, lgen, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == -EOPNOTSUPP);
    /* a lost fence during the copy: quarantined, nothing more is accepted */
    ofio.drop_fence = 1;
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == -EBUSY && o.quarantined &&
          quarantines == q0 + 1);
    ofio.drop_fence = 0;
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == -EIO);
    CHECK(i740_3d_owner_revoke(&o) == 0 && i740_3d_owner_restore2d(&o) == 0 && i740_3d_owner_close(&o) == 0);
    CHECK(i740_3d_owner_open(&o, &wlayout, &ops, 9, &gen) == 0 && o.engine_touched == 0);
    ofio.idle_rc = -EIO;
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, NULL, 0, 100, 50) == 0);   /* untouched: no proof owed */
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == -EIO && o.quarantined);
    ofio.idle_rc = 0;
    CHECK(i740_3d_owner_revoke(&o) == 0 && i740_3d_owner_restore2d(&o) == 0 && i740_3d_owner_close(&o) == 0);
    CHECK(i740_3d_owner_open(&o, &wlayout, &ops, 9, &gen) == 0);
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == 0);
    kicks = ofio.kicks;
    q0 = quarantines;
    ofio.idle_rc = -EIO;
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, NULL, 0, 100, 50) == -EIO && o.quarantined &&
          ofio.kicks == kicks && quarantines == q0 + 1);
    CHECK(i740_3d_owner_present_window(&o, 9, gen, CIUKI_DRM_FRONT, wboxes, 2, 100, 50) == -EIO && ofio.kicks == kicks);
    ofio.idle_rc = 0;
    CHECK(i740_3d_owner_revoke(&o) == 0 && i740_3d_owner_restore2d(&o) == 0 && i740_3d_owner_close(&o) == 0);
    printf("i740 window present (owner): FRONT and BACK through the batch path up to the fence, plane/box/count/client/"
           "generation refusals before the chip, count 0 the idle proof, a lease refused, a lost fence or idle proof "
           "quarantines PASS\n");
}

/* Every single-bit mutant of the present stream and every one-pixel change of its window is refused by the checker:
 * it decodes every field of every packet against the boxes, so no mutant writes elsewhere on the screen. */
static void test_window_mutations(void)
{
    static uint32_t w[512], mutant[512];
    unsigned n = i740_3d_window_blits(&wlayout, wlayout.front, wboxes, 2, 100, 50, w, 512), tried = 0, accepted = 0;
    CHECK(n == 26);
    for (unsigned i = 0; i < n; ++i)
        for (unsigned bit = 0; bit < 32; ++bit) {
            memcpy(mutant, w, n * 4u);
            mutant[i] ^= 1u << bit;
            tried++;
            if (!i740_3d_verify_window(&wbind, &wscreen, wlayout.front, wboxes, 2, 100, 50, mutant, n)) {
                accepted++;
                fprintf(stderr, "window present mutant word %u bit %u accepted\n", i, bit);
            }
        }
    for (unsigned cut = 0; cut < n; ++cut) {
        tried++;
        if (!i740_3d_verify_window(&wbind, &wscreen, wlayout.front, wboxes, 2, 100, 50, w, cut)) accepted++;
    }
    for (unsigned box = 0; box < 2; ++box)
        for (unsigned k = 0; k < 4; ++k)
            for (int d = -1; d <= 1; d += 2) {
                int32_t moved[2][4];
                memcpy(moved, wboxes, sizeof moved);
                moved[box][k] += d;
                tried++;
                if (!i740_3d_verify_window(&wbind, &wscreen, wlayout.front, (const int32_t (*)[4])moved, 2, 100, 50, w, n))
                    accepted++;
            }
    for (int d = -1; d <= 1; d += 2) {
        tried += 2;
        accepted += !i740_3d_verify_window(&wbind, &wscreen, wlayout.front, wboxes, 2, 100 + d, 50, w, n);
        accepted += !i740_3d_verify_window(&wbind, &wscreen, wlayout.front, wboxes, 2, 100, 50 + d, w, n);
    }
    CHECK(accepted == 0);
    printf("i740 window present mutation sweep: %u mutants (every bit of every word, truncations, boxes and origin "
           "moved by one pixel), %u accepted PASS\n", tried, accepted);
}

int main(void)
{
    setup();
    test_layout_and_info();
    test_verifier_rules();
    test_round3_rules();
    test_executor();
    test_owner();
    test_model();
    test_model_lod_and_fill();
    test_lod_bias_register();
    test_mutations();
    test_round4_agp();
    test_window_plan();          /* fx-i740win */
    test_window_blits();
    test_window_client_bounds();
    test_window_owner();
    test_window_mutations();
    free(local); free(texmem);
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("i740 3D: all checks passed\n");
    return 0;
}
