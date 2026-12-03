/* SPDX-License-Identifier: MIT
 * fx-sis315 rounds 2-3 host test: the SiS 315/330 encoder (sdk/mesa-historical/sis315_emit.c), the
 * kernel verifier/executor/owner (src/kernel/drivers/video/sis/sis315_3d_*.c) and the host chip
 * model (sis315_model.c), for both chip classes. Optional diagnostic (not a gate): with
 * SIS315_CAPTURE_DIR pointing at the ignored interoperability captures, the vendor ICD's own
 * triangle stream and the CiukiOS stream for the same scene are rendered by the model and
 * compared. Round 3: the first-use functional test, the features the vendor ICD drives (fog,
 * stencil, culling, mipmaps, two units, environments, formats, 32-bit depth, clipping) and the
 * diagnostic over every regenerated vendor capture. Output is bounded: one line per check group,
 * at most 120 diagnostic lines (96 coverage, 24 pixels; round 6). */
#include "sis315_emit.h"
#include "sis315_model.h"
#include "../../src/kernel/drivers/video/sis/sis315_3d_owner.h"
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VRAM (8u << 20)
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint32_t words[SIS315_3D_MAX_WORDS];

static void layout_z(unsigned cls, unsigned w, unsigned h, unsigned bpp, unsigned zbpp, struct sis315_3d_layout *l)
{
    unsigned pitch = ((w * bpp / 8u) + 63u) & ~63u;
    CHECK(!sis315_3d_plan(cls, w, h, bpp, zbpp, pitch, 0, 1u << 20, VRAM - (1u << 20), VRAM, l));
}
static void layout(unsigned cls, unsigned w, unsigned h, unsigned bpp, struct sis315_3d_layout *l)
{
    layout_z(cls, w, h, bpp, 16, l);
}

static void target_mode(const struct sis315_3d_layout *l, enum sis315_depth mode, struct sis315_target *t)
{
    *t = (struct sis315_target){.chip_class = l->chip_class, .width = l->width, .height = l->height,
                                .colour_bpp = l->bpp, .colour_offset = l->back, .colour_pitch = l->pitch,
                                .depth_bpp = l->depth_bpp, .depth_mode = mode, .depth_offset = l->depth,
                                .depth_pitch = l->depth_pitch, .vram_bytes = l->vram_bytes};
}
static void target_of(const struct sis315_3d_layout *l, struct sis315_target *t)
{
    target_mode(l, l->depth_bpp == 16 ? SIS315_Z16 : SIS315_Z32, t);
}

/* A single-level texture of one unit (nearest, repeat). */
static struct sis315_texture tex_simple(unsigned offset, unsigned w, unsigned h, enum sis315_texfmt f,
                                        enum sis315_cop c, enum sis315_aop a)
{
    struct sis315_texture t;
    memset(&t, 0, sizeof t);
    t.offset[0] = offset;
    t.levels = 1;
    t.width = w;
    t.height = h;
    t.format = f;
    t.colour = c;
    t.alpha = a;
    return t;
}

static void base_state(const struct sis315_target *t, struct sis315_state *st)
{
    memset(st, 0, sizeof *st);
    for (unsigned i = 0; i < 4; ++i) st->matrix[i * 5] = st->modelview[i * 5] = 1;
    for (unsigned i = 0; i < 3; ++i) st->normal[i * 4] = 1;
    st->vp_w = t->width;
    st->vp_h = t->height;
    st->depth_far = 1;
    st->colour_mask = 0xffffffffu;
    sis315_default_lighting(&st->light); /* round 9: GL's initial material and light model */
}

static uint32_t read32(const uint8_t *vram, unsigned offset) { uint32_t v; memcpy(&v, vram + offset, 4); return v; }
static uint32_t px(const uint8_t *vram, const struct sis315_target *t, unsigned x, unsigned y)
{ return read32(vram, t->colour_offset + y * t->colour_pitch + x * 4u); }

static int near8(uint32_t a, uint32_t b, unsigned tol)
{
    for (unsigned s = 0; s < 32; s += 8) {
        int d = (int)((a >> s) & 255u) - (int)((b >> s) & 255u);
        if (d < -(int)tol || d > (int)tol) return 0;
    }
    return 1;
}

static int binding_allows(void *ctx, unsigned long offset, unsigned bytes)
{
    const struct sis315_3d_binding *b = ctx;
    const struct sis315_3d_surface *s[3] = {&b->colour[0], &b->colour[1], &b->depth};
    uint64_t dend = b->depth.offset + (uint64_t)b->depth.pitch * b->height, tail = dend + b->depth.pitch + 4u;
    for (unsigned i = 0; i < 3; ++i)
        if (offset >= s[i]->offset && offset + bytes <= s[i]->offset + (uint64_t)s[i]->pitch * b->height) return 1;
    /* Round 7 (spec 7.2): the clear quad's clip one past the drawable can reach up to one row and one
     * word after the depth surface; the verifier admits that clip only when those bytes are the
     * session's own texture heap, and so does the oracle. */
    return b->depth.bpp == 32 && dend >= b->texture_offset && tail <= (uint64_t)b->texture_offset + b->texture_bytes &&
           offset >= dend && offset + bytes <= tail;
}

/* Runs a stream through the verifier and the model; returns the model. */
static void execute(const struct sis315_3d_binding *b, uint8_t *vram, const uint32_t *w, unsigned n,
                    struct sis315_model *m)
{
    unsigned at = 0;
    int e = sis315_3d_verify_at(b, w, n, &at);
    if (e) {
        fprintf(stderr, "verifier refused word %u of %u: %08x %08x\n", at, n, w[at], at + 1 < n ? w[at + 1] : 0);
        exit(1);
    }
    sis315_model_init(m, vram, VRAM, 0, b->chip_class);
    m->allowed = binding_allows;
    m->allowed_ctx = (void *)b;
    if (sis315_model_run(m, w, n)) { fprintf(stderr, "model: %s\n", m->error); exit(1); }
}

static int inside_binding(const struct sis315_3d_binding *b, const struct sis315_model *m)
{
    if (m->allowed) return m->violations == 0;
    uint64_t lo = m->lowest, hi = m->highest;
    if (m->lowest > m->highest) return 1;
    for (unsigned i = 0; i < 2; ++i) {
        uint64_t a = b->colour[i].offset, z = a + (uint64_t)b->colour[i].pitch * b->height;
        if (lo >= a && hi < z) return 1;
    }
    /* Writes may span colour and depth; check each byte range separately via the model's
     * single interval: accept when the interval lies inside the union [min, max) of the
     * colour target and the depth surface and nothing between them is a foreign surface. */
    uint64_t c = b->colour[1].offset, cz = c + (uint64_t)b->colour[1].pitch * b->height,
             d = b->depth.offset, dz = d + (uint64_t)b->depth.pitch * b->height;
    uint64_t first = c < d ? c : d, last = cz > dz ? cz : dz;
    return lo >= first && hi < last && (cz <= d || dz <= c) &&
           !(b->texture_offset < last && b->texture_offset + (uint64_t)b->texture_bytes > first);
}

/* ---- scene builders ---------------------------------------------------------------- */

static unsigned scene_triangle(const struct sis315_target *t, uint32_t *buf, unsigned cap)
{
    struct sis315_stream s = {buf, 0, cap};
    struct sis315_state st;
    struct sis315_vertex v[3] = {{-.5f, -.5f, 0, 0xffff0000u, {0, 0}, {0, 0}, 0, 0, 0}, {.5f, -.5f, 0, 0xff00ff00u, {0, 0}, {0, 0}, 0, 0, 0},
                                 {0, .5f, 0, 0xff0000ffu, {0, 0}, {0, 0}, 0, 0, 0}};
    base_state(t, &st);
    CHECK(!sis315_emit_init(&s, t));
    CHECK(!sis315_emit_fill(&s, t, 0, 0, 0, t->width, t->height, 0xff404040u));
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, 3));
    CHECK(!sis315_emit_pad(&s));
    return s.count;
}

static void put_texture(uint8_t *vram, unsigned offset, unsigned w, unsigned h)
{
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) {
            uint32_t c = ((x / 4u) ^ (y / 4u)) & 1u ? 0xffffffffu : 0x80ff0000u;
            memcpy(vram + offset + (y * w + x) * 4u, &c, 4);
        }
}

static unsigned scene_features(const struct sis315_target *t, unsigned tex_offset, uint32_t *buf, unsigned cap)
{
    struct sis315_stream s = {buf, 0, cap};
    struct sis315_state st;
    base_state(t, &st);
    CHECK(!sis315_emit_init(&s, t));
    CHECK(!sis315_emit_fill(&s, t, 0, 0, 0, t->width, t->height, 0xff000000u));
    CHECK(!sis315_emit_fill(&s, t, 1, 0, 0, t->width, t->height, 0xffffu));
    /* 1. depth: a far green quad, then a nearer red triangle drawn first must still win. */
    st.depth_test = 1; st.depth_write = 1; st.depth_func = 1; /* GL_LESS */
    {
        struct sis315_vertex red[3] = {{-.9f, -.9f, -.5f, 0xffff0000u, {0, 0}, {0, 0}, 0, 0, 0}, {.1f, -.9f, -.5f, 0xffff0000u, {0, 0}, {0, 0}, 0, 0, 0},
                                       {-.9f, .1f, -.5f, 0xffff0000u, {0, 0}, {0, 0}, 0, 0, 0}};
        struct sis315_vertex green[6] = {{-.9f, -.9f, .5f, 0xff00ff00u, {0, 0}, {0, 0}, 0, 0, 0}, {.1f, -.9f, .5f, 0xff00ff00u, {0, 0}, {0, 0}, 0, 0, 0},
                                         {.1f, .1f, .5f, 0xff00ff00u, {0, 0}, {0, 0}, 0, 0, 0}, {-.9f, -.9f, .5f, 0xff00ff00u, {0, 0}, {0, 0}, 0, 0, 0},
                                         {.1f, .1f, .5f, 0xff00ff00u, {0, 0}, {0, 0}, 0, 0, 0}, {-.9f, .1f, .5f, 0xff00ff00u, {0, 0}, {0, 0}, 0, 0, 0}};
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, red, 3));
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, green, 6));
    }
    st.depth_test = 0;
    /* 2. textured quad (modulate, white vertices) in the upper right, nearest, repeat. */
    st.textures = 1;
    st.tex[0] = tex_simple(tex_offset, 16, 16, SIS315_TEX_ARGB8888, SIS315_C_MODULATE, SIS315_A_MODULATE);
    {
        struct sis315_vertex q[6] = {{.2f, .2f, 0, 0xffffffffu, {0, 0}, {0, 0}, 0, 0, 0}, {.9f, .2f, 0, 0xffffffffu, {1, 0}, {0, 0}, 0, 0, 0},
                                     {.9f, .9f, 0, 0xffffffffu, {1, 0}, {1, 0}, 0, 0, 0}, {.2f, .2f, 0, 0xffffffffu, {0, 0}, {0, 0}, 0, 0, 0},
                                     {.9f, .9f, 0, 0xffffffffu, {1, 0}, {1, 0}, 0, 0, 0}, {.2f, .9f, 0, 0xffffffffu, {0, 0}, {1, 0}, 0, 0, 0}};
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, q, 6));
    }
    st.textures = 0;
    /* 3. blended half-transparent blue over the lower right, alpha test discarding alpha < 0.25 */
    st.blend = 1; st.blend_src = 4; st.blend_dst = 5;
    st.alpha_test = 1; st.alpha_func = 6; st.alpha_ref = 64; /* GL_GEQUAL */
    {
        struct sis315_vertex b[6] = {{.2f, -.9f, 0, 0x800000ffu, {0, 0}, {0, 0}, 0, 0, 0}, {.9f, -.9f, 0, 0x800000ffu, {0, 0}, {0, 0}, 0, 0, 0},
                                     {.9f, -.2f, 0, 0x800000ffu, {0, 0}, {0, 0}, 0, 0, 0},
                                     {.2f, -.8f, 0, 0x100000ffu, {0, 0}, {0, 0}, 0, 0, 0}, {.8f, -.2f, 0, 0x100000ffu, {0, 0}, {0, 0}, 0, 0, 0},
                                     {.2f, -.2f, 0, 0x100000ffu, {0, 0}, {0, 0}, 0, 0, 0}};
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, b, 6));
    }
    st.blend = 0; st.alpha_test = 0;
    /* 4. scissored yellow lines and white points in the upper left, red channel masked off. */
    st.scissor = 1; st.sc_x = 0; st.sc_y = (int)t->height / 2; st.sc_w = t->width / 4; st.sc_h = t->height / 2;
    st.colour_mask = 0xff00ffffu;
    {
        struct sis315_vertex l[4] = {{-1, .52f, 0, 0xffffff00u, {0, 0}, {0, 0}, 0, 0, 0}, {1, .52f, 0, 0xffffff00u, {0, 0}, {0, 0}, 0, 0, 0},
                                     {-.8f, .3f, 0, 0xffffff00u, {0, 0}, {0, 0}, 0, 0, 0}, {-.8f, .9f, 0, 0xffffff00u, {0, 0}, {0, 0}, 0, 0, 0}};
        struct sis315_vertex p[2] = {{-.6f, .8f, 0, 0xffffffffu, {0, 0}, {0, 0}, 0, 0, 0}, {.6f, .8f, 0, 0xffffffffu, {0, 0}, {0, 0}, 0, 0, 0}};
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_LINES, l, 4));
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_POINTS, p, 2));
    }
    CHECK(!sis315_emit_pad(&s));
    return s.count;
}

/* GL window (origin bottom-left, pixel centre) of an NDC point, then the row in memory. */
static unsigned wx(const struct sis315_target *t, float x) { return (unsigned)((x + 1) * .5f * (float)t->width); }
static unsigned wy(const struct sis315_target *t, float y) { return t->height - 1u - (unsigned)((y + 1) * .5f * (float)t->height); }

