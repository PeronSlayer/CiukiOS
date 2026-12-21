/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: hardware sequences of the Voodoo Graphics / Voodoo2 kernel
 * owner (see voodoo_hw.h). Each function cites the upstream routine whose
 * register access order it follows; line numbers are those of the vendored
 * bytes (third_party/glide3x/glide3x/{cvg,sst1}, hashes in SHA256SUMS) and
 * of Linux v6.1 drivers/video/fbdev/sstfb.c (SHA-256 428410a7...eaaf).
 * Glide is the reference for what the 3D library expects (cvg = Voodoo2,
 * sst1/init/initvg = Voodoo Graphics), including the DAC access, detection
 * and clock programming: Glide's original sst1InitComputeClkParams and
 * gamma arithmetic execute on the private integer-only math closure.
 * tests/host/voodoo_clocks.inc is the host reference for their outputs.
 * sstfb.c supplies
 * only the final VCLK/initEnable writes of its shutdown. */
#include "voodoo_hw.h"
#include "voodoo_regs.h"
#include "voodoo_wire.h"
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
#define cg_ini_hardware_default_detect voodoo_ini_hardware_default_detect
#define cg_ini_hardware_default_program voodoo_ini_hardware_default_program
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
#undef cg_ini_hardware_default_detect
#undef cg_ini_hardware_default_program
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
static uint32_t rd(struct voodoo_board *b, uint32_t at) { return b->fault ? 0 : b->io.read(b->io.ctx, at); }
static void wr(struct voodoo_board *b, uint32_t at, uint32_t v) { if (!b->fault) b->io.write(b->io.ctx, at, v); }
static uint32_t rreg(struct voodoo_board *b, uint32_t i) { return rd(b, REG(i)); }
static void wreg(struct voodoo_board *b, uint32_t i, uint32_t v) { wr(b, REG(i), v); }
static void cfg(struct voodoo_board *b, uint32_t at, uint32_t v)
{
    if (b->fault) return;
    if (at == VD_PCI_INIT_ENABLE) b->init_enable = v;
    b->io.cfg_write(b->io.ctx, at, v);
}
static uint32_t cfg_rd(struct voodoo_board *b, uint32_t at) { return b->fault ? 0 : b->io.cfg_read(b->io.ctx, at); }
static uint64_t now(struct voodoo_board *b) { return b->io.now(b->io.ctx); }
static void spin(struct voodoo_board *b) { if (!b->fault && b->io.delay) b->io.delay(b->io.ctx, SPIN_US); }
static uint32_t status(struct voodoo_board *b) { b->status_reads++; return rd(b, REG(VR_STATUS)); }
static int fail(struct voodoo_board *b, int e, const char *why)
{
    if (!b->fault) { b->fault = e; b->reason = why; }
    return b->fault;
}
#include "voodoo_upstream.h"

/* Complete original per-chip idle routines, with platform wait bounds. */
static int idle_fbi_nonop(struct voodoo_board *b)
{
    struct voodoo_init u = vinit_begin(b);
    VINIT_CALL(&u, sst1InitIdleFBINoNOP);
    return b->fault;
}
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
    /* Original DAC routines save/remap/restore initEnable while a pair
     * may already be configured. They may preserve its existing decode
     * bits, but cannot create or change topology through this service. */
    uint32_t topology = (1u << 10) | VD_SCANLINE_SLI_SLV;
    if (b->chip == VOODOO_CVG) topology |= 0xff800000u;
    uint32_t kept = b->peer && b->peer->peer == b ? b->init_enable & topology : 0;
    if (offset != VD_PCI_INIT_ENABLE || (value & ~VD_INIT_ENABLE_OWNED) != kept) return -EINVAL_;
    cfg(b, offset, value);
    return b->fault;
}
static int ini_idle(void *ctx) { return idle_fbi_nonop(ctx); }
static uint64_t ini_now(void *ctx) { return now(ctx); }
static struct cg_ini_hardware ini_hardware(struct voodoo_board *b)
{
    return (struct cg_ini_hardware){b, ini_register_read, ini_register_write, ini_config_read, ini_config_write, ini_idle, ini_now};
}
static int ini_program(struct voodoo_board *b, enum cg_ini_program kind, unsigned w, unsigned h, unsigned hz, unsigned v16)
{
    struct cg_ini_hardware hardware = ini_hardware(b);
    int e = voodoo_ini_hardware_run(b->ini, &hardware, kind, w, h, hz, v16);
    return e ? fail(b, e, "ini_dac_program") : 0;
}
int voodoo_idle(struct voodoo_board *b)
{
    if (!b) return -EINVAL_;
    struct voodoo_init u = vinit_begin(b);
    if (b->chip == VOODOO_CVG && b->cmdfifo) vinit_cvg_sst1InitIdleNoNOP(&u, &u);
    else VINIT_CALL(&u, sst1InitIdle);
    return b->fault;
}
uint32_t voodoo_fifo_free(struct voodoo_board *b) { return status(b) & VD_FIFOLEVEL; }
/* ---- DAC: Glide's own access and programming (round 2 point 2) ----
 * sst1InitDacRd/Wr (cvg dac.c:58-113, initvg dac.c:49-104): one dacData
 * store, then sst1InitIdleFBINoNOP; reads return fbiInit2[7:0] while
 * initEnable FBIINIT23_REMAP is set. The index macros DAC_INDEXWRADDR /
 * DAC_INDEXWR / DAC_INDEXRD (cvg sst1init.h:542-547) are WMA and RMR. */
