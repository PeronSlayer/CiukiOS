/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 host tests: the kernel owner of the Voodoo Graphics /
 * Voodoo2 boards (src/kernel/drivers/video/voodoo/voodoo_{hw,verify,owner}.c)
 * on the chip model of voodoo_model.h. Scenarios: init (board matrix,
 * detection by the init library's method, PCI sequence), relay (second
 * display owner, revocation), triangle_cvg (packets through the verifier
 * into the command FIFO, refusals, ring wrap, window read), triangle_sst1
 * (records), fault (hung engine, bounded, monitor returned), pick, wire,
 * query (round 3: Glide's detection at the first QUERY, kept), modes
 * (round 3: every timing Glide can select, its fallbacks), lifecycle
 * (round 5: a bring-up and a shutdown per program, nothing at standby, the
 * terminal shutdown). */
#include <stdio.h>
#include <string.h>
#include "voodoo_model.h"
#include "voodoo_clocks.h" /* fx-tdfxfin Part 13: host clock reference */
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct voodoo_io io_of(struct vm *m)
{
    return (struct voodoo_io){m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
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
/* Round 2: nand/tf_limit are the model's silicon (0: model default), ft/tf
 * the clock delays Glide's sst1InitSetClkDelays rule gives for it (Voodoo2;
 * expected values worked out by hand from video.c:1344-1484). */
struct cfgcase { const char *name; int cvg, dac, fb, tmus, t0, t1; uint32_t total_mb, nand, tf_limit, ft, tf0, tf1; };
static bool pll_is(const struct vm_pll *got, const struct voodoo_clk *want, int dac)
{
    bool l_ib = dac != DAC_ICS;           /* ICS has no loop-filter register */
    return want && got->set >= 1 && got->m == want->m && got->n == want->n && got->p == want->p &&
           (!l_ib || (got->l == want->l && got->ib == want->ib));
}
static void init_case(const struct cfgcase *k)
{
    struct vm m;
    vm_init(&m, k->cvg, k->dac, k->fb, k->tmus, k->t0, k->t1);
    if (k->nand) m.nand_osc = k->nand;
    if (k->tf_limit) m.tf_limit[0] = m.tf_limit[1] = k->tf_limit;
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
     * (INITWR|REMAP), INITWR|FIFOWR, 16 MHz clock: Voodoo2 ORs REMAP into
     * what it reads (7), Voodoo Graphics writes INITWR|REMAP (5); back. */
    const uint32_t want[] = {1, 3, 5, 3, k->cvg ? 7u : 5u, 3};
    CHECK(m.enable_log_n >= 6);
    for (unsigned i = 0; i < 6 && i < m.enable_log_n; i++) CHECK(m.enable_log[i] == want[i]);
    for (unsigned i = 0; i < m.enable_log_n; i++) CHECK((m.enable_log[i] & ~VD_INIT_ENABLE_OWNED) == 0);
    if (!k->cvg) CHECK(m.vclk_disable_writes == 1);
    /* Round 2 point 2: Glide's PLL parameters, loop filter included. */
    const struct voodoo_clk *c16 = voodoo_clock_params(board.chip, board.dac, 16000);
    CHECK(pll_is(&m.grx, c16, k->dac));
    CHECK(board.grx_pll.l == c16->l && board.grx_pll.ib == c16->ib);
    if (k->cvg) {                         /* sst1InitMeasureSiProcess: NAND then NOR, PCI 54h only */
        CHECK(board.nand_tree == (m.nand_osc < 3000u ? m.nand_osc << 1 : m.nand_osc));
        CHECK(board.nor_tree == m.nor_osc && m.siprocess_writes == 4);
    } else CHECK(m.siprocess_writes == 0 && board.nand_tree == 0);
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
        const struct voodoo_clk *cv =
            voodoo_clock_params(board.chip, board.dac, board.video16 ? board.mode->clk16_khz : board.mode->clk24_khz);
        CHECK(pll_is(&m.vid, cv, k->dac));
        const struct voodoo_clk *cg = voodoo_clock_params(board.chip, board.dac, board.grx_mhz * 1000u);
        CHECK(pll_is(&m.grx, cg, k->dac));
        if (k->dac == DAC_TI && k->cvg) CHECK(cv->l == 0 && cv->ib == 0);   /* TI search: L/IB 0 */
        if (k->cvg) {                     /* sst1InitSetClkDelays */
            CHECK(board.ft_clkdel == k->ft && board.tf_clkdel[0] == k->tf0 && board.tf_clkdel[1] == k->tf1);
            CHECK(((m.fbi[VR_FBIINIT3] & VD_FT_CLK_DEL) >> VD_FT_CLK_DEL_SHIFT) == k->ft);
            CHECK(((m.tmu[0][VR_TREXINIT1] & VD_TEX_TF_CLK_DEL) >> VD_TEX_TF_CLK_DEL_SHIFT) == k->tf0);
            if (k->tmus > 1) CHECK(((m.tmu[1][VR_TREXINIT1] & VD_TEX_TF_CLK_DEL) >> VD_TEX_TF_CLK_DEL_SHIFT) == k->tf1);
        }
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
    fprintf(stderr, "  %s: dac=%d fbi=%uMB tmus=%u tmu=%u/%uMB total=%uMB grx=%uMHz grxpll=%u/%u/%u/%u/%u "
            "vidpll=%u/%u/%u/%u/%u nand=%u ft=%u tf=%u/%u status_reads=%llu\n", k->name,
            board.dac, board.fbi_mem_mb, board.tmus, board.tmu_mem_mb[0], board.tmu_mem_mb[1], total, board.grx_mhz,
            board.grx_pll.m, board.grx_pll.n, board.grx_pll.p, board.grx_pll.l, board.grx_pll.ib, board.vid_pll.m,
            board.vid_pll.n, board.vid_pll.p, board.vid_pll.l, board.vid_pll.ib, board.nand_tree, board.ft_clkdel,
            board.tf_clkdel[0], board.tf_clkdel[1], (unsigned long long)board.status_reads);
    vm_free(&m);
}
static void test_init(void)
{
    static const struct cfgcase cases[] = {
        /* fast silicon at 70 MHz: 4/7/7 + 1 below 80 MHz */
        {"voodoo2-12mb", 1, DAC_ICS, 4, 2, 4, 4, 12, 0, 0, 5, 8, 8},
        /* slow silicon (NAND 4000 < 5000: FT 3; TF tests fail at 11 and 9: 6) + 1 */
        {"voodoo2-8mb", 1, DAC_ATT, 4, 2, 2, 2, 8, 4000, 8, 4, 7, 7},
        /* 1 TMU 2+2 MiB at 83 MHz: no low-frequency step; TMU 0 passes at 9 (limit 10), TF1 stays 6 */
        {"voodoo2-1tmu", 1, DAC_TI, 2, 1, 2, 0, 4, 0, 10, 4, 7, 6},
        {"voodoo1-4mb", 0, DAC_ATT, 2, 1, 2, 0, 4, 0, 0, 0, 0, 0},
        {"voodoo1-6mb", 0, DAC_ICS, 4, 1, 2, 0, 6, 0, 0, 0, 0, 0}, {"voodoo1-2mb", 0, DAC_TI, 1, 1, 1, 0, 2, 0, 0, 0, 0, 0},
        {"voodoo1-2tmu", 0, DAC_ICS, 2, 2, 2, 2, 6, 0, 0, 0, 0, 0},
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
    /* Round 2 point 7: a previous session's texels are gone after OPEN. */
    for (int t = 0; t < 2; t++) memset(m.tex[t], 0xab, (size_t)m.tmu_mb[t] << 20);
    CHECK(voodoo_owner_open(&owner, 7, &a, &info) == 0);
    CHECK(info.fbi_mb == 4 && info.tmus == 2 && info.width == 640 && !info.fullscreen);
    CHECK(monitor_vga(&m));
    for (int t = 0; t < 2; t++) {
        size_t dirty = 0;
        for (size_t i = 0; i < ((size_t)m.tmu_mb[t] << 20); i++) dirty += m.tex[t][i] != 0;
        CHECK(dirty == 0);
    }
    CHECK(owner.board.texture_cleared == 1 && owner.board.monitor == -1);
    CHECK(voodoo_owner_open(&owner, 8, &a, &info) == -16);            /* one session per board */
    CHECK(voodoo_owner_relay(&owner, 8, true) == -13);                 /* not the owner */
    m.clut[1] = 0;
    CHECK(voodoo_owner_relay(&owner, 7, true) == 0);
    CHECK(monitor_3d(&m) && d.acquires == 1 && owner.fullscreen);
    /* Round 2 point 3: sst1InitMonitorDetect at the first switch, then the
     * gamma 1.0 ramp again (entry 1 = 8 per channel), 33rd entry last */
    CHECK(owner.board.monitor == 1 && m.clut[1] == 0x080808u && m.fbi[VR_CLUTDATA] >> 24 == 32);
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
    /* round 5 point 1: grSstWinClose's sst1InitShutdown, also after a crash
     * (DllMain's grGlideShutdown): initEnable given up, DRAM refresh off */
    CHECK(!owner.board.mapped && m.enable_log[m.enable_log_n - 1] == 0 && owner.stats.shutdowns == 1);
    CHECK(!(m.fbi[VR_FBIINIT2] & VD_EN_DRAM_REFRESH));
    /* a new session after the crash, opened fullscreen, closed normally; no
     * monitor on the pass-through cable this time */
    a.flags = CM_VOODOO_OPEN_FULLSCREEN;
    m.monitor = 0;
    CHECK(voodoo_owner_open(&owner, 9, &a, &info) == 0 && info.fullscreen && monitor_3d(&m));
    CHECK(owner.board.monitor == 0);
    CHECK(voodoo_owner_close(&owner, 9) == 0 && monitor_vga(&m) && d.acquires == d.releases);
    /* Round 2 point 9: a refused relay opens the session windowed */
    d.refuse = 1;
    CHECK(voodoo_owner_open(&owner, 10, &a, &info) == 0 && !info.fullscreen && monitor_vga(&m));
    CHECK(owner.state == VOODOO_SESSION && owner.board.monitor == -1);
    CHECK(voodoo_owner_close(&owner, 10) == 0 && monitor_vga(&m));
    d.refuse = 0;
    /* round 5: one bring-up and one shutdown per program */
    CHECK(owner.stats.bringups == 3 && owner.stats.shutdowns == 3 && owner.stats.opens == 3 && owner.stats.closes == 3);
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
/* fx-voodoo12 round 4: expected pixels worked out from the vertices and the
 * chip's documented arithmetic, not read back from the model. A pixel is
 * judged only when its centre lies at least 1 pixel inside every edge or
 * outside one, so the fill rule at the edges does not enter. Its colour is
 * the plane through the vertex colours at the pixel centre (where Glide's
 * SST_PARMADJUST, fbzColorPath bit 26, moves the 12.12 iterators: cvgdefs.h
 * :532), the 8-bit integer part of the iterator, then RGB565 by truncation
 * (fbzMode ENDITHER clear). The vertices and colours are chosen so every
 * value is exact in binary. */
struct xtri { double x[3], y[3], c[3][3]; };
static int xside(const struct xtri *t, double px, double py)
{
    double area = (t->x[1] - t->x[0]) * (t->y[2] - t->y[0]) - (t->y[1] - t->y[0]) * (t->x[2] - t->x[0]);
    int in = 1;
    for (int k = 0; k < 3; k++) {
        int a = k, b = (k + 1) % 3;
        double ex = t->x[b] - t->x[a], ey = t->y[b] - t->y[a], len = sqrt(ex * ex + ey * ey);
        double d = (ex * (py - t->y[a]) - ey * (px - t->x[a])) / len * (area < 0 ? -1.0 : 1.0);
        if (d <= -1.0) return -1;
        if (d < 1.0) in = 0;
    }
    return in;
}
static uint32_t xcolor(const struct xtri *t, double px, double py)
{
    double det = (t->x[1] - t->x[0]) * (t->y[2] - t->y[0]) - (t->x[2] - t->x[0]) * (t->y[1] - t->y[0]);
    uint32_t out = 0;
    for (int c = 0; c < 3; c++) {
        double d1 = t->c[1][c] - t->c[0][c], d2 = t->c[2][c] - t->c[0][c];
        double ddx = (d1 * (t->y[2] - t->y[0]) - d2 * (t->y[1] - t->y[0])) / det;
        double ddy = (d2 * (t->x[1] - t->x[0]) - d1 * (t->x[2] - t->x[0])) / det;
        double v = floor(t->c[0][c] + ddx * (px - t->x[0]) + ddy * (py - t->y[0]));
        out |= (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v) << (16 - 8 * c);
    }
    return out;
}
static uint32_t x565(uint32_t rgb) { return ((rgb >> 19) & 31u) << 11 | ((rgb >> 10) & 63u) << 5 | ((rgb >> 3) & 31u); }
/* Window rows [y0, y0 + h) of `img` (screen rows) against the triangle;
 * flip: the triangle is in raster rows drawn with fbzMode Y origin, screen
 * row = yorigin - raster row. Returns the pixels judged inside. */
static unsigned xcheck(const char *what, const uint16_t *img, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                       const struct xtri *t, int flat, uint32_t flat565, uint32_t outside565, int flip, uint32_t yorigin)
{
    unsigned inside = 0, bad = 0;
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            double px = x0 + x + 0.5, py = flip ? (double)(yorigin - (y0 + y)) + 0.5 : y0 + y + 0.5;
            int side = xside(t, px, py);
            uint32_t got = img[y * w + x], want;
            if (side > 0) { want = flat ? flat565 : x565(xcolor(t, px, py)); inside++; }
            else if (side < 0) want = outside565;
            else continue;
            if (got != want && bad++ < 4)
                fprintf(stderr, "  %s: (%u,%u) = 0x%04x, expected 0x%04x\n", what, x0 + x, y0 + y, got, want);
        }
    CHECK(bad == 0);
    return inside;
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
    /* round 4: exact: colour1 red inside, the OPEN's cleared memory outside */
    const struct xtri red_tri = {{100, 300, 150}, {100, 120, 300}, {{0}}};
    CHECK(xcheck("cvg red", px, 150, 140, 64, 64, &red_tri, 1, 0xf800u, 0x0000u, 0, 0) > 1000);
    CHECK(m.fbi[VR_LFBMODE] == 0);                                      /* client's lfbMode restored */
    /* round 4: Gouraud through the setup unit, float colours (packet 3
     * unpacked RGB), iterated colour as the combine output (rgbselect 0,
     * mselect 0 not reversed: factor 1, cvgdefs.h:545-551 SST_CC_PASS) */
    {
        /* gradients 255/16, 255/32 and 4 per pixel: exact, and the half-pixel
         * move of SST_PARMADJUST changes the 565 result */
        const struct xtri g = {{400, 416, 400}, {100, 100, 132}, {{0, 0, 0}, {255, 0, 0}, {0, 255, 128}}};
        n = 0;
        w[n++] = PKT1(VR_FBZCOLORPATH, 7, 1);
        w[n++] = 1u << 26; w[n++] = 0; w[n++] = 0; w[n++] = fbz; w[n++] = 0; w[n++] = 640u; w[n++] = 480u;
        w[n++] = 3u | (0u << 3) | (3u << 6) | (1u << 10);               /* 3 vertices, RGB as floats */
        for (int i = 0; i < 3; i++) {
            w[n++] = fbits((float)g.x[i]); w[n++] = fbits((float)g.y[i]);
            for (int c = 0; c < 3; c++) w[n++] = fbits((float)g.c[i][c]);
        }
        CHECK(voodoo_owner_submit(&owner, 3, true, w, n) == 0);
        static uint16_t gp[24 * 40];
        struct cm_voodoo_read gr = {396, 96, 24, 40};
        CHECK(voodoo_owner_read_buffer(&owner, 3, &gr, CM_VOODOO_READ_BACK, gp, 24 * 40) == 0);
        CHECK(xcheck("cvg gouraud", gp, 396, 96, 24, 40, &g, 0, 0, 0x0000u, 0, 0) > 100);
        /* (404,110): R 15.9375 * 4.5 = 71.7, G 7.96875 * 10.5 = 83.7, B 42 -> 8/20/5 */
        CHECK(gp[(110 - 96) * 24 + (404 - 396)] == 0x4285u);
        /* orientation: fbzMode Y origin (bit 17, cvgdefs.h:471) flips raster
         * row y to screen row yOrigin - y, fbiInit3 yOrigin = 479 */
        n = build_triangle(w, fbz | (1u << 17), 640u, 480u, 10, 10, 40, 10, 10, 40, 0x0000ffu);
        CHECK(voodoo_owner_submit(&owner, 3, true, w, n) == 0);
        const struct xtri o = {{10, 40, 10}, {10, 10, 40}, {{0}}};
        static uint16_t op[48 * 480];
        struct cm_voodoo_read orr = {0, 0, 48, 480};
        CHECK(voodoo_owner_read_buffer(&owner, 3, &orr, CM_VOODOO_READ_BACK, op, 48 * 480) == 0);
        CHECK(xcheck("cvg y origin", op, 0, 0, 48, 480, &o, 1, 0x001fu, 0x0000u, 1, 479) > 300);
        CHECK(op[(479 - 12) * 48 + 12] == 0x001fu && op[12 * 48 + 12] == 0x0000u);
        CHECK(m.outside == 0 && m.unmodelled == 0);
    }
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
    for (int i = 0; i < 3; i++) { REC(0x30 + i, fbits(0.0f)); REC(0x38 + i, fbits(0.0f)); }   /* Fd?dX, Fd?dY */
    REC(VR_FTRIANGLECMD, 0);
    r[n++] = VD_LFB_ADDR + (10u << 11) + (10u << 1) | VOODOO_REC_16BIT; r[n++] = 0x001f;
    r[n++] = VD_TEX_ADDR; r[n++] = 0xabcd1234u;
    CHECK(voodoo_owner_submit(&owner, 4, false, r, n) == 0);
    CHECK(m.draws >= 1 && m.pixels > 1000 && m.outside == 0 && m.tex_writes >= 1);
    /* round 4: exact colours. The flat triangle is the iterated start colour
     * (float registers, sst.h Fr/Fg/Fb), yellow inside, cleared outside. */
    {
        static uint16_t img[400 * 400];
        struct cm_voodoo_read rd = {40, 40, 400, 400};
        CHECK(voodoo_owner_read_buffer(&owner, 4, &rd, CM_VOODOO_READ_BACK, img, 400 * 400) == 0);
        const struct xtri y = {{50, 400, 80}, {50, 60, 400}, {{0}}};
        CHECK(xcheck("sst1 flat", img, 40, 40, 400, 400, &y, 1, 0xffe0u, 0x0000u, 0, 0) > 50000);
        /* Gouraud from the fixed-point registers (12.4 vertices, 12.12
         * iterators, triangleCMD) with SST_PARMADJUST */
        const struct xtri g = {{300, 316, 300}, {200, 200, 232}, {{0, 0, 0}, {255, 0, 0}, {0, 255, 128}}};
        n = 0;
        REC(VR_FBZCOLORPATH, 1u << 26);
        for (int k = 0; k < 3; k++) { REC(VR_VAX + 2 * k, (uint32_t)(g.x[k] * 16)); REC(VR_VAY + 2 * k, (uint32_t)(g.y[k] * 16)); }
        REC(VR_R, 0); REC(VR_G, 0); REC(VR_B, 0);
        REC(VR_DRDX, 65280u); REC(VR_DRDX + 1, 0); REC(VR_DRDX + 2, 0);          /* 255/16, 255/32, 4 in 12.12 */
        REC(VR_DRDY, 0); REC(VR_DRDY + 1, 32640u); REC(VR_DRDY + 2, 4u << 12);
        REC(VR_TRIANGLECMD, 0);
        CHECK(voodoo_owner_submit(&owner, 4, false, r, n) == 0);
        struct cm_voodoo_read gr = {296, 196, 24, 40};
        CHECK(voodoo_owner_read_buffer(&owner, 4, &gr, CM_VOODOO_READ_BACK, img, 24 * 40) == 0);
        CHECK(xcheck("sst1 gouraud", img, 296, 196, 24, 40, &g, 0, 0, 0x0000u, 0, 0) > 100);
        CHECK(img[(210 - 196) * 24 + (304 - 296)] == 0x4285u);   /* (304,210), as the Voodoo2 case: 8/20/5 */
        /* orientation: fbzMode Y origin about fbiInit3 yOrigin 479 */
        n = 0;
        REC(VR_FBZCOLORPATH, VD_RGBSEL_C1); REC(VR_C1, 0x0000ffu);
        REC(VR_FBZMODE, VD_ENRECTCLIP | VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT) | (1u << 17));
        const float ov[6] = {500, 30, 530, 30, 500, 60};
        for (int i = 0; i < 6; i++) REC(VR_FVAX + i, fbits(ov[i]));
        REC(VR_FTRIANGLECMD, 0);
        REC(VR_FBZMODE, VD_ENRECTCLIP | VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT));
        CHECK(voodoo_owner_submit(&owner, 4, false, r, n) == 0);
        struct cm_voodoo_read orr = {496, 400, 40, 70};
        CHECK(voodoo_owner_read_buffer(&owner, 4, &orr, CM_VOODOO_READ_BACK, img, 40 * 70) == 0);
        const struct xtri o = {{500, 530, 500}, {30, 30, 60}, {{0}}};
        CHECK(xcheck("sst1 y origin", img, 496, 400, 40, 70, &o, 1, 0x001fu, 0x0000u, 1, 479) > 300);
        CHECK(img[(479 - 35 - 400) * 40 + 6] == 0x001fu);      /* raster (502,35) is screen row 444 */
        CHECK(m.outside == 0 && m.unmodelled == 0);
    }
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
    CHECK(owner.stats.bringups == 1 && !owner.stats.shutdowns);          /* the hung board is only made safe */
    CHECK(voodoo_owner_open(&owner, 6, &a, 0) == 0);                    /* the board comes back */
    CHECK(owner.stats.bringups == 2 && owner.board.mapped && !owner.board.fault);   /* a fault re-inits */
    CHECK(voodoo_owner_close(&owner, 6) == 0 && owner.stats.shutdowns == 1 && !owner.board.mapped);
    /* an unsupported mode refuses before the relay moves; round 5 point 1:
     * the board brought up for it is shut down at once (no session holds
     * it; grSstWinOpen's BAILOUT keeps hwInitP only until the program's
     * grGlideShutdown) */
    struct cm_voodoo_open bad = {1024, 768, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    CHECK(voodoo_owner_open(&owner, 7, &bad, 0) == -12 && monitor_vga(&m) && owner.state == VOODOO_IDLE);
    CHECK(!owner.board.mapped && !owner.board.fault && owner.stats.bringups == 3 && owner.stats.shutdowns == 2);
    CHECK(m.enable_log[m.enable_log_n - 1] == 0);
    vm_free(&m);
}

/* ----------------------------------------------------------------- query */
/* Round 3: board memory from Glide's own detection path at the first
 * QUERY (grGlideInit: sst1InitRegisters with sst1InitFillDeviceInfo),
 * without video, relay or command FIFO; the result is kept afterwards.
 * Round 5 (point 1): the board is shut down right after it, as
 * grGlideShutdown shuts down a board a detection-only program initialised
 * (gglide.c:2009-2027), so a session's OPEN brings it up again. A failed
 * detection gives the monitor back and is kept too (QUERY does not retry);
 * an OPEN brings the board up again. */
static void query_case(int cvg, int dac, int fb, int tmus, int t0, int t1)
{
    struct vm m;
    vm_init(&m, cvg, dac, fb, tmus, t0, t1);
    struct voodoo_io io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    uint16_t device = cvg ? 0x0002 : 0x0001;
    CHECK(voodoo_owner_claim(&owner, &io, device, 2, &disp) == 0);
    struct cm_voodoo_info info;
    memset(&info, 0xee, sizeof(info));
    CHECK(voodoo_owner_control(&owner, 3, CM_VOODOO_QUERY, &info, sizeof(info)) == 0);
    CHECK(info.device == device && info.fbi_mb == (uint32_t)fb && info.tmus == (uint32_t)tmus);
    CHECK(info.tmu_mb[0] == (uint32_t)t0 && info.tmu_mb[1] == (uint32_t)(tmus > 1 ? t1 : 0) && info.dac == (uint32_t)dac);
    CHECK(info.width == 0 && info.fifo_bytes == 0 && !info.fullscreen && !info.lost);
    CHECK(owner.detected && owner.stats.detects == 1 && owner.state == VOODOO_IDLE && !owner.board.mapped);
    /* no video, relay or command FIFO; round 5: then sst1InitShutdown
     * (initEnable 0, DRAM refresh off) */
    CHECK(monitor_vga(&m) && d.acquires == 0 && m.vclk_enable_writes == 0 && m.enable_log[m.enable_log_n - 1] == 0);
    CHECK(owner.stats.bringups == 1 && owner.stats.shutdowns == 1 && !(m.fbi[VR_FBIINIT2] & VD_EN_DRAM_REFRESH));
    CHECK(!(m.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO) && m.init_violations == 0);
    uint64_t reads = m.reads, writes = m.writes, cfgw = m.init_enable_writes;
    memset(&info, 0, sizeof(info));
    CHECK(voodoo_owner_control(&owner, 4, CM_VOODOO_QUERY, &info, sizeof(info)) == 0);   /* kept */
    CHECK(info.fbi_mb == (uint32_t)fb && m.reads == reads && m.writes == writes && m.init_enable_writes == cfgw);
    /* a session after it: round 5, its own bring-up; QUERY during it touches nothing */
    struct cm_voodoo_open a = {640, 480, 60, 2, fb > 1 ? 1u : 0u, 0};
    if (fb > 1) {
        CHECK(voodoo_owner_open(&owner, 5, &a, &info) == 0 && info.fbi_mb == (uint32_t)fb);
        CHECK(owner.stats.bringups == 2 && owner.board.mapped);
        reads = m.reads;
        CHECK(voodoo_owner_control(&owner, 6, CM_VOODOO_QUERY, &info, sizeof(info)) == 0 && info.width == 640);
        CHECK(m.reads == reads && owner.stats.detects == 1);
        CHECK(voodoo_owner_close(&owner, 5) == 0 && owner.stats.shutdowns == 2 && !owner.board.mapped);
    }
    fprintf(stderr, "  query %s: dac=%d fbi=%dMB tmus=%d tmu=%d/%dMB\n", cvg ? "voodoo2" : "voodoo1", dac, fb, tmus, t0,
            tmus > 1 ? t1 : 0);
    vm_free(&m);
}
static void test_query(void)
{
    query_case(1, DAC_ICS, 4, 2, 4, 4);
    query_case(1, DAC_TI, 2, 1, 2, 0);
    query_case(0, DAC_ATT, 2, 1, 2, 0);
    query_case(0, DAC_ICS, 4, 2, 2, 2);
    /* a hung engine: the detection fails bounded, the monitor stays on the
     * VGA, the error is kept (no second run), an OPEN tries again */
    struct vm m;
    vm_init(&m, 1, DAC_ICS, 4, 2, 4, 4);
    m.hang = 1;
    struct voodoo_io io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, 0x0002, 2, &disp) == 0);
    struct cm_voodoo_info info;
    CHECK(voodoo_owner_control(&owner, 3, CM_VOODOO_QUERY, &info, sizeof(info)) == -110);
    CHECK(monitor_vga(&m) && !owner.detected && owner.detect_error == -110 && owner.state == VOODOO_IDLE);
    uint64_t reads = m.reads;
    CHECK(voodoo_owner_control(&owner, 3, CM_VOODOO_QUERY, &info, sizeof(info)) == -110 && m.reads == reads);
    CHECK(owner.stats.detects == 1);
    m.hang = 0;
    struct cm_voodoo_open a = {640, 480, 60, 2, 1, 0};
    CHECK(voodoo_owner_open(&owner, 5, &a, &info) == 0 && owner.detected && !owner.detect_error);
    CHECK(info.fbi_mb == 4 && info.tmus == 2 && owner.stats.bringups == 2);
    CHECK(voodoo_owner_close(&owner, 5) == 0);
    CHECK(voodoo_owner_control(&owner, 3, CM_VOODOO_QUERY, &info, sizeof(info)) == 0 && info.tmu_mb[1] == 4);
    vm_free(&m);
}

/* ----------------------------------------------------------------- modes */
/* Round 3: every timing Glide's sst1InitFindVideoTimingStruct can return
 * without SLI, and its per-resolution fallback (voodoo_find_mode); an OPEN
 * at a new 120 Hz timing programs that entry's clock. */
static void test_modes(void)
{
    const struct voodoo_mode *m;
    CHECK((m = voodoo_find_mode(VOODOO_CVG, 640, 480, 120)) && m->refresh == 120 && m->clk16_khz == 50820);
    CHECK((m = voodoo_find_mode(VOODOO_CVG, 800, 600, 120)) && m->refresh == 120);
    CHECK((m = voodoo_find_mode(VOODOO_CVG, 1024, 768, 120)) && m->refresh == 60);       /* no 120 Hz 1024x768 */
    CHECK((m = voodoo_find_mode(VOODOO_CVG, 640, 400, 60)) && m->refresh == 70);         /* 640x400's base */
    CHECK((m = voodoo_find_mode(VOODOO_CVG, 960, 720, 85)) && m->refresh == 85);
    CHECK((m = voodoo_find_mode(VOODOO_CVG, 856, 480, 75)) && m->refresh == 60);
    CHECK((m = voodoo_find_mode(VOODOO_CVG, 512, 384, 72)) && m->refresh == 60);         /* 72 Hz is SLI-only */
    CHECK(!voodoo_find_mode(VOODOO_CVG, 1280, 1024, 60) && !voodoo_find_mode(VOODOO_CVG, 320, 240, 60));
    CHECK((m = voodoo_find_mode(VOODOO_SST1, 512, 384, 60)) && m->refresh == 60);        /* SST_ARCADE, asked by the client */
    CHECK((m = voodoo_find_mode(VOODOO_SST1, 512, 384, 100)) && m->refresh == 72);       /* sst1 512x384's base */
    CHECK((m = voodoo_find_mode(VOODOO_SST1, 800, 600, 120)) && m->refresh == 60);       /* no 120 Hz 800x600 on SST-1 */
    CHECK((m = voodoo_find_mode(VOODOO_SST1, 960, 720, 75)) && m->refresh == 60);
    CHECK(!voodoo_find_mode(VOODOO_SST1, 1024, 768, 60) && !voodoo_find_mode(VOODOO_NONE, 640, 480, 60));
    struct vm vm;
    vm_init(&vm, 1, DAC_ICS, 4, 2, 4, 4);
    struct voodoo_io io = io_of(&vm);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, 0x0002, 2, &disp) == 0);
    struct cm_voodoo_open a = {640, 480, 120, 2, 1, 0};
    struct cm_voodoo_info info;
    CHECK(voodoo_owner_open(&owner, 5, &a, &info) == 0 && info.refresh == 120 && info.width == 640);
    const struct voodoo_clk *c = voodoo_clock_params(VOODOO_CVG, VOODOO_DAC_ICS, owner.board.video16 ? 50820 : 101640);
    CHECK(c && owner.board.vid_pll.m == c->m && owner.board.vid_pll.n == c->n && owner.board.vid_pll.p == c->p);
    CHECK(voodoo_owner_close(&owner, 5) == 0 && vm.init_violations == 0);
    vm_free(&vm);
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

