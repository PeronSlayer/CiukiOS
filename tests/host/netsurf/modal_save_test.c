/* Download Save under the open "File Download" dialog: the patched NetSurf
 * framebuffer main loop (framebuffer_run, extracted from the pinned gui.c
 * after every sdk/netsurf/patches hunk) runs on this thread while the
 * production save worker (download_store.c) copies >= 8 MiB through the
 * production VFS/FAT/cache onto a counted device.
 *
 * img27c acceptance (serial 2cf8b1a7): with the dialog open and an fbtk
 * redraw pending, every UI turn used a zero wait timeout, so the focused UI
 * thread (level 9) spun at 88 % CPU; the level-7 save worker and the
 * storage executor it donates to ran only on the 100 ms starvation
 * dispatch. A one-sector barrier by the worker took 404 ms (four dispatches),
 * 1135 of 1173 save device requests took >= 32 ms, the Save ran at ~8 KB/s.
 * Host only; no OS image or guest. SPDX-License-Identifier: MIT */
#include "sdk/netsurf/port/responsive.h"
#include "sdk/netsurf/port/download_store.h"
#include "src/kernel/fs/vfs.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static struct block_cache cache;
static struct fat_volume volume;
static struct vfs space;
static struct vfs_table table;
static int image_fd,stage_fd=-1,save_fd=-1,stage_handle=-1,save_handle=-1;
static unsigned writes,reads,flushes,syswrites,syncs;
/* Device-cost evidence uses byte boundaries, independent of host load. */
uint32_t fs_host_clock_ms(void) { return 100; }
static unsigned char payload_byte(size_t at)
{ return (unsigned char)(at*29u+(at>>9)*5u+(at>>16)); }
static int rd(struct blkdev *d,uint64_t lba,uint32_t n,void *p)
{ (void)d;__atomic_add_fetch(&reads,1,__ATOMIC_RELAXED);return pread(image_fd,p,n*512,(off_t)(lba*512))==(ssize_t)n*512?0:-FS_EIO; }
static int wr(struct blkdev *d,uint64_t lba,uint32_t n,const void *p)
{ (void)d;__atomic_add_fetch(&writes,1,__ATOMIC_RELAXED);return pwrite(image_fd,p,n*512,(off_t)(lba*512))==(ssize_t)n*512?0:-FS_EIO; }
static int flush(struct blkdev *d) { (void)d;__atomic_add_fetch(&flushes,1,__ATOMIC_RELAXED);return 0; }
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
    assert(n<=CIUKI_DOWNLOAD_BUFFER);syswrites++;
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

/* ---- framebuffer_run's environment: the progress dialog is open ---- */
typedef struct { int type; union { int controlcode; struct { int x,y; } vector; } value; } nsfb_event_t;
/* fx-area-browser round 4 (patch 0067): the surface's scrolled-view marker */
enum { NSFB_EVENT_CONTROL=1, NSFB_EVENT_CIUKI_SCROLLED=0x101 };
enum { NSFB_CONTROL_QUIT=1 };
typedef struct fbtk_widget fbtk_widget_t;
struct gui_window;
static fbtk_widget_t *fbtk;
static struct gui_window *window_list;
static const char *ciuki_capture_path;
static bool ciuki_frame_bench,fb_complete,modal=true,redraw_pending=true;
/* fx-browser2: the host capture hooks of framebuffer_run (scroll before the capture, wait for timers) */
static int ciuki_capture_scroll,ciuki_capture_wait_ms;
static void ciuki_frame_bench_scroll(struct gui_window *gw,int dy) { (void)gw;(void)dy; }
/* fx-browser2-js: the host harness's injected wheel turn (gui.c) */
static void ciuki_capture_wheel(struct gui_window *gw,int x,int y,int dy) { (void)gw;(void)x;(void)y;(void)dy; }
static unsigned turns,zero_turns,modal_redraws,polls;
static struct ciuki_download_task *task;
static struct ciuki_download_store store;
static size_t progress;
static int task_error=-1;
static uint64_t next_tick;
static uint64_t now_ms(void)
{ struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u; }
static void ciuki_fetch_pump(void) { }
/* chrome.c: download_done schedules download_tick every 10 ms while the
 * worker is busy (framebuffer_schedule(10,download_tick)); the tick closes
 * the progress dialog when the worker reports completion. */
