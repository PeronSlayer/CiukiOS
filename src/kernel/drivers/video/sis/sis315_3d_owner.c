/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-sis315 rounds 2-3): retained SiS 315/330 3D session. See sis315_3d_owner.h. */
#include "sis315_3d_owner.h"
#include <ciuki/abi.h>

static uint64_t align_up(uint64_t v) { return (v + SIS315_3D_ALIGN - 1u) & ~(uint64_t)(SIS315_3D_ALIGN - 1u); }

int sis315_3d_plan(unsigned chip_class, unsigned width, unsigned height, unsigned bpp, unsigned depth_bpp,
                   unsigned pitch, unsigned front_offset, unsigned free_first, unsigned free_end,
                   unsigned vram_bytes, struct sis315_3d_layout *out)
{
    uint64_t back, depth, depth_pitch, texture;
    if (!out || !vram_bytes || free_first > free_end || free_end > vram_bytes) return -EINVAL;
    if ((chip_class != SIS315_3D_CLASS_325 && chip_class != SIS315_3D_CLASS_330) ||
        (bpp != 16 && bpp != 32) || (depth_bpp != 16 && depth_bpp != 32) || width < 64u || width > 2048u || height < 64u || height > 2048u ||
        pitch < width * (bpp / 8u) || (pitch & 63u) || pitch / 4u > 0xfffu || (front_offset & 15u))
        return -EOPNOTSUPP;
    if ((uint64_t)front_offset + (uint64_t)pitch * height > vram_bytes) return -EINVAL;
    back = align_up(free_first);
    /* Round 3: the back buffer starts a whole number of scanout rows below the front buffer, so
     * the swap is the DDX's own screen-to-screen copy in its framebuffer coordinates
     * (sis315_3d_gl.c present). */
    if (back > front_offset) back = front_offset + ((back - front_offset + pitch - 1u) / pitch) * pitch;
    depth = align_up(back + (uint64_t)pitch * height);
    depth_pitch = align_up((uint64_t)width * (depth_bpp / 8u));
    texture = align_up(depth + depth_pitch * height);
    if (texture + SIS315_3D_MIN_TEXTURE_BYTES > free_end) return -ENOSPC;
    /* The scanout must not lie inside the carved region. */
    if (front_offset < free_end && (uint64_t)front_offset + (uint64_t)pitch * height > back) return -EINVAL;
    *out = (struct sis315_3d_layout){.chip_class = chip_class, .width = width, .height = height,
        .bpp = bpp, .pitch = pitch, .depth_bpp = depth_bpp, .depth_pitch = (unsigned)depth_pitch,
        .front = front_offset, .back = (unsigned)back, .depth = (unsigned)depth, .texture = (unsigned)texture,
        .texture_bytes = (unsigned)(free_end - texture), .vram_bytes = vram_bytes,
        .free_first = free_first, .free_end = free_end, .windowed = 0, .screen = front_offset,
        .screen_bytes = pitch * height};
    return 0;
}