/* sst1InitDacDetect (cvg dac.c:173-241, initvg :164-221): ICS, then AT&T,
 * then TI, inside the bracket with the fixed initEnable values upstream
 * writes there (INITWR | REMAP, then INITWR | PCI_FIFOWR). */
static int dac_detect(struct voodoo_board *b)
{
    if (voodoo_ini_has_dac(b->ini)) {
        struct cg_ini_hardware hardware = ini_hardware(b);
        int e = voodoo_ini_hardware_detect(b->ini, &hardware);
        if (e) return fail(b, e, "ini_dac_detect");
        b->dac = VOODOO_DAC_INI;
        return 0;
    }
    struct cg_ini_hardware hardware = ini_hardware(b);
    unsigned type = 0;
    int e = voodoo_ini_hardware_default_detect(b->chip == VOODOO_SST1, &hardware, &type);
    if (e) return fail(b, e, e == -ENODEV_ ? "dac_unknown" : "dac_detect");
    /* Original SST_FBI_DACTYPE values, from each pinned sst1init.h. */
    static const enum voodoo_dac types[] = {VOODOO_DAC_ATT, VOODOO_DAC_ICS, VOODOO_DAC_TI};
    if (type >= sizeof(types) / sizeof(*types)) return fail(b, -ENODEV_, "dac_unknown");
    b->dac = types[type];
    b->original_dac = type;
    return 0;
}
/* PLL parameters: the original sst1InitComputeClkParams (cvg
 * dac.c:537-582; TI search for a TI DAC, AT&T search for AT&T and ICS
 * boards, Voodoo Graphics AT&T only) runs at run time on the private
 * integer-only math closure (voodoo_upstream.h), including the Canopus
 * integer branch that the generated wrapper reaches through the original
 * fbiInit7 identity bit (ciuki/PATCHES.md). fx-tdfxfin Part 13 (review r1
 * finding 15): the host-computed table of the same searches is a test
 * fixture (tests/host/voodoo_clocks.inc), not kernel data. */
static void clk_record(struct voodoo_pll *p, const struct voodoo_clk *c)
{
    *p = (struct voodoo_pll){.m = c->m, .n = c->n, .p = c->p, .l = c->l, .ib = c->ib, .khz = c->khz};
}
/* Original complete per-chip indexed DAC, PLL and video-mode routines.
 * Clocks are the original search's integer outputs computed at run time. */
static int builtin_program(struct voodoo_board *b, enum cg_ini_program kind,
                           const struct voodoo_clk *clock, bool video16)
{
    struct cg_ini_hardware hardware = ini_hardware(b);
    struct cg_ini_clock input = {0};
    if (clock) input = (struct cg_ini_clock){clock->m, clock->n, clock->p, clock->l, clock->ib};
    unsigned type = b->dac == VOODOO_DAC_ATT ? 0u : b->dac == VOODOO_DAC_ICS ? 1u : 2u;
    int e = voodoo_ini_hardware_default_program(b->chip == VOODOO_SST1, &hardware, type,
                                               kind, clock ? &input : NULL, video16);
    return e ? fail(b, e, "dac_program") : 0;
}
static __attribute__((unused)) int set_vid_mode(struct voodoo_board *b, bool video16)
{
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitSetVidMode, video16);
    return !ok && !b->fault ? fail(b, -EIO_, "video_mode") : b->fault;
}

/* Complete original per-chip TMU reset and its CVG FBI-reset callee. */
static __attribute__((unused)) int reset_tmus(struct voodoo_board *b)
{
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitResetTmus);
    return !ok && !b->fault ? fail(b, -EIO_, "tmu_reset") : b->fault;
}
/* sst1InitSetGrxClk (cvg video.c:902-976, initvg video.c:1077-1110) around
 * sst1InitSetGrxClkATT / ICS (cvg dac.c:925-1053, initvg :767-895): reset
 * FBI graphics and PCI FIFO, program the B/GCLK0 PLL with Glide's M, N, P
 * (and L, IB on AT&T/TI), 200000 status reads, unreset. Voodoo2 then always
 * runs sst1InitResetTmus; Voodoo Graphics writes the "first texture
 * download" fix and resets the TMUs only if TREX is busy. */
static __attribute__((unused)) int set_grx_clock(struct voodoo_board *b, uint32_t mhz)
{
    struct voodoo_init u = vinit_begin(b);
    struct voodoo_init_clock clock = {0};
    int ok = (b->chip == VOODOO_CVG ? vinit_cvg_sst1InitComputeClkParams(&u, (float)mhz, &clock) :
              vinit_sst1_sst1InitComputeClkParams(&u, (float)mhz, &clock)) && VINIT_CALL(&u, sst1InitSetGrxClk, &clock);
    return !ok && !b->fault ? fail(b, -EIO_, "grx_clock") : b->fault;
}

