/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: hardware sequences of the Voodoo Graphics / Voodoo2 kernel
 * owner (see voodoo_hw.h). Each function cites the upstream routine whose
 * register access order it follows; line numbers are those of the vendored
 * bytes (third_party/glide3x/glide3x/{cvg,sst1}, hashes in SHA256SUMS) and
 * of Linux v6.1 drivers/video/fbdev/sstfb.c (SHA-256 428410a7...eaaf).
 * Glide is the reference for what the 3D library expects (cvg = Voodoo2,
 * sst1/init/initvg = Voodoo Graphics); sstfb.c supplies the DAC detection
 * and PLL programming in integer arithmetic, because Glide's
 * sst1InitComputeClkParams is floating point (dac.c:537-766). */
#include "voodoo_hw.h"
#include "voodoo_regs.h"

#define EOPNOTSUPP_ 95
#define ETIMEDOUT_ 110
#define ENODEV_ 19
#define EINVAL_ 22
#define EIO_ 5
#define ENOMEM_ 12

#define REG(i) ((uint32_t)(i) << 2)                          /* chip field 0 (sst->x) */
#define TREX(n, i) ((0x800u << (n)) + ((uint32_t)(i) << 2))  /* cvgdefs.h SST_TMU(sst,n) */
#define STABILIZE_READS 200000u    /* "for(n=0; n<200000; n++) sst1InitReturnStatus" */
#define STABILIZE_US 500000u
#define SPIN_US 100u               /* "for(delay=0;delay<10000;) delay++" busy loops */

#include "voodoo_modes.inc"

enum voodoo_chip voodoo_chip_of(uint16_t vendor, uint16_t device)
{
    if (vendor != 0x121au) return VOODOO_NONE;
    return device == 0x0001u ? VOODOO_SST1 : device == 0x0002u ? VOODOO_CVG : VOODOO_NONE;
}

const struct voodoo_mode *voodoo_find_mode(enum voodoo_chip chip, uint32_t width, uint32_t height, uint32_t refresh)
{
    const struct voodoo_mode *t = chip == VOODOO_CVG ? cvg_modes : sst1_modes;
    size_t n = chip == VOODOO_CVG ? sizeof(cvg_modes) / sizeof(*cvg_modes) : sizeof(sst1_modes) / sizeof(*sst1_modes);
    if (chip == VOODOO_NONE) return 0;
    for (size_t i = 0; i < n; i++)
        if (t[i].width == width && t[i].height == height && t[i].refresh == refresh) return &t[i];
    return 0;
}

/* ---- access ---- */
static uint32_t rd(struct voodoo_board *b, uint32_t at) { return b->io.read(b->io.ctx, at); }
static void wr(struct voodoo_board *b, uint32_t at, uint32_t v) { if (!b->fault) b->io.write(b->io.ctx, at, v); }
static uint32_t rreg(struct voodoo_board *b, uint32_t i) { return rd(b, REG(i)); }
static void wreg(struct voodoo_board *b, uint32_t i, uint32_t v) { wr(b, REG(i), v); }
static void setbits(struct voodoo_board *b, uint32_t i, uint32_t v) { wreg(b, i, rreg(b, i) | v); }
static void clrbits(struct voodoo_board *b, uint32_t i, uint32_t v) { wreg(b, i, rreg(b, i) & ~v); }
static void cfg(struct voodoo_board *b, uint32_t at, uint32_t v)
{
    if (b->fault && at != VD_PCI_INIT_ENABLE) return;
    if (at == VD_PCI_INIT_ENABLE) b->init_enable = v;
    b->io.cfg_write(b->io.ctx, at, v);
}
static uint32_t cfg_rd(struct voodoo_board *b, uint32_t at) { return b->io.cfg_read(b->io.ctx, at); }
static uint64_t now(struct voodoo_board *b) { return b->io.now(b->io.ctx); }
static void spin(struct voodoo_board *b) { if (b->io.delay) b->io.delay(b->io.ctx, SPIN_US); }
static uint32_t status(struct voodoo_board *b) { b->status_reads++; return rd(b, REG(VR_STATUS)); }
static int fail(struct voodoo_board *b, int e, const char *why)
{
    if (!b->fault) { b->fault = e; b->reason = why; }
    return b->fault;
}

/* sst1InitIdleLoop (cvg util.c:184-199), sst1InitIdleFBI (:228-248),
 * sst1InitIdleFBINoNOP (:259-277), sst1InitPciFifoIdleLoop (:201-214);
 * sstfb __sst_wait_idle (sstfb.c:217-237, 5 FBI-not-busy reads). Bounded. */
static int wait_status(struct voodoo_board *b, uint32_t busy, uint32_t need, bool nop, bool fifo_full)
{
    if (b->fault) return b->fault;
    if (nop) wreg(b, VR_NOPCMD, 0);
    uint64_t start = now(b);
    uint32_t count = 0;
    for (uint32_t reads = 0;; reads++) {
        uint32_t s = status(b);
        bool idle = fifo_full ? (s & VD_FIFOLEVEL) == VD_FIFOLEVEL : !(s & busy);
        if (idle) { if (++count >= need) return 0; } else count = 0;
        if (reads >= VOODOO_READ_CAP || now(b) - start > VOODOO_WAIT_US) return fail(b, -ETIMEDOUT_, "idle_timeout");
    }
}
static int idle_fbi_nonop(struct voodoo_board *b) { return wait_status(b, VD_FBI_BUSY, 6, false, false); }
static int idle_fbi(struct voodoo_board *b) { return wait_status(b, VD_FBI_BUSY, 3, true, false); }
static int sstfb_wait(struct voodoo_board *b) { return wait_status(b, VD_FBI_BUSY, 5, false, false); }
int voodoo_idle(struct voodoo_board *b)
{
    /* sst1InitIdle (util.c:55-94): with the command FIFO enabled the NOP
     * would have to travel through it; the owner's transport queues that
     * NOP itself, so the register path only polls (sst1InitIdleNoNOP). */
    return wait_status(b, VD_BUSY, 3, !b->cmdfifo, false);
}
uint32_t voodoo_fifo_free(struct voodoo_board *b) { return status(b) & VD_FIFOLEVEL; }
/* "for(n=0; n<N; n++) sst1InitReturnStatus(sstbase);" with a time bound. */
static void status_reads(struct voodoo_board *b, uint32_t n, uint32_t max_us)
{
    uint64_t start = now(b);
    for (uint32_t i = 0; i < n && !b->fault; i++) {
        (void)status(b);
        if ((i & 1023u) == 1023u && now(b) - start > max_us) break;
    }
}

