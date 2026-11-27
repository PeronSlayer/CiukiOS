/* fx-t31-ui: animated busy cursors in the hardware pointer. The owner's T23
 * trial of img31c (3ad8ec67, pointer=hw) showed a static busy cursor while
 * the Quake III setup worked: the Standard scheme's Busy and Working roles
 * were static rasters, and any animated or application cursor image forced
 * the software pointer. Now the Standard Busy (IDC_WAIT) and Working in
 * Background (IDC_APPSTARTING) roles are the animated Ciuki .ani cursors
 * (RIFF ACON, 8 frames of 6 jiffies), and the hardware cursor takes each
 * two-colour frame (CURSOR_SET per frame, MOVE alone while the frame is
 * unchanged). Fails on the code before fx-t31-ui: the busy cursor never
 * reloads after 100 ms.
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/desktop/pointer_image.h"
#include "../../../assets/cursors/ciuki_ani.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 320
#define H 240
static struct desktop d;
static uint64_t clock_ns=1000000000ull;
static uint64_t test_clock(void) { return clock_ns; }
void desk_test_profile(const char *name) { (void)name; }
static struct { int shown, loaded, x, y; uint32_t mask[32], image[32]; unsigned sets, moves, hidden_sets; } hw;
static int service(int display,const struct ciuki_accel_request *q)
{
    assert(display==7 && q->size==sizeof(*q));
    if (q->generation!=55) return -EAGAIN;
    switch (q->operation) {
    case CIUKI_ACCEL_QUERY: return 3;
    case CIUKI_ACCEL_OFFSCREEN: return 0;
    case CIUKI_ACCEL_COPY: case CIUKI_ACCEL_FILL: return 0;
    case CIUKI_ACCEL_CURSOR_SET:
        /* fbdev.c: hide, load; with CIUKI_CURSOR_SET_SHOW move and show in
         * the same request (fx-t31-ui review) */
        if (hw.shown && !(q->rect.width&CIUKI_CURSOR_SET_SHOW)) hw.hidden_sets++;
        hw.shown=0; memcpy(hw.mask,q->cursor_mask,sizeof(hw.mask)); memcpy(hw.image,q->cursor_image,sizeof(hw.image));
        hw.loaded=1; hw.sets++;
        if (q->rect.width&CIUKI_CURSOR_SET_SHOW) { hw.x=q->rect.dst_x; hw.y=q->rect.dst_y; hw.shown=1; }
        return 0;
    case CIUKI_ACCEL_CURSOR_MOVE: hw.x=q->rect.dst_x; hw.y=q->rect.dst_y; hw.moves++; return 0;
    case CIUKI_ACCEL_CURSOR_SHOW: if (q->colour && !hw.loaded) return -ENODEV; hw.shown=q->colour!=0; return 0;
    }
    return -EINVAL;
}
static int upload(int display,int surface,const struct ciuki_rect *r) { (void)display; (void)surface; (void)r; return 0; }
static void settle(void)
{
    for (unsigned i=0;i<8;i++) {
        d.now_ns=clock_ns; desk_pointer_tick(&d);
        int r=desk_redraw(&d);
        if (!r && !d.cursor_dirty && !d.damage.count && !d.present_damage.count) return;
    }
    fprintf(stderr,"frames did not settle\n"); abort();
}
/* The expected hardware raster of frame f: the .ani's opaque pixels. */
static void expected(const unsigned char *ani,unsigned bytes,unsigned f,uint32_t mask[32],uint32_t image[32],unsigned *hx,unsigned *hy)
{
    struct desk_pointer_image *p=desk_pointer_decode(ani,bytes,32); assert(p && p->animation.frames==8 && p->size==32);
    assert(p->animation.steps==8 && p->animation.rate[0]==6);
    memset(mask,0,32*4); memset(image,0,32*4);
    for (unsigned y=0;y<32;y++) for (unsigned x=0;x<32;x++) {
        uint32_t v=p->pixels[(size_t)f*1024+y*32+x];
        if ((v>>24)==255u) { mask[y]|=0x80000000u>>x; if (v&0xffffffu) image[y]|=0x80000000u>>x; }
    }
    *hx=p->hot_x[f]; *hy=p->hot_y[f]; free(p);
}
static void run(unsigned shape,const unsigned char *ani,unsigned bytes)
{
    d.cursor_shape=shape; d.cursor_dirty=1; settle();
    assert(d.hw_cursor && hw.shown);
    uint32_t mask[32],image[32],seen[8][32]; unsigned hx,hy;
    for (unsigned f=0;f<8;f++) {
        expected(ani,bytes,f,mask,image,&hx,&hy);
        assert(!memcmp(hw.mask,mask,sizeof(mask)) && !memcmp(hw.image,image,sizeof(image)));
        assert(hw.x==d.mouse_x-(int)hx && hw.y==d.mouse_y-(int)hy && hw.shown && d.hw_cursor);
        memcpy(seen[f],hw.mask,sizeof(hw.mask));
        for (unsigned g=0;g<f;g++) assert(memcmp(seen[g],seen[f],sizeof(seen[f])));   /* every frame differs */
        /* a move within the frame moves only (no reload) */
        unsigned sets=hw.sets, moves=hw.moves;
        clock_ns+=10000000ull; d.mouse_x+=3; desk_cursor_motion(&d); settle();
        assert(hw.sets==sets && hw.moves==moves+1 && hw.x==d.mouse_x-(int)hx);
        /* the next jiffy boundary loads the next frame (6/60 s a frame) */
        clock_ns+=90000000ull; settle();
        assert(hw.sets==sets+1 && hw.shown && d.hw_cursor);
        d.mouse_x-=3; desk_cursor_motion(&d); settle();
    }
    expected(ani,bytes,0,mask,image,&hx,&hy);
    assert(!memcmp(hw.mask,mask,sizeof(mask)));   /* the loop restarts */
}
int main(void)
{
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=upload;
    desk_init(&d,&ops,W,H); desk_shell_enable(&d); d.display=7; d.time_ns=test_clock; d.now_ns=clock_ns;
    d.pixels=calloc((size_t)W*H,4); assert(d.pixels);
    d.accel=service; desk_accel_reset(&d,55);
    d.mouse_x=160; d.mouse_y=120; settle();
    assert(d.hw_cursor && hw.shown);
    hw.hidden_sets=0;
    run(DESK_CURSOR_BUSY,desk_ciuki_busy_ani,sizeof(desk_ciuki_busy_ani));
    run(DESK_CURSOR_ARROW_BUSY,desk_ciuki_working_ani,sizeof(desk_ciuki_working_ani));
    /* fx-t31-ui review: a frame (or shape) change of the shown cursor never
     * leaves it hidden until a later SHOW: no 100 ms flicker */
    assert(!hw.hidden_sets);
    /* the arrow is static again: no animation deadline */
    d.cursor_shape=DESK_CURSOR_ARROW; d.cursor_dirty=1; settle();
    unsigned sets=hw.sets; clock_ns+=1000000000ull; settle(); assert(hw.sets==sets && !d.pointer_next && d.hw_cursor);
    /* A role file browsed in Mouse > Pointers: a colour cursor stays in
     * software, a two-colour one in hardware (role 1 is Busy). */
    static uint32_t argb[1024];
    for (unsigned k=0;k<1024;k++) argb[k]=(k%32)<12 && k/32<12 ? 0xffff00ffu : 0;
    struct desk_pointer_image *role=calloc(1,sizeof(*role)+1024*4); assert(role);
    role->size=32; role->animation.frames=role->animation.steps=1; role->animation.rate[0]=1;
    memcpy(role->pixels,argb,sizeof(argb));
    d.pointer_roles[1]=role; d.cursor_shape=DESK_CURSOR_BUSY; d.cursor_dirty=1; d.cursor_loaded=DESK_CURSOR_COUNT; settle();
    assert(!d.hw_cursor && !hw.shown);
    for (unsigned k=0;k<1024;k++) role->pixels[k]=argb[k] ? ((k%32)<6 ? 0xff000000u : 0xffffffffu) : 0;
    d.cursor_dirty=1; d.cursor_loaded=DESK_CURSOR_COUNT; settle();
    assert(d.hw_cursor && hw.shown && hw.mask[0]==0xfff00000u && hw.image[0]==0x03f00000u);
    d.pointer_roles[1]=NULL; free(role);
    printf("PASS fx-t31-ui animated pointer: Ciuki busy and working cursors animate in the hardware cursor "
           "(8 frames x 100 ms, one CURSOR_SET per frame, moves alone between frames); browsed colour role cursors stay software, two-colour ones use the hardware (sets=%u moves=%u)\n",
           hw.sets,hw.moves);
    for (int k=0;k<DESK_CLIENTS;k++) desk_drop_client(&d,k);
    desk_render_release(&d); free(d.pixels);
    return 0;
}
