/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_R128_MESA_CCE_H
#define CIUKI_R128_MESA_CCE_H
#include "mesa_drm.h"
#include <stdbool.h>
#define R128_CCE_RING_BYTES 262144u
/* fx-legacydrm round 4 (lead decision 1, docs/design/mesa-drm-port.md
 * L.8.2): the DMA buffers of the original freelist (Linux v6.1.100
 * r128_cce.c r128_freelist_get/reset), R128_BUFFER_SIZE (16 KiB) each as
 * the X.Org DDX adds them (xf86-video-r128 6.12.1 r128_dri.c 681-690
 * drmAddBufs). The DDX's default map is 2 MiB (128 buffers,
 * R128_DEFAULT_BUFFER_SIZE); this private transport keeps 8 inside its
 * 512 KiB resident reservation, buffer i at R128_CCE_VERTEX_OFFSET + i x 16 KiB
 * of the PCI GART (bus_address = the GART offset, as drm_legacy_addbufs_sg
 * gives agp_start + offset). */
#define R128_CCE_BUFFERS 8u
#define R128_CCE_BUFFER_BYTES 16384u
#define R128_CCE_VERTEX_OFFSET (R128_CCE_RING_BYTES + 4096u)
#define R128_CCE_VERTEX_GPU R128_CCE_VERTEX_OFFSET
#define R128_CCE_DMA_BYTES (R128_CCE_VERTEX_OFFSET + R128_CCE_BUFFERS*R128_CCE_BUFFER_BYTES)
struct r128_cce;
struct r128_cce_host {
    struct r128_mesa_host io;
    /* Allocates pinned, coherent, contiguous pages; phys is authoritative. */
    void *(*dma_alloc)(void *,uint32_t,uint32_t *);
    void (*dma_free)(void *,void *,uint32_t,uint32_t);
    int (*write_byte)(void *,unsigned,uint8_t);
    int (*master)(void *,int);
    void (*barrier)(void *);
    void (*delay_us)(void *,unsigned);
};
struct r128_cce *r128_cce_create(const struct r128_cce_host *,const void *,size_t);
int r128_cce_begin(struct r128_cce *);
int r128_cce_submit_private(struct r128_cce *,const uint32_t *,unsigned,const void *,unsigned);
int r128_cce_wait_private(struct r128_cce *);
/* On failure all DMA and GART backing remains pinned. fx-legacydrm: its
 * original r128_do_cleanup_cce uninstalls an installed interrupt; a refused
 * free_irq leaves the platform's vbl bound to a gated chain member, so vbl
 * must outlive the platform's dri1_kernel_release. */
int r128_cce_destroy_private(struct r128_cce *);
/* fx-legacydrm: the original r128_irq.c on the shared DRI1 core
 * (src/kernel/drivers/video/drm/dri1_irq.h), after r128_cce_begin, as the
 * X.Org DDX installs it after R128_INIT (xf86-video-r128 6.12.1
 * R128DRIIrqInit). irq_init runs dri1_init(vbl) with the module's hooks and
 * r128_driver_load's one CRTC; the platform binds its chain slot to vbl,
 * then irq_install runs drm_legacy_irq_install. vbl is the platform's and
 * must stay valid until r128_cce_destroy_private returned 0. */
struct dri1_device;
struct dri1_platform;
struct dri1_wait_vblank;
/* fx-legacydrm round 3 (lead decision 6): power, as upstream (the DDX's
 * LeaveVT/EnterVT with the module's own R128_INIT hardware steps after a
 * power loss). suspend: CCE stopped with flush and idle, GEN_INT_CNTL
 * remembered; submissions answer -EAGAIN. resume: aperture, PCI GART page,
 * ring buffer, microcode, engine reset, bus mastering, GEN_INT_CNTL. The
 * client, verifier, DMA pages and interrupt stay. Errors leave everything
 * pinned (the platform quarantines). */
int r128_cce_suspend(struct r128_cce *);
int r128_cce_resume(struct r128_cce *);
/* fx-legacydrm round 4 (lead decision 1, mesa-drm-port.md L.7.4 A1-A7 and
 * L.8.2): asynchronous submission on the running CCE.
 * buffer: reserves the next free DMA buffer by the original
 * r128_freelist_get (never handed out, or pending with an age the
 * hardware's LAST_DISPATCH_REG has passed; the module's usec_timeout bound)
 * and returns its bus address; the same buffer until a queue consumes it
 * (a refused request consumes nothing). -EBUSY: none freed within the
 * module's bound (the caller may retry after a sleep).
 * queue: the vertices (bytes > 0) into the reserved buffer, which is then
 * pending with buf_priv->age = age (the LAST_DISPATCH_REG value the request
 * writes, as r128_cce_dispatch_vertex/indirect age a discarded buffer); the
 * CCE started when stopped (r128_do_cce_start); the words through the
 * module's BEGIN_RING/OUT_RING/ADVANCE_RING/COMMIT_RING after the module's
 * r128_wait_ring on the real read pointer (bounded: -EBUSY, nothing
 * written). Does not wait for the engine.
 * release: the module's flush and idle (r128_cce_idle), then r128_do_cce_stop
 * (A2); 0 when the CCE is not running. ages: the hardware's
 * LAST_FRAME_REG/LAST_DISPATCH_REG (A5). Errors leave everything pinned. */
int r128_cce_buffer(struct r128_cce *,uint32_t *bus);
int r128_cce_queue(struct r128_cce *,const uint32_t *,unsigned,const void *,unsigned,uint32_t age);
int r128_cce_release(struct r128_cce *);
int r128_cce_ages(struct r128_cce *,uint32_t *frame,uint32_t *dispatch);
bool r128_cce_running(const struct r128_cce *);
int r128_cce_irq_init(struct r128_cce *,struct dri1_device *,const struct dri1_platform *,unsigned slot);
int r128_cce_irq_install(struct r128_cce *,unsigned irq);
int r128_cce_wait_vblank(struct r128_cce *,struct dri1_wait_vblank *);
unsigned r128_cce_irq(const struct r128_cce *);
#endif
