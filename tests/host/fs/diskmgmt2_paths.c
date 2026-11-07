/* Recovery through real native/Win32 frontends and live editor preflight.
 * Reuse the existing process/user-memory/object fixture; no guest execution.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#define NATIVE_DISK_TEST
#define bootlog_capture fixture_bootlog_capture
#include "../win32/kernel32_files.c"
#undef bootlog_capture
#include <ciuki/bootlog.h>
#include <ciuki/system_settings.h>
#include "pagefile.h"
struct ciuki_boot_info g_boot;
void klog(const char *fmt,...) { (void)fmt; }
static struct storage *store;
static struct system_perf performance;
const struct system_perf *system_performance(void) { return &performance; }
static void entry(uint8_t *b,unsigned slot,uint32_t start,uint32_t count,unsigned type,bool active)
{
    b+=446+slot*16;memset(b,0,16);b[0]=active ? 0x80 : 0;b[4]=(uint8_t)type;
    fs_wr32(b+8,start);fs_wr32(b+12,count);
}
static void prepare_names(bool system,bool long_name)
{
    store=storage_get();CHECK(!storage_setup(store,128*1024));store->raw[0].dev=&disk[0].dev;
    struct partition p={.start=262144,.count=1048584,.type=0x0c};
    struct ciuki_disk_format f={.filesystem=32,.flags=CIUKI_FORMAT_QUICK};memcpy(f.label,"RECOVERY",9);
    vfs_lock(&store->vfs,0);CHECK(!storage_format_partition(store,0,&p,&f));vfs_unlock(&store->vfs);
    uint8_t b[512];CHECK(!fake_raw_read(&disk[0],0,b));
    if (system) { memset(b+446,0,64);entry(b,0,262144,1048584,0x0c,true); }
    else { entry(b,1,262144,1048584,0x0c,false);entry(b,2,1700000,65536,7,false); }
    CHECK(!fake_raw_write(&disk[0],0,b));
    CHECK(!fake_raw_read(&disk[0],262144,b));
    uint32_t fat=fs_rd32(b+36),reserved=fs_rd16(b+14),root=262144+reserved+2*fat,spc=b[13];
    for (unsigned copy=0;copy<2;copy++) {
        uint64_t sec=262144+reserved+(uint64_t)copy*fat;
        CHECK(!fake_raw_read(&disk[0],sec,b));fs_wr32(b+4,fs_rd32(b+4)&~0x08000000u);
        fs_wr32(b+12,0x0fffffffu);CHECK(!fake_raw_write(&disk[0],sec,b));
        if (system) { fs_wr32(b+16,0x0fffffffu);CHECK(!fake_raw_write(&disk[0],sec,b)); }
        if (long_name) { fs_wr32(b+8,4);fs_wr32(b+16,0x0fffffffu);CHECK(!fake_raw_write(&disk[0],sec,b)); }
    }
    memset(b,0,512);memcpy(b,"EMPTY   BIN",11);b[11]=FAT_ATTR_ARCHIVE;fs_wr16(b+26,3);
    if (system) { memcpy(b+32,"SYSTEM     ",11);b[43]=FAT_ATTR_DIR;fs_wr16(b+58,4); }
    CHECK(!fake_raw_write(&disk[0],root,b));
    if (long_name) {
        /* Two LFN records straddle the root's cluster boundary and thus a
         * cold directory window / production worker turn. */
        const char *name="Long Recovery File.bin";const char *alias="EMPTY~1 BIN";
        uint8_t sum=0;for(unsigned k=0;k<11;k++)sum=(uint8_t)(((sum&1)?128:0)+(sum>>1)+(uint8_t)alias[k]);
        for(unsigned sec=0;sec<spc;sec++) {
            memset(b,0,512);for(unsigned slot=0;slot<16;slot++)b[slot*32]=0xe5;
            CHECK(!fake_raw_write(&disk[0],root+sec,b));
        }
        static const unsigned offsets[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
        for(unsigned ord=2;ord;ord--) {
            uint64_t sec=ord==2 ? root+spc-1 : root+2*spc;
            CHECK(!fake_raw_read(&disk[0],sec,b));
            uint8_t *lfn=b+(ord==2 ? 15*32 : 0);memset(lfn,0,32);
            lfn[0]=(uint8_t)(ord|(ord==2 ? 64 : 0));lfn[11]=15;lfn[13]=sum;
            for(unsigned k=0;k<13;k++) {
                unsigned at=(ord-1)*13+k;
                fs_wr16(lfn+offsets[k],at<strlen(name) ? (uint8_t)name[at] : at==strlen(name) ? 0 : 0xffff);
            }
            if(ord==1) { uint8_t *short_entry=b+32;memset(short_entry,0,32);memcpy(short_entry,alias,11);short_entry[11]=FAT_ATTR_ARCHIVE;fs_wr16(short_entry+26,3); }
            CHECK(!fake_raw_write(&disk[0],sec,b));
        }
    }
    CHECK(!storage_add_disk(store,0,&disk[0].dev));
}
static void prepare(bool system) { prepare_names(system,false); }
static void settle(unsigned drive)
{
    struct storage_volume *v=&store->volumes[drive];CHECK(!storage_enable_write(store,drive));
    for (unsigned turn=0;v->fat.census && turn<10000;turn++) {
        uint32_t due=v->census_next_ms ? v->census_next_ms : fs_now_ms();
        unsigned reads=disk[0].reads;
        (void)storage_census_service(store,due);
        CHECK(disk[0].reads-reads<=128);
    }
    CHECK(!v->fat.census && !v->fat.readonly && v->fat.dirty_recovered);
}
static int native_io(int fd,void *bytes,size_t n,bool write)
{
    size_t done=0;vfs_lock(&store->vfs,0);
    int e=file_io_locked(file_fd(client,fd),bytes,n,write,true,0,&done);
    vfs_unlock(&store->vfs);CHECK(!e);return (int)done;
}
static struct ciuki_w32_file_args winio(uint32_t action,uint32_t h,const char *bytes)
{
    if(bytes) CHECK(!ua_write(client->memory,USER2,bytes,5));
    struct ciuki_w32_file_args a={.action=action,.handle=h,.buffer=USER2,.bytes=5};
    CHECK(!w32_file_call(client_thread,&a) && !a.error && a.result==5);return a;
}
static void recovery(bool win32,bool held)
{
    prepare(false);CHECK(!files_attach(&store->vfs,&space));
    client->cwd=space->root;px_retain(client->cwd);
    struct storage_volume *v=&store->volumes[3];CHECK(v->fat.mount_pending);
    struct px_node *cached;uint32_t reader=0;
    if (win32) {
        struct ciuki_w32_file_args a=open_request("D:\\EMPTY.BIN",0x80000000u,3,3);CHECK(a.result && !a.error);
        cached=w32_lookup(client_thread,a.result,W32_OBJ_FILE)->u.file.description->node;
        CHECK(cached->entry.first==3);if (held) reader=a.result;else close_handle(a.result);
    } else {
        int h=file_open(client,"/mnt/d/EMPTY.BIN",O_RDONLY,0);CHECK(h>=0);
        cached=file_fd(client,h)->node;CHECK(cached->entry.first==3);
        if (held) reader=(uint32_t)h;else CHECK(!file_close(client,h));
    }
    settle(3);CHECK(cached->linked && !cached->entry.first && !cached->stale);
    if (win32) {
        struct ciuki_w32_file_args other=open_request("D:\\OTHER.BIN",0xc0000000u,3,2);CHECK(other.result && !other.error);
        winio(W32_F_WRITE,other.result,"other");
        CHECK(w32_lookup(client_thread,other.result,W32_OBJ_FILE)->u.file.description->node->entry.first==3);
        struct ciuki_w32_file_args empty=open_request("D:\\EMPTY.BIN",0x40000000u,3,3);CHECK(empty.result && !empty.error);
        winio(W32_F_WRITE,empty.result,"fresh");close_handle(empty.result);
        struct ciuki_w32_file_args seek={.action=W32_F_SEEK,.handle=other.result};CHECK(!w32_file_call(client_thread,&seek) && !seek.error);
        winio(W32_F_READ,other.result,0);char b[5];CHECK(!ua_read(client->memory,b,USER2,5) && !memcmp(b,"other",5));close_handle(other.result);
    } else {
        int other=file_open(client,"/mnt/d/OTHER.BIN",O_CREAT|O_RDWR,0666);CHECK(other>=0);
        CHECK(native_io(other,"other",5,true)==5 && file_fd(client,other)->node->entry.first==3);
        int empty=file_open(client,"/mnt/d/EMPTY.BIN",O_WRONLY,0);CHECK(empty>=0);
        CHECK(native_io(empty,"fresh",5,true)==5 && !file_close(client,empty));
        char b[5];CHECK(native_io(other,b,5,false)==5 && !memcmp(b,"other",5) && !file_close(client,other));
    }
    if (held) { if(win32)close_handle(reader);else CHECK(!file_close(client,(int)reader)); }
    px_release(client->cwd);client->cwd=0;storage_destroy(store);fake_reset(&disk[0]);
}
static void long_name_recovery(bool win32,bool held)
{
    prepare_names(false,true);CHECK(!files_attach(&store->vfs,&space));
    client->cwd=space->root;px_retain(client->cwd);
    struct fat_volume *v=&store->volumes[3].fat;v->strict_names=true;
    struct vfs_table legacy;CHECK(!vfs_table_init(&store->vfs,&legacy,3));
    int lh=vfs_open(&legacy,"D:/Long Recovery File.bin",VFS_READ,VFS_DENY_NONE,0);CHECK(lh>=0);
    struct vfs_node *ln=legacy.handles[lh]->node;
    struct px_node *cached;uint32_t reader;
    if(win32) {
        struct ciuki_w32_file_args a=open_request("D:\\Long Recovery File.bin",0x80000000u,3,3);CHECK(a.result && !a.error);
        reader=a.result;cached=w32_lookup(client_thread,reader,W32_OBJ_FILE)->u.file.description->node;
        if(!held)close_handle(reader);
    } else {
        int h=file_open(client,"/mnt/d/Long Recovery File.bin",O_RDONLY,0);CHECK(h>=0);
        reader=(uint32_t)h;cached=file_fd(client,h)->node;if(!held)CHECK(!file_close(client,h));
    }
    CHECK(cached->entry.first==3 && cached->entry.lfn_count==2);
    uint32_t first=cached->entry.lfn_index,index=cached->entry.index;
    CHECK(first==v->spc*16u-1 && index==first+2);
    settle(3);
    CHECK(!cached->entry.first && !ln->entry.first);
    CHECK(!strcmp(cached->entry.name,"Long Recovery File.bin") && !strcmp(ln->entry.name,cached->entry.name));
    CHECK(cached->entry.lfn_count==2 && cached->entry.lfn_index==first && cached->entry.index==index);
    CHECK(ln->entry.lfn_count==2 && ln->entry.lfn_index==first && ln->entry.index==index);
    CHECK(!vfs_close(&legacy,lh));vfs_table_destroy(&legacy);
    if(held) { if(win32)close_handle(reader);else CHECK(!file_close(client,(int)reader)); }
    if(win32) CHECK(!path_request("D:\\Long Recovery File.bin",W32_F_DELETE));
    else {
        vfs_lock(&store->vfs,0);CHECK(!px_remove_locked(space,client->cwd,"/mnt/d/Long Recovery File.bin",false));vfs_unlock(&store->vfs);
    }
    uint32_t cursor=0;struct fat_entry e;
    CHECK(fat_next(v,v->root,&cursor,&e)==-FS_ENOENT);
    CHECK(!v->lfn_orphans && !v->lfn_invalid && !v->lfn_bad_checksum);
    px_release(client->cwd);client->cwd=0;storage_destroy(store);fake_reset(&disk[0]);
}
static void delete_cwd(bool ntfs,bool root)
{
    prepare(false);CHECK(!files_attach(&store->vfs,&space));client->cwd=space->root;px_retain(client->cwd);
    settle(3);unsigned d=ntfs ? 4 : 3;
    const char *path=ntfs ? "/mnt/e" : root ? "/mnt/d" : "/mnt/d/Subdir";
    if (!ntfs && !root) { vfs_lock(&store->vfs,0);CHECK(!px_mkdir_locked(space,client->cwd,path,0777));vfs_unlock(&store->vfs); }
    CHECK(!px_chdir(client,path) && !space->descriptions);
    struct px_node *cwd=client->cwd;CHECK(cwd->ro || cwd->volume);
    struct storage_caller admin={.pid=77,.administrator=true};
    struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
    CHECK(!storage_disk_control(store,0,&admin,DISK_PARTITION_ACQUIRE,&info,sizeof(info)));
    uint8_t before[512],b[512];CHECK(!fake_raw_read(&disk[0],0,b));memcpy(before,b,512);memset(b+446+(ntfs?2:1)*16,0,16);
    unsigned writes=disk[0].writes;uint32_t generation=store->vfs.generation[d];
    CHECK(storage_disk_io(store,0,&admin,true,0,b,512)==-EBUSY && disk[0].writes==writes);
    CHECK(store->vfs.generation[d]==generation && vfs_drive_present(&store->vfs,d));
    CHECK(!fake_raw_read(&disk[0],0,b) && !memcmp(before,b,512));
    struct ciuki_disk_request q={.version=CIUKI_DISK_VERSION,.size=sizeof(q)};
    CHECK(!storage_disk_control(store,0,&admin,DISK_LEASE_RELEASE,&q,sizeof(q)));
    CHECK(!px_chdir(client,"/"));px_release(client->cwd);client->cwd=0;
    storage_destroy(store);fake_reset(&disk[0]);
}
static void deferred_services(bool paging)
{
    performance.vm=paging ? 0 : 2;
    prepare(true);CHECK(!storage_enable_write(store,2));
    storage_boot_services_start(store,true,true);
    struct bootlog_stats before,after;bootlog_snapshot(&before);
    CHECK(store->bootlog_pending && store->pagefile_pending && !before.active && !storage_pagefile());
    settle(2);
    bootlog_snapshot(&after);CHECK(!after.active && !storage_pagefile());
    CHECK(store->bootlog_pending && store->pagefile_pending);
    storage_boot_services_service(store);
    bootlog_snapshot(&after);
    CHECK(!store->bootlog_pending && !store->pagefile_pending && after.active && after.qualification_sequence);
    struct pagefile *pf=storage_pagefile();
    if(paging) {
        CHECK(pf && pf->volume==&store->volumes[2].fat);
        uint32_t existing;CHECK(!pagefile_backend.open(pf,&existing));CHECK(!existing && pf->open);
        pagefile_backend.close(pf);
    } else CHECK(!pf);
    for (unsigned i=0;i<3;i++) { (void)storage_census_service(store,fs_now_ms());storage_boot_services_service(store); }
    bootlog_snapshot(&before);CHECK(after.storage_calls==before.storage_calls);
    CHECK(!bootlog_shutdown());bootlog_reset();storage_destroy(store);fake_reset(&disk[0]);
}
/* CP-19 boot placement must retain a request for a data volume's census,
 * and cannot substitute C: after an absent or removable selection. */
