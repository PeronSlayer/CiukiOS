/* SPDX-License-Identifier: GPL-2.0-only */
#include "driver_pack.h"
#include "../control/driver_pack.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
extern struct wr_key *rb_user_branch(struct rb_broker *,const struct rb_identity *);
extern int rb_registry_step(struct rb_broker *,int (*)(void *,struct wr_server *),void *,int);
static int privileged(const struct rb_identity *s)
{ if(s->group_count>8) return 0;if(!s->uid) return 1;for(unsigned i=0;i<s->group_count;i++) if(s->groups[i]==544) return 1;return 0; }
static int same_profile(const struct rb_identity *a,const struct rb_identity *b)
{
    return a->uid==b->uid && a->account_generation==b->account_generation && a->volume==b->volume &&
           !memcmp(a->machine_sid,b->machine_sid,sizeof(a->machine_sid)) &&
           memchr(a->profile,0,sizeof(a->profile)) && memchr(b->profile,0,sizeof(b->profile)) &&
           !strcmp(a->profile,b->profile);
}
int rb_ndp_validate(struct rb_ndp_participant *p)
{
    if(!p || !p->broker || p->broker->faulted) return -EINVAL;
    struct rb_broker *b=p->broker;
    if(p->recovery) {
        if(!b->busy || !b->maintenance || b->active_link!=-1) return -ESTALE;
        return rb_ndp_checkpoint_accounts(&b->authority,p->recovery);
    }
    if(p->slot>=RB_LINK_MAX || b->links[p->slot].retained!=p->retained || !b->busy ||
       b->active_link!=(int)p->slot) return -ESTALE;
    struct rb_identity now={0};
    int e=b->authority.inspect(b->authority.context,p->retained,&now);if(e) return e;
    if(!privileged(&now) || !same_profile(&now,&p->subject) || now.session!=p->subject.session ||
       now.process_generation!=p->subject.process_generation || now.role!=p->subject.role) return -ESTALE;
    if(p->old_uid && p->old_uid!=p->subject.uid) {
        int enabled=0;memset(&now,0,sizeof(now));
        if(!b->authority.account) return -EOPNOTSUPP;
        e=b->authority.account(b->authority.context,p->old_uid,&now,&enabled);if(e) return e;
        (void)enabled; /* A disabled account still owns its existing settings. */
        if(!same_profile(&now,&p->previous)) return -ESTALE;
    }
    return 0;
}
void rb_ndp_close(struct rb_ndp_participant *p)
{
    if(!p || !p->broker) return;
    p->broker->busy=p->busy;p->broker->active_link=p->active_link;
    p->broker->maintenance=p->maintenance;memset(p,0,sizeof(*p));
}
int rb_ndp_open(struct rb_broker *b,unsigned slot,uint32_t old_uid,struct rb_ndp_participant *p)
{
    if(!p) return -EINVAL;memset(p,0,sizeof(*p));
    if(!b || !b->win32 || b->faulted || slot>=RB_LINK_MAX || !b->links[slot].retained) return -EACCES;
    struct rb_identity c={0};
    int e=b->authority.inspect(b->authority.context,b->links[slot].retained,&c);
    if(e) return e;
    if(!same_profile(&c,&b->links[slot].identity) || c.session!=b->links[slot].identity.session ||
       c.process_generation!=b->links[slot].identity.process_generation || !privileged(&c)) return -EACCES;
    p->broker=b;p->subject=c;p->busy=b->busy;p->active_link=b->active_link;p->maintenance=b->maintenance;
    p->slot=slot;p->retained=b->links[slot].retained;p->old_uid=old_uid;
    b->busy=1;b->active_link=(int)slot;
    p->view.server=b->win32;p->view.roots[p->view.count++]=(struct wr_ndp_root){NDP_HKLM,0,b->win32->roots[0]};
    if(c.uid) {
        struct wr_key *key=rb_user_branch(b,&c);if(!key) { e=-EIO;goto fail; }
        p->view.roots[p->view.count++]=(struct wr_ndp_root){NDP_HKCU,c.uid,key};
    }
    if(old_uid==c.uid) p->previous=c;
    if(old_uid && old_uid!=c.uid) {
        if(!b->authority.account) { e=-EOPNOTSUPP;goto fail; }
        int enabled=0;
        e=b->authority.account(b->authority.context,old_uid,&p->previous,&enabled);if(e) goto fail;
        (void)enabled; /* Disabled accounts retain their own settings. */
        if(p->previous.uid!=old_uid || p->previous.volume!=c.volume ||
           memcmp(p->previous.machine_sid,c.machine_sid,sizeof(c.machine_sid))) { e=-EACCES;goto fail; }
        struct wr_key *key=rb_user_branch(b,&p->previous);if(!key) { e=-EIO;goto fail; }
        p->view.roots[p->view.count++]=(struct wr_ndp_root){NDP_HKCU,old_uid,key};
    }
    e=wr_ndp_io(&p->view,&p->io);if(!e) e=rb_ndp_validate(p);if(e) goto fail;return 0;
fail:
    rb_ndp_close(p);return e;
}
int rb_ndp_resume(struct rb_broker *b,const struct rb_ndp_checkpoint *c,struct rb_ndp_participant *p)
{
    if(!p) return -EINVAL;memset(p,0,sizeof(*p));
    if(!b || !b->win32 || b->faulted || b->busy) return -EBUSY;
    int e=rb_ndp_checkpoint_accounts(&b->authority,c);if(e) return e;
    p->broker=b;p->subject=c->subject;p->previous=c->previous;p->old_uid=c->previous.uid;
    p->busy=b->busy;p->active_link=b->active_link;p->maintenance=b->maintenance;p->recovery=c;
    b->busy=1;b->maintenance=1;b->active_link=-1;
    memcpy(p->prepared,ndp_reg_plan_seal(c->plan),32);
    if(c->flags&NDS_NEXT) { p->next_manifest=c->next;memcpy(p->next_seal,c->next->seal,32); }
    if(c->flags&NDS_OLD) { p->old_manifest=c->old;memcpy(p->old_seal,c->old->seal,32); }
    p->view.server=b->win32;
    for(unsigned i=0;i<c->count;i++) {
        const struct rb_identity *who=c->hives[i].uid==c->subject.uid?&c->subject:&c->previous;
        struct wr_key *key=c->hives[i].root==NDP_HKLM?b->win32->roots[0]:rb_user_branch(b,who);
        if(!key) { e=-EIO;goto fail; }
        p->view.roots[p->view.count++]=(struct wr_ndp_root){c->hives[i].root,c->hives[i].uid,key};
    }
    e=wr_ndp_io(&p->view,&p->io);if(!e) e=rb_ndp_validate(p);if(!e) return 0;
fail:
    rb_ndp_close(p);return e;
}
/* fx-ndis round 15: the installed package's ownership.ndp, exactly its
 * bound bytes (ownership_bytes, ownership_hash), as a v3 ledger (a v2 file
 * of an older installation converted, ndp_reg_ledger_upgrade). */
