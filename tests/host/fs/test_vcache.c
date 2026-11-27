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
static void setup(struct fake *f) {
    mounted(f,true); cache.writer_online=true;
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
static void mutate(void) {
    unsigned before=foreground; size_t n;
    OK(vfs_rename(&table,"C:/VCOLD/old.bin","C:/VCNEW/moved long file.bin"));
    OK(vfs_rename(&table,"C:/VCNEW/moved long file.bin","C:/VCOLD/returned.bin"));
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
    OK(vfs_mkdir(&table,"C:/VCNEW/NEST",0));
    int child=make_file("C:/VCNEW/NEST/child.bin");
    OK(vfs_write(&table,child,"child",5,&n)); CHECK(n==5); OK(vfs_close(&table,child));
    OK(vfs_rename(&table,"C:/VCNEW/NEST","C:/VCOLD/MOVEDDIR"));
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
    printf("PASS VCACHE FAT%u cuts=%u (every write/persist/flush, four device subsets): crosslinks=0, initialized owners/cold bytes, real ScanDisk repair\n",vol.type,trials);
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
        role_age(f); commits_policy(f); phase_cuts(f); delayed_close(f); fake_close(f); free(f);
    }
    CHECK(!fs_host_contig_live && !fs_host_memory_live());
    puts("PASS fx-vcache phases/policy: zero live allocations"); return 0;
}
