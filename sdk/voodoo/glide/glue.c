/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: CiukiOS glue of the Glide3x sst1 (Voodoo Graphics)
 * and cvg (Voodoo2) client builds (recipe.py, glue.h). Compiled once per
 * build with CIUKI_GLIDE_SST1 or CIUKI_GLIDE_CVG.
 *
 * 1. Store seam (ciuki_glide_seam.h, listed changes 0001/0002). Every load
 *    and store Glide makes through its board-access macros arrives here with
 *    its address. The address is decoded against the board window the
 *    module provides (glue.h), laid out as the board's BAR0:
 *      0-2 MiB    registers (chip field in bits 13:10, register in 9:2);
 *      2-4 MiB    sst1: register space (alternate map, unused by Glide);
 *                 cvg: the CPU window of the command FIFO = Glide's ring,
 *                 here plain memory owned by the glue;
 *      4-8 MiB    linear frame buffer = the LFB window (plain memory, see 3);
 *      8-16 MiB   texture space.
 *    - Glide sst1 writes the registers, LFB and texture space directly: each
 *      store becomes a RECORD (address, value; bit 24 for a 16-bit store),
 *      batched in program order and sent before anything that depends on it.
 *    - Glide cvg writes command-FIFO packets into its ring (fxglide.h
 *      FIFO macros, all through SET). The glue keeps the range written since
 *      the last submission and sends its complete packets as PACKETS when
 *      Glide asks the hardware for progress (cmdFifoReadPtr, depth, holes,
 *      status), wraps the ring (the local jump it writes before restarting
 *      at the ring start ends a submission; cvg/glide3/src/fifo.c
 *      _FifoMakeRoom) or the glue needs the hardware current. Reads of the
 *      read pointer answer "reached the write pointer": the kernel has
 *      replayed every word the reply covers. A register store outside the
 *      ring (none is expected with USE_PACKET_FIFO) becomes a one-register
 *      packet in program order (counted).
 *    - Register loads are answered by the glue: status idle (no FIFO
 *      pressure, nothing busy, no swap pending, a moving vertical retrace
 *      bit), read pointer as above, statistics counters 0.
 * 2. Init library (init_sst1.c, init_cvg.c): the entry points of the
 *    replaced init library send QUERY/OPEN/RELAY/GAMMA/IDLE/CLOSE.
 * 3. LFB window (listed changes 0003/0004). grLfbLock hands applications
 *    Glide's lfb_ptr, which they read and write directly. The window holds
 *    the locked buffer as the hardware has it (CM_VOODOO_READ_BUFFER, rows
 *    in the lock's origin); the stores made through it are found by
 *    comparing the window with that image (16-bit units) and sent as LFB
 *    records. Only locks this comparison reproduces exactly are allowed:
 *    reads, and writes of the native 16-bit formats without the pixel
 *    pipeline (565 to a colour buffer with ARGB/RGBA lanes, ZA16 to the aux
 *    buffer), where a pixel written with the value it already holds is a
 *    no-op. The comparison is deferred while only lock bookkeeping follows
 *    (lfbMode rewritten with the same value, fbzMode differing only in
 *    ENZBIAS, zaColor, nopCMD: none of them affects a raw LFB store), so a
 *    sequence of span locks costs one comparison. Rows the hardware may
 *    have dithered after such stores (fbzMode ENDITHER) are read back again
 *    before the next lock uses them.
 * The glue performs no check of its own on what Glide stores: the kernel
 * owner verifies every submission (voodoo_verify.h). */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <3dfx.h>
#include <fxdll.h>
#include <glide.h>
#include "fxglide.h"
#include "ciuki_glide_seam.h"
#include "glue_internal.h"
#include <math.h>

#if defined(CIUKI_GLIDE_CVG)
typedef SstRegs cg_regs;
#elif defined(CIUKI_GLIDE_SST1)
typedef Sstregs cg_regs;
#else
#error "CIUKI_GLIDE_CVG or CIUKI_GLIDE_SST1"
#endif
#define REG(f) ((uint32_t)(offsetof(cg_regs, f) >> 2))

#define E_INVAL 22
#define E_NODEV 19
#define E_PIPE 32
#define BATCH_PAIRS 0x1000u                 /* records per submission (8192 words < VOODOO_MAX_WORDS) */
#define RING_MAX_BYTES 0x20000u             /* 32768 words: one ring flush is one submission */
#define WIN_STRIDE 2048u
#define WIN_ROWS_MAX 1024u
#define READ_CHUNK_BYTES 0x10000u

struct cm_voodoo_glide_stats cm_voodoo_glide_stats;
#define STAT(f) (cm_voodoo_glide_stats.f++)

static struct cm_voodoo_glide_io io;
static struct cm_voodoo_info info;
static int failed;
static uint8_t gamma_shadow[3][32];
static uint32_t retrace;
int cm_voodoo_glide_opened;                  /* init_*.c: a session is open */
uint32_t cm_voodoo_glide_epoch;              /* frame-buffer content generation */

/* ---- records (sst1 stream; cvg LFB/texture/direct stores) ---------------- */
static struct { uint32_t words, flags; uint32_t data[2 * BATCH_PAIRS]; } batch;

static int call(unsigned command, void *record, uint32_t bytes)
{
    if (!io.call) return -E_NODEV;
    return io.call(command, record, bytes);
}
static void fail(int e) { if (!failed && e) failed = e; }

static int records_send(void)
{
    if (!batch.words) return failed;
    if (!failed) {
        int e = call(CM_VOODOO_RECORDS, &batch, 8u + batch.words * 4u);
        STAT(record_submissions);
        cm_voodoo_glide_stats.record_words += batch.words;
        fail(e);
    }
    batch.words = 0;
    return failed;
}

/* ---- cvg ring --------------------------------------------------------- */
#if defined(CIUKI_GLIDE_CVG)
static uint32_t ring_words, sent, top;
/* After a submission that ended with Glide's wrap jump, the first read of
 * the read pointer answers the jump's own position (1 + word index; 0:
 * none): the reader passed it, and Glide's _FifoMakeRoom (fifo.c:574-620)
 * counts a lap only when the pointer it reads is behind the one it last
 * read, which an answer of the ring start would not be when that was also
 * the ring start. Every later read answers the start. */
static uint32_t wrap_report;
static int ring_busy;                       /* inside ring_flush: record() must not re-enter it */
static struct { uint32_t words, flags; uint32_t data[RING_MAX_BYTES / 4u]; } packets;
static uint32_t *ring(void) { return (uint32_t *)(void *)(io.board + 0x200000u); }

static uint32_t pkt3_vertex_words(uint32_t h)
{
    uint32_t mask = (h & SSTCP_PKT3_PMASK) >> SSTCP_PKT3_PMASK_SHIFT, n = 2;
    if (h & SSTCP_PKT3_PACKEDCOLOR) n += (mask & 3u) ? 1u : 0u;
    else n += ((mask & 1u) ? 3u : 0u) + ((mask & 2u) ? 1u : 0u);
    return n + ((mask >> 2) & 1u) + ((mask >> 3) & 1u) + ((mask >> 4) & 1u) + ((mask >> 5) & 1u) * 2u +
        ((mask >> 6) & 1u) + ((mask >> 7) & 1u) * 2u;
}
/* Words of the packet at p (cvgdefs.h SSTCP_PKT*): 0 malformed, or more
 * than avail when it is not yet complete. */
static uint32_t packet_words(const uint32_t *p, uint32_t avail)
{
    uint32_t h = p[0], n = 0;
    switch (h & SSTCP_PKT) {
    case SSTCP_PKT0: return 1;
    case SSTCP_PKT1: n = (h & SSTCP_PKT1_NWORDS) >> SSTCP_PKT1_NWORDS_SHIFT; return n ? n + 1u : 0;
    case SSTCP_PKT3:
        n = (h & SSTCP_PKT3_NUMVERTEX) >> SSTCP_PKT3_NUMVERTEX_SHIFT;
        return n ? 1u + n * pkt3_vertex_words(h) : 0;
    case SSTCP_PKT4: n = (uint32_t)__builtin_popcount((h & SSTCP_PKT4_MASK) >> SSTCP_PKT4_MASK_SHIFT); return n ? n + 1u : 0;
    case SSTCP_PKT5:
        n = (h & SSTCP_PKT5_NWORDS) >> SSTCP_PKT5_NWORDS_SHIFT;
        (void)avail;
        return n ? n + 2u : 0;
    default: return 0;
    }
}
#endif

/* ---- LFB window --------------------------------------------------------- */
static struct {
    int have;                 /* the window holds `buffer` (as of `epoch`, rows in `flip` order) */
    uint32_t buffer, epoch;
    int flip;
    uint32_t rows, width;
    uint16_t *image;          /* the buffer as the hardware has it, window order */
    uint8_t *stale;           /* rows to read back before use */
    int locks, write_open, deferred, in_lock;
    uint32_t mode, fbz;       /* lfbMode/fbzMode of the stores being collected */
    uint16_t *scratch;        /* READ_BUFFER replies */
} win;
static uint16_t *win_row(uint32_t r) { return (uint16_t *)(void *)(io.board + 0x400000u + r * WIN_STRIDE); }
static int lfb_flush(void);

/* Does a register store commute with the collected LFB stores? Only the
 * bookkeeping of grLfbLock/grLfbUnlock does (glfb.c): lfbMode changing only
 * its read fields (a read lock between span writes), fbzMode changing only
 * ENZBIAS, zaColor and nopCMD; none of these affects a raw LFB store
 * without the pixel pipeline. */
static int commutes(uint32_t reg, uint32_t value)
{
    const uint32_t read_fields = (uint32_t)(SST_LFB_READBUFSELECT | SST_LFB_READ_SWAP16 | SST_LFB_READ_BYTESWAP);
    if (reg == REG(lfbMode)) return ((value ^ win.mode) & ~read_fields) == 0;
    if (reg == REG(fbzMode)) return ((value ^ win.fbz) & ~(uint32_t)SST_ENZBIAS) == 0;
    return reg == REG(zaColor) || reg == REG(nopCMD);
}
static int content_register(uint32_t reg)
{
    return reg == REG(triangleCMD) || reg == REG(FtriangleCMD) || reg == REG(fastfillCMD) ||
           reg == REG(swapbufferCMD)
#if defined(CIUKI_GLIDE_CVG)
           || reg == REG(sBeginTriCMD) || reg == REG(sDrawTriCMD) || reg == REG(bltCommand)
#endif
        ;
}
static int pending_lfb(void) { return win.deferred || win.write_open; }

/* A register store reaching the stream (sst1 record, cvg packet word). */
static void register_effect(uint32_t reg, uint32_t value)
{
    if (pending_lfb() && !commutes(reg, value)) lfb_flush();
    if (content_register(reg)) cm_voodoo_glide_epoch++;
}

#if defined(CIUKI_GLIDE_CVG)
static int packets_send(uint32_t from, uint32_t to)
{
    if (to <= from || failed) return failed;
    uint32_t n = to - from;
    packets.words = n;
    packets.flags = 0;
    memcpy(packets.data, ring() + from, n * 4u);
    int e = call(CM_VOODOO_PACKETS, &packets, 8u + n * 4u);
    STAT(packet_submissions);
    cm_voodoo_glide_stats.packet_words += n;
    fail(e);
    return failed;
}
/* Send the complete packets written since the last submission, in order,
 * with the collected LFB stores placed before the first packet they do not
 * commute with. */
static int ring_flush(void)
{
    if (failed || top <= sent || ring_busy) return failed;
    ring_busy = 1;
    records_send();
    uint32_t *r = ring(), at = sent, run = sent, end = top;
    int jumped = 0;
    while (at < end) {
        uint32_t n = packet_words(r + at, end - at);
        if (!n) { fail(-E_INVAL); STAT(stray); ring_busy = 0; return failed; }
        if (at + n > end) break;                                   /* being written */
        uint32_t h = r[at], type = h & SSTCP_PKT;
        int changes = 0, commute = 1;
        if (type == SSTCP_PKT1 || type == SSTCP_PKT4) {
            uint32_t reg = (h >> SSTCP_REGBASE_SHIFT) & 0xffu;
            uint32_t mask = (h & SSTCP_PKT4_MASK) >> SSTCP_PKT4_MASK_SHIFT;
            for (uint32_t i = 0, k = 1; k < n; i++) {
                uint32_t rr;
                if (type == SSTCP_PKT1) rr = reg + ((h & SSTCP_INC) ? i : 0u);
                else if (i >= 14u) break;
                else if (!((mask >> i) & 1u)) continue;
                else rr = reg + i;
                if (pending_lfb() && !commutes(rr, r[at + k])) commute = 0;
                if (content_register(rr)) changes = 1;
                k++;
            }
        } else if (type == SSTCP_PKT3 || type == SSTCP_PKT5) {
            commute = 0;
            changes = type == SSTCP_PKT3 || ((h & SSTCP_PKT5_SPACE) != SSTCP_PKT5_TEXPORT);
        }
        if (!commute && pending_lfb()) {
            packets_send(run, at);
            run = at;
            sent = at;
            lfb_flush();
        }
        if (changes) cm_voodoo_glide_epoch++;
        at += n;
        if (type == SSTCP_PKT0 && (h & SSTCP_PKT0_FUNC) == (SSTCP_PKT0_JMP_LOCAL & SSTCP_PKT0_FUNC)) {
            jumped = 1;
            break;
        }
    }
    packets_send(run, at);
    if (jumped) { wrap_report = at; sent = top = 0; STAT(wraps); }   /* the jump is word at - 1 */
    else sent = at;
    ring_busy = 0;
    return failed;
}
#endif

/* Everything Glide produced reaches the kernel, in program order. */
static int stream_flush(void)
{
#if defined(CIUKI_GLIDE_CVG)
    ring_flush();
#endif
    return records_send();
}

static void record(uint32_t offset, uint32_t value, uint32_t size)
{
    if (failed || !cm_voodoo_glide_opened) return;
    uint32_t header = offset | (size == 2u ? (1u << 24) : 0u);
#if defined(CIUKI_GLIDE_CVG)
    if (!ring_busy) ring_flush();
#endif
    if (batch.words + 2u > 2u * BATCH_PAIRS) records_send();
    batch.data[batch.words++] = header;
    batch.data[batch.words++] = value;
}

/* ---- seam -------------------------------------------------------------- */
enum { A_PLAIN, A_REG, A_RING, A_LFB, A_TEX };
static int decode(const volatile void *p, uint32_t *offset)
{
    if (!io.board) return A_PLAIN;
    uintptr_t a = (uintptr_t)p, b = (uintptr_t)io.board;
    if (a < b || a - b >= CM_VOODOO_GLIDE_WINDOW_BYTES) return A_PLAIN;
    uint32_t o = (uint32_t)(a - b);
    *offset = o;
    if (o < 0x200000u) return A_REG;
    if (o < 0x400000u) {
#if defined(CIUKI_GLIDE_CVG)
        return A_RING;
#else
        return A_REG;
#endif
    }
    return o < 0x800000u ? A_LFB : A_TEX;
}
static uint32_t plain_load(const volatile void *p, uint32_t size)
{
    if (size == 1u) return *(const volatile uint8_t *)p;
    if (size == 2u) return *(const volatile uint16_t *)p;
    return *(const volatile uint32_t *)p;
}
static void plain_store(volatile void *p, uint32_t value, uint32_t size)
{
    if (size == 1u) *(volatile uint8_t *)p = (uint8_t)value;
    else if (size == 2u) *(volatile uint16_t *)p = (uint16_t)value;
    else *(volatile uint32_t *)p = value;
}

static uint32_t register_load(uint32_t reg)
{
    STAT(register_loads);
    if (reg == REG(status)) {
#if defined(CIUKI_GLIDE_CVG)
        ring_flush();
#endif
        retrace++;
        /* sst.h/cvgdefs.h: PCI FIFO free 0x3f, memory FIFO free 0xffff,
         * vertical retrace toggling, nothing busy, no swap pending. */
        return (uint32_t)SST_FIFOLEVEL | (0xffffu << SST_MEMFIFOLEVEL_SHIFT) | ((retrace & 1u) ? SST_VRETRACE : 0u);
    }
    if (reg == REG(vRetrace)) return (retrace += 7u) & 0x3ffu;
#if defined(CIUKI_GLIDE_CVG)
    if (reg == REG(hvRetrace)) return (retrace += 7u) & 0x3ffu;
    if (reg == REG(cmdFifoReadPtr)) {
        ring_flush();
        uint32_t jump = wrap_report;
        wrap_report = 0;
        if (jump && !sent && !top) return info.fifo_start + (jump - 1u) * 4u;
        return info.fifo_start + sent * 4u;
    }
    if (reg == REG(cmdFifoDepth) || reg == REG(cmdFifoHoles)) { ring_flush(); return 0; }
#endif
    STAT(unknown_loads);
    return 0;
}

unsigned int ciuki_glide_get(const volatile void *address, unsigned int size)
{
    uint32_t o = 0, bytes = size & 0xffu;
    if (size & CIUKI_GLIDE_FLOAT) STAT(float_lvalues);
    switch (decode(address, &o)) {
    case A_REG:
        if (bytes != 4u) { STAT(stray); return 0; }
        return register_load((o >> 2) & 0xffu);
    case A_TEX:
        STAT(stray);
        return 0;
    default:
        return plain_load(address, bytes);
    }
}

static void store(volatile void *address, uint32_t value, uint32_t bytes)
{
    uint32_t o = 0;
    switch (decode(address, &o)) {
    case A_PLAIN:
        plain_store(address, value, bytes);
        return;
    case A_REG: {
        uint32_t reg = (o >> 2) & 0xffu;
        STAT(register_stores);
        if (bytes != 4u || (o & 3u)) { STAT(stray); return; }
#if defined(CIUKI_GLIDE_CVG)
        if (reg == REG(swapbufferCMD)) {
            /* grBufferSwap's "naked" store beside the FIFO packet
             * (gglide.c:1019-1031) only keeps the swaps-pending field of
             * status in step for _grBufferNumPending; the swap itself is the
             * packet. The glue answers status (no swap pending), so the
             * store has nothing left to do. */
            STAT(direct_cvg_swaps);
            return;
        }
        /* Any other store that bypasses the ring: one packet 1 in program
         * order (none is expected with USE_PACKET_FIFO). */
        STAT(direct_cvg_registers);
        cm_voodoo_glide_stats.direct_cvg_last = reg | (((o >> 10) & 0xfu) << 8);
        if (!cm_voodoo_glide_opened || failed) return;
        ring_flush();
        register_effect(reg, value);
        uint32_t pkt[4] = {2u, 0u, SSTCP_PKT1 | (1u << SSTCP_PKT1_NWORDS_SHIFT) | (reg << SSTCP_REGBASE_SHIFT) |
                           (((o >> 10) & 0xfu) << 11), value};
        records_send();
        fail(call(CM_VOODOO_PACKETS, pkt, sizeof(pkt)));
#else
        register_effect(reg, value);
        record(o, value, 4u);
        if (reg == REG(swapbufferCMD)) records_send();   /* one frame does not wait for the next */
#endif
        return;
    }
#if defined(CIUKI_GLIDE_CVG)
    case A_RING: {
        uint32_t i = (o - 0x200000u) >> 2;
        STAT(ring_stores);
        if (bytes != 4u || (o & 3u) || i >= ring_words) { STAT(stray); return; }
        if (i < sent) {
            /* Glide wrapped without asking for progress: the words up to
             * its jump are complete. */
            ring_flush();
            sent = top = 0;
        }
        ring()[i] = value;
        if (i + 1u > top) top = i + 1u;
        return;
    }
#endif
    case A_LFB: {
        /* Glide's own LFB stores (sst1 grLfbWriteRegion, the splash): exact
         * records; the window image follows so they are not sent again. */
        STAT(lfb_seam_stores);
        plain_store(address, value, bytes);
        uint32_t rel = o - 0x400000u, r = rel / WIN_STRIDE, x = (rel % WIN_STRIDE) / 2u;
        if (win.have && win.write_open && r < win.rows && bytes >= 2u) {
            win.image[r * WIN_ROWS_MAX + x] = (uint16_t)value;
            if (bytes == 4u && x + 1u < WIN_ROWS_MAX) win.image[r * WIN_ROWS_MAX + x + 1u] = (uint16_t)(value >> 16);
        } else cm_voodoo_glide_epoch++;
        record(o, value, bytes);
        return;
    }
    case A_TEX:
        STAT(texture_stores);
        if (bytes != 4u) { STAT(stray); return; }
        record(o, value, 4u);
        return;
    }
}
void ciuki_glide_set(volatile void *address, unsigned int value, unsigned int size) { store(address, value, size & 0xffu); }
void ciuki_glide_set_float(volatile void *address, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    store(address, bits, 4u);
}

/* ---- LFB window ---------------------------------------------------------- */
static int win_alloc(void)
{
    uint32_t rows = info.height, width = info.width;
    if (!rows || rows > WIN_ROWS_MAX || !width || width > 1024u) return -E_INVAL;
    if (!win.image) win.image = calloc(WIN_ROWS_MAX * WIN_ROWS_MAX, sizeof(uint16_t));
    if (!win.stale) win.stale = calloc(WIN_ROWS_MAX, 1);
    if (!win.scratch) win.scratch = malloc(READ_CHUNK_BYTES + 32u);
    if (!win.image || !win.stale || !win.scratch) return -12;
    win.rows = rows; win.width = width;
    return 0;
}
static void win_release(void)
{
    free(win.image); free(win.stale); free(win.scratch);
    memset(&win, 0, sizeof(win));
}
/* Hardware rows [y, y + n) of `buffer` into `out` (width pixels per row). */
static int read_rows(uint32_t buffer, uint32_t x, uint32_t y, uint32_t width, uint32_t n, uint16_t *out)
{
    uint32_t per = READ_CHUNK_BYTES / (width * 2u);
    if (!per) per = 1;
    for (uint32_t done = 0; done < n && !failed;) {
        uint32_t k = n - done < per ? n - done : per;
        struct cm_voodoo_read_buffer *q = (void *)win.scratch;
        *q = (struct cm_voodoo_read_buffer){x, y + done, width, k, buffer};
        int e = call(CM_VOODOO_READ_BUFFER, q, (uint32_t)sizeof(*q) + width * k * 2u);
        STAT(reads);
        if (e) { fail(e); break; }
        memcpy(out + (size_t)done * width, (uint8_t *)win.scratch + sizeof(*q), (size_t)width * k * 2u);
        done += k;
    }
    return failed;
}
/* Window rows [r0, r1) from the hardware (rows in the window's order). */
static int win_load(uint32_t r0, uint32_t r1)
{
    uint16_t *tmp = malloc((size_t)win.width * 2u * (r1 - r0));
    if (!tmp) return -12;
    for (uint32_t r = r0; r < r1;) {
        /* contiguous hardware rows: ascending without flip, descending with */
        uint32_t n = r1 - r;
        uint32_t hy = win.flip ? win.rows - 1u - (r + n - 1u) : r;
        if (read_rows(win.buffer, 0, hy, win.width, n, tmp)) break;
        for (uint32_t k = 0; k < n; k++) {
            uint32_t wr = win.flip ? r + n - 1u - k : r + k;
            memcpy(win_row(wr), tmp + (size_t)k * win.width, win.width * 2u);
            memcpy(win.image + (size_t)wr * WIN_ROWS_MAX, tmp + (size_t)k * win.width, win.width * 2u);
            win.stale[wr] = 0;
        }
        r += n;
    }
    free(tmp);
    STAT(lfb_fills);
    return failed;
}
static int win_prepare(uint32_t buffer, int flip)
{
    if (win_alloc()) return -12;
    if (win.have && win.buffer == buffer && win.flip == flip && win.epoch == cm_voodoo_glide_epoch) {
        for (uint32_t r = 0; r < win.rows;) {             /* stale runs only */
            if (!win.stale[r]) { r++; continue; }
            uint32_t e = r;
            while (e < win.rows && win.stale[e]) e++;
            if (win_load(r, e)) return failed;
            r = e;
        }
        STAT(lfb_fill_cached);
        return failed;
    }
    stream_flush();                                         /* the hardware is current */
    win.have = 0;
    win.buffer = buffer; win.flip = flip;
    if (win_load(0, win.rows)) return failed;
    win.have = 1; win.epoch = cm_voodoo_glide_epoch;
    return 0;
}
/* The collected stores: the 16-bit units of the window that differ from the
 * image, as records (a 32-bit record when both halves of an aligned pair
 * changed). The image then holds them. */
static int lfb_flush(void)
{
    if (!win.deferred && !win.write_open) return failed;
    int open = win.write_open;
    win.deferred = 0;
    win.write_open = 0;          /* records below must not recurse into the flush */
    STAT(lfb_flushes);
    int dither = (_GlideRoot.curGC && (_GlideRoot.curGC->state.fbi_config.fbzMode & SST_ENDITHER)) != 0;
    for (uint32_t r = 0; r < win.rows; r++) {
        uint16_t *w = win_row(r), *img = win.image + (size_t)r * WIN_ROWS_MAX;
        if (!memcmp(w, img, win.width * 2u)) continue;
        for (uint32_t x = 0; x < win.width; x++) {
            if (w[x] == img[x]) continue;
            uint32_t at = 0x400000u + r * WIN_STRIDE + x * 2u;
            if (!(x & 1u) && x + 1u < win.width && w[x + 1] != img[x + 1]) {
                record(at, (uint32_t)w[x] | ((uint32_t)w[x + 1] << 16), 4u);
                img[x] = w[x]; img[x + 1] = w[x + 1];
                x++;
            } else {
                record(at, w[x], 2u);
                img[x] = w[x];
            }
            STAT(lfb_records);
        }
        if (dither) win.stale[r] = 1;
    }
    records_send();
    win.write_open = open;
    return failed;
}

int ciuki_glide_lfb_allowed(int type, int buffer, int write_mode, int origin, int pixel_pipeline, int fifo_path)
{
    if ((fifo_path && type == GR_LFB_WRITE_ONLY) || !cm_voodoo_glide_opened) return 1;
    int ok = buffer >= GR_BUFFER_FRONTBUFFER && buffer <= GR_BUFFER_AUXBUFFER;
    if (ok && type == GR_LFB_WRITE_ONLY) {
        GrGC *gc = _GlideRoot.curGC;
        uint32_t lanes = gc ? (gc->state.fbi_config.lfbMode & SST_LFB_RGBALANES) >> SST_LFB_RGBALANES_SHIFT : 0u;
        if (write_mode == GR_LFBWRITEMODE_ANY)
            write_mode = buffer == GR_BUFFER_AUXBUFFER ? GR_LFBWRITEMODE_ZA16 : GR_LFBWRITEMODE_565;
        ok = !pixel_pipeline &&
             ((buffer != GR_BUFFER_AUXBUFFER && write_mode == GR_LFBWRITEMODE_565 && (lanes == 0u || lanes == 2u)) ||
              (buffer == GR_BUFFER_AUXBUFFER && write_mode == GR_LFBWRITEMODE_ZA16));
    } else if (ok && type != GR_LFB_READ_ONLY) ok = 0;
    /* One window: a second open lock must name the same buffer and origin. */
    int flip = origin != GR_ORIGIN_UPPER_LEFT;
    if (ok && win.locks && (win.buffer != (uint32_t)buffer || win.flip != flip)) ok = 0;
    if (!ok) { STAT(lfb_refused); return 0; }
    /* Stores of an earlier write lock to another buffer or origin first:
     * this lock's bookkeeping writes lfbMode. */
    if (pending_lfb() && (win.buffer != (uint32_t)buffer || win.flip != flip)) lfb_flush();
    win.in_lock = 1;
    return 1;
}
void ciuki_glide_lfb_locked(int ok, int type, int buffer, unsigned int lfb_mode, void *info_, int fifo_path)
{
    if (fifo_path && type == GR_LFB_WRITE_ONLY) return;
    win.in_lock = 0;
    if (!ok || !cm_voodoo_glide_opened) return;
    int flip = (lfb_mode & SST_LFB_YORIGIN) != 0;
    if (pending_lfb() && (win.buffer != (uint32_t)buffer || win.flip != flip)) lfb_flush();
    if (type == GR_LFB_READ_ONLY && pending_lfb() &&
        _GlideRoot.curGC && (_GlideRoot.curGC->state.fbi_config.fbzMode & SST_ENDITHER))
        lfb_flush();     /* reads see what the hardware made of the stores */
    if (!pending_lfb() && win_prepare((uint32_t)buffer, flip)) { STAT(lfb_refused); return; }
    STAT(lfb_locks);
    win.locks++;
    if (type == GR_LFB_WRITE_ONLY) {
        win.write_open = 1;
        win.mode = lfb_mode;
        win.fbz = _GlideRoot.curGC ? _GlideRoot.curGC->state.fbi_config.fbzMode : 0u;
    }
    (void)info_;
}
void ciuki_glide_lfb_unlock(int type, int buffer, int fifo_path)
{
    (void)buffer;
    if ((fifo_path && type == GR_LFB_WRITE_ONLY) || !cm_voodoo_glide_opened || !win.locks) return;
    win.locks--;
    if (type == GR_LFB_WRITE_ONLY && win.write_open) { win.write_open = 0; win.deferred = 1; }
}

/* ---- session helpers for init_*.c ---------------------------------------- */
int cm_voodoo_glide_sync(void)
{
    lfb_flush();
    return stream_flush();
}
static int board_known;
int cm_voodoo_glide_board(void)
{
    if (!io.call || !io.board) return -E_NODEV;
    if (board_known || cm_voodoo_glide_opened) return 0;
    struct cm_voodoo_info q;
    memset(&q, 0, sizeof(q));
    int e = call(CM_VOODOO_QUERY, &q, sizeof(q));
    if (!e && !q.fbi_mb) {
        /* Glide detects the memory at grGlideInit (cvg gpci.c:440-475
         * _grSstDetectResources, sst1 gpci.c:220-262); a kernel that brings
         * the board up only at OPEN gets one windowed OPEN/CLOSE here. */
        union { struct cm_voodoo_open o; struct cm_voodoo_info i; } u;
        memset(&u, 0, sizeof(u));
        u.o = (struct cm_voodoo_open){640, 480, 60, 2, 1, 0};
        STAT(probe_opens);
        e = call(CM_VOODOO_OPEN, &u, sizeof(u.i));
        if (!e) e = call(CM_VOODOO_CLOSE, NULL, 0);
        if (!e) e = call(CM_VOODOO_QUERY, &q, sizeof(q));
    }
    if (e) return e;
    if (!q.fbi_mb || !q.tmus) return -E_NODEV;
    info = q;
    board_known = 1;
    return 0;
}
unsigned char *cm_voodoo_glide_window(void) { return io.board; }
int cm_voodoo_glide_mode(uint32_t resolution, uint32_t refresh, uint32_t tw, uint32_t th, uint32_t thz,
                         uint32_t *width, uint32_t *height, uint32_t *hz)
{
    /* sst1vid.h GR_RESOLUTION_* and GR_REFRESH_* (both trees). */
    static const uint16_t w[] = {320, 320, 400, 512, 640, 640, 640, 640, 800, 960, 856, 512, 1024, 1280, 1600, 400};
    static const uint16_t h[] = {200, 240, 256, 384, 200, 350, 400, 480, 600, 720, 480, 256, 768, 1024, 1200, 300};
    static const uint8_t r[] = {60, 70, 72, 75, 80, 90, 100, 85, 120};
    if (tw && th) {
        if (!thz && refresh >= sizeof(r)) return -E_INVAL;
        *width = tw; *height = th; *hz = thz ? thz : r[refresh];
        return 0;
    }
    if (resolution >= sizeof(w) / sizeof(w[0]) || refresh >= sizeof(r)) return -E_INVAL;
    *width = w[resolution]; *height = h[resolution]; *hz = r[refresh];
    return 0;
}
int cm_voodoo_glide_open(uint32_t width, uint32_t height, uint32_t refresh, uint32_t ncol, uint32_t naux)
{
    union { struct cm_voodoo_open o; struct cm_voodoo_info i; } u;
    memset(&u, 0, sizeof(u));
    u.o = (struct cm_voodoo_open){width, height, refresh, ncol, naux, io.open_flags};
    int e = call(CM_VOODOO_OPEN, &u, sizeof(u.i));
    if (e) return e;
    info = u.i;
    board_known = 1;
    failed = 0;
    batch.words = 0;
    memset(&win, 0, offsetof(__typeof__(win), image));     /* keep the buffers */
    cm_voodoo_glide_epoch++;
    /* The kernel loads the gamma 1.0 ramp at OPEN (voodoo_gamma with NULL
     * tables); sst1InitGammaTable changes entries of this shadow. */
    for (unsigned i = 0; i < 32; i++) gamma_shadow[0][i] = gamma_shadow[1][i] = gamma_shadow[2][i] = (uint8_t)(i * 255u / 31u);
#if defined(CIUKI_GLIDE_CVG)
    ring_words = (info.fifo_bytes < RING_MAX_BYTES ? info.fifo_bytes : RING_MAX_BYTES) / 4u;
    sent = top = 0;
#endif
    cm_voodoo_glide_opened = 1;
    return 0;
}
uint32_t cm_voodoo_glide_ring_bytes(void)
{
#if defined(CIUKI_GLIDE_CVG)
    return ring_words * 4u;
#else
    return 0;
#endif
}
int cm_voodoo_glide_idle(void)
{
    if (!cm_voodoo_glide_opened) return 0;
    if (!win.in_lock) lfb_flush();
    stream_flush();
    if (!failed) fail(call(CM_VOODOO_IDLE, NULL, 0));
    return failed;
}
int cm_voodoo_glide_close(void)
{
    if (!cm_voodoo_glide_opened) return 0;
    cm_voodoo_glide_sync();
    int e = call(CM_VOODOO_CLOSE, NULL, 0);
    cm_voodoo_glide_opened = 0;
    win_release();
#if defined(CIUKI_GLIDE_CVG)
    sent = top = 0;
#endif
    batch.words = 0;
    return e;
}
static int gamma_send(void)
{
    if (!cm_voodoo_glide_opened) return -E_NODEV;
    cm_voodoo_glide_sync();
    struct cm_voodoo_gamma g;
    memcpy(g.red, gamma_shadow[0], 32); memcpy(g.green, gamma_shadow[1], 32); memcpy(g.blue, gamma_shadow[2], 32);
    if (!failed) fail(call(CM_VOODOO_GAMMA, &g, sizeof(g)));
    return failed;
}
static uint8_t gamma_entry(uint32_t x, double gamma)
{
    /* gamma.c: gammaTableR[x] = FTOL(POW(x/255.0F, 1.0F/gammaR) * 255.0F + 0.5F), entry x << 3 loaded */
    uint32_t v = (uint32_t)(pow((x << 3) / 255.0F, 1.0F / gamma) * 255.0F + 0.5F);
    return (uint8_t)(v > 255u ? 255u : v);
}
int cm_voodoo_glide_gamma_rgb(double red, double green, double blue)
{
    if (red <= 0.0 || green <= 0.0 || blue <= 0.0) return -E_INVAL;
    for (uint32_t x = 0; x < 32; x++) {
        gamma_shadow[0][x] = gamma_entry(x, red);
        gamma_shadow[1][x] = gamma_entry(x, green);
        gamma_shadow[2][x] = gamma_entry(x, blue);
    }
    return gamma_send();
}
int cm_voodoo_glide_gamma_entries(uint32_t n, const uint32_t *red, const uint32_t *green, const uint32_t *blue)
{
    if (n > 32u) n = 32u;
    for (uint32_t x = 0; x < n; x++) {
        gamma_shadow[0][x] = (uint8_t)red[x];
        gamma_shadow[1][x] = (uint8_t)green[x];
        gamma_shadow[2][x] = (uint8_t)blue[x];
    }
    return gamma_send();
}
uint32_t cm_voodoo_glide_status(void) { return register_load(REG(status)); }

/* ---- glue.h ---------------------------------------------------------------- */
void cm_voodoo_glide_bind(const struct cm_voodoo_glide_io *p)
{
    if (p) io = *p;
    else memset(&io, 0, sizeof(io));
    failed = 0;
    batch.words = 0;
    board_known = 0;
}
int cm_voodoo_glide_flush(void) { return cm_voodoo_glide_sync(); }
int cm_voodoo_glide_error(void) { return failed; }
const struct cm_voodoo_info *cm_voodoo_glide_info(void) { return &info; }
int cm_voodoo_glide_relay(int fullscreen)
{
    if (!cm_voodoo_glide_opened) return -E_NODEV;
    cm_voodoo_glide_sync();
    struct cm_voodoo_relay r = {fullscreen ? 1u : 0u};
    int e = call(CM_VOODOO_RELAY, &r, sizeof(r));
    if (!e) info.fullscreen = r.fullscreen;
    return e;
}
int cm_voodoo_glide_read(uint32_t buffer, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint16_t *out)
{
    if (!cm_voodoo_glide_opened) return -E_NODEV;
    if (!out || !width || !height || buffer > 1u) return -E_INVAL;
    cm_voodoo_glide_sync();
    if (win_alloc()) return -12;
    return read_rows(buffer, x, y, width, height, out);
}
