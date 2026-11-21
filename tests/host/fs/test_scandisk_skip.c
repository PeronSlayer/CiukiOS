/* SPDX-License-Identifier: GPL-2.0-only
 * Real mount/write/shutdown/reboot and ScanDisk, with the shared synthesized
 * MBR and fake block device (no whole-disk copy). */
#define main storage_fixture_main
#include "test_storage.c"
#undef main
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../src/kernel/fs/scandisk.h"
#pragma clang diagnostic pop

/* fx-diskresize: dosfstools' fsck.fat as the independent oracle, on the
 * image file itself after an orderly shutdown (no changes, exit status 0). */
static const char *image_path;
static unsigned fsck_runs;
static void fsck_clean(const char *when)
{
    char command[600];
    snprintf(command,sizeof(command),"fsck.fat -n '%s' >/dev/null 2>&1",image_path);
    if (system(command)!=0) { fprintf(stderr,"fsck.fat -n reports changes %s\n",when); exit(1); }
    fsck_runs++;
}
static uint32_t fat_flags(struct fake *f, unsigned copy)
{
    uint8_t b[512], sector[512]; OK(fake_raw_read(f,0,b));
    OK(fake_raw_read(f,fs_rd16(b+14)+copy*fs_rd32(b+36),sector));
    return fs_rd32(sector+4);
}
static void mark_dirty(bool hard)
{
    uint8_t b[512], sector[512]; OK(fake_raw_read(&media[0],0,b));
    for (unsigned f=0;f<2;f++) {
        uint32_t lba=fs_rd16(b+14)+f*fs_rd32(b+36);
        OK(fake_raw_read(&media[0],lba,sector));
        fs_wr32(sector+4,fs_rd32(sector+4)&~(0x08000000u|(hard ? 0x04000000u : 0)));
        OK(fake_raw_write(&media[0],lba,sector));
    }
}
static void skipped(bool lazy, bool hard, bool disabled, bool orphan, const char *evidence)
{
    mark_dirty(hard);
    uint32_t lost=0;
    if (orphan) {
        uint8_t b[512], sector[512]; OK(fake_raw_read(&media[0],0,b));
        lost=(fs_rd32(b+32)-fs_rd16(b+14)-2*fs_rd32(b+36))/b[13]+1;
        for (unsigned f=0;f<2;f++) {
            uint32_t lba=fs_rd16(b+14)+f*fs_rd32(b+36)+lost/128;
            OK(fake_raw_read(&media[0],lba,sector)); CHECK(!fs_rd32(sector+(lost%128)*4));
            fs_wr32(sector+(lost%128)*4,0x0fffffffu); OK(fake_raw_write(&media[0],lba,sector));
        }
    }
    struct storage *s=start(); struct storage_volume *v=storage_volume(s,2); CHECK(v);
    CHECK(v->fat.readonly && v->fat.mount_pending==lazy);
    storage_scandisk_policy(s,disabled ? 0 : CBI_F_SCANDISK_SKIP,disabled);
    OK(storage_enable_write(s,2));
    storage_system_volume_settle(s,v);
    /* fx-diskresize (owner lockout 2026-11-16): Skip omits the repair, not
     * the proof; a consistent C: is writable before logon, dirty kept. */
    CHECK(!v->fat.mount_pending && v->fat.scan_complete && !v->fat.readonly && v->fat.writable_session);
    CHECK(v->fat.dirty_preserved && !v->fat.dirty_recovered && v->write_sequence>v->read_sequence);
    CHECK(!v->fat.repaired_lost && !v->fat.repaired_logs && !v->fat.repaired_copies);
    if (!disabled || lazy) {
        struct ciuki_scan_progress q={.action=CIUKI_SCAN_QUERY}; OK(storage_scan_progress(s,2,&q));
        CHECK(q.state==CIUKI_SCAN_SKIPPED && q.percent==100 && !q.result);
        char cause[80]; CHECK(!storage_readonly_info(2,cause,sizeof(cause)));
    }
    if (orphan) {
        uint32_t value; OK(fat_get_cluster(&v->fat,lost,&value));
        CHECK(v->fat.lost_clusters && value==0x0fffffffu);
    }
    int fd=vfs_open(&table,"C:/SERVICE.CRS",VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0); CHECK(fd>=0);
    size_t done; OK(vfs_write(&table,fd,"registry",8,&done)); CHECK(done==8);
    OK(vfs_commit(&table,fd)); OK(vfs_close(&table,fd));
    stop(s,true);
    for (unsigned f=0;f<2;f++) {
        CHECK(!(fat_flags(&media[0],f)&0x08000000u));
        CHECK(!!(fat_flags(&media[0],f)&0x04000000u)==!hard);
    }
    if (evidence) {
        uint8_t b[512], sector[512]; OK(fake_raw_read(&media[0],0,b));
        OK(fake_raw_read(&media[0],fs_rd16(b+14),sector));
        FILE *out=fopen(evidence,"wb"); CHECK(out && fwrite(sector,512,1,out)==1); CHECK(!fclose(out));
    }
    s=start(); v=storage_volume(s,2); CHECK(v && v->fat.readonly);
    CHECK(v->fat.ro_reasons&FAT_RO_DIRTY); /* next boot still sees unclean state */
    fd=vfs_open(&table,"C:/SERVICE.CRS",VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0);
    char data[8]; OK(vfs_read(&table,fd,data,8,&done)); CHECK(done==8 && !memcmp(data,"registry",8));
    OK(vfs_close(&table,fd)); stop(s,false);
    struct ciuki_scandisk report={.flags=CIUKI_SCANDISK_FIX|(hard ? CIUKI_SCANDISK_THOROUGH : 0)};
    OK(scandisk_run(&media[0].dev,&report)); CHECK(report.flags&CIUKI_SCANDISK_RAN);
    /* Production boot remounts after ScanDisk, then the FAT write gate owns
     * the ordered clean-flag publication. */
    s=start(); v=storage_volume(s,2); CHECK(v);
    OK(storage_enable_write(s,2)); storage_system_volume_settle(s,v);
    CHECK(!v->fat.readonly && !v->fat.dirty_preserved);
    /* fx-sshdisk Part B (trial boot 42): after the repair's remount the
     * free count is exact and known, never 0 for "unknown"; FSInfo on disk
     * carries the ScanDisk count (Windows 98 ScanDisk recomputes it). */
    {
        bool known=false; uint32_t clusters=fat_free_estimate(&v->fat,&known);
        uint64_t bytes=0; uint32_t cb=0; OK(vfs_free_space(&table,2,&bytes,&cb));
        CHECK(known && clusters && clusters==report.free_clusters && bytes==(uint64_t)clusters*cb);
    }
    stop(s,true);
    {
        uint8_t b[512], info[512]; OK(fake_raw_read(&media[0],0,b));
        OK(fake_raw_read(&media[0],fs_rd16(b+48),info)); CHECK(fs_rd32(info+488)==report.free_clusters);
    }
    for (unsigned f=0;f<2;f++) CHECK((fat_flags(&media[0],f)&0x0c000000u)==0x0c000000u);
    fsck_clean("after Skip, the next start's ScanDisk and an orderly shutdown");
    reset();
}
static void refused(void)
{
    const unsigned reasons[]={FAT_RO_CORRUPT,FAT_RO_COPIES,FAT_RO_WRITE_ERROR,FAT_RO_ACTIVE_ONLY,
        FAT_RO_DMF,FAT_RO_WRITE_PROTECTED};
    for (unsigned i=0;i<sizeof(reasons)/sizeof(reasons[0]);i++) {
        struct storage *s=start(); struct fat_volume *v=&s->volumes[2].fat;
        /* Existing retained hard causes cannot be overridden by Skip. */
        fat_census_end(v); v->mount_pending=false; v->ro_reasons|=reasons[i];
        storage_scandisk_policy(s,CBI_F_SCANDISK_SKIP,false);
        unsigned writes=media[0].writes;
        CHECK(storage_enable_write(s,2)==-FS_EROFS && v->readonly && media[0].writes==writes);
        stop(s,false); reset();
    }
    struct storage *s=start();
    storage_scandisk_policy(s,CBI_F_SCANDISK_SKIP,false);
    s->setup_mode=true;
    CHECK(storage_enable_write(s,2)==-FS_EROFS && s->volumes[2].fat.readonly);
    stop(s,false); reset();
    for (unsigned fault=0;fault<3;fault++) {
        if (!fault) {
            uint8_t boot[512], root[512]; OK(fake_raw_read(&media[0],0,boot));
            uint32_t data=fs_rd16(boot+14)+2*fs_rd32(boot+36);
            OK(fake_raw_read(&media[0],data,root));
            /* A file claims SYSTEM's directory cluster: real cross-link. */
            memcpy(root+32,"CROSSED BIN",11); root[43]=FAT_ATTR_ARCHIVE;
            fs_wr16(root+58,fs_rd16(root+26)); fs_wr16(root+52,fs_rd16(root+20)); fs_wr32(root+60,512);
            OK(fake_raw_write(&media[0],data,root)); mark_dirty(false);
        } else if (fault==2) media[0].fail_read=0; /* unreadable BPB */
        s=start(); struct storage_volume *v=&s->volumes[2];
        if (fault==1) disks[0].dev.flush=NULL; /* no qualified durability path */
        storage_scandisk_policy(s,CBI_F_SCANDISK_SKIP,false);
        int e=storage_enable_write(s,2);
        storage_system_volume_settle(s,v);
        CHECK(e<0 || v->error || v->fat.readonly);
        CHECK(!v->fat.writable_session && !media[0].writes);
        char cause[80]; CHECK(storage_readonly_info(2,cause,sizeof(cause)) && cause[0]);
        stop(s,false); reset();
    }
}
static void unproved_tails(bool lazy)
{
    for (unsigned kind=0;kind<4;kind++) {
        struct block_cache cache; struct fat_volume seed; struct fat_entry a,b;
        OK(cache_init(&cache,128*1024));
        OK(fat_mount(&seed,&cache,&media[0].dev,0,media[0].dev.capacity,true));
        OK(fat_create(&seed,0,"TAIL.BIN",FAT_ATTR_ARCHIVE,&a));
        OK(fat_create(&seed,0,"PEER.BIN",FAT_ATTR_ARCHIVE,&b));
        char bytes[512]; memset(bytes,0x5a,sizeof(bytes)); size_t done;
        OK(fat_write(&seed,&a,0,bytes,sizeof(bytes),&done)); CHECK(done==sizeof(bytes));
        OK(fat_write(&seed,&b,0,bytes,sizeof(bytes),&done)); CHECK(done==sizeof(bytes));
        uint32_t peer=b.first;
        OK(fat_unmount(&seed)); cache_destroy(&cache);
        uint8_t sector[512];
        if (kind==1) {
            /* Empty file whose nonzero first cluster points at another
             * file: no published ownership, still unsafe to delete. */
            uint64_t lba=seed.data_sector+(seed.root-2)*seed.spc+a.index/16;
            OK(fake_raw_read(&media[0],lba,sector)); unsigned at=(a.index%16)*32;
            fs_wr16(sector+at+26,(uint16_t)peer); fs_wr16(sector+at+20,(uint16_t)(peer>>16));
            fs_wr32(sector+at+28,0); OK(fake_raw_write(&media[0],lba,sector));
        } else for (unsigned f=0;f<2;f++) {
            uint32_t lba=seed.reserved+f*seed.fat_sectors+a.first/128;
            OK(fake_raw_read(&media[0],lba,sector));
            /* kind 0: shared tail; kind 2: EOF only in active copy;
             * kind 3: EOF only in the other copy. */
            fs_wr32(sector+(a.first%128)*4,(kind==2 && !f) || (kind==3 && f) ? 0x0fffffffu : peer);
            OK(fake_raw_write(&media[0],lba,sector));
        }
        mark_dirty(false);
        unsigned writes=media[0].writes;
        struct storage *s=start(); struct storage_volume *v=storage_volume(s,2); CHECK(v);
        CHECK(v->fat.mount_pending==lazy);
        storage_scandisk_policy(s,CBI_F_SCANDISK_SKIP,false);
        int e=storage_enable_write(s,2); storage_system_volume_settle(s,v);
        CHECK(e<0 || v->fat.readonly);
        CHECK(v->fat.readonly && !v->fat.writable_session && media[0].writes==writes);
        CHECK(vfs_delete(&table,"C:/TAIL.BIN")==-FS_EROFS);
        CHECK(vfs_open(&table,"C:/TAIL.BIN",VFS_WRITE,VFS_DENY_NONE,0)==-FS_EROFS);
        uint32_t value; OK(fat_get_cluster(&v->fat,peer,&value)); CHECK(value==0x0fffffffu);
        int fd=vfs_open(&table,"C:/PEER.BIN",VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0);
        char got[512]; OK(vfs_read(&table,fd,got,sizeof(got),&done));
        CHECK(done==sizeof(got) && !memcmp(got,bytes,sizeof(got))); OK(vfs_close(&table,fd));
        /* fx-diskresize: the failed proof is reported (never a silent
         * read-only C:) and the logon's "Run ScanDisk now" repairs it
         * online, in this same start, with no reboot. */
        struct ciuki_scan_progress q={.action=CIUKI_SCAN_QUERY}; OK(storage_scan_progress(s,2,&q));
        CHECK(q.state==CIUKI_SCAN_FAILED && q.result<0);
        char cause[80]; CHECK(storage_readonly_info(2,cause,sizeof(cause)));
        if (!lazy) CHECK(!strncmp(cause,"unproved_tails",14));
        if (kind&1) {
            q.action=CIUKI_SCAN_START; OK(storage_scan_progress(s,2,&q));
            CHECK(q.state==CIUKI_SCAN_CHECKING && q.percent==0);
            unsigned turns=0;
            while (v->fat.mount_pending && turns++<100000)
                (void)storage_census_service(s,v->census_next_ms ? v->census_next_ms : (uint32_t)fs_now_ms());
            q.action=CIUKI_SCAN_QUERY; OK(storage_scan_progress(s,2,&q));
            CHECK(q.state==CIUKI_SCAN_READY && q.percent==100 && !v->fat.readonly && v->fat.writable_session);
            CHECK(!storage_readonly_info(2,cause,sizeof(cause)));
            OK(vfs_delete(&table,"C:/TAIL.BIN"));
            OK(fat_get_cluster(&v->fat,peer,&value)); CHECK(value==0x0fffffffu);
            stop(s,true);
            s=start(); v=storage_volume(s,2); CHECK(v);
            OK(storage_enable_write(s,2)); storage_system_volume_settle(s,v);
            CHECK(!v->fat.readonly && !(v->fat.ro_reasons&FAT_RO_DIRTY));
            CHECK(vfs_open(&table,"C:/TAIL.BIN",VFS_READ,VFS_DENY_NONE,0)==-FS_ENOENT);
            fd=vfs_open(&table,"C:/PEER.BIN",VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0);
            OK(vfs_read(&table,fd,got,sizeof(got),&done)); CHECK(done==sizeof(got) && !memcmp(got,bytes,sizeof(got)));
            OK(vfs_close(&table,fd)); stop(s,true);
            fsck_clean("after the online Run ScanDisk now repair");
            reset();
            continue;
        }
        stop(s,false);
        /* Ordinary recovery still detaches the unsafe tail without
         * following/freeing the peer's proved cluster. */
        s=start(); v=storage_volume(s,2); CHECK(v);
        OK(storage_enable_write(s,2)); storage_system_volume_settle(s,v);
        CHECK(!v->fat.readonly);
        OK(vfs_delete(&table,"C:/TAIL.BIN"));
        OK(fat_get_cluster(&v->fat,peer,&value)); CHECK(value==0x0fffffffu);
        fd=vfs_open(&table,"C:/PEER.BIN",VFS_READ,VFS_DENY_NONE,0); CHECK(fd>=0);
        OK(vfs_read(&table,fd,got,sizeof(got),&done)); CHECK(done==sizeof(got) && !memcmp(got,bytes,sizeof(got)));
        OK(vfs_close(&table,fd)); stop(s,true);
        fsck_clean("after the next start's recovery");
        reset();
    }
    puts("PASS Skip gates unproved shared/empty/mirror-split tails before any write, reports them, online Start or normal recovery preserves peer data");
}
int main(int argc,char **argv)
{
    CHECK(argc==4); OK(fake_open(&media[0],argv[1])); image_path=argv[1];
    struct block_cache cache; struct fat_volume seed; struct fat_entry directory;
    OK(cache_init(&cache,128*1024));
    OK(fat_mount(&seed,&cache,&media[0].dev,0,media[0].dev.capacity,true));
    OK(fat_create(&seed,0,"SYSTEM",FAT_ATTR_DIR,&directory));
    OK(fat_unmount(&seed)); cache_destroy(&cache);
    media[0].undo_enabled=true;
    /* Test input explicitly selects immediate versus deferred mount. */
    bool lazy=!strcmp(argv[2],"lazy");
    skipped(lazy,false,false,false,argv[3]);
    skipped(lazy,true,false,false,NULL);
    skipped(lazy,false,true,false,NULL);
    skipped(lazy,false,false,true,NULL);
    unproved_tails(lazy);
    refused(); fake_close(&media[0]);
    printf("PASS fsck.fat -n clean at %u checkpoints (Skip then ScanDisk, online repair, next-start recovery)\n",fsck_runs);
    puts("PASS ScanDisk Skip: consistent dirty C: writable after the proof (Windows 98 AutoScan), durable registry write, flags retained across shutdown/reboot, actual ScanDisk clears flags, unproved tails offer an online repair, hard gates and Setup retained");
    return 0;
}
