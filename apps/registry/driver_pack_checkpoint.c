/* Immutable SYSTEM driver-pack BEGIN inputs, not a public replay endpoint.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "driver_pack.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* Existing NDP and CRG files target i386. Do not accidentally write a native
 * big-endian version of their sealed, fixed-width subrecords. */
_Static_assert(__BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__,"NDP record byte order");
#define NDJ_HEADER 64u
#define NDJ_IDENTITY 180u
#define NDJ_HIVE 64u
#define NDJ_DIGEST 32u

static int all_zero(const void *p,size_t n)
{ const uint8_t *b=p;for(size_t i=0;i<n;i++) if(b[i]) return 0;return 1; }
static int padded(const char *p,size_t n)
{ const char *end=memchr(p,0,n);return end && all_zero(end,n-(size_t)(end-p)); }
static int identity_valid(const struct rb_identity *s)
{
    if(s->group_count>8 || s->interactive>1 || !memchr(s->profile,0,sizeof(s->profile)) ||
       !memchr(s->name,0,sizeof(s->name))) return 0;
    /* These are committed account paths, not filenames selected by a caller. */
    return s->uid?wr_ndp_profile_valid(s->profile):!s->profile[0];
}
static int profile_equal(const struct rb_identity *a,const struct rb_identity *b)
{
    return a->uid==b->uid && a->volume==b->volume && a->account_generation==b->account_generation &&
           !memcmp(a->machine_sid,b->machine_sid,sizeof(a->machine_sid)) &&
           memchr(b->profile,0,sizeof(b->profile)) && !strcmp(a->profile,b->profile);
}
static void identity_put(uint8_t *p,const struct rb_identity *s)
{
    rb_put32(p,s->uid);rb_put32(p+4,s->session);
    for(unsigned i=0;i<8;i++) rb_put32(p+8+i*4,s->groups[i]);
    rb_put32(p+40,s->group_count);rb_put32(p+44,s->process_generation);
    rb_put32(p+48,s->role);rb_put32(p+52,s->interactive);
    for(unsigned i=0;i<3;i++) rb_put32(p+56+i*4,s->machine_sid[i]);
    rb_put64(p+68,s->volume);rb_put64(p+76,s->account_generation);
    /* Account adapters promise bounded strings, not zeroed unused bytes.
     * Normalize those bytes on disk without refusing a valid account. */
    memcpy(p+84,s->profile,strlen(s->profile)+1);memcpy(p+148,s->name,strlen(s->name)+1);
}
static void identity_get(struct rb_identity *s,const uint8_t *p)
{
    s->uid=rb_get32(p);s->session=rb_get32(p+4);
    for(unsigned i=0;i<8;i++) s->groups[i]=rb_get32(p+8+i*4);
    s->group_count=rb_get32(p+40);s->process_generation=rb_get32(p+44);
    s->role=rb_get32(p+48);s->interactive=rb_get32(p+52);
    for(unsigned i=0;i<3;i++) s->machine_sid[i]=rb_get32(p+56+i*4);
    s->volume=rb_get64(p+68);s->account_generation=rb_get64(p+76);
    memcpy(s->profile,p+84,64);memcpy(s->name,p+148,32);
}
static int object_scoped(const struct rb_ndp_checkpoint *c,const struct ndp_reg_object *o)
{
    return o->root==NDP_HKLM?!o->uid:o->root==NDP_HKCU && o->uid &&
        (o->uid==c->subject.uid || o->uid==c->previous.uid);
}
static int checkpoint_valid(const struct rb_ndp_checkpoint *c)
{
    if(!c || !c->flags || (c->flags&~(NDS_NEXT|NDS_OLD|NDS_NEXT2|NDS_OLD2)) || c->count<1 || c->count>3 ||
       !identity_valid(&c->subject) || !identity_valid(&c->previous) ||
       !c->plan || !ndp_reg_plan_valid(c->plan) || ndp_reg_plan_ledger(c->plan)->uid!=c->subject.uid) return -EILSEQ;
    const struct ndp_reg_ledger *owned=ndp_reg_plan_ledger(c->plan);
    if(c->previous.uid && (c->previous.volume!=c->subject.volume ||
        memcmp(c->previous.machine_sid,c->subject.machine_sid,sizeof(c->subject.machine_sid)) ||
        (c->previous.uid==c->subject.uid && !profile_equal(&c->subject,&c->previous)))) return -EILSEQ;
    if(c->flags&NDS_NEXT) {
        if(!c->next || !ndp_manifest_valid(c->next) || !all_zero(c->next->ownership_hash,32)) return -EILSEQ;
        /* Validate that every resulting ownership claim is declared by this
         * selection. The real final manifest is bound only by the coordinator. */
        if(ndp_rules(c->next)==1) { if(owned->count) return -EILSEQ; }
        else { int e=ndp_reg_declared(c->next,owned);if(e) return e; }
    } else if(c->next || owned->count) return -EILSEQ;
    if(c->flags&NDS_OLD) {
        if(!c->old || !ndp_manifest_valid(c->old)) return -EILSEQ;
        if((c->flags&NDS_NEXT) && memcmp(&c->next->device,&c->old->device,sizeof(c->old->device))) return -EILSEQ;
    } else if(c->old || c->previous.uid) return -EILSEQ;
    /* HKLM first, then the initiating and (if different) previous user's
     * complete hives. An omitted or repeated participant cannot be replayed. */
    uint32_t users[2]={c->subject.uid,c->previous.uid};unsigned expected=1;
    if(users[0]) expected++;
    if(users[1] && users[1]!=users[0]) expected++;
    if(c->count!=expected || c->hives[0].root!=NDP_HKLM || c->hives[0].uid) return -EILSEQ;
    unsigned at=1;
    for(unsigned i=0;i<2;i++) if(users[i] && (!i || users[i]!=users[0])) {
        if(c->hives[at].root!=NDP_HKCU || c->hives[at].uid!=users[i]) return -EILSEQ;at++;
    }
    for(unsigned i=0;i<c->plan->count;i++) if(!object_scoped(c,&ndp_reg_plan_changes(c->plan)[i].object)) return -EILSEQ;
    /* fx-ndis round 33 (agent D): the companion (NDJ2): an installation's
     * second component record, its own declared ledger and plan. */
    if(c->flags&NDS_NEXT2) {
        if(!(c->flags&NDS_NEXT) || !c->next2 || !ndp_manifest_valid(c->next2) || !all_zero(c->next2->ownership_hash,32) ||
           !ndp_root_kind(c->next2->tail.kind) || !c->plan2 || !ndp_reg_plan_valid(c->plan2) ||
           ndp_reg_plan_ledger(c->plan2)->uid!=c->subject.uid) return -EILSEQ;
        if(ndp_rules(c->next2)==1) { if(ndp_reg_plan_ledger(c->plan2)->count) return -EILSEQ; }
        else { int e=ndp_reg_declared(c->next2,ndp_reg_plan_ledger(c->plan2));if(e) return e; }
        for(unsigned i=0;i<c->plan2->count;i++) if(!object_scoped(c,&ndp_reg_plan_changes(c->plan2)[i].object)) return -EILSEQ;
        if(c->flags&NDS_OLD2) {
            if(!c->old2 || !ndp_manifest_valid(c->old2) || memcmp(&c->next2->device,&c->old2->device,sizeof(c->old2->device))) return -EILSEQ;
        } else if(c->old2) return -EILSEQ;
    } else if(c->next2 || c->old2 || c->plan2 || (c->flags&NDS_OLD2)) return -EILSEQ;
    for(unsigned i=0;i<c->count;i++) {
        if(c->hives[i].slot>1) return -EILSEQ;
        int e=wr_ndp_baseline_valid(c->hives[i].image,c->hives[i].bytes,c->hives[i].root==NDP_HKLM?0:1);
        if(e) return e;
    }
    return 0;
}
int rb_ndp_checkpoint_encode(const struct rb_ndp_checkpoint *c,uint8_t **out,size_t *bytes)
{
    if(!out || !bytes) return -EINVAL;*out=NULL;*bytes=0;
    int e=checkpoint_valid(c);if(e) return e;
    size_t next=c->flags&NDS_NEXT?c->next->size:0,old=c->flags&NDS_OLD?c->old->size:0;
    /* fx-ndis round 33: NDJ2, the companion's records and plan after the plan. */
    const int two=(c->flags&NDS_NEXT2)!=0;
    size_t next2=two?c->next2->size:0,old2=c->flags&NDS_OLD2?c->old2->size:0,plan2=two?c->plan2->size:0;
    size_t fixed=NDJ_HEADER+2*NDJ_IDENTITY+next+old+c->plan->size+next2+old2+plan2+c->count*NDJ_HIVE;
    size_t total=fixed+NDJ_DIGEST;
    for(unsigned i=0;i<c->count;i++) total+=c->hives[i].bytes;
    if(total>RB_NDP_CHECKPOINT_MAX || total>UINT32_MAX) return -E2BIG;
    uint8_t *p=calloc(1,total);if(!p) return -ENOMEM;
    memcpy(p,two?"NDJ2":"NDJ1",4);rb_put32(p+4,two?2:1);rb_put32(p+8,NDJ_HEADER);rb_put32(p+12,(uint32_t)total);
    rb_put32(p+16,c->flags);rb_put32(p+20,c->count);rb_put32(p+24,(uint32_t)next);rb_put32(p+28,(uint32_t)old);
    rb_put32(p+32,c->plan->size);rb_put32(p+36,NDJ_IDENTITY);rb_put32(p+40,NDJ_HIVE);
    if(two) { rb_put32(p+44,(uint32_t)next2);rb_put32(p+48,(uint32_t)old2);rb_put32(p+52,(uint32_t)plan2); }
    identity_put(p+NDJ_HEADER,&c->subject);identity_put(p+NDJ_HEADER+NDJ_IDENTITY,&c->previous);
    size_t at=NDJ_HEADER+2*NDJ_IDENTITY;
    if(next) { memcpy(p+at,c->next,next);at+=next; }
    if(old) { memcpy(p+at,c->old,old);at+=old; }
    memcpy(p+at,c->plan,c->plan->size);at+=c->plan->size;
    if(next2) { memcpy(p+at,c->next2,next2);at+=next2; }
    if(old2) { memcpy(p+at,c->old2,old2);at+=old2; }
    if(plan2) { memcpy(p+at,c->plan2,plan2);at+=plan2; }
    size_t body=fixed;
    for(unsigned i=0;i<c->count;i++,at+=NDJ_HIVE) {
        rb_put32(p+at,c->hives[i].root);rb_put32(p+at+4,c->hives[i].uid);rb_put32(p+at+8,c->hives[i].slot);
        rb_put32(p+at+12,(uint32_t)c->hives[i].bytes);rb_put32(p+at+16,(uint32_t)body);
        sha256(c->hives[i].image,c->hives[i].bytes,p+at+32);
        memcpy(p+body,c->hives[i].image,c->hives[i].bytes);body+=c->hives[i].bytes;
    }
    sha256(p,total-NDJ_DIGEST,p+total-NDJ_DIGEST);*out=p;*bytes=total;return 0;
}
int rb_ndp_checkpoint_decode(const uint8_t *p,size_t bytes,struct rb_ndp_checkpoint **out)
{
    if(!out) return -EINVAL;*out=NULL;
    /* fx-ndis round 15: the plan is a v3 record of its own size (word 32). */
    /* fx-ndis round 33 (agent D): NDJ2 (version 2) adds the companion. */
    const int two=p && bytes>=NDJ_HEADER && !memcmp(p,"NDJ2",4);
    if(!p || bytes<NDJ_HEADER+2*NDJ_IDENTITY+sizeof(struct ndp_reg_plan)+NDJ_HIVE+NDJ_DIGEST ||
       bytes>RB_NDP_CHECKPOINT_MAX || (!two && memcmp(p,"NDJ1",4)) || rb_get32(p+4)!=(two?2u:1u) || rb_get32(p+8)!=NDJ_HEADER ||
       rb_get32(p+12)!=bytes || !rb_get32(p+16) || (rb_get32(p+16)&~(NDS_NEXT|NDS_OLD|(two?NDS_NEXT2|NDS_OLD2:0u))) ||
       !rb_get32(p+20) || rb_get32(p+20)>3 || rb_get32(p+32)<sizeof(struct ndp_reg_plan)+NDP_REG_LEDGER_EMPTY+32u ||
       rb_get32(p+32)>NDP_REG_RECORD_MAX || (rb_get32(p+32)&3) ||
       rb_get32(p+36)!=NDJ_IDENTITY || rb_get32(p+40)!=NDJ_HIVE || !all_zero(p+(two?56:44),two?8:20)) return -EILSEQ;
    uint32_t flags=rb_get32(p+16),count=rb_get32(p+20),next=rb_get32(p+24),old=rb_get32(p+28),plan=rb_get32(p+32);
    uint32_t next2=two?rb_get32(p+44):0,old2=two?rb_get32(p+48):0,plan2=two?rb_get32(p+52):0;
    if((flags&NDS_NEXT)?!ndp_manifest_extent(next):next!=0) return -EILSEQ;
    if((flags&NDS_OLD)?!ndp_manifest_extent(old):old!=0) return -EILSEQ;
    if(two && (!(flags&NDS_NEXT2) || !ndp_manifest_extent(next2) || ((flags&NDS_OLD2)?!ndp_manifest_extent(old2):old2!=0) ||
               plan2<sizeof(struct ndp_reg_plan)+NDP_REG_LEDGER_EMPTY+32u || plan2>NDP_REG_RECORD_MAX || (plan2&3))) return -EILSEQ;
    size_t fixed=NDJ_HEADER+2*NDJ_IDENTITY+(size_t)next+old+plan+(size_t)next2+old2+plan2+count*NDJ_HIVE;
    if(fixed>bytes-NDJ_DIGEST) return -EILSEQ;
    for(unsigned i=0;i<2;i++) {
        const uint8_t *id=p+NDJ_HEADER+i*NDJ_IDENTITY;
        if(!padded((const char *)id+84,64) || !padded((const char *)id+148,32)) return -EILSEQ;
    }
    uint8_t digest[32];sha256(p,bytes-NDJ_DIGEST,digest);
    if(memcmp(digest,p+bytes-NDJ_DIGEST,32)) return -EILSEQ;
    struct rb_ndp_checkpoint *c=calloc(1,sizeof(*c));if(!c) return -ENOMEM;
    c->flags=flags;c->count=count;identity_get(&c->subject,p+NDJ_HEADER);identity_get(&c->previous,p+NDJ_HEADER+NDJ_IDENTITY);
    size_t at=NDJ_HEADER+2*NDJ_IDENTITY;
    /* fx-ndis round 14: each manifest in a record of its own length (at
     * least a v7 struct, so the v1-v6 zero extension stays checkable). */
    int e=-ENOMEM;
    if(next) { c->next=calloc(1,next<sizeof(struct ndp_manifest)?sizeof(struct ndp_manifest):next);if(!c->next) goto fail;
               memcpy(c->next,p+at,next);at+=next; }
    if(old) { c->old=calloc(1,old<sizeof(struct ndp_manifest)?sizeof(struct ndp_manifest):old);if(!c->old) goto fail;
              memcpy(c->old,p+at,old);at+=old; }
    /* The counted extent must agree with each embedded manifest header. */
    e=-EILSEQ;
    if((next && c->next->size!=next) || (old && c->old->size!=old)) goto fail;
    c->plan=malloc(plan);if(!c->plan) { e=-ENOMEM;goto fail; }
    memcpy(c->plan,p+at,plan);at+=plan;
    if(c->plan->size!=plan) goto fail;
    if(two) {
        e=-ENOMEM;
        c->next2=calloc(1,next2<sizeof(struct ndp_manifest)?sizeof(struct ndp_manifest):next2);if(!c->next2) goto fail;
        memcpy(c->next2,p+at,next2);at+=next2;
        if(old2) { c->old2=calloc(1,old2<sizeof(struct ndp_manifest)?sizeof(struct ndp_manifest):old2);if(!c->old2) goto fail;
                   memcpy(c->old2,p+at,old2);at+=old2; }
        c->plan2=malloc(plan2);if(!c->plan2) goto fail;
        memcpy(c->plan2,p+at,plan2);at+=plan2;
        e=-EILSEQ;
        if(c->next2->size!=next2 || (old2 && c->old2->size!=old2) || c->plan2->size!=plan2) goto fail;
    }
    size_t body=fixed;
    for(unsigned i=0;i<count;i++,at+=NDJ_HIVE) {
        c->hives[i].root=rb_get32(p+at);c->hives[i].uid=rb_get32(p+at+4);c->hives[i].slot=rb_get32(p+at+8);
        size_t length=rb_get32(p+at+12),offset=rb_get32(p+at+16);
        if(length<40 || length>W32R_TEXT+40u || offset!=body || length>bytes-NDJ_DIGEST-body ||
           !all_zero(p+at+20,12)) goto fail;
        sha256(p+body,length,digest);if(memcmp(digest,p+at+32,32)) goto fail;
        c->hives[i].image=malloc(length);if(!c->hives[i].image) { e=-ENOMEM;goto fail; }
        memcpy(c->hives[i].image,p+body,length);c->hives[i].bytes=length;body+=length;
    }
    if(body!=bytes-NDJ_DIGEST) goto fail;
    e=checkpoint_valid(c);if(e) goto fail;
    *out=c;return 0;
fail:
    rb_ndp_checkpoint_drop(c);return e;
}
int rb_ndp_checkpoint_accounts(const struct rb_authority *a,const struct rb_ndp_checkpoint *c)
{
    if(!a || !a->registry_role || !a->account) return -EOPNOTSUPP;
    int e=a->registry_role(a->context);if(e) return e;
    e=checkpoint_valid(c);if(e) return e;
    const struct rb_identity *users[2]={&c->subject,&c->previous};
    for(unsigned i=0;i<2;i++) {
        if(i && (!users[i]->uid || users[i]->uid==users[0]->uid)) continue;
        struct rb_identity now={0};int enabled=0;
        e=a->account(a->context,users[i]->uid,&now,&enabled);if(e) return e;
        (void)enabled; /* Recovery never transfers a disabled user's settings. */
        if(!profile_equal(users[i],&now)) return -ESTALE;
    }
    return 0;
}
int rb_ndp_checkpoint_seed(const struct rb_authority *a,const struct rb_storage *storage,
                           const struct wr_io *io,const struct rb_ndp_checkpoint *c)
{
    int e=rb_ndp_checkpoint_accounts(a,c);if(e) return e;
    for(unsigned i=0;i<c->count;i++) {
        const struct rb_identity *who=c->hives[i].uid==c->subject.uid?&c->subject:&c->previous;
        unsigned kind=c->hives[i].root==NDP_HKLM?0:1;
        e=rb_ndp_checkpoint_accounts(a,c);if(e) return e;
        if(kind) {
            if(!storage || !storage->profile) return -EOPNOTSUPP;
            e=storage->profile(storage->context,who);if(e) return e;
            e=rb_ndp_checkpoint_accounts(a,c);if(e) return e;
        }
        e=wr_ndp_seed_baseline(io,kind?who->profile:"",kind,c->hives[i].image,c->hives[i].bytes,c->hives[i].slot);
        if(e<0) return e;
    }
    return rb_ndp_checkpoint_accounts(a,c);
}

