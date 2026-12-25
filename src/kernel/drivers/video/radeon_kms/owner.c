/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1, 4: the radeon2d handover of the R300/R4xx KMS 3D owner
 * (owner.h; design sections 6 and 12.6). Pure glue over the host callbacks:
 * it builds with the kernel CFLAGS and in the host test alike, includes no
 * kernel header (only the freestanding linuxdrm.h seam) and never touches
 * the device except through radeon2d's lent accessors. The 2D context list
 * is the one radeon2d programs (radeon2d/engine.c, from Linux v6.12
 * radeonfb radeon_accel.c radeonfb_engine_init), saved and restored around
 * the module's load and each 3D session as the R100/R200 Mesa platform does
 * around each CP use (radeon2d/mesa_platform.c saved_2d).
 *
 * Round 4: the port is bound from load to unload (the module's interrupt
 * handler, timers, work items and TTM objects outlive a session); the CP
 * microcode comes through the kernel's firmware service (the layer's
 * request_firmware, gpu-platform-complete.md 12.6), which prepare uses to
 * prove the family's file is there before anything is touched.
 *
 * Round 5 (Codex review build/codex/review-r300-1.md; design section 13):
 * - the CP runs only inside a 3D session, as radeon2d's R100/R200 transport
 *   runs it only for a submission (radeon2d/mesa/transport.c): radeon2d's
 *   idle proof refuses a nonzero CP_CSQ_CNTL (radeon2d/engine.c
 *   idle_proof). Between sessions the CP is stopped with the upstream
 *   r100_cp_disable and restarted with the upstream r100_cp_init
 *   (radeon_kms_cp_park/_unpark: r300 suspend/resume's pair);
 * - every step that touches the engine runs inside radeon2d's presenter
 *   section (host->enter/leave), as each R100/R200 DRM operation does;
 * - LOST disables the module's interrupt action and a handler still running
 *   reads no pending interrupt, so upstream r100_irq_process's loop ends;
 * - the LOST teardown stops the CP (through the lent mapping, proved by
 *   reading CP_CSQ_CNTL back) or turns bus mastering off (proved by reading
 *   the command register back) before the module frees its DMA memory, and
 *   retains everything when neither can be proved;
 * - no 3D heap, no 3D owner. Round 7: radeon.agpmode as Linux (D15
 *   replaced once fx-gpuplat's N8 re-bind landed). */
#include "owner.h"
#include "linuxdrm.h"

/* radeon2d/registers.h offsets */
static const unsigned int saved_2d[] = {
    0x16e0 /* DEFAULT_PITCH_OFFSET */, 0x142c /* DST_PITCH_OFFSET */, 0x1428 /* SRC_PITCH_OFFSET */,
    0x16e8 /* DEFAULT_SC_BOTTOM_RIGHT */, 0x16ec /* (DEFAULT_)SC_TOP_LEFT */, 0x16f0 /* SC_BOTTOM_RIGHT */,
    0x146c /* DP_GUI_MASTER_CNTL */, 0x147c /* DP_BRUSH_FRGD_CLR */, 0x1478 /* DP_BRUSH_BKGD_CLR */,
    0x16cc /* DP_WRITE_MSK */, 0x16c0 /* DP_CNTL */, 0x3428 /* RB2D_DSTCACHE_MODE */, 0x1c3c /* RB3D_CNTL */,
    0x172c /* RBBM_GUICNTL */, 0x0b00 /* SURFACE_CNTL */,
};
#define SAVED (sizeof(saved_2d) / sizeof(saved_2d[0]))
#define MC_FB_LOCATION 0x0148u
#define CONFIG_MEMSIZE 0x00f8u   /* radeon_reg.h RADEON_CONFIG_MEMSIZE */
#define CONFIG_APER_SIZE 0x0108u /* radeon_reg.h RADEON_CONFIG_APER_SIZE */
#define GEN_INT_STATUS 0x0044u /* radeon_reg.h RADEON_GEN_INT_STATUS */
#define CP_CSQ_CNTL 0x0740u    /* radeon_reg.h RADEON_CP_CSQ_CNTL */
#define PCI_COMMAND_MASTER 4u
#define FIRMWARE_BYTES 2048u /* the ME RAM: 256 x 8 bytes (r100_cp_load_microcode) */

static struct {
    enum radeon_kms_owner_state state;
    struct radeon_kms_owner_host host;
    struct radeon_kms_params params;
    unsigned int family, flags;
    unsigned int saved[SAVED];
    unsigned int saved_mc;
    unsigned int firmware_scratch[8];
    int bound;
    int depth;        /* nested enter of one 3D session (the CS section inside radeon2d's) */
    int section;      /* radeon2d's presenter section is held */
    int teardown;     /* LOST teardown through a mapping radeon2d still vouches for */
    /* Round 7 (D19 replaced): retained: the CP runs (2D context saved);
     * parked: the claim is kept between requests (presenter left);
     * last_us: the last request's end, for the poll's hold. */
    int retained, parked;
    unsigned long long last_us;
    unsigned long long releases, resumes, parks;
    const char *reason;
} o;

static void lose(const char *reason)
{
    if (o.state == RADEON_KMS_LOST) return;
    o.state = RADEON_KMS_LOST;
    o.reason = reason;
    /* The module's interrupt action off (finding 2); idempotent. */
    if (o.bound) radeon_kms_lost();
    if (o.host.quarantine) o.host.quarantine(o.host.ctx, reason);
}

/* The lent mapping may be used while the module is loaded (its interrupt
 * handler and lockup timers read registers between sessions) and only while
 * radeon2d still vouches for it. */
static int usable(void)
{
    return (o.state == RADEON_KMS_LOADED || o.state == RADEON_KMS_ACTIVE || o.bound) && o.host.valid(o.host.ctx);
}

/* After LOST the device is reached only by the teardown, and only through a
 * mapping radeon2d still vouches for. */
static int reachable(void)
{
    if (o.state == RADEON_KMS_LOST) return o.teardown && o.host.valid(o.host.ctx);
    return usable();
}

/* ---- the platform the port is bound to from load to unload ---------------- */
static unsigned int p_read(void *ctx, unsigned int reg)
{
    (void)ctx;
    if (!reachable()) {
        lose("lent_mapping_invalid");
        /* Finding 2: upstream r100_irq_process loops while
         * RADEON_GEN_INT_STATUS has a bit it handles (r100.c 792-824); a
         * lost device reports none, so a handler that is running ends. */
        return reg == GEN_INT_STATUS ? 0u : 0xffffffffu;
    }
    return o.host.read(o.host.ctx, reg);
}

static void p_write(void *ctx, unsigned int reg, unsigned int value)
{
    (void)ctx;
    if (!reachable()) { lose("lent_mapping_invalid"); return; }
    o.host.write(o.host.ctx, reg, value);
}

static unsigned char p_read8(void *ctx, unsigned int reg)
{
    (void)ctx;
    if (!reachable() || !o.host.read8) { lose("lent_mapping_invalid"); return 0xff; }
    return o.host.read8(o.host.ctx, reg);
}

static void p_write8(void *ctx, unsigned int reg, unsigned char value)
{
    (void)ctx;
    if (!reachable() || !o.host.write8 || o.host.write8(o.host.ctx, reg, value))
        lose("lent_mapping_invalid");
}

/* radeon2d's presenter section around every step that touches the engine
 * (optional hooks: the host tests drive the owner without them). Round 7:
 * a parked claim is resumed instead of entered (fbdev_render3d_resume); a
 * claim that is no longer parked is entered afresh, as
 * radeon2d/mesa_platform.c section_enter does. */
static int section_begin(void)
{
    if (o.section) return 0;
    int e = -5;
    if (o.parked) {
        e = o.host.resume ? o.host.resume(o.host.ctx) : -5;
        o.parked = 0;
        if (!e) o.resumes++;
    }
    if (e) e = o.host.enter ? o.host.enter(o.host.ctx) : 0;
    if (!e) o.section = 1;
    return e;
}

static void section_end(void)
{
    if (!o.section) return;
    o.section = 0;
    if (o.host.leave) o.host.leave(o.host.ctx);
}

static int pipelined(void) { return o.host.park && o.host.resume; }
static int change_pending(void) { return o.host.change_pending && o.host.change_pending(o.host.ctx); }
static unsigned long long now_us(void) { return o.host.now_us ? o.host.now_us(o.host.ctx) : 0; }

/* Round 7: leave the section with the claim kept (the CP runs the queued
 * work): the presenter is free, radeon2d's 2D stays refused by the claim. */
static void section_park(void)
{
    if (!o.section) return;
    o.section = 0;
    o.host.park(o.host.ctx);
    o.parked = 1;
    o.parks++;
}

static int p_engine(void *ctx, int begin);

static void p_fault(void *ctx, const char *what, const char *file, int line)
{
    (void)ctx; (void)file; (void)line;
    lose(what);
}

static void save_2d(void)
{
    for (unsigned i = 0; i < SAVED; i++) o.saved[i] = o.host.read(o.host.ctx, saved_2d[i]);
    o.saved_mc = o.host.read(o.host.ctx, MC_FB_LOCATION);
}

/* radeon2d's 2D context back and its engine proved idle; 0 or LOST. */
static int restore_2d(const char *why)
{
    if (!o.host.valid(o.host.ctx)) { lose("lent_mapping_invalid"); return -5; }
    unsigned int mc = o.host.read(o.host.ctx, MC_FB_LOCATION);
    if (mc != o.saved_mc) {
        if (mc == 0xffffffffu || !o.host.mc_relocated || o.host.mc_relocated(o.host.ctx, mc)) {
            lose("mc_relocation_unproved"); return -5;
        }
        /* DEFAULT/DST/SRC_PITCH_OFFSET: bits 21:0 are the byte address
         * divided by 1024. Preserve each surface's offset and pitch. */
        unsigned int delta = ((mc << 16) - (o.saved_mc << 16)) >> 10;
        for (unsigned i = 0; i < 3; i++)
            o.saved[i] = (o.saved[i] & 0xffc00000u) | ((o.saved[i] + delta) & 0x003fffffu);
        o.saved_mc = mc;
    }
    for (unsigned i = 0; i < SAVED; i++) o.host.write(o.host.ctx, saved_2d[i], o.saved[i]);
    if (o.host.idle(o.host.ctx)) { lose(why); return -5; }
    return 0;
}

/* radeon2d is admitted with bus mastering off; upstream r100_cp_init set it
 * (pci_set_master) for the CP's ring, GART and write-back fetches. 1 when
 * the command register reads back with bus mastering off. */
static int bus_master_cleared(void)
{
    unsigned int cmd = 0;
    if (!o.host.config || o.host.config(o.host.ctx, 0, 4, 2, &cmd)) return 0;
    if (cmd & PCI_COMMAND_MASTER) {
        cmd &= ~PCI_COMMAND_MASTER;
        if (o.host.config(o.host.ctx, 1, 4, 2, &cmd)) return 0;
        cmd = PCI_COMMAND_MASTER;
        if (o.host.config(o.host.ctx, 0, 4, 2, &cmd)) return 0;
    }
    return !(cmd & PCI_COMMAND_MASTER);
}

static int bus_master_off(void)
{
    if (!o.host.config) return 0;
    if (!bus_master_cleared()) { lose("bus_master_unchanged"); return -5; }
    return 0;
}

/* ---- the protocol ---------------------------------------------------------- */
int radeon_kms_owner_prepare(const struct radeon_kms_owner_host *host)
{
    if (o.state == RADEON_KMS_LOST) return -5;
    if (o.state == RADEON_KMS_LOADED || o.state == RADEON_KMS_ACTIVE) return -16;
    if (!host || !host->services || !host->read || !host->write || !host->valid || !host->idle ||
        !host->register_window || !host->register_bytes) return -22;
    unsigned int family, flags;
    int e = radeon_kms_identify(host->vendor, host->device, &family, &flags);
    if (e) return e;
    /* fx-radeonops row 4: an RS100/RS200/RS300 IGP is served by the KMS
     * provider only (radeon2d never qualifies it natively): this owner keeps
     * a native 2D layout whose VRAM starts at the aperture, which an IGP's
     * NB_TOM range is not. */
    if (flags & RADEON_KMS_FLAG_IGP) return -95;
    o.host = *host;
    if (host->params) o.params = *host->params;
    else radeon_kms_default_params(&o.params);
    o.host.params = &o.params;
    o.family = family;
    o.flags = flags;
    o.reason = 0;
    o.state = RADEON_KMS_IDLE;
    if (!o.host.valid(o.host.ctx)) return -19;
    /* D8: upstream r300_mc_program relocates VRAM and r100_mc_resume
     * adjusts the display addresses. The 2D base is rebased at restore. */
    unsigned int fb = o.host.read(o.host.ctx, MC_FB_LOCATION);
    if (fb == 0xffffffffu) {
        o.reason = "mc_unreadable";
        return -19;
    }
    /* Round 6 (design 14.2): r300_mc_program (r300.c 1350-1352) also writes
     * the top, vram_start + mc_vram_size - 1, where mc_vram_size is
     * max(max(BAR0 length, CONFIG_APER_SIZE), CONFIG_MEMSIZE or 8 MiB when
     * it reads 0) (r100.c 2790-2816 r100_vram_init_sizes; the DDX programs
     * the same, radeon_driver.c 1441-1448), limited to the BAR0 length when
     * it would pass 4 GiB (radeon_device.c 572-576 radeon_vram_location).
     * D8 permits a changed top too; restore_2d updates the owner's record
     * before its idle proof. Refuse unreadable size registers only. */
    {
        unsigned int aper = o.host.read(o.host.ctx, CONFIG_APER_SIZE), mem = o.host.read(o.host.ctx, CONFIG_MEMSIZE);
        if (aper == 0xffffffffu || mem == 0xffffffffu) { o.reason = "mc_unreadable"; return -19; }
        unsigned long long size = o.host.aperture_bytes > aper ? o.host.aperture_bytes : aper;
        unsigned long long real = mem ? mem : 8ull << 20;
        if (real > size) size = real;
        if (size > 0x100000000ull - o.host.aperture_base) size = o.host.aperture_bytes;
        if (!size) { o.reason = "mc_unreadable"; return -19; }
    }
    /* Finding 4: the TTM VRAM manager covers the owner's 3D heap only
     * (gpu-platform-complete.md 4.4, 12.2): no heap, no 3D owner. */
    if (!o.host.heap_end) { o.reason = "heap_absent"; return -19; }
    if (o.host.heap_first >= o.host.heap_end || o.host.heap_end > o.host.aperture_bytes) {
        o.reason = "heap_outside_vram";
        return -19;
    }
    /* Round 7: radeon.agpmode as Linux (decision D15 replaced; the layer
     * re-binds AGP memory after an eviction, fx-gpuplat N8): no refusal. */
    /* The family's microcode file (r100_cp_init_microcode) through the
     * kernel's firmware service, the one the module's request_firmware uses. */
    const char *name = radeon_kms_firmware_name(family);
    const struct linuxdrm_platform *s = o.host.services;
    const void *data = 0;
    size_t bytes = 0;
    void *cookie = 0;
    if (!name || !s->firmware || s->firmware(s->ctx, name, &data, &bytes, &cookie)) {
        o.reason = "firmware_missing";
        return -2;
    }
    if (s->firmware_release) s->firmware_release(s->ctx, cookie);
    if (!bytes || bytes % 8 || bytes > FIRMWARE_BYTES) { o.reason = "firmware_missing"; return -2; }
    o.state = RADEON_KMS_PREPARED;
    return 0;
}

static int load_section(void);

int radeon_kms_owner_load(void)
{
    if (o.state != RADEON_KMS_PREPARED) return o.state == RADEON_KMS_LOST ? -5 : -22;
    int e = section_begin();
    if (e) return e;                 /* refused section: nothing touched */
    e = load_section();
    section_end();
    return e;
}

static int load_section(void)
{
    if (!o.host.valid(o.host.ctx)) return -13;
    int e = o.host.idle(o.host.ctx);
    if (e) return e; /* nothing touched: the 2D engine stays radeon2d's */
    save_2d();
    for (unsigned i = 0; i < 8; i++) o.firmware_scratch[i] = o.host.read(o.host.ctx, 0x10u + 4u * i);
    struct radeon_kms_platform p = {
        .ctx = 0, .services = o.host.services, .read = p_read, .write = p_write, .read8 = p_read8,
        .write8 = p_write8, .config = o.host.config, .copy_from_user = o.host.copy_from_user,
        .copy_to_user = o.host.copy_to_user, .fault = p_fault, .register_base = o.host.register_base,
        .register_window = o.host.register_window, .register_bytes = o.host.register_bytes,
        .aperture_base = o.host.aperture_base, .aperture_bytes = o.host.aperture_bytes,
        .aperture_window = o.host.aperture_window, .vram_heap_first = o.host.heap_first,
        .vram_heap_end = o.host.heap_end, .rom = o.host.rom, .rom_release = o.host.rom_release,
        .present = o.host.present, .engine = p_engine, .io_map = o.host.io_map, .io_unmap = o.host.io_unmap,
        .io_query = o.host.io_query,
        .scanout_width = o.host.scanout_width, .scanout_height = o.host.scanout_height,
        .scanout_pitch = o.host.scanout_pitch, .scanout_cpp = o.host.scanout_cpp,
    };
    p.ctx = o.host.ctx;
    e = radeon_kms_bind(&p);
    if (e) return e;
    o.bound = 1;
    struct radeon_kms_identity id = {
        .device = o.host.device, .irq = o.host.irq,
        .bar = {o.host.aperture_base, 0, o.host.register_base},
        .bar_bytes = {o.host.aperture_bytes, 0, o.host.register_bytes},
        .subsystem_vendor = o.host.subsystem_vendor, .subsystem_device = o.host.subsystem_device,   /* round 8 */
    };
    e = radeon_kms_load(&id, &o.params);
    struct radeon_kms_status st;
    radeon_kms_status(&st);
    if (!e && !st.accel_working) {
        /* Loaded without acceleration (dead CP, failed ring or IB test): no
         * 3D on this board, the module goes away again. */
        (void)radeon_kms_unload();
        e = -19;
        o.reason = "acceleration_off";
    }
    if (e) {
        (void)radeon_kms_unbind();
        o.bound = 0;
        if (o.state == RADEON_KMS_LOST) return -5;
        if (!o.reason) o.reason = "load_failed";
        if (restore_2d("2d_idle_unproved") || bus_master_off()) return -5;
        return e;
    }
    /* Finding 1: upstream r100_cp_init left the CP enabled (CP_CSQ_CNTL
     * PRIBM_INDBM, r100.c 1214); radeon2d gets its engine back with the CP
     * stopped (r100_cp_disable) until the first 3D session. */
    e = radeon_kms_cp_park();
    if (o.state == RADEON_KMS_LOST) return -5;
    if (e) { lose("cp_park_failed"); return -5; }
    if (restore_2d("2d_idle_unproved")) return -5;
    o.retained = 0;
    o.parked = 0;
    o.state = RADEON_KMS_LOADED;
    return 0;
}

/* Round 7: a retained CP released inside the section: every emitted fence
 * signalled (radeon_kms_cp_park: radeon_kms_idle with the D7 policy), the
 * CP stopped (r100_cp_disable, write-back off), radeon2d's 2D context back
 * and proved idle. 0, or -5 with LOST. */
static int release_cp(void)
{
    if (!o.retained) return 0;
    int e = radeon_kms_cp_park();
    if (o.state != RADEON_KMS_LOST && e) lose("cp_idle_unproved");
    if (o.state == RADEON_KMS_LOST) return -5;
    o.retained = 0;
    o.releases++;
    return restore_2d("2d_idle_unproved");
}

int radeon_kms_owner_enter(void)
{
    if (o.state == RADEON_KMS_ACTIVE) { o.depth++; return 0; }
    if (o.state != RADEON_KMS_LOADED) return o.state == RADEON_KMS_LOST ? -5 : -22;
    int e = section_begin();
    if (e) return e;                 /* refused section: nothing touched */
    if (!o.host.valid(o.host.ctx)) { lose("lent_mapping_invalid"); section_end(); return -5; }
    if (!o.retained) {
        e = o.host.idle(o.host.ctx);
        if (e) { section_end(); return e; }   /* nothing touched */
        save_2d();
        /* The CP restarted for the session (upstream r100_cp_init). */
        e = radeon_kms_cp_unpark();
        if (e || o.state == RADEON_KMS_LOST) {
            lose("cp_restart_failed");
            section_end();
            return -5;
        }
        o.retained = 1;
    }
    o.state = RADEON_KMS_ACTIVE;
    o.depth = 1;
    return 0;
}

int radeon_kms_owner_leave(void)
{
    if (o.state != RADEON_KMS_ACTIVE) {
        section_end();               /* a session lost inside: its section still ends */
        return o.state == RADEON_KMS_LOST ? -5 : -22;
    }
    if (--o.depth > 0) return 0;
    o.depth = 0;
    o.state = RADEON_KMS_LOADED;
    o.last_us = now_us();
    /* Round 7 (D19 replaced): the claim stays parked with the CP running
     * the client's queued work (no wait for completion per CS), unless a
     * mode change waits (it is released now, L.8.1). */
    if (pipelined() && !change_pending()) { section_park(); return 0; }
    /* Fences drained (D7 on a lockup), then the CP stopped (finding 1),
     * before radeon2d's 2D engine is reprogrammed and proved idle. */
    int e = release_cp();
    section_end();
    return e ? -5 : 0;
}

int radeon_kms_owner_poll(void)
{
    if (!o.parked || o.state != RADEON_KMS_LOADED) return 0;
    if (!change_pending() && now_us() - o.last_us < RADEON_KMS_HOLD_US) return 0;
    int e = section_begin();
    if (e) return e == -16 || e == -4 || e == -13 ? 0 : e;   /* busy presenter: the next poll */
    e = release_cp();
    section_end();
    return e;
}

int radeon_kms_owner_release(void)
{
    if (!o.retained || o.state != RADEON_KMS_LOADED) return o.state == RADEON_KMS_LOST ? -5 : 0;
    int e = section_begin();
    if (e) return e;
    e = release_cp();
    section_end();
    return e;
}

int radeon_kms_owner_retained(void) { return o.retained ? (o.parked ? 2 : 1) : 0; }

/* The module's CS section (radeon_kms_platform.engine): one 3D session,
 * nested in one radeon2d may already hold. */
static int p_engine(void *ctx, int begin)
{
    (void)ctx;
    return begin ? radeon_kms_owner_enter() : radeon_kms_owner_leave();
}

/* Finding 3: a LOST module is unloaded only once the CP is proved stopped:
 * through the lent mapping when radeon2d still vouches for it (the upstream
 * r100_cp_disable, CP_CSQ_CNTL read back as 0), else by bus mastering off
 * (the CP's ring, IB, GART and write-back cycles end at the bus; the
 * command register read back). Neither proved: everything is retained
 * (the device may still address it) and -5. */
static int lost_teardown(void)
{
    int stopped = 0, mastered_off = 0;
    if (o.host.valid(o.host.ctx)) {
        o.teardown = 1;
        radeon_kms_cp_halt();
        unsigned int csq = o.host.read(o.host.ctx, CP_CSQ_CNTL);
        stopped = csq == 0;
        if (!stopped) o.teardown = 0;
    }
    if (!stopped) {
        mastered_off = bus_master_cleared();
        stopped = mastered_off;
    }
    if (!stopped) {
        o.reason = "cp_stop_unproved";
        return -5;
    }
    /* Bus mastering off: nothing the CP queued can complete any more. */
    if (mastered_off) radeon_kms_fences_complete();
    /* A fresh firmware-only native-owner lease, never reachable() and
     * never an exception to the module's LOST guard. */
    if (o.host.firmware_restore) {
        if (!mastered_off && !bus_master_cleared()) { o.teardown = 0; return -5; }
        int e = o.host.firmware_restore(o.host.ctx, o.firmware_scratch);
        if (e) { o.teardown = 0; o.reason = "firmware_lease_refused"; return e; }
    } else if (!o.host.valid(o.host.ctx)) {
        o.teardown = 0;
        o.reason = "firmware_lease_absent";
        return -5;
    }
    int e = radeon_kms_unload();
    o.teardown = 0;
    if (e) {
        /* A BUG or a hung wait quarantined the layer's device: the layer
         * keeps the module and everything it allocated (its files too) for
         * the boot (gpu-platform-complete.md section 6). Permanent, as the
         * SVGA owner's lost module (vmwgfx_owner.c): -5, not a transient
         * -16. Otherwise a client is still open. */
        if (linuxdrm_quarantined(radeon_kms_layer_device())) { o.reason = "module_retained"; return -5; }
        return e;
    }
    (void)radeon_kms_unbind();
    o.bound = 0;
    if (!mastered_off && !bus_master_cleared()) return -5;
    return 0;
}

int radeon_kms_owner_unload(void)
{
    if (o.state != RADEON_KMS_LOADED && !(o.state == RADEON_KMS_LOST && o.bound))
        return o.state == RADEON_KMS_LOST ? 0 : -22;
    int e = section_begin();
    if (e) return e;
    if (o.state == RADEON_KMS_LOST) {
        e = lost_teardown();
        if (!e) o.retained = 0;
        section_end();
        return e;
    }
    /* Round 7: a retained CP is released first (fences, CP stop, 2D back). */
    if (release_cp()) { section_end(); return -5; }
    e = radeon_kms_unload();
    if (e) { section_end(); return e; }  /* a client is open: stays loaded */
    (void)radeon_kms_unbind();
    o.bound = 0;
    /* radeon_device_fini stopped the CP (r100_cp_fini); radeon2d's 2D
     * context back and its engine proved idle. */
    e = restore_2d("2d_idle_unproved");
    if (!e) e = bus_master_off();
    section_end();
    if (e) return -5;
    o.state = RADEON_KMS_PREPARED;
    return 0;
}

int radeon_kms_owner_stop(void)
{
    int e;
    if (o.state == RADEON_KMS_ACTIVE) return -16;
    if (o.state == RADEON_KMS_LOADED || (o.state == RADEON_KMS_LOST && o.bound)) {
        e = radeon_kms_owner_unload();
        if (e) return e;
    }
    if (o.state == RADEON_KMS_LOST) return 0;
    o.state = RADEON_KMS_IDLE;
    o.host.register_window = 0;
    o.host.aperture_window = 0;
    return 0;
}

enum radeon_kms_owner_state radeon_kms_owner_state(void) { return o.state; }
#ifdef CIUKI_RADEON_KMS_OWNER_HOST
/* Host tests only: LOST is final for a boot. */
void radeon_kms_owner_reset_for_test(void)
{
    if (o.bound) {
        (void)radeon_kms_unload();
        (void)radeon_kms_unbind();
    }
    o.bound = 0;
    o.depth = 0;
    o.section = 0;
    o.teardown = 0;
    o.retained = 0;
    o.parked = 0;
    o.state = RADEON_KMS_IDLE;
    o.reason = 0;
}
#endif
const char *radeon_kms_owner_reason(void) { return o.reason ? o.reason : "none"; }
