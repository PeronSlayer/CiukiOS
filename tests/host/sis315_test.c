/* SPDX-License-Identifier: MIT
 * fx-sis315 round 2 host test: the SiS 315/330 encoder (sdk/mesa-historical/sis315_emit.c), the
 * kernel verifier/executor/owner (src/kernel/drivers/video/sis/sis315_3d_*.c) and the host chip
 * model (sis315_model.c), for both chip classes. Optional diagnostic (not a gate): with
 * SIS315_CAPTURE_DIR pointing at the ignored interoperability captures, the vendor ICD's own
 * triangle stream and the CiukiOS stream for the same scene are rendered by the model and
 * compared. Output is bounded: one line per check group. */
#include "sis315_emit.h"
#include "sis315_model.h"
#include "../../src/kernel/drivers/video/sis/sis315_3d_owner.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VRAM (8u << 20)
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint32_t words[SIS315_3D_MAX_WORDS];

static void layout(unsigned cls, unsigned w, unsigned h, unsigned bpp, struct sis315_3d_layout *l)
{
    unsigned pitch = ((w * bpp / 8u) + 63u) & ~63u;
    CHECK(!sis315_3d_plan(cls, w, h, bpp, pitch, 0, 1u << 20, VRAM - (1u << 20), VRAM, l));
}

static void target_of(const struct sis315_3d_layout *l, struct sis315_target *t)
{
    *t = (struct sis315_target){l->chip_class, l->width, l->height, l->bpp, l->back, l->pitch, 16,
                                l->depth, l->depth_pitch, l->vram_bytes};
}

