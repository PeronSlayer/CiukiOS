/* SPDX-License-Identifier: MIT
 * CiukiOS platform glue of the Glide3x h5 DRI library (sezero/glide
 * 2f226f0f, built as glide3x/h5/glide3/src/Makefile.linux DRI=1 selects).
 *
 * 1. Register and command-FIFO seam. Glide is compiled with its
 *    SET_SWIZZLEHACK option (fxcmd.h, fxhal.h), so every GET/SET/SET_FIFO it
 *    performs on a device address calls swizzleRead32/swizzleWrite32 below.
 *    The register map Glide receives through grDRIOpen is a RAM model; no
 *    register write leaves the process. Command FIFO words land in the RAM
 *    ring inside the framebuffer image; each written range is sent to the
 *    kernel (CM_TDFX_SUBMIT) when Glide asks the hardware for progress
 *    (read pointer, depth, status) or wraps the ring, and the kernel
 *    completes it before replying. Reads therefore report an idle chip whose
 *    read pointer has reached the write pointer.
 * 2. The static symbol table Mesa's tdfxInitGlide resolves with dlsym().
 * 3. Replacements for two Linux platform files of the upstream build:
 *    swlibs/newpci/pcilib/fxlinux.c (/dev/3dfx, iopl) and
 *    swlibs/fxmisc/linutil.c (terminal keyboard of the Glide test programs).
 *    PCI configuration space is the kernel's; Glide's DRI path never needs
 *    it (linhwc.c hwcInit takes the identity from grDRIOpen). */
#include <3dfx.h>
#include <glide.h>
#include <glideutl.h>
#include "fxglide.h"
#include "fxpci.h"
#include "pcilib.h"
#include "fxlinux.h"
#include "linutil.h"
#include "lindri.h"
#include "glue.h"
#include "../../../../src/kernel/drivers/video/tdfx/mesa_wire.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

/* DRI entry points of the h5 DRI build (linhwc.c, gsst.c, gglide.c, fifo.c);
 * glide.h does not declare them. */
void grDRIOpen(char *, char *, int, int, int, int, int, int, int, int, int, int, int, int, int,
               volatile int *, volatile int *);
void grDRIPosition(int, int, int, int, int, XF86DRIClipRectPtr);
void grDRIImportFifo(int, int);
void grDRIInvalidateAll(void);
void grDRIResetSAREA(void);
void grDRIBufferSwap(FxU32);

static struct cm_glide_io io;
static uint32_t sent, top;   /* ring word indices: first unsent, end of written data */
static int failed;
struct cm_glide_stats cm_glide_stats;

void cm_glide_bind(const struct cm_glide_io *p)
{
    if (p) io = *p;
    else memset(&io, 0, sizeof(io));
    sent = top = 0;
    failed = 0;
}

static int in_ring(const volatile void *p, uint32_t *index)
{
    uintptr_t a = (uintptr_t)p, base = (uintptr_t)io.fifo;
    if (!io.fifo || a < base || a - base >= (uintptr_t)io.fifo_words * 4u) return 0;
    *index = (uint32_t)((a - base) / 4u);
    return 1;
}
static int in_regs(const volatile void *p, uint32_t *offset)
{
    uintptr_t a = (uintptr_t)p, base = (uintptr_t)io.regs;
    if (!io.regs || a < base || a - base > CM_TDFX_REGS_BYTES - 4u) return 0;
    *offset = (uint32_t)(a - base);
    return 1;
}

/* Send ring words [sent, top). A segment whose last packet is the local
 * jump Glide writes when it wraps leaves the ring position at its start. */
int cm_glide_flush(void)
{
    if (failed) return failed;
    if (top <= sent) return 0;
    uint32_t count = top - sent, at = 0, last = 0;
    while (at < count) {
        uint32_t n = cm_tdfx_packet_words(io.fifo + sent + at, count - at);
        if (!n) { failed = -22; cm_glide_stats.malformed++; break; }
        last = at; at += n;
    }
    if (!failed && io.submit) failed = io.submit(io.ctx, io.fifo + sent, count);
    cm_glide_stats.submissions++;
    cm_glide_stats.words += count;
    if (!failed && CM_TDFX_PKT(io.fifo[sent + last]) == 0 &&
        CM_TDFX_PKT0_FUNC(io.fifo[sent + last]) == CM_TDFX_PKT0_JMP_LOCAL) sent = top = 0;
    else sent = top;
    return failed;
}
int cm_glide_error(void) { return failed; }

