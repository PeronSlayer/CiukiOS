/* Whole upstream MPEG encoders on bounded copied-batch storage.
 * No resource authority, raw MMIO map or device algorithm lives here.
 * SPDX-License-Identifier: MIT */
#include "via_xvmc_packets.h"
#include <string.h>
typedef uint32_t CARD32;
typedef uint8_t CARD8;

static uint32_t packet_tail_word(const unsigned char *p, unsigned bytes)
{
    uint32_t word = 0;
    for (unsigned i = 0; i < bytes; i++) word |= (uint32_t)p[i] << (8 * i);
    return word;
}
static uint32_t packet_take_word(const unsigned char **p)
{ uint32_t word = packet_tail_word(*p, 4); *p += 4; return word; }
#include "gen/via_xvmc_packets_normal.h"
#include "gen/via_xvmc_packets_pro.h"

struct chrome_xvmc_packets {
    struct chrome_xvmc_packet_io io;
    bool pro, submitting;
    int error;
    union {
        struct { NXN_XvMCLowLevel xl; NXN_ViaXvMCContext context; } normal;
        struct { NXP_XvMCLowLevel xl; NXP_ViaXvMCContext context; uint32_t words[8192]; } pro;
    } state;
};
static bool packet_ready(struct chrome_xvmc_packets *p)
{ return p && !p->error && !p->submitting; }
void chrome_xvmc_matrices_init(struct chrome_xvmc_matrices *state)
{
    if (!state) return;
    /* Original defaults initialize luma only. Zero unused chroma storage
     * rather than retaining uninitialized allocator bytes in a context. */
    memset(state, 0, sizeof(*state));
    NXN_defaultQMatrices(state);
    state->chromaIntraLoaded = state->chromaNonIntraLoaded = 1;
}
int chrome_xvmc_matrices_load(struct chrome_xvmc_matrices *state, const XvMCQMatrix *matrix)
{
    if (!state || !matrix) return -22;
    NXN_XvMCContext context = {state};
    /* The complete original helper only checks Display for NULL; its CPU
     * locks borrow the caller's enclosing exclusion and do no device work. */
    return NXN_XvMCLoadQMatrix(state, &context, matrix) ? -22 : 0;
}
static struct chrome_xvmc_matrices *packet_matrices(struct chrome_xvmc_packets *p)
{ return p->pro ? &p->state.pro.context : &p->state.normal.context; }
int chrome_xvmc_packets_restore_matrices(struct chrome_xvmc_packets *p, const struct chrome_xvmc_matrices *state)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!state) return -22;
    if (p->pro ? p->state.pro.xl.agpBuf.pos != 0 :
        p->state.normal.xl.agp_pos != 0 || p->state.normal.xl.pci_pos != 0) return -16;
    struct chrome_xvmc_matrices *context = packet_matrices(p);
    unsigned stride = context->yStride;
    *context = *state;
    context->yStride = stride;
    context->intraLoaded = context->nonIntraLoaded = 0;
    return 0;
}
int chrome_xvmc_packets_save_matrices(struct chrome_xvmc_packets *p, struct chrome_xvmc_matrices *state)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!state) return -22;
    *state = *packet_matrices(p);
    return 0;
}
static int packet_result(struct chrome_xvmc_packets *p)
{
    if (!p) return -22;
    if (!p->error && (p->pro ? p->state.pro.xl.errors : p->state.normal.xl.errors)) p->error = -5;
    return p->error;
}
static int packet_submit(struct chrome_xvmc_packets *p, uint32_t *words, unsigned count, unsigned flags, bool pci)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!count) return 0;
    p->submitting = true;
    int error = p->io.submit(p->io.ctx, words, count, flags, pci);
    p->submitting = false;
    if (error) p->error = error < 0 ? error : -5;
    return p->error;
}
static void NXN_agpFlush(NXN_XvMCLowLevel *xl)
{
    if (xl->errors || packet_submit(xl->transport, xl->agp_buffer, xl->agp_pos, xl->curWaitFlags, false)) {
        xl->errors = 1; return;
    }
    xl->agp_pos = xl->curWaitFlags = 0;
}
static void NXN_pciFlush(NXN_XvMCLowLevel *xl)
{
    if (!xl->pci_pos) return;
    if (xl->errors || packet_submit(xl->transport, xl->pci_buffer, xl->pci_pos, xl->curWaitFlags, true)) {
        xl->errors = 1; return;
    }
    xl->pci_pos = xl->curWaitFlags = 0;
}
static void NXP_syncDMA(NXP_XvMCLowLevel *xl, unsigned sleep)
{
    (void)sleep;
    struct chrome_xvmc_packets *p = xl->transport;
    if (!packet_ready(p) || !p->io.idle) { xl->errors = 1; return; }
    /* The idle provider borrows this object just like copied submission.
     * Reentry cannot mutate or destroy the packet backing during either. */
    p->submitting = true;
    int error = p->io.idle(p->io.ctx);
    p->submitting = false;
    if (error) xl->errors = 1;
}
/* The native idle provider executes the complete original normal/Pro MPEG
 * and HQV waits. Keep this edge separate from copied-batch acceptance. */