static int read_ledger(const struct rb_ndp_package *old,struct ndp_reg_ledger **out)
{
    *out=NULL;
    uint32_t bytes=old->manifest->ownership_bytes;
    if(!bytes || bytes>NDP_REG_RECORD_MAX) return -EILSEQ;
    uint8_t *raw=malloc(bytes);if(!raw) return -ENOMEM;
    size_t at=0;int e=0;
    while(!e && at<bytes) {
        size_t got=0,want=bytes-at;
        if(old->read(old->context,"ownership.ndp",(uint32_t)at,raw+at,want,&got) || !got || got>want) e=-EIO;
        else at+=got;
    }
    uint8_t extra,digest[32];size_t got=0;
    if(!e && (old->read(old->context,"ownership.ndp",(uint32_t)at,&extra,1,&got) || got)) e=-EILSEQ;
    if(!e) { sha256(raw,bytes,digest);if(memcmp(digest,old->manifest->ownership_hash,32)) e=-EILSEQ; }
    size_t n=e?0:ndp_reg_ledger_upgrade_bytes(raw,bytes);
    if(!e && !n) e=-EILSEQ;
    struct ndp_reg_ledger *l=e?NULL:malloc(n);
    if(!e && !l) e=-ENOMEM;
    if(!e && !ndp_reg_ledger_upgrade(raw,bytes,l,n)) e=-EILSEQ;
    free(raw);
    if(e) { free(l);return e; }
    *out=l;return 0;
}
int rb_ndp_prepare(struct rb_ndp_participant *p,const struct rb_ndp_package *next,
                   const struct rb_ndp_package *old,const uint8_t owner[32],
                   struct ndp_reg_plan **plan,char reason[160])
{
    if(!plan || !reason) return -EINVAL;
    *plan=NULL;reason[0]=0;
    int e=rb_ndp_validate(p);if(e) return e;
    uint8_t zero[32]={0};
    if(memcmp(p->prepared,zero,32)) return -EBUSY;
    if((!next && !old) || (next && (!next->manifest || !next->read)) ||
       (old && (!old->manifest || !old->read)) || !owner) return -EINVAL;
    if(next && old && memcmp(&next->manifest->device,&old->manifest->device,sizeof(struct ndp_device))) return -EINVAL;
    if(next && memcmp(next->manifest->ownership_hash,zero,32)) return -EINVAL;
    if(next && (e=dp_verify_staged_capture(next->manifest,next->read,next->context,next->capture,reason))) return e;
    struct ndp_reg_ledger *ledger=NULL;struct ndp_effect_view *effects=NULL,*unowned=NULL;
    if(old) {
        if(!ndp_verify(old->manifest,&old->manifest->device,old->read,old->context)) return -EILSEQ;
        if(memcmp(old->manifest->ownership_hash,zero,32)) {
            /* The ledger file is the one the manifest binds (its hash); its
             * claims must be declared by the manifest's effects. */
            e=read_ledger(old,&ledger);if(e) goto done;
            if(ledger->uid!=p->old_uid) { e=-ESTALE;goto done; }
            e=ndp_reg_declared(old->manifest,ledger);if(e) goto done;
        } else if(old->manifest->effect_count) { e=-EILSEQ;goto done; }
    }
    e=rb_ndp_validate(p);if(e) goto done;
    /* fx-ndis round 15 (lead decision 4): the declared effects as views,
     * values of any size the manifest holds (NDP_VALUE_MAX). */
    unsigned count=next?next->manifest->effect_count:0,unowned_count=0;
    if(count) {
        effects=calloc(count,sizeof(*effects));unowned=calloc(count,sizeof(*unowned));
        if(!effects || !unowned) { e=-ENOMEM;goto done; }
        for(unsigned i=0;!e && i<count;i++) if(!ndp_effect_at(next->manifest,i,&effects[i])) e=-EILSEQ;
    }
    /* fx-ndis round 27 (lead decision 1): the INF's class installation
     * ([ClassInstall32]) only when its class key does not exist yet, as
     * unowned changes; never the package's own. */
    p->class_apply=0;
    if(!e && count) {
        unsigned owned=0;int installed=1;
        e=ndp_reg_class_installed(&p->io,next->manifest,&installed);
        for(unsigned i=0;!e && i<count;i++) {
            if(!(effects[i].flags&NDP_REG_CLASS_INSTALL)) effects[owned++]=effects[i];
            else if(!installed) { unowned[unowned_count++]=effects[i];p->class_apply=1; }
        }
        count=owned;
    }
    /* fx-ndis round 14 (lead decision 5): a removal with its co-installers'
     * DIF_REMOVE record applies their global changes after the undo, as
     * unowned changes (never in the ledger). */
    const struct ndp_capture *removal=!next && old?old->capture:NULL;
    if(!e && removal) {
        struct ndc_layout l;
        if(removal->reserved!=NDC_REMOVAL || memcmp(removal->base_seal,old->manifest->seal,32) || !ndc_layout(removal,&l)) e=-EILSEQ;
        unowned_count=e?0:removal->effect_count;
        if(unowned_count && !(unowned=calloc(unowned_count,sizeof(*unowned)))) e=-ENOMEM;
        for(unsigned i=0;!e && i<unowned_count;i++) if(!ndc_effect_at(removal,i,&unowned[i])) e=-EILSEQ;
    }
    if(!e) e=ndp_reg_prepare_unowned(&p->io,p->subject.uid,owner,ledger,effects,count,unowned,unowned_count,plan);
    if(!e) e=rb_ndp_validate(p);
    if(!e) {
        memcpy(p->prepared,ndp_reg_plan_seal(*plan),32);
        p->next_manifest=next?next->manifest:NULL;p->old_manifest=old?old->manifest:NULL;
        if(next) memcpy(p->next_seal,next->manifest->seal,32);
        if(old) memcpy(p->old_seal,old->manifest->seal,32);
    }
 done:
    free(effects);free(unowned);free(ledger);
    if(e) { free(*plan);*plan=NULL; }
    return e;
}
int rb_ndp_apply(struct rb_ndp_participant *p,const struct ndp_reg_plan *plan,int forward)
{
    if(!p || !p->broker || p->broker->faulted || !ndp_reg_plan_valid(plan) ||
       ndp_reg_plan_ledger(plan)->uid!=p->subject.uid || !p->view.count || p->view.count>3 ||
       (forward!=0 && forward!=1)) return -EINVAL;
    int e=rb_ndp_validate(p);if(e) return e;
    uint8_t zero[32]={0};
    if(memcmp(p->prepared,zero,32) && memcmp(p->prepared,ndp_reg_plan_seal(plan),32)) return -ESTALE;
    struct wr_ndp_batch *batch=NULL;struct ndp_reg_io io;
    e=wr_ndp_stage(&p->view,&batch,&io);
    if(!e) e=ndp_reg_replay(&io,plan,forward);
    if(!e) e=rb_ndp_validate(p);
    unsigned hives[3];for(unsigned i=0;i<p->view.count;i++) hives[i]=p->view.roots[i].key->hive;
    if(!e) e=rb_registry_hive_step(p->broker,wr_ndp_publish,batch,hives,p->view.count);
    wr_ndp_drop(batch);return e;
}
void rb_ndp_checkpoint_drop(struct rb_ndp_checkpoint *c)
{
    if(!c) return;
    for(unsigned i=0;i<c->count;i++) {
        if(c->hives[i].image) memset(c->hives[i].image,0,c->hives[i].bytes);
        free(c->hives[i].image);
    }
    free(c->next);free(c->old);free(c->plan);
    memset(c,0,sizeof(*c));free(c);
}
int rb_ndp_capture(struct rb_ndp_participant *p,const struct ndp_reg_plan *plan,struct rb_ndp_checkpoint **out)
{
    if(!out) return -EINVAL;*out=NULL;
    int e=rb_ndp_validate(p);if(e) return e;
    if(!ndp_reg_plan_valid(plan) || memcmp(p->prepared,ndp_reg_plan_seal(plan),32)) return -ESTALE;
    if(!p->view.count || p->view.count>3) return -E2BIG;
    struct rb_ndp_checkpoint *c=calloc(1,sizeof(*c));if(!c) return -ENOMEM;
    c->subject=p->subject;c->previous=p->previous;c->plan=ndp_reg_plan_clone(plan);
    if(!c->plan) { e=-ENOMEM;goto fail; }
    if(p->next_manifest) {
        if(!ndp_manifest_valid(p->next_manifest) || memcmp(p->next_seal,p->next_manifest->seal,32)) { e=-ESTALE;goto fail; }
        c->flags|=NDS_NEXT;c->next=ndp_manifest_clone(p->next_manifest);if(!c->next) { e=-ENOMEM;goto fail; }
    }
    if(p->old_manifest) {
        if(!ndp_manifest_valid(p->old_manifest) || memcmp(p->old_seal,p->old_manifest->seal,32)) { e=-ESTALE;goto fail; }
        c->flags|=NDS_OLD;c->old=ndp_manifest_clone(p->old_manifest);if(!c->old) { e=-ENOMEM;goto fail; }
    }
    if(!c->flags) { e=-ESTALE;goto fail; }
    for(unsigned i=0;i<p->view.count;i++) {
        const struct wr_ndp_root *r=&p->view.roots[i];
        c->hives[i].root=r->root;c->hives[i].uid=r->uid;c->count=i+1;
        if(wr_ndp_baseline_image(p->view.server,r->key->hive,&c->hives[i].image,
                                 &c->hives[i].bytes,&c->hives[i].slot)!=1) { e=-ENOMEM;goto fail; }
    }
    e=rb_ndp_validate(p);if(e) goto fail;
    *out=c;return 0;
fail:
    rb_ndp_checkpoint_drop(c);return e;
}

