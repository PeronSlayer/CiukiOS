/* SPDX-License-Identifier: MIT
 * fx-hllight (owner decision 2026-12-22): GPU-ordered texture uploads.
 *
 * A texture upload whose pages still have a verified reader in flight
 * (mesa_drm_texture_ticket newer than the engine's done ticket) no longer
 * waits for that reader. The kernel writes the client's bytes, which Mesa
 * already laid out in the texture's tiled format (Mesa 7.11.2 savagetex.c
 * savageUploadTexLevel/savageUploadTile with tileInfo_pro or
 * tileInfo_s3d_s4 by chip family), into a staging ring in card memory
 * outside the client's heaps, and the 2D engine copies them into the
 * texture inside the BCI word stream.
 *
 * Part 2 (review r1 section 6, the fold): the copy is the first packet of
 * the client's next CMDBUF batch, as Mesa 7.11.2 i915 does with a busy
 * texture. intelTexSubImage submits the current batch first
 * (intel_tex_subimage.c 66, intel_flush), finds the destination busy (91,
 * drm_intel_bo_busy), writes the texels into a temporary buffer and emits
 * the blit into the next batch (176, intelEmitCopyBlit; intel_blit.c 140
 * intel_batchbuffer_require_space, 192-205 the XY_SRC_COPY_BLT, 207
 * intel_batchbuffer_emit_mi_flush): no exec, fence or event of its own; the
 * draws of that batch that read the new texels follow it. Here patch 0021
 * submits Mesa's buffered readers before the upload (the intel_flush), the
 * owner stores the bytes into the ring and keeps the copy's words as a
 * pending prefix, and feeds the prefix in front of the words of the client's
 * next control's first submission, framed as
 *   BCI_CMD_WAIT|WAIT_2D|WAIT_3D (0xc0030000: the readers' 3D work and any
 *     2D work are idle; Linux v6.1.100 savage_bci.c 201-208 composes this
 *     word, savage_state.c 54/80/277 waits mid-stream the same way),
 *   the planemask, the copies,
 *   BCI_CMD_WAIT|WAIT_2D|WAIT_3D (the MI_FLUSH counterpart: the control's 3D
 *     words cannot start before the copy is done; Mesa re-emits the texture
 *     address after an upload, savagestate.c savageUpdateRegister_s4/_s3d,
 *     which flushes the texture cache).
 * The copies' pages and ring slots age to that control's final ticket.
 * What needs the copy before a next control does (an overlapping upload
 * that cannot be staged, a read, a plane or AGP transfer, a full prefix or
 * ring, the claim's hold expiry, a presentation, close) sends the prefix as
 * its own fenced batch first; a lost or quarantined engine drops it.
 * Upstream Mesa savage instead waits for an idle engine before every dirty
 * upload (savagetex.c 1039-1049).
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

/* Live staged copies at most (one slot each; review r1 finding 4: the
 * trial's 25-51 uploads a frame with copies of more than one frame in
 * flight). 16 bytes a slot. */
#define SAVAGE_STAGE_SLOTS 256u
/* Allocation unit: one texture tile (savagetex.c, 2 KiB tiles). */
#define SAVAGE_STAGE_ALIGN 2048u
/* Bytes per copied row: 1024 pixels at 16 bpp, 512 at 32 bpp (12-bit
 * coordinates, savage_exa.c maxX/maxY 4096). */
#define SAVAGE_STAGE_ROW 2048u
/* Ring size: an eighth of the card texture heap, between these bounds. */
#define SAVAGE_STAGE_MIN_BYTES (64u * 1024u)
#define SAVAGE_STAGE_MAX_BYTES (512u * 1024u)
/* BCI_CMD_WAIT | BCI_CMD_WAIT_2D | BCI_CMD_WAIT_3D (Linux savage_drv.h
 * 426-428). */
#define SAVAGE_STAGE_WAIT 0xc0030000u
/* Words of one staged copy: the wait and the planemask (the head, once per
 * run of copies), and two 9-word EXA copies. */
