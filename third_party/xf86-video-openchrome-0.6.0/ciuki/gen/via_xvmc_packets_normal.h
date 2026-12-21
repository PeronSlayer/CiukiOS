/*****************************************************************************
 * VIA Unichrome XvMC extension client lib.
 *
 * Copyright (c) 2004 Thomas Hellström. All rights reserved.
 * Copyright (c) 2003 Andreas Robinson. All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHOR(S) OR COPYRIGHT HOLDER(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

/* Generated whole 0.6.0 definitions. */

#define NXN_LL_AGP_CMDBUF_SIZE (4096*2)

#define NXN_LL_MODE_DECODER_IDLE 0x02

#define NXN_LL_DECODER_TIMEDOUT 0x00000001

#define NXN_LL_IDCT_FIFO_ERROR 0x00000002

#define NXN_LL_SLICE_FIFO_ERROR 0x00000004

#define NXN_LL_SLICE_FAULT 0x00000008

#define NXN_HQV_CONTROL 0x3D0

#define NXN_HQV_DEINTERLACE 0x00010000

#define NXN_HQV_FIELD_2_FRAME 0x00020000

#define NXN_HQV_FIELD_UV 0x00100000

#define NXN_HQV_FLIP_ODD 0x00000020

#define NXN_HQV_FLIP_STATUS 0x00000001

#define NXN_HQV_FRAME_2_FIELD 0x00040000

#define NXN_HQV_SRC_STARTADDR_U 0x3D8

#define NXN_HQV_SRC_STARTADDR_V 0x3DC

#define NXN_HQV_SRC_STARTADDR_Y 0x3D4

#define NXN_HQV_SUBPIC_FLIP 0x00008000

#define NXN_HQV_SW_FLIP 0x00000010

#define NXN_LL_MODE_2D 0x08

#define NXN_LL_MODE_VIDEO 0x04

#define NXN_RAM_TABLE_CONTROL 0x3C8

#define NXN_SUBP_AI44 0x00000000

#define NXN_SUBP_CONTROL_STRIDE 0x3C0

#define NXN_SUBP_HQV_ENABLE 0x00010000

#define NXN_SUBP_IA44 0x00020000

#define NXN_SUBP_STARTADDR 0x3C4

#define NXN_SUBP_STRIDE_MASK 0x00001fff

#define NXN_VIABLIT_FILL 2

#define NXN_VIABLIT_TRANSCOPY 0

#define NXN_VIA_BLIT_COPY 0xCC

#define NXN_VIA_BLIT_FILL 0xF0

#define NXN_VIA_GEC_BLT 0x00000001

#define NXN_VIA_GEC_DECX 0x00008000

#define NXN_VIA_GEC_DECY 0x00004000

#define NXN_VIA_GEC_FIXCOLOR_PAT 0x00002000

#define NXN_VIA_GEM_16bpp 0x00000100

#define NXN_VIA_GEM_32bpp 0x00000300

#define NXN_VIA_GEM_8bpp 0x00000000

#define NXN_VIA_PITCH_ENABLE 0x80000000

#define NXN_VIA_REG_DIMENSION 0x010  /* width and height */

#define NXN_VIA_REG_DSTBASE 0x034

#define NXN_VIA_REG_DSTPOS 0x00C

#define NXN_VIA_REG_FGCOLOR 0x018

#define NXN_VIA_REG_GECMD 0x000

#define NXN_VIA_REG_GEMODE 0x004

#define NXN_VIA_REG_KEYCONTROL 0x02C

#define NXN_VIA_REG_PITCH 0x038

#define NXN_VIA_REG_SRCBASE 0x030

#define NXN_VIA_REG_SRCCOLORKEY 0x01C

#define NXN_VIA_REG_SRCPOS 0x008

#define NXN_VIA_SUBPIC_PALETTE_SIZE 16     /*Number of colors in subpicture palette */

#define NXN_LL_PCI_CMDBUF_SIZE 4096

enum { NXN_native_subpicture_control = NXN_SUBP_CONTROL_STRIDE, NXN_native_subpicture_address = NXN_SUBP_STARTADDR, NXN_native_subpicture_enable = NXN_SUBP_HQV_ENABLE };

