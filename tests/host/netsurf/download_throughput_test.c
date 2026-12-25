/* Production HTTP -> buffered store -> VFS/FAT/cache -> counted device.
 * Host filesystem fixture only; no OS image or guest. SPDX-License-Identifier: MIT */
#include "sdk/netsurf/port/download_store.h"
#include "sdk/netsurf/port/http.h"
#include "src/kernel/fs/vfs.h"
#include "src/kernel/net/lwip/lwipopts.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
static struct block_cache cache;
static struct fat_volume volume;
static struct vfs space;
static struct vfs_table table;
static int image_fd,stage_fd=-1,save_fd=-1,stage_handle=-1,save_handle=-1;
static unsigned writes,reads,flushes,syswrites,syncs,small_writes;
static size_t payload;
/* Device-cost evidence uses byte boundaries, independent of host load. */
uint32_t fs_host_clock_ms(void) { return 100; }
static unsigned char payload_byte(size_t at)
{ return (unsigned char)(at*17u+(at>>9)*7u+(at>>17)); }
static int rd(struct blkdev *d,uint64_t lba,uint32_t n,void *p)
{ (void)d;reads++;return pread(image_fd,p,n*512,(off_t)(lba*512))==(ssize_t)n*512?0:-FS_EIO; }
static int wr(struct blkdev *d,uint64_t lba,uint32_t n,const void *p)
{ (void)d;writes++;return pwrite(image_fd,p,n*512,(off_t)(lba*512))==(ssize_t)n*512?0:-FS_EIO; }
static int flush(struct blkdev *d) { (void)d;flushes++;return 0; }
static int handle(int fd)
{
    if(fd==stage_fd)return stage_handle;
    if(save_fd<0) {
        save_fd=fd;save_handle=vfs_open(&table,"C:/saved.bin",VFS_CREATE|VFS_READ|VFS_WRITE,VFS_DENY_ALL,0);
        assert(save_handle>=0);
    }
    assert(fd==save_fd);return save_handle;
}
ssize_t __wrap_write(int fd,const void *p,size_t n)
{
    assert(n<=CIUKI_DOWNLOAD_BUFFER);
    syswrites++;if(n<CIUKI_DOWNLOAD_BUFFER)small_writes++;
    size_t done=0;assert(!vfs_write(&table,handle(fd),p,n,&done) && done==n);
    return (ssize_t)done;
}
ssize_t __wrap_read(int fd,void *p,size_t n)
{ size_t done=0;assert(!vfs_read(&table,handle(fd),p,n,&done));return (ssize_t)done; }
off_t __wrap_lseek(int fd,off_t off,int whence)
{ uint64_t at;assert(!vfs_seek(&table,handle(fd),off,(enum vfs_whence)whence,&at));return (off_t)at; }
int __wrap_fsync(int fd) { syncs++;assert(!vfs_commit(&table,handle(fd)));return 0; }
int __real_close(int);
int __wrap_close(int fd)
{
    if(fd==stage_fd) { assert(!vfs_close(&table,stage_handle));stage_fd=stage_handle=-1; }
    else if(fd==save_fd) { assert(!vfs_close(&table,save_handle));save_fd=save_handle=-1; }
    return __real_close(fd);
}
static bool receive(void *arg,enum ciuki_http_event event,const void *p,size_t n)
{ return event!=CIUKI_HTTP_DATA || !ciuki_download_write(arg,p,n); }
static void feed(struct ciuki_http *h,const void *p,size_t n)
{ assert(ciuki_http_feed(h,p,n));while(ciuki_http_pending(h))assert(ciuki_http_drain(h)); }
static void bounded(const char *phase)
{
    double mib=(double)payload/(1024*1024);
    unsigned requests=reads+writes+flushes;
    printf("%s bytes=%zu writes=%u reads=%u flushes=%u storage_requests=%u requests_per_MiB=%.2f app_writes=%u app_syncs=%u\n",
           phase,payload,writes,reads,flushes,requests,requests/mib,syswrites,syncs);
    assert(syswrites==(payload+CIUKI_DOWNLOAD_BUFFER-1)/CIUKI_DOWNLOAD_BUFFER);
    assert(small_writes==(payload%CIUKI_DOWNLOAD_BUFFER!=0));
    assert(syncs==1);
    /* Includes metadata, FAT copies, allocation, reads and hardware flushes,
     * not just userspace write calls. Fails with packet-sized store writes. */
    assert(requests<=256*mib+32);
    /* Device flushes, derived per checkpoint (fx-integfix11 round 2, lead
     * decision D1 option B; fat-metadata-write-behind.md "Dirty-budget
     * wakeup versus pressure").
     * - Checkpoints: the 2 MiB cache's 256 KiB dirty budget only wakes the
     *   writer (no writer runs here and the 512 KiB pressure boundary is not
     *   reached), so cache_ordered_tick checkpoints at the 1 MiB initialized-
     *   data boundary and the completion commit closes the partial tail:
     *   at most ceil(payload/MiB) checkpoints.
     * - Per checkpoint (fx-vcache phase split; "Empty phases issue no
     *   flush"): DATA, detached CHAIN, live LINK, DIRECTORY sharing the final
     *   flush with HINT = 4.
     * - Once per download, the batch that publishes the entry adds its
     *   publication phases: RETIRE and RECLAIM (a replaced name), NAMES (LFN
     *   before the owning entry) and DIRECTORY flushed apart from HINT once
     *   RECLAIM is used = at most 4 (measured 32 MiB receive: 8 = 4+4).
     * - One completion sync when the payload ends on a checkpoint boundary.
     * Measured: 1 MiB+7 receive 9 (5+4), 32 MiB receive 133 (8+31*4+1, the
     * bound). A checkpoint at every 256 KiB budget wake gives 16 per MiB. */
    assert(flushes<=4*((payload+1024*1024-1)/(1024*1024))+5);
    /* Conservative serial throughput model, no overlap credited: 100 Mbit/s
     * link, 40 ms RTT, negotiated window, 0.25 ms/device request, 5 ms/flush,
     * 100 MiB/s copy rate and four payload copies (pbuf/TLS/parser/store).
     * This is a regression model, never a measured hardware rate. */
    double window_seconds=(double)payload/TCP_WND*.040;
    double wire_seconds=(double)payload/12500000;
    double seconds=(window_seconds>wire_seconds?window_seconds:wire_seconds)+
        (reads+writes)*.00025+flushes*.005+(double)payload*4/(100*1024*1024);
    printf("MODEL %s serial_seconds=%.3f KiB_per_s=%.1f (specified assumptions; not hardware evidence)\n",
           phase,seconds,payload/1024/seconds);
    assert(payload/1024/seconds>256);
}
static void reset(void) { writes=reads=flushes=syswrites=syncs=small_writes=0; }
static void stream(const char *directory,size_t bytes,unsigned fragment,bool chunked)
{
    payload=bytes;reset();
    stage_handle=vfs_open(&table,"C:/stage.bin",VFS_CREATE|VFS_READ|VFS_WRITE,VFS_DENY_ALL,0);assert(stage_handle>=0);
    struct ciuki_download_store s;assert(!ciuki_download_begin(&s,directory,"download.bin"));stage_fd=s.fd;
    struct ciuki_http h;ciuki_http_init(&h,false,receive,&s);h.body_limit=CIUKI_HTTP_DOWNLOAD;
    char header[128];int n;
    if(chunked)n=snprintf(header,sizeof(header),"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
    else n=snprintf(header,sizeof(header),"HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n",bytes);
    feed(&h,header,(size_t)n);
    unsigned char data[16384];
    for(size_t sent=0;sent<bytes;) {
        size_t count=bytes-sent;if(count>fragment)count=fragment;
        for(size_t i=0;i<count;i++)data[i]=payload_byte(sent+i);
        if(chunked) { n=snprintf(header,sizeof(header),"%zx\r\n",count);feed(&h,header,(size_t)n); }
        feed(&h,data,count);if(chunked)feed(&h,"\r\n",2);sent+=count;
    }
    if(chunked)feed(&h,"0\r\n\r\n",5);
    assert(ciuki_http_eof(&h) && h.done && s.bytes==bytes && !ciuki_download_complete(&s));
    bounded("receive");reset();
    char destination[700];snprintf(destination,sizeof(destination),"%s/saved.bin",directory);
    assert(!ciuki_download_save(&s,destination));bounded("save");assert(!unlink(destination));
    int fd=vfs_open(&table,"C:/saved.bin",VFS_READ,VFS_DENY_NONE,0);assert(fd>=0);
    size_t total=0,got;
    do {
        assert(!vfs_read(&table,fd,data,sizeof(data),&got));
        for(size_t i=0;i<got;i++)assert(data[i]==payload_byte(total+i));
        total+=got;
    } while(got);
    assert(total==bytes && !vfs_close(&table,fd));
    assert(!vfs_delete(&table,"C:/stage.bin") && !vfs_delete(&table,"C:/saved.bin"));
    ciuki_http_destroy(&h);
}
int main(int argc,char **argv)
{
    assert(TCP_WND==65535 && !LWIP_WND_SCALE);
    assert(DEFAULT_TCP_RECVMBOX_SIZE>=(TCP_WND+TCP_MSS-1)/TCP_MSS+2);
    assert(PBUF_POOL_SIZE>=2*((TCP_WND+TCP_MSS-1)/TCP_MSS));
    assert(argc==3);setvbuf(stdout,NULL,_IOLBF,0);image_fd=open(argv[1],O_RDWR);assert(image_fd>=0);
    struct blkdev dev={.read=rd,.write=wr,.flush=flush,.sector_size=512,.capacity=288u*1024*1024/512,
        .write_cache_state=BLKDEV_CACHE_ENABLED};
    assert(!cache_init(&cache,2*1024*1024) && !fat_mount(&volume,&cache,&dev,0,dev.capacity,true));
    vfs_init(&space);assert(!vfs_attach(&space,2,&volume) && !vfs_table_init(&space,&table,2));
    stream(argv[2],1024*1024+7,630,false);
    stream(argv[2],32u*1024*1024,1460,false);
    stream(argv[2],32u*1024*1024,16384,true);
    vfs_table_destroy(&table);assert(!vfs_detach(&space,2));vfs_destroy(&space);
    cache_destroy(&cache);assert(!close(image_fd));
    puts("PASS 630-byte, MSS and chunked callbacks: actual FAT/cache storage bounds, single application completion barrier, exact saved readback");
    return 0;
}
