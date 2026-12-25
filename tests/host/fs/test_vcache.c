/* fx-vcache: production FAT/VFS/cache phase cuts and restart-applied policy.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main vcache_old_fs_main
#include "test_fs.c"
#undef main
#include "scandisk.h"
#include <ciuki/system_settings.h>
static uint32_t vcache_clock=100;
uint32_t fs_host_clock_ms(void) { return vcache_clock; }
static struct system_perf policy;
const struct system_perf *system_performance(void) { return &policy; }
static unsigned foreground;
void cache_barrier_observer(uint32_t ms,uint64_t bytes,int error) {
    (void)ms; (void)bytes; (void)error; foreground++;
}
static int make_file(const char *name) {
    int h=vfs_open(&table,name,VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0);
    if (h<0) fprintf(stderr,"VCACHE open %s error=%d type=%u readonly=%u\n",name,h,vol.type,vol.readonly);
    CHECK(h>=0); return h;
}
static void seed_file(const char *name,unsigned byte) {
    int h=make_file(name); size_t n; memset(big,byte,8192);
    OK(vfs_write(&table,h,big,8192,&n)); CHECK(n==8192);
    OK(vfs_commit(&table,h)); OK(vfs_close(&table,h));
}
static bool phase_cuts_faults;
static void mounted_faults(struct fake *, bool);
static void setup(struct fake *f) {
    if (phase_cuts_faults) mounted_faults(f,true); else mounted(f,true);
    cache.writer_online=true;
    OK(vfs_mkdir(&table,"C:/VCOLD",0)); OK(vfs_mkdir(&table,"C:/VCNEW",0));
    seed_file("C:/VCOLD/old.bin",0x31); seed_file("C:/VCOLD/drop.bin",0x42);
    OK(vfs_flush_drive(&table,2));
    struct fat_entry dir,old;
    OK(vfs_stat(&table,"C:/VCNEW",&dir)); OK(vfs_stat(&table,"C:/VCOLD/old.bin",&old));
    uint64_t sector=vol.data_sector+(uint64_t)(dir.first-2)*vol.spc;
    uint8_t raw[512]; OK(cache_read(&cache,vol.dev,sector,raw)); CHECK(!raw[64]);
    for (unsigned i=3;i<16;i++) {
        uint8_t *entry=raw+32*i; memset(entry,0,32);
        char name[12]; snprintf(name,sizeof(name),"GHOST%03uBIN",i); memcpy(entry,name,11);
        entry[11]=FAT_ATTR_ARCHIVE; fs_wr16(entry+26,(uint16_t)old.first);
        if (vol.type==32) fs_wr16(entry+20,(uint16_t)(old.first>>16));
        fs_wr32(entry+28,old.size);
    }
    OK(cache_write(&cache,vol.dev,sector,raw)); OK(cache_barrier(&cache,vol.dev));
}
static void rename_fenced(const char *from,const char *to) {
    struct fat_entry log;
    int status=fat_lookup(&vol,vol.root,"CIUKIDF.LOG",&log);
    CHECK(!status || status==-FS_ENOENT);
    unsigned before=foreground;
    OK(vfs_rename(&table,from,to));
    /* Distinct directory sectors need redo durability even with lazy
     * writes: log payload -> commit header -> namespace -> cleared header.
     * Allocation of the fixed-size log can add bounded preparation work. */
    CHECK(foreground>before && foreground-before<=(status==-FS_ENOENT ? 128u : 32u));
}
static void mutate(void) {
    size_t n;
    rename_fenced("C:/VCOLD/old.bin","C:/VCNEW/moved long file.bin");
    rename_fenced("C:/VCNEW/moved long file.bin","C:/VCOLD/returned.bin");
    unsigned before=foreground;
    OK(vfs_mkdir(&table,"C:/VCNEW/NEST",0));
    int child=make_file("C:/VCNEW/NEST/child.bin");
    OK(vfs_write(&table,child,"child",5,&n)); CHECK(n==5); OK(vfs_close(&table,child));
    CHECK(foreground==before);
    rename_fenced("C:/VCNEW/NEST","C:/VCOLD/MOVEDDIR");
    /* Keep ordinary mutations after the final rename checkpoint: deletion
     * retirement still holds its freed chain until the lazy writer runs. */
    before=foreground;
    struct fat_entry old; OK(vfs_stat(&table,"C:/VCOLD/drop.bin",&old));
    OK(vfs_delete(&table,"C:/VCOLD/drop.bin"));
    vol.next_free=old.first; /* force the allocator to encounter the held free */
    int h=make_file("C:/VCOLD/new.bin"); memset(big,0x53,8192);
    OK(vfs_write(&table,h,big,8192,&n)); CHECK(n==8192);
    if (vol.type==12) {
        bool split=false;
        for (uint32_t c=2;c<vol.clusters+2;c++) if ((c+c/2)%512==511) {
            uint32_t value; OK(fat_get_cluster(&vol,c,&value));
            if (!value) { vol.next_free=c; split=true; break; }
        }
        CHECK(split); /* COW allocation spans sectors; preserve adjacent nibbles. */
    }
    OK(vfs_truncate(&table,h,601));
    OK(vfs_attrib(&table,"C:/VCOLD/new.bin",FAT_ATTR_ARCHIVE));
    OK(vfs_close(&table,h));
    /* Directory-only changes, same sectors, retired owner/slot reuse and
     * chain allocation/free in the same FAT sectors are all buffered. */
    OK(vfs_mkdir(&table,"C:/VCNEW/EMPTY",0)); OK(vfs_rmdir(&table,"C:/VCNEW/EMPTY"));
    CHECK(foreground==before && cache.phase_bytes && cache.dirty_bytes);
    CHECK(cache.phase_bytes+cache.dirty_bytes<=2*cache.dirty_budget);
    struct fat_entry e; OK(vfs_stat(&table,"C:/VCOLD/new.bin",&e)); CHECK(e.size==601 && e.first!=old.first);
    CHECK(cache_pending_frees(&cache,vol.dev,vol.start+vol.reserved,vol.clusters,vol.type)>0);
}
static void verify_new(void) {
    struct fat_entry e; size_t n;
    OK(vfs_stat(&table,"C:/VCOLD/new.bin",&e)); CHECK(e.size==601);
    OK(fat_read(&vol,&e,0,readback,sizeof(readback),&n)); CHECK(n==601);
    for (unsigned i=0;i<n;i++) CHECK(readback[i]==0x53);
    OK(vfs_stat(&table,"C:/VCOLD/returned.bin",&e)); CHECK(e.size==8192);
    OK(fat_read(&vol,&e,0,readback,sizeof(readback),&n)); CHECK(n==8192);
    for (unsigned i=0;i<n;i++) CHECK(readback[i]==0x31);
    CHECK(vfs_stat(&table,"C:/VCOLD/drop.bin",&e)==-FS_ENOENT);
    OK(vfs_stat(&table,"C:/VCOLD/MOVEDDIR/child.bin",&e));
    OK(fat_read(&vol,&e,0,readback,5,&n)); CHECK(n==5 && !memcmp(readback,"child",5));
}
/* A recent name may be absent after a cut. Every surviving owner must still
 * expose initialized bytes from its own file, never a reclaimed neighbour. */
