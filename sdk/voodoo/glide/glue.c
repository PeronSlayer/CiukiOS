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
 * 3. LFB (fx-tdfxfin Part 11; listed changes 0003/0004, Glide2x 0007/0008).
 *    grLfbLock hands applications Glide's lfb_ptr, the window's LFB range,
 *    which the module leaves reserved without access and the session
 *    registers with the kernel (CM_VOODOO_LFB_TRAP). Every load and store an
 *    application makes there faults, and the kernel executes the faulting
 *    instruction on the board, one exact operand at a time in the
 *    processor's order (ciuki/user_trap.h, voodoo_owner_lfb_operand).
 *    Glide's own LFB accesses through the seam are exact too: a store is an
 *    LFB RECORD of its width in program order (an odd width or alignment is
 *    one CM_VOODOO_LFB_ACCESS), a load is one CM_VOODOO_LFB_ACCESS after
 *    everything before it reached the board. A lock first sends everything
 *    Glide produced; while a lock is held every store Glide makes goes out
 *    at once, so Glide's stores and the application's trapped accesses reach
 *    the board in program order. A pointer used after its unlock (outside
 *    Glide's contract: grLfbUnlock ends the pointer's validity) still reaches
 *    the board in instruction order, but not ordered against Glide stores
 *    still buffered after the unlock. The locks of Glide's own region paths
 *    (cvg fifoLfbP; sst1 grLfbWriteRegion, marked the same way since
 *    fx-tdfxfin Part 13) never hand out the pointer and are not counted.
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