static int schedule_run(void)
{
    uint64_t now=now_ms();
    if(now>=next_tick) {
        polls++;
        if(ciuki_download_task_take(task,&store,&progress,&task_error)) {
            task=NULL;modal=false;fb_complete=true;return -1;
        }
        next_tick=now+10;
    }
    return (int)(next_tick-now);
}
static bool fbtk_get_redraw_pending(fbtk_widget_t *w) { (void)w;return redraw_pending; }
/* The native surface waits on the desktop channel, fetch completions and
 * the scheduler deadline; there is no input during the Save. */
static bool fbtk_event(fbtk_widget_t *w,nsfb_event_t *event,int timeout)
{
    (void)w;(void)event;turns++;
    if(!timeout) { if(modal)zero_turns++;return false; }
    if(timeout>0) { struct timespec delay={0,(long)timeout*1000000L};while(nanosleep(&delay,&delay) && errno==EINTR) { } }
    return false;
}
static int fbtk_redraw(fbtk_widget_t *w) { (void)w;if(modal)modal_redraws++;redraw_pending=false;return 0; }
static bool ciuki_chrome_modal(void) { return modal; }
static void ciuki_chrome_render(void) { }
static void ciuki_chrome_present(void) { }
static void ciuki_chrome_exit_reason(const char *why) { (void)why; }
static bool ciuki_chrome_busy(void) { return false; }
static void ciuki_chrome_capture(void *fb) { (void)fb; }
static void *fbtk_get_nsfb(fbtk_widget_t *w) { (void)w;return NULL; }
static void ciuki_frame_bench_run(fbtk_widget_t *w,struct gui_window *g) { (void)w;(void)g; }
/* fx-nsresponsive: framebuffer_run marks its turn phases; the measurement is not under test here */
void ciuki_turn_mark(enum ciuki_turn_phase phase) { (void) phase; }
void ciuki_turn_input_read(void) {}
/* fx-area-browser rounds 4-5 (patch 0067): the host probe hook and the
 * last-frame scroll lag around the redraw; no probe and no scrolling here. */
void (*ciuki_turn_probe_main)(void);
static int ciuki_async_lag_x,ciuki_async_lag_y;
static void ciuki_async_before_redraw(void) { }
static void ciuki_async_after_redraw(void) { assert(!ciuki_async_lag_x && !ciuki_async_lag_y); }
#include "framebuffer_run.inc"

