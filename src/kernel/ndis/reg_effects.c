/* SPDX-License-Identifier: GPL-2.0-only */
#include "reg_effects.h"
#include "../../../sdk/private/registry_names.h"
#include <ciuki/sha256.h>
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#define NDP_REG_USER 1   /* preparation and replay: user space only */
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#else
#define NDP_REG_USER 0
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#endif
static int zero(const void *p,size_t n)
{ const uint8_t *b=p;for(size_t i=0;i<n;i++) if(b[i]) return 0;return 1; }
static int equal(const char *a,const char *b)
{ return ciuki_reg_compare(a,1,b,1,0); }
static int term(const char *s,size_t n) { for(size_t i=0;i<n;i++) if(!s[i]) return 1;return 0; }
int ndp_reg_object_valid(const struct ndp_reg_object *o)
{
    return o && o->root>=NDP_HKLM && o->root<=NDP_HKCU &&
           (o->root==NDP_HKCU?o->uid!=0:o->uid==0) &&
           (o->kind==NDP_OBJECT_KEY || o->kind==NDP_OBJECT_VALUE) &&
           term(o->key,sizeof(o->key)) && (!o->key[0] || ndp_registry_path(o->key)) &&
           ciuki_reg_ansi_name(o->name,sizeof(o->name)) && (o->kind!=NDP_OBJECT_KEY || !o->name[0]);
}
int ndp_reg_object_equal(const struct ndp_reg_object *a,const struct ndp_reg_object *b)
{ return a->root==b->root && a->uid==b->uid && a->kind==b->kind && equal(a->key,b->key) && equal(a->name,b->name); }
static int identity_view(const struct ndp_effect_view *e,uint32_t uid,struct ndp_reg_object *o)
{
    memset(o,0,sizeof(*o));o->root=e->root==NDP_HKCR?NDP_HKLM:e->root;
    o->uid=e->root==NDP_HKCU?uid:0;o->kind=e->operation==NDP_REG_KEY?NDP_OBJECT_KEY:NDP_OBJECT_VALUE;
    const char *stem=e->root==NDP_HKCR?(e->value.key[0]?"Software\\Classes\\":"Software\\Classes"):"";
    size_t n=strlen(stem),len=strlen(e->value.key);
    if(n+len>=sizeof(o->key)) return -ENAMETOOLONG;
    size_t name=strlen(e->value.name);if(name>=sizeof(o->name)) return -ENAMETOOLONG;
    memcpy(o->key,stem,n);memcpy(o->key+n,e->value.key,len+1);memcpy(o->name,e->value.name,name+1);return 0;
}
int ndp_reg_identity(const struct ndp_effect_view *e,uint32_t uid,struct ndp_reg_object *o)
{
    if(!o || !e || !ndp_effect_view_valid(e,NDP_VERSION) || (e->root==NDP_HKCU && !uid)) return -EINVAL;
    return identity_view(e,uid,o);
}
int ndp_reg_state_valid(const struct ndp_reg_object *o,const struct ndp_reg_state *s)
{
    if(!o || !s || s->present>1 || s->bytes>NDP_VALUE_MAX || (s->bytes && !s->data)) return 0;
    /* Machine/account root keys are permanent shared infrastructure. Never
     * accept a sealed plan that creates, erases or claims one. */
    if(o->kind==NDP_OBJECT_KEY && !o->key[0] && (!s->present || !zero(s->owner,32))) return 0;
    if(!s->present) return !s->type && !s->bytes && zero(s->owner,32);
    if(o->kind==NDP_OBJECT_KEY) return !s->type && !s->bytes;
    return ndp_value_valid(s->type,s->data,s->bytes);
}
int ndp_reg_state_equal(const struct ndp_reg_state *a,const struct ndp_reg_state *b)
{
    return a->present==b->present && a->type==b->type && a->bytes==b->bytes &&
           (!a->bytes || !memcmp(a->data,b->data,a->bytes)) && !memcmp(a->owner,b->owner,32);
}
/* The slots of count records in their pool: each before then after datum
 * at its canonical offset (record order, 4-byte aligned, zero padding),
 * every state valid for its object; the pool holds exactly them. */
