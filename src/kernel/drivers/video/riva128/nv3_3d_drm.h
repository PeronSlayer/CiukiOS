/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the Riva 128 3D session (fx-gpuhist round 16). */
#ifndef CIUKI_RIVA128_DRM_H
#define CIUKI_RIVA128_DRM_H
#include <stdint.h>

/* The private DRM numbers of this family (ciuki_drm_info.driver; the next free id after
 * i915's 15: the drivers wire.h files of sdk/mesa, sdk/win32/opengl32/module.h). The client side
 * keeps the same numbers in sdk/utah-historical/riva_wire.h; a host test compares them.
 * CONTROL commands (ciuki_w32_render3d_args.resource): SUBMIT carries `bytes`/8 verified
 * (offset, value) pairs (struct nv3_3d_pair, little endian words), IDLE carries nothing
 * and answers once the engine drained everything the client submitted. */
#define RIVA128_DRM_DRIVER_ID 16u
#define RIVA128_DRM_CHIPSET 0x0018u
#define RIVA128_DRM_CMD_SUBMIT 1u
#define RIVA128_DRM_CMD_IDLE 2u
/* Round 19: ciuki_w32_render3d_args.resource of an OPEN through a window drawable: the client draws into its
 * back plane and the kernel copies it into the window's boxes (PRESENT_WINDOW), the screen plane is not its
 * own. Without it a window drawable's OPEN is refused (EOPNOTSUPP), as before round 19. */
#define RIVA128_DRM_OPEN_WINDOWED 1u

struct render3d_backend;
const struct render3d_backend *riva128_3d_backend(void);
/* The owner's stop (a mode change, DOS full screen, shutdown) with the presenter held:
 * closes the DRM client as its CLOSE does, then the service. 0, or the refusal that the
 * 2D owner turns into a quarantine of its stop. */
int riva128_3d_drm_stop(void);
#endif
