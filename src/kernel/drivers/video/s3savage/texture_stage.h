/* SPDX-License-Identifier: MIT
 * fx-hllight (owner decision 2026-12-22): GPU-ordered texture uploads.
 *
 * A texture upload whose pages still have a verified reader in flight
 * (mesa_drm_texture_ticket newer than the engine's done ticket) no longer
 * waits for that reader. The kernel writes the client's bytes, which Mesa
 * already laid out in the texture's tiled format (Mesa 7.11.2 savagetex.c
 * savageUploadTexLevel/savageUploadTile with tileInfo_pro or
 * tileInfo_s3d_s4 by chip family), into a staging ring in card memory
 * outside the client's heaps, and queues a 2D copy of those bytes into the
 * texture behind the batches that read the old texels. Every batch ends
 * with WAIT_2D|WAIT_3D and its event tag (owner.c savage2d_drm_queue, as
 * Linux v6.1.100 savage_bci.c savage_bci_emit_event), so the copy starts
 * after the readers finished and completes before the next batch's draws;
 * Mesa re-emits the texture address after an upload (savagestate.c
 * savageUpdateRegister_s4/_s3d), which flushes the texture cache.
 * This is the busy-texture pattern of Mesa 7.11.2 i915 intel_tex_subimage.c
 * (drm_intel_bo_busy -> temporary buffer -> intelEmitCopyBlit into the
 * texture inside the batch, intel_blit.c, followed by an MI flush); upstream
 * Mesa savage instead waits for an idle engine before every dirty upload.
 *
 * The copy is the X.Org EXA copy of xf86-video-savage 2.3.9 savage_exa.c
 * (SavagePrepareCopy/SavageCopy, 352-428): planemask, SBD/PBD descriptors,
 * BCI_CMD_RECT | XP | YP | DEST_PBD | SRC_SBD_COLOR with ROP 0xCC, then
 * source x/y, destination x/y and width/height. The descriptors are those of
 * a linear offscreen pixmap (SavageSetBD, 204-245: BW_DISABLE, bits per
 * pixel, stride in pixels, TILE_NONE), 16-byte aligned offsets (octword on
 * the SuperSavage, 145-158) and a 32-byte aligned pitch. A byte range is
 * copied as rows of SAVAGE_STAGE_ROW bytes plus one shorter row: the 2D
 * engine copies bytes, never interprets the texture layout, so every family
 * whose card heap Mesa addresses linearly (Savage3D, MX/IX, Savage4,
 * ProSavage/Twister, SuperSavage) takes the same words. The AGP heap is not
 * a 2D destination: AGP uploads keep the reader-ticket wait.
 *
 * Pure bookkeeping, shared by the owner (savage3d_owner.c / savage3d.c) and
 * the host model (tests/host/mesa_hllight.inc); no hardware access here. */
#ifndef CIUKI_SAVAGE_TEXTURE_STAGE_H
#define CIUKI_SAVAGE_TEXTURE_STAGE_H
#include <stdint.h>
#include <stdbool.h>

/* Live staged copies at most (one fenced batch each). */
#define SAVAGE_STAGE_SLOTS 64u
/* Allocation unit: one texture tile (savagetex.c, 2 KiB tiles). */
#define SAVAGE_STAGE_ALIGN 2048u
/* Bytes per copied row: 1024 pixels at 16 bpp, 512 at 32 bpp (12-bit
 * coordinates, savage_exa.c maxX/maxY 4096). */
#define SAVAGE_STAGE_ROW 2048u
/* Ring size: an eighth of the card texture heap, between these bounds. */
#define SAVAGE_STAGE_MIN_BYTES (64u * 1024u)
#define SAVAGE_STAGE_MAX_BYTES (512u * 1024u)
/* Words of one staged copy: planemask (2) and two 9-word EXA copies. */
#define SAVAGE_STAGE_WORDS 20u

struct savage_stage {
    /* Card-memory offset and size of the ring (bytes == 0: none). */
    uint32_t base, bytes;
    /* Ring offset of the next allocation. */
    uint32_t head;
    unsigned first, count;
    struct { uint32_t at, bytes; uint64_t ticket; } slot[SAVAGE_STAGE_SLOTS];
    /* staged: copies queued; staged_bytes: their bytes; full: uploads that
     * found no room (or no retained claim) and waited instead; retired:
     * slots given back after their ticket. */
    uint64_t staged, staged_bytes, full, retired;
};

/* The ring a client's card texture heap of `texture_bytes` gives up:
 * texture_bytes / 8 rounded down to 64 KiB, at most 512 KiB; 0 below
 * 64 KiB or when the heap left would be smaller than `minimum` (the ring is
 * followed by one guard page of its own). */
static inline uint32_t savage_stage_size(uint32_t texture_bytes, uint32_t minimum)
{
    uint32_t bytes = (texture_bytes / 8u) & ~(SAVAGE_STAGE_MIN_BYTES - 1u);
    if (bytes > SAVAGE_STAGE_MAX_BYTES) bytes = SAVAGE_STAGE_MAX_BYTES;
    if (bytes < SAVAGE_STAGE_MIN_BYTES) return 0;
    if ((uint64_t)texture_bytes < (uint64_t)minimum + bytes + 4096u) return 0;
    return bytes;
}

static inline void savage_stage_init(struct savage_stage *s, uint32_t base, uint32_t bytes)
{
    *s = (struct savage_stage){ .base = bytes ? base : 0, .bytes = bytes };
}

/* Largest single staged record: half the ring, at most one 256 KiB
 * transfer record (sdk/mesa/device.c transfer, Savage transfer_bytes). */
