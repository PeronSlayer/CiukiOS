/* fx-ndis round 13: the REGISTRY broker's device co-installer capture
 * record. Private to the broker (which produces and retains it) and to the
 * importer's comparison (apps/control/driver_pack.c); never written to disk
 * and never accepted from a client. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_NDIS_CAPTURE_H
#define CIUKI_PRIVATE_NDIS_CAPTURE_H
#include "../../src/kernel/ndis/package.h"
/* The net change a co-installer run left on the package's private views
 * (adapter/ = the driver key HKR, service/, eventlog/, device/ = the device
 * instance key), compared with what SetupAPI's default handlers alone
 * produce: SET a value, DELETE a value, KEY create a key, TREE delete a key
 * and everything below it. */
enum { NDC_SET = 1, NDC_DELETE = 2, NDC_KEY = 3, NDC_TREE = 4 };
/* One DIF request as the helper ran it: code, the result SetupAPI's
 * sequence returned, the device co-installer calls made. Diagnostics. */
#define NDC_DIF_MAX 8u
struct ndc_dif { uint32_t code, result, calls, post; };
/* v2 (fx-ndis round 15, lead decision 4): variable length, like the v9
 * package tail, with no fixed count or value bound (values up to
 * NDP_VALUE_MAX, the record at most NDP_CAPTURE_MAX): this header, then
 * effect_count struct ndp_effect (global changes, data in the effect pool),
 * the effect pool, private_count struct ndc_private (data in the private
 * pool), the private pool, then the SHA-256 of everything before it. Each
 * datum at its canonical offset (record order, 4-byte aligned, zero
 * padding): one byte image. */
#define NDC_VERSION 2u
#define NDP_CAPTURE_MAX (4u*1024u*1024u)
struct ndc_private { uint32_t op, reserved; struct ndp_value value; };
struct ndp_capture {
    char magic[4];                 /* "NDC2" */
    uint32_t version, size;
    uint8_t base_seal[32];         /* the INF-only manifest the run was prepared for */
    uint32_t effect_count, private_count, dif_count, reserved;   /* reserved: NDC_REMOVAL or 0 */
    struct ndc_dif dif[NDC_DIF_MAX];
    /* Global changes: declared effects appended after the INF's own, with
     * inf = the package INF, section = "CoInstallers32", line = 1..n. */
    uint32_t effect_pool, private_pool, pad[2];
};
_Static_assert(sizeof(struct ndc_private) == 216, "capture private record");
_Static_assert(sizeof(struct ndp_capture) == 4 + 8 + 32 + 16 + NDC_DIF_MAX * 16 + 16, "capture record header");
#define NDC_SECTION "CoInstallers32"
/* fx-ndis round 14 (lead decision 5): a DIF_REMOVE run's record (global
 * changes only, no private ones), applied by the removal's EXECUTE as
 * unowned changes; never applicable to an installation. */
#define NDC_REMOVAL 1u
struct ndc_layout {
    const struct ndp_effect *effects;const uint8_t *effect_pool;
    const struct ndc_private *privates;const uint8_t *private_pool;
};
/* The regions of a record of size bytes (the caller's buffer has them);
 * every count is checked against the room first. */
static inline int ndc_layout(const struct ndp_capture *c,struct ndc_layout *l)
{
    if(!c || c->size<sizeof(*c)+32u || c->size>NDP_CAPTURE_MAX || (c->size&3)) return 0;
    size_t room=c->size-sizeof(*c)-32u;
    if(c->effect_count>room/sizeof(struct ndp_effect)) return 0;
    room-=(size_t)c->effect_count*sizeof(struct ndp_effect);
    if(c->effect_pool>room || (c->effect_pool&3)) return 0;
    room-=c->effect_pool;
    if(c->private_count>room/sizeof(struct ndc_private)) return 0;
    room-=(size_t)c->private_count*sizeof(struct ndc_private);
    if(c->private_pool!=room || (c->private_pool&3)) return 0;
    l->effects=(const struct ndp_effect *)(c+1);l->effect_pool=(const uint8_t *)(l->effects+c->effect_count);
    l->privates=(const struct ndc_private *)(l->effect_pool+c->effect_pool);
    l->private_pool=(const uint8_t *)(l->privates+c->private_count);
    return 1;
}
static inline int ndc_effect_at(const struct ndp_capture *c,unsigned i,struct ndp_effect_view *v)
{
    struct ndc_layout l;
    if(!v || !ndc_layout(c,&l) || i>=c->effect_count) return 0;
    const struct ndp_effect *e=&l.effects[i];
    v->root=e->root;v->operation=e->operation;v->flags=e->flags;v->line=e->line;v->inf=e->inf;v->section=e->section;
    return ndp_view_of(&e->value,l.effect_pool,c->effect_pool,&v->value);
}
static inline int ndc_private_at(const struct ndp_capture *c,unsigned i,uint32_t *op,struct ndp_value_view *v)
{
    struct ndc_layout l;
    if(!v || !op || !ndc_layout(c,&l) || i>=c->private_count) return 0;
    *op=l.privates[i].op;
    return ndp_view_of(&l.privates[i].value,l.private_pool,c->private_pool,v);
}
#endif