/* ---- DAC (sstfb.c:240-279 access, :870-959 detection, :967-1100 PLL/mode) ---- */
static uint32_t dac_read(struct voodoo_board *b, uint32_t reg)
{
    wreg(b, VR_DACDATA, ((reg & 7u) << 8) | VD_DAC_READ_CMD);
    sstfb_wait(b);
    return rreg(b, VR_FBIINIT2) & 0xffu;     /* DAC_READ: fbiInit2 in remap mode */
}
static void dac_write(struct voodoo_board *b, uint32_t reg, uint32_t v)
{
    wreg(b, VR_DACDATA, ((reg & 7u) << 8) | (v & 0xffu));
    sstfb_wait(b);
}
static uint32_t dac_i_read(struct voodoo_board *b, uint32_t reg)
{
    dac_write(b, VD_DACREG_ADDR_I, reg);
    return dac_read(b, VD_DACREG_DATA_I);
}
static void dac_i_write(struct voodoo_board *b, uint32_t reg, uint32_t v)
{
    dac_write(b, VD_DACREG_ADDR_I, reg);
    dac_write(b, VD_DACREG_DATA_I, v);
}
/* The "backdoor": WMA 0, then RMR read four times; the fifth read is CR0. */
static void backdoor(struct voodoo_board *b)
{
    dac_write(b, VD_DACREG_WMA, 0);
    for (int i = 0; i < 4; i++) (void)dac_read(b, VD_DACREG_RMR);
}
static bool detect_att_ti(struct voodoo_board *b, uint32_t mir_want, uint32_t dir_want)
{
    for (int i = 0; i < 3 && !b->fault; i++) {               /* sst_detect_att / sst_detect_ti */
        backdoor(b);
        (void)dac_read(b, VD_DACREG_RMR);                     /* CR0 */
        uint32_t mir = dac_read(b, VD_DACREG_RMR), dir = dac_read(b, VD_DACREG_RMR);
        if (mir == mir_want && dir == dir_want) return true;
    }
    return false;
}
static bool detect_ics(struct voodoo_board *b)
{
    for (int i = 0; i < 5 && !b->fault; i++) {                /* sst_detect_ics */
        dac_write(b, VD_DACREG_ICS_PLLRMA, 0x1);
        uint32_t m1 = dac_read(b, VD_DACREG_ICS_PLLDATA); (void)dac_read(b, VD_DACREG_ICS_PLLDATA);
        dac_write(b, VD_DACREG_ICS_PLLRMA, 0x7);
        uint32_t m7 = dac_read(b, VD_DACREG_ICS_PLLDATA); (void)dac_read(b, VD_DACREG_ICS_PLLDATA);
        dac_write(b, VD_DACREG_ICS_PLLRMA, 0xb);
        uint32_t mb = dac_read(b, VD_DACREG_ICS_PLLDATA); (void)dac_read(b, VD_DACREG_ICS_PLLDATA);
        if (m1 == VD_ICS_PLL_CLK0_1_INI && m7 == VD_ICS_PLL_CLK0_7_INI && mb == VD_ICS_PLL_CLK1_B_INI) return true;
    }
    return false;
}
/* sst_calc_pll (sstfb.c:292-330), integer, unchanged. */
int voodoo_calc_pll(uint32_t khz, struct voodoo_pll *t)
{
    int freq = (int)khz, p = 3, best_n = -1, best_m = -1, best_err = freq;
    if (freq <= 0) return -EINVAL_;
    while (p >= 0 && (1 << p) * freq > (int)VD_VCO_MAX_KHZ) p--;
    if (p == -1) return -EINVAL_;
    for (int n = 1; n < 32; n++) {
        int m2 = (2 * freq * (1 << p) * (n + 2)) / (int)VD_DAC_FREF_KHZ - 4;
        int m = (m2 % 2) ? m2 / 2 + 1 : m2 / 2;
        if (m >= 128) break;
        int fout = ((int)VD_DAC_FREF_KHZ * (m + 2)) / ((1 << p) * (n + 2));
        int err = fout > freq ? fout - freq : freq - fout;
        if (err < best_err && m > 0) {
            best_n = n; best_m = m; best_err = err;
            if (200 * best_err < freq) break;
        }
    }
    if (best_n == -1) return -EINVAL_;
    t->p = (uint32_t)p; t->n = (uint32_t)best_n; t->m = (uint32_t)best_m;
    t->khz = VD_DAC_FREF_KHZ * (t->m + 2) / ((1u << t->p) * (t->n + 2));
    return 0;
}
enum { VID_CLOCK, GFX_CLOCK };
/* sst_set_pll_att_ti (sstfb.c:967-1019) and sst_set_pll_ics (:1021-1057). */
static void set_pll(struct voodoo_board *b, const struct voodoo_pll *t, int clock)
{
    if (b->dac == VOODOO_DAC_ICS) {
        dac_write(b, VD_DACREG_ICS_PLLRMA, VD_ICS_PLL_CTRL);
        uint32_t ctrl = dac_read(b, VD_DACREG_ICS_PLLDATA);
        if (clock == VID_CLOCK) {
            dac_write(b, VD_DACREG_ICS_PLLWMA, 0x0);
            dac_write(b, VD_DACREG_ICS_PLLDATA, t->m);
            dac_write(b, VD_DACREG_ICS_PLLDATA, t->p << 5 | t->n);
            dac_write(b, VD_DACREG_ICS_PLLWMA, VD_ICS_PLL_CTRL);
            dac_write(b, VD_DACREG_ICS_PLLDATA, (ctrl & 0xd8u) | VD_ICS_CLK0);
        } else {
            dac_write(b, VD_DACREG_ICS_PLLWMA, 0xa);
            dac_write(b, VD_DACREG_ICS_PLLDATA, t->m);
            dac_write(b, VD_DACREG_ICS_PLLDATA, t->p << 5 | t->n);
            dac_write(b, VD_DACREG_ICS_PLLWMA, VD_ICS_PLL_CTRL);
            dac_write(b, VD_DACREG_ICS_PLLDATA, ctrl & 0xefu);
        }
        b->io.delay(b->io.ctx, 300);
        return;
    }
    backdoor(b);
    uint32_t cr0 = dac_read(b, VD_DACREG_RMR);
    backdoor(b);
    dac_write(b, VD_DACREG_RMR, (cr0 & 0xf0u) | VD_CR0_EN_INDEXED | VD_CR0_8BIT | VD_CR0_PWDOWN);
    b->io.delay(b->io.ctx, 300);
    uint32_t cc = dac_i_read(b, VD_DACREG_CC_I);
    if (clock == VID_CLOCK) {
        dac_i_write(b, VD_DACREG_AC0_I, t->m);
        dac_i_write(b, VD_DACREG_AC1_I, t->p << 6 | t->n);
        dac_i_write(b, VD_DACREG_CC_I, (cc & 0x0fu) | VD_CC_CLKA | VD_CC_CLKA_C);
    } else {
        dac_i_write(b, VD_DACREG_BD0_I, t->m);
        dac_i_write(b, VD_DACREG_BD1_I, t->p << 6 | t->n);
        dac_i_write(b, VD_DACREG_CC_I, (cc & 0xf0u) | VD_CC_CLKB | VD_CC_CLKB_D);
    }
    b->io.delay(b->io.ctx, 300);
    dac_i_write(b, VD_DACREG_CR0_I, cr0 & ~VD_CR0_PWDOWN & ~VD_CR0_EN_INDEXED);
}
/* sst_set_vidmod_att_ti / sst_set_vidmod_ics (sstfb.c:1059-1100); the 24 bpp
 * values are sstfb.h DACREG_CR0_24BPP / DACREG_ICS_CMD_24BPP, the modes
 * Glide's sst1InitSetVidModeATT/ICS select (dac.c:1128-1204). */
static void set_vidmod(struct voodoo_board *b, bool video16)
{
    if (b->dac == VOODOO_DAC_ICS) {
        dac_write(b, VD_DACREG_ICS_CMD, video16 ? VD_ICS_CMD_16BPP : VD_ICS_CMD_24BPP);
        return;
    }
    backdoor(b);
    uint32_t cr0 = dac_read(b, VD_DACREG_RMR);
    backdoor(b);
    dac_write(b, VD_DACREG_RMR, (cr0 & 0x0fu) | (video16 ? VD_CR0_16BPP : VD_CR0_24BPP));
}
/* The bracket every Glide DAC routine runs around its DAC accesses
 * (dac.c:173-201/226-238 detection, :983-1048 ICS clocks, :1264-1300
 * indexed enable): FBI idle, save fbiInit1/2, video reset, DRAM refresh off,
 * initEnable |= FBIINIT23_REMAP; and back. */
struct bracket { uint32_t init1, init2, enable; };
static void dac_open(struct voodoo_board *b, struct bracket *k, uint32_t enable)
{
    idle_fbi_nonop(b);
    k->init1 = rreg(b, VR_FBIINIT1);
    k->init2 = rreg(b, VR_FBIINIT2);
    k->enable = enable;
    setbits(b, VR_FBIINIT1, VD_VIDEO_RESET);
    clrbits(b, VR_FBIINIT2, VD_EN_DRAM_REFRESH);
    idle_fbi_nonop(b);
    cfg(b, VD_PCI_INIT_ENABLE, enable | VD_FBIINIT23_REMAP);
    idle_fbi_nonop(b);
}
static void dac_close(struct voodoo_board *b, const struct bracket *k, uint32_t enable)
{
    cfg(b, VD_PCI_INIT_ENABLE, enable);
    idle_fbi_nonop(b);
    wreg(b, VR_FBIINIT1, k->init1);
    wreg(b, VR_FBIINIT2, k->init2);
    idle_fbi_nonop(b);
}
/* sst1InitDacDetect (cvg dac.c:173-241): ICS, then AT&T, then TI. */
static int dac_detect(struct voodoo_board *b)
{
    struct bracket k;
    dac_open(b, &k, VD_INITWR_EN);
    if (detect_ics(b)) b->dac = VOODOO_DAC_ICS;
    else if (detect_att_ti(b, VD_MIR_ATT, VD_DIR_ATT)) b->dac = VOODOO_DAC_ATT;
    else if (detect_att_ti(b, VD_MIR_TI, VD_DIR_TI)) b->dac = VOODOO_DAC_TI;
    dac_close(b, &k, VD_INITWR_EN | VD_PCI_FIFOWR_EN);
    if (b->fault) return b->fault;
    return b->dac == VOODOO_DAC_NONE ? fail(b, -ENODEV_, "dac_unknown") : 0;
}

/* sst1InitResetFbi (cvg util.c:491-536). */
static void reset_fbi(struct voodoo_board *b)
{
    uint32_t v = rreg(b, VR_FBIINIT0) | VD_GRX_RESET | VD_PCI_FIFO_RESET;
    wreg(b, VR_FBIINIT0, v); spin(b);
    v &= ~VD_PCI_FIFO_RESET;
    wreg(b, VR_FBIINIT0, v); spin(b);
    v &= ~VD_GRX_RESET;
    wreg(b, VR_FBIINIT0, v); spin(b);
}
/* sst1InitResetTmus: cvg util.c:369-489 (Voodoo2), sst1/init/initvg
 * util.c:248-330 (Voodoo Graphics, overflow/flush triangle). */