typedef struct {
    unsigned yStride;
    unsigned char intra_quantiser_matrix[64], non_intra_quantiser_matrix[64];
    unsigned char chroma_intra_quantiser_matrix[64], chroma_non_intra_quantiser_matrix[64];
    int intraLoaded, nonIntraLoaded, chromaIntraLoaded, chromaNonIntraLoaded;
} NXN_ViaXvMCContext;
typedef struct {
    CARD32 palette[16]; unsigned offset, stride; int ia44;
} NXN_ViaXvMCSubPicture;
/* A packet entry already owns this encoder exclusively; no callback runs
 * during quantizer copying. Borrow that exclusion for the original mutex. */
typedef struct chrome_xvmc_packets NXN_Display;
typedef struct { NXN_ViaXvMCContext *privData; } NXN_XvMCContext;
#define NXN_error_base BadValue
#define NXN_ppthread_mutex_lock(arg) ((void)display)
#define NXN_ppthread_mutex_unlock(arg) ((void)display)


typedef struct {
    CARD32 agp_buffer[NXN_LL_AGP_CMDBUF_SIZE]; unsigned agp_pos, curWaitFlags, errors;
    CARD32 pci_buffer[4096]; unsigned pci_pos;
    struct chrome_xvmc_packets *transport;
} NXN_XvMCLowLevel;
static void NXN_agpFlush(NXN_XvMCLowLevel *);
static void NXN_pciFlush(NXN_XvMCLowLevel *);
static CARD32 NXN_VIDIN(NXN_XvMCLowLevel *, unsigned);


#define NXN_H1_ADDR(val) (((val) >> 2) | 0xF0000000)
#define NXN_WAITFLAGS(xl, flags)                        \
    (xl)->curWaitFlags |= (flags)
#define NXN_BEGIN_RING_AGP(xl,size)                                             \
    do { if ((xl)->errors) return;                                                              \
        if ((xl)->agp_pos > (NXN_LL_AGP_CMDBUF_SIZE-(unsigned)(size))) {                \
            NXN_agpFlush(xl); if ((xl)->errors) return;                                         \
        }                                                               \
    } while(0)
#define NXN_OUT_RING_AGP(xl, val)                       \
    do { if ((xl)->errors) return; if ((xl)->agp_pos >= NXN_LL_AGP_CMDBUF_SIZE) { (xl)->errors = 1; return; } (xl)->agp_buffer[(xl)->agp_pos++] = (val); } while (0)
#define NXN_OUT_RING_QW_AGP(xl, val1, val2)                     \
    do { if ((xl)->errors) return;                                              \
        if ((xl)->agp_pos > NXN_LL_AGP_CMDBUF_SIZE - 2) { (xl)->errors = 1; return; } (xl)->agp_buffer[(xl)->agp_pos++] = (val1);       \
        (xl)->agp_buffer[(xl)->agp_pos++] = (val2);     \
    } while (0)



static void
NXN_defaultQMatrices(NXN_ViaXvMCContext * ctx)
{
    int i;

    static const char intra[64] = {
        8, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37,
        19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
        22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58,
        26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83
    };

    for (i = 0; i < 64; ++i) {
        ctx->intra_quantiser_matrix[i] = intra[i];
        ctx->non_intra_quantiser_matrix[i] = 16;
    }
    ctx->intraLoaded = 0;
    ctx->nonIntraLoaded = 0;
}

static int
NXN_XvMCLoadQMatrix(NXN_Display * display, NXN_XvMCContext * context,
    const XvMCQMatrix * qmx)
{
    NXN_ViaXvMCContext * pViaXvMC;

    if ((display == NULL) || (context == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaXvMC = context->privData)) {
        return (NXN_error_base + XvMCBadContext);
    }

    NXN_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (qmx->load_intra_quantiser_matrix) {
        memcpy(pViaXvMC->intra_quantiser_matrix,
            qmx->intra_quantiser_matrix, sizeof(qmx->intra_quantiser_matrix));
        pViaXvMC->intraLoaded = 0;
    }

    if (qmx->load_non_intra_quantiser_matrix) {
        memcpy(pViaXvMC->non_intra_quantiser_matrix,
            qmx->non_intra_quantiser_matrix,
            sizeof(qmx->non_intra_quantiser_matrix));
        pViaXvMC->nonIntraLoaded = 0;
    }

    if (qmx->load_chroma_intra_quantiser_matrix) {
        memcpy(pViaXvMC->chroma_intra_quantiser_matrix,
            qmx->chroma_intra_quantiser_matrix,
            sizeof(qmx->chroma_intra_quantiser_matrix));
        pViaXvMC->chromaIntraLoaded = 0;
    }

    if (qmx->load_chroma_non_intra_quantiser_matrix) {
        memcpy(pViaXvMC->chroma_non_intra_quantiser_matrix,
            qmx->chroma_non_intra_quantiser_matrix,
            sizeof(qmx->chroma_non_intra_quantiser_matrix));
        pViaXvMC->chromaNonIntraLoaded = 0;
    }
    NXN_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);

    return Success;
}

