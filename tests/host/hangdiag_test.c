/* fx-hangdiag: the lockup detectors on a simulated T23 (core/hangdiag.c and
 * core/hangdiag_model.c, with the real netlog queue for the polled push).
 * The simulated machine: an ICH3-M LPC bridge (PCI configuration through
 * CF8h/CFCh, PMBASE 1000h, SMI_EN 0000402bh as read on the owner's T23),
 * its TCO v1 timer counting in 0.6 s ticks with TIMEOUT, SECOND_TO_STS,
 * NO_REBOOT and the resume-well WDSTATUS, port 61h, a P6 performance
 * counter (32-bit writes sign-extended to 40 bits) and a local APIC page.
 * Cases: the model (P6 period, NMI lockup rule, TCO v1 arithmetic, kick
 * policy, breadcrumb, previous-boot classification and text); a stuck CPU
 * with interrupts off (NMI dump, polled push, raw black-box sectors, the
 * TCO reset about 30 s after the last kick, and the next boot's report);
 * a stalled scheduler (dump at the emergency, kicks withheld at 30 s, the
 * reset); a GPU engine hang event; a healthy machine that is never reset;
 * the counter that never fires (QEMU TCG); a BIOS-disabled APIC with and
 * without watchdog.cfg lapic=1; the NMI_NOW self-test; SERR and unknown NMIs; sleep;
 * an orderly restart and a fatal screen; a NO_REBOOT strap.
 * Build: tests/host/hangdiag_test.c + core/hangdiag_model.c + core/netlog.c
 * with -DNETLOG_HOST (scripts/test/host_kernel_tests.sh).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <sys/types.h>
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/arch.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); dump_log(); exit(1); } } while (0)
static char log_text[1 << 20];
static size_t log_used;
static void dump_log(void) { fwrite(log_text, 1, log_used, stderr); }

/* ---- <ciuki/cpu.h> replaced by the simulated machine ---- */
#define CIUKI_CPU_H 1
void hangdiag_nmi(struct trap_frame *);
static struct {
    uint32_t cf8, gen_sts, smi_en;
    bool strap_no_reboot;
    uint8_t cur, tmr, wd, reason;
    uint16_t tco1_sts, tco2_sts, tco1_cnt;
    unsigned resets, sub_ms;
    bool nmi_now_delivers, reset_pending;
    uint64_t apicbase, perfctr, evntsel;
    bool pmu_absent;                    /* QEMU TCG: counter MSR writes are ignored */
    uint32_t lpc_id;
    bool apic_cpuid;
    unsigned port61_writes;
} hw;
static struct trap_frame nmi_frame;
static uint32_t eflags_now = 0x202;
static uint64_t tsc_now;
static uint32_t cfg_value(uint32_t a)
{
    if ((a & 0x80ffff00u) != (0x80000000u | 31u << 11)) return 0xffffffffu;
    switch (a & 0xfc) {
    case 0x00: return hw.lpc_id;
    case 0x08: return 0x06010002u;
    case 0x40: return 0x00001001u;
    case 0x44: return 0x00000010u;
    case 0xd4: return hw.gen_sts;
    default: return 0;
    }
}
static inline uint32_t inl(uint16_t p)
{
    if (p == 0xcf8) return hw.cf8;
    if (p == 0xcfc) return cfg_value(hw.cf8);
    if (p == 0x1030) return hw.smi_en;
    return 0xffffffffu;
}
static inline void outl(uint16_t p, uint32_t v)
{
    if (p == 0xcf8) { hw.cf8 = v; return; }
    if (p == 0xcfc && (hw.cf8 & 0x80ffffffu) == (0x80000000u | 31u << 11 | 0xd4)) {
        hw.gen_sts = hw.strap_no_reboot ? v | 2u : v;   /* "can not be set to 0 ... if the strap is set" */
        return;
    }
    if (p == 0x1030) hw.smi_en = v;
}
static inline uint8_t inb(uint16_t p)
{
    switch (p) {
    case 0x61: return hw.reason;
    case 0x1060: return hw.cur;
    case 0x1061: return hw.tmr;
    case 0x106e: return hw.wd;
    default: return 0xff;
    }
}
static inline void outb(uint16_t p, uint8_t v)
{
    switch (p) {
    case 0x61:
        hw.port61_writes++;
        if (v & 0x04) hw.reason &= (uint8_t)~0x80u;
        if (v & 0x08) hw.reason &= (uint8_t)~0x40u;
        return;
    case 0x1060: hw.cur = hw.tmr & 0x3f; return;          /* any write reloads */
    case 0x1061: if ((v & 0x3f) >= 4) hw.tmr = v; return;  /* 0h-3h ignored */
    case 0x106e: hw.wd = v; return;
    default: return;
    }
}
static inline uint16_t cpu_inw(uint16_t p)
{
    if (p == 0x1064) return hw.tco1_sts;
    if (p == 0x1066) return hw.tco2_sts;
    if (p == 0x1068) return hw.tco1_cnt;
    return 0xffff;
}
static inline void cpu_outw(uint16_t p, uint16_t v)
{
    if (p == 0x1064) { hw.tco1_sts &= (uint16_t)~(v & 0x1f0eu); return; }
    if (p == 0x1066) { hw.tco2_sts &= (uint16_t)~(v & 0x0006u); return; }
    if (p == 0x1068) {
        bool now_was = hw.tco1_cnt & 0x100;
        hw.tco1_cnt = (uint16_t)((hw.tco1_cnt & 0x100) | (v & 0x0a00u));
        if ((v & 0x100) && now_was) hw.tco1_cnt &= (uint16_t)~0x100u;  /* R/WC */
        else if ((v & 0x100) && !now_was) {
            hw.tco1_cnt |= 0x100;
            if (hw.nmi_now_delivers) hangdiag_nmi(&nmi_frame);
        }
    }
}
static inline void io_wait(void) {}
static inline uint64_t rdmsr(uint32_t m)
{
    if (m == 0x1b) return hw.apicbase;
    if (m == 0xc1) return hw.perfctr;
    if (m == 0x186) return hw.evntsel;
    return 0;
}
static inline void wrmsr(uint32_t m, uint64_t v)
{
    if (m == 0x1b) { hw.apicbase = v; if (v & 0x800) hw.apic_cpuid = true; }
    if (m == 0xc1) { uint32_t lo = (uint32_t)v; hw.perfctr = (lo & 0x80000000u) ? (0xff00000000ull | lo) : lo; }
    if (m == 0x186 && !hw.pmu_absent) hw.evntsel = v;
}
static inline void cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    *a = leaf == 1 ? 0x6b1u : 0; *b = *c = 0;
    *d = leaf == 1 ? (1u << 4) | (hw.apic_cpuid ? 1u << 9 : 0) : 0;
}
static inline uint32_t read_cr2(void) { return 0x00438000u; }
static inline uint32_t read_cr3(void) { return 0x00123000u; }
static inline __attribute__((unused)) uint32_t read_eflags(void) { return eflags_now; }
static inline uint64_t read_tsc_unserialized(void) { return tsc_now; }
static inline uint32_t irq_save(void) { uint32_t f = eflags_now; eflags_now &= ~0x200u; return f; }
static inline void irq_restore(uint32_t f) { if (f & 0x200u) eflags_now |= 0x200u; }