static int reset_tmus(struct voodoo_board *b)
{
    if (b->chip == VOODOO_CVG) {
        setbits(b, VR_FBIINIT3, VD_TEXMAP_DISABLE);
        spin(b);
        for (int tries = 0;; tries++) {   /* upstream: do { } while (delay == 50000), unbounded */
            wr(b, TREX(0, VR_TREXINIT0), b->tmu_init0[0]);
            wr(b, TREX(1, VR_TREXINIT0), b->tmu_init0[1]);
            spin(b);
            wr(b, TREX(0, VR_TREXINIT1), b->tmu_init1[0]);
            wr(b, TREX(1, VR_TREXINIT1), b->tmu_init1[1]);
            spin(b);
            wr(b, TREX(0, VR_TREXINIT1), b->tmu_init1[0] | VD_TEX_RESET_FIFO | VD_TEX_RESET_GRX);
            wr(b, TREX(1, VR_TREXINIT1), b->tmu_init1[1] | VD_TEX_RESET_FIFO | VD_TEX_RESET_GRX);
            spin(b);
            wr(b, TREX(1, VR_TREXINIT1), b->tmu_init1[1]);
            spin(b);
            wr(b, TREX(0, VR_TREXINIT1), b->tmu_init1[0]);
            spin(b);
            reset_fbi(b);
            clrbits(b, VR_FBIINIT3, VD_TEXMAP_DISABLE);
            spin(b);
            uint32_t n = 0;
            while ((status(b) & (VD_TMU_BUSY | VD_FBI_BUSY)) && n < 50000u) n++;
            if (n < 50000u) break;
            if (b->fault || tries >= 5) return fail(b, -ETIMEDOUT_, "tmu_reset");
        }
        wr(b, 0xf00000u, 0xdeadbeefu);     /* "first Texture downloads to TMU" fix */
        return voodoo_idle(b);
    }
    static const uint8_t clear_fbi[] = {VR_FBZCOLORPATH, VR_FOGMODE, VR_ALPHAMODE, VR_FBZMODE, VR_LFBMODE, VR_FOGCOLOR,
                                        VR_ZACOLOR, VR_CHROMAKEY, VR_STIPPLE, VR_C0, VR_C1, VR_TEXTUREMODE, VR_TLOD,
                                        VR_TDETAIL, VR_TEXBASEADDR, VR_TEXBASEADDR1, VR_TEXBASEADDR2, VR_TEXBASEADDR38};
    for (size_t i = 0; i < sizeof(clear_fbi); i++) wreg(b, clear_fbi[i], 0);
    wr(b, TREX(0, VR_TREXINIT1), b->tmu_init1[0] & ~(0xfu << 7));      /* ~SST_TEX_TT_FIFO_SIL */
    idle_fbi_nonop(b);
    wreg(b, VR_FBZCOLORPATH, VD_ENTEXTUREMAP);
    wreg(b, VR_FBZMODE, 0);                                            /* SST_DRAWBUFFER_FRONT */
    wreg(b, VR_VAX, 0); wreg(b, VR_VAY, 0);
    wreg(b, VR_VBX, 25u << VD_XY_FRACBITS); wreg(b, VR_VBY, 0);
    wreg(b, VR_VCX, 0); wreg(b, VR_VCY, 25u << VD_XY_FRACBITS);
    wreg(b, VR_S, 0); wreg(b, VR_T, 0); wreg(b, VR_W, 0);
    wreg(b, VR_DWDX, 0); wreg(b, VR_DWDY, 0);
    for (int i = 0; i < 2; i++) {
        wr(b, TREX(0, VR_DSDX), 69u << VD_ST_FRACBITS);
        wr(b, TREX(0, VR_DSDY), 69u << VD_ST_FRACBITS);
    }
    for (int i = 0; i < 2; i++) {
        wr(b, TREX(1, VR_DSDX), 0);
        wr(b, TREX(1, VR_DSDY), 0);
    }
    wreg(b, VR_TRIANGLECMD, 0);
    wreg(b, VR_NOPCMD, 0x1);
    status_reads(b, 25000, 100000);
    wr(b, TREX(0, VR_TREXINIT1), b->tmu_init1[0] | (1u << 16) | (1u << 17));   /* RG_TTCII_INH | USE_RG_TTCII_INH */
    status_reads(b, 100, 1000);
    status_reads(b, 25000, 100000);
    wr(b, TREX(0, VR_TREXINIT1), b->tmu_init1[0]);
    wreg(b, VR_FBZCOLORPATH, 0);
    wreg(b, VR_FBZMODE, 0);
    status_reads(b, 100, 1000);
    if (b->fault) return b->fault;
    return (status(b) & VD_TMU_BUSY) ? fail(b, -EIO_, "tmu_reset") : 0;
}
/* sst1InitSetGrxClk (cvg video.c:902-976) around sst1InitSetGrxClkICS/ATT
 * (dac.c:925-1053): reset FBI, DAC bracket, PLL (sstfb set_pll GFX_CLOCK),
 * 200000 status reads, unreset, then always sst1InitResetTmus. */
static int set_grx_clock(struct voodoo_board *b, uint32_t mhz)
{
    struct voodoo_pll t;
    if (voodoo_calc_pll(mhz * 1000u, &t)) return fail(b, -EINVAL_, "grx_pll");
    setbits(b, VR_FBIINIT0, VD_GRX_RESET | VD_PCI_FIFO_RESET);
    idle_fbi_nonop(b);
    uint32_t enable = cfg_rd(b, VD_PCI_INIT_ENABLE) & VD_INIT_ENABLE_OWNED;
    struct bracket k;
    dac_open(b, &k, enable);
    set_pll(b, &t, GFX_CLOCK);
    idle_fbi_nonop(b);
    dac_close(b, &k, enable);
    status_reads(b, STABILIZE_READS, STABILIZE_US);
    clrbits(b, VR_FBIINIT0, VD_PCI_FIFO_RESET);
    idle_fbi_nonop(b);
    clrbits(b, VR_FBIINIT0, VD_GRX_RESET);
    idle_fbi_nonop(b);
    b->grx_pll = t;
    if (b->fault) return b->fault;
    return reset_tmus(b);
}

/* sst1InitSetResolution: cvg video.c:835-864, sst1 initvg video.c:1021-1041. */
static void set_resolution(struct voodoo_board *b, const struct voodoo_mode *m, bool banked)
{
    uint32_t i2 = (rreg(b, VR_FBIINIT2) & ~VD_VIDEO_BUFFER_OFFSET) | ((uint32_t)m->mem_offset << VD_VIDEO_BUFFER_OFFSET_SHIFT);
    if (banked) i2 |= VD_DRAM_BANKING_CONFIG | VD_EN_DRAM_BANKED;
    wreg(b, VR_FBIINIT2, i2);
    if (b->chip == VOODOO_CVG) {
        wreg(b, VR_FBIINIT1, (rreg(b, VR_FBIINIT1) & ~VD_TILES_MASK_V2) |
             ((((uint32_t)m->tiles_in_x >> 1) & 0xfu) << VD_TILES_IN_X_SHIFT) |
             ((((uint32_t)m->tiles_in_x >> 5) & 0x1u) << VD_TILES_IN_X_MSB_SHIFT));
        b->fbi_init6 = (b->fbi_init6 & ~VD_TILES_IN_X_LSB) | (((uint32_t)m->tiles_in_x & 1u) << VD_TILES_IN_X_LSB_SHIFT);
        wreg(b, VR_FBIINIT6, b->fbi_init6);
    } else {
        wreg(b, VR_FBIINIT1, (rreg(b, VR_FBIINIT1) & ~VD_TILES_MASK_V1) |
             ((((uint32_t)m->tiles_in_x >> 1) & 0xfu) << VD_TILES_IN_X_SHIFT));
    }
}

/* sst1InitRenderingRegisters (cvg sst1init.c:749-855); the Voodoo2-only
 * setup and blit registers are skipped on Voodoo Graphics, which has none. */
static void rendering_registers(struct voodoo_board *b)
{
    for (uint32_t i = VR_VAX; i <= VR_DWDY; i++) wreg(b, i, 0);
    static const uint8_t fbi[] = {VR_FBZCOLORPATH, VR_FOGMODE, VR_ALPHAMODE, VR_FBZMODE, VR_LFBMODE, VR_CLIPLEFTRIGHT,
                                  VR_CLIPBOTTOMTOP, VR_FOGCOLOR, VR_ZACOLOR, VR_CHROMAKEY, VR_CHROMARANGE, VR_STIPPLE,
                                  VR_C0, VR_C1};
    for (size_t i = 0; i < sizeof(fbi); i++)
        if (fbi[i] != VR_CHROMARANGE || b->chip == VOODOO_CVG) wreg(b, fbi[i], 0);
    if (b->chip == VOODOO_CVG)
        for (uint32_t i = VR_SSETUPMODE; i <= VR_SSETUPMODE + 15u; i++) wreg(b, i, 0);
    wreg(b, VR_NOPCMD, 0x3);
    for (uint32_t i = 0; i < 32; i++) wreg(b, VR_FOGTABLE + i, 0);
    if (b->chip == VOODOO_CVG) {
        static const uint8_t blt[] = {VR_BLTSRCBASE, VR_BLTDSTBASE, VR_BLTXYSTRIDES, VR_BLTSRCCHROMA, VR_BLTDSTCHROMA,
                                      VR_BLTCLIPX, VR_BLTCLIPY, VR_BLTSRCXY, VR_BLTDSTXY, VR_BLTSIZE, VR_BLTROP,
                                      VR_BLTCOLOR, VR_BLTCOMMAND};
        for (size_t i = 0; i < sizeof(blt); i++) wreg(b, blt[i], 0);
    }
    for (uint32_t i = VR_TEXTUREMODE; i <= VR_TEXBASEADDR38; i++) wreg(b, i, 0);
    for (uint32_t i = 0; i < 24; i++) wreg(b, VR_NCCTABLE0 + i, 0);
    voodoo_idle(b);
    if (b->chip == VOODOO_CVG) { wreg(b, VR_TCHROMAKEY, 0); wreg(b, VR_TCHROMARANGE, 0); }
}