static void test_scenes(unsigned cls)
{
    static uint8_t vram[VRAM];
    struct sis315_3d_layout l;
    struct sis315_3d_binding b;
    struct sis315_target t;
    struct sis315_model m;
    unsigned n;
    layout(cls, 128, 128, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_of(&l, &t);
    CHECK(sis315_3d_binding_valid(&b));

    memset(vram, 0x5a, sizeof vram);
    n = scene_triangle(&t, words, SIS315_3D_MAX_WORDS);
    execute(&b, vram, words, n, &m);
    CHECK(inside_binding(&b, &m));
    CHECK(m.packets == 1 && m.primitives == 1 && m.fills == 1);
    /* Centre of the triangle: the three colours mixed; corners keep the clear colour. */
    {
        uint32_t c = px(vram, &t, wx(&t, 0), wy(&t, -.17f));
        CHECK(near8(c, 0xff555555u, 12));
        CHECK(px(vram, &t, 1, 1) == 0xff404040u && px(vram, &t, 126, 126) == 0xff404040u);
        CHECK(near8(px(vram, &t, wx(&t, -.45f), wy(&t, -.47f)), 0xffff0000u, 40));
        CHECK(read32(vram, l.front) == 0x5a5a5a5au); /* the scanout is not the render target */
    }
    unsigned long tri_pixels = m.pixels_written - 128ul * 128ul;
    CHECK(tri_pixels > 128ul * 128ul / 8u - 200 && tri_pixels < 128ul * 128ul / 8u + 200);

    memset(vram, 0, sizeof vram);
    put_texture(vram, l.texture, 16, 16);
    n = scene_features(&t, l.texture, words, SIS315_3D_MAX_WORDS);
    execute(&b, vram, words, n, &m);
    CHECK(inside_binding(&b, &m));
    /* depth: the red triangle is nearer; where both overlap red stays. */
    CHECK(px(vram, &t, wx(&t, -.8f), wy(&t, -.8f)) == 0xffff0000u);
    CHECK(px(vram, &t, wx(&t, 0), wy(&t, 0)) == 0xff00ff00u);
    /* texture: checker of white and half-alpha red, modulated by white. */
    {
        unsigned red = 0, white = 0, other = 0;
        for (unsigned y = wy(&t, .85f); y <= wy(&t, .25f); ++y)
            for (unsigned x = wx(&t, .25f); x <= wx(&t, .85f); ++x) {
                uint32_t c = px(vram, &t, x, y);
                red += c == 0x80ff0000u;
                white += c == 0xffffffffu;
                other += c != 0x80ff0000u && c != 0xffffffffu;
            }
        CHECK(red > 200 && white > 200 && !other);
    }
    /* blend: half blue over black; alpha test removed the far corner (alpha 0x10 < 64). */
    CHECK(near8(px(vram, &t, wx(&t, .8f), wy(&t, -.8f)), 0xbf000080u, 2));
    CHECK(px(vram, &t, wx(&t, .3f), wy(&t, -.3f)) == 0xff000000u);
    /* scissor + colour mask: the line inside the scissor box is green only; outside untouched. */
    CHECK(px(vram, &t, wx(&t, -.9f), wy(&t, .52f)) == 0xff00ff00u);
    CHECK(px(vram, &t, wx(&t, .1f), wy(&t, .52f)) == 0xff000000u);
    CHECK(px(vram, &t, wx(&t, -.6f), wy(&t, .8f)) == 0xff00ffffu);
    CHECK(px(vram, &t, wx(&t, .6f), wy(&t, .8f)) != 0xff00ffffu);
    printf("sis315 class 0x%x: triangle (%lu pixels) and feature scene (depth, texture, blend, alpha, scissor, mask, lines, points) PASS\n",
           cls, tri_pixels);
}

/* ---- owner ------------------------------------------------------------------------------ */

struct mock { uint8_t *vram; struct sis315_model model; unsigned queued, calls, fail_at, idle_fail; int quarantined, drop; };
static int mock_queue(void *ctx, const uint32_t *w, unsigned n)
{
    struct mock *k = ctx;
    if ((n & 3u) || !n) return -EINVAL;
    if (k->fail_at && k->calls + 1 >= k->fail_at) return -EIO;
    k->calls++;
    k->queued += n;
    if (k->drop) return 0; /* an engine that accepts the queue and draws nothing */
    return sis315_model_run(&k->model, w, n) ? -EIO : 0;
}
static int mock_idle(void *ctx) { struct mock *k = ctx; return k->idle_fail ? -EIO : 0; }
static int mock_copy(void *ctx, void *dst, const void *src, unsigned bytes) { (void)ctx; memcpy(dst, src, bytes); return 0; }
static int mock_reset(void *ctx) { (void)ctx; return 0; }
static void mock_quarantine(void *ctx, const char *why) { (void)why; ((struct mock *)ctx)->quarantined = 1; }
static int mock_read(void *ctx, unsigned offset, unsigned bytes, uint32_t *value)
{
    struct mock *k = ctx;
    if (offset + bytes > VRAM) return -EIO;
    *value = 0;
    memcpy(value, k->vram + offset, bytes);
    return 0;
}

static void test_owner(unsigned cls)
{
    static struct sis315_3d_owner owner;
    static uint8_t vram[VRAM];
    struct mock k = {vram, {0}, 0, 0, 0, 0, 0, 0};
    struct sis315_3d_owner_ops ops = {&k, {&k, mock_queue, mock_idle}, mock_copy, mock_reset, mock_read, mock_quarantine,
                                      NULL /* fx-sis315win: no 2D copy in these owner checks */};
    struct sis315_3d_layout l, bad;
    struct sis315_target t;
    unsigned gen = 0, n;
    layout(cls, 128, 128, 32, &l);
    target_of(&l, &t);
    sis315_model_init(&k.model, vram, VRAM, 0, cls);
    memset(&owner, 0, sizeof owner);
    bad = l; bad.depth += 64;
    CHECK(sis315_3d_owner_open(&owner, &bad, &ops, 7, &gen) == -EINVAL);
    CHECK(!sis315_3d_owner_open(&owner, &l, &ops, 7, &gen) && gen == 1);
    CHECK(sis315_3d_owner_open(&owner, &l, &ops, 7, &gen) == -EBUSY);
    n = scene_triangle(&t, words, SIS315_3D_MAX_WORDS);
    CHECK(sis315_3d_owner_submit(&owner, 8, 1, words, n) == -EPERM);
    CHECK(sis315_3d_owner_submit(&owner, 7, 2, words, n) == -ESTALE);
    CHECK(!sis315_3d_owner_submit(&owner, 7, 1, words, n));
    CHECK(k.queued == ((n + 3u) & ~3u) && !k.model.error && k.model.packets == 1);
    /* A refused stream reaches no queue call. */
    {
        unsigned before = k.calls;
        uint32_t saved = words[3];
        words[3] = 0x12345678u; /* the value of a fixed register */
        CHECK(sis315_3d_owner_submit(&owner, 7, 1, words, n) == -EINVAL);
        words[3] = saved;
        CHECK(k.calls == before && owner.refusals == 1);
    }
    /* A queue failure after the first chunk quarantines. */
    k.fail_at = k.calls + 2;
    CHECK(sis315_3d_owner_submit(&owner, 7, 1, words, n) == -EIO && k.quarantined && owner.quarantined);
    CHECK(sis315_3d_owner_submit(&owner, 7, 1, words, n) == -EIO);
    k.fail_at = 0;
    CHECK(!sis315_3d_owner_revoke(&owner) && owner.state == SIS315_3D_REVOKED);
    CHECK(sis315_3d_owner_submit(&owner, 7, 1, words, n) == -ESTALE);
    CHECK(sis315_3d_owner_close(&owner) == -EBUSY);
    /* Hand-back: the class's initialisation stream, verified and executed; identical to the
     * encoder's own initialisation block. */
    {
        unsigned before = k.queued;
        uint32_t enc[512];
        struct sis315_stream s = {enc, 0, 512};
        CHECK(!sis315_emit_init(&s, &t));
        CHECK(!sis315_3d_owner_restore2d(&owner) && owner.state == SIS315_3D_HANDED_BACK);
        CHECK(k.queued - before == ((s.count + 3u) & ~3u));
        CHECK(!memcmp(owner.stage, enc, s.count * 4u));
    }
    CHECK(!sis315_3d_owner_close(&owner) && owner.state == SIS315_3D_CLOSED);
    CHECK(!sis315_3d_owner_open(&owner, &l, &ops, 9, &gen) && gen == 2);
    k.idle_fail = 1;
    CHECK(sis315_3d_owner_submit(&owner, 9, 2, words, n) == -EIO && owner.quarantined);
    CHECK(sis315_3d_owner_revoke(&owner) == -EIO);
    k.idle_fail = 0;
    CHECK(!sis315_3d_owner_revoke(&owner) && !sis315_3d_owner_restore2d(&owner) && !sis315_3d_owner_close(&owner));
    printf("sis315 class 0x%x: owner open/submit/refusal/quarantine/revoke/hand-back/close PASS\n", cls);
}

/* ---- verifier refusals and mutation sweep --------------------------------------------- */

static uint32_t rng = 0x5eed1234u;
static uint32_t next(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

/* Every word of a verified stream, eight mutants each, and every prefix: a stream the verifier
 * accepts writes only inside the binding's colour and depth surfaces (model oracle). Output: one
 * line. Bounded: n * 8 model runs over a 64x64 binding. */
static void sweep(const struct sis315_3d_binding *b, uint8_t *vram, const uint32_t *w, unsigned n, unsigned cls,
                  const char *what)
{
    static uint32_t copy[SIS315_3D_MAX_WORDS];
    static struct sis315_model m;
    unsigned long accepted = 0, refused = 0, executed = 0, truncated = 0;
    CHECK(!sis315_3d_verify(b, w, n));
    for (unsigned i = 0; i < n; ++i)
        for (unsigned k = 0; k < 8; ++k) {
            uint32_t v = w[i];
            switch (k) {
            case 0: v ^= 1u << (next() & 31u); break;
            case 1: v ^= 1u << (next() & 31u); break;
            case 2: v = 0; break;
            case 3: v = 0xffffffffu; break;
            case 4: v += 1; break;
            case 5: v -= 64; break;
            case 6: v = next(); break;
            default: v = (v & 0xffff0000u) | (next() & 0xffffu); break;
            }
            if (v == w[i]) continue;
            memcpy(copy, w, n * 4u);
            copy[i] = v;
            if (sis315_3d_verify(b, copy, n)) { ++refused; continue; }
            ++accepted;
            sis315_model_init(&m, vram, VRAM, 0, cls);
            m.allowed = binding_allows; m.allowed_ctx = (void *)b;
            if (!sis315_model_run(&m, copy, n)) ++executed;
            if (!inside_binding(b, &m)) {
                fprintf(stderr, "mutant at word %u (%08x -> %08x) wrote outside the binding\n", i, w[i], v);
                exit(1);
            }
        }
    /* Truncations: every prefix that ends inside a record is refused. */
    for (unsigned cut = 1; cut < n; ++cut) {
        if (!sis315_3d_verify(b, w, cut)) continue;
        ++truncated;
        sis315_model_init(&m, vram, VRAM, 0, cls);
        m.allowed = binding_allows; m.allowed_ctx = (void *)b;
        sis315_model_run(&m, w, cut);
        CHECK(inside_binding(b, &m));
    }
    CHECK(refused > accepted);
    printf("sis315 class 0x%x: mutation sweep (%s) %u words: %lu refused, %lu accepted (%lu executed by the model, "
           "all writes inside the binding); %lu record-aligned prefixes accepted PASS\n",
           cls, what, n, refused, accepted, executed, truncated);
}

static void test_refusals(unsigned cls)
{
    static uint8_t vram[VRAM];
    struct sis315_3d_layout l;
    struct sis315_3d_binding b;
    struct sis315_target t;
    unsigned n;
    layout(cls, 64, 64, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_of(&l, &t);
    n = scene_triangle(&t, words, SIS315_3D_MAX_WORDS);
    CHECK(!sis315_3d_verify(&b, words, n));
    CHECK(sis315_3d_verify(&b, words, 0) == -EINVAL);
    {
        static const uint32_t probes[][2] = {
            {0x368085c4u, 0}, {0x36808ac0u, 0x2e000000u}, {0x16808210u, 0}, {0x768a8b00u, 0x62100001u},
            {0x568a8200u, 0x62100001u}, {0x36808b14u, 0}, {0x36808b28u, 0x123u}, {0x36808bb8u, 0},
            {0x36808b64u, 0x00002000u | 65u}, {0x36808b00u, 0x000000a1u}, {0x36808b00u, 0x000001a0u},
            {0x36808b5cu, 0x001000bbu}, {0x36808ae8u, 0x41b06089u}, {0x36809408u, 0x7f800000u},
            {0x368095a0u, 0x7fc00000u}, {0x36808d60u, 7}, {0x36808b0au, 0}, {0x12345678u, 0},
        };
        for (unsigned i = 0; i < sizeof probes / sizeof probes[0]; ++i) {
            uint32_t s[2] = {probes[i][0], probes[i][1]};
            if (sis315_3d_verify(&b, s, 2) != -EINVAL) { fprintf(stderr, "probe %u accepted\n", i); exit(1); }
        }
    }
    /* A draw before its state, and a draw whose clip leaves the drawable. */
    {
        uint32_t s[8] = {0xB68A0000u, 0x62100003u, 0, 0, 0};
        CHECK(sis315_3d_verify(&b, s, 5) == -EINVAL);
    }
    /* A fill of a surface that is not the binding's, and one past its bottom row. */
    {
        uint32_t s[8] = {0x968A0005u, 0x62100006u, 0, l.texture, (64u << 16) | l.pitch, (64u << 16) | 64u, 0, 0x0002f000u};
        CHECK(sis315_3d_verify(&b, s, 8) == -EINVAL);
        s[3] = l.back; s[4] = (64u << 16) | l.pitch; s[2] = 1u << 16;
        CHECK(sis315_3d_verify(&b, s, 8) == -EINVAL);
        s[2] = 0;
        CHECK(!sis315_3d_verify(&b, s, 8));
        s[7] = 0x0001f000u;
        CHECK(sis315_3d_verify(&b, s, 8) == -EINVAL);
    }

    printf("sis315 class 0x%x: verifier refusal probes PASS\n", cls);
    /* Mutation sweep over the feature scene: every word, eight mutants each. A mutant the verifier
     * accepts must keep every model write inside the binding's colour and depth surfaces. */
    put_texture(vram, l.texture, 16, 16);
    n = scene_features(&t, l.texture, words, SIS315_3D_MAX_WORDS);
    sweep(&b, vram, words, n, cls, "feature scene");
}

/* ---- encoder self-checks ----------------------------------------------------------------- */

static void test_encoder(unsigned cls)
{
    struct sis315_3d_layout l;
    struct sis315_target t;
    struct sis315_state st;
    uint32_t small[64];
    struct sis315_stream s = {small, 0, 64};
    struct sis315_vertex v[3] = {{0, 0, 0, 0, {0, 0}, {0, 0}, 0, 0, 0}, {1, 0, 0, 0, {0, 0}, {0, 0}, 0, 0, 0}, {0, 1, 0, 0, {0, 0}, {0, 0}, 0, 0, 0}};
    layout(cls, 64, 64, 32, &l);
    target_of(&l, &t);
    base_state(&t, &st);
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -ENOSPC && s.count == 0);
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 2) == -EINVAL);
    v[1].x = NAN;
    s.capacity = 64;
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -EINVAL && s.count == 0);
    st.textures = 1;
    st.tex[0] = tex_simple(l.texture + 8, 8, 8, SIS315_TEX_ARGB8888, SIS315_C_MODULATE, SIS315_A_MODULATE);
    v[1].x = 1;
    s.capacity = 4096;
    {
        static uint32_t big[4096];
        s.words = big;
        CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -EINVAL && !s.count); /* 16-byte alignment */
        st.tex[0].offset[0] = l.texture;
        CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) && s.count); /* narrow rows are allowed */
        s.count = 0;
        st.tex[0].levels = 5; /* 8x8 has four levels */
        CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -EINVAL);
        st.tex[0].levels = 1;
        st.tex[0].alpha = SIS315_A_BLEND; /* class 0x800 has no alpha BLEND */
        CHECK((sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -EINVAL) == (cls == 0x800));
        s.count = 0;
        st.tex[0].alpha = SIS315_A_MODULATE;
        st.stencil = 1; /* stencil needs the Z24S8 surface */
        CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -EINVAL);
        st.stencil = 0;
        CHECK(sis315_emit_clear3d(&s, &t, 0, 0, 8, 8, 1, .5f, 0, 0, 0, SIS315_ZS_INIT) == -EINVAL); /* Z16: 2D fill only */
        s.words = small;
        s.count = 0;
    }
    /* The fully scissored-out draw emits nothing. */
    st.textures = 0; st.scissor = 1; st.sc_x = 200; st.sc_w = 4; st.sc_h = 4;
    s.capacity = 64;
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) && s.count == 0);
    printf("sis315 class 0x%x: encoder refusals and all-or-nothing output PASS\n", cls);
}

/* ---- round 3: first-use functional test ------------------------------------------------- */