static void verify_survivors(struct fake *f) {
    static const struct { const char *name; unsigned size, byte; } files[]={
        {"C:/VCOLD/old.bin",8192,0x31},
        {"C:/VCNEW/moved long file.bin",8192,0x31},
        {"C:/VCOLD/returned.bin",8192,0x31},
        {"C:/VCOLD/drop.bin",8192,0x42},
        {"C:/VCOLD/new.bin",601,0x53},
        {"C:/VCNEW/NEST/child.bin",5,0},
        {"C:/VCOLD/MOVEDDIR/child.bin",5,0},
    };
    mounted(f,false);
    for (unsigned i=0;i<sizeof(files)/sizeof(files[0]);i++) {
        struct fat_entry entry; int e=vfs_stat(&table,files[i].name,&entry);
        if (e==-FS_ENOENT) continue;
        OK(e); CHECK(entry.size==files[i].size);
        size_t n; OK(fat_read(&vol,&entry,0,readback,sizeof(readback),&n));
        CHECK(n==entry.size);
        if (!files[i].byte) CHECK(!memcmp(readback,"child",5));
        else for (unsigned j=0;j<n;j++) CHECK(readback[j]==files[i].byte);
    }
    unmounted();
}
static void phase_cuts(struct fake *f) {
    setup(f); mutate(); unsigned begin=f->events;
    vcache_clock+=2000; OK(cache_writeback_tick(&cache,vcache_clock));
    unsigned events=f->events-begin; CHECK(events && !cache.dirty_bytes && !cache.phase_bytes);
    struct cache_completion done; OK(cache_completion(&cache,vol.dev,&done)); CHECK(!done.incomplete);
    verify_new(); unmounted(); fake_reset(f);
    unsigned trials=0;
    for (unsigned mode=0;mode<4;mode++) for (unsigned cut=0;cut<=events;cut++) {
        f->reorder=mode!=0; f->cut_mode=mode ? mode-1 : 0;
        setup(f); mutate(); f->cut_at=cut ? f->events+cut : 0;
        if (cut) { vcache_clock+=2000; CHECK(cache_writeback_tick(&cache,vcache_clock)!=0); }
        /* cut=0 is ordinary success followed by power loss before dispatch. */
        f->cut=true; abandon(); fake_power_loss(f);
        for (unsigned copy=0;copy<2;copy++) {
            struct scan_result scan=independent_scan(f->fd,copy);
            if (scan.crosslinks || scan.corrupt) fprintf(stderr,"VCACHE cut FAT%u mode=%u cut=%u copy=%u cross=%u corrupt=%u\n",vol.type,mode,cut,copy,scan.crosslinks,scan.corrupt);
            CHECK(!scan.crosslinks && !scan.corrupt);
        }
        /* Prove repairability with the real ScanDisk, not just a dirty bit. */
        struct ciuki_scandisk repair={.flags=CIUKI_SCANDISK_FIX|CIUKI_SCANDISK_FREE_LOST};
        OK(scandisk_run(&f->dev,&repair));
        for (unsigned copy=0;copy<2;copy++) {
            struct scan_result scan=independent_scan(f->fd,copy);
            CHECK(!scan.crosslinks && !scan.corrupt && !scan.lost && !scan.divergent);
        }
        verify_survivors(f);
        fake_reset(f); trials++;
    }
    f->reorder=false;
    printf("PASS VCACHE FAT%u%s cuts=%u (every write/persist/flush, four device subsets): crosslinks=0, initialized owners/cold bytes, real ScanDisk repair\n",
           vol.type,phase_cuts_faults ? " (write-fault policy)" : "",trials);
}
static void commits_policy(struct fake *f) {
    for (unsigned disable=0;disable<2;disable++) for (unsigned removable=0;removable<2;removable++) for (unsigned opt=0;opt<2;opt++) {
        policy=system_perf_default(); policy.disable_write_behind=disable; policy.removable_write_behind=opt;
        mounted(f,true); vol.removable_trusted=removable; cache.writer_online=true;
        unsigned before=foreground; int h=make_file("C:/POLICY.BIN");
        size_t n; OK(vfs_write(&table,h,"policy",6,&n)); CHECK(n==6);
        bool lazy=!disable && (!removable || opt);
        CHECK(lazy ? foreground==before && cache.dirty_bytes : foreground>before && !cache.dirty_bytes);
        OK(vfs_commit(&table,h)); CHECK(!cache.dirty_bytes && !cache.phase_bytes);
        OK(vfs_close(&table,h));
        fake_power_loss(f); cache_invalidate(&cache,&f->dev,false);
        struct fat_entry e; OK(vfs_stat(&table,"C:/POLICY.BIN",&e)); CHECK(e.size==6);
        OK(fat_read(&vol,&e,0,readback,6,&n)); CHECK(n==6 && !memcmp(readback,"policy",6));
        unsigned reads=f->reads;
        OK(fat_read(&vol,&e,0,readback,6,&n)); CHECK(f->reads==reads);
        unmounted(); fake_reset(f);
    }
    policy=system_perf_default();
    puts("PASS VCACHE explicit commit: disk bytes/parent/length; global disable, removable default-off/opt-in and override preserve read caching");
}
static void delayed_close(struct fake *f) {
    mounted(f,true); cache.writer_online=true;
    int h=make_file("C:/DELAYED.BIN"); size_t n;
    OK(vfs_write(&table,h,"late",4,&n)); CHECK(n==4);
    f->fail_flush=true; vcache_clock+=2000;
    CHECK(cache_writeback_tick(&cache,vcache_clock)==-FS_EIO);
    CHECK(vfs_close(&table,h)==-FS_EIO && !table.handles[h]);
    struct cache_completion state; OK(cache_completion(&cache,vol.dev,&state));
    CHECK(state.error==-FS_EIO && state.incomplete);
    f->cut=true; abandon(); fake_power_loss(f); fake_reset(f);
    puts("PASS VCACHE delayed I/O error: close reports the known error; sticky debt survives handle retirement");
}
/* fx-dosclose round 2: write faults with the storage service's policy (the
 * cache records the hard error in FAT[1] and the volume stays writable, as
 * Windows 98: Resource Kit ch. 10, wrkc10_1.htm and wrkc10_6.htm "Hard
 * Sector Error"; KB152404). FAT12 has no hard-error bit. */
