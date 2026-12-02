/* Joined production broker/call-99/FAT/CRG transaction fixture. Included only
 * by H16 to reuse its native process/namespace/block adapters.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../apps/registry/driver_pack.h"
#include "../../../apps/control/driver_pack.h"
static int32_t sys_unlink_as(struct actor *,const char *);
static struct rb_broker ndtx_broker;
static struct wr_server ndtx_tree;
static struct snapshot_link *ndtx_link;
static struct rb_identity ndtx_identity;
static unsigned ndtx_refs,ndtx_step,ndtx_fail,ndtx_apply_fail;
static struct wr_io ndtx_io;
static int ndtx_path(const char *name,char path[256])
{ return snprintf(path,256,"C:%s",name)>=256?-1:0; }
static int ndtx_read(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;*out=NULL;*bytes=0;char path[256];if(ndtx_path(name,path)) return -1;
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    struct fat_entry entry;int e=vfs_stat(t,path,&entry);
    if(e==-FS_ENOENT || e==-FS_ENOTDIR) { vfs_table_destroy(t);free(t);return 0; }
    if(!e && entry.size>W32R_TEXT+40u) e=-FS_EINVAL;
    uint8_t *data=e?NULL:malloc(entry.size?entry.size:1);if(!e && !data) e=-FS_ENOMEM;
    int fd=e?e:vfs_open(t,path,VFS_READ,VFS_DENY_NONE,0);if(fd<0) e=fd;
    size_t got=0;if(!e) e=vfs_read(t,fd,data,entry.size,&got);
    if(!e && got!=entry.size) e=-FS_EIO;
    if(fd>=0) CHECK(!vfs_close(t,fd));vfs_table_destroy(t);free(t);
    if(e) { free(data);return -1; }*out=data;*bytes=got;return 1;
}
static int ndtx_write_at(const char *name,size_t offset,const void *data,size_t bytes,int truncate)
{
    if(++ndtx_step==ndtx_fail) return -1;
    char path[256];if(ndtx_path(name,path)) return -1;
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    int fd=vfs_open(t,path,VFS_WRITE|(truncate?VFS_CREATE|VFS_TRUNCATE:0),VFS_DENY_NONE,0),e=fd<0?fd:0;
    uint64_t at;size_t done=0;
    if(!e) e=vfs_seek(t,fd,(int64_t)offset,VFS_SEEK_SET,&at);
    if(!e) e=vfs_write(t,fd,data,bytes,&done);
    if(!e && done!=bytes) e=-FS_EIO;
    if(fd>=0) CHECK(!vfs_close(t,fd));vfs_table_destroy(t);free(t);return e?-1:0;
}
static int ndtx_write(void *ctx,const char *name,const void *data,size_t bytes)
{ (void)ctx;return ndtx_write_at(name,0,data,bytes,1); }
static int ndtx_patch(void *ctx,const char *name,size_t at,const void *data,size_t bytes)
{ (void)ctx;return ndtx_write_at(name,at,data,bytes,0); }
static int ndtx_sync(void *ctx,const char *name)
{
    (void)ctx;if(++ndtx_step==ndtx_fail) return -1;
    char path[256];if(ndtx_path(name,path)) return -1;
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    int fd=vfs_open(t,path,VFS_WRITE,VFS_DENY_NONE,0),e=fd<0?fd:0;
    if(!e) e=vfs_commit(t,fd);
    if(fd>=0) CHECK(!vfs_close(t,fd));if(!e) e=vfs_flush_drive(t,2);
    vfs_table_destroy(t);free(t);return e?-1:0;
}
static int ndtx_role(void *ctx) { (void)ctx;return 0; }
static int ndtx_retain(void *ctx,uintptr_t lease) { (void)ctx;CHECK(lease==1);ndtx_refs++;return 0; }
static void ndtx_release(void *ctx,uintptr_t lease) { (void)ctx;CHECK(lease==1 && ndtx_refs);ndtx_refs--; }
static int ndtx_inspect(void *ctx,uintptr_t lease,struct rb_identity *out)
{ (void)ctx;CHECK(lease==1);*out=ndtx_identity;return 0; }
static int ndtx_account(void *ctx,uint32_t uid,struct rb_identity *out,int *enabled)
{ (void)ctx;if(uid!=ndtx_identity.uid) return -ENOENT;*out=ndtx_identity;*enabled=1;return 0; }
static int ndtx_storage_read(void *ctx,unsigned root,char **out,size_t *bytes)
{ (void)ctx;(void)root;(void)out;(void)bytes;return -EOPNOTSUPP; }
static int ndtx_storage_write(void *ctx,unsigned root,const char *text,size_t bytes,uint64_t generation)
{ (void)ctx;(void)root;(void)text;(void)bytes;(void)generation;return -EOPNOTSUPP; }
static int ndtx_profile(void *ctx,const struct rb_identity *who)
{
    (void)ctx;if((who->uid && who->uid!=1000) || strcmp(who->profile,ndtx_identity.profile)) return -ESTALE;
    return kernel_exists("C:/Windows/Profiles/u000003e8/Settings/Registry")?0:-ENOENT;
}
static struct rb_authority ndtx_authority={.registry_role=ndtx_role,.retain=ndtx_retain,.release=ndtx_release,
    .inspect=ndtx_inspect,.account=ndtx_account};
static struct rb_storage ndtx_storage={.read=ndtx_storage_read,.write=ndtx_storage_write,.profile=ndtx_profile};
static int ndtx_call(void *ctx,uintptr_t lease,struct nds_request *r,const void *m,const void *sources_,const char *root,void *out)
{
    (void)ctx;CHECK(!lease || lease==1);
    if(lease) { r->endpoint=ndtx_link->far.endpoint_fd;r->generation=ndtx_link->far.endpoint_generation; }
    as(&systemp);
    if(r->action==NDS_OPEN || r->action==NDS_COMPANION) {   /* round 33: the companion uploads as OPEN does */
        r->manifest=systemp.data;CHECK(!ua_write(systemp.p->memory,r->manifest,m,r->manifest_bytes));
        if(r->source_bytes) { r->sources=r->manifest+r->manifest_bytes;CHECK(!ua_write(systemp.p->memory,r->sources,sources_,r->source_bytes)); }
        if(r->root_bytes) { r->root=r->sources+r->source_bytes;CHECK(!ua_write(systemp.p->memory,r->root,root,r->root_bytes)); }
    } else if(r->action==NDS_CHECKPOINT || r->action==NDS_READ || r->action==NDS_RECOVER_READ) {
        r->buffer=systemp.data;
        if(r->action==NDS_CHECKPOINT) CHECK(!ua_write(systemp.p->memory,r->buffer,out,r->bytes));
    }
    int e=service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,r,sizeof(*r));
    if(e) fprintf(stderr,"ndtx SYSTEM action=%u result=%d\n",r->action,e);
    if(!e && r->action==NDS_APPLY) { ndtx_step=0;ndtx_fail=ndtx_apply_fail; }
    if(!e && (r->action==NDS_READ || r->action==NDS_RECOVER_READ)) CHECK(!ua_read(systemp.p->memory,out,r->buffer,r->bytes));
    return e;
}
static struct rb_ndp_store ndtx_store={NULL,ndtx_call,NULL};
static void ndtx_log(void *ctx,const char *line) { (void)ctx;fprintf(stderr,"%s\n",line); }
static void ndtx_start(void)
{
    CHECK(wr_init_secure(&ndtx_tree,&ndtx_io,0));
    CHECK(!rb_init(&ndtx_broker,&ndtx_authority,&ndtx_storage,&ndtx_tree));ndtx_broker.ndp=&ndtx_store;
}
static void ndtx_stop(void)
{ rb_destroy(&ndtx_broker);wr_destroy(&ndtx_tree);CHECK(!ndtx_refs); }
static const char ndtx_inf_base[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nProvider=Fixture\nDriverVer=1,1\n"
    "[Manufacturer]\nFixture=Models,NTx86\n[Models.NTx86]\nAdapter=Card,PCI\\VEN_10EC&DEV_8139\n"
    "[Card.NTx86]\nCopyFiles=@netdrv.sys\nBitReg=Bits\nAddReg=Global,Private\n"
    "[Card.NTx86.Services]\nAddService=netdrv,2,Service\n[Service]\nServiceType=1\nServiceBinary=%12%\\netdrv.sys\n"
    "[Global]\nHKLM,Software\\JoinedNdis,Machine,0,joined\nHKCU,Software\\JoinedNdis,Personal,0,personal\n"
    "HKLM,Software\\JoinedNdis,Literal,0x20000,%SystemRoot%\\fixture.dll\n"
    "HKLM,Software\\JoinedNdis,BigEndian,0x50001,12,34,56,78\n"
    "HKCU,Software\\JoinedNdis,WideNumber,0xb0001,0x8899aabbccddeeff\n"
    "HKCR,JoinedNdis.File,Opaque,0x380001,00,ff,12\n"
    "HKCR,JoinedNdis.File,Bits,1,00,ff,12\n"
    "[Bits]\nHKCR,JoinedNdis.File,Bits,1,0x01,0\n"
    "HKCR,JoinedNdis.File,Bits,0x4000,0x80,1\nHKCR,JoinedNdis.File,Bits,1,0x80,2\n"
    "HKR,,P1,1,0x80,0\n";
static char ndtx_inf[16384];
static uint8_t ndtx_inf_source[32768];static size_t ndtx_inf_bytes;
static void ndtx_build_inf(void)
{
    size_t at=(size_t)snprintf(ndtx_inf,sizeof(ndtx_inf),"%s[Private]\n",ndtx_inf_base);
    for(unsigned i=0;i<NDP_PARAMS;i++) {
        CHECK(at<sizeof(ndtx_inf));int n=i==1?snprintf(ndtx_inf+at,sizeof(ndtx_inf)-at,"HKR,,P1,1,00,ff\n"):
            i?snprintf(ndtx_inf+at,sizeof(ndtx_inf)-at,"HKR,,P%u,0x10001,%u\n",i,i):
            snprintf(ndtx_inf+at,sizeof(ndtx_inf)-at,"HKR,,P0,0,%%literal%%\n");
        CHECK(n>0 && (size_t)n<sizeof(ndtx_inf)-at);at+=(size_t)n;
    }
    const char strings[]="[Strings]\nliteral=wrong-neutral\n[Strings.0410]\nliteral=%unexpanded%\n"
        "[Strings.0404]\nliteral=\"";
    CHECK(at+sizeof(strings)<sizeof(ndtx_inf));memcpy(ndtx_inf+at,strings,sizeof(strings));at+=sizeof(strings)-1;
    ndtx_inf_source[0]=255;ndtx_inf_source[1]=254;ndtx_inf_bytes=2;
    for(size_t i=0;i<at;i++) { ndtx_inf_source[ndtx_inf_bytes++]=(uint8_t)ndtx_inf[i];ndtx_inf_source[ndtx_inf_bytes++]=0; }
    /* The entire trusted staged-INF path sees the original Unicode bytes,
     * including an unused localized BMP character and surrogate pair. */
    const uint16_t tail[]={0x4e00,0xd83d,0xde00,'"','\n'};
    CHECK(ndtx_inf_bytes+sizeof(tail)<=sizeof(ndtx_inf_source));
    for(unsigned i=0;i<sizeof(tail)/sizeof(*tail);i++) {
        ndtx_inf_source[ndtx_inf_bytes++]=(uint8_t)tail[i];ndtx_inf_source[ndtx_inf_bytes++]=(uint8_t)(tail[i]>>8);
    }
}
static int ndtx_fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(strcmp(name,"netdrv.inf")) return -ENOENT;
    *bytes=ndtx_inf_bytes;*out=malloc(*bytes);CHECK(*out);memcpy(*out,ndtx_inf_source,*bytes);return 0;
}
static int ndtx_rpc(unsigned slot,unsigned op,uint32_t total,uint32_t offset,const void *data,uint32_t bytes)
{
    uint8_t *in=calloc(1,32+bytes),out[64];CHECK(in);rb_put32(in,1);rb_put32(in+4,total);
    rb_put32(in+8,offset);rb_put32(in+12,bytes);if(bytes) memcpy(in+32,data,bytes);
    size_t used=0;int e=rb_exchange(&ndtx_broker,slot,op,in,32+bytes,out,sizeof(out),&used);
    CHECK(used==(e?0:64));free(in);return e;
}
static int ndtx_execute(unsigned slot,const uint8_t *input,size_t bytes)
{
    int e=ndtx_rpc(slot,RB_NDP_BEGIN,(uint32_t)bytes,0,NULL,0);
    for(uint32_t at=0;!e && at<bytes;) {
        uint32_t take=(uint32_t)bytes-at;if(take>RB_BODY_MAX-32) take=RB_BODY_MAX-32;
        e=ndtx_rpc(slot,RB_NDP_PART,(uint32_t)bytes,at,input+at,take);at+=take;
    }
    return e?e:ndtx_rpc(slot,RB_NDP_EXECUTE,(uint32_t)bytes,0,NULL,0);
}
static void ndtx_state(int installed)
{
    struct rb_ndp_participant p;unsigned slot;CHECK(!rb_connect(&ndtx_broker,1,&slot));
    CHECK(!rb_ndp_open(&ndtx_broker,slot,0,&p));
    uint8_t *scratch=malloc(NDP_VALUE_MAX);CHECK(scratch);   /* round 15: reads go to a value buffer */
    for(unsigned i=0;i<manifest->effect_count;i++) {
        struct ndp_reg_object object;struct ndp_reg_state state_;
        const struct ndp_effect_view *effect_=ndp_effect_ref(manifest,i);CHECK(effect_);
        struct ndp_effect_view effect=*effect_;   /* any version (round 14) */
        CHECK(!ndp_reg_identity(&effect,1000,&object));CHECK(!p.io.read(p.io.ctx,&object,&state_,scratch));
        CHECK(state_.present==(uint32_t)installed);
        if(installed && !strcmp(object.name,"Bits"))
            CHECK(state_.type==NDP_BINARY && state_.bytes==3 && !memcmp(state_.data,"\x01\x7f\x92",3));
        else if(installed) CHECK(state_.type==effect.value.type &&
                                 state_.bytes==effect.value.bytes &&
                                 !memcmp(state_.data,effect.value.data,state_.bytes));
    }
    /* fx-ndis round 11: CopyFiles=@netdrv.sys without DestinationDirs is
     * the system directory (DIRID 11), applied and undone with the hives. */
    if(ndp_manifest_file_effects(manifest)) CHECK(kernel_exists("C:/Windows/SYSTEM/netdrv.sys")==(installed!=0));
    if(installed) {
        char path[256];snprintf(path,sizeof(path),"C:/System/drivers/%s/registry.ndp",manifest->package);
        size_t bytes=ndp_registry_bytes(manifest),got=0;
        uint8_t *data=malloc(bytes+1),*expected=malloc(bytes+1);CHECK(data && expected);
        CHECK(!kernel_read(path,data,bytes,&got) && got==bytes);
        CHECK(ndp_registry_copy(manifest,0,expected,bytes) && !memcmp(data,expected,bytes));free(data);free(expected);
    }
    unsigned foreign=0;
    for(struct wr_value *v=ndtx_tree.roots[0]->values;v;v=v->next)
        if(!strcmp(v->name,"UnrelatedNdisPreference")) {
            CHECK(v->type==NDP_DWORD && v->bytes==4 && rb_get32(v->data)==0x12345678);foreign++;
        }
    CHECK(foreign==1);
    free(scratch);rb_ndp_close(&p);
}
static void ndtx_preference(void)
{ uint32_t pref=0x12345678;CHECK(!wr_put(&ndtx_tree,ndtx_tree.roots[0],"UnrelatedNdisPreference",NDP_DWORD,&pref,4)); }
static void ndtx_recover(void)
{
    struct nds_request opened;struct rb_ndp_checkpoint *c=NULL;
    CHECK(!rb_ndp_recovery_open(&ndtx_store,&opened,&c));
    if(c) CHECK(!rb_ndp_checkpoint_seed(&ndtx_authority,&ndtx_storage,&ndtx_io,c));
    ndtx_start();
    if(c) {
        struct rb_ndp_participant p;CHECK(!rb_ndp_resume(&ndtx_broker,c,&p));
        CHECK(!rb_ndp_apply_checkpoint(&p,c,!!(opened.flags&NDS_RECOVER_COMMITTED)));   /* round 33: NDJ2 too */
        CHECK(!rb_ndp_recovery_end(&ndtx_store,&opened,1));rb_ndp_close(&p);
    }
    rb_ndp_checkpoint_drop(c);
}
static void ndtx_clear_hives(void)
{
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    const char *base[]={"C:/System/Security/Registry/Machine/SYSTEM.CRG.","C:/System/Security/Registry/Machine/USER.CRG.",
        "C:/Windows/Profiles/u000003e8/Settings/Registry/USER.CRG."};
    for(unsigned i=0;i<3;i++) for(unsigned slot=0;slot<2;slot++) {
        char path[256];snprintf(path,sizeof(path),"%s%u",base[i],slot);int e=vfs_delete(t,path);CHECK(!e || e==-FS_ENOENT);
    }
    vfs_table_destroy(t);free(t);
}
#include "tests/host/ndis/pack_media.h"
static void ndtx_setup_identity(void)
{
    ndtx_identity=(struct rb_identity){.uid=1000,.session=2,.groups={544},.group_count=1,.process_generation=1,
        .account_generation=1,.volume=1,.machine_sid={1,2,3}};
    strcpy(ndtx_identity.name,"admin");strcpy(ndtx_identity.profile,"/Windows/Profiles/u000003e8");
    const char *dirs[]={"C:/System/Security/Registry","C:/System/Security/Registry/Machine","C:/Windows/Profiles",
        "C:/Windows/Profiles/u000003e8","C:/Windows/Profiles/u000003e8/Settings","C:/Windows/Profiles/u000003e8/Settings/Registry"};
    struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    for(unsigned i=0;i<sizeof(dirs)/sizeof(dirs[0]);i++) { int e=vfs_mkdir(t,dirs[i],0);CHECK(!e || e==-FS_EEXIST); }
    vfs_table_destroy(t);free(t);
}
static void test_joined_ndis_transaction_codec(struct snapshot_link *link,unsigned codec)
{
    ndtx_build_inf();
    ndtx_link=link;ndtx_io=(struct wr_io){NULL,ndtx_read,ndtx_write,ndtx_patch,ndtx_sync,ndtx_log};
    ndtx_setup_identity();
    struct dp_plan *parsed=malloc(sizeof(*parsed));CHECK(parsed);make_manifest(0);char reason[160];
    CHECK(!dp_parse_language(parsed,"netdrv.inf",&manifest->device,2,0x410,ndtx_fetch,NULL,reason));
    memcpy(manifest,&parsed->manifest,parsed->manifest.size);manifest->enabled=0;strcpy(manifest->reason,NDP_DISABLED);
    CHECK(manifest->version==NDP_VERSION && manifest->parameter_count==NDP_PARAMS && manifest->language==0x410);
    CHECK(!strcmp((const char *)ndp_value_ref(manifest,0)->data,"%unexpanded%"));
    CHECK(ndp_value_ref(manifest,1)->type==NDP_BINARY && ndp_value_ref(manifest,1)->bytes==2 &&
          !memcmp(ndp_value_ref(manifest,1)->data,"\x80\xff",2));
    CHECK(ndp_effect_ref(manifest,2)->value.type==NDP_EXPAND_STRING &&
          !strcmp((const char *)ndp_effect_ref(manifest,2)->value.data,"%SystemRoot%\\fixture.dll"));
    memset(sources,0,sizeof(sources));
    for(unsigned i=0;i<manifest->file_count;i++) {
        const void *data=!strcmp(manifest->files[i].name,"netdrv.inf")?ndtx_inf_source:(const void *)driver_bytes;
        size_t bytes=!strcmp(manifest->files[i].name,"netdrv.inf")?ndtx_inf_bytes:sizeof(driver_bytes)-1;
        manifest->files[i].bytes=(uint32_t)bytes;sha256(data,bytes,manifest->files[i].hash);
        strcpy(sources[i],!strcmp(manifest->files[i].name,"netdrv.sys")?"bin/netdrv.sys":manifest->files[i].name);
    }
    ndp_seal(manifest);free(parsed);
    kernel_file("C:/Program Files/pack/netdrv.inf",ndtx_inf_source,ndtx_inf_bytes);
    uint8_t compressed_driver[512]={'S','Z','D','D',0x88,0xf0,0x27,0x33,'A','s'};
    size_t driver_size=sizeof(driver_bytes)-1,compressed_size=14;
    unsigned method=2;
    if(!codec) {
        for(unsigned i=0;i<4;i++) compressed_driver[10+i]=(uint8_t)(driver_size>>(8*i));
    } else if(codec<11) {
        method=(codec-1)/2;unsigned length=(codec-1)%2;
        const uint8_t h[14]={'K','W','A','J',0x88,0xf0,0x27,0xd1};memcpy(compressed_driver,h,14);
        compressed_size=length?18:14;compressed_driver[8]=(uint8_t)method;
        compressed_driver[10]=(uint8_t)compressed_size;compressed_driver[12]=(uint8_t)length;
        if(length) for(unsigned i=0;i<4;i++) compressed_driver[14+i]=(uint8_t)(driver_size>>(8*i));
    }
    for(size_t i=0;i<driver_size && method<3 && codec<11;) {
        if(method==2) compressed_driver[compressed_size++]=255;
        for(unsigned j=0;j<(method==2?8u:1u) && i<driver_size;j++,i++)
            compressed_driver[compressed_size++]=(uint8_t)driver_bytes[i]^(method==1?255:0);
    }
    if(method>=3 && codec<11) {
        size_t body=pack_media_body(compressed_driver+compressed_size,sizeof(compressed_driver)-compressed_size,
                                    (const uint8_t *)driver_bytes,driver_size,method);
        CHECK(body);compressed_size+=body;
    }
    const char *media_path="C:/Program Files/pack/bin/netdrv.sy_";
    if(codec>=11) {
        int multiple=codec>=23 || (codec>=13 && codec<21);
        const char *member=codec>=21?(multiple?"schede di rete (98)/NETDRV.SYS":"netdrv.sys"):
                           codec>=19?"schede di rete (98)/NETDRV.SYS":codec>=17?"r\xc3\xa9seau/\xe4\xb8\xad\xe6\x96\x87/NETDRV.SYS":
                           codec>=15?"drivers/NETDRV.SYS":"netdrv.sys";
        compressed_size=pack_media_cab(compressed_driver,sizeof(compressed_driver),member,
                                       (const uint8_t *)driver_bytes,driver_size,codec>=21?2+(codec-21)%2:(codec-11)%2,multiple);
        CHECK(compressed_size);
        if(multiple) {
            media_path="C:/Program Files/pack/bin/files.cab";
            for(unsigned i=0;i<manifest->file_count;i++) if(!strcmp(manifest->files[i].name,"netdrv.sys"))
                strcpy(sources[i],"bin/files.cab/netdrv.sys");
        }
    }
    kernel_file(media_path,compressed_driver,compressed_size);
    CHECK(!sys_unlink_as(&admin,"/Program Files/pack/bin/netdrv.sys"));
    const char root[]="/Program Files/pack";
    size_t bytes=32+manifest->size+manifest->file_count*192+sizeof(root);
    uint8_t *input=calloc(1,bytes);CHECK(input);rb_put32(input,1);rb_put32(input+8,manifest->size);
    rb_put32(input+12,manifest->file_count*192);memcpy(input+32,manifest,manifest->size);
    memcpy(input+32+manifest->size,sources,manifest->file_count*192);memcpy(input+bytes-sizeof(root),root,sizeof(root));
    /* A truncated media stream fails staging before BEGIN or any live hive
     * change. Restoring that source permits the normal cut/recovery matrix. */
    kernel_file(media_path,compressed_driver,compressed_size-1);
    ndtx_clear_hives();ndtx_step=ndtx_fail=ndtx_apply_fail=0;ndtx_start();ndtx_preference();
    unsigned bad_slot;CHECK(!rb_connect(&ndtx_broker,1,&bad_slot));
    CHECK(ndtx_execute(bad_slot,input,bytes)<0);ndtx_state(0);ndtx_stop();
    kernel_file(media_path,compressed_driver,compressed_size);
    const char *cuts[]={NULL,"ownership-prepared","ownership-unlinked","ownership-published","next-published",
        "apply-durable","commit-durable","recovered-commit","journal-retired","journal-cleared"};
    for(unsigned trial=0;trial<18;trial++) {
        /* The full existing journal/hive matrix remains on SZDD. Each new
         * codec joins real staging with success, pre-COMMIT undo and durable
         * COMMIT replay; identical decoded inventories need no second full
         * migration matrix. */
        if(codec && trial!=0 && trial!=4 && trial!=6) continue;
        ndtx_clear_hives();ndtx_step=ndtx_fail=ndtx_apply_fail=0;ndtx_start();ndtx_preference();unsigned slot;CHECK(!rb_connect(&ndtx_broker,1,&slot));
        if(trial<10) { pack_cut_step=cuts[trial];pack_cut_hit=false; } else ndtx_apply_fail=trial-9;
        int e=ndtx_execute(slot,input,bytes);
        fprintf(stderr,"joined transaction trial=%u result=%d hive_steps=%u cut_hit=%u\n",trial,e,ndtx_step,pack_cut_hit);
        CHECK(e==(trial?-EIO:0));
        CHECK(!trial || ndtx_broker.faulted);if(trial && trial<10) CHECK(pack_cut_hit);
        ndtx_fail=ndtx_apply_fail=0;pack_cut_step=NULL;pack_cut_hit=false;ndtx_stop();
        ndtx_recover();int installed=!trial || (trial>=6 && trial<10);ndtx_state(installed);ndtx_stop();
        /* Reopen once more after retirement, using real committed CRG slots. */
        ndtx_recover();ndtx_state(installed);
        if(installed) {
            /* fx-ndis round 28: the removal names the devnode (struct ndp_removal: device and kind). */
            uint8_t removal[68]={0};rb_put32(removal,1);rb_put32(removal+4,1);rb_put32(removal+8,36);
            memcpy(removal+32,&manifest->device,32);rb_put32(removal+64,manifest->tail.kind);CHECK(!rb_connect(&ndtx_broker,1,&slot));
            CHECK(!ndtx_execute(slot,removal,sizeof(removal)));ndtx_state(0);
        }
        ndtx_stop();CHECK(!kernel_exists("C:/System/drivers/_ndp.transaction"));
        char path[256];snprintf(path,sizeof(path),"C:/System/drivers/%s",manifest->package);CHECK(!kernel_exists(path));
    }
    const char *replacement_cuts[]={NULL,"ownership-published","previous-detached","apply-durable","commit-durable","journal-retired"};
    unsigned replacement_cases=0;
    /* fx-ndis round 14: records of up to NDP_MANIFEST_MAX bytes (NDP v8). */
    struct ndp_manifest *original=calloc(1,NDP_MANIFEST_MAX),*prior=calloc(1,NDP_MANIFEST_MAX),*observed=calloc(1,NDP_MANIFEST_MAX);
    CHECK(original && prior && observed);memcpy(original,manifest,manifest->size);
    for(unsigned mode=0;!codec && mode<5;mode++) for(unsigned cut=0;cut<6;cut++) {
        if(mode==1 && cut==1) continue;
        ndtx_clear_hives();ndtx_step=ndtx_fail=ndtx_apply_fail=0;ndtx_start();ndtx_preference();
        unsigned slot;CHECK(!rb_connect(&ndtx_broker,1,&slot));
        if(mode>=2) {
            /* fx-ndis round 15: an installed v1-v3 package as those versions
             * wrote it (planted: new installations take only v9), without
             * effects (v1 had none; v2/v3 here migrate private records). */
            struct ndp_build b={0};CHECK(!ndp_build_load(&b,original));
            for(unsigned i=0;i<b.effect_count;i++) free(b.effects[i].value.data);
            b.effect_count=0;b.helper_phases=0;CHECK(!ndp_build_finish_into(&b,manifest,NDP_MANIFEST_MAX));ndp_build_free(&b);
            /* v1-v3 records end before the v5 file effects and v7 helpers. */
            memset(manifest->destinations,0,sizeof(manifest->destinations));memset(manifest->deletes,0,sizeof(manifest->deletes));
            memset(manifest->service_deletes,0,sizeof(manifest->service_deletes));manifest->delete_count=manifest->service_delete_count=0;
            memset(manifest->destination_names,0,sizeof(manifest->destination_names));memset(manifest->helpers,0,sizeof(manifest->helpers));
            manifest->helper_count=0;memset(manifest->capture_seal,0,32);
            memset(manifest->ownership_hash,0,32);manifest->ownership_bytes=0;ndp_seal(manifest);CHECK(ndp_manifest_valid(manifest));
            plant_legacy(mode-1,root,reason);memcpy(manifest,original,original->size);
        } else CHECK(!ndtx_execute(slot,input,bytes));
        char path[256];snprintf(path,sizeof(path),"C:/System/drivers/%s/manifest.ndp",manifest->package);
        size_t got=0;memset(prior,0,NDP_MANIFEST_MAX);CHECK(!kernel_read(path,prior,NDP_MANIFEST_MAX,&got) && got==prior->size);
        uint8_t removal[68]={0};rb_put32(removal,1);rb_put32(removal+4,1);rb_put32(removal+8,36);memcpy(removal+32,&manifest->device,32);
        rb_put32(removal+64,manifest->tail.kind);   /* fx-ndis round 28: struct ndp_removal */
        pack_cut_step=replacement_cuts[cut];pack_cut_hit=false;
        int e=ndtx_execute(slot,mode==1?removal:input,mode==1?sizeof(removal):bytes);
        CHECK(e==(cut?-EIO:0));if(cut) CHECK(ndtx_broker.faulted && pack_cut_hit);
        pack_cut_step=NULL;pack_cut_hit=false;ndtx_stop();ndtx_recover();
        int forward=!cut || cut>=4,installed=mode==1?!forward:mode>=2?forward:1;
        ndtx_state(installed);
        if(!forward) {
            memset(observed,0,NDP_MANIFEST_MAX);CHECK(!kernel_read(path,observed,NDP_MANIFEST_MAX,&got));
            CHECK(got==prior->size && !memcmp(observed,prior,prior->size));
        }
        CHECK(!rb_connect(&ndtx_broker,1,&slot));
        if(kernel_exists(path)) CHECK(!ndtx_execute(slot,removal,sizeof(removal)));
        ndtx_state(0);ndtx_stop();replacement_cases++;
    }
    free(original);free(prior);free(observed);
    free(input);ndtx_clear_hives();make_manifest(0);
    kernel_file("C:/Program Files/pack/netdrv.inf",inf_bytes,sizeof(inf_bytes)-1);
    kernel_file("C:/Program Files/pack/bin/netdrv.sys",driver_bytes,sizeof(driver_bytes)-1);
    CHECK(!sys_unlink_as(&admin,media_path+2));
    /* The namespace deliberately retains named identities until teardown.
     * Recreate the original source's warmed identity after replacing it. */
    struct ciuki_file restored;CHECK(!file_image_open_as(admin.p->cwd,admin.p->subject,
        "/Program Files/pack/bin/netdrv.sys",true,&restored));restored.close(restored.cookie);
    printf("PASS joined NDIS transaction: real broker/INF/call-99/FAT/CRG, Unicode source, captured Italian Strings, compressed driver codec=%u, scalar QWORD, 192 private records, %u outer cuts, %u first-profile hive cuts, %u update/removal/v1-v2-v3 migration cases, both decisions, repeated restart, foreign preferences\n",codec,codec?2u:9u,codec?0u:8u,replacement_cases);
}
static void test_joined_ndis_transaction(struct snapshot_link *link)
{
    for(unsigned codec=0;codec<25;codec++) {
        /* Each completed codec fixture has consumed its trace assertions.
         * Reuse that bounded trace without changing pending writes, undo
         * sectors or fault-injection limits for the next independent case. */
        for(unsigned i=0;i<2;i++) {
            CHECK(!disk[i].pending_count && !disk[i].cut && !disk[i].cut_at);
            disk[i].events=0;
        }
        test_joined_ndis_transaction_codec(link,codec);
    }
}