static void test_selftest(unsigned cls, unsigned bpp)
{
    static struct sis315_3d_owner owner;
    static uint8_t vram[VRAM];
    static uint32_t enc[SIS315_3D_MAX_WORDS], kern[SIS315_3D_MAX_WORDS];
    struct mock k = {vram, {0}, 0, 0, 0, 0, 0, 0};
    struct sis315_3d_owner_ops ops = {&k, {&k, mock_queue, mock_idle}, mock_copy, mock_reset, mock_read, mock_quarantine,
                                      NULL /* fx-sis315win: no 2D copy in these owner checks */};
    struct sis315_3d_layout l;
    struct sis315_target t;
    struct sis315_state st;
    struct sis315_stream s = {enc, 0, SIS315_3D_MAX_WORDS};
    struct sis315_vertex v[3] = {{-1, -1, 0, 0xffff0000u, {0, 0}, {0, 0}, 0, 0, 0}, {1, -1, 0, 0xffff0000u, {0, 0}, {0, 0}, 0, 0, 0},
                                 {-1, 1, 0, 0xffff0000u, {0, 0}, {0, 0}, 0, 0, 0}};
    unsigned gen = 0, n;
    layout(cls, 128, 96, bpp, &l);
    target_of(&l, &t);
    /* The kernel's stream (constants, no floating point) equals the encoder's for the same state. */
    base_state(&t, &st);
    st.vp_x = 0; st.vp_y = (int)t.height - 16; st.vp_w = 16; st.vp_h = 16;
    CHECK(!sis315_emit_init(&s, &t));
    CHECK(!sis315_emit_fill(&s, &t, 0, 0, 0, 16, 16, bpp == 32 ? 0xff0000ffu : 0x001fu));
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3));
    n = sis315_3d_selftest_stream(&l, kern, SIS315_3D_MAX_WORDS);
    if (n != s.count || memcmp(kern, enc, n * 4u)) {
        unsigned i = 0;
        while (i < n && i < s.count && kern[i] == enc[i]) ++i;
        fprintf(stderr, "self-test stream differs at word %u (kernel %u words, encoder %u): %08x vs %08x\n", i, n,
                s.count, i < n ? kern[i] : 0, i < s.count ? enc[i] : 0);
        exit(1);
    }
    CHECK(sis315_3d_selftest_stream(&l, kern, n - 1) == 0);
    /* A working engine passes; the test runs once, before the client's first stream. */
    memset(vram, 0x77, sizeof vram);
    sis315_model_init(&k.model, vram, VRAM, 0, cls);
    memset(&owner, 0, sizeof owner);
    CHECK(sis315_3d_owner_selftest(&owner) == -EBUSY);
    CHECK(!sis315_3d_owner_open(&owner, &l, &ops, 5, &gen));
    CHECK(!sis315_3d_owner_selftest(&owner) && !k.quarantined && !owner.selftest_failed && owner.engine_touched);
    CHECK(k.model.primitives == 1 && k.model.fills == 1 && k.model.violations == 0);
    CHECK(!sis315_3d_owner_revoke(&owner) && !sis315_3d_owner_restore2d(&owner) && !sis315_3d_owner_close(&owner));
    /* An idle engine that drew nothing: -ENODEV, nothing quarantined (the 3D path alone is lost). */
    memset(vram, 0x77, sizeof vram);
    k.drop = 1;
    CHECK(!sis315_3d_owner_open(&owner, &l, &ops, 5, &gen));
    CHECK(sis315_3d_owner_selftest(&owner) == -ENODEV && owner.selftest_failed && !k.quarantined);
    CHECK(!sis315_3d_owner_revoke(&owner) && !sis315_3d_owner_restore2d(&owner) && !sis315_3d_owner_close(&owner));
    /* A hang (idle proof fails): -EIO and the provider is quarantined. */
    k.drop = 0;
    CHECK(!sis315_3d_owner_open(&owner, &l, &ops, 5, &gen));
    k.idle_fail = 1;
    CHECK(sis315_3d_owner_selftest(&owner) == -EIO && k.quarantined && owner.quarantined);
    printf("sis315 class 0x%x: first-use functional test (%u-bit, %u words = encoder stream; pass, wrong pixels, hang) PASS\n",
           cls, bpp, n);
}

/* ---- round 3: the features the vendor ICD drives ---------------------------------------- */

static void frustum(float m[16], float l, float r, float b, float t, float n, float f)
{
    memset(m, 0, 16 * sizeof(float));
    m[0] = 2 * n / (r - l); m[5] = 2 * n / (t - b); m[8] = (r + l) / (r - l); m[9] = (t + b) / (t - b);
    m[10] = -(f + n) / (f - n); m[11] = -1; m[14] = -2 * f * n / (f - n);
}
static void mat_mul(float out[16], const float a[16], const float b[16])
{
    for (unsigned c = 0; c < 4; ++c)
        for (unsigned r = 0; r < 4; ++r) {
            float v = 0;
            for (unsigned k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = v;
        }
}
static void fill_texels(uint8_t *vram, unsigned offset, unsigned pitch, unsigned w, unsigned h, unsigned bytes,
                        uint32_t value)
{
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) memcpy(vram + offset + y * pitch + x * bytes, &value, bytes);
}
static struct sis315_vertex V(float x, float y, float z, uint32_t c, float s0, float t0, float s1, float t1)
{
    struct sis315_vertex v = {x, y, z, c, {s0, s1}, {t0, t1}, 0, 0, 0};
    return v;
}
static unsigned quad(struct sis315_vertex *v, float x0, float y0, float x1, float y1, float z, uint32_t c)
{
    v[0] = V(x0, y0, z, c, 0, 0, 0, 0); v[1] = V(x1, y0, z, c, 1, 0, 1, 0); v[2] = V(x1, y1, z, c, 1, 1, 1, 1);
    v[3] = V(x0, y0, z, c, 0, 0, 0, 0); v[4] = V(x1, y1, z, c, 1, 1, 1, 1); v[5] = V(x0, y1, z, c, 0, 1, 0, 1);
    return 6;
}
static uint32_t depthword(const uint8_t *vram, const struct sis315_target *t, unsigned x, unsigned y)
{
    return read32(vram, t->depth_offset + y * t->depth_pitch + x * 4u);
}

/* Z24S8: the 3D clear (depth and stencil, stencil under a write mask), stencil test and operations,
 * depth on the Z24S8 word. Returns the stream length. */
static unsigned scene_stencil(const struct sis315_target *t, uint32_t *buf, unsigned cap)
{
    struct sis315_stream s = {buf, 0, cap};
    struct sis315_state st;
    struct sis315_vertex v[6];
    base_state(t, &st);
    CHECK(!sis315_emit_init(&s, t));
    CHECK(!sis315_emit_fill(&s, t, 0, 0, 0, t->width, t->height, 0xff000000u));
    CHECK(!sis315_emit_clear3d(&s, t, 0, 0, t->width, t->height, 1, 1.0f, 1, 0, 0xff, SIS315_ZS_INIT));
    /* 1. Write stencil 1 in the left half, no colour. */
    st.stencil = 1; st.stencil_func = 7; st.stencil_ref = 1; st.stencil_mask = 0xff; st.stencil_write = 0xff;
    st.stencil_zpass = 2; st.colour_mask = 0;
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 0, 1, 0, 0xffffffffu)));
    /* 2. Red everywhere where stencil == 1, incrementing it there. */
    st.colour_mask = 0xffffffffu; st.stencil_func = 2; st.stencil_zpass = 3;
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 1, 1, 0, 0xffff0000u)));
    /* 3. Stencil-only clear of the top-right quarter under write mask 0x0F, value 0x33. */
    CHECK(!sis315_emit_clear3d(&s, t, t->width / 2, 0, t->width / 2, t->height / 2, 0, 0, 1, 0x33, 0x0f, SIS315_ZS_INIT));
    /* 4. Depth test LESS with depth write on the Z24S8 word: a green quad at window z 0.5 in the
     *    bottom half, stencil off. */
    st.stencil = 0; st.depth_test = 1; st.depth_write = 1; st.depth_func = 1;
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 1, 0, 0, 0xff00ff00u)));
    CHECK(!sis315_emit_pad(&s));
    return s.count;
}

/* Z32: 32-bit fill clear with the 26-bit floating encoding, depth test. */
static unsigned scene_z32(const struct sis315_target *t, uint32_t *buf, unsigned cap)
{
    struct sis315_stream s = {buf, 0, cap};
    struct sis315_state st;
    struct sis315_vertex v[6];
    base_state(t, &st);
    CHECK(!sis315_emit_init(&s, t));
    CHECK(!sis315_emit_fill(&s, t, 0, 0, 0, t->width, t->height, 0xff000000u));
    CHECK(!sis315_emit_fill(&s, t, 1, 0, 0, t->width, t->height, sis315_depth32_encode(1.0f)));
    st.depth_test = 1; st.depth_write = 1; st.depth_func = 1;
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -.8f, -.8f, .2f, .2f, -.5f, 0xffff0000u)));
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -.2f, -.2f, .8f, .8f, .5f, 0xff00ff00u)));
    CHECK(!sis315_emit_pad(&s));
    return s.count;
}

/* Textures: two units (MODULATE then ADD, unit 1 a 4x4 texture with 16-byte rows), ARGB4444 and
 * XRGB1555 REPLACE, BLEND with the environment colour, a mipmap chain (nearest level), mirror and
 * border wrapping. */
struct texlay { unsigned checker, narrow, argb4444, xrgb1555, lum, mip[5], halves; };
static void textures(uint8_t *vram, const struct sis315_3d_layout *l, struct texlay *x)
{
    static const uint32_t level[5] = {0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffffffu, 0xffffff00u};
    unsigned at = l->texture;
    x->checker = at; put_texture(vram, at, 16, 16); at += 16 * 64;
    x->narrow = at; fill_texels(vram, at, 16, 4, 4, 4, 0xff000040u); at += 4 * 16;
    x->argb4444 = at; fill_texels(vram, at, 32, 16, 16, 2, 0xf84cu); at += 16 * 32;
    x->xrgb1555 = at; fill_texels(vram, at, 32, 16, 16, 2, 0x8000u | 31u << 10 | 16u << 5); at += 16 * 32;
    x->lum = at; fill_texels(vram, at, 64, 16, 16, 4, 0xff808080u); at += 16 * 64;
    for (unsigned lv = 0, size = 16; lv < 5; ++lv, size /= 2) {
        unsigned pitch = sis315_texture_pitch(SIS315_TEX_ARGB8888, size);
        x->mip[lv] = at;
        fill_texels(vram, at, pitch, size, size, 4, level[lv]);
        at += (pitch * size + 15u) & ~15u;
    }
    x->halves = at;
    for (unsigned y = 0; y < 16; ++y)
        for (unsigned xx = 0; xx < 16; ++xx) {
            uint32_t c = xx < 8 ? 0xffff0000u : 0xff0000ffu;
            memcpy(vram + at + y * 64 + xx * 4, &c, 4);
        }
}
static unsigned scene_textures(const struct sis315_target *t, const struct texlay *x, uint32_t *buf, unsigned cap)
{
    struct sis315_stream s = {buf, 0, cap};
    struct sis315_state st;
    struct sis315_vertex v[6];
    base_state(t, &st);
    CHECK(!sis315_emit_init(&s, t));
    CHECK(!sis315_emit_fill(&s, t, 0, 0, 0, t->width, t->height, 0xff000000u));
    /* 1. Two units, bottom-left. */
    st.textures = 2;
    st.tex[0] = tex_simple(x->checker, 16, 16, SIS315_TEX_ARGB8888, SIS315_C_MODULATE, SIS315_A_MODULATE);
    st.tex[1] = tex_simple(x->narrow, 4, 4, SIS315_TEX_XRGB8888, SIS315_C_ADD, SIS315_A_PASS);
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, -.5f, -.5f, 0, 0xff808080u)));
    /* 2. ARGB4444 and XRGB1555, REPLACE. */
    st.textures = 1;
    st.tex[0] = tex_simple(x->argb4444, 16, 16, SIS315_TEX_ARGB4444, SIS315_C_REPLACE, SIS315_A_REPLACE);
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -.5f, -1, 0, -.5f, 0, 0xffffffffu)));
    st.tex[0] = tex_simple(x->xrgb1555, 16, 16, SIS315_TEX_XRGB1555, SIS315_C_REPLACE, SIS315_A_PASS);
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, 0, -1, .5f, -.5f, 0, 0xffffffffu)));
    /* 3. BLEND: white fragment, blue environment, luminance 0.5 -> (0.5, 0.5, 1). */
    st.tex[0] = tex_simple(x->lum, 16, 16, SIS315_TEX_XRGB8888, SIS315_C_BLEND, SIS315_A_PASS);
    st.env_colour[0] = 0xff0000ffu;
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, .5f, -1, 1, -.5f, 0, 0xffffffffu)));
    /* 4. Mipmap chain, nearest level: a 4-pixel quad samples level 2 (blue). */
    st.tex[0] = tex_simple(x->mip[0], 16, 16, SIS315_TEX_ARGB8888, SIS315_C_REPLACE, SIS315_A_REPLACE);
    st.tex[0].levels = 5; st.tex[0].mip = 1;
    memcpy(st.tex[0].offset, x->mip, sizeof x->mip);
    {
        float px = 2.0f / (float)t->width;
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -1, 0, -1 + 4 * px, 4 * px, 0, 0xffffffffu)));
    }
    /* 5. Mirror in s (coordinates 0..2) and border in t (coordinates -0.5..1.5). */
    st.tex[0] = tex_simple(x->halves, 16, 16, SIS315_TEX_ARGB8888, SIS315_C_REPLACE, SIS315_A_REPLACE);
    st.tex[0].wrap_s = SIS315_WRAP_MIRROR; st.tex[0].wrap_t = SIS315_WRAP_BORDER;
    {
        unsigned n = quad(v, 0, 0, 1, 1, 0, 0xffffffffu);
        for (unsigned i = 0; i < n; ++i) { v[i].s[0] *= 2; v[i].t[0] = v[i].t[0] * 2 - .5f; }
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, n));
    }
    CHECK(!sis315_emit_pad(&s));
    return s.count;
}

/* Fog (linear, eye distance 4 -> factor 0.5), on-chip culling (back faces, one of two triangles),
 * and a triangle crossing the near plane (the engine clips, spec 5 / E11). */
static unsigned scene_fog_cull_clip(const struct sis315_target *t, int fog_mode, uint32_t *buf, unsigned cap)
{
    struct sis315_stream s = {buf, 0, cap};
    struct sis315_state st;
    struct sis315_vertex v[6];
    float p[16], mv[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -4, 1};
    base_state(t, &st);
    frustum(p, -1, 1, -1, 1, 1, 10);
    mat_mul(st.matrix, p, mv);
    memcpy(st.modelview, mv, sizeof mv);
    CHECK(!sis315_emit_init(&s, t));
    CHECK(!sis315_emit_fill(&s, t, 0, 0, 0, t->width, t->height, 0xff000000u));
    st.fog = 1; st.fog_mode = (enum sis315_fog)fog_mode; st.fog_start = 2; st.fog_end = 6; st.fog_density = .25f;
    st.fog_colour = 0x0000ffu;
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, quad(v, -3, 1, -1, 3, 0, 0xffffffffu)));
    st.fog = 0;
    /* Culling: CCW (front) in the lower-left, CW (back, culled) in the lower-right. */
    st.cull = 1; st.cull_ccw = 0;
    v[0] = V(-3, -3, 0, 0xffff0000u, 0, 0, 0, 0); v[1] = V(-1, -3, 0, 0xffff0000u, 0, 0, 0, 0);
    v[2] = V(-3, -1, 0, 0xffff0000u, 0, 0, 0, 0);
    v[3] = V(1, -3, 0, 0xffff0000u, 0, 0, 0, 0); v[4] = V(1, -1, 0, 0xffff0000u, 0, 0, 0, 0);
    v[5] = V(3, -3, 0, 0xffff0000u, 0, 0, 0, 0);
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, 6));
    st.cull = 0;
    /* Near-plane crossing: two vertices at eye z -2, one behind the eye (eye z +1). */
    v[0] = V(1, 1, 2, 0xff00ff00u, 0, 0, 0, 0); v[1] = V(3, 1, 2, 0xff00ff00u, 0, 0, 0, 0);
    v[2] = V(2, 3, 5, 0xff00ff00u, 0, 0, 0, 0);
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, 3));
    CHECK(!sis315_emit_pad(&s));
    return s.count;
}