static void
NXN_pciCommand(NXN_XvMCLowLevel * xl, unsigned offset, unsigned value, unsigned flags)
{
    if (xl->errors) return;
    if (xl->pci_pos > (NXN_LL_PCI_CMDBUF_SIZE - 2))
        NXN_pciFlush(xl);
    if (xl->errors) return;
    if (flags)
        xl->curWaitFlags |= flags;
    xl->pci_buffer[xl->pci_pos++] = (offset >> 2) | 0xF0000000;
    xl->pci_buffer[xl->pci_pos++] = value;
}

static void
NXN_viaMpegSetSurfaceStride(void *xlp, NXN_ViaXvMCContext * ctx)
{
    CARD32 y_stride = ctx->yStride;
    CARD32 uv_stride = y_stride >> 1;
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    NXN_BEGIN_RING_AGP(xl, 2);
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc50),
        (y_stride >> 3) | ((uv_stride >> 3) << 16));
    NXN_WAITFLAGS(xl, NXN_LL_MODE_DECODER_IDLE);
}

static void
NXN_viaMpegSetFB(void *xlp, unsigned i,
    unsigned yOffs, unsigned uOffs, unsigned vOffs)
{
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    i *= 12;
    NXN_BEGIN_RING_AGP(xl, 6);
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc20 + i), yOffs >> 3);
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc24 + i), uOffs >> 3);
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc28 + i), vOffs >> 3);
    NXN_WAITFLAGS(xl, NXN_LL_MODE_DECODER_IDLE);
}

static void
NXN_viaMpegBeginPicture(void *xlp, NXN_ViaXvMCContext * ctx,
    unsigned width, unsigned height, const XvMCMpegControl * control)
{

    unsigned j, mb_width, mb_height;
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    mb_width = (width + 15) >> 4;

    mb_height =
        ((control->mpeg_coding == XVMC_MPEG_2) &&
        (control->flags & XVMC_PROGRESSIVE_SEQUENCE)) ?
        2 * ((height + 31) >> 5) : (((height + 15) >> 4));

    NXN_BEGIN_RING_AGP(xl, 144);
    NXN_WAITFLAGS(xl, NXN_LL_MODE_DECODER_IDLE);

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc00),
        ((control->picture_structure & XVMC_FRAME_PICTURE) << 2) |
        ((control->picture_coding_type & 3) << 4) |
        ((control->flags & XVMC_ALTERNATE_SCAN) ? (1 << 6) : 0));

    if (!(ctx->intraLoaded)) {
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc5c), 0);
        for (j = 0; j < 64; j += 4) {
            NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc60),
                ctx->intra_quantiser_matrix[j] |
                (ctx->intra_quantiser_matrix[j + 1] << 8) |
                (ctx->intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->intraLoaded = 1;
    }

    if (!(ctx->nonIntraLoaded)) {
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc5c), 1);
        for (j = 0; j < 64; j += 4) {
            NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc60),
                ctx->non_intra_quantiser_matrix[j] |
                (ctx->non_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->non_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->non_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->nonIntraLoaded = 1;
    }

    if (!(ctx->chromaIntraLoaded)) {
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc5c), 2);
        for (j = 0; j < 64; j += 4) {
            NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc60),
                ctx->chroma_intra_quantiser_matrix[j] |
                (ctx->chroma_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->chroma_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->chroma_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->chromaIntraLoaded = 1;
    }

    if (!(ctx->chromaNonIntraLoaded)) {
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc5c), 3);
        for (j = 0; j < 64; j += 4) {
            NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc60),
                ctx->chroma_non_intra_quantiser_matrix[j] |
                (ctx->chroma_non_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->chroma_non_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->chroma_non_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->chromaNonIntraLoaded = 1;
    }

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc90),
        ((mb_width * mb_height) & 0x3fff) |
        ((control->flags & XVMC_PRED_DCT_FRAME) ? (1 << 14) : 0) |
        ((control->flags & XVMC_TOP_FIELD_FIRST) ? (1 << 15) : 0) |
        ((control->mpeg_coding == XVMC_MPEG_2) ? (1 << 16) : 0) |
        ((mb_width & 0xff) << 18));

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc94),
        ((control->flags & XVMC_CONCEALMENT_MOTION_VECTORS) ? 1 : 0) |
        ((control->flags & XVMC_Q_SCALE_TYPE) ? 2 : 0) |
        ((control->intra_dc_precision & 3) << 2) |
        (((1 + 0x100000 / mb_width) & 0xfffff) << 4) |
        ((control->flags & XVMC_INTRA_VLC_FORMAT) ? (1 << 24) : 0));

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc98),
        (((control->FHMV_range) & 0xf) << 0) |
        (((control->FVMV_range) & 0xf) << 4) |
        (((control->BHMV_range) & 0xf) << 8) |
        (((control->BVMV_range) & 0xf) << 12) |
        ((control->flags & XVMC_SECOND_FIELD) ? (1 << 20) : 0) |
        (0x0a6 << 16));

}

