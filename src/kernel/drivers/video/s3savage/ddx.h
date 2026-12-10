/* Private kernel port boundary, not a userspace or SDK ABI.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_SAVAGE_DDX_H
#define CIUKI_SAVAGE_DDX_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct savage_ddx;
#include "../xddx/include/services.h"
#define savage_ddx_mode xddx_crtc_mode
#define savage_ddx_vga xddx_vga
#define savage_ddx_int10 xddx_int10
#define savage_ddx_services xddx_services
#define SAVAGE_DDX_MAX_BIOS_MODES 64u
#define SAVAGE_DDX_MAX_REFRESH 16u
struct savage_ddx_bios_mode {
    uint16_t width, height, number;
    uint8_t count, refresh[SAVAGE_DDX_MAX_REFRESH];
};
/* vram: the videoRambytes the layout was computed over (the DDX config's
 * vram_bytes; above the firmware total only when the COB lies there). */
struct savage_ddx_layout { uint32_t cob,cob_bytes,cob_index,cursor,usable,threshold_lo,threshold_hi,vram; };
int savage_ddx_layout(uint16_t device,uint32_t vram,bool disable_cob,struct savage_ddx_layout *);
/* fx-savagecob: installed memory as upstream PreInit probes it (CR36
 * CONFG_REG1, CR68 for the Savage4 4x2Mx32 case), 0 when unknown. */
uint32_t savage_ddx_installed_vram(uint16_t device,uint8_t cr36,uint8_t cr68);
/* fx-savagecob: the upstream default layout (DisableCOB off) over the
 * installed memory, the firmware total when the probe disagrees. Savage4-
 * class parts fall back to DisableCOB only when no COB fits; Savage3D/MX
 * and Savage2000 require one (error). The cursor and usable framebuffer
 * never leave the firmware-reported memory. */
int savage_ddx_cob_plan(uint16_t device,uint32_t firmware_vram,uint32_t installed_vram,struct savage_ddx_layout *);
struct savage_ddx_config {
    uint16_t vendor, device;
    uint64_t bar[3];
    uint32_t bar_bytes[3], vram_bytes;
    /* Reserved by the existing owner; the DDX must not allocate over these. */
    uint32_t usable_fb_bytes, cob_offset, cob_index;
    uint32_t bci_threshold_lo, bci_threshold_hi;
    uint32_t cursor_offset; /* A separate reserved 4 KiB cursor area. */
    bool disable_cob, disable_tile, crt_only, force_init;
    /* fx-q3cpu round 5: the DRI shadow status page (savage_dri.c 649-686):
     * ShadowStatus with ShadowPhysical = its bus address, so the upstream
     * SavageInitialize2DEngine programs MM48C0C (savage_accel.c 173-182).
     * ShadowVirtual stays NULL: the DDX's own 2D waits keep the MMIO status
     * (see savage_ddx_shadow_status). */
    bool shadow_status;
    uint32_t shadow_physical;
    /* fx-q3cpu round 7: X's Option "ShadowStatus" "on" (ConfigShadowStatus,
     * savage_driver.c 1363-1371): without DRI, SavageInitShadowStatus
     * (3192-3219) puts the status area in the last 32 bytes of the 4 KiB
     * cursor area (FbRegion.base + CursorKByte*1024 + 4096 - 32) and
     * SavageInitialize2DEngine programs MM48C0C with it. Needs
     * cursor_offset; the area's words are read through the services'
     * status_read (savage_ddx_shadow_waits). shadow_status above (the DRI
     * page) takes precedence while it is set, as SAVAGEDRIScreenInit
     * replaces the area (savage_dri.c 658-686). */
    bool shadow_area;
    bool use_bios; /* Upstream default is true; no table disables it. */
    bool tv_on, pal, dvi;
    bool primary, secondary;
    unsigned lcd_clock_khz;
    const uint8_t *edid;
    const struct xddx_option *options;
    unsigned option_count;
    const uint16_t *bios_mode_ids;
    unsigned bios_mode_id_count;
    const struct savage_ddx_bios_mode *bios_modes;
    unsigned bios_mode_count;
    /* fx-hlshell: bios_modes is the catalogue SavageGetBIOSModes built for
     * this depth (8, 15, 16 or 32) over the same 4F00h mode list in an
     * earlier transaction of this boot (savage_ddx_catalogue), not a fixed
     * table. 0: a fixed table (the earlier behaviour). Upstream X builds the
     * catalogue once, at PreInit (savage_driver.c SavagePreInit ->
     * SavageGetBIOSModes), and every later SwitchMode/EnterVT reuses it. */
    unsigned bios_modes_depth;
};
enum savage_ddx_state {
    SAVAGE_DDX_NEW, SAVAGE_DDX_READY, SAVAGE_DDX_ACTIVE,
    SAVAGE_DDX_AWAY, SAVAGE_DDX_FAULT, SAVAGE_DDX_CLOSED
};
size_t savage_ddx_context_bytes(void);
size_t savage_ddx_context_align(void);
int savage_ddx_open(void *storage, size_t bytes, const struct savage_ddx_config *,
                    const struct savage_ddx_services *, struct savage_ddx **);
