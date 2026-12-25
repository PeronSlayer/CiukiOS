/* Native storage/identity adapter for whole upstream subpicture composition.
 * The existing typed DIX guard holds presenter/resource exclusion throughout.
 * SPDX-License-Identifier: MIT */
typedef struct { int x, y, w, h; } NXC_XvMCRegion;
typedef struct { Bool touched; } NXC_drawableInfo;
typedef struct { unsigned width, height; char *data; } NXC_PresentImage;
typedef struct NXC_ViaXvMCContext {
    VIAPtr via;
    unsigned char *fbAddress;
    struct via_native_xvmc_frame *xl;
    volatile ViaXvMCSAreaPriv *sarea;
    unsigned xvMCPort, chipId, rendSurf[3];
    int useAGP;
    CARD32 timeStamp;
    unsigned ctxNo, port, lastSrfDisplaying;
    int haveXv, attribChanged;
    ViaXvMCAttrHolder attrib;
    XF86AttributeRec attribDesc[VIA_NUM_XVMC_ATTRIBUTES];
    NXC_XvMCRegion sRegion, dRegion;
    PixmapPtr draw;
    RegionPtr gc;
    NXC_PresentImage *xvImage;
    struct chrome_xvmc_drawables **drawables;
    struct chrome_xvmc_connection *connection;
    Bool client_pro;
} NXC_ViaXvMCContext;
typedef struct {
    NXC_ViaXvMCContext *privContext;
    size_t offset;
    unsigned stride;
    int needsSync;
    CARD32 timeStamp;
    CARD32 palette[16];
    unsigned srfNo;
    int ia44;
} NXC_ViaXvMCSubPicture;
typedef struct {
    NXC_ViaXvMCContext *privContext;
    NXC_ViaXvMCSubPicture *privSubPic;
    unsigned srfNo, width, height, yStride, offsets[2];
    int needsSync, syncMode, progressiveSequence;
    CARD32 timeStamp;
} NXC_ViaXvMCSurface;
typedef struct { void *privData; } NXC_XvMCSurface;
typedef struct { void *privData; unsigned width, height; int xvimage_id; } NXC_XvMCSubpicture;
typedef struct {
    const void *data;
    const size_t *pitches, *offsets;
    unsigned width, height;
    int id;
} NXC_XvImage;
typedef struct {
    int error;
    PixmapPtr destination;
    RegionPtr clip;
    NXC_PresentImage image;
    NXC_ViaXvMCContext *context;
    unsigned adaptor, port;
    unsigned drawable_visits;
    NXC_drawableInfo drawable;
    XF86VideoAdaptorPtr attribute_source;
    bool defer_attributes;
} NXC_Display;
static unsigned NXC_syncXvMCLowLevel(struct via_native_xvmc_frame *frame, unsigned mode,
                                   unsigned sleep, CARD32 stamp)
{
    (void)mode; (void)sleep; (void)stamp;
    return frame->packets ? NXF_syncXvMCLowLevel(frame, mode, sleep, stamp) :
        (viaNativeXvMCIdle(VIAPTR(frame->scrn)) ? 0 : 1);
}
static void NXC_viaBlit(struct via_native_xvmc_frame *frame, unsigned bpp, unsigned source,
                        unsigned source_pitch, unsigned destination, unsigned destination_pitch,
                        unsigned width, unsigned height, int xdir, int ydir, unsigned mode, unsigned color)
{
    if (!viaFrameReady(frame)) return;
    /* The complete original ClearSubpicture supplies these fixed operands.
     * Only the trusted, BO-validated destination reaches this adapter. */
    if (bpp != 8 || xdir != 1 || ydir != 1 || (mode != 1 && mode != 2) ||
        (mode == 2 && (source || source_pitch != destination_pitch))) {
        viaFrameFail(frame, -22); return;
    }
    int error = mode == 2 ?
        chrome_xvmc_packets_fill(frame->packets, destination, destination_pitch, width, height, color) :
        chrome_xvmc_packets_copy(frame->packets, source, source_pitch, destination, destination_pitch, width, height);
    if (error) viaFrameFail(frame, error);
}
#define NXC_viaDMATimeStampLowLevel NXF_viaDMATimeStampLowLevel
#define NXC_flushXvMCLowLevel NXF_flushXvMCLowLevel
#define NXC_flushPCIXvMCLowLevel NXF_flushPCIXvMCLowLevel
#define NXC_SAREAPTR(context) ((context)->sarea)
#define NXC_hwlLock NXF_hwlLock
#define NXC_hwlUnlock NXF_hwlUnlock
static void NXC_setLowLevelLocking(struct via_native_xvmc_frame *frame, int enabled)
{ (void)enabled; (void)viaFrameReady(frame); }
static void NXC_viaVideoSubPictureLocked(struct via_native_xvmc_frame *frame, NXC_ViaXvMCSubPicture *sub)
{
    if (!viaFrameReady(frame)) return;
    int error = chrome_xvmc_packets_subpicture(frame->packets, sub->offset, sub->stride, sub->ia44, sub->palette);
    if (error) viaFrameFail(frame, error);
}
/* Original Xlib CPU locks borrow the enclosing native guard. Hardware waits
 * remain real; a void unlock cannot clear a checked fault or quarantine. */
