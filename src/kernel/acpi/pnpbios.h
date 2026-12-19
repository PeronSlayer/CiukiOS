/* Private legacy firmware enumerator. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ACPI_PNPBIOS_H
#define CIUKI_ACPI_PNPBIOS_H
#include "../ndis/isa_cm.h"
int fw_pnp_prepare(const uint8_t *,unsigned);
int fw_pnp_scan(bool acpi_owned);
int firmware_pnp_resources(unsigned,struct ndis_isa_identity *,struct ndis_cm_requirements *,struct ndis_cm_assignment *);
int firmware_pnp_apply(unsigned,const struct ndis_cm_assignment *);
int firmware_pnp_original_resources(unsigned,struct ndis_cm_assignment *);
int firmware_pnp_restore_inactive(unsigned);
bool firmware_pnp_configurable(unsigned);
/* Called by the CM task, never an interrupt. Get Event is cadence-bounded;
 * PREPARE is answered only after the CM has stopped the affected drivers. */
void firmware_pnp_poll(void);
int firmware_pnp_requery(void);
/* 0 requested reply sent; 1 accept was vetoed by a live/retained owner and
 * ABORT was sent; negative errno is a failure, with no confirmed reply. */
int firmware_pnp_respond(bool accept);
void fw_pnp_reset(void);
#endif
