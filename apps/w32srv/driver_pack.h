/* In-process SYSTEM registry participant. No public SDK or wire ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef W32SRV_DRIVER_PACK_H
#define W32SRV_DRIVER_PACK_H
#include "registry.h"
#include "../../src/kernel/ndis/reg_effects.h"
#define WR_NDP_ROOTS 3u /* machine, new initiating user, old initiating user */
struct wr_ndp_root { uint32_t root,uid;struct wr_key *key; };
struct wr_ndp_view {
    struct wr_server *server;
    struct wr_ndp_root roots[WR_NDP_ROOTS];
    unsigned count;
    int *failure; /* detached stage only: a failed write forbids publication */
};
struct wr_ndp_batch;
/* Roots come from rb_user_branch on authenticated committed accounts, never
 * RPC bytes. All calls belong to one serialized broker request. */
int wr_ndp_io(struct wr_ndp_view *,struct ndp_reg_io *);
/* Clone only the at-most-three affected hives. No live mutation. All replay
 * allocations occur on this detached view, before rb_registry_step. */
int wr_ndp_stage(const struct wr_ndp_view *,struct wr_ndp_batch **,struct ndp_reg_io *);
/* rb_registry_step callback: no allocations; stale/error means no change.
 * Consume immediately within the same request, before profile maintenance. */
int wr_ndp_publish(void *,struct wr_server *);
void wr_ndp_drop(struct wr_ndp_batch *);
/* Complete CRG baseline, including a clean never-persisted profile. Same
 * record/slot rules as wr_hive_image, malloc-owned, no live/durable mutation. */
int wr_ndp_baseline_image(struct wr_server *,unsigned,uint8_t **,size_t *,unsigned *);
/* Validate an exact complete baseline record without touching a live tree. */
int wr_ndp_baseline_valid(const uint8_t *,size_t,unsigned kind);
int wr_ndp_profile_valid(const char *profile);
/* Startup-only repair, before the affected hive is loaded or clients served.
 * profile is the revalidated committed account root; kind 0 uses the fixed
 * machine path, kind 1 uses profile/Settings/Registry. A valid current slot
 * always wins (replay handles its objects). Seed only when neither slot is
 * valid, with write/fsync/marker/fsync ordering. 1 repaired, 0 already valid,
 * -errno refusal. The immutable outer BEGIN must remain throughout retries. */
int wr_ndp_seed_baseline(const struct wr_io *,const char *profile,unsigned kind,
                         const uint8_t *,size_t,unsigned slot);
#endif
