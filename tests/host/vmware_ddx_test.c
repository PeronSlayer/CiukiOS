/* Host gate of the VMware DDX port (fx-svga round 2).
 * SPDX-License-Identifier: MIT
 *
 * Runs xf86-video-vmware 13.4.0's legacy path (every source of
 * vmware_drv_la_SOURCES, vmware.c through its generated view) and
 * xorg-server 1.7.7 vgaHW through the CiukiOS port and the shared xddx
 * server role against the SVGA II model of vmware_ddx_model.h:
 *   vbox     VirtualBox's capabilities: PreInit/ScreenInit, FIFO set-up, the
 *            mode registers, ShadowFB damage as SVGA_CMD_UPDATE (the host's
 *            screen equals the guest frame), AND/XOR and alpha cursors,
 *            cursor bypass around damage, palette, LeaveVT/EnterVT with
 *            every saved SVGA and VGA register returned, mode change,
 *            CloseScreen with the extensions closed;
 *   qemu     stock QEMU v11.0.0: the same 2D path without pitch lock,
 *            extended FIFO or alpha cursor, no "Bad register", FIFO wrap;
 *   variant  8-bit emulation (8 and 16 bpp), legacy topology registers and
 *            the VMware Xinerama extension, static Xinerama layout;
 *   attach   the firmware frame kept (PATCHES.md item 6);
 *   text     a VGA text mode before the driver: fonts saved and restored;
 *   refusals FIFO or framebuffer mapping refused (item 5), wedged device
 *            (bounded SVGA_REG_BUSY wait), FIFO hand-over (item 7).
 * --digests prints the register-sequence digest of every scenario (the
 * native and the 32-bit soft-float builds must print the same). */
#include <errno.h>
#include "vmware_ddx_model.h"

