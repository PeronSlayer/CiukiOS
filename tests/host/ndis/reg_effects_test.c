/* Synthetic broker state; no hive/driver payloads. SPDX-License-Identifier: GPL-2.0-only */
#include "src/kernel/ndis/reg_effects.h"
#include "ndp_views.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* fx-ndis round 15: the mock keeps each state's bytes inline (hive copies
 * stay self-contained); MOCK_DATA covers the large-value cases. */
#define MOCK_DATA 4352u
struct mstate { uint32_t present,type,bytes;uint8_t owner[32];uint8_t data[MOCK_DATA]; };
struct slot { struct ndp_reg_object object;struct mstate state; };
#define MOCK_SLOTS 320u
struct hive { struct slot slots[MOCK_SLOTS];unsigned count,writes;int cut,read_error,escape,repeat; };
static int eq(const char *a,const char *b)
{ while(*a && *b) { unsigned x=(unsigned char)*a,y=(unsigned char)*b;if(x>='A' && x<='Z') x+=32;if(y>='A' && y<='Z') y+=32;if(x!=y) return 0;a++;b++; }return !*a && !*b; }
static int same(const struct ndp_reg_object *a,const struct ndp_reg_object *b)
{ return a->root==b->root && a->uid==b->uid && a->kind==b->kind && eq(a->key,b->key) && eq(a->name,b->name); }
static struct slot *slot(struct hive *h,const struct ndp_reg_object *o)
{
    for(unsigned i=0;i<h->count;i++) if(same(&h->slots[i].object,o)) return &h->slots[i];
    assert(h->count<MOCK_SLOTS);struct slot *s=&h->slots[h->count++];s->object=*o;return s;
}
static int read_state(void *ctx,const struct ndp_reg_object *o,struct ndp_reg_state *out,uint8_t *buffer)
{
    struct hive *h=ctx;if(h->read_error) return -EIO;
    memset(out,0,sizeof(*out));out->data=buffer;
    for(unsigned i=0;i<h->count;i++) if(same(&h->slots[i].object,o)) {
        const struct mstate *m=&h->slots[i].state;
        out->present=m->present;out->type=m->type;out->bytes=m->bytes;memcpy(out->owner,m->owner,32);
        memcpy(buffer,m->data,m->bytes);return 0;
    }
    return 0;
}
static int exchange(void *ctx,const struct ndp_reg_object *o,const struct ndp_reg_state *before,const struct ndp_reg_state *after)
{
    struct hive *h=ctx;struct slot *s=slot(h,o);struct mstate *m=&s->state;
    if(m->present!=before->present || m->type!=before->type || m->bytes!=before->bytes || memcmp(m->owner,before->owner,32) ||
       (m->bytes && memcmp(m->data,before->data,m->bytes))) return -ESTALE;
    if(h->cut>=0 && (int)h->writes==h->cut) return -EIO;
    assert(after->bytes<=MOCK_DATA);
    memset(m,0,sizeof(*m));m->present=after->present;m->type=after->type;m->bytes=after->bytes;memcpy(m->owner,after->owner,32);
    if(after->bytes) memcpy(m->data,after->data,after->bytes);
    h->writes++;return 0;
}
static uint8_t scratch[NDP_VALUE_MAX];
#define READ(h,o,st) read_state((h),(o),(st),scratch)
/* The v3 API with the v1-v7 effect records this test authors: *p is
 * replaced by the new plan (NULL on refusal); old may point into it. */