/* ---- fx-ndis round 33 (agent D, lead decision 5): the two-package SYSTEM
 * transaction. A network component (fxproto.inf, a NetTrans package with a
 * DIRID 12 driver) is installed; then the miniport's installation carries
 * it as its companion (its reconfiguration: the same files, its owned-file
 * record carried): both records change or neither, at every cut of the
 * outer journal and of the companion's own steps, after recovery; a fresh
 * companion with file effects is refused before any change. ---- */
static const char ndtx_proto_inf[]=
    "[Version]\nSignature=\"$Windows NT$\"\nClass=NetTrans\nClassGUID={4d36e975-e325-11ce-bfc1-08002be10318}\n"
    "Provider=Fixture\nDriverVer=11/11/2004,1.0.0.0\n"
    "[Manufacturer]\nFixture=Proto,NT.5.1\n[Proto.NT.5.1]\n\"Fixture Protocol\"=P.ndi,fx_proto\n"
    "[P.ndi]\nAddReg=P.reg\nCharacteristics=0x00\nCopyFiles=P.files\n[P.files]\nfxproto.sys,,,2\n"
    "[P.reg]\nHKR,Ndi,Service,,\"FxProto\"\nHKR,Ndi\\Interfaces,UpperRange,,\"tdi\"\nHKR,Ndi\\Interfaces,LowerRange,,\"ndis5\"\n"
    "HKLM,Software\\FixtureProtocol,Installed,0,yes\n"
    "[P.ndi.Services]\nAddService=FxProto,0,P.svc\n"
    "[P.svc]\nServiceType=1\nStartType=3\nErrorControl=1\nServiceBinary=%12%\\fxproto.sys\nLoadOrderGroup=NDIS\n"
    "[DestinationDirs]\nDefaultDestDir=11\nP.files=12\n";
