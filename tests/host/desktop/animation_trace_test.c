/* SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/desktop.h"
#include "../../../apps/desktop/animation_trace.inc"
#include <assert.h>
#include <limits.h>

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
static struct desktop d;
static unsigned clocks, evaluated;
static uint64_t now;
static uint32_t *mutate;
static unsigned mutate_clock;
static uint64_t clock_read(void)
{
    clocks++;
    if (mutate && !--mutate_clock) {
        for (unsigned i=0;i<8;i++) mutate[i]=i&1u;
        mutate=NULL;
    }
    return now+=100;
}
static void persisted(void)
{
    for (unsigned i=0;d.workload_trace && (d.workload_trace->writing || !d.workload_trace->remaining || !desk_trace_ready(&d));i++) {
        assert(i<5000);
        desk_trace_idle(&d);
        struct timespec nap={0,1000000}; nanosleep(&nap,NULL);
    }
}
int main(int argc, char **argv)
{
    assert(argc==2);
    int original=open(argv[0],O_RDONLY|O_CLOEXEC); assert(original>=0);
    int retained=desk_trace_surface_dup(original); assert(retained>=0);
    assert(!close(original));
    assert(fcntl(retained,F_GETFD)&FD_CLOEXEC);
    assert(!close(retained));
    d.time_ns=clock_read;
    for (unsigned i=0;i<10000;i++) {
        DESK_TRACE(&d,DT_CALL,++evaluated,clock_read());
        desk_trace_frame(&d,0,now); desk_trace_idle(&d);
    }
    assert(!clocks && !evaluated && !d.workload_trace);
    /* Round 7: no worker from desktop start, no capture (none is created by arming). */
    snprintf(d.sh.profile.documents,sizeof(d.sh.profile.documents),"%s",argv[1]);
    assert((desk_trace_arm)(&d,1)==-EAGAIN && !d.workload_trace);
    d.sh.profile.documents[0]=0;
    assert(!desk_trace_prepare() && !desk_trace_prepare());
    assert(desk_trace_arm(&d,257)==-EINVAL && !d.workload_trace);
    assert(desk_trace_arm(&d,1)==-ENOENT && !d.workload_trace);
    snprintf(d.sh.profile.documents,sizeof(d.sh.profile.documents),"%s",argv[1]);
    d.width=8; d.height=4; d.lfb_bytes_per_pixel=4;
    uint32_t pixels[32]; for (unsigned i=0;i<32;i++) pixels[i]=i/8;
    d.pixels=pixels;
    d.clients[0].window=1; d.clients[0].window_id=7; d.clients[0].pid=9;
    d.clients[0].pixels=pixels;
    d.clients[0].info=(struct ciuki_surface_info){.width=8,.height=4,.stride=32};
    assert(!desk_trace_arm(&d,6));
    assert(desk_trace_arm(&d,1)==-EBUSY);
    /* A real producer can repaint between counting runs and encoding.
     * Change the live row at that exact clock boundary. The saved row
     * must still decode, with the originally reserved extent. */
    mutate=pixels; mutate_clock=2;
    desk_trace_image(&d,0,pixels,8,1,32);
    assert(!mutate);
    for (unsigned i=0;i<6;i++) {
        DESK_TRACE(&d,DT_CHECK,1234,0);
        desk_trace_begin(&d,1,0,(struct desk_box){1,2,3,4},(struct desk_box){2,3,8,4});
        d.clients[0].launched_ns=now;
        now+=25000000; d.clients[0].damage_ns=now;
        desk_trace_paint(&d,0);
        desk_trace_frame(&d,0,now);
        d.frame_stats.scene_px=32; d.frame_stats.lfb_bytes=128;
        now+=1000000; desk_trace_frame(&d,1,now);
        const char line[]="[desktop] animate kind=open frames=12 fps=60 frame_max_us=1000\n";
        desk_trace_bytes(&d,DT_RESULT,line,sizeof(line)-1);
        desk_trace_idle(&d); persisted();
    }
    assert(!d.workload_trace);
    /* Cap pressure must stop recording without an allocation or a panic,
     * and still leave a readable END with incomplete=1. */
    assert(!desk_trace_arm(&d,1));
    desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
    uint64_t block[4]={0,0,8,4};
    while (!d.workload_trace->overflow) desk_trace_words(&d,DT_REPAINT,block,4);
    assert(d.workload_trace->used<DESK_TRACE_CAP);
    /* Save this one separately from the rotation fixtures. */
    d.workload_trace->sequence=6; trace_u32(d.workload_trace->data+12,6);
    desk_trace_idle(&d); persisted(); assert(!d.workload_trace);
    assert(!desk_trace_arm(&d,1));
    assert(!desk_trace_arm(&d,0)); persisted(); assert(!d.workload_trace);
    assert(!desk_trace_arm(&d,1));
    desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
    desk_trace_begin(&d,2,0,(struct desk_box){0,0,8,4},(struct desk_box){0,0,1,1});
    assert(d.workload_trace->motions==2 && !desk_trace_remaining(&d));
    d.animation.active=1;
    assert(!desk_trace_arm(&d,0));
    if (d.workload_trace) {
        unsigned jobs=d.workload_trace->jobs;
        desk_trace_image(&d,0,pixels,8,4,32);
        assert(d.workload_trace->jobs==jobs && d.workload_trace->sealed);
    }
    persisted(); assert(!d.workload_trace); d.animation.active=0;
    puts("PASS AWL1 default-off clocks=0 arguments=0; bounded capture, rotation, cancellation and overflow");
    return 0;
}
