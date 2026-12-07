/* fx-gamecursor: the leased program's pointer, through the production
 * desktop (protocol, client, input, compositor) with a fake display service
 * that admits what proc/grants.c admits while a lease suspends the desktop's
 * grant: CURSOR_SET/MOVE/SHOW on the lease's framebuffer generation, every
 * other request -EBUSY. The kernel's motion-time tracker is the production
 * core (drivers/pointer_track_core.h).
 * Checked (Windows 98: ShowCursor count >= 0 shows the pointer, SetCursor
 * shapes apply, an exclusive DirectInput mouse removes it, DirectDraw never
 * hides it; f5-presenter-display.md "Lease pointer"):
 *  - a Win32 holder that never called SetCursor gets the arrow at the lease;
 *  - ShowCursor below 0 hides it, back to 0 shows it again, without a new
 *    shape; SetCursor(IDC_WAIT), SetCursor(NULL) and a program cursor
 *    bitmap reload or hide it; an exclusive DirectInput mouse
 *    (DESK_V3_HIDDEN) hides it and its release shows it;
 *  - only cursor requests on the lease's generation reach the display while
 *    the lease lasts;
 *  - the tracker is armed on the lease's generation and clipped to the
 *    leased screen (and ClipCursor), and the hardware cursor follows every
 *    motion through a desktop stall; a scaled lease maps the position and
 *    leaves the tracker disarmed;
 *  - a native holder gets no pointer until it sets one during the lease;
 *  - one [desktop] lease-pointer record per lease (checked by the harness).
 * fx-gamecursor2:
 *  - a scaled or centred lease arms the tracker with the desktop's map
 *    (CIUKI_POINTER_TRACK_MAP), so the pointer follows each motion between
 *    frames; a relative (non-exclusive) reader keeps the tracker;
 *  - a mode without a hardware cursor shows the kernel's software pointer
 *    (requests succeed); only an older kernel's -EOPNOTSUPP stops them;
 *  - a colour program cursor goes whole as CIUKI_ACCEL_CURSOR_ARGB, an
 *    animated .ani image advances on the lease's clock through the loop
 *    turn (desk_lease_pointer_turn) without composed frames, and a kernel
 *    that refuses the colour request gets the two-colour reduction.
 * fx-hlcursor (Half-Life's 640x480 menu on the T23, upd12p):
 *  - with a kernel tracker that accepts every publication but never moves
 *    the pointer (no "[pointer] track" record in any T23 log; every lease
 *    record there: desktop moves=0, kernel tracked=0), the pointer starts
 *    at the leased screen's corner when the desktop's was outside it and
 *    follows each motion the desktop reads, in the same turn, also across a
 *    new shape; the tracker learns the turn's position before each request.
 * Fails on the code before fx-gamecursor (no request during a lease); the
 * fx-gamecursor2 scenarios fail on the code before it (no map, no ARGB);
 * the fx-hlcursor scenario fails on the code before it (no MOVE while the
 * published tracker record said armed: the pointer stayed at the corner).
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../src/kernel/drivers/pointer_track_core.h"
#include "../../../assets/cursors/cursors.h"
#include "../../../assets/cursors/paint.h"
#include "../../../assets/cursors/ciuki_ani.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEASE_GEN 91u
static struct desktop d;
static struct ptrack kernel;
static uint32_t sequence=5000, token;
static uint64_t clock_ns=1000000000ull;
static uint64_t test_clock(void) { return clock_ns; }
void desk_test_profile(const char *name) { (void)name; }
/* The display: the desktop's own generation 55 until the lease suspends it. */
/* no_hw: the leased mode has no hardware cursor (fx-gamecursor2: the
 * kernel's software pointer answers); old_kernel: a kernel before
 * fx-gamecursor2 (-EOPNOTSUPP without a hardware cursor, CURSOR_ARGB
 * unknown). */
static int suspended, no_hw, old_kernel, mode_w=640, mode_h=480;
/* fx-hlcursor: the T23's tracker: publications accepted, motion never
 * applied, the mover never runs (only the desktop's requests move it). */
static int dead_tracker;
static unsigned publications;
static int cursor_contention;
/* fx-hlmenu4 round 4 (fbdev.c lsc_resend_check): the kernel kept the
 * desktop's pointer during the accelerator's start, its replay failed
 * (the shape never reached the screen), and the desktop's next MOVE or SHOW
 * of the lease is answered -ESTALE once. */
static int stale_once;
/* fx-hlmenu4: the kernel's lease route (proc/lease_input.c) carries the
 * mouse: the desktop reads no motion, pointer_track_route moves an armed
 * tracker, and a publication takes the route's position
 * (pointer_track.c lease_input_route_position). shown_x/shown_y: where the
 * pointer was when it became visible. */
static int route_armed; static int32_t route_x, route_y;
static int shown_x=-1, shown_y=-1;
static struct { int loaded, shown, x, y, software, colour; unsigned sets, moves, shows, hides, other, refused, colours, w, h;
                uint32_t mask[32], image[32], argb[32*32]; } hw;