static int slots_valid(const struct ndp_reg_change *r,unsigned count,const uint8_t *pool,uint32_t pool_bytes)
{
    uint32_t at=0;
    for(unsigned i=0;i<count;i++) for(unsigned k=0;k<2;k++) {
        const struct ndp_reg_slot *s=k?&r[i].after:&r[i].before;
        if(s->offset!=at || s->bytes>NDP_VALUE_MAX || ndp_pad4(s->bytes)>pool_bytes-at ||
           !zero(pool+at+s->bytes,ndp_pad4(s->bytes)-s->bytes)) return 0;
        struct ndp_reg_state v=ndp_reg_slot_state(s,pool);
        if(!ndp_reg_state_valid(&r[i].object,&v)) return 0;
        at+=ndp_pad4(s->bytes);
    }
    return at==pool_bytes;
}
static void record_seal(const void *p,uint32_t size,uint8_t *seal) { sha256(p,size-32,seal); }
static int seal_valid(const void *p,uint32_t size)
{ uint8_t hash[32];sha256(p,size-32,hash);return !memcmp(hash,(const uint8_t *)p+size-32,32); }
int ndp_reg_ledger_valid(const struct ndp_reg_ledger *l)
{
    if(!l || l->version!=NDP_REG_VERSION || l->size<NDP_REG_LEDGER_EMPTY || l->size>NDP_REG_RECORD_MAX || (l->size&3) ||
       zero(l->owner,32) || !zero(l->reserved,sizeof(l->reserved))) return 0;
    size_t room=l->size-NDP_REG_LEDGER_EMPTY;
    if(l->count>room/sizeof(struct ndp_reg_change)) return 0;
    room-=(size_t)l->count*sizeof(struct ndp_reg_change);
    if(l->pool!=room) return 0;
    const struct ndp_reg_change *r=ndp_reg_ledger_records(l);
    if(!slots_valid(r,l->count,ndp_reg_ledger_pool(l),l->pool)) return 0;
    for(unsigned i=0;i<l->count;i++) {
        const struct ndp_reg_change *c=&r[i];
        if(!ndp_reg_object_valid(&c->object) || (c->object.root==NDP_HKCU && c->object.uid!=l->uid) ||
           !c->after.present || memcmp(c->after.owner,l->owner,32)) return 0;
        for(unsigned j=0;j<i;j++) if(ndp_reg_object_equal(&r[j].object,&c->object)) return 0;
    }
    return seal_valid(l,l->size);
}
int ndp_reg_plan_valid(const struct ndp_reg_plan *p)
{
    if(!p || p->version!=NDP_REG_VERSION || p->size>NDP_REG_RECORD_MAX || (p->size&3) ||
       p->size<sizeof(*p)+NDP_REG_LEDGER_EMPTY+32u || !zero(p->reserved,sizeof(p->reserved))) return 0;
    size_t room=p->size-sizeof(*p)-32u;
    if(p->count>room/sizeof(struct ndp_reg_change)) return 0;
    room-=(size_t)p->count*sizeof(struct ndp_reg_change);
    if(p->pool>room || (p->pool&3)) return 0;
    room-=p->pool;
    if(p->ledger!=sizeof(*p)+(size_t)p->count*sizeof(struct ndp_reg_change)+p->pool || room<NDP_REG_LEDGER_EMPTY) return 0;
    const struct ndp_reg_ledger *l=ndp_reg_plan_ledger(p);
    if(l->size!=room || !ndp_reg_ledger_valid(l)) return 0;
    const struct ndp_reg_change *c=ndp_reg_plan_changes(p);
    if(!slots_valid(c,p->count,ndp_reg_plan_pool(p),p->pool)) return 0;
    for(unsigned i=0;i<p->count;i++) {
        if(!ndp_reg_object_valid(&c[i].object)) return 0;
        for(unsigned j=0;j<i;j++) if(ndp_reg_object_equal(&c[j].object,&c[i].object)) return 0;
    }
    return seal_valid(p,p->size);
}
/* ---- v2 ownership.ndp (rounds 9-14) ---- */
static int state_v2_valid(const struct ndp_reg_object *o,const struct ndp_reg_state_v2 *s)
{
    if(!o || !s || s->present>1 || s->bytes>NDP_DATA) return 0;
    if(o->kind==NDP_OBJECT_KEY && !o->key[0] && (!s->present || !zero(s->owner,32))) return 0;
    if(!s->present) return zero(s,sizeof(*s));
    if(o->kind==NDP_OBJECT_KEY) return !s->type && !s->bytes && zero(s->data,sizeof(s->data));
    return ndp_data_valid(s->type,s->data,s->bytes);
}
static int ledger_v2_valid(const struct ndp_reg_ledger_v2 *l)
{
    if(!l || l->version!=2 || l->size!=sizeof(*l) || l->count>NDP_REG_V2_RECORDS || zero(l->owner,32)) return 0;
    for(unsigned i=0;i<l->count;i++) {
        const struct ndp_reg_change_v2 *c=&l->records[i];
        if(!ndp_reg_object_valid(&c->object) || (c->object.root==NDP_HKCU && c->object.uid!=l->uid) ||
           !state_v2_valid(&c->object,&c->before) || !state_v2_valid(&c->object,&c->after) ||
           !c->after.present || memcmp(c->after.owner,l->owner,32)) return 0;
        for(unsigned j=0;j<i;j++) if(ndp_reg_object_equal(&l->records[j].object,&c->object)) return 0;
    }
    uint8_t hash[32];sha256(l,offsetof(struct ndp_reg_ledger_v2,seal),hash);return !memcmp(hash,l->seal,32);
}
size_t ndp_reg_ledger_upgrade_bytes(const void *raw,size_t bytes)
{
    if(!raw || bytes<8) return 0;
    uint32_t version,size;memcpy(&version,raw,4);memcpy(&size,(const uint8_t *)raw+4,4);
    if(version==NDP_REG_VERSION) return size==bytes && ndp_reg_ledger_valid(raw)?bytes:0;
    if(version!=2 || bytes!=NDP_REG_LEDGER_V2_BYTES || !ledger_v2_valid(raw)) return 0;
    const struct ndp_reg_ledger_v2 *l=raw;size_t total=NDP_REG_LEDGER_EMPTY+(size_t)l->count*sizeof(struct ndp_reg_change);
    for(unsigned i=0;i<l->count;i++) total+=ndp_pad4(l->records[i].before.bytes)+ndp_pad4(l->records[i].after.bytes);
    return total;
}
static void slot_v2(struct ndp_reg_slot *s,const struct ndp_reg_state_v2 *v,uint8_t *pool,uint32_t *at)
{
    s->present=v->present;s->type=v->type;s->bytes=v->bytes;s->offset=*at;memcpy(s->owner,v->owner,32);
    memcpy(pool+*at,v->data,v->bytes);*at+=ndp_pad4(v->bytes);
}
int ndp_reg_ledger_upgrade(const void *raw,size_t bytes,struct ndp_reg_ledger *out,size_t capacity)
{
    size_t total=ndp_reg_ledger_upgrade_bytes(raw,bytes);
    if(!total || !out || capacity<total) return 0;
    uint32_t version;memcpy(&version,raw,4);
    if(version==NDP_REG_VERSION) { memmove(out,raw,bytes);return 1; }
    const struct ndp_reg_ledger_v2 *l=raw;
    memset(out,0,total);out->version=NDP_REG_VERSION;out->size=(uint32_t)total;out->count=l->count;out->uid=l->uid;
    memcpy(out->owner,l->owner,32);
    struct ndp_reg_change *r=(struct ndp_reg_change *)(out+1);uint8_t *pool=(uint8_t *)(r+l->count);uint32_t at=0;
    for(unsigned i=0;i<l->count;i++) {
        r[i].object=l->records[i].object;
        slot_v2(&r[i].before,&l->records[i].before,pool,&at);slot_v2(&r[i].after,&l->records[i].after,pool,&at);
    }
    out->pool=at;record_seal(out,out->size,(uint8_t *)out+out->size-32);
    return ndp_reg_ledger_valid(out);
}
int ndp_reg_declared(const struct ndp_manifest *m,const struct ndp_reg_ledger *l)
{
    if(!m || ndp_rules(m)<2 || !ndp_manifest_valid(m) || !ndp_reg_ledger_valid(l)) return -EINVAL;
    const struct ndp_reg_change *r=ndp_reg_ledger_records(l);
    for(unsigned i=0;i<l->count;i++) {
        int declared=0;
        for(unsigned j=0;j<m->effect_count;j++) {
            struct ndp_effect_view ev;const struct ndp_effect_view *e=&ev;struct ndp_reg_object o;
            if(!ndp_effect_at(m,j,&ev)) return -EINVAL;
            if((e->operation==NDP_REG_SET || e->operation==NDP_REG_KEY || e->operation==NDP_REG_BITS) &&
               !(e->flags&NDP_REG_CLASS_INSTALL) && ndp_effect_view_valid(e,ndp_rules(m)) && (e->root!=NDP_HKCU || l->uid) && !identity_view(e,l->uid,&o)) {
                const struct ndp_reg_object *claim=&r[i].object;
                if(ndp_reg_object_equal(&o,claim)) declared=1;
                /* Missing parents are effects of creating the declared key or
                 * value, not authority to claim an unrelated sibling. */
                if(claim->kind==NDP_OBJECT_KEY && claim->root==o.root && claim->uid==o.uid &&
                   ciuki_reg_compare(o.key,1,claim->key,1,1)) declared=1;
            }
        }
        if(!declared) return -EINVAL;
    }
    return 0;
}
int ndp_reg_bind(struct ndp_manifest *m,const struct ndp_reg_ledger *l)
{
    int e=ndp_reg_declared(m,l);if(e) return e;
    sha256(l,l->size,m->ownership_hash);m->ownership_bytes=l->size;ndp_seal(m);return 0;   /* m: the whole record */
}
static void ledger_empty(struct ndp_reg_ledger *l,uint32_t uid,const uint8_t owner[32])
{
    memset(l,0,NDP_REG_LEDGER_EMPTY);l->version=NDP_REG_VERSION;l->size=NDP_REG_LEDGER_EMPTY;l->uid=uid;
    memcpy(l->owner,owner,32);record_seal(l,l->size,(uint8_t *)l+l->size-32);
}
int ndp_reg_migrate_v1(const struct ndp_manifest *m,uint32_t uid,const uint8_t owner[32],struct ndp_reg_ledger *l,size_t capacity)
{
    if(!m || !l || !owner || zero(owner,32) || capacity<NDP_REG_LEDGER_EMPTY || ndp_rules(m)!=1 || !ndp_manifest_valid(m)) return -EINVAL;
    ledger_empty(l,uid,owner);return 0;
}
#if NDP_REG_USER
/* ---- preparation (user space: the REGISTRY broker) ----
 * The work set: changes and claims individually allocated (stable
 * addresses), their states' data in one growing pool by offset (copying a
 * slot shares immutable bytes; a changed value is appended). */