static unsigned failures, checks;
static const char *scenario = "";
#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, scenario, #cond); } } while (0)
#define CHECK_EQ(a, b) do { checks++; long long a_ = (long long)(a), b_ = (long long)(b); if (a_ != b_) { failures++; \
    fprintf(stderr, "FAIL %s:%d [%s] %s = %lld (0x%llx), expected %s = %lld (0x%llx)\n", __FILE__, __LINE__, scenario, \
            #a, a_, a_, #b, b_, b_); } } while (0)

/* xddx.h XDDX_ENGINE_BUDGET_US: the bound of one engine wait (test_vmware_ddx.py checks it). */
#define ENGINE_BUDGET_US 500000u

static struct svga dev;
static struct xddx_services services;
static struct xddx *port;
static bool print_digests;
static unsigned digest_from;
static void digest(const char *what)
{
    if (print_digests) printf("%s %s %016llx\n", scenario, what, (unsigned long long)dev_digest(&dev, digest_from));
    digest_from = dev.events;
}
static struct vmware_info info(void) { struct vmware_info i; vmware_port_info(port, &i); return i; }

static void start(enum svga_profile profile, unsigned fw_w, unsigned fw_h, const struct xddx_option *options, unsigned count)
{
    dev_init(&dev, profile, fw_w, fw_h);
    services = dev_services_template;
    services.ctx = &dev;
    struct xddx_pci pci = {.vendor=0x15ad, .device=0x0405, .revision=0, .bar0=DEV_IO, .primary=true};
    pci.bar[0] = DEV_IO; pci.bar_bytes[0] = 16;
    pci.bar[1] = DEV_FB; pci.bar_bytes[1] = dev.vram_bytes;
    pci.bar[2] = DEV_FIFO; pci.bar_bytes[2] = dev.fifo_bytes;
    port = NULL;
    CHECK_EQ(vmware_port_open(&pci, &services, options, count, &port), 0);
    CHECK(port != NULL);
    CHECK_EQ(dev.events, 0); /* PciProbe(PROBE_DETECT) touches no hardware */
    digest_from = 0;
}
static void finish(void)
{
    if (port) vmware_port_destroy(port);
    port = NULL;
    CHECK_EQ(dev.live_allocs, 0);
    for (unsigned k = 0; k < 3; k++) CHECK_EQ(dev.maps[k], dev.unmaps[k]);
    CHECK(!dev.bad_access); CHECK(!dev.bad_map);
    if (dev.bad_access || dev.bad_map) fprintf(stderr, "  unexpected: %s\n", dev.bad_what);
    CHECK_EQ(dev.bad_commands, 0);
    CHECK_EQ(dev.update_out_of_bounds, 0);
    for (unsigned i = 0; i < DEV_GUARD; i++) if (dev.vram[dev.vram_bytes + i] != 0xA5) { CHECK(!"guard written"); break; }
    dev_free_all(&dev);
}
static uint32_t pseudo(unsigned i) { return (i * 2654435761u) ^ (i >> 3) ^ 0x5a5a5a5au; }

/* The CPU draws into the guest frame (what the presenter does), with
 * ShadowFB's callbacks around it. */
static void draw(int x, int y, int w, int h, unsigned seed)
{
    struct vmware_info i = info();
    unsigned bytes = i.bpp / 8;
    CHECK_EQ(vmware_port_damage_begin(port, x, y, w, h), 0);
    for (int row = y; row < y + h; row++)
        for (int col = x; col < x + w; col++) {
            uint32_t v = pseudo(seed + (unsigned)(row * 4099 + col));
            memcpy(dev.vram + i.fb_offset + (size_t)row * i.pitch_bytes + (size_t)col * bytes, &v, bytes);
        }
    CHECK_EQ(vmware_port_damage_end(port, x, y, w, h), 0);
}
/* The host shows exactly the guest frame in this rectangle. */
static bool shown(int x, int y, int w, int h)
{
    struct vmware_info i = info();
    unsigned bytes = i.bpp / 8;
    for (int row = y; row < y + h; row++) {
        size_t at = i.fb_offset + (size_t)row * i.pitch_bytes + (size_t)x * bytes;
        if (memcmp(dev.screen + at, dev.vram + at, (size_t)w * bytes)) return false;
    }
    return true;
}

/* X bitmap images (least significant bit leftmost), and what the device
 * must show for them: transparent where the mask is 0, fg/bg elsewhere. */
static uint8_t cur_src[512], cur_mask[512];
static void cursor_pattern(unsigned seed)
{
    for (unsigned k = 0; k < 512; k++) { cur_src[k] = (uint8_t)pseudo(k + seed); cur_mask[k] = (uint8_t)pseudo(k + seed + 999); }
}
static bool xbit(const uint8_t *image, unsigned x, unsigned y) { return image[y * 8 + x / 8] >> (x % 8) & 1; }
/* Device side: scanlines of 32-bit words; assumption: within each byte of
 * the scanline the leftmost pixel is the most significant bit (the driver
 * asks the server for HARDWARE_CURSOR_BIT_ORDER_MSBFIRST, vmwarecurs.c:356,
 * and expands with vmwareRaster_BitsToPixels, which reads bits that way). */
static bool dbit(const uint32_t *words, unsigned stride_words, unsigned x, unsigned y)
{
    uint32_t word = words[y * stride_words + x / 32];
    uint8_t byte = (uint8_t)(word >> (8 * ((x % 32) / 8)));
    return byte >> (7 - x % 8) & 1;
}
static void check_cursor_image(uint32_t fg, uint32_t bg, unsigned bpp)
{
    CHECK_EQ(dev.cur.w, 64); CHECK_EQ(dev.cur.h, 64);
    CHECK_EQ(dev.cur.and_depth, 1); CHECK_EQ(dev.cur.xor_depth, bpp);
    CHECK_EQ(dev.cur.id, 1); /* the driver's MOUSE_ID (svga_reg.h:1118 says reserved, zero) */
    CHECK(!dev.cur.alpha);
    unsigned wrong_and = 0, wrong_xor = 0, xstride = (64 * bpp + 31) / 32;
    uint32_t pixmask = bpp == 32 ? 0xffffffffu : (1u << bpp) - 1;
    for (unsigned y = 0; y < 64; y++)
        for (unsigned x = 0; x < 64; x++) {
            bool m = xbit(cur_mask, x, y), s = xbit(cur_src, x, y);
            if (dbit(dev.cur.and_mask, 2, x, y) != !m) wrong_and++;
            uint32_t want = m ? (s ? fg : bg) & pixmask : 0, have;
            if (bpp == 32) have = dev.cur.xor_mask[y * xstride + x];
            else {
                uint16_t h16;
                memcpy(&h16, (const uint8_t *)dev.cur.xor_mask + y * xstride * 4 + x * 2, 2);
                have = h16;
            }
            if (have != want) wrong_xor++;
        }
    CHECK_EQ(wrong_and, 0);
    CHECK_EQ(wrong_xor, 0);
}

/* VGA registers as the firmware left them, compared after LeaveVT. */
static struct svga vga_before;
static void snapshot_vga(void) { memcpy(&vga_before, &dev, sizeof(dev)); }
static void check_vga_restored(bool fonts)
{
    CHECK_EQ(dev.misc, vga_before.misc);
    for (unsigned i = 1; i < 5; i++) CHECK_EQ(dev.sr[i], vga_before.sr[i]);
    for (unsigned i = 0; i < 25; i++) CHECK_EQ(dev.cr[i], vga_before.cr[i]);
    for (unsigned i = 0; i < 9; i++) CHECK_EQ(dev.gr[i], vga_before.gr[i]);
    for (unsigned i = 0; i < 21; i++) CHECK_EQ(dev.ar[i], vga_before.ar[i]);
    CHECK(!memcmp(dev.dac, vga_before.dac, sizeof(dev.dac)));
    if (fonts) CHECK(!memcmp(dev.vga, vga_before.vga, sizeof(dev.vga)));
}

static void check_fifo_configured(unsigned min_words)
{
    CHECK_EQ(dev.config_done, 1);
    CHECK_EQ(dev.fifo[SVGA_FIFO_MIN], min_words * 4);
    CHECK_EQ(dev.fifo[SVGA_FIFO_MAX], dev.fifo_bytes);
    CHECK(dev.fifo[SVGA_FIFO_NEXT_CMD] >= min_words * 4 && dev.fifo[SVGA_FIFO_NEXT_CMD] < dev.fifo_bytes);
    CHECK_EQ(dev.fifo_invalid, 0);
}

static unsigned count_writes(unsigned reg, unsigned from)
{
    unsigned n = 0;
    for (unsigned i = from; i < dev.events; i++) if (dev.trace[i].kind == T_VAL_W && dev.trace[i].reg == reg) n++;
    return n;
}

/* ---- VirtualBox capabilities, 1024x768x32 ---- */
static void test_vbox(void)
{
    scenario = "vbox 1024x768x32";
    start(SVGA_VBOX, 800, 600, NULL, 0);
    snapshot_vga();
    struct svga before = dev; before.trace = NULL;
    const struct xddx_layout l = {32, 24, 1024};
    const struct xddx_mode m = {1024, 768, 0};
    CHECK_EQ(vmware_port_mode_valid(0x0405, &l, &m, 16384), 0);
    int e = vmware_port_enter(port, &l, &m);
    CHECK_EQ(e, 0);
    if (e) fprintf(stderr, "  enter %d fault %s log %s\n", e, vmware_port_fault(port) ? vmware_port_fault(port) : "-", dev.last_log);
    struct vmware_info i = info();
    CHECK_EQ(i.state, XDDX_ACTIVE);
    CHECK_EQ(i.chipset, 0x0405);
    CHECK_EQ(i.capabilities, dev.caps); /* ACCELERATE_OPS (vmware.h:208): every capability */
    CHECK_EQ(i.vram_bytes, dev.vram_bytes); CHECK_EQ(i.fb_phys, DEV_FB);
    CHECK_EQ(i.fifo_phys, DEV_FIFO); CHECK_EQ(i.fifo_bytes, dev.fifo_bytes);
    CHECK_EQ(i.width, 1024); CHECK_EQ(i.height, 768);
    CHECK_EQ(i.bpp, 32); CHECK_EQ(i.depth, 24); CHECK_EQ(i.pitch_bytes, 4096);
    CHECK_EQ(i.red_mask, 0xff0000); CHECK_EQ(i.green_mask, 0xff00); CHECK_EQ(i.blue_mask, 0xff);
    CHECK(i.hw_cursor); CHECK(i.alpha_cursor); CHECK(i.damage); CHECK(i.fifo_owned);
    CHECK(!i.xinerama); /* no SVGA_CAP_MULTIMON: useXinerama defaults off (vmware.c:1338-1339) */
    CHECK(!i.video);    /* no SVGA_FIFO_CAP_VIDEO|ESCAPE (vmwarevideo.c:424-425) */
    CHECK_EQ(i.extensions, 1); /* VMWARE_CTRL (vmwarectrl.c VMwareCtrl_ExtInit) */
    CHECK(i.saved_enable); CHECK(!i.saved_fifo);
    /* the device: ID negotiated, mode registers, FIFO, guest id */
    CHECK_EQ(dev.id, SVGA_ID_2);
    CHECK_EQ(dev.enable, 1); CHECK_EQ(dev.width, 1024); CHECK_EQ(dev.height, 768); CHECK_EQ(dev.bpp, 32);
    CHECK_EQ(dev.guest_id, GUEST_OS_LINUX);
    CHECK_EQ(dev.pitchlock, 0); CHECK(count_writes(SVGA_REG_PITCHLOCK, 0) >= 1);
    check_fifo_configured(MODEL_FIFO_NUM_REGS);
    /* ScreenInit cleared FB_SIZE bytes and sent a full-screen update */
    bool clear = true;
    for (size_t k = 0; k < 4096u * 768u; k++) if (dev.vram[k]) { clear = false; break; }
    CHECK(clear);
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK(dev.updates >= 1);
    CHECK_EQ(dev.last_update[0], 0); CHECK_EQ(dev.last_update[1], 0);
    CHECK_EQ(dev.last_update[2], 1024); CHECK_EQ(dev.last_update[3], 768);
    CHECK(dev.busy_reads > 0); CHECK(!dev.busy);
    digest("ScreenInit");

    /* damage: SVGA_CMD_UPDATE for the drawn rectangle, nothing else shown */
    unsigned updates = dev.updates;
    draw(100, 50, 200, 100, 1);
    CHECK(!shown(100, 50, 200, 100)); /* queued, not yet consumed */
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK_EQ(dev.updates, updates + 1);
    CHECK_EQ(dev.last_update[0], 100); CHECK_EQ(dev.last_update[1], 50);
    CHECK_EQ(dev.last_update[2], 200); CHECK_EQ(dev.last_update[3], 100);
    CHECK(shown(100, 50, 200, 100));
    CHECK(shown(0, 0, 1024, 768));
    CHECK_EQ(vmware_port_damage_end(port, 1000, 700, 100, 100), -EINVAL); /* outside the screen */
    CHECK_EQ(vmware_port_damage_begin(port, 0, 0, 0, 5), -EINVAL);
    digest("damage");

    /* hardware cursor: AND/XOR image, colours, position, visibility */
    cursor_pattern(7);
    CHECK_EQ(vmware_port_cursor_image(port, cur_src, cur_mask, 5, 9), 0);
    CHECK_EQ(dev.cursor_defs, 1);
    CHECK_EQ(dev.cur.hot_x, 5); CHECK_EQ(dev.cur.hot_y, 9);
    CHECK_EQ(vmware_port_cursor_colors(port, 0x102030, 0xa0b0c0), 0);
    CHECK_EQ(dev.cursor_defs, 2); /* vmwareSetCursorColors redefines */
    check_cursor_image(0xa0b0c0, 0x102030, 32);
    CHECK_EQ(vmware_port_cursor_colors(port, 0x102030, 0xa0b0c0), 0);
    CHECK_EQ(dev.cursor_defs, 2); /* unchanged colours: no redefinition */
    CHECK_EQ(vmware_port_cursor_move(port, 200, 300), 0);
    CHECK_EQ(vmware_port_cursor_show(port, true), 0);
    CHECK_EQ(dev.cursor_id, 1);
    CHECK_EQ(dev.cursor_x, 205); CHECK_EQ(dev.cursor_y, 309); /* position + hotspot (vmwareWriteCursorRegs) */
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_SHOW);
    /* damage under the cursor: removed from the frame around the update
     * (SVGA_CAP_CURSOR_BYPASS_2: REMOVE_FROM_FB / RESTORE_TO_FB) */
    unsigned on_writes = dev.cursor_on_writes;
    CHECK_EQ(vmware_port_damage_begin(port, 210, 310, 20, 20), 0);
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_REMOVE_FROM_FB);
    CHECK_EQ(vmware_port_damage_end(port, 210, 310, 20, 20), 0);
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_RESTORE_TO_FB);
    CHECK_EQ(dev.cursor_on_writes, on_writes + 2);
    draw(600, 600, 10, 10, 2); /* away from the cursor: no cursor register write */
    CHECK_EQ(dev.cursor_on_writes, on_writes + 2);
    CHECK_EQ(vmware_port_cursor_show(port, false), 0);
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_HIDE);
    CHECK_EQ(vmware_port_cursor_show(port, true), 0);
    /* alpha cursor (SVGA_CAP_ALPHA_CURSOR) */
    static uint32_t argb[48 * 40];
    for (unsigned k = 0; k < 48 * 40; k++) argb[k] = pseudo(k + 77);
    CHECK_EQ(vmware_port_cursor_argb(port, 48, 40, 47, 1, argb), 0);
    CHECK_EQ(dev.alpha_defs, 1);
    CHECK(dev.cur.alpha);
    CHECK_EQ(dev.cur.w, 48); CHECK_EQ(dev.cur.h, 40); CHECK_EQ(dev.cur.hot_x, 47); CHECK_EQ(dev.cur.hot_y, 1);
    CHECK(!memcmp(dev.cur.argb, argb, sizeof(argb)));
    CHECK_EQ(vmware_port_cursor_argb(port, 65, 40, 0, 0, argb), -EOPNOTSUPP); /* MAX_CURS 64: declined */
    CHECK_EQ(vmware_port_cursor_argb(port, 48, 40, 48, 0, argb), -EINVAL);
    /* back to a two-colour cursor */
    CHECK_EQ(vmware_port_cursor_image(port, cur_src, cur_mask, 1, 2), 0);
    CHECK(!dev.cur.alpha);
    check_cursor_image(0xa0b0c0, 0x102030, 32);
    digest("cursor");

    /* TrueColor: the port's palette is the pseudocolour one (xddx_port.h) */
    uint8_t rgb[3 * 4] = {1, 2, 3, 40, 50, 60, 70, 80, 90, 250, 251, 252};
    CHECK_EQ(vmware_port_palette(port, 10, 4, rgb), -EOPNOTSUPP);
    CHECK_EQ(vmware_port_dpms(port, 1), -EOPNOTSUPP); /* no xf86DPMSInit on the legacy path */
    CHECK_EQ(vmware_port_blank(port, true), 0);
    CHECK_EQ(vmware_port_blank(port, false), 0);
    digest("palette");

    /* LeaveVT: every saved SVGA and VGA register comes back */
    CHECK_EQ(vmware_port_leave(port), 0);
    CHECK_EQ(info().state, XDDX_AWAY);
    CHECK_EQ(dev.enable, before.enable); CHECK_EQ(dev.width, before.width); CHECK_EQ(dev.height, before.height);
    CHECK_EQ(dev.bpp, before.bpp);
    CHECK_EQ(dev.id, before.id); /* SavedReg.svga_reg_id: ID_0 as the device powered up */
    CHECK_EQ(dev.config_done, 0); /* VMWAREStopFIFO: the FIFO was off before the driver */
    CHECK_EQ(dev.maps[XDDX_MAP_REGISTERS], dev.unmaps[XDDX_MAP_REGISTERS]);
    /* upstream: the cursor registers were saved before hwCursor was known
     * (VMWARESave from PreInit), so they restore as zero, hidden */
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_HIDE);
    check_vga_restored(false);
    digest("LeaveVT");
    /* EnterVT */
    CHECK_EQ(vmware_port_enter(port, &l, &m), 0);
    CHECK_EQ(info().state, XDDX_ACTIVE);
    CHECK_EQ(dev.id, SVGA_ID_2); /* suspensionSavedRegId */
    CHECK_EQ(dev.width, 1024); CHECK_EQ(dev.height, 768);
    check_fifo_configured(MODEL_FIFO_NUM_REGS);
    draw(10, 10, 30, 30, 3);
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK(shown(10, 10, 30, 30));
    digest("EnterVT");

    /* a smaller mode is a new server generation of its own virtual size */
    const struct xddx_mode m2 = {800, 600, 0};
    const struct xddx_layout l2 = {32, 24, 800};
    CHECK_EQ(vmware_port_enter(port, &l2, &m2), 0);
    i = info();
    CHECK_EQ(i.width, 800); CHECK_EQ(i.height, 600); CHECK_EQ(i.pitch_bytes, 3200);
    CHECK_EQ(dev.width, 800); CHECK_EQ(dev.height, 600);
    CHECK_EQ(i.extensions, 1); /* the closed generation's extension was closed first */
    draw(700, 500, 100, 100, 4);
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK(shown(700, 500, 100, 100));
    digest("mode");

    CHECK_EQ(vmware_port_close(port), 0);
    CHECK_EQ(info().state, XDDX_CLOSED);
    CHECK_EQ(info().extensions, 0);
    CHECK_EQ(dev.enable, before.enable); CHECK_EQ(dev.width, before.width); CHECK_EQ(dev.config_done, 0);
    check_vga_restored(false);
    digest("CloseScreen");
    finish();
}