static void tracker_position(int *x,int *y) { int32_t tx,ty; ptrack_top_left(&kernel,&tx,&ty); *x=tx; *y=ty; }
static int service(int display,const struct ciuki_accel_request *q)
{
    (void)display;
    int cursor=q->operation==CIUKI_ACCEL_CURSOR_SET || q->operation==CIUKI_ACCEL_CURSOR_MOVE ||
               q->operation==CIUKI_ACCEL_CURSOR_SHOW || q->operation==CIUKI_ACCEL_CURSOR_ARGB;
    if (suspended && cursor && cursor_contention) { hw.refused++; return -EBUSY; }
    if (suspended) {
        /* proc/grants.c grant_lease_cursor */
        if (!cursor || q->generation!=LEASE_GEN) { hw.refused++; if (!cursor) hw.other++; return -EBUSY; }
        if (old_kernel && q->operation==CIUKI_ACCEL_CURSOR_ARGB) return -EINVAL;
        if (no_hw && old_kernel) return -EOPNOTSUPP;
        hw.software=no_hw || q->operation==CIUKI_ACCEL_CURSOR_ARGB || (hw.software && q->operation!=CIUKI_ACCEL_CURSOR_SET);
    } else if (q->generation!=55) return -EAGAIN;
    if (suspended && stale_once && (q->operation==CIUKI_ACCEL_CURSOR_SET || q->operation==CIUKI_ACCEL_CURSOR_ARGB))
        stale_once=0;   /* a new shape supersedes the report */
    if (suspended && stale_once && (q->operation==CIUKI_ACCEL_CURSOR_MOVE ||
                                    (q->operation==CIUKI_ACCEL_CURSOR_SHOW && q->colour))) {
        stale_once=0; hw.refused++; return -ESTALE;
    }
    int tracked=kernel.armed && kernel.generation==q->generation;
    switch (q->operation) {
    case CIUKI_ACCEL_QUERY: return 3;
    case CIUKI_ACCEL_OFFSCREEN: case CIUKI_ACCEL_COPY: case CIUKI_ACCEL_FILL: return 0;
    case CIUKI_ACCEL_CURSOR_SET:
        hw.shown=0; hw.loaded=1; hw.sets++; hw.colour=0;
        memcpy(hw.mask,q->cursor_mask,sizeof(hw.mask)); memcpy(hw.image,q->cursor_image,sizeof(hw.image));
        if (q->rect.width&CIUKI_CURSOR_SET_SHOW) {   /* fbdev.c: the tracker's position wins */
            hw.x=q->rect.dst_x; hw.y=q->rect.dst_y;
            if (tracked) tracker_position(&hw.x,&hw.y);
            hw.shown=1; hw.shows++; shown_x=hw.x; shown_y=hw.y;
        }
        return 0;
    case CIUKI_ACCEL_CURSOR_ARGB: {
        /* fx-gamecursor2: abi.h CIUKI_ACCEL_CURSOR_ARGB as proc/grants.c checks it */
        const struct ciuki_accel_write *w=&q->write;
        assert(q->rect.width>=1 && q->rect.width<=32 && q->rect.height>=1 && q->rect.height<=32 && !q->rect.src_x && !q->rect.src_y);
        assert(w->stride>=q->rect.width*4 && !w->source_width && !w->clip_width && !(q->colour&~CIUKI_CURSOR_ARGB_SHOW));
        const uint32_t *src=(const uint32_t *)(uintptr_t)((uint64_t)w->pixels_hi<<32|w->pixels_lo);
        for (unsigned y=0;y<q->rect.height;y++) memcpy(hw.argb+y*q->rect.width,(const uint8_t *)src+y*w->stride,q->rect.width*4);
        hw.w=q->rect.width; hw.h=q->rect.height; hw.loaded=1; hw.colour=1; hw.colours++; hw.shown=0;
        if (q->colour&CIUKI_CURSOR_ARGB_SHOW) {
            hw.x=q->rect.dst_x; hw.y=q->rect.dst_y;
            if (tracked) tracker_position(&hw.x,&hw.y);
            hw.shown=1; hw.shows++;
        }
        return 0; }
    case CIUKI_ACCEL_CURSOR_MOVE:
        hw.x=q->rect.dst_x; hw.y=q->rect.dst_y;
        if (tracked) tracker_position(&hw.x,&hw.y);
        hw.moves++; return 0;
    case CIUKI_ACCEL_CURSOR_SHOW:
        if (q->colour && !hw.loaded) return -ENODEV;
        if (q->colour && !hw.shown) { hw.shows++; shown_x=hw.x; shown_y=hw.y; }
        if (!q->colour && hw.shown) hw.hides++;
        hw.shown=q->colour!=0; return 0;
    }
    return -EINVAL;
}
static int upload(int display,int surface,const struct ciuki_rect *r) { (void)display; (void)surface; (void)r; return 0; }
/* The kernel side of INPUT_POINTER_TRACK on the current mode. */
static unsigned maps;   /* armed publications with CIUKI_POINTER_TRACK_MAP */
static int track(struct desktop *dd,const struct ciuki_pointer_track *t)
{
    (void)dd; assert(t->size==sizeof(*t));
    if (!(t->flags&CIUKI_POINTER_TRACK_ARMED)) { kernel.armed=false; return 0; }
    uint32_t generation=suspended ? LEASE_GEN : 55;
    int map=(t->flags&CIUKI_POINTER_TRACK_MAP)!=0;
    /* pointer_track.c: with a map the space is the desktop's */
    int w=map ? (int)t->space_width : suspended ? mode_w : 800, h=map ? (int)t->space_height : suspended ? mode_h : 600;
    if (t->generation!=generation) return -EAGAIN;   /* pointer_track.c */
    assert(!map || ((t->flags&CIUKI_POINTER_TRACK_CLIP) && t->divisor>=1 && t->scale>=1 && w==800 && h==600));
    assert(t->x>=0 && t->x<w && t->y>=0 && t->y<h);
    if (t->flags&CIUKI_POINTER_TRACK_CLIP) assert(t->clip_x>=0 && t->clip_y>=0 && t->clip_x+t->clip_w<=w && t->clip_y+t->clip_h<=h);
    struct ptrack_publish p={.armed=true,.clip=(t->flags&CIUKI_POINTER_TRACK_CLIP)!=0,.generation=t->generation,
        .sequence=t->sequence,.num=t->speed,
        .threshold1=t->threshold1,.threshold2=t->threshold2,.acceleration=t->acceleration,.x=t->x,.y=t->y,.rx=t->rx,.ry=t->ry,.hot_x=t->hot_x,.hot_y=t->hot_y,
        .width=w,.height=h,.clip_x=t->clip_x,.clip_y=t->clip_y,.clip_w=t->clip_w,.clip_h=t->clip_h,
        .map=map,.map_x=t->map_x,.map_y=t->map_y,.origin_x=t->origin_x,.origin_y=t->origin_y,
        .divisor=(int32_t)t->divisor,.scale=(int32_t)t->scale};
    if (route_armed) { p.x=route_x; p.y=route_y; p.exact=true; }   /* fx-hlmenu4: pointer_track.c */
    ptrack_set(&kernel,&p);
    if (map) maps++;
    publications++;
    if (hw.shown && !dead_tracker) tracker_position(&hw.x,&hw.y);
    return 0;
}
static struct ciuki_input_event queue[512];
static unsigned queued;
static void motion(unsigned axis,int32_t delta)
{
    struct ciuki_input_event e={.sequence=++sequence,.type=CIUKI_INPUT_MOTION,.monotonic_ns=clock_ns};
    if (axis) e.value2=delta; else e.value=delta;
    if (!dead_tracker && ptrack_motion(&kernel,axis,delta,e.sequence) && hw.shown) tracker_position(&hw.x,&hw.y);
    assert(queued<512); queue[queued++]=e;
}
static void read_queue(void)
{
    for (unsigned k=0;k<queued;k++) { d.now_ns=clock_ns; desk_input(&d,&queue[k]); }
    queued=0;
}
static void turn(void) { clock_ns+=20000000ull; d.now_ns=clock_ns; (void)desk_redraw(&d); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i); }
/* v3 wire, as test_v3's harness builds it. */
static void msg(struct ciuki_message *m, unsigned op, unsigned n, unsigned id, unsigned gen)
{ desk_v3_message(m,op,n,++token,id,gen); m->sender_pid=42; }
static int peer(int fd, unsigned pid)
{
    fake_channel(fd); int root=desk_add_client(&d,fd); assert(root>=0);
    struct ciuki_message m; desk_v3_message(&m,DESK_HELLO,0,0,0,0); m.sender_pid=pid;
    assert(!desk_v3_receive(&d,root,&m)); return root;
}
static int create(int root, int fd, unsigned id, unsigned width, unsigned height)
{
    fake_surface(fd,width,height,0x203040);
    struct ciuki_message m; msg(&m,DESK_CREATE_WINDOW,40,id,1); m.fd_count=1; m.fds[0]=fd;
    desk_put32(m.data+16,DESK_V3_POPUP); desk_put32(m.data+28,0); desk_put32(m.data+32,0);
    desk_put32(m.data+36,width); desk_put32(m.data+40,height); desk_put32(m.data+44,1); desk_put32(m.data+48,4); memcpy(m.data+52,"Game",4);
    assert(!desk_v3_receive(&d,root,&m));
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].v3_peer==(unsigned)root+1 && d.clients[i].v3_id==id) return i;
    assert(0); return -1;
}
static unsigned tuple_scale=1, tuple_w=640, tuple_h=480;
static int lease(struct desktop *p,uint32_t pid,int acquire,uint32_t w,uint32_t h,uint32_t bpp,uint32_t gen)
{
    (void)pid; (void)bpp; (void)gen;
    if (acquire) {
        /* display_present.c grant: the cursor hidden, the desktop suspended */
        suspended=1; hw.shown=0; kernel.armed=false;
        p->v3_lease_tuple=(struct desk_lease_tuple){.token=7,.generation=LEASE_GEN,.mode=0x111,.scale=tuple_scale,
            .surface={w,h,w*2,w*h*2,CIUKI_PRESENT_RGB565},.native_width=tuple_w,.native_height=tuple_h,.native_bpp=16};
        p->hw_cursor=p->hw_cursor_shown=0; p->cursor_loaded=DESK_CURSOR_COUNT; p->cursor_valid=0; p->cursor_dirty=1;
    } else {
        /* revoke: hidden and disarmed in the kernel, the desktop resumed */
        suspended=0; hw.shown=0; kernel.armed=false;
    }
    return 0;
}
static void request_lease(int root,unsigned id,unsigned w,unsigned h)
{
    struct ciuki_message m; msg(&m,DESK_V3_LEASE,16,id,1);
    desk_put32(m.data+16,1); desk_put32(m.data+20,w); desk_put32(m.data+24,h); desk_put32(m.data+28,16);
    assert(!desk_v3_receive(&d,root,&m)); assert(d.v3_lease_state==1);
}
static void set_cursor(int root,unsigned shape,unsigned index,int count)
{
    struct ciuki_message m; msg(&m,DESK_SET_CURSOR,12,1,1);
    desk_put32(m.data+16,shape); desk_put32(m.data+20,index); desk_put32(m.data+24,(uint32_t)count);
    assert(!desk_v3_receive(&d,root,&m));
}
static void pointer_flags(int root,unsigned flags,unsigned w,unsigned h)
{
    struct ciuki_message m; msg(&m,DESK_V3_POINTER,20,1,1);
    desk_put32(m.data+16,flags); desk_put32(m.data+28,w); desk_put32(m.data+32,h);
    assert(!desk_v3_receive(&d,root,&m));
}
static int bit(const uint32_t *rows,unsigned x,unsigned y) { return (rows[y]>>(31-x))&1u; }
static void end_lease(void)
{
    desk_v3_revoke(&d); assert(!d.v3_lease_state);
    turn();   /* the record, then the desktop's own pointer again */
    assert(!d.lease_pointer.generation);
}
static void win32_holder(void)
{
    int root=peer(10,42), a=create(root,20,1,640,480);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    d.mouse_x=320; d.mouse_y=240; turn();
    unsigned other_before=hw.other;
    request_lease(root,1,640,480); assert(suspended && !hw.shown);
    /* the arrow, shown at once with SET_SHOW, at the pointer minus its hotspot */
    turn();
    assert(hw.shown && hw.sets>=1 && hw.x==320-(int)d.lease_pointer.hot_x && hw.y==240-(int)d.lease_pointer.hot_y);
    assert(d.lease_pointer.shows==1 && d.lease_pointer.shapes==1 && d.lease_pointer.hidden==0);
    /* tracker armed on the lease, clipped to the leased screen */
    motion(0,3); read_queue(); turn();
    assert(kernel.armed && kernel.generation==LEASE_GEN && kernel.clip && kernel.clip_w==640 && kernel.clip_h==480);
    /* through a desktop stall the hardware cursor follows each motion */
    for (unsigned k=0;k<60;k++) motion(k&1,(int32_t)((k*7)%23)-11);
    int32_t kx=kernel.x, ky=kernel.y;
    assert(hw.x==kx-kernel.hot_x && hw.y==ky-kernel.hot_y);
    read_queue(); assert(d.mouse_x==kx && d.mouse_y==ky); turn();
    assert(hw.shown && hw.x==d.mouse_x-kernel.hot_x);
    /* the leased screen bounds it, as the desktop's confinement does */
    for (unsigned k=0;k<20;k++) motion(0,200);
    assert(kernel.x==639); read_queue(); assert(d.mouse_x==639); turn();
    unsigned sets=hw.sets;
    /* ShowCursor(FALSE): count -1 hides it; ShowCursor(TRUE) shows it again without a new shape */
    set_cursor(root,DESK_CURSOR_ARROW,0,-1); turn();
    assert(!hw.shown && d.lease_pointer.hides==1 && !kernel.armed);
    set_cursor(root,DESK_CURSOR_ARROW,0,0); turn();
    assert(hw.shown && hw.sets==sets && d.lease_pointer.shows==2);
    /* SetCursor(IDC_WAIT): the hourglass shape */
    set_cursor(root,DESK_CURSOR_BUSY,0,0); turn();
    assert(hw.shown && hw.sets==sets+1 && d.lease_pointer.shapes==2);
    struct desk_cursor_raster busy=*desk_generic_cursor(DESK_CURSOR_BUSY);
    assert(!memcmp(hw.mask,busy.mask,sizeof(hw.mask)));
    /* the program's own cursor bitmap (LoadCursor from its resources) */
    fake_surface(30,32,32,0);
    {   uint32_t *px=fake_ops.map(30,PROT_READ); assert(px);   /* the fake maps writable memory */
        for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) px[y*32+x]=x<8 ? 0xffffffffu : 0xff000000u;
        fake_ops.unmap(px,4096); }
    struct ciuki_message m; msg(&m,DESK_V3_CURSOR_BITMAP,12,1,1); m.fd_count=1; m.fds[0]=30;
    desk_put32(m.data+16,1); desk_put32(m.data+20,2); desk_put32(m.data+24,3); assert(!desk_v3_receive(&d,root,&m));
    set_cursor(root,DESK_CURSOR_ARROW,1,0); turn();
    assert(hw.shown && hw.sets==sets+2 && d.lease_pointer.hot_x==2 && d.lease_pointer.hot_y==3);
    assert(bit(hw.mask,0,0) && bit(hw.image,0,0) && bit(hw.mask,9,0) && !bit(hw.image,9,0) && !bit(hw.mask,20,20));
    /* SetCursor(NULL): USER sends count -1 */
    set_cursor(root,DESK_CURSOR_ARROW,0,-1); turn(); assert(!hw.shown);
    set_cursor(root,DESK_CURSOR_ARROW,0,0); turn(); assert(hw.shown);
    /* ClipCursor: the tracker's clip is the holder's rectangle on the leased screen */
    pointer_flags(root,DESK_V3_CLIP,100,80); motion(1,1); read_queue(); turn();
    assert(kernel.armed && kernel.clip_w==100 && kernel.clip_h==80);
    /* an exclusive DirectInput mouse hides it; its release shows it */
    pointer_flags(root,DESK_V3_CAPTURE|DESK_V3_CLIP|DESK_V3_RELATIVE|DESK_V3_HIDDEN,640,480); turn();
    assert(!hw.shown && !kernel.armed && d.lease_pointer.hidden);
    unsigned hides=d.lease_pointer.hides;
    pointer_flags(root,0,0,0); turn();
    assert(hw.shown && d.lease_pointer.hides==hides && !d.lease_pointer.hidden);
    /* a nonexclusive (relative) reader keeps it shown; fx-gamecursor2: the
     * tracker stays armed (the desktop's clamped position is the same) */
    pointer_flags(root,DESK_V3_CLIP|DESK_V3_RELATIVE,640,480); turn(); assert(hw.shown && kernel.armed);
    motion(0,-7); assert(hw.x==kernel.x-kernel.hot_x); read_queue(); turn();
    pointer_flags(root,0,0,0); turn();
    /* nothing but cursor requests reached the display during the lease */
    assert(hw.other==other_before);
    end_lease();
    assert(!suspended && !kernel.armed);
    printf("PASS fx-gamecursor win32 holder: arrow at the lease, ShowCursor count, SetCursor shapes and bitmap, "
           "SetCursor(NULL), ClipCursor, DirectInput exclusive hide, tracker on the lease generation "
           "(sets=%u moves=%u shows=%u hides=%u refused=%u)\n",hw.sets,hw.moves,hw.shows,hw.hides,hw.refused);
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
}
/* A 320x200 surface at scale 2 on a 640x400 mode inside a 640x480 one:
 * positions are mapped; fx-gamecursor2: the tracker is armed with the map
 * and moves the pointer at each motion, between the desktop's frames. */
