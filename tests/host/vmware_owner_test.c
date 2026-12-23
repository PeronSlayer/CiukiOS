/* Host gate of the SVGA II 2D owner glue (fx-svga round 3):
 * src/kernel/drivers/video/vmwaresvga/ddx.c on the real X.Org VMware DDX
 * port (xf86-video-vmware 13.4.0 legacy path on xddx) against the SVGA II
 * model of vmware_ddx_model.h.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 *   attach    the firmware frame (1024x768x32) kept, the mode registers the
 *             same, the FIFO drained and lent to the presenter (CONFIG_DONE
 *             0): the presenter's CPU writes reach the host's screen by
 *             framebuffer traces (svga_reg.h:1059-1063; modelled here: the
 *             model only updates its screen on SVGA_CMD_UPDATE, so the test
 *             applies the trace rule itself and asserts the FIFO disabled
 *             at every presenter write);
 *   cursor    one FIFO window per definition (VMWAREInitFIFO,
 *             SVGA_CMD_DEFINE_CURSOR, drain, VMWAREStopFIFO), the AND/XOR
 *             image equal to the CiukiOS cursor, the re-base callback once;
 *             position and visibility by cursor registers only;
 *   update    a damage window (SVGA_CMD_UPDATE) and a full update;
 *   3D lend   design S3: cursor hidden, everything else -EBUSY, the 3D
 *             owner's FIFO use simulated, reclaim (cursor redefined, full
 *             update, lent to the presenter again);
 *   stop      LeaveVT: every saved register back, then EnterVT;
 *   qemu      stock QEMU v11 profile (no extended FIFO, 64 KiB FIFO);
 *   refusals  a 640x480 frame (no device access), a 16-bit frame on a
 *             32-bit host, the VGA window refused (the kernel's services),
 *             a wedged device (bounded, no CPU safety);
 *   vmware    fx-vmsvga: the VMware Workstation 26.0.1 capability word; the
 *             ninth window of the beta.1 install, its SYNCs answered BUSY 0
 *             before the FIFO is empty (PATCHES.md item 12: the release
 *             syncs again until NEXT_CMD == STOP); a FIFO that never empties
 *             (bounded by the budget, or by count with a clock that stands
 *             still; the failure record names the operation and the word
 *             not consumed);
 *   measure   device work of each owner operation (--measure prints it). */
#include <errno.h>
#include "vmware_ddx_model.h"
#include "../../src/kernel/drivers/video/vmwaresvga/ddx.h"

static unsigned failures, checks;
static const char *scenario = "";
#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, scenario, #cond); } } while (0)
#define CHECK_EQ(a, b) do { checks++; long long a_ = (long long)(a), b_ = (long long)(b); if (a_ != b_) { failures++; \
    fprintf(stderr, "FAIL %s:%d [%s] %s = %lld (0x%llx), expected %s = %lld (0x%llx)\n", __FILE__, __LINE__, scenario, \
            #a, a_, a_, #b, b_, b_); } } while (0)
#define ENGINE_BUDGET_US 500000u

static struct svga dev;
static struct xddx_services services;
static struct vmsvga_ddx d;
static struct vmsvga_ddx_arena arena;
static struct fb_device fb;
static struct xddx_pci pci;
static unsigned returned_calls, vga_refusals, live;
static bool print_measure;

static uint64_t frozen_at;
static uint64_t frozen_now(void *ctx) { (void)ctx; return frozen_at; }
static void no_delay(void *ctx, unsigned us) { (void)ctx; (void)us; }
static int returned(void *ctx) { CHECK(ctx == &d); CHECK_EQ(dev.config_done, 0); returned_calls++; return 0; }
static void *arena_alloc(void *ctx, size_t bytes)
{ (void)ctx; void *p = vmsvga_ddx_arena_alloc(&arena, bytes); if (p) live++; return p; }
static void arena_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; if (p) live--; vmsvga_ddx_arena_free(&arena, p); }
/* The kernel's services refuse the A0000h window (driver.c sv_map). */
static int map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    if (kind == XDDX_MAP_VGA) { vga_refusals++; return -22; }
    return dev_map(ctx, kind, physical, bytes, out);
}

