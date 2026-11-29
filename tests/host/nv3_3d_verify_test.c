/* SPDX-License-Identifier: MIT
 * D5 verifier test for the Riva 128 (NV03) stream: independent stream encoder,
 * targeted refusals, and an exhaustive single-bit mutation sweep whose
 * accepted streams are executed on a guarded surface model. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <math.h>
#include "../../src/kernel/drivers/video/riva128/nv3_3d_verify.h"
#include "../../src/kernel/drivers/video/riva128/nv3_3d_exec.h"

#define W 640u
#define H 480u
#define RAM (4u << 20)
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static const struct nv3_3d_binding bind = {.owner = 1, .generation = 1, .width = W, .height = H, .bpp = 15,
    .ram_bytes = RAM, .front = {0, W * 2}, .back = {0x100000, W * 2}, .depth = {0x200000, W * 2},
    .texture_offset = 0x300000, .texture_bytes = RAM - 0x300000};

static uint32_t f(float v) { union { float f; uint32_t u; } b; b.f = v; return b.u; }

struct stream { struct nv3_3d_pair p[256]; unsigned n; };
static void put(struct stream *s, uint32_t off, uint32_t v) { s->p[s->n].offset = off; s->p[s->n].value = v; ++s->n; }
static void clip(struct stream *s, unsigned x, unsigned y, unsigned w, unsigned h)
{ put(s, NV3_3D_CLIP_TOPLEFT, (y << 16) | x); put(s, NV3_3D_CLIP_WIDTHHEIGHT, (h << 16) | w); }
static void surf3d(struct stream *s, uint32_t colour, uint32_t depth)
{
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF3D_COLOUR); put(s, NV3_3D_SURFACE_OFFSET, colour);
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF3D_DEPTH); put(s, NV3_3D_SURFACE_OFFSET, depth);
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_TRIANGLE);
}
static void surf2d(struct stream *s, uint32_t dst, uint32_t src)
{
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF2D_DST); put(s, NV3_3D_SURFACE_OFFSET, dst);
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF2D_SRC); put(s, NV3_3D_SURFACE_OFFSET, src);
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_TRIANGLE);
}
static void state(struct stream *s, uint32_t off, uint32_t fmt)
{
    uint32_t v[6] = {off, fmt, 0, 0, 0x04481160u, 0x800};
    for (unsigned i = 0; i < 6; ++i) put(s, NV3_3D_STATE + 4 * i, v[i]);
}
static void vert(struct stream *s, uint32_t idx, float x, float y, float z)
{
    uint32_t v[8] = {idx, 0xff808080u, f(x), f(y), f(z), f(1.0f), f(0.0f), f(0.0f)};
    for (unsigned i = 0; i < 8; ++i) put(s, NV3_3D_VERTEX + 4 * i, v[i]);
}
static void triangle(struct stream *s, float x0, float y0, float x1, float y1, float x2, float y2)
{ vert(s, 0, x0, y0, 0.5f); vert(s, 1, x1, y1, 0.5f); vert(s, 0x102, x2, y2, 0.5f); }
static void blt(struct stream *s, unsigned sx, unsigned sy, unsigned dx, unsigned dy, unsigned w, unsigned h)
{
    put(s, NV3_3D_ROP3, 0xcc);
    put(s, NV3_3D_BLT_SRC, (sy << 16) | sx); put(s, NV3_3D_BLT_DST, (dy << 16) | dx);
    put(s, NV3_3D_BLT_SIZE, (h << 16) | w);
}
static void scene(struct stream *s)
{
    s->n = 0;
    surf3d(s, 0x100000, 0x200000);
    state(s, 0x300000, 0x22300000u);
    triangle(s, 100.25f, 380.25f, 400.25f, 360.25f, 200.25f, 100.25f);
    clip(s, 10, 10, 200, 200);
    triangle(s, 50.0f, 50.0f, 150.0f, 60.0f, 90.0f, 190.0f);
    clip(s, 0, 0, 0x7fff, 0x7fff);
    surf2d(s, 0, 0x100000);
    blt(s, 0, 0, 0, 0, W, H);
}

static int verify(const struct stream *s, struct nv3_3d_state *st)
{ return nv3_3d_verify(&bind, st, s->p, s->n); }

/* ---- guarded surface model for accepted streams --------------------- */
static unsigned char *vram;
static unsigned long violations;
static unsigned model_colour, model_depth, model_dst, model_src;
static int in_surface(unsigned base, unsigned long long off)
{
    unsigned long long a = (unsigned long long)base + off;
    return a >= base && a + 2 <= (unsigned long long)base + (unsigned long long)W * 2 * H + W * 2 + 2 && a + 2 <= RAM;
}
static void touch_rect(unsigned base, long x1, long y1, long x2, long y2)
{
    long xs[2] = {x1, x2 - 1}, ys[2] = {y1, y2 - 1};
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            long long off = (long long)ys[j] * W * 2 + (long long)xs[i] * 2;
            if (xs[i] < -1 || ys[j] < -1 || xs[i] > (long)W || ys[j] > (long)H || off < -(long long)W * 2 - 2 ||
                !in_surface(base, off < 0 ? 0 : (unsigned long long)off))
                ++violations;
        }
}
static void model_run(const struct stream *s)
{
    struct { float x[16], y[16]; } v = {{0}, {0}};
    long cx1 = 0, cy1 = 0, cx2 = 0x7fff, cy2 = 0x7fff;
    for (unsigned i = 0; i < s->n; ++i) {
        uint32_t o = s->p[i].offset, val = s->p[i].value;
        union { float f; uint32_t u; } b;
        if (o == NV3_3D_CLIP_TOPLEFT) { cx1 = val & 0xffff; cy1 = val >> 16; }
        if (o == NV3_3D_CLIP_WIDTHHEIGHT) { cx2 = cx1 + (val & 0xffff); cy2 = cy1 + (val >> 16); }
        if (o == NV3_3D_SET_OBJECT && val == NV3_3D_OBJ_SURF3D_COLOUR) model_colour = s->p[i + 1].value;
        if (o == NV3_3D_SET_OBJECT && val == NV3_3D_OBJ_SURF3D_DEPTH) model_depth = s->p[i + 1].value;
        if (o == NV3_3D_SET_OBJECT && val == NV3_3D_OBJ_SURF2D_DST) model_dst = s->p[i + 1].value;
        if (o == NV3_3D_SET_OBJECT && val == NV3_3D_OBJ_SURF2D_SRC) model_src = s->p[i + 1].value;
        if (o == NV3_3D_VERTEX) {
            unsigned sl = val & 0xf;
            b.u = s->p[i + 2].value; v.x[sl] = b.f; b.u = s->p[i + 3].value; v.y[sl] = b.f;
            if (val & 0xff0) {
                unsigned id[3] = {val & 0xf, (val >> 4) & 0xf, (val >> 8) & 0xf};
                float xmin = 1e9f, xmax = -1e9f, ymin = 1e9f, ymax = -1e9f;
                for (int k = 0; k < 3; ++k) {
                    if (v.x[id[k]] < xmin) xmin = v.x[id[k]];
                    if (v.x[id[k]] > xmax) xmax = v.x[id[k]];
                    if (v.y[id[k]] < ymin) ymin = v.y[id[k]];
                    if (v.y[id[k]] > ymax) ymax = v.y[id[k]];
                }
                long x1 = (long)xmin > cx1 ? (long)xmin : cx1, y1 = (long)ymin > cy1 ? (long)ymin : cy1;
                long x2 = (long)xmax + 1 < cx2 ? (long)xmax + 1 : cx2, y2 = (long)ymax + 1 < cy2 ? (long)ymax + 1 : cy2;
                if (x1 < x2 && y1 < y2) { touch_rect(model_colour, x1, y1, x2, y2); touch_rect(model_depth, x1, y1, x2, y2); }
            }
        }
        if (o == NV3_3D_BLT_SIZE) {
            unsigned dx = s->p[i - 1].value & 0xffff, dy = s->p[i - 1].value >> 16;
            unsigned sx = s->p[i - 2].value & 0xffff, sy = s->p[i - 2].value >> 16;
            unsigned w = val & 0xffff, h = val >> 16;
            touch_rect(model_dst, dx, dy, (long)dx + w, (long)dy + h);
            touch_rect(model_src, sx, sy, (long)sx + w, (long)sy + h);
        }
    }
}

