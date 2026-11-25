/* SPDX-License-Identifier: MIT (this glue); the included Linux v6.1.100
 * mga_dma.c is GPL-2.0 OR MIT (its header).
 * fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.2): the retained
 * MGA primary DMA. A second compilation of the original mga_dma.c primary
 * stream and buffer freelist (CIUKI_MGA_DRM_FREELIST, the guard listed in
 * third_party/linux-dri1-drm/mga/PATCHES.md) over the owner's real MMIO.
 * Upstream decides every flush, wrap, buffer age and freelist step; this
 * file supplies the Linux services (kzalloc/kfree, udelay, the byte
 * register write) and the space rule of mga_ring_queue (below). */
#include "mesa_dma.h"
#define CIUKI_MGA_DRM_PORT 1
#define CIUKI_MGA_DRM_FREELIST 1
#define mga_mesa_drm mga_mesa_ring
#define mga_port_read cm_mga_ring_read
#define mga_port_write cm_mga_ring_write
#include "mesa_drm_port.h"
#include "../../../../../third_party/linux-dri1-drm/mga/mga_drv.h"

struct mga_mesa_ring {
    struct mga_ring_host host;
    drm_mga_private_t upstream;
    drm_mga_sarea_t sarea;          /* the ring's own: last_wrap, last_frame (upstream's SAREA fields) */
    drm_local_map_t primary;
    struct drm_device device;
    struct drm_device_dma dma;
    struct drm_buf buffers[MGA_RING_BUFFERS];
    struct drm_buf *buflist[MGA_RING_BUFFERS];
    drm_mga_buf_priv_t buf_priv[MGA_RING_BUFFERS];
    uint8_t *ring, *buffer_memory;
    uint32_t status[2];             /* prim.status: never given to the hardware (PRIMPTR stays 0, as upstream's #if 0) */
    int reserved;                   /* the buffer mga_ring_buffer handed out, until a queue consumes it */
    bool started, freelist;
    struct mga_ring_stats stats;
};
uint32_t cm_mga_ring_read(struct mga_mesa_ring *r, unsigned reg) { return r->host.read(r->host.ctx, reg); }
void cm_mga_ring_write(struct mga_mesa_ring *r, unsigned reg, uint32_t v) { r->host.write(r->host.ctx, reg, v); }
static void cm_mga_ring_write8(struct mga_mesa_ring *r, unsigned reg, uint32_t v) { r->host.write8(r->host.ctx, reg, (uint8_t)v); }
/* The port header's MGA_WRITE8 is a 32-bit write (no caller of the staging
 * and device instances reaches one); upstream's writeb of CRTC_INDEX in
 * mga_do_wait_for_idle must stay one byte here, on the real MMIO. */
#undef MGA_WRITE8
#define MGA_WRITE8(reg, val) cm_mga_ring_write8(dev_priv->port, (reg), (val))
static void cm_mga_ring_udelay(drm_mga_private_t *dev_priv, unsigned us)
{
    struct mga_mesa_ring *r = dev_priv->port;
    if (r->host.delay_us) r->host.delay_us(r->host.ctx, us);
}
#undef udelay
#define udelay(n) cm_mga_ring_udelay(dev_priv, (n))
static void *ring_zalloc(struct drm_device *dev, size_t bytes)
{
    struct mga_mesa_ring *r = ((drm_mga_private_t *)dev->dev_private)->port;
    void *p = r->host.alloc(r->host.ctx, bytes);
    if (p) memset(p, 0, bytes);
    return p;
}
static void ring_free(struct drm_device *dev, void *p)
{
    struct mga_mesa_ring *r = ((drm_mga_private_t *)dev->dev_private)->port;
    if (p) r->host.free(r->host.ctx, p);
}
#define GFP_KERNEL 0
#define kzalloc(n, flags) ring_zalloc(dev, (n))
#define kfree(p) ring_free(dev, (p))
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../../../third_party/linux-dri1-drm/mga/mga_dma.c"
#pragma clang diagnostic pop

