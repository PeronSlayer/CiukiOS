/* Native DRM/DRI2/CopyArea lifetime and fault tests. This fixture models
 * provider callbacks; it is not NVIDIA GPU acceptance evidence. fx-gpumerge
 * round 3: the server's one event loop (xddx_dispatch), one DRI2 (dri2.c)
 * and one EXA storage (exa_pixmaps.c, upstream exa_mixed: pixmaps migrate
 * to driver BOs on demand); the EXA flags follow nouveau_exa.c 368-401.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_dri.h"
#include "xddx_drm.h"
#include "xddx_events.h"
#include "xddx_accel.h"
#include "xddx_gc.h"
#include "xddx_xv.h"
#include "picturestr.h"
#include "dri2.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx owner;
static ScrnInfoRec scrn;
static struct xddx_screen *s;
static unsigned live, opens, closes, maps, unmaps, syncs, callbacks, copies, bos;
static int unmap_error, ioctl_error, deferred, accelerated = 1, fence_error, refuse_bo;
static uint64_t now;
static unsigned char mapping[4096];
static void *allocate(void *ctx, size_t bytes) { (void)ctx; void *p=calloc(1,bytes); if(p)live++; return p; }
static void release(void *ctx, void *p, size_t bytes) { (void)ctx;(void)bytes;assert(live);live--;free(p); }
static uint64_t clock_us(void *ctx) { (void)ctx; now+=100000;return now; }
static int drm_open(void *ctx,const char *name,const char *busid,void **file)
{ assert(ctx==&opens && name && !strcmp(name,"nouveau") && busid);opens++;*file=&opens;return 0; }
static int drm_close(void *ctx,void *file) { assert(ctx==file && ctx==&opens);closes++;return 0; }
static int drm_ioctl(void *ctx,void *file,uint32_t command,void *arg,uint32_t bytes)
{
    assert(ctx==file && ctx==&opens && bytes==((command>>16)&0x3fff));
    if(ioctl_error)return ioctl_error;
    if(command==DRM_IOCTL_VERSION){
        struct drm_version *v=arg;
        v->version_major=1;v->version_minor=3;v->version_patchlevel=1;
        if(v->name && v->name_len>=7)memcpy(v->name,"nouveau",7);
        v->name_len=7;v->date_len=0;v->desc_len=0;
    }
    return 0;
}
static int drm_map(void *ctx,void *file,uint64_t offset,size_t bytes,void **address,void **lease)
{ assert(ctx==file && offset==4096 && bytes==sizeof(mapping));maps++;*address=mapping;*lease=mapping;return 0; }
static int drm_unmap(void *ctx,void *lease)
{ assert(ctx==&opens && lease==mapping);if(unmap_error)return unmap_error;unmaps++;return 0; }
static int event_mode;
static long drm_read(void *ctx,void *file,void *buffer,size_t bytes)
{
    assert(ctx==file);
    if(!event_mode)return -11;
    struct drm_event_vblank e={.base={.type=DRM_EVENT_VBLANK,.length=sizeof(e)},
        .user_data=0x1234,.tv_sec=2,.tv_usec=3,.sequence=9};
    if(event_mode==2)e.base.length=1;
    assert(bytes>=sizeof(e));memcpy(buffer,&e,sizeof(e));event_mode=0;return sizeof(e);
}
static const struct xddx_drm_ops drm_ops={drm_open,drm_close,drm_ioctl,drm_map,drm_unmap,drm_read};
static struct xddx_services services={.alloc=allocate,.free=release,.now_us=clock_us,.drm=&drm_ops,.drm_ctx=&opens};
struct bo { uint32_t *bits; unsigned pitch, height; };
static struct bo *bo(PixmapPtr p) { return exaGetPixmapDriverPrivate(p); }
static void *create_bo(ScreenPtr screen,int w,int h,int depth,int usage,int bpp,int *pitch)
{
    (void)screen;(void)usage;assert(depth==24 && bpp==32);
    if(refuse_bo && w && h)return NULL;
    struct bo *b=xcalloc(1,sizeof(*b));assert(b);bos++;
    if(w && h){b->pitch=(w*4+63)&~63;b->height=h;b->bits=xcalloc(h,b->pitch);assert(b->bits);}
    *pitch=b->pitch;return b;
}
static void destroy_bo(ScreenPtr screen,void *p)
{ (void)screen;struct bo *b=p;assert(bos);bos--;xfree(b->bits);xfree(b); }
static Bool offscreen(PixmapPtr p) { return bo(p) && bo(p)->bits; }
static Bool prepare_access(PixmapPtr p,int i) { (void)i;p->devPrivate.ptr=bo(p)->bits;return TRUE; }
static void finish_access(PixmapPtr p,int i) { (void)p;(void)i; }
static Bool prepare_solid(PixmapPtr p,int a,Pixel m,Pixel color)
{ (void)p;(void)a;(void)m;(void)color;return FALSE; }
static void solid(PixmapPtr p,int x,int y,int x2,int y2) { (void)p;(void)x;(void)y;(void)x2;(void)y2; }
static void done(PixmapPtr p) { (void)p; }
static PixmapPtr copy_source;
static Bool prepare_copy(PixmapPtr a,PixmapPtr b,int xd,int yd,int alu,Pixel mask)
{ (void)b;(void)xd;(void)yd;assert(alu==GXcopy && (uint32_t)mask==~0u);copy_source=a;return accelerated; }
static void copy(PixmapPtr p,int sx,int sy,int dx,int dy,int w,int h)
{
    copies++;
    for(int y=0;y<h;y++)memmove((char*)bo(p)->bits+(dy+y)*p->devKind+dx*4,
        (char*)bo(copy_source)->bits+(sy+y)*copy_source->devKind+sx*4,w*4);
}
static void wait_marker(ScreenPtr screen,int marker) { (void)screen;(void)marker; }
/* nouveau_exa_upload_to_screen / download_from_screen over the model BO. */
static Bool upload(PixmapPtr p,int x,int y,int w,int h,char *src,int pitch)
{
    for(int row=0;row<h;row++)memcpy((char*)bo(p)->bits+(y+row)*bo(p)->pitch+x*4,src+row*pitch,(size_t)w*4);
    return TRUE;
}
static Bool download(PixmapPtr p,int x,int y,int w,int h,char *dst,int pitch)
{
    for(int row=0;row<h;row++)memcpy(dst+row*pitch,(char*)bo(p)->bits+(y+row)*bo(p)->pitch+x*4,(size_t)w*4);
    return TRUE;
}
static int sync_bo(PixmapPtr p) { assert(bo(p));syncs++;return fence_error?-110:0; }
static const struct xddx_hooks hooks={.sync_pixmap=sync_bo};
static const struct xddx_driver driver={.hooks=&hooks};
struct buffer { DRI2BufferRec base; PixmapPtr pixmap; };
static unsigned names=1, buffers_live;
static DRI2BufferPtr create_buffer(DrawablePtr d,unsigned attachment,unsigned format)
{
    struct buffer *b=xcalloc(1,sizeof(*b));assert(b);buffers_live++;
    if(attachment==DRI2BufferFrontLeft){b->pixmap=(PixmapPtr)d;b->pixmap->refcnt++;}
    else b->pixmap=d->pScreen->CreatePixmap(d->pScreen,d->width,d->height,d->depth,0);
    assert(b->pixmap);b->base=(DRI2BufferRec){.attachment=attachment,.format=format,
        .name=names++,.pitch=b->pixmap->devKind,.cpp=4,.driverPrivate=b};return &b->base;
}
static void destroy_buffer(DrawablePtr d,DRI2BufferPtr base)
{ struct buffer *b=(void*)base;assert(buffers_live);buffers_live--;assert(d->pScreen->DestroyPixmap(b->pixmap));xfree(b); }
static unsigned region_copies;
static DRI2BufferPtr copied_to,copied_from;
static void copy_region(DrawablePtr d,RegionPtr r,DRI2BufferPtr dst,DRI2BufferPtr src)
{
    (void)d;region_copies++;copied_to=dst;copied_from=src;
    assert(r && REGION_EXTENTS(d->pScreen,r)->x2==d->width && REGION_EXTENTS(d->pScreen,r)->y2==d->height);
}
static Bool schedule(ClientPtr c,DrawablePtr d,DRI2BufferPtr front,DRI2BufferPtr back,CARD64 *target,
                      CARD64 divisor,CARD64 remainder,DRI2SwapEventPtr cb,void *data)
{
    (void)front;(void)back;(void)target;(void)divisor;(void)remainder;
    if(!deferred)DRI2SwapComplete(c,d,10,2,5,DRI2_BLIT_COMPLETE,cb,data);
    return TRUE;
}
static Bool get_msc(DrawablePtr d,CARD64 *ust,CARD64 *msc) { (void)d;*ust=1;*msc=1;return TRUE; }
static Bool wait_msc(ClientPtr c,DrawablePtr d,CARD64 t,CARD64 divisor,CARD64 remainder)
{ (void)divisor;(void)remainder;DRI2WaitMSCComplete(c,d,t,0,0);return TRUE; }
static ClientRec client, stranger;
static DrawablePtr registered_draw;
static unsigned blits;
static void blitted(ClientPtr c,void *data,int type,CARD64 ust,CARD64 msc,CARD64 sbc)
{ assert(c==&client && data==&blits && type==DRI2_BLIT_COMPLETE && !ust && msc==7 && sbc==1);blits++; }
static void completed(ClientPtr c,void *data,int type,CARD64 ust,CARD64 msc,CARD64 sbc)
{
    assert(c==&client && data==&callbacks && type==DRI2_BLIT_COMPLETE && ust==2000005 && msc==10 && sbc==1);
    /* A synchronous completion cannot destroy the resource whose
     * ScheduleSwap call has not returned yet. */
    assert(xddx_dri2_destroy(registered_draw,c)==-16);callbacks++;
}
static void vblank(int fd,unsigned sequence,unsigned sec,unsigned usec,void *data)
{ assert(fd>=32 && sequence==9 && sec==2 && usec==3 && data==(void*)0x1234);callbacks++; }
static unsigned xv_calls,xv_stops;
static int image_size(ScrnInfoPtr p,int id,unsigned short *w,unsigned short *h,int *pitch,int *offset)
{ (void)p;assert(id==0x32595559);pitch[0]=*w*2;offset[0]=0;return *w * *h * 2; }
static int put_image(ScrnInfoPtr p,short sx,short sy,short dx,short dy,short sw,short sh,short dw,short dh,
                     int id,unsigned char *data,short w,short h,Bool sync,RegionPtr clip,pointer port,DrawablePtr draw)
{
    (void)p;assert(!sx && !sy && !dx && !dy && sw==8 && sh==2 && dw==8 && dh==2);
    assert(id==0x32595559 && data[0]==1 && w==8 && h==2 && sync && port==&xv_calls && draw);
    xv_calls++;REGION_TRANSLATE(draw->pScreen,clip,1,1);return Success;
}
static void stop_video(ScrnInfoPtr p,pointer port,Bool exit)
{ (void)p;assert(port==&xv_calls && exit);xv_stops++; }
static unsigned event_blocks,event_wakes;
static void event_wake(pointer data,int error,pointer mask)
{ (void)data;(void)error;(void)mask;event_wakes++; }
static void event_block(pointer data,OSTimePtr timeout,pointer mask)
{
    (void)timeout;(void)mask;event_blocks++;
    assert(xddx_destroy(&owner)==-16);
    RemoveBlockAndWakeupHandlers(event_block,event_wake,data);
}
int main(void)
{
    owner.sv=&services;owner.driver=&driver;owner.state=XDDX_ACTIVE;xddx_current=&owner;
    s=&owner.screens[0];s->scrn=&scrn;owner.current=s;xf86Screens[0]=&scrn;
    scrn.pScreen=&s->screen;scrn.depth=24;scrn.bitsPerPixel=32;scrn.displayWidth=32;scrn.vtSema=TRUE;
    assert(fbScreenInit(&s->screen,NULL,32,16,96,96,32,32));
    int fd=drmOpen("nouveau","pci:0000:01:00.0");assert(fd>=32 && opens==1);
    drmVersionPtr version=drmGetVersion(fd);assert(version && version->version_major==1 && !strcmp(version->name,"nouveau"));drmFreeVersion(version);
    ioctl_error=-11;assert(drmSetMaster(fd)==-1 && *xddx_errno_location()==110 && owner.fault);
    owner.fault=NULL;ioctl_error=0; /* isolated provider fixture, no GPU submitted */
    void *view=xddx_mmap(NULL,sizeof(mapping),3,1,fd,4096);assert(view==mapping && maps==1);
    assert(drmClose(fd)==-1 && *xddx_errno_location()==16);
    unmap_error=-16;assert(xddx_munmap(view,sizeof(mapping))==-1 && !unmaps);
    unmap_error=0;assert(!xddx_munmap(view,sizeof(mapping)) && unmaps==1);
    drmEventContext events={.version=2,.vblank_handler=vblank};event_mode=1;
    assert(!drmHandleEvent(fd,&events) && callbacks==1);event_mode=2;
    assert(drmHandleEvent(fd,&events)==-1 && *xddx_errno_location()==5 && owner.fault);
    owner.fault=NULL; /* isolated stopped event fixture */
    assert(!drmHandleEvent(fd,&events));
    assert(RegisterBlockAndWakeupHandlers(event_block,event_wake,&event_blocks));
    assert(!xddx_dispatch(&owner) && event_blocks==1 && !event_wakes);
    assert(!xddx_dispatch(&owner) && event_blocks==1 && !owner.event_handlers);
    ExaDriverRec exa={.exa_major=EXA_VERSION_MAJOR,.exa_minor=EXA_VERSION_MINOR,
        .flags=EXA_OFFSCREEN_PIXMAPS|EXA_HANDLES_PIXMAPS|EXA_MIXED_PIXMAPS,.pixmapOffsetAlign=256,.pixmapPitchAlign=64,
        .maxX=4096,.maxY=4096,.CreatePixmap2=create_bo,.DestroyPixmap=destroy_bo,.PixmapIsOffscreen=offscreen,
        .PrepareAccess=prepare_access,.FinishAccess=finish_access,.PrepareSolid=prepare_solid,.Solid=solid,.DoneSolid=done,
        .PrepareCopy=prepare_copy,.Copy=copy,.DoneCopy=done,.WaitMarker=wait_marker,
        .UploadToScreen=upload,.DownloadFromScreen=download};
    assert(exaDriverInit(&s->screen,&exa));
    struct bo *frontbo=bo(&s->screen.pixmap);frontbo->pitch=128;frontbo->height=16;frontbo->bits=xcalloc(16,128);
    PixmapPtr a=s->screen.CreatePixmap(&s->screen,16,8,24,0),b=s->screen.CreatePixmap(&s->screen,16,8,24,0);assert(a && b);
    exaMoveInPixmap(a);exaMoveInPixmap(b);assert(bo(a) && bo(b) && !owner.fault);
    for(unsigned i=0;i<128;i++)bo(a)->bits[i]=i+0x100;
    GCPtr gc=GetScratchGC(24,&s->screen);assert(gc && gc->ops->CopyArea);
    BoxRec box={2,1,11,6};RegionPtr clip=REGION_CREATE(&s->screen,&box,1);assert(clip);
    gc->funcs->ChangeClip(gc,CT_REGION,clip,0);ValidateGC(&b->drawable,gc);
    gc->ops->CopyArea(&a->drawable,&b->drawable,gc,0,0,16,8,0,0);assert(!owner.fault && copies==1 && syncs>=2);
    assert(bo(b)->bits[18]==bo(a)->bits[18] && !bo(b)->bits[0]);
    accelerated=0;bo(b)->bits[18]=0;
    gc->ops->CopyArea(&a->drawable,&b->drawable,gc,0,0,16,8,0,0);assert(!owner.fault && bo(b)->bits[18]==bo(a)->bits[18]);
    assert(!a->devPrivate.ptr && !b->devPrivate.ptr);FreeScratchGC(gc);accelerated=1;
    refuse_bo=1;PixmapPtr cpu=s->screen.CreatePixmap(&s->screen,8,4,24,0);
    assert(cpu && !bo(cpu));exaMoveInPixmap(cpu);assert(!bo(cpu)); /* declined: stays in system memory */
    assert(xddx_exa_prepare_access(cpu,EXA_PREPARE_DEST) && cpu->devPrivate.ptr);
    for(unsigned row=0;row<4;row++)for(unsigned x=0;x<8;x++)((uint32_t*)((char*)cpu->devPrivate.ptr+row*cpu->devKind))[x]=row*8+x;
    exaFinishAccess(&cpu->drawable,EXA_PREPARE_DEST);
    refuse_bo=0;exaMoveInPixmap(cpu);assert(bo(cpu) && !cpu->devPrivate.ptr && bo(cpu)->bits[bo(cpu)->pitch/4+3]==11);
    assert(s->screen.DestroyPixmap(cpu));
    XF86ImageRec image={.id=0x32595559};DevUnion port={.ptr=&xv_calls};
    XF86VideoAdaptorRec adapter={.nPorts=1,.pPortPrivates=&port,.nImages=1,.pImages=&image,
        .PutImage=put_image,.StopVideo=stop_video,.QueryImageAttributes=image_size};
    XF86VideoAdaptorPtr adapters[]={&adapter};assert(xf86XVScreenInit(&s->screen,adapters,1));adapters[0]=NULL;
    unsigned char y[16]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16},u[4]={21,22,23,24},v[4]={31,32,33,34},packed[32]={0};
    xf86XVCopyYUV12ToPacked(y,v,u,packed,8,4,16,2,8);
    assert(packed[0]==1 && packed[1]==21 && packed[2]==2 && packed[3]==31 && packed[16]==9 && packed[17]==21);
    struct xddx_xv_image request={.format=image.id,.data=packed,.bytes=sizeof(packed),.width=8,.height=2,
        .src_w=8,.src_h=2,.dst_w=8,.dst_h=2};
    RegionRec video_clip;BoxRec video_box={0,0,8,2};REGION_INIT(&s->screen,&video_clip,&video_box,1);
    request.bytes--;assert(xddx_xv_put_image(b,&request,&video_clip)==-22 && !xv_calls);request.bytes++;
    assert(!xddx_xv_put_image(b,&request,&video_clip) && xv_calls==1 && REGION_EXTENTS(&s->screen,&video_clip)->x1==0);
    assert(!xddx_xv_stop(&s->screen,0,0) && xv_stops==1);REGION_UNINIT(&s->screen,&video_clip);
    xfree(s->adaptors);s->adaptors=NULL;s->adaptor_count=0;
    const char *names_stack[]={"nouveau","nouveau"};
    DRI2InfoRec info={.version=4,.fd=fd,.driverName="nouveau",.deviceName="/dev/dri/card0",
        .CreateBuffer=create_buffer,.DestroyBuffer=destroy_buffer,.CopyRegion=copy_region,
        .ScheduleSwap=schedule,.GetMSC=get_msc,.ScheduleWaitMSC=wait_msc,.numDrivers=2,.driverNames=names_stack};
    assert(DRI2ScreenInit(&s->screen,&info));registered_draw=&a->drawable;
    assert(!xddx_dri2_create(registered_draw,&client));
    DrawablePtr found=NULL;assert(dixLookupDrawable(&found,a->drawable.id,&stranger,0,0)!=Success);
    assert(dixLookupDrawable(&found,a->drawable.id,serverClient,0,0)==Success && found==registered_draw);
    unsigned attachments[]={DRI2BufferFrontLeft,DRI2BufferBackLeft},formats[]={24,24};DRI2BufferPtr buffers[2];
    assert(!xddx_dri2_buffers(registered_draw,&client,attachments,formats,2,buffers) && buffers_live==2);
    assert(xddx_dri2_buffers(registered_draw,&stranger,attachments,formats,2,buffers)==-22);
    callbacks=0;CARD64 target=0;
    assert(!xddx_dri2_swap(registered_draw,&client,0,1,&target,0,0,completed,&callbacks) && callbacks==1);
    deferred=1;assert(!xddx_dri2_swap(registered_draw,&client,0,1,&target,0,0,NULL,NULL));
    assert(xddx_dri2_busy(&s->screen) && xddx_dri2_destroy(registered_draw,&client)==-16);
    DRI2CloseScreen(&s->screen);assert(s->dri2 && buffers_live==2);
    DRI2SwapComplete(&client,registered_draw,11,2,6,DRI2_BLIT_COMPLETE,NULL,NULL);
    owner.state=XDDX_AWAY;assert(xddx_dri2_destroy(registered_draw,&client)==-16);owner.state=XDDX_ACTIVE;
    assert(!xddx_dri2_busy(&s->screen) && !xddx_dri2_destroy(registered_draw,&client) && !buffers_live);
    DRI2CloseScreen(&s->screen);assert(!s->dri2);
    /* fx-gpumerge round 3: a version-3 record (no scheduler; ATI 6.14.6 on
     * this server) is accepted as xorg-server 1.9.0 DRI2ScreenInit accepts
     * it, and its swap is the 1.9.0 DRI2SwapBuffers blit: CopyRegion of the
     * whole drawable front <- back, then DRI2SwapComplete(BLIT). */
    DRI2InfoRec v3={.version=3,.fd=fd,.driverName="nouveau",.deviceName="/dev/dri/card0",
        .CreateBuffer=create_buffer,.DestroyBuffer=destroy_buffer,.CopyRegion=copy_region,
        .ScheduleSwap=schedule /* ignored below version 4 */};
    assert(DRI2ScreenInit(&s->screen,&v3));
    int major=0,minor=0;DRI2Version(&major,&minor);assert(major==1 && minor==1);
    assert(!xddx_dri2_create(registered_draw,&client));
    assert(!xddx_dri2_buffers(registered_draw,&client,attachments,formats,2,buffers) && buffers_live==2);
    target=7;deferred=1;
    assert(!xddx_dri2_swap(registered_draw,&client,0,1,&target,0,0,blitted,&blits));
    assert(region_copies==1 && copied_to==buffers[0] && copied_from==buffers[1] && blits==1 && !xddx_dri2_busy(&s->screen));
    deferred=0;
    assert(!xddx_dri2_destroy(registered_draw,&client) && !buffers_live);
    DRI2CloseScreen(&s->screen);assert(!s->dri2);
    /* A partial version-4 scheduler is refused (the three callbacks together). */
    DRI2InfoRec partial=info;partial.GetMSC=NULL;assert(!DRI2ScreenInit(&s->screen,&partial) && !s->dri2);
    assert(!xddx_exa_copy_pixmaps(a,b,0,0,0,0,16,8,GXcopy,~0u));fence_error=1;
    assert(xddx_exa_copy_pixmaps(a,b,0,0,0,0,16,8,GXcopy,~0u)==-5 && owner.fault && s->exa_sync_failed);
    assert(!s->screen.DestroyPixmap(a));owner.fault=NULL;s->exa_sync_failed=false;fence_error=0;
    assert(s->screen.DestroyPixmap(a) && s->screen.DestroyPixmap(b));exaDriverFini(&s->screen);assert(!bos);
    PictTransform identity={.matrix={{65536,0,0},{0,65536,0},{0,0,65536}}};PictVector point={{65536,-131072,65536}};
    assert(PictureTransformPoint(&identity,&point) && point.vector[0]==65536 && point.vector[1]==-131072);
    identity.matrix[2][2]=0;PictVector before=point;assert(!PictureTransformPoint(&identity,&point) && !memcmp(&before,&point,sizeof(point)));
    assert(!drmClose(fd) && closes==1);assert(!xddx_drm_fini(&owner));xddx_objects_screen_fini(&s->screen);xddx_free_all();
    assert(!live);
    puts("native DRM/DRI2: nested version, bounded retries, mapping retention, malformed events, CopyArea GPU dispatch/CPU access, authentication boundaries, deferred lifetime, fence-fault retention PASS");
    return 0;
}
