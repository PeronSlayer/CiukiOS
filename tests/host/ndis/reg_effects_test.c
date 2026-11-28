/* Synthetic broker state; no hive/driver payloads. SPDX-License-Identifier: GPL-2.0-only */
#include "src/kernel/ndis/reg_effects.h"
#include "ndp_views.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct slot { struct ndp_reg_object object;struct ndp_reg_state state; };
struct hive { struct slot slots[256];unsigned count,writes;int cut,read_error,escape,repeat; };
static int eq(const char *a,const char *b)
{ while(*a && *b) { unsigned x=(unsigned char)*a,y=(unsigned char)*b;if(x>='A' && x<='Z') x+=32;if(y>='A' && y<='Z') y+=32;if(x!=y) return 0;a++;b++; }return !*a && !*b; }
static int same(const struct ndp_reg_object *a,const struct ndp_reg_object *b)
{ return a->root==b->root && a->uid==b->uid && a->kind==b->kind && eq(a->key,b->key) && eq(a->name,b->name); }
static struct slot *slot(struct hive *h,const struct ndp_reg_object *o)
{
    for(unsigned i=0;i<h->count;i++) if(same(&h->slots[i].object,o)) return &h->slots[i];
    assert(h->count<256);struct slot *s=&h->slots[h->count++];s->object=*o;return s;
}
static int read_state(void *ctx,const struct ndp_reg_object *o,struct ndp_reg_state *out)
{
    struct hive *h=ctx;if(h->read_error) return -EIO;
    for(unsigned i=0;i<h->count;i++) if(same(&h->slots[i].object,o)) { *out=h->slots[i].state;return 0; }
    memset(out,0,sizeof(*out));return 0;
}
static int exchange(void *ctx,const struct ndp_reg_object *o,const struct ndp_reg_state *before,const struct ndp_reg_state *after)
{
    struct hive *h=ctx;struct slot *s=slot(h,o);
    if(memcmp(&s->state,before,sizeof(*before))) return -ESTALE;
    if(h->cut>=0 && (int)h->writes==h->cut) return -EIO;
    s->state=*after;h->writes++;return 0;
}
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
    struct ndp_reg_object o=object(e,uid);struct ndp_reg_state s;assert(!read_state(h,&o,&s));
    if(!text) { assert(!s.present);return; }
    assert(s.present && !strcmp((const char *)s.data,text));uint8_t z[32]={0};assert(!memcmp(s.owner,who?who:z,32));
}
/* fx-ndis round 14 (lead decision 5): a removal whose co-installer
 * (DIF_REMOVE) changed the registry: the package's own values are undone,
 * then its changes are applied as Windows keeps them, never claimed. */