static void scaled_lease(void)
{
    tuple_scale=2; tuple_w=640; tuple_h=480;
    int root=peer(11,42), a=create(root,21,1,320,200);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    request_lease(root,1,320,200);
    d.mouse_x=100; d.mouse_y=50; d.cursor_dirty=1; turn();
    int hx=(int)d.lease_pointer.hot_x, hy=(int)d.lease_pointer.hot_y;
    /* client (100,50) -> leased screen (0+100*2, 40+50*2) */
    assert(hw.shown && hw.x==200-hx && hw.y==140-hy);
    unsigned before=maps;
    motion(0,1); read_queue(); turn();
    assert(kernel.armed && kernel.map && kernel.scale==2 && kernel.divisor==1 && kernel.map_y==40 && maps>before);
    assert(kernel.clip && kernel.clip_w==320 && kernel.clip_h==200);
    /* a desktop stall: every motion moves the pointer, mapped (x2, +40) */
    for (int k=0;k<9;k++) motion(0,1);
    assert(hw.x==2*110-hx && hw.y==40+2*50-hy);
    /* Default acceleration doubles 7 counts to 14 before the lease map. */
    motion(1,7); assert(hw.y==40+2*64-hy);
    read_queue(); turn();
    assert(d.mouse_x==110 && d.mouse_y==64 && hw.x==220-hx && hw.y==168-hy);
    /* the leased surface's edge bounds it (desk_lease_pointer_confine) */
    for (int k=0;k<10;k++) motion(0,100);
    assert(kernel.x==319 && hw.x==2*319-hx);
    read_queue(); turn(); assert(d.mouse_x==319);
    end_lease();
    tuple_scale=1; tuple_w=640; tuple_h=480;
    puts("PASS fx-gamecursor2 scaled lease: the tracker maps the desktop's position onto the centred, scaled surface at every motion");
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
}
/* fx-gamecursor2: a leased mode without a hardware cursor shows the
 * kernel's software pointer; a kernel before it refused once, and the
 * desktop then stopped its requests for that lease. */
