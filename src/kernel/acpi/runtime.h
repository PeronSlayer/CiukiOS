/* Generic OSPM owner. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ACPI_RUNTIME_H
#define CIUKI_ACPI_RUNTIME_H
#include "internal.h"
#include <ciuki/abi.h>
extern struct ciuki_power_status fw_power;
extern bool fw_runtime, fw_writes, fw_owned;
extern bool fw_interrupt;
ACPI_STATUS fw_eval(ACPI_HANDLE, char *, ACPI_OBJECT_LIST *, ACPI_BUFFER *);
ACPI_STATUS fw_integer(ACPI_HANDLE, char *, uint32_t *);
bool fw_has(ACPI_HANDLE, char *);
ACPI_STATUS fw_power_takeover(void);
void fw_power_poll(void);
void fw_power_stop(void);
void fw_power_request(void);
ACPI_STATUS fw_sources_add(ACPI_HANDLE, uint32_t, uint32_t);
void fw_sources_refresh(void);
ACPI_STATUS fw_thermal_add(ACPI_HANDLE, uint32_t);
ACPI_STATUS fw_thermal_refresh(bool);
/* fx-3 follow-up 2: _TZP-driven polling and Notify(0x80) per zone. */
ACPI_STATUS fw_thermal_service(uint64_t now);
bool fw_thermal_pending(uint64_t now);
bool fw_thermal_notify(ACPI_HANDLE);
uint32_t fw_thermal_period_ms(unsigned zone);
bool fw_thermal_ec_backed(unsigned zone);
uint32_t fw_ec_transactions(void);
void fw_classes_reset(void);
void fw_thermal_reset(void);
ACPI_STATUS fw_ec_add(ACPI_HANDLE);
ACPI_STATUS fw_ec_enable(void);
void fw_ec_poll(void);
void fw_ec_reset(void);
/* fx-powerdisp: ACPI video backlight (video.c). */
void fw_video_reset(void);
void fw_video_add(ACPI_HANDLE);
void fw_video_start(void);
bool fw_video_notify(ACPI_HANDLE, UINT32);
unsigned fw_video_caps(void); /* fx-intelops final round: linuxdrm.h acpi_video facts */
/* fx-intelops round 2 (video.c): the device nodes of ciuki/acpi_nodes.h.
 * reset at the inventory's start, add for each record of the walk (the
 * record's index, the handle live), settle when the inventory completed
 * (the table is then published); poll serves the pending evaluation
 * request in the worker. */
void fw_nodes_reset(void);
void fw_nodes_add(unsigned index, ACPI_HANDLE, ACPI_OBJECT_TYPE, const struct ciuki_firmware_record *);
void fw_nodes_settle(void);
void fw_nodes_poll(void);
void fw_video_poll(void);
void fw_video_resume(void);
void fw_video_stop(void);
bool fw_ec_ready(void);
bool fw_ec_idle(void);
bool fw_ec_faulted(void);
void fw_ec_settle(void);
/* fx-3: kernel quirk attach (-11 before the inventory settles) and mode. */
int acpi_ec_quirk_attach(void);
bool acpi_ec_quirk_legacy(void);
int acpi_ec_quirk_transfer(bool, uint8_t, uint8_t *);
int acpi_ec_quirk_transfer_counted(bool, uint8_t, uint8_t *, unsigned, unsigned *);
/* fx-18: APM BIOS calls hold the legacy EC engine; FADT blocks for APM. */
int acpi_ec_firmware_hold(unsigned ms);
void acpi_ec_firmware_release(void);
void fw_pm_blocks_capture(void);
/* fx-acpioff: the evaluated \_S5 for the S5 register fallback. */
void fw_s5_hint_capture(void);
int acpi_s5_hint(uint8_t *typa, uint8_t *typb);
bool acpi_power_can_off(void);
bool acpi_power_can_standby(void);
bool acpi_power_standby_deep(void);
bool acpi_power_can_hibernate(void);
int acpi_power_hibernate_owned(void);
int acpi_power_standby_owned(void);
int acpi_power_off_owned(void);
int acpi_power_snapshot(struct ciuki_power_status *);
void fw_power_publish(void);
void fw_queue_drain(unsigned);
ACPI_STATUS fw_inventory_power_run(const struct fw_ops *, uint32_t);
/* fx-bootmap: a zeroed NORMAL page run for the inventory records, kept for
 * the boot (acpi/platform.c, <ciuki/kpages.h>); NULL when unavailable. */
void *fw_inventory_storage(size_t bytes);
/* Called by inventory while its handles are still live. */
ACPI_STATUS fw_power_collect(ACPI_HANDLE, uint32_t, uint32_t, bool, bool);
#endif