/* sst1InitSetResolution: cvg video.c:835-864, sst1 initvg video.c:1021-1041. */
static __attribute__((unused)) void set_resolution(struct voodoo_board *b, const struct voodoo_mode *m, bool banked)
{
    struct voodoo_init_timing timing = {.memOffset=m->mem_offset, .tilesInX=m->tiles_in_x, .tilesInX_Over2=m->tiles_in_x >> 1};
    struct voodoo_init u = vinit_begin(b);
    VINIT_CALL(&u, sst1InitSetResolution, &timing, banked);
}

/* ---- board bring-up ---- */
/* sst1InitRegisters: cvg sst1init.c:421-747, sst1 initvg sst1init.c:280-.. */
int voodoo_board_init(struct voodoo_board *b, const struct voodoo_io *io, uint16_t device, uint8_t revision)
{
    return voodoo_board_init_ini(b, io, device, revision, NULL);
}
static int board_prepare(struct voodoo_board *b, const struct voodoo_io *io, uint16_t device, uint8_t revision,
                         struct cg_ini *ini)
{
    if (!b || !io || !io->cfg_read || !io->cfg_write || !io->read || !io->write || !io->write16 || !io->now || !io->delay)
        return -EINVAL_;
    enum voodoo_chip chip = voodoo_chip_of(0x121au, device);
    if (chip == VOODOO_NONE) return -ENODEV_;
    for (size_t i = 0; i < sizeof(*b); i++) ((unsigned char *)b)[i] = 0;
    b->io = *io; b->ini = ini; b->device = device; b->revision = revision; b->chip = chip; b->vga = true; b->monitor = -1;
    /* sst1InitMapBoard defaults (cvg sst1init.c:391-394): passthrough polarity */
    for (unsigned c = 0; c < 3; c++) b->user_gamma[c] = 1.3;
    b->pass_disable = VD_EN_VGA_PASSTHRU; b->pass_enable = 0;
    for (int t = 0; t < 3; t++) { b->tmu_init0[t] = VD_TREXINIT0_DEFAULT; b->tmu_init1[t] = VD_TREXINIT1_DEFAULT; }
    b->tmu_revision = 0xdead;
    return 0;
}
static int board_registers(struct voodoo_board *b)
{
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitRegisters);
    if (!ok && !b->fault) fail(b, -EIO_, "register_init");
    if (!b->fault && (!b->fbi_mem_mb || b->tmus < 1 || b->tmus > 2 || (b->sli_detected && !b->peer)))
        fail(b, -EOPNOTSUPP_, "topology");
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    b->mapped = true;
    return 0;
}
int voodoo_board_init_ini(struct voodoo_board *b, const struct voodoo_io *io, uint16_t device, uint8_t revision,
                          struct cg_ini *ini)
{
    return voodoo_board_init_configured(b, io, device, revision, ini, NULL);
}
int voodoo_board_init_configured(struct voodoo_board *b, const struct voodoo_io *io, uint16_t device, uint8_t revision,
                                 struct cg_ini *ini, const struct cm_voodoo_video *video)
{
    int e = board_prepare(b, io, device, revision, ini);
    if (!e) b->video = video;
    return e ? e : board_registers(b);
}
int voodoo_boards_init(struct voodoo_board *master, struct voodoo_board *slave,
                       const struct voodoo_io io[2], uint16_t device, const uint8_t revision[2],
                       const uint32_t phys[2], struct cg_ini *const ini[2], const struct cm_voodoo_video *video)
{
    /* Establish both authority records before the first original detection
     * call. Initializing one board and attaching its peer afterwards loses
     * boardsInSystem and the original per-board cached strap result. */
    if (!master || !slave || master == slave || !io || !revision || !phys || !phys[0] || !phys[1] ||
        phys[0] == phys[1] || ((phys[0] | phys[1]) & (VD_BAR_BYTES - 1u))) return -EINVAL_;
    int e = board_prepare(master, &io[0], device, revision[0], ini ? ini[0] : NULL);
    if (!e) e = board_prepare(slave, &io[1], device, revision[1], ini ? ini[1] : NULL);
    if (e) return e;
    master->peer = slave; slave->peer = master;
    master->phys_addr = phys[0]; slave->phys_addr = phys[1];
    master->video = slave->video = video;
    e = board_registers(master);
    if (!e) e = board_registers(slave);
    if (!e && !!master->sli_detected != !!slave->sli_detected) e = -EINVAL_;
    if (e) {
        fail(master, e, "paired_register_init"); fail(slave, e, "paired_register_init");
        voodoo_exit(master, master->reason); voodoo_exit(slave, slave->reason);
    }
    return e;
}

/* sst1InitCalcGrxClk: cvg dac.c:473-506, initvg dac.c (board straps). */
static __attribute__((unused)) uint32_t calc_grx_mhz(struct voodoo_board *b)
{
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitCalcGrxClk);
    if (!ok && !b->fault) fail(b, -EIO_, "grx_clock_calc");
    return b->grx_mhz;
}
/* sst1InitGamma / sst1InitGammaTable (gamma.c:150-215) and the gamma 1.0
 * ramp of sst1InitGammaRGB (gamma.c:60-148, including its 33rd entry). */