static void
NXN_viaMpegReset(void *xlp)
{
    int i, j;
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    NXN_BEGIN_RING_AGP(xl, 100);
    NXN_WAITFLAGS(xl, NXN_LL_MODE_DECODER_IDLE);

    for (i = 0; i < 14; i++)
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc08), 0);

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc98), 0x400000);

    for (i = 0; i < 6; i++) {
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc0c), 0x43 | 0x20);
        for (j = 0xc10; j < 0xc20; j += 4)
            NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(j), 0);
    }

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc0c), 0xc3 | 0x20);
    for (j = 0xc10; j < 0xc20; j += 4)
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(j), 0);

}

static void
NXN_viaMpegWriteSlice(void *xlp, CARD8 * slice, int nBytes, CARD32 sCode)
{
    int i, n, r;
    const unsigned char *buf;
    int count;
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    if (xl->errors & (NXN_LL_DECODER_TIMEDOUT |
            NXN_LL_IDCT_FIFO_ERROR | NXN_LL_SLICE_FIFO_ERROR | NXN_LL_SLICE_FAULT))
        return;

    n = nBytes >> 2;
    if (sCode)
        nBytes += 4;
    r = nBytes & 3;
    buf = slice;

    if (r)
        nBytes += 4 - r;

    nBytes += 8;

    NXN_BEGIN_RING_AGP(xl, 4);
    NXN_WAITFLAGS(xl, NXN_LL_MODE_DECODER_IDLE);

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xc9c), nBytes);

    if (sCode)
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xca0), sCode);

    i = 0;
    count = 0;

    do {
        count += (NXN_LL_AGP_CMDBUF_SIZE - 20) >> 1;
        count = (count > n) ? n : count;
        NXN_BEGIN_RING_AGP(xl, (count - i) << 1);

        for (; i < count; i++) {
            NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xca0), packet_take_word(&buf));
        }
    } while (i < n);

    NXN_BEGIN_RING_AGP(xl, 6);

    if (r) {
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xca0), packet_tail_word(buf, r));
    }
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xca0), 0);
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(0xca0), 0);

}

