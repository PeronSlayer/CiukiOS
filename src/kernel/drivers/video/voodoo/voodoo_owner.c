/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: kernel owner of a Voodoo Graphics / Voodoo2 board
 * (voodoo_owner.h). Session lifecycle, the relay (second display owner) and
 * the two replay transports:
 *   - Voodoo Graphics: verified records become direct MMIO stores, each one
 *     after PCI FIFO room is known (status & 0x3f), as Glide sst1's
 *     GR_CHECK_FOR_ROOM / _grSpinFifo do (sst1 fxglide.h:1471-1478);
 *   - Voodoo2: verified packets go into the kernel's memory command FIFO
 *     (voodoo_cmdfifo_enable) through the CPU window at BAR0 + 2 MiB, as
 *     Glide cvg writes its own ring (cvg fxglide.h:1900-1935 HW_FIFO_PTR,
 *     fifo.c _FifoMakeRoom). The ring is drained before it wraps, so the
 *     reader never runs ahead of the writer; Glide's local jump is replaced
 *     by the kernel's own.
 * Every wait has a deadline; a failed wait gives the monitor back (relay to
 * VGA, voodoo_exit) and ends the session. */
#include "voodoo_owner.h"
#include "voodoo_regs.h"

#define EINVAL_ 22
#define EBUSY_ 16
#define ENODEV_ 19
#define EPIPE_ 32
#define EACCES_ 13
#define ETIMEDOUT_ 110
#define ENOSPC_ 28
#define EOPNOTSUPP_ 95
#define RING_END_ADJUST 16u          /* cvg fxglide.h FIFO_END_ADJUST: nop + jmp + pad */

static uint32_t rd(struct voodoo_owner *o, uint32_t at) { return o->io.read(o->io.ctx, at); }
static void wr(struct voodoo_owner *o, uint32_t at, uint32_t v) { o->io.write(o->io.ctx, at, v); }
static uint64_t now(struct voodoo_owner *o) { return o->io.now(o->io.ctx); }

int voodoo_pick_board(const struct voodoo_pci_id *ids, unsigned count, unsigned *others)
{
    int pick = -1;
    unsigned extra = 0;
    for (unsigned i = 0; i < count; i++) {
        if (voodoo_chip_of(ids[i].vendor, ids[i].device) == VOODOO_NONE) continue;
        if (pick < 0) pick = (int)i; else extra++;
    }
    if (others) *others = extra;
    return pick;
}

int voodoo_owner_claim(struct voodoo_owner *o, const struct voodoo_io *io, uint16_t device, uint8_t revision,
                       const struct voodoo_display *display)
{
    if (!o || !io || !display || !display->acquire || !display->release) return -EINVAL_;
    if (voodoo_chip_of(0x121au, device) == VOODOO_NONE) return -ENODEV_;
    unsigned char *p = (unsigned char *)o;
    for (unsigned long i = 0; i < sizeof(*o); i++) p[i] = 0;
    o->io = *io; o->display = *display; o->device = device; o->revision = revision; o->state = VOODOO_IDLE;
    return 0;
}
int voodoo_owner_claim_peer(struct voodoo_owner *o, const struct voodoo_io *io, uint8_t revision,
                            const uint32_t phys[2])
{
    if (!o || !io || !phys || !io->cfg_read || !io->cfg_write || !io->read || !io->write || !io->write16 ||
        !io->now || !io->delay || !phys[0] || !phys[1] || phys[0] == phys[1] ||
        ((phys[0] | phys[1]) & (VD_BAR_BYTES-1u))) return -EINVAL_;
    if (o->state != VOODOO_IDLE || o->off || o->peer_bound || o->board.mapped || o->detected || o->detect_error)
        return -EBUSY_;
    o->peer_io = *io; o->peer_revision = revision;
    o->phys[0] = phys[0]; o->phys[1] = phys[1]; o->peer_bound = true;
    return 0;
}

void voodoo_owner_info(const struct voodoo_owner *o, struct cm_voodoo_info *i)
{
    const struct voodoo_board *b = &o->board;
    /* Round 3: memory and TMUs as Glide's detection found them (QUERY
     * before any session, or the last OPEN's own detection); zero while
     * unknown. */
    const struct voodoo_found *f = &o->found;
    *i = (struct cm_voodoo_info){.device = o->device, .revision = o->revision, .dac = f->dac,
        .fbi_mb = f->fbi_mb, .tmus = f->tmus, .tmu_mb = {f->tmu_mb[0], f->tmu_mb[1]},
        .width = b->mode ? b->mode->width : 0u, .height = b->mode ? b->mode->height : 0u,
        .refresh = b->mode ? b->mode->refresh : 0u, .ncol = b->ncol, .naux = b->naux,
        .mem_offset = b->mode ? b->mode->mem_offset : 0u, .fifo_start = b->fifo_start, .fifo_bytes = b->fifo_size,
        .fullscreen = o->fullscreen, .lost = o->state == VOODOO_LOST,
        .boards = o->peer_bound ? 2u : 1u, .sli = o->paired, .tiles_x = b->mode ? b->mode->tiles_in_x : 0u,
        .peer_revision = o->peer_revision, .peer_dac = (uint32_t)o->peer_board.dac,
        .peer_fbi_mb = o->peer_board.fbi_mem_mb, .peer_tmus = o->peer_board.tmus,
        .peer_tmu_mb = {o->peer_board.tmu_mem_mb[0], o->peer_board.tmu_mem_mb[1]},
        .monitor = b->mapped ? b->monitor : -1,
        .peer_monitor = o->peer_board.mapped ? o->peer_board.monitor : -1,
        .master_index = o->master_index, .front_buffer = o->front_buffer};
}

/* Normalize the original caller's master/slave address swap into the
 * private logical screen. The two complete original hardware objects and
 * their independent resource/parser authority move together. No large
 * temporary goes on the kernel stack, and no decode is changed here.
 * Called only before SLI setup or after complete original shutdown. */
static void swap_roles(struct voodoo_owner *o)
{
    unsigned char *m = (unsigned char *)&o->board, *s = (unsigned char *)&o->peer_board;
    for (unsigned i = 0; i < sizeof(o->board); i++) { unsigned char v = m[i]; m[i] = s[i]; s[i] = v; }
    o->board.peer = &o->peer_board; o->peer_board.peer = &o->board;
    if (o->board.mode) o->board.mode = &o->board.active_mode;
    if (o->peer_board.mode) o->peer_board.mode = &o->peer_board.active_mode;
    if (o->board.init_timing) o->board.init_timing = &o->board.init_video;
    if (o->peer_board.init_timing) o->peer_board.init_timing = &o->peer_board.init_video;
    struct voodoo_io io = o->io; o->io = o->peer_io; o->peer_io = io;
    struct cg_ini *ini = o->ini; o->ini = o->peer_ini; o->peer_ini = ini;
    uint32_t phys = o->phys[0]; o->phys[0] = o->phys[1]; o->phys[1] = phys;
    uint8_t revision = o->revision; o->revision = o->peer_revision; o->peer_revision = revision;
    o->master_index ^= 1u;
}

