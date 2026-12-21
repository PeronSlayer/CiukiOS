/* Native storage/ownership binding for the complete original presentation
 * and attribute functions. No application pointer or hardware map escapes.
 * SPDX-License-Identifier: MIT */
#include "xddx_xv.h"
#include "xddx_objects.h"
#include "via_xvmc_drawable.h"
typedef PixmapPtr NXC_Drawable;
typedef XF86AttributeRec NXC_XvAttribute;
typedef unsigned NXC_XvPortID;
typedef struct { void *privData; } NXC_XvMCContext;
static NXC_XvAttribute *NXC_XvQueryPortAttributes(NXC_Display *display, unsigned port, int *count)
{
    *count = 0;
    XF86VideoAdaptorPtr source = display->attribute_source;
    if (!source || port != display->port || !viaFrameReady(display->context->xl) ||
        source->nAttributes < 0 || (source->nAttributes && !source->pAttributes) ||
        (size_t)source->nAttributes > (size_t)-1 / sizeof(NXC_XvAttribute)) {
        display->error = -13;
        return NULL;
    }
    if (!source->nAttributes) return NULL;
    NXC_XvAttribute *copy = xalloc((size_t)source->nAttributes * sizeof(*copy));
    if (!copy) { display->error = -12; return NULL; }
    memcpy(copy, source->pAttributes, (size_t)source->nAttributes * sizeof(*copy));
    *count = source->nAttributes;
    return copy;
}
static Atom NXC_XInternAtom(NXC_Display *display, const char *name, Bool only_if_exists)
{
    if (!name || !viaFrameReady(display->context->xl)) { display->error = -13; return 0; }
    return MakeAtom(name, strlen(name), !only_if_exists);
}
static char *viaPresentString(NXC_Display *display, const char *name)
{
    char *copy = xstrdup(name);
    if (!copy) display->error = -12;
    return copy;
}
static Bool viaPresentDrawable(NXC_Display *display, PixmapPtr draw)
{
    return draw && draw == display->destination && xddx_pixmap_tracked(draw) &&
        draw->drawable.pScreen == display->context->xl->scrn->pScreen &&
        draw->drawable.pScreen->GetScreenPixmap &&
        draw->drawable.pScreen->GetScreenPixmap(draw->drawable.pScreen) == draw &&
        viaFrameReady(display->context->xl);
}
static NXC_PresentImage *NXC_XvCreateImage(NXC_Display *display, unsigned port, int format,
                                         char *data, unsigned width, unsigned height)
{
    if (port != display->port || format != FOURCC_XVMC || !width || !height ||
        !viaPresentDrawable(display, display->destination)) return NULL;
    display->image = (NXC_PresentImage){width, height, data};
    return &display->image;
}
static RegionPtr NXC_XCreateGC(NXC_Display *display, PixmapPtr draw, unsigned mask, void *values)
{
    (void)values;
    return !mask && viaPresentDrawable(display, draw) ? display->clip : NULL;
}
static int NXC_XvPutImage(NXC_Display *display, unsigned port, PixmapPtr draw, RegionPtr gc,
                         NXC_PresentImage *image, int sx, int sy, int sw, int sh,
                         int dx, int dy, int dw, int dh)
{
    if (!viaPresentDrawable(display, draw) || gc != display->clip || !image || !image->data ||
        port != display->port) return BadAccess;
    struct xddx_xv_image request = {.adaptor=display->adaptor, .port=port, .format=FOURCC_XVMC,
        .data=image->data, .bytes=sizeof(ViaXvMCCommandBuffer), .width=image->width, .height=image->height,
        .src_x=sx, .src_y=sy, .src_w=sw, .src_h=sh, .dst_x=dx, .dst_y=dy, .dst_w=dw, .dst_h=dh};
    int status = BadImplementation;
    int error = xddx_xv_put_image_status(draw, &request, gc, &status);
    /* The original interceptor uses 1 for an attribute update belonging to
     * a context that no longer displays. The whole client keeps its changed
     * attributes for its next display. This is a real protocol reply, never
     * completion of missing work or recovery from a transport fault. */
    const ViaXvMCCommandBuffer *command = (const void *)image->data;
    if (error == -95 && status == 1 && display->defer_attributes &&
        command->command == VIA_XVMC_COMMAND_ATTRIBUTES &&
        viaFrameReady(display->context->xl)) return 1;
    if (error || !viaFrameReady(display->context->xl)) {
        display->error = viaFrameFail(display->context->xl, error ? error : -13);
        return BadAccess;
    }
    return Success;
}
static bool viaDrawableReady(void *ctx)
{ return viaFrameReady(ctx); }
static int NXC_drawable(NXC_Display *display, PixmapPtr draw, NXC_drawableInfo **out)
{
    if (!viaPresentDrawable(display, draw)) return BadAccess;
    if (++display->drawable_visits > 50000) {
        display->error = viaFrameFail(display->context->xl, -16);
        return BadAccess;
    }
    NXC_ViaXvMCContext *c=display->context;
    int error=c->connection ? (c->client_pro ? chrome_xvmc_pro_drawable : chrome_xvmc_normal_drawable)
        (c->connection,draw,display->clip,viaDrawableReady,c->xl,&display->drawable.touched) :
        chrome_xvmc_drawable(c->drawables,draw,display->clip,viaDrawableReady,c->xl,&display->drawable.touched);
    if (error) { display->error=error; return BadAccess; }
    *out = &display->drawable;
    return Success;
}
static void NXC_viaVideoSetSWFLipLocked(struct via_native_xvmc_frame *frame, unsigned y,
                                       unsigned u, unsigned v, unsigned pitch, unsigned uv_pitch)
{
    if (!viaFrameReady(frame)) return;
    int error = uv_pitch != pitch / 2 ? -22 : chrome_xvmc_packets_video_address(frame->packets, y, u, v, pitch);
    if (error) viaFrameFail(frame, error);
}
static void NXC_viaVideoSWFlipLocked(struct via_native_xvmc_frame *frame, unsigned flags, int progressive)
{
    if (!viaFrameReady(frame)) return;
    int error = chrome_xvmc_packets_video_flip(frame->packets, flags, progressive != 0);
    if (error) viaFrameFail(frame, error);
}
static void NXC_viaVideoSubPictureOffLocked(struct via_native_xvmc_frame *frame)
{
    if (!viaFrameReady(frame)) return;
    int error = chrome_xvmc_packets_subpicture_off(frame->packets);
    if (error) viaFrameFail(frame, error);
}
#define NXC_getDRIDrawableInfoLocked(hash, display, screen, draw, index, fd, context, area, back, info, bytes) NXC_drawable(display, draw, info)
#define NXC_XLockDisplay(display) ((void)viaFrameReady((display)->context->xl))
#define NXC_XUnlockDisplay(display) ((void)viaFrameReady((display)->context->xl))
#define NXC_XSync(display, discard) ((void)viaFrameReady((display)->context->xl))
#define NXC_SAREAPTR(context) ((context)->sarea)
#define NXC_hwlLock NXF_hwlLock
#define NXC_hwlUnlock NXF_hwlUnlock
#define NXC_flushXvMCLowLevel NXF_flushXvMCLowLevel
#define NXC_flushPCIXvMCLowLevel NXF_flushPCIXvMCLowLevel
#define NXC_error_base (CheckExtension(XvMCName)->errorBase)
#define NXC_ppthread_mutex_lock(arg) do { if (!viaFrameReady(pViaXvMC->xl)) return BadAccess; } while (0)
#define NXC_ppthread_mutex_unlock(arg) do { if (!viaFrameReady(pViaXvMC->xl)) display->error = -13; } while (0)
/* QueryAttributes has a pointer return, unlike the other whole functions. */
#define NXC_query_lock(arg) do { if (!viaFrameReady(pViaXvMC->xl)) return NULL; } while (0)
#define NXC_query_unlock(arg) do { if (!viaFrameReady(pViaXvMC->xl)) { free(ret); return NULL; } } while (0)
#define NXC_strdup(name) viaPresentString(display, name)
#define NXC_XFree free
#include "gen/via_xvmc_present_client.h"
#undef NXC_XFree
#undef NXC_strdup
#undef NXC_query_unlock
#undef NXC_query_lock
#undef NXC_ppthread_mutex_unlock
#undef NXC_ppthread_mutex_lock
#undef NXC_error_base
#undef NXC_flushPCIXvMCLowLevel
#undef NXC_flushXvMCLowLevel
#undef NXC_hwlUnlock
#undef NXC_hwlLock
#undef NXC_SAREAPTR
#undef NXC_XSync
#undef NXC_XUnlockDisplay
#undef NXC_XLockDisplay
#undef NXC_getDRIDrawableInfoLocked
#undef NXC_setRegion
#undef NXC_regionEqual

