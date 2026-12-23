/* Generated from complete pinned OpenChrome 0.6.0 functions. */

#define NXS_LL_MODE_DECODER_SLICE 0x01

#define NXS_LL_MODE_DECODER_IDLE 0x02

#define NXS_LL_VIDEO_TIMEDOUT 0x00000020

#define NXS_LL_DECODER_TIMEDOUT 0x00000001

#define NXS_VIA_SLICEBUSYMASK 0x00000200

#define NXS_VIA_SLICEIDLEVAL 0x00000200

#define NXS_VIA_BUSYMASK 0x00000207

#define NXS_VIA_IDLEVAL 0x00000204

#define NXS_HQV_CONTROL 0x3D0

#define NXS_REG_HQV1_INDEX 0x00001000

#define NXS_HQV_SW_FLIP 0x00000010

#define NXS_HQV_SUBPIC_FLIP 0x00008000

#define NXS_VIA_SYNCWAITTIMEOUT 50000      /* Might be a bit conservative */

#define NXS_VIA_XVMC_DECODERTIMEOUT 50000  /*(microseconds) */


typedef struct { VIAPtr via; unsigned errors; Bool dead; } NativeXvMCSync;
struct via_xvmc_wait { NativeXvMCSync *xl; uint64_t start, last; unsigned stalled; };
/* Upstream's time budget alone decides a timeout: the check returns FALSE
 * once timeDiff exceeds it, and the original recheck then reports only a
 * still-busy engine (an idle seen late is success, as upstream). Separate
 * from that budget, an unready owner, a frozen clock (NXS_STALLED_POLLS
 * reads without any clock progress, when no budget can be measured) or the
 * server's whole engine bound (XDDX_ENGINE_BUDGET_US, ten times upstream's)
 * is a fault: errors latch and later reads answer the value that ends the
 * original loop, as xddx poll_supervise does. Such an answer is never stop
 * proof, because errors are already set (review r1 finding 3). */
#define NXS_STALLED_POLLS 50000u
static Bool viaNativeXvMCWaitBegin(struct via_xvmc_wait *w, NativeXvMCSync *xl)
{
    if (!viaNativeVideoReady(xl->via)) return FALSE;
    w->xl=xl; w->start=w->last=xddx_current->sv->now_us(xddx_current->sv->ctx); w->stalled=0;
    xddx_wait_begin();
    return TRUE;
}
static Bool viaNativeXvMCWaitCheck(struct via_xvmc_wait *w, unsigned budget, unsigned error)
{
    const struct xddx_services *sv=xddx_current->sv;
    uint64_t now=sv->now_us(sv->ctx);
    if (now != w->last) { w->last=now; w->stalled=0; }
    if (!viaNativeVideoReady(w->xl->via) || ++w->stalled >= NXS_STALLED_POLLS ||
        now-w->start >= XDDX_ENGINE_BUDGET_US) {
        w->xl->errors |= error; w->xl->dead=TRUE;
        return FALSE;
    }
    return now-w->start <= budget;
}
#define NXS_MPEGIN(xl,reg) ((xl)->dead ? NXS_VIA_IDLEVAL : MMIO_IN32((xl)->via->MapBase, 0xc00 + (reg)))
#define NXS_VIDIN(xl,reg) ((xl)->dead ? 0u : MMIO_IN32((xl)->via->MapBase, (reg)))


static CARD32
NXS_viaMpegGetStatus(NativeXvMCSync * xl)
{
    return NXS_MPEGIN(xl, 0x54);
}

static int
NXS_viaMpegIsBusy(NativeXvMCSync * xl, CARD32 mask, CARD32 idle)
{
    CARD32 tmp = NXS_viaMpegGetStatus(xl);

    /*
     * Error detected.
     * FIXME: Are errors really shown when error concealment is on?
     */

    if (tmp & 0x70)
        return 0;

    return (tmp & mask) != idle;
}

static void
NXS_syncVideo(NativeXvMCSync * xl, unsigned int doSleep)
{
    /*
     * Wait for HQV completion. Nothing strange here. We assume that the HQV
     * Handles syncing to the V1 / V3 engines by itself. It should be safe to
     * always wait for SUBPIC_FLIP completion although subpictures are not
     * always used.
     */

    struct via_xvmc_wait wait;

    (void)doSleep; /* synchronous checked native polling */
    if (!viaNativeXvMCWaitBegin(&wait, xl)) { xl->errors |= NXS_LL_VIDEO_TIMEDOUT; return; }
    while (NXS_VIDIN(xl, NXS_HQV_CONTROL) & (NXS_HQV_SW_FLIP | NXS_HQV_SUBPIC_FLIP)) {
        if (!viaNativeXvMCWaitCheck(&wait, NXS_VIA_SYNCWAITTIMEOUT, NXS_LL_VIDEO_TIMEDOUT)) {
            if (NXS_VIDIN(xl, NXS_HQV_CONTROL) & (NXS_HQV_SW_FLIP | NXS_HQV_SUBPIC_FLIP)) {
                xl->errors |= NXS_LL_VIDEO_TIMEDOUT;
                break;
            }
        }

    }
}

