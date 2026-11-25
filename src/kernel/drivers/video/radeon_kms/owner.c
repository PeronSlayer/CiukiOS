/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: the radeon2d handover of the R300/R4xx KMS 3D owner
 * (owner.h; design section 6). Pure glue over the host callbacks: it builds
 * with the kernel CFLAGS and in the host test alike, includes no kernel
 * header and never touches the device except through radeon2d's lent
 * accessors. The 2D context list is the one radeon2d programs
 * (radeon2d/engine.c, from Linux v6.12 radeonfb radeon_accel.c
 * radeonfb_engine_init), saved and restored around a 3D session as the
 * R100/R200 Mesa platform does around each CP use (radeon2d/mesa_platform.c
 * saved_2d). */
#include "owner.h"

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
#define FIRMWARE_BYTES 2048u /* the linux-firmware R300/R420 CP files (256 x 8 bytes) */

static const char *const firmware_files[2] = {"R300_cp.bin", "R420_cp.bin"};

static struct {
    enum radeon_kms_owner_state state;
    struct radeon_kms_owner_host host;
    unsigned int family, flags;
    unsigned int saved[SAVED];
    unsigned char firmware[2][FIRMWARE_BYTES];
    unsigned int firmware_bytes[2];
    const char *reason;
} o;

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void lose(const char *reason)
{
    if (o.state == RADEON_KMS_LOST) return;
    o.state = RADEON_KMS_LOST;
    o.reason = reason;
    if (o.host.quarantine) o.host.quarantine(o.host.services.ctx, reason);
}

static int usable(void) { return o.state == RADEON_KMS_ACTIVE && o.host.valid(o.host.services.ctx); }

/* ---- the platform the port is bound to while ACTIVE ---------------------- */
static unsigned int p_read(void *ctx, unsigned int reg)
{
    (void)ctx;
    if (!usable()) { lose("lent_mapping_invalid"); return 0xffffffffu; }
    return o.host.read(o.host.services.ctx, reg);
}

static void p_write(void *ctx, unsigned int reg, unsigned int value)
{
    (void)ctx;
    if (!usable()) { lose("lent_mapping_invalid"); return; }
    o.host.write(o.host.services.ctx, reg, value);
}

static unsigned char p_read8(void *ctx, unsigned int reg)
{
    (void)ctx;
    if (!usable() || !o.host.read8) { lose("lent_mapping_invalid"); return 0xff; }
    return o.host.read8(o.host.services.ctx, reg);
}

static void p_write8(void *ctx, unsigned int reg, unsigned char value)
{
    (void)ctx;
    if (!usable() || !o.host.write8 || o.host.write8(o.host.services.ctx, reg, value)) lose("lent_mapping_invalid");
}

/* request_firmware("radeon/<file>"): only the files prepare() loaded. */
static int p_firmware(void *ctx, const char *name, const unsigned char **data, size_t *bytes)
{
    (void)ctx;
    for (unsigned i = 0; i < 2; i++) {
        const char *prefix = "radeon/", *n = name;
        while (*prefix && *n == *prefix) { prefix++; n++; }
        if (!*prefix && same(n, firmware_files[i]) && o.firmware_bytes[i]) {
            *data = o.firmware[i];
            *bytes = o.firmware_bytes[i];
            return 0;
        }
    }
    return -2;
}

static void p_firmware_release(void *ctx, const unsigned char *data, size_t bytes) { (void)ctx; (void)data; (void)bytes; }

static void p_fault(void *ctx, const char *what, const char *file, int line)
{
    (void)ctx; (void)file; (void)line;
    lose(what);
}