/* ---- device information (cvg info.c; initvg info.c is the same method) ---- */
#define XY_ONE (1u << VD_XY_FRACBITS)
static void draw_triangle(struct voodoo_board *b, uint32_t x, uint32_t y, uint32_t size)   /* info.c:93-111 */
{
    wreg(b, VR_VAX, x); wreg(b, VR_VAY, y);
    wreg(b, VR_VBX, x + XY_ONE * size); wreg(b, VR_VBY, y);
    wreg(b, VR_VCX, x); wreg(b, VR_VCY, y + XY_ONE * size);
    wreg(b, VR_S, 0); wreg(b, VR_T, 0); wreg(b, VR_W, 0);
    wreg(b, VR_DSDX, 1u << VD_ST_FRACBITS); wreg(b, VR_DTDX, 0); wreg(b, VR_DWDX, 0);
    wreg(b, VR_DSDY, 0); wreg(b, VR_DTDY, 1u << VD_ST_FRACBITS); wreg(b, VR_DWDY, 0);
    wreg(b, VR_TRIANGLECMD, 0);
}
static int read_sum4x4(struct voodoo_board *b, uint32_t x, uint32_t y, uint32_t *rs, uint32_t *gs, uint32_t *bs)
{                                                                  /* info.c:45-82 */
    wreg(b, VR_LFBMODE, 0);    /* SST_LFB_RGBALANES_ARGB | SST_LFB_READFRONTBUFFER */
    voodoo_idle(b);
    if (x & 1u) return -EINVAL_;
    uint32_t col = 0;
    *rs = *gs = *bs = 0;
    for (uint32_t ry = 0; ry < 4; ry++)
        for (uint32_t rx = 0; rx < 4; rx++) {
            if (!(rx & 1u)) col = rd(b, VD_LFB_ADDR + (y + ry) * VD_LFB_STRIDE + (x + rx) * 2u);
            else col >>= 16;
            *rs += ((col >> 11) & 0x1fu) << 3;
            *gs += ((col >> 5) & 0x3fu) << 2;
            *bs += (col & 0x1fu) << 3;
        }
    return b->fault;
}
static int init_sum_tables(struct voodoo_board *b)                  /* info.c:113-151 */
{
    uint32_t r, g, bl;
    for (uint32_t i = 0; i <= 0xfffu; i++) { b->rb_tbl[i] = -1; b->g_tbl[i] = -1; }
    wreg(b, VR_FBZCOLORPATH, VD_RGBSEL_C1);                      /* | SST_CC_PASS */
    wreg(b, VR_FBZMODE, VD_RGBWRMASK | VD_ENDITHER);             /* SST_DRAWBUFFER_FRONT */
    for (uint32_t c = 0; c <= 255u; c++) {
        wreg(b, VR_C1, (c << 16) | (c << 8) | c);
        draw_triangle(b, 0, 0, 36);
        if (read_sum4x4(b, 0, 0, &r, &g, &bl)) return -EIO_;
        if (r != bl || r > 0xfffu || g > 0xfffu || b->rb_tbl[r] != -1 || b->g_tbl[g] != -1) return -EIO_;
        b->rb_tbl[r] = (int16_t)c;
        b->g_tbl[g] = (int16_t)c;
    }
    return 0;
}
static int undither(const struct voodoo_board *b, uint32_t r, uint32_t g, uint32_t bl, uint32_t *out)
{
    if (r > 0xfffu || g > 0xfffu || bl > 0xfffu || b->rb_tbl[r] < 0 || b->g_tbl[g] < 0 || b->rb_tbl[bl] < 0) return -EIO_;
    *out = ((uint32_t)b->rb_tbl[r] << 16) | ((uint32_t)b->g_tbl[g] << 8) | (uint32_t)b->rb_tbl[bl];
    return 0;
}
static int tmu_config(struct voodoo_board *b)                       /* info.c:166-238 getTmuConfigData */
{
    uint32_t r, g, bl, rev;
    for (int pass = 0; pass < 2; pass++) {
        wr(b, TREX(0, VR_TREXINIT1), b->tmu_init1[0] | VD_TEX_SEND_CONFIG | (pass ? 5u << VD_TEX_SEND_CONFIG_SEL_SHIFT : 0));
        wr(b, TREX(1, VR_TREXINIT1), b->tmu_init1[1] | VD_TEX_SEND_CONFIG);
        wr(b, TREX(2, VR_TREXINIT1), b->tmu_init1[2] | VD_TEX_SEND_CONFIG);
        wreg(b, VR_FBZCOLORPATH, VD_RGBSEL_TMUOUT | VD_ENTEXTUREMAP);
        wreg(b, VR_TEXBASEADDR, 0);
        wreg(b, VR_TEXTUREMODE, VD_TFORMAT_AI88);                   /* | SST_TC_PASS | SST_TCA_PASS */
        wreg(b, VR_TLOD, 0);
        draw_triangle(b, 0, 0, 36);
        read_sum4x4(b, 0, 0, &r, &g, &bl);
        if (undither(b, r, g, bl, pass ? &rev : &b->tmu_config)) return -EIO_;
    }
    b->tmu_fab[0] = (rev >> 4) & 0xfu; b->tmu_fab[1] = (rev >> 12) & 0xfu; b->tmu_fab[2] = (rev >> 20) & 0xfu;
    b->tmu_config &= ~(0x7u | (0x7u << 7) | (0x7u << 14));
    b->tmu_config |= ((rev & 0x7u) + 3u) | ((((rev >> 8) & 0x7u) + 3u) << 7) | ((((rev >> 16) & 0x7u) + 3u) << 14);
    for (int t = 0; t < 3; t++) wr(b, TREX((uint32_t)t, VR_TREXINIT1), b->tmu_init1[t]);
    return b->fault;
}
#define SENSE2 0x92F56EB0u
#define SENSE1 0xF2A916B5u
#define SENSE0 0xBADBEEF1u
static uint32_t sense(struct voodoo_board *b, uint32_t tmu, uint32_t mem, uint32_t init)   /* info.c:252-284 */
{
    uint32_t tex = VD_TEX_ADDR + (tmu << 21);
    voodoo_idle(b);
    wr(b, TREX(tmu, VR_TREXINIT0), init | (b->tmu_init0[tmu] & ~0x7000u));
    voodoo_idle(b);
    wreg(b, VR_TEXBASEADDR, 0x200000u >> 3); wr(b, tex, SENSE2);
    wreg(b, VR_TEXBASEADDR, 0x100000u >> 3); wr(b, tex, SENSE1);
    wreg(b, VR_TEXBASEADDR, 0x000000u >> 3); wr(b, tex, SENSE0);
    wreg(b, VR_TEXBASEADDR, mem >> 3);
    draw_triangle(b, 0, 0, 4);
    voodoo_idle(b);
    uint32_t v = rd(b, VD_LFB_ADDR);
    voodoo_idle(b);
    wr(b, TREX(tmu, VR_TREXINIT0), b->tmu_init0[tmu]);
    voodoo_idle(b);
    return v;
}
static int tmu_memory(struct voodoo_board *b, uint32_t tmu, uint32_t *mb)          /* info.c:286-345 */
{
    wreg(b, VR_LFBMODE, 0);                                       /* ARGB lanes | READFRONTBUFFER */
    wreg(b, VR_FBZMODE, VD_RGBWRMASK);                            /* DRAWBUFFER_FRONT | RGBWRMASK */
    wreg(b, VR_FBZCOLORPATH, VD_RGBSEL_TMUOUT | VD_ENTEXTUREMAP);
    wreg(b, VR_TEXTUREMODE, VD_TFORMAT_RGB565 | VD_TC_REPLACE | VD_TCA_REPLACE);
    wreg(b, VR_TLOD, 0);
    for (uint32_t i = 0; i < tmu; i++) wr(b, TREX(i, VR_TEXTUREMODE), 0);   /* TC_PASS | TCA_PASS */
    if (sense(b, tmu, 0x200000u, 0x5000u) == SENSE2) { *mb = 4; return 0; }
    if (sense(b, tmu, 0x100000u, 0x2000u) == SENSE1) { *mb = 2; return 0; }
    if (sense(b, tmu, 0x000000u, 0x2000u) == SENSE0) { *mb = 1; return 0; }
    return b->fault ? b->fault : -EIO_;
}
static void lfb_put(struct voodoo_board *b, uint32_t x, uint32_t y, uint32_t v)
{
    b->io.write16(b->io.ctx, VD_LFB_ADDR + (x << 1) + (y << 11), v & 0xffffu);
}
static uint32_t lfb_get(struct voodoo_board *b, uint32_t x, uint32_t y)
{
    uint32_t at = VD_LFB_ADDR + (x << 1) + (y << 11);
    uint32_t w = rd(b, at & ~3u);
    return (at & 2u) ? w >> 16 : w & 0xffffu;
}
static uint32_t fbi_mem_size(struct voodoo_board *b)            /* cvg info.c:416-512 fbiMemSize */
{
    const struct voodoo_mode *m800 = voodoo_find_mode(b->chip, 800, 600, 60), *m640 = voodoo_find_mode(b->chip, 640, 480, 60);
    uint32_t init0 = rreg(b, VR_FBIINIT0), init1 = rreg(b, VR_FBIINIT1), init2 = rreg(b, VR_FBIINIT2), mb = 0;
    clrbits(b, VR_FBIINIT0, VD_MEM_FIFO_EN);
    setbits(b, VR_FBIINIT2, VD_EN_DRAM_REFRESH);
    idle_fbi(b);
    wreg(b, VR_FBZCOLORPATH, 0);                                   /* SST_CC_MONE */
    wreg(b, VR_FOGMODE, 0);
    wreg(b, VR_FBZMODE, VD_RGBWRMASK | VD_ZAWRMASK);
    idle_fbi(b);
    set_resolution(b, m800, true);
    idle_fbi(b);
    wreg(b, VR_LFBMODE, VD_LFB_ZZ | (2u << VD_LFB_READBUF_SHIFT)); /* WRITEFRONT | READDEPTHABUFFER */
    idle_fbi(b);
    lfb_put(b, 128, 100, 0xdead); lfb_put(b, 0, 0, 0); lfb_put(b, 798, 599, 0xffff);
    lfb_put(b, 200, 200, 0x55aa); lfb_put(b, 20, 20, 0xffff); lfb_put(b, 400, 400, 0);
    idle_fbi(b);
    if (lfb_get(b, 128, 100) == 0xdead && lfb_get(b, 200, 200) == 0x55aa) {
        mb = 4;
        wreg(b, VR_LFBMODE, VD_LFB_565 | (1u << VD_LFB_READBUF_SHIFT));
        idle_fbi(b);
        goto done;
    }
    set_resolution(b, m640, false);
    wreg(b, VR_LFBMODE, VD_LFB_565);                                /* WRITEFRONT | READFRONT */
    idle_fbi(b);
    lfb_put(b, 50, 100, 0xdead); lfb_put(b, 0, 0, 0); lfb_put(b, 638, 479, 0xffff);
    wreg(b, VR_LFBMODE, VD_LFB_565 | (1u << VD_LFB_WRITEBUF_SHIFT)); /* WRITEBACK | READFRONT */
    idle_fbi(b);
    lfb_put(b, 178, 436, 0xaa55); lfb_put(b, 20, 20, 0); lfb_put(b, 400, 400, 0xffff);
    idle_fbi(b);
    if (lfb_get(b, 50, 100) == 0xdead) {
        wreg(b, VR_LFBMODE, VD_LFB_565 | (1u << VD_LFB_READBUF_SHIFT));
        idle_fbi(b);
        if (lfb_get(b, 178, 436) == 0xaa55) { mb = 2; goto done; }
    }
    wreg(b, VR_LFBMODE, VD_LFB_565);
    idle_fbi(b);
    lfb_put(b, 10, 10, 0xdead); lfb_put(b, 8, 8, 0); lfb_put(b, 340, 340, 0xffff);
    lfb_put(b, 100, 200, 0x5a5a); lfb_put(b, 66, 0, 0); lfb_put(b, 360, 360, 0xffff);
    idle_fbi(b);
    if (lfb_get(b, 10, 10) == 0xdead && lfb_get(b, 100, 200) == 0x5a5a) mb = 1;
done:
    wreg(b, VR_FBIINIT0, init0);
    wreg(b, VR_FBIINIT1, init1);
    wreg(b, VR_FBIINIT2, init2);
    idle_fbi(b);
    return mb;
}
/* sst1InitFillDeviceInfo (cvg info.c:566-632): up to five attempts of
 * sst1InitGetFbiInfo (:515-548) then sst1InitGetTmuInfo (:348-410). The
 * silicon-process measurement that follows (sst1InitMeasureSiProcess) only
 * feeds sst1InitSetClkDelays, which is not ported (report). */
