/* fx-gap61 (tdfxddx): the production tdfx display driver (driver.c, ddx.c)
 * on the X.Org DDX port, against the register model of tdfx_ddx_model.h:
 * identity, the resource leases and their release, the activation (marker,
 * start under fbdev_accel_probe, refusals, failures and their fall-back to
 * the firmware path), the 2D operations, the cursor, DPMS, the command FIFO
 * hand-over to the 3D owner, stop (LeaveVT) and the mode provider's
 * application-mode transaction. No guest, no image.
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
#include "../../src/kernel/fs/vfs.h"
#include "tdfx_ddx_model.h"
#include "folder_fixture.h" /* fx-folderids: layout fact + expected folder paths, both layouts */

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__, scenario, #c); exit(1); } } while (0)
static const char *scenario = "";
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
static struct chip chip;
static struct fb_device fb;
static struct pci_func pci[3];
static unsigned functions = 1;
#define NRES 16
static struct resource resources[NRES];
static struct fat_volume volume;
static struct vfs vfs;
static size_t marker_durable, marker_pending;
static unsigned marker_writes, probes, klogs;
static bool fail_claim_top, fail_map_regs, in_probe;
static char last_klog[512];
static uint8_t regwin[64], linear_token[16];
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
    if (n == TDFX_MMIO_BYTES) return regwin;
    if (n == TDFX_PORT_TOP_BYTES) return chip.vram + layout.fifo;
    if (n == 0x10000u) return chip.vga;
    if (n == DOS_VBE_LEGACY_BYTES) return linear_token;
    CHECK(!"unexpected window size");
    return 0;
}
void *vmm_replace_mmio(void *w, uint32_t cap, uint32_t phys, uint32_t bytes)
{
    CHECK(cap == bytes);
    if (w == regwin) { CHECK(phys == CHIP_BAR0 && bytes == TDFX_MMIO_BYTES); if (fail_map_regs) return 0; }
    else if (w == chip.vram + layout.fifo) CHECK(phys == CHIP_BAR1 + layout.fifo && bytes == TDFX_PORT_TOP_BYTES);
    else if (w == chip.vga) CHECK(phys == 0xA0000 && bytes == 0x10000u);
    else CHECK(!"unexpected window");
    mapped_windows++;
    return w;
}
void *vmm_replace_framebuffer(void *w, uint32_t cap, uint32_t phys, uint32_t bytes)
{ CHECK(w == linear_token && cap == bytes && phys == CHIP_BAR1); mapped_windows++; return chip.vram; }
void vmm_revoke_mmio(void *p, uint32_t bytes) { (void)bytes; CHECK(p); CHECK(mapped_windows); mapped_windows--; }
bool vmm_cache_alias_ok(uint32_t physical, uint32_t bytes, uint32_t flags) { (void)physical; (void)bytes; (void)flags; return true; }
const struct fb_device *fbdev_get(void) { return &fb; }
bool fbdev_cpu_ready(void) { return true; }
unsigned fbdev_native_capabilities(void) { return 0; }
int fbdev_accel_probe(const struct fb_device *f, int (*probe)(void *), void *ctx)
{
    CHECK(f == &fb && marker_durable && !in_probe);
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
    if (getenv("TDFX_VERBOSE")) fprintf(stderr, "  klog: %s\n", last_klog);
}
/* durable marker on C: */
static const char *expected_marker(void) { return fixture_settings(pci[0].device == 5 ? "tdfx0005.cfg" : "tdfx0003.cfg"); }
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned d) { CHECK(v == &vfs && d == 2); memset(t, 0, sizeof(*t)); marker_pending = marker_durable; return 0; }
void vfs_table_destroy(struct vfs_table *t) { (void)t; }
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *entry) { (void)t; CHECK(!strcmp(path, expected_marker())); entry->size = marker_durable; return 0; }
int vfs_open(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share share, uint8_t attr)
{ (void)t; CHECK(flags == (VFS_WRITE | VFS_CREATE) && share == VFS_DENY_ALL && !attr && !strcmp(path, expected_marker())); return 7; }
int vfs_write(struct vfs_table *t, int fd, const void *data, size_t size, size_t *done)
{
    (void)t; CHECK(fd == 7);
    const char *want = pci[0].device == 5 ? "driver=tdfx pci=121a:0005 attempt\n" : "driver=tdfx pci=121a:0003 attempt\n";
    CHECK(size == strlen(want) && !memcmp(want, data, size));
    marker_writes++; *done = size; marker_pending = size; return 0;
}
int vfs_truncate(struct vfs_table *t, int fd, uint64_t size) { (void)t; CHECK(fd == 7 && !size); marker_pending = 0; return 0; }
int vfs_commit(struct vfs_table *t, int fd) { (void)t; CHECK(fd == 7); marker_durable = marker_pending; return 0; }
int vfs_close(struct vfs_table *t, int fd) { (void)t; CHECK(fd == 7); return 0; }

/* ---- the hardware: the chip model ---- */
uint32_t tdfx_host_config(const struct pci_func *p, unsigned off) { CHECK(p && p->vendor == 0x121a && off < 256 && !(off & 3)); return chip.config[off / 4]; }
uint32_t tdfx_host_mmio_read(uint32_t offset, unsigned width) { return sv_reg_read(&chip, offset, width); }
void tdfx_host_mmio_write(uint32_t offset, unsigned width, uint32_t value) { sv_reg_write(&chip, offset, width, value); }
uint32_t tdfx_host_port_in(uint16_t port, unsigned width) { return width == 32 ? sv_port_in32(&chip, port) : sv_port_in(&chip, port); }
void tdfx_host_port_out(uint16_t port, unsigned width, uint32_t value)
{ if (width == 32) sv_port_out32(&chip, port, value); else sv_port_out(&chip, port, (uint8_t)value); }
uint64_t tdfx_host_now(void) { return chip.now_us += 3; }
void tdfx_host_delay(unsigned us) { chip.now_us += us; chip.delays++; }
static uint8_t bios[0x8000];
const volatile uint8_t *tdfx_host_bios(void) { return bios; }

static void setup(uint16_t device, unsigned width, unsigned height, unsigned bpp)
{
    chip_init(&chip, device, 0x0036, 16u << 20);
    chip_firmware_mode(&chip, width, height, bpp, width * (bpp / 8));
    tdfx_port_layout(16u << 20, &layout);
    memset(&g_boot, 0, sizeof(g_boot));
    g_boot.display.vram_bytes = 16u << 20;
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
    /* VSA-100 in an SLI configuration is not treated as one chip */
    pci[0].device = 9;
    chip.config[16] = 0x00001000u; /* initEnable snoop */
    CHECK(!tdfx_driver.probe(&pci[0]));
    chip.config[16] = 0;
    pci[1] = pci[0]; pci[1].dev = 2; functions = 2;
    CHECK(!tdfx_driver.probe(&pci[0]));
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
int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : "all";
    if (!strcmp(only, "identity")) test_identity();
    else if (!strcmp(only, "activation16")) test_activation(16);
    else if (!strcmp(only, "activation32")) test_activation(32);
    else if (!strcmp(only, "previous_attempt")) test_refusals();
    else if (!strcmp(only, "mode_provider")) test_mode_provider();
    else failure(only);
    free(chip.vram);
    free(chip.trace);
    fprintf(stderr, "tdfx driver %s: PASS\n", only);
    return 0;
}