#define CHANGES_MAX ((unsigned)(NDP_REG_RECORD_MAX/sizeof(struct ndp_reg_change)))
#define WORK_POOL_MAX (8u*NDP_REG_RECORD_MAX)
struct work {
    struct ndp_reg_change **changes;unsigned count,cap;
    struct ndp_reg_change **owned;unsigned owned_count,owned_cap;
    uint8_t *pool;size_t pool_bytes,pool_cap;
    uint32_t uid;uint8_t owner[32];
    uint8_t *buffer,*scratch;   /* NDP_VALUE_MAX each */
};
static void work_free(struct work *w)
{
    for(unsigned i=0;i<w->count;i++) free(w->changes[i]);
    for(unsigned i=0;i<w->owned_count;i++) free(w->owned[i]);
    free(w->changes);free(w->owned);free(w->pool);free(w->buffer);free(w->scratch);memset(w,0,sizeof(*w));
}
static int pool_put(struct work *w,const uint8_t *data,uint32_t bytes,uint32_t *offset)
{
    if(!bytes) { *offset=0;return 0; }
    if(bytes>w->pool_cap-w->pool_bytes) {
        size_t inside=w->pool && data>=w->pool && data<w->pool+w->pool_bytes?(size_t)(data-w->pool):SIZE_MAX;
        size_t cap=w->pool_cap?w->pool_cap:4096;
        while(cap-w->pool_bytes<bytes) { if(cap>WORK_POOL_MAX) return -E2BIG;cap*=2; }
        uint8_t *grown=realloc(w->pool,cap);if(!grown) return -ENOMEM;
        w->pool=grown;w->pool_cap=cap;
        if(inside!=SIZE_MAX) data=w->pool+inside;
    }
    memmove(w->pool+w->pool_bytes,data,bytes);*offset=(uint32_t)w->pool_bytes;w->pool_bytes+=bytes;return 0;
}
static struct ndp_reg_state view(const struct work *w,const struct ndp_reg_slot *s) { return ndp_reg_slot_state(s,w->pool); }
static int store(struct work *w,struct ndp_reg_slot *s,const struct ndp_reg_state *v)
{
    uint32_t offset;int e=pool_put(w,v->data,v->bytes,&offset);if(e) return e;
    s->present=v->present;s->type=v->type;s->bytes=v->bytes;s->offset=offset;memcpy(s->owner,v->owner,32);return 0;
}
static int slot_equal(const struct work *w,const struct ndp_reg_slot *a,const struct ndp_reg_slot *b)
{ struct ndp_reg_state x=view(w,a),y=view(w,b);return ndp_reg_state_equal(&x,&y); }
/* An absent object; a present key (no data) owned by who (NULL: unowned). */
static void slot_absent(struct ndp_reg_slot *s) { memset(s,0,sizeof(*s)); }
static void slot_key(struct ndp_reg_slot *s,const uint8_t *who) { memset(s,0,sizeof(*s));s->present=1;if(who) memcpy(s->owner,who,32); }
static int grow(struct ndp_reg_change ***list,unsigned count,unsigned *cap)
{
    if(count<*cap) return 0;
    if(count>=CHANGES_MAX) return -E2BIG;
    unsigned n=*cap?*cap*2:64;struct ndp_reg_change **grown=realloc(*list,n*sizeof(**list));if(!grown) return -ENOMEM;
    *list=grown;*cap=n;return 0;
}
static struct ndp_reg_change *lookup(struct ndp_reg_change **list,unsigned count,const struct ndp_reg_object *o)
{ for(unsigned i=0;i<count;i++) if(ndp_reg_object_equal(&list[i]->object,o)) return list[i];return 0; }
static int snapshot(const struct ndp_reg_io *io,struct work *w,const struct ndp_reg_object *o,struct ndp_reg_change **out)
{
    struct ndp_reg_change *c=lookup(w->changes,w->count,o);
    if(!c) {
        int e=grow(&w->changes,w->count,&w->cap);if(e) return e;
        struct ndp_reg_state now;memset(&now,0,sizeof(now));
        e=io->read(io->ctx,o,&now,w->buffer);if(e) return e;
        if(!ndp_reg_state_valid(o,&now)) return -EINVAL;
        c=calloc(1,sizeof(*c));if(!c) return -ENOMEM;
        c->object=*o;
        if((e=store(w,&c->before,&now))) { free(c);return e; }
        c->after=c->before;w->changes[w->count++]=c;
    }
    *out=c;return 0;
}
/* A new claim of o whose state before this package was `before`. */
static int claim(struct work *w,const struct ndp_reg_object *o,const struct ndp_reg_slot *before,struct ndp_reg_change **out)
{
    int e=grow(&w->owned,w->owned_count,&w->owned_cap);if(e) return e;
    struct ndp_reg_change *own=calloc(1,sizeof(*own));if(!own) return -ENOMEM;
    own->object=*o;own->before=*before;w->owned[w->owned_count++]=own;*out=own;return 0;
}
static void relinquish(struct work *w,struct ndp_reg_change *c)
{
    unsigned i=0;while(i<w->owned_count && w->owned[i]!=c) i++;
    if(i==w->owned_count) return;
    free(c);memmove(&w->owned[i],&w->owned[i+1],(w->owned_count-i-1)*sizeof(w->owned[0]));w->owned_count--;
}
static void erase(struct work *w,struct ndp_reg_change *c)
{
    struct ndp_reg_change *owned=lookup(w->owned,w->owned_count,&c->object);
    /* A declaration cannot delete a system/other-package value. If this
     * package replaced a system value earlier in this plan, restore it. */
    if(owned && slot_equal(w,&c->after,&owned->after)) { c->after=owned->before;relinquish(w,owned); }
}
static int below(const struct ndp_reg_object *o,const struct ndp_reg_object *root)
{
    if(o->root!=root->root || o->uid!=root->uid) return 0;
    return !root->key[0] || ciuki_reg_compare(o->key,1,root->key,1,1);
}
static unsigned depth(const struct ndp_reg_object *o)
{ unsigned n=1;for(const char *s=o->key;*s;s++) if(*s=='\\') n++;return n; }
/* Actual parents must exist before a value can be materialized in the live
 * hive. Claim only parents we create; shared, pre-existing parents remain
 * shared even when another package owns the key itself. */