static void selected_pagefile(unsigned kind)
{
    performance=system_perf_default();performance.vm=1;performance.min_kib=4;performance.max_kib=21;
    performance.swap_drive=kind==1 ? 25 : 3;
    prepare(false);CHECK(!storage_enable_write(store,2) && !store->volumes[2].fat.readonly);
    if(kind==2)store->volumes[3].removable=true;
    storage_boot_services_start(store,true,true);
    struct bootlog_stats log;bootlog_snapshot(&log);CHECK(log.active && !store->bootlog_pending);
    if(!kind) {
        CHECK(store->pagefile_pending && !storage_pagefile() && store->volumes[3].write_requested);
        storage_boot_services_service(store);CHECK(store->pagefile_pending && !storage_pagefile());
        settle(3);storage_boot_services_service(store);
        struct pagefile *pf=storage_pagefile();
        CHECK(!store->pagefile_pending && pf && pf->drive==3 && pf->volume==&store->volumes[3].fat);
        CHECK(!strcmp(pf->path,"D:/PAGEFILE.SWP") && storage_volume_pagefile(store,&store->volumes[3].fat));
        uint32_t existing;CHECK(!pagefile_backend.open(pf,&existing) && !existing);
        struct pager_map map;CHECK(!pagefile_backend.grow(pf,0,&map));
        unsigned pages=0;for(unsigned i=0;i<map.runs;i++)pages+=map.run[i].count;CHECK(pages==1);
        CHECK(!pagefile_backend.grow(pf,1,&map));pages=0;for(unsigned i=0;i<map.runs;i++)pages+=map.run[i].count;
        CHECK(pages==4 && pagefile_backend.grow(pf,2,&map)==-FS_ENOSPC);
        struct fat_entry entry;CHECK(!vfs_handle_stat(&pf->table,pf->handle,&entry,0) && entry.size==20480);
        pagefile_backend.close(pf);
    } else CHECK(!store->pagefile_pending && !storage_pagefile());
    CHECK(!bootlog_shutdown());bootlog_reset();storage_destroy(store);fake_reset(&disk[0]);performance=system_perf_default();
    puts(kind==0 ? "PASS selected D: waits for census, independent log activates, exact KiB pagefile binds once" :
        kind==1 ? "PASS absent Z: has no paging fallback" : "PASS removable D: refused with no paging fallback");
}
int main(int argc,char **argv)
{
    CHECK(argc==2 || (argc==3 && !strcmp(argv[2],"--control-performance")));performance=system_perf_default();ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);
    controller.state=T_RUNNING;g_current=&controller;proc_init();
    CHECK(!fake_open(&disk[0],argv[1]));disk[0].undo_enabled=true;
    client_thread=make_process(proc_supervisor(),&client);g_current=client_thread->task;g_current->state=T_RUNNING;
    struct w32_process w32_state={0};client->w32=&w32_state;client->cwd_retain=px_retain;client->cwd_release=px_release;
    selected_pagefile(0);selected_pagefile(1);selected_pagefile(2);
    if(argc==2) {
    recovery(false,false);recovery(true,false);recovery(false,true);recovery(true,true);
    long_name_recovery(false,false);long_name_recovery(true,false);long_name_recovery(false,true);long_name_recovery(true,true);
    delete_cwd(false,false);delete_cwd(false,true);delete_cwd(true,true);deferred_services(true);deferred_services(false);
    }
    client->w32=0;all_closed();stop_collect(client);fake_close(&disk[0]);
    CHECK(!pages_used && !fs_host_memory_live());free(ram);
    if(argc==3) { puts("PASS Control Panel selected-drive boot services and balanced process/storage cleanup");return 0; }
    puts("PASS recovery through native and Win32 cached files: reclaimed cluster reused without corrupting other file; long names and LFN slots retained across recovery then deleted without orphans (held/closed native, Win32 and legacy caches); FAT/NTFS native CWD-only deletion refusal; production boot log and pagefile backend activate exactly once after C: recovery");return 0;
}