static int overlap(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

int sis315_3d_plan_window(unsigned chip_class, unsigned width, unsigned height, unsigned bpp, unsigned depth_bpp,
                          unsigned screen, unsigned screen_bytes, unsigned free_first, unsigned free_end,
                          unsigned vram_bytes, struct sis315_3d_layout *out)
{
    uint64_t pitch, plane, depth, depth_pitch, texture;
    if (!out || !vram_bytes || free_first > free_end || free_end > vram_bytes || !screen_bytes ||
        (uint64_t)screen + screen_bytes > vram_bytes)
        return -EINVAL;
    if ((chip_class != SIS315_3D_CLASS_325 && chip_class != SIS315_3D_CLASS_330) ||
        (bpp != 16 && bpp != 32) || (depth_bpp != 16 && depth_bpp != 32) || width < 64u || width > 2048u ||
        height < 64u || height > 2048u)
        return -EOPNOTSUPP;
    pitch = align_up((uint64_t)width * (bpp / 8u));
    plane = align_up(free_first);
    depth = align_up(plane + pitch * height);
    depth_pitch = align_up((uint64_t)width * (depth_bpp / 8u));
    texture = align_up(depth + depth_pitch * height);
    if (texture + SIS315_3D_MIN_TEXTURE_BYTES > free_end) return -ENOSPC;
    /* The carved region [plane, free_end) leaves the scanout alone. */
    if (overlap(plane, free_end - plane, screen, screen_bytes)) return -EINVAL;
    *out = (struct sis315_3d_layout){.chip_class = chip_class, .width = width, .height = height,
        .bpp = bpp, .pitch = (unsigned)pitch, .depth_bpp = depth_bpp, .depth_pitch = (unsigned)depth_pitch,
        .front = (unsigned)plane, .back = (unsigned)plane, .depth = (unsigned)depth, .texture = (unsigned)texture,
        .texture_bytes = (unsigned)(free_end - texture), .vram_bytes = vram_bytes,
        .free_first = free_first, .free_end = free_end, .windowed = 1, .screen = screen, .screen_bytes = screen_bytes};
    return 0;
}

void sis315_3d_binding_of(const struct sis315_3d_layout *l, struct sis315_3d_binding *b)
{
    *b = (struct sis315_3d_binding){.chip_class = l->chip_class, .width = l->width, .height = l->height,
        .vram_bytes = l->vram_bytes,
        .colour = {{l->front, l->pitch, l->bpp}, {l->back, l->pitch, l->bpp}},
        .depth = {l->depth, l->depth_pitch, l->depth_bpp}, .texture_offset = l->texture,
        .texture_bytes = l->texture_bytes, .windowed = l->windowed ? 1u : 0u,
        .screen_offset = l->windowed ? l->screen : 0u, .screen_bytes = l->windowed ? l->screen_bytes : 0u};
}

static void clear_session(struct sis315_3d_owner *o)
{
    unsigned last = o->generation > o->last_generation ? o->generation : o->last_generation;
    unsigned char *p = (unsigned char *)o;
    for (unsigned long i = 0; i < sizeof(*o); ++i) p[i] = 0;
    o->last_generation = last;
}

int sis315_3d_owner_open(struct sis315_3d_owner *o, const struct sis315_3d_layout *l,
                         const struct sis315_3d_owner_ops *ops, unsigned client, unsigned *generation)
{
    struct sis315_3d_layout check;
    if (!o || !l || !ops || !client || !generation || !ops->io.queue || !ops->io.idle ||
        !ops->copy_from || !ops->reset_2d || !ops->quarantine || !ops->read)
        return -EINVAL;
    if (o->state != SIS315_3D_CLOSED) return -EBUSY;
    if (l->windowed ? sis315_3d_plan_window(l->chip_class, l->width, l->height, l->bpp, l->depth_bpp, l->screen,
                                            l->screen_bytes, l->free_first, l->free_end, l->vram_bytes, &check)
                    : sis315_3d_plan(l->chip_class, l->width, l->height, l->bpp, l->depth_bpp, l->pitch, l->front,
                                     l->free_first, l->free_end, l->vram_bytes, &check))
        return -EINVAL;
    if (check.back != l->back || check.depth != l->depth || check.texture != l->texture ||
        check.texture_bytes != l->texture_bytes || check.depth_pitch != l->depth_pitch ||
        check.depth_bpp != l->depth_bpp || check.front != l->front || check.pitch != l->pitch ||
        check.windowed != l->windowed || check.screen != l->screen || check.screen_bytes != l->screen_bytes)
        return -EINVAL;
    if (o->last_generation == 0xffffffffu) return -EOVERFLOW;
    clear_session(o);
    o->layout = *l;
    o->ops = *ops;
    o->client = client;
    o->generation = ++o->last_generation;
    sis315_3d_binding_of(l, &o->binding);
    if (!sis315_3d_binding_valid(&o->binding)) { clear_session(o); return -EINVAL; }
    o->state = SIS315_3D_OPEN;
    *generation = o->generation;
    return 0;
}

static void quarantine(struct sis315_3d_owner *o, const char *why)
{
    o->quarantined = 1;
    o->ops.quarantine(o->ops.ctx, why);
}

int sis315_3d_owner_submit(struct sis315_3d_owner *o, unsigned client, unsigned generation,
                           const void *client_words, unsigned words)
{
    int e;
    if (!o) return -EINVAL;
    if (o->state != SIS315_3D_OPEN || generation != o->generation) return -ESTALE;
    if (client != o->client) return -EPERM;
    if (o->quarantined) return -EIO;
    if (o->busy) return -EBUSY;
    if (!client_words || !words || words > SIS315_3D_MAX_WORDS) return -EINVAL;
    o->busy = 1;
    /* One copy into kernel storage; the verified words ARE the executed words. */
    e = o->ops.copy_from(o->ops.ctx, o->stage, client_words, words * (unsigned)sizeof(o->stage[0]));
    if (e) { o->busy = 0; ++o->refusals; return e < 0 ? e : -EFAULT; }
    e = sis315_3d_verify(&o->binding, o->stage, words);
    if (e) { o->busy = 0; ++o->refusals; return -EINVAL; }
    o->engine_touched = 1;
    e = sis315_3d_execute(&o->ops.io, o->stage, words);
    o->busy = 0;
    if (e) {
        ++o->executions_failed;
        quarantine(o, "sis315_3d_execute_failed");
        return -EIO;
    }
    ++o->streams;
    o->words_accepted += words;
    return 0;
}

/* fx-sis315win: see sis315_3d_owner.h. The checks are the per-box admission of the classic owners'
 * present (sis3d.c present_rects, matrox3d.c, the Riva 128's nv3_3d_owner_present_window): a source inside
 * the plane and a destination inside dst, before any access. */
int sis315_3d_owner_present(struct sis315_3d_owner *o, unsigned client, unsigned generation,
                            const struct sis315_3d_surface2d *dst, const uint32_t (*rect)[6], unsigned count)
{
    const struct sis315_3d_layout *l;
    unsigned bytes;
    int e;
    if (!o) return -EINVAL;
    if (o->state != SIS315_3D_OPEN || generation != o->generation) return -ESTALE;
    if (client != o->client) return -EPERM;
    if (o->quarantined) return -EIO;
    if (o->busy) return -EBUSY;
    l = &o->layout;
    bytes = l->bpp / 8u;
    if (!dst || count > SIS315_3D_PRESENT_RECTS || (count && !rect) || !dst->pitch || !dst->width || !dst->height ||
        (uint64_t)dst->width * bytes > dst->pitch ||
        (uint64_t)dst->offset + (uint64_t)dst->pitch * dst->height > l->vram_bytes ||
        overlap(dst->offset, (uint64_t)dst->pitch * dst->height, l->back, (uint64_t)l->pitch * l->height))
        return -EINVAL;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t *r = rect[i];
        if (!r[4] || !r[5] || r[0] > l->width || r[4] > l->width - r[0] || r[1] > l->height || r[5] > l->height - r[1] ||
            r[2] > dst->width || r[4] > dst->width - r[2] || r[3] > dst->height || r[5] > dst->height - r[3])
            return -EINVAL;
    }
    if (count && !o->ops.blit) return -EOPNOTSUPP;
    o->busy = 1;
    e = count ? o->ops.blit(o->ops.ctx, l->back, l->pitch, dst->offset, dst->pitch, l->bpp, rect, count) : 0;
    if (e == -EINVAL || e == -EOPNOTSUPP || e == -EBUSY) { o->busy = 0; return e; }   /* refused, nothing queued */
    if (count) o->engine_touched = 1;
    if (!e && o->engine_touched) e = o->ops.io.idle(o->ops.io.ctx);
    o->busy = 0;
    if (e) {
        ++o->executions_failed;
        quarantine(o, "sis315_3d_present_failed");
        return -EIO;
    }
    return 0;
}

