/* SPDX-License-Identifier: MIT
 * Retained Riva 128 3D session (nv3_3d_owner): VRAM partition and mode
 * admission, the one-client generation model, copy-once verify/execute,
 * quarantine, revoke and the 2D hand-back, on a recording FIFO model. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include "../../src/kernel/drivers/video/riva128/nv3_3d_owner.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static struct {
    struct nv3_3d_pair writes[8192];
    unsigned n, idle_calls, reset_calls, quarantines, copies;
    int stuck, idle_fail, reset_fail, copy_fail, corrupt_after_copy, reenter;
    uint64_t now;
    const char *why;
    struct nv3_3d_owner *owner;
    unsigned client, generation;
} m;

static uint16_t read16(void *c, uint32_t off) { (void)c; (void)off; return m.stuck ? 0 : 0x7ffc; }
static void write32(void *c, uint32_t off, uint32_t v)
{
    (void)c;
    if (m.n < 8192) { m.writes[m.n].offset = off - NV3_3D_FIFO_BASE; m.writes[m.n].value = v; ++m.n; }
}
static uint64_t now_us(void *c) { (void)c; return m.now += 100; }
static int idle(void *c) { (void)c; ++m.idle_calls; return m.idle_fail ? -5 : 0; }
static int copy_from(void *c, void *kernel, const void *client, unsigned bytes)
{
    (void)c; ++m.copies;
    if (m.copy_fail) return -EFAULT;
    memcpy(kernel, client, bytes);
    if (m.corrupt_after_copy) memset((void *)client, 0xa5, bytes); /* a racing client writer */
    if (m.reenter) { m.reenter = 0; CHECK(nv3_3d_owner_submit(m.owner, m.client, m.generation, client, 1) == -EBUSY); }
    return 0;
}
static int reset_graphics(void *c) { (void)c; ++m.reset_calls; return m.reset_fail ? -5 : 0; }
static void quarantine(void *c, const char *why) { (void)c; ++m.quarantines; m.why = why; }

static const struct nv3_3d_owner_ops OPS = {.io = {.read16 = read16, .write32 = write32, .now_us = now_us, .idle = idle},
    .copy_from = copy_from, .reset_graphics = reset_graphics, .quarantine = quarantine};

static uint32_t f(float v) { union { float f; uint32_t u; } b; b.f = v; return b.u; }
struct stream { struct nv3_3d_pair p[256]; unsigned n; };
static void put(struct stream *s, uint32_t off, uint32_t v) { s->p[s->n].offset = off; s->p[s->n].value = v; ++s->n; }
static void vert(struct stream *s, uint32_t idx, float x, float y)
{
    uint32_t v[8] = {idx, 0xff808080u, f(x), f(y), f(0.5f), f(1.0f), f(0.0f), f(0.0f)};
    for (unsigned i = 0; i < 8; ++i) put(s, NV3_3D_VERTEX + 4 * i, v[i]);
}
static void scene(struct stream *s, const struct nv3_3d_layout *l)
{
    s->n = 0;
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF3D_COLOUR); put(s, NV3_3D_SURFACE_OFFSET, l->back);
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF3D_DEPTH); put(s, NV3_3D_SURFACE_OFFSET, l->depth);
    put(s, NV3_3D_SET_OBJECT, NV3_3D_OBJ_TRIANGLE);
    uint32_t st[6] = {l->texture, 0x22300000u, 0, 0, 0x04481160u, 0x800};
    for (unsigned i = 0; i < 6; ++i) put(s, NV3_3D_STATE + 4 * i, st[i]);
    vert(s, 0, 100.25f, 380.25f); vert(s, 1, 400.25f, 360.25f); vert(s, 0x102, 200.25f, 100.25f);
}

static void reset_model(void) { memset(&m, 0, sizeof(m)); }
static struct nv3_3d_owner *new_owner(void)
{
    struct nv3_3d_owner *o = calloc(1, sizeof(*o));
    reset_model();
    m.owner = o;
    return o;
}

