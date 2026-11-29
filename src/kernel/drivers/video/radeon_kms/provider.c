/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 continuation 18: the module as the display's KMS provider
 * (provider.h; docs/design/f7-family-radeon-r300.md 21.29). Pure glue over
 * the caller's callbacks, like owner.c: it builds with the kernel CFLAGS and
 * in the host test alike and touches the device only through the caller's
 * accessors. The BIOS scratch words the module's load changes
 * (radeon_combios/atom_initialize_bios_scratch_regs: DRV_LOADED, display
 * switching off) are given back by the module's own unload (device.c
 * restore_bios_scratch, design 10.5 D9), as Linux radeon_suspend_kms/
 * resume_kms bracket the firmware's use of the chip. */
#include "provider.h"
#include "linuxdrm.h"

#define GEN_INT_STATUS 0x0044u   /* radeon_reg.h RADEON_GEN_INT_STATUS */
#define PCI_COMMAND_MASTER 4u
#define FIRMWARE_BYTES 2048u     /* the ME RAM: 256 x 8 bytes (r100_cp_load_microcode) */

static struct {
    enum radeon_kms_provider_state state;
    struct radeon_kms_provider_host host;
    struct radeon_kms_params params;
    int bound;
    const char *reason;
    unsigned int io_live;     /* c22: aperture mappings of the module now live */
    unsigned int command;     /* c22: the PCI command word saved at the suspend */
} pv;

static void lose(const char *reason)
{
    if (pv.state == RADEON_KMS_PROVIDER_LOST) return;
    pv.state = RADEON_KMS_PROVIDER_LOST;
    pv.reason = reason;
    if (pv.bound) radeon_kms_lost();
    if (pv.host.quarantine) pv.host.quarantine(pv.host.ctx, reason);
}
static int reachable(void) { return pv.bound && pv.host.valid(pv.host.ctx); }

/* ---- the platform the port is bound to from load to unload ---------------- */
static unsigned int p_read(void *ctx, unsigned int reg)
{
    (void)ctx;
    if (!reachable()) {
        lose("register_mapping_invalid");
        return reg == GEN_INT_STATUS ? 0u : 0xffffffffu;   /* owner.c finding 2 */
    }
    return pv.host.read(pv.host.ctx, reg);
}
static void p_write(void *ctx, unsigned int reg, unsigned int value)
{
    (void)ctx;
    if (!reachable()) { lose("register_mapping_invalid"); return; }
    pv.host.write(pv.host.ctx, reg, value);
}
static unsigned char p_read8(void *ctx, unsigned int reg)
{
    (void)ctx;
    if (!reachable() || !pv.host.read8) { lose("register_mapping_invalid"); return 0xff; }
    return pv.host.read8(pv.host.ctx, reg);
}
static void p_write8(void *ctx, unsigned int reg, unsigned char value)
{
    (void)ctx;
    if (!reachable() || !pv.host.write8 || pv.host.write8(pv.host.ctx, reg, value)) lose("register_mapping_invalid");
}
static void p_fault(void *ctx, const char *what, const char *file, int line)
{
    (void)ctx; (void)file; (void)line;
    lose(what);
}

/* c22: the module's aperture mappings, counted (the frozen proof). */
static void *p_io_map(void *ctx, unsigned int offset, unsigned int bytes, int caching)
{
    void *v = pv.host.io_map(ctx, offset, bytes, caching);
    if (v) pv.io_live++;
    return v;
}
static void p_io_unmap(void *ctx, void *address, unsigned int bytes)
{
    if (address && pv.io_live) pv.io_live--;
    pv.host.io_unmap(ctx, address, bytes);
}

/* Bus mastering off and read back (Linux pci_clear_master after
 * radeon_device_fini's CP stop). 0, or -5 with LOST. */
static int bus_master_off(void)
{
    unsigned int cmd = 0;
    if (!pv.host.config) return 0;
    if (pv.host.config(pv.host.ctx, 0, 4, 2, &cmd)) { lose("bus_master_unchanged"); return -5; }
    if (cmd & PCI_COMMAND_MASTER) {
        cmd &= ~PCI_COMMAND_MASTER;
        if (pv.host.config(pv.host.ctx, 1, 4, 2, &cmd)) { lose("bus_master_unchanged"); return -5; }
        cmd = PCI_COMMAND_MASTER;
        if (pv.host.config(pv.host.ctx, 0, 4, 2, &cmd) || (cmd & PCI_COMMAND_MASTER)) {
            lose("bus_master_unchanged");
            return -5;
        }
    }
    return 0;
}