/* ------------------------------------------------------------- lifecycle */
/* Round 5 (point 1, correcting round 4's point 8): the board follows Glide
 * and the 3dfx Windows 9x driver. Every program's OPEN brings it up
 * (grSstWinOpen re-inits after grSstWinClose cleared hwInitP, cvg
 * gsst.c:470-549) and its CLOSE shuts it down into pass-through
 * (grSstWinClose's sst1InitShutdown, cvg gsst.c:1640-1730; sst1
 * gsst.c:1078-1130 initRestoreVideo = vgdrvr.c:79-81); the QUERY's
 * detection is a detection-only program (grGlideInit, then grGlideShutdown,
 * gglide.c:2009-2027). Each session still gets cleared texture memory and a
 * fresh monitor sense. The terminal shutdown ends a session whose process
 * is still there (DllMain's grGlideShutdown); nothing opens afterwards.
 * Standby is no board event: the owner has no standby entry point. */
static void lifecycle_case(int cvg)
{
    struct vm m;
    vm_init(&m, cvg, DAC_ICS, 4, 2, 2, 2);
    struct voodoo_io io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, cvg ? 0x0002 : 0x0001, 2, &disp) == 0);
    struct cm_voodoo_info info;
    CHECK(voodoo_owner_control(&owner, 19, CM_VOODOO_QUERY, &info, sizeof(info)) == 0 && info.fbi_mb == 4);
    CHECK(owner.stats.bringups == 1 && owner.stats.shutdowns == 1 && !owner.board.mapped && monitor_vga(&m));
    struct cm_voodoo_open a = {640, 480, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
    uint64_t si = m.siprocess_writes, vclk_off = m.vclk_disable_writes;
    for (uint32_t s = 1; s <= 3; s++) {
        for (int t = 0; t < 2; t++) memset(m.tex[t], 0xab, (size_t)m.tmu_mb[t] << 20);
        CHECK(voodoo_owner_open(&owner, 20 + s, &a, &info) == 0 && info.fullscreen && monitor_3d(&m));
        /* sst1InitRegisters again: the NAND/NOR measurement (Voodoo2), the
         * VCLK disable of initvg's bring-up (Voodoo Graphics) */
        CHECK(owner.stats.bringups == 1 + s && owner.board.mapped);
        if (cvg) CHECK(m.siprocess_writes > si);
        else CHECK(m.vclk_disable_writes > vclk_off);
        si = m.siprocess_writes; vclk_off = m.vclk_disable_writes;
        size_t dirty = 0;
        for (int t = 0; t < 2; t++)
            for (size_t i = 0; i < ((size_t)m.tmu_mb[t] << 20); i++) dirty += m.tex[t][i] != 0;
        CHECK(dirty == 0 && owner.board.texture_cleared == 1);
        if (cvg) CHECK(owner.board.monitor == 1 && (m.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO));
        /* round 5 (MODEL finding): the clock-delay check's chroma key/range
         * are back to sst1InitRenderingRegisters' zeros (Glide's cache) */
        CHECK(m.fbi[VR_CHROMARANGE] == 0 && m.fbi[VR_CHROMAKEY] == 0);
        CHECK(voodoo_owner_close(&owner, 20 + s) == 0 && monitor_vga(&m) && d.acquires == d.releases);
        /* sst1InitShutdown: command FIFO off, video reset and blanked, DRAM
         * refresh off, initEnable 0; the board is in pass-through */
        CHECK(!(m.fbi[VR_FBIINIT7] & VD_EN_CMDFIFO) && (m.fbi[VR_FBIINIT1] & VD_VIDEO_BLANK_EN));
        CHECK(!(m.fbi[VR_FBIINIT2] & VD_EN_DRAM_REFRESH) && vm_enable(&m) == 0);
        CHECK(!owner.board.mapped && !owner.board.cmdfifo && !owner.board.mode && owner.stats.shutdowns == 1 + s);
    }
    /* the terminal shutdown during a fullscreen session whose process is
     * still there: the monitor first, the session LOST, sst1InitShutdown */
    CHECK(voodoo_owner_open(&owner, 30, &a, &info) == 0 && monitor_3d(&m) && owner.stats.bringups == 5);
    CHECK(voodoo_owner_power_down(&owner) == 0);
    CHECK(monitor_vga(&m) && d.acquires == d.releases && owner.state == VOODOO_LOST && !owner.board.mapped);
    CHECK(owner.stats.shutdowns == 5 && vm_enable(&m) == 0 && !(m.fbi[VR_FBIINIT2] & VD_EN_DRAM_REFRESH));
    const uint32_t nop = 0;
    uint64_t writes = m.writes, reads = m.reads;
    CHECK(voodoo_owner_submit(&owner, 30, true, &nop, 1) == -32 && m.writes == writes);
    CHECK(voodoo_owner_close(&owner, 30) == 0 && owner.state == VOODOO_IDLE && m.writes == writes);
    memset(&info, 0, sizeof(info));
    CHECK(voodoo_owner_control(&owner, 31, CM_VOODOO_QUERY, &info, sizeof(info)) == 0 && info.fbi_mb == 4);
    CHECK(m.reads == reads && m.writes == writes);                    /* the kept detection answers */
    a.flags = 0;
    CHECK(voodoo_owner_open(&owner, 33, &a, &info) == -19 && m.writes == writes);   /* nothing opens again */
    CHECK(voodoo_owner_power_down(&owner) == 0 && owner.stats.shutdowns == 5 && m.writes == writes);
    CHECK(m.init_violations == 0);
    vm_free(&m);
    fprintf(stderr, "  lifecycle %s: detection + 4 sessions, 5 bring-ups and 5 shutdowns, terminal shutdown\n",
            cvg ? "voodoo2" : "voodoo1");
}
static void lfb_reg(uint32_t reg, uint32_t value)
{
    uint32_t w[] = {PKT1(reg, 1, 0), value};
    if (!owner.board.cmdfifo) w[0] = reg << 2;
    CHECK(voodoo_owner_submit(&owner, 91, owner.board.cmdfifo, w, 2) == 0);
}
static void test_lfb_access(void)
{
    CHECK(sizeof(struct cm_voodoo_lfb_access) == 16u);
    CHECK(offsetof(struct cm_voodoo_lfb_access, value) == 12u);
    for (unsigned cvg = 0; cvg < 2; cvg++) {
        struct vm m;
        vm_init(&m, cvg, DAC_ATT, cvg ? 4 : 2, 1, 2, 0);
        struct voodoo_io io = io_of(&m);
        struct desk d = {0};
        struct voodoo_display disp = {&d, desk_acquire, desk_release};
        CHECK(voodoo_owner_claim(&owner, &io, cvg ? 2 : 1, 2, &disp) == 0);
        struct cm_voodoo_open open = {640, 480, 60, 2, 1, CM_VOODOO_OPEN_FULLSCREEN};
        struct cm_voodoo_info info;
        CHECK(voodoo_owner_open(&owner, 91, &open, &info) == 0);
        uint32_t mode = (1u << VD_LFB_WRITEBUF_SHIFT) | (1u << VD_LFB_READBUF_SHIFT);
        lfb_reg(VR_LFBMODE, mode);
        struct cm_voodoo_lfb_access a = {0, 4, CM_VOODOO_LFB_STORE, 0x12345678};
        uint64_t writes = m.lfb_writes;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0);
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0);
        CHECK(m.lfb_writes == writes + 2); /* identical stores are two events */
        a.offset = 2; a.bytes = 2; a.value = 0xdef0;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0);
        a.offset = 0; a.bytes = 4; a.operation = CM_VOODOO_LFB_LOAD; a.value = 0;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0);
        CHECK(a.value == 0xdef05678 && m.fbi[VR_LFBMODE] == mode);
        a.offset = 2; a.bytes = 2;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && a.value == 0xdef0);
        /* Preserve the read controls in the actual device access. */
        static const uint32_t swizzled[] = {0xdef05678, 0x5678def0, 0x7856f0de, 0xf0de7856};
        for (unsigned flags = 0; flags < 4; flags++) {
            lfb_reg(VR_LFBMODE, mode | flags << 15);
            a.offset = 0; a.bytes = 4;
            CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && a.value == swizzled[flags]);
        }
        /* Distinct read/write aliases are hardware state, not one RAM image. */
        lfb_reg(VR_LFBMODE, 1u << VD_LFB_WRITEBUF_SHIFT);
        a.offset = 0; a.bytes = 4;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && !a.value);
        lfb_reg(VR_LFBMODE, mode | VD_LFB_YORIGIN);
        a.offset = 479u * VD_LFB_STRIDE;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && a.value == 0xdef05678);
        lfb_reg(VR_LFBMODE, mode);
        /* Repeated pipelined stores must execute twice, even if a RAM
         * comparison would have observed exactly one final stored value. */
        lfb_reg(VR_FBZMODE, VD_ENRECTCLIP | VD_RGBWRMASK | 1u << VD_DRAWBUFFER_SHIFT);
        lfb_reg(VR_CLIPLEFTRIGHT, 640); lfb_reg(VR_CLIPBOTTOMTOP, 480);
        lfb_reg(VR_ALPHAMODE, (1u << 4) | (4u << 8) | (4u << 12)); /* additive ONE,ONE */
        lfb_reg(VR_LFBMODE, mode | VD_LFB_ENPIXPIPE);
        a = (struct cm_voodoo_lfb_access){8, 2, CM_VOODOO_LFB_STORE, 0x0800};
        writes = m.lfb_writes;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0);
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && m.lfb_writes == writes + 2);
        a.operation = CM_VOODOO_LFB_LOAD;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && a.value == 0x1000);
        lfb_reg(VR_LFBMODE, mode);
        /* fx-tdfxfin Part 11: an operand of 1, 2 or 4 bytes at any byte
         * offset is one CPU access (the trapped instructions' operands):
         * loads assemble the bytes the board answers, a byte or misaligned
         * store reaches the board with exactly its byte lanes. */
        lfb_reg(VR_LFBMODE, mode);
        a = (struct cm_voodoo_lfb_access){0, 4, CM_VOODOO_LFB_STORE, 0x12345678};
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0);
        a = (struct cm_voodoo_lfb_access){1, 2, CM_VOODOO_LFB_LOAD, 0};
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && a.value == 0x3456);
        a = (struct cm_voodoo_lfb_access){3, 1, CM_VOODOO_LFB_LOAD, 0};
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && a.value == 0x12);
        uint64_t cycles = m.lfb_cycles;
        a = (struct cm_voodoo_lfb_access){2, 4, CM_VOODOO_LFB_LOAD, 0};           /* two pixel pairs */
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0);
        CHECK((a.value & 0xffffu) == 0x1234u && m.lfb_cycles == cycles + 2u && m.last_lfb_bytes == 4u);
        a = (struct cm_voodoo_lfb_access){1, 1, CM_VOODOO_LFB_STORE, 0xab};       /* the low pixel's high byte */
        writes = m.lfb_writes;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && m.lfb_writes == writes + 1);
        CHECK(m.last_lfb_at == VD_LFB_ADDR + 1u && m.last_lfb_bytes == 1u);
        /* fx-tdfxfin Part 13 (review r1 finding 12): FIFO room for each
         * doubleword a store covers (a crossing store is two data phases) */
        owner.fifo_free = 5;
        a = (struct cm_voodoo_lfb_access){2, 4, CM_VOODOO_LFB_STORE, 0x9abcdef0};
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && owner.fifo_free == 3u);
        a = (struct cm_voodoo_lfb_access){3, 2, CM_VOODOO_LFB_STORE, 0x1357};
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && owner.fifo_free == 1u);
        a = (struct cm_voodoo_lfb_access){4, 4, CM_VOODOO_LFB_STORE, 0x2468ace0};
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == 0 && owner.fifo_free == 0u);
        /* Every refusal precedes register, memory or selector I/O. */
        static const uint32_t bad[][3] = {
            {0, 0, 0}, {0, 3, 0}, {0, 8, 0}, {0x3fffff, 2, 0}, {0x3ffffe, 4, 1},
            {0x400000, 4, 0}, {0xfffffffc, 4, 1}, {0, 4, 2},
            {640u*2u, 2, 0}, {480u*VD_LFB_STRIDE, 4, 0},
            {640u*2u, 2, 1}, {480u*VD_LFB_STRIDE, 4, 1}
        };
        for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); i++) {
            a = (struct cm_voodoo_lfb_access){bad[i][0], bad[i][1], bad[i][2], 0x98765432};
            uint64_t before_reads = m.reads, before_writes = m.writes;
            CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == -22);
            CHECK(a.value == 0x98765432 && m.reads == before_reads && m.writes == before_writes);
        }
        a = (struct cm_voodoo_lfb_access){0, 4, CM_VOODOO_LFB_LOAD, 0x98765432};
        uint64_t before_reads = m.reads, before_writes = m.writes;
        CHECK(voodoo_owner_control(&owner, 92, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == -13);
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)-1) == -22);
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, NULL, sizeof(a)) == -22);
        CHECK(m.reads == before_reads && m.writes == before_writes && a.value == 0x98765432);
        /* A hung read cannot publish a success or a partial value. */
        m.hang = 1; m.freeze_clock = 1;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == -32);
        CHECK(a.value == 0x98765432 && owner.state == VOODOO_LOST && monitor_vga(&m));
        before_reads = m.reads;
        CHECK(voodoo_owner_control(&owner, 91, CM_VOODOO_LFB_ACCESS, &a, sizeof(a)) == -32);
        CHECK(m.reads == before_reads);
        m.hang = m.freeze_clock = 0;
        CHECK(voodoo_owner_close(&owner, 91) == 0);
        CHECK(m.lock_violations == 0 && m.fifo_hits == 0 && m.outside == 0);
        vm_free(&m);
    }
}

static void test_lifecycle(void)
{
    lifecycle_case(1);
    lifecycle_case(0);
    /* a terminal shutdown on a board never used touches nothing */
    struct vm m;
    vm_init(&m, 1, DAC_ICS, 4, 2, 4, 4);
    struct voodoo_io io = io_of(&m);
    struct desk d = {0};
    struct voodoo_display disp = {&d, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, 0x0002, 2, &disp) == 0);
    CHECK(voodoo_owner_power_down(&owner) == 0 && m.writes == 0 && m.init_enable_writes == 0);
    struct cm_voodoo_info info;
    CHECK(voodoo_owner_control(&owner, 3, CM_VOODOO_QUERY, &info, sizeof(info)) == -19 && m.writes == 0);
    vm_free(&m);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "all";
    struct { const char *n; void (*f)(void); } t[] = {{"init", test_init}, {"relay", test_relay}, {"triangle_cvg", test_triangle_cvg},
                                                     {"triangle_sst1", test_triangle_sst1}, {"fault", test_fault},
                                                     {"pick", test_pick}, {"wire", test_wire}, {"query", test_query},
                                                     {"modes", test_modes}, {"lifecycle", test_lifecycle},
                                                     {"lfb_access", test_lfb_access}};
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
