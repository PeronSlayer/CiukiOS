/* SPDX-License-Identifier: MIT
 * Trident 3D owner (round 18): partition, kernel binding, providers, pool budget. See trident_3d_owner.h. */
#include "trident_3d_owner.h"
#include "dma_pool.h"
#include "trident_xp_verify.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>

int gpuhist_trident_3d_layout(const struct gpuhist_dri_physical *p, struct gpuhist_trident_layout *out, bool *xp_out)
{
    if (!p || !out || !xp_out) return -EINVAL;
    const bool blade = gpuhist_trident_blade_engine(p->device), xp = gpuhist_trident_xp_engine(p->device);
    if (!blade && !xp) return -EOPNOTSUPP;
    if ((p->bpp != 16 && p->bpp != 32) || !p->width || !p->pitch || p->pitch % (p->bpp / 8u) || !p->generation)
        return -EINVAL;
    /* The engines' grammars: Blade destination pitch in eight-pixel groups below 4096 pixels, bases in
     * eight-byte units; XP pitch in 16-byte units up to 8192 bytes, bases 16-byte aligned, 2047 x 2047. */
    const unsigned cpp = p->bpp / 8u, pixels = p->pitch / cpp;
    if (blade && ((pixels & 7u) || pixels > 4088)) return -EOPNOTSUPP;
    if (xp && ((p->pitch & 15u) || p->pitch > 8192 || p->width > 2047 || p->height > 2047)) return -EOPNOTSUPP;
    unsigned range = p->framebuffer_bytes < GPUHIST_TRIDENT_3D_RANGE ? p->framebuffer_bytes : GPUHIST_TRIDENT_3D_RANGE;
    struct gpuhist_trident_plan_request r = {.vram_bytes = range,
        .display_width = pixels, .virtual_y = p->height, .bpp = p->bpp, .visible_bytes = p->visible_bytes};
    struct gpuhist_trident_layout l;
    int e = gpuhist_trident_layout_plan(&r, &l);
    if (e) return e;
    const unsigned align = xp ? 16u : 8u;
    if ((l.back & (align - 1u)) || (l.depth & (align - 1u))) return -EOPNOTSUPP;
    /* fx-tridentxp round 5: the XP texture unit is admitted (trident_xp_verify.c); both engines get the heap */
    *out = l;
    *xp_out = xp;
    return 0;
}

int gpuhist_trident_3d_plan(struct gpuhist_trident_3d *s, const struct gpuhist_dri_physical *p)
{
    if (!s || !p || s->planned || s->pinned != s->unpinned) return -EINVAL;
    struct gpuhist_trident_layout l;
    bool xp = false;
    int e = gpuhist_trident_3d_layout(p, &l, &xp);
    if (e) return e;
    memset(s, 0, sizeof(*s));
    s->physical = *p;
    s->layout = l;
    s->generation = p->generation;
    s->xp = xp;
    s->xp_shift = p->revision < 0x10 ? 13u : 10u;
    s->xp_agp = 0;
    s->planned = true;
    return 0;
}

int gpuhist_trident_3d_binding(struct gpuhist_trident_3d *s, unsigned owner, unsigned generation, bool back,
                               struct gpuhist_trident_binding *out)
{
    if (!s || !out) return -EINVAL;
    if (!s->planned || !owner || !generation) return -EINVAL;
    if (generation != s->generation) return -EACCES;
    const struct gpuhist_dri_physical *p = &s->physical;
    const unsigned plane = s->layout.buffer_bytes;
    struct gpuhist_trident_surface front = {.owner = owner, .generation = generation, .offset = 0,
        .bytes = p->pitch * p->height, .pitch = s->layout.pitch, .cpp = s->layout.cpp};
    struct gpuhist_trident_surface back_plane = {.owner = owner, .generation = generation,
        .offset = s->layout.back, .bytes = plane, .pitch = s->layout.pitch, .cpp = s->layout.cpp};
    struct gpuhist_trident_surface depth = {.owner = owner, .generation = generation, .offset = s->layout.depth,
        .bytes = plane, .pitch = s->layout.pitch, .cpp = s->layout.cpp};
    struct gpuhist_trident_surface texture = {0};
    if (s->layout.texture_bytes)   /* round 5: Blade and XP texture units */
        texture = (struct gpuhist_trident_surface){.owner = owner, .generation = generation,
            .offset = s->layout.texture, .bytes = s->layout.texture_bytes, .pitch = 0, .cpp = 0};
    *out = (struct gpuhist_trident_binding){.owner = owner, .generation = generation, .device = p->device,
        .width = p->width, .height = p->height, .framebuffer_bytes = p->framebuffer_bytes,
        .x1 = 0, .y1 = 0, .x2 = p->width, .y2 = p->height, .colour = back ? back_plane : front, .depth = depth,
        .texture = texture, .back = back ? (struct gpuhist_trident_surface){0} : back_plane, .clip = s->clip};
    ++s->bindings;
    return 0;
}

