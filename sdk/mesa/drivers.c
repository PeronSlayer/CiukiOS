/* SPDX-License-Identifier: MIT
 * Static adapter registry: extend this and the per-family source recipe
 * when a complete upstream DRI/DRM port is qualified. */
#include "driver.h"
extern const struct cm_driver cm_savage_driver;
const struct cm_driver *const cm_drivers[]={&cm_savage_driver,0};