static int fill_device_info(struct voodoo_board *b)
{
    for (int i = 0; i < 5 && !b->fault; i++) {
        b->fbi_mem_mb = fbi_mem_size(b);
        b->fbi_config = (rreg(b, VR_FBIINIT3) >> VD_FBI_MEM_TYPE_SHIFT) & 7u;
        if (b->chip == VOODOO_CVG) {
            b->board_id = (rreg(b, VR_FBIINIT5) >> 5) & 0xfu;
            if (rreg(b, VR_FBIINIT7) & 1u) b->board_id |= 0x10u;
        } else b->board_id = (b->fbi_config >> 2) & 1u;
        if (init_sum_tables(b) || tmu_config(b)) continue;
        b->tmus = 1;
        b->tmu_revision = b->tmu_config & 7u;
        if (tmu_memory(b, 0, &b->tmu_mem_mb[0])) continue;
        if (b->tmu_config & (1u << 6)) { b->tmus++; if (tmu_memory(b, 1, &b->tmu_mem_mb[1])) continue; }
        if (b->tmu_config & (1u << 13)) { b->tmus++; if (tmu_memory(b, 2, &b->tmu_mem_mb[2])) continue; }
        return 0;
    }
    return b->fault ? b->fault : -EIO_;
}

/* ---- board bring-up ---- */
/* sst1InitRegisters: cvg sst1init.c:421-747, sst1 initvg sst1init.c:280-.. */
int voodoo_board_init(struct voodoo_board *b, const struct voodoo_io *io, uint16_t device, uint8_t revision)
{
    if (!b || !io || !io->cfg_read || !io->cfg_write || !io->read || !io->write || !io->write16 || !io->now || !io->delay)
        return -EINVAL_;
    enum voodoo_chip chip = voodoo_chip_of(0x121au, device);
    if (chip == VOODOO_NONE) return -ENODEV_;
    for (size_t i = 0; i < sizeof(*b); i++) ((unsigned char *)b)[i] = 0;
    b->io = *io; b->device = device; b->revision = revision; b->chip = chip; b->vga = true;
    /* sst1InitMapBoard defaults (cvg sst1init.c:391-394): passthrough polarity */
    b->pass_disable = VD_EN_VGA_PASSTHRU; b->pass_enable = 0;
    for (int t = 0; t < 3; t++) { b->tmu_init0[t] = VD_TREXINIT0_DEFAULT; b->tmu_init1[t] = VD_TREXINIT1_DEFAULT; }
    bool cvg = chip == VOODOO_CVG;
    if (!cvg) cfg(b, VD_PCI_VCLK_DISABLE, 0);
    cfg(b, VD_PCI_INIT_ENABLE, VD_INITWR_EN);
    cfg(b, VD_PCI_BUS_SNOOP0, 0);
    cfg(b, VD_PCI_BUS_SNOOP1, 0);
    status_reads(b, 3, 1000);
    uint32_t ft = cvg ? 0x8u : (revision == 2 ? 0x8u : 0xau), tf = 0x8u;
    uint32_t i3 = ((cvg ? VD_FBIINIT3_DEFAULT_V2 : VD_FBIINIT3_DEFAULT_V1) & ~(VD_FT_CLK_DEL | VD_TF_FIFO_THRESH)) |
        (ft << VD_FT_CLK_DEL_SHIFT) | (tf << VD_TF_FIFO_THRESH_SHIFT);
    wreg(b, VR_FBIINIT3, i3);
    status_reads(b, 3, 1000);
    setbits(b, VR_FBIINIT1, VD_VIDEO_RESET);
    status_reads(b, 3, 1000);
    setbits(b, VR_FBIINIT0, VD_GRX_RESET | VD_PCI_FIFO_RESET);
    idle_fbi_nonop(b);
    clrbits(b, VR_FBIINIT0, VD_PCI_FIFO_RESET);
    idle_fbi_nonop(b);
    clrbits(b, VR_FBIINIT0, VD_GRX_RESET);
    idle_fbi_nonop(b);
    wreg(b, VR_FBIINIT0, cvg ? VD_FBIINIT0_DEFAULT_V2 : VD_FBIINIT0_DEFAULT_V1);
    wreg(b, VR_FBIINIT1, VD_FBIINIT1_DEFAULT);
    wreg(b, VR_FBIINIT2, VD_FBIINIT2_DEFAULT);
    wreg(b, VR_FBIINIT3, i3);
    wreg(b, VR_FBIINIT4, VD_FBIINIT4_DEFAULT);
    if (cvg) {
        wreg(b, VR_FBIINIT5, VD_FBIINIT5_DEFAULT);
        wreg(b, VR_FBIINIT6, VD_FBIINIT6_DEFAULT);
        b->fbi_init6 = VD_FBIINIT6_DEFAULT;
        wreg(b, VR_FBIINIT7, VD_FBIINIT7_DEFAULT);
    }
    idle_fbi_nonop(b);
    cfg(b, VD_PCI_INIT_ENABLE, VD_INITWR_EN | VD_PCI_FIFOWR_EN);
    if (dac_detect(b)) goto out;
    if (!cvg) {                                     /* initvg: trexInit0/1 written here, per TMU */
        for (uint32_t t = 0; t < 3; t++) {
            wr(b, TREX(t, VR_TREXINIT0), b->tmu_init0[t]); idle_fbi_nonop(b);
            wr(b, TREX(t, VR_TREXINIT1), b->tmu_init1[t]); idle_fbi_nonop(b);
        }
    }
    if (set_grx_clock(b, 16)) goto out;
    b->grx_done = false;
    clrbits(b, VR_FBIINIT1, VD_PCI_WRWS_1);
    idle_fbi_nonop(b);
    setbits(b, VR_FBIINIT1, VD_LFB_READ_EN);
    wreg(b, VR_FBIINIT2, rreg(b, VR_FBIINIT2) & ~VD_SWAP_ALGORITHM);        /* SST_SWAP_VSYNC */
    setbits(b, VR_FBIINIT4, VD_EN_LFB_RDAHEAD);
    setbits(b, VR_FBIINIT3, VD_ALT_REGMAPPING);
    setbits(b, VR_FBIINIT0, VD_EN_ENDIAN_SWAP);
    wreg(b, VR_FBIINIT2, (rreg(b, VR_FBIINIT2) & ~VD_DRAM_REFRESH_CNTR) | VD_DRAM_REFRESH_16MS);
    idle_fbi_nonop(b);
    setbits(b, VR_FBIINIT2, VD_EN_DRAM_REFRESH);
    idle_fbi_nonop(b);
    if (cvg) {                                      /* memory timings, defaults */
        uint32_t i1 = rreg(b, VR_FBIINIT1), i2 = rreg(b, VR_FBIINIT2) | VD_EN_DRAM_RD_AHEAD_FIFO | VD_EN_FAST_RD_AHEAD_WR;
        wreg(b, VR_FBIINIT1, i1); status_reads(b, 1, 1000);
        wreg(b, VR_FBIINIT2, i2); status_reads(b, 1, 1000);
    }
    idle_fbi_nonop(b);
    set_resolution(b, voodoo_find_mode(chip, 640, 480, 60), false);
    idle_fbi_nonop(b);
    wreg(b, VR_C1, 0); wreg(b, VR_C0, 0); wreg(b, VR_ZACOLOR, 0);
    wreg(b, VR_CLIPLEFTRIGHT, 100); wreg(b, VR_CLIPBOTTOMTOP, 100);
    wreg(b, VR_FBZMODE, VD_RGBWRMASK | VD_ZAWRMASK);
    wreg(b, VR_FASTFILLCMD, 0);
    wreg(b, VR_NOPCMD, 0x1);
    idle_fbi_nonop(b);
    rendering_registers(b);
    b->tmu_revision = 0xdead;
    if (fill_device_info(b)) { fail(b, -EIO_, "device_info"); goto out; }
    idle_fbi_nonop(b);
    rendering_registers(b);
    idle_fbi_nonop(b);
    if (cvg) {
        setbits(b, VR_FBIINIT0, VD_EN_LFB_MEMFIFO); idle_fbi_nonop(b);
        setbits(b, VR_FBIINIT0, VD_EN_TEX_MEMFIFO); idle_fbi_nonop(b);
    }
    static const uint8_t video0[] = {VR_VRETRACE, VR_BACKPORCH, VR_VIDEODIMENSIONS, VR_HSYNC, VR_VSYNC, VR_VIDEOFILTER};
    for (size_t i = 0; i < sizeof(video0); i++) wreg(b, video0[i], 0);
    idle_fbi_nonop(b);
    b->init_enable = cfg_rd(b, VD_PCI_INIT_ENABLE);
    if (!b->fault && (!b->fbi_mem_mb || b->tmus < 1 || b->tmus > 2)) fail(b, -EOPNOTSUPP_, "topology");
out:
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    b->mapped = true;
    return 0;
}

