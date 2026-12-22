/* CiukiOS port boundary of the X.Org 3dfx DDX (xf86-video-tdfx 1.5.0).
 * Private kernel interface, not a userspace or SDK ABI.
 * SPDX-License-Identifier: MIT
 *
 * Everything that programs the chip is the upstream driver under
 * ../upstream/src (tdfx_driver.c through its generated view
 * gen/tdfx_driver.c, ../PATCHES.md) and the unmodified X server vgaHW module
 * of third_party/xorg-server-headers. The X server's role around the driver
 * is the shared xddx layer (src/kernel/drivers/video/xddx, xddx_port.h);
 * this file adds what is specific to the tdfx driver: its descriptor, its
 * limits, the video memory layout, the kept firmware scanout, the command
 * FIFO hand-over to the kernel's Mesa tdfx port and its state report. The
 * tdfx_port_* names are this driver's instance of the xddx interface.
 *
 * Resources the driver uses (TDFXPreInit, TDFXMapMem, tdfx_io.c, vgaHW):
 *  - PCI configuration dwords 10h, 14h, 2Ch, 40h, 48h (TDFXInitChips;
 *    config_read service). Configuration writes are refused (xddx.md);
 *  - the I/O register block, PCI BAR2 (256 ports, inl/outl, TDFXCountRam),
 *    and the VGA registers relocated into it (vgaHW PIOOffset = BAR2 - 300h);
 *  - a read of port 80h (FLUSH_WCB in TDFXMakeSpace, write-combining flush);
 *  - registers, PCI BAR0 (TDFXIOMAPSIZE = 32 MiB requested,
 *    XDDX_MAP_REGISTERS): I/O registers 0-FFh, command FIFO registers at
 *    80000h, 2D registers at 100000h; read and written through
 *    reg_read/reg_write only;
 *  - video memory, PCI BAR1 (FbMapSize = 2 x video RAM requested,
 *    XDDX_MAP_FRAMEBUFFER): the driver dereferences only the command FIFO
 *    and the 1 KiB cursor image, both at the top of video memory
 *    (tdfx_port_layout);
 *  - the A0000h window (vgaHWMapMem) on the VGA-enabled adapter. */
#ifndef CIUKI_TDFX_PORT_H
#define CIUKI_TDFX_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"

/* The CiukiOS video memory layout (PATCHES.md item 4): frame at 0, then the
 * memory the 3D owner may use, then the command FIFO (CMDFIFO_PAGES = 64
 * pages) and the cursor page at the top. */
#define TDFX_PORT_FIFO_BYTES (64u * 4096u)
#define TDFX_PORT_TOP_BYTES (TDFX_PORT_FIFO_BYTES + 4096u)
struct tdfx_layout {
    uint32_t fifo, cursor, top; /* card offsets; top = video RAM, page aligned */
};
/* Pure: the layout for `vram_bytes` of video memory. */
void tdfx_port_layout(uint32_t vram_bytes, struct tdfx_layout *);

struct tdfx_info {
    enum xddx_state state;
    uint16_t chipset;               /* PCI device id */
    int chip_type;                  /* pTDFX->ChipType */
    unsigned video_ram_kb;          /* TDFXCountRam */
    unsigned max_clock_khz;         /* MaxClocks[match_id] */
    unsigned width, height, refresh, bpp, depth, pitch_bytes, clock_khz;
    uint32_t fb_offset, cursor_offset, fifo_offset, fifo_size;
    bool primary;                   /* xf86IsPrimaryPci */
    bool accel;                     /* TDFXAccelInit registered XAA */
    bool hw_cursor;                 /* TDFXCursorInit */
    bool fifo_installed;            /* command FIFO 0 is the driver's (pTDFX->sync is TDFXSyncFifo) */
    bool scanout_kept;              /* tdfx_port_attach: the firmware's mode is kept */
    const char *keep_refusal;       /* why the firmware frame was refused, or NULL */
    unsigned kept_loads;            /* engine-only ModeInits while kept */
    unsigned engine_timeouts, retrace_timeouts, messages, config_writes;
    uint64_t fifo_releases, fifo_reclaims;
    uint32_t vidcfg, startaddr;     /* ModeReg: VIDPROCCFG, VIDDESKTOPSTARTADDR */
};
/* PciProbe(PROBE_DETECT) on the upstream tdfx_device_match table.
 * -ENODEV when the PCI id is not in it. The subsystem ids select the
 * board's maximum pixel clock (MaxClocks: Voodoo3 2000 / 3000). */
