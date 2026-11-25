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
 * prove the family's file is there before anything is touched. */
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
#define FIRMWARE_BYTES 2048u /* the ME RAM: 256 x 8 bytes (r100_cp_load_microcode) */

static struct {
    enum radeon_kms_owner_state state;
    struct radeon_kms_owner_host host;
    struct radeon_kms_params params;
    unsigned int family, flags;
    unsigned int saved[SAVED];
    int bound;
    const char *reason;
} o;

static void lose(const char *reason)
{
    if (o.state == RADEON_KMS_LOST) return;
    o.state = RADEON_KMS_LOST;
    o.reason = reason;
    if (o.host.quarantine) o.host.quarantine(o.host.ctx, reason);
}

/* The lent mapping may be used while the module is loaded (its interrupt
 * handler and lockup timers read registers between sessions) and only while
 * radeon2d still vouches for it. */
static int usable(void)
{
    return (o.state == RADEON_KMS_LOADED || o.state == RADEON_KMS_ACTIVE || o.bound) && o.host.valid(o.host.ctx);
}

/* ---- the platform the port is bound to from load to unload ---------------- */
static unsigned int p_read(void *ctx, unsigned int reg)
{
    (void)ctx;
    if (o.state == RADEON_KMS_LOST || !usable()) { lose("lent_mapping_invalid"); return 0xffffffffu; }
    return o.host.read(o.host.ctx, reg);
}

static void p_write(void *ctx, unsigned int reg, unsigned int value)
{
    (void)ctx;
    if (o.state == RADEON_KMS_LOST || !usable()) { lose("lent_mapping_invalid"); return; }
    o.host.write(o.host.ctx, reg, value);
}

static unsigned char p_read8(void *ctx, unsigned int reg)
{
    (void)ctx;
    if (o.state == RADEON_KMS_LOST || !usable() || !o.host.read8) { lose("lent_mapping_invalid"); return 0xff; }
    return o.host.read8(o.host.ctx, reg);
}

static void p_write8(void *ctx, unsigned int reg, unsigned char value)
{
    (void)ctx;
    if (o.state == RADEON_KMS_LOST || !usable() || !o.host.write8 || o.host.write8(o.host.ctx, reg, value))
        lose("lent_mapping_invalid");
}

static void p_fault(void *ctx, const char *what, const char *file, int line)
{
    (void)ctx; (void)file; (void)line;
    lose(what);
}

static void save_2d(void)
{
    for (unsigned i = 0; i < SAVED; i++) o.saved[i] = o.host.read(o.host.ctx, saved_2d[i]);
}

/* radeon2d's 2D context back and its engine proved idle; 0 or LOST. */
static int restore_2d(const char *why)
{
    if (!o.host.valid(o.host.ctx)) { lose("lent_mapping_invalid"); return -5; }
    for (unsigned i = 0; i < SAVED; i++) o.host.write(o.host.ctx, saved_2d[i], o.saved[i]);
    if (o.host.idle(o.host.ctx)) { lose(why); return -5; }
    return 0;
}

/* radeon2d is admitted with bus mastering off; upstream r100_cp_init set it
 * (pci_set_master) for the CP's ring, GART and write-back fetches. */