#define CMDFIFO0(field) (SST_CMDAGP_OFFSET + (uint32_t)offsetof(SstCRegs, cmdFifo0.field))
static uint32_t read_register(uint32_t offset)
{
    if (offset == CMDFIFO0(depth) || offset == CMDFIFO0(holeCount)) {
        cm_glide_flush();
        return 0;
    }
    if (offset == CMDFIFO0(readPtrL)) {
        cm_glide_flush();
        return io.fifo_offset + sent * 4u;
    }
    if (offset == CMDFIFO0(readPtrH)) return 0;
    if (offset == SST_IO_OFFSET || offset == SST_2D_OFFSET || offset == SST_3D_OFFSET) { /* status */
        cm_glide_flush();
        /* Idle: all 31 PCI FIFO entries free, no busy bit, no pending swap. */
        return 0x1fu;
    }
    uint32_t v;
    memcpy(&v, io.regs + offset, 4);
    return v;
}

FxU32 swizzleRead32(volatile FxU32 *s)
{
    uint32_t i;
    if (in_regs(s, &i)) { cm_glide_stats.register_reads++; return read_register(i); }
    if (in_ring(s, &i)) cm_glide_flush();
    return *s;
}
FxU16 swizzleRead16(volatile FxU16 *s)
{
    uint32_t i;
    if (in_regs(s, &i)) {
        uint32_t v = read_register(i & ~3u);
        return (FxU16)(v >> ((i & 2u) * 8u));
    }
    return *s;
}
void swizzleWrite32(volatile FxU32 *d, FxU32 s)
{
    uint32_t i;
    if (in_ring(d, &i)) {
        if (i < sent) {
            /* Glide wrapped without asking for progress first: the words
             * up to its jump are complete. */
            cm_glide_flush();
            sent = 0;
            top = 0;
        }
        *d = s;
        if (i + 1u > top) top = i + 1u;
        return;
    }
    if (in_regs(d, &i)) {
        cm_glide_stats.register_writes++;
        uint32_t v = (uint32_t)s;
        memcpy(io.regs + i, &v, 4);
        return;
    }
    *d = s;
}
void swizzleWrite16(volatile FxU16 *d, FxU16 s)
{
    uint32_t i;
    if (in_regs(d, &i)) { cm_glide_stats.register_writes++; memcpy(io.regs + i, &s, 2); return; }
    *d = s;
}
void swizzleWriteF(volatile FxU32 *d, FxFloat s)
{
    FxU32 bits;
    memcpy(&bits, &s, 4);
    swizzleWrite32(d, bits);
}
void swizzleWriteLinear8(volatile FxU32 *d, FxU32 s) { swizzleWrite32(d, s); }

/* LFB access: Mesa's spans address Glide's LFB pointers directly. Every
 * lock makes the LFB image current (the adapter downloads only after the
 * chip may have written); pixels written under a write lock or by
 * grLfbWriteRegion are marked for upload before the next submission. */
static FxBool lfb_lock(GrLock_t type, GrBuffer_t buffer, GrLfbWriteMode_t mode, GrOriginLocation_t origin,
                       FxBool pipeline, GrLfbInfo_t *info)
{
    FxBool r = grLfbLock(type, buffer, mode, origin, pipeline, info);
    cm_glide_flush();
    if (r && io.lfb) io.lfb(io.ctx, 0, buffer);
    return r;
}
static FxBool lfb_unlock(GrLock_t type, GrBuffer_t buffer)
{
    FxBool r = grLfbUnlock(type, buffer);
    if (r && (type & 1) && io.lfb) io.lfb(io.ctx, 1, buffer); /* GR_LFB_WRITE_ONLY */
    return r;
}
static FxBool lfb_read(GrBuffer_t buffer, FxU32 x, FxU32 y, FxU32 w, FxU32 h, FxU32 stride, void *dst)
{
    cm_glide_flush();
    if (io.lfb) io.lfb(io.ctx, 0, buffer);
    return grLfbReadRegion(buffer, x, y, w, h, stride, dst);
}
static FxBool lfb_write(GrBuffer_t buffer, FxU32 x, FxU32 y, GrLfbSrcFmt_t format, FxU32 w, FxU32 h,
                        FxBool pipeline, FxI32 stride, void *data)
{
    cm_glide_flush();
    if (io.lfb) io.lfb(io.ctx, 0, buffer);
    FxBool r = grLfbWriteRegion(buffer, x, y, format, w, h, pipeline, stride, data);
    if (io.lfb) io.lfb(io.ctx, 1, buffer);
    return r;
}

