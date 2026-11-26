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
/* sst1InitFindVideoTimingStruct (video.c:1021-1230) and
 * sst1InitConvertRefreshRate (:1232-1245): the timing the init library would
 * program for (res, refresh), after the SSTV2_SCREENREZ/SSTV2_SCREENREFRESH
 * overrides and the per-resolution SSTV2_REFRESH_<res> settings the Voodoo2
 * control panel writes; as width, height and refresh for the kernel's OPEN
 * (the kernel keeps the same SST_VREZ_* tables, voodoo_modes.inc). No SLI:
 * the *_NOSCANDOUBLE/72 Hz SLI variants of 512x384 are not reachable.
 * 0, or -1 for a resolution upstream does not support. */
static uint32_t convert_refresh(int hz)
{
    switch (hz) {
    case 75: return GR_REFRESH_75Hz;
    case 85: return GR_REFRESH_85Hz;
    case 120: return GR_REFRESH_120Hz;
    default: return GR_REFRESH_60Hz;
    }
}
static int find_timing(uint32_t rez, uint32_t refresh, uint32_t *w, uint32_t *h, uint32_t *hz)
{
    const char *e;
    if ((e = sst1InitGetenv("SSTV2_SCREENREZ"))) {
        switch (atoi(e)) {
        case 512256: rez = GR_RESOLUTION_512x256; break;
        case 512: rez = GR_RESOLUTION_512x384; break;
        case 640400: rez = GR_RESOLUTION_640x400; break;
        case 800: rez = GR_RESOLUTION_800x600; break;
        case 856: rez = GR_RESOLUTION_856x480; break;
        case 960: rez = GR_RESOLUTION_960x720; break;
        case 1024: rez = GR_RESOLUTION_1024x768; break;
        default: rez = GR_RESOLUTION_640x480; break;
        }
    }
    if ((e = sst1InitGetenv("SSTV2_SCREENREFRESH"))) refresh = convert_refresh(atoi(e));
    static const struct { uint32_t rez, w, h; const char *env; uint8_t r120, r85, r75, base; } table[] = {
        {GR_RESOLUTION_512x256, 512, 256, NULL, 60, 60, 60, 60},
        {GR_RESOLUTION_512x384, 512, 384, "SSTV2_REFRESH_512x384", 120, 85, 75, 60},
        {GR_RESOLUTION_640x400, 640, 400, "SSTV2_REFRESH_640x400", 120, 85, 75, 70},
        {GR_RESOLUTION_640x480, 640, 480, "SSTV2_REFRESH_640x480", 120, 85, 75, 60},
        {GR_RESOLUTION_800x600, 800, 600, "SSTV2_REFRESH_800x600", 120, 85, 75, 60},
        {GR_RESOLUTION_856x480, 856, 480, NULL, 60, 60, 60, 60},
        {GR_RESOLUTION_960x720, 960, 720, "SSTV2_REFRESH_960x720", 60, 85, 75, 60},
        {GR_RESOLUTION_1024x768, 1024, 768, "SSTV2_REFRESH_1024x768", 60, 85, 75, 60},
    };
    for (unsigned i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        if (table[i].rez != rez) continue;
        if (table[i].env && (e = sst1InitGetenv((char *)table[i].env))) refresh = convert_refresh(atoi(e));
        *w = table[i].w; *h = table[i].h;
        *hz = refresh == GR_REFRESH_120Hz ? table[i].r120 : refresh == GR_REFRESH_85Hz ? table[i].r85 :
              refresh == GR_REFRESH_75Hz ? table[i].r75 : table[i].base;
        return 0;
    }
    return -1;
}
FxBool sst1InitVideoBuffers(FxU32 *base, GrScreenResolution_t res, GrScreenRefresh_t refresh, FxU32 ncol,
                            FxU32 naux, sst1VideoTimingStruct *timing, FxBool switch_pass_thru)
{
    uint32_t w, h, hz;
    (void)switch_pass_thru;          /* the module's open flags decide (glue.h) */
    if (!base) return FXFALSE;
    /* video.c:145-153: the caller's timing unless SSTV2_SCREENREZ or
     * SSTV2_SCREENREFRESH is set, else the table selection. */
    if (timing && !sst1InitGetenv("SSTV2_SCREENREZ") && !sst1InitGetenv("SSTV2_SCREENREFRESH")) {
        if (cm_voodoo_glide_mode((uint32_t)res, (uint32_t)refresh, timing->xDimension, timing->yDimension,
                                 timing->refreshRate, &w, &h, &hz)) return FXFALSE;
    } else if (find_timing((uint32_t)res, (uint32_t)refresh, &w, &h, &hz)) return FXFALSE;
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
        if ((e = sst1InitGetenv("SSTV2_RGAMMA"))) ur = atof(e);
        if ((e = sst1InitGetenv("SSTV2_GGAMMA"))) ug = atof(e);
        if ((e = sst1InitGetenv("SSTV2_BGAMMA"))) ub = atof(e);
        if ((e = sst1InitGetenv("SSTV2_GAMMA"))) ur = ug = ub = atof(e);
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
