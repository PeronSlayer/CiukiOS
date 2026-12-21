/* GDT, TSS, double-fault TSS and IDT.
 * GDT: null, kcode 0x08, kdata 0x10, ucode 0x1B, udata 0x23, TSS 0x28,
 * double-fault TSS 0x30, native GS TLS 0x3B, DPMI BIOS data 0x40, Win32 FS
 * TEB 0x4B, DOS VM LDT 0x50 (f3-04; 0x40 and 0x50 are null unless a DPMI VM
 * worker runs), ESPFIX stack 0x58 (fx-irqstack, ring 0, rebased per IRET).
 * Ordinary segments remain flat.
 * Every switch installs a complete TSS bitmap; only the active full-screen
 * VGA owner or a generation-validated NDIS host may have port grants.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/arch.h>
#include <ciuki/cpu.h>
#include <ciuki/abi.h>
#include <ciuki/user_trap.h>
#include "vga_io.h"
#include "io_permissions.h"

struct gdt_entry { uint16_t lim0, base0; uint8_t base1, access, gran, base2; } __attribute__((packed));
struct idt_entry { uint16_t off0, sel; uint8_t zero, type; uint16_t off1; } __attribute__((packed));
struct dtr { uint16_t limit; uint32_t base; } __attribute__((packed));

static struct gdt_entry gdt[ARCH_ESPFIX_GDT_INDEX + 1];
_Static_assert(ARCH_ESPFIX_GDT_INDEX == ARCH_LDT_GDT_INDEX + 1 && SEL_ESPFIX == ARCH_ESPFIX_GDT_INDEX * 8, "ESPFIX follows the LDT slot");
_Static_assert(ARCH_BIOS_GDT_INDEX == CIUKI_TLS_GDT_INDEX + 1, "BIOS data slot follows TLS");
_Static_assert(CIUKI_W32_FS_INDEX == ARCH_BIOS_GDT_INDEX + 1, "FS follows the BIOS data slot");
_Static_assert(ARCH_LDT_GDT_INDEX == CIUKI_W32_FS_INDEX + 1, "LDT slot follows FS");
_Static_assert(SEL_BIOS_DATA == ARCH_BIOS_GDT_INDEX * 8 && SEL_LDT == ARCH_LDT_GDT_INDEX * 8, "GDT selectors");
static struct idt_entry idt[256];
struct tss g_tss;
static struct tss df_tss;
static uint8_t df_stack[8192] __attribute__((aligned(16)));

extern uint32_t isr_table[];          /* stubs for 0-31 and 32-47 */
extern void isr_syscall(void);
extern void isr_apic_spurious(void);
extern void df_task_entry(void);

static void set_gdt(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran)
{
    gdt[i].lim0 = limit & 0xFFFF;
    gdt[i].base0 = base & 0xFFFF;
    gdt[i].base1 = (base >> 16) & 0xFF;
    gdt[i].access = access;
    gdt[i].gran = (uint8_t)(((limit >> 16) & 0x0F) | (gran & 0xF0));
    gdt[i].base2 = (base >> 24) & 0xFF;
}