#define SAVAGE_STAGE_HEAD 3u
#define SAVAGE_STAGE_WORDS 21u
/* Copies one pending prefix holds; the next one sends it first. */
#define SAVAGE_STAGE_PREFIX_COPIES 16u
/* The prefix: the head, up to 18 words a copy, the closing wait. */
#define SAVAGE_STAGE_PREFIX_WORDS (SAVAGE_STAGE_HEAD + 18u * SAVAGE_STAGE_PREFIX_COPIES + 1u)

struct savage_stage {
    /* Card-memory offset and size of the ring (bytes == 0: none). */
    uint32_t base, bytes;
    /* Ring offset of the next allocation. */
    uint32_t head;
    unsigned first, count;
    /* ticket 0: a copy stored but not emitted yet (the pending prefix);
     * such slots are always the newest. */
    struct { uint32_t at, bytes; uint64_t ticket; } slot[SAVAGE_STAGE_SLOTS];
    /* The pending prefix: its words without the closing wait (prefix_words),
     * its copies (pending, one per newest slot) and their destinations
     * [at, at + bytes) relative to the card texture heap. */
    uint32_t prefix[SAVAGE_STAGE_PREFIX_WORDS];
    unsigned prefix_words, pending;
    struct { uint32_t at, bytes; } range[SAVAGE_STAGE_PREFIX_COPIES];
    /* staged: copies stored (bytes in staged_bytes); folded: emitted in front
     * of a control's words; flushed: emitted as their own fenced batch;
     * dropped: never emitted (lost or quarantined engine, a failed
     * submission); retired: slots given back after their ticket. The
     * uploads that waited instead (review r1 finding 3): full, no ring room
     * or slot after the prefix was sent and the ring polled once; skip, no
     * retained claim, a lost or quarantined engine, or pages that wait for
     * their first use (lazily zeroed); unaligned, a range the copy cannot
     * take (16-byte alignment, a record larger than half the ring). */
    uint64_t staged, staged_bytes, folded, flushed, dropped, retired;
    uint64_t full, skip, unaligned;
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

/* Whether the copy can take [*, + bytes) at all, wherever the ring has room:
 * a dword multiple of at most one record, 16-byte aligned at both ends of
 * the copy (the ring's allocations are). */
static inline bool savage_stage_shape(const struct savage_stage *s, uint32_t dst, uint32_t bytes)
{
    return bytes && !(bytes & 3u) && !(dst & 15u) && bytes <= savage_stage_record_max(s);
}

/* Give back every slot whose copy the engine has passed (ticket <= done),
 * oldest first. An unemitted slot (ticket 0) stops it: neither it nor any
 * newer slot may be reused before its copy has a ticket. A ticket newer than
 * the tail belongs to an engine that was restarted since and is void
 * (savage3d.c mesa_present_from); unemitted slots never use that rule. */
static inline void savage_stage_retire(struct savage_stage *s, uint64_t done, uint64_t tail)
{
    while (s->count) {
        uint64_t t = s->slot[s->first].ticket;
        if (!t || (t > done && t <= tail)) break;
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

/* Record the stored copy of [at, at + bytes) with its batch ticket (0: not
 * emitted yet, savage_stage_emit gives it one). */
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
 * multiple of at most one record, 16 or 32 bits per pixel. They start with
 * the head: BCI_CMD_WAIT|WAIT_2D|WAIT_3D (review r1 finding 5: the copy
 * never relies on an earlier batch's fence for its readers) and the
 * planemask. Returns the number of words written to `w` (at most
 * SAVAGE_STAGE_WORDS), 0 if any check fails (nothing to queue). */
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
    w[n++] = SAVAGE_STAGE_WAIT;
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

/* The fold (review r1 section 6 step 2): append one copy's words (as
 * savage_stage_words wrote them) to the pending prefix, its destination
 * [at, at + bytes) relative to the card texture heap. The head goes in once;
 * later copies add their EXA packets only. 0, or -1 (prefix full, or not a
 * copy's words): nothing appended. */
static inline int savage_stage_prefix_add(struct savage_stage *s, const uint32_t *w, unsigned n,
                                          uint32_t at, uint32_t bytes)
{
    if (n <= SAVAGE_STAGE_HEAD || n > SAVAGE_STAGE_WORDS || s->pending >= SAVAGE_STAGE_PREFIX_COPIES) return -1;
    unsigned from = s->pending ? SAVAGE_STAGE_HEAD : 0;
    if (s->prefix_words + (n - from) + 1u > SAVAGE_STAGE_PREFIX_WORDS) return -1;
    for (unsigned i = from; i < n; i++) s->prefix[s->prefix_words++] = w[i];
    s->range[s->pending].at = at; s->range[s->pending].bytes = bytes;
    s->pending++;
    return 0;
}

/* The pending prefix's words: `closed` adds the closing wait (the fold, in
 * front of a control's words); without it the words are a batch of their
 * own, whose fence waits for both engines anyway. 0: nothing pending. */
static inline unsigned savage_stage_prefix(struct savage_stage *s, bool closed)
{
    if (!s->pending || !s->prefix_words) return 0;
    unsigned n = s->prefix_words;
    if (closed) s->prefix[n++] = SAVAGE_STAGE_WAIT;
    return n;
}

/* Whether a pending (not yet emitted) copy writes a page of [at, at + bytes)
 * of the card texture heap: a CPU store there must follow the copy (step
 * 6a). Page granularity, as the reader ages (mesa_drm_texture_ticket). */
static inline bool savage_stage_overlaps(const struct savage_stage *s, uint32_t at, uint32_t bytes)
{
    if (!bytes) return false;
    uint64_t first = at / 4096u, last = ((uint64_t)at + bytes - 1u) / 4096u;
    for (unsigned i = 0; i < s->pending; i++) {
        uint64_t f = s->range[i].at / 4096u, l = ((uint64_t)s->range[i].at + s->range[i].bytes - 1u) / 4096u;
        if (f <= last && first <= l) return true;
    }
    return false;
}

/* The pending copies were emitted in the batch of `ticket` (step 5): their
 * slots take it and the prefix is empty. The caller ages the ranges first.
 * Returns the copies emitted. */
static inline unsigned savage_stage_emit(struct savage_stage *s, uint64_t ticket)
{
    unsigned n = s->pending <= s->count ? s->pending : s->count;
    for (unsigned i = s->count - n; i < s->count; i++) {
        unsigned k = (s->first + i) % SAVAGE_STAGE_SLOTS;
        if (!s->slot[k].ticket) s->slot[k].ticket = ticket;
    }
    s->prefix_words = 0; s->pending = 0;
    return n;
}

/* The pending copies will never execute (step 6g: a lost or quarantined
 * engine, a failed submission): their slots go, newest first, and the ring's
 * head returns behind the newest slot left. */
static inline unsigned savage_stage_drop(struct savage_stage *s)
{
    unsigned n = 0;
    while (s->pending && s->count) {
        unsigned last = (s->first + s->count - 1u) % SAVAGE_STAGE_SLOTS;
        if (s->slot[last].ticket) break;
        s->count--; s->pending--; n++;
    }
    s->dropped += n;
    s->prefix_words = 0; s->pending = 0;
    if (!s->count) s->head = 0;
    else {
        unsigned last = (s->first + s->count - 1u) % SAVAGE_STAGE_SLOTS;
        uint32_t need = (s->slot[last].bytes + SAVAGE_STAGE_ALIGN - 1u) & ~(SAVAGE_STAGE_ALIGN - 1u);
        s->head = s->slot[last].at - s->base + need;
        if (s->head >= s->bytes) s->head = 0;
    }
    return n;
}
#endif