static void
NXS_syncVideoPro(NativeXvMCSync * xl, unsigned int doSleep)
{
    /*
     * Wait for HQV completion. Nothing strange here. We assume that the HQV
     * Handles syncing to the V1 / V3 engines by itself. It should be safe to
     * always wait for SUBPIC_FLIP completion although subpictures are not
     * always used.
     */

    struct via_xvmc_wait wait;

    int proReg = NXS_REG_HQV1_INDEX;

    (void)doSleep; /* synchronous checked native polling */
    if (!viaNativeXvMCWaitBegin(&wait, xl)) { xl->errors |= NXS_LL_VIDEO_TIMEDOUT; return; }
    while ((NXS_VIDIN(xl,
                NXS_HQV_CONTROL | proReg) & (NXS_HQV_SW_FLIP | NXS_HQV_SUBPIC_FLIP))) {
        if (!viaNativeXvMCWaitCheck(&wait, NXS_VIA_SYNCWAITTIMEOUT, NXS_LL_VIDEO_TIMEDOUT)) {
            if ((NXS_VIDIN(xl,
                        NXS_HQV_CONTROL | proReg) & (NXS_HQV_SW_FLIP |
                        NXS_HQV_SUBPIC_FLIP))) {
                xl->errors |= NXS_LL_VIDEO_TIMEDOUT;
                break;
            }
        }

    }
}

static void
NXS_syncMpeg(NativeXvMCSync * xl, unsigned int mode, unsigned int doSleep)
{
    /*
     * Ideally, we'd like to have an interrupt wait here, but from information from VIA
     * at least the MPEG completion interrupt is broken on the CLE266, which was
     * discovered during validation of the chip.
     */

    struct via_xvmc_wait wait;
    CARD32 busyMask = 0;
    CARD32 idleVal = 0;
    CARD32 ret;

    (void)doSleep; /* synchronous checked native polling */
    if (!viaNativeXvMCWaitBegin(&wait, xl)) { xl->errors |= NXS_LL_DECODER_TIMEDOUT; return; }
    if (mode & NXS_LL_MODE_DECODER_SLICE) {
        busyMask = NXS_VIA_SLICEBUSYMASK;
        idleVal = NXS_VIA_SLICEIDLEVAL;
    }
    if (mode & NXS_LL_MODE_DECODER_IDLE) {
        busyMask |= NXS_VIA_BUSYMASK;
        idleVal = NXS_VIA_IDLEVAL;
    }
    while (NXS_viaMpegIsBusy(xl, busyMask, idleVal)) {
        if (!viaNativeXvMCWaitCheck(&wait, NXS_VIA_XVMC_DECODERTIMEOUT, NXS_LL_DECODER_TIMEDOUT)) {
            if (NXS_viaMpegIsBusy(xl, busyMask, idleVal)) {
                xl->errors |= NXS_LL_DECODER_TIMEDOUT;
            }
            break;
        }

    }

    ret = NXS_viaMpegGetStatus(xl);
    if (ret & 0x70) {
        xl->errors |= ((ret & 0x70) >> 3);
    }
    return;
}


static Bool viaNativeXvMCIdle(VIAPtr via)
{
    NativeXvMCSync sync={via,0,FALSE};
    NXS_syncMpeg(&sync,NXS_LL_MODE_DECODER_IDLE,0);
    if (!sync.errors && viaNativeVideoReady(via)) {
        if (via->ChipId == PCI_CHIP_VT3259 || via->ChipId == PCI_CHIP_VT3364)
            NXS_syncVideoPro(&sync,0);
        else NXS_syncVideo(&sync,0);
    }
    if (sync.errors || !viaNativeVideoReady(via)) {
        via->native_vt_failed=TRUE;
        return viaNativeVideoFail(via,"openchrome_xvmc_storage_busy");
    }
    return TRUE;
}
Bool viaNativeXvMCQuiesce(ScrnInfoPtr scrn)
{
    VIAPtr via=scrn ? VIAPTR(scrn) : NULL;
    if (!via || !viaNativeVideoReady(via)) return FALSE;
    /* No decoder context means no decoder workload. Live contexts retain
     * their original MPEG and normal/Pro HQV completion predicates. */
    return !via->xvmc.nContexts || viaNativeXvMCIdle(via);
}


#undef NXS_LL_MODE_DECODER_SLICE

#undef NXS_LL_MODE_DECODER_IDLE

#undef NXS_LL_VIDEO_TIMEDOUT

#undef NXS_LL_DECODER_TIMEDOUT

#undef NXS_VIA_SLICEBUSYMASK

#undef NXS_VIA_SLICEIDLEVAL

#undef NXS_VIA_BUSYMASK

#undef NXS_VIA_IDLEVAL

#undef NXS_HQV_CONTROL

#undef NXS_REG_HQV1_INDEX

#undef NXS_HQV_SW_FLIP

#undef NXS_HQV_SUBPIC_FLIP

#undef NXS_VIA_SYNCWAITTIMEOUT

#undef NXS_VIA_XVMC_DECODERTIMEOUT

#undef NXS_MPEGIN

#undef NXS_VIDIN
