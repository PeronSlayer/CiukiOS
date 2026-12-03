/* SPDX-License-Identifier: MIT
 * CiukiOS addition: the client's view of the Intel740 DRM wire (fx-i740 round 3).
 * Kernel side: src/kernel/drivers/video/i740/i740_3d_drm.h (I740_DRM_*); a host
 * test compares the numbers. ciuki_drm_info.driver of the family, its chipset,
 * and the CIUKI_DRM_CONTROL commands (ciuki_w32_render3d_args.resource):
 * SUBMIT carries `bytes`/4 instruction dwords, IDLE carries nothing. */
#ifndef CIUKI_I740_WIRE_H
#define CIUKI_I740_WIRE_H
#define CM_I740_DRIVER_ID 19u
#define CM_I740_CHIPSET 0x7800u
#define CM_I740_CMD_SUBMIT 1u
#define CM_I740_CMD_IDLE 2u
#define CM_I740_MAX_DWORDS 8192u
#endif
