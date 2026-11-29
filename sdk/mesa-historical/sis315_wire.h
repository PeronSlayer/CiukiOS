/* SPDX-License-Identifier: MIT
 * CiukiOS addition: the client's view of the SiS 315/330 DRM wire (fx-sis315 round 3).
 * Kernel side: src/kernel/drivers/video/sis/sis315_3d_gl.h (SIS315_DRM_*) and sis315_3d_verify.h
 * (SIS315_3D_MAX_WORDS); tests/host/test_sis315.py compares the numbers. ciuki_drm_info.driver of
 * the family and the CIUKI_DRM_CONTROL commands (ciuki_w32_render3d_args.resource): SUBMIT carries
 * `bytes`/4 command words in the grammar of docs/design/sis315-3d-commands.md, IDLE nothing. */
#ifndef CIUKI_SIS315_WIRE_H
#define CIUKI_SIS315_WIRE_H
#define CM_SIS315_DRIVER_ID 17u
#define CM_SIS315_CMD_SUBMIT 1u
#define CM_SIS315_CMD_IDLE 2u
#define CM_SIS315_MAX_WORDS 16384u
#endif