struct mga_mesa_ring *mga_ring_create(const struct mga_ring_host *h, uint32_t chipset, uint8_t *ring, uint32_t ring_bus,
                                      uint8_t *buffers, uint32_t buffers_bus)
{
    if (!h || !h->alloc || !h->free || !h->read || !h->write || !h->write8 || !ring || !buffers || !ring_bus ||
        (ring_bus & 63u) || (buffers_bus & 63u) || ring_bus > UINT32_MAX - MGA_RING_BYTES ||
        buffers_bus > UINT32_MAX - MGA_RING_BUFFERS * MGA_RING_BUFFER_BYTES ||
        (chipset != MGA_CARD_TYPE_G200 && chipset != MGA_CARD_TYPE_G400)) return NULL;
    struct mga_mesa_ring *r = h->alloc(h->ctx, sizeof(*r));
    if (!r) return NULL;
    memset(r, 0, sizeof(*r));
    r->host = *h;
    r->ring = ring;
    r->buffer_memory = buffers;
    r->reserved = -1;
    drm_mga_private_t *p = &r->upstream;
    p->port = r;
    p->chipset = (int)chipset;
    p->sarea_priv = &r->sarea;
    p->primary = &r->primary;
    p->usec_timeout = MGA_DEFAULT_USEC_TIMEOUT;
    /* mga_do_pci_dma_bootstrap (mga_dma.c 631-718): PCI transfers. */
    p->dma_access = 0;
    p->wagp_enable = 0;
    r->primary = (drm_local_map_t){.offset = ring_bus, .size = MGA_RING_BYTES, .handle = ring};
    for (unsigned i = 0; i < MGA_RING_BUFFERS; i++) {
        r->buffers[i] = (struct drm_buf){.idx = (int)i, .bus_address = buffers_bus + i * MGA_RING_BUFFER_BYTES,
                                         .dev_private = &r->buf_priv[i]};
        r->buflist[i] = &r->buffers[i];
    }
    r->dma = (struct drm_device_dma){r->buflist, (int)MGA_RING_BUFFERS};
    r->device = (struct drm_device){.dev_private = p, .dma = &r->dma};
    return r;
}
void mga_ring_destroy(struct mga_mesa_ring *r)
{
    if (!r) return;
    if (r->freelist) mga_freelist_cleanup(&r->device);
    r->host.free(r->host.ctx, r);
}
int mga_ring_start(struct mga_mesa_ring *r)
{
    if (!r) return -EINVAL;
    drm_mga_private_t *dev_priv = &r->upstream;
    if (r->freelist) { mga_freelist_cleanup(&r->device); r->freelist = false; }
    r->started = false;
    r->reserved = -1;
    /* mga_do_init_dma 897-934 in its order. Upstream ignores the idle
     * wait's result; the caller proved the engine idle, so a busy engine
     * here is a fault (nothing started). */
    int e = mga_do_wait_for_idle(dev_priv);
    if (e) return e;
    MGA_WRITE(MGA_PRIMADDRESS, dev_priv->primary->offset | MGA_DMA_GENERAL);
    dev_priv->prim.status = r->status;
    dev_priv->prim.start = (u8 *)dev_priv->primary->handle;
    dev_priv->prim.end = (u8 *)dev_priv->primary->handle + dev_priv->primary->size;
    dev_priv->prim.size = (int)dev_priv->primary->size;
    dev_priv->prim.tail = 0;
    dev_priv->prim.space = dev_priv->prim.size;
    dev_priv->prim.wrapped = 0;
    dev_priv->prim.last_flush = 0;
    dev_priv->prim.last_wrap = 0;
    dev_priv->prim.high_mark = 256 * DMA_BLOCK_SIZE;
    dev_priv->prim.status[0] = (u32)dev_priv->primary->offset;
    dev_priv->prim.status[1] = 0;
    dev_priv->sarea_priv->last_wrap = 0;
    dev_priv->sarea_priv->last_frame.head = 0;
    dev_priv->sarea_priv->last_frame.wrap = 0;
    if (mga_freelist_init(&r->device, dev_priv) < 0) {
        mga_freelist_cleanup(&r->device);
        return -ENOMEM;
    }
    r->freelist = true;
    r->started = true;
    return 0;
}
bool mga_ring_started(const struct mga_mesa_ring *r) { return r && r->started; }
int mga_ring_buffer(struct mga_mesa_ring *r, unsigned *index, uint32_t *bus, uint8_t **cpu)
{
    if (!r || !r->started || !index || !bus || !cpu) return -EINVAL;
    if (r->reserved < 0) {
        struct drm_buf *b = mga_freelist_get(&r->device);
        if (!b) { r->stats.buffer_waits++; return -EBUSY; }
        r->reserved = b->idx;
        r->stats.buffers++;
    }
    *index = (unsigned)r->reserved;
    *bus = (uint32_t)r->buffers[r->reserved].bus_address;
    *cpu = r->buffer_memory + (size_t)r->reserved * MGA_RING_BUFFER_BYTES;
    return 0;
}
bool mga_ring_service(struct mga_mesa_ring *r)
{
    if (!r || !r->started) return false;
    drm_mga_private_t *dev_priv = &r->upstream;
    if (test_bit(0, &dev_priv->prim.wrapped)) {
        if (!mga_is_idle(dev_priv)) return true;
        mga_do_dma_wrap_end(dev_priv);
        r->stats.wrap_ends++;
        if (dev_priv->prim.tail != dev_priv->prim.last_flush) { mga_do_dma_flush(dev_priv); r->stats.flushes++; }
    }
    return dev_priv->prim.tail != dev_priv->prim.last_flush || !mga_is_idle(dev_priv);
}
/* The space rule (platform glue): upstream emits while wrapped once the
 * engine left high_mark bytes (WRAP_TEST_WITH_RETURN), and AGE_BUFFER ages
 * those dispatches with the SAREA's last_wrap, which mga_do_dma_wrap_end
 * increments when the engine reaches the end; mga_freelist_get (TEST_AGE:
 * age.wrap < wrap) then hands out such a buffer while the engine is only
 * starting the part that reads it. Here nothing is appended while the ring
 * is wrapped: a request waits until the engine finished the end and
 * mga_ring_service ran the original wrap_end (-EBUSY meanwhile). A request
 * that does not fit before the end (its words, the flush's pad block and a
 * wrap's pad block) runs the original mga_do_dma_wrap_start first. */
