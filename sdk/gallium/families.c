/* SPDX-License-Identifier: MIT
 * fx-gpuplat: the Gallium family registry of the CiukiOS module. A lane
 * that ports a Gallium driver (r300, nv30, svga, i915) adds its cg_family
 * here and its upstream libraries to sdk/gallium/manifest.json; the
 * frontend and the cm_* boundary stay unchanged. */
#include "ciuki_gallium.h"
#include <stddef.h>

/* fx-r300: R300/R4xx (r300.c); fx-svga round 2: VMware SVGA3D (svga.c);
 * fx-i915 round 4: Intel 915/945 (i915.c). */
const struct cg_family *const cg_families[] = {&cg_softpipe_family, &cg_r300_family, &cg_svga_family,
                                               &cg_i915_family, NULL};
