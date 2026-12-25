/* SPDX-License-Identifier: MIT
 * The legal solid 2048-square source is tiny after RLE, but expensive to
 * scan. No row may be read by the input thread. The worker must yield at
 * its clock deadline, and own its mapping until the last read. */
#include "../../../apps/desktop/desktop.h"
#include <assert.h>
#include <pthread.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
static pthread_t input;
static uint32_t *source;
static unsigned input_rows, worker_rows, yields, unmapped, allow_read;
static uint64_t worker_ticks;
/* Round 7: the RAM frame of a 1024x768 desktop on a machine that copies
 * 300 MB/s (the trial machine's class), and a motion's window image. */
#define SLOW_W 1024u
#define SLOW_H 768u
static uint32_t *slow_frame, *slow_image;
static uint64_t slow_ns;
static unsigned slow_rows, image_input_rows, image_worker_rows;
static uint64_t slow_clock(void) { return slow_ns+=2000; }
static void *copy_pixels(void *out, const void *in, size_t n)
{
    if (slow_frame && (uintptr_t)in>=(uintptr_t)slow_frame && (uintptr_t)in<(uintptr_t)(slow_frame+SLOW_W*SLOW_H)) {
        assert(pthread_equal(pthread_self(),input));   /* the RAM frame is the input thread's */
        slow_rows++; slow_ns+=n*10u/3u;
    }
    if (slow_image && (uintptr_t)in>=(uintptr_t)slow_image && (uintptr_t)in<(uintptr_t)(slow_image+512u*512u)) {
        if (pthread_equal(pthread_self(),input)) { image_input_rows++; slow_ns+=n*10u/3u; }
        else __atomic_add_fetch(&image_worker_rows,1,__ATOMIC_RELAXED);
    }
    if ((uintptr_t)in>=(uintptr_t)source && (uintptr_t)in<(uintptr_t)(source+2048u*2048u)) {
        if (pthread_equal(pthread_self(),input)) input_rows++;
        else {
            while (!__atomic_load_n(&allow_read,__ATOMIC_ACQUIRE)) {
                struct timespec nap={0,1000000}; nanosleep(&nap,NULL);
            }
            worker_rows++;
        }
    }
    return memcpy(out,in,n);
}
static int __attribute__((unused)) worker_clock(clockid_t id, struct timespec *ts)
{
    int r=clock_gettime(id,ts);
    if (!pthread_equal(pthread_self(),input)) {
        worker_ticks+=400000; ts->tv_sec=(time_t)(worker_ticks/1000000000ull);
        ts->tv_nsec=(long)(worker_ticks%1000000000ull);
    }
    return r;
}
static int pause_worker(const struct timespec *ts, struct timespec *left)
{
    if (!pthread_equal(pthread_self(),input)) yields++;
    return nanosleep(ts,left);
}
static int retain(int fd, int command, ...)
{ assert(pthread_equal(pthread_self(),input) && fd==7 && command==F_DUPFD_CLOEXEC); return 8; }
#define fcntl retain
#define memcpy copy_pixels
#define clock_gettime worker_clock
#define nanosleep pause_worker
#include "../../../apps/desktop/animation_trace.inc"
#undef fcntl
#undef memcpy
#undef clock_gettime
#undef nanosleep