int mga_ring_queue(struct mga_mesa_ring *r, const uint32_t *words, unsigned n, int buffer)
{
    if (!r || !r->started || (n && !words) || n % 5u || n * 4u > MGA_RING_BYTES / 2u ||
        buffer >= (int)MGA_RING_BUFFERS || (buffer >= 0 && buffer != r->reserved)) return -EINVAL;
    drm_mga_private_t *dev_priv = &r->upstream;
    (void)mga_ring_service(r);
    if (test_bit(0, &dev_priv->prim.wrapped)) { r->stats.space_waits++; return -EBUSY; }
    if (dev_priv->prim.tail + n * 4u + 2u * DMA_BLOCK_SIZE > (u32)dev_priv->prim.size) {
        mga_do_dma_wrap_start(dev_priv);
        r->stats.wraps++;
        r->stats.space_waits++;
        return -EBUSY;
    }
    DMA_LOCALS;
    BEGIN_DMA(n / 5u);
    for (unsigned i = 0; i < n; i++) DMA_WRITE(i, words[i]);
    write += n * 4u;
    ADVANCE_DMA();
    if (buffer >= 0) {
        /* mga_dma_dispatch_vertex/indices/iload's discard of a dispatched
         * buffer (mga_state.c 655-663, 702-709, 755-761). */
        struct drm_buf *buf = &r->buffers[buffer];
        drm_mga_buf_priv_t *buf_priv = buf->dev_private;
        buf_priv->dispatched = 1;
        AGE_BUFFER(buf_priv);
        buf->pending = 0;
        buf->used = 0;
        buf_priv->dispatched = 0;
        mga_freelist_put(&r->device, buf);
        r->reserved = -1;
    }
    u32 wraps = dev_priv->prim.last_wrap;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"   /* upstream FLUSH_DMA: int space < u32 high_mark */
    FLUSH_DMA();
#pragma clang diagnostic pop
    if (dev_priv->prim.last_wrap != wraps) r->stats.wraps++;   /* FLUSH_DMA chose mga_do_dma_wrap_start */
    r->stats.queued++;
    r->stats.words += n;
    r->stats.flushes++;
    return 0;
}
void mga_ring_stop(struct mga_mesa_ring *r) { if (r) { r->started = false; r->reserved = -1; } }
void mga_ring_get_stats(const struct mga_mesa_ring *r, struct mga_ring_stats *s) { if (r && s) *s = r->stats; }
