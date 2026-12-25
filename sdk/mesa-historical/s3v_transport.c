/* SPDX-License-Identifier: MIT
 * Adapt the original two-buffer protocol to the shared libdrm personality.
 * The owner must consume/copy a send before returning success. This client
 * never owns device DMA storage and never releases or resets a kernel lease.
 * There are no client polling loops: each request is one bounded owner call.
 */
#include "s3v_context.h"
#include "imports.h"
#include "s3v_session.h"
#include <errno.h>
#include <limits.h>
#include <stdint.h>

static int fail(s3vContextPtr ctx, int error)
{
    if (!ctx->transport_error) {
        ctx->transport_error = error < 0 ? error : -EIO;
        if (ctx->glCtx)
            _mesa_error(ctx->glCtx, GL_INVALID_OPERATION, "historical s3v transport");
    }
    return ctx->transport_error;
}

/* The original converter writes pairs of 16-bit texels. Preflight ALL dirty
 * levels before allocation/LRU work, then again with the selected block,
 * before CPU locking or writes. This checks declared RAM extents only; the
 * kernel owner must independently check its resources and generation. */
int gpuhist_s3v_texture_check(s3vContextPtr ctx, s3vTextureObjectPtr t)
{
    if (ctx->transport_error) return ctx->transport_error;
    __DRIscreenPrivate *screen = ctx->driScreen;
    s3vScreenPtr gpu = ctx->s3vScreen;
    if (!screen || !gpu || !t || !screen->pFB || screen->fbSize <= 1024 ||
        ((uintptr_t)screen->pFB & 3u) ||
        (uintptr_t)screen->pFB > UINTPTR_MAX - (unsigned)screen->fbSize ||
        gpu->texOffset < 0 || gpu->textureSize <= 0 ||
        /* The original DDX keeps the final 1 KiB for the hardware cursor.
         * A CPU mapping or a small dirty level cannot release that storage. */
        (uint64_t)gpu->texOffset + (unsigned)gpu->textureSize > (unsigned)screen->fbSize - 1024u ||
        t->totalSize <= 0 || t->totalSize > gpu->textureSize ||
        t->texelBytes != 2 || t->firstLevel < 0 ||
        t->lastLevel < t->firstLevel || t->lastLevel >= S3V_TEX_MAXLEVELS)
        return fail(ctx, -EINVAL);
    uint64_t base = (unsigned)gpu->texOffset;
    unsigned size = (unsigned)t->totalSize;
    if (t->MemBlock) {
        if (t->MemBlock->ofs < 0 || t->MemBlock->size < t->totalSize ||
            (uint64_t)(unsigned)t->MemBlock->ofs + (unsigned)t->MemBlock->size >
                (unsigned)gpu->textureSize)
            return fail(ctx, -EINVAL);
        base += (unsigned)t->MemBlock->ofs;
        if (t->BufAddr != base) return fail(ctx, -EINVAL);
    }
    unsigned levels = (unsigned)(t->lastLevel - t->firstLevel + 1);
    for (unsigned i = 0; i < levels; ++i) {
        const struct gl_texture_image *image = t->image[i].image;
        if (!(t->dirty_images & (1u << i)) || !image || !image->Data) continue;
        if (image->Width <= 0 || image->Height <= 0 || t->image[i].offset < 0)
            return fail(ctx, -EINVAL);
        uint64_t pixels = (uint64_t)(unsigned)image->Width * (unsigned)image->Height;
        if (pixels > INT_MAX || (pixels & 1u)) return fail(ctx, -EINVAL);
        unsigned components;
        switch (t->image[i].internalFormat) {
        case GL_RGB: case 3: components = 3; break;
        case GL_RGBA: case 4: components = 4; break;
        case GL_LUMINANCE_ALPHA: components = 2; break;
        case GL_LUMINANCE: case GL_INTENSITY: case GL_ALPHA: components = 1; break;
        default: return fail(ctx, -EINVAL); /* Original CI path uses an absolute pointer. */
        }
        uint64_t dest = (base + (unsigned)t->image[i].offset + 7u) & ~UINT64_C(7);
        if (dest - base > size || pixels * 2 > size - (dest - base) ||
            pixels * components > UINTPTR_MAX - (uintptr_t)image->Data)
            return fail(ctx, -EINVAL);
    }
    /* fx-gpuhist round 20: the original converter now writes texels into the RAM shadow of the heap; the
     * client library (s3v_session.c) uploads the changed pages before the next stream. */
    gpuhist_s3v_wire_texture_touch();
    return 0;
}

