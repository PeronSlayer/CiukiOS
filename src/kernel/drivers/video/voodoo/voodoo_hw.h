/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: hardware sequences of the kernel owner of a 3dfx Voodoo
 * Graphics (121a:0001) or Voodoo2 (121a:0002) add-in board. Each routine's
 * comment identifies its original source (docs/design/f7-family-3dfx-voodoo.md,
 * "fx-voodoo12 contract"):
 * Glide3x cvg/init and sst1/init/initvg (register sequences, detection,
 * video buffers, relay, command FIFO, shutdown) and Linux v6.1
 * drivers/video/fbdev/sstfb.c (DAC detection and PLL programming in integer
 * arithmetic, PCI initEnable/VCLK writes). Original PLL/gamma arithmetic
 * uses the existing integer-only soft-float/newlib implementation, privately
 * linked into VOODOO.CKM; no kernel FPU/SIMD instructions.
 *
 * Differences from upstream, all of them bounds: every busy-wait has a
 * clock deadline and a read cap (upstream loops forever); a failed wait
 * marks the board faulted and later calls only perform the relay-safe
 * exit; settings come from copied original INI/video arguments, with no
 * process environment access. Original paired SLI executes only after the
 * binding reserves both PCI/BAR domains. Built-in DAC detection and custom INI clock/mode
 * transactions, rendering defaults, idle/reset, resolution, gamma tables,
 * FIFO/LFB/relay and Voodoo2 silicon/delay/monitor routines now execute
 * complete original source through checked kernel callbacks. Register
 * bring-up, information/memory sizing, clock wrappers and shutdown also
 * execute complete original functions, including full video setup/timing
 * selection, original runtime PLL searches and gamma entry points. The
 * private generator records the complete inventory and adaptations.
 * Pure with respect to the kernel: all hardware access goes through
 * struct voodoo_io, so the host tests drive the same code on a chip model. */
#ifndef CIUKI_VOODOO_HW_H
#define CIUKI_VOODOO_HW_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../../../../../third_party/glide3x/ciuki/ini.h"
/* Kernel namespace: client and kernel copies can coexist in host fixtures. */
int voodoo_ini_parse(const struct cg_ini_memory *, int, const char *, size_t, struct cg_ini **);
void voodoo_ini_destroy(struct cg_ini *);
int voodoo_ini_has_dac(const struct cg_ini *);
int voodoo_ini_hardware_detect(struct cg_ini *, const struct cg_ini_hardware *);
int voodoo_ini_hardware_default_detect(int, const struct cg_ini_hardware *, unsigned *);
int voodoo_ini_hardware_run(struct cg_ini *, const struct cg_ini_hardware *, enum cg_ini_program,
                            unsigned, unsigned, unsigned, unsigned);

struct voodoo_io {
    void *ctx;
    uint32_t (*cfg_read)(void *, uint32_t offset);            /* PCI configuration dword */
    void (*cfg_write)(void *, uint32_t offset, uint32_t value);
    uint32_t (*read)(void *, uint32_t offset);                 /* BAR0 byte offset, 32 bits */
    void (*write)(void *, uint32_t offset, uint32_t value);
    void (*write16)(void *, uint32_t offset, uint32_t value);  /* LFB 16-bit store */
    uint64_t (*now)(void *);                                   /* microseconds, monotonic */
    void (*delay)(void *, uint32_t us);
    /* fx-tdfxfin Part 11: one CPU bus operand on the LFB aperture (BAR0
     * byte offset in [4 MiB, 8 MiB)): 1, 2 or 4 bytes at any byte offset,
     * issued as one volatile access of that width at that address, so the
     * processor repeats the application's own bus cycles and byte enables.
     * store: writes value and returns 0; otherwise returns the load. */
    uint32_t (*lfb)(void *, uint32_t offset, uint32_t bytes, uint32_t store, uint32_t value);
};

