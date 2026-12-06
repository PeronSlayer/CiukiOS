/* fx-hangdiag kernel glue: the NMI hard-lockup detector, the soft-lockup
 * dump, the ICH TCO reset of last resort and the previous boot's report.
 * Pure decisions: core/hangdiag_model.c. Sources, records and decisions:
 * docs/validation/fx-hangdiag.md. Contexts: hangdiag_start/suspend/resume/
 * shutdown run as tasks; hangdiag_tick in the PIT interrupt; hangdiag_nmi
 * in the NMI (no lock, no wait, no PCI configuration cycle: the interrupted
 * code may own CF8h); hangdiag_stop with interrupts off.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/hangdiag.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/arch.h>
#include <ciuki/abi.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/kmod.h>   /* scanner prototypes (fx-kmod KM10.7) precede their definitions */
#include <ciuki/timing.h>
#include <ciuki/bootlog.h>
#include <ciuki/blackbox.h>
#include <ciuki/netlog.h>
#include <ciuki/boot_info.h>
#include <ciuki/sched_watchdog.h>
#include <ciuki/system_settings.h>
#pragma weak blackbox_capture
#pragma weak blackbox_panic
#pragma weak blackbox_replay
#pragma weak netlog_emergency_drain
#pragma weak crit_snapshot
#pragma weak sched_watchdog_stalled
#pragma weak sched_watchdog_episodes
#pragma weak system_watchdog_settings
/* The standby flush (core/storage_power.c, declared in ciuki/storage.h, whose
 * file-system headers this module does not need). */
int storage_sync_bounded(uint64_t deadline_ms);
#pragma weak storage_sync_bounded
#pragma weak netlog_flush

/* ---- Local APIC and P6 counter (Intel SDM vol. 3 ch. 10/18; Linux apic.c) ---- */
#define MSR_APICBASE 0x1bu
#define APICBASE_ENABLE 0x800u
#define APICBASE_BASE 0xfffff000u
#define APIC_DEFAULT_PHYS 0xfee00000u
#define APIC_LVR 0x30u
#define APIC_TASKPRI 0x80u
#define APIC_SPIV 0xf0u
#define APIC_ESR 0x280u
#define APIC_LVTT 0x320u
#define APIC_LVTTHMR 0x330u
#define APIC_LVTPC 0x340u
#define APIC_LVT0 0x350u
#define APIC_LVT1 0x360u
#define APIC_LVTERR 0x370u
#define APIC_SPIV_ENABLED 0x100u
#define APIC_SPIV_FOCUS_DISABLED 0x200u
#define APIC_SPURIOUS_VECTOR 0xffu  /* P6: bits 3:0 hardwired to 1 */
#define APIC_DM_NMI 0x400u
#define APIC_DM_EXTINT 0x700u
#define APIC_DM_MASK 0x700u
#define APIC_LVT_MASKED 0x10000u
#define MSR_P6_PERFCTR0 0xc1u
#define MSR_P6_PERFCTR1 0xc2u
#define MSR_P6_EVNTSEL0 0x186u
#define MSR_P6_EVNTSEL1 0x187u
#define P6_EVNTSEL0_ENABLE (1u << 22)
#define P6_EVNTSEL_INT (1u << 20)
#define P6_EVNTSEL_OS (1u << 17)
#define P6_EVNTSEL_USR (1u << 16)
#define P6_EVENT_CPU_CLOCKS_NOT_HALTED 0x79u
#define HD_CHECK_HZ 1000u           /* check period: 1 ms of unhalted clock */
#define HD_ACTIVE_MS 2000u          /* a 3D or DOS stamp keeps its phase this long */
#define HD_UNKNOWN_NMI_LOGS 8u

static struct {
    /* TCO */
    const struct hd_tco_chip *chip;
    bool tco_present, tco_armed, tco_suspended, tco_refused;
    uint16_t pmbase, tcobase;
    uint8_t tmrval;
    uint16_t boot_tco1, boot_tco2, boot_cnt;
    uint8_t boot_wd;
    uint32_t boot_gen, boot_smi_en;
    struct hd_kick kick;
    uint32_t kicks;
    /* phase */
    volatile uint8_t base, forced, phase, event;   /* enum hd_phase / hd_event; forced 0xff none */
    char detail[16], phase_detail[16];
    volatile uint64_t last_3d, last_dos;
    char task3d[16];
    /* fx-kmod KM10.7.1 rule 1: bounded copies, never the caller's pointers. */
    char event_source[16], event_reason[32];
    volatile uint32_t event_pending;
    uint32_t event_logged;
    /* NMI */
    bool nmi_on, nmi_checked, nmi_forced, nmi_suspended;
    volatile uint32_t *apic;
    uint64_t cpu_hz, count, check_count;
    uint64_t nmi_armed_ms;
    struct hd_hard hard;
    volatile uint32_t nmis, watchdog_nmis, unknown_nmis, selftest_nmis;
    volatile bool hard_active;
    uint64_t hard_since_ms;
    uint32_t period_ms;
    /* soft lockup */
    uint32_t soft_dumps;
    volatile bool dumping;   /* fx-hangdiag2: a PIT-interrupt dump or push runs */
    /* fx-hangdiag2: what a "reboot" stop turned off, for a reset that
     * returns (kernel_reboot_pci_only: not qualified or did not take). */
    bool reboot_tco, reboot_nmi, reboot_stopped;
    uint8_t reboot_phase;
    volatile hd_display_report display;
    /* fx-hangdiag2 round 2: the USB topology workers (fx-usbstick round 2,
     * usb_core.c usb_worker_report, registered by usb_init). */
    volatile hd_display_report usb;
    /* report */
    struct hd_prev prev;
    struct hd_prev_log prevlog;
    char prev_text[CIUKI_HANG_TEXT_MAX];
    bool prev_valid, started;
} hd = { .forced = 0xff };

/* ---- output: RAM boot log (and the netlog queue it feeds), black-box RAM,
 * serial; no console (an interrupted console write must not be re-entered). */
static void emit(char *line, int n, size_t cap)
{
    if (n < 0) return;
    if ((size_t)n > cap - 2) n = (int)cap - 2;
    line[n] = '\n'; line[n + 1] = 0;
    bootlog_capture(line, (size_t)n + 1);
    if (blackbox_capture) blackbox_capture(line, (size_t)n + 1);
    serial_write(line, (size_t)n + 1);
}
#define EMIT(buf, ...) emit((buf), ksnprintf((buf), sizeof(buf), __VA_ARGS__), sizeof(buf))
/* Past a restart's point of no return the disk is fenced and the network
 * stopped (fx-sessionr3, core/power_stage.c): RAM and serial only. */
bool power_watchdog_armed(void);
#pragma weak power_watchdog_armed
static bool fenced(void) { return power_watchdog_armed && power_watchdog_armed(); }
/* Disk "if safe": one raw black-box sector per line, only with interrupts
 * off and an idle ATA channel (blackbox_panic/emergency_write decide). */
