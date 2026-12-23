/* Native synchronous frame binding of the complete upstream client functions.
 * Presenter and typed XvMC resource exclusion span the entire call. CPU
 * mutex/hardware-lock operations borrow that already-held authority. Original
 * MPEG algorithms remain in generated functions, original fences in EXA/DRM.
 * SPDX-License-Identifier: MIT */
#include "via_xvmc_packets.h"
#include "xddx_protocol.h"
#define LL_MODE_DECODER_IDLE 2
#define LL_MODE_2D 8
#define VIA_MAX_RENDSURF 3
struct via_native_xvmc_frame;
typedef struct via_native_xvmc_frame NXF_Display;
typedef int NXF_Status;
typedef struct {
    struct via_native_xvmc_frame *xl;
    int haveDecoder, useAGP, decoderOn, intraLoaded, nonIntraLoaded;
    unsigned rendSurf[3], yStride;
    CARD32 timeStamp;
} NXF_ViaXvMCContext;
typedef struct {
    unsigned srfNo, offsets[2], yStride, height;
    int needsSync, syncMode, progressiveSequence, topFieldFirst;
    CARD32 timeStamp;
    NXF_ViaXvMCContext *privContext;
    void *privSubPic;
} NXF_ViaXvMCSurface;
typedef struct { void *privData; unsigned width, height; } NXF_XvMCContext;
typedef struct { void *privData; } NXF_XvMCSurface;
struct via_native_xvmc_frame {
    ScrnInfoPtr scrn;
    const XvMCMpegControl *control;
    const XvMCQMatrix *matrix;
    const struct via_native_xvmc_slice *slices;
    size_t count;
    XID ids[3]; unsigned reference_count;
    struct chrome_xvmc_packets *packets;
    uint64_t start;
    int error;
    bool agp, pending_marker;
    CARD32 marker;
    /* Borrowed only inside one update_surfaces transaction; CPU commit
     * follows its final owner check. Never a persistent device pointer. */
    ViaXvMCContextPriv *matrix_context;
    ViaXvMCSurfacePriv *target_record;
    struct chrome_xvmc_matrices staged_matrices;
    Bool progressive;
};
static int viaFrameFail(struct via_native_xvmc_frame *f, int error)
{
    if (!f->error) f->error = error < 0 ? error : -5;
    VIAPtr via = VIAPTR(f->scrn);
    via->native_vt_failed = TRUE;
    viaNativeVideoFail(via, "openchrome_xvmc_decode_retained");
    return f->error;
}
static Bool viaFrameReady(struct via_native_xvmc_frame *f)
{
    if (f->error) return FALSE;
    const struct xddx_services *sv = xddx_current->sv;
    if (!viaNativeVideoReady(VIAPTR(f->scrn)) ||
        sv->now_us(sv->ctx) - f->start >= 500000) { viaFrameFail(f, -13); return FALSE; }
    return TRUE;
}
static void *viaFrameAlloc(void *ctx, size_t bytes) { (void)ctx; return xalloc(bytes); }
static void viaFrameFree(void *ctx, void *p) { (void)ctx; xfree(p); }
static Bool viaFrameMarkerWait(struct via_native_xvmc_frame *f)
{
    if (!viaFrameReady(f)) return FALSE;
    if (f->pending_marker) {
        VIAPtr via = VIAPTR(f->scrn);
        via->exaDriverPtr->WaitMarker(f->scrn->pScreen, (int)f->marker);
        if (!viaFrameReady(f)) return FALSE;
        f->pending_marker = false;
    }
    return TRUE;
}
static int viaFrameSubmit(void *ctx, const uint32_t *words, unsigned count, unsigned flags, bool pci)
{
    struct via_native_xvmc_frame *f = ctx;
    VIAPtr via = VIAPTR(f->scrn);
    if (!viaFrameReady(f) || !viaFrameMarkerWait(f)) return f->error;
    /* A prior AGP batch must leave the regulator before a PCI MPEG write.
     * The decoder may be waiting for the rest of a split slice: only honor
     * MPEG idle when the original packer asks for it. */
    if (!viaNativeBoIdle(f->scrn)) return viaFrameFail(f, -13);
    if ((flags & 4) && !viaNativeXvMCIdle(via)) return viaFrameFail(f, -13);
    if (flags & LL_MODE_DECODER_IDLE) {
        NativeXvMCSync sync = {via, 0};
        NXS_syncMpeg(&sync, LL_MODE_DECODER_IDLE, 0);
        if (sync.errors || !viaFrameReady(f)) return viaFrameFail(f, -13);
    }
    drm_via_cmdbuffer_t command = {.buf=(char *)words, .size=count * sizeof(uint32_t)};
    const struct xddx_services *sv = xddx_current->sv;
    uint64_t start = sv->now_us(sv->ctx);
    unsigned attempts = 0;
    int error;
    do {
        if (!viaFrameReady(f)) return f->error;
        error = drmCommandWrite(via->drmmode.fd, f->agp && !pci ? DRM_VIA_CMDBUFFER : DRM_VIA_PCICMD,
                                &command, sizeof(command));
        if (!viaFrameReady(f)) return f->error;
        if (error != -11) break;
        if (++attempts >= 50000 || sv->now_us(sv->ctx) - start >= 500000)
            return viaFrameFail(f, -16);
    } while (TRUE);
    return error ? viaFrameFail(f, error) : 0;
}
static void NXF_hwlLock(struct via_native_xvmc_frame *f, int video)
{ (void)video; (void)viaFrameReady(f); }
static void NXF_hwlUnlock(struct via_native_xvmc_frame *f, int video)
{ (void)video; (void)viaFrameReady(f); }
static int NXF_grabDecoder(NXF_ViaXvMCContext *ctx, int *last)
{
    /* The native API owns one complete synchronous frame, and the same
     * presenter excludes every other decoder or 3D client. A full real
     * decoder/HQV idle proves the context switch before original reset. */
    *last = 0;
    return viaFrameReady(ctx->xl) && viaNativeXvMCIdle(VIAPTR(ctx->xl->scrn)) ? 0 :
        viaFrameFail(ctx->xl, -13);
}
static void NXF_releaseDecoder(NXF_ViaXvMCContext *ctx, int clear)
{ (void)clear; ctx->haveDecoder = 0; (void)viaFrameReady(ctx->xl); }
static unsigned NXF_flushXvMCLowLevel(struct via_native_xvmc_frame *f)
{
    if (!viaFrameReady(f)) return 1;
    int error = chrome_xvmc_packets_flush(f->packets);
    if (error) viaFrameFail(f, error);
    return f->error != 0;
}
static void NXF_flushPCIXvMCLowLevel(struct via_native_xvmc_frame *f)
{ if (!f->agp) (void)NXF_flushXvMCLowLevel(f); }
static CARD32 NXF_viaDMATimeStampLowLevel(struct via_native_xvmc_frame *f)
{
    if (!f->agp || NXF_flushXvMCLowLevel(f)) return 0;
    VIAPtr via = VIAPTR(f->scrn);
    /* Same owner, existing sync BO, actual original EXA marker. Flush the
     * copied decoder batch before the fence, so completion includes it. */
    CARD32 marker = (CARD32)via->exaDriverPtr->MarkSync(f->scrn->pScreen);
    if (!viaFrameReady(f)) return 0;
    return marker;
}
static void NXF_setAGPSyncLowLevel(struct via_native_xvmc_frame *f, int value, CARD32 marker)
{ f->marker = marker; f->pending_marker = value != 0; }
static void NXF_viaMpegReset(struct via_native_xvmc_frame *f)
{ if (viaFrameReady(f)) { int e=chrome_xvmc_packets_reset(f->packets); if(e)viaFrameFail(f,e); } }
static void NXF_viaMpegSetSurfaceStride(struct via_native_xvmc_frame *f, NXF_ViaXvMCContext *ctx)
{ if (viaFrameReady(f)) { int e=chrome_xvmc_packets_stride(f->packets,ctx->yStride); if(e)viaFrameFail(f,e); } }
static void NXF_viaMpegSetFB(struct via_native_xvmc_frame *f, unsigned i, unsigned y, unsigned u, unsigned v)
{ if (viaFrameReady(f)) { int e=chrome_xvmc_packets_surface(f->packets,i,y,u,v); if(e)viaFrameFail(f,e); } }
static void NXF_viaMpegBeginPicture(struct via_native_xvmc_frame *f, NXF_ViaXvMCContext *ctx,
                                  unsigned width, unsigned height, const XvMCMpegControl *control)
{
    (void)ctx;
    if (viaFrameReady(f)) {
        int e=chrome_xvmc_packets_picture(f->packets,width,height,control,f->matrix);
        if(e)viaFrameFail(f,e);
    }
}
static void NXF_viaMpegWriteSlice(struct via_native_xvmc_frame *f, CARD8 *data, int bytes, CARD32 code)
{ if (viaFrameReady(f)) { int e=chrome_xvmc_packets_slice(f->packets,data,(size_t)bytes,code); if(e)viaFrameFail(f,e); } }
static unsigned NXF_syncXvMCLowLevel(struct via_native_xvmc_frame *f, unsigned mode, unsigned sleep, CARD32 marker)
{
    (void)mode; (void)sleep; (void)marker;
    if (NXF_flushXvMCLowLevel(f) || !viaFrameMarkerWait(f) || !viaNativeBoIdle(f->scrn) ||
        !viaNativeXvMCIdle(VIAPTR(f->scrn)) || !viaFrameReady(f)) return (unsigned)viaFrameFail(f,-13);
    return 0;
}
static int viaFrameIdle(void *opaque)
{
    struct via_native_xvmc_frame *f = opaque;
    return viaFrameMarkerWait(f) && viaNativeBoIdle(f->scrn) &&
        viaNativeXvMCIdle(VIAPTR(f->scrn)) && viaFrameReady(f) ? 0 : viaFrameFail(f, -13);
}
static int viaFrameRead(void *opaque, uint32_t offset, uint32_t *value)
{
    struct via_native_xvmc_frame *f = opaque;
    if (!viaFrameReady(f)) return f->error;
    VIAPtr pVia = VIAPTR(f->scrn);
    *value = VIAGETREG(offset);
    return viaFrameReady(f) ? 0 : f->error;
}