static ViaXvMCContextPriv *viaPresentContext(ScrnInfoPtr scrn, XvMCContextPtr parent,
                                            NXC_ViaXvMCContext *context, NXC_Display *display)
{
    VIAPtr via = VIAPTR(scrn);
    ViaXvMCContextPriv *private = NULL;
    for (unsigned i = 0; i < VIA_XVMC_MAX_CONTEXTS; i++) {
        if (via->xvmc.contexts[i] != parent->context_id) continue;
        if (private || !via->xvmc.cPrivs[i]) return NULL;
        private = via->xvmc.cPrivs[i]; context->ctxNo = i;
    }
    if (!private || private->native_attributes.numAttr > VIA_NUM_XVMC_ATTRIBUTES) return NULL;
    struct xddx_screen *screen = &xddx_current->screens[scrn->scrnIndex];
    XvPortRecPrivatePtr original_port = parent->port_priv;
    bool found = false;
    for (int a = 0; a < screen->adaptor_count; a++) {
        XF86VideoAdaptorPtr v = screen->adaptors[a];
        if (!v || v->nPorts < 0 || !v->pPortPrivates) continue;
        for (int p = 0; p < v->nPorts; p++) {
            if (v->pPortPrivates[p].ptr != original_port->DevPriv.ptr) continue;
            if (found || v->nAttributes < 0 || (v->nAttributes && !v->pAttributes)) return NULL;
            found = true; display->adaptor = a; display->port = p;
            display->attribute_source = v;
        }
    }
    if (!found) return NULL;
    context->attrib = private->native_attributes;
    context->drawables = &private->native_drawables;
    context->connection = private->native_connection;
    context->client_pro = private->native_client_pro;
    context->attribChanged = private->native_attributes_changed;
    context->haveXv = private->native_have_xv;
    context->port = display->port;
    context->lastSrfDisplaying = private->native_last_displayed;
    memcpy(&context->sRegion, private->native_source, sizeof(context->sRegion));
    memcpy(&context->dRegion, private->native_destination, sizeof(context->dRegion));
    NXC_setupAttribDesc(display, display->port, &context->attrib, context->attribDesc);
    if (display->error || !viaFrameReady(context->xl)) {
        NXC_releaseAttribDesc(context->attrib.numAttr, context->attribDesc);
        return NULL;
    }
    return private;
}
/* Only inline CPU metadata survives staging. The private pointer is borrowed
 * inside one guarded update through its final postcheck/commit, never stored
 * in a resource or used after that transaction. */