static int parents(const struct ndp_reg_io *io,struct work *w)
{
    unsigned leaves=w->count;
    for(unsigned i=0;i<leaves;i++) {
        const struct ndp_reg_change *leaf=w->changes[i];   /* stable while new changes are appended */
        if(!leaf->after.present || memcmp(leaf->after.owner,w->owner,32)) continue;
        struct ndp_reg_object o=leaf->object;o.kind=NDP_OBJECT_KEY;memset(o.name,0,sizeof(o.name));
        size_t length=strlen(o.key);
        if(!length) continue; /* values at an already existing root */
        for(size_t at=0;at<=length;at++) if(o.key[at]=='\\' || !o.key[at]) {
            if(at==length && leaf->object.kind==NDP_OBJECT_KEY) break;
            char save=o.key[at];o.key[at]=0;
            struct ndp_reg_change *c;int r=snapshot(io,w,&o,&c);if(r) return r;
            if(!c->after.present) {
                struct ndp_reg_change *own;if((r=claim(w,&o,&c->after,&own))) return r;
                slot_key(&c->after,w->owner);own->after=c->after;
            }
            o.key[at]=save;
        }
    }
    return 0;
}
/* Do not remove an implicit/explicit key while a foreign child/value remains.
 * Examine deepest keys first so retaining a child also retains its ancestors.
 * Such a leftover key becomes shared; it is no longer a package claim. */