static void test_round3(unsigned cls)
{
    static uint8_t vram[VRAM];
    struct sis315_3d_layout l;
    struct sis315_3d_binding b;
    struct sis315_target t;
    struct sis315_model m;
    struct texlay x;
    unsigned n;
    /* Z24S8 */
    layout_z(cls, 128, 128, 32, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_mode(&l, SIS315_Z24S8, &t);
    t.stencil_layout = 1;   /* the stencil layout (the conversion is test_zs_layout's) */
    memset(vram, 0x5a, sizeof vram);
    n = scene_stencil(&t, words, SIS315_3D_MAX_WORDS);
    execute(&b, vram, words, n, &m);
    CHECK(inside_binding(&b, &m));
    CHECK(px(vram, &t, 10, 10) == 0xffff0000u && px(vram, &t, 100, 10) == 0xff000000u);   /* stencil test */
    CHECK(depthword(vram, &t, 10, 10) >> 24 == 2);                                          /* REPLACE, INCR */
    CHECK(depthword(vram, &t, 100, 10) == (0x03u << 24 | 0x00800000u));                     /* masked clear */
    CHECK(depthword(vram, &t, 100, 100) >> 24 == 0 && px(vram, &t, 100, 100) == 0xff00ff00u);
    CHECK((depthword(vram, &t, 100, 100) & 0xffffffu) == sis315_model_z24s8(.5f, 0));       /* depth field */
    CHECK(depthword(vram, &t, 10, 100) >> 24 == 2);                                         /* depth kept S */
    /* Z32 */
    layout_z(cls, 128, 128, 32, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_mode(&l, SIS315_Z32, &t);
    n = scene_z32(&t, words, SIS315_3D_MAX_WORDS);
    execute(&b, vram, words, n, &m);
    CHECK(px(vram, &t, wx(&t, 0), wy(&t, 0)) == 0xffff0000u && px(vram, &t, wx(&t, .6f), wy(&t, .6f)) == 0xff00ff00u);
    CHECK(depthword(vram, &t, wx(&t, 0), wy(&t, 0)) == sis315_depth32_encode(.25f));
    CHECK(fabsf(sis315_depth32_decode(sis315_depth32_encode(.3f)) - .3f) < 1e-5f);
    /* Textures */
    layout(cls, 128, 128, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_of(&l, &t);
    memset(vram, 0, sizeof vram);
    textures(vram, &l, &x);
    n = scene_textures(&t, &x, words, SIS315_3D_MAX_WORDS);
    execute(&b, vram, words, n, &m);
    CHECK(inside_binding(&b, &m));
    {
        unsigned white = 0, red = 0;
        for (unsigned yy = wy(&t, -.55f); yy <= wy(&t, -.95f); ++yy)
            for (unsigned xx = wx(&t, -.95f); xx <= wx(&t, -.55f); ++xx) {
                uint32_t c = px(vram, &t, xx, yy);
                white += near8(c, 0xff8080bfu, 2);    /* 0.5 * white + (0, 0, 0.25) */
                red += near8(c, 0x80800040u, 2);      /* 0.5 * half-alpha red + (0, 0, 0.25) */
            }
        if (!(white > 50 && red > 50))
            fprintf(stderr, "two units: white %u red %u sample %08x\n", white, red, px(vram, &t, wx(&t, -.9f), wy(&t, -.9f)));
        CHECK(white > 50 && red > 50);
    }
    CHECK(near8(px(vram, &t, wx(&t, -.25f), wy(&t, -.75f)), 0xff8844ccu, 1));
    CHECK(near8(px(vram, &t, wx(&t, .25f), wy(&t, -.75f)), 0xffff8400u, 2));
    CHECK(near8(px(vram, &t, wx(&t, .75f), wy(&t, -.75f)), 0xff8080ffu, 2));
    CHECK(px(vram, &t, 1, 62) == 0xff0000ffu);   /* level 2 of the chain */
    {
        unsigned y = wy(&t, .5f);
        CHECK(px(vram, &t, wx(&t, .05f), y) == 0xffff0000u && px(vram, &t, wx(&t, .45f), y) == 0xff0000ffu &&
              px(vram, &t, wx(&t, .55f), y) == 0xff0000ffu && px(vram, &t, wx(&t, .95f), y) == 0xffff0000u);
        CHECK(px(vram, &t, wx(&t, .5f), wy(&t, .02f)) == 0 && px(vram, &t, wx(&t, .5f), wy(&t, .98f)) == 0);
    }
    /* Fog, culling, clipping */
    for (int mode = 0; mode < 3; ++mode) {
        static const uint32_t expect[3] = {0xff8080ffu, 0xff5e5effu, 0xff5e5effu}; /* 0.5; e^-1 both */
        n = scene_fog_cull_clip(&t, mode, words, SIS315_3D_MAX_WORDS);
        execute(&b, vram, words, n, &m);
        if (!near8(px(vram, &t, wx(&t, -.5f), wy(&t, .5f)), expect[mode], 3))
            fprintf(stderr, "fog mode %d: %08x, expected %08x\n", mode, px(vram, &t, wx(&t, -.5f), wy(&t, .5f)), expect[mode]);
        CHECK(near8(px(vram, &t, wx(&t, -.5f), wy(&t, .5f)), expect[mode], 3));
        CHECK(m.culled == 1 && px(vram, &t, wx(&t, -.6f), wy(&t, -.6f)) == 0xffff0000u &&
              px(vram, &t, wx(&t, .6f), wy(&t, -.6f)) == 0xff000000u);
        CHECK(m.clipped >= 1 && m.pixels_written > 128ul * 128ul);
    }
    printf("sis315 class 0x%x: round 3 scenes (Z24S8 stencil and 3D clear, Z32, two units, ARGB4444/XRGB1555, BLEND, "
           "narrow rows, mipmaps, mirror/border, fog linear/exp/exp2, culling, near-plane clipping) PASS\n", cls);
    /* Mutation sweep over a round-3 stream (64x64 Z24S8 binding: stencil, 3D clear, depth). */
    layout_z(cls, 64, 64, 32, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_mode(&l, SIS315_Z24S8, &t);
    t.stencil_layout = 1;
    n = scene_stencil(&t, words, SIS315_3D_MAX_WORDS);
    sweep(&b, vram, words, n, cls, "round 3 stencil/clear scene");
    layout(cls, 64, 64, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_of(&l, &t);
    textures(vram, &l, &x);
    n = scene_textures(&t, &x, words, SIS315_3D_MAX_WORDS);
    sweep(&b, vram, words, n, cls, "round 3 texture scene");
}

/* The last value written to a 3D register in a stream (0xFFFFFFFF when none). */
static uint32_t last_write(const uint32_t *w, unsigned n, unsigned reg)
{
    uint32_t v = 0xffffffffu;
    for (unsigned i = 0; i + 1 < n;) {
        uint32_t h = w[i];
        if (h == 0x168f0000u) { ++i; continue; }
        if ((h & 0x1ff00000u) == 0x16800000u && !(h >> 30)) { if ((h & 0xffffu) == reg) v = w[i + 1]; i += 2; continue; }
        if (h >> 30 == 2) { i += 2 + (w[i + 1] & 0xfffffu); continue; }
        ++i;
    }
    return v;
}

/* Round 4 (lead decision 1): the 24/8 surface follows sisgl.dll. Until the first stencil use it is
 * in the 32-bit layout (0x8B08 0xF08/0xF18, the 2D fill of the 32-bit word, no 3D clear, no
 * stencil draw); the switch shifts every depth word right by two (the CPU conversion of
 * 0x69077BB4, sis315_planes_stencil_layout), then the stencil layout 0xF0B/0xF1F draws with the
 * depth already there. The zslayout captures pin the vendor side (test_sis315_vendor.py). */
static void test_zs_layout(unsigned cls)
{
    static uint8_t vram[VRAM];
    struct sis315_3d_layout l;
    struct sis315_3d_binding b;
    struct sis315_target t;
    struct sis315_model m;
    struct sis315_state st;
    struct sis315_vertex v[6];
    struct sis315_stream s = {words, 0, SIS315_3D_MAX_WORDS};
    uint32_t z32 = cls == 0x400 ? 0xf0800000u : 0xf1800000u, zs = cls == 0x400 ? 0xf0b00000u : 0xf1f00000u;
    layout_z(cls, 64, 64, 32, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_mode(&l, SIS315_Z24S8, &t);
    memset(vram, 0, sizeof vram);
    base_state(&t, &st);
    /* Before the switch. */
    CHECK(!sis315_emit_init(&s, &t));
    CHECK(!sis315_emit_fill(&s, &t, 0, 0, 0, 64, 64, 0xff000000u));
    CHECK(!sis315_emit_fill(&s, &t, 1, 0, 0, 64, 64, sis315_depth32_encode(1.0f)));
    CHECK(sis315_emit_clear3d(&s, &t, 0, 0, 64, 64, 1, 1.0f, 1, 0, 0xff, SIS315_ZS_INIT) == -EINVAL);
    st.stencil_func = 7; st.stencil_mask = 0xff; st.stencil_write = 0xff;   /* stencil draws: test_e14 */
    st.depth_test = 1; st.depth_write = 1; st.depth_func = 1;   /* LESS */
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 0, 1, 0, 0xff00ff00u)));
    CHECK((last_write(words, s.count, 0x8b08) & 0xfff00000u) == z32);
    CHECK(!sis315_emit_pad(&s));
    execute(&b, vram, words, s.count, &m);
    CHECK(inside_binding(&b, &m));
    CHECK(depthword(vram, &t, 10, 10) == sis315_depth32_encode(.5f) && depthword(vram, &t, 50, 10) == 0x02000000u);
    CHECK(px(vram, &t, 10, 10) == 0xff00ff00u && px(vram, &t, 50, 10) == 0xff000000u);
    /* The switch: the platform's CPU conversion, as the ICD's. */
    for (unsigned y = 0; y < 64; ++y)
        for (unsigned x = 0; x < 64; ++x) {
            uint8_t *p = vram + t.depth_offset + y * t.depth_pitch + x * 4u;
            uint32_t w;
            memcpy(&w, p, 4);
            w >>= 2;
            memcpy(p, &w, 4);
        }
    t.stencil_layout = 1;
    CHECK(depthword(vram, &t, 10, 10) == sis315_model_z24s8(.5f, 0) && depthword(vram, &t, 50, 10) == sis315_model_z24s8(1, 0));
    /* After: a stencil draw at window z 0.75 against the converted depth (LESS): it fails on the
     * left half (z 0.5 there), passes on the right (1.0) and replaces the stencil there. */
    s.count = 0;
    CHECK(!sis315_emit_init(&s, &t));
    st.stencil = 1; st.stencil_ref = 3; st.stencil_zpass = 2;   /* REPLACE on depth pass */
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 1, 1, .5f, 0xffff0000u)));
    CHECK((last_write(words, s.count, 0x8b08) & 0xfff00000u) == zs);
    /* Stencil off afterwards: the layout stays (sticky, the ICD's l_sten_off/s_off). */
    st.stencil = 0; st.depth_test = 0; st.depth_write = 0;
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, -.9f, -.9f, 0, 0xff0000ffu)));
    CHECK((last_write(words, s.count, 0x8b08) & 0xfff00000u) == zs);
    CHECK(sis315_emit_fill(&s, &t, 1, 0, 0, 64, 64, 0) == -EINVAL);   /* no 2D depth fill any more */
    CHECK(!sis315_emit_clear3d(&s, &t, 0, 0, 8, 8, 1, 1.0f, 1, 0, 0xff, SIS315_ZS_INIT));
    CHECK(!sis315_emit_pad(&s));
    execute(&b, vram, words, s.count, &m);
    CHECK(inside_binding(&b, &m));
    CHECK(depthword(vram, &t, 10, 10) == sis315_model_z24s8(.5f, 0) && px(vram, &t, 10, 10) == 0xff00ff00u);
    CHECK(depthword(vram, &t, 50, 10) == sis315_model_z24s8(.75f, 3) && px(vram, &t, 50, 10) == 0xffff0000u);
    CHECK(depthword(vram, &t, 4, 4) == sis315_model_z24s8(1, 0));   /* the 3D clear in the new layout */
    printf("sis315 class 0x%x: 24/8 depth layout (32-bit until the first stencil use, the ICD's conversion, "
           "stencil layout sticky) PASS\n", cls);
}

/* The clear block's own words (round 5): 0x8B04 and 0x8B0C written after 0x8B00 = 0x00500000 and
 * before the packet; *b0c = 0x1 when the block writes no 0x8B0C. *state is the last 0x8B0C before. */
static void clear_words(const uint32_t *w, unsigned n, uint32_t *state, uint32_t *b04, uint32_t *b0c)
{
    int in = 0;
    *state = *b04 = 0;
    *b0c = 0x1u;
    for (unsigned i = 0; i + 1 < n;) {
        uint32_t h = w[i];
        if (h == 0x168f0000u) { ++i; continue; }
        if ((h & 0x1ff00000u) == 0x16800000u && !(h >> 30)) {
            unsigned reg = h & 0xffffu;
            if (reg == 0x8b00 && w[i + 1] == 0x00500000u) in = 1;
            else if (reg == 0x8b0c) { if (in) *b0c = w[i + 1]; else *state = w[i + 1]; }
            else if (reg == 0x8b04 && in) *b04 = w[i + 1];
            i += 2;
            continue;
        }
        if (h >> 30 == 2) { if (in) return; i += 2 + (w[i + 1] & 0xfffffu); continue; }
        ++i;
    }
}

/* Round 5 (lead decision 2): sisgl.dll's 0x8B0C shadow (sis315_zs_validate; its call orders are
 * pinned against the vendor's captures by the Mesa test and test_sis315_vendor.py) and its 3D
 * clear words: bit 11 unless both are cleared, the GL write mask alone for stencil, 0x00FFFFFF for
 * depth, and no word of its own for both (the state block's shadow applies). The model's reading
 * (E10): with bit 11, 0x8B0C [23:0] gates depth; without it depth is written. */