int radeon_kms_provider_load(const struct radeon_kms_provider_host *host)
{
    if (pv.state == RADEON_KMS_PROVIDER_LOST) return -5;
    if (pv.state == RADEON_KMS_PROVIDER_LOADED) return -16;
    if (!host || !host->services || !host->read || !host->write || !host->valid || !host->register_window ||
        !host->register_bytes || !host->aperture_bytes || !host->io_map || !host->io_unmap) return -22;
    unsigned int family, flags;
    int e = radeon_kms_identify(host->vendor, host->device, &family, &flags);
    if (e) return e;
    pv.host = *host;
    pv.io_live = 0;
    if (host->params) pv.params = *host->params;
    else radeon_kms_default_params(&pv.params);
    pv.params.kms_provider = 1;
    pv.host.params = &pv.params;
    pv.reason = 0;
    if (!pv.host.valid(pv.host.ctx)) { pv.reason = "register_mapping_invalid"; return -19; }
    /* The family's microcode (r100_cp_init_microcode) before anything is
     * touched, through the service the module's request_firmware uses. */
    const char *name = radeon_kms_firmware_name(family);
    const struct linuxdrm_platform *s = pv.host.services;
    const void *data = 0;
    size_t bytes = 0;
    void *cookie = 0;
    if (!name || !s->firmware || s->firmware(s->ctx, name, &data, &bytes, &cookie)) {
        pv.reason = "firmware_missing";
        return -2;
    }
    if (s->firmware_release) s->firmware_release(s->ctx, cookie);
    if (!bytes || bytes % 8 || bytes > FIRMWARE_BYTES) { pv.reason = "firmware_missing"; return -2; }
    /* The whole VRAM is the module's: TTM's VRAM manager from offset 0 to
     * the aperture's end (device.c refuses a provider with any other heap). */
    struct radeon_kms_platform p = {
        .ctx = 0, .services = pv.host.services, .read = p_read, .write = p_write, .read8 = p_read8,
        .write8 = p_write8, .config = pv.host.config, .fault = p_fault, .register_base = pv.host.register_base,
        .register_window = pv.host.register_window, .register_bytes = pv.host.register_bytes,
        .aperture_base = pv.host.aperture_base, .aperture_bytes = pv.host.aperture_bytes,
        .vram_heap_first = 0, .vram_heap_end = pv.host.aperture_bytes, .rom = pv.host.rom,
        .rom_release = pv.host.rom_release, .io_map = p_io_map, .io_unmap = p_io_unmap,
        .io_query = pv.host.io_query,
    };
    p.ctx = pv.host.ctx;
    e = radeon_kms_bind(&p);
    if (e) { pv.reason = "bind_refused"; return e; }
    pv.bound = 1;
    struct radeon_kms_identity id = {
        .device = pv.host.device, .irq = pv.host.irq,
        .bar = {pv.host.aperture_base, 0, pv.host.register_base},
        .bar_bytes = {pv.host.aperture_bytes, 0, pv.host.register_bytes},
        .subsystem_vendor = pv.host.subsystem_vendor, .subsystem_device = pv.host.subsystem_device,
    };
    e = radeon_kms_load(&id, &pv.params);
    struct radeon_kms_status st;
    radeon_kms_status(&st);
    if (!e && !st.accel_working) {
        /* A dead CP, ring or IB test: ATI's EXA needs the CS, so the
         * provider goes away again and radeon2d/VESA keep the display. */
        (void)radeon_kms_unload();
        e = -19;
        pv.reason = "acceleration_off";
    }
    if (e) {
        if (pv.state == RADEON_KMS_PROVIDER_LOST) return -5;   /* bound and retained for the teardown */
        (void)radeon_kms_unbind();
        pv.bound = 0;
        if (!pv.reason) pv.reason = "load_failed";
        if (bus_master_off()) return -5;
        return e;
    }
    pv.state = RADEON_KMS_PROVIDER_LOADED;
    pv.reason = "loaded";
    return 0;
}