static void give_monitor_back(struct voodoo_owner *o)
{
    if (o->board.mapped) {
        if (o->board.fault) voodoo_exit(&o->board, o->board.reason);
        else voodoo_relay(&o->board, true);
    }
    if (o->peer_bound && o->peer_board.mapped && !o->peer_board.vga) {
        if (o->peer_board.fault) voodoo_exit(&o->peer_board, o->peer_board.reason);
        else voodoo_relay(&o->peer_board, true);
    }
    if (o->fullscreen) o->stats.relay_vga++;
    o->fullscreen = false;
    if (o->display_held) { o->display_held = false; o->display.release(o->display.ctx); }
}
void voodoo_owner_revoke(struct voodoo_owner *o, const char *reason, bool kill)
{
    if (!o || o->state == VOODOO_ABSENT) return;
    o->stats.revokes++;
    give_monitor_back(o);
    if (kill && o->state == VOODOO_SESSION) { o->state = VOODOO_LOST; o->lost_reason = reason ? reason : "revoked"; }
}
static int lost(struct voodoo_owner *o, const char *why)
{
    if (o->peer_bound) o->pair_retained = true;
    voodoo_exit(&o->board, why);
    voodoo_owner_revoke(o, why, true);
    return -EPIPE_;
}
static int live(struct voodoo_owner *o, uint32_t session)
{
    if (o->state == VOODOO_LOST && o->session == session) return -EPIPE_;
    if (o->state != VOODOO_SESSION) return -ENODEV_;
    return o->session == session ? 0 : -EACCES_;
}

/* ---- Voodoo2 ring ---- */
static uint32_t ring_reader(struct voodoo_owner *o)
{
    return rd(o, (uint32_t)VR_CMDFIFORDPTR << 2) - o->board.fifo_start;
}
static int ring_wait(struct voodoo_owner *o, uint32_t want)
{
    uint64_t start = now(o);
    for (uint32_t n = 0;; n++) {
        uint32_t master = ring_reader(o);
        uint32_t slave = !o->board.sli_enabled ? want :
            o->peer_io.read(o->peer_io.ctx, (uint32_t)VR_CMDFIFORDPTR << 2) - o->peer_board.fifo_start;
        if (master == want && slave == want) return 0;
        o->stats.waits++;
        if (n >= VOODOO_READ_CAP || now(o) - start > VOODOO_WAIT_US) return -ETIMEDOUT_;
    }
}
static int ring_put(struct voodoo_owner *o, const uint32_t *w, uint32_t n)
{
    uint32_t bytes = n * 4u, size = o->board.fifo_size - RING_END_ADJUST;
    if (bytes > size) return -ENOSPC_;
    if (o->ring_at + bytes > size) {
        /* Drain, then the local jump to the ring start (cvg fxglide.h
         * SSTCP_PKT0_JMP_LOCAL, address in words), executed at once. */
        if (ring_wait(o, o->ring_at)) return -ETIMEDOUT_;
        wr(o, VD_CMDFIFO_ADDR + o->ring_at, VD_PKT0_JMP_LOCAL << 3 | ((o->board.fifo_start >> 2) << 6));
        if (ring_wait(o, 0)) return -ETIMEDOUT_;
        o->ring_at = 0;
    }
    for (uint32_t i = 0; i < n; i++) wr(o, VD_CMDFIFO_ADDR + o->ring_at + 4u * i, w[i]);
    o->ring_at += bytes;
    o->stats.replayed_words += n;
    return 0;
}
/* Whole packets only; a long stream is split at packet boundaries. */
static int ring_submit(struct voodoo_owner *o, const uint32_t *w, uint32_t n)
{
    for (uint32_t at = 0; at < n;) {
        uint32_t len = voodoo_packet_words(w + at, n - at), run = 0;
        if (!len) return -EINVAL_;
        while (at + run + len <= n && (run + len) * 4u <= (o->board.fifo_size - RING_END_ADJUST) / 2u) {
            run += len;
            len = at + run < n ? voodoo_packet_words(w + at + run, n - at - run) : 0;
            if (!len) break;
        }
        if (!run) run = voodoo_packet_words(w + at, n - at);
        int e = ring_put(o, w + at, run);
        if (e) return e;
        at += run;
    }
    return 0;
}
static int ring_idle(struct voodoo_owner *o)
{
    const uint32_t nop = 0;                          /* SSTCP_PKT0_NOP */
    if (ring_put(o, &nop, 1) || ring_wait(o, o->ring_at)) return -ETIMEDOUT_;
    return voodoo_idle(&o->board) ? -ETIMEDOUT_ : 0;
}

/* ---- Voodoo Graphics direct stores ---- */
static int room(struct voodoo_owner *o)
{
    if (o->fifo_free) { o->fifo_free--; return 0; }
    uint64_t start = now(o);
    for (uint32_t n = 0;; n++) {
        uint32_t f = voodoo_fifo_free(&o->board);
        if (o->board.sli_enabled) {
            uint32_t sf;
            if (o->board.chip == VOODOO_SST1) {
                if (voodoo_sli_pci_owner(&o->board, true)) return -EPIPE_;
                sf = voodoo_fifo_free(&o->board);
                if (voodoo_sli_pci_owner(&o->board, false)) return -EPIPE_;
            } else sf = voodoo_fifo_free(&o->peer_board);
            if (sf < f) f = sf;
        }
        if (f) { o->fifo_free = f - 1u; return 0; }
        o->stats.waits++;
        if (n >= VOODOO_READ_CAP || now(o) - start > VOODOO_WAIT_US) return -ETIMEDOUT_;
    }
}
static int direct_submit(struct voodoo_owner *o, const uint32_t *w, uint32_t n)
{
    for (uint32_t k = 0; k < n; k += 2) {
        uint32_t at = w[k] & 0xffffffu;
        if (room(o)) return -ETIMEDOUT_;
        if (w[k] & VOODOO_REC_16BIT) o->io.write16(o->io.ctx, at, w[k + 1] & 0xffffu);
        else wr(o, at, w[k + 1]);
    }
    o->stats.replayed_words += n / 2u;
    return 0;
}
static int engine_idle(struct voodoo_owner *o)
{
    o->fifo_free = 0;
    if (o->board.cmdfifo) return ring_idle(o);
    return voodoo_idle(&o->board) ? -ETIMEDOUT_ : 0;
}
/* In triple mode engine idle does not complete a pending vertical-retrace
 * swap (SST-1 specification, swapbufferCMD). Never read or publish an
 * attachment selector until both participating display counters settle. */
static int swaps_idle(struct voodoo_owner *o)
{
    uint64_t start=now(o);
    for (uint32_t n=0;;n++) {
        uint32_t master=rd(o,0), slave=master;
        if (o->board.sli_enabled) {
            if (o->board.chip==VOODOO_SST1) {
                if (voodoo_sli_pci_owner(&o->board,true)) return -EPIPE_;
                slave=rd(o,0);
                if (voodoo_sli_pci_owner(&o->board,false)) return -EPIPE_;
            } else slave=o->peer_io.read(o->peer_io.ctx,0);
        }
        if (master==UINT32_MAX || slave==UINT32_MAX) return -EPIPE_;
        if (!((master|slave)&(7u<<28))) {
            uint32_t front=(master>>10)&3u;
            if (front>=o->board.ncol || front!=((slave>>10)&3u)) return -EPIPE_;
            o->front_buffer=front;
            return 0;
        }
        if (n>=VOODOO_READ_CAP || now(o)-start>VOODOO_WAIT_US) return -ETIMEDOUT_;
    }
}
/* One register store by the kernel inside the session (lfbMode for the
 * window copy): through the ring on Voodoo2, direct on Voodoo Graphics. */
static int kernel_store(struct voodoo_owner *o, uint32_t reg, uint32_t v)
{
    if (o->board.cmdfifo) {
        const uint32_t pkt[2] = {1u | (reg << 3) | (VD_CHIP_FBI << 11) | (1u << 16), v};
        return ring_put(o, pkt, 2);
    }
    if (room(o)) return -ETIMEDOUT_;
    wr(o, reg << 2, v);
    return 0;
}

