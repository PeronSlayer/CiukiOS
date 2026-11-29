/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_SDK_DEVICES_H
#define CIUKI_SDK_DEVICES_H
#include <ciuki/abi.h>
#include <ciuki/firmware_abi.h>
/* Initialize version=CIUKI_DEVICES_VERSION and size=sizeof(*info).
 * Call 76: read-only, bounded inventory. Returns 0, or -1 with errno.
 * Resource ends are exclusive; UNKNOWN_SIZE records carry a base only.
 * See docs/design/device-manager.md. */
int ciuki_devices(struct ciuki_devices_info *info);
/* Version 2, exact sizeof(*page), cursor/generation paging; same call 76.
 * No firmware calls occur during this query. */
int ciuki_firmware_inventory(struct ciuki_firmware_page *page);
/* Version 3, exact sizeof(*info); read-only SMBIOS/map/CPUID identity and
 * a bounded boot-log snapshot. No firmware evaluation or device activation. */
int ciuki_hardware_inventory(struct ciuki_hardware_info *info);
/* fx-kmod K1 (docs/design/kernel-modules.md KM13). Version 1, exact
 * sizeof(*catalog); same call 76: one row per built-in driver and per
 * provider of every loadable module, more than the sixteen rows of
 * ciuki_devices. Set version=CIUKI_DRIVER_CATALOG_VERSION and
 * size=sizeof(*catalog) first. Returns 0, or -1 with errno. */
int ciuki_driver_catalog(struct ciuki_driver_catalog *catalog);
/* Call 106: a driver control request (administrators and SYSTEM). Set
 * version=CIUKI_DRIVER_CONTROL_VERSION and size=sizeof(*control). Returns 0
 * when the request is DONE (or for QUERY/CANCEL), or -1 with errno; the
 * record is valid also when errno is EINPROGRESS (the wait ended first: the
 * request continues, ask again with CIUKI_DRIVER_QUERY_REQUEST), EBUSY (a
 * conflicting request runs: its id is in request_id) or EALREADY (cancel came
 * too late). */
int ciuki_driver_control(struct ciuki_driver_control *control);
/* fx-cardbus (docs/design/pccard-cardbus.md 8). Call 107: the PC Card
 * sockets and cards (operation CIUKI_PCCARD_QUERY), or Windows 98's Stop of
 * a socket's card (CIUKI_PCCARD_STOP: the interactive session or SYSTEM;
 * `result` says how it ended). Set version=CIUKI_PCCARD_VERSION and
 * size=sizeof(*control). Returns 0 (info filled), or -1 with errno. */
int ciuki_pccard(struct ciuki_pccard_control *control);
#endif