static void test_plan(void)
{
    struct nv3_3d_layout l;
    CHECK(nv3_3d_plan(640, 480, 15, 1280, 0, 4u << 20, &l) == 0);
    CHECK(l.front == 0 && l.back == 614400 && l.depth == 1228800 && l.texture == 1843200);
    CHECK(l.usable_bytes == (4u << 20) - NV3_3D_RESERVED_TOP);
    CHECK(l.texture_bytes == l.usable_bytes - l.texture && l.texture_bytes >= NV3_3D_MIN_TEXTURE_BYTES);
    CHECK(l.back && l.back > l.front && l.depth > l.back && l.texture > l.depth && l.cache < l.usable_bytes);
    CHECK(!(l.back & 255) && !(l.depth & 255) && !(l.texture & 255));
    struct nv3_3d_client_view v;
    nv3_3d_client_view(&l, &v);
    CHECK(v.ram_kbytes * 1024u == l.usable_bytes && v.bpp == 15 && v.buffer_offset[1] == l.back &&
          v.buffer_offset[3] == l.texture && v.linear_size == l.usable_bytes && v.pitch_depth == 1280);
    CHECK(nv3_3d_plan(800, 600, 15, 1600, 0, 4u << 20, &l) == 0);
    CHECK(nv3_3d_plan(1024, 768, 15, 2048, 0, 4u << 20, &l) == -ENOSPC);   /* 3 x 1.5 MiB > 4 MiB */
    CHECK(nv3_3d_plan(1024, 768, 15, 2048, 0, 8u << 20, &l) == 0);
    CHECK(nv3_3d_plan(1600, 1200, 15, 3200, 0, 8u << 20, &l) == -ENOSPC);
    CHECK(nv3_3d_plan(640, 480, 16, 1280, 0, 4u << 20, &l) == -EOPNOTSUPP); /* 5-6-5 is not an NV03 depth */
    CHECK(nv3_3d_plan(640, 480, 32, 2560, 0, 4u << 20, &l) == -EOPNOTSUPP);
    CHECK(nv3_3d_plan(640, 480, 8, 640, 0, 4u << 20, &l) == -EOPNOTSUPP);
    CHECK(nv3_3d_plan(640, 480, 15, 1280, 4096, 4u << 20, &l) == -EOPNOTSUPP); /* scanout not at VRAM 0 */
    CHECK(nv3_3d_plan(640, 480, 15, 1312, 0, 4u << 20, &l) == -EOPNOTSUPP);    /* pitch not 64-aligned (32 pixels) */
    CHECK(nv3_3d_plan(640, 480, 15, 1280 - 64, 0, 4u << 20, &l) == -EOPNOTSUPP); /* pitch below width * 2 */
    CHECK(nv3_3d_plan(1608, 600, 15, 3264, 0, 8u << 20, &l) == -EOPNOTSUPP);
    CHECK(nv3_3d_plan(640, 100, 15, 1280, 0, 4u << 20, &l) == -EOPNOTSUPP);
    CHECK(nv3_3d_plan(640, 480, 15, 1280, 0, NV3_3D_RESERVED_TOP, &l) == -EINVAL);
    CHECK(nv3_3d_plan(640, 480, 15, 1280, 0, (4u << 20) + 17, &l) == -EINVAL);
    CHECK(nv3_3d_plan(640, 480, 15, 1280, 0, 4u << 20, 0) == -EINVAL);
    /* the 64 KiB texture heap boundary: exactly fits, one KiB less does not */
    unsigned need = 614400u * 3u + NV3_3D_MIN_TEXTURE_BYTES + NV3_3D_RESERVED_TOP;
    CHECK(nv3_3d_plan(640, 480, 15, 1280, 0, (need + 1023u) & ~1023u, &l) == 0);
    CHECK(nv3_3d_plan(640, 480, 15, 1280, 0, ((need + 1023u) & ~1023u) - 1024u, &l) == -ENOSPC);
    /* the planned surfaces satisfy the verifier's own surface rule at every admitted mode */
    for (unsigned h = 128; h <= 1200; h += 8)
        for (unsigned w = 256; w <= 1600; w += 64) {
            if (nv3_3d_plan(w, h, 15, w * 2, 0, 8u << 20, &l)) continue;
            CHECK((uint64_t)l.depth + (uint64_t)l.pitch * h <= l.texture && (uint64_t)l.texture + l.texture_bytes == l.usable_bytes);
        }
}