static void test_zs_shadow(unsigned cls)
{
    static uint8_t vram[VRAM];
    struct sis315_3d_layout l;
    struct sis315_3d_binding b;
    struct sis315_target t;
    struct sis315_model m;
    struct sis315_state st;
    struct sis315_vertex v[6];
    struct sis315_stream s = {words, 0, SIS315_3D_MAX_WORDS};
    uint32_t state, b04, b0c, z = SIS315_ZS_INIT;
    /* The shadow: creation, a derive with stencil off, stencil on without depth writes, then a derive
     * with depth writes (the low bits stay lost), no derive (unchanged). */
    z = sis315_zs_validate(z, 1, 0x0f, 0, 0);
    CHECK(z == 0x0fffffffu);
    z = sis315_zs_validate(z, 0, 0x0f, 1, 0);
    CHECK(z == 0xff000000u);
    z = sis315_zs_validate(z, 0, 0x33, 1, 1);
    CHECK(z == 0xff000000u);
    z = sis315_zs_validate(z, 1, 0x33, 1, 1);
    CHECK(z == 0x33000000u);
    CHECK(sis315_zs_validate(SIS315_ZS_INIT, 0, 0x0f, 1, 1) == SIS315_ZS_INIT);
    layout_z(cls, 64, 64, 32, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_mode(&l, SIS315_Z24S8, &t);
    t.stencil_layout = 1;
    memset(vram, 0, sizeof vram);
    base_state(&t, &st);
    /* Words outside the vendor's set are refused. */
    CHECK(sis315_emit_clear3d(&s, &t, 0, 0, 8, 8, 1, 1.0f, 1, 0, 0xff, 0x00ff0000u) == -EINVAL);
    st.zs_tracked = 1; st.zs_word = 0x12345678u;
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 1, 1, 0, 0xffffffffu)) == -EINVAL);
    CHECK(!s.count);
    /* A fresh context's word for a state, without tracking (sis315_emit_draw callers other than the glue). */
    st.zs_tracked = 0; st.stencil = 1; st.stencil_func = 7; st.stencil_mask = 0xff; st.stencil_write = 0x0f;
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 1, 1, 0, 0xffffffffu)));
    CHECK(last_write(words, s.count, 0x8b0c) == 0xff000000u);                   /* stencil, no depth writes */
    s.count = 0; st.depth_test = 1; st.depth_write = 1; st.depth_func = 7;
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 1, 1, 0, 0xffffffffu)));
    CHECK(last_write(words, s.count, 0x8b0c) == 0x0fffffffu);
    /* The clears, under a shadow that lost its low bits (0xFF000000) with the GL write mask at 0x0F:
     * depth only, stencil only (value 0x33), both (value 0x5A). */
    s.count = 0;
    CHECK(!sis315_emit_init(&s, &t));
    CHECK(!sis315_emit_clear3d(&s, &t, 0, 0, 64, 64, 1, 0.25f, 0, 0, 0x0f, 0xff000000u));
    clear_words(words, s.count, &state, &b04, &b0c);
    CHECK(state == 0xff000000u && (b04 & 0x800u) && b0c == 0x00ffffffu);
    CHECK(!sis315_emit_pad(&s));
    execute(&b, vram, words, s.count, &m);
    CHECK(depthword(vram, &t, 5, 5) == sis315_model_z24s8(0.25f, 0));
    s.count = 0;
    CHECK(!sis315_emit_init(&s, &t));
    CHECK(!sis315_emit_clear3d(&s, &t, 0, 0, 64, 64, 0, 0, 1, 0x33, 0x0f, 0xff000000u));
    clear_words(words, s.count, &state, &b04, &b0c);
    CHECK(state == 0xff000000u && (b04 & 0x800u) && b0c == 0x0f000000u);
    CHECK(!sis315_emit_pad(&s));
    execute(&b, vram, words, s.count, &m);
    CHECK(depthword(vram, &t, 5, 5) == sis315_model_z24s8(0.25f, 0x03));       /* depth kept, mask 0x0F */
    s.count = 0;
    CHECK(!sis315_emit_init(&s, &t));
    CHECK(!sis315_emit_clear3d(&s, &t, 0, 0, 64, 64, 1, 0.5f, 1, 0x5a, 0x0f, 0xff000000u));
    clear_words(words, s.count, &state, &b04, &b0c);
    CHECK(state == 0xff000000u && !(b04 & 0x800u) && b0c == 0x1u);
    CHECK(!sis315_emit_pad(&s));
    execute(&b, vram, words, s.count, &m);
    CHECK(inside_binding(&b, &m));
    /* The model's reading of the vendor's combined clear: depth written (bit 11 clear), stencil under
     * the shadow's top byte (0xFF), not the GL mask. */
    CHECK(depthword(vram, &t, 5, 5) == sis315_model_z24s8(0.5f, 0x5a));
    printf("sis315 class 0x%x: 0x8B0C shadow and the 3D clear words (round 5) PASS\n", cls);
}

/* ---- diagnostic: the vendor ICD's own streams (not a gate) ------------------------------
 * The captures are regenerated from the owner's driver pack by tests/host/test_sis315_vendor.py
 * into the ignored build/sis315-vendor/run (records: tag, count, words; tags MARK, DISPATCH, CMDS).
 * The harness's VM base is 0x30000000, its back buffer 0x1000000 (pitch 1024, 256x256), its depth
 * buffer 0x1040000 and its textures from 0x1080000. Two diagnostics:
 *  1. grammar coverage: every mark's command records through the CiukiOS verifier, with a binding
 *     that names those surfaces at their engine addresses (VM base included);
 *  2. pixels: for marks whose GL state the CiukiOS encoder expresses, the vendor records and the
 *     CiukiOS stream for the same state, each after the vendor's own initialisation and clear,
 *     rendered by the model and compared. */

#define TAG_MARK 0x4d41524bu
#define TAG_CMDS 0x434d4453u
#define VENDOR_VM 0x30000000u
#define VENDOR_VRAM (64u << 20)

/* rec: where each command record (one submission of the ICD) starts, for the marks larger than one
 * copied stream (round 9: the largest packets). */
#define CAPTURE_RECORDS 4096u
struct capture { uint32_t *w; unsigned n; struct { char name[24]; unsigned first, end; } mark[256]; unsigned marks;
                 unsigned rec[CAPTURE_RECORDS], recs; };

static int load(const char *path, struct capture *c)
{
    FILE *f = fopen(path, "rb");
    uint32_t hdr[2];
    unsigned cap = 1u << 20;
    memset(c, 0, sizeof *c);
    if (!f) return 0;
    c->w = malloc(cap * 4u);
    while (c->w && fread(hdr, 4, 2, f) == 2 && hdr[1] < (1u << 22)) {
        uint32_t *data = malloc((hdr[1] ? hdr[1] : 1) * 4u);
        if (!data || fread(data, 4, hdr[1], f) != hdr[1]) { free(data); break; }
        if (hdr[0] == TAG_MARK && c->marks < 256) {
            if (c->marks) c->mark[c->marks - 1].end = c->n;
            memset(c->mark[c->marks].name, 0, sizeof c->mark[0].name);
            memcpy(c->mark[c->marks].name, data, hdr[1] * 4u < 23u ? hdr[1] * 4u : 23u);
            c->mark[c->marks].first = c->n;
            c->marks++;
        } else if (hdr[0] == TAG_CMDS && hdr[1] <= cap - c->n) {
            if (c->recs < CAPTURE_RECORDS) c->rec[c->recs++] = c->n;
            memcpy(c->w + c->n, data, hdr[1] * 4u);
            c->n += hdr[1];
        }
        free(data);
    }
    fclose(f);
    if (c->marks) c->mark[c->marks - 1].end = c->n;
    return c->w && c->marks;
}
static int find_mark(const struct capture *c, const char *name)
{
    for (unsigned i = 0; i < c->marks; ++i)
        if (!strcmp(c->mark[i].name, name)) return (int)i;
    return -1;
}

static void coverage(const char *dir, const char *file, unsigned cls, unsigned zbpp, unsigned *lines)
{
    static struct capture c;
    char path[600];
    struct sis315_3d_binding b = {0};
    unsigned accepted = 0, refused = 0;
    char first[3][64] = {"", "", ""};
    unsigned shown = 0;
    snprintf(path, sizeof path, "%s/%s", dir, file);
    if (!load(path, &c)) { free(c.w); return; }
    b.chip_class = cls; b.width = 256; b.height = 256; b.vram_bytes = VENDOR_VM + VENDOR_VRAM;
    b.colour[0] = b.colour[1] = (struct sis315_3d_surface){VENDOR_VM + 0x1000000u, 1024, 32};
    b.depth = (struct sis315_3d_surface){VENDOR_VM + 0x1040000u, 1024u, zbpp}; /* the harness pitch */
    b.texture_offset = VENDOR_VM + 0x1080000u;
    b.texture_bytes = 0x1000000u;
    CHECK(sis315_3d_binding_valid(&b));
    for (unsigned i = 0; i < c.marks; ++i) {
        unsigned at = 0, n = c.mark[i].end - c.mark[i].first;
        if (!n) continue;
        if (n > SIS315_3D_MAX_WORDS) {
            /* each submission on its own, as the ICD hands them to its display driver */
            int ok = c.recs < CAPTURE_RECORDS;
            unsigned start = c.mark[i].first;
            for (unsigned r = 0; r < c.recs && ok; ++r) {
                unsigned end = r + 1 < c.recs ? c.rec[r + 1] : c.n;
                if (c.rec[r] < c.mark[i].first || c.rec[r] >= c.mark[i].end) continue;
                if (end > c.mark[i].end) end = c.mark[i].end;
                if (sis315_3d_verify_at(&b, c.w + c.rec[r], end - c.rec[r], &at)) { start = c.rec[r]; ok = 0; }
            }
            if (ok) { ++accepted; continue; }
            ++refused;
            if (shown < 3)
                snprintf(first[shown++], sizeof first[0], "%s@%08x=%08x", c.mark[i].name, c.w[start + at],
                         start + at + 1 < c.n ? c.w[start + at + 1] : 0);
            continue;
        }
        if (!sis315_3d_verify_at(&b, c.w + c.mark[i].first, n, &at)) { ++accepted; continue; }
        ++refused;
        if (shown < 3) {
            const uint32_t *w = c.w + c.mark[i].first;
            snprintf(first[shown++], sizeof first[0], "%s@%08x=%08x", c.mark[i].name, w[at], at + 1 < n ? w[at + 1] : 0);
        }
    }
    if (*lines < 96) {
        printf("sis315 vendor coverage %-22s class 0x%x: marks with commands %u, verifier accepts %u, refuses %u%s%s %s %s "
               "(diagnostic)\n", file, cls, accepted + refused, accepted, refused, refused ? "; first: " : "",
               first[0], first[1], first[2]);
        ++*lines;
    }
    free(c.w);
}

/* CiukiOS state for a harness mark the encoder expresses: 0 when not modelled. */
static int ciuki_mark(const char *scene, const char *mark, struct sis315_target *t, struct sis315_state *st,
                      struct sis315_vertex *v, unsigned *count)
{
    static const float tz[3] = {0, 0, 0};
    float p[16], mv[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float z = 0;
    base_state(t, st);
    if (!strcmp(scene, "tri") && !strcmp(mark, "tri")) {
    } else if (!strcmp(scene, "cull")) {
        st->cull = 1;
        if (!strcmp(mark, "c_back")) st->cull_ccw = 0;
        else if (!strcmp(mark, "c_front")) st->cull_ccw = 1;
        else if (!strcmp(mark, "c_cw_back")) st->cull_ccw = 1;
        else if (!strcmp(mark, "c_cw_front")) st->cull_ccw = 0;
        else return 0;
    } else if (!strcmp(scene, "fog2") || !strcmp(scene, "mv")) {
        frustum(p, -1, 1, -1, 1, 1, 10);
        z = -3;
        st->fog = !strcmp(scene, "fog2");
        st->fog_colour = 0x4080bfu;
        if (!strcmp(mark, "f_linear")) { st->fog_start = 2; st->fog_end = 6; }
        else if (!strcmp(mark, "f_linear2")) { st->fog_start = 1; st->fog_end = 9; }
        else if (!strcmp(mark, "f_exp")) { st->fog_mode = SIS315_FOG_EXP; st->fog_density = .25f; }
        else if (!strcmp(mark, "f_exp_d")) { st->fog_mode = SIS315_FOG_EXP; st->fog_density = .5f; }
        else if (!strcmp(mark, "f_exp2")) { st->fog_mode = SIS315_FOG_EXP2; st->fog_density = .25f; }
        else if (!strcmp(mark, "f_mv") || !strcmp(mark, "mv_translate")) {
            st->fog_start = 2; st->fog_end = 6; z = 0;
            mv[12] = .25f; mv[13] = .5f; mv[14] = -3;
        } else return 0;
        mat_mul(st->matrix, p, mv);
        memcpy(st->modelview, mv, sizeof mv);
    } else {
        return 0;
    }
    (void)tz;
    if (!strcmp(scene, "tri") || !strcmp(scene, "cull")) {
        v[0] = V(-.5f, -.5f, 0, 0xffff0000u, 0, 0, 0, 0); v[1] = V(.5f, -.5f, 0, 0xff00ff00u, 0, 0, 0, 0);
        v[2] = V(0, .5f, 0, 0xff0000ffu, 0, 0, 0, 0);
    } else {
        v[0] = V(-1, -1, z, 0xffff0000u, 0, 0, 0, 0); v[1] = V(1, -1, z, 0xff00ff00u, 0, 0, 0, 0);
        v[2] = V(0, 1, z, 0xff0000ffu, 0, 0, 0, 0);
    }
    *count = 3;
    return 1;
}

static void pixels(const char *dir, const char *scene, unsigned cls, unsigned *lines)
{
    static struct capture c;
    static uint32_t mine[1u << 15];
    char path[600];
    int clear;
    uint8_t *va = calloc(1, VENDOR_VRAM), *vb = calloc(1, VENDOR_VRAM);
    snprintf(path, sizeof path, "%s/cap.%s.%u", dir, scene, cls == 0x400 ? 7u : 16u);
    if (!va || !vb || !load(path, &c) || (clear = find_mark(&c, "clear")) < 0) { free(va); free(vb); free(c.w); return; }
    for (unsigned i = (unsigned)clear + 1; i < c.marks; ++i) {
        struct sis315_target t = {.chip_class = cls, .width = 256, .height = 256, .colour_bpp = 32,
                                  .colour_offset = 0x1000000, .colour_pitch = 1024, .depth_bpp = 16,
                                  .depth_mode = SIS315_Z16, .depth_offset = 0x1040000, .depth_pitch = 512,
                                  .vram_bytes = VENDOR_VRAM};
        struct sis315_state st;
        struct sis315_vertex v[3];
        struct sis315_stream s = {mine, 0, 1u << 15};
        struct sis315_model ma, mb;
        unsigned count = 0, prefix = c.mark[clear].end;
        unsigned long same = 0, close = 0, differ = 0;
        if (!ciuki_mark(scene, c.mark[i].name, &t, &st, v, &count)) continue;
        memset(va, 0, VENDOR_VRAM);
        memset(vb, 0, VENDOR_VRAM);
        sis315_model_init(&ma, va, VENDOR_VRAM, VENDOR_VM, cls);
        sis315_model_run(&ma, c.w, prefix);
        sis315_model_run(&ma, c.w + c.mark[i].first, c.mark[i].end - c.mark[i].first);
        sis315_model_init(&mb, vb, VENDOR_VRAM, VENDOR_VM, cls);
        sis315_model_run(&mb, c.w, prefix);
        CHECK(!sis315_emit_init(&s, &t) && !sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, count));
        mb.vm_base = 0; /* CiukiOS addresses are video-memory offsets (VM base 0) */
        sis315_model_run(&mb, mine, s.count);
        for (unsigned y = 0; y < 256; ++y)
            for (unsigned x = 0; x < 256; ++x) {
                uint32_t a = read32(va, 0x1000000 + y * 1024 + x * 4), bb = read32(vb, 0x1000000 + y * 1024 + x * 4);
                if (a == bb) ++same; else if (near8(a, bb, 2)) ++close; else ++differ;
            }
        if (*lines < 24) {
            printf("sis315 vendor pixels %-6s %-12s class 0x%x: vendor %u words (model: %s), CiukiOS %u words (model: %s); "
                   "identical %lu, within 2/255 %lu, different %lu (diagnostic)\n", scene, c.mark[i].name, cls,
                   c.mark[i].end - c.mark[i].first, ma.error ? ma.error : "ok", s.count, mb.error ? mb.error : "ok",
                   same, close, differ);
            ++*lines;
        }
    }
    free(va);
    free(vb);
    free(c.w);
}

static void diagnostic(const char *dir)
{
    static const char *scenes[] = {"tri", "cull", "fog2", "mv"};
    unsigned lines = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d) { printf("sis315 vendor diagnostic: %s not available, skipped\n", dir); return; }
    while ((e = readdir(d))) {
        const char *n = e->d_name;
        unsigned cls, zbpp;
        if (strncmp(n, "cap.", 4)) continue;
        cls = strstr(n, ".16") ? 0x800 : strstr(n, ".7") ? 0x400 : 0;
        if (!cls) continue;
        zbpp = strstr(n, ".pf6") || strstr(n, ".pf10") ? 32 : 16;
        coverage(dir, n, cls, zbpp, &lines);
    }
    closedir(d);
    lines = 0; /* round 6: the pixel comparisons have their own budget (coverage 96 lines, pixels 24) */
    for (unsigned k = 0; k < sizeof scenes / sizeof scenes[0]; ++k) {
        pixels(dir, scenes[k], 0x400, &lines);
        pixels(dir, scenes[k], 0x800, &lines);
    }
}

/* Round 6 (lead decision 1): the stencil draw sisgl.dll sends in the 32-bit layout when the first
 * stencil use happened in GL_SELECT [C:zsel/q_sdraw, zpop/r_pop]. The encoder emits it, the verifier
 * admits it on the 32-bit depth surface (either layout) and nowhere else, and the model draws it
 * with its E14 reading (stencil in bits 31:24 over the 26-bit depth field, depth written first). */