int sis315_3d_owner_revoke(struct sis315_3d_owner *o)
{
    int e;
    if (!o) return -EINVAL;
    if (o->state == SIS315_3D_REVOKED || o->state == SIS315_3D_HANDED_BACK) return 0;
    if (o->state != SIS315_3D_OPEN) return -ESTALE;
    if (o->busy) return -EBUSY;
    o->busy = 1;
    e = o->engine_touched ? o->ops.io.idle(o->ops.io.ctx) : 0;
    o->busy = 0;
    if (e) { quarantine(o, "sis315_3d_revoke_idle_failed"); return e < 0 ? e : -EIO; }
    o->state = SIS315_3D_REVOKED;
    o->generation = 0;
    return 0;
}

/* The class's context initialisation (docs/design/sis315-3d-commands.md Section 6): every 3D
 * word back to the value a fresh context starts from. Kept identical to the encoder's table
 * by the host test (sis315_test.c compares the two). */
static unsigned handback_stream(unsigned chip_class, uint32_t *p)
{
    static const uint16_t regs[] = {
        0x8b64, 0x8b08, 0x8b0c, 0x8b24, 0x8b18, 0x8b20, 0x8b38, 0x8b3c, 0x8b5c, 0x8b60, 0x8d30, 0x8ba0,
        0x8ba4, 0x8ba8, 0x8d34, 0x8d44, 0x8c00, 0x8c04, 0x8c08, 0x8d38, 0x8d48, 0x8c60, 0x8c64, 0x8c68,
        0x8d3c, 0x8d4c, 0x8cc0, 0x8cc4, 0x8cc8, 0x8d40, 0x8d50, 0x9400};
    static const uint32_t values[] = {
        0x60000000, 0xf0030000, 0xffffffff, 0xffffffff, 0x07000000, 0x0c000000, 0x00008000, 0x04000000,
        0x00010001, 0, 0, 0x00030004, 0, 0, 0x60510500, 0x18c6a000, 0x00030000, 0, 0, 0x14515400,
        0x18c6a000, 0x00030000, 0, 0, 0x14515400, 0x18c6a000, 0x00030000, 0, 0, 0x14515400,
        0x18c6a000, 0};
    static const uint16_t tail325_r[] = {0x9404, 0x9a00, 0x9a04, 0x8b90, 0x8b94, 0x8b98};
    static const uint32_t tail325_v[] = {0x0002a808, 0x00004000, 0xfffff000, 0x00f0f0f0, 0x0000f0f0, 0xf1111f1f};
    static const uint16_t tail330_r[] = {0x9404, 0x9a00, 0x9a04, 0x8b90, 0x8b94, 0x8b98, 0x8b9c, 0x8a8c,
                                         0x9900, 0x8e90, 0x8aa4, 0x8d78, 0x8d7c, 0x8d80, 0x994c, 0x9940,
                                         0x9944, 0x9948};
    static const uint32_t tail330_v[] = {0x00135008, 0x00004000, 0xfffff000, 0xfe000000, 0x0000f0f0,
                                         0xf1111f1f, 0xfe000031, 0x40000000, 0, 0xf8000018, 0x0000ffff,
                                         0x3f800000, 0x42800000, 0x3f800000, 0x3f800000, 0x3f800000, 0, 0};
    int c325 = chip_class == SIS315_3D_CLASS_325;
    unsigned n = 0, tails = c325 ? 6u : 18u;
#define W(r, v) do { p[n++] = 0x36800000u | (r); p[n++] = (v); } while (0)
    W(0x8a84, c325 ? 0x04000000u : 0x84060000u);
    W(0x8b00, c325 ? 0x001000a0u : 0x203180a4u);
    W(0x8b04, c325 ? 0x00592140u : 0x06802040u);
    for (unsigned i = 0; i < sizeof regs / sizeof regs[0]; ++i) W(regs[i], values[i]);
    for (unsigned i = 0; i < tails; ++i) W(c325 ? tail325_r[i] : tail330_r[i], c325 ? tail325_v[i] : tail330_v[i]);
    if (c325) for (unsigned i = 0; i < 4; ++i) W(0x8d60, 2u);
    else W(0x8d60, 3u);
    if (c325) { W(0x8b04, 0x00208000u); W(0x8b04, 0u); for (unsigned i = 0; i < 8; ++i) W(0x8b00, 0x40200040u); }
    else { W(0x8b04, 0u); for (unsigned i = 0; i < 4; ++i) W(0x8b00, 0x00200040u); }
    W(0x8b00, 0u);
#undef W
    return n;
}

