/* Real SYSTEM broker, hive tree and slot writer; authored INF effects only.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "apps/registry/driver_pack.h"
#include "ndp_views.h"
#include "apps/control/driver_pack.h"
#include "sdk/private/system_ansi.h"
#include "sdk/private/registry_names.h"
#include <ciuki/sha256.h>
#include <ciuki/abi.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct ciuki_isa_device *capture_isa;
static unsigned capture_isa_queries;
int ciuki_isa_device(struct ciuki_isa_device *row)
{
    capture_isa_queries++;
    assert(row->version==CIUKI_ISA_DEVICE_VERSION && row->size==sizeof(*row));
    if(!capture_isa) { errno=ENOSYS;return -1; }
    unsigned index=row->index;*row=*capture_isa;row->index=index;row->total=2;
    if(!index) row->device.function++; /* A different logical device first. */
    return 0;
}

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
/* peers[2]/[3] (round 13): another process of user 100 (the co-installer
 * helper) and of user 101, on leases 3 and 4. */
static struct rb_identity peers[4];static unsigned references;static uint32_t disabled_account;
static int role(void *ctx) { (void)ctx;return 0; }
static int retain(void *ctx,uintptr_t lease) { (void)ctx;(void)lease;references++;return 0; }
static void release(void *ctx,uintptr_t lease) { (void)ctx;(void)lease;assert(references);references--; }
static int inspect(void *ctx,uintptr_t lease,struct rb_identity *out)
{ (void)ctx;if(lease<1 || lease>4) return -ESRCH;*out=peers[lease-1];return 0; }
static int account(void *ctx,uint32_t uid,struct rb_identity *out,int *enabled)
{ (void)ctx;for(unsigned i=0;i<2;i++) if(peers[i].uid==uid) { *out=peers[i];*enabled=uid!=disabled_account;return 0; }return -ENOENT; }
static int storage_read(void *ctx,unsigned root,char **out,size_t *n) { (void)ctx;(void)root;(void)out;(void)n;return -EOPNOTSUPP; }
static int storage_write(void *ctx,unsigned root,const char *data,size_t n,uint64_t generation)
{ (void)ctx;(void)root;(void)data;(void)n;(void)generation;return -EOPNOTSUPP; }
static struct wr_server server;static struct rb_broker broker;static unsigned slots[2];
extern int rb_registry_step(struct rb_broker *,int (*)(void *,struct wr_server *),void *,int);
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
{ struct ndp_reg_object o;struct ndp_effect_view v=ndp_reg_effect_view(e);assert(!ndp_reg_identity(&v,uid,&o));return o; }
/* fx-ndis round 15: v3 registry records. Reads into a shared scratch
 * buffer; prep/rprep replace *plan (NULL on refusal; old may point into
 * it); the ledger of a plan is OWNED(plan). */