static void test_open_and_generations(void)
{
    struct nv3_3d_layout l;
    unsigned g = 0, g2 = 0;
    nv3_3d_plan(640, 480, 15, 1280, 0, 4u << 20, &l);
    struct nv3_3d_owner *o = new_owner();
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 0, &g) == -EINVAL);                 /* no process token */
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, 0) == -EINVAL);
    struct nv3_3d_owner_ops bad = OPS; bad.io.idle = 0;
    CHECK(nv3_3d_owner_open(o, &l, &bad, 7, &g) == -EINVAL);
    bad = OPS; bad.copy_from = 0;
    CHECK(nv3_3d_owner_open(o, &l, &bad, 7, &g) == -EINVAL);
    bad = OPS; bad.reset_graphics = 0;
    CHECK(nv3_3d_owner_open(o, &l, &bad, 7, &g) == -EINVAL);
    struct nv3_3d_layout t = l; t.back += 256;                               /* not the owner's layout */
    CHECK(nv3_3d_owner_open(o, &t, &OPS, 7, &g) == -EINVAL);
    t = l; t.texture_bytes -= 256;
    CHECK(nv3_3d_owner_open(o, &t, &OPS, 7, &g) == -EINVAL);
    t = l; t.bpp = 16;
    CHECK(nv3_3d_owner_open(o, &t, &OPS, 7, &g) == -EINVAL);
    CHECK(o->state == NV3_3D_CLOSED && o->generation == 0);
    static const int32_t boxes[2][4] = {{100, 50, 300, 250}, {300, 50, 420, 150}}, off[1][4] = {{600, 400, 700, 500}};
    CHECK(nv3_3d_owner_set_window(o, boxes, 2) == -ESTALE && nv3_3d_owner_set_window(NULL, boxes, 2) == -EINVAL);
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g) == 0 && g == 1 && o->state == NV3_3D_OPEN);
    /* round 19 (decision 1): the window's boxes enter the binding the verifier reads; a bad box leaves the old ones */
    CHECK(!o->binding.clip.active && nv3_3d_owner_set_window(o, boxes, 2) == 0 && o->binding.clip.active &&
          o->binding.clip.count == 2 && o->binding.clip.box[1].x2 == 420);
    CHECK(nv3_3d_owner_set_window(o, off, 1) == -EINVAL && o->binding.clip.count == 2);
    o->busy = 1; CHECK(nv3_3d_owner_set_window(o, boxes, 1) == -EBUSY); nv3_3d_owner_set_fullscreen(o);
    CHECK(o->binding.clip.active); o->busy = 0;                                          /* not changed inside a request */
    CHECK(nv3_3d_owner_set_window(o, NULL, 0) == 0 && o->binding.clip.active && !o->binding.clip.count);
    nv3_3d_owner_set_fullscreen(o); CHECK(!o->binding.clip.active);
    CHECK(o->binding.front.offset == 0 && o->binding.back.offset == l.back && o->binding.bpp == 15 &&
          o->binding.texture_offset == l.texture && o->binding.ram_bytes == l.usable_bytes);
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 8, &g2) == -EBUSY);
    CHECK(nv3_3d_owner_close(o) == -EBUSY);                                  /* open sessions do not close */
    CHECK(nv3_3d_owner_revoke(o) == 0 && nv3_3d_owner_close(o) == -EBUSY);   /* revoked, not handed back */
    CHECK(nv3_3d_owner_restore2d(o) == 0 && nv3_3d_owner_close(o) == 0);
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g2) == 0 && g2 == 2);           /* a stale token can never match again */
    free(o);
}

