/* Native transport for the whole original application/low-level libraries.
 * Hardware addresses are kernel-private borrows from the existing owner.
 * No user MMIO/VRAM mapping or second device/master is created.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "via_xvmc_client.h"
#include "via_driver.h"
#include "via_screen.h"
#include "xddx_drm.h"
#include "xddx_dri.h"
#include "xddx_protocol.h"
#include "xddx_xv.h"
#include "xddx_xvmc.h"
#include "drm_sarea.h"
#include <X11/extensions/XvMCproto.h>
#include <errno.h>
#include <limits.h>
#include <string.h>
typedef int Status;
typedef struct { VisualPtr visual; } CX_VisualInfo;
typedef unsigned long CX_Drawable;
typedef void *CX_GC;
typedef struct { char *data; unsigned width,height; int id; int *pitches,*offsets; } CX_Image;
typedef struct chrome_xvmc_connection CX_Display;
#define getDRIDrawableInfoLocked CX_PREFIX(getDRIDrawableInfoLocked)
#define driDestroyHashContents CX_PREFIX(driDestroyHashContents)
#define pthread_mutex_init(lock,attr) (*(lock)=0)
#define pthread_mutex_destroy(lock) (*(lock)=0)
#define pthread_mutex_lock(lock) ((void)(lock))
#define pthread_mutex_unlock(lock) ((void)(lock))
#define _X_EXPORT
#include "gen/xvmc_client_records.h"
struct cx_bo { struct cx_bo *next; struct buffer_object *bo; unsigned index; };
struct chrome_xvmc_connection {
    struct chrome_xvmc_client_transport transport;
    XvMCContext context;
    struct cx_bo *bos;
    uint64_t start,call_start,last;
    unsigned attempts,next_bo;
    bool ll_retained; /* the original low-level close actually kept xl */
    struct chrome_xvmc_connection *orphan_next; /* unattached after a refused DIX retirement */
    unsigned maps,map_mask,connection_refs,fd_refs;
    int fd;                   /* the connection's own DRM file (drmOpen) */
    drm_handle_t sarea_handle; /* DRIOpenConnection's hSAREA */
    XID dri_id;               /* the XF86DRI context resource */
    struct chrome_dri_release *dri_release; /* reserved before the DRI context */
    int error;
    bool retiring;
    bool retirement_proven,dri_context,failed_call;
    XID retiring_child;
    bool allocation_failed;
    unsigned context_count; int global_fd;
    drmAddress sAreaAddress,fbAddress,mmioAddress;
    RegionPtr clip;
    drm_sarea_t draw_area;
    bool (*draw_ready)(void *);
    void *draw_ctx;
    uint32_t wire[16];
    bool wire_pending;
    unsigned char *wire_data;
    size_t wire_bytes,wire_pos;
};
static CX_Display *CX_current;
static bool CX_ready(void)
{
    CX_Display *d=CX_current;
    return d && !d->failed_call && (!d->error || (d->retiring && d->retirement_proven)) &&
        d->transport.ready && d->transport.ready(d->transport.ctx) &&
        viaNativeScreenReady(d->transport.scrn) && xddx_current && xddx_current->sv->now_us &&
        xddx_current->sv->now_us(xddx_current->sv->ctx)-d->call_start<XDDX_ENGINE_BUDGET_US;
}
static void CX_fail(void) { if(CX_current){CX_current->failed_call=true;if(!CX_current->error)CX_current->error=-13;} }
static bool CX_failed(void) { return !CX_ready(); }
static bool CX_draw_ready(CX_Display *d)
{ return d==CX_current && CX_ready() && d->draw_ready && d->draw_ready(d->draw_ctx); }
static void CX_ll_retain(bool retained) { if (CX_current) CX_current->ll_retained=retained; }
static bool CX_ll_retained(void) { return CX_current && CX_current->ll_retained; }
static void CX_wait_begin(void)
{
    if (CX_current) {
        CX_current->attempts=0;
        CX_current->start=CX_current->last=xddx_current->sv->now_us(xddx_current->sv->ctx);
    }
}
/* Upstream's own time budgets (VIA_DMAWAITTIMEOUT and the others) decide
 * every timeout. This check adds only the owner's readiness, a frozen-clock
 * detector (CX_STALLED_POLLS polls without any clock progress, when no
 * budget can be measured) and the platform's whole-call bound, which is
 * longer than every upstream budget (review r1 finding 3). */
