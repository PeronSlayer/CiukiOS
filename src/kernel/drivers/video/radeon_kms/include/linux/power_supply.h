/* SPDX-License-Identifier: GPL-2.0-only
 * fx-radeonops final round: the include/linux/power_supply.h call
 * radeon_pm.c makes (CONFIG_POWER_SUPPLY, PM_PROFILE_AUTO). The shared
 * layer answers it from the platform's power_supplied service, which the
 * kernel platform reads from the power-source record (linuxdrm/kernel.c),
 * with drivers/power/supply/power_supply_core.c semantics: 1 on mains or
 * without any known supply, 0 on battery. */
#ifndef CIUKI_RADEON_KMS_LINUX_POWER_SUPPLY_H
#define CIUKI_RADEON_KMS_LINUX_POWER_SUPPLY_H
#include <ciuki_linuxdrm.h>
#define power_supply_is_system_supplied() linuxdrm_power_supply_is_system_supplied()
#endif