static void keep_found(struct voodoo_owner *o)
{
    const struct voodoo_board *b = &o->board;
    o->found = (struct voodoo_found){(uint32_t)b->dac, b->fbi_mem_mb, b->tmus, {b->tmu_mem_mb[0], b->tmu_mem_mb[1]}};
    o->detected = true;
    o->detect_error = 0;
}
/* Glide's hwInitP. Round 5 (point 1): set by a bring-up (the detection or
 * an OPEN) and cleared by the shutdown that ends it; voodoo_exit leaves
 * mapped set with the fault, so both are tested. */
static bool initialised(const struct voodoo_owner *o) { return o->board.mapped && !o->board.fault; }
/* sst1InitMapBoard's defaults + sst1InitRegisters (with
 * sst1InitFillDeviceInfo): voodoo_board_init; a failure has already given
 * the monitor back (voodoo_exit). */
static int bring_up(struct voodoo_owner *o)
{
    o->stats.bringups++;
    if (o->peer_bound) {
        const struct voodoo_io io[2] = {o->io, o->peer_io};
        const uint8_t revision[2] = {o->revision, o->peer_revision};
        struct cg_ini *const ini[2] = {o->ini, o->peer_ini};
        int e = voodoo_boards_init(&o->board, &o->peer_board, io, o->device, revision, o->phys, ini, o->video);
        o->paired = !e && o->board.sli_detected && o->peer_board.sli_detected;
        return e;
    }
    return voodoo_board_init_configured(&o->board, &o->io, o->device, o->revision, o->ini, o->video);
}
/* Round 5 (point 1): the end of a program's use of the board. cvg
 * grSstWinClose (gsst.c:1640-1730: sst1InitIdle, sst1InitCmdFifo off,
 * sst1InitIdle, sst1InitShutdown, hwInitP = FXFALSE) and sst1's
 * (gsst.c:1078-1130: initIdle, initDisableTransport, initRestoreVideo =
 * vgdrvr.c:79-81 sst1InitShutdown); grGlideShutdown runs the same for a
 * board a detection-only program initialised (gglide.c:2009-2027). The
 * Voodoo2 ring is drained first through the kernel's own FIFO (a NOP and
 * the reader caught up); a timeout only makes the board safe. Glide's
 * sst1InitCaching(FXFALSE) before it is the kernel mapping's (driver.c
 * keeps the bound board's mapping and MTRR pair for its lifetime). */
static int shut_down(struct voodoo_owner *o)
{
    if (o->peer_bound && (o->board.fault || o->peer_board.fault)) {
        o->pair_retained = true;
        voodoo_exit(&o->board, "paired_fault");
        voodoo_exit(&o->peer_board, "paired_fault");
        return o->board.fault ? o->board.fault : o->peer_board.fault;
    }
    if (o->board.sli_enabled) {
        int e = o->board.cmdfifo ? ring_idle(o) : voodoo_idle(&o->board);
        if (!e && o->board.cmdfifo) e = voodoo_cmdfifo_disable(&o->board);
        if (!e) e = voodoo_sli_shutdown(&o->board);
        if (e) { o->pair_retained = true; voodoo_exit(&o->board, "paired_shutdown"); return e; }
    }
    /* A peer is independently initialized even when no ribbon is detected.
     * Shutdown both originals; no peer alias/claim is retired on failure. */
    if (o->peer_bound && o->peer_board.mapped && !o->board.sli_enabled) {
        int e = voodoo_board_shutdown(&o->peer_board);
        if (e) {
            o->pair_retained = true;
            voodoo_exit(&o->board, "peer_shutdown");
            return e;
        }
    }
    if (!initialised(o)) {
        if (o->board.fault) voodoo_exit(&o->board, o->board.reason);
        o->board.mapped = false;
        return o->board.fault;
    }
    if (o->board.cmdfifo && ring_idle(o)) {
        if (o->peer_bound) o->pair_retained = true;
        voodoo_exit(&o->board, "shutdown_timeout");
        o->board.mapped = false;
        return o->board.fault;
    }
    o->stats.shutdowns++;
    int e = voodoo_board_shutdown(&o->board);          /* mapped = false: the next OPEN brings it up */
    if (e && o->peer_bound) o->pair_retained = true;
    o->board.mapped = false;
    if (!e && o->master_index) {
        swap_roles(o);             /* grSstWinClose restores enumeration order */
        keep_found(o);
    }
    return e;
}
int voodoo_owner_detect(struct voodoo_owner *o)
{
    if (!o || o->state == VOODOO_ABSENT || o->off) return -ENODEV_;
    if (o->pair_retained) return -EPIPE_;
    if (o->detected) return 0;
    if (o->detect_error) return o->detect_error;
    if (o->state != VOODOO_IDLE) return -EBUSY_;
    o->stats.detects++;
    int e = initialised(o) ? 0 : bring_up(o);
    /* Round 5 (point 1): the detection-only program's grGlideShutdown. */
    if (!e) keep_found(o);
    int s = shut_down(o);
    if (!e) e = s;
    if (e) { o->detected = false; o->detect_error = e; return e; }
    return 0;
}