static uint8_t scratch[NDP_VALUE_MAX];
#define OWNED(plan) ndp_reg_plan_ledger(plan)
static int prep(const struct ndp_reg_io *io,uint32_t uid,const uint8_t *who,const struct ndp_reg_ledger *old,
                const struct ndp_reg_effect *e,unsigned n,struct ndp_reg_plan **plan)
{
    /* An invalid old ledger is passed as it is (the preparation refuses it). */
    struct ndp_reg_ledger *copy=old?ndp_reg_ledger_clone(old):NULL;
    struct ndp_effect_view *v=calloc(n+1,sizeof(*v));assert(v);
    for(unsigned i=0;i<n;i++) v[i]=ndp_reg_effect_view(&e[i]);
    struct ndp_reg_plan *fresh=NULL;int r=ndp_reg_prepare(io,uid,who,copy?copy:old,v,n,&fresh);
    free(v);free(copy);free(*plan);*plan=fresh;return r;
}
static int rprep(struct rb_ndp_participant *p,const struct rb_ndp_package *next,const struct rb_ndp_package *old,
                 const uint8_t *who,struct ndp_reg_plan **plan,char reason[160])
{ free(*plan);*plan=NULL;return rb_ndp_prepare(p,next,old,who,plan,reason); }
static struct ndp_reg_plan *empty_plan(uint32_t uid,const uint8_t who[32])
{
    size_t total=sizeof(struct ndp_reg_plan)+NDP_REG_LEDGER_EMPTY+32u;struct ndp_reg_plan *p=calloc(1,total);assert(p);
    p->version=NDP_REG_VERSION;p->size=(uint32_t)total;p->ledger=sizeof(*p);
    struct ndp_reg_ledger *l=(struct ndp_reg_ledger *)(p+1);
    l->version=NDP_REG_VERSION;l->size=NDP_REG_LEDGER_EMPTY;l->uid=uid;memcpy(l->owner,who,32);
    sha256(l,l->size-32,(uint8_t *)l+l->size-32);sha256(p,total-32,(uint8_t *)p+total-32);assert(ndp_reg_plan_valid(p));return p;
}
static void state(struct rb_ndp_participant *p,const struct ndp_reg_effect *e,uint32_t uid,const char *text,const uint8_t *owner)
{
    struct ndp_reg_object o=object(e,uid);struct ndp_reg_state s;assert(!p->io.read(p->io.ctx,&o,&s,scratch));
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
    struct ndp_reg_plan *plan=NULL;assert(!prep(&live,100,owner,NULL,effects,3,&plan));
    size_t before=live_allocations;unsigned attempts=0;
    for(unsigned cut=1;;cut++) {
        allocation=0;fail_allocation=cut;struct wr_ndp_batch *batch=NULL;struct ndp_reg_io io;
        int e=wr_ndp_stage(&view,&batch,&io);if(!e) e=ndp_reg_replay(&io,plan,1);
        fail_allocation=0;attempts=allocation;
        /* A failed batch never publishes a change; replay's own buffer
         * (round 15) can fail before any write, leaving nothing to publish. */
        if(e && batch) { int published=wr_ndp_publish(batch,&s);assert(published==e || !published); }
        wr_ndp_drop(batch);
        assert(live_allocations==before);
        struct ndp_reg_object o=object(&effects[0],0);struct ndp_reg_state state_;assert(!live.read(live.ctx,&o,&state_,scratch) && !state_.present);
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
    "HKCR,StagedModel.File,,0,association\n"
    "HKLM,,NdpRootMachine,0,root-machine\nHKCU,,NdpRootPersonal,0,root-private\nHKCR,,NdpRootClass,0,root-class\n"
    "HKLM,,ignored,16\nHKCU,,ignored,16\n[Private]\nHKR,,Count,0x10001,7\nHKR,Empty,ignored,16,ignored\n"
    "HKR,,Expand,0x20000,%%SystemRoot%%\\literal\nHKR,Metadata,None,0x20001,00,ff\n"
    "HKLM,Software\\StagedModel,WideNumber,0xb0001,ff,ee,dd,cc,bb,aa,99,88\n";
static const char staged_shared[]="[Shared]\nAddReg=SharedReg\n[SharedReg]\nHKLM,Software\\StagedModel,Shared,0,included\n";
static const uint8_t staged_binary[]={0x4d,0x5a,1,2,3};
/* fx-ndis round 14: the manifest is a contiguous record of its own length
 * (NDP v8), so it is the last member, with room for the largest one. */
struct staged_package {
    const struct ndp_reg_ledger *ledger;
    unsigned bad,mutate;
    /* fx-ndis round 15: an installed v1-v7 package is served as its file
     * image (manifest.ndp, in-place registry.ndp); manifest is then the v9
     * record every reader converts it to. */
    const struct ndp_manifest_v7 *legacy;
    struct ndp_manifest manifest;
    uint8_t tail_room[NDP_MANIFEST_MAX-sizeof(struct ndp_manifest)];
};
/* v1's authored fixture predates empty-key records. Never manufacture a v1
 * record with an unsupported v2 marker when testing exact migration: the v1
 * file image of m's values without private keys and v2 types (*image, when
 * asked) and its converted v9 record (malloc'ed). */
static struct ndp_manifest *legacy_record(const struct ndp_manifest *m,struct ndp_manifest_v7 **image)
{
    struct ndp_build b={0};
    for(unsigned i=0;i<m->parameter_count;i++) {
        const struct ndp_value_view *v=ndp_value_ref(m,i);assert(v);
        if(v->type!=NDP_PRIVATE_KEY && v->type!=NDP_NONE && v->type!=NDP_EXPAND_STRING)
            assert(!ndp_build_put(&b,b.count,v->key,v->name,v->type,v->data,v->bytes));
    }
    struct ndp_manifest *values=NULL;assert(!ndp_build_finish(&b,m,&values));ndp_build_free(&b);
    struct ndp_manifest_v7 *l=malloc(sizeof(*l));assert(l);ndp_test_legacy_image(l,values,1);
    size_t bytes=ndp_upgrade_bytes(l,l->size,sizeof(*l));struct ndp_manifest *out=bytes?malloc(bytes):NULL;
    assert(out && ndp_upgrade(l,l->size,sizeof(*l),out,bytes) && out->origin.version==1);
    free(values);if(image) *image=l;else free(l);
    return out;
}
/* fx-ndis round 13: a package with a device co-installer. */
static const char capture_model[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Model\nDriverVer=05/01/2004,8.1.2.3\n"
    "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nAdapter=Card,PCI\\VEN_1234&DEV_5678\n"
    "[Card.NTx86]\nCopyFiles=@mini.sys\nAddReg=Global,Private\n"
    "[Card.NTx86.CoInstallers]\nAddReg=CoReg\nCopyFiles=CoCopy\n"
    "[CoReg]\nHKR,,CoInstallers32,0x00010000,\"coinst.dll,CoEntry\"\n[CoCopy]\ncoinst.dll\n[DestinationDirs]\nCoCopy=11\n"
    "[Card.NTx86.Services]\nAddService=Model,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n"
    "[Global]\nHKLM,Software\\CaptureModel,Machine,0,declared\n[Private]\nHKR,,Speed,0,auto\n";
static const uint8_t capture_dll[]={0x4d,0x5a,9,9};
/* fx-ndis round 27 (lead decision 1): a bus package installing its own setup class ([ClassInstall32]). */
static const char class_model[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=ModelBus\nClassGuid={1a3e09be-1e45-494b-9174-d7385b45bbf5}\nProvider=Model\nDriverVer=1,1\n"
    "[ClassInstall32]\nAddReg=ClassReg\nBitReg=ClassBits\n[ClassReg]\nHKR,,,,\"Model bus enumerators\"\nHKR,,Icon,,-19\nHKR,,Flags,1,02,00\n"
    "[ClassBits]\nHKR,,Flags,1,0x81,0\nHKR,,Flags,0,0x02,0\nHKR,,Absent,1,0x01,0\n"
    "[Manufacturer]\nModel=Models,NTx86\n[Models.NTx86]\nBus=BusDev,PCI\\VEN_1234&DEV_5678\n"
    "[BusDev.NTx86]\nCopyFiles=@mini.sys\nAddReg=Global\n"
    "[BusDev.NTx86.Services]\nAddService=Model,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\mini.sys\n"
    "[Global]\nHKLM,Software\\ClassModel,Machine,0,declared\n";
/* fx-ndis round 31 (lead decision 3): a protocol with a notify object. */
static const char component_model[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=NetTrans\nClassGUID={4d36e975-e325-11ce-bfc1-08002be10318}\n"
    "Provider=Intel\nDriverVer=11/11/2004,8.01.05.0000\n"
    "[Manufacturer]\nIntel=Intel,NT.5.1\n[Intel.NT.5.1]\n\"ANS Protocol\"=P.ndi,iANSProtocol\n"
    "[P.ndi]\nAddReg=P.reg\nCharacteristics=0x00\nCopyFiles=P.files,N.files\n[P.files]\nianswxp.sys,,,2\n[N.files]\nPRONtObj.dll,,,2\n"
    "[P.reg]\nHKR,Ndi,ClsId,,{B9849E51-3495-11D3-883A-0004AC066F24}\nHKR,Ndi,ComponentDll,,\"PRONtObj.dll\"\n"
    "HKR,Ndi,Service,,\"iANSProtocol\"\nHKR,Ndi\\Interfaces,UpperRange,,\"tdi\"\nHKR,Ndi\\Interfaces,LowerRange,,\"ndis5\"\n"
    "[P.ndi.Services]\nAddService=iANSProtocol,0,P.svc\n"
    "[P.svc]\nServiceType=1\nStartType=3\nErrorControl=1\nServiceBinary=%12%\\ianswxp.sys\nLoadOrderGroup=NDIS\n"
    "[DestinationDirs]\nDefaultDestDir=11\nP.files=12\nN.files=11\n";
static const uint8_t component_binary[]={0x4d,0x5a,7,7,7},component_notify[]={0x4d,0x5a,8,8};
static int staged_capture,staged_class,staged_component;
static int staged_bytes(const char *name,const uint8_t **data,size_t *n)
{
    if(staged_component && !strcmp(name,"ansp.inf")) { *data=(const uint8_t *)component_model;*n=sizeof(component_model)-1; }
    else if(staged_component && !strcmp(name,"ianswxp.sys")) { *data=component_binary;*n=sizeof(component_binary); }
    else if(staged_component && !strcmp(name,"PRONtObj.dll")) { *data=component_notify;*n=sizeof(component_notify); }
    else if(staged_capture && !strcmp(name,"model.inf")) { *data=(const uint8_t *)capture_model;*n=sizeof(capture_model)-1; }
    else if(staged_capture && !strcmp(name,"coinst.dll")) { *data=capture_dll;*n=sizeof(capture_dll); }
    else if(staged_class && !strcmp(name,"model.inf")) { *data=(const uint8_t *)class_model;*n=sizeof(class_model)-1; }
    else if(!strcmp(name,"model.inf")) { *data=(const uint8_t *)staged_model;*n=sizeof(staged_model)-1; }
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
    if(!strcmp(name,"registry.ndp") && s->bad!=3 && s->legacy) {
        /* a v1-v7 file: the in-place records */
        n=s->legacy->parameter_count*sizeof(struct ndp_parameter);if(offset>=n) return 0;
        n-=offset;if(n>cap) n=cap;if(n>31) n=31;memcpy(out,(const uint8_t *)s->legacy->parameters+offset,n);*got=n;return 0;
    }
    if(!strcmp(name,"registry.ndp") && s->bad!=3) {
        /* the logical registry file of a v9 record */
        n=ndp_registry_bytes(&s->manifest);if(offset>=n) return 0;
        n-=offset;if(n>cap) n=cap;if(n>31) n=31;assert(ndp_registry_copy(&s->manifest,offset,out,n));*got=n;return 0;
    }
    if(!strcmp(name,"registry.ndp")) { data=(const uint8_t *)"";n=0; }
    else if(!strcmp(name,"ownership.ndp")) {
        if(!s->ledger) return -ENOENT;data=(const uint8_t *)s->ledger;n=s->ledger->size;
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
static uint32_t wire_removal_kind;
static int wire_store(void *ctx,uintptr_t lease,struct nds_request *r,const void *manifest_,const void *sources_,const char *root,void *out)
{
    (void)ctx;assert(lease==1 || lease==2);
    if(r->action==NDS_OPEN) {
        assert(!store_active && manifest_);store_opens++;store_reads=0;store_active=1;
        if(r->flags==NDS_REMOVE) {
            /* Round 28: the devnode (struct ndp_removal) reaches the kernel as uploaded. */
            const struct ndp_removal *removal=manifest_;
            assert(wire_old && !wire_next && !sources_ && !root &&
                   (r->manifest_bytes==sizeof(*removal) || r->manifest_bytes==sizeof(struct ndp_removal_v2)));
            assert(!memcmp(&removal->device,&wire_old->manifest.device,sizeof(removal->device)) && removal->kind==wire_removal_kind);
            /* Round 32: a v2 record (the package named) is relayed as uploaded. */
            if(r->manifest_bytes==sizeof(struct ndp_removal_v2)) {
                const struct ndp_removal_v2 *named=manifest_;
                assert(ndp_removal_v2_valid(named) && !strcmp(named->package,wire_old->manifest.package) &&
                       !strcmp(named->hardware_id,"PCI\\VEN_10EC&DEV_8139"));
            }
        }
        else { assert(wire_next && sources_ && !strcmp(root,"/media/driver"));assert(!memcmp(manifest_,&wire_next->manifest,r->manifest_bytes)); }
        r->token_lo=31;r->token_hi=1;r->uid=peers[lease-1].uid;
        r->flags=(wire_next?NDS_NEXT:0)|(wire_old?NDS_OLD:0);
        if(store_bad==1) r->uid++;
        if(store_bad==2) r->flags|=8;
        return 0;
    }
    assert(store_active && r->token_lo==31 && r->token_hi==1);
    if(r->action==NDS_CLOSE) { store_closes++;store_active=0;return store_fail_close?-EIO:0; }
    if(r->action!=NDS_READ) return -ENOSYS; /* round 13: no durable journal in this fixture */
    assert(r->bytes<=NDS_PAGE);
    if(++store_reads==store_fail_read) return -EIO;
    struct staged_package *s=r->which?wire_old:wire_next;assert(s);
    if(!strcmp(r->name,"manifest.ndp")) {
        const uint8_t *file=s->legacy?(const uint8_t *)s->legacy:(const uint8_t *)&s->manifest;
        size_t size=s->legacy?s->legacy->size:s->manifest.size;
        assert(r->offset<=size);size_t n=size-r->offset;if(n>r->bytes) n=r->bytes;
        memcpy(out,file+r->offset,n);r->bytes=(uint32_t)n;return 0;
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
static void reseal_checkpoint(uint8_t *image,size_t bytes)
{ sha256(image,bytes-32,image+bytes-32); }
static struct rb_ndp_checkpoint *small_checkpoint(const struct rb_ndp_checkpoint *c)
{
    struct rb_ndp_checkpoint *small=malloc(sizeof(*small));assert(small);*small=*c;
    /* round 14: the manifests are owned records of their own (drop frees them) */
    small->next=c->next?ndp_manifest_clone(c->next):NULL;small->old=c->old?ndp_manifest_clone(c->old):NULL;
    small->plan=ndp_reg_plan_clone(c->plan);assert(small->plan);   /* round 15: its own record */
    assert(!c->next==!small->next && !c->old==!small->old);
    for(unsigned i=0;i<small->count;i++) {
        unsigned kind=small->hives[i].root==NDP_HKLM?0:1;
        struct wr_server *tree=calloc(1,sizeof(*tree));assert(tree);
        tree->roots[kind]=wr_add_key(tree,NULL,kind?"HKU":"HKLM",kind);assert(tree->roots[kind]);
        uint32_t pref=0x10203040u+i;assert(!wr_put(tree,tree->roots[kind],"CheckpointForeign",4,&pref,4));
        small->hives[i].image=NULL;small->hives[i].bytes=0;
        assert(wr_ndp_baseline_image(tree,kind,&small->hives[i].image,&small->hives[i].bytes,&small->hives[i].slot)==1);
        wr_destroy(tree);free(tree);
    }
    return small;
}
struct checkpoint_transport {
    uint8_t *image,digest[32];uint32_t bytes,written;
    unsigned calls,fail,closes,seals,finishes;
    int opened,committed,short_read,bad_hash,mutate;
};
static int checkpoint_call(void *ctx,uintptr_t lease,struct nds_request *r,const void *m,const void *s,const char *root,void *out)
{
    struct checkpoint_transport *t=ctx;assert(!m && !s && !root);
    if(++t->calls==t->fail) return -EIO;
    if(r->action==NDS_CHECKPOINT) {
        assert(lease && r->token_lo==31 && r->token_hi==1 && r->bytes && r->bytes<=NDS_PAGE && out);
        if(!t->image) { t->bytes=r->manifest_bytes;t->image=malloc(t->bytes);if(!t->image) return -ENOMEM; }
        assert(r->manifest_bytes==t->bytes && r->offset==t->written && r->bytes<=t->bytes-t->written);
        memcpy(t->image+t->written,out,r->bytes);t->written+=r->bytes;
        if(t->mutate) { t->mutate=0;peers[lease-1].account_generation++; }
        return 0;
    }
    if(r->action==NDS_SEAL) {
        assert(lease && t->written==t->bytes);t->seals++;sha256(t->image,t->bytes,t->digest);return 0;
    }
    assert(!lease);
    if(r->action==NDS_RECOVER_OPEN) {
        if(!t->seals) return -ENOENT;
        assert(!t->opened);t->opened=1;r->token_lo=31;r->token_hi=1;r->manifest_bytes=t->bytes;
        r->flags=t->committed?NDS_RECOVER_COMMITTED:0;memcpy(r->name,t->digest,32);
        if(t->bad_hash) r->name[0]^=1;return 0;
    }
    assert(t->opened && r->token_lo==31 && r->token_hi==1);
    if(r->action==NDS_RECOVER_READ) {
        assert(r->offset<t->bytes && r->bytes<=t->bytes-r->offset && r->bytes<=NDS_PAGE);
        memcpy(out,t->image+r->offset,r->bytes);if(t->short_read) r->bytes--;return 0;
    }
    if(r->action==NDS_RECOVER_CLOSE) { t->closes++;t->opened=0;return 0; }
    assert(r->action==NDS_RECOVER_FINISH);t->finishes++;t->opened=0;return 0;
}
static void checkpoint_wire(struct rb_ndp_participant *p,const struct rb_ndp_checkpoint *c)
{
    struct checkpoint_transport t={0};struct rb_ndp_store store={&t,checkpoint_call,NULL};
    struct nds_request opened;struct rb_ndp_checkpoint *decoded=NULL;
    assert(!rb_ndp_recovery_open(&store,&opened,&decoded) && !decoded && !opened.token_lo);
    t.calls=0;t.fail=2;
    assert(rb_ndp_persist(p,&store,31,1,c)==-EIO && !t.seals && broker.busy);
    free(t.image);memset(&t,0,sizeof(t));
    struct rb_identity identity=peers[p->retained-1];t.mutate=1;
    assert(rb_ndp_persist(p,&store,31,1,c)==-ESTALE && t.calls==1 && !t.seals && broker.busy);
    peers[p->retained-1]=identity;free(t.image);memset(&t,0,sizeof(t));
    assert(!rb_ndp_persist(p,&store,31,1,c) && t.seals==1 && broker.busy);
    uint8_t *expected=NULL;size_t bytes=0;assert(!rb_ndp_checkpoint_encode(c,&expected,&bytes));
    assert(bytes==t.bytes && !memcmp(expected,t.image,bytes));free(expected);
    for(unsigned bad=0;bad<4;bad++) {
        t.short_read=bad==0;t.bad_hash=bad==1;t.fail=bad==2?t.calls+3:0;
        if(bad==3) { t.image[t.bytes-40]^=1;reseal_checkpoint(t.image,t.bytes); }
        unsigned closes=t.closes;
        assert(rb_ndp_recovery_open(&store,&opened,&decoded)==(bad==0 || bad==2?-EIO:-EILSEQ));
        assert(!decoded && !t.opened && t.closes==closes+1 && broker.busy);
        if(bad==3) { t.image[t.bytes-40]^=1;reseal_checkpoint(t.image,t.bytes); }
    }
    t.short_read=t.bad_hash=0;t.fail=0;
    for(unsigned decision=0;decision<2;decision++) {
        t.committed=(int)decision;assert(!rb_ndp_recovery_open(&store,&opened,&decoded));
        assert(decoded && opened.flags==(decision?NDS_RECOVER_COMMITTED:0) && !memcmp(ndp_reg_plan_seal(decoded->plan),ndp_reg_plan_seal(c->plan),32));
        rb_ndp_checkpoint_drop(decoded);decoded=NULL;
        assert(!rb_ndp_recovery_end(&store,&opened,decision));assert(!t.opened);
    }
    assert(t.finishes==1);free(t.image);
    printf("PASS checkpoint coordinator wire: live retained participant, bounded pages, frozen identities, interrupted upload/read, BEGIN-bound digest before decode, both kernel decisions, close/finish\n");
}
static void checkpoint_codec(struct rb_ndp_checkpoint *c)
{
    uint8_t *image=NULL,*again=NULL;size_t bytes=0,n=0;struct rb_ndp_checkpoint *decoded=NULL;
    assert(!rb_ndp_checkpoint_encode(c,&image,&bytes) && bytes<RB_NDP_CHECKPOINT_MAX);
    assert(!memcmp(image,"NDJ1",4) && rb_get32(image+12)==bytes);
    assert(!rb_ndp_checkpoint_encode(c,&again,&n) && n==bytes && !memcmp(image,again,n));free(again);
    char name_tail=c->subject.name[31],profile_tail=c->subject.profile[63];
    assert(strlen(c->subject.name)<31 && strlen(c->subject.profile)<63);
    c->subject.name[31]='x';c->subject.profile[63]='x';
    assert(!rb_ndp_checkpoint_encode(c,&again,&n) && n==bytes && !memcmp(image,again,n));free(again);
    c->subject.name[31]=name_tail;c->subject.profile[63]=profile_tail;
    assert(!rb_ndp_checkpoint_decode(image,bytes,&decoded));assert(decoded->count==c->count && decoded->flags==c->flags);
    assert(decoded->plan->size==c->plan->size && !memcmp(decoded->plan,c->plan,c->plan->size) && !decoded->next==!c->next && !decoded->old==!c->old &&
           (!c->next || (decoded->next->size==c->next->size && !memcmp(decoded->next,c->next,c->next->size))) &&
           (!c->old || (decoded->old->size==c->old->size && !memcmp(decoded->old,c->old,c->old->size))) && decoded->subject.uid==c->subject.uid);
    assert(!rb_ndp_checkpoint_accounts(&broker.authority,decoded));
    disabled_account=c->previous.uid?c->previous.uid:c->subject.uid;
    assert(!rb_ndp_checkpoint_accounts(&broker.authority,decoded));disabled_account=0;
    struct rb_identity saved[2]={peers[0],peers[1]};
    /* Reboot changes process/session tokens, never persistent profile identity. */
    for(unsigned i=0;i<2;i++) { peers[i].session+=100;peers[i].process_generation+=100;peers[i].group_count=0; }
    assert(!rb_ndp_checkpoint_accounts(&broker.authority,decoded));
    for(unsigned i=0;i<2;i++) peers[i]=saved[i];
    for(unsigned who=0;who<2;who++) {
        if(peers[who].uid!=c->subject.uid && peers[who].uid!=c->previous.uid) continue;
        for(unsigned edit=0;edit<5;edit++) {
            if(edit==0) peers[who].account_generation++;
            if(edit==1) peers[who].volume++;
            if(edit==2) peers[who].machine_sid[0]++;
            if(edit==3) strcpy(peers[who].profile,"/Windows/Profiles/another");
            if(edit==4) peers[who].uid+=1000;
            assert(rb_ndp_checkpoint_accounts(&broker.authority,decoded));peers[who]=saved[who];
        }
    }
    rb_ndp_checkpoint_drop(decoded);decoded=NULL;
    for(size_t len=0;len<64;len++) assert(rb_ndp_checkpoint_decode(image,len,&decoded)==-EILSEQ && !decoded);
    assert(rb_ndp_checkpoint_decode(image,bytes-1,&decoded)==-EILSEQ && !decoded);
    uint8_t *bad=malloc(bytes+1);assert(bad);memcpy(bad,image,bytes);bad[bytes]=0;
    assert(rb_ndp_checkpoint_decode(bad,bytes+1,&decoded)==-EILSEQ && !decoded);
    const size_t positions[]={0,4,8,12,16,20,24,28,32,36,40,44,64,104,148};
    for(unsigned i=0;i<sizeof(positions)/sizeof(positions[0]);i++) {
        memcpy(bad,image,bytes);bad[positions[i]]^=0x80; /* checksum damage */
        assert(rb_ndp_checkpoint_decode(bad,bytes,&decoded)==-EILSEQ && !decoded);
        if(positions[i]<64) {
            reseal_checkpoint(bad,bytes);
            assert(rb_ndp_checkpoint_decode(bad,bytes,&decoded)==-EILSEQ && !decoded);
        }
    }
    size_t descriptors=64+360+rb_get32(image+24)+rb_get32(image+28)+c->plan->size;
    const unsigned edits[]={0,4,8,12,16,20,32};
    for(unsigned i=0;i<sizeof(edits)/sizeof(edits[0]);i++) {
        memcpy(bad,image,bytes);bad[descriptors+edits[i]]^=0x80;reseal_checkpoint(bad,bytes);
        assert(rb_ndp_checkpoint_decode(bad,bytes,&decoded)==-EILSEQ && !decoded);
    }
    memcpy(bad,image,bytes);size_t body=rb_get32(bad+descriptors+16);
    bad[body+36]=1;sha256(bad+body,rb_get32(bad+descriptors+12),bad+descriptors+32);reseal_checkpoint(bad,bytes);
    assert(rb_ndp_checkpoint_decode(bad,bytes,&decoded)==-EILSEQ && !decoded);
    memcpy(bad,image,bytes);bad[64+179]=1;reseal_checkpoint(bad,bytes);
    assert(rb_ndp_checkpoint_decode(bad,bytes,&decoded)==-EILSEQ && !decoded);free(bad);
    /* Exhaust the same production decoder/parser on complete small CRGs.
     * Default hives contain thousands of objects: repeating their identical
     * per-node allocator path for every object is quadratic and adds no new
     * failure boundary. Full captured hives were round-tripped above. */
    free(image);image=NULL;struct rb_ndp_checkpoint *small=small_checkpoint(c);
    assert(!rb_ndp_checkpoint_encode(small,&image,&bytes));unsigned cuts=0;
    for(unsigned cut=1;;cut++) {
        size_t live=live_allocations;allocation=0;fail_allocation=cut;
        int e=rb_ndp_checkpoint_decode(image,bytes,&decoded);fail_allocation=0;
        if(!e) { rb_ndp_checkpoint_drop(decoded);decoded=NULL;cuts=cut-1;break; }
        if(e!=-ENOMEM || decoded || live_allocations!=live || cut>=5000)
            fprintf(stderr,"checkpoint cut=%u error=%d decoded=%p live=%zu expected=%zu\n",cut,e,(void *)decoded,live_allocations,live);
        assert(e==-ENOMEM && !decoded && live_allocations==live && cut<5000);
    }
    free(image);image=NULL;
    /* Existing v1 selections and removal have no global ownership. Preserve
     * their exact prefix while decoding the absent v2 suffix as zero. */
    if(c->count==2) {
        free(small->plan);small->plan=empty_plan(small->subject.uid,owner);
        struct ndp_manifest *v1=legacy_record(small->next,NULL);free(small->next);small->next=v1;
        assert(!rb_ndp_checkpoint_encode(small,&image,&bytes) && rb_get32(image+24)==v1->size);
        assert(!rb_ndp_checkpoint_decode(image,bytes,&decoded) && decoded->next->origin.version==1 && !decoded->next->effect_count);
        rb_ndp_checkpoint_drop(decoded);decoded=NULL;free(image);image=NULL;
        free(small->old);small->old=small->next;small->next=NULL;small->flags=NDS_OLD;
        assert(!rb_ndp_checkpoint_encode(small,&image,&bytes));assert(!rb_ndp_checkpoint_decode(image,bytes,&decoded));
        assert(decoded->flags==NDS_OLD && decoded->old->origin.version==1 && !OWNED(decoded->plan)->count);
        rb_ndp_checkpoint_drop(decoded);decoded=NULL;free(image);
    }
    rb_ndp_checkpoint_drop(small);
    printf("PASS immutable checkpoint: %u hives, deterministic encode/decode, nested extents/seals, account/profile changes, %u allocation cuts\n",c->count,cuts);
}
static unsigned recovery_reads,recovery_read_fail;
static int recovery_read(void *ctx,const char *name,uint8_t **out,size_t *n)
{ if(++recovery_reads==recovery_read_fail) return -1;return read_file(ctx,name,out,n); }
static void first_slot_repair(const struct rb_ndp_checkpoint *c)
{
    struct file saved[FILES];snapshot_files(saved);struct wr_io io={NULL,read_file,write_file,patch_file,sync_file,log_file};
    for(unsigned h=0;h<c->count;h++) {
        unsigned kind=c->hives[h].root==NDP_HKLM?0:1;const char *profile="";
        if(kind) profile=c->hives[h].uid==c->subject.uid?c->subject.profile:c->previous.profile;
        char path[160];
        if(kind) snprintf(path,sizeof(path),"%s/Settings/Registry/USER.CRG.%u",profile,c->hives[h].slot);
        else snprintf(path,sizeof(path),"/System/Security/Registry/Machine/SYSTEM.CRG.%u",c->hives[h].slot);
        for(unsigned cut=1;cut<=4;cut++) {
            restore_files(saved);io_fail=0;
            uint8_t *torn=malloc(c->hives[h].bytes);assert(torn);memcpy(torn,c->hives[h].image,c->hives[h].bytes);
            memset(torn+32,0,4);assert(!write_file(NULL,path,torn,c->hives[h].bytes));free(torn);
            io_step=0;io_fail=cut;
            assert(wr_ndp_seed_baseline(&io,profile,kind,c->hives[h].image,c->hives[h].bytes,c->hives[h].slot)==-EIO);
            io_fail=0;int e=wr_ndp_seed_baseline(&io,profile,kind,c->hives[h].image,c->hives[h].bytes,c->hives[h].slot);
            assert(e==(cut==4?0:1));unsigned before=io_step;
            assert(!wr_ndp_seed_baseline(&io,profile,kind,c->hives[h].image,c->hives[h].bytes,c->hives[h].slot) && io_step==before);
            struct wr_server restored={.secured=1,.io=io};if(kind) strcpy(restored.user_path,profile);
            assert(wr_load_hive(&restored,kind));unsigned found=0;
            for(struct wr_key *k=restored.keys;k;k=k->next) for(struct wr_value *v=k->values;v;v=v->next)
                if(!strcmp(v->name,"CheckpointForeign")) { assert(rb_get32(v->data)==0x10203040u+h);found++; }
            assert(found==1);wr_destroy(&restored);
        }
        /* The small complete CRGs exhaust allocations; full captured trees
         * additionally exercise their first and last allocation boundaries. */
        allocation=0;assert(!wr_ndp_seed_baseline(&io,profile,kind,c->hives[h].image,c->hives[h].bytes,c->hives[h].slot));
        unsigned total=allocation,cuts=0,limit=c->hives[h].bytes<1024?total:10;
        for(unsigned attempt=1;attempt<=limit;attempt++) {
            unsigned cut=attempt;if(limit==10 && attempt==9) cut=total/2;if(limit==10 && attempt==10) cut=total;
            size_t live=live_allocations;unsigned writes=io_step;allocation=0;fail_allocation=cut;
            int e=wr_ndp_seed_baseline(&io,profile,kind,c->hives[h].image,c->hives[h].bytes,c->hives[h].slot);
            fail_allocation=0;assert(io_step==writes && live_allocations==live);
            assert(e==-ENOMEM || e==-EIO);cuts++;
        }
        struct wr_io failing=io;failing.read=recovery_read;
        for(unsigned cut=1;cut<=2;cut++) {
            recovery_reads=0;recovery_read_fail=cut;unsigned writes=io_step;
            assert(wr_ndp_seed_baseline(&failing,profile,kind,c->hives[h].image,c->hives[h].bytes,c->hives[h].slot)==-EIO);
            assert(io_step==writes);
        }
        recovery_read_fail=0;
        /* Existing inactive slots may have stale tails. Preserve their entire
         * bytes and unrelated content; the CRG reader checks declared length. */
        uint8_t *longer=malloc(c->hives[h].bytes+17);assert(longer);
        memcpy(longer,c->hives[h].image,c->hives[h].bytes);memset(longer+c->hives[h].bytes,0xa5,17);
        assert(!write_file(NULL,path,longer,c->hives[h].bytes+17));unsigned writes=io_step;
        assert(!wr_ndp_seed_baseline(&io,profile,kind,c->hives[h].image,c->hives[h].bytes,c->hives[h].slot));
        struct file *unchanged=file(path,0);assert(unchanged && unchanged->size==c->hives[h].bytes+17 &&
            !memcmp(unchanged->data,longer,unchanged->size) && io_step==writes);free(longer);
        printf("PASS first-slot baseline repair: hive %u, 4 write/flush cuts, CRG reopen/foreign preferences, %u allocation cuts preserving valid slot\n",h,cuts);
    }
    restore_files(saved);for(unsigned i=0;i<FILES;i++) free(saved[i].data);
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
    assert(c->plan->size==plan->size && !memcmp(c->plan,plan,plan->size) && c->subject.uid==p->subject.uid && io_step==before_io);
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
    checkpoint_codec(c);
    checkpoint_wire(p,c);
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
    assert(!rb_ndp_capture(p,plan,&c));first_slot_repair(c);
    struct rb_ndp_checkpoint *small=small_checkpoint(c);first_slot_repair(small);rb_ndp_checkpoint_drop(small);
    rb_ndp_checkpoint_drop(c);c=NULL;
    for(unsigned i=0;i<p->view.count;i++) wr_hive_at(&server,p->view.roots[i].key->hive)->dirty=dirty[i];
    printf("PASS complete first-profile baseline capture: clean sequence zero, foreign preferences, CRG reopen/corruption, %u allocation cuts, no disk writes\n",cuts);
}
static void wire_preparation(struct staged_package *s)
{
    struct rb_ndp_store binding={NULL,wire_store,NULL};broker.ndp=&binding;wire_next=s;wire_old=NULL;
    const char root[]="/media/driver";
    size_t n=32+s->manifest.size+s->manifest.file_count*192+sizeof(root);
    uint8_t *input=calloc(1,n),out[64];assert(input);
    rb_put32(input,1);rb_put32(input+8,s->manifest.size);rb_put32(input+12,s->manifest.file_count*192);
    memcpy(input+32,&s->manifest,s->manifest.size);
    for(unsigned i=0;i<s->manifest.file_count;i++) strcpy((char *)input+32+s->manifest.size+i*192,s->manifest.files[i].name);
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
    ndp_test_bytes(ndp_effect_ref(&s->manifest,0)->value.data)[0]^=1;ndp_seal(&s->manifest);
    memcpy(input+32,&s->manifest,s->manifest.size);assert(wire_prepare(slots[0],input,n,out));
    ndp_test_bytes(ndp_effect_ref(&s->manifest,0)->value.data)[0]^=1;ndp_seal(&s->manifest);memcpy(input+32,&s->manifest,s->manifest.size);
    unsigned cuts=0;
    for(unsigned cut=1;;cut++) {
        allocation=0;fail_allocation=cut;int result=wire_prepare(slots[0],input,n,out);fail_allocation=0;cuts=allocation;
        assert(!store_active && store_opens==store_closes && !broker.busy && !broker.links[slots[0]].stage);
        if(!result) break;assert(cut<1000);
    }
    /* A native/v1 installed package contributes no global claims; kernel
     * selection supplies it for both update and removal, including another admin. */
    struct staged_package *old=calloc(1,sizeof(*old));assert(old);
    {
        struct ndp_manifest_v7 *image=NULL;struct ndp_manifest *v1=legacy_record(&s->manifest,&image);
        *old=*s;memcpy(&old->manifest,v1,v1->size);old->legacy=image;free(v1);
    }
    wire_old=old;
    assert(!wire_prepare(slots[1],input,n,out));assert(rb_get32(out+4)==(NDS_NEXT|NDS_OLD));
    /* fx-ndis round 28 (lead decision 1): a removal names the devnode, the
     * function and the installed package's kind (struct ndp_removal, 36 bytes). */
    wire_next=NULL;uint8_t removal[68]={0};rb_put32(removal,1);rb_put32(removal+4,1);rb_put32(removal+8,36);memcpy(removal+32,&old->manifest.device,32);
    unsigned removal_opens=store_opens;
    {
        uint8_t old_form[64]={0};rb_put32(old_form,1);rb_put32(old_form+4,1);rb_put32(old_form+8,32);memcpy(old_form+32,&old->manifest.device,32);
        assert(wire_prepare(slots[1],old_form,sizeof(old_form),out)==-EINVAL);   /* the round-27 32-byte form */
        rb_put32(removal+64,5);assert(wire_prepare(slots[1],removal,sizeof(removal),out)==-EINVAL);   /* no such kind */
        /* Round 30: a component kind names no device; a device kind names one. */
        rb_put32(removal+64,NDP_KIND_PROTOCOL);assert(wire_prepare(slots[1],removal,sizeof(removal),out)==-EINVAL);
        { uint8_t none[68];memcpy(none,removal,68);memset(none+32,0,32);rb_put32(none+64,NDP_KIND_MINIPORT);
          assert(wire_prepare(slots[1],none,sizeof(none),out)==-EINVAL); }
        assert(wire_prepare(slots[1],removal,sizeof(removal)-1,out)==-EINVAL);
        assert(store_opens==removal_opens);rb_put32(removal+64,NDP_KIND_MINIPORT);
    }
    wire_removal_kind=NDP_KIND_MINIPORT;
    assert(!wire_prepare(slots[1],removal,sizeof(removal),out));assert(rb_get32(out+4)==NDS_OLD && !rb_get32(out+16));
    rb_put32(removal+64,NDP_KIND_CHILD);wire_removal_kind=NDP_KIND_CHILD;   /* the child's slot: the kernel selects it */
    assert(!wire_prepare(slots[1],removal,sizeof(removal),out));assert(rb_get32(out+4)==NDS_OLD);
    wire_removal_kind=NDP_KIND_MINIPORT;
    /* fx-ndis round 32: the v2 record naming the package (204 bytes) is
     * relayed as uploaded; an invalid one (unterminated name, version 1 in
     * the v2 size, a wrong size) is refused before the kernel is called. */
    {
        uint8_t named[32+sizeof(struct ndp_removal_v2)]={0};struct ndp_removal_v2 v;memset(&v,0,sizeof(v));
        v.devnode=(struct ndp_removal){old->manifest.device,NDP_KIND_MINIPORT};v.version=NDP_REMOVAL_VERSION;v.size=sizeof(v);
        strcpy(v.package,old->manifest.package);strcpy(v.hardware_id,"PCI\\VEN_10EC&DEV_8139");
        rb_put32(named,1);rb_put32(named+4,1);rb_put32(named+8,sizeof(v));memcpy(named+32,&v,sizeof(v));
        unsigned before=store_opens;
        assert(!wire_prepare(slots[1],named,sizeof(named),out));assert(rb_get32(out+4)==NDS_OLD && store_opens==before+1);
        struct ndp_removal_v2 bad=v;memset(bad.package,'x',sizeof(bad.package));memcpy(named+32,&bad,sizeof(bad));
        assert(wire_prepare(slots[1],named,sizeof(named),out)==-EINVAL);
        bad=v;bad.version=1;memcpy(named+32,&bad,sizeof(bad));assert(wire_prepare(slots[1],named,sizeof(named),out)==-EINVAL);
        memcpy(named+32,&v,sizeof(v));rb_put32(named+8,sizeof(v)-4);
        assert(wire_prepare(slots[1],named,sizeof(named)-4,out)==-EINVAL && store_opens==before+1);
    }
    free((void *)old->legacy);free(old);wire_old=NULL;wire_next=s;
    /* Upload extents, wrong operation, a second begin, and short COMMIT all
     * refuse before the kernel is called, retaining an explicit abort route. */
    unsigned opens=store_opens;
    assert(upload(slots[0],RB_NDP_BEGIN,32u+NDP_MANIFEST_MAX+NDP_FILES*192u+257u,0,NULL,0,out)==-EINVAL); /* past one record (round 14) */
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
static unsigned prepared_profiles;
static int prepare_recovery_profile(void *ctx,const struct rb_identity *who)
{ (void)ctx;assert(who->uid && wr_ndp_profile_valid(who->profile));prepared_profiles++;return 0; }
static void checkpoint_preferences(struct rb_ndp_participant *p)
{
    for(unsigned i=0;i<p->view.count;i++) {
        uint32_t pref=0x44556600u+i;assert(!wr_put(&server,p->view.roots[i].key,"UnrelatedCheckpointPreference",4,&pref,4));
    }
}
static void checkpoint_restart(struct staged_package *s)
{
    struct file initial[FILES];snapshot_files(initial);
    struct rb_ndp_package candidate={&s->manifest,staged_read,s,NULL};
    struct ndp_reg_plan *plan=NULL;char reason[160];
    start();struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));checkpoint_preferences(&p);
    assert(!rprep(&p,&candidate,NULL,owner,&plan,reason));struct rb_ndp_checkpoint *captured=NULL;
    assert(!rb_ndp_capture(&p,plan,&captured));uint8_t *wire=NULL;size_t bytes=0;
    assert(!rb_ndp_checkpoint_encode(captured,&wire,&bytes));rb_ndp_checkpoint_drop(captured);
    rb_ndp_close(&p);stop();
    /* The file adapter persists across wr_destroy/rb_destroy. The real outer
     * kernel BEGIN must publish this same immutable payload under its lock;
     * this test exercises registry recovery, not that unwired publication. */
    assert(!write_file(NULL,"checkpoint.ndj",wire,bytes));memset(wire,0,bytes);free(wire);
    struct file begin[FILES];snapshot_files(begin);
    struct rb_identity identities[2]={peers[0],peers[1]};
    for(unsigned decision=0;decision<2;decision++) for(unsigned cut=1;cut<=8;cut++) {
        restore_files(begin);start();assert(!rb_ndp_open(&broker,slots[0],0,&p));checkpoint_preferences(&p);
        assert(!rprep(&p,&candidate,NULL,owner,&plan,reason));
        io_step=0;io_fail=cut;assert(rb_ndp_apply(&p,plan,1)==-EIO);io_fail=0;
        rb_ndp_close(&p);stop();
        /* Decode only bytes retained by the immutable file. Original endpoint
         * and memory no longer exist, and recovery uses new sessions. */
        struct file *f=file("checkpoint.ndj",0);assert(f);struct rb_ndp_checkpoint *c=NULL;
        assert(!rb_ndp_checkpoint_decode(f->data,f->size,&c));
        for(unsigned i=0;i<2;i++) { peers[i].session+=10;peers[i].process_generation+=10; }
        struct rb_authority authority={.registry_role=role,.account=account};
        struct rb_storage storage={.profile=prepare_recovery_profile};
        struct wr_io io={NULL,read_file,write_file,patch_file,sync_file,log_file};
        assert(!rb_ndp_checkpoint_seed(&authority,&storage,&io,c));
        start();assert(!rb_ndp_resume(&broker,c,&p));assert(broker.busy && broker.maintenance && broker.active_link==-1);
        uint8_t response[64];size_t used=0;
        assert(rb_exchange(&broker,slots[1],RB_MACHINE_ID,NULL,0,response,sizeof(response),&used)==-EAGAIN);
        assert(!rb_ndp_apply(&p,c->plan,(int)decision));assert(!rb_ndp_apply(&p,c->plan,(int)decision));
        struct ndp_reg_effect e=effect(NDP_HKLM,"Software\\StagedModel","Machine","declared");
        state(&p,&e,0,decision?"declared":NULL,decision?owner:NULL);
        e=effect(NDP_HKCU,"Software\\StagedModel","Personal","private");
        state(&p,&e,100,decision?"private":NULL,decision?owner:NULL);
        e=effect(NDP_HKLM,"","NdpRootMachine","root-machine");
        state(&p,&e,0,decision?"root-machine":NULL,decision?owner:NULL);
        e=effect(NDP_HKCU,"","NdpRootPersonal","root-private");
        state(&p,&e,100,decision?"root-private":NULL,decision?owner:NULL);
        e=effect(NDP_HKCR,"","NdpRootClass","root-class");
        state(&p,&e,0,decision?"root-class":NULL,decision?owner:NULL);
        for(unsigned i=0;i<p.view.count;i++) {
            struct wr_value *found=NULL;
            for(struct wr_value *v=p.view.roots[i].key->values;v;v=v->next)
                if(!strcmp(v->name,"UnrelatedCheckpointPreference")) found=v;
            assert(found && rb_get32(found->data)==0x44556600u+i);
        }
        struct rb_identity saved=peers[0];peers[0].account_generation++;
        assert(rb_ndp_apply(&p,c->plan,(int)decision)==-ESTALE);peers[0]=saved;
        rb_ndp_close(&p);assert(!broker.busy && !broker.maintenance);stop();rb_ndp_checkpoint_drop(c);
        for(unsigned i=0;i<2;i++) peers[i]=identities[i];
    }
    restore_files(initial);for(unsigned i=0;i<FILES;i++) { free(initial[i].data);free(begin[i].data); }free(plan);
    printf("PASS first-profile restart: 8 participant I/O cuts x rollback/forward, persisted checkpoint decode, baseline seed, new sessions, serialized idempotent replay, foreign preferences (%u profile preparations)\n",prepared_profiles);
}
static void verified_preparation(void)
{
    struct staged_package *s=calloc(1,sizeof(*s)),*old=calloc(1,sizeof(*old));assert(s && old);
    struct dp_plan *parsed=malloc(sizeof(*parsed));struct ndp_reg_plan *plan=NULL,*alternate=NULL;
    struct ndp_reg_ledger *ledger=NULL;assert(parsed);
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};char reason[160];
    assert(!dp_parse(parsed,"model.inf",&d,2,staged_fetch,NULL,reason));memcpy(&s->manifest,&parsed->manifest,parsed->manifest.size);
    for(unsigned i=0;i<s->manifest.file_count;i++) {
        const uint8_t *data;size_t n;assert(!staged_bytes(s->manifest.files[i].name,&data,&n));
        s->manifest.files[i].bytes=(uint32_t)n;sha256(data,n,s->manifest.files[i].hash);
    }
    ndp_seal(&s->manifest);assert(ndp_manifest_valid(&s->manifest));
    struct rb_ndp_package candidate={&s->manifest,staged_read,s,NULL},previous={&old->manifest,staged_read,old,NULL};
    checkpoint_restart(s);
    start();wire_preparation(s);struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    assert(!rprep(&p,&candidate,NULL,owner,&plan,reason));assert(ndp_reg_plan_valid(plan));
    first_profile_baselines(&p,plan);
    struct ndp_reg_effect e=effect(NDP_HKLM,"Software\\StagedModel","Machine","declared");state(&p,&e,0,NULL,NULL);
    assert(rprep(&p,&candidate,NULL,owner,&alternate,reason)==-EBUSY);
    assert(!prep(&p.io,100,owner,NULL,&e,1,&alternate));assert(rb_ndp_apply(&p,alternate,1)==-ESTALE);
    /* A seal is an integrity checksum, not INF authority: every edited field
     * below is resealed and must still fail before changing the live hive. */
    rb_ndp_close(&p);struct ndp_manifest *saved=ndp_manifest_clone(&s->manifest);assert(saved);
    for(unsigned edit=0;edit<10;edit++) {
        memcpy(&s->manifest,saved,saved->size);
        switch(edit) {
        case 0: ndp_test_bytes(ndp_effect_ref(&s->manifest,0)->value.data)[0]^=1;break;
        case 1: ndp_test_effect_record(&s->manifest,0)->line++;break;
        case 2: strcpy(ndp_test_effect_record(&s->manifest,0)->section,"Unselected");break;
        case 3: ndp_test_effect_record(&s->manifest,0)->root=NDP_HKCU;break;
        case 4: ndp_test_effect_record(&s->manifest,0)->flags=NDP_REG_NOCLOBBER;break;
        case 5: ndp_test_bytes(ndp_value_ref(&s->manifest,0)->data)[0]^=1;break;
        case 6: strcpy(s->manifest.name,"Invented adapter");break;
        case 7: strcpy(s->manifest.install,"Unselected");break;
        case 8: assert(!ndp_test_drop_effect(&s->manifest,NDP_MANIFEST_MAX));break;
        case 9: s->manifest.files[5].name[0]='x';break; /* undeclared unused bytes */
        }
        ndp_seal(&s->manifest);
        /* v9 (round 15): unused file slots are zero in a valid record. */
        if(edit==9) { assert(!ndp_manifest_valid(&s->manifest));continue; }
        assert(ndp_manifest_valid(&s->manifest));
        assert(!rb_ndp_open(&broker,slots[0],0,&p));
        assert(rprep(&p,&candidate,NULL,owner,&plan,reason));assert(!ndp_reg_plan_valid(plan));state(&p,&e,0,NULL,NULL);rb_ndp_close(&p);
    }
    memcpy(&s->manifest,saved,saved->size);
    for(s->bad=1;s->bad<=3;s->bad++) {
        assert(!rb_ndp_open(&broker,slots[0],0,&p));assert(rprep(&p,&candidate,NULL,owner,&plan,reason));
        assert(!ndp_reg_plan_valid(plan));rb_ndp_close(&p);
    }
    s->bad=0;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    unsigned cuts=0;size_t before=live_allocations;
    for(unsigned cut=1;;cut++) {
        allocation=0;fail_allocation=cut;int result=rprep(&p,&candidate,NULL,owner,&plan,reason);
        fail_allocation=0;cuts=allocation;assert(!plan==!!result && live_allocations==before+(plan?1u:0u));   /* round 15: the plan is allocated */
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
        assert(rprep(&p,&candidate,NULL,owner,&plan,reason)==-ESTALE);assert(!ndp_reg_plan_valid(plan));
        peers[0]=identity;rb_ndp_close(&p);
    }
    assert(!rb_ndp_open(&broker,slots[0],0,&p));s->mutate=1;
    assert(rprep(&p,&candidate,NULL,owner,&plan,reason)==-ESTALE);assert(!ndp_reg_plan_valid(plan));peers[0]=identity;rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[0],0,&p));assert(!rprep(&p,&candidate,NULL,owner,&plan,reason));
    assert(!rb_ndp_apply(&p,plan,1));ledger=ndp_reg_ledger_clone(OWNED(plan));assert(ledger);*old=*s;old->ledger=ledger;
    assert(!ndp_reg_bind(&old->manifest,ledger));rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[1],100,&p));assert(!rprep(&p,&candidate,&previous,other,&plan,reason));
    struct rb_ndp_checkpoint *checkpoint=NULL;assert(!rb_ndp_capture(&p,plan,&checkpoint));
    assert(checkpoint->count==3 && checkpoint->subject.uid==101 && checkpoint->previous.uid==100);
    checkpoint_codec(checkpoint);
    rb_ndp_checkpoint_drop(checkpoint);
    state(&p,&e,0,"declared",owner);assert(!rb_ndp_apply(&p,plan,1));state(&p,&e,0,"declared",other);
    /* The previous profile is frozen too, even if its account is no longer
     * logged on. Check again before publication, leaving its bytes intact. */
    peers[0].account_generation++;assert(rb_ndp_apply(&p,plan,0)==-ESTALE);peers[0]=identity;
    assert(!rb_ndp_apply(&p,plan,0));state(&p,&e,0,"declared",owner);rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[1],101,&p));
    assert(rprep(&p,NULL,&previous,other,&plan,reason)==-ESTALE);assert(!ndp_reg_plan_valid(plan));rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[0],100,&p));
    old->ledger=NULL;assert(rprep(&p,NULL,&previous,other,&plan,reason)==-EILSEQ);old->ledger=ledger;
    assert(!rprep(&p,NULL,&previous,other,&plan,reason));assert(!rb_ndp_apply(&p,plan,1));state(&p,&e,0,NULL,NULL);
    rb_ndp_close(&p);stop();
    free(saved);free(ledger);free(alternate);free(plan);free(parsed);free(old);free(s);
    puts("PASS authenticated preparation: frozen identities, update across administrators, ledger binding and removal");
}
/* fx-ndis round 27 (lead decision 1): the class installation is applied once, when the class key does not
 * exist, as unowned changes: never in the ledger, rolled back with the install, kept at removal, skipped
 * when the class is already installed (Microsoft "INF ClassInstall32 Section"). */