#define NXC_ppthread_mutex_lock(arg) do { \
    if (!viaNativeVideoReady(pViaXvMC->via)) return BadAccess; \
} while (0)
#define NXC_ppthread_mutex_unlock(arg) do { \
    if (!viaNativeVideoReady(pViaXvMC->via)) display->error = -13; \
} while (0)
#define NXC_error_base (CheckExtension(XvMCName)->errorBase)
#define LL_MODE_2D 8
#define LL_MODE_DECODER_IDLE 2
#define VIA_MAX_RENDSURF 3
#define VIA_SUBPIC_PALETTE_SIZE 16
#define VIABLIT_FILL 2
#define VIABLIT_COPY 1
#include "gen/via_xvmc_subpicture_client.h"
#undef VIABLIT_COPY
#undef VIABLIT_FILL
#undef LL_MODE_2D
#undef LL_MODE_DECODER_IDLE
#undef VIA_MAX_RENDSURF
#undef VIA_SUBPIC_PALETTE_SIZE
#undef NXC_flushPCIXvMCLowLevel
#undef NXC_SAREAPTR
#undef NXC_hwlLock
#undef NXC_hwlUnlock
#undef NXC_viaDMATimeStampLowLevel
#undef NXC_flushXvMCLowLevel
#undef NXC_error_base
#undef NXC_ppthread_mutex_lock
#undef NXC_ppthread_mutex_unlock

