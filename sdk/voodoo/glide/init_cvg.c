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
 *   sst1InitSli, sst1InitAllocBuffers                           fail (one board, no SLI; buffers fixed at OPEN)
 * Line references are to the vendored cvg/init sources. */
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

/* cvg/init/sst1init.h GETENV: the init library's own getenv (util.c). */
char *sst1InitGetenv(char *name) { return getenv(name); }

/* ---- board ---------------------------------------------------------------- */
FxU32 *sst1InitMapBoard(FxU32 board)
{
    if (board != 0 || cm_voodoo_glide_board()) return NULL;    /* one board (owner decision 5) */
    return (FxU32 *)(void *)cm_voodoo_glide_window();
}
FxU32 sst1InitNumBoardsInSystem(void) { return cm_voodoo_glide_board() ? 0 : 1; }
/* sst1InitRegisters (sst1init.c:421-747) is the kernel's bring-up, done at
 * the first QUERY of a process (cm_voodoo_glide_board). */
FxBool sst1InitRegisters(FxU32 *base) { return base && !cm_voodoo_glide_board(); }
FxBool sst1InitCaching(FxU32 *base, FxBool enable) { (void)base; (void)enable; return FXTRUE; }

FxBool sst1InitGetDeviceInfo(FxU32 *base, sst1DeviceInfoStruct *d)
{
    if (!base || !d || cm_voodoo_glide_board()) return FXFALSE;
    const struct cm_voodoo_info *i = cm_voodoo_glide_info();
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
    d->fbiMemSize = i->fbi_mb;
    d->numberTmus = i->tmus;
    d->tmuMemSize[0] = i->tmu_mb[0];
    d->tmuMemSize[1] = i->tmus > 1 ? i->tmu_mb[1] : 0;
    d->fbiVideoWidth = i->width;
    d->fbiVideoHeight = i->height;
    d->fbiVideoRefresh = i->refresh;
    d->fbiVideoColBuffs = i->ncol;
    d->fbiVideoAuxBuffs = i->naux;
    d->fbiVideoMemOffset = i->mem_offset;
    /* gsst.c:1173-1187 sizes grBufferClear's SGRAM page fill from tilesInX.
     * Every cvg/init/sst1init.h SST_VREZ_* entry has memOffset = tilesInX *
     * ceil(yDimension / 32) / 2 (two 32x32 16-bit tiles per 4 KiB page:
     * 640x480 150/20, 800x600 247/26, 1024x768 384/32, 512x384 96/16), so
     * the mode's tilesInX follows from the kernel's memOffset. */
    if (i->height) d->fbiVideoTilesInX = 2u * i->mem_offset / ((i->height + 31u) / 32u);
    d->fbiVideo16BPP = 1;
    d->fbiVideoDacType = i->dac;
    d->fbiCmdFifoEn = cm_voodoo_glide_opened;
    d->monitorDetected = 1;          /* the kernel's sst1InitMonitorDetect; only SLI pairing reads it */
    return FXTRUE;
}

/* ---- video ---------------------------------------------------------------- */
FxBool sst1InitVideoBuffers(FxU32 *base, GrScreenResolution_t res, GrScreenRefresh_t refresh, FxU32 ncol,
                            FxU32 naux, sst1VideoTimingStruct *timing, FxBool switch_pass_thru)
{
    uint32_t w, h, hz;
    (void)switch_pass_thru;          /* the module's open flags decide (glue.h) */
    if (!base || cm_voodoo_glide_mode((uint32_t)res, (uint32_t)refresh, timing ? timing->xDimension : 0u,
                                      timing ? timing->yDimension : 0u, timing ? timing->refreshRate : 0u,
                                      &w, &h, &hz)) return FXFALSE;
    if (cm_voodoo_glide_opened) cm_voodoo_glide_close();
    return cm_voodoo_glide_open(w, h, hz, ncol, naux) ? FXFALSE : FXTRUE;
}
/* Glide changes the buffer allocation only for the triple-buffer read
 * workaround (glfb.c grLfbReadRegion); the kernel fixes the layout at OPEN. */
FxBool sst1InitAllocBuffers(FxU32 *base, FxU32 ncol, FxU32 naux) { (void)base; (void)ncol; (void)naux; return FXFALSE; }
FxBool sst1InitSli(FxU32 *master, FxU32 *slave) { (void)master; (void)slave; return FXFALSE; }

FxBool sst1InitVgaPassCtrl(FxU32 *base, FxU32 enable)
{
    (void)base;
    return cm_voodoo_glide_relay(enable ? 0 : 1) ? FXFALSE : FXTRUE;   /* enable: the VGA shows */
}

/* ---- command FIFO (util.c:610-806) ------------------------------------------ */
FxBool sst1InitCmdFifo(FxU32 *base, FxBool enable, unsigned long *virt, FxU32 *offset, FxU32 *size,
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
/* sst1InitGammaRGB (gamma.c:66-150): the request is scaled by the user's
 * SSTV2_RGAMMA/GGAMMA/BGAMMA/GAMMA over the default 1.3 (kDefaultVoodoo2Gamma,
 * gamma.c:46), read once. */
FxBool sst1InitGammaRGB(FxU32 *base, double r, double g, double b)
{
    static int called;
    static double ur = 1.3, ug = 1.3, ub = 1.3;
    (void)base;
    if (!cm_voodoo_glide_opened) return FXFALSE;
    if (!called) {
        const char *e;
        called = 1;
        if ((e = getenv("SSTV2_RGAMMA"))) ur = atof(e);
        if ((e = getenv("SSTV2_GGAMMA"))) ug = atof(e);
        if ((e = getenv("SSTV2_BGAMMA"))) ub = atof(e);
        if ((e = getenv("SSTV2_GAMMA"))) ur = ug = ub = atof(e);
    }
    return cm_voodoo_glide_gamma_rgb(r * (ur / 1.3), g * (ug / 1.3), b * (ub / 1.3)) ? FXFALSE : FXTRUE;
}
FxBool sst1InitGamma(FxU32 *base, double gamma) { return sst1InitGammaRGB(base, gamma, gamma, gamma); }
FxBool sst1InitGammaTable(FxU32 *base, FxU32 n, FxU32 *r, FxU32 *g, FxU32 *b)
{
    (void)base;
    if (!cm_voodoo_glide_opened || !r || !g || !b) return FXFALSE;
    return cm_voodoo_glide_gamma_entries(n, r, g, b) ? FXFALSE : FXTRUE;
}
