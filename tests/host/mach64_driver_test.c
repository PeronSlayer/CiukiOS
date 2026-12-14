#include "boot_buffers_fixture.h"
/* fx-gap61 mach64ddx2: the production Mach64 kernel driver (drivers/video/
 * mach64/driver.c) with the production registry selection, fbdev presenter
 * and activation probe, the event mapping (ddx.c), the owner record
 * (engine.c) and the complete xf86-video-mach64 6.9.7 port, against the
 * register model of mach64_ddx_model.h behind the driver's own leases
 * (port I/O, the register page, the A0000h window, the cursor page). Rewrites
 * the retired Haiku-owner fixtures (mach64_driver_test.c, mach64_fixture.h)
 * for the DDX owner: PCI selection and refusals, resource leases and their
 * release, the durable activation marker, the firmware-scanout precheck, the
 * kept picture through start/stop, every fallback to the firmware picture,
 * the video BIOS image, the 3D gate and the application/DOS mode provider.
 * No hardware, no guest. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/mm.h>
#include <ciuki/registry.h>
#include <ciuki/cpu.h>
#undef _DEFAULT_SOURCE
#define DISPLAY_DRIVER_FIXTURE_REAL
#define FBDEV_FIXTURE_EXTERNAL_PREEMPT
#define DISPLAY_MAPPING_FIXTURE_CUSTOM
#define main unused_fbdev_regressions
#define registry_get old_registry_get
#define registry_activate old_registry_activate
#define registry_quarantine old_registry_quarantine
#define registry_valid old_registry_valid
#define registry_quiesce old_registry_quiesce
#define registry_release old_registry_release
#define registry_claim old_registry_claim
#define vmm_revoke_mmio old_revoke_mmio
#include "fbdev_test.c"
#undef main
#undef registry_get
#undef registry_activate
#undef registry_quarantine
#undef registry_valid
#undef registry_quiesce
#undef registry_release
#undef registry_claim
#undef vmm_revoke_mmio
#include "mach64_driver_model.h"

/* ---- the driver's hardware boundary routed to the register model ---- */
static uint8_t bios_image[0x10000];
/* fx-m64true: a CRTC that scans out another pitch than the DDX programmed
 * (the native desktop's functional check must refuse it). */
static bool skew_scanout_pitch;
/* fx-m64true round 3 (review F1): a CRTC set right but a panel the set left
 * dark (LCD_ON clear) or unstretched, as the driver's own +C00h view reads
 * it while a 32 bpp CRTC is in force (the firmware's reference before the
 * set and the read-back after LeaveVT see the true registers). */
static bool dark_panel, unstretched_panel;
static uint32_t fx_page_read(const volatile uint8_t *page, uint32_t offset)
{
    (void)page;
    uint32_t v = fx_reg_read(offset);
    if (offset == 0x0c00 + 0x2a * 4 && (dark_panel || unstretched_panel) &&
        (fx_reg_read(0x0c00 + 0x001c) & 0x700u) == 0x600u) {
        unsigned index = fx_reg_read(0x0c00 + 0x29 * 4) & 0x3fu;
        if (dark_panel && index == 1) v &= ~2u;                       /* LCD_GEN_CNTL: LCD_ON */
        if (unstretched_panel && index == 4) v &= ~0x80000000u;       /* LCD_HORZ_STRETCHING: HORZ_STRETCH_EN */
    }
    return skew_scanout_pitch && offset == 0x0c00 + 0x0014 ? v ^ (1u << 22) : v;
}
static void fx_page_write(const volatile uint8_t *page, uint32_t offset, uint32_t v) { (void)page; fx_reg_write(offset, v); }
#define inb fx_inb
#define outb fx_outb
#define inl fx_inl
#define outl fx_outl
#define MACH64_REG_READ(page, offset) fx_page_read((page), (offset))
#define MACH64_REG_WRITE(page, offset, value) fx_page_write((page), (offset), (value))
#define MACH64_VIDEO_BIOS ((const volatile uint8_t *)bios_image)
/* Every driver message is kept for the log-line checks. */
static char lines[64][512];
static unsigned line_count;
static void fixture_klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    vsnprintf(lines[line_count++ % 64], sizeof(lines[0]), fmt, ap);
    va_end(ap);
    if (getenv("MACH64_VERBOSE")) fprintf(stderr, "  klog: %s\n", lines[(line_count - 1) % 64]);
}
#define klog fixture_klog
/* fx-kmod K1 gave registry.c a file-scope `recorded` too (KM10.7 rule 3): the
 * driver's own record cache is renamed in this single translation unit. */
#define recorded mach64_recorded
/* fx-e500cursor: the driver's cursor page rule, optionally skewed to the
 * pre-fix clamp (VBE total - 1 KiB) to prove the start cross-check. */
#define m64_port_cursor_offset fixture_cursor_offset
#include "../../src/kernel/drivers/video/mach64/driver.c"
#undef m64_port_cursor_offset
#undef recorded
uint32_t m64_port_cursor_offset(int chip, uint32_t mem_cntl, uint32_t config_cntl, bool mmio_in_linear);
static bool skew_cursor;
uint32_t fixture_cursor_offset(int c, uint32_t mem_cntl, uint32_t config_cntl, bool mmio_in_linear)
{
    uint32_t upstream = m64_port_cursor_offset(c, mem_cntl, config_cntl, mmio_in_linear);
    return skew_cursor && upstream ? bootinfo_get()->display.vram_bytes - 1024u : upstream;
}
#undef klog
#undef inb
#undef outb
#undef inl
#undef outl
#include "../../src/kernel/drivers/video/registry.c"
#include "../../src/kernel/drivers/video/mach64/module.c"
#include "kmod_family_fixture.h"
#include "folder_fixture.h" /* fx-folderids: layout fact + expected folder paths, both layouts */
const struct display_driver s3savage_driver = {0};

static bool logged(const char *text)
{
    for (unsigned i = 0; i < line_count && i < 64; i++) if (strstr(lines[i], text)) return true;
    return false;
}
static void dump_log(void) { for (unsigned i = 0; i < line_count && i < 64; i++) fprintf(stderr, "    %s\n", lines[i]); }

/* ---- registry: the framebuffer lease (handle 0) and the driver's claims ---- */
static struct resource resources[160];   /* fx-m64true round 3: the panel-check cases claim more */
static unsigned resource_count, claimed, released, revoked, pcis;
static struct pci_func pci, other_display;
static const char *refused_owner_range; /* "registers", "cursor", "io" */
const struct resource *registry_get(unsigned i) { return i < resource_count ? &resources[i] : 0; }
bool registry_valid(int h, gen_t gen)
{ return h >= 0 && (unsigned)h < resource_count && resources[h].generation == gen && resources[h].state == RS_ACTIVE; }
int registry_claim(enum res_type type, uint32_t first, uint32_t end, const char *owner, bool share)
{
    CHECK((!locks || (locks==1 && !strcmp(owner,"mach64-resident"))) && !share && first < end &&
        (!strcmp(owner,"mach64") || !strcmp(owner,"mach64-resident")));
    if (refused_owner_range) {
        if (!strcmp(refused_owner_range, "registers") && type == RES_MMIO && end - first == PAGE_SIZE &&
            (first == (pci.bar[2] & ~15u) || first == (pci.bar[0] & ~15u) + 0x7ff000u)) return -EBUSY;
        if (!strcmp(refused_owner_range, "cursor") && type == RES_MMIO && first >= device.phys + device.size &&
            first < device.phys + 0x800000u) return -EBUSY;
        if (!strcmp(refused_owner_range, "io") && type == RES_PORT && first == (pci.bar[1] & ~3u)) return -EBUSY;
    }
    for (unsigned i = 0; i < resource_count; i++)
        if (resources[i].state != RS_RELEASED && resources[i].type == type && first < resources[i].end && resources[i].start < end)
            return -EBUSY;
    CHECK(resource_count < ARRAY_SIZE(resources));
    unsigned n = resource_count++;
    resources[n] = (struct resource){.type = type, .start = first, .end = end, .owner = owner, .generation = n + 100, .state = RS_CLAIMED};
    claimed++;
    return (int)n;
}
int registry_activate(int h, gen_t generation)
{
    CHECK(resources[h].generation == generation && resources[h].state == RS_CLAIMED);
    resources[h].state = RS_ACTIVE; return 0;
}
int registry_quarantine(int h, gen_t generation)
{ CHECK(resources[h].generation == generation); resources[h].state = RS_QUARANTINED; return 0; }
int registry_quiesce(int h, gen_t generation, registry_idle_proof_fn proof)
{
    CHECK(registry_valid(h, generation)); resources[h].state = RS_QUIESCING;
    if (!proof(h, generation)) { resources[h].state = RS_QUARANTINED; return -EIO; }
    return 0;
}
int registry_release(int h, gen_t generation)
{
    CHECK(resources[h].state == RS_QUIESCING && resources[h].generation == generation);
    resources[h].state = RS_RELEASED; released++; return 0;
}
unsigned pci_count(void) { return pcis; }
const struct pci_func *pci_get(unsigned i) { return i == 0 ? &pci : i == 1 && pcis > 1 ? &other_display : 0; }

