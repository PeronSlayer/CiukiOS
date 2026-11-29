/* Independent cursor pixel/packing/position oracles through shared native
 * entry points, not X client or production display activation evidence.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct xddx port;
static ScrnInfoRec scrn;
static unsigned live, calls, fault_at, matrix_cases, pixel_checks, point_checks;
static CARD8 packed[2][1024];
static CARD32 argb[2][4096];
static unsigned loads[2], shows[2], hides[2], moves[2];
static int positions[2][2];
static unsigned size;
static void *allocate(void *ctx, size_t bytes)
{ (void)ctx; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; assert(p && live); live--; free(p); }
static const struct xddx_services services = {.alloc=allocate, .free=release};
static unsigned head(xf86CrtcPtr c) { return (unsigned)(uintptr_t)c->driver_private; }
static void event(void) { if (++calls == fault_at) port.fault = "cursor_transform_injected"; }
static void show(xf86CrtcPtr c) { event(); shows[head(c)]++; }
static void hide(xf86CrtcPtr c) { event(); hides[head(c)]++; }
static void move(xf86CrtcPtr c, int x, int y)
{ event(); moves[head(c)]++; positions[head(c)][0]=x; positions[head(c)][1]=y; }
static void mono(xf86CrtcPtr c, CARD8 *image)
{ event(); loads[head(c)]++; memcpy(packed[head(c)], image, size*size/4); }
static void colour(xf86CrtcPtr c, int bg, int fg)
{ (void)c; assert(bg==0x123456 && fg==0xabcdef); event(); }
static void rgba(xf86CrtcPtr c, CARD32 *image)
{ event(); loads[head(c)]++; memcpy(argb[head(c)], image, size*size*4); }
static const xf86CrtcFuncsRec mono_ops = {.show_cursor=show, .hide_cursor=hide,
    .set_cursor_position=move, .load_cursor_image=mono, .set_cursor_colors=colour};
static const xf86CrtcFuncsRec argb_ops = {.show_cursor=show, .hide_cursor=hide,
    .set_cursor_position=move, .load_cursor_argb=rgba};

/* Forward scatter oracle: reflect the source, then rotate it into the
 * destination. Production uses the inverse gather traversal. */