void cm_glide_lfb_layout(uint32_t offsets[3], uint32_t *front_stride, uint32_t *lfb_stride)
{
    GR_DCL_GC;
    for (unsigned i = 0; i < 3; i++) offsets[i] = gc ? gc->bInfo->buffInfo.lfbBuffAddr0[i] : 0;
    *front_stride = gc ? (uint32_t)driInfo.stride : 0;
    *lfb_stride = gc ? gc->bInfo->buffInfo.bufLfbStride : 0;
}

/* Mesa's tdfx_glide.h declares GrContext_t as its FxU32 (unsigned long on
 * ILP32, unsigned int on LP64); Glide's glide.h as unsigned long, the GC
 * pointer. Identical on the i686 targets; on an LP64 host Mesa would keep a
 * truncated pointer. Mesa receives a small handle instead. */
#if defined(__alpha__) || defined(__LP64__)
typedef unsigned int cm_mesa_u32;
#else
typedef unsigned long cm_mesa_u32;
#endif
static GrContext_t contexts[32];
static cm_mesa_u32 win_open(cm_mesa_u32 window, GrScreenResolution_t resolution, GrScreenRefresh_t refresh,
                            GrColorFormat_t format, GrOriginLocation_t origin, int color, int aux)
{
    unsigned i;
    for (i = 0; i < 32 && contexts[i]; i++) {}
    if (i == 32) return 0;
    /* DRI owns one logical image. Physical jitter/secondary bases belong
     * to the checked kernel bridge, never to its RAM register model. */
    if (io.physical_samples > 1) _GlideRoot.environment.aaSample = 0;
    contexts[i] = grSstWinOpen((FxU32)window, resolution, refresh, format, origin, color, aux);
    if (contexts[i]) {
        /* realNumChips is the original hardware identity field. numChips
         * remains one virtual DRI interface: physical masks, packed memory
         * and independent FIFO authority are supplied by the kernel. */
        GrGC *gc = (GrGC *)(uintptr_t)contexts[i];
        gc->bInfo->pciInfo.realNumChips = io.physical_chips;
    }
    return contexts[i] ? (cm_mesa_u32)(i + 1u) : 0;
}
static GrContext_t context_of(cm_mesa_u32 handle) { return handle && handle <= 32 ? contexts[handle - 1] : 0; }
static void win_close(cm_mesa_u32 handle)
{
    GrContext_t c = context_of(handle);
    if (c) { grSstWinClose(c); contexts[handle - 1] = 0; }
}
static void select_context(cm_mesa_u32 handle)
{
    GrContext_t c = context_of(handle);
    if (c) grSelectContext(c);
}

/* Mesa's tdfx_context.h declares the tmu of the three Napalm per-TMU
 * extensions as FxU32, Glide (fxglide.h) as GrChipID_t (FxI32); the other
 * parameters agree. Same width on i686; the call goes through the exact type. */
