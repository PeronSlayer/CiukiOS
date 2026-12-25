/* Driver-owned EXA storage lifetime; no GPU emulation. fx-gpumerge round 3:
 * the server's one EXA_HANDLES_PIXMAPS/EXA_MIXED_PIXMAPS storage is
 * xddx/exa_pixmaps.c (xorg-server 1.7.7 exa_driver.c/exa_mixed.c): a new
 * mixed pixmap lives in system memory and gets its driver BO when migrated
 * (exaMoveInPixmap), as exaCreatePixmap_mixed/exaMoveInPixmap_mixed do. The
 * fixture's flags follow nouveau_exa.c 368-401 (EXA_OFFSCREEN_PIXMAPS,
 * HANDLES|MIXED, Upload/DownloadFromScreen). SPDX-License-Identifier: MIT */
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
static Bool upload(PixmapPtr p,int x,int y,int w,int h,char *src,int pitch)
{ (void)p;(void)x;(void)y;(void)w;(void)h;(void)src;(void)pitch;return TRUE; }
static Bool download(PixmapPtr p,int x,int y,int w,int h,char *dst,int pitch)
{ (void)p;(void)x;(void)y;(void)w;(void)h;(void)dst;(void)pitch;return TRUE; }

int main(void)
{
    xddx_current=&owner;owner.sv=&services;owner.state=XDDX_ACTIVE;
    s=&owner.screens[0];owner.current=s;s->scrn=&scrn;
    scrn.pScreen=&s->screen;scrn.depth=24;scrn.bitsPerPixel=32;scrn.displayWidth=640;
    xf86Screens[0]=&scrn;
    assert(fbScreenInit(&s->screen,NULL,640,480,96,96,640,32));
    ExaDriverRec exa={.exa_major=EXA_VERSION_MAJOR,.exa_minor=EXA_VERSION_MINOR,
        .flags=EXA_OFFSCREEN_PIXMAPS|EXA_HANDLES_PIXMAPS|EXA_MIXED_PIXMAPS,.pixmapOffsetAlign=256,.pixmapPitchAlign=64,
        .maxX=4096,.maxY=4096,.CreatePixmap2=create_bo,.DestroyPixmap=destroy_bo,
        .PrepareAccess=prepare,.FinishAccess=access_done,.PixmapIsOffscreen=offscreen,
        .UploadToScreen=upload,.DownloadFromScreen=download,
        .PrepareSolid=solid_prepare,.Solid=solid,.DoneSolid=done,
        .PrepareCopy=copy_prepare,.Copy=copy,.DoneCopy=done,.WaitMarker=wait_marker};
    fail_bo=1;assert(!exaDriverInit(&s->screen,&exa) && !s->exa && !bos);
    fail_bo=0;assert(exaDriverInit(&s->screen,&exa) && bos==1);
    assert(s->screen.pixmap.drawable.width==640 && s->screen.pixmap.devKind==2560);
    assert(xddx_exa_pixmap_valid(&s->screen.pixmap));
    PixmapPtr a=s->screen.CreatePixmap(&s->screen,37,19,24,0);
    PixmapPtr b=s->screen.CreatePixmap(&s->screen,37,19,24,0);
    /* exaCreatePixmap_mixed: system memory first, no driver BO yet. */
    assert(a && b && bos==1 && !a->devPrivate.ptr && !xddx_exa_pixmap_valid(a));
    exaMoveInPixmap(a);exaMoveInPixmap(b);
    assert(bos==3 && a->devKind==192 && !a->devPrivate.ptr && xddx_exa_pixmap_valid(a) && !owner.fault);
    assert(exaGetPixmapOffset(a)==0 && exaGetPixmapPitch(a)==192);
    exaMoveInPixmap(a);assert(!owner.fault && bos==3);
    unsigned calls=creates;
    assert(!s->screen.CreatePixmap(&s->screen,-1,1,24,0));
    assert(creates==calls);
    /* Wider than the driver's limit: a system-memory pixmap the driver is
     * never asked to place (exaMoveInPixmap keeps it in system memory). */
    PixmapPtr wide=s->screen.CreatePixmap(&s->screen,4097,1,24,0);
    assert(wide);exaMoveInPixmap(wide);assert(creates==calls && !exaGetPixmapDriverPrivate(wide));
    assert(s->screen.DestroyPixmap(wide));
    void *ap=exaGetPixmapDriverPrivate(a), *bp=exaGetPixmapDriverPrivate(b);
    assert(ap && bp && ap!=bp);
    /* Owned storage is never rebound behind the driver (exa_pixmaps.c). */
    assert(!xddx_bind_pixmap_driver_private(a,bp) && exaGetPixmapDriverPrivate(a)==ap);
    a->refcnt++;assert(s->screen.DestroyPixmap(a) && bos==3);
    owner.fault="model_hang";
    /* A fault keeps the driver's BO and the header until owner recovery. */
    assert(!s->screen.DestroyPixmap(a) && bos==3 && a->refcnt==1);
    exaDriverFini(&s->screen);assert(s->exa==&exa && bos==3);
    owner.fault=NULL; /* isolated stopped fixture only */
    assert(s->screen.DestroyPixmap(a) && bos==2);
    bad_pitch=1;PixmapPtr bad=s->screen.CreatePixmap(&s->screen,37,19,24,0);
    assert(bad);calls=creates;exaMoveInPixmap(bad);
    assert(creates==calls+1 && bos==2 && !exaGetPixmapDriverPrivate(bad));bad_pitch=0;
    assert(s->screen.DestroyPixmap(bad));
    fail_bo=1;PixmapPtr cpu=s->screen.CreatePixmap(&s->screen,37,19,24,0);
    assert(cpu);exaMoveInPixmap(cpu);
    assert(!exaGetPixmapDriverPrivate(cpu) && bos==2);
    assert(s->screen.DestroyPixmap(cpu));fail_bo=0;
    owner.state=XDDX_AWAY;
    calls=creates;assert(!s->screen.CreatePixmap(&s->screen,1,1,24,0) && creates==calls);
    /* fx-r300 c22 (f7-family-radeon-r300.md 21.35): a screen closed while
     * its VT is away touches no hardware and completes, as 1.7.7 there. */
    exaDriverFini(&s->screen);assert(!s->exa && !bos && destroys==creates-2);
    owner.state=XDDX_ACTIVE;
    assert(!exaGetPixmapDriverPrivate(b) && s->screen.DestroyPixmap==fbDestroyPixmap);
    assert(s->screen.DestroyPixmap(b));
    xddx_objects_screen_fini(&s->screen);xddx_free_all();
    assert(!live);
    puts("xddx driver-owned EXA pixmaps: mixed creation and migration, pitch checks, owned-binding refusal, refs, OOM, fault retention, away teardown PASS");
    return 0;
}