Bool viaNativeXvMCRecover(ScrnInfoPtr scrn)
{
    VIAPtr via=scrn ? VIAPTR(scrn) : NULL;
    if (!via || !xddx_current || !xddx_current->recovering || !viaNativeVideoReady(via)) return FALSE;
    /* Preserve the original MPEG/HQV waits and complete normal/Pro reset
     * encoder. No fabricated register reset and no deletion of live DIX
     * contexts, matrices, surfaces or subpictures. */
    if (!viaNativeXvMCIdle(via)) return FALSE;
    struct via_native_xvmc_frame f={.scrn=scrn,.agp=via->agpDMA};
    f.start=xddx_current->sv->now_us(xddx_current->sv->ctx);
    struct chrome_xvmc_packet_io io={&f,viaFrameAlloc,viaFrameFree,viaFrameSubmit,viaFrameIdle,viaFrameRead};
    bool pro=via->ChipId==PCI_CHIP_VT3259 || via->ChipId==PCI_CHIP_VT3364;
    f.packets=chrome_xvmc_packets_create(pro,&io);
    if (!f.packets) return viaNativeVideoFail(via,"openchrome_recovery_decoder_alloc");
    int e=chrome_xvmc_packets_reset(f.packets);
    if (!e) e=chrome_xvmc_packets_flush(f.packets);
    if (!e) e=viaFrameIdle(&f);
    chrome_xvmc_packets_destroy(f.packets);
    return !e && !f.error && viaNativeXvMCIdle(via);
}
/* Native per-call exclusion replaces Xlib's CPU mutex, with authority checks
 * at every original lock/unlock edge; the outer guard releases only once. */