/* ---- stock QEMU v11: legacy 2D without pitch lock or extended FIFO ---- */
static void test_qemu(void)
{
    scenario = "qemu-v11 1024x768x32";
    start(SVGA_QEMU_V11, 0, 0, NULL, 0); /* VGA text mode before the driver */
    snapshot_vga();
    const struct xddx_layout l = {32, 24, 1024};
    const struct xddx_mode m = {1024, 768, 0};
    int e = vmware_port_enter(port, &l, &m);
    CHECK_EQ(e, 0);
    if (e) fprintf(stderr, "  enter %d log %s\n", e, dev.last_log);
    struct vmware_info i = info();
    CHECK_EQ(i.capabilities, dev.caps);
    CHECK(i.hw_cursor); CHECK(!i.alpha_cursor);
    CHECK_EQ(count_writes(SVGA_REG_PITCHLOCK, 0), 0); /* no SVGA_CAP_PITCHLOCK (vmware.c:881-882) */
    check_fifo_configured(4); /* no SVGA_CAP_EXTENDED_FIFO: four registers (vmware.c:1081-1082) */
    CHECK_EQ(dev.enable, 1); CHECK_EQ(dev.width, 1024); CHECK_EQ(dev.height, 768);
    CHECK_EQ(i.fb_size, dev.vram_bytes); /* QEMU's FB_SIZE is the whole VRAM */
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK(shown(0, 0, 1024, 768));
    digest("ScreenInit");
    draw(1, 2, 300, 200, 5);
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK(shown(1, 2, 300, 200));
    /* FIFO wrap: 64 KiB FIFO, 20-byte updates; the driver syncs when full
     * (vmwareWriteWordToFIFO) */
    unsigned updates = dev.updates, syncs = dev.syncs;
    for (unsigned k = 0; k < 5000; k++) {
        int x = (int)(k % 1000), y = (int)(k % 700);
        CHECK_EQ(vmware_port_damage_end(port, x, y, 7, 3), 0);
    }
    CHECK(dev.syncs > syncs);
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK_EQ(dev.updates, updates + 5000);
    digest("wrap");
    cursor_pattern(3);
    CHECK_EQ(vmware_port_cursor_image(port, cur_src, cur_mask, 0, 0), 0);
    CHECK_EQ(vmware_port_cursor_colors(port, 0x000000, 0xffffff), 0);
    check_cursor_image(0xffffff, 0x000000, 32);
    CHECK_EQ(vmware_port_cursor_move(port, 50, 60), 0);
    CHECK_EQ(vmware_port_cursor_show(port, true), 0);
    CHECK_EQ(dev.cursor_on, 1); CHECK_EQ(dev.cursor_x, 50); CHECK_EQ(dev.cursor_y, 60);
    CHECK_EQ(vmware_port_damage_begin(port, 40, 40, 30, 30), 0);
    CHECK_EQ(dev.cursor_on, 1); /* QEMU keeps "on" for REMOVE_FROM_FB (vmware_vga.c:1080-1083) */
    CHECK_EQ(vmware_port_damage_end(port, 40, 40, 30, 30), 0);
    static uint32_t argb[16];
    CHECK_EQ(vmware_port_cursor_argb(port, 4, 4, 0, 0, argb), -EOPNOTSUPP); /* no SVGA_CAP_ALPHA_CURSOR */
    digest("cursor");
    CHECK_EQ(vmware_port_leave(port), 0);
    CHECK_EQ(dev.enable, 0); CHECK_EQ(dev.config_done, 0);
    check_vga_restored(true); /* text mode: fonts went through the A0000h window */
    CHECK(dev.maps[XDDX_MAP_VGA] > 0);
    CHECK_EQ(vmware_port_enter(port, &l, &m), 0);
    CHECK_EQ(vmware_port_close(port), 0);
    check_vga_restored(true);
    /* every register access was one QEMU implements: no "Bad register" */
    CHECK_EQ(dev.guest_errors, 0);
    digest("close");
    finish();
}

