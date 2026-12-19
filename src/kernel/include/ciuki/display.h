/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_KERNEL_DISPLAY_H
#define CIUKI_KERNEL_DISPLAY_H
#include <ciuki/desktop.h>
#include "ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
int32_t display_syscall(struct trap_frame *);
int display_monitor_query(struct ciuki_monitor_info *);
void display_detect_panel(void);
const char *display_panel_source_label(uint32_t source);   /* 0 when none */
/* fx-panelbios: the boot found the Savage panel dark and lit it by its
 * register before the firmware broker existed (the BIOS still has it off);
 * display_panel_boot_sync tells the video BIOS once the broker runs. */
struct ciuki_panel_fix;
bool display_panel_bios_stale(void);
void display_panel_record(const char *phase, const struct ciuki_panel_fix *fix);
void display_panel_boot_sync(void);
void display_monitor_log(void);
int display_monitor_acpi(const uint8_t *,unsigned,unsigned panel_flags);
/* fx-nvvieux: the ACPI worker's copy of the LCD output's _DDC buffer alone
 * (Linux acpi_video_get_edid(ACPI_VIDEO_DISPLAY_LCD) takes the first
 * LCD-flagged output with _DDC whatever its _DCS state). Leaves the monitor
 * description and its change event to display_monitor_acpi: 0 or -EINVAL. */
int display_monitor_acpi_panel(const uint8_t *,unsigned);
/* fx-nvvieux: Linux acpi_video_get_edid(ACPI_VIDEO_DISPLAY_LCD) consumers
 * (nouveau_acpi_edid) read the LCD output's _DDC buffer even when a VBE DDC
 * EDID describes the boot monitor. Copies the cached panel copy the ACPI
 * worker published (whole 128-byte blocks, at most `bytes`): bytes copied,
 * -ENODEV without one, -EINVAL for a short buffer. Cache only, any context;
 * never evaluates AML. */
CKM_EXPORT int display_monitor_acpi_panel_edid(uint8_t *out, unsigned bytes);
int display_refresh_query(struct ciuki_display_refresh *);
/* fx-hlplay round 5: refresh of the programmed CRTC timing in mHz, 0 unknown. */
uint32_t display_refresh_millihz(void);
/* fx-m64true: the largest frame of the display driver's own desktop modes
 * (display.c's cached inventory), for fbdev's change window. */
uint32_t display_native_capacity(void);
int display_query(struct ciuki_display_info *);
int display_power_suspend(void);
int display_power_resume(void);
/* fx-hlshell round 2: how many times display_power_resume has run since boot
 * (every resume path: driver hook, firmware, KMS, retained native console,
 * an unwound suspend). A driver keeping firmware answers for the boot (the
 * Savage BIOS mode list) forgets them when the count moves. Weak, so a
 * module host without the display service reads none. */
CKM_EXPORT uint32_t display_power_resumes(void) __attribute__((weak));
/* Adopt the bound native provider for the ordinary console before render
 * initialization. Publishes a fresh framebuffer generation; callers must
 * obtain fresh grants, never retag an existing drawable/present token. */
CKM_EXPORT int display_render3d_adopt(uint32_t generation);
int display_set(struct process *, uint16_t mode);
/* Same desktop authority and rollback as call 74; a delegated mode does
 * not wait for a desktop frame until its lease is returned. */
int display_set_for_present(struct process *, uint16_t mode, bool delegated);
/* fx-modeseam round 2: the present lease holder's next mode, in place (an
 * authenticated replacement GRANT). Never the return: a mode equal to the
 * desktop's is set as the application's (review H1). */
int display_switch_for_present(struct process *, uint16_t mode);
/* Count actual mode-programming calls, including a failed call and recovery. */
uint32_t display_present_mode_sets(void) __attribute__((weak));
/* Return 0 after qualified firmware/safe/text recovery, error if still unsafe. */
int display_recover_for_present(struct process *, uint16_t mode);
/* fx-q3front: the kernel's own lease return (revoke): the same mode set or
 * recovery, admitted under the trusted console too. Kernel callers only. */