static int pin_resources(void *ctx, unsigned owner, unsigned generation, const uint32_t *words, unsigned count,
                         const void *sarea, unsigned bytes, void **pin)
{
    struct gpuhist_trident_3d *s = ctx;
    (void)words; (void)count; (void)sarea; (void)bytes;
    if (!s || !pin) return -EINVAL;
    *pin = NULL;
    if (!s->planned) return -EINVAL;
    struct gpuhist_trident_3d_pin *slot = NULL;
    for (unsigned i = 0; i < GPUHIST_TRIDENT_3D_PINS && !slot; ++i) if (!s->pins[i].used) slot = &s->pins[i];
    if (!slot) return -EBUSY;
    *slot = (struct gpuhist_trident_3d_pin){.used = true, .serial = ++s->serial, .owner = owner, .generation = generation};
    ++s->pinned;
    *pin = slot;                                  /* retained even when refused (core contract) */
    return owner && generation == s->generation ? 0 : -EACCES;
}

static int unpin_resources(void *ctx, void *pin)
{
    struct gpuhist_trident_3d *s = ctx;
    if (!s) return -EINVAL;
    for (unsigned i = 0; i < GPUHIST_TRIDENT_3D_PINS; ++i)
        if (pin == &s->pins[i] && s->pins[i].used) {
            memset(&s->pins[i], 0, sizeof(s->pins[i]));
            ++s->unpinned;
            return 0;
        }
    return -EINVAL;
}

/* The full grammar over the core's immutable copy (dri1_dma_prepare), against the kernel's binding of the
 * authenticated owner/generation; the submission verifies the same copy again before its first write. Blade
 * engine: whole (register, value, width) pairs; XP engine: command-DMA words. */
static int verify(void *ctx, unsigned owner, unsigned generation, const uint32_t *words, unsigned count,
                  const void *sarea, unsigned bytes)
{
    struct gpuhist_trident_3d *s = ctx;
    struct gpuhist_trident_binding b;
    (void)sarea; (void)bytes;
    if (!s || !words || !count) return -EINVAL;
    int e = gpuhist_trident_3d_binding(s, owner, generation, false, &b);
    if (e) return e;
    if (s->xp) e = gpuhist_trident_xp_verify(&b, words, count);
    else e = count % 3u ? -EINVAL : gpuhist_trident_verify(&b, (const struct gpuhist_trident_pair *)words, count / 3u);
    if (e) ++s->refused; else ++s->verified;
    return e;
}

static int revoke(void *ctx, unsigned owner)
{
    struct gpuhist_trident_3d *s = ctx;
    if (!s) return -EINVAL;
    int e = gpuhist_dri_alias_revoke(&s->aliases, owner);
    if (!e) ++s->revoked;
    return e;
}

void gpuhist_trident_3d_providers(struct gpuhist_trident_3d *s, struct dri1_dma_platform *hw)
{
    hw->ctx = s;
    hw->verify = verify;
    hw->revoke = revoke;
    hw->pin_resources = pin_resources;
    hw->unpin_resources = unpin_resources;
}

int gpuhist_trident_3d_set_window(struct gpuhist_trident_3d *s, const int32_t (*boxes)[4], unsigned count)
{
    if (!s || !s->planned) return -EINVAL;
    if (s->pinned != s->unpinned) return -EBUSY;
    return gpuhist_clip_load(&s->clip, boxes, count, s->physical.width, s->physical.height);
}

void gpuhist_trident_3d_set_fullscreen(struct gpuhist_trident_3d *s)
{
    if (s && s->pinned == s->unpinned) memset(&s->clip, 0, sizeof(s->clip));
}

int gpuhist_trident_3d_alias_add(struct gpuhist_trident_3d *s, unsigned owner)
{ return s ? gpuhist_dri_alias_add(&s->aliases, owner) : -EINVAL; }
int gpuhist_trident_3d_alias_remove(struct gpuhist_trident_3d *s, unsigned owner)
{ return s ? gpuhist_dri_alias_remove(&s->aliases, owner) : -EINVAL; }

int gpuhist_trident_3d_release(struct gpuhist_trident_3d *s)
{
    if (!s) return -EINVAL;
    if (s->pinned != s->unpinned || !gpuhist_dri_alias_empty(&s->aliases)) return -EBUSY;
    memset(s, 0, sizeof(*s));
    return 0;
}

size_t gpuhist_trident_3d_budget(unsigned buffers, unsigned bytes)
{
    if (!buffers || buffers > DRI1_DMA_MAX_BUFFERS || (bytes != 4096 && bytes != DRI1_DMA_MAX_BYTES)) return 0;
    size_t parts[3] = {gpuhist_dma_pool_charge(DRI1_DMA_MAX_SAREA, 4096, false),
                       (size_t)(buffers + 1) * gpuhist_dma_pool_charge(bytes, bytes, true),
                       (size_t)buffers * gpuhist_dma_pool_charge(bytes, 4, false)};
    size_t total = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!parts[i] || parts[i] > SIZE_MAX - total) return 0;
        total += parts[i];
    }
    return total;
}