/* ScreenInit hardware lifetime: map, save, ModeInit. The native display
 * service owns screen/visual registration; the existing Mesa owner owns DRI. */
/* Attach acceleration to an already programmed scanout; runs the upstream
 * ScreenInit engine/GBD portion, preserving the firmware display mode. */
int savage_ddx_attach(struct savage_ddx *, const struct savage_ddx_mode *, unsigned bpp, unsigned pitch);
/* fx-modeset round 2: the same attach with upstream EnterVT's engine reset
 * (SavageGEReset) after the snapshot and before the 2D engine set-up, for an
 * engine whose last restore did not complete (owner.c handover_reset_owed). */
int savage_ddx_attach_reset(struct savage_ddx *, const struct savage_ddx_mode *, unsigned bpp, unsigned pitch);
/* `bpp` of these entries: 8, 16, 32, or 15 for depth 15 (RGB 5-5-5 at 16 bits per pixel, fx-gpuhist round 27). */
int savage_ddx_screen_init(struct savage_ddx *, const struct savage_ddx_mode *, unsigned bpp);
int savage_ddx_valid_mode(struct savage_ddx *, const struct savage_ddx_mode *, unsigned bpp);
int savage_ddx_switch_mode(struct savage_ddx *, const struct savage_ddx_mode *, unsigned bpp);
int savage_ddx_leave_vt(struct savage_ddx *);
int savage_ddx_enter_vt(struct savage_ddx *);
/* Release mappings after an accepted scanout handoff, preserving the mode. */
int savage_ddx_commit(struct savage_ddx *);
int savage_ddx_close(struct savage_ddx *);
enum savage_ddx_state savage_ddx_state(const struct savage_ddx *);
/* Output of upstream SetGBD, not a second stride calculator. */
uint32_t savage_ddx_pitch(const struct savage_ddx *);
bool savage_ddx_tiled(const struct savage_ddx *);
/* fx-biosfast round 2: the bytes a frame of this mode will cover at the
 * pitch upstream SavageSetGBD will program (lDelta rounding, 16-row tiles
 * when tiled); `bpp` as savage_ddx_screen_init takes it. 0 for no DDX or an
 * invalid mode. Only for sizing a clear before the mode set: the live pitch
 * stays savage_ddx_pitch. */
uint32_t savage_ddx_frame_bytes(const struct savage_ddx *, unsigned width, unsigned height, unsigned bpp);
int savage_ddx_panel(const struct savage_ddx *, unsigned *width, unsigned *height);
/* fx-hlshell: the active flat panel of a mobile chip (Savage/MX, IX,
 * SuperSavage: S3_SAVAGE_MOBILE_SERIES) as SavageGetPanelInfo found it;
 * -ENODEV (-19) for a CRT, a TV, a DFP or another family. */
int savage_ddx_panel_active(const struct savage_ddx *, unsigned *width, unsigned *height);
/* fx-hlshell round 2 (H1): SR54-SR57 as SavageSave captured them at
 * ScreenInit/EnterVT (psav->SavedReg.SR54[0..3]: the desktop's values, the
 * ones upstream LeaveVT writes back through SavageWriteMode's register
 * branch); -ENODEV without a complete snapshot or on another family. */
int savage_ddx_saved_panel(const struct savage_ddx *, uint8_t out[4]);
/* fx-hlshell: the BIOS catalogue in use (the depth it was built for and up
 * to `capacity` entries); the count, 0 when none was enumerated. */
