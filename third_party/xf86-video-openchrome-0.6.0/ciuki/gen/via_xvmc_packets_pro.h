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

#define NXP_LL_AGP_CMDBUF_SIZE (4096*2)

#define NXP_LL_MODE_DECODER_IDLE 0x02

#define NXP_LL_DECODER_TIMEDOUT 0x00000001

#define NXP_LL_IDCT_FIFO_ERROR 0x00000002

#define NXP_LL_SLICE_FIFO_ERROR 0x00000004

#define NXP_LL_SLICE_FAULT 0x00000008

#define NXP_HQV_CONTROL 0x3D0

#define NXP_HQV_DEINTERLACE 0x00010000

#define NXP_HQV_ENABLE 0x08000000

#define NXP_HQV_FIELD_2_FRAME 0x00020000

#define NXP_HQV_FIELD_UV 0x00100000

#define NXP_HQV_FLIP_ODD 0x00000020

#define NXP_HQV_FRAME_2_FIELD 0x00040000

#define NXP_HQV_GEN_IRQ 0x00000080

#define NXP_HQV_SUBPIC_FLIP 0x00008000

#define NXP_HQV_SW_FLIP 0x00000010

#define NXP_LL_MODE_2D 0x08

#define NXP_LL_MODE_VIDEO 0x04

#define NXP_RAM_TABLE_CONTROL 0x3C8

#define NXP_REG_HQV1_INDEX 0x00001000

#define NXP_SUBP_AI44 0x00000000

#define NXP_SUBP_CONTROL_STRIDE 0x3C0

#define NXP_SUBP_HQV_ENABLE 0x00010000

#define NXP_SUBP_IA44 0x00020000

#define NXP_SUBP_STARTADDR 0x3C4

#define NXP_SUBP_STRIDE_MASK 0x00001fff

#define NXP_VIABLIT_FILL 2

#define NXP_VIABLIT_TRANSCOPY 0

#define NXP_VIA_BLIT_COPY 0xCC

#define NXP_VIA_BLIT_FILL 0xF0

#define NXP_VIA_GEC_BLT 0x00000001

#define NXP_VIA_GEC_DECX 0x00008000

#define NXP_VIA_GEC_DECY 0x00004000

#define NXP_VIA_GEC_FIXCOLOR_PAT 0x00002000

#define NXP_VIA_GEM_16bpp 0x00000100

#define NXP_VIA_GEM_32bpp 0x00000300

#define NXP_VIA_GEM_8bpp 0x00000000

#define NXP_VIA_PITCH_ENABLE 0x80000000

#define NXP_VIA_REG_DIMENSION 0x010  /* width and height */

#define NXP_VIA_REG_DSTBASE 0x034

#define NXP_VIA_REG_DSTPOS 0x00C

#define NXP_VIA_REG_FGCOLOR 0x018

#define NXP_VIA_REG_GECMD 0x000

#define NXP_VIA_REG_GEMODE 0x004

#define NXP_VIA_REG_KEYCONTROL 0x02C

#define NXP_VIA_REG_PITCH 0x038

#define NXP_VIA_REG_SRCBASE 0x030

#define NXP_VIA_REG_SRCCOLORKEY 0x01C

#define NXP_VIA_REG_SRCPOS 0x008

#define NXP_VIA_SUBPIC_PALETTE_SIZE 16     /*Number of colors in subpicture palette */

#define NXP_VIA_AGP_HEADER5 0xFE040000

#define NXP_VIA_AGP_HEADER6 0xFE050000

#define NXP_TRUE 1

#define NXP_FALSE 0

#define NXP_Bool int

enum { NXP_native_subpicture_control = NXP_REG_HQV1_INDEX | NXP_SUBP_CONTROL_STRIDE, NXP_native_subpicture_address = NXP_REG_HQV1_INDEX | NXP_SUBP_STARTADDR, NXP_native_subpicture_enable = NXP_SUBP_HQV_ENABLE };

typedef struct {
    unsigned yStride;
    unsigned char intra_quantiser_matrix[64], non_intra_quantiser_matrix[64];
    unsigned char chroma_intra_quantiser_matrix[64], chroma_non_intra_quantiser_matrix[64];
    int intraLoaded, nonIntraLoaded, chromaIntraLoaded, chromaNonIntraLoaded;
} NXP_ViaXvMCContext;
typedef struct {
    CARD32 palette[16]; unsigned offset, stride; int ia44;
} NXP_ViaXvMCSubPicture;
/* A packet entry already owns this encoder exclusively; no callback runs
 * during quantizer copying. Borrow that exclusion for the original mutex. */
