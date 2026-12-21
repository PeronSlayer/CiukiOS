/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: CiukiOS glue of the Glide3x sst1 (Voodoo Graphics)
 * and cvg (Voodoo2) client builds (recipe.py, glue.h). Compiled once per
 * build with CIUKI_GLIDE_SST1 or CIUKI_GLIDE_CVG; round 3: also for the
 * Glide2x builds of the same chips (CIUKI_GLIDE2), whose store macros,
 * registers and LFB locks are the same.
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
 * 3. LFB window (listed changes 0003/0004; Glide2x 0007/0008). grLfbLock
 *    hands applications Glide's lfb_ptr, which they read and write
 *    directly. A read lock's window holds the locked buffer as the hardware
 *    has it (CM_VOODOO_READ_BUFFER, rows in the lock's origin). A write
 *    lock's window starts as a baseline and the stores made through it are
 *    found by comparing the window with it, then sent as LFB records with
 *    the lock's lfbMode: for raw 565 to a colour buffer (ARGB/RGBA lanes)
 *    and ZA16 to the aux buffer the baseline is the image itself, as in
 *    round 2; round 3 adds every other lock Glide accepts (555, 1555, 888,
 *    8888, the depth+colour formats, any lanes, word swap and byte swizzle,
 *    the pixel pipeline) with the baselines of "write-lock baselines"
 *    below. The comparison is deferred while only lock bookkeeping follows
 *    (commutes()), so a sequence of span locks costs one comparison. Rows
 *    the hardware may have changed beyond the stored value (dithering, a
 *    converted format, the pixel pipeline) are read back again before the
 *    next lock uses them. The one refusal: a second lock held at the same
 *    time on another buffer or origin (ciuki_glide_lfb_allowed).
 * 4. Environment (round 3): Glide3x/Glide2x cvg's sst1InitGetenv order,
 *    environment then the Voodoo2 control panel's registry keys
 *    (cm_voodoo_glide_getenv, io.registry). Continuation 11 adds the
 *    original file/CFG fallback; SST-1 uses environment then its own file.
 * 5. Relay state (round 4): the session's wish (the OPEN's flags, then each
 *    cm_voodoo_glide_relay) and the kernel's current answer
 *    (cm_voodoo_glide_relay_state, also after every cm_voodoo_glide_flush),
 *    for the window copies (window.c for the Glide game DLLs, frontend.c for
 *    the OpenGL modules) after a refused or revoked relay.
 * The glue performs no check of its own on what Glide stores: the kernel
 * owner verifies every submission (voodoo_verify.h). */
/* Glide's own units define FX_DLL_DEFINITION before fxdll.h (FX_CSTYLE,
 * the convention of the functions they define); on the Linux build the
 * macros are empty either way, on the game DLLs' (platform_dll.h) __stdcall. */
#define FX_DLL_DEFINITION 1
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
static struct cm_voodoo_gamma_value *gamma_request;
static uint32_t gamma_request_bytes;
static uint32_t retrace;
int cm_voodoo_glide_opened;                  /* init_*.c: a session is open */
uint32_t cm_voodoo_glide_epoch;              /* frame-buffer content generation */
uint32_t cm_voodoo_glide_sessions;           /* round 4: OPENs since the bind (window.c) */
static int relay_wanted;                     /* round 4: the session's relay wish */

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
enum { K_NONE, K_IMAGE, K_BASE };
static struct {
    int have;                 /* `image` holds `buffer` (as of `epoch`, rows in `flip` order) */
    uint32_t buffer, epoch;
    int flip;
    uint32_t rows, width;
    uint16_t *image;          /* the buffer as the hardware has it, window order (WIN_STRIDE rows) */
    uint8_t *stale;           /* rows of `image` to read back before use */
    int kind;                 /* what the window holds: K_IMAGE `image`; K_BASE the write lock's `base` */
    uint32_t *base;           /* round 3: a write lock's baseline, window layout (4096-byte rows when wide) */
    uint16_t *aux;            /* round 3: aux rows for the baselines of depth/alpha formats */
    int wide, strict;         /* the lock's 32-bit format; its pixel pipeline (only nopCMD commutes) */
    uint32_t seed;            /* sentinel generator of pixel-pipeline locks */
    int locks, write_open, deferred, in_lock;
    uint32_t mode, fbz;       /* lfbMode/fbzMode of the stores being collected */
    uint16_t *scratch;        /* READ_BUFFER replies */
} win;
static uint16_t *win_row(uint32_t r) { return (uint16_t *)(void *)(io.board + 0x400000u + r * WIN_STRIDE); }
static uint8_t *win_bytes(void) { return io.board + 0x400000u; }
static int lfb_flush(void);

/* Does a register store commute with the collected LFB stores? Raw LFB
 * stores depend only on lfbMode's write fields and on fbzMode (dither,
 * alpha planes); the bookkeeping of grLfbLock/grLfbUnlock (glfb.c) commutes
 * with them: lfbMode changing only its read fields (a read lock between
 * span writes), fbzMode changing only ENZBIAS, zaColor and nopCMD. Stores
 * through the pixel pipeline (lfbMode ENPIXPIPE) depend on the whole
 * rendering state: only nopCMD and lfbMode's read fields commute. */
