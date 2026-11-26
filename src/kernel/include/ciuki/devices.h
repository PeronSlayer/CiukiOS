/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_KERNEL_DEVICES_H
#define CIUKI_KERNEL_DEVICES_H
#include <ciuki/abi.h>
/* No allocation, waiting or device I/O. Caller owns the large output buffer. */
void devices_snapshot(struct ciuki_devices_info *out);
int devices_query(uint32_t address, uint32_t bytes);
/* fx-kmod K1 (KM13): the driver catalogue from the inventory's device
 * records (devices_snapshot output); no allocation, waiting or device I/O. */
void devices_catalog(struct ciuki_driver_catalog *out, const struct ciuki_devices_info *devices);
#endif