int voodoo_owner_open(struct voodoo_owner *o, uint32_t session, const struct cm_voodoo_open *a,
                      struct cm_voodoo_info *info)
{
    if (!o || !a || !session || (a->flags & ~CM_VOODOO_OPEN_FULLSCREEN)) return -EINVAL_;
    if (o->state == VOODOO_SESSION || o->state == VOODOO_LOST) { o->stats.refused_opens++; return -EBUSY_; }
    if (o->state != VOODOO_IDLE || o->off) return -ENODEV_;
    if (o->pair_retained) return -EPIPE_;
    /* grSstWinOpen (cvg gsst.c:470-549) brings the board up when it is not
     * initialised, which round 5 (point 1) makes every program's first
     * OPEN: its previous CLOSE shut the board down (gsst.c:472-479 "If
     * we've been closed via grSstWinClose then we need to re-init the hw
     * registers"). The monitor sense is taken again at the session's first
     * switch, as every grSstWinOpen's sst1InitVideoBuffers does. */
    bool fresh = !initialised(o);
    int e = fresh ? bring_up(o) : 0;
    if (!e) o->board.monitor = -1;
    bool monitor_pair = !e && o->peer_bound && o->board.chip == VOODOO_CVG &&
        (o->paired || o->board.sli_paired);
    if (!e && (o->paired || monitor_pair)) {
        e = o->video ? voodoo_video_open_request(&o->peer_board, o->video) :
            voodoo_video_open(&o->peer_board, a->width, a->height, a->refresh, a->ncol, a->naux);
        if (!e) e = voodoo_clear_texture_memory(&o->peer_board);
    }
    if (!e) e = o->video ? voodoo_video_open_request(&o->board, o->video) :
        voodoo_video_open(&o->board, a->width, a->height, a->refresh, a->ncol, a->naux);
    /* Round 2 point 7: no texel of an earlier session survives an OPEN. */
    if (!e) e = voodoo_clear_texture_memory(&o->board);
    if (!e && monitor_pair) {
        /* Execute both complete original detectors before selecting the
         * logical master, as gsst.c:820-1005 does. Keep the relay on the
         * desktop during these offscreen measurements; only its presenter
         * grant below may expose either initialized output. */
        e = voodoo_monitor_detect(&o->board);
        if (!e) e = voodoo_monitor_detect(&o->peer_board);
        if (!e && !o->board.monitor && o->peer_board.monitor) swap_roles(o);
    }
    if (!e && o->paired) {
        const unsigned char *m = (const unsigned char *)&o->board.init_video;
        const unsigned char *s = (const unsigned char *)&o->peer_board.init_video;
        for (unsigned i = 0; i < sizeof(o->board.init_video); i++) if (m[i] != s[i]) { e = -EINVAL_; break; }
        if (!e) {
            o->peer_board.init_timing = o->board.init_timing;
            e = voodoo_sli_setup(&o->board, &o->peer_board);
        }
    }
    if (!e && o->board.chip == VOODOO_CVG) e = voodoo_cmdfifo_enable(&o->board);
    if (!e && o->board.sli_enabled && o->board.chip == VOODOO_CVG) {
        /* The complete original CmdFifo initializes both rings. */
        o->peer_board.fifo_start = o->board.fifo_start;
        o->peer_board.fifo_size = o->board.fifo_size;
    }
    if (!e) {
        e=voodoo_idle(&o->board);
        if (!e) e=swaps_idle(o);
        if (e) {
            voodoo_exit(&o->board,"open_swap_timeout");
            if (o->peer_bound) { o->pair_retained=true; voodoo_exit(&o->peer_board,"open_swap_timeout"); }
        }
    }
    uint32_t origin = 0, peer_origin = 0;
    if (!e) {
        uint32_t init3 = rd(o, (uint32_t)VR_FBIINIT3 << 2);
        uint32_t peer3 = init3;
        if (o->board.sli_enabled && o->board.chip == VOODOO_SST1) {
            if (voodoo_sli_pci_owner(&o->board, true)) e = -EPIPE_;
            if (!e) peer3 = rd(o, (uint32_t)VR_FBIINIT3 << 2);
            if (voodoo_sli_pci_owner(&o->board, false)) e = -EPIPE_;
        } else if (o->board.sli_enabled) peer3 = o->peer_io.read(o->peer_io.ctx, (uint32_t)VR_FBIINIT3 << 2);
        origin = (init3 & VD_YORIGIN) >> VD_YORIGIN_SHIFT;
        peer_origin = (peer3 & VD_YORIGIN) >> VD_YORIGIN_SHIFT;
        if (e || init3 == UINT32_MAX || peer3 == UINT32_MAX) {
            voodoo_exit(&o->board, "open_origin_readback");
            if (o->peer_bound) { o->pair_retained = true; voodoo_exit(&o->peer_board, "open_origin_readback"); }
            e = -EPIPE_;
        }
    }
    /* A bring-up by this OPEN (sst1InitRegisters) detected the board again. */
    if (fresh && initialised(o) && o->board.fbi_mem_mb) keep_found(o);
    if (e) {
        /* Round 5 (point 1): grSstWinOpen's BAILOUT keeps hwInitP until the
         * program's grGlideShutdown; no session holds the board here, so it
         * is shut down now (a retry is a new program's OPEN). A fault has
         * given the monitor back. */
        (void)shut_down(o);
        o->stats.refused_opens++;
        return e;
    }
    struct voodoo_layout l;
    voodoo_layout_of(&o->board, &l);
    l.yorigin = origin;
    l.peer_yorigin = peer_origin;
    voodoo_verify_init(&o->verifier, &l);
    o->state = VOODOO_SESSION; o->session = session; o->ring_at = 0; o->fifo_free = 0; o->lost_reason = 0;
    o->trap_on = false; o->trap_base = 0;
    o->trap_retired = 0; o->trap_logged = o->retire_logged = false;
    o->stats.opens++;
    /* Round 2 point 9: a refused relay (the desktop keeps the monitor: mode
     * change, DOS full screen, another owner) opens the session windowed,
     * the xm_glide window-copy path; info.fullscreen tells the client. */
    if (a->flags & CM_VOODOO_OPEN_FULLSCREEN) (void)voodoo_owner_relay(o, session, true);
    if (info) voodoo_owner_info(o, info);
    return 0;
}

int voodoo_owner_relay(struct voodoo_owner *o, uint32_t session, bool fullscreen)
{
    int e = live(o, session);
    if (e) return e;
    if (fullscreen == o->fullscreen) return 0;
    if (!fullscreen) { give_monitor_back(o); return 0; }
    e = o->display.acquire(o->display.ctx);
    if (e) return e;
    o->display_held = true;
    e = voodoo_relay(&o->board, false);                       /* grSstControl(GR_CONTROL_ACTIVATE) */
    if (e) { give_monitor_back(o); return e; }
    /* Round 2 point 3: sst1InitVideoBuffers(switchPassThru) detects the
     * monitor once the board drives it (video.c:637-660); here at the
     * session's first switch to the board. */
    if (o->board.chip == VOODOO_CVG && o->board.monitor < 0) {
        if (o->board.cmdfifo && ring_idle(o)) return lost(o, "monitor_timeout");
        if (voodoo_monitor_detect(&o->board)) return lost(o, "monitor");
    }
    o->fullscreen = true;
    o->stats.relay_3d++;
    return 0;
}

int voodoo_owner_submit(struct voodoo_owner *o, uint32_t session, bool packets, const uint32_t *w, uint32_t n)
{
    int e = live(o, session);
    if (e) return e;
    e = packets ? voodoo_verify_packets(&o->verifier, w, n) : voodoo_verify_records(&o->verifier, w, n);
    /* A packet the kernel ring cannot hold is refused before any store (a
     * small command FIFO behind large buffers, e.g. 2 MiB at 800x600). */
    for (uint32_t at = 0; !e && packets && at < o->verifier.replay_words;) {
        uint32_t len = voodoo_packet_words(w + at, o->verifier.replay_words - at);
        if (!len || len * 4u > o->board.fifo_size - RING_END_ADJUST) e = -EINVAL_;
        at += len ? len : 1u;
    }
    if (e) { o->stats.refused++; o->verifier.stats.refused++; return e; }
    if (packets) e = ring_submit(o, w, o->verifier.replay_words);
    else if (o->board.cmdfifo) {
        /* Glide cvg's LFB/texture stores inside grLfbLock: the ring is
         * drained, then sst1InitLfbLock/Unlock (util.c:820-935) bracket the
         * direct stores; the records carry no register store (verifier). */
        e = ring_idle(o);
        if (!e) e = voodoo_lfb_lock(&o->board);
        if (!e) e = direct_submit(o, w, n);
        if (!e) e = voodoo_lfb_unlock(&o->board);
    } else e = direct_submit(o, w, n);
    if (e) return lost(o, "replay_timeout");
    voodoo_verify_commit(&o->verifier);
    o->stats.submits++;
    return 0;
}

int voodoo_owner_idle(struct voodoo_owner *o, uint32_t session)
{
    int e = live(o, session);
    if (e) return e;
    return engine_idle(o) ? lost(o, "idle_timeout") : 0;
}

/* fx-tdfxfin Part 11: one exact CPU operand on the LFB aperture. Both the
 * copied CM_VOODOO_LFB_ACCESS record (Glide's own GET/GET16/SET seam) and
 * the kernel's interception of instructions using the application's
 * returned grLfbLock pointer (driver.c voodoo_user_fault, vm/user_trap.c)
 * arrive here, one operand at a
 * time, in the processor's order. offset is relative to the 4 MiB LFB
 * aperture; bytes is 1, 2 or 4 at any byte offset. voodoo_io.lfb repeats the
 * operand with its own width at its own address, so the processor issues
 * the application's bus cycles and byte enables (an operand crossing a
 * dword boundary is split by the processor, Intel SDM Vol. 3A 9.1.1). The
 * hardware alone decides what a byte or partial store does to a pixel.
 *
 * Stores: an aligned 2- or 4-byte operand is admitted exactly as the
 * RECORDS of the same width; any other operand is admitted when every
 * aligned dword it touches would be (a byte-enable subset of a pixel pair
 * or wide pixel cannot reach outside the pixels of its dword). Then the
 * RECORDS replay bracket: ring idle and the original sst1InitLfbLock/Unlock
 * on Voodoo2, PCI FIFO room on Voodoo Graphics.
 * Loads: the engine is fenced, the hardware read selector, origin and
 * swizzle stay as the client left them, and the die owning each physical
 * scanline answers (an operand crossing into a row of the other SLI die is
 * repeated on each die for its part). */
