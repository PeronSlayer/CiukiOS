/* fx-t31-ui: the kernel's motion-time hardware pointer agrees with the
 * desktop event for event. The production desktop publishes its pointer
 * state (INPUT_POINTER_TRACK) to the kernel's tracker core
 * (src/kernel/drivers/pointer_track_core.h), which applies every motion as
 * it is queued, before the desktop reads it. T23 img31c (3ad8ec67): the
 * hardware pointer stood still through `[desktop] stall stage=render
 * no_frame_ms=597/1101/1455` because only a desktop frame moved it.
 * Checked: through a desktop stall (no input read, no frame) the kernel's
 * pointer follows every motion and lands exactly where the desktop puts it
 * once it reads the queue, for every Control Panel speed (remainders
 * carried), at the screen edges and inside a pointer clip; a stale
 * publication replays the unread motion; shapes with another hotspot,
 * software, hidden and relative pointers disarm the tracker.
 * Fails on the code before fx-t31-ui (no publication, no tracker).
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../src/kernel/drivers/pointer_track_core.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 640
#define H 480
static struct desktop d;
static struct ptrack kernel;
static uint32_t sequence=1000;
static unsigned publications, disarms;
static uint64_t clock_ns=1000000000ull;
static uint64_t test_clock(void) { return clock_ns; }
void desk_test_profile(const char *name) { (void)name; }
static struct { int shown, loaded, x, y; unsigned sets, moves; } hw;
static int service(int display,const struct ciuki_accel_request *q)
{
    (void)display;
    if (q->generation!=55) return -EAGAIN;
    switch (q->operation) {
    case CIUKI_ACCEL_QUERY: return 3;
    case CIUKI_ACCEL_OFFSCREEN: case CIUKI_ACCEL_COPY: case CIUKI_ACCEL_FILL: return 0;
    case CIUKI_ACCEL_CURSOR_SET:
        hw.shown=0; hw.loaded=1; hw.sets++;
        if (q->rect.width&CIUKI_CURSOR_SET_SHOW) {   /* fbdev.c: the tracker's position wins */
            hw.x=q->rect.dst_x; hw.y=q->rect.dst_y;
            if (kernel.armed && kernel.generation==55) { hw.x=kernel.x-kernel.hot_x; hw.y=kernel.y-kernel.hot_y; }
            hw.shown=1;
        }
        return 0;
    case CIUKI_ACCEL_CURSOR_MOVE: {
        /* fbdev.c: an armed tracker's position wins over the frame's. */
        int32_t x=q->rect.dst_x, y=q->rect.dst_y;
        if (kernel.armed && kernel.generation==55) { x=kernel.x-kernel.hot_x; y=kernel.y-kernel.hot_y; }
        hw.x=x; hw.y=y; hw.moves++; return 0;
    }
    case CIUKI_ACCEL_CURSOR_SHOW: if (q->colour && !hw.loaded) return -ENODEV; hw.shown=q->colour!=0; return 0;
    }
    return -EINVAL;
}
static int upload(int display,int surface,const struct ciuki_rect *r) { (void)display; (void)surface; (void)r; return 0; }
/* The kernel side of INPUT_POINTER_TRACK (drivers/pointer_track.c). */
static int track(struct desktop *dd,const struct ciuki_pointer_track *t)
{
    (void)dd; assert(t->size==sizeof(*t));
    publications++;
    if (!(t->flags&CIUKI_POINTER_TRACK_ARMED)) { kernel.armed=false; disarms++; return 0; }
    assert(t->generation==55 && t->x>=0 && t->x<W && t->y>=0 && t->y<H && t->speed>=1 && t->speed<=64);
    assert(t->rx>-8 && t->rx<8 && t->ry>-8 && t->ry<8 && t->hot_x>=0 && t->hot_y>=0);
    struct ptrack_publish p={.armed=true,.clip=(t->flags&CIUKI_POINTER_TRACK_CLIP)!=0,.generation=t->generation,
        .sequence=t->sequence,.num=t->speed,
        .threshold1=t->threshold1,.threshold2=t->threshold2,.acceleration=t->acceleration,.x=t->x,.y=t->y,.rx=t->rx,.ry=t->ry,.hot_x=t->hot_x,.hot_y=t->hot_y,
        .width=W,.height=H,.clip_x=t->clip_x,.clip_y=t->clip_y,.clip_w=t->clip_w,.clip_h=t->clip_h};
    ptrack_set(&kernel,&p);
    /* the kernel's mover then puts the hardware cursor there */
    if (hw.shown) { hw.x=kernel.x-kernel.hot_x; hw.y=kernel.y-kernel.hot_y; }
    return 0;
}
/* A queued motion: the kernel applies it at once (i8042.c enqueue); the
 * desktop gets it later. */