static unsigned round2_checks;
#define R2(x) do { CHECK(x); round2_checks++; } while (0)
static void mounted_faults(struct fake *f, bool wr) {
    OK(cache_init(&cache,0)); cache.write_faults=true;
    OK(fat_mount(&vol,&cache,&f->dev,0,f->dev.capacity,wr));
    vfs_init(&vfs); OK(vfs_attach(&vfs,2,&vol)); OK(vfs_table_init(&vfs,&table,2));
}
static uint32_t hard_bit(void) { return vol.type==32 ? 0x04000000u : vol.type==16 ? 0x4000u : 0; }
static uint32_t flags_copy(struct fake *f, unsigned copy) {
    uint8_t b[512]; OK(fake_raw_read(f,vol.reserved+(uint64_t)copy*vol.fat_sectors,b));
    return vol.type==32 ? fs_rd32(b+4) : fs_rd16(b+2);
}
static void flags_are(struct fake *f, bool clean, bool hard) {
    for (unsigned copy=0;copy<vol.fats;copy++) {
        uint32_t x=flags_copy(f,copy);
        R2(!!(x&(hard_bit()<<1))==clean && !(x&hard_bit())==hard);
    }
}
static uint64_t first_sector(const char *name) {
    struct fat_entry e; OK(vfs_stat(&table,name,&e)); return vol.data_sector+(uint64_t)(e.first-2)*vol.spc;
}
static unsigned drained_errors;
static uint64_t drained_publish(void *arg,const struct cache_quiesce *q) { (void)arg; drained_errors=q->errors; return 1; }
/* The next start sees the hard error (Win.com: ScanDisk with Surface Scan);
 * the writable session's repair sets the bit again, as ScanDisk does. */
