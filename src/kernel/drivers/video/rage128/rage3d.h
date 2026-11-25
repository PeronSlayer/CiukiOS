/* Retained pure compiler; hardware uses the complete Mesa/DRM port.
 * See docs/design/f7-family-ati-rage128.md. GPL-2.0-only. */
#ifndef CIUKI_RAGE3D_PRIVATE_H
#define CIUKI_RAGE3D_PRIVATE_H
#include "../render3d.h"
#define R1283D_STATE_WORDS 128u
#define R1283D_TEXTURE_MIN (256u * 1024u)
/* Proposed claimed-heap description, never a claim or mapping itself. */
struct r1283d_device {
    struct render3d_extent heap;
    uint32_t texture_bytes;
    uint32_t width;
    uint32_t height;
    struct r128_mesa_owner *mesa_owner; /* existing owner, absent until CCE qualification */
};
struct r1283d_texture_layout {
    uint32_t bytes;
    uint32_t size_pitch;
    uint32_t offset[R3D_MIPS]; /* hardware bank order, smallest level first */
};
int r1283d_texture_layout(const struct render3d_resource *, struct r1283d_texture_layout *);
uint32_t r1283d_fixed_ieee(int32_t, unsigned);
/* Vertex bytes only: no conjectured inline CCE primitive packet header. */
int r1283d_vertex_words(const struct render3d_request *, unsigned, uint32_t [27], unsigned *, uint32_t *);
/* Linux v6.1 dispatch_vertex's source-backed memory-vertex command. DMA
 * address space/ownership must be established by a future real transport. */
int r1283d_primitive_packet(struct render3d_extent, uint32_t, uint32_t, uint32_t, uint32_t [5]);
int r1283d_layout(void *, struct render3d_resource *);
int r1283d_validate(void *, const struct render3d_request *, struct render3d_resource *const [R3D_REFS]);
/* PACKET0 state only, constructed after all validation. On failure the output
 * and word count are unchanged. No user-supplied register stream is trusted. */
int r1283d_compile_state(const struct r1283d_device *, const struct render3d_request *,
                  struct render3d_resource *const [R3D_REFS], uint32_t [R1283D_STATE_WORDS], unsigned *);
int r1283d_check_state_stream(const struct r1283d_device *, const struct render3d_request *,
                       struct render3d_resource *const [R3D_REFS], const uint32_t *, unsigned);
/* The legacy compiler exposes no raw-draw capabilities. The DRM hook uses
 * the nominated existing owner and private PCI CCE transport. */
const struct render3d_backend *r1283d_backend(void);
struct r128_engine;
struct vfs;
struct r128_engine *r128_mesa_display(uint32_t,struct vfs **,uint32_t *);
int r128_mesa_display_master(int);
int r128_mesa_display_write_byte(unsigned,uint8_t);
int r128_mesa_owner_prepare(uint32_t) __attribute__((weak));
int r128_mesa_owner_attach(struct render3d_service *,const struct render3d_host *,uint32_t) __attribute__((weak));
int r128_mesa_owner_reserve(void *) __attribute__((weak));
void r128_mesa_owner_unreserve(void *) __attribute__((weak));
int r128_mesa_owner_stop(void) __attribute__((weak));
/* fx-legacydrm round 3 (lead decision 6): suspend (false) / resume (true)
 * with the DRM client kept open; 0 without a client. The display owner's
 * power path calls it with the presenter held (mesa-drm-port.md L.7.3). */
int r128_mesa_owner_power(bool) __attribute__((weak));
void r128_mesa_owner_detach(struct render3d_service *,void *) __attribute__((weak));
void r128_mesa_owner_lost(void *) __attribute__((weak));
#endif