typedef struct chrome_xvmc_packets NXP_Display;
typedef struct { NXP_ViaXvMCContext *privData; } NXP_XvMCContext;
#define NXP_error_base BadValue
#define NXP_ppthread_mutex_lock(arg) ((void)display)
#define NXP_ppthread_mutex_unlock(arg) ((void)display)


#define NXP_HQV_SHADOW_BASE 0x3CC
#define NXP_HQV_SHADOW_SIZE 13

#define NXP_SETHQVSHADOW(shadow, offset, value)                         \
    do {                                                                \
        NXP_HQVRegister *r = (shadow) + (((offset) - NXP_HQV_SHADOW_BASE) >> 2); \
        r->data = (value);                                              \
        r->set = NXP_TRUE;                                                      \
    } while(0)

#define NXP_GETHQVSHADOW(shadow, offset)  ((shadow)[(offset - NXP_HQV_SHADOW_BASE) >> 2].data)


typedef struct { CARD32 data; int set; } NXP_HQVRegister;
#define NXP_hqvShadow (xl->shadow)


struct NXP__XvMCLowLevel;
typedef struct NXP__ViaCommandBuffer {
    CARD32 *buf; CARD32 waitFlags; unsigned pos, bufSize;
    unsigned mode; int header_start, rindex;
    void (*flushFunc)(struct NXP__ViaCommandBuffer *, struct NXP__XvMCLowLevel *);
    struct NXP__XvMCLowLevel *owner;
} NXP_ViaCommandBuffer;
typedef struct NXP__XvMCLowLevel {
    NXP_ViaCommandBuffer agpBuf, *videoBuf; unsigned errors;
    struct chrome_xvmc_packets *transport;
    NXP_HQVRegister shadow[NXP_HQV_SHADOW_SIZE];
} NXP_XvMCLowLevel;
static void NXP_agpFlush(NXP_ViaCommandBuffer *, NXP_XvMCLowLevel *);
static void NXP_syncDMA(NXP_XvMCLowLevel *, unsigned);
static void NXP_syncVideo(NXP_XvMCLowLevel *, unsigned);
static CARD32 NXP_VIDIN(NXP_XvMCLowLevel *, unsigned);


#define NXP_H1_ADDR(val) (((val) >> 2) | 0xF0000000)
#define NXP_WAITFLAGS(cb, flags)                        \
    (cb)->waitFlags |= (flags)
#define NXP_BEGIN_RING_AGP(cb, xl, size)                                        \
    do { if ((xl)->errors) return;                                                              \
        if ((cb)->pos > ((cb)->bufSize-(size))) {                       \
            cb->flushFunc(cb, xl); if ((xl)->errors) return;                                    \
        }                                                               \
    } while(0)
#define NXP_OUT_RING_AGP(cb, val) do{ if ((cb)->owner->errors) return;                  \
        if ((cb)->pos >= (cb)->bufSize) { (cb)->owner->errors = 1; return; } (cb)->buf[(cb)->pos++] = (val);    \
  } while(0);

#define NXP_OUT_RING_QW_AGP(cb, val1, val2)                     \
    do { if ((cb)->owner->errors) return;                                               \
        if ((cb)->pos > (cb)->bufSize - 2) { (cb)->owner->errors = 1; return; } (cb)->buf[(cb)->pos++] = (val1);        \
        (cb)->buf[(cb)->pos++] = (val2);        \
    } while (0)

#define NXP_BEGIN_HEADER5_AGP(cb, xl, index)    \
    do { if ((xl)->errors) return;                                      \
        NXP_BEGIN_RING_AGP(cb, xl, 8);          \
        (cb)->mode = NXP_VIA_AGP_HEADER5;               \
        (cb)->rindex = (index);                 \
        (cb)->header_start = (cb)->pos;         \
        (cb)->pos += 4;                         \
    } while (0)

#define NXP_BEGIN_HEADER6_AGP(cb, xl)           \
    do { if ((xl)->errors) return;                                      \
        NXP_BEGIN_RING_AGP(cb, xl, 8);          \
        (cb)->mode = NXP_VIA_AGP_HEADER6;       \
        (cb)->header_start = (cb)->pos; \
        (cb)->pos += 4;                 \
    } while (0)

#define NXP_BEGIN_HEADER5_DATA(cb, xl, size, index)                             \
    do { if ((xl)->errors) return;                                                              \
        if ((cb)->pos > ((cb)->bufSize - ((size) + 16))) {              \
            cb->flushFunc(cb, xl); if ((xl)->errors) return;                                    \
            NXP_BEGIN_HEADER5_AGP(cb, xl, index);                               \
        } else if ((cb)->mode && (((cb)->mode != NXP_VIA_AGP_HEADER5) ||        \
                                  ((cb)->rindex != index))) {           \
            NXP_finish_header_agp(cb);                                  \
            NXP_BEGIN_HEADER5_AGP((cb), xl, (index));                   \
        } else if (cb->mode != NXP_VIA_AGP_HEADER5) {                   \
            NXP_BEGIN_HEADER5_AGP((cb), xl, (index));                   \
        }                                                               \
    }while(0)

