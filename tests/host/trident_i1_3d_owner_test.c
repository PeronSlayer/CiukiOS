/* SPDX-License-Identifier: MIT
 * Retained CyberBlade i1 3D session (trident/i1_3d.c) on the host: layout
 * planning, ownership, whole-stream verification against a kernel-built
 * binding, record-ordered execution with the independent chip model behind
 * the abstract register I/O, bounded plane transfers, revoke and 2D hand-back.
 * No hardware, kernel mapping or owner reservation is exercised. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/trident/i1_3d.h"
#include "../../sdk/mesa-historical/trident_render.h"
#include "gpuhist_trident_i1model.h"

#define VRAM (8u << 20)
static struct env {
    struct i1m chip;
    unsigned char *vram;
    uint64_t now;
    unsigned writes, reads, idles, restores, quarantines, copy_fault, busy_forever, idle_fault, restore_fault;
    const void *scope; unsigned scope_bytes;
    char why[32];
} e;
static int io_read(void *c, unsigned off, uint32_t *v)
{
    (void)c; ++e.reads; e.now += 1;
    assert(off == 0x2120);
    *v = e.busy_forever ? 0x02000000u : 0;
    return 0;
}
static int io_write(void *c, unsigned off, uint32_t v)
{
    (void)c; ++e.writes;
    i1m_write(&e.chip, off, v);
    return 0;
}
static uint64_t io_now(void *c) { (void)c; return e.now; }
static int io_idle(void *c) { (void)c; ++e.idles; return e.idle_fault ? -EBUSY : 0; }
static int copy_from(void *c, void *kernel, const void *client, unsigned bytes)
{
    (void)c;
    if (e.copy_fault) return -EFAULT;
    if (!e.scope || client != e.scope || bytes > e.scope_bytes) return -EFAULT;
    memcpy(kernel, client, bytes);
    return 0;
}
static int vram_copy(void *c, unsigned off, void *buffer, unsigned bytes, bool write)
{
    (void)c;
    if ((uint64_t)off + bytes > VRAM) return -EFAULT;
    if (write) memcpy(e.vram + off, buffer, bytes); else memcpy(buffer, e.vram + off, bytes);
    return 0;
}
static int restore2d(void *c) { (void)c; ++e.restores; return e.restore_fault ? -EIO : 0; }
static void quarantine(void *c, const char *why) { (void)c; ++e.quarantines; strncpy(e.why, why, 31); }
static struct tri1_ops ops(void)
{
    return (struct tri1_ops){.io = {.read32 = io_read, .write32 = io_write, .now_us = io_now, .idle = io_idle},
        .copy_from = copy_from, .vram = vram_copy, .restore2d = restore2d, .quarantine = quarantine};
}
static void reset(void)
{
    free(e.vram);
    memset(&e, 0, sizeof(e));
    e.vram = calloc(1, VRAM);
    assert(e.vram);
    e.chip.vram = e.vram; e.chip.vram_bytes = VRAM;
}
static struct gpuhist_trident_target target(const struct tri1_layout *l, unsigned buffer)
{
    return (struct gpuhist_trident_target){.device = l->device, .width = l->width, .height = l->height,
        .pitch_pixels = l->pitch / l->cpp, .cpp = l->cpp, .offset = buffer ? l->back : l->front,
        .depth_offset = l->depth, .depth_pitch_pixels = l->depth_pitch / l->depth_cpp,
        .depth_cpp = l->depth_cpp, .texture_offset = l->texture, .texture_bytes = l->texture_bytes,
        .framebuffer_bytes = l->vram_bytes, .x2 = l->width, .y2 = l->height};
}
static struct gpuhist_trident_scene_vertex V(float x, float y, float z, uint32_t c)
{
    return (struct gpuhist_trident_scene_vertex){.x = x, .y = y, .z = z, .argb = c, .w = 1};
}
static unsigned build(const struct tri1_layout *l, unsigned buffer, const struct gpuhist_trident_i1_state *st,
                      const struct gpuhist_trident_scene_vertex v[3], struct gpuhist_trident_pair *out)
{
    struct gpuhist_trident_target t = target(l, buffer);
    struct gpuhist_pair p[64];
    int n = gpuhist_trident_i1_scene_packet(&t, st, v, p, 64);
    assert(n > 0);
    for (int i = 0; i < n; ++i) out[i] = (struct gpuhist_trident_pair){p[i].reg, p[i].value, p[i].width};
    return (unsigned)n;
}
static uint32_t px(const struct tri1_layout *l, unsigned buffer, unsigned x, unsigned y)
{
    uint32_t v;
    memcpy(&v, e.vram + (buffer ? l->back : l->front) + y * l->pitch + x * 4, 4);
    return v;
}
static int submit(struct tri1_owner *o, unsigned client, unsigned gen, const void *pairs, unsigned n)
{
    e.scope = pairs; e.scope_bytes = n * sizeof(struct gpuhist_trident_pair);
    return tri1_submit(o, client, gen, pairs, n);
}

static void plan_tests(void)
{
    struct tri1_layout l;
    assert(!tri1_plan(640, 480, 4, 2560, 0, VRAM, &l));
    assert(l.front == 0 && l.back == 1228800 && l.depth == 2457600 && l.depth_cpp == 4 &&
           l.texture == 3686400 && l.texture_bytes == VRAM - 4096 - 3686400);
    assert(!(l.back & 4095) && !(l.depth & 4095) && !(l.texture & 4095));
    assert(!tri1_plan(640, 480, 2, 1280, 0, VRAM, &l) && l.depth_cpp == 4);
    /* Tight VRAM: 16-bit Z instead of 24, then refusal. */
    assert(!tri1_plan(1024, 768, 4, 4096, 0, 16u << 20, &l) && l.depth_cpp == 4);
    assert(!tri1_plan(1024, 768, 4, 4096, 0, 17u << 20 >> 1, &l) && l.depth_cpp == 2);
    assert(tri1_plan(1024, 768, 4, 4096, 0, 7u << 20, &l) == -ENOSPC);
    assert(tri1_plan(640, 480, 3, 1920, 0, VRAM, &l) == -EOPNOTSUPP);
    assert(tri1_plan(160, 100, 4, 640, 0, VRAM, &l) == -EOPNOTSUPP);
    assert(tri1_plan(640, 480, 4, 2564, 0, VRAM, &l) == -EOPNOTSUPP);   /* not whole 8-pixel groups */
    assert(tri1_plan(640, 480, 4, 2560, 4, VRAM, &l) == -EOPNOTSUPP);   /* front not qword aligned */
    assert(tri1_plan(640, 480, 4, 2560, 0x800000, VRAM, &l) == -EOPNOTSUPP);
    assert(tri1_plan(640, 480, 4, 2560, 0, 4096, &l) == -EINVAL);
    assert(tri1_plan(640, 480, 4, 2560, 0, VRAM + 1, &l) == -EINVAL);
    assert(tri1_plan(640, 480, 4, 2560, 0, VRAM, NULL) == -EINVAL);
    /* Surfaces must start below the engine's 8 MiB base range. */
    assert(tri1_plan(2048, 1536, 4, 8192, 0, 64u << 20, &l) == -EOPNOTSUPP);
    puts("i1 3D layout: front/back/depth/texture partition, Z24 then Z16, alignment, base-range and mode refusals PASS");
}