/* ---- the first-use functional test (round 3) -------------------------------------------- */

struct writer { uint32_t *p; unsigned n, cap; };
static void put(struct writer *w, uint32_t v) { if (w->n < w->cap) w->p[w->n] = v; w->n++; }
static void wr(struct writer *w, unsigned reg, uint32_t v) { put(w, 0x36800000u | reg); put(w, v); }
static void flush3d(struct writer *w, int c325, uint32_t enable, uint32_t state)
{
    if (c325) {
        wr(w, 0x8b04, state | 0x00208000u);
        wr(w, 0x8b04, state);
        for (unsigned i = 0; i < 8; ++i) wr(w, 0x8b00, enable | 0x40200040u);
    } else {
        wr(w, 0x8b04, state);
        for (unsigned i = 0; i < 4; ++i) wr(w, 0x8b00, enable | 0x00200040u);
    }
    wr(w, 0x8b00, enable);
}
static void end3d(struct writer *w, int c325, uint32_t enable, uint32_t state)
{
    if (c325) for (unsigned i = 0; i < 4; ++i) wr(w, 0x8d60, 2);
    else wr(w, 0x8d60, 3);
    flush3d(w, c325, enable, state);
}

#define SELFTEST_FILL_32 0xff0000ffu   /* blue */
#define SELFTEST_FILL_16 0x001fu
#define SELFTEST_DRAW_32 0xffff0000u   /* red */
#define SELFTEST_DRAW_16 0xf800u