static void next_start(struct fake *f) {
    mounted(f,false); R2(vol.ro_reasons&FAT_RO_IO_FLAG); abandon();
    struct ciuki_scandisk scan={.flags=CIUKI_SCANDISK_FIX|CIUKI_SCANDISK_THOROUGH|CIUKI_SCANDISK_FREE_LOST};
    OK(scandisk_run(&f->dev,&scan)); R2(scan.flags&CIUKI_SCANDISK_HARD_ERROR);
    for (unsigned copy=0;copy<2;copy++) { struct scan_result r=independent_scan(f->fd,copy); R2(!r.crosslinks && !r.corrupt); }
    mounted(f,true); R2(!vol.readonly && vol.dirty_recovered); unmounted();
    flags_are(f,true,false);
}
static void fault_transient(struct fake *f) {
    mounted_faults(f,true); cache.writer_online=true;
    int h=make_file("C:/TRANS.BIN"); size_t n; OK(vfs_write(&table,h,"transient",9,&n)); CHECK(n==9);
    flags_are(f,false,false);
    f->fail_write_call=f->writes+1;          /* the lazy writer's next sector write fails, once */
    vcache_clock+=2000; R2(cache_writeback_tick(&cache,vcache_clock)==-FS_EIO);
    struct cache_fault_state st; OK(cache_fault_state(&cache,vol.dev,&st));
    R2(st.faults==1 && !st.lost && st.marked && st.retrying && !cache_error(&cache,vol.dev) && !vol.readonly);
    flags_are(f,false,true);                 /* the mark is durable before any retry */
    OK(vfs_mkdir(&table,"C:/AFTER",0));      /* the volume keeps accepting changes */
    vcache_clock+=2000; OK(cache_writeback_tick(&cache,vcache_clock));
    R2(!cache.dirty_bytes && !cache.phase_bytes);
    OK(cache_fault_state(&cache,vol.dev,&st)); R2(st.faults==1 && !st.lost && !st.retrying);
    R2(!vfs_close(&table,h));                 /* the retry wrote it: nothing to report */
    struct cache_completion done; OK(cache_completion(&cache,vol.dev,&done)); R2(!done.incomplete && !done.fault);
    drained_errors=99; R2(cache_quiesce_check(&cache,drained_publish,0) && !drained_errors);
    struct fat_entry e; OK(vfs_stat(&table,"C:/TRANS.BIN",&e)); OK(fat_read(&vol,&e,0,readback,9,&n)); R2(n==9 && !memcmp(readback,"transient",9));
    unmounted();
    flags_are(f,true,true);                  /* clean shutdown keeps the hard error */
    next_start(f); fake_reset(f);
    printf("PASS fx-dosclose round 2 FAT%u transient write fault: FAT[1] hard error durable first, volume writable, retry writes it, no owner report, clean shutdown keeps the bit, next start ScanDisk thorough\n",vol.type);
}
static void fault_lost(struct fake *f) {
    mounted_faults(f,true); cache.writer_online=true; size_t n;
    seed_file("C:/KEEP.BIN",0x4b); seed_file("C:/RENAME.BIN",0x52); seed_file("C:/DELETE.BIN",0x44);
    int keep=vfs_open(&table,"C:/KEEP.BIN",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); CHECK(keep>=0);
    int h=make_file("C:/LOST.BIN"); memset(big,0x4c,4096); OK(vfs_write(&table,h,big,4096,&n)); CHECK(n==4096);
    int dup=vfs_dup(&table,h,&table,-1); CHECK(dup>=0);
    uint64_t lba=first_sector("C:/LOST.BIN"); uint8_t before[512],after[512]; OK(fake_raw_read(f,lba,before));
    f->fail_write=lba;                       /* a sector that never takes a write */
    unsigned marks=0, after_mark=0, flush_after_mark=0;
    for (unsigned i=0;i<CACHE_WRITE_ATTEMPTS+1;i++) {
        unsigned first=f->events;
        vcache_clock+=2000; int e=cache_writeback_tick(&cache,vcache_clock);
        if (i+1<CACHE_WRITE_ATTEMPTS) R2(e==-FS_EIO);
        /* Ordering: once the first fault happened, the mark's writes come
         * before any write the failed sector's frontier still owes. */
        if (!i) for (unsigned k=first;k<f->events;k++) {
            bool mark=f->trace[k].kind=='W' && (f->trace[k].lba==vol.reserved || f->trace[k].lba==vol.reserved+vol.fat_sectors);
            if (mark) marks++;
            else if (marks && f->trace[k].kind=='B') flush_after_mark++;
            else if (marks) after_mark++;
        }
    }
    struct cache_fault_state st; OK(cache_fault_state(&cache,vol.dev,&st));
    R2(st.lost==1 && st.faults==CACHE_WRITE_ATTEMPTS && st.marked && !st.retrying);
    R2(marks==vol.fats && flush_after_mark==1 && !after_mark);   /* the pass stops at the durable mark */
    R2(!cache.dirty_bytes && !cache.phase_bytes && !cache_error(&cache,vol.dev) && !vol.readonly);
    OK(fake_raw_read(f,lba,after)); R2(!memcmp(before,after,512));   /* lost: the disk kept its old bytes */
    flags_are(f,false,true);
    /* The volume stays writable for everything else. */
    OK(vfs_rename(&table,"C:/RENAME.BIN","C:/RENAMED.BIN")); OK(vfs_delete(&table,"C:/DELETE.BIN"));
    int fresh=make_file("C:/FRESH.BIN"); OK(vfs_write(&table,fresh,"fresh",5,&n)); R2(!vfs_commit(&table,fresh)); R2(!vfs_close(&table,fresh));
    R2(!vfs_close(&table,keep));             /* unrelated close: no report */
    R2(vfs_close(&table,h)==-FS_EIO && !table.handles[h]);   /* the owner learns it once */
    R2(!vfs_close(&table,dup));
    OK(vfs_rename(&table,"C:/LOST.BIN","C:/LOST2.BIN")); OK(vfs_delete(&table,"C:/LOST2.BIN"));   /* not "in use" */
    OK(vfs_flush_drive(&table,2));
    drained_errors=0; R2(cache_quiesce_check(&cache,drained_publish,0) && drained_errors==1);   /* never hidden */
    struct cache_completion done; OK(cache_completion(&cache,vol.dev,&done)); R2(done.fault==-FS_EIO && !done.error);
    struct fat_entry e; R2(vfs_stat(&table,"C:/RENAMED.BIN",&e)==0 && vfs_stat(&table,"C:/DELETE.BIN",&e)==-FS_ENOENT);
    unmounted(); flags_are(f,true,true);
    next_start(f); fake_reset(f);
    printf("PASS fx-dosclose round 2 FAT%u persistent write fault: %u attempts, mark before the frontier goes on, sector lost (old bytes), volume writable (create/commit/rename/delete), owner told once, unrelated close clean, drained errors=1, next start ScanDisk thorough\n",vol.type,CACHE_WRITE_ATTEMPTS);
}
/* An explicit commit decides at once: its retries abandon the sector, the
 * committer gets the error and its close does not repeat it. */
static void fault_commit(struct fake *f) {
    mounted_faults(f,true); cache.writer_online=true; size_t n;
    int h=make_file("C:/COMMIT.BIN"); memset(big,0x43,4096); OK(vfs_write(&table,h,big,4096,&n)); CHECK(n==4096);
    f->fail_write=first_sector("C:/COMMIT.BIN");
    R2(vfs_commit(&table,h)==-FS_EIO && !vol.readonly && !cache_error(&cache,vol.dev));
    struct cache_fault_state st; OK(cache_fault_state(&cache,vol.dev,&st)); R2(st.lost==1 && st.faults==CACHE_WRITE_ATTEMPTS);
    flags_are(f,false,true);
    R2(!vfs_commit(&table,h) && !vfs_close(&table,h));
    unmounted(); flags_are(f,true,true); fake_reset(f);
    printf("PASS fx-dosclose round 2 FAT%u explicit commit: retries at once, error to the committer, volume writable, close silent\n",vol.type);
}
/* No record possible: FAT12 (no hard-error bit), or the mark itself fails
 * (a flush that never succeeds): the sticky error and revocation remain. */