void gdt_init(void)
{
    memset(gdt, 0, sizeof(gdt));
    set_gdt(1, 0, 0xFFFFF, 0x9A, 0xC0);   /* kernel code */
    set_gdt(2, 0, 0xFFFFF, 0x92, 0xC0);   /* kernel data */
    set_gdt(3, 0, 0xFFFFF, 0xFA, 0xC0);   /* user code, DPL 3 */
    set_gdt(4, 0, 0xFFFFF, 0xF2, 0xC0);   /* user data, DPL 3 */
    memset(&g_tss, 0, sizeof(g_tss));
    g_tss.ss0 = SEL_KDATA;
    g_tss.iomap_base = __builtin_offsetof(struct tss, io_bitmap);
    memset(g_tss.int_redirection, 0xFF, sizeof(g_tss.int_redirection));
    memset(g_tss.io_bitmap, 0xFF, sizeof(g_tss.io_bitmap));
    /* F1 V86 also checks this absent bitmap for EVERY IN/OUT, even at
     * IOPL=3 (which we never grant). Intel SDM Vol. 3B 23.2.8.1:
     * https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf */
    set_gdt(5, (uint32_t)&g_tss, sizeof(g_tss) - 1, 0x89, 0x00);
    set_gdt(6, (uint32_t)&df_tss, sizeof(df_tss) - 1, 0x89, 0x00);
    set_gdt(CIUKI_TLS_GDT_INDEX, 0, CIUKI_TLS_SIZE - 1, 0xF2, 0x40);
    set_gdt(ARCH_ESPFIX_GDT_INDEX, 0, 0xFFFFF, 0x92, 0xC0);

    struct dtr d = { sizeof(gdt) - 1, (uint32_t)gdt };
    __asm__ volatile(
        "lgdt %0\n"
        "ljmp $0x08, $1f\n"
        "1: mov $0x10, %%ax\n"
        "mov %%ax, %%ds\n mov %%ax, %%es\n mov %%ax, %%ss\n"
        "mov %%ax, %%fs\n mov %%ax, %%gs\n"
        "mov $0x28, %%ax\n ltr %%ax\n"
        :: "m"(d) : "eax", "memory");
}

void tss_set_kernel_stack(uint32_t esp0) { g_tss.esp0 = esp0; }

#include "vme_install.inc"

/* fx-irqstack: called by trap_return, IF=0, for a ring-3 frame whose SS is
 * not the flat user selector. A 16-bit SS (arch_espfix) gets the ESPFIX
 * segment based at the IRET frame minus the ESPFIX ESP; the vector/error
 * slots become the SS:ESP that LSS loads after POPA. An SS that LAR rejects
 * keeps the ordinary IRET and faults there as before. isr_common rebases a
 * fault of that IRET onto the flat stack with arch_espfix_base. */
uint32_t arch_espfix_base;
bool arch_espfix_prepare(struct trap_frame *tf)
{
    uint32_t rights, frame = (uint32_t)(uintptr_t)&tf->eip, esp = frame;
    bool valid;
    __asm__ volatile("lar %2, %0\n setz %1" : "=r"(rights), "=q"(valid) : "r"(tf->user_ss & 0xFFFFu) : "cc");
    if (!valid || !arch_espfix(tf->cs, tf->eflags, rights, &esp)) return false;
    arch_espfix_base = frame - esp;
    set_gdt(ARCH_ESPFIX_GDT_INDEX, arch_espfix_base, 0xFFFFF, 0x92, 0xC0);
    tf->vector = esp;
    tf->err = SEL_ESPFIX;
    return true;
}

void arch_vga_io(bool enabled)
{
    /* The table's ports only (arch/vga_io.h, direct profile). Every other
     * bit and the sentinel stay set. Called with interrupts disabled on
     * each task switch/ownership change. */
    arch_vga_bitmap(g_tss.io_bitmap,enabled);
    if (enabled) io_denied=false;
}
/* fx-t30-dosvga: the profile of the live full-screen owner (direct or
 * filtered, status virtual); owner=false is arch_vga_io(false). */
void arch_vga_grant(const struct arch_vga_grant *g)
{
    arch_vga_bitmap_grant(g_tss.io_bitmap,g);
    if (g->owner) io_denied=false;
}

/* f3-04 per-VM LDT. Intel SDM Vol. 3A 3.5.1 and LLDT: the descriptor is a
 * system segment of type 2 in the GDT; LLDT with a null selector marks the
 * LDTR invalid. Only the DOS VM switch hook and the DPMI entry call this;
 * the LDT itself lives in kernel memory, supervisor-only. Selector 40h, the
 * VM's BIOS data area for its DPMI clients (arch.h), is present exactly
 * while an LDT is loaded: the running VM's memory starts at linear 0. */
static const void *ldt_base;
static unsigned ldt_count;
/* f5-19b: a DPMI client's LDT comes with the bimodal BIOS selector 40h (F3
 * amendment); a Win16 host's LDT does not: there selector 40h stays null and
 * the runtime serves __0040H from its synthetic BIOS data (execution-abi.md,
 * Win16 amendment). */