static int retain_shared_keys(const struct ndp_reg_io *io,struct work *w)
{
    for(unsigned d=128;d;d--) for(unsigned i=0;i<w->count;i++) {
        struct ndp_reg_change *c=w->changes[i];
        if(c->object.kind!=NDP_OBJECT_KEY || c->after.present || !c->before.present || depth(&c->object)!=d) continue;
        int keep=0;
        for(unsigned j=0;j<w->count;j++) if(j!=i && w->changes[j]->after.present && below(&w->changes[j]->object,&c->object)) keep=1;
        if(!io->enumerate) return -EOPNOTSUPP;
        for(unsigned at=0;;at++) {
            struct ndp_reg_object o={0};int found=io->enumerate(io->ctx,&c->object,at,&o);
            if(found<0) return found;
            if(!found) break;
            if(at==CHANGES_MAX) return -E2BIG;
            if(found!=1 || !ndp_reg_object_valid(&o) || !below(&o,&c->object)) return -EINVAL;
            if(ndp_reg_object_equal(&o,&c->object)) continue;
            struct ndp_reg_change *child=lookup(w->changes,w->count,&o);
            if(!child || child->after.present) keep=1;
        }
        if(keep) slot_key(&c->after,NULL);
    }
    return 0;
}
static unsigned order(const struct ndp_reg_change *c)
{
    if(c->object.kind!=NDP_OBJECT_KEY) return 256;
    return c->after.present ? depth(&c->object) : 512-depth(&c->object);
}
static void sort_changes(struct work *w)
{
    for(unsigned i=1;i<w->count;i++) {
        struct ndp_reg_change *c=w->changes[i];unsigned j=i;
        while(j && order(w->changes[j-1])>order(c)) { w->changes[j]=w->changes[j-1];j--; }
        w->changes[j]=c;
    }
}
/* Set the slot to a value of type, data (bytes), owner who. */
static int put_value(struct work *w,struct ndp_reg_slot *s,uint32_t type,const uint8_t *data,uint32_t bytes,const uint8_t *who)
{
    struct ndp_reg_state v;memset(&v,0,sizeof(v));v.present=1;v.type=type;v.bytes=bytes;v.data=data;
    if(who) memcpy(v.owner,who,32);
    return store(w,s,&v);
}
static int apply_effect(const struct ndp_reg_io *io,struct work *w,const struct ndp_reg_ledger *old,const struct ndp_effect_view *e)
{
    struct ndp_reg_object o;int identity=ndp_reg_identity(e,w->uid,&o);if(identity) return identity;
    if(e->operation==NDP_REG_TREE) {
        /* Start with already staged objects (not yet in the live hive). */
        for(unsigned i=0;i<w->count;i++) if(below(&w->changes[i]->object,&o)) erase(w,w->changes[i]);
        /* A machine/account root is permanent. All deletable claims are
         * already in this plan (old claims were retired above). Walking the
         * whole system would read foreign data for which this declaration
         * has no deletion authority, including opaque metadata. */
        if(!o.key[0]) return 0;
        if(!io->enumerate) return -EOPNOTSUPP;
        for(unsigned i=0;i<=CHANGES_MAX;i++) {
            struct ndp_reg_object child={0};int found=io->enumerate(io->ctx,&o,i,&child);
            if(found<0) return found;
            if(!found) return 0;
            if(found!=1 || !ndp_reg_object_valid(&child) || !below(&child,&o)) return -EINVAL;
            struct ndp_reg_change *c;int r=snapshot(io,w,&child,&c);if(r) return r;erase(w,c);
        }
        return -E2BIG;
    }
    struct ndp_reg_change *c;int r=snapshot(io,w,&o,&c);if(r) return r;
    if(e->operation==NDP_REG_DELETE) { erase(w,c);return 0; }
    struct ndp_reg_change *owned=lookup(w->owned,w->owned_count,&o);
    if(e->operation==NDP_REG_REMOVE_STRING) {
        /* Deletion has no authority over system or competing package values.
         * Old-package claims are already undone before new declarations. */
        if(!owned || !slot_equal(w,&c->after,&owned->after)) return 0;
        if(c->after.type!=NDP_MULTI_STRING) return 0;
        struct ndp_reg_state now=view(w,&c->after);uint32_t bytes;
        if(!ndp_multi_remove_into(now.data,now.bytes,(const char *)e->value.data,w->scratch,NDP_VALUE_MAX,&bytes)) return -EINVAL;
        if((r=put_value(w,&c->after,NDP_MULTI_STRING,w->scratch,bytes,c->after.owner))) return r;
        owned->after=c->after;return 0;
    }
    const struct ndp_reg_change *previous=0;const uint8_t *old_pool=old?ndp_reg_ledger_pool(old):NULL;
    if(old) for(unsigned i=0;i<old->count;i++) if(ndp_reg_object_equal(&ndp_reg_ledger_records(old)[i].object,&o)) previous=&ndp_reg_ledger_records(old)[i];
    int retired=0;
    if(previous && !owned) {
        struct ndp_reg_state before=view(w,&c->before),after=view(w,&c->after);
        struct ndp_reg_state was=ndp_reg_slot_state(&previous->after,old_pool),had=ndp_reg_slot_state(&previous->before,old_pool);
        retired=ndp_reg_state_equal(&before,&was) && ndp_reg_state_equal(&after,&had);
    }
    if(e->operation==NDP_REG_BITS) {
        /* Existing bytes only. All changes stay in the detached plan until
         * the outer journal and live participant publish them. */
        const struct ndp_reg_slot *source=retired?&c->before:&c->after;
        if(!source->present) return 0;
        if(source->type!=NDP_BINARY) return -EOPNOTSUPP;
        unsigned index=e->value.data[1];
        if(index>=source->bytes) return -ERANGE;
        if(!retired && !zero(source->owner,32) && memcmp(source->owner,w->owner,32)) return -EBUSY;
        struct ndp_reg_state was=view(w,source);
        uint8_t before=was.data[index],mask=e->value.data[0];
        uint8_t after=e->flags&NDP_REG_SETBITS?(uint8_t)(before|mask):(uint8_t)(before&~mask);
        if(after==before && !retired) return 0; /* an unchanged system value stays unowned */
        if(!owned && (r=claim(w,&o,&c->after,&owned))) return r;
        /* preserve the installed bytes during owner transfer */
        memcpy(w->scratch,was.data,was.bytes);w->scratch[index]=after;
        if((r=put_value(w,&c->after,NDP_BINARY,w->scratch,was.bytes,w->owner))) return r;
        owned->after=c->after;return 0;
    }
    int present=retired?c->before.present:c->after.present;
    /* KEYONLY opens an existing key without changing its owner. Packages
     * routinely share parents; only a key we actually create is our claim. */
    if(e->operation==NDP_REG_KEY && c->after.present) return 0;
    if((e->flags&NDP_REG_NOCLOBBER) && present && !retired) return 0;
    if((e->flags&NDP_REG_OVERWRITE) && !present) return 0;
    if(c->after.present && !zero(c->after.owner,32) && memcmp(c->after.owner,w->owner,32)) return -EBUSY;
    uint32_t combined_bytes=0;
    if((e->flags&NDP_REG_APPEND) && !(retired && (e->flags&NDP_REG_NOCLOBBER))) {
        if(!e->value.data[0]) return 0;
        static const uint8_t empty[2]={0,0};
        struct ndp_reg_state now=view(w,&c->after);
        if(now.present && now.type!=NDP_MULTI_STRING) return -EOPNOTSUPP;
        if(!ndp_multi_append_into(now.present?now.data:empty,now.present?now.bytes:2,e->value.data,e->value.bytes,
                                  w->scratch,NDP_VALUE_MAX,&combined_bytes)) return -E2BIG;
    }
    if(!owned && (r=claim(w,&o,&c->after,&owned))) return r;
    if(retired && (e->flags&NDP_REG_NOCLOBBER)) c->after=c->before;
    else if(e->operation==NDP_REG_SET) {
        if((r=put_value(w,&c->after,e->value.type,combined_bytes?w->scratch:e->value.data,
                        combined_bytes?combined_bytes:e->value.bytes,NULL))) return r;
    } else slot_key(&c->after,NULL);
    memcpy(c->after.owner,w->owner,32);owned->after=c->after;return 0;
}
/* fx-ndis round 14 (lead decision 5): a change a removal-time co-installer
 * made (DIF_REMOVE), applied as Windows keeps it: after the package's own
 * values are undone, never claimed (no ledger record, no owner), whoever
 * owned the object before. A created value or key gets its missing parent
 * keys, unowned too; TREE removes the key and every object below it. */