static int lfb_store(struct voodoo_owner *o, uint32_t offset, uint32_t bytes, uint32_t value)
{
    uint32_t words[4], n = 0;
    if ((bytes == 2u || bytes == 4u) && !(offset & (bytes - 1u))) {
        words[n++] = (VD_LFB_ADDR + offset) | (bytes == 2u ? VOODOO_REC_16BIT : 0u);
        words[n++] = value;
    } else {
        for (uint32_t d = offset & ~3u; d < offset + bytes; d += 4u) {
            words[n++] = VD_LFB_ADDR + d;
            words[n++] = 0;
        }
    }
    int e = voodoo_verify_records(&o->verifier, words, n);
    if (e) { o->stats.refused++; o->verifier.stats.refused++; return e; }
    if (!o->io.lfb) return -EOPNOTSUPP_;
    if (o->board.cmdfifo) {
        e = ring_idle(o);
        if (!e) e = voodoo_lfb_lock(&o->board);
    }
    /* Part 13 (review r1 finding 12): one PCI FIFO entry per doubleword
     * the store covers (a dword-crossing store is two data phases). */
    for (uint32_t k = 0; !e && k < n; k += 2u) e = room(o);
    if (!e) (void)o->io.lfb(o->io.ctx, VD_LFB_ADDR + offset, bytes, 1u, value);
    if (!e && o->board.cmdfifo) e = voodoo_lfb_unlock(&o->board);
    if (e) return lost(o, "replay_timeout");
    voodoo_verify_commit(&o->verifier);
    o->stats.lfb_stores++;
    return 0;
}
/* The read layout: 16-bit pixel pairs, 2048-byte rows, whatever the write
 * format. 0 with the physical row of byte `at`, or -EINVAL_. */
static int lfb_row(const struct voodoo_owner *o, uint32_t at, uint32_t *physical_y)
{
    const struct voodoo_layout *l = &o->verifier.l;
    uint32_t mode = o->verifier.cur[0][VR_LFBMODE], buffer = (mode >> VD_LFB_READBUF_SHIFT) & 3u;
    uint32_t x = (at >> 1) & 1023u, y = at >> 11;
    uint32_t py = mode & VD_LFB_YORIGIN ? (l->yorigin-y) & 1023u : y;
    if (buffer > CM_VOODOO_READ_AUX || (buffer == CM_VOODOO_READ_AUX && !l->naux) || at >= 0x200000u ||
        py >= l->height || x >= l->width) return -EINVAL_;
    *physical_y = py;
    return 0;
}
static int lfb_load_part(struct voodoo_owner *o, uint32_t offset, uint32_t bytes, uint32_t physical_y, uint32_t *value)
{
    const struct voodoo_layout *l = &o->verifier.l;
    uint32_t mode = o->verifier.cur[0][VR_LFBMODE];
    bool slave = o->board.sli_enabled && (physical_y & 1u);
    const struct voodoo_io *io = slave && o->board.chip == VOODOO_CVG ? &o->peer_io : &o->io;
    if (!io->lfb) return -EOPNOTSUPP_;
    /* SST-1 has a shared BAR and an original PCI-owner switch. CVG has
     * independent resources; address the die owning the physical scanline.
     * Translate a slave's address when its protected origin differs; the
     * hardware's read mode and both protected origins stay unchanged. */
    if (slave && o->board.chip == VOODOO_SST1 && voodoo_sli_pci_owner(&o->board, true))
        return lost(o, "lfb_access_owner");
    if (slave && (mode & VD_LFB_YORIGIN)) {
        uint32_t peer_y = (l->peer_yorigin-physical_y) & 1023u;
        offset = peer_y*VD_LFB_STRIDE + (offset & (VD_LFB_STRIDE-1u));
    }
    uint32_t v = io->lfb(io->ctx, VD_LFB_ADDR + offset, bytes, 0u, 0u);
    if (slave && o->board.chip == VOODOO_SST1 && voodoo_sli_pci_owner(&o->board, false))
        return lost(o, "lfb_access_restore");
    *value = bytes >= 4u ? v : v & ((1u << (8u * bytes)) - 1u);
    return 0;
}
static int lfb_load(struct voodoo_owner *o, uint32_t offset, uint32_t bytes, uint32_t *value)
{
    uint32_t first, last;
    if (lfb_row(o, offset, &first) || lfb_row(o, offset + bytes - 1u, &last)) return -EINVAL_;
    if (!o->io.lfb || (o->board.chip == VOODOO_CVG && o->board.sli_enabled && !o->peer_io.lfb)) return -EOPNOTSUPP_;
    if (engine_idle(o)) return lost(o, "lfb_access_idle");
    bool split = o->board.sli_enabled && ((first ^ last) & 1u);
    if (!split) {
        int e = lfb_load_part(o, offset, bytes, first, value);
        if (!e) o->stats.lfb_loads++;
        return e;
    }
    /* Only an operand crossing a 2048-byte row boundary reaches two dies.
     * Each die serves its own bytes; a three-byte remainder is the
     * processor's halfword plus byte (no single access has that width). */
    uint32_t result = 0, done = 0;
    while (done < bytes) {
        uint32_t at = offset + done, row_end = (at | (VD_LFB_STRIDE - 1u)) + 1u;
        uint32_t n = row_end - at < bytes - done ? row_end - at : bytes - done, py, v;
        if (n == 3u) n = (at & 1u) ? 1u : 2u;
        if (lfb_row(o, at, &py)) return -EINVAL_;
        int e = lfb_load_part(o, at, n, py, &v);
        if (e) return e;
        result |= v << (8u * done);
        done += n;
    }
    *value = result;
    o->stats.lfb_loads++;
    return 0;
}
int voodoo_owner_lfb_operand(struct voodoo_owner *o, uint32_t session, uint32_t offset, uint32_t bytes, bool store,
                             uint32_t *value)
{
    int e = live(o, session);
    if (e) return e;
    if (!value || (bytes != 1u && bytes != 2u && bytes != 4u) || offset >= 0x400000u || offset > 0x400000u - bytes)
        return -EINVAL_;
    return store ? lfb_store(o, offset, bytes, *value) : lfb_load(o, offset, bytes, value);
}
int voodoo_owner_trap_operand(struct voodoo_owner *o, uint32_t session, uint32_t offset, uint32_t bytes, bool store,
                              uint32_t *value)
{
    int e = voodoo_owner_lfb_operand(o, session, offset, bytes, store, value);
    if (e != -EINVAL_ && e != -EOPNOTSUPP_ && e != -EPIPE_) return e;
    if (!store && value) *value = 0;
    o->stats.lfb_retired++;
    if (!o->trap_retired) o->trap_retired = e;
    return 0;
}
bool voodoo_owner_trap_window(const struct voodoo_owner *o, uint32_t session, uint32_t address, uint32_t *base)
{
    /* A lost session keeps its range until CLOSE: its operands retire. */
    if (!o || (o->state != VOODOO_SESSION && o->state != VOODOO_LOST) || o->session != session || !session ||
        !o->trap_on || address - o->trap_base >= CM_VOODOO_LFB_TRAP_BYTES) return false;
    *base = o->trap_base;
    return true;
}
static int lfb_access(struct voodoo_owner *o, uint32_t session, struct cm_voodoo_lfb_access *a)
{
    if (a->operation > CM_VOODOO_LFB_STORE) return -EINVAL_;
    uint32_t value = a->value;
    int e = voodoo_owner_lfb_operand(o, session, a->offset, a->bytes, a->operation == CM_VOODOO_LFB_STORE, &value);
    if (!e && a->operation == CM_VOODOO_LFB_LOAD) a->value = value;
    return e;
}

