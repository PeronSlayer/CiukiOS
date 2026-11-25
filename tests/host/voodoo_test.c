/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 host tests: the kernel owner of the Voodoo Graphics /
 * Voodoo2 boards (src/kernel/drivers/video/voodoo/voodoo_{hw,verify,owner}.c)
 * on the chip model of voodoo_model.h. Scenarios: init (board matrix,
 * detection by the init library's method, PCI sequence), relay (second
 * display owner, revocation), triangle_cvg (packets through the verifier
 * into the command FIFO, refusals, ring wrap, window read), triangle_sst1
 * (records), fault (hung engine, bounded, monitor returned), pick, wire. */
#include <stdio.h>
#include <string.h>
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct voodoo_io io_of(struct vm *m)
{
    return (struct voodoo_io){m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay};
}
struct desk { int acquires, releases, refuse; };
static int desk_acquire(void *c) { struct desk *d = c; if (d->refuse) return -16; d->acquires++; return 0; }
static void desk_release(void *c) { struct desk *d = c; d->releases++; }
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static int monitor_3d(const struct vm *m) { return (m->fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU) && !(m->fbi[VR_FBIINIT1] & VD_VIDEO_BLANK_EN); }
/* The relay follows fbiInit0 bit 0 (Glide polarity: set = the board drives
 * the monitor); blank only matters for the board's own output. */
static int monitor_vga(const struct vm *m) { return !(m->fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU); }
static struct voodoo_board board;     /* large (sum tables): static */
static struct voodoo_owner owner;