/* ---- mappings: tokens the driver hands to the port; accesses reach the model ---- */
/* As in the kernel, a reserved window keeps its address: replace maps the
 * leased range into it and returns the same address (driver.c relies on it
 * to keep the port's mappings across LeaveVT/EnterVT). */
static unsigned windows_reserved;
static bool mapping_failed;
static uint8_t window_pool[8][0x10000];
static uint32_t fixture_window_phys[8];
/* fx-kmod K2: MACH64.CKM's exit gives the windows back; the 3D owner and the Mesa platform are not
 * linked here, their release hooks are counted (their own tests cover them). */
static unsigned window_releases, owner3d_releases, mesa_releases;
static uint32_t window_released_bytes;
/* fx-e500cursor round 2: the aperture trap (aperture_trap.h) is the one
 * reservation larger than 64 KiB besides the DOS window. The fixture backs
 * it with PROT_NONE host pages, so a store by the port through the base it
 * was given ends this test with SIGSEGV, as it would fault in the kernel. */
static void *trap_window;
static uint32_t trap_capacity;
static unsigned trap_reserves, trap_releases;
static bool trap_fail;   /* fx-followups7 (e500cursor L2): a crowded MMIO region */
static bool is_trap_size(uint32_t capacity) { return capacity >= 0x100000u && capacity <= 0x1000000u && capacity != DOS_VBE_LEGACY_BYTES; }
void vmm_release_mmio(void *window, uint32_t capacity)
{
    if (window && window == trap_window) {
        CHECK(capacity == trap_capacity && !munmap(window, capacity));
        trap_window = 0; trap_capacity = 0; trap_releases++;
        return;
    }
    CHECK(window && (capacity == PAGE_SIZE || capacity == 0x10000u || capacity == DOS_VBE_LEGACY_BYTES)); window_releases++; window_released_bytes += capacity;
}
void mach64_3d_module_release(void) { owner3d_releases++; }
/* fx-kmod K2: the exit joins the 3D owner's qualification worker first, unconditionally (lane unbind). */
static unsigned joins3d;
int mach64_3d_probe_join(void) { joins3d++; return 0; }
void mach64_mesa_module_release(void) { mesa_releases++; }
void *vmm_reserve_mmio(uint32_t capacity)
{
    if (is_trap_size(capacity)) {
        if (trap_fail) return 0;
        CHECK(!locks && !trap_window);
        void *at = mmap(NULL, capacity, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(at != MAP_FAILED);
        trap_window = at; trap_capacity = capacity; trap_reserves++;
        return at;
    }
    CHECK(!locks && (capacity <= 0x10000u || capacity == DOS_VBE_LEGACY_BYTES));
    if (mapping_failed || windows_reserved == 8) return 0;
    return window_pool[windows_reserved++];
}
void *vmm_replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    CHECK(window && capacity == bytes && window != trap_window);   /* the trap is never mapped */
    unsigned n = (unsigned)(((uint8_t *)window - window_pool[0]) / sizeof(window_pool[0]));
    CHECK(n < 8);
    uint32_t page = pci.bar[2] ? pci.bar[2] & ~15u : (pci.bar[0] & ~15u) + 0x7ff000u;
    CHECK((phys == page && bytes == PAGE_SIZE) || (phys == 0xA0000u && bytes == 0x10000u) ||
          (bytes == PAGE_SIZE && phys >= device.phys && phys < device.phys + 0x800000u));
    fixture_window_phys[n] = phys;
    return window;
}
void vmm_revoke_mmio(void *p, uint32_t bytes) { (void)bytes; CHECK(p); revoked++; }
void *vmm_replace_framebuffer(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    CHECK(window && capacity == bytes && phys == device.phys);
    return fx_vram();
}
bool vmm_cache_alias_ok(uint32_t physical, uint32_t bytes, uint32_t flags) { (void)physical; (void)bytes; (void)flags; return true; }
uint64_t ktime_cycles(void) { static uint64_t us; return us += 997; }
int udelay(uint32_t us) { (void)us; return 0; }
void kpreempt_point(void) { }
int display_fullscreen_checkpoint(const char *step, int result) { (void)step; return result; }
void grants_display_yield(void) { }
void console_framebuffer_revoke(void) { }
void console_framebuffer_changed(const struct fb_device *d) { (void)d; }

/* ---- durable activation marker ---- */
static struct vfs test_vfs;
static struct fat_volume test_volume;
static unsigned marker_size, marker_writes, marker_clears, commits, closes;
static int marker_error;
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned drive)
{ CHECK(!locks && v == &test_vfs && drive == 2 && t == marker_table); return marker_error == 1 ? -EIO : 0; }
void vfs_table_destroy(struct vfs_table *t) { CHECK(!locks && t == marker_table); }
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *entry)
{ CHECK(!locks && t == marker_table && !strcmp(path, fixture_settings(ATTEMPT_LEAF))); entry->size = marker_size; return marker_size ? 0 : -FS_ENOENT; }
int vfs_open(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share share, uint8_t attr)
{ (void)flags; (void)share; (void)attr; CHECK(!locks && t == marker_table && !strcmp(path, fixture_settings(ATTEMPT_LEAF))); return marker_error == 3 ? -EIO : 1; }
int vfs_write(struct vfs_table *t, int fd, const void *data, size_t n, size_t *done)
{
    CHECK(!locks && t == marker_table && fd == 1);
    char want[64]; snprintf(want, sizeof(want), "driver=mach64\npci=1002:%04x\n", pci.device);
    CHECK(n == strlen(want) && !memcmp(data, want, n));
    *done = n; marker_size = (unsigned)n; marker_writes++;
    return marker_error == 4 ? -EIO : 0;
}
int vfs_truncate(struct vfs_table *t, int fd, uint64_t size)
{ CHECK(!locks && t == marker_table && fd == 1 && !size); marker_size = 0; marker_clears++; return 0; }
int vfs_commit(struct vfs_table *t, int fd) { CHECK(!locks && t == marker_table && fd == 1); commits++; return marker_error == 5 ? -EIO : 0; }
int vfs_close(struct vfs_table *t, int fd) { CHECK(!locks && t == marker_table && fd == 1); closes++; return 0; }

/* ---- fixture state ---- */
static void good_bios(uint16_t vendor, uint8_t class_code)
{
    memset(bios_image, 0, sizeof(bios_image));
    bios_image[0] = 0x55; bios_image[1] = 0xaa; bios_image[2] = 64;
    bios_image[0x18] = 0x00; bios_image[0x19] = 0x01;
    memcpy(bios_image + 0x100, "PCIR", 4);
    bios_image[0x104] = (uint8_t)vendor; bios_image[0x105] = (uint8_t)(vendor >> 8);
    bios_image[0x10f] = class_code;
    /* ROM table at 200h (length 20h), clock table at 300h: internal PLL,
     * reference 14.32 MHz (atipreinit.c ati_bios_clock) */
    bios_image[0x48] = 0x00; bios_image[0x49] = 0x02; bios_image[0x1fe] = 0x20;
    bios_image[0x210] = 0x00; bios_image[0x211] = 0x03;
    bios_image[0x300] = 4; bios_image[0x306] = 3; bios_image[0x308] = 0x98; bios_image[0x309] = 0x05;
}
static void setup_chip(uint16_t id, bool panel, unsigned bpp, uint8_t rev, unsigned mem_cntl, bool bar2)
{
    CHECK(!locks);
    if (ddx.port) m64ddx_close(&ddx);
    memset(&ddx, 0, sizeof(ddx));
    memset(&g_boot, 0, sizeof(g_boot));
    fx_chip_init(id, panel, bpp, rev, mem_cntl, !bar2);
    g_boot.display.vram_bytes = 8u << 20;
    g_cpu_tsc = true; g_tsc_per_ms = 1000; /* ktime_cycles counts microseconds */
    memset(&test_vfs, 0, sizeof(test_vfs)); memset(&test_volume, 0, sizeof(test_volume));
    test_volume.mounted = true; test_vfs.volumes[2] = &test_volume;
    unsigned pitch = 1024 * bpp / 8;
    device = (struct fb_device){.width = 1024, .height = 768, .pitch = pitch, .size = pitch * 768, .phys = 0xe0000000u,
        .mapped = fx_vram(), .bpp = (uint8_t)bpp, .red_size = bpp == 16 ? 5 : 8, .red_pos = bpp == 16 ? 11 : 16,
        .green_size = bpp == 16 ? 6 : 8, .green_pos = bpp == 16 ? 5 : 8, .blue_size = bpp == 16 ? 5 : 8,
        .mode_id = 0x117, .present = true, .handle = 0, .generation = 42};
    memset(resources, 0, sizeof(resources));
    resources[0] = (struct resource){.type = RES_MMIO, .start = device.phys, .end = device.phys + device.size,
        .owner = "fbdev", .generation = 42, .state = RS_ACTIVE};
    reservation = resources[0]; resource_count = 1;
    pci = (struct pci_func){.vendor = 0x1002, .device = id, .revision = rev, .class_code = 3, .command = 3,
        .bar = {0xe0000008u, 0x0000d801u, bar2 ? 0xe1000000u : 0}};
    other_display = pci; other_display.device = 0x4750; other_display.bar[0] = 0xd0000000u;
    pcis = 1; claimed = released = revoked = 0; refused_owner_range = 0; mapping_failed = false;
    marker_size = marker_writes = marker_clears = commits = closes = 0; marker_error = 0;
    line_count = 0;
    good_bios(0x1002, 3);
    /* driver statics: a fresh boot */
    memset(&engine, 0, sizeof(engine));
    reason = "pending"; blocked = marker_owned = acquired = false; chip = -1; ddx_ran = firmware_known = false;
    for (unsigned i = 0; i < NCLAIMS; i++) { claims[i] = -1; mapped[i] = 0; windows[i] = 0; }
    windows_reserved = 0;
    strikes = 0; mode_pci = 0; linear = 0; linear_mode = 0; published = restore_failed = false;
    mach64_recorded = false; last_reason = 0;
    /* fbdev: an initialised presenter about to try the native engine */
    initialized = true; changing = false; acceleration = 0; adapter = &mach64_driver;
    accel_initializing = true; accel_blocked = accel_inflight = false; drawing = console_rows = 0;
    memset(native_count, 0, sizeof(native_count)); memset(software_count, 0, sizeof(software_count));
}
static void setup(void) { setup_chip(0x4c4d, true, 16, 0x64, 11, true); }
static const struct accel_ops *activate(void)
{
    CHECK(display_driver_bind(&device) == &mach64_driver);
    CHECK(!attempt_begin(&test_vfs));
    CHECK(marker_owned && marker_size && marker_writes == 1);
    if (!accel_initializing || changing || !device.present || acceleration || drawing)
        fprintf(stderr, "  presenter: init %d changing %d present %d accel %p drawing %u\n", accel_initializing, changing,
                device.present, (const void *)acceleration, (unsigned)drawing);
    const struct accel_ops *ops = start(&device, &test_vfs);
    if (ops) { acceleration = ops; accel_initializing = false; CHECK(!attempt_end(&test_vfs) && !marker_size); }
    return ops;
}
static bool leases_released(void)
{
    for (unsigned i = 1; i < resource_count; i++) if (resources[i].state != RS_RELEASED) return false;
    for (unsigned i = 0; i < NCLAIMS; i++) if (claims[i] >= 0 || mapped[i]) return false;
    return true;
}
static void stop_engine(void)
{
    kmutex_lock(&presenter);
    CHECK(present_begin(&device, &(struct fb_rect){0, 0, 1, 1}));
    CHECK(!engine.ops.stop(&engine));
    acceleration = 0;
    (void)present_end(&device, &(struct fb_rect){0, 0, 1, 1}, false);
    presenter_unlock();
    drawing = 0; /* the presenter's dirty mark of this fixture frame */
}

