/* SPDX-License-Identifier: MIT
 * ViRGE 3D owner: partition, pins, verify/revoke providers and pool budget (round 18).
 * The verifier input is built here from kernel facts only; nothing in a command copy or a SAREA snapshot
 * names a surface except the choice between the two the owner pins (front or back, by the dest_base word,
 * and only those two offsets are accepted). */
#include "s3v_3d_owner.h"
#include "dma_pool.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>

#define HDR_STATE ((0xb4d4u << 14) | 12u)
#define HDR_CMD ((0xb500u << 14) | 1u)  /* a record of the 3D command register alone (CMDCHANGE) */
#define HDR_LINE_STATE ((0xb0d4u << 14) | 12u)
#define HDR_SWAP ((0xa4d4u << 14) | 15u) /* the kernel-composed BitBLT packet (s3v_verify.c) */

int gpuhist_s3v_3d_plan(struct gpuhist_s3v_3d *s, const struct gpuhist_dri_physical *p, unsigned texture_bytes)
{
    if (!s || !p) return -EINVAL;
    if (s->planned || s->current || s->pinned != s->unpinned) return -EINVAL;
    if (p->device != 0x5631) return -ENODEV;
    /* 15 or 16 bits per pixel are the same two bytes of ZRGB1555 (DB019-B DEST FORMAT 001) */
    if (p->bpp != 15 && p->bpp != 16) return -EINVAL;
    struct gpuhist_s3v_plan_request r = {.vram_bytes = p->framebuffer_bytes, .width = p->width,
        .height = p->height, .pitch = p->pitch, .cpp = 2, .texture_bytes = texture_bytes};
    struct gpuhist_s3v_layout l;
    int e = gpuhist_s3v_layout_plan(&r, &l);
    if (e) return e;
    unsigned buffer = gpuhist_s3v_layout_buffer_bytes(p->pitch, p->height);
    if (!buffer || !p->generation || (uint64_t)p->pitch * p->height > p->visible_bytes) return -EINVAL;
    memset(s, 0, sizeof(*s));
    s->physical = *p;
    s->layout = l;
    s->buffer_bytes = buffer;
    s->generation = p->generation;
    s->planned = true;
    return 0;
}

static struct gpuhist_s3v_3d_pin *owned(struct gpuhist_s3v_3d *s, void *pin)
{
    for (unsigned i = 0; i < GPUHIST_S3V_3D_PINS; ++i)
        if (pin == &s->pins[i]) return &s->pins[i];
    return NULL;
}

static void swap_binding(const struct gpuhist_s3v_3d *s, unsigned owner, unsigned generation,
                         struct gpuhist_s3v_binding *b);

