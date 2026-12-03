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
/* Glide's own units define FX_DLL_DEFINITION before fxdll.h (FX_CSTYLE,
 * the convention of the functions they define); on the Linux build the
 * macros are empty either way, on the game DLLs' (platform_dll.h) __stdcall. */
#define FX_DLL_DEFINITION 1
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

/* Upstream units keep their getenv calls; recipe.py redirects only those
 * units to this environment + original INI fallback, preserving the real
 * CRT reader inside the glue and file-discovery implementation. */
char *cm_voodoo_sst1_getenv(const char *name) { return (char *)cm_voodoo_glide_getenv(name); }

/* fx-voodoo12 round 5 (point 4): glue.h cm_voodoo_glide_glideenv. The file
 * 3DFXPS.DLL writes as ExpandEnvironmentStrings("%WINDIR%\\glideenv.bat");
 * without windir, kernel32 GetWindowsDirectoryA's C:\\WINDOWS. The text is
 * read whole (at most CG_GLIDEENV_MAX_BYTES) and applied by glideenv.h;
 * the C runtime's environment is the one Glide's and fxMesa's getenv read
 * (the PE builds of both profiles: msvcrt _putenv, which also sets the
 * Win32 environment). */
#include <stdio.h>
#include "glideenv.h"
#if !defined(CIUKI_MESA_PE) && !defined(CIUKI_GALLIUM_PE)
extern int setenv(const char *, const char *, int);
#endif
static const char *glideenv_get(void *ctx, const char *name) { (void)ctx; return getenv(name); }
static int glideenv_put(void *ctx, const char *name, const char *value)
{
    (void)ctx;
#if defined(CIUKI_MESA_PE) || defined(CIUKI_GALLIUM_PE)
    char text[CG_GLIDEENV_NAME_MAX + CG_GLIDEENV_VALUE_MAX];
    snprintf(text, sizeof(text), "%s=%s", name, value);
    return _putenv(text);
#else
    return setenv(name, value, 1);
#endif
}
unsigned cm_voodoo_glide_glideenv(const char *path)
{
    static int done;
    char where[260];
    if (!path) {
        if (done) return 0;
        done = 1;
        const char *dir = getenv("windir");
        snprintf(where, sizeof(where), "%s\\%s", dir && *dir ? dir : "C:\\WINDOWS", CG_GLIDEENV_LEAF);
        path = where;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char *text = malloc(CG_GLIDEENV_MAX_BYTES + 1u);
    size_t n = text ? fread(text, 1, CG_GLIDEENV_MAX_BYTES + 1u, f) : 0u;
    fclose(f);
    unsigned set = text && n <= CG_GLIDEENV_MAX_BYTES ?
        cg_glideenv_apply(text, (unsigned)n, glideenv_get, glideenv_put, 0) : 0u;
    free(text);
    return set;
}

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

/* fx-voodoo12 round 3: the client's part of initvg/video.c:801-975
 * sst1InitFindVideoTimingStruct, which reads the environment: the
 * SST_SCREENREZ (:884-899, an unknown value is 640x480) and
 * SST_SCREENREFRESH (:900-915, an unknown value is 60 Hz) overrides and the
 * 512x384 rule (:922-931: 60 Hz only with SST_ARCADE, otherwise 72 Hz). The
 * kernel picks the timing with Glide's per-resolution fallbacks
 * (voodoo_hw.c voodoo_find_mode). */
static void sst1_timing_overrides(uint32_t *w, uint32_t *h, uint32_t *hz)
{
    static const struct { int code; uint16_t w, h; } rez[] = {
        {640, 640, 480}, {640400, 640, 400}, {800, 800, 600}, {512256, 512, 256}, {512, 512, 384}, {856, 856, 480},
        {960, 960, 720}};
    const char *e = cm_voodoo_glide_getenv("SST_SCREENREZ");
    if (e) {
        int v = atoi(e);
        *w = 640u; *h = 480u;
        for (unsigned i = 0; i < sizeof(rez) / sizeof(rez[0]); i++)
            if (rez[i].code == v) { *w = rez[i].w; *h = rez[i].h; }
    }
    if ((e = cm_voodoo_glide_getenv("SST_SCREENREFRESH"))) {
        int v = atoi(e);
        *hz = v == 72 || v == 75 || v == 85 || v == 120 ? (uint32_t)v : 60u;
    }
    if (*w == 512u && *h == 384u && *hz == 60u && !cm_voodoo_glide_getenv("SST_ARCADE")) *hz = 72u;
}
FxBool initSetVideo(FxU32 hWnd, GrScreenResolution_t res, GrScreenRefresh_t refresh, InitColorFormat_t format,
                    InitOriginLocation_t origin, int ncol, int naux, int *xres, int *yres, int *stride,
                    sst1VideoTimingStruct *timing)
{
    uint32_t w, h, hz;
    (void)hWnd; (void)format; (void)origin; (void)ncol; (void)naux;
    if (cm_voodoo_glide_mode((uint32_t)res, (uint32_t)refresh, timing ? timing->xDimension : 0u,
                             timing ? timing->yDimension : 0u, 0u /* no refreshRate in SST-1's struct */, &w, &h, &hz))
        return FXFALSE;
    if (!timing) sst1_timing_overrides(&w, &h, &hz);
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
        if ((e = cm_voodoo_glide_getenv("SST_RGAMMA"))) { over_r = 1; gr = atof(e); }
        if ((e = cm_voodoo_glide_getenv("SST_GGAMMA"))) { over_g = 1; gg = atof(e); }
        if ((e = cm_voodoo_glide_getenv("SST_BGAMMA"))) { over_b = 1; gb = atof(e); }
        if ((e = cm_voodoo_glide_getenv("SST_GAMMA"))) { over_r = over_g = over_b = 1; gr = gg = gb = atof(e); }
    }
    (void)cm_voodoo_glide_gamma_rgb(gr, gg, gb);
}
FxBool initGammaRGB(double r, double g, double b) { return cm_voodoo_glide_gamma_rgb(r, g, b) ? FXFALSE : FXTRUE; }
FxBool initGammaTable(FxU32 n, FxU32 *r, FxU32 *g, FxU32 *b)
{
    if (!r || !g || !b) return FXFALSE;
    return cm_voodoo_glide_gamma_entries(n, r, g, b) ? FXFALSE : FXTRUE;
}