static void tex_color_combine(cm_mesa_u32 tmu, GrTCCUColor_t a, GrCombineMode_t a_mode, GrTCCUColor_t b,
                              GrCombineMode_t b_mode, GrTCCUColor_t c, FxBool c_invert, GrTCCUColor_t d,
                              FxBool d_invert, FxU32 shift, FxBool invert)
{
    grTexColorCombineExt((GrChipID_t)tmu, a, a_mode, b, b_mode, c, c_invert, d, d_invert, shift, invert);
}
static void tex_alpha_combine(cm_mesa_u32 tmu, GrTACUColor_t a, GrCombineMode_t a_mode, GrTACUColor_t b,
                              GrCombineMode_t b_mode, GrTACUColor_t c, FxBool c_invert, GrTACUColor_t d,
                              FxBool d_invert, FxU32 shift, FxBool invert)
{
    grTexAlphaCombineExt((GrChipID_t)tmu, a, a_mode, b, b_mode, c, c_invert, d, d_invert, shift, invert);
}
static void constant_color(cm_mesa_u32 tmu, GrColor_t value) { grConstantColorValueExt((GrChipID_t)tmu, value); }

/* linhwc.c defines these two without a prototype (K&R "()"); Mesa calls
 * them through void (*)(void). */
static void invalidate_all(void) { grDRIInvalidateAll(); }
static void reset_sarea(void) { grDRIResetSAREA(); }
/* Mesa passes drm_clip_rect_t (libdrm: unsigned short x1, y1, x2, y2);
 * lindri.h declares the same layout as XF86DRIClipRectRec. */
struct drm_clip_rect;
static void position(int x, int y, int w, int h, int count, struct drm_clip_rect *clips)
{
    grDRIPosition(x, y, w, h, count, (XF86DRIClipRectPtr)(void *)clips);
}

#define S(name) { #name, (void *)name }
static const struct { const char *name; void *function; } symbols[] = {
    S(grDrawPoint), S(grDrawLine), S(grDrawTriangle), S(grVertexLayout), S(grDrawVertexArray),
    S(grDrawVertexArrayContiguous), S(grBufferClear), S(grBufferSwap), S(grRenderBuffer),
    S(grErrorSetCallback), S(grFinish), S(grFlush), { "grSstWinOpen", (void *)win_open },
    { "grSstWinClose", (void *)win_close }, { "grSelectContext", (void *)select_context }, S(grSstOrigin), S(grSstSelect), S(grAlphaBlendFunction), S(grAlphaCombine),
    S(grAlphaControlsITRGBLighting), S(grAlphaTestFunction), S(grAlphaTestReferenceValue),
    S(grChromakeyMode), S(grChromakeyValue), S(grClipWindow), S(grColorCombine), S(grColorMask),
    S(grCullMode), S(grConstantColorValue), S(grDepthBiasLevel), S(grDepthBufferFunction),
    S(grDepthBufferMode), S(grDepthMask), S(grDisableAllEffects), S(grDitherMode), S(grFogColorValue),
    S(grFogMode), S(grFogTable), S(grLoadGammaTable), S(grSplash), S(grGet), S(grGetString),
    S(grQueryResolutions), S(grReset), S(grGetProcAddress), S(grEnable), S(grDisable),
    S(grCoordinateSpace), S(grDepthRange), S(grStippleMode), S(grStipplePattern), S(grViewport),
    S(grTexCalcMemRequired), S(grTexTextureMemRequired), S(grTexMinAddress), S(grTexMaxAddress),
    S(grTexNCCTable), S(grTexSource), S(grTexClampMode), S(grTexCombine), S(grTexDetailControl),
    S(grTexFilterMode), S(grTexLodBiasValue), S(grTexDownloadMipMap), S(grTexDownloadMipMapLevel),
    S(grTexDownloadMipMapLevelPartial), S(grTexDownloadTable), S(grTexDownloadTablePartial),
    S(grTexMipMapMode), S(grTexMultibase), S(grTexMultibaseAddress),
    { "grLfbLock", (void *)lfb_lock }, { "grLfbUnlock", (void *)lfb_unlock },
    S(grLfbConstantAlpha), S(grLfbConstantDepth), S(grLfbWriteColorSwizzle), S(grLfbWriteColorFormat),
    { "grLfbWriteRegion", (void *)lfb_write }, { "grLfbReadRegion", (void *)lfb_read }, S(grGlideInit), S(grGlideShutdown),
    S(grGlideGetState), S(grGlideSetState), S(grGlideGetVertexLayout), S(grGlideSetVertexLayout),
    S(guFogGenerateExp), S(guFogGenerateExp2), S(guFogGenerateLinear),
    S(grDRIOpen), { "grDRIPosition", (void *)position }, S(grDRIImportFifo), { "grDRIInvalidateAll", (void *)invalidate_all }, { "grDRIResetSAREA", (void *)reset_sarea },
    S(grDRIBufferSwap),
    S(grStencilFunc), S(grStencilMask), S(grStencilOp), S(grBufferClearExt), S(grColorMaskExt),
    S(grColorCombineExt), { "grTexColorCombineExt", (void *)tex_color_combine }, S(grAlphaCombineExt),
    { "grTexAlphaCombineExt", (void *)tex_alpha_combine }, S(grAlphaBlendFunctionExt),
    { "grConstantColorValueExt", (void *)constant_color },
};
#undef S