static int pin_resources(void *ctx, unsigned owner, unsigned generation, const uint32_t *words, unsigned count,
                         const void *sarea, unsigned bytes, void **pin)
{
    struct gpuhist_s3v_3d *s = ctx;
    (void)sarea; (void)bytes;               /* untrusted: they select nothing */
    if (!s || !pin) return -EINVAL;
    *pin = NULL;
    if (!s->planned) return -EINVAL;
    struct gpuhist_s3v_3d_pin *slot = NULL;
    for (unsigned i = 0; i < GPUHIST_S3V_3D_PINS && !slot; ++i) if (!s->pins[i].used) slot = &s->pins[i];
    if (!slot || s->current) return -EBUSY;
    *slot = (struct gpuhist_s3v_3d_pin){.used = true, .serial = ++s->serial, .owner = owner, .generation = generation};
    ++s->pinned;
    *pin = slot;                            /* retained even when the checks below refuse (core contract) */
    if (!owner || !generation || generation != s->generation) return -EACCES;
    const struct gpuhist_dri_physical *p = &s->physical;
    if (s->swap) {
        /* Round 20, decision 6: the kernel's own swap stream, and nothing else, while the frontend asks for it. */
        if (!words || count < GPUHIST_S3V_SWAP_WORDS || words[0] != HDR_SWAP) return -EINVAL;
        swap_binding(s, owner, generation, &slot->binding);
        s->current = slot;
        return 0;
    }
    /* Round 20: a stream may begin with command-register records (s3v_verify.c: CMDCHANGE); the surface is the
     * one the first state block names, and a stream of such records only draws nothing: the leased screen. */
    /* Round 21: so may the client's hardware clears (the 2D Rectangle Fill packets of s3v_verify.c, 16 words each). A stream of
     * those alone names its surface by the first colour fill's DEST_BASE (the depth plane's fill names none). */
    unsigned first = 0, fill_dest = 0;
    while (words && first < count) {
        if (first + 2 <= count && words[first] == HDR_CMD) first += 2;
        else if (count - first >= GPUHIST_S3V_SWAP_WORDS && words[first] == HDR_SWAP) {
            if (!fill_dest && words[first + 2] != s->layout.depth) fill_dest = words[first + 2];
            first += GPUHIST_S3V_SWAP_WORDS;
        } else break;
    }
    if (!words || count < 2 || (first < count && (count - first < 13 ||
        (words[first] != HDR_STATE && words[first] != HDR_LINE_STATE))))
        return -EINVAL;
    unsigned dest = first < count ? words[first + 2] : fill_dest, offset, surface;
    /* a windowed client's DEST_BASE on the screen plane is its window's corner pixel: any address inside the
     * visible rows selects the screen plane (the verifier then requires the pixel-exact corner and the box) */
    if (s->clip.active ? dest < p->pitch * p->height : dest == 0) { offset = 0; surface = p->pitch * p->height; }
    else if (dest == s->layout.back) { offset = s->layout.back; surface = s->buffer_bytes; }
    else return -EINVAL;
    slot->binding = (struct gpuhist_s3v_binding){.owner = owner, .generation = generation, .surface_owner = owner,
        .surface_generation = generation, .device = p->device, .width = p->width, .height = p->height,
        .framebuffer_bytes = p->framebuffer_bytes, .offset = offset, .bytes = surface, .pitch = p->pitch, .cpp = 2,
        .x1 = 0, .y1 = 0, .x2 = p->width, .y2 = p->height,
        .depth_offset = s->layout.depth, .depth_bytes = s->buffer_bytes,
        .texture_offset = s->layout.texture, .texture_bytes = s->layout.texture_bytes, .clip = s->clip};
    s->current = slot;
    return 0;
}

static int unpin_resources(void *ctx, void *pin)
{
    struct gpuhist_s3v_3d *s = ctx;
    struct gpuhist_s3v_3d_pin *p = s ? owned(s, pin) : NULL;
    if (!p || !p->used) return -EINVAL;
    if (s->current == p) s->current = NULL;
    memset(p, 0, sizeof(*p));
    ++s->unpinned;
    return 0;
}

static int verify(void *ctx, unsigned owner, unsigned generation, const uint32_t *words, unsigned count,
                  const void *sarea, unsigned bytes)
{
    struct gpuhist_s3v_3d *s = ctx;
    (void)sarea; (void)bytes;
    struct gpuhist_s3v_3d_pin *p = s ? s->current : NULL;
    if (!p || !p->used || p->owner != owner || p->generation != generation || generation != s->generation) return -EACCES;
    int e = p->binding.swap_source ? gpuhist_s3v_verify_swap(&p->binding, words, count) :
        gpuhist_s3v_verify_stream(&p->binding, words, count);
    if (e) ++s->rejected; else ++s->verified;
    return e;
}

int gpuhist_s3v_3d_set_window(struct gpuhist_s3v_3d *s, const int32_t (*boxes)[4], unsigned count)
{
    if (!s || !s->planned) return -EINVAL;
    if (s->current || s->pinned != s->unpinned) return -EBUSY;
    return gpuhist_clip_load(&s->clip, boxes, count, s->physical.width, s->physical.height);
}

/* The swap binding of the pin (the owner and generation come from the authenticated file). */
static void swap_binding(const struct gpuhist_s3v_3d *s, unsigned owner, unsigned generation,
                         struct gpuhist_s3v_binding *b)
{
    const struct gpuhist_dri_physical *p = &s->physical;
    *b = (struct gpuhist_s3v_binding){.owner = owner, .generation = generation, .surface_owner = owner,
        .surface_generation = generation, .device = p->device, .width = p->width, .height = p->height,
        .framebuffer_bytes = p->framebuffer_bytes, .offset = 0, .bytes = p->pitch * p->height,
        .pitch = p->pitch, .cpp = 2, .x1 = 0, .y1 = 0, .x2 = p->width, .y2 = p->height,
        .clip = s->clip, .swap_source = s->layout.back, .swap_x = s->origin_x, .swap_y = s->origin_y};
}