static inline uint32_t savage_stage_record_max(const struct savage_stage *s)
{
    uint32_t half = s->bytes / 2u;
    return half > 262144u ? 262144u : half;
}

/* Give back every slot whose copy the engine has passed (ticket <= done),
 * oldest first; a ticket newer than the tail belongs to an engine that was
 * restarted since and is void (savage3d.c mesa_present_from). */
static inline void savage_stage_retire(struct savage_stage *s, uint64_t done, uint64_t tail)
{
    while (s->count) {
        uint64_t t = s->slot[s->first].ticket;
        if (t > done && t <= tail) break;
        s->first = (s->first + 1u) % SAVAGE_STAGE_SLOTS;
        s->count--;
        s->retired++;
    }
    if (!s->count) s->head = 0;
}

/* Room for `bytes` at a ring offset, in allocation order (the slots retire
 * in that order: their tickets increase). 0 with *at the card offset, or
 * -1: no slot, no contiguous room, or a record larger than allowed. */
static inline int savage_stage_reserve(struct savage_stage *s, uint32_t bytes, uint32_t *at)
{
    if (!s->bytes || !bytes || bytes > savage_stage_record_max(s) || s->count >= SAVAGE_STAGE_SLOTS)
        return -1;
    uint32_t need = (bytes + SAVAGE_STAGE_ALIGN - 1u) & ~(SAVAGE_STAGE_ALIGN - 1u);
    uint32_t start;
    if (!s->count) start = 0;
    else {
        uint32_t oldest = s->slot[s->first].at - s->base;
        if (s->head > oldest) {
            if (s->bytes - s->head >= need) start = s->head;
            else if (oldest >= need) start = 0;
            else return -1;
        } else if (s->head < oldest && oldest - s->head >= need) start = s->head;
        else return -1;   /* head == oldest with live slots: full */
    }
    *at = s->base + start;
    return 0;
}

/* Record the queued copy of [at, at + bytes) and its batch ticket. */
static inline void savage_stage_commit(struct savage_stage *s, uint32_t at, uint32_t bytes, uint64_t ticket)
{
    uint32_t need = (bytes + SAVAGE_STAGE_ALIGN - 1u) & ~(SAVAGE_STAGE_ALIGN - 1u);
    unsigned i = (s->first + s->count) % SAVAGE_STAGE_SLOTS;
    s->slot[i].at = at; s->slot[i].bytes = bytes; s->slot[i].ticket = ticket;
    s->count++;
    s->head = at - s->base + need;
    if (s->head >= s->bytes) s->head = 0;
    s->staged++;
    s->staged_bytes += bytes;
}

/* The copy's words, after the owner's own checks: the source inside the
 * ring, the destination inside the client's card texture heap
 * [texture, texture + texture_bytes), both 16-byte aligned, a dword
 * multiple of at most one record, 16 or 32 bits per pixel. Returns the
 * number of words written to `w` (at most SAVAGE_STAGE_WORDS), 0 if any
 * check fails (nothing to queue). */
static inline unsigned savage_stage_words(uint32_t w[SAVAGE_STAGE_WORDS], const struct savage_stage *s,
                                          uint32_t texture, uint32_t texture_bytes, unsigned bpp,
                                          uint32_t src, uint32_t dst, uint32_t bytes)
{
    if ((bpp != 16 && bpp != 32) || !bytes || (bytes & 3u) || ((src | dst) & 15u) ||
        bytes > savage_stage_record_max(s))
        return 0;
    if (!s->bytes || src < s->base || bytes > s->bytes || src - s->base > s->bytes - bytes) return 0;
    if (dst < texture || bytes > texture_bytes || dst - texture > texture_bytes - bytes) return 0;
    /* The ring and the texture heap never overlap. */
    if (!((uint64_t)src + bytes <= dst || (uint64_t)dst + bytes <= src)) return 0;
    const unsigned pixel = bpp / 8u;
    /* SavageSetBD: BCI_BD_BW_DISABLE | bpp << 16 | stride in pixels, TILE_NONE. */
    const uint32_t bd = 0x10000000u | ((uint32_t)bpp << 16) | (SAVAGE_STAGE_ROW / pixel);
    const uint32_t rows = bytes / SAVAGE_STAGE_ROW, rest = bytes % SAVAGE_STAGE_ROW;
    unsigned n = 0;
    /* BCI_SET_REGISTER | COUNT(1) | BCI_BITPLANE_WRITE_MASK, planemask ~0. */
    w[n++] = 0x960100d7u; w[n++] = 0xffffffffu;
    for (unsigned part = 0; part < 2; part++) {
        uint32_t height = part ? (rest ? 1u : 0u) : rows;
        uint32_t width = part ? rest / pixel : SAVAGE_STAGE_ROW / pixel;
        if (!height || !width) continue;
        uint32_t skip = part ? rows * SAVAGE_STAGE_ROW : 0;
        /* E2/E3 PBD (destination), E4/E5 SBD (source), then the copy:
         * BCI_CMD_RECT | RECT_XP | RECT_YP | ROP 0xCC | DEST_PBD | SRC_SBD_COLOR,
         * BCI_X_Y(src), BCI_X_Y(dst), BCI_W_H(width, height). */
        w[n++] = 0x960400e2u;
        w[n++] = dst + skip; w[n++] = bd;
        w[n++] = src + skip; w[n++] = bd;
        w[n++] = 0x4bcc0900u;
        w[n++] = 0; w[n++] = 0;
        w[n++] = ((height & 0x0fffu) << 16) | (width & 0x0fffu);
    }
    return n;
}
#endif