/* The spec's encoding of: initialisation; 2D fill of the back buffer's 16x16 top-left square;
 * one triangle (-1,-1) (1,-1) (-1,1), flat red, identity transform, GL viewport
 * (0, height - 16, 16, 16), depth off. The float words are constants of that state (no floating
 * point in the kernel); the host test compares the stream with sdk/mesa-historical/sis315_emit.c
 * for the same state. */
unsigned sis315_3d_selftest_stream(const struct sis315_3d_layout *l, uint32_t *out, unsigned capacity)
{
    static const uint32_t m325[16] = {0x3f000000, 0, 0, 0, 0, 0x3f000000, 0, 0, 0, 0, 0x3f000000, 0,
                                      0x3f000000, 0x3f000000, 0x3f000000, 0x3f800000};
    static const uint32_t m330[16] = {0x3f800000, 0, 0, 0, 0, 0x3f800000, 0, 0, 0, 0, 0x3f000000, 0,
                                      0, 0, 0x3f000000, 0x3f800000};
    static const uint16_t light_r[17] = {0x9a10, 0x9a14, 0x9a18, 0x9a1c, 0x9a20, 0x9a24, 0x9a28, 0x9a2c, 0x9a30,
                                         0x9a34, 0x9a38, 0x9a3c, 0x9a40, 0x9a44, 0x9a48, 0x9a4c, 0x9a50};
    static const uint32_t light_v[17] = {0x434c0000, 0x434c0000, 0x434c0000, 0xff, 0x424c0000, 0x424c0000,
                                         0x424c0000, 0xff, 0, 0, 0, 0xff, 0, 0, 0, 0xff, 0};
    static const uint16_t pre_r[12] = {0x8b90, 0x8b94, 0x8b98, 0x8b9c, 0x8d78, 0x8d7c, 0x8d80, 0x8e90,
                                       0x9900, 0x8ad4, 0x8ad8, 0x8a8c};
    static const uint32_t pre_v[12] = {0xfe000000, 0x0000f0f0, 0xf1111f1f, 0xfe000031, 0x3f800000, 0x42800000,
                                       0x3f800000, 0xf8000018, 0, 0, 0, 0x40000000};
    struct writer w = {out, 0, capacity};
    int c325;
    uint32_t enable, state, zmode, colour;
    if (!l || !out) return 0;
    c325 = l->chip_class == SIS315_3D_CLASS_325;
    w.n = handback_stream(l->chip_class, out);
    if (w.n > capacity) return 0;
    /* Section 7: the fill. */
    put(&w, 0x968A0005u);
    put(&w, 0x62100006u);
    put(&w, 0);
    put(&w, l->back);
    put(&w, (l->height << 16) | l->pitch);
    put(&w, (16u << 16) | 16u);
    put(&w, l->bpp == 32 ? SELFTEST_FILL_32 : SELFTEST_FILL_16);
    put(&w, 0x0000f000u | (l->bpp == 32 ? 0x00020000u : 0x00010000u));
    end3d(&w, c325, 0, 0);
    /* Sections 5-6: the state block of the draw. */
    enable = c325 ? 0x000000a0u : 0x20210084u;
    state = c325 ? 0x02592140u : 0x06802040u;
    zmode = l->depth_bpp == 32 ? (c325 ? 0xf0800000u : 0xf1800000u) : 0xf0000000u;
    if (c325) { wr(&w, 0x8b90, 0x00f0f0f0); wr(&w, 0x8b94, 0x0000f0f0); wr(&w, 0x8b98, 0xf1111f1f); }
    else for (unsigned i = 0; i < 12; ++i) wr(&w, pre_r[i], pre_v[i]);
    wr(&w, 0x8b00, enable);
    wr(&w, 0x8b04, state);
    wr(&w, 0x8ae4, 0);
    wr(&w, 0x8b08, zmode | 0x00030000u | (l->depth_pitch / 4u));
    wr(&w, 0x8b0c, 0xffffffffu);
    wr(&w, 0x8b14, l->depth >> 2);
    wr(&w, 0x8b0c, 0xffffffffu);
    wr(&w, 0x8b18, 0x07000000u);
    wr(&w, 0x8b20, 0x0c000000u | (l->bpp == 32 ? 0x00330000u : 0u) | (l->pitch / 4u));
    wr(&w, 0x8b24, 0xffffffffu);
    wr(&w, 0x8b28, l->back >> 1);
    wr(&w, 0x8b5c, 0x00010001u);
    wr(&w, 0x8b60, 0);
    wr(&w, 0x8b64, 15);
    wr(&w, 0x8b68, 15);
    if (!c325) {
        wr(&w, 0x8d68, 0); wr(&w, 0x8d6c, 0x41700000); wr(&w, 0x8d70, 0); wr(&w, 0x8d74, 0x41700000);
        wr(&w, 0x8a84, 0x84060000);
    } else {
        wr(&w, 0x8a84, 0x04000000);
    }
    wr(&w, 0x8a88, 0x3f800000);
    if (c325) { wr(&w, 0x8d30, 0); wr(&w, 0x8d34, 0x60510500); wr(&w, 0x8d44, 0x18c6a000); }
    else for (unsigned i = 0; i < 8; ++i) wr(&w, 0x8d90 + 4 * i, 0);
    wr(&w, 0x9408, c325 ? 0x41800000u : 0x41000000u);
    wr(&w, 0x940c, c325 ? 0xbf000000u : 0x49400078u);
    wr(&w, 0x9410, c325 ? 0xc1800000u : 0xc1000000u);
    wr(&w, 0x9414, c325 ? 0x4177fe00u : 0x49400078u);
    wr(&w, 0x9418, 0x3f800000);
    wr(&w, 0x941c, 0);
    for (unsigned i = 0; i < 16; ++i) wr(&w, 0x95a0 + 4 * i, c325 ? m325[i] : m330[i]);
    for (unsigned i = 0; i < 12; ++i) wr(&w, 0x95e0 + 4 * i, i % 4 == 0 && i < 12 ? 0x3f800000u : 0u);
    for (unsigned i = 0; i < 9; ++i) wr(&w, 0x9610 + 4 * i, i % 4 == 0 ? 0x3f800000u : 0u);
    for (unsigned i = 0; i < 17; ++i) wr(&w, light_r[i], light_v[i]);
    wr(&w, 0x9400, c325 ? 0x20u : 0u);
    wr(&w, 0x9404, c325 ? 0x0002a808u : 0x00135008u);
    wr(&w, 0x9a00, 0x00004000);
    wr(&w, 0x9a04, 0xfffff000);
    wr(&w, 0x9a54, 0); wr(&w, 0x9a58, 0); wr(&w, 0x9a5c, 0);
    wr(&w, 0x9aa4, 0x3e4cccce); wr(&w, 0x9aa8, 0x3e4cccce); wr(&w, 0x9aac, 0x3e4cccce);
    if (!c325) wr(&w, 0x8a84, 0x84060000);
    wr(&w, 0x8ae8, c325 ? 0x41b06088u : 0x41b02008u);
    if (!c325) wr(&w, 0x8aa8, 0);
    wr(&w, 0x8adc, 0);
    wr(&w, 0x8ae0, 0x00400000);
    wr(&w, 0x8aac, 0xf);
    wr(&w, 0x8ab0, 0x00006210);
    wr(&w, 0x8ab4, 0);
    flush3d(&w, c325, enable, state);
    /* Section 4: three vertices (x, y, z, A8R8G8B8). */
    colour = SELFTEST_DRAW_32;
    put(&w, 0xB68A0000u);
    put(&w, 0x62100000u | 12u);
    put(&w, 0xbf800000u); put(&w, 0xbf800000u); put(&w, 0); put(&w, colour);
    put(&w, 0x3f800000u); put(&w, 0xbf800000u); put(&w, 0); put(&w, colour);
    put(&w, 0xbf800000u); put(&w, 0x3f800000u); put(&w, 0); put(&w, colour);
    end3d(&w, c325, enable, state);
    return w.n <= capacity ? w.n : 0;
}