#define NXP_BEGIN_HEADER6_DATA(cb, xl, size)                            \
    do{ if ((xl)->errors) return;                                                                       \
        if ((cb)->pos > (cb->bufSize-(((size) << 1) + 16))) {           \
            cb->flushFunc(cb, xl); if ((xl)->errors) return;                                    \
            NXP_BEGIN_HEADER6_AGP(cb, xl);                                      \
        } else  if ((cb)->mode && ((cb)->mode != NXP_VIA_AGP_HEADER6)) {        \
            NXP_finish_header_agp(cb);                                  \
            NXP_BEGIN_HEADER6_AGP(cb, xl);                                      \
        }                                                               \
        else if ((cb->mode != NXP_VIA_AGP_HEADER6)) {                   \
            NXP_BEGIN_HEADER6_AGP(cb, (xl));                            \
        }                                                               \
    }while(0)



static void
NXP_defaultQMatrices(NXP_ViaXvMCContext * ctx)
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
NXP_XvMCLoadQMatrix(NXP_Display * display, NXP_XvMCContext * context,
    const XvMCQMatrix * qmx)
{
    NXP_ViaXvMCContext * pViaXvMC;

    if ((display == NULL) || (context == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaXvMC = context->privData)) {
        return (NXP_error_base + XvMCBadContext);
    }

    NXP_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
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
    NXP_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);

    return Success;
}

static void
NXP_finish_header_agp(NXP_ViaCommandBuffer * cb)
{
    int numDWords, i;

    CARD32 *hb;

    if (!cb->mode)
        return;
    numDWords = cb->pos - cb->header_start - 4;
    hb = cb->buf + cb->header_start;
    switch (cb->mode) {
    case NXP_VIA_AGP_HEADER5:
        hb[0] = NXP_VIA_AGP_HEADER5 | cb->rindex;
        hb[1] = numDWords;
        hb[2] = 0x00F50000;            /* SW debug flag. (?) */
        break;
    default:
        hb[0] = NXP_VIA_AGP_HEADER6;
        hb[1] = numDWords >> 1;
        hb[2] = 0x00F60000;            /* SW debug flag. (?) */
        break;
    }
    hb[3] = 0;
    if (numDWords & 3) {
        for (i = 0; i < (4 - (numDWords & 3)); ++i)
            NXP_OUT_RING_AGP(cb, 0x00000000);
    }
    cb->mode = 0;
}

static void
NXP_initHQVShadow(NXP_HQVRegister * r)
{
    int i;

    for (i = 0; i < NXP_HQV_SHADOW_SIZE; ++i) {
        r->data = 0;
        r++->set = NXP_FALSE;
    }
}

static void
NXP_setHQVDeblocking(NXP_HQVRegister * shadow, NXP_Bool on, NXP_Bool lowPass)
{
    CARD32 tmp = NXP_GETHQVSHADOW(shadow, 0x3DC);

    if (!on) {
        tmp &= ~(1 << 27);
        NXP_SETHQVSHADOW(shadow, 0x3DC, tmp);
        return;
    }

    tmp |= (8 << 16) | (1 << 27);
    if (lowPass)
        tmp |= (1 << 26);
    NXP_SETHQVSHADOW(shadow, 0x3DC, tmp);

    tmp = NXP_GETHQVSHADOW(shadow, 0x3D4);
    tmp |= (6 << 27);
    NXP_SETHQVSHADOW(shadow, 0x3D4, tmp);

    tmp = NXP_GETHQVSHADOW(shadow, 0x3D8);
    tmp |= ((CARD32)19 << 27);
    NXP_SETHQVSHADOW(shadow, 0x3D8, tmp);
}

static void
NXP_setHQVStartAddress(NXP_HQVRegister * shadow, unsigned yOffs, unsigned uOffs,
    unsigned stride, unsigned format)
{
    CARD32 tmp = NXP_GETHQVSHADOW(shadow, 0x3D4);

    tmp |= yOffs & 0x03FFFFF0;
    NXP_SETHQVSHADOW(shadow, 0x3D4, tmp);
    tmp = NXP_GETHQVSHADOW(shadow, 0x3D8);
    tmp |= uOffs & 0x03FFFFF0;
    NXP_SETHQVSHADOW(shadow, 0x3D8, tmp);
    tmp = NXP_GETHQVSHADOW(shadow, 0x3F8);
    tmp |= (stride & 0x1FF8);
    NXP_SETHQVSHADOW(shadow, 0x3F8, tmp);
    tmp = NXP_GETHQVSHADOW(shadow, 0x3D0);

    if (format == 0) {
        /*
         * NV12
         */
        tmp |= ((CARD32)0x0C << 28);
    } else if (format == 1) {
        /*
         * RGB16
         */
        tmp |= (0x02 << 28);
    } else if (format == 2) {
        /*
         * RGB32
         */
        ;
    }
    NXP_SETHQVSHADOW(shadow, 0x3D0, tmp);
}

