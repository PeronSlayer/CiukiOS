/* Win9x PCCARD register services on a retained socket insertion.
 * Private kernel interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_CARD_SERVICES_H
#define CIUKI_NDIS_CARD_SERVICES_H
#include "vxd_backend.h"
#include <stddef.h>
struct pcc_dev;
struct ndis_native;
struct ndis_card_cursor;
struct ndis_card_client;
struct ndis_card_window;
struct ndis_card_event {
    uint8_t function;
    uint16_t socket,info,client_word;
    uint32_t client_data;
};
/* No foreign call here. enqueue enters the ordinary isolated callback
 * transport; cancel/idle are IRQ-safe and prove that its token cannot run.
 * A failed cancellation keeps the client and both backend leases alive. */
struct ndis_card_transport {
    void *context;
    bool (*callable)(void *,uint32_t);
    bool (*enqueue)(void *,uint32_t,const struct ndis_card_event *,uint32_t *);
    bool (*complete)(void *,uint32_t,uint32_t *);
    bool (*cancel)(void *,uint32_t);
    bool (*idle)(void *,uint32_t);
};
struct ndis_card_memory {
    void *context;
    bool (*access)(void *,uint32_t address,uint32_t bytes,bool write);
    bool (*read)(void *,uint32_t address,void *,uint32_t bytes);
    bool (*write)(void *,uint32_t address,const void *,uint32_t bytes);
    void *(*allocate)(void *,size_t);
    void (*free)(void *,void *,size_t);
    /* Native passive entry can wait for the worker's publication guard.
     * False on cancellation; absent for nonblocking model callers. */
    bool (*pause)(void *);
};
struct ndis_card_services {
    struct pcc_dev *device;
    struct ndis_native *native; /* only the native-memory adapter uses this */
    uint32_t generation,host_generation,next_cursor;
    struct ndis_card_memory memory;
    struct ndis_card_cursor *cursors;
    struct ndis_card_client *clients;
    struct ndis_card_client *io_client,*irq_client,*configuration_client;
    struct ndis_card_window *windows;
    struct ndis_card_transport transport;
    uint16_t next_handle;
    uint16_t socket;
    unsigned in_service;
    bool pinned,revoked;
    bool removing,removal_queued;
};
/* Initializes kernel-owned zero storage; does not acquire until backend_open.
 * Set transport before opening to enable asynchronous client registration.
 * Passive worker poll is separate from packet service execution. */
int ndis_card_services_owner(struct ndis_card_services *,struct pcc_dev *,
                             const struct ndis_card_memory *,struct ndis_vxd_card_owner *);
/* Before native_prepare: publish into a backend with that host generation.
 * Reads/writes execute later through the prepared host's checked memory. */
int ndis_card_services_native(struct ndis_card_services *,struct ndis_native *,
                              struct pcc_dev *,struct ndis_vxd_card_owner *);
void ndis_card_services_poll(struct ndis_card_services *);
/* Queue an actual socket event for this insertion, atomically for all
 * interested clients. False on allocation failure, stale owner or bad event.
 * The socket caller must handle failure; it must not silently drop removal. */
bool ndis_card_services_event(struct ndis_card_services *,uint8_t function,uint16_t info);
/* Bound remove/Stop callback, before host revoke: publish removal once,
 * poll the isolated transport, and wait for every queued/running callback.
 * 0 means returned, -EAGAIN pending, -ENOMEM notification allocation failed,
 * -ENODEV stale/revoked. No new resource
 * reservations or clients are accepted once this sequence starts. */
int ndis_card_services_remove(struct ndis_card_services *,uint16_t info);
/* Passive, after revoke and transport drain, before backend_close. Releases
 * leftovers only while the exact bound insertion still permits cleanup.
 * False retains storage/leases; never touches a replacement socket. */
bool ndis_card_services_cleanup(struct ndis_card_services *);
#endif
