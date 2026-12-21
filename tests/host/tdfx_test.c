/* fx-gap61 (tdfxddx): the production tdfx display driver (driver.c, ddx.c)
 * on the X.Org DDX port, against the register model of tdfx_ddx_model.h:
 * identity, the resource leases and their release, the activation (marker,
 * start under fbdev_accel_probe, refusals, failures and their fall-back to
 * the firmware path), the 2D operations, the cursor, DPMS, the command FIFO
 * hand-over to the 3D owner, stop (LeaveVT) and the mode provider's
 * application-mode transaction. fx-tdfxall: the Voodoo4 identity 0007 and
 * Voodoo5 boards with two and four VSA-100 dies (the model's slave
 * configuration spaces): the read-only topology proof, every refusal it
 * makes, and the master-die-only activation. No guest, no image.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/display.h>
#include <ciuki/swdib.h>
#include <ciuki/dos_video_modes.h>
#include "../../src/kernel/drivers/video/tdfx/engine.h"
#include "../../src/kernel/drivers/video/tdfx/ddx.h"
#include "../../src/kernel/drivers/video/tdfx/tdfx3d.h"
#include "../../src/kernel/drivers/video/tdfx/mesa_owner.h"
#include "../../src/kernel/fs/vfs.h"
#include "tdfx_ddx_model.h"
#include "../../src/kernel/drivers/video/tdfx/module.c"
#include "kmod_family_fixture.h"
#include "folder_fixture.h" /* fx-folderids: layout fact + expected folder paths, both layouts */

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__, scenario, #c); exit(1); } } while (0)
static const char *scenario = "";
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
static struct chip chip;
static struct fb_device fb;
static struct pci_func pci[6];
static unsigned functions = 1;
#define NRES 16
static struct resource resources[NRES];
static struct fat_volume volume;
static struct vfs vfs;
static size_t marker_durable, marker_pending;
static unsigned marker_writes, probes, klogs;
static bool fail_claim_top, fail_map_regs, in_probe;
static char last_klog[512], board_klog[512], start_klog[512];
static unsigned board_klogs;
static uint32_t other_config[64]; /* a separate VSA-100 adapter at another device */
static uint8_t linear_token[16];
/* fx-integfix11: the BAR0 register window is reserved whole (TDFX_MMIO_BYTES),
 * as the kernel's window is, so no other object lies inside the range the
 * shared X server treats as register memory (tdfx_ddx_model.h CHIP_REGWIN_*).
 * Its first page is accessible, as the 64-byte stand-in was. */
static uint8_t *regwin_window(void)
{
    static uint8_t *window;
    if (!window) {
        void *m = mmap(NULL, TDFX_MMIO_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (m == MAP_FAILED || mprotect(m, CHIP_REGWIN_SHADOW, PROT_READ | PROT_WRITE)) abort();
        window = m;
    }
    return window;
}
static uint8_t slave_windows[3][TDFX_MMIO_BYTES + 4096u];
static uint8_t slave_fb_windows[3][16];
static unsigned slave_fb_reserves;
static unsigned slave_reserves, config_writes, fail_config_write, fail_config_offset;
static bool fail_slave_claim, fail_slave_map, fail_config_persistent;
/* fx-tdfxfin Part 13: board_release's first store on a slave (decode off)
 * fails its verification (finding 2); the activation probe fails. */
static bool fail_decode_off, fail_accel_probe;
static struct tdfx_engine *mesa_engine;
static bool mesa_held, hang_mesa;
static uint32_t mesa_first;
static struct tdfx_layout layout;

/* ---- kernel services the driver uses ---- */
unsigned pci_count(void) { return functions; }
const struct pci_func *pci_get(unsigned i) { return i < functions ? &pci[i] : 0; }
const struct resource *registry_get(unsigned i) { return i < NRES ? &resources[i] : 0; }
bool registry_valid(int h, gen_t g) { return h >= 0 && h < NRES && resources[h].generation == g && resources[h].state == RS_ACTIVE; }
int registry_claim(enum res_type t, uint32_t s, uint32_t end, const char *owner, bool share)
{
    CHECK(!share && s < end && owner);
    if (fail_claim_top && t == RES_MMIO && s == CHIP_BAR1 + layout.fifo) return -EBUSY;
    if (fail_slave_claim && t == RES_MMIO && s == CHIP_BAR0 + (32u << 20)) return -EBUSY;
    for (unsigned i = 0; i < NRES; i++)
        if (resources[i].owner && resources[i].state != RS_RELEASED && resources[i].type == t &&
            resources[i].start < end && resources[i].end > s) return -EBUSY;
    for (unsigned i = 1; i < NRES; i++) if (!resources[i].owner || resources[i].state == RS_RELEASED) {
        resources[i] = (struct resource){.type = t, .start = s, .end = end, .owner = owner, .state = RS_CLAIMED,
                                         .generation = resources[i].generation + 100 + i};
        return (int)i;
    }
    return -ENOSPC;
}
int registry_activate(int h, gen_t g)
{ CHECK(h > 0 && h < NRES && resources[h].generation == g && resources[h].state == RS_CLAIMED); resources[h].state = RS_ACTIVE; return 0; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof)
{
    CHECK(h > 0 && h < NRES && resources[h].generation == g && resources[h].state == RS_ACTIVE);
    resources[h].state = RS_QUIESCING;
    if (proof(h, g)) return 0;
    resources[h].state = RS_QUARANTINED;
    return -EIO;
}
int registry_release(int h, gen_t g)
{
    CHECK(h > 0 && h < NRES && resources[h].generation == g &&
          (resources[h].state == RS_QUIESCING || resources[h].state == RS_CLAIMED));
    resources[h].state = RS_RELEASED;
    return 0;
}
int registry_quarantine(int h, gen_t g) { CHECK(h > 0 && h < NRES && resources[h].generation == g); resources[h].state = RS_QUARANTINED; return 0; }
static unsigned live_claims(void)
{
    unsigned n = 0;
    for (unsigned i = 1; i < NRES; i++) if (resources[i].owner && resources[i].state != RS_RELEASED) n++;
    return n;
}
static unsigned mapped_windows;
/* Windows are bound to what the model offers at the same address for every
 * replacement (the kernel keeps reserved windows stable). */
void *vmm_reserve_mmio(uint32_t n)
{
    if (n == (32u << 20)) { CHECK(slave_fb_reserves < 3); return slave_fb_windows[slave_fb_reserves++]; }
    if (n == TDFX_MMIO_BYTES) return regwin_window();
    if (n == TDFX_MMIO_BYTES + 4096u) {
        CHECK(slave_reserves < 3);
        return slave_windows[slave_reserves++];
    }
    if (n == TDFX_PORT_TOP_BYTES) return chip.vram + layout.fifo;
    if (n == 0x10000u) return chip.vga;
    if (n == DOS_VBE_LEGACY_BYTES) return linear_token;
    CHECK(!"unexpected window size");
    return 0;
}
void *vmm_replace_mmio(void *w, uint32_t cap, uint32_t phys, uint32_t bytes)
{
    CHECK(cap == bytes);
    if (w == regwin_window()) { CHECK(phys == CHIP_BAR0 && bytes == TDFX_MMIO_BYTES); if (fail_map_regs) return 0; }
    else if (bytes == TDFX_MMIO_BYTES + 4096u) {
        CHECK(phys > CHIP_BAR0 && phys <= CHIP_BAR0 + (96u << 20));
        CHECK(w == slave_windows[(phys - CHIP_BAR0)/(32u << 20)-1]);
        if (fail_slave_map) return 0;
    }
    else if (bytes == (32u << 20)) {
        CHECK(phys >= CHIP_BAR1 + (64u << 20));
        unsigned die = (phys-CHIP_BAR1)/(64u << 20)-1;
        CHECK(die < 3 && w == slave_fb_windows[die]);
    }
    else if (w == chip.vram + layout.fifo) CHECK(phys == CHIP_BAR1 + layout.fifo && bytes == TDFX_PORT_TOP_BYTES);
    else if (w == chip.vga) CHECK(phys == 0xA0000 && bytes == 0x10000u);
    else CHECK(!"unexpected window");
    mapped_windows++;
    return w;
}
void *vmm_replace_framebuffer(void *w, uint32_t cap, uint32_t phys, uint32_t bytes)
{ CHECK(w == linear_token && cap == bytes && phys == CHIP_BAR1); mapped_windows++; return chip.vram; }
static unsigned window_releases; static uint32_t window_released_bytes;
void vmm_release_mmio(void *p, uint32_t bytes)
{
    CHECK(p && (bytes == (32u << 20) || bytes == TDFX_MMIO_BYTES || bytes == TDFX_MMIO_BYTES + 4096u || bytes == TDFX_PORT_TOP_BYTES || bytes == 0x10000u || bytes == DOS_VBE_LEGACY_BYTES));
    window_releases++; window_released_bytes += bytes;
}
void vmm_revoke_mmio(void *p, uint32_t bytes) { (void)bytes; CHECK(p); CHECK(mapped_windows); mapped_windows--; }
bool vmm_cache_alias_ok(uint32_t physical, uint32_t bytes, uint32_t flags) { (void)physical; (void)bytes; (void)flags; return true; }
const struct fb_device *fbdev_get(void) { return &fb; }
bool fbdev_cpu_ready(void) { return true; }
unsigned fbdev_native_capabilities(void) { return 0; }
int fbdev_accel_probe(const struct fb_device *f, int (*probe)(void *), void *ctx)
{
    CHECK(f == &fb && marker_durable && !in_probe);
    if (fail_accel_probe) return -EIO;
    probes++; in_probe = true;
    int e = probe(ctx);
    in_probe = false;
    return e;
}
void framebuffer_write_drain(void) {}
int display_fullscreen_checkpoint(const char *step, int result) { (void)step; return result; }
int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap) { return vsnprintf(buf, size, fmt, ap); }
void klog(const char *fmt, ...)
{
    CHECK(!in_probe || strncmp(fmt, "[tdfx] start", 12));
    va_list a; va_start(a, fmt); vsnprintf(last_klog, sizeof(last_klog), fmt, a); va_end(a);
    klogs++;
    if (!strncmp(last_klog, "[tdfx] board", 12)) { strcpy(board_klog, last_klog); board_klogs++; }
    if (!strncmp(last_klog, "[tdfx] start", 12)) strcpy(start_klog, last_klog);
    if (getenv("TDFX_VERBOSE")) fprintf(stderr, "  klog: %s\n", last_klog);
}
/* durable marker on C: */
static const char *expected_marker(void)
{
    char leaf[16];
    snprintf(leaf, sizeof(leaf), "tdfx%04x.cfg", pci[0].device);
    return fixture_settings(leaf);
}
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned d) { CHECK(v == &vfs && d == 2); memset(t, 0, sizeof(*t)); marker_pending = marker_durable; return 0; }
void vfs_table_destroy(struct vfs_table *t) { (void)t; }
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *entry) { (void)t; CHECK(!strcmp(path, expected_marker())); entry->size = marker_durable; return 0; }
int vfs_open(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share share, uint8_t attr)
{ (void)t; CHECK(flags == (VFS_WRITE | VFS_CREATE) && share == VFS_DENY_ALL && !attr && !strcmp(path, expected_marker())); return 7; }
int vfs_write(struct vfs_table *t, int fd, const void *data, size_t size, size_t *done)
{
    (void)t; CHECK(fd == 7);
    char want[64];
    snprintf(want, sizeof(want), "driver=tdfx pci=121a:%04x attempt\n", pci[0].device);
    CHECK(size == strlen(want) && !memcmp(want, data, size));
    marker_writes++; *done = size; marker_pending = size; return 0;
}
int vfs_truncate(struct vfs_table *t, int fd, uint64_t size) { (void)t; CHECK(fd == 7 && !size); marker_pending = 0; return 0; }
int vfs_commit(struct vfs_table *t, int fd) { (void)t; CHECK(fd == 7); marker_durable = marker_pending; return 0; }
int vfs_close(struct vfs_table *t, int fd) { (void)t; CHECK(fd == 7); return 0; }

