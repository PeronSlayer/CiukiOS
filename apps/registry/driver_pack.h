/* Private, serialized driver-store registry participant; no RPC authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_REGISTRY_DRIVER_PACK_H
#define CIUKI_REGISTRY_DRIVER_PACK_H
#include "broker.h"
#include "../w32srv/driver_pack.h"
#include "../../sdk/private/ndis_store.h"
struct rb_ndp_store {
    void *context;
    /* Production supplies only the accepted endpoint for lease. Pointer
     * arguments are copied by call 99; READ streams <= NDS_PAGE bytes. */
    int (*call)(void *,uintptr_t,struct nds_request *,const void *manifest,
                const void *sources,const char *root,void *out);
};
int rb_ndp_exchange(struct rb_broker *,unsigned,unsigned,const uint8_t *,size_t,uint8_t *,size_t,size_t *);
struct rb_ndp_participant {
    struct rb_broker *broker;
    struct wr_ndp_view view;
    struct ndp_reg_io io;
    struct rb_identity subject,previous;
    int busy,active_link,maintenance;
    unsigned slot;
    uintptr_t retained;
    uint32_t old_uid;
    uint8_t prepared[32];
    /* Borrowed immutable manifests, valid through this synchronous request.
     * Capture checks the seals recorded by preparation before copying them. */
    const struct ndp_manifest *next_manifest,*old_manifest;
    uint8_t next_seal[32],old_seal[32];
    const struct rb_ndp_checkpoint *recovery;
};
/* old_uid comes from the verified installed ledger, zero when absent. Open
 * through close is one synchronous authenticated broker request. The outer
 * BEGIN must persist both identities and validate their account/profile
 * generations before reopening for recovery; this API is not a wire gate. */
int rb_ndp_open(struct rb_broker *,unsigned slot,uint32_t old_uid,struct rb_ndp_participant *);
void rb_ndp_close(struct rb_ndp_participant *);
/* Frozen identities for the outer BEGIN: subject/previous include committed
 * profile path, account generation, volume and machine SID. Revalidate before
 * prepare/publication; a recreated or moved account must not redirect HKCU. */
int rb_ndp_validate(struct rb_ndp_participant *);
struct rb_ndp_package {
    const struct ndp_manifest *manifest;
    ndp_reader read;
    void *context;
};
/* Private in-process trusted store binding, not a wire operation. Both readers
 * must retain verified immutable SYSTEM store snapshots. next NULL removes old;
 * old NULL installs fresh. The old ownership ledger is read from that snapshot,
 * never accepted as a caller's authority. No live effect is applied here. */
int rb_ndp_prepare(struct rb_ndp_participant *,const struct rb_ndp_package *next,
                   const struct rb_ndp_package *old,const uint8_t owner[32],
                   struct ndp_reg_plan *,char reason[160]);
/* BEGIN must already contain the verified plan. Allocates only detached
 * staging before rb_registry_step. Flush errors retain the changed live
 * hive for retry and forbid the outer COMMIT. */
int rb_ndp_apply(struct rb_ndp_participant *,const struct ndp_reg_plan *,int forward);
/* Private checkpoint inputs for the outer journal, not a persisted/native
 * wire struct and not replay authority. The coordinator must encode and seal
 * these with its immutable store identities before BEGIN becomes durable. */
struct rb_ndp_checkpoint {
    struct rb_identity subject,previous;
    uint32_t flags;
    struct ndp_manifest next,old;
    struct ndp_reg_plan plan;
    unsigned count;
    struct { uint32_t root,uid;unsigned slot;uint8_t *image;size_t bytes; } hives[3];
};
int rb_ndp_capture(struct rb_ndp_participant *,const struct ndp_reg_plan *,struct rb_ndp_checkpoint **);
void rb_ndp_checkpoint_drop(struct rb_ndp_checkpoint *);
/* Private NDJ1 immutable BEGIN payload. All integer header/identity fields
 * have explicit little-endian encoding; manifests/plan retain their existing
 * versioned fixed-width i386 formats. No pointers/native identity padding go
 * to disk. Decode accepts exact lengths only, validates all nested records,
 * complete baseline CRGs, participant set and the outer SHA-256. These are
 * SYSTEM-store inputs, never an uploaded replay capability. */
#define RB_NDP_CHECKPOINT_MAX (3u*(W32R_TEXT+40u)+2u*sizeof(struct ndp_manifest)+sizeof(struct ndp_reg_plan)+1024u)
_Static_assert(RB_NDP_CHECKPOINT_MAX==NDS_CHECKPOINT_MAX,"shared checkpoint bound");
int rb_ndp_checkpoint_encode(const struct rb_ndp_checkpoint *,uint8_t **,size_t *);
int rb_ndp_checkpoint_decode(const uint8_t *,size_t,struct rb_ndp_checkpoint **);
/* Restart ignores dead process/session tokens, but rechecks the committed
 * uid/account generation/profile/volume/machine identity of BOTH users.
 * Disabled accounts retain settings. No disk or live-hive mutation. */
int rb_ndp_checkpoint_accounts(const struct rb_authority *,const struct rb_ndp_checkpoint *);
/* Startup only, before loading hives or serving clients, while the outer
 * SYSTEM journal/store exclusion is retained. Revalidate all accounts before
 * any path is prepared and before/after each repair. No current valid hive
 * is overwritten. These private functions are not wired to a caller RPC. */
int rb_ndp_checkpoint_seed(const struct rb_authority *,const struct rb_storage *,
                           const struct wr_io *,const struct rb_ndp_checkpoint *);
/* Reopen the exact checkpoint participant after seed + normal hive load.
 * Holds broker maintenance/serialization until close; requires the trusted
 * outer coordinator's recovery decision and immutable checkpoint lifetime. */
int rb_ndp_resume(struct rb_broker *,const struct rb_ndp_checkpoint *,struct rb_ndp_participant *);
/* Trusted coordinator helpers. Persist only while the verified participant
 * and kernel snapshot are retained. Recovery OPEN keeps store exclusion
 * through seed/load/replay and FINISH (durable hive acknowledgement).
 * No caller RPC accepts a checkpoint or replay plan. */
int rb_ndp_persist(struct rb_ndp_participant *,struct rb_ndp_store *,uint32_t lo,uint32_t hi,
                   const struct rb_ndp_checkpoint *);
/* Synchronous trusted coordinator: retain preparation/store exclusion through
 * persist, namespace apply, exact hive flushes, COMMIT and retirement. Errors
 * fault the broker for startup recovery; callers still close their handles. */
int rb_ndp_execute(struct rb_ndp_participant *,struct rb_ndp_store *,uint32_t lo,uint32_t hi,
                   const struct rb_ndp_checkpoint *);
int rb_ndp_recovery_open(struct rb_ndp_store *,struct nds_request *,struct rb_ndp_checkpoint **);
int rb_ndp_recovery_end(struct rb_ndp_store *,const struct nds_request *,int finish);
#endif