static void disk(const char *line)
{
    if (blackbox_panic && !fenced()) blackbox_panic(line, strlen(line));
}
static unsigned push(void)
{
    return netlog_emergency_drain && !fenced() ? netlog_emergency_drain(NETLOG_EMERGENCY_RECORDS) : 0;
}

/* ---- PCI configuration (task context or interrupts off for good) ---- */
static uint32_t cfg_read(unsigned fn_dev, unsigned off)
{
    uint32_t f = irq_save(), selector = inl(0xcf8);
    outl(0xcf8, 0x80000000u | fn_dev << 8 | (off & 0xfc));
    uint32_t v = inl(0xcfc);
    outl(0xcf8, selector);
    irq_restore(f);
    return v;
}
static void cfg_write(unsigned fn_dev, unsigned off, uint32_t v)
{
    uint32_t f = irq_save(), selector = inl(0xcf8);
    outl(0xcf8, 0x80000000u | fn_dev << 8 | (off & 0xfc));
    outl(0xcfc, v);
    outl(0xcf8, selector);
    irq_restore(f);
}
#define LPC (31u << 3)   /* bus 0, device 31, function 0 */

/* ---- breadcrumb ---- */
static void wd_write(void)
{
    if (hd.tco_present) outb(hd.tcobase + HD_TCO_WDSTATUS, hd_wd_encode((enum hd_phase)hd.phase, (enum hd_event)hd.event));
}
static bool same(const char *a, const char *b)   /* no strcmp in the kernel library */
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static void copy_name(char out[16], const char *s)
{
    unsigned i = 0;
    for (; s && s[i] && i < 15; i++) out[i] = (s[i] > 32 && s[i] < 127) ? s[i] : '_';
    out[i] = 0;
}
/* Any context: one port write and one record (klog-free emit). */
static void phase_set(enum hd_phase p, const char *detail)
{
    char d[16];
    copy_name(d, detail);
    if (hd.phase == p && same(d, hd.phase_detail)) return;
    hd.phase = (uint8_t)p;
    __builtin_memcpy(hd.phase_detail, d, sizeof(d));
    wd_write();
    static char line[160];
    EMIT(line, "[hangdiag] phase=%s detail=%s event=%s ms=%llu", hd_phase_name(p), d[0] ? d : "-",
         hd_event_name((enum hd_event)hd.event), (unsigned long long)g_ticks);
}

/* ---- ICH TCO v1 (Linux iTCO_wdt.c v6.12, sequences copied) ---- */
static int no_reboot(bool set)       /* update_no_reboot_bit_pci */
{
    uint32_t v = cfg_read(LPC, HD_GEN_STS);
    v = set ? v | HD_GEN_STS_NO_REBOOT : v & ~HD_GEN_STS_NO_REBOOT;
    cfg_write(LPC, HD_GEN_STS, v);
    return cfg_read(LPC, HD_GEN_STS) == v ? 0 : -EIO;
}
static int tco_start(void)           /* iTCO_wdt_start */
{
    if (no_reboot(false)) return -EIO;
    outb(hd.tcobase + HD_TCO_RLD, 0x01);
    uint16_t v = cpu_inw(hd.tcobase + HD_TCO1_CNT);
    v &= 0xf7ff;
    cpu_outw(hd.tcobase + HD_TCO1_CNT, v);
    v = cpu_inw(hd.tcobase + HD_TCO1_CNT);
    return (v & HD_TCO1_CNT_TMR_HLT) ? -EIO : 0;
}
static void tco_halt(void)           /* iTCO_wdt_stop */
{
    uint16_t v = cpu_inw(hd.tcobase + HD_TCO1_CNT);
    v |= HD_TCO1_CNT_TMR_HLT;
    cpu_outw(hd.tcobase + HD_TCO1_CNT, v & (uint16_t)~HD_TCO1_CNT_NMI_NOW); /* NMI_NOW is R/WC */
    (void)no_reboot(true);
}
static void tco_ping(void)           /* iTCO_wdt_ping, v1 */
{
    cpu_outw(hd.tcobase + HD_TCO1_STS, HD_TCO1_STS_TIMEOUT);
    outb(hd.tcobase + HD_TCO_RLD, 0x01);
}
static int tco_set_timeout(void)     /* iTCO_wdt_set_timeout, v1 */
{
    uint8_t t;
    if (hd_tco_v1_ticks(HD_TCO_HEARTBEAT_S, &t)) return -EINVAL;
    uint8_t v = inb(hd.tcobase + HD_TCO_TMR);
    v = (uint8_t)((v & 0xc0) | t);
    outb(hd.tcobase + HD_TCO_TMR, v);
    v = inb(hd.tcobase + HD_TCO_TMR);
    if ((v & 0x3f) != t) return -EINVAL;
    hd.tmrval = t;
    return 0;
}
/* fx-hangdiag2: the switches come only from the machine setting
 * C:\SYSTEM\SETTINGS\watchdog.cfg (system_settings.h; the terminal's
 * WATCHDOG writes it). Lead decision 2026-11-22: no BOOT.CFG token (the
 * loader refuses tokens it does not list, src/boot/ciukldr/menu.inc
 * option_tokens), so the kernel reads none: `lapic` and `hangdiag=*` in the
 * boot options are ignored. A key left out keeps the default. */
static int wd_setting(unsigned which)
{
    const struct system_watchdog *w = system_watchdog_settings ? system_watchdog_settings() : 0;
    if (!w) return SYSTEM_WD_DEFAULT;
    return which == 0 ? w->tco : which == 1 ? w->nmi : w->lapic;
}
static bool tco_never(void) { return wd_setting(0) == 0; }
static bool tco_any(void) { return wd_setting(0) == 1; }
static bool nmi_never(void) { return wd_setting(1) == 0; }
static bool lapic_wanted(void) { return wd_setting(2) == 1; }