#define OWNED(p) ndp_reg_plan_ledger(p)
static int prepare_unowned(const struct ndp_reg_io *io,uint32_t uid,const uint8_t who[32],const struct ndp_reg_ledger *old,
                           const struct ndp_reg_effect *e,unsigned n,const struct ndp_reg_effect *u,unsigned un,struct ndp_reg_plan **p)
{
    struct ndp_effect_view *v=calloc(n+un+1,sizeof(*v));assert(v);
    for(unsigned i=0;i<n;i++) v[i]=ndp_reg_effect_view(&e[i]);
    for(unsigned i=0;i<un;i++) v[n+i]=ndp_reg_effect_view(&u[i]);
    struct ndp_reg_plan *fresh=NULL;int r=ndp_reg_prepare_unowned(io,uid,who,old,v,n,v+n,un,&fresh);
    assert(r?!fresh:ndp_reg_plan_valid(fresh));
    free(v);free(*p);*p=fresh;return r;
}
static int prepare(const struct ndp_reg_io *io,uint32_t uid,const uint8_t who[32],const struct ndp_reg_ledger *old,
                   const struct ndp_reg_effect *e,unsigned n,struct ndp_reg_plan **p)
{
    /* old may be the ledger inside *p: keep a copy while *p is replaced. */
    struct ndp_reg_ledger *copy=old?ndp_reg_ledger_clone(old):NULL;assert(!old || copy);
    int r=prepare_unowned(io,uid,who,copy,e,n,NULL,0,p);free(copy);return r;
}
static void reseal(struct ndp_reg_plan *p) { sha256(p,p->size-32,(uint8_t *)p+p->size-32); }
static int enumerate(void *ctx,const struct ndp_reg_object *root,unsigned at,struct ndp_reg_object *out)
{
    struct hive *h=ctx;
    if(h->escape) { *out=*root;strcpy(out->key,"Software\\Other");return 1; }
    if(h->repeat) { *out=*root;strcpy(out->name,"repeat");return 1; }
    unsigned n=0;size_t len=strlen(root->key);
    for(unsigned i=0;i<h->count;i++) {
        const struct slot *s=&h->slots[i];
        if(!s->state.present || s->object.root!=root->root || s->object.uid!=root->uid ||
           strncmp(s->object.key,root->key,len) || (len && s->object.key[len] && s->object.key[len]!='\\')) continue;
        if(n++==at) { *out=s->object;return 1; }
    }
    return 0;
}
static const uint8_t owner[32]={1},next_owner[32]={2},other_owner[32]={3};
static struct ndp_reg_effect effect(unsigned root,const char *key,const char *name,const char *data)
{
    struct ndp_reg_effect e={.root=root,.operation=NDP_REG_SET,.line=9};
    strcpy(e.value.key,key);strcpy(e.value.name,name);strcpy(e.inf,"model.inf");strcpy(e.section,"Add.Values");
    e.value.type=NDP_STRING;e.value.bytes=(uint32_t)strlen(data)+1;memcpy(e.value.data,data,e.value.bytes);assert(ndp_effect_valid(&e));return e;
}
static struct ndp_reg_object object(const struct ndp_reg_effect *e,unsigned uid)
{
    struct ndp_reg_object o={.root=e->root,.uid=e->root==NDP_HKCU?uid:0,.kind=NDP_OBJECT_VALUE};
    if(e->root==NDP_HKCR) { o.root=NDP_HKLM;strcpy(o.key,*e->value.key?"Software\\Classes\\":"Software\\Classes");strcat(o.key,e->value.key); }
    else strcpy(o.key,e->value.key);
    strcpy(o.name,e->value.name);return o;
}
static void seed(struct hive *h,const struct ndp_reg_effect *e,unsigned uid,const uint8_t *who)
{
    struct ndp_reg_object o=object(e,uid);struct slot *s=slot(h,&o);memset(&s->state,0,sizeof(s->state));
    s->state.present=1;s->state.type=e->value.type;s->state.bytes=e->value.bytes;
    memcpy(s->state.data,e->value.data,e->value.bytes);if(who) memcpy(s->state.owner,who,32);
    o.kind=NDP_OBJECT_KEY;memset(o.name,0,sizeof(o.name));size_t len=strlen(o.key);
    for(size_t i=0;i<=len;i++) if(o.key[i]=='\\' || !o.key[i]) {
        char save=o.key[i];o.key[i]=0;struct slot *parent=slot(h,&o);
        if(!parent->state.present) parent->state.present=1;
        o.key[i]=save;
    }
}
static void value(struct hive *h,const struct ndp_reg_effect *e,unsigned uid,const char *text,const uint8_t *who)
{
    struct ndp_reg_object o=object(e,uid);struct ndp_reg_state s;assert(!READ(h,&o,&s));
    if(!text) { assert(!s.present);return; }
    assert(s.present && !strcmp((const char *)s.data,text));uint8_t z[32]={0};assert(!memcmp(s.owner,who?who:z,32));
}
/* fx-ndis round 14 (lead decision 5): a removal whose co-installer
 * (DIF_REMOVE) changed the registry: the package's own values are undone,
 * then its changes are applied as Windows keeps them, never claimed. */
