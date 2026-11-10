/* Reset fallback follows Linux x86 reboot.c and Intel SDM Vol.3 #DF/shutdown.
 * Source links and the QEMU -no-reboot policy: test-architecture.md (f1-28).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/reboot.h>
#include <ciuki/netlog.h>
#ifndef REBOOT_HOST
#include <ciuki/abi.h>   /* EIO, ENOTSUP of kernel_reboot_pci_only */
#include <ciuki/cpu.h>
#include <ciuki/kernel.h>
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
    if (!ops->hard || !ops->hard(ctx)) return false;
    for (unsigned n = 0; n < REBOOT_HARD_SETTLE; n++) ops->delay(ctx);
    return true;
}
/* fx-t34-reboot (T23 242560ce: 2 of 3 desktop restarts stayed on the last
 * frame after "[storage] shutdown complete"; apply-boot restarts with few
 * devices active always restarted). The 8042 pulse is only an INIT# to the
 * CPU (ICH3-M RCIN#): the NIC, AC'97 and USB bus masters and the Savage
 * engine keep their state into the firmware's warm POST, and the pulse
 * reset the CPU before the hard reset that followed it was ever written.
 * The qualified hard reset (PCIRST#) now comes first, as Windows writes the
 * FADT RESET_REG (ICH firmware: 0CF9h, value 06h) before it falls back to
 * the keyboard controller; the 8042 pulse and the triple fault remain the
 * fallbacks for machines without it (docs/validation/fx-t34-reboot.md). */
/* fx-t34-reboot round 2 (T23 80747ffe, 2026-11-10): with that order the
 * restart after an update's apply, which has always reset with the 8042
 * pulse first, stayed on the splash screen. The pre-fx-t34 order is back
 * (8042 pulse, then 0CF9h 02h/06h, then the triple fault), the sequence the
 * T23's apply restarts and Windows 98 (keyboard controller) take; the
 * desktop-restart hangs were before the reset (shutdown stage records). */
void reboot_sequence(const struct reboot_ops *ops, void *ctx)
{
    ops->disable(ctx);
    for (unsigned n = 0; n < 10000; n++) {
        if (!(ops->status(ctx) & 2)) { ops->pulse(ctx); break; }
        ops->delay(ctx);
    }
    for (unsigned n = 0; n < 100; n++) ops->delay(ctx);
    (void)hard_reset(ops, ctx);
    ops->triple(ctx);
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
#ifndef REBOOT_HOST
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
static uint8_t status(void *ctx) { (void)ctx; return inb(0x64); }
static void pulse(void *ctx) { (void)ctx; outb(0x64, 0xfe); }
static void delay(void *ctx) { (void)ctx; outb(0x80, 0); }
static void triple(void *ctx)
{
    (void)ctx;
    const struct { uint16_t limit; uint32_t base; } __attribute__((packed)) empty = { 0, 0 };
    /* #GP delivering INT3, then #DF delivery outside the zero-limit IDT. */
    __asm__ volatile("lidt %0; int3" :: "m"(empty) : "memory");
}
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
    for (unsigned dev = 0; dev < 32; dev++) {
        uint32_t address = 0x80000000u | dev << 11;
        outl(0xcf8, address);
        uint32_t id = inl(0xcfc);
        if (id == 0xffffffffu || (id & 0xffffu) != 0x8086u) continue;
        outl(0xcf8, address | 8);
        if ((inl(0xcfc) >> 16) == 0x0601u) return (uint16_t)(id >> 16);
    }
    return 0;
}
static bool hard(void *ctx)
{
    (void)ctx;
    uint16_t bridge = intel_bridge();
    if (!bridge) return false;
    /* PIIX 122Eh, PIIX3 7000h, PIIX4 7110h: the two-write order. */
    bool piix = bridge == 0x122eu || bridge == 0x7000u || bridge == 0x7110u;
    (void)piix;
    /* fx-t34-reboot round 2: the pre-fx-t34 writes (T23 apply restarts). */
    outb(0xcf9, 0x02); delay(0); outb(0xcf9, 0x06);
    return true;
}
/* Linux arch/x86/kernel/reboot.c machine_real_restart: "Write zero to CMOS
 * register number 0x0f, which the BIOS POST routine will recognize as
 * telling it to do a proper reboot" (index 8Fh: NMI masked for the cycle).
 * The index is left at 0Fh with NMI enabled, the native policy, for the
 * PCI-only path that may return (fs_cmos.inc selects before every access). */
static void firmware(void *ctx)
{
    (void)ctx;
    outb(0x70, 0x8f); delay(0);
    outb(0x71, 0x00); delay(0);
    outb(0x70, 0x0f); delay(0);
}
#endif
#if !defined(REBOOT_HOST) || defined(REBOOT_HOST_RUNTIME)
__attribute__((noreturn)) void kernel_reboot(void)
{
    static const struct reboot_ops ops = { disable, status, pulse, delay, triple, hard, firmware };
    /* The IRQ-owned software queue must precede the final hardware TEMT.
     * Keep IF clear from the drain through reset: no producer can refill it.
     * See docs/validation/fx-acc2-safe.md. */
    (void)irq_save();
    serial_flush();
    reboot_sequence(&ops, 0);
    for (;;) __asm__ volatile("cli; hlt");
}
int kernel_reboot_pci_only(void)
{
    static const struct reboot_ops ops = { disable, status, pulse, delay, triple, hard, firmware };
    uint32_t f = irq_save();
    serial_flush();
    bool written = reboot_pci_reset(&ops, 0);
    irq_restore(f);
    return written ? -EIO : -ENOTSUP;
}
#endif
