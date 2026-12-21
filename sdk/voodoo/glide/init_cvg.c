/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: the init and PCI library entry points Glide3x cvg
 * (Voodoo2) calls, replaced by the CiukiOS glue (recipe.py REPLACED). The
 * upstream implementations (cvg/init: sst1init.c, util.c, video.c, info.c,
 * dac.c, gamma.c, sli.c; swlibs/newpci/pcilib) program PCI configuration,
 * clocks, the DAC, video timing and the pass-through relay of the board;
 * on CiukiOS the kernel owner performs those sequences
 * (src/kernel/drivers/video/voodoo/voodoo_hw.c) and these functions send
 * the private requests (docs/design/f7-family-3dfx-voodoo.md, "2. Seam,
 * verifier and replayer"):
 *   sst1InitMapBoard, sst1InitRegisters, sst1InitGetDeviceInfo  QUERY
 *   sst1InitVideoBuffers                                        OPEN
 *   sst1InitVgaPassCtrl                                         RELAY
 *   sst1InitGamma, sst1InitGammaRGB, sst1InitGammaTable          GAMMA
 *   sst1InitIdle                                                IDLE
 *   sst1InitShutdown                                            CLOSE
 *   sst1InitCmdFifo                                             the glue's ring (fifo_start, fifo_bytes of OPEN)
 *   sst1InitLfbLock/Unlock, sst1InitCaching                     nothing (the kernel brackets LFB records and
 *                                                               owns the MTRRs)
 *   sst1InitAllocBuffers                                       ALLOC_BUFFERS
 *   sst1InitSli                                                fails without a paired binding
 * Line references are to the vendored cvg/init sources. */
/* Glide's own units define FX_DLL_DEFINITION before fxdll.h (FX_CSTYLE,
 * the convention of the functions they define); on the Linux build the
 * macros are empty either way, on the game DLLs' (platform_dll.h) __stdcall. */
#define FX_DLL_DEFINITION 1
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <3dfx.h>
#include <fxdll.h>
#include <glide.h>
#include "fxglide.h"
#include "fxpci.h"
#include "glue_internal.h"

/* ---- PCI library (swlibs/newpci/pcilib/fxpci.c) ----------------------- */
FxBool pciOpen(void) { return FXTRUE; }
FxBool pciClose(void) { return FXTRUE; }
FxU32 pciGetErrorCode(void) { return PCI_ERR_NOERR; }
const char *pciGetErrorString(void) { return "no error"; }
/* The board's BAR0 belongs to the kernel; the window stays the module's. */
void pciUnmapPhysical(unsigned long linear_addr, FxU32 length) { (void)linear_addr; (void)length; }
FxBool pciSetPassThroughBase(FxU32 *base, FxU32 length) { (void)base; (void)length; return FXTRUE; }
/* fxpci.c:832 (a debugging aid: Glide2x cvg grHints GR_HINT_LFB_WRITE/
 * LFB_PROTECT, diglide.c:315-340, make the command-FIFO or LFB range of the
 * mapping read-only). The board window's ring and LFB pages are the glue's
 * memory; their protection is not changed. */
FxBool pciLinearRangeSetPermission(const unsigned long base, const FxU32 length, const FxBool writable)
{
    (void)base; (void)length; (void)writable;
    return FXTRUE;
}

/* cvg/init/sst1init.h:62 GETENV: parse.c sst1InitGetenv (:1100-1145), the
 * environment, then the Voodoo2 control panel's registry keys (glue.c
 * cm_voodoo_glide_getenv). Every GETENV of the cvg glide3/src units comes
 * here (fxglide.h:473 includes sst1init.h). */
char *sst1InitGetenv(char *name) { return (char *)cm_voodoo_glide_getenv(name); }

/* ---- board ---------------------------------------------------------------- */
FxU32 *sst1InitMapBoard(FxU32 board)
{
    if (cm_voodoo_glide_board() || board > (cm_voodoo_glide_info()->sli ? 1u : 0u)) return NULL;
    return (FxU32 *)(void *)(cm_voodoo_glide_window() + board * CM_VOODOO_GLIDE_BOARD_BYTES);
}
FxU32 sst1InitNumBoardsInSystem(void) { return cm_voodoo_glide_board() ? 0 : cm_voodoo_glide_info()->sli ? 2 : 1; }
/* sst1InitRegisters (sst1init.c:421-747) is the kernel's bring-up, done at
 * the first QUERY of a process (cm_voodoo_glide_board). */
static int board_index(const void *base)
{
    if (base == cm_voodoo_glide_window()) return 0;
    if (cm_voodoo_glide_info()->sli && base == cm_voodoo_glide_window() + CM_VOODOO_GLIDE_BOARD_BYTES) return 1;
    return -1;
}
FxBool sst1InitRegisters(FxU32 *base) { return !cm_voodoo_glide_board() && board_index(base) >= 0; }
FxBool sst1InitCaching(FxU32 *base, FxBool enable) { (void)base; (void)enable; return FXTRUE; }

FxBool sst1InitGetDeviceInfo(FxU32 *base, sst1DeviceInfoStruct *d)
{
    if (!base || !d || cm_voodoo_glide_board() || board_index(base) < 0) return FXFALSE;
    const struct cm_voodoo_info *i = cm_voodoo_glide_info();
    int peer = board_index(base);
    memset(d, 0, sizeof(*d));
    d->size = sizeof(*d);
    d->virtAddr[0] = (void *)base;
    d->vendorID = 0x121a;
    d->deviceID = i->device;
    /* info.c sst1InitFillDeviceInfo: a Voodoo2 reports FBI revision 4 once
     * the init code has identified it (gpci.c _grSstDetectResources
     * requires >= 4). */
    d->fbiRevision = 4;
    d->tmuRevision = 4;
    d->fbiMemSize = peer ? i->peer_fbi_mb : i->fbi_mb;
    d->numberTmus = peer ? i->peer_tmus : i->tmus;
    d->tmuMemSize[0] = peer ? i->peer_tmu_mb[0] : i->tmu_mb[0];
    d->tmuMemSize[1] = d->numberTmus > 1 ? (peer ? i->peer_tmu_mb[1] : i->tmu_mb[1]) : 0;
    d->sliDetected = d->sliPaired = i->sli;
    d->fbiVideoWidth = i->width;
    d->fbiVideoHeight = i->height;
    d->fbiVideoRefresh = i->refresh;
    d->fbiVideoColBuffs = i->ncol;
    d->fbiVideoAuxBuffs = i->naux;
    d->fbiVideoMemOffset = i->mem_offset;
    /* gsst.c sizes grBufferClear's SGRAM fill from the original tilesInX.
     * The kernel reports it directly: SLI's packed spacing cannot be used
     * to infer the original logical tile count. */
    if (i->height) d->fbiVideoTilesInX = i->tiles_x;
    d->fbiVideo16BPP = 1;
    d->fbiVideoDacType = peer ? i->peer_dac : i->dac;
    d->fbiCmdFifoEn = cm_voodoo_glide_opened;
    /* OPEN normalizes the physical monitor-bearing master to logical
     * zero, before any client command. Report actual original sensing;
     * an unknown/pre-video measurement is never invented as present. */
    d->monitorDetected = (peer ? i->peer_monitor : i->monitor) > 0;
    return FXTRUE;
}

/* ---- video ---------------------------------------------------------------- */
/* The complete original kernel caller selects and mutates timings. Pass
 * untouched Glide ordinals and every field of a supplied alternate. */
FxBool sst1InitVideoBuffers(FxU32 *base, GrScreenResolution_t res, GrScreenRefresh_t refresh, FxU32 ncol,
                            FxU32 naux, sst1VideoTimingStruct *timing, FxBool switch_pass_thru)
{
    (void)switch_pass_thru; /* the presenter's lease decides the relay */
    if (board_index(base) < 0) return FXFALSE;
    struct cm_voodoo_timing copy = {0};
    if (timing) {
        copy = (struct cm_voodoo_timing){
            .mem_offset=timing->memOffset, .tiles_x=timing->tilesInX,
            .hsync_on=timing->hSyncOn, .hsync_off=timing->hSyncOff,
            .vsync_on=timing->vSyncOn, .vsync_off=timing->vSyncOff,
            .hback=timing->hBackPorch, .vback=timing->vBackPorch,
            .width=timing->xDimension, .height=timing->yDimension, .refresh=timing->refreshRate,
            .misc=timing->miscCtrl, .vfifo=timing->vFifoThreshold,
            .ok16=timing->video16BPPIsOK, .ok24=timing->video24BPPIsOK};
        memcpy(&copy.clock16_bits, &timing->clkFreq16bpp, sizeof(copy.clock16_bits));
        memcpy(&copy.clock24_bits, &timing->clkFreq24bpp, sizeof(copy.clock24_bits));
    }
    if (board_index(base) == 1)
        return cm_voodoo_glide_video_peer((uint32_t)res, (uint32_t)refresh, ncol, naux, timing ? &copy : NULL) ? FXFALSE : FXTRUE;
    if (cm_voodoo_glide_opened) cm_voodoo_glide_close();
    return cm_voodoo_glide_video((uint32_t)res, (uint32_t)refresh, ncol, naux, timing ? &copy : NULL) ?
        FXFALSE : FXTRUE;
}
/* Glide changes the buffer selector for the triple-buffer read workaround
 * (glfb.c grLfbReadRegion), within the storage reserved at OPEN. */
FxBool sst1InitAllocBuffers(FxU32 *base, FxU32 ncol, FxU32 naux)
{
    if ((void *)base != cm_voodoo_glide_window()) return FXFALSE;
    return cm_voodoo_glide_alloc_buffers(ncol, naux) ? FXFALSE : FXTRUE;
}
FxBool sst1InitSli(FxU32 *master, FxU32 *slave)
{
    return board_index(master) == 0 && board_index(slave) == 1 && !cm_voodoo_glide_pair_ready();
}

FxBool sst1InitVgaPassCtrl(FxU32 *base, FxU32 enable)
{
    (void)base;
    return cm_voodoo_glide_relay(enable ? 0 : 1) ? FXFALSE : FXTRUE;   /* enable: the VGA shows */
}

/* ---- command FIFO (util.c:610-806) ------------------------------------------ */
#ifdef CIUKI_GLIDE2
typedef FxU32 cg_fifo_virt;          /* glide2x cvg/init/sst1init.h:699 */
#else
typedef unsigned long cg_fifo_virt;  /* glide3x cvg/init/sst1init.h:699 */
#endif
FxBool sst1InitCmdFifo(FxU32 *base, FxBool enable, cg_fifo_virt *virt, FxU32 *offset, FxU32 *size,
                       FxSet32Proc set32)
{
    (void)base; (void)set32;
    if (!enable) return FXTRUE;      /* the kernel turns the FIFO off at CLOSE */
    if (!cm_voodoo_glide_opened) return FXFALSE;
    const struct cm_voodoo_info *i = cm_voodoo_glide_info();
    if (virt) *virt = 0;             /* Glide uses base + HW_FIFO_OFFSET (gsst.c:1253) */
    if (offset) *offset = i->fifo_start;
    if (size) *size = cm_voodoo_glide_ring_bytes();
    return cm_voodoo_glide_ring_bytes() ? FXTRUE : FXFALSE;
}
FxBool sst1InitLfbLock(FxU32 *base) { (void)base; return FXTRUE; }
FxBool sst1InitLfbUnlock(FxU32 *base) { (void)base; return FXTRUE; }

FxBool sst1InitIdle(FxU32 *base) { (void)base; return cm_voodoo_glide_idle() ? FXFALSE : FXTRUE; }

FxBool sst1InitShutdown(FxU32 *base)
{
    (void)base;
    cm_voodoo_glide_close();
    return FXTRUE;
}

/* ---- gamma (gamma.c) --------------------------------------------------------- */
/* Original Gamma/GammaRGB execute in the kernel, with copied resolved
 * settings. These adapters perform no gamma arithmetic or override policy. */
FxBool sst1InitGammaRGB(FxU32 *base, double r, double g, double b)
{
    return base && !cm_voodoo_glide_gamma_rgb(r, g, b) ? FXTRUE : FXFALSE;
}
FxBool sst1InitGamma(FxU32 *base, double gamma) { return base && !cm_voodoo_glide_gamma(gamma) ? FXTRUE : FXFALSE; }
FxBool sst1InitGammaTable(FxU32 *base, FxU32 n, FxU32 *r, FxU32 *g, FxU32 *b)
{
    (void)base;
    if (!cm_voodoo_glide_opened || !r || !g || !b) return FXFALSE;
    return cm_voodoo_glide_gamma_entries(n, r, g, b) ? FXFALSE : FXTRUE;
}
