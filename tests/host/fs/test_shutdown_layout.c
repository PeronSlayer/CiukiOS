/* fx-shutdownL: real FAT/VFS, pre-view RAM capture, layout activation,
 * log rotation, pagefile and shutdown. No guest/image build.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "scandisk.h" /* ABI before the host C library's macros */
#include <ciuki/vfs_hooks.h>
#define main storage_fixture_main
#include "test_storage.c"
#undef main
#include "native_namespace.h"
#include "pagefile.h"
#include <pthread.h>
#include "../../../apps/desktop/settings.h"
#include "../bootlog_paths.h" /* fx-folderids */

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
    int fd=vfs_open(&table,path,VFS_READ,0,0);
    if (fd<0) fprintf(stderr,"readback %s: %d\n",path,fd);
    CHECK(fd>=0);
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
static void suspended_transaction(void)
{
    struct storage *s=start(); seed_native(s); OK(storage_enable_write(s,2));
    CHECK(native_layout_probe(&s->vfs,2)==1);
    vfs_table_destroy(&table);
    /* A cold lookup releases its reservation around a warm-sector read.
     * No file handle/identity is required, but detach still owes its pin. */
    s->vfs.transaction_users[2]=1;
    unsigned writes=media[0].writes;
    CHECK(storage_shutdown(s)==-FS_EBUSY);
    CHECK(!s->stopped && s->vfs.volumes[2] && !s->writer_quiescing);
    CHECK(media[0].writes==writes && strstr(busy_record,"holder=transaction"));
    struct vfs_holder holder; CHECK(storage_last_holder(&holder));
    CHECK(holder.drive==2 && !strcmp(holder.kind,"transaction"));
    s->vfs.transaction_users[2]=0;
    OK(storage_shutdown(s)); clean_flags(s,true);
    native_layout_release(&s->vfs); storage_destroy(s); reset();
    puts("PASS native shutdown: suspended handle-free VFS transaction refuses before stop; retirement and retry mark both FATs clean");
}
static pthread_mutex_t cold_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cold_changed=PTHREAD_COND_INITIALIZER;
static bool cold_entered,cold_release;
static int cold_read(struct blkdev *dev,uint64_t lba,uint32_t n,void *data)
{
    pthread_mutex_lock(&cold_lock);
    cold_entered=true; pthread_cond_broadcast(&cold_changed);
    while (!cold_release) pthread_cond_wait(&cold_changed,&cold_lock);
    pthread_mutex_unlock(&cold_lock);
    return disk_read(dev,lba,n,data);
}
static uint64_t cold_now(void *arg) { (void)arg; return (uint64_t)fs_now_ms()*1000u; }
static void cold_pause(void *arg) { (void)arg; struct timespec t={0,1000000}; nanosleep(&t,0); }
static void *cold_lookup(void *arg)
{
    struct vfs_request request={.deadline=cold_now(0)+5000000,.now=cold_now,.pause=cold_pause,
        .operation="stat",.site="profile",.task={.name="settings-read",.id=73}};
    table.request=&request;
    struct fat_entry file; *(int *)arg=vfs_stat(&table,"C:/SHORT.BIN",&file);
    table.request=0; return 0;
}
static void cold_transaction(void)
{
    struct storage *s=start(); seed_native(s); OK(storage_enable_write(s,2));
    CHECK(native_layout_probe(&s->vfs,2)==1);
    cache_invalidate(&s->cache,&s->volumes[2].io,true); s->vfs.lookup_epoch++;
    disks[0].dev.read=cold_read; cold_entered=cold_release=false;
    int result=-1; pthread_t reader; CHECK(!pthread_create(&reader,0,cold_lookup,&result));
    pthread_mutex_lock(&cold_lock);
    struct timespec end; clock_gettime(CLOCK_REALTIME,&end); end.tv_sec+=5;
    while (!cold_entered) CHECK(!pthread_cond_timedwait(&cold_changed,&cold_lock,&end));
    pthread_mutex_unlock(&cold_lock);
    CHECK(storage_shutdown(s)==-FS_EBUSY && !s->stopped);
    struct vfs_holder holder; CHECK(storage_last_holder(&holder));
    CHECK(!strcmp(holder.kind,"transaction") && !strcmp(holder.process,"settings-read"));
    pthread_mutex_lock(&cold_lock); cold_release=true; pthread_cond_broadcast(&cold_changed); pthread_mutex_unlock(&cold_lock);
    CHECK(!pthread_join(reader,0) && !result);
    CHECK(!s->vfs.transaction_users[2] && !s->vfs.lifetimes);
    disks[0].dev.read=disk_read;
    vfs_table_destroy(&table); OK(storage_shutdown(s)); clean_flags(s,true);
    native_layout_release(&s->vfs); storage_destroy(s); reset();
    puts("PASS actual cold lookup/shutdown race: names settings-read task and stat operation while its sector read is blocked, then clean retry");
}
static void named_holders(void)
{
    const char *names[]={"C:/System/Logs/SSH.LOG", "C:/System/Logs/BOOT.LOG",
        "C:/CIUKIST.LOG", "C:/CiukiOS/Users/CiukiUser/Settings/desktop.cfg",
        "C:/System/registry.hive"};
    for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
        struct storage *s=start(); seed_native(s); OK(storage_enable_write(s,2));
        CHECK(native_layout_probe(&s->vfs,2)==1);
        OK(vfs_mkdir(&table,"C:/CiukiOS/Users/CiukiUser",0));
        OK(vfs_mkdir(&table,"C:/CiukiOS/Users/CiukiUser/Settings",0));
        int h=vfs_open(&table,names[i],VFS_READ|VFS_WRITE|VFS_CREATE,0,0); CHECK(h>=0);
        static const char language[]="regional_locale=it_IT\n";
        size_t done=0; OK(vfs_write(&table,h,language,sizeof(language)-1,&done)); CHECK(done==sizeof(language)-1);
        CHECK(storage_shutdown(s)==-FS_EBUSY && !s->stopped);
        CHECK(strstr(busy_record,"holder=open") && strstr(busy_record,"file="));
        OK(vfs_close(&table,h)); vfs_table_destroy(&table);
        OK(storage_shutdown(s)); clean_flags(s,true);
        native_layout_release(&s->vfs); storage_destroy(s); reset();
    }
    puts("PASS native shutdown holders: SSH/boot/startup logs, personal language settings and registry file; close before durable clean dismount");
}
static void terminal_pagefile_error(void)
{
    struct storage *s=start(); seed_native(s); OK(storage_enable_write(s,2));
    CHECK(native_layout_probe(&s->vfs,2)==1);
    storage_boot_services_start(s,false,true);
    struct pagefile *pf=storage_pagefile(); CHECK(pf);
    uint32_t existing; OK(pagefile_backend.open(pf,&existing)); CHECK(pf->open);
    vfs_table_destroy(&table);
    s->writer_error=-FS_EIO; /* sticky terminal writeback failure */
    CHECK(storage_shutdown(s)==-FS_EIO && s->stopped);
    CHECK(pf->detached && !pf->open); /* no reopen on stopped storage */
    clean_flags(s,false);
    native_layout_release(&s->vfs); storage_destroy(s); reset();
    puts("PASS terminal storage error: detached native pagefile stays closed; failed durability retains dirty flags");
}
static void dirty_native_boot(bool background)
{
    struct storage *s=start(); seed_native(s); OK(storage_enable_write(s,2));
    CHECK(native_layout_probe(&s->vfs,2)==1);
    OK(vfs_mkdir(&table,"C:/CiukiOS/Users/CiukiUser",0));
    OK(vfs_mkdir(&table,"C:/CiukiOS/Users/CiukiUser/Settings",0));
    int h=vfs_open(&table,"C:/CiukiOS/Users/CiukiUser/Settings/desktop.cfg",VFS_WRITE|VFS_CREATE,0,0);
    CHECK(h>=0); size_t done=0;
    static const char language[]="regional_locale=it_IT\n";
    OK(vfs_write(&table,h,language,sizeof(language)-1,&done)); OK(vfs_commit(&table,h)); OK(vfs_close(&table,h));
    storage_boot_services_start(s,true,false);
    static const char before[]="before dirty restart native layout\n";
    bootlog_capture(before,sizeof(before)-1);
    CHECK(bootlog_try_sync()==-FS_EAGAIN);
    for (unsigned turn=0;bootlog_try_sync()==-FS_EAGAIN;turn++) { CHECK(turn<100); OK(bootlog_drain()); }
    /* Drop volatile state without closing/publishing the reserved log. */
    media[0].cut=true;
    bootlog_capture("lost RAM\n",9); CHECK(bootlog_shutdown()==-FS_EIO);
    vfs_table_destroy(&table); native_layout_release(&s->vfs); storage_destroy(s);
    fake_power_loss(&media[0]); bootlog_reset();
    /* The real independent ScanDisk engine precedes FAT recovery. */
    struct ciuki_scandisk scan={.drive=2,.flags=CIUKI_SCANDISK_FIX|CIUKI_SCANDISK_AT_START};
    OK(scandisk_run(&media[0].dev,&scan)); CHECK((scan.flags&CIUKI_SCANDISK_DIRTY) && !scan.crosslinked_files && !scan.invalid_chains);
    s=start();
    if (background) {
        OK(fat_check_start(&s->volumes[2].fat));
        OK(storage_enable_write(s,2));
        unsigned turn=0;
        while (s->volumes[2].fat.mount_pending) {
            CHECK(turn++<10000);
            s->volumes[2].census_next_ms=0;
            (void)storage_census_service(s,fs_now_ms());
        }
        printf("native dirty census: bounded turns=%u\n",turn);
    }
    OK(storage_enable_write(s,2));
    CHECK(!s->volumes[2].fat.readonly && s->volumes[2].fat.repaired_logs);
    CHECK(native_layout_probe(&s->vfs,2)==1);
    static const char early[]="early dirty boot buffered before layout\n";
    bootlog_capture(early,sizeof(early)-1);
    storage_boot_services_start(s,true,false);
    struct bootlog_stats st; bootlog_snapshot(&st);
    if (!st.active || st.error) fprintf(stderr,"dirty boot log active=%u error=%d readonly=%u pending=%u\n",st.active,st.error,s->volumes[2].fat.readonly,s->bootlog_pending);
    CHECK(st.active && !st.error);
    previous_contains(BOOTLOG_PREVIOUS,before);
    previous_contains("C:/CiukiOS/Users/CiukiUser/Settings/desktop.cfg",language);
    /* The desktop's production parser consumes the recovered personal
     * file, rather than treating any arbitrary test string as a language. */
    h=vfs_open(&table,"C:/CiukiOS/Users/CiukiUser/Settings/desktop.cfg",VFS_READ,0,0); CHECK(h>=0);
    char config[128]; OK(vfs_read(&table,h,config,sizeof(config),&done)); OK(vfs_close(&table,h));
    static struct ciuki_settings desktop; cfg_defaults(&desktop);
    CHECK(!cfg_parse(&desktop,config,done) && !strcmp(reg_locale(&desktop.regional),"it_IT"));
    CHECK(bootlog_try_sync()==-FS_EAGAIN);
    for (unsigned turn=0;bootlog_try_sync()==-FS_EAGAIN;turn++) { CHECK(turn<100); OK(bootlog_drain()); }
    previous_contains(BOOTLOG_PATH,early);
    no_anchor_files(s);
    vfs_table_destroy(&table); OK(storage_sync()); clean_flags(s,true);
    native_layout_release(&s->vfs); storage_destroy(s); reset();
    printf("PASS native dirty boot (%s): real ScanDisk, reserved-log recovery, layout binding, desktop settings parser reaches Italian locale, early records durable\n",background ? "bounded census" : "synchronous FAT");
}
int main(int argc,char **argv)
{
    CHECK(argc==4);
    for (unsigned i=0;i<3;i++) OK(fake_open(&media[i],argv[i+1]));
    baseline(); boot_sequence(false); boot_sequence(true);
    suspended_transaction(); cold_transaction(); named_holders(); terminal_pagefile_error(); dirty_native_boot(false); dirty_native_boot(true);
    missing_log(false); missing_log(true); earlier_busy_log(); startup_log_failure(); raw_log_failure();
    shutdown_busy_tests(); shutdown_background_reader_tests(); failure_tests();
    for (unsigned i=0;i<3;i++) fake_close(&media[i]);
    printf("SHUTDOWN LAYOUT RESULT checks=%u failures=0 ASan/UBSan=enabled\n",checks);
    return 0;
}