static int commutes(uint32_t reg, uint32_t value)
{
    const uint32_t read_fields = (uint32_t)(SST_LFB_READBUFSELECT | SST_LFB_READ_SWAP16 | SST_LFB_READ_BYTESWAP);
    if (reg == REG(lfbMode)) return ((value ^ win.mode) & ~read_fields) == 0;
    if (reg == REG(nopCMD)) return 1;
    if (win.strict) return 0;
    if (reg == REG(fbzMode)) return ((value ^ win.fbz) & ~(uint32_t)SST_ENZBIAS) == 0;
    return reg == REG(zaColor);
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
    /* Original paired FIFO polling addresses the slave's virtual identity.
     * The kernel's completed transport has already fenced both physical
     * rings before reporting a reader. No device pointer enters the client. */
    if (o >= CM_VOODOO_GLIDE_BOARD_BYTES) {
        if (!info.sli) return A_PLAIN;
        o -= CM_VOODOO_GLIDE_BOARD_BYTES;
    }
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
        if (win.write_open && win.kind == K_BASE && win.base && rel + bytes <= WIN_ROWS_MAX * 4096u) {
            /* round 3: the baseline of a converted lock follows the store */
            memcpy((uint8_t *)win.base + rel, &value, bytes);
            uint32_t row = rel / (win.wide ? 4096u : WIN_STRIDE);
            if (row < win.rows && win.stale) win.stale[row] = 1;
        } else if (win.have && win.write_open && win.kind == K_IMAGE && r < win.rows && bytes >= 2u) {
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
    free(win.image); free(win.stale); free(win.scratch); free(win.base); free(win.aux);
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
/* Window rows [r0, r1) of `buffer` in `flip` order into dst (WIN_ROWS_MAX
 * pixels per row); the image rows also into the window when `to_window`. */
static int load_rows(uint32_t buffer, int flip, uint32_t r0, uint32_t r1, uint16_t *dst, int to_window)
{
    uint16_t *tmp = malloc((size_t)win.width * 2u * (r1 - r0));
    if (!tmp) return -12;
    for (uint32_t r = r0; r < r1;) {
        /* contiguous hardware rows: ascending without flip, descending with */
        uint32_t n = r1 - r;
        uint32_t hy = flip ? win.rows - 1u - (r + n - 1u) : r;
        if (read_rows(buffer, 0, hy, win.width, n, tmp)) break;
        for (uint32_t k = 0; k < n; k++) {
            uint32_t wr = flip ? r + n - 1u - k : r + k;
            if (to_window) memcpy(win_row(wr), tmp + (size_t)k * win.width, win.width * 2u);
            memcpy(dst + (size_t)wr * WIN_ROWS_MAX, tmp + (size_t)k * win.width, win.width * 2u);
        }
        r += n;
    }
    free(tmp);
    return failed;
}
static int win_load(uint32_t r0, uint32_t r1, int to_window)
{
    if (load_rows(win.buffer, win.flip, r0, r1, win.image, to_window)) return failed;
    for (uint32_t r = r0; r < r1; r++) win.stale[r] = 0;
    STAT(lfb_fills);
    return 0;
}
/* `image` current for (buffer, flip); the window holds it too when
 * to_window (read locks and the native write formats). */
static int image_prepare(uint32_t buffer, int flip, int to_window)
{
    if (win_alloc()) return -12;
    if (win.have && win.buffer == buffer && win.flip == flip && win.epoch == cm_voodoo_glide_epoch) {
        for (uint32_t r = 0; r < win.rows;) {             /* stale runs only */
            if (!win.stale[r]) { r++; continue; }
            uint32_t e = r;
            while (e < win.rows && win.stale[e]) e++;
            if (win_load(r, e, to_window && win.kind == K_IMAGE)) return failed;
            r = e;
        }
        if (to_window && win.kind != K_IMAGE)
            for (uint32_t r = 0; r < win.rows; r++) memcpy(win_row(r), win.image + (size_t)r * WIN_ROWS_MAX, win.width * 2u);
        if (to_window) win.kind = K_IMAGE;
        STAT(lfb_fill_cached);
        return failed;
    }
    stream_flush();                                         /* the hardware is current */
    win.have = 0;
    win.buffer = buffer; win.flip = flip;
    if (win_load(0, win.rows, to_window)) return failed;
    if (to_window) win.kind = K_IMAGE;
    win.have = 1; win.epoch = cm_voodoo_glide_epoch;
    return 0;
}
static int win_prepare(uint32_t buffer, int flip) { return image_prepare(buffer, flip, 1); }

/* ---- write-lock baselines (fx-voodoo12 round 3) ----------------------------
 * The window of a write lock starts as a baseline; at the flush every unit
 * that differs from it is sent as an LFB record with the lock's lfbMode, so
 * the board converts it exactly as it converts the application's own
 * store (format, RGBA lanes, word swap, byte swizzle, pixel pipeline). A
 * unit equal to its baseline is not sent, so the baseline is chosen so
 * that not sending it changes nothing:
 *   - raw stores (no pixel pipeline): the store the board would turn into
 *     the pixel it already holds (cvg/sst1 lfbMode formats as the Voodoo2
 *     LFB write path extracts them: 5/6-bit fields widened by replication,
 *     8-bit channels reduced to 5/6 bits; depth/alpha to the aux buffer).
 *     For 565, 888, 8888, the depth halves and ZA16 such a store exists
 *     for every pixel; for 555/1555 colours it exists when the pixel's
 *     6-bit green has equal top and bottom bits, otherwise the nearest one
 *     is used (an application store of exactly that value is then not
 *     sent: the pixel keeps green one step away from what the board would
 *     have stored). With dithering on (fbzMode ENDITHER) the board may
 *     move a re-stored pixel by one step; the rows are read back after
 *     such stores (stale).
 *   - pixel-pipeline stores: no store leaves a pixel as it is in general
 *     (blending, depth, fog), so the baseline is a per-lock pseudo-random
 *     sentinel per unit: a unit the application did not write is never
 *     sent; a written unit equal to its sentinel is missed (probability
 *     2^-16 per pixel for 16-bit formats, 2^-32 for 32-bit formats). With
 *     chroma keying on (fbzMode ENCHROMAKEY, no chroma range) and a key the
 *     format can express, the sentinel is the key: such a store fails the
 *     chroma test on the board, so missing it is exact. */
static uint32_t lfb_field(uint32_t v, unsigned shift, unsigned bits) { return (v >> shift) & ((1u << bits) - 1u); }
static uint32_t widen(uint32_t v, unsigned bits) { return bits == 5u ? (v << 3) | (v >> 2) : (v << 2) | (v >> 4); }
/* The 16-bit colour store (565, x555/555x, 1555/5551 by lanes) that the
 * board turns into hw565 (r5 g6 b5), with alpha bit a; *exact cleared
 * when only a neighbour exists. */
static uint32_t enc16(uint32_t format, uint32_t lanes, uint32_t hw, uint32_t a, int *exact)
{
    uint32_t r = lfb_field(hw, 11, 5), g = lfb_field(hw, 5, 6), b = lfb_field(hw, 0, 5);
    if (lanes & 1u) { uint32_t t = r; r = b; b = t; }      /* ABGR/BGRA: blue in the high field */
    if (format == 0u) return (r << 11) | (g << 5) | b;
    uint32_t g5 = g >> 1;
    if ((g & 1u) != (g >> 5)) *exact = 0;                  /* widen(g5, 5) >> 2 != g */
    if (lanes < 2u) return (format == 2u && a ? 0x8000u : 0u) | (r << 10) | (g5 << 5) | b;
    return (r << 11) | (g5 << 6) | (b << 1) | (format == 2u && a ? 1u : 0u);
}
static uint32_t enc32(uint32_t lanes, uint32_t hw, uint32_t a8)
{
    uint32_t r = widen(lfb_field(hw, 11, 5), 5), g = widen(lfb_field(hw, 5, 6), 6), b = widen(lfb_field(hw, 0, 5), 5);
    if (lanes & 1u) { uint32_t t = r; r = b; b = t; }
    if (lanes < 2u) return (a8 << 24) | (r << 16) | (g << 8) | b;
    return (r << 24) | (g << 16) | (b << 8) | a8;
}
static uint32_t bswap32(uint32_t v) { return (v >> 24) | ((v >> 8) & 0xff00u) | ((v << 8) & 0xff0000u) | (v << 24); }
/* lfbMode WRITE_BYTESWAP then WRITE_SWAP16 act on the stored word before
 * the format is read; the application's word is the inverse (they commute). */
static uint32_t unswizzle(uint32_t mode, uint32_t v)
{
    if (mode & SST_LFB_WRITE_SWAP16) v = (v << 16) | (v >> 16);
    if (mode & SST_LFB_WRITE_BYTESWAP) v = bswap32(v);
    return v;
}
static uint32_t sentinel(void)
{
    uint32_t x = win.seed;            /* xorshift32 */
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return win.seed = x;
}
/* The chroma key as a store of this format, when the format can express
 * it exactly (the board compares the widened colour with chromaKey). */
static int chroma_sentinel(uint32_t format, uint32_t lanes, uint32_t *out)
{
    GrGC *gc = _GlideRoot.curGC;
    if (!gc || !(gc->state.fbi_config.fbzMode & SST_ENCHROMAKEY)) return 0;
#if defined(CIUKI_GLIDE_CVG)
    if (gc->state.fbi_config.chromaRange & SST_ENCHROMARANGE) return 0;
#endif
    uint32_t key = gc->state.fbi_config.chromaKey & 0xffffffu;
    uint32_t r = key >> 16, g = (key >> 8) & 0xffu, b = key & 0xffu;
    if (format == 4u || format == 5u) {                    /* 888/8888: the key itself (alpha 0) */
        if (lanes & 1u) { uint32_t t = r; r = b; b = t; }
        *out = lanes < 2u ? (r << 16) | (g << 8) | b : (r << 24) | (g << 16) | (b << 8);
        return 1;
    }
    uint32_t f16 = format >= 12u ? format - 12u : format;  /* depth formats carry a 16-bit colour */
    if (f16 > 2u) return 0;                                /* ZA16: no colour to key */
    uint32_t r5 = r >> 3, b5 = b >> 3, g5 = g >> 3, g6 = g >> 2;
    if (widen(r5, 5) != r || widen(b5, 5) != b) return 0;
    if (f16 == 0u ? widen(g6, 6) != g : widen(g5, 5) != g) return 0;
    if (lanes & 1u) { uint32_t t = r5; r5 = b5; b5 = t; }
    if (f16 == 0u) *out = (r5 << 11) | (g6 << 5) | b5;
    else if (lanes < 2u) *out = (r5 << 10) | (g5 << 5) | b5;
    else *out = (r5 << 11) | (g5 << 6) | (b5 << 1);
    return 1;
}
/* The lock is one of the formats whose window is `image` itself: 565 to a
 * colour buffer with ARGB/RGBA lanes, or ZA16 to the aux buffer, raw, no
 * swizzle (the stores the round-2 window already reproduced). */
static int native_mode(uint32_t mode)
{
    uint32_t format = mode & SST_LFB_FORMAT, lanes = (mode & SST_LFB_RGBALANES) >> SST_LFB_RGBALANES_SHIFT;
    if (mode & (SST_LFB_ENPIXPIPE | SST_LFB_WRITE_SWAP16 | SST_LFB_WRITE_BYTESWAP)) return 0;
    return (format == SST_LFB_565 && (lanes == 0u || lanes == 2u)) || format == SST_LFB_ZZ;
}
/* Fill `base` and the window for a write lock of `mode` on `buffer`. */
static int base_prepare(uint32_t buffer, int flip, uint32_t mode)
{
    uint32_t format = mode & SST_LFB_FORMAT, lanes = (mode & SST_LFB_RGBALANES) >> SST_LFB_RGBALANES_SHIFT;
    int wide = format == 4u || format == 5u || (format >= 12u && format <= 14u);
    int pipe = (mode & SST_LFB_ENPIXPIPE) != 0;
    GrGC *gc = _GlideRoot.curGC;
    int planes = gc && (gc->state.fbi_config.fbzMode & SST_ENALPHABUFFER);
    if (win_alloc()) return -12;
    if (!win.base) win.base = malloc(WIN_ROWS_MAX * 4096u);
    if (!win.base) return -12;
    uint32_t stride = wide ? 4096u : WIN_STRIDE, words = win.width * (wide ? 1u : 0u) + (wide ? 0u : (win.width + 1u) / 2u);
    uint8_t *w = win_bytes(), *b = (uint8_t *)win.base;
    if (pipe) {
        uint32_t key = 0;
        int keyed = chroma_sentinel(format, lanes, &key);
        if (!win.seed) win.seed = 0x9e3779b9u;
        win.seed ^= (uint32_t)cm_voodoo_glide_stats.lfb_locks * 0x85ebca6bu + 1u;
        if (!win.seed) win.seed = 1;
        for (uint32_t r = 0; r < win.rows; r++) {
            uint32_t *row = (uint32_t *)(void *)(b + (size_t)r * stride);
            for (uint32_t k = 0; k < words; k++)
                row[k] = keyed ? unswizzle(mode, wide ? key : key | (key << 16)) : sentinel();
        }
        STAT(lfb_sentinel_locks);
        if (keyed) STAT(lfb_keyed_locks);
    } else {
        /* the board's current pixels: the colour buffer (Glide's aux-buffer
         * locks are ZA16, native) and, for the formats that also store depth
         * or alpha, the aux buffer */
        int need_aux = format >= 12u || (planes && (format == 2u || format == 5u));
        if (image_prepare(buffer, flip, 0)) return failed;
        if (need_aux) {
            if (!win.aux) win.aux = malloc(WIN_ROWS_MAX * WIN_ROWS_MAX * sizeof(uint16_t));
            if (!win.aux) return -12;
            if (load_rows(GR_BUFFER_AUXBUFFER, flip, 0, win.rows, win.aux, 0)) return failed;
        }
        for (uint32_t r = 0; r < win.rows; r++) {
            const uint16_t *hw = win.image + (size_t)r * WIN_ROWS_MAX;
            const uint16_t *ax = need_aux ? win.aux + (size_t)r * WIN_ROWS_MAX : NULL;
            uint32_t *row = (uint32_t *)(void *)(b + (size_t)r * stride);
            for (uint32_t k = 0; k < words; k++) {
                int exact = 1;
                uint32_t v;
                if (!wide) {
                    uint32_t x = 2u * k, x1 = x + 1u < win.width ? x + 1u : x;
                    uint32_t a0 = need_aux ? ax[x] >= 0x80u : 0u, a1 = need_aux ? ax[x1] >= 0x80u : 0u;
                    v = enc16(format, lanes, hw[x], a0, &exact) | (enc16(format, lanes, hw[x1], a1, &exact) << 16);
                } else if (format == 4u || format == 5u) {
                    v = enc32(lanes, hw[k], need_aux ? ax[k] & 0xffu : 0xffu);
                } else {
                    v = enc16(format - 12u, lanes, hw[k], need_aux ? ax[k] >= 0x80u : 0u, &exact) |
                        ((uint32_t)(need_aux ? ax[k] : 0u) << 16);
                }
                if (!exact) STAT(lfb_near_baselines);
                row[k] = unswizzle(mode, v);
            }
        }
    }
    for (uint32_t r = 0; r < win.rows; r++) memcpy(w + (size_t)r * stride, b + (size_t)r * stride, words * 4u);
    win.kind = K_BASE;
    win.wide = wide;
    return failed;
}
/* The collected stores: the units of the window that differ from what it
 * started as (`image` for the native formats, `base` otherwise), as
 * records; 16-bit formats in 16-bit units (a 32-bit record when both
 * halves of an aligned word changed), 32-bit formats in whole words (a
 * half-word store would write a different set of fields). The baseline
 * then holds them. */
static int lfb_flush(void)
{
    if (!win.deferred && !win.write_open) return failed;
#if defined(CIUKI_GLIDE_CVG)
    /* The packets Glide wrote before the stores go first; ring_flush sends
     * the stores at the first packet they do not commute with (the
     * pixel-pipeline unlock's register restores), which may finish here. */
    if (!ring_busy) {
        ring_flush();
        if (!win.deferred && !win.write_open) return failed;
    }
#endif
    int open = win.write_open;
    win.deferred = 0;
    win.write_open = 0;          /* records below must not recurse into the flush */
    STAT(lfb_flushes);
    int dither = (_GlideRoot.curGC && (_GlideRoot.curGC->state.fbi_config.fbzMode & SST_ENDITHER)) != 0;
    int image = win.kind == K_IMAGE, wide = !image && win.wide;
    uint32_t stride = wide ? 4096u : WIN_STRIDE;
    uint8_t *base = image ? (uint8_t *)win.image : (uint8_t *)win.base, *wb = win_bytes();
    for (uint32_t r = 0; r < win.rows; r++) {
        uint8_t *rowb = base + (size_t)r * stride, *roww = wb + (size_t)r * stride;
        uint32_t bytes = win.width * (wide ? 4u : 2u);
        if (!memcmp(roww, rowb, bytes)) continue;
        int touched = 0;
        if (wide) {
            uint32_t *w = (uint32_t *)(void *)roww, *img = (uint32_t *)(void *)rowb;
            for (uint32_t x = 0; x < win.width; x++) {
                if (w[x] == img[x]) continue;
                record(0x400000u + r * stride + x * 4u, w[x], 4u);
                img[x] = w[x];
                touched = 1;
                STAT(lfb_records);
            }
        } else {
            uint16_t *w = (uint16_t *)(void *)roww, *img = (uint16_t *)(void *)rowb;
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
                touched = 1;
                STAT(lfb_records);
            }
        }
        /* the board converted or blended what it was given: the image row
         * is read back before it is used again (also after dithering) */
        if (touched && (!image || dither)) win.stale[r] = 1;
    }
    records_send();
    win.write_open = open;
    return failed;
}

int ciuki_glide_lfb_allowed(int type, int buffer, int write_mode, int origin, int pixel_pipeline, int fifo_path)
{
    (void)write_mode; (void)pixel_pipeline;
    if ((fifo_path && type == GR_LFB_WRITE_ONLY) || !cm_voodoo_glide_opened) return 1;
    /* Round 3: every lock Glide itself accepts (format, buffer, origin,
     * pixel pipeline; glfb.c refuses the reserved formats and the format/
     * buffer mismatches) is reproduced. Refused here only: a second lock
     * held at the same time on another buffer or origin. Glide hands both
     * locks the same pointer (gc->lfb_ptr), whose loads come from the read
     * buffer and stores go to the write buffer; one window cannot hold the
     * read buffer's pixels and detect the stores to the other buffer (a
     * store of the value just read would be invisible). */
    int ok = buffer >= GR_BUFFER_FRONTBUFFER && buffer <= GR_BUFFER_AUXBUFFER;
    if (ok && type != GR_LFB_WRITE_ONLY && type != GR_LFB_READ_ONLY) ok = 0;
    int flip = origin != GR_ORIGIN_UPPER_LEFT;
    if (ok && win.locks && (win.buffer != (uint32_t)buffer || win.flip != flip)) ok = 0;
    if (!ok) { STAT(lfb_refused); return 0; }
    /* Stores of an earlier write lock: this lock's bookkeeping writes
     * lfbMode, and a new baseline replaces the window. */
    if (pending_lfb() && (win.buffer != (uint32_t)buffer || win.flip != flip || win.kind == K_BASE)) lfb_flush();
    win.in_lock = 1;
    return 1;
}
void ciuki_glide_lfb_locked(int ok, int type, int buffer, unsigned int lfb_mode, void *info_, int fifo_path)
{
    if (fifo_path && type == GR_LFB_WRITE_ONLY) return;
    win.in_lock = 0;
    if (!ok || !cm_voodoo_glide_opened) return;
    int flip = (lfb_mode & SST_LFB_YORIGIN) != 0;
    int native = type == GR_LFB_READ_ONLY || native_mode(lfb_mode);
    if (pending_lfb() && (win.buffer != (uint32_t)buffer || win.flip != flip || !native || win.kind == K_BASE)) lfb_flush();
    if (type == GR_LFB_READ_ONLY && pending_lfb() &&
        _GlideRoot.curGC && (_GlideRoot.curGC->state.fbi_config.fbzMode & SST_ENDITHER))
        lfb_flush();     /* reads see what the hardware made of the stores */
    int e = 0;
    if (native) { if (!pending_lfb()) e = win_prepare((uint32_t)buffer, flip); }
    else e = base_prepare((uint32_t)buffer, flip, lfb_mode);
    if (e) { STAT(lfb_refused); return; }
    STAT(lfb_locks);
    win.locks++;
    win.buffer = (uint32_t)buffer; win.flip = flip;
    if (type == GR_LFB_WRITE_ONLY) {
        /* A pixel-pipeline lock's stores commute with no register store:
         * everything before them (the lock's own fbzMode/lfbMode/zaColor,
         * still in the cvg ring) goes out first. Raw locks need not: the
         * lock's bookkeeping commutes with their stores (commutes()). */
        if (lfb_mode & SST_LFB_ENPIXPIPE) stream_flush();
        win.write_open = 1;
        win.mode = lfb_mode;
        win.strict = (lfb_mode & SST_LFB_ENPIXPIPE) != 0;
        win.fbz = _GlideRoot.curGC ? _GlideRoot.curGC->state.fbi_config.fbzMode : 0u;
        if (!native) STAT(lfb_converted_locks);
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
static int video_call(unsigned, uint32_t, uint32_t, uint32_t, uint32_t, const struct cm_voodoo_timing *);
static int configured_call(unsigned command, void *record, uint32_t bytes)
{
    uint32_t text_bytes = 0;
    const char *text = cm_voodoo_ini_configuration(&text_bytes);
    if (!text) return call(command, record, bytes);
    if (!text_bytes || text_bytes > CM_VOODOO_INI_MAX_TEXT) return -E_INVAL;
    uint32_t size = (uint32_t)sizeof(struct cm_voodoo_ini) + text_bytes;
    struct cm_voodoo_ini *request = calloc(1, size);
    if (!request) return -12;
    if (command == CM_VOODOO_OPEN) memcpy(&request->open, record, sizeof(request->open));
    request->text_bytes = text_bytes;
    memcpy(request->text, text, text_bytes);
    int e = call(command == CM_VOODOO_OPEN ? CM_VOODOO_OPEN_INI : CM_VOODOO_QUERY_INI, request, size);
    if (!e) memcpy(record, &request->info, sizeof(request->info));
    free(request);
    return e;
}
int cm_voodoo_glide_board(void)
{
    if (!io.call || !io.board) return -E_NODEV;
    if (board_known || cm_voodoo_glide_opened) return 0;
    /* fx-voodoo12 round 3: the kernel answers QUERY from Glide's own
     * detection path (sst1InitMapBoard + sst1InitRegisters with
     * sst1InitFillDeviceInfo + sst1InitGetDeviceInfo, voodoo_owner_detect),
     * run once on an idle board as grGlideInit runs it (cvg gpci.c:432-476
     * _grSstDetectResources, sst1 init/init.c:155-163); no OPEN is needed. */
    int e = video_call(CM_VOODOO_QUERY_VIDEO, 7, 0, 2, 1, NULL);
    if (e) return e;
    if (!info.fbi_mb || !info.tmus) return -E_NODEV;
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
static int session_open(const struct cm_voodoo_info *result)
{
    info = *result;
    board_known = 1;
    failed = 0;
    batch.words = 0;
    cm_voodoo_glide_sessions++;
    relay_wanted = (io.open_flags & CM_VOODOO_OPEN_FULLSCREEN) != 0;
    memset(&win, 0, offsetof(__typeof__(win), image));     /* keep the buffers */
    win.kind = K_NONE; win.wide = win.strict = 0;
    win.locks = win.write_open = win.deferred = win.in_lock = 0;
    cm_voodoo_glide_epoch++;
    /* Legacy OPEN carries no table. OPEN_VIDEO replaces this legacy seed
     * with the actual loaded control points before a partial table update. */
    for (unsigned i = 0; i < 32; i++) gamma_shadow[0][i] = gamma_shadow[1][i] = gamma_shadow[2][i] = (uint8_t)(i * 255u / 31u);
#if defined(CIUKI_GLIDE_CVG)
    ring_words = (info.fifo_bytes < RING_MAX_BYTES ? info.fifo_bytes : RING_MAX_BYTES) / 4u;
    sent = top = 0;
#endif
    cm_voodoo_glide_opened = 1;
    return 0;
}
int cm_voodoo_glide_open(uint32_t width, uint32_t height, uint32_t refresh, uint32_t ncol, uint32_t naux)
{
    union { struct cm_voodoo_open o; struct cm_voodoo_info i; } u;
    memset(&u, 0, sizeof(u));
    u.o = (struct cm_voodoo_open){width, height, refresh, ncol, naux, io.open_flags};
    int e = configured_call(CM_VOODOO_OPEN, &u, sizeof(u.i));
    return e ? e : session_open(&u.i);
}
static int video_call(unsigned command, uint32_t resolution, uint32_t refresh, uint32_t ncol, uint32_t naux,
                       const struct cm_voodoo_timing *timing)
{
    struct cm_voodoo_video *request = calloc(1, sizeof(*request));
    if (!request) return -12;
    request->resolution = resolution; request->refresh = refresh;
    request->ncol = ncol; request->naux = naux; request->flags = io.open_flags;
    if (timing) { request->timing = *timing; request->timing_present = 1; }
    uint32_t used = 0;
    int e = 0;
    for (unsigned i = 0; i < CM_VOODOO_VIDEO_SETTINGS && !e; i++) {
        const char *value = cm_voodoo_glide_getenv(cm_voodoo_video_settings[i]);
        if (!value) continue;
        size_t count = strlen(value) + 1u;
        if (count > CM_VOODOO_INI_MAX_TEXT - used) { e = -E_INVAL; break; }
        struct cm_voodoo_video *grown = realloc(request, sizeof(*request) + used + count);
        if (!grown) { e = -12; break; }
        request = grown; request->setting_bytes[i] = (uint32_t)count;
        memcpy(request->data + used, value, count); used += (uint32_t)count;
    }
    uint32_t text_bytes = 0;
    const char *text = cm_voodoo_ini_configuration(&text_bytes);
    if (!e && text_bytes > CM_VOODOO_INI_MAX_TEXT - used) e = -E_INVAL;
    if (!e && text_bytes) {
        struct cm_voodoo_video *grown = realloc(request, sizeof(*request) + used + text_bytes);
        if (!grown) e = -12;
        else {
            request = grown; request->text_bytes = text_bytes;
            memcpy(request->data + used, text, text_bytes); used += text_bytes;
        }
    }
    if (!e) e = call(command, request, (uint32_t)sizeof(*request) + used);
    if (!e) {
        if (command == CM_VOODOO_OPEN_VIDEO) e = session_open(&request->info);
        else info = request->info;
        memcpy(gamma_shadow[0], request->table.red, 32);
        memcpy(gamma_shadow[1], request->table.green, 32);
        memcpy(gamma_shadow[2], request->table.blue, 32);
    }
    free(request);
    return e;
}
int cm_voodoo_glide_video(uint32_t resolution, uint32_t refresh, uint32_t ncol, uint32_t naux,
                          const struct cm_voodoo_timing *timing)
{
    return video_call(CM_VOODOO_OPEN_VIDEO, resolution, refresh, ncol, naux, timing);
}
int cm_voodoo_glide_video_peer(uint32_t resolution, uint32_t refresh, uint32_t ncol, uint32_t naux,
                               const struct cm_voodoo_timing *timing)
{
    if (!cm_voodoo_glide_opened || !info.sli) return -E_NODEV;
    return video_call(CM_VOODOO_PAIR_VIDEO, resolution, refresh, ncol, naux, timing);
}
int cm_voodoo_glide_pair_ready(void)
{
    if (!cm_voodoo_glide_opened || !info.sli) return -E_NODEV;
    struct cm_voodoo_info reply = {0};
    int e = call(CM_VOODOO_PAIR_READY, &reply, sizeof(reply));
    if (!e) info = reply;
    return e;
}
uint32_t cm_voodoo_glide_ring_bytes(void)
{
#if defined(CIUKI_GLIDE_CVG)
    return ring_words * 4u;
#else
    return 0;
#endif
}
int cm_voodoo_glide_alloc_buffers(uint32_t ncol, uint32_t naux)
{
    if (!cm_voodoo_glide_opened) return -E_NODEV;
    if (ncol < 2u || ncol > 3u || naux > 1u) return -E_INVAL;
    if (win.locks) return -16;
    if (cm_voodoo_glide_idle()) return failed;
    struct cm_voodoo_buffers request = {ncol, naux};
    int e = call(CM_VOODOO_ALLOC_BUFFERS, &request, sizeof(request));
    if (!e) {
        info.ncol = ncol; info.naux = naux;
        win.have = 0; win.kind = K_NONE;
        cm_voodoo_glide_epoch++;
    }
    return e;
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
static int gamma_value(uint32_t kind, const double values[3])
{
    if (!cm_voodoo_glide_opened) return -E_NODEV;
    for (unsigned i = 0; i < (kind == CM_VOODOO_GAMMA_RGB ? 3u : 1u); i++)
        if (!(values[i] >= 0 && values[i] <= 1.7976931348623157e308)) return -E_INVAL;
    static const char *const names[4] = {
#ifdef CIUKI_GLIDE_SST1
        "SST_RGAMMA", "SST_GGAMMA", "SST_BGAMMA", "SST_GAMMA",
#else
        "SSTV2_RGAMMA", "SSTV2_GGAMMA", "SSTV2_BGAMMA", "SSTV2_GAMMA",
#endif
    };
    /* Registry lookup uses a scratch buffer. Copy each string before the
     * next lookup; never retain its pointer or pass process pointers. */
    struct cm_voodoo_gamma_value *g = gamma_request;
    uint32_t used = gamma_request_bytes;
    if (!g) {
        g = calloc(1, sizeof(*g));
        if (!g) return -12;
        for (unsigned i = 0; i < 4; i++) {
#ifdef CIUKI_GLIDE_SST1
            if (kind == CM_VOODOO_GAMMA_RGB) break; /* original RGB has no overrides */
#endif
            const char *s = cm_voodoo_glide_getenv(names[i]);
            if (!s) continue;
            size_t count = strlen(s) + 1u;
            if (count > CM_VOODOO_INI_MAX_TEXT - used) { free(g); return -E_INVAL; }
            struct cm_voodoo_gamma_value *grown = realloc(g, sizeof(*g) + used + count);
            if (!grown) { free(g); return -12; }
            g = grown;
            memcpy(g->settings + used, s, count);
            g->setting_bytes[i] = (uint32_t)count;
            used += (uint32_t)count;
        }
        /* SST-1 RGB does not initialize scalar's environment cache. */
#ifdef CIUKI_GLIDE_SST1
        if (kind == CM_VOODOO_GAMMA_SCALAR)
#endif
        { gamma_request = g; gamma_request_bytes = used; }
    }
    g->kind = kind;
    memcpy(g->value_bits, values, sizeof(g->value_bits));
    cm_voodoo_glide_sync();
    if (!failed) fail(call(CM_VOODOO_GAMMA_VALUE, g, (uint32_t)sizeof(*g) + used));
    if (!failed) {
        memcpy(gamma_shadow[0], g->table.red, 32);
        memcpy(gamma_shadow[1], g->table.green, 32);
        memcpy(gamma_shadow[2], g->table.blue, 32);
    }
    if (g != gamma_request) free(g);
    return failed;
}
int cm_voodoo_glide_gamma_rgb(double red, double green, double blue)
{
    const double values[3] = {red, green, blue};
    return gamma_value(CM_VOODOO_GAMMA_RGB, values);
}
int cm_voodoo_glide_gamma(double gamma)
{
    const double values[3] = {gamma, gamma, gamma};
    return gamma_value(CM_VOODOO_GAMMA_SCALAR, values);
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

/* ---- environment (cvg init/parse.c sst1InitGetenv) ------------------------- */
const char *cm_voodoo_glide_getenv(const char *name)
{
    /* parse.c:31-36 REGSTR_PATH_3DFXSW and REGSTR_PATH_GLIDE, checked in
     * regPathList's order (:1107-1110), after the real environment
     * (myGetenv, :1100). kRegKeyBufSize 256 (:1120). */
#ifndef CIUKI_GLIDE_SST1
    static const char *const paths[] = {"Software\\3Dfx Interactive\\Voodoo2\\Glide",
                                        "Software\\3Dfx Interactive\\Voodoo2"};
    static char value[256];
#endif
    if (!name) return NULL;
    const char *e = getenv(name);
    if (e) return e;
#ifndef CIUKI_GLIDE_SST1
    for (unsigned i = 0; io.registry && i < sizeof(paths) / sizeof(paths[0]); i++) {
        value[0] = 0;
        if (io.registry(paths[i], name, value, sizeof(value)) && value[0]) return value;
    }
#endif
    return cm_voodoo_ini_get(name);
}

/* ---- glue.h ---------------------------------------------------------------- */
void cm_voodoo_glide_bind(const struct cm_voodoo_glide_io *p)
{
    free(gamma_request);
    gamma_request = NULL;
    gamma_request_bytes = 0;
    cm_voodoo_ini_reset();
    if (p) io = *p;
    else memset(&io, 0, sizeof(io));
    failed = 0;
    batch.words = 0;
    board_known = 0;
}
int cm_voodoo_glide_flush(void)
{
    int e = cm_voodoo_glide_sync();
    if (cm_voodoo_glide_opened) (void)cm_voodoo_glide_relay_state();
    return e;
}
int cm_voodoo_glide_error(void) { return failed; }
const struct cm_voodoo_info *cm_voodoo_glide_info(void) { return &info; }
unsigned int ciuki_glide_color_buffers(void) { return cm_voodoo_glide_opened ? info.ncol : 0; }
unsigned int ciuki_glide_aux_buffers(void) { return cm_voodoo_glide_opened ? info.naux : 0; }
unsigned int ciuki_glide_front_buffer(void) { return cm_voodoo_glide_opened ? info.front_buffer : 0; }
int cm_voodoo_glide_relay(int fullscreen)
{
    if (!cm_voodoo_glide_opened) return -E_NODEV;
    relay_wanted = fullscreen != 0;
    cm_voodoo_glide_sync();
    struct cm_voodoo_relay r = {fullscreen ? 1u : 0u};
    int e = call(CM_VOODOO_RELAY, &r, sizeof(r));
    if (!e) info.fullscreen = r.fullscreen;
    else if (fullscreen) info.fullscreen = 0;       /* refused: the session stays windowed (voodoo_owner_relay) */
    return e;
}
int cm_voodoo_glide_relay_wanted(void) { return cm_voodoo_glide_opened && relay_wanted; }
int cm_voodoo_glide_relay_state(void)
{
    if (!cm_voodoo_glide_opened) return -E_NODEV;
    /* fx-voodoo12 round 4: QUERY during a session reads the owner's state
     * (voodoo_owner_control CM_VOODOO_QUERY: no detection once detected or
     * while a session exists, then voodoo_owner_info). */
    struct cm_voodoo_info q;
    memset(&q, 0, sizeof(q));
    int e = call(CM_VOODOO_QUERY, &q, sizeof(q));
    if (e) return e;
    info.fullscreen = q.fullscreen;
    info.lost = q.lost;
    return q.lost ? -E_PIPE : q.fullscreen ? 1 : 0;
}
int cm_voodoo_glide_read(uint32_t buffer, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint16_t *out)
{
    if (!cm_voodoo_glide_opened) return -E_NODEV;
    if (!out || !width || !height || buffer > 1u) return -E_INVAL;
    cm_voodoo_glide_sync();
    if (win_alloc()) return -12;
    return read_rows(buffer, x, y, width, height, out);
}
