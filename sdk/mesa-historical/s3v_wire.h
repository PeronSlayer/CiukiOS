/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 20): the private DRM numbers of the ViRGE (5631) 3D session, client side. The
 * kernel keeps the same numbers in src/kernel/drivers/video/s3virge/s3v_3d_drm.h (the DRI1 frontend: OPEN
 * choreography, staged DMA words, verified SUBMIT, the kernel's own SWAP); tests/host/test_gpuhist_s3v_module.py
 * compares them. No abi.h include: the headers of the archive and the module see different vocabularies. */
#ifndef GPUHIST_S3V_WIRE_H
#define GPUHIST_S3V_WIRE_H
#define GPUHIST_S3V_DRIVER_ID 20u
#define GPUHIST_S3V_CHIPSET 0x5631u
/* CONTROL commands (ciuki_w32_render3d_args.resource) */
#define GPUHIST_S3V_CMD_SUBMIT 1u
#define GPUHIST_S3V_CMD_IDLE 2u
#define GPUHIST_S3V_CMD_SWAP 3u
/* ciuki_w32_render3d_args.resource of an OPEN through a window drawable: the windowed session. A window drawable's
 * OPEN without it is refused (-EOPNOTSUPP), which is how the module learns the request was a window's. */
#define GPUHIST_S3V_OPEN_WINDOWED 1u
/* UPLOAD/READ regions (ciuki_w32_render3d_args.format); offsets are relative to the region. The planes are
 * CIUKI_DRM_TEXTURE (1) .. CIUKI_DRM_DEPTH (4); the staging buffers are GPUHIST_S3V_REGION_STAGING + slot. */
#define GPUHIST_S3V_REGION_TEXTURE 1u
#define GPUHIST_S3V_REGION_FRONT 2u
#define GPUHIST_S3V_REGION_BACK 3u
#define GPUHIST_S3V_REGION_DEPTH 4u
#define GPUHIST_S3V_REGION_STAGING 0x100u
/* The kernel grants two staging buffers at OPEN; their indices are in the reply's aperture_pitch
 * (index0 | index1 << 8). */
#define GPUHIST_S3V_BUFFERS 2u
#define GPUHIST_S3V_BUFFER_BYTES 65536u
#define GPUHIST_S3V_SAREA_BYTES 608u
#define GPUHIST_S3V_TRANSFER_BYTES 65536u
/* CONTROL SUBMIT record: the staging buffer the words were uploaded to, their length, and the client SAREA
 * (S3VSAREARec of the original client, copied untrusted; dirty/vertex_prim are scalars of the original
 * module's record that the Mesa 6.5.3 client never writes: 0 and -1). */
struct gpuhist_s3v_wire_submit {
    unsigned index;
    unsigned bytes;
    unsigned dirty;
    int vertex_prim;
    unsigned char sarea[GPUHIST_S3V_SAREA_BYTES];
};
_Static_assert(sizeof(struct gpuhist_s3v_wire_submit) == 16u + GPUHIST_S3V_SAREA_BYTES, "s3v wire record");
#endif
