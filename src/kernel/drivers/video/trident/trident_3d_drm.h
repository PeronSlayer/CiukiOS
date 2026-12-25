/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the Trident 3D session (fx-tridentxp round 3). Kernel side of the wire the client
 * keeps in sdk/mesa-historical/trident_wire.h with the same numbers (tests/host/test_trident_module.py compares
 * them). ONE frontend and ONE owner for every Trident 3D chip: the Blade engine (Blade3D 9880, CyberBlade i7
 * 8400/8420, i1 8500/8520, Ai1 8600/8620; verified register pairs executed in record order) and the XP engine
 * (BladeXP 9910, CyberBlade XPAi1 8820; verified command-DMA words read by the engine as a PCI bus master).
 *
 * The private DRM id of the family is 21 (fx-tridentxp round 3, the lead's note of 2026-11-28 20:42): the round-19
 * plan gave Trident 17, but the in-flight lanes took 17 (SiS 315, wt/sis315) and 19 (i740, wt/i740); 16 is the
 * Riva 128's and 20 the ViRGE's, so 21 is the first free number above every id on main and the lanes. The same
 * number is the opengl32 module family (GL_MODULE_FAMILY_TRIDENT). The OPEN reply's chipset is the PCI device
 * ID, which tells the client its engine. The
 * client is the Mesa 6.5.3 trident driver (sdk/mesa-historical) running on a RAM image of the leased video
 * memory; the kernel is the retained DRI1 owner (historical/dri_owner.c) with the independent verifiers
 * (historical/trident_verify.c, trident_xp_verify.c). One request is one copied record of the DRM transport:
 *   OPEN      the DRI choreography of the X server in one transaction: file, magic, authentication, context,
 *             DMA begin, TWO staging buffers granted (indices in the reply's aperture_pitch: index0 | index1 << 8);
 *             the XP engine is made a bus master. QUERY plans the layout only (no session).
 *   UPLOAD    region TRIDENT_DRM_REGION_STAGING + i: one stream into the granted staging buffer; regions
 *             CIUKI_DRM_TEXTURE..CIUKI_DRM_DEPTH: bounded copies into a plane of the leased VRAM through the
 *             kernel's own view (the client has no mapping).
 *   CONTROL   SUBMIT: a struct trident_drm_submit (buffer index, bytes): Blade bytes/12 pairs, XP bytes/4 words,
 *             verified on the core's immutable copy and executed (gpuhist_trident_dma_submit /
 *             gpuhist_trident_xp_dma_submit); IDLE: the engine drained; SWAP: the kernel copies the back plane
 *             into the screen (full-screen lease).
 *   READ      the same plane regions back (CPU pixel reads).
 *   CLOSE     file close (idle, alias revocation, grants and contexts reclaimed), then the owner's close.
 * A windowed OPEN (TRIDENT_DRM_OPEN_WINDOWED): the desktop's boxes reach the verifier before every CONTROL
 * (render3d_backend.drm_window_clip), the swap is PRESENT_WINDOW (the kernel copies the back plane into each
 * box), every windowed request gives the 2D accelerator back, and the screen plane is not transferable. */
#ifndef CIUKI_TRIDENT_3D_DRM_H
#define CIUKI_TRIDENT_3D_DRM_H
#include <stdint.h>

#define TRIDENT_DRM_DRIVER_ID 21u
/* CONTROL commands (ciuki_w32_render3d_args.resource) */
#define TRIDENT_DRM_CMD_SUBMIT 1u
#define TRIDENT_DRM_CMD_IDLE 2u
#define TRIDENT_DRM_CMD_SWAP 3u
/* ciuki_w32_render3d_args.resource of an OPEN through a window drawable */
#define TRIDENT_DRM_OPEN_WINDOWED 1u
/* UPLOAD/READ regions (ciuki_w32_render3d_args.format): CIUKI_DRM_TEXTURE (1) .. CIUKI_DRM_DEPTH (4), and the
 * staging buffers; ciuki_w32_render3d_args.resource is the offset inside the region. */
#define TRIDENT_DRM_REGION_STAGING 0x100u
#define TRIDENT_DRM_BUFFERS 2u
#define TRIDENT_DRM_BUFFER_BYTES 65536u
#define TRIDENT_DRM_MAX_TRANSFER 65536u
/* fx-tridentxp round 9 (lead decision 1): set in the QUERY/OPEN reply's aperture_pitch (above the two staging
 * indices of bits 0-15) when the desktop is X1R5G5B5 (15 bpp). The 3D planes stay R5G6B5; the screen plane (front)
 * holds the desktop's 5:5:5 pixels: the kernel converts the back plane after every lease swap and every window
 * present (since fx-gpuhist round 26 inside the copy: trident_3d_drm.c swap_converted, drm.c drm_convert_copy,
 * pixman's channel rule), and the client reads and writes
 * the front plane in 5:5:5 on its CPU path, never with the engine. */
#define TRIDENT_DRM_INFO_FRONT_X1R5G5B5 0x10000u
struct trident_drm_submit {
    uint32_t index;          /* the staging buffer the stream was uploaded to */
    uint32_t bytes;          /* Blade: a multiple of 12 (pairs); XP: a multiple of 4 (words) */
};
_Static_assert(sizeof(struct trident_drm_submit) == 8u, "trident wire record");

struct render3d_backend;
const struct render3d_backend *trident_3d_backend(void);
/* The owner's stop (a mode change, DOS full screen, shutdown) with the presenter held: closes the DRM client as
 * its CLOSE does, then the service. 0, or the refusal that the 2D owner turns into a quarantine of its stop. */
int trident_3d_drm_stop(void);
#endif
