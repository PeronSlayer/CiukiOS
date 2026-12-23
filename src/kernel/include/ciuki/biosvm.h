/* Serialized firmware input VM. Initialization is explicit, in thread context.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_BIOSVM_H
#define CIUKI_BIOSVM_H
#include <ciuki/v86.h>
#include "ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
struct task;
struct kwait;

#define BIOSVM_SCRATCH 0x10000u
int biosvm_video_switch_timing(uint16_t mode,const uint8_t crtc[59],uint8_t info[256],uint32_t *rate);
#define BIOSVM_STACK 0x11000u
/* The VESA driver's real-mode pages (its VBE buffer and the 4F04 state),
 * inside boot-memory.md's fixed BIOS reservation. Separate from the
 * interrupt stub, mouse ring, pass-through scratch and stack. A saved state
 * may use up to BIOSVM_VIDEO_STATE_MAX bytes; the other pages hold the VBE
 * buffers of the initialized screen and of a PreInit in progress. */
#define BIOSVM_VIDEO_STATE_MAX 0x2000u
#define BIOSVM_VIDEO_STATE 0x12000u
#define BIOSVM_VIDEO_STATE_SIZE 0x4000u
#define BIOSVM_MOUSE_OFFSET 0x100u
#define BIOSVM_MOUSE_RING 0x400u
#define BIOSVM_MOUSE_CAP 32u
struct biosvm_mouse_ring {
    uint16_t head, tail, lost;
    uint8_t packets[BIOSVM_MOUSE_CAP][3];
} __attribute__((packed));
struct biosvm_regs {
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp;
    uint16_t ds, es, fs, gs, flags;
    uint8_t interrupt;
};
enum biosvm_backend { BIOSVM_OFF, BIOSVM_READY, BIOSVM_DISABLED_BACKEND };
/* Sole controller lease. Uses PMM's existing fixed BIOS reservation; page
 * zero/EBDA are borrowed and must never reach as_destroy/pmm_free. */
int biosvm_init(void);
/* Boot-only handoff after adapter failure. Stop input producers and release
 * clean, idle leases; never reclaim quarantine or an executing firmware VM.
 * No physical register writes. The VM remains available for video. */
int biosvm_input_fallback(void);
int biosvm_call(struct biosvm_regs *regs, uint32_t deadline_ms);
/* Kernel-only real-mode APM broker. INT15/5300..530F and 5380/BH=7F query;
 * 5302/5303 PM connections are refused. Serialized V86, 1..2000 ms budget
 * including mutex/queue admission. Faults/timeouts quarantine APM for this
 * boot, including disconnect; input and video keep separate fault latches.
 * Native-owned ports remain denied except CMOS through the RTC owner's
 * serialized byte accessor. No DOS entry. */
int biosvm_apm_call(struct biosvm_regs *regs, uint32_t deadline_ms);
/* fx-brightset: runs fn (a short native port/memory sequence, no sleep)
 * while no BIOS VM request runs: the request lock is held, or interrupts
 * are off before the first initialization. fn's result, -EAGAIN when the
 * lock was not free within ms (1..2000; fn did not run), -EINVAL, -EBUSY
 * from the BIOS VM worker itself. */
int biosvm_firmware_exclusive(int (*fn)(void *), void *arg, uint32_t ms);
/* Kernel-only, fixed INT15/5300 installation check, 100 ms. Does not
 * connect, accept caller registers, or widen input/DOS firmware access. */
int biosvm_apm_probe(struct biosvm_regs *out);
/* fx-18: the chipset power-management window the APM BIOS may use during
 * APM calls only (ciuki/apm_ports.h), set by the APM worker before its
 * first call. Each distinct admitted port and the first denials are
 * logged; the counters below are cumulative. */
struct apm_port_window;
int biosvm_apm_set_window(const struct apm_port_window *w);
struct biosvm_apm_io { uint64_t allowed, writes, absorbed, denied; };
void biosvm_apm_io_snapshot(struct biosvm_apm_io *out);
/* fx-25: why the last BIOS VM call failed (zeroed after a successful one).
 * reason: port_denied, halted, halted_at_sentinel, timeout, page_fault,
 * emulation (an instruction the monitor refused), cpu_fault or error; budget_ms is the caller's, deadline_ms what remained
 * after queueing. Also logged as one `[biosvm] step=failure` record. */
