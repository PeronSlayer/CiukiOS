/* Private, serialized driver-store registry participant; no RPC authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_REGISTRY_DRIVER_PACK_H
#define CIUKI_REGISTRY_DRIVER_PACK_H
#include "broker.h"
#include "../w32srv/driver_pack.h"
#include "../../sdk/private/ndis_store.h"
#include "../../sdk/private/ndis_capture.h"
struct rb_ndp_store {
    void *context;
    /* Production supplies only the accepted endpoint for lease. Pointer
     * arguments are copied by call 99; READ streams <= NDS_PAGE bytes. */
    int (*call)(void *,uintptr_t,struct nds_request *,const void *manifest,
                const void *sources,const char *root,void *out);
    /* fx-ndis round 13: unpredictable bytes for a capture join token
     * (getentropy in production). NULL refuses captures. */
    int (*entropy)(void *,void *,size_t);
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
    /* fx-ndis round 28 (lead decision 2): preparation found the next
     * package's setup class not installed; SEAL carries NDS_CLASS so the
     * SYSTEM transaction applies its [ClassInstall32] files too. */
    int class_apply;
    /* fx-ndis round 33 (agent D, lead decision 5): the companion package of
     * a two-package transaction (rb_ndp_prepare_companion): its plan's seal
     * and borrowed records, valid as the initiator's. */
    uint8_t prepared2[32];
    const struct ndp_manifest *next2_manifest,*old2_manifest;
    uint8_t next2_seal[32],old2_seal[32];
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
    /* fx-ndis round 13: the broker's retained co-installer capture the
     * manifest carries (capture_seal), NULL for the INF-only form. */
    const struct ndp_capture *capture;
};
/* Private in-process trusted store binding, not a wire operation. Both readers
 * must retain verified immutable SYSTEM store snapshots. next NULL removes old;
 * old NULL installs fresh. The old ownership ledger is read from that snapshot,
 * never accepted as a caller's authority. No live effect is applied here. */
/* fx-ndis round 15: *plan is the malloc'ed v3 plan (NULL on refusal). */
int rb_ndp_prepare(struct rb_ndp_participant *,const struct rb_ndp_package *next,
                   const struct rb_ndp_package *old,const uint8_t owner[32],
                   struct ndp_reg_plan **plan,char reason[160]);
/* BEGIN must already contain the verified plan. Allocates only detached
 * staging before rb_registry_step. Flush errors retain the changed live
 * hive for retry and forbid the outer COMMIT. */
int rb_ndp_apply(struct rb_ndp_participant *,const struct ndp_reg_plan *,int forward);
/* fx-ndis round 33 (agent D, lead decision 5): the companion's preparation,
 * after the initiator's (first is that plan): its plan on the registry as
 * the initiator's plan leaves it, owned by owner (an object both change goes
 * through first's after-state; rb_ndp_apply_checkpoint replays them so). A
 * companion ledger of a user the participant does not hold refuses
 * (-EXDEV). */
int rb_ndp_prepare_companion(struct rb_ndp_participant *,const struct rb_ndp_package *next,const struct rb_ndp_package *old,
                             const struct ndp_reg_plan *first,const uint8_t owner[32],struct ndp_reg_plan **plan,char reason[160]);
/* Private checkpoint inputs for the outer journal, not a persisted/native
 * wire struct and not replay authority. The coordinator must encode and seal
 * these with its immutable store identities before BEGIN becomes durable. */
struct rb_ndp_checkpoint {
    struct rb_identity subject,previous;
    uint32_t flags;
    /* fx-ndis round 14: malloc'ed records of their own size (NDP v8 is
     * variable-length), NULL when the flag is clear; freed by drop. */
    struct ndp_manifest *next,*old;
    /* fx-ndis round 15: the malloc'ed v3 plan record (freed by drop). */
    struct ndp_reg_plan *plan;
    /* fx-ndis round 33 (agent D): the companion's records and plan (flags
     * NDS_NEXT2, NDS_OLD2; NDJ2), NULL without one. */
    struct ndp_manifest *next2,*old2;
    struct ndp_reg_plan *plan2;
    unsigned count;
    struct { uint32_t root,uid;unsigned slot;uint8_t *image;size_t bytes; } hives[3];
};
int rb_ndp_capture(struct rb_ndp_participant *,const struct ndp_reg_plan *,struct rb_ndp_checkpoint **);
/* fx-ndis round 33: the companion's records and plan2 added to a checkpoint
 * rb_ndp_capture made (NDJ2). */
int rb_ndp_checkpoint_companion(struct rb_ndp_participant *,const struct ndp_reg_plan *plan2,struct rb_ndp_checkpoint *);
/* The checkpoint's plans replayed: the companion's undone, then the
 * initiator's forward or backward, then (forward) the companion's. */
