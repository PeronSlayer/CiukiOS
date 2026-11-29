/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the ViRGE 3D session (fx-gpuhist round 20). Kernel side of the wire the client
 * (sdk/mesa-historical/s3v_wire.h keeps the same numbers; tests/host/test_gpuhist_s3v_module.py compares them).
 *
 * The private DRM id of the family is 20 (round 19 decision 3: Riva 128 16, Trident 17, SiS 315 18, i740 19,
 * ViRGE 20). The client is the Mesa 6.5.3 s3v driver (sdk/mesa-historical) running on a RAM image of the leased
 * video memory; the kernel is the DRI1 owner (historical/dri_owner.c) with the full D5 verifier
 * (historical/s3v_verify.c). One request is one copied record of the shared DRM transport:
 *   OPEN      the DRI choreography of the X server in one transaction: file, magic, authentication, context,
 *             DMA begin, TWO staging buffers granted (their indices are in the reply's aperture_pitch:
 *             index0 | index1 << 8); QUERY plans the layout only (no session).
 *   UPLOAD    region S3V_DRM_REGION_STAGING + i: the words of one DMA stream into the granted staging buffer
 *             (gpuhist_dri_transport_upload); regions CIUKI_DRM_TEXTURE..CIUKI_DRM_DEPTH: bounded copies into
 *             the plane of the leased VRAM through the kernel's own view (the client has no mapping).
 *   CONTROL   SUBMIT: a struct s3v_drm_submit (buffer index, bytes, SAREA snapshot) executed by
 *             gpuhist_s3v_dma_submit after the verifier read exactly that staged copy; IDLE: the engine drained;
 *             SWAP: the kernel's own BitBLT of the back plane onto the screen (decision 6: Mesa's s3vSwapBuffers
 *             ignores the cliprects and the 3D grammar refuses 2D commands).
 *   READ      the same regions back (CPU pixel reads).
 *   CLOSE     file close (idle, alias revocation, grants and contexts reclaimed), then the owner's close. */
#ifndef CIUKI_S3VIRGE_DRM_H
#define CIUKI_S3VIRGE_DRM_H
#include <stdint.h>

#define S3V_DRM_DRIVER_ID 20u
#define S3V_DRM_CHIPSET 0x5631u
/* CONTROL commands (ciuki_w32_render3d_args.resource) */
#define S3V_DRM_CMD_SUBMIT 1u
#define S3V_DRM_CMD_IDLE 2u
#define S3V_DRM_CMD_SWAP 3u
/* ciuki_w32_render3d_args.resource of an OPEN through a window drawable: the client draws into its back plane
 * and the kernel copies it into the window's boxes (PRESENT_WINDOW); the screen plane is not its own. */
#define S3V_DRM_OPEN_WINDOWED 1u
/* UPLOAD regions (ciuki_w32_render3d_args.format): CIUKI_DRM_TEXTURE (1) .. CIUKI_DRM_DEPTH (4), and the staging
 * buffers; ciuki_w32_render3d_args.resource is the offset inside the region. */
#define S3V_DRM_REGION_STAGING 0x100u
#define S3V_DRM_BUFFERS 2u
/* The bytes of the original client's SAREA (S3VSAREARec = nbox, 8 clip rects, 65 texture regions, texAge,
 * last_enqueue/dispatch/quiescent, ctxOwner), copied untrusted: it selects no resource. */
#define S3V_DRM_SAREA_BYTES 608u
struct s3v_drm_submit {
    uint32_t index;          /* the staging buffer the words were uploaded to */
    uint32_t bytes;          /* the words' length in bytes (multiple of 4, at most the buffer size) */
    uint32_t dirty;          /* untrusted client SAREA fields (never an authority) */
    int32_t vertex_prim;
    uint8_t sarea[S3V_DRM_SAREA_BYTES];
};
_Static_assert(sizeof(struct s3v_drm_submit) == 16u + S3V_DRM_SAREA_BYTES, "s3v wire record");
#define S3V_DRM_MAX_TRANSFER 65536u

struct render3d_backend;
const struct render3d_backend *s3virge_3d_backend(void);
/* The owner's stop (a mode change, DOS full screen, shutdown) with the presenter held: closes the DRM client as
 * its CLOSE does, then the service. 0, or the refusal that the 2D owner turns into a quarantine of its stop. */
int s3virge_3d_drm_stop(void);
#endif
