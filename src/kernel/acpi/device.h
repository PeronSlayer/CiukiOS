/* Private ACPI enumerator/Configuration Manager boundary.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ACPI_DEVICE_H
#define CIUKI_ACPI_DEVICE_H
#include "../ndis/isa_cm.h"
/* Private enumerator events. The callback only queues CM work; it must
 * never stop a driver on the ACPI worker (restore uses that same worker). */
#define FIRMWARE_ISA_ALL UINT32_MAX
#define FIRMWARE_ISA_CHECK 1u
#define FIRMWARE_ISA_EJECT 2u
#define FIRMWARE_ISA_PREPARE 3u
#define FIRMWARE_ISA_FAILURE 4u
bool ndis_installed_firmware_notify(unsigned origin,unsigned source,unsigned event);
/* Cached facts only; -ENOENT for a node not represented by this enumerator.
 * boot.count is zero for a present but disabled node. */
int firmware_isa_resources(unsigned,struct ndis_cm_requirements *,struct ndis_cm_assignment *);
/* Task callers wait for the ACPI worker. NULL restores the initial state.
 * The CM must hold its resource claims until this operation succeeds. */
int firmware_isa_apply(unsigned,const struct ndis_cm_assignment *);
bool firmware_isa_configurable(unsigned);
/* CM task context, after drivers affected by source have quiesced. Requery
 * updates current facts, never the first resource/status restore snapshot.
 * Missing devices return -ENODEV from resources; cached identity survives. */
int firmware_isa_requery(unsigned source);
int firmware_isa_eject(unsigned source);
int firmware_isa_eject_failed(unsigned source);
int firmware_isa_original_resources(unsigned,struct ndis_cm_assignment *);
/* Restore descriptors, then disable decoding and verify _STA before CM
 * releases claims. Unsupported disable retains the CM's claims. */
int firmware_isa_restore_inactive(unsigned);
bool firmware_isa_affected(unsigned candidate,unsigned source);
/* After CM stopped affected drivers: false if another live owner still
 * claims any affected resource or an unhandled bus dependency remains. */
bool firmware_isa_eject_supported(unsigned source);
/* Worker-only collection and service (ACPI_HANDLE kept private). */
void fw_isa_reset(void);
int fw_isa_collect(void *,unsigned);
void fw_isa_withdraw(unsigned);
void fw_isa_poll(void);
void fw_isa_stop(void);
bool fw_isa_notify(void *,unsigned);
/* Inventory helpers: worker-only namespace operations, cached ancestry. */
unsigned fw_isa_inventory_id(void *);
void *fw_isa_inventory_handle(unsigned);
int fw_isa_inventory_requery(unsigned);
bool fw_isa_inventory_ejectable(unsigned);
void fw_isa_inventory_dependencies(void);
/* Live or retained resource owners only. Firmware/discovery descriptions
 * do not prove an unquiesced native client. Missing registry is no proof. */
bool fw_isa_owner_busy(const struct ndis_cm_assignment *);
/* Scoped firmware configuration I/O; no claim can displace a native owner. */
int fw_device_ports_begin(void);
void fw_device_ports_end(bool);
bool fw_device_port(uint64_t,unsigned);
#endif