struct via_present_state {
    ViaXvMCContextPriv *private;
    ViaXvMCAttrHolder attributes;
    Bool attributes_changed, have_xv;
    unsigned last_displayed;
    NXC_XvMCRegion source, destination;
};
static void viaPresentStage(struct via_present_state *state, ViaXvMCContextPriv *private,
                            const NXC_ViaXvMCContext *context)
{
    *state = (struct via_present_state){private, context->attrib, context->attribChanged,
        context->haveXv, context->lastSrfDisplaying, context->sRegion, context->dRegion};
}
static void viaPresentCommit(const struct via_present_state *state)
{
    ViaXvMCContextPriv *private = state->private;
    private->native_attributes = state->attributes;
    private->native_attributes_changed = state->attributes_changed;
    private->native_have_xv = state->have_xv;
    private->native_last_displayed = state->last_displayed;
    memcpy(private->native_source, &state->source, sizeof(state->source));
    memcpy(private->native_destination, &state->destination, sizeof(state->destination));
}
struct via_present_operation {
    ScrnInfoPtr scrn;
    XID subpicture;
    PixmapPtr destination;
    RegionPtr clip;
    const struct via_native_xvmc_present *region;
    struct via_present_state staged;
};
static int viaPresentVisit(ScreenPtr screen, void *const *children, unsigned count, void *opaque)
{
    struct via_present_operation *operation = opaque;
    ScrnInfoPtr scrn = operation->scrn;
    VIAPtr via = VIAPTR(scrn);
    XvMCSurfacePtr child = children[0];
    XvMCContextPtr parent = child->context;
    unsigned index = 0;
    ViaXvMCSurfacePriv *record = viaSubpictureRecord(via, child->surface_id, &index);
    if (!record || record->native_subpicture != operation->subpicture || (parent->width & 1) ||
        (parent->height & 1)) return -22;
    struct buffer_object *bo;
    size_t extent;
    int error = viaNativeXvMCBacking(scrn, screen, child, false, &bo, &extent);
    if (error) return error;
    NXC_ViaXvMCSurface surface = {.srfNo=index, .width=parent->width, .height=parent->height,
        .yStride=stride(parent->width), .offsets={bo->offset, 0}, .progressiveSequence=record->native_progressive};
    NXC_ViaXvMCSubPicture sub = {0};
    if (operation->subpicture) {
        if (count != 2) return -22;
        error = viaNativeXvMCBacking(scrn, screen, children[1], true, &bo, &extent);
        if (error) return error;
        ViaXvMCSurfacePriv *subrecord = viaSubpictureRecord(via, operation->subpicture, &index);
        if (!subrecord) return -13;
        sub = (NXC_ViaXvMCSubPicture){.srfNo=index, .offset=bo->offset, .stride=stride(parent->width),
            .ia44=((XvMCSubpicturePtr)children[1])->xvimage_id == FOURCC_IA44};
        memcpy(sub.palette, subrecord->native_palette, sizeof(sub.palette));
        surface.privSubPic = &sub;
    }
    const struct via_native_xvmc_present *r = operation->region;
    if (r && (r->src_x > (int)parent->width - r->src_width ||
              r->src_y > (int)parent->height - r->src_height)) return -22;
    bool hide = !r || !REGION_NOTEMPTY(screen, operation->clip);
    struct via_native_xvmc_frame frame = {0};
    NXC_ViaXvMCContext context;
    error = viaSubpictureContext(scrn, parent, &frame, &context, true);
    if (error) return error;
    NXC_Display display = {.destination=operation->destination, .clip=operation->clip, .context=&context};
    ViaXvMCContextPriv *private = viaPresentContext(scrn, parent, &context, &display);
    if (!private) { chrome_xvmc_packets_destroy(frame.packets); return display.error ? display.error : -13; }
    /* Hide needs no persistent drawable. Borrow the current root and a
     * one-box clip for the original one-pixel control command only. */
    RegionRec hide_clip;
    if (hide) {
        display.destination = screen->GetScreenPixmap(screen);
        BoxRec box = {0, 0, 1, 1}; REGION_INIT(screen, &hide_clip, &box, 1); display.clip = &hide_clip;
    }
    display.image = (NXC_PresentImage){parent->width, parent->height, NULL};
    context.xvImage = &display.image; context.gc = display.clip; context.draw = display.destination;
    surface.privContext = &context; sub.privContext = &context;
    NXC_XvMCSurface public = {&surface};
    int status = !hide ? NXC_XvMCPutSurface(&display, &public, display.destination,
        r->src_x, r->src_y, r->src_width, r->src_height,
        r->dst_x, r->dst_y, r->dst_width, r->dst_height, r->flags) : NXC_XvMCHideSurface(&display, &public);
    error = viaSubpictureFinish(&frame, status);
    if (hide) REGION_UNINIT(screen, &hide_clip);
    if (!error && !display.error) viaPresentStage(&operation->staged, private, &context);
    NXC_releaseAttribDesc(context.attrib.numAttr, context.attribDesc);
    return display.error ? -13 : error;
}
static void viaPresentPublish(void *const *children, unsigned count, void *opaque)
{
    (void)children; (void)count;
    const struct via_present_operation *operation = opaque;
    viaPresentCommit(&operation->staged);
}
int viaNativeXvMCPresent(ScrnInfoPtr scrn, ClientPtr client, XID surface, XID subpicture,
                        PixmapPtr destination, RegionPtr clip, const struct via_native_xvmc_present *r)
{
    if (!scrn || !destination || !clip || REGION_NAR(clip) || !r || r->src_x < 0 || r->src_y < 0 ||
        !r->src_width || !r->src_height || !r->dst_width || !r->dst_height ||
        r->src_width > 32767 || r->src_height > 32767 || r->dst_width > 32767 || r->dst_height > 32767 ||
        (int)r->dst_x + r->dst_width > 32767 || (int)r->dst_y + r->dst_height > 32767 ||
        (r->flags != XVMC_TOP_FIELD && r->flags != XVMC_BOTTOM_FIELD && r->flags != XVMC_FRAME_PICTURE) ||
        !xddx_pixmap_tracked(destination) || destination->drawable.pScreen != scrn->pScreen ||
        !scrn->pScreen->GetScreenPixmap || scrn->pScreen->GetScreenPixmap(scrn->pScreen) != destination) return -22;
    BoxPtr bounds = REGION_EXTENTS(scrn->pScreen, clip);
    if (bounds->x1 < 0 || bounds->y1 < 0 || bounds->x2 > (int)destination->drawable.width ||
        bounds->y2 > (int)destination->drawable.height) return -22;
    XID ids[2] = {surface, subpicture}; const bool types[2] = {false, true};
    struct via_present_operation operation = {.scrn=scrn, .subpicture=subpicture,
        .destination=destination, .clip=clip, .region=r};
    return xddx_xvmc_update_children(scrn->pScreen, client, ids, types, subpicture ? 2 : 1,
                                    viaPresentVisit, viaPresentPublish, &operation);
}
int viaNativeXvMCHide(ScrnInfoPtr scrn, ClientPtr client, XID surface, XID subpicture)
{
    if (!scrn || !scrn->pScreen->GetScreenPixmap) return -22;
    XID ids[2] = {surface, subpicture}; const bool types[2] = {false, true};
    struct via_present_operation operation = {.scrn=scrn, .subpicture=subpicture};
    return xddx_xvmc_update_children(scrn->pScreen, client, ids, types, subpicture ? 2 : 1,
                                    viaPresentVisit, viaPresentPublish, &operation);
}

