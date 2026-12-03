/* Private ACPI enumerator/Configuration Manager boundary.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ACPI_DEVICE_H
#define CIUKI_ACPI_DEVICE_H
#include "../ndis/isa_cm.h"
/* Cached facts only; -ENOENT for a node not represented by this enumerator.
 * boot.count is zero for a present but disabled node. */
int firmware_isa_resources(unsigned,struct ndis_cm_requirements *,struct ndis_cm_assignment *);
/* Task callers wait for the ACPI worker. NULL restores the initial state.
 * The CM must hold its resource claims until this operation succeeds. */
int firmware_isa_apply(unsigned,const struct ndis_cm_assignment *);
/* Worker-only collection and service (ACPI_HANDLE kept private). */
void fw_isa_reset(void);
int fw_isa_collect(void *,unsigned);
void fw_isa_poll(void);
void fw_isa_stop(void);
/* Scoped firmware configuration I/O; no claim can displace a native owner. */
int fw_device_ports_begin(void);
void fw_device_ports_end(bool);
bool fw_device_port(uint64_t,unsigned);
#endif