/* ------------------------------------------------------------------ init */
struct cfgcase { const char *name; int cvg, dac, fb, tmus, t0, t1; uint32_t total_mb; };
static void init_case(const struct cfgcase *k)
{
    struct vm m;
    vm_init(&m, k->cvg, k->dac, k->fb, k->tmus, k->t0, k->t1);
    struct voodoo_io io = io_of(&m);
    uint16_t dev = k->cvg ? 0x0002 : 0x0001;
    int e = voodoo_board_init(&board, &io, dev, 2);
    CHECK(e == 0);
    if (e) { fprintf(stderr, "  %s: init %d reason=%s\n", k->name, e, board.reason ? board.reason : "-"); vm_free(&m); return; }
    CHECK(board.dac == (enum voodoo_dac)k->dac);
    CHECK(board.fbi_mem_mb == (uint32_t)k->fb);
    CHECK(board.tmus == (uint32_t)k->tmus);
    CHECK(board.tmu_mem_mb[0] == (uint32_t)k->t0);
    if (k->tmus > 1) CHECK(board.tmu_mem_mb[1] == (uint32_t)k->t1);
    uint32_t total = board.fbi_mem_mb + board.tmu_mem_mb[0] + (board.tmus > 1 ? board.tmu_mem_mb[1] : 0);
    CHECK(total == k->total_mb);
    CHECK(m.init_violations == 0);
    CHECK(monitor_vga(&m) || !(m.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU));     /* relay untouched: VGA */
    /* sst1InitRegisters' initEnable order: INITWR, INITWR|FIFOWR, detection
     * (INITWR|REMAP), INITWR|FIFOWR, 16 MHz clock (|REMAP), back. */
    const uint32_t want[] = {1, 3, 5, 3, 7, 3};
    CHECK(m.enable_log_n >= 6);
    for (unsigned i = 0; i < 6 && i < m.enable_log_n; i++) CHECK(m.enable_log[i] == want[i]);
    for (unsigned i = 0; i < m.enable_log_n; i++) CHECK((m.enable_log[i] & ~VD_INIT_ENABLE_OWNED) == 0);
    if (!k->cvg) CHECK(m.vclk_disable_writes == 1);
    struct voodoo_pll p16;
    voodoo_calc_pll(16000, &p16);
    CHECK(m.grx.set >= 1 && m.grx.m == p16.m && m.grx.n == p16.n && m.grx.p == p16.p);
    /* a session mode, then shutdown */
    e = voodoo_video_open(&board, 640, 480, 60, 2, 1);
    if (k->fb == 1) {                       /* 1 MiB FBI: 640x480 has no memory FIFO entries (sst1init.h) */
        CHECK(e == -12); CHECK(monitor_vga(&m));
        fprintf(stderr, "  %s: dac=%d fbi=%uMB tmus=%u tmu=%uMB total=2MB, 640x480 refused (%d) before any video write\n",
                k->name, board.dac, board.fbi_mem_mb, board.tmus, board.tmu_mem_mb[0], e);
        vm_free(&m);
        return;
    }
    CHECK(e == 0);
    if (!e) {
        struct voodoo_pll pv;
        voodoo_calc_pll(board.video16 ? board.mode->clk16_khz : board.mode->clk24_khz, &pv);
        CHECK(m.vid.set >= 1 && m.vid.m == pv.m && m.vid.n == pv.n && m.vid.p == pv.p);
        CHECK(!(m.fbi[VR_FBIINIT1] & VD_VIDEO_RESET));
        CHECK(((m.fbi[VR_FBIINIT4] & VD_MEM_FIFO_ROW_BASE) >> VD_MEM_FIFO_ROW_BASE_SHIFT) == 3u * 150u);
        CHECK(vm_width(&m) == 640 && vm_height(&m) == 480);
        CHECK(board.grx_mhz == (k->cvg ? (k->tmus == 1 && k->fb == 2 && k->t0 == 2 ? 83u : 70u) : board.grx_mhz));
        CHECK(m.fbi[VR_CLUTDATA] >> 24 == 32);                               /* gamma loaded, 33rd entry last */
        CHECK(!(m.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU));                    /* still VGA */
        if (k->cvg) {
            CHECK(voodoo_cmdfifo_enable(&board) == 0);
            CHECK(m.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO);
            CHECK(board.fifo_start == 450u * 4096u);
        }
        CHECK(voodoo_video_close(&board) == 0);
        CHECK(voodoo_board_shutdown(&board) == 0);
        CHECK(m.enable_log[m.enable_log_n - 1] == 0);
        CHECK(!(m.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO));
        CHECK(!(m.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU) && (m.fbi[VR_FBIINIT1] & VD_VIDEO_BLANK_EN));
    }
    CHECK(m.init_violations == 0);
    fprintf(stderr, "  %s: dac=%d fbi=%uMB tmus=%u tmu=%u/%uMB total=%uMB grx=%uMHz status_reads=%llu\n", k->name,
            board.dac, board.fbi_mem_mb, board.tmus, board.tmu_mem_mb[0], board.tmu_mem_mb[1], total, board.grx_mhz,
            (unsigned long long)board.status_reads);
    vm_free(&m);
}
static void test_init(void)
{
    static const struct cfgcase cases[] = {
        {"voodoo2-12mb", 1, DAC_ICS, 4, 2, 4, 4, 12}, {"voodoo2-8mb", 1, DAC_ATT, 4, 2, 2, 2, 8},
        {"voodoo2-1tmu", 1, DAC_TI, 2, 1, 2, 0, 4}, {"voodoo1-4mb", 0, DAC_ATT, 2, 1, 2, 0, 4},
        {"voodoo1-6mb", 0, DAC_ICS, 4, 1, 2, 0, 6}, {"voodoo1-2mb", 0, DAC_TI, 1, 1, 1, 0, 2},
        {"voodoo1-2tmu", 0, DAC_ICS, 2, 2, 2, 2, 6},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) init_case(&cases[i]);
}