static struct ciuki_input_event queue[512];
static unsigned queued;
static void motion(unsigned axis,int32_t delta)
{
    struct ciuki_input_event e={.sequence=++sequence,.type=CIUKI_INPUT_MOTION,.monotonic_ns=clock_ns};
    if (axis) e.value2=delta; else e.value=delta;
    if (ptrack_motion(&kernel,axis,delta,e.sequence) && hw.shown) { hw.x=kernel.x-kernel.hot_x; hw.y=kernel.y-kernel.hot_y; }
    assert(queued<512); queue[queued++]=e;
}
static void read_queue(void)
{
    for (unsigned k=0;k<queued;k++) { d.now_ns=clock_ns; desk_input(&d,&queue[k]); }
    queued=0;
}
static void frame(void)
{
    for (unsigned i=0;i<8;i++) {
        d.now_ns=clock_ns; int r=desk_redraw(&d);
        if (!r && !d.cursor_dirty && !d.damage.count && !d.present_damage.count) return;
    }
    fprintf(stderr,"frames did not settle\n"); abort();
}
static unsigned agreed;
/* Through a stall: the kernel's pointer (and the hardware cursor) moved with
 * the motion; once the desktop reads the queue it is where the kernel was. */
static void stall_then_read(unsigned events,unsigned seed)
{
    uint32_t r=seed*2654435761u+1;
    for (unsigned k=0;k<events;k++) {
        r=r*1103515245u+12345u; int32_t delta=(int32_t)((r>>16)%41)-20; if (!delta) delta=1;
        unsigned axis=(r>>8)&1;
        motion(axis,delta);
    }
    int32_t kx=kernel.x, ky=kernel.y, cx=hw.x, cy=hw.y;
    assert(kernel.armed);
    read_queue();
    assert(d.mouse_x==kx && d.mouse_y==ky);
    struct desk_box b={d.mouse_x-kernel.hot_x,d.mouse_y-kernel.hot_y,0,0};
    assert(cx==b.x && cy==b.y);           /* the cursor was already there */
    frame();
    /* the frame agrees; the hover may have changed the shape (and hotspot) */
    assert(kernel.armed && kernel.x==d.mouse_x && kernel.y==d.mouse_y);
    assert(hw.shown && hw.x==d.mouse_x-kernel.hot_x && hw.y==d.mouse_y-kernel.hot_y);
    agreed++;
}
int main(void)
{
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=upload;
    desk_init(&d,&ops,W,H); desk_shell_enable(&d); d.display=7; d.time_ns=test_clock; d.now_ns=clock_ns;
    d.pixels=calloc((size_t)W*H,4); assert(d.pixels);
    d.accel=service; d.pointer_track=track; desk_accel_reset(&d,55);
    d.mouse_x=320; d.mouse_y=240; frame();
    /* not armed before the desktop has read any input */
    assert(d.hw_cursor && hw.shown && !kernel.armed);
    motion(0,1); read_queue(); frame(); assert(kernel.armed && kernel.hot_x==4 && kernel.hot_y==3);
    /* every Control Panel speed, the remainders carried across publications */
    for (int speed=2;speed<=20;speed+=3) {
        d.sh.cfg.mouse_spi_speed=speed; d.cursor_dirty=1; frame();
        for (unsigned round=0;round<6;round++) stall_then_read(40+round*13,(unsigned)speed*31+round);
    }
    /* A live tuple change reaches the interrupt-time tracker before the
     * next motion, including nondefault thresholds and every level. */
    d.sh.cfg.mouse_spi_speed=10;
    for(int level=0;level<=2;level++) {
        d.sh.cfg.mouse_threshold1=4; d.sh.cfg.mouse_threshold2=12;
        d.sh.cfg.mouse_acceleration=level; d.cursor_dirty=1; frame();
        assert(kernel.threshold1==4 && kernel.threshold2==12 && kernel.acceleration==(unsigned)level);
        stall_then_read(70,(unsigned)level+121);
    }
    d.sh.cfg.mouse_threshold1=6; d.sh.cfg.mouse_threshold2=10; d.sh.cfg.mouse_acceleration=1;
    d.cursor_dirty=1; frame();
    puts("PASS fx-mouseaccel live tracker settings: custom thresholds and all acceleration levels agree with desktop through stalls");
    /* screen edges */
    d.sh.cfg.mouse_spi_speed=10;
    for (unsigned k=0;k<30;k++) motion(0,-200);
    for (unsigned k=0;k<30;k++) motion(1,300);
    assert(kernel.x==0 && kernel.y==H-1);
    read_queue(); assert(d.mouse_x==0 && d.mouse_y==H-1); frame();
    stall_then_read(80,7);
    /* a stale publication: the desktop read half the queue, then a frame;
     * the kernel replays the unread half and stays where the motion is */
    for (unsigned k=0;k<20;k++) motion(k&1,(int32_t)(k*3%17)-8);
    int32_t kx=kernel.x, ky=kernel.y;
    unsigned half=queued/2; struct ciuki_input_event rest[512]; memcpy(rest,queue+half,(queued-half)*sizeof(*queue));
    unsigned left=queued-half; queued=half; read_queue(); d.cursor_dirty=1; frame();
    assert(kernel.x==kx && kernel.y==ky);
    memcpy(queue,rest,left*sizeof(*queue)); queued=left; read_queue();
    assert(d.mouse_x==kx && d.mouse_y==ky); frame();
    /* a pointer clip (a captured, clipped window: ClipCursor) */
    fake_channel(10); int i=desk_add_client(&d,10); assert(i>=0);
    d.clients[i].v3_pointer=DESK_V3_CLIP; d.clients[i].v3_clip=(struct desk_box){100,100,200,150};
    d.v3_pointer_window=i+1; motion(0,1); read_queue(); frame();
    assert(kernel.armed && kernel.clip && kernel.clip_x==100 && kernel.clip_w==200);
    for (unsigned round=0;round<4;round++) stall_then_read(60,round+91);
    assert(d.mouse_x>=100 && d.mouse_x<300 && d.mouse_y>=100 && d.mouse_y<250);
    /* relative (DirectInput-style) or hidden pointers disarm */
    d.clients[i].v3_pointer=DESK_V3_CLIP|DESK_V3_RELATIVE; d.cursor_dirty=1; frame(); assert(!kernel.armed);
    d.clients[i].v3_pointer=0; d.v3_pointer_window=0; desk_drop_client(&d,i);
    motion(1,1); read_queue(); frame(); assert(kernel.armed && !kernel.clip);
    /* a shape with another hotspot: re-armed with it, the cursor moves there */
    d.cursor_shape=DESK_CURSOR_TEXT; d.cursor_dirty=1; frame();
    assert(kernel.armed && hw.x==d.mouse_x-kernel.hot_x && kernel.hot_x!=4);
    stall_then_read(50,3);
    d.cursor_shape=DESK_CURSOR_ARROW; d.cursor_dirty=1; frame();
    /* the animated busy cursor stays armed (two-colour hardware frames),
     * also across its frame changes (fx-t31-ui review: no disarm/arm pair) */
    d.cursor_shape=DESK_CURSOR_BUSY; d.cursor_dirty=1; frame(); assert(kernel.armed && kernel.hot_x==15);
    { unsigned before=disarms, sets=hw.sets;
      for (unsigned k=0;k<10;k++) { clock_ns+=100000000ull; frame(); assert(kernel.armed && hw.shown); }
      assert(hw.sets>=sets+8 && disarms==before); }
    stall_then_read(50,5);
    d.cursor_shape=DESK_CURSOR_ARROW; d.cursor_dirty=1; frame();
    /* a client-hidden pointer and the software pointer disarm */
    d.v3_cursor_hidden=1; d.cursor_dirty=1; frame(); assert(!kernel.armed);
    d.v3_cursor_hidden=0; d.cursor_dirty=1; motion(0,2); read_queue(); frame(); frame(); assert(kernel.armed);
    d.sh.cfg.mouse_trails=3; d.cursor_dirty=1; frame(); assert(!d.hw_cursor && !kernel.armed);
    printf("PASS fx-t31-ui pointer track: the kernel's pointer leads the desktop through %u stalls and lands where the desktop puts it "
           "(7 speeds, edges, clip, stale publication, hotspots), disarmed for relative, hidden and software pointers "
           "(publications=%u disarms=%u)\n",agreed,publications,disarms);
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
    desk_render_release(&d); free(d.pixels);
    return 0;
}