static void destination(unsigned rotation, unsigned n, unsigned sx, unsigned sy, unsigned *x, unsigned *y)
{
    if (rotation & RR_Reflect_X) sx=n-1-sx;
    if (rotation & RR_Reflect_Y) sy=n-1-sy;
    switch (rotation & 15) {
    case RR_Rotate_0: *x=sx; *y=sy; break;
    case RR_Rotate_90: *x=sy; *y=n-1-sx; break;
    case RR_Rotate_180: *x=n-1-sx; *y=n-1-sy; break;
    case RR_Rotate_270: *x=n-1-sy; *y=sx; break;
    default: abort();
    }
}
static void pack_bit(CARD8 *p, unsigned flags, unsigned n, unsigned x, unsigned y, unsigned plane)
{
    if (flags & HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK) plane ^= 1;
    if (flags & HARDWARE_CURSOR_BIT_ORDER_MSBFIRST) x ^= 7;
    unsigned group = flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1 ? 1 :
        flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_16 ? 16 :
        flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32 ? 32 :
        flags & HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64 ? 64 : 0;
    unsigned bit = group ? y*n*2 + (x/group)*group*2 + plane*group + x%group :
        plane*n*n + y*n + x;
    p[bit/8] |= 1u << (bit%8);
}
static unsigned value(unsigned x, unsigned y, unsigned salt)
{ return ((x*17 + y*11 + (x*y)%19 + salt) % 7) > 2; }
static void pixel_matrix(xf86CrtcPtr a, xf86CrtcPtr b, ScreenPtr screen)
{
    const unsigned layouts[] = {0,HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1,
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_16,HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32,
        HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64};
    CARD8 source[512], mask[512], expected_packed[1024], expected_peer[1024];
    CARD32 expected_argb[4096];
    for (size=32; size<=64; size+=32) for (unsigned f=0; f<5; f++) {
        if (size==32 && f==4) continue;
        for (unsigned variant=0; variant<4; variant++) for (unsigned r=0; r<16; r++) for (unsigned mixed=0;mixed<2;mixed++) {
            unsigned flags = layouts[f] | HARDWARE_CURSOR_AND_SOURCE_WITH_MASK;
            if (variant&1) flags |= HARDWARE_CURSOR_SWAP_SOURCE_AND_MASK | HARDWARE_CURSOR_BIT_ORDER_MSBFIRST;
            if (variant&2) flags |= HARDWARE_CURSOR_INVERT_MASK;
            a->rotation = (1u<<(r&3)) | ((r>>2)<<4);
            b->rotation = (1u<<((r+1)&3)) | (((r+3)>>2 & 3)<<4);
            a->funcs=&mono_ops; b->funcs=mixed ? &argb_ops : &mono_ops;
            assert(xf86_cursors_init(screen,size,size,flags));
            assert(!xddx_cursor_use(&port,size-1,1));
            memset(source,0,sizeof(source)); memset(mask,0,sizeof(mask));
            for (unsigned y=0; y<size; y++) for (unsigned x=0; x<size; x++) {
                if (value(x,y,1)) source[y*8+x/8] |= 1u<<(x%8);
                if (value(x,y,4)) mask[y*8+x/8] |= 1u<<(x%8);
            }
            assert(!xddx_cursor_colors(&port,0x123456,0xabcdef));
            assert(!xddx_cursor_image(&port,source,mask));
            memset(expected_packed,0,sizeof(expected_packed));
            memset(expected_peer,0,sizeof(expected_peer));
            memset(expected_argb,0,sizeof(expected_argb));
            for (unsigned y=0; y<size; y++) for (unsigned x=0; x<size; x++) {
                unsigned dx,dy, s=value(x,y,1), m=value(x,y,4);
                destination(a->rotation,size,x,y,&dx,&dy);
                if (s && m) pack_bit(expected_packed,flags,size,dx,dy,0);
                if (m != !!(flags&HARDWARE_CURSOR_INVERT_MASK)) pack_bit(expected_packed,flags,size,dx,dy,1);
                destination(b->rotation,size,x,y,&dx,&dy);
                if (s && m) pack_bit(expected_peer,flags,size,dx,dy,0);
                if (m != !!(flags&HARDWARE_CURSOR_INVERT_MASK)) pack_bit(expected_peer,flags,size,dx,dy,1);
                expected_argb[dy*size+dx] = m ? (s ? 0xffabcdefu : 0xff123456u) : 0;
            }
            assert(!memcmp(packed[0],expected_packed,size*size/4));
            if(mixed) assert(!memcmp(argb[1],expected_argb,size*size*4));
            else assert(!memcmp(packed[1],expected_peer,size*size/4));
            pixel_checks += size*size/4 + (mixed ? size*size*4 : size*size/4);
            /* Reload must rotate the retained original, not an earlier
             * head's scratch or the now-mutated caller's image. */
            memset(source,0,sizeof(source)); memset(mask,0,sizeof(mask));
            assert(!xddx_cursor_move(&port,100,120)); assert(!xddx_cursor_show(&port,true));
            xf86_reload_cursors(screen);
            assert(!memcmp(packed[0],expected_packed,size*size/4));
            if(mixed) assert(!memcmp(argb[1],expected_argb,size*size*4));
            else assert(!memcmp(packed[1],expected_peer,size*size/4));
            assert(!xddx_cursor_show(&port,false));
            unsigned count=calls; xf86_reload_cursors(screen); assert(calls==count);
            xf86_cursors_fini(screen); assert(!port.screens[0].cursor && !port.crtc_cursors);
            matrix_cases++;
        }
    }
}
static void argb_matrix(xf86CrtcPtr a, xf86CrtcPtr b, ScreenPtr screen)
{
    CARD32 image[15], expected[4096];
    a->funcs=b->funcs=&argb_ops;
    for (size=32; size<=64; size+=32) for (unsigned r=0; r<16; r++) {
        a->rotation=b->rotation=(1u<<(r&3)) | ((r>>2)<<4);
        assert(xf86_cursors_init(screen,size,size,HARDWARE_CURSOR_ARGB));
        for (unsigned i=0;i<15;i++) image[i]=0x80010307u+i*0x05070b0du;
        assert(!xddx_cursor_argb(&port,3,5,2,4,image));
        memset(expected,0,sizeof(expected));
        for (unsigned y=0;y<5;y++) for (unsigned x=0;x<3;x++) {
            unsigned dx,dy; destination(a->rotation,size,x,y,&dx,&dy);
            expected[dy*size+dx]=image[y*3+x];
        }
        assert(!memcmp(argb[0],expected,size*size*4) && !memcmp(argb[1],expected,size*size*4));
        memset(image,0,sizeof(image));
        assert(!xddx_cursor_move(&port,50,60)); assert(!xddx_cursor_show(&port,true));
        xf86_reload_cursors(screen);
        assert(!memcmp(argb[0],expected,size*size*4));
        assert(!xddx_cursor_show(&port,false)); xf86_cursors_fini(screen);
        pixel_checks+=size*size*8; matrix_cases++;
    }
}
static uint32_t random_state=0x1293ed71;
static unsigned random_word(void)
{ random_state=random_state*1664525u+1013904223u; return random_state; }
/* floor(n/d): the cursor position after xserver 80d1a548d6ce (R5). */
static int64_t floored_ratio(int64_t n, int64_t d)
{
    if (d<0) { n=-n;d=-d; }
    int64_t quotient=n/d;
    if (n%d<0) quotient--;
    return quotient;
}
static void point_oracle(void)
{
    for (unsigned k=0;k<20000;k++) {
        int coefficients[9]; struct pict_f_transform t;
        for (unsigned i=0;i<9;i++) { coefficients[i]=(int)(random_word()%65)-32; t.m[i/3][i%3]=coefficients[i]/16.0; }
        int x=(int)(random_word()%131073)-65536, y=(int)(random_word()%131073)-65536;
        /* The pixel centre (x + 1/2, y + 1/2), doubled to stay integral,
         * then floored (xserver 80d1a548d6ce, backported as R5). */
        int64_t n=(int64_t)coefficients[0]*(2*x+1)+(int64_t)coefficients[1]*(2*y+1)+2*coefficients[2];
        int64_t m=(int64_t)coefficients[3]*(2*x+1)+(int64_t)coefficients[4]*(2*y+1)+2*coefficients[5];
        int64_t d=(int64_t)coefficients[6]*(2*x+1)+(int64_t)coefficients[7]*(2*y+1)+2*coefficients[8];
        int tx=123,ty=456; Bool ok=xddx_transform_position(&t,x,y,&tx,&ty);
        assert(ok==!!d);
        if (d) assert(tx==floored_ratio(n,d) && ty==floored_ratio(m,d));
        else assert(tx==123 && ty==456);
        point_checks++;
    }
    struct pict_f_transform t={.m={{1,0,0},{0,1,0},{0,0,1}}};
    const double boundary[]={-2147483648.5,-2147483648.0,-2147483647.5,-1.5,-0.5,0.5,1.5,
                            2147483646.5,2147483647.0,2147483647.5};
    const int output[]={INT_MIN,INT_MIN,INT_MIN+1,-1,0,1,2,INT_MAX,INT_MAX,0};
    for (unsigned i=0;i<sizeof(boundary)/sizeof(*boundary);i++) {
        t.m[0][2]=boundary[i]; int x=123,y=456;
        assert(xddx_transform_position(&t,0,0,&x,&y)==(i!=9));
        assert(i==9 ? x==123 && y==456 : x==output[i] && y==0); point_checks++;
    }
    union { uint64_t bits; double value; } special;
    const uint64_t patterns[]={UINT64_C(0x7ff0000000000000),UINT64_C(0xfff0000000000000),
        UINT64_C(0x7ff8000000000001),UINT64_C(0x7fefffffffffffff)};
    for(unsigned i=0;i<4;i++) for(unsigned j=0;j<9;j++) {
        t=(struct pict_f_transform){.m={{1,0,0},{0,1,0},{0,0,1}}};
        special.bits=patterns[i]; t.m[j/3][j%3]=special.value;
        int x=123,y=456; Bool ok=xddx_transform_position(&t,8,9,&x,&y);
        /* A very large, finite homogeneous constant is still valid: it
         * makes a tiny representable result. Overflowing row sums fail. */
        if (i==3 && j==8) assert(ok && x==0 && y==0);
        else assert(!ok && x==123 && y==456);
        point_checks++;
    }
    assert(!xddx_transform_position(NULL,0,0,&(int){0},&(int){0}));
    assert(!xddx_transform_position(&t,0,0,NULL,&(int){0}));
}
static void positioning(xf86CrtcPtr a, xf86CrtcPtr b, ScreenPtr screen)
{
    size=64; a->funcs=b->funcs=&argb_ops; a->rotation=b->rotation=RR_Rotate_0;
    assert(xf86_cursors_init(screen,size,size,HARDWARE_CURSOR_ARGB));
    CARD32 image[15]={1}; assert(!xddx_cursor_argb(&port,3,5,2,4,image));
    a->transform_in_use=b->transform_in_use=TRUE;
    a->transformPresent=b->transformPresent=TRUE;
    for (unsigned r=0;r<16;r++) {
        a->rotation=b->rotation=(1u<<(r&3))|((r>>2)<<4);
        a->f_framebuffer_to_crtc=b->f_framebuffer_to_crtc=(struct pict_f_transform){.m={{1.5,0,-13.5},{0,0.5,3.5},{0,0,1}}};
        assert(!xddx_cursor_move(&port,50,60));
        unsigned hx,hy; destination(a->rotation,size,2,4,&hx,&hy);
        /* (52.5*1.5-13.5, 64.5*0.5+3.5) = (65.25, 35.75), floored (R5);
         * 1.7.7 rounded the corner (64.5, 35.5) to (65, 36). */
        assert(positions[0][0]==65-(int)hx && positions[0][1]==35-(int)hy);
        assert(!memcmp(positions[0],positions[1],sizeof(positions[0])));
        unsigned first[2]={(unsigned)positions[0][0],(unsigned)positions[0][1]};
        assert(!xddx_cursor_show(&port,true)); xf86_reload_cursors(screen);
        assert(positions[0][0]==(int)first[0] && positions[0][1]==(int)first[1]);
        /* A rejected selection cannot replace the retained hotspot. */
        assert(xddx_cursor_argb(&port,3,5,3,0,image)<0);
        assert(!xddx_cursor_move(&port,50,60));
        assert(positions[0][0]==(int)first[0] && positions[0][1]==(int)first[1]);
        point_checks++;
    }
    a->rotation=b->rotation=RR_Rotate_0;
    a->f_framebuffer_to_crtc=b->f_framebuffer_to_crtc=(struct pict_f_transform){.m={{1,0,0},{0,1,0},{0,0,1}}};
    /* The public native request is screen-relative: server.c subtracts
     * the frame origin and the pinned core adds it once before the
     * pointer/hotspot transform. A panned viewport cannot double it. */
    scrn.frameX0=100;scrn.frameY0=50;
    assert(!xddx_cursor_move(&port,20,30));
    assert(positions[0][0]==20 && positions[0][1]==30);
    scrn.frameX0=scrn.frameY0=0;
    assert(!xddx_cursor_move(&port,-64,30)); assert(!a->cursor_in_range);
    assert(!xddx_cursor_move(&port,-63,30)); assert(a->cursor_in_range);
    assert(!xddx_cursor_move(&port,799,30)); assert(a->cursor_in_range);
    assert(!xddx_cursor_move(&port,800,30)); assert(!a->cursor_in_range);
    assert(!xddx_cursor_move(&port,20,30) && a->cursor_shown);
    unsigned old=moves[0], hidden=hides[0];
    a->f_framebuffer_to_crtc.m[2][2]=0;
    assert(!xddx_cursor_move(&port,20,30));
    assert(!a->cursor_in_range && !a->cursor_shown && moves[0]==old && hides[0]==hidden+1);
    assert(b->cursor_shown); /* A malformed head does not damage its peer. */
    /* An individually representable transform result can still underflow
     * when the rotated hotspot is subtracted. Do not overflow an int. */
    a->f_framebuffer_to_crtc=(struct pict_f_transform){.m={{0,0,-2147483648.0},{0,0,0},{0,0,1}}};
    old=moves[0]; assert(!xddx_cursor_move(&port,20,30)); assert(moves[0]==old && !a->cursor_in_range);
    a->f_framebuffer_to_crtc=b->f_framebuffer_to_crtc;
    assert(!xddx_cursor_move(&port,900,30)); assert(!a->cursor_shown && !b->cursor_shown);
    assert(!xddx_cursor_move(&port,20,30)); assert(a->cursor_shown && b->cursor_shown);
    calls=0;fault_at=1; unsigned peer=moves[1];
    xddx_cursor_move(&port,30,40); assert(port.fault && calls==1 && moves[1]==peer);
    port.fault=NULL;fault_at=0;
    unsigned old_calls=calls; scrn.vtSema=FALSE;
    xf86_reload_cursors(screen); assert(calls==old_calls); scrn.vtSema=TRUE;
    xf86_cursors_fini(screen); a->transform_in_use=b->transform_in_use=FALSE;
    a->transformPresent=b->transformPresent=FALSE;
}
/* xserver 80d1a548d6ce (R5) made the RandR rotation and the cursor
 * position agree: on every rotation/reflection the cursor's hotspot pixel is
 * drawn on the CRTC pixel that scans out the pointer's frame pixel (the
 * shadow samples frame pixel floor(crtc_to_framebuffer(c + 1/2)), as
 * xf86Rotate.c composites it). The CRTC transform is the production one
 * (xddx_transform_compute over the backported rrtransform.c). */