/* ---- the hardware: the chip model ---- */
uint32_t tdfx_host_config(const struct pci_func *p, unsigned off)
{
    CHECK(p && p->vendor == 0x121a && off < 256 && !(off & 3));
    if (p->bus != pci[0].bus || p->dev != pci[0].dev) return other_config[off / 4];
    return chip_function_config(&chip, p->fn, off);
}
int tdfx_host_config_write(const struct pci_func *p, unsigned off, uint32_t value)
{
    CHECK(p && p->bus == pci[0].bus && p->dev == pci[0].dev && p->fn < 4);
    CHECK(off == 4 || off == 0x10 || off == 0x14 || off == 0x18 || off == 0x40 || off == 0x48 ||
        off == 0x80 || off == 0x84 || off == 0x88 || off == 0x8c || off == 0x90 || off == 0x94 || off == 0xac);
    /* All slave decodes must already be reserved before any PCI write,
     * including a failure and the rollback that follows it. */
    unsigned mmio_claims = 0;
    for (unsigned i = 1; i < NRES; i++) if (resources[i].owner && resources[i].state == RS_ACTIVE &&
        resources[i].type == RES_MMIO) mmio_claims++;
    /* master regs/top/VGA + shared FB + slave regs; a single die (Part 11
     * adoption) has the master's three */
    CHECK(mmio_claims >= (chip.die_mask ? 5u : 3u));
    /* fx-tdfxfin Part 11: one failed write to a given register, not applied */
    if (fail_config_offset && off == fail_config_offset) { fail_config_offset = 0; config_writes++; return -EIO; }
    if (fail_decode_off && p->fn && off == 4 && !(value & 3u)) { config_writes++; return -EIO; }
    uint32_t *config = p->fn ? chip.die_config[p->fn] : chip.config;
    uint32_t mask = off == 4 ? 0xffffu : off == 0x40 ? 0x7fffff00u :
        (off == 0x10 || off == 0x14) ? ~15u : off == 0x18 ? ~3u : UINT32_MAX;
    config[off/4] = (config[off/4] & ~mask) | (value & mask);
    return ++config_writes == fail_config_write || fail_config_persistent ? -EIO : 0;
}
uint32_t tdfx_host_mmio_read(uint32_t offset, unsigned width) { return sv_reg_read(&chip, offset, width); }
void tdfx_host_mmio_write(uint32_t offset, unsigned width, uint32_t value)
{
    if (hang_mesa && offset == 0x80024 && (value & 0x100u) && chip.fifo[F_BASEADDR0/4] == mesa_first/4096u)
        chip.hang_engine = true;
    sv_reg_write(&chip, offset, width, value);
}
uint32_t tdfx_host_port_in(uint16_t port, unsigned width) { return width == 32 ? sv_port_in32(&chip, port) : sv_port_in(&chip, port); }
void tdfx_host_port_out(uint16_t port, unsigned width, uint32_t value)
{ if (width == 32) sv_port_out32(&chip, port, value); else sv_port_out(&chip, port, (uint8_t)value); }
uint64_t tdfx_host_now(void) { return chip.now_us += 3; }
void tdfx_host_delay(unsigned us) { chip.now_us += us; chip.delays++; }
static uint8_t bios[0x8000];
const volatile uint8_t *tdfx_host_bios(void) { return bios; }
int fbdev_render3d_enter(uint32_t generation)
{
    if (!mesa_engine || mesa_held || generation != mesa_engine->fb.generation) return -EBUSY;
    int e = mesa_engine->ops.sync(mesa_engine);
    if (!e) mesa_held = true;
    return e;
}
void fbdev_render3d_leave(void) { CHECK(mesa_held); mesa_held = false; }
volatile uint8_t *tdfx3d_owner_linear(const void *ctx, uint32_t generation, uint32_t *first, uint32_t *bytes,
                                    struct tdfx_engine **e)
{
    if (!mesa_engine || !ctx || generation != mesa_engine->fb.generation) return 0;
    CHECK(mesa_held);
    *first = mesa_first; *bytes = layout.fifo - mesa_first; *e = mesa_engine;
    return chip.vram + mesa_first;
}

static void setup(uint16_t device, unsigned width, unsigned height, unsigned bpp)
{
    /* The model's straps: Banshee/Voodoo3 16 MiB, VSA-100 32 MiB per die. */
    uint32_t vram_bytes = device > 5 ? 32u << 20 : 16u << 20;
    chip_init(&chip, device, 0x0036, vram_bytes);
    chip_firmware_mode(&chip, width, height, bpp, width * (bpp / 8));
    tdfx_port_layout(vram_bytes, &layout);
    memset(&g_boot, 0, sizeof(g_boot));
    g_boot.display.vram_bytes = vram_bytes;
    fb = (struct fb_device){.width = width, .height = height, .pitch = width * (bpp / 8), .phys = CHIP_BAR1,
        .mapped = chip.vram, .present = true, .bpp = (uint8_t)bpp, .handle = 0, .generation = 42,
        .red_size = bpp == 16 ? 5 : 8, .red_pos = bpp == 16 ? 11 : 16, .green_size = bpp == 16 ? 6 : 8,
        .green_pos = bpp == 16 ? 5 : 8, .blue_size = bpp == 16 ? 5 : 8};
    fb.size = fb.pitch * fb.height;
    memset(resources, 0, sizeof(resources));
    resources[0] = (struct resource){.type = RES_MMIO, .start = fb.phys, .end = fb.phys + fb.size, .owner = "fbdev",
                                     .generation = 42, .state = RS_ACTIVE};
    functions = 1;
    pci[0] = (struct pci_func){.dev = 1, .vendor = 0x121a, .device = device, .sub_vendor = 0x121a, .sub_device = 0x0036,
        .class_code = 3, .command = 3, .bar = {CHIP_BAR0, CHIP_BAR1 | 8u, CHIP_IO | 1u}};
    memset(&pci[1], 0, sizeof(pci) - sizeof(pci[0]));
    memset(other_config, 0, sizeof(other_config));
    /* fx-tdfxall: a VSA-100 BIOS state without address snooping (the
     * model's default initEnable sets bit 11, CFG_SNOOP_EN). */
    if (device > 5) chip.config[16] &= ~0x800u;
    volume.mounted = true; vfs.volumes[2] = &volume;
    marker_durable = 0;
    /* the C0000h image of a 3dfx BIOS: signature, 32 KiB, PCI data structure */
    memset(bios, 0, sizeof(bios));
    bios[0] = 0x55; bios[1] = 0xaa; bios[2] = 64; bios[0x18] = 0x40;
    memcpy(bios + 0x40, "PCIR", 4); bios[0x44] = 0x1a; bios[0x45] = 0x12; bios[0x46] = 5; bios[0x4f] = 3;
}
static const struct accel_ops *activate(void)
{
    CHECK(tdfx_driver.eligible(&fb));
    CHECK(display_driver_bind(&fb) == &tdfx_driver); /* fbdev's binding: display_driver_owner */
    CHECK(!tdfx_driver.attempt_begin(&vfs));
    CHECK(marker_durable && marker_writes);
    return tdfx_driver.start(&fb, &vfs);
}
static uint8_t reference[1280 * 1024 * 4];
static bool frame_is_reference(void) { return !memcmp(reference, chip.vram, fb.size); }

