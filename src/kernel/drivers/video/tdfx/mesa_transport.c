/* SPDX-License-Identifier: MIT
 * Command-FIFO transport of the tdfx Mesa port. Register sequences:
 * xf86-video-tdfx 1.5.0 src/tdfx_priv.c (InstallFifo, TDFXSendNOPFifo2D/3D,
 * GetReadPtr, TDFXSyncFifo, TDFXShutdownFifo) and src/tdfx_priv.h register
 * offsets; Glide3x h5 minihwc/linhwc.c hwcInitVideo for the Y origin. */
#include "mesa_transport.h"

#define STATUS 0x0u
#define MISCINIT0 0x10u
#define YORIGIN_SHIFT 18u               /* SST_YORIGIN_TOP, h3defs.h */
#define YORIGIN_MASK (0xfffu << YORIGIN_SHIFT)
#define SST_BUSY (1u << 9)
#define FIFO_BASEADDR0 0x80020u
#define FIFO_BASESIZE0 0x80024u
#define FIFO_BUMP0 0x80028u
#define FIFO_RDPTRL0 0x8002cu
#define FIFO_RDPTRH0 0x80030u
#define FIFO_AMIN0 0x80034u
#define FIFO_AMAX0 0x8003cu
#define FIFO_DEPTH0 0x80044u
#define FIFO_HOLECNT0 0x80048u
#define FIFO_BASESIZE1 0x80054u
#define FIFO_DEPTH1 0x80074u
#define FIFO_THRESH 0x80080u
#define SST_EN_CMDFIFO (1u << 8)
/* TDFXSendNOPFifo2D: SET_PKT2_HEADER(SSTCP_COMMAND), SST_2D_NOP|SST_2D_GO;
 * TDFXSendNOPFifo3D: SET_3DPK4_HEADER(1, 0x48<<3) (nopCMD), 0. */
static const uint32_t nops[] = {(0x04000000u << 3) | 2u, 1u << 8, (1u << 15) | (0x48u << 3) | 4u, 0};
#define NOP_WORDS 4u
/* 2D state the 2D owner keeps in the chip (SstGRegs, h3regs.h). */
static const uint32_t saved_2d[] = {0x100008u, 0x10000cu, 0x100010u, 0x100014u, 0x100030u, 0x100034u, 0x100038u,
                                    0x10004cu, 0x100050u, 0x100054u, 0x100058u, 0x10005cu, 0x100060u, 0x100064u,
                                    0x100068u, 0x10006cu};
#define SAVED_2D (sizeof(saved_2d) / sizeof(*saved_2d))

uint32_t tdfx_tile_address(uint32_t base, uint32_t tile_stride, uint32_t x_byte, uint32_t y)
{
    uint32_t tile = (y >> 5) * tile_stride + (x_byte >> 7);
    return base + tile * 4096u + (y & 31u) * 128u + (x_byte & 127u);
}
bool tdfx_fifo_busy(const struct tdfx_fifo_io *io)
{
    uint32_t size = io->read(io->ctx, FIFO_BASESIZE0), depth = io->read(io->ctx, FIFO_DEPTH0);
    uint32_t size1 = io->read(io->ctx, FIFO_BASESIZE1), depth1 = io->read(io->ctx, FIFO_DEPTH1);
    return size == UINT32_MAX || depth == UINT32_MAX || size1 == UINT32_MAX || depth1 == UINT32_MAX ||
        ((size | size1) & SST_EN_CMDFIFO) || depth || depth1;
}
/* A clock deadline alone cannot contain a stopped timer. Keep the upstream
 * FIFO protocol, but bound both polling paths even if time stops or reverses.
 * This is a platform failure, never an idle proof. */