struct exec_log { unsigned writes, polls, idle; uint32_t order[8]; int free_slots; uint64_t now; };
static struct exec_log xlog;
static uint16_t x_read16(void *c, uint32_t o) { struct exec_log *l = c; (void)o; ++l->polls; return (uint16_t)(l->free_slots << 2); }
static void x_write32(void *c, uint32_t o, uint32_t v) { struct exec_log *l = c; (void)v; if (l->writes < 8) l->order[l->writes] = o; ++l->writes; }
static uint64_t x_now(void *c) { struct exec_log *l = c; return l->now += 100; }
static int x_idle(void *c) { struct exec_log *l = c; ++l->idle; return 0; }

int main(void)
{
    struct stream s, m;
    struct nv3_3d_state st;
    vram = calloc(1, RAM);
    scene(&s);
    memset(&st, 0, sizeof(st));
    CHECK(verify(&s, &st) == 0);
    CHECK(st.surf3d && st.surf2d && st.texture && st.clip_known);

    /* Targeted refusals. A refused stream must leave the state untouched. */
    {
        struct nv3_3d_state before;
#define CASE(name, body) do { struct stream t; scene(&t); { body; } struct nv3_3d_state z; memset(&z, 0, sizeof z); \
            before = z; CHECK(verify(&t, &z) != 0 && !memcmp(&z, &before, sizeof z)); } while (0)
        CASE("colour surface not owned", t.p[1].value = 0x180000);
        CASE("depth surface not owned", t.p[3].value = 0x280000);
        CASE("bad object handle", t.p[0].value = 0x80000007);
        CASE("texture outside", t.p[5].value = 0x300000 - 256);
        CASE("texture end", t.p[5].value = RAM);
        CASE("texture format", t.p[6].value = 0x22300001);
        CASE("vertex NaN", t.p[11 + 2].value = 0x7fc00000);
        CASE("vertex Z>1", t.p[11 + 4].value = f(1.5f));
        CASE("vertex far off surface", t.p[11 + 2].value = f(3000.0f));
        CASE("reserved index bits", t.p[11].value |= 0x1000);
        CASE("rop not copy", t.p[s.n - 4].value = 0xf0);
        CASE("blt out of surface", t.p[s.n - 1].value = ((H + 1) << 16) | W);
        CASE("blt onto itself", t.p[66].value = t.p[64].value);
        CASE("unknown offset", t.p[2].offset = 0xe400);
        CASE("partial op", t.n = 2);
#undef CASE
        memset(&st, 0, sizeof st);
        CHECK(nv3_3d_verify(&bind, &st, s.p, 0) != 0);
        CHECK(nv3_3d_verify(&bind, &st, s.p, NV3_3D_MAX_PAIRS + 1) != 0);
        CHECK(nv3_3d_verify(NULL, &st, s.p, s.n) != 0);
        { struct nv3_3d_binding bad = bind; bad.bpp = 24; CHECK(nv3_3d_verify(&bad, &st, s.p, s.n) != 0); }
        /* round 15 decision 3: depth 15 (RGB 5-5-5) only, as the XFree86 nv driver runs NV03 */
        { struct nv3_3d_binding bad = bind; bad.bpp = 16; CHECK(nv3_3d_verify(&bad, &st, s.p, s.n) != 0); }
        { struct nv3_3d_binding bad = bind; bad.depth.offset = 0x200001; CHECK(nv3_3d_verify(&bad, &st, s.p, s.n) != 0); }
        { struct nv3_3d_binding bad = bind; bad.owner = 0; CHECK(nv3_3d_verify(&bad, &st, s.p, s.n) != 0); }
        { struct nv3_3d_binding bad = bind; bad.texture_bytes = RAM; CHECK(nv3_3d_verify(&bad, &st, s.p, s.n) != 0); }
        /* A triangle before the surface object or state is refused. */
        { struct stream t; t.n = 0; triangle(&t, 1, 1, 9, 1, 5, 9); memset(&st, 0, sizeof st); CHECK(verify(&t, &st) != 0); }
        /* A draw may only name vertices that were loaded and distinct. */
        { struct stream t; t.n = 0; surf3d(&t, 0x100000, 0x200000); state(&t, 0x300000, 0x22300000u);
          vert(&t, 0, 1, 1, 0.5f); vert(&t, 0x102, 5, 9, 0.5f); memset(&st, 0, sizeof st); CHECK(verify(&t, &st) != 0); }
    }

    /* Single-bit mutation sweep. Every accepted mutant is executed on the
     * guarded model; no accepted stream may leave the granted surfaces. */
    {
        unsigned accepted = 0, refused = 0;
        for (unsigned i = 0; i < s.n; ++i)
            for (unsigned bit = 0; bit < 64; ++bit) {
                m = s;
                if (bit < 32) m.p[i].value ^= 1u << bit; else m.p[i].offset ^= 1u << (bit - 32);
                memset(&st, 0, sizeof(st));
                if (verify(&m, &st) == 0) { ++accepted; model_run(&m); }
                else ++refused;
            }
        printf("mutation sweep: %u single-bit mutants, %u accepted, %u refused, %lu surface violations\n",
               s.n * 64u, accepted, refused, violations);
        CHECK(refused > accepted && violations == 0);
    }

    /* Whole-pair coordinate sweep: every coordinate bit pattern class. */
    {
        const uint32_t cases[] = {0, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x7f800000u, 0xff800000u, 0x7fc00000u,
            0x00000001u, 0x46000000u, 0x45800000u, 0x46800000u, 0xc5800000u, 0x44200000u, 0x44200001u, 0x3f7fffffu};
        unsigned accepted = 0;
        for (unsigned k = 0; k < sizeof(cases) / sizeof(*cases); ++k)
            for (unsigned which = 0; which < 4; ++which) {
                m = s;
                m.p[11 + 2 + (which & 1)].value = cases[k];          /* vertex 0 x or y */
                m.p[19 + 2 + (which >> 1)].value = cases[(k + 1) % (sizeof(cases) / sizeof(*cases))];
                memset(&st, 0, sizeof(st));
                if (verify(&m, &st) == 0) { ++accepted; model_run(&m); }
            }
        printf("coordinate classes: %u accepted, %lu surface violations\n", accepted, violations);
        CHECK(violations == 0);
    }

    /* Round 19 (decision 1): a windowed client. Everything a triangle or a blit writes on the screen plane (the
     * front surface) is clipped by the hardware clip and has to lie inside one of the desktop's boxes. */
    {
        static const int32_t boxes[2][4] = {{100, 50, 300, 250}, {300, 50, 420, 150}};
        struct nv3_3d_binding wb = bind;
        CHECK(!gpuhist_clip_load(&wb.clip, boxes, 2, W, H));
        struct stream t;
        struct nv3_3d_state z;
#define WV(st) (memset(&z, 0, sizeof z), nv3_3d_verify(&wb, &z, (st).p, (st).n))
        /* front surface, clip inside box 0, triangle partly outside the clip: only the clip counts */
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u); clip(&t, 110, 60, 180, 150);
        triangle(&t, 50.0f, 50.0f, 350.0f, 60.0f, 90.0f, 400.0f);
        CHECK(WV(t) == 0);
        /* the same draw under a clip that leaves the box, under a clip across both boxes, and under the unknown one */
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u); clip(&t, 110, 60, 400, 150);
        triangle(&t, 50.0f, 50.0f, 350.0f, 60.0f, 90.0f, 400.0f);
        CHECK(WV(t) != 0);
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u);
        triangle(&t, 150.0f, 100.0f, 350.0f, 110.0f, 190.0f, 190.0f);
        CHECK(WV(t) != 0);                                   /* no clip programmed: the widest one lets the box edge through */
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u);
        triangle(&t, 150.0f, 100.0f, 250.0f, 110.0f, 190.0f, 190.0f);
        CHECK(WV(t) == 0);                                   /* ... but a triangle wholly inside a box needs none */
        /* a triangle whose clipped box is empty reaches nothing, whatever the clip */
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u); clip(&t, 0, 0, 40, 40);
        triangle(&t, 150.0f, 100.0f, 250.0f, 110.0f, 190.0f, 190.0f);
        CHECK(WV(t) == 0);
        /* a pixel centre at 300.5 touches pixel 300, which is not in box 0 (x2 = 300): the box is rounded outwards */
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u);
        triangle(&t, 150.0f, 100.0f, 300.5f, 110.0f, 190.0f, 190.0f);
        CHECK(WV(t) != 0);
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u);
        triangle(&t, 150.0f, 100.0f, 299.5f, 110.0f, 190.0f, 190.0f);
        CHECK(WV(t) == 0);
        /* the client's back buffer is not the screen: the boxes are not read */
        t.n = 0; surf3d(&t, 0x100000, 0x200000); state(&t, 0x300000, 0x22300000u);
        triangle(&t, 10.0f, 10.0f, 600.0f, 20.0f, 90.0f, 400.0f);
        CHECK(WV(t) == 0);
        /* blits: screen destination through the clip */
        t.n = 0; surf2d(&t, 0, 0x100000); clip(&t, 110, 60, 180, 150); blt(&t, 0, 0, 110, 60, 180, 150);
        CHECK(WV(t) == 0);
        t.n = 0; surf2d(&t, 0, 0x100000); clip(&t, 110, 60, 180, 150); blt(&t, 0, 0, 90, 60, 180, 150);
        CHECK(WV(t) == 0);                                   /* destination wider than the clip: the clip bounds it */
        t.n = 0; surf2d(&t, 0, 0x100000); clip(&t, 110, 60, 180, 150); blt(&t, 0, 0, 110, 60, 180, 400);
        CHECK(WV(t) == 0);                                   /* tall destination: the clip bounds the rows too */
        t.n = 0; surf2d(&t, 0, 0x100000); clip(&t, 110, 60, 300, 150); blt(&t, 0, 0, 110, 60, 300, 150);
        CHECK(WV(t) != 0);                                   /* the clip itself leaves the box */
        t.n = 0; surf2d(&t, 0, 0x100000); blt(&t, 0, 0, 110, 60, 300, 100);
        CHECK(WV(t) != 0);                                   /* the unknown clip: the destination itself leaves the box */
        t.n = 0; surf2d(&t, 0x100000, 0); blt(&t, 0, 0, 0, 0, W, H);
        CHECK(WV(t) == 0);                                   /* into the back buffer: not the screen */
        /* a window with nothing visible refuses every screen write and keeps the back buffer */
        struct nv3_3d_binding nb = bind;
        CHECK(!gpuhist_clip_load(&nb.clip, NULL, 0, W, H));
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u); clip(&t, 110, 60, 180, 150);
        triangle(&t, 150.0f, 100.0f, 250.0f, 110.0f, 190.0f, 190.0f);
        memset(&z, 0, sizeof z); CHECK(nv3_3d_verify(&nb, &z, t.p, t.n) != 0);
        /* the state is judged against the boxes of THIS call: a clip set before the window moved is refused at the draw */
        t.n = 0; surf3d(&t, 0, 0x200000); state(&t, 0x300000, 0x22300000u); clip(&t, 110, 60, 180, 150);
        memset(&z, 0, sizeof z); CHECK(nv3_3d_verify(&wb, &z, t.p, t.n) == 0 && z.clip_known);
        t.n = 0; triangle(&t, 150.0f, 100.0f, 250.0f, 110.0f, 190.0f, 190.0f);
        CHECK(nv3_3d_verify(&wb, &z, t.p, t.n) == 0);
        static const int32_t moved[1][4] = {{300, 50, 420, 150}};
        CHECK(!gpuhist_clip_load(&wb.clip, moved, 1, W, H));
        CHECK(nv3_3d_verify(&wb, &z, t.p, t.n) != 0);
        CHECK(!gpuhist_clip_load(&wb.clip, boxes, 2, W, H));
        /* mutation sweep: every accepted single-bit mutant keeps the oracle's clipped writes inside one box */
        struct stream base;
        base.n = 0; surf3d(&base, 0, 0x200000); state(&base, 0x300000, 0x22300000u); clip(&base, 110, 60, 180, 150);
        triangle(&base, 120.0f, 70.0f, 270.0f, 80.0f, 160.0f, 190.0f);
        surf2d(&base, 0, 0x100000); blt(&base, 0, 0, 110, 60, 180, 150);
        CHECK(WV(base) == 0);
        unsigned accepted = 0, refused = 0, bad = 0;
        for (unsigned i = 0; i < base.n; ++i)
            for (unsigned bit = 0; bit < 64; ++bit) {
                struct stream mm = base;
                if (bit < 32) mm.p[i].value ^= 1u << bit; else mm.p[i].offset ^= 1u << (bit - 32);
                if (WV(mm) != 0) { ++refused; continue; }
                ++accepted;
                /* the oracle: the clipped destination of every draw and blit on surface offset 0 is inside a box */
                long cx1 = 0, cy1 = 0, cx2 = 0x7fff, cy2 = 0x7fff;
                unsigned colour = 0, dst = 0;
                float vx[16] = {0}, vy[16] = {0};
                for (unsigned k = 0; k < mm.n; ++k) {
                    uint32_t o = mm.p[k].offset, val = mm.p[k].value;
                    if (o == NV3_3D_CLIP_TOPLEFT) { cx1 = val & 0xffff; cy1 = val >> 16; }
                    if (o == NV3_3D_CLIP_WIDTHHEIGHT) { cx2 = cx1 + (val & 0xffff); cy2 = cy1 + (val >> 16); }
                    if (o == NV3_3D_SET_OBJECT && val == NV3_3D_OBJ_SURF3D_COLOUR) colour = mm.p[k + 1].value;
                    if (o == NV3_3D_SET_OBJECT && val == NV3_3D_OBJ_SURF2D_DST) dst = mm.p[k + 1].value;
                    long x1 = 0, y1 = 0, x2 = 0, y2 = 0;
                    int hit = 0;
                    if (o == NV3_3D_VERTEX) {
                        unsigned sl = val & 0xf;
                        union { float f; uint32_t u; } u;
                        u.u = mm.p[k + 2].value; vx[sl] = u.f; u.u = mm.p[k + 3].value; vy[sl] = u.f;
                        if ((val & 0xff0) && colour == 0) {
                            unsigned id[3] = {val & 0xf, (val >> 4) & 0xf, (val >> 8) & 0xf};
                            float xl = 1e9f, xh = -1e9f, yl = 1e9f, yh = -1e9f;
                            for (int q = 0; q < 3; ++q) {
                                if (vx[id[q]] < xl) xl = vx[id[q]];
                                if (vx[id[q]] > xh) xh = vx[id[q]];
                                if (vy[id[q]] < yl) yl = vy[id[q]];
                                if (vy[id[q]] > yh) yh = vy[id[q]];
                            }
                            x1 = (long)floorf(xl) > cx1 ? (long)floorf(xl) : cx1; y1 = (long)floorf(yl) > cy1 ? (long)floorf(yl) : cy1;
                            x2 = (long)ceilf(xh) < cx2 ? (long)ceilf(xh) : cx2; y2 = (long)ceilf(yh) < cy2 ? (long)ceilf(yh) : cy2;
                            hit = 1;
                        }
                    }
                    if (o == NV3_3D_BLT_SIZE && dst == 0) {
                        long dx = mm.p[k - 1].value & 0xffff, dy = mm.p[k - 1].value >> 16, w = val & 0xffff, h = val >> 16;
                        x1 = dx > cx1 ? dx : cx1; y1 = dy > cy1 ? dy : cy1;
                        x2 = dx + w < cx2 ? dx + w : cx2; y2 = dy + h < cy2 ? dy + h : cy2;
                        hit = 1;
                    }
                    if (hit && x1 < x2 && y1 < y2) {
                        int inside = 0;
                        for (unsigned q = 0; q < 2; ++q)
                            if (x1 >= boxes[q][0] && y1 >= boxes[q][1] && x2 <= boxes[q][2] && y2 <= boxes[q][3]) inside = 1;
                        if (!inside) ++bad;
                    }
                }
            }
        printf("window sweep: %u single-bit mutants, %u accepted, %u refused, %u writes outside the boxes\n",
               base.n * 64u, accepted, refused, bad);
        CHECK(accepted > 50 && refused > accepted && bad == 0);