/* ---- PCI selection: every upstream id, nothing else, read-only ---- */
static void selection(void)
{
    setup();
    for (unsigned i = 0; i < ARRAY_SIZE(matches); i++) {
        pci.device = matches[i].device;
        CHECK(display_driver_bind(&device) == &mach64_driver);
    }
    CHECK(ARRAY_SIZE(matches) == 34);
    CHECK(!claimed && !fx_accesses());
    pci.device = 0x5245; CHECK(!display_driver_bind(&device));                       /* Rage 128 */
    pci.device = 0x4c4d;
    pci.bar[0] += 0x100000; CHECK(!display_driver_bind(&device)); pci.bar[0] -= 0x100000; /* not the LFB */
    pci.bar[2] = 0xe1000004u; CHECK(!display_driver_bind(&device));                   /* 64-bit BAR */
    pci.bar[2] = 0xe1000800u; CHECK(!display_driver_bind(&device));                   /* not a page */
    pci.bar[2] = 0; CHECK(display_driver_bind(&device) == &mach64_driver);            /* tail MMIO page */
    pci.bar[2] = 0xe1000000u;
    pci.bar[1] = 0; CHECK(!display_driver_bind(&device)); pci.bar[1] = 0xd801u;      /* sparse I/O only */
    pci.command = 2; CHECK(!display_driver_bind(&device)); pci.command = 3;            /* I/O decode off */
    pcis = 2; CHECK(!display_driver_bind(&device)); pcis = 1;                         /* ambiguous */
    resources[0].generation++; reservation = resources[0]; CHECK(!display_driver_bind(&device));
    resources[0].generation--; reservation = resources[0];
    g_boot.e820_count = 1; g_boot.e820[0] = (struct ciuki_e820){.base = 0xe1000000u, .length = 4096, .type = CBI_E820_RAM};
    CHECK(!display_driver_bind(&device)); g_boot.e820_count = 0;
    CHECK(display_driver_bind(&device) == &mach64_driver);
    CHECK(!claimed && !fx_accesses());
    /* safe mode and accel=0 never reach the adapter */
    setup(); g_boot.flags = CBI_F_SAFE_MODE; CHECK(display_driver_bind(&device) == &mach64_driver);
    CHECK(attempt_begin(&test_vfs) && !start(&device, &test_vfs) && !claimed && !fx_accesses() && !marker_writes);
    setup(); strcpy(g_boot.options, "accel=0"); CHECK(display_driver_bind(&device) == &mach64_driver);
    CHECK(attempt_begin(&test_vfs) && !start(&device, &test_vfs) && !claimed && !fx_accesses());
    /* fx-e500vid: packed 24 bpp (the Armada E500 BIOS's mode 118h) is a DDX
     * frame now; a 24 bpp pitch the engine's 10-bit 8 bpp DST_PITCH cannot
     * hold (more than 8184 bytes) or a 5-5-5 colour order at 24 bpp is not. */
    setup_chip(0x4c4d, true, 24, 0x64, 11, true);
    CHECK(device.bpp == 24 && device.pitch == 3072 && eligible(&device) && !claimed && !fx_accesses());
    device.pitch = 8208; device.size = 8208 * 768; CHECK(!m64_format(&device) && !eligible(&device));
    device.pitch = 3072; device.size = 3072 * 768;
    device.red_pos = 10; CHECK(!eligible(&device) && !fx_accesses());
    puts("selection: 34 upstream ids, BAR/IO/E820/ownership refusals, safe mode and accel=0 read-only PASS");
}

/* ---- activation, the kept picture, stop and restart ---- */
static void lifecycle(void)
{
    setup();
    const struct accel_ops *ops = activate();
    if (!ops) dump_log();
    CHECK(ops == &engine.ops && engine.active && !engine.quarantined && engine.cpu_safe);
    CHECK(fx_picture_kept() && !fx_scanout_events());
    CHECK(logged("[mach64] ddx start result=0 reason=active chip=4c4d class=21 vram=8192K mode=1024x768x16 pitch=2048 kept=1 panel=4 1024x768"));
    CHECK(logged("bios=32768/c0000 refclk=14320kHz"));
    CHECK(logged("mmio=e1000000 cpio=d800"));
    CHECK(commits == 2 && marker_clears == 1 && !marker_owned);
    CHECK(ops->capabilities(ops->ctx) == 3u);
    /* leases: register page, block I/O, VGA ports, wake ports, A0000h, cursor page */
    CHECK(claims[C_REGISTERS] >= 0 && claims[C_IO] >= 0 && claims[C_VGA] >= 0 && claims[C_CURSOR] >= 0 && wake_ports);
    CHECK(resources[claims[C_CURSOR]].start == device.phys + 0x7ff000u);
    /* drawing through the DDX lands in video memory */
    kmutex_lock(&presenter);
    CHECK(present_begin(&device, &(struct fb_rect){0, 0, 64, 64}));
    struct fb_rect r = {3, 5, 20, 10};
    CHECK(!ops->fill_rect(ops->ctx, &r, 0x1234));
    CHECK(!ops->copy_rect(ops->ctx, &r, 40, 30));
    CHECK(!ops->sync(ops->ctx));
    uint16_t px; memcpy(&px, fx_vram() + 34 * 2048 + 42 * 2, 2); CHECK(px == 0x1234);
    (void)present_end(&device, &(struct fb_rect){0, 0, 64, 64}, false);
    presenter_unlock();
    CHECK(fx_picture_kept() && !fx_scanout_events());
    record();
    CHECK(logged("[accel] mach64 ready=1 quarantine=0 cpu_ready=1") && logged("kept=1"));
    /* 3D: the Mesa owner may attach on a Rage Pro or later */
    CHECK(mach64_mesa_display(42) == &engine);
    /* stop: LeaveVT keeps the picture, every lease ends */
    stop_engine();
    CHECK(logged("[mach64] ddx LeaveVT result=0 picture=kept"));
    CHECK(fx_picture_kept() && !fx_scanout_events() && leases_released() && released == claimed);
    CHECK(!engine.active && engine.cpu_safe && !mach64_mesa_display(42));
    /* a healthy stop allows the next activation with its own marker */
    line_count = 0; marker_writes = 0; accel_initializing = true;
    ops = activate();
    if (ops != &engine.ops || !fx_picture_kept() || fx_scanout_events()) { dump_log(); fx_report("restart"); }
    CHECK(ops == &engine.ops && fx_picture_kept() && !fx_scanout_events());
    stop_engine();
    CHECK(leases_released());
    puts("lifecycle: marker, leases, kept picture, DDX drawing, LeaveVT, release, restart PASS");
}