struct fifo_wait { uint64_t start, previous; unsigned polls; };
static struct fifo_wait wait_begin(const struct tdfx_fifo_io *io)
{
    uint64_t now = io->now(io->ctx);
    return (struct fifo_wait){.start = now, .previous = now};
}
static bool wait_expired(const struct tdfx_fifo_io *io, struct fifo_wait *w)
{
    uint64_t now = io->now(io->ctx);
    bool expired = now < w->previous || now - w->start > TDFX_FIFO_TIMEOUT_US ||
        ++w->polls >= TDFX_FIFO_POLL_LIMIT;
    w->previous = now;
    return expired;
}
/* Direct register writes wait for a free PCI FIFO entry (STATUS[4:0]). */
static int put(const struct tdfx_fifo_io *io, uint32_t reg, uint32_t value)
{
    struct fifo_wait wait = wait_begin(io);
    for (;;) {
        uint32_t s = io->read(io->ctx, STATUS);
        if (s == UINT32_MAX) return -5;
        if (s & 31u) break;
        if (wait_expired(io, &wait)) return -110;
    }
    io->write(io->ctx, reg, value);
    return 0;
}
static void install(const struct tdfx_fifo_io *io, const struct tdfx_mesa_config *c)
{
    uint32_t fifo = c->fifo;
    io->write(io->ctx, FIFO_BASEADDR0, fifo >> 12);
    io->write(io->ctx, FIFO_BUMP0, 0);
    io->write(io->ctx, FIFO_RDPTRL0, fifo);
    io->write(io->ctx, FIFO_RDPTRH0, 0);
    io->write(io->ctx, FIFO_AMIN0, fifo - 4u);
    io->write(io->ctx, FIFO_AMAX0, fifo - 4u);
    io->write(io->ctx, FIFO_DEPTH0, 0);
    io->write(io->ctx, FIFO_HOLECNT0, 0);
    io->write(io->ctx, FIFO_THRESH, c->device == 0x0003u ? ((0x9u << 5) | 0x2u) : ((0xfu << 5) | 0x8u));
    io->write(io->ctx, FIFO_BASESIZE0, ((CM_TDFX_FIFO_BYTES >> 12) - 1u) | SST_EN_CMDFIFO);
}
static uint32_t read_pointer(const struct tdfx_fifo_io *io)
{
    uint32_t a, b;
    for (unsigned i = 0; i < 64u; i++) {
        a = io->read(io->ctx, FIFO_RDPTRL0);
        b = io->read(io->ctx, FIFO_RDPTRL0);
        if (a == b) return a;
    }
    return UINT32_MAX;
}
/* TDFXSyncFifo: the NOPs are in the ring; wait until the read pointer has
 * passed them, the FIFO is empty, then three consecutive idle STATUS reads. */
static int drain(const struct tdfx_fifo_io *io, uint32_t end, struct tdfx_fifo_stats *st)
{
    struct fifo_wait wait = wait_begin(io);
    unsigned idle = 0;
    for (;;) {
        uint32_t pointer = read_pointer(io), depth = io->read(io->ctx, FIFO_DEPTH0), status = io->read(io->ctx, STATUS);
        if (st) { st->waits++; st->last_read_pointer = pointer; st->last_status = status; }
        if (pointer == UINT32_MAX || depth == UINT32_MAX || status == UINT32_MAX) return -5;
        if (pointer == end && !depth && !(status & SST_BUSY)) { if (++idle == 3u) return 0; }
        else idle = 0;
        if (wait_expired(io, &wait)) return -110;
    }
}
/* Preflight the complete group before any register access. A malformed
 * late packet must not follow an earlier executed chunk. The caller still
 * owns semantic verification; this is transport grammar/extent checking. */
