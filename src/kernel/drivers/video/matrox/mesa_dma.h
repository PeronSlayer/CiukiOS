/* SPDX-License-Identifier: MIT
 * fx-legacydrm round 6 (lead directive "Round 6"; docs/design/mesa-drm-port.md
 * L.12.2): the retained MGA primary DMA of a Mesa client. The original Linux
 * v6.1.100 mga_dma.c primary stream (mga_do_dma_flush, mga_do_dma_wrap_start,
 * mga_do_dma_wrap_end, mga_do_wait_for_idle) and its buffer freelist
 * (mga_freelist_init/cleanup/get/put, aged by the primary DMA head as
 * mga_drv.h AGE_BUFFER/TEST_AGE define) run over the owner's real MMIO, on a
 * ring in the client's pinned DMA RAM. The verifier (mesa_drm.c) still
 * builds and checks every request in its private staging stream; the ring
 * appends the checked words and kicks the engine without waiting for it. */
#ifndef CIUKI_MGA_MESA_DMA_H
#define CIUKI_MGA_MESA_DMA_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* The ring and the DMA buffers. xf86-video-mga 2.0.1 mga_dri.c 326-335
 * bootstraps a 1 MiB primary and MGA_NUM_BUFFERS (128) x MGA_BUFFER_SIZE
 * (64 KiB) buffers; this port keeps a 64 KiB ring (one request's staged
 * stream is at most 16 KiB) and 4 buffers of the upstream size inside the
 * client's pinned DMA RAM, as Rage 128 keeps 8 and Radeon 4 (L.9.4). */
#define MGA_RING_BYTES 65536u
#define MGA_RING_BUFFERS 4u
#define MGA_RING_BUFFER_BYTES 65536u

struct mga_ring_host {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    /* The owner's MMIO (presenter held by the caller's 3D section). */
    uint32_t (*read)(void *, unsigned);
    void (*write)(void *, unsigned, uint32_t);
    /* MGA_WRITE8 (mga_do_wait_for_idle's CRTC_INDEX write): a byte. */
    void (*write8)(void *, unsigned, uint8_t);
    /* The module's udelay (mga_do_wait_for_idle, mga_do_dma_flush). */
    void (*delay_us)(void *, unsigned);
};
struct mga_ring_stats {
    uint64_t queued, words, flushes, wraps, wrap_ends, buffers, buffer_waits, space_waits;
};
struct mga_mesa_ring;
/* ring: MGA_RING_BYTES of pinned RAM at bus address ring_bus; buffers:
 * MGA_RING_BUFFERS x MGA_RING_BUFFER_BYTES at buffers_bus. NULL on a bad
 * argument or no memory. Nothing touches the hardware before start. */
struct mga_mesa_ring *mga_ring_create(const struct mga_ring_host *, uint32_t chipset, uint8_t *ring, uint32_t ring_bus,
                                      uint8_t *buffers, uint32_t buffers_bus);
void mga_ring_destroy(struct mga_mesa_ring *);
/* The engine is idle (the caller proved it). The primary DMA steps of the
 * original mga_do_init_dma replayed in their order (class S, as the Rage 128
 * R128_INIT steps): mga_do_wait_for_idle, PRIMADDRESS = ring | DMA_GENERAL,
 * the primary buffer fields, high_mark, the SAREA wrap and frame ages, and a
 * fresh freelist (mga_freelist_cleanup + mga_freelist_init: every buffer
 * free, since nothing of an earlier start is pending). */
int mga_ring_start(struct mga_mesa_ring *);
bool mga_ring_started(const struct mga_mesa_ring *);
/* The original mga_freelist_get (the oldest buffer whose age the primary
 * head has passed); the same buffer is returned until a queue consumes it.
 * -EBUSY: none free yet (the caller waits, bounded, and asks again). */
int mga_ring_buffer(struct mga_mesa_ring *, unsigned *index, uint32_t *bus, uint8_t **cpu);
/* Appends n checked words (whole 5-dword blocks) after the ring's tail and
 * kicks them (the original FLUSH_DMA). With a reserved buffer (buffer =
 * its index) the buffer is aged at this tail (AGE_BUFFER) and put back
 * (mga_freelist_put), as upstream's discard of a dispatched buffer. -EBUSY
 * (nothing written): no room until the engine advances; the caller waits. */
int mga_ring_queue(struct mga_mesa_ring *, const uint32_t *words, unsigned n, int buffer);
/* WRAP_TEST_WITH_RETURN's progress step: once a wrapped ring's engine is
 * idle at its end, the original mga_do_dma_wrap_end, then the words queued
 * meanwhile kicked (mga_do_dma_flush). Returns true while words remain
 * unexecuted or the engine runs. */
bool mga_ring_service(struct mga_mesa_ring *);
void mga_ring_stop(struct mga_mesa_ring *);   /* after the caller's idle proof */
void mga_ring_get_stats(const struct mga_mesa_ring *, struct mga_ring_stats *);
#endif
