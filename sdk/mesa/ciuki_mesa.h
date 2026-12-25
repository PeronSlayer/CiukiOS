/* SPDX-License-Identifier: MIT
 * Private static DRI loader boundary; not an installed SDK header. */
#ifndef CIUKI_MESA_PRIVATE_H
#define CIUKI_MESA_PRIVATE_H
#include <stddef.h>
#include <stdint.h>
struct ciuki_drm_wait_vblank; /* abi.h */
struct ciuki_drm_ages; /* abi.h */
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
    /* fx-legacydrm + fx-cxwglswap (one hook, round 5 of fx-legacydrm):
     * libdrm drmWaitVBlank through CIUKI_DRM_WAIT_VBLANK (abi.h), the
     * request in and the reply out (Linux drm_wait_vblank_ioctl semantics:
     * relative requests come back absolute, the kernel validates the type
     * bits). Mesa's driWaitForVBlank and the WGL_EXT_swap_control interval
     * reach it only through the libdrm personality (dri_platform.c).
     * Returns native negative errno; NULL, or -EOPNOTSUPP from the kernel,
     * when the family has no installed interrupt. */
    int (*wait_vblank)(void *,struct ciuki_drm_wait_vblank *);
    /* fx-legacydrm round 5, optional: CIUKI_DRM_AGES (abi.h), the family's
     * completion ages a Linux client reads from the device's registers
     * (Radeon: GUI_SCRATCH_REG0-3); -EOPNOTSUPP for a family without. */
    int (*ages)(void *,struct ciuki_drm_ages *);
    /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10): the kernel
     * laid this client out for its module's page flip (ciuki_drm_info flags
     * CIUKI_DRM_INFO_PAGE_FLIP): a double-buffered context advertises
     * pfAllowPageFlip in its SAREA, as the X.Org DDX does when it enables
     * page flipping, and Mesa's swap becomes the DRM FLIP. */
    uint32_t page_flip;
    /* fx-voodoo12 round 4, optional (NULL: none), last so that a module
     * that never reads it is unaffected: opengl32's reader of a value under
     * HKEY_LOCAL_MACHINE\<path>, as Glide3x cvg's GetRegistryKey reads the
     * 3dfx control panel's settings (third_party/glide3x/glide3x/cvg/init/
     * parse.c:1028-1052: RegQueryValueEx; a REG_SZ as it is, a REG_DWORD
     * printed with "%lu", any other type absent). Writes the text NUL-
     * terminated into value and returns its length, 0 when the key or value
     * is absent or does not fit. A module cannot import advapi32 (it
     * imports only msvcrt and kernel32); the 3D add-in board's module binds
     * it as its Glide's registry (sdk/voodoo/mesa/frontend.c), so the
     * Display page's refresh, gamma and swap interval reach OpenGL programs
     * as they reach Glide games. Other families ignore it. */
    unsigned (*registry)(const char *path,const char *name,char *value,unsigned bytes);
    /* fx-r300 c24 (abi.h CIUKI_DRM_BUFFERS; design f7-family-radeon-r300.md
     * 21.42), optional (NULL: none), last as registry: a DRI2 client's
     * DRI2GetBuffers after the display server's DRI2InvalidateBuffers. A
     * request that named an invalidated buffer answered -ESTALE (the frame
     * was not shown); this asks the open client's layout again at the
     * drawable's current width x height and returns the new front, back and
     * color_pitch (a back is imported by name again, as after OPEN). 0 or
     * the kernel's negative errno. */
    int (*buffers)(void *opaque,uint32_t width,uint32_t height,uint32_t *front,uint32_t *back,uint32_t *color_pitch);
    /* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN), last as registry: a
     * read_only (capability) display whose ioctl reaches a render client of
     * the family's device, the file a Linux process opens on the render node
     * (/dev/dri/renderD128). Its requests are the family's DRM_RENDER_ALLOW
     * ioctls (the kernel answers EACCES for the rest); it presents nothing
     * and has no upload or span path. The family creates its screen on it
     * as upstream creates one on a render node. 0: no device requests at
     * all (every ioctl answers EACCES). */
    uint32_t render;
    /* fx-chromefin part 16 (review r7 finding 4), optional (NULL: never),
     * last as registry: nonzero while the device discards its lease-bound
     * requests (sdk/mesa/device.c: the kernel retired its client, or the
     * lease is paused). A request answered 0 while this is nonzero did not
     * reach the kernel; the family asks after the request. */
    int (*lost)(void *opaque);
};
void cm_platform_initialize(void);
void cm_platform_shutdown(void);
struct cm_context *cm_create(const struct cm_display *,struct cm_context *share);
void cm_destroy(struct cm_context *);
int cm_make_current(struct cm_context *);
/* Private module boundary, not an installed SDK or OpenGL entry point. */
int cm_resize(struct cm_context *,unsigned width,unsigned height);
int cm_swap(struct cm_context *);
int cm_finish(struct cm_context *);
int cm_swap_control(struct cm_context *);
int cm_set_swap_interval(struct cm_context *,int);
int cm_wait_swap(struct cm_context *); /* Selected-plane present without a DRI buffer swap. */
/* fx-legacydrm round 5: the device page-flips (cm_driver.flipped): a swap
 * already showed its frame; no PRESENT follows (the kernel refuses it). */
int cm_flipped(struct cm_context *);

void *cm_get_proc(const char *);
int cm_share(struct cm_context *,struct cm_context *);
void cm_error(unsigned);
/* Submission/driver accounting, no inferred hardware-pixel claims. */
struct cm_cost { uint64_t submissions,command_bytes,vertex_bytes,draws,upload_bytes,software_spans; uint32_t fallback_mask; int error; };
void cm_get_cost(struct cm_context *,struct cm_cost *);
/* Classic module only. Sample the free list on the one-second boundary,
 * never in cm_get_cost (also called from the dispatch path). */
struct cm_texture_stats {
    uint32_t textured,untextured,lru,mru,nonalloc,parameters;
    /* used: bytes held by texture objects and reserved regions; largest:
     * the largest free block. fx-hllight: placeholder, the bytes held by
     * evictable placeholders (texmem.c driTexturesGone with in_use 0: no
     * texture, not reserved; the whole heap after driAgeTextures resets an
     * uninitialized SAREA LRU), which driAllocateTexture frees without an
     * upload. */
    struct { uint32_t size,used,largest,placeholder; } heap[2];
};
int cm_get_texture_stats(struct cm_context *,struct cm_texture_stats *);
#endif
