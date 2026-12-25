/* Xlib drawable/video edges on the actual native provider. No X socket or
 * pointer from an application enters these private server-side calls. */
static XF86AttributeRec *XvQueryPortAttributes(CX_Display *d,XvPortID port,int *count)
{
    *count=0;if(!CX_ready() || port!=d->context.port)return NULL;
    struct xddx_screen *screen=xddx_current->current;
    for(int a=0;a<screen->adaptor_count;a++)for(int p=0;p<screen->adaptors[a]->nPorts;p++){
        if(xddx_xvmc_port(d->transport.scrn->pScreen,a,p)!=port)continue;
        XF86VideoAdaptorPtr v=screen->adaptors[a];
        XF86AttributeRec *r=xcalloc(v->nAttributes,sizeof(*r));if(!r){d->allocation_failed=true;return NULL;}
        memcpy(r,v->pAttributes,v->nAttributes*sizeof(*r));*count=v->nAttributes;return r;
    }
    return NULL;
}
static Atom XInternAtom(CX_Display *d,const char *name,Bool exists)
{ return d==CX_current && CX_ready() && name ? MakeAtom(name,strlen(name),!exists) : 0; }
static CX_Image *XvCreateImage(CX_Display *d,XvPortID port,int format,char *data,unsigned w,unsigned h)
{
    if(!CX_ready() || port!=d->context.port || !w || !h)return NULL;
    CX_Image *i=xcalloc(1,sizeof(*i));if(i)*i=(CX_Image){.data=data,.width=w,.height=h,.id=format};return i;
}
static CX_GC XCreateGC(CX_Display *d,CX_Drawable draw,unsigned mask,void *values)
{
    (void)values;if(!CX_ready() || !draw || mask)return NULL;
    /* A private, owned Xlib GC token carries no authority. The held clip
     * provider is checked again by PutImage. */
    CX_Drawable *gc=xalloc(sizeof(*gc));if(gc)*gc=draw;return gc;
}
static int XvPutImage(CX_Display *d,XvPortID port,CX_Drawable draw,CX_GC gc,CX_Image *i,
    int sx,int sy,unsigned sw,unsigned sh,int dx,int dy,unsigned dw,unsigned dh)
{
    ScreenPtr screen=d->transport.scrn->pScreen;
    PixmapPtr root=screen->GetScreenPixmap?screen->GetScreenPixmap(screen):NULL;
    if(!CX_ready() || !gc || *(CX_Drawable *)gc!=draw || !i || !i->data ||
        !d->clip || draw!=(CX_Drawable)root)return BadAccess;
    struct xddx_screen *s=xddx_current->current;
    for(int a=0;a<s->adaptor_count;a++)for(int p=0;p<s->adaptors[a]->nPorts;p++){
        if(xddx_xvmc_port(screen,a,p)!=port)continue;
        struct xddx_xv_image q={.adaptor=a,.port=p,.format=i->id,.data=i->data,.bytes=sizeof(ViaXvMCCommandBuffer),
            .width=i->width,.height=i->height,.src_x=sx,.src_y=sy,.src_w=sw,.src_h=sh,
            .dst_x=dx,.dst_y=dy,.dst_w=dw,.dst_h=dh};
        int status=BadAccess;int e=xddx_xv_put_image_status(root,&q,d->clip,&status);
        return e?status:Success;
    }
    return BadAccess;
}
static Bool uniDRICreateDrawable(CX_Display *d,int screen,CX_Drawable draw,drm_drawable_t *out)
{
    if(!CX_ready() || screen!=d->transport.scrn->scrnIndex ||
        draw!=(CX_Drawable)d->transport.scrn->pScreen->GetScreenPixmap(d->transport.scrn->pScreen))return FALSE;
    *out=1;return TRUE;
}
static Bool uniDRIDestroyDrawable(CX_Display *d,int screen,CX_Drawable draw)
{ drm_drawable_t id;return uniDRICreateDrawable(d,screen,draw,&id); }
static Bool uniDRIGetDrawableInfo(CX_Display *d,int screen,CX_Drawable draw,
    unsigned *index,unsigned *stamp,int *x,int *y,int *w,int *h,int *nf,drm_clip_rect_t **front,
    int *bx,int *by,int *nb,drm_clip_rect_t **back)
{
    drm_drawable_t id;
    if(!uniDRICreateDrawable(d,screen,draw,&id) || !d->clip || REGION_NAR(d->clip))return FALSE;
    int n=REGION_NUM_RECTS(d->clip);if(n<0 || (size_t)n>SIZE_MAX/sizeof(**front))return FALSE;
    drm_clip_rect_t *copy=xcalloc(n?n:1,sizeof(*copy));if(!copy)return FALSE;
    BoxPtr boxes=REGION_RECTS(d->clip);for(int i=0;i<n;i++)copy[i]=(drm_clip_rect_t){boxes[i].x1,boxes[i].y1,boxes[i].x2,boxes[i].y2};
    PixmapPtr root=(PixmapPtr)draw;*x=root->drawable.x;*y=root->drawable.y;*w=root->drawable.width;*h=root->drawable.height;
    *bx=*x;*by=*y;*nf=n;*front=copy;*nb=0;*back=NULL;*index=0;
    *stamp=d->draw_area.drawableTable[0].stamp;return TRUE;
}