int sis315_3d_owner_selftest(struct sis315_3d_owner *o)
{
    const struct sis315_3d_layout *l;
    unsigned n, bytes;
    uint32_t inside = 0, outside = 0;
    int e;
    if (!o) return -EINVAL;
    if (o->state != SIS315_3D_OPEN || o->busy || o->streams) return -EBUSY;
    if (o->quarantined) return -EIO;
    l = &o->layout;
    o->busy = 1;
    n = sis315_3d_selftest_stream(l, o->stage, SIS315_3D_MAX_WORDS);
    e = n ? sis315_3d_verify(&o->binding, o->stage, n) : -EINVAL;
    if (e) { o->busy = 0; o->selftest_failed = 1; return -ENODEV; } /* nothing executed */
    o->engine_touched = 1;
    e = sis315_3d_execute(&o->ops.io, o->stage, n);
    o->busy = 0;
    if (e) {
        ++o->executions_failed;
        quarantine(o, "sis315_3d_selftest_hang");
        return -EIO;
    }
    bytes = l->bpp / 8u;
    e = o->ops.read(o->ops.ctx, l->back + 12u * l->pitch + 3u * bytes, bytes, &inside);
    if (!e) e = o->ops.read(o->ops.ctx, l->back + 3u * l->pitch + 12u * bytes, bytes, &outside);
    if (e || inside != (l->bpp == 32 ? SELFTEST_DRAW_32 : SELFTEST_DRAW_16) ||
        outside != (l->bpp == 32 ? SELFTEST_FILL_32 : SELFTEST_FILL_16)) {
        o->selftest_failed = 1;
        return -ENODEV;
    }
    /* fx-sis315win: the present's 2D copy (sis315_3d_owner.h) on pixels this test just drew: the square's
     * top-right 8x8 quarter (all fill colour) onto its bottom-left quarter (all triangle), the destination
     * named through a second base 8 rows down as a present names the scanout. The two pixels that turn from
     * the triangle's colour to the fill colour can only come from this copy; the column right of it keeps
     * the triangle's (the copy's width). */
    if (o->ops.blit) {
        static const uint32_t quarter[1][6] = {{8, 0, 0, 0, 8, 8}};
        uint32_t right = 0;
        const uint32_t fill = l->bpp == 32 ? SELFTEST_FILL_32 : SELFTEST_FILL_16,
                       draw = l->bpp == 32 ? SELFTEST_DRAW_32 : SELFTEST_DRAW_16;
        o->busy = 1;
        e = o->ops.blit(o->ops.ctx, l->back, l->pitch, l->back + 8u * l->pitch, l->pitch, l->bpp, quarter, 1);
        if (e == -EINVAL || e == -EOPNOTSUPP || e == -EBUSY) { o->busy = 0; o->selftest_failed = 1; return -ENODEV; }
        if (!e) e = o->ops.io.idle(o->ops.io.ctx);
        o->busy = 0;
        if (e) {
            ++o->executions_failed;
            quarantine(o, "sis315_3d_selftest_copy_hang");
            return -EIO;
        }
        inside = outside = 0;
        e = o->ops.read(o->ops.ctx, l->back + 12u * l->pitch + 3u * bytes, bytes, &inside);
        if (!e) e = o->ops.read(o->ops.ctx, l->back + 15u * l->pitch + 7u * bytes, bytes, &outside);
        if (!e) e = o->ops.read(o->ops.ctx, l->back + 12u * l->pitch + 8u * bytes, bytes, &right);
        if (e || inside != fill || outside != fill || right != draw) {
            o->selftest_failed = 1;
            return -ENODEV;
        }
    }
    return 0;
}