static void unowned_removal(void)
{
    struct hive *h=calloc(1,sizeof(*h));struct ndp_reg_plan *install=NULL,*removal=NULL;
    assert(h);h->cut=-1;
    struct ndp_reg_io io={h,read_state,enumerate,exchange};
    struct ndp_reg_effect own=effect(NDP_HKLM,"Software\\Vendor","Owned","mine"),
        shared=effect(NDP_HKLM,"Software\\Vendor","Shared","package"),
        foreign=effect(NDP_HKLM,"Software\\Other","Foreign","theirs"),
        stale=effect(NDP_HKLM,"Software\\Old\\Child","Leaf","old");
    seed(h,&foreign,0,other_owner);seed(h,&stale,0,NULL);
    struct ndp_reg_effect installs[2]={own,shared};
    assert(!prepare(&io,100,owner,NULL,installs,2,&install) && !ndp_reg_replay(&io,install,1));
    value(h,&own,0,"mine",owner);value(h,&shared,0,"package",owner);
    /* The co-installer: writes a new value under a new key, overwrites the
     * package's own value and another package's, deletes a system value's
     * key tree, and creates a key. */
    struct ndp_reg_effect u[5];
    u[0]=effect(NDP_HKLM,"Software\\Vendor\\Uninstall","Log","removed");
    u[1]=effect(NDP_HKLM,"Software\\Vendor","Shared","kept by the co-installer");
    u[2]=effect(NDP_HKLM,"Software\\Other","Foreign","overwritten");
    u[3]=effect(NDP_HKLM,"Software\\Old","","x");u[3].operation=NDP_REG_TREE;memset(&u[3].value,0,sizeof(u[3].value));strcpy(u[3].value.key,"Software\\Old");
    u[4]=effect(NDP_HKLM,"Software\\Made","","x");u[4].operation=NDP_REG_KEY;memset(&u[4].value,0,sizeof(u[4].value));strcpy(u[4].value.key,"Software\\Made");
    for(unsigned i=0;i<5;i++) assert(ndp_effect_valid(&u[i]));
    struct hive *before=malloc(sizeof(*before));assert(before);*before=*h;   /* heap: a hive is ~1.4 MB */
    assert(!prepare_unowned(&io,100,next_owner,OWNED(install),NULL,0,u,5,&removal) && ndp_reg_plan_valid(removal));
    assert(!OWNED(removal)->count);   /* nothing is claimed */
    for(unsigned cut=0;cut<=removal->count;cut++) for(int forward=0;forward<2;forward++) {
        *h=*before;h->cut=(int)cut;(void)ndp_reg_replay(&io,removal,1);h->cut=-1;
        assert(!ndp_reg_replay(&io,removal,forward) && !ndp_reg_replay(&io,removal,forward));
        if(forward) {
            value(h,&own,0,NULL,NULL);                                   /* the package's value: undone */
            value(h,&u[1],0,"kept by the co-installer",NULL);            /* written after the undo, unowned */
            value(h,&u[0],0,"removed",NULL);value(h,&u[2],0,"overwritten",NULL);value(h,&stale,0,NULL,NULL);
            struct ndp_reg_object k={.root=NDP_HKLM,.kind=NDP_OBJECT_KEY};struct ndp_reg_state st;
            strcpy(k.key,"Software\\Made");assert(!READ(h,&k,&st) && st.present);
            strcpy(k.key,"Software\\Vendor\\Uninstall");assert(!READ(h,&k,&st) && st.present);
            strcpy(k.key,"Software\\Old");assert(!READ(h,&k,&st) && !st.present);
        } else { value(h,&own,0,"mine",owner);value(h,&foreign,0,"theirs",other_owner);value(h,&stale,0,"old",NULL); }
    }
    /* Only the four forms a capture produces; never a machine root tree. */
    struct ndp_reg_effect bad=u[0];bad.operation=NDP_REG_BITS;bad.value.type=NDP_BINARY;bad.value.bytes=2;
    assert(prepare_unowned(&io,100,next_owner,OWNED(install),NULL,0,&bad,1,&removal)==-EINVAL);
    bad=u[3];strcpy(bad.value.key,"");assert(prepare_unowned(&io,100,next_owner,OWNED(install),NULL,0,&bad,1,&removal)==-EPERM);
    free(before);free(removal);free(install);free(h);
}
static void root_values(void)
{
    struct hive *h=calloc(1,sizeof(*h)),*baseline=calloc(1,sizeof(*baseline));
    struct ndp_reg_plan *p=NULL,*q=NULL;assert(h && baseline);
    h->cut=-1;struct ndp_reg_io io={h,read_state,enumerate,exchange};
    struct ndp_reg_effect roots[]={effect(NDP_HKLM,"","","new-default"),effect(NDP_HKCU,"","Named","personal"),
        effect(NDP_HKCR,"","Named","classes"),effect(NDP_HKLM,"Software\\Classes","Named","alias")};
    struct ndp_reg_effect system=effect(NDP_HKLM,"","","system"),foreign=effect(NDP_HKLM,"Elsewhere","Foreign","foreign");
    seed(h,&system,0,NULL);seed(h,&foreign,0,other_owner);seed(h,&roots[1],200,other_owner);*baseline=*h;
    assert(!prepare(&io,100,owner,NULL,roots,4,&p) && ndp_reg_plan_valid(p));
    for(unsigned i=0;i<OWNED(p)->count;i++)
        assert(ndp_reg_ledger_records(OWNED(p))[i].object.kind!=NDP_OBJECT_KEY || ndp_reg_ledger_records(OWNED(p))[i].object.key[0]);
    for(unsigned cut=0;cut<=p->count;cut++) for(int forward=0;forward<2;forward++) {
        *h=*baseline;h->cut=(int)cut;(void)ndp_reg_replay(&io,p,1);h->cut=-1;
        assert(!ndp_reg_replay(&io,p,forward) && !ndp_reg_replay(&io,p,forward));
        value(h,&roots[0],0,forward?"new-default":"system",forward?owner:NULL);
        value(h,&roots[1],100,forward?"personal":NULL,forward?owner:NULL);
        value(h,&roots[1],200,"personal",other_owner);value(h,&foreign,0,"foreign",other_owner);
        value(h,&roots[2],0,forward?"alias":NULL,forward?owner:NULL);
    }
    *h=*baseline;assert(!ndp_reg_replay(&io,p,1));
    assert(!prepare(&io,100,next_owner,OWNED(p),NULL,0,&q) && !ndp_reg_replay(&io,q,1));
    value(h,&system,0,"system",NULL);value(h,&roots[1],100,NULL,NULL);value(h,&roots[2],0,NULL,NULL);
    /* Root TREE can undo owned staged descendants, never foreign values or
     * the root itself. KEYONLY reads the existing system-owned root. */
    *h=*baseline;struct ndp_reg_effect sequence[]={roots[0],foreign,roots[0]};
    sequence[1]=effect(NDP_HKLM,"NewChild","Owned","new");
    sequence[2].operation=NDP_REG_TREE;memset(&sequence[2].value,0,sizeof(sequence[2].value));
    h->escape=1; /* root deletion does not enumerate unrelated live data */
    assert(!prepare(&io,100,owner,NULL,sequence,3,&q) && !OWNED(q)->count && !ndp_reg_replay(&io,q,1));h->escape=0;
    value(h,&system,0,"system",NULL);value(h,&foreign,0,"foreign",other_owner);value(h,&sequence[1],0,NULL,NULL);
    sequence[2].operation=NDP_REG_KEY;
    assert(!prepare(&io,100,owner,NULL,sequence+2,1,&q) && !OWNED(q)->count && !ndp_reg_replay(&io,q,1));
    struct ndp_reg_object root={.root=NDP_HKLM,.kind=NDP_OBJECT_KEY};struct ndp_reg_state state;memset(&state,0,sizeof(state));
    assert(ndp_reg_object_valid(&root) && !ndp_reg_state_valid(&root,&state));state.present=1;
    assert(ndp_reg_state_valid(&root,&state));memcpy(state.owner,owner,32);assert(!ndp_reg_state_valid(&root,&state));
    /* Even a correctly resealed plan/ledger cannot remove or claim a root. */
    assert(q->count);((struct ndp_reg_change *)ndp_reg_plan_changes(q))[0].after.present=0;reseal(q);assert(!ndp_reg_plan_valid(q));
    free(q);free(p);free(baseline);free(h);
    puts("PASS global roots: aliases, default/named values, retained HKCU, cut/replay, removal, protected root keys");
}
/* fx-ndis round 15 (lead decision 4): no 256-byte value or 192-change
 * bound: a 4,096-character REG_SZ and a 64 KiB binary value, 300 declared
 * effects; the v3 records' canonical form; a v2 ownership.ndp of an older
 * installation converted exactly. */
