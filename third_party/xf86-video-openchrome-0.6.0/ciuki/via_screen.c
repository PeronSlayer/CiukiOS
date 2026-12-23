/* Keep both scanout buffers alive until failed modes have been restored.
 * Hardware programming remains in the release's CRTC callbacks.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "xddx.h"
#include "via_driver.h"
#include "via_screen.h"
#include <unistd.h>

static Bool healthy(void)
{
    return xddx_current && !xddx_current->fault;
}
Bool viaNativeDRIRetireReady(ScrnInfoPtr scrn)
{
    VIAPtr via=scrn ? VIAPTR(scrn) : NULL;
    if (!via) return FALSE;
    const struct xddx_services *sv=xddx_current ? xddx_current->sv : NULL;
    return via->directRenderingType!=DRI_1 || (sv &&
        (!sv->dri1_retire || !sv->dri1_retire(sv->drm_ctx)));
}
struct buffer_object *viaNativeFrontBo(ScrnInfoPtr scrn,unsigned bytes)
{
    struct buffer_object *bo=calloc(1,sizeof(*bo));
    if (!bo) return NULL;
    bo->domain=TTM_PL_FLAG_VRAM; bo->size=bytes;
    if (!viaNativeBoClaim(scrn,bo)) { free(bo); return NULL; }
    bo->native_front=TRUE; bo->native_claimed=TRUE;
    return bo;
}

/* Resource authorization only. The complete upstream allocator still chooses
 * offset/alignment/domain; the kernel prevents overlap with its 3D heap. */
Bool viaNativeBoClaim(ScrnInfoPtr scrn, struct buffer_object *bo)
{
    (void)scrn;
    const struct xddx_services *sv=xddx_current ? xddx_current->sv : NULL;
    if(!sv || !bo)return FALSE;
    if(!sv->vram_claim && !sv->vram_release)return TRUE;
    return sv->vram_claim && sv->vram_release && bo->domain==TTM_PL_FLAG_VRAM &&
        bo->offset<=UINT32_MAX && bo->size<=UINT32_MAX &&
        !sv->vram_claim(sv->ctx,bo->offset,bo->size);
}
Bool viaNativeBoRelease(ScrnInfoPtr scrn, struct buffer_object *bo)
{
    (void)scrn;
    const struct xddx_services *sv=xddx_current ? xddx_current->sv : NULL;
    if(!sv || !bo)return FALSE;
    if(!sv->vram_claim && !sv->vram_release)return TRUE;
    if(!sv->vram_release || sv->vram_release(sv->ctx,bo->offset,bo->size)) {
        if(!xddx_current->fault)xddx_current->fault="openchrome_bo_release_failed";
        if (scrn && VIAPTR(scrn)) VIAPTR(scrn)->native_vt_failed=TRUE;
        return FALSE;
    }
    return TRUE;
}
Bool viaNativeBoIdle(ScrnInfoPtr scrn)
{
    (void)scrn;
    const struct xddx_services *sv=xddx_current ? xddx_current->sv : NULL;
    if (sv && !sv->vram_claim && !sv->vram_release) return TRUE;
    if (sv && sv->gpu_quiesce && !sv->gpu_quiesce(sv->ctx)) return TRUE;
    if (xddx_current && !xddx_current->fault) xddx_current->fault="openchrome_bo_idle_failed";
    if (scrn && VIAPTR(scrn)) VIAPTR(scrn)->native_vt_failed=TRUE;
    return FALSE;
}

Bool viaNativeVideoFail(VIAPtr via, const char *reason)
{
    if (via && (via->swov.SWfbMem || via->swov.HQVMem || via->swov.SWVideo_ON))
        via->xv_surface_quarantined = TRUE;
    if (xddx_current && !xddx_current->fault) xddx_current->fault = reason;
    return FALSE;
}

Bool viaNativeVideoReady(VIAPtr via)
{
    if (!via || !healthy()) return viaNativeVideoFail(via, "openchrome_video_fault");
    if (via->resize_retained_bo || (!xddx_current->recovering &&
        (via->xv_surface_quarantined || via->accel_quarantined || via->native_vt_failed)))
        return viaNativeVideoFail(via, "openchrome_video_quarantined");
    /* No operations during a foreign owner's lease. An incomplete native
     * ScreenInit may still program the original initialization sequence. */
    if (xddx_current->state == XDDX_BORROWED_3D ||
        (xddx_current->state == XDDX_AWAY && !via->native_vt_entering))
        return FALSE;
    if (!via->MapBase || !xddx_current->driver || !xddx_current->sv ||
        !xddx_current->sv->now_us || !xddx_current->sv->physical_read ||
        !xddx_current->sv->physical_write)
        return viaNativeVideoFail(via, "openchrome_video_transport_missing");
    return TRUE;
}