static void tco_probe(void)
{
    if (!((g_boot.pci_bios & 1) && ((g_boot.pci_bios >> 8) & 1))) return;
    uint32_t id = cfg_read(LPC, 0);
    const struct hd_tco_chip *chip = hd_tco_chip(id);
    if (!chip || (cfg_read(LPC, 8) >> 16) != 0x0601) {
        static char line[96];
        EMIT(line, "[hangdiag] tco absent lpc=%08x", id);
        return;
    }
    /* Linux lpc_ich_init_wdt: ACPIBASE (40h) & ff80h; TCO at +60h, SMI_EN at
     * +30h. Like registry_smi_snapshot, decode is never enabled here. */
    uint32_t raw = cfg_read(LPC, 0x40);
    uint16_t base = (uint16_t)(raw & 0xff80u);
    uint8_t acpi_cntl = (uint8_t)cfg_read(LPC, 0x44);
    static char line[224];
    if (!base || (raw & 0xffff007fu) != 1 || !(acpi_cntl & 0x10)) {
        EMIT(line, "[hangdiag] tco chip=%s undecoded pmbase=%08x acpi_cntl=%02x", chip->name, raw, acpi_cntl);
        return;
    }
    hd.chip = chip; hd.pmbase = base; hd.tcobase = (uint16_t)(base + 0x60); hd.tco_present = true;
    hd.boot_tco1 = cpu_inw(hd.tcobase + HD_TCO1_STS);
    hd.boot_tco2 = cpu_inw(hd.tcobase + HD_TCO2_STS);
    hd.boot_cnt = cpu_inw(hd.tcobase + HD_TCO1_CNT);
    hd.boot_wd = inb(hd.tcobase + HD_TCO_WDSTATUS);
    hd.boot_gen = cfg_read(LPC, HD_GEN_STS);
    hd.boot_smi_en = inl(base + 0x30);
    EMIT(line, "[hangdiag] tco chip=%s qualified=%u tcobase=%04x tco1_sts=%04x tco2_sts=%04x tco1_cnt=%04x wdstatus=%02x gen_sts=%08x smi_en=%08x",
         chip->name, chip->qualified, hd.tcobase, hd.boot_tco1, hd.boot_tco2, hd.boot_cnt, hd.boot_wd, hd.boot_gen, hd.boot_smi_en);
}
static void tco_arm(void)
{
    static char line[200];
    if (!hd.tco_present) return;
    bool wanted = !tco_never() && (hd.chip->qualified || tco_any());
    /* iTCO_wdt_probe: "Check chipset's NO_REBOOT bit". */
    if (no_reboot(false)) {
        hd.tco_refused = true;
        EMIT(line, "[hangdiag] tco refused reason=no_reboot_strap gen_sts=%08x (unable to reset NO_REBOOT flag, device disabled by hardware/BIOS)",
             cfg_read(LPC, HD_GEN_STS));
        return;
    }
    /* turn_SMI_watchdog_clear_off (default 1 >= version 1): TCO_EN -> 0. */
    uint32_t smi = inl(hd.pmbase + 0x30);
    bool cleared = false;
    if (smi & HD_SMI_EN_TCO) { outl(hd.pmbase + 0x30, smi & 0xffffdfffu & ~0x80u); cleared = true; }
    /* Clear out the (probably old) status: v1 TIMEOUT, SECOND_TO, BOOT_STS. */
    cpu_outw(hd.tcobase + HD_TCO1_STS, HD_TCO1_STS_TIMEOUT);
    cpu_outw(hd.tcobase + HD_TCO2_STS, HD_TCO2_STS_SECOND_TO);
    cpu_outw(hd.tcobase + HD_TCO2_STS, HD_TCO2_STS_BOOT);
    bool running = !(cpu_inw(hd.tcobase + HD_TCO1_CNT) & HD_TCO1_CNT_TMR_HLT);
    if (!running) (void)no_reboot(true);   /* iTCO_wdt_set_running false: NO_REBOOT now */
    int e = tco_set_timeout();
    if (!e && wanted) e = tco_start();
    if (e || !wanted) {
        tco_halt();
        EMIT(line, "[hangdiag] tco disarmed chip=%s reason=%s smi_tco_cleared=%u firmware_running=%u",
             hd.chip->name, e ? "start_failed" : tco_never() ? "option" : "unqualified_chipset", cleared, running);
        return;
    }
    hd.tco_armed = true;
    EMIT(line, "[hangdiag] tco armed chip=%s tcobase=%04x heartbeat_s=%u tmr=%u reset_after_s=%u kick_ms=%u soft_reset_ms=%u smi_tco_cleared=%u firmware_running=%u",
         hd.chip->name, hd.tcobase, HD_TCO_HEARTBEAT_S, hd.tmrval, hd_tco_v1_seconds(hd.tmrval), HD_TCO_KICK_MS,
         HD_SOFT_RESET_MS, cleared, running);
}

/* ---- NMI watchdog ---- */
static uint32_t apic_read(uint32_t r) { return hd.apic[r / 4]; }
static void apic_write(uint32_t r, uint32_t v) { hd.apic[r / 4] = v; }
static void counter_load(uint64_t count) { wrmsr(MSR_P6_PERFCTR0, (uint64_t)0 - count); }
static void counter_off(void)
{
    wrmsr(MSR_P6_EVNTSEL0, 0);
    if (hd.apic) apic_write(APIC_LVTPC, APIC_DM_NMI | APIC_LVT_MASKED);
}
/* Linux v2.6.12 init_bsp_APIC (UP, PIC mode: "virtual wire") after
 * clear_local_APIC; only with watchdog.cfg lapic=1 (Linux's "lapic" option;
 * without it, Linux's own default). */
