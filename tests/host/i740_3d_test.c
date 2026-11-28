/* CiukiOS host test: Intel740 3D verifier, executor, owner, chip model and
 * verifier mutation sweep (fx-i740 round 2). Streams are built with the
 * renderer's encoder (sdk/mesa-historical/i740/i740_hw.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include "../../src/kernel/drivers/video/i740/i740_3d_owner.h"
#include "../../sdk/mesa-historical/i740/i740_hw.h"
#include "i740_3d_model.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

enum { W = 320, H = 200, PITCH = 640, LOCAL = 2u << 20, TEXBUS = 0x10000000u, TEXBYTES = 1u << 20 };
static struct i740_3d_layout layout;
static struct i740_3d_binding bind;
static uint8_t *local, *texmem;

static void setup(void)
{
    CHECK(i740_3d_plan(W, H, 16, PITCH, 0, LOCAL, TEXBUS, TEXBYTES, &layout) == 0);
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
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 4u << 20, TEXBUS, TEXBYTES, &l) == 0 && l.back == 0x96000 && l.depth == 0x12c000);
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 1u << 20, TEXBUS, TEXBYTES, &l) == -ENOSPC);
    CHECK(i740_3d_plan(640, 480, 32, 2560, 0, 8u << 20, TEXBUS, TEXBYTES, &l) == -EOPNOTSUPP);
    CHECK(i740_3d_plan(640, 480, 16, 1280, 0, 4u << 20, TEXBUS, 4096, &l) == -EINVAL);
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

/* ---- executor ---- */
struct fake_io { uint32_t written[16384]; unsigned n, stall_after, used; int idle_rc; uint64_t clock; };
static uint8_t fio_read8(void *c, uint32_t off)
{
    struct fake_io *f = c;
    if (off != I740_3D_LP_FIFO_COUNT) abort();
    if (f->stall_after && f->n >= f->stall_after) return 15;
    f->used = 0; /* drains as soon as it is read */
    return (uint8_t)f->used;
}
static void fio_write32(void *c, uint32_t off, uint32_t v)
{
    struct fake_io *f = c;
    if (off != I740_3D_LP_FIFO) abort();
    if (f->n < 16384) f->written[f->n++] = v;
    if (++f->used > 15) abort(); /* overflow of the 16-entry FIFO */
}
static uint64_t fio_now(void *c) { struct fake_io *f = c; return f->clock += 10; }
static int fio_idle(void *c) { struct fake_io *f = c; return f->idle_rc; }

static void test_executor(void)
{
    static struct fake_io f;
    struct i740_3d_io io = { &f, fio_read8, fio_write32, fio_now, fio_idle };
    uint32_t words[40];
    for (unsigned i = 0; i < 40; ++i) words[i] = 0x20000000u | i;
    memset(&f, 0, sizeof f);
    CHECK(i740_3d_execute(&io, words, 40, 1000) == 0 && f.n == 40 && !memcmp(f.written, words, sizeof words));
    memset(&f, 0, sizeof f); f.stall_after = 16;
    CHECK(i740_3d_execute(&io, words, 40, 1000) == -EBUSY && f.n == 16);
    memset(&f, 0, sizeof f); f.idle_rc = -EIO;
    CHECK(i740_3d_execute(&io, words, 40, 1000) == -EIO && f.n == 40);
    CHECK(i740_3d_execute(&io, words, 0, 1000) == -EINVAL);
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
    struct i740_3d_owner_ops ops = { .ctx = 0, .io = { &ofio, fio_read8, fio_write32, fio_now, fio_idle },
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
    /* a stall quarantines; later submissions are refused until revoke proves idle */
    ofio.stall_after = ofio.n + 4;
    CHECK(i740_3d_owner_submit(&o, 9, gen, frame, n) == -EBUSY && o.quarantined && quarantines == 1);
    CHECK(i740_3d_owner_submit(&o, 9, gen, frame, n) == -EIO);
    ofio.stall_after = 0;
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

int main(void)
{
    setup();
    test_layout_and_info();
    test_verifier_rules();
    test_executor();
    test_owner();
    test_model();
    test_mutations();
    free(local); free(texmem);
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("i740 3D: all checks passed\n");
    return 0;
}
