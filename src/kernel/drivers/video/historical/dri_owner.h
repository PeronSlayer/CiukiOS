/* SPDX-License-Identifier: MIT
 * Private retained transaction, under the existing display reservation.
 * No PCI discovery, process ABI, mappings, verifier or runtime admission. */
#ifndef CIUKI_GPUHIST_DRI_OWNER_H
#define CIUKI_GPUHIST_DRI_OWNER_H
#include "dma_pool.h"
#include "dri_transport.h"
#include "../drm/dri1_dma.h"

struct gpuhist_dri_family {
    /* init is a trusted kernel record, consumed synchronously. On failure,
     * device->platform is nonnull iff family state still needs close. */
    int (*open)(drm_device_t *, const struct dri1_dma_platform *,
                const struct dri1_dma_config *, const void *init);
    int (*close)(drm_device_t *);
    int (*reclaim)(drm_device_t *, unsigned owner);
    int (*command)(drm_device_t *, unsigned, const void *, size_t);
};
struct gpuhist_dri_native {
    void *ctx; /* pinned, including after failed attach/generation loss */
    /* Original DDX/backend/DIX on the owner's existing X server. Attach
     * runs in a trusted server scope. Detach must handle partial attach,
     * and must refuse until ALL original native records are detached. */
    int (*attach)(void *, struct dri1_server *, struct gpuhist_dri_transport *);
    int (*detach)(void *);
    /* Full bounded 2D restoration/posted-write proof, using retained
     * physical cleanup authority. Failure keeps the outer lease pinned. */
    int (*restore2d)(void *);
};
struct gpuhist_dri_owner_config {
    const struct linuxdrm_platform *storage; /* NULL: shared kernel service */
    size_t budget;
    struct dri1_dma_platform hardware;
    struct dri1_dma_config dma;
    struct dri1_server_config server;
    struct gpuhist_dri_family family;
    struct gpuhist_dri_native native;
    const void *init;
};
struct gpuhist_dri_owner {
    /* Immovable, starts zeroed. Never put this large record on a kernel
     * stack. The outer owner retains its physical mappings/leases until
     * close succeeds, even if open failed. No cleanup allocates a record. */
    struct gpuhist_dma_pool pool;
    struct dri1_dma_platform hardware, platform;
    struct gpuhist_dri_family family;
    struct gpuhist_dri_native native;
    drm_device_t device;
    struct dri1_server server;
    struct gpuhist_dri_transport transport;
    struct dri1_server_version version;
    char driver[64], busid[64], date[32], description[128];
    void *master_ctx;
    int (*bus_master)(void *);
    struct gpuhist_dri_owner *next; /* shared K2 retention list, not caller storage */
    unsigned generation, callbacks;
    bool operating, closing, native_pending, restore_pending;
};
/* Installs the pool and transport callbacks itself; hardware's alloc/free,
 * copy, context and publish members and server auth/revoke/reclaim/command
 * are never accepted as alternative authorities. Config records are copied;
 * pointed-to service contexts AND their family/native module code/data
 * bindings remain pinned by the caller until close succeeds. Both hardware
 * resource-pin callbacks are mandatory; the verifier uses those SAME actual
 * resource/clip/LRU pins, never a client-derived layout. */
int gpuhist_dri_owner_open(struct gpuhist_dri_owner *, const struct gpuhist_dri_owner_config *);
/* Allocation-free retry after ANY failure, including lost generation.
 * Returns busy before mutation for an active scope/copy/submission/provider.
 * generation != 0 means the entire outer owner still needs retention. */
int gpuhist_dri_owner_close(struct gpuhist_dri_owner *);
/* Display-class K2 scan, under the same reservation. No provider calls,
 * allocation or mutation; failed setup/cleanup still pins every binding. */
unsigned gpuhist_dri_owner_references(uint32_t lo, uint32_t hi);
#endif
