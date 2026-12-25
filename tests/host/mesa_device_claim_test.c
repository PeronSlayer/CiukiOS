/* SPDX-License-Identifier: MIT
 * fx-intelops round 9 item 14: sdk/mesa/device.c against a shared texture
 * heap that a kernel family claims for a client (i810/mesa_module.c
 * texture_claim). The kernel keeps no texel copy: a request that needs the
 * heap while another client owns it empties it and answers -116 (ESTALE);
 * the device writes every uploaded 64 KiB granule again from its RAM image
 * and retries the request, bounded. device.c is compiled unchanged; this
 * file is the kernel's side of CIUKI_R3D_DRM for driver 4. */
#include "driver.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXTURE 0x00100000u
#define TEXTURE_BYTES (4u << 20)
#define GRANULE 65536u
static unsigned char heap[TEXTURE_BYTES];      /* the shared AGP heap */
static int owner;                               /* 0 none, 1 this client, 2 another process */
static unsigned uploads, controls, claims, refuse_claims, claim_on_upload_n;
/* Lead fix 2026-12-24: a buffer-object family (driver 12 here) gets its
 * -ESTALE back unchanged: its driver asks for its buffers again. */
static unsigned gem, gem_stale, gem_controls;
static int kernel(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    if (gem) {
        if (a->kind == CIUKI_DRM_OPEN) {
            struct ciuki_drm_info *i = data;
            *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = 12, .chipset = 0x5144,
                .generation = a->generation, .width = a->width, .height = a->height, .color_bits = 16,
                .depth_bits = 16, .back = 99, .color_pitch = 128};
            a->context = 1;
            return 0;
        }
        if (a->kind == CIUKI_DRM_CLOSE) return 0;
        assert(a->kind == CIUKI_DRM_CONTROL);
        gem_controls++;
        if (gem_stale) { gem_stale = 0; return -116; }
        return 0;
    }
    if (a->kind == CIUKI_DRM_OPEN) {
        struct ciuki_drm_info *i = data;
        *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = 4, .chipset = 0x7125,
            .generation = a->generation, .width = a->width, .height = a->height, .color_bits = 16, .depth_bits = 16,
            .heap_first = 0, .heap_bytes = TEXTURE + TEXTURE_BYTES, .front = 0, .back = 0x10000, .depth = 0x20000,
            .color_pitch = 128, .depth_pitch = 128, .texture = TEXTURE, .texture_bytes = TEXTURE_BYTES,
            .aperture_pitch = 4096};
        a->context = 1;
        return 0;
    }
    if (a->kind == CIUKI_DRM_CLOSE) return 0;
    /* A claim empties the heap and does nothing else (texture_claim). */
    int claim = owner != 1 || (claim_on_upload_n && a->kind == CIUKI_DRM_UPLOAD && !--claim_on_upload_n);
    if (a->kind == CIUKI_DRM_UPLOAD) {
        assert(a->format == CIUKI_DRM_TEXTURE && a->resource <= TEXTURE_BYTES && a->bytes <= TEXTURE_BYTES - a->resource);
        assert(a->bytes <= 65536);
        if (claim) { claims++; memset(heap, 0, sizeof(heap)); owner = refuse_claims ? 2 : 1; return -116; }
        memcpy(heap + a->resource, data, a->bytes);
        uploads++;
        return 0;
    }
    if (a->kind == CIUKI_DRM_CONTROL) {
        if (owner != 1) { claims++; memset(heap, 0, sizeof(heap)); owner = refuse_claims ? 2 : 1; return -116; }
        controls++;
        return 0;
    }
    return -22;
}
static int wire(void *opaque, cm_exchange exchange, unsigned command, void *data, size_t bytes)
{
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL, .resource = command, .bytes = (unsigned)bytes};
    return exchange(opaque, &a, data);
}
static void rebound(void *device) { (void)device; }
static const struct cm_driver family = {.id = 4, .wire_control = wire, .transfer_bytes = 65536, .rebound = rebound};
static const struct cm_driver gem_family = {.id = 12, .wire_control = wire, .transfer_bytes = 65536,
                                            .buffer_objects = 1};
const struct cm_driver *const cm_drivers[] = {&family, &gem_family, NULL};

static struct cm_display recorded;
struct cm_context *cm_create(const struct cm_display *d, struct cm_context *share)
{
    (void)share;
    recorded = *d;
    return NULL;
}