static void test_identity(void)
{
    scenario = "identity";
    setup(5, 1024, 768, 16);
    CHECK(tdfx_driver.probe(&pci[0]));
    struct pci_func p = pci[0];
    p.bar[2] = 0; CHECK(!tdfx_driver.probe(&p));                 /* no I/O register block */
    p = pci[0]; p.fn = 1; CHECK(!tdfx_driver.probe(&p));
    p = pci[0]; p.vendor = 0x5333; CHECK(!tdfx_driver.probe(&p));
    p = pci[0]; p.device = 0x0002; CHECK(!tdfx_driver.probe(&p)); /* Voodoo2: not this driver */
    for (uint16_t d = 3; d <= 9; d++) {
        p = pci[0]; p.device = d;
        if (d == 6 || d == 8) continue;
        chip.config[16] = 0; /* no snooping, no SLI */
        CHECK(tdfx_driver.probe(&p));
    }
    /* fx-tdfxfin Part 11: a VSA-100 left snooping is adopted at start
     * (test_inherited), not refused at probe */
    pci[0].device = 9;
    chip.config[16] = 0x00001000u; /* initEnable snoop */
    CHECK(tdfx_driver.probe(&pci[0]));
    chip.config[16] = 0;
    /* fx-tdfxall: a separate VSA-100 adapter (another device) is not a die
     * of this board; it is not driven and must not snoop. */
    pci[1] = pci[0]; pci[1].dev = 2; functions = 2;
    memcpy(other_config, chip.config, sizeof(other_config));
    CHECK(tdfx_driver.probe(&pci[0]));
    other_config[16] = 0x00002800u; /* SNOOP_EN | SNOOP_MEMBASE1_EN */
    CHECK(!tdfx_driver.probe(&pci[0]));
    CHECK(strstr(board_klog, "reason=die_snoop") && strstr(board_klog, "at=00:02.0") && strstr(board_klog, "value=00002800"));
    functions = 1;
    /* formats: 15-bit is not a tdfx depth; geometry the DDX cannot run */
    setup(5, 1024, 768, 16);
    struct fb_device f = fb;
    f.green_size = 5; f.red_pos = 10; CHECK(!tdfx_driver.eligible(&f));
    f = fb; f.pitch = 2000; f.size = 2000 * 768; CHECK(!tdfx_driver.eligible(&f));
    g_boot.flags |= CBI_F_SAFE_MODE; CHECK(!tdfx_driver.eligible(&fb));
    g_boot.flags = 0;
    memcpy(g_boot.options, "accel=0", 8); CHECK(!tdfx_driver.eligible(&fb));
}
static void test_activation(unsigned bpp)
{
    scenario = bpp == 16 ? "activation 16" : "activation 32";
    setup(5, 1024, 768, bpp);
    struct chip_display firmware;
    chip_display(&chip, &firmware);
    memcpy(reference, chip.vram, fb.size);
    const struct accel_ops *ops = activate();
    CHECK(ops);
    CHECK(probes == 1 || probes == 2 || probes == 3);
    /* leases: registers, I/O block, VGA colour and mono ports, the FIFO and
     * cursor at the top of video memory, the A0000h window */
    CHECK(live_claims() == 6);
    bool regs = false, io = false, top = false, vga = false;
    for (unsigned i = 1; i < NRES; i++) {
        const struct resource *r = &resources[i];
        if (!r->owner || r->state != RS_ACTIVE) continue;
        regs |= r->type == RES_MMIO && r->start == CHIP_BAR0 && r->end == CHIP_BAR0 + TDFX_MMIO_BYTES;
        io |= r->type == RES_PORT && r->start == CHIP_IO && r->end == CHIP_IO + 256;
        top |= r->type == RES_MMIO && r->start == CHIP_BAR1 + layout.fifo && r->end == CHIP_BAR1 + layout.top;
        vga |= r->type == RES_MMIO && r->start == 0xA0000;
    }
    CHECK(regs && io && top && vga);
    /* the firmware's picture is untouched; the activation's block is back */
    struct chip_display now;
    chip_display(&chip, &now);
    CHECK(!memcmp(&firmware, &now, sizeof(now)));
    CHECK(frame_is_reference());
    CHECK(chip.fifo[F_BASESIZE0 / 4] & 0x100u);
    CHECK(strstr(last_klog, "[accel]") || klogs);
    CHECK(ops->capabilities(ops->ctx) == 3);
    CHECK(ops->cpu_ready(ops->ctx));
    /* 2D through the DDX against swdib */
    struct fb_device ref = fb; ref.mapped = reference;
    struct fb_rect r = {100, 50, 300, 200};
    uint32_t colour = swdib_pack(&fb, 0x3080c0);
    CHECK(!ops->fill_rect(ops->ctx, &r, colour)); swdib_fill(&ref, &r, colour);
    struct fb_rect s = {90, 40, 320, 220};
    CHECK(!ops->copy_rect(ops->ctx, &s, 95, 47)); swdib_copy(&ref, &s, 95, 47);
    const uint8_t bits[8] = {0xf0, 0x0f, 0xaa, 0x55, 0xcc, 0x33, 0x81, 0x7e};
    struct fb_rect pr = {500, 300, 77, 33};
    uint32_t fg = swdib_pack(&fb, 0xffee00), bg = swdib_pack(&fb, 0x0011ff);
    CHECK(!ops->pattern_rect(ops->ctx, &pr, bits, fg, bg)); swdib_pattern(&ref, &pr, bits, fg, bg);
    CHECK(!ops->sync(ops->ctx));
    CHECK(frame_is_reference());
    struct fb_rect outside = {1020, 0, 10, 10};
    CHECK(ops->fill_rect(ops->ctx, &outside, 1) == -EOPNOTSUPP);
    /* cursor */
    struct accel_cursor c = {.foreground = swdib_pack(&fb, 0xffffff), .background = swdib_pack(&fb, 0)};
    for (unsigned y = 0; y < 32; y++) { c.mask[y] = 0xffff0000u >> (y & 7); c.image[y] = 0x0f0f0f0fu; }
    CHECK(!ops->cursor_set(ops->ctx, &c));
    CHECK(!ops->cursor_move(ops->ctx, 200, 100));
    CHECK(chip.io[R_HWCURLOC / 4] == ((100u + 64) << 16 | (200u + 64)));
    CHECK(!ops->cursor_show(ops->ctx, true));
    CHECK(chip.io[R_VIDPROCCFG / 4] & CURSOR_EN);
    CHECK(chip.io[R_HWCURC1 / 4] == 0xffffffu);
    /* DPMS: off and back on, through DACMODE */
    CHECK(!ops->dpms(ops->ctx, 3)); CHECK((chip.io[R_DACMODE / 4] & 0xa) == 0xa);
    CHECK(!ops->dpms(ops->ctx, 0)); CHECK((chip.io[R_DACMODE / 4] & 0xa) == 0);
    /* the 3D owner borrows the command FIFO */
    struct tdfx_engine *e = (struct tdfx_engine *)ops->ctx;
    CHECK(e->fifo_release && e->fifo_reclaim && e->cursor_offset == layout.fifo);
    CHECK(!e->fifo_release(e));
    CHECK(!(chip.fifo[F_BASESIZE0 / 4] & 0x100u));
    CHECK(ops->fill_rect(ops->ctx, &r, colour) == -EBUSY);     /* no 2D while lent */
    CHECK(!ops->sync(ops->ctx));
    CHECK(e->io.read(e->io.ctx, R_VIDDESKTOPSTARTADDR) == 0); /* the owner record's register path */
    CHECK(!e->fifo_reclaim(e));
    CHECK(chip.fifo[F_BASESIZE0 / 4] & 0x100u);
    CHECK(!ops->fill_rect(ops->ctx, &r, colour));
    CHECK(!tdfx_driver.attempt_end(&vfs));
    CHECK(!marker_durable);
    /* stop: LeaveVT keeps the firmware's picture; every lease is released */
    CHECK(!ops->cursor_show(ops->ctx, false));
    CHECK(!ops->stop(ops->ctx));
    CHECK(live_claims() == 0);
    CHECK(mapped_windows == 0);
    CHECK(!(chip.fifo[F_BASESIZE0 / 4] & 0x100u));
    chip_display(&chip, &now);
    CHECK(!memcmp(&firmware, &now, sizeof(now)));
    CHECK(!chip.bad_access && !chip.out_of_bounds);
    if (chip.bad_access) fprintf(stderr, "%s\n", chip.bad_what);
    /* a healthy stop admits a new activation with its own marker */
    ops = activate();
    CHECK(ops);
    CHECK(!ops->stop(ops->ctx));
    CHECK(live_claims() == 0);
}
static void test_refusals(void)
{
    scenario = "previous attempt";
    setup(5, 1024, 768, 16);
    marker_durable = 10;
    CHECK(tdfx_driver.attempt_begin(&vfs));
    CHECK(!tdfx_driver.start(&fb, &vfs));
    CHECK(live_claims() == 0);
}
/* Each failure path in a fresh process: start's same-boot latches
 * (blocked, quarantine) are not reset by design. */
