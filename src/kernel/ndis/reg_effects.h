/* Registry transaction/ownership mechanism. The broker owns the live hive
 * and serializes compare_exchange; this code never opens a hive file.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_REG_EFFECTS_H
#define CIUKI_NDIS_REG_EFFECTS_H
#include "package.h"
enum { NDP_OBJECT_VALUE=1, NDP_OBJECT_KEY=2 };
struct ndp_reg_object {
    uint32_t root, uid, kind;
    char key[128], name[64];
};
_Static_assert(sizeof(struct ndp_reg_object)==204,"registry object format");
/* ---- v2 (fx-ndis rounds 9-14): fixed records, 256-byte values ----
 * Kept only to read the ownership.ndp of a package installed by those
 * versions (ndp_reg_ledger_upgrade); never written. */
#define NDP_REG_V2_RECORDS (NDP_EFFECTS*2u)
struct ndp_reg_state_v2 {
    uint32_t present, type, bytes;
    uint8_t data[NDP_DATA], owner[32];
};
struct ndp_reg_change_v2 {
    struct ndp_reg_object object;
    struct ndp_reg_state_v2 before, after;
};
struct ndp_reg_ledger_v2 {
    uint32_t version, size, count, uid;
    uint8_t owner[32];
    struct ndp_reg_change_v2 records[NDP_REG_V2_RECORDS];
    uint8_t seal[32];
};
#define NDP_REG_LEDGER_V2_BYTES 154448u
_Static_assert(sizeof(struct ndp_reg_state_v2)==300,"v2 registry state format");
_Static_assert(sizeof(struct ndp_reg_change_v2)==804,"v2 registry change format");
_Static_assert(sizeof(struct ndp_reg_ledger_v2)==NDP_REG_LEDGER_V2_BYTES,"v2 registry ownership format");
/* ---- v3 (fx-ndis round 15, lead decision 4): variable length ----
 * A value as large as a v9 manifest value (NDP_VALUE_MAX) and as many
 * changes and claims as a record holds (NDP_REG_RECORD_MAX, one store
 * record), counted dynamically like the v9 package values.
 *
 * An object's state as the io callbacks exchange it; data points to bytes
 * bytes (read: the caller's buffer of NDP_VALUE_MAX bytes). */
struct ndp_reg_state {
    uint32_t present, type, bytes;
    uint8_t owner[32];
    const uint8_t *data;
};
/* A state inside a v3 record: its data at offset in the record's pool. */
struct ndp_reg_slot { uint32_t present, type, bytes, offset; uint8_t owner[32]; };
struct ndp_reg_change {
    struct ndp_reg_object object;
    struct ndp_reg_slot before, after;
};
#define NDP_REG_VERSION 3u
#define NDP_REG_RECORD_MAX (4u*1024u*1024u)
/* The ownership ledger (ownership.ndp): this header, count records, their
 * pool (each record's before then after data, 4-byte aligned, in record
 * order, zero padding: one byte image), then the SHA-256 of everything
 * before it. size counts all of it. */
struct ndp_reg_ledger {
    uint32_t version, size, count, uid;
    uint8_t owner[32];
    uint32_t pool, reserved[3];
};
/* The registry plan: this header, count changes, their pool (as above),
 * the plan's ownership ledger (a v3 ledger record at offset `ledger`, its
 * own size), then the SHA-256 of everything before it. */
struct ndp_reg_plan {
    uint32_t version, size, count, pool, ledger;
    uint32_t reserved[3];
};
_Static_assert(sizeof(struct ndp_reg_slot)==48 && sizeof(struct ndp_reg_change)==300,"v3 registry record format");
_Static_assert(sizeof(struct ndp_reg_ledger)==64 && sizeof(struct ndp_reg_plan)==32,"v3 registry header format");
/* Accessors of a record whose validity was checked. */
static inline const struct ndp_reg_change *ndp_reg_ledger_records(const struct ndp_reg_ledger *l)
{ return (const struct ndp_reg_change *)(l+1); }
static inline const uint8_t *ndp_reg_ledger_pool(const struct ndp_reg_ledger *l)
{ return (const uint8_t *)(ndp_reg_ledger_records(l)+l->count); }
static inline const uint8_t *ndp_reg_ledger_seal(const struct ndp_reg_ledger *l)
{ return (const uint8_t *)l+l->size-32; }
static inline const struct ndp_reg_change *ndp_reg_plan_changes(const struct ndp_reg_plan *p)
{ return (const struct ndp_reg_change *)(p+1); }
static inline const uint8_t *ndp_reg_plan_pool(const struct ndp_reg_plan *p)
{ return (const uint8_t *)(ndp_reg_plan_changes(p)+p->count); }
static inline const struct ndp_reg_ledger *ndp_reg_plan_ledger(const struct ndp_reg_plan *p)
{ return (const struct ndp_reg_ledger *)((const uint8_t *)p+p->ledger); }
static inline const uint8_t *ndp_reg_plan_seal(const struct ndp_reg_plan *p)
{ return (const uint8_t *)p+p->size-32; }
static inline struct ndp_reg_state ndp_reg_slot_state(const struct ndp_reg_slot *s,const uint8_t *pool)
{
    struct ndp_reg_state v;v.present=s->present;v.type=s->type;v.bytes=s->bytes;
    for(unsigned i=0;i<32;i++) v.owner[i]=s->owner[i];
    v.data=pool+s->offset;return v;
}
/* The empty ledger's length (header and seal). */
#define NDP_REG_LEDGER_EMPTY ((uint32_t)(sizeof(struct ndp_reg_ledger)+32u))
struct ndp_reg_io {
    void *ctx;
    /* Missing objects return a zero state, never fabricated ownership.
     * uid is the retained initiator for HKCU, zero for machine roots. The
     * value's bytes go to buffer (NDP_VALUE_MAX bytes) and out->data
     * points to it. */
    int (*read)(void *,const struct ndp_reg_object *,struct ndp_reg_state *out,uint8_t *buffer);
    /* Enumerate a stable broker snapshot, including keys and values, below
     * root/uid/key. 1: an object, 0: end, -errno. No mutation during prepare. */
    int (*enumerate)(void *,const struct ndp_reg_object *,unsigned,struct ndp_reg_object *);
    /* Atomically compare the complete state INCLUDING owner. External hive
     * mutations must relinquish the previous package's ownership. */
    int (*compare_exchange)(void *,const struct ndp_reg_object *,const struct ndp_reg_state *,const struct ndp_reg_state *);
};
/* Canonical broker identity: HKCR aliases HKLM\Software\Classes. */
int ndp_reg_identity(const struct ndp_effect_view *,uint32_t uid,struct ndp_reg_object *);
int ndp_reg_object_valid(const struct ndp_reg_object *);
int ndp_reg_object_equal(const struct ndp_reg_object *,const struct ndp_reg_object *);
int ndp_reg_state_valid(const struct ndp_reg_object *,const struct ndp_reg_state *);
int ndp_reg_state_equal(const struct ndp_reg_state *,const struct ndp_reg_state *);
/* A record of exactly its size bytes (the caller's buffer has them). */
int ndp_reg_ledger_valid(const struct ndp_reg_ledger *);
int ndp_reg_plan_valid(const struct ndp_reg_plan *);
/* An ownership.ndp file image of a package installed by fx-ndis rounds
 * 9-14 (v2, exactly NDP_REG_LEDGER_V2_BYTES) or a v3 one: the v3 ledger it
 * holds. ndp_reg_ledger_upgrade_bytes: its length (0 invalid);
 * ndp_reg_ledger_upgrade: 1 and the valid v3 record in out[0..capacity). */
