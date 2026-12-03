/* Private legacy firmware enumerator. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ACPI_PNPBIOS_H
#define CIUKI_ACPI_PNPBIOS_H
#include "../ndis/isa_cm.h"
int fw_pnp_prepare(const uint8_t *,unsigned);
int fw_pnp_scan(bool acpi_owned);
int firmware_pnp_resources(unsigned,struct ndis_isa_identity *,struct ndis_cm_requirements *,struct ndis_cm_assignment *);
int firmware_pnp_apply(unsigned,const struct ndis_cm_assignment *);
void fw_pnp_reset(void);
#endif