void *cm_glide_symbol(const char *name)
{
    for (unsigned i = 0; i < sizeof(symbols) / sizeof(*symbols); i++)
        if (!strcmp(symbols[i].name, name)) return symbols[i].function;
    return NULL; /* Texus2 is not part of the DRI build (Makefile.linux TEXUS2 unset) */
}

/* fxlinux.c replacement: the pcilib platform procedures. No port I/O, no
 * physical mapping, no configuration-space access. */
static FxBool refuse(void) { return FXFALSE; }
static FxBool ok(void) { return FXTRUE; }
static const char *ident(void) { return "CiukiOS"; }
static FxU8 in8(FxU16 port) { (void)port; return 0xff; }
static FxU16 in16(FxU16 port) { (void)port; return 0xffff; }
static FxU32 in32(FxU16 port) { (void)port; return 0xffffffffu; }
static FxBool out8(FxU16 port, FxU8 v) { (void)port; (void)v; return FXFALSE; }
static FxBool out16(FxU16 port, FxU16 v) { (void)port; (void)v; return FXFALSE; }
static FxBool out32(FxU16 port, FxU32 v) { (void)port; (void)v; return FXFALSE; }
static FxBool map(FxU32 bus, FxU32 physical, unsigned long *linear, FxU32 *length)
{ (void)bus; (void)physical; (void)linear; (void)length; return FXFALSE; }
static FxBool unmap(unsigned long linear, FxU32 length) { (void)linear; (void)length; return FXFALSE; }
static FxBool permission(const unsigned long base, const FxU32 length, const FxBool write)
{ (void)base; (void)length; (void)write; return FXFALSE; }
static FxBool msr(MSRInfo *in, MSRInfo *out) { (void)in; (void)out; return FXFALSE; }
static FxBool output(const char *message) { (void)message; return FXTRUE; }
static FxBool passthrough(FxU32 *base, FxU32 length) { (void)base; (void)length; return FXFALSE; }
static const FxPlatformIOProcs ciuki_io = { ok, ok, ident, in8, in16, in32, out8, out16, out32,
    map, unmap, permission, msr, msr, output, passthrough };
FxBool pciPlatformInit(void) { gCurPlatformIO = &ciuki_io; return FXTRUE; }
FxBool hasDev3DfxLinux(void) { return FXFALSE; }
int getNumDevicesLinux(void) { return 0; }
FxU32 pciFetchRegisterLinux(FxU32 cmd, FxU32 size, FxU32 device)
{ (void)cmd; (void)size; (void)device; return 0xffffffffu; }
int pciUpdateRegisterLinux(FxU32 cmd, FxU32 data, FxU32 size, FxU32 device)
{ (void)cmd; (void)data; (void)size; (void)device; return 0; }
#ifdef CIUKI_MESA_PE
/* linhwc.c hwcMapBoard records getpid() as bInfo->procHandle, for its debug
 * output only; the PE target's process id is msvcrt's _getpid. */
__declspec(dllimport) int _getpid(void);
int getpid(void) { return _getpid(); }
#endif
/* linutil.c replacement: a driver library never reads the terminal. */
int lin_kbhit(void) { return 0; }
char lin_getch(void) { return (char)-1; }
static FxBool unused(void) { return refuse(); }
FxBool (*const cm_glide_unused)(void) = unused;
