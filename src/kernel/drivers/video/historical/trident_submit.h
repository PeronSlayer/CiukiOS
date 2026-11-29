/* SPDX-License-Identifier: MIT
 * Private Trident transport on the existing DRI1 DMA device. No public ABI,
 * user mapping, PCI owner or production registration. */
#ifndef CIUKI_HISTORICAL_TRIDENT_SUBMIT_H
#define CIUKI_HISTORICAL_TRIDENT_SUBMIT_H
#include "../drm/dri1_dma.h"
#include "trident_verify.h"
struct gpuhist_dri_family;
extern const struct gpuhist_dri_family gpuhist_trident_owner_family;

struct gpuhist_trident_submission {
    int32_t context;
    uint32_t index;
    uint32_t pairs;
};
/* The existing display reservation covers context lookup, prepare, all
 * writes and completion. binding is KERNEL-owned, with its BO/MMIO/clip
 * generation pinned through execution and failed-drain cleanup. Never pass
 * a client-derived binding. The mandatory platform verifier remains the
 * full family/resource gate; the local decoder adds the colour grammar.
 * idle must prove all engines/command/write buffers drained. The executor
 * polls i1 CPU buffer admission through read32 before every ordered write;
 * XP still requires bounded exact-chip flow control in write32. No success
 * defaults, and no i1 status bit is used on XP.
 * A bound shared server requires its kernel-tracked context lock and the
 * matching SHM word throughout the scope; grants/uploads need no such lock.
 * Success has no fallible client output. Failure after the first attempted
 * write retains this_buffer/pending for shared reclaim or close. */
int gpuhist_trident_dma_submit(drm_device_t *, unsigned owner,
                              const struct gpuhist_trident_binding *binding,
                              const struct gpuhist_trident_submission *client);
#endif
