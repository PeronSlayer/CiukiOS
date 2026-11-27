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
    int busy,active_link;
    unsigned slot;
    uintptr_t retained;
    uint32_t old_uid;
    uint8_t prepared[32];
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
    struct ndp_reg_plan plan;
    unsigned count;
    struct { uint32_t root,uid;unsigned slot;uint8_t *image;size_t bytes; } hives[3];
};
int rb_ndp_capture(struct rb_ndp_participant *,const struct ndp_reg_plan *,struct rb_ndp_checkpoint **);
void rb_ndp_checkpoint_drop(struct rb_ndp_checkpoint *);
#endif