int display_return_for_present(struct process *, uint16_t mode, bool recover);
/* fx-sessionr2: the same recovery when the lease's desktop has exited
 * (no process left to return to); the lease revoke task only. */
int display_return_orphaned(uint16_t mode);
/* fx-q3front: a physical Ctrl+Alt+Delete (IRQ context, nonblocking): the
 * display worker revokes a full-screen present lease at its next poll. */
void display_present_attention(void);
/* fx-ddraw8: a Win32 process faulted (crash dialog queued); if it holds the
 * full-screen present lease, the display worker revokes it at once. */
void display_present_holder_fault(uint32_t pid);
/* An add-in board may borrow the monitor only for its own lease holder. */
CKM_EXPORT bool display_present_holder(uint32_t pid);
/* fx-ddraw8b: load B,G,R,0 entries into the DAC of an indexed present lease:
 * the native provider's registers when it set the lease ("native-dac"),
 * otherwise VBE 4F09h ("vbe-4f09"). *path names the route taken. */
int display_present_palette(unsigned first, unsigned count, const uint8_t *bgr0, const char **path);
/* fx-wormsflick: wait for the start of the next vertical retrace of an
 * indexed lease's CRTC (the native provider's lease_vblank; -EOPNOTSUPP
 * without one), and whether the lease has that wait and a native DAC load. */
int display_present_vblank(void);
bool display_present_vblank_ready(void);
int display_present_gamma(const uint8_t *bgr0, const char **path); /* fx-d3dsav round 2 */
/* fx-gamesquit round 3: that DAC's precision now (6 or 8; 0 unknown). */
unsigned display_present_dac_bits(void);
/* fx-scperf: true when the video BIOS set the mode a present lease shows
 * (a VBE 4F07h display start can run); false for a native provider's. */
bool display_present_firmware_flip(void);
int display_recovery_query(struct ciuki_display_recovery *);
struct ciuki_w32_display_args;
uint32_t w32_display_call(struct proc_thread *, struct ciuki_w32_display_args *);
CKM_EXPORT bool display_present_active(void);
/* fx-gamecursor: the desktop that granted the active present lease, naming
 * the lease's framebuffer generation (proc/grants.c cursor requests). */
bool display_present_cursor_admit(uint32_t desktop, uint32_t generation);
int display_present_revoke_kernel(void);
void display_present_poll(void);
void display_present_process_exit(struct process *);
/* fx-glwindow (core/display_drawable.c): GPU-owned window regions. */
int display_drawable_call(struct process *desktop, struct ciuki_w32_display_args *);
void display_drawable_process_exit(struct process *);
/* Waits for any windowed swap in flight (a lease or mode change follows). */
void display_drawable_barrier(void);
struct ciuki_w32_render3d_args;
/* Display worker: CIUKI_R3D_PRESENT_WINDOW, and the exposure repaint. */
int display_drawable_present(void *service, uint32_t pid, struct ciuki_w32_render3d_args *);
void display_drawable_repaint(void *service);
bool display_drawable_live(uint32_t pid, uint32_t handle, uint32_t generation);
bool display_drawable_kept(uint32_t pid, uint32_t handle);   /* fx-r300 c23 */
struct fb_device;
int display_drawable_drm_control(void *service, uint32_t pid, struct ciuki_w32_render3d_args *, void *, uint32_t,
    int (*)(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t, const struct fb_device *));
/* fx-anim3d (core/display_drawable.c): the desktop's own animation client
 * (CIUKI_DRM_DESKTOP_TOKEN), live while the caller is the supervisor desktop
 * with a presentable display grant of this framebuffer generation; its DRM
 * requests on the display worker (PRESENT_BOXES under the drawable lock). */
bool display_desktop_drm_live(uint32_t pid, uint32_t token, uint32_t generation);
void display_desktop_yield_record(uint32_t pid, const char *why, int error, uint32_t count);
int display_desktop_drm_control(void *service, uint32_t pid, struct ciuki_w32_render3d_args *, void *, uint32_t,
    int (*)(void *, uint32_t, struct ciuki_w32_render3d_args *, void *, uint32_t, const struct fb_device *));
