/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-sis315 round 2): retained SiS 315/330 3D session. See sis315_3d_owner.h. */
#include "sis315_3d_owner.h"
#include <ciuki/abi.h>

static uint64_t align_up(uint64_t v) { return (v + SIS315_3D_ALIGN - 1u) & ~(uint64_t)(SIS315_3D_ALIGN - 1u); }

int sis315_3d_plan(unsigned chip_class, unsigned width, unsigned height, unsigned bpp,
                   unsigned pitch, unsigned front_offset, unsigned free_first, unsigned free_end,
                   unsigned vram_bytes, struct sis315_3d_layout *out)
{
    uint64_t back, depth, depth_pitch, texture;
    if (!out || !vram_bytes || free_first > free_end || free_end > vram_bytes) return -EINVAL;
    if ((chip_class != SIS315_3D_CLASS_325 && chip_class != SIS315_3D_CLASS_330) ||
        (bpp != 16 && bpp != 32) || width < 64u || width > 2048u || height < 64u || height > 2048u ||
        pitch < width * (bpp / 8u) || (pitch & 63u) || pitch / 4u > 0xfffu || (front_offset & 15u))
        return -EOPNOTSUPP;
    if ((uint64_t)front_offset + (uint64_t)pitch * height > vram_bytes) return -EINVAL;
    depth_pitch = align_up((uint64_t)width * 2u);
    back = align_up(free_first);
    depth = align_up(back + (uint64_t)pitch * height);
    texture = align_up(depth + depth_pitch * height);
    if (texture + SIS315_3D_MIN_TEXTURE_BYTES > free_end) return -ENOSPC;
    /* The scanout must not lie inside the carved region. */
    if (front_offset < free_end && (uint64_t)front_offset + (uint64_t)pitch * height > back) return -EINVAL;
    *out = (struct sis315_3d_layout){.chip_class = chip_class, .width = width, .height = height,
        .bpp = bpp, .pitch = pitch, .depth_pitch = (unsigned)depth_pitch, .front = front_offset,
        .back = (unsigned)back, .depth = (unsigned)depth, .texture = (unsigned)texture,
        .texture_bytes = (unsigned)(free_end - texture), .vram_bytes = vram_bytes,
        .free_first = free_first, .free_end = free_end};
    return 0;
}

void sis315_3d_binding_of(const struct sis315_3d_layout *l, struct sis315_3d_binding *b)
{
    *b = (struct sis315_3d_binding){.chip_class = l->chip_class, .width = l->width, .height = l->height,
        .vram_bytes = l->vram_bytes,
        .colour = {{l->front, l->pitch, l->bpp}, {l->back, l->pitch, l->bpp}},
        .depth = {l->depth, l->depth_pitch, 16}, .texture_offset = l->texture,
        .texture_bytes = l->texture_bytes};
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
        !ops->copy_from || !ops->reset_2d || !ops->quarantine)
        return -EINVAL;
    if (o->state != SIS315_3D_CLOSED) return -EBUSY;
    if (sis315_3d_plan(l->chip_class, l->width, l->height, l->bpp, l->pitch, l->front, l->free_first,
                       l->free_end, l->vram_bytes, &check))
        return -EINVAL;
    if (check.back != l->back || check.depth != l->depth || check.texture != l->texture ||
        check.texture_bytes != l->texture_bytes || check.depth_pitch != l->depth_pitch)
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
