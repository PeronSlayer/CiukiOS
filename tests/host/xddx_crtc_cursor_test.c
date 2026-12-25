/* Production CRTC cursor fanout; identity native presenter, not X protocol.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86Crtc.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx port;
static ScrnInfoRec scrn;
static DevUnion privates[8];
static int live, allocations, fail;
static unsigned loads[2], hides[2], shows[2], colors[2], moves[2];
static Bool fail_upload;
static int position[2][2];
static CARD32 uploaded[2][4096];
static unsigned char source[512],mask[512];
static void *allocate(void *ctx,size_t n)
{ (void)ctx;if(++allocations==fail)return NULL;void *p=malloc(n);if(p)live++;return p; }
static void release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;assert(live);live--;free(p); }
static uint64_t now(void *ctx){(void)ctx;return 0;}
static const struct xddx_services services={.alloc=allocate,.free=release,.now_us=now};
static void show(xf86CrtcPtr c){shows[(uintptr_t)c->driver_private]++;}
static void hide(xf86CrtcPtr c){hides[(uintptr_t)c->driver_private]++;}
static void move(xf86CrtcPtr c,int x,int y)
{ unsigned n=(uintptr_t)c->driver_private;moves[n]++;position[n][0]=x;position[n][1]=y; }
static void load(xf86CrtcPtr c,CARD32 *image)
{
    unsigned n=(uintptr_t)c->driver_private;loads[n]++;
    if (fail_upload) { port.fault = "cursor_upload_failed"; return; }
    xf86CursorInfoPtr info=port.screens[0].cursor;
    memcpy(uploaded[n],image,(unsigned)info->MaxWidth*(unsigned)info->MaxHeight*4);
}
static void mono(xf86CrtcPtr c,CARD8 *image)
{ loads[(uintptr_t)c->driver_private]++;assert(!memcmp(image,port.screens[0].cursor_bits,
    (unsigned)port.screens[0].cursor->MaxWidth*(unsigned)port.screens[0].cursor->MaxHeight/4)); }
static void color(xf86CrtcPtr c,int bg,int fg)
{ colors[(uintptr_t)c->driver_private]++;assert(bg==0x123456 && fg==0xabcdef); }
static const xf86CrtcFuncsRec argb_funcs={.show_cursor=show,.hide_cursor=hide,.set_cursor_position=move,.load_cursor_argb=load};
static const xf86CrtcFuncsRec mono_funcs={.show_cursor=show,.hide_cursor=hide,.set_cursor_position=move,
    .load_cursor_image=mono,.set_cursor_colors=color};
static const xf86CrtcConfigFuncsRec config_funcs={0};
static void clear_counts(void)
{ memset(loads,0,sizeof(loads));memset(hides,0,sizeof(hides));memset(shows,0,sizeof(shows));memset(moves,0,sizeof(moves)); }
int main(void)
{
    struct xddx_screen *screen=&port.screens[0];
    port.sv=&services;port.alloc_owner=1;port.current=screen;port.state=XDDX_ACTIVE;xddx_current=&port;
    scrn.privates=privates;scrn.pScreen=&screen->screen;scrn.vtSema=TRUE;
    xf86Screens[0]=&scrn;screen->used=true;screen->scrn=&scrn;
    xf86CrtcConfigInit(&scrn,&config_funcs);xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);assert(c);
    xf86CrtcPtr a=xf86CrtcCreate(&scrn,&argb_funcs),b=xf86CrtcCreate(&scrn,&argb_funcs);assert(a && b);
    a->enabled=TRUE;a->driver_private=(void *)0;b->driver_private=(void *)1;
    b->x=20;b->y=30;
    /* Pinned cursor positioning clips against each active CRTC mode. */
    a->mode.HDisplay=b->mode.HDisplay=640;a->mode.VDisplay=b->mode.VDisplay=480;
    assert(!xf86_cursors_init(&screen->screen,16,16,0));
    int before=live;
    for(int cut=1;cut<=3;cut++) {
        fail=allocations+cut;assert(!xf86_cursors_init(&screen->screen,64,64,0));fail=0;
        assert(live==before && !c->cursor_info && !c->cursor_image && !screen->cursor);
    }
    xf86CrtcFuncsRec broken=argb_funcs;broken.hide_cursor=NULL;a->funcs=&broken;
    assert(!xf86_cursors_init(&screen->screen,64,64,0) && live==before);a->funcs=&argb_funcs;
    a->rotation=RR_Rotate_90|RR_Rotate_0;assert(!xf86_cursors_init(&screen->screen,64,64,0));a->rotation=RR_Rotate_0;
    /* nouveau registers during ScreenInit before setting vtSema. The
     * graph can register then; runtime cursor/reload authority cannot. */
    scrn.vtSema=FALSE;
    clear_counts();
    /* xf86_crtc_hide_cursor only programs a cursor marked shown
     * (xorg-server 1.7.7 xf86Cursors.c:258-264). Exercise that path. */
    a->cursor_shown=TRUE;
    assert(xf86_cursors_init(&screen->screen,32,32,0));
    assert(hides[0]==1 && !a->cursor_shown);
    clear_counts();xf86_reload_cursors(&screen->screen);
    assert(!loads[0] && !moves[0] && !shows[0]);
    assert(xddx_cursor_use(&port,0,0)<0);
    scrn.vtSema=TRUE;xf86_cursors_fini(&screen->screen);
    /* Both release cursor geometries and every format the presenter realizes.
     * Pattern crosses 16/32-bit boundaries and ends at the last pixel/row. */
    const int formats[]={0,HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1,HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_16,
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32,HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64};
    for(unsigned size=32;size<=64;size+=32)for(unsigned f=0;f<sizeof(formats)/sizeof(*formats);f++) {
        if(size==32 && formats[f]==HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64)continue;
        for(unsigned variant=0;variant<4;variant++) {
            int flags=formats[f]|HARDWARE_CURSOR_AND_SOURCE_WITH_MASK;
            if(variant&1)flags|=HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK|HARDWARE_CURSOR_BIT_ORDER_MSBFIRST;
            if(variant&2)flags|=HARDWARE_CURSOR_INVERT_MASK;
            assert(xf86_cursors_init(&screen->screen,size,size,flags));
            assert(!xf86_cursors_init(&screen->screen,size,size,flags));
            memset(source,0,sizeof(source));memset(mask,0,sizeof(mask));
            for(unsigned y=0;y<size;y++)for(unsigned x=0;x<size;x++) {
                if((x+y)%3)mask[y*8+x/8]|=1u<<(x&7);
                if((x+y)%5)source[y*8+x/8]|=1u<<(x&7);
            }
            clear_counts();assert(!xddx_cursor_colors(&port,0x123456,0xabcdef));
            assert(!xddx_cursor_image(&port,source,mask));assert(loads[0]==1 && !loads[1]);
            for(unsigned y=0;y<size;y++)for(unsigned x=0;x<size;x++) {
                CARD32 expected=(x+y)%3 ? ((x+y)%5 ? 0xffabcdefu:0xff123456u):0;
                assert(uploaded[0][y*size+x]==expected);
            }
            b->enabled=TRUE;assert(!xddx_cursor_move(&port,50,60));
            assert(position[0][0]==50 && position[0][1]==60 && position[1][0]==30 && position[1][1]==30);
            assert(!xddx_cursor_show(&port,true));clear_counts();
            xf86_reload_cursors(&screen->screen);assert(loads[0]==1 && loads[1]==1 && hides[0]==1 && shows[1]==1 && moves[1]==1);
            assert(!xddx_cursor_show(&port,false));clear_counts();xf86_reload_cursors(&screen->screen);assert(!loads[0] && !shows[0]);
            assert(!xddx_cursor_show(&port,true));clear_counts();scrn.vtSema=FALSE;
            xf86_reload_cursors(&screen->screen);assert(!loads[0] && !moves[0] && !shows[0]);scrn.vtSema=TRUE;
            port.fault="transport_failure";xf86_reload_cursors(&screen->screen);assert(!loads[0]);port.fault=NULL;
            clear_counts();xf86_cursors_fini(&screen->screen);xf86_cursors_fini(&screen->screen);
            assert(!screen->cursor && !c->cursor_info && !c->cursor_image && !loads[0]);
            b->enabled=FALSE;
        }
    }