/* ---- fx-e500vid: packed 24 bpp, as the DDX accelerates it ---- */
static bool rgb24_at(unsigned x, unsigned y, uint32_t colour)
{
    const uint8_t *p = fx_vram() + y * 3072u + x * 3u;
    return p[0] == (uint8_t)colour && p[1] == (uint8_t)(colour >> 8) && p[2] == (uint8_t)(colour >> 16);
}
static void packed24(void)
{
    setup_chip(0x4c4d, true, 24, 0x64, 11, true);
    device.mode_id = 0x118;
    const struct accel_ops *ops = activate();
    if (!ops) dump_log();
    CHECK(ops == &engine.ops && engine.active && !engine.quarantined && engine.cpu_safe);
    CHECK(logged("[mach64] ddx start result=0 reason=active chip=4c4d class=21 vram=8192K mode=1024x768x24 pitch=3072 kept=1"));
    CHECK(fx_picture_kept() && !fx_scanout_events());
    CHECK(ops->capabilities(ops->ctx) & 1u);
    kmutex_lock(&presenter);
    CHECK(present_begin(&device, &(struct fb_rect){0, 0, 64, 64}));
    /* x 5: tripled 15, DST_24_ROT (15 / 4) % 6 = 3 (the model checks it) */
    struct fb_rect r = {5, 3, 7, 2};
    CHECK(!ops->fill_rect(ops->ctx, &r, 0x00a1b2c3u));
    CHECK(!ops->copy_rect(ops->ctx, &r, 21, 10));
    CHECK(!ops->sync(ops->ctx));
    for (unsigned y = 0; y < 2; y++) for (unsigned x = 0; x < 7; x++)
        CHECK(rgb24_at(5 + x, 3 + y, 0xa1b2c3u) && rgb24_at(21 + x, 10 + y, 0xa1b2c3u));
    CHECK(rgb24_at(4, 3, 0) && rgb24_at(12, 3, 0) && rgb24_at(5, 5, 0) && rgb24_at(20, 10, 0) && rgb24_at(28, 11, 0));
    /* the 8x8 mono pattern stays with the software renderer, nothing submitted */
    const uint8_t bits[8] = {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81};
    unsigned writes = fx_writes();
    CHECK(ops->pattern_rect(ops->ctx, &r, bits, 1, 2) == -EOPNOTSUPP && fx_writes() == writes && !engine.quarantined);
    /* round 2: rows all ones or all zeros take the upstream Mono8x8 path
     * (x and width tripled, DST_24_ROT; the model checks the rotation and
     * selects the pattern bit by byte): same pixels as the software path. */
    const uint8_t stripes[8] = {0xff, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0x00};
    struct fb_rect band = {33, 16, 5, 9};
    CHECK(!ops->pattern_rect(ops->ctx, &band, stripes, 0x00112233u, 0x00445566u) && fx_writes() > writes);
    CHECK(!ops->sync(ops->ctx));
    for (int32_t y = 0; y < band.height; y++) for (int32_t x = 0; x < band.width; x++)
        CHECK(rgb24_at(band.x + x, band.y + y, stripes[(band.y + y) & 7] ? 0x112233u : 0x445566u));
    CHECK(rgb24_at(32, 16, 0) && rgb24_at(38, 16, 0) && !engine.quarantined);
    /* no offscreen rows at 24 bpp (the DDX keeps no offscreen pixmaps) */
    uint32_t first = 1;
    CHECK(!ops->offscreen || !ops->offscreen(ops->ctx, &first));
    (void)present_end(&device, &(struct fb_rect){0, 0, 64, 64}, false);
    presenter_unlock();
    CHECK(fx_picture_kept() && !fx_scanout_events());
    record();
    CHECK(logged("[accel] mach64 ready=1 quarantine=0 cpu_ready=1"));
    /* 3D stays 16/32 bpp */
    CHECK(!m64_format_3d(&engine.fb) && m64_format(&engine.fb) && !mach64_mesa_display(42));
    const char *what = "";
    CHECK(!fx_bad(&what));
    if (fx_bad(&what)) fprintf(stderr, "unexpected register access at 24 bpp: %s\n", what);
    stop_engine();
    CHECK(logged("[mach64] ddx LeaveVT result=0 picture=kept") && fx_picture_kept() && leases_released());
    puts("fx-e500vid packed 24 bpp: BIOS mode 118h kept, DDX fills/copies with XModifier 3 and DST_24_ROT, activation, row-uniform patterns upstream, other patterns/offscreen/3D refused, LeaveVT PASS");
}

/* ---- fx-e500cursor: Armada E500 boot 148 (upd13q 42ea8bde8) ----
 * Rage Mobility 1002:4c4d, MEM_CNTL size 11 (8 MiB), CONFIG_CNTL 8 MiB
 * aperture, auxiliary BAR2, firmware mode 118h (1024x768 packed 24 bpp) and
 * VBE TotalMemory 127 x 64 KiB = 8323072 bytes ([dosvm] vbe_map
 * hardware_bytes=8323072, e500-2026-12-06 boot1). ATIPreInit's CursorOffset
 * is 7FFC00h; the pre-fix driver mapped 7EF000h (the VBE total - 1 KiB) and
 * the activation's cursor upload stored 10C00h past that page: kernel page
 * fault in ATIMach64LoadCursorImage, task display-marker. */
static unsigned window_of(const volatile uint8_t *p)
{
    for (unsigned n = 0; n < 8; n++)
        if (p >= window_pool[n] && p < window_pool[n] + sizeof(window_pool[n])) return n;
    return 8;
}
static void e500_setup(void)
{
    setup_chip(0x4c4d, true, 24, 0x64, 11, true);
    device.mode_id = 0x118;
    g_boot.display.vram_bytes = 8323072u;
    memset(window_pool, 0, sizeof(window_pool));
}
static void e500cursor(void)
{
    e500_setup();
    const struct accel_ops *ops = activate();
    if (!ops) dump_log();
    CHECK(ops == &engine.ops && engine.active && !engine.quarantined && engine.cpu_safe);
    struct m64_info info;
    m64_port_info(ddx.port, &info);
    CHECK(info.video_ram_kb == 8192 && info.hw_cursor && info.cursor_offset == 0x7ffc00u);
    /* the leased and mapped page is the one holding the DDX's CursorOffset */
    CHECK(claims[C_CURSOR] >= 0 && resources[claims[C_CURSOR]].start == device.phys + 0x7ff000u);
    unsigned w = window_of(mapped[C_CURSOR]);
    CHECK(w < 8 && fixture_window_phys[w] == device.phys + 0x7ff000u);
    CHECK(window_of((const volatile uint8_t *)info.cursor_image) == w);
    CHECK((const volatile uint8_t *)info.cursor_image == mapped[C_CURSOR] + 0xc00);
    /* the register alias at the aperture tail is off before any store there */
    CHECK(fx_get_reg(FX_BUS_CNTL) & 0x10u /* BUS_APER_REG_DIS */);
    CHECK(ops->capabilities(ops->ctx) == 3u);
    CHECK(logged("[mach64] ddx start result=0 reason=active chip=4c4d class=21 vram=8192K mode=1024x768x24 pitch=3072 kept=1"));
    CHECK(logged("cursor=1@7ffc00"));
    CHECK(logged("cursor_page=7ff000 hw_cursor=1 cursor_refused=0 firmware_vram=8323072"));
    if (!logged("cursor_page=7ff000")) dump_log();
    /* a desktop cursor upload: the 1 KiB image lands at +C00h of that page,
     * nothing else in any window changes */
    static uint8_t before[8][0x10000];
    memcpy(before, window_pool, sizeof(before));
    struct accel_cursor c;
    memset(&c, 0, sizeof(c));
    for (unsigned y = 0; y < 32; y++) { c.image[y] = 0x80000000u >> (y & 31); c.mask[y] = 0xffff0000u; }
    c.foreground = 0xffffff; c.background = 0;
    kmutex_lock(&presenter);
    CHECK(present_begin(&device, &(struct fb_rect){0, 0, 1, 1}));
    CHECK(!ops->cursor_set(ops->ctx, &c) && !ops->cursor_move(ops->ctx, 10, 10) && !ops->cursor_show(ops->ctx, true));
    (void)present_end(&device, &(struct fb_rect){0, 0, 1, 1}, false);
    presenter_unlock();
    CHECK(memcmp(window_pool[w] + 0xc00, before[w] + 0xc00, 1024) != 0);
    CHECK(!memcmp(window_pool[w], before[w], 0xc00));
    for (unsigned n = 0; n < 8; n++) if (n != w && n != 1 /* A0000h */) CHECK(!memcmp(window_pool[n], before[n], sizeof(before[n])));
    /* the resident rows and the 3D heaps stay inside the VBE total */
    CHECK(engine.vram_bytes == 8323072u && engine.cursor_offset == 0x7ff000u);
    CHECK(!engine.cursor || engine.cursor_offset >= engine.vram_bytes);
    CHECK(fx_picture_kept() && !fx_scanout_events());
    stop_engine();
    CHECK(fx_picture_kept() && leases_released());

    /* start cross-check: a glue page that is not the DDX's CursorOffset (the
     * pre-fix rule) is refused before any upload; the port restarts with
     * Option "SWCursor", the desktop keeps the accelerated rectangles. */
    e500_setup(); skew_cursor = true;
    memcpy(before, window_pool, sizeof(before));
    ops = activate();
    skew_cursor = false;
    if (!ops) dump_log();
    CHECK(ops == &engine.ops && engine.active && !engine.quarantined);
    CHECK(logged("[mach64] cursor refused reason=offset ddx_offset=7ffc00"));
    CHECK(logged("hw_cursor=0 cursor_refused=1 firmware_vram=8323072"));
    m64_port_info(ddx.port, &info);
    CHECK(!info.hw_cursor && ops->capabilities(ops->ctx) == 1u);
    for (unsigned n = 0; n < 8; n++) if (n != 1) CHECK(!memcmp(window_pool[n], before[n], sizeof(before[n])));
    /* round 2: the restarted port's aperture base is the reserved, never
     * mapped trap (PROT_NONE here), not a live driver object */
    void *base = 0;
    CHECK(!sv_map(NULL, XDDX_MAP_FRAMEBUFFER, pci_id.bar0, vram, &base));
    CHECK(base && base == trap_window && base != (void *)&engine && aperture_trap_holds(&trap, base));
    CHECK(info.linear_size <= trap_capacity && trap_reserves == 1);
    kmutex_lock(&presenter);
    CHECK(present_begin(&device, &(struct fb_rect){0, 0, 1, 1}));
    CHECK(ops->cursor_set(ops->ctx, &c) == -EOPNOTSUPP && ops->cursor_show(ops->ctx, true) == -EOPNOTSUPP);
    (void)present_end(&device, &(struct fb_rect){0, 0, 1, 1}, false);
    presenter_unlock();
    stop_engine();
    CHECK(fx_picture_kept() && leases_released());

    /* upload guard: an image address outside the mapped page is refused
     * with a record, never stored */
    e500_setup();
    ops = activate();
    CHECK(ops == &engine.ops && ops->capabilities(ops->ctx) == 3u);
    cursor_offset ^= 0x1000u; /* the page the driver believes it mapped no longer holds the image */
    memcpy(before, window_pool, sizeof(before));
    kmutex_lock(&presenter);
    CHECK(present_begin(&device, &(struct fb_rect){0, 0, 1, 1}));
    CHECK(ops->cursor_set(ops->ctx, &c) == -EOPNOTSUPP);
    CHECK(ops->cursor_show(ops->ctx, true) == -EOPNOTSUPP && !ops->cursor_show(ops->ctx, false));
    (void)present_end(&device, &(struct fb_rect){0, 0, 1, 1}, false);
    presenter_unlock();
    cursor_offset ^= 0x1000u;
    CHECK(logged("[mach64] cursor refused reason=offset"));
    CHECK(ops->capabilities(ops->ctx) == 1u);
    for (unsigned n = 0; n < 8; n++) if (n != 1) CHECK(!memcmp(window_pool[n], before[n], sizeof(before[n])));
    stop_engine();
    CHECK(fx_picture_kept() && leases_released());

    /* the same chip at 16 and 32 bpp under the same VBE total */
    for (unsigned bpp = 16; bpp <= 32; bpp += 16) {
        setup_chip(0x4c4d, true, bpp, 0x64, 11, true);
        g_boot.display.vram_bytes = 8323072u;
        ops = activate();
        m64_port_info(ddx.port, &info);
        CHECK(ops && info.cursor_offset == 0x7ffc00u && claims[C_CURSOR] >= 0 &&
              resources[claims[C_CURSOR]].start == device.phys + 0x7ff000u &&
              (const volatile uint8_t *)info.cursor_image == mapped[C_CURSOR] + 0xc00 && ops->capabilities(ops->ctx) == 3u);
        stop_engine();
    }
    puts("fx-e500cursor: E500 VBE 8323072 / MEM_CNTL 8 MiB at 24 bpp: cursor page 7FF000h = ATIPreInit's CursorOffset, upload in the page, "
         "BUS_APER_REG_DIS, heaps under the VBE total; skewed page refused at start (SWCursor restart); upload guard; 16/32 bpp PASS");
}