static void no_hardware_cursor(void)
{
    no_hw=1;
    int root=peer(12,42), a=create(root,22,1,640,480);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    request_lease(root,1,640,480);
    turn(); motion(0,5); read_queue(); turn();
    assert(hw.shown && hw.software && !d.lease_pointer.unsupported && !d.lease_pointer.errors && kernel.armed);
    end_lease();
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
    old_kernel=1;
    root=peer(13,42); a=create(root,23,1,640,480);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    request_lease(root,1,640,480);
    unsigned refused=hw.refused, sets=hw.sets;
    turn(); turn(); motion(0,5); read_queue(); turn(); turn();
    assert(!hw.shown && hw.sets==sets && hw.refused==refused && d.lease_pointer.unsupported && d.lease_pointer.errors==1);
    end_lease(); no_hw=0; old_kernel=0;
    puts("PASS fx-gamecursor2 no hardware cursor: the software pointer is shown; an older kernel's refusal stops the requests");
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
}
/* fx-gamecursor2: colour and animated program cursors over a lease. */
static void colour_cursors(void)
{
    int root=peer(14,42), a=create(root,24,1,640,480);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    d.mouse_x=200; d.mouse_y=100; turn();
    request_lease(root,1,640,480); turn();
    assert(hw.shown && !hw.colour);
    /* a colour .cur (CreateIconIndirect with a colour bitmap): red with a
     * translucent edge, hotspot (4,5) */
    fake_surface(31,32,32,0);
    {   uint32_t *px=fake_ops.map(31,PROT_READ); assert(px);
        for (unsigned y=0;y<32;y++) for (unsigned x=0;x<32;x++) px[y*32+x]=y<12 && x<12 ? 0xffd02010u : y<14 && x<14 ? 0x80d02010u : 0;
        fake_ops.unmap(px,4096); }
    struct ciuki_message m; msg(&m,DESK_V3_CURSOR_BITMAP,12,1,1); m.fd_count=1; m.fds[0]=31;
    desk_put32(m.data+16,2); desk_put32(m.data+20,4); desk_put32(m.data+24,5); assert(!desk_v3_receive(&d,root,&m));
    unsigned colours=hw.colours;
    set_cursor(root,DESK_CURSOR_ARROW,2,0); turn();
    assert(hw.shown && hw.colour && hw.colours==colours+1 && hw.w==32 && hw.h==32);
    assert(hw.argb[0]==0xffd02010u && hw.argb[12*32+12]==0x80d02010u && hw.argb[31*32+31]==0);
    assert(hw.x==200-4 && hw.y==100-5 && d.lease_pointer.colours==1 && kernel.armed && kernel.hot_x==4);
    motion(0,3); assert(hw.x==203-4);
    read_queue(); turn(); assert(hw.colours==colours+1);   /* the same shape is not sent again */
    /* back to a two-colour system shape: CURSOR_SET (the hardware cursor where there is one) */
    set_cursor(root,DESK_CURSOR_ARROW,0,0); turn(); assert(hw.shown && !hw.colour);
    /* an animated .ani (the Ciuki busy pointer) as the program's cursor 3:
     * its frames run on the lease's clock through the loop turn alone */
    /* (DESK_V3_CURSOR_FILE installs it into the window's client) */
    assert(!desk_pointer_install(&d,a,3,desk_ciuki_busy_ani,sizeof(desk_ciuki_busy_ani),32));
    set_cursor(root,DESK_CURSOR_ARROW,3,0); turn();
    unsigned first=hw.colours+hw.sets, frames=d.lease_pointer.frames;
    assert(hw.shown && d.lease_pointer.next_ns>clock_ns && d.lease_pointer.anim);
    for (unsigned k=0;k<40;k++) {
        clock_ns=d.lease_pointer.next_ns ? d.lease_pointer.next_ns : clock_ns+20000000ull; d.now_ns=clock_ns;
        desk_lease_pointer_turn(&d);   /* desktop.c: every loop turn of a lease */
    }
    assert(d.lease_pointer.frames>=frames+10 && hw.colours+hw.sets>=first+10 && hw.shown);
    /* a kernel without CIUKI_ACCEL_CURSOR_ARGB: the two-colour reduction */
    old_kernel=1;
    set_cursor(root,DESK_CURSOR_ARROW,2,0); turn();
    assert(hw.shown && !hw.colour && d.lease_pointer.colour_refused);
    assert(bit(hw.mask,0,0) && !bit(hw.mask,20,20));
    old_kernel=0;
    end_lease();
    printf("PASS fx-gamecursor2 colour cursors: CIUKI_ACCEL_CURSOR_ARGB with the program's pixels and hotspot, "
           ".ani frames on the lease clock (frames=%u), two-colour fallback on an older kernel\n",hw.colours);
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
}
/* A native full-screen program (gfxdemo, a libdeskui client) keeps no
 * pointer until it sets one during its lease. */