#if defined(CIUKI_GLIDE2)
/* fx-voodoo12 round 3, Glide2x sst1 (glide2x/sst1/glide/src/Makefile.linux
 * assembles cpuid.o from cpudtect.asm with nasm; the C client build has no
 * assembler step): the three routines of cpudtect.asm, same results.
 *   _cpu_detect_asm (:56-114): 4 without CPUID, -1 (0xffffffff) for a
 *   vendor other than "GenuineIntel", else 5 for family < 6, 6 otherwise.
 *   single/double_precision_asm (:121-156): fnclex, then the x87 control
 *   word with precision control 00 (single) or, for double, bits 9:8 set to
 *   10 and the low byte set to 0xff as upstream's "or eax, 2ffh" does. */
#include <cpuid.h>
int _cpu_detect_asm(void)
{
    unsigned a, b, c, d;
    if (!__get_cpuid(0, &a, &b, &c, &d)) return 4;
    if (b != 0x756e6547u || d != 0x49656e69u || c != 0x6c65746eu) return -1;
    __get_cpuid(1, &a, &b, &c, &d);
    return ((a >> 8) & 0xfu) < 6u ? 5 : 6;
}
void single_precision_asm(void)
{
    unsigned short cw;
    __asm__ volatile("fnclex\n\tfnstcw %0" : "=m"(cw));
    cw &= 0xfcffu;
    __asm__ volatile("fldcw %0" : : "m"(cw));
}
void double_precision_asm(void)
{
    unsigned short cw;
    __asm__ volatile("fnclex\n\tfnstcw %0" : "=m"(cw));
    cw = (unsigned short)((cw & 0xfcffu) | 0x02ffu);
    __asm__ volatile("fldcw %0" : : "m"(cw));
}
#endif