int gpuhist_s3v_control(s3vContextPtr ctx, unsigned command)
{
    if (ctx->transport_error) return ctx->transport_error;
    /* Original s3v_drm.h: command base 0x40, reset/lock/flush/unlock.
     * No generic raw ioctl or privileged map is reachable from this client. */
    if (command != 1 && command != 10 && command != 11 && command != 12)
        return fail(ctx, -EINVAL);
    int error = drmCommandNone(ctx->driFd, command);
    return error ? fail(ctx, error) : 0;
}

int gpuhist_s3v_cpu_begin(s3vContextPtr ctx)
{
    gpuhist_s3v_flush(ctx);
    if (ctx->transport_error) return ctx->transport_error;
    return gpuhist_s3v_control(ctx, 11);
}

int gpuhist_s3v_span_begin(s3vContextPtr ctx, struct gl_renderbuffer *rb)
{
    if (ctx->transport_error) return ctx->transport_error;
    __DRIscreenPrivate *screen = ctx->driScreen;
    __DRIdrawablePrivate *draw = ctx->driDrawable;
    driRenderbuffer *buffer = (driRenderbuffer *)rb;
    if (!screen || !draw || !buffer || !screen->pFB || screen->fbSize <= 1024 ||
        screen->fbWidth <= 0 || screen->fbHeight <= 0 ||
        (uintptr_t)screen->pFB > UINTPTR_MAX - (unsigned)screen->fbSize ||
        draw->x < 0 || draw->y < 0 || draw->w <= 0 || draw->h <= 0 ||
        (uint64_t)(unsigned)draw->x + (unsigned)draw->w > (unsigned)screen->fbWidth ||
        (uint64_t)(unsigned)draw->y + (unsigned)draw->h > (unsigned)screen->fbHeight ||
        draw->numClipRects < 0 || (draw->numClipRects && !draw->pClipRects) ||
        (uint64_t)(unsigned)draw->numClipRects * sizeof(*draw->pClipRects) >
            UINTPTR_MAX - (uintptr_t)draw->pClipRects ||
        buffer->offset < 0 || (buffer->cpp != 2 && buffer->cpp != 4) ||
        ((uintptr_t)screen->pFB & (buffer->cpp - 1u)) ||
        ((unsigned)buffer->offset & (buffer->cpp - 1u)))
        return fail(ctx, -EINVAL);
    uint64_t row, pitch, start = (unsigned)buffer->offset;
    if (rb->InternalFormat == GL_DEPTH_COMPONENT16) {
        if (buffer->cpp != 2) return fail(ctx, -EINVAL);
        row = pitch = (uint64_t)(unsigned)draw->w * 2;
    } else if (rb->InternalFormat == GL_RGBA) {
        row = (uint64_t)(unsigned)draw->w * (unsigned)buffer->cpp;
        if (buffer->backBuffer) {
            /* fx-gpuhist round 20: the back plane has the screen's pitch (s3vUpdateClipping's SrcStride is
             * patched to it, the planes the kernel pins and swaps are laid out so, and driNewRenderbuffer's
             * rb->pitch is the screen pitch): one geometry for the hardware and the CPU */
            pitch = (uint64_t)(unsigned)screen->fbWidth * (unsigned)buffer->cpp;
        } else {
            pitch = (uint64_t)(unsigned)screen->fbWidth * (unsigned)buffer->cpp;
            start += (uint64_t)(unsigned)draw->x * (unsigned)buffer->cpp +
                     (unsigned)draw->y * pitch;
        }
    } else return fail(ctx, -EINVAL);
    if (pitch > INT_MAX || start + ((unsigned)draw->h - 1u) * pitch + row >
        (unsigned)screen->fbSize - 1024u)
        return fail(ctx, -EINVAL);
    /* Templates turn absolute clips into drawable-local coordinates. Reject
     * an overbroad clip before it can admit an out-of-surface read/write. The
     * loader owns this array; its allocation is not proven by this guard. */
    for (int i = 0; i < draw->numClipRects; ++i) {
        const drm_clip_rect_t *clip = &draw->pClipRects[i];
        if (clip->x1 < draw->x || clip->y1 < draw->y ||
            clip->x2 < clip->x1 || clip->y2 < clip->y1 ||
            (unsigned)clip->x2 > (unsigned)draw->x + (unsigned)draw->w ||
            (unsigned)clip->y2 > (unsigned)draw->y + (unsigned)draw->h)
            return fail(ctx, -EINVAL);
    }
    {
        /* fx-gpuhist round 20: the begin flushes the stream and idles (the planes the engine wrote are then
         * stale), and only then does the client library refresh the plane and record the rows the original
         * span routines are about to touch. Without a session (the recovery host models) there is nothing to
         * keep coherent. */
        int e = gpuhist_s3v_cpu_begin(ctx);
        if (!e && gpuhist_s3v_wire_live()) {
            unsigned plane, first = 0, last;
            uint64_t span = (uint64_t)(unsigned)draw->h * (uint64_t)(unsigned)buffer->pitch;
            if (rb->InternalFormat == GL_DEPTH_COMPONENT16) plane = GPUHIST_S3V_PLANE_DEPTH;
            else if (buffer->backBuffer) plane = GPUHIST_S3V_PLANE_BACK;
            else { plane = GPUHIST_S3V_PLANE_FRONT; first = (unsigned)start; span = (uint64_t)(unsigned)draw->h * pitch; }
            if (buffer->pitch <= 0 || span > UINT_MAX - first) return fail(ctx, -EINVAL);
            last = first + (unsigned)span;
            if (plane != GPUHIST_S3V_PLANE_FRONT) { const struct gpuhist_s3v_layout *l = gpuhist_s3v_wire_layout();
                if (l && last > l->pitch * l->height) last = l->pitch * l->height; }
            e = gpuhist_s3v_wire_cpu_plane(plane, first, last);
            if (e) return fail(ctx, e);
        }
        return e ? fail(ctx, e) : 0;
    }
}