#ifdef ARGB_CURSOR
    assert(xf86_cursors_init(&screen->screen,64,64,HARDWARE_CURSOR_ARGB));
    CARD32 image[6]={0x80010203,0xffaabbcc,0,0x40808080,0xffffffff,0x12345678};
    assert(!xddx_cursor_argb(&port,3,2,1,1,image));
    assert(uploaded[0][0]==image[0] && uploaded[0][2]==image[2] && uploaded[0][64]==image[3] && uploaded[0][66]==image[5]);
    assert(!uploaded[0][3] && !uploaded[0][128] && !uploaded[0][4095]);
    memset(image,0,sizeof(image));assert(!xddx_cursor_show(&port,true));clear_counts();
    xf86_reload_cursors(&screen->screen);assert(loads[0]==1 && uploaded[0][0]==0x80010203);
    clear_counts(); fail_upload = TRUE;
    assert(xddx_cursor_argb(&port,3,2,1,1,image) < 0 && port.fault && !shows[0] && !shows[1]);
    port.fault = NULL; fail_upload = FALSE;
    a->rotation=0;assert(xddx_cursor_argb(&port,3,2,0,0,image));a->rotation=RR_Rotate_0;
    xf86_cursors_fini(&screen->screen);
#endif
    /* Preserve native mono callback routing for the earlier ports. */
    a->funcs=b->funcs=&mono_funcs;
    assert(xf86_cursors_init(&screen->screen,32,32,HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1));
    assert(c->cursor_image); /* packed scratch, no unused ARGB color surface */
    assert(!xddx_cursor_colors(&port,0x123456,0xabcdef) && colors[0]==1);
    assert(!xddx_cursor_image(&port,source,mask));xf86_cursors_fini(&screen->screen);
    while(c->num_crtc)xf86CrtcDestroy(c->crtc[0]);
    xddx_cursor_record_free(screen);xddx_free_all();assert(!live && !port.blocks);xddx_current=NULL;
    puts("xddx CRTC cursor: 32/64 bitmap-to-ARGB, formats/colors, fanout, VT reload, OOM and finalization PASS");
}