#undef WV
    }

    /* Executor: whole-stream precheck, flow control and write order. */
    {
        struct nv3_3d_io io = {&xlog, x_read16, x_write32, x_now, x_idle};
        struct stream t;
        t.n = 0; clip(&t, 1, 2, 3, 4);
        memset(&xlog, 0, sizeof xlog); xlog.free_slots = 4;
        CHECK(nv3_3d_execute(&io, t.p, t.n, 10000) == 0 && xlog.writes == 2 && xlog.idle == 1 &&
              xlog.order[0] == NV3_3D_FIFO_BASE + NV3_3D_CLIP_TOPLEFT &&
              xlog.order[1] == NV3_3D_FIFO_BASE + NV3_3D_CLIP_WIDTHHEIGHT);
        memset(&xlog, 0, sizeof xlog); xlog.free_slots = 0;              /* FIFO never frees */
        CHECK(nv3_3d_execute(&io, t.p, t.n, 1000) == -EBUSY && xlog.writes == 0 && xlog.idle == 0);
        t.p[1].offset = 0x20000;                                         /* hostile suffix: no write at all */
        memset(&xlog, 0, sizeof xlog); xlog.free_slots = 4;
        CHECK(nv3_3d_execute(&io, t.p, t.n, 1000) == -EINVAL && xlog.writes == 0);
        t.p[1].offset = 0x2302;                                          /* misaligned */
        CHECK(nv3_3d_execute(&io, t.p, t.n, 1000) == -EINVAL && xlog.writes == 0);
        CHECK(nv3_3d_execute(&io, t.p, 0, 1000) == -EINVAL);
    }
    free(vram);
    printf(failures ? "nv3_3d_verify_test FAILED\n" : "nv3_3d_verify_test PASS\n");
    return failures ? 1 : 0;
}