/* sst1InitCalcGrxClk: cvg dac.c:473-506, initvg dac.c (board straps). */
static uint32_t calc_grx_mhz(struct voodoo_board *b)
{
    if (b->chip == VOODOO_CVG) {
        if (b->tmus == 1 && b->fbi_mem_mb == 2 && b->tmu_mem_mb[0] == 2) return 83;
        return 50u + ((rreg(b, VR_FBIINIT7) >> 2) & 0x3fu);
    }
    uint32_t f = 40u + (((b->tmu_config >> 3) & 7u) << 2) + (b->fbi_config & 3u);
    return (b->board_id && f == 54u) ? 50u : f;
}
/* sst1InitGamma / sst1InitGammaTable (gamma.c:150-215) and the gamma 1.0
 * ramp of sst1InitGammaRGB (gamma.c:60-148, including its 33rd entry). */
int voodoo_gamma(struct voodoo_board *b, const uint8_t *red, const uint8_t *green, const uint8_t *blue)
{
    if (!b || !b->mapped || b->fault) return b ? (b->fault ? b->fault : -ENODEV_) : -EINVAL_;
    bool reset = (rreg(b, VR_FBIINIT1) & VD_VIDEO_RESET) != 0;
    if (reset) { idle_fbi_nonop(b); clrbits(b, VR_FBIINIT1, VD_VIDEO_RESET); idle_fbi_nonop(b); }
    for (uint32_t x = 0; x < 32; x++) {
        uint32_t r = red ? red[x] : x << 3, g = green ? green[x] : x << 3, bl = blue ? blue[x] : x << 3;
        wreg(b, VR_CLUTDATA, (x << 24) | (r << 16) | (g << 8) | bl);
    }
    wreg(b, VR_CLUTDATA, red && green && blue ? (32u << 24) | 0xffffffu : (32u << 24) | (0xffu << 16));
    if (reset) { idle_fbi_nonop(b); setbits(b, VR_FBIINIT1, VD_VIDEO_RESET); idle_fbi_nonop(b); }
    return b->fault;
}
/* sst1InitClearSwapPending (cvg util.c:297-336), bounded vsync wait. */
static void clear_swap_pending(struct voodoo_board *b)
{
    voodoo_idle(b);
    uint32_t shown = VD_DISPLAYED(status(b));
    uint64_t start = now(b);
    while (!b->fault) {
        uint32_t v = rreg(b, VR_VRETRACE) & 0xfffu;
        if ((status(b) & VD_VRETRACE) && v <= 100 && v >= 10) break;
        if (now(b) - start > VOODOO_WAIT_US) { fail(b, -ETIMEDOUT_, "vsync_timeout"); return; }
    }
    wreg(b, VR_SWAPBUFFERCMD, 0x1); wreg(b, VR_NOPCMD, 0);
    for (int i = 0; i < 17; i++) { wreg(b, VR_SWAPBUFFERCMD, 0); wreg(b, VR_NOPCMD, 0); }
    if (shown) { wreg(b, VR_SWAPBUFFERCMD, 0); wreg(b, VR_NOPCMD, 0); }
    voodoo_idle(b);
}
static int set_video_clock(struct voodoo_board *b, uint32_t khz)        /* sst1InitSetVidClk + ICS/ATT */
{
    struct voodoo_pll t;
    if (voodoo_calc_pll(khz, &t)) return fail(b, -EINVAL_, "vid_pll");
    uint32_t enable = cfg_rd(b, VD_PCI_INIT_ENABLE) & VD_INIT_ENABLE_OWNED;
    struct bracket k;
    dac_open(b, &k, enable);
    set_pll(b, &t, VID_CLOCK);
    idle_fbi_nonop(b);
    dac_close(b, &k, enable);
    b->vid_pll = t;
    return b->fault;
}
static int set_vid_mode(struct voodoo_board *b, bool video16)            /* sst1InitSetVidMode */
{
    uint32_t enable = cfg_rd(b, VD_PCI_INIT_ENABLE) & VD_INIT_ENABLE_OWNED;
    struct bracket k;
    dac_open(b, &k, enable);
    set_vidmod(b, video16);
    idle_fbi_nonop(b);
    dac_close(b, &k, enable);
    return b->fault;
}

/* sst1InitVideoBuffers (cvg video.c:115-734, switchPassThru FXFALSE) and
 * sst1InitVideo (initvg video.c:46-749, without its final relay switch). */