struct via_xvmc_composite {
    ScrnInfoPtr scrn;
    const struct via_native_xvmc_image *image;
    int src_x, src_y, dst_x, dst_y;
    unsigned width, height;
    bool clear;
    unsigned color;
};
static int viaNativeXvMCCompositeVisit(ScreenPtr screen, void *child, bool subpicture, void *opaque)
{
    struct via_xvmc_composite *copy = opaque;
    XvMCSubpicturePtr sub = child;
    VIAPtr via = VIAPTR(copy->scrn);
    struct buffer_object *bo;
    size_t logical;
    int error = viaNativeXvMCBacking(copy->scrn, screen, child, subpicture, &bo, &logical);
    if (error) return error;
    const struct via_native_xvmc_image *image = copy->image;
    if (!subpicture || (!copy->clear && image->format != sub->xvimage_id) ||
        (sub->xvimage_id != FOURCC_IA44 && sub->xvimage_id != FOURCC_AI44) ||
        !sub->width || !sub->height || sub->width > sub->context->width ||
        sub->height > sub->context->height) return -22;
    unsigned pitch = stride(sub->context->width);
    if (sub->height > logical / pitch) return -22;
    if (!viaNativeXvMCIdle(via)) return -13;
    unsigned char *mapped = drm_bo_map(copy->scrn, bo);
    if (!mapped) return -12;
    struct via_native_xvmc_frame frame = {.scrn=copy->scrn};
    const struct xddx_services *sv = xddx_current->sv;
    frame.start = sv->now_us(sv->ctx);
    NXC_ViaXvMCContext context = {.via=via, .fbAddress=mapped, .xl=&frame};
    NXC_ViaXvMCSubPicture private = {.privContext=&context, .stride=pitch, .needsSync=!copy->clear};
    NXC_XvMCSubpicture public = {&private, sub->width, sub->height, sub->xvimage_id};
    NXC_Display display = {0};
    int status;
    if (copy->clear) {
        ViaXvMCContextPriv *parent = NULL;
        for (unsigned i=0; i<VIA_XVMC_MAX_CONTEXTS; i++)
            if (via->xvmc.contexts[i] == sub->context->context_id) parent = via->xvmc.cPrivs[i];
        if (!parent) { drm_bo_unmap(copy->scrn, bo); return -13; }
        frame.agp = parent->native_use_agp;
        if (frame.agp && (!via->exaDriverPtr || !via->exaDriverPtr->MarkSync ||
                          !via->exaDriverPtr->WaitMarker)) { drm_bo_unmap(copy->scrn, bo); return -13; }
        struct chrome_xvmc_packet_io io = {&frame, viaFrameAlloc, viaFrameFree, viaFrameSubmit, viaFrameIdle, viaFrameRead};
        frame.packets = chrome_xvmc_packets_create(via->ChipId == PCI_CHIP_VT3259 ||
                                                  via->ChipId == PCI_CHIP_VT3364, &io);
        if (!frame.packets) { drm_bo_unmap(copy->scrn, bo); return -12; }
        private.offset = bo->offset;
        status = NXC_XvMCClearSubpicture(&display, &public, copy->dst_x, copy->dst_y,
                                        copy->width, copy->height, copy->color);
        if (private.needsSync && !frame.error && status == Success) {
            NXF_setAGPSyncLowLevel(&frame, frame.agp, private.timeStamp);
            if (NXF_syncXvMCLowLevel(&frame, 8, 0, private.timeStamp)) status = BadAccess;
        }
        chrome_xvmc_packets_destroy(frame.packets);
    } else {
        NXC_XvImage source = {image->data, &image->pitch, &image->offset,
                             image->width, image->height, image->format};
        status = NXC_XvMCCompositeSubpicture(&display, &public, &source, copy->src_x, copy->src_y,
                                            copy->width, copy->height, copy->dst_x, copy->dst_y);
    }
    /* Complete writes to the framebuffer's possible WC alias before another
     * owner request may resume the decoder or overlay. */
    __sync_synchronize();
    drm_bo_unmap(copy->scrn, bo);
    if (frame.error) return frame.error;
    if (display.error || !viaNativeVideoReady(via)) return -13;
    return status == Success ? 0 : -22;
}
int viaNativeXvMCComposite(ScrnInfoPtr scrn, ClientPtr client, XID id,
                          const struct via_native_xvmc_image *image, int16_t src_x, int16_t src_y,
                          uint16_t width, uint16_t height, int16_t dst_x, int16_t dst_y)
{
    if (!scrn || !image || !image->data || !image->width || !image->height ||
        image->width > 65535 || image->height > 65535 ||
        (image->format != FOURCC_IA44 && image->format != FOURCC_AI44) ||
        image->pitch < image->width || image->offset > image->bytes ||
        image->width > image->bytes - image->offset ||
        image->height - 1 > (image->bytes - image->offset - image->width) / image->pitch) return -22;
    struct via_xvmc_composite copy = {.scrn=scrn, .image=image, .src_x=src_x, .src_y=src_y,
                                     .dst_x=dst_x, .dst_y=dst_y, .width=width, .height=height};
    return xddx_xvmc_access(scrn->pScreen, client, id, true, viaNativeXvMCCompositeVisit, &copy);
}
int viaNativeXvMCClear(ScrnInfoPtr scrn, ClientPtr client, XID id, int16_t x, int16_t y,
                      uint16_t width, uint16_t height, unsigned color)
{
    if (!scrn) return -22;
    struct via_xvmc_composite copy = {.scrn=scrn, .dst_x=x, .dst_y=y, .width=width,
                                     .height=height, .clear=true, .color=color};
    return xddx_xvmc_access(scrn->pScreen, client, id, true, viaNativeXvMCCompositeVisit, &copy);
}

