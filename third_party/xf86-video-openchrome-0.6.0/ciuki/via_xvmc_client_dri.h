/* Xlib byte transport for the whole pinned xf86dri.c. Requests are private
 * stack-independent copies; replies borrow only the existing DRI owner and
 * current locked drawable snapshot. No socket/master/map is created. */
#include "gen/xvmc_client_dri_protocol.h"
#define True TRUE
#define False FALSE
typedef struct { int major_opcode,first_event,first_error; } XExtCodes;
typedef struct { XExtCodes *codes; } XExtDisplayInfo;
typedef struct { uint32_t words[8]; } xReply;
static XExtDisplayInfo *find_display(CX_Display *d)
{
    static XExtCodes codes;
    static XExtDisplayInfo info={&codes};
    ExtensionEntry *e=CheckExtension(XvMCName);
    if(d!=CX_current || !CX_ready() || !e)return NULL;
    codes=(XExtCodes){e->base,e->eventBase,e->errorBase};return &info;
}
#define XextHasExtension(info) ((info)!=NULL)
#define uniDRICheckExtension(dpy,info,value) do{if(!XextHasExtension(info) || !CX_ready())return value;}while(0)
static CX_Drawable CX_root(CX_Display *d)
{ ScreenPtr s=d->transport.scrn->pScreen;return s->GetScreenPixmap?(CX_Drawable)s->GetScreenPixmap(s):0; }
static unsigned CX_draw_token(CX_Display *d,CX_Drawable draw)
{ return CX_ready() && draw && draw==CX_root(d)?1:0; }
static void *CX_wire_request(CX_Display *d,unsigned bytes)
{
    if(!CX_ready() || d->wire_pending || bytes>sizeof(d->wire)){CX_fail();return NULL;}
    memset(d->wire,0,sizeof(d->wire));((CARD16 *)d->wire)[1]=bytes/4;d->wire_pending=true;return d->wire;
}
#define GetReq(name,req) do{req=CX_wire_request(dpy,sizeof(x##name##Req));if(!req)return False;}while(0)
#define XAllocID(dpy) ((dpy)->context.context_id)
#define Xcalloc xddx_calloc
#define xFalse 0
#define LockDisplay(dpy) XLockDisplay(dpy)
static bool CX_wire_payload(CX_Display *d,const void *data,size_t bytes)
{
    xfree(d->wire_data);d->wire_data=NULL;d->wire_bytes=d->wire_pos=0;
    if(!bytes)return true;
    if(!data || !(d->wire_data=xalloc(bytes)))return false;
    memcpy(d->wire_data,data,bytes);d->wire_bytes=bytes;return true;
}
static Bool CX_wire_reply(CX_Display *d,void *reply,int extra,int discard)
{
    (void)extra;(void)discard;
    if(!CX_ready() || !d->wire_pending)return FALSE;
    d->wire_pending=false;unsigned op=((CARD8 *)d->wire)[1];
    unsigned screen=d->wire[1];VIAPtr via=VIAPTR(d->transport.scrn);
    if(op!=X_XF86DRIQueryVersion && screen!=(unsigned)d->transport.scrn->scrnIndex)return FALSE;
    memset(reply,0,32);xfree(d->wire_data);d->wire_data=NULL;d->wire_bytes=d->wire_pos=0;
    switch(op){
    case X_XF86DRIQueryVersion:{xXF86DRIQueryVersionReply *r=reply;
        r->majorVersion=XF86DRI_MAJOR_VERSION;r->minorVersion=XF86DRI_MINOR_VERSION;r->patchVersion=XF86DRI_PATCH_VERSION;return TRUE;}
    case X_XF86DRIQueryDirectRenderingCapable:{xXF86DRIQueryDirectRenderingCapableReply *r=reply;int value=0;
        Bool ok=uniDRIQueryDirectRenderingCapable(d,screen,&value);r->isCapable=value;return ok;}
    case X_XF86DRIOpenConnection:{xXF86DRIOpenConnectionReply *r=reply;char *bus=NULL;drm_handle_t area=0;
        if(!uniDRIOpenConnection(d,screen,&area,&bus))return FALSE;
        r->hSAREALow=(uint32_t)area;r->hSAREAHigh=(uint64_t)area>>32;r->busIdStringLength=strlen(bus);
        r->length=(r->busIdStringLength+3)/4;
        bool ok=CX_wire_payload(d,bus,r->busIdStringLength);xfree(bus);
        if(!ok)uniDRICloseConnection(d,screen);return ok;}
    case X_XF86DRIAuthConnection:{xXF86DRIAuthConnectionReply *r=reply;xXF86DRIAuthConnectionReq *q=(void *)d->wire;
        r->authenticated=uniDRIAuthConnection(d,screen,q->magic);return r->authenticated;}
    case X_XF86DRIGetClientDriverName:{xXF86DRIGetClientDriverNameReply *r=reply;DRIInfoPtr p=via->pDRIInfo;
        if(!p || !p->clientDriverName)return FALSE;
        r->ddxDriverMajorVersion=p->ddxDriverMajorVersion;r->ddxDriverMinorVersion=p->ddxDriverMinorVersion;r->ddxDriverPatchVersion=p->ddxDriverPatchVersion;
        r->clientDriverNameLength=strlen(p->clientDriverName);r->length=(r->clientDriverNameLength+3)/4;
        return CX_wire_payload(d,p->clientDriverName,r->clientDriverNameLength);}
    case X_XF86DRICreateContext:{xXF86DRICreateContextReq *q=(void *)d->wire;xXF86DRICreateContextReply *r=reply;
        XID id=0;drm_context_t context=0;
        if(q->context!=d->context.context_id || q->visual!=xddx_current->current->visual.vid ||
            !uniDRICreateContext(d,screen,&xddx_current->current->visual,&id,&context))return FALSE;
        r->hHWContext=context;return TRUE;}
    case X_XF86DRICreateDrawable:{xXF86DRICreateDrawableReq *q=(void *)d->wire;xXF86DRICreateDrawableReply *r=reply;drm_drawable_t id=0;
        if(q->drawable!=1 || !uniDRICreateDrawable(d,screen,CX_root(d),&id))return FALSE;r->hHWDrawable=id;return TRUE;}
    case X_XF86DRIGetDrawableInfo:{xXF86DRIGetDrawableInfoReq *q=(void *)d->wire;xXF86DRIGetDrawableInfoReply *r=reply;
        int x,y,w,h,bx,by,nf=0,nb=0;unsigned index,stamp;drm_clip_rect_t *front=NULL,*back=NULL;
        if(q->drawable!=1 || !uniDRIGetDrawableInfo(d,screen,CX_root(d),&index,&stamp,&x,&y,&w,&h,&nf,&front,&bx,&by,&nb,&back))return FALSE;
        memset(r,0,sizeof(*r));r->drawableTableIndex=index;r->drawableTableStamp=stamp;
        r->drawableX=x;r->drawableY=y;r->drawableWidth=w;r->drawableHeight=h;r->backX=bx;r->backY=by;
        r->numClipRects=nf;r->numBackClipRects=nb;r->length=1+(nf+nb)*sizeof(*front)/4;
        bool ok=nb==0 && CX_wire_payload(d,front,nf*sizeof(*front));xfree(front);xfree(back);return ok;}
    case X_XF86DRIGetDeviceInfo:{xXF86DRIGetDeviceInfoReply *r=reply;drm_handle_t fb;int origin,size,stride,private_size;void *private;
        if(!DRIGetDeviceInfo(d->transport.scrn->pScreen,&fb,&origin,&size,&stride,&private_size,&private) || private_size<0)return FALSE;
        r->hFrameBufferLow=(uint32_t)fb;r->hFrameBufferHigh=(uint64_t)fb>>32;r->framebufferOrigin=origin;
        r->framebufferSize=size;r->framebufferStride=stride;r->devPrivateSize=private_size;r->length=(private_size+3)/4;
        return CX_wire_payload(d,private,private_size);}
    default:return FALSE;
    }
}
static void CX_wire_cancel_open(CX_Display *d)
{ if(d->connection_refs)uniDRICloseConnection(d,d->transport.scrn->scrnIndex); }
#define _XReply CX_wire_reply
static void CX_wire_read(CX_Display *d,void *out,size_t bytes)
{
    if(!out || bytes>d->wire_bytes-d->wire_pos){CX_fail();return;}
    memcpy(out,d->wire_data+d->wire_pos,bytes);d->wire_pos+=bytes;
}
#define _XRead CX_wire_read
#define _XReadPad CX_wire_read
static void CX_wire_eat(CX_Display *d,size_t bytes)
{ if(bytes>d->wire_bytes-d->wire_pos)d->wire_pos=d->wire_bytes;else d->wire_pos+=bytes; }
#define _XEatData CX_wire_eat
static void CX_wire_unlock(CX_Display *d)
{
    if(d->wire_pending){
        unsigned op=((CARD8 *)d->wire)[1],screen=d->wire[1];Bool ok=FALSE;
        if(op==X_XF86DRICloseConnection)ok=uniDRICloseConnection(d,screen);
        else if(op==X_XF86DRIDestroyContext){xXF86DRIDestroyContextReq *q=(void *)d->wire;ok=uniDRIDestroyContext(d,screen,q->context);}
        else if(op==X_XF86DRIDestroyDrawable){xXF86DRIDestroyDrawableReq *q=(void *)d->wire;ok=q->drawable==1 && uniDRIDestroyDrawable(d,screen,CX_root(d));}
        d->wire_pending=false;if(!ok)CX_fail();
    }
    XUnlockDisplay(d);
}
#define UnlockDisplay CX_wire_unlock
#define SyncHandle() do{xfree(dpy->wire_data);dpy->wire_data=NULL;dpy->wire_bytes=dpy->wire_pos=0;if(!CX_ready())return False;}while(0)
/* The original source includes its own complete typed protocol wrappers. */
#include "gen/xvmc_client_dri.c.inc"
