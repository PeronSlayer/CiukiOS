/* Real FAT media and durable journal fault injection. No image boot.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native_layout_fat.h"
#include "native_migration.h"
#include "native_layout_measure.h"
#include "fake.h"
#include "scan.h"
#include "vfs.h"
#include <ciuki/sha256.h>
#include <ciuki/blkpart.h>
#include <assert.h>
#include <stdio.h>

#define OK(x) do { int e_=(x);if(e_) { fprintf(stderr,"line %u: %s = %d\n",__LINE__,#x,e_);abort(); } } while(0)
static struct fake media;
static struct block_cache cache;
static struct fat_volume volume,baseline;
static struct nl_fat adapter;
static struct nl_journal journal;
static struct nl_io hooks,io;
static struct fat_entry files[8],source,target,old_parent;
static uint8_t intent[NL_INTENT_BYTES],bundle[4096],checkpoint[512],selector[512];
static unsigned proof_calls,pins,releases,recovery_calls;
static bool recover_enabled;
static uint32_t original_first;
static uint32_t retained_next;
static unsigned armed_events;
static bool expect_extra;
static const char *expected_data="current user data";
static struct blkdev *geometry_front,*geometry_back;
static unsigned guarded_writes;
struct blkdev *fat_layout_backing_device(struct blkdev *d) { return d==geometry_front ? geometry_back : 0; }
static const char *source_name="Source profile with a long persistent name crossing a directory sector boundary";
static const char *target_name="Allocated profile with another very long persistent name crossing the directory boundary";
static bool populated_profile;
static char long_name[256];
static void header(uint8_t *p,uint64_t sequence) {
    nl_put64(p+16,sequence);nl_put64(p+24,77);nl_put64(p+32,9);nl_put64(p+40,1);
}
static uint32_t wire_crc(const uint8_t *p,size_t n) {
    uint32_t x=UINT32_MAX;
    for(size_t i=0;i<n;i++) { x^=i>=48 && i<52 ? 0 : p[i];for(unsigned j=0;j<8;j++) x=(x>>1)^(0xedb88320u&(0u-(x&1))); }
    return ~x;
}
static void reseal(uint8_t *p,size_t n) { fs_wr32(p+48,wire_crc(p,n)); }
static void table(uint8_t p[512],const char *magic) {
    memset(p,0,512);memcpy(p,"CTBL",4);fs_wr16(p+4,1);fs_wr16(p+6,64);fs_wr32(p+8,512);
    header(p,1);fs_wr32(p+52,56);memcpy(p+64,magic,4);fs_wr32(p+72,512);sha256("",0,p+88);reseal(p,512);
}
static struct fat_entry mkdir_at(uint32_t parent,const char *name) {
    struct fat_entry out;OK(fat_create(&volume,parent,name,FAT_ATTR_DIR,&out));return out;
}
static struct fat_entry put(uint32_t parent,const char *name,const void *p,size_t n) {
    struct fat_entry out;OK(fat_create(&volume,parent,name,0,&out));size_t done=0;
    OK(fat_write(&volume,&out,0,p,n,&done));assert(done==n);return out;
}
static void save_wire(const char *name,const void *p,size_t n) {
    char path[128];snprintf(path,sizeof(path),"build/host/fs/nl-%s.bin",name);
    FILE *f=fopen(path,"wb");assert(f);assert(fwrite(p,1,n,f)==n);assert(!fclose(f));
}
static int object_proof(void *ctx,const uint8_t *p,bool after) {
    (void)ctx;(void)after;proof_calls++;
    if(nl_get64(p+80)!=123 || nl_get64(p+88)!=456 || nl_get64(p+112)!=789 || p[448]!=42 ||
       fs_rd32(p+96)!=original_first) return -FS_EACCES;
    if(fs_rd32(p+64)==1 && original_first) for(unsigned f=0;f<volume.fats;f++) {
        uint8_t sector[512];uint64_t lba=volume.start+volume.reserved+(uint64_t)f*volume.fat_sectors+original_first/128;
        if(fake_raw_read(&media,lba,sector) || (fs_rd32(sector+(original_first%128)*4)&0x0fffffff)!=retained_next) return -FS_EAGAIN;
    }
    return 0;
}
static int pin_object(void *ctx,const uint8_t *p,bool hold) {
    (void)ctx;if(nl_get64(p+112)!=789) return -FS_EACCES;
    if(hold) pins++;else releases++;return 0;
}
static int metadata_agreement(void *ctx,const uint8_t *p) {
    (void)ctx;return nl_get64(p+24)==77 && (nl_get64(p+40)==1 || nl_get64(p+40)==2) ? 0 : -FS_EUCLEAN;
}
static void bind(void) {
    OK(nl_fat_bind(&adapter,&volume,files,&hooks,&io));
    OK(nl_open(&journal,&io));
}
int native_layout_mount_recover(struct fat_volume *v,uint32_t anchor) {
    (void)anchor;recovery_calls++;
    if(!recover_enabled) return -FS_EUCLEAN;
    /* The real mount invokes the engine BEFORE scan/reclaim. This fixture
     * supplies the future bridge's retained mappings and OWNER proof. */
    assert(v==&volume && !v->scan_complete && !v->scan_passes && !v->repaired_lost);
    int e=nl_fat_bind(&adapter,v,files,&hooks,&io);
    if(!e) e=nl_open(&journal,&io);
    if(!e) e=nl_replay(&journal);
    return e ? e : -FS_EAGAIN; /* maintenance is not ordinary mount admission */
}
static void discard(void) {
    fake_power_loss(&media);cache_destroy(&cache);OK(cache_init(&cache,256*1024));
}
static void reset(void) {
    discard();fake_reset(&media);volume=baseline;volume.cache=&cache;bind();
    media.events=media.writes=media.flushes=media.flush_calls=0;
}
static void ownership(void) {
    struct scan_result s=independent_scan(media.fd,0);
    assert(!s.crosslinks && !s.corrupt && !s.divergent && !s.lost);
    volume.mounted=true;fat_layout_refresh(&volume);
    struct fat_entry a,b;int ea=fat_lookup(&volume,old_parent.first,source_name,&a);
    int eb=fat_lookup(&volume,target.first,target_name,&b);
    assert((!ea && eb==-FS_ENOENT) || (ea==-FS_ENOENT && !eb));
    struct fat_entry *live=ea ? &b : &a;
    assert(live->first==original_first && live->size==source.size && live->attr==source.attr);
    struct fat_entry dot;OK(fat_lookup(&volume,original_first,"..",&dot));
    assert(dot.first==(ea ? target.first : old_parent.first));
    struct fat_entry data;OK(fat_lookup(&volume,original_first,"User bytes.bin",&data));
    char bytes[32]={0};size_t done=0;OK(fat_read(&volume,&data,0,bytes,sizeof(bytes),&done));
    assert(done==17 && !memcmp(bytes,expected_data,17));
    OK(fat_lookup(&volume,original_first,long_name,&data));
    assert(data.lfn_count==(strlen(long_name)+12)/13 && data.size==6 && (data.attr&7)==7);
    char short_name[40];strcpy(short_name,data.alias);struct fat_entry alias;OK(fat_lookup(&volume,original_first,short_name,&alias));
    assert(alias.first==data.first && alias.index==data.index);
    if(expect_extra) { OK(fat_lookup(&volume,original_first,"New after trial.txt",&data));assert(data.size==14); }
}
static void seed(const char *image) {
    OK(fake_open(&media,image));media.undo_enabled=true;media.assert_io_unlocked=false;
    OK(cache_init(&cache,256*1024));OK(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true));
    struct fat_entry system=mkdir_at(volume.root,"System"),update=mkdir_at(system.first,"Update");
    struct fat_entry windows=mkdir_at(volume.root,"Windows");old_parent=mkdir_at(windows.first,"Profiles");
    struct fat_entry native=mkdir_at(volume.root,"CiukiOS");target=mkdir_at(native.first,"Users");
    for(unsigned i=0;i<12;i++) {
        char name[20];snprintf(name,sizeof(name),"FILL%u",i);put(old_parent.first,name,"",0);put(target.first,name,"",0);
    }
    source=mkdir_at(old_parent.first,source_name);original_first=source.first;
    put(source.first,"User bytes.bin","current user data",17);
    if(populated_profile) {
        struct fat_entry documents=mkdir_at(source.first,"Documents"),desktop=mkdir_at(documents.first,"Desktop");
        put(desktop.first,"Personal note.txt","personal desktop",16);
        struct fat_entry saves=mkdir_at(documents.first,"Saves");put(saves.first,"game.sav","latest game save",16);
        struct fat_entry start=mkdir_at(source.first,"Start Menu"),programs=mkdir_at(start.first,"Programs");
        const char *local="C:\\Games\\Fixture\\GAME.EXE\nC:\\Games\\Fixture\n";
        const char *external="E:\\Games\\External\\GAME.EXE\nE:\\Games\\External\n";
        put(programs.first,"Fixture game.lnk",local,strlen(local));
        put(programs.first,"External game.lnk",external,strlen(external));
        struct fat_entry app=mkdir_at(source.first,"Application Data"),telegram=mkdir_at(app.first,"Telegram");
        put(telegram.first,"settings.bin","opaque telegram",15);
        struct fat_entry settings=mkdir_at(source.first,"Settings"),dos=mkdir_at(settings.first,"DOS");
        put(settings.first,"preferences.cfg","theme=classic\n",14);
        put(dos.first,"export.sav","dos export data",15);
        struct fat_entry games=mkdir_at(volume.root,"Games"),game=mkdir_at(games.first,"Fixture");
        put(game.first,"GAME.EXE","redistributable fixture only",27);
        put(game.first,"save.dat","C game data",11);
        /* E: is a separate real FAT fixture supplied by the Python runner;
         * the opaque external link is retained, never copied across volumes. */
    }
    size_t long_prefix=populated_profile?180:250;
    memset(long_name,'L',long_prefix);memcpy(long_name+long_prefix,".data",6);
    struct fat_entry long_file=put(source.first,long_name,"secret",6);
    OK(fat_set_metadata(&volume,&long_file,FAT_ATTR_RO|FAT_ATTR_HIDDEN|FAT_ATTR_SYSTEM,0));
    put(target.first,"Allocated profile already here","occupied",8);
    struct fat_entry room=put(target.first,"Destination reserved reusable slots","",0);OK(fat_remove(&volume,&room,false));
    struct fat_entry anchor=mkdir_at(update.first,"NLAY"),gen=mkdir_at(anchor.first,"G0000000000000001");
    static const char *const names[]={"SELECT.0","SELECT.1","CHECK.0","CHECK.1","INTENT.0","INTENT.1","LOG0","LOG1"};
    uint8_t *zeros=calloc(1,2*NL_INTENT_BYTES);assert(zeros);
    for(unsigned i=0;i<8;i++) files[i]=put(anchor.first,names[i],zeros,i<4 ? 512 : i<6 ? NL_INTENT_BYTES : 2*NL_INTENT_BYTES);
    free(zeros);
    const char *const blobs[]={"ACCOUNT","OWNER","ALIASES","FOLDERS","POLICY","PROJ"};
    const char *const magics[]={"CALI","CAFR","CPOL","CPRJ"};
    header(bundle,1);
    for(unsigned i=0;i<6;i++) {
        uint8_t data[512];if(i>=2) table(data,magics[i-2]);else { memset(data,0,sizeof(data));strcpy((char *)data,i ? "OWNER fixture" : "ACCOUNT fixture"); }
        size_t n=i<2 ? 16 : 512;put(gen.first,blobs[i],data,n);
        uint8_t *d=bundle+64+i*104;snprintf((char *)d,64,"/System/Update/NLAY/G0000000000000001/%s",blobs[i]);
        sha256(data,n,d+64);nl_put64(d+96,n);
    }
    OK(nl_seal(NL_STORAGE_BUNDLE,bundle,sizeof(bundle)));put(gen.first,"BUNDLE",bundle,sizeof(bundle));
    put(system.first,"VMM.ELF","qualified bridge fixture",24);
    put(system.first,"RECOVER.ELF","qualified recovery fixture",26);
    hooks.volume=77;hooks.proof=object_proof;hooks.pin=pin_object;hooks.metadata=metadata_agreement;
    sha256("qualified bridge fixture",24,hooks.bridge_sha256);sha256("qualified recovery fixture",26,hooks.recovery_sha256);
    header(selector,1);fs_wr32(selector+68,1);fs_wr32(selector+72,NL_PREPARED);fs_wr32(selector+76,1);nl_put64(selector+80,1);
    sha256(bundle,sizeof(bundle),selector+96);memset(selector+128,73,32);
    memcpy(selector+160,hooks.bridge_sha256,32);memcpy(selector+192,hooks.recovery_sha256,32);
    strcpy((char *)selector+224,"/System/VMM.ELF");strcpy((char *)selector+288,"/System/RECOVER.ELF");OK(nl_seal(NL_SELECTOR,selector,512));
    header(checkpoint,1);fs_wr32(checkpoint+68,1);fs_wr32(checkpoint+72,NL_PREPARED);fs_wr32(checkpoint+76,1);
    memcpy(checkpoint+104,selector+128,32);sha256("",0,checkpoint+136);memcpy(checkpoint+168,selector+96,32);OK(nl_seal(NL_CHECKPOINT,checkpoint,512));
    for(unsigned i=0;i<4;i++) { size_t done=0;OK(fat_write(&volume,&files[i],0,i<2 ? selector : checkpoint,512,&done));assert(done==512); }
    header(intent,1);nl_put64(intent+80,123);nl_put64(intent+88,456);nl_put64(intent+112,789);intent[448]=42;
    snprintf((char *)intent+128,160,"/Windows/Profiles/%s",source_name);snprintf((char *)intent+288,160,"/CiukiOS/Users/%s",target_name);
    OK(fat_layout_relocation(&volume,&source,target.first,target_name,intent));OK(nl_seal(NL_INTENT,intent,sizeof(intent)));
    if(!populated_profile) assert(fs_rd32(intent+76)>=5); /* both LFN sets cross sectors */
    OK(fat_layout_validate(&volume,intent));OK(fat_commit(&volume));
    uint8_t fat_sector[512];OK(fake_raw_read(&media,volume.start+volume.reserved+original_first/128,fat_sector));
    retained_next=fs_rd32(fat_sector+(original_first%128)*4)&0x0fffffff;
    /* The separately reserved growth cluster contains stale free-space data:
     * every cut matrix must include real zeroing writes before any FAT link. */
    memset(fat_sector,0xa5,sizeof(fat_sector));
    uint64_t unused=volume.start+volume.data_sector+(uint64_t)(volume.clusters-1)*volume.spc;
    for(unsigned i=0;i<volume.spc;i++) OK(fake_raw_write(&media,unused+i,fat_sector));
    baseline=volume;media.undo_count=0;
    save_wire("selector",selector,512);save_wire("checkpoint",checkpoint,512);save_wire("intent",intent,sizeof(intent));save_wire("bundle",bundle,sizeof(bundle));
    bind();media.events=media.writes=media.flushes=media.flush_calls=0;
}
static void cut_matrix(void) {
    media.reorder=true;
    OK(nl_arm(&journal,intent));armed_events=media.events;OK(nl_replay(&journal));unsigned events=media.events;
    ownership();assert(proof_calls && pins && releases);
    printf("H02 L2 forward baseline: %u device write/persist/barrier events, %u patches\n",events,fs_rd32(intent+76));
    for(unsigned mode=0;mode<3;mode++) for(unsigned cut=1;cut<=events;cut++) {
        reset();media.reorder=true;media.cut_mode=mode;media.cut_at=cut;
        int e=nl_arm(&journal,intent);if(!e) e=nl_replay(&journal);
        assert(e<0 && journal.poisoned);
        assert(nl_arm(&journal,intent)==-FS_EROFS);
        discard();media.cut_at=0;recover_enabled=true;unsigned called=recovery_calls;
        e=fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true);
        if(e!=-FS_EAGAIN) { fprintf(stderr,"cut %u mode %u resume=%d\n",cut,mode,e);abort(); }
        assert(recovery_calls==called+1 && !volume.scan_passes && !volume.repaired_lost);
        ownership();
    }
    printf("H02 L2 cuts: every %u event x 3 stable-cache subsets; replay before real mount scan/reclaim, one owner, chain/data/parent retained\n",events);
}
static void repeated_resume(void) {
    reset();OK(nl_arm(&journal,intent));discard();media.events=0;recover_enabled=true;
    assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN);
    unsigned events=media.events;ownership();
    for(unsigned cut=1;cut<=events;cut++) {
        reset();OK(nl_arm(&journal,intent));discard();media.events=0;media.cut_at=cut;
        assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)<0);
        discard();media.cut_at=0;
        assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN);ownership();
    }
    /* Cut after source removal became stable, then cut every resume event. */
    reset();media.cut_mode=3;media.cut_at=armed_events+1;
    OK(nl_arm(&journal,intent));assert(nl_replay(&journal)<0);discard();media.cut_at=0;media.events=0;
    assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN);
    unsigned detached_events=media.events;
    for(unsigned cut=1;cut<=detached_events;cut++) {
        reset();media.cut_mode=3;media.cut_at=armed_events+1;
        OK(nl_arm(&journal,intent));assert(nl_replay(&journal)<0);discard();media.events=0;media.cut_at=cut;
        assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)<0);discard();media.cut_at=0;
        assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN);ownership();
    }
    printf("H02 L2 repeated recovery: every %u armed and %u detached resume event cut again; no reclaim before replay\n",events,detached_events);
}
static void checkpoint_to(unsigned state,unsigned direction) {
    uint8_t next[512];memcpy(next,journal.checkpoint,512);nl_put64(next+16,nl_get64(next+16)+1);
    fs_wr32(next+72,state);fs_wr32(next+76,direction);OK(nl_seal(NL_CHECKPOINT,next,512));OK(nl_checkpoint_publish(&journal,next));
}
static void prepare_inverse(uint8_t *inverse) {
    reset();OK(nl_arm(&journal,intent));OK(nl_replay(&journal));
    /* Fixture-only native trial: the production selector is never activated.
     * Model ordinary post-trial edits/creations through real FAT, then drain
     * and fence it again before constructing CURRENT inverse evidence. */
    volume.layout_recovery=false;volume.readonly=false;volume.readonly_reason=0;
    struct fat_entry data,moved;OK(fat_lookup(&volume,original_first,"User bytes.bin",&data));size_t done;
    OK(fat_write(&volume,&data,0,"edited trial data",17,&done));assert(done==17);
    put(original_first,"New after trial.txt","new trial file",14);OK(fat_commit(&volume));
    OK(fat_lookup(&volume,target.first,target_name,&moved));
    checkpoint_to(NL_ROLLBACK_REQUESTED,2);checkpoint_to(NL_ROLLING_BACK,2);
    memset(inverse,0,NL_INTENT_BYTES);header(inverse,2);nl_put64(inverse+80,123);nl_put64(inverse+88,456);
    nl_put64(inverse+112,789);nl_put64(inverse+120,1);inverse[448]=42;
    memcpy(inverse+128,intent+288,160);memcpy(inverse+288,intent+128,160);
    OK(fat_layout_relocation(&volume,&moved,old_parent.first,source_name,inverse));OK(nl_seal(NL_INTENT,inverse,NL_INTENT_BYTES));
    /* Rebind's input is already durable, so no stale FAT/cache bytes survive. */
    bind();media.events=media.writes=media.flushes=media.flush_calls=0;
}
static void inverse_cuts(void) {
    uint8_t *inverse=malloc(NL_INTENT_BYTES);assert(inverse);expected_data="edited trial data";expect_extra=true;
    prepare_inverse(inverse);OK(nl_arm(&journal,inverse));OK(nl_replay(&journal));unsigned events=media.events;ownership();
    for(unsigned cut=1;cut<=events;cut++) {
        prepare_inverse(inverse);media.cut_at=cut;
        int e=nl_arm(&journal,inverse);if(!e) e=nl_replay(&journal);assert(e<0);
        discard();media.cut_at=0;recover_enabled=true;
        e=fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true);assert(e==-FS_EAGAIN);ownership();
    }
    free(inverse);expect_extra=false;expected_data="current user data";
    printf("H02 L2 inverse: every %u event cut, retained forward reference; post-trial edited bytes AND new file preserved\n",events);
}
static void inverse_resume_cuts(void) {
    uint8_t *p=malloc(NL_INTENT_BYTES);assert(p);expected_data="edited trial data";expect_extra=true;
    prepare_inverse(p);OK(nl_arm(&journal,p));discard();media.events=0;recover_enabled=true;
    assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN);
    unsigned events=media.events;ownership();
    for(unsigned cut=1;cut<=events;cut++) {
        prepare_inverse(p);OK(nl_arm(&journal,p));discard();media.events=0;media.cut_at=cut;
        assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)<0);
        discard();media.cut_at=0;
        assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN);ownership();
    }
    free(p);expected_data="current user data";expect_extra=false;
    printf("H02 L2 repeated inverse: every %u rollback-resume event cut again; current edits/new files retained\n",events);
}
static void publication_cuts(void) {
    for(unsigned which=0;which<2;which++) for(unsigned cut=1;cut<=3;cut++) {
        reset();OK(nl_arm(&journal,intent));OK(nl_replay(&journal));
        if(which) checkpoint_to(NL_METADATA_READY,1);
        media.events=0;media.cut_at=cut;
        if(!which) {
            uint8_t next[512];memcpy(next,journal.checkpoint,512);nl_put64(next+16,nl_get64(next+16)+1);
            fs_wr32(next+72,NL_METADATA_READY);OK(nl_seal(NL_CHECKPOINT,next,512));assert(nl_checkpoint_publish(&journal,next)<0);
        } else {
            uint8_t next[512];memcpy(next,selector,512);nl_put64(next+16,2);nl_put64(next+80,nl_get64(journal.checkpoint+16));
            fs_wr32(next+72,NL_METADATA_READY);OK(nl_seal(NL_SELECTOR,next,512));assert(nl_publish(&journal,next)<0);
        }
        discard();media.cut_at=0;recover_enabled=true;assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN);
        unsigned layout;assert(nl_admission(&journal,&layout)==-FS_EAGAIN);ownership();
    }
    puts("H02 L2 publication: every selector/checkpoint write, persist and barrier cut; old valid slot retained, mismatched generation never admitted");
}
static void record_tears(void) {
    for(unsigned sector=0;sector<128;sector++) {
        reset();OK(nl_arm(&journal,intent));uint64_t lba;
        OK(fat_layout_file_sector(&volume,&files[NL_INTENT0],sector*512,&lba));
        uint8_t bytes[512];OK(fake_raw_read(&media,lba,bytes));bytes[57]^=0x40;OK(fake_raw_write(&media,lba,bytes));
        OK(nl_replay(&journal));ownership();
    }
    reset();OK(nl_arm(&journal,intent));uint8_t bytes[512];
    for(unsigned i=NL_INTENT0;i<=NL_INTENT1;i++) {
        uint64_t lba;OK(fat_layout_file_sector(&volume,&files[i],0,&lba));OK(fake_raw_read(&media,lba,bytes));
        bytes[57]^=0x40;OK(fake_raw_write(&media,lba,bytes));
    }
    assert(nl_replay(&journal)==-FS_EUCLEAN);
    reset();OK(nl_arm(&journal,intent));uint64_t lba;OK(fat_layout_file_sector(&volume,&files[NL_LOG1],512,&lba));
    OK(fake_raw_read(&media,lba,bytes));bytes[57]^=64;OK(fake_raw_write(&media,lba,bytes));assert(nl_open(&journal,&io)==-FS_EUCLEAN);
    static const unsigned tears[]={0,1,48,128,352,511};
    for(unsigned i=0;i<sizeof(tears)/sizeof(tears[0]);i++) {
        reset();OK(nl_arm(&journal,intent));OK(nl_replay(&journal));checkpoint_to(NL_METADATA_READY,1);
        uint8_t next[512];memcpy(next,selector,512);nl_put64(next+16,2);nl_put64(next+80,nl_get64(journal.checkpoint+16));
        fs_wr32(next+72,NL_METADATA_READY);OK(nl_seal(NL_SELECTOR,next,512));
        OK(fat_layout_file_sector(&volume,&files[NL_SELECT1],0,&media.torn_lba));media.torn_bytes=tears[i];
        assert(nl_publish(&journal,next)==-FS_EIO);discard();media.torn_lba=UINT64_MAX;
        assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN);ownership();
    }
    puts("H02 L2 record tears: all 128 CINT sectors with intact redundant copy; both bad CINTs/log mismatch protected; torn selector boundaries fall back safely");
}
static void rejection_tests(void) {
    reset();uint8_t *bad=malloc(sizeof(intent));assert(bad);memcpy(bad,intent,sizeof(intent));
    unsigned writes=media.writes;
    nl_put64(bad+112,0);assert(nl_seal(NL_INTENT,bad,sizeof(intent))<0);assert(nl_arm(&journal,bad)<0);
    memcpy(bad,intent,sizeof(intent));nl_put64(bad+80,999);OK(nl_seal(NL_INTENT,bad,sizeof(intent)));assert(nl_arm(&journal,bad)==-FS_EACCES);
    memcpy(bad,intent,sizeof(intent));bad[512+16]^=1;reseal(bad,sizeof(intent));assert(nl_arm(&journal,bad)<0);
    memcpy(bad,intent,sizeof(intent));nl_put64(bad+512,media.dev.capacity+1);OK(nl_seal(NL_INTENT,bad,sizeof(intent)));assert(nl_arm(&journal,bad)<0);
    assert(media.writes==writes);free(bad);
    reset();uint8_t fat_sector[512];uint64_t fat_lba=volume.start+volume.reserved+original_first/128;
    OK(fake_raw_read(&media,fat_lba,fat_sector));fs_wr32(fat_sector+(original_first%128)*4,0);OK(fake_raw_write(&media,fat_lba,fat_sector));
    unsigned unchanged=media.writes;assert(nl_arm(&journal,intent)==-FS_EAGAIN && media.writes==unchanged);
    reset();
    struct nl_journal saved=journal;
    fs_wr32(journal.checkpoint+100,NL_LOG_MAX);assert(nl_arm(&journal,intent)==-FS_ENOSPC);journal=saved;
    nl_put64(journal.checkpoint+16,UINT64_MAX);assert(nl_arm(&journal,intent)<0);journal=saved;
    /* A valid envelope with conflicting identity/format cannot be silently
     * discarded in favor of an older slot. */
    uint8_t record[512];memcpy(record,selector,512);nl_put64(record+24,78);reseal(record,512);
    OK(io.write(io.ctx,NL_SELECT1,0,record,512));OK(io.barrier(io.ctx));assert(nl_open(&journal,&io)<0);
    reset();memcpy(record,selector,512);record[4]=2;reseal(record,512);
    OK(io.write(io.ctx,NL_SELECT1,0,record,512));OK(io.barrier(io.ctx));assert(nl_open(&journal,&io)<0);
    reset();memset(record,0,512);OK(io.write(io.ctx,NL_SELECT0,0,record,512));OK(io.write(io.ctx,NL_SELECT1,0,record,512));OK(io.barrier(io.ctx));assert(nl_open(&journal,&io)<0);
    reset();memset(record,0,512);OK(io.write(io.ctx,NL_CHECK0,0,record,512));OK(io.write(io.ctx,NL_CHECK1,0,record,512));OK(io.barrier(io.ctx));assert(nl_open(&journal,&io)<0);
    reset();io.bridge_sha256[0]^=1;assert(nl_open(&journal,&io)<0);
    reset();memcpy(record,selector,512);nl_put64(record+16,2);record[96]^=1;OK(nl_seal(NL_SELECTOR,record,512));
    OK(io.write(io.ctx,NL_SELECT1,0,record,512));OK(io.barrier(io.ctx));assert(nl_open(&journal,&io)<0);
    reset();memcpy(record,selector,512);fs_wr32(record+72,NL_BRIDGE_STAGED);fs_wr32(record+76,0);OK(nl_seal(NL_SELECTOR,record,512));
    OK(io.write(io.ctx,NL_SELECT1,0,record,512));OK(io.barrier(io.ctx));assert(nl_open(&journal,&io)<0);
    reset();OK(nl_arm(&journal,intent));
    const uint8_t *patch=intent+512;uint64_t lba=nl_get64(patch);uint8_t live[512];OK(fake_raw_read(&media,lba,live));
    unsigned at=0;while(at<512 && (patch[16+at/8]&(1u<<(at%8)))) at++;assert(at<512);live[at]^=17;OK(fake_raw_write(&media,lba,live));
    unsigned before=media.writes;assert(nl_replay(&journal)==-FS_EUCLEAN && media.writes==before);
    uint8_t retained[512];OK(fake_raw_read(&media,lba,retained));assert(!memcmp(retained,live,512));
    puts("H02 L2 refusals: OWNER lease/identity, masks/volume, journal full, wrap, foreign/version/both-bad selectors, unrelated tear preserved without writes");
}
static void empty_file_test(void) {
    reset();struct fat_entry file;OK(fat_lookup(&volume,old_parent.first,"FILL0",&file));assert(!file.first && !file.size);
    uint8_t *p=calloc(1,NL_INTENT_BYTES);assert(p);header(p,1);nl_put64(p+80,123);nl_put64(p+88,456);nl_put64(p+112,789);p[448]=42;
    strcpy((char *)p+128,"/Windows/Profiles/FILL0");strcpy((char *)p+288,"/CiukiOS/Users/Empty migrated file");
    OK(fat_layout_relocation(&volume,&file,target.first,"Empty migrated file",p));OK(nl_seal(NL_INTENT,p,NL_INTENT_BYTES));
    uint32_t saved=original_first;original_first=0;OK(nl_arm(&journal,p));OK(nl_replay(&journal));original_first=saved;
    fat_layout_refresh(&volume);OK(fat_lookup(&volume,target.first,"Empty migrated file",&file));assert(!file.first && !file.size);
    struct scan_result scan=independent_scan(media.fd,0);assert(!scan.lost && !scan.corrupt && !scan.crosslinks);free(p);
    puts("H02 L2 zero-byte file: no cluster fabricated, exact owning entry relocated, no lost allocation");
}
#define PARTITION_PREFIX 4096u
static int offset_read(struct blkdev *d,uint64_t lba,uint32_t n,void *p) {
    struct blkdev *back=d->ctx;return lba<PARTITION_PREFIX ? -FS_EIO : back->read(back,lba-PARTITION_PREFIX,n,p);
}
static int offset_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *p) {
    struct blkdev *back=d->ctx;return lba<PARTITION_PREFIX ? -FS_EIO : back->write(back,lba-PARTITION_PREFIX,n,p);
}
static int offset_flush(struct blkdev *d) { struct blkdev *back=d->ctx;return back->flush(back); }
static int guarded_read(struct blkdev *d,uint64_t lba,uint32_t n,void *p) {
    struct blkdev *back=d->ctx;return back->read(back,lba,n,p);
}
static int guarded_write(struct blkdev *d,uint64_t lba,uint32_t n,const void *p) {
    guarded_writes++;struct blkdev *back=d->ctx;return back->write(back,lba,n,p);
}
static int guarded_flush(struct blkdev *d) { struct blkdev *back=d->ctx;return back->flush(back); }
static void partition_test(void) {
    reset();struct blkdev disk={.read=offset_read,.write=offset_write,.flush=offset_flush,
        .capacity=media.dev.capacity+PARTITION_PREFIX,.sector_size=512,
        .write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=&media.dev};
    struct partition part={.start=PARTITION_PREFIX,.count=media.dev.capacity};struct blkpart view;
    OK(blkpart_init(&view,&disk,&part));struct blkdev gated={.read=guarded_read,.write=guarded_write,.flush=guarded_flush,
        .capacity=media.dev.capacity,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED,.ctx=blkpart_device(&view)};
    geometry_front=&gated;geometry_back=blkpart_device(&view);volume.dev=&gated;
    uint8_t *p=malloc(NL_INTENT_BYTES);assert(p);memcpy(p,intent,NL_INTENT_BYTES);
    fs_wr32(p+76,0);memset(p+512,0,NL_INTENT_BYTES-512);
    OK(fat_layout_relocation(&volume,&source,target.first,target_name,p));OK(nl_seal(NL_INTENT,p,NL_INTENT_BYTES));
    bind();assert(io.first_lba==PARTITION_PREFIX);
    for(unsigned i=0;i<fs_rd32(p+76);i++) assert(nl_get64(p+512+i*1120)>=PARTITION_PREFIX+volume.data_sector);
    OK(nl_arm(&journal,p));OK(nl_replay(&journal));ownership();assert(guarded_writes);
    unsigned before=media.writes;uint8_t sector[512];view.block.request_offset++;
    assert(io.sector(io.ctx,false,nl_get64(p+512),sector)==-FS_EIO && media.writes==before);
    view.block.request_offset--;free(p);reset();geometry_front=geometry_back=0;
    puts("H02 L2 partition view: absolute physical LBAs include the pinned partition offset, real blkpart IO reaches the same bytes; changed view refused");
}
static void deferred_admission_test(void) {
    reset();discard();recover_enabled=false;unsigned before=media.writes,called=recovery_calls;
    OK(fat_prepare_removable(&volume,&cache,&media.dev,0,media.dev.capacity));volume.preparing=false;
    assert(volume.layout_probe_pending && !volume.scan_passes && media.writes==before);
    struct vfs space;struct vfs_table table;vfs_init(&space);OK(vfs_attach(&space,2,&volume));OK(vfs_table_init(&space,&table,2));
    assert(vfs_open(&table,"C:/Windows/Profiles/FILL0",VFS_READ,0,0)<0);
    assert(volume.layout_recovery && recovery_calls==called+1 && !volume.scan_passes && media.writes==before);
    vfs_table_destroy(&table);vfs_destroy(&space);recover_enabled=true;
    puts("H02 L2 deferred header: first foreground lookup proves the anchor under the volume turn, recovery refusal precedes path access and every reclaim/write");
}
static void disabled_cache_test(void) {
    reset();int (*flush)(struct blkdev *)=media.dev.flush;
    media.dev.write_cache_state=BLKDEV_CACHE_DISABLED;media.dev.flush=0;media.reorder=false;bind();
    unsigned before=media.flush_calls;OK(nl_arm(&journal,intent));OK(nl_replay(&journal));assert(media.flush_calls==before);ownership();
    media.dev.write_cache_state=BLKDEV_CACHE_ENABLED;media.dev.flush=flush;media.reorder=true;reset();
    puts("H02 L2 disabled device cache: qualified synchronous durable writes need no nonexistent FLUSH command");
}
static void growth_test(void) {
    reset();/* read-only preparation is legal under the exclusive fence */
    uint8_t *growth=calloc(1,NL_INTENT_BYTES);assert(growth);header(growth,1);
    nl_put64(growth+80,123);nl_put64(growth+88,456);nl_put64(growth+112,789);growth[448]=42;
    strcpy((char *)growth+128,"/CiukiOS/Users");strcpy((char *)growth+288,"/CiukiOS/Users");
    uint32_t c=volume.clusters+1;
    OK(fat_layout_capacity(&volume,target.first,c,growth));OK(nl_seal(NL_INTENT,growth,NL_INTENT_BYTES));OK(fat_layout_validate(&volume,growth));
    /* Capacity proof binds the directory, not the relocating profile. */
    uint32_t saved=original_first;original_first=target.first;
    OK(nl_arm(&journal,growth));OK(nl_replay(&journal));unsigned events=media.events;
    struct scan_result scan=independent_scan(media.fd,0);assert(!scan.crosslinks && !scan.corrupt && !scan.divergent && !scan.lost);
    original_first=saved;
    for(unsigned cut=1;cut<=events;cut++) {
        reset();original_first=target.first;media.cut_at=cut;media.reorder=true;
        int e=nl_arm(&journal,growth);if(!e) e=nl_replay(&journal);assert(e<0);
        discard();media.cut_at=0;recover_enabled=true;e=fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true);assert(e==-FS_EAGAIN);
        scan=independent_scan(media.fd,0);assert(!scan.crosslinks && !scan.corrupt && !scan.divergent && !scan.lost);original_first=saved;
    }
    printf("H02 L2 capacity: all %u cuts, zeroing before every FAT mirror and advisory FSInfo, no lost/crosslinked allocation\n",events);
    uint8_t *inverse=calloc(1,NL_INTENT_BYTES);assert(inverse);
    unsigned inverse_events=0;
    /* First iteration measures a successful inverse; then cut every event
     * while recreating the exact current empty-capacity evidence each time. */
    for(unsigned cut=0;cut<=inverse_events;cut++) {
        reset();original_first=target.first;OK(nl_arm(&journal,growth));OK(nl_replay(&journal));
        checkpoint_to(NL_ROLLBACK_REQUESTED,2);checkpoint_to(NL_ROLLING_BACK,2);
        memset(inverse,0,NL_INTENT_BYTES);header(inverse,2);nl_put64(inverse+80,123);nl_put64(inverse+88,456);
        nl_put64(inverse+112,789);nl_put64(inverse+120,1);inverse[448]=42;
        strcpy((char *)inverse+128,"/CiukiOS/Users");strcpy((char *)inverse+288,"/CiukiOS/Users");
        OK(fat_layout_capacity_inverse(&volume,growth,inverse));OK(nl_seal(NL_INTENT,inverse,NL_INTENT_BYTES));
        media.events=0;media.cut_at=cut;
        int e=nl_arm(&journal,inverse);if(!e) e=nl_replay(&journal);
        if(!cut) { assert(!e);inverse_events=media.events; }
        else { assert(e<0);discard();media.cut_at=0;assert(fat_mount(&volume,&cache,&media.dev,0,media.dev.capacity,true)==-FS_EAGAIN); }
        scan=independent_scan(media.fd,0);assert(!scan.crosslinks && !scan.corrupt && !scan.divergent && !scan.lost);original_first=saved;
    }
    free(inverse);free(growth);printf("H02 L2 inverse capacity: all %u cuts, empty allocation detached/released through every mirror before receipt\n",inverse_events);
}
#include "native_migration_test.inc"
int main(int argc,char **argv) {
    setvbuf(stdout,0,_IONBF,0);assert(argc==2 || argc==3);
    if(argc==3) {
        static const char *const old_names[]={"u000001f4","u000001f5","u000003e8","500","501","1000"};
        static const char *const names[]={"CiukiAdministrator","Guest","CiukiUser"};
        unsigned i=(unsigned)atoi(argv[2]); assert(i<6); populated_profile=true;
        source_name=old_names[i]; target_name=names[i%3]; seed(argv[1]); coordinator_matrix();
    } else {
        seed(argv[1]);cut_matrix();repeated_resume();inverse_cuts();inverse_resume_cuts();publication_cuts();record_tears();rejection_tests();empty_file_test();partition_test();deferred_admission_test();disabled_cache_test();growth_test();
    }
    reset();struct vfs space;vfs_init(&space);assert(vfs_attach(&space,2,&volume)==-FS_EUCLEAN);vfs_destroy(&space);
    cache_destroy(&cache);fake_power_loss(&media);fake_reset(&media);fake_close(&media);
    printf("H02 L2 footprint: journal=%zu adapter=%zu replay scratch=131072 bytes + bounded stack; no persistent per-volume allocation\n",sizeof(journal),sizeof(adapter));
    puts("H02 L2 storage PASS");return 0;
}