static void virtual_wire(uint32_t maxlvt)
{
    apic_write(APIC_LVTT, APIC_LVT_MASKED);
    apic_write(APIC_LVT0, APIC_DM_EXTINT | APIC_LVT_MASKED);
    apic_write(APIC_LVT1, APIC_DM_NMI | APIC_LVT_MASKED);
    if (maxlvt >= 3) apic_write(APIC_LVTERR, APIC_LVT_MASKED);
    if (maxlvt >= 4) apic_write(APIC_LVTPC, APIC_LVT_MASKED);
    if (maxlvt >= 5) apic_write(APIC_LVTTHMR, APIC_LVT_MASKED);
    apic_write(APIC_TASKPRI, apic_read(APIC_TASKPRI) & ~0xffu);
    uint32_t v = apic_read(APIC_SPIV) & ~0xffu;
    apic_write(APIC_SPIV, v | APIC_SPIV_ENABLED | APIC_SPIV_FOCUS_DISABLED | APIC_SPURIOUS_VECTOR);
    apic_write(APIC_LVT0, APIC_DM_EXTINT);
    apic_write(APIC_LVT1, APIC_DM_NMI);
    if (maxlvt > 3) { apic_write(APIC_ESR, 0); (void)apic_read(APIC_ESR); }
}
static const char *nmi_setup(void)
{
    if (nmi_never()) return "option";
    uint32_t a, b, c, d;
    cpuid(1, &a, &b, &c, &d);
    unsigned family = (a >> 8) & 15u;
    if (__builtin_memcmp(g_cpu_vendor, "GenuineIntel", 12) || family != 6) return "not_p6";
    if (!g_tsc_per_ms) return "no_clock";
    bool lapic = lapic_wanted();
    /* fx-hangdiag2: Linux detect_init_APIC (v2.6.12) order: CPUID first;
     * IA32_APIC_BASE is read only when CPUID reports an APIC or lapic=1
     * asks to re-enable one. */
    if (!(d & (1u << 9)) && !lapic) return "apic_disabled_by_bios";
    uint64_t base = rdmsr(MSR_APICBASE);
    bool forced = false;
    if (!(d & (1u << 9)) || !(base & APICBASE_ENABLE)) {
        /* Linux detect_init_APIC: "Local APIC disabled by BIOS -- you can
         * enable it with "lapic"". With it, P6 is re-enabled in software. */
        if (!lapic) return "apic_disabled_by_bios";
        if (!(base & APICBASE_ENABLE)) {
            base = (base & ~(uint64_t)APICBASE_BASE) | APICBASE_ENABLE | APIC_DEFAULT_PHYS;
            wrmsr(MSR_APICBASE, base);
        }
        cpuid(1, &a, &b, &c, &d);
        if (!(d & (1u << 9))) return "apic_enable_failed";
        forced = true;
    }
    if (!hd.apic) hd.apic = vmm_map_mmio((uint32_t)base & APICBASE_BASE, 4096, true);
    if (!hd.apic) return "apic_unmapped";
    uint32_t maxlvt = (apic_read(APIC_LVR) >> 16) & 0xffu;
    uint32_t spiv = apic_read(APIC_SPIV), lvt0 = apic_read(APIC_LVT0);
    bool wire = (spiv & APIC_SPIV_ENABLED) && (lvt0 & APIC_DM_MASK) == APIC_DM_EXTINT && !(lvt0 & APIC_LVT_MASKED);
    if (maxlvt < 4) return "no_lvtpc";
    if (!wire || forced) {
        /* The firmware does not run the PIC through LINT0: changing the
         * interrupt path needs the explicit lapic=1 switch. */
        if (!lapic) return "apic_not_virtual_wire";
        uint32_t f = irq_save();
        virtual_wire(maxlvt);
        irq_restore(f);
        forced = true;
    }
    hd.nmi_forced = forced;
    hd.cpu_hz = g_tsc_per_ms * 1000u;
    hd.count = hd_p6_count(hd.cpu_hz);
    hd.check_count = hd.cpu_hz / HD_CHECK_HZ;
    hd.hard = (struct hd_hard){ .threshold = hd_hard_threshold(hd.cpu_hz, HD_HARD_THRESH_MS, &hd.period_ms) };
    /* Linux setup_p6_watchdog (v2.6.19), at the check rate first. */
    uint32_t f = irq_save();
    wrmsr(MSR_P6_EVNTSEL0, 0); wrmsr(MSR_P6_EVNTSEL1, 0);
    wrmsr(MSR_P6_PERFCTR0, 0); wrmsr(MSR_P6_PERFCTR1, 0);
    uint32_t evntsel = P6_EVNTSEL_INT | P6_EVNTSEL_OS | P6_EVNTSEL_USR | P6_EVENT_CPU_CLOCKS_NOT_HALTED;
    wrmsr(MSR_P6_EVNTSEL0, evntsel);
    counter_load(hd.check_count);
    hd.watchdog_nmis = 0; hd.nmi_checked = false; hd.nmi_armed_ms = g_ticks; hd.nmi_on = true;
    apic_write(APIC_LVTPC, APIC_DM_NMI);
    wrmsr(MSR_P6_EVNTSEL0, evntsel | P6_EVNTSEL0_ENABLE);
    irq_restore(f);
    return 0;
}
static void nmi_start(void)
{
    static char line[200];
    const char *why = nmi_setup();
    if (why) {
        EMIT(line, "[hangdiag] nmi watchdog off reason=%s", why);
        return;
    }
    EMIT(line, "[hangdiag] nmi watchdog checking source=p6_perfctr0 event=cpu_clk_unhalted lapic=%s cpu_khz=%llu period_ms=%u threshold_nmis=%u thresh_ms=%u",
         hd.nmi_forced ? "lapic_option" : "firmware_virtual_wire", (unsigned long long)(hd.cpu_hz / 1000u), hd.period_ms,
         hd.hard.threshold, HD_HARD_THRESH_MS);
}
/* TCO1_CNT NMI_NOW (290716-001 9.9.8): proves the vector 2 path on the
 * machine itself, with or without a local APIC. */
static void nmi_selftest(void)
{
    static char line[160];
    if (!hd.tco_present || nmi_never()) return;
    uint16_t cnt = cpu_inw(hd.tcobase + HD_TCO1_CNT);
    if (cnt & HD_TCO1_CNT_NMI2SMI) { EMIT(line, "[hangdiag] nmi selftest skipped reason=nmi2smi tco1_cnt=%04x", cnt); return; }
    uint32_t before = hd.selftest_nmis;
    cpu_outw(hd.tcobase + HD_TCO1_CNT, (uint16_t)(cnt | HD_TCO1_CNT_NMI_NOW));
    for (unsigned i = 0; i < 10000 && hd.selftest_nmis == before; i++) io_wait();
    uint16_t left = cpu_inw(hd.tcobase + HD_TCO1_CNT);
    if (left & HD_TCO1_CNT_NMI_NOW) cpu_outw(hd.tcobase + HD_TCO1_CNT, left);   /* R/WC: undelivered, cleared */
    EMIT(line, "[hangdiag] nmi selftest source=tco_nmi_now result=%s", hd.selftest_nmis != before ? "delivered" : "none");
}

/* ---- dumps ---- */
static const char *frame_mode(const struct trap_frame *tf)
{
    if (!tf) return "unknown";
    if (tf->eflags & 0x20000u) return "v86";
    return (tf->cs & 3u) == 3u ? "user" : "kernel";
}
struct dump_buffers { char line[256], text[200], stack[160], sym[200]; };
/* KM12: loaded-module code, symbolized without touching module memory. */
bool kmod_symbolize(uint32_t address, char *out, size_t size) __attribute__((weak));
/* fx-hangdiag2: to_disk false keeps the dump in RAM, serial and the network
 * push. A raw black-box write is an ATA command issued behind the driver's
 * back with a 0.2 s port-poll budget (drivers/ata.c emergency_poll); a drive
 * spun down by its standby timer cannot answer in time, the command stays
 * uncertain and the driver's next command quarantines the whole controller
 * (ata.c failure()). That is acceptable only where the machine does not go
 * on: interrupts off for HD_HARD_THRESH_MS (NMI), or a stall whose TCO kicks
 * are withheld (the reset is scheduled). */
