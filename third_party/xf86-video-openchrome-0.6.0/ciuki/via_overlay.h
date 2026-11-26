/* Checked transport for the release's overlay waits/register buffer.
 * Register values and predicates come from via_xv_overlay.c 0.6.0.
 * Included only by that generated compilation unit. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VIA_OVERLAY_H
#define CIUKI_VIA_OVERLAY_H
static Bool viaWaitVideoCommandFire(VIAPtr pVia)
{
    return viaNativeVideoWait(pVia, V_COMPOSE_MODE,
        V1_COMMAND_FIRE | V3_COMMAND_FIRE, 0, 0, 50000, FALSE);
}

static unsigned viaHQVOffset(VIAPtr pVia)
{
    return pVia->ChipId == PCI_CHIP_VT3259 &&
        !(pVia->swov.gdwVideoFlagSW & VIDEO_1_INUSE) ? PRO_HQV1_OFFSET : 0;
}

static Bool viaWaitHQVFlip(VIAPtr pVia)
{
    CARD32 mask = pVia->VideoEngine == VIDEO_ENGINE_CME ? HQV_SUBPIC_FLIP : HQV_FLIP_STATUS;
    return viaNativeVideoWait(pVia, HQV_CONTROL + viaHQVOffset(pVia), mask,
        pVia->VideoEngine == VIDEO_ENGINE_CME ? 0 : HQV_FLIP_STATUS, 0, 50000, FALSE);
}

static Bool viaWaitHQVFlipClear(VIAPtr pVia, unsigned long data)
{
    if (!viaNativeVideoReady(pVia)) return FALSE;
    VIASETREG(HQV_CONTROL, data);
    return viaNativeVideoWait(pVia, HQV_CONTROL, HQV_FLIP_STATUS, 0,
        HQV_FLIP_STATUS, 50000, FALSE);
}

static Bool viaWaitVBI(VIAPtr pVia)
{
    return viaNativeVideoWait(pVia, V_FLAGS, VBI_STATUS, 0, 0, 50000, FALSE);
}

static Bool viaWaitHQVDone(VIAPtr pVia)
{
    if (!viaNativeVideoReady(pVia)) return FALSE;
    return !pVia->swov.MPEG_ON || viaNativeVideoWait(pVia,
        HQV_CONTROL + viaHQVOffset(pVia), HQV_SW_FLIP, 0, 0, 50000, FALSE);
}

static Bool viaWaitVideoStopped(VIAPtr pVia, CARD32 flags)
{
    if (!viaWaitVideoCommandFire(pVia)) return FALSE;
    if (!(flags & VIDEO_HQV_INUSE)) return TRUE;
    CARD32 mask = HQV_IDLE | HQV_SW_FLIP;
    if (pVia->VideoEngine == VIDEO_ENGINE_CME) mask |= HQV_SUBPIC_FLIP;
    return viaNativeVideoWait(pVia, HQV_CONTROL + viaHQVOffset(pVia),
        mask, HQV_IDLE, 0, 50000, FALSE);
}

static Bool FlushVidRegBuffer(VIAPtr pVia)
{
    if (!viaNativeVideoReady(pVia)) return FALSE;
    /* Cursor counts CARD32 entries, two per register. The release allocates
     * 100 pairs but flushes at 100 words; preserve that flush threshold. */
    if (!pVia->VidRegBuffer || (pVia->VidRegCursor & 1) ||
        pVia->VidRegCursor > VIDREG_BUFFER_SIZE)
        return viaNativeVideoFail(pVia, "openchrome_video_buffer_invalid");
    if (!viaWaitVideoCommandFire(pVia)) return FALSE;
    for (unsigned i = 0; i < pVia->VidRegCursor; i += 2) {
        VIASETREG(pVia->VidRegBuffer[i], pVia->VidRegBuffer[i + 1]);
        if (!viaNativeVideoReady(pVia)) return FALSE;
    }
    /* Preserve the release's cursor semantics: only Reset starts a new list. */
    return TRUE;
}

static Bool ResetVidRegBuffer(VIAPtr pVia)
{
    if (!viaNativeVideoReady(pVia)) return FALSE;
    if (!pVia->VidRegBuffer) {
        pVia->VidRegBuffer = xcalloc(VIDREG_BUFFER_SIZE, sizeof(CARD32) * 2);
        if (!pVia->VidRegBuffer)
            return viaNativeVideoFail(pVia, "openchrome_video_buffer_alloc_failed");
    }
    pVia->VidRegCursor = 0;
    return TRUE;
}

static void SaveVideoRegister(VIAPtr pVia, CARD32 index, CARD32 data)
{
    if (!viaNativeVideoReady(pVia)) return;
    if (!pVia->VidRegBuffer || (pVia->VidRegCursor & 1) ||
        pVia->VidRegCursor > VIDREG_BUFFER_SIZE) {
        viaNativeVideoFail(pVia, "openchrome_video_buffer_invalid");
        return;
    }
    if (pVia->VidRegCursor == VIDREG_BUFFER_SIZE &&
        (!FlushVidRegBuffer(pVia) || !ResetVidRegBuffer(pVia))) return;
    pVia->VidRegBuffer[pVia->VidRegCursor++] = index;
    pVia->VidRegBuffer[pVia->VidRegCursor++] = data;
}
#endif
