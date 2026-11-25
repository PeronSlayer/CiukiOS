/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: the init library entry points Glide3x sst1 (Voodoo
 * Graphics) calls, replaced by the CiukiOS glue (recipe.py REPLACED). Glide
 * sst1 calls the hardware-independent init layer (sst1/init/init.h, init.c
 * with the Voodoo Graphics driver vgdrvr.c over sst1/init/initvg) and a few
 * sst1Init* functions directly. Upstream they program PCI configuration,
 * clocks, the DAC, video timing and the pass-through relay; on CiukiOS the
 * kernel owner performs those sequences (src/kernel/drivers/video/voodoo/
 * voodoo_hw.c) and these functions send the private requests
 * (docs/design/f7-family-3dfx-voodoo.md, "2. Seam, verifier and replayer"):
 *   initEnumHardware, initGetDeviceInfo, initMapBoard   QUERY
 *   initSetVideo (vgdrvr.c setVideo: sst1InitVideo)     OPEN, 2 colour + 1 aux buffers (sst1InitVideo's fixed
 *                                                       allocation; the buffer counts are not passed upstream)
 *   initControl (vgdrvr.c control: sst1InitVgaPassCtrl) RELAY
 *   initGamma, initGammaRGB, initGammaTable             GAMMA
 *   initIdle                                            IDLE
 *   initRestoreVideo (sst1InitShutdown), initClose      CLOSE
 *   initStatus, initBusy                                the glue's idle status
 *   initEnableTransport (sst1InitGetDeviceInfo +        memFifoStatusLwm 0; the glue reports an empty FIFO
 *     sst1InitCachingOn)
 *   sst1InitSliPciOwner                                 nothing (one board, no SLI)
 * Line references are to the vendored sst1/init sources. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <3dfx.h>
#include <glidesys.h>
#include <sst1vid.h>
#include <init.h>
#include <fxdll.h>
#include <glide.h>
#include "fxglide.h"
#include "glue_internal.h"

FxBool pciOpen(void) { return FXTRUE; }

void initEnumHardware(InitHWEnumCallback *cb) { (void)cb; }
FxBool initGetDeviceInfo(FxU32 device, InitDeviceInfo *d)
{
    if (device != 0 || !d || cm_voodoo_glide_board()) return FXFALSE;
    const struct cm_voodoo_info *i = cm_voodoo_glide_info();
    memset(d, 0, sizeof(*d));
    d->devNumber = 0;
    d->hwClass = INIT_VOODOO;
    d->vendorID = TDFXVID;
    d->deviceID = SST1DID;
    d->hwDep.vgInfo.vgBaseAddr = (FxU32)(uintptr_t)cm_voodoo_glide_window();
    d->hwDep.vgInfo.pfxRev = i->revision;
    d->hwDep.vgInfo.pfxRam = i->fbi_mb;
    d->hwDep.vgInfo.nTFX = i->tmus;
    d->hwDep.vgInfo.tfxRev = 1;
    d->hwDep.vgInfo.tfxRam = i->tmu_mb[0];
    d->hwDep.vgInfo.sliDetect = FXFALSE;
    d->regs.hwDep.VGRegDesc.baseAddress = (FxU32 *)(void *)cm_voodoo_glide_window();
    return FXTRUE;
}
volatile FxU32 *initMapBoard(const FxU32 board)
{
    if (board != 0 || cm_voodoo_glide_board()) return NULL;
    return (volatile FxU32 *)(void *)cm_voodoo_glide_window();
}
FxBool initDeviceSelect(FxU32 device) { return device == 0 && !cm_voodoo_glide_board(); }
FxU32 initNumBoardsInSystem(void) { return cm_voodoo_glide_board() ? 0 : 1; }
void initClose(void) { cm_voodoo_glide_close(); }