int main(int argc,char **argv)
{
    assert(argc==3);setvbuf(stdout,NULL,_IOLBF,0);
    image_fd=open(argv[1],O_RDWR);assert(image_fd>=0);
    struct blkdev dev={.read=rd,.write=wr,.flush=flush,.sector_size=512,.capacity=288u*1024*1024/512,
        .write_cache_state=BLKDEV_CACHE_ENABLED};
    assert(!cache_init(&cache,2*1024*1024) && !fat_mount(&volume,&cache,&dev,0,dev.capacity,true));
    vfs_init(&space);assert(!vfs_attach(&space,2,&volume) && !vfs_table_init(&space,&table,2));
    const size_t bytes=8u*1024*1024+4093;
    /* Staging exactly as the receive path leaves it: complete and synced. */
    stage_handle=vfs_open(&table,"C:/stage.bin",VFS_CREATE|VFS_READ|VFS_WRITE,VFS_DENY_ALL,0);assert(stage_handle>=0);
    assert(!ciuki_download_begin(&store,argv[2],"download.bin"));stage_fd=store.fd;
    static unsigned char data[16384];
    for(size_t sent=0;sent<bytes;) {
        size_t count=bytes-sent;if(count>sizeof(data))count=sizeof(data);
        for(size_t i=0;i<count;i++)data[i]=payload_byte(sent+i);
        assert(!ciuki_download_write(&store,data,count));sent+=count;
    }
    assert(!ciuki_download_complete(&store) && store.bytes==bytes);
    writes=reads=flushes=syswrites=syncs=0;
    char destination[700];snprintf(destination,sizeof(destination),"%s/saved.bin",argv[2]);
    uint64_t start=now_ms();next_tick=start+10;
    task=ciuki_download_task_start(&store,destination);assert(task);
    framebuffer_run();
    uint64_t elapsed=now_ms()-start;
    assert(!task && !task_error && !modal_redraws);
    double mib=(double)bytes/(1024*1024);
    unsigned requests=reads+writes+flushes;
    double busy=turns?(double)zero_turns/turns:0;
    printf("save bytes=%zu writes=%u reads=%u flushes=%u storage_requests=%u requests_per_MiB=%.2f flushes_per_MiB=%.2f app_writes=%u app_syncs=%u\n",
           bytes,writes,reads,flushes,requests,requests/mib,flushes/mib,syswrites,syncs);
    printf("ui turns=%u zero_timeout_turns=%u turns_per_MiB=%.1f busy_turns_per_MiB=%.1f ticks=%u host_ms=%llu\n",
           turns,zero_turns,turns/mib,zero_turns/mib,polls,(unsigned long long)elapsed);
    /* Single-CPU guest model (img27c figures above; not hardware evidence).
     * A UI turn that does not block keeps the level-9 thread runnable, so the
     * level-7 worker and its executor get CPU only by starvation dispatch:
     * 404 ms per device request, the measured one-sector worker barrier.
     * Otherwise 0.25 ms per request, 5 ms per flush, two copies at 100 MiB/s. */
    double seconds=(reads+writes)*(busy*.404+(1-busy)*.00025)+flushes*(busy*.404+(1-busy)*.005)+
        (double)bytes*2/(100*1024*1024);
    printf("MODEL save serial_seconds=%.3f KiB_per_s=%.1f ui_busy=%.3f (img27c dispatch figures; not hardware evidence)\n",
           seconds,bytes/1024/seconds,busy);
    assert(syswrites==(bytes+CIUKI_DOWNLOAD_BUFFER-1)/CIUKI_DOWNLOAD_BUFFER && syncs==1);
    assert(requests<=256*mib+32);
    /* Per-checkpoint bound derived in download_throughput_test.c: at most
     * ceil(bytes/MiB) checkpoints (1 MiB boundary and the commit's tail; the
     * 256 KiB budget of this 2 MiB cache only wakes the writer), 4 phase
     * flushes each, at most 4 publication flushes and 1 completion sync.
     * Measured 8 MiB+4093 Save: 37 = 9*4 + 1 (NAMES). */
    assert(flushes<=4*((bytes+1024*1024-1)/(1024*1024))+5);
    /* The open dialog must not turn the UI thread into a busy loop: no
     * zero-timeout turn while modal, and at most one turn per 10 ms tick
     * (plus slack for a short first wait). Fails on the spinning loop. */
    assert(!zero_turns);
    assert(turns<=2*(elapsed/10)+8);
    assert(bytes/1024/seconds>256);
    /* Exact saved bytes through the VFS. */
    int fd=vfs_open(&table,"C:/saved.bin",VFS_READ,VFS_DENY_NONE,0);assert(fd>=0);
    size_t total=0,got;
    do {
        assert(!vfs_read(&table,fd,data,sizeof(data),&got));
        for(size_t i=0;i<got;i++)assert(data[i]==payload_byte(total+i));
        total+=got;
    } while(got);
    assert(total==bytes && !vfs_close(&table,fd));
    assert(!unlink(destination));
    assert(!vfs_delete(&table,"C:/stage.bin") && !vfs_delete(&table,"C:/saved.bin"));
    vfs_table_destroy(&table);assert(!vfs_detach(&space,2));vfs_destroy(&space);
    cache_destroy(&cache);assert(!close(image_fd));
    puts("PASS modal Download dialog: UI loop blocks on its 10 ms tick during an 8 MiB Save through production VFS/FAT/cache, bounded requests/flushes, modelled rate, exact readback");
    return 0;
}