int voodoo_video_open(struct voodoo_board *b, uint32_t width, uint32_t height, uint32_t refresh, uint32_t ncol,
                      uint32_t naux)
{
    if (!b || !b->mapped) return -ENODEV_;
    if (b->fault) return b->fault;
    bool cvg = b->chip == VOODOO_CVG;
    const struct voodoo_mode *m = voodoo_find_mode(b->chip, width, height, refresh);
    if (!m || ncol < 2 || ncol > 3 || naux > 1) return -EINVAL_;
    uint32_t pages = b->fbi_mem_mb == 1 ? 256u : b->fbi_mem_mb == 2 ? 512u : 1024u;
    if (!cvg && (ncol != 2 || naux != 1)) return -EINVAL_;   /* Voodoo Graphics: 2 colour + 1 aux, fixed */
    if (cvg && ncol == 2 && naux == 0 && pages > 3u * m->mem_offset) naux++;
    if (pages < (ncol + naux) * m->mem_offset) return -ENOMEM_;
    if (!cvg && !m->memfifo[b->fbi_mem_mb == 1 ? 0 : b->fbi_mem_mb == 2 ? 1 : 2]) return -ENOMEM_;
    bool video16 = false;                          /* fbiVideo16BPP = 0, then the table's limits */
    if (!m->ok24) video16 = true;
    if (!cvg && (b->board_id == 1 ? m->clk24_khz > 81000u : (refresh >= 85 || width == 800 || width == 960))) video16 = true;
    setbits(b, VR_FBIINIT1, VD_VIDEO_RESET);
    if (!cvg) cfg(b, VD_PCI_VCLK_ENABLE, 0);
    wreg(b, VR_HSYNC, ((uint32_t)m->hsync_off << 16) | m->hsync_on);
    wreg(b, VR_VSYNC, ((uint32_t)m->vsync_off << 16) | m->vsync_on);
    wreg(b, VR_BACKPORCH, ((uint32_t)m->vback << 16) | m->hback);
    wreg(b, VR_VIDEODIMENSIONS, ((uint32_t)m->height << 16) | (uint32_t)(m->width - 1u));
    b->mode = m; b->ncol = ncol; b->naux = naux; b->mem_pages = pages; b->video16 = video16;
    set_resolution(b, m, b->fbi_mem_mb == 4);
    b->grx_mhz = calc_grx_mhz(b);
    uint32_t vfifo = b->grx_mhz < 45u ? m->vfifo - 4u : m->vfifo;
    wreg(b, VR_FBIINIT3, (rreg(b, VR_FBIINIT3) & ~VD_VIDEO_FIFO_THRESH) | (vfifo << VD_VIDEO_FIFO_THRESH_SHIFT));
    idle_fbi_nonop(b);
    wreg(b, VR_FBIINIT3, (rreg(b, VR_FBIINIT3) & ~VD_YORIGIN) | ((uint32_t)(m->height - 1u) << VD_YORIGIN_SHIFT));
    idle_fbi_nonop(b);
    const uint32_t lwm = 23, hwm = 54, pci_lwm = 13;
    idle_fbi_nonop(b);
    clrbits(b, VR_FBIINIT4, VD_MEM_FIFO_ROW_BASE | VD_MEM_FIFO_ROW_ROLL | VD_MEM_FIFO_LWM);
    idle_fbi_nonop(b);
    setbits(b, VR_FBIINIT4, (pages - 1u) << VD_MEM_FIFO_ROW_ROLL_SHIFT);
    idle_fbi_nonop(b);
    if (cvg) {                                       /* sst1InitAllocBuffersDirect (video.c:672-707) */
        uint32_t alloc = ncol == 3 ? (naux ? VD_BUFFER_ALLOC_3C1Z : VD_BUFFER_ALLOC_3C0Z) : VD_BUFFER_ALLOC_2C1Z;
        wreg(b, VR_FBIINIT5, (rreg(b, VR_FBIINIT5) & ~VD_BUFFER_ALLOC) | alloc);
        status_reads(b, 1, 1000);
    }
    setbits(b, VR_FBIINIT4, ((ncol + naux) * m->mem_offset) << VD_MEM_FIFO_ROW_BASE_SHIFT);
    idle_fbi_nonop(b);
    setbits(b, VR_FBIINIT4, lwm << VD_MEM_FIFO_LWM_SHIFT);
    idle_fbi_nonop(b);
    wreg(b, VR_FBIINIT0, (rreg(b, VR_FBIINIT0) & ~VD_PCI_FIFO_LWM) | (pci_lwm << VD_PCI_FIFO_LWM_SHIFT));
    idle_fbi_nonop(b);
    uint32_t entries;
    if (cvg) {
        int e = (65536 - (int)(((int)(pages - 1u) - (int)((ncol + naux) * m->mem_offset)) * 512)) >> 5;
        if (e <= 256) e = 0x100;
        else if (e >= 2048) return fail(b, -EINVAL_, "memfifo");
        entries = (uint32_t)e;
    } else entries = m->memfifo[b->fbi_mem_mb == 1 ? 0 : b->fbi_mem_mb == 2 ? 1 : 2];
    if (cvg || !(b->fbi_mem_mb == 1 && m->width > 512)) {
        b->memfifo_status_lwm = (entries << 5) | 0x1fu;
        wreg(b, VR_FBIINIT0, (rreg(b, VR_FBIINIT0) & ~(VD_MEM_FIFO_EN | VD_MEM_FIFO_HWM | VD_PCI_FIFO_LWM | VD_MEM_FIFO_BURST_HWM)) |
             (entries << VD_MEM_FIFO_HWM_SHIFT) | (pci_lwm << VD_PCI_FIFO_LWM_SHIFT) |
             (hwm << VD_MEM_FIFO_BURST_HWM_SHIFT) | VD_MEM_FIFO_EN);
    }
    uint32_t vin = cvg ? 1u : 0u, vout = cvg ? 0u : (b->revision == 2 ? 2u : 0u);
    uint32_t mask = cvg ? VD_VIDEO_MASK_V2 : VD_VIDEO_MASK_V1;
    uint32_t oe = VD_VIDEO_DATA_OE_EN | VD_VIDEO_BLANK_OE_EN | VD_VIDEO_HVSYNC_OE_EN | VD_VIDEO_DCLK_OE_EN |
        (vin << VD_VCLK_DEL_SHIFT) | (vout << VD_VCLK_2X_OUT_DEL_SHIFT);
    uint32_t misc = (m->misc & 1u ? 1u << 20 : 0) | (m->misc & 2u ? 1u << 21 : 0) | (m->misc & 4u ? 1u << 23 : 0) |
        (m->misc & 8u ? 1u << 24 : 0);
    if (video16) {
        wreg(b, VR_FBIINIT1, (rreg(b, VR_FBIINIT1) & ~mask) | oe | VD_VIDEO_VCLK_SEL);
        idle_fbi_nonop(b);
        if (cvg) setbits(b, VR_FBIINIT5, misc);
    } else {
        if (cvg) {
            wreg(b, VR_FBIINIT1, (rreg(b, VR_FBIINIT1) & ~mask) | oe | VD_VIDEO_24BPP_EN);
            setbits(b, VR_FBIINIT5, VD_VIDEO_CLK_SLAVE_OE_EN | VD_VID_CLK_2X_OUT_OE_EN | VD_VID_CLK_DAC_DATA16_SEL | misc);
        } else {
            wreg(b, VR_FBIINIT1, (rreg(b, VR_FBIINIT1) & ~mask) | oe | (1u << VD_VIDEO_VCLK_SEL_SHIFT) | VD_VIDEO_24BPP_EN);
        }
        idle_fbi_nonop(b);
        setbits(b, VR_FBIINIT1, VD_VIDEO_FILTER_EN);
        wreg(b, VR_VIDEOFILTER, 0x080408u);
    }
    uint32_t ft, tf;                                  /* clock delays */
    if (cvg) {
        ft = b->board_id == 0x3 ? (b->grx_mhz <= 80 ? 0x5u : 0x4u) : 0x4u;
        tf = b->board_id == 0x3 ? (b->grx_mhz <= 80 ? 0x7u : 0x6u) : 0x6u;
    } else {
        bool r21 = b->revision == 2, t1 = b->tmu_revision == 1;
        ft = r21 ? (t1 ? 0x4u : 0x5u) : 0xau;          /* SST_FT_CLK_DEL_ADJ_DEFAULT_R2x/R1x */
        tf = t1 ? (r21 ? 0x5u : 0x6u) : 0xfu;
        if (r21 && t1) {
            uint32_t f = b->grx_mhz;
            ft = tf = f >= 55 ? 4u : f >= 50 ? 5u : f >= 48 ? 6u : f >= 45 ? 7u : f >= 43 ? 8u : 9u;
        }
    }
    wreg(b, VR_FBIINIT3, (rreg(b, VR_FBIINIT3) & ~VD_FT_CLK_DEL) | (ft << VD_FT_CLK_DEL_SHIFT));
    idle_fbi_nonop(b);
    for (int t = 0; t < 3; t++) b->tmu_init1[t] = (b->tmu_init1[t] & ~VD_TEX_TF_CLK_DEL) | (tf << VD_TEX_TF_CLK_DEL_SHIFT);
    if (cvg) reset_tmus(b);
    else for (uint32_t t = 0; t < 3; t++) { wr(b, TREX(t, VR_TREXINIT1), b->tmu_init1[t]); status_reads(b, 100, 1000); }
    if (!b->grx_done) { b->grx_done = true; set_grx_clock(b, b->grx_mhz); }          /* sst1InitGrxClk */
    set_vid_mode(b, video16);
    set_video_clock(b, video16 ? m->clk16_khz : m->clk24_khz);
    status_reads(b, STABILIZE_READS, STABILIZE_US);
    clrbits(b, VR_FBIINIT1, VD_VIDEO_RESET);
    idle_fbi_nonop(b);
    setbits(b, VR_FBIINIT2, VD_EN_DRAM_REFRESH);
    idle_fbi_nonop(b);
    if (cvg) {                                       /* clear all memory, SGRAM fill */
        wreg(b, VR_BLTCOLOR, 0);
        wreg(b, VR_BLTDSTXY, 0);
        wreg(b, VR_BLTSIZE, ((pages - 1u) << 16) | 511u);
        wreg(b, VR_BLTCOMMAND, SSTG_FRECTFILL | SSTG_GO);
        voodoo_idle(b);
        wreg(b, VR_NOPCMD, 0x3);
    } else {
        wreg(b, VR_C1, 0); wreg(b, VR_C0, 0); wreg(b, VR_ZACOLOR, 0);
        wreg(b, VR_CLIPLEFTRIGHT, m->width); wreg(b, VR_CLIPBOTTOMTOP, m->height);
        wreg(b, VR_FBZMODE, VD_RGBWRMASK | VD_ZAWRMASK); wreg(b, VR_FASTFILLCMD, 0);
        wreg(b, VR_FBZMODE, VD_RGBWRMASK | (1u << VD_DRAWBUFFER_SHIFT)); wreg(b, VR_FASTFILLCMD, 0);
        wreg(b, VR_NOPCMD, 0x1);
        idle_fbi_nonop(b);
    }
    voodoo_gamma(b, 0, 0, 0);
    voodoo_idle(b);
    if (VD_SWAPPENDING(status(b)) > 0) clear_swap_pending(b);
    b->init_enable = cfg_rd(b, VD_PCI_INIT_ENABLE);
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    b->video_on = true;
    return 0;
}

/* sst1InitVgaPassCtrl (cvg util.c:338-364, initvg util.c:219-239). */
int voodoo_relay(struct voodoo_board *b, bool vga)
{
    if (!b || !b->mapped) return -ENODEV_;
    if (b->fault && !vga) return b->fault;
    uint32_t i0 = rreg(b, VR_FBIINIT0) & ~VD_EN_VGA_PASSTHRU, i1 = rreg(b, VR_FBIINIT1);
    if (vga) {
        b->io.write(b->io.ctx, REG(VR_FBIINIT0), i0 | b->pass_enable);
        b->io.write(b->io.ctx, REG(VR_FBIINIT1), i1 | VD_VIDEO_BLANK_EN);
    } else {
        if (!b->video_on) return -EINVAL_;
        wreg(b, VR_FBIINIT0, i0 | b->pass_disable);
        wreg(b, VR_FBIINIT1, i1 & ~VD_VIDEO_BLANK_EN);
    }
    b->vga = vga;
    return 0;
}

/* sst1InitCmdFifo (cvg util.c:610-705) and sst1InitCmdFifoDirect (:719-806),
 * directExec FXFALSE (offscreen), disableHoles FXFALSE. */