static void disk_if(bool to_disk, const char *line) { if (to_disk) disk(line); }
static void dump(struct dump_buffers *b, const char *kind, const struct trap_frame *tf, uint64_t ms, uint32_t episode,
                 bool to_disk)
{
    struct task *t = g_current;
    uint64_t start = 0; const char *section = "none"; char owner[16] = {0}; uint32_t site = 0;
    if (crit_snapshot) crit_snapshot(&start, &section, owner, &site);
    uint64_t crit_ms = start && g_tsc_per_ms ? (read_tsc_unserialized() - start) / g_tsc_per_ms : 0;
    EMIT(b->line, "[hangdiag] %s ms=%llu eip=%08x cs=%04x mode=%s eflags=%08x task=%s id=%u holds=%u crit=%s crit_owner=%s crit_site=%08x crit_ms=%llu phase=%s detail=%s episode=%u",
         kind, (unsigned long long)ms, tf ? tf->eip : 0u, tf ? tf->cs & 0xffffu : 0u, frame_mode(tf), tf ? tf->eflags : 0u,
         t ? t->name : "none", t ? (unsigned)t->id : 0u, t ? (unsigned)t->preempt_holds : 0u, section, owner[0] ? owner : "-",
         site, (unsigned long long)crit_ms, hd_phase_name((enum hd_phase)hd.phase), hd.phase_detail[0] ? hd.phase_detail : "-", episode);
    disk_if(to_disk, b->line);
    if (tf) {
        EMIT(b->line, "[hangdiag] regs eax=%08x ebx=%08x ecx=%08x edx=%08x esi=%08x edi=%08x ebp=%08x esp=%08x cr2=%08x cr3=%08x",
             tf->eax, tf->ebx, tf->ecx, tf->edx, tf->esi, tf->edi, tf->ebp,
             (tf->cs & 3u) == 3u || (tf->eflags & 0x20000u) ? tf->user_esp : (uint32_t)(uintptr_t)&tf->user_esp,
             read_cr2(), read_cr3());
        disk_if(to_disk, b->line);
    }
    if (t) {
        const struct task *dep = t->depends_on;
        EMIT(b->line, "[hangdiag] task id=%u sys_nr=%u sys_op=%08x sys_inside=%u sys_age_ms=%llu waiting_on=%08x depends_on=%s order=%02x state=%u",
             (unsigned)t->id, t->sys_last_nr, t->sys_last_op, t->sys_inside,
             (unsigned long long)(t->sys_last_tick ? g_ticks - t->sys_last_tick : 0), (uint32_t)(uintptr_t)t->waiting_on,
             dep ? dep->name : "none", t->pager_order, (unsigned)t->state);
        disk_if(to_disk, b->line);
    }
    /* Kernel frames only: the EBP chain inside this task's kernel stack. */
    if (tf && t && t->kstack && !(tf->eflags & 0x20000u) && !(tf->cs & 3u)) {
        uintptr_t lo = (uintptr_t)t->kstack, hi = lo + KSTACK_SIZE, ebp = tf->ebp;
        int at = ksnprintf(b->stack, sizeof(b->stack), "%08x", tf->eip);
        uint32_t frames[9] = { tf->eip };
        unsigned nframes = 1;
        for (unsigned i = 0; i < 8 && at > 0 && at < (int)sizeof(b->stack) - 10; i++) {
            if (ebp < lo || ebp + 8 > hi || (ebp & 3)) break;
            uint32_t next = ((const uint32_t *)ebp)[0], ret = ((const uint32_t *)ebp)[1];
            at += ksnprintf(b->stack + at, sizeof(b->stack) - (size_t)at, ",%08x", ret);
            frames[nframes++] = ret;
            if (next <= ebp) break;
            ebp = next;
        }
        EMIT(b->line, "[hangdiag] stack %s", b->stack);
        disk_if(to_disk, b->line);
        /* KM12: a frame inside a loaded module's text also prints as
         * <NAME>+0x<off> (kmod_symbolize is NMI-safe). */
        if (kmod_symbolize) {
            int sat = 0;
            b->sym[0] = 0;
            for (unsigned i = 0; i < nframes && sat >= 0 && sat < (int)sizeof(b->sym) - 48; i++) {
                char name[40];
                if (!kmod_symbolize(frames[i], name, sizeof(name))) continue;
                sat += ksnprintf(b->sym + sat, sizeof(b->sym) - (size_t)sat, "%s%08x=%s", sat ? "," : "", frames[i], name);
            }
            if (b->sym[0]) { EMIT(b->line, "[hangdiag] stack_modules %s", b->sym); disk_if(to_disk, b->line); }
        }
    }
    hd_display_report report = hd.display;
    if (report && report(b->text, sizeof(b->text), false) > 0) {
        EMIT(b->line, "[hangdiag] display %s", b->text);
        disk_if(to_disk, b->line);
    }
    /* fx-hangdiag2 round 2: the USB topology workers that are busy, waiting
     * or suspended, with their phase and its age (a worker stuck in one
     * phase, as `[usb] worker stuck` names it from 30 s); plain words, no
     * hardware read, so before the push. */
    hd_display_report usb = hd.usb;
    if (usb && usb(b->text, sizeof(b->text), false) > 0) {
        EMIT(b->line, "[hangdiag] usb %s", b->text);
        disk_if(to_disk, b->line);
    }
    unsigned sent = push();
    /* Last: one live read of the engine status through the existing mapping
     * (a hung bus may stall it; everything above has already left). */
    if (report && report(b->text, sizeof(b->text), true) > 0) {
        EMIT(b->line, "[hangdiag] display-live %s pushed=%u", b->text, sent);
        disk_if(to_disk, b->line);
        (void)push();
    }
}