static void test_submit(void)
{
    struct nv3_3d_layout l;
    struct stream s;
    unsigned g;
    nv3_3d_plan(640, 480, 15, 1280, 0, 4u << 20, &l);
    scene(&s, &l);
    struct nv3_3d_owner *o = new_owner();
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g) == 0);
    m.client = 7; m.generation = g;
    CHECK(nv3_3d_owner_submit(o, 8, g, s.p, s.n) == -EPERM);
    CHECK(nv3_3d_owner_submit(o, 7, g + 1, s.p, s.n) == -ESTALE);
    CHECK(nv3_3d_owner_submit(o, 7, g, 0, s.n) == -EINVAL);
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, 0) == -EINVAL);
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, NV3_3D_MAX_PAIRS + 1) == -EINVAL);
    CHECK(m.copies == 0 && m.n == 0);
    m.copy_fail = 1;
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == -EFAULT && m.n == 0 && !o->engine_touched);
    m.copy_fail = 0;
    /* a refused stream leaves the state alone and writes nothing */
    struct stream bad = s; bad.p[1].value = l.front + 4;                     /* colour is neither front nor back */
    CHECK(nv3_3d_owner_submit(o, 7, g, bad.p, bad.n) == -EINVAL && m.n == 0 && !o->vstate.surf3d && o->refusals == 2);
    bad = s; bad.p[5 + 0].value = 0x12345678u;                               /* a client-chosen texture offset */
    CHECK(nv3_3d_owner_submit(o, 7, g, bad.p, bad.n) == -EINVAL && m.n == 0);
    /* copy-once: a racing writer after the copy changes nothing that executes */
    m.corrupt_after_copy = 1;
    struct stream racing = s;
    CHECK(nv3_3d_owner_submit(o, 7, g, racing.p, racing.n) == 0);
    m.corrupt_after_copy = 0;
    CHECK(m.n == s.n && m.idle_calls == 1);
    for (unsigned i = 0; i < s.n; ++i) CHECK(m.writes[i].offset == s.p[i].offset && m.writes[i].value == s.p[i].value);
    CHECK(o->streams == 1 && o->pairs_accepted == s.n && o->vstate.surf3d && o->vstate.texture);
    /* re-entry from inside the copy is refused without disturbing the outer call */
    unsigned before = m.n;
    m.reenter = 1;
    scene(&s, &l);
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == 0 && m.n == before + s.n);
    /* the engine stalls mid-stream: -EBUSY after the writes already made, quarantine once, no more admission */
    m.stuck = 1; before = m.n;
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == -EBUSY && m.quarantines == 1 && !strcmp(m.why, "engine_timeout"));
    CHECK(m.n == before && o->quarantined);
    m.stuck = 0;
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == -EIO && m.n == before);
    /* idle failure after a complete stream */
    CHECK(nv3_3d_owner_revoke(o) == 0);
    free(o);
    o = new_owner();
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g) == 0);
    m.idle_fail = 1;
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == -EIO && m.quarantines == 1 && !strcmp(m.why, "idle_failed"));
    free(o);
}

