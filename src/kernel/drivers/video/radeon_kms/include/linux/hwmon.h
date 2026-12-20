/* SPDX-License-Identifier: GPL-2.0-only
 * fx-radeonops final round: the include/linux/hwmon.h (Linux v6.1.100)
 * declarations radeon_pm.c names. R100-R4xx have no internal thermal
 * sensor: radeon_pm_init_old sets THERMAL_TYPE_NONE and radeon_hwmon_init
 * registers nothing (radeon_pm.c 837-866). build.py binds both entry points
 * to the excluded-family trap (the RV6XX..KV sensor types only). */
#ifndef CIUKI_RADEON_KMS_LINUX_HWMON_H
#define CIUKI_RADEON_KMS_LINUX_HWMON_H
#include <ciuki_linuxdrm.h>
#include <linux/sysfs.h>
struct device *hwmon_device_register_with_groups(struct device *dev, const char *name, void *drvdata,
                                                 const struct attribute_group **groups);
void hwmon_device_unregister(struct device *dev);
#endif