static void setup(enum svga_profile profile, unsigned w, unsigned h)
{
    dev_init(&dev, profile, w, h);
    services = dev_services_template;
    services.ctx = &dev;
    services.alloc = arena_alloc; services.free = arena_free; services.map = map;
    memset(&d, 0, sizeof(d));
    d.services = &services; d.fifo_returned = returned; d.fifo_ctx = &d;
    returned_calls = vga_refusals = 0;
    pci = (struct xddx_pci){.vendor=0x15ad, .device=0x0405, .revision=0, .bar0=DEV_IO, .primary=true};
    pci.bar[0] = DEV_IO; pci.bar_bytes[0] = 16;
    pci.bar[1] = DEV_FB; pci.bar_bytes[1] = dev.vram_bytes;
    pci.bar[2] = DEV_FIFO; pci.bar_bytes[2] = dev.fifo_bytes;
    unsigned pitch = profile == SVGA_QEMU_V11 ? w * 4 : w * 4;
    fb = (struct fb_device){.width = w, .height = h, .pitch = pitch, .size = pitch * h, .phys = DEV_FB, .mapped = dev.vram,
        .bpp = 32, .red_size = 8, .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8, .blue_pos = 0,
        .present = true};
}
static void finish(void)
{
    vmsvga_ddx_close(&d);
    CHECK_EQ(live, 0);
    CHECK_EQ(arena.in_use, 0);
    vmsvga_ddx_arena_trim(&arena);
    CHECK(!arena.bytes);
    for (unsigned k = 0; k < 2; k++) CHECK_EQ(dev.maps[k], dev.unmaps[k]);
    CHECK(!dev.bad_access); CHECK(!dev.bad_map);
    if (dev.bad_access || dev.bad_map) fprintf(stderr, "  unexpected: %s\n", dev.bad_what);
    CHECK_EQ(dev.bad_commands, 0);
    CHECK_EQ(dev.update_out_of_bounds, 0);
    for (unsigned i = 0; i < DEV_GUARD; i++) if (dev.vram[dev.vram_bytes + i] != 0xA5) { CHECK(!"guard written"); break; }
    dev_free_all(&dev);
}
static uint32_t pseudo(unsigned i) { return (i * 2654435761u) ^ (i >> 3) ^ 0x5a5a5a5au; }
static void firmware_frame(void)
{
    for (unsigned k = 0; k < fb.size / 4; k++) memcpy(dev.vram + 4 * k, &(uint32_t){pseudo(k)}, 4);
    memcpy(dev.screen, dev.vram, fb.size); /* the firmware's traced frame is on screen */
}
static bool frame_kept(void)
{
    for (unsigned k = 0; k < fb.size / 4; k++) {
        uint32_t v;
        memcpy(&v, dev.vram + 4 * k, 4);
        if (v != pseudo(k)) return false;
    }
    return true;
}
static bool shown(unsigned x, unsigned y, unsigned w, unsigned h)
{
    for (unsigned row = y; row < y + h; row++)
        if (memcmp(dev.screen + (size_t)row * fb.pitch + x * 4u, dev.vram + (size_t)row * fb.pitch + x * 4u, w * 4u))
            return false;
    return true;
}
/* The presenter's CPU drawing: with the FIFO disabled the device traces the
 * guest frame (svga_reg.h:1059-1063), which the model leaves to the test. */
static uint64_t cpu_bytes;
static void present(unsigned x, unsigned y, unsigned w, unsigned h, unsigned seed)
{
    CHECK(vmsvga_ddx_cpu_ready(&d));
    CHECK_EQ(dev.config_done, 0);
    for (unsigned row = y; row < y + h; row++)
        for (unsigned col = x; col < x + w; col++)
            memcpy(dev.vram + (size_t)row * fb.pitch + col * 4u, &(uint32_t){pseudo(seed + row * 4099 + col)}, 4);
    cpu_bytes += (uint64_t)w * h * 4;
    if (!dev.config_done) /* traces */
        for (unsigned row = y; row < y + h; row++)
            memcpy(dev.screen + (size_t)row * fb.pitch + x * 4u, dev.vram + (size_t)row * fb.pitch + x * 4u, w * 4u);
}

