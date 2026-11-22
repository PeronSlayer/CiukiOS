/* Reset fallback follows Linux x86 reboot.c and Intel SDM Vol.3 #DF/shutdown.
 * Source links and the QEMU -no-reboot policy: test-architecture.md (f1-28).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/reboot.h>
#include <ciuki/netlog.h>
#ifndef REBOOT_HOST
#include <ciuki/abi.h>   /* EIO, ENOTSUP of kernel_reboot_pci_only */
#include <ciuki/cpu.h>
#include <ciuki/kernel.h>
#include <ciuki/power.h>
#include <ciuki/mm.h>
#include <ciuki/sync.h>
#endif

/* fx-ota review L5: restart paths (the fatal screen, the update lane's apply
 * reboot) call netlog_flush unconditionally; net/lwip/netlog_udp.c defines
 * the real one, this default links when netlog is absent. */
__attribute__((weak)) int netlog_flush(uint32_t timeout_ms) { (void)timeout_ms; return 0; }
unsigned reboot_cf9_writes(uint8_t current, bool two_step, uint8_t out[3])
{
    uint8_t base = (uint8_t)(current & ~0x0eu);   /* FULL_RST, RST_CPU, SYS_RST clear */
    unsigned n = 0;
    if (current & 0x04u) out[n++] = base;          /* RST_CPU 1 -> 0 with SYS_RST 0: no reset */
    if (two_step) out[n++] = (uint8_t)(base | 0x02u);
    out[n++] = (uint8_t)(base | 0x06u);             /* SYS_RST 1, RST_CPU 0 -> 1: hard reset */
    return n;
}
static bool hard_reset(const struct reboot_ops *ops, void *ctx)
{
    if (!ops->hard) return false;
    if (ops->record) ops->record(ctx, "cf9", "try");
    if (!ops->hard(ctx)) {
        if (ops->record) ops->record(ctx, "cf9", "unavailable");
        return false;
    }
    for (unsigned n = 0; n < REBOOT_HARD_SETTLE; n++) ops->delay(ctx);
    if (ops->record) ops->record(ctx, "cf9", "returned");
    return true;
}
static void acpi_reset(const struct reboot_ops *ops, void *ctx)
{
    if (!ops->acpi) return;
    if (ops->record) ops->record(ctx, "acpi", "try");
    if (ops->acpi(ctx)) {
        /* Linux drivers/acpi/reboot.c: let a slow reset take before racing
         * it with the next method. No timer interrupt is needed. */
        for (unsigned n = 0; n < REBOOT_ACPI_SETTLE; n++) ops->delay(ctx);
        if (ops->record) ops->record(ctx, "acpi", "returned");
    } else if (ops->record) ops->record(ctx, "acpi", "unavailable");
}
static void keyboard_reset(const struct reboot_ops *ops, void *ctx)
{
    if (ops->record) ops->record(ctx, "8042", "try");
    for (unsigned pulse = 0; pulse < REBOOT_KBD_PULSES; pulse++) {
        unsigned n;
        for (n = 0; n < REBOOT_KBD_POLLS; n++) {
            if (!(ops->status(ctx) & 2)) break;
            ops->delay(ctx);
        }
        /* A missing or permanently busy controller cannot consume the
         * entire restart. Linux bounds kb_wait and repeats the pulse. */
        if (n == REBOOT_KBD_POLLS) {
            if (ops->record) ops->record(ctx, "8042", "busy");
            return;
        }
        for (n = 0; n < 50; n++) ops->delay(ctx);
        ops->pulse(ctx);
        for (n = 0; n < 50; n++) ops->delay(ctx);
    }
    if (ops->record) ops->record(ctx, "8042", "returned");
}
/* fx-reboot43: Linux's available reset methods, with finite waits for
 * every returned write. The T23 update-restart history keeps keyboard
 * before CF9. BIOS/EFI are not callable through this protected-mode seam.
 * Source review and persistence limits: docs/validation/fx-reboot43.md. */
void reboot_sequence(const struct reboot_ops *ops, void *ctx)
{
    ops->disable(ctx);
    if (ops->firmware) ops->firmware(ctx);
    acpi_reset(ops, ctx);
    keyboard_reset(ops, ctx);
    acpi_reset(ops, ctx);
    keyboard_reset(ops, ctx);
    (void)hard_reset(ops, ctx);
    if (ops->record) ops->record(ctx, "triple", "try");
    ops->triple(ctx);
    if (ops->record) ops->record(ctx, "triple", "returned");
}
/* Review 4 finding 3 and review 5 finding 1: the keyboard pulse is a CPU
 * INIT and leaves PCI bus masters running; when the device fence left DMA
 * unresolved only the hard PCI reset (PCIRST#) may be used, and a CPU-only
 * fallback never follows it. The caller keeps interrupts and resources. */