static void failure(const char *name)
{
    scenario = name;
    setup(5, 1024, 768, 16);
    struct chip_display firmware, now;
    chip_display(&chip, &firmware);
    if (!strcmp(name, "claim_top")) fail_claim_top = true;
    if (!strcmp(name, "map_regs")) fail_map_regs = true;
    if (!strcmp(name, "refused_frame")) { chip.io[R_VIDDESKTOPSTARTADDR / 4] = 0x2000; chip_display(&chip, &firmware); }
    if (!strcmp(name, "overlay_bits")) { chip.io[R_VIDPROCCFG / 4] |= 1u << 3; chip_display(&chip, &firmware); }
    if (!strcmp(name, "vram_mismatch")) { g_boot.display.vram_bytes = 8u << 20; tdfx_port_layout(8u << 20, &layout); }
    if (!strcmp(name, "hang")) {
        const struct accel_ops *ops = activate();
        CHECK(ops);
        chip.hang_engine = true;
        struct fb_rect r = {0, 0, 8, 8};
        CHECK(ops->fill_rect(ops->ctx, &r, 1) == -EIO);
        CHECK(!ops->cpu_ready(ops->ctx));
        CHECK(!ops->capabilities(ops->ctx));
        CHECK(ops->stop(ops->ctx));                  /* no idle proof: leases stay */
        CHECK(live_claims() > 0);
        bool ready = true, used; const char *why;
        tdfx_driver.summary(&ready, &used, &why);
        CHECK(!ready);
        return;
    }
    const struct accel_ops *ops = activate();
    CHECK(!ops);
    CHECK(live_claims() == 0);
    CHECK(mapped_windows == 0);
    chip_display(&chip, &now);
    CHECK(!memcmp(&firmware, &now, sizeof(now)));
    CHECK(!(chip.fifo[F_BASESIZE0 / 4] & 0x100u));
    bool ready = true, used; const char *why = 0;
    tdfx_driver.summary(&ready, &used, &why);
    CHECK(!ready && why);
    if (getenv("TDFX_VERBOSE")) fprintf(stderr, "  %s: reason %s\n", name, why);
    if (!strcmp(name, "refused_frame")) CHECK(!strcmp(why, "start_address"));
    if (!strcmp(name, "overlay_bits")) CHECK(!strcmp(why, "overlay_bits"));
}
static void test_reset(const char *name)
{
    scenario = name;
    setup(5, 1024, 768, 16);
    const struct accel_ops *ops = activate();
    CHECK(ops && ops->recover_engine);
    struct tdfx_engine *e = ops->ctx;
    struct accel_cursor cursor = {.foreground = 0xffff, .background = 0};
    cursor.mask[0] = cursor.image[0] = 0x80000000u;
    CHECK(!ops->cursor_set(ops->ctx, &cursor) && !ops->cursor_move(ops->ctx, 37, 91) &&
        !ops->cursor_show(ops->ctx, true));
    uint32_t cursor_regs[4];
    memcpy(cursor_regs, chip.io + R_HWCURPATADDR/4, sizeof(cursor_regs));
    uint32_t vidcfg = chip.io[R_VIDPROCCFG/4];
    uint8_t cursor_image[1024]; memcpy(cursor_image, chip.vram + layout.cursor, sizeof(cursor_image));
    struct chip_display before, after;
    chip_display(&chip, &before);
    uint32_t generation = e->fb.generation, misc = chip.io[R_MISCINIT0/4];
    uint32_t dest = chip.r2d[0x10/4];
    unsigned claims_before = live_claims();
    bool loan = !strcmp(name, "reset_loan"), dead = !strcmp(name, "reset_dead");
    if (loan) {
        CHECK(!e->fifo_release(e));
        chip.r2d[0x10/4] = 0x300000;  /* interrupted client's destination */
        chip.io[R_MISCINIT0/4] ^= 0x01240000; /* interrupted client's Y origin */
    }
    chip.hang_engine = true;
    chip.recover_on_reset = true;
    chip.dead_misc = dead;
    struct fb_rect r = {0, 0, 8, 8};
    if (loan) tdfx_engine_quarantine(e, "mesa_fifo_failure");
    else CHECK(ops->fill_rect(ops->ctx, &r, 1) == -EIO);
    extern unsigned tdfx3d_resets;
    CHECK(tdfx3d_resets == 1 && e->reset_epoch == 1 && live_claims() == claims_before);
    if (dead) {
        CHECK(!ops->cpu_ready(ops->ctx) && !ops->capabilities(ops->ctx));
        CHECK(ops->recover_engine(ops->ctx));
        CHECK(ops->stop(ops->ctx) && live_claims() == claims_before);
        return;
    }
    CHECK(e->fb.generation == generation && ops->cpu_ready(ops->ctx) && ops->capabilities(ops->ctx) == 3);
    CHECK(!chip.hang_engine && !ops->recover_engine(ops->ctx) && ops->recover_engine(ops->ctx));
    CHECK(chip.io[R_MISCINIT0/4] == misc && chip.r2d[0x10/4] == dest);
    CHECK(chip.io[R_VIDPROCCFG/4] == vidcfg && !memcmp(cursor_regs, chip.io + R_HWCURPATADDR/4, sizeof(cursor_regs)));
    CHECK(!memcmp(cursor_image, chip.vram + layout.cursor, sizeof(cursor_image)));
    chip_display(&chip, &after);
    CHECK(!memcmp(&before, &after, sizeof(after)));
    CHECK(chip.fifo[F_BASESIZE0/4] & 0x100);
    CHECK(!ops->fill_rect(ops->ctx, &r, 0x1357) && !ops->sync(ops->ctx));
    for (unsigned y = 0; y < 8; y++) for (unsigned x = 0; x < 8; x++) {
        uint16_t pixel; memcpy(&pixel, chip.vram + y*fb.pitch + x*2, 2);
        CHECK(pixel == 0x1357);
    }
    CHECK(!ops->stop(ops->ctx) && !live_claims() && !chip.bad_access);
}
static void test_mesa_reset(void)
{
    scenario = "mesa_reset";
    setup(9, 1024, 768, 32);
    const struct accel_ops *ops = activate(); CHECK(ops);
    mesa_engine = ops->ctx;
    mesa_first = (fb.size + 4095u) & ~4095u;
    struct tdfx3d_experiment d = {.generation = fb.generation, .claimed = true};
    struct tdfx_mesa_owner *owner = tdfx3d_mesa_owner(&d);
    CHECK(owner && owner->ready && !mesa_held);
    struct tdfx_mesa_config c = {.device = 9, .fifo = mesa_first, .width = 64, .height = 64};
    const uint32_t nop[] = {(1u << 15) | (0x48u << 3) | 4u, 0};
    uint32_t misc = chip.io[R_MISCINIT0/4];
    unsigned claims_before = live_claims();
    chip.recover_on_reset = true; hang_mesa = true;
    CHECK(owner->submit(owner->ctx, &c, nop, 2) == -ETIMEDOUT);
    CHECK(!mesa_held && !owner->ready && mesa_engine->reset_epoch == 1);
    CHECK(ops->cpu_ready(ops->ctx) && ops->capabilities(ops->ctx) == 3 && live_claims() == claims_before);
    CHECK(chip.io[R_MISCINIT0/4] == misc);
    owner->lost(owner->ctx); CHECK(mesa_engine->reset_epoch == 1 && ops->cpu_ready(ops->ctx));
    CHECK(owner->submit(owner->ctx, &c, nop, 2) == -EACCES && !mesa_held);
    CHECK(!ops->recover_engine(ops->ctx));
    struct fb_rect r = {0, 0, 8, 8};
    CHECK(!ops->fill_rect(ops->ctx, &r, 0x123456) && !ops->sync(ops->ctx));
    CHECK(*(uint32_t *)chip.vram == 0x123456);
    CHECK(!ops->stop(ops->ctx) && !live_claims() && !chip.bad_access);
}
/* The display service's application-mode transaction (DOS full screen). */
static void test_mode_provider(void)
{
    scenario = "mode provider";
    setup(5, 1024, 768, 16);
    struct chip_display firmware, now;
    chip_display(&chip, &firmware);
    const struct display_mode_provider *m = tdfx_driver.modes;
    CHECK(m && tdfx_driver.mode_adapter(&pci[0]));
    CHECK(m->supported(&fb, 0x111));
    CHECK(!m->supported(&fb, 0x118));        /* not a legacy tuple */
    CHECK(!m->prepare(&fb, 0x111));
    resources[0].state = RS_QUIESCING;        /* fbdev_change_begin lent the frame */
    CHECK(!m->begin(0x111));
    CHECK(chip.io[R_VIDSCREENSIZE / 4] == (640u | 480u << 12));
    CHECK((chip.io[R_VIDDESKTOPOVERLAYSTRIDE / 4] & 0x3fff) == 1280);
    CHECK(chip.pll_writes > 0);
    struct display_lfb lfb;
    CHECK(!m->lfb(&lfb));
    CHECK(lfb.physical == CHIP_BAR1 && lfb.pitch == 1280 && lfb.width == 640 && lfb.bpp == 16);
    CHECK(!m->write(0, "\x12\x34", 2));
    CHECK(chip.vram[0] == 0x12 && chip.vram[1] == 0x34);
    CHECK(!m->set_mode(0x114));
    CHECK(chip.io[R_VIDSCREENSIZE / 4] == (800u | 600u << 12));
    CHECK(!m->end());
    m->complete(true);
    chip_display(&chip, &now);
    CHECK(!memcmp(&firmware, &now, sizeof(now)));   /* LeaveVT: the firmware's mode is back */
    CHECK(live_claims() == 0);
    CHECK(mapped_windows == 0);
    CHECK(!chip.bad_access && !chip.out_of_bounds);
}
/* ---- fx-tdfxall: Voodoo4 0007 and multichip Voodoo5 boards ---- */
/* A VSA-100 board with dies-1 slave dies, as a powered-up Voodoo5 presents
 * them; header: the master's header advertises the slave functions and the
 * inventory lists them (TDFXFindChips' view), otherwise only the direct
 * reads of functions 1-3 find them (Glide minihwc.c's view). */
