/* Native EXA dispatch and fb resource lifetime, independent of any chip.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86fbman.h"
#include <limits.h>
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static struct xddx port;
static ScrnInfoRec scrn;
static struct xddx_screen *s;
static unsigned char framebuffer[640*480*4];
static unsigned sequence[16], count, live;
static Bool prepare_ok=TRUE;
static int alloc_fail;
static void event(unsigned v) { assert(count<16); sequence[count++]=v; }
static void *allocate(void *c,size_t n) { (void)c; if(alloc_fail)return NULL; live++; return malloc(n); }
static void release(void *c,void *p,size_t n) { (void)c;(void)n; assert(live); live--; free(p); }
static uint64_t now(void *c) { (void)c;return 0; }
static const struct xddx_services services={.alloc=allocate,.free=release,.now_us=now};
static int last_row(ScrnInfoPtr p) { (void)p;return 479; }
static const struct xddx_driver driver={.last_row=last_row};
static Bool prepare_solid(PixmapPtr pix,int alu,Pixel mask,Pixel fg)
{ assert(pix==&s->screen.pixmap && alu==GXcopy && mask==(Pixel)~0u && fg==0x123456); event(1); return prepare_ok; }
static void solid(PixmapPtr pix,int x1,int y1,int x2,int y2)
{ assert(pix==&s->screen.pixmap && x1==2 && y1==3 && x2==12 && y2==8); event(2); }
static void done(PixmapPtr pix) { assert(pix==&s->screen.pixmap);event(3); }
static int expected_xdir,expected_ydir;
static Bool prepare_copy(PixmapPtr src,PixmapPtr dst,int xd,int yd,int alu,Pixel mask)
{ assert(src==dst && dst==&s->screen.pixmap && xd==expected_xdir && yd==expected_ydir && alu==GXcopy && mask==(Pixel)~0u);event(1);return prepare_ok; }
static void copy(PixmapPtr pix,int sx,int sy,int dx,int dy,int w,int h)
{ (void)pix;(void)sx;(void)sy;(void)dx;(void)dy;assert(w==10 && h==5);event(2); }
static int mark(ScreenPtr screen) { assert(screen==&s->screen);event(4);return 73; }
static void wait(ScreenPtr screen,int marker) { assert(screen==&s->screen && marker==73);event(5); }
static void ordered(void) { assert(count==5);for(unsigned i=0;i<5;i++)assert(sequence[i]==i+1);count=0; }
int main(void)
{
    xddx_current=&port;port.sv=&services;port.driver=&driver;
    s=&port.screens[0];s->scrn=&scrn;scrn.scrnIndex=0;scrn.pScreen=&s->screen;
    scrn.bitsPerPixel=32;scrn.depth=24;scrn.displayWidth=640;scrn.rgbBits=8;
    xf86Screens[0]=&scrn;
    port.fb_map=framebuffer;port.fb_bytes=sizeof(framebuffer);
    port.current=s;port.state=XDDX_ACTIVE;s->open=TRUE;
    assert(fbScreenInit(&s->screen,framebuffer,640,480,96,96,640,32));
    assert(s->screen.CreateScreenResources && s->screen.CreateScreenResources(&s->screen));
    PixmapPtr pix=s->screen.GetScreenPixmap(&s->screen);
    assert(pix->drawable.width==640 && pix->drawable.height==480 && pix->drawable.depth==24 && pix->drawable.bitsPerPixel==32);
    assert(s->screen.ModifyPixmapHeader(pix,-1,-1,-1,-1,-1,framebuffer));
    ExaDriverPtr exa=exaDriverAlloc();assert(exa);
    *exa=(ExaDriverRec){.exa_major=EXA_VERSION_MAJOR,.exa_minor=EXA_VERSION_MINOR,
        .memoryBase=framebuffer,.memorySize=sizeof(framebuffer),.offScreenBase=sizeof(framebuffer),
        .pixmapOffsetAlign=32,.pixmapPitchAlign=16,.maxX=4095,.maxY=4095,
        .PrepareSolid=prepare_solid,.Solid=solid,.DoneSolid=done,.PrepareCopy=prepare_copy,
        .Copy=copy,.DoneCopy=done,.MarkSync=mark,.WaitMarker=wait};
    exa->memorySize++;assert(!exaDriverInit(&s->screen,exa));exa->memorySize--;
    exa->offScreenBase++;assert(!exaDriverInit(&s->screen,exa));exa->offScreenBase--;
    exa->flags=EXA_HANDLES_PIXMAPS;assert(!exaDriverInit(&s->screen,exa));exa->flags=0;
    assert(exaDriverInit(&s->screen,exa) && !exaDriverInit(&s->screen,exa));
    assert(exaGetPixmapOffset(pix)==0 && exaGetPixmapPitch(pix)==2560);
    assert(xddx_fill(&port,2,3,10,5,0x123456)==0);ordered();
    for(int yd=-1;yd<=1;yd+=2)for(int xd=-1;xd<=1;xd+=2) {
        expected_xdir=xd;expected_ydir=yd;
        assert(xddx_copy(&port,20,20,xd<0?30:10,yd<0?30:10,10,5)==0);ordered();
    }
    prepare_ok=FALSE;assert(xddx_fill(&port,2,3,10,5,0x123456)==-95 && count==1);count=0;
    assert(xddx_copy(&port,20,20,10,10,10,5)==-95 && count==1);count=0;prepare_ok=TRUE;
    assert(xddx_fill(&port,639,0,2,1,0x123456)==-22 && count==0);
    assert(xddx_fill(&port,0,479,1,2,0x123456)==-22 && count==0);
    assert(xddx_pattern(&port,0,0,8,8,(const uint8_t[8]){0},0,0)==-95);
    assert(xddx_expand(&port,0,0,8,8,(const uint8_t[8]){0},1,0,0)==-95);
    pix->devPrivate.ptr=framebuffer+1;
    assert(!xddx_exa_pixmap_valid(pix) && exaGetPixmapOffset(pix)==~0ul);
    assert(xddx_fill(&port,2,3,10,5,0x123456)==-22 && count==0);
    pix->devPrivate.ptr=framebuffer;
    port.state=XDDX_AWAY;assert(xddx_fill(&port,2,3,10,5,0x123456)==-22 && count==0);port.state=XDDX_ACTIVE;
    port.fault="engine_timeout";assert(xddx_fill(&port,2,3,10,5,0x123456)==-110 && count==0);port.fault=NULL;
    exaMarkSync(&s->screen);exaWaitSync(&s->screen);assert(count==2 && sequence[0]==4 && sequence[1]==5);count=0;
    exaWaitSync(&s->screen);assert(count==0);
    assert(!xf86AllocateOffscreenLinear(&s->screen,10,1,NULL,NULL,NULL));
    assert(!xf86InitFBManagerLinear(&s->screen,INT_MAX,1));
    assert(!xf86InitFBManagerLinear(&s->screen,0,INT_MAX));
    assert(xf86InitFBManagerLinear(&s->screen,128,4096));
    FBLinearPtr a=xf86AllocateOffscreenLinear(&s->screen,100,32,NULL,NULL,(void *)1);
    FBLinearPtr b=xf86AllocateOffscreenLinear(&s->screen,100,64,NULL,NULL,(void *)2);
    assert(a && b && a->offset==128 && b->offset==256 && a->devPrivate.ptr==(void *)1);
    assert(!xf86InitFBManagerLinear(&s->screen,128,4096));
    assert(!xf86AllocateOffscreenLinear(&s->screen,4097,1,NULL,NULL,NULL));
    int largest=0;
    assert(xf86QueryLargestOffscreenLinear(&s->screen,&largest,32,PRIORITY_EXTREME) && largest==3840);
    assert(xf86ResizeOffscreenLinear(a,128) && !xf86ResizeOffscreenLinear(a,129));
    assert(!xf86ResizeOffscreenLinear(b,INT_MAX));
    assert(xf86ResizeOffscreenLinear(b,3968));
    assert(xf86QueryLargestOffscreenLinear(&s->screen,&largest,1,PRIORITY_EXTREME) && largest==0);
    xf86FreeOffscreenLinear(a);xf86FreeOffscreenLinear(b);
    alloc_fail=1;assert(!xf86AllocateOffscreenLinear(&s->screen,10,1,NULL,NULL,NULL));alloc_fail=0;
    a=xf86AllocateOffscreenLinear(&s->screen,4096,1,NULL,NULL,NULL);assert(a && a->offset==128);
    xddx_fbman_fini(s);assert(!s->linears && !s->linear_end);
    exaDriverFini(&s->screen);assert(!s->exa);xfree(exa);assert(live==0);
    puts("xddx EXA: registration, root pixmap, dispatch ordering, overlap, sync, fallback and bounded BO storage PASS");
    return 0;
}