static void fault_unrecorded(struct fake *f) {
    mounted_faults(f,true); cache.writer_online=true;
    int h=make_file("C:/NOREC.BIN"); size_t n; OK(vfs_write(&table,h,"x",1,&n));
    if (vol.type==12) f->fail_write_call=f->writes+1; else f->fail_flush=true;
    vcache_clock+=2000; R2(cache_writeback_tick(&cache,vcache_clock)==-FS_EIO);
    R2(cache_error(&cache,vol.dev)==-FS_EIO);
    R2(vfs_close(&table,h)==-FS_EIO);
    R2(fs_error_device(vfs_mkdir(&table,"C:/NOPE",0)) && vol.readonly && (vol.ro_reasons&FAT_RO_WRITE_ERROR));
    f->cut=true; abandon(); fake_power_loss(f); fake_reset(f);
    printf("PASS fx-dosclose round 2 FAT%u %s: sticky error and read-only revocation kept\n",vol.type,
           vol.type==12 ? "no hard-error bit (FAT12)" : "mark not durable (flush fails)");
}
/* A power cut at each write/flush of the mark after a fault, every device
 * subset: never a crosslink, always repairable by the real ScanDisk. */
static void fault_mark_cuts(struct fake *f) {
    if (vol.type==12) return;
    unsigned trials=0;
    for (unsigned mode=0;mode<4;mode++) for (unsigned cut=1;cut<=4;cut++) {
        f->reorder=mode!=0; f->cut_mode=mode ? mode-1 : 0;
        mounted_faults(f,true); cache.writer_online=true; size_t n;
        int h=make_file("C:/CUT.BIN"); memset(big,0x55,4096); OK(vfs_write(&table,h,big,4096,&n)); CHECK(n==4096);
        f->fail_write=first_sector("C:/CUT.BIN");
        f->cut_at=f->events+cut;
        vcache_clock+=2000; (void)cache_writeback_tick(&cache,vcache_clock);
        f->cut=true; abandon(); fake_power_loss(f);
        for (unsigned copy=0;copy<2;copy++) { struct scan_result r=independent_scan(f->fd,copy); R2(!r.crosslinks && !r.corrupt); }
        struct ciuki_scandisk repair={.flags=CIUKI_SCANDISK_FIX|CIUKI_SCANDISK_FREE_LOST};
        OK(scandisk_run(&f->dev,&repair));
        for (unsigned copy=0;copy<2;copy++) { struct scan_result r=independent_scan(f->fd,copy); R2(!r.crosslinks && !r.corrupt && !r.lost && !r.divergent); }
        fake_reset(f); trials++;
    }
    f->reorder=false;
    printf("PASS fx-dosclose round 2 FAT%u cuts during the hard-error mark=%u: crosslinks=0, real ScanDisk repair\n",vol.type,trials);
}
/* fx-dosclose round 3 (docs/design/fat-metadata-write-behind.md "Round 3:
 * retry policy and lost metadata"): a given-up metadata sector stays
 * resident until unmount, so no later read sees the older disk copy; file
 * data keeps MS-DOS's lost-buffer rule; the residency has a memory bound. */
static unsigned round3_checks;
#define R3(x) do { CHECK(x); round3_checks++; } while (0)
/* Every slot of the cache is reused at least twice by reads of other
 * sectors (the victim scan, the read-run reservation and the trim all
 * look for clean slots). */
static void cache_pressure(struct block_cache *c, struct blkdev *d, uint64_t keep_lo, uint64_t keep_hi) {
    uint8_t b[512]; uint64_t lba=keep_hi;
    for (uint32_t i=0;i<3u*c->blocks;i++) {
        if (++lba>=d->capacity) lba=1;
        if (lba>=keep_lo && lba<keep_hi) lba=keep_hi;
        if (lba>=d->capacity) lba=1;
        OK(cache_read(c,d,lba,b));
    }
}
static void fault_metadata_resident(struct fake *f) {
    OK(cache_init(&cache,1024u*1024u)); cache.write_faults=true;
    OK(fat_mount(&vol,&cache,&f->dev,0,f->dev.capacity,true));
    vfs_init(&vfs); OK(vfs_attach(&vfs,2,&vol)); OK(vfs_table_init(&vfs,&table,2));
    cache.writer_online=true; size_t n;
    OK(vfs_mkdir(&table,"C:/RDIR",0)); seed_file("C:/RDATA.BIN",0x61); OK(vfs_flush_drive(&table,2));
    uint64_t dir=first_sector("C:/RDIR"), data=first_sector("C:/RDATA.BIN");
    uint8_t disk_dir[512],disk_data[512],img[512];
    OK(fake_raw_read(f,dir,disk_dir)); OK(fake_raw_read(f,data,disk_data));
    /* The directory sector that receives the new entry never takes a write. */
    f->fail_write=dir;
    int h=make_file("C:/RDIR/NEWENTRY.BIN"); OK(vfs_close(&table,h));
    /* Each ordered phase of the sector (its name, then its directory
     * record) is a write of its own: each is given up after its attempts. */
    struct cache_fault_state st; unsigned ticks=0;
    do { vcache_clock+=2000; (void)cache_writeback_tick(&cache,vcache_clock); OK(cache_fault_state(&cache,vol.dev,&st)); }
    while ((st.retrying || cache.dirty_bytes || cache.phase_bytes) && ++ticks<8*CACHE_WRITE_ATTEMPTS);
    R3(st.lost>=1 && st.faults==st.lost*CACHE_WRITE_ATTEMPTS && st.resident==1 && cache.lost_resident==1 && !st.overflow && st.recoverable);
    unsigned lost=st.lost;
    R3(!cache.dirty_bytes && !cache.phase_bytes && !cache_error(&cache,vol.dev) && !vol.readonly);
    OK(fake_raw_read(f,dir,img)); R3(!memcmp(img,disk_dir,512));          /* the disk kept the old directory */
    /* File data given up meanwhile follows MS-DOS (old bytes on a re-read). */
    f->fail_write=data;
    int d=vfs_open(&table,"C:/RDATA.BIN",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); CHECK(d>=0);
    memset(big,0x62,512); OK(vfs_write(&table,d,big,512,&n)); CHECK(n==512);
    for (unsigned i=0;i<CACHE_WRITE_ATTEMPTS+1;i++) { vcache_clock+=2000; (void)cache_writeback_tick(&cache,vcache_clock); }
    OK(cache_fault_state(&cache,vol.dev,&st)); R3(st.lost==lost+1 && st.resident==1);   /* data is not kept */
    R3(vfs_close(&table,d)==-FS_EIO);                                       /* its owner was told */
    f->fail_write=UINT64_MAX;
    cache_pressure(&cache,vol.dev,dir,dir+1);
    /* No stale re-read of the metadata: the session keeps the entry. */
    OK(cache_read(&cache,vol.dev,dir,img)); R3(memcmp(img,disk_dir,512) != 0);
    struct fat_entry e; R3(vfs_stat(&table,"C:/RDIR/NEWENTRY.BIN",&e)==0);
    OK(cache_read(&cache,vol.dev,data,img)); R3(!memcmp(img,disk_data,512));  /* data: the disk's bytes */
    OK(cache_fault_state(&cache,vol.dev,&st)); R3(st.resident==1 && cache.lost_resident==1);
    /* The volume stays writable; a later successful write of the sector puts
     * the newer image on disk and ends its residency. */
    OK(vfs_mkdir(&table,"C:/RDIR/SUB",0)); OK(vfs_flush_drive(&table,2));
    OK(cache_fault_state(&cache,vol.dev,&st)); R3(st.resident==0 && cache.lost_resident==0);
    OK(fake_raw_read(f,dir,img)); OK(cache_read(&cache,vol.dev,dir,big)); R3(!memcmp(img,big,512));
    uint32_t reads=3u*cache.blocks;
    vfs_table_destroy(&table); OK(vfs_detach(&vfs,2)); vfs_destroy(&vfs); cache_destroy(&cache);
    flags_are(f,true,true); next_start(f); fake_reset(f);
    printf("PASS fx-dosclose round 3 FAT%u lost metadata resident: directory sector kept over %u reads of other sectors (entry visible, disk old), file data re-read from disk, owner told, rewrite ends residency, next start ScanDisk thorough\n",vol.type,reads);
}
/* Release at unmount, and the bound: limit=min(CACHE_LOST_RESIDENT,
 * slots/8) given-up metadata sectors stay; one more makes the fault sticky
 * (the volume is revoked as before round 2), never a silent stale read; a
 * forced detach (media loss) releases them as well. */