static void board_setup(uint16_t device, unsigned dies, bool header)
{
    setup(device, 1024, 768, 32);
    for (unsigned fn = 1; fn < 4; fn++)
        if ((dies == 2 && fn == 1) || dies == 4) chip_add_die(&chip, fn);
    /* Read-only FabID / prefetch bits survive address-only upstream writes. */
    for (unsigned fn = 1; fn < dies; fn++) {
        chip.die_config[fn][0x40/4] |= 0x5au;
        chip.die_config[fn][0x10/4] |= 8u;
        chip.die_config[fn][0x14/4] |= 8u;
    }
    if (dies > 1) chip.config[16] |= 0x10000000u; /* CFG_MULTI_FUNCTION_DEV */
    chip.config[18] = dies > 1 ? 0x00000044u : 0x000000a5u; /* cfgPciDecode, logged only */
    if (!header) return;
    pci[0].header_type = 0x80;
    for (unsigned fn = 1; fn < 4; fn++) if (chip.die_mask & (1u << fn))
        pci[functions++] = (struct pci_func){.dev = 1, .fn = (uint8_t)fn, .vendor = 0x121a, .device = device,
            .sub_vendor = 0x121a, .sub_device = 0x0036, .class_code = 3, .header_type = 0x80,
            .bar = {chip.die_config[fn][4], chip.die_config[fn][5]}};
}
/* The complete slave register decodes and shared framebuffer alias are
 * reserved before relocation, even though raster/present is not yet SLI. */
