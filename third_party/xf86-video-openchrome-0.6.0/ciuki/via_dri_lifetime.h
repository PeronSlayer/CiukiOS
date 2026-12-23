/* Checked lifetime around the complete release DRI offscreen transaction.
 * No device sequence or successful missing provider. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_DRI_LIFETIME_H
#define CIUKI_VIA_DRI_LIFETIME_H
#include "xddx.h"
#include "via_screen.h"
#include <limits.h>

struct via_dri_transfer { uint64_t started; unsigned attempts; };
/* viaDRIFBMemcpy: a DMA_BLIT submission was refused before Linux queued it
 * (every earlier chunk synced). Positive, so no errno is mistaken for it. */
#define VIA_DRI_BLIT_REFUSED 1
static void viaNativeDRIFail(VIAPtr via, const char *reason)
{
    if (via) via->native_vt_failed = TRUE;
#ifndef CIUKI_VIA_DRI_MASTER
    if (xddx_current && !xddx_current->fault) xddx_current->fault = reason;
#else
    /* The existing minimal master owns no X server instance. Its actual
     * libdrm callback captures the error in master.error; do not bind that
     * object to another library's private xddx_current. */
    (void)reason;
#endif
}
static void *viaNativeDRISnapshotAlloc(VIAPtr via, size_t bytes)
{
    const struct xddx_services *sv = xddx_current ? xddx_current->sv : NULL;
    Bool dma = via->drmVerMajor == 2 && via->drmVerMinor >= 8 &&
        !(xddx_current && xddx_current->retiring_failed);
    if (dma && (!sv || !sv->dma_alloc || !sv->dma_free)) {
        viaNativeDRIFail(via, "openchrome_dri_dma_backing_missing");
        return NULL;
    }
    void *p = dma ? sv->dma_alloc(sv->ctx, bytes) : malloc(bytes);
    if (p) {
        via->native_dri_snapshot_dma = dma;
        via->native_dri_snapshot_allocation = bytes;
    }
    return p;
}
static Bool viaNativeDRISnapshotFree(VIAPtr via)
{
    if (!via->driOffScreenSave || !via->native_dri_snapshot_allocation) return FALSE;
    if (via->native_dri_snapshot_dma) {
        const struct xddx_services *sv = xddx_current ? xddx_current->sv : NULL;
        if (!sv || !sv->dma_free || sv->dma_free(sv->ctx, via->driOffScreenSave,
                                               via->native_dri_snapshot_allocation)) {
            viaNativeDRIFail(via, "openchrome_dri_dma_release_failed");
            return FALSE;
        }
    } else free(via->driOffScreenSave);
    via->native_dri_snapshot_allocation = 0;
    via->native_dri_snapshot_dma = FALSE;
    return TRUE;
}
static Bool viaNativeDRIOffscreenReady(ScrnInfoPtr scrn)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    if (!via || !viaNativeScreenReady(scrn)) return FALSE;
    struct buffer_object *bo = via->driOffScreenMem;
    if (!bo || !bo->size || bo->size > UINT32_MAX - 16u ||
        bo->offset > UINT32_MAX - bo->size) {
        viaNativeDRIFail(via, "openchrome_dri_offscreen_extent");
        return FALSE;
    }
    return TRUE;
}
static Bool viaNativeDRITransferBegin(struct via_dri_transfer *transfer)
{
    if (!xddx_current || xddx_current->fault || !xddx_current->sv ||
        !xddx_current->sv->now_us) return FALSE;
    *transfer = (struct via_dri_transfer){xddx_current->sv->now_us(xddx_current->sv->ctx), 0};
    return TRUE;
}
static Bool viaNativeDRITransferTimeout(void)
{
    xddx_current->engine_timeouts++;
    if (!xddx_current->fault) xddx_current->fault = "openchrome_dri_transfer_timeout";
    return FALSE;
}
static Bool viaNativeDRITransferCheck(struct via_dri_transfer *transfer)
{
    const struct xddx_services *sv = xddx_current->sv;
    if (xddx_current->fault) return FALSE;
    if (sv->now_us(sv->ctx) - transfer->started < XDDX_ENGINE_BUDGET_US) return TRUE;
    return viaNativeDRITransferTimeout();
}
static Bool viaNativeDRITransferRetry(struct via_dri_transfer *transfer)
{
    if (++transfer->attempts < 4096u) return viaNativeDRITransferCheck(transfer);
    return viaNativeDRITransferTimeout();
}
#endif