/* ---- kernel services ---- */
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/boot_info.h>
#include <ciuki/netlog.h>
#include <ciuki/hangdiag.h>
#include <ciuki/timing.h>
#include <ciuki/mm.h>
#include <ciuki/bootlog.h>
#include <ciuki/blackbox.h>
#include <ciuki/sched_watchdog.h>
#include <ciuki/abi.h>
#include <ciuki/system_settings.h>
/* fx-hangdiag2: the stall watchdog's own state machine (pure part). */
#define SCHED_WD_HOST 1
#include "../../src/kernel/core/sched_watchdog.c"
volatile uint64_t g_ticks;
struct task *g_current;
struct ciuki_boot_info g_boot;
char g_cpu_vendor[13] = "GenuineIntel";
uint64_t g_tsc_per_ms = 1133000;   /* the T23's 1.13 GHz Pentium III-M */
static uint32_t apic_page[1024];
void *vmm_map_mmio(uint32_t phys, uint32_t bytes, bool uncached)
{ (void)uncached; return phys == 0xfee00000u && bytes == 4096 ? apic_page : 0; }
int ksnprintf(char *b, size_t n, const char *f, ...) { va_list a; va_start(a, f); int r = vsnprintf(b, n, f, a); va_end(a); return r; }
void bootlog_capture(const char *s, size_t n)
{
    CHECK(log_used + n < sizeof(log_text));
    memcpy(log_text + log_used, s, n); log_used += n;
    netlog_capture(s, n, false, false);   /* core/bootlog.c capture() feeds netlog first */
}
void serial_write(const char *s, size_t n) { (void)s; (void)n; }
static char bb_ram[1 << 18], bb_disk[1 << 16], replay[1 << 16];
static size_t bb_ram_used, bb_disk_used, replay_used;
static unsigned bb_sectors;
void blackbox_capture(const char *s, size_t n)
{ if (bb_ram_used + n < sizeof(bb_ram)) { memcpy(bb_ram + bb_ram_used, s, n); bb_ram_used += n; } }
static void (*slow_disk)(void);         /* fx-hangdiag2: a drive that takes seconds */
void blackbox_panic(const char *s, size_t n)
{
    CHECK(!(eflags_now & 0x200));         /* emergency writes only with interrupts off */
    if (slow_disk) { void (*f)(void) = slow_disk; slow_disk = 0; f(); }
    if (n > 480) n = 480;
    if (bb_disk_used + n < sizeof(bb_disk)) { memcpy(bb_disk + bb_disk_used, s, n); bb_disk_used += n; }
    bb_sectors++;
}
const char *blackbox_replay(size_t *n) { *n = replay_used; return replay; }
static unsigned display_reports, display_live;
static int display_report(char *out, size_t cap, bool live)
{
    display_reports++;
    if (live) { display_live++; return snprintf(out, cap, "driver=savage status_reg=48c60 status=07e00012 fifo_used=18 event=0000beef idle=0"); }
    return snprintf(out, cap, "driver=savage active=1 quarantined=0 cpu_safe=0 event_pending=1 tag=beef status=07e00012 raw=07e00012 event=0000beee reason=- fifo_used=18 drm=1/40/41 r3d_hang=0 timeouts=0");
}
void crit_snapshot(uint64_t *start, const char **section, char owner[16], uint32_t *site)
{
    *start = tsc_now ? tsc_now - 12 * g_tsc_per_ms : 0; *section = "irq_save"; *site = 0xc0155555u;
    memset(owner, 0, 16); strcpy(owner, "savage3d_fence");
}
static bool stalled; static uint64_t stall_since;
/* fx-hangdiag2: or the real sched_wd state machine, driven by run() as
 * core/sched_watchdog.c's timer-interrupt glue drives it (sched_step). */
static struct sched_wd swd; static bool swd_on;
bool sched_watchdog_stalled(uint64_t now, uint64_t *ms)
{
    if (swd_on) {
        bool st = swd.armed && swd.stalled;
        if (ms) *ms = st && now >= swd.since ? now - swd.since : 0;
        return st;
    }
    if (ms) *ms = stalled ? now - stall_since : 0;
    return stalled;
}
uint32_t sched_watchdog_episodes(void) { return swd_on ? swd.episodes : 1; }
static bool restart_fenced;   /* core/power_stage.c: past a restart's point of no return */
bool power_watchdog_armed(void) { return restart_fenced; }

/* fx-hangdiag2: watchdog.cfg as system_settings.c publishes it, the
 * shutdown storage flush and the network-log flush of a provoked lockup, and
 * the provoked spin itself (it never returns: the test runs the machine
 * until the TCO resets it, then jumps back). */
static struct system_watchdog wd_cfg = {SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT, SYSTEM_WD_DEFAULT};
static bool wd_cfg_present;
const struct system_watchdog *system_watchdog_settings(void) { return wd_cfg_present ? &wd_cfg : 0; }
/* A watchdog.cfg read at this boot (machine() starts without one). */
#define D SYSTEM_WD_DEFAULT
static void cfg(int tco, int nmi, int lapic)
{
    wd_cfg = (struct system_watchdog){(int8_t)tco, (int8_t)nmi, (int8_t)lapic}; wd_cfg_present = true;
}
/* The standby flush (core/storage_power.c): -EAGAIN while pending, then the
 * result, at most 10 s after the request (absolute PIT milliseconds). */
static int storage_result; static unsigned storage_syncs, storage_polls, netlog_flushes;
static void run(unsigned ms, bool pit);
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
bool deadline_passed(uint64_t deadline) { return g_ticks >= deadline; }
void task_sleep_ms(uint32_t ms) { run(ms, true); }
static uint64_t storage_asked;
int storage_sync_bounded(uint64_t end)
{
    CHECK(eflags_now & 0x200);
    if (!storage_polls++) { storage_syncs++; storage_asked = g_ticks; }
    CHECK(end - storage_asked == 10000u);
    if (g_ticks >= end) return -ETIMEDOUT;              /* as -VFS_ETIMEOUT on expiry */
    if (storage_result == -EAGAIN) return -EAGAIN;     /* never completes: the 10 s bound */
    return storage_polls < 4 ? -EAGAIN : storage_result;
}
int netlog_flush(uint32_t timeout_ms) { CHECK(timeout_ms == 1000u); netlog_flushes++; return 0; }
static void provoke_spin(void);
#define HANGDIAG_SPIN() provoke_spin()
/* ---- the module under test ---- */
#include "../../src/kernel/core/hangdiag.c"
/* fx-kmod KM12: a module's text addresses are named <NAME>+0x<off>; the kernel
 * (kmod.c, lane loader) provides this NMI-safe lookup, here a fixed range. */
static bool sym_on;
bool kmod_symbolize(uint32_t address, char *out, size_t size)
{
    if (!sym_on || address < 0xc0111000u || address >= 0xc0112000u) return false;
    snprintf(out, size, "FAKE.CKM+0x%x", (unsigned)(address - 0xc0111000u));
    return true;
}

/* ---- polled NIC transmit (netlog panic path) ---- */
static unsigned frames;
static char sent[1 << 18]; static size_t sent_used;
int netif_emergency_transmit(unsigned index, const void *frame, unsigned length)
{
    CHECK(!index && !(eflags_now & 0x200) && length > 42);
    const char *payload = (const char *)frame + 42;
    size_t n = length - 42;
    if (sent_used + n + 1 < sizeof(sent)) { memcpy(sent + sent_used, payload, n); sent_used += n; sent[sent_used++] = '\n'; }
    frames++;
    return 0;
}
static const struct netlog_route route = { .valid = true, .index = 0,
    .src_mac = {2, 0, 0, 0, 0, 2}, .dst_mac = {2, 0, 0, 0, 0, 1}, .src_ip = 0x7b01a8c0, .dst_ip = 0xd201a8c0,
    .src_port = 5514, .dst_port = 5514, .hostname = "ciukios", .utc_ms_base = -1 };

/* ---- simulation ---- */
static struct task game = { .id = 440, .name = "quake3.e", .state = T_RUNNING };
static uint8_t *game_stack;
/* <sys/mman.h> clashes with abi.h's PROT_*; Linux x86-64 values: PROT_READ |
 * PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT (the fake kernel stack
 * must fit the 32-bit EBP of the frame). */
void *mmap(void *, size_t, int, int, int, off_t);
#define HOST_PROT_RW 3
#define HOST_MAP_LOW32 (0x02 | 0x20 | 0x40)
static struct trap_frame stuck;
static unsigned nmi_ms;
static void machine(bool apic_on, const char *options)
{
    memset(&hw, 0, sizeof(hw));
    wd_cfg = (struct system_watchdog){D, D, D}; wd_cfg_present = false;   /* no watchdog.cfg */
    hw.gen_sts = 0x00000f02u;          /* NO_REBOOT strap value as an example */
    hw.smi_en = 0x0000402bu; hw.tmr = 4; hw.cur = 4; hw.tco1_cnt = 0x0800;
    hw.apicbase = 0xfee00000u | (apic_on ? 0x900u : 0x100u); hw.apic_cpuid = apic_on;
    hw.nmi_now_delivers = true; hw.lpc_id = 0x248c8086u;
    memset(apic_page, 0, sizeof(apic_page));
    apic_page[0x30 / 4] = 0x00040011u;  /* P6: version 11h, maxlvt 4 */
    if (apic_on) { apic_page[0xf0 / 4] = 0x10fu; apic_page[0x350 / 4] = 0x700u; apic_page[0x360 / 4] = 0x400u; }
    memset(&g_boot, 0, sizeof(g_boot));
    g_boot.pci_bios = 1u | 1u << 8;
    snprintf(g_boot.options, sizeof(g_boot.options), "%s", options ? options : "");
}
/* A fresh boot: the module's state, the logs; the resume well survives. */
static void boot(void)
{
    memset(&hd, 0, sizeof(hd)); hd.forced = 0xff;
    log_used = 0; bb_ram_used = 0; bb_disk_used = 0; bb_sectors = 0; frames = 0; sent_used = 0;
    display_reports = display_live = 0;
    stalled = false; eflags_now = 0x202; g_ticks = 1000; tsc_now = 0; nmi_ms = 0;
    swd_on = false; slow_disk = 0; storage_syncs = storage_polls = netlog_flushes = 0; storage_result = 0;
    netlog_reset();
    struct netlog_config c = { NETLOG_UNICAST, 5514, 0xd201a8c0, 0 };
    CHECK(!netlog_configure(&c, 0, 0));
    netlog_set_route(&route); netlog_set_boot_id("40b6a4072311767a");
    g_current = &game;
    hangdiag_display_reporter(display_report);   /* as the Savage owner does when it maps MMIO */
}
static bool logged(const char *s) { log_text[log_used] = 0; return strstr(log_text, s) != 0; }
static const char *line_of(const char *s)
{
    static char out[512];
    log_text[log_used] = 0;
    const char *p = strstr(log_text, s);
    if (!p) return "(missing)";
    size_t n = strcspn(p, "\n"); if (n >= sizeof(out)) n = sizeof(out) - 1;
    memcpy(out, p, n); out[n] = 0; return out;
}
/* One TCO tick of 0.6 s (290716-001 9.9.3, 9.9.6, 9.9.7). */
static void tco_tick(void)
{
    if (hw.tco1_cnt & 0x0800) return;
    if (hw.cur) { hw.cur--; if (hw.cur) return; }
    if (!(hw.tco1_sts & 0x0008)) { hw.tco1_sts |= 0x0008; hw.cur = hw.tmr & 0x3f; return; }
    if (hw.tco2_sts & 0x0002) return;     /* third timeout: no further reboot */
    hw.tco2_sts |= 0x0002;
    if (!(hw.gen_sts & 2u)) { hw.resets++; hw.reset_pending = true; }
}
/* One watchdog NMI: the counter overflowed (bit 39 clear). */
static void fire_nmi(const struct trap_frame *tf)
{
    hw.perfctr = 7;
    struct trap_frame copy = *tf;
    uint32_t f = eflags_now; eflags_now &= ~0x200u;   /* interrupt gate */
    hangdiag_nmi(&copy);
    eflags_now = f;
}
/* Wall-clock milliseconds; the PIT (and the scheduler tick) only if pit.
 * A live counter (EVNTSEL0 EN, LVTPC unmasked) overflows once per second
 * of busy CPU, as on the T23 at 1.13 GHz; at the check rate every 100 ms
 * stands for the 1 ms overflows. */