static const char ndtx_proto_sys[]="MZ fixture protocol driver image";
static const char *ndtx_proto_source=ndtx_proto_inf;
static int ndtx_proto_fetch(void *ctx,const char *name,uint8_t **out,size_t *bytes)
{
    (void)ctx;if(strcmp(name,"fxproto.inf")) return -ENOENT;
    *bytes=strlen(ndtx_proto_source);*out=malloc(*bytes);CHECK(*out);memcpy(*out,ndtx_proto_source,*bytes);return 0;
}
/* An installation upload (header, manifest, sources, root). */
static uint8_t *ndtx_upload(const struct ndp_manifest *m,const char (*src)[192],const char *root,size_t *bytes)
{
    const size_t rb=strlen(root)+1;*bytes=32+m->size+m->file_count*192+rb;
    uint8_t *in=calloc(1,*bytes);CHECK(in);rb_put32(in,1);rb_put32(in+8,m->size);rb_put32(in+12,m->file_count*192);
    memcpy(in+32,m,m->size);memcpy(in+32+m->size,src,m->file_count*192);memcpy(in+*bytes-rb,root,rb);return in;
}
/* The initiator's upload followed by the companion's (RB_NDP_COMPANION). */
static uint8_t *ndtx_pair(const uint8_t *a,size_t an,const struct ndp_manifest *m,const char (*src)[192],const char *root,size_t *bytes)
{
    const size_t rb=strlen(root)+1,cm=m->size,cs=m->file_count*192;*bytes=an+cm+cs+rb;
    uint8_t *x=calloc(1,*bytes);CHECK(x);memcpy(x,a,an);
    rb_put32(x+4,rb_get32(a+4)|RB_NDP_COMPANION);rb_put32(x+16,(uint32_t)(an-32-rb_get32(a+8)-rb_get32(a+12)));
    rb_put32(x+20,(uint32_t)cm);rb_put32(x+24,(uint32_t)cs);rb_put32(x+28,(uint32_t)rb);
    memcpy(x+an,m,cm);memcpy(x+an+cm,src,cs);memcpy(x+an+cm+cs,root,rb);return x;
}
/* The component's removal naming its package (struct ndp_removal_v2): other
 * component packages earlier cases left stay. */
