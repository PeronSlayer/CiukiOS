/* Kernel-only storage glue for the complete 0.6.0 resource callbacks.
 * Included after the release's original layout/allocation functions so the
 * copied interval uses those very definitions, not a second layout model.
 * SPDX-License-Identifier: MIT */
#include "gen/via_xvmc_sync.h"
struct via_xvmc_copy {
    ScrnInfoPtr scrn;
    size_t offset, bytes;
    void *data;
    Bool to_device;
};

static int
viaNativeXvMCBacking(ScrnInfoPtr scrn, ScreenPtr screen, void *child, bool subpicture,
                    struct buffer_object **backing, size_t *extent)
{
    XvMCContextPtr context = subpicture ? ((XvMCSubpicturePtr)child)->context :
        ((XvMCSurfacePtr)child)->context;
    XID id = subpicture ? ((XvMCSubpicturePtr)child)->subpicture_id :
        ((XvMCSurfacePtr)child)->surface_id;
    VIAPtr via = VIAPTR(scrn);
    if (!via || !via->XvMCEnabled || !viaNativeVideoReady(via) ||
        via->directRenderingType != DRI_1 || via->KMS || scrn->pScreen != screen ||
        context->pScreen != screen || !context->width || !context->height) return -13;
    ViaXvMCSurfacePriv *private = NULL;
    for (unsigned i = 0; i < VIA_XVMC_MAX_SURFACES; i++) {
        if (via->xvmc.surfaces[i] != id) continue;
        if (private) return -13;
        private = via->xvmc.sPrivs[i];
        if (!private) return -13;
    }
    struct buffer_object *bo = private ? private->memory_ref : NULL;
    /* Upstream currently allocates one image per child. Do not expose the
     * allocator's rounded padding or a fabricated larger surface. */
    size_t logical = subpicture ? size_xx44(context->width, context->height) :
        size_yuv420(context->width, context->height);
    if (!bo || !bo->native_claimed || bo->native_front || bo->native_allocator_released ||
        bo->domain != TTM_PL_FLAG_VRAM ||
        !logical || bo->size < logical || private->offsets[0] != bo->offset ||
        bo->offset > via->videoRambytes || bo->size > via->videoRambytes - bo->offset) return -22;
    *backing = bo;
    *extent = logical;
    return 0;
}

static int
viaNativeXvMCStorage(ScreenPtr screen, void *child, bool subpicture, void *opaque)
{
    struct via_xvmc_copy *copy = opaque;
    ScrnInfoPtr scrn = copy->scrn;
    VIAPtr via = VIAPTR(scrn);
    struct buffer_object *bo;
    size_t logical;
    int error = viaNativeXvMCBacking(scrn, screen, child, subpicture, &bo, &logical);
    if (error) return error;
    if (copy->offset > logical || copy->bytes > logical - copy->offset) return -22;
    if (!viaNativeXvMCIdle(via)) return -13;
    void *mapped = drm_bo_map(scrn, bo);
    if (!mapped) return -12;
    if (!viaNativeVideoReady(via)) { drm_bo_unmap(scrn, bo); return -13; }
    if (copy->to_device) memcpy((char *)mapped + copy->offset, copy->data, copy->bytes);
    else memcpy(copy->data, (char *)mapped + copy->offset, copy->bytes);
    /* The fbdev alias can be WC. Publish uploads (and complete readback)
     * before a later owner transaction resumes device work. The i686
     * target audit must keep this a supported integer barrier. */
    __sync_synchronize();
    drm_bo_unmap(scrn, bo);
    return viaNativeVideoReady(via) ? 0 : -13;
}

int
viaNativeXvMCCopy(ScrnInfoPtr scrn, ClientPtr client, XID id, Bool subpicture, size_t offset,
                void *data, size_t bytes, Bool to_device)
{
    if (!scrn || !data || !bytes) return -22;
    struct via_xvmc_copy copy = {scrn, offset, bytes, data, to_device};
    return xddx_xvmc_access(scrn->pScreen, client, id, subpicture, viaNativeXvMCStorage, &copy);
}