static void test_e14(unsigned cls)
{
    static uint8_t vram[VRAM];
    struct sis315_3d_layout l;
    struct sis315_3d_binding b;
    struct sis315_target t;
    struct sis315_model m;
    struct sis315_state st;
    struct sis315_vertex v[6];
    struct sis315_stream s = {words, 0, SIS315_3D_MAX_WORDS};
    uint32_t z32 = cls == 0x400 ? 0xf0800000u : 0xf1800000u, e, enable_at = 0;
    layout_z(cls, 64, 64, 32, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_mode(&l, SIS315_Z24S8, &t);
    memset(vram, 0, sizeof vram);
    base_state(&t, &st);
    CHECK(!sis315_emit_init(&s, &t));
    CHECK(!sis315_emit_fill(&s, &t, 0, 0, 0, 64, 64, 0xff000000u));
    CHECK(!sis315_emit_fill(&s, &t, 1, 0, 0, 64, 64, sis315_depth32_encode(.75f)));
    /* The vendor's q_sdraw state: depth test (LESS here) and writes, stencil ALWAYS, REPLACE 3. */
    st.depth_test = 1; st.depth_write = 1; st.depth_func = 1;
    st.stencil = 1; st.stencil_func = 7; st.stencil_ref = 3; st.stencil_mask = 0xff; st.stencil_write = 0xff;
    st.stencil_zpass = 2;
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 0, 1, 0, 0xff00ff00u)));
    CHECK((last_write(words, s.count, 0x8b08) & 0xfff00000u) == z32);
    e = last_write(words, s.count, 0x8b00);
    CHECK(e & 0x400000u);
    CHECK(!sis315_emit_pad(&s));
    execute(&b, vram, words, s.count, &m);
    CHECK(inside_binding(&b, &m));
    CHECK(depthword(vram, &t, 10, 10) == (3u << 24 | (sis315_depth32_encode(.5f) & 0x00ffffffu)));
    CHECK(depthword(vram, &t, 50, 10) == sis315_depth32_encode(.75f));   /* outside the quad */
    CHECK(px(vram, &t, 10, 10) == 0xff00ff00u);
    /* The same words against a 16-bit depth binding are refused (stencil needs the 32-bit word). */
    {
        struct sis315_3d_layout l16;
        struct sis315_3d_binding b16;
        struct sis315_target t16;
        struct sis315_state s16;
        layout_z(cls, 64, 64, 32, 16, &l16);
        sis315_3d_binding_of(&l16, &b16);
        target_mode(&l16, SIS315_Z16, &t16);
        base_state(&t16, &s16);
        s16.depth_test = 1; s16.depth_write = 1; s16.depth_func = 1;
        s.count = 0;
        CHECK(!sis315_emit_init(&s, &t16));
        CHECK(!sis315_emit_draw(&s, &t16, &s16, SIS315_TRIANGLES, v, quad(v, -1, -1, 0, 1, 0, 0xff00ff00u)));
        CHECK(!sis315_emit_pad(&s));
        CHECK(!sis315_3d_verify(&b16, words, s.count));
        /* The enable word in force at the draw packet. */
        for (unsigned i = 0; i + 1 < s.count && (words[i] & 0xffff0000u) != 0xb68a0000u; ++i)
            if (words[i] == (0x36800000u | 0x8b00u) && (words[i + 1] & 0x00180000u)) enable_at = i + 1;
        CHECK(enable_at);
        words[enable_at] |= 0x400000u;
        CHECK(sis315_3d_verify(&b16, words, s.count) == -EINVAL);
    }
    printf("sis315 class 0x%x: E14 stencil draw in the 32-bit layout admitted on the 32-bit depth surface only PASS\n",
           cls);
}

/* ---- round 7: the hardware glBitmap (spec 7.3) and the clear's one-past clip (spec 7.2) ---- */

/* The bitmap of the vendor's zbm/bm_basic: 4x2, rows 1010 and 0101 (most significant bit first),
 * at raster position (8.25, 8.25), window depth 0.5, w 1, white, in a 256x256 window. */
static const uint8_t bm_bits[2] = {0xa0, 0x50};
static unsigned emit_bitmap_scene(const struct sis315_target *t, const struct sis315_state *st, unsigned offset,
                                  uint32_t argb, uint32_t *buf, unsigned cap)
{
    struct sis315_stream s = {buf, 0, cap};
    struct sis315_bitmap bm = {offset, 4, 2, 8.25f, 8.25f, 0.5f, 1.0f, argb};
    CHECK(!sis315_emit_init(&s, t));
    CHECK(!sis315_emit_fill(&s, t, 0, 0, 0, t->width, t->height, 0xff202020u));
    CHECK(!sis315_emit_bitmap(&s, t, st, &bm));
    CHECK(!sis315_emit_pad(&s));
    return s.count;
}
static void put_bitmap(uint8_t *vram, unsigned offset)
{
    uint16_t row[8];
    for (unsigned y = 0; y < 2; ++y) {
        sis315_bitmap_row(&bm_bits[y], 1, 8, row);
        memcpy(vram + offset + y * sis315_bitmap_pitch(8), row, sizeof row);
    }
}
static unsigned find_word(const uint32_t *w, unsigned n, uint32_t header, uint32_t value)
{
    for (unsigned i = 0; i + 1 < n; ++i)
        if (w[i] == header && (value == 0xdeadbeefu || w[i + 1] == value)) return i;
    return n;
}

static void test_round7(unsigned cls)
{
    static uint8_t vram[VRAM];
    struct sis315_3d_layout l;
    struct sis315_3d_binding b;
    struct sis315_target t;
    struct sis315_state st;
    struct sis315_model m;
    unsigned n, at, c325 = cls == 0x400;
    /* The vendor's bitmap block and vertices for zbm/bm_basic [C], from 0x8B00 to the packet, and
     * the end and restore words after it (state without texture). */
    const uint32_t block[] = {
        0x36808b00u, c325 ? 0x000014a0u : 0x20211484u, 0x36808b04u, c325 ? 0x12592140u : 0x16802040u,
        0x36808b20u, 0x0c330100u, 0x36808b28u, 0, 0x36808a84u, c325 ? 0x04000000u : 0x84060000u,
        0x36808ba0u, c325 ? 0x62030004u : 0x62030001u, 0x36808ba4u, 0, 0x36808ba8u, c325 ? 0x00008002u : 0x01008002u,
        0x36808aacu, 0x7fu, 0x36808ab0u, 0x09863210u, 0x36808ae8u, c325 ? 0x300000a8u : 0x30000428u,
        0x36808adcu, 0, 0x36808ae0u, 0x00700000u, 0x36808bb4u, 0, 0x36808bb8u, 0, 0x36808be8u, 0x08010000u,
        0x36808bacu, 0x80808080u, 0x36808bb0u, 0, 0xb68a0000u, 0x6210002au,
        0x40f80000u, 0x43773fe0u, 0x3f000000u, 0x3f800000u, 0xffffffffu, 0, 0,
        0x40f80000u, 0x43753fe0u, 0x3f000000u, 0x3f800000u, 0xffffffffu, 0, 0x3f800000u,
        0x413c0000u, 0x43753fe0u, 0x3f000000u, 0x3f800000u, 0xffffffffu, 0x3f000000u, 0x3f800000u,
        0x40f80000u, 0x43773fe0u, 0x3f000000u, 0x3f800000u, 0xffffffffu, 0, 0,
        0x413c0000u, 0x43753fe0u, 0x3f000000u, 0x3f800000u, 0xffffffffu, 0x3f000000u, 0x3f800000u,
        0x413c0000u, 0x43773fe0u, 0x3f000000u, 0x3f800000u, 0xffffffffu, 0x3f000000u, 0,
    };
    const uint32_t tail325[] = {
        0x36808d60u, 2, 0x36808d60u, 2, 0x36808d60u, 2, 0x36808d60u, 2, 0x36808b04u, 0x0279a140u, 0x36808b04u, 0x02592140u,
        0x36808b00u, 0x402000e0u, 0x36808b00u, 0x402000e0u, 0x36808b00u, 0x402000e0u, 0x36808b00u, 0x402000e0u,
        0x36808b00u, 0x402000e0u, 0x36808b00u, 0x402000e0u, 0x36808b00u, 0x402000e0u, 0x36808b00u, 0x402000e0u,
        0x36808b00u, 0x000000a0u, 0x36808b00u, 0x000000a0u, 0x36808b04u, 0x02592140u, 0x36808a84u, 0x04000000u,
        0x36808ba0u, 0xffffffffu, 0x36808ba4u, 0xffffffffu, 0x36808ba8u, 0xffffffffu, 0x36808bb4u, 0xffffffffu,
    };
    const uint32_t tail330[] = {
        0x36808d60u, 3, 0x36808b04u, 0x06802040u, 0x36808b00u, 0x202100c4u, 0x36808b00u, 0x202100c4u,
        0x36808b00u, 0x202100c4u, 0x36808b00u, 0x202100c4u, 0x36808b00u, 0x20210084u, 0x36808b00u, 0x20210084u,
        0x36808b04u, 0x06802040u, 0x36808a84u, 0x84060000u,
        0x36808ba0u, 0xffffffffu, 0x36808ba4u, 0xffffffffu, 0x36808ba8u, 0xffffffffu, 0x36808bb4u, 0xffffffffu,
    };
    const uint32_t *tail = c325 ? tail325 : tail330;
    unsigned tail_n = c325 ? sizeof tail325 / 4u : sizeof tail330 / 4u;
    uint32_t expect[sizeof block / 4u];

    /* 1. The encoder emits the vendor's bitmap block, vertices, end and restore words. */
    layout_z(cls, 256, 256, 32, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_mode(&l, SIS315_Z32, &t);
    base_state(&t, &st);
    memset(vram, 0, sizeof vram);
    put_bitmap(vram, l.texture);
    n = emit_bitmap_scene(&t, &st, l.texture, sis315_raster_colour((const float[4]){1, 1, 1, 1}), words,
                          SIS315_3D_MAX_WORDS);
    memcpy(expect, block, sizeof block);
    expect[7] = t.colour_offset >> 1;
    expect[29] = l.texture;
    at = find_word(words, n, 0x36808b00u, expect[1]);
    CHECK(at < n && n - at >= sizeof block / 4u + tail_n);
    for (unsigned i = 0; i < sizeof block / 4u; ++i)
        if (words[at + i] != expect[i]) fprintf(stderr, "word %u: %08x, expected %08x\n", i, words[at + i], expect[i]);
    CHECK(!memcmp(words + at, expect, sizeof block));
    CHECK(!memcmp(words + at + sizeof block / 4u, tail, tail_n * 4u));
    /* The raster colour rule: v * 255 in single precision, nearest, ties to even, 0.5 -> 0x7F [C:zbm]. */
    CHECK(sis315_raster_colour((const float[4]){1, 0.5f, 0.25f, 0.75f}) == 0xbfff7f40u);
    for (unsigned k = 0; k <= 1020; ++k) {
        float v = (float)k / 1020.0f, x = v * 255.0f;
        double f = floor((double)x), d = (double)x - f;
        unsigned q = x == 127.5f ? 127u : (unsigned)(d > 0.5 || (d == 0.5 && fmod(f, 2.0) != 0) ? f + 1 : f);
        CHECK(sis315_raster_colour((const float[4]){v, v, v, v}) == q * 0x01010101u);
    }
    CHECK(sis315_raster_colour((const float[4]){6.0f / 1020.0f, 2.0f / 1020.0f, 10.0f / 1020.0f, 1}) == 0xff020002u);
    CHECK(sis315_bitmap_extent(1, 1) == 8 && sis315_bitmap_extent(13, 1) == 16 && sis315_bitmap_extent(1100, 1) == 2048 &&
          sis315_bitmap_extent(5, 0) == 8 && sis315_bitmap_extent(1, 0) == 1 && sis315_bitmap_extent(200, 0) == 256);

    /* 2. The verifier admits it; the model draws the set bits only, in the raster colour. */
    execute(&b, vram, words, n, &m);
    CHECK(inside_binding(&b, &m) && m.violations == 0);
    for (unsigned gy = 0; gy < 2; ++gy)
        for (unsigned gx = 0; gx < 6; ++gx) {
            int set = gx < 4 && (bm_bits[gy] & (0x80u >> gx));
            CHECK(px(vram, &t, 8 + gx, 255 - (8 + gy)) == (set ? 0xffffffffu : 0xff202020u));
        }
    CHECK(px(vram, &t, 8, 255 - 10) == 0xff202020u && px(vram, &t, 7, 255 - 8) == 0xff202020u);

    /* 3. Refusals: each piece of the bitmap block only with the others, its texture in the heap. */
    {
        static uint32_t copy[SIS315_3D_MAX_WORDS];
        unsigned i;
        memcpy(copy, words, n * 4u);
        copy[at + 3] &= ~0x10000000u;                       /* 0x8B04 without bit 28 */
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        memcpy(copy, words, n * 4u);
        copy[at + 1] |= 0x800u;                             /* culling on the bitmap quad */
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        memcpy(copy, words, n * 4u);
        copy[at + 1] |= 0x2000u;                            /* unit 1 enabled, never programmed */
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        memcpy(copy, words, n * 4u);
        copy[at + 29] = l.depth;                            /* texels outside the texture heap */
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        memcpy(copy, words, n * 4u);
        copy[at + 29] = l.texture + l.texture_bytes - 16u;  /* the 8x2 texture ends past the heap */
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        memcpy(copy, words, n * 4u);
        copy[at + 33] = 0x80808081u;                        /* 0x8BAC: one value */
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        memcpy(copy, words, n * 4u);
        copy[at + 23] = 0x48u;                              /* the clear's 0x8ADC with seven-word vertices */
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        memcpy(copy, words, n * 4u);
        copy[at + 21] = c325 ? 0x41b06088u : 0x41b02008u;   /* the bitmap words on a triangle list */
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        /* The bitmap texture on an ordinary textured draw: the bitmap enable replaced by unit 0's,
         * bit 28 off, the six-word layout. */
        memcpy(copy, words, n * 4u);
        copy[at + 1] = (copy[at + 1] & ~0x3600u) | 0x1600u;
        copy[at + 3] &= ~0x10000000u;
        CHECK(sis315_3d_verify(&b, copy, n) == -EINVAL);
        /* After the invalidation a textured draw must program unit 0 again. */
        i = n;
        {
            const uint32_t draw[] = {
                0x36808b00u, c325 ? 0x000016a0u : 0x20211684u, 0x36808b04u, (c325 ? 0x02592140u : 0x06802040u) | 0x20000u,
                0x36808ae8u, c325 ? 0x41b06088u : 0x41b02008u, 0x36808ae0u, 0x00600000u, 0x36808aacu, 0x3fu,
                0x36808ab0u, 0x00986210u, 0xb68a0000u, 0x62100012u,
                0, 0, 0, 0xffffffffu, 0, 0, 0x3f800000u, 0, 0, 0xffffffffu, 0, 0, 0, 0x3f800000u, 0, 0xffffffffu, 0, 0};
            memcpy(copy, words, n * 4u);
            memcpy(copy + i, draw, sizeof draw);
            CHECK(sis315_3d_verify(&b, copy, n + sizeof draw / 4u) == -EINVAL);
        }
    }

    /* Culling stays off for the quad (the draw's words keep it), and format 0x62 is the quad's only:
     * an ordinary textured draw whose unit 0 says 0x62 is refused. */
    {
        struct sis315_state cs = st;
        struct sis315_stream s = {words, 0, SIS315_3D_MAX_WORDS};
        struct sis315_bitmap bm = {l.texture, 4, 2, 8.25f, 8.25f, 0.5f, 1.0f, 0xffffffffu};
        struct sis315_vertex v[6];
        unsigned f;
        cs.cull = 1;
        cs.cull_ccw = 1;
        CHECK(!sis315_emit_init(&s, &t) && !sis315_emit_bitmap(&s, &t, &cs, &bm) && !sis315_emit_pad(&s));
        CHECK(!sis315_3d_verify(&b, words, s.count));
        f = find_word(words, s.count, 0x36808b04u, 0xdeadbeefu);
        for (unsigned i = f; i + 1 < s.count; i += 2)
            if (words[i] == 0x36808aacu && words[i + 1] == 0x7fu) break;
            else if (words[i] == 0x36808b00u) CHECK(((words[i + 1] & 0x1400u) == 0x1400u) == !(words[i + 1] & 0x800u) ||
                                                     !(words[i + 1] & 0x1400u));
        cs = st;
        cs.textures = 1;
        cs.tex[0] = tex_simple(l.texture + 4096u, 16, 16, SIS315_TEX_ARGB4444, SIS315_C_MODULATE, SIS315_A_MODULATE);
        s.count = 0;
        CHECK(!sis315_emit_init(&s, &t));
        CHECK(!sis315_emit_draw(&s, &t, &cs, SIS315_TRIANGLES, v, quad(v, -1, -1, 1, 1, 0, 0xff00ff00u)));
        CHECK(!sis315_emit_pad(&s) && !sis315_3d_verify(&b, words, s.count));
        f = find_word(words, s.count, 0x36808ba0u, c325 ? 0x63030004u : 0x63030001u);
        CHECK(f < s.count);
        words[f + 1] = c325 ? 0x62030004u : 0x62030001u;
        CHECK(sis315_3d_verify(&b, words, s.count) == -EINVAL);
    }

    /* 4. The textured state: unit 0 is restored as the state block programmed it. */
    {
        struct sis315_state ts = st;
        unsigned tex = l.texture + 4096u, r0;
        put_texture(vram, tex, 16, 16);
        ts.textures = 1;
        ts.tex[0] = tex_simple(tex, 16, 16, SIS315_TEX_ARGB8888, SIS315_C_MODULATE, SIS315_A_MODULATE);
        ts.tex[0].fresh = 1;
        ts.colour_mask = 0xffffffffu;
        n = emit_bitmap_scene(&t, &ts, l.texture, 0xff00ff00u, words, SIS315_3D_MAX_WORDS);
        r0 = find_word(words, n, 0xb68a0000u, 0x6210002au);
        CHECK(r0 < n);
        r0 = find_word(words + r0, n - r0, 0x36808ba0u, 0xdeadbeefu) + r0;
        CHECK(r0 + 12 <= n && words[r0 + 1] == (c325 ? 0x73030004u : 0x73030001u));
        CHECK(words[r0 + 6] == 0x36808bb4u && words[r0 + 7] == 0xffffffffu && words[r0 + 8] == 0x36808bb8u &&
              words[r0 + 9] == tex && words[r0 + 10] == 0x36808be8u && words[r0 + 11] == 0x0c010000u);
        execute(&b, vram, words, n, &m);
        CHECK(inside_binding(&b, &m) && px(vram, &t, 8, 255 - 8) == 0xff00ff00u && px(vram, &t, 9, 255 - 8) == 0xff202020u);
        sweep(&b, vram, words, n, cls, "round 7 textured bitmap");
    }

    /* 5. The 3D clear's clip one past the drawable [C:zclip]: admitted on the clear quad when the
     * bytes after the depth surface are the texture heap; refused otherwise and on a triangle. */
    {
        struct sis315_stream s = {words, 0, SIS315_3D_MAX_WORDS};
        struct sis315_3d_binding gap;
        struct sis315_vertex v[6];
        layout_z(cls, 64, 64, 32, 32, &l);
        sis315_3d_binding_of(&l, &b);
        target_mode(&l, SIS315_Z24S8, &t);
        t.stencil_layout = 1;
        memset(vram, 0, sizeof vram);
        CHECK(!sis315_emit_init(&s, &t));
        CHECK(!sis315_emit_clear3d(&s, &t, 0, 0, 64, 64, 1, 0.5f, 1, 0x5a, 0xff, SIS315_ZS_INIT));
        CHECK(last_write(words, s.count, 0x8b64) == 64u && last_write(words, s.count, 0x8b68) == 64u);
        CHECK(!sis315_emit_clear3d(&s, &t, 10, 20, 30, 40, 1, 0.25f, 0, 0, 0xff, SIS315_ZS_INIT));
        CHECK(last_write(words, s.count, 0x8b64) == (20u << 13 | 60u) && last_write(words, s.count, 0x8b68) == (10u << 13 | 40u));
        CHECK(!sis315_emit_pad(&s));
        n = s.count;
        execute(&b, vram, words, n, &m);
        CHECK(m.violations == 0 && m.highest < (unsigned long)l.depth + 64u * l.depth_pitch);
        CHECK(depthword(vram, &t, 63, 63) == sis315_model_z24s8(0.5f, 0x5a));
        CHECK(depthword(vram, &t, 10, 20) == sis315_model_z24s8(0.25f, 0x5a) &&
              depthword(vram, &t, 39, 59) == sis315_model_z24s8(0.25f, 0x5a) &&
              depthword(vram, &t, 40, 59) == sis315_model_z24s8(0.5f, 0x5a) &&
              depthword(vram, &t, 39, 60) == sis315_model_z24s8(0.5f, 0x5a));
        gap = b;
        gap.texture_offset += 4096u;
        gap.texture_bytes -= 4096u;
        CHECK(sis315_3d_binding_valid(&gap) && sis315_3d_verify(&gap, words, n) == -EINVAL);
        sweep(&b, vram, words, n, cls, "round 7 one-past clear");
        /* A triangle with the same clip maximum is refused. */
        s.count = 0;
        base_state(&t, &st);
        CHECK(!sis315_emit_init(&s, &t));
        CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, quad(v, -1, -1, 1, 1, 0, 0xff00ff00u)));
        CHECK(!sis315_emit_pad(&s));
        CHECK(!sis315_3d_verify(&b, words, s.count));
        at = find_word(words, s.count, 0x36808b64u, 63u);
        CHECK(at < s.count);
        words[at + 1] = 64u;
        CHECK(sis315_3d_verify(&b, words, s.count) == -EINVAL);
    }
    /* 6. Mutation sweep over the untextured bitmap stream. */
    layout_z(cls, 256, 256, 32, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_mode(&l, SIS315_Z32, &t);
    base_state(&t, &st);
    memset(vram, 0, sizeof vram);
    put_bitmap(vram, l.texture);
    n = emit_bitmap_scene(&t, &st, l.texture, 0xffffffffu, words, SIS315_3D_MAX_WORDS);
    sweep(&b, vram, words, n, cls, "round 7 bitmap");
    printf("sis315 class 0x%x: round 7 hardware glBitmap (vendor words, verifier, model) and the clear's one-past clip PASS\n",
           cls);
}

