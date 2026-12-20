/* SPDX-License-Identifier: GPL-2.0-only
 * fx-radeonops final round: the forced first line of radeon_pm.c (build.py
 * UNIT_DEFINES), also included by port.c (the definitions) and device.c. Its two device-file calls reach the module's registry
 * (port.c) instead of the layer's accepted-and-never-shown default, so the
 * power_profile/power_method files radeon_pm_late_init creates are served
 * to the native owner (radeon_kms_device_file). radeon_pm.c is unchanged. */
#ifndef CIUKI_RADEON_KMS_PM_H
#define CIUKI_RADEON_KMS_PM_H
struct device;
struct device_attribute;
int ciuki_radeon_kms_device_create_file(struct device *dev, const struct device_attribute *attr);
void ciuki_radeon_kms_device_remove_file(struct device *dev, const struct device_attribute *attr);
/* device.c's side of the registry: the file of a name, and the reset at
 * load and unload. */
const struct device_attribute *ciuki_radeon_kms_device_file_find(struct device *dev, const char *name);
void ciuki_radeon_kms_device_files_reset(void);
/* lib/kstrtox.c kstrtoint and kstrtou32 (kstrtouint) through _kstrtoull:
 * the parsers of the unit's hwmon fan stores (port.c). */
int ciuki_radeon_kms_kstrtoint(const char *s, unsigned int base, int *res);
int ciuki_radeon_kms_kstrtou32(const char *s, unsigned int base, unsigned int *res);
#define kstrtoint ciuki_radeon_kms_kstrtoint
#define kstrtou32 ciuki_radeon_kms_kstrtou32
#endif