/* AND/XOR scanlines the device received against the CiukiOS cursor. */
static bool dbit(const uint32_t *words, unsigned stride_words, unsigned x, unsigned y)
{
    uint32_t word = words[y * stride_words + x / 32];
    uint8_t byte = (uint8_t)(word >> (8 * ((x % 32) / 8)));
    return byte >> (7 - x % 8) & 1;
}
static void check_cursor(const struct accel_cursor *c)
{
    CHECK_EQ(dev.cur.w, 64); CHECK_EQ(dev.cur.h, 64);
    CHECK_EQ(dev.cur.and_depth, 1); CHECK_EQ(dev.cur.xor_depth, 32);
    CHECK_EQ(dev.cur.hot_x, 0); CHECK_EQ(dev.cur.hot_y, 0);
    unsigned wrong = 0;
    for (unsigned y = 0; y < 64; y++)
        for (unsigned x = 0; x < 64; x++) {
            bool in = x < 32 && y < 32;
            bool m = in && (c->mask[y] >> (31 - x) & 1), s = in && (c->image[y] >> (31 - x) & 1);
            uint32_t want = m ? (s ? c->foreground : c->background) & 0xffffffu : 0;
            if (dbit(dev.cur.and_mask, 2, x, y) != !m) wrong++;
            if (dev.cur.xor_mask[y * 64 + x] != want) wrong++;
        }
    CHECK_EQ(wrong, 0);
}
static struct accel_cursor arrow(unsigned seed)
{
    struct accel_cursor c = {0};
    for (unsigned y = 0; y < 32; y++) { c.mask[y] = pseudo(seed + y); c.image[y] = pseudo(seed + 100 + y); }
    c.foreground = 0x00ffffff; c.background = 0x00102030;
    return c;
}

/* ---- device work per operation (the measurement) ---- */
struct work { unsigned idx, wr, rd, busy, cmds, words, updates, defs; uint64_t cpu; };
static struct work mark;
static unsigned mark_event;
static uint64_t mark_cpu;
static void begin(void)
{
    mark_event = dev.events; mark_cpu = cpu_bytes;
    mark = (struct work){.busy = dev.busy_reads, .cmds = dev.commands, .updates = dev.updates, .defs = dev.cursor_defs};
}
static struct work end(const char *what)
{
    struct work w = {0};
    for (unsigned i = mark_event; i < dev.events; i++) {
        const struct dev_event *e = &dev.trace[i];
        if (e->kind == T_IDX) w.idx++;
        else if (e->kind == T_VAL_W) w.wr++;
        else if (e->kind == T_VAL_R) w.rd++;
        else if (e->kind == T_CMD) {
            if (e->reg == SVGA_CMD_UPDATE) w.words += 5;
            else if (e->reg == SVGA_CMD_DEFINE_CURSOR) {
                uint32_t cw = e->value >> 16, ch = e->value & 0xffff;
                w.words += 8 + ((cw + 31) / 32) * ch + ((cw * dev.bpp + 31) / 32) * ch;
            } else if (e->reg == SVGA_CMD_DEFINE_ALPHA_CURSOR) w.words += 6 + (e->value >> 16) * (e->value & 0xffff);
        }
    }
    w.busy = dev.busy_reads - mark.busy; w.cmds = dev.commands - mark.cmds;
    w.updates = dev.updates - mark.updates; w.defs = dev.cursor_defs - mark.defs;
    w.cpu = cpu_bytes - mark_cpu;
    if (print_measure)
        printf("MEASURE ddx [%s] %-26s index_writes=%u reg_writes=%u reg_reads=%u busy_reads=%u fifo_cmds=%u fifo_words=%u "
               "cpu_bytes=%llu\n", scenario, what, w.idx, w.wr, w.rd, w.busy, w.cmds, w.words, (unsigned long long)w.cpu);
    return w;
}