static int persist(struct rb_ndp_participant *p,struct rb_ndp_store *store,uint32_t lo,uint32_t hi,
                    const struct rb_ndp_checkpoint *c,unsigned flags)
{
    if(!store || !store->call || !(lo|hi) || !c) return -EINVAL;
    int e=rb_ndp_validate(p);if(e) return e;
    if(!c->plan || memcmp(p->prepared,ndp_reg_plan_seal(c->plan),32) || !profile_equal(&p->subject,&c->subject) ||
       !profile_equal(&p->previous,&c->previous) ||
       c->flags!=((p->next_manifest?NDS_NEXT:0)|(p->old_manifest?NDS_OLD:0)|(p->next2_manifest?NDS_NEXT2:0)|(p->old2_manifest?NDS_OLD2:0)) ||
       (p->next_manifest && memcmp(p->next_seal,c->next->seal,32)) ||
       (p->old_manifest && memcmp(p->old_seal,c->old->seal,32)) ||
       /* fx-ndis round 33: the companion as its preparation left it. */
       (p->next2_manifest && (!c->plan2 || memcmp(p->prepared2,ndp_reg_plan_seal(c->plan2),32) || memcmp(p->next2_seal,c->next2->seal,32))) ||
       (p->old2_manifest && memcmp(p->old2_seal,c->old2->seal,32))) return -ESTALE;
    uint8_t *image=NULL;size_t bytes=0;e=rb_ndp_checkpoint_encode(c,&image,&bytes);
    for(size_t at=0;!e && at<bytes;) {
        size_t take=bytes-at;if(take>NDS_PAGE) take=NDS_PAGE;
        e=rb_ndp_validate(p);if(e) break;
        struct nds_request r={.version=1,.size=sizeof(r),.action=NDS_CHECKPOINT,.token_lo=lo,.token_hi=hi,
            .manifest_bytes=(uint32_t)bytes,.offset=(uint32_t)at,.bytes=(uint32_t)take};
        e=store->call(store->context,p->retained,&r,NULL,NULL,NULL,image+at);at+=take;
    }
    if(!e) e=rb_ndp_validate(p);
    if(!e) {
        /* Round 28: the class decision preparation made (driver_pack.h). */
        struct nds_request r={.version=1,.size=sizeof(r),.action=NDS_SEAL,.flags=flags|(p->class_apply && p->next_manifest?NDS_CLASS:0u),
                              .token_lo=lo,.token_hi=hi};
        e=store->call(store->context,p->retained,&r,NULL,NULL,NULL,NULL);
    }
    if(image) memset(image,0,bytes);free(image);return e;
}
int rb_ndp_persist(struct rb_ndp_participant *p,struct rb_ndp_store *store,uint32_t lo,uint32_t hi,
                   const struct rb_ndp_checkpoint *c)
{ return persist(p,store,lo,hi,c,0); }
int rb_ndp_execute(struct rb_ndp_participant *p,struct rb_ndp_store *store,uint32_t lo,uint32_t hi,
                   const struct rb_ndp_checkpoint *c)
{
    if(!p || !p->broker || !c) return -EINVAL;
    int e=persist(p,store,lo,hi,c,NDS_LIVE);
    const unsigned actions[]={NDS_APPLY,NDS_COMMIT,NDS_FINISH};
    for(unsigned i=0;!e && i<3;i++) {
        e=rb_ndp_validate(p);if(e) break;
        if(i==1) e=rb_ndp_apply_checkpoint(p,c,1);   /* round 33: and the companion's plan */
        if(!e) e=rb_ndp_validate(p);
        if(!e) {
            struct nds_request r={.version=1,.size=sizeof(r),.action=actions[i],.token_lo=lo,.token_hi=hi};
            e=store->call(store->context,p->retained,&r,NULL,NULL,NULL,NULL);
        }
    }
    /* A failed COMMIT can already be durable. Stop serving before dropping
     * exclusion; startup reads the actual decision and replays it. Never
     * guess rollback from a transport/I/O failure or discard dirty hives. */
    if(e) p->broker->faulted=1;
    return e;
}
int rb_ndp_recovery_end(struct rb_ndp_store *store,const struct nds_request *opened,int finish)
{
    if(!store || !store->call || !opened || !(opened->token_lo|opened->token_hi) || (finish!=0 && finish!=1)) return -EINVAL;
    struct nds_request r={.version=1,.size=sizeof(r),.action=finish?NDS_RECOVER_FINISH:NDS_RECOVER_CLOSE,
        .token_lo=opened->token_lo,.token_hi=opened->token_hi};
    return store->call(store->context,0,&r,NULL,NULL,NULL,NULL);
}
int rb_ndp_recovery_open(struct rb_ndp_store *store,struct nds_request *opened,struct rb_ndp_checkpoint **out)
{
    if(!store || !store->call || !opened || !out) return -EINVAL;
    *out=NULL;*opened=(struct nds_request){.version=1,.size=sizeof(*opened),.action=NDS_RECOVER_OPEN};
    int e=store->call(store->context,0,opened,NULL,NULL,NULL,NULL);
    if(e==-ENOENT) { memset(opened,0,sizeof(*opened));return 0; }
    if(e) return e;
    uint32_t bytes=opened->manifest_bytes;
    if(!(opened->token_lo|opened->token_hi) || (opened->flags&~NDS_RECOVER_COMMITTED) ||
       !bytes || bytes>RB_NDP_CHECKPOINT_MAX) e=-EILSEQ;
    uint8_t *image=e?NULL:malloc(bytes);if(!e && !image) e=-ENOMEM;
    for(uint32_t at=0;!e && at<bytes;) {
        uint32_t take=bytes-at;if(take>NDS_PAGE) take=NDS_PAGE;
        struct nds_request r={.version=1,.size=sizeof(r),.action=NDS_RECOVER_READ,
            .token_lo=opened->token_lo,.token_hi=opened->token_hi,.offset=at,.bytes=take};
        e=store->call(store->context,0,&r,NULL,NULL,NULL,image+at);
        if(!e && r.bytes!=take) e=-EIO;at+=take;
    }
    if(!e) {
        uint8_t digest[32];sha256(image,bytes,digest);
        if(memcmp(digest,opened->name,32) || !all_zero(opened->name+32,32)) e=-EILSEQ;
    }
    if(!e) e=rb_ndp_checkpoint_decode(image,bytes,out);
    if(image) memset(image,0,bytes);free(image);
    if(e) (void)rb_ndp_recovery_end(store,opened,0);
    return e;
}