/* ---- every refusal leaves the firmware picture and the software renderer ---- */
static void fallbacks(void)
{
    /* a previous attempt's marker: nothing is touched */
    setup(); marker_size = 11;
    CHECK(display_driver_bind(&device) == &mach64_driver);
    CHECK(attempt_begin(&test_vfs) && blocked && !strcmp(reason, "previous_attempt") && !claimed && !fx_accesses());
    setup(); marker_error = 1; CHECK(display_driver_bind(&device) == &mach64_driver);
    CHECK(attempt_begin(&test_vfs) && !start(&device, &test_vfs) && !claimed && !fx_accesses());
    setup(); marker_error = 5; CHECK(display_driver_bind(&device) == &mach64_driver);
    CHECK(attempt_begin(&test_vfs) && !claimed);
    /* leases refused or unmappable */
    setup(); refused_owner_range = "registers";
    CHECK(!activate() && logged("[mach64] fallback=firmware reason=lease_refused picture=untouched") && leases_released() && !fx_accesses());
    setup(); refused_owner_range = "io";
    CHECK(!activate() && logged("reason=lease_refused picture=untouched") && leases_released() && !fx_accesses());
    setup(); mapping_failed = true;
    CHECK(display_driver_bind(&device) == &mach64_driver);
    CHECK(!attempt_begin(&test_vfs));
    CHECK(!start(&device, &test_vfs));
    if (!logged("reason=lease_refused")) dump_log();
    CHECK(leases_released() && !fx_accesses());
    /* not this chip behind the page: read-only, refused */
    setup(); fx_set_reg(FX_CONFIG_CHIP_ID, 0x5245);
    CHECK(!activate() && logged("reason=chip_id_mismatch picture=untouched") && leases_released() && !fx_writes());
    /* the firmware scanout is not the presenter's frame: the DDX never runs */
    setup(); fx_set_reg(FX_CRTC_OFF_PITCH, (2048u / 2 / 8) << 22 | 1);
    CHECK(!activate() && logged("reason=firmware_pitch_mismatch picture=untouched") && !fx_writes() && leases_released());
    setup(); fx_set_reg(FX_CRTC_GEN_CNTL, (fx_get_reg(FX_CRTC_GEN_CNTL) & ~0x700u) | 0x300u); /* 5-5-5 */
    CHECK(!activate() && logged("reason=firmware_depth_mismatch") && !fx_writes() && leases_released());
    setup(); fx_set_reg(FX_CRTC_GEN_CNTL, fx_get_reg(FX_CRTC_GEN_CNTL) & ~0x01000000u); /* VGA CRTC */
    CHECK(!activate() && logged("reason=firmware_vga_mode") && !fx_writes() && leases_released());
    /* memory smaller than the frame */
    setup(); fx_set_reg(FX_MEM_CNTL, 1); /* 1 MiB */
    CHECK(!activate() && logged("reason=lease_refused picture=untouched") && leases_released());
    /* fx-followups7 (e500cursor L2): the cursor page is refused and the trap's own reservation fails
     * (crowded MMIO region, the module holds none yet): the DDX is lost, and the start record and the
     * fallback name the trap, not a bare -ENOMEM. The trap held by this load is set aside meanwhile. */
    setup(); refused_owner_range = "cursor";
    struct aperture_trap held_trap = trap; trap = (struct aperture_trap){0}; trap_fail = true;
    const struct accel_ops *lost = activate();
    CHECK(!lost && logged("[mach64] ddx start result=-19 reason=aperture_trap_enomem") && logged("trap_refused=8388608") &&
          logged("[mach64] fallback=firmware reason=aperture_trap_enomem") && leases_released());
    trap_fail = false; trap = held_trap;
    /* no free page for the cursor image: SWCursor, rectangles only */
    setup(); refused_owner_range = "cursor";
    const struct accel_ops *ops = activate();
    CHECK(ops && ops->capabilities(ops->ctx) == 1u && claims[C_CURSOR] < 0 && fx_picture_kept());
    void *base = 0;   /* fx-e500cursor round 2: the never-mapped trap, reused across starts */
    CHECK(!sv_map(NULL, XDDX_MAP_FRAMEBUFFER, pci_id.bar0, vram, &base) && base == trap_window && trap_reserves == 1);
    CHECK(sv_map(NULL, XDDX_MAP_FRAMEBUFFER, pci_id.bar0, trap_capacity + PAGE_SIZE, &base) == -ENOMEM || trap_capacity >= 0x1000000u);
    stop_engine(); CHECK(leases_released());
    /* the engine stops answering during the activation: quarantined, the
     * picture is still the firmware's, a rejecting guard stays */
    setup(); fx_hang(true);
    ops = activate();
    if (ops || !engine.quarantined) dump_log();
    CHECK(!ops && engine.quarantined && !engine.cpu_safe && blocked);
    CHECK(logged("[mach64] ddx start result=-110 reason=engine_timeout"));
    CHECK(logged("[mach64] fallback=firmware reason=engine_timeout picture=kept"));
    CHECK(fx_picture_kept() && !fx_scanout_events());
    /* fbdev's guard after the failed start: rejecting while the engine is
     * busy, released once the status registers prove it idle */
    CHECK(fallback() == &engine.ops);
    fx_hang(false);
    CHECK(fallback() == 0);
    CHECK(!eligible(&device));
    puts("fallbacks: marker, lease, mapping, chip id, firmware-mode, memory, cursor-page refusals; engine hang PASS");
}