static void
NXN_viaBlit(void *xlp, unsigned bpp, unsigned srcBase,
    unsigned srcPitch, unsigned dstBase, unsigned dstPitch,
    unsigned w, unsigned h, int xdir, int ydir, unsigned blitMode,
    unsigned color)
{

    CARD32 dwGEMode = 0, srcY = 0, srcX, dstY = 0, dstX;
    CARD32 cmd;
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    if (!w || !h)
        return;

    switch (bpp) {
    case 16:
        dwGEMode |= NXN_VIA_GEM_16bpp;
        break;
    case 32:
        dwGEMode |= NXN_VIA_GEM_32bpp;
        break;
    default:
        dwGEMode |= NXN_VIA_GEM_8bpp;
        break;
    }

    srcX = srcBase & 31;
    dstX = dstBase & 31;
    switch (bpp) {
    case 16:
        dwGEMode |= NXN_VIA_GEM_16bpp;
        srcX >>= 2;
        dstX >>= 2;
        break;
    case 32:
        dwGEMode |= NXN_VIA_GEM_32bpp;
        srcX >>= 4;
        dstX >>= 4;
        break;
    default:
        dwGEMode |= NXN_VIA_GEM_8bpp;
        break;
    }

    NXN_BEGIN_RING_AGP(xl, 20);
    NXN_WAITFLAGS(xl, NXN_LL_MODE_2D);

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_GEMODE), dwGEMode);
    cmd = 0;

    if (xdir < 0) {
        cmd |= NXN_VIA_GEC_DECX;
        srcX += (w - 1);
        dstX += (w - 1);
    }
    if (ydir < 0) {
        cmd |= NXN_VIA_GEC_DECY;
        srcY += (h - 1);
        dstY += (h - 1);
    }

    switch (blitMode) {
    case NXN_VIABLIT_TRANSCOPY:
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_SRCCOLORKEY), color);
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_KEYCONTROL), 0x4000);
        cmd |= NXN_VIA_GEC_BLT | ((CARD32)NXN_VIA_BLIT_COPY << 24);
        break;
    case NXN_VIABLIT_FILL:
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_FGCOLOR), color);
        cmd |= NXN_VIA_GEC_BLT | NXN_VIA_GEC_FIXCOLOR_PAT | ((CARD32)NXN_VIA_BLIT_FILL << 24);
        break;
    default:
        NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_KEYCONTROL), 0x0);
        cmd |= NXN_VIA_GEC_BLT | ((CARD32)NXN_VIA_BLIT_COPY << 24);
    }

    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_SRCBASE), (srcBase & ~31) >> 3);
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_DSTBASE), (dstBase & ~31) >> 3);
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_PITCH), NXN_VIA_PITCH_ENABLE |
        (srcPitch >> 3) | (((dstPitch) >> 3) << 16));
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_SRCPOS), ((srcY << 16) | srcX));
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_DSTPOS), ((dstY << 16) | dstX));
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_DIMENSION),
        (((h - 1) << 16) | (w - 1)));
    NXN_OUT_RING_QW_AGP(xl, NXN_H1_ADDR(NXN_VIA_REG_GECMD), cmd);
}

static void
NXN_viaVideoSubPictureLocked(void *xlp, NXN_ViaXvMCSubPicture * pViaSubPic)
{

    unsigned i;
    CARD32 cWord;
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    for (i = 0; i < NXN_VIA_SUBPIC_PALETTE_SIZE; ++i) {
        NXN_pciCommand(xl, NXN_RAM_TABLE_CONTROL, pViaSubPic->palette[i],
            NXN_LL_MODE_VIDEO);
    }

    NXN_pciCommand(xl, NXN_SUBP_STARTADDR, pViaSubPic->offset, 0);
    cWord = (pViaSubPic->stride & NXN_SUBP_STRIDE_MASK) | NXN_SUBP_HQV_ENABLE;
    cWord |= (pViaSubPic->ia44) ? NXN_SUBP_IA44 : NXN_SUBP_AI44;
    NXN_pciCommand(xl, NXN_SUBP_CONTROL_STRIDE, cWord, 0);
}

static void
NXN_viaVideoSubPictureOffLocked(void *xlp)
{

    CARD32 stride;
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    stride = NXN_VIDIN(xl, NXN_SUBP_CONTROL_STRIDE);

    NXN_pciCommand(xl, NXN_SUBP_CONTROL_STRIDE, stride & ~NXN_SUBP_HQV_ENABLE,
        NXN_LL_MODE_VIDEO);
}

static void
NXN_viaVideoSetSWFLipLocked(void *xlp, unsigned yOffs, unsigned uOffs,
    unsigned vOffs, unsigned yStride, unsigned uvStride)
{
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    NXN_pciCommand(xl, NXN_HQV_SRC_STARTADDR_Y, yOffs, NXN_LL_MODE_VIDEO);
    NXN_pciCommand(xl, NXN_HQV_SRC_STARTADDR_U, uOffs, 0);
    NXN_pciCommand(xl, NXN_HQV_SRC_STARTADDR_V, vOffs, 0);
}