static int load_gamma(struct voodoo_board *b, const uint8_t *red, const uint8_t *green, const uint8_t *blue);
int voodoo_gamma_value(struct voodoo_board *b, bool rgb, const double values[3], const char *const settings[4])
{
    if (!b || !b->mapped || b->fault) return b ? (b->fault ? b->fault : -ENODEV_) : -EINVAL_;
    if (!values) return -EINVAL_;
    for (unsigned i = 0; i < (rgb ? 3u : 1u); i++)
        if (!(values[i] >= 0 && values[i] <= 1.7976931348623157e308)) return -EINVAL_;
    if (settings && !b->gamma_client_called) {
        /* OPEN's safety ramp uses kernel settings, before the process has
         * supplied its environment. Start the caller's original cache at
         * its first Gamma/GammaRGB entry, retaining it until CLOSE. */
        b->gamma_client_called = true;
        b->gamma_called[0] = b->gamma_called[1] = false;
        for (unsigned i = 0; i < 3; i++) {
            b->gamma_override[i] = false;
            b->user_gamma[i] = 1.3;
        }
    }
    struct voodoo_init u = vinit_begin(b);
    u.gamma_settings = settings;
    int ok = rgb ? VINIT_CALL(&u, sst1InitGammaRGB, values[0], values[1], values[2]) :
                   VINIT_CALL(&u, sst1InitGamma, values[0]);
    return !ok && !b->fault ? fail(b, -EIO_, "gamma_value") : b->fault;
}
int voodoo_gamma(struct voodoo_board *b, const uint8_t *red, const uint8_t *green, const uint8_t *blue)
{
    if (!b || !b->mapped || b->fault) return b ? (b->fault ? b->fault : -ENODEV_) : -EINVAL_;
    /* fbiInitGammaDone and the stored table: sst1InitMonitorDetect reloads
     * the last table loaded (video.c:649-659). */
    b->gamma_set = red && green && blue;
    if (b->gamma_set)
        for (int i = 0; i < 32; i++) { b->gamma[0][i] = red[i]; b->gamma[1][i] = green[i]; b->gamma[2][i] = blue[i]; }
    if (!red && !green && !blue) {
        struct voodoo_init u = vinit_begin(b);
        int ok = VINIT_CALL(&u, sst1InitGammaRGB, 1.0, 1.0, 1.0);
        return !ok && !b->fault ? fail(b, -EIO_, "gamma_rgb") : b->fault;
    }
    return load_gamma(b, red, green, blue);
}
static int load_gamma(struct voodoo_board *b, const uint8_t *red, const uint8_t *green, const uint8_t *blue)
{
    /* The copied request supplies 32 CLUT control points. SST-1's original
     * GammaTable takes 256 entries and samples every eighth; CVG consumes
     * the 32 points directly. Expand storage only, without redoing the
     * original register/reset/clock sequence. */
    uint32_t table[3][256];
    for (unsigned i = 0; i < 256; i++) {
        unsigned point = b->chip == VOODOO_SST1 ? i >> 3 : i & 31u;
        table[0][i] = red ? red[point] : point << 3;
        table[1][i] = green ? green[point] : point << 3;
        table[2][i] = blue ? blue[point] : point << 3;
    }
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitGammaTable, b->chip == VOODOO_SST1 ? 256u : 32u,
                        table[0], table[1], table[2]);
    return !ok && !b->fault ? fail(b, -EIO_, "gamma_table") : b->fault;
}
/* ---- round 2 point 3: Voodoo2 clock delays and monitor detection ---- */
/* sst1InitSetClkDelays (cvg video.c:1344-1484; called by
 * sst1InitVideoBuffers after the video clock, :604-608): FT from the NAND
 * tree, TF per TMU from a render test at the reset delay (11 for TMU 1 and
 * 2, 9 for TMU 0): 7 when it passes (fast silicon), 6 otherwise, plus one
 * below 80 MHz; board ID 3 keeps its fixed values. Original INI fallback
 * settings are read through the explicit owner instance. */
static __attribute__((unused)) int set_clk_delays(struct voodoo_board *b)
{
    struct voodoo_init u = vinit_begin(b);
    int ok = vinit_cvg_sst1InitSetClkDelays(&u, &u);
    return !ok && !b->fault ? fail(b, -EIO_, "clock_delays") : b->fault;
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
    struct voodoo_init u = vinit_begin(b);
    u.limit = 4u * VOODOO_WAIT_US;
    int ok = vinit_cvg_sst1InitMonitorDetect(&u, &u);
    if (!ok || b->fault) return b->fault ? b->fault : fail(b, -EIO_, "monitor_detect");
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
static __attribute__((unused)) void clear_swap_pending(struct voodoo_board *b)
{
    struct voodoo_init u = vinit_begin(b);
    VINIT_CALL(&u, sst1InitClearSwapPending);
}
/* sst1InitSetVidClk (cvg video.c:866-900, initvg video.c:1043-1069): the
 * A/VCLK0 PLL with Glide's parameters for the mode's clkFreq16bpp or
 * clkFreq24bpp; AT&T and TI through sst1InitSetVidClkATT, ICS through
 * sst1InitSetVidClkICS. */
static __attribute__((unused)) int set_video_clock(struct voodoo_board *b, uint32_t khz)
{
    if (voodoo_ini_has_dac(b->ini)) {
        int e = ini_program(b, CG_INI_VIDEO, b->mode->width, b->mode->height, b->mode->refresh, b->video16);
        if (!e) b->vid_pll = (struct voodoo_pll){.khz = khz};
        return e;
    }
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitSetVidClk, (float)khz / 1000.0f);
    return !ok && !b->fault ? fail(b, -EIO_, "video_clock") : b->fault;
}