static void board_claims(unsigned dies)
{
    for (unsigned i = 1; i < NRES; i++) {
        const struct resource *r = &resources[i];
        if (!r->owner || r->state == RS_RELEASED || r->type != RES_MMIO) continue;
        bool regs = r->start >= CHIP_BAR0 && r->end <= CHIP_BAR0 + TDFX_MMIO_BYTES;
        bool top = r->start >= CHIP_BAR1 && r->end <= CHIP_BAR1 + chip.vram_bytes;
        bool slave = dies > 1 && r->start >= CHIP_BAR0 + (32u << 20) &&
            r->end <= CHIP_BAR0 + dies * (32u << 20);
        bool alias = dies > 1 && r->start >= CHIP_BAR1 + (64u << 20) && r->end <= CHIP_BAR1 + dies*(64u << 20);
        CHECK(regs || top || slave || alias || r->start == 0xA0000);
    }
}
static void test_board(uint16_t device, unsigned dies, bool header)
{
    scenario = device == 7 ? "voodoo4 0007" : dies == 2 ? (header ? "voodoo5 two dies" : "voodoo5 two dies, plain header")
                                                     : "voodoo5 four dies";
    board_setup(device, dies, header);
    uint32_t slaves[4][64], master[64];
    memcpy(slaves, chip.die_config, sizeof(slaves));
    memcpy(master, chip.config, sizeof(master));
    struct chip_display firmware, now;
    chip_display(&chip, &firmware);
    memcpy(reference, chip.vram, fb.size);
    /* one display: the DOS mode provider and the selection see the master
     * only, whether or not the inventory lists the slave functions */
    CHECK(tdfx_driver.modes && tdfx_driver.mode_adapter(&pci[0]) && tdfx_driver.modes->supported(&fb, 0x111));
    for (unsigned i = 1; i < functions; i++) CHECK(!tdfx_driver.mode_adapter(&pci[i]) && !tdfx_driver.probe(&pci[i]));
    /* fx-kmod K2 (KM8): before TDFX.CKM is loaded the manifest's companion records already make the
     * board one display (the stub is nominated, no module code runs) and its modes are VESA's; the
     * load (the fake kmod_bind's commit) makes the module's mode provider the adapter's. */
    const struct display_driver *nominated = kfam_nominate(&fb);
    CHECK(nominated && display_driver_is_stub(nominated) && !display_driver_modes(&fb) && !probes);
    CHECK(display_driver_bind(&fb) == &tdfx_driver);
    CHECK(display_driver_modes(&fb) == tdfx_driver.modes);
    const struct accel_ops *ops = activate();
    CHECK(ops);
    char want[64];
    snprintf(want, sizeof(want), "pci=121a:%04x ", device);
    CHECK(strstr(start_klog, "result=0 reason=") && strstr(start_klog, want));
    snprintf(want, sizeof(want), " dies=%u pci_decode=%08x", dies, master[18]);
    CHECK(strstr(start_klog, want));
    CHECK(!board_klogs);
    struct tdfx_engine *e = (struct tdfx_engine *)ops->ctx;
    CHECK(e->dies == dies);
    CHECK(live_claims() == 6 + (dies > 1 ? 2*(dies-1) : 0));
    board_claims(dies);
    CHECK(dies == 1 || chip.die_reads > 0);
    CHECK(dies == 1 ? !config_writes : config_writes > 0);
    for (unsigned fn = 1; fn < dies; fn++) {
        CHECK((chip.die_config[fn][4] & ~15u) == CHIP_BAR0 + fn * (32u << 20));
        CHECK((chip.die_config[fn][5] & ~15u) == CHIP_BAR1 + fn*(64u << 20));
        CHECK((chip.die_config[fn][6] & ~3u) == CHIP_IO);
        CHECK((chip.die_config[fn][0x40/4] & 255u) == 0x5au);
        CHECK((chip.die_config[fn][1] & 3u) == 2);
    }
    /* 2D on the master die against swdib, and the FIFO hand-over */
    struct fb_device ref = fb; ref.mapped = reference;
    struct fb_rect r = {64, 32, 200, 120};
    uint32_t colour = swdib_pack(&fb, 0x2050a0);
    CHECK(!ops->fill_rect(ops->ctx, &r, colour)); swdib_fill(&ref, &r, colour);
    struct fb_rect s = {60, 30, 220, 140};
    CHECK(!ops->copy_rect(ops->ctx, &s, 70, 41)); swdib_copy(&ref, &s, 70, 41);
    CHECK(!ops->sync(ops->ctx));
    CHECK(frame_is_reference());
    CHECK(!e->fifo_release(e));
    CHECK(ops->fill_rect(ops->ctx, &r, colour) == -EBUSY);
    CHECK(!e->fifo_reclaim(e));
    CHECK(!ops->fill_rect(ops->ctx, &r, colour)); swdib_fill(&ref, &r, colour);
    CHECK(!ops->sync(ops->ctx));
    CHECK(frame_is_reference());
    CHECK(!tdfx_driver.attempt_end(&vfs));
    CHECK(!ops->stop(ops->ctx));
    CHECK(live_claims() == 0);
    CHECK(mapped_windows == 0);
    chip_display(&chip, &now);
    CHECK(!memcmp(&firmware, &now, sizeof(now)));
    CHECK(!memcmp(slaves, chip.die_config, sizeof(slaves)) && !memcmp(master, chip.config, sizeof(master)));
    CHECK(!chip.bad_access && !chip.out_of_bounds);
    tdfx_module_exit();
    CHECK(window_releases == 3 + (dies > 1 ? 2*(dies - 1) : 0));
    tdfx_module_exit();
    CHECK(window_releases == 3 + (dies > 1 ? 2*(dies - 1) : 0));
}
static void test_board_failure(const char *name)
{
    scenario = name;
    board_setup(9, 2, true);
    uint32_t master[64], slave[64];
    memcpy(master, chip.config, sizeof(master));
    memcpy(slave, chip.die_config[1], sizeof(slave));
    struct chip_display before, after; chip_display(&chip, &before);
    fail_slave_claim = !strcmp(name, "board_claim");
    fail_slave_map = !strcmp(name, "board_map");
    if (!strncmp(name, "board_write", 11)) fail_config_write = (unsigned)atoi(name + 11);
    fail_config_persistent = !strcmp(name, "board_rollback");
    /* Part 13 (finding 9): the firmware left a slave's command FIFO enabled */
    bool ring = !strcmp(name, "board_slave_ring");
    if (ring) { uint32_t v = 0x100u; memcpy(slave_windows[0] + 0x80054u, &v, 4); }
    const struct accel_ops *ops = activate();
    if (ring) {
        /* refused before mapSlavePhysical: nothing written, every lease and
         * mapping given back, the slave's firmware decode untouched */
        CHECK(!ops && !config_writes && !live_claims() && !mapped_windows);
        CHECK(!memcmp(master, chip.config, sizeof(master)) && !memcmp(slave, chip.die_config[1], sizeof(slave)));
        CHECK(strstr(board_klog, "reason=slave_ring at=00:01.1 value=00000000/00000100"));
        bool ready = true, used; const char *why = 0;
        tdfx_driver.summary(&ready, &used, &why);
        CHECK(!ready && why && !strcmp(why, "board_resources_refused"));
        chip_display(&chip, &after); CHECK(!memcmp(&before, &after, sizeof(after)));
        return;
    }
    if (!strncmp(name, "board_stop_write", 16)) {
        CHECK(ops && live_claims() == 8);
        fail_config_write = config_writes + (unsigned)atoi(name + 16);
        CHECK(ops->stop(ops->ctx) && live_claims() == 8 && mapped_windows);
        CHECK(!ops->cpu_ready(ops->ctx));
        tdfx_module_exit(); CHECK(!window_releases && live_claims() == 8);
        return;
    }
    if (!strcmp(name, "board_busy") || !strcmp(name, "board_fifo1") || !strcmp(name, "board_depth1") ||
        !strcmp(name, "board_lend_busy") || !strcmp(name, "board_reclaim_busy")) {
        CHECK(ops && live_claims() == 8);
        struct tdfx_engine *e = ops->ctx;
        bool lending = !strcmp(name, "board_lend_busy"), reclaiming = !strcmp(name, "board_reclaim_busy");
        if (reclaiming) CHECK(!e->fifo_release(e));
        uint32_t offset = !strcmp(name, "board_fifo1") || reclaiming ? 0x80054u :
            !strcmp(name, "board_depth1") ? 0x80074u : 0;
        *(uint32_t *)(slave_windows[0] + offset) = offset == 0x80074u ? 1u : offset ? 0x100u : 1u << 9;
        unsigned writes = config_writes;
        if (lending) CHECK(e->fifo_release(e) && !ops->cpu_ready(ops->ctx));
        if (reclaiming) CHECK(e->fifo_reclaim(e) && !ops->cpu_ready(ops->ctx));
        CHECK(ops->stop(ops->ctx) && live_claims() == 8 && mapped_windows);
        CHECK(!ops->cpu_ready(ops->ctx));
        CHECK(config_writes == writes); /* no BAR rollback while a writer is live */
        tdfx_module_exit(); CHECK(!window_releases && live_claims() == 8);
        return;
    }
    CHECK(!ops);
    if (fail_config_persistent) {
        CHECK(live_claims() == 8 && mapped_windows);
        const struct accel_ops *guard = tdfx_driver.fallback();
        CHECK(guard && !guard->cpu_ready(guard->ctx) && guard->stop(guard->ctx));
        CHECK(live_claims() == 8);
    } else {
        CHECK(!live_claims() && !mapped_windows);
        CHECK(!memcmp(master, chip.config, sizeof(master)) && !memcmp(slave, chip.die_config[1], sizeof(slave)));
        CHECK(fail_config_write ? config_writes > fail_config_write : !config_writes);
        chip_display(&chip, &after); CHECK(!memcmp(&before, &after, sizeof(after)));
    }
}
static void refused(const char *reason, const char *at)
{
    unsigned before = board_klogs;
    CHECK(!tdfx_driver.probe(&pci[0]));
    CHECK(!tdfx_driver.eligible(&fb));
    CHECK(board_klogs == before + 1);                    /* one line per distinct refusal */
    CHECK(strstr(board_klog, reason) && strstr(board_klog, at) && strstr(board_klog, "fallback=firmware"));
    CHECK(!tdfx_driver.probe(&pci[0]) && board_klogs == before + 1);
    CHECK(!chip.bad_access && live_claims() == 0 && !mapped_windows);
}
/* fx-tdfxfin Part 11: inherited state on the board's own dies is adopted at
 * start (test_inherited). Probing stays read-only and logs no refusal. */
static void adoptable(void)
{
    unsigned before = board_klogs;
    CHECK(tdfx_driver.probe(&pci[0]) && tdfx_driver.eligible(&fb));
    CHECK(board_klogs == before && !config_writes);
    CHECK(!chip.bad_access && live_claims() == 0 && !mapped_windows);
}
static void test_topology(void)
{
    scenario = "topology";
    /* tdfxdefs.h CFG_* registers on a slave die: snooping the master,
     * enhanced (SLI/AA) video, SLI LFB, AA LFB */
    board_setup(9, 2, true); chip.die_config[1][16] = 0x00007800u; adoptable();
    board_setup(9, 2, true); chip.die_config[1][32] = 0x00000002u; adoptable();
    board_setup(9, 2, true); chip.die_config[1][35] = 1u << 26; adoptable();
    board_setup(9, 2, true); chip.die_config[1][37] = 1u << 28; adoptable();
    board_setup(9, 4, true); chip.die_config[3][35] = 1u << 24; adoptable();
    /* the master of a two-die board */
    board_setup(9, 2, false); chip.config[32] = 0x00000001u; adoptable();
    board_setup(9, 2, false); chip.config[37] = 1u << 27; adoptable();
    /* topologies neither minihwc.c nor TDFXSetupSLI knows: 3 dies, function 2 alone */
    board_setup(9, 2, false); chip_add_die(&chip, 2); refused("reason=die_topology", "at=00:01.0 value=00000006");
    board_setup(9, 1, false); chip_add_die(&chip, 2); refused("reason=die_topology", "at=00:01.0 value=00000004");
    /* an inventory VSA-100 function beyond function 3 of the board */
    board_setup(9, 1, false);
    pci[functions++] = (struct pci_func){.dev = 1, .fn = 5, .vendor = 0x121a, .device = 9, .class_code = 3};
    refused("reason=die_topology", "at=00:01.5 value=00000009");
    /* a Voodoo3 has no slave dies */
    setup(5, 1024, 768, 16);
    pci[functions++] = (struct pci_func){.dev = 1, .fn = 1, .vendor = 0x121a, .device = 9, .class_code = 3};
    refused("reason=die_topology", "at=00:01.1 value=00000009");
    /* multi-function master without any die: bit 28, or the header bit */
    board_setup(9, 1, false); chip.config[16] |= 0x10000000u; refused("reason=multifunction", "at=00:01.0 value=10000400");
    board_setup(9, 1, false); pci[0].header_type = 0x80; refused("reason=multifunction", "at=00:01.0 value=00000080");
    /* a single-die master left snooping: adopted as well (Part 11) */
    board_setup(9, 1, false); chip.config[16] |= 0x00001000u; adoptable();
    /* Part 13 (finding 10): every other field the original disable branch
     * writes makes a die inherited (adopted, no DOS native mode) */
    static const struct { unsigned die, word; uint32_t value; } fields[] = {
        {1, 16, 0x40000000u},   /* CFG_SNOOP_FBIINIT_WR_EN */
        {0, 16, 0x04000000u},   /* CFG_SWAP_MASTER */
        {1, 16, 0x02000000u},   /* CFG_SWAP_ALGORITHM */
        {1, 16, 0x08000000u},   /* CFG_SWAP_QUICK */
        {1, 16, 0x00128000u},   /* CFG_SNOOP_MEMBASE0 */
        {0, 32, 0x00000004u},   /* cfgVideoCtrl0, other than enhanced video */
        {1, 32, 0x03000010u},   /* a slave's cfgVideoCtrl0 beyond the sync tristates */
        {1, 33, 0x00100000u},   /* cfgVideoCtrl1 */
        {0, 34, 0x000000ffu},   /* cfgVideoCtrl2 */
        {1, 35, 0x00000040u},   /* cfgSliLfbCtrl masks without the enables */
        {0, 36, 0x00ff0080u},   /* cfgAADepthBufferAperture */
        {1, 37, 0x00000123u},   /* cfgAALfbCtrl without the enables */
        {1, 43, 0x00000005u},   /* cfgSliAAMisc */
    };
    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        board_setup(9, 2, true);
        (fields[i].die ? chip.die_config[1] : chip.config)[fields[i].word] |= fields[i].value;
        adoptable();
        CHECK(!tdfx_driver.mode_adapter(&pci[0]));
    }
    /* normalized: a slave's sync tristates (lin_mode.c) or none (TDFXDisableSLI) */
    board_setup(9, 2, true); chip.die_config[1][32] = 0x03000000u;
    CHECK(tdfx_driver.probe(&pci[0]) && tdfx_driver.mode_adapter(&pci[0]));
    board_setup(9, 2, true);
    CHECK(tdfx_driver.probe(&pci[0]) && tdfx_driver.mode_adapter(&pci[0]));
    /* a separate VSA-100 adapter is refused only for snooping or SLI/AA
     * enables, not for the other fields (it is not adopted) */
    board_setup(9, 1, false);
    pci[1] = pci[0]; pci[1].dev = 2; functions = 2;
    memcpy(other_config, chip.config, sizeof(other_config));
    other_config[33] = 0x00100000u; other_config[43] = 5u;
    CHECK(tdfx_driver.probe(&pci[0]));
    functions = 1;
    /* accepted: a single-function device answering every function number
     * with function 0 has no slave; two dies found by direct reads only */
    board_setup(9, 1, false); chip.alias_functions = true;
    CHECK(tdfx_driver.probe(&pci[0]) && tdfx_driver.eligible(&fb));
    board_setup(9, 2, false);
    CHECK(tdfx_driver.probe(&pci[0]) && tdfx_driver.eligible(&fb) && chip.die_reads);
    board_setup(9, 4, true);
    CHECK(tdfx_driver.probe(&pci[0]) && tdfx_driver.eligible(&fb));
    board_setup(7, 1, false);
    CHECK(tdfx_driver.probe(&pci[0]) && tdfx_driver.eligible(&fb));
    CHECK(!chip.bad_access && live_claims() == 0);
}
/* fx-tdfxfin Part 11: the board as a Glide SLI/AA program leaves it (the
 * enable branches of hwcSetSLIAAMode, lin_mode.c): slaves snooping the
 * master, the master's swap control, enhanced video, SLI and AA LFB routing,
 * the AA depth aperture and miscellaneous control, slave DACs and video
 * processors running. start adopts it: the original disable branch runs on
 * every die before the DDX, the desktop owns a normalized board, and handback
 * restores the firmware decodes with the controls that branch gives the
 * captured configuration. A failed adoption or DDX start restores the
 * inherited board exactly. */