static void
NXP_setHQVDeinterlacing(NXP_HQVRegister * shadow, CARD32 frameType)
{
    CARD32 tmp = NXP_GETHQVSHADOW(shadow, 0x3D0);

    if ((frameType & XVMC_FRAME_PICTURE) == XVMC_TOP_FIELD) {
        tmp |= NXP_HQV_FIELD_UV |
            NXP_HQV_DEINTERLACE | NXP_HQV_FIELD_2_FRAME | NXP_HQV_FRAME_2_FIELD;
    } else if ((frameType & XVMC_FRAME_PICTURE) == XVMC_BOTTOM_FIELD) {
        tmp |= NXP_HQV_FIELD_UV |
            NXP_HQV_DEINTERLACE |
            NXP_HQV_FIELD_2_FRAME | NXP_HQV_FRAME_2_FIELD | NXP_HQV_FLIP_ODD;
    }
    NXP_SETHQVSHADOW(shadow, 0x3D0, tmp);
}

static void
NXP_setHQVTripleBuffer(NXP_HQVRegister * shadow, NXP_Bool on)
{
    CARD32 tmp = NXP_GETHQVSHADOW(shadow, 0x3D0);

    if (on)
        tmp |= (1 << 26);
    else
        tmp &= ~(1 << 26);
    NXP_SETHQVSHADOW(shadow, 0x3D0, tmp);
}

static void
NXP_uploadHQVShadow(NXP_XvMCLowLevel * xl, unsigned offset, NXP_HQVRegister * shadow,
    NXP_Bool flip)
{
    int i;
    CARD32 tmp;
    NXP_ViaCommandBuffer *cb = xl->videoBuf;

    NXP_BEGIN_HEADER6_DATA(cb, xl, NXP_HQV_SHADOW_SIZE);
    NXP_WAITFLAGS(cb, NXP_LL_MODE_VIDEO);

    if (shadow[0].set)
        NXP_OUT_RING_QW_AGP(cb, 0x3CC + offset, 0);

    for (i = 2; i < NXP_HQV_SHADOW_SIZE; ++i) {
        if (shadow[i].set) {
            NXP_OUT_RING_QW_AGP(cb, offset + NXP_HQV_SHADOW_BASE + (i << 2),
                shadow[i].data);
            shadow[i].set = NXP_FALSE;
        }
    }

    /*
     * Finally the control register for flip.
     */

    if (flip) {
        tmp = NXP_GETHQVSHADOW(shadow, 0x3D0);
        NXP_OUT_RING_QW_AGP(cb, offset + NXP_HQV_CONTROL,
            NXP_HQV_ENABLE | NXP_HQV_GEN_IRQ | NXP_HQV_SUBPIC_FLIP | NXP_HQV_SW_FLIP | tmp);
    }
    shadow[0].set = NXP_FALSE;
    shadow[1].set = NXP_FALSE;
}

static void
NXP_viaMpegSetSurfaceStride(void *xlp, NXP_ViaXvMCContext * ctx)
{
    CARD32 y_stride = ctx->yStride;
    CARD32 uv_stride = y_stride >> 1;
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;
    NXP_ViaCommandBuffer *cb = &xl->agpBuf;

    NXP_BEGIN_HEADER6_DATA(cb, xl, 1);
    NXP_OUT_RING_QW_AGP(cb, 0xc50, (y_stride >> 3) | ((uv_stride >> 3) << 16));
    NXP_WAITFLAGS(cb, NXP_LL_MODE_DECODER_IDLE);
}

static void
NXP_viaMpegSetFB(void *xlp, unsigned i,
    unsigned yOffs, unsigned uOffs, unsigned vOffs)
{
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;
    NXP_ViaCommandBuffer *cb = &xl->agpBuf;

    i *= (4 * 2);
    NXP_BEGIN_HEADER6_DATA(cb, xl, 2);
    NXP_OUT_RING_QW_AGP(cb, 0xc28 + i, yOffs >> 3);
    NXP_OUT_RING_QW_AGP(cb, 0xc2c + i, vOffs >> 3);

    NXP_WAITFLAGS(cb, NXP_LL_MODE_DECODER_IDLE);
}