static ViaXvMCSurfacePriv *viaSubpictureRecord(VIAPtr via, XID id, unsigned *index)
{
    ViaXvMCSurfacePriv *record = NULL;
    for (unsigned i = 0; i < VIA_XVMC_MAX_SURFACES; i++) {
        if (via->xvmc.surfaces[i] != id) continue;
        if (record || !via->xvmc.sPrivs[i]) return NULL;
        record = via->xvmc.sPrivs[i];
        *index = i;
    }
    return record;
}
static int viaSubpictureContext(ScrnInfoPtr scrn, XvMCContextPtr parent,
                                struct via_native_xvmc_frame *frame,
                                NXC_ViaXvMCContext *context, bool packets)
{
    VIAPtr via = VIAPTR(scrn);
    if (!viaNativeVideoReady(via) || parent->pScreen != scrn->pScreen) return -13;
    ViaXvMCContextPriv *private = NULL;
    for (unsigned i = 0; i < VIA_XVMC_MAX_CONTEXTS; i++) {
        if (via->xvmc.contexts[i] != parent->context_id) continue;
        if (private) return -13;
        private = via->xvmc.cPrivs[i];
    }
    XvPortRecPrivatePtr port = parent->port_priv;
    viaPortPrivPtr video = port ? port->DevPriv.ptr : NULL;
    ViaXvMCXVPriv *vx = video ? video->xvmc_priv : NULL;
    ViaXvMCSAreaPriv *sarea = DRIGetSAREAPrivate(scrn->pScreen);
    if (!private || !vx || !sarea || vx->xvmc_port < 0 ||
        (unsigned)vx->xvmc_port >= sizeof(sarea->XvMCDisplaying)/sizeof(sarea->XvMCDisplaying[0])) return -13;
    frame->scrn = scrn;
    frame->agp = private->native_use_agp;
    const struct xddx_services *services = xddx_current->sv;
    frame->start = services->now_us(services->ctx);
    *context = (NXC_ViaXvMCContext){.via=via, .xl=frame, .sarea=sarea,
        .xvMCPort=(unsigned)vx->xvmc_port, .chipId=via->ChipId, .useAGP=frame->agp};
    if (!packets) return 0;
    if (!viaNativeXvMCIdle(via)) return -13;
    if (frame->agp && (!via->exaDriverPtr || !via->exaDriverPtr->MarkSync ||
                       !via->exaDriverPtr->WaitMarker)) return -13;
    struct chrome_xvmc_packet_io io = {frame, viaFrameAlloc, viaFrameFree, viaFrameSubmit, viaFrameIdle, viaFrameRead};
    frame->packets = chrome_xvmc_packets_create(via->ChipId == PCI_CHIP_VT3259 ||
                                                via->ChipId == PCI_CHIP_VT3364, &io);
    return frame->packets ? 0 : -12;
}
static int viaSubpictureFinish(struct via_native_xvmc_frame *frame, int status)
{
    if (!status && !frame->error && frame->packets) {
        CARD32 marker = NXF_viaDMATimeStampLowLevel(frame);
        NXF_setAGPSyncLowLevel(frame, frame->agp, marker);
        if (NXF_syncXvMCLowLevel(frame, 8, 0, marker)) status = BadAccess;
    }
    chrome_xvmc_packets_destroy(frame->packets);
    frame->packets = NULL;
    if (frame->error) return frame->error;
    return status ? -22 : (viaNativeVideoReady(VIAPTR(frame->scrn)) ? 0 : -13);
}
int viaNativeXvMCVideoOff(ScrnInfoPtr scrn, const uint32_t *expected)
{
    if (!scrn || !viaNativeVideoReady(VIAPTR(scrn))) return -13;
    VIAPtr via = VIAPTR(scrn);
    if (via->directRenderingType != DRI_1 || via->KMS) return -13;
    bool pro = via->ChipId == PCI_CHIP_VT3259 || via->ChipId == PCI_CHIP_VT3364;
    if (!via->pDRIInfo || !via->pDRIInfo->devPrivate) return -13;
    VIADRIPtr dri = via->pDRIInfo->devPrivate;
    struct via_native_xvmc_frame frame = {.scrn=scrn};
    /* Both Pro chipsets are in the original context useAGP condition.
     * The normal video buffer always uses PCI, independent of its decoder. */
    frame.agp = pro && dri->ringBufActive;
    if (frame.agp && (!via->exaDriverPtr || !via->exaDriverPtr->MarkSync ||
                      !via->exaDriverPtr->WaitMarker)) return -13;
    const struct xddx_services *services = xddx_current->sv;
    frame.start = services->now_us(services->ctx);
    struct chrome_xvmc_packet_io io = {&frame, viaFrameAlloc, viaFrameFree, viaFrameSubmit, viaFrameIdle, viaFrameRead};
    frame.packets = chrome_xvmc_packets_create(pro, &io);
    if (!frame.packets) return -12;
    bool selected = true;
    int error = viaFrameIdle(&frame);
    if (!error && expected) error = chrome_xvmc_packets_subpicture_selected(frame.packets, *expected, &selected);
    if (!error && selected) {
        if (!error) error = chrome_xvmc_packets_subpicture_off(frame.packets);
        if (!error) {
            CARD32 marker = NXF_viaDMATimeStampLowLevel(&frame);
            NXF_setAGPSyncLowLevel(&frame, frame.agp, marker);
            if (NXF_syncXvMCLowLevel(&frame, 8, 0, marker)) error = frame.error ? frame.error : -13;
        }
        if (!error) {
            bool disabled = false;
            error = chrome_xvmc_packets_subpicture_disabled(frame.packets, &disabled);
            if (!error && !disabled) error = -16;
            if (!error) selected = false;
        }
    }
    if (error) viaFrameFail(&frame, error);
    /* No command is needed for an unselected BO. The enclosing original
     * retirement guard already holds the owner and drained command ring. */
    if (!selected && !error) {
        chrome_xvmc_packets_destroy(frame.packets);
        return viaNativeVideoReady(via) ? 0 : -13;
    }
    return viaSubpictureFinish(&frame, error ? BadAccess : Success);
}
struct via_subpicture_operation {
    ScrnInfoPtr scrn;
    const void *palette;
    int status;
    ViaXvMCSurfacePriv *record;
    CARD32 staged_palette[16];
};
static int viaSubpictureVisit(ScreenPtr screen, void *child, bool subpicture, void *opaque)
{
    struct via_subpicture_operation *operation = opaque;
    ScrnInfoPtr scrn = operation->scrn;
    VIAPtr via = VIAPTR(scrn);
    struct buffer_object *bo;
    size_t extent;
    int error = viaNativeXvMCBacking(scrn, screen, child, subpicture, &bo, &extent);
    if (error) return error;
    XvMCContextPtr parent = subpicture ? ((XvMCSubpicturePtr)child)->context : ((XvMCSurfacePtr)child)->context;
    XID id = subpicture ? ((XvMCSubpicturePtr)child)->subpicture_id : ((XvMCSurfacePtr)child)->surface_id;
    unsigned index = 0;
    ViaXvMCSurfacePriv *record = viaSubpictureRecord(via, id, &index);
    if (!record) return -13;
    struct via_native_xvmc_frame frame = {0};
    NXC_ViaXvMCContext context;
    error = viaSubpictureContext(scrn, parent, &frame, &context, operation->palette != NULL);
    if (error) return error;
    NXC_ViaXvMCSubPicture private = {.privContext=&context, .srfNo=index, .offset=bo->offset,
        .stride=stride(parent->width), .ia44=subpicture && ((XvMCSubpicturePtr)child)->xvimage_id == FOURCC_IA44};
    NXC_XvMCSubpicture public = {.privData=&private};
    NXC_Display display = {0};
    int status;
    if (operation->palette) {
        status = NXC_XvMCSetSubpicturePalette(&display, &public, (unsigned char *)operation->palette);
        /* Native calls return synchronously. Finish this original child's
         * flush/sync path too, retaining the original fence/wait semantics. */
        if (!status && !frame.error) status = NXC_XvMCFlushSubpicture(&display, &public);
        if (!status && !frame.error) {
            private.timeStamp = NXF_viaDMATimeStampLowLevel(&frame);
            NXF_setAGPSyncLowLevel(&frame, frame.agp, private.timeStamp);
            private.needsSync = 1;
            status = NXC_XvMCSyncSubpicture(&display, &public);
        }
        error = viaSubpictureFinish(&frame, status);
        if (!error && !display.error) {
            operation->record = record;
            memcpy(operation->staged_palette, private.palette, sizeof(private.palette));
        }
    } else if (subpicture) {
        status = NXC_XvMCGetSubpictureStatus(&display, &public, &operation->status);
        error = viaSubpictureFinish(&frame, status);
    } else {
        NXC_ViaXvMCSurface surface = {.privContext=&context, .srfNo=index};
        NXC_XvMCSurface public_surface = {&surface};
        status = NXC_XvMCGetSurfaceStatus(&display, &public_surface, &operation->status);
        error = viaSubpictureFinish(&frame, status);
    }
    return display.error ? -13 : error;
}
static int viaPaletteVisit(ScreenPtr screen, void *const *children, unsigned count, void *opaque)
{
    (void)count;
    return viaSubpictureVisit(screen, children[0], true, opaque);
}
static void viaPalettePublish(void *const *children, unsigned count, void *opaque)
{
    (void)children; (void)count;
    const struct via_subpicture_operation *operation = opaque;
    memcpy(operation->record->native_palette, operation->staged_palette, sizeof(operation->staged_palette));
}
int viaNativeXvMCPalette(ScrnInfoPtr scrn, ClientPtr client, XID id, const void *palette, size_t bytes)
{
    if (!scrn || !palette || bytes != 48) return -22;
    struct via_subpicture_operation operation = {.scrn=scrn, .palette=palette};
    const bool type = true;
    return xddx_xvmc_update_children(scrn->pScreen, client, &id, &type, 1,
                                    viaPaletteVisit, viaPalettePublish, &operation);
}
int viaNativeXvMCStatus(ScrnInfoPtr scrn, ClientPtr client, XID id, Bool subpicture, int *status)
{
    if (!scrn || !status) return -22;
    struct via_subpicture_operation operation = {.scrn=scrn};
    int error = xddx_xvmc_access(scrn->pScreen, client, id, subpicture != FALSE, viaSubpictureVisit, &operation);
    if (!error) *status = operation.status;
    return error;
}

