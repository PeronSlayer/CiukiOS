/* Checked completion of the release's EXA engine and sync-BO predicates.
 * Private platform glue; no new register programming. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_ACCEL_H
#define CIUKI_VIA_ACCEL_H
#include "xddx.h"

static Bool viaNativeAccelFail(VIAPtr via, const char *reason)
{
    if (via) via->accel_quarantined = TRUE;
    if (xddx_current && !xddx_current->fault) xddx_current->fault = reason;
    return FALSE;
}

static Bool viaNativeAccelReady(VIAPtr via)
{
    if (!via || !xddx_current || xddx_current->fault)
        return viaNativeAccelFail(via, "openchrome_accel_fault");
    if (via->resize_retained_bo || (!xddx_current->recovering &&
        (via->accel_quarantined || via->xv_surface_quarantined || via->native_vt_failed)))
        return viaNativeAccelFail(via, "openchrome_accel_quarantined");
    if ((xddx_current->state == XDDX_AWAY && !via->native_vt_entering) ||
        xddx_current->state == XDDX_BORROWED_3D)
        return FALSE;
    if (!via->MapBase || !xddx_current->driver || !xddx_current->sv || !xddx_current->sv->now_us ||
        !xddx_current->sv->physical_read || !xddx_current->sv->physical_write)
        return viaNativeAccelFail(via, "openchrome_accel_transport_missing");
    return TRUE;
}

static Bool viaNativeAccelTimeout(VIAPtr via)
{
    xddx_current->engine_timeouts++;
    return viaNativeAccelFail(via, "engine_timeout");
}

static Bool viaNativeAccelIdle(ScrnInfoPtr scrn, Bool include_3d)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    if (!viaNativeAccelReady(via)) return FALSE;
    const struct xddx_services *sv = xddx_current->sv;
    CARD32 busy = VIA_CMD_RGTR_BUSY | VIA_2D_ENG_BUSY;
    Bool queue_done = FALSE;
    if (include_3d) busy |= VIA_3D_ENG_BUSY;
    switch (via->Chipset) {
    case VIA_VX800: case VIA_VX855: case VIA_VX900:
        busy = VIA_CMD_RGTR_BUSY_H5 | VIA_2D_ENG_BUSY_H5;
        if (include_3d) busy |= VIA_3D_ENG_BUSY_H5;
        queue_done = TRUE;
        break;
    case VIA_P4M890: case VIA_K8M890: case VIA_P4M900:
        queue_done = TRUE;
        break;
    }
    uint64_t start = sv->now_us(sv->ctx);
    mem_barrier();
    xddx_wait_begin();
    /* Keep the release's queue-then-busy read order. The extra supervisor
     * bound also terminates with a stalled clock and an unlisted wait. */
    for (unsigned i = 0; i < MAXLOOP && i < 1000000u; i++) {
        CARD32 status = MMIO_IN32(via->MapBase, VIA_REG_STATUS);
        if (!viaNativeAccelReady(via)) return FALSE;
        if (sv->now_us(sv->ctx) - start >= XDDX_ENGINE_BUDGET_US) break;
        if (!queue_done) {
            if (status & VIA_VR_QUEUE_EMPTY) queue_done = TRUE;
        } else if (!(status & busy)) return TRUE;
    }
    return viaNativeAccelTimeout(via);
}

static Bool viaNativeAccelWaitMarker(ScrnInfoPtr scrn, CARD32 marker)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    if (!viaNativeAccelReady(via)) return FALSE;
    if (!via->agpDMA) return viaNativeAccelIdle(scrn, TRUE);
    struct buffer_object *bo = via->exa_sync_bo;
    if (!bo || !bo->ptr || bo->ptr != via->markerBuf || bo->size < sizeof(CARD32) ||
        ((uintptr_t)via->markerBuf & (sizeof(CARD32) - 1)))
        return viaNativeAccelFail(via, "openchrome_marker_storage_missing");
    const struct xddx_services *sv = xddx_current->sv;
    uint64_t start = sv->now_us(sv->ctx);
    for (unsigned i = 0; i < 1000000u; i++) {
        if (!viaNativeAccelReady(via)) return FALSE;
        if (sv->now_us(sv->ctx) - start >= XDDX_ENGINE_BUDGET_US) break;
        /* Preserve the release's unsigned rollover comparison and cached
         * completion rule; each incomplete observation reloads the BO. */
        if ((CARD32)(via->lastMarkerRead - marker) <= (1u << 24)) return TRUE;
        mem_barrier();
        via->lastMarkerRead = *(volatile CARD32 *)via->markerBuf;
    }
    return viaNativeAccelTimeout(via);
}

static Bool viaNativePCIValid(ViaCommandBuffer *cb)
{
    if (!cb->buf || cb->pos > cb->bufSize) return FALSE;
    unsigned i = 0;
    while (i < cb->pos) {
        CARD32 word = cb->buf[i++];
        if (word == HALCYON_HEADER2) {
            if (i == cb->pos) return FALSE;
            CARD32 selector = cb->buf[i++];
            /* Vertex data deliberately does not interpret apparent headers. */
            if (selector == HC_ParaType_CmdVdata) return TRUE;
            while (i < cb->pos && cb->buf[i] != HALCYON_HEADER2 &&
                   (cb->buf[i] & HALCYON_HEADER1MASK) != HALCYON_HEADER1) i++;
        } else if ((word & HALCYON_HEADER1MASK) == HALCYON_HEADER1) {
            if (i == cb->pos) return FALSE;
            i++; /* The value may have any bit pattern, including a header. */
        } else return FALSE;
    }
    return TRUE;
}

static void viaNativeFlushPCI(ViaCommandBuffer *cb)
{
    VIAPtr via = cb && cb->pScrn ? VIAPTR(cb->pScrn) : NULL;
    if (!viaNativeAccelReady(via)) goto failed;
    if (!viaNativePCIValid(cb)) {
        viaNativeAccelFail(via, "openchrome_pci_packet_invalid");
        goto failed;
    }
    CARD32 offset = 0;
    unsigned i = 0;
    while (i < cb->pos) {
        if (cb->buf[i] == HALCYON_HEADER2) {
            CARD32 selector = cb->buf[++i];
            i++;
            MMIO_OUT32(via->MapBase, VIA_REG_TRANSET, selector);
            if (!viaNativeAccelReady(via)) goto failed;
            while (i < cb->pos) {
                if (selector != HC_ParaType_CmdVdata &&
                    (cb->buf[i] == HALCYON_HEADER2 ||
                     (cb->buf[i] & HALCYON_HEADER1MASK) == HALCYON_HEADER1)) break;
                MMIO_OUT32(via->MapBase, VIA_REG_TRANSPACE, cb->buf[i++]);
                if (!viaNativeAccelReady(via)) goto failed;
            }
        } else {
            /* Keep the original wait positions, including a subsequent
             * wait when the preceding header-1 write targeted offset zero. */
            if (!offset && !viaNativeAccelIdle(cb->pScrn, FALSE)) goto failed;
            offset = (cb->buf[i++] & 0x0fffffffu) << 2;
            MMIO_OUT32(via->MapBase, offset, cb->buf[i++]);
            if (!viaNativeAccelReady(via)) goto failed;
        }
    }
failed:
    /* Never replay a partially published batch. Keep the CPU allocation
     * and all engine BOs until qualified owner recovery; a latched fault
     * makes the synchronous drawing entry point return failure. */
    if (cb) {
        cb->pos = 0;
        cb->mode = 0;
        cb->has3dState = FALSE;
    }
}
#endif