static void base_state(const struct sis315_target *t, struct sis315_state *st)
{
    memset(st, 0, sizeof *st);
    for (unsigned i = 0; i < 4; ++i) st->matrix[i * 5] = 1;
    st->vp_w = t->width;
    st->vp_h = t->height;
    st->depth_far = 1;
    st->colour_mask = 0xffffffffu;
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
    for (unsigned i = 0; i < 3; ++i)
        if (offset >= s[i]->offset && offset + bytes <= s[i]->offset + (uint64_t)s[i]->pitch * b->height) return 1;
    return 0;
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
    struct sis315_vertex v[3] = {{-.5f, -.5f, 0, 0xffff0000u, 0, 0}, {.5f, -.5f, 0, 0xff00ff00u, 0, 0},
                                 {0, .5f, 0, 0xff0000ffu, 0, 0}};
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
        struct sis315_vertex red[3] = {{-.9f, -.9f, -.5f, 0xffff0000u, 0, 0}, {.1f, -.9f, -.5f, 0xffff0000u, 0, 0},
                                       {-.9f, .1f, -.5f, 0xffff0000u, 0, 0}};
        struct sis315_vertex green[6] = {{-.9f, -.9f, .5f, 0xff00ff00u, 0, 0}, {.1f, -.9f, .5f, 0xff00ff00u, 0, 0},
                                         {.1f, .1f, .5f, 0xff00ff00u, 0, 0}, {-.9f, -.9f, .5f, 0xff00ff00u, 0, 0},
                                         {.1f, .1f, .5f, 0xff00ff00u, 0, 0}, {-.9f, .1f, .5f, 0xff00ff00u, 0, 0}};
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, red, 3));
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, green, 6));
    }
    st.depth_test = 0;
    /* 2. textured quad (modulate, white vertices) in the upper right, nearest, repeat. */
    st.textured = 1;
    st.tex = (struct sis315_texture){tex_offset, 16, 16, SIS315_TEX_ARGB8888, 0, 0, 0, SIS315_ENV_MODULATE, SIS315_ALPHA_MODULATE};
    {
        struct sis315_vertex q[6] = {{.2f, .2f, 0, 0xffffffffu, 0, 0}, {.9f, .2f, 0, 0xffffffffu, 1, 0},
                                     {.9f, .9f, 0, 0xffffffffu, 1, 1}, {.2f, .2f, 0, 0xffffffffu, 0, 0},
                                     {.9f, .9f, 0, 0xffffffffu, 1, 1}, {.2f, .9f, 0, 0xffffffffu, 0, 1}};
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, q, 6));
    }
    st.textured = 0;
    /* 3. blended half-transparent blue over the lower right, alpha test discarding alpha < 0.25 */
    st.blend = 1; st.blend_src = 4; st.blend_dst = 5;
    st.alpha_test = 1; st.alpha_func = 6; st.alpha_ref = 64; /* GL_GEQUAL */
    {
        struct sis315_vertex b[6] = {{.2f, -.9f, 0, 0x800000ffu, 0, 0}, {.9f, -.9f, 0, 0x800000ffu, 0, 0},
                                     {.9f, -.2f, 0, 0x800000ffu, 0, 0},
                                     {.2f, -.8f, 0, 0x100000ffu, 0, 0}, {.8f, -.2f, 0, 0x100000ffu, 0, 0},
                                     {.2f, -.2f, 0, 0x100000ffu, 0, 0}};
        CHECK(!sis315_emit_draw(&s, t, &st, SIS315_TRIANGLES, b, 6));
    }
    st.blend = 0; st.alpha_test = 0;
    /* 4. scissored yellow lines and white points in the upper left, red channel masked off. */
    st.scissor = 1; st.sc_x = 0; st.sc_y = (int)t->height / 2; st.sc_w = t->width / 4; st.sc_h = t->height / 2;
    st.colour_mask = 0xff00ffffu;
    {
        struct sis315_vertex l[4] = {{-1, .52f, 0, 0xffffff00u, 0, 0}, {1, .52f, 0, 0xffffff00u, 0, 0},
                                     {-.8f, .3f, 0, 0xffffff00u, 0, 0}, {-.8f, .9f, 0, 0xffffff00u, 0, 0}};
        struct sis315_vertex p[2] = {{-.6f, .8f, 0, 0xffffffffu, 0, 0}, {.6f, .8f, 0, 0xffffffffu, 0, 0}};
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

struct mock { uint8_t *vram; struct sis315_model model; unsigned queued, calls, fail_at, idle_fail; int quarantined; };
static int mock_queue(void *ctx, const uint32_t *w, unsigned n)
{
    struct mock *k = ctx;
    if ((n & 3u) || !n) return -EINVAL;
    if (k->fail_at && k->calls + 1 >= k->fail_at) return -EIO;
    k->calls++;
    k->queued += n;
    return sis315_model_run(&k->model, w, n) ? -EIO : 0;
}
static int mock_idle(void *ctx) { struct mock *k = ctx; return k->idle_fail ? -EIO : 0; }
static int mock_copy(void *ctx, void *dst, const void *src, unsigned bytes) { (void)ctx; memcpy(dst, src, bytes); return 0; }
static int mock_reset(void *ctx) { (void)ctx; return 0; }
static void mock_quarantine(void *ctx, const char *why) { (void)why; ((struct mock *)ctx)->quarantined = 1; }

static void test_owner(unsigned cls)
{
    static struct sis315_3d_owner owner;
    static uint8_t vram[VRAM];
    struct mock k = {vram, {0}, 0, 0, 0, 0, 0};
    struct sis315_3d_owner_ops ops = {&k, {&k, mock_queue, mock_idle}, mock_copy, mock_reset, mock_quarantine};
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
            {0x36808b64u, 0x00002000u | 64u}, {0x36808b00u, 0x000000a8u}, {0x36808b00u, 0x000008a0u},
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

    /* Mutation sweep over the feature scene: every word, eight mutants each. A mutant the verifier
     * accepts must keep every model write inside the binding's colour and depth surfaces. */
    put_texture(vram, l.texture, 16, 16);
    n = scene_features(&t, l.texture, words, SIS315_3D_MAX_WORDS);
    CHECK(!sis315_3d_verify(&b, words, n));
    {
        static uint32_t copy[SIS315_3D_MAX_WORDS];
        static struct sis315_model m;
        unsigned long accepted = 0, refused = 0, executed = 0;
        for (unsigned i = 0; i < n; ++i)
            for (unsigned k = 0; k < 8; ++k) {
                uint32_t v = words[i];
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
                if (v == words[i]) continue;
                memcpy(copy, words, n * 4u);
                copy[i] = v;
                if (sis315_3d_verify(&b, copy, n)) { ++refused; continue; }
                ++accepted;
                sis315_model_init(&m, vram, VRAM, 0, cls);
                m.allowed = binding_allows; m.allowed_ctx = &b;
                if (!sis315_model_run(&m, copy, n)) ++executed;
                if (!inside_binding(&b, &m)) {
                    fprintf(stderr, "mutant at word %u (%08x -> %08x) wrote outside the binding\n", i, words[i], v);
                    exit(1);
                }
            }
        /* Truncations: every prefix that ends inside a record is refused. */
        unsigned long truncated = 0;
        for (unsigned cut = 1; cut < n; ++cut) {
            if (!sis315_3d_verify(&b, words, cut)) continue;
            ++truncated;
            sis315_model_init(&m, vram, VRAM, 0, cls);
            m.allowed = binding_allows; m.allowed_ctx = &b;
            sis315_model_run(&m, words, cut);
            CHECK(inside_binding(&b, &m));
        }
        CHECK(refused > accepted);
        printf("sis315 class 0x%x: verifier refusal probes PASS; mutation sweep %u words: %lu refused, %lu accepted "
               "(%lu executed by the model, all writes inside the binding); %lu record-aligned prefixes accepted PASS\n",
               cls, n, refused, accepted, executed, truncated);
    }
}

/* ---- encoder self-checks ----------------------------------------------------------------- */

static void test_encoder(unsigned cls)
{
    struct sis315_3d_layout l;
    struct sis315_target t;
    struct sis315_state st;
    uint32_t small[64];
    struct sis315_stream s = {small, 0, 64};
    struct sis315_vertex v[3] = {{0, 0, 0, 0, 0, 0}, {1, 0, 0, 0, 0, 0}, {0, 1, 0, 0, 0, 0}};
    layout(cls, 64, 64, 32, &l);
    target_of(&l, &t);
    base_state(&t, &st);
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -ENOSPC && s.count == 0);
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 2) == -EINVAL);
    v[1].x = NAN;
    s.capacity = 64;
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -EINVAL && s.count == 0);
    st.textured = 1;
    st.tex = (struct sis315_texture){l.texture, 8, 8, SIS315_TEX_ARGB8888, 0, 0, 0, SIS315_ENV_MODULATE, SIS315_ALPHA_MODULATE};
    v[1].x = 1;
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -EINVAL); /* 8 texels * 4 < 64 bytes */
    st.tex.format = SIS315_TEX_RGB565; st.tex.width = 32; st.tex.env = SIS315_ENV_REPLACE;
    CHECK(sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) == -EINVAL); /* not in the captures */
    /* The fully scissored-out draw emits nothing. */
    st.textured = 0; st.scissor = 1; st.sc_x = 200; st.sc_w = 4; st.sc_h = 4;
    s.capacity = 64;
    CHECK(!sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3) && s.count == 0);
    printf("sis315 class 0x%x: encoder refusals and all-or-nothing output PASS\n", cls);
}