bool reboot_pci_reset(const struct reboot_ops *ops, void *ctx)
{
    if (ops->hard && ops->firmware) ops->firmware(ctx);
    return hard_reset(ops, ctx);
}
#if !defined(REBOOT_HOST) || defined(REBOOT_HOST_PORTS)
#ifndef REBOOT_HOST_PORTS
/* fx-tlb: the keyboard pulse and the triple fault are a CPU INIT, and on the
 * Pentium III INIT may keep global TLB entries (specification update
 * 244453-058, E68/E101). Clearing CR4.PGE flushes them (SDM Vol. 3A
 * 4.10.4.1) and no later fill is global. */
static void disable(void *ctx)
{
    (void)ctx; __asm__ volatile("cli" ::: "memory");
    uint32_t cr4 = read_cr4();
    if (cr4 & CR4_PGE) write_cr4(cr4 & ~CR4_PGE);
}
#endif
static uint8_t status(void *ctx) { (void)ctx; return inb(0x64); }
static void pulse(void *ctx) { (void)ctx; outb(0x64, 0xfe); }
static void delay(void *ctx) { (void)ctx; if (udelay(1)) outb(0x80, 0); }
#ifndef REBOOT_HOST_PORTS
static void triple(void *ctx)
{
    (void)ctx;
    const struct { uint16_t limit; uint32_t base; } __attribute__((packed)) empty = { 0, 0 };
    /* #GP delivering INT3, then #DF delivery outside the zero-limit IDT. */
    __asm__ volatile("lidt %0; int3" :: "m"(empty) : "memory");
}
#endif
/* Review 3, finding 3: the keyboard pulse and the triple fault are a CPU
 * INIT, not a PCI reset (ICH3 datasheet 82801CA, 5.11.1.2 and 9.7.5). An
 * Intel ISA/LPC bridge (PIIX4, ICH: class 0601h, vendor 8086h, bus 0) has
 * the reset control register RST_CNT at I/O 0CF9h: RST_CPU (bit 2) rising
 * with SYS_RST (bit 1) set is a hard reset that asserts PCIRST# for 1 ms
 * (not the FULL_RST of bit 3, which stays clear: no power cycle). fx-t34-
 * reboot: on an ICH one write of 06h, the ICH3-M SMBus "hard reset without
 * cycling" equivalent (290716-001 Table 5-93) and the single byte a FADT
 * RESET_REG writes, never 02h first: Table 5-30 lists a write with SYS_RST
 * rising and RST_CPU 0 as an INIT# source, a soft reset that would preempt
 * the hard one. PIIX keeps 02h then 06h (reboot_cf9_writes). Written only
 * when such a bridge is found. */