/* Original complete video entry points on owned accesses. The public add-in
 * contract defers the relay switch until the owner has qualified a frame. */
static int video_open(struct voodoo_board *b, uint32_t width, uint32_t height, uint32_t refresh, uint32_t ncol,
                       uint32_t naux, const struct cm_voodoo_video *request)
{
    if (!b || !b->mapped) return -ENODEV_;
    if (b->fault) return b->fault;
    const struct voodoo_mode *m = voodoo_find_mode(b->chip, width, height, refresh);
    if (!m || ncol < 2 || ncol > 3 || naux > 1) return -EINVAL_;
    /* SST-1 has three physical slots: its third color replaces auxiliary
     * storage (SST-1 specification, fbiInit2 bit 4). */
    if (b->chip == VOODOO_SST1 && ncol + naux > 3u) return -EINVAL_;
    uint32_t pages = b->fbi_mem_mb == 1 ? 256u : b->fbi_mem_mb == 2 ? 512u : 1024u;
    uint32_t logical_pages = pages * (b->peer && b->sli_detected ? 2u : 1u);
    if (!request && logical_pages < (ncol + naux) * m->mem_offset) return -ENOMEM_;
    if (!request && b->chip == VOODOO_SST1 && !m->memfifo[b->fbi_mem_mb == 1 ? 0 : b->fbi_mem_mb == 2 ? 1 : 2])
        return -ENOMEM_;
    int resolution = width == 512 ? (height == 256 ? 0xb : 3) :
        width == 640 ? (height == 400 ? 6 : 7) : width == 800 ? 8 :
        width == 856 ? 0xa : width == 960 ? 9 : 0xc;
    int rate = refresh == 70 ? 1 : refresh == 72 ? 2 : refresh == 75 ? 3 :
        refresh == 80 ? 4 : refresh == 90 ? 5 : refresh == 100 ? 6 : refresh == 85 ? 7 : refresh == 120 ? 8 : 0;
    if (request) { resolution = (int)request->resolution; rate = (int)request->refresh; }
    b->video = request;
    b->active_mode = *m; b->mode = &b->active_mode;
    b->video_width = m->width; b->video_height = m->height; b->video_refresh = m->refresh;
    b->ncol = ncol; b->naux = naux; b->mem_pages = pages;
    struct voodoo_init u = vinit_begin(b);
    u.switch_pass = false;
    u.fresh_storage = true;
    if (b->chip == VOODOO_SST1) {
        /* The complete original selector must precede Video. Preserve the
         * original presence-based override, but never publish a depth
         * attachment aliased with the third color slot. */
        bool triple = ncol == 3u || vinit_getenv(&u, "SST_TRIPLE_BUFFER") != NULL;
        if (triple && naux) return -EINVAL_;
        if (!vinit_sst1_sst1InitSetTripleBuffering(&u, &u, triple) || !vinit_poll(&u)) return b->fault;
        if (triple) b->ncol = 3u;
    }
    struct voodoo_init_timing *alternate = NULL;
    if (request && request->timing_present) {
        const struct cm_voodoo_timing *t = &request->timing;
        union { uint32_t bits; float number; } c16 = {t->clock16_bits}, c24 = {t->clock24_bits};
        u.timing = (struct voodoo_init_timing){
            .memOffset=t->mem_offset, .tilesInX=t->tiles_x, .tilesInX_Over2=t->tiles_x_over2,
            .hSyncOn=t->hsync_on, .hSyncOff=t->hsync_off, .vSyncOn=t->vsync_on, .vSyncOff=t->vsync_off,
            .hBackPorch=t->hback, .vBackPorch=t->vback, .xDimension=t->width, .yDimension=t->height,
            .refreshRate=t->refresh, .miscCtrl=t->misc, .vFifoThreshold=t->vfifo,
            .memFifoEntries_1MB=t->memfifo[0], .memFifoEntries_2MB=t->memfifo[1], .memFifoEntries_4MB=t->memfifo[2],
            .video16BPPIsOK=(int)t->ok16, .video24BPPIsOK=(int)t->ok24,
            .clkFreq16bpp=c16.number, .clkFreq24bpp=c24.number};
        alternate = u.selected = &u.timing;
    }
    int ok = b->chip == VOODOO_CVG ?
        vinit_cvg_sst1InitVideoBuffers(&u, &u, resolution, rate, ncol, naux, alternate, false) :
        vinit_sst1_sst1InitVideo(&u, &u, resolution, rate, alternate);
    if (!ok && !b->fault) fail(b, -EINVAL_, "original_init_video");
    if (!b->fault && u.selected) {
        const struct voodoo_init_timing *t = u.selected;
        b->init_video = *t;
        b->init_timing = &b->init_video;
        b->active_mode = (struct voodoo_mode){
            .hsync_on=t->hSyncOn, .hsync_off=t->hSyncOff, .vsync_on=t->vSyncOn, .vsync_off=t->vSyncOff,
            .hback=t->hBackPorch, .vback=t->vBackPorch, .width=t->xDimension, .height=t->yDimension,
            .refresh=b->video_refresh, .misc=t->miscCtrl, .mem_offset=t->memOffset,
            .tiles_in_x=b->chip == VOODOO_CVG ? t->tilesInX : t->tilesInX_Over2*2u,
            .vfifo=t->vFifoThreshold, .memfifo={t->memFifoEntries_1MB,t->memFifoEntries_2MB,t->memFifoEntries_4MB},
            .ok16=t->video16BPPIsOK, .ok24=t->video24BPPIsOK,
            .clk16_khz=(uint32_t)(t->clkFreq16bpp*1000.0f+0.5f),
            .clk24_khz=(uint32_t)(t->clkFreq24bpp*1000.0f+0.5f)};
    }
    /* Restore render-cache defaults after the original CVG delay diagnostic.
     * Its original test intentionally leaves chroma/texture state behind. */
    if (b->chip == VOODOO_CVG && !b->fault) {
        wreg(b, VR_CHROMAKEY, 0); wreg(b, VR_CHROMARANGE, 0);
        wreg(b, VR_TEXTUREMODE, 0); wreg(b, VR_NCCTABLE0 + 4u, 0);
        voodoo_idle(b);
    }
    if (!b->fault) voodoo_gamma(b, NULL, NULL, NULL);
    if (!b->fault && b->chip == VOODOO_SST1) {
        uint32_t first = (rreg(b, VR_FBIINIT4) & VD_MEM_FIFO_ROW_BASE) >> VD_MEM_FIFO_ROW_BASE_SHIFT;
        uint32_t spacing = (rreg(b, VR_FBIINIT2) & VD_VIDEO_BUFFER_OFFSET) >> VD_VIDEO_BUFFER_OFFSET_SHIFT;
        uint32_t slots = b->ncol + b->naux;
        if (!b->fault && (!spacing || spacing != b->mode->mem_offset || first < slots * spacing ||
            (b->memory_fifo && first >= b->mem_pages))) fail(b, -EINVAL_, "video_storage");
    }
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    b->buffer_capacity = b->ncol + b->naux;
    b->video_on = true;
    return 0;
}
int voodoo_video_open(struct voodoo_board *b, uint32_t width, uint32_t height, uint32_t refresh, uint32_t ncol,
                      uint32_t naux)
{
    return video_open(b, width, height, refresh, ncol, naux, NULL);
}
int voodoo_video_open_request(struct voodoo_board *b, const struct cm_voodoo_video *request)
{
    if (!request) return -EINVAL_;
    /* A private seed mode supplies only pre-entry diagnostics. The original
     * entry receives untouched ordinals and chooses the actual timing. */
    return video_open(b, 640, 480, 60, request->ncol, request->naux, request);
}
int voodoo_alloc_buffers(struct voodoo_board *b, uint32_t ncol, uint32_t naux)
{
    if (!b || !b->mapped || !b->video_on) return -ENODEV_;
    if (b->fault) return b->fault;
    if (b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    /* Original AllocBuffers only changes the mapper's buffer selector;
     * storage was allocated by InitVideoBuffers. No request can overlap
     * its memory/command FIFO or acquire another process's allocation. */
    if (ncol < 2u || ncol > 3u || naux > 1u || ncol + naux > b->buffer_capacity) return -EINVAL_;
    struct voodoo_init u = vinit_begin(b);
    int ok = vinit_cvg_sst1InitAllocBuffers(&u, &u, ncol, naux);
    if (!vinit_poll(&u)) return b->fault;
    if (!ok || b->fault) return b->fault ? b->fault : fail(b, -EIO_, "buffer_allocation");
    b->ncol = ncol; b->naux = naux;
    return 0;
}
static int sli_result(struct voodoo_init *u, int ok, const char *reason)
{
    /* A successful original return cannot override either callback latch. */
    if (ok && vinit_poll(u)) return 0;
    int error = u->root->fault ? u->root->fault : u->peer->fault ? u->peer->fault : -EIO_;
    fail(u->root, error, reason); fail(u->peer, error, reason);
    return error;
}
static bool sli_pair_valid(const struct voodoo_board *master, const struct voodoo_board *slave)
{
    return master && slave && master != slave && master->mapped && slave->mapped &&
        master->peer == slave && slave->peer == master && master->chip == slave->chip &&
        (master->chip == VOODOO_SST1 || master->chip == VOODOO_CVG) &&
        master->phys_addr && slave->phys_addr && master->phys_addr != slave->phys_addr &&
        !((master->phys_addr | slave->phys_addr) & (VD_BAR_BYTES-1u));
}
int voodoo_sli_setup(struct voodoo_board *master, struct voodoo_board *slave)
{
    if (!sli_pair_valid(master, slave) || !master->video_on || !slave->video_on ||
        !master->init_timing || !slave->init_timing || master->sli_enabled || slave->sli_enabled) return -EINVAL_;
    if (master->fault || slave->fault) return master->fault ? master->fault : slave->fault;
    struct voodoo_init u = vinit_begin(master);
    u.fresh_storage = true;
    int ok = master->chip == VOODOO_CVG ? vinit_cvg_sst1InitSli(&u, &u, slave) :
                                        vinit_sst1_sst1InitSli(&u, &u, slave);
    int e = sli_result(&u, ok, "sli_setup");
    if (!e) {
        master->sli_enabled = true;
        master->master_pci_owner = u.master_pci_owner != 0;
        /* SLI changes the physical buffer spacing, not the logical screen.
         * Preserve the original result in the private live mode used by
         * both the verifier and the FIFO allocator. */
        struct voodoo_board *boards[2] = {master, slave};
        for (unsigned i = 0; i < 2; i++) {
            struct voodoo_board *b = boards[i];
            /* SST-1's original SLI routine updates the mapper register but
             * has no corresponding device-info field assignment. Capture
             * the programmed field; never recalculate its rounding. */
            b->video_memoffset = (rreg(master->chip == VOODOO_SST1 ? master : b, VR_FBIINIT2) &
                                   VD_VIDEO_BUFFER_OFFSET) >> VD_VIDEO_BUFFER_OFFSET_SHIFT;
            if (master->fault || slave->fault) { e = master->fault ? master->fault : slave->fault; break; }
            b->active_mode.mem_offset = (uint16_t)b->video_memoffset;
            b->mode = &b->active_mode;
            b->mem_pages = b->fbi_mem_mb * 256u;
            if (!b->video_memoffset || b->video_memoffset > b->mem_pages / (b->ncol + b->naux))
                { e = fail(b, -EINVAL_, "sli_storage"); break; }
        }
        if (e) { fail(master, e, "sli_storage"); fail(slave, e, "sli_storage"); }
    }
    return e;
}
int voodoo_sli_shutdown(struct voodoo_board *master)
{
    if (!master || !sli_pair_valid(master, master->peer) || !master->sli_enabled) return -EINVAL_;
    struct voodoo_init u = vinit_begin(master);
    int ok = master->chip == VOODOO_CVG ? vinit_cvg_sst1InitShutdownSli(&u, &u) :
                                        vinit_sst1_sst1InitShutdownSli(&u, &u);
    int e = sli_result(&u, ok, "sli_shutdown");
    if (!e && master->chip == VOODOO_SST1 && (cfg_rd(master->peer, 0x10u) & ~15u) != master->peer->phys_addr)
        e = fail(master, -EIO_, "sli_bar_restore");
    if (!e) master->sli_enabled = false;
    return e;
}
int voodoo_sli_pci_owner(struct voodoo_board *master, bool slave_owns_pci)
{
    if (!master || !sli_pair_valid(master, master->peer) || master->chip != VOODOO_SST1 ||
        !master->sli_enabled) return -EINVAL_;
    struct voodoo_init u = vinit_begin(master);
    int ok = vinit_sst1_sst1InitSliPciOwner(&u, &u, slave_owns_pci ? 1u << 10 : 0u);
    int e = sli_result(&u, ok, "sli_pci_owner");
    if (!e) master->master_pci_owner = u.master_pci_owner != 0;
    return e;
}

/* sst1InitVgaPassCtrl (cvg util.c:338-364, initvg util.c:219-239). */
int voodoo_relay(struct voodoo_board *b, bool vga)
{
    if (!b || !b->mapped) return -ENODEV_;
    if (b->fault) {
        if (vga) voodoo_exit(b, b->reason);
        return b->fault;
    }
    if (!vga && !b->video_on) return -EINVAL_;
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitVgaPassCtrl, vga);
    if (!ok || b->fault) return b->fault ? b->fault : fail(b, -EIO_, "relay");
    b->vga = vga;
    return 0;
}

