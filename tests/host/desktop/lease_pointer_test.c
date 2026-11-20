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
 *  - a mode without a hardware cursor (-EOPNOTSUPP) stops the requests;
 *  - a native holder gets no pointer until it sets one during the lease;
 *  - one [desktop] lease-pointer record per lease (checked by the harness).
 * Fails on the code before fx-gamecursor (no request during a lease).
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../src/kernel/drivers/pointer_track_core.h"
#include "../../../assets/cursors/cursors.h"
#include "../../../assets/cursors/paint.h"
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
static int suspended, no_hw, mode_w=640, mode_h=480;
static struct { int loaded, shown, x, y; unsigned sets, moves, shows, hides, other, refused; uint32_t mask[32], image[32]; } hw;
static int service(int display,const struct ciuki_accel_request *q)
{
    (void)display;
    int cursor=q->operation==CIUKI_ACCEL_CURSOR_SET || q->operation==CIUKI_ACCEL_CURSOR_MOVE ||
               q->operation==CIUKI_ACCEL_CURSOR_SHOW;
    if (suspended) {
        /* proc/grants.c grant_lease_cursor */
        if (!cursor || q->generation!=LEASE_GEN) { hw.refused++; if (!cursor) hw.other++; return -EBUSY; }
        if (no_hw) return -EOPNOTSUPP;
    } else if (q->generation!=55) return -EAGAIN;
    int tracked=kernel.armed && kernel.generation==q->generation;
    switch (q->operation) {
    case CIUKI_ACCEL_QUERY: return 3;
    case CIUKI_ACCEL_OFFSCREEN: case CIUKI_ACCEL_COPY: case CIUKI_ACCEL_FILL: return 0;
    case CIUKI_ACCEL_CURSOR_SET:
        hw.shown=0; hw.loaded=1; hw.sets++;
        memcpy(hw.mask,q->cursor_mask,sizeof(hw.mask)); memcpy(hw.image,q->cursor_image,sizeof(hw.image));
        if (q->rect.width&CIUKI_CURSOR_SET_SHOW) {   /* fbdev.c: the tracker's position wins */
            hw.x=tracked ? kernel.x-kernel.hot_x : q->rect.dst_x; hw.y=tracked ? kernel.y-kernel.hot_y : q->rect.dst_y;
            hw.shown=1; hw.shows++;
        }
        return 0;
    case CIUKI_ACCEL_CURSOR_MOVE:
        hw.x=tracked ? kernel.x-kernel.hot_x : q->rect.dst_x; hw.y=tracked ? kernel.y-kernel.hot_y : q->rect.dst_y;
        hw.moves++; return 0;
    case CIUKI_ACCEL_CURSOR_SHOW:
        if (q->colour && !hw.loaded) return -ENODEV;
        if (q->colour && !hw.shown) hw.shows++;
        if (!q->colour && hw.shown) hw.hides++;
        hw.shown=q->colour!=0; return 0;
    }
    return -EINVAL;
}
static int upload(int display,int surface,const struct ciuki_rect *r) { (void)display; (void)surface; (void)r; return 0; }
/* The kernel side of INPUT_POINTER_TRACK on the current mode. */
static int track(struct desktop *dd,const struct ciuki_pointer_track *t)
{
    (void)dd; assert(t->size==sizeof(*t));
    if (!(t->flags&CIUKI_POINTER_TRACK_ARMED)) { kernel.armed=false; return 0; }
    uint32_t generation=suspended ? LEASE_GEN : 55;
    int w=suspended ? mode_w : 800, h=suspended ? mode_h : 600;
    if (t->generation!=generation) return -EAGAIN;   /* pointer_track.c */
    assert(t->x>=0 && t->x<w && t->y>=0 && t->y<h);
    if (t->flags&CIUKI_POINTER_TRACK_CLIP) assert(t->clip_x>=0 && t->clip_y>=0 && t->clip_x+t->clip_w<=w && t->clip_y+t->clip_h<=h);
    struct ptrack_publish p={.armed=true,.clip=(t->flags&CIUKI_POINTER_TRACK_CLIP)!=0,.generation=t->generation,
        .sequence=t->sequence,.num=t->speed,.x=t->x,.y=t->y,.rx=t->rx,.ry=t->ry,.hot_x=t->hot_x,.hot_y=t->hot_y,
        .width=w,.height=h,.clip_x=t->clip_x,.clip_y=t->clip_y,.clip_w=t->clip_w,.clip_h=t->clip_h};
    ptrack_set(&kernel,&p);
    if (hw.shown) { hw.x=kernel.x-kernel.hot_x; hw.y=kernel.y-kernel.hot_y; }
    return 0;
}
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
    /* a nonexclusive (relative) reader keeps it shown, moved by the desktop only */
    pointer_flags(root,DESK_V3_CLIP|DESK_V3_RELATIVE,640,480); turn(); assert(hw.shown && !kernel.armed);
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
 * positions are mapped; the desktop moves the cursor, the tracker stays off. */
static void scaled_lease(void)
{
    tuple_scale=2; tuple_w=640; tuple_h=480;
    int root=peer(11,42), a=create(root,21,1,320,200);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    request_lease(root,1,320,200);
    d.mouse_x=100; d.mouse_y=50; d.cursor_dirty=1; turn();
    int hx=(int)d.lease_pointer.hot_x, hy=(int)d.lease_pointer.hot_y;
    /* client (100,50) -> leased screen (0+100*2, 40+50*2) */
    assert(hw.shown && hw.x==200-hx && hw.y==140-hy && !kernel.armed);
    motion(0,10); read_queue(); turn();
    assert(hw.x==220-hx && !kernel.armed);
    end_lease();
    tuple_scale=1; tuple_w=640; tuple_h=480;
    puts("PASS fx-gamecursor scaled lease: the position is the client's on the centred, scaled surface; no tracker");
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
}
/* A leased mode without a hardware cursor: no pointer, no retries. */
static void no_hardware_cursor(void)
{
    no_hw=1;
    int root=peer(12,42), a=create(root,22,1,640,480);
    desk_focus(&d,a); for (int i=0;i<DESK_CLIENTS;i++) desk_flush(&d,i);
    request_lease(root,1,640,480);
    unsigned refused=hw.refused, sets=hw.sets;
    turn(); turn(); motion(0,5); read_queue(); turn(); turn();
    assert(!hw.shown && hw.sets==sets && hw.refused==refused && d.lease_pointer.unsupported && d.lease_pointer.errors==1);
    end_lease(); no_hw=0;
    puts("PASS fx-gamecursor no hardware cursor: one refusal, no further requests in that lease");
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
    native_holder();
    desk_render_release(&d);
    free(d.sh.icons); free(d.sh.wall); free(d.sh.background); free(d.v3_links);
    free(d.sh.autoplay.workspace); d.sh.autoplay.workspace=NULL;
    return 0;
}