struct via_blend_operation {
    ScrnInfoPtr scrn;
    XID source, subpicture;
    const struct via_native_xvmc_blend *region;
    ViaXvMCSurfacePriv *target_record;
    XID staged_subpicture;
};
static int viaBlendVisit(ScreenPtr screen, void *const *children, unsigned count, void *opaque)
{
    struct via_blend_operation *operation = opaque;
    ScrnInfoPtr scrn = operation->scrn;
    VIAPtr via = VIAPTR(scrn);
    XvMCContextPtr parent = ((XvMCSurfacePtr)children[0])->context;
    if ((parent->width & 1) || (parent->height & 1)) return -22;
    NXC_ViaXvMCSurface surfaces[2] = {{0}};
    NXC_XvMCSurface public_surfaces[2] = {{0}};
    ViaXvMCSurfacePriv *target_record = NULL;
    unsigned surface_count = operation->source ? 2 : 1;
    for (unsigned i = 0; i < surface_count; i++) {
        struct buffer_object *bo;
        size_t extent;
        int error = viaNativeXvMCBacking(scrn, screen, children[i], false, &bo, &extent);
        if (error) return error;
        unsigned index = 0;
        ViaXvMCSurfacePriv *record = viaSubpictureRecord(via, ((XvMCSurfacePtr)children[i])->surface_id, &index);
        if (!record) return -13;
        if (!i) target_record = record;
        surfaces[i] = (NXC_ViaXvMCSurface){.srfNo=index, .width=parent->width, .height=parent->height,
            .yStride=stride(parent->width), .offsets={bo->offset, 0}};
        public_surfaces[i].privData = &surfaces[i];
    }
    NXC_ViaXvMCSubPicture private = {0};
    NXC_XvMCSubpicture public = {.privData=&private};
    if (operation->subpicture) {
        if (count != surface_count + 1) return -22;
        struct buffer_object *bo;
        size_t extent;
        int error = viaNativeXvMCBacking(scrn, screen, children[surface_count], true, &bo, &extent);
        if (error) return error;
        unsigned index = 0;
        ViaXvMCSurfacePriv *record = viaSubpictureRecord(via, operation->subpicture, &index);
        if (!record) return -13;
        private.offset=bo->offset; private.stride=stride(parent->width); private.srfNo=index;
        private.ia44=((XvMCSubpicturePtr)children[surface_count])->xvimage_id==FOURCC_IA44;
        memcpy(private.palette, record->native_palette, sizeof(private.palette));
    }
    struct via_native_xvmc_frame frame = {0};
    NXC_ViaXvMCContext context;
    int error = viaSubpictureContext(scrn, parent, &frame, &context, operation->source != 0);
    if (error) return error;
    for (unsigned i = 0; i < surface_count; i++) surfaces[i].privContext = &context;
    private.privContext = &context;
    NXC_Display display = {0};
    const struct via_native_xvmc_blend *r = operation->region;
    NXC_XvMCSubpicture *sub = operation->subpicture ? &public : NULL;
    int status = operation->source ?
        NXC_XvMCBlendSubpicture2(&display, &public_surfaces[1], &public_surfaces[0], sub,
            r->sub_x, r->sub_y, r->sub_width, r->sub_height,
            r->surface_x, r->surface_y, r->surface_width, r->surface_height) :
        NXC_XvMCBlendSubpicture(&display, &public_surfaces[0], sub,
            r->sub_x, r->sub_y, r->sub_width, r->sub_height,
            r->surface_x, r->surface_y, r->surface_width, r->surface_height);
    error = viaSubpictureFinish(&frame, status);
    if (!error && !display.error) {
        operation->target_record = target_record;
        operation->staged_subpicture = surfaces[0].privSubPic ? operation->subpicture : 0;
    }
    return display.error ? -13 : error;
}
static void viaBlendPublish(void *const *children, unsigned count, void *opaque)
{
    (void)children; (void)count;
    const struct via_blend_operation *operation = opaque;
    operation->target_record->native_subpicture = operation->staged_subpicture;
}
int viaNativeXvMCBlend(ScrnInfoPtr scrn, ClientPtr client, XID source, XID target, XID subpicture,
                      const struct via_native_xvmc_blend *region)
{
    if (!scrn || !target || !region) return -22;
    XID ids[3] = {target, 0, 0};
    bool types[3] = {false, false, false};
    unsigned count = 1;
    if (source) ids[count++] = source;
    if (subpicture) { types[count] = true; ids[count++] = subpicture; }
    struct via_blend_operation operation = {.scrn=scrn, .source=source, .subpicture=subpicture, .region=region};
    return xddx_xvmc_update_children(scrn->pScreen, client, ids, types, count,
                                    viaBlendVisit, viaBlendPublish, &operation);
}