/* sst1InitCmdFifo (cvg util.c:610-705) and sst1InitCmdFifoDirect (:719-806),
 * directExec FXFALSE (offscreen), disableHoles FXFALSE. */
int voodoo_cmdfifo_enable(struct voodoo_board *b)
{
    if (!b || !b->video_on || b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    if (b->fault) return b->fault;
    /* Prove the allocator's live page range before original unsigned
     * subtraction or any FIFO programming. The original maximum is 256 KiB. */
    uint32_t first = (rreg(b, VR_FBIINIT4) & VD_MEM_FIFO_ROW_BASE) >> VD_MEM_FIFO_ROW_BASE_SHIFT;
    if (first < voodoo_buffer_pages(b) || first >= b->mem_pages)
        return fail(b, -EINVAL_, "cmdfifo_extent");
    struct voodoo_init u = vinit_begin(b);
    unsigned long virtual_token = 0;
    uint32_t start = 0, size = 0;
    int ok = vinit_cvg_sst1InitCmdFifo(&u, &u, true, &virtual_token, &start, &size, NULL);
    if (!vinit_poll(&u)) return b->fault;
    if (!ok || b->fault) return b->fault ? b->fault : fail(b, -EIO_, "cmdfifo");
    b->fifo_start = start; b->fifo_size = size;
    return 0;
}
int voodoo_cmdfifo_disable(struct voodoo_board *b)
{
    if (!b || b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    if (b->fault) return b->fault;
    if (!b->cmdfifo && !(rreg(b, VR_FBIINIT7) & VD_EN_CMDFIFO)) return 0;
    struct voodoo_init u = vinit_begin(b);
    int ok = vinit_cvg_sst1InitCmdFifo(&u, &u, false, NULL, NULL, NULL, NULL);
    if (!vinit_poll(&u)) return b->fault;
    if (!ok || b->fault) return b->fault ? b->fault : fail(b, -EIO_, "cmdfifo_disable");
    b->lfb_locked = false;
    return 0;
}
/* sst1InitLfbLock + sst1InitLfbLockDirect (cvg util.c:820-861): idle, then
 * clear SST_EN_CMDFIFO_OFFSCREEN so LFB/texture stores bypass the FIFO. */
int voodoo_lfb_lock(struct voodoo_board *b)
{
    if (!b || b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    if (b->fault) return b->fault;
    struct voodoo_init u = vinit_begin(b);
    int ok = vinit_cvg_sst1InitLfbLock(&u, &u);
    if (!vinit_poll(&u)) return b->fault;
    return !ok && !b->fault ? fail(b, -EIO_, "lfb_lock") : b->fault;
}
/* sst1InitLfbUnlock + sst1InitLfbUnlockDirect (util.c:880-935): with the
 * lock set sst1InitIdle uses sst1InitPciFifoIdleLoop (free level 0x3f six
 * times); restore OFFSCREEN; idle again. */
int voodoo_lfb_unlock(struct voodoo_board *b)
{
    if (!b || b->chip != VOODOO_CVG) return -EOPNOTSUPP_;
    if (b->fault) return b->fault;
    struct voodoo_init u = vinit_begin(b);
    int ok = vinit_cvg_sst1InitLfbUnlock(&u, &u);
    if (!vinit_poll(&u)) return b->fault;
    return !ok && !b->fault ? fail(b, -EIO_, "lfb_unlock") : b->fault;
}
/* sst1InitVideoShutdown (cvg video.c:773-801), switchPassThruToVGA. */
int voodoo_video_close(struct voodoo_board *b)
{
    if (!b || !b->mapped) return -ENODEV_;
    if (b->chip == VOODOO_CVG) {
        struct voodoo_init u = vinit_begin(b);
        vinit_cvg_sst1InitVideoShutdown(&u, &u, true);
        if (!b->fault) b->vga = true;
    } else {
        /* fx-tdfxfin Part 13 (review r1 finding 15): Voodoo Graphics has
         * no video-only shutdown (initvg has no sst1InitVideoShutdown);
         * upstream closes through the original sst1InitShutdown
         * (sst1/init/initvg/sst1init.c:674-760): video reset and blank,
         * graphics reset, VGA pass-through, the 30 MHz low-power clock. A
         * missing optional 30 MHz INI entry fails only that last step, as
         * in voodoo_board_shutdown. */
        struct voodoo_init u = vinit_begin(b);
        const int ok = vinit_sst1_sst1InitShutdown(&u, &u);
        if (!ok && !b->fault && !u.shutdown_clock_missing) fail(b, -EIO_, "video_close");
        if (!b->fault) b->vga = true;
    }
    b->video_on = false;
    b->mode = 0;
    return b->fault;
}
/* sst1InitShutdown (cvg sst1init.c:857-986) for one board, then sstfb
 * sst_shutdown's final writes (sstfb.c:1265-1269): VCLK disable and
 * initEnable 0. The original routines request the 30 MHz low-power clock;
 * an absent optional INI entry never claims that programming occurred. */
int voodoo_board_shutdown(struct voodoo_board *b)
{
    if (!b || !b->mapped) return -ENODEV_;
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    struct voodoo_init u = vinit_begin(b);
    const int ok = VINIT_CALL(&u, sst1InitShutdown);
    bool handback = ok != 0;
    if (!ok && !b->fault && u.shutdown_clock_missing) {
        /* SST-1 returns false for a missing 30 MHz INI entry, where CVG
         * warns and continues. Preserve the existing platform's optional
         * low-power clock policy only after independent safe-state proof.
         * The original clock and shutdown return values stay unchanged. */
        uint32_t i0 = rreg(b, VR_FBIINIT0), i1 = rreg(b, VR_FBIINIT1), i2 = rreg(b, VR_FBIINIT2);
        bool safe = (i0 & VD_EN_VGA_PASSTHRU) == b->pass_enable &&
                    !(i0 & (VD_GRX_RESET | VD_PCI_FIFO_RESET)) &&
                    (i1 & (VD_VIDEO_RESET | VD_VIDEO_BLANK_EN)) == (VD_VIDEO_RESET | VD_VIDEO_BLANK_EN) &&
                    !(i2 & VD_EN_DRAM_REFRESH);
        if (safe && !voodoo_idle(b)) { handback = true; b->grx_done = false; }
    }
    if (!handback && !b->fault) fail(b, -EIO_, "shutdown");
    /* Linux sstfb's final platform handback. The binding releases BAR and
     * PCI ownership after the complete original shutdown has drained. */
    cfg(b, VD_PCI_VCLK_DISABLE, 0);
    cfg(b, VD_PCI_INIT_ENABLE, 0);
    b->video_on = false;
    b->mode = 0;
    b->mapped = false;
    b->vga = true;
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