static void test_revoke_and_handback(void)
{
    struct nv3_3d_layout l;
    struct stream s;
    unsigned g;
    nv3_3d_plan(640, 480, 15, 1280, 0, 4u << 20, &l);
    scene(&s, &l);
    /* an untouched session revokes and hands back without touching the chip */
    struct nv3_3d_owner *o = new_owner();
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g) == 0);
    CHECK(nv3_3d_owner_restore2d(o) == -EBUSY);                              /* not revoked yet */
    CHECK(nv3_3d_owner_revoke(o) == 0 && nv3_3d_owner_revoke(o) == 0);
    CHECK(m.idle_calls == 0 && o->generation == 0);
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == -ESTALE);
    CHECK(nv3_3d_owner_restore2d(o) == 0 && m.n == 0 && m.reset_calls == 0 && o->state == NV3_3D_HANDED_BACK);
    CHECK(nv3_3d_owner_close(o) == 0 && o->state == NV3_3D_CLOSED);
    /* a used session: idle proof on revoke, canned 2D stream, then the upstream reset */
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g) == 0 && g == 2);
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == 0);
    unsigned used = m.n, idle0 = m.idle_calls;
    m.idle_fail = 1;
    CHECK(nv3_3d_owner_revoke(o) == -5 && o->state == NV3_3D_OPEN && m.quarantines == 1 &&
          !strcmp(m.why, "revoke_idle_failed"));
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == -EIO);                   /* quarantined: still no admission */
    m.idle_fail = 0;
    CHECK(nv3_3d_owner_revoke(o) == 0 && m.idle_calls == idle0 + 2 && o->state == NV3_3D_REVOKED);
    m.reset_fail = 1;
    CHECK(nv3_3d_owner_restore2d(o) == -5 && o->state == NV3_3D_REVOKED && m.reset_calls == 1);
    m.reset_fail = 0;
    used = m.n;
    CHECK(nv3_3d_owner_restore2d(o) == 0 && m.reset_calls == 2 && o->state == NV3_3D_HANDED_BACK);
    const struct nv3_3d_pair expect[] = {{NV3_3D_ROP3, 0xcc}, {NV3_3D_CLIP_TOPLEFT, 0}, {NV3_3D_CLIP_WIDTHHEIGHT, (480u << 16) | 640u},
        {NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF2D_DST}, {NV3_3D_SURFACE_OFFSET, 0}, {NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF2D_SRC},
        {NV3_3D_SURFACE_OFFSET, 0}, {NV3_3D_SET_OBJECT, NV3_3D_OBJ_TRIANGLE}};
    CHECK(m.n - used == sizeof(expect) / sizeof(expect[0]));
    /* the hand-back stream is the last thing written: compare the final eight writes */
    for (unsigned i = 0; i < 8; ++i)
        CHECK(m.writes[m.n - 8 + i].offset == expect[i].offset && m.writes[m.n - 8 + i].value == expect[i].value);
    CHECK(nv3_3d_owner_restore2d(o) == 0 && m.reset_calls == 2);             /* idempotent */
    CHECK(nv3_3d_owner_close(o) == 0 && nv3_3d_owner_close(o) == 0);
    /* hand-back timing: a stuck FIFO fails the canned stream, quarantine, stays revoked */
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g) == 0 && g == 3);
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == 0 && nv3_3d_owner_revoke(o) == 0);
    unsigned q = m.quarantines;
    m.stuck = 1;
    CHECK(nv3_3d_owner_restore2d(o) == -EBUSY && m.quarantines == q + 1 && o->state == NV3_3D_REVOKED);
    m.stuck = 0;
    CHECK(nv3_3d_owner_restore2d(o) == 0 && nv3_3d_owner_close(o) == 0);
    free(o);
}

/* Round 19 (decision 1): a windowed session. The present is composed by the kernel (back plane through the clip into
 * each box), the 2D objects go back to the desktop after a request, and the verifier forgets what the hardware holds. */