Bool viaNativeVideoWait(VIAPtr via, CARD32 offset, CARD32 mask, CARD32 done,
                       CARD32 retry_bits, unsigned attempts, Bool delay)
{
    if (!viaNativeVideoReady(via)) return FALSE;
    const struct xddx_services *sv = xddx_current->sv;
    if (delay && !sv->delay_us)
        return viaNativeVideoFail(via, "openchrome_video_transport_missing");
    uint64_t start = sv->now_us(sv->ctx);
    xddx_wait_begin();
    /* Keep this budget outside the MMIO supervisor: W1C/retry writes reset
     * its consecutive-read counter, but may not extend this transaction. */
    for (unsigned i = 0; i < attempts; i++) {
        CARD32 value = MMIO_IN32(via->MapBase, offset);
        if (!viaNativeVideoReady(via)) return FALSE;
        if (sv->now_us(sv->ctx) - start >= XDDX_ENGINE_BUDGET_US) break;
        if ((value & mask) == done) return TRUE;
        if (retry_bits) {
            MMIO_OUT32(via->MapBase, offset, value | retry_bits);
            if (!viaNativeVideoReady(via)) return FALSE;
        }
        if (delay) usleep(1);
    }
    xddx_current->engine_timeouts++;
    return viaNativeVideoFail(via, "engine_timeout");
}

Bool viaNativeScreenReady(ScrnInfoPtr scrn)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    if (!via || !healthy()) return FALSE;
    if ((xddx_current->state == XDDX_AWAY && !via->native_vt_entering) ||
        xddx_current->state == XDDX_BORROWED_3D)
        return FALSE;
    if (via->native_vt_failed && !xddx_current->recovering) {
        xddx_current->fault = "openchrome_vt_quarantined";
        return FALSE;
    }
    if (via->resize_retained_bo || (!xddx_current->recovering &&
        (via->xv_surface_quarantined || via->accel_quarantined))) {
        xddx_current->fault = via->accel_quarantined ? "openchrome_accel_quarantined" :
            (via->resize_retained_bo ? "openchrome_resize_restore_failed" : "openchrome_xv_surface_quarantined");
        return FALSE;
    }
    return TRUE;
}