static int preflight(const struct tdfx_fifo_submission *s)
{
    const struct tdfx_fifo_io *io = s->io;
    const struct tdfx_mesa_config *c = s->config;
    const uint32_t ring = CM_TDFX_FIFO_BYTES / 4u - NOP_WORDS - 8u;
    if (!io || !io->read || !io->write || !io->vram_write || !io->now || !io->barrier ||
        !c || !s->words || !s->count || !c->height || c->height > 4096u ||
        (c->fifo & 4095u) || c->fifo < 4096u || c->fifo > UINT32_MAX - CM_TDFX_FIFO_BYTES)
        return -22;
    for (uint32_t at = 0; at < s->count;) {
        uint32_t n = cm_tdfx_packet_words(s->words + at, s->count - at);
        if (!n || n > ring) return -22;
        at += n;
    }
    return 0;
}
struct fifo_checkpoint {
    uint32_t misc, saved[SAVED_2D], at, count;
};
int tdfx_fifo_submit_group(const struct tdfx_fifo_submission *s, unsigned chips)
{
    if (!s || (chips != 1 && chips != 2 && chips != 4)) return -22;
    struct fifo_checkpoint saved[4] = {0};
    for (unsigned chip = 0; chip < chips; chip++) {
        int e = preflight(&s[chip]);
        if (e) return e;
        /* Copied interfaces for the same aperture are not independent
         * dies: installing the second FIFO would clobber the first one. */
        for (unsigned prior = 0; prior < chip; prior++)
            if (s[prior].io->ctx == s[chip].io->ctx && s[prior].io->read == s[chip].io->read &&
                s[prior].io->write == s[chip].io->write) return -22;
    }
    /* Snapshot the whole board before the first write. Reading an
     * inaccessible saved register is a bus error, never a state value. */
    for (unsigned chip = 0; chip < chips; chip++) {
        const struct tdfx_fifo_io *io = s[chip].io;
        if (tdfx_fifo_busy(io)) return -16;
        saved[chip].misc = io->read(io->ctx, MISCINIT0);
        if (saved[chip].misc == UINT32_MAX) return -5;
        for (unsigned i = 0; i < SAVED_2D; i++) {
            saved[chip].saved[i] = io->read(io->ctx, saved_2d[i]);
            if (saved[chip].saved[i] == UINT32_MAX) return -5;
        }
    }
    for (unsigned chip = 0; chip < chips; chip++) {
        const struct tdfx_fifo_io *io = s[chip].io;
        int e = put(io, MISCINIT0, (saved[chip].misc & ~YORIGIN_MASK) |
            ((s[chip].config->height - 1u) << YORIGIN_SHIFT));
        if (e) return e;
    }
    const uint32_t ring = CM_TDFX_FIFO_BYTES / 4u - NOP_WORDS - 8u;
    for (;;) {
        bool work = false;
        for (unsigned chip = 0; chip < chips; chip++) {
            struct fifo_checkpoint *p = &saved[chip];
            const struct tdfx_fifo_submission *x = &s[chip];
            p->count = 0;
            while (p->at + p->count < x->count) {
                uint32_t k = cm_tdfx_packet_words(x->words + p->at + p->count, x->count - p->at - p->count);
                if (p->count + k > ring) break; /* preflight proved 0 < k <= ring */
                p->count += k;
            }
            if (p->count) { install(x->io, x->config); work = true; }
        }
        if (!work) break;
        /* Every participant is installed before commands are made visible.
         * BAR/decode and FIFO claims stay with the group on any failure. */
        for (unsigned chip = 0; chip < chips; chip++) {
            const struct fifo_checkpoint *p = &saved[chip];
            const struct tdfx_fifo_submission *x = &s[chip];
            if (!p->count) continue;
            const struct tdfx_fifo_io *io = x->io;
            for (uint32_t i = 0; i < p->count; i++)
                io->vram_write(io->ctx, x->config->fifo + 4u * i, x->words[p->at + i]);
            for (uint32_t i = 0; i < NOP_WORDS; i++)
                io->vram_write(io->ctx, x->config->fifo + 4u * (p->count + i), nops[i]);
        }
        for (unsigned chip = 0; chip < chips; chip++) if (saved[chip].count)
            s[chip].io->barrier(s[chip].io->ctx);
        for (unsigned chip = 0; chip < chips; chip++) {
            const struct tdfx_fifo_submission *x = &s[chip];
            uint32_t count = saved[chip].count;
            if (!count) continue;
            int e = drain(x->io, x->config->fifo + 4u * (count + NOP_WORDS), x->stats);
            if (x->stats) { x->stats->chunks++; x->stats->words += count; }
            /* Even a completed master's FIFO remains owned until its
             * slaves complete. No shutdown or desktop restore on error. */
            if (e) return e;
        }
        for (unsigned chip = 0; chip < chips; chip++) if (saved[chip].count) {
            const struct tdfx_fifo_io *io = s[chip].io;
            io->write(io->ctx, FIFO_BASESIZE0, 0);
            saved[chip].at += saved[chip].count;
        }
    }
    /* All dies have completed every chunk before any desktop state returns.
     * Stop on the first failed restore; callers retain the entire board. */
    for (unsigned chip = 0; chip < chips; chip++) {
        const struct tdfx_fifo_io *io = s[chip].io;
        int e = put(io, MISCINIT0, saved[chip].misc);
        for (unsigned i = 0; !e && i < SAVED_2D; i++) e = put(io, saved_2d[i], saved[chip].saved[i]);
        if (e) return e;
        if (io->read(io->ctx, MISCINIT0) != saved[chip].misc) return -5;
        for (unsigned i = 0; i < SAVED_2D; i++)
            if (io->read(io->ctx, saved_2d[i]) != saved[chip].saved[i]) return -5;
    }
    return 0;
}
int tdfx_fifo_submit(const struct tdfx_fifo_io *io, const struct tdfx_mesa_config *c, const uint32_t *w, uint32_t n,
                     struct tdfx_fifo_stats *st)
{
    const struct tdfx_fifo_submission s = {io, c, w, n, st};
    return tdfx_fifo_submit_group(&s, 1);
}