static bool ldt_bios;
static void ldt_install(const void *base, unsigned entries, bool bios)
{
    if (!entries)
        base = 0;
    if (base == ldt_base && entries == ldt_count && (!base || bios == ldt_bios))
        return;
    uint16_t selector = 0;
    if (base) {
        set_gdt(ARCH_LDT_GDT_INDEX, (uint32_t)base, entries * 8 - 1, 0x82, 0x00);
        if (bios) set_gdt(ARCH_BIOS_GDT_INDEX, ARCH_BIOS_DATA_BASE, ARCH_BIOS_DATA_LIMIT, ARCH_BIOS_DATA_ACCESS, 0x00);
        else memset(&gdt[ARCH_BIOS_GDT_INDEX], 0, sizeof(gdt[0]));
        selector = SEL_LDT;
    }
    __asm__ volatile("lldt %0" :: "r"(selector) : "memory");
    if (!base) {
        memset(&gdt[ARCH_LDT_GDT_INDEX], 0, sizeof(gdt[0]));
        memset(&gdt[ARCH_BIOS_GDT_INDEX], 0, sizeof(gdt[0]));
    }
    ldt_base = base;
    ldt_count = entries;
    ldt_bios = bios && base;
}
void arch_ldt_load(const void *base, unsigned entries) { ldt_install(base, entries, true); }
void arch_ldt_load_plain(const void *base, unsigned entries) { ldt_install(base, entries, false); }

/* VM-local DPMI watchpoints (Intel SDM Vol. 3B 17.2): local enables only,
 * never kernel addresses (validated by the DPMI host). */
static bool debug_active;
void arch_debug_load(const uint32_t a[4], uint32_t dr7)
{
    if (!dr7) {
        if (debug_active)
            __asm__ volatile("mov %0, %%dr7" :: "r"(0u));
        debug_active = false;
        return;
    }
    __asm__ volatile("mov %0, %%dr7" :: "r"(0u));
    __asm__ volatile("mov %0, %%dr0" :: "r"(a[0]));
    __asm__ volatile("mov %0, %%dr1" :: "r"(a[1]));
    __asm__ volatile("mov %0, %%dr2" :: "r"(a[2]));
    __asm__ volatile("mov %0, %%dr3" :: "r"(a[3]));
    __asm__ volatile("mov %0, %%dr7" :: "r"(dr7));
    debug_active = true;
}
uint32_t arch_debug_take(void)
{
    uint32_t dr6;
    __asm__ volatile("mov %%dr6, %0" : "=r"(dr6));
    __asm__ volatile("mov %0, %%dr6" :: "r"(0xFFFF0FF0u));
    return dr6;
}
/* fx-tdfxfin Part 12 (ciuki/user_trap.h): the data breakpoints in force for
 * the current ring-3 code (Intel SDM Vol. 3B 18.2.4: an L or G enable with
 * R/W 01, write, or 11, read or write; LEN 00/01/11/10 = 1/2/4/8 bytes):
 * only a VM's watchpoints loaded by arch_debug_load; a native or Win32
 * thread has none (proc/win32/context.c: no debug-register authority). */
uint32_t arch_user_breakpoints(uint32_t address[4])
{
    if (!debug_active)
        return 0;
    uint32_t dr7, keep = 0;
    __asm__ volatile("mov %%dr7, %0" : "=r"(dr7));
    __asm__ volatile("mov %%dr0, %0" : "=r"(address[0]));
    __asm__ volatile("mov %%dr1, %0" : "=r"(address[1]));
    __asm__ volatile("mov %%dr2, %0" : "=r"(address[2]));
    __asm__ volatile("mov %%dr3, %0" : "=r"(address[3]));
    for (unsigned i = 0; i < 4; i++) {
        uint32_t rw = dr7 >> (16 + 4 * i) & 3u;
        if ((dr7 >> (2 * i) & 3u) && (rw == 1u || rw == 3u))
            keep |= dr7 & (3u << (2 * i) | 15u << (16 + 4 * i));
    }
    return keep;
}
/* DR6 of the single step just taken, reset for the next one (sticky bits,
 * Vol. 3B 18.2.3); and the DR6 a #DB the executor raised reports. */