static void ndtx_remove_component(const struct ndp_manifest *m)
{
    struct ndp_removal_v2 named;memset(&named,0,sizeof(named));named.devnode.kind=m->tail.kind;
    named.version=NDP_REMOVAL_VERSION;named.size=sizeof(named);
    memcpy(named.package,m->package,sizeof(named.package));memcpy(named.hardware_id,m->hardware_id,sizeof(named.hardware_id));
    uint8_t removal[32+sizeof(named)];memset(removal,0,32);rb_put32(removal,1);rb_put32(removal+4,1);rb_put32(removal+8,sizeof(named));
    memcpy(removal+32,&named,sizeof(named));unsigned slot;CHECK(!rb_connect(&ndtx_broker,1,&slot));
    int e=ndtx_execute(slot,removal,sizeof(removal));
    if(e) fprintf(stderr,"companion fixture removal: %d\n",e);
    CHECK(!e);
}
static void test_joined_ndis_companion(struct snapshot_link *link)
{
    ndtx_build_inf();ndtx_link=link;ndtx_io=(struct wr_io){NULL,ndtx_read,ndtx_write,ndtx_patch,ndtx_sync,ndtx_log};
    char reason[160];struct dp_plan *parsed=malloc(sizeof(*parsed));CHECK(parsed);
    /* The initiator: the joined fixture's miniport, from its Unicode INF. */
    make_manifest(0);CHECK(!dp_parse_language(parsed,"netdrv.inf",&manifest->device,2,0x410,ndtx_fetch,NULL,reason));
    memcpy(manifest,&parsed->manifest,parsed->manifest.size);manifest->enabled=0;strcpy(manifest->reason,NDP_DISABLED);
    memset(sources,0,sizeof(sources));
    for(unsigned i=0;i<manifest->file_count;i++) {
        const int inf=!strcmp(manifest->files[i].name,"netdrv.inf");
        const void *data=inf?(const void *)ndtx_inf_source:(const void *)driver_bytes;size_t n=inf?ndtx_inf_bytes:sizeof(driver_bytes)-1;
        manifest->files[i].bytes=(uint32_t)n;sha256(data,n,manifest->files[i].hash);
        strcpy(sources[i],inf?"netdrv.inf":"bin/netdrv.sys");
    }
    ndp_seal(manifest);
    kernel_file("C:/Program Files/pack/netdrv.inf",ndtx_inf_source,ndtx_inf_bytes);
    /* The companion component. */
    int pe=dp_parse_component_media(parsed,"fxproto.inf","fx_proto",2,0x0409u,NULL,0,ndtx_proto_fetch,NULL,reason);
    if(pe) fprintf(stderr,"companion component parse: %d %s\n",pe,reason);
    CHECK(!pe);
    struct ndp_manifest *proto=calloc(1,NDP_MANIFEST_MAX);CHECK(proto);memcpy(proto,&parsed->manifest,parsed->manifest.size);free(parsed);
    proto->enabled=0;strcpy(proto->reason,NDP_DISABLED);
    char proto_sources[NDP_FILES][192];memset(proto_sources,0,sizeof(proto_sources));
    for(unsigned i=0;i<proto->file_count;i++) {
        const int inf=!strcmp(proto->files[i].name,"fxproto.inf");
        const void *data=inf?(const void *)ndtx_proto_inf:(const void *)ndtx_proto_sys;
        size_t n=inf?sizeof(ndtx_proto_inf)-1:sizeof(ndtx_proto_sys)-1;
        proto->files[i].bytes=(uint32_t)n;sha256(data,n,proto->files[i].hash);strcpy(proto_sources[i],proto->files[i].name);
    }
    ndp_seal(proto);CHECK(ndp_manifest_valid(proto) && ndp_root_kind(proto->tail.kind) && ndp_manifest_file_effects(proto));
    kernel_file("C:/Program Files/pack/fxproto.inf",ndtx_proto_inf,sizeof(ndtx_proto_inf)-1);
    kernel_file("C:/Program Files/pack/fxproto.sys",ndtx_proto_sys,sizeof(ndtx_proto_sys)-1);
    const char root[]="/Program Files/pack";
    size_t an=0,bn=0,pn=0;uint8_t *a=ndtx_upload(manifest,(const char (*)[192])sources,root,&an);
    uint8_t *b=ndtx_upload(proto,(const char (*)[192])proto_sources,root,&bn);
    uint8_t *pair=ndtx_pair(a,an,proto,(const char (*)[192])proto_sources,root,&pn);
    char main_dir[128],proto_dir[128],proto_stage[140],proto_backup[140],proto_files[160];
    snprintf(main_dir,sizeof(main_dir),"C:/System/drivers/%s/manifest.ndp",manifest->package);
    snprintf(proto_dir,sizeof(proto_dir),"C:/System/drivers/%s/manifest.ndp",proto->package);
    snprintf(proto_stage,sizeof(proto_stage),"C:/System/drivers/%s.stage",proto->package);
    snprintf(proto_backup,sizeof(proto_backup),"C:/System/drivers/%s.remove",proto->package);
    snprintf(proto_files,sizeof(proto_files),"C:/System/drivers/%s/files.ndp",proto->package);
    const char *target="C:/WINDOWS/SYSTEM32/DRIVERS/fxproto.sys";
    const char *cuts[]={NULL,"companion-ownership-prepared","companion-ownership-published","companion-previous-detached",
                        "companion-published","files-applied","companion-files-ready-bytes","companion-files-ready",
                        "companion-files-applied","apply-durable","commit-durable","recovered-commit",
                        "companion-recovered-commit","journal-retired"};
    const unsigned forward_from=10;   /* commit-durable: COMMIT is durable */
    unsigned trials=0;
    for(unsigned trial=0;trial<sizeof(cuts)/sizeof(cuts[0]);trial++) {
        ndtx_clear_hives();ndtx_step=ndtx_fail=ndtx_apply_fail=0;ndtx_start();ndtx_preference();
        unsigned slot;CHECK(!rb_connect(&ndtx_broker,1,&slot));
        int e=ndtx_execute(slot,b,bn);
        if(e) fprintf(stderr,"companion fixture install: %d\n",e);
        CHECK(!e && kernel_exists(proto_dir) && kernel_exists(target) && kernel_exists(proto_files));
        size_t got=0;struct ndp_manifest *before=calloc(1,NDP_MANIFEST_MAX);CHECK(before);
        CHECK(!kernel_read(proto_dir,before,NDP_MANIFEST_MAX,&got));
        CHECK(!rb_connect(&ndtx_broker,1,&slot));
        pack_cut_step=cuts[trial];pack_cut_hit=false;
        e=ndtx_execute(slot,pair,pn);
        fprintf(stderr,"two-package transaction trial=%u cut=%s result=%d\n",trial,cuts[trial]?cuts[trial]:"none",e);
        CHECK(e==(trial?-EIO:0));if(trial) CHECK(pack_cut_hit && ndtx_broker.faulted);
        pack_cut_step=NULL;pack_cut_hit=false;ndtx_stop();ndtx_recover();
        const int forward=!trial || trial>=forward_from;
        ndtx_state(forward);
        /* Both records, or neither: the companion is installed either way
         * (as it was, or reconfigured with the same files), never twice. */
        CHECK(kernel_exists(main_dir)==(forward!=0) && kernel_exists(proto_dir) && !kernel_exists(proto_stage) &&
              !kernel_exists(proto_backup) && kernel_exists(target) && kernel_exists(proto_files) &&
              !kernel_exists("C:/System/drivers/_ndp.transaction"));
        struct ndp_manifest *after=calloc(1,NDP_MANIFEST_MAX);CHECK(after);
        CHECK(!kernel_read(proto_dir,after,NDP_MANIFEST_MAX,&got) && ndp_manifest_valid(after) && !strcmp(after->package,proto->package));
        if(!forward) CHECK(after->size==before->size && !memcmp(after,before,before->size));
        free(before);free(after);
        if(forward) {
            uint8_t removal[68]={0};rb_put32(removal,1);rb_put32(removal+4,1);rb_put32(removal+8,36);
            memcpy(removal+32,&manifest->device,32);rb_put32(removal+64,manifest->tail.kind);
            CHECK(!rb_connect(&ndtx_broker,1,&slot));CHECK(!ndtx_execute(slot,removal,sizeof(removal)));
        }
        ndtx_remove_component(proto);
        CHECK(!kernel_exists(proto_dir) && !kernel_exists(target));
        ndtx_state(0);ndtx_stop();trials++;
    }
    /* A fresh companion's destination queue, including a target the first
     * package just wrote: preparation sees that first queue's real result.
     * Every durable cut is replayed with one joined decision. */
    free(pair);
    char shared_inf[sizeof(ndtx_proto_inf)+32];
    const char *copy=strstr(ndtx_proto_inf,"fxproto.sys,,,2");CHECK(copy);
    snprintf(shared_inf,sizeof(shared_inf),"%.*snetdrv.sys,fxproto.sys,,2%s",(int)(copy-ndtx_proto_inf),ndtx_proto_inf,copy+strlen("fxproto.sys,,,2"));
    char *dir=strstr(shared_inf,"P.files=12");CHECK(dir);dir[strlen("P.files=1")]='1';ndtx_proto_source=shared_inf;
    parsed=malloc(sizeof(*parsed));CHECK(parsed);
    CHECK(!dp_parse_component_media(parsed,"fxproto.inf","fx_proto",2,0x0409u,NULL,0,ndtx_proto_fetch,NULL,reason));
    memcpy(proto,&parsed->manifest,parsed->manifest.size);memcpy(proto_sources,parsed->source,sizeof(proto_sources));
    free(parsed);proto->enabled=0;strcpy(proto->reason,NDP_DISABLED);
    for(unsigned i=0;i<proto->file_count;i++) {
        bool inf=!strcmp(proto->files[i].name,"fxproto.inf");const void *bytes=inf?(const void *)shared_inf:(const void *)ndtx_proto_sys;
        size_t length=inf?strlen(shared_inf):sizeof(ndtx_proto_sys)-1;proto->files[i].bytes=(uint32_t)length;sha256(bytes,length,proto->files[i].hash);
    }
    ndp_seal(proto);kernel_file("C:/Program Files/pack/fxproto.inf",shared_inf,strlen(shared_inf));
    pair=ndtx_pair(a,an,proto,(const char (*)[192])proto_sources,root,&pn);
    const char *shared="C:/Windows/SYSTEM/netdrv.sys";
    const char *fresh_cuts[]={NULL,"companion-published","companion-files-ready-bytes","companion-files-ready",
        "companion-files-applied","apply-durable","commit-durable","companion-recovered-commit","journal-retired"};
    for(unsigned trial=0;trial<sizeof(fresh_cuts)/sizeof(fresh_cuts[0]);trial++) {
    ndtx_clear_hives();ndtx_step=ndtx_fail=ndtx_apply_fail=0;ndtx_start();ndtx_preference();
    unsigned slot;CHECK(!rb_connect(&ndtx_broker,1,&slot));
    pack_cut_step=fresh_cuts[trial];pack_cut_hit=false;
    int e=ndtx_execute(slot,pair,pn);
    fprintf(stderr,"fresh companion shared destination trial=%u cut=%s result=%d\n",trial,fresh_cuts[trial]?fresh_cuts[trial]:"none",e);
    CHECK(e==(trial?-EIO:0));if(trial) CHECK(pack_cut_hit && ndtx_broker.faulted);
    pack_cut_step=NULL;pack_cut_hit=false;ndtx_stop();ndtx_recover();
    const int forward=!trial || trial>=6;
    CHECK(kernel_exists(main_dir)==forward && kernel_exists(proto_dir)==forward && kernel_exists(shared)==forward && !kernel_exists(proto_stage) &&
          !kernel_exists("C:/System/drivers/netpkg.stage") && !kernel_exists("C:/System/drivers/_ndp.transaction"));
    if(forward) {
    uint8_t bytes[128];size_t got;CHECK(!kernel_read(shared,bytes,sizeof(bytes),&got) && got==sizeof(ndtx_proto_sys)-1 &&
        !memcmp(bytes,ndtx_proto_sys,got));
    { uint8_t removal[68]={0};rb_put32(removal,1);rb_put32(removal+4,1);rb_put32(removal+8,36);
      memcpy(removal+32,&manifest->device,32);rb_put32(removal+64,manifest->tail.kind);
      CHECK(!rb_connect(&ndtx_broker,1,&slot));CHECK(!ndtx_execute(slot,removal,sizeof(removal))); }
    ndtx_remove_component(proto);
    }
    ndtx_state(0);ndtx_stop();trials++;
    }
    ndtx_proto_source=ndtx_proto_inf;
    free(a);free(b);free(pair);free(proto);ndtx_clear_hives();make_manifest(0);
    kernel_file("C:/Program Files/pack/netdrv.inf",inf_bytes,sizeof(inf_bytes)-1);
    printf("PASS fx-ndis round 33 two-package transaction: a component carried with an installation, %u cuts (companion "
           "ownership, namespace, files, COMMIT, recovery), both records or neither after recovery, owned files carried, "
           "fresh companion with destination files installed atomically\n",trials);
}