/* ---- NMI ---- */
static struct dump_buffers nmi_buffers;
static void watchdog_nmi(struct trap_frame *tf)
{
    if (!hd.nmi_checked) return;   /* the check rate counts only */
    /* fx-hangdiag2: a soft-lockup dump or push in the PIT interrupt keeps
     * the tick count still while it runs (polled transmit, raw sectors);
     * like Linux touch_nmi_watchdog in its long console loops, it is
     * excused, and the NMI never re-enters the same sinks. */
    if (hd.dumping) { hd_hard_touch(&hd.hard); return; }
    enum hd_hard_event e = hd_hard_nmi(&hd.hard, (uint32_t)g_ticks);
    if (e == HD_HARD_NONE) return;
    uint64_t ms = (uint64_t)hd.hard.stuck * hd.period_ms;
    if (e == HD_HARD_LOCKUP) {
        hd.hard_active = true;
        hd.event = HD_EVENT_LOCKUP; wd_write();
        dump(&nmi_buffers, "hard-lockup", tf, ms, hd.hard.episodes, true);
        return;
    }
    EMIT(nmi_buffers.line, "[hangdiag] hard-lockup still ms=%llu eip=%08x task=%s episode=%u",
         (unsigned long long)ms, tf->eip, g_current ? g_current->name : "none", hd.hard.episodes);
    disk(nmi_buffers.line);
    (void)push();
}
const volatile uint32_t *hangdiag_nmi_counter(void) { return &hd.nmis; }
void hangdiag_nmi(struct trap_frame *tf)
{
    static volatile bool inside;
    if (inside) return;
    inside = true;
    hd.nmis++;
    bool handled = false;
    /* CPU-specific first (Linux default_do_nmi): the counter overflowed when
     * its 40-bit value is no longer negative (v2.6.19 check_bit). */
    if (hd.nmi_on && !(rdmsr(MSR_P6_PERFCTR0) & HD_P6_CHECK_BIT)) {
        handled = true;
        hd.watchdog_nmis++;
        apic_write(APIC_LVTPC, APIC_DM_NMI);   /* "P6 based Pentium M need to re-unmask" */
        watchdog_nmi(tf);
        counter_load(hd.nmi_checked ? hd.count : hd.check_count);
    }
    /* Platform reasons: port 61h (Linux pci_serr_error/io_check_error),
     * then the TCO sources of 290716-001 9.9.6/9.9.8. */
    uint8_t reason = inb(HD_NMI_REASON_PORT);
    if (reason & (HD_NMI_REASON_SERR | HD_NMI_REASON_IOCHK)) {
        handled = true;
        EMIT(nmi_buffers.line, "[hangdiag] nmi reason=%02x %s eip=%08x task=%s", reason,
             reason & HD_NMI_REASON_SERR ? "PCI system error (SERR)" : "IOCK error", tf->eip,
             g_current ? g_current->name : "none");
        if (reason & HD_NMI_REASON_SERR)       /* clear and disable the PCI SERR# line */
            outb(HD_NMI_REASON_PORT, (uint8_t)((reason & HD_NMI_REASON_CLEAR_MASK) | HD_NMI_REASON_CLEAR_SERR));
        if (reason & HD_NMI_REASON_IOCHK) {    /* re-enable the IOCK line after about 2 s */
            uint8_t r = (uint8_t)((reason & HD_NMI_REASON_CLEAR_MASK) | HD_NMI_REASON_CLEAR_IOCHK);
            outb(HD_NMI_REASON_PORT, r);
            for (unsigned i = 0; i < 20000u; i++) { hd_hard_touch(&hd.hard); for (unsigned j = 0; j < 100u; j++) io_wait(); }
            outb(HD_NMI_REASON_PORT, (uint8_t)(r & ~HD_NMI_REASON_CLEAR_IOCHK));
        }
    }
    if (hd.tco_present) {
        uint16_t cnt = cpu_inw(hd.tcobase + HD_TCO1_CNT);
        if (cnt & HD_TCO1_CNT_NMI_NOW) {
            handled = true; hd.selftest_nmis++;
            cpu_outw(hd.tcobase + HD_TCO1_CNT, cnt);   /* R/WC: writing the 1 back clears it */
        }
        uint16_t sts = cpu_inw(hd.tcobase + HD_TCO1_STS) & (HD_TCO1_STS_HUBNMI | HD_TCO1_STS_HUBSERR);
        if (sts) {
            handled = true;
            cpu_outw(hd.tcobase + HD_TCO1_STS, sts);
            EMIT(nmi_buffers.line, "[hangdiag] nmi source=hub tco1_sts=%04x eip=%08x (the memory controller hub reported %s)",
                 sts, tf->eip, sts & HD_TCO1_STS_HUBSERR ? "SERR#" : "an NMI");
        }
    }
    if (!handled && hd.unknown_nmis++ < HD_UNKNOWN_NMI_LOGS)
        EMIT(nmi_buffers.line, "[hangdiag] Uhhuh. NMI received for unknown reason %02x eip=%08x task=%s; continuing",
             reason, tf->eip, g_current ? g_current->name : "none");
    inside = false;
}
void hangdiag_touch(void) { hd_hard_touch(&hd.hard); }
void hangdiag_display_reporter(hd_display_report fn) { hd.display = fn; }
/* KM10.7: the display reporter is the only registration a module can make. */
unsigned hangdiag_references(uint32_t lo, uint32_t hi)
{
    hd_display_report r = hd.display;   /* one read, as the NMI dump does */
    return r && ksync_addr_in((uintptr_t)r, lo, hi);
}
void hangdiag_usb_reporter(hd_display_report fn) { hd.usb = fn; }

/* ---- soft lockup (core/sched_watchdog.c, PIT interrupt) ---- */
static struct dump_buffers irq_buffers;
void hangdiag_soft_lockup(const struct trap_frame *tf, bool first)
{
    uint64_t ms = 0;
    if (sched_watchdog_stalled) (void)sched_watchdog_stalled(g_ticks, &ms);
    hd.dumping = true;
    if (first) {
        hd.event = HD_EVENT_STALL; wd_write();
        hd.soft_dumps++;
        /* fx-hangdiag2: the stall may still end; no raw disk write yet. */
        dump(&irq_buffers, "soft-lockup", tf, ms, sched_watchdog_episodes ? sched_watchdog_episodes() : 0, false);
    } else (void)push();
    hd.dumping = false;
}

/* ---- PIT tick ---- */
static void tick_phase(uint64_t now)
{
    enum hd_phase p = (enum hd_phase)hd.base;
    const char *detail = 0;
    if (hd.forced != 0xff) p = (enum hd_phase)hd.forced;
    else if (hd.base == HD_PHASE_DESKTOP && hd.last_dos && now - hd.last_dos < HD_ACTIVE_MS) p = HD_PHASE_DOS;
    else if (hd.base == HD_PHASE_DESKTOP && hd.last_3d && now - hd.last_3d < HD_ACTIVE_MS) { p = HD_PHASE_3D; detail = hd.task3d; }
    phase_set(p, p == HD_PHASE_DESKTOP || p == HD_PHASE_STARTUP || p == HD_PHASE_BOOT ? hd.detail : detail);
}
void hangdiag_tick(const struct trap_frame *tf)
{
    static char line[224];
    uint64_t now = g_ticks;
    if (hd.hard_active && !hd.hard.stuck) {
        hd.hard_active = false;
        if (hd.event == HD_EVENT_LOCKUP) { hd.event = HD_EVENT_NONE; wd_write(); }
        EMIT(line, "[hangdiag] hard-lockup recovered episode=%u", hd.hard.episodes);
    }
    if (!hd.started || now % HD_TCO_KICK_MS) return;
    /* Linux check_nmi_watchdog: a counter that never fired is turned off;
     * one that did moves to the 1 s period (nmi_hz = 1). */
    if (hd.nmi_on && !hd.nmi_checked && now - hd.nmi_armed_ms >= HD_NMI_CHECK_MS) {
        if (!hd.watchdog_nmis) {
            counter_off(); hd.nmi_on = false;
            EMIT(line, "[hangdiag] nmi watchdog off reason=no_nmi_in_%u_ms (counter not running)", HD_NMI_CHECK_MS);
        } else {
            hd.hard.saved_ticks = (uint32_t)g_ticks; hd.hard.stuck = 0;
            hd.nmi_checked = true;
            EMIT(line, "[hangdiag] nmi watchdog active check_nmis=%u period_ms=%u threshold_nmis=%u", hd.watchdog_nmis,
                 hd.period_ms, hd.hard.threshold);
        }
    }
    uint64_t stall_ms = 0;
    bool stalled = sched_watchdog_stalled && sched_watchdog_stalled(now, &stall_ms);
    if (!stalled && hd.event == HD_EVENT_STALL) { hd.event = HD_EVENT_NONE; wd_write(); }
    if (hd.event_pending != hd.event_logged) {
        hd.event_logged = hd.event_pending;
        EMIT(line, "[hangdiag] event=%s source=%s reason=%s phase=%s", hd_event_name((enum hd_event)hd.event),
             hd.event_source[0] ? hd.event_source : "-", hd.event_reason[0] ? hd.event_reason : "-", hd_phase_name((enum hd_phase)hd.phase));
    }
    tick_phase(now);
    if (!hd.tco_armed || hd.tco_suspended) return;
    enum hd_kick_action a = hd_kick_tick(&hd.kick, now, stalled, stall_ms);
    if (a == HD_KICK) { tco_ping(); hd.kicks++; return; }
    if (a == HD_KICK_WITHHOLD) {
        hd.dumping = true;
        EMIT(line, "[hangdiag] tco kicks withheld reason=sched-stall stall_ms=%llu reset_within_s=%u task=%s",
             (unsigned long long)stall_ms, hd_tco_v1_seconds(hd.tmrval), g_current ? g_current->name : "none");
        disk(line);
        /* fx-hangdiag2: the reset is now scheduled; the stuck context goes
         * to the raw black-box sectors as well (the 10 s dump did not). */
        dump(&irq_buffers, "soft-lockup", tf, stall_ms, sched_watchdog_episodes ? sched_watchdog_episodes() : 0, true);
        hd.dumping = false;
    }
}