static void NXP_syncVideo(NXP_XvMCLowLevel *xl, unsigned sleep)
{ NXP_syncDMA(xl, sleep); }
static int packet_read(struct chrome_xvmc_packets *p, unsigned offset, uint32_t *value)
{
    if (!packet_ready(p) || !p->io.read) return -22;
    p->submitting = true;
    int error = p->io.read(p->io.ctx, offset, value);
    p->submitting = false;
    if (error) p->error = error < 0 ? error : -5;
    return p->error;
}
static CARD32 NXN_VIDIN(NXN_XvMCLowLevel *xl, unsigned offset)
{
    CARD32 value = 0;
    if (packet_read(xl->transport, offset, &value)) xl->errors = 1;
    return value;
}
static CARD32 NXP_VIDIN(NXP_XvMCLowLevel *xl, unsigned offset)
{
    CARD32 value = 0;
    if (packet_read(xl->transport, offset, &value)) xl->errors = 1;
    return value;
}
static void NXP_agpFlush(NXP_ViaCommandBuffer *cb, NXP_XvMCLowLevel *xl)
{
    if (xl->errors) return;
    NXP_finish_header_agp(cb);
    if (xl->errors || packet_submit(xl->transport, cb->buf, cb->pos, cb->waitFlags, false)) {
        xl->errors = 1; return;
    }
    cb->pos = cb->waitFlags = 0;
}
struct chrome_xvmc_packets *chrome_xvmc_packets_create(bool pro, const struct chrome_xvmc_packet_io *io)
{
    if (!io || !io->alloc || !io->free || !io->submit) return NULL;
    struct chrome_xvmc_packets *p = io->alloc(io->ctx, sizeof(*p));
    if (!p) return NULL;
    memset(p, 0, sizeof(*p)); p->io = *io; p->pro = pro;
    if (pro) {
        NXP_XvMCLowLevel *xl = &p->state.pro.xl;
        xl->transport = p; xl->agpBuf.buf = p->state.pro.words;
        xl->agpBuf.bufSize = sizeof(p->state.pro.words) / sizeof(uint32_t);
        xl->agpBuf.owner = xl; xl->agpBuf.flushFunc = NXP_agpFlush;
        xl->videoBuf = &xl->agpBuf;
        NXP_defaultQMatrices(&p->state.pro.context);
        p->state.pro.context.chromaIntraLoaded = p->state.pro.context.chromaNonIntraLoaded = 1;
    } else {
        p->state.normal.xl.transport = p;
        NXN_defaultQMatrices(&p->state.normal.context);
        p->state.normal.context.chromaIntraLoaded = p->state.normal.context.chromaNonIntraLoaded = 1;
    }
    return p;
}
void chrome_xvmc_packets_destroy(struct chrome_xvmc_packets *p)
{
    /* The callback cannot reenter destruction while it borrows the batch. */
    if (p && !p->submitting) p->io.free(p->io.ctx, p);
}
int chrome_xvmc_packets_reset(struct chrome_xvmc_packets *p)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (p->pro) NXP_viaMpegReset(&p->state.pro.xl);
    else NXN_viaMpegReset(&p->state.normal.xl);
    return packet_result(p);
}
int chrome_xvmc_packets_stride(struct chrome_xvmc_packets *p, unsigned stride)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!stride || (stride & 31) || (stride >> 3) > 65535) return -22;
    if (p->pro) { p->state.pro.context.yStride = stride;
        NXP_viaMpegSetSurfaceStride(&p->state.pro.xl, &p->state.pro.context); }
    else { p->state.normal.context.yStride = stride;
        NXN_viaMpegSetSurfaceStride(&p->state.normal.xl, &p->state.normal.context); }
    return packet_result(p);
}
int chrome_xvmc_packets_video_address(struct chrome_xvmc_packets *p, uint32_t y, uint32_t u,
                                      uint32_t v, unsigned pitch)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!pitch || (pitch & 31) || (pitch >> 3) > 65535 || ((y | u | v) & 15) ||
        (p->pro && (pitch > 0x1ff8 || (y | v) > 0x03fffff0))) return -22;
    if (p->pro) NXP_viaVideoSetSWFLipLocked(&p->state.pro.xl, y, u, v, pitch, pitch >> 1);
    else NXN_viaVideoSetSWFLipLocked(&p->state.normal.xl, y, u, v, pitch, pitch >> 1);
    return packet_result(p);
}
int chrome_xvmc_packets_video_flip(struct chrome_xvmc_packets *p, unsigned flags, bool progressive)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (flags != XVMC_TOP_FIELD && flags != XVMC_BOTTOM_FIELD && flags != XVMC_FRAME_PICTURE) return -22;
    if (p->pro) NXP_viaVideoSWFlipLocked(&p->state.pro.xl, flags, progressive);
    else NXN_viaVideoSWFlipLocked(&p->state.normal.xl, flags, progressive);
    return packet_result(p);
}
int chrome_xvmc_packets_fill(struct chrome_xvmc_packets *p, uint32_t destination,
                            unsigned pitch, unsigned width, unsigned height, unsigned color)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!width || !height || width > 65536 || height > 65536 || !pitch ||
        (pitch & 7) || (pitch >> 3) > 65535 || (destination & 31) + width > pitch ||
        width - 1 > UINT32_MAX - destination ||
        height - 1 > (UINT32_MAX - destination - (width - 1)) / pitch) return -22;
    if (p->pro) NXP_viaBlit(&p->state.pro.xl, 8, 0, pitch, destination, pitch,
                           width, height, 1, 1, 2, color);
    else NXN_viaBlit(&p->state.normal.xl, 8, 0, pitch, destination, pitch,
                     width, height, 1, 1, 2, color);
    return packet_result(p);
}
static bool packet_rectangle(uint32_t offset, unsigned pitch, unsigned width, unsigned height)
{
    return width && height && width <= 65536 && height <= 65536 && pitch &&
        !(pitch & 7) && (pitch >> 3) <= 65535 && (offset & 31) + width <= pitch &&
        width - 1 <= UINT32_MAX - offset &&
        height - 1 <= (UINT32_MAX - offset - (width - 1)) / pitch;
}
int chrome_xvmc_packets_copy(struct chrome_xvmc_packets *p, uint32_t source, unsigned source_pitch,
                            uint32_t destination, unsigned destination_pitch,
                            unsigned width, unsigned height)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!packet_rectangle(source, source_pitch, width, height) ||
        !packet_rectangle(destination, destination_pitch, width, height)) return -22;
    if (p->pro) NXP_viaBlit(&p->state.pro.xl, 8, source, source_pitch, destination, destination_pitch,
                           width, height, 1, 1, 1, 0);
    else NXN_viaBlit(&p->state.normal.xl, 8, source, source_pitch, destination, destination_pitch,
                     width, height, 1, 1, 1, 0);
    return packet_result(p);
}
int chrome_xvmc_packets_subpicture(struct chrome_xvmc_packets *p, uint32_t offset, unsigned pitch,
                                  bool ia44, const uint32_t palette[16])
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!palette || !pitch || pitch > 0x1fff || (pitch & 31) || (offset & 31) ||
        (p->pro && !p->io.idle)) return -22;
    if (p->pro) {
        NXP_ViaXvMCSubPicture sub = {.offset=offset, .stride=pitch, .ia44=ia44};
        memcpy(sub.palette, palette, sizeof(sub.palette));
        NXP_viaVideoSubPictureLocked(&p->state.pro.xl, &sub);
    } else {
        NXN_ViaXvMCSubPicture sub = {.offset=offset, .stride=pitch, .ia44=ia44};
        memcpy(sub.palette, palette, sizeof(sub.palette));
        NXN_viaVideoSubPictureLocked(&p->state.normal.xl, &sub);
    }
    return packet_result(p);
}
int chrome_xvmc_packets_subpicture_selected(struct chrome_xvmc_packets *p, uint32_t offset, bool *selected)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!selected || !p->io.read) return -22;
    uint32_t control, address;
    if (packet_read(p, p->pro ? NXP_native_subpicture_control : NXN_native_subpicture_control, &control) ||
        packet_read(p, p->pro ? NXP_native_subpicture_address : NXN_native_subpicture_address, &address)) return p->error;
    *selected = (control & (p->pro ? NXP_native_subpicture_enable : NXN_native_subpicture_enable)) && address == offset;
    return 0;
}
int chrome_xvmc_packets_subpicture_off(struct chrome_xvmc_packets *p)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!p->io.read || (p->pro && !p->io.idle)) return -22;
    if (p->pro) NXP_viaVideoSubPictureOffLocked(&p->state.pro.xl);
    else NXN_viaVideoSubPictureOffLocked(&p->state.normal.xl);
    return packet_result(p);
}
int chrome_xvmc_packets_subpicture_disabled(struct chrome_xvmc_packets *p, bool *disabled)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!disabled || !p->io.read) return -22;
    uint32_t control;
    if (packet_read(p, p->pro ? NXP_native_subpicture_control : NXN_native_subpicture_control, &control)) return p->error;
    *disabled = !(control & (p->pro ? NXP_native_subpicture_enable : NXN_native_subpicture_enable));
    return 0;
}
int chrome_xvmc_packets_surface(struct chrome_xvmc_packets *p, unsigned index,
                               uint32_t y, uint32_t u, uint32_t v)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (index > 2 || ((y | u | v) & 7)) return -22;
    if (p->pro) NXP_viaMpegSetFB(&p->state.pro.xl, index, y, u, v);
    else NXN_viaMpegSetFB(&p->state.normal.xl, index, y, u, v);
    return packet_result(p);
}
int chrome_xvmc_packets_validate_picture(unsigned width, unsigned height, const XvMCMpegControl *control)
{
    if (!control || !width || !height || width > UINT32_MAX - 15 || height > UINT32_MAX - 31 ||
        control->picture_structure < 1 || control->picture_structure > 3 ||
        control->picture_coding_type < 1 || control->picture_coding_type > 3 ||
        (control->mpeg_coding != XVMC_MPEG_1 && control->mpeg_coding != XVMC_MPEG_2) ||
        control->intra_dc_precision > 3 || control->FHMV_range > 15 || control->FVMV_range > 15 ||
        control->BHMV_range > 15 || control->BVMV_range > 15) return -22;
    unsigned mb_width = (width + 15) >> 4;
    unsigned mb_height = control->mpeg_coding == XVMC_MPEG_2 && (control->flags & XVMC_PROGRESSIVE_SEQUENCE) ?
        2 * ((height + 31) >> 5) : (height + 15) >> 4;
    if (mb_width > 255 || mb_height > 0x3fff / mb_width) return -22;
    return 0;
}
int chrome_xvmc_packets_picture(struct chrome_xvmc_packets *p, unsigned width, unsigned height,
                               const XvMCMpegControl *control, const XvMCQMatrix *matrix)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (chrome_xvmc_packets_validate_picture(width, height, control)) return -22;
    /* Whole original client matrix loading operates on this encoder's own
     * context; the packet entry excludes reentry throughout the copy. */
    if (p->pro) {
        NXP_XvMCContext context = {&p->state.pro.context};
        if (matrix && NXP_XvMCLoadQMatrix(p, &context, matrix)) return -22;
        NXP_viaMpegBeginPicture(&p->state.pro.xl, &p->state.pro.context, width, height, control); }
    else {
        NXN_XvMCContext context = {&p->state.normal.context};
        if (matrix && NXN_XvMCLoadQMatrix(p, &context, matrix)) return -22;
        NXN_viaMpegBeginPicture(&p->state.normal.xl, &p->state.normal.context, width, height, control); }
    return packet_result(p);
}
int chrome_xvmc_packets_slice(struct chrome_xvmc_packets *p, const void *data, size_t bytes, uint32_t code)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (!data || !bytes || bytes > 0x7ffffff0u) return -22;
    if (p->pro) NXP_viaMpegWriteSlice(&p->state.pro.xl, (CARD8 *)data, (int)bytes, code);
    else NXN_viaMpegWriteSlice(&p->state.normal.xl, (CARD8 *)data, (int)bytes, code);
    return packet_result(p);
}
int chrome_xvmc_packets_flush(struct chrome_xvmc_packets *p)
{
    if (!packet_ready(p)) return p ? (p->error ? p->error : -16) : -22;
    if (p->pro) NXP_agpFlush(&p->state.pro.xl.agpBuf, &p->state.pro.xl);
    else {
        NXN_pciFlush(&p->state.normal.xl);
        if (!p->state.normal.xl.errors) NXN_agpFlush(&p->state.normal.xl);
    }
    return packet_result(p);
}