/* ----------------------------------------------------------------- relay */
static void test_relay(void)
{
    struct vm m;
    vm_init(&m, 1, DAC_ICS, 4, 2, 4, 4);
    struct voodoo_io io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, 0x0002, 2, &disp) == 0);
    CHECK(m.writes == 0 && m.init_enable_writes == 0);                 /* claim touches nothing */
    struct cm_voodoo_open a = {640, 480, 60, 2, 1, 0};
    struct cm_voodoo_info info;
    CHECK(voodoo_owner_open(&owner, 7, &a, &info) == 0);
    CHECK(info.fbi_mb == 4 && info.tmus == 2 && info.width == 640 && !info.fullscreen);
    CHECK(monitor_vga(&m));
    CHECK(voodoo_owner_open(&owner, 8, &a, &info) == -16);            /* one session per board */
    CHECK(voodoo_owner_relay(&owner, 8, true) == -13);                 /* not the owner */
    CHECK(voodoo_owner_relay(&owner, 7, true) == 0);
    CHECK(monitor_3d(&m) && d.acquires == 1 && owner.fullscreen);
    voodoo_owner_revoke(&owner, "mode_change", false);                /* desktop mode change */
    CHECK(monitor_vga(&m) && d.releases == 1 && !owner.fullscreen && owner.state == VOODOO_SESSION);
    d.refuse = 1;
    CHECK(voodoo_owner_relay(&owner, 7, true) == -16);                 /* desktop refuses: stays VGA */
    CHECK(monitor_vga(&m) && !owner.fullscreen);
    d.refuse = 0;
    CHECK(voodoo_owner_relay(&owner, 7, true) == 0 && monitor_3d(&m));
    CHECK(voodoo_owner_relay(&owner, 7, false) == 0 && monitor_vga(&m) && d.releases == 2);
    CHECK(voodoo_owner_relay(&owner, 7, true) == 0 && monitor_3d(&m));
    voodoo_owner_revoke(&owner, "process_crash", true);               /* crash: monitor back, session lost */
    CHECK(monitor_vga(&m) && owner.state == VOODOO_LOST && d.releases == 3);
    const uint32_t nop = 0;
    CHECK(voodoo_owner_submit(&owner, 7, true, &nop, 1) == -32);
    CHECK(voodoo_owner_close(&owner, 7) == 0);
    CHECK(owner.state == VOODOO_IDLE && monitor_vga(&m));
    CHECK(m.enable_log[m.enable_log_n - 1] == 0);                     /* sstfb sst_shutdown: initEnable 0 */
    /* a new session after the crash, opened fullscreen, closed normally */
    a.flags = CM_VOODOO_OPEN_FULLSCREEN;
    CHECK(voodoo_owner_open(&owner, 9, &a, &info) == 0 && info.fullscreen && monitor_3d(&m));
    CHECK(voodoo_owner_close(&owner, 9) == 0 && monitor_vga(&m) && d.acquires == d.releases);
    CHECK(m.init_violations == 0);
    vm_free(&m);
}