struct via_attribute_operation {
    ScrnInfoPtr scrn;
    struct via_native_xvmc_attribute *descriptors;
    unsigned capacity, count;
    Atom atom;
    int value;
    bool set;
    struct via_present_state staged;
};
static int viaAttributeVisit(ScreenPtr screen, void *value, void *opaque)
{
    struct via_attribute_operation *operation = opaque;
    struct via_native_xvmc_frame frame = {0};
    NXC_ViaXvMCContext context;
    int error = viaSubpictureContext(operation->scrn, value, &frame, &context, false);
    if (error) return error;
    NXC_Display display = {.context=&context};
    ViaXvMCContextPriv *private = viaPresentContext(operation->scrn, value, &context, &display);
    if (!private) return display.error ? display.error : -13;
    NXC_XvMCContext public = {&context};
    if (operation->descriptors) {
        int count = 0;
        NXC_XvAttribute *attributes = NXC_XvMCQueryAttributes(&display, &public, &count);
        if (!attributes) { error = -12; goto finish; }
        if (count < 0 || (unsigned)count > operation->capacity) { free(attributes); error = -22; goto finish; }
        struct via_native_xvmc_attribute staged[VIA_NUM_XVMC_ATTRIBUTES] = {{0}};
        for (int i = 0; i < count; i++) {
            if (attributes[i].name && strlen(attributes[i].name) >= sizeof(staged[i].name)) {
                free(attributes); error = -22; goto finish;
            }
            staged[i].atom = context.attrib.attributes[i].attribute;
            staged[i].flags = attributes[i].flags;
            staged[i].minimum = attributes[i].min_value; staged[i].maximum = attributes[i].max_value;
            if (attributes[i].name) strcpy(staged[i].name, attributes[i].name);
        }
        free(attributes);
        memcpy(operation->descriptors, staged, (size_t)count * sizeof(*staged));
        operation->count = count;
        error = 0;
        goto finish;
    }
    /* Attribute changes while displayed use the actual original XVideo
     * control command on the current borrowed screen, never a saved pointer. */
    RegionRec clip; BoxRec box = {0, 0, 1, 1}; REGION_INIT(screen, &clip, &box, 1);
    display.destination = screen->GetScreenPixmap(screen); display.clip = &clip;
    XvMCContextPtr parent = value;
    display.image = (NXC_PresentImage){parent->width, parent->height, NULL};
    XvPortRecPrivatePtr port = parent->port_priv;
    viaPortPrivPtr video = port->DevPriv.ptr;
    ViaXvMCXVPriv *overlay = video->xvmc_priv;
    display.defer_attributes = overlay->ctxDisplaying != (context.ctxNo | VIA_XVMC_VALID);
    context.xvImage = &display.image; context.draw = display.destination; context.gc = &clip;
    int status = operation->set ? NXC_XvMCSetAttribute(&display, &public, operation->atom, operation->value) :
        NXC_XvMCGetAttribute(&display, &public, operation->atom, &operation->value);
    REGION_UNINIT(screen, &clip);
    error = display.error ? display.error : status ? -22 :
        viaFrameReady(&frame) ? 0 : frame.error ? frame.error : -13;
    if (!error && operation->set) viaPresentStage(&operation->staged, private, &context);
finish:
    NXC_releaseAttribDesc(context.attrib.numAttr, context.attribDesc);
    return error;
}
static void viaAttributePublish(void *parent, void *opaque)
{
    (void)parent;
    const struct via_attribute_operation *operation = opaque;
    viaPresentCommit(&operation->staged);
}
int viaNativeXvMCAttributes(ScrnInfoPtr scrn, ClientPtr client, XID context,
                           struct via_native_xvmc_attribute *descriptors, unsigned capacity, unsigned *count)
{
    if (!scrn || !descriptors || !count || capacity < VIA_NUM_XVMC_ATTRIBUTES) return -22;
    struct via_native_xvmc_attribute staged[VIA_NUM_XVMC_ATTRIBUTES];
    struct via_attribute_operation operation = {.scrn=scrn, .descriptors=staged, .capacity=VIA_NUM_XVMC_ATTRIBUTES};
    int error = xddx_xvmc_access_context(scrn->pScreen, client, context, viaAttributeVisit, &operation);
    if (!error) {
        memcpy(descriptors, staged, operation.count * sizeof(*staged));
        *count = operation.count;
    }
    return error;
}
int viaNativeXvMCSetAttribute(ScrnInfoPtr scrn, ClientPtr client, XID context, Atom atom, int value)
{
    if (!scrn) return -22;
    struct via_attribute_operation operation = {.scrn=scrn, .atom=atom, .value=value, .set=true};
    return xddx_xvmc_update_context(scrn->pScreen, client, context, viaAttributeVisit,
                                    viaAttributePublish, &operation);
}
int viaNativeXvMCGetAttribute(ScrnInfoPtr scrn, ClientPtr client, XID context, Atom atom, int *value)
{
    if (!scrn || !value) return -22;
    struct via_attribute_operation operation = {.scrn=scrn, .atom=atom};
    int error = xddx_xvmc_access_context(scrn->pScreen, client, context, viaAttributeVisit, &operation);
    if (!error) *value = operation.value;
    return error;
}