static void bound_mount(struct fake *f) {
    OK(cache_init(&cache,256u*1024u)); cache.write_faults=true;
    OK(fat_mount(&vol,&cache,&f->dev,0,f->dev.capacity,true));
    vfs_init(&vfs); OK(vfs_attach(&vfs,2,&vol)); OK(vfs_table_init(&vfs,&table,2));
    cache.writer_online=true;
}
/* Raw metadata images in a free tail of the volume, written as the file
 * system writes metadata (cache_write_metadata); every one is given up. */
static uint32_t bound_fill(struct fake *f, uint64_t *base_out) {
    uint32_t limit=cache.blocks/8; if (limit>CACHE_LOST_RESIDENT) limit=CACHE_LOST_RESIDENT;
    R3(limit>=8);
    uint64_t base=f->dev.capacity-limit-4; uint8_t img[512];
    f->fail_write=base; f->fail_write_end=base+limit+1;
    for (uint32_t i=0;i<limit;i++) { memset(img,0xa0+(i&15),512); OK(cache_write_metadata(&cache,vol.dev,base+i,img,0)); }
    R3(cache_barrier(&cache,vol.dev)==-FS_EIO);                            /* the explicit request is told */
    struct cache_fault_state st; OK(cache_fault_state(&cache,vol.dev,&st));
    R3(st.resident==limit && cache.lost_resident==limit && st.recoverable && !st.overflow && !cache_error(&cache,vol.dev));
    *base_out=base; return limit;
}
static void lost_bound(struct fake *f) {
    uint64_t base; uint8_t disk[512],img[512];
    bound_mount(f);
    OK(fake_raw_read(f,f->dev.capacity-4-(cache.blocks/8<CACHE_LOST_RESIDENT ? cache.blocks/8 : CACHE_LOST_RESIDENT),disk));
    uint32_t limit=bound_fill(f,&base);
    f->fail_write=UINT64_MAX; f->fail_write_end=0;
    cache_pressure(&cache,vol.dev,base,base+limit);
    for (uint32_t i=0;i<limit;i++) { OK(cache_read(&cache,vol.dev,base+i,img)); R3(img[0]==0xa0+(i&15) && img[511]==img[0]); }
    /* A clean unmount withdraws the mark and releases every resident slot. */
    vfs_table_destroy(&table); R3(vfs_detach(&vfs,2)==0); R3(cache.lost_resident==0);
    vfs_destroy(&vfs); cache_destroy(&cache);
    OK(fake_raw_read(f,base,img)); R3(!memcmp(img,disk,512));              /* the disk kept the old bytes */
    fake_reset(f);
    /* Full bound, then one more lost metadata sector: no room, sticky. */
    bound_mount(f); limit=bound_fill(f,&base);
    f->fail_write=base+limit; f->fail_write_end=0;
    memset(img,0x5a,512); OK(cache_write_metadata(&cache,vol.dev,base+limit,img,0));
    R3(cache_barrier(&cache,vol.dev)==-FS_EIO);
    struct cache_fault_state st; OK(cache_fault_state(&cache,vol.dev,&st));
    R3(st.overflow && !st.recoverable && st.resident==limit && cache_error(&cache,vol.dev)==-FS_EIO);
    R3(fs_error_device(vfs_mkdir(&table,"C:/NOPE",0)) && vol.readonly);
    for (uint32_t i=0;i<limit;i++) { OK(cache_read(&cache,vol.dev,base+i,img)); R3(img[0]==0xa0+(i&15)); }
    /* A revoked volume cannot unmount cleanly; media loss/forced detach
     * (cache_invalidate) ends the residency. */
    f->fail_write=UINT64_MAX;
    cache_invalidate(&cache,vol.dev,false); R3(cache.lost_resident==0);
    f->cut=true; abandon(); fake_power_loss(f); fake_reset(f);
    printf("PASS fx-dosclose round 3 FAT%u residency bound: %u resident sectors survive pressure, unmount releases them, the %uth loss is sticky (read-only revocation), invalidation releases them\n",vol.type,limit,limit+1);
}
/* fx-dosclose4: the fx-dosclose QEMU case's sequence (run e530d946) on a
 * write-through removable volume, the default (removable write-behind off:
 * Windows 98 Resource Kit ch. 26, wrkc26_4.htm; fat.c lazy_allowed). A file
 * of 104 bytes is appended to as FreeCOM's TYPE CON >> FILE does
 * (cmd/type.c: the line, then "\r\n", then an empty write) while its only
 * data sector never takes a write. Each write's own durable publication
 * spends the sector's CACHE_WRITE_ATTEMPTS at once and gives it up (design
 * rule 5: explicit durability retries at once), so the two writes lose the
 * sector twice and no lazy writer pass ever sees an intermediate state. The
 * owner still learns the loss once at its close (rule 6; no silent loss). */