static void session_tests(void)
{
    struct tri1_layout l;
    assert(!tri1_plan(640, 480, 4, 2560, 0, VRAM, &l));
    struct tri1_owner *o = calloc(1, sizeof(*o));
    assert(o);
    reset();
    struct tri1_ops good = ops();
    unsigned gen = 0;
    assert(tri1_open(o, &l, &good, 9, &gen) == -EINVAL);     /* no device stamped */
    l.device = 0x9910;
    assert(tri1_open(o, &l, &good, 9, &gen) == -EINVAL);     /* XP engine: not this grammar */
    l.device = 0x8500;
    struct tri1_layout bad = l; ++bad.back;
    assert(tri1_open(o, &bad, &good, 9, &gen) == -EINVAL);   /* not the planner's layout */
    struct tri1_ops partial = good; partial.vram = NULL;
    assert(tri1_open(o, &l, &partial, 9, &gen) == -EINVAL);
    assert(tri1_open(o, &l, &good, 0, &gen) == -EINVAL);
    assert(!tri1_open(o, &l, &good, 9, &gen) && gen == 1 && o->state == TRI1_OPEN);
    assert(tri1_open(o, &l, &good, 9, &gen) == -EBUSY);
    struct gpuhist_trident_pair p[128];
    struct gpuhist_trident_scene_vertex v[3] = {V(4, 4, .5f, 0xff804040), V(40, 4, .5f, 0xff406040), V(4, 40, .5f, 0xff404080)};
    struct gpuhist_trident_i1_state st = {.z_test = 1, .z_write = 1, .z_function = TRIDENT_Z_LESS};
    unsigned n = build(&l, 0, &st, v, p);
    /* Z buffer cleared through the owner's own transfer (a plane write). */
    {
        uint32_t clear[1024];
        for (unsigned i = 0; i < 1024; ++i) clear[i] = 0xffffff;
        for (unsigned at = 0; at < l.depth_pitch * l.height; at += sizeof(clear)) {
            unsigned chunk = l.depth_pitch * l.height - at < sizeof(clear) ? l.depth_pitch * l.height - at : sizeof(clear);
            assert(!tri1_transfer(o, 9, gen, TRI1_DEPTH, at, clear, chunk, true));
        }
    }
    /* Ownership: wrong client, wrong generation. */
    assert(submit(o, 8, gen, p, n) == -EPERM);
    assert(submit(o, 9, gen + 1, p, n) == -ESTALE);
    assert(!e.writes);
    /* Bad arguments. */
    assert(tri1_submit(o, 9, gen, NULL, n) == -EINVAL && tri1_submit(o, 9, gen, p, 0) == -EINVAL &&
           tri1_submit(o, 9, gen, p, GPUHIST_TRIDENT_MAX_PAIRS + 1) == -EINVAL);
    /* Copy fault: nothing verified or written. */
    e.copy_fault = 1; assert(submit(o, 9, gen, p, n) == -EFAULT); e.copy_fault = 0;
    assert(!e.writes);
    /* A hostile last pair refuses the whole stream: not a single write. */
    struct gpuhist_trident_pair two[128];
    memcpy(two, p, n * sizeof(*p)); memcpy(two + n, p, n * sizeof(*p));
    two[2 * n - 1].reg += 4;
    unsigned refusals = o->refusals;
    assert(submit(o, 9, gen, two, 2 * n) == -EINVAL && !e.writes && o->refusals == refusals + 1);
    /* The front buffer draw lands, with Z, in the front plane only. */
    assert(!submit(o, 9, gen, p, n));
    assert(e.writes == n && e.idles == 2); /* one drain per record plus the final proof */
    assert((px(&l, 0, 8, 8) >> 16 & 255) > 100 && !px(&l, 1, 8, 8));
    /* The back buffer through the binding's second target (the shared Z buffer
     * already holds this depth: LEQUAL). */
    st.z_function = TRIDENT_Z_LEQUAL;
    n = build(&l, 1, &st, v, p);
    assert(!submit(o, 9, gen, p, n));
    assert(px(&l, 1, 8, 8) != 0);
    /* A destination that is neither colour surface is refused. */
    p[0].value ^= 0x100;
    assert(submit(o, 9, gen, p, n) == -EINVAL);
    /* Texture upload through the owner, then a textured draw. */
    uint32_t texels[4] = {0xffff0000u, 0xff00ff00u, 0xff0000ffu, 0xffffff00u};
    assert(!tri1_transfer(o, 9, gen, TRI1_TEXTURE, 0, texels, sizeof(texels), true)); /* row 0 */
    /* 2x2 texture, rows are 8-byte aligned; texel row 1 follows at +8 */
    assert(!tri1_transfer(o, 9, gen, TRI1_TEXTURE, 8, texels + 2, 8, true));
    struct gpuhist_trident_i1_state tex = {.texture = 1, .tex = {.log2_width = 1, .log2_height = 1,
        .texel_format = TRIDENT_TEXEL_8888, .wrap_u = TRIDENT_CLAMP, .wrap_v = TRIDENT_CLAMP,
        .constant_alpha = 255, .colour_function = TRIDENT_TEXFN_TEXEL, .alpha_function = TRIDENT_TEXFN_TEXEL,
        .base = {l.texture}}};
    struct gpuhist_trident_scene_vertex tv[3] = {V(100, 100, 0, 0xffffffffu), V(140, 100, 0, 0xffffffffu), V(100, 140, 0, 0xffffffffu)};
    tv[1].u = 2; tv[2].v = 2;
    n = build(&l, 0, &tex, tv, p);
    assert(!submit(o, 9, gen, p, n));
    assert(px(&l, 0, 105, 105) == texels[0] && px(&l, 0, 125, 105) == texels[1] && px(&l, 0, 105, 125) == texels[2]);
    uint32_t read[4] = {0};
    assert(!tri1_transfer(o, 9, gen, TRI1_TEXTURE, 0, read, 16, false) && !memcmp(read, texels, 16));
    /* Plane bounds and chunk limits. */
    uint32_t tmp[4];
    assert(tri1_transfer(o, 9, gen, TRI1_TEXTURE, l.texture_bytes - 15, tmp, 16, true) == -EINVAL);
    assert(!tri1_transfer(o, 9, gen, TRI1_TEXTURE, l.texture_bytes - 16, tmp, 16, true));
    assert(tri1_transfer(o, 9, gen, 9, 0, tmp, 16, true) == -EINVAL);
    assert(tri1_transfer(o, 9, gen, TRI1_FRONT, 0, tmp, 0, true) == -EINVAL);
    assert(tri1_transfer(o, 9, gen, TRI1_FRONT, UINT32_MAX, tmp, 16, true) == -EINVAL);
    assert(tri1_transfer(o, 8, gen, TRI1_FRONT, 0, tmp, 16, true) == -EPERM);
    assert(tri1_transfer(o, 9, gen, TRI1_FRONT, 0, tmp, TRI1_MAX_TRANSFER + 1, true) == -EINVAL);
    assert(!tri1_idle(o, 9, gen) && tri1_idle(o, 9, gen + 1) == -ESTALE);
    /* A stall mid-stream quarantines the session; nothing else is admitted. */
    n = build(&l, 0, &st, v, p);
    e.busy_forever = 1; unsigned before = e.writes;
    assert(submit(o, 9, gen, p, n) == -EBUSY && e.writes == before && o->quarantined);
    assert(!strcmp(e.why, "engine_timeout"));
    e.busy_forever = 0;
    assert(submit(o, 9, gen, p, n) == -EIO && tri1_idle(o, 9, gen) == -EIO);
    /* Revoke proves idle, ends the generation; a stale idle failure keeps it retryable. */
    e.idle_fault = 1;
    assert(tri1_revoke(o) == -EBUSY && o->state == TRI1_OPEN);
    e.idle_fault = 0;
    assert(!tri1_revoke(o) && o->state == TRI1_REVOKED && !o->generation);
    assert(submit(o, 9, gen, p, n) == -ESTALE);
    assert(!tri1_restore2d(o) && e.restores == 1 && !o->quarantined && o->state == TRI1_HANDED_BACK);
    assert(!tri1_close(o) && o->state == TRI1_CLOSED);
    free(o);
    puts("i1 3D session: ownership, copied whole-stream verification, front/back/Z/texture draws, plane transfers, stall quarantine, revoke PASS");
}

