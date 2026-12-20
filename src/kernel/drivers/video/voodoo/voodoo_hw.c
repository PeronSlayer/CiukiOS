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
static void setbits(struct voodoo_board *b, uint32_t i, uint32_t v) { wreg(b, i, rreg(b, i) | v); }
static void clrbits(struct voodoo_board *b, uint32_t i, uint32_t v) { wreg(b, i, rreg(b, i) & ~v); }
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
    if (offset != VD_PCI_INIT_ENABLE || (value & ~VD_INIT_ENABLE_OWNED)) return -EINVAL_;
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
/* Original complete per-chip indexed DAC, PLL and video-mode routines.
 * Clocks are the original search's host-verified integer outputs above. */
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
static int set_vid_mode(struct voodoo_board *b, bool video16)
{
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitSetVidMode, video16);
    return !ok && !b->fault ? fail(b, -EIO_, "video_mode") : b->fault;
}

/* Complete original per-chip TMU reset and its CVG FBI-reset callee. */
static int reset_tmus(struct voodoo_board *b)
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
static int set_grx_clock(struct voodoo_board *b, uint32_t mhz)
{
    struct voodoo_init u = vinit_begin(b);
    struct voodoo_init_clock clock;
    int ok = vinit_clock(&u, vinit_mhz(&u, mhz), &clock) && VINIT_CALL(&u, sst1InitSetGrxClk, &clock);
    return !ok && !b->fault ? fail(b, -EIO_, "grx_clock") : b->fault;
}

/* sst1InitSetResolution: cvg video.c:835-864, sst1 initvg video.c:1021-1041. */
static void set_resolution(struct voodoo_board *b, const struct voodoo_mode *m, bool banked)
{
    struct voodoo_init_timing timing = {m->mem_offset, m->tiles_in_x, m->tiles_in_x >> 1};
    struct voodoo_init u = vinit_begin(b);
    VINIT_CALL(&u, sst1InitSetResolution, &timing, banked);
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
    b->tmu_revision = 0xdead;
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitRegisters);
    if (!ok && !b->fault) fail(b, -EIO_, "register_init");
    if (!b->fault && (!b->fbi_mem_mb || b->tmus < 1 || b->tmus > 2 || b->sli_detected))
        fail(b, -EOPNOTSUPP_, "topology");
    if (b->fault) { voodoo_exit(b, b->reason); return b->fault; }
    b->mapped = true;
    return 0;
}

/* sst1InitCalcGrxClk: cvg dac.c:473-506, initvg dac.c (board straps). */
static uint32_t calc_grx_mhz(struct voodoo_board *b)
{
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitCalcGrxClk);
    if (!ok && !b->fault) fail(b, -EIO_, "grx_clock_calc");
    return b->grx_mhz;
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
static int set_clk_delays(struct voodoo_board *b)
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
static void clear_swap_pending(struct voodoo_board *b)
{
    struct voodoo_init u = vinit_begin(b);
    VINIT_CALL(&u, sst1InitClearSwapPending);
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
    struct voodoo_init u = vinit_begin(b);
    int ok = VINIT_CALL(&u, sst1InitSetVidClk, khz);
    return !ok && !b->fault ? fail(b, -EIO_, "video_clock") : b->fault;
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
    if (cvg) {
        struct voodoo_init u = vinit_begin(b);
        int ok = vinit_cvg_sst1InitAllocBuffers(&u, &u, ncol, naux);
        if (!ok && !b->fault) fail(b, -EINVAL_, "buffer_allocation");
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
        wreg(b, VR_FBIINIT1, (rreg(b, VR_FBIINIT1) & ~(VD_VIDEO_DATA_OE_EN | VD_VIDEO_DCLK_OE_EN | VD_VIDEO_HVSYNC_OE_EN)) |
             VD_VIDEO_BLANK_EN);
        (void)status(b);
        voodoo_relay(b, true);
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