static void native_holder(void)
{
    fake_channel(40); int n=desk_add_client(&d,40); assert(n>=0);
    struct desk_client *c=&d.clients[n];
    c->pid=50; c->window=1; c->window_id=777; c->frame=(struct desk_box){0,0,640,480};
    c->hello=1; c->version=DESK_SHELL_VERSION; c->minor=0;   /* a native v2 client after its HELLO */
    c->cursor_serial=0;
    d.v3_lease_state=1; d.v3_lease_pid=50; d.v3_lease_window=777; d.v3_lease_w=640; d.v3_lease_h=480;
    d.v3_lease_tuple=(struct desk_lease_tuple){.token=9,.generation=LEASE_GEN,.scale=1,
        .surface={640,480,2560,640*480*4,CIUKI_PRESENT_XRGB8888},.native_width=640,.native_height=480,.native_bpp=32};
    suspended=1; hw.shown=0; d.cursor_dirty=1;
    unsigned sets=hw.sets;
    turn(); turn(); assert(!hw.shown && hw.sets==sets && !d.lease_pointer.shows);
    /* the program sets a pointer (v2 DESK_SET_CURSOR) while it holds the lease */
    struct ciuki_message m={0}; m.length=8; m.data[0]=DESK_SHELL_VERSION; m.data[1]=DESK_SET_CURSOR;
    desk_put32(m.data+4,DESK_CURSOR_CROSSHAIR); m.sender_pid=50;
    desk_receive(&d,n,&m);
    turn(); assert(hw.shown && hw.sets==sets+1 && d.lease_pointer.shows==1);
    d.v3_lease_state=0; d.v3_lease_pid=0; d.v3_lease_window=0; memset(&d.v3_lease_tuple,0,sizeof(d.v3_lease_tuple));
    suspended=0; turn();
    assert(!d.lease_pointer.generation && !c->cursor_serial);   /* it asks again in its next lease */
    puts("PASS fx-gamecursor native holder: no pointer until it sets one during the lease");
    desk_drop_client(&d,n);
}
/* fx-hlcursor: the leased pointer follows the mouse without the kernel's
 * motion-time mover (T23 upd12p: Half-Life's launcher menu, 640x480x16 on a
 * 1024x768 desktop; the desktop pointer was outside the leased screen). */