/* ---- protocol variant: 8-bit emulation, topology, Xinerama ---- */
static void test_variant(unsigned bpp, unsigned depth)
{
    static char name[48];
    snprintf(name, sizeof(name), "variant %u bpp", bpp);
    scenario = name;
    start(SVGA_VARIANT, 1024, 768, NULL, 0);
    const struct xddx_layout l = {bpp, depth, 1024};
    const struct xddx_mode m = {1024, 768, 0};
    int e = vmware_port_enter(port, &l, &m);
    CHECK_EQ(e, 0);
    if (e) fprintf(stderr, "  enter %d log %s\n", e, dev.last_log);
    struct vmware_info i = info();
    CHECK_EQ(dev.bpp, bpp); CHECK_EQ(i.bpp, bpp); CHECK_EQ(i.depth, depth);
    CHECK_EQ(i.pitch_bytes, 1024 * bpp / 8);
    CHECK(i.xinerama);         /* SVGA_CAP_MULTIMON: VMware Xinerama on */
    CHECK_EQ(i.extensions, 2); /* VMWARE_CTRL and the VMware Xinerama extension */
    /* SVGA_FIFO_CAP_VIDEO|ESCAPE in the extended FIFO: the Xv overlay adaptor
     * is registered (vmwarevideo.c:420-426); no CiukiOS client dispatches it */
    CHECK(i.video);
    /* vmwareNextXineramaState: one display covering the mode, then the
     * invalid display id */
    CHECK_EQ(dev.num_guest_displays, 1);
    CHECK(dev.display[0].set); CHECK_EQ(dev.display[0].primary, 1);
    CHECK_EQ(dev.display[0].x, 0); CHECK_EQ(dev.display[0].y, 0);
    CHECK_EQ(dev.display[0].w, 1024); CHECK_EQ(dev.display[0].h, 768);
    CHECK_EQ(dev.display_id, SVGA_INVALID_DISPLAY_ID);
    draw(3, 4, 50, 60, 9);
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK(shown(3, 4, 50, 60));
    cursor_pattern(11);
    e = vmware_port_cursor_image(port, cur_src, cur_mask, 0, 0);
    if (bpp == 8) CHECK_EQ(e, -EOPNOTSUPP); /* vmwareUseHWCursor: bitsPerPixel > 8 */
    else {
        CHECK_EQ(e, 0);
        CHECK_EQ(vmware_port_cursor_colors(port, 0x0000, 0xffff), 0);
        check_cursor_image(0xffff, 0x0000, bpp);
    }
    /* palette registers (VMWARELoadPalette, xf86HandleColormaps with 8
     * significant bits) for the pseudocolour visual only */
    uint8_t rgb[12] = {9, 8, 7, 6, 5, 4, 200, 201, 202, 255, 128, 0};
    e = vmware_port_palette(port, 10, 4, rgb);
    if (bpp == 8) {
        CHECK_EQ(e, 0);
        for (unsigned k = 0; k < 12; k++) CHECK_EQ(dev.palette[30 + k], rgb[k]);
    } else CHECK_EQ(e, -EOPNOTSUPP);
    digest("enter");
    CHECK_EQ(vmware_port_close(port), 0);
    CHECK_EQ(info().extensions, 0);
    CHECK_EQ(dev.bpp, 32); /* SavedReg bits per pixel */
    finish();
}
static void test_static_xinerama(void)
{
    scenario = "variant static Xinerama 1600x1200";
    const struct xddx_option o[] = {{"StaticXinerama", "800x1200+0+0;800x1200+800+0"}};
    start(SVGA_VARIANT, 1024, 768, o, 1);
    const struct xddx_layout l = {32, 24, 1600};
    const struct xddx_mode m = {1600, 1200, 0};
    int e = vmware_port_enter(port, &l, &m);
    CHECK_EQ(e, 0);
    if (e) fprintf(stderr, "  enter %d log %s\n", e, dev.last_log);
    CHECK(info().xinerama);
    /* VMWAREParseTopologyString: two static outputs, pushed after the mode */
    CHECK_EQ(dev.num_guest_displays, 2);
    CHECK_EQ(dev.display[0].primary, 1); CHECK_EQ(dev.display[1].primary, 0);
    CHECK_EQ(dev.display[0].x, 0); CHECK_EQ(dev.display[0].w, 800); CHECK_EQ(dev.display[0].h, 1200);
    CHECK_EQ(dev.display[1].x, 800); CHECK_EQ(dev.display[1].y, 0);
    CHECK_EQ(dev.display[1].w, 800); CHECK_EQ(dev.display[1].h, 1200);
    CHECK_EQ(dev.display_id, SVGA_INVALID_DISPLAY_ID);
    digest("enter");
    CHECK_EQ(vmware_port_close(port), 0);
    finish();
}