/* The window copy of xm_glide.c FXgetImage (grLfbReadRegion of the front
 * buffer, 16-bit pixels): lfbMode 565 + read front, after an idle, rows of
 * the visible screen only; the client's lfbMode is restored. */
int voodoo_owner_read(struct voodoo_owner *o, uint32_t session, const struct cm_voodoo_read *r, uint16_t *out,
                      uint32_t out_pixels)
{
    return voodoo_owner_read_buffer(o, session, r, CM_VOODOO_READ_FRONT, out, out_pixels);
}
/* fx-voodoo12 round 2 (Glide client glue, CM_VOODOO_READ_BUFFER): the same
 * read of the front, back or aux buffer (lfbMode read select, cvgdefs.h
 * SST_LFB_READ*BUFFER), as Glide's grLfbLock(GR_LFB_READ_ONLY) and
 * grLfbReadRegion read it; one 32-bit read per pixel pair. */
int voodoo_owner_read_buffer(struct voodoo_owner *o, uint32_t session, const struct cm_voodoo_read *r, uint32_t buffer,
                             uint16_t *out, uint32_t out_pixels)
{
    int e = live(o, session);
    if (e) return e;
    const struct voodoo_layout *l = &o->verifier.l;
    if (!r || !out || !r->width || !r->height || r->x >= l->width || r->y >= l->height || r->width > l->width - r->x ||
        r->height > l->height - r->y || (uint64_t)r->width * r->height > out_pixels) return -EINVAL_;
    if (buffer > CM_VOODOO_READ_AUX || (buffer == CM_VOODOO_READ_AUX && !l->naux)) return -EINVAL_;
    uint32_t saved = o->verifier.cur[0][VR_LFBMODE];
    if (kernel_store(o, VR_LFBMODE, VD_LFB_565 | (buffer << VD_LFB_READBUF_SHIFT)) || engine_idle(o))
        return lost(o, "read_timeout");
    /* Original cvg/glfb.c grLfbReadRegion's third-color erratum: adjacent
     * 32-pixel tiles read as 1010 instead of 0101. SST-1 g2/gsst.c records
     * the same issue. The private CPU-copy boundary returns logical pixels
     * for region and raw locks alike. Preserve the original CVG selector
     * bracket when an independent auxiliary slot is present. */
    if (swaps_idle(o)) return lost(o, "read_buffer_state");
    uint32_t shown=o->front_buffer;
    bool third = l->ncol == 3u && buffer < CM_VOODOO_READ_AUX &&
        (buffer == CM_VOODOO_READ_FRONT ? shown : (shown + 1u) % 3u) == 2u;
    uint32_t auxiliary = o->board.naux;
    bool selector = third && o->board.chip == VOODOO_CVG && auxiliary;
    if (selector && voodoo_alloc_buffers(&o->board, 3, 0)) return lost(o, "read_buffer_select");
    for (uint32_t y = 0; y < r->height; y++) {
        if (o->board.sli_enabled && o->board.chip == VOODOO_SST1 &&
            voodoo_sli_pci_owner(&o->board, ((r->y + y) & 1u) != 0)) return lost(o, "read_owner");
        uint32_t word = 0;
        for (uint32_t x = 0; x < r->width; x++) {
            uint32_t at = VD_LFB_ADDR + (r->y + y) * VD_LFB_STRIDE + (r->x + x) * 2u;
            if (third) at ^= 64u;
            if (!x || !(at & 2u)) {
                if (o->board.sli_enabled && o->board.chip == VOODOO_CVG && ((r->y + y) & 1u))
                    word = o->peer_io.read(o->peer_io.ctx, at & ~3u);
                else word = rd(o, at & ~3u);
            }
            out[y * r->width + x] = (uint16_t)((at & 2u) ? word >> 16 : word);
        }
    }
    if (o->board.sli_enabled && o->board.chip == VOODOO_SST1 && voodoo_sli_pci_owner(&o->board, false))
        return lost(o, "read_owner");
    if (selector && voodoo_alloc_buffers(&o->board, 3, auxiliary)) return lost(o, "read_buffer_restore");
    if (kernel_store(o, VR_LFBMODE, saved)) return lost(o, "read_timeout");
    return 0;
}

int voodoo_owner_close(struct voodoo_owner *o, uint32_t session)
{
    if (!o || (o->state != VOODOO_SESSION && o->state != VOODOO_LOST) || o->session != session) return -EINVAL_;
    /* Round 5 (point 1): the relay back to the VGA, then grSstWinClose's
     * shutdown (shut_down): the board is in pass-through until the next
     * program's OPEN. */
    give_monitor_back(o);
    (void)shut_down(o);
    if (o->ini) { o->detected = false; o->detect_error = 0; }
    voodoo_ini_destroy(o->ini); o->ini = NULL; o->board.ini = NULL;
    voodoo_ini_destroy(o->peer_ini); o->peer_ini = NULL; o->peer_board.ini = NULL;
    if (o->video) o->video_memory.free(o->video_memory.ctx, o->video);
    o->video = NULL; o->board.video = NULL; o->peer_board.video = NULL;
    o->state = VOODOO_IDLE; o->session = 0; o->ring_at = 0; o->fifo_free = 0;
    o->trap_on = false; o->trap_base = 0;
    o->trap_retired = 0; o->trap_logged = o->retire_logged = false;
    o->stats.closes++;
    return 0;
}

int voodoo_owner_power_down(struct voodoo_owner *o)
{
    if (!o || o->state == VOODOO_ABSENT) return 0;
    /* A repeated terminal callback cannot turn an unproved paired writer
     * into permission for the binding to retire its claims and mappings. */
    if (o->off) return o->pair_retained ? -EPIPE_ : o->board.fault;
    if (o->state == VOODOO_SESSION) voodoo_owner_revoke(o, "shutdown", true);
    else give_monitor_back(o);
    int e = shut_down(o);
    o->ring_at = 0; o->fifo_free = 0;
    o->off = true;
    return e;
}