static void
NXP_viaMpegBeginPicture(void *xlp, NXP_ViaXvMCContext * ctx,
    unsigned width, unsigned height, const XvMCMpegControl * control)
{

    unsigned j, mb_width, mb_height;
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;
    NXP_ViaCommandBuffer *cb = &xl->agpBuf;

    mb_width = (width + 15) >> 4;

    mb_height =
        ((control->mpeg_coding == XVMC_MPEG_2) &&
        (control->flags & XVMC_PROGRESSIVE_SEQUENCE)) ?
        2 * ((height + 31) >> 5) : (((height + 15) >> 4));

    NXP_BEGIN_HEADER6_DATA(cb, xl, 72);
    NXP_WAITFLAGS(cb, NXP_LL_MODE_DECODER_IDLE);

    NXP_OUT_RING_QW_AGP(cb, 0xc00,
        ((control->picture_structure & XVMC_FRAME_PICTURE) << 2) |
        ((control->picture_coding_type & 3) << 4) |
        ((control->flags & XVMC_ALTERNATE_SCAN) ? (1 << 6) : 0));

    if (!(ctx->intraLoaded)) {
        NXP_OUT_RING_QW_AGP(cb, 0xc5c, 0);
        for (j = 0; j < 64; j += 4) {
            NXP_OUT_RING_QW_AGP(cb, 0xc60,
                ctx->intra_quantiser_matrix[j] |
                (ctx->intra_quantiser_matrix[j + 1] << 8) |
                (ctx->intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->intraLoaded = 1;
    }

    if (!(ctx->nonIntraLoaded)) {
        NXP_OUT_RING_QW_AGP(cb, 0xc5c, 1);
        for (j = 0; j < 64; j += 4) {
            NXP_OUT_RING_QW_AGP(cb, 0xc60,
                ctx->non_intra_quantiser_matrix[j] |
                (ctx->non_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->non_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->non_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->nonIntraLoaded = 1;
    }

    if (!(ctx->chromaIntraLoaded)) {
        NXP_OUT_RING_QW_AGP(cb, 0xc5c, 2);
        for (j = 0; j < 64; j += 4) {
            NXP_OUT_RING_QW_AGP(cb, 0xc60,
                ctx->chroma_intra_quantiser_matrix[j] |
                (ctx->chroma_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->chroma_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->chroma_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->chromaIntraLoaded = 1;
    }

    if (!(ctx->chromaNonIntraLoaded)) {
        NXP_OUT_RING_QW_AGP(cb, 0xc5c, 3);
        for (j = 0; j < 64; j += 4) {
            NXP_OUT_RING_QW_AGP(cb, 0xc60,
                ctx->chroma_non_intra_quantiser_matrix[j] |
                (ctx->chroma_non_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->chroma_non_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->chroma_non_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->chromaNonIntraLoaded = 1;
    }

    NXP_OUT_RING_QW_AGP(cb, 0xc90,
        ((mb_width * mb_height) & 0x3fff) |
        ((control->flags & XVMC_PRED_DCT_FRAME) ? (1 << 14) : 0) |
        ((control->flags & XVMC_TOP_FIELD_FIRST) ? (1 << 15) : 0) |
        ((control->mpeg_coding == XVMC_MPEG_2) ? (1 << 16) : 0) |
        ((mb_width & 0xff) << 18));

    NXP_OUT_RING_QW_AGP(cb, 0xc94,
        ((control->flags & XVMC_CONCEALMENT_MOTION_VECTORS) ? 1 : 0) |
        ((control->flags & XVMC_Q_SCALE_TYPE) ? 2 : 0) |
        ((control->intra_dc_precision & 3) << 2) |
        (((1 + 0x100000 / mb_width) & 0xfffff) << 4) |
        ((control->flags & XVMC_INTRA_VLC_FORMAT) ? (1 << 24) : 0));

    NXP_OUT_RING_QW_AGP(cb, 0xc98,
        (((control->FHMV_range) & 0xf) << 0) |
        (((control->FVMV_range) & 0xf) << 4) |
        (((control->BHMV_range) & 0xf) << 8) |
        (((control->BVMV_range) & 0xf) << 12) |
        ((control->flags & XVMC_SECOND_FIELD) ? (1 << 20) : 0) |
        (0x0a6 << 16));

}

static void
NXP_viaMpegReset(void *xlp)
{
    int i, j;
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;
    NXP_ViaCommandBuffer *cb = &xl->agpBuf;

    NXP_BEGIN_HEADER6_DATA(cb, xl, 99);
    NXP_WAITFLAGS(cb, NXP_LL_MODE_DECODER_IDLE);

    NXP_OUT_RING_QW_AGP(cb, 0xcf0, 0);

    for (i = 0; i < 6; i++) {
        NXP_OUT_RING_QW_AGP(cb, 0xcc0, 0);
        NXP_OUT_RING_QW_AGP(cb, 0xc0c, 0x43 | 0x20);
        for (j = 0xc10; j < 0xc20; j += 4)
            NXP_OUT_RING_QW_AGP(cb, j, 0);
    }

    NXP_OUT_RING_QW_AGP(cb, 0xc0c, 0x1c3);
    for (j = 0xc10; j < 0xc20; j += 4)
        NXP_OUT_RING_QW_AGP(cb, j, 0);

    for (i = 0; i < 19; i++)
        NXP_OUT_RING_QW_AGP(cb, 0xc08, 0);

    NXP_OUT_RING_QW_AGP(cb, 0xc98, 0x400000);

    for (i = 0; i < 6; i++) {
        NXP_OUT_RING_QW_AGP(cb, 0xcc0, 0);
        NXP_OUT_RING_QW_AGP(cb, 0xc0c, 0x1c3 | 0x20);
        for (j = 0xc10; j < 0xc20; j += 4)
            NXP_OUT_RING_QW_AGP(cb, j, 0);
    }
    NXP_OUT_RING_QW_AGP(cb, 0xcf0, 0);

}

static void
NXP_viaMpegWriteSlice(void *xlp, CARD8 * slice, int nBytes, CARD32 sCode)
{
    int i, n, r;
    const unsigned char *buf;
    int count;
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;
    NXP_ViaCommandBuffer *cb = &xl->agpBuf;

    if (xl->errors & (NXP_LL_DECODER_TIMEDOUT |
            NXP_LL_IDCT_FIFO_ERROR | NXP_LL_SLICE_FIFO_ERROR | NXP_LL_SLICE_FAULT))
        return;

    n = nBytes >> 2;
    if (sCode)
        nBytes += 4;
    r = nBytes & 3;
    buf = slice;

    if (r)
        nBytes += 4 - r;

    nBytes += 8;

    NXP_BEGIN_HEADER6_DATA(cb, xl, 2);
    NXP_WAITFLAGS(cb, NXP_LL_MODE_DECODER_IDLE);
    NXP_OUT_RING_QW_AGP(cb, 0xc9c, nBytes);

    if (sCode)
        NXP_OUT_RING_QW_AGP(cb, 0xca0, sCode);

    i = 0;
    count = 0;

    do {
        count += (NXP_LL_AGP_CMDBUF_SIZE - 20);
        count = (count > n) ? n : count;
        NXP_BEGIN_HEADER5_DATA(cb, xl, (count - i), 0xca0);

        for (; i < count; i++) {
            NXP_OUT_RING_AGP(cb, packet_take_word(&buf));
        }
        NXP_finish_header_agp(cb);
    } while (i < n);

    NXP_BEGIN_HEADER5_DATA(cb, xl, 3, 0xca0);

    if (r) {
        NXP_OUT_RING_AGP(cb, packet_tail_word(buf, r));
    }
    NXP_OUT_RING_AGP(cb, 0);
    NXP_OUT_RING_AGP(cb, 0);
    NXP_finish_header_agp(cb);
}

static void
NXP_viaBlit(void *xlp, unsigned bpp, unsigned srcBase,
    unsigned srcPitch, unsigned dstBase, unsigned dstPitch,
    unsigned w, unsigned h, int xdir, int ydir, unsigned blitMode,
    unsigned color)
{

    CARD32 dwGEMode = 0, srcY = 0, srcX, dstY = 0, dstX;
    CARD32 cmd;
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;
    NXP_ViaCommandBuffer *cb = &xl->agpBuf;

    if (!w || !h)
        return;

    NXP_finish_header_agp(cb);

    switch (bpp) {
    case 16:
        dwGEMode |= NXP_VIA_GEM_16bpp;
        break;
    case 32:
        dwGEMode |= NXP_VIA_GEM_32bpp;
        break;
    default:
        dwGEMode |= NXP_VIA_GEM_8bpp;
        break;
    }

    srcX = srcBase & 31;
    dstX = dstBase & 31;
    switch (bpp) {
    case 16:
        dwGEMode |= NXP_VIA_GEM_16bpp;
        srcX >>= 2;
        dstX >>= 2;
        break;
    case 32:
        dwGEMode |= NXP_VIA_GEM_32bpp;
        srcX >>= 4;
        dstX >>= 4;
        break;
    default:
        dwGEMode |= NXP_VIA_GEM_8bpp;
        break;
    }

    NXP_BEGIN_RING_AGP(cb, xl, 20);
    NXP_WAITFLAGS(cb, NXP_LL_MODE_2D);

    NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_GEMODE), dwGEMode);
    cmd = 0;

    if (xdir < 0) {
        cmd |= NXP_VIA_GEC_DECX;
        srcX += (w - 1);
        dstX += (w - 1);
    }
    if (ydir < 0) {
        cmd |= NXP_VIA_GEC_DECY;
        srcY += (h - 1);
        dstY += (h - 1);
    }

    switch (blitMode) {
    case NXP_VIABLIT_TRANSCOPY:
        NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_SRCCOLORKEY), color);
        NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_KEYCONTROL), 0x4000);
        cmd |= NXP_VIA_GEC_BLT | ((CARD32)NXP_VIA_BLIT_COPY << 24);
        break;
    case NXP_VIABLIT_FILL:
        NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_FGCOLOR), color);
        cmd |= NXP_VIA_GEC_BLT | NXP_VIA_GEC_FIXCOLOR_PAT | ((CARD32)NXP_VIA_BLIT_FILL << 24);
        break;
    default:
        NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_KEYCONTROL), 0x0);
        cmd |= NXP_VIA_GEC_BLT | ((CARD32)NXP_VIA_BLIT_COPY << 24);
    }

    NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_SRCBASE), (srcBase & ~31) >> 3);
    NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_DSTBASE), (dstBase & ~31) >> 3);
    NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_PITCH), NXP_VIA_PITCH_ENABLE |
        (srcPitch >> 3) | (((dstPitch) >> 3) << 16));
    NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_SRCPOS), ((srcY << 16) | srcX));
    NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_DSTPOS), ((dstY << 16) | dstX));
    NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_DIMENSION),
        (((h - 1) << 16) | (w - 1)));
    NXP_OUT_RING_QW_AGP(cb, NXP_H1_ADDR(NXP_VIA_REG_GECMD), cmd);
}

