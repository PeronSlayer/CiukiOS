/* fx-hangdiag: a total machine hang leaves evidence and, where the chipset
 * allows it, ends in a reset that the next boot reports.
 * Sources and decisions: docs/validation/fx-hangdiag.md.
 *
 * Three detectors, the Linux model (kernel/watchdog.c, watchdog_perf.c,
 * drivers/watchdog/iTCO_wdt.c v6.12; arch/i386/kernel/nmi.c v2.6.19):
 *  - soft lockup: core/sched_watchdog.c (PIT interrupt; a task keeps every
 *    waiter off the CPU). At its emergency record (10 s) this module dumps
 *    the stuck context and pushes the queued log by polled NIC transmit;
 *  - hard lockup: a non-maskable interrupt from the P6 performance counter
 *    through the local APIC LVTPC (CPU_CLK_UNHALTED, about one per second);
 *    the PIT tick count not moving for HD_HARD_THRESH_MS means interrupts
 *    have been off that long. Same dump and push, then disk if safe;
 *  - reset of last resort: the ICH TCO timer (iTCO v1), kicked once per
 *    second by the PIT tick while the scheduler is healthy; a frozen
 *    machine reboots after about HD_TCO_HEARTBEAT_S and the next boot reads
 *    SECOND_TO_STS and the phase kept in TCO_WDSTATUS (resume well).
 * Records ("[hangdiag] ...") are listed in the validation document.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_HANGDIAG_H
#define CIUKI_HANGDIAG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ciuki/ckm_export.h>

/* ---- hard lockup (NMI) ---- */
#define HD_HARD_THRESH_MS 10000u     /* Linux watchdog_thresh = 10 s */
#define HD_NMI_CHECK_MS 3000u        /* Linux check_nmi_watchdog: a live counter or off */
#define HD_P6_COUNT_MAX 0x7fffffffull /* P6: only 31 bits load, bit 31 sign-extends */
#define HD_P6_CHECK_BIT (1ull << 39) /* 40-bit counter still negative: not ours */
struct hd_hard {
    uint32_t saved_ticks;   /* PIT ticks at the previous watchdog NMI */
    uint32_t stuck;         /* consecutive watchdog NMIs without a tick */
    uint32_t threshold;     /* NMIs that make HD_HARD_THRESH_MS */
    uint32_t episodes;
    bool touched;           /* hd_hard_touch: one period excused */
    bool reported;          /* this episode was reported */
};
enum hd_hard_event { HD_HARD_NONE, HD_HARD_LOCKUP, HD_HARD_STILL };
/* Counter reload (negative) value and NMIs per threshold for a CPU clock;
 * period_ms is the unhalted time between two NMIs. Pure. */
uint64_t hd_p6_count(uint64_t cpu_hz);
uint32_t hd_hard_threshold(uint64_t cpu_hz, uint32_t thresh_ms, uint32_t *period_ms);
/* One watchdog NMI (Linux nmi_watchdog_tick/is_hardlockup). LOCKUP at the
 * threshold, STILL each further threshold of the same episode. */
enum hd_hard_event hd_hard_nmi(struct hd_hard *, uint32_t ticks);
void hd_hard_touch(struct hd_hard *);

/* ---- ICH TCO v1 (82801CAM ICH3-M datasheet 290716-001, 9.9; Linux iTCO_wdt) ---- */
#define HD_TCO_RLD 0x00u
#define HD_TCO_TMR 0x01u          /* TCOv1_TMR, 6 bits, 0.6 s ticks */
#define HD_TCO1_STS 0x04u
#define HD_TCO2_STS 0x06u
#define HD_TCO1_CNT 0x08u
#define HD_TCO_WDSTATUS 0x0eu     /* resume well: survives PCIRST# */
#define HD_TCO1_STS_TIMEOUT 0x0008u
#define HD_TCO1_STS_HUBNMI 0x0800u
#define HD_TCO1_STS_HUBSERR 0x1000u
#define HD_TCO2_STS_SECOND_TO 0x0002u
#define HD_TCO2_STS_BOOT 0x0004u
#define HD_TCO1_CNT_NMI_NOW 0x0100u
#define HD_TCO1_CNT_NMI2SMI 0x0200u
#define HD_TCO1_CNT_TMR_HLT 0x0800u
#define HD_GEN_STS 0xd4u          /* D31:F0 config, NO_REBOOT bit 1 */
#define HD_GEN_STS_NO_REBOOT 0x00000002u
#define HD_SMI_EN_TCO 0x00002000u
#define HD_TCO_HEARTBEAT_S 30u    /* Linux iTCO_wdt WATCHDOG_TIMEOUT */
#define HD_TCO_KICK_MS 1000u
/* A scheduler stalled this long (waiters starved) gets no more kicks. */
#define HD_SOFT_RESET_MS 30000u
struct hd_tco_chip { uint16_t device; const char *name; bool qualified; };
/* iTCO version 1 LPC bridges (Linux lpc_ich.c); qualified: datasheet
 * checked and register values read on the owner's hardware. Null: none. */