/* ---- the firmware's frame kept (PATCHES.md item 6) ---- */
static void test_attach(void)
{
    scenario = "attach 1024x768";
    start(SVGA_VBOX, 1024, 768, NULL, 0);
    for (unsigned k = 0; k < 4096u * 768u / 4; k++) memcpy(dev.vram + 4 * k, &(uint32_t){pseudo(k)}, 4);
    const struct xddx_layout l = {32, 24, 1024};
    const struct xddx_mode m = {1024, 768, 0};
    CHECK_EQ(vmware_port_mode_valid(0x0405, &l, &m, 0), 0);
    CHECK_EQ(vmware_port_attach(port, &l, &m), 0);
    struct vmware_info i = info();
    CHECK(i.scanout_kept);
    CHECK_EQ(i.width, 1024); CHECK_EQ(i.height, 768);
    bool kept = true;
    for (unsigned k = 0; k < 4096u * 768u / 4; k++) {
        uint32_t v;
        memcpy(&v, dev.vram + 4 * k, 4);
        if (v != pseudo(k)) { kept = false; break; }
    }
    CHECK(kept);
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK(shown(0, 0, 1024, 768)); /* the full-screen update shows the kept frame */
    digest("attach");
    /* leave and attach again: EnterVT of the attached screen */
    CHECK_EQ(vmware_port_leave(port), 0);
    CHECK_EQ(vmware_port_attach(port, &l, &m), 0);
    CHECK_EQ(info().state, XDDX_ACTIVE);
    /* an explicit mode afterwards is a new generation that clears */
    const struct xddx_mode m2 = {800, 600, 0};
    const struct xddx_layout l2 = {32, 24, 800};
    CHECK_EQ(vmware_port_enter(port, &l2, &m2), 0);
    CHECK(!info().scanout_kept);
    CHECK_EQ(vmware_port_close(port), 0);
    finish();

    scenario = "attach 640x480 firmware";
    start(SVGA_VBOX, 640, 480, NULL, 0);
    const struct xddx_mode small = {640, 480, 0};
    const struct xddx_layout ls = {32, 24, 640};
    CHECK_EQ(vmware_port_attach(port, &ls, &small), -EINVAL); /* below the driver's 800x600 default */
    const struct xddx_layout l8 = {32, 24, 800};
    const struct xddx_mode m8 = {800, 600, 0};
    CHECK_EQ(vmware_port_attach(port, &l8, &m8), 0);
    CHECK_EQ(info().width, 800); CHECK_EQ(info().height, 600); /* max(current, 800x600) */
    digest("attach");
    CHECK_EQ(vmware_port_close(port), 0);
    finish();
}

