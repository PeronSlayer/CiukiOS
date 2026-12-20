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

#define NXP_VIA_AGP_HEADER5 0xFE040000

#define NXP_VIA_AGP_HEADER6 0xFE050000

typedef struct {
    unsigned yStride;
    unsigned char intra_quantiser_matrix[64], non_intra_quantiser_matrix[64];
    unsigned char chroma_intra_quantiser_matrix[64], chroma_non_intra_quantiser_matrix[64];
    int intraLoaded, nonIntraLoaded, chromaIntraLoaded, chromaNonIntraLoaded;
} NXP_ViaXvMCContext;


struct NXP__XvMCLowLevel;
typedef struct NXP__ViaCommandBuffer {
    CARD32 *buf; CARD32 waitFlags; unsigned pos, bufSize;
    unsigned mode; int header_start, rindex;
    void (*flushFunc)(struct NXP__ViaCommandBuffer *, struct NXP__XvMCLowLevel *);
    struct NXP__XvMCLowLevel *owner;
} NXP_ViaCommandBuffer;
typedef struct NXP__XvMCLowLevel {
    NXP_ViaCommandBuffer agpBuf; unsigned errors;
    struct chrome_xvmc_packets *transport;
} NXP_XvMCLowLevel;
static void NXP_agpFlush(NXP_ViaCommandBuffer *, NXP_XvMCLowLevel *);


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
#undef NXP_BEGIN_HEADER5_AGP
#undef NXP_BEGIN_HEADER5_DATA
#undef NXP_BEGIN_HEADER6_AGP
#undef NXP_BEGIN_HEADER6_DATA
#undef NXP_BEGIN_RING_AGP
#undef NXP_H1_ADDR
#undef NXP_LL_AGP_CMDBUF_SIZE
#undef NXP_LL_DECODER_TIMEDOUT
#undef NXP_LL_IDCT_FIFO_ERROR
#undef NXP_LL_MODE_DECODER_IDLE
#undef NXP_LL_SLICE_FAULT
#undef NXP_LL_SLICE_FIFO_ERROR
#undef NXP_OUT_RING_AGP
#undef NXP_OUT_RING_QW_AGP
#undef NXP_VIA_AGP_HEADER5
#undef NXP_VIA_AGP_HEADER6
#undef NXP_WAITFLAGS