struct store_reader {
    struct rb_ndp_store *store;
    uintptr_t lease;
    uint32_t lo,hi,which;
};
static int store_read(void *ctx,const char *name,uint32_t offset,void *out,size_t capacity,size_t *got)
{
    struct store_reader *s=ctx;*got=0;
    if(!capacity || !out || strlen(name)>=64) return -EINVAL;
    struct nds_request r={.version=1,.size=sizeof(r),.action=NDS_READ,.token_lo=s->lo,.token_hi=s->hi,
                          .which=s->which,.offset=offset,.bytes=capacity>NDS_PAGE?NDS_PAGE:(uint32_t)capacity};
    strcpy(r.name,name);uint32_t want=r.bytes;
    int e=s->store->call(s->store->context,s->lease,&r,NULL,NULL,NULL,out);
    if(!e && r.bytes>want) e=-EIO;
    if(!e) *got=r.bytes;return e;
}
static void upload_drop(struct rb_link *l)
{
    if(l->stage) { memset(l->stage,0,l->total);free(l->stage); }
    l->stage=NULL;l->root=l->total=l->received=0;l->expected=0;
}
/* execute: 0 diagnostic PREPARE, 1 EXECUTE, 2 co-installer CAPTURE. */
static int store_prepare(struct rb_broker *b,unsigned slot,const uint8_t *in,size_t n,uint8_t out[64],int execute)
{
    if(n<32 || rb_get32(in)!=1 || rb_get64(in+16) || rb_get64(in+24)) return -EINVAL;
    /* fx-ndis round 32: mode 2 reconfigures an installed component package
     * (its own files re-staged as an update whose capture starts from the
     * installed configuration); it is an installation everywhere else. */
    const unsigned mode=rb_get32(in+4);
    unsigned removing=mode==1;const int reconfigure=mode==2;uint32_t manifest_bytes=rb_get32(in+8),source_bytes=rb_get32(in+12);
    /* The counted root follows sources and occupies all remaining bytes. */
    if(mode>2 || manifest_bytes>NDP_MANIFEST_MAX || source_bytes>NDP_FILES*192 ||
       n<32u+manifest_bytes+source_bytes) return -EINVAL;
    size_t root_bytes=n-32-manifest_bytes-source_bytes;
    /* fx-ndis round 28: a removal names the devnode (struct ndp_removal).
     * Round 32: or the package itself (struct ndp_removal_v2), relayed as
     * uploaded; the kernel selects exactly what it names. */
    if(removing && manifest_bytes==sizeof(struct ndp_removal_v2)) {
        struct ndp_removal_v2 named;memcpy(&named,in+32,sizeof(named));
        if(!ndp_removal_v2_valid(&named)) return -EINVAL;
    }
    if(removing?((manifest_bytes!=sizeof(struct ndp_removal) && manifest_bytes!=sizeof(struct ndp_removal_v2)) ||
                 source_bytes || root_bytes || !ndp_removal_kind(rb_get32(in+32+sizeof(struct ndp_device)))):
       (!ndp_manifest_extent(manifest_bytes) ||
        !source_bytes || source_bytes%192 || root_bytes<2 || root_bytes>256)) return -EINVAL;
    const uint8_t *image=in+32,*sources=image+manifest_bytes;const char *root=(const char *)sources+source_bytes;
    /* fx-ndis round 30: a component (protocol, virtual miniport) is named by
     * the all-zero device, every other kind by a device (the kernel checks
     * the same). */
    if(removing) {
        static const uint8_t none[sizeof(struct ndp_device)];
        if(ndp_root_kind(rb_get32(in+32+sizeof(struct ndp_device)))!=!memcmp(image,none,sizeof(none))) return -EINVAL;
    }
    if(!removing && (root[0]!='/' || root[root_bytes-1] || memchr(root,0,root_bytes)!=(const void *)(root+root_bytes-1))) return -EINVAL;
    /* fx-ndis round 13: a package with device co-installers is staged as the
     * INF-only manifest for its capture, and executed only as that manifest
     * with this link's ended capture applied (dp_capture_apply). */
    const struct ndp_capture *capture=NULL;struct ndp_manifest *captured=NULL;
    /* fx-ndis round 14/15: a v9 record of its own length; the upload's
     * bytes are copied into an aligned record. */
    struct ndp_manifest *upload=NULL;
    if(!removing) {
        upload=calloc(1,manifest_bytes);
        if(!upload) return -ENOMEM;
        memcpy(upload,image,manifest_bytes);image=(const uint8_t *)upload;
    }
    if(!removing && upload->version==NDP_VERSION && upload->size==manifest_bytes) {
        static const uint8_t none[32];
        if(upload->helper_count) {
            if(memcmp(upload->capture_seal,none,32)) { free(upload);return -EINVAL; }   /* only the broker applies a capture */
            if(execute==1) {
                capture=rb_ndp_capture_take(b,slot,upload);if(!capture) { free(upload);return -EOPNOTSUPP; }
                char why[160];int e=dp_capture_apply_new(&captured,upload,capture,why);
                if(e) { free(upload);return e; }
                image=(const uint8_t *)captured;manifest_bytes=captured->size;
            }
        } else if(execute==2) { free(upload);return -EINVAL; }
    } else if(execute==2 && !removing) { free(upload);return -EINVAL; }
    struct nds_request r={.version=1,.size=sizeof(r),.action=NDS_OPEN,.flags=removing?NDS_REMOVE:0,
                          .manifest_bytes=manifest_bytes,.source_bytes=source_bytes,.root_bytes=(uint32_t)root_bytes};
    int e=b->ndp->call(b->ndp->context,b->links[slot].retained,&r,image,source_bytes?sources:NULL,root_bytes?root:NULL,NULL);
    free(upload);upload=NULL;
    if(e) { free(captured);return e; }
    /* Always close a successfully opened kernel snapshot, even if its metadata
     * or a subsequent allocation/read/identity/INF comparison refuses. */
    struct store_reader readers[2]={{b->ndp,b->links[slot].retained,r.token_lo,r.token_hi,0},
                                   {b->ndp,b->links[slot].retained,r.token_lo,r.token_hi,1}};
    struct ndp_manifest *next=NULL,*old=NULL;struct ndp_reg_plan *plan=NULL;
    struct rb_ndp_checkpoint *checkpoint=NULL;
    struct rb_ndp_participant participant={0};struct ndp_reg_ledger *ledger=NULL;uint32_t old_uid=0;
    struct rb_ndp_package old_package={0};
    if(!(r.token_lo|r.token_hi) || (r.flags&~(NDS_NEXT|NDS_OLD)) ||
       (removing?r.flags!=NDS_OLD:!(r.flags&NDS_NEXT))) { e=-EIO;goto done; }
    /* fx-ndis round 15: v9 records (an installed v1-v8 file converted);
     * the staged next package is a native v9 record (lead decision 3). */
    if(r.flags&NDS_NEXT) {
        int error=0;next=ndp_load_malloc("manifest.ndp",store_read,&readers[0],&error);
        if(!next) { e=error==-ENOMEM?-ENOMEM:-EILSEQ;goto done; }
        if(next->origin.version) { e=-EILSEQ;goto done; }
    }
    if(r.flags&NDS_OLD) {
        int error=0;old=ndp_load_malloc("manifest.ndp",store_read,&readers[1],&error);
        if(!old) { e=error==-ENOMEM?-ENOMEM:-EILSEQ;goto done; }
        uint8_t zero[32]={0};
        if(memcmp(old->ownership_hash,zero,32)) {
            old_package=(struct rb_ndp_package){old,store_read,&readers[1],NULL};
            e=read_ledger(&old_package,&ledger);if(e) goto done;old_uid=ledger->uid;
        }
        /* fx-ndis round 14 (lead decision 5): removing a package whose
         * installed CoInstallers32 lists co-installers needs their DIF_REMOVE
         * run (as SetupDiCallClassInstaller(DIF_REMOVE) precedes the removal
         * on Windows): EXECUTE takes this link's ended removal capture. */
        unsigned installed=0;
        for(unsigned i=0;removing && i<old->helper_count;i++) if(ndp_helper_phases(old,i)&NDP_HELPER_INSTALLED) installed++;
        if(installed && execute==1) {
            capture=rb_ndp_capture_take(b,slot,old);
            if(!capture || capture->reserved!=NDC_REMOVAL) { capture=NULL;e=-EOPNOTSUPP;goto done; }
        }
    }
    /* Round 32: a reconfiguration replaces the installed record of the same
     * component package. */
    if(reconfigure && (!old || !next || !ndp_root_kind(next->tail.kind) || strcmp(old->package,next->package) ||
                       old->tail.kind!=next->tail.kind)) { e=-EINVAL;goto done; }
    e=rb_ndp_open(b,slot,old_uid,&participant);if(e) goto done;
    if(participant.subject.uid!=r.uid) { e=-ESTALE;goto done; }
    struct rb_ndp_package np={next,store_read,&readers[0],removing?NULL:capture},op={old,store_read,&readers[1],removing?capture:NULL};
    /* Per-preparation identity is generated inside the trusted participant;
     * no uploaded ownership bytes are accepted. The outer BEGIN will retain it. */
    uint8_t owner[32],binding[44];
    memcpy(binding,next?next->seal:old->seal,32);rb_put32(binding+32,r.token_lo);rb_put32(binding+36,r.token_hi);rb_put32(binding+40,r.uid);
    sha256(binding,sizeof(binding),owner);char reason[160];
    e=rb_ndp_prepare(&participant,next?&np:NULL,old?&op:NULL,owner,&plan,reason);
    if(!e && execute==2) { e=rb_ndp_capture_build_from(b,slot,&participant,removing?old:next,plan,removing,reconfigure?old:NULL,out);goto done; }
    if(!e) e=rb_ndp_capture(&participant,plan,&checkpoint);
    if(!e && execute) e=rb_ndp_execute(&participant,b->ndp,r.token_lo,r.token_hi,checkpoint);
    if(!e) {
        memset(out,0,64);rb_put32(out,1);rb_put32(out+4,r.flags);
        rb_put32(out+8,next?next->effect_count:0);rb_put32(out+12,old?old->effect_count:0);
        rb_put32(out+16,plan->count);rb_put32(out+20,ndp_reg_plan_ledger(plan)->count);memcpy(out+32,ndp_reg_plan_seal(plan),32);
    }
done:
    rb_ndp_checkpoint_drop(checkpoint);rb_ndp_close(&participant);free(ledger);free(plan);free(old);free(next);
    struct nds_request close={.version=1,.size=sizeof(close),.action=NDS_CLOSE,.token_lo=r.token_lo,.token_hi=r.token_hi};
    int closed=b->ndp->call(b->ndp->context,b->links[slot].retained,&close,NULL,NULL,NULL,NULL);
    /* The capture applies to one EXECUTE, whatever its outcome. */
    free(captured);if(capture) rb_ndp_capture_abort(b,slot);
    if(execute==2 && !e && closed) rb_ndp_capture_abort(b,slot);
    return e?e:closed;
}
int rb_ndp_capture_begin(struct rb_broker *b,unsigned slot,const uint8_t *in,size_t n,uint8_t out[64])
{ return store_prepare(b,slot,in,n,out,2); }
int rb_ndp_exchange(struct rb_broker *b,unsigned slot,unsigned op,const uint8_t *in,size_t n,
                     uint8_t *out,size_t cap,size_t *used)
{
    if(!b || slot>=RB_LINK_MAX || !b->ndp || !b->ndp->call || !in || n<32 || n>RB_BODY_MAX ||
       rb_get32(in)!=1 || rb_get64(in+16) || rb_get64(in+24) || cap<64) return -EINVAL;
    struct rb_link *l=&b->links[slot];struct rb_identity c={0};
    int e=b->authority.inspect(b->authority.context,l->retained,&c);if(e) return e;
    if(!privileged(&c) || !same_profile(&c,&l->identity) || c.session!=l->identity.session ||
       c.process_generation!=l->identity.process_generation || c.role!=l->identity.role) return -EACCES;
    uint32_t total=rb_get32(in+4),offset=rb_get32(in+8),bytes=rb_get32(in+12);
    if(op==RB_NDP_CAPTURE_END || op==RB_NDP_CAPTURE_ABORT) {
        if(n!=32 || total || offset || bytes || l->stage) return -EINVAL;
        if(op==RB_NDP_CAPTURE_ABORT) { rb_ndp_capture_abort(b,slot);memset(out,0,64);rb_put32(out,1);*used=64;return 0; }
        e=rb_ndp_capture_end(b,slot,out);if(!e) *used=64;return e;
    }
    if(op==RB_NDP_BEGIN) {
        if(n!=32 || offset || bytes || total<64 || total>32+NDP_MANIFEST_MAX+NDP_FILES*192+256) return -EINVAL;
        if(l->stage || l->reply || l->snapshot) return -EBUSY;
        l->stage=malloc(total);if(!l->stage) return -ENOMEM;
        l->total=total;l->root=RB_NDP_STAGE;l->received=0;
    } else {
        if(!l->stage || l->root!=RB_NDP_STAGE || total!=l->total) return -EINVAL;
        if(op==RB_NDP_ABORT) {
            if(n!=32 || offset || bytes) return -EINVAL;upload_drop(l);
        } else if(op==RB_NDP_PART) {
            if(!bytes || n!=32u+bytes || offset!=l->received || bytes>l->total-l->received) return -EINVAL;
            memcpy(l->stage+l->received,in+32,bytes);l->received+=bytes;
        } else if(op==RB_NDP_PREPARE || op==RB_NDP_EXECUTE || op==RB_NDP_CAPTURE) {
            if(n!=32 || offset || bytes || l->received!=l->total) return -EINVAL;
            e=store_prepare(b,slot,l->stage,l->total,out,op==RB_NDP_EXECUTE?1:op==RB_NDP_CAPTURE?2:0);upload_drop(l);
            if(!e) *used=64;return e;
        } else return -EOPNOTSUPP;
    }
    memset(out,0,64);rb_put32(out,1);*used=64;return 0;
}