/* ---- phases and events ---- */
void hangdiag_phase(enum hd_phase p, const char *detail)
{
    if ((unsigned)p >= HD_PHASE_COUNT) return;
    if (p <= HD_PHASE_DESKTOP && hd.base == (uint8_t)p && hd.started) return;   /* every desktop frame calls */
    if (p <= HD_PHASE_DESKTOP) { hd.base = (uint8_t)p; copy_name(hd.detail, detail); }
    else if (p >= HD_PHASE_SLEEP) hd.forced = (uint8_t)p;
    uint32_t f = irq_save();
    phase_set(hd.forced != 0xff ? (enum hd_phase)hd.forced : p, detail);
    irq_restore(f);
}
void hangdiag_event(enum hd_event e, const char *source, const char *reason)
{
    if ((unsigned)e >= HD_EVENT_COUNT || e == HD_EVENT_NONE) return;
    uint32_t f = irq_save();
    hd.event = (uint8_t)e;
    ksync_copy_text(hd.event_source, sizeof(hd.event_source), source);
    ksync_copy_text(hd.event_reason, sizeof(hd.event_reason), reason);
    hd.event_pending++;
    irq_restore(f);
    wd_write();
}
void hangdiag_note_3d(void)
{
    hd.last_3d = g_ticks;
    if (g_current && __builtin_strncmp(hd.task3d, g_current->name, 15)) copy_name(hd.task3d, g_current->name);
}
void hangdiag_note_dos(void) { hd.last_dos = g_ticks; }

/* ---- sleep, shutdown, stop ---- */
void hangdiag_suspend(void)
{
    uint32_t f = irq_save();
    if (hd.nmi_on) { counter_off(); hd.nmi_on = false; hd.nmi_suspended = true; }
    if (hd.tco_armed && !hd.tco_suspended) { tco_halt(); hd.tco_suspended = true; }
    hd.forced = HD_PHASE_SLEEP;
    phase_set(HD_PHASE_SLEEP, 0);
    irq_restore(f);
}
void hangdiag_resume(void)
{
    if (hd.forced != HD_PHASE_SLEEP) return;
    hd.forced = 0xff;
    if (hd.tco_suspended) {
        uint32_t f = irq_save();
        int e = tco_set_timeout();
        if (!e) e = tco_start();
        hd.tco_suspended = false; hd.kick.last = 0;
        if (e) { hd.tco_armed = false; tco_halt(); }
        irq_restore(f);
        static char line[96];
        EMIT(line, "[hangdiag] tco resume result=%d", e);
    }
    if (hd.nmi_suspended) { hd.nmi_suspended = false; nmi_start(); }
}
/* fx-hangdiag2 (directive item 2): both detectors stop here, at the point of
 * no return, before the remaining shutdown stages, as Linux stops watchdogs
 * in kernel_restart_prepare before device_shutdown (reboot notifier,
 * drivers/watchdog/watchdog_core.c). A restart's stages stay bounded by
 * call 73's own restart watchdog (POWER_RESTART_WATCHDOG_MS). */
void hangdiag_shutdown(bool off)
{
    uint32_t f = irq_save();
    hd.event = HD_EVENT_NONE;
    hd.forced = (uint8_t)(off ? HD_PHASE_SHUTDOWN : HD_PHASE_RESTART);
    phase_set((enum hd_phase)hd.forced, 0);
    hangdiag_stop("shutdown");
    irq_restore(f);
}
/* Interrupts off: kernel_reboot, the fatal screen, a soft-off. Linux
 * watchdog_stop_on_reboot; the NMI source goes too (Linux disables the
 * local APIC NMI before a restart). A restart that was not orderly keeps
 * its phase and event; the fatal screen records the event. */
void hangdiag_stop(const char *why)
{
    /* fx-hangdiag2: also called as a task (power.c soft-off and "safe to
     * turn off" ends): no PIT kick may run between the halt and the flag.
     * The NMI flag drops before the counter, so a late watchdog NMI never
     * re-unmasks LVTPC. */
    uint32_t f = irq_save();
    bool fatal = why && same(why, "fatal");
    if (why && same(why, "reboot") && !hd.reboot_stopped) {
        hd.reboot_stopped = true; hd.reboot_phase = hd.phase;
        hd.reboot_tco = hd.tco_armed && !hd.tco_suspended; hd.reboot_nmi = hd.nmi_on;
    }
    if (hd.nmi_on) { hd.nmi_on = false; counter_off(); }
    hd.nmi_suspended = false;
    if (fatal) hd.event = HD_EVENT_FATAL;
    else if (why && same(why, "reboot") && hd.event == HD_EVENT_NONE && hd.phase != HD_PHASE_SHUTDOWN)
        hd.phase = HD_PHASE_RESTART;
    wd_write();
    if (hd.tco_armed) { hd.tco_armed = false; tco_halt(); }
    hd.tco_suspended = false;
    irq_restore(f);
}
/* fx-hangdiag2: kernel_reboot_pci_only returned (no qualified hard reset,
 * or the write did not take) and the machine runs on, e.g. power.c's forced
 * restart refused with the reset-button message: the detectors a "reboot"
 * stop turned off are armed again and the phase is restored, so the rest of
 * the session is not left without its reset of last resort. */