static void test_owner(enum svga_profile profile, const char *name)
{
    scenario = name;
    setup(profile, 1024, 768);
    firmware_frame();
    struct svga before = dev; before.trace = NULL;
    struct xddx_layout l; struct xddx_mode m;
    CHECK(vmsvga_ddx_describe(&fb, dev.vram_bytes, &l, &m));
    CHECK_EQ(l.bpp, 32); CHECK_EQ(l.depth, 24); CHECK_EQ(l.pitch_pixels, 1024);
    begin();
    CHECK_EQ(vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes), 0);
    end("start (attach + lend)");
    CHECK(!strcmp(d.reason, "active"));
    CHECK_EQ(d.fifo, VMSVGA_DDX_FIFO_PRESENTER);
    CHECK(vmsvga_ddx_cpu_ready(&d));
    CHECK_EQ(dev.config_done, 0); CHECK_EQ(dev.enable, 1);
    CHECK_EQ(dev.width, 1024); CHECK_EQ(dev.height, 768); CHECK_EQ(dev.bpp, 32);
    CHECK(frame_kept());
    CHECK(shown(0, 0, 1024, 768));
    CHECK_EQ(returned_calls, 1);
    CHECK_EQ(dev.maps[XDDX_MAP_REGISTERS], dev.unmaps[XDDX_MAP_REGISTERS]); /* VMWAREStopFIFO unmapped */
    CHECK(vga_refusals >= 1); /* vgaHWSaveFonts asked, refused, the graphics mode saved nothing */
    unsigned caps = vmsvga_ddx_capabilities(&d);
    CHECK_EQ(caps, 2u);

    /* the presenter draws: traced, no device command */
    begin();
    present(100, 100, 64, 64, 1);
    struct work w = end("fill 64x64 (presenter CPU)");
    CHECK_EQ(w.wr + w.rd + w.cmds, 0); CHECK_EQ(w.cpu, 64 * 64 * 4);
    CHECK(shown(100, 100, 64, 64));
    begin();
    present(0, 0, 1024, 768, 2);
    w = end("full frame (presenter CPU)");
    CHECK_EQ(w.wr + w.rd + w.cmds, 0);
    CHECK(shown(0, 0, 1024, 768));

    /* the cursor: one window per definition */
    struct accel_cursor c = arrow(3);
    unsigned defs = dev.cursor_defs, windows = d.cost.windows;
    begin();
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), 0);
    w = end("cursor image (FIFO window)");
    CHECK(w.defs >= 1 && w.defs <= 2); /* colours, then the image (vmwareSetCursorColors redefines) */
    CHECK_EQ(d.cost.windows, windows + 1);
    CHECK_EQ(returned_calls, 2);
    CHECK_EQ(dev.config_done, 0);
    CHECK(dev.cursor_defs > defs);
    check_cursor(&c);
    begin();
    CHECK_EQ(vmsvga_ddx_cursor_move(&d, 300, 200), 0); /* hidden: only remembered */
    w = end("cursor move (hidden)");
    CHECK_EQ(w.idx + w.wr, 0);
    begin();
    CHECK_EQ(vmsvga_ddx_cursor_show(&d, true), 0);
    w = end("cursor show");
    CHECK_EQ(w.cmds, 0); CHECK_EQ(dev.config_done, 0);
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_SHOW); CHECK_EQ(dev.cursor_x, 300); CHECK_EQ(dev.cursor_y, 200);
    begin();
    CHECK_EQ(vmsvga_ddx_cursor_move(&d, 310, 205), 0);
    w = end("cursor move (registers)");
    CHECK_EQ(w.cmds, 0); CHECK_EQ(dev.cursor_x, 310); CHECK_EQ(dev.cursor_y, 205); CHECK_EQ(dev.config_done, 0);
    CHECK_EQ(vmsvga_ddx_cursor_move(&d, -64, 0), -EOPNOTSUPP);
    /* presenter drawing under the visible cursor stays traced */
    present(300, 200, 32, 32, 4);
    CHECK(shown(300, 200, 32, 32));
    /* the same colours again: one window, one definition */
    defs = dev.cursor_defs;
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), 0);
    CHECK_EQ(dev.cursor_defs, defs + 1);
    CHECK_EQ(vmsvga_ddx_dpms(&d, 1), -EOPNOTSUPP); /* no DPMS in the legacy path */

    /* damage windows */
    unsigned updates = dev.updates;
    struct fb_rect r = {10, 20, 64, 64};
    begin();
    CHECK_EQ(vmsvga_ddx_update(&d, &r), 0);
    end("update 64x64 (FIFO window)");
    CHECK_EQ(dev.updates, updates + 1);
    CHECK_EQ(dev.last_update[0], 10); CHECK_EQ(dev.last_update[1], 20);
    CHECK_EQ(dev.config_done, 0);
    begin();
    CHECK_EQ(vmsvga_ddx_update(&d, NULL), 0);
    end("update full (FIFO window)");
    CHECK_EQ(dev.last_update[2], 1024); CHECK_EQ(dev.last_update[3], 768);
    CHECK_EQ(vmsvga_ddx_update(&d, &(struct fb_rect){1000, 0, 64, 1}), -EINVAL);

    /* design S3: the FIFO lent to the 3D owner and back */
    begin();
    CHECK_EQ(vmsvga_ddx_lend(&d), 0);
    end("lend to 3D owner");
    CHECK_EQ(d.fifo, VMSVGA_DDX_FIFO_3D);
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_HIDE);
    CHECK_EQ(vmsvga_ddx_capabilities(&d), 0);
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), -EBUSY);
    CHECK_EQ(vmsvga_ddx_cursor_move(&d, 1, 1), -EBUSY);
    CHECK_EQ(vmsvga_ddx_cursor_show(&d, true), -EBUSY);
    CHECK_EQ(vmsvga_ddx_update(&d, NULL), -EBUSY);
    CHECK_EQ(vmsvga_ddx_stop(&d), -EBUSY);
    CHECK_EQ(vmsvga_ddx_lend(&d), 0); /* no-op */
    /* the 3D owner programs the FIFO and leaves it disabled again
     * (vmw_device_fini restores CONFIG_DONE); the host showed 3D frames */
    for (unsigned k = 0; k < 64; k++) dev.fifo[k] = 0x5a5a5a5au;
    memset(dev.screen, 0x33, fb.size);
    defs = dev.cursor_defs; updates = dev.updates;
    begin();
    CHECK_EQ(vmsvga_ddx_reclaim(&d), 0);
    end("reclaim from 3D owner");
    CHECK_EQ(d.fifo, VMSVGA_DDX_FIFO_PRESENTER);
    CHECK_EQ(dev.config_done, 0);
    CHECK(dev.cursor_defs > defs); check_cursor(&c);
    CHECK_EQ(dev.updates, updates + 1);
    CHECK(shown(0, 0, 1024, 768));
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_SHOW); CHECK_EQ(dev.cursor_x, 310);
    CHECK_EQ(vmsvga_ddx_reclaim(&d), 0); /* no-op */

    /* stop: LeaveVT gives back what PreInit saved */
    begin();
    CHECK_EQ(vmsvga_ddx_stop(&d), 0);
    end("stop (reclaim + LeaveVT)");
    CHECK(!d.screen); CHECK(vmsvga_ddx_cpu_ready(&d));
    CHECK_EQ(dev.config_done, 0); CHECK_EQ(dev.enable, before.enable);
    CHECK_EQ(dev.width, before.width); CHECK_EQ(dev.height, before.height); CHECK_EQ(dev.bpp, before.bpp);
    CHECK_EQ(dev.cursor_on, before.cursor_on);
    CHECK_EQ(dev.maps[XDDX_MAP_REGISTERS], dev.unmaps[XDDX_MAP_REGISTERS]);
    CHECK_EQ(vmsvga_ddx_capabilities(&d), 0);
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), -EIO);
    /* start again: EnterVT of the attached screen */
    present(0, 0, 16, 16, 9); /* the presenter drew while stopped (firmware traces) */
    begin();
    CHECK_EQ(vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes), 0);
    end("start again (EnterVT + lend)");
    CHECK_EQ(dev.config_done, 0); CHECK(shown(0, 0, 1024, 768));
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), 0);
    CHECK_EQ(vmsvga_ddx_stop(&d), 0);
    if (print_measure) printf("MEASURE ddx arena_peak=%u bytes (of %u)\n", arena.peak, VMSVGA_DDX_ARENA_BYTES);
    CHECK(arena.peak > 0 && arena.peak < VMSVGA_DDX_ARENA_BYTES);
    CHECK_EQ(arena.refused, 0);
    finish();
}