/* ---- refusals and faults ---- */
static void test_refusals(void)
{
    const struct xddx_layout l = {32, 24, 1024};
    const struct xddx_mode m = {1024, 768, 0};

    scenario = "FIFO mapping refused";
    start(SVGA_VBOX, 800, 600, NULL, 0);
    snapshot_vga();
    dev.refuse_fifo_map = true;
    CHECK(vmware_port_enter(port, &l, &m) != 0);
    CHECK_EQ(info().state, XDDX_CLOSED);
    CHECK_EQ(dev.config_done, 0); CHECK_EQ(dev.width, 800); CHECK_EQ(dev.enable, 1);
    CHECK_EQ(dev.maps[XDDX_MAP_FRAMEBUFFER], 0);
    digest("refused");
    dev.refuse_fifo_map = false;
    CHECK_EQ(vmware_port_enter(port, &l, &m), 0); /* the device is usable afterwards */
    CHECK_EQ(vmware_port_close(port), 0);
    finish();

    scenario = "framebuffer mapping refused";
    start(SVGA_VBOX, 800, 600, NULL, 0);
    snapshot_vga();
    dev.refuse_fb_map = true;
    CHECK(vmware_port_enter(port, &l, &m) != 0);
    CHECK_EQ(info().state, XDDX_CLOSED);
    /* the mode was set before VMWAREMapMem: LeaveVT restored it */
    CHECK_EQ(dev.width, 800); CHECK_EQ(dev.height, 600); CHECK_EQ(dev.config_done, 0);
    check_vga_restored(false);
    digest("refused");
    dev.refuse_fb_map = false;
    CHECK_EQ(vmware_port_enter(port, &l, &m), 0);
    CHECK_EQ(vmware_port_close(port), 0);
    finish();

    scenario = "wedged device";
    start(SVGA_VBOX, 800, 600, NULL, 0);
    CHECK_EQ(vmware_port_enter(port, &l, &m), 0);
    CHECK_EQ(vmware_port_sync(port), 0);
    dev.wedged = true;
    uint64_t t0 = dev.now_us;
    CHECK_EQ(vmware_port_damage_end(port, 0, 0, 10, 10), 0);
    CHECK_EQ(vmware_port_sync(port), -ETIMEDOUT);
    CHECK(vmware_port_fault(port) != NULL);
    CHECK(dev.now_us - t0 >= ENGINE_BUDGET_US && dev.now_us - t0 < 4 * ENGINE_BUDGET_US);
    CHECK_EQ(vmware_port_update_all(port), -ETIMEDOUT); /* latched: nothing more is queued */
    CHECK_EQ(vmware_port_fifo_release(port), -ETIMEDOUT);
    t0 = dev.now_us;
    vmware_port_close(port); /* VMWARERestore's wait is bounded as well */
    CHECK(dev.now_us - t0 < 4 * ENGINE_BUDGET_US);
    CHECK_EQ(info().state, XDDX_CLOSED);
    CHECK_EQ(dev.width, 800);
    digest("bounded");
    dev.wedged = false;
    finish();

    scenario = "FIFO hand-over";
    start(SVGA_VBOX, 800, 600, NULL, 0);
    CHECK_EQ(vmware_port_enter(port, &l, &m), 0);
    cursor_pattern(1);
    CHECK_EQ(vmware_port_cursor_image(port, cur_src, cur_mask, 0, 0), 0);
    draw(0, 0, 16, 16, 6);
    CHECK_EQ(vmware_port_fifo_release(port), 0);
    CHECK_EQ(dev.config_done, 0);
    CHECK(shown(0, 0, 16, 16)); /* drained before the hand-over */
    CHECK_EQ(dev.maps[XDDX_MAP_REGISTERS], dev.unmaps[XDDX_MAP_REGISTERS]);
    CHECK_EQ(dev.width, 1024); CHECK_EQ(dev.enable, 1); /* the mode stays */
    CHECK_EQ(vmware_port_fifo_release(port), 0); /* no-op */
    CHECK_EQ(vmware_port_damage_end(port, 0, 0, 1, 1), -EBUSY);
    /* PATCHES.md item 11: position and visibility are cursor registers
     * only, also while lent; the FIFO stays disabled and untouched. */
    unsigned commands = dev.commands;
    CHECK_EQ(vmware_port_cursor_move(port, 40, 30), 0);
    CHECK_EQ(vmware_port_cursor_show(port, true), 0);
    CHECK_EQ(dev.cursor_on, 1); CHECK_EQ(dev.cursor_x, 40); CHECK_EQ(dev.cursor_y, 30);
    CHECK_EQ(vmware_port_cursor_show(port, false), 0);
    CHECK_EQ(dev.cursor_on, 0);
    CHECK_EQ(dev.config_done, 0); CHECK_EQ(dev.commands, commands);
    CHECK_EQ(vmware_port_cursor_image(port, cur_src, cur_mask, 0, 0), -EBUSY); /* a FIFO command */
    CHECK_EQ(vmware_port_leave(port), -EBUSY);
    CHECK(info().fifo_releases >= 1);
    digest("release");
    /* another FIFO user would program the FIFO here */
    memset(dev.fifo, 0x5a, 64);
    CHECK_EQ(vmware_port_fifo_reclaim(port), 0);
    check_fifo_configured(MODEL_FIFO_NUM_REGS);
    CHECK_EQ(vmware_port_cursor_image(port, cur_src, cur_mask, 0, 0), 0);
    CHECK_EQ(vmware_port_update_all(port), 0);
    CHECK_EQ(vmware_port_sync(port), 0);
    CHECK(shown(0, 0, 1024, 768));
    digest("reclaim");
    CHECK_EQ(vmware_port_close(port), 0);
    finish();
}