/* ---- LFB (fx-tdfxfin Part 11) ------------------------------------------ */
static struct {
    uint32_t locks;                          /* application locks held (not the fifoLfbP region paths) */
    uint32_t region;                         /* inside sst1 grLfbWriteRegion's own lock (Part 13) */
    uint16_t *scratch;                       /* READ_BUFFER replies of cm_voodoo_glide_read */
} lfb;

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
/* Send the complete packets written since the last submission, in order. */
static int ring_flush(void)
{
    if (failed || top <= sent || ring_busy) return failed;
    ring_busy = 1;
    records_send();
    uint32_t *r = ring(), at = sent, end = top;
    int jumped = 0;
    while (at < end) {
        uint32_t n = packet_words(r + at, end - at);
        if (!n) { fail(-E_INVAL); STAT(stray); ring_busy = 0; return failed; }
        if (at + n > end) break;                                   /* being written */
        uint32_t h = r[at];
        at += n;
        if ((h & SSTCP_PKT) == SSTCP_PKT0 && (h & SSTCP_PKT0_FUNC) == (SSTCP_PKT0_JMP_LOCAL & SSTCP_PKT0_FUNC)) {
            jumped = 1;
            break;
        }
    }
    packets_send(sent, at);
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

/* One exact LFB operand through the copied CM_VOODOO_LFB_ACCESS record,
 * after everything Glide produced before it. */
static uint32_t lfb_access(uint32_t offset, uint32_t bytes, uint32_t operation, uint32_t value)
{
    if (failed || !cm_voodoo_glide_opened) return 0;
    stream_flush();
    if (failed) return 0;
    struct cm_voodoo_lfb_access a = {offset, bytes, operation, value};
    fail(call(CM_VOODOO_LFB_ACCESS, &a, sizeof(a)));
    return failed ? 0u : a.value;
}
static uint32_t lfb_load(uint32_t offset, uint32_t bytes)
{
    STAT(lfb_seam_loads);
    return lfb_access(offset, bytes, CM_VOODOO_LFB_LOAD, 0);
}

unsigned int ciuki_glide_get(const volatile void *address, unsigned int size)
{
    uint32_t o = 0, bytes = size & 0xffu;
    if (size & CIUKI_GLIDE_FLOAT) STAT(float_lvalues);
    switch (decode(address, &o)) {
    case A_REG:
        if (bytes != 4u) { STAT(stray); return 0; }
        return register_load((o >> 2) & 0xffu);
    case A_LFB:
        return lfb_load(o - 0x400000u, bytes);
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
        uint32_t pkt[4] = {2u, 0u, SSTCP_PKT1 | (1u << SSTCP_PKT1_NWORDS_SHIFT) | (reg << SSTCP_REGBASE_SHIFT) |
                           (((o >> 10) & 0xfu) << 11), value};
        records_send();
        fail(call(CM_VOODOO_PACKETS, pkt, sizeof(pkt)));
#else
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
    case A_LFB:
        /* Glide's own LFB stores (sst1 grLfbWriteRegion, the splash): exact
         * records of their own width, in program order (the window's LFB
         * pages are never touched; they trap). */
        STAT(lfb_seam_stores);
        if ((bytes == 2u || bytes == 4u) && !(o & (bytes - 1u))) record(o, value, bytes);
        else (void)lfb_access(o - 0x400000u, bytes, CM_VOODOO_LFB_STORE, value);
        return;
    case A_TEX:
        STAT(texture_stores);
        if (bytes != 4u) { STAT(stray); return; }
        record(o, value, 4u);
        return;
    }
}
/* While an application lock is held its pointer's accesses run on the board
 * at once (trapped): each of Glide's stores goes out at once too, except
 * inside sst1 grLfbWriteRegion, where no application access can run
 * between them (ciuki_glide_lfb_region sends them at the end). */
void ciuki_glide_set(volatile void *address, unsigned int value, unsigned int size)
{
    store(address, value, size & 0xffu);
    if (lfb.locks && !lfb.region) { stream_flush(); STAT(lfb_sync_flushes); }
}
void ciuki_glide_set_float(volatile void *address, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    store(address, bits, 4u);
    if (lfb.locks && !lfb.region) { stream_flush(); STAT(lfb_sync_flushes); }
}
/* fx-tdfxfin Part 13 (review r1 finding 18): sst1 grLfbWriteRegion's own
 * lock (patches 0003/0007), marked as cvg's fifoLfbP marks its region
 * paths. Its pointer never reaches the application, so its stores stay
 * buffered as records in program order (one RECORDS call per stream
 * buffer instead of one per store: about 150k calls for a full-screen
 * region before). While an application lock is held they go out once at
 * the end, before the application's next trapped access. */
void ciuki_glide_lfb_region(int begin)
{
    if (begin) { lfb.region = 1; return; }
    lfb.region = 0;
    if (lfb.locks) { stream_flush(); STAT(lfb_sync_flushes); }
}
int ciuki_glide_lfb_in_region(void)
{
    return lfb.region != 0;
}

/* Rows [y, y + n) of a colour buffer (CM_VOODOO_READ_BUFFER), width pixels per row. */
static int read_rows(uint32_t buffer, uint32_t x, uint32_t y, uint32_t width, uint32_t n, uint16_t *out)
{
    if (!lfb.scratch) lfb.scratch = malloc(READ_CHUNK_BYTES + 32u);
    if (!lfb.scratch) return -12;
    uint32_t per = READ_CHUNK_BYTES / (width * 2u);
    if (!per) per = 1;
    for (uint32_t done = 0; done < n && !failed;) {
        uint32_t k = n - done < per ? n - done : per;
        struct cm_voodoo_read_buffer *q = (void *)lfb.scratch;
        *q = (struct cm_voodoo_read_buffer){x, y + done, width, k, buffer};
        int e = call(CM_VOODOO_READ_BUFFER, q, (uint32_t)sizeof(*q) + width * k * 2u);
        STAT(reads);
        if (e) { fail(e); break; }
        memcpy(out + (size_t)done * width, (uint8_t *)lfb.scratch + sizeof(*q), (size_t)width * k * 2u);
        done += k;
    }
    return failed;
}

void ciuki_glide_lfb_locked(int ok, int type, int buffer, unsigned int lfb_mode, void *info_, int fifo_path)
{
    (void)type; (void)buffer; (void)lfb_mode; (void)info_;
    if (fifo_path || !cm_voodoo_glide_opened) return;
    if (!ok) { STAT(lfb_refused); return; }
    /* Everything Glide produced (the lock's own lfbMode/fbzMode included)
     * reaches the board before the first access through the pointer. */
    stream_flush();
    STAT(lfb_locks);
    lfb.locks++;
}
void ciuki_glide_lfb_unlock(int type, int buffer, int fifo_path)
{
    (void)type; (void)buffer;
    if (fifo_path || !cm_voodoo_glide_opened || !lfb.locks) return;
    lfb.locks--;
    /* fx-tdfxfin Part 13: a trapped operand the kernel retired (refused,
     * unsupported, session lost: voodoo_wire.h) did not reach the board;
     * the session latches it here, as the RAM window's refused stores
     * latched at this unlock before Part 11. */
    if (!failed) fail(call(CM_VOODOO_LFB_CHECK, NULL, 0));
}

/* ---- session helpers for init_*.c ---------------------------------------- */
int cm_voodoo_glide_sync(void)
{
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
    lfb.locks = 0;
    lfb.region = 0;
    /* Legacy OPEN carries no table. OPEN_VIDEO replaces this legacy seed
     * with the actual loaded control points before a partial table update. */
    for (unsigned i = 0; i < 32; i++) gamma_shadow[0][i] = gamma_shadow[1][i] = gamma_shadow[2][i] = (uint8_t)(i * 255u / 31u);
#if defined(CIUKI_GLIDE_CVG)
    ring_words = (info.fifo_bytes < RING_MAX_BYTES ? info.fifo_bytes : RING_MAX_BYTES) / 4u;
    sent = top = 0;
#endif
    cm_voodoo_glide_opened = 1;
    /* The lock pointer's range: reserved without access by the module; the
     * kernel executes the accesses that fault there (ciuki/user_trap.h). */
    uintptr_t lfb_range = (uintptr_t)(io.board + 0x400000u);
    if ((uint64_t)lfb_range >> 32) { fail(-E_INVAL); return -E_INVAL; }   /* the wire carries 32-bit addresses */
    struct cm_voodoo_lfb_trap trap = {(uint32_t)lfb_range, CM_VOODOO_LFB_TRAP_BYTES, 1u};
    int e = call(CM_VOODOO_LFB_TRAP, &trap, sizeof(trap));
    if (e) { fail(e); return e; }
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
    if (lfb.locks) return -16;
    if (cm_voodoo_glide_idle()) return failed;
    struct cm_voodoo_buffers request = {ncol, naux};
    int e = call(CM_VOODOO_ALLOC_BUFFERS, &request, sizeof(request));
    if (!e) { info.ncol = ncol; info.naux = naux; }
    return e;
}
int cm_voodoo_glide_idle(void)
{
    if (!cm_voodoo_glide_opened) return 0;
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
    lfb.locks = 0;
    lfb.region = 0;
    free(lfb.scratch);
    lfb.scratch = NULL;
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
    return read_rows(buffer, x, y, width, height, out);
}
