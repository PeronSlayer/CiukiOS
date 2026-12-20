/* Native storage/identity adapter for whole upstream subpicture composition.
 * The existing typed DIX guard holds presenter/resource exclusion throughout.
 * SPDX-License-Identifier: MIT */
typedef struct NXC_ViaXvMCContext {
    VIAPtr via;
    unsigned char *fbAddress;
    struct via_native_xvmc_frame *xl;
} NXC_ViaXvMCContext;
typedef struct {
    NXC_ViaXvMCContext *privContext;
    size_t offset;
    unsigned stride;
    int needsSync;
    CARD32 timeStamp;
} NXC_ViaXvMCSubPicture;
typedef struct { void *privData; unsigned width, height; int xvimage_id; } NXC_XvMCSubpicture;
typedef struct {
    const void *data;
    const size_t *pitches, *offsets;
    unsigned width, height;
    int id;
} NXC_XvImage;
typedef struct { int error; } NXC_Display;
static unsigned NXC_syncXvMCLowLevel(struct via_native_xvmc_frame *frame, unsigned mode,
                                   unsigned sleep, CARD32 stamp)
{
    (void)mode; (void)sleep; (void)stamp;
    return viaNativeXvMCIdle(VIAPTR(frame->scrn)) ? 0 : 1;
}
static void NXC_viaBlit(struct via_native_xvmc_frame *frame, unsigned bpp, unsigned source,
                        unsigned source_pitch, unsigned destination, unsigned destination_pitch,
                        unsigned width, unsigned height, int xdir, int ydir, unsigned mode, unsigned color)
{
    if (!viaFrameReady(frame)) return;
    /* The complete original ClearSubpicture supplies these fixed operands.
     * Only the trusted, BO-validated destination reaches this adapter. */
    if (bpp != 8 || source || source_pitch != destination_pitch || xdir != 1 || ydir != 1 || mode != 2) {
        viaFrameFail(frame, -22); return;
    }
    int error = chrome_xvmc_packets_fill(frame->packets, destination, destination_pitch, width, height, color);
    if (error) viaFrameFail(frame, error);
}
#define NXC_viaDMATimeStampLowLevel NXF_viaDMATimeStampLowLevel
#define NXC_flushXvMCLowLevel NXF_flushXvMCLowLevel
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
#define VIABLIT_FILL 2
#include "gen/via_xvmc_subpicture_client.h"
#undef VIABLIT_FILL
#undef LL_MODE_2D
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
    NXC_ViaXvMCContext context = {via, mapped, &frame};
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
        struct chrome_xvmc_packet_io io = {&frame, viaFrameAlloc, viaFrameFree, viaFrameSubmit};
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