int voodoo_owner_control(struct voodoo_owner *o, uint32_t session, unsigned command, void *data, uint32_t bytes)
{
    if (!o) return -EINVAL_;
    switch (command) {
    case CM_VOODOO_PAIR_READY: {
        int e = live(o, session);
        if (e) return e;
        if (!data || bytes != sizeof(struct cm_voodoo_info) || !o->paired || !o->board.sli_enabled)
            return -EINVAL_;
        e = voodoo_owner_idle(o, session);
        if (!e) voodoo_owner_info(o, data);
        return e;
    }
    case CM_VOODOO_IDENTITY:
        if (!data || bytes != sizeof(struct cm_voodoo_info)) return -EINVAL_;
        if (o->off || o->state == VOODOO_ABSENT) return -ENODEV_;
        *(struct cm_voodoo_info *)data = (struct cm_voodoo_info){.device = o->device, .revision = o->revision};
        return 0;
    case CM_VOODOO_QUERY: {
        if (!data || bytes != sizeof(struct cm_voodoo_info)) return -EINVAL_;
        /* Round 3: grGlideInit's detection on the first QUERY of an idle
         * board; during another program's session the OPEN's own
         * detection answers. */
        int e = o->detected || o->state != VOODOO_IDLE ? 0 : voodoo_owner_detect(o);
        if (e) return e;
        voodoo_owner_info(o, data);
        return 0;
    }
    case CM_VOODOO_OPEN: {
        if (!data || bytes != sizeof(struct cm_voodoo_info) || sizeof(struct cm_voodoo_open) > bytes) return -EINVAL_;
        struct cm_voodoo_open a = *(const struct cm_voodoo_open *)data;
        return voodoo_owner_open(o, session, &a, data);
    }
    case CM_VOODOO_ALLOC_BUFFERS: {
        int e = live(o, session);
        if (e) return e;
        if (!data || bytes != sizeof(struct cm_voodoo_buffers)) return -EINVAL_;
        const struct cm_voodoo_buffers *a = data;
        /* Validate completely before draining or programming hardware. */
        if (o->board.chip != VOODOO_CVG || a->ncol < 2u || a->ncol > 3u || a->naux > 1u ||
            a->ncol + a->naux > o->board.buffer_capacity) return -EINVAL_;
        if (engine_idle(o)) return lost(o, "buffers_timeout");
        if (voodoo_alloc_buffers(&o->board, a->ncol, a->naux)) return lost(o, "buffers");
        /* Preserve the client's complete register shadow. Retire only the
         * old logical attachment selection, never reset geometry state. */
        uint32_t origin = o->verifier.l.yorigin, peer_origin = o->verifier.l.peer_yorigin;
        voodoo_layout_of(&o->board, &o->verifier.l);
        o->verifier.l.yorigin = origin;
        o->verifier.l.peer_yorigin = peer_origin;
        return 0;
    }
    case CM_VOODOO_RECORDS:
    case CM_VOODOO_PACKETS: {
        const struct cm_voodoo_submit *s = data;
        if (!data || bytes < 12u || s->flags || !s->words || s->words > VOODOO_MAX_WORDS ||
            bytes != 8u + s->words * 4u) return -EINVAL_;
        return voodoo_owner_submit(o, session, command == CM_VOODOO_PACKETS, s->data, s->words);
    }
    case CM_VOODOO_LFB_ACCESS:
        if (!data || bytes != sizeof(struct cm_voodoo_lfb_access)) return -EINVAL_;
        return lfb_access(o, session, data);
    case CM_VOODOO_LFB_TRAP: {
        const struct cm_voodoo_lfb_trap *t = data;
        if (!data || bytes != sizeof(*t) || t->enable > 1u) return -EINVAL_;
        int e = live(o, session);
        if (e) return e;
        if (!t->enable) { o->trap_on = false; o->trap_base = 0; return 0; }
        /* The platform binding checks that the range is the caller's user
         * space; here only its shape. */
        if (t->bytes != CM_VOODOO_LFB_TRAP_BYTES || (t->address & 0xfffu) || !t->address ||
            t->address > 0xffffffffu - CM_VOODOO_LFB_TRAP_BYTES) return -EINVAL_;
        o->trap_base = t->address; o->trap_on = true;
        return 0;
    }
    case CM_VOODOO_RELAY:
        if (!data || bytes != sizeof(struct cm_voodoo_relay)) return -EINVAL_;
        return voodoo_owner_relay(o, session, ((const struct cm_voodoo_relay *)data)->fullscreen != 0);
    case CM_VOODOO_READ: {
        const struct cm_voodoo_read *r = data;
        if (!data || bytes < sizeof(*r)) return -EINVAL_;
        struct cm_voodoo_read q = *r;
        return voodoo_owner_read(o, session, &q, (uint16_t *)((unsigned char *)data + sizeof(*r)),
                                 (bytes - (uint32_t)sizeof(*r)) / 2u);
    }
    case CM_VOODOO_READ_BUFFER: {       /* fx-voodoo12 round 2 */
        const struct cm_voodoo_read_buffer *r = data;
        if (!data || bytes < sizeof(*r)) return -EINVAL_;
        struct cm_voodoo_read q = {r->x, r->y, r->width, r->height};
        return voodoo_owner_read_buffer(o, session, &q, r->buffer, (uint16_t *)((unsigned char *)data + sizeof(*r)),
                                        (bytes - (uint32_t)sizeof(*r)) / 2u);
    }
    case CM_VOODOO_GAMMA_VALUE: {
        struct cm_voodoo_gamma_value *g = data;
        int e = live(o, session);
        if (e) return e;
        if (!data || bytes < sizeof(*g) || bytes - sizeof(*g) > CM_VOODOO_INI_MAX_TEXT ||
            g->kind > CM_VOODOO_GAMMA_RGB) return -EINVAL_;
        const char *settings[4] = {0};
        uint32_t offset = 0, available = bytes - (uint32_t)sizeof(*g);
        for (unsigned i = 0; i < 4; i++) {
            uint32_t count = g->setting_bytes[i];
            if (count > available - offset) return -EINVAL_;
            if (count) {
                settings[i] = g->settings + offset;
                if (settings[i][count-1]) return -EINVAL_;
                for (uint32_t j = 0; j + 1u < count; j++) if (!settings[i][j]) return -EINVAL_;
            }
            offset += count;
        }
        if (offset != available) return -EINVAL_;
        double values[3];
        for (unsigned i = 0; i < 3; i++) {
            uint32_t high = g->value_bits[i][1], low = g->value_bits[i][0];
            if ((g->kind == CM_VOODOO_GAMMA_RGB || !i) &&
                ((high & 0x7ff00000u) == 0x7ff00000u ||
                 ((high & 0x80000000u) && ((high & 0x7fffffffu) || low)))) return -EINVAL_;
            __builtin_memcpy(values + i, g->value_bits[i], sizeof(double));
        }
        if (o->board.cmdfifo && ring_idle(o)) return lost(o, "gamma_timeout");
        if (voodoo_gamma_value(&o->board, g->kind == CM_VOODOO_GAMMA_RGB, values, settings))
            return lost(o, "gamma_value");
        for (unsigned i = 0; i < 32; i++) {
            g->table.red[i] = o->board.gamma[0][i];
            g->table.green[i] = o->board.gamma[1][i];
            g->table.blue[i] = o->board.gamma[2][i];
        }
        return 0;
    }
    case CM_VOODOO_GAMMA: {
        const struct cm_voodoo_gamma *g = data;
        int e = live(o, session);
        if (e) return e;
        if (!data || bytes != sizeof(*g)) return -EINVAL_;
        if (o->board.cmdfifo && ring_idle(o)) return lost(o, "gamma_timeout");
        return voodoo_gamma(&o->board, g->red, g->green, g->blue) ? lost(o, "gamma") : 0;
    }
    case CM_VOODOO_IDLE: return voodoo_owner_idle(o, session);
    case CM_VOODOO_LFB_CHECK: {        /* fx-tdfxfin Part 13: no record */
        int e = live(o, session);
        if (e) return e;
        e = o->trap_retired;
        o->trap_retired = 0;
        return e;
    }
    case CM_VOODOO_CLOSE: return voodoo_owner_close(o, session);
    default: return -EINVAL_;
    }
}

int voodoo_owner_control_ini(struct voodoo_owner *o, uint32_t session, unsigned command, void *data, uint32_t bytes,
                             const struct cg_ini_memory *memory)
{
    if (!o || !session || !data || bytes < sizeof(struct cm_voodoo_ini) ||
        (command != CM_VOODOO_QUERY_INI && command != CM_VOODOO_OPEN_INI)) return -EINVAL_;
    struct cm_voodoo_ini *request = data;
    if (!request->text_bytes || request->text_bytes > CM_VOODOO_INI_MAX_TEXT ||
        bytes - sizeof(*request) != request->text_bytes) return -EINVAL_;
    if (o->off || o->state == VOODOO_ABSENT) return -ENODEV_;
    if (o->state != VOODOO_IDLE || o->ini) return -EBUSY_;
    if (command == CM_VOODOO_OPEN_INI && (request->open.flags & ~CM_VOODOO_OPEN_FULLSCREEN)) return -EINVAL_;
    struct cg_ini *candidate = NULL;
    int e = voodoo_ini_parse(memory, o->device == 1, request->text, request->text_bytes, &candidate);
    if (e) return e;
    struct cg_ini *peer_candidate = NULL;
    if (o->peer_bound) e = voodoo_ini_parse(memory, o->device == 1, request->text, request->text_bytes, &peer_candidate);
    if (e) { voodoo_ini_destroy(candidate); return e; }
    o->peer_ini = peer_candidate;
    /* No global pending configuration: detection consumes its own copy;
     * only an established session retains one, under the board mutex. */
    o->ini = candidate; o->detected = false; o->detect_error = 0;
    if (command == CM_VOODOO_QUERY_INI) {
        e = voodoo_owner_detect(o);
        if (!e) voodoo_owner_info(o, &request->info);
    } else e = voodoo_owner_open(o, session, &request->open, &request->info);
    if (e || command == CM_VOODOO_QUERY_INI) {
        voodoo_ini_destroy(o->ini); o->ini = NULL; o->board.ini = NULL;
        voodoo_ini_destroy(o->peer_ini); o->peer_ini = NULL; o->peer_board.ini = NULL;
        /* Default QUERY must not reuse memory/detection from a custom DAC. */
        o->detected = false; o->detect_error = 0;
    }
    return e;
}