static void refused_replacement_hide(void)
{
    int root=peer(16,42), a=create(root,26,1,640,480);
    desk_focus(&d,a); turn(); request_lease(root,1,640,480); turn();
    assert(hw.shown && d.lease_pointer.shown);
    for (unsigned colour=0;colour<2;colour++) {
        if (colour) assert(!desk_pointer_install(&d,a,3,desk_ciuki_busy_ani,sizeof(desk_ciuki_busy_ani),32));
        unsigned sets=hw.sets, colours=hw.colours, hides=hw.hides, refused=hw.refused;
        cursor_contention=1;
        set_cursor(root,DESK_CURSOR_BUSY,colour ? 3 : 0,0); turn();
        assert(hw.refused>refused && hw.shown && d.lease_pointer.shown && !d.lease_pointer.loaded);
        assert(hw.sets==sets && hw.colours==colours);
        set_cursor(root,DESK_CURSOR_BUSY,colour ? 3 : 0,-1); turn();
        assert(hw.shown);   /* contention still owns admission */
        /* The first owed HIDE is refused too; the next one must survive. */
        clock_ns=d.lease_pointer.retry_ns; turn();
        assert(hw.shown && d.lease_pointer.shown && hw.hides==hides);
        cursor_contention=0; clock_ns=d.lease_pointer.retry_ns; turn();
        assert(!hw.shown && !d.lease_pointer.shown && hw.hides==hides+1);
        assert(hw.sets==sets && hw.colours==colours);
        set_cursor(root,DESK_CURSOR_ARROW,0,0); turn(); assert(hw.shown);
    }
    end_lease();
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
    puts("PASS fx-cxrevdisp cursor: refused SET/ARGB replacement retains old visibility through refused HIDE and release of contention");
}
/* fx-hlmenu4: the routed mouse (lease_input_divert -> pointer_track_route). */
static void route_motion(int32_t x,int32_t y)
{
    route_x=x; route_y=y;
    if (kernel.armed) { kernel.x=x; kernel.y=y; kernel.serial++; if (hw.shown) tracker_position(&hw.x,&hw.y); }
}
/* fx-hlmenu4 (T23 upd13r boot 151, Half-Life's launcher): with the route
 * armed the desktop's position stays where the route began (the centre).
 * Every place the pointer becomes visible, and every shape change over the
 * owner-drawn buttons, is the routed position: never the stale centre. */