#define INHERIT_SNOOP_MASK 0x4ffff800u /* the disable branch's cfgInitEnable bits (h3defs.h), << 8 */
#define SLAVE_DACMODE 0x4cu
#define SLAVE_VIDPROCCFG 0x5cu
static uint32_t slave_reg(unsigned fn, unsigned offset) { uint32_t v; memcpy(&v, slave_windows[fn-1] + offset, 4); return v; }
static void slave_set(unsigned fn, unsigned offset, uint32_t v) { memcpy(slave_windows[fn-1] + offset, &v, 4); }
static void inherit_board(unsigned dies)
{
    chip.config[16] |= 0x06000000u; /* SST_SWAP_MASTER | SST_SWAPBUFFER_ALGORITHM */
    chip.config[32] = 0x00000001u; chip.config[33] = 0x00100010u; chip.config[34] = 0x000000ffu;
    chip.config[35] = dies > 1 ? 0x1d000040u : 0; chip.config[36] = 0x00ff0080u;
    chip.config[37] = 0x1c000123u; chip.config[43] = 0x00000005u;
    for (unsigned fn = 1; fn < dies; fn++) {
        uint32_t *c = chip.die_config[fn];
        c[16] |= 0x00007800u; c[32] = 0x00000003u; c[33] = 0x00100000u; c[35] = 0x1d000040u;
        c[36] = 0x00ff0080u; c[37] = 0x1c000123u; c[43] = 0x00000005u;
        slave_set(fn, SLAVE_DACMODE, 0);             /* DPMS on */
        slave_set(fn, SLAVE_VIDPROCCFG, 0x00000081u); /* video processor enabled */
    }
}
/* lin_mode.c 1514-1549 on one die's configuration */
static void normalized(uint32_t *c, unsigned fn)
{
    c[16] &= ~INHERIT_SNOOP_MASK;
    c[32] = fn ? 0x03000000u : 0; /* SST_CFG_DAC_HSYNC_TRISTATE | SST_CFG_DAC_VSYNC_TRISTATE on slaves */
    c[33] = c[34] = c[35] = c[36] = c[37] = c[43] = 0;
}
static void test_inherited(const char *name)
{
    scenario = name;
    bool one = !strcmp(name, "inherited_1"), four = !strcmp(name, "inherited_4");
    bool write = !strcmp(name, "inherited_write"), ddx_fail = !strcmp(name, "inherited_ddx");
    /* Part 13 (finding 2): the DDX refuses the frame, or the activation
     * probe fails, and board_release's first decode store does not verify */
    bool release_fail = !strcmp(name, "inherited_release"), primitive = !strcmp(name, "inherited_primitive");
    unsigned dies = four ? 4 : one ? 1 : 2;
    board_setup(9, dies, !one);
    inherit_board(dies);
    if (ddx_fail || release_fail) chip.io[R_VIDPROCCFG / 4] |= 1u << 3; /* the DDX refuses the kept frame */
    fail_accel_probe = primitive;
    uint32_t master[64], slaves[4][64], dac[4] = {0}, proc[4] = {0};
    memcpy(master, chip.config, sizeof(master));
    memcpy(slaves, chip.die_config, sizeof(slaves));
    for (unsigned fn = 1; fn < dies; fn++) { dac[fn] = slave_reg(fn, SLAVE_DACMODE); proc[fn] = slave_reg(fn, SLAVE_VIDPROCCFG); }
    struct chip_display firmware, now;
    chip_display(&chip, &firmware);
    memcpy(reference, chip.vram, fb.size);
    CHECK(tdfx_driver.probe(&pci[0]) && !board_klogs && !config_writes);
    /* Part 13 (finding 1): loaded, not adopted: the DOS native-mode
     * provider is not offered for an inherited board (firmware VBE) */
    CHECK(tdfx_driver.modes && !tdfx_driver.mode_adapter(&pci[0]) && !tdfx_driver.modes->supported(&fb, 0x111));
    CHECK(!config_writes && !live_claims() && !mapped_windows);
    if (write) fail_config_offset = 0x8c; /* cfgSliLfbCtrl: first written by the disable branch */
    fail_decode_off = release_fail || primitive;
    const struct accel_ops *ops = activate();
    CHECK(board_klogs == 1 && strstr(board_klog, "[tdfx] board adopted result="));
    char want[64];
    /* the first die found is the master, with its enhanced video on */
    CHECK(strstr(board_klog, "reason=die_video at=00:01.0 value=00000001"));
    snprintf(want, sizeof(want), "dies=%u inherited=%x", dies, (1u << dies) - 1u);
    CHECK(strstr(board_klog, want));
    if (release_fail || primitive) {
        /* the decode rollback failed: recorded, blocked, nothing released,
         * the guard keeps CPU access off */
        CHECK(!ops && strstr(board_klog, "result=0 "));
        bool ready = true, used; const char *why = 0;
        tdfx_driver.summary(&ready, &used, &why);
        CHECK(!ready && why && !strcmp(why, "board_rollback_failed"));
        CHECK(live_claims() == 6 + 2*(dies-1) && mapped_windows);
        const struct accel_ops *guard = tdfx_driver.fallback();
        CHECK(guard && !guard->cpu_ready(guard->ctx) && guard->stop(guard->ctx));
        CHECK(live_claims() == 6 + 2*(dies-1));
        CHECK(!tdfx_driver.mode_adapter(&pci[0]) && !tdfx_driver.modes->supported(&fb, 0x111));
        return;
    }
    if (write || ddx_fail) {
        CHECK(!ops && strstr(board_klog, write ? "result=-5 " : "result=0 "));
        CHECK(live_claims() == 0 && !mapped_windows);
        CHECK(!memcmp(master, chip.config, sizeof(master)) && !memcmp(slaves, chip.die_config, sizeof(slaves)));
        for (unsigned fn = 1; fn < dies; fn++)
            CHECK(slave_reg(fn, SLAVE_DACMODE) == dac[fn] && slave_reg(fn, SLAVE_VIDPROCCFG) == proc[fn]);
        chip_display(&chip, &now);
        CHECK(!memcmp(&firmware, &now, sizeof(now)));
        bool ready = true, used; const char *why = 0;
        tdfx_driver.summary(&ready, &used, &why);
        CHECK(!ready && why && !strcmp(why, write ? "board_adoption_refused" : "overlay_bits"));
        /* refused or rolled-back adoption: still inherited, still firmware VBE for DOS */
        CHECK(!tdfx_driver.mode_adapter(&pci[0]) && !tdfx_driver.modes->supported(&fb, 0x111));
        CHECK(!chip.bad_access && !chip.out_of_bounds);
        return;
    }
    CHECK(ops && strstr(board_klog, "result=0 ") && strstr(start_klog, "result=0 reason="));
    struct tdfx_engine *e = (struct tdfx_engine *)ops->ctx;
    CHECK(e->dies == dies && live_claims() == 6 + (dies > 1 ? 2*(dies-1) : 0));
    board_claims(dies);
    /* the original disable branch ran on every die */
    for (unsigned fn = 0; fn < dies; fn++) {
        const uint32_t *c = fn ? chip.die_config[fn] : chip.config;
        CHECK(!(c[16] & INHERIT_SNOOP_MASK) && c[32] == (fn ? 0x03000000u : 0));
        CHECK(!c[33] && !c[34] && !c[35] && !c[36] && !c[37] && !c[43]);
        if (fn) CHECK(slave_reg(fn, SLAVE_DACMODE) == 0xau && slave_reg(fn, SLAVE_VIDPROCCFG) == 0x80u);
    }
    CHECK(tdfx_driver.probe(&pci[0]) && board_klogs == 1); /* nothing left to adopt */
    /* the committed adoption reads back normalized: DOS native mode again */
    CHECK(tdfx_driver.mode_adapter(&pci[0]) && tdfx_driver.modes->supported(&fb, 0x111));
    /* 2D on the master die against swdib */
    struct fb_device ref = fb; ref.mapped = reference;
    struct fb_rect r = {64, 32, 200, 120};
    uint32_t colour = swdib_pack(&fb, 0x2050a0);
    CHECK(!ops->fill_rect(ops->ctx, &r, colour)); swdib_fill(&ref, &r, colour);
    CHECK(!ops->sync(ops->ctx));
    CHECK(frame_is_reference());
    CHECK(!tdfx_driver.attempt_end(&vfs));
    CHECK(!ops->stop(ops->ctx));
    CHECK(live_claims() == 0 && mapped_windows == 0);
    chip_display(&chip, &now);
    CHECK(!memcmp(&firmware, &now, sizeof(now)));
    /* handback: the firmware decodes, the controls as the disable branch
     * leaves them, slave outputs off */
    normalized(master, 0);
    CHECK(!memcmp(master, chip.config, sizeof(master)));
    for (unsigned fn = 1; fn < dies; fn++) {
        normalized(slaves[fn], fn);
        CHECK(!memcmp(slaves[fn], chip.die_config[fn], sizeof(slaves[fn])));
        CHECK(slave_reg(fn, SLAVE_DACMODE) == 0xau && slave_reg(fn, SLAVE_VIDPROCCFG) == 0x80u);
    }
    CHECK(tdfx_driver.mode_adapter(&pci[0]) && tdfx_driver.modes->supported(&fb, 0x111));
    CHECK(!chip.bad_access && !chip.out_of_bounds);
    tdfx_module_exit();
}
/* fx-kmod K2: TDFX.CKM. Nomination from the manifest alone (the Voodoo3 stub), the real provider
 * bound, started, refused while a full screen is up, stopped, exit gives the three windows back,
 * reload works. The companion records are the module's (the voodoo5 scenarios run them). */