static unsigned dosclose4_checks;
#define R4(x) do { CHECK(x); dosclose4_checks++; } while (0)
/* The durability wait runs with the writer turn given up (fat.c
 * transaction_publish_images, f1-89 item 4). intrude: another writer takes
 * and drops drive C's turn there, after the publication absorbed the loss;
 * the observer runs at that point, without namespace or cache locks (fat.h).
 * The owner must still be charged with its loss at close. */
static unsigned turn_intrusions;
static void take_turn_meanwhile(void *ctx,uint64_t group,enum fat_publication_stage stage,char kind,int e) {
    (void)ctx; (void)group; (void)stage; (void)e;
    if (kind!='B' || vfs.turn_depth[2]) return;          /* only a suspended turn */
    vfs_lock(&vfs,0); uint32_t taken=0;
    if (!vfs_turn_take_locked(&vfs,1u<<2,&taken) && taken) { turn_intrusions++; vfs_turn_drop_locked(&vfs,taken); }
    vfs_unlock(&vfs);
}
static void fault_write_through(struct fake *f,bool intrude) {
    mounted_faults(f,true); vol.removable_trusted=true; cache.writer_online=true; size_t n;
    seed_file("C:/KEEP.TXT",0x4b);
    int keep=vfs_open(&table,"C:/KEEP.TXT",VFS_READ|VFS_WRITE,VFS_DENY_NONE,0); CHECK(keep>=0);
    int h=make_file("C:/F00000.TXT"); memset(big,'C',104); OK(vfs_write(&table,h,big,104,&n)); CHECK(n==104);
    OK(vfs_close(&table,h)); R4(!cache.dirty_bytes);                      /* write-through: nothing waits */
    uint64_t lba=first_sector("C:/F00000.TXT"); uint8_t before[512],after[512]; OK(fake_raw_read(f,lba,before));
    f->fail_write=lba;
    int t=vfs_open(&table,"C:/F00000.TXT",VFS_WRITE,VFS_DENY_NONE,0); CHECK(t>=0);
    uint64_t pos; OK(vfs_seek(&table,t,0,VFS_SEEK_END,&pos)); CHECK(pos==104);
    uint32_t clock=vcache_clock; struct cache_fault_state st;
    turn_intrusions=0; if (intrude) vol.publication_observer=take_turn_meanwhile;
    R4(!vfs_write(&table,t,"lost by the lazy writer",23,&n) && n==23);
    OK(cache_fault_state(&cache,vol.dev,&st));
    R4(st.faults==CACHE_WRITE_ATTEMPTS && st.lost==1 && st.marked && !st.retrying && !cache.dirty_bytes);
    flags_are(f,false,true);                                              /* the mark is durable */
    R4(!vfs_write(&table,t,"\r\n",2,&n) && n==2);
    OK(cache_fault_state(&cache,vol.dev,&st));
    R4(st.faults==2*CACHE_WRITE_ATTEMPTS && st.lost==2 && !st.retrying && !cache.dirty_bytes);
    R4(!vfs_write(&table,t,"",0,&n) && !n);
    vol.publication_observer=0; R4(!intrude || turn_intrusions>=2);       /* one per lost write at least */
    R4(vcache_clock==clock);                                              /* no deadline passed */
    unsigned writes=f->writes;
    vcache_clock+=2000; OK(cache_writeback_tick(&cache,vcache_clock));
    OK(cache_fault_state(&cache,vol.dev,&st)); R4(st.faults==2*CACHE_WRITE_ATTEMPTS && st.lost==2 && f->writes==writes);
    OK(fake_raw_read(f,lba,after)); R4(!memcmp(before,after,512));        /* lost: the old bytes stay */
    int closed=vfs_close(&table,t);
    if (closed!=-FS_EIO) fprintf(stderr,"fx-dosclose4 FAT%u%s: the owner's close returned %d after two lost write-through writes (silent loss)\n",
                                 vol.type,intrude ? " (turn taken during the durability wait)" : "",closed);
    R4(closed==-FS_EIO && !table.handles[t]);                            /* the owner learns it once */
    R4(!vfs_close(&table,keep));                                          /* unrelated close: no report */
    /* The stick stays writable (the case's mutate step): delete, rename, new file. */
    seed_file("C:/F00001.TXT",0x31);
    OK(vfs_delete(&table,"C:/F00000.TXT")); OK(vfs_rename(&table,"C:/F00001.TXT","C:/KEPT.TXT"));
    int fresh=make_file("C:/AFTER.TXT"); OK(vfs_write(&table,fresh,"written after the fault\r\n",25,&n));
    R4(!vfs_close(&table,fresh) && !vol.readonly && !cache_error(&cache,vol.dev));
    OK(cache_fault_state(&cache,vol.dev,&st)); R4(st.lost==2);
    unmounted(); flags_are(f,true,true);
    next_start(f); fake_reset(f);
    if (intrude) printf("PASS fx-dosclose4 FAT%u write-through removable write fault, another writer takes the turn during each durability wait (%u times): owner still told once at close, unrelated close clean\n",
                        vol.type,turn_intrusions);
    else printf("PASS fx-dosclose4 FAT%u write-through removable write fault: each FreeCOM write spends %u attempts at once (faults=%u lost=2, no writer pass in between), FAT[1] hard error durable, owner told once at close, unrelated close clean, stick writable\n",
                vol.type,CACHE_WRITE_ATTEMPTS,2*CACHE_WRITE_ATTEMPTS);
}
/* Review rv-dosclose4 F1: a change whose transaction took and gave up the
 * turn itself (vfs_fat_transaction_locked without an outer turn, as native
 * ftruncate and Win32 SetEndOfFile/SetFileTime do) reaches
 * vfs_description_changed_locked without the turn. lazy_state's VFS_IO drops
 * the namespace lock there; window: another writer takes and drops drive C's
 * turn inside it (turn_hold resyncs fault_seen). The absorbed loss must
 * still be charged to this change and reported once at its close. */