unsigned savage_ddx_catalogue(const struct savage_ddx *, unsigned *depth, struct savage_ddx_bios_mode *out,
                              unsigned capacity);
/* Copy/invert ROPs are X11 GXcopy=3 and GXinvert=10. Full plane masks only. */
int savage_ddx_fill(struct savage_ddx *, int x, int y, int w, int h, uint32_t color, bool invert);
int savage_ddx_copy(struct savage_ddx *, int sx, int sy, int dx, int dy, int w, int h, int key);
int savage_ddx_pattern(struct savage_ddx *, int x, int y, int w, int h,
                       uint32_t low, uint32_t high, uint32_t foreground, int background);
int savage_ddx_mono(struct savage_ddx *, int x, int y, int w, int h,
                    const void *, size_t bytes, unsigned pitch, uint32_t foreground, int background);
/* fx-deskaccel round 5: XAA ScanlineCPUToScreenColorExpandFill. Rows of
 * `pitch` bytes, MSB-first bits from bit `bit` of each row (CIUKI_CMD_MONO);
 * background -1 is transparent. */
int savage_ddx_color_expand(struct savage_ddx *, int x, int y, int w, int h, const void *, size_t bytes,
                            unsigned pitch, unsigned bit, uint32_t foreground, int background);
int savage_ddx_upload(struct savage_ddx *, int x, int y, int w, int h,
                      const void *, size_t bytes, unsigned pitch);
int savage_ddx_set_rows(struct savage_ddx *, unsigned);
uint32_t savage_ddx_descriptor(const struct savage_ddx *);
int savage_ddx_sync(struct savage_ddx *);
/* fx-deskaccel: SavageEXAInit over the attached engine (EXAendfb = endfb);
 * afterwards fill/copy/upload/sync use the registered EXA hooks. */
int savage_ddx_exa_init(struct savage_ddx *, uint32_t endfb);
struct savage_ddx_exa_info {
    uint32_t offscreen_base, memory_size;
    unsigned flags, pitch_align, offset_align, max_x, max_y;
    bool download, upload;
};
bool savage_ddx_exa(const struct savage_ddx *, struct savage_ddx_exa_info *);
/* fx-deskaccel: upstream VerticalRetraceWait (savage_regs.h). */
int savage_ddx_wait_vblank(struct savage_ddx *);
/* fx-wormsflick round 2: VerticalRetraceWait's reads with the outcome
 * checked: 0 only when the start of a retrace was observed; the CRTC
 * stopped (CR17 bit 7 clear: upstream does not wait) or a loop out of its
 * 0x10000 reads are reported, not faults; transport errors as usual. */
#define SAVAGE_DDX_RETRACE_OFF (-19)     /* -ENODEV */
#define SAVAGE_DDX_RETRACE_TIMEOUT (-62) /* -ETIME: the loop's own bound, not a
                                          * platform checkpoint's -ETIMEDOUT fault */
int savage_ddx_wait_retrace(struct savage_ddx *);
/* fx-deskaccel round 3: show the page at `row` (multiple of 32): engine
 * idle, upstream SavageAdjustFrame(0, row), then (wait) VerticalRetraceWait. */
int savage_ddx_flip(struct savage_ddx *, uint32_t row, bool wait);
/* fx-hlblack, diagnostic only: the primary stream's two frame-buffer address
 * registers (MM81C0, MM81C4) as the chip returns them after a flip. Two
 * reads, no write, no engine access; a read error is returned and never
 * faults the DDX. */
int savage_ddx_scanout_read(struct savage_ddx *, uint32_t address[2]);
/* The display start back at row 0 (SavageAdjustFrame only: no engine access),
 * for a quarantine or a stop; nothing when the registers are not mapped. */
void savage_ddx_scanout_home(struct savage_ddx *);
/* Upstream engine reset only; does not clear a failed mode transaction. */
int savage_ddx_reset(struct savage_ddx *);
int savage_ddx_cursor_image(struct savage_ddx *, const uint8_t image[1024], uint32_t fg, uint32_t bg);
int savage_ddx_cursor_move(struct savage_ddx *, int x, int y);
void savage_ddx_cursor_convert(const uint32_t mask[32],const uint32_t bits[32],uint8_t image[1024]);
int savage_ddx_cursor_quiesce(struct savage_ddx *);
int savage_ddx_cursor_visible(struct savage_ddx *);
/* fx-gamecursor2: the cursor colour stack takes RGB888 at every depth
 * (savage_cursor.c HARDWARE_CURSOR_TRUECOLOR_AT_8BPP: every chip but the
 * Savage4, "With the streams engine on HW Cursor seems to be 24bpp ALWAYS");
 * false: at 8 bpp it takes a palette index. */