static void class_installation(void)
{
    staged_class=1;
    struct staged_package *s=calloc(1,sizeof(*s)),*old=calloc(1,sizeof(*old));assert(s && old);
    struct dp_plan *parsed=malloc(sizeof(*parsed));struct ndp_reg_plan *plan=NULL;struct ndp_reg_ledger *ledger=NULL;assert(parsed);
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};char reason[160];
    int e=dp_parse(parsed,"model.inf",&d,2,staged_fetch,NULL,reason);
    if(e) fprintf(stderr,"class model: %d %s\n",e,reason);
    assert(!e && parsed->manifest.tail.kind==NDP_KIND_BUS && !strcmp(parsed->manifest.class_name,"ModelBus"));
    memcpy(&s->manifest,&parsed->manifest,parsed->manifest.size);
    for(unsigned i=0;i<s->manifest.file_count;i++) {
        const uint8_t *data;size_t n;assert(!staged_bytes(s->manifest.files[i].name,&data,&n));
        s->manifest.files[i].bytes=(uint32_t)n;sha256(data,n,s->manifest.files[i].hash);
    }
    ndp_seal(&s->manifest);assert(ndp_manifest_valid(&s->manifest));
    struct rb_ndp_package candidate={&s->manifest,staged_read,s,NULL},previous={&old->manifest,staged_read,old,NULL};
    const char *key="System\\CurrentControlSet\\Control\\Class\\{1A3E09BE-1E45-494B-9174-D7385B45BBF5}";
    struct ndp_reg_effect klass=effect(NDP_HKLM,key,"Class","ModelBus"),name=effect(NDP_HKLM,key,"","Model bus enumerators"),
                          icon=effect(NDP_HKLM,key,"Icon","-19"),own=effect(NDP_HKLM,"Software\\ClassModel","Machine","declared");
    start();struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    int installed=-1;assert(!ndp_reg_class_installed(&p.io,&s->manifest,&installed) && !installed);
    /* First install: the class key is created unowned; only the package's own value is claimed. */
    assert(!rprep(&p,&candidate,NULL,owner,&plan,reason));
    const struct ndp_reg_ledger *claims=OWNED(plan);const struct ndp_reg_change *records=ndp_reg_ledger_records(claims);
    for(unsigned i=0;i<claims->count;i++) assert(!strstr(records[i].object.key,"Control\\Class"));
    assert(!rb_ndp_apply(&p,plan,1));
    state(&p,&klass,0,"ModelBus",NULL);state(&p,&name,0,"Model bus enumerators",NULL);state(&p,&icon,0,"-19",NULL);
    state(&p,&own,0,"declared",owner);
    assert(!ndp_reg_class_installed(&p.io,&s->manifest,&installed) && installed==1);
    /* Round 28 (lead decision 2): BitReg after AddReg on the class key (set 0x81, clear 0x02: 0x81),
     * unowned; an absent value is left absent. */
    {
        struct ndp_reg_effect flags=effect(NDP_HKLM,key,"Flags","x"),absent=effect(NDP_HKLM,key,"Absent","x");
        struct ndp_reg_object o=object(&flags,0);struct ndp_reg_state st;uint8_t zero[32]={0};
        assert(!p.io.read(p.io.ctx,&o,&st,scratch) && st.present && st.type==NDP_BINARY && st.bytes==2 &&
               st.data[0]==0x81 && !st.data[1] && !memcmp(st.owner,zero,32));
        o=object(&absent,0);assert(!p.io.read(p.io.ctx,&o,&st,scratch) && !st.present);
    }
    /* The install's rollback removes the class key's values too. */
    assert(!rb_ndp_apply(&p,plan,0));state(&p,&klass,0,NULL,NULL);state(&p,&own,0,NULL,NULL);
    assert(!rb_ndp_apply(&p,plan,1));state(&p,&icon,0,"-19",NULL);
    ledger=ndp_reg_ledger_clone(OWNED(plan));assert(ledger);*old=*s;old->ledger=ledger;assert(!ndp_reg_bind(&old->manifest,ledger));
    /* Reinstalling with the class installed: ClassInstall32 is ignored (an administrator's change stays). */
    struct wr_key *k=wr_walk(&server,0,key);assert(k);put_string(k,"Icon","-5");
    assert(!rb_registry_step(&broker,NULL,NULL,0));
    /* One transaction per participant; the previous installer (uid 100) is the ledger's. */
    rb_ndp_close(&p);assert(!rb_ndp_open(&broker,slots[0],100,&p));
    assert(!rprep(&p,&candidate,&previous,owner,&plan,reason) && !rb_ndp_apply(&p,plan,1));
    struct ndp_reg_effect icon_changed=effect(NDP_HKLM,key,"Icon","-5");state(&p,&icon_changed,0,"-5",NULL);
    /* Removal undoes the package's own value only: the class stays installed, as Windows keeps it. */
    free(ledger);ledger=ndp_reg_ledger_clone(OWNED(plan));assert(ledger);old->ledger=ledger;
    memcpy(&old->manifest,&s->manifest,s->manifest.size);assert(!ndp_reg_bind(&old->manifest,ledger));
    rb_ndp_close(&p);assert(!rb_ndp_open(&broker,slots[0],100,&p));
    assert(!rprep(&p,NULL,&previous,owner,&plan,reason) && !rb_ndp_apply(&p,plan,1));
    state(&p,&own,0,NULL,NULL);state(&p,&klass,0,"ModelBus",NULL);state(&p,&icon_changed,0,"-5",NULL);
    rb_ndp_close(&p);stop();
    /* A class-installation effect is never the package's own (the owned list refuses it). */
    unsigned at=0;while(at<s->manifest.effect_count && !(ndp_effect_ref(&s->manifest,at)->flags&NDP_REG_CLASS_INSTALL)) at++;
    assert(at<s->manifest.effect_count);struct ndp_effect_view v=*ndp_effect_ref(&s->manifest,at);
    struct ndp_reg_plan *refused=NULL;struct ndp_reg_io none={0};none.read=p.io.read;
    assert(ndp_reg_prepare(&none,0,owner,NULL,&v,1,&refused)==-EINVAL && !refused);
    free(ledger);free(plan);free(parsed);free(old);free(s);staged_class=0;
    puts("PASS round 27 class installation: unowned class key created only when absent, rolled back with the install, "
         "ignored once installed, kept at removal, never claimed; round 28 BitReg applied unowned after AddReg");
}
static void names_and_types(void)
{
    /* Compare every ACP byte pair against the actual native UTF-8 namespace.
     * Include expansions and non-ACP aliases, never a second casing oracle. */
    for(unsigned a=1;a<256;a++) for(unsigned b=1;b<256;b++) {
        char x[2]={(char)a,0},y[2]={(char)b,0},u[4],v[4];
        assert(ciuki_reg_name_convert(x,0,u,sizeof(u)) && ciuki_reg_name_convert(y,0,v,sizeof(v)));
        assert(ciuki_reg_compare(x,1,y,1,0)==wr_equal(u,v));
        assert(ciuki_reg_compare(x,1,v,0,0)==wr_equal(u,v));
        char back[2];assert(ciuki_reg_name_convert(u,1,back,sizeof(back)) && !memcmp(back,x,2));
        char short_name[4]={'X','X','X','X'};
        assert(!ciuki_reg_name_convert(x,0,short_name,strlen(u)) && !memcmp(short_name,"XXXX",4));
    }
    /* Final-round merge (2026-12-19): names compare as the registry itself
     * (fx-regcase, sdk/libreg/upcase.h): one character at a time after the
     * Windows XP uppercase table, no expansion. Sharp s is not SS, and the
     * Kelvin sign and long s are not ASCII letters; e-acute/E-acute and
     * f-hook (cp1252 0x83, U+0192)/U+0191 are one name. */
    assert(!ciuki_reg_compare("Stra\337e\\Child",1,"STRASSE",1,1));
    assert(ciuki_reg_compare("Stra\337e\\Child",1,"STRA\337E",1,1));
    assert(!ciuki_reg_compare("Stra\337ePlus\\Child",1,"STRA\337E",1,1));
    assert(!ciuki_reg_compare("Stra\337e\\Child",1,"STRAS",1,1));
    assert(!ciuki_reg_compare("K",1,"\342\204\252",0,0));
    assert(!ciuki_reg_compare("s",1,"\305\277",0,0));
    assert(ciuki_reg_compare("Caf\351",1,"CAF\303\211",0,0));
    assert(ciuki_reg_compare("\203",1,"\306\221",0,0));
    assert(!ciuki_reg_compare("@",1,"`",0,0) && !ciuki_reg_compare("[",1,"{",0,0));
    char invalid[8]="keep";assert(!ciuki_reg_name_convert("\300\257",1,invalid,sizeof(invalid)) && !strcmp(invalid,"keep"));
    assert(!ciuki_reg_name_convert("\342\204\252",1,invalid,sizeof(invalid)) && !strcmp(invalid,"keep"));
    struct ndp_reg_plan *plan=NULL,*next=NULL;
    start();struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    struct wr_key *software=wr_walk(&server,0,"Software"),*base=wr_add_key(&server,software,"NdpStra\303\237e",0);
    assert(base);struct wr_key *key=wr_add_key(&server,base,"Caf\303\251",0);assert(key);
    uint8_t original[]={0,0,255};assert(!wr_put(&server,key,"Gr\303\266\303\237",NDP_NONE,original,sizeof(original)));
    struct ndp_reg_effect effects[4]={effect(NDP_HKLM,"Software\\NdpSTRA\337E\\CAF\311","GR\326\337",""),
        effect(NDP_HKLM,"Software\\NdpStra\337e\\Caf\351","Gr\366\337",""),
        effect(NDP_HKLM,"Software\\NdpNames\\Cr\350me","\234uf",""),
        effect(NDP_HKLM,"Software\\NdpNames\\Cr\350me","\377","%%SystemRoot%%")};
    static const uint8_t multi[]={0xe9,0,'B',0,0};
    for(unsigned i=0;i<2;i++) { effects[i].value.type=NDP_MULTI_STRING;effects[i].value.bytes=sizeof(multi);memcpy(effects[i].value.data,multi,sizeof(multi)); }
    effects[2].value.type=NDP_NONE;effects[2].value.bytes=0;effects[3].value.type=NDP_EXPAND_STRING;
    assert(!prep(&p.io,100,owner,NULL,effects,4,&plan));
    assert(OWNED(plan)->count==5); /* two created keys plus three values, aliases coalesce */
    assert(!rb_ndp_apply(&p,plan,1));rb_ndp_close(&p);stop();
    start();assert(!rb_ndp_open(&broker,slots[0],0,&p));
    for(unsigned i=0;i<4;i++) {
        struct ndp_reg_object o=object(&effects[i],0);struct ndp_reg_state state_;
        assert(!p.io.read(p.io.ctx,&o,&state_,scratch) && state_.present && state_.type==effects[i].value.type &&
               state_.bytes==effects[i].value.bytes && !memcmp(state_.data,effects[i].value.data,state_.bytes));
    }
    struct ndp_reg_effect competing=effects[0];assert(prep(&p.io,100,other,NULL,&competing,1,&next)==-EBUSY);
    assert(!prep(&p.io,100,owner,OWNED(plan),NULL,0,&next));assert(!rb_ndp_apply(&p,next,1));
    key=wr_walk(&server,0,"Software\\NdpStra\303\237e\\Caf\303\251");assert(key);
    struct wr_value *restored=key->values;assert(restored && !restored->next && restored->type==NDP_NONE &&
                                               restored->bytes==sizeof(original) && !memcmp(restored->data,original,sizeof(original)));
    assert(!wr_walk(&server,0,"Software\\NdpNames"));
    /* Claim through a native unrepresentable alias, then relinquish it on an
     * identical-byte Unicode write. Removal must preserve the foreign value. */
    /* U+0191 has no cp1252 byte; the XP table uppercases cp1252 0x83 (U+0192) to it. */
    software=wr_walk(&server,0,"Software");key=wr_add_key(&server,software,"NdpAlias\306\221",0);assert(key);
    put_string(key,"\306\221","same");struct ndp_reg_effect alias=effect(NDP_HKLM,"Software\\NdpAlias\203","\203","same");
    assert(!prep(&p.io,100,owner,NULL,&alias,1,&plan));assert(!rb_ndp_apply(&p,plan,1));
    state(&p,&alias,0,"same",owner);put_string(key,"\306\221","same");state(&p,&alias,0,"same",NULL);
    assert(!prep(&p.io,100,owner,OWNED(plan),NULL,0,&next));assert(!rb_ndp_apply(&p,next,1));
    state(&p,&alias,0,"same",NULL);
    struct ndp_reg_effect malformed=effects[0];malformed.value.bytes--;
    assert(!ndp_effect_valid(&malformed) && prep(&p.io,100,owner,NULL,&malformed,1,&next)==-EINVAL);
    software=wr_walk(&server,0,"Software");key=wr_add_key(&server,software,"NdpAppend",0);assert(key);
    static const char prior_list[]="base\0Caf\351\0",append_list[]="BASE\0caf\351\0CAF\311\0tail\0tail\0\337\0SS\0";
    static const char final_list[]="base\0Caf\351\0tail\0\337\0SS\0";
    uint8_t wide[NDP_DATA*2];size_t produced,required;
    assert(ciuki_ansi_to_utf16(1252,prior_list,sizeof(prior_list),wide,sizeof(wide),&produced,&required)==CIUKI_ANSI_OK);
    assert(!wr_put(&server,key,"List",NDP_MULTI_STRING,wide,(uint32_t)produced));
    struct ndp_reg_effect append=effect(NDP_HKLM,"Software\\NdpAppend","List","");
    append.flags=NDP_REG_APPEND;append.value.type=NDP_MULTI_STRING;append.value.bytes=sizeof(append_list);
    memcpy(append.value.data,append_list,sizeof(append_list));
    assert(!prep(&p.io,100,owner,NULL,&append,1,&plan));assert(!rb_ndp_apply(&p,plan,1));
    struct ndp_reg_object list=object(&append,0);struct ndp_reg_state current;
    assert(!p.io.read(p.io.ctx,&list,&current,scratch) && current.bytes==sizeof(final_list) && !memcmp(current.data,final_list,sizeof(final_list)));
    assert(!prep(&p.io,100,owner,OWNED(plan),NULL,0,&next));assert(!rb_ndp_apply(&p,next,1));
    assert(!p.io.read(p.io.ctx,&list,&current,scratch) && current.bytes==sizeof(prior_list) && !memcmp(current.data,prior_list,sizeof(prior_list)));
    struct ndp_reg_effect edits[2]={append,effect(NDP_HKLM,"Software\\NdpAppend","List","CAF\311")};
    static const char duplicate_list[]="Caf\351\0CAF\311\0keep\0",filtered[]="keep\0";
    edits[0].flags=0;edits[0].value.bytes=sizeof(duplicate_list);memset(edits[0].value.data,0,NDP_DATA);
    memcpy(edits[0].value.data,duplicate_list,sizeof(duplicate_list));edits[1].operation=NDP_REG_REMOVE_STRING;
    /* A deletion declaration alone preserves the unowned system value. */
    assert(!prep(&p.io,100,owner,NULL,edits+1,1,&plan) && !OWNED(plan)->count);
    assert(!rb_ndp_apply(&p,plan,1));assert(!p.io.read(p.io.ctx,&list,&current,scratch) && current.bytes==sizeof(prior_list));
    assert(!prep(&p.io,100,owner,NULL,edits,2,&plan) && !rb_ndp_apply(&p,plan,1));
    rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[0],0,&p));
    assert(!p.io.read(p.io.ctx,&list,&current,scratch) && current.type==NDP_MULTI_STRING && current.bytes==sizeof(filtered) &&
           !memcmp(current.data,filtered,sizeof(filtered)) && !memcmp(current.owner,owner,32));
    assert(!prep(&p.io,100,owner,OWNED(plan),NULL,0,&next) && !rb_ndp_apply(&p,next,1));
    assert(!p.io.read(p.io.ctx,&list,&current,scratch) && current.bytes==sizeof(prior_list) && !memcmp(current.data,prior_list,sizeof(prior_list)));
    key=wr_walk(&server,0,"Software\\NdpAppend");assert(key);
    /* fx-ndis round 15 (lead decision 4): no 256-byte value bound; an
     * appended list of 254, 255 or 4,000 bytes is planned, applied and
     * undone exactly (the v2 plan refused 255). */
    memset(append.value.data,0,sizeof(append.value.data));memcpy(append.value.data,"x\0",3);append.value.bytes=3;
    const unsigned sizes[]={254,255,4000};
    uint8_t *large=malloc(4096),*wide_large=malloc(8200);assert(large && wide_large);
    for(unsigned k=0;k<3;k++) {
        unsigned bytes=sizes[k];memset(large,'q',bytes);large[bytes-2]=large[bytes-1]=0;
        assert(ciuki_ansi_to_utf16(1252,large,bytes,wide_large,8200,&produced,&required)==CIUKI_ANSI_OK);
        assert(!wr_put(&server,key,"List",NDP_MULTI_STRING,wide_large,(uint32_t)produced));
        int result=prep(&p.io,100,owner,NULL,&append,1,&plan);
        assert(!result && !rb_ndp_apply(&p,plan,1));
        assert(!p.io.read(p.io.ctx,&list,&current,scratch) && current.bytes==bytes+2 && !memcmp(current.data,large,bytes-1) &&
               !memcmp(current.data+bytes-1,"x\0\0",3));
        assert(!prep(&p.io,100,owner,OWNED(plan),NULL,0,&next));assert(!rb_ndp_apply(&p,next,1));
        assert(!p.io.read(p.io.ctx,&list,&current,scratch) && current.bytes==bytes && !memcmp(current.data,large,bytes));
    }
    free(wide_large);free(large);
    assert(!wr_put(&server,key,"List",NDP_NONE,original,sizeof(original)));
    assert(prep(&p.io,100,owner,NULL,&append,1,&plan)==-EOPNOTSUPP);
    rb_ndp_close(&p);stop();free(next);free(plan);
    puts("PASS registry names/types: 65025 ACP pairs, expanding folds, non-ACP aliases, exact native before-images, restart, competing ownership, disown and MULTI_SZ append past 256 bytes");
}
static void root_transactions(void)
{
    struct ndp_reg_plan *plan=NULL,*next=NULL;
    start();struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    struct wr_key *machine=server.roots[0],*user=p.view.roots[1].key;
    put_string(machine,"NdpRootBefore","system-before");put_string(user,"NdpRootBefore","user-before");
    put_string(machine,"","system-default");put_string(user,"","user-default");
    assert(!rb_registry_step(&broker,NULL,NULL,0));
    struct ndp_reg_effect effects[]={effect(NDP_HKLM,"","NdpRootBefore","installed"),
        effect(NDP_HKCU,"","NdpRootBefore","personal"),effect(NDP_HKCR,"","NdpRootBefore","class-root"),
        effect(NDP_HKLM,"Software\\Classes","NdpRootBefore","last-alias"),
        effect(NDP_HKLM,"","NdpRootNew","new"),effect(NDP_HKCU,"","NdpRootNew","private-new"),
        effect(NDP_HKLM,"","","installed-default"),effect(NDP_HKCU,"","","personal-default")};
    assert(!prep(&p.io,100,owner,NULL,effects,8,&plan));
    assert(OWNED(plan)->count==7);
    for(unsigned i=0;i<OWNED(plan)->count;i++) assert(ndp_reg_ledger_records(OWNED(plan))[i].object.kind==NDP_OBJECT_VALUE);
    assert(!rb_ndp_apply(&p,plan,1));assert(machine==server.roots[0] && user==p.view.roots[1].key);
    rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[0],0,&p));
    state(&p,&effects[0],0,"installed",owner);state(&p,&effects[1],100,"personal",owner);
    state(&p,&effects[2],0,"last-alias",owner);state(&p,&effects[3],0,"last-alias",owner);
    state(&p,&effects[6],0,"installed-default",owner);state(&p,&effects[7],100,"personal-default",owner);
    /* Same-byte ordinary writes at an empty relative path must drop the
     * claim in the same CRG commit as the value. */
    put_string(server.roots[0],"NdpRootNew","new");state(&p,&effects[4],0,"new",NULL);
    assert(!prep(&p.io,100,owner,OWNED(plan),NULL,0,&next) && !rb_ndp_apply(&p,next,1));
    state(&p,&effects[0],0,"system-before",NULL);state(&p,&effects[1],100,"user-before",NULL);
    state(&p,&effects[2],0,NULL,NULL);state(&p,&effects[4],0,"new",NULL);state(&p,&effects[5],100,NULL,NULL);
    state(&p,&effects[6],0,"system-default",NULL);state(&p,&effects[7],100,"user-default",NULL);
    /* A direct staged exchange also protects permanent roots, independently
     * of the plan validator. Failed batches cannot publish anything. */
    for(unsigned root=0;root<2;root++) for(unsigned claim=0;claim<2;claim++) {
        struct ndp_reg_object o={.root=root?NDP_HKCU:NDP_HKLM,.uid=root?100:0,.kind=NDP_OBJECT_KEY};
        struct ndp_reg_state from,to={0};assert(!p.io.read(p.io.ctx,&o,&from,scratch) && from.present);
        if(claim) { to.present=1;memcpy(to.owner,owner,32); }
        struct wr_ndp_batch *batch=NULL;struct ndp_reg_io io;assert(!wr_ndp_stage(&p.view,&batch,&io));
        assert(io.compare_exchange(io.ctx,&o,&from,&to)==-EINVAL && wr_ndp_publish(batch,&server)==-EINVAL);
        wr_ndp_drop(batch);assert(!p.io.read(p.io.ctx,&o,&to,scratch) && to.present && !memcmp(to.owner,(uint8_t[32]){0},32));
    }
    /* Root-only declarations are opens, with no claims or root replacement. */
    struct ndp_reg_effect key=effect(NDP_HKLM,"","","unused");key.operation=NDP_REG_KEY;memset(&key.value,0,sizeof(key.value));
    assert(!prep(&p.io,100,owner,NULL,&key,1,&next) && !OWNED(next)->count && !rb_ndp_apply(&p,next,1));
    /* Root deletion is bounded by declared claims. Huge/opaque foreign
     * values, reserved ownership metadata and other users are not scanned. */
    for(unsigned root=0;root<2;root++) {
        struct wr_key *at=root?p.view.roots[1].key:server.roots[0];uint8_t foreign[NDP_DATA+1]={0};
        assert(!wr_put(&server,at,"NdpOpaque",NDP_BINARY,foreign,sizeof(foreign)));
        struct ndp_reg_effect sequence[]={effect(root?NDP_HKCU:NDP_HKLM,"","NdpRootBefore","temporary"),
            effect(root?NDP_HKCU:NDP_HKLM,"NdpTreeChild","Owned","child"),key};
        sequence[2].root=root?NDP_HKCU:NDP_HKLM;sequence[2].operation=NDP_REG_TREE;
        assert(!prep(&p.io,100,owner,NULL,sequence,3,&next) && !OWNED(next)->count && !rb_ndp_apply(&p,next,1));
        state(&p,&effects[root],root?100:0,root?"user-before":"system-before",NULL);
        state(&p,&sequence[1],root?100:0,NULL,NULL);
        struct wr_value *v=at->values;while(v && strcmp(v->name,"NdpOpaque")) v=v->next;
        assert(v && v->bytes==sizeof(foreign) && !memcmp(v->data,foreign,sizeof(foreign)));
    }
    rb_ndp_close(&p);stop();free(next);free(plan);
    puts("PASS live global roots: HKLM/HKCU/HKCR, aliases, exact restoration, CRG reopen, ordinary-write disown, staged root protection");
}
static void numeric_type_recovery(void)
{
    const uint32_t types[]={NDP_DWORD_BIG_ENDIAN,NDP_QWORD,NDP_LINK,8,9,10,0x38,65535};   /* round 15: REG_LINK raw */
    enum { count=sizeof(types)/sizeof(types[0]) };
    /* fx-ndis round 15: before-images with their own bytes. */
    struct bstate { uint32_t present,type,bytes;uint8_t owner[32];uint8_t data[NDP_DATA]; };
    struct ndp_reg_effect effects[count];struct bstate before[count];
    struct ndp_reg_plan *plan=NULL,*remove=NULL;
    start();struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));
    uint8_t invalid[8]={0};
    assert(wr_put(&server,server.roots[0],"InvalidNumeric",65536,invalid,0)==87);
    assert(wr_put(&server,server.roots[0],"InvalidNumeric",NDP_DWORD_BIG_ENDIAN,invalid,3)==87);
    assert(wr_put(&server,server.roots[0],"InvalidNumeric",NDP_QWORD,invalid,7)==87);
    struct wr_key *keys[]={wr_add_key(&server,wr_walk(&server,0,"Software"),"NdpNumeric",0),
        wr_add_key(&server,p.view.roots[1].key,"NdpNumeric",p.view.roots[1].key->hive),
        wr_add_key(&server,wr_walk(&server,0,"Software\\Classes"),"NdpNumeric",0)};
    for(unsigned i=0;i<count;i++) {
        char name[32];snprintf(name,sizeof(name),"Value%u",i);assert(keys[i%3]);
        effects[i]=effect(i%3==0?NDP_HKLM:i%3==1?NDP_HKCU:NDP_HKCR,
                          i%3==0?"Software\\NdpNumeric":"NdpNumeric",name,"");
        effects[i].value.type=types[i];effects[i].value.bytes=types[i]==NDP_DWORD_BIG_ENDIAN?4:types[i]==NDP_QWORD?8:i==2?NDP_DATA:i;
        for(unsigned j=0;j<effects[i].value.bytes;j++) effects[i].value.data[j]=(uint8_t)(j*17+i);
        memset(&before[i],0,sizeof(before[i]));before[i].present=1;
        before[i].type=types[(i+1)%count];before[i].bytes=before[i].type==NDP_DWORD_BIG_ENDIAN?4:before[i].type==NDP_QWORD?8:i;
        for(unsigned j=0;j<before[i].bytes;j++) before[i].data[j]=(uint8_t)(255-j-i);
        assert(!wr_put(&server,keys[i%3],name,before[i].type,before[i].data,before[i].bytes));
    }
    assert(!rb_registry_step(&broker,NULL,NULL,0));
    assert(!prep(&p.io,100,owner,NULL,effects,count,&plan));
    assert(OWNED(plan)->count==count);struct file baseline[FILES];snapshot_files(baseline);
    rb_ndp_close(&p);stop();
    for(unsigned cut=0;cut<=8;cut++) for(unsigned forward=0;forward<2;forward++) {
        restore_files(baseline);start();assert(!rb_ndp_open(&broker,slots[0],0,&p));io_step=0;io_fail=cut;
        assert(rb_ndp_apply(&p,plan,1)==(cut?-EIO:0));io_fail=0;rb_ndp_close(&p);stop();
        start();assert(!rb_ndp_open(&broker,slots[0],0,&p));
        assert(!rb_ndp_apply(&p,plan,forward) && !rb_ndp_apply(&p,plan,forward));
        for(unsigned i=0;i<count;i++) {
            struct ndp_reg_object o=object(&effects[i],100);struct ndp_reg_state s;
            assert(!p.io.read(p.io.ctx,&o,&s,scratch) && s.present);
            assert(s.type==(forward?effects[i].value.type:before[i].type) && s.bytes==(forward?effects[i].value.bytes:before[i].bytes));
            assert(!memcmp(s.data,forward?effects[i].value.data:before[i].data,s.bytes) && !memcmp(s.owner,forward?owner:before[i].owner,32));
        }
        if(forward) {
            /* Removal after a reopened commit restores each typed before-image. */
            assert(!prep(&p.io,100,owner,OWNED(plan),NULL,0,&remove) && !rb_ndp_apply(&p,remove,1));
            rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[0],0,&p));
            for(unsigned i=0;i<count;i++) {
                struct ndp_reg_object o=object(&effects[i],100);struct ndp_reg_state s;
                struct ndp_reg_state b={before[i].present,before[i].type,before[i].bytes,{0},before[i].data};
                memcpy(b.owner,before[i].owner,32);
                assert(!p.io.read(p.io.ctx,&o,&s,scratch) && ndp_reg_state_equal(&s,&b));
            }
        }
        rb_ndp_close(&p);stop();
    }
    restore_files(baseline);for(unsigned i=0;i<FILES;i++) free(baseline[i].data);
    free(remove);free(plan);
    puts("PASS numeric registry types: HKLM/HKCU/HKCR, endian/QWORD/resource/custom types, 256 bytes, 8 hive cuts, both decisions, restart and exact removal");
}
/* fx-ndis round 13: the co-installer capture over the real broker, the
 * Win32 dispatch and the live hive tree (kernel transport mocked as above). */
