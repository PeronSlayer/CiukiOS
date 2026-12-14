/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: hardware sequences of the Voodoo Graphics / Voodoo2 kernel
 * owner (see voodoo_hw.h). Each function cites the upstream routine whose
 * register access order it follows; line numbers are those of the vendored
 * bytes (third_party/glide3x/glide3x/{cvg,sst1}, hashes in SHA256SUMS) and
 * of Linux v6.1 drivers/video/fbdev/sstfb.c (SHA-256 428410a7...eaaf).
 * Glide is the reference for what the 3D library expects (cvg = Voodoo2,
 * sst1/init/initvg = Voodoo Graphics), including the DAC access, detection
 * and clock programming (round 2): Glide's sst1InitComputeClkParams is
 * floating point (dac.c:537-766), so its results are precomputed on the
 * build host into voodoo_clocks.inc and the kernel writes them, loop-filter
 * fields included, through Glide's own register sequences. sstfb.c supplies
 * only the final VCLK/initEnable writes of its shutdown. */
#include "voodoo_hw.h"
#include "voodoo_regs.h"
/* One original-source parser/transaction instance in the kernel namespace.
 * The host suite checks this against the separate Glide client archives. */
#define CIUKI_INI_KERNEL
#define cg_ini_parse voodoo_ini_parse
#define cg_ini_destroy voodoo_ini_destroy
#define cg_ini_get voodoo_ini_get
#define cg_ini_source voodoo_ini_source
#define cg_ini_has_dac voodoo_ini_has_dac
#define cg_ini_detect voodoo_ini_detect
#define cg_ini_run voodoo_ini_run
#define cg_ini_manufacturer voodoo_ini_manufacturer
#define cg_ini_device voodoo_ini_device
#define cg_ini_hardware_detect voodoo_ini_hardware_detect
#define cg_ini_hardware_run voodoo_ini_hardware_run
#include "../../../../../third_party/glide3x/ciuki/ini.c"
#undef cg_ini_parse
#undef cg_ini_destroy
#undef cg_ini_get
#undef cg_ini_source
#undef cg_ini_has_dac
#undef cg_ini_detect
#undef cg_ini_run
#undef cg_ini_manufacturer
#undef cg_ini_device
#undef cg_ini_hardware_detect
#undef cg_ini_hardware_run
#undef CIUKI_INI_KERNEL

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

/* fx-voodoo12 round 3: sst1InitFindVideoTimingStruct's selection without
 * SLI (cvg init/video.c:1082-1190; sst1 init/initvg/video.c:916-975): the
 * timing of the resolution at the requested rate when Glide has one, else
 * the resolution's base timing (cvg: 70 Hz for 640x400, 60 Hz otherwise;
 * sst1: 70 Hz for 640x400, 72 Hz for 512x384, 60 Hz otherwise); a
 * resolution Glide has no timing for gives NULL. sst1's 60 Hz 512x384 is
 * Glide's SST_ARCADE timing: the client asks for it explicitly (its
 * environment), otherwise for 72 Hz. */
