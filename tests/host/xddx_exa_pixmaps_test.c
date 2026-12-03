/* Driver-owned EXA storage lifetime; no GPU emulation. SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>

static struct xddx owner;
static ScrnInfoRec scrn;
static struct xddx_screen *s;
static unsigned live, bos, creates, destroys;
static int fail_bo, bad_pitch;
static void *allocate(void *ctx, size_t bytes) { (void)ctx; void *p=malloc(bytes); if(p)live++; return p; }
static void release(void *ctx, void *p, size_t bytes) { (void)ctx;(void)bytes;assert(live);live--;free(p); }
static struct xddx_services services={.alloc=allocate,.free=release};
static void *create_bo(ScreenPtr screen,int w,int h,int d,int usage,int bpp,int *pitch)
{
    assert(screen==&s->screen && w>=0 && h>=0 && d==24 && usage>=0 && bpp==32);
    creates++;
    if(fail_bo)return NULL;
    *pitch=bad_pitch?1:((w*4+63)&~63);
    bos++; return xcalloc(1,16);
}
static void destroy_bo(ScreenPtr screen, void *p)
{ assert(screen==&s->screen && p && bos);bos--;destroys++;xfree(p); }
static Bool offscreen(PixmapPtr pix) { return exaGetPixmapDriverPrivate(pix)!=NULL; }
static Bool prepare(PixmapPtr pix,int i) { (void)pix;(void)i;return FALSE; }
static void access_done(PixmapPtr pix,int i) { (void)pix;(void)i; }
static Bool solid_prepare(PixmapPtr p,int alu,Pixel mask,Pixel color)
{ (void)p;(void)alu;(void)mask;(void)color;return TRUE; }
static void solid(PixmapPtr p,int x,int y,int x2,int y2) { (void)p;(void)x;(void)y;(void)x2;(void)y2; }
static void done(PixmapPtr p) { (void)p; }
static Bool copy_prepare(PixmapPtr a,PixmapPtr b,int x,int y,int alu,Pixel mask)
{ (void)a;(void)b;(void)x;(void)y;(void)alu;(void)mask;return TRUE; }
static void copy(PixmapPtr p,int x,int y,int dx,int dy,int w,int h)
{ (void)p;(void)x;(void)y;(void)dx;(void)dy;(void)w;(void)h; }
static void wait_marker(ScreenPtr screen,int marker) { (void)screen;(void)marker; }

int main(void)
{
    xddx_current=&owner;owner.sv=&services;owner.state=XDDX_ACTIVE;
    s=&owner.screens[0];owner.current=s;s->scrn=&scrn;
    scrn.pScreen=&s->screen;scrn.depth=24;scrn.bitsPerPixel=32;scrn.displayWidth=640;
    xf86Screens[0]=&scrn;
    assert(fbScreenInit(&s->screen,NULL,640,480,96,96,640,32));
    ExaDriverRec exa={.exa_major=EXA_VERSION_MAJOR,.exa_minor=EXA_VERSION_MINOR,
        .flags=EXA_HANDLES_PIXMAPS|EXA_MIXED_PIXMAPS,.pixmapOffsetAlign=256,.pixmapPitchAlign=64,
        .maxX=4096,.maxY=4096,.CreatePixmap2=create_bo,.DestroyPixmap=destroy_bo,
        .PrepareAccess=prepare,.FinishAccess=access_done,.PixmapIsOffscreen=offscreen,
        .PrepareSolid=solid_prepare,.Solid=solid,.DoneSolid=done,
        .PrepareCopy=copy_prepare,.Copy=copy,.DoneCopy=done,.WaitMarker=wait_marker};
    fail_bo=1;assert(!exaDriverInit(&s->screen,&exa) && !s->exa && !bos);
    fail_bo=0;assert(exaDriverInit(&s->screen,&exa) && bos==1);
    assert(s->screen.pixmap.drawable.width==640 && s->screen.pixmap.devKind==2560);
    assert(xddx_exa_pixmap_valid(&s->screen.pixmap));
    PixmapPtr a=s->screen.CreatePixmap(&s->screen,37,19,24,0);
    PixmapPtr b=s->screen.CreatePixmap(&s->screen,37,19,24,0);
    assert(a && b && bos==3 && a->devKind==192 && !a->devPrivate.ptr && xddx_exa_pixmap_valid(a));
    assert(exaGetPixmapOffset(a)==0 && exaGetPixmapPitch(a)==192);
    exaMoveInPixmap(a);assert(!owner.fault);
    unsigned calls=creates;
    assert(!s->screen.CreatePixmap(&s->screen,-1,1,24,0));
    assert(!s->screen.CreatePixmap(&s->screen,4097,1,24,0));
    assert(creates==calls);
    void *ap=exaGetPixmapDriverPrivate(a), *bp=exaGetPixmapDriverPrivate(b);
    assert(ap && bp && ap!=bp);
    assert(xddx_bind_pixmap_driver_private(a,bp) && xddx_bind_pixmap_driver_private(b,ap));
    a->refcnt++;assert(s->screen.DestroyPixmap(a) && bos==3);
    owner.fault="model_hang";
    assert(!s->screen.DestroyPixmap(a) && bos==3 && a->refcnt==1);
    exaDriverFini(&s->screen);assert(s->exa==&exa && bos==3);
    owner.fault=NULL; /* isolated stopped fixture only */
    assert(s->screen.DestroyPixmap(a) && bos==2);
    bad_pitch=1;assert(!s->screen.CreatePixmap(&s->screen,37,19,24,0) && bos==2);bad_pitch=0;
    fail_bo=1;PixmapPtr cpu=s->screen.CreatePixmap(&s->screen,37,19,24,0);
    assert(cpu && cpu->devPrivate.ptr && !exaGetPixmapDriverPrivate(cpu) && bos==2);
    assert(s->screen.DestroyPixmap(cpu));fail_bo=0;
    owner.state=XDDX_AWAY;
    calls=creates;assert(!s->screen.CreatePixmap(&s->screen,1,1,24,0) && creates==calls);
    exaDriverFini(&s->screen);assert(s->exa && bos==2);
    owner.state=XDDX_ACTIVE;
    exaDriverFini(&s->screen);assert(!s->exa && !bos && destroys==creates-2);
    assert(!exaGetPixmapDriverPrivate(b) && s->screen.DestroyPixmap==fbDestroyPixmap);
    assert(s->screen.DestroyPixmap(b));
    xddx_objects_screen_fini(&s->screen);xddx_free_all();
    assert(!live);
    puts("xddx driver-owned EXA pixmaps: creation, pitch checks, BO exchange, refs, OOM, away/fault retention, teardown PASS");
    return 0;
}