struct biosvm_failure {
    int error;
    uint16_t function, cs, ip, ss, sp, port;
    uint8_t interrupt, vector, width;
    bool write;
    const char *reason;
    uint32_t elapsed_ms, deadline_ms, budget_ms;
};
void biosvm_last_failure(struct biosvm_failure *out);
/* Only fbdev's quiesced transaction calls these kernel-only entries. Since
 * fx-vesaddx desktop VBE mode-setting sequences use the ported X.Org
 * VESA driver (drivers/video/vesa/ddx.c): a desktop mode is VESAScreenInit
 * or VESASwitchMode, an exclusive lease and suspend are VESALeaveVT and
 * VESAEnterVT, DPMS is VESADisplayPowerManagementSet. This broker lends the
 * serialized INT 10h transport, the VGA ports and the real-mode pages.
 * No allowlist widening for biosvm_call or DOS guests. */
/* Initialize VM dependencies before LFB revocation; switch claims video
 * resources after acceleration stops, then releases on completed calls. */
CKM_EXPORT int biosvm_video_prepare(void);
/* Immutable copy of the shadowed video ROM for the bound KMS provider. */
CKM_EXPORT const void *biosvm_video_rom(uint32_t *bytes);
/* Complete/abort a DOS broker session, releasing all its video claims. */
int biosvm_video_handoff_finish(uint16_t firmware_mode);
/* Display recovery only. Serialize stopped firmware access handoff to the
 * qualified reset owner; reset must establish hardware idle and release its
 * claims. Success arms one full readback transaction before lease release.
 * Shared broker quarantine and live execution cannot be recovered here.
 * reset_done, when supplied, reports callback success even if subsequent
 * lease handback failed, so the caller can finish its admitted transaction. */
int biosvm_video_reset(const char *successor, int (*reset)(void), bool *reset_done);
CKM_EXPORT int biosvm_video_switch(uint16_t mode, uint8_t info[256]);
int biosvm_video_text(void); /* qualified VGA mode 3, with readback */
/* fx-chromerec Part 8: every VGA port range is free or held by firmware
 * video, so a video BIOS call cannot meet a foreign VGA owner (claim_video
 * quarantines the family on that conflict). Quiet, no lock taken. */
bool biosvm_video_vga_free(void);
/* fx-panelbios: inside a fbdev change transaction, tell the video BIOS that
 * the Savage flat panel is on (INT 10h 4F14h 0103h/0003h, SavageSetPanelEnabled;
 * SR31 register fallback). stale: the boot lit it by register. */
struct ciuki_panel_fix;
int biosvm_video_panel_sync(bool stale, struct ciuki_panel_fix *out);
int biosvm_video_dpms(unsigned state); /* VBE states 0, 1, 4 */
/* Full-screen transaction, only after LFB revocation. Retains VGA leases;
 * save/restore VBE state mask 000Fh, bounded private scratch, no guest API. */
/* Standard VGA or a validated firmware-inventory VBE mode. DOS requests
 * use private scratch and direct firmware calls after the desktop DDX leaves
 * the VT; VBE requires info for checked linear or banked copy transport. */
int biosvm_video_fullscreen_begin(uint16_t mode, uint8_t info[256]);
int biosvm_video_fullscreen_set_mode(uint16_t mode, uint8_t info[256]);
int biosvm_video_fullscreen_timing(uint16_t mode, const uint8_t crtc[59], uint8_t info[256]);
/* Retained full-screen lease only. Fixed VBE services and kernel scratch;
 * data is 256-byte mode info, a 59-byte CRTC, or up to 256 BGR0 entries. */
int biosvm_video_fullscreen_vbe(struct biosvm_regs *, void *data, unsigned bytes);
int biosvm_video_fullscreen_end(uint16_t desktop_mode, uint8_t info[256]);
/* fx-e500vid: once, after a failed begin: 0 when the desktop's mode is
 * still the one in force, because that entry issued no mode set, state
 * restore or panel call and no port write reached the adapter, or (round 2)
 * because every register it wrote was journaled and the kernel has just
 * written the prior values back and read them back. Negative otherwise
 * (-EINVAL: no failed entry to answer for). */
int biosvm_video_fullscreen_reapply(void);
/* fx-nvops round A6: exported for a display driver's power hook whose
 * own cycle does not apply (nv2d adapter.c power): the same call display.c
 * makes for a driver without one. */
CKM_EXPORT int biosvm_video_power_state(bool restore);
/* Present a windowed desktop's RAM shadow through the VESA driver's bank
 * window; -EBUSY while a lease, recovery or mode transaction owns video. */
int biosvm_video_window_sync(const void *surface, uint32_t bytes, uint32_t *written);
/* Exclusive banked lease writes (thread context; NULL data clears), and a pre-parked desktop
 * aperture for panic (IF clear, no scheduling, locks or firmware calls). */