/* ---------------------------------------------------------- triangle_cvg */
/* Test-only: words written into the owner's ring without the verifier. */
static int ring_put_raw(struct voodoo_owner *o, const uint32_t *w, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) o->io.write(o->io.ctx, VD_CMDFIFO_ADDR + o->ring_at + 4u * i, w[i]);
    o->ring_at += 4u * n;
    return 0;
}
#define PKT1(reg, n, inc) (1u | ((uint32_t)(reg) << 3) | ((inc) ? VD_PKT1_INC : 0u) | ((uint32_t)(n) << 16))
static uint32_t build_triangle(uint32_t *w, uint32_t fbz, uint32_t lr, uint32_t bt, float x0, float y0, float x1, float y1,
                               float x2, float y2, uint32_t color)
{
    uint32_t n = 0;
    w[n++] = PKT1(VR_FBZCOLORPATH, 7, 1);
    w[n++] = VD_RGBSEL_C1; w[n++] = 0; w[n++] = 0; w[n++] = fbz; w[n++] = 0; w[n++] = lr; w[n++] = bt;
    w[n++] = PKT1(VR_C1, 1, 0); w[n++] = color;
    w[n++] = PKT1(VR_SSETUPMODE, 1, 0); w[n++] = 3u;
    w[n++] = 3u | (0u << 3) | (3u << 6) | (3u << 10) | VD_PKT3_PACKED;    /* BDD, 3 vertices, RGB|A packed */
    const float v[3][2] = {{x0, y0}, {x1, y1}, {x2, y2}};
    for (int i = 0; i < 3; i++) { w[n++] = fbits(v[i][0]); w[n++] = fbits(v[i][1]); w[n++] = 0xff000000u | color; }
    return n;
}
static void test_triangle_cvg(void)
{
    struct vm m;
    vm_init(&m, 1, DAC_ATT, 4, 2, 2, 2);
    struct voodoo_io io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, 0x0002, 2, &disp) == 0);
    struct cm_voodoo_open a = {640, 480, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    struct cm_voodoo_info info;
    CHECK(voodoo_owner_open(&owner, 3, &a, &info) == 0);
    CHECK(info.fifo_start == 450u * 4096u && info.fifo_bytes == 256u * 1024u && monitor_3d(&m));
    m.check = 1;
    uint32_t w[256], n;
    const uint32_t fbz = VD_ENRECTCLIP | VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT);   /* back buffer */
    n = build_triangle(w, fbz, 640u, 480u, 100, 100, 300, 120, 150, 300, 0xff0000u);
    w[n++] = PKT1(VR_SWAPBUFFERCMD, 1, 0); w[n++] = 0;
    uint64_t pixels = m.pixels;
    CHECK(voodoo_owner_submit(&owner, 3, true, w, n) == 0);
    if (!(m.pixels > pixels + 1000 && m.outside == 0 && m.fifo_hits == 0 && m.unknown_packets == 0))
        fprintf(stderr, "  first triangle: pixels=%llu outside=%llu fifo_hits=%llu unknown=%llu draws=%llu\n",
                (unsigned long long)(m.pixels - pixels), (unsigned long long)m.outside, (unsigned long long)m.fifo_hits,
                (unsigned long long)m.unknown_packets, (unsigned long long)m.draws);
    CHECK(m.pixels > pixels + 1000 && m.outside == 0 && m.fifo_hits == 0 && m.unknown_packets == 0);
    CHECK(m.swaps == 1 && owner.verifier.stats.draws == 1 && owner.verifier.stats.swaps == 1);
    /* window copy of the (now front) buffer: the triangle is red */
    static uint16_t px[64 * 64];
    struct cm_voodoo_read r = {150, 140, 64, 64};
    CHECK(voodoo_owner_read(&owner, 3, &r, px, 64 * 64) == 0);
    unsigned red = 0;
    for (unsigned i = 0; i < 64 * 64; i++) red += px[i] == 0xf800u;
    CHECK(red > 1000);
    CHECK(m.fbi[VR_LFBMODE] == 0);                                      /* client's lfbMode restored */
    /* refusals: nothing reaches the board, state unchanged */
    uint64_t writes = m.writes, packets = m.packets;
    uint32_t saved[256];
    memcpy(saved, owner.verifier.cur[0], sizeof(saved));
    struct { const char *name; uint32_t w[64]; uint32_t n; } bad[12];
    unsigned nb = 0;
    bad[nb].name = "fbiInit0"; bad[nb].w[0] = PKT1(VR_FBIINIT0, 1, 0); bad[nb].w[1] = 0; bad[nb].n = 2; nb++;
    bad[nb].name = "clip"; bad[nb].n = build_triangle(bad[nb].w, fbz, 700u, 480u, 1, 1, 9, 1, 1, 9, 1); nb++;
    bad[nb].name = "noclip"; bad[nb].n = build_triangle(bad[nb].w, VD_RGBWRMASK, 640u, 480u, 1, 1, 9, 1, 1, 9, 1); nb++;
    bad[nb].name = "buffer"; bad[nb].n = build_triangle(bad[nb].w, VD_ENRECTCLIP | VD_RGBWRMASK | (2u << 14), 640u, 480u, 1, 1, 9, 1, 1, 9, 1); nb++;
    bad[nb].name = "lfb_y"; bad[nb].w[0] = 5u | (1u << 3) | (VD_PKT5_3DLFB << 30); bad[nb].w[1] = 480u << 11; bad[nb].w[2] = 0; bad[nb].n = 3; nb++;
    bad[nb].name = "blit_fifo"; bad[nb].w[0] = PKT1(VR_BLTDSTXY, 2, 1); bad[nb].w[1] = 450u << 16; bad[nb].w[2] = (9u << 16) | 511u;
    bad[nb].w[3] = PKT1(VR_BLTCOMMAND, 1, 0); bad[nb].w[4] = SSTG_FRECTFILL | SSTG_GO; bad[nb].n = 5; nb++;
    bad[nb].name = "blit_kind"; bad[nb].w[0] = PKT1(VR_BLTCOMMAND, 1, 0); bad[nb].w[1] = 0u | SSTG_GO; bad[nb].n = 2; nb++;
    bad[nb].name = "jsr"; bad[nb].w[0] = (1u << 3); bad[nb].n = 1; nb++;
    bad[nb].name = "pkt2"; bad[nb].w[0] = 2u | (1u << 3); bad[nb].w[1] = 0; bad[nb].n = 2; nb++;
    bad[nb].name = "jmp_mid"; bad[nb].w[0] = (3u << 3) | ((info.fifo_start >> 2) << 6); bad[nb].w[1] = 0; bad[nb].n = 2; nb++;
    bad[nb].name = "cmdfifo"; bad[nb].w[0] = PKT1(VR_CMDFIFORDPTR, 1, 0); bad[nb].w[1] = 0; bad[nb].n = 2; nb++;
    bad[nb].name = "trexinit"; bad[nb].w[0] = PKT1(VR_TREXINIT1, 1, 0) | (VD_CHIP_TMU0 << 11); bad[nb].w[1] = 0; bad[nb].n = 2; nb++;
    for (unsigned i = 0; i < nb; i++) {
        int e = voodoo_owner_submit(&owner, 3, true, bad[i].w, bad[i].n);
        if (e != -22) fprintf(stderr, "  refusal %s: %d\n", bad[i].name, e);
        CHECK(e == -22);
    }
    CHECK(m.writes == writes && m.packets == packets);
    CHECK(memcmp(saved, owner.verifier.cur[0], sizeof(saved)) == 0);
    /* accepted counterparts */
    uint32_t ok[8] = {5u | (1u << 3) | (VD_PKT5_3DLFB << 30), (479u << 11) | (10u << 1), 0x07e007e0u};
    CHECK(voodoo_owner_submit(&owner, 3, true, ok, 3) == 0);
    uint64_t blits = m.blits;
    ok[0] = PKT1(VR_BLTDSTXY, 2, 1); ok[1] = 300u << 16; ok[2] = (9u << 16) | 511u;
    ok[3] = PKT1(VR_BLTCOMMAND, 1, 0); ok[4] = SSTG_FRECTFILL | SSTG_GO;
    ok[5] = (3u << 3) | ((info.fifo_start >> 2) << 6);                  /* Glide's wrap jump: consumed */
    CHECK(voodoo_owner_submit(&owner, 3, true, ok, 6) == 0);
    CHECK(m.blits == blits + 1 && m.fifo_hits == 0 && m.jumps == 0 && owner.verifier.stats.jumps == 1);
    /* ring wrap: 6000 triangles of 23 words (552 KB), twice round the 256 KiB ring */
    uint64_t draws = m.draws;
    for (int i = 0; i < 6000; i++) {
        n = build_triangle(w, fbz, 640u, 480u, 10, 10, 30, 10, 10, 30, 0x00ff00u);
        CHECK(voodoo_owner_submit(&owner, 3, true, w, n) == 0);
    }
    CHECK(m.draws == draws + 6000 && m.jumps >= 2 && m.outside == 0 && m.fifo_hits == 0);
    /* Glide cvg LFB lock: records, command FIFO disabled around them */
    const uint32_t rec[4] = {VD_LFB_ADDR + (5u << 11) + (6u << 1), 0x001f001fu, VD_TEX_ADDR + (1u << 21), 0x12345678u};
    uint64_t lfb = m.lfb_writes, tex = m.tex_writes;
    CHECK(voodoo_owner_submit(&owner, 3, false, rec, 4) == 0);
    CHECK((m.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO) && (m.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO_OFFSCREEN) && !owner.board.lfb_locked);
    CHECK(m.lfb_writes == lfb + 1 && m.tex_writes == tex + 1 && m.lock_violations == 0);
    const uint32_t badrec[2] = {(uint32_t)VR_FBZMODE << 2, 0};
    CHECK(voodoo_owner_submit(&owner, 3, false, badrec, 2) == -22);   /* registers only through packets */
    n = build_triangle(w, fbz, 640u, 480u, 10, 10, 30, 10, 10, 30, 0x0000ffu);
    CHECK(voodoo_owner_submit(&owner, 3, true, w, n) == 0);
    CHECK(m.outside == 0 && m.fifo_hits == 0 && m.lock_violations == 0);
    /* Sensitivity of the model's safety counters: the same stream the
     * verifier refuses ("noclip" above, here reaching below the screen),
     * written straight into the ring, and an unbracketed CPU LFB store. */
    n = build_triangle(w, VD_RGBWRMASK, 640u, 480u, 10, 400, 600, 400, 10, 1020, 0xffffffu);   /* front = buffer 1 after one swap */
    CHECK(voodoo_owner_submit(&owner, 3, true, w, n) == -22);
    CHECK(ring_put_raw(&owner, w, n) == 0);
    CHECK(m.outside > 0 && m.fifo_hits > 0);
    io.write(io.ctx, VD_LFB_ADDR, 0);
    CHECK(m.lock_violations == 1);
    m.check = 0;
    CHECK(voodoo_owner_close(&owner, 3) == 0 && monitor_vga(&m));
    CHECK(m.init_violations == 0);
    fprintf(stderr, "  cvg: draws=%llu pixels=%llu packets=%llu kernel_jumps=%llu words=%llu\n",
            (unsigned long long)m.draws, (unsigned long long)m.pixels, (unsigned long long)m.packets,
            (unsigned long long)m.jumps, (unsigned long long)owner.stats.replayed_words);
    vm_free(&m);
}