static int unowned_parents(const struct ndp_reg_io *io,struct work *w,const struct ndp_reg_object *leaf)
{
    struct ndp_reg_object o=*leaf;o.kind=NDP_OBJECT_KEY;memset(o.name,0,sizeof(o.name));
    size_t length=strlen(o.key);
    for(size_t at=1;at<=length;at++) if(o.key[at]=='\\' || !o.key[at]) {
        if(at==length && leaf->kind==NDP_OBJECT_KEY) break;
        char save=o.key[at];o.key[at]=0;
        struct ndp_reg_change *c;int r=snapshot(io,w,&o,&c);if(r) return r;
        if(!c->after.present) slot_key(&c->after,NULL);
        o.key[at]=save;
    }
    return 0;
}
static int apply_unowned(const struct ndp_reg_io *io,struct work *w,const struct ndp_effect_view *e)
{
    struct ndp_reg_object o;int r=ndp_reg_identity(e,w->uid,&o);if(r) return r;
    struct ndp_reg_change *c;
    if(e->operation==NDP_REG_TREE) {
        if(!o.key[0]) return -EPERM;   /* a machine/account root is permanent */
        if(!io->enumerate) return -EOPNOTSUPP;
        for(unsigned i=0;i<=CHANGES_MAX;i++) {
            struct ndp_reg_object child={0};int found=io->enumerate(io->ctx,&o,i,&child);
            if(found<0) return found;
            if(!found) break;
            if(i==CHANGES_MAX) return -E2BIG;
            if(found!=1 || !ndp_reg_object_valid(&child) || !below(&child,&o)) return -EINVAL;
            if((r=snapshot(io,w,&child,&c))) return r;
            slot_absent(&c->after);
        }
        for(unsigned i=0;i<w->count;i++) if(below(&w->changes[i]->object,&o)) slot_absent(&w->changes[i]->after);
        return 0;
    }
    if(e->operation==NDP_REG_BITS) {
        /* fx-ndis round 28 (lead decision 2): a class installation's BitReg
         * on an existing REG_BINARY byte; an absent value is left as it is,
         * as the owned path leaves it. A co-installer capture never makes
         * one (its four forms stay the only others). */
        if(!(e->flags&NDP_REG_CLASS_INSTALL)) return -EINVAL;
        if((r=snapshot(io,w,&o,&c))) return r;
        if(!c->after.present) return 0;
        if(c->after.type!=NDP_BINARY) return -EOPNOTSUPP;
        const unsigned index=e->value.data[1];
        if(index>=c->after.bytes) return -ERANGE;
        struct ndp_reg_state was=view(w,&c->after);
        const uint8_t mask=e->value.data[0];
        memcpy(w->scratch,was.data,was.bytes);
        w->scratch[index]=e->flags&NDP_REG_SETBITS?(uint8_t)(was.data[index]|mask):(uint8_t)(was.data[index]&~mask);
        return put_value(w,&c->after,NDP_BINARY,w->scratch,was.bytes,NULL);
    }
    if(e->operation!=NDP_REG_SET && e->operation!=NDP_REG_DELETE && e->operation!=NDP_REG_KEY) return -EINVAL;
    if((r=snapshot(io,w,&o,&c))) return r;
    if(e->operation==NDP_REG_DELETE) { slot_absent(&c->after);return 0; }
    if(e->operation==NDP_REG_KEY && c->after.present) return 0;
    if(e->operation==NDP_REG_SET) { if((r=put_value(w,&c->after,e->value.type,e->value.data,e->value.bytes,NULL))) return r; }
    else slot_key(&c->after,NULL);
    return unowned_parents(io,w,&o);
}
/* The package's own claims never cover an object an unowned change left. */
static void unclaim(struct work *w)
{
    for(unsigned i=0;i<w->owned_count;) {
        struct ndp_reg_change *own=w->owned[i],*c=lookup(w->changes,w->count,&own->object);
        if(c && !slot_equal(w,&c->after,&own->after)) relinquish(w,own);
        else i++;
    }
}
/* Serialize records with their data in canonical pool order. */
static uint32_t pool_size(struct ndp_reg_change *const *list,unsigned count)
{
    size_t n=0;
    for(unsigned i=0;i<count;i++) n+=ndp_pad4(list[i]->before.bytes)+ndp_pad4(list[i]->after.bytes);
    return n>NDP_REG_RECORD_MAX?UINT32_MAX:(uint32_t)n;
}
static void put_records(const struct work *w,struct ndp_reg_change *const *list,unsigned count,struct ndp_reg_change *out,uint8_t *pool)
{
    uint32_t at=0;
    for(unsigned i=0;i<count;i++) {
        out[i]=*list[i];
        for(unsigned k=0;k<2;k++) {
            struct ndp_reg_slot *s=k?&out[i].after:&out[i].before;
            if(s->bytes) memcpy(pool+at,w->pool+s->offset,s->bytes);
            s->offset=at;at+=ndp_pad4(s->bytes);
        }
    }
}
static int finish(const struct work *w,struct ndp_reg_plan **out)
{
    uint32_t pool=pool_size(w->changes,w->count),owned_pool=pool_size(w->owned,w->owned_count);
    if(pool==UINT32_MAX || owned_pool==UINT32_MAX) return -E2BIG;
    size_t ledger=NDP_REG_LEDGER_EMPTY+(size_t)w->owned_count*sizeof(struct ndp_reg_change)+owned_pool;
    size_t total=sizeof(struct ndp_reg_plan)+(size_t)w->count*sizeof(struct ndp_reg_change)+pool+ledger+32u;
    if(ledger>NDP_REG_RECORD_MAX || total>NDP_REG_RECORD_MAX) return -E2BIG;
    struct ndp_reg_plan *p=calloc(1,total);if(!p) return -ENOMEM;
    p->version=NDP_REG_VERSION;p->size=(uint32_t)total;p->count=w->count;p->pool=pool;
    p->ledger=(uint32_t)(sizeof(*p)+(size_t)w->count*sizeof(struct ndp_reg_change)+pool);
    struct ndp_reg_change *changes=(struct ndp_reg_change *)(p+1);
    put_records(w,w->changes,w->count,changes,(uint8_t *)(changes+w->count));
    struct ndp_reg_ledger *l=(struct ndp_reg_ledger *)((uint8_t *)p+p->ledger);
    l->version=NDP_REG_VERSION;l->size=(uint32_t)ledger;l->count=w->owned_count;l->uid=w->uid;memcpy(l->owner,w->owner,32);
    l->pool=owned_pool;
    struct ndp_reg_change *records=(struct ndp_reg_change *)(l+1);
    put_records(w,w->owned,w->owned_count,records,(uint8_t *)(records+w->owned_count));
    record_seal(l,l->size,(uint8_t *)l+l->size-32);record_seal(p,p->size,(uint8_t *)p+p->size-32);
    *out=p;return 0;
}
int ndp_reg_class_installed(const struct ndp_reg_io *io,const struct ndp_manifest *m,int *installed)
{
    if(!io || !io->read || !m || !installed) return -EINVAL;
    *installed=1;
    if(!m->class_guid[0]) return 0;
    struct ndp_reg_object o={NDP_HKLM,0,NDP_OBJECT_KEY,{0},{0}};
    if(snprintf(o.key,sizeof(o.key),"System\\CurrentControlSet\\Control\\Class\\%s",m->class_guid)>=(int)sizeof(o.key) ||
       !ndp_reg_object_valid(&o)) return -EINVAL;
    uint8_t *buffer=malloc(NDP_VALUE_MAX);struct ndp_reg_state state;
    if(!buffer) return -ENOMEM;
    int e=io->read(io->ctx,&o,&state,buffer);
    free(buffer);
    if(e) return e;
    *installed=state.present?1:0;return 0;
}
int ndp_reg_prepare(const struct ndp_reg_io *io,uint32_t uid,const uint8_t owner[32],
                    const struct ndp_reg_ledger *old,const struct ndp_effect_view *effects,unsigned count,struct ndp_reg_plan **p)
{ return ndp_reg_prepare_unowned(io,uid,owner,old,effects,count,NULL,0,p); }
int ndp_reg_prepare_unowned(const struct ndp_reg_io *io,uint32_t uid,const uint8_t owner[32],
                            const struct ndp_reg_ledger *old,const struct ndp_effect_view *effects,unsigned count,
                            const struct ndp_effect_view *unowned,unsigned unowned_count,struct ndp_reg_plan **p)
{
    if(!p) return -EINVAL;
    *p=NULL;
    if(!io || !io->read || !owner || zero(owner,32) || (count && !effects) || (unowned_count && !unowned) ||
       (old && !ndp_reg_ledger_valid(old))) return -EINVAL;
    struct work w;memset(&w,0,sizeof(w));w.uid=uid;memcpy(w.owner,owner,32);
    int error=-ENOMEM;
    w.buffer=malloc(NDP_VALUE_MAX);w.scratch=malloc(NDP_VALUE_MAX);
    if(!w.buffer || !w.scratch) goto failed;
    if(old) for(unsigned i=0;i<old->count;i++) {
        const struct ndp_reg_change *previous=&ndp_reg_ledger_records(old)[i];struct ndp_reg_change *c;
        if((error=snapshot(io,&w,&previous->object,&c))) goto failed;
        struct ndp_reg_state now=view(&w,&c->after),was=ndp_reg_slot_state(&previous->after,ndp_reg_ledger_pool(old));
        if(ndp_reg_state_equal(&now,&was)) {
            struct ndp_reg_state had=ndp_reg_slot_state(&previous->before,ndp_reg_ledger_pool(old));
            if((error=store(&w,&c->after,&had))) goto failed;
        }
    }
    for(unsigned i=0;i<count;i++) {
        /* Round 27: a class installation's change is never the package's own. */
        if(!ndp_effect_view_valid(&effects[i],NDP_VERSION) || (effects[i].flags&NDP_REG_CLASS_INSTALL) ||
           (effects[i].root==NDP_HKCU && !uid)) { error=-EINVAL;goto failed; }
        if((error=apply_effect(io,&w,old,&effects[i]))) goto failed;
    }
    if((error=parents(io,&w))) goto failed;
    for(unsigned i=0;i<unowned_count;i++) {
        if(!ndp_effect_view_valid(&unowned[i],NDP_VERSION) || (unowned[i].root==NDP_HKCU && !uid)) { error=-EINVAL;goto failed; }
        if((error=apply_unowned(io,&w,&unowned[i]))) goto failed;
    }
    if(unowned_count) unclaim(&w);
    if((error=retain_shared_keys(io,&w))) goto failed;
    sort_changes(&w);
    error=finish(&w,p);
failed:
    work_free(&w);return error;
}
int ndp_reg_replay(const struct ndp_reg_io *io,const struct ndp_reg_plan *p,int forward)
{
    if(!io || !io->read || !io->compare_exchange || (forward!=0 && forward!=1) || !ndp_reg_plan_valid(p)) return -EINVAL;
    uint8_t *buffer=malloc(NDP_VALUE_MAX);if(!buffer) return -ENOMEM;
    const struct ndp_reg_change *changes=ndp_reg_plan_changes(p);const uint8_t *pool=ndp_reg_plan_pool(p);
    int e=0;
    for(unsigned pass=0;!e && pass<2;pass++) for(unsigned i=0;!e && i<p->count;i++) {
        const struct ndp_reg_change *c=&changes[forward?i:p->count-1-i];
        struct ndp_reg_state before=ndp_reg_slot_state(&c->before,pool),after=ndp_reg_slot_state(&c->after,pool);
        const struct ndp_reg_state *from=forward?&before:&after,*to=forward?&after:&before;
        struct ndp_reg_state live;memset(&live,0,sizeof(live));
        if((e=io->read(io->ctx,&c->object,&live,buffer))) break;
        if(!ndp_reg_state_valid(&c->object,&live)) { e=-EINVAL;break; }
        if(ndp_reg_state_equal(&live,to)) continue;
        if(!ndp_reg_state_equal(&live,from)) { if(!forward) continue;e=-ESTALE;break; }
        if(pass && (e=io->compare_exchange(io->ctx,&c->object,from,to))) {
            /* A foreign child may have appeared since BEGIN. Undo may drop
             * our parent claim, but must never recursively remove the child. */
            if(!forward && e==-ENOTEMPTY && c->object.kind==NDP_OBJECT_KEY && !to->present) {
                struct ndp_reg_state shared;memset(&shared,0,sizeof(shared));shared.present=1;
                e=io->compare_exchange(io->ctx,&c->object,from,&shared);
            }
        }
    }
    free(buffer);return e;
}
struct ndp_reg_plan *ndp_reg_plan_clone(const struct ndp_reg_plan *p)
{
    if(!ndp_reg_plan_valid(p)) return NULL;
    struct ndp_reg_plan *copy=malloc(p->size);if(copy) memcpy(copy,p,p->size);return copy;
}
struct ndp_reg_ledger *ndp_reg_ledger_clone(const struct ndp_reg_ledger *l)
{
    if(!ndp_reg_ledger_valid(l)) return NULL;
    struct ndp_reg_ledger *copy=malloc(l->size);if(copy) memcpy(copy,l,l->size);return copy;
}
#endif
