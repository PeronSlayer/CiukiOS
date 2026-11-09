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
static bool hard_reset(const struct reboot_ops *ops, void *ctx)
{
    if (!ops->hard || !ops->hard(ctx)) return false;
    for (unsigned n = 0; n < 100; n++) ops->delay(ctx);
    return true;
}
static void cpu_reset(const struct reboot_ops *ops, void *ctx, bool hard_after)
{
    for (unsigned n = 0; n < 10000; n++) {
        if (!(ops->status(ctx) & 2)) { ops->pulse(ctx); break; }
        ops->delay(ctx);
    }
    /* Give the 8042 time to assert reset before invalidating the IDT. */
    for (unsigned n = 0; n < 100; n++) ops->delay(ctx);
    if (hard_after) hard_reset(ops, ctx);
    ops->triple(ctx);
}
void reboot_sequence(const struct reboot_ops *ops, void *ctx)
{
    ops->disable(ctx);
    cpu_reset(ops, ctx, true);
}
/* Review 4 finding 3 and review 5 finding 1: the keyboard pulse is a CPU
 * INIT and leaves PCI bus masters running; when the device fence left DMA
 * unresolved only the hard PCI reset (PCIRST#) may be used, and a CPU-only
 * fallback never follows it. The caller keeps interrupts and resources. */
bool reboot_pci_reset(const struct reboot_ops *ops, void *ctx)
{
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
 * the reset control register RST_CNT at I/O 0CF9h: SYS_RST (bit 1) set,
 * then RST_CPU (bit 2) rising, is a hard reset that asserts PCIRST# (not
 * the FULL_RST of bit 3, which stays clear: no power cycle). Written only
 * when such a bridge is found. */
static bool intel_bridge(void)
{
    for (unsigned dev = 0; dev < 32; dev++) {
        uint32_t address = 0x80000000u | dev << 11;
        outl(0xcf8, address);
        uint32_t id = inl(0xcfc);
        if (id == 0xffffffffu || (id & 0xffffu) != 0x8086u) continue;
        outl(0xcf8, address | 8);
        if ((inl(0xcfc) >> 16) == 0x0601u) return true;
    }
    return false;
}
static bool hard(void *ctx)
{
    (void)ctx;
    if (!intel_bridge()) return false;
    outb(0xcf9, 0x02); delay(0); outb(0xcf9, 0x06);
    return true;
}
#endif
#if !defined(REBOOT_HOST) || defined(REBOOT_HOST_RUNTIME)
__attribute__((noreturn)) void kernel_reboot(void)
{
    static const struct reboot_ops ops = { disable, status, pulse, delay, triple, hard };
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
    static const struct reboot_ops ops = { disable, status, pulse, delay, triple, hard };
    uint32_t f = irq_save();
    serial_flush();
    bool written = reboot_pci_reset(&ops, 0);
    irq_restore(f);
    return written ? -EIO : -ENOTSUP;
}
#endif