/* --------------------------------------------------------- triangle_sst1 */
static void test_triangle_sst1(void)
{
    struct vm m;
    vm_init(&m, 0, DAC_ATT, 2, 1, 2, 0);
    struct voodoo_io io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, 0x0001, 1, &disp) == 0);
    struct cm_voodoo_open a = {640, 480, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    struct cm_voodoo_info info;
    CHECK(voodoo_owner_open(&owner, 4, &a, &info) == 0);
    CHECK(monitor_3d(&m) && info.tmus == 1 && info.fbi_mb == 2);
    m.check = 1;
    uint32_t r[64], n = 0;
#define REC(reg, v) do { r[n++] = (uint32_t)(reg) << 2; r[n++] = (v); } while (0)
    REC(VR_FBZCOLORPATH, 0); REC(VR_FBZMODE, VD_ENRECTCLIP | VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT));
    REC(VR_CLIPLEFTRIGHT, (20u << 16) | 620u); REC(VR_CLIPBOTTOMTOP, (20u << 16) | 460u);
    const float v[6] = {50, 50, 400, 60, 80, 400};
    for (int i = 0; i < 6; i++) REC(VR_FVAX + i, fbits(v[i]));
    REC(0x28, fbits(255.0f)); REC(0x29, fbits(255.0f)); REC(0x2a, fbits(0.0f));
    REC(VR_FTRIANGLECMD, 0);
    r[n++] = VD_LFB_ADDR + (10u << 11) + (10u << 1) | VOODOO_REC_16BIT; r[n++] = 0x001f;
    r[n++] = VD_TEX_ADDR; r[n++] = 0xabcd1234u;
    CHECK(voodoo_owner_submit(&owner, 4, false, r, n) == 0);
    CHECK(m.draws >= 1 && m.pixels > 1000 && m.outside == 0 && m.tex_writes >= 1);
    uint64_t writes = m.writes;
    const uint32_t bad1[2] = {(uint32_t)VR_FBIINIT1 << 2, 0}, bad2[2] = {VD_ALTMAP_BIT | ((uint32_t)VR_C1 << 2), 0},
                   bad3[2] = {VD_LFB_ADDR + (480u << 11), 0}, bad4[2] = {VD_TEX_ADDR + (1u << 21), 0},
                   bad5[2] = {(uint32_t)VR_SSETUPMODE << 2, 0}, bad6[2] = {(uint32_t)VR_CLUTDATA << 2, 0},
                   bad7[2] = {(VD_LFB_ADDR + 3u) | VOODOO_REC_16BIT, 0};
    CHECK(voodoo_owner_submit(&owner, 4, false, bad1, 2) == -22);
    CHECK(voodoo_owner_submit(&owner, 4, false, bad2, 2) == -22);
    CHECK(voodoo_owner_submit(&owner, 4, false, bad3, 2) == -22);
    CHECK(voodoo_owner_submit(&owner, 4, false, bad4, 2) == -22);
    CHECK(voodoo_owner_submit(&owner, 4, false, bad5, 2) == -22);
    CHECK(voodoo_owner_submit(&owner, 4, false, bad6, 2) == -22);
    CHECK(voodoo_owner_submit(&owner, 4, false, bad7, 2) == -22);
    CHECK(voodoo_owner_submit(&owner, 4, true, bad1, 2) == -22);        /* no command FIFO on SST-1 */
    CHECK(m.writes == writes);
    CHECK(voodoo_owner_close(&owner, 4) == 0 && monitor_vga(&m));
    CHECK(m.init_violations == 0);
    vm_free(&m);
}

