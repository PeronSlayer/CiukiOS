/* SPDX-License-Identifier: GPL-2.0-only
 * fx-radeonops final round: the include/linux/sysfs.h and device.h records
 * radeon_pm.c declares (Linux v6.1.100 struct attribute_group, __ATTR,
 * DEVICE_ATTR, kobj_to_dev), on the shared layer's struct attribute and
 * device_attribute. No Linux filesystem exists:
 * the radeon module keeps the files a unit creates in its own registry
 * (port.c) and serves them to the native owner (radeon_kms_device_file). */
#ifndef CIUKI_RADEON_KMS_LINUX_SYSFS_H
#define CIUKI_RADEON_KMS_LINUX_SYSFS_H
#include <ciuki_linuxdrm.h>
#define __ATTR(_name, _mode, _show, _store) \
	{ .attr = { .name = __stringify(_name), .mode = (_mode) }, .show = _show, .store = _store }
#define DEVICE_ATTR(_name, _mode, _show, _store) \
	struct device_attribute dev_attr_##_name = __ATTR(_name, _mode, _show, _store)
struct bin_attribute;
struct attribute_group {
	const char *name;
	umode_t (*is_visible)(struct kobject *, struct attribute *, int);
	umode_t (*is_bin_visible)(struct kobject *, struct bin_attribute *, int);
	struct attribute **attrs;
	struct bin_attribute **bin_attrs;
};
#define kobj_to_dev(k) container_of(k, struct device, kobj)
#ifndef S_IRUGO
#define S_IRUGO 0444
#endif
#ifndef S_IWUSR
#define S_IWUSR 0200
#endif
/* fs/sysfs/file.c sysfs_emit: formats into a show callback's PAGE_SIZE page. */
int ciuki_radeon_kms_sysfs_emit(char *buf, const char *fmt, ...) __printf(2, 3);
#define sysfs_emit ciuki_radeon_kms_sysfs_emit
#endif
