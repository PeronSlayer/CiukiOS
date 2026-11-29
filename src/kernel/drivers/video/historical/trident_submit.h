/* SPDX-License-Identifier: MIT
 * Private Trident transport on the existing DRI1 DMA device. No public ABI,
 * user mapping, PCI owner or production registration. */
#ifndef CIUKI_HISTORICAL_TRIDENT_SUBMIT_H
#define CIUKI_HISTORICAL_TRIDENT_SUBMIT_H
#include "../drm/dri1_dma.h"
#include "trident_verify.h"
#include "trident_xp_verify.h"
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
/* fx-tridentxp round 3: the Blade XP / XPAi1 command-DMA submission on the same DRI1 core. The words of one
 * stream are in the granted buffer `index` (uploaded into its staging and snapshotted by the core into the
 * DMA storage, which only the kernel writes); the core's provider verifies that copy (trident_3d_owner.c), this
 * entry verifies it again against the KERNEL binding, pads it in place with the vendor's 16-byte padding,
 * publishes it and runs the vendor kick and idle (trident_xp_dma.c) on the buffer's bus address. The buffer
 * keeps room for the padding: words + 4 <= buffer_bytes / 4. length_shift 13 or 10 (PCI revision), agp 0 for
 * the PCI bus-master buffer. Same scope, lock and failure contract as gpuhist_trident_dma_submit; a failure
 * after the kick (stall, I/O) latches the core's fault and quarantines it. */
struct gpuhist_trident_xp_submission {
    int32_t context;
    uint32_t index;
    uint32_t words;
};
int gpuhist_trident_xp_dma_submit(drm_device_t *, unsigned owner, const struct gpuhist_trident_binding *binding,
                                  const struct gpuhist_trident_xp_submission *client, unsigned length_shift,
                                  unsigned agp);
#endif