static void routed_holder(void)
{
    int root=peer(16,42), a=create(root,26,1,640,480);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    d.mouse_x=320; d.mouse_y=240; d.cursor_dirty=1; turn();
    request_lease(root,1,640,480);
    route_armed=1; route_x=320; route_y=240;
    turn();
    int hx=(int)d.lease_pointer.hot_x, hy=(int)d.lease_pointer.hot_y;
    assert(hw.shown && shown_x==320-hx && shown_y==240-hy && kernel.armed);
    /* the user moves to a menu text; the desktop reads nothing */
    route_motion(90,190);
    assert(d.mouse_x==320 && hw.x==90-hx && hw.y==190-hy);
    /* SetCursor over the buttons: new hotspots, the pointer stays */
    for (int k=0;k<6;k++) {
        set_cursor(root,k&1 ? DESK_CURSOR_ARROW : DESK_CURSOR_BUSY,0,0); turn();
        hx=(int)d.lease_pointer.hot_x; hy=(int)d.lease_pointer.hot_y;
        assert(hw.shown && hw.x==90-hx && hw.y==190-hy);
    }
    /* ShowCursor(FALSE), a routed motion while hidden, ShowCursor(TRUE): it
     * appears where the mouse is (before: a turn at the stale centre) */
    set_cursor(root,DESK_CURSOR_ARROW,0,-1); turn();
    assert(!hw.shown && !kernel.armed);
    route_motion(400,300);
    shown_x=shown_y=-1;
    set_cursor(root,DESK_CURSOR_ARROW,0,0); turn();
    hx=(int)d.lease_pointer.hot_x; hy=(int)d.lease_pointer.hot_y;
    assert(hw.shown && shown_x==400-hx && shown_y==300-hy && hw.x==400-hx);
    /* hidden, then a new shape shown with SET_SHOW: the routed position too */
    set_cursor(root,DESK_CURSOR_ARROW,0,-1); turn(); assert(!hw.shown);
    route_motion(500,100);
    shown_x=shown_y=-1;
    set_cursor(root,DESK_CURSOR_BUSY,0,0); turn();
    hx=(int)d.lease_pointer.hot_x; hy=(int)d.lease_pointer.hot_y;
    assert(hw.shown && shown_x==500-hx && shown_y==100-hy);
    route_armed=0;
    end_lease();
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
    puts("PASS fx-hlmenu4 routed holder: with the lease route armed the pointer is shown, reshaped and shown again at the routed position, never at the desktop's stale centre");
}
/* fx-hlmenu4 round 4 (review F4): a pointer the kernel kept during the
 * accelerator's start and then failed to apply (not busy) is reported at
 * the desktop's next MOVE or SHOW (-ESTALE): the desktop sends its shape
 * again in the same turn, shown at the pointer, and the lease keeps its
 * pointer (no "unsupported"). Before, the desktop believed it loaded and
 * shown and the pointer stayed hidden until the next shape change. */