int gpuhist_s3v_3d_swap_stream(const struct gpuhist_s3v_3d *s, unsigned owner, uint32_t *words, unsigned capacity)
{
    if (!s || !s->planned || !words || !owner) return -EINVAL;
    struct gpuhist_s3v_binding b;
    swap_binding(s, owner, s->generation, &b);
    const struct gpuhist_clip_set *c = &s->clip;
    int32_t whole[1][4] = {{0, 0, (int32_t)s->physical.width, (int32_t)s->physical.height}};
    unsigned count = c->active ? c->count : 1;
    if (count * GPUHIST_S3V_SWAP_WORDS > capacity) return -ENOSPC;
    unsigned n = 0;
    for (unsigned i = 0; i < count; ++i) {
        int32_t box[4] = {whole[0][0], whole[0][1], whole[0][2], whole[0][3]};
        if (c->active) { box[0] = c->box[i].x1; box[1] = c->box[i].y1; box[2] = c->box[i].x2; box[3] = c->box[i].y2; }
        int e = gpuhist_s3v_swap_compose(&b, box, words + n);
        if (e) return e;
        n += GPUHIST_S3V_SWAP_WORDS;
    }
    return (int)n;
}

int gpuhist_s3v_3d_swap_mode(struct gpuhist_s3v_3d *s, bool on)
{
    if (!s || !s->planned) return -EINVAL;
    if (s->current || s->pinned != s->unpinned) return -EBUSY;
    s->swap = on;
    return 0;
}

int gpuhist_s3v_3d_set_origin(struct gpuhist_s3v_3d *s, int32_t x, int32_t y)
{
    if (!s || !s->planned) return -EINVAL;
    if (s->current || s->pinned != s->unpinned) return -EBUSY;
    if (x < -4096 || x > 4096 || y < -4096 || y > 4096) return -EINVAL;
    s->origin_x = x; s->origin_y = y;
    return 0;
}

void gpuhist_s3v_3d_set_fullscreen(struct gpuhist_s3v_3d *s)
{
    if (s && !s->current && s->pinned == s->unpinned) { memset(&s->clip, 0, sizeof(s->clip)); s->origin_x = s->origin_y = 0; }
}

int gpuhist_s3v_3d_alias_add(struct gpuhist_s3v_3d *s, unsigned owner)
{
    return s ? gpuhist_dri_alias_add(&s->aliases, owner) : -EINVAL;
}

int gpuhist_s3v_3d_alias_remove(struct gpuhist_s3v_3d *s, unsigned owner)
{
    return s ? gpuhist_dri_alias_remove(&s->aliases, owner) : -EINVAL;
}

/* Works after generation loss: it touches nothing but the ledger and the frontend's own teardown. */
static int revoke(void *ctx, unsigned owner)
{
    struct gpuhist_s3v_3d *s = ctx;
    if (!s) return -EINVAL;
    int e = gpuhist_dri_alias_revoke(&s->aliases, owner);
    if (!e) ++s->revoked;
    return e;
}

void gpuhist_s3v_3d_providers(struct gpuhist_s3v_3d *s, struct dri1_dma_platform *hw)
{
    hw->ctx = s;
    hw->verify = verify;
    hw->revoke = revoke;
    hw->pin_resources = pin_resources;
    hw->unpin_resources = unpin_resources;
}

int gpuhist_s3v_3d_release(struct gpuhist_s3v_3d *s)
{
    if (!s) return -EINVAL;
    if (s->current || s->pinned != s->unpinned) return -EBUSY;
    if (!gpuhist_dri_alias_empty(&s->aliases)) return -EBUSY;
    memset(s, 0, sizeof(*s));
    return 0;
}

size_t gpuhist_s3v_3d_budget(unsigned buffers, unsigned bytes, unsigned sarea_bytes, size_t family_bytes)
{
    if (!buffers || buffers > DRI1_DMA_MAX_BUFFERS || (bytes != 4096 && bytes != DRI1_DMA_MAX_BYTES) ||
        !sarea_bytes || !family_bytes)
        return 0;
    size_t parts[5] = {
        gpuhist_dma_pool_charge(DRI1_DMA_MAX_SAREA, 4096, false),
        (size_t)(buffers + 1) * gpuhist_dma_pool_charge(bytes, bytes, true),
        (size_t)buffers * gpuhist_dma_pool_charge(bytes, 4, false),
        gpuhist_dma_pool_charge(family_bytes, 4, false),
        gpuhist_dma_pool_charge((size_t)bytes + sarea_bytes, 4, false)};
    size_t total = 0;
    for (unsigned i = 0; i < 5; ++i) {
        if (!parts[i] || parts[i] > SIZE_MAX - total) return 0;
        total += parts[i];
    }
    return total;
}