FxBool initSetVideo(FxU32 hWnd, GrScreenResolution_t res, GrScreenRefresh_t refresh, InitColorFormat_t format,
                    InitOriginLocation_t origin, int ncol, int naux, int *xres, int *yres, int *stride,
                    sst1VideoTimingStruct *timing)
{
    uint32_t w, h, hz;
    (void)hWnd; (void)format; (void)origin; (void)ncol; (void)naux;
    if (cm_voodoo_glide_mode((uint32_t)res, (uint32_t)refresh, timing ? timing->xDimension : 0u,
                             timing ? timing->yDimension : 0u, 0u /* no refreshRate in SST-1's struct */, &w, &h, &hz))
        return FXFALSE;
    if (cm_voodoo_glide_opened) cm_voodoo_glide_close();
    if (cm_voodoo_glide_open(w, h, hz, 2, 1)) return FXFALSE;
    if (xres) *xres = (int)w;
    if (yres) *yres = (int)h;
    if (stride) *stride = 1024;      /* vgdrvr.c setVideo: "1024 always" */
    return FXTRUE;
}
void initRestoreVideo(void) { cm_voodoo_glide_close(); }
FxBool initEnableTransport(InitFIFOData *f)
{
    if (f) f->hwDep.vgFIFOData.memFifoStatusLwm = 0;
    return cm_voodoo_glide_opened ? FXTRUE : FXFALSE;
}
void initDisableTransport(void) {}
void initSetWriteMethod(InitWriteCallback *cb) { (void)cb; }
void initSwapBuffers(FxU32 code) { (void)code; }
FxU32 initStatus(void) { return cm_voodoo_glide_status(); }
FxBool initBusy(void) { cm_voodoo_glide_sync(); return FXFALSE; }
void initIdle(void) { (void)cm_voodoo_glide_idle(); }
void *initGetBufferPtr(InitBuffer_t buffer, int *stride) { (void)buffer; (void)stride; return NULL; }
void initRenderBuffer(InitBuffer_t buffer) { (void)buffer; }
void initOrigin(InitOriginLocation_t origin) { (void)origin; }
void initIOCtl(FxU32 token, void *argument) { (void)token; (void)argument; }
FxBool initControl(FxU32 code)
{
    if (code == INIT_CONTROL_ACTIVATE) return cm_voodoo_glide_relay(1) ? FXFALSE : FXTRUE;
    if (code == INIT_CONTROL_DEACTIVATE) return cm_voodoo_glide_relay(0) ? FXFALSE : FXTRUE;
    return FXTRUE;
}
FxBool initWrapFIFO(InitFIFOData *f) { (void)f; return FXTRUE; }
void initSliPciOwner(FxU32 *regbase, FxU32 owner) { (void)regbase; (void)owner; }
FxBool sst1InitSliPciOwner(FxU32 *regbase, FxU32 owner) { (void)regbase; (void)owner; return FXTRUE; }

/* initvg/gamma.c sst1InitGamma: SST_RGAMMA/GGAMMA/BGAMMA/GAMMA override the
 * request per channel (read once); sst1InitGammaRGB takes its values as
 * they are. */
void initGamma(double gamma)
{
    static int called, over_r, over_g, over_b;
    static double gr, gg, gb;
    if (!over_r) gr = gamma;
    if (!over_g) gg = gamma;
    if (!over_b) gb = gamma;
    if (!called) {
        const char *e;
        called = 1;
        if ((e = getenv("SST_RGAMMA"))) { over_r = 1; gr = atof(e); }
        if ((e = getenv("SST_GGAMMA"))) { over_g = 1; gg = atof(e); }
        if ((e = getenv("SST_BGAMMA"))) { over_b = 1; gb = atof(e); }
        if ((e = getenv("SST_GAMMA"))) { over_r = over_g = over_b = 1; gr = gg = gb = atof(e); }
    }
    (void)cm_voodoo_glide_gamma_rgb(gr, gg, gb);
}
FxBool initGammaRGB(double r, double g, double b) { return cm_voodoo_glide_gamma_rgb(r, g, b) ? FXFALSE : FXTRUE; }
FxBool initGammaTable(FxU32 n, FxU32 *r, FxU32 *g, FxU32 *b)
{
    if (!r || !g || !b) return FXFALSE;
    return cm_voodoo_glide_gamma_entries(n, r, g, b) ? FXFALSE : FXTRUE;
}