void display_present_returned(void);
uint32_t display_change_counter(void);
void display_console_changed(void); /* sec-k07 */
/* Successful desktop upload. Mode changes require a full frame; verified
 * full-screen restoration accepts the first upload in the new generation. */
void display_frame_complete(uint32_t generation, bool full_frame);
void display_watchdog_poll(void);
int display_worker_start(void);
/* Publish queued work before notifying; the predicate closes the sleep race. */
void display_worker_wake(void);
struct task *display_worker_task(void);
/* Entry refused safely: desktop is still/restored writable. No guest lease.
 * -EBUSY asks the parked caller to retry; other negative entry results mean
 * recovery failed. Zero grants full screen. */
#define DISPLAY_FULLSCREEN_WINDOWED 1
int display_fullscreen_begin(uint16_t mode);
/* Same owner/snapshot; an error retains the lease for retry or ordered end. */
int display_fullscreen_set_mode(uint16_t mode);
struct biosvm_regs;
int display_fullscreen_vbe_mode(uint16_t mode, const uint8_t crtc[59]);
/* Retain the current VGA image while a DOS VBE probe takes BIOS ownership. */
int display_fullscreen_vbe_prepare(uint16_t mode);
int display_fullscreen_vbe(struct biosvm_regs *, void *data, unsigned bytes);
int display_fullscreen_end(void);
bool display_fullscreen_supported(uint16_t mode);
int display_fullscreen_write(uint32_t offset, const void *, uint32_t bytes);
struct display_lfb;
int display_fullscreen_lfb(struct display_lfb *);
/* Active indexed packed scanout's DAC precision; zero without a lease. */
unsigned display_fullscreen_dac_bits(void);
/* fx-t30-dosvga: the active lease is a native provider's (its own register
 * restore list) rather than the firmware's BIOS mode set. */
bool display_fullscreen_native(void);
/* fx-t30-dosvga: the bound display driver's id (display_driver.h), null
 * without one; the DOS VM guards only the extension registers it knows. */
const char *display_fullscreen_driver_id(void);
bool display_fullscreen_active(void);
/* q3vid: only the DOS full screen (VM-owned scanout), never a present lease
 * whose mode a native driver set (display_fullscreen_active() is true then). */
CKM_EXPORT bool display_dos_fullscreen_active(void);
/* fx-areafix item 1: the monitor is in a DPMS sleep state (monitor_power_run);
 * the firmware path keeps the framebuffer absent until the wake. */
bool display_monitor_asleep(void);
/* IRQ safe, records the hotkey/fault time without doing any I/O. */
void display_fullscreen_return_request(void);
/* Thread context: a new entry transaction; its first step's step_ms then
 * counts from the request, not from the previous transaction's last step. */
void display_fullscreen_entry_request(void);
/* fx-22: records a return step that has lasted 1 s (cpustat, each second). */
void display_fullscreen_stall_poll(void);
/* Boot check only, no grants/desktop; end verifies the original VBE mode. */
int display_check_begin(uint16_t mode);
int display_check_end(void);
/* Pin the temporary mode while the offscreen engine owns VGA/VRAM leases.
 * A deadline requests rollback; only a restored/idle sweep may permit it. */
int display_check_sweep_begin(void);
void display_check_sweep_end(bool restored);
/* Thread context; entry commits the preceding records on hardware. Return
 * queues the watermark for the storage worker without waiting for device I/O. */
CKM_EXPORT int display_fullscreen_checkpoint(const char *step, int result);
/* A step record while the full screen runs (first guest frame): queued and
 * its commit requested, never waited for. The display worker is the scanout
 * transport of a VBE full screen. Always returns 0. */
int display_fullscreen_record(const char *step, int result);
int grants_display_suspend(bool suspended);
uint32_t grants_display_pid(void);
bool grants_display_owner(const struct process *);
bool grants_display_presentable(const struct process *);
bool grants_display_busy(void);
#endif
