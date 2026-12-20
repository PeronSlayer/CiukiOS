/* SPDX-License-Identifier: MIT
 * Static adapter registry: extend this and the per-family source recipe
 * when a complete upstream DRI/DRM port is qualified. */
#include "driver.h"
extern const struct cm_driver cm_savage_driver;
extern const struct cm_driver cm_mga_driver;
extern const struct cm_driver cm_sis_driver;
extern const struct cm_driver cm_i810_driver;
extern const struct cm_driver cm_unichrome_driver;
extern const struct cm_driver cm_r128_driver;
extern const struct cm_driver cm_radeon_driver;
extern const struct cm_driver cm_radeon_kms_driver;
extern const struct cm_driver cm_tdfx_driver;
extern const struct cm_driver cm_mach64_driver;
extern const struct cm_driver cm_nouveau_driver;
extern const struct cm_driver cm_i915_driver;
const struct cm_driver *const cm_drivers[]={&cm_savage_driver,&cm_mga_driver,&cm_sis_driver,&cm_i810_driver,&cm_unichrome_driver,&cm_r128_driver,&cm_radeon_driver,&cm_radeon_kms_driver,&cm_tdfx_driver,&cm_mach64_driver,&cm_nouveau_driver,&cm_i915_driver,0};