/* fx-gpuhist round 25: the 3D state at the head of every stream.
 *
 * The original client writes a state block (s3vStartPrimitive, s3v_render.c/s3v_tris.c: 3DTRI_Z_BASE or
 * 3DLINE_Z_BASE, 12 registers ending with CMD_SET) only when the primitive kind changes or a state change cleared
 * restore_primitive, and a command record (CMDCHANGE, s3v_macros.h: 3DTRI_CMDSET) when the command word changes.
 * Its DMAOUT_CHECK flushes a full buffer in the middle of a primitive run and glFlush/glFinish flush whenever the
 * application asks, both without clearing restore_primitive (only the swap does, s3v_xmesa.c), so the next buffer
 * starts with triangle packets: upstream relied on the engine's 3D registers keeping their values between DMA
 * buffers, which they do on the chip (DB019-B 15.4: the 3D registers are written only by 3D packets; the 2D fills
 * and the kernel's swap BitBLT use the 2D register block). The kernel verifier judges each stream on its own
 * (s3v_verify.c: a stream that draws begins with a state block), so a stream that began with a primitive was
 * refused. The transport therefore repeats the last state block, and the command record written after it, in
 * front of the first primitive of a stream that has none: the same register values the chip already holds, so
 * the rendering is unchanged, and the verifier keeps judging complete streams. */
enum { PACKET_OTHER, PACKET_STATE, PACKET_COMMAND, PACKET_PRIMITIVE };
static unsigned packet_kind(unsigned reg, unsigned length)
{
    reg &= 0xfffcu;
    if ((reg == 0xb4d4u || reg == 0xb0d4u) && length == 12) return PACKET_STATE;    /* 3DTRI_Z_BASE, 3DLINE_Z_BASE */
    if (reg == 0xb500u && length == 1) return PACKET_COMMAND;                        /* 3DTRI_CMDSET */
    if ((reg == 0xb53cu && length == 17) || (reg == 0xb504u && length == 31) ||       /* 3DTRI_GBX, 3DTRI_BASEV */
        (reg == 0xb144u && length == 15)) return PACKET_PRIMITIVE;                    /* 3DLINE_GBD */
    return PACKET_OTHER;
}
static void packet_done(s3vContextPtr ctx)
{
    const unsigned *at = ctx->packet_start;
    if (ctx->packet_kind == PACKET_STATE) {
        for (unsigned i = 0; i < 13; ++i) ctx->replay[i] = at[i];
        ctx->replay_words = 13;
        ctx->replay_command = 0;
    } else if (ctx->packet_kind == PACKET_COMMAND && ctx->replay_words) {
        ctx->replay[13] = at[0];
        ctx->replay[14] = at[1];
        ctx->replay_command = 2;
    }
    ctx->packet_kind = PACKET_OTHER;
}

