/* fx-shutdownL: real FAT/VFS, pre-view RAM capture, layout activation,
 * log rotation, pagefile and shutdown. No guest/image build.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main storage_fixture_main
#include "test_storage.c"
#undef main
#include "native_namespace.h"
#include "pagefile.h"

static void seed_native(struct storage *s)
{
    OK(fat_enable_write(&s->volumes[2].fat));
    const char *dirs[]={"C:/System/Update", "C:/CiukiOS", "C:/CiukiOS/System",
        "C:/CiukiOS/Users", "C:/CiukiOS/Shared"};
    for (unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) OK(vfs_mkdir(&table,dirs[i],0));
    static const char marker[]="CIUKI-NATIVE-LAYOUT 1\nend\n";
    int fd=vfs_open(&table,"C:/System/Update/NATIVE.LAY",VFS_WRITE|VFS_CREATE,0,0);
    CHECK(fd>=0); size_t done=0;
    OK(vfs_write(&table,fd,marker,sizeof(marker)-1,&done)); CHECK(done==sizeof(marker)-1);
    OK(vfs_commit(&table,fd)); OK(vfs_close(&table,fd));
}
static struct fat_entry physical_system(struct storage *s, bool native)
{
    struct fat_volume *v=&s->volumes[2].fat; struct fat_entry dir;
    uint32_t root=v->root;
    if (native) { OK(fat_lookup(v,root,"CIUKIOS",&dir)); root=dir.first; }
    OK(fat_lookup(v,root,"SYSTEM",&dir)); return dir;
}
static void no_anchor_files(struct storage *s)
{
    struct fat_volume *v=&s->volumes[2].fat;
    struct fat_entry anchor=physical_system(s,false),entry;
    CHECK(fat_lookup(v,anchor.first,"LOGS",&entry)==-FS_ENOENT);
    CHECK(fat_lookup(v,anchor.first,"PAGEFILE.SWP",&entry)==-FS_ENOENT);
}
static void previous_contains(const char *path, const char *tag)
{
    int fd=vfs_open(&table,path,VFS_READ,0,0); CHECK(fd>=0);
    char text[16384]; size_t done=0;
    OK(vfs_read(&table,fd,text,sizeof(text)-1,&done)); text[done]=0;
    CHECK(strstr(text,tag)); OK(vfs_close(&table,fd));
}
static void clean_flags(struct storage *s, bool clean)
{
    struct fat_volume *v=&s->volumes[2].fat; uint8_t sector[512];
    for (unsigned f=0;f<v->fats;f++) {
        OK(fake_raw_read(&media[0],v->reserved+(uint64_t)f*v->fat_sectors,sector));
        uint32_t flags=fs_rd32(sector+4);
        CHECK(!!(flags&0x08000000)==clean);
        CHECK(flags&0x04000000); /* missing log != hardware error */
        struct scan_result scan=independent_scan(media[0].fd,f);
        CHECK(!scan.crosslinks && !scan.corrupt && !scan.lost && !scan.divergent);
        CHECK(!!scan.dirty==!clean);
    }
}
static void boot_sequence(bool native)
{
    const char *tags[]={"early first boot\n", "early second boot\n", "early third boot\n"};
    for (unsigned boot=0;boot<3;boot++) {
        struct storage *s=start();
        if (native && !boot) seed_native(s);
        OK(storage_enable_write(s,2));
        /* storage_init's writer has no pending services before views bind. */
        CHECK(!s->bootlog_pending && !s->pagefile_pending);
        bootlog_capture(tags[boot],strlen(tags[boot]));
        storage_boot_services_service(s);
        struct bootlog_stats st; bootlog_snapshot(&st);
        CHECK(!st.active && !st.storage_calls && st.boot_queued);
        if (native) no_anchor_files(s);
        CHECK(native_layout_probe(&s->vfs,2)==(int)native);
        storage_boot_services_start(s,true,true);
        bootlog_snapshot(&st); CHECK(st.active && !st.error);
        struct pagefile *pf=storage_pagefile(); CHECK(pf && pf->vfs==&s->vfs);
        uint32_t existing=99; OK(pagefile_backend.open(pf,&existing)); CHECK(!existing);
        struct fat_entry system=physical_system(s,native),logs,entry;
        OK(fat_lookup(&s->volumes[2].fat,system.first,"LOGS",&logs));
        OK(fat_lookup(&s->volumes[2].fat,logs.first,"BOOT.LOG",&entry));
        OK(fat_lookup(&s->volumes[2].fat,system.first,"PAGEFILE.SWP",&entry));
        if (native) no_anchor_files(s);
        if (boot) previous_contains(BOOTLOG_PREVIOUS,tags[boot-1]);
        if (boot>1) previous_contains(BOOTLOG_OLDEST,tags[boot-2]);
        /* Startup profiling keeps its per-volume root identity across bind. */
        OK(vfs_stat(&table,"C:/SHORT.BIN",&entry)); uint32_t order=0;
        vfs_lock(&s->vfs,0);
        vfs_startup_record_locked(&s->vfs,&s->volumes[2].fat,&entry,&order,1);
        vfs_unlock(&s->vfs);
        OK(storage_startup_log_shutdown(s));
        OK(fat_lookup(&s->volumes[2].fat,s->volumes[2].fat.root,"CIUKIST.LOG",&entry));
        vfs_table_destroy(&table); OK(storage_sync());
        bootlog_snapshot(&st); CHECK(!st.active && !st.error && s->stopped && !pf->open);
        clean_flags(s,true);
        unsigned writes=media[0].writes; OK(storage_sync()); CHECK(media[0].writes==writes);
        native_layout_release(&s->vfs); storage_destroy(s); bootlog_reset();
    }
    reset();
    printf("PASS layout %u: three cold boots, pre-view RAM capture, rotation/history, startup log, exclusive pagefile, clean mirrored FAT shutdown\n",native);
}
static void missing_log(bool native)
{
    struct storage *s=start(); if (native) seed_native(s);
    OK(fat_enable_write(&s->volumes[2].fat));
    /* Reproduce img53L's old activation before view binding: only the native
     * LOGS directory exists, so logical SYSTEM/LOGS returns ENOENT. */
    if (native) OK(storage_enable_write(s,2));
    CHECK(bootlog_activate(&s->vfs,true,s->sequence)==-FS_ENOENT);
    if (native) no_anchor_files(s);
    vfs_table_destroy(&table); OK(storage_sync()); CHECK(s->stopped);
    struct bootlog_stats st; bootlog_snapshot(&st); CHECK(st.error==-FS_ENOENT);
    clean_flags(s,false);
    storage_destroy(s); reset();
    printf("PASS layout %u: earlier log ENOENT retained, data barriers/detach complete, dirty bit retained without forged hardware error\n",native);
}
static int raw_log_fail(struct blkdev *d) { (void)d; return -FS_EIO; }
static void startup_log_failure(void)
{
    struct storage *s=start(); OK(storage_enable_write(s,2));
    /* Refuse an unrelated root file in the startup log's reserved name. */
    int fd=vfs_open(&table,"C:/CIUKIST.LOG",VFS_WRITE|VFS_CREATE,0,0); CHECK(fd>=0);
    OK(vfs_close(&table,fd));
    struct fat_entry entry; OK(vfs_stat(&table,"C:/SHORT.BIN",&entry)); uint32_t order=0;
    vfs_lock(&s->vfs,0);
    vfs_startup_record_locked(&s->vfs,&s->volumes[2].fat,&entry,&order,1);
    vfs_unlock(&s->vfs); vfs_table_destroy(&table);
    OK(storage_sync()); CHECK(s->stopped && s->vfs.startup_failed);
    clean_flags(s,false); storage_destroy(s); reset();
    puts("PASS startup log failure: reserved-name collision is advisory, queued failure counted and dirty evidence retained");
}
static void earlier_busy_log(void)
{
    struct storage *s=start(); OK(storage_enable_write(s,2));
    int fd=vfs_open(&table,BOOTLOG_PATH,VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_ALL,0);
    CHECK(fd>=0); size_t done=0; OK(vfs_write(&table,fd,"old\n",4,&done));
    OK(vfs_commit(&table,fd));
    CHECK(bootlog_activate(&s->vfs,true,s->sequence)==-FS_EBUSY);
    OK(vfs_close(&table,fd)); vfs_table_destroy(&table);
    OK(storage_sync()); CHECK(s->stopped);
    struct bootlog_stats st; bootlog_snapshot(&st); CHECK(st.error==-FS_EBUSY);
    clean_flags(s,false); storage_destroy(s); reset();
    puts("PASS earlier VFS EBUSY: retired log error is advisory, distinct from a live drain owner");
}
static void raw_log_failure(void)
{
    struct storage *s=start(); OK(storage_enable_write(s,2));
    struct blkdev recorder={.read=recorder_read,.write=recorder_write,.flush=raw_log_fail,
        .capacity=BLACKBOX_RESERVED,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    blackbox_reset(); OK(blackbox_bind(&recorder,0,recorder.capacity,0));
    blackbox_capture("shutdown history failure\n",25);
    vfs_table_destroy(&table); OK(storage_sync()); CHECK(s->stopped);
    clean_flags(s,false); storage_destroy(s); reset();
    puts("PASS blackbox failure: initial/final diagnostic barriers do not veto shutdown; FAT dirty evidence retained");
}
int main(int argc,char **argv)
{
    CHECK(argc==4);
    for (unsigned i=0;i<3;i++) OK(fake_open(&media[i],argv[i+1]));
    baseline(); boot_sequence(false); boot_sequence(true);
    missing_log(false); missing_log(true); earlier_busy_log(); startup_log_failure(); raw_log_failure();
    shutdown_busy_tests(); shutdown_background_reader_tests(); failure_tests();
    for (unsigned i=0;i<3;i++) fake_close(&media[i]);
    printf("SHUTDOWN LAYOUT RESULT checks=%u failures=0 ASan/UBSan=enabled\n",checks);
    return 0;
}