int main(void)
{
    struct ciuki_w32_render3d_args r = {.token = 5, .generation = 9, .width = 64, .height = 64, .format = 16, .levels = 16};
    struct cm_device *d = cm_device_open(kernel, NULL, &r);
    assert(d);
    assert(!cm_device_context(d, NULL, 1, 0, 0));
    struct cm_display c = recorded;
    assert(c.upload && c.ioctl && c.framebuffer && c.texture == TEXTURE && c.texture_bytes == TEXTURE_BYTES);
    unsigned char *image = c.framebuffer + TEXTURE;            /* the RAM image Mesa writes texels into */
    for (unsigned i = 0; i < GRANULE; i++) image[i] = (unsigned char)(i * 7u + 1u);
    for (unsigned i = 0; i < 4096; i++) image[5 * GRANULE + 100 + i] = (unsigned char)(i * 3u + 2u);

    /* The first upload claims the heap: the touched granule is replayed and
     * the upload retried. */
    assert(!c.upload(c.opaque, TEXTURE, image, GRANULE));
    assert(claims == 1 && owner == 1 && uploads == 2 && !memcmp(heap, image, GRANULE));
    /* The owner uploads in place. */
    assert(!c.upload(c.opaque, TEXTURE + 5 * GRANULE + 100, image + 5 * GRANULE + 100, 4096));
    assert(claims == 1 && uploads == 3 && !memcmp(heap + 5 * GRANULE + 100, image + 5 * GRANULE + 100, 4096));
    unsigned char record[64] = {0};
    assert(!c.ioctl(c.opaque, 1, record, sizeof(record)) && controls == 1);

    /* Another process claimed the heap (emptied). The next control claims it
     * back: both touched granules are written again from the image, then the
     * control runs once. */
    owner = 2; memset(heap, 0, sizeof(heap));
    assert(!c.ioctl(c.opaque, 1, record, sizeof(record)));
    assert(claims == 2 && controls == 2 && uploads == 5);
    assert(!memcmp(heap, image, GRANULE) && !memcmp(heap + 5 * GRANULE, image + 5 * GRANULE, GRANULE));
    for (unsigned g = 0; g < TEXTURE_BYTES / GRANULE; g++)
        if (g != 0 && g != 5) for (unsigned i = 0; i < GRANULE; i++) assert(!heap[g * GRANULE + i]);

    /* A claim by another process during the replay: the replay starts over
     * on the heap claimed again for this client. */
    owner = 2; claim_on_upload_n = 2;
    assert(!c.ioctl(c.opaque, 1, record, sizeof(record)));
    assert(claims == 4 && controls == 3 && !memcmp(heap, image, GRANULE) &&
           !memcmp(heap + 5 * GRANULE, image + 5 * GRANULE, GRANULE));

    /* Bounded: a heap that another process takes back every time leaves the
     * request failed with -116 after four replays, nothing run. */
    owner = 2; refuse_claims = 1;
    unsigned before = controls, claims_before = claims;
    assert(c.ioctl(c.opaque, 1, record, sizeof(record)) == -116);
    assert(controls == before && claims - claims_before == 5);
    refuse_claims = 0; owner = 1;
    assert(!c.ioctl(c.opaque, 1, record, sizeof(record)) && controls == before + 1);

    cm_device_close(d);

    /* A buffer-object family's -ESTALE goes back to its driver unchanged:
     * one request, no replay, no retry. */
    gem = 1;
    struct cm_device *g = cm_device_open(kernel, NULL, &r);
    assert(g);
    assert(!cm_device_context(g, NULL, 1, 0, 0));
    struct cm_display b = recorded;
    assert(b.ioctl && !b.framebuffer && !b.upload);
    unsigned replays_before = uploads + claims;
    gem_stale = 1;
    assert(b.ioctl(b.opaque, 1, record, sizeof(record)) == -116 && gem_controls == 1);
    assert(!b.ioctl(b.opaque, 1, record, sizeof(record)) && gem_controls == 2 && uploads + claims == replays_before);
    cm_device_close(g);
    printf("PASS R9 device.c shared-heap claim: replay of every uploaded granule and retry, nested claim restarts, "
           "bounded at four replays (%u claims, %u uploads); a buffer-object family's -ESTALE reaches its driver\n",
           claims, uploads);
    return 0;
}
