/* SPDX-License-Identifier: MIT; private MGA owner boundary. */
#ifndef CIUKI_MGA_MESA_DRM_H
#define CIUKI_MGA_MESA_DRM_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
struct mga_mesa_drm;
struct mga_mesa_host {
    void *ctx;
    void *(*alloc)(void *,size_t);
    void (*free)(void *,void *);
    int (*submit)(void *,const uint32_t *,unsigned,const void *,unsigned,const void *,unsigned);
    /* fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.2), optional,
     * both or neither: the retained primary DMA (matrox/mesa_dma.h). buffer
     * reserves the DMA buffer a request's vertices, indices or ILOAD texels
     * go to (the original mga_freelist_get; its bus address is what the
     * emitters write into SECADDRESS/SETUPADDRESS/SRCORG); queue copies the
     * request's data into that buffer and appends the checked words to the
     * running ring (no wait). Without them submit runs each request alone. */
    int (*buffer)(void *,uint32_t *bus);
    int (*queue)(void *,const uint32_t *,unsigned,const void *,unsigned);
};
struct mga_mesa_config {
    uint32_t chipset,width,height,color_bits,depth_bits;
    uint32_t heap_first,heap_bytes,front,back,depth,color_pitch,depth_pitch,texture,texture_bytes;
    uint32_t warp_bus,vertex_bus,primary_bus;
};
struct mga_mesa_stats { uint64_t submissions,words,draws,rejected; };
struct mga_mesa_drm *mga_mesa_create(const struct mga_mesa_host *,const struct mga_mesa_config *);
void mga_mesa_destroy(struct mga_mesa_drm *);
int mga_mesa_control(struct mga_mesa_drm *,unsigned,void *,uint32_t);
/* fx-q3cpu round 5: the bytes of a CONTROL record that go back to the
 * caller (render3d drm.h control_out): header, ioctl argument (SET_FENCE's
 * fence; Mesa mgaioctl.c sends it with drmCommandWriteRead, an _IOWR the
 * Linux v3.3 drm_ioctl copies back by the caller's command direction) and
 * the SAREA copy upstream updated (Linux shares the SAREA with the client). */
uint32_t mga_mesa_reply_bytes(uint32_t,const void *,uint32_t);
int mga_mesa_warp_initialize(struct mga_mesa_drm *,void *,uint32_t (*)(void *,unsigned),void (*)(void *,unsigned,uint32_t));
/* fx-legacydrm round 6: the client's WARP microcode image (MGA_WARP_UCODE_SIZE
 * bytes, mga_warp_install_microcode's), copied into the pinned WARP pages
 * when the retained ring starts. */
const void *mga_mesa_microcode(const struct mga_mesa_drm *,uint32_t *bytes);
/* fx-legacydrm round 6: DRM_MGA_WAIT_FENCE, and its fence in a well-formed
 * record (the owner's bounded wait before the original mga_wait_fence). */
bool mga_mesa_is_wait_fence(unsigned cmd);
bool mga_mesa_fence_request(const void *record,uint32_t bytes,uint32_t *fence);
void mga_mesa_get_stats(const struct mga_mesa_drm *,struct mga_mesa_stats *);
/* fx-legacydrm (docs/design/mesa-drm-port.md L.6): the owner's device
 * instance, which holds what Linux keeps once per device: the fences
 * (next_fence_to_post, last_fence_retired, fence_queue), vbl_received and the
 * original mga_irq.c on the shared DRI1 core. read/write reach the real MMIO
 * and may run in IRQ context; a read of all ones means the owner is gone.
 * attach makes a client's SET_FENCE/WAIT_FENCE/GETPARAM use the device's. */
struct dri1_device;
struct dri1_platform;
struct dri1_wait_vblank;
struct mga_mesa_drm *mga_mesa_device_create(const struct mga_mesa_host *,uint32_t chipset,void *,
    uint32_t (*)(void *,unsigned),void (*)(void *,unsigned,uint32_t));
void mga_mesa_attach(struct mga_mesa_drm *client,struct mga_mesa_drm *device);
/* As the X.Org DDX installs it after MGA_INIT (xf86-video-mga 2.0.0
 * mga_dri.c 615-648 MGADRIIrqInit): irq_init runs dri1_init(vbl) with the
 * module's hooks and mga_driver_load's one CRTC; the platform binds its
 * chain slot to vbl, then irq_install runs drm_legacy_irq_install. vbl is
 * the platform's and must outlive a refused removal. */
int mga_mesa_irq_init(struct mga_mesa_drm *,struct dri1_device *,const struct dri1_platform *,unsigned slot);
int mga_mesa_irq_install(struct mga_mesa_drm *,unsigned irq);
int mga_mesa_irq_uninstall(struct mga_mesa_drm *);
unsigned mga_mesa_irq(const struct mga_mesa_drm *);
int mga_mesa_wait_vblank(struct mga_mesa_drm *,struct dri1_wait_vblank *);
/* The polled interrupt of the irq-free path (thread context, no interrupt
 * installed): the original mga_driver_irq_handler once; 1 when it handled a
 * source (a SOFTRAP retired, the primary DMA restarted if not at its end). */
int mga_mesa_irq_poll(struct mga_mesa_drm *);
void mga_mesa_fence_state(const struct mga_mesa_drm *,uint32_t *posted,uint32_t *retired,uint32_t *vblanks);
extern const struct drm_driver matrox_mesa_drm_driver;
#endif