/* fx-hangdiag2: one task runs kernel code and gives the CPU away every
 * swd_yield_ms (an ATA wait, fs_service, kpreempt_point; 0: never) with
 * swd_waiters ready tasks behind it; the oldest waiter has waited since the
 * last switch. Same order as arch/pic_pit.c timer_irq: the stall watchdog,
 * then hangdiag_tick. */
static uint32_t swd_switches; static unsigned swd_yield_ms, swd_waiters; static uint64_t swd_last_switch;
static void sched_on(unsigned yield_ms, unsigned waiters)
{
    swd_on = true; swd = (struct sched_wd){0}; swd_switches = 0;
    swd_yield_ms = yield_ms; swd_waiters = waiters; swd_last_switch = g_ticks;
}
static void sched_step(void)
{
    if (swd_yield_ms && g_ticks - swd_last_switch >= swd_yield_ms) { swd_switches++; swd_last_switch = g_ticks; }
    struct sched_wd_sample smp = { .now = g_ticks, .switches = swd_switches, .calls = 0, .task_id = game.id, .idle = false };
    enum sched_wd_event e = sched_wd_tick(&swd, &smp);
    if (e != SCHED_WD_CHECK) return;
    e = sched_wd_waiters(&swd, g_ticks, swd_waiters, g_ticks - swd_last_switch);
    if (e == SCHED_WD_EMERGENCY || e == SCHED_WD_STILL) hangdiag_soft_lockup(&stuck, e == SCHED_WD_EMERGENCY);
}
static void run(unsigned ms, bool pit)
{
    for (unsigned i = 0; i < ms && !hw.reset_pending; i++) {
        tsc_now += g_tsc_per_ms;
        if (pit) {
            g_ticks++;
            uint32_t f = irq_save();
            if (swd_on) sched_step();
            hangdiag_tick(&stuck);
            irq_restore(f);
        }
        if (++hw.sub_ms == 600) { hw.sub_ms = 0; tco_tick(); }
        bool live = (hw.evntsel & (1u << 22)) && !(apic_page[0x340 / 4] & 0x10000u);
        if (live && ++nmi_ms >= (hd.nmi_checked ? 1000u : 100u)) { nmi_ms = 0; fire_nmi(&stuck); }
    }
}
static void stuck_frame(void)
{
    memset(&stuck, 0, sizeof(stuck));
    if (!game_stack) {
        void *m = mmap(0, KSTACK_SIZE, HOST_PROT_RW, HOST_MAP_LOW32, -1, 0);
        CHECK(m != (void *)-1 && (uintptr_t)m + KSTACK_SIZE <= 0xffffffffu);
        game_stack = m;
    }
    uint32_t *f0 = (uint32_t *)(game_stack + 0x7000), *f1 = (uint32_t *)(game_stack + 0x7100);
    f0[0] = (uint32_t)(uintptr_t)f1; f0[1] = 0xc0111111u;
    f1[0] = 0; f1[1] = 0xc0222222u;
    game.kstack = game_stack;
    stuck.eip = 0xc0123456u; stuck.cs = 0x08; stuck.eflags = 0x46;
    stuck.ebp = (uint32_t)(uintptr_t)f0;
    stuck.eax = 0x11; stuck.ebx = 0x22;
    game.sys_last_nr = 74; game.sys_last_op = 514; game.sys_inside = true; game.sys_last_tick = 900;
}

/* ---- model ---- */
static void model(void)
{
    uint32_t period;
    CHECK(hd_p6_count(1133000000ull) == 1133000000ull && hd_p6_count(3000000000ull) == 0x7fffffffull);
    CHECK(hd_hard_threshold(1133000000ull, 10000, &period) == 10 && period == 1000);
    CHECK(hd_hard_threshold(3000000000ull, 10000, &period) == 14 && period == 715);
    CHECK(hd_hard_threshold(0, 10000, &period) == 0 && period == 0);
    struct hd_hard w = { .threshold = 10 };
    for (unsigned t = 1; t < 50; t++) CHECK(hd_hard_nmi(&w, t) == HD_HARD_NONE);   /* ticks move */
    for (unsigned i = 1; i < 10; i++) CHECK(hd_hard_nmi(&w, 49) == HD_HARD_NONE);
    CHECK(hd_hard_nmi(&w, 49) == HD_HARD_LOCKUP && w.episodes == 1);
    for (unsigned i = 1; i < 10; i++) CHECK(hd_hard_nmi(&w, 49) == HD_HARD_NONE);
    CHECK(hd_hard_nmi(&w, 49) == HD_HARD_STILL);
    CHECK(hd_hard_nmi(&w, 50) == HD_HARD_NONE && w.stuck == 0);
    hd_hard_touch(&w);
    for (unsigned i = 0; i < 10; i++) CHECK(hd_hard_nmi(&w, 50) == HD_HARD_NONE);     /* touched: one excused */
    CHECK(hd_hard_nmi(&w, 50) == HD_HARD_LOCKUP && w.episodes == 2);
    uint8_t t;
    CHECK(!hd_tco_v1_ticks(30, &t) && t == 25 && hd_tco_v1_seconds(t) == 30);
    CHECK(hd_tco_v1_ticks(2, &t) == -1 && hd_tco_v1_ticks(80, &t) == -1);
    CHECK(!hd_tco_v1_ticks(75, &t) && t == 62);
    CHECK(hd_tco_chip(0x248c8086u)->qualified && !hd_tco_chip(0x24cc8086u)->qualified &&
          !hd_tco_chip(0x248c10deu) && !hd_tco_chip(0x24518086u));
    struct hd_kick k = {0};
    CHECK(hd_kick_tick(&k, 1000, false, 0) == HD_KICK && hd_kick_tick(&k, 1500, false, 0) == HD_KICK_NONE);
    CHECK(hd_kick_tick(&k, 2000, true, 29999) == HD_KICK);
    CHECK(hd_kick_tick(&k, 3000, true, 30000) == HD_KICK_WITHHOLD && hd_kick_tick(&k, 4000, true, 31000) == HD_KICK_NONE);
    CHECK(hd_kick_tick(&k, 5000, false, 0) == HD_KICK && !k.withheld);
    enum hd_phase p; enum hd_event e;
    for (unsigned i = 0; i < HD_PHASE_COUNT; i++) for (unsigned j = 0; j < HD_EVENT_COUNT; j++) {
        uint8_t v = hd_wd_encode((enum hd_phase)i, (enum hd_event)j);
        CHECK(hd_wd_decode(v, &p, &e) && p == (enum hd_phase)i && e == (enum hd_event)j);
    }
    CHECK(!hd_wd_decode(0x00, &p, &e) && !hd_wd_decode(0xff, &p, &e) && !hd_wd_decode(0xa8, &p, &e));
    static const char log[] =
        "[blackbox] [hangdiag] tco armed chip=ICH3-M tcobase=1060\n"
        "[blackbox] [hangdiag] phase=desktop detail=- event=none ms=50000\n"
        "[blackbox] [3d] second pid=162\n"
        "[blackbox] [hangdiag] phase=3d detail=quake3.e event=none ms=1100000\n";
    struct hd_prev_log l; struct hd_prev prev; char text[CIUKI_HANG_TEXT_MAX];
    hd_prev_parse(log, sizeof(log) - 1, &l);
    CHECK(l.armed && l.phase_found && !strcmp(l.phase, "3d") && !strcmp(l.detail, "quake3.e") && !l.clean);
    hd_prev_classify(0x0002, hd_wd_encode(HD_PHASE_3D, HD_EVENT_LOCKUP), true, &l, &prev);
    CHECK(prev.end == HD_END_WATCHDOG && prev.phase == HD_PHASE_3D && prev.event == HD_EVENT_LOCKUP && !prev.boot_sts && prev.crumb);
    hd_prev_text(&prev, &l, text, sizeof(text));
    CHECK(!strcmp(text, "hardware watchdog reset after 3D (quake3.e), hard lockup (interrupts off)"));
    /* SECOND_TO_STS with a breadcrumb cleared by RSMRST#: the log names the phase. */
    hd_prev_classify(0x0006, 0x00, true, &l, &prev);
    CHECK(prev.end == HD_END_WATCHDOG && prev.phase == HD_PHASE_3D && prev.boot_sts && !prev.crumb);
    hd_prev_classify(0x0000, hd_wd_encode(HD_PHASE_SHUTDOWN, HD_EVENT_NONE), true, &l, &prev);
    hd_prev_text(&prev, &l, text, sizeof(text));
    CHECK(prev.end == HD_END_CLEAN && !strcmp(text, "orderly shutdown"));
    hd_prev_classify(0x0000, hd_wd_encode(HD_PHASE_DESKTOP, HD_EVENT_GPU), true, 0, &prev);
    hd_prev_text(&prev, 0, text, sizeof(text));
    CHECK(prev.end == HD_END_UNCLEAN && !strcmp(text, "ended without an orderly shutdown during the desktop, graphics engine hang"));
    hd_prev_classify(0x0000, hd_wd_encode(HD_PHASE_3D, HD_EVENT_FATAL), true, &l, &prev);
    hd_prev_text(&prev, &l, text, sizeof(text));
    CHECK(!strcmp(text, "stopped after a fatal error during 3D (quake3.e)") && prev.crumb && prev.event == HD_EVENT_FATAL);
    hd_prev_classify(0x0000, 0x00, true, 0, &prev);
    CHECK(prev.end == HD_END_UNKNOWN && !prev.crumb);
    hd_prev_classify(0x0002, 0x00, false, &l, &prev);   /* no TCO: status bits are not ours */
    CHECK(prev.end == HD_END_UNCLEAN && prev.phase == HD_PHASE_3D && !prev.crumb);
    /* fx-glacc round 2: a logged lockup without a breadcrumb is no known end
     * (the boot may have recovered from it): event "lockup", crumb false. */
    static const char recovered[] = "[blackbox] [hangdiag] phase=desktop detail=- event=none ms=1\n"
                                    "[blackbox] [hangdiag] hard-lockup recovered episode=1\n";
    hd_prev_parse(recovered, sizeof(recovered) - 1, &l);
    hd_prev_classify(0x0000, 0x00, false, &l, &prev);
    CHECK(prev.event == HD_EVENT_LOCKUP && !prev.crumb);
    puts("PASS model: P6 period and NMI rule (Linux nmi_watchdog_tick), TCO v1 ticks, kick policy, breadcrumb, previous-boot text");
}

