/* Descriptors, traps, interrupts (docs/design/execution-abi.md).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ARCH_H
#define CIUKI_ARCH_H

#include <stdint.h>
#include <stdbool.h>

struct trap_frame {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    uint32_t vector, err;
    uint32_t eip, cs, eflags;
    uint32_t user_esp, user_ss;     /* valid only when (cs & 3) == 3 */
};

struct tss {
    uint32_t link, esp0, ss0, esp1, ss1, esp2, ss2, cr3, eip, eflags;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs, ldt;
    uint16_t trap, iomap_base;
    uint8_t int_redirection[32]; /* VME: iomap_base - 32, one bit per INT n */
    uint8_t io_bitmap[8193]; /* all ports plus mandatory FFh sentinel */
} __attribute__((packed));
_Static_assert(__builtin_offsetof(struct tss, int_redirection) == 104, "TSS architectural prefix");
_Static_assert(__builtin_offsetof(struct tss, io_bitmap) == 136, "VME bitmap precedes I/O bitmap");

extern struct tss g_tss;
void gdt_init(void);
void idt_init(void);
void tss_set_kernel_stack(uint32_t esp0);
void arch_vme_install(const uint8_t *map, bool enabled); /* IF=0; null map traps every INT */
void arch_pvi_install(bool enabled); /* IF=0; PM only, clears VME and its bitmap */
struct arch_io_range;
void arch_io_install(const struct arch_io_range *, unsigned count); /* IF=0 */
void arch_vga_io(bool enabled); /* current task only; IOPL remains zero */
/* fx-t30-dosvga: the full-screen owner's VGA port profile (arch/vga_io.h:
 * direct ownership as Windows 98's VDD, or the filtered shadow policy, with
 * 3BAh/3DAh trapped when the adapter's retrace bit is not a scanout). */
struct arch_vga_grant;
void arch_vga_grant(const struct arch_vga_grant *);
void df_tss_init(uint32_t cr3);

/* f3-04: the LDT descriptor of the running DOS VM's DPMI clients
 * (execution-abi.md, "F3-04 amendment"). NULL unloads it (LDTR = 0). Debug
 * registers are VM-local watchpoints, loaded only while that VM's worker runs.
 * 2026-10-25 (execution-abi.md, "Selector 40h amendment"): GDT index 8,
 * selector 40h, is the BIOS data area of the running VM for its DPMI clients
 * (linear 400h, 64 KiB, DPL 3 data, as the real-mode segment 0040h and the
 * INT 31h 0002h alias of it), the "bimodal" selector 40h that Windows
 * provides and the DOS/16M kernel of DOS/4GW loads in its INT 21h 2Ah/2Ch
 * handlers; it is present only while the LDT is loaded. The LDT descriptor
 * moved after the Win32 FS slot, to index 10 (selector 50h). */
#define ARCH_BIOS_GDT_INDEX 8
#define SEL_BIOS_DATA 0x40
#define ARCH_BIOS_DATA_BASE 0x400u
#define ARCH_BIOS_DATA_LIMIT 0xFFFFu
#define ARCH_BIOS_DATA_ACCESS 0xF2u   /* present, DPL 3, data, writable */
#define ARCH_LDT_GDT_INDEX 10
#define SEL_LDT 0x50
/* fx-irqstack ESPFIX (execution-abi.md, "fx-irqstack amendment"). An IRET
 * to an outer privilege level whose SS is a 16-bit segment (B=0) loads only
 * SP: ESP[31:16] keeps the high word of the ESP the IRET executed with, the
 * kernel stack (Intel specification clarification "Use of ESP in 16-bit code
 * with 32-bit interrupt handlers"; Linux espfix32). Apogee Sound System ISRs
 * run 32-bit code on a 0100h DOS-memory stack and faulted at
 * ESP=f0200760. trap_return executes such an IRET on GDT index 11 (selector
 * 58h), a ring-0 4 GiB data segment based at the frame minus this ESP: one
 * page offset plus 4 KiB, so ESP[31:16] is zero before and after the five
 * pops and the client resumes with HIWORD(ESP)=0, as Windows 95/98 and HDPMI
 * return it. ss_rights is LAR's result (bit 22 = B); *esp enters as the
 * kernel ESP at the IRET and leaves as the ESPFIX ESP when this returns true. */
#define ARCH_ESPFIX_GDT_INDEX 11
#define SEL_ESPFIX 0x58
static inline bool arch_espfix(uint32_t cs, uint32_t eflags, uint32_t ss_rights, uint32_t *esp)
{
    if ((cs & 3) != 3 || (eflags & 0x20000u) || (ss_rights & (1u << 22))) return false;
    *esp = 0x1000u | (*esp & 0xFFFu);
    return true;
}
bool arch_espfix_prepare(struct trap_frame *tf);
extern uint32_t arch_espfix_base;
void arch_w32_fs_switch(uint32_t base);
/* Byte-granular DPL3 data segment, preserving the exact 8 KiB TEB limit. */
static inline void arch_w32_fs_encode(uint8_t out[8], uint32_t base)
{
    out[0] = 0xff; out[1] = 0x1f;
    out[2] = (uint8_t)base; out[3] = (uint8_t)(base >> 8);
    out[4] = (uint8_t)(base >> 16); out[5] = 0xf2;
    out[6] = 0x40; out[7] = (uint8_t)(base >> 24);
}
void arch_ldt_load(const void *base, unsigned entries);
/* f5-19b: an LDT without the GDT BIOS selector 40h (Win16 hosts). */
void arch_ldt_load_plain(const void *base, unsigned entries);
void arch_debug_load(const uint32_t address[4], uint32_t dr7);
uint32_t arch_debug_take(void);          /* DR6, then cleared */
bool arch_debug_kernel_trap(struct trap_frame *tf);
uint8_t arch_cpu_family(void);          /* CPUID family, 3..6, for DPMI CL */

/* PIC / IRQ */
void pic_init(void);
void pic_pit_resume(void); /* after a firmware suspend: ICWs, current masks, PIT rate */
void pic_unmask(unsigned irq);
void pic_mask(unsigned irq);
extern volatile uint32_t g_spurious_irq7, g_spurious_irq15;
typedef void (*irq_handler_t)(struct trap_frame *tf);
void irq_set_handler(unsigned irq, irq_handler_t h);
bool irq_handler_present(unsigned irq);
/* fx-cardbus round 2: Linux kernel/irq/autoprobe.c states on the 8259A
 * pair (arch/irq_autoprobe.c). Thread context except irq_probe_fired. */
uint16_t irq_probe_unused(void);         /* no handler, not the cascade */
void irq_probe_start(uint16_t lines, bool autodetect);
uint16_t irq_probe_autodetect(void);     /* IRQS_AUTODETECT lines */
uint16_t irq_probe_waiting(void);        /* IRQS_WAITING: nothing arrived since armed */
bool irq_probe_fired(unsigned irq);      /* trap.c: an interrupt on a line without handler */
void irq_probe_stop(uint16_t lines);

/* expected-fault fixups used by probes and copy_user */
struct expected_fault {
    bool armed;
    uint32_t vector;
    uint32_t eip_start, eip_end;    /* faulting instruction range */
    uint32_t resume_eip;
    uint32_t addr;                  /* expected CR2 for #PF, 0 = any */
    /* results */
    bool hit;
    uint32_t got_err, got_eip, got_cr2;
};
extern struct expected_fault g_expect;

void trap_dispatch(struct trap_frame *tf);

#endif