int tdfx_port_open(const struct xddx_pci *, uint16_t subvendor, uint16_t subdevice, const struct xddx_services *,
                   const struct xddx_option *, unsigned, struct xddx **);
void tdfx_port_info(const struct xddx *, struct tdfx_info *);
/* Read-only. 0 when the layout and mode are inside the limits TDFXPreInit
 * (xf86SetDepthBpp flags, xf86ValidateModes arguments, MaxClocks) and
 * TDFXValidMode set, the frame fits below the command FIFO, and a default
 * mode exists. The board-specific maximum clock is the conservative one of
 * the chip (Voodoo3 2000 / unknown board: 300 MHz). */
int tdfx_port_mode_valid(uint16_t device, const struct xddx_layout *, const struct xddx_mode *,
                         unsigned vram_kb);
/* Explicit mode change: the driver programs `mode` (ScreenInit, SwitchMode or
 * EnterVT as xddx_enter chooses). A screen entered by tdfx_port_attach is
 * closed first (its LeaveVT keeps the firmware's mode), so the new screen's
 * SavedReg is the firmware state and LeaveVT restores it. */
int tdfx_port_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
/* Firmware scanout kept (PATCHES.md item 5): PreInit and a fresh ScreenInit
 * at the firmware's geometry, but TDFXModeInit loads only the 2D engine
 * state and the cursor address, and no VGA, CRTC, PLL, DAC, screen size,
 * stride, start address or palette register is written. ScreenInit fails
 * (-EIO, keep_refusal) when the running display is not the validated frame
 * at offset 0. Any open screen is closed first. */
int tdfx_port_attach(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int tdfx_port_leave(struct xddx *);
int tdfx_port_close(struct xddx *);
void tdfx_port_destroy(struct xddx *);
const char *tdfx_port_fault(const struct xddx *);
void tdfx_port_fault_clear(struct xddx *);
int tdfx_port_sync(struct xddx *);
int tdfx_port_resident_rows(struct xddx *,unsigned rows);
int tdfx_port_adjust_frame(struct xddx *,unsigned row);
int tdfx_port_wait_vblank(struct xddx *);
int tdfx_port_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int tdfx_port_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int tdfx_port_pattern(struct xddx *, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
int tdfx_port_expand(struct xddx *, int x, int y, int w, int h, const uint8_t *bits, unsigned stride,
                     uint32_t fg, uint32_t bg);
int tdfx_port_cursor_image(struct xddx *, const uint8_t source[64 * 8], const uint8_t mask[64 * 8]);
int tdfx_port_cursor_colors(struct xddx *, uint32_t bg, uint32_t fg);
int tdfx_port_cursor_move(struct xddx *, int x, int y);
int tdfx_port_cursor_show(struct xddx *, bool);
int tdfx_port_dpms(struct xddx *, int mode);
int tdfx_port_blank(struct xddx *, bool);
int tdfx_port_palette(struct xddx *, unsigned first, unsigned count, const uint8_t *rgb);
/* Command FIFO hand-over to the kernel's Mesa tdfx port, the X server's role
 * around a DRI client (upstream LeaveVT/EnterVT FIFO steps): release runs
 * the driver's sync (TDFXSyncFifo) and TDFXShutdownFifo, after which the
 * chip takes direct register writes only and no 2D request may run; reclaim
 * runs TDFXInitFifo (InstallFifo and its NOPs). Both are no-ops in the state
 * they establish. -ETIMEDOUT: the engine did not drain (fault latched). */
int tdfx_port_fifo_release(struct xddx *);
int tdfx_port_fifo_reclaim(struct xddx *);
/* Original ResetFifo, without a mode change. The caller must hold the
 * presenter and invalidate every 3D context before reusing its memory.
 * Failed reset retains leases and the fault; no in-flight draw is replayed. */
int tdfx_port_reset_fifo(struct xddx *);
/* A FIFO borrower must preserve the desktop context before it can change
 * destinations, clips or the Y origin. Private, presenter-owned checkpoint. */
struct tdfx_engine_context {
    uint32_t misc0;
    uint32_t registers[26];
};
int tdfx_port_engine_context(struct xddx *, struct tdfx_engine_context *);
int tdfx_port_reset_fifo_to(struct xddx *, const struct tdfx_engine_context *);
#endif