static void unowned_removal(void)
{
    struct hive *h=calloc(1,sizeof(*h));struct ndp_reg_plan *install=calloc(1,sizeof(*install)),*removal=calloc(1,sizeof(*removal));
    assert(h && install && removal);h->cut=-1;
    struct ndp_reg_io io={h,read_state,enumerate,exchange};
    struct ndp_reg_effect own=effect(NDP_HKLM,"Software\\Vendor","Owned","mine"),
        shared=effect(NDP_HKLM,"Software\\Vendor","Shared","package"),
        foreign=effect(NDP_HKLM,"Software\\Other","Foreign","theirs"),
        stale=effect(NDP_HKLM,"Software\\Old\\Child","Leaf","old");
    seed(h,&foreign,0,other_owner);seed(h,&stale,0,NULL);
    struct ndp_reg_effect installs[2]={own,shared};
    assert(!ndp_reg_prepare(&io,100,owner,NULL,installs,2,install) && !ndp_reg_replay(&io,install,1));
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
    struct hive before=*h;
    assert(!ndp_reg_prepare_unowned(&io,100,next_owner,&install->owned,NULL,0,u,5,removal) && ndp_reg_plan_valid(removal));
    assert(!removal->owned.count);   /* nothing is claimed */
    for(unsigned cut=0;cut<=removal->count;cut++) for(int forward=0;forward<2;forward++) {
        *h=before;h->cut=(int)cut;(void)ndp_reg_replay(&io,removal,1);h->cut=-1;
        assert(!ndp_reg_replay(&io,removal,forward) && !ndp_reg_replay(&io,removal,forward));
        if(forward) {
            value(h,&own,0,NULL,NULL);                                   /* the package's value: undone */
            value(h,&u[1],0,"kept by the co-installer",NULL);            /* written after the undo, unowned */
            value(h,&u[0],0,"removed",NULL);value(h,&u[2],0,"overwritten",NULL);value(h,&stale,0,NULL,NULL);
            struct ndp_reg_object k={.root=NDP_HKLM,.kind=NDP_OBJECT_KEY};struct ndp_reg_state st;
            strcpy(k.key,"Software\\Made");assert(!read_state(h,&k,&st) && st.present);
            strcpy(k.key,"Software\\Vendor\\Uninstall");assert(!read_state(h,&k,&st) && st.present);
            strcpy(k.key,"Software\\Old");assert(!read_state(h,&k,&st) && !st.present);
        } else { value(h,&own,0,"mine",owner);value(h,&foreign,0,"theirs",other_owner);value(h,&stale,0,"old",NULL); }
    }
    /* Only the four forms a capture produces; never a machine root tree. */
    struct ndp_reg_effect bad=u[0];bad.operation=NDP_REG_BITS;bad.value.type=NDP_BINARY;bad.value.bytes=2;
    assert(ndp_reg_prepare_unowned(&io,100,next_owner,&install->owned,NULL,0,&bad,1,removal)==-EINVAL);
    bad=u[3];strcpy(bad.value.key,"");assert(ndp_reg_prepare_unowned(&io,100,next_owner,&install->owned,NULL,0,&bad,1,removal)==-EPERM);
    assert(ndp_reg_prepare_unowned(&io,100,next_owner,NULL,NULL,0,u,NDP_EFFECTS+1,removal)==-EINVAL);
    free(removal);free(install);free(h);
}
static void root_values(void)
{
    struct hive *h=calloc(1,sizeof(*h)),*baseline=calloc(1,sizeof(*baseline));
    struct ndp_reg_plan *p=malloc(sizeof(*p)),*q=malloc(sizeof(*q));assert(h && baseline && p && q);
    h->cut=-1;struct ndp_reg_io io={h,read_state,enumerate,exchange};
    struct ndp_reg_effect roots[]={effect(NDP_HKLM,"","","new-default"),effect(NDP_HKCU,"","Named","personal"),
        effect(NDP_HKCR,"","Named","classes"),effect(NDP_HKLM,"Software\\Classes","Named","alias")};
    struct ndp_reg_effect system=effect(NDP_HKLM,"","","system"),foreign=effect(NDP_HKLM,"Elsewhere","Foreign","foreign");
    seed(h,&system,0,NULL);seed(h,&foreign,0,other_owner);seed(h,&roots[1],200,other_owner);*baseline=*h;
    assert(!ndp_reg_prepare(&io,100,owner,NULL,roots,4,p) && ndp_reg_plan_valid(p));
    for(unsigned i=0;i<p->owned.count;i++)
        assert(p->owned.records[i].object.kind!=NDP_OBJECT_KEY || p->owned.records[i].object.key[0]);
    for(unsigned cut=0;cut<=p->count;cut++) for(int forward=0;forward<2;forward++) {
        *h=*baseline;h->cut=(int)cut;(void)ndp_reg_replay(&io,p,1);h->cut=-1;
        assert(!ndp_reg_replay(&io,p,forward) && !ndp_reg_replay(&io,p,forward));
        value(h,&roots[0],0,forward?"new-default":"system",forward?owner:NULL);
        value(h,&roots[1],100,forward?"personal":NULL,forward?owner:NULL);
        value(h,&roots[1],200,"personal",other_owner);value(h,&foreign,0,"foreign",other_owner);
        value(h,&roots[2],0,forward?"alias":NULL,forward?owner:NULL);
    }
    *h=*baseline;assert(!ndp_reg_replay(&io,p,1));
    assert(!ndp_reg_prepare(&io,100,next_owner,&p->owned,NULL,0,q) && !ndp_reg_replay(&io,q,1));
    value(h,&system,0,"system",NULL);value(h,&roots[1],100,NULL,NULL);value(h,&roots[2],0,NULL,NULL);
    /* Root TREE can undo owned staged descendants, never foreign values or
     * the root itself. KEYONLY reads the existing system-owned root. */
    *h=*baseline;struct ndp_reg_effect sequence[]={roots[0],foreign,roots[0]};
    sequence[1]=effect(NDP_HKLM,"NewChild","Owned","new");
    sequence[2].operation=NDP_REG_TREE;memset(&sequence[2].value,0,sizeof(sequence[2].value));
    h->escape=1; /* root deletion does not enumerate unrelated live data */
    assert(!ndp_reg_prepare(&io,100,owner,NULL,sequence,3,q) && !q->owned.count && !ndp_reg_replay(&io,q,1));h->escape=0;
    value(h,&system,0,"system",NULL);value(h,&foreign,0,"foreign",other_owner);value(h,&sequence[1],0,NULL,NULL);
    sequence[2].operation=NDP_REG_KEY;
    assert(!ndp_reg_prepare(&io,100,owner,NULL,sequence+2,1,q) && !q->owned.count && !ndp_reg_replay(&io,q,1));
    struct ndp_reg_object root={.root=NDP_HKLM,.kind=NDP_OBJECT_KEY};struct ndp_reg_state state={0};
    assert(ndp_reg_object_valid(&root) && !ndp_reg_state_valid(&root,&state));state.present=1;
    assert(ndp_reg_state_valid(&root,&state));memcpy(state.owner,owner,32);assert(!ndp_reg_state_valid(&root,&state));
    /* Even a correctly resealed plan/ledger cannot remove or claim a root. */
    q->changes[0].after.present=0;sha256(q,offsetof(struct ndp_reg_plan,seal),q->seal);assert(!ndp_reg_plan_valid(q));
    free(q);free(p);free(baseline);free(h);
    puts("PASS global roots: aliases, default/named values, retained HKCU, cut/replay, removal, protected root keys");
}
int main(void)
{
    root_values();
    struct hive *h=calloc(1,sizeof(*h)),*original=calloc(1,sizeof(*h));
    struct ndp_reg_plan *p=calloc(1,sizeof(*p)),*q=calloc(1,sizeof(*q));
    struct ndp_reg_ledger *old=calloc(1,sizeof(*old));assert(h && original && p && q && old);
    h->cut=-1;struct ndp_reg_io io={h,read_state,enumerate,exchange};
    struct ndp_reg_effect effects[]={effect(NDP_HKLM,"Software\\Model","New","new"),
        effect(NDP_HKLM,"Software\\Model","Existing","replaced"),
        effect(NDP_HKCU,"Software\\Model","Personal","personal"),
        effect(NDP_HKCR,"Model.File","","association")};
    struct ndp_reg_effect system=effect(NDP_HKLM,"Software\\Model","Existing","system");seed(h,&system,0,NULL);
    *original=*h;
    assert(!ndp_reg_prepare(&io,100,owner,NULL,effects,4,p));assert(!h->writes && p->owned.count==8);
    assert(ndp_reg_plan_valid(p));*old=p->owned;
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
    assert(!ndp_reg_prepare(&io,200,next_owner,old,effects,4,q));assert(!ndp_reg_replay(&io,q,1));
    value(h,&effects[2],100,NULL,NULL);value(h,&effects[2],200,"personal",next_owner);value(h,&effects[2],300,"personal",other_owner);
    assert(!ndp_reg_prepare(&io,999,owner,&q->owned,NULL,0,p));assert(!ndp_reg_replay(&io,p,1));
    value(h,&effects[1],0,"system",NULL);value(h,&effects[0],0,NULL,NULL);
    value(h,&effects[2],200,NULL,NULL);value(h,&effects[2],300,"personal",other_owner);
    /* Ownership and exact current bytes both matter on uninstall. */
    *h=*original;assert(!ndp_reg_prepare(&io,100,owner,NULL,effects,4,p));assert(!ndp_reg_replay(&io,p,1));
    seed(h,&effects[0],0,other_owner);system.value.data[0]='S';seed(h,&system,0,NULL);
    assert(!ndp_reg_prepare(&io,100,next_owner,&p->owned,NULL,0,q));assert(!ndp_reg_replay(&io,q,1));
    value(h,&effects[0],0,"New",other_owner);value(h,&effects[1],0,"System",NULL);
    /* Conflicting claims/refused reads cannot mutate or publish a plan. */
    unsigned written=h->writes;assert(ndp_reg_prepare(&io,100,owner,NULL,effects,4,q)==-EBUSY);
    assert(!ndp_reg_plan_valid(q) && written==h->writes);
    h->read_error=1;assert(ndp_reg_prepare(&io,100,owner,NULL,effects,4,q)==-EIO);h->read_error=0;
    assert(!ndp_reg_plan_valid(q));
    /* Existing system/other-package values never become owned by NOCLOBBER. */
    effects[0].flags=NDP_REG_NOCLOBBER;assert(!ndp_reg_prepare(&io,100,owner,NULL,effects,1,q));assert(!q->owned.count);
    *h=*original;effects[0].flags=NDP_REG_OVERWRITE;
    assert(!ndp_reg_prepare(&io,100,owner,NULL,effects,1,q));assert(!q->owned.count);effects[0].flags=0;
    /* NOCLOBBER during replacement keeps the existing owned bytes and still
     * retains the original system before-image for eventual uninstall. */
    assert(!ndp_reg_prepare(&io,100,owner,NULL,&effects[1],1,p));assert(!ndp_reg_replay(&io,p,1));
    struct ndp_reg_effect noclobber=effects[1];noclobber.flags=NDP_REG_NOCLOBBER;strcpy((char *)noclobber.value.data,"ignored");noclobber.value.bytes=8;
    assert(!ndp_reg_prepare(&io,100,next_owner,&p->owned,&noclobber,1,q));assert(!ndp_reg_replay(&io,q,1));
    value(h,&effects[1],0,"replaced",next_owner);
    assert(!ndp_reg_prepare(&io,100,owner,&q->owned,NULL,0,p));assert(!ndp_reg_replay(&io,p,1));value(h,&effects[1],0,"system",NULL);
    /* Ordered repeated additions/deletions preserve the baseline; subtree
     * deletion cannot touch the adjacent prefix or system values. */
    *h=*original;struct ndp_reg_effect sequence[4]={effects[0],effects[0],effects[0],effects[0]};
    strcpy((char *)sequence[1].value.data,"last");sequence[1].value.bytes=5;
    sequence[2].operation=NDP_REG_DELETE;sequence[2].value.type=sequence[2].value.bytes=0;
    sequence[3].operation=NDP_REG_TREE;sequence[3].value.type=sequence[3].value.bytes=0;sequence[3].value.name[0]=0;
    assert(!ndp_reg_prepare(&io,100,owner,NULL,sequence,4,p));assert(!p->owned.count);assert(!ndp_reg_replay(&io,p,1));value(h,&effects[0],0,NULL,NULL);
    value(h,&effects[1],0,"system",NULL);
    h->escape=1;assert(ndp_reg_prepare(&io,100,owner,NULL,&sequence[3],1,p)==-EINVAL);h->escape=0;
    h->repeat=1;assert(ndp_reg_prepare(&io,100,owner,NULL,&sequence[3],1,p)==-E2BIG);h->repeat=0;
    /* Replay refuses a corrupt record and forward conflicts before writes;
     * rollback preserves an intervening new owner. */
    *h=*original;assert(!ndp_reg_prepare(&io,100,owner,NULL,effects,4,p));
    p->seal[0]^=1;assert(ndp_reg_replay(&io,p,1)==-EINVAL);p->seal[0]^=1;
    seed(h,&effects[3],0,other_owner);written=h->writes;assert(ndp_reg_replay(&io,p,1)==-ESTALE);assert(h->writes==written);
    *h=*original;assert(!ndp_reg_replay(&io,p,1));seed(h,&effects[0],0,other_owner);
    assert(!ndp_reg_replay(&io,p,0));value(h,&effects[0],0,"New",other_owner);value(h,&effects[1],0,"system",NULL);
    assert(ndp_reg_prepare(&io,0,owner,NULL,&effects[2],1,q)==-EINVAL);
    assert(ndp_reg_prepare(&io,100,owner,NULL,effects,NDP_EFFECTS+1,q)==-EINVAL);
    /* HKCR and its HKLM spelling share one object and one ownership claim. */
    *h=*original;
    struct ndp_reg_effect aliases[]={effect(NDP_HKCR,"Alias.File","","first"),
        effect(NDP_HKLM,"Software\\Classes\\Alias.File","","last")};
    assert(!ndp_reg_prepare(&io,100,owner,NULL,aliases,2,p));
    assert(p->count==4 && p->owned.count==3 && !ndp_reg_replay(&io,p,1));
    value(h,&aliases[0],0,"last",owner);value(h,&aliases[1],0,"last",owner);
    /* Punctuation must not fold: OR 0x20 aliases @/`, [/\{ and \\/|. */
    *h=*original;struct ndp_reg_effect distinct[]={effect(NDP_HKLM,"Software\\Ndp@","[value]","one"),
        effect(NDP_HKLM,"Software\\Ndp`","{value}","two")};
    assert(!ndp_reg_prepare(&io,100,owner,NULL,distinct,2,p));assert(!ndp_reg_replay(&io,p,1));
    value(h,&distinct[0],0,"one",owner);value(h,&distinct[1],0,"two",owner);
    struct ndp_reg_effect shared_key=effect(NDP_HKLM,"Software\\Shared","","unused");
    shared_key.operation=NDP_REG_KEY;shared_key.value.type=shared_key.value.bytes=0;
    struct ndp_reg_object shared_object=object(&shared_key,0);shared_object.kind=NDP_OBJECT_KEY;
    struct slot *shared_slot=slot(h,&shared_object);shared_slot->state.present=1;memcpy(shared_slot->state.owner,other_owner,32);
    assert(!ndp_reg_prepare(&io,100,owner,NULL,&shared_key,1,q) && !q->owned.count);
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
        assert(!ndp_reg_prepare(&io,100,owner,NULL,lists+1,1,p) && !p->owned.count);
        assert(!ndp_reg_replay(&io,p,1));struct ndp_reg_state state;
        assert(!read_state(h,&target,&state) && state.bytes==sizeof(incoming) && !memcmp(state.data,incoming,sizeof(incoming)));
    }
    *h=*original;seed(h,&system,0,NULL); /* retain unrelated system value */
    struct ndp_reg_effect before=effect(NDP_HKLM,"Software\\Model","List","system-before");seed(h,&before,0,NULL);
    struct hive baseline=*h;assert(!ndp_reg_prepare(&io,100,owner,NULL,lists,2,p));
    for(unsigned cut=0;cut<=p->count;cut++) for(int forward=0;forward<2;forward++) {
        *h=baseline;h->cut=(int)cut;(void)ndp_reg_replay(&io,p,1);h->cut=-1;
        assert(!ndp_reg_replay(&io,p,forward) && !ndp_reg_replay(&io,p,forward));struct ndp_reg_state state;
        assert(!read_state(h,&target,&state));
        if(forward) assert(state.type==NDP_MULTI_STRING && state.bytes==sizeof(remaining) && !memcmp(state.data,remaining,sizeof(remaining)));
        else assert(state.type==NDP_STRING && state.bytes==before.value.bytes && !memcmp(state.data,before.value.data,state.bytes));
    }
    *h=baseline;assert(!ndp_reg_replay(&io,p,1));
    assert(!ndp_reg_prepare(&io,100,next_owner,&p->owned,NULL,0,q) && !ndp_reg_replay(&io,q,1));
    value(h,&before,0,"system-before",NULL);
    free(old);free(q);free(p);free(original);free(h);
    unowned_removal();
    puts("PASS registry effect ownership: cut/replay, update/removal, retained HKCU, conflicts, bounds and corruption; unowned removal-time changes");return 0;
}