int biosvm_video_fullscreen_write(uint32_t offset, const void *data, uint32_t bytes);
void *biosvm_video_window_panic(uint32_t *bytes) __attribute__((weak));
/* fx-hlplay round 4: VESAAdjustFrame (VBE 4F07h BL=80h) for the page flip
 * of a present lease without an accelerator; thread context, no display
 * lock held. -EBUSY when the adapter belongs to another owner. */
int biosvm_video_display_start(uint32_t x, uint32_t y);
/* fx-ddraw8: VESALoadPalette (VBE 4F09h) of count B,G,R,0 entries with
 * 8-bit components on the VESA driver's active 8-bpp screen: the palette of
 * a palettised DirectDraw present lease. Thread context, no display lock
 * held; -EBUSY when the adapter belongs to another owner, -ENODEV when the
 * screen is not indexed. */
int biosvm_video_palette(unsigned first, unsigned count, const uint8_t *bgr0);
/* Palette precision the driver last programmed (6, or 8 after a successful
 * 4F08h in an indexed mode); the VBE/FP PanelID size it read, if any. */
unsigned biosvm_video_dac_bits(void) __attribute__((weak));
bool biosvm_video_panel(unsigned *width, unsigned *height) __attribute__((weak));
int biosvm_input_power_pause(bool pause);
enum biosvm_backend biosvm_backend_state(void);
void biosvm_stats(struct v86_stats *out);
/* Input/video RTC service requires a validated cache, never fabricated time.
 * Only the dedicated APM callback can use the serialized native CMOS owner;
 * its private index/NMI byte is scoped to each data-port transaction. */
int biosvm_set_rtc_cache(const uint8_t values[128]);
void biosvm_set_input_service(void (*service)(void));
/* Observes the single trapped physical read, never consumes the controller.
 * status=0 if no unconsumed status read exists. keyboard_irq identifies the
 * reflected IRQ1 handler, excluding ordinary command/reply polling. The
 * callback must not block, allocate or enter firmware. AUX stays callback-fed. */
void biosvm_set_input_observer(void (*observer)(uint8_t status, uint8_t byte, bool keyboard_irq));
unsigned biosvm_mouse_packets(uint8_t (*out)[3], unsigned max, unsigned *lost);
/* Cheap mapped-memory checks, no firmware entry or controller reads. */
bool biosvm_keyboard_pending(void);
bool biosvm_mouse_pending(void);
uint64_t biosvm_input_reflections(void);
/* Persistent queue, published before starting its consumer. Reflection and
 * completed input service wake it; conditions still decide whether to run. */
void biosvm_set_input_wait(struct kwait *wait);

/* Cumulative delivery evidence. Slots 0/1 are IRQ1/IRQ12. entries/done
 * count standalone ISR entries/IRETs to the sentinel; reflected also counts
 * IRQs nested in an INT16/C2 call. Snapshots never read controller ports. */
struct biosvm_input_diag {
    uint64_t arrivals[2], dispatched[2], eois[2], queued[2], reflected[2];
    uint64_t entries[2], done[2], port60, signals, budget_yields;
    uint16_t pending, bda_head, bda_tail, mouse_head, mouse_tail, mouse_lost;
    uint8_t physical_imr[2], imr[2], irr[2], isr[2], base[2];
    uint8_t last_status, last_byte;
    enum v86_state state;
    bool active, disabled;
};
/* Dispatcher accounting only: called with IF clear, without port access. */
void biosvm_account_irq(unsigned irq, bool eoi, bool handled);
void biosvm_input_snapshot(struct biosvm_input_diag *out);

/* V86-only arch/scheduler hooks. Defaults preserve every F0 frame/path. */
void biosvm_trap(struct trap_frame *tf);
uint32_t biosvm_task_cr3(const struct task *t, uint32_t normal);
uint32_t biosvm_task_esp0(const struct task *t, uint32_t normal);
void biosvm_task_switch(const struct task *t); /* IF=0; firmware-only video I/O grant */

#define BIOSVM_MAP_COUNT 7u
struct biosvm_mapping { uint32_t start, end, flags; }; /* page-aligned, end exclusive */
struct biosvm_selftest_report {
    uint8_t pic_before[2], pic_after[2], pit_before, pit_after;
    uint32_t disallowed, timeouts;
    int policy_result, denied_result, timeout_result, later_result;
    bool pic_unchanged, pit_unchanged, disabled;
    struct biosvm_mapping mappings[BIOSVM_MAP_COUNT];
    bool mappings_ok;
};
int biosvm_selftest(struct biosvm_selftest_report *r);
/* Test-only reset of synthetic execution state; NEVER reclaims quarantined
 * hardware. Refuses after a live lease fault: registry quarantine is final.
 * The lead must use a fresh boot for a live firmware timeout. */
int biosvm_reset_for_test(void);
#endif