/* fx-gpuhist round 28 (lead decision a, A): 1 when the setup the original s3v_tritmp.h computed (SET_XY, SET_DIR) has
 * its 02 edge on the wrong side of the 01/12 edges on some scanline for the direction bit it chose, so no left-to-right
 * or right-to-left span describes the row. DB019-B 15.4.5.2 (p. 15-23) and 19.4 (TY01_Y12, p. 19-53) define the L/R
 * bit only by "the location of the 02 side" and say nothing about a span whose end precedes its start, so the kernel
 * verifier refuses such a triangle (s3v_verify.c s3v_geometry: the per-row major/minor order) and the client drops it,
 * as the original setup already drops the triangles it cannot describe to the engine (s3v_tritmp.h: `if (dy02 == 0)
 * return;` in s3v_triangle and `goto second` / `return` in s3v_quad, a triangle with no whole scanline; the backface
 * `cull_zero` test). It happens when SET_DIR's integer dy01 (whole scanlines) hides the sub-scanline height between
 * vertices 0 and 1: tmp is then 0 or of the wrong sign and the triangle is a sliver narrower than the setup's rounding
 * on the rows where the edges cross. The test is the verifier's, on the same integers: the major X (TXS + TdXdY02 *
 * row) against the minor X (TXEND01 + TdXdY01 * row for the 01 rows, then TXEND12 + TdXdY12 * row' for the 12 rows);
 * each difference is linear in the row, so the first and last row of each part decide. CiukiOS addition, listed in
 * sdk/mesa-historical PATCHES.md (round 28). */
static int crossed(int64_t major0, int64_t dmajor, int64_t minor0, int64_t dminor, unsigned row0, unsigned rows, int ltr)
{
    unsigned ends[2] = {0, rows - 1u};
    for (unsigned i = 0; i < 2; ++i) {
        int64_t major = major0 + dmajor * (int64_t)(row0 + ends[i]);
        int64_t minor = minor0 + dminor * (int64_t)ends[i];
        if (ltr ? major > minor : major < minor) return 1;
    }
    return 0;
}
int gpuhist_s3v_edges_cross(int start02, int delt02, int end01, int delt01, int end12, int delt12, unsigned y01y12)
{
    unsigned first = (y01y12 >> 16) & 0x7ffu, second = y01y12 & 0x7ffu;
    int ltr = (y01y12 & 0x80000000u) != 0;
    if (first && crossed(start02, delt02, end01, delt01, 0, first, ltr)) return 1;
    return second && crossed(start02, delt02, end12, delt12, first, second, ltr);
}

int gpuhist_s3v_dma_init(s3vContextPtr ctx)
{
    if (ctx->transport_error) return ctx->transport_error;
    drmBufMapPtr map = ctx->s3vScreen->bufs;
    if (!map || !map->list || map->count < 2) return fail(ctx, -EINVAL);
    for (unsigned i = 0; i < 2; ++i) {
        int index = -1, bytes = 0;
        drmDMAReq request = {0};
        request.context = ctx->hHWContext;
        request.flags = S3V_DMA_GET_FLAGS;
        request.request_count = 1;
        request.request_size = S3V_DMA_BUF_SZ;
        request.request_list = &index;
        request.request_sizes = &bytes;
        int error = drmDMA(ctx->driFd, &request);
        if (error) return fail(ctx, error);
        if (!request.granted_count) return fail(ctx, -EBUSY);
        if (request.granted_count != 1 || index < 0 || index >= map->count ||
            bytes != S3V_DMA_BUF_SZ) return fail(ctx, -EINVAL);
        drmBufPtr buffer = &map->list[index];
        if (buffer->idx != index || buffer->total < bytes || !buffer->address ||
            ((uintptr_t)buffer->address & 3u) ||
            (uintptr_t)buffer->address > UINTPTR_MAX - (unsigned)bytes)
            return fail(ctx, -EINVAL);
        if (i) {
            uintptr_t first = (uintptr_t)ctx->_buf[0], next = (uintptr_t)buffer->address;
            if (index == ctx->bufIndex[0] ||
                (next < first + (unsigned)bytes && first < next + (unsigned)bytes))
                return fail(ctx, -EINVAL);
        }
        ctx->bufIndex[i] = index;
        ctx->_buf[i] = buffer->address;
    }
    ctx->_bufNum = 0;
    ctx->buf = ctx->_buf[0];
    ctx->bufSize = S3V_DMA_BUF_SZ / sizeof(unsigned);
    ctx->bufCount = 0;
    ctx->packet_remaining = 0;
    ctx->replay_words = ctx->replay_command = 0;
    ctx->packet_start = NULL;
    ctx->packet_kind = PACKET_OTHER;
    ctx->stream_state = 0;
    return 0;
}