/* ---- the protocol ---------------------------------------------------------- */
int radeon_kms_owner_prepare(const struct radeon_kms_owner_host *host)
{
    if (o.state == RADEON_KMS_LOST) return -5;
    if (o.state == RADEON_KMS_ACTIVE) return -16;
    if (!host || !host->read || !host->write || !host->valid || !host->idle || !host->read_firmware ||
        !host->register_window || !host->register_bytes) return -22;
    unsigned int family, flags;
    int e = radeon_kms_identify(host->vendor, host->device, &family, &flags);
    if (e) return e;
    o.host = *host;
    o.family = family;
    o.flags = flags;
    o.reason = 0;
    if (!o.host.valid(o.host.services.ctx)) { o.state = RADEON_KMS_IDLE; return -19; }
    /* r300_mc_init places VRAM at BAR0 (radeon_vram_location with
     * base = mc.aper_base) and r300_mc_program rewrites MC_FB_LOCATION: admit
     * only a BIOS layout with the same start, so the live scanout never moves. */
    unsigned int fb = o.host.read(o.host.services.ctx, MC_FB_LOCATION);
    if (fb == 0xffffffffu || (unsigned long long)(fb & 0xffffu) << 16 != o.host.aperture_base) {
        o.state = RADEON_KMS_IDLE;
        o.reason = "fb_location_not_aperture";
        return -19;
    }
    unsigned int loaded = 0;
    for (unsigned i = 0; i < 2; i++) {
        unsigned int got = 0;
        o.firmware_bytes[i] = 0;
        if (o.host.read_firmware(o.host.services.ctx, firmware_files[i], o.firmware[i], FIRMWARE_BYTES, &got)) continue;
        /* r100_cp_init_microcode: a size that is not a multiple of 8 is refused
         * upstream; one larger than the ME RAM cannot be the file Linux loads. */
        if (!got || got % 8 || got > FIRMWARE_BYTES) continue;
        o.firmware_bytes[i] = got;
        loaded++;
    }
    if (!loaded) { o.state = RADEON_KMS_IDLE; o.reason = "firmware_missing"; return -2; }
    o.state = RADEON_KMS_PREPARED;
    return 0;
}

int radeon_kms_owner_enter(void)
{
    if (o.state != RADEON_KMS_PREPARED) return o.state == RADEON_KMS_LOST ? -5 : -22;
    if (!o.host.valid(o.host.services.ctx)) return -13;
    int e = o.host.idle(o.host.services.ctx);
    if (e) return e; /* nothing touched: the 2D engine stays radeon2d's */
    for (unsigned i = 0; i < SAVED; i++) o.saved[i] = o.host.read(o.host.services.ctx, saved_2d[i]);
    struct radeon_kms_platform p = o.host.services;
    p.read = p_read;
    p.write = p_write;
    p.read8 = p_read8;
    p.write8 = p_write8;
    p.firmware = p_firmware;
    p.firmware_release = p_firmware_release;
    p.fault = p_fault;
    p.register_base = o.host.register_base;
    p.register_window = o.host.register_window;
    p.register_bytes = o.host.register_bytes;
    o.state = RADEON_KMS_ACTIVE;
    e = radeon_kms_bind(&p);
    if (e) { o.state = RADEON_KMS_PREPARED; return e; }
    return 0;
}

int radeon_kms_owner_leave(void)
{
    if (o.state != RADEON_KMS_ACTIVE) return o.state == RADEON_KMS_LOST ? -5 : -22;
    int e = radeon_kms_unbind();
    if (e) return e; /* work items or the interrupt handler still registered: stay ACTIVE */
    if (!o.host.valid(o.host.services.ctx)) { lose("lent_mapping_invalid"); return -5; }
    for (unsigned i = 0; i < SAVED; i++) o.host.write(o.host.services.ctx, saved_2d[i], o.saved[i]);
    e = o.host.idle(o.host.services.ctx);
    if (e) { lose("2d_idle_unproved"); return e; }
    /* radeon2d is admitted with bus mastering off; upstream r100_cp_init set
     * it (pci_set_master) for the CP's ring, GART and write-back fetches. */
    unsigned int cmd = 0;
    if (o.host.services.config && !o.host.services.config(o.host.services.ctx, 0, 4, 2, &cmd) && (cmd & 4u)) {
        cmd &= ~4u;
        if (o.host.services.config(o.host.services.ctx, 1, 4, 2, &cmd)) { lose("bus_master_unchanged"); return -5; }
    }
    o.state = RADEON_KMS_PREPARED;
    return 0;
}

int radeon_kms_owner_stop(void)
{
    if (o.state == RADEON_KMS_ACTIVE) return -16;
    if (o.state == RADEON_KMS_LOST) return 0;
    o.state = RADEON_KMS_IDLE;
    o.host.register_window = 0;
    return 0;
}

enum radeon_kms_owner_state radeon_kms_owner_state(void) { return o.state; }
#ifdef CIUKI_RADEON_KMS_OWNER_HOST
/* Host tests only: LOST is final for a boot. */
void radeon_kms_owner_reset_for_test(void)
{
    (void)radeon_kms_unbind();
    o.state = RADEON_KMS_IDLE;
    o.reason = 0;
}
#endif
const char *radeon_kms_owner_reason(void) { return o.reason ? o.reason : "none"; }