/* A stuck CPU with interrupts off during Quake III, as on upd12j. */
static void hard_lockup_and_reset(void)
{
    machine(true, 0); boot(); stuck_frame();
    hangdiag_start();
    CHECK(logged("[hangdiag] tco armed chip=ICH3-M tcobase=1060 heartbeat_s=30 tmr=25 reset_after_s=30"));
    CHECK(logged("[hangdiag] nmi selftest source=tco_nmi_now result=delivered") && !(hw.tco1_cnt & 0x100));
    CHECK(logged("[hangdiag] nmi watchdog checking source=p6_perfctr0 event=cpu_clk_unhalted lapic=firmware_virtual_wire cpu_khz=1133000 period_ms=1000 threshold_nmis=10"));
    CHECK(!(hw.gen_sts & 2u) && !(hw.tco1_cnt & 0x0800) && hw.tmr == 25 && !(hw.smi_en & 0x2000));
    CHECK(apic_page[0x340 / 4] == 0x400u && (hw.evntsel & 0x5300ffu) == 0x530079u);
    CHECK(apic_page[0x350 / 4] == 0x700u);            /* firmware virtual wire untouched */
    /* Check period: NMIs at the 1 ms rate, then the 1 s period. */
    run(3000, true);
    CHECK(logged("[hangdiag] nmi watchdog active check_nmis=") && logged(" period_ms=1000 threshold_nmis=10\n"));
    CHECK(logged("[hangdiag] phase=startup detail=- event=none ms=1000\n"));
    run(1000, true);   /* the next overflow reloads the 1 s period (Linux: nmi_hz = 1) */
    CHECK(hw.perfctr == (0xff00000000ull | (uint32_t)(0u - 1133000000u)));
    /* Desktop, then a game in 3D. */
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    run(2000, true);
    for (unsigned i = 0; i < 40; i++) { hangdiag_note_3d(); run(50, true); }
    CHECK(logged("[hangdiag] phase=3d detail=quake3.e event=none") && hw.wd == hd_wd_encode(HD_PHASE_3D, HD_EVENT_NONE));
    unsigned kicks = hd.kicks;
    CHECK(kicks >= 4 && !hw.resets);
    /* Interrupts off for good: no PIT, NMIs every second of unhalted time. */
    size_t before = log_used;
    run(9000, false);
    CHECK(log_used == before);                          /* 9 s: nothing yet */
    /* The first stuck NMI is the sample (Linux is_hardlockup): the report
     * comes between 10 and 11 s, naming 10 s of stuck NMIs. */
    run(2000, false);
    CHECK(logged("[hangdiag] hard-lockup ms=10000 eip=c0123456 cs=0008 mode=kernel eflags=00000046 task=quake3.e id=440 holds=0 crit=irq_save crit_owner=savage3d_fence crit_site=c0155555"));
    CHECK(logged("phase=3d detail=quake3.e episode=1"));
    CHECK(logged("[hangdiag] regs eax=00000011 ebx=00000022"));
    CHECK(logged("[hangdiag] task id=440 sys_nr=74 sys_op=00000202 sys_inside=1"));
    CHECK(logged("[hangdiag] stack c0123456,c0111111,c0222222"));
    CHECK(logged("[hangdiag] display driver=savage active=1"));
    CHECK(logged("[hangdiag] display-live driver=savage status_reg=48c60 status=07e00012 fifo_used=18 event=0000beef idle=0 pushed="));
    CHECK(hw.wd == hd_wd_encode(HD_PHASE_3D, HD_EVENT_LOCKUP));
    /* Pushed by polled transmit, oldest first, and written to raw sectors. */
    sent[sent_used] = 0;
    CHECK(frames > 10 && strstr(sent, "[hangdiag] tco armed") && strstr(sent, "[hangdiag] hard-lockup ms=10000") &&
          strstr(sent, "[hangdiag] display-live"));
    CHECK(strstr(sent, "[hangdiag] tco armed") < strstr(sent, "[hangdiag] hard-lockup"));
    bb_disk[bb_disk_used] = 0;
    CHECK(bb_sectors == 6 && strstr(bb_disk, "[hangdiag] hard-lockup") && strstr(bb_disk, "[hangdiag] stack"));
    CHECK(display_live == 1 && display_reports == 2);
    /* Still stuck: one short record per threshold, then the TCO reset. */
    run(10000, false);
    CHECK(logged("[hangdiag] hard-lockup still ms=20000 eip=c0123456 task=quake3.e episode=1"));
    unsigned waited = 20;
    while (!hw.resets && waited < 120) { run(1000, false); waited++; }
    CHECK(hw.resets == 1 && (hw.tco2_sts & 0x0002) && waited >= 28 && waited <= 32);
    printf("PASS hard lockup: dump at 10 s, pushed (%u frames) and on disk (%u sectors), TCO reset after %u s without kicks\n",
           frames, bb_sectors, waited);
    puts(line_of("[hangdiag] hard-lockup ms="));
    puts(line_of("[hangdiag] task id="));
    puts(line_of("[hangdiag] stack "));
    puts(line_of("[hangdiag] display-live "));
    /* The next boot: resume-well status and breadcrumb, the black-box log. */
    memcpy(replay, "[blackbox] ", 11); replay_used = 11;
    for (size_t i = 0; i < bb_ram_used && replay_used + 12 < sizeof(replay); i++) {
        replay[replay_used++] = bb_ram[i];
        if (bb_ram[i] == '\n' && i + 1 < bb_ram_used) { memcpy(replay + replay_used, "[blackbox] ", 11); replay_used += 11; }
    }
    uint8_t wd = hw.wd; uint16_t tco2 = hw.tco2_sts;
    machine(true, 0); hw.wd = wd; hw.tco2_sts = tco2;    /* PCIRST#: core well back to defaults */
    boot();
    hangdiag_start();
    CHECK(logged("[hangdiag] previous boot: hardware watchdog reset after 3D (quake3.e), hard lockup (interrupts off) end=2 phase=3d event=lockup second_to=1 boot_sts=0"));
    CHECK(!(hw.tco2_sts & 0x0002));                      /* cleared for the next episode */
    struct ciuki_hang_report r;
    hangdiag_report(&r);
    CHECK(r.version == CIUKI_HANG_VERSION && r.size == sizeof(r) && (r.flags & CIUKI_HANG_VALID) && (r.flags & CIUKI_HANG_TCO) &&
          r.end == CIUKI_HANG_END_WATCHDOG && r.phase == HD_PHASE_3D && r.event == HD_EVENT_LOCKUP &&
          !strcmp(r.text, "hardware watchdog reset after 3D (quake3.e), hard lockup (interrupts off)"));
    /* fx-glacc round 2: the kernel callers' view, with the breadcrumb's provenance. */
    struct hd_prev p;
    CHECK(hangdiag_previous(&p) && p.crumb && p.end == HD_END_WATCHDOG && p.phase == HD_PHASE_3D && p.event == HD_EVENT_LOCKUP);
    puts(line_of("[hangdiag] previous boot:"));
    puts("PASS next boot: SECOND_TO_STS + WDSTATUS + black-box phase -> report record and ciuki_hang_report");
}