uint32_t arch_user_dr6_take(void) { return arch_debug_take(); }
void arch_user_dr6_report(uint32_t dr6)
{
    __asm__ volatile("mov %0, %%dr6" :: "r"(0xFFFF0FF0u | dr6));
}
uint8_t arch_cpu_family(void)
{
    uint32_t a, b, c, d;
    cpuid(0, &a, &b, &c, &d);
    if (a < 1) return 4;
    cpuid(1, &a, &b, &c, &d);
    unsigned family = (a >> 8) & 15;
    return (uint8_t)(family > 6 ? 6 : family < 3 ? 3 : family);
}
/* A watchpoint on a VM linear address hit by kernel code running in that
 * worker: record nothing, resume (RF for an instruction breakpoint). */
bool arch_debug_kernel_trap(struct trap_frame *tf)
{
    if (!debug_active)
        return false;
    uint32_t dr6;
    __asm__ volatile("mov %%dr6, %0" : "=r"(dr6));
    if (!(dr6 & 15) || (dr6 & 0x4000))
        return false;
    __asm__ volatile("mov %0, %%dr6" :: "r"(0xFFFF0FF0u));
    tf->eflags |= 1u << 16;
    return true;
}

void arch_tls_switch(uint32_t base, bool native)
{
    /* Intel SDM Vol. 3: replacing a GDT entry does not invalidate a segment
     * register's hidden cache. Reload even when the selector is unchanged. */
    set_gdt(CIUKI_TLS_GDT_INDEX, base, CIUKI_TLS_SIZE - 1, 0xF2, 0x40);
    uint16_t selector = native ? CIUKI_TLS_SELECTOR : SEL_KDATA;
    __asm__ volatile("mov %0, %%gs" :: "r"(selector) : "memory");
}

/* fx-tdfxfin Part 11 (ciuki/user_trap.h): the base and byte limit the
 * processor applies for a DPL3 GDT selector of the current thread (the
 * descriptor cache equals the GDT entry: every switch reloads FS/GS).
 * Intel SDM Vol. 3A 3.4.5: present bit, DPL, type, G scales the limit. */
int arch_user_segment(uint16_t selector, uint32_t *base, uint32_t *limit, uint8_t *type)
{
    unsigned index = selector >> 3;
    /* fx-tdfxfin Part 13: the checks in the order of Intel SDM Vol. 2 MOV
     * and Vol. 3A 5.7. A data load at CPL3 needs DPL >= max(CPL, RPL), so
     * DPL 3 whatever the RPL; RPL is the caller's check (SS needs RPL ==
     * CPL). Presence is tested last: not present is #NP (#SS for SS), not
     * #GP, and answers -2 with the descriptor's fields filled. */
    if ((selector & 4u) || !index || index >= sizeof(gdt) / sizeof(gdt[0])) return -1;
    const struct gdt_entry *g = &gdt[index];
    uint8_t access = g->access;
    /* DPL 3, code/data descriptor; refuse expand-down data */
    if (((access >> 5) & 3u) != 3u || !(access & 0x10u) ||
        (!(access & 0x08u) && (access & 0x04u))) return -1;
    uint32_t l = (uint32_t)g->lim0 | ((uint32_t)(g->gran & 0x0fu) << 16);
    if (g->gran & 0x80u) l = (l << 12) | 0xfffu;
    *base = (uint32_t)g->base0 | ((uint32_t)g->base1 << 16) | ((uint32_t)g->base2 << 24);
    *limit = l;
    if (type) *type = access & 0x0fu;
    return (access & 0x80u) ? 0 : -2;
}