/* ----------------------------------------------------------------- fault */
static void test_fault(void)
{
    struct vm m;
    vm_init(&m, 1, DAC_ICS, 4, 2, 4, 4);
    m.hang = 1;
    struct voodoo_io io = io_of(&m);
    uint64_t t0 = m.clock;
    int e = voodoo_board_init(&board, &io, 0x0002, 2);
    CHECK(e == -110 && board.fault);
    CHECK(m.clock - t0 < 5ull * 1000 * 1000);                         /* bounded (model microseconds) */
    CHECK(!(m.fbi[VR_FBIINIT0] & VD_EN_VGA_PASSTHRU) && (m.fbi[VR_FBIINIT1] & VD_VIDEO_BLANK_EN));
    vm_free(&m);
    /* hang during a fullscreen session: idle times out, monitor back, session lost */
    vm_init(&m, 1, DAC_ICS, 4, 2, 4, 4);
    io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, 0x0002, 2, &disp) == 0);
    struct cm_voodoo_open a = {800, 600, 75, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    CHECK(voodoo_owner_open(&owner, 5, &a, 0) == 0 && monitor_3d(&m));
    m.hang = 1;
    CHECK(voodoo_owner_idle(&owner, 5) == -32);
    CHECK(owner.state == VOODOO_LOST && monitor_vga(&m) && d.releases == 1);
    CHECK(voodoo_owner_close(&owner, 5) == 0 && owner.state == VOODOO_IDLE);
    m.hang = 0;
    a.flags = 0;
    CHECK(voodoo_owner_open(&owner, 6, &a, 0) == 0);                    /* the board comes back */
    CHECK(voodoo_owner_close(&owner, 6) == 0);
    /* an unsupported mode refuses before the relay moves */
    struct cm_voodoo_open bad = {1024, 768, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    CHECK(voodoo_owner_open(&owner, 7, &bad, 0) == -12 && monitor_vga(&m) && owner.state == VOODOO_IDLE);
    vm_free(&m);
}

/* ------------------------------------------------------------ pick, wire */
static void test_pick(void)
{
    const struct voodoo_pci_id ids[] = {{0x5333, 0x8a22}, {0x121a, 0x0002}, {0x121a, 0x0001}, {0x121a, 0x0005}};
    unsigned others = 9;
    CHECK(voodoo_pick_board(ids, 4, &others) == 1 && others == 1);
    CHECK(voodoo_pick_board(ids, 1, &others) == -1 && others == 0);
    CHECK(voodoo_chip_of(0x121a, 0x0003) == VOODOO_NONE && voodoo_chip_of(0x121a, 0x0001) == VOODOO_SST1);
}
static void test_wire(void)
{
    struct vm m;
    vm_init(&m, 1, DAC_TI, 2, 1, 2, 0);
    struct voodoo_io io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, 0x0002, 1, &disp) == 0);
    union { struct cm_voodoo_info info; struct cm_voodoo_open open; } u;
    memset(&u, 0, sizeof(u));
    u.open = (struct cm_voodoo_open){640, 480, 60, 2, 0, 0};
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_OPEN, &u, sizeof(u.info)) == 0);
    CHECK(u.info.naux == 1 || u.info.naux == 0);
    CHECK(u.info.tmus == 1 && u.info.fbi_mb == 2 && u.info.fifo_bytes == (512u - 3u * 150u) * 4096u);
    static unsigned char buf[8 + 4 * 64];
    struct cm_voodoo_submit *s = (struct cm_voodoo_submit *)buf;
    s->words = 1; s->flags = 0; s->data[0] = 0;
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_PACKETS, buf, 12) == 0);
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_PACKETS, buf, 16) == -22);      /* size mismatch */
    s->flags = 1;
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_PACKETS, buf, 12) == -22);
    s->flags = 0;
    CHECK(voodoo_owner_control(&owner, 12, CM_VOODOO_PACKETS, buf, 12) == -13);      /* another process */
    static unsigned char rd[sizeof(struct cm_voodoo_read) + 2 * 16];
    *(struct cm_voodoo_read *)rd = (struct cm_voodoo_read){636, 0, 8, 2};
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_READ, rd, sizeof(rd)) == -22);  /* beyond the screen */
    *(struct cm_voodoo_read *)rd = (struct cm_voodoo_read){0, 0, 8, 2};
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_READ, rd, sizeof(rd)) == 0);
    struct cm_voodoo_gamma g;
    for (int i = 0; i < 32; i++) g.red[i] = g.green[i] = g.blue[i] = (uint8_t)(i * 8);
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_GAMMA, &g, sizeof(g)) == 0);
    CHECK(m.fbi[VR_CLUTDATA] == ((32u << 24) | 0xffffffu));
    struct cm_voodoo_relay rl = {1};
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_RELAY, &rl, sizeof(rl)) == 0 && monitor_3d(&m));
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_IDLE, 0, 0) == 0);
    CHECK(voodoo_owner_control(&owner, 11, CM_VOODOO_CLOSE, 0, 0) == 0 && monitor_vga(&m));
    CHECK(voodoo_owner_control(&owner, 11, 0x7f, 0, 0) == -22);
    vm_free(&m);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "all";
    struct { const char *n; void (*f)(void); } t[] = {{"init", test_init}, {"relay", test_relay}, {"triangle_cvg", test_triangle_cvg},
                                                     {"triangle_sst1", test_triangle_sst1}, {"fault", test_fault},
                                                     {"pick", test_pick}, {"wire", test_wire}};
    int ran = 0;
    for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++)
        if (!strcmp(name, "all") || !strcmp(name, t[i].n)) {
            int before = failures;
            t[i].f();
            ran++;
            fprintf(stderr, "voodoo %s: %s\n", t[i].n, failures == before ? "PASS" : "FAIL");
        }
    return ran && !failures ? 0 : 1;
}