static int fixed_entropy(void *ctx,void *out,size_t n) { (void)ctx;for(size_t i=0;i<n;i++) ((uint8_t *)out)[i]=(uint8_t)(0xa5^i);return 0; }
struct w32_answer { struct w32r_reply r;uint8_t tail[512]; };
static uint32_t w32(unsigned slot,uint32_t op,uint32_t key,uint32_t index,uint32_t type,uint32_t access,
                    const char *path,const char *name,const void *data,uint32_t bytes,struct w32_answer *a)
{
    uint8_t message[RB_BODY_MAX];size_t p=strlen(path)+1,q=strlen(name)+1;
    struct w32r_request r={.version=W32R_VERSION,.op=op,.key=key,.index=index,.type=type,.access=access,
                           .path_bytes=(uint32_t)p,.name_bytes=(uint32_t)q,.data_bytes=bytes};
    assert(sizeof(r)+p+q+bytes<=sizeof(message));
    memcpy(message,&r,sizeof(r));memcpy(message+sizeof(r),path,p);memcpy(message+sizeof(r)+p,name,q);
    if(bytes) memcpy(message+sizeof(r)+p+q,data,bytes);
    size_t used=0;memset(a,0,sizeof(*a));
    int e=rb_exchange(&broker,slot,RB_WIN32,message,sizeof(r)+p+q+bytes,a,sizeof(*a),&used);
    assert(!e && used>=sizeof(a->r) && a->r.version==W32R_VERSION);
    return a->r.error;
}
static uint32_t wide(const char *text,uint8_t out[256])
{ size_t n=strlen(text);assert(2*n+2<=256);for(size_t i=0;i<=n;i++) { out[2*i]=(uint8_t)text[i];out[2*i+1]=0; }return (uint32_t)(2*n+2); }
static uint32_t open_key(unsigned slot,uint32_t root,const char *path,int create)
{
    struct w32_answer a;uint32_t e=w32(slot,create?W32R_CREATE:W32R_OPEN,root,0,0,0xf003f,path,"",NULL,0,&a);
    return e?0:a.r.key;
}
static void set_text(unsigned slot,uint32_t key,const char *name,const char *text)
{ uint8_t data[256];uint32_t n=wide(text,data);struct w32_answer a;assert(!w32(slot,W32R_SET,key,0,NDP_STRING,0,"",name,data,n,&a)); }
static int has_text(unsigned slot,uint32_t key,const char *name,const char *text)
{
    struct w32_answer a;if(w32(slot,W32R_QUERY,key,0,0,0,"",name,NULL,0,&a)) return 0;
    uint8_t data[256];uint32_t n=wide(text,data);
    return a.r.data_bytes==n && !memcmp(a.tail,data,n);
}
static int wire_op(unsigned slot,unsigned op,const uint8_t *input,size_t n,uint8_t out[64])
{
    int e=upload(slot,RB_NDP_BEGIN,(uint32_t)n,0,NULL,0,out);if(e) return e;
    for(uint32_t at=0;at<n;) {
        uint32_t bytes=(uint32_t)n-at;if(bytes>RB_BODY_MAX-32) bytes=RB_BODY_MAX-32;
        e=upload(slot,RB_NDP_PART,(uint32_t)n,at,input+at,bytes,out);if(e) return e;at+=bytes;
    }
    e=upload(slot,op,(uint32_t)n,0,NULL,0,out);
    if(e) (void)upload(slot,RB_NDP_ABORT,(uint32_t)n,0,NULL,0,out);
    return e;
}
/* fx-ndis round 15: v2 capture records, read through their views. */
static int find_private(const struct ndp_capture *c,uint32_t op,const char *key,const char *name)
{
    for(unsigned i=0;i<c->private_count;i++) {
        uint32_t o;struct ndp_value_view v;assert(ndc_private_at(c,i,&o,&v));
        if(o==op && !strcmp(v.key,key) && !strcmp(v.name,name)) return 1;
    }
    return 0;
}
static int find_effect(const struct ndp_capture *c,uint32_t root,uint32_t op,const char *key,const char *name)
{
    for(unsigned i=0;i<c->effect_count;i++) {
        struct ndp_effect_view e;assert(ndc_effect_at(c,i,&e));
        if(e.root==root && e.operation==op && !strcmp(e.value.key,key) && !strcmp(e.value.name,name)) return 1;
    }
    return 0;
}
static int has_multi(unsigned slot,uint32_t key,const char *name,const char *ids,size_t bytes)
{
    struct w32_answer a;if(w32(slot,W32R_QUERY,key,0,0,0,"",name,NULL,0,&a)) return 0;
    if(a.r.type!=NDP_MULTI_STRING || a.r.data_bytes!=2*bytes) return 0;
    for(size_t i=0;i<bytes;i++) if(a.tail[2*i]!=(uint8_t)ids[i] || a.tail[2*i+1]) return 0;
    return 1;
}
static void nonpci_capture(const struct ndp_manifest *source)
{
    const char hardware[]="SMCF010\0*SMCF010\0",compatible[]="*PNP0510\0";
    const char *location[]={"ISA Plug and Play, instance 7","ACPI firmware, instance 7",
                            "Plug and Play BIOS, instance 7","Root enumerator, instance 7"};
    struct ndp_manifest *m=ndp_manifest_clone(source);assert(m);
    strcpy(m->class_name,NDP_IRDA_CLASS);strcpy(m->class_guid,NDP_IRDA_CLASS_GUID);
    memset(m->hardware_id,0,sizeof(m->hardware_id));strcpy(m->hardware_id,"*SMCF010");
    struct rb_ndp_store binding={NULL,wire_store,fixed_entropy};
    for(unsigned origin=1;origin<=5;origin++) {
        /* Last pass reconstructs a removed ROOT device from its sealed ID. */
        unsigned kind=origin==5?4:origin;
        m->device=(struct ndp_device){.bus=NDP_DEVICE_NONPCI,.slot=kind,.function=7,
                                    .vendor=(19u<<10)|(13u<<5)|3u,.device=0xf010};
        ndp_seal(m);assert(ndp_manifest_valid(m));
        struct ciuki_isa_device row={.version=CIUKI_ISA_DEVICE_VERSION,.size=sizeof(row),.origin=kind};
        row.device.bus=m->device.bus;row.device.slot=kind;row.device.function=7;
        row.device.vendor=m->device.vendor;row.device.device=m->device.device;
        memcpy(row.hardware_ids,hardware,sizeof(hardware));memcpy(row.compatible_ids,compatible,sizeof(compatible));
        capture_isa=origin==5?NULL:&row;capture_isa_queries=0;
        start();unsigned helper;assert(!rb_connect(&broker,3,&helper));broker.ndp=&binding;
        struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));
        struct ndp_reg_plan *plan=empty_plan(100,owner);uint8_t out[64];
        if(origin==2) {
            memset(row.hardware_ids,'X',sizeof(row.hardware_ids));
            assert(rb_ndp_capture_build(&broker,slots[0],&p,m,plan,0,out)==-EILSEQ && !broker.ndp_capture);
            memcpy(row.hardware_ids,hardware,sizeof(hardware));capture_isa_queries=0;
        }
        assert(!rb_ndp_capture_build(&broker,slots[0],&p,m,plan,0,out));
        assert(capture_isa_queries==(origin==5?1u:2u)); /* One shared identity snapshot. */
        rb_ndp_close(&p);free(plan);
        struct w32_answer a;
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",out+16,16,&a));
        char instance[96],key[160];dp_instance_id(&m->device,instance);
        snprintf(key,sizeof(key),"System\\CurrentControlSet\\Enum\\%s",instance);
        uint32_t device=open_key(helper,W32R_HKLM,key,0);assert(device);
        assert(has_text(helper,device,"Class",NDP_IRDA_CLASS) && has_text(helper,device,"ClassGUID",NDP_IRDA_CLASS_GUID));
        assert(has_text(helper,device,"LocationInformation",location[kind-1]));
        assert(has_multi(helper,device,"HardwareID",origin==5?"*SMCF010\0":hardware,origin==5?10:sizeof(hardware)));
        assert(has_multi(helper,device,"CompatibleIDs",origin==5?"\0":compatible,origin==5?2:sizeof(compatible)));
        assert(!wr_walk(&server,0,key));
        rb_ndp_capture_abort(&broker,slots[0]);broker.ndp=NULL;rb_disconnect(&broker,helper);stop();
    }
    capture_isa=NULL;free(m);
    puts("PASS fx-ndis round 34 non-PCI helper identity: CM hardware/compatible lists, Infrared class, ISA/ACPI/BIOS/ROOT locations, removed ROOT ID, detached views");
}
static void coinstaller_capture(void)
{
    staged_capture=1;
    struct staged_package *s=calloc(1,sizeof(*s));struct dp_plan *parsed=malloc(sizeof(*parsed));
    struct ndp_manifest *captured=calloc(1,NDP_MANIFEST_MAX);assert(s && parsed && captured);
    const struct ndp_device d={.vendor=0x1234,.device=0x5678};char reason[160];
    assert(!dp_parse(parsed,"model.inf",&d,2,staged_fetch,NULL,reason));memcpy(&s->manifest,&parsed->manifest,parsed->manifest.size);free(parsed);
    for(unsigned i=0;i<s->manifest.file_count;i++) {
        const uint8_t *data;size_t n;assert(!staged_bytes(s->manifest.files[i].name,&data,&n));
        s->manifest.files[i].bytes=(uint32_t)n;sha256(data,n,s->manifest.files[i].hash);
    }
    ndp_seal(&s->manifest);assert(ndp_manifest_valid(&s->manifest) && s->manifest.helper_count==1);
    struct ndp_manifest *base=ndp_manifest_clone(&s->manifest);assert(base);
    start();unsigned helper,stranger;assert(!rb_connect(&broker,3,&helper) && !rb_connect(&broker,4,&stranger));
    struct rb_ndp_store binding={NULL,wire_store,fixed_entropy};broker.ndp=&binding;wire_next=s;wire_old=NULL;
    const char root[]="/media/driver";
    size_t n=32+s->manifest.size+s->manifest.file_count*192+sizeof(root);
    uint8_t *input=calloc(1,n),out[64];assert(input);
    rb_put32(input,1);rb_put32(input+8,s->manifest.size);rb_put32(input+12,s->manifest.file_count*192);
    memcpy(input+32,&s->manifest,s->manifest.size);
    for(unsigned i=0;i<s->manifest.file_count;i++) strcpy((char *)input+32+s->manifest.size+i*192,s->manifest.files[i].name);
    memcpy(input+n-sizeof(root),root,sizeof(root));
    /* No EXECUTE before the co-installers ran: nothing reaches the kernel. */
    unsigned opens=store_opens;
    assert(wire_op(slots[0],RB_NDP_EXECUTE,input,n,out)==-EOPNOTSUPP && store_opens==opens);
    assert(!wire_op(slots[0],RB_NDP_CAPTURE,input,n,out));
    assert(rb_get32(out)==1 && rb_get32(out+8)==1 && !memcmp(out+32,base->seal,32));
    uint8_t token[16];memcpy(token,out+16,16);
    assert(store_opens==store_closes && !store_active && broker.ndp_capture);
    assert(wire_op(slots[1],RB_NDP_CAPTURE,input,n,out)==-EBUSY);
    assert(!wr_walk(&server,0,"System\\CurrentControlSet\\Enum"));   /* live registry untouched */
    /* A handle the helper opened on the live registry before it joined. */
    uint32_t live_handle=open_key(helper,W32R_HKLM,"Software",0);assert(live_handle && live_handle<WR_NDP_DETACHED_IDS);
    /* JOIN: the installing user's other process with the token, once. */
    struct w32_answer a;uint8_t wrong[16];memcpy(wrong,token,16);wrong[3]^=1;
    assert(w32(stranger,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a)==5);
    assert(w32(slots[0],W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a)==5);
    assert(w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",wrong,16,&a)==5);
    assert(w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,8,&a)==87);
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a));
    assert(w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a)==5);
    /* The helper sees the device; any other process sees the live registry. */
    char device[160];
    snprintf(device,sizeof(device),"System\\CurrentControlSet\\Enum\\PCI\\VEN_1234&DEV_5678&SUBSYS_00000000&REV_00");
    uint32_t enum_key=open_key(helper,W32R_HKLM,device,0);assert(enum_key>WR_NDP_DETACHED_IDS);
    /* The live handle names nothing in the view (never another key). */
    assert(w32(helper,W32R_ENUM_KEY,live_handle,0,0,0,"","",NULL,0,&a)==6);
    assert(w32(helper,W32R_ENUM_KEY,enum_key,0,0,0,"","",NULL,0,&a)==0);
    char instance[200];snprintf(instance,sizeof(instance),"%s\\%s",device,(const char *)a.tail);
    uint32_t instance_key=open_key(helper,W32R_HKLM,instance,0);assert(instance_key);
    assert(has_text(helper,instance_key,"ClassGUID","{4D36E972-E325-11CE-BFC1-08002BE10318}") && has_text(helper,instance_key,"Class","Net"));
    assert(!open_key(stranger,W32R_HKLM,device,0));
    assert(w32(helper,W32R_OPEN,W32R_HKU,0,0,0x20019,"","",NULL,0,&a)==5);   /* never HKU */
    /* Default handlers in SetupAPI's order. */
    assert(w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x02,0,"","",NULL,0,&a)==5);
    assert(w32(stranger,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x22,0,"","",NULL,0,&a)==5);
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x22,0,"","",NULL,0,&a));
    const char driver[]="System\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\0000";
    uint32_t driver_key=open_key(helper,W32R_HKLM,driver,0);assert(driver_key);
    assert(!w32(helper,W32R_QUERY,driver_key,0,0,0,"","CoInstallers32",NULL,0,&a) && a.r.type==NDP_MULTI_STRING);
    assert(has_text(helper,instance_key,"Driver","{4D36E972-E325-11CE-BFC1-08002BE10318}\\0000"));
    /* Pre-processing writes the default handler then overwrites. */
    uint32_t model=open_key(helper,W32R_HKLM,"Software\\CaptureModel",1);assert(model);
    set_text(helper,model,"Machine","helper-pre");set_text(helper,driver_key,"Speed","100");
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x20,0,"","",NULL,0,&a));
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x02,0,"","",NULL,0,&a));
    assert(has_text(helper,model,"Machine","declared") && has_text(helper,driver_key,"Speed","auto"));
    assert(has_text(helper,driver_key,"DriverVersion","8.1.2.3") && has_text(helper,driver_key,"MatchingDeviceId","pci\\ven_1234&dev_5678"));
    /* Post-processing: private, device-property and global changes. */
    set_text(helper,driver_key,"Teaming","on");
    assert(!w32(helper,W32R_DELETE_VALUE,driver_key,0,0,0,"","Speed",NULL,0,&a));
    set_text(helper,instance_key,"FriendlyName","Card #2");
    /* SetupDiOpenDevRegKey(DIREG_DEV): the instance's Device Parameters. */
    char parameters[260];snprintf(parameters,sizeof(parameters),"%s\\Device Parameters",instance);
    uint32_t dev_params=open_key(helper,W32R_HKLM,parameters,1);assert(dev_params);set_text(helper,dev_params,"InterruptModeration","1");
    uint32_t tool=open_key(helper,W32R_HKLM,"Software\\Vendor\\Tool",1);assert(tool);
    uint32_t one=1;assert(!w32(helper,W32R_SET,tool,0,NDP_DWORD,0,"","Installed",&one,4,&a));
    assert(open_key(helper,W32R_HKLM,"Software\\Vendor\\Empty",1));
    uint32_t personal=open_key(helper,W32R_HKCU,"Software\\Vendor",1);assert(personal);set_text(helper,personal,"User","x");
    assert(!w32(helper,W32R_FLUSH,personal,0,0,0,"","",NULL,0,&a));
    assert(!wr_walk(&server,0,"Software\\Vendor") && !wr_walk(&server,0,"Software\\CaptureModel"));
    /* END: only the owner; the net changes in tree order. */
    assert(upload(stranger,RB_NDP_CAPTURE_END,0,0,NULL,0,out)==-ENOENT);
    assert(!upload(slots[0],RB_NDP_CAPTURE_END,0,0,NULL,0,out));
    const struct ndp_capture *c=rb_ndp_capture_take(&broker,slots[0],base);assert(c);
    assert(rb_get32(out+4)==c->effect_count && rb_get32(out+8)==c->private_count && !memcmp(out+32,dp_capture_seal_of(c),32));
    assert(c->dif_count==3 && c->dif[0].code==0x22 && c->dif[2].code==0x02);
    assert(find_private(c,NDC_SET,"adapter/","Teaming") && find_private(c,NDC_DELETE,"adapter/","Speed") &&
           find_private(c,NDC_SET,"device/","FriendlyName") && find_private(c,NDC_KEY,"device/Device Parameters","") &&
           find_private(c,NDC_SET,"device/Device Parameters","InterruptModeration") && c->private_count==5);
    assert(find_effect(c,NDP_HKLM,NDP_REG_KEY,"Software\\Vendor","") && find_effect(c,NDP_HKLM,NDP_REG_SET,"Software\\Vendor\\Tool","Installed") &&
           find_effect(c,NDP_HKLM,NDP_REG_KEY,"Software\\Vendor\\Empty","") && find_effect(c,NDP_HKCU,NDP_REG_SET,"Software\\Vendor","User"));
    assert(!find_effect(c,NDP_HKLM,NDP_REG_SET,"Software\\CaptureModel","Machine")); /* the INF's value won */
    assert(rb_ndp_capture_helper(&broker,helper)==0);   /* the view is gone */
    assert(!dp_capture_apply(captured,NDP_MANIFEST_MAX,base,c,reason) && captured->effect_count==base->effect_count+c->effect_count);
    /* A client never uploads a captured manifest. */
    {
        size_t m=32+captured->size+captured->file_count*192+sizeof(root);uint8_t *upload=calloc(1,m);assert(upload);
        rb_put32(upload,1);rb_put32(upload+8,captured->size);rb_put32(upload+12,captured->file_count*192);
        memcpy(upload+32,captured,captured->size);
        for(unsigned i=0;i<captured->file_count;i++) strcpy((char *)upload+32+captured->size+i*192,captured->files[i].name);
        memcpy(upload+m-sizeof(root),root,sizeof(root));
        assert(wire_op(slots[0],RB_NDP_PREPARE,upload,m,out)==-EINVAL);free(upload);
    }
    /* EXECUTE stages the INF manifest with this capture applied and verifies
     * it against the staged INF; this fixture has no durable journal, so the
     * transaction stops at its checkpoint and faults the broker. */
    memcpy(&s->manifest,captured,captured->size);opens=store_opens;
    int e=wire_op(slots[0],RB_NDP_EXECUTE,input,n,out);
    assert(e==-ENOSYS && store_opens==opens+1 && store_opens==store_closes && !broker.ndp_capture && broker.faulted);
    memcpy(&s->manifest,base,base->size);broker.ndp=NULL;rb_disconnect(&broker,helper);rb_disconnect(&broker,stranger);stop();
    /* fx-ndis round 14 (lead decision 5): removing the installed package
     * first runs its co-installers for DIF_REMOVE on a capture of the
     * installed device; their global changes are kept as unowned changes of
     * the removal, their private ones go with the device. */
    {
        /* The installed package without global declarations (an installed
         * package with them carries its ownership ledger). */
        while(s->manifest.effect_count) assert(!ndp_test_drop_effect(&s->manifest,NDP_MANIFEST_MAX));
        ndp_seal(&s->manifest);assert(ndp_manifest_valid(&s->manifest));
        start();assert(!rb_connect(&broker,3,&helper));broker.ndp=&binding;wire_next=NULL;wire_old=s;
        uint8_t removal[68]={0};rb_put32(removal,1);rb_put32(removal+4,1);rb_put32(removal+8,36);memcpy(removal+32,&s->manifest.device,32);
        assert(wire_op(slots[0],RB_NDP_EXECUTE,removal,sizeof(removal),out)==-EOPNOTSUPP);   /* not before DIF_REMOVE ran */
        assert(!wire_op(slots[0],RB_NDP_CAPTURE,removal,sizeof(removal),out));
        assert(rb_get32(out+4)==NDS_OLD && rb_get32(out+8)==s->manifest.helper_count && !memcmp(out+32,s->manifest.seal,32));
        memcpy(token,out+16,16);
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a));
        uint32_t ikey=open_key(helper,W32R_HKLM,instance,0),dkey=open_key(helper,W32R_HKLM,driver,0);
        assert(ikey && dkey && has_text(helper,ikey,"Driver","{4D36E972-E325-11CE-BFC1-08002BE10318}\\0000"));
        assert(has_text(helper,dkey,"Speed","auto") && has_text(helper,dkey,"MatchingDeviceId","pci\\ven_1234&dev_5678"));
        assert(!w32(helper,W32R_QUERY,dkey,0,0,0,"","CoInstallers32",NULL,0,&a) && a.r.type==NDP_MULTI_STRING);
        assert(w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x22,0,"","",NULL,0,&a)==5);   /* not an installation */
        assert(w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x02,0,"","",NULL,0,&a)==5);
        uint32_t log=open_key(helper,W32R_HKLM,"Software\\Vendor\\Uninstall",1);assert(log);set_text(helper,log,"Removed","yes");
        set_text(helper,dkey,"Teaming","off");
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x05,0,"","",NULL,0,&a));
        assert(!open_key(helper,W32R_HKLM,instance,0) && !open_key(helper,W32R_HKLM,driver,0));   /* SetupDiRemoveDevice */
        assert(!wr_walk(&server,0,"Software\\Vendor\\Uninstall"));   /* live registry untouched */
        assert(!upload(slots[0],RB_NDP_CAPTURE_END,0,0,NULL,0,out));
        const struct ndp_capture *rc=rb_ndp_capture_take(&broker,slots[0],&s->manifest);
        assert(rc && rc->reserved==NDC_REMOVAL && !rc->private_count && rc->effect_count>=1 &&
               find_effect(rc,NDP_HKLM,NDP_REG_SET,"Software\\Vendor\\Uninstall","Removed"));
        assert(dp_capture_apply(captured,NDP_MANIFEST_MAX,base,rc,reason)==-EILSEQ);   /* never an installation's */
        /* The removal plan undoes nothing it does not own and applies the
         * change unowned. */
        struct rb_ndp_participant rp;struct ndp_reg_plan *rplan=NULL;
        assert(!rb_ndp_open(&broker,slots[1],0,&rp));
        struct rb_ndp_package installed={&s->manifest,staged_read,s,rc};
        assert(!rprep(&rp,NULL,&installed,owner,&rplan,reason) && ndp_reg_plan_valid(rplan) && !OWNED(rplan)->count);
        unsigned seen=0;static const uint8_t none[32];
        const struct ndp_reg_change *rc_changes=ndp_reg_plan_changes(rplan);
        for(unsigned i=0;i<rplan->count;i++) if(!strcmp(rc_changes[i].object.name,"Removed")) {
            assert(rc_changes[i].after.present && !memcmp(rc_changes[i].after.owner,none,32) && !rc_changes[i].before.present);seen++;
        }
        assert(seen==1);rb_ndp_close(&rp);free(rplan);
        opens=store_opens;e=wire_op(slots[0],RB_NDP_EXECUTE,removal,sizeof(removal),out);
        assert(e==-ENOSYS && store_opens==opens+1 && store_opens==store_closes && !broker.ndp_capture && broker.faulted);
        broker.ndp=NULL;rb_disconnect(&broker,helper);stop();wire_old=NULL;wire_next=s;
        memcpy(&s->manifest,base,base->size);
    }
    nonpci_capture(base);free(base);
    /* The session dies with its owner's link, and with the broker. */
    start();assert(!rb_connect(&broker,3,&helper));broker.ndp=&binding;
    assert(!wire_op(slots[0],RB_NDP_CAPTURE,input,n,out) && broker.ndp_capture);
    rb_disconnect(&broker,slots[0]);assert(!broker.ndp_capture);
    assert(!rb_connect(&broker,1,&slots[0]));assert(!wire_op(slots[0],RB_NDP_CAPTURE,input,n,out));
    assert(!upload(slots[0],RB_NDP_CAPTURE_ABORT,0,0,NULL,0,out) && !broker.ndp_capture);
    assert(!wire_op(slots[0],RB_NDP_CAPTURE,input,n,out));
    assert(upload(slots[0],RB_NDP_CAPTURE_END,0,0,NULL,0,out)==-EPROTO);   /* no helper ran */
    broker.ndp=NULL;rb_disconnect(&broker,helper);stop();assert(!broker.ndp_capture);
    free(input);free(captured);free(s);staged_capture=0;
    puts("PASS fx-ndis round 13 co-installer capture: detached view, token join, SetupAPI default-handler order, net changes, EXECUTE applies the record; round 14 DIF_REMOVE capture applied unowned");
}
/* fx-ndis round 31 (lead decision 3): a protocol package's notify-object
 * capture. Its HKR is the component's instance key (Control\\Class\\
 * {NetTrans}\\0000, NetCfgInstanceId), it has no devnode; the per-binding keys below
 * Services\\<service>\\Parameters\\Adapters become "binding/<adapter>"
 * private values and a virtual adapter slot's driver key "instance/<GUID>". */
