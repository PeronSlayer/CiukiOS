/* SPDX-License-Identifier: MIT
 * Private static DRI loader boundary; not an installed SDK header. */
#ifndef CIUKI_MESA_PRIVATE_H
#define CIUKI_MESA_PRIVATE_H
#include <stddef.h>
#include <stdint.h>
struct cm_context;
struct cm_display {
    uint32_t driver,chipset,width,height,color_bits,depth_bits;
    int double_buffer;
    int read_only; /* Capability context: no renderer submission or device memory. */
    uint32_t alpha_bits,stencil_bits;
    uint32_t front,back,depth,color_pitch,depth_pitch,texture,texture_bytes;
    unsigned char *framebuffer;
    unsigned char *aperture;
    uint32_t framebuffer_bytes,aperture_bytes,aperture_pitch;
    void *opaque;
    int (*ioctl)(void *,unsigned,void *,size_t);
    int (*upload)(void *,uint32_t,const void *,uint32_t);
    int (*span)(void *,int);
    /* fx-agpport: the client's AGP texture heap (kernel ciuki_drm_info):
     * its GPU address, size and RAM shadow. upload() takes card offsets
     * and addresses inside this heap. Zero bytes without AGP. */
    uint32_t agp_texture,agp_texture_bytes;
    unsigned char *agp;
    /* Optional: span access restricted to a plane mask (bit 0 front, 1 back,
     * 2 depth); NULL means span() moves all three planes. */
    int (*span_planes)(void *,int,unsigned);
    /* Primary CRTC only, libdrm sequence semantics. Relative 0 queries the
     * counter; absolute waits use the wrapping 32-bit sequence. No signals
     * or secondary CRTC requests. Returns native negative errno. */
    int (*wait_vblank)(void *,int relative,uint32_t sequence,uint32_t *reply);

};
void cm_platform_initialize(void);
void cm_platform_shutdown(void);
struct cm_context *cm_create(const struct cm_display *,struct cm_context *share);
void cm_destroy(struct cm_context *);
int cm_make_current(struct cm_context *);
int cm_swap(struct cm_context *);
int cm_finish(struct cm_context *);
int cm_swap_control(struct cm_context *);
int cm_set_swap_interval(struct cm_context *,int);
int cm_wait_swap(struct cm_context *); /* Selected-plane present without a DRI buffer swap. */

void *cm_get_proc(const char *);
int cm_share(struct cm_context *,struct cm_context *);
void cm_error(unsigned);
/* Submission/driver accounting, no inferred hardware-pixel claims. */
struct cm_cost { uint64_t submissions,command_bytes,vertex_bytes,draws,upload_bytes,software_spans; uint32_t fallback_mask; int error; };
void cm_get_cost(struct cm_context *,struct cm_cost *);
#endif