int rb_ndp_apply_checkpoint(struct rb_ndp_participant *,const struct rb_ndp_checkpoint *,int forward);
void rb_ndp_checkpoint_drop(struct rb_ndp_checkpoint *);
/* Private NDJ1 immutable BEGIN payload. All integer header/identity fields
 * have explicit little-endian encoding; manifests/plan retain their existing
 * versioned fixed-width i386 formats. No pointers/native identity padding go
 * to disk. Decode accepts exact lengths only, validates all nested records,
 * complete baseline CRGs, participant set and the outer SHA-256. These are
 * SYSTEM-store inputs, never an uploaded replay capability. */
#define RB_NDP_CHECKPOINT_MAX (3u*(W32R_TEXT+40u)+4u*NDP_MANIFEST_MAX+2u*NDP_REG_RECORD_MAX+1024u)   /* round 33: NDJ2 */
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
/* fx-ndis round 13 (lead decision 1, device co-installers). One capture
 * session at a time, owned by the uploading administrator's link:
 * rb_ndp_capture_begin (RB_NDP_CAPTURE: reopen/verify the staged INF-only
 * package, prepare its plan, copy the live hives twice, synthesize the
 * device's Enum/Class/Services keys), the helper link's W32R_DRIVER_CAPTURE
 * (JOIN, PHASE) and registry requests on the view, rb_ndp_capture_end
 * (RB_NDP_CAPTURE_END: the net changes as a sealed ndp_capture record),
 * and EXECUTE's use of that record (rb_ndp_capture_take). */
int rb_ndp_capture_begin(struct rb_broker *,unsigned slot,const uint8_t *upload,size_t n,uint8_t out[64]);
int rb_ndp_capture_end(struct rb_broker *,unsigned slot,uint8_t out[64]);
void rb_ndp_capture_abort(struct rb_broker *,unsigned slot);
/* Win32 side: 1 when slot is the joined helper, then *result is set. */
int rb_ndp_capture_helper(struct rb_broker *,unsigned slot);
int rb_ndp_capture_w32(struct rb_broker *,unsigned slot,const struct rb_identity *,const void *,size_t,
                       void *,size_t,size_t *);
int rb_ndp_capture_dispatch(struct rb_broker *,unsigned slot,const void *,size_t,void *,size_t,size_t *);
/* The ended capture of this link for the INF-only package base (its seal),
 * or NULL. Borrowed until rb_ndp_capture_abort. */
const struct ndp_capture *rb_ndp_capture_take(struct rb_broker *,unsigned slot,const struct ndp_manifest *base);
/* fx-ndis round 33 (agent D, lead decision 5): settings written through
 * another component's notify object (W32R_CAPTURE_OWNER segments) belong to
 * it. END reports that component's instance GUID (reply bytes 16-31, zero
 * for none; a second component refuses END with -EXDEV). At EXECUTE the
 * ended changes are split: companion (that component's re-staged INF-only
 * package, or a component installed with this one; companion_installed its
 * installed record) receives what its notify object wrote and what lies
 * below its own keys; base keeps the rest. Without a companion the base's
 * record (as rb_ndp_capture_take; -EXDEV when another component's settings
 * were written). Records borrowed until abort. */
int rb_ndp_capture_split(struct rb_broker *,unsigned slot,const struct ndp_manifest *base,const struct ndp_manifest *companion,
                         const struct ndp_manifest *companion_installed,const struct ndp_capture **main_out,
                         const struct ndp_capture **companion_out);
int rb_ndp_capture_owner(struct rb_broker *,unsigned slot,const uint8_t *guid);
int rb_ndp_component_guid(const struct ndp_manifest *,uint8_t out[16]);
/* A link closes: its session ends (owner) or loses its helper. */
void rb_ndp_capture_disconnect(struct rb_broker *,unsigned slot);
void rb_ndp_capture_destroy(struct rb_broker *);
/* Inside RB_NDP_CAPTURE, once the participant prepared the INF-only plan:
 * build the session's view and reference copies. Internal. */
int rb_ndp_capture_build(struct rb_broker *,unsigned slot,struct rb_ndp_participant *,
                         const struct ndp_manifest *base,const struct ndp_reg_plan *,int removal,uint8_t out[64]);
/* fx-ndis round 32: the same for a reconfiguration of an installed
 * component package (installed: its record; NULL: an ordinary capture). */
int rb_ndp_capture_build_from(struct rb_broker *,unsigned slot,struct rb_ndp_participant *,
                              const struct ndp_manifest *base,const struct ndp_reg_plan *,int removal,
                              const struct ndp_manifest *installed,uint8_t out[64]);
int rb_ndp_recovery_end(struct rb_ndp_store *,const struct nds_request *,int finish);
#endif