void hangdiag_reboot_returned(void)
{
    uint32_t f = irq_save();
    if (!hd.reboot_stopped) { irq_restore(f); return; }
    hd.reboot_stopped = false;
    hd.phase = hd.reboot_phase; wd_write();
    int e = 0;
    if (hd.reboot_tco && hd.tco_present) {
        e = tco_set_timeout();
        if (!e) e = tco_start();
        if (e) tco_halt(); else hd.tco_armed = true;
        hd.kick.last = 0;
    }
    irq_restore(f);
    static char line[96];
    EMIT(line, "[hangdiag] reset returned tco=%s nmi=%u", !hd.reboot_tco ? "off" : e ? "failed" : "armed", hd.reboot_nmi);
    if (hd.reboot_nmi) nmi_start();
}
/* fx-hangdiag2: the qualification's deliberate lockups (abi.h
 * CIUKI_RECOVERY_HANG_PROVOKE; proc/syscalls_recovery.c checked the
 * administrator). Refused unless the TCO is armed: a provoked hang must end
 * in the reset of last resort. Dirty data is written first by the standby
 * flush (storage_sync_bounded: durable, mounts kept, so the next start sees
 * an improper shutdown as after any hang; the shutdown flush would refuse
 * while files are open, after closing the boot log). Any flush result but
 * success refuses (the machine runs on). The queued network log goes out,
 * then SOFT spins with interrupts on and no scheduling point (the kernel is
 * not preemptible: every waiter starves), HARD with interrupts off. */
#ifndef HANGDIAG_SPIN
#define HANGDIAG_SPIN() __asm__ volatile("pause" ::: "memory")
#endif
#define HD_PROVOKE_FLUSH_MS 10000u
#define HD_PROVOKE_NETLOG_MS 1000u
int hangdiag_provoke(uint32_t kind)
{
    if (kind != CIUKI_HANG_PROVOKE_SOFT && kind != CIUKI_HANG_PROVOKE_HARD) return -EINVAL;
    if (!hd.tco_armed || hd.tco_suspended) return -ENODEV;
    bool soft = kind == CIUKI_HANG_PROVOKE_SOFT;
    static char line[200];
    EMIT(line, "[hangdiag] provoke kind=%s tco=armed nmi=%s reset_expected_s=%u task=%s stage=storage",
         soft ? "soft" : "hard", hd.nmi_on && hd.nmi_checked ? "active" : "off",
         (soft ? HD_SOFT_RESET_MS / 1000u : 0u) + hd_tco_v1_seconds(hd.tmrval), g_current ? g_current->name : "none");
    int e = -ENOTSUP;
    uint64_t end = deadline_after_ms(HD_PROVOKE_FLUSH_MS);
    if (storage_sync_bounded)
        while ((e = storage_sync_bounded(end)) == -EAGAIN && !deadline_passed(end)) task_sleep_ms(10);
    if (e) {
        EMIT(line, "[hangdiag] provoke refused stage=storage result=%d", e);
        return e == -EBUSY || e == -ENOTSUP ? e : e == -EAGAIN || deadline_passed(end) ? -ETIMEDOUT : -EIO;
    }
    EMIT(line, "[hangdiag] provoke start kind=%s storage=%d", soft ? "soft" : "hard", e);
    if (netlog_flush) (void)netlog_flush(HD_PROVOKE_NETLOG_MS);
    if (!soft) (void)irq_save();
    for (;;) HANGDIAG_SPIN();
}
/* fx-hangdiag2: panic entry (core/output.c, interrupts already off). The
 * panic's own records and polled flush run next with interrupts off: the NMI
 * detector stops so no lockup dump re-enters them (netlog_panic_flush,
 * blackbox_panic). The TCO stays armed: a panic path that hangs before the
 * fatal screen (which stops it) is reset about HD_TCO_HEARTBEAT_S after the
 * last kick; a nested panic halts for good and is reset the same way. */
void hangdiag_panic(void)
{
    uint32_t f = irq_save();
    if (hd.nmi_on) { hd.nmi_on = false; counter_off(); }
    hd.event = HD_EVENT_FATAL;
    wd_write();
    irq_restore(f);
}

/* ---- start and report ---- */
static void previous_boot(void)
{
    size_t n = 0;
    const char *replay = blackbox_replay ? blackbox_replay(&n) : 0;
    hd_prev_parse(replay, n, &hd.prevlog);
    hd_prev_classify(hd.boot_tco2, hd.boot_wd, hd.tco_present, &hd.prevlog, &hd.prev);
    hd_prev_text(&hd.prev, &hd.prevlog, hd.prev_text, sizeof(hd.prev_text));
    hd.prev_valid = true;
    static char line[256];
    EMIT(line, "[hangdiag] previous boot: %s end=%u phase=%s event=%s second_to=%u boot_sts=%u wdstatus=%02x log_phase=%s log_armed=%u",
         hd.prev_text, (unsigned)hd.prev.end, hd_phase_name(hd.prev.phase), hd_event_name(hd.prev.event),
         (hd.boot_tco2 & HD_TCO2_STS_SECOND_TO) != 0, hd.prev.boot_sts, hd.boot_wd,
         hd.prevlog.phase_found ? hd.prevlog.phase : "-", hd.prevlog.armed);
}
void hangdiag_start(void)
{
    if (hd.started) return;
    tco_probe();
    previous_boot();      /* reads the resume-well registers before tco_arm clears them */
    hd.phase = HD_PHASE_BOOT; hd.base = HD_PHASE_BOOT;
    tco_arm();
    nmi_selftest();
    nmi_start();
    hd.started = true;
    hangdiag_phase(HD_PHASE_STARTUP, 0);
}
bool hangdiag_previous(struct hd_prev *out)
{
    if (!hd.prev_valid) return false;
    *out = hd.prev;
    return true;
}
void hangdiag_report(struct ciuki_hang_report *r)
{
    __builtin_memset(r, 0, sizeof(*r));
    r->version = CIUKI_HANG_VERSION; r->size = sizeof(*r);
    if (hd.prev_valid) {
        r->flags |= CIUKI_HANG_VALID;
        r->end = hd.prev.end == HD_END_CLEAN ? CIUKI_HANG_END_CLEAN : hd.prev.end == HD_END_WATCHDOG ?
            CIUKI_HANG_END_WATCHDOG : hd.prev.end == HD_END_UNCLEAN ? CIUKI_HANG_END_UNCLEAN : CIUKI_HANG_END_UNKNOWN;
        r->phase = hd.prev.phase; r->event = hd.prev.event;
        if (hd.prev.boot_sts) r->flags |= CIUKI_HANG_BOOT_STS;
        __builtin_memcpy(r->text, hd.prev_text, sizeof(r->text));
        r->text[sizeof(r->text) - 1] = 0;
    }
    if (hd.tco_armed) r->flags |= CIUKI_HANG_TCO;
    if (hd.nmi_on && hd.nmi_checked) r->flags |= CIUKI_HANG_NMI;
    r->lockups = hd.hard.episodes;
    r->stalls = sched_watchdog_episodes ? sched_watchdog_episodes() : 0;
}