const struct hd_tco_chip *hd_tco_chip(uint32_t lpc_id);
/* Linux iTCO_wdt_set_timeout for v1: seconds to 0.6 s ticks, halved
 * (the timer runs down twice before the reset). 0 or -1 (out of range). */
int hd_tco_v1_ticks(unsigned heartbeat_s, uint8_t *tmrval);
/* Seconds from a reload to the reset for a TMR value. */
unsigned hd_tco_v1_seconds(uint8_t tmrval);
/* PIT-tick kick policy: due once per HD_TCO_KICK_MS while the scheduler
 * makes progress or has been stalled for less than HD_SOFT_RESET_MS. */
struct hd_kick { uint64_t last; bool withheld; };
enum hd_kick_action { HD_KICK_NONE, HD_KICK, HD_KICK_WITHHOLD };
enum hd_kick_action hd_kick_tick(struct hd_kick *, uint64_t now_ms, bool stalled, uint64_t stall_ms);

/* ---- phase breadcrumb (TCO_WDSTATUS) ---- */
enum hd_phase {
    HD_PHASE_BOOT, HD_PHASE_STARTUP, HD_PHASE_DESKTOP, HD_PHASE_3D,
    HD_PHASE_DOS, HD_PHASE_SLEEP, HD_PHASE_SHUTDOWN, HD_PHASE_RESTART,
    HD_PHASE_COUNT
};
enum hd_event {
    HD_EVENT_NONE, HD_EVENT_STALL, HD_EVENT_LOCKUP, HD_EVENT_GPU, HD_EVENT_FATAL,
    HD_EVENT_COUNT
};
#define HD_WD_MARK 0x80u          /* bits 7:6 = 10b: a CiukiOS breadcrumb */
#define HD_WD_MARK_MASK 0xc0u
uint8_t hd_wd_encode(enum hd_phase, enum hd_event);
bool hd_wd_decode(uint8_t, enum hd_phase *, enum hd_event *);
const char *hd_phase_name(enum hd_phase);      /* record token */
const char *hd_phase_text(enum hd_phase);      /* English phrase */
const char *hd_event_name(enum hd_event);
const char *hd_event_text(enum hd_event);

/* ---- the previous boot ---- */
struct hd_prev_log {        /* from the previous boot's black-box replay */
    bool phase_found, armed, lockup, stall, clean;
    char phase[24];         /* last "[hangdiag] phase=" token */
    char detail[32];        /* its detail= value (program name) */
};
void hd_prev_parse(const char *replay, size_t n, struct hd_prev_log *);
enum hd_end {
    HD_END_UNKNOWN,         /* no breadcrumb: first boot with it, or RSMRST# */
    HD_END_CLEAN,           /* orderly shutdown or restart */
    HD_END_WATCHDOG,        /* SECOND_TO_STS: the TCO reset the machine */
    HD_END_UNCLEAN,         /* running phase, no watchdog status: power button,
                               external reset, or a hang ended by hand */
};
struct hd_prev {
    enum hd_end end;
    enum hd_phase phase;
    enum hd_event event;
    bool boot_sts;          /* BOOT_STS: the CPU did not fetch after the reset */
    /* fx-glacc round 2: phase and event come from the breadcrumb the
     * previous boot left in TCO_WDSTATUS, so its event is known: a panic
     * always stores HD_EVENT_FATAL there (hangdiag_panic). Without it (no
     * TCO, RSMRST#) the event is unknown: the log's phase and lockup/stall
     * records are not the boot's end (a hard lockup can be "recovered"). */
    bool crumb;
    uint8_t wdstatus;
    uint16_t tco2_sts;
};
/* SECOND_TO_STS first; then the breadcrumb, else the logged phase. */
void hd_prev_classify(uint16_t tco2_sts, uint8_t wdstatus, bool tco_present, const struct hd_prev_log *,
                      struct hd_prev *);