/* Round 8 (spec 7.4): the vertex colour packer of sisgl.dll at the 0.25/0.5/0.75 boundaries, every
 * value pinned by the zvc captures (test_sis315_vendor.py test_vertex_colours, both classes): the
 * single-float bit pattern and the A8R8G8B8 word with the value in every channel. */
static void test_round8(void)
{
    static const uint32_t table[][2] = {
        {0x3e800000u, 0x3f404040u}, {0x3e7fffffu, 0x3f404040u}, {0x3e800001u, 0x3f404040u}, {0x3e7ffff8u, 0x3f3f3f3fu},
        {0x3e7ffffcu, 0x3f404040u}, {0x3e800010u, 0x3f404040u}, {0x3e800020u, 0x40404040u},
        {0x3f000000u, 0x7f808080u}, {0x3effffffu, 0x7f808080u}, {0x3f000001u, 0x7f808080u}, {0x3efffffcu, 0x7f7f7f7fu},
        {0x3efffffeu, 0x7f808080u}, {0x3f000008u, 0x7f808080u}, {0x3f000010u, 0x80808080u},
        {0x3f400000u, 0xbfc0c0c0u}, {0x3f3fffffu, 0xbfc0c0c0u}, {0x3f400001u, 0xbfc0c0c0u}, {0x3f3ffffeu, 0xbfbfbfbfu},
        {0x3f400008u, 0xbfc0c0c0u}, {0x3f400010u, 0xc0c0c0c0u},
        /* -1 (alpha's sum negative), -1.5 (every sum negative), NaN, 1, 2, one ulp below 1, 0, -0 */
        {0xbf800000u, 0xff000000u}, {0xbfc00000u, 0xffffffffu}, {0x7fc00000u, 0xffffffffu}, {0x3f800000u, 0xffffffffu},
        {0x40000000u, 0xffffffffu}, {0x3f7fffffu, 0xffffffffu}, {0x00000000u, 0x00000000u}, {0x80000000u, 0x00000000u},
    };
    for (unsigned i = 0; i < sizeof table / sizeof table[0]; ++i) {
        float v, c[4];
        memcpy(&v, &table[i][0], 4);
        c[0] = c[1] = c[2] = c[3] = v;
        if (sis315_vertex_colour(c) != table[i][1])
            fprintf(stderr, "vertex colour %08x: %08x, expected %08x\n", table[i][0], sis315_vertex_colour(c), table[i][1]);
        CHECK(sis315_vertex_colour(c) == table[i][1]);
    }
    /* channels in place: red, green, blue, alpha = 0.25, 0.5, 0.75, 0.5 */
    CHECK(sis315_vertex_colour((const float[4]){0.25f, 0.5f, 0.75f, 0.5f}) == 0x7f4080c0u);
    /* and n / 255 (Mesa's float for a ubyte colour) gives n in every channel, as glColor4ub does on the ICD */
    for (unsigned n = 0; n < 256; ++n) {
        float v = (float)n / 255.0f;
        CHECK(sis315_vertex_colour((const float[4]){v, v, v, v}) == n * 0x01010101u);
    }
}

/* ---- round 9: on-chip transform and lighting (spec 5.1) --------------------------------------- */

/* A lit state: light 0 directional, light 1 a positional spot light, GL's material, colour material
 * when cm, units textures; vertex normals vary across the triangles. */
static void lit_state(const struct sis315_target *t, struct sis315_state *st, int cm, unsigned units, unsigned tex_offset)
{
    struct sis315_light *l;
    base_state(t, st);
    st->light.enabled = 1;
    st->light.lights = 2;
    l = &st->light.light[0];
    *l = (struct sis315_light){{0.1f, 0.1f, 0.1f, 1}, {0.9f, 0.8f, 0.7f, 1}, {0.5f, 0.5f, 0.5f, 1}, {0.0f, 0.0f, 1.0f, 0.0f},
                               {0, 0, -1}, 0, 180, {1, 0, 0}};
    l = &st->light.light[1];
    *l = (struct sis315_light){{0, 0, 0, 1}, {0.2f, 0.3f, 0.9f, 1}, {0, 0, 0, 1}, {0.5f, 0.5f, 2.0f, 1.0f},
                               {-0.24253563f, -0.24253563f, -0.9701425f}, 4, 45, {1, 0.1f, 0}};
    st->light.front.shininess = st->light.back.shininess = 16;
    st->light.colour_material = cm ? SIS315_CM_AMBIENT_DIFFUSE : SIS315_CM_NONE;
    st->textures = units;
    for (unsigned u = 0; u < units; ++u)
        st->tex[u] = tex_simple(tex_offset, 16, 16, SIS315_TEX_ARGB8888, SIS315_C_MODULATE, SIS315_A_MODULATE);
}
static unsigned scene_lit(const struct sis315_target *t, int cm, unsigned units, unsigned tex_offset, uint32_t *buf,
                          unsigned cap)
{
    struct sis315_stream s = {buf, 0, cap};
    struct sis315_state st;
    struct sis315_vertex v[6];
    lit_state(t, &st, cm, units, tex_offset);
    for (unsigned i = 0; i < 6; ++i) {
        float x = i < 3 ? -0.9f : 0.1f, a = (float)i * 0.4f;
        v[i] = V(x + (i % 3 == 1 ? 0.8f : 0), i % 3 == 2 ? 0.8f : -0.8f, 0, 0xffc08040u, 0.1f * (float)i, 0.5f, 0.5f, 0.2f);
        v[i].nx = i < 3 ? 0 : sinf(a); v[i].ny = 0; v[i].nz = i < 3 ? 1 : cosf(a);
    }
    CHECK(!sis315_emit_init(&s, t));
    CHECK(!sis315_emit_fill(&s, t, 0, 0, 0, t->width, t->height, 0xff000000u));
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, v, 6));
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_LINES, v, 2));
    CHECK(!sis315_emit_draw(&s, t, &st, SIS315_POINTS, v + 3, 1));
    return s.count;
}
/* The value of the last write of reg before word end (the register's state at a packet). */
static int reg_at(const uint32_t *w, unsigned end, unsigned reg, uint32_t *value)
{
    int found = 0;
    for (unsigned i = 0; i + 1 < end; ++i)
        if (w[i] == (SIS315_W3D | reg)) { *value = w[i + 1]; found = 1; ++i; }
        else if ((w[i] & 0xffff0000u) == SIS315_PACKET3D || w[i] == 0x968a0005u) i += 1 + (w[i + 1] & 0xfffffu);
        else if (w[i] != SIS315_NIL && (w[i] >> 30) == 0) ++i;
    return found;
}
static unsigned first_packet(const uint32_t *w, unsigned n)
{
    for (unsigned i = 0; i + 1 < n; ++i)
        if (w[i] == SIS315_PACKET3D) return i;
        else if (w[i] == 0x968a0005u) i += 1 + (w[i + 1] & 0xfffffu);
        else if (w[i] != SIS315_NIL && (w[i] >> 30) == 0) ++i;
    return n;
}
/* The stream with the last write of reg before the first vertex packet set to value. */
static unsigned patched(const uint32_t *w, unsigned n, unsigned reg, uint32_t value, uint32_t *out)
{
    unsigned p = first_packet(w, n), at = n;
    for (unsigned i = 0; i + 1 < p; ++i)
        if (w[i] == (SIS315_W3D | reg)) at = i + 1;
    memcpy(out, w, n * 4u);
    CHECK(at < n);
    out[at] = value;
    return n;
}