static void component_capture(void)
{
    staged_component=1;
    struct staged_package *s=calloc(1,sizeof(*s));struct dp_plan *parsed=malloc(sizeof(*parsed));
    struct ndp_manifest *captured=calloc(1,NDP_MANIFEST_MAX);assert(s && parsed && captured);char reason[160];
    int pe=dp_parse_component_media(parsed,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,staged_fetch,NULL,reason);
    if(pe) fprintf(stderr,"component parse: %d %s\n",pe,reason);
    assert(!pe);memcpy(&s->manifest,&parsed->manifest,parsed->manifest.size);free(parsed);
    for(unsigned i=0;i<s->manifest.file_count;i++) {
        const uint8_t *data;size_t n;assert(!staged_bytes(s->manifest.files[i].name,&data,&n));
        s->manifest.files[i].bytes=(uint32_t)n;sha256(data,n,s->manifest.files[i].hash);
    }
    ndp_seal(&s->manifest);assert(ndp_manifest_valid(&s->manifest) && ndp_notify_helper(&s->manifest)==0);
    struct ndp_manifest *base=ndp_manifest_clone(&s->manifest);assert(base);
    start();unsigned helper;assert(!rb_connect(&broker,3,&helper));
    struct rb_ndp_store binding={NULL,wire_store,fixed_entropy};broker.ndp=&binding;wire_next=s;wire_old=NULL;
    const char root[]="/media/driver";
    size_t n=32+s->manifest.size+s->manifest.file_count*192+sizeof(root);
    uint8_t *input=calloc(1,n),out[64];assert(input);
    rb_put32(input,1);rb_put32(input+8,s->manifest.size);rb_put32(input+12,s->manifest.file_count*192);
    memcpy(input+32,&s->manifest,s->manifest.size);
    for(unsigned i=0;i<s->manifest.file_count;i++) strcpy((char *)input+32+s->manifest.size+i*192,s->manifest.files[i].name);
    memcpy(input+n-sizeof(root),root,sizeof(root));
    assert(!wire_op(slots[0],RB_NDP_CAPTURE,input,n,out) && rb_get32(out+8)==1);
    uint8_t token[16];memcpy(token,out+16,16);
    struct w32_answer a;assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a));
    /* The class installer's part: no CoInstallers32 (the notify object is no co-installer), the component key. */
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x22,0,"","",NULL,0,&a));
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x02,0,"","",NULL,0,&a));
    char instance[39],component[200];ndp_component_guid(s->manifest.package,instance);
    snprintf(component,sizeof(component),"System\\CurrentControlSet\\Control\\Class\\{4D36E975-E325-11CE-BFC1-08002BE10318}\\0000");
    uint32_t hkr=open_key(helper,W32R_HKLM,component,0);
    if(!hkr) {
        uint32_t net=open_key(helper,W32R_HKLM,"System\\CurrentControlSet\\Control\\Network",0);
        fprintf(stderr,"component key missing: %s (network key %u)\n",component,net);
        for(unsigned i=0;net && i<8;i++) { if(w32(helper,W32R_ENUM_KEY,net,i,0,0,"","",NULL,0,&a)) break;fprintf(stderr,"  sub %s\n",(const char *)a.tail); }
    }
    assert(hkr);
    assert(has_text(helper,hkr,"ComponentId","iansprotocol") && has_text(helper,hkr,"Description","ANS Protocol") &&
           has_text(helper,hkr,"NetCfgInstanceId",instance));
    assert(w32(helper,W32R_QUERY,hkr,0,0,0,"","CoInstallers32",NULL,0,&a)==2 && w32(helper,W32R_QUERY,hkr,0,0,0,"","MatchingDeviceId",NULL,0,&a)==2);
    char ndi[240];snprintf(ndi,sizeof(ndi),"%s\\Ndi",component);uint32_t ndi_key=open_key(helper,W32R_HKLM,ndi,0);
    assert(ndi_key && has_text(helper,ndi_key,"Service","iANSProtocol"));
    /* The notify object: a virtual adapter in slot 0 (ndhelper's
     * INetCfgClassSetup::Install values), its name in an adapter's
     * UpperBindings, a protocol parameter and a global value. */
    char slot_guid[39],number[5],slot_key[160],upper[64];ndp_virtual_slot(s->manifest.package,0,slot_guid,number);
    snprintf(slot_key,sizeof(slot_key),"System\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\%s",number);
    uint32_t vk=open_key(helper,W32R_HKLM,slot_key,1);assert(vk);
    set_text(helper,vk,"ComponentId","iansminiport");set_text(helper,vk,"NetCfgInstanceId",slot_guid);set_text(helper,vk,"VlanID","5");
    const struct ndp_device adapter={.bus=2,.slot=3,.vendor=0x8086,.device=0x100e};char adapter_guid[39],per[220];
    ndp_adapter_guid(&adapter,adapter_guid);
    snprintf(per,sizeof(per),"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters\\Adapters\\%s",adapter_guid);
    uint32_t pk=open_key(helper,W32R_HKLM,per,1);assert(pk);
    snprintf(upper,sizeof(upper),"\\Device\\%s",slot_guid);set_text(helper,pk,"UpperBindings",upper);
    uint32_t params=open_key(helper,W32R_HKLM,"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters",1);assert(params);
    set_text(helper,params,"TeamMode","1");
    uint32_t tool=open_key(helper,W32R_HKLM,"Software\\Intel\\ANS",1);assert(tool);set_text(helper,tool,"Installed","1");
    int ended=upload(slots[0],RB_NDP_CAPTURE_END,0,0,NULL,0,out);
    if(ended) fprintf(stderr,"component END: %d\n",ended);
    assert(!ended);
    const struct ndp_capture *c=rb_ndp_capture_take(&broker,slots[0],base);assert(c);
    char key[128];snprintf(key,sizeof(key),"binding/%s",adapter_guid);
    assert(find_private(c,NDC_KEY,key,"") && find_private(c,NDC_SET,key,"UpperBindings"));
    snprintf(key,sizeof(key),"instance/%s",slot_guid);
    assert(find_private(c,NDC_KEY,key,"") && find_private(c,NDC_SET,key,"ComponentId") && find_private(c,NDC_SET,key,"VlanID"));
    assert(find_private(c,NDC_SET,"service/Parameters","TeamMode"));
    assert(find_effect(c,NDP_HKLM,NDP_REG_SET,"Software\\Intel\\ANS","Installed"));
    /* The record applies: the new private views are valid v11 keys. */
    int ae=dp_capture_apply(captured,NDP_MANIFEST_MAX,base,c,reason);
    if(ae) fprintf(stderr,"component apply: %d %s\n",ae,reason);
    assert(!ae && ndp_manifest_valid(captured));
    unsigned bound=0;
    for(unsigned i=0;i<captured->parameter_count;i++) {
        struct ndp_value_view v;assert(ndp_value_at(captured,i,&v));
        if(!strncmp(v.key,"binding/",8) && !strcmp(v.name,"UpperBindings") && v.bytes==strlen(upper)+1 && !memcmp(v.data,upper,v.bytes)) bound++;
    }
    assert(bound==1);
    /* fx-ndis round 32: a reconfiguration of the installed package (the Network panel's Properties,
     * or Device Manager removing the virtual adapter): the same INF-only upload in mode 2 with the
     * installed record as the old package. The view holds the installed configuration; the notify
     * object changes VlanID and removes UpperBindings and the virtual adapter's other key value; the
     * new record is the complete configuration relative to the INF, with the global effect carried. */
    {
        /* The captured global effect is carried into a reconfiguration's record (renumbered, its order kept). */
        struct dp_capture_builder carry;memset(&carry,0,sizeof(carry));
        /* The notify run's four (Software\\Intel, its ANS key, Installed, the Net class key it created). */
        assert(!dp_capture_carry_effects(&carry,captured,base->inf) && carry.build.effect_count==captured->effect_count-base->effect_count);
        assert(carry.build.effect_count==4);
        struct ndp_capture *carried=NULL;
        assert(!dp_capture_finish(&carry,base->seal,0,NULL,0,&carried) && carried->effect_count==4);
        assert(find_effect(carried,NDP_HKLM,NDP_REG_SET,"Software\\Intel\\ANS","Installed"));
        free(carried);dp_capture_builder_free(&carry);
        /* The installed package without global declarations (an installed package with them carries its
         * ownership ledger, which this fixture has not). */
        struct staged_package *old=calloc(1,sizeof(*old));assert(old);
        memcpy(&old->manifest,captured,captured->size);wire_old=old;wire_next=s;
        while(old->manifest.effect_count) assert(!ndp_test_drop_effect(&old->manifest,NDP_MANIFEST_MAX));
        old->manifest.tail.kind=captured->tail.kind;          /* the rebuilt tail header keeps the package's kind */
        ndp_seal(&old->manifest);assert(ndp_manifest_valid(&old->manifest));
        rb_ndp_capture_abort(&broker,slots[0]);          /* the first session's record is no longer needed */
        rb_put32(input+4,2);
        int ce=wire_op(slots[0],RB_NDP_CAPTURE,input,n,out);
        if(ce) fprintf(stderr,"reconfiguration CAPTURE: %d\n",ce);
        assert(!ce && rb_get32(out+8)==1);
        memcpy(token,out+16,16);
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a));
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x22,0,"","",NULL,0,&a));
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x02,0,"","",NULL,0,&a));
        /* The installed configuration, as the notify object reads it. */
        vk=open_key(helper,W32R_HKLM,slot_key,0);assert(vk && has_text(helper,vk,"VlanID","5") && has_text(helper,vk,"ComponentId","iansminiport"));
        pk=open_key(helper,W32R_HKLM,per,0);assert(pk && has_text(helper,pk,"UpperBindings",upper));
        params=open_key(helper,W32R_HKLM,"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters",0);assert(params && has_text(helper,params,"TeamMode","1"));
        set_text(helper,vk,"VlanID","7");
        assert(!w32(helper,W32R_DELETE_VALUE,pk,0,0,0,"","UpperBindings",NULL,0,&a));
        assert(!w32(helper,W32R_DELETE_VALUE,vk,0,0,0,"","ComponentId",NULL,0,&a));
        assert(!upload(slots[0],RB_NDP_CAPTURE_END,0,0,NULL,0,out));
        c=rb_ndp_capture_take(&broker,slots[0],base);assert(c);
        snprintf(key,sizeof(key),"instance/%s",slot_guid);
        assert(find_private(c,NDC_SET,key,"VlanID") && find_private(c,NDC_SET,key,"NetCfgInstanceId") && !find_private(c,NDC_SET,key,"ComponentId"));
        assert(find_private(c,NDC_SET,"service/Parameters","TeamMode"));
        snprintf(key,sizeof(key),"binding/%s",adapter_guid);
        assert(find_private(c,NDC_KEY,key,"") && !find_private(c,NDC_SET,key,"UpperBindings"));
        struct ndp_manifest *again=calloc(1,NDP_MANIFEST_MAX);assert(again);
        ae=dp_capture_apply(again,NDP_MANIFEST_MAX,base,c,reason);
        if(ae) fprintf(stderr,"reconfiguration apply: %d %s\n",ae,reason);
        assert(!ae && ndp_manifest_valid(again));
        unsigned vlan=0,uppers=0;
        for(unsigned i=0;i<again->parameter_count;i++) {
            struct ndp_value_view v;assert(ndp_value_at(again,i,&v));
            if(!strncmp(v.key,"instance/",9) && !strcmp(v.name,"VlanID") && v.bytes==2 && v.data[0]=='7') vlan++;
            if(!strcmp(v.name,"UpperBindings")) uppers++;
        }
        assert(vlan==1 && !uppers);
        free(again);rb_ndp_capture_abort(&broker,slots[0]);
        /* Mode 2 is refused for a package that is not installed, and for a device package. */
        wire_old=NULL;
        assert(wire_op(slots[0],RB_NDP_CAPTURE,input,n,out)==-EINVAL);
        rb_put32(input+4,3);assert(wire_op(slots[0],RB_NDP_CAPTURE,input,n,out)==-EINVAL);
        rb_put32(input+4,0);wire_old=NULL;free(old);
    }
    broker.ndp=NULL;rb_disconnect(&broker,helper);stop();
    free(base);free(input);free(captured);free(s);staged_component=0;
    puts("PASS fx-ndis round 31 notify-object capture: network component key, per-binding and virtual-slot private views, global effects");
    puts("PASS fx-ndis round 32 reconfiguration capture: installed configuration in the view, complete record relative to the INF, "
         "captured global effects carried, mode 2 refused without the installed package");
}
/* fx-ndis round 33 (agent D, lead decision 5): settings written through another component's notify
 * object (RaisePropertyUi on it; ndhelper announces it with W32R_CAPTURE_OWNER) are that component's:
 * END names it, the initiator's record keeps only its own changes, and the split at EXECUTE gives the
 * other component's package its own record (its Parameters below its service key, the global value its
 * object wrote, over its installed configuration). A write the other object makes below the initiator's
 * own keys stays the initiator's; two other components refuse END. */