enum voodoo_chip { VOODOO_NONE, VOODOO_SST1, VOODOO_CVG };
enum voodoo_dac { VOODOO_DAC_NONE, VOODOO_DAC_ICS, VOODOO_DAC_ATT, VOODOO_DAC_TI, VOODOO_DAC_INI };

/* One sst1VideoTimingStruct entry (cvg/init/sst1init.h, sst1/init/sst1init.h),
 * clocks in kHz. SST-1 stores tilesInX/2 and per-memory-size FIFO entries. */
struct voodoo_mode {
    uint16_t hsync_on, hsync_off, vsync_on, vsync_off, hback, vback, width, height, refresh;
    uint16_t misc, mem_offset, tiles_in_x, vfifo;
    uint16_t memfifo[3];            /* SST-1: entries for 1, 2, 4 MiB (0: unsupported) */
    uint8_t ok16, ok24;
    uint32_t clk16_khz, clk24_khz;
    uint16_t source_line;           /* line of the entry in the upstream header */
};
const struct voodoo_mode *voodoo_find_mode(enum voodoo_chip, uint32_t width, uint32_t height, uint32_t refresh);

/* One PLL setting as Glide's sst1InitComputeClkParams computes it
 * (voodoo_clocks.inc): M, N, P and the AT&T/TI loop-filter fields L, IB. */
struct voodoo_clk { uint32_t khz; uint8_t m, n, p, l, ib; };
struct voodoo_pll { uint32_t m, n, p, l, ib, khz; };
/* Glide's parameters for `khz` on this chip and DAC (the TI search on a
 * Voodoo2 with a TI DAC, the AT&T search otherwise); NULL for a clock the
 * init library never requests. */
const struct voodoo_clk *voodoo_clock_params(enum voodoo_chip, enum voodoo_dac, uint32_t khz);

#define VOODOO_WAIT_US 200000u      /* one idle wait (upstream: unbounded) */
#define VOODOO_READ_CAP 4000000u    /* status reads per wait if the clock stops */

/* Private representation of both original timing types. Copied before
 * override processing; paired setup compares the original timing identity. */
struct voodoo_init_timing {
    uint32_t memOffset, tilesInX, tilesInX_Over2;
    uint32_t hSyncOn, hSyncOff, vSyncOn, vSyncOff, hBackPorch, vBackPorch;
    uint32_t xDimension, yDimension, refreshRate, miscCtrl, vFifoThreshold;
    uint32_t memFifoEntries_1MB, memFifoEntries_2MB, memFifoEntries_4MB;
    int video16BPPIsOK, video24BPPIsOK;
    float clkFreq16bpp, clkFreq24bpp;
};
struct voodoo_board {
    struct voodoo_io io;
    struct cg_ini *ini;             /* owned by the detection/session caller */
    const struct cm_voodoo_video *video; /* owner's retained copied settings */
    uint16_t device;
    uint8_t revision;
    enum voodoo_chip chip;
    enum voodoo_dac dac;
    /* sst1DeviceInfoStruct fields the owner keeps */
    uint32_t fbi_mem_mb, fbi_config, board_id, tmus, tmu_mem_mb[3], tmu_config, tmu_revision, tmu_fab[3];
    uint32_t tmu_init0[3], tmu_init1[3];
    uint32_t fbi_mem_speed, sli_detected, sli_paired;
    uint32_t original_dac, tmu_clock_fixed, tmu_mem_speed;
    bool sli_checked;
    /* A peer is supplied only by an owner holding both complete BAR/PCI
     * domains, including the SST-1 shared decode after BAR relocation. */
    struct voodoo_board *peer;
    uint32_t phys_addr;
    bool sli_enabled, master_pci_owner;
    struct voodoo_init_timing init_video;
    const struct voodoo_init_timing *init_timing;
    uint32_t pass_enable, pass_disable;      /* vgaPassthruEnable / vgaPassthruDisable */
    uint32_t fbi_init6;                      /* write-only shadow (sst1CurrentBoard->fbiInit6) */
    uint32_t grx_mhz;
    uint32_t tmu_grx_mhz;
    bool grx_done;
    /* session video (sst1InitVideoBuffers) */
    const struct voodoo_mode *mode;
    struct voodoo_mode active_mode;
    uint32_t video_width, video_height, video_refresh, video_memoffset, video_tiles;
    uint32_t memory_fifo, triple_buffer, init_gamma_done;
    double gamma_values[3], user_gamma[3];
    bool gamma_called[2], gamma_override[3];
    bool gamma_client_called;
    uint32_t ncol, naux, mem_pages;
    uint32_t buffer_capacity;       /* allocated slots before the memory/command FIFO */
    bool video16, video_on;
    uint32_t memfifo_status_lwm;
    /* command FIFO (V2, sst1InitCmdFifo) */
    bool cmdfifo, lfb_locked;
    uint32_t fifo_start, fifo_size;
    /* relay: true while the pass-through cable shows the primary adapter */
    bool vga;
    bool mapped;                             /* board brought up (sst1InitRegisters done) */
    int fault;
    const char *reason;
    uint32_t init_enable;                    /* last value written to initEnable */
    struct voodoo_pll grx_pll, vid_pll;
    uint64_t status_reads;
    int16_t rb_tbl[0x1000], g_tbl[0x1000];   /* info.c initSumTables */
    /* round 2: silicon process (fbiNandTree/fbiNorTree), final clock delays,
     * monitor sense (monitorDetected: -1 not measured), the last gamma
     * table (fbiInitGammaDone), texture clears done */
    uint32_t nand_tree, nor_tree, ft_clkdel, tf_clkdel[3];
    int monitor;
    bool gamma_set;
    bool init_gamma_called;        /* original SST-1 gamma-table clock state */
    uint8_t gamma[3][32];
    uint32_t texture_cleared;
};