static void test_round9(unsigned cls)
{
    static uint8_t vram[VRAM];
    static uint32_t big[SIS315_3D_MAX_WORDS], mut[SIS315_3D_MAX_WORDS];
    struct sis315_3d_layout l;
    struct sis315_3d_binding b;
    struct sis315_target t;
    unsigned n, p;
    uint32_t v;
    layout(cls, 64, 64, 32, &l);
    sis315_3d_binding_of(&l, &b);
    target_of(&l, &t);
    put_texture(vram, l.texture, 16, 16);

    /* 1. Every lit layout: verified, executed, the vertex words and the lighting registers. */
    for (unsigned cm = 0; cm < 2; ++cm)
        for (unsigned units = 0; units < 3; ++units) {
            static const uint32_t c325[2][3] = {{0x00543210u, 0x98543210u, 0x98543210u}, {0x06543210u, 0x86543210u, 0x86543210u}};
            unsigned size = 6 + cm + 2 * units;
            uint32_t hi = units == 2 ? (cm ? (cls == 0x400 ? 0xba9u : 0xdc9u) : (cls == 0x400 ? 0xbau : 0xdcu))
                                     : units == 1 && cm ? 9u : 0u;
            n = scene_lit(&t, (int)cm, units, l.texture, words, SIS315_3D_MAX_WORDS);
            CHECK(!sis315_3d_verify(&b, words, n));
            p = first_packet(words, n);
            CHECK(reg_at(words, p, 0x8adc, &v) && v == 1u);
            CHECK(reg_at(words, p, 0x8ae0, &v) && v == size << 20);
            CHECK(reg_at(words, p, 0x8aac, &v) && v == (1u << size) - 1u);
            CHECK(reg_at(words, p, 0x8ab0, &v) && v == c325[cm][units]);
            CHECK(reg_at(words, p, 0x8ab4, &v) && v == hi);
            CHECK(words[p + 1] == (SIS315_PACKET_LEN | 6u * size));
            /* sources: AMBIENT_AND_DIFFUSE from the vertex (0x9A00 bits 31, 25, 21 clear) */
            CHECK(reg_at(words, p, 0x9a00, &v) && (v & 0xfff07fffu) == (cm ? 0x28804403u : 0xaaa00403u));
            CHECK(reg_at(words, p, 0x9a04, &v) && v == ((2u << 30) | (1u << 28) | (cls == 0x800 ? (cm ? 0xa0u : 0x2aau) : 0)));
            CHECK(reg_at(words, p, 0x9400, &v) && v == ((cls == 0x400 ? 0x20u : 0u) | 0x86u));
            {
                static struct sis315_model m;
                sis315_model_init(&m, vram, VRAM, 0, cls);
                m.allowed = binding_allows; m.allowed_ctx = (void *)&b;
                CHECK(!sis315_model_run(&m, words, n) && inside_binding(&b, &m) && m.primitives >= 3);
                /* the triangle facing light 0 is lit (not the black fill), and brighter than the
                 * tilted one at the same height */
                if (!units) {
                    uint32_t a = px(vram, &t, wx(&t, -0.5f), wy(&t, -0.5f)), c = px(vram, &t, wx(&t, 0.5f), wy(&t, -0.5f));
                    CHECK((a & 0xffffffu) != 0 && ((a >> 16) & 255u) > ((c >> 16) & 255u));
                }
            }
        }
    /* two-sided, separate specular, local viewer, normalisation: the words of spec 5.1 */
    {
        struct sis315_stream s = {words, 0, SIS315_3D_MAX_WORDS};
        struct sis315_state st;
        struct sis315_vertex tri[3] = {V(-1, -1, 0, 0, 0, 0, 0, 0), V(1, -1, 0, 0, 0, 0, 0, 0), V(-1, 1, 0, 0, 0, 0, 0, 0)};
        for (unsigned i = 0; i < 3; ++i) tri[i].nz = 1;
        lit_state(&t, &st, 0, 0, 0);
        st.light.two_side = 1; st.light.separate_specular = 1; st.light.local_viewer = 1; st.light.normalize = 1;
        CHECK(!sis315_emit_init(&s, &t));
        CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, tri, 3));
        CHECK(!sis315_3d_verify(&b, words, s.count));
        p = first_packet(words, s.count);
        CHECK(reg_at(words, p, 0x9400, &v) && v == ((cls == 0x400 ? 0x20u : 0u) | 0x84u | 0x19u));
        CHECK(reg_at(words, p, 0x9a00, &v) && (v & 0x3400u) == 0x3400u);
        CHECK(reg_at(words, p, 0x8b04, &v) && (v & 0x40000u));
        CHECK(reg_at(words, p, 0x8b00, &v) && !!(v & 0x10u) == (cls == 0x800));
        CHECK(reg_at(words, p, 0x9a60, &v));          /* the second material block */
        /* the vendor's sticky separate-specular bits: set by a lit validation, cleared only by an
         * unlit one (0x690231D1, 0x69023414) */
        {
            uint32_t sh[SIS315_LIGHT_WORDS];
            sis315_light_init(sh);
            sis315_light_validate(cls, &st.light, sh);
            CHECK(sh[2] & SIS315_LIGHT_SPECULAR);
            st.light.separate_specular = 0;
            sis315_light_validate(cls, &st.light, sh);
            CHECK(sh[2] & SIS315_LIGHT_SPECULAR);
            st.light.enabled = 0;
            sis315_light_validate(cls, &st.light, sh);
            CHECK(!(sh[2] & SIS315_LIGHT_SPECULAR) && (sh[0] & 0x3400u) == 0 && (sh[0] & 0x4000u));
            CHECK(sh[3] == (cls == 0x400 ? 0x20u : 0u));
        }
    }
    /* A directional light with a cutoff in [0, 90] keeps its slot but no enable bit (0x69022E86). */
    {
        struct sis315_lighting L;
        uint32_t sh[SIS315_LIGHT_WORDS];
        sis315_default_lighting(&L);
        L.enabled = 1; L.lights = 2;
        L.light[0].position[3] = 0; L.light[0].cutoff = 90;
        L.light[1].position[3] = 1; L.light[1].cutoff = 180;
        sis315_light_init(sh);
        sis315_light_validate(cls, &L, sh);
        CHECK((sh[0] & 0xffu) == 2u && (sh[1] >> 28) == 0x8u);
    }

    /* 2. The ICD's arithmetic against sisgl.dll's words [C:zlit2/m_mv2_0, m_mv2_1, m_mv1_1]: the
     * vendor's model-view words in, its normal-matrix, eye-position, spot-direction and cutoff words
     * out (the model-view is the vendor's own: m_mv2's differ from Mesa's glRotatef, item R9-3). */
    {
        static const uint32_t mv[2][12] = {
            {0x3fb86187u, 0x3eba97afu, 0xbe52623eu, 0xbe3051dcu, 0x3f39c02cu, 0x3da37c72u, 0x3ea22bcau, 0xbe10ee49u,
             0x3ffc1e7cu, 0x3c6f02d1u, 0x3e6565f6u, 0xbf1871a3u},
            {0x3f5db3d7u, 0x3f000000u, 0x00000000u, 0xbf000000u, 0x3f5db3d7u, 0x00000000u, 0x00000000u, 0x00000000u,
             0x3f800000u, 0x3e800000u, 0xbe000000u, 0xbf000000u}};
        static const uint32_t nm[2][9] = {
            {0x3f23e4f2u, 0x3e25dc33u, 0xbdbb0208u, 0xbe9cba92u, 0x3fa51ca1u, 0x3e115235u, 0x3da22bd3u, 0xbd10ee4fu, 0x3efc1e8au},
            {0x3f5db3d7u, 0x3f000000u, 0x80000000u, 0xbf000000u, 0x3f5db3d7u, 0x00000000u, 0x00000000u, 0x80000000u, 0x3f800000u}};
        static const struct { unsigned m; float pos[4], dir[3]; uint32_t eye[3], spot[3]; } c[3] = {
            {0, {1, 2, 3, 1}, {0, 0, -1}, {0x4003e5f7u, 0x3fceb97bu, 0x40a8917au}, {0x3e222bceu, 0xbd90ee4bu, 0x3f7c1e83u}},
            {0, {0.3f, -0.7f, 0.11f, 1}, {0.3f, 0.4f, -0.5f}, {0x3f1a2375u, 0xbe42b0c2u, 0xbefe1f7fu},
             {0xbd45b778u, 0xbf6f9fd8u, 0x3eb279f3u}},
            {1, {0.3f, -0.7f, 0.11f, 1}, {0.3f, 0.4f, -0.5f}, {0x3f5c1c5au, 0xbf14cab0u, 0xbec7ae14u},
             {0xbdad38adu, 0xbf33b83du, 0x3f3504f3u}}};
        for (unsigned k = 0; k < 3; ++k) {
            float m16[16] = {0}, inv[16], words9[9];
            struct sis315_stream s = {words, 0, SIS315_3D_MAX_WORDS};
            struct sis315_state st;
            struct sis315_vertex tri[3] = {V(-1, -1, 0, 0, 0, 0, 0, 0), V(1, -1, 0, 0, 0, 0, 0, 0), V(-1, 1, 0, 0, 0, 0, 0, 0)};
            for (unsigned i = 0; i < 12; ++i) memcpy(&m16[(i / 3) * 4 + i % 3], &mv[c[k].m][i], 4);
            m16[15] = 1;
            CHECK(sis315_icd_inverse(m16, inv));
            sis315_normal_words(inv, 0, 1, words9);
            for (unsigned i = 0; i < 9; ++i) CHECK(!memcmp(&words9[i], &nm[c[k].m][i], 4));
            base_state(&t, &st);
            st.light.enabled = 1; st.light.lights = 1;
            st.light.light[0] = (struct sis315_light){{0, 0, 0, 1}, {1, 1, 1, 1}, {0, 0, 0, 1}, {0}, {0}, 0, 30, {1, 0, 0}};
            sis315_light_eye_position(m16, c[k].pos, st.light.light[0].position);
            sis315_light_eye_direction(inv, c[k].dir, st.light.light[0].direction);
            CHECK(!sis315_emit_init(&s, &t));
            CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, tri, 3));
            p = first_packet(words, s.count);
            for (unsigned i = 0; i < 3; ++i) {
                unsigned pos = cls == 0x400 ? 0x9b00 + 8 * i : 0x9b00 + 4 * i, dir = cls == 0x400 ? 0x9b18 + 8 * i : 0x9b0c + 4 * i;
                CHECK(reg_at(words, p, pos, &v) && v == c[k].eye[i]);
                CHECK(reg_at(words, p, dir, &v) && v == c[k].spot[i]);
            }
            CHECK(reg_at(words, p, cls == 0x400 ? 0x9b68u : 0x9b50u, &v) && v == 0x3f5db3d7u); /* cos 30 degrees */
        }
        /* GL_RESCALE_NORMAL: the factor of a uniform scale 2 makes the words the identity
         * [C:zlit2/m_rescale_s2]; without it they are the inverse (0.5) [m_norescale_s2]; the ICD's
         * stale factor 0 gives zero words [m_rescale_id, zlit/l_rescale]. */
        {
            float m16[16] = {2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1}, inv[16], w9[9];
            CHECK(sis315_icd_inverse(m16, inv));
            CHECK(sis315_rescale_factor(inv) == 2.0f);
            sis315_normal_words(inv, 1, 2.0f, w9);
            CHECK(w9[0] == 1 && w9[4] == 1 && w9[8] == 1 && w9[1] == 0);
            sis315_normal_words(inv, 0, 2.0f, w9);
            CHECK(w9[0] == 0.5f && w9[4] == 0.5f && w9[8] == 0.5f);
            sis315_normal_words(inv, 1, 0.0f, w9);
            for (unsigned i = 0; i < 9; ++i) CHECK(w9[i] == 0);
        }
    }

    /* 3. Refusals: each lighting word outside the forms sisgl.dll sends, and lit draws that do not
     * match their words. */
    n = scene_lit(&t, 1, 2, l.texture, words, SIS315_3D_MAX_WORDS);
    CHECK(!sis315_3d_verify(&b, words, n));
    {
        static const struct { unsigned reg; uint32_t value; } bad[] = {
            {0x9400, 0x85u}, {0x9400, 0x01u}, {0x9a00, 0x00000003u},    /* lit draw without bit 10 / 0x84 */
            {0x9a00, 0x28800503u}, {0x9a00, 0x28824403u},               /* bit 8; fog field 1 */
            {0x9a04, 0xc0000000u | 0xa0u}, {0x8adc, 2u}, {0x8ae0, 12u << 20}, {0x8ae0, 5u << 20},
            {0x8aac, 0x3fffu}, {0x8ab0, 0x86543211u}, {0x8ab4, 0x123u}, {0x9a10, 0x7fc00000u}, {0x9a1c, 0x100u},
            {0x9aa4, 0x7f800000u}, {0x9b00, 0x7fc00000u},
        };
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
            patched(words, n, bad[i].reg, bad[i].value, mut);
            if (sis315_3d_verify(&b, mut, n) != -EINVAL) {
                fprintf(stderr, "class 0x%x lighting probe %u (%04x = %08x) accepted\n", cls, i, bad[i].reg, bad[i].value);
                exit(1);
            }
        }
        if (cls == 0x800) {
            patched(words, n, 0x9a04, 0x80000000u | 0x2abu, mut);
            CHECK(sis315_3d_verify(&b, mut, n) == -EINVAL);
        }
        {
            /* class 0x400 slots: the words between the ones the ICD writes are refused */
            uint32_t s2[2] = {SIS315_W3D | 0x9b04u, 0x3f800000u}, s3[2] = {SIS315_W3D | 0x9b74u, 0};
            CHECK((sis315_3d_verify(&b, s2, 2) == -EINVAL) == (cls == 0x400));
            CHECK(sis315_3d_verify(&b, s3, 2) == -EINVAL || cls == 0x800);
            s3[0] = SIS315_W3D | (cls == 0x400 ? 0x9f00u : 0x9e00u);
            CHECK(sis315_3d_verify(&b, s3, 2) == -EINVAL);
        }
        /* the separate-specular bit on an unlit draw */
        n = scene_triangle(&t, words, SIS315_3D_MAX_WORDS);
        p = first_packet(words, n);
        CHECK(reg_at(words, p, 0x8b04, &v));
        patched(words, n, 0x8b04, v | 0x40000u, mut);
        CHECK(sis315_3d_verify(&b, mut, n) == -EINVAL);
    }

    /* 4. Lead decision 3: the largest packet sisgl.dll sends in zbig, 2988 eleven-word lit vertices (32868
     * words, [C:zbig/b_lit_cm_tex2_11, zbig2/g_l8_p0], class 0x400), is admitted. Round 12 (spec 4,
     * "Packet capacity"): so is the largest the capacity rule allows (SIS315_3D_MAX_PACKET, the 32768-word
     * block plus a chunk of 144 eleven-word triangles: 3408 vertices, 37488 words, are the most whole
     * triangles in it); one triangle more is refused. */
    {
        static const unsigned counts[3] = {2988, 3408, 3411};
        unsigned q, tail, m2 = 0;
        n = scene_lit(&t, 1, 2, l.texture, words, SIS315_3D_MAX_WORDS);
        q = first_packet(words, n);
        CHECK((words[q + 1] & 0xfffffu) == 66u);      /* six eleven-word vertices */
        tail = q + 2 + 66;
        CHECK(3408u * 11u <= SIS315_3D_MAX_PACKET && 3411u * 11u > SIS315_3D_MAX_PACKET);
        for (unsigned extra = 0; extra < 3; ++extra) {
            unsigned verts = counts[extra], len = verts * 11;
            m2 = 0;
            memcpy(big, words, q * 4u); m2 = q;
            big[m2++] = SIS315_PACKET3D;
            big[m2++] = SIS315_PACKET_LEN | len;
            for (unsigned k = 0; k < verts; ++k) { memcpy(&big[m2], &words[q + 2 + (k % 3) * 11], 44); m2 += 11; }
            /* the words after the first packet up to the next record (the end sequence) */
            for (unsigned k = tail; k < n && words[k] != SIS315_PACKET3D; ++k) big[m2++] = words[k];
            CHECK(m2 <= SIS315_3D_MAX_WORDS);
            if (extra < 2) {
                static struct sis315_model m;
                CHECK(!sis315_3d_verify(&b, big, m2));
                sis315_model_init(&m, vram, VRAM, 0, cls);
                m.allowed = binding_allows; m.allowed_ctx = (void *)&b;
                CHECK(!sis315_model_run(&m, big, m2) && inside_binding(&b, &m));
            } else {
                CHECK(sis315_3d_verify(&b, big, m2) == -EINVAL);
            }
        }
    }
    printf("sis315 class 0x%x: round 9 on-chip lighting (layouts, words, the ICD's arithmetic against its words, "
           "refusals, the 32868-word packet) PASS\n", cls);
    n = scene_lit(&t, 1, 1, l.texture, words, SIS315_3D_MAX_WORDS);
    sweep(&b, vram, words, n, cls, "round 9 lit scene");
}

int main(void)
{
    static const unsigned classes[2] = {0x400, 0x800};
    for (unsigned i = 0; i < 2; ++i) {
        test_encoder(classes[i]);
        test_scenes(classes[i]);
        test_owner(classes[i]);
        test_refusals(classes[i]);
        test_selftest(classes[i], 32);
        test_selftest(classes[i], 16);
        test_round3(classes[i]);
        test_zs_layout(classes[i]);
        test_zs_shadow(classes[i]);
        test_e14(classes[i]);
        test_round7(classes[i]);
        test_round9(classes[i]);
    }
    test_round8();
    if (getenv("SIS315_CAPTURE_DIR")) diagnostic(getenv("SIS315_CAPTURE_DIR"));
    printf("sis315: all host checks PASS\n");
    return 0;
}