static uint16_t intel_bridge(void)
{
    uint32_t flags = irq_save();
    uint32_t saved = inl(0xcf8);
    uint16_t bridge = 0;
    for (unsigned dev = 0; dev < 32; dev++) {
        uint32_t address = 0x80000000u | dev << 11;
        outl(0xcf8, address);
        uint32_t id = inl(0xcfc);
        if (id == 0xffffffffu || (id & 0xffffu) != 0x8086u) continue;
        outl(0xcf8, address | 8);
        if ((inl(0xcfc) >> 16) == 0x0601u) { bridge = (uint16_t)(id >> 16); break; }
    }
    outl(0xcf8, saved);
    irq_restore(flags);
    return bridge;
}
static uint16_t reset_bridge;
static bool reset_discovered;
static struct acpi_reset_register reset_register;
static bool reset_acpi_ready;
static volatile uint8_t *reset_mmio;
static bool hard(void *ctx)
{
    (void)ctx;
    uint16_t bridge = reset_discovered ? reset_bridge : intel_bridge();
    if (!bridge) return false;
    /* PIIX 122Eh, PIIX3 7000h, PIIX4 7110h: the two-write order. */
    bool piix = bridge == 0x122eu || bridge == 0x7000u || bridge == 0x7110u;
    uint8_t writes[3];
    unsigned count = reboot_cf9_writes(inb(0xcf9), piix, writes);
    for (unsigned i = 0; i < count; i++) {
        outb(0xcf9, writes[i]);
        for (unsigned n = 0; n < 50; n++) delay(0);
    }
    return true;
}
static bool acpi(void *ctx)
{
    (void)ctx;
    if (!reset_acpi_ready) return false;
    if (reset_register.space == 1) outb((uint16_t)reset_register.address, reset_register.value);
    else if (reset_register.space == 0) *reset_mmio = reset_register.value;
    else {
        uint64_t a = reset_register.address;
        uint32_t saved = inl(0xcf8);
        outl(0xcf8, 0x80000000u | (uint32_t)(a >> 32) << 11 |
             (uint32_t)((a >> 16) & 7u) << 8 | ((uint32_t)a & 0xfcu));
        outb((uint16_t)(0xcfcu + (a & 3u)), reset_register.value);
        outl(0xcf8, saved);
    }
    return true;
}
void reboot_discover(void)
{
    if (reset_discovered) return;
    reset_bridge = intel_bridge();
    const char *why = "rsdp";
    int e = power_firmware_reset(&reset_register, &why);
    if (!e && reset_register.space == 0) {
        reset_mmio = vmm_map_mmio((uint32_t)reset_register.address, 1, true);
        if (!reset_mmio) { e = -ENOTSUP; why = "reset-map"; }
    }
    reset_acpi_ready = !e;
    reset_discovered = true;
    klog("[power] reset discovery acpi=%u step=%s space=%u address=%08x:%08x value=%02x cf9_bridge=%04x bios=unavailable",
         reset_acpi_ready, why, reset_register.space, (uint32_t)(reset_register.address >> 32),
         (uint32_t)reset_register.address, reset_register.value, reset_bridge);
}
void reboot_plan_report(void)
{
    uint16_t bridge = reset_discovered ? reset_bridge : intel_bridge();
    klog("[power] reset plan=acpi,8042,acpi,8042,cf9,triple repeat=1 acpi=%u cf9=%u attempts=serial-only",
         reset_acpi_ready, bridge != 0);
}
static void record(void *ctx, const char *method, const char *result)
{
    (void)ctx;
    /* Also safe from the watchdog interrupt: no klog/blackbox/driver lock.
     * The serial implementation uses bounded polling when IF is clear. */
    char line[96];
    int n = ksnprintf(line, sizeof(line), "[power] reset method=%s result=%s\n", method, result);
    if (n > 0 && (unsigned)n < sizeof(line)) serial_write(line, (unsigned)n);
    serial_flush();
}
/* Linux arch/x86/kernel/reboot.c machine_real_restart: "Write zero to CMOS
 * register number 0x0f, which the BIOS POST routine will recognize as
 * telling it to do a proper reboot" (index 8Fh: NMI masked for the cycle).
 * The index is left at 0Fh with NMI enabled, the native policy, for the
 * PCI-only path that may return (fs_cmos.inc selects before every access). */
static void firmware(void *ctx)
{
    (void)ctx;
    *(volatile uint16_t *)P2V(0x472) = 0; /* Linux cold POST, not a stale warm-boot flag */
    outb(0x70, 0x8f); delay(0);
    outb(0x71, 0x00); delay(0);
    outb(0x70, 0x0f); delay(0);
}
#endif
#if !defined(REBOOT_HOST) || defined(REBOOT_HOST_RUNTIME)
void hangdiag_stop(const char *) __attribute__((weak)); /* fx-hangdiag */
void hangdiag_reboot_returned(void) __attribute__((weak)); /* fx-hangdiag2 */
__attribute__((noreturn)) void kernel_reboot(void)
{
    static const struct reboot_ops ops = { disable, status, pulse, delay, triple, hard, firmware, acpi, record };
    /* The IRQ-owned software queue must precede the final hardware TEMT.
     * Keep IF clear from the drain through reset: no producer can refill it.
     * See docs/validation/fx-acc2-safe.md. */
    (void)irq_save();
    /* fx-hangdiag: the TCO halts with NO_REBOOT set and the NMI source
     * stops before the reset (Linux watchdog_stop_on_reboot). */
    if (hangdiag_stop) hangdiag_stop("reboot");
    serial_flush();
    for (;;) reboot_sequence(&ops, 0);
}
int kernel_reboot_pci_only(void)
{
    static const struct reboot_ops ops = { disable, status, pulse, delay, triple, hard, firmware, acpi, record };
    uint32_t f = irq_save();
    if (hangdiag_stop) hangdiag_stop("reboot");
    serial_flush();
    bool written = reboot_pci_reset(&ops, 0);
    /* fx-hangdiag2: still running, so no reset happened; the caller may go
     * on (power.c forced restart refused): the watchdogs are armed again. */
    if (hangdiag_reboot_returned) hangdiag_reboot_returned();
    irq_restore(f);
    return written ? -EIO : -ENOTSUP;
}
#endif
