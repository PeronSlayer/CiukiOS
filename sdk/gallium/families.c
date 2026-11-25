/* SPDX-License-Identifier: MIT
 * fx-gpuplat: the Gallium family registry of the CiukiOS module. A lane
 * that ports a Gallium driver (r300, nv30, svga, i915) adds its cg_family
 * here and its upstream libraries to sdk/gallium/manifest.json; the
 * frontend and the cm_* boundary stay unchanged. */
#include "ciuki_gallium.h"
#include <stddef.h>

const struct cg_family *const cg_families[] = {&cg_softpipe_family, &cg_r300_family, NULL};
