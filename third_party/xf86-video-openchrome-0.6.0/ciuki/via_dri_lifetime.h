/* Checked lifetime around the complete release DRI offscreen transaction.
 * No device sequence or successful missing provider. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_DRI_LIFETIME_H
#define CIUKI_VIA_DRI_LIFETIME_H
#include "xddx.h"
#include "via_screen.h"
#include <limits.h>

struct via_dri_transfer { uint64_t started; unsigned attempts; };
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
