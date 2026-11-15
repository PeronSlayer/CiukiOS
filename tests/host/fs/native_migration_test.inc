/* Real FAT coordinator restart matrix; boundaries use fixture identities.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
static bool migration_denied,migration_race;
static unsigned authorization_calls;
static unsigned maintenance_entries,finalizations;
static uint8_t second_bundle_sha256[32];
static int migration_authorize(void *ctx,enum nl_migration_action action,struct nl_migration_request *r,unsigned *count)
{
    (void)ctx; (void)action;
    if(migration_denied) return -FS_EACCES;
    memset(r,0,sizeof(*r)); r->volume=77; r->accounts=8; r->owners=20;
    memcpy(r->bridge,hooks.bridge_sha256,32); memcpy(r->recovery,hooks.recovery_sha256,32);
    memset(r->plan,73,32);
    if(migration_race && ++authorization_calls==2) r->owners++;
    *count=1; return 0;
}
static int migration_enter(void *ctx,enum nl_state state)
{
    (void)ctx; (void)state; maintenance_entries++;
    assert(!cache_dirty_bytes(&cache,&media.dev)); return 0;
}
static int migration_prepare(void *ctx,unsigned ordinal,const uint8_t *forward,uint8_t *p)
{
    (void)ctx; assert(!ordinal);
    if(!forward) { memcpy(p,intent,NL_INTENT_BYTES); return 0; }
    fat_layout_refresh(&volume);
    struct fat_entry current; int e=fat_lookup(&volume,target.first,target_name,&current); if(e) return e;
    nl_put64(p+80,123); nl_put64(p+88,456); nl_put64(p+112,789); p[448]=42;
    memcpy(p+128,forward+288,160); memcpy(p+288,forward+128,160);
    return fat_layout_relocation(&volume,&current,old_parent.first,source_name,p);
}
static int migration_bundle(void *ctx,unsigned layout,const uint8_t *cp,uint8_t digest[32])
{
    (void)ctx; (void)layout;
    /* L2's storage fixture has detached placeholder ACCOUNT/OWNER tables.
     * The independent L1 reader harness qualifies real codecs separately. */
    assert(nl_get64(cp+24)==77);
    memcpy(digest,nl_get64(cp+40)==2?second_bundle_sha256:selector+96,32); return 0;
}
static int migration_finalize(void *ctx) { (void)ctx; finalizations++; return 0; }
static const struct nl_migration_ops migration_ops={.authorize=migration_authorize,.enter=migration_enter,
    .prepare=migration_prepare,.bundle=migration_bundle,.finalize=migration_finalize};
