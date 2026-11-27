/* Real SYSTEM broker, hive tree and slot writer; authored INF effects only.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "apps/registry/driver_pack.h"
#include "apps/control/driver_pack.h"
#include "sdk/private/system_ansi.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *__real_malloc(size_t);void *__real_calloc(size_t,size_t);void *__real_realloc(void *,size_t);void __real_free(void *);
static unsigned allocation,fail_allocation;static int in_publish;
static void *tracked[131072];static size_t live_allocations;
static unsigned bucket(void *p) { return (unsigned)(((uintptr_t)p>>4)*0x9e3779b1u)&131071u; }
static void remember(void *p) { if(!p) return;unsigned at=bucket(p);for(unsigned i=0;i<131072;i++,at=(at+1)&131071u) if(!tracked[at] || tracked[at]==(void *)1) { tracked[at]=p;live_allocations++;return; }abort(); }
static void forget(void *p) { if(!p) return;unsigned at=bucket(p);for(unsigned i=0;i<131072;i++,at=(at+1)&131071u) if(tracked[at]==p) { tracked[at]=(void *)1;live_allocations--;return; }abort(); }
static int fails(void) { assert(!in_publish);return ++allocation==fail_allocation; }
void *__wrap_malloc(size_t n) { void *p=fails()?NULL:__real_malloc(n);remember(p);return p; }
void *__wrap_calloc(size_t n,size_t size) { void *p=fails()?NULL:__real_calloc(n,size);remember(p);return p; }
void *__wrap_realloc(void *old,size_t n) { if(fails()) return NULL;void *p=__real_realloc(old,n);if(p) { forget(old);remember(p); }return p; }
void __wrap_free(void *p) { forget(p);__real_free(p); }
char *__wrap_strdup(const char *s) { size_t n=strlen(s)+1;char *p=__wrap_malloc(n);if(p) memcpy(p,s,n);return p; }

#define FILES 40
struct file { char name[192];uint8_t *data;size_t size; };
static struct file files[FILES];
static unsigned io_step,io_fail,barrier_begin,barrier_end;static int barrier_fail;
int rb_cache_barrier(int begin) { if(begin) { barrier_begin++;return 0; }barrier_end++;return barrier_fail?-EIO:0; }
static struct file *file(const char *name,int create)
{
    for(unsigned i=0;i<FILES;i++) if(!strcmp(files[i].name,name)) return &files[i];
    if(create) for(unsigned i=0;i<FILES;i++) if(!files[i].name[0]) { assert(strlen(name)<sizeof(files[i].name));strcpy(files[i].name,name);return &files[i]; }
    return NULL;
}
static int read_file(void *ctx,const char *name,uint8_t **out,size_t *n)
{ (void)ctx;struct file *f=file(name,0);if(!f) return 0;*out=malloc(f->size?f->size:1);if(!*out) return -1;memcpy(*out,f->data,f->size);*n=f->size;return 1; }
static int write_file(void *ctx,const char *name,const void *data,size_t n)
{
    (void)ctx;if(++io_step==io_fail) return -1;struct file *f=file(name,1);assert(f);
    uint8_t *p=malloc(n?n:1);if(!p) return -1;memcpy(p,data,n);free(f->data);f->data=p;f->size=n;return 0;
}
static int patch_file(void *ctx,const char *name,size_t at,const void *data,size_t n)
{
    (void)ctx;if(++io_step==io_fail) return -1;struct file *f=file(name,0);if(!f || at>f->size) return -1;
    if(at+n>f->size) { uint8_t *p=realloc(f->data,at+n);if(!p) return -1;f->data=p;f->size=at+n; }
    memcpy(f->data+at,data,n);return 0;
}
static int sync_file(void *ctx,const char *name) { (void)ctx;(void)name;return ++io_step==io_fail?-1:0; }
static void log_file(void *ctx,const char *line) { (void)ctx;fprintf(stderr,"%s\n",line); }
static struct rb_identity peers[2];static unsigned references;
static int role(void *ctx) { (void)ctx;return 0; }
static int retain(void *ctx,uintptr_t lease) { (void)ctx;(void)lease;references++;return 0; }
static void release(void *ctx,uintptr_t lease) { (void)ctx;(void)lease;assert(references);references--; }
static int inspect(void *ctx,uintptr_t lease,struct rb_identity *out)
{ (void)ctx;if(lease<1 || lease>2) return -ESRCH;*out=peers[lease-1];return 0; }
static int account(void *ctx,uint32_t uid,struct rb_identity *out,int *enabled)
{ (void)ctx;for(unsigned i=0;i<2;i++) if(peers[i].uid==uid) { *out=peers[i];*enabled=1;return 0; }return -ENOENT; }
static int storage_read(void *ctx,unsigned root,char **out,size_t *n) { (void)ctx;(void)root;(void)out;(void)n;return -EOPNOTSUPP; }
static int storage_write(void *ctx,unsigned root,const char *data,size_t n,uint64_t generation)
{ (void)ctx;(void)root;(void)data;(void)n;(void)generation;return -EOPNOTSUPP; }
static struct wr_server server;static struct rb_broker broker;static unsigned slots[2];
static void start(void)
{
    struct wr_io io={NULL,read_file,write_file,patch_file,sync_file,log_file};assert(wr_init_secure(&server,&io,0));
    struct rb_authority a={.registry_role=role,.retain=retain,.release=release,.inspect=inspect,.account=account};
    struct rb_storage storage={.read=storage_read,.write=storage_write};assert(!rb_init(&broker,&a,&storage,&server));
    for(unsigned i=0;i<2;i++) assert(!rb_connect(&broker,i+1,&slots[i]));
}
static void stop(void) { rb_destroy(&broker);wr_destroy(&server);assert(!references); }
static struct ndp_reg_effect effect(unsigned root,const char *key,const char *name,const char *text)
{
    struct ndp_reg_effect e={.root=root,.operation=NDP_REG_SET,.line=1};
    strcpy(e.inf,"model.inf");strcpy(e.section,"Add.Model");strcpy(e.value.key,key);strcpy(e.value.name,name);
    e.value.type=NDP_STRING;e.value.bytes=(uint32_t)strlen(text)+1;memcpy(e.value.data,text,e.value.bytes);return e;
}
static struct ndp_reg_object object(const struct ndp_reg_effect *e,uint32_t uid)
{ struct ndp_reg_object o;assert(!ndp_reg_identity(e,uid,&o));return o; }
static void state(struct rb_ndp_participant *p,const struct ndp_reg_effect *e,uint32_t uid,const char *text,const uint8_t *owner)
{
    struct ndp_reg_object o=object(e,uid);struct ndp_reg_state s;assert(!p->io.read(p->io.ctx,&o,&s));
    if(!text) { assert(!s.present);return; }
    uint8_t zero[32]={0};assert(s.present && s.type==NDP_STRING && !strcmp((char *)s.data,text) && !memcmp(s.owner,owner?owner:zero,32));
}
static void put_string(struct wr_key *k,const char *name,const char *text)
{
    uint8_t wide[512];size_t produced,required;
    assert(ciuki_ansi_to_utf16(1252,text,strlen(text)+1,wide,sizeof(wide),&produced,&required)==CIUKI_ANSI_OK);
    assert(!wr_put(&server,k,name,NDP_STRING,wide,(uint32_t)produced));
}
static const uint8_t owner[32]={1},other[32]={2};
static void snapshot_files(struct file out[FILES])
{
    for(unsigned i=0;i<FILES;i++) { out[i]=files[i];out[i].data=malloc(files[i].size?files[i].size:1);assert(out[i].data);if(files[i].size) memcpy(out[i].data,files[i].data,files[i].size); }
}
static void restore_files(const struct file in[FILES])
{
    for(unsigned i=0;i<FILES;i++) { free(files[i].data);files[i]=in[i];files[i].data=malloc(in[i].size?in[i].size:1);assert(files[i].data);if(in[i].size) memcpy(files[i].data,in[i].data,in[i].size); }
}
static void allocation_cuts(const struct ndp_reg_effect *effects)
{
    /* Minimal real tree for exhaustive allocation injection. Default hives
     * are exercised by the independent broker/reopen cases below. */
    struct wr_server s={0};s.mount_count=2;s.mounts=calloc(2,sizeof(*s.mounts));assert(s.mounts);s.mounts[1].used=1;
    s.roots[0]=wr_add_key(&s,NULL,"HKLM",0);s.roots[1]=wr_add_key(&s,NULL,"HKU",1);assert(s.roots[0] && s.roots[1]);
    struct wr_key *user=wr_add_key(&s,s.roots[1],"S-1-5-21-1-2-3-100",5);assert(user);s.ownership_active=1;
    struct wr_ndp_view view={.server=&s,.count=2,.roots={{NDP_HKLM,0,s.roots[0]},{NDP_HKCU,100,user}}};
    struct ndp_reg_io live;assert(!wr_ndp_io(&view,&live));
    struct ndp_reg_plan *plan=calloc(1,sizeof(*plan));assert(plan);assert(!ndp_reg_prepare(&live,100,owner,NULL,effects,3,plan));
    size_t before=live_allocations;unsigned attempts=0;
    for(unsigned cut=1;;cut++) {
        allocation=0;fail_allocation=cut;struct wr_ndp_batch *batch=NULL;struct ndp_reg_io io;
        int e=wr_ndp_stage(&view,&batch,&io);if(!e) e=ndp_reg_replay(&io,plan,1);
        fail_allocation=0;attempts=allocation;
        if(e && batch) assert(wr_ndp_publish(batch,&s)==e);
        wr_ndp_drop(batch);
        assert(live_allocations==before);
        struct ndp_reg_object o=object(&effects[0],0);struct ndp_reg_state state_;assert(!live.read(live.ctx,&o,&state_) && !state_.present);
        if(!e) break;
        assert(e==-ENOMEM || e==-EIO);assert(cut<1000);
    }
    free(plan);wr_destroy(&s);printf("PASS live participant allocation cuts: %u\n",attempts);
}
static const char staged_model[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=1,1\n"
    "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nAdapter=Card,PCI\\VEN_1234&DEV_5678\n"
    "[Card.NTx86]\nInclude=shared.inf\nNeeds=Shared\nCopyFiles=@mini.sys\nAddReg=Global,Private\n"
    "[Card.NTx86.Services]\nAddService=Model,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n"
    "[Global]\nHKLM,Software\\StagedModel,Machine,0,declared\nHKCU,Software\\StagedModel,Personal,0,private\n"
    "HKCR,StagedModel.File,,0,association\n[Private]\nHKR,,Count,0x10001,7\n";
static const char staged_shared[]="[Shared]\nAddReg=SharedReg\n[SharedReg]\nHKLM,Software\\StagedModel,Shared,0,included\n";
static const uint8_t staged_binary[]={0x4d,0x5a,1,2,3};
struct staged_package {
    struct ndp_manifest manifest;
    const struct ndp_reg_ledger *ledger;
    unsigned bad,mutate;
};
static int staged_bytes(const char *name,const uint8_t **data,size_t *n)
{
    if(!strcmp(name,"model.inf")) { *data=(const uint8_t *)staged_model;*n=sizeof(staged_model)-1; }
    else if(!strcmp(name,"shared.inf")) { *data=(const uint8_t *)staged_shared;*n=sizeof(staged_shared)-1; }
    else if(!strcmp(name,"mini.sys")) { *data=staged_binary;*n=sizeof(staged_binary); }
    else return -ENOENT;
    return 0;
}
static int staged_fetch(void *ctx,const char *name,uint8_t **out,size_t *n)
{
    (void)ctx;const uint8_t *data;int e=staged_bytes(name,&data,n);if(e) return e;
    *out=malloc(*n);if(!*out) return -ENOMEM;memcpy(*out,data,*n);return 0;
}
static int staged_read(void *ctx,const char *name,uint32_t offset,void *out,size_t cap,size_t *got)
{
    struct staged_package *s=ctx;const uint8_t *data;size_t n;
    if(s->mutate) { peers[0].account_generation++;s->mutate=0; }
    *got=0;
    if(!strcmp(name,"registry.ndp")) { data=(const uint8_t *)s->manifest.parameters;n=s->manifest.parameter_count*sizeof(s->manifest.parameters[0]); }
    else if(!strcmp(name,"ownership.ndp")) {
        if(!s->ledger) return -ENOENT;data=(const uint8_t *)s->ledger;n=sizeof(*s->ledger);
    } else if(staged_bytes(name,&data,&n)) return -ENOENT;
    if(s->bad==1 && !strcmp(name,"shared.inf")) return -ENOENT;
    if(s->bad==2 && !strcmp(name,"mini.sys") && offset==n) { assert(cap);*(uint8_t *)out=0;*got=1;return 0; }
    if(s->bad==3) { *got=cap+1;return 0; }
    if(offset>=n) return 0;
    n-=offset;if(n>cap) n=cap;if(n>31) n=31;memcpy(out,data+offset,n);*got=n;return 0;
}
/* Kernel transport is the only mock in these broker-wire cases. H16 separately
 * exercises the production syscall, store lock and FAT snapshot handles. */
static struct staged_package *wire_next,*wire_old;
static unsigned store_opens,store_closes,store_reads,store_fail_read,store_bad;
static int store_active,store_fail_close;
static int wire_store(void *ctx,uintptr_t lease,struct nds_request *r,const void *manifest_,const void *sources_,const char *root,void *out)
{
    (void)ctx;assert(lease==1 || lease==2);
    if(r->action==NDS_OPEN) {
        assert(!store_active && manifest_);store_opens++;store_reads=0;store_active=1;
        if(r->flags==NDS_REMOVE) { assert(wire_old && !wire_next && !sources_ && !root); }
        else { assert(wire_next && sources_ && !strcmp(root,"/media/driver"));assert(!memcmp(manifest_,&wire_next->manifest,r->manifest_bytes)); }
        r->token_lo=31;r->token_hi=1;r->uid=peers[lease-1].uid;
        r->flags=(wire_next?NDS_NEXT:0)|(wire_old?NDS_OLD:0);
        if(store_bad==1) r->uid++;
        if(store_bad==2) r->flags|=8;
        return 0;
    }
    assert(store_active && r->token_lo==31 && r->token_hi==1);
    if(r->action==NDS_CLOSE) { store_closes++;store_active=0;return store_fail_close?-EIO:0; }
    assert(r->action==NDS_READ && r->bytes<=NDS_PAGE);
    if(++store_reads==store_fail_read) return -EIO;
    struct staged_package *s=r->which?wire_old:wire_next;assert(s);
    if(!strcmp(r->name,"manifest.ndp")) {
        assert(r->offset<=s->manifest.size);size_t n=s->manifest.size-r->offset;if(n>r->bytes) n=r->bytes;
        memcpy(out,(uint8_t *)&s->manifest+r->offset,n);r->bytes=(uint32_t)n;return 0;
    }
    size_t got=0;int e=staged_read(s,r->name,r->offset,out,r->bytes,&got);r->bytes=(uint32_t)got;return e;
}
static int upload(unsigned slot,unsigned op,uint32_t total,uint32_t offset,const void *data,uint32_t bytes,uint8_t out[64])
{
    uint8_t message[RB_BODY_MAX]={0};assert(bytes<=sizeof(message)-32);rb_put32(message,1);rb_put32(message+4,total);
    rb_put32(message+8,offset);rb_put32(message+12,bytes);if(bytes) memcpy(message+32,data,bytes);
    size_t used=0;int e=rb_exchange(&broker,slot,op,message,32+bytes,out,64,&used);assert(used==(e?0:64));return e;
}
static int wire_prepare(unsigned slot,const uint8_t *input,size_t n,uint8_t out[64])
{
    int e=upload(slot,RB_NDP_BEGIN,(uint32_t)n,0,NULL,0,out);if(e) return e;
    for(uint32_t at=0;at<n;) {
        uint32_t bytes=(uint32_t)n-at;if(bytes>RB_BODY_MAX-32) bytes=RB_BODY_MAX-32;
        e=upload(slot,RB_NDP_PART,(uint32_t)n,at,input+at,bytes,out);if(e) return e;at+=bytes;
    }
    return upload(slot,RB_NDP_PREPARE,(uint32_t)n,0,NULL,0,out);
}
struct baseline_reader { const uint8_t *image;size_t bytes;const char *name; };
static int baseline_read(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    struct baseline_reader *r=ctx;if(strcmp(name,r->name)) return 0;
    *out=malloc(r->bytes);if(!*out) return -1;memcpy(*out,r->image,r->bytes);*bytes=r->bytes;return 1;
}
static void first_profile_baselines(struct rb_ndp_participant *p,const struct ndp_reg_plan *plan)
{
    struct rb_ndp_checkpoint *c=NULL;unsigned dirty[3];
    for(unsigned i=0;i<p->view.count;i++) {
        const struct wr_ndp_root *r=&p->view.roots[i];
        uint32_t preference=0x10203040u+i;
        assert(!wr_put(&server,r->key,"CheckpointForeign",4,&preference,4));
        struct wr_hive *h=wr_hive_at(&server,r->key->hive);assert(h && !h->sequence);
        dirty[i]=h->dirty;h->dirty=0; /* unchanged, unpersisted template state */
        uint8_t *image=NULL;size_t bytes=0;unsigned slot=0;
        assert(!wr_hive_image(&server,r->key->hive,&image,&bytes,&slot) && !image);
    }
    unsigned before_io=io_step;
    assert(!rb_ndp_capture(p,plan,&c) && c->count==p->view.count);
    assert(!memcmp(&c->plan,plan,sizeof(*plan)) && c->subject.uid==p->subject.uid && io_step==before_io);
    for(unsigned i=0;i<c->count;i++) {
        assert(c->hives[i].bytes>40 && !c->hives[i].slot && rb_get64(c->hives[i].image+12)==1);
        unsigned h=c->hives[i].root==NDP_HKLM?0:1;
        struct baseline_reader reader={c->hives[i].image,c->hives[i].bytes,h?"USER.CRG.0":"SYSTEM.CRG.0"};
        struct wr_server restored={0};restored.io=(struct wr_io){&reader,baseline_read,write_file,patch_file,sync_file,log_file};
        assert(wr_load_hive(&restored,h));unsigned found=0;
        for(struct wr_key *k=restored.keys;k;k=k->next) for(struct wr_value *v=k->values;v;v=v->next)
            if(!strcmp(v->name,"CheckpointForeign")) {
                assert(v->type==4 && v->bytes==4 && rb_get32(v->data)==0x10203040u+i);found++;
            }
        assert(found==1);wr_destroy(&restored);
        c->hives[i].image[36]=1;restored.io=(struct wr_io){&reader,baseline_read,write_file,patch_file,sync_file,log_file};
        assert(!wr_load_hive(&restored,h));wr_destroy(&restored);c->hives[i].image[36]=0;
        assert(!wr_hive_at(&server,p->view.roots[i].key->hive)->dirty);
    }
    rb_ndp_checkpoint_drop(c);c=NULL;
    unsigned cuts=0;
    for(unsigned cut=1;;cut++) {
        size_t live=live_allocations;allocation=0;fail_allocation=cut;
        int e=rb_ndp_capture(p,plan,&c);fail_allocation=0;
        if(!e) { rb_ndp_checkpoint_drop(c);c=NULL;cuts=cut-1;break; }
        assert(e==-ENOMEM && !c && live_allocations==live && cut<100);
    }
    assert(io_step==before_io);
    struct rb_identity saved=peers[0];peers[0].account_generation++;
    assert(rb_ndp_capture(p,plan,&c)==-ESTALE && !c);peers[0]=saved;
    for(unsigned i=0;i<p->view.count;i++) wr_hive_at(&server,p->view.roots[i].key->hive)->dirty=dirty[i];
    printf("PASS complete first-profile baseline capture: clean sequence zero, foreign preferences, CRG reopen/corruption, %u allocation cuts, no disk writes\n",cuts);
}
static void wire_preparation(struct staged_package *s)
{
    struct rb_ndp_store binding={NULL,wire_store};broker.ndp=&binding;wire_next=s;wire_old=NULL;
    const char root[]="/media/driver";
    size_t n=32+sizeof(s->manifest)+s->manifest.file_count*192+sizeof(root);
    uint8_t *input=calloc(1,n),out[64];assert(input);
    rb_put32(input,1);rb_put32(input+8,sizeof(s->manifest));rb_put32(input+12,s->manifest.file_count*192);
    memcpy(input+32,&s->manifest,sizeof(s->manifest));
    for(unsigned i=0;i<s->manifest.file_count;i++) strcpy((char *)input+32+sizeof(s->manifest)+i*192,s->manifest.files[i].name);
    memcpy(input+n-sizeof(root),root,sizeof(root));
    assert(!wire_prepare(slots[0],input,n,out));assert(rb_get32(out)==1 && rb_get32(out+8)==s->manifest.effect_count && rb_get32(out+16));
    assert(store_opens==store_closes && !store_active && !broker.busy && !broker.links[slots[0]].stage);
    unsigned reads=store_reads;
    struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    struct ndp_reg_effect e=effect(NDP_HKLM,"Software\\StagedModel","Machine","declared");state(&p,&e,0,NULL,NULL);rb_ndp_close(&p);
    for(unsigned i=1;i<=reads;i++) {
        store_fail_read=i;assert(wire_prepare(slots[0],input,n,out));assert(!store_active && store_opens==store_closes);
    }
    store_fail_read=0;
    for(store_bad=1;store_bad<=2;store_bad++) { assert(wire_prepare(slots[0],input,n,out));assert(!store_active && store_opens==store_closes); }
    store_bad=0;store_fail_close=1;assert(wire_prepare(slots[0],input,n,out)==-EIO);store_fail_close=0;
    struct ndp_manifest saved=s->manifest;s->manifest.effects[0].value.data[0]^=1;ndp_seal(&s->manifest);
    memcpy(input+32,&s->manifest,sizeof(s->manifest));assert(wire_prepare(slots[0],input,n,out));s->manifest=saved;memcpy(input+32,&saved,sizeof(saved));
    unsigned cuts=0;
    for(unsigned cut=1;;cut++) {
        allocation=0;fail_allocation=cut;int result=wire_prepare(slots[0],input,n,out);fail_allocation=0;cuts=allocation;
        assert(!store_active && store_opens==store_closes && !broker.busy && !broker.links[slots[0]].stage);
        if(!result) break;assert(cut<1000);
    }
    /* A native/v1 installed package contributes no global claims; kernel
     * selection supplies it for both update and removal, including another admin. */
    struct staged_package *old=calloc(1,sizeof(*old));assert(old);*old=*s;old->manifest.version=1;old->manifest.size=NDP_V1_BYTES;
    old->manifest.effect_count=0;memset(old->manifest.effects,0,sizeof(old->manifest.effects));ndp_seal(&old->manifest);wire_old=old;
    assert(!wire_prepare(slots[1],input,n,out));assert(rb_get32(out+4)==(NDS_NEXT|NDS_OLD));
    wire_next=NULL;uint8_t removal[64]={0};rb_put32(removal,1);rb_put32(removal+4,1);rb_put32(removal+8,32);memcpy(removal+32,&old->manifest.device,32);
    assert(!wire_prepare(slots[1],removal,sizeof(removal),out));assert(rb_get32(out+4)==NDS_OLD && !rb_get32(out+16));
    free(old);wire_old=NULL;wire_next=s;
    /* Upload extents, wrong operation, a second begin, and short COMMIT all
     * refuse before the kernel is called, retaining an explicit abort route. */
    unsigned opens=store_opens;
    assert(upload(slots[0],RB_NDP_BEGIN,(uint32_t)n+1000000,0,NULL,0,out)==-EINVAL);
    assert(!upload(slots[0],RB_NDP_BEGIN,(uint32_t)n,0,NULL,0,out));
    assert(upload(slots[0],RB_NDP_BEGIN,(uint32_t)n,0,NULL,0,out)==-EBUSY);
    assert(upload(slots[0],RB_NDP_PART,(uint32_t)n,1,input,32,out)==-EINVAL);
    size_t used=0;assert(rb_exchange(&broker,slots[0],RB_MACHINE_ID,NULL,0,out,64,&used)==-EBUSY);
    assert(upload(slots[0],RB_NDP_PREPARE,(uint32_t)n,0,NULL,0,out)==-EINVAL);
    assert(!upload(slots[0],RB_NDP_ABORT,(uint32_t)n,0,NULL,0,out));assert(store_opens==opens);
    struct rb_identity identity=peers[0];peers[0].group_count=0;assert(wire_prepare(slots[0],input,n,out));peers[0]=identity;
    assert(store_opens==opens);broker.ndp=NULL;free(input);
    printf("PASS authenticated store RPC: %u read failures, %u allocation cuts, metadata/INF refusal, v1 update/removal, upload isolation\n",reads,cuts);
}
static void verified_preparation(void)
{
    struct staged_package *s=calloc(1,sizeof(*s)),*old=calloc(1,sizeof(*old));assert(s && old);
    struct dp_plan *parsed=malloc(sizeof(*parsed));struct ndp_reg_plan *plan=malloc(sizeof(*plan)),*alternate=malloc(sizeof(*alternate));
    struct ndp_reg_ledger *ledger=malloc(sizeof(*ledger));assert(parsed && plan && alternate && ledger);
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};char reason[160];
    assert(!dp_parse(parsed,"model.inf",&d,2,staged_fetch,NULL,reason));s->manifest=parsed->manifest;
    for(unsigned i=0;i<s->manifest.file_count;i++) {
        const uint8_t *data;size_t n;assert(!staged_bytes(s->manifest.files[i].name,&data,&n));
        s->manifest.files[i].bytes=(uint32_t)n;sha256(data,n,s->manifest.files[i].hash);
    }
    ndp_seal(&s->manifest);assert(ndp_manifest_valid(&s->manifest));
    struct rb_ndp_package candidate={&s->manifest,staged_read,s},previous={&old->manifest,staged_read,old};
    start();wire_preparation(s);struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    assert(!rb_ndp_prepare(&p,&candidate,NULL,owner,plan,reason));assert(ndp_reg_plan_valid(plan));
    first_profile_baselines(&p,plan);
    struct ndp_reg_effect e=effect(NDP_HKLM,"Software\\StagedModel","Machine","declared");state(&p,&e,0,NULL,NULL);
    assert(rb_ndp_prepare(&p,&candidate,NULL,owner,alternate,reason)==-EBUSY);
    assert(!ndp_reg_prepare(&p.io,100,owner,NULL,&e,1,alternate));assert(rb_ndp_apply(&p,alternate,1)==-ESTALE);
    /* A seal is an integrity checksum, not INF authority: every edited field
     * below is resealed and must still fail before changing the live hive. */
    rb_ndp_close(&p);struct ndp_manifest *saved=malloc(sizeof(*saved));assert(saved);*saved=s->manifest;
    for(unsigned edit=0;edit<10;edit++) {
        s->manifest=*saved;
        switch(edit) {
        case 0: s->manifest.effects[0].value.data[0]^=1;break;
        case 1: s->manifest.effects[0].line++;break;
        case 2: strcpy(s->manifest.effects[0].section,"Unselected");break;
        case 3: s->manifest.effects[0].root=NDP_HKCU;break;
        case 4: s->manifest.effects[0].flags=NDP_REG_NOCLOBBER;break;
        case 5: s->manifest.parameters[0].data[0]^=1;break;
        case 6: strcpy(s->manifest.name,"Invented adapter");break;
        case 7: strcpy(s->manifest.install,"Unselected");break;
        case 8: s->manifest.effect_count--;break;
        case 9: s->manifest.files[5].name[0]='x';break; /* undeclared unused bytes */
        }
        ndp_seal(&s->manifest);assert(ndp_manifest_valid(&s->manifest));
        assert(!rb_ndp_open(&broker,slots[0],0,&p));
        assert(rb_ndp_prepare(&p,&candidate,NULL,owner,plan,reason));assert(!ndp_reg_plan_valid(plan));state(&p,&e,0,NULL,NULL);rb_ndp_close(&p);
    }
    s->manifest=*saved;
    for(s->bad=1;s->bad<=3;s->bad++) {
        assert(!rb_ndp_open(&broker,slots[0],0,&p));assert(rb_ndp_prepare(&p,&candidate,NULL,owner,plan,reason));
        assert(!ndp_reg_plan_valid(plan));rb_ndp_close(&p);
    }
    s->bad=0;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    unsigned cuts=0;size_t before=live_allocations;
    for(unsigned cut=1;;cut++) {
        allocation=0;fail_allocation=cut;int result=rb_ndp_prepare(&p,&candidate,NULL,owner,plan,reason);
        fail_allocation=0;cuts=allocation;assert(live_allocations==before);
        if(!result) break;
        assert(!ndp_reg_plan_valid(plan));state(&p,&e,0,NULL,NULL);assert(cut<1000);
    }
    rb_ndp_close(&p);
    printf("PASS staged-INF verification: 10 resealed forgeries, 3 reader failures, %u allocation cuts\n",cuts);
    /* Profile/account/process changes invalidate a retained participant even
     * when the broker's optional cheap live-link check would accept the link. */
    struct rb_identity identity=peers[0];
    for(unsigned change=0;change<7;change++) {
        assert(!rb_ndp_open(&broker,slots[0],0,&p));
        switch(change) {
        case 0: peers[0].account_generation++;break;
        case 1: strcpy(peers[0].profile,"/Windows/Profiles/changed");break;
        case 2: peers[0].session++;break;
        case 3: peers[0].process_generation++;break;
        case 4: peers[0].volume++;break;
        case 5: peers[0].machine_sid[0]++;break;
        case 6: peers[0].group_count=0;break;
        }
        assert(rb_ndp_prepare(&p,&candidate,NULL,owner,plan,reason)==-ESTALE);assert(!ndp_reg_plan_valid(plan));
        peers[0]=identity;rb_ndp_close(&p);
    }
    assert(!rb_ndp_open(&broker,slots[0],0,&p));s->mutate=1;
    assert(rb_ndp_prepare(&p,&candidate,NULL,owner,plan,reason)==-ESTALE);assert(!ndp_reg_plan_valid(plan));peers[0]=identity;rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[0],0,&p));assert(!rb_ndp_prepare(&p,&candidate,NULL,owner,plan,reason));
    assert(!rb_ndp_apply(&p,plan,1));*ledger=plan->owned;*old=*s;old->ledger=ledger;
    assert(!ndp_reg_bind(&old->manifest,ledger));rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[1],100,&p));assert(!rb_ndp_prepare(&p,&candidate,&previous,other,plan,reason));
    struct rb_ndp_checkpoint *checkpoint=NULL;assert(!rb_ndp_capture(&p,plan,&checkpoint));
    assert(checkpoint->count==3 && checkpoint->subject.uid==101 && checkpoint->previous.uid==100);
    rb_ndp_checkpoint_drop(checkpoint);
    state(&p,&e,0,"declared",owner);assert(!rb_ndp_apply(&p,plan,1));state(&p,&e,0,"declared",other);
    /* The previous profile is frozen too, even if its account is no longer
     * logged on. Check again before publication, leaving its bytes intact. */
    peers[0].account_generation++;assert(rb_ndp_apply(&p,plan,0)==-ESTALE);peers[0]=identity;
    assert(!rb_ndp_apply(&p,plan,0));state(&p,&e,0,"declared",owner);rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[1],101,&p));
    assert(rb_ndp_prepare(&p,NULL,&previous,other,plan,reason)==-ESTALE);assert(!ndp_reg_plan_valid(plan));rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[0],100,&p));
    old->ledger=NULL;assert(rb_ndp_prepare(&p,NULL,&previous,other,plan,reason)==-EILSEQ);old->ledger=ledger;
    assert(!rb_ndp_prepare(&p,NULL,&previous,other,plan,reason));assert(!rb_ndp_apply(&p,plan,1));state(&p,&e,0,NULL,NULL);
    rb_ndp_close(&p);stop();
    free(saved);free(ledger);free(alternate);free(plan);free(parsed);free(old);free(s);
    puts("PASS authenticated preparation: frozen identities, update across administrators, ledger binding and removal");
}
int main(void)
{
    for(unsigned i=0;i<2;i++) {
        peers[i]=(struct rb_identity){.uid=100+i,.session=1+i,.groups={544},.group_count=1,.process_generation=1,
                                     .account_generation=2,.machine_sid={1,2,3}};
        snprintf(peers[i].name,sizeof(peers[i].name),"user%u",i);
        snprintf(peers[i].profile,sizeof(peers[i].profile),"/Windows/Profiles/u%08x",peers[i].uid);
    }
    verified_preparation();
    struct ndp_reg_plan *plan=calloc(1,sizeof(*plan)),*next=calloc(1,sizeof(*next));assert(plan && next);
    struct ndp_reg_effect effects[]={effect(NDP_HKLM,"Software\\NdpModel\\Child","Value","A\200\350"),
                                    effect(NDP_HKCU,"Software\\NdpModel","Personal","private"),
                                    effect(NDP_HKCR,"NdpModel.File","","association")};
    start();struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));assert(!p.io.compare_exchange);
    extern int rb_registry_step(struct rb_broker *,int (*)(void *,struct wr_server *),void *,int);
    /* Crash replay below starts from an already persisted user profile.
     * Recovery of a first-ever hive slot needs the outer BEGIN's complete
     * baseline image, which is deliberately not claimed by this participant. */
    uint32_t preference=7;assert(!wr_put(&server,p.view.roots[1].key,"ExistingPreference",4,&preference,4));
    assert(!rb_registry_step(&broker,NULL,NULL,0));
    assert(!ndp_reg_prepare(&p.io,100,owner,NULL,effects,3,plan));
    state(&p,&effects[0],0,NULL,NULL);
    allocation_cuts(effects);
    struct file baseline[FILES];snapshot_files(baseline);
    rb_ndp_close(&p);stop();
    /* Eight durable writer operations cover the machine/user slot bodies,
     * their first flush, commit markers and final flush. A restart can see
     * either complete slot after a failed flush; both replay decisions work. */
    for(unsigned cut=1;cut<=8;cut++) for(int forward=0;forward<2;forward++) {
        fprintf(stderr,"writer cut=%u forward=%d\n",cut,forward);
        restore_files(baseline);start();assert(!rb_ndp_open(&broker,slots[0],0,&p));io_step=0;io_fail=cut;
        assert(rb_ndp_apply(&p,plan,1)==-EIO);io_fail=0;rb_ndp_close(&p);stop();
        start();assert(!rb_ndp_open(&broker,slots[0],0,&p));assert(!rb_ndp_apply(&p,plan,forward));assert(!rb_ndp_apply(&p,plan,forward));
        state(&p,&effects[0],0,forward?"A\200\350":NULL,forward?owner:NULL);
        state(&p,&effects[1],100,forward?"private":NULL,forward?owner:NULL);
        state(&p,&effects[2],0,forward?"association":NULL,forward?owner:NULL);
        rb_ndp_close(&p);stop();
    }
    restore_files(baseline);for(unsigned i=0;i<FILES;i++) free(baseline[i].data);
    start();assert(!rb_ndp_open(&broker,slots[0],0,&p));
    puts("PASS live hive cuts: 8 writer boundaries, restart, both decisions, repeated replay");
    assert(!rb_ndp_apply(&p,plan,1));state(&p,&effects[0],0,"A\200\350",owner);state(&p,&effects[1],100,"private",owner);
    struct wr_key *key=wr_walk(&server,0,"Software\\NdpModel\\Child");assert(key);
    struct wr_handle *h=calloc(1,sizeof(*h));assert(h);h->key=key;h->pid=42;h->id=999;h->access=1;h->next=server.handles;server.handles=h;
    /* Staging uses allocations; publication must use none and preserve the
     * key pointer of every pre-existing open handle. */
    struct ndp_reg_effect update=effects[0];strcpy((char *)update.value.data,"new");update.value.bytes=4;
    assert(!ndp_reg_prepare(&p.io,100,owner,&plan->owned,&update,1,next));
    struct wr_ndp_batch *batch=NULL;struct ndp_reg_io io;assert(!wr_ndp_stage(&p.view,&batch,&io));assert(!ndp_reg_replay(&io,next,1));
    uint32_t foreign=3;assert(!wr_put(&server,server.roots[0],"Foreign",4,&foreign,4));
    assert(wr_ndp_publish(batch,&server)==-ESTALE);wr_ndp_drop(batch);state(&p,&effects[0],0,"A\200\350",owner);
    assert(!wr_ndp_stage(&p.view,&batch,&io));assert(!ndp_reg_replay(&io,next,1));
    in_publish=1;assert(!wr_ndp_publish(batch,&server));in_publish=0;wr_ndp_drop(batch);assert(h->key==key && !key->deleted);
    assert(!rb_registry_step(&broker,NULL,NULL,0));state(&p,&effects[0],0,"new",owner);*plan=*next;
    rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[0],0,&p));state(&p,&effects[0],0,"new",owner);
    key=wr_walk(&server,0,"Software\\NdpModel\\Child");assert(key);put_string(key,"Value","new");state(&p,&effects[0],0,"new",NULL);
    assert(!rb_registry_step(&broker,NULL,NULL,0));rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[0],0,&p));
    state(&p,&effects[0],0,"new",NULL);
    assert(!ndp_reg_prepare(&p.io,100,owner,&plan->owned,NULL,0,next));assert(!rb_ndp_apply(&p,next,1));
    state(&p,&effects[0],0,"new",NULL);assert(wr_walk(&server,0,"Software\\NdpModel\\Child"));
    puts("PASS durable ownership: slot reopen, same-byte rewrite, shared parents, open handles, atomic publish");
    /* Update by another admin: old HKCU remains user 100, new HKCU is 101. */
    assert(!ndp_reg_prepare(&p.io,100,owner,NULL,&effects[1],1,plan));assert(!rb_ndp_apply(&p,plan,1));rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[1],100,&p));assert(p.subject.uid==101 && p.previous.uid==100 && p.view.count==3);
    assert(!ndp_reg_prepare(&p.io,101,other,&plan->owned,&effects[1],1,next));assert(!rb_ndp_apply(&p,next,1));
    state(&p,&effects[1],100,NULL,NULL);state(&p,&effects[1],101,"private",other);
    /* Flush failure retains memory, prevents success, and retries through the
     * same immutable before/after plan without a second claim. */
    assert(!ndp_reg_prepare(&p.io,101,other,&next->owned,NULL,0,plan));io_step=0;io_fail=1;
    assert(rb_ndp_apply(&p,plan,1)==-EIO);state(&p,&effects[1],101,NULL,NULL);io_fail=0;
    assert(!rb_ndp_apply(&p,plan,1));assert(barrier_begin==barrier_end);
    puts("PASS broker boundary: old/new HKCU, flush failure, retry, cache fence");
    /* An unsupported/unrepresentable before-image is a preparation error. */
    key=wr_walk(&server,0,"Software\\NdpModel\\Child");uint8_t invalid[]={0,1,0,0};assert(!wr_put(&server,key,"Value",1,invalid,4));
    assert(ndp_reg_prepare(&p.io,101,other,NULL,effects,1,plan)==-EILSEQ);
    assert(!wr_put(&server,key,"Value",2,invalid,4));assert(ndp_reg_prepare(&p.io,101,other,NULL,effects,1,plan)==-EOPNOTSUPP);
    struct wr_key *software=wr_walk(&server,0,"Software");assert(software);
    assert(wr_add_key(&server,software,"Ndp\342\204\252",0));
    struct ndp_reg_effect alias=effect(NDP_HKLM,"Software\\NdpK","Name","text");
    assert(ndp_reg_prepare(&p.io,101,other,NULL,&alias,1,plan)==-EILSEQ);
    /* Undo cannot remove a parent once someone else has added children. */
    struct ndp_reg_effect undo=effect(NDP_HKLM,"Software\\NdpUndo\\Child","Owned","value");
    assert(!ndp_reg_prepare(&p.io,101,other,NULL,&undo,1,plan));assert(!rb_ndp_apply(&p,plan,1));
    struct wr_key *meta=wr_walk(&server,0,WR_RESERVED_DRIVER_PACKS "\\Ownership");assert(meta && meta->values);
    struct wr_value *claim=meta->values;uint8_t saved[244];assert(claim->bytes==sizeof(saved));memcpy(saved,claim->data,sizeof(saved));
    uint8_t corrupt[244];memcpy(corrupt,saved,sizeof(corrupt));corrupt[0]^=1;
    assert(!wr_put(&server,meta,claim->name,3,corrupt,sizeof(corrupt)));
    assert(ndp_reg_prepare(&p.io,101,other,NULL,&undo,1,next)==-EIO && !ndp_reg_plan_valid(next));
    assert(!wr_put(&server,meta,claim->name,3,saved,sizeof(saved)));
    key=wr_walk(&server,0,"Software\\NdpUndo\\Child");assert(key);put_string(key,"Foreign","keep");
    assert(!rb_ndp_apply(&p,plan,0));state(&p,&undo,0,NULL,NULL);
    struct ndp_reg_effect foreign_value=effect(NDP_HKLM,"Software\\NdpUndo\\Child","Foreign","keep");state(&p,&foreign_value,0,"keep",NULL);
    struct ndp_reg_object parent=object(&undo,0);parent.kind=NDP_OBJECT_KEY;memset(parent.name,0,sizeof(parent.name));
    struct ndp_reg_state shared;uint8_t zero[32]={0};assert(!p.io.read(p.io.ctx,&parent,&shared) && shared.present && !memcmp(shared.owner,zero,32));
    struct wr_key *reserved=wr_walk(&server,0,WR_RESERVED_DRIVER_PACKS);assert(reserved && wr_reserved_key(reserved));assert(wr_key_policy(&server,reserved,2)==5);
    struct ndp_reg_effect fenced=effect(NDP_HKLM,"Software\\NdpBarrier","Owned","value");
    assert(!ndp_reg_prepare(&p.io,101,other,NULL,&fenced,1,plan));barrier_fail=1;
    assert(rb_ndp_apply(&p,plan,1)==-EIO && broker.faulted);
    assert(rb_ndp_apply(&p,plan,1)==-EINVAL);barrier_fail=0;
    rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[1],0,&p));
    state(&p,&fenced,0,"value",other);assert(!rb_ndp_apply(&p,plan,0));state(&p,&fenced,0,NULL,NULL);
    puts("PASS broker cache-fence failure: faulted service refuses work; reopened hive recovers");
    rb_ndp_close(&p);stop();
    for(unsigned i=0;i<FILES;i++) free(files[i].data);
    free(next);free(plan);assert(!live_allocations);
    puts("PASS SYSTEM registry participant: live hives, bounded refusal and no retained allocations");return 0;
}