int voodoo_cmdfifo_enable(struct voodoo_board *b)
{
    if (!b || !b->video_on || b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    if (b->fault) return b->fault;
    if (b->cmdfifo || (rreg(b, VR_FBIINIT7) & VD_EN_CMDFIFO)) wait_status(b, VD_BUSY, 3, false, false);
    else voodoo_idle(b);
    voodoo_idle(b);
    uint32_t start = ((rreg(b, VR_FBIINIT4) & VD_MEM_FIFO_ROW_BASE) >> VD_MEM_FIFO_ROW_BASE_SHIFT) << 12;
    uint32_t size = (b->mem_pages - (start >> 12)) << 12;
    if (size > (256u << 10)) size = 256u << 10;
    uint32_t page_start = start >> 12, page_end = (start + size - 1u) >> 12;
    voodoo_idle(b);
    wreg(b, VR_FBIINIT0, rreg(b, VR_FBIINIT0) & ~(VD_MEM_FIFO_EN | VD_EN_LFB_MEMFIFO | VD_EN_TEX_MEMFIFO));
    (void)status(b);
    uint32_t i7 = rreg(b, VR_FBIINIT7) & ~(VD_EN_CMDFIFO | VD_EN_CMDFIFO_OFFSCREEN | VD_CMDFIFO_DISABLE_HOLES |
        VD_CMDFIFO_SYNC_WRITES | VD_CMDFIFO_SYNC_READS | VD_CMDFIFO_RDFETCH_THRESH | VD_CMDFIFO_PCI_TIMEOUT);
    i7 |= VD_CMDFIFO_SYNC_WRITES | VD_CMDFIFO_SYNC_READS | (0x10u << VD_CMDFIFO_RDFETCH_THRESH_SHIFT) |
        (127u << VD_CMDFIFO_PCI_TIMEOUT_SHIFT);
    wreg(b, VR_FBIINIT7, i7);
    (void)status(b);
    uint32_t enable = cfg_rd(b, VD_PCI_INIT_ENABLE);
    cfg(b, VD_PCI_INIT_ENABLE, (enable & ~(VD_INITWR_EN | VD_PCI_FIFOWR_EN) & VD_INIT_ENABLE_OWNED) | VD_INITWR_EN);
    wreg(b, VR_CMDFIFOBASE, (page_end << VD_CMDFIFO_END_SHIFT) | page_start); (void)status(b);
    wreg(b, VR_CMDFIFORDPTR, start); (void)status(b);
    wreg(b, VR_CMDFIFOAMIN, start - 4u); (void)status(b);
    wreg(b, VR_CMDFIFOAMAX, start - 4u); (void)status(b);
    wreg(b, VR_CMDFIFODEPTH, 0); (void)status(b);
    wreg(b, VR_CMDFIFOHOLES, 0); (void)status(b);
    voodoo_idle(b);
    wreg(b, VR_FBIINIT7, i7 | VD_EN_CMDFIFO | VD_EN_CMDFIFO_OFFSCREEN);
    (void)status(b);
    cfg(b, VD_PCI_INIT_ENABLE, ((enable & VD_INIT_ENABLE_OWNED) | VD_INITWR_EN | VD_PCI_FIFOWR_EN));
    if (b->fault) return b->fault;
    b->cmdfifo = true; b->fifo_start = start; b->fifo_size = size;
    return 0;
}
int voodoo_cmdfifo_disable(struct voodoo_board *b)                /* sst1InitCmdFifo(enable FXFALSE) */
{
    if (!b || b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    if (!b->cmdfifo && !(rreg(b, VR_FBIINIT7) & VD_EN_CMDFIFO)) return 0;
    wait_status(b, VD_BUSY, 3, false, false);
    b->cmdfifo = false;
    b->lfb_locked = false;
    wreg(b, VR_FBIINIT7, rreg(b, VR_FBIINIT7) & ~VD_EN_CMDFIFO);
    wreg(b, VR_FBIINIT0, rreg(b, VR_FBIINIT0) | VD_GRX_RESET | VD_EN_LFB_MEMFIFO | VD_EN_TEX_MEMFIFO);
    (void)status(b); (void)status(b); (void)status(b);
    wreg(b, VR_FBIINIT0, rreg(b, VR_FBIINIT0) & ~VD_GRX_RESET);
    return b->fault;
}
/* sst1InitLfbLock + sst1InitLfbLockDirect (cvg util.c:820-861): idle, then
 * clear SST_EN_CMDFIFO_OFFSCREEN so LFB/texture stores bypass the FIFO. */
int voodoo_lfb_lock(struct voodoo_board *b)
{
    if (!b || b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    if (b->fault) return b->fault;
    if ((!(rreg(b, VR_FBIINIT7) & VD_EN_CMDFIFO) && !b->cmdfifo) || b->lfb_locked) return 0;
    voodoo_idle(b);
    b->lfb_locked = true;
    wreg(b, VR_FBIINIT7, rreg(b, VR_FBIINIT7) & ~VD_EN_CMDFIFO_OFFSCREEN);
    (void)status(b); (void)status(b); (void)status(b);
    return b->fault;
}
/* sst1InitLfbUnlock + sst1InitLfbUnlockDirect (util.c:880-935): with the
 * lock set sst1InitIdle uses sst1InitPciFifoIdleLoop (free level 0x3f six
 * times); restore OFFSCREEN; idle again. */
int voodoo_lfb_unlock(struct voodoo_board *b)
{
    if (!b || b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    if (!b->cmdfifo || !b->lfb_locked) return b->fault;
    wait_status(b, 0, 6, false, true);
    wreg(b, VR_FBIINIT7, rreg(b, VR_FBIINIT7) | VD_EN_CMDFIFO_OFFSCREEN);
    b->lfb_locked = false;
    (void)status(b); (void)status(b); (void)status(b);
    voodoo_idle(b);
    return b->fault;
}
/* sst1InitVideoShutdown (cvg video.c:773-801), switchPassThruToVGA. */
int voodoo_video_close(struct voodoo_board *b)
{
    if (!b || !b->mapped) return -ENODEV_;
    wreg(b, VR_FBIINIT1, (rreg(b, VR_FBIINIT1) & ~(VD_VIDEO_DATA_OE_EN | VD_VIDEO_DCLK_OE_EN | VD_VIDEO_HVSYNC_OE_EN)) |
         VD_VIDEO_BLANK_EN);
    (void)status(b);
    if (b->chip == VOODOO_CVG) {
        wreg(b, VR_FBIINIT5, rreg(b, VR_FBIINIT5) & ~(VD_VIDEO_CLK_SLAVE_OE_EN | VD_VID_CLK_2X_OUT_OE_EN));
        (void)status(b);
    }
    voodoo_relay(b, true);
    b->video_on = false;
    b->mode = 0;
    return b->fault;
}
/* sst1InitShutdown (cvg sst1init.c:857-986) for one board, then sstfb
 * sst_shutdown's final writes (sstfb.c:1265-1269): VCLK disable and
 * initEnable 0. The graphics clock goes to 30 MHz as Glide does. */
int voodoo_board_shutdown(struct voodoo_board *b)
{
    if (!b || !b->mapped) return -ENODEV_;
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    voodoo_idle(b);
    if (b->chip == VOODOO_CVG && (b->cmdfifo || (rreg(b, VR_FBIINIT7) & VD_EN_CMDFIFO))) voodoo_cmdfifo_disable(b);
    voodoo_idle(b);
    setbits(b, VR_FBIINIT1, VD_VIDEO_RESET | VD_VIDEO_BLANK_EN);
    clrbits(b, VR_FBIINIT2, VD_EN_DRAM_REFRESH);
    setbits(b, VR_FBIINIT0, VD_GRX_RESET | VD_PCI_FIFO_RESET);
    idle_fbi_nonop(b);
    clrbits(b, VR_FBIINIT0, VD_PCI_FIFO_RESET);
    idle_fbi_nonop(b);
    clrbits(b, VR_FBIINIT0, VD_GRX_RESET);
    idle_fbi_nonop(b);
    voodoo_relay(b, true);
    idle_fbi_nonop(b);
    set_grx_clock(b, 30);
    b->grx_done = false;
    cfg(b, VD_PCI_VCLK_DISABLE, 0);
    cfg(b, VD_PCI_INIT_ENABLE, 0);
    b->video_on = false;
    b->mode = 0;
    b->mapped = false;
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    return 0;
}
/* Relay-safe exit: sstfb_setvgapass(1) (sstfb.c:694-717) on an engine that
 * may be hung: initEnable |= INITWR, fbiInit0 pass-through (Glide polarity),
 * fbiInit1 blank, without reading status. Never fails. */
void voodoo_exit(struct voodoo_board *b, const char *reason)
{
    if (!b) return;
    if (!b->fault) { b->fault = -EIO_; b->reason = reason ? reason : "exit"; }
    uint32_t enable = b->io.cfg_read(b->io.ctx, VD_PCI_INIT_ENABLE);
    b->io.cfg_write(b->io.ctx, VD_PCI_INIT_ENABLE, (enable & VD_INIT_ENABLE_OWNED) | VD_INITWR_EN);
    uint32_t i0 = b->io.read(b->io.ctx, REG(VR_FBIINIT0));
    b->io.write(b->io.ctx, REG(VR_FBIINIT0), (i0 & ~VD_EN_VGA_PASSTHRU) | b->pass_enable);
    uint32_t i1 = b->io.read(b->io.ctx, REG(VR_FBIINIT1));
    b->io.write(b->io.ctx, REG(VR_FBIINIT1), i1 | VD_VIDEO_BLANK_EN);
    b->io.cfg_write(b->io.ctx, VD_PCI_INIT_ENABLE, enable & VD_INIT_ENABLE_OWNED);
    b->init_enable = enable & VD_INIT_ENABLE_OWNED;
    b->vga = true;
    b->cmdfifo = false;
    b->lfb_locked = false;
    b->video_on = false;
}