extern unsigned tdfx3d_joins;   /* tdfx3d_inert_stubs.c: tdfx3d_probe_join */
static const struct kfam_meta metas[] = {KFAM_META(tdfx_driver)};
/* CKM_MODULE is aligned(4) for the i686 module; the 64-bit host fixture reads an aligned copy. */
static struct ckm_module_info module_copy;
static void test_module(void)
{
    scenario = "module";
    kfam_declarations(&module_copy, 0, &metas[0]);
    CHECK(sizeof(ckm_meta_companion_tdfx) / sizeof(ckm_meta_companion_tdfx[0]) == 20);
    setup(5, 1024, 768, 16);
    display_driver_unbind(); kfam_enters = kfam_leaves = 0; window_releases = 0; window_released_bytes = 0;
    const struct display_driver *stub = kfam_nominate(&fb);
    CHECK(stub && display_driver_is_stub(stub) && !stub->probe && !stub->start && stub->match_count == 5);
    CHECK(!strcmp(stub->id, "tdfx") && !kfam_enters && !probes && !live_claims());
    const struct accel_ops *ops = activate();
    CHECK(ops && live_claims() == 6 && display_driver_bound() == &tdfx_driver);
    kfam_clients3d = 1; CHECK(!strcmp(kfam_query(), "busy_3d")); kfam_clients3d = 0; CHECK(!kfam_query());
    unsigned joins_before=tdfx3d_joins;
    tdfx_module_exit(); CHECK(!window_releases);                  /* a live binding keeps its windows */
    CHECK(tdfx3d_joins==joins_before+1);   /* the 3D worker joined first, even with the binding live */
    CHECK(!tdfx_driver.attempt_end(&vfs) && !ops->stop(ops->ctx) && live_claims() == 0 && mapped_windows == 0);
    CHECK(!window_releases);
    tdfx_module_exit();
    CHECK(window_releases == 3 && window_released_bytes == TDFX_MMIO_BYTES + TDFX_PORT_TOP_BYTES + 0x10000u);
    tdfx_module_exit(); CHECK(window_releases == 3);              /* nothing left to give back */
    ops = activate();                                             /* reload */
    CHECK(ops && live_claims() == 6 && !tdfx_driver.attempt_end(&vfs) && !ops->stop(ops->ctx) && live_claims() == 0);
    tdfx_module_exit(); CHECK(window_releases == 6);
    display_driver_unbind(); CHECK(!display_driver_bound());
    CHECK(display_driver_bind(&fb) == &tdfx_driver && kfam_enters == kfam_leaves);
}
static void test_resident(void)
{
    scenario="resident";setup(5,1024,768,16);
    const struct accel_ops *a=activate();CHECK(a && a->offscreen && a->flip && a->resident_release);
    uint32_t first=0,end=a->offscreen(a->ctx,&first);
    CHECK(first>=fb.height && end-first>=fb.height && live_claims()==7);
    uint32_t last=first+64;CHECK((uint64_t)last*fb.pitch<=sizeof(reference));
    memcpy(reference,chip.vram,last*fb.pitch);struct fb_device ref=fb;
    ref.height=last;ref.size=last*fb.pitch;ref.mapped=reference;
    struct fb_rect r={12,(int32_t)first+4,16,8};
    swdib_fill(&ref,&r,0x1234);CHECK(!a->fill_rect(a->ctx,&r,0x1234));
    swdib_copy(&ref,&r,14,(int32_t)first+6);CHECK(!a->copy_rect(a->ctx,&r,14,(int32_t)first+6));
    CHECK(!a->sync(a->ctx) && !memcmp(reference,chip.vram,last*fb.pitch));
    CHECK(!a->flip(a->ctx,first,false) && chip.io[R_VIDDESKTOPSTARTADDR/4]==first*fb.pitch);
    a->panic_home(a->ctx);CHECK(!chip.io[R_VIDDESKTOPSTARTADDR/4]);
    CHECK(!a->resident_release(a->ctx) && live_claims()==6);
    CHECK(a->fill_rect(a->ctx,&r,0)==-EOPNOTSUPP);
    CHECK(!a->stop(a->ctx) && !live_claims());
}
int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : "all";
    memcpy(&module_copy, &ckm_module, sizeof(module_copy));
    kfam_load(&module_copy, metas, 1, ckm_meta_companion_tdfx,
              sizeof(ckm_meta_companion_tdfx) / sizeof(ckm_meta_companion_tdfx[0]));
    if (!strcmp(only, "resident")) test_resident();
    else if (!strcmp(only, "module")) test_module();
    else
    if (!strcmp(only, "identity")) test_identity();
    else if (!strcmp(only, "activation16")) test_activation(16);
    else if (!strcmp(only, "activation32")) test_activation(32);
    else if (!strcmp(only, "previous_attempt")) test_refusals();
    else if (!strcmp(only, "mode_provider")) test_mode_provider();
    else if (!strcmp(only, "voodoo4_0007")) test_board(7, 1, false);
    else if (!strcmp(only, "voodoo5_2")) test_board(9, 2, true);
    else if (!strcmp(only, "voodoo5_2_plain")) test_board(9, 2, false);
    else if (!strcmp(only, "voodoo5_4")) test_board(9, 4, true);
    else if (!strcmp(only, "topology")) test_topology();
    else if (!strncmp(only, "inherited_", 10)) test_inherited(only);
    else if (!strncmp(only, "reset", 5)) test_reset(only);
    else if (!strncmp(only, "board_", 6)) test_board_failure(only);
    else if (!strcmp(only, "mesa_reset")) test_mesa_reset();
    else failure(only);
    free(chip.vram);
    free(chip.trace);
    fprintf(stderr, "tdfx driver %s: PASS\n", only);
    return 0;
}
