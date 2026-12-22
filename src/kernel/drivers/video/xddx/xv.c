/* Native dispatch of registered DDX XVideo adaptors. The DDX chooses the
 * overlay/blit/textured path and programs its own channel.
 * SPDX-License-Identifier: MIT */
#include "xddx_xv.h"
#include "xddx_accel.h"
#include "xddx_objects.h"
static struct xddx_screen *state(ScreenPtr p)
{
    if (!xddx_current || !p || p->myNum < 0 || p->myNum >= (int)XDDX_MAX_SCREENS ||
        xddx_current->fault || xddx_current->state != XDDX_ACTIVE) return NULL;
    struct xddx_screen *s = &xddx_current->screens[p->myNum];
    return &s->screen == p ? s : NULL;
}
static XF86VideoAdaptorPtr adaptor(struct xddx_screen *s, unsigned a, unsigned port)
{
    if (!s || a >= (unsigned)s->adaptor_count || !s->adaptors) return NULL;
    XF86VideoAdaptorPtr p = s->adaptors[a];
    return p && port < (unsigned)p->nPorts && p->pPortPrivates ? p : NULL;
}
static int put_image(PixmapPtr dst, const struct xddx_xv_image *q, RegionPtr region, int *status)
{
    if (!dst || !q || !xddx_pixmap_tracked(dst) || !region || REGION_NAR(region)) return -22;
    struct xddx_screen *s = state(dst->drawable.pScreen);
    XF86VideoAdaptorPtr a = adaptor(s, q->adaptor, q->port);
    if (!a || !a->PutImage || !a->QueryImageAttributes || a->nImages < 0 ||
        a->nImages > 256 || (a->nImages && !a->pImages)) return -95;
    if (!q->data || q->width <= 0 || q->height <= 0 || q->width > 32767 || q->height > 32767 ||
        q->src_w <= 0 || q->src_h <= 0 || q->dst_w <= 0 || q->dst_h <= 0 ||
        q->src_x < 0 || q->src_y < 0 ||
        q->src_x > q->width - q->src_w || q->src_y > q->height - q->src_h ||
        q->dst_x < -32768 || q->dst_y < -32768 || q->dst_w > 32767 || q->dst_h > 32767 ||
        (int64_t)q->dst_x + q->dst_w > 32767 || (int64_t)q->dst_y + q->dst_h > 32767)
        return -22;
    /* PutImage has signed-short destinations. The original DDX clip helper
     * handles partially offscreen rectangles against the held screen clip;
     * only protocol arithmetic and clip ownership are platform preconditions. */
    BoxPtr bounds=REGION_EXTENTS(dst->drawable.pScreen,region);
    if(REGION_NOTEMPTY(dst->drawable.pScreen,region) && (bounds->x1<0 || bounds->y1<0 ||
        bounds->x2>dst->drawable.width || bounds->y2>dst->drawable.height))return -22;
    int format;
    for (format = 0; format < a->nImages && a->pImages[format].id != q->format; format++) {}
    if (format == a->nImages) return -95;
    unsigned short width = q->width, height = q->height;
    int pitch[4] = {0}, offset[4] = {0};
    int bytes = a->QueryImageAttributes(s->scrn, q->format, &width, &height, pitch, offset);
    if (bytes <= 0 || (size_t)bytes > q->bytes || width != q->width || height != q->height) return -22;
    RegionRec clip;
    REGION_NULL(dst->drawable.pScreen, &clip);
    if (!REGION_COPY(dst->drawable.pScreen, &clip, region)) { REGION_UNINIT(dst->drawable.pScreen, &clip); return -12; }
    int e = a->PutImage(s->scrn, q->src_x, q->src_y, q->dst_x, q->dst_y,
                         q->src_w, q->src_h, q->dst_w, q->dst_h, q->format, (unsigned char *)q->data,
                         width, height, TRUE, &clip, a->pPortPrivates[q->port].ptr, &dst->drawable);
    if (status) *status = e;
    REGION_UNINIT(dst->drawable.pScreen, &clip);
    if (xddx_current->fault) return -5;
    if (e != Success) return e == BadAlloc ? -12 : -95;
    return s->exa ? xddx_exa_sync_pixmap(dst) : xddx_sync(xddx_current);
}
int xddx_xv_put_image(PixmapPtr dst, const struct xddx_xv_image *q, RegionPtr region)
{ return put_image(dst, q, region, NULL); }
int xddx_xv_put_image_status(PixmapPtr dst, const struct xddx_xv_image *q, RegionPtr region, int *status)
{ return status ? put_image(dst, q, region, status) : -22; }
int xddx_xv_stop(ScreenPtr screen, unsigned a, unsigned port)
{
    struct xddx_screen *s = state(screen); XF86VideoAdaptorPtr p = adaptor(s, a, port);
    if (!p || !p->StopVideo) return -95;
    p->StopVideo(s->scrn, p->pPortPrivates[port].ptr, TRUE);
    return xddx_current->fault ? -5 : 0;
}
int xddx_xv_set_attribute(ScreenPtr screen, unsigned a, unsigned port, Atom atom, int32_t value)
{
    struct xddx_screen *s = state(screen); XF86VideoAdaptorPtr p = adaptor(s, a, port);
    if (!p || !p->SetPortAttribute) return -95;
    return p->SetPortAttribute(s->scrn, atom, value, p->pPortPrivates[port].ptr) == Success ? 0 : -22;
}
int xddx_xv_get_attribute(ScreenPtr screen, unsigned a, unsigned port, Atom atom, int32_t *value)
{
    struct xddx_screen *s = state(screen); XF86VideoAdaptorPtr p = adaptor(s, a, port);
    if (!value || !p || !p->GetPortAttribute) return -95;
    return p->GetPortAttribute(s->scrn, atom, value, p->pPortPrivates[port].ptr) == Success ? 0 : -22;
}