static void test_refusals(void)
{
    scenario = "640x480 frame";
    setup(SVGA_VBOX, 640, 480);
    struct xddx_layout l; struct xddx_mode m;
    CHECK(!vmsvga_ddx_describe(&fb, dev.vram_bytes, &l, &m));
    CHECK_EQ(vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes), -EOPNOTSUPP);
    CHECK_EQ(dev.events, 0); CHECK(!d.port);
    finish();

    scenario = "16-bit frame, 32-bit host";
    setup(SVGA_VBOX, 1024, 768);
    struct svga before = dev; before.trace = NULL;
    fb.bpp = 16; fb.pitch = 2048; fb.size = 2048 * 768;
    fb.red_size = 5; fb.red_pos = 11; fb.green_size = 6; fb.green_pos = 5; fb.blue_size = 5;
    CHECK(vmsvga_ddx_describe(&fb, dev.vram_bytes, &l, &m));
    int e = vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes);
    CHECK(e != 0);
    CHECK(!d.screen); CHECK(vmsvga_ddx_cpu_ready(&d));
    CHECK_EQ(dev.config_done, 0); CHECK_EQ(dev.enable, before.enable);
    CHECK_EQ(dev.width, before.width); CHECK_EQ(dev.bpp, before.bpp);
    finish();

    scenario = "wedged device";
    setup(SVGA_VBOX, 1024, 768);
    firmware_frame();
    CHECK_EQ(vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes), 0);
    struct accel_cursor c = arrow(5);
    dev.wedged = true;
    uint64_t t0 = dev.now_us;
    e = vmsvga_ddx_cursor_set(&d, &c);
    CHECK_EQ(e, -ETIMEDOUT);
    CHECK(dev.now_us - t0 >= ENGINE_BUDGET_US && dev.now_us - t0 < 4 * ENGINE_BUDGET_US);
    CHECK(d.cost.window_failures >= 1);
    CHECK(!vmsvga_ddx_cpu_ready(&d)); /* the device may be running the FIFO: no CPU safety */
    CHECK_EQ(vmsvga_ddx_capabilities(&d), 0); /* the port's fault is latched */
    t0 = dev.now_us;
    CHECK(vmsvga_ddx_stop(&d) != 0); /* LeaveVT's wait is bounded as well; no idle proof */
    CHECK(dev.now_us - t0 < 4 * ENGINE_BUDGET_US);
    dev.wedged = false;
    finish();

    scenario = "qemu attach 800x600";
    setup(SVGA_QEMU_V11, 800, 600);
    firmware_frame();
    CHECK_EQ(vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes), 0);
    CHECK(frame_kept()); CHECK_EQ(dev.config_done, 0);
    CHECK_EQ(vmsvga_ddx_stop(&d), 0);
    finish();
}