#define NXF_ppthread_mutex_lock(arg) do { if (!viaFrameReady(pViaXvMC->xl)) return BadAccess; } while (0)
#define NXF_ppthread_mutex_unlock(arg) do { (void)viaFrameReady(pViaXvMC->xl); } while (0)
#define NXF_error_base (CheckExtension(XvMCName)->errorBase)
#include "gen/via_xvmc_frame.h"
#undef NXF_error_base
#undef NXF_ppthread_mutex_lock
#undef NXF_ppthread_mutex_unlock

static ViaXvMCContextPriv *viaFrameContext(VIAPtr via, XvMCContextPtr parent)
{
    ViaXvMCContextPriv *private = NULL;
    for (unsigned i = 0; i < VIA_XVMC_MAX_CONTEXTS; i++) {
        if (via->xvmc.contexts[i] != parent->context_id) continue;
        if (private || !via->xvmc.cPrivs[i]) return NULL;
        private = via->xvmc.cPrivs[i];
    }
    return private;
}
struct via_matrix_operation {
    ScrnInfoPtr scrn;
    XvMCQMatrix input;
    struct chrome_xvmc_matrices staged;
    ViaXvMCContextPriv *private;
};
static int viaMatrixStage(ScreenPtr screen, void *context, void *opaque)
{
    struct via_matrix_operation *operation = opaque;
    VIAPtr via = VIAPTR(operation->scrn);
    if (!via || !via->XvMCEnabled || !viaNativeVideoReady(via) ||
        screen != operation->scrn->pScreen || via->directRenderingType != DRI_1 || via->KMS) return -13;
    operation->private = viaFrameContext(via, context);
    if (!operation->private) return -13;
    operation->staged = operation->private->native_matrices;
    return chrome_xvmc_matrices_load(&operation->staged, &operation->input);
}
static void viaMatrixCommit(void *context, void *opaque)
{
    (void)context;
    struct via_matrix_operation *operation = opaque;
    operation->private->native_matrices = operation->staged;
}
int viaNativeXvMCLoadQMatrix(ScrnInfoPtr scrn, ClientPtr client, XID context, const XvMCQMatrix *matrix)
{
    if (!scrn || !matrix) return -22;
    struct via_matrix_operation operation = {.scrn = scrn, .input = *matrix};
    return xddx_xvmc_update_context(scrn->pScreen, client, context, viaMatrixStage, viaMatrixCommit, &operation);
}