static void rotated_hotspot(xf86CrtcPtr a, xf86CrtcPtr b, ScreenPtr screen)
{
    size=64; a->funcs=b->funcs=&argb_ops;
    assert(xf86_cursors_init(screen,size,size,HARDWARE_CURSOR_ARGB));
    CARD32 image[15]={1}; assert(!xddx_cursor_argb(&port,3,5,2,4,image));
    a->transform_in_use=b->transform_in_use=TRUE;
    static const int probes[][2]={{0,0},{799,599},{0,599},{799,0},{17,401},{400,300},{643,9}};
    for (unsigned r=0;r<16;r++) {
        Rotation rotation=(1u<<(r&3))|((r>>2)<<4);
        PictTransform fixed; struct pict_f_transform forward, inverse; Bool needed;
        assert(xddx_transform_compute(0,0,800,600,rotation,NULL,&fixed,&forward,&inverse,&needed));
        /* RR_Rotate_180 with both reflections is the identity */
        assert(needed==(rotation!=RR_Rotate_0 && rotation!=(RR_Rotate_180|RR_Reflect_X|RR_Reflect_Y)));
        a->rotation=b->rotation=rotation;
        a->f_framebuffer_to_crtc=b->f_framebuffer_to_crtc=inverse;
        a->f_crtc_to_framebuffer=b->f_crtc_to_framebuffer=forward;
        unsigned hx,hy; destination(rotation,size,2,4,&hx,&hy);
        for (unsigned k=0;k<sizeof(probes)/sizeof(*probes);k++) {
            double cx=probes[k][0]+0.5, cy=probes[k][1]+0.5;
            double fx=forward.m[0][0]*cx+forward.m[0][1]*cy+forward.m[0][2];
            double fy=forward.m[1][0]*cx+forward.m[1][1]*cy+forward.m[1][2];
            int px=(int)fx-((double)(int)fx>fx), py=(int)fy-((double)(int)fy>fy);
            /* the frame pixel is inside the rotated 800x600 CRTC's frame */
            assert(px>=0 && py>=0 && px<((r&1)?600:800) && py<((r&1)?800:600));
            /* the request is the image's corner: the pointer less the hotspot (2,4) */
            assert(!xddx_cursor_move(&port,px-2,py-4));
            assert(positions[0][0]+(int)hx==probes[k][0] && positions[0][1]+(int)hy==probes[k][1]);
            assert(!memcmp(positions[0],positions[1],sizeof(positions[0])));
            point_checks++;
        }
    }
    xf86_cursors_fini(screen); a->transform_in_use=b->transform_in_use=FALSE;
    a->rotation=b->rotation=RR_Rotate_0;
    a->f_framebuffer_to_crtc=b->f_framebuffer_to_crtc=(struct pict_f_transform){.m={{1,0,0},{0,1,0},{0,0,1}}};
}
int main(void)
{
    DevUnion privates[XDDX_SCRN_PRIVATES]={0};
    struct xddx_screen *s=&port.screens[0];
    port.sv=&services;port.current=s;port.state=XDDX_ACTIVE;port.alloc_owner=1;xddx_current=&port;
    scrn=(ScrnInfoRec){.privates=privates,.pScreen=&s->screen,.vtSema=TRUE};
    s->used=true;s->scrn=&scrn;xf86Screens[0]=&scrn;
    static const xf86CrtcConfigFuncsRec funcs={0};
    xf86CrtcConfigInit(&scrn,&funcs);xf86CrtcConfigPtr cfg=XF86_CRTC_CONFIG_PTR(&scrn);
    xf86CrtcPtr a=xf86CrtcCreate(&scrn,&mono_ops),b=xf86CrtcCreate(&scrn,&argb_ops);assert(a && b);
    a->enabled=b->enabled=TRUE;b->driver_private=(void *)1;
    a->mode.HDisplay=b->mode.HDisplay=800;a->mode.VDisplay=b->mode.VDisplay=600;
    pixel_matrix(a,b,&s->screen);argb_matrix(a,b,&s->screen);point_oracle();positioning(a,b,&s->screen);rotated_hotspot(a,b,&s->screen);
    /* Invalid flag combinations cannot publish a registration. */
    const unsigned invalid[]={0,3,0x40,RR_Rotate_0|0x40};
    unsigned held=live;
    for(unsigned i=0;i<4;i++) { a->rotation=invalid[i];assert(!xf86_cursors_init(&s->screen,64,64,0) && live==held); }
    a->rotation=RR_Rotate_0;
    while(cfg->num_crtc)xf86CrtcDestroy(cfg->crtc[0]);
    xddx_cursor_record_free(s);xddx_free_all();assert(!live && !port.blocks && !port.crtc_cursors);
    xddx_current=NULL;
    printf("xddx cursor transforms: %u image matrices, %u byte checks, %u independent points; hotspot/VT/fault/teardown PASS\n",
           matrix_cases,pixel_checks,point_checks);
}