/* fx-vmsvga: the 1.0.0-beta.1 install on VMware Workstation 26.0.1 (image
 * 3d1e65c7, build/codex/vmware-cd-install-serial.txt) lost the 2D owner at
 * its ninth FIFO window: "windows=9 window_failures=1 cursor_images=9
 * reason=ddx_fault". Eight windows (the activation's empty cursor and the
 * desktop's shapes) worked; the ninth definition was sent and SVGA_REG_BUSY
 * read 0 while SVGA_FIFO_STOP had not reached SVGA_FIFO_NEXT_CMD. */
static void test_vmware_busy_before_drained(void)
{
    scenario = "vmware ws: BUSY 0 before the FIFO is empty";
    setup(SVGA_VMWARE_WS, 1024, 768);
    firmware_frame();
    CHECK_EQ(vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes), 0);
    CHECK_EQ(vmsvga_ddx_capabilities(&d), 2u);
    CHECK_EQ(dev.config_done, 0);
    struct accel_cursor c = {0};
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), 0); /* driver.c activation_probe: the empty cursor */
    for (unsigned i = 1; i < 8; i++) { c = arrow(20 + i); CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), 0); }
    CHECK_EQ(d.cost.windows, 8); CHECK_EQ(d.cost.cursor_images, 8); CHECK_EQ(d.cost.window_failures, 0);
    /* Window 9: VMWAREInitFIFO's sync (FIFO still disabled), RedefineCursor's
     * sync and the release's first sync are answered BUSY 0 with the
     * definition still in the FIFO (the same colours: SetCursorColors does
     * not redefine). */
    unsigned defs = dev.cursor_defs, syncs = dev.syncs;
    struct vmware_info info;
    vmware_port_info(d.port, &info);
    uint64_t resynced = info.drains_resynced, resyncs = info.resyncs;
    CHECK_EQ(d.cost.resynced, 0); CHECK_EQ(info.drain.syncs, 1); CHECK_EQ(info.drain.result, 0);
    c = arrow(40);
    dev.stale_syncs = 3;
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), 0);
    CHECK_EQ(dev.stale_answers, 3); CHECK_EQ(dev.stale_syncs, 0);
    CHECK_EQ(d.cost.windows, 9); CHECK_EQ(d.cost.cursor_images, 9); CHECK_EQ(d.cost.window_failures, 0);
    CHECK(vmsvga_ddx_cpu_ready(&d)); CHECK_EQ(d.fifo, VMSVGA_DDX_FIFO_PRESENTER);
    CHECK_EQ(dev.config_done, 0);
    CHECK_EQ(dev.fifo[SVGA_FIFO_NEXT_CMD], dev.fifo[SVGA_FIFO_STOP]); /* consumed before VMWAREStopFIFO */
    CHECK_EQ(dev.cursor_defs, defs + 1); check_cursor(&c);
    CHECK(dev.syncs - syncs >= 4); /* the legacy sync again until the FIFO is empty */
    CHECK(!vmware_port_fault(d.port));
    CHECK_EQ(vmsvga_ddx_capabilities(&d), 2u);
    /* the record of the drain (PATCHES.md item 12) */
    vmware_port_info(d.port, &info);
    CHECK_EQ(info.drain.syncs, 2); CHECK_EQ(info.drain.result, 0);
    CHECK_EQ(info.drain.next_cmd, info.drain.stop); CHECK_EQ(info.drain.pending_word, 0);
    CHECK_EQ(info.drain.min, MODEL_FIFO_NUM_REGS * 4); CHECK_EQ(info.drain.max, dev.fifo_bytes);
    CHECK(info.drain.elapsed_us >= 50); /* one pause between the syncs */
    CHECK_EQ(info.drains_resynced - resynced, 1); CHECK_EQ(info.resyncs - resyncs, 1);
    CHECK_EQ(d.cost.resynced, 1); CHECK_EQ(d.resync.syncs, 2); CHECK_EQ(d.resync.result, 0);
    CHECK(!d.failure.op); CHECK_EQ(d.failure.count, 0);
    /* the owner goes on: position, visibility, further windows */
    CHECK_EQ(vmsvga_ddx_cursor_move(&d, 40, 50), 0);
    CHECK_EQ(vmsvga_ddx_cursor_show(&d, true), 0);
    CHECK_EQ(dev.cursor_on, SVGA_CURSOR_ON_SHOW);
    c = arrow(41);
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), 0); check_cursor(&c);
    CHECK_EQ(d.cost.windows, 10); CHECK_EQ(d.cost.window_failures, 0); CHECK_EQ(d.cost.resynced, 1);
    CHECK_EQ(vmsvga_ddx_stop(&d), 0);
    CHECK_EQ(dev.config_done, 0);
    CHECK(!d.failure.op);
    finish();
}

