/* SPDX-License-Identifier: GPL-2.0-or-later
 * fx-nvops final round: the module's hwmon class core (hwmon.c), used by
 * device.c. Every call runs in the layer's call context. */
#ifndef CIUKI_NV61_HWMON_H
#define CIUKI_NV61_HWMON_H
#include "nv61.h"

/* The first registered attribute file after `after` (0: the first). */
int ciuki_nv61_hwmon_next(u32 after, struct nv61_attribute *out);
/* The file's show callback into out (NUL-terminated, at most bytes-1
 * bytes): the length, or the callback's -errno, -ENOENT, -EACCES. */
int ciuki_nv61_hwmon_read(u32 id, char *out, u32 bytes);
/* Withdraws what the original removal left (should be nothing): the count. */
unsigned ciuki_nv61_hwmon_teardown(void);
void ciuki_nv61_hwmon_stats(struct nv61_hwmon_stats *out);
#endif