static int viaFrameVisit(ScreenPtr screen, void *const *children, unsigned count, void *opaque)
{
    struct via_native_xvmc_frame *f = opaque;
    VIAPtr via = VIAPTR(f->scrn);
    XvMCContextPtr parent = ((XvMCSurfacePtr)children[0])->context;
    if (!via || !via->XvMCEnabled || !viaNativeVideoReady(via) ||
        via->directRenderingType != DRI_1 || via->KMS || screen != f->scrn->pScreen ||
        (parent->width & 1) || (parent->height & 1) || !parent->width || !parent->height ||
        chrome_xvmc_packets_validate_picture(parent->width, parent->height, f->control)) return -22;
    /* The original encoder emits complete macroblock rows, while the
     * original surface layout places V immediately after height Y rows.
     * A partial coded row would overlap planes even in a page-rounded BO.
     * Reject that footprint before reset or any submission. */
    unsigned coded_height=f->control->mpeg_coding==XVMC_MPEG_2 &&
        (f->control->flags&XVMC_PROGRESSIVE_SEQUENCE) ?
        32*((parent->height+31u)/32u) : 16*((parent->height+15u)/16u);
    if(coded_height>parent->height)return -22;
    ViaXvMCContextPriv *private = viaFrameContext(via, parent);
    if (!private) return -13;
    f->agp = private->native_use_agp;
    if (f->agp && (!via->exaDriverPtr || !via->exaDriverPtr->MarkSync || !via->exaDriverPtr->WaitMarker)) return -13;
    NXF_ViaXvMCContext context = {.xl=f, .useAGP=f->agp, .yStride=stride(parent->width)};
    NXF_XvMCContext public_context = {&context, parent->width, parent->height};
    NXF_ViaXvMCSurface surfaces[3] = {{0}};
    NXF_XvMCSurface public_surfaces[3] = {{0}};
    ViaXvMCSurfacePriv *target_record = NULL;
    for (unsigned j=0;j<count;j++) {
        XvMCSurfacePtr s=children[j];
        ViaXvMCSurfacePriv *sp=NULL;
        for(unsigned i=0;i<VIA_XVMC_MAX_SURFACES;i++) if(via->xvmc.surfaces[i]==s->surface_id) {
            if(sp)return -13;
            sp=via->xvmc.sPrivs[i]; surfaces[j].srfNo=i;
        }
        struct buffer_object *bo=sp?sp->memory_ref:NULL;
        size_t logical=size_yuv420(parent->width,parent->height);
        if(!bo || !bo->native_claimed || bo->native_front || bo->native_allocator_released ||
           bo->domain!=TTM_PL_FLAG_VRAM || bo->size<logical || sp->offsets[0]!=bo->offset ||
           bo->offset>via->videoRambytes || bo->size>via->videoRambytes-bo->offset) return -22;
        if (!j) target_record = sp;
        surfaces[j].offsets[0]=bo->offset; surfaces[j].yStride=context.yStride;
        surfaces[j].height=parent->height; surfaces[j].privContext=&context;
        public_surfaces[j].privData=&surfaces[j];
    }
    const struct xddx_services *sv=xddx_current->sv;
    f->start=sv->now_us(sv->ctx);
    struct chrome_xvmc_packet_io io={f,viaFrameAlloc,viaFrameFree,viaFrameSubmit,viaFrameIdle,viaFrameRead};
    bool pro=via->ChipId==PCI_CHIP_VT3259 || via->ChipId==PCI_CHIP_VT3364;
    f->packets=chrome_xvmc_packets_create(pro,&io);
    if(!f->packets)return -12;
    int error = chrome_xvmc_packets_restore_matrices(f->packets, &private->native_matrices);
    if (error) { chrome_xvmc_packets_destroy(f->packets); f->packets = NULL; return error; }
    unsigned next=1;
    NXF_XvMCSurface *past=f->ids[1]?&public_surfaces[next++]:NULL;
    NXF_XvMCSurface *future=f->ids[2]?&public_surfaces[next++]:NULL;
    error=NXF_XvMCBeginSurface(f,&public_context,&public_surfaces[0],past,future,f->control);
    for(size_t i=0;!error && !f->error && i<f->count;i++) {
        const struct via_native_xvmc_slice *slice=&f->slices[i];
        error=slice->separate_code?NXF_XvMCPutSlice2(f,&public_context,(char *)slice->data,(int)slice->bytes,slice->code):
            NXF_XvMCPutSlice(f,&public_context,(char *)slice->data,(int)slice->bytes);
    }
    if(!error && !f->error)error=NXF_XvMCFlushSurface(f,&public_surfaces[0]);
    if(!error && !f->error)error=NXF_XvMCSyncSurface(f,&public_surfaces[0]);
    if(error && !f->error)viaFrameFail(f,-5);
    /* Whole BeginSurface clears its target's deferred subpicture. Publish
     * that original state only after this synchronous frame completes. */
    if (!f->error) {
        error = chrome_xvmc_packets_save_matrices(f->packets, &f->staged_matrices);
        if (error) viaFrameFail(f, error);
    }
    if (!f->error) {
        f->matrix_context = private;
        f->target_record = target_record;
        f->progressive = surfaces[0].progressiveSequence;
    }
    chrome_xvmc_packets_destroy(f->packets); f->packets=NULL;
    return f->error;
}
static void viaFrameCommit(void *const *children, unsigned count, void *opaque)
{
    (void)children; (void)count;
    struct via_native_xvmc_frame *frame = opaque;
    frame->matrix_context->native_matrices = frame->staged_matrices;
    frame->target_record->native_subpicture = 0;
    frame->target_record->native_progressive = frame->progressive;
}
int viaNativeXvMCDecode(ScrnInfoPtr scrn, ClientPtr client, XID target, XID past, XID future,
                       const XvMCMpegControl *control, const XvMCQMatrix *matrix,
                       const struct via_native_xvmc_slice *slices, size_t count)
{
    if(!scrn || !control || !slices || !count || !target || target==past || target==future)return -22;
    if((control->picture_coding_type==XVMC_P_PICTURE && !past) ||
       (control->picture_coding_type==XVMC_B_PICTURE && (!past || !future)))return -22;
    for(size_t i=0;i<count;i++) if(!slices[i].data || !slices[i].bytes || slices[i].bytes>0x7ffffff0u)return -22;
    struct via_native_xvmc_frame f={.scrn=scrn,.control=control,.matrix=matrix,.slices=slices,.count=count,
                                  .ids={target,past,future},.reference_count=1};
    XID ids[3]={target,0,0};
    if(past)ids[f.reference_count++]=past;
    if(future)ids[f.reference_count++]=future;
    return xddx_xvmc_update_surfaces(scrn->pScreen,client,ids,f.reference_count,viaFrameVisit,viaFrameCommit,&f);
}
#undef LL_MODE_DECODER_IDLE
#undef LL_MODE_2D
#undef VIA_MAX_RENDSURF
