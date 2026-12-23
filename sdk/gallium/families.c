/* SPDX-License-Identifier: MIT
 * fx-gpuplat: the Gallium family registry of the CiukiOS module. A lane
 * that ports a Gallium driver (r300, nv30, svga, i915) adds its cg_family
 * here and its upstream libraries to sdk/gallium/manifest.json; the
 * frontend and the cm_* boundary stay unchanged. */
#include "ciuki_gallium.h"
#include <stddef.h>

/* fx-r300: R300/R4xx (r300.c); fx-svga round 2: VMware SVGA3D (svga.c);
 * fx-i915 round 4: Intel 915/945 (i915.c);
 * fx-nv30: GeForce FX / GeForce 6-7 (nouveau/nv30_family.c);
 * fx-chromeh6 part 4: VIA Chrome9 HD (chrome9.c).
 * fx-gpuplat round 5 (lead decision D1, sdk/gallium/profiles.py
 * FAMILY_LIBRARIES): an i686 profile module lists softpipe and at most its
 * own hardware family; the host module (no CG_MODULE_FAMILY_*) lists every
 * family. */
#if defined(CG_MODULE_FAMILY_SOFTPIPE)
const struct cg_family *const cg_families[] = {&cg_softpipe_family, NULL};
#elif defined(CG_MODULE_FAMILY_SVGA)
const struct cg_family *const cg_families[] = {&cg_softpipe_family, &cg_svga_family, NULL};
#elif defined(CG_MODULE_FAMILY_R300)
const struct cg_family *const cg_families[] = {&cg_softpipe_family, &cg_r300_family, NULL};
#elif defined(CG_MODULE_FAMILY_I915)
const struct cg_family *const cg_families[] = {&cg_softpipe_family, &cg_i915_family, NULL};
#elif defined(CG_MODULE_FAMILY_NV30)
const struct cg_family *const cg_families[] = {&cg_softpipe_family, &cg_nv30_family, NULL};
#elif defined(CG_MODULE_FAMILY_CHROME9)
const struct cg_family *const cg_families[] = {&cg_softpipe_family, &cg_chrome9_family, NULL};
#else
const struct cg_family *const cg_families[] = {&cg_softpipe_family, &cg_r300_family, &cg_svga_family,
                                               &cg_i915_family, &cg_nv30_family, &cg_chrome9_family, NULL};
#endif
