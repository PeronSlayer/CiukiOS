/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_R128_MESA_CCE_H
#define CIUKI_R128_MESA_CCE_H
#include "mesa_drm.h"
#define R128_CCE_RING_BYTES 262144u
#define R128_CCE_VERTEX_OFFSET (R128_CCE_RING_BYTES + 4096u)
#define R128_CCE_VERTEX_GPU R128_CCE_VERTEX_OFFSET
#define R128_CCE_DMA_BYTES (R128_CCE_VERTEX_OFFSET + 16384u)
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
int r128_cce_irq_init(struct r128_cce *,struct dri1_device *,const struct dri1_platform *,unsigned slot);
int r128_cce_irq_install(struct r128_cce *,unsigned irq);
int r128_cce_wait_vblank(struct r128_cce *,struct dri1_wait_vblank *);
unsigned r128_cce_irq(const struct r128_cce *);
#endif
