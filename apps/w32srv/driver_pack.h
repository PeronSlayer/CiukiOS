/* In-process SYSTEM registry participant. No public SDK or wire ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef W32SRV_DRIVER_PACK_H
#define W32SRV_DRIVER_PACK_H
#include "registry.h"
#include "../../src/kernel/ndis/reg_effects.h"
#include "../../sdk/private/ndis_capture.h"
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
/* fx-ndis round 13: device co-installer capture over detached batches that
 * are never published. The batch's own server; one registry request of the
 * helper process on it (HKLM, HKCU, HKCR and handles; HKU/HKCC/HKDD and
 * non-key requests answer 5, RegFlushKey 0); the difference of a view batch
 * from a reference batch of the same roots, as net changes in tree order (a
 * key before its values and subkeys): NDC_SET/NDC_DELETE a value, NDC_KEY a
 * created key, NDC_TREE a removed key. Keys of other hives and the reserved
 * CiukiOS subtrees are not compared. ANSI identities, ACP string data. */
/* fx-ndis round 15: data points to bytes bytes (a SET's value, up to
 * NDP_VALUE_MAX), valid during the emit call. */
struct wr_ndp_delta { uint32_t root,uid,op,type,bytes; char key[128],name[64]; const uint8_t *data; };
struct wr_server *wr_ndp_batch_server(struct wr_ndp_batch *);
/* Make a freshly staged batch independent of the live key tree (its own
 * HKEY_USERS root, no HKCC/HKDD, no live map); it can then outlive the
 * request and is never publishable. In the staging request only. */
int wr_ndp_detach(struct wr_ndp_batch *);
#define WR_NDP_DETACHED_IDS 0x60000000u /* first handle id of a detached batch */
uint32_t wr_ndp_batch_dispatch(struct wr_ndp_batch *,uint32_t pid,const void *,size_t,void *,size_t,size_t *);
int wr_ndp_batch_diff(struct wr_ndp_batch *view,struct wr_ndp_batch *reference,
                      int (*emit)(void *,const struct wr_ndp_delta *),void *);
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
