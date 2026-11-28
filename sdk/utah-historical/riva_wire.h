/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-gpuhist round 16): the private DRM numbers of the Riva 128 (NV03) 3D
 * session, client side. The kernel keeps the same numbers in
 * src/kernel/drivers/video/riva128/nv3_3d_drm.h and the plane regions in abi.h
 * (CIUKI_DRM_TEXTURE..CIUKI_DRM_DEPTH); tests/host/test_gpuhist_utah.py compares them.
 * No abi.h include: the module's PE and ELF builds do not see the kernel headers. */
#ifndef CIUKI_RIVA_WIRE_H
#define CIUKI_RIVA_WIRE_H
#define CIUKI_RIVA_DRIVER_ID 16u
#define CIUKI_RIVA_CHIPSET 0x0018u
/* CONTROL commands (ciuki_w32_render3d_args.resource) */
#define CIUKI_RIVA_CMD_SUBMIT 1u /* `bytes`/8 (offset, value) little endian word pairs */
#define CIUKI_RIVA_CMD_IDLE 2u   /* no payload; answers once the engine drained everything */
/* fx-gpuhist round 20: ciuki_w32_render3d_args.resource of an OPEN through a window drawable (the kernel's
 * RIVA128_DRM_OPEN_WINDOWED, src/kernel/drivers/video/riva128/nv3_3d_drm.h; a host test compares them): the
 * client draws into its back plane, whose own origin is the window's origin (x = y = 0, width and height
 * the drawable's), and PRESENT_WINDOW has the kernel copy it into the window's visible boxes. */
#define CIUKI_RIVA_OPEN_WINDOWED 1u
/* UPLOAD/READ regions (ciuki_w32_render3d_args.format); offsets are relative to the region */
#define CIUKI_RIVA_REGION_TEXTURE 1u
#define CIUKI_RIVA_REGION_FRONT 2u
#define CIUKI_RIVA_REGION_BACK 3u
#define CIUKI_RIVA_REGION_DEPTH 4u
/* One CONTROL record: at most this many pairs (the kernel's NV3_3D_MAX_PAIRS); one transfer
 * record: at most this many bytes (the client chunks larger ranges). */
#define CIUKI_RIVA_MAX_PAIRS 4096u
#define CIUKI_RIVA_TRANSFER_BYTES 65536u
#endif