static void
NXP_viaVideoSubPictureLocked(void *xlp, NXP_ViaXvMCSubPicture * pViaSubPic)
{

    unsigned i;
    CARD32 cWord;
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;
    int proReg = NXP_REG_HQV1_INDEX;
    NXP_ViaCommandBuffer *cb = xl->videoBuf;

    if (xl->videoBuf == &xl->agpBuf)
        NXP_syncDMA(xl, 1);
    NXP_WAITFLAGS(cb, NXP_LL_MODE_VIDEO);
    NXP_BEGIN_HEADER6_DATA(cb, xl, NXP_VIA_SUBPIC_PALETTE_SIZE + 2);
    for (i = 0; i < NXP_VIA_SUBPIC_PALETTE_SIZE; ++i) {
        NXP_OUT_RING_QW_AGP(cb, proReg | NXP_RAM_TABLE_CONTROL,
            pViaSubPic->palette[i]);
    }

    cWord = (pViaSubPic->stride & NXP_SUBP_STRIDE_MASK) | NXP_SUBP_HQV_ENABLE;
    cWord |= (pViaSubPic->ia44) ? NXP_SUBP_IA44 : NXP_SUBP_AI44;
    NXP_OUT_RING_QW_AGP(cb, proReg | NXP_SUBP_STARTADDR, pViaSubPic->offset);
    NXP_OUT_RING_QW_AGP(cb, proReg | NXP_SUBP_CONTROL_STRIDE, cWord);
}

