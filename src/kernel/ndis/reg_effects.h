/* Bounded registry transaction/ownership mechanism. The broker owns the live
 * hive and serializes compare_exchange; this code never opens a hive file.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_REG_EFFECTS_H
#define CIUKI_NDIS_REG_EFFECTS_H
#include "package.h"
#define NDP_REG_RECORDS (NDP_EFFECTS*2u)
enum { NDP_OBJECT_VALUE=1, NDP_OBJECT_KEY=2 };
struct ndp_reg_object {
    uint32_t root, uid, kind;
    char key[128], name[64];
};
struct ndp_reg_state {
    uint32_t present, type, bytes;
    uint8_t data[NDP_DATA], owner[32];
};
struct ndp_reg_change {
    struct ndp_reg_object object;
    struct ndp_reg_state before, after;
};
struct ndp_reg_ledger {
    uint32_t version, size, count, uid;
    uint8_t owner[32];
    struct ndp_reg_change records[NDP_REG_RECORDS];
    uint8_t seal[32];
};
struct ndp_reg_plan {
    uint32_t version, size, count;
    struct ndp_reg_change changes[NDP_REG_RECORDS];
    struct ndp_reg_ledger owned;
    uint8_t seal[32];
};
_Static_assert(sizeof(struct ndp_reg_object)==204,"registry object format");
_Static_assert(sizeof(struct ndp_reg_state)==300,"registry state format");
_Static_assert(sizeof(struct ndp_reg_change)==804,"registry change format");
_Static_assert(sizeof(struct ndp_reg_ledger)==154448,"registry ownership format");
_Static_assert(sizeof(struct ndp_reg_plan)==308860,"registry transaction format");
struct ndp_reg_io {
    void *ctx;
    /* Missing objects return a zero state, never fabricated ownership.
     * uid is the retained initiator for HKCU, zero for machine roots. */
    int (*read)(void *,const struct ndp_reg_object *,struct ndp_reg_state *);
    /* Enumerate a stable broker snapshot, including keys and values, below
     * root/uid/key. 1: an object, 0: end, -errno. No mutation during prepare. */
    int (*enumerate)(void *,const struct ndp_reg_object *,unsigned,struct ndp_reg_object *);
    /* Atomically compare the complete state INCLUDING owner. External hive
     * mutations must relinquish the previous package's ownership. */
    int (*compare_exchange)(void *,const struct ndp_reg_object *,const struct ndp_reg_state *,const struct ndp_reg_state *);
};
/* Canonical broker identity: HKCR aliases HKLM\Software\Classes. */
int ndp_reg_identity(const struct ndp_reg_effect *,uint32_t uid,struct ndp_reg_object *);
int ndp_reg_object_valid(const struct ndp_reg_object *);
int ndp_reg_object_equal(const struct ndp_reg_object *,const struct ndp_reg_object *);
int ndp_reg_state_valid(const struct ndp_reg_object *,const struct ndp_reg_state *);
int ndp_reg_state_equal(const struct ndp_reg_state *,const struct ndp_reg_state *);
int ndp_reg_ledger_valid(const struct ndp_reg_ledger *);
int ndp_reg_plan_valid(const struct ndp_reg_plan *);
/* Bind the immutable ownership file to the installed v2 manifest. */
int ndp_reg_bind(struct ndp_manifest *,const struct ndp_reg_ledger *);
/* V1 has private files/values only. Migration creates no global claims. */
int ndp_reg_migrate_v1(const struct ndp_manifest *,uint32_t uid,const uint8_t owner[32],struct ndp_reg_ledger *);
/* out is scratch/heap storage, never a kernel stack record. Old may be NULL.
 * On any refusal out is cleared, and no callback mutates live state. */
int ndp_reg_prepare(const struct ndp_reg_io *,uint32_t uid,const uint8_t owner[32],
                    const struct ndp_reg_ledger *old,const struct ndp_reg_effect *,unsigned,struct ndp_reg_plan *out);
/* fx-ndis round 14 (lead decision 5): the same with changes applied after
 * the owned effects as Windows keeps a removal-time co-installer's writes:
 * SET, DELETE, KEY and TREE only, never claimed (no ledger record, zero
 * owner), whoever owned the object before; created parents are unowned. */
int ndp_reg_prepare_unowned(const struct ndp_reg_io *,uint32_t uid,const uint8_t owner[32],
                            const struct ndp_reg_ledger *old,const struct ndp_reg_effect *,unsigned,
                            const struct ndp_reg_effect *unowned,unsigned unowned_count,struct ndp_reg_plan *out);
/* Persist the sealed plan before calling this; flush the broker afterwards
 * before the outer transaction's COMMIT. Recovery uses the same immutable
 * plan. Undo preserves an object another owner has changed meanwhile. */
int ndp_reg_replay(const struct ndp_reg_io *,const struct ndp_reg_plan *,int forward);
#endif