static void dynamic_records(void)
{
    struct hive *h=calloc(1,sizeof(*h));assert(h);h->cut=-1;
    struct ndp_reg_io io={h,read_state,enumerate,exchange};
    char *text=malloc(4096);uint8_t *blob=malloc(NDP_VALUE_MAX);assert(text && blob);
    memset(text,'t',4095);text[4095]=0;for(unsigned i=0;i<NDP_VALUE_MAX;i++) blob[i]=(uint8_t)(i*13);
    struct ndp_effect_view big[2]={
        {NDP_HKLM,NDP_REG_SET,0,1,"model.inf","Big",{"Software\\Big","Text",NDP_STRING,4096,(const uint8_t *)text}},
        {NDP_HKLM,NDP_REG_SET,0,2,"model.inf","Big",{"Software\\Big","Blob",NDP_BINARY,NDP_VALUE_MAX,blob}}};
    struct ndp_reg_plan *p=NULL;
    assert(!ndp_reg_prepare(&io,100,owner,NULL,big,1,&p) && ndp_reg_plan_valid(p) && !ndp_reg_replay(&io,p,1));
    struct ndp_reg_object o={.root=NDP_HKLM,.kind=NDP_OBJECT_VALUE};strcpy(o.key,"Software\\Big");strcpy(o.name,"Text");
    struct ndp_reg_state st;assert(!READ(h,&o,&st) && st.present && st.bytes==4096 && !memcmp(st.data,text,4096) && !memcmp(st.owner,owner,32));
    assert(!ndp_reg_replay(&io,p,0) && !READ(h,&o,&st) && !st.present);
    free(p);p=NULL;
    /* 64 KiB: planned (the mock hive keeps only small values). */
    assert(!ndp_reg_prepare(&io,100,owner,NULL,big,2,&p) && ndp_reg_plan_valid(p));
    const struct ndp_reg_ledger *l=ndp_reg_plan_ledger(p);
    int found=0;
    for(unsigned i=0;i<l->count;i++) {
        const struct ndp_reg_change *c=&ndp_reg_ledger_records(l)[i];
        if(c->after.bytes==NDP_VALUE_MAX) { found=1;assert(!memcmp(ndp_reg_ledger_pool(l)+c->after.offset,blob,NDP_VALUE_MAX)); }
    }
    assert(found && p->size>2u*NDP_VALUE_MAX);
    /* Canonical records: each corruption is refused even when resealed. */
    struct ndp_reg_plan *c=malloc(p->size);assert(c);
#define TAMPER(code) do { memcpy(c,p,p->size);{code;}reseal(c);assert(!ndp_reg_plan_valid(c)); } while(0)
    TAMPER(((struct ndp_reg_change *)ndp_reg_plan_changes(c))[0].after.offset+=4);
    TAMPER(c->count++);
    TAMPER(c->pool+=4);
    TAMPER(c->ledger+=4);
    TAMPER(c->reserved[0]=1);
    TAMPER(c->size-=4);
    TAMPER(((struct ndp_reg_ledger *)((uint8_t *)c+c->ledger))->count++);
#undef TAMPER
    free(c);free(p);p=NULL;
    /* 300 effects (the v2 plan held 192 changes, the v2 ledger 192 claims). */
    struct ndp_effect_view *many=calloc(300,sizeof(*many));char (*names)[16]=calloc(300,16);assert(many && names);
    for(unsigned i=0;i<300;i++) {
        snprintf(names[i],16,"V%u",i);
        many[i]=(struct ndp_effect_view){NDP_HKLM,NDP_REG_SET,0,i+1,"model.inf","Many",{i<150?"Software\\Many\\A":"Software\\Many\\B",names[i],NDP_STRING,2,(const uint8_t *)"x"}};
    }
    memset(h,0,sizeof(*h));h->cut=-1;
    assert(!ndp_reg_prepare(&io,100,owner,NULL,many,300,&p) && ndp_reg_plan_valid(p));
    /* 300 values and the 4 keys they create (Software, Software\Many, A, B). */
    assert(p->count==304 && ndp_reg_plan_ledger(p)->count==304);
    assert(!ndp_reg_replay(&io,p,1) && h->count==304);
    struct ndp_reg_plan *undo=NULL;
    assert(!ndp_reg_prepare(&io,100,next_owner,ndp_reg_plan_ledger(p),NULL,0,&undo) && !ndp_reg_replay(&io,undo,1));
    for(unsigned i=0;i<300;i++) { strcpy(o.key,i<150?"Software\\Many\\A":"Software\\Many\\B");strcpy(o.name,names[i]);assert(!READ(h,&o,&st) && !st.present); }
    free(undo);free(many);free(names);
    /* A v2 ownership.ndp (rounds 9-14): read and converted to the same claims. */
    l=ndp_reg_plan_ledger(p);
    struct ndp_reg_ledger_v2 *v2=calloc(1,sizeof(*v2));assert(v2);
    v2->version=2;v2->size=sizeof(*v2);v2->count=150;v2->uid=l->uid;memcpy(v2->owner,l->owner,32);
    for(unsigned i=0;i<150;i++) {
        const struct ndp_reg_change *r=&ndp_reg_ledger_records(l)[i];struct ndp_reg_change_v2 *x=&v2->records[i];
        x->object=r->object;
        for(unsigned k=0;k<2;k++) {
            const struct ndp_reg_slot *from=k?&r->after:&r->before;struct ndp_reg_state_v2 *to=k?&x->after:&x->before;
            to->present=from->present;to->type=from->type;to->bytes=from->bytes;memcpy(to->owner,from->owner,32);
            memcpy(to->data,ndp_reg_ledger_pool(l)+from->offset,from->bytes);
        }
    }
    sha256(v2,offsetof(struct ndp_reg_ledger_v2,seal),v2->seal);
    size_t n=ndp_reg_ledger_upgrade_bytes(v2,sizeof(*v2));struct ndp_reg_ledger *up=malloc(n);
    assert(n && up && ndp_reg_ledger_upgrade(v2,sizeof(*v2),up,n) && up->count==150 && up->uid==l->uid);
    for(unsigned i=0;i<150;i++) {
        const struct ndp_reg_change *a=&ndp_reg_ledger_records(up)[i],*b=&ndp_reg_ledger_records(l)[i];
        struct ndp_reg_state x=ndp_reg_slot_state(&a->after,ndp_reg_ledger_pool(up)),y=ndp_reg_slot_state(&b->after,ndp_reg_ledger_pool(l));
        assert(ndp_reg_object_equal(&a->object,&b->object) && ndp_reg_state_equal(&x,&y));
    }
    assert(!ndp_reg_ledger_upgrade_bytes(v2,sizeof(*v2)-4));
    v2->records[3].after.data[0]^=1;assert(!ndp_reg_ledger_upgrade_bytes(v2,sizeof(*v2)));   /* its seal */
    sha256(v2,offsetof(struct ndp_reg_ledger_v2,seal),v2->seal);
    v2->records[3].after.data[200]=1;sha256(v2,offsetof(struct ndp_reg_ledger_v2,seal),v2->seal);
    assert(ndp_reg_ledger_upgrade_bytes(v2,sizeof(*v2))==n);   /* bytes past a v2 value were never part of it (the v2 reader's rule) */
    free(up);free(v2);free(p);free(blob);free(text);free(h);
    puts("PASS dynamic registry records: 4,096-character and 64 KiB values, 300 effects (304 claims), canonical v3 plan/ledger, v2 ownership.ndp converted");
}
int main(void)
{
    dynamic_records();
    root_values();
    struct hive *h=calloc(1,sizeof(*h)),*original=calloc(1,sizeof(*h));
    struct ndp_reg_plan *p=NULL,*q=NULL;
    struct ndp_reg_ledger *old=NULL;assert(h && original);
    h->cut=-1;struct ndp_reg_io io={h,read_state,enumerate,exchange};
    struct ndp_reg_effect effects[]={effect(NDP_HKLM,"Software\\Model","New","new"),
        effect(NDP_HKLM,"Software\\Model","Existing","replaced"),
        effect(NDP_HKCU,"Software\\Model","Personal","personal"),
        effect(NDP_HKCR,"Model.File","","association")};
    struct ndp_reg_effect system=effect(NDP_HKLM,"Software\\Model","Existing","system");seed(h,&system,0,NULL);
    *original=*h;
    assert(!prepare(&io,100,owner,NULL,effects,4,&p));assert(!h->writes && OWNED(p)->count==8);
    assert(ndp_reg_plan_valid(p));old=ndp_reg_ledger_clone(OWNED(p));assert(old);
    /* Abrupt loss after every effect: both uncommitted rollback and committed
     * forward replay must converge without a progress counter. */
    for(unsigned cut=0;cut<=p->count;cut++) for(int forward=0;forward<2;forward++) {
        *h=*original;h->cut=(int)cut;(void)ndp_reg_replay(&io,p,1);h->cut=-1;
        assert(!ndp_reg_replay(&io,p,forward));assert(!ndp_reg_replay(&io,p,forward));
        value(h,&effects[0],100,forward?"new":NULL,forward?owner:NULL);
        value(h,&effects[1],100,forward?"replaced":"system",forward?owner:NULL);
        value(h,&effects[2],100,forward?"personal":NULL,forward?owner:NULL);
        value(h,&effects[3],100,forward?"association":NULL,forward?owner:NULL);
    }
    *h=*original;assert(!ndp_reg_replay(&io,p,1));
    /* Another administrator updates it: old HKCU is undone as uid 100, new
     * HKCU binds uid 200. Other users' same-spelling values survive. */
    seed(h,&effects[2],300,other_owner);effects[0].value.data[0]='N';
    assert(!prepare(&io,200,next_owner,old,effects,4,&q));assert(!ndp_reg_replay(&io,q,1));
    value(h,&effects[2],100,NULL,NULL);value(h,&effects[2],200,"personal",next_owner);value(h,&effects[2],300,"personal",other_owner);
    assert(!prepare(&io,999,owner,OWNED(q),NULL,0,&p));assert(!ndp_reg_replay(&io,p,1));
    value(h,&effects[1],0,"system",NULL);value(h,&effects[0],0,NULL,NULL);
    value(h,&effects[2],200,NULL,NULL);value(h,&effects[2],300,"personal",other_owner);
    /* Ownership and exact current bytes both matter on uninstall. */
    *h=*original;assert(!prepare(&io,100,owner,NULL,effects,4,&p));assert(!ndp_reg_replay(&io,p,1));
    seed(h,&effects[0],0,other_owner);system.value.data[0]='S';seed(h,&system,0,NULL);
    assert(!prepare(&io,100,next_owner,OWNED(p),NULL,0,&q));assert(!ndp_reg_replay(&io,q,1));
    value(h,&effects[0],0,"New",other_owner);value(h,&effects[1],0,"System",NULL);
    /* Conflicting claims/refused reads cannot mutate or publish a plan. */
    unsigned written=h->writes;assert(prepare(&io,100,owner,NULL,effects,4,&q)==-EBUSY);
    assert(!ndp_reg_plan_valid(q) && written==h->writes);
    h->read_error=1;assert(prepare(&io,100,owner,NULL,effects,4,&q)==-EIO);h->read_error=0;
    assert(!ndp_reg_plan_valid(q));
    /* Existing system/other-package values never become owned by NOCLOBBER. */
    effects[0].flags=NDP_REG_NOCLOBBER;assert(!prepare(&io,100,owner,NULL,effects,1,&q));assert(!OWNED(q)->count);
    *h=*original;effects[0].flags=NDP_REG_OVERWRITE;
    assert(!prepare(&io,100,owner,NULL,effects,1,&q));assert(!OWNED(q)->count);effects[0].flags=0;
    /* NOCLOBBER during replacement keeps the existing owned bytes and still
     * retains the original system before-image for eventual uninstall. */
    assert(!prepare(&io,100,owner,NULL,&effects[1],1,&p));assert(!ndp_reg_replay(&io,p,1));
    struct ndp_reg_effect noclobber=effects[1];noclobber.flags=NDP_REG_NOCLOBBER;strcpy((char *)noclobber.value.data,"ignored");noclobber.value.bytes=8;
    assert(!prepare(&io,100,next_owner,OWNED(p),&noclobber,1,&q));assert(!ndp_reg_replay(&io,q,1));
    value(h,&effects[1],0,"replaced",next_owner);
    assert(!prepare(&io,100,owner,OWNED(q),NULL,0,&p));assert(!ndp_reg_replay(&io,p,1));value(h,&effects[1],0,"system",NULL);
    /* Ordered repeated additions/deletions preserve the baseline; subtree
     * deletion cannot touch the adjacent prefix or system values. */
    *h=*original;struct ndp_reg_effect sequence[4]={effects[0],effects[0],effects[0],effects[0]};
    strcpy((char *)sequence[1].value.data,"last");sequence[1].value.bytes=5;
    sequence[2].operation=NDP_REG_DELETE;sequence[2].value.type=sequence[2].value.bytes=0;
    sequence[3].operation=NDP_REG_TREE;sequence[3].value.type=sequence[3].value.bytes=0;sequence[3].value.name[0]=0;
    assert(!prepare(&io,100,owner,NULL,sequence,4,&p));assert(!OWNED(p)->count);assert(!ndp_reg_replay(&io,p,1));value(h,&effects[0],0,NULL,NULL);
    value(h,&effects[1],0,"system",NULL);
    h->escape=1;assert(prepare(&io,100,owner,NULL,&sequence[3],1,&p)==-EINVAL);h->escape=0;
    h->repeat=1;assert(prepare(&io,100,owner,NULL,&sequence[3],1,&p)==-E2BIG);h->repeat=0;
    /* Replay refuses a corrupt record and forward conflicts before writes;
     * rollback preserves an intervening new owner. */
    *h=*original;assert(!prepare(&io,100,owner,NULL,effects,4,&p));
    ((uint8_t *)ndp_reg_plan_seal(p))[0]^=1;assert(ndp_reg_replay(&io,p,1)==-EINVAL);((uint8_t *)ndp_reg_plan_seal(p))[0]^=1;
    seed(h,&effects[3],0,other_owner);written=h->writes;assert(ndp_reg_replay(&io,p,1)==-ESTALE);assert(h->writes==written);
    *h=*original;assert(!ndp_reg_replay(&io,p,1));seed(h,&effects[0],0,other_owner);
    assert(!ndp_reg_replay(&io,p,0));value(h,&effects[0],0,"New",other_owner);value(h,&effects[1],0,"system",NULL);
    assert(prepare(&io,0,owner,NULL,&effects[2],1,&q)==-EINVAL);
    /* HKCR and its HKLM spelling share one object and one ownership claim. */
    *h=*original;
    struct ndp_reg_effect aliases[]={effect(NDP_HKCR,"Alias.File","","first"),
        effect(NDP_HKLM,"Software\\Classes\\Alias.File","","last")};
    assert(!prepare(&io,100,owner,NULL,aliases,2,&p));
    assert(p->count==4 && OWNED(p)->count==3 && !ndp_reg_replay(&io,p,1));
    value(h,&aliases[0],0,"last",owner);value(h,&aliases[1],0,"last",owner);
    /* Punctuation must not fold: OR 0x20 aliases @/`, [/\{ and \\/|. */
    *h=*original;struct ndp_reg_effect distinct[]={effect(NDP_HKLM,"Software\\Ndp@","[value]","one"),
        effect(NDP_HKLM,"Software\\Ndp`","{value}","two")};
    assert(!prepare(&io,100,owner,NULL,distinct,2,&p));assert(!ndp_reg_replay(&io,p,1));
    value(h,&distinct[0],0,"one",owner);value(h,&distinct[1],0,"two",owner);
    struct ndp_reg_effect shared_key=effect(NDP_HKLM,"Software\\Shared","","unused");
    shared_key.operation=NDP_REG_KEY;shared_key.value.type=shared_key.value.bytes=0;
    struct ndp_reg_object shared_object=object(&shared_key,0);shared_object.kind=NDP_OBJECT_KEY;
    struct slot *shared_slot=slot(h,&shared_object);shared_slot->state.present=1;memcpy(shared_slot->state.owner,other_owner,32);
    assert(!prepare(&io,100,owner,NULL,&shared_key,1,&q) && !OWNED(q)->count);
    assert(!ndp_reg_replay(&io,q,1) && !memcmp(shared_slot->state.owner,other_owner,32));
    /* MULTI_SZ_DELSTRING changes current package claims only. Preserve every
     * original byte for uninstall and both crash decisions. */
    struct ndp_reg_effect lists[2]={effect(NDP_HKLM,"Software\\Model","List",""),
        effect(NDP_HKLM,"Software\\Model","List","CAF\311")};
    static const char incoming[]="Caf\351\0CAF\311\0keep\0\337\0SS\0",remaining[]="keep\0\337\0SS\0";
    lists[0].value.type=NDP_MULTI_STRING;lists[0].value.bytes=sizeof(incoming);memcpy(lists[0].value.data,incoming,sizeof(incoming));
    lists[1].operation=NDP_REG_REMOVE_STRING;assert(ndp_effect_valid(&lists[1]));
    struct ndp_reg_object target=object(&lists[0],0);
    for(unsigned foreign=0;foreign<2;foreign++) {
        *h=*original;seed(h,&lists[0],0,foreign?other_owner:NULL);
        assert(!prepare(&io,100,owner,NULL,lists+1,1,&p) && !OWNED(p)->count);
        assert(!ndp_reg_replay(&io,p,1));struct ndp_reg_state state;
        assert(!READ(h,&target,&state) && state.bytes==sizeof(incoming) && !memcmp(state.data,incoming,sizeof(incoming)));
    }
    *h=*original;seed(h,&system,0,NULL); /* retain unrelated system value */
    struct ndp_reg_effect before=effect(NDP_HKLM,"Software\\Model","List","system-before");seed(h,&before,0,NULL);
    struct hive *baseline=malloc(sizeof(*baseline));assert(baseline);*baseline=*h;assert(!prepare(&io,100,owner,NULL,lists,2,&p));
    for(unsigned cut=0;cut<=p->count;cut++) for(int forward=0;forward<2;forward++) {
        *h=*baseline;h->cut=(int)cut;(void)ndp_reg_replay(&io,p,1);h->cut=-1;
        assert(!ndp_reg_replay(&io,p,forward) && !ndp_reg_replay(&io,p,forward));struct ndp_reg_state state;
        assert(!READ(h,&target,&state));
        if(forward) assert(state.type==NDP_MULTI_STRING && state.bytes==sizeof(remaining) && !memcmp(state.data,remaining,sizeof(remaining)));
        else assert(state.type==NDP_STRING && state.bytes==before.value.bytes && !memcmp(state.data,before.value.data,state.bytes));
    }
    *h=*baseline;free(baseline);assert(!ndp_reg_replay(&io,p,1));
    assert(!prepare(&io,100,next_owner,OWNED(p),NULL,0,&q) && !ndp_reg_replay(&io,q,1));
    value(h,&before,0,"system-before",NULL);
    free(old);free(q);free(p);free(original);free(h);
    unowned_removal();
    puts("PASS registry effect ownership: cut/replay, update/removal, retained HKCU, conflicts, bounds and corruption; unowned removal-time changes");return 0;
}
