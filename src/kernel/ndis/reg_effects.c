/* SPDX-License-Identifier: GPL-2.0-only */
#include "reg_effects.h"
#include "../../../sdk/private/registry_names.h"
#include <ciuki/sha256.h>
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>
#include <errno.h>
#else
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
/* fx-ndis round 14: on an effect view of any manifest version. */
static int identity_view(const struct ndp_effect_view *e,uint32_t uid,struct ndp_reg_object *o)
{
    memset(o,0,sizeof(*o));o->root=e->root==NDP_HKCR?NDP_HKLM:e->root;
    o->uid=e->root==NDP_HKCU?uid:0;o->kind=e->operation==NDP_REG_KEY?NDP_OBJECT_KEY:NDP_OBJECT_VALUE;
    const char *stem=e->root==NDP_HKCR?(e->value.key[0]?"Software\\Classes\\":"Software\\Classes"):"";
    size_t n=strlen(stem),len=strlen(e->value.key);
    if(n+len>=sizeof(o->key)) return -ENAMETOOLONG;
    memcpy(o->key,stem,n);memcpy(o->key+n,e->value.key,len+1);memcpy(o->name,e->value.name,sizeof(o->name));return 0;
}
int ndp_reg_identity(const struct ndp_reg_effect *e,uint32_t uid,struct ndp_reg_object *o)
{
    if(!o || !ndp_effect_valid(e) || (e->root==NDP_HKCU && !uid)) return -EINVAL;
    struct ndp_effect_view v={e->root,e->operation,e->flags,e->line,e->inf,e->section,
                              {e->value.key,e->value.name,e->value.type,e->value.bytes,e->value.data}};
    return identity_view(&v,uid,o);
}
int ndp_reg_state_valid(const struct ndp_reg_object *o,const struct ndp_reg_state *s)
{
    if(!o || !s || s->present>1 || s->bytes>NDP_DATA) return 0;
    /* Machine/account root keys are permanent shared infrastructure. Never
     * accept a sealed plan that creates, erases or claims one. */
    if(o->kind==NDP_OBJECT_KEY && !o->key[0] && (!s->present || !zero(s->owner,32))) return 0;
    if(!s->present) return zero(s,sizeof(*s));
    if(o->kind==NDP_OBJECT_KEY) return !s->type && !s->bytes && zero(s->data,sizeof(s->data));
    return ndp_data_valid(s->type,s->data,s->bytes);
}
int ndp_reg_state_equal(const struct ndp_reg_state *a,const struct ndp_reg_state *b)
{
    return a->present==b->present && a->type==b->type && a->bytes==b->bytes &&
           !memcmp(a->data,b->data,a->bytes) && !memcmp(a->owner,b->owner,32);
}
static void ledger_seal(struct ndp_reg_ledger *l)
{ sha256(l,offsetof(struct ndp_reg_ledger,seal),l->seal); }
int ndp_reg_ledger_valid(const struct ndp_reg_ledger *l)
{
    if(!l || l->version!=2 || l->size!=sizeof(*l) || l->count>NDP_REG_RECORDS || zero(l->owner,32)) return 0;
    for(unsigned i=0;i<l->count;i++) {
        const struct ndp_reg_change *c=&l->records[i];
        if(!ndp_reg_object_valid(&c->object) || (c->object.root==NDP_HKCU && c->object.uid!=l->uid) ||
           !ndp_reg_state_valid(&c->object,&c->before) || !ndp_reg_state_valid(&c->object,&c->after) ||
           !c->after.present || memcmp(c->after.owner,l->owner,32)) return 0;
        for(unsigned j=0;j<i;j++) if(ndp_reg_object_equal(&l->records[j].object,&c->object)) return 0;
    }
    uint8_t hash[32];sha256(l,offsetof(struct ndp_reg_ledger,seal),hash);return !memcmp(hash,l->seal,32);
}
int ndp_reg_plan_valid(const struct ndp_reg_plan *p)
{
    if(!p || p->version!=2 || p->size!=sizeof(*p) || p->count>NDP_REG_RECORDS || !ndp_reg_ledger_valid(&p->owned)) return 0;
    for(unsigned i=0;i<p->count;i++) {
        const struct ndp_reg_change *c=&p->changes[i];
        if(!ndp_reg_object_valid(&c->object) || !ndp_reg_state_valid(&c->object,&c->before) || !ndp_reg_state_valid(&c->object,&c->after)) return 0;
        for(unsigned j=0;j<i;j++) if(ndp_reg_object_equal(&p->changes[j].object,&c->object)) return 0;
    }
    uint8_t hash[32];sha256(p,offsetof(struct ndp_reg_plan,seal),hash);return !memcmp(hash,p->seal,32);
}
int ndp_reg_bind(struct ndp_manifest *m,const struct ndp_reg_ledger *l)
{
    if(!m || m->version<2 || !ndp_manifest_valid(m) || !ndp_reg_ledger_valid(l)) return -EINVAL;
    for(unsigned i=0;i<l->count;i++) {
        int declared=0;
        for(unsigned j=0;j<m->effect_count;j++) {
            struct ndp_effect_view ev;const struct ndp_effect_view *e=&ev;struct ndp_reg_object o;
            if(!ndp_effect_at(m,j,&ev)) return -EINVAL;
            if((e->operation==NDP_REG_SET || e->operation==NDP_REG_KEY || e->operation==NDP_REG_BITS) &&
               ndp_effect_view_valid(e,m->version) && (e->root!=NDP_HKCU || l->uid) && !identity_view(e,l->uid,&o)) {
                const struct ndp_reg_object *claim=&l->records[i].object;
                if(ndp_reg_object_equal(&o,claim)) declared=1;
                /* Missing parents are effects of creating the declared key or
                 * value, not authority to claim an unrelated sibling. */
                if(claim->kind==NDP_OBJECT_KEY && claim->root==o.root && claim->uid==o.uid &&
                   ciuki_reg_compare(o.key,1,claim->key,1,1)) declared=1;
            }
        }
        if(!declared) return -EINVAL;
    }
    sha256(l,sizeof(*l),m->ownership_hash);ndp_seal(m);return 0;   /* m: the whole record (v8 tail included) */
}
static void ledger_init(struct ndp_reg_ledger *l,uint32_t uid,const uint8_t owner[32])
{ memset(l,0,sizeof(*l));l->version=2;l->size=sizeof(*l);l->uid=uid;memcpy(l->owner,owner,32); }
int ndp_reg_migrate_v1(const struct ndp_manifest *m,uint32_t uid,const uint8_t owner[32],struct ndp_reg_ledger *l)
{
    if(!m || !l || !owner || zero(owner,32) || m->version!=1 || !ndp_manifest_valid(m)) return -EINVAL;
    ledger_init(l,uid,owner);ledger_seal(l);return 0;
}
static struct ndp_reg_change *lookup(struct ndp_reg_change *changes,unsigned count,const struct ndp_reg_object *o)
{ for(unsigned i=0;i<count;i++) if(ndp_reg_object_equal(&changes[i].object,o)) return &changes[i];return 0; }
static int snapshot(const struct ndp_reg_io *io,struct ndp_reg_plan *p,const struct ndp_reg_object *o,struct ndp_reg_change **out)
{
    struct ndp_reg_change *c=lookup(p->changes,p->count,o);
    if(!c) {
        if(p->count==NDP_REG_RECORDS) return -E2BIG;
        c=&p->changes[p->count];memset(c,0,sizeof(*c));c->object=*o;
        int e=io->read(io->ctx,o,&c->before);if(e) return e;
        if(!ndp_reg_state_valid(o,&c->before)) return -EINVAL;
        c->after=c->before;p->count++;
    }
    *out=c;return 0;
}
static void relinquish(struct ndp_reg_ledger *l,struct ndp_reg_change *c)
{
    unsigned i=(unsigned)(c-l->records);l->count--;
    if(i<l->count) memmove(c,c+1,(l->count-i)*sizeof(*c));
    memset(&l->records[l->count],0,sizeof(*c));
}
static int erase(struct ndp_reg_plan *p,struct ndp_reg_change *c)
{
    struct ndp_reg_change *owned=lookup(p->owned.records,p->owned.count,&c->object);
    /* A declaration cannot delete a system/other-package value. If this
     * package replaced a system value earlier in this plan, restore it. */
    if(owned && ndp_reg_state_equal(&c->after,&owned->after)) { c->after=owned->before;relinquish(&p->owned,owned); }
    return 0;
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
static int parents(const struct ndp_reg_io *io,struct ndp_reg_plan *p)
{
    unsigned leaves=p->count;
    for(unsigned i=0;i<leaves;i++) {
        const struct ndp_reg_change *leaf=&p->changes[i];
        if(!leaf->after.present || memcmp(leaf->after.owner,p->owned.owner,32)) continue;
        struct ndp_reg_object o=leaf->object;o.kind=NDP_OBJECT_KEY;memset(o.name,0,sizeof(o.name));
        size_t length=strlen(o.key);
        if(!length) continue; /* values at an already existing root */
        for(size_t at=0;at<=length;at++) if(o.key[at]=='\\' || !o.key[at]) {
            if(at==length && leaf->object.kind==NDP_OBJECT_KEY) break;
            char save=o.key[at];o.key[at]=0;
            struct ndp_reg_change *c;int r=snapshot(io,p,&o,&c);if(r) return r;
            if(!c->after.present) {
                if(p->owned.count==NDP_REG_RECORDS) return -E2BIG;
                struct ndp_reg_change *own=&p->owned.records[p->owned.count++];
                memset(own,0,sizeof(*own));own->object=o;own->before=c->after;
                memset(&c->after,0,sizeof(c->after));c->after.present=1;
                memcpy(c->after.owner,p->owned.owner,32);own->after=c->after;
            }
            o.key[at]=save;
        }
    }
    return 0;
}
/* Do not remove an implicit/explicit key while a foreign child/value remains.
 * Examine deepest keys first so retaining a child also retains its ancestors.
 * Such a leftover key becomes shared; it is no longer a package claim. */
static int retain_shared_keys(const struct ndp_reg_io *io,struct ndp_reg_plan *p)
{
    for(unsigned d=128;d;d--) for(unsigned i=0;i<p->count;i++) {
        struct ndp_reg_change *c=&p->changes[i];
        if(c->object.kind!=NDP_OBJECT_KEY || c->after.present || !c->before.present || depth(&c->object)!=d) continue;
        int keep=0;
        for(unsigned j=0;j<p->count;j++) if(j!=i && p->changes[j].after.present && below(&p->changes[j].object,&c->object)) keep=1;
        if(!io->enumerate) return -EOPNOTSUPP;
        for(unsigned at=0;;at++) {
            struct ndp_reg_object o={0};int found=io->enumerate(io->ctx,&c->object,at,&o);
            if(found<0) return found;
            if(!found) break;
            if(at==NDP_REG_RECORDS) return -E2BIG;
            if(found!=1 || !ndp_reg_object_valid(&o) || !below(&o,&c->object)) return -EINVAL;
            if(ndp_reg_object_equal(&o,&c->object)) continue;
            struct ndp_reg_change *child=lookup(p->changes,p->count,&o);
            if(!child || child->after.present) keep=1;
        }
        if(keep) { memset(&c->after,0,sizeof(c->after));c->after.present=1; }
    }
    return 0;
}
static unsigned order(const struct ndp_reg_change *c)
{
    if(c->object.kind!=NDP_OBJECT_KEY) return 256;
    return c->after.present ? depth(&c->object) : 512-depth(&c->object);
}
static void sort_changes(struct ndp_reg_plan *p)
{
    for(unsigned i=1;i<p->count;i++) {
        struct ndp_reg_change c=p->changes[i];unsigned j=i;
        while(j && order(&p->changes[j-1])>order(&c)) { p->changes[j]=p->changes[j-1];j--; }
        p->changes[j]=c;
    }
}
static int append_multi(const struct ndp_reg_state *before,const struct ndp_parameter *value,
                        uint8_t out[NDP_DATA],uint32_t *bytes)
{
    static const uint8_t empty[2]={0,0};
    if(before->present && before->type!=NDP_MULTI_STRING) return -EOPNOTSUPP;
    return ndp_multi_append(before->present?before->data:empty,before->present?before->bytes:2,
                            value->data,value->bytes,out,bytes)?0:-E2BIG;
}
static int apply_effect(const struct ndp_reg_io *io,struct ndp_reg_plan *p,const struct ndp_reg_ledger *old,const struct ndp_reg_effect *e)
{
    struct ndp_reg_object o;int identity=ndp_reg_identity(e,p->owned.uid,&o);if(identity) return identity;
    if(e->operation==NDP_REG_TREE) {
        /* Start with already staged objects (not yet in the live hive). */
        for(unsigned i=0;i<p->count;i++) if(below(&p->changes[i].object,&o)) erase(p,&p->changes[i]);
        /* A machine/account root is permanent. All deletable claims are
         * already in this bounded plan (old claims were retired above).
         * Walking the whole system would read foreign data for which this
         * declaration has no deletion authority, including opaque metadata. */
        if(!o.key[0]) return 0;
        if(!io->enumerate) return -EOPNOTSUPP;
        for(unsigned i=0;i<=NDP_REG_RECORDS;i++) {
            struct ndp_reg_object child={0};int found=io->enumerate(io->ctx,&o,i,&child);
            if(found<0) return found;
            if(!found) return 0;
            if(found!=1 || !ndp_reg_object_valid(&child) || !below(&child,&o)) return -EINVAL;
            struct ndp_reg_change *c;int r=snapshot(io,p,&child,&c);if(r) return r;erase(p,c);
        }
        return -E2BIG;
    }
    struct ndp_reg_change *c;int r=snapshot(io,p,&o,&c);if(r) return r;
    if(e->operation==NDP_REG_DELETE) return erase(p,c);
    struct ndp_reg_change *owned=lookup(p->owned.records,p->owned.count,&o);
    if(e->operation==NDP_REG_REMOVE_STRING) {
        /* Deletion has no authority over system or competing package values.
         * Old-package claims are already undone before new declarations. */
        if(!owned || !ndp_reg_state_equal(&c->after,&owned->after)) return 0;
        if(c->after.type!=NDP_MULTI_STRING) return 0;
        uint8_t result[NDP_DATA];uint32_t bytes;
        if(!ndp_multi_remove(c->after.data,c->after.bytes,(const char *)e->value.data,result,&bytes)) return -EINVAL;
        memcpy(c->after.data,result,sizeof(result));c->after.bytes=bytes;owned->after=c->after;return 0;
    }
    const struct ndp_reg_change *previous=0;
    if(old) for(unsigned i=0;i<old->count;i++) if(ndp_reg_object_equal(&old->records[i].object,&o)) previous=&old->records[i];
    int retired=previous && !owned && ndp_reg_state_equal(&c->before,&previous->after) && ndp_reg_state_equal(&c->after,&previous->before);
    if(e->operation==NDP_REG_BITS) {
        /* Existing bytes only. All changes stay in the detached plan until
         * the outer journal and live participant publish them. */
        const struct ndp_reg_state *source=retired?&c->before:&c->after;
        if(!source->present) return 0;
        if(source->type!=NDP_BINARY) return -EOPNOTSUPP;
        unsigned index=e->value.data[1];
        if(index>=source->bytes) return -ERANGE;
        if(!retired && !zero(source->owner,32) && memcmp(source->owner,p->owned.owner,32)) return -EBUSY;
        uint8_t before=source->data[index],mask=e->value.data[0];
        uint8_t after=e->flags&NDP_REG_SETBITS?(uint8_t)(before|mask):(uint8_t)(before&~mask);
        if(after==before && !retired) return 0; /* an unchanged system value stays unowned */
        if(!owned) {
            if(p->owned.count==NDP_REG_RECORDS) return -E2BIG;
            owned=&p->owned.records[p->owned.count++];memset(owned,0,sizeof(*owned));
            owned->object=o;owned->before=c->after;
        }
        if(retired) c->after=c->before; /* preserve the installed bytes during owner transfer */
        c->after.data[index]=after;memcpy(c->after.owner,p->owned.owner,32);owned->after=c->after;return 0;
    }
    int present=retired?c->before.present:c->after.present;
    /* KEYONLY opens an existing key without changing its owner. Packages
     * routinely share parents; only a key we actually create is our claim. */
    if(e->operation==NDP_REG_KEY && c->after.present) return 0;
    if((e->flags&NDP_REG_NOCLOBBER) && present && !retired) return 0;
    if((e->flags&NDP_REG_OVERWRITE) && !present) return 0;
    if(c->after.present && !zero(c->after.owner,32) && memcmp(c->after.owner,p->owned.owner,32)) return -EBUSY;
    uint8_t combined[NDP_DATA];uint32_t combined_bytes=0;
    if((e->flags&NDP_REG_APPEND) && !(retired && (e->flags&NDP_REG_NOCLOBBER))) {
        if(!e->value.data[0]) return 0;
        int result=append_multi(&c->after,&e->value,combined,&combined_bytes);if(result) return result;
    }
    if(!owned) {
        if(p->owned.count==NDP_REG_RECORDS) return -E2BIG;
        owned=&p->owned.records[p->owned.count++];memset(owned,0,sizeof(*owned));
        owned->object=o;owned->before=c->after;
    }
    if(retired && (e->flags&NDP_REG_NOCLOBBER)) c->after=c->before;
    else { memset(&c->after,0,sizeof(c->after));c->after.present=1;
    if(e->operation==NDP_REG_SET) {
        c->after.type=e->value.type;c->after.bytes=combined_bytes?combined_bytes:e->value.bytes;
        memcpy(c->after.data,combined_bytes?combined:e->value.data,c->after.bytes);
    } }
    memcpy(c->after.owner,p->owned.owner,32);owned->after=c->after;return 0;
}
/* fx-ndis round 14 (lead decision 5): a change a removal-time co-installer
 * made (DIF_REMOVE), applied as Windows keeps it: after the package's own
 * values are undone, never claimed (no ledger record, no owner), whoever
 * owned the object before. A created value or key gets its missing parent
 * keys, unowned too; TREE removes the key and every object below it. */
static int unowned_parents(const struct ndp_reg_io *io,struct ndp_reg_plan *p,const struct ndp_reg_object *leaf)
{
    struct ndp_reg_object o=*leaf;o.kind=NDP_OBJECT_KEY;memset(o.name,0,sizeof(o.name));
    size_t length=strlen(o.key);
    for(size_t at=1;at<=length;at++) if(o.key[at]=='\\' || !o.key[at]) {
        if(at==length && leaf->kind==NDP_OBJECT_KEY) break;
        char save=o.key[at];o.key[at]=0;
        struct ndp_reg_change *c;int r=snapshot(io,p,&o,&c);if(r) return r;
        if(!c->after.present) { memset(&c->after,0,sizeof(c->after));c->after.present=1; }
        o.key[at]=save;
    }
    return 0;
}
static int apply_unowned(const struct ndp_reg_io *io,struct ndp_reg_plan *p,const struct ndp_reg_effect *e)
{
    struct ndp_reg_object o;int r=ndp_reg_identity(e,p->owned.uid,&o);if(r) return r;
    struct ndp_reg_change *c;
    if(e->operation==NDP_REG_TREE) {
        if(!o.key[0]) return -EPERM;   /* a machine/account root is permanent */
        if(!io->enumerate) return -EOPNOTSUPP;
        for(unsigned i=0;i<=NDP_REG_RECORDS;i++) {
            struct ndp_reg_object child={0};int found=io->enumerate(io->ctx,&o,i,&child);
            if(found<0) return found;
            if(!found) break;
            if(i==NDP_REG_RECORDS) return -E2BIG;
            if(found!=1 || !ndp_reg_object_valid(&child) || !below(&child,&o)) return -EINVAL;
            if((r=snapshot(io,p,&child,&c))) return r;
            memset(&c->after,0,sizeof(c->after));
        }
        for(unsigned i=0;i<p->count;i++) if(below(&p->changes[i].object,&o)) memset(&p->changes[i].after,0,sizeof(p->changes[i].after));
        return 0;
    }
    if(e->operation!=NDP_REG_SET && e->operation!=NDP_REG_DELETE && e->operation!=NDP_REG_KEY) return -EINVAL;
    if((r=snapshot(io,p,&o,&c))) return r;
    if(e->operation==NDP_REG_DELETE) { memset(&c->after,0,sizeof(c->after));return 0; }
    if(e->operation==NDP_REG_KEY && c->after.present) return 0;
    memset(&c->after,0,sizeof(c->after));c->after.present=1;
    if(e->operation==NDP_REG_SET) { c->after.type=e->value.type;c->after.bytes=e->value.bytes;memcpy(c->after.data,e->value.data,e->value.bytes); }
    return unowned_parents(io,p,&o);
}
/* The package's own claims never cover an object an unowned change left. */
static void unclaim(struct ndp_reg_plan *p)
{
    for(unsigned i=0;i<p->owned.count;) {
        struct ndp_reg_change *own=&p->owned.records[i],*c=lookup(p->changes,p->count,&own->object);
        if(c && !ndp_reg_state_equal(&c->after,&own->after)) relinquish(&p->owned,own);
        else i++;
    }
}
int ndp_reg_prepare(const struct ndp_reg_io *io,uint32_t uid,const uint8_t owner[32],
                    const struct ndp_reg_ledger *old,const struct ndp_reg_effect *effects,unsigned count,struct ndp_reg_plan *p)
{ return ndp_reg_prepare_unowned(io,uid,owner,old,effects,count,NULL,0,p); }
int ndp_reg_prepare_unowned(const struct ndp_reg_io *io,uint32_t uid,const uint8_t owner[32],
                            const struct ndp_reg_ledger *old,const struct ndp_reg_effect *effects,unsigned count,
                            const struct ndp_reg_effect *unowned,unsigned unowned_count,struct ndp_reg_plan *p)
{
    if(!p) return -EINVAL;
    memset(p,0,sizeof(*p));int error=-EINVAL;
    if(!io || !io->read || !owner || zero(owner,32) || count>NDP_EFFECTS || (count && !effects) ||
       unowned_count>NDP_EFFECTS || (unowned_count && !unowned) ||
       (old && !ndp_reg_ledger_valid(old))) return error;
    p->version=2;p->size=sizeof(*p);ledger_init(&p->owned,uid,owner);
    if(old) for(unsigned i=0;i<old->count;i++) {
        const struct ndp_reg_change *previous=&old->records[i];struct ndp_reg_change *c;
        if((error=snapshot(io,p,&previous->object,&c))) goto failed;
        if(ndp_reg_state_equal(&c->after,&previous->after)) c->after=previous->before;
    }
    for(unsigned i=0;i<count;i++) {
        if(!ndp_effect_valid(&effects[i]) || (effects[i].root==NDP_HKCU && !uid)) { error=-EINVAL;goto failed; }
        if((error=apply_effect(io,p,old,&effects[i]))) goto failed;
    }
    if((error=parents(io,p))) goto failed;
    for(unsigned i=0;i<unowned_count;i++) {
        if(!ndp_effect_valid(&unowned[i]) || (unowned[i].root==NDP_HKCU && !uid)) { error=-EINVAL;goto failed; }
        if((error=apply_unowned(io,p,&unowned[i]))) goto failed;
    }
    if(unowned_count) unclaim(p);
    if((error=retain_shared_keys(io,p))) goto failed;
    sort_changes(p);
    ledger_seal(&p->owned);sha256(p,offsetof(struct ndp_reg_plan,seal),p->seal);return 0;
failed:
    memset(p,0,sizeof(*p));return error;
}
int ndp_reg_replay(const struct ndp_reg_io *io,const struct ndp_reg_plan *p,int forward)
{
    if(!io || !io->read || !io->compare_exchange || (forward!=0 && forward!=1) || !ndp_reg_plan_valid(p)) return -EINVAL;
    for(unsigned pass=0;pass<2;pass++) for(unsigned i=0;i<p->count;i++) {
        const struct ndp_reg_change *c=&p->changes[forward?i:p->count-1-i];
        const struct ndp_reg_state *from=forward?&c->before:&c->after,*to=forward?&c->after:&c->before;
        struct ndp_reg_state live={0};int e=io->read(io->ctx,&c->object,&live);if(e) return e;
        if(!ndp_reg_state_valid(&c->object,&live)) return -EINVAL;
        if(ndp_reg_state_equal(&live,to)) continue;
        if(!ndp_reg_state_equal(&live,from)) { if(!forward) continue;return -ESTALE; }
        if(pass && (e=io->compare_exchange(io->ctx,&c->object,from,to))) {
            /* A foreign child may have appeared since BEGIN. Undo may drop
             * our parent claim, but must never recursively remove the child. */
            if(!forward && e==-ENOTEMPTY && c->object.kind==NDP_OBJECT_KEY && !to->present) {
                struct ndp_reg_state shared={.present=1};
                e=io->compare_exchange(io->ctx,&c->object,from,&shared);
            }
            if(e) return e;
        }
    }
    return 0;
}