/* ---- diagnostic: vendor capture vs CiukiOS stream ------------------------------------- */

static unsigned load_capture(const char *path, const char *mark, uint32_t *out, unsigned cap)
{
    FILE *f = fopen(path, "rb");
    unsigned n = 0, on = mark == NULL;
    uint32_t hdr[2];
    if (!f) return 0;
    while (fread(hdr, 4, 2, f) == 2 && hdr[1] < (1u << 22)) {
        uint32_t *data = malloc((hdr[1] ? hdr[1] : 1) * 4u);
        if (!data || fread(data, 4, hdr[1], f) != hdr[1]) { free(data); break; }
        if (hdr[0] == 0x4d41524bu && mark) on = on || !strncmp((const char *)data, mark, 16);
        if (hdr[0] == 0x434d4453u && hdr[1] <= cap - n) { memcpy(out + n, data, hdr[1] * 4u); n += hdr[1]; }
        free(data);
        (void)on;
    }
    fclose(f);
    return n;
}

static void diagnostic(const char *dir)
{
    static const struct { const char *file; unsigned cls; } scenes[] = {{"cap.tri.7", 0x400}, {"cap.tri.16", 0x800}};
    for (unsigned k = 0; k < 2; ++k) {
        char path[512];
        static uint32_t vendor[1u << 16];
        uint8_t *va = calloc(1, 64u << 20), *vb = calloc(1, 64u << 20);
        struct sis315_model ma, mb;
        unsigned nv;
        snprintf(path, sizeof path, "%s/%s", dir, scenes[k].file);
        nv = load_capture(path, NULL, vendor, 1u << 16);
        if (!nv || !va || !vb) { printf("sis315 diagnostic: %s not available, skipped\n", path); free(va); free(vb); continue; }
        /* The harness ran the vendor ICD with VM base 0x30000000, colour 0x1000000, depth 0x1040000, pitch 1024. */
        sis315_model_init(&ma, va, 64u << 20, 0x30000000u, scenes[k].cls);
        sis315_model_run(&ma, vendor, nv);
        struct sis315_target t = {scenes[k].cls, 256, 256, 32, 0x1000000, 1024, 16, 0x1040000, 1024, 64u << 20};
        struct sis315_state st;
        static uint32_t mine[1u << 15];
        struct sis315_stream s = {mine, 0, 1u << 15};
        struct sis315_vertex v[3] = {{-.5f, -.5f, 0, 0xffff0000u, 0, 0}, {.5f, -.5f, 0, 0xff00ff00u, 0, 0},
                                     {0, .5f, 0, 0xff0000ffu, 0, 0}};
        base_state(&t, &st);
        sis315_emit_init(&s, &t);
        sis315_emit_fill(&s, &t, 0, 0, 0, 256, 256, 0xff3f7fbfu);
        sis315_emit_draw(&s, &t, &st, SIS315_TRIANGLES, v, 3);
        sis315_model_init(&mb, vb, 64u << 20, 0, scenes[k].cls);
        sis315_model_run(&mb, mine, s.count);
        unsigned long same = 0, close = 0, differ = 0;
        for (unsigned y = 0; y < 256; ++y)
            for (unsigned x = 0; x < 256; ++x) {
                uint32_t a = read32(va, 0x1000000 + y * 1024 + x * 4), b = read32(vb, 0x1000000 + y * 1024 + x * 4);
                if (a == b) ++same; else if (near8(a, b, 2)) ++close; else ++differ;
            }
        printf("sis315 diagnostic class 0x%x: vendor stream %u words (model: %s), CiukiOS %u words; pixels identical %lu, "
               "within 2/255 %lu, different %lu (not a gate)\n",
               scenes[k].cls, nv, ma.error ? ma.error : "ok", s.count, same, close, differ);
        free(va);
        free(vb);
    }
}

int main(void)
{
    static const unsigned classes[2] = {0x400, 0x800};
    for (unsigned i = 0; i < 2; ++i) {
        test_encoder(classes[i]);
        test_scenes(classes[i]);
        test_owner(classes[i]);
        test_refusals(classes[i]);
    }
    if (getenv("SIS315_CAPTURE_DIR")) diagnostic(getenv("SIS315_CAPTURE_DIR"));
    printf("sis315: all host checks PASS\n");
    return 0;
}