/* Identity: 121a:0001 SST-1, 121a:0002 CVG; anything else VOODOO_NONE. */
enum voodoo_chip voodoo_chip_of(uint16_t vendor, uint16_t device);

/* sst1InitMapBoard defaults + sst1InitRegisters + sst1InitFillDeviceInfo:
 * reset, init registers, DAC detection, 16 MHz graphics clock, memory and
 * TMU detection by the init library's own rendering method. 0 or -errno;
 * on failure the relay is returned to VGA (voodoo_exit). */
int voodoo_board_init(struct voodoo_board *, const struct voodoo_io *, uint16_t device, uint8_t revision);
int voodoo_board_init_ini(struct voodoo_board *, const struct voodoo_io *, uint16_t device, uint8_t revision,
                          struct cg_ini *);
int voodoo_board_init_configured(struct voodoo_board *, const struct voodoo_io *, uint16_t device, uint8_t revision,
                                 struct cg_ini *, const struct cm_voodoo_video *);
/* Both complete reserved BARs, same chip type. The original routines see
 * the peer and real count from their first detection access onwards. */
int voodoo_boards_init(struct voodoo_board *master, struct voodoo_board *slave, const struct voodoo_io io[2],
                       uint16_t device, const uint8_t revision[2], const uint32_t phys[2],
                       struct cg_ini *const ini[2], const struct cm_voodoo_video *);
/* sst1InitVideoBuffers (switchPassThru FXFALSE): mode, buffers, memory FIFO,
 * graphics and video clocks, DAC mode, video unit, memory clear. The relay
 * stays where it is; voodoo_relay() moves it. ncol 2..3, naux 0..1. */
int voodoo_video_open(struct voodoo_board *, uint32_t width, uint32_t height, uint32_t refresh, uint32_t ncol,
                      uint32_t naux);
struct cm_voodoo_video;
/* Validated, exclusively owned OPEN_VIDEO copy. The complete original
 * caller receives its raw mode ordinals and optional mutable timing. */
