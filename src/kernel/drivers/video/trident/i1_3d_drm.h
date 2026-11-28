/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS: the DRM frontend of the CyberBlade i1 3D session (fx-tridentxp). */
#ifndef CIUKI_TRIDENT_I1_3D_DRM_H
#define CIUKI_TRIDENT_I1_3D_DRM_H
#include <stdint.h>

/* The private DRM numbers of this family (ciuki_drm_info.driver): 17 is the next
 * free id after the Riva 128's 16 (i915 holds 15, the Gallium families 11-14);
 * the lead reconciles it with concurrent lanes. CONTROL commands
 * (ciuki_w32_render3d_args.resource): SUBMIT carries `bytes`/12 verified
 * struct gpuhist_trident_pair records (reg, value, width; little endian words),
 * IDLE carries nothing and answers once the engine drained everything submitted. */
#define TRIDENT_DRM_DRIVER_ID 17u
#define TRIDENT_DRM_CHIPSET 0x8500u
#define TRIDENT_DRM_CMD_SUBMIT 1u
#define TRIDENT_DRM_CMD_IDLE 2u

struct render3d_backend;
const struct render3d_backend *trident_3d_backend(void);
/* The owner's stop (mode change, DOS full screen, shutdown) with the presenter held: closes the
 * DRM client as its CLOSE does, then the service. 0, or the refusal that the 2D owner turns
 * into a quarantine of its stop. */
int trident_3d_drm_stop(void);
#endif