static void handback_tests(void)
{
    struct tri1_layout l;
    assert(!tri1_plan(640, 480, 2, 1280, 0, VRAM, &l));
    l.device = 0x9880; /* Blade3D: the same engine and grammar (round 2) */
    struct tri1_owner *o = calloc(1, sizeof(*o));
    reset();
    struct tri1_ops good = ops();
    unsigned gen;
    /* No engine write: nothing to hand back. */
    assert(!tri1_open(o, &l, &good, 3, &gen));
    assert(tri1_close(o) == -EBUSY);
    assert(tri1_restore2d(o) == -EBUSY);
    assert(!tri1_revoke(o) && !tri1_revoke(o));
    assert(!tri1_restore2d(o) && !e.restores && o->state == TRI1_HANDED_BACK);
    assert(!tri1_close(o) && o->state == TRI1_CLOSED && o->last_generation == 1);
    /* A drawn session re-arms the 2D engine; a failed re-arm quarantines and retries. */
    assert(!tri1_open(o, &l, &good, 3, &gen) && gen == 2);
    struct gpuhist_trident_pair p[64];
    struct gpuhist_trident_scene_vertex v[3] = {V(4, 4, 0, 0xff804040), V(40, 4, 0, 0xff406040), V(4, 40, 0, 0xff404080)};
    struct gpuhist_trident_i1_state st = {0};
    unsigned n = build(&l, 0, &st, v, p);
    assert(n == 15 && !submit(o, 3, gen, p, n)); /* a plain colour record is the legacy 15-pair grammar */
    assert(!tri1_revoke(o));
    e.restore_fault = 1;
    assert(tri1_restore2d(o) == -EIO && o->state == TRI1_REVOKED && o->quarantined);
    assert(tri1_close(o) == -EBUSY);
    e.restore_fault = 0;
    assert(!tri1_restore2d(o) && e.restores == 2 && !o->quarantined && o->state == TRI1_HANDED_BACK);
    assert(!tri1_close(o));
    /* Generations never repeat. */
    assert(!tri1_open(o, &l, &good, 3, &gen) && gen == 3);
    free(o);
    puts("i1 3D hand-back: idle proof, 2D re-arm, failed re-arm quarantine and retry, close only when handed back, monotonic generations PASS");
}

int main(void)
{
    plan_tests();
    session_tests();
    handback_tests();
    return 0;
}
