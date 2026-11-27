/* SPDX-License-Identifier: GPL-2.0-only
 * drm_sysfs.c entry points named by ttm_module.c (port.c: no sysfs node). */
#include "ciuki_nouveau_linux.h"
int drm_class_device_register(struct device *);
void drm_class_device_unregister(struct device *);