Bool viaNativeResize(ScrnInfoPtr scrn, int width, int height, int format)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    ScreenPtr screen = scrn ? scrn->pScreen : NULL;
    xf86CrtcConfigPtr config = scrn ? XF86_CRTC_CONFIG_PTR(scrn) : NULL;
    struct buffer_object *front;
    PixmapPtr pixmap;
    int attempted = -1;

    if (!viaNativeScreenReady(scrn) || xddx_current->state != XDDX_ACTIVE || !screen || !config ||
        !screen->GetScreenPixmap || !screen->ModifyPixmapHeader ||
        width <= 0 || height <= 0 || width > 32767 || height > 32767 ||
        !via->drmmode.front_bo || via->directRenderingType != DRI_NONE ||
        via->KMS || via->shadowFB || via->ShadowPtr || !scrn->vtSema ||
        scrn->bitsPerPixel < 8 || scrn->bitsPerPixel > 32 || (scrn->bitsPerPixel & 7))
        return FALSE;
    pixmap = screen->GetScreenPixmap(screen);
    if (!pixmap) return FALSE;
    if (scrn->virtualX == width && scrn->virtualY == height) return TRUE;
    for (int i = 0; i < config->num_crtc; i++) {
        xf86CrtcPtr crtc = config->crtc[i];
        if (!xf86CrtcInUse(crtc)) continue;
        if (crtc->desiredX < 0 || crtc->desiredY < 0 ||
            crtc->desiredMode.HDisplay <= 0 || crtc->desiredMode.VDisplay <= 0 ||
            crtc->desiredX > width - crtc->desiredMode.HDisplay ||
            crtc->desiredY > height - crtc->desiredMode.VDisplay)
            return FALSE;
    }

    front = drm_bo_alloc_surface(scrn, width, height, format, 16, TTM_PL_FLAG_VRAM);
    if (!front) return FALSE;
    void *pixels = drm_bo_map(scrn, front);
    unsigned cpp = scrn->bitsPerPixel / 8;
    if (!pixels || front->pitch % cpp) goto unused;

    /* No old scanout BO may be freed while the original 2D engine still
     * references it. The checked port's status wait must be supervised. */
    if (!via->NoAccel) {
        xddx_wait_begin();
        viaAccelSync(scrn);
        if (!healthy()) goto unused;
        /* The upstream function is void and can leave at MAXLOOP. A
         * non-faulted return alone is not an idle proof. Check its exact
         * chipset-specific predicate again before publishing any new BO. */
        CARD32 status = MMIO_IN32(via->MapBase, VIA_REG_STATUS);
        CARD32 busy = VIA_CMD_RGTR_BUSY | VIA_2D_ENG_BUSY | VIA_3D_ENG_BUSY;
        Bool queue_required = TRUE;
        switch (via->Chipset) {
        case VIA_VX800: case VIA_VX855: case VIA_VX900:
            busy = VIA_CMD_RGTR_BUSY_H5 | VIA_2D_ENG_BUSY_H5 | VIA_3D_ENG_BUSY_H5;
            queue_required = FALSE;
            break;
        case VIA_P4M890: case VIA_K8M890: case VIA_P4M900:
            queue_required = FALSE;
            break;
        }
        if (!healthy()) goto unused;
        if ((status & busy) || (queue_required && !(status & VIA_VR_QUEUE_EMPTY))) {
            xddx_current->fault = "engine_timeout";
            xddx_current->engine_timeouts++;
            via->accel_quarantined = TRUE;
            goto unused;
        }
    }

    PixmapRec saved_pixmap = *pixmap;
    DevUnion saved_private = scrn->pixmapPrivate;
    int old_width = scrn->virtualX, old_height = scrn->virtualY;
    int old_pitch = scrn->displayWidth, old_bpl = via->Bpl;
    short old_screen_width = screen->width, old_screen_height = screen->height;
    struct buffer_object *old_front = via->drmmode.front_bo;

    if (!screen->ModifyPixmapHeader(pixmap, width, height, -1, -1, front->pitch, pixels)) {
        *pixmap = saved_pixmap; /* even a callback that partially changed it */
        goto unused;
    }
    scrn->virtualX = width;
    scrn->virtualY = height;
    scrn->displayWidth = front->pitch / cpp;
    via->Bpl = front->pitch;
    via->drmmode.front_bo = front;
    scrn->pixmapPrivate.ptr = pixmap->devPrivate.ptr;
    screen->width = width;
    screen->height = height;

    for (int i = 0; i < config->num_crtc; i++) {
        xf86CrtcPtr crtc = config->crtc[i];
        if (!xf86CrtcInUse(crtc)) continue;
        attempted = i; /* a failed mode may already have touched scanout */
        if (!xf86CrtcSetMode(crtc, &crtc->desiredMode, crtc->desiredRotation,
                             crtc->desiredX, crtc->desiredY) || !healthy())
            goto restore;
    }
    drm_bo_free(scrn, old_front);
    return TRUE;

restore:
    via->drmmode.front_bo = old_front;
    scrn->virtualX = old_width;
    scrn->virtualY = old_height;
    scrn->displayWidth = old_pitch;
    via->Bpl = old_bpl;
    screen->width = old_screen_width;
    screen->height = old_screen_height;
    *pixmap = saved_pixmap;
    scrn->pixmapPrivate = saved_private;
    Bool restored = healthy();
    for (int i = 0; restored && i <= attempted; i++) {
        xf86CrtcPtr crtc = config->crtc[i];
        if (!xf86CrtcInUse(crtc)) continue;
        restored = xf86CrtcSetMode(crtc, &crtc->desiredMode, crtc->desiredRotation,
                                   crtc->desiredX, crtc->desiredY) && healthy();
    }
    if (!restored) {
        /* Scanout may still read front. Do not unmap, free or reuse it.
         * Admission requires an owner recovery transaction for this case. */
        via->resize_retained_bo = front;
        if (healthy()) xddx_current->fault = "openchrome_resize_restore_failed";
        return FALSE;
    }
unused:
    drm_bo_free(scrn, front);
    return FALSE;
}