int voodoo_video_open_request(struct voodoo_board *, const struct cm_voodoo_video *);
/* CVG's original selector does not allocate storage or move the FIFO.
 * It may select any layout fitting the buffers already owned by OPEN. */
int voodoo_alloc_buffers(struct voodoo_board *, uint32_t ncol, uint32_t naux);
/* Paired initialization on two separately owned PCI/BAR domains. The
 * binding must supply reciprocal peer records and their reserved physical
 * bases (SST-1 callbacks must honor the shared decode after relocation).
 * Both selected original timing identities must be retained for setup.
 * A failure latches both participants; the caller retains their resources
 * and performs the separate relay-safe exit. These methods grant no lease. */
int voodoo_sli_setup(struct voodoo_board *master, struct voodoo_board *slave);
int voodoo_sli_shutdown(struct voodoo_board *master);
int voodoo_sli_pci_owner(struct voodoo_board *master, bool slave_owns_pci);
/* sst1InitMonitorDetect (Voodoo2, after the relay went to the board):
 * sets board->monitor 0/1; Voodoo Graphics has no such routine (0). */
int voodoo_monitor_detect(struct voodoo_board *);
/* Round 2 point 7: zero every TMU's texture memory (session open, before
 * the command FIFO is enabled). */
int voodoo_clear_texture_memory(struct voodoo_board *);
/* sst1InitVgaPassCtrl: vga true gives the monitor to the primary adapter. */
int voodoo_relay(struct voodoo_board *, bool vga);
/* Caller-computed control points use the original GammaTable entry.
 * Three NULL tables call original GammaRGB(1,1,1), including its per-chip
 * initialization/INI behavior. */
int voodoo_gamma(struct voodoo_board *, const uint8_t *red, const uint8_t *green, const uint8_t *blue);
/* Original scalar/RGB entry with resolved copied gamma settings (R/G/B/all).
 * A NULL settings array selects the board's original INI fallback. */
int voodoo_gamma_value(struct voodoo_board *, bool rgb, const double values[3], const char *const settings[4]);
/* sst1InitCmdFifo / sst1InitCmdFifoDirect (V2): memory command FIFO after
 * the session's buffers, executed offscreen, holes enabled. */
int voodoo_cmdfifo_enable(struct voodoo_board *);
int voodoo_cmdfifo_disable(struct voodoo_board *);
/* sst1InitLfbLock / sst1InitLfbUnlock (V2 with the command FIFO on): LFB and
 * texture stores go direct between the pair; no register store may be made
 * inside it. The caller has drained the ring before the lock. */
int voodoo_lfb_lock(struct voodoo_board *);
int voodoo_lfb_unlock(struct voodoo_board *);
/* sst1InitVideoShutdown(switchPassThruToVGA = FXTRUE). */
int voodoo_video_close(struct voodoo_board *);
/* sst1InitShutdown + sstfb sst_shutdown's final VCLK/initEnable writes.
 * Round 5 (point 1): run at the end of every program's use of the board
 * (voodoo_owner.c shut_down), as grSstWinClose and grGlideShutdown run it. */
int voodoo_board_shutdown(struct voodoo_board *);
/* Relay-safe exit after a fault: initEnable INITWR, VGA pass-through, video
 * blank, no idle wait (works with a hung engine). */
void voodoo_exit(struct voodoo_board *, const char *reason);
/* sst1InitIdle: NOP then three not-busy reads in a row (bounded). */
int voodoo_idle(struct voodoo_board *);
/* Free PCI FIFO entries (status & 0x3f), for the stream replayer. */
uint32_t voodoo_fifo_free(struct voodoo_board *);

/* Card memory layout of the open session, for the verifier: buffers of
 * mode->mem_offset 4 KiB pages each, colour buffers first, then aux, then
 * the memory FIFO / command FIFO pages. */
static inline uint32_t voodoo_buffer_pages(const struct voodoo_board *b)
{
    return b->mode ? (b->ncol + b->naux) * b->mode->mem_offset : 0;
}
#endif