/* ---- the video BIOS image, chip quirks, the 3D gate ---- */
static void variants(void)
{
    /* an option ROM of another vendor (or none) is not given to the driver */
    setup(); good_bios(0x10de, 3);
    CHECK(activate() && logged("bios=0/not_ati_display refclk=14318kHz"));
    stop_engine();
    setup(); fx_set_reg(FX_SCRATCH_REG1, 0x10); /* the BIOS says it lives at C8000h */
    CHECK(activate() && logged("bios=0/not_at_c0000 refclk=14318kHz"));
    stop_engine();
    setup(); memset(bios_image, 0, sizeof(bios_image));
    CHECK(activate() && logged("bios=0/no_signature refclk=14318kHz"));
    stop_engine();
    /* LT Pro on its panel */
    setup_chip(0x4c42, true, 16, 0x64, 11, true);
    CHECK(activate() && logged("chip=4c42 class=19") && fx_picture_kept() && !fx_scanout_events());
    stop_engine(); CHECK(fx_picture_kept() && leases_released());
    /* Rage XL on a CRT at 32 bpp */
    setup_chip(0x4752, false, 32, 0x64, 11, true);
    CHECK(activate() && logged("chip=4752 class=20") && logged("panel=-1") && fx_picture_kept());
    CHECK(mach64_mesa_display(42) == &engine);
    stop_engine();
    /* 264VT-B without BAR2: the register page is the aperture tail */
    setup_chip(0x5654, false, 16, 0x01, 3, false);
    const struct accel_ops *ops = activate();
    if (!ops) dump_log();
    CHECK(ops && logged("chip=5654 class=11 vram=2048K") && logged("mmio=e07ff000") && fx_picture_kept() && !fx_scanout_events());
    CHECK(claims[C_CURSOR] >= 0 && resources[claims[C_CURSOR]].start == device.phys + 0x1ff000u);
    /* no DRI before the 3D Rage Pro (upstream ATIScreenInit) */
    CHECK(!mach64_mesa_display(42));
    stop_engine(); CHECK(leases_released());
    /* 3D Rage IIc: 2D only */
    setup_chip(0x4756, false, 16, 0x00, 3, true);
    CHECK(activate() && logged("chip=4756 class=17") && !mach64_mesa_display(42));
    stop_engine();
    puts("variants: video BIOS image refusals, LT Pro, Rage XL, tail-MMIO 264VT-B, Rage IIc, 3D gate PASS");
}

/* ---- application and DOS modes (the display service's provider) ---- */
static void provider(void)
{
    setup();
    CHECK(display_driver_bind(&device) == &mach64_driver);
    struct fb_device desktop_frame=device;
    device.size = 8u << 20; /* fbdev's whole-aperture lease while the desktop is away */
    resources[0].end = device.phys + device.size; reservation = resources[0];
    CHECK(mode_adapter(&pci));
    CHECK(supported(&device, 0x101) && supported(&device, 0x111) && supported(&device, 0x114));
    CHECK(!supported(&device, 0x103)); /* 800x600x8: 800-byte pitch is not a 64-byte multiple */
    CHECK(!supported(&device, 0x118));
    CHECK(!prepare(&device, 0x111));
    resources[0].state = RS_QUIESCING; /* fbdev_change_begin borrowed it */
    CHECK(!provider_begin(0x111));
    if (!logged("phase=enter mode=111 640x480x16 result=0")) dump_log();
    CHECK(logged("[display] native_mach64 phase=enter mode=111 640x480x16 result=0 panel=4 stretch=1"));
    CHECK(fx_panel_stretched() && !fx_picture_kept());
    CHECK(fx_get_reg(FX_CRTC_OFF_PITCH) >> 22 == 80);
    uint8_t bytes[4] = {1, 2, 3, 4};
    CHECK(!provider_write(1280, bytes, 4) && !memcmp(fx_vram() + 1280, bytes, 4));
    struct display_lfb lfb;
    CHECK(!provider_lfb(&lfb) && lfb.width == 640 && lfb.pitch == 1280 && lfb.bpp == 16 && lfb.physical == device.phys);
    struct fb_device seam;
    CHECK(!provider_publish(&seam));
    device=seam;device.handle=0;device.generation=91;
    resources[0].generation=91;resources[0].state=RS_QUIESCING;
    resources[0].end=device.phys+(8u<<20);reservation=resources[0];
    CHECK(!provider_set_mode(0x114) && !provider_publish(&seam) && seam.width==800);
    device=seam;device.handle=0;device.generation=92;
    resources[0].generation=92;resources[0].state=RS_QUIESCING;
    resources[0].end=device.phys+(8u<<20);reservation=resources[0];
    CHECK(!provider_set_mode(0x111));
    puts("PASS fx-modeseam Mach64 published lease: current stopped generations, 640 -> 800 -> 640, original desktop restored only at end");
    /* the application switches to 640x480x8 */
    CHECK(!provider_set_mode(0x101));
    CHECK(logged("phase=enter mode=101 640x480x8 result=0"));
    CHECK(fx_get_reg(FX_CRTC_OFF_PITCH) >> 22 == 80);
    CHECK(provider_set_mode(0x103) == -EOPNOTSUPP);
    /* end: LeaveVT gives the firmware's mode, panel and DAC back */
    CHECK(!provider_end());
    if (!logged("phase=restore result=0 picture=restored")) dump_log();
    CHECK(logged("[display] native_mach64 phase=restore result=0 picture=restored"));
    CHECK(fx_picture_kept() && leases_released());
    provider_complete(true);
    /* the shell's next driver start keeps that picture */
    device=desktop_frame; /* the common transaction commits the saved desktop */
    device.generation=++resources[0].generation;
    resources[0].state = RS_ACTIVE; device.size = 2048 * 768; resources[0].end = device.phys + device.size;
    reservation = resources[0];
    fx_clear_events(); line_count = 0; accel_initializing = true; acceleration = 0;
    CHECK(activate() == &engine.ops && fx_picture_kept() && !fx_scanout_events());
    stop_engine();
    /* begin refused before the scanout changed: the firmware path decides */
    setup(); CHECK(display_driver_bind(&device) == &mach64_driver);
    device.size = 8u << 20; resources[0].end = device.phys + device.size; reservation = resources[0];
    CHECK(!prepare(&device, 0x111)); resources[0].state = RS_QUIESCING;
    fx_set_reg(FX_CONFIG_CHIP_ID, 0x5245);
    CHECK(provider_begin(0x111) == -EOPNOTSUPP && fx_picture_kept() && !strikes);
    CHECK(!provider_end() && leases_released());
    /* the 88800GX (6-bit DAC) keeps the firmware VBE path */
    setup_chip(0x4758, false, 16, 0x64, 3, true);
    CHECK(!supported(&device, 0x101));
    puts("provider: legacy modes, panel stretch, set_mode, LFB, restore of the firmware mode, refusals PASS");
}

/* ---- fx-m64true: the native 32 bpp desktop on the Armada E500 ----
 * Rage Mobility 1002:4c4d, 8 MiB, 1024x768 panel, firmware mode 118h
 * (packed 24 bpp) and the VBE BIOS's list of upd13r boot 152 (no 32 bpp
 * mode). The display service's change is modelled as in provider(): the
 * engine stopped, fbdev's frame lease quiescing, then the commit. */