bool savage_ddx_cursor_truecolor(const struct savage_ddx *);
int savage_ddx_cursor_show(struct savage_ddx *, bool);
int savage_ddx_dac_bits(struct savage_ddx *);
int savage_ddx_palette(struct savage_ddx *,unsigned first,unsigned count,const uint8_t *bgr0);
int savage_ddx_sr1b(struct savage_ddx *); /* fx-d3dsav round 2 */
int savage_ddx_dpms(struct savage_ddx *, unsigned mode);
/* DRI1 uses the existing authenticated Mesa/DRM owner, never raw X clients. */
struct savage_ddx_dri {
    uint32_t width,height,bpp,pitch,front,back,depth,heap_first,heap_bytes,context;
};
int savage_ddx_dri_resume(struct savage_ddx *,const struct savage_ddx_dri *);
/* fx-q3cpu round 5: turn the shadow status page on (bus address physical)
 * or off on an attached engine: ShadowStatus/ShadowPhysical as
 * SAVAGEDRIScreenInit leaves them (savage_dri.c 649-686), then the
 * upstream SavageInitialize2DEngine and SavageSetGBD, the pair X reruns
 * when the shadow setting changes after ScreenInit (savage_driver.c
 * 3483-3486). Caller proves the engine idle first. */
int savage_ddx_shadow_status(struct savage_ddx *,bool on,uint32_t physical);
/* fx-q3cpu round 7. Off (on=false) now is X's sequence after the DRI page
 * goes away: SAVAGEDRICloseScreen clears ShadowVirtual/ShadowPhysical
 * (savage_dri.c 1317-1319), then "Resetting ShadowStatus":
 * SavageInitShadowStatus and SavageInitialize2DEngine (savage_driver.c
 * 3483-3486, 3985-3988), so with shadow_area (ConfigShadowStatus) the
 * frame-buffer status area is programmed again.
 * savage_ddx_shadow_config: ConfigShadowStatus for the rest of the
 * session; with no DRI page programmed it reruns SavageInitShadowStatus,
 * SavageInitialize2DEngine and SavageSetGBD (the owner's refusal of the
 * area: upstream's off program). Caller proves the engine idle first.
 * savage_ddx_shadow_area: whether MM48C0C carries the frame-buffer area
 * now (its bus address in *physical). */
int savage_ddx_shadow_config(struct savage_ddx *,bool on);
bool savage_ddx_shadow_area(const struct savage_ddx *,uint32_t *physical);
/* fx-q3cpu round 7: the DDX's 2D waits on the status shadow, set around
 * each drawing entry by the owner. on: the hooks SavageInitShadowStatus
 * installs (ShadowWaitQueue, ShadowWait; savage_driver.c 3211-3213, the
 * same as the DRI hookup 3304-3307), NoPCIRetry as upstream's default
 * (1212; ShadowWait returns at once without it, 435-436) and ShadowCounter
 * = counter: X's SAVAGEWakeupHandler takes the counter shared with the
 * DRM's event tags (savage_dri.c 279-289; savage_bci.c 179-201). Needs
 * ShadowStatus programmed and services.status_read. off: register waits
 * (SavageInitStatus, ShadowVirtual NULL, the port's NoPCIRetry).
 * savage_ddx_shadow_counter: the counter after the entry, handed back as
 * SAVAGEBlockHandler stores it (savage_dri.c 305-318). */
int savage_ddx_shadow_waits(struct savage_ddx *,bool on,uint16_t counter);
uint16_t savage_ddx_shadow_counter(const struct savage_ddx *);
int savage_ddx_duoview(struct savage_ddx *,struct savage_ddx *);
#ifdef SAVAGE_DDX_HOST_TEST
void savage_ddx_test_clock(unsigned frequency, unsigned *, unsigned *, unsigned *);
#endif
#endif