static int control_video(struct voodoo_owner *o, uint32_t session, void *data, uint32_t bytes,
                          const struct cg_ini_memory *memory, bool query)
{
    if (!o || !session || !data || !memory || !memory->alloc || !memory->free ||
        bytes < sizeof(struct cm_voodoo_video)) return -EINVAL_;
    struct cm_voodoo_video *request = data;
    uint32_t rest = bytes - sizeof(*request), settings = 0;
    if (rest > CM_VOODOO_INI_MAX_TEXT ||
        request->ncol < 2u || request->ncol > 3u || request->naux > 1u ||
        (request->flags & ~CM_VOODOO_OPEN_FULLSCREEN) || request->timing_present > 1u ||
        (o->device == 1 && request->ncol + request->naux > 3u)) return -EINVAL_;
    for (unsigned i = 0; i < CM_VOODOO_VIDEO_SETTINGS; i++) {
        uint32_t n = request->setting_bytes[i];
        if (n > rest || (n && request->data[settings+n-1])) return -EINVAL_;
        for (uint32_t j = 0; j + 1u < n; j++) if (!request->data[settings+j]) return -EINVAL_;
        rest -= n; settings += n;
    }
    if (rest != request->text_bytes) return -EINVAL_;
    if (request->timing_present) {
        const struct cm_voodoo_timing *t = &request->timing;
        /* Bound every later integer conversion before any board access.
         * Final mapper/storage checks still follow original overrides. */
        if (!t->width || t->width > 1024u || !t->height || t->height > 1024u ||
            !t->mem_offset || t->mem_offset > 1024u || t->ok16 > 1u || t->ok24 > 1u ||
            t->hsync_on > UINT16_MAX || t->hsync_off > UINT16_MAX ||
            t->vsync_on > UINT16_MAX || t->vsync_off > UINT16_MAX ||
            t->hback > UINT16_MAX || t->vback > UINT16_MAX || t->refresh > UINT16_MAX ||
            t->misc > UINT16_MAX || t->vfifo > UINT16_MAX ||
            t->memfifo[0] > UINT16_MAX || t->memfifo[1] > UINT16_MAX || t->memfifo[2] > UINT16_MAX ||
            t->tiles_x > 32u || t->tiles_x_over2 > 16u ||
            (!t->clock16_bits && t->ok16) || t->clock16_bits >= 0x4a800000u ||
            (!t->clock24_bits && t->ok24) || t->clock24_bits >= 0x4a800000u) return -EINVAL_;
    }
    if (o->off || o->state == VOODOO_ABSENT) return -ENODEV_;
    if (query && o->state == VOODOO_SESSION) { voodoo_owner_info(o, &request->info); return 0; }
    if (o->state != VOODOO_IDLE || o->ini || o->video) return -EBUSY_;
    struct cg_ini *candidate = NULL;
    int e = request->text_bytes ? voodoo_ini_parse(memory, o->device == 1, request->data + settings,
                                                 request->text_bytes, &candidate) : 0;
    if (e) return e;
    struct cg_ini *peer_candidate = NULL;
    if (o->peer_bound && request->text_bytes)
        e = voodoo_ini_parse(memory, o->device == 1, request->data + settings, request->text_bytes, &peer_candidate);
    if (e) { voodoo_ini_destroy(candidate); return e; }
    struct cm_voodoo_video *owned = memory->alloc(memory->ctx, bytes);
    if (!owned) { voodoo_ini_destroy(candidate); voodoo_ini_destroy(peer_candidate); return -12; }
    o->peer_ini = peer_candidate;
    for (uint32_t i = 0; i < bytes; i++) ((unsigned char *)owned)[i] = ((const unsigned char *)request)[i];
    o->ini = candidate; o->video = owned; o->video_memory = *memory;
    const struct cm_voodoo_open open = {0, 0, 0, owned->ncol, owned->naux, owned->flags};
    if (query) {
        o->detected = false; o->detect_error = 0;
        e = voodoo_owner_detect(o);
        if (!e) voodoo_owner_info(o, &request->info);
    } else e = voodoo_owner_open(o, session, &open, &request->info);
    if (!e) for (unsigned i = 0; i < 32; i++) {
        request->table.red[i] = o->board.gamma[0][i];
        request->table.green[i] = o->board.gamma[1][i];
        request->table.blue[i] = o->board.gamma[2][i];
    }
    if (e || query) {
        voodoo_ini_destroy(o->ini); o->ini = NULL; o->board.ini = NULL;
        voodoo_ini_destroy(o->peer_ini); o->peer_ini = NULL; o->peer_board.ini = NULL;
        memory->free(memory->ctx, o->video); o->video = NULL; o->board.video = NULL; o->peer_board.video = NULL;
        o->detected = false; o->detect_error = 0;
    }
    return e;
}
int voodoo_owner_control_video(struct voodoo_owner *o, uint32_t session, void *data, uint32_t bytes,
                               const struct cg_ini_memory *memory)
{
    return control_video(o, session, data, bytes, memory, false);
}
int voodoo_owner_query_video(struct voodoo_owner *o, uint32_t session, void *data, uint32_t bytes,
                             const struct cg_ini_memory *memory)
{
    return control_video(o, session, data, bytes, memory, true);
}
int voodoo_owner_pair_video(struct voodoo_owner *o, uint32_t session, void *data, uint32_t bytes)
{
    if (!o) return -EINVAL_;
    int e = live(o, session);
    if (e) return e;
    const struct cm_voodoo_video *saved = o->video;
    struct cm_voodoo_video *request = data;
    if (!request || bytes < sizeof(*request) || !saved || !o->paired || !o->board.sli_enabled) return -EINVAL_;
    uint32_t payload = saved->text_bytes;
    for (unsigned i = 0; i < CM_VOODOO_VIDEO_SETTINGS; i++) payload += saved->setting_bytes[i];
    if (bytes - sizeof(*request) != payload) return -EINVAL_;
    /* OPEN_VIDEO executes both complete original video entries and SLI
     * setup atomically. The second original client entry consumes its
     * recorded result only for that same immutable input and live owner.
     * A different timing/settings request cannot reuse this transaction. */
    const unsigned char *a = (const unsigned char *)&saved->resolution;
    const unsigned char *b = (const unsigned char *)&request->resolution;
    size_t input = sizeof(*request) - offsetof(struct cm_voodoo_video, resolution) + payload;
    for (size_t i = 0; i < input; i++) if (a[i] != b[i]) return -EINVAL_;
    e = voodoo_owner_idle(o, session);
    if (!e) {
        voodoo_owner_info(o, &request->info);
        for (unsigned i = 0; i < 32; i++) {
            request->table.red[i] = o->peer_board.gamma[0][i];
            request->table.green[i] = o->peer_board.gamma[1][i];
            request->table.blue[i] = o->peer_board.gamma[2][i];
        }
    }
    return e;
}