static void test_window(void)
{
    struct nv3_3d_layout l;
    struct stream s;
    unsigned g;
    static const int32_t boxes[2][4] = {{100, 50, 300, 250}, {300, 50, 420, 150}};
    static const int32_t wide[1][4] = {{100, 50, 700, 250}};
    nv3_3d_plan(640, 480, 15, 1280, 0, 4u << 20, &l);
    scene(&s, &l);
    struct nv3_3d_owner *o = new_owner();
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g) == 0);
    m.client = 7; m.generation = g;
    /* before any window the screen is whole: the present of a full-screen client is not offered boxes */
    CHECK(nv3_3d_owner_present_window(o, 7, g, boxes, 2, 0, 0) == 0 && m.n == 6 + 5 * 2);              /* whole screen: any boxes */
    CHECK(m.writes[0].offset == NV3_3D_ROP3 && m.writes[2].value == l.front && m.writes[4].value == l.back);
    reset_model(); m.owner = o; m.client = 7; m.generation = g;
    CHECK(nv3_3d_owner_set_window(o, boxes, 2) == 0);
    CHECK(nv3_3d_owner_present_window(o, 7, g, boxes, 2, 0, 0) == 0);
    /* ROP, the two 2D surfaces (screen destination, back source), then clip + blit per box at the box's own position */
    CHECK(m.n == 6 + 10 && m.idle_calls == 1);
    CHECK(m.writes[0].offset == NV3_3D_ROP3 && m.writes[0].value == 0xccu);
    CHECK(m.writes[1].value == NV3_3D_OBJ_SURF2D_DST && m.writes[2].value == l.front);
    CHECK(m.writes[3].value == NV3_3D_OBJ_SURF2D_SRC && m.writes[4].value == l.back && m.writes[5].value == NV3_3D_OBJ_TRIANGLE);
    CHECK(m.writes[6].offset == NV3_3D_CLIP_TOPLEFT && m.writes[6].value == ((50u << 16) | 100u));
    CHECK(m.writes[7].offset == NV3_3D_CLIP_WIDTHHEIGHT && m.writes[7].value == ((200u << 16) | 200u));
    CHECK(m.writes[8].offset == NV3_3D_BLT_SRC && m.writes[8].value == ((50u << 16) | 100u));
    CHECK(m.writes[9].offset == NV3_3D_BLT_DST && m.writes[9].value == ((50u << 16) | 100u));
    CHECK(m.writes[10].offset == NV3_3D_BLT_SIZE && m.writes[10].value == ((200u << 16) | 200u));
    CHECK(m.writes[11].value == ((50u << 16) | 300u) && m.writes[13].value == ((50u << 16) | 300u) && m.writes[15].value == ((100u << 16) | 120u));
    CHECK(o->vstate.surf2d && o->vstate.clip_known && o->vstate.clip_x1 == 300 && o->vstate.clip_x2 == 420);
    /* round 20: the window sits at (100,50): its picture is the back plane's own origin, so the source of each blit is the box
     * minus the origin and the destination stays the box; a source outside the plane is refused whole */
    {
        unsigned at = m.n;
        CHECK(nv3_3d_owner_present_window(o, 7, g, boxes, 2, 100, 50) == 0 && m.n == at + 16);
        CHECK(m.writes[at + 8].offset == NV3_3D_BLT_SRC && m.writes[at + 8].value == 0u);                 /* box 0: (100,50) - (100,50) */
        CHECK(m.writes[at + 9].offset == NV3_3D_BLT_DST && m.writes[at + 9].value == ((50u << 16) | 100u));
        CHECK(m.writes[at + 10].value == ((200u << 16) | 200u));
        CHECK(m.writes[at + 13].value == 200u && m.writes[at + 14].value == ((50u << 16) | 300u));        /* box 1: source (200,0) */
        at = m.n;
        CHECK(nv3_3d_owner_present_window(o, 7, g, boxes, 2, 200, 50) == -EINVAL && m.n == at);           /* source x < 0 */
        CHECK(nv3_3d_owner_present_window(o, 7, g, boxes, 2, 100, 100) == -EINVAL && m.n == at);          /* source y < 0 */
        CHECK(nv3_3d_owner_present_window(o, 7, g, boxes, 2, -300, 0) == -EINVAL && m.n == at);           /* source past the plane */
        CHECK(nv3_3d_owner_present_window(o, 7, g, boxes, 2, 0, -300) == -EINVAL && m.n == at);
    }
    /* a present for boxes the owner was not told (the desktop moved the window meanwhile) is refused whole, nothing written */
    unsigned before = m.n;
    CHECK(nv3_3d_owner_present_window(o, 7, g, wide, 1, 0, 0) == -EINVAL && m.n == before);
    CHECK(nv3_3d_owner_present_window(o, 7, g, boxes, GPUHIST_CLIP_BOXES + 1, 0, 0) == -EINVAL);
    static const int32_t off[1][4] = {{600, 400, 700, 500}}, empty[1][4] = {{10, 10, 10, 20}};
    CHECK(nv3_3d_owner_present_window(o, 7, g, off, 1, 0, 0) == -EINVAL && nv3_3d_owner_present_window(o, 7, g, empty, 1, 0, 0) == -EINVAL);
    CHECK(nv3_3d_owner_present_window(o, 8, g, boxes, 2, 0, 0) == -EPERM && nv3_3d_owner_present_window(o, 7, g + 1, boxes, 2, 0, 0) == -ESTALE);
    CHECK(nv3_3d_owner_present_window(o, 7, g, NULL, 2, 0, 0) == -EINVAL && m.n == before);
    CHECK(nv3_3d_owner_present_window(o, 7, g, NULL, 0, 0, 0) == 0 && m.n == before);                 /* nothing visible: nothing copied */
    CHECK(nv3_3d_owner_present_window(NULL, 7, g, boxes, 2, 0, 0) == -EINVAL);
    /* a client stream in the window: draws in the back buffer are free, a draw on the screen plane is bounded by the boxes */
    scene(&s, &l);
    before = m.n;
    CHECK(nv3_3d_owner_submit(o, 7, g, s.p, s.n) == 0 && m.n == before + s.n);
    /* the 2D objects go back: ROP, full clip, front/front, the upstream re-arm, and the verifier forgets */
    before = m.n;
    unsigned resets = m.reset_calls;
    CHECK(nv3_3d_owner_handback2d(o, 7, g) == 0 && m.n == before + 8 && m.reset_calls == resets + 1);
    CHECK(m.writes[before].offset == NV3_3D_ROP3 && m.writes[before + 1].offset == NV3_3D_CLIP_TOPLEFT &&
          m.writes[before + 2].value == ((480u << 16) | 640u) && m.writes[before + 4].value == l.front && m.writes[before + 6].value == l.front);
    CHECK(!o->vstate.surf3d && !o->vstate.surf2d && !o->vstate.texture && !o->vstate.clip_known && o->binding.clip.active);
    /* so a draw on the screen plane that relies on an earlier clip is refused: the clip must be programmed again */
    struct stream screen; screen.n = 0;
    put(&screen, NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF3D_COLOUR); put(&screen, NV3_3D_SURFACE_OFFSET, l.front);
    put(&screen, NV3_3D_SET_OBJECT, NV3_3D_OBJ_SURF3D_DEPTH); put(&screen, NV3_3D_SURFACE_OFFSET, l.depth);
    put(&screen, NV3_3D_SET_OBJECT, NV3_3D_OBJ_TRIANGLE);
    uint32_t st[6] = {l.texture, 0x22300000u, 0, 0, 0x04481160u, 0x800};
    for (unsigned i = 0; i < 6; ++i) put(&screen, NV3_3D_STATE + 4 * i, st[i]);
    vert(&screen, 0, 150.0f, 100.0f); vert(&screen, 1, 450.0f, 110.0f); vert(&screen, 0x102, 190.0f, 190.0f);
    before = m.n;
    CHECK(nv3_3d_owner_submit(o, 7, g, screen.p, screen.n) == -EINVAL && m.n == before);
    struct stream good = screen; good.n = 0;
    put(&good, NV3_3D_CLIP_TOPLEFT, (60u << 16) | 110u); put(&good, NV3_3D_CLIP_WIDTHHEIGHT, (150u << 16) | 180u);
    memcpy(good.p + good.n, screen.p, screen.n * sizeof(screen.p[0])); good.n += screen.n;
    CHECK(nv3_3d_owner_submit(o, 7, g, good.p, good.n) == 0);
    /* hand-back refusals: wrong client, stale generation, a quarantined engine, a failed re-arm quarantines */
    CHECK(nv3_3d_owner_handback2d(o, 8, g) == -EPERM && nv3_3d_owner_handback2d(o, 7, g + 1) == -ESTALE && nv3_3d_owner_handback2d(NULL, 7, g) == -EINVAL);
    m.reset_fail = 1; CHECK(nv3_3d_owner_handback2d(o, 7, g) == -5 && o->quarantined && !strcmp(m.why, "handback_failed")); m.reset_fail = 0;
    CHECK(nv3_3d_owner_handback2d(o, 7, g) == -EIO && nv3_3d_owner_present_window(o, 7, g, boxes, 2, 0, 0) == -EIO);
    CHECK(nv3_3d_owner_submit_kernel(o, 7, g, s.p, s.n) == -EIO);
    free(o);
    /* a session no stream ever touched has nothing to hand back; kernel streams need pairs */
    o = new_owner();
    CHECK(nv3_3d_owner_open(o, &l, &OPS, 7, &g) == 0 && nv3_3d_owner_handback2d(o, 7, g) == 0 && !m.n && !m.reset_calls);
    CHECK(nv3_3d_owner_submit_kernel(o, 7, g, NULL, 1) == -EINVAL && nv3_3d_owner_submit_kernel(o, 7, g, s.p, 0) == -EINVAL &&
          nv3_3d_owner_submit_kernel(o, 7, g, s.p, NV3_3D_MAX_PAIRS + 1) == -EINVAL && nv3_3d_owner_submit_kernel(NULL, 7, g, s.p, 1) == -EINVAL);
    free(o);
}

int main(void)
{
    test_plan();
    test_open_and_generations();
    test_window();
    test_submit();
    test_revoke_and_handback();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("nv3_3d_owner_test PASS");
    return 0;
}