extern void (*vfs_host_completion_window)(struct vfs *);
static unsigned window_takes;
static void take_turn_in_window(struct vfs *v) {
    (void)v; vfs_host_completion_window=0;
    vfs_lock(&vfs,0); uint32_t taken=0;
    if (!vfs_turn_take_locked(&vfs,1u<<2,&taken) && taken) { window_takes++; vfs_turn_drop_locked(&vfs,taken); }
    vfs_unlock(&vfs);
}
static void fault_write_through_turnless(struct fake *f,bool window) {
    mounted_faults(f,true); vol.removable_trusted=true; cache.writer_online=true; size_t n;
    int h=make_file("C:/F00000.TXT"); memset(big,'C',104); OK(vfs_write(&table,h,big,104,&n)); OK(vfs_close(&table,h));
    f->fail_write=first_sector("C:/F00000.TXT");
    int t=vfs_open(&table,"C:/F00000.TXT",VFS_WRITE,VFS_DENY_NONE,0); CHECK(t>=0);
    struct vfs_description *d=table.handles[t];
    vfs_lock(&vfs,1u<<2); size_t written=0;
    R4(!vfs_fat_transaction_locked(&vfs,&vol,(struct fat_transaction_args){.op=FAT_TX_WRITE,.entry=&d->node->entry,
        .cursor=&d->cursor,.position=104,.data=(const uint8_t *)"lost by the lazy writer",.size=23,.done=&written}) && written==23);
    struct cache_fault_state st; OK(cache_fault_state(&cache,vol.dev,&st));
    R4(st.lost==1 && !vfs.turn_depth[2] && vol.fault_absorbed!=vol.fault_seen);   /* absorbed, turn given up */
    window_takes=0; if (window) vfs_host_completion_window=take_turn_in_window;
    vfs_description_changed_locked(&vfs,d,&vol);
    vfs_host_completion_window=0; R4(!window || window_takes==1);
    vfs_unlock(&vfs);
    int closed=vfs_close(&table,t);
    if (closed!=-FS_EIO) fprintf(stderr,"fx-dosclose4 FAT%u turn-less change%s: the owner's close returned %d after a lost write-through write (silent loss)\n",
                                 vol.type,window ? " (turn taken inside lazy_state's VFS_IO)" : "",closed);
    R4(closed==-FS_EIO && !table.handles[t]);
    f->fail_write=UINT64_MAX;
    unmounted(); next_start(f); fake_reset(f);
    printf("PASS fx-dosclose4 FAT%u turn-less change on a write-through removable volume%s: owner told once at close\n",
           vol.type,window ? ", another writer takes the turn inside lazy_state's VFS_IO" : "");
}
static void role_age(struct fake *f) {
    const unsigned age[]={1000,500,2000};
    for (unsigned role=0;role<3;role++) {
        policy=system_perf_default(); policy.role=role;
        mounted(f,true); cache.writer_online=true; unsigned before=f->flush_calls;
        int h=make_file("C:/AGE.BIN"); OK(vfs_close(&table,h));
        CHECK(f->flush_calls==before); vcache_clock+=age[role]-1;
        OK(cache_writeback_tick(&cache,vcache_clock)); CHECK(f->flush_calls==before);
        /* Metadata-only hot updates do not reset the oldest accepted age. */
        OK(vfs_attrib(&table,"C:/AGE.BIN",FAT_ATTR_ARCHIVE)); vcache_clock++;
        OK(cache_writeback_tick(&cache,vcache_clock));
        CHECK(f->flush_calls>before && !cache.dirty_bytes && !cache.phase_bytes);
        struct cache_completion state; OK(cache_completion(&cache,&f->dev,&state)); CHECK(!state.incomplete);
        unmounted(); fake_reset(f);
    }
    policy=system_perf_default(); puts("PASS VCACHE metadata-only role deadlines 1000/500/2000 ms, hot redirty, final flush in the same drain");
}
int main(int argc,char **argv) {
    CHECK(argc==4); policy=system_perf_default();
    for (int i=1;i<argc;i++) {
        struct fake *f=calloc(1,sizeof(*f)); CHECK(f); OK(fake_open(f,argv[i])); f->undo_enabled=true;
        role_age(f); commits_policy(f); phase_cuts(f); delayed_close(f);
        /* fx-dosclose round 2: the same cuts with the storage policy on. */
        phase_cuts_faults=true; phase_cuts(f); phase_cuts_faults=false;
        if (vol.type!=12) { fault_transient(f); fault_lost(f); fault_commit(f); fault_mark_cuts(f); }
        fault_unrecorded(f);
        if (vol.type!=12) { fault_metadata_resident(f); lost_bound(f); fault_write_through(f,false); fault_write_through(f,true);
                             fault_write_through_turnless(f,false); fault_write_through_turnless(f,true); }
        fake_close(f); free(f);
    }
    printf("PASS fx-dosclose round 2 checks=%u\n",round2_checks);
    printf("PASS fx-dosclose round 3 checks=%u\n",round3_checks);
    printf("PASS fx-dosclose4 checks=%u\n",dosclose4_checks);
    CHECK(!fs_host_contig_live && !fs_host_memory_live());
    puts("PASS fx-vcache phases/policy: zero live allocations"); return 0;
}