static void
NXP_viaVideoSubPictureOffLocked(void *xlp)
{

    CARD32 stride;
    int proReg = NXP_REG_HQV1_INDEX;
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;
    NXP_ViaCommandBuffer *cb = xl->videoBuf;

    if (xl->videoBuf == &xl->agpBuf)
        NXP_syncDMA(xl, 1);
    stride = NXP_VIDIN(xl, proReg | NXP_SUBP_CONTROL_STRIDE);
    NXP_WAITFLAGS(cb, NXP_LL_MODE_VIDEO);
    NXP_BEGIN_HEADER6_DATA(cb, xl, 1);
    NXP_OUT_RING_QW_AGP(cb, proReg | NXP_SUBP_CONTROL_STRIDE,
        stride & ~NXP_SUBP_HQV_ENABLE);
}

static void
NXP_viaVideoSetSWFLipLocked(void *xlp, unsigned yOffs, unsigned uOffs,
    unsigned vOffs, unsigned yStride, unsigned uvStride)
{
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;

    NXP_initHQVShadow(NXP_hqvShadow);
    NXP_setHQVStartAddress(NXP_hqvShadow, yOffs, vOffs, yStride, 0);
    if (xl->videoBuf == &xl->agpBuf)
        NXP_syncDMA(xl, 1);
    NXP_syncVideo(xl, 1);
    NXP_uploadHQVShadow(xl, NXP_REG_HQV1_INDEX, NXP_hqvShadow, NXP_FALSE);
    xl->videoBuf->flushFunc(xl->videoBuf, xl);
}