int sis315_3d_owner_restore2d(struct sis315_3d_owner *o)
{
    unsigned n;
    int e;
    if (!o) return -EINVAL;
    if (o->state == SIS315_3D_HANDED_BACK) return 0;
    if (o->state != SIS315_3D_REVOKED || o->busy) return -EBUSY;
    if (!o->engine_touched) { o->state = SIS315_3D_HANDED_BACK; return 0; }
    o->busy = 1;
    n = handback_stream(o->layout.chip_class, o->stage);
    /* The same grammar a client stream goes through: a defect here is refused, never executed. */
    e = sis315_3d_verify(&o->binding, o->stage, n);
    if (!e) e = sis315_3d_execute(&o->ops.io, o->stage, n);
    if (!e) e = o->ops.reset_2d(o->ops.ctx);
    o->busy = 0;
    if (e) { quarantine(o, "sis315_3d_handback_failed"); return e < 0 ? e : -EIO; }
    o->quarantined = 0;
    o->state = SIS315_3D_HANDED_BACK;
    return 0;
}

int sis315_3d_owner_close(struct sis315_3d_owner *o)
{
    if (!o) return -EINVAL;
    if (o->state == SIS315_3D_CLOSED) return 0;
    if (o->state != SIS315_3D_HANDED_BACK || o->busy) return -EBUSY;
    clear_session(o);
    return 0;
}
