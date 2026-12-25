/* fx-diskresize: the whole production path on the owner's trial layout (64 GB
 * sparse disk, C: 512 MiB at LBA 2048, D: from LBA 1048576 to the end):
 * Disk Management's model (dm_execute_resize) -> libdisk pt_resize ->
 * DISK_PARTITION_RESIZE in the real storage/editor (disklease.c) ->
 * storage_resize.c -> fs/fatresize.c + GNU parted's resizer; then a restart
 * (storage_destroy, storage_add_disks) runs the scheduled C: request before
 * mounting. Files written through the VFS before are read back after.
 * The Python driver (test_fatresize.py) checks the image with fsck.fat and
 * mtools afterwards.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdarg.h>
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
#include "../../../src/kernel/fs/fatresize.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"diskresize-stack:%d: %s\n",__LINE__,#x);exit(1); } } while(0)
#define OK(x) CHECK((x)==0)
struct ciuki_boot_info g_boot;
const uint8_t disk_stub_mbr_code[440]={1},disk_canonical_mbr_code[440]={2};
static char log_tail[16][200]; static unsigned log_count;
void klog(const char *fmt,...)
{
    va_list ap; va_start(ap,fmt); char line[200]; kvsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if (!strncmp(line,"[resize]",8)) { printf("  %s\n",line); snprintf(log_tail[log_count++%16],200,"%s",line); }
}
static struct storage *s;
static struct storage_caller admin={.pid=77,.administrator=true};
static struct blkdev dev;
static int fd;
void vfs_namespace_changed(void) {}
static int read_blocks(struct blkdev *d,uint64_t l,uint32_t n,void *b)
{ int e=blkdev_range(d,l,n);if(e)return e;return pread(fd,b,(size_t)n*512,(off_t)(l*512))==(ssize_t)n*512 ? 0 : -FS_EIO; }
static int write_blocks(struct blkdev *d,uint64_t l,uint32_t n,const void *b)
{ int e=blkdev_range(d,l,n);if(e)return e;return pwrite(fd,b,(size_t)n*512,(off_t)(l*512))==(ssize_t)n*512 ? 0 : -FS_EIO; }
static int flush_blocks(struct blkdev *d) { (void)d;return fsync(fd) ? -FS_EIO : 0; }
static int backend_open(void *ctx,unsigned disk,bool write)
{ (void)ctx;(void)write;return disk ? -ENXIO : storage_disk_open(s,0,&admin); }
static void backend_close(void *ctx,int h) { (void)ctx;(void)h; }
static int backend_read(void *ctx,int h,void *b,uint32_t n,uint64_t l)
{ (void)ctx;(void)h;return storage_disk_io(s,0,&admin,false,l,b,n); }
static int backend_write(void *ctx,int h,const void *b,uint32_t n,uint64_t l)
{ (void)ctx;(void)h;return storage_disk_io(s,0,&admin,true,l,(void *)b,n); }
static int backend_control(void *ctx,int h,uint32_t op,void *b,uint32_t n)
{ (void)ctx;(void)h;return storage_disk_control(s,0,&admin,op,b,n); }
static const struct disk_backend backend={.open=backend_open,.close=backend_close,.pread=backend_read,.pwrite=backend_write,.devctl=backend_control};
const struct disk_backend *disk_native_backend(void) { return &backend; }
static void settle(unsigned drive)
{
    struct storage_volume *v=&s->volumes[drive];
    OK(storage_enable_write(s,drive));
    for (unsigned i=0;v->fat.census && i<200000;i++) { v->census_next_ms=0;(void)storage_census_service(s,fs_now_ms()); }
    CHECK(!v->fat.census && !v->fat.mount_pending && !v->fat.readonly);
}
static void start(const char *path)
{
    fd=open(path,O_RDWR);CHECK(fd>=0);
    off_t end=lseek(fd,0,SEEK_END);CHECK(end>0);
    dev=(struct blkdev){.capacity=(uint64_t)end/512,.sector_size=512,.read=read_blocks,
        .write=write_blocks,.flush=flush_blocks,.write_cache_state=BLKDEV_CACHE_DISABLED};
    s=storage_get();OK(storage_setup(s,0));
    struct blkdev *disks[STORAGE_DISKS]={&dev};
    OK(storage_add_disks(s,disks));CHECK(s->vfs.volumes[2] && s->vfs.volumes[3]);
    disk_set_backend(&backend);
    settle(2);settle(3);
}
static void stop(void) { OK(storage_shutdown(s));storage_destroy(s);OK(close(fd)); }
static void put(const char *path,unsigned seed,size_t n)
{
    struct vfs_table t;OK(vfs_table_init(&s->vfs,&t,4));
    int f=vfs_open(&t,path,VFS_READ|VFS_WRITE|VFS_CREATE,VFS_DENY_NONE,0);CHECK(f>=0);
    uint8_t *b=malloc(n);CHECK(b);for(size_t i=0;i<n;i++)b[i]=(uint8_t)(i*seed+(i>>9));
    size_t done=0;OK(vfs_write(&t,f,b,n,&done));CHECK(done==n);OK(vfs_close(&t,f));vfs_table_destroy(&t);free(b);
}
static void get(const char *path,unsigned seed,size_t n)
{
    struct vfs_table t;OK(vfs_table_init(&s->vfs,&t,4));
    int f=vfs_open(&t,path,VFS_READ,VFS_DENY_NONE,0);CHECK(f>=0);
    uint8_t *b=malloc(n+1);CHECK(b);size_t done=0;OK(vfs_read(&t,f,b,n+1,&done));CHECK(done==n);
    for(size_t i=0;i<n;i++)CHECK(b[i]==(uint8_t)(i*seed+(i>>9)));
    OK(vfs_close(&t,f));vfs_table_destroy(&t);free(b);
}
static struct dm_request region(unsigned number,uint32_t start,uint32_t sectors,int system,int mounted)
{
    struct pt_table *t=malloc(sizeof(*t));CHECK(t);OK(pt_read(0,t));
    struct dm_request q={.op=DM_RESIZE,.region={.disk=0,.number=number,.start=start,.sectors=sectors,.filesystem=32,
        .system=system,.active=system,.mounted=mounted},.identity=t->id};
    free(t);return q;
}
int main(int argc,char **argv)
{
    CHECK(argc==2);setvbuf(stdout,NULL,_IOLBF,0);
    const char *path=argv[1];
    start(path);
    uint32_t total=(uint32_t)dev.capacity, d_start=1048576, d_count=total-d_start, moved=2097152;
    CHECK(s->volumes[3].part.start==d_start && s->volumes[3].part.block.capacity==d_count);
    put("D:/STACK.BIN",7,300000);put("C:/STACK.BIN",11,200000);
    OK(fat_commit(&s->volumes[3].fat));OK(fat_commit(&s->volumes[2].fat));
    /* QUERY on the mounted system volume: limits and the restart flag. */
    struct dm_resize_answer answer;int restart=0;
    struct dm_request q=region(1,2048,d_start-2048,1,1);q.op=DM_RESIZE_QUERY;
    OK(dm_execute_resize(&q,1,&answer,&restart));
    CHECK(answer.flags&CIUKI_RESIZE_RESTART);CHECK(answer.max_sectors==d_start-2048);CHECK(answer.fat_type==32);
    /* C: cannot grow yet (D: is in the way): the kernel refuses, nothing scheduled. */
    q=region(1,2048,d_start-2048,1,1);q.new_start=2048;q.sectors=moved-2048;
    CHECK(dm_execute_resize(&q,1,&answer,&restart)<0);CHECK(strstr(answer.reason,"overlaps"));
    uint32_t state=1;OK(fatresize_pending(&dev,&state,0,0));CHECK(!state);
    /* A data volume with an open file: scheduled, then withdrawn (same extent). */
    struct vfs_table t;OK(vfs_table_init(&s->vfs,&t,4));
    int f=vfs_open(&t,"D:/STACK.BIN",VFS_READ,VFS_DENY_NONE,0);CHECK(f>=0);
    q=region(2,d_start,d_count,0,1);q.new_start=moved;q.sectors=total-moved;
    OK(dm_execute_resize(&q,1,&answer,&restart));CHECK(restart);
    OK(fatresize_pending(&dev,&state,0,0));CHECK(state==FATRESIZE_STATE_SCHEDULED);
    CHECK(s->volumes[3].part.start==d_start && s->vfs.volumes[3]);
    q=region(2,d_start,d_count,0,1);q.new_start=d_start;q.sectors=d_count;
    OK(dm_execute_resize(&q,1,&answer,&restart));OK(fatresize_pending(&dev,&state,0,0));CHECK(!state);
    OK(vfs_close(&t,f));vfs_table_destroy(&t);
    /* fx-vcache: the lease must drain closed ordinary metadata/data too. */
    s->cache.writer_online=true;
    put("D:/PENDING.BIN",19,700); CHECK(s->cache.phase_bytes && s->cache.dirty_bytes);
    /* 1. D: moves right online, offline only for the duration, same letter. */
    q=region(2,d_start,d_count,0,1);q.new_start=moved;q.sectors=total-moved;
    OK(dm_execute_resize(&q,1,&answer,&restart));CHECK(!restart && answer.drive==3);
    CHECK(s->volumes[3].present && s->vfs.volumes[3]==&s->volumes[3].fat);
    CHECK(s->volumes[3].part.start==moved && s->volumes[3].part.block.capacity==total-moved);
    settle(3);get("D:/PENDING.BIN",19,700);get("D:/STACK.BIN",7,300000);put("D:/AFTER.BIN",13,5000);OK(fat_commit(&s->volumes[3].fat));
    printf("PASS stack: D: moved right online (%u -> %u), file kept, writable again as D:\n",d_start,moved);
    put("C:/PENDING.BIN",23,700); CHECK(s->cache.phase_bytes && s->cache.dirty_bytes);
    /* 2. C: grows into the freed space: system volume, scheduled. */
    q=region(1,2048,d_start-2048,1,1);q.new_start=2048;q.sectors=moved-2048;
    OK(dm_execute_resize(&q,1,&answer,&restart));CHECK(restart);
    OK(fatresize_pending(&dev,&state,0,0));CHECK(state==FATRESIZE_STATE_SCHEDULED);
    CHECK(s->volumes[2].part.block.capacity==d_start-2048);
    stop();
    /* 3. Restart: the request runs before C: is mounted. */
    start(path);
    CHECK(s->volumes[2].part.start==2048 && s->volumes[2].part.block.capacity==moved-2048);
    OK(fatresize_pending(&dev,&state,0,0));CHECK(!state);
    get("C:/PENDING.BIN",23,700);get("D:/PENDING.BIN",19,700);get("C:/STACK.BIN",11,200000);get("D:/STACK.BIN",7,300000);get("D:/AFTER.BIN",13,5000);
    put("C:/AFTER.BIN",17,4096);OK(fat_commit(&s->volumes[2].fat));
    stop();
    puts("PASS stack: owner's trial layout through Disk Management, libdisk, the editor lease and a restart: C: 512 MiB -> 1 GiB");
    return 0;
}
