/* Private bridge maintenance coordinator. No public activation interface.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NATIVE_MIGRATION_H
#define CIUKI_NATIVE_MIGRATION_H
#include "native_layout.h"
#include "native_layout_update.h"

enum nl_migration_action { NL_MIGRATE, NL_CONFIRM, NL_ROLLBACK, NL_FINALIZE };
struct nl_migration_ops {
    void *ctx;
    /* Authenticate the update-service action AND the original signed cup=3
     * bytes. Before PREPARED, measure the confirmed bridge and recompute the
     * plan. During resume, bind the retained signed plan and settled object
     * identities; post-trial file edits must not replace its plan digest or
     * cause a restore of old bytes. Inverse preparation measures live data.
     * Return the authenticated operation count. No writes here. Called
     * again after enter drains writers, closing the preflight race. */
    int (*authorize)(void *,enum nl_migration_action,struct nl_migration_request *,unsigned *);
    /* Drain file/cache/device writers and fence account/layout transactions.
     * Persist the reservation before PREPARED. Must be idempotent on restart.
     * During trial, user file writers may run; the account/layout fence stays. */
    int (*enter)(void *,enum nl_state);
    /* Prepare from CURRENT FAT/OWNER state under enter's exclusive fence.
     * ordinal is zero based; inverse order is provided by the coordinator.
     * forward is the retained immutable original, NULL during forward work.
     * Supply only the operation body; coordinator supplies its envelope. */
    int (*prepare)(void *,unsigned ordinal,const uint8_t *forward,uint8_t *intent);
    /* Durable detached bundle, validated accounts/owners/projections/views.
     * Return its digest; this is never a stale user-file backup restore. */
    int (*bundle)(void *,unsigned layout,const uint8_t checkpoint[512],uint8_t digest[32]);
    /* Explicit finalization: idempotent after FINALIZED is selected. Retain
     * journal anchors, selector copies and selected metadata/executables. */
    int (*finalize)(void *);
};
/* One bounded durable step. 0 = requested action complete, 1 = more steps;
 * errno = refuse/recovery. An uncertain journal write poisons j; reopen and
 * replay before retry. Calls never open normal clients on mixed metadata. */
int nl_migration_step(struct nl_journal *,const struct nl_migration_ops *,enum nl_migration_action);
#endif