/* fx-vmsvga: a FIFO that never empties (every sync answered BUSY 0, nothing
 * consumed). The release still refuses to stop it, past the engine budget
 * and not before, and the owner's record names the operation, the port's
 * fault and the first word the device did not consume. */
static void test_vmware_never_drained(void)
{
    scenario = "vmware ws: the FIFO never empties";
    setup(SVGA_VMWARE_WS, 1024, 768);
    firmware_frame();
    CHECK_EQ(vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes), 0);
    struct accel_cursor c = arrow(7);
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), 0);
    CHECK(!d.failure.op);
    c = arrow(8);
    dev.stale_syncs = 1u << 30;
    uint64_t t0 = dev.now_us;
    int e = vmsvga_ddx_cursor_set(&d, &c);
    uint64_t spent = dev.now_us - t0;
    CHECK_EQ(e, -EIO); /* driver.c outcome(): ddx_fault */
    CHECK(spent >= ENGINE_BUDGET_US && spent < 4 * ENGINE_BUDGET_US);
    CHECK_EQ(d.cost.window_failures, 1); CHECK_EQ(d.cost.windows, 2); CHECK_EQ(d.cost.cursor_images, 2);
    CHECK(!vmsvga_ddx_cpu_ready(&d)); CHECK_EQ(d.fifo, VMSVGA_DDX_FIFO_DRIVER);
    CHECK_EQ(dev.config_done, 1); /* not stopped with commands in it */
    CHECK(dev.fifo[SVGA_FIFO_NEXT_CMD] != dev.fifo[SVGA_FIFO_STOP]);
    CHECK(vmware_port_fault(d.port) && !strcmp(vmware_port_fault(d.port), "fifo_not_drained"));
    CHECK_EQ(vmsvga_ddx_capabilities(&d), 0);
    CHECK(d.failure.op && !strcmp(d.failure.op, "fifo_release"));
    CHECK(d.failure.fault && !strcmp(d.failure.fault, "fifo_not_drained"));
    CHECK_EQ(d.failure.error, -EIO); CHECK_EQ(d.failure.count, 1);
    CHECK(d.failure.drain.syncs > 2); CHECK_EQ(d.failure.drain.result, -EIO);
    CHECK(d.failure.drain.elapsed_us > ENGINE_BUDGET_US && d.failure.drain.elapsed_us < 4 * ENGINE_BUDGET_US);
    CHECK_EQ(d.failure.drain.min, MODEL_FIFO_NUM_REGS * 4); CHECK_EQ(d.failure.drain.max, dev.fifo_bytes);
    CHECK_EQ(d.failure.drain.next_cmd, dev.fifo[SVGA_FIFO_NEXT_CMD]);
    CHECK_EQ(d.failure.drain.stop, dev.fifo[SVGA_FIFO_STOP]);
    CHECK_EQ(d.failure.drain.pending_word, SVGA_CMD_DEFINE_CURSOR); /* the definition, not consumed */
    CHECK_EQ(d.cost.resynced, 1); CHECK_EQ(d.resync.syncs, d.failure.drain.syncs);
    /* the owner refuses further FIFO work without spending another budget */
    t0 = dev.now_us;
    c = arrow(9);
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), -EOPNOTSUPP);
    CHECK_EQ(d.failure.count, 1);
    /* The stop is upstream's LeaveVT (VMWARERestore: vmwareWaitForFB, then
     * VMWAREStopFIFO as the firmware had it). xddx_leave clears a non-DRM
     * port's generic fault for it (server.c), BUSY reads 0 and the stop
     * completes, as upstream's VT switch would; the owner stays quarantined
     * (driver.c) and the next EnterVT re-initialises the FIFO. */
    CHECK_EQ(vmsvga_ddx_stop(&d), 0);
    CHECK_EQ(dev.config_done, 0);
    CHECK(dev.now_us - t0 < 4 * ENGINE_BUDGET_US);
    CHECK(d.failure.op && !strcmp(d.failure.op, "fifo_release")); /* the first failure stays */
    dev.stale_syncs = 0;
    finish();

    /* The same with a clock that stands still and a pause that does not
     * wait: the drain still ends, after budget/pause syncs (vmware_port.c
     * DRAIN_PAUSE_US 50). */
    scenario = "vmware ws: the FIFO never empties, the clock stands still";
    setup(SVGA_VMWARE_WS, 1024, 768);
    firmware_frame();
    CHECK_EQ(vmsvga_ddx_start(&d, &pci, &fb, dev.vram_bytes), 0);
    frozen_at = dev.now_us;
    services.now_us = frozen_now; services.delay_us = no_delay;
    dev.stale_syncs = 1u << 30;
    c = arrow(10);
    CHECK_EQ(vmsvga_ddx_cursor_set(&d, &c), -EIO);
    CHECK(d.failure.op && !strcmp(d.failure.op, "fifo_release"));
    CHECK(d.failure.fault && !strcmp(d.failure.fault, "fifo_not_drained"));
    CHECK_EQ(d.failure.drain.syncs, ENGINE_BUDGET_US / 50u + 1u);
    CHECK_EQ(d.failure.drain.elapsed_us, 0);
    CHECK_EQ(d.failure.drain.pending_word, SVGA_CMD_DEFINE_CURSOR);
    services.now_us = dev_services_template.now_us; services.delay_us = dev_services_template.delay_us;
    dev.stale_syncs = 0;
    CHECK_EQ(vmsvga_ddx_stop(&d), 0);
    finish();
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--measure")) print_measure = true;
    test_owner(SVGA_VBOX, "vbox owner");
    test_owner(SVGA_QEMU_V11, "qemu v11 owner");
    test_owner(SVGA_VMWARE_WS, "vmware ws owner");
    test_vmware_busy_before_drained();
    test_vmware_never_drained();
    test_refusals();
    printf("vmware owner glue: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