static void e500_inventory(void)
{
    static const struct ciuki_boot_display_mode list[] = {
        {0x100, 640, 400, 8, 640, 1, 0},    {0x101, 640, 480, 8, 640, 1, 0},   {0x110, 640, 480, 16, 1280, 1, 5},
        {0x111, 640, 480, 16, 1280, 1, 6},  {0x112, 640, 480, 24, 1920, 1, 0}, {0x103, 800, 600, 8, 800, 1, 0},
        {0x113, 800, 600, 16, 1600, 1, 5},  {0x114, 800, 600, 16, 1600, 1, 6}, {0x115, 800, 600, 24, 2400, 1, 0},
        {0x105, 1024, 768, 8, 1024, 1, 0},  {0x116, 1024, 768, 16, 2048, 1, 5}, {0x117, 1024, 768, 16, 2048, 1, 6},
        {0x118, 1024, 768, 24, 3072, 1, 0}, {0x10d, 320, 200, 16, 640, 1, 5}, {0x10e, 320, 200, 16, 640, 1, 6},
        {0x10f, 320, 200, 24, 960, 1, 0}};
    g_boot.display.mode_count = ARRAY_SIZE(list);
    memcpy(g_boot.display.modes, list, sizeof(list));
    g_boot.fb_width = 1024; g_boot.fb_height = 768;
    desktops_built = false; desktop_count = 0; desktop_in_force = -1; desktop_suspended = false; desktop_reference = false;
}
/* fbdev's commit of the frame the native set returned: a new lease and generation. */
static void commit_frame(const struct fb_device *next, gen_t generation)
{
    device = *next;
    device.mapped = fx_vram(); device.present = true; device.handle = 0; device.generation = generation;
    resources[0] = (struct resource){.type = RES_MMIO, .start = device.phys, .end = device.phys + device.size,
        .owner = "fbdev", .generation = generation, .state = RS_ACTIVE};
    reservation = resources[0];
    line_count = 0; accel_initializing = true; acceleration = 0; marker_writes = 0;
}
static uint32_t pixel32(unsigned x, unsigned y) { uint32_t v; memcpy(&v, fx_vram() + y * 4096u + x * 4u, 4); return v; }
static void m64true(void)
{
    e500_setup();
    e500_inventory();
    CHECK(display_driver_bind(&device) == &mach64_driver);
    /* Display Properties: 16 and 24 bpp stay the BIOS's, 32 bpp at every
     * size the BIOS lists is the DDX's own; the default is 1024x768x32. */
    struct display_native_desktop list[DISPLAY_NATIVE_DESKTOP_MAX];
    uint16_t preferred = 0;
    unsigned n = modes.desktop_modes(list, DISPLAY_NATIVE_DESKTOP_MAX, &preferred);
    CHECK(n == 3);   /* 640x400 and 320x200 are no desktop sizes */
    CHECK(list[0].id == 0x7c00 && list[0].width == 640 && list[0].height == 480 && list[0].bpp == 32 && list[0].pitch == 2560 &&
          list[0].fallback == 0x111);
    CHECK(list[1].id == 0x7c01 && list[1].width == 800 && list[1].bpp == 32 && list[1].pitch == 3200 && list[1].fallback == 0x114);
    CHECK(list[2].id == 0x7c02 && list[2].width == 1024 && list[2].height == 768 && list[2].bpp == 32 && list[2].pitch == 4096 &&
          list[2].fallback == 0x117);
    CHECK(preferred == 0x7c02);
    for (unsigned i = 0; i < n; i++) CHECK(list[i].bpp == 32);   /* every 16 bpp size has a VBE mode */
    /* boot: the engine starts on the firmware's packed 24 bpp mode, kept */
    CHECK(activate() == &engine.ops && logged("mode=1024x768x24 pitch=3072 kept=1") && logged("method=firmware"));
    stop_engine();
    CHECK(fx_picture_kept() && leases_released());
    /* the change: fbdev's frame lease quiesces, the DDX sets 1024x768x32 */
    resources[0].state = RS_QUIESCING;
    line_count = 0; fx_clear_events();
    struct fb_device next;
    CHECK(!modes.desktop_set(0x7c02, &next));
    if (!logged("[mach64] desktop mode=1024x768x32 id=7c02 method=native result=0 check=pass")) dump_log();
    CHECK(logged("[mach64] desktop mode=1024x768x32 id=7c02 method=native result=0 check=pass panel=4 1024x768 stretch=0"));
    CHECK(logged("leave=0 lcd=3/3"));   /* round 3 (F1): panel and CRT lit as the firmware had them */
    CHECK(next.width == 1024 && next.height == 768 && next.bpp == 32 && next.pitch == 4096 && next.size == 4096u * 768 &&
          next.phys == 0xe0000000u && next.red_pos == 16 && next.green_pos == 8 && !next.blue_pos && next.red_size == 8);
    CHECK((fx_get_reg(FX_CRTC_GEN_CNTL) & 0x700u) == 0x600u && fx_get_reg(FX_CRTC_OFF_PITCH) >> 22 == 128);
    CHECK(!fx_picture_kept() && fx_scanout_events() && leases_released() && desktop_native());
    /* the commit; the engine starts on the native mode: draws, cursor */
    commit_frame(&next, 43);
    const struct accel_ops *ops = activate();
    if (!ops) dump_log();
    CHECK(ops == &engine.ops && engine.active && !engine.quarantined);
    CHECK(logged("[mach64] ddx start result=0 reason=active chip=4c4d class=21 vram=8192K mode=1024x768x32 pitch=4096 kept=0"));
    CHECK(logged("method=native") && logged("hw_cursor=1 cursor_refused=0"));
    CHECK((ops->capabilities(ops->ctx) & 3u) == 3u);
    kmutex_lock(&presenter);
    CHECK(present_begin(&device, &(struct fb_rect){0, 0, 64, 64}));
    struct fb_rect r = {5, 3, 7, 2};
    CHECK(!ops->fill_rect(ops->ctx, &r, 0x00a1b2c3u));
    CHECK(!ops->copy_rect(ops->ctx, &r, 21, 10));
    CHECK(!ops->sync(ops->ctx));
    for (unsigned y = 0; y < 2; y++) for (unsigned x = 0; x < 7; x++)
        CHECK(pixel32(5 + x, 3 + y) == 0xa1b2c3u && pixel32(21 + x, 10 + y) == 0xa1b2c3u);
    CHECK(pixel32(4, 3) == 0 && pixel32(12, 3) == 0);
    struct accel_cursor arrow = {0};
    for (unsigned y = 0; y < 16; y++) { arrow.mask[y] = 0xffff0000u; arrow.image[y] = 0xff000000u; }
    arrow.foreground = 0x00ffffffu;
    CHECK(!ops->cursor_set(ops->ctx, &arrow) && !ops->cursor_move(ops->ctx, 512, 384) && !ops->cursor_show(ops->ctx, true));
    CHECK(!ops->cursor_show(ops->ctx, false));
    (void)present_end(&device, &(struct fb_rect){0, 0, 64, 64}, false);
    presenter_unlock();
    /* 3D: the Mesa mach64 driver renders 32 bpp; the owner is offered */
    CHECK(m64_format_3d(&engine.fb) && mach64_mesa_display(43) == &engine);
    /* the engine's stop keeps the native mode (its LeaveVT is the desktop's leave) */
    stop_engine();
    CHECK(logged("[mach64] ddx LeaveVT result=0 picture=application") || logged("ddx LeaveVT result=0"));
    CHECK((fx_get_reg(FX_CRTC_GEN_CNTL) & 0x700u) == 0x600u && desktop_native());
    /* DOS full screen through the video BIOS: the BIOS's own mode first */
    resources[0].state = RS_QUIESCING; line_count = 0;
    CHECK(!modes.desktop_leave());
    if (!logged("why=firmware result=0 picture=restored")) dump_log();
    CHECK(logged("[mach64] desktop leave mode=1024x768x32 why=firmware result=0 picture=restored"));
    CHECK(fx_picture_kept() && leases_released() && desktop_in_force < 0);
    CHECK(!modes.desktop_leave());   /* nothing in force: nothing to do */
    /* ... the return: the native set again, same frame */
    line_count = 0;
    CHECK(!modes.desktop_set(0x7c02, &next) && (fx_get_reg(FX_CRTC_GEN_CNTL) & 0x700u) == 0x600u);
    commit_frame(&next, 44);
    CHECK(activate() == &engine.ops && logged("mode=1024x768x32 pitch=4096 kept=0") && logged("method=native"));
    stop_engine();
    /* a DOS mode of this provider (640x480x16 legacy VBE): the desktop
     * leaves for the firmware state, the DOS mode is set, the end sets
     * the desktop again */
    device.size = 4096u * 768; resources[0].state = RS_QUIESCING; line_count = 0;
    CHECK(mode_adapter(&pci) && supported(&device, 0x111));
    CHECK(!prepare(&device, 0x111));
    int begun = provider_begin(0x111);
    if (begun) { fprintf(stderr, "  provider_begin=%d\n", begun); dump_log(); }
    CHECK(!begun);
    CHECK(logged("why=application result=0 picture=restored") && logged("phase=enter mode=111 640x480x16 result=0 panel=4 stretch=1"));
    CHECK(fx_get_reg(FX_CRTC_OFF_PITCH) >> 22 == 80 && desktop_in_force == 2 && desktop_suspended);
    CHECK(!provider_end());
    if (!logged("phase=restore result=0 picture=native")) dump_log();
    CHECK(logged("[display] native_mach64 phase=restore result=0 picture=native"));
    CHECK((fx_get_reg(FX_CRTC_GEN_CNTL) & 0x700u) == 0x600u && fx_get_reg(FX_CRTC_OFF_PITCH) >> 22 == 128 && desktop_native());
    provider_complete(true);
    CHECK(leases_released());
    /* 800x600x32 from the native desktop: through the firmware state, panel expansion */
    line_count = 0;
    CHECK(!modes.desktop_set(0x7c01, &next) && next.width == 800 && next.pitch == 3200);
    CHECK(logged("why=switch result=0 picture=restored"));
    CHECK(logged("[mach64] desktop mode=800x600x32 id=7c01 method=native result=0 check=pass panel=4 1024x768 stretch=1"));
    CHECK(fx_panel_stretched() && fx_get_reg(FX_CRTC_OFF_PITCH) >> 22 == 100);
    CHECK(!modes.desktop_leave() && fx_picture_kept());
    /* the functional check: a CRTC scanning out another pitch strikes the
     * mode, LeaveVT gives the firmware's picture back, the default turns
     * to the BIOS's 16 bpp mode */
    line_count = 0; skew_scanout_pitch = true;
    CHECK(modes.desktop_set(0x7c02, &next) == -EIO);
    skew_scanout_pitch = false;
    if (!logged("result=-5 check=pitch")) dump_log();
    CHECK(logged("[mach64] desktop mode=1024x768x32 id=7c02 method=native result=-5 check=pitch"));
    CHECK(fx_picture_kept() && leases_released() && desktop_in_force < 0 && !engine.quarantined);
    n = modes.desktop_modes(list, DISPLAY_NATIVE_DESKTOP_MAX, &preferred);
    CHECK(n == 2 && preferred == 0x117);
    for (unsigned i = 0; i < n; i++) CHECK(list[i].id != 0x7c02);
    CHECK(modes.desktop_set(0x7c02, &next) == -EOPNOTSUPP && fx_picture_kept());   /* struck for the boot */
    /* round 3 (F1): the CRTC reads back right but the set left the panel
     * dark: the panel check strikes the mode as well */
    line_count = 0; dark_panel = true;
    CHECK(modes.desktop_set(0x7c01, &next) == -EIO);
    dark_panel = false;
    if (!logged("result=-5 check=panel_off")) dump_log();
    CHECK(logged("[mach64] desktop mode=800x600x32 id=7c01 method=native result=-5 check=panel_off panel=4 1024x768 stretch=1"));
    CHECK(logged("lcd=3/1"));   /* the firmware lit panel and CRT; after the set only the CRT */
    CHECK(fx_picture_kept() && leases_released() && desktop_in_force < 0 && !engine.quarantined);
    n = modes.desktop_modes(list, DISPLAY_NATIVE_DESKTOP_MAX, &preferred);
    CHECK(n == 1 && list[0].id == 0x7c00 && preferred == 0x117);
    /* ... and a panel left unstretched below its size (a mistimed picture) */
    line_count = 0; unstretched_panel = true;
    CHECK(modes.desktop_set(0x7c00, &next) == -EIO);
    unstretched_panel = false;
    if (!logged("result=-5 check=panel_stretch")) dump_log();
    CHECK(logged("[mach64] desktop mode=640x480x32 id=7c00 method=native result=-5 check=panel_stretch"));
    CHECK(fx_picture_kept() && desktop_in_force < 0 && !engine.quarantined);
    CHECK(!modes.desktop_modes(list, DISPLAY_NATIVE_DESKTOP_MAX, &preferred) && preferred == 0x117);
    /* a new boot (a new inventory): a refusal before any write is no strike
     * (chip id not this function's) */
    e500_inventory();
    CHECK(modes.desktop_modes(list, DISPLAY_NATIVE_DESKTOP_MAX, &preferred) == 3 && preferred == 0x7c02);
    fx_set_reg(FX_CONFIG_CHIP_ID, 0x5245);
    CHECK(modes.desktop_set(0x7c01, &next) == -EOPNOTSUPP && fx_picture_kept());
    CHECK(modes.desktop_modes(list, DISPLAY_NATIVE_DESKTOP_MAX, &preferred) == 3);
    const char *what = "";
    CHECK(!fx_bad(&what));
    if (fx_bad(&what)) fprintf(stderr, "unexpected register access (m64true): %s\n", what);
    puts("fx-m64true E500: inventory (32 bpp native, 16/24 BIOS), default 1024x768x32, native set by the DDX, engine draws "
         "and cursor at 32 bpp, 3D owner offered, LeaveVT restores the BIOS mode, DOS lease round trip, panel stretch, "
         "functional-check strike with the 16 bpp default, panel check (dark, unstretched) strikes PASS");
}