/* The scheduler starves every waiter; the PIT still runs. */
static void soft_lockup(void)
{
    machine(true, 0); boot(); stuck_frame();
    hangdiag_start();
    run(3000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    run(3000, true);
    stalled = true; stall_since = g_ticks - 10000;
    stuck.eflags = 0x246;
    uint32_t f = irq_save();
    hangdiag_soft_lockup(&stuck, true);   /* sched_watchdog's emergency record */
    irq_restore(f);
    CHECK(logged("[hangdiag] soft-lockup ms=10000 eip=c0123456 cs=0008 mode=kernel eflags=00000246 task=quake3.e"));
    CHECK(hw.wd == hd_wd_encode(HD_PHASE_DESKTOP, HD_EVENT_STALL) && frames > 0);
    CHECK(!bb_sectors);                                  /* fx-hangdiag2: the stall may still end */
    unsigned resets_at = 0;
    for (unsigned s = 0; s < 120 && !hw.resets; s++) { run(1000, true); resets_at = s + 1; }
    CHECK(logged("[hangdiag] tco kicks withheld reason=sched-stall stall_ms=30000 reset_within_s=30 task=quake3.e"));
    CHECK(hw.resets == 1 && resets_at >= 48 && resets_at <= 52);
    bb_disk[bb_disk_used] = 0;                           /* the reset is scheduled: now on disk */
    CHECK(bb_sectors == 7 && strstr(bb_disk, "[hangdiag] tco kicks withheld") && strstr(bb_disk, "[hangdiag] soft-lockup ms=30000"));
    CHECK(!logged("hard-lockup"));                       /* the PIT ran: not a hard lockup */
    puts(line_of("[hangdiag] soft-lockup ms="));
    puts(line_of("[hangdiag] tco kicks withheld"));
    /* Past a restart's point of no return: RAM and serial only (fx-sessionr3). */
    machine(true, 0); boot(); stuck_frame(); hangdiag_start();
    run(3000, true);
    restart_fenced = true; stalled = true; stall_since = g_ticks - 10000;
    unsigned before_frames = frames, before_sectors = bb_sectors;
    uint32_t f2 = irq_save(); hangdiag_soft_lockup(&stuck, true); irq_restore(f2);
    CHECK(logged("[hangdiag] soft-lockup ms=10000") && frames == before_frames && bb_sectors == before_sectors);
    restart_fenced = false;
    printf("PASS soft lockup: dump at the 10 s emergency, kicks withheld at 30 s, reset %u s later\n", resets_at);
}

/* fx-hangdiag2 round 2 (lead decision 2026-11-22 item 1): the lockup dumps
 * name a stuck USB topology worker. usb_init registers usb_worker_report
 * (usb_core.c, fx-usbstick round 2); this fake returns its format for a
 * worker 31 s into one phase (already `[usb] worker stuck`). */
static unsigned usb_reports;
static int usb_report(char *out, size_t cap, bool live)
{
    usb_reports++;
    CHECK(!live);
    return snprintf(out, cap, "uhci0 task=usb-uhci0 id=12 state=2 depends_on=none phase=bind ms=31000 wait=c0177777 busy=1 site=c0188888 susp=0 pend=1; idle=2/3");
}
static void usb_worker_named(void)
{
    machine(true, 0); boot(); stuck_frame();
    usb_reports = 0;
    hangdiag_usb_reporter(usb_report);
    hangdiag_start();
    run(3000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    stalled = true; stall_since = g_ticks - 10000;
    uint32_t f = irq_save(); hangdiag_soft_lockup(&stuck, true); irq_restore(f);
    /* The 10 s soft-lockup dump: RAM, serial and the network, no disk. */
    CHECK(logged("[hangdiag] usb uhci0 task=usb-uhci0 id=12 state=2 depends_on=none phase=bind ms=31000 wait=c0177777 busy=1 site=c0188888 susp=0 pend=1; idle=2/3"));
    sent[sent_used] = 0;
    CHECK(strstr(sent, "[hangdiag] usb uhci0 task=usb-uhci0") && !bb_sectors && usb_reports == 1);
    CHECK(strstr(log_text, "[hangdiag] display ") < strstr(log_text, "[hangdiag] usb "));
    /* The withhold at 30 s writes the dump, the USB line too, to the raw sectors. */
    for (unsigned s = 0; s < 40 && !logged("tco kicks withheld"); s++) run(1000, true);
    bb_disk[bb_disk_used] = 0;
    CHECK(logged("tco kicks withheld") && strstr(bb_disk, "[hangdiag] usb uhci0 task=usb-uhci0") && usb_reports == 2);
    puts(line_of("[hangdiag] usb "));
    /* The hard-lockup NMI dump names it as well. */
    machine(true, 0); boot(); stuck_frame();
    usb_reports = 0;
    hangdiag_usb_reporter(usb_report);
    hangdiag_start();
    run(4000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    run(12000, false);
    CHECK(logged("[hangdiag] hard-lockup ms=10000") && logged("[hangdiag] usb uhci0 task=usb-uhci0") && usb_reports == 1);
    bb_disk[bb_disk_used] = 0;
    CHECK(strstr(bb_disk, "[hangdiag] usb uhci0"));
    /* Without a registration (no USB, or an image without fx-usbstick) no line. */
    machine(true, 0); boot(); stuck_frame(); hangdiag_start(); run(3000, true);
    stalled = true; stall_since = g_ticks - 10000;
    f = irq_save(); hangdiag_soft_lockup(&stuck, true); irq_restore(f);
    CHECK(logged("[hangdiag] soft-lockup ms=10000") && !logged("[hangdiag] usb "));
    stalled = false;
    puts("PASS usb worker: the soft-lockup, withhold and hard-lockup dumps name the USB topology workers' phase");
}

/* Healthy machine for ten minutes: never reset; a recovered stall resumes kicks. */
static void healthy_and_recovered(void)
{
    machine(true, 0); boot(); stuck_frame();
    hangdiag_start();
    run(3000, true);
    run(600000, true);
    CHECK(!hw.resets && hd.kicks >= 590 && !logged("hard-lockup"));
    stalled = true; stall_since = g_ticks;
    run(20000, true);
    stalled = false;
    run(60000, true);
    CHECK(!hw.resets);
    /* A GPU engine hang contained by the driver: an event, no reset. */
    hangdiag_event(HD_EVENT_GPU, "savage", "engine_timeout");
    run(1000, true);
    CHECK(logged("[hangdiag] event=gpu source=savage reason=engine_timeout phase=startup") &&
          hw.wd == hd_wd_encode(HD_PHASE_STARTUP, HD_EVENT_GPU));
    puts("PASS healthy: 10 min of kicks without a reset, a 20 s stall recovers, a contained GPU hang is an event");
}

/* fx-kmod K1: copies of event strings (KM10.7.1 rule 1), the reporter scanner
 * (KM10.7) and module-aware stack records (KM12). */
static void module_services(void)
{
    machine(true, 0); boot(); stuck_frame();
    hangdiag_start();
    run(3000, true);
    /* hangdiag_event keeps copies: the module's buffers are poisoned after the call. */
    char source[16] = "savage", reason[48] = "engine_timeout";
    hangdiag_event(HD_EVENT_GPU, source, reason);
    memset(source, 'Z', sizeof(source) - 1); memset(reason, 'Y', sizeof(reason) - 1);
    run(1000, true);
    CHECK(logged("[hangdiag] event=gpu source=savage reason=engine_timeout phase="));
    CHECK(!strcmp(hd.event_source, "savage") && !strcmp(hd.event_reason, "engine_timeout"));
    /* Longer than the copies: the last kept character is ~. */
    hangdiag_event(HD_EVENT_GPU, "0123456789abcdefXYZ", "0123456789abcdefghijklmnopqrstuvwxyz-reason");
    CHECK(strlen(hd.event_source) == 15 && hd.event_source[14] == '~' && strlen(hd.event_reason) == 31 && hd.event_reason[30] == '~');
    hangdiag_event(HD_EVENT_GPU, 0, 0);
    run(1000, true);
    CHECK(logged("source=- reason=-"));
    /* Scanner: the display reporter lies in the range, or it does not; NULL clears it with one store. */
    uint32_t fn = (uint32_t)(uintptr_t)display_report;
    CHECK(hangdiag_references(fn, fn + 1) == 1 && hangdiag_references(fn + 1, fn + 2) == 0 && hangdiag_references(0, UINT32_MAX) == 1);
    hangdiag_display_reporter(0);
    CHECK(!hd.display && hangdiag_references(0, UINT32_MAX) == 0);
    hangdiag_display_reporter(display_report);
    /* A hard lockup with module code on the kernel stack names it. */
    sym_on = true;
    run(11000, false);
    CHECK(logged("[hangdiag] hard-lockup ms=10000"));
    CHECK(logged("[hangdiag] stack c0123456,c0111111,c0222222"));
    CHECK(logged("[hangdiag] stack_modules c0111111=FAKE.CKM+0x111\n"));
    sym_on = false;
    puts("PASS module services: event strings copied (poisoned, truncated), hangdiag_references, stack records name module code");
}

static void nmi_variants(void)
{
    /* QEMU TCG: the counter MSRs are ignored, no NMI ever comes. */
    machine(true, 0); hw.pmu_absent = true; boot(); hangdiag_start();
    run(3000, true);
    CHECK(logged("[hangdiag] nmi watchdog off reason=no_nmi_in_3000_ms") && !(hw.evntsel & (1u << 22)) &&
          (apic_page[0x340 / 4] & 0x10000u));
    /* T23 class: APIC disabled by the BIOS, Linux's default without "lapic". */
    machine(false, 0); boot(); hangdiag_start();
    CHECK(logged("[hangdiag] nmi watchdog off reason=apic_disabled_by_bios") && !(hw.apicbase & 0x800));
    /* With watchdog.cfg lapic=1: re-enabled and put in virtual wire, then checked. */
    machine(false, 0); cfg(D, D, 1); boot(); hangdiag_start();
    CHECK((hw.apicbase & 0x800) && apic_page[0x350 / 4] == 0x700u && apic_page[0x360 / 4] == 0x400u &&
          (apic_page[0xf0 / 4] & 0x3ffu) == 0x3ffu);
    CHECK(logged("lapic=lapic_option"));
    /* nmi=0: no NMI source, no self-test. */
    machine(true, 0); cfg(D, 0, D); boot(); hangdiag_start();
    CHECK(logged("[hangdiag] nmi watchdog off reason=option") && !logged("nmi selftest"));
    /* NMI_NOW not delivered: the bit is cleared again. */
    machine(true, 0); hw.nmi_now_delivers = false; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] nmi selftest source=tco_nmi_now result=none") && !(hw.tco1_cnt & 0x100));
    /* SERR# on port 61h and an NMI with no known source. */
    hw.reason = 0x80; nmi_frame.eip = 0xc0400000u; hw.perfctr = 0xff00000001ull;
    hangdiag_nmi(&nmi_frame);
    CHECK(logged("[hangdiag] nmi reason=80 PCI system error (SERR) eip=c0400000") && !(hw.reason & 0x80));
    hangdiag_nmi(&nmi_frame);
    CHECK(logged("[hangdiag] Uhhuh. NMI received for unknown reason 00 eip=c0400000"));
    puts("PASS NMI sources: dead counter off after 3 s, BIOS-disabled APIC (watchdog.cfg lapic=1), self-test, SERR, unknown");
}

static void power_paths(void)
{
    /* Sleep: halted with NO_REBOOT across firmware sleep, re-armed after. */
    machine(true, 0); boot(); hangdiag_start();
    hangdiag_suspend();
    CHECK((hw.tco1_cnt & 0x0800) && (hw.gen_sts & 2u) && hw.wd == hd_wd_encode(HD_PHASE_SLEEP, HD_EVENT_NONE));
    run(120000, false);
    CHECK(!hw.resets);
    hangdiag_resume();
    CHECK(!(hw.tco1_cnt & 0x0800) && !(hw.gen_sts & 2u) && logged("[hangdiag] tco resume result=0"));
    /* Orderly restart: breadcrumb RESTART, TCO halted with NO_REBOOT set. */
    hangdiag_shutdown(false);
    uint32_t f = irq_save(); hangdiag_stop("reboot"); irq_restore(f);
    CHECK((hw.tco1_cnt & 0x0800) && (hw.gen_sts & 2u) && hw.wd == hd_wd_encode(HD_PHASE_RESTART, HD_EVENT_NONE));
    uint8_t wd = hw.wd;
    machine(true, 0); hw.wd = wd; replay_used = 0; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] previous boot: orderly restart end=1"));
    /* Fatal screen in 3D: the screen stays, the next boot names it. */
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    for (unsigned i = 0; i < 4; i++) { hangdiag_note_3d(); run(500, true); }
    f = irq_save(); hangdiag_stop("fatal"); irq_restore(f);
    CHECK((hw.tco1_cnt & 0x0800) && hw.wd == hd_wd_encode(HD_PHASE_3D, HD_EVENT_FATAL));
    run(120000, false);
    CHECK(!hw.resets);
    /* A non-orderly kernel_reboot after it keeps the phase and event. */
    f = irq_save(); hangdiag_stop("reboot"); irq_restore(f);
    CHECK(hw.wd == hd_wd_encode(HD_PHASE_3D, HD_EVENT_FATAL));
    /* NO_REBOOT strapped: the TCO is refused, nothing is armed. */
    machine(true, 0); hw.strap_no_reboot = true; hw.gen_sts |= 2u; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco refused reason=no_reboot_strap") && !hd.tco_armed);
    /* An ICH4-M (same v1 registers, datasheet not checked here): probed and
     * disarmed unless watchdog.cfg says tco=1; tco=0 disarms any. */
    machine(true, 0); hw.lpc_id = 0x24cc8086u; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco disarmed chip=ICH4-M reason=unqualified_chipset") && (hw.tco1_cnt & 0x0800) && (hw.gen_sts & 2u));
    machine(true, 0); cfg(1, D, D); hw.lpc_id = 0x24cc8086u; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco armed chip=ICH4-M"));
    machine(true, 0); cfg(0, D, D); boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco disarmed chip=ICH3-M reason=option"));
    machine(true, 0); hw.lpc_id = 0x71108086u; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco absent lpc=71108086") && !logged("tco armed"));
    puts("PASS power paths: sleep halts and re-arms, orderly restart, fatal screen kept, NO_REBOOT strap refused, unqualified ICH disarmed");
}


/* ---- fx-hangdiag2 (directive item 2): watchdog safety ---- */
/* A repository source next to this test (__FILE__ is the absolute path the
 * host script compiles). */
static char *source(const char *rel)
{
    static char text[2][1 << 20];
    static unsigned which;
    const char *self = __FILE__, *tail = strstr(self, "tests/host/hangdiag_test.c");
    CHECK(tail);
    char path[4096];
    snprintf(path, sizeof(path), "%.*s%s", (int)(tail - self), self, rel);
    FILE *f = fopen(path, "rb");
    CHECK(f);
    char *out = text[which++ & 1];
    size_t n = fread(out, 1, sizeof(text[0]) - 1, f);
    fclose(f);
    out[n] = 0;
    return out;
}
/* The body of the first definition `head` (up to the next column-0 brace). */
static const char *body_of(const char *text, const char *head, size_t *len)
{
    const char *b = strstr(text, head);
    CHECK(b);
    const char *e = strstr(b, "\n}\n");
    CHECK(e);
    *len = (size_t)(e - b);
    return b;
}
static bool within(const char *b, size_t len, const char *needle, const char **at)
{
    const char *p = strstr(b, needle);
    if (at) *at = p;
    return p && p < b + len;
}
/* Healthy long operations on the supported hardware reach neither the 10 s
 * interrupt-off threshold nor 30 s without a context switch. */
static void long_operations(void)
{
    /* The boot-time resize (about 80 s on the trial machine, C: to 59 GB)
     * runs in storage_init (storage_add_disks -> storage_resize_boot), before
     * drivers_init arms the detectors. */
    size_t len;
    const char *init = source("src/kernel/core/init.c");
    const char *drv = body_of(init, "void drivers_init(void)\n{", &len), *storage, *start;
    CHECK(within(drv, len, "\n    storage_init();", &storage) && within(drv, len, "if (hangdiag_start) hangdiag_start();", &start) &&
          storage < start);
    const char *mount = source("src/kernel/fs/mount.c");
    const char *si = body_of(mount, "void storage_init(void)\n{", &len);
    CHECK(within(si, len, "storage_add_disks(", 0));
    const char *sad = body_of(mount, "int storage_add_disks(", &len);
    CHECK(within(sad, len, "storage_resize_boot(", 0));
    machine(true, 0); boot(); stuck_frame();
    sched_on(160, 2);                          /* its ATA waits yield; nothing is armed yet */
    run(80000, true);
    CHECK(!hw.resets && log_used == 0 && (hw.tco1_cnt & 0x0800));
    hangdiag_start();
    run(3000, true);
    CHECK(logged("[hangdiag] tco armed") && logged("[hangdiag] nmi watchdog active"));
    /* Online resize, ScanDisk of a 59 GB FAT32, the DOS image verify, a
     * Win32 installer: ATA requests sleep (drivers/ata.c kwait/task_sleep_ms)
     * and the file-system loops reach fs_service/kpreempt_point; the longest
     * stretch without a switch recorded on the trial machine is 160 ms.
     * Fifteen minutes of it with two waiters behind. */
    sched_on(160, 2);
    unsigned kicks = hd.kicks;
    run(900000, true);
    CHECK(!hw.resets && !logged("soft-lockup") && !logged("hard-lockup") && !logged("withheld") && hd.kicks - kicks >= 899);
    /* Quake III: a Render3D call per frame (3D phase), the game thread
     * blocks on every job; firmware SMIs of 2.1 ms eight times a second plus
     * interrupt-off sections of up to 4.2 ms (the trial machine's records):
     * here 5 ms without a PIT tick every 125 ms, for ten minutes. */
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    sched_on(30, 2);
    for (unsigned ms = 0; ms < 600000; ms++) {
        if (!(ms % 50)) hangdiag_note_3d();
        run(1, ms % 125 >= 5);
    }
    CHECK(!hw.resets && !logged("soft-lockup") && !logged("hard-lockup") && logged("phase=3d detail=quake3.e"));
    /* One firmware SMI holding the CPU for 2 s and an interrupt-off section
     * of 9 s (about 2000 times the longest recorded): below the threshold. */
    size_t before = log_used;
    run(2000, false); run(1000, true); run(9000, false); run(1000, true);
    log_text[log_used] = 0;
    CHECK(!strstr(log_text + before, "hard-lockup") && !hw.resets);
    /* SpeedStep: a TSC calibrated at 733 MHz while the CPU runs at 1.13 GHz
     * shortens the wall period to 733/1133 s; the threshold stays 10 NMIs,
     * so a report needs at least 6.4 s with interrupts off. */
    uint32_t period;
    CHECK(hd_hard_threshold(733000000ull, HD_HARD_THRESH_MS, &period) == 10 && period == 1000 &&
          10ull * 733000000ull * 1000ull / 1133000000ull >= 6400ull);
    puts("PASS long operations: boot resize before arming, 15 min of I/O-bound work, 10 min of 3D with SMI/IF-off blackouts, a 2 s SMI and a 9 s IF-off section: no report, no reset");
}
/* A first raw sector that takes 12 s (a spun-down drive), inside the timer
 * interrupt that dumps: wall time passes, the PIT does not tick. */
static void spin_up(void);
/* The raw black-box write happens only once the reset is scheduled. */
static void stall_disk_policy(void)
{
    machine(true, 0); boot(); stuck_frame(); hangdiag_start();
    run(3000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    /* A 20 s stall that ends: dumped at 10 s to RAM and the network only. */
    sched_on(0, 2);
    run(20000, true);
    CHECK(logged("[hangdiag] soft-lockup ms=10000") && frames > 0 && !bb_sectors && !logged("withheld"));
    sched_on(100, 2);
    run(90000, true);
    CHECK(!hw.resets && !bb_sectors && hw.wd == hd_wd_encode(HD_PHASE_DESKTOP, HD_EVENT_NONE));
    /* A 45 s stall: kicks withheld at 30 s, the dump goes to disk then; the
     * stall ends before the TCO's second timeout, kicks resume, no reset. */
    sched_on(0, 2);
    run(45000, true);
    CHECK(logged("[hangdiag] tco kicks withheld reason=sched-stall stall_ms=30") && bb_sectors == 7);
    bb_disk[bb_disk_used] = 0;
    CHECK(strstr(bb_disk, "[hangdiag] soft-lockup ms=30"));
    sched_on(100, 2);
    run(120000, true);
    CHECK(!hw.resets);
    /* A stall that never ends with a drive that needs 12 s for the first
     * raw sector (spin-up) inside the timer interrupt: the NMI detector does
     * not report that dump as a hard lockup; the TCO still resets. */
    machine(true, 0); boot(); stuck_frame(); hangdiag_start();
    run(3000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    sched_on(0, 2);
    uint64_t stall_tsc = tsc_now;
    run(20000, true);
    CHECK(hd.nmi_checked && !bb_sectors);
    slow_disk = spin_up;
    for (unsigned i = 0; i < 120 && !hw.resets; i++) run(1000, true);
    unsigned waited = (unsigned)((tsc_now - stall_tsc) / g_tsc_per_ms / 1000u);
    CHECK(hw.resets == 1 && waited >= 58 && waited <= 61 && !logged("hard-lockup") && bb_sectors == 7);
    printf("PASS stall disk policy: 10 s dump in RAM/network only, raw sectors when the kicks are withheld, a 45 s stall recovers, a 12 s disk write in the timer interrupt is not a hard lockup (reset %u s into the stall)\n", waited);
}
static void spin_up(void) { run(12000, false); }
/* Planned ends: stops from task context, the panic entry, a reset that returns. */
static void stop_paths(void)
{
    /* power.c's "safe to turn off" and forced soft-off: a task, IF on. */
    machine(true, 0); boot(); stuck_frame(); hangdiag_start();
    run(4000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    CHECK(eflags_now & 0x200);
    hangdiag_stop("off");
    CHECK((eflags_now & 0x200) && (hw.tco1_cnt & 0x0800) && (hw.gen_sts & 2u) && !hd.tco_armed);
    CHECK(!(hw.evntsel & (1u << 22)) && (apic_page[0x340 / 4] & 0x10000u) && !hd.nmi_on);
    unsigned kicks = hd.kicks;
    sched_on(100, 2);
    run(150000, true);
    CHECK(!hw.resets && hd.kicks == kicks);
    uint8_t wd = hw.wd;
    machine(true, 0); hw.wd = wd; replay_used = 0; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] previous boot: ended without an orderly shutdown during the desktop end=3"));
    /* Panic entry: the NMI source stops before the panic's own records; the
     * TCO keeps guarding a panic path that hangs (or a nested panic). */
    machine(true, 0); boot(); stuck_frame(); hangdiag_start();
    run(4000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    run(1000, true);
    uint32_t f = irq_save();
    hangdiag_panic();
    CHECK(!(hw.evntsel & (1u << 22)) && (apic_page[0x340 / 4] & 0x10000u) && !(hw.tco1_cnt & 0x0800) &&
          hw.wd == hd_wd_encode(HD_PHASE_DESKTOP, HD_EVENT_FATAL));
    unsigned waited = 0;
    while (!hw.resets && waited < 120) { run(1000, false); waited++; }
    irq_restore(f);
    CHECK(hw.resets == 1 && waited >= 28 && waited <= 32 && !logged("hard-lockup"));
    wd = hw.wd; uint16_t tco2 = hw.tco2_sts;
    machine(true, 0); hw.wd = wd; hw.tco2_sts = tco2; replay_used = 0; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] previous boot: hardware watchdog reset after the desktop end=2 phase=desktop event=fatal"));
    /* The panic reaches the fatal screen: stopped, the screen stays. */
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    f = irq_save(); hangdiag_panic(); hangdiag_stop("fatal");
    run(120000, false);
    irq_restore(f);
    CHECK(!hw.resets && (hw.tco1_cnt & 0x0800));
    /* kernel_reboot_pci_only returned (power.c forced restart refused): the
     * watchdogs are armed again and the phase is restored. */
    machine(true, 0); boot(); stuck_frame(); hangdiag_start();
    run(4000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    run(1000, true);
    CHECK(hd.nmi_checked);
    f = irq_save();
    hangdiag_stop("reboot");
    CHECK((hw.tco1_cnt & 0x0800) && (hw.gen_sts & 2u) && hw.wd == hd_wd_encode(HD_PHASE_RESTART, HD_EVENT_NONE));
    hangdiag_reboot_returned();
    irq_restore(f);
    CHECK(!(hw.tco1_cnt & 0x0800) && !(hw.gen_sts & 2u) && hd.tco_armed && hw.tmr == 25 &&
          hw.wd == hd_wd_encode(HD_PHASE_DESKTOP, HD_EVENT_NONE));
    CHECK(logged("[hangdiag] reset returned tco=armed nmi=1"));
    kicks = hd.kicks;
    run(4000, true);
    CHECK(hd.nmi_on && hd.nmi_checked && hd.kicks - kicks >= 3);
    run(120000, true);
    CHECK(!hw.resets);
    /* The point of no return of call 73's shutdown and restart: breadcrumb,
     * both detectors stopped before the remaining stages; a stage that then
     * stalls (or holds interrupts off) is never reset by the TCO. */
    machine(true, 0); boot(); stuck_frame(); hangdiag_start();
    run(4000, true);
    CHECK(hd.nmi_on && hd.tco_armed);
    hangdiag_shutdown(true);
    CHECK((eflags_now & 0x200) && (hw.tco1_cnt & 0x0800) && (hw.gen_sts & 2u) && !hd.tco_armed && !hd.nmi_on &&
          !(hw.evntsel & (1u << 22)) && hw.wd == hd_wd_encode(HD_PHASE_SHUTDOWN, HD_EVENT_NONE));
    sched_on(0, 2);
    run(90000, true);
    run(60000, false);
    CHECK(!hw.resets && !logged("hard-lockup"));
    /* Without a TCO (tco=0) nothing is armed again. */
    machine(true, 0); cfg(0, D, D); boot(); hangdiag_start();
    f = irq_save(); hangdiag_stop("reboot"); hangdiag_reboot_returned(); irq_restore(f);
    CHECK(!hd.tco_armed && logged("[hangdiag] reset returned tco=off"));
    puts("PASS stop paths: a stop from task context restores IF and is final, panic entry turns the NMI source off and keeps the TCO, the fatal screen stops it, a returned PCI reset re-arms");
}

/* ---- fx-hangdiag2: watchdog.cfg and the provoked lockups ---- */
static void watchdog_settings(void)
{
    struct system_watchdog w;
    CHECK(system_watchdog_parse("", 0, &w) && w.tco == SYSTEM_WD_DEFAULT && w.nmi == SYSTEM_WD_DEFAULT && w.lapic == SYSTEM_WD_DEFAULT);
    static const char ok[] = "# hang detectors\r\ntco=0\r\n  nmi=1\nlapic=1\n";
    CHECK(system_watchdog_parse(ok, sizeof(ok) - 1, &w) && w.tco == 0 && w.nmi == 1 && w.lapic == 1);
    static const char *const bad[] = {"tco=2\n", "tco=\n", "speed=1\n", "TCO=0\n", "tco=0\nagp=1\n", "nmi=01\n"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) CHECK(!system_watchdog_parse(bad[i], strlen(bad[i]), &w));
    /* tco=0: probed, the status read for the report, never armed. */
    machine(true, 0); cfg(0, D, D); boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco disarmed chip=ICH3-M reason=option") && !hd.tco_armed && (hw.tco1_cnt & 0x0800) && (hw.gen_sts & 2u));
    CHECK(logged("[hangdiag] previous boot:"));
    /* tco=1: an iTCO v1 bridge whose datasheet was not checked here. */
    machine(true, 0); cfg(1, D, D); hw.lpc_id = 0x24cc8086u; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco armed chip=ICH4-M") && hd.tco_armed);
    /* Lead decision 2026-11-22: watchdog.cfg is the only interface. BOOT.CFG
     * tokens (which the loader refuses anyway) change nothing: without the
     * file the defaults hold, with it the file decides. */
    machine(false, "hangdiag=notco hangdiag=nonmi lapic"); boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco armed chip=ICH3-M") && logged("[hangdiag] nmi watchdog off reason=apic_disabled_by_bios") &&
          !(hw.apicbase & 0x800));
    machine(true, "hangdiag=tco"); cfg(0, D, D); hw.lpc_id = 0x24cc8086u; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco disarmed chip=ICH4-M reason=option") && !hd.tco_armed);
    /* nmi=0: no detector, no NMI_NOW self-test. */
    machine(true, 0); cfg(D, 0, D); boot(); hangdiag_start();
    CHECK(logged("[hangdiag] nmi watchdog off reason=option") && !logged("nmi selftest") && !(hw.evntsel & (1u << 22)));
    /* lapic=1: a BIOS-disabled APIC is enabled and put in virtual wire. */
    machine(false, 0); cfg(D, D, 1); boot(); hangdiag_start();
    CHECK((hw.apicbase & 0x800) && logged("lapic=lapic_option"));
    /* Defaults with a file that sets nothing. */
    machine(false, 0); cfg(D, D, D); boot(); hangdiag_start();
    CHECK(logged("[hangdiag] tco armed chip=ICH3-M") && logged("[hangdiag] nmi watchdog off reason=apic_disabled_by_bios") &&
          !(hw.apicbase & 0x800));
    machine(true, 0);
    puts("PASS watchdog.cfg: grammar (trial.cfg lines, values 0|1), tco=0 never arms, tco=1 arms any iTCO v1, BOOT.CFG tokens ignored, nmi=0, lapic=1, defaults");
}
static jmp_buf provoke_return;
static bool provoke_irq_off;
static void provoke_spin(void)
{
    provoke_irq_off = !(eflags_now & 0x200);
    run(130000, !provoke_irq_off);   /* the PIT runs only for the soft lockup */
    longjmp(provoke_return, 1);
}
static void provoked(void)
{
    /* Refusals: an unknown kind, no armed TCO (nothing would end the hang),
     * storage that refused to stop (nothing changed). */
    machine(true, 0); cfg(0, D, D); boot(); stuck_frame(); hangdiag_start();
    CHECK(hangdiag_provoke(3) == -EINVAL && hangdiag_provoke(CIUKI_HANG_PROVOKE_SOFT) == -ENODEV && !storage_syncs);
    machine(true, 0); boot(); stuck_frame(); hangdiag_start();
    run(4000, true);
    storage_result = -EBUSY;   /* another flush (a standby) owns the worker */
    CHECK(hangdiag_provoke(CIUKI_HANG_PROVOKE_HARD) == -EBUSY && storage_syncs == 1 && !netlog_flushes && (eflags_now & 0x200));
    CHECK(logged("[hangdiag] provoke refused stage=storage result=-16") && hd.tco_armed && !hw.resets);
    storage_result = -EAGAIN; storage_polls = 0;   /* a flush that does not end in 10 s */
    uint64_t asked = g_ticks;
    CHECK(hangdiag_provoke(CIUKI_HANG_PROVOKE_SOFT) == -ETIMEDOUT && g_ticks - asked >= 10000 && g_ticks - asked < 10100 &&
          storage_syncs == 2 && !hw.resets && hd.tco_armed);
    storage_result = 0; storage_polls = 0;
    /* SOFT: storage stopped, the log flushed, then a kernel loop with
     * interrupts on: stall dump at 10 s, kicks withheld at 30 s, reset. */
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    run(1000, true);
    sched_on(0, 2);
    uint64_t start = tsc_now;
    if (!setjmp(provoke_return)) { (void)hangdiag_provoke(CIUKI_HANG_PROVOKE_SOFT); CHECK(0); }
    unsigned waited = (unsigned)((tsc_now - start) / g_tsc_per_ms / 1000u), soft_waited = waited;
    CHECK(!provoke_irq_off && storage_syncs == 3 && storage_polls == 4 && netlog_flushes == 1 && hw.resets == 1 &&
          waited >= 58 && waited <= 61);
    CHECK(logged("[hangdiag] provoke kind=soft tco=armed nmi=active reset_expected_s=60 task=quake3.e stage=storage") &&
          logged("[hangdiag] provoke start kind=soft storage=0") && logged("[hangdiag] soft-lockup ms=10000") &&
          logged("[hangdiag] tco kicks withheld") && !logged("hard-lockup"));
    uint8_t wd = hw.wd; uint16_t tco2 = hw.tco2_sts;
    machine(true, 0); hw.wd = wd; hw.tco2_sts = tco2; replay_used = 0; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] previous boot: hardware watchdog reset after the desktop, scheduler stall end=2"));
    /* HARD: interrupts off for good: the NMI report at 10 s, the reset
     * about 30 s after the last kick. */
    run(4000, true);
    hangdiag_phase(HD_PHASE_DESKTOP, 0);
    run(1000, true);
    start = tsc_now; storage_polls = 0;
    if (!setjmp(provoke_return)) { (void)hangdiag_provoke(CIUKI_HANG_PROVOKE_HARD); CHECK(0); }
    waited = (unsigned)((tsc_now - start) / g_tsc_per_ms / 1000u);
    eflags_now |= 0x200;
    CHECK(provoke_irq_off && hw.resets == 1 && waited >= 28 && waited <= 31);
    CHECK(logged("[hangdiag] provoke kind=hard tco=armed nmi=active reset_expected_s=30") && logged("[hangdiag] hard-lockup ms=10000"));
    wd = hw.wd; tco2 = hw.tco2_sts;
    machine(true, 0); hw.wd = wd; hw.tco2_sts = tco2; replay_used = 0; boot(); hangdiag_start();
    CHECK(logged("[hangdiag] previous boot: hardware watchdog reset after the desktop, hard lockup (interrupts off) end=2"));
    printf("PASS provoked lockups: refused without an armed TCO, with the flush busy or past 10 s; soft reset %u s and hard reset %u s after the request; the next start names each\n", soft_waited, waited);
}

int main(void)
{
    model();
    hard_lockup_and_reset();
    soft_lockup();
    usb_worker_named();
    healthy_and_recovered();
    nmi_variants();
    module_services();
    power_paths();
    long_operations();
    stall_disk_policy();
    stop_paths();
    watchdog_settings();
    provoked();
    puts("PASS hangdiag");
    return 0;
}
