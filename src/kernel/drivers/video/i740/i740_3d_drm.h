/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the Intel740 3D session (fx-i740 round 3). */
#ifndef CIUKI_I740_3D_DRM_H
#define CIUKI_I740_3D_DRM_H
#include <stdint.h>

/* The private DRM numbers of this family (ciuki_drm_info.driver 19: the id the
 * directive reserved, after Riva 128's 16; sdk/win32/opengl32/module.h
 * GL_MODULE_FAMILY_I740 and sdk/mesa-historical/i740/i740_wire.h keep the same
 * numbers, a host test compares them). CONTROL commands
 * (ciuki_w32_render3d_args.resource): SUBMIT carries `bytes`/4 instruction
 * dwords of the grammar in docs/design/i740-3d-commands.md (little endian),
 * at most I740_3D_MAX_DWORDS; IDLE carries nothing and answers once the engine
 * drained everything the client submitted. */
#define I740_DRM_DRIVER_ID 19u
#define I740_DRM_CHIPSET 0x7800u
#define I740_DRM_CMD_SUBMIT 1u
#define I740_DRM_CMD_IDLE 2u

struct render3d_backend;
const struct render3d_backend *i740_3d_backend(void);
/* The owner's stop (a mode change, DOS full screen, shutdown) with the presenter
 * held: closes the DRM client as its CLOSE does, then the service. 0, or the
 * refusal that the 2D owner turns into a quarantine of its stop. */
int i740_3d_drm_stop(void);
#endif
