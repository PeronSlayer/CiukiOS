/* SPDX-License-Identifier: MIT
 * Private owner/host interface. No PCI/MMIO claim and no client mappings. */
#ifndef CIUKI_R128_MESA_DRM_H
#define CIUKI_R128_MESA_DRM_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
/* Conservative charge for transport, verifier and client staging; no RAM ceiling changes. */
#define R128_MESA_RESIDENT_BYTES (1024u*1024u)
struct r128_mesa;
struct r128_mesa_host {
    void *ctx;
    void *(*alloc)(void *,size_t);
    void (*free)(void *,void *);
    /* Synchronous completion, or retain all owner resources on failure.
     * vertices is private staging RAM. dma_address is assigned exclusively
     * by the kernel CCE transport; zero selects the host replay extent. */
    int (*submit)(void *,const uint32_t *,unsigned,const void *,unsigned);
    int (*idle)(void *);
    uint32_t (*read)(void *,unsigned);
    int (*write)(void *,unsigned,uint32_t);
    uint32_t dma_address;
    int (*memory)(void *,uint32_t,void *,uint32_t,int);
    /* fx-legacydrm round 4 (lead decision 1; docs/design/mesa-drm-port.md
     * L.7.4 A1-A7, L.8.2), optional, all three or none: the asynchronous
     * transport. buffer reserves the transport's next free DMA buffer (the
     * original r128_freelist_get by LAST_DISPATCH_REG age) and returns its
     * bus address before emission (A3); the same buffer until a queue
     * consumes it, so a refused request consumes nothing (A4). queue
     * replaces submit: the words go to the running CCE, the vertices (bytes
     * > 0) into the reserved buffer aged `age`; nothing waits for the
     * engine. ages returns the hardware's LAST_FRAME_REG/LAST_DISPATCH_REG
     * (A5) after waiting, bounded, until frame - LAST_FRAME_REG <=
     * outstanding (Mesa's r128WaitForFrameCompletion test; UINT32_MAX: no
     * wait). */
    int (*buffer)(void *,uint32_t *);
    int (*queue)(void *,const uint32_t *,unsigned,const void *,unsigned,uint32_t);
    int (*ages)(void *,uint32_t frame,uint32_t outstanding,uint32_t *,uint32_t *);
};
struct r128_mesa_config {
    uint32_t chipset,width,height,color_bits,depth_bits;
    uint32_t heap_first,heap_bytes,front,back,depth,color_pitch,depth_pitch;
    uint32_t texture,texture_bytes,dma_first;
    /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10): 1 when the
     * owner laid front and back out as CRTC scanouts of the leased mode
     * (abi.h CIUKI_DRM_INFO_PAGE_FLIP): DRM_R128_FLIP is admitted, and the
     * host's read/write reach CRTC_OFFSET and CRTC_OFFSET_CNTL only. */
    uint32_t flip;
};
struct r128_mesa_stats { uint64_t submissions,words,draws,rejected; };
/* Installed only by the existing display owner after CCE/heap qualification.
 * initialize proves idle, clears the private heap using CPU transfers and
 * writes full-page guards; an error leaves no submitted GPU work behind;
 * guards verifies them after idle. No implementation here probes hardware. */
struct fb_device;
struct dri1_wait_vblank;
struct r128_mesa_owner {
    struct r128_mesa_host transport;
    uint32_t chipset,generation;
    int ready;
    int (*initialize)(void *,const struct r128_mesa_config *);
    int (*guards)(void *,const struct r128_mesa_config *);
    int (*transfer)(void *,const struct r128_mesa_config *,uint32_t,uint32_t,void *,uint32_t,int);
    int (*present)(void *,const struct r128_mesa_config *,const struct fb_device *);
    /* mesalock: one fbdev presenter 3D section (fbdev_render3d_enter) around
     * every DRM operation that reaches the engine, as the Savage and tdfx
     * owners bracket theirs: the desktop's 2D requests, cursor, LeaveVT and
     * the DOS mode provider share the CCE's 2D registers under the presenter.
     * A refusal touched nothing. NULL only in fixtures whose caller already
     * serialises; the production platform always installs both. */
    int (*enter)(void *);
    void (*leave)(void *);
    /* fx-legacydrm: the installed interrupt line after initialize (0: none)
     * and drm_wait_vblank_ioctl on it (optional; no presenter section:
     * GEN_INT_CNTL/STATUS belong to the module's interrupt path). */
    uint32_t irq;
    int (*wait_vblank)(void *,struct dri1_wait_vblank *);
    /* fx-legacydrm round 3: the leased scanout for PRESENT (card offset and
     * pitch in bytes) after the owner checked fb's generation, format and
     * size; the client's verifier then runs the original
     * r128_cce_dispatch_swap into it (r128_mesa_present). When set, present
     * is not used (fixtures without a verifier submission keep present). */
    int (*scanout)(void *,const struct r128_mesa_config *,const struct fb_device *,uint32_t *,uint32_t *);
    /* fx-legacydrm round 4 (L.8.2), optional with the transport's
     * buffer/queue/ages: the retained claim's maintenance by the display
     * worker (drm_driver.poll: a drained claim released after the hold or
     * for a pending mode change) and its release now (A2: idle, CCE stop, the
     * 2D registers back), which close runs inside its section. */
    int (*poll)(void *);
    int (*release)(void *);
    /* fx-legacydrm round 5 (L.10), optional: 0 when the CRTC can scan out
     * c's front and back planes in the current mode (its generation, size,
     * pixel format and pitch; a full-screen lease's OPEN only). The
     * transport's read/write then serve the verifier's CRTC_OFFSET and
     * CRTC_OFFSET_CNTL accesses (r128_do_init_pageflip/cleanup_pageflip). */
    int (*flip_layout)(void *,const struct r128_mesa_config *);
    /* fx-legacydrm round 6 (lead decision R5-6; L.12.1), optional: inside
     * the client's section, after a request of a flipping client, the card
     * offset of the plane its last queued flip shows and that flip's frame
     * age (r128_mesa_shown); offset 0 after the close's flip cleanup. */
    void (*shown)(void *,uint32_t offset,uint32_t frame);
};
struct r128_mesa *r128_mesa_create(const struct r128_mesa_host *,const struct r128_mesa_config *);
void r128_mesa_destroy(struct r128_mesa *);
/* frame: the SAREA last_frame (swaps dispatched); dispatch (fx-legacydrm
 * round 4): the frame the hardware completed (LAST_FRAME_REG on the
 * asynchronous transport, last_frame on a synchronous one), which the SDK
 * shows Mesa as its LAST_FRAME_REG. GETPARAM: frame carries the value. */
