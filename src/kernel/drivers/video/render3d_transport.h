/* Copied worker dispatch; no user pointers or display authority. GPL-2.0-only */
#ifndef CIUKI_RENDER3D_TRANSPORT_H
#define CIUKI_RENDER3D_TRANSPORT_H
#include "render3d.h"
#include <ciuki/present_abi.h>
/* Refuse oversized/irrelevant payloads before allocating staging RAM. */
static inline bool render3d_wire_valid(const struct ciuki_w32_render3d_args *a)
{
    if (a->result || a->error || a->bytes>CIUKI_R3D_WIRE_LIMIT) return false;
    switch (a->action) {
    case CIUKI_R3D_DRM:
        switch(a->kind) {
        /* fx-legacydrm round 5: or the record of earlier SDKs, without
         * flags (abi.h CIUKI_DRM_INFO_V1_BYTES). */
        case CIUKI_DRM_QUERY: case CIUKI_DRM_OPEN:
        case CIUKI_DRM_BUFFERS:   /* fx-r300 c24 (abi.h): the same record as OPEN's */
            return a->bytes==sizeof(struct ciuki_drm_info) || a->bytes==CIUKI_DRM_INFO_V1_BYTES;
        /* fx-q3cpu round 5: PRESENT_PLANE carries no payload either (the
         * plane is the resource); drm_dispatch checks it as PRESENT. */
        case CIUKI_DRM_CLOSE: case CIUKI_DRM_PRESENT: case CIUKI_DRM_PRESENT_PLANE: case CIUKI_DRM_PRESENT_WINDOW:
            return !a->bytes;
        case CIUKI_DRM_CONTROL: return a->bytes<=327680u;
        /* fx-q3cpu round 3: one ciuki_drm_cmdbuf_ref, or none; round 5: or
         * one ciuki_drm_ioctl_ref (the other ports). */
        case CIUKI_DRM_CONTROL_REF: return !a->bytes || a->bytes==sizeof(struct ciuki_drm_cmdbuf_ref) ||
            a->bytes==sizeof(struct ciuki_drm_ioctl_ref);
        case CIUKI_DRM_UPLOAD: case CIUKI_DRM_READ: return a->bytes && a->bytes<=262144u;
        /* fx-anim3d: the desktop client's boxes (a drawable record). */
        case CIUKI_DRM_PRESENT_BOXES: return a->bytes==sizeof(struct ciuki_present_drawable);
        /* fx-legacydrm: one ciuki_drm_wait_vblank (copied in and back). */
        case CIUKI_DRM_WAIT_VBLANK: return a->bytes==sizeof(struct ciuki_drm_wait_vblank);
        case CIUKI_DRM_AGES: return a->bytes==sizeof(struct ciuki_drm_ages);
        default: return false;
        }
    case CIUKI_R3D_QUERY: return a->bytes==sizeof(struct ciuki_r3d_caps);
    case CIUKI_R3D_SUBMIT: return a->bytes==sizeof(struct ciuki_r3d_draw);
    case CIUKI_R3D_OPEN: case CIUKI_R3D_CLOSE: case CIUKI_R3D_RESOURCE:
    case CIUKI_R3D_FREE: case CIUKI_R3D_WAIT: case CIUKI_R3D_PRESENT_WINDOW: return !a->bytes;
    case CIUKI_R3D_READ: case CIUKI_R3D_UPLOAD: case CIUKI_R3D_PRESENT:
        /* Canonical color attachments can span the qualified display. The
         * dispatcher still checks the exact owned resource size/format. */
        return a->bytes && a->bytes<=R3D_MAX_SIZE*R3D_MAX_SIZE*4u;
    case CIUKI_R3D_TEXTURE: return a->bytes && a->levels && a->levels<=R3D_MIPS &&
        a->width && a->height && a->width<=1024 && a->height<=1024;
    default: return false;
    }
}
struct render3d_transport {
    struct render3d_service *service;
    void *present_ctx;
    /* NULL pixels: direct native path only, -EOPNOTSUPP when presentation
     * needs the CPU copy; the dispatcher then reads back and calls again. */
    int (*present)(void *, uint32_t, const struct ciuki_w32_render3d_args *, const void *, uint32_t);
};
/* fx-glwindow: PRESENT_WINDOW goes, after the fence and owned-linear proof,
 * to display_drawable_present (core/display_drawable.c; <ciuki/display.h>)
 * with present_ctx; the drawable authority and the clip boxes are its own.
 * Weak: without it (fixtures) the windowed swap is -EOPNOTSUPP and the
 * client composes in RAM. */
int render3d_transport_dispatch(struct render3d_transport *, uint32_t,
    struct ciuki_w32_render3d_args *, void *, uint32_t);
/* fx-glperf: the same dispatch with frame-sized staging for the CPU
 * presentation path only. A PRESENT may then arrive with NULL data: the
 * direct GPU path needs no staging, and a 1024x768 frame no longer costs a
 * 3 MiB allocation and two zero fills per SwapBuffers (T23 b768d41c: 236 of
 * 261 kernel samples/s of gfxdemo on the memset/memmove page). scratch
 * returns at least the requested bytes owned by the caller, or NULL. */
int render3d_transport_dispatch_staged(struct render3d_transport *, uint32_t,
    struct ciuki_w32_render3d_args *, void *, uint32_t,
    void *(*scratch)(void *, uint32_t), void *scratch_ctx);
void render3d_wire_caps(const struct render3d_service *, struct ciuki_r3d_caps *);
void render3d_filter_caps(const struct ciuki_r3d_caps *,
    const struct ciuki_w32_render3d_args *, struct ciuki_r3d_caps *);
/* fx-d3d89 round 4 (lead decision 2): the system OpenGL's snapshot of a
 * wire snapshot (render3d_backend.system_gl_caps), and the QUERY verdict
 * that filters the snapshot its resource field names (abi.h
 * CIUKI_R3D_QUERY_SYSTEM_GL: the system OpenGL's, otherwise the native
 * encoder's). */
void render3d_wire_system_gl(const struct render3d_service *, const struct ciuki_r3d_caps *,
    struct ciuki_r3d_caps *);
void render3d_filter_query(const struct ciuki_r3d_caps *, const struct ciuki_r3d_caps *,
    const struct ciuki_w32_render3d_args *, struct ciuki_r3d_caps *);
int render3d_upload(struct render3d_service *, uint32_t, uint32_t, uint32_t, const void *, size_t);
void w32_render3d_poll(void);
/* fx-q3submit: between polls, once a tick: the open DRM client's deferred
 * command words that fit its engine now (drm.h drm_driver drain). Never
 * waits. true while words still wait (call again next tick). */
bool w32_render3d_drain(void);
#endif
