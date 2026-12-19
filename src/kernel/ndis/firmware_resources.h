/* ACPI 6.5 6.2/6.4 and PnP BIOS 1.0A resource streams.
 * Private CM interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_FIRMWARE_RESOURCES_H
#define CIUKI_NDIS_FIRMWARE_RESOURCES_H
#include "isa_cm.h"
/* A complete stream through EndTag (checksum zero means not supplied).
 * consumed permits the three consecutive streams in a PnP BIOS node. */
int ndis_fw_requirements(const uint8_t *,uint32_t,struct ndis_cm_requirements *,uint32_t *consumed);
int ndis_fw_current(const uint8_t *,uint32_t,struct ndis_cm_assignment *,uint32_t *consumed);
/* Exact _CRS descriptor shapes/order/length, including opaque vendor data.
 * Writes only on success; src and dst may alias. cap must hold the stream.
 * Assignment resources are matched by type and ordinal, never addresses. */
int ndis_fw_encode(const uint8_t *,uint32_t,const struct ndis_cm_assignment *,uint8_t *,uint32_t);
bool ndis_fw_same(const struct ndis_cm_assignment *,const struct ndis_cm_assignment *);
#endif
