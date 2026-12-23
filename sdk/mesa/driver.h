/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_MESA_DRIVER_H
#define CIUKI_MESA_DRIVER_H
#include "device.h"
struct cm_driver {
    uint32_t id;
    void *(*create)(const struct cm_display *,void *);
    void (*destroy)(void *);
    int (*make_current)(void *);
    int (*swap)(void *);
    int (*finish)(void *);
    void (*cost)(void *,struct cm_cost *);
    int (*wire_control)(void *,cm_exchange,unsigned,void *,size_t);
    int (*share)(void *,void *);
    /* Largest CIUKI_DRM_UPLOAD/READ record this family's kernel transfer
     * accepts (render3d_wire_valid allows at most 262144). */
    uint32_t transfer_bytes;
    /* q3vid: the device (the display.opaque of its contexts) is admitted
     * again after its kernel client could not take requests: resumed on the
     * client it kept (a paused, composed lease: sdk/mesa/device.c resume) or
     * reopened on a new client (cm_device_follow, after `reopened` below).
     * Make the next submission reload the complete hardware state (another
     * user may have driven the engine meanwhile). The client's allocations
     * and event numbers stay valid on a resume: work that belongs to a new
     * kernel client goes in `reopened`. Non-NULL is also the capability
     * flag of the lost-device path (exchange, cm_device_follow); NULL when
     * the family cannot restore its device memory. */
    void (*rebound)(void *device);
    /* fx-d3dsav round 2: this family's kernel display provider loads the
     * device gamma ramp of a full-screen lease into the hardware colormap
     * (W32_DISPLAY_GAMMA with W32_DISPLAY_GAMMA_HARDWARE), so the GL
     * provider may present device gamma and WineD3D may offer
     * D3DCAPS2_FULLSCREENGAMMA (opengl32 gl_caps_gamma). 0: no such path. */
    uint32_t lease_gamma;
    /* fx-d3dsav round 4: this family's kernel DRM driver copies a windowed
     * client's plane into the window's visible boxes (drm_driver
     * present_window, CIUKI_DRM_PRESENT_WINDOW; fx-glwindow), so a window
     * drawable's swap reaches the screen on the GPU and WineD3D may bind a
     * windowed Direct3D 7 target to its back buffer (opengl32
     * gl_present_source with source 0 on a window drawable). 0: no such
     * path, the window keeps the upstream route. */
    uint32_t window_present;

    /* fx-gpuplat round 2 (docs/design/gpu-platform-complete.md 7.2): the
     * family's memory is GEM buffer objects of a whole Linux DRM module,
     * reached only through display.ioctl (the libdrm personality of the
     * Gallium module, sdk/gallium/cg_drm.h). The kernel layout reports no
     * card heap, texture heap, AGP heap or aperture (all zero), so the
     * device keeps no RAM images, has no upload/span path and nothing to
     * replay. 0: the classic DRI1 device. */
    uint32_t buffer_objects;
    /* -1 queries support; nonnegative sets the DRI drawable interval. */
    int (*swap_interval)(void *,int);
    int (*wait_swap)(void *);
    /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10), optional:
     * nonzero once the device's DRI1 module page-flipped the client's planes
     * (cm_display.page_flip, Mesa's FLIP instead of the swap blit): every
     * swap then shows its frame itself and the kernel refuses PRESENT. */
    int (*flipped)(void *);

    /* Private native/PE device bootstrap. Called once before the first
     * application context on a newly opened device, never on QUERY. Render
     * only to hidden BOs through a fresh nonshared context and destroy it
     * before returning. A failure makes this device unusable; the caller
     * closes it and selects its software provider. No admission is published
     * by this callback: the kernel still owns the generation and attempt. */
    int (*bootstrap)(const struct cm_display *);
    /* fx-i740 round 5, optional: the family writes its AGP heap's RAM image
     * (cm_display.agp) only through display.upload, with its own source
     * bytes; the device then keeps the image sparse (sdk/mesa/device.c
     * agp_sparse_*: address space for the whole heap, a granule backed at
     * its first upload, the bytes copied in for the replay). 0: the image is
     * allocated whole and the family writes texels into it before upload. */
    uint32_t agp_sparse;
    /* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN), optional: the family's
     * kernel driver serves render clients (a KMS-era module with a render
     * node), so a capability device (cm_device_probe) opens one and its
     * display gets the device's ioctl (cm_display.render). 0: the probe
     * sends no device request (DRI1 and module families). */
    uint32_t render_node;
    /* A private process BO transport may retain refused UNMAP callbacks.
     * Drain them before freeing display.opaque; refusal retains the device
     * and its kernel client for a later cm_device_close retry. */
    int (*retire)(void *device);
    /* Private DRI loader: replace drawable storage, keep the GL context. */
    int (*resize)(void *context, unsigned width, unsigned height);
    void (*texture_stats)(void *context, struct cm_texture_stats *);
    /* fx-chromefin part 16 (review r7 finding 1), optional, last so that the
     * positional initializers above keep their meaning:
     * cm_device_follow opened a new kernel client for the device and its
     * replay succeeded. Everything the old client held is gone: its
     * allocations (UniChrome's DRM_VIA_ALLOCMEM ranges), its event and
     * fence numbers, its pending command stream. Called once per reopen,
     * before `rebound`; never on a resume of the same client. */
    void (*reopened)(void *device);
    /* fx-recland Part 2 (review r1 finding 2), optional, last as `reopened`:
     * the family's libdrm drmGetLock sends the DRM core DRM_IOCTL_LOCK and
     * DRM_IOCTL_UNLOCK through display.ioctl to its kernel module
     * (UniChrome: dri_platform.c kernel_lock). Returns the hardware lock word
     * the device's client sees (the module's SAREA through the client's live
     * view), NULL while it has none. sdk/mesa/device.c then leaves the
     * module's contention answer to such a LOCK, and any transient answer to
     * such an UNLOCK, unconverted (exchange, lock_wait): the loader waits as
     * Linux's blocking DRM_IOCTL_LOCK does instead of pausing the device.
     * NULL: every answer keeps the lease rules, as before. */
    const volatile unsigned *(*lock_word)(void *device);
};
extern const struct cm_driver *const cm_drivers[];
int cm_option_set(void *,const char *,int);
/* Private eviction hint. Zero denotes a display without a device counter. */
void *cm_device_staging(void *,size_t); /* the wire_control opaque; retained, not freed by the caller */
#endif