static void stale_resend(void)
{
    int root=peer(17,42), a=create(root,27,1,640,480);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    d.mouse_x=320; d.mouse_y=240; d.cursor_dirty=1; turn();
    request_lease(root,1,640,480); turn();
    assert(hw.shown && d.lease_pointer.loaded && d.lease_pointer.shown);
    /* the kept SET_SHOW was answered 0, its replay at the accelerator's ready failed */
    hw.shown=0; hw.loaded=0; stale_once=1;
    unsigned sets=hw.sets, resends=d.lease_pointer.resends;
    motion(0,9); read_queue(); turn();
    int hx=(int)d.lease_pointer.hot_x, hy=(int)d.lease_pointer.hot_y;
    printf("TRACE fx-hlmenu4 round 4 stale: shown=%d sets=+%u resends=+%u errors=%u last_error=%d unsupported=%d\n",
           hw.shown,hw.sets-sets,d.lease_pointer.resends-resends,d.lease_pointer.errors,d.lease_pointer.last_error,
           d.lease_pointer.unsupported);
    assert(!stale_once && hw.shown && hw.loaded && hw.sets==sets+1 && d.lease_pointer.resends==resends+1);
    assert(hw.x==d.mouse_x-hx && hw.y==d.mouse_y-hy && !d.lease_pointer.unsupported && d.lease_pointer.last_error==-ESTALE);
    /* hidden (ShowCursor FALSE) while the report is owed: the hide passes,
     * the show that follows gets -ESTALE and sends the shape */
    set_cursor(root,DESK_CURSOR_ARROW,0,-1); turn(); assert(!hw.shown);
    hw.loaded=0; stale_once=1; sets=hw.sets;
    set_cursor(root,DESK_CURSOR_ARROW,0,0); turn();
    assert(!stale_once && hw.shown && hw.loaded && hw.sets==sets+1 && !d.lease_pointer.unsupported);
    /* a new shape before any report: the SET supersedes it, nothing refused */
    stale_once=1; unsigned refused=hw.refused;
    set_cursor(root,DESK_CURSOR_BUSY,0,0); turn();
    assert(!stale_once && hw.shown && hw.refused==refused);
    end_lease();
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
    puts("PASS fx-hlmenu4 round 4 stale pointer: a kept pointer the kernel failed to apply is reported (-ESTALE) and the desktop sends it again in the same turn; the lease keeps its pointer");
}
static void dead_tracker_lease(void)
{
    dead_tracker=1;
    int root=peer(15,42), a=create(root,25,1,640,480);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    d.mouse_x=760; d.mouse_y=560; d.cursor_dirty=1; turn();
    request_lease(root,1,640,480); turn();
    int hx=(int)d.lease_pointer.hot_x, hy=(int)d.lease_pointer.hot_y;
    /* confined to the leased screen (desk_lease_pointer_confine): the corner */
    assert(d.mouse_x==639 && d.mouse_y==479 && hw.shown && hw.x==639-hx && hw.y==479-hy);
    unsigned moves=hw.moves, desk_moves=d.lease_pointer.moves, published=publications;
    /* the user moves into the menu: every turn the pointer is where the desktop's is */
    for (int k=0;k<12;k++) {
        motion(0,-25); motion(1,-15); read_queue(); turn();
        assert(hw.shown && hw.x==d.mouse_x-hx && hw.y==d.mouse_y-hy);
        assert(kernel.armed && kernel.generation==LEASE_GEN && kernel.x==d.mouse_x && kernel.y==d.mouse_y);
    }
    assert(d.mouse_x<639 && d.mouse_y<479);
    assert(hw.moves>=moves+12 && d.lease_pointer.moves>=desk_moves+12 && publications>=published+12);
    /* SetCursor(IDC_WAIT) with a motion in the same turn: the new shape at the new place */
    set_cursor(root,DESK_CURSOR_BUSY,0,0); motion(0,7); read_queue(); turn();
    hx=(int)d.lease_pointer.hot_x; hy=(int)d.lease_pointer.hot_y;
    assert(hw.shown && hw.x==d.mouse_x-hx && hw.y==d.mouse_y-hy && kernel.hot_x==hx);
    /* no motion: no request */
    unsigned still=hw.moves; turn(); turn(); assert(hw.moves==still);
    end_lease();
    dead_tracker=0;
    printf("PASS fx-hlcursor dead tracker: the leased pointer starts at the corner and follows every motion "
           "the desktop reads (moves=%u publications=%u)\n",hw.moves-moves,publications-published);
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=upload;
    desk_init(&d,&ops,800,600); desk_shell_enable(&d); d.time_ns=test_clock; d.now_ns=clock_ns;
    fake_surface(1,800,600,0); d.output=1; d.pixels=fake_ops.map(1,PROT_READ); assert(d.pixels);
    d.display=7; d.accel=service; d.pointer_track=track; d.v3_lease=lease; desk_accel_reset(&d,55);
    win32_holder();
    scaled_lease();
    no_hardware_cursor();
    colour_cursors();
    native_holder();
    refused_replacement_hide();
    dead_tracker_lease();
    routed_holder();
    stale_resend();   /* fx-hlmenu4 round 4 */
    desk_render_release(&d);
    sh_icons_free(&d); free(d.sh.wall); free(d.sh.background); free(d.v3_links);
    free(d.sh.autoplay.workspace); d.sh.autoplay.workspace=NULL;
    return 0;
}
