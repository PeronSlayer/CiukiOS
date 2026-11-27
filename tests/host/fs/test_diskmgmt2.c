/* Large sparse file-backed FAT32 volumes through the real editor/formatter.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
extern ssize_t pread(int,void *,size_t,off_t);
extern ssize_t pwrite(int,const void *,size_t,off_t);
extern off_t lseek(int,off_t,int);
extern int close(int);
extern int fsync(int);
extern int open(const char *,int,...);
#include <ciuki/storage.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#include "../../../apps/systools/diskmgmt.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"diskmgmt2:%d: %s\n",__LINE__,#x);exit(1); } } while(0)
#define OK(x) CHECK((x)==0)
#define START 1048576u
struct ciuki_boot_info g_boot;
const uint8_t disk_stub_mbr_code[440]={1},disk_canonical_mbr_code[440]={2};
void klog(const char *fmt,...) { (void)fmt; }
static struct storage *s;
static struct storage_caller admin={.pid=77,.administrator=true};
static struct blkdev dev;
static int fd;
static uint64_t reads,writes;
static bool fail_attach;
static unsigned namespace_events;
void vfs_namespace_changed(void) { namespace_events++; }
static int read_blocks(struct blkdev *d,uint64_t l,uint32_t n,void *b)
{
    int e=blkdev_range(d,l,n);if(e)return e;
    reads+=n;return pread(fd,b,(size_t)n*512,(off_t)(l*512))==(ssize_t)n*512 ? 0 : -FS_EIO;
}
static int write_blocks(struct blkdev *d,uint64_t l,uint32_t n,const void *b)
{
    int e=blkdev_range(d,l,n);if(e)return e;
    CHECK(!l || l>=START); /* no system-partition writes */
    writes+=n;return pwrite(fd,b,(size_t)n*512,(off_t)(l*512))==(ssize_t)n*512 ? 0 : -FS_EIO;
}
static int flush_blocks(struct blkdev *d) { (void)d;return fsync(fd) ? -FS_EIO : 0; }
static int backend_open(void *ctx,unsigned disk,bool write)
{ (void)ctx;(void)write;return disk ? -ENXIO : storage_disk_open(s,0,&admin); }
static void backend_close(void *ctx,int h) { (void)ctx;(void)h; }
static int backend_read(void *ctx,int h,void *b,uint32_t n,uint64_t l)
{ (void)ctx;(void)h;return storage_disk_io(s,0,&admin,false,l,b,n); }
static int backend_write(void *ctx,int h,const void *b,uint32_t n,uint64_t l)
{ (void)ctx;(void)h;return storage_disk_io(s,0,&admin,true,l,(void *)b,n); }
static int backend_control(void *ctx,int h,uint32_t op,void *b,uint32_t n)
{
    (void)ctx;(void)h;
    if (op==DISK_PARTITION_RESCAN && fail_attach) { fail_attach=false;return -EIO; }
    return storage_disk_control(s,0,&admin,op,b,n);
}
static const struct disk_backend backend={.open=backend_open,.close=backend_close,.pread=backend_read,.pwrite=backend_write,.devctl=backend_control};
const struct disk_backend *disk_native_backend(void) { return &backend; }
static void start(const char *path)
{
    fd=open(path,O_RDWR);CHECK(fd>=0);
    off_t end=lseek(fd,0,SEEK_END);CHECK(end>0);
    dev=(struct blkdev){.capacity=(uint64_t)end/512,.sector_size=512,.read=read_blocks,
        .write=write_blocks,.flush=flush_blocks,.write_cache_state=BLKDEV_CACHE_DISABLED};
    s=storage_get();OK(storage_setup(s,0));OK(storage_add_disk(s,0,&dev));CHECK(s->vfs.volumes[2]);
    disk_set_backend(&backend);
}
static void stop(void) { storage_destroy(s);OK(close(fd)); }
static void settle(unsigned drive)
{
    struct storage_volume *v=&s->volumes[drive];
    OK(storage_enable_write(s,drive));
    for (unsigned i=0;v->fat.census && i<100000;i++) {
        uint64_t before=reads;
        v->census_next_ms=0; (void)storage_census_service(s,fs_now_ms());
        CHECK(reads-before<=128);
    }
    CHECK(!v->fat.census && !v->fat.mount_pending && v->fat.scan_complete && !v->fat.readonly);
}
static void geometry(const char *path)
{
    static const struct { uint32_t sectors;unsigned spc; } cases[]={
        {66640,1},
        {532479,1},{532480,1},{532481,8},
        {1048575,8},{1048576,8},{1048577,8},
        {16777215,8},{16777216,8},{16777217,16},
        {33554431,16},{33554432,16},{33554433,32},
        {67108863,32},{67108864,32},{67108865,64},
        {123996848,64}
    };
    start(path);
    struct pt_table *t=malloc(sizeof(*t));CHECK(t);
    for (unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        OK(pt_read(0,t));t->large=true;
        OK(pt_create(t,PT_PRIMARY,START,cases[i].sectors));OK(pt_commit(t));
        OK(pt_read(0,t));OK(pt_format(t,START,cases[i].sectors,32,CIUKI_FORMAT_QUICK,"GAMES"));
        uint8_t b[512],root[512],backup[512];OK(read_blocks(&dev,START,1,b));
        CHECK(b[13]==cases[i].spc && !memcmp(b+71,"GAMES      ",11));
        uint32_t fat=fs_rd32(b+36),data=fs_rd16(b+14)+b[16]*fat;
        uint32_t clusters=(cases[i].sectors-data)/b[13];
        CHECK(clusters>=65541 && clusters<=0x0fffffed && (uint64_t)fat*128>=clusters+2);
        OK(read_blocks(&dev,START+data,1,root));CHECK(root[11]==8 && !memcmp(root,"GAMES      ",11));
        OK(read_blocks(&dev,START+6,1,backup));CHECK(!memcmp(b,backup,512));
        printf("PASS default geometry sectors=%u cluster_bytes=%u clusters=%u fat_bytes=%u\n",cases[i].sectors,b[13]*512,clusters,fat*512);
        if (i+1==sizeof(cases)/sizeof(cases[0])) break; /* leave the trial-sized result */
        OK(pt_read(0,t));OK(pt_delete(t,2));OK(pt_commit(t));
    }
    /* Keep system C: mounted throughout; the new letter skips optical D:. */
    s->vfs.slot_type[3]=VFS_SLOT_OPTICAL;
    unsigned notified=namespace_events;
    char letter=0;OK(pt_rescan_target(0,START,123996848,&letter));
    CHECK(letter=='E' && s->vfs.volumes[4] && namespace_events>notified);
    CHECK(storage_media_fixed_generation(s,4)==s->vfs.generation[4] && storage_media_fixed_generation(s,4));
    settle(4);
    struct vfs_table handles;OK(vfs_table_init(&s->vfs,&handles,4));
    int file=vfs_open(&handles,"E:/DATA.BIN",VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0);CHECK(file>=0);
    uint8_t payload[32769];memset(payload,0x5a,sizeof(payload));size_t done=0;
    OK(vfs_write(&handles,file,payload,sizeof(payload),&done));CHECK(done==sizeof(payload));
    OK(pt_read(0,t));OK(pt_delete(t,2));CHECK(pt_commit(t)<0 && s->vfs.volumes[4]);
    OK(vfs_close(&handles,file));vfs_table_destroy(&handles);
    OK(fat_commit(&s->volumes[4].fat));
    struct dm_request q={.op=DM_DELETE,.region={.disk=0,.number=2,.start=START,.sectors=123996848,.mounted=1}};
    OK(pt_read(0,t));q.identity=t->id;int restart=0;
    notified=namespace_events;
    OK(dm_execute(&q,1,&letter,&restart));
    CHECK(!restart && !s->vfs.volumes[4] && !s->volumes[4].present && s->vfs.volumes[2] && namespace_events>notified);
    CHECK(!storage_media_fixed_generation(s,4));
    q=(struct dm_request){.op=DM_CREATE,.region={.disk=0,.start=START,.sectors=123996848,.free=1},.kind=PT_PRIMARY,.sectors=123996848};
    OK(pt_read(0,t));q.identity=t->id;OK(dm_execute(&q,1,&letter,&restart));
    q=(struct dm_request){.op=DM_FORMAT,.region={.disk=0,.number=2,.start=START,.sectors=123996848},.flags=CIUKI_FORMAT_QUICK,.label="New Games"};
    OK(pt_read(0,t));q.identity=t->id;fail_attach=true;
    CHECK(dm_execute(&q,1,&letter,&restart)<0 && !s->vfs.volumes[4]);
    OK(pt_rescan_target(0,START,123996848,&letter));
    CHECK(letter=='E' && s->volumes[4].fat.mount_pending && s->volumes[4].fat.readonly);
    settle(4);OK(vfs_detach(&s->vfs,4));
    OK(pt_read(0,t));q.identity=t->id;OK(dm_execute(&q,1,&letter,&restart));
    CHECK(letter=='E' && !restart && s->vfs.volumes[2] && !s->volumes[4].fat.readonly && !s->volumes[4].fat.mount_pending);
    CHECK(!strcmp(s->volumes[4].fat.volume_label,"NEW GAMES"));
    settle(4);OK(vfs_detach(&s->vfs,4));
    printf("PASS system-disk live create/format/attach immediately writable, failed attachment discards lease-local format proof, open-file delete refusal, idle delete/detach, letter reuse, no restart; system data writes=0\n");
    /* A geometry below the FAT32 minimum is rejected before any writes. */
    OK(pt_read(0,t));OK(pt_delete(t,2));OK(pt_commit(t));
    for (unsigned sectors=66600;sectors<=66601;sectors++) {
        OK(pt_read(0,t));OK(pt_create(t,PT_PRIMARY,START,sectors));OK(pt_commit(t));OK(pt_read(0,t));
        uint64_t before=writes;CHECK(pt_format(t,START,sectors,32,CIUKI_FORMAT_QUICK,"BAD")<0 && writes==before);
        OK(pt_delete(t,2));OK(pt_commit(t));
    }
    /* Restore the independently checked large partition, also prove empty labels. */
    OK(pt_read(0,t));t->large=true;OK(pt_create(t,PT_PRIMARY,START,123996848));OK(pt_commit(t));OK(pt_read(0,t));
    OK(pt_format(t,START,123996848,32,CIUKI_FORMAT_QUICK,""));
    uint8_t b[512];OK(read_blocks(&dev,START,1,b));CHECK(!memcmp(b+71,"NO NAME    ",11));
    uint32_t root=fs_rd16(b+14)+2*fs_rd32(b+36);OK(read_blocks(&dev,START+root,1,b));CHECK(!b[0]);
    OK(pt_read(0,t));OK(pt_format(t,START,123996848,32,CIUKI_FORMAT_QUICK,"NEW GAMES"));
    free(t);stop();
}
static void trial(const char *path)
{
    start(path);CHECK(s->vfs.volumes[3]);stop();
    for (unsigned mode=0;mode<5;mode++) {
        fd=open(path,O_RDWR);CHECK(fd>=0);uint8_t b[512];
        CHECK(pread(fd,b,512,(off_t)(START+1)*512)==512);
        uint32_t count=122059364;
        fs_wr32(b,mode==3 ? 0 : 0x41615252);fs_wr32(b+488,mode==1 ? 0xffffffffu : mode==2 ? count+1 : count-1);
        fs_wr32(b+492,mode==4 ? count+2 : 12345);
        CHECK(pwrite(fd,b,512,(off_t)(START+1)*512)==512);OK(close(fd));
        reads=writes=0;uint32_t began=fs_now_ms();start(path);uint32_t ms=fs_now_ms()-began;
        struct storage_volume *v=&s->volumes[3];
        CHECK(ms<1000 && reads<4096 && !writes && v->fat.clusters==count && v->fat.mount_pending && v->fat.readonly);
        CHECK(v->fat.next_free==(mode==3 || mode==4 ? 2u : 12345u));
        CHECK(v->fat.free_unknown==(mode>=1 && mode<=3));
        if (!v->fat.free_unknown) CHECK(v->fat.free_clusters==count-1);
        uint64_t before=reads;v->census_next_ms=0;(void)storage_census_service(s,fs_now_ms());
        CHECK(reads-before<=128 && v->fat.mount_pending && !writes);
        CHECK(fat_enable_write(&v->fat)==-FS_EAGAIN && !writes);
        printf("PASS trial mount mode=%u clusters=%u elapsed_ms=%u header_sectors=%llu worker_sectors=%llu writes=%llu\n",mode,count,ms,(unsigned long long)before,(unsigned long long)(reads-before),(unsigned long long)writes);
        if (mode==1) { settle(3);CHECK(v->fat.free_clusters==count-1);OK(vfs_detach(&s->vfs,3)); }
        stop();
    }
}
int main(int argc,char **argv)
{
    CHECK(argc==3);setvbuf(stdout,NULL,_IOLBF,0);geometry(argv[1]);trial(argv[2]);return 0;
}