size_t ndp_reg_ledger_upgrade_bytes(const void *,size_t);
int ndp_reg_ledger_upgrade(const void *,size_t,struct ndp_reg_ledger *out,size_t capacity);
/* Every claim of the ledger is declared by the manifest's effects. */
int ndp_reg_declared(const struct ndp_manifest *,const struct ndp_reg_ledger *);
/* Bind the immutable ownership file (the ledger's own bytes) to the
 * installed manifest: declared, then ownership_hash/ownership_bytes and
 * the seal. */
int ndp_reg_bind(struct ndp_manifest *,const struct ndp_reg_ledger *);
/* V1 has private files/values only. Migration creates no global claims:
 * the empty ledger (NDP_REG_LEDGER_EMPTY bytes) in out[0..capacity). */
int ndp_reg_migrate_v1(const struct ndp_manifest *,uint32_t uid,const uint8_t owner[32],struct ndp_reg_ledger *,size_t capacity);
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
/* *out: a malloc'ed sealed plan (NULL on any refusal; no callback mutates
 * live state). old may be NULL. effects/unowned are declared effect views
 * (values up to NDP_VALUE_MAX). */
int ndp_reg_prepare(const struct ndp_reg_io *,uint32_t uid,const uint8_t owner[32],
                    const struct ndp_reg_ledger *old,const struct ndp_effect_view *,unsigned,struct ndp_reg_plan **out);
/* fx-ndis round 14 (lead decision 5): the same with changes applied after
 * the owned effects as Windows keeps a removal-time co-installer's writes:
 * SET, DELETE, KEY and TREE only, never claimed (no ledger record, zero
 * owner), whoever owned the object before; created parents are unowned. */
int ndp_reg_prepare_unowned(const struct ndp_reg_io *,uint32_t uid,const uint8_t owner[32],
                            const struct ndp_reg_ledger *old,const struct ndp_effect_view *,unsigned,
                            const struct ndp_effect_view *unowned,unsigned unowned_count,struct ndp_reg_plan **out);
/* fx-ndis round 27 (lead decision 1): *installed is 1 when the setup class
 * the manifest records already has its class key (HKLM\System\
 * CurrentControlSet\Control\Class\{class_guid}) in the live registry, 0
 * when not; a manifest without a class counts as installed (nothing to
 * install). The REGISTRY participant applies the manifest's
 * NDP_REG_CLASS_INSTALL effects, as unowned changes, only when it is 0. */
int ndp_reg_class_installed(const struct ndp_reg_io *,const struct ndp_manifest *,int *installed);
/* Persist the sealed plan before calling this; flush the broker afterwards
 * before the outer transaction's COMMIT. Recovery uses the same immutable
 * plan. Undo preserves an object another owner has changed meanwhile. */
int ndp_reg_replay(const struct ndp_reg_io *,const struct ndp_reg_plan *,int forward);
/* A malloc'ed copy of a valid plan or ledger record. */
struct ndp_reg_plan *ndp_reg_plan_clone(const struct ndp_reg_plan *);
struct ndp_reg_ledger *ndp_reg_ledger_clone(const struct ndp_reg_ledger *);
/* The effect view of a v1-v7 in-place effect record. */
static inline struct ndp_effect_view ndp_reg_effect_view(const struct ndp_reg_effect *e)
{
    struct ndp_effect_view v={e->root,e->operation,e->flags,e->line,e->inf,e->section,
                              {e->value.key,e->value.name,e->value.type,e->value.bytes,e->value.data}};
    return v;
}
#endif
#endif