/* "hardware watchdog reset after 3D (quake3.exe), hard lockup" etc. */
size_t hd_prev_text(const struct hd_prev *, const struct hd_prev_log *, char *out, size_t cap);

/* ---- NMI reason (port 61h, Linux mach_traps.h) ---- */
#define HD_NMI_REASON_PORT 0x61u
#define HD_NMI_REASON_SERR 0x80u
#define HD_NMI_REASON_IOCHK 0x40u
#define HD_NMI_REASON_CLEAR_SERR 0x04u
#define HD_NMI_REASON_CLEAR_IOCHK 0x08u
#define HD_NMI_REASON_CLEAR_MASK 0x0fu

/* ---- kernel glue (core/hangdiag.c), weak at every call site ---- */
struct trap_frame;
void hangdiag_start(void);                     /* drivers_init, task context */
void hangdiag_tick(const struct trap_frame *); /* PIT interrupt */
void hangdiag_nmi(struct trap_frame *);        /* vector 2, before anything else */
/* fx-bciwc round 2: the count of NMIs taken (every source), for a caller
 * that measures how often an NMI lands inside an interrupts-off section
 * (s3savage write-combined BCI lines). Never NULL. */
CKM_EXPORT const volatile uint32_t *hangdiag_nmi_counter(void);
void hangdiag_soft_lockup(const struct trap_frame *, bool first); /* sched_watchdog */
void hangdiag_touch(void);                     /* a legitimate long IF-off section */
void hangdiag_phase(enum hd_phase, const char *detail);
CKM_EXPORT void hangdiag_event(enum hd_event, const char *source, const char *reason); /* store only */
void hangdiag_note_3d(void);                   /* a Render3D call ran */
void hangdiag_note_dos(void);                  /* a full-screen DOS VM ran */
void hangdiag_suspend(void);                   /* before firmware sleep */
void hangdiag_resume(void);
void hangdiag_shutdown(bool off);              /* point of no return: breadcrumb, both detectors stop */
void hangdiag_stop(const char *why);           /* reboot, power off, fatal screen */
void hangdiag_panic(void);                     /* fx-hangdiag2: panic entry, IF=0: NMI source off, event fatal */
void hangdiag_reboot_returned(void);           /* fx-hangdiag2: kernel_reboot_pci_only did not reset: re-arm */
/* fx-hangdiag2: call 99 CIUKI_RECOVERY_HANG_PROVOKE (task context, the caller
 * checked authority): -EINVAL, -ENODEV without an armed TCO, -EBUSY,
 * -ENOTSUP, -ETIMEDOUT or -EIO when the storage flush did not complete;
 * never returns otherwise. */
int hangdiag_provoke(uint32_t kind);
struct ciuki_hang_report;
void hangdiag_report(struct ciuki_hang_report *);
/* fx-glacc round 2: the previous boot's classification for kernel callers
 * (the DM8 attempt registry): false until hangdiag_start classified it. */
bool hangdiag_previous(struct hd_prev *);
/* The active display driver's engine state for the lockup dumps: retained
 * values (live false) or one live status read (live true); called from the
 * NMI or a stalled timer interrupt, so no lock, wait or allocation. Returns
 * the length written, 0 for nothing. A driver registers it when it maps its
 * registers (the Savage 2D owner does). */
typedef int (*hd_display_report)(char *out, size_t cap, bool live);
CKM_EXPORT_RETAINS(hangdiag, hangdiag_display_reporter) void hangdiag_display_reporter(hd_display_report);
/* fx-hangdiag2 round 2: the same signature for the USB topology workers'
 * state (usb_core.c usb_worker_report: phase and its age, wait site,
 * reservation; plain words, live unused), registered by usb_init (declared
 * weak in usb.h); every lockup dump prints it as `[hangdiag] usb ...`. */
void hangdiag_usb_reporter(hd_display_report);
#endif