#define CX_STALLED_POLLS 50000u
static bool CX_retry(void)
{
    if(!CX_ready()){CX_fail();return false;}
    uint64_t now=xddx_current->sv->now_us(xddx_current->sv->ctx);
    if(now!=CX_current->last){CX_current->last=now;CX_current->attempts=0;}
    if(++CX_current->attempts>=CX_STALLED_POLLS || now-CX_current->start>=XDDX_ENGINE_BUDGET_US) {CX_fail();return false;}
    return true;
}
static CARD32 CX_checked_read(unsigned offset)
{ if(!CX_ready())return 0; CARD32 v=MMIO_IN32(VIAPTR(CX_current->transport.scrn)->MapBase,offset);if(!CX_ready())CX_fail();return v; }
#define CX_read(xl,reg) CX_checked_read(reg)
static uint32_t CX_tail_word(const unsigned char *p,unsigned n)
{ uint32_t v=0;for(unsigned i=0;i<n;i++)v|=(uint32_t)p[i]<<(8*i);return v; }
static uint32_t CX_take_word(const unsigned char **p)
{ uint32_t v=CX_tail_word(*p,4);*p+=4;return v; }
struct cx_timeval { uint64_t tv_sec,tv_usec; };
struct cx_timezone { int tz_minuteswest,tz_dsttime; };
struct cx_timespec { long tv_sec,tv_nsec; };
#define timeval cx_timeval
#define timezone cx_timezone
#define timespec cx_timespec
static int CX_gettimeofday(struct cx_timeval *v,void *tz)
{ (void)tz;uint64_t t=xddx_current->sv->now_us(xddx_current->sv->ctx);v->tv_sec=t/1000000;v->tv_usec=t%1000000;return 0; }
static int CX_nanosleep(const struct cx_timespec *in,struct cx_timespec *out)
{ (void)in;(void)out;if(CX_ready())xddx_current->sv->delay_us(xddx_current->sv->ctx,1);return 0; }
#define gettimeofday CX_gettimeofday
#define nanosleep CX_nanosleep
static int CX_protocol(void *request,unsigned size,void *reply,unsigned bytes,unsigned *used)
{
    if(!CX_ready())return BadAccess;
    int e=CX_current->transport.protocol(CX_current->transport.ctx,request,size,reply,bytes,used);
    return e ? e==-12 ? BadAlloc:BadAccess : Success;
}
static int _xvmc_create_context(CX_Display *d,XvMCContext *context,int *count,unsigned **data)
{
    (void)d;
    unsigned char reply[32+sizeof(ViaXvMCCreateContextRec)];unsigned used=0;
    xvmcCreateContextReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_CreateContext,
        .context_id=context->context_id,.port=context->port,.surface_type_id=context->surface_type_id,
        .width=context->width,.height=context->height,.flags=context->flags};
    /* Reserve the copied reply before the upstream server publishes a BO. */
    *data=xalloc(sizeof(ViaXvMCCreateContextRec));if(!*data)return BadAlloc;
    int e=CX_protocol(&q,sizeof(q),reply,sizeof(reply),&used);
    if(e || used!=sizeof(reply)){xfree(*data);*data=NULL;return e?e:BadAlloc;}
    xvmcCreateContextReply actual;memcpy(&actual,reply,sizeof(actual));
    context->width=actual.width_actual;context->height=actual.height_actual;context->flags=actual.flags_return;
    memcpy(*data,reply+32,sizeof(ViaXvMCCreateContextRec));*count=sizeof(ViaXvMCCreateContextRec)/4;return Success;
}
static int _xvmc_destroy_context(CX_Display *d,XvMCContext *context)
{
    if(d->retiring)return Success; /* Inside that very original DIX destructor. */
    xvmcDestroyContextReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_DestroyContext,.context_id=context->context_id};unsigned used=0;
    return CX_protocol(&q,sizeof(q),NULL,0,&used);
}
static int CX_child_create(CX_Display *d,XvMCContext *c,void *child,bool sub,int *count,unsigned **data)
{
    (void)d;
    unsigned reply[32/4+VIA_MAX_BUFS+2],used=0;
    *data=xcalloc(VIA_MAX_BUFS+2,sizeof(unsigned));if(!*data)return BadAlloc;
    int e;
    if(sub){XvMCSubpicture *s=child;xvmcCreateSubpictureReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_CreateSubpicture,
        .subpicture_id=s->subpicture_id,.context_id=c->context_id,.xvimage_id=s->xvimage_id,.width=s->width,.height=s->height};
        e=CX_protocol(&q,sizeof(q),reply,sizeof(reply),&used);}
    else {XvMCSurface *s=child;xvmcCreateSurfaceReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_CreateSurface,
        .surface_id=s->surface_id,.context_id=c->context_id};e=CX_protocol(&q,sizeof(q),reply,sizeof(reply),&used);}
    if(e || used<32 || used>sizeof(reply)){xfree(*data);*data=NULL;return e?e:BadAlloc;}
    if(sub){
        XvMCSubpicture *s=child;xvmcCreateSubpictureReply actual;memcpy(&actual,reply,sizeof(actual));
        s->context_id=c->context_id;s->width=actual.width_actual;s->height=actual.height_actual;
        s->num_palette_entries=actual.num_palette_entries;s->entry_bytes=actual.entry_bytes;
        memcpy(s->component_order,actual.component_order,sizeof(s->component_order));
    }else{
        XvMCSurface *s=child;s->context_id=c->context_id;s->surface_type_id=c->surface_type_id;
        s->width=c->width;s->height=c->height;
    }
    *count=(used-32)/4;memcpy(*data,reply+8,used-32);return Success;
}
#define _xvmc_create_surface(d,c,s,n,p) CX_child_create(d,c,s,false,n,p)
#define _xvmc_create_subpicture(d,c,s,n,p) CX_child_create(d,c,s,true,n,p)
static int _xvmc_destroy_surface(CX_Display *d,XvMCSurface *s)
{ if(d->retiring_child==s->surface_id)return Success;xvmcDestroySurfaceReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_DestroySurface,.surface_id=s->surface_id};unsigned u=0;return CX_protocol(&q,sizeof(q),NULL,0,&u); }
static int _xvmc_destroy_subpicture(CX_Display *d,XvMCSubpicture *s)
{ if(d->retiring_child==s->subpicture_id)return Success;xvmcDestroySubpictureReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_DestroySubpicture,.subpicture_id=s->subpicture_id};unsigned u=0;return CX_protocol(&q,sizeof(q),NULL,0,&u); }
static int XvMCQueryExtension(CX_Display *d,int *event,int *error)
{ (void)d;ExtensionEntry *e=CheckExtension(XvMCName);if(!e || !CX_ready())return 0;*event=e->eventBase;*error=e->errorBase;return 1; }
static int XvMCQueryVersion(CX_Display *d,int *major,int *minor)
{ (void)d;xvmcQueryVersionReq q={.length=sizeof(q)/4,.xvmcReqType=xvmc_QueryVersion};xvmcQueryVersionReply r;unsigned n=0;int e=CX_protocol(&q,sizeof(q),&r,sizeof(r),&n);if(!e){*major=r.major;*minor=r.minor;}return e; }
static int XLockDisplay(CX_Display *d) { if(d!=CX_current || !CX_ready())CX_fail();return 0; }
static int XUnlockDisplay(CX_Display *d) { return XLockDisplay(d); }
static int XSync(CX_Display *d,int discard) { (void)discard;return XLockDisplay(d); }
static int XMatchVisualInfo(CX_Display *d,int screen,int depth,int type,CX_VisualInfo *v)
{ ScrnInfoPtr s=d->transport.scrn;if(!CX_ready() || screen!=s->scrnIndex || depth!=s->depth || type!=TrueColor)return 0;v->visual=&xddx_current->current->visual;return 1; }
/* The X.Org 1.7.7 XF86DRI server side of this in-kernel client: context
 * and connection requests reach the compiled dri.c function that their
 * xf86dri.c ProcXF86DRI* handler calls, with that handler's arguments. The
 * xf86dri.c handlers themselves (dispatch, byte swapping) are not imported;
 * PATCHES item 46a lists every request, including the local drawable
 * adapters. The client is local (LocalClient). */