int radeon_kms_provider_unload(void)
{
    if (pv.state == RADEON_KMS_PROVIDER_IDLE) return 0;
    if (pv.state == RADEON_KMS_PROVIDER_FROZEN) {
        /* The stopped device: bus mastering is already off and proved; its
         * fini writes the off values through a window held again. */
        if (!pv.host.valid(pv.host.ctx)) return -16;
        int e = radeon_kms_unload();
        if (e) return e;
        e = radeon_kms_unbind();
        if (e) return e;
        pv.bound = 0;
        pv.state = RADEON_KMS_PROVIDER_IDLE;
        pv.reason = "unloaded";
        return 0;
    }
    if (pv.state == RADEON_KMS_PROVIDER_LOST) {
        /* Only through a mapping the caller still vouches for: the CP's DMA
         * is stopped by turning bus mastering off before the module frees
         * its memory (owner.c's LOST teardown rule). */
        if (!pv.bound) return -5;
        if (!pv.host.valid(pv.host.ctx) || bus_master_off()) return -5;
    }
    int e = radeon_kms_unload();
    if (e) return e;            /* -16: a file or a front lease is live; nothing changed */
    e = radeon_kms_unbind();
    if (e) return e;
    pv.bound = 0;
    if (pv.state == RADEON_KMS_PROVIDER_LOST) return -5;   /* released; the device stays lost for the boot */
    if (bus_master_off()) return -5;
    pv.state = RADEON_KMS_PROVIDER_IDLE;
    pv.reason = "unloaded";
    return 0;
}

int radeon_kms_provider_suspend(void)
{
    if (pv.state == RADEON_KMS_PROVIDER_FROZEN) return 0;
    if (pv.state != RADEON_KMS_PROVIDER_LOADED) return pv.state == RADEON_KMS_PROVIDER_LOST ? -5 : -22;
    if (!pv.host.valid(pv.host.ctx)) { lose("register_mapping_invalid"); return -5; }
    int e = radeon_kms_freeze();
    if (e) return pv.state == RADEON_KMS_PROVIDER_LOST ? -5 : e;
    /* Nothing of the module may map the aperture the firmware gets
     * (radeon_bo_evict_vram moved every unpinned object out of VRAM and
     * unmapped it; r300_suspend unpinned the PCIE GART table). */
    if (pv.io_live) {
        (void)radeon_kms_thaw();
        pv.reason = "aperture_mapped";
        return pv.state == RADEON_KMS_PROVIDER_LOST ? -5 : -16;
    }
    unsigned int cmd = 0;
    if (pv.host.config && pv.host.config(pv.host.ctx, 0, 4, 2, &cmd)) {
        (void)radeon_kms_thaw();
        pv.reason = "config_unreadable";
        return -5;
    }
    pv.command = cmd;
    if (bus_master_off()) return -5;   /* LOST: the caller unloads */
    pv.state = RADEON_KMS_PROVIDER_FROZEN;
    pv.reason = "frozen";
    return 0;
}

int radeon_kms_provider_resume(void)
{
    if (pv.state == RADEON_KMS_PROVIDER_LOADED) return 0;
    if (pv.state != RADEON_KMS_PROVIDER_FROZEN) return pv.state == RADEON_KMS_PROVIDER_LOST ? -5 : -22;
    if (!pv.host.valid(pv.host.ctx)) return -16;   /* the window is not held again */
    if (pv.host.config && (pv.command & PCI_COMMAND_MASTER)) {
        unsigned int cmd = pv.command;
        if (pv.host.config(pv.host.ctx, 1, 4, 2, &cmd)) { lose("bus_master_unchanged"); return -5; }
        cmd = 0;
        if (pv.host.config(pv.host.ctx, 0, 4, 2, &cmd) || !(cmd & PCI_COMMAND_MASTER)) {
            lose("bus_master_unchanged");
            return -5;
        }
    }
    pv.state = RADEON_KMS_PROVIDER_LOADED;
    int e = radeon_kms_thaw();
    if (e) { lose("thaw_failed"); return -5; }
    pv.reason = "loaded";
    return 0;
}

int radeon_kms_provider_rehost(const struct radeon_kms_provider_host *host)
{
    if (pv.state != RADEON_KMS_PROVIDER_FROZEN) return -22;
    if (!host || host->vendor != pv.host.vendor || host->device != pv.host.device ||
        host->register_base != pv.host.register_base || host->register_window != pv.host.register_window ||
        host->register_bytes != pv.host.register_bytes || host->aperture_base != pv.host.aperture_base ||
        host->aperture_bytes != pv.host.aperture_bytes || !host->valid || !host->read || !host->write ||
        !host->io_map || !host->io_unmap || !host->valid(host->ctx)) return -22;
    pv.host = *host;
    pv.host.params = &pv.params;
    return 0;
}

unsigned int radeon_kms_provider_maps(void) { return pv.io_live; }

enum radeon_kms_provider_state radeon_kms_provider_state(void) { return pv.state; }
const char *radeon_kms_provider_reason(void) { return pv.reason ? pv.reason : "none"; }