/* fx-tdfxfin Part 11 (vm/user_trap.c): what SLDT, STR, SGDT, SIDT and SMSW
 * store at CPL3 on this CPU (Intel SDM Vol. 2: a memory SLDT/STR/SMSW
 * stores 16 bits whatever the operand size; SGDT/SIDT six bytes, executed
 * with the instruction's own operand size), as the NDIS host's mediated
 * pages store them (ndis/userhost_kernel.c flag_system). CR4.UMIP set: CPL3
 * would fault. */
int arch_user_system(unsigned which, bool operand16, uint8_t out[6])
{
    if (read_cr4() & (1u << 11)) return 0;
    struct __attribute__((packed)) { uint16_t limit; uint32_t base; } table = {0, 0};
    uint16_t word = 0;
    switch (which) {
    case 0: __asm__ volatile("sldt %0" : "=m"(word)); break;
    case 1: __asm__ volatile("str %0" : "=m"(word)); break;
    case 2: if (operand16) __asm__ volatile(".byte 0x66\n\tsgdt %0" : "=m"(table));
            else __asm__ volatile("sgdt %0" : "=m"(table));
            break;
    case 3: if (operand16) __asm__ volatile(".byte 0x66\n\tsidt %0" : "=m"(table));
            else __asm__ volatile("sidt %0" : "=m"(table));
            break;
    case 4: __asm__ volatile("smsw %0" : "=m"(word)); break;
    default: return 0;
    }
    if (which == 2 || which == 3) memcpy(out, &table, 6);
    else { out[0] = (uint8_t)word; out[1] = (uint8_t)(word >> 8); }
    return 1;
}

void arch_w32_fs_switch(uint32_t base)
{
    if (base) arch_w32_fs_encode((uint8_t *)&gdt[CIUKI_W32_FS_INDEX], base);
    /* Load the flat selector before revoking the idle descriptor. Reload on
     * every switch even when selector 4B stays the same (hidden segment cache). */
    uint16_t selector = base ? CIUKI_W32_FS_SELECTOR : SEL_KDATA;
    __asm__ volatile("mov %0, %%fs" :: "r"(selector) : "memory");
    if (!base) memset(&gdt[CIUKI_W32_FS_INDEX], 0, sizeof(gdt[0]));
}

void df_tss_init(uint32_t cr3)
{
    memset(&df_tss, 0, sizeof(df_tss));
    df_tss.cr3 = cr3;
    df_tss.eip = (uint32_t)df_task_entry;
    df_tss.eflags = 0x2;
    df_tss.esp = df_tss.esp0 = (uint32_t)(df_stack + sizeof(df_stack));
    df_tss.cs = SEL_KCODE;
    df_tss.ss = df_tss.ss0 = df_tss.ds = df_tss.es = df_tss.fs = df_tss.gs = SEL_KDATA;
    df_tss.iomap_base = sizeof(struct tss);
    gdt[6].access = 0x89;                 /* clear busy bit */
}

static void set_idt(int v, uint32_t off, uint16_t sel, uint8_t type)
{
    idt[v].off0 = off & 0xFFFF;
    idt[v].sel = sel;
    idt[v].zero = 0;
    idt[v].type = type;
    idt[v].off1 = off >> 16;
}

void idt_init(void)
{
    memset(idt, 0, sizeof(idt));
    for (int v = 0; v < 48; v++)
        set_idt(v, isr_table[v], SEL_KCODE, 0x8E);   /* interrupt gate, DPL 0 */
    set_idt(3, isr_table[3], SEL_KCODE, 0xEE);       /* #BP, DPL 3 */
    set_idt(8, 0, SEL_DF_TSS, 0x85);                 /* double fault: task gate */
    set_idt(0x80, (uint32_t)isr_syscall, SEL_KCODE, 0xEE); /* syscall: interrupt gate, DPL 3 */
    set_idt(0xFF, (uint32_t)isr_apic_spurious, SEL_KCODE, 0x8E); /* fx-hangdiag: APIC spurious */
    struct dtr d = { sizeof(idt) - 1, (uint32_t)idt };
    __asm__ volatile("lidt %0" :: "m"(d));
}
