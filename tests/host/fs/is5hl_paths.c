/* IS5 destination/copy contract over production Win32/native/FAT/cache.
 * Authored fixtures only; no installer or game payload.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <ciuki/blkpart.h>
#include <time.h>
/* One physical device with two offset FAT32 partitions. Backing sectors
 * come from independent fake disks; no full disk/image copy is made. */
static struct blkdev physical;
static struct blkpart partitions[2];
static int partition_io(uint64_t lba,uint32_t count,void *data,bool write) {
    CHECK(lba>=2048); lba-=2048;
    unsigned i=lba>=disk[0].dev.capacity ? 1 : 0;
    if (i) lba-=disk[0].dev.capacity;
    CHECK(lba<disk[i].dev.capacity && count<=disk[i].dev.capacity-lba);
    return write ? disk[i].dev.write(&disk[i].dev,lba,count,data) : disk[i].dev.read(&disk[i].dev,lba,count,data);
}
static int physical_read(struct blkdev *dev,uint64_t lba,uint32_t n,void *data) {
    (void)dev; return partition_io(lba,n,data,false);
}
static int physical_write(struct blkdev *dev,uint64_t lba,uint32_t n,const void *data) {
    (void)dev; return partition_io(lba,n,(void *)data,true);
}
static int physical_flush(struct blkdev *dev) {
    (void)dev;
    int e=disk[0].dev.flush(&disk[0].dev); return e ? e : disk[1].dev.flush(&disk[1].dev);
}
static void refresh_partition(void *ctx,struct blkdev *dev) {
    (void)ctx;
    for (unsigned i=0;i<2;i++) if (dev==&partitions[i].block) (void)blkpart_device(&partitions[i]);
}
static bool partition_current(void *ctx,struct blkdev *dev) {
    (void)ctx;
    return !physical.quarantined && dev->media_generation==physical.media_generation;
}
static uint32_t barriers, transactions, lookups;
void cache_barrier_observer(uint32_t ms,uint64_t bytes,int error) {
    (void)ms; (void)bytes; (void)error; barriers++;
}
void w32_cost_observer(const char *line) {
    if (!strstr(line,"-cost-cache ")) return;
    const char *p=strstr(line," lookups="); CHECK(p); lookups+=(uint32_t)strtoul(p+9,0,10);
    p=strstr(line," tx="); CHECK(p); transactions+=(uint32_t)strtoul(p+4,0,10);
}
static struct ciuki_w32_file_args request(const char *name,struct ciuki_w32_file_args a) {
    if (name) { put_path(USER,name); a.path=USER; }
    CHECK(!w32_file_call(client_thread,&a)); return a;
}
static void fullpath(const char *name,unsigned flags,const char *expected) {
    struct ciuki_w32_file_args a=request(name,(struct ciuki_w32_file_args){.action=W32_F_FULLPATH,
        .flags=flags,.buffer=USER2,.bytes=FS_PATH_BYTES});
    char text[FS_PATH_BYTES]; CHECK(!a.error && !ua_read(client->memory,text,USER2,a.result));
    CHECK(!strcmp(text,expected));
}
static void destination(char drive) {
    char top[80],nested[100],missing[100],alias[100];
    snprintf(top,sizeof(top),"%c:\\Giochi lunghi",drive);
    snprintf(nested,sizeof(nested),"%s\\Half-Life",top);
    snprintf(missing,sizeof(missing),"%c:\\MISSING\\Half-Life",drive);
    CHECK(path_request(missing,W32_F_MKDIR)==3);
    CHECK(!path_request(top,W32_F_MKDIR));
    CHECK(!path_request(nested,W32_F_MKDIR));
    CHECK(path_request(nested,W32_F_MKDIR)==183);
    CHECK(!path_request(nested,W32_F_CHDIR));
    snprintf(alias,sizeof(alias),"%c:\\GIOCHI~1\\HALF-L~1",drive);
    fullpath(nested,1,alias);
    CHECK(!path_request(alias,W32_F_CHDIR));
    fullpath(".",2,nested);
    CHECK(path_request(missing,W32_F_CHDIR)==3);
    /* A typed non-existent destination must not report space successfully. */
    struct ciuki_w32_file_args a=request(missing,(struct ciuki_w32_file_args){.action=W32_F_DISK,
        .flags=W32_DISK_DIRECTORY,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_disk_info)});
    CHECK(a.error==3);
    a=request(nested,(struct ciuki_w32_file_args){.action=W32_F_DISK,.flags=W32_DISK_DIRECTORY,
        .buffer=USER2,.bytes=sizeof(struct ciuki_w32_disk_info)});
    struct ciuki_w32_disk_info info;
    CHECK(!a.error && !ua_read(client->memory,&info,USER2,sizeof(info)));
    CHECK((info.drives&0x14)==0x14 && info.type==3 && !strcmp(info.filesystem,"FAT32"));
    struct fat_volume *vol=&volumes[drive=='C' ? 0 : 1];
    CHECK(info.cluster_bytes==vol->spc*512u && info.sector_bytes==512);
    CHECK((((uint64_t)info.free_high<<32)|info.free_low)==(uint64_t)vol->free_clusters*info.cluster_bytes);
    CHECK((((uint64_t)info.total_high<<32)|info.total_low)==(uint64_t)vol->clusters*info.cluster_bytes);
    char root[4]={drive,':','\\',0};
    CHECK(!path_request(root,W32_F_CHDIR));
    a=request(0,(struct ciuki_w32_file_args){.action=W32_F_DISK,.buffer=USER2,.bytes=sizeof(info)});
    CHECK(!a.error && !ua_read(client->memory,&info,USER2,sizeof(info)) && info.serial==vol->volume_serial);
}
static void copy_loop(uint32_t user,char drive) {
    uint8_t data[4096]; memset(data,drive,sizeof(data));
    CHECK(!ua_write(client->memory,user,data,sizeof(data)));
    for (unsigned file=0;file<8;file++) {
        char name[128]; snprintf(name,sizeof(name),"%c:\\Giochi lunghi\\Half-Life\\FILE%u.DAT",drive,file);
        struct ciuki_w32_file_args a=open_request(name,0xc0000000u,3,1); CHECK(!a.error);
        uint32_t h=a.result;
        transactions=lookups=barriers=0;
        uint32_t before=fs_now_ms();
        for (unsigned i=0;i<16;i++) {
            a=request(0,(struct ciuki_w32_file_args){.action=W32_F_WRITE,.handle=h,.buffer=user,.bytes=sizeof(data)});
            CHECK(!a.error && a.result==sizeof(data));
        }
        /* Ordinary small writes acknowledge acceptance; no per-write barrier. */
        CHECK(!barriers && transactions==16);
        printf("IS5COPY drive=%c file=%u bytes=65536 cache_lookups=%u fat_tx=%u write_barriers=%u elapsed_ms=%u\n",
            drive,file,lookups,transactions,barriers,fs_now_ms()-before);
        a=request(0,(struct ciuki_w32_file_args){.action=W32_F_FLUSH,.handle=h}); CHECK(!a.error);
        a=request(0,(struct ciuki_w32_file_args){.action=W32_F_SEEK,.handle=h}); CHECK(!a.error);
        for (unsigned i=0;i<16;i++) {
            a=request(0,(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=h,.buffer=user,.bytes=sizeof(data)});
            CHECK(!a.error && a.result==sizeof(data));
            uint8_t actual[4096]; CHECK(!ua_read(client->memory,actual,user,sizeof(actual)) && !memcmp(actual,data,sizeof(data)));
        }
        close_handle(h);
        /* Repeat the same destination probes; cache hits still reauthorize. */
        char parent[80]; snprintf(parent,sizeof(parent),"%c:\\Giochi lunghi\\Half-Life",drive);
        CHECK(path_request(parent,W32_F_MKDIR)==183);
        transactions=lookups=0;
        CHECK(path_request(parent,W32_F_MKDIR)==183);
        CHECK(!transactions && !lookups);
    }
}
int main(int argc,char **argv) {
    CHECK(argc==3); setvbuf(stdout,0,_IONBF,0);
    ram=calloc(HOST_PAGES,PAGE_SIZE); CHECK(ram); controller.state=T_RUNNING; g_current=&controller; proc_init();
    CHECK(!cache_init(&cache,8u*1024u*1024u)); vfs_init(&vfs);
    for (unsigned i=0;i<2;i++) { CHECK(!fake_open(&disk[i],argv[1+i])); disk[i].undo_enabled=true; }
    physical=(struct blkdev){.read=physical_read,.write=physical_write,.flush=physical_flush,
        .capacity=2048+disk[0].dev.capacity+disk[1].dev.capacity,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    for (unsigned i=0;i<2;i++) {
        struct partition part={.start=2048+i*disk[0].dev.capacity,.count=disk[i].dev.capacity};
        CHECK(!blkpart_init(&partitions[i],&physical,&part));
        CHECK(!fat_mount(&volumes[i],&cache,blkpart_device(&partitions[i]),0,part.count,true) && volumes[i].type==32);
        CHECK(!vfs_attach(&vfs,2+i*2,&volumes[i]));
    }
    cache.refresh=refresh_partition;
    cache.lookup_current=partition_current;
    CHECK(!files_attach(&vfs,&space));
    client_thread=make_process(proc_supervisor(),&client); g_current=client_thread->task; g_current->state=T_RUNNING;
    static struct w32_process state; client->w32=&state;
    client->cwd=space->root; px_retain(client->cwd); client->cwd_retain=px_retain; client->cwd_release=px_release;
    struct ciuki_mmap_args map={.size=sizeof(map),.length=4096,.prot=PROT_READ|PROT_WRITE,
        .flags=MAP_PRIVATE|MAP_ANONYMOUS,.fd=-1};
    uint32_t user=(uint32_t)ua_mmap(client->memory,&map); CHECK((int32_t)user>0);
    struct vfs_request req={.deadline=UINT64_MAX,.now=win32_file_now,.pause=win32_file_pause,.site="win32",.operation="is5"};
    struct fs_request_scope scope; fs_request_enter(&scope,&req);
    destination('C'); destination('E');
    CHECK(!path_request("E:\\Giochi lunghi\\Half-Life",W32_F_CHDIR));
    CHECK(!path_request("C:\\Giochi lunghi\\Half-Life",W32_F_CHDIR));
    fullpath("E:",0,"E:\\Giochi lunghi\\Half-Life");
    CHECK(!path_request("E:",W32_F_CHDIR));
    fullpath("C:",0,"C:\\Giochi lunghi\\Half-Life");
    copy_loop(user,'C'); copy_loop(user,'E');
    struct ciuki_w32_file_args isolated=open_request("C:\\Giochi lunghi\\Half-Life\\FILE1.DAT",0x80000000u,3,3);
    CHECK(!isolated.error);
    struct ciuki_w32_file_args one=request(0,(struct ciuki_w32_file_args){.action=W32_F_READ,.handle=isolated.result,.buffer=user,.bytes=1});
    uint8_t byte; CHECK(!one.error && one.result==1 && !ua_read(client->memory,&byte,user,1) && byte=='C');
    close_handle(isolated.result);
    /* Removed/reused names and raw invalidation must never hit stale hints. */
    CHECK(!path_request("C:\\Giochi lunghi\\Half-Life\\FILE0.DAT",W32_F_DELETE));
    struct ciuki_w32_file_args gone=request("C:\\Giochi lunghi\\Half-Life\\FILE0.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(gone.error==2);
    vfs_lock(&vfs,0); vfs_chain_forget(&vfs,&volumes[0]); vfs_unlock(&vfs);
    transactions=0;
    CHECK(path_request("C:\\Giochi lunghi\\Half-Life",W32_F_MKDIR)==183);
    CHECK(transactions);
    transactions=0;
    CHECK(path_request("C:\\Giochi lunghi\\Half-Life",W32_F_MKDIR)==183 && !transactions);
    cache_invalidate(&cache,blkpart_device(&partitions[0]),false);
    transactions=0;
    CHECK(path_request("C:\\Giochi lunghi\\Half-Life",W32_F_MKDIR)==183 && transactions);
    /* A valid raw LFN/SFN edit also must not re-cache the retained node's old
     * name after resolving the new one. Restore the exact original bytes. */
    struct px_path located; vfs_lock(&vfs,0);
    CHECK(!px_resolve_locked(space,space->root,"/Giochi lunghi/Half-Life/FILE1.DAT",false,&located));
    struct fat_entry raw=located.node->entry; vfs_unlock(&vfs);
    CHECK(raw.lfn_count==1 && raw.index<volumes[0].spc*16u && raw.lfn_index/16u==raw.index/16u);
    uint64_t sector=volumes[0].start+volumes[0].data_sector+(uint64_t)(raw.parent-2)*volumes[0].spc+raw.index/16u;
    uint8_t saved[512],edited[512];
    CHECK(!cache_read(&cache,blkpart_device(&partitions[0]),sector,saved));
    memcpy(edited,saved,512);
    uint8_t *short_entry=edited+(raw.index%16)*32;
    uint8_t *long_entry=edited+(raw.lfn_index%16)*32;
    memcpy(short_entry,"FILEX   DAT",11);
    uint8_t checksum=0;
    for (unsigned i=0;i<11;i++) checksum=(uint8_t)(((checksum&1u)<<7)+(checksum>>1)+short_entry[i]);
    fs_wr16(long_entry+9,'X'); long_entry[13]=checksum;
    CHECK(!cache_write(&cache,blkpart_device(&partitions[0]),sector,edited));
    struct ciuki_w32_file_args renamed=request("C:\\Giochi lunghi\\Half-Life\\FILEX.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(!renamed.error);
    struct ciuki_w32_file_args old=request("C:\\Giochi lunghi\\Half-Life\\FILE1.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(old.error==2);
    CHECK(!cache_write(&cache,blkpart_device(&partitions[0]),sector,saved));
    /* A hot hint must refresh the partition's parent before trusting its
     * old scalar health flags. Test on a fresh read-only E: session after
     * its normal writable checks: a device fault permanently revokes writes
     * in a writable session, including a later attempt at clean unmount. */
    CHECK(!vfs_detach(&vfs,4));
    CHECK(!fat_mount(&volumes[1],&cache,blkpart_device(&partitions[1]),0,partitions[1].block.capacity,false));
    CHECK(!vfs_attach(&vfs,4,&volumes[1]) && volumes[1].readonly && !volumes[1].writable_session);
    struct ciuki_w32_file_args available=request("E:\\Giochi lunghi\\Half-Life\\FILE1.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(!available.error);
    unsigned reads=disk[1].reads;
    physical.quarantined=true;
    struct ciuki_w32_file_args unavailable=request("E:\\Giochi lunghi\\Half-Life\\FILE1.DAT",
        (struct ciuki_w32_file_args){.action=W32_F_STAT,.buffer=USER2,.bytes=sizeof(struct ciuki_w32_file_info)});
    CHECK(unavailable.error==1117 && disk[1].reads==reads);
    physical.quarantined=false;
    CHECK(!blkpart_device(&partitions[0])->quarantined && !blkpart_device(&partitions[1])->quarantined);
    puts("PASS IS5 cache hints: raw invalidation and parent quarantine fenced without device reads");
    fs_request_leave(&scope); CHECK(!ua_munmap(client->memory,user,4096));
    for (unsigned d=0;d<26;d++) if (state.drive_cwd[d]) px_release(state.drive_cwd[d]);
    client->w32=0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs,2) && !vfs_detach(&vfs,4)); vfs_destroy(&vfs); cache_destroy(&cache);
    /* Leave the actual installed trees for Python's independent fsck;
     * fake_reset would restore the empty formatting baseline first. */
    for (unsigned i=0;i<2;i++) { CHECK(!disk[i].pending_count); fake_close(&disk[i]); }
    CHECK(!pages_used); free(ram);
    puts("PASS IS5 C:/E: FAT32 nested destinations, 8.3 aliases, per-drive cwd, volume identity/space, buffered copy, warm resolution and invalidation");
    return 0;
}