int r128_mesa_control(struct r128_mesa *,unsigned,void *,uint32_t,uint32_t *,uint32_t *);
/* fx-q3cpu round 5: the transport's copy_from_user (drm.h drm_user_copy). */
struct r128_mesa_user { void *ctx; int (*read)(void *,void *,uint32_t,uint32_t); };
/* CONTROL_REF (ciuki_drm_ioctl_ref): argument is the kernel's copy of the
 * cm_r128_wire header; the data range (vertex_bytes) is copied once from
 * the caller straight into the DMA buffer the upstream emitter reads, or
 * read by upstream's own copy_from_user (STIPPLE's mask). */
int r128_mesa_control_ref(struct r128_mesa *,unsigned,const void *,uint32_t,uint32_t,uint32_t,
                          const struct r128_mesa_user *,uint32_t *,uint32_t *);
int r128_mesa_transfer(struct r128_mesa *,uint32_t,uint32_t,void *,uint32_t,int);
void r128_mesa_get_stats(const struct r128_mesa *,struct r128_mesa_stats *);
/* fx-legacydrm round 3: GETPARAM R128_PARAM_IRQ_NR answers this line (the
 * owner's installed interrupt; 0: none). */
void r128_mesa_set_irq(struct r128_mesa *,uint32_t);
/* fx-legacydrm round 3: the original r128_cce_dispatch_swap from the private
 * front buffer to the leased scanout (card offset, pitch in bytes). */
int r128_mesa_present(struct r128_mesa *,uint32_t,uint32_t);
/* fx-gpuhist round 27: the original swap's LAST_FRAME_REG write alone (the converting PRESENT copies with the CPU). */
int r128_mesa_present_frame(struct r128_mesa *);
/* fx-gpuhist round 24: the windowed swap, one r128_cce_dispatch_swap BITBLT_MULTI per rectangle rect[i] = {sx, sy, dx,
 * dy, width, height} from the client's plane at card offset `plane` (its front or back) to the leased scanout (card
 * offset, pitch in bytes); callers admit the boxes (drm_window_boxes_check). At most R128_MESA_WINDOW_RECTS. */
#define R128_MESA_WINDOW_RECTS 32u
int r128_mesa_present_rects(struct r128_mesa *,uint32_t scanout,uint32_t pitch,uint32_t plane,const uint32_t (*rect)[6],unsigned count);
/* fx-legacydrm round 5 (L.10): true once the client's first DRM_R128_FLIP
 * ran r128_do_init_pageflip (until r128_mesa_flip_cleanup): the CRTC shows
 * the client's planes and PRESENT is refused. */
bool r128_mesa_flipping(const struct r128_mesa *);
/* fx-legacydrm round 6 (R5-6): while flipping, the card offset of the plane
 * the module's last flip shows (r128_cce_dispatch_flip: back_offset when its
 * current_page became 1, front_offset when it became 0; r128_do_init_pageflip
 * front_offset) and that flip's frame age (LAST_FRAME_REG once it ran). */
bool r128_mesa_shown(const struct r128_mesa *,uint32_t *offset,uint32_t *frame);
/* The client's preclose (Linux r128_driver_preclose): the original
 * r128_do_cleanup_pageflip (the saved CRTC_OFFSET/CNTL back by MMIO, then
 * page 0 by the ring when page 1 is shown), the words submitted and proven
 * idle; then the saved registers written again, because page 0 here is the
 * client's private front plane, not the console the X server's front buffer
 * is. 0 without page flipping; an error leaves the scanout unproven (the
 * caller quarantines and keeps the heap). */
int r128_mesa_flip_cleanup(struct r128_mesa *);
/* Runs the original firmware parser and write order using owner's bounded
 * idle and register callbacks. Exact firmware is kept in linux-firmware/r128. */
int r128_mesa_load_microcode(const struct r128_mesa_host *,const void *,size_t);
struct drm_driver;
extern const struct drm_driver r128_mesa_drm_driver;
#endif