static int arm_ready(struct desktop *d, unsigned n)
{
    int r=desk_trace_arm(d,n);
    if (r || !n) return r;
    for (unsigned i=0;d->workload_trace && !desk_trace_ready(d);i++) {
        assert(i<5000); desk_trace_idle(d);
        struct timespec nap={0,1000000}; nanosleep(&nap,NULL);
    }
    return 0;
}
#define desk_trace_arm arm_ready
static void *pin(int fd, int prot) { assert(!pthread_equal(pthread_self(),input) && fd==8 && prot==PROT_READ); return source; }
static int release(int fd) { assert((fd==7 && pthread_equal(pthread_self(),input)) || (fd==8 && !pthread_equal(pthread_self(),input))); return 0; }
#include "adopt.inc"
static int unpin(void *p, size_t n) { assert(p==source && n==2048u*2048u*4u); unmapped++; return 0; }
static uint64_t snapshot_ticks;
static uint64_t snapshot_clock(void) { return snapshot_ticks+=100000; }
static void drain(struct desktop *d)
{
    for (unsigned i=0;d->workload_trace;i++) {
        assert(i<10000); desk_trace_idle(d);
        struct timespec nap={0,1000000}; nanosleep(&nap,NULL);
    }
}
int main(int argc, char **argv)
{
    assert(argc==2); input=pthread_self();
    source=calloc(2048u*2048u,4); assert(source);
    static struct desktop d; d.width=8; d.height=4; d.lfb_bytes_per_pixel=4;
    snprintf(d.sh.profile.documents,sizeof(d.sh.profile.documents),"%s",argv[1]);
    assert(!desk_trace_prepare());
    assert(!desk_trace_arm(&d,1));
    d.ops.map=pin; d.ops.unmap=unpin; d.ops.close=release;
    d.clients[0].pixels=source; d.clients[0].surface=adopt_surface(&d,&d.clients[0],7);
    assert(d.clients[0].surface==-1);
    d.clients[0].info=(struct ciuki_surface_info){.width=2048,.height=2048,.stride=8192,.allocation_bytes=2048u*2048u*4u};
    desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
    desk_trace_surface(&d,0);
    assert(input_rows==0);
    assert(!desk_trace_unmap(&d,source,2048u*2048u*4u));
    assert(!unmapped); /* native destroy/replacement transfers the mapping */
    __atomic_store_n(&allow_read,1,__ATOMIC_RELEASE);
    for (unsigned i=0;i<100;i++) { assert(desk_trace_arm(&d,1)==-EBUSY); desk_trace_idle(&d); }
    for (unsigned i=0;d.workload_trace;i++) {
        assert(i<10000); desk_trace_idle(&d);
        struct timespec nap={0,1000000}; nanosleep(&nap,NULL);
    }
    assert(worker_rows==2048 && yields>1 && unmapped==1);
    unsigned native_yields=yields;
    /* A heap image nothing names after the call (slot -3 is no frame,
     * cache, motion image or window) cannot be found again in a later
     * refresh. Its raw snapshot has the input-side deadline of one
     * refresh, and an expired copy is never replayable. */
    d.time_ns=snapshot_clock;
    assert(!desk_trace_arm(&d,1));
    d.workload_trace->sequence=1; trace_u32(d.workload_trace->data+12,1);
    desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
    desk_trace_image(&d,-3,source,2048,2048,8192);
    assert(input_rows>0 && input_rows<=4 && d.workload_trace->overflow);
    drain(&d);
    /* Round 7 (P2-3): arming on a slow machine. The whole RAM frame
     * (3 MiB) cannot be copied within one refresh's allowance; it is
     * copied across refreshes, the input thread never spends more than
     * the allowance and a row on it in one turn, and the capture ends
     * complete. A motion's window image whose owner drops it while it is
     * still being copied is taken over and read by the worker. */
    slow_frame=malloc((size_t)SLOW_W*SLOW_H*4u); slow_image=malloc(512u*512u*4u); assert(slow_frame && slow_image);
    for (unsigned i=0;i<SLOW_W*SLOW_H;i++) slow_frame[i]=i/SLOW_W;
    for (unsigned i=0;i<512u*512u;i++) slow_image[i]=0x1000u+i/512u;
    d.width=SLOW_W; d.height=SLOW_H; d.pixels=slow_frame; d.time_ns=slow_clock;
    assert(!desk_trace_arm(&d,1));
    d.workload_trace->sequence=3; trace_u32(d.workload_trace->data+12,3);
    if (d.workload_trace->overflow || !slow_rows || slow_rows>=SLOW_H)
        fprintf(stderr,"slow arming: overflow=%u frame rows copied in the arming turn=%u of %u\n",d.workload_trace->overflow,slow_rows,SLOW_H);
    assert(!d.workload_trace->overflow && slow_rows && slow_rows<SLOW_H);
    d.animation.sprite.img=slow_image; d.animation.sprite.img_w=d.animation.sprite.img_h=512;
    desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
    desk_trace_image(&d,-2,slow_image,512,512,2048);
    assert(!d.workload_trace->overflow);
    unsigned turns=0; uint64_t turn_max=0;
    while (slow_rows<SLOW_H) {
        slow_ns+=DESK_FRAME_NS;   /* the next refresh */
        uint64_t before=slow_ns; unsigned rows=slow_rows;
        desk_trace_idle(&d);
        if (slow_ns-before>turn_max) turn_max=slow_ns-before;
        assert(slow_rows>rows && ++turns<2000);
        /* A motion still running: END waits for it and for the snapshots. */
        assert(d.workload_trace && !d.workload_trace->sealed);
    }
    assert(turns>4 && turn_max<1000000ull);
    /* The motion ends and drops its image before the capture has copied it. */
    assert(image_input_rows<512);
    assert(desk_trace_adopt(&d,slow_image)==1);
    d.animation.sprite.img=NULL; d.animation.sprite.img_w=d.animation.sprite.img_h=0;
    assert(!d.workload_trace->overflow);
    drain(&d);
    assert(image_worker_rows==512);
    free(slow_frame); slow_frame=NULL; slow_image=NULL;   /* (the worker freed the image) */
    d.width=8; d.height=4; d.pixels=NULL;
    printf("PASS slow-machine arming: 1024x768 frame copied over %u refreshes, input turn max_us=%llu, dropped motion image read by the worker\n",
        turns,(unsigned long long)(turn_max/1000u));
    /* Incompressible rows can overflow encoded storage independently of
     * the input queue. A parseable incomplete END must survive that cap. */
    d.time_ns=NULL;
    for (unsigned i=0;i<2048u*2048u;i++) source[i]=i&1u;
    assert(!desk_trace_arm(&d,1));
    d.workload_trace->sequence=2; trace_u32(d.workload_trace->data+12,2);
    desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
    desk_trace_surface(&d,0); drain(&d);
    assert(unmapped==1);
    assert(!desk_trace_unmap(&d,source,2048u*2048u*4u));
    assert(unmapped==2);
    free(source);
    puts("PASS heap snapshot deadline: <=4 input rows; encoded cap: incomplete END, retained descriptors released");
    printf("PASS 2048x2048: input_rows=0 worker_rows=%u deadline_yields=%u retained_mapping=1 control_turns=100\n",2048u,native_yields);
    return 0;
}