static int bus_master_off(void)
{
    unsigned int cmd = 0;
    if (o.host.config && !o.host.config(o.host.ctx, 0, 4, 2, &cmd) && (cmd & 4u)) {
        cmd &= ~4u;
        if (o.host.config(o.host.ctx, 1, 4, 2, &cmd)) { lose("bus_master_unchanged"); return -5; }
    }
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
    o.host = *host;
    if (host->params) o.params = *host->params;
    else radeon_kms_default_params(&o.params);
    o.host.params = &o.params;
    o.family = family;
    o.flags = flags;
    o.reason = 0;
    o.state = RADEON_KMS_IDLE;
    if (!o.host.valid(o.host.ctx)) return -19;
    /* r300_mc_init places VRAM at BAR0 (radeon_vram_location with
     * base = mc.aper_base) and r300_mc_program rewrites MC_FB_LOCATION: admit
     * only a BIOS layout with the same start, so the live scanout never moves. */
    unsigned int fb = o.host.read(o.host.ctx, MC_FB_LOCATION);
    if (fb == 0xffffffffu || (unsigned long long)(fb & 0xffffu) << 16 != o.host.aperture_base) {
        o.reason = "fb_location_not_aperture";
        return -19;
    }
    if (o.host.heap_end && (o.host.heap_first >= o.host.heap_end || o.host.heap_end > o.host.aperture_bytes)) {
        o.reason = "heap_outside_vram";
        return -19;
    }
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

int radeon_kms_owner_load(void)
{
    if (o.state != RADEON_KMS_PREPARED) return o.state == RADEON_KMS_LOST ? -5 : -22;
    if (!o.host.valid(o.host.ctx)) return -13;
    int e = o.host.idle(o.host.ctx);
    if (e) return e; /* nothing touched: the 2D engine stays radeon2d's */
    save_2d();
    struct radeon_kms_platform p = {
        .ctx = 0, .services = o.host.services, .read = p_read, .write = p_write, .read8 = p_read8,
        .write8 = p_write8, .config = o.host.config, .copy_from_user = o.host.copy_from_user,
        .copy_to_user = o.host.copy_to_user, .fault = p_fault, .register_base = o.host.register_base,
        .register_window = o.host.register_window, .register_bytes = o.host.register_bytes,
        .aperture_base = o.host.aperture_base, .aperture_bytes = o.host.aperture_bytes,
        .aperture_window = o.host.aperture_window, .vram_heap_first = o.host.heap_first,
        .vram_heap_end = o.host.heap_end, .rom = o.host.rom, .rom_release = o.host.rom_release,
        .present = o.host.present,
    };
    p.ctx = o.host.ctx;
    e = radeon_kms_bind(&p);
    if (e) return e;
    o.bound = 1;
    struct radeon_kms_identity id = {
        .device = o.host.device, .irq = o.host.irq,
        .bar = {o.host.aperture_base, 0, o.host.register_base},
        .bar_bytes = {o.host.aperture_bytes, 0, o.host.register_bytes},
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
    if (restore_2d("2d_idle_unproved")) return -5;
    o.state = RADEON_KMS_LOADED;
    return 0;
}

int radeon_kms_owner_enter(void)
{
    if (o.state != RADEON_KMS_LOADED) return o.state == RADEON_KMS_LOST ? -5 : -22;
    if (!o.host.valid(o.host.ctx)) { lose("lent_mapping_invalid"); return -5; }
    int e = o.host.idle(o.host.ctx);
    if (e) return e; /* nothing touched */
    save_2d();
    o.state = RADEON_KMS_ACTIVE;
    return 0;
}

int radeon_kms_owner_leave(void)
{
    if (o.state != RADEON_KMS_ACTIVE) return o.state == RADEON_KMS_LOST ? -5 : -22;
    /* The CP drained (radeon_fence_wait_empty on the GFX ring) before the
     * 2D engine is reprogrammed. */
    int e = radeon_kms_idle();
    if (o.state == RADEON_KMS_LOST) return -5;
    if (e) { lose("cp_idle_unproved"); return -5; }
    if (restore_2d("2d_idle_unproved")) return -5;
    o.state = RADEON_KMS_LOADED;
    return 0;
}

int radeon_kms_owner_unload(void)
{
    if (o.state != RADEON_KMS_LOADED && !(o.state == RADEON_KMS_LOST && o.bound))
        return o.state == RADEON_KMS_LOST ? 0 : -22;
    int e = radeon_kms_unload();
    if (e) return e;  /* a client is open: stays loaded */
    (void)radeon_kms_unbind();
    o.bound = 0;
    if (o.state == RADEON_KMS_LOST) return 0;
    /* radeon_device_fini stopped the CP (r100_cp_fini); radeon2d's 2D
     * context back and its engine proved idle. */
    if (restore_2d("2d_idle_unproved")) return -5;
    if (bus_master_off()) return -5;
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
    o.state = RADEON_KMS_IDLE;
    o.reason = 0;
}
#endif
const char *radeon_kms_owner_reason(void) { return o.reason ? o.reason : "none"; }
