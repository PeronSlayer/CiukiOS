/* Win9x PCCARD register services on a retained socket insertion.
 * Private kernel interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_CARD_SERVICES_H
#define CIUKI_NDIS_CARD_SERVICES_H
#include "vxd_backend.h"
#include <stddef.h>
struct pcc_dev;
struct ndis_native;
struct ndis_card_cursor;
struct ndis_card_memory {
    void *context;
    bool (*access)(void *,uint32_t address,uint32_t bytes,bool write);
    bool (*read)(void *,uint32_t address,void *,uint32_t bytes);
    bool (*write)(void *,uint32_t address,const void *,uint32_t bytes);
    void *(*allocate)(void *,size_t);
    void (*free)(void *,void *,size_t);
};
struct ndis_card_services {
    struct pcc_dev *device;
    struct ndis_native *native; /* only the native-memory adapter uses this */
    uint32_t generation,host_generation,next_cursor;
    struct ndis_card_memory memory;
    struct ndis_card_cursor *cursors;
    unsigned in_service;
    bool pinned,revoked;
};
/* Initializes kernel-owned zero storage; does not acquire until backend_open.
 * Packet functions: GetCardServicesInfo, GetFirst/NextTuple, GetTupleData.
 * Other functions return the specified UNSUPPORTED_FUNCTION, never success.
 * Registration/configuration/IRQ/window/event operations are still required. */
int ndis_card_services_owner(struct ndis_card_services *,struct pcc_dev *,
                             const struct ndis_card_memory *,struct ndis_vxd_card_owner *);
/* Before native_prepare: publish into a backend with that host generation.
 * Reads/writes execute later through the prepared host's checked memory. */
int ndis_card_services_native(struct ndis_card_services *,struct ndis_native *,
                              struct pcc_dev *,struct ndis_vxd_card_owner *);
#endif