static void
NXP_viaVideoSWFlipLocked(void *xlp, unsigned flags, NXP_Bool progressiveSequence)
{
    NXP_XvMCLowLevel *xl = (NXP_XvMCLowLevel *) xlp;

    NXP_setHQVDeinterlacing(NXP_hqvShadow, flags);
    NXP_setHQVDeblocking(NXP_hqvShadow,
        ((flags & XVMC_FRAME_PICTURE) == XVMC_FRAME_PICTURE), NXP_TRUE);
    NXP_setHQVTripleBuffer(NXP_hqvShadow, NXP_TRUE);
    if (xl->videoBuf == &xl->agpBuf)
        NXP_syncDMA(xl, 1);
    NXP_syncVideo(xl, 1);
    NXP_uploadHQVShadow(xl, NXP_REG_HQV1_INDEX, NXP_hqvShadow, NXP_TRUE);
    xl->videoBuf->flushFunc(xl->videoBuf, xl);
}
#undef NXP_BEGIN_HEADER5_AGP
#undef NXP_BEGIN_HEADER5_DATA
#undef NXP_BEGIN_HEADER6_AGP
#undef NXP_BEGIN_HEADER6_DATA
#undef NXP_BEGIN_RING_AGP
#undef NXP_Bool
#undef NXP_FALSE
#undef NXP_GETHQVSHADOW
#undef NXP_H1_ADDR
#undef NXP_HQV_CONTROL
#undef NXP_HQV_DEINTERLACE
#undef NXP_HQV_ENABLE
#undef NXP_HQV_FIELD_2_FRAME
#undef NXP_HQV_FIELD_UV
#undef NXP_HQV_FLIP_ODD
#undef NXP_HQV_FRAME_2_FIELD
#undef NXP_HQV_GEN_IRQ
#undef NXP_HQV_SHADOW_BASE
#undef NXP_HQV_SHADOW_SIZE
#undef NXP_HQV_SUBPIC_FLIP
#undef NXP_HQV_SW_FLIP
#undef NXP_LL_AGP_CMDBUF_SIZE
#undef NXP_LL_DECODER_TIMEDOUT
#undef NXP_LL_IDCT_FIFO_ERROR
#undef NXP_LL_MODE_2D
#undef NXP_LL_MODE_DECODER_IDLE
#undef NXP_LL_MODE_VIDEO
#undef NXP_LL_SLICE_FAULT
#undef NXP_LL_SLICE_FIFO_ERROR
#undef NXP_OUT_RING_AGP
#undef NXP_OUT_RING_QW_AGP
#undef NXP_RAM_TABLE_CONTROL
#undef NXP_REG_HQV1_INDEX
#undef NXP_SETHQVSHADOW
#undef NXP_SUBP_AI44
#undef NXP_SUBP_CONTROL_STRIDE
#undef NXP_SUBP_HQV_ENABLE
#undef NXP_SUBP_IA44
#undef NXP_SUBP_STARTADDR
#undef NXP_SUBP_STRIDE_MASK
#undef NXP_TRUE
#undef NXP_VIABLIT_FILL
#undef NXP_VIABLIT_TRANSCOPY
#undef NXP_VIA_AGP_HEADER5
#undef NXP_VIA_AGP_HEADER6
#undef NXP_VIA_BLIT_COPY
#undef NXP_VIA_BLIT_FILL
#undef NXP_VIA_GEC_BLT
#undef NXP_VIA_GEC_DECX
#undef NXP_VIA_GEC_DECY
#undef NXP_VIA_GEC_FIXCOLOR_PAT
#undef NXP_VIA_GEM_16bpp
#undef NXP_VIA_GEM_32bpp
#undef NXP_VIA_GEM_8bpp
#undef NXP_VIA_PITCH_ENABLE
#undef NXP_VIA_REG_DIMENSION
#undef NXP_VIA_REG_DSTBASE
#undef NXP_VIA_REG_DSTPOS
#undef NXP_VIA_REG_FGCOLOR
#undef NXP_VIA_REG_GECMD
#undef NXP_VIA_REG_GEMODE
#undef NXP_VIA_REG_KEYCONTROL
#undef NXP_VIA_REG_PITCH
#undef NXP_VIA_REG_SRCBASE
#undef NXP_VIA_REG_SRCCOLORKEY
#undef NXP_VIA_REG_SRCPOS
#undef NXP_VIA_SUBPIC_PALETTE_SIZE
#undef NXP_WAITFLAGS
#undef NXP_hqvShadow
#undef NXP_error_base
#undef NXP_ppthread_mutex_lock
#undef NXP_ppthread_mutex_unlock