static Bool uniDRIQueryDirectRenderingCapable(CX_Display *d,int screen,int *capable)
{
    Bool value=FALSE;*capable=0;
    if(!CX_ready() || screen!=d->transport.scrn->scrnIndex ||
       !DRIQueryDirectRenderingCapable(d->transport.scrn->pScreen,&value))return FALSE;
    /* The platform lends DRI to this server only while it is borrowed. */
    *capable=value && VIAPTR(d->transport.scrn)->native_dri_borrowed;return TRUE;
}
static Bool uniDRIOpenConnection(CX_Display *d,int screen,drm_handle_t *area,char **bus)
{
    char *name=NULL;*bus=NULL;*area=0;
    if(!CX_ready() || screen!=d->transport.scrn->scrnIndex ||
       !DRIOpenConnection(d->transport.scrn->pScreen,area,&name) || !name)return FALSE;
    /* ProcXF86DRIOpenConnection writes a copy of the server's string. */
    if(!(*bus=xstrdup(name)))return FALSE;
    d->sarea_handle=*area;d->connection_refs++;return TRUE;
}
static Bool uniDRICloseConnection(CX_Display *d,int screen)
{
    if(screen!=d->transport.scrn->scrnIndex || !d->connection_refs ||
       !DRICloseConnection(d->transport.scrn->pScreen))return FALSE;
    d->connection_refs--;return TRUE;
}
static Bool uniDRIAuthConnection(CX_Display *d,int screen,unsigned magic)
{
    /* DRIAuthConnection: drmAuthMagic on the server's master file, which
     * authenticates the connection's own file (drm_authmagic). */
    return CX_ready() && screen==d->transport.scrn->scrnIndex &&
        DRIAuthConnection(d->transport.scrn->pScreen,magic);
}
static Bool uniDRICreateContext(CX_Display *d,int screen,XID id,drm_context_t *context)
{
    /* ProcXF86DRICreateContext passes a NULL visual. DRIExtensionInit runs
     * once per generation first, as XFree86DRIExtensionInit does. */
    if(!CX_ready() || d->dri_context || !id || screen!=d->transport.scrn->scrnIndex ||
       !xddx_dri1_extension_init())return FALSE;
    struct chrome_dri_release *r=d->transport.reserve_dri(d->transport.ctx,id);
    if(!r)return FALSE;
    if(!DRICreateContext(d->transport.scrn->pScreen,NULL,id,context)){xfree(r);return FALSE;}
    d->dri_release=r;
    d->dri_context=true;d->dri_id=id;return TRUE;
}
static Bool uniDRIDestroyContext(CX_Display *d,int screen,XID id)
{
    if(screen!=d->transport.scrn->scrnIndex || !d->dri_context || id!=d->dri_id)return FALSE;
    /* DRIDestroyContext frees the resource (DRIContextPrivDelete, then
     * drmDestroyContext). A retirement runs inside the DIX pre-unlink guard,
     * where the database refuses frees: this asynchronous request is then
     * completed by the owner once the request that ran the guard returns. */
    if(!DRIDestroyContext(d->transport.scrn->pScreen,id))return FALSE;
    if(xddx_dri1_context_listed(id)) {
        if(!d->transport.release_dri(d->transport.ctx,d->dri_release))return FALSE;
    } else xfree(d->dri_release);
    d->dri_release=NULL;
    d->dri_context=false;d->dri_id=0;return TRUE;
}
static XID CX_alloc_id(CX_Display *d)
{
    /* XAllocID: a fresh name of this client's resource range. */
    XID id=d==CX_current && CX_ready() ? d->transport.alloc_id(d->transport.ctx) : 0;
    if(!id)CX_fail();
    return id;
}
static int CX_drmOpen(const char *driver,const char *bus)
{
    /* The original per-connection DRM file: the shared libdrm descriptor
     * table opens a new file of the display owner's VIA master transport. */
    if(!CX_ready() || CX_current->fd_refs)return -1;
    int fd=drmOpen(driver,bus);
    if(fd<0)return fd;
    CX_current->fd=fd;CX_current->fd_refs=1;return fd;
}
static int CX_drmClose(int fd)
{
    if(!CX_current->fd_refs || fd!=CX_current->fd)return -1;
    int e=drmClose(fd);
    if(e){CX_fail();return e;} /* the file stays open: retained */
    CX_current->fd_refs=0;CX_current->fd=-1;return 0;
}
static int CX_drmGetMagic(int fd,unsigned *magic)
{
    *magic=0;
    if(!CX_ready() || !CX_current->fd_refs || fd!=CX_current->fd)return -1;
    drm_magic_t value=0;int e=drmGetMagic(fd,&value);
    if(!e)*magic=value;
    return e;
}
static int CX_drmMap(int fd,drm_handle_t token,drmSize bytes,drmAddressPtr out)
{
    CX_Display *d=CX_current;VIAPtr v=VIAPTR(d->transport.scrn);
    if(!CX_ready() || !d->fd_refs || fd!=d->fd || !xddx_drm_fd_valid(fd) || !out)return -1;
    unsigned bit;void *address;
    if(token==v->xvmc.mmioBase && bytes==VIA_MMIO_REGSIZE){address=v->MapBase;bit=1;}
    else if(token==v->xvmc.fbBase && bytes==(unsigned)v->videoRambytes){address=v->FBBase;bit=2;}
    else if(d->connection_refs && token==d->sarea_handle && bytes==(unsigned)v->pDRIInfo->SAREASize){
        address=DRIGetSAREAPrivate(d->transport.scrn->pScreen);if(!address)return -1;
        address=(char *)address-sizeof(XF86DRISAREARec);bit=4;
    }
    else return -1;
    if(!address || (d->map_mask&bit))return -1;
    *out=address;d->map_mask|=bit;d->maps++;return 0;
}
static int CX_drmUnmap(drmAddress address,drmSize bytes)
{
    CX_Display *d=CX_current;VIAPtr v=VIAPTR(d->transport.scrn);unsigned bit=0;
    if(address==v->MapBase && bytes==VIA_MMIO_REGSIZE)bit=1;
    else if(address==v->FBBase && bytes==(unsigned)v->videoRambytes)bit=2;
    else if(address==d->sAreaAddress && bytes==(unsigned)v->pDRIInfo->SAREASize)bit=4;
    if(!bit || !(d->map_mask&bit) || !d->maps)return -1;
    d->map_mask&=~bit;d->maps--;return 0;
}
static int CX_command(int fd,unsigned command,void *data,unsigned bytes)
{
    CX_Display *d=CX_current;ScrnInfoPtr s=d->transport.scrn;
    if(!CX_ready() || !d->fd_refs || fd!=d->fd)return -13;
    if(command==DRM_VIA_ALLOCMEM && bytes==sizeof(drm_via_mem_t)) {
        drm_via_mem_t *m=data;if(m->type!=VIA_MEM_VIDEO || !m->size || m->size>UINT_MAX)return -22;
        struct cx_bo *b=xcalloc(1,sizeof(*b));if(!b)return -12;
        b->bo=drm_bo_alloc(s,m->size,32,TTM_PL_FLAG_VRAM);
        if(!b->bo){xfree(b);return -12;}
        b->index=++d->next_bo;b->next=d->bos;d->bos=b;
        m->index=b->index;m->offset=b->bo->offset;return 0;
    }
    if(command==DRM_VIA_FREEMEM && bytes==sizeof(drm_via_mem_t)) {
        drm_via_mem_t *m=data;struct cx_bo **link=&d->bos;
        while(*link && (*link)->index!=m->index)link=&(*link)->next;
        if(!*link)return -22;struct cx_bo *b=*link;
        /* drm_bo_free is void; its release counter is the actual retention
         * proof. A refused release keeps b for the retried stage. */
        unsigned frees=VIAPTR(s)->native_bo_frees;
        drm_bo_free(s,b->bo);
        if(VIAPTR(s)->native_bo_frees==frees){CX_fail();return -13;}
        *link=b->next;xfree(b);return 0;
    }
    int error=command==DRM_VIA_WAIT_IRQ ? drmCommandWriteRead(fd,command,data,bytes) :
        drmCommandWrite(fd,command,data,bytes);
    if(error && error!=-11)CX_fail();return error;
}
#define drmOpen CX_drmOpen
#define drmClose CX_drmClose
#define drmGetMagic CX_drmGetMagic
#define drmMap CX_drmMap
#define drmUnmap CX_drmUnmap
#define drmCommandWrite CX_command
#define drmCommandWriteRead CX_command
extern void *NXD_drmHashCreate(void);
extern int NXD_drmHashDestroy(void *);
extern int NXD_drmHashLookup(void *,unsigned long,void **);
extern int NXD_drmHashInsert(void *,unsigned long,void *);
extern int NXD_drmHashDelete(void *,unsigned long);
extern int NXD_drmHashFirst(void *,unsigned long *,void **);
extern int NXD_drmHashNext(void *,unsigned long *,void **);
#define drmHashCreate NXD_drmHashCreate
#define drmHashDestroy NXD_drmHashDestroy
#define drmHashLookup NXD_drmHashLookup
#define drmHashInsert NXD_drmHashInsert
#define drmHashDelete NXD_drmHashDelete
#define drmHashFirst NXD_drmHashFirst
#define drmHashNext NXD_drmHashNext
#define XFree xddx_free
static char *CX_strdup(const char *s)
{ char *p=xddx_strdup(s);if(!p)CX_current->allocation_failed=true;return p; }
#define strdup CX_strdup
#define fprintf(stream,...) xf86Msg(X_WARNING,__VA_ARGS__)
#define printf(...) xf86Msg(X_INFO,__VA_ARGS__)
#undef DRM_LOCK
#undef DRM_UNLOCK
#undef DRM_LIGHT_LOCK
#define DRM_LOCK(fd,lock,context,flags) ((void)CX_ready())
#define DRM_UNLOCK(fd,lock,context) ((void)CX_ready())
#define DRM_LIGHT_LOCK(fd,lock,context) ((void)CX_ready())
#undef UNICHROME_LOCK
#undef UNICHROME_UNLOCK
#define UNICHROME_LOCK(fd,idx,sarea,context,last,ret) do{last=0;ret=CX_ready()?0:-1;}while(0)
#define UNICHROME_UNLOCK(fd,idx,sarea,context) ((void)CX_ready())
/* XVideo and drawable services are defined after the original private types. */
#include "via_xvmc_client_video.h"
#include "via_xvmc_client_dri.h"
#if CX_PRO
#include "gen/xvmc_client_pro.c.inc"
#else
#include "gen/xvmc_client_normal.c.inc"
#endif
int CX_CREATE(const struct chrome_xvmc_client_transport *t,XID id,XID port,int format,
    unsigned width,unsigned height,unsigned flags,struct chrome_xvmc_connection **out)
{
    if(!t || !t->scrn || !t->client || !t->protocol || !t->ready || !t->alloc_id ||
       !t->reserve_dri || !t->release_dri || !out || CX_current)return -22;
    CX_Display *d=xcalloc(1,sizeof(*d));if(!d)return -12;
    d->transport=*t;d->context.context_id=id;CX_current=d;
    d->call_start=xddx_current->sv->now_us(xddx_current->sv->ctx);CX_wait_begin();
    int e=CX_PREFIX(XvMCCreateContext)(d,port,format,width,height,flags,&d->context);
    if(!e){
        int major=0,minor=0,patch=0,origin=0,size=0,stride=0,private_bytes=0;
        char *name=NULL;void *private=NULL;drm_handle_t fb=0;
        Bool ok=uniDRIQueryVersion(d,&major,&minor,&patch) && major==XF86DRI_MAJOR_VERSION &&
            uniDRIGetClientDriverName(d,t->scrn->scrnIndex,&major,&minor,&patch,&name) && name &&
            !strcmp(name,VIAPTR(t->scrn)->pDRIInfo->clientDriverName) &&
            uniDRIGetDeviceInfo(d,t->scrn->scrnIndex,&fb,&origin,&size,&stride,&private_bytes,&private);
        xfree(name);xfree(private);
        if(!ok){e=BadAlloc;CX_PREFIX(XvMCDestroyContext)(d,&d->context);}
    }
    if(!e && !CX_ready())e=BadAccess;
    CX_current=NULL;
    if(e){if(!d->context.privData && !d->bos)xfree(d);else *out=d;return e==BadAlloc?-12:-13;}
    *out=d;return 0;
}
int CX_DESTROY(struct chrome_xvmc_connection *d)
{
    if(!d)return 0;
    /* The enclosing original DIX destructor keeps cPriv live on any refusal;
     * a nested retirement is a fault of that owner, never a silent retry. */
    if(CX_current){viaNativeVideoFail(VIAPTR(d->transport.scrn),"openchrome_xvmc_client_reentered");return -16;}
    CX_current=d;d->retiring=true;d->failed_call=false;
    d->call_start=xddx_current->sv->now_us(xddx_current->sv->ctx);CX_wait_begin();
    /* A poisoned endpoint stays unusable for operations. Retirement alone
     * may retry after the enclosing original DIX guard and actual owner
     * prove quiescence. Clearing a generic fault does not supply this proof. */
    d->retirement_proven=d->transport.ready(d->transport.ctx) && viaNativeBoIdle(d->transport.scrn);
    int e=CX_PREFIX(XvMCDestroyContext)(d,&d->context);
    CX_current=NULL;
    /* Retirement authority is scoped to this call. A retained endpoint
     * never becomes ready again for ordinary operations. */
    d->retiring=false;d->retirement_proven=false;
    if(e || d->bos || d->maps || d->fd_refs || d->connection_refs || d->dri_context || d->dri_release){viaNativeVideoFail(VIAPTR(d->transport.scrn),"openchrome_xvmc_client_retained");return -13;}
    xfree(d);return 0;
}
struct chrome_xvmc_connection **CX_LINK(struct chrome_xvmc_connection *d)
{ return d ? &d->orphan_next : NULL; }
int CX_DRAWABLE(struct chrome_xvmc_connection *d,PixmapPtr pixmap,RegionPtr clip,
    bool (*ready)(void *),void *ctx,Bool *touched)
{
    if(!d || !pixmap || !clip || !ready || !touched || CX_current || !d->context.privData)return -13;
    CX_current=d;d->call_start=xddx_current->sv->now_us(xddx_current->sv->ctx);CX_wait_begin();
    d->clip=clip;d->draw_ready=ready;d->draw_ctx=ctx;
    if(!++d->draw_area.drawableTable[0].stamp)++d->draw_area.drawableTable[0].stamp;
    ViaXvMCContext *private=d->context.privData;drawableInfo *info=NULL;
    int e=CX_PREFIX(getDRIDrawableInfoLocked)(private->drawHash,d,d->transport.scrn->scrnIndex,
        (CX_Drawable)pixmap,0,private->fd,private->drmcontext,&d->draw_area,TRUE,&info,sizeof(*info));
    if(!e && CX_draw_ready(d))*touched=info->touched;else e=1;
    d->clip=NULL;d->draw_ready=NULL;d->draw_ctx=NULL;CX_current=NULL;
    return e?-13:0;
}
struct cx_child {
    CX_Display *connection;
    bool subpicture;
    union { XvMCSurface surface; XvMCSubpicture sub; } public;
};
int CX_CHILD(struct chrome_xvmc_connection *d,XID id,bool sub,unsigned width,unsigned height,int format,void **out)
{
    if(!d || !out || CX_current || !d->context.privData)return -13;
    struct cx_child *c=xcalloc(1,sizeof(*c));if(!c)return -12;
    c->connection=d;c->subpicture=sub;
    CX_current=d;d->call_start=xddx_current->sv->now_us(xddx_current->sv->ctx);CX_wait_begin();
    int e;
    if(sub){c->public.sub.subpicture_id=id;e=CX_PREFIX(XvMCCreateSubpicture)(d,&d->context,&c->public.sub,width,height,format);}
    else {c->public.surface.surface_id=id;e=CX_PREFIX(XvMCCreateSurface)(d,&d->context,&c->public.surface);}
    CX_current=NULL;if(e){xfree(c);return e==BadAlloc?-12:-13;}*out=c;return 0;
}
int CX_CHILD_DESTROY(void *opaque)
{
    struct cx_child *c=opaque;if(!c)return 0;CX_Display *d=c->connection;
    if(CX_current)return -16;CX_current=d;
    d->call_start=xddx_current->sv->now_us(xddx_current->sv->ctx);CX_wait_begin();
    d->retiring_child=c->subpicture?c->public.sub.subpicture_id:c->public.surface.surface_id;
    int e=c->subpicture?CX_PREFIX(XvMCDestroySubpicture)(d,&c->public.sub):CX_PREFIX(XvMCDestroySurface)(d,&c->public.surface);
    d->retiring_child=0;CX_current=NULL;
    if(e)return -13;xfree(c);return 0;
}
