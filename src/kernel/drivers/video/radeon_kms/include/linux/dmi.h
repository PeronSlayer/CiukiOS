/* SPDX-License-Identifier: GPL-2.0-only
 * !CONFIG_DMI as include/linux/dmi.h; only used for post-baseline iMacs. */
#ifndef CIUKI_RADEON_DMI_H
#define CIUKI_RADEON_DMI_H
#include <ciuki_linuxdrm.h>
enum dmi_field { DMI_PRODUCT_NAME = 7 };
static inline bool dmi_match(enum dmi_field field, const char *str)
{ (void)field; (void)str; return false; }
#endif