const struct voodoo_mode *voodoo_find_mode(enum voodoo_chip chip, uint32_t width, uint32_t height, uint32_t refresh)
{
    const struct voodoo_mode *t = chip == VOODOO_CVG ? cvg_modes : sst1_modes;
    size_t n = chip == VOODOO_CVG ? sizeof(cvg_modes) / sizeof(*cvg_modes) : sizeof(sst1_modes) / sizeof(*sst1_modes);
    if (chip == VOODOO_NONE) return 0;
    for (size_t i = 0; i < n; i++)
        if (t[i].width == width && t[i].height == height && t[i].refresh == refresh) return &t[i];
    uint32_t base = width == 640u && height == 400u ? 70u : chip == VOODOO_SST1 && width == 512u && height == 384u ? 72u : 60u;
    for (size_t i = 0; i < n; i++)
        if (t[i].width == width && t[i].height == height && t[i].refresh == base) return &t[i];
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
static int ini_register_read(void *ctx, unsigned offset, uint32_t *value)
{
    struct voodoo_board *b = ctx;
    if (b->fault) return b->fault;
    if (offset != 0 && offset != REG(VR_FBIINIT0) && offset != REG(VR_FBIINIT1) && offset != REG(VR_FBIINIT2))
        return -EINVAL_;
    *value = rd(b, offset);
    return b->fault;
}
static int ini_register_write(void *ctx, unsigned offset, uint32_t value)
{
    struct voodoo_board *b = ctx;
    if (b->fault) return b->fault;
    if (offset != REG(VR_FBIINIT0) && offset != REG(VR_FBIINIT1) && offset != REG(VR_FBIINIT2) &&
        offset != REG(VR_DACDATA)) return -EINVAL_;
    wr(b, offset, value);
    return b->fault;
}
static int ini_config_read(void *ctx, unsigned offset, uint32_t *value)
{
    struct voodoo_board *b = ctx;
    if (b->fault) return b->fault;
    if (offset != VD_PCI_INIT_ENABLE) return -EINVAL_;
    *value = cfg_rd(b, offset);
    return b->fault;
}
static int ini_config_write(void *ctx, unsigned offset, uint32_t value)
{
    struct voodoo_board *b = ctx;
    if (b->fault) return b->fault;
    if (offset != VD_PCI_INIT_ENABLE || (value & ~VD_INIT_ENABLE_OWNED)) return -EINVAL_;
    cfg(b, offset, value);
    return b->fault;
}
static int ini_idle(void *ctx) { return idle_fbi_nonop(ctx); }
static struct cg_ini_hardware ini_hardware(struct voodoo_board *b)
{
    return (struct cg_ini_hardware){b, ini_register_read, ini_register_write, ini_config_read, ini_config_write, ini_idle};
}
static int ini_program(struct voodoo_board *b, enum cg_ini_program kind, unsigned w, unsigned h, unsigned hz, unsigned v16)
{
    struct cg_ini_hardware hardware = ini_hardware(b);
    int e = voodoo_ini_hardware_run(b->ini, &hardware, kind, w, h, hz, v16);
    return e ? fail(b, e, "ini_dac_program") : 0;
}
static int idle_fbi(struct voodoo_board *b) { return wait_status(b, VD_FBI_BUSY, 3, true, false); }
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

/* ---- DAC: Glide's own access and programming (round 2 point 2) ----
 * sst1InitDacRd/Wr (cvg dac.c:58-113, initvg dac.c:49-104): one dacData
 * store, then sst1InitIdleFBINoNOP; reads return fbiInit2[7:0] while
 * initEnable FBIINIT23_REMAP is set. The index macros DAC_INDEXWRADDR /
 * DAC_INDEXWR / DAC_INDEXRD (cvg sst1init.h:542-547) are WMA and RMR. */
static uint32_t dac_read(struct voodoo_board *b, uint32_t addr)
{
    wreg(b, VR_DACDATA, (addr & 7u) << 8 | VD_DACDATA_RD);
    idle_fbi_nonop(b);
    return rreg(b, VR_FBIINIT2) & 0xffu;
}
static void dac_write(struct voodoo_board *b, uint32_t addr, uint32_t v)
{
    wreg(b, VR_DACDATA, (v & 0xffu) | (addr & 7u) << 8);
    idle_fbi_nonop(b);
}
static void dac_index(struct voodoo_board *b, uint32_t index) { dac_write(b, VD_DACREG_WMA, index); }
static void dac_index_write(struct voodoo_board *b, uint32_t v) { dac_write(b, VD_DACREG_RMR, v); }
static uint32_t dac_index_read(struct voodoo_board *b) { return dac_read(b, VD_DACREG_RMR); }
/* The CR0 "backdoor" both detection and sst1InitDacIndexedEnable run:
 * WMA 0 then RMR read five times (the fifth returns CR0), WMA 0 again,
 * RMR read four times, then the RMR write lands in CR0. */
static uint32_t dac_cr0_backdoor(struct voodoo_board *b)
{
    dac_write(b, VD_DACREG_WMA, 0);
    for (int i = 0; i < 4; i++) (void)dac_read(b, VD_DACREG_RMR);
    uint32_t cr0 = dac_read(b, VD_DACREG_RMR);
    dac_write(b, VD_DACREG_WMA, 0);
    for (int i = 0; i < 4; i++) (void)dac_read(b, VD_DACREG_RMR);
    return cr0;
}
/* sst1InitDacDetectATT / ...TI (cvg dac.c:268-416, initvg :248-396): up to
 * 100 attempts (upstream's own bound) of: backdoor, CR0 = indexed | 8-bit,
 * MIR and DIR through the index; on a match indexed mode is switched off. */
static bool detect_indexed(struct voodoo_board *b, uint32_t mir_want, uint32_t dir_want)
{
    for (int n = 0; n < 100 && !b->fault; n++) {
        idle_fbi_nonop(b);
        (void)dac_cr0_backdoor(b);
        dac_write(b, VD_DACREG_RMR, VD_CR0_EN_INDEXED | VD_CR0_8BIT);
        dac_index(b, VD_DACREG_INDEX_MIR);
        if (dac_index_read(b) != mir_want) continue;
        dac_index(b, VD_DACREG_INDEX_DIR);
        if (dac_index_read(b) != dir_want) continue;
        idle_fbi_nonop(b);
        dac_index(b, VD_DACREG_CR0_I);
        dac_index_write(b, dac_index_read(b) & ~VD_CR0_EN_INDEXED);
        return true;
    }
    return false;
}
/* sst1InitDacDetectICS (cvg dac.c:418-470, initvg :398-449): GCLK1, VCLK1,
 * VCLK7 power-on values (each register returns two bytes; the second read
 * is discarded), up to 100 attempts. */
static bool detect_ics(struct voodoo_board *b)
{
    static const uint8_t addr[3] = {VD_ICS_PLLADDR_GCLK1, VD_ICS_PLLADDR_VCLK1, VD_ICS_PLLADDR_VCLK7};
    static const uint8_t want[3] = {VD_ICS_PLL_CLK1_B_INI, VD_ICS_PLL_CLK0_1_INI, VD_ICS_PLL_CLK0_7_INI};
    for (int n = 0; n < 100 && !b->fault; n++) {
        idle_fbi_nonop(b);
        bool ok = true;
        for (int i = 0; i < 3; i++) {
            dac_write(b, VD_DACREG_ICS_PLLRMA, addr[i]);
            uint32_t v = dac_read(b, VD_DACREG_ICS_PLLDATA);
            (void)dac_read(b, VD_DACREG_ICS_PLLDATA);
            ok = ok && v == want[i];
        }
        if (ok) return true;
    }
    return false;
}
/* The bracket Glide's ICS and detection routines open around DAC accesses
 * (cvg dac.c:200-212/226-238, :798-854, :983-1053, :1156-1202): FBI idle,
 * save fbiInit1/2, video reset, DRAM refresh off, initEnable with
 * FBIINIT23_REMAP; and back. Voodoo2 reads initEnable and ORs the remap bit
 * in; Voodoo Graphics writes the fixed INITWR | REMAP and restores
 * INITWR | PCI_FIFOWR (initvg dac.c:678-703, :849-874). */
struct bracket { uint32_t init1, init2, enable; };
static void dac_open(struct voodoo_board *b, struct bracket *k)
{
    idle_fbi_nonop(b);
    k->init1 = rreg(b, VR_FBIINIT1);
    k->init2 = rreg(b, VR_FBIINIT2);
    k->enable = b->chip == VOODOO_CVG ? cfg_rd(b, VD_PCI_INIT_ENABLE) & VD_INIT_ENABLE_OWNED
                                      : VD_INITWR_EN | VD_PCI_FIFOWR_EN;
    setbits(b, VR_FBIINIT1, VD_VIDEO_RESET);
    clrbits(b, VR_FBIINIT2, VD_EN_DRAM_REFRESH);
    idle_fbi_nonop(b);
    cfg(b, VD_PCI_INIT_ENABLE, b->chip == VOODOO_CVG ? k->enable | VD_FBIINIT23_REMAP : VD_INITWR_EN | VD_FBIINIT23_REMAP);
    idle_fbi_nonop(b);
}
static void dac_close(struct voodoo_board *b, const struct bracket *k)
{
    cfg(b, VD_PCI_INIT_ENABLE, k->enable);
    idle_fbi_nonop(b);
    wreg(b, VR_FBIINIT1, k->init1);
    wreg(b, VR_FBIINIT2, k->init2);
    idle_fbi_nonop(b);
}
/* sst1InitDacDetect (cvg dac.c:173-241, initvg :164-221): ICS, then AT&T,
 * then TI, inside the bracket with the fixed initEnable values upstream
 * writes there (INITWR | REMAP, then INITWR | PCI_FIFOWR). */
static int dac_detect(struct voodoo_board *b)
{
    if (b->ini) {
        struct cg_ini_hardware hardware = ini_hardware(b);
        int e = voodoo_ini_hardware_detect(b->ini, &hardware);
        if (e) return fail(b, e, "ini_dac_detect");
        b->dac = VOODOO_DAC_INI;
        return 0;
    }
    idle_fbi_nonop(b);
    uint32_t init1 = rreg(b, VR_FBIINIT1), init2 = rreg(b, VR_FBIINIT2);
    setbits(b, VR_FBIINIT1, VD_VIDEO_RESET);
    clrbits(b, VR_FBIINIT2, VD_EN_DRAM_REFRESH);
    idle_fbi_nonop(b);
    cfg(b, VD_PCI_INIT_ENABLE, VD_INITWR_EN | VD_FBIINIT23_REMAP);
    idle_fbi_nonop(b);
    if (detect_ics(b)) b->dac = VOODOO_DAC_ICS;
    else if (detect_indexed(b, VD_MIR_ATT, VD_DIR_ATT)) b->dac = VOODOO_DAC_ATT;
    else if (detect_indexed(b, VD_MIR_TI, VD_DIR_TI)) b->dac = VOODOO_DAC_TI;
    cfg(b, VD_PCI_INIT_ENABLE, VD_INITWR_EN | VD_PCI_FIFOWR_EN);
    idle_fbi_nonop(b);
    wreg(b, VR_FBIINIT1, init1);
    wreg(b, VR_FBIINIT2, init2);
    idle_fbi_nonop(b);
    if (b->fault) return b->fault;
    return b->dac == VOODOO_DAC_NONE ? fail(b, -ENODEV_, "dac_unknown") : 0;
}
/* sst1InitDacIndexedEnable (cvg dac.c:1264-1371, initvg :1106-1213):
 * enable = the bracket, then up to 100 attempts of the backdoor with
 * CR0 = (CR0 & 0xf0) | indexed | 8-bit and a MIR/DIR sanity check;
 * disable = CR0 indexed bit off, initEnable back, fbiInit1/2 back. */
static int dac_indexed(struct voodoo_board *b, struct bracket *k, bool enable)
{
    idle_fbi_nonop(b);
    if (!enable) {
        dac_index(b, VD_DACREG_CR0_I);
        dac_index_write(b, dac_index_read(b) & ~VD_CR0_EN_INDEXED);
        cfg(b, VD_PCI_INIT_ENABLE, k->enable);
        idle_fbi_nonop(b);
        wreg(b, VR_FBIINIT1, k->init1);
        wreg(b, VR_FBIINIT2, k->init2);
        idle_fbi_nonop(b);
        return b->fault;
    }
    k->init1 = rreg(b, VR_FBIINIT1);
    k->init2 = rreg(b, VR_FBIINIT2);
    k->enable = b->chip == VOODOO_CVG ? cfg_rd(b, VD_PCI_INIT_ENABLE) & VD_INIT_ENABLE_OWNED
                                      : VD_INITWR_EN | VD_PCI_FIFOWR_EN;
    setbits(b, VR_FBIINIT1, VD_VIDEO_RESET);
    clrbits(b, VR_FBIINIT2, VD_EN_DRAM_REFRESH);
    idle_fbi_nonop(b);
    cfg(b, VD_PCI_INIT_ENABLE, b->chip == VOODOO_CVG ? k->enable | VD_FBIINIT23_REMAP : VD_INITWR_EN | VD_FBIINIT23_REMAP);
    idle_fbi_nonop(b);
    for (int n = 0; n < 100 && !b->fault; n++) {
        idle_fbi_nonop(b);
        uint32_t cr0 = dac_cr0_backdoor(b);
        dac_write(b, VD_DACREG_RMR, (cr0 & 0xf0u) | VD_CR0_EN_INDEXED | VD_CR0_8BIT);
        dac_index(b, VD_DACREG_INDEX_MIR);
        uint32_t mir = dac_index_read(b);
        if (mir != VD_MIR_ATT && mir != VD_MIR_TI) continue;
        dac_index(b, VD_DACREG_INDEX_DIR);
        uint32_t dir = dac_index_read(b);
        if ((mir == VD_MIR_ATT && dir == VD_DIR_ATT) || (mir == VD_MIR_TI && dir == VD_DIR_TI)) {
            idle_fbi_nonop(b);
            return b->fault;
        }
    }
    return fail(b, -EIO_, "dac_indexed");
}

/* PLL parameters (round 2 point 2): sst1InitComputeClkParams (cvg
 * dac.c:537-582) picks the TI search for a TI DAC and the AT&T search for
 * AT&T and ICS boards; Voodoo Graphics has only the AT&T search. The
 * floating-point searches run on the build host (voodoo_clocks.inc, checked
 * by tests/host/test_voodoo.py); the Canopus branch is unreachable
 * (fbiInit5[8:5] is 4 bits, CANOPUS_ID is 0x10, canopus.h:30). */
#include "voodoo_clocks.inc"
const struct voodoo_clk *voodoo_clock_params(enum voodoo_chip chip, enum voodoo_dac dac, uint32_t khz)
{
    bool ti = chip == VOODOO_CVG && dac == VOODOO_DAC_TI;
    const struct voodoo_clk *t = ti ? voodoo_clk_ti : voodoo_clk_att;
    size_t n = ti ? sizeof(voodoo_clk_ti) / sizeof(*t) : sizeof(voodoo_clk_att) / sizeof(*t);
    for (size_t i = 0; i < n; i++)
        if (t[i].khz == khz) return &t[i];
    return 0;
}
static void clk_record(struct voodoo_pll *p, const struct voodoo_clk *c)
{
    *p = (struct voodoo_pll){.m = c->m, .n = c->n, .p = c->p, .l = c->l, .ib = c->ib, .khz = c->khz};
}
/* sst1InitSetVidClkATT / sst1InitSetGrxClkATT's register part (cvg
 * dac.c:767-796, :925-981; initvg :611-640, :767-823): M, P|N, L|IB into
 * the A (video) or B (graphics) D registers, then CC selects them. */
static int set_pll_indexed(struct voodoo_board *b, const struct voodoo_clk *c, bool video)
{
    struct bracket k;
    if (dac_indexed(b, &k, true)) return b->fault;
    dac_index(b, video ? VD_DACREG_INDEX_AD0 : VD_DACREG_BD0_I);
    dac_index_write(b, c->m);
    dac_index(b, video ? VD_DACREG_INDEX_AD1 : VD_DACREG_BD1_I);
    dac_index_write(b, (uint32_t)c->p << VD_DACREG_CLKREG_PSHIFT | c->n);
    dac_index(b, video ? VD_DACREG_INDEX_AD2 : VD_DACREG_INDEX_BD2);
    dac_index_write(b, (uint32_t)c->l << VD_DACREG_CLKREG_LSHIFT | c->ib);
    dac_index(b, VD_DACREG_CC_I);
    dac_index_write(b, dac_index_read(b) | (video ? 3u << VD_DACREG_CC_ACLK_SEL_SHIFT | VD_DACREG_CC_ACLK_SELECT_AD
                                                  : 3u << VD_DACREG_CC_BCLK_SEL_SHIFT | VD_DACREG_CC_BCLK_SELECT_BD));
    if (video) dac_index(b, VD_DACREG_CC_I);            /* upstream's trailing index write (dac.c:789) */
    else idle_fbi_nonop(b);
    return dac_indexed(b, &k, false);
}
/* sst1InitSetVidClkICS / sst1InitSetGrxClkICS's register part (cvg
 * dac.c:798-854, :983-1053): VCLK0 or GCLK0 M then P<<5|N, PLL control
 * selects it (video: CLK0SEL with the frequency bits cleared; graphics:
 * CLK1SEL cleared), inside the bracket. */
static int set_pll_ics(struct voodoo_board *b, const struct voodoo_clk *c, bool video)
{
    struct bracket k;
    dac_open(b, &k);
    dac_write(b, VD_DACREG_ICS_PLLRMA, VD_ICS_PLL_CTRL);
    uint32_t ctrl = dac_read(b, VD_DACREG_ICS_PLLDATA);
    dac_write(b, VD_DACREG_ICS_PLLWMA, video ? VD_ICS_PLLADDR_VCLK0 : VD_ICS_PLLADDR_GCLK0);
    dac_write(b, VD_DACREG_ICS_PLLDATA, c->m);
    dac_write(b, VD_DACREG_ICS_PLLDATA, (uint32_t)c->p << 5 | c->n);
    dac_write(b, VD_DACREG_ICS_PLLWMA, VD_ICS_PLL_CTRL);
    dac_write(b, VD_DACREG_ICS_PLLDATA, video ? (ctrl & ~VD_ICS_PLLCTRL_CLK0FREQ) | VD_ICS_PLLCTRL_CLK0SEL
                                              : ctrl & ~VD_ICS_PLLCTRL_CLK1SEL);
    idle_fbi_nonop(b);
    dac_close(b, &k);
    return b->fault;
}
/* sst1InitSetVidModeATT / ICS (cvg dac.c:1128-1204, initvg :972-1045). */
static int set_vid_mode(struct voodoo_board *b, bool video16)
{
    if (b->ini) return ini_program(b, CG_INI_VIDEOMODE, video16, 0, 0, 0);
    if (b->dac == VOODOO_DAC_ICS) {
        struct bracket k;
        dac_open(b, &k);
        dac_write(b, VD_DACREG_ICS_CMD, video16 ? VD_ICS_CMD_16BPP : VD_ICS_CMD_24BPP);
        idle_fbi_nonop(b);
        dac_close(b, &k);
        return b->fault;
    }
    struct bracket k;
    if (dac_indexed(b, &k, true)) return b->fault;
    dac_index(b, VD_DACREG_CR0_I);
    dac_index_write(b, (dac_index_read(b) & ~VD_DACREG_CR0_COLOR_MODE) | (video16 ? VD_CR0_16BPP : VD_CR0_24BPP) |
                    VD_CR0_8BIT);
    return dac_indexed(b, &k, false);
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
/* sst1InitSetGrxClk (cvg video.c:902-976, initvg video.c:1077-1110) around
 * sst1InitSetGrxClkATT / ICS (cvg dac.c:925-1053, initvg :767-895): reset
 * FBI graphics and PCI FIFO, program the B/GCLK0 PLL with Glide's M, N, P
 * (and L, IB on AT&T/TI), 200000 status reads, unreset. Voodoo2 then always
 * runs sst1InitResetTmus; Voodoo Graphics writes the "first texture
 * download" fix and resets the TMUs only if TREX is busy. */
static int set_grx_clock(struct voodoo_board *b, uint32_t mhz)
{
    if (b->ini) {
        int e = ini_program(b, CG_INI_MEMCLOCK, mhz, 0, 0, 0);
        if (e) return e;
        b->grx_pll = (struct voodoo_pll){.khz = mhz * 1000u};
        if (b->chip == VOODOO_CVG) return reset_tmus(b);
        wr(b, 0xf00000u, 0xdeadbeefu);
        return (status(b) & VD_TMU_BUSY) ? reset_tmus(b) : b->fault;
    }
    const struct voodoo_clk *c = voodoo_clock_params(b->chip, b->dac, mhz * 1000u);
    if (!c) return fail(b, -EINVAL_, "grx_pll");
    setbits(b, VR_FBIINIT0, VD_GRX_RESET | VD_PCI_FIFO_RESET);
    idle_fbi_nonop(b);
    if (b->dac == VOODOO_DAC_ICS) set_pll_ics(b, c, false);
    else set_pll_indexed(b, c, false);
    status_reads(b, STABILIZE_READS, STABILIZE_US);
    clrbits(b, VR_FBIINIT0, VD_PCI_FIFO_RESET);
    idle_fbi_nonop(b);
    clrbits(b, VR_FBIINIT0, VD_GRX_RESET);
    idle_fbi_nonop(b);
    clk_record(&b->grx_pll, c);
    if (b->fault) return b->fault;
    if (b->chip == VOODOO_CVG) return reset_tmus(b);
    wr(b, 0xf00000u, 0xdeadbeefu);
    return (status(b) & VD_TMU_BUSY) ? reset_tmus(b) : b->fault;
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
/* sst1InitMeasureSiProcess (cvg util.c:970-1046; Voodoo2 only): the PCI
 * counter is loaded with 0xfff and the NAND or NOR ring oscillator counts
 * while it runs down; a count below 3000 means a 66 MHz PCI bus and is
 * doubled. Writes only PCI configuration 54h, in upstream's order. The wait
 * for the counter is bounded (upstream loops until it reaches 0). */
static uint32_t measure_si_process(struct voodoo_board *b, bool nor)
{
    uint32_t load = VD_SIPROCESS_PCI_LOAD << VD_SIPROCESS_PCI_CNTR_SHIFT, sel = nor ? VD_SIPROCESS_OSC_NOR_SEL : 0u;
    cfg(b, VD_PCI_SIPROCESS, load | sel);                    /* SST_SIPROCESS_OSC_CNTR_RESET_N is 0 */
    (void)cfg_rd(b, VD_PCI_SIPROCESS);
    cfg(b, VD_PCI_SIPROCESS, load | VD_SIPROCESS_OSC_CNTR_RUN | sel);
    uint64_t start = now(b);
    for (uint32_t reads = 0; cfg_rd(b, VD_PCI_SIPROCESS) & VD_SIPROCESS_PCI_CNTR; reads++)
        if (reads >= VOODOO_READ_CAP || now(b) - start > VOODOO_WAIT_US) { fail(b, -ETIMEDOUT_, "siprocess_timeout"); return 0; }
    uint32_t osc = cfg_rd(b, VD_PCI_SIPROCESS) & VD_SIPROCESS_OSC_CNTR;
    return osc < 3000u ? osc << 1 : osc;
}
/* sst1InitFillDeviceInfo (cvg info.c:566-636): up to five attempts of
 * sst1InitGetFbiInfo (:515-548) then sst1InitGetTmuInfo (:348-410), then
 * (Voodoo2) the silicon-process measurement of the NAND and NOR trees
 * (:633-635) that sst1InitSetClkDelays uses. */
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
        if (b->chip == VOODOO_CVG) {
            b->nand_tree = measure_si_process(b, false);
            b->nor_tree = measure_si_process(b, true);
        }
        return b->fault;
    }
    return b->fault ? b->fault : -EIO_;
}

/* ---- board bring-up ---- */
/* sst1InitRegisters: cvg sst1init.c:421-747, sst1 initvg sst1init.c:280-.. */
int voodoo_board_init(struct voodoo_board *b, const struct voodoo_io *io, uint16_t device, uint8_t revision)
{
    return voodoo_board_init_ini(b, io, device, revision, NULL);
}
int voodoo_board_init_ini(struct voodoo_board *b, const struct voodoo_io *io, uint16_t device, uint8_t revision,
                          struct cg_ini *ini)
{
    if (!b || !io || !io->cfg_read || !io->cfg_write || !io->read || !io->write || !io->write16 || !io->now || !io->delay)
        return -EINVAL_;
    enum voodoo_chip chip = voodoo_chip_of(0x121au, device);
    if (chip == VOODOO_NONE) return -ENODEV_;
    for (size_t i = 0; i < sizeof(*b); i++) ((unsigned char *)b)[i] = 0;
    b->io = *io; b->ini = ini; b->device = device; b->revision = revision; b->chip = chip; b->vga = true; b->monitor = -1;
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
static int load_gamma(struct voodoo_board *b, const uint8_t *red, const uint8_t *green, const uint8_t *blue);
int voodoo_gamma(struct voodoo_board *b, const uint8_t *red, const uint8_t *green, const uint8_t *blue)
{
    if (!b || !b->mapped || b->fault) return b ? (b->fault ? b->fault : -ENODEV_) : -EINVAL_;
    /* fbiInitGammaDone and the stored table: sst1InitMonitorDetect reloads
     * the last table loaded (video.c:649-659). */
    b->gamma_set = red && green && blue;
    if (b->gamma_set)
        for (int i = 0; i < 32; i++) { b->gamma[0][i] = red[i]; b->gamma[1][i] = green[i]; b->gamma[2][i] = blue[i]; }
    return load_gamma(b, red, green, blue);
}
static int load_gamma(struct voodoo_board *b, const uint8_t *red, const uint8_t *green, const uint8_t *blue)
{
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
/* ---- round 2 point 3: Voodoo2 clock delays and monitor detection ---- */
/* sst1InitIdleFBIWithTimeout / sst1InitIdleWithTimeoutLoop (cvg util.c:97-148):
 * a NOP, then up to `timeout` status reads for three not-busy reads in a
 * row. A timeout is an answer here (the delay test may hang the TMU), not a
 * fault; sst1InitResetTmus recovers. */
static bool idle_timeout(struct voodoo_board *b, uint32_t timeout)
{
    wreg(b, VR_NOPCMD, 0);
    uint32_t count = 0, loop = 0;
    while (++loop < timeout && !b->fault) {
        if (!(status(b) & VD_BUSY)) { if (++count >= 3) break; } else count = 0;
    }
    return loop < timeout && !b->fault;
}
/* sst1InitDrawRectUsingTris (cvg util.c:1156-1183): two triangles, red
 * iterator 0xff, no texture coordinates. */
static void draw_rect_using_tris(struct voodoo_board *b, uint32_t x, uint32_t y, uint32_t size)
{
    wreg(b, VR_VAX, x << VD_XY_FRACBITS); wreg(b, VR_VAY, y << VD_XY_FRACBITS);
    wreg(b, VR_VBX, (x + size) << VD_XY_FRACBITS); wreg(b, VR_VBY, y << VD_XY_FRACBITS);
    wreg(b, VR_VCX, (x + size) << VD_XY_FRACBITS); wreg(b, VR_VCY, (y + size) << VD_XY_FRACBITS);
    wreg(b, VR_S, 0); wreg(b, VR_T, 0); wreg(b, VR_W, 0);
    wreg(b, VR_R, 0xffu << VD_XY_INTBITS); wreg(b, VR_G, 0); wreg(b, VR_B, 0);
    wreg(b, VR_DSDX, 0); wreg(b, VR_DTDX, 0); wreg(b, VR_DWDX, 0);
    wreg(b, VR_DSDY, 0); wreg(b, VR_DTDY, 0); wreg(b, VR_DWDY, 0);
    wreg(b, VR_TRIANGLECMD, 0);
    wreg(b, VR_VBX, x << VD_XY_FRACBITS); wreg(b, VR_VBY, (y + size) << VD_XY_FRACBITS);
    wreg(b, VR_TRIANGLECMD, 0xffffffffu);
}
/* COLOR32TOCOLOR24_6666 / COLOR24_6666TOCOLOR32 (cvg util.c:1106-1115). */
static uint32_t c32_to_6666(uint32_t x)
{
    return ((x >> 2) & 0x3fu) | (((x >> 10) & 0x3fu) << 6) | (((x >> 18) & 0x3fu) << 12) | (((x >> 26) & 0x3fu) << 18);
}
static uint32_t c6666_to_32(uint32_t x)
{
    return ((((x >> 0) & 0x3fu) << 2) | ((x >> 4) & 0x3u)) | ((((x >> 6) & 0x3fu) << 10) | (((x >> 10) & 0x3u) << 8)) |
        ((((x >> 12) & 0x3fu) << 18) | (((x >> 16) & 0x3u) << 16)) | ((((x >> 18) & 0x3fu) << 26) | (((x >> 22) & 0x3u) << 24));
}
/* sst1InitCheckTmuMemConst (cvg util.c:1117-1154): palette entry 0 holds
 * the expected colour, the chroma range rejects any other colour, two
 * triangles are drawn from the 8-bit palette texel at (0,0). */
static void check_tmu_mem_const(struct voodoo_board *b, uint32_t tmu, uint32_t expect32)
{
    uint32_t e6666 = c32_to_6666(expect32), e32 = c6666_to_32(e6666) & 0xffffffu;
    uint32_t replace = VD_TFORMAT_P8_6666 | VD_TC_REPLACE | VD_TCA_ZERO, pass = VD_TFORMAT_P8_6666;
    wreg(b, VR_CHROMAKEY, e32);
    wreg(b, VR_CHROMARANGE, e32 | VD_ENCHROMARANGE | VD_CHROMARANGE_RGB_EX | VD_CHROMARANGE_BLOCK_OR);
    if (!tmu) wreg(b, VR_TEXTUREMODE, replace);
    else {
        wr(b, TREX(0, VR_TEXTUREMODE), pass);
        wr(b, TREX(1, VR_TEXTUREMODE), tmu == 1 ? replace : pass);
        wr(b, TREX(2, VR_TEXTUREMODE), replace);
    }
    wreg(b, VR_NCCTABLE0 + 4u, (1u << 31) | e6666);
    draw_rect_using_tris(b, 0, 0, 128);
}
/* sst1InitCalcTClkDelay (cvg util.c:1055-1104): true when the TMU renders
 * eight constant patterns without a chroma failure at TF delay `delay`. */
static bool calc_tclk_delay(struct voodoo_board *b, uint32_t tmu, uint32_t delay)
{
    static const uint32_t patterns[8] = {0xff0000u, 0x00ffffu, 0xf0f0f0u, 0x0f0f0fu,
                                         0x55aa55u, 0xaa55aau, 0x5a5a5au, 0xa5a5a5u};
    wreg(b, VR_TLOD, 0); wreg(b, VR_TDETAIL, 0); wreg(b, VR_TEXBASEADDR, 0);
    wreg(b, VR_FOGMODE, 0); wreg(b, VR_ALPHAMODE, 0);
    wreg(b, VR_FBZMODE, VD_ENCHROMAKEY);
    wreg(b, VR_FBZCOLORPATH, VD_RGBSEL_TMUOUT | VD_ENTEXTUREMAP);     /* SST_RGBSEL_TREXOUT | SST_CC_PASS */
    for (uint32_t t = 0; t < 3; t++) wr(b, VD_TEX_ADDR + (t << 21), 0);
    wr(b, TREX(tmu, VR_TREXINIT1), (b->tmu_init1[tmu] & ~VD_TEX_TF_CLK_DEL) | (delay << VD_TEX_TF_CLK_DEL_SHIFT));
    if (!idle_timeout(b, 10000)) return false;
    wreg(b, VR_NOPCMD, 0x3);                                         /* reset the pixel statistics */
    for (int i = 0; i < 8; i++) check_tmu_mem_const(b, tmu, patterns[i]);
    if (!idle_timeout(b, 10000)) return false;
    return rreg(b, VD_STAT_CHROMA_FAIL) == 0;
}
/* sst1InitSetClkDelays (cvg video.c:1344-1484; called by
 * sst1InitVideoBuffers after the video clock, :604-608): FT from the NAND
 * tree, TF per TMU from a render test at the reset delay (11 for TMU 1 and
 * 2, 9 for TMU 0): 7 when it passes (fast silicon), 6 otherwise, plus one
 * below 80 MHz; board ID 3 keeps its fixed values. Environment overrides
 * absent (their defaults apply). */
static int set_clk_delays(struct voodoo_board *b)
{
    uint32_t ft, tf[3];
    if (b->board_id == 0x3) {
        bool slow = b->grx_mhz <= 80u;
        ft = slow ? 0x5u : 0x4u; tf[0] = slow ? 0x7u : 0x6u; tf[1] = tf[2] = slow ? 0x8u : 0x7u;
    } else {
        ft = b->nand_tree < 5000u ? 0x3u : 0x4u;
        tf[2] = b->tmus > 2 ? (calc_tclk_delay(b, 2, 11) ? 0x7u : 0x6u) : 0x6u;
        tf[1] = b->tmus > 1 ? (calc_tclk_delay(b, 1, 11) ? 0x7u : 0x6u) : 0x6u;
        if (reset_tmus(b)) return b->fault;
        tf[0] = calc_tclk_delay(b, 0, 9) ? 0x7u : 0x6u;
        if (reset_tmus(b)) return b->fault;
        if (b->grx_mhz < 80u) { ft++; tf[0]++; tf[1]++; tf[2]++; }
    }
    wreg(b, VR_FBIINIT3, (rreg(b, VR_FBIINIT3) & ~VD_FT_CLK_DEL) | (ft << VD_FT_CLK_DEL_SHIFT));
    idle_fbi_nonop(b);
    for (int t = 0; t < 3; t++) b->tmu_init1[t] = (b->tmu_init1[t] & ~VD_TEX_TF_CLK_DEL) | (tf[t] << VD_TEX_TF_CLK_DEL_SHIFT);
    b->ft_clkdel = ft; b->tf_clkdel[0] = tf[0]; b->tf_clkdel[1] = tf[1]; b->tf_clkdel[2] = tf[2];
    return reset_tmus(b);
}
/* sst1InitMonitorDetect (cvg video.c:1256-1337), after the relay switch of
 * sst1InitVideoBuffers(switchPassThru) (:637-660): a constant 0x5c gamma
 * table, refresh/4 vertical retraces, then fbiInit6 GPIO_3 (the DAC's
 * sense) read twice with the beam inside the active area; then the last
 * gamma table again, or gamma 1.0. Every wait is bounded; Voodoo2 only. */
int voodoo_monitor_detect(struct voodoo_board *b)
{
    if (!b || !b->mapped || b->fault || !b->mode) return b && b->fault ? b->fault : -ENODEV_;
    if (b->chip != VOODOO_CVG) return 0;
    uint8_t k[32];
    for (int i = 0; i < 32; i++) k[i] = 0x5c;
    load_gamma(b, k, k, k);
    voodoo_idle(b);
    uint64_t start = now(b);
    for (uint32_t n = 0; n < (uint32_t)(b->mode->refresh >> 2) && !b->fault; n++) {
        while (!(status(b) & VD_VRETRACE) && !b->fault)
            if (now(b) - start > 4u * VOODOO_WAIT_US) fail(b, -ETIMEDOUT_, "monitor_vsync");
        while ((status(b) & VD_VRETRACE) && !b->fault)
            if (now(b) - start > 4u * VOODOO_WAIT_US) fail(b, -ETIMEDOUT_, "monitor_vsync");
    }
    const struct voodoo_mode *m = b->mode;
    start = now(b);
    while (!b->fault) {
        uint32_t first = rreg(b, VR_FBIINIT6) & VD_GPIO_3, hv = rreg(b, VR_HVRETRACE), second = rreg(b, VR_FBIINIT6) & VD_GPIO_3;
        uint32_t vbeam = hv & 0x1fffu, hbeam = (hv >> 16) & 0x7ffu;
        if (vbeam > m->vback + 10u && vbeam < m->vback + m->height - 10u && hbeam > m->hback + m->hsync_on + 10u &&
            hbeam < m->hback + m->hsync_on + m->width - 10u && first == second) {
            b->monitor = first ? 1 : 0;
            break;
        }
        if (now(b) - start > VOODOO_WAIT_US) fail(b, -ETIMEDOUT_, "monitor_sense");
    }
    if (b->fault) return b->fault;
    return b->gamma_set ? load_gamma(b, b->gamma[0], b->gamma[1], b->gamma[2]) : load_gamma(b, 0, 0, 0);
}
/* Round 2 point 7 (owner/lead: texture memory cleared at each session
 * open). Glide clears the frame buffer in sst1InitVideoBuffers but never
 * texture memory, so a new process could sample the previous one's
 * texels. Each TMU's detected memory is written with zero through texture
 * space as info.c sense() addresses it (16-bit RGB565, tLOD 0: 256x256,
 * 128 KiB per texBaseAddr step), with PCI FIFO room checked every 32
 * stores as the replayer does; the texture registers are left at 0 as
 * sst1InitRenderingRegisters leaves them. Before the command FIFO is on. */
int voodoo_clear_texture_memory(struct voodoo_board *b)
{
    if (!b || !b->mapped || b->fault) return b && b->fault ? b->fault : -ENODEV_;
    wreg(b, VR_TEXTUREMODE, VD_TFORMAT_RGB565);
    wreg(b, VR_TLOD, 0);
    for (uint32_t t = 0; t < b->tmus && t < 3u; t++) {
        uint32_t bytes = b->tmu_mem_mb[t] << 20;
        for (uint32_t base = 0; base < bytes && !b->fault; base += 0x20000u) {
            wreg(b, VR_TEXBASEADDR, base >> 3);
            for (uint32_t off = 0; off < 0x20000u && !b->fault; off += 4u) {
                if (!(off & 127u)) {
                    uint64_t start = now(b);
                    while ((status(b) & VD_FIFOLEVEL) < 32u && !b->fault)
                        if (now(b) - start > VOODOO_WAIT_US) fail(b, -ETIMEDOUT_, "texture_clear");
                }
                wr(b, VD_TEX_ADDR + (t << 21) + off, 0);
            }
        }
    }
    wreg(b, VR_TEXTUREMODE, 0); wreg(b, VR_TLOD, 0); wreg(b, VR_TEXBASEADDR, 0);
    voodoo_idle(b);
    b->texture_cleared += b->fault ? 0u : 1u;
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
/* sst1InitSetVidClk (cvg video.c:866-900, initvg video.c:1043-1069): the
 * A/VCLK0 PLL with Glide's parameters for the mode's clkFreq16bpp or
 * clkFreq24bpp; AT&T and TI through sst1InitSetVidClkATT, ICS through
 * sst1InitSetVidClkICS. */
static int set_video_clock(struct voodoo_board *b, uint32_t khz)
{
    if (b->ini) {
        int e = ini_program(b, CG_INI_VIDEO, b->mode->width, b->mode->height, b->mode->refresh, b->video16);
        if (!e) b->vid_pll = (struct voodoo_pll){.khz = khz};
        return e;
    }
    const struct voodoo_clk *c = voodoo_clock_params(b->chip, b->dac, khz);
    if (!c) return fail(b, -EINVAL_, "vid_pll");
    if (b->dac == VOODOO_DAC_ICS) set_pll_ics(b, c, true);
    else set_pll_indexed(b, c, true);
    clk_record(&b->vid_pll, c);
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
    if (cvg) set_clk_delays(b);                      /* final clock delays (video.c:604-608) */
    /* fx-voodoo12 round 5 (MODEL finding): the delay check's render test
     * (sst1InitCheckTmuMemConst, util.c:1117-1154) leaves chromaKey,
     * chromaRange (range compare on), textureMode and NCC table 0 entry 4
     * as it drew; upstream leaves them so too (video.c:604-610). Glide3x
     * cvg's register cache, which starts from sst1InitRenderingRegisters'
     * zeros (sst1init.c:749-855, chromaRange :784), writes chromaRange only
     * from grGlideSetState or grChromaRange* (distate.c), so a program
     * without the splash would key with the stale range while Glide, the
     * glue's keyed LFB sentinel (glue.c chroma_sentinel) and the verifier
     * assume it off. They go back to the values sst1InitRenderingRegisters
     * gave them, as voodoo_clear_texture_memory restores its own. */
    if (cvg) {
        wreg(b, VR_CHROMAKEY, 0); wreg(b, VR_CHROMARANGE, 0);
        wreg(b, VR_TEXTUREMODE, 0); wreg(b, VR_NCCTABLE0 + 4u, 0);
        voodoo_idle(b);
    }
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
/* sst1InitShutdown's part before the SSTV2_NOSHUTDOWN test (cvg
 * sst1init.c:879-894). */
static void shutdown_prefix(struct voodoo_board *b)
{
    voodoo_idle(b);
    if (b->chip == VOODOO_CVG && (b->cmdfifo || (rreg(b, VR_FBIINIT7) & VD_EN_CMDFIFO))) voodoo_cmdfifo_disable(b);
    voodoo_idle(b);
}
int voodoo_board_shutdown(struct voodoo_board *b)
{
    if (!b || !b->mapped) return -ENODEV_;
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    shutdown_prefix(b);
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
    if (b->ini) {
        /* Original sst1InitShutdown warns and continues when the custom
         * file has no 30 MHz program. Real access failures still fault. */
        struct cg_ini_hardware hardware = ini_hardware(b);
        int e = voodoo_ini_hardware_run(b->ini, &hardware, CG_INI_MEMCLOCK, 30, 0, 0, 0);
        if (e && e != -ENODEV_) fail(b, e, "ini_dac_shutdown");
        else if (!e && b->chip == VOODOO_CVG) reset_tmus(b);
    } else set_grx_clock(b, 30);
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