static void
NXN_viaVideoSWFlipLocked(void *xlp, unsigned flags, int progressiveSequence)
{
    CARD32 andWd, orWd;
    NXN_XvMCLowLevel *xl = (NXN_XvMCLowLevel *) xlp;

    andWd = 0;
    orWd = 0;

    if ((flags & XVMC_FRAME_PICTURE) == XVMC_BOTTOM_FIELD) {
        andWd = 0xFFFFFFFFU;
        orWd = NXN_HQV_FIELD_UV |
            NXN_HQV_DEINTERLACE |
            NXN_HQV_FIELD_2_FRAME |
            NXN_HQV_FRAME_2_FIELD |
            NXN_HQV_SW_FLIP | NXN_HQV_FLIP_ODD | NXN_HQV_FLIP_STATUS | NXN_HQV_SUBPIC_FLIP;
    } else if ((flags & XVMC_FRAME_PICTURE) == XVMC_TOP_FIELD) {
        andWd = ~NXN_HQV_FLIP_ODD;
        orWd = NXN_HQV_FIELD_UV |
            NXN_HQV_DEINTERLACE |
            NXN_HQV_FIELD_2_FRAME |
            NXN_HQV_FRAME_2_FIELD |
            NXN_HQV_SW_FLIP | NXN_HQV_FLIP_STATUS | NXN_HQV_SUBPIC_FLIP;
    } else if ((flags & XVMC_FRAME_PICTURE) == XVMC_FRAME_PICTURE) {
        andWd = ~(NXN_HQV_DEINTERLACE |
            NXN_HQV_FRAME_2_FIELD | NXN_HQV_FIELD_2_FRAME | NXN_HQV_FIELD_UV);
        orWd = NXN_HQV_SW_FLIP | NXN_HQV_FLIP_STATUS | NXN_HQV_SUBPIC_FLIP;
    }
    if (progressiveSequence) {
        andWd &= ~NXN_HQV_FIELD_UV;
        orWd &= ~NXN_HQV_FIELD_UV;
    }

    NXN_pciCommand(xl, NXN_HQV_CONTROL, (NXN_VIDIN(xl,
                NXN_HQV_CONTROL) & andWd) | orWd, 0);
}
#undef NXN_BEGIN_RING_AGP
#undef NXN_H1_ADDR
#undef NXN_HQV_CONTROL
#undef NXN_HQV_DEINTERLACE
#undef NXN_HQV_FIELD_2_FRAME
#undef NXN_HQV_FIELD_UV
#undef NXN_HQV_FLIP_ODD
#undef NXN_HQV_FLIP_STATUS
#undef NXN_HQV_FRAME_2_FIELD
#undef NXN_HQV_SRC_STARTADDR_U
#undef NXN_HQV_SRC_STARTADDR_V
#undef NXN_HQV_SRC_STARTADDR_Y
#undef NXN_HQV_SUBPIC_FLIP
#undef NXN_HQV_SW_FLIP
#undef NXN_LL_AGP_CMDBUF_SIZE
#undef NXN_LL_DECODER_TIMEDOUT
#undef NXN_LL_IDCT_FIFO_ERROR
#undef NXN_LL_MODE_2D
#undef NXN_LL_MODE_DECODER_IDLE
#undef NXN_LL_MODE_VIDEO
#undef NXN_LL_PCI_CMDBUF_SIZE
#undef NXN_LL_SLICE_FAULT
#undef NXN_LL_SLICE_FIFO_ERROR
#undef NXN_OUT_RING_AGP
#undef NXN_OUT_RING_QW_AGP
#undef NXN_RAM_TABLE_CONTROL
#undef NXN_SUBP_AI44
#undef NXN_SUBP_CONTROL_STRIDE
#undef NXN_SUBP_HQV_ENABLE
#undef NXN_SUBP_IA44
#undef NXN_SUBP_STARTADDR
#undef NXN_SUBP_STRIDE_MASK
#undef NXN_VIABLIT_FILL
#undef NXN_VIABLIT_TRANSCOPY
#undef NXN_VIA_BLIT_COPY
#undef NXN_VIA_BLIT_FILL
#undef NXN_VIA_GEC_BLT
#undef NXN_VIA_GEC_DECX
#undef NXN_VIA_GEC_DECY
#undef NXN_VIA_GEC_FIXCOLOR_PAT
#undef NXN_VIA_GEM_16bpp
#undef NXN_VIA_GEM_32bpp
#undef NXN_VIA_GEM_8bpp
#undef NXN_VIA_PITCH_ENABLE
#undef NXN_VIA_REG_DIMENSION
#undef NXN_VIA_REG_DSTBASE
#undef NXN_VIA_REG_DSTPOS
#undef NXN_VIA_REG_FGCOLOR
#undef NXN_VIA_REG_GECMD
#undef NXN_VIA_REG_GEMODE
#undef NXN_VIA_REG_KEYCONTROL
#undef NXN_VIA_REG_PITCH
#undef NXN_VIA_REG_SRCBASE
#undef NXN_VIA_REG_SRCCOLORKEY
#undef NXN_VIA_REG_SRCPOS
#undef NXN_VIA_SUBPIC_PALETTE_SIZE
#undef NXN_WAITFLAGS
#undef NXN_error_base
#undef NXN_ppthread_mutex_lock
#undef NXN_ppthread_mutex_unlock