/* fx-kmod K2: MACH64.CKM. The stub is nominated from the manifest alone; the fake load binds the real
 * provider; start works on the fake chip; the unload query refuses during a DOS full screen; stop leaves
 * no claim or alias; exit returns the windows (registers, VGA, cursor; later the DOS full-screen window)
 * once; a reload works. */
static const struct kfam_meta metas[] = {KFAM_META(mach64_driver)};
static void module_lifecycle(void)
{
    display_driver_unbind(); setup(); linear_window = 0;   /* a fresh load */
    window_releases = owner3d_releases = mesa_releases = 0; window_released_bytes = 0; kfam_enters = kfam_leaves = 0;
    kfam_declarations(&ckm_module, 0, &metas[0]);
    const struct display_driver *stub = kfam_nominate(&device);
    CHECK(stub && display_driver_is_stub(stub) && !stub->probe && !stub->start && stub->match_count == 34);
    CHECK(!strcmp(stub->id, "mach64") && !kfam_enters && !claimed && !windows_reserved && !fx_scanout_events());
    const struct accel_ops *ops = activate();
    CHECK(ops == &engine.ops && engine.active && claimed >= 4 && windows_reserved == 3);
    unsigned joins_before = joins3d;
    mach64_module_exit();
    CHECK(!window_releases && owner3d_releases == 1 && mesa_releases == 1);   /* a live binding: no window released */
    CHECK(joins3d == joins_before + 1);   /* the 3D worker joined first, even with the binding live */
    stop_engine();
    CHECK(leases_released() && released == claimed && !acquired);
    mach64_module_exit();
    CHECK(window_releases == 3 && window_released_bytes == 2 * PAGE_SIZE + 0x10000u);
    CHECK(!trap_window && !trap.window && trap_releases == trap_reserves);   /* fx-e500cursor round 2: the trap goes back too */
    for (unsigned i = 0; i < NCLAIMS; i++) CHECK(!windows[i]);
    mach64_module_exit(); CHECK(window_releases == 3);                         /* nothing left to give back */
    line_count = 0; marker_writes = 0; accel_initializing = true; windows_reserved = 0;   /* reload */
    ops = activate();
    CHECK(ops == &engine.ops && windows_reserved == 3 && fx_picture_kept() && !fx_scanout_events());
    stop_engine(); CHECK(leases_released());
    mach64_module_exit(); CHECK(window_releases == 6);
    /* a DOS full screen: the query refuses; its window goes back with the module */
    device.size = 8u << 20; resources[0].end = device.phys + device.size; reservation = resources[0];
    CHECK(display_driver_bind(&device) == &mach64_driver && mode_adapter(&pci));
    CHECK(!prepare(&device, 0x111)); resources[0].state = RS_QUIESCING;
    CHECK(!provider_begin(0x111));
    kfam_fullscreen = 1; CHECK(!strcmp(kfam_query(), "busy_fullscreen"));
    mach64_module_exit(); CHECK(window_releases == 6);                         /* the full screen keeps its window */
    CHECK(!provider_end()); kfam_fullscreen = 0; CHECK(!kfam_query() && leases_released());
    provider_complete(true);
    mach64_module_exit();
    /* the mode session reserved the VGA window and the register page of its own start besides the full-screen window */
    CHECK(window_releases == 9 && window_released_bytes == 2 * (2 * PAGE_SIZE + 0x10000u) + PAGE_SIZE + 0x10000u + DOS_VBE_LEGACY_BYTES);
    display_driver_unbind(); CHECK(!display_driver_bound());
    resources[0].state = RS_ACTIVE; device.size = 2048 * 768; resources[0].end = device.phys + device.size; reservation = resources[0];
    CHECK(display_driver_bind(&device) == &mach64_driver && kfam_enters == kfam_leaves);
    puts("module: stub nomination, bind, start, busy_fullscreen, stop, exit windows, reload PASS");
}
/* fx-gpuedges E3: a resident claim the registry no longer holds valid (quarantined after a fault) is not
 * live; its rows now leave the DDX's record (m64ddx_resident_rows(0,0), ddx.resident_first/end) on
 * resident_release's non-live branch too, as upstream empties the off-screen manager on disable
 * (xorg-server 1.7.7 exa/exa_offscreen.c ExaOffscreenSwapOut/ExaOffscreenFini); the claim stays
 * quarantined and is never planned again. The fixture then forgets the retained claim and stops. */
static void quarantined_resident(void)
{
    setup();
    const struct accel_ops *ops = activate();
    CHECK(ops == &engine.ops && ops->offscreen && ops->resident_release);
    if (!ops) return;
    uint32_t first = 0, end = ops->offscreen(ops->ctx, &first);
    CHECK(end > first && ddx.resident_first == first && ddx.resident_end == end);
    const int claim = resident.claim;
    CHECK(claim >= 0 && !registry_quarantine(claim, resident.generation));   /* the registry withdrew the band */
    engine.cpu_safe = false;                                                  /* no idle proof after the fault */
    CHECK(ops->resident_release(ops->ctx) == -EIO);
    CHECK(!ddx.resident_first && !ddx.resident_end);                         /* before: the stale rows stayed */
    CHECK(resources[claim].state == RS_QUARANTINED && resident.claim == claim);
    engine.cpu_safe = true;
    CHECK(!ops->offscreen(ops->ctx, &first) && !first && !ddx.resident_end);
    resident = (struct resident_heap){0};
    stop_engine();
    printf("fx-gpuedges E3 mach64: a quarantined resident claim leaves the DDX rows (0,0) and stays retained %s\n",
           failures ? "FAIL" : "PASS");
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    kfam_load(&ckm_module, metas, 1, NULL, 0);
    selection();
    lifecycle();
    if (getenv("MACH64_ONLY_LIFECYCLE")) return failures != 0;
    packed24();
    e500cursor();
    fallbacks();
    variants();
    provider();
    m64true();
    quarantined_resident();
    module_lifecycle();
    if (ddx.port) m64ddx_close(&ddx);
    const char *what = "";
    CHECK(!fx_bad(&what));
    if (fx_bad(&what)) fprintf(stderr, "unexpected register access: %s\n", what);
    fx_chip_free();
    printf("Mach64 kernel driver fixture: %s (%u failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}