static void measured_plan_inputs(void)
{
    uint8_t *seen=malloc(((size_t)volume.clusters+7)/8);assert(seen);
    size_t bytes=((size_t)volume.clusters+7)/8;
    unsigned writes=media.writes,flushes=media.flushes;
    uint32_t free_clusters=0,again=0;
    OK(fat_layout_measure_free(&volume,&free_clusters));
    uint32_t hint=volume.free_clusters;volume.free_clusters=0;
    OK(fat_layout_measure_free(&volume,&again));assert(again==free_clusters);volume.free_clusters=hint;
    struct nl_tree_measurement first={0},second={0};
    unsigned prefix=(unsigned)(2+strlen("/CiukiOS/Users/")+strlen(target_name)-strlen(source_name));
    OK(fat_layout_measure_tree(&volume,&source,prefix,seen,bytes,&first));
    OK(fat_layout_measure_tree(&volume,&source,prefix,seen,bytes,&second));
    assert(!memcmp(&first,&second,sizeof(first)) && first.directories>=10 && first.files>=9 && first.clusters);
    assert(fat_layout_measure_tree(&volume,&source,259,seen,bytes,&second)==-FS_ENAMETOOLONG);
    assert(!memcmp(&first,&second,sizeof(first)));
    assert(fat_layout_measure_tree(&volume,&source,prefix,seen,bytes-1,&second)==-FS_EINVAL);
    assert(media.writes==writes && media.flushes==flushes);free(seen);
    printf("H02 planner %s: files=%llu directories=%llu bytes=%llu clusters=%u free=%u; repeated FAT digest, FSInfo ignored, path/bitmap refusal, zero writes PASS\n",
        target_name,(unsigned long long)first.files,(unsigned long long)first.directories,(unsigned long long)first.bytes,first.clusters,free_clusters);
}
static int migration_run(enum nl_migration_action action)
{
    for(unsigned steps=0;steps<20;steps++) {
        int e=nl_migration_step(&journal,&migration_ops,action); if(e!=1) return e;
    }
    return -FS_EUCLEAN;
}
static void populated_contents(void);
static void bridge_baseline(void)
{
    reset(); volume.layout_recovery=false;volume.readonly=false;volume.readonly_reason=0;
    struct fat_entry system,update,anchor;
    OK(fat_lookup(&volume,volume.root,"System",&system));OK(fat_lookup(&volume,system.first,"Update",&update));
    OK(fat_lookup(&volume,update.first,"NLAY",&anchor));
    struct fat_entry gen=mkdir_at(anchor.first,"G0000000000000002");
    uint8_t *next=calloc(1,4096);assert(next);header(next,1);
    nl_put64(next+32,UINT64_C(0x4949494949494949));nl_put64(next+40,2);
    const char *const names[]={"ACCOUNT","OWNER","ALIASES","FOLDERS","POLICY","PROJ"};
    const char *const magics[]={"CALI","CAFR","CPOL","CPRJ"};
    for(unsigned i=0;i<6;i++) {
        uint8_t data[512];size_t n=i<2?16:512;
        if(i>=2){table(data,magics[i-2]);nl_put64(data+32,UINT64_C(0x4949494949494949));nl_put64(data+40,2);reseal(data,512);}
        else{memset(data,0,512);strcpy((char *)data,i?"OWNER fixture":"ACCOUNT fixture");}
        put(gen.first,names[i],data,n);uint8_t *d=next+64+i*104;
        snprintf((char *)d,64,"/System/Update/NLAY/G0000000000000002/%s",names[i]);sha256(data,n,d+64);nl_put64(d+96,n);
    }
    OK(nl_seal(NL_STORAGE_BUNDLE,next,4096));sha256(next,4096,second_bundle_sha256);put(gen.first,"BUNDLE",next,4096);
    save_wire("bridge-bundle",next,4096);free(next);
    OK(fat_commit(&volume));bind();
    uint8_t s[512],c[512];memcpy(s,selector,512);memcpy(c,checkpoint,512);
    fs_wr32(s+72,NL_OLD);fs_wr32(s+76,0);fs_wr32(c+72,NL_OLD);fs_wr32(c+76,0);
    OK(nl_seal(NL_SELECTOR,s,512));OK(nl_seal(NL_CHECKPOINT,c,512));
    for(unsigned i=0;i<4;i++){OK(io.write(io.ctx,(enum nl_file)i,0,i<2?s:c,512));}
    OK(io.barrier(io.ctx));baseline=volume;media.undo_count=0;reset();
}
static void bridge_state_matrix(void)
{
    bridge_baseline();unsigned layout;
    OK(migration_run(NL_MIGRATE));unsigned events=media.events;
    OK(nl_admission(&journal,&layout));assert(layout==1 && nl_get64(journal.selector+40)==2 && nl_get64(journal.selector+88)==1);
    for(unsigned cut=1;cut<=events;cut++) {
        reset();media.reorder=true;media.cut_at=cut;assert(migration_run(NL_MIGRATE)<0);
        discard();media.cut_at=0;bind();OK(migration_run(NL_MIGRATE));
        OK(nl_admission(&journal,&layout));assert(layout==1 && nl_get64(journal.selector+40)==2);ownership();populated_contents();
    }
    reset();OK(migration_run(NL_MIGRATE));OK(migration_run(NL_CONFIRM));
    assert(fs_rd32(journal.selector+72)==NL_CONFIRMED_NEW);
    OK(migration_run(NL_FINALIZE));OK(nl_admission(&journal,&layout));assert(layout==1 && !nl_get64(journal.selector+88));
    assert(migration_run(NL_ROLLBACK)==-EPERM);
    reset();assert(nl_migration_step(&journal,&migration_ops,NL_MIGRATE)==1);
    assert(nl_migration_step(&journal,&migration_ops,NL_MIGRATE)==1);
    assert(fs_rd32(journal.checkpoint+72)==NL_PREPARED && !fs_rd32(journal.checkpoint+100));
    OK(migration_run(NL_ROLLBACK));OK(nl_admission(&journal,&layout));assert(!layout);ownership();
    assert(migration_run(NL_MIGRATE)==-EPERM);OK(migration_run(NL_FINALIZE));
    reset();OK(migration_run(NL_MIGRATE));
    volume.layout_recovery=false;volume.readonly=false;volume.readonly_reason=0;
    struct fat_entry data;OK(fat_lookup(&volume,original_first,"User bytes.bin",&data));size_t done;
    OK(fat_write(&volume,&data,0,"edited trial data",17,&done));assert(done==17);
    put(original_first,"New after trial.txt","new trial file",14);OK(fat_commit(&volume));bind();
    expected_data="edited trial data";expect_extra=true;OK(migration_run(NL_ROLLBACK));
    OK(nl_admission(&journal,&layout));assert(!layout && nl_get64(journal.selector+40)==2);ownership();populated_contents();
    save_wire("bridge-selector",journal.selector,512);
    expected_data="current user data";expect_extra=false;
    printf("H02 bridge %s: OLD -> confirmed legacy bridge -> PREPARED -> generation 2 trial, all %u publication/device cuts; native confirm/finalize and live rollback PASS\n",target_name,events);
}
static void populated_contents(void)
{
    static const char *const paths[]={"Documents/Desktop/Personal note.txt","Documents/Saves/game.sav",
        "Start Menu/Programs/Fixture game.lnk","Start Menu/Programs/External game.lnk",
        "Application Data/Telegram/settings.bin","Settings/preferences.cfg","Settings/DOS/export.sav"};
    static const char *const values[]={"personal desktop","latest game save",
        "C:\\Games\\Fixture\\GAME.EXE\nC:\\Games\\Fixture\n",
        "E:\\Games\\External\\GAME.EXE\nE:\\Games\\External\n","opaque telegram","theme=classic\n","dos export data"};
    for(unsigned i=0;i<sizeof(paths)/sizeof(*paths);i++) {
        char path[160]; strcpy(path,paths[i]); char *part=path; uint32_t parent=original_first;
        struct fat_entry entry;
        for(;;) {
            char *end=strchr(part,'/'); if(end) *end=0;
            OK(fat_lookup(&volume,parent,part,&entry));
            if(!end) break;
            assert(entry.attr&FAT_ATTR_DIR); parent=entry.first; part=end+1;
        }
        char data[128]={0}; size_t done=0; OK(fat_read(&volume,&entry,0,data,sizeof(data),&done));
        assert(done==strlen(values[i]) && !memcmp(data,values[i],done));
    }
}
static void coordinator_matrix(void)
{
    measured_plan_inputs();
    reset(); media.reorder=true; OK(migration_run(NL_MIGRATE)); unsigned events=media.events,layout;
    unsigned forward_events=events;
    OK(nl_admission(&journal,&layout)); assert(layout==1); ownership();
    unsigned writes=media.writes; OK(migration_run(NL_MIGRATE)); assert(media.writes==writes);
    if(populated_profile) populated_contents();
    for(unsigned cut=1;cut<=events;cut++) {
        reset(); media.reorder=true; media.cut_at=cut; assert(migration_run(NL_MIGRATE)<0);
        discard(); media.cut_at=0; bind(); OK(migration_run(NL_MIGRATE));
        OK(nl_admission(&journal,&layout)); assert(layout==1); ownership();
        if(populated_profile) populated_contents();
    }
    /* Current trial data is prepared once before measuring every inverse
     * event, then independently recreated before each cut. */
    uint8_t *inverse=malloc(NL_INTENT_BYTES); assert(inverse);
    expected_data="edited trial data"; expect_extra=true;
    prepare_inverse(inverse); media.reorder=true; OK(migration_run(NL_ROLLBACK)); events=media.events;
    OK(nl_admission(&journal,&layout)); assert(!layout); ownership();
    for(unsigned cut=1;cut<=events;cut++) {
        prepare_inverse(inverse); media.reorder=true; media.cut_at=cut; assert(migration_run(NL_ROLLBACK)<0);
        discard(); media.cut_at=0; bind(); OK(migration_run(NL_ROLLBACK));
        OK(nl_admission(&journal,&layout)); assert(!layout); ownership();
        if(populated_profile) populated_contents();
    }
    prepare_inverse(inverse);
    volume.layout_recovery=false; volume.readonly=false; volume.readonly_reason=0;
    struct fat_entry conflict=mkdir_at(old_parent.first,source_name);
    put(conflict.first,"Keep conflict.txt","keep both trees",15); OK(fat_commit(&volume)); bind();
    writes=media.writes;
    assert(migration_run(NL_ROLLBACK)==-FS_EEXIST && media.writes==writes);
    assert(nl_admission(&journal,&layout)==-FS_EAGAIN);
    struct fat_entry live; OK(fat_lookup(&volume,old_parent.first,source_name,&live)); assert(live.first==conflict.first);
    OK(fat_lookup(&volume,target.first,target_name,&live)); assert(live.first==original_first && conflict.first!=original_first);
    OK(fat_lookup(&volume,conflict.first,"Keep conflict.txt",&live)); assert(live.size==15);
    struct scan_result scan=independent_scan(media.fd,0); assert(!scan.crosslinks && !scan.corrupt && !scan.divergent && !scan.lost);
    /* Finalization is a separate clean fixture; never erase or overwrite a
     * conflicting tree to make the recovery case appear to succeed. */
    prepare_inverse(inverse); OK(migration_run(NL_ROLLBACK));
    writes=media.writes; OK(migration_run(NL_ROLLBACK)); assert(media.writes==writes);
    OK(migration_run(NL_FINALIZE)); assert(finalizations);
    unsigned finalized=finalizations; OK(migration_run(NL_FINALIZE)); assert(finalizations==finalized+1);
    assert(migration_run(NL_ROLLBACK)==-EPERM);
    free(inverse); expected_data="current user data"; expect_extra=false;
    reset(); migration_denied=true; writes=media.writes;
    assert(migration_run(NL_MIGRATE)==-FS_EACCES && media.writes==writes); migration_denied=false;
    migration_race=true; authorization_calls=0;
    assert(migration_run(NL_MIGRATE)==-ESTALE && media.writes==writes); migration_race=false;
    printf("H02 coordinator %s: all %u forward / %u inverse events; selector, live data/new files, real conflict, auth, idempotency and explicit finalization PASS\n",target_name,forward_events,events);
    bridge_state_matrix();
}