void gpuhist_s3v_out(s3vContextPtr ctx, unsigned value)
{
    if (ctx->transport_error) return;
    if (!ctx->packet_remaining || !ctx->buf) {
        fail(ctx, -EINVAL);
        return;
    }
    *ctx->buf++ = value;
    if (!--ctx->packet_remaining && ctx->packet_kind != PACKET_OTHER) packet_done(ctx);
}

void gpuhist_s3v_flush(s3vContextPtr ctx)
{
    if (ctx->transport_error) return;
    if (ctx->packet_remaining || ctx->bufCount < 0 || ctx->bufCount > ctx->bufSize) {
        fail(ctx, -EINVAL);
        return;
    }
    if (!ctx->bufCount) return;
    /* Size conversion stays local: failed sends retain the staging data,
     * count and active buffer. A failed context cannot retry or emit more. */
    int bytes = ctx->bufCount * (int)sizeof(unsigned);
    int index = ctx->bufIndex[ctx->_bufNum];
    drmDMAReq request = {0};
    request.context = ctx->hHWContext;
    request.send_count = 1;
    request.send_list = &index;
    request.send_sizes = &bytes;
    request.flags = S3V_DMA_SEND_FLAGS;
    int error = drmDMA(ctx->driFd, &request);
    if (error && gpuhist_s3v_wire_take_refusal()) {
        /* fx-gpuhist round 28 (lead decision a, C): the kernel refused this stream and wrote nothing. The refusal fails
         * this request only, as the shared DRI1 core does on the kernel side (round 23, Linux DRM's -EINVAL to the
         * ioctl): the stream is dropped, the same staging buffer is filled again from its start, and the next stream
         * restates the 3D state at its head (stream_state 0: gpuhist_s3v_reserve repeats the last state block and
         * command record, which the chip already holds from the last accepted stream or which the dropped one set).
         * No sticky transport error and no GL error: the context keeps drawing (glGetError, glFinish and the swap
         * answer as before); the count is in the session's statistics (refused). */
        ++ctx->refused_streams;
        ctx->buf = ctx->_buf[ctx->_bufNum];
        ctx->bufCount = 0;
        ctx->stream_state = 0;
        return;
    }
    if (error) { fail(ctx, error); return; }
    ctx->_bufNum = !ctx->_bufNum;
    ctx->buf = ctx->_buf[ctx->_bufNum];
    ctx->bufCount = 0;
    ctx->stream_state = 0;
}

void gpuhist_s3v_reserve(s3vContextPtr ctx, unsigned reg, unsigned length)
{
    if (ctx->transport_error) return;
    if (!length || length >= 0x10000u || ctx->bufSize <= 0 ||
        length + 1 > (unsigned)ctx->bufSize || ctx->bufCount < 0 ||
        ctx->bufCount > ctx->bufSize || ctx->packet_remaining) {
        fail(ctx, -EINVAL);
        return;
    }
    unsigned kind = packet_kind(reg, length);
    unsigned replay = kind == PACKET_PRIMITIVE && ctx->replay_words ? ctx->replay_words + ctx->replay_command : 0;
    if (replay + length + 1 > (unsigned)ctx->bufSize) {
        fail(ctx, -EINVAL);
        return;
    }
    if ((ctx->stream_state ? 0 : replay) + length + 1 > (unsigned)(ctx->bufSize - ctx->bufCount))
        gpuhist_s3v_flush(ctx);
    if (ctx->transport_error) return;
    if (replay && !ctx->stream_state) {
        /* the stream's first primitive and no state block in it yet: the state the chip holds, written again */
        for (unsigned i = 0; i < replay; ++i) ctx->buf[i] = ctx->replay[i];
        ctx->buf += replay;
        ctx->bufCount += (int)replay;
    }
    if (kind == PACKET_STATE || kind == PACKET_PRIMITIVE) ctx->stream_state = 1;
    ctx->bufCount += length + 1;
    ctx->packet_remaining = length + 1;
    ctx->packet_start = ctx->buf;
    ctx->packet_kind = kind;
    gpuhist_s3v_out(ctx, (length & 0xffffu) | ((reg & 0xfffcu) << 14));
}