static void test_modes(void)
{
    scenario = "mode limits";
    const struct xddx_layout l = {32, 24, 1024};
    CHECK_EQ(vmware_port_mode_valid(0x0405, &l, &(struct xddx_mode){1024, 768, 0}, 16384), 0);
    CHECK_EQ(vmware_port_mode_valid(0x0405, &l, &(struct xddx_mode){1280, 768, 0}, 16384), -EINVAL); /* wider than the pitch */
    CHECK_EQ(vmware_port_mode_valid(0x0405, &l, &(struct xddx_mode){1024, 100, 0}, 16384), -EINVAL); /* minHeight 128 */
    CHECK_EQ(vmware_port_mode_valid(0x0405, &l, &(struct xddx_mode){1024, 768, 0}, 2048), -EINVAL);  /* 3 MiB > 2 MiB */
    CHECK_EQ(vmware_port_mode_valid(0x0405, &(struct xddx_layout){24, 32, 1024}, &(struct xddx_mode){1024, 768, 0}, 0), -EINVAL);
    CHECK_EQ(vmware_port_mode_valid(0x1234, &l, &(struct xddx_mode){1024, 768, 0}, 0), -EINVAL);
    /* a PCI id outside VMwareDeviceMatch */
    dev_init(&dev, SVGA_VBOX, 800, 600);
    services = dev_services_template;
    services.ctx = &dev;
    struct xddx_pci pci = {.vendor=0x15ad, .device=0x0406, .revision=0, .bar0=DEV_IO, .primary=true};
    struct xddx *other = NULL;
    CHECK_EQ(vmware_port_open(&pci, &services, NULL, 0, &other), -ENODEV);
    CHECK(other == NULL);
    dev_free_all(&dev);
}

int main(int argc, char **argv)
{
    print_digests = argc > 1 && !strcmp(argv[1], "--digests");
    test_modes();
    test_vbox();
    test_qemu();
    test_variant(32, 24);
    test_variant(16, 16);
    test_variant(8, 8);
    test_static_xinerama();
    test_attach();
    test_refusals();
    fprintf(stderr, "%u checks, %u failures\n", checks, failures);
    if (failures) return 1;
    fprintf(stderr, "VMware DDX port: PASS\n");
    return 0;
}