static void owner_capture(void)
{
    staged_component=1;
    struct staged_package *s=calloc(1,sizeof(*s));struct dp_plan *parsed=malloc(sizeof(*parsed));char reason[160];
    assert(s && parsed);
    assert(!dp_parse_component_media(parsed,"ansp.inf","iANSProtocol",2,0x0409u,NULL,0,staged_fetch,NULL,reason));
    memcpy(&s->manifest,&parsed->manifest,parsed->manifest.size);free(parsed);
    for(unsigned i=0;i<s->manifest.file_count;i++) {
        const uint8_t *data;size_t n;assert(!staged_bytes(s->manifest.files[i].name,&data,&n));
        s->manifest.files[i].bytes=(uint32_t)n;sha256(data,n,s->manifest.files[i].hash);
    }
    ndp_seal(&s->manifest);
    struct ndp_manifest *base=ndp_manifest_clone(&s->manifest),*other=ndp_manifest_clone(&s->manifest),*wrong=ndp_manifest_clone(&s->manifest);
    assert(base && other && wrong);
    strcpy(other->package,"fxother");strcpy(other->service,"FxOther");strcpy(other->hardware_id,"fx_other");ndp_seal(other);
    strcpy(wrong->package,"fxwrong");strcpy(wrong->service,"FxWrong");strcpy(wrong->hardware_id,"fx_wrong");ndp_seal(wrong);
    assert(ndp_manifest_valid(other) && ndp_manifest_valid(wrong));
    uint8_t guid[16],guid2[16];assert(!rb_ndp_component_guid(other,guid) && !rb_ndp_component_guid(wrong,guid2));
    start();unsigned helper;assert(!rb_connect(&broker,3,&helper));
    struct rb_ndp_store binding={NULL,wire_store,fixed_entropy};broker.ndp=&binding;wire_next=s;wire_old=NULL;
    const char root[]="/media/driver";
    size_t n=32+s->manifest.size+s->manifest.file_count*192+sizeof(root);
    uint8_t *input=calloc(1,n),out[64],token[16];assert(input);
    rb_put32(input,1);rb_put32(input+8,s->manifest.size);rb_put32(input+12,s->manifest.file_count*192);
    memcpy(input+32,&s->manifest,s->manifest.size);
    for(unsigned i=0;i<s->manifest.file_count;i++) strcpy((char *)input+32+s->manifest.size+i*192,s->manifest.files[i].name);
    memcpy(input+n-sizeof(root),root,sizeof(root));
    struct w32_answer a;
    for(unsigned round=0;round<2;round++) {
        assert(!wire_op(slots[0],RB_NDP_CAPTURE,input,n,out));memcpy(token,out+16,16);
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a));
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x22,0,"","",NULL,0,&a));
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x02,0,"","",NULL,0,&a));
        uint32_t params=open_key(helper,W32R_HKLM,"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters",1);assert(params);
        set_text(helper,params,"TeamMode","1");
        /* The other component's notify object (its creation to its release). */
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_OWNER,0,0,"","",guid,16,&a));
        assert(w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_OWNER,0,0,"","",guid,8,&a)==87);   /* not a GUID */
        uint32_t bp=open_key(helper,W32R_HKLM,"System\\CurrentControlSet\\Services\\FxOther\\Parameters",1);assert(bp);
        set_text(helper,bp,"Speed","100");
        uint32_t vendor=open_key(helper,W32R_HKLM,"Software\\FxVendor",1);assert(vendor);set_text(helper,vendor,"Configured","1");
        set_text(helper,params,"TeamMode","2");          /* below the initiator's own key: the initiator's */
        if(round) {
            /* A second other component: refused at END. */
            assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_OWNER,0,0,"","",guid2,16,&a));
            uint32_t wk=open_key(helper,W32R_HKLM,"Software\\FxWrongVendor",1);assert(wk);set_text(helper,wk,"Set","1");
        }
        assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_OWNER,0,0,"","",NULL,0,&a));
        uint32_t tool=open_key(helper,W32R_HKLM,"Software\\Intel\\ANS",1);assert(tool);set_text(helper,tool,"Installed","1");
        int ended=upload(slots[0],RB_NDP_CAPTURE_END,0,0,NULL,0,out);
        if(round) { assert(ended==-EXDEV);rb_ndp_capture_abort(&broker,slots[0]);continue; }
        assert(!ended && !memcmp(out+16,guid,16));
        rb_ndp_capture_abort(&broker,slots[0]);
    }
    /* Both sessions are gone: run round 0's once more for the split. */
    assert(!wire_op(slots[0],RB_NDP_CAPTURE,input,n,out));memcpy(token,out+16,16);
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_JOIN,0,0,"","",token,16,&a));
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x22,0,"","",NULL,0,&a));
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_PHASE,0x02,0,"","",NULL,0,&a));
    uint32_t params=open_key(helper,W32R_HKLM,"System\\CurrentControlSet\\Services\\iANSProtocol\\Parameters",1);set_text(helper,params,"TeamMode","1");
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_OWNER,0,0,"","",guid,16,&a));
    uint32_t bp=open_key(helper,W32R_HKLM,"System\\CurrentControlSet\\Services\\FxOther\\Parameters",1);set_text(helper,bp,"Speed","100");
    uint32_t vendor=open_key(helper,W32R_HKLM,"Software\\FxVendor",1);set_text(helper,vendor,"Configured","1");
    set_text(helper,params,"TeamMode","2");
    assert(!w32(helper,W32R_DRIVER_CAPTURE,0,W32R_CAPTURE_OWNER,0,0,"","",NULL,0,&a));
    uint32_t tool=open_key(helper,W32R_HKLM,"Software\\Intel\\ANS",1);set_text(helper,tool,"Installed","1");
    assert(!upload(slots[0],RB_NDP_CAPTURE_END,0,0,NULL,0,out) && !memcmp(out+16,guid,16));
    /* EXECUTE without the other component's package has no record for its settings. */
    assert(!rb_ndp_capture_take(&broker,slots[0],base));
    const struct ndp_capture *mine=NULL,*theirs=NULL;
    assert(rb_ndp_capture_split(&broker,slots[0],base,NULL,NULL,&mine,&theirs)==-EXDEV);
    assert(rb_ndp_capture_split(&broker,slots[0],base,wrong,NULL,&mine,&theirs)==-EXDEV);
    assert(!rb_ndp_capture_split(&broker,slots[0],base,other,NULL,&mine,&theirs) && mine && theirs);
    assert(find_private(mine,NDC_SET,"service/Parameters","TeamMode") && find_effect(mine,NDP_HKLM,NDP_REG_SET,"Software\\Intel\\ANS","Installed"));
    assert(!find_effect(mine,NDP_HKLM,NDP_REG_SET,"Software\\FxVendor","Configured") && !find_private(mine,NDC_SET,"service/Parameters","Speed"));
    assert(find_private(theirs,NDC_SET,"service/Parameters","Speed") && find_effect(theirs,NDP_HKLM,NDP_REG_SET,"Software\\FxVendor","Configured"));
    assert(!find_private(theirs,NDC_SET,"service/Parameters","TeamMode"));
    /* With its installed record: its configuration first (a value the INF does not have), then its new settings. */
    struct ndp_manifest *installed=calloc(1,NDP_MANIFEST_MAX);struct ndp_build b={0};assert(installed);
    memcpy(installed,other,other->size);   /* ndp_build_finish_into keeps the record's header */
    assert(!ndp_build_load(&b,other));
    assert(!ndp_build_put(&b,b.count,"service/Parameters","Earlier",NDP_STRING,(const uint8_t *)"kept",5));
    assert(!ndp_build_finish_into(&b,installed,NDP_MANIFEST_MAX));ndp_build_free(&b);
    installed->tail.kind=other->tail.kind;ndp_seal(installed);assert(ndp_manifest_valid(installed));
    assert(!rb_ndp_capture_split(&broker,slots[0],base,other,installed,NULL,&theirs) && theirs);
    assert(find_private(theirs,NDC_SET,"service/Parameters","Earlier") && find_private(theirs,NDC_SET,"service/Parameters","Speed"));
    struct ndp_manifest *applied=NULL;
    assert(!dp_capture_apply_new(&applied,other,theirs,reason) && ndp_manifest_valid(applied));
    unsigned seen=0;
    for(unsigned i=0;i<applied->parameter_count;i++) {
        struct ndp_value_view v;assert(ndp_value_at(applied,i,&v));
        if(!strcmp(v.key,"service/Parameters") && (!strcmp(v.name,"Earlier") || !strcmp(v.name,"Speed"))) seen++;
    }
    assert(seen==2);free(applied);applied=NULL;
    assert(!dp_capture_apply_new(&applied,base,mine,reason));free(applied);
    rb_ndp_capture_abort(&broker,slots[0]);
    broker.ndp=NULL;rb_disconnect(&broker,helper);stop();
    free(installed);free(base);free(other);free(wrong);free(input);free(s);staged_component=0;
    puts("PASS fx-ndis round 33 settings recorded under their owner: owner segments, END names the other component, "
         "split records (its Parameters and global value, over its installed configuration), initiator's keys kept, two others refused");
}
int main(void)
{
    for(unsigned i=0;i<2;i++) {
        peers[i]=(struct rb_identity){.uid=100+i,.session=1+i,.groups={544},.group_count=1,.process_generation=1,
                                     .account_generation=2,.machine_sid={1,2,3}};
        snprintf(peers[i].name,sizeof(peers[i].name),"user%u",i);
        snprintf(peers[i].profile,sizeof(peers[i].profile),"/Windows/Profiles/u%08x",peers[i].uid);
    }
    peers[2]=peers[0];peers[2].process_generation=2;peers[3]=peers[1];peers[3].process_generation=2;
    verified_preparation();
    class_installation();
    struct ndp_reg_plan *plan=NULL,*next=NULL;
    struct ndp_reg_effect effects[]={effect(NDP_HKLM,"Software\\NdpModel\\Child","Value","A\200\350"),
                                    effect(NDP_HKCU,"Software\\NdpModel","Personal","private"),
                                    effect(NDP_HKCR,"NdpModel.File","","association")};
    start();struct rb_ndp_participant p;assert(!rb_ndp_open(&broker,slots[0],0,&p));assert(!p.io.compare_exchange);
    /* Crash replay below starts from an already persisted user profile.
     * Recovery of a first-ever hive slot needs the outer BEGIN's complete
     * baseline image, which is deliberately not claimed by this participant. */
    uint32_t preference=7;assert(!wr_put(&server,p.view.roots[1].key,"ExistingPreference",4,&preference,4));
    assert(!rb_registry_step(&broker,NULL,NULL,0));
    assert(!prep(&p.io,100,owner,NULL,effects,3,&plan));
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
    assert(!prep(&p.io,100,owner,OWNED(plan),&update,1,&next));
    struct wr_ndp_batch *batch=NULL;struct ndp_reg_io io;assert(!wr_ndp_stage(&p.view,&batch,&io));assert(!ndp_reg_replay(&io,next,1));
    uint32_t foreign=3;assert(!wr_put(&server,server.roots[0],"Foreign",4,&foreign,4));
    assert(wr_ndp_publish(batch,&server)==-ESTALE);wr_ndp_drop(batch);state(&p,&effects[0],0,"A\200\350",owner);
    assert(!wr_ndp_stage(&p.view,&batch,&io));assert(!ndp_reg_replay(&io,next,1));
    in_publish=1;assert(!wr_ndp_publish(batch,&server));in_publish=0;wr_ndp_drop(batch);assert(h->key==key && !key->deleted);
    assert(!rb_registry_step(&broker,NULL,NULL,0));state(&p,&effects[0],0,"new",owner);free(plan);plan=ndp_reg_plan_clone(next);assert(plan);
    rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[0],0,&p));state(&p,&effects[0],0,"new",owner);
    key=wr_walk(&server,0,"Software\\NdpModel\\Child");assert(key);put_string(key,"Value","new");state(&p,&effects[0],0,"new",NULL);
    assert(!rb_registry_step(&broker,NULL,NULL,0));rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[0],0,&p));
    state(&p,&effects[0],0,"new",NULL);
    assert(!prep(&p.io,100,owner,OWNED(plan),NULL,0,&next));assert(!rb_ndp_apply(&p,next,1));
    state(&p,&effects[0],0,"new",NULL);assert(wr_walk(&server,0,"Software\\NdpModel\\Child"));
    puts("PASS durable ownership: slot reopen, same-byte rewrite, shared parents, open handles, atomic publish");
    /* Update by another admin: old HKCU remains user 100, new HKCU is 101. */
    assert(!prep(&p.io,100,owner,NULL,&effects[1],1,&plan));assert(!rb_ndp_apply(&p,plan,1));rb_ndp_close(&p);
    assert(!rb_ndp_open(&broker,slots[1],100,&p));assert(p.subject.uid==101 && p.previous.uid==100 && p.view.count==3);
    assert(!prep(&p.io,101,other,OWNED(plan),&effects[1],1,&next));assert(!rb_ndp_apply(&p,next,1));
    state(&p,&effects[1],100,NULL,NULL);state(&p,&effects[1],101,"private",other);
    /* Flush failure retains memory, prevents success, and retries through the
     * same immutable before/after plan without a second claim. */
    assert(!prep(&p.io,101,other,OWNED(next),NULL,0,&plan));io_step=0;io_fail=1;
    assert(rb_ndp_apply(&p,plan,1)==-EIO);state(&p,&effects[1],101,NULL,NULL);io_fail=0;
    assert(!rb_ndp_apply(&p,plan,1));assert(barrier_begin==barrier_end);
    puts("PASS broker boundary: old/new HKCU, flush failure, retry, cache fence");
    /* An unsupported/unrepresentable before-image is a preparation error. */
    key=wr_walk(&server,0,"Software\\NdpModel\\Child");uint8_t invalid[]={0,1,0,0};assert(!wr_put(&server,key,"Value",1,invalid,4));
    assert(prep(&p.io,101,other,NULL,effects,1,&plan)==-EILSEQ);
    assert(!wr_put(&server,key,"Value",2,invalid,4));assert(prep(&p.io,101,other,NULL,effects,1,&plan)==-EILSEQ);
    struct wr_key *software=wr_walk(&server,0,"Software");assert(software);
    assert(wr_add_key(&server,software,"Ndp\306\221",0));   /* U+0191: no cp1252 byte, the alias of cp1252 0x83 */
    struct ndp_reg_effect alias=effect(NDP_HKLM,"Software\\Ndp\203","Name","text");
    assert(!prep(&p.io,101,other,NULL,&alias,1,&plan));
    /* Undo cannot remove a parent once someone else has added children. */
    struct ndp_reg_effect undo=effect(NDP_HKLM,"Software\\NdpUndo\\Child","Owned","value");
    assert(!prep(&p.io,101,other,NULL,&undo,1,&plan));assert(!rb_ndp_apply(&p,plan,1));
    struct wr_key *meta=wr_walk(&server,0,WR_RESERVED_DRIVER_PACKS "\\Ownership");assert(meta && meta->values);
    struct wr_value *claim=meta->values;uint8_t saved[244];assert(claim->bytes==sizeof(saved));memcpy(saved,claim->data,sizeof(saved));
    uint8_t corrupt[244];memcpy(corrupt,saved,sizeof(corrupt));corrupt[0]^=1;
    assert(!wr_put(&server,meta,claim->name,3,corrupt,sizeof(corrupt)));
    assert(prep(&p.io,101,other,NULL,&undo,1,&next)==-EIO && !ndp_reg_plan_valid(next));
    assert(!wr_put(&server,meta,claim->name,3,saved,sizeof(saved)));
    key=wr_walk(&server,0,"Software\\NdpUndo\\Child");assert(key);put_string(key,"Foreign","keep");
    assert(!rb_ndp_apply(&p,plan,0));state(&p,&undo,0,NULL,NULL);
    struct ndp_reg_effect foreign_value=effect(NDP_HKLM,"Software\\NdpUndo\\Child","Foreign","keep");state(&p,&foreign_value,0,"keep",NULL);
    struct ndp_reg_object parent=object(&undo,0);parent.kind=NDP_OBJECT_KEY;memset(parent.name,0,sizeof(parent.name));
    struct ndp_reg_state shared;uint8_t zero[32]={0};assert(!p.io.read(p.io.ctx,&parent,&shared,scratch) && shared.present && !memcmp(shared.owner,zero,32));
    struct wr_key *reserved=wr_walk(&server,0,WR_RESERVED_DRIVER_PACKS);assert(reserved && wr_reserved_key(reserved));assert(wr_key_policy(&server,reserved,2)==5);
    struct ndp_reg_effect fenced=effect(NDP_HKLM,"Software\\NdpBarrier","Owned","value");
    assert(!prep(&p.io,101,other,NULL,&fenced,1,&plan));barrier_fail=1;
    assert(rb_ndp_apply(&p,plan,1)==-EIO && broker.faulted);
    assert(rb_ndp_apply(&p,plan,1)==-EINVAL);barrier_fail=0;
    rb_ndp_close(&p);stop();start();assert(!rb_ndp_open(&broker,slots[1],0,&p));
    state(&p,&fenced,0,"value",other);assert(!rb_ndp_apply(&p,plan,0));state(&p,&fenced,0,NULL,NULL);
    puts("PASS broker cache-fence failure: faulted service refuses work; reopened hive recovers");
    rb_ndp_close(&p);stop();
    names_and_types();numeric_type_recovery();
    root_transactions();
    coinstaller_capture();component_capture();owner_capture();
    for(unsigned i=0;i<FILES;i++) free(files[i].data);
    free(next);free(plan);assert(!live_allocations);
    puts("PASS SYSTEM registry participant: live hives, bounded refusal and no retained allocations");return 0;
}
