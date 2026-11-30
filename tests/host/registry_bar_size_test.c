/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 5 (fx-nv30 amendment 7), round 6 (lead decision 1:
 * every device, exactly as Linux pci_read_bases; docs/design/
 * gpu-platform-complete.md 16.1): the production registry_init/pci_scan
 * (src/kernel/core/registry.c) sizing the BARs and expansion ROMs of every
 * function at enumeration, on a configuration space that answers as PCI
 * Local Bus 3.0 6.2.5.1 describes (a BAR's read-only low bits give its
 * size; an all-ones write reads back as the size mask; the ROM register's
 * address bits 31..11 likewise, bit 0 its enable). Checked against Linux
 * v6.1.100 drivers/pci/probe.c __pci_read_base/pci_read_bases/
 * pci_setup_device: memory, prefetchable, I/O and 64-bit BARs and their
 * flags; a 2 GiB BAR; 64-bit BARs above 4 GiB or larger than 4 GiB (0,
 * UNSET); unimplemented BARs; a function answering all ones; the ROM (30h,
 * 38h of a bridge) written with its value ORed with PCI_ROM_ADDRESS_MASK,
 * its enable bit kept; two BARs of a PCI-PCI bridge, one of a CardBus
 * bridge; no sizing of a normal header whose class says PCI-PCI bridge or
 * of a non-compliant device; memory/I/O decode turned off around each
 * register's sizing writes with a word write of the command register (never
 * its status half) and restored, except on a host bridge (mmio_always_on);
 * every register restored; interrupts off while sizing; pci_bar_bytes and
 * pci_bar_flags for entries and copies. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#define CIUKI_CPU_H
#include <stdint.h>
#include <stdbool.h>
static uint32_t irq_save(void);
static void irq_restore(uint32_t);
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include <ciuki/kernel.h>
#include <ciuki/sync.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

/* ---- the CPU: interrupt flag and port I/O ---- */
static uint32_t eflags = 0x200;
static uint32_t irq_save(void) { uint32_t f = eflags; eflags = 0; return f; }
static void irq_restore(uint32_t f) { eflags = f; }
static uint32_t read_eflags(void) { return eflags; }
static void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static uint16_t cpu_inw(uint16_t p) { (void)p; assert(!"unexpected PM read"); return 0; }

/* ---- the configuration space: bus 0 ---- */
struct fn_model {
    uint8_t dev, fn;
    uint32_t id, class_rev, header;
    uint16_t command, status;
    uint32_t bar[6];
    uint64_t size[6];                    /* 0: not implemented; a 64-bit BAR's size on its low half */
    uint32_t rom;
    uint32_t rom_size;                   /* 0: no ROM */
    bool all_ones;                       /* a function that answers every register read with all ones */
    unsigned sizing_writes, sizing_with_decode, word_cmd_writes, dword_cmd_writes, other_writes;
};
static struct fn_model fns[] = {
    /* 0:00.0 host bridge (class 06/00) with an AGP aperture: decode stays on */
    { .dev = 0, .id = 0x71908086u, .class_rev = 0x06000003u, .command = 0x0006, .status = 0x2210,
      .bar = { 0xE8000008u }, .size = { 64u << 20 } },
    /* 0:01.0 display: 128 MiB prefetchable VRAM, 512 KiB MMIO, 256 bytes of
     * I/O, a 128 KiB ROM left enabled by the BIOS */
    { .dev = 1, .id = 0x5c611002u, .class_rev = 0x03000001u, .command = 0x0007, .status = 0x02b0,
      .bar = { 0xD0000008u, 0xEFF80000u, 0x0000C001u }, .size = { 128u << 20, 512u << 10, 256 },
      .rom = 0xEFE00001u, .rom_size = 128u << 10 },
    /* 0:02.0 64-bit memory BARs: 16 KiB below 4 GiB; 1 MiB above 4 GiB;
     * 8 GiB below 4 GiB; a 2 GiB 32-bit BAR never reached (index 6) */
    { .dev = 2, .id = 0x10de0001u, .class_rev = 0x02000001u, .command = 0x0006, .status = 0x0010,
      .bar = { 0xEF000004u, 0, 0x00000004u, 0x00000001u, 0x0000000Cu, 0 },
      .size = { 16u << 10, 0, 1u << 20, 0, 8ull << 30, 0 } },
    /* 0:03.0 decode off already; no BAR, no ROM */
    { .dev = 3, .id = 0x12341234u, .class_rev = 0x0c030000u },
    /* 0:04.0 every register answering all ones (a device not decoding its BARs properly) */
    { .dev = 4, .id = 0x55551111u, .class_rev = 0x04010000u, .command = 0x0003, .all_ones = true },
    /* 0:05.0 a 2 GiB prefetchable BAR */
    { .dev = 5, .id = 0x22221111u, .class_rev = 0x03800000u, .command = 0x0002,
      .bar = { 0x80000008u }, .size = { 2ull << 30 } },
    /* 0:06.0 PCI-PCI bridge (header 1): a 4 KiB BAR0, BAR1 none, a 64 KiB ROM at 38h */
    { .dev = 6, .id = 0x24488086u, .class_rev = 0x06040001u, .header = 1, .command = 0x0007,
      .bar = { 0xEFFFF000u }, .size = { 4u << 10 }, .rom = 0xEFFE0000u, .rom_size = 64u << 10 },
    /* 0:07.0 CardBus bridge (header 2): its 4 KiB socket registers */
    { .dev = 7, .id = 0xac56104cu, .class_rev = 0x06070000u, .header = 2, .command = 0x0007,
      .bar = { 0xEFFFE000u }, .size = { 4u << 10 } },
    /* 0:08.0 a normal header whose class says PCI-PCI bridge (Linux ignores it) */
    { .dev = 8, .id = 0x0000abcdu, .class_rev = 0x06040000u, .command = 0x0007,
      .bar = { 0xEFFFD000u }, .size = { 4u << 10 } },
    /* 0:09.0 a non-compliant device (arch/x86/pci/fixup.c pci_invalid_bar) */
    { .dev = 9, .id = 0x6f608086u, .class_rev = 0x08800000u, .command = 0x0006,
      .bar = { 0xEFFFC000u }, .size = { 4u << 10 } },
};
#define NFN (sizeof(fns) / sizeof(fns[0]))
static uint32_t cf8;
static unsigned config_writes, writes_with_irq;

static struct fn_model *addressed(unsigned *off)
{
    if (!(cf8 & 0x80000000u) || ((cf8 >> 16) & 0xff)) return NULL;
    unsigned dev = (cf8 >> 11) & 31, fn = (cf8 >> 8) & 7;
    *off = cf8 & 0xfc;
    for (unsigned i = 0; i < NFN; i++) if (fns[i].dev == dev && fns[i].fn == fn) return &fns[i];
    return NULL;
}
static unsigned rom_offset(const struct fn_model *f) { return f->header == 1 ? 0x38 : f->header == 0 ? 0x30 : 0; }
/* The writable bits of BAR b: the low half of a BAR keeps its type bits;
 * the upper half of a 64-bit BAR holds bits 63..32 of its address. */
static bool upper_half(const struct fn_model *f, unsigned b) { return b && !f->size[b] && (f->bar[b - 1] & 7u) == 4u && f->size[b - 1]; }
static void outl(uint16_t port, uint32_t v)
{
    if (port == 0xcf8) { cf8 = v; return; }
    assert(port == 0xcfc);
    unsigned off;
    struct fn_model *f = addressed(&off);
    assert(f);
    config_writes++;
    if (eflags & 0x200) writes_with_irq++;
    if (off == 0x04) { f->dword_cmd_writes++; f->command = (uint16_t)v; return; }
    if (off >= 0x10 && off < 0x28) {
        unsigned b = (off - 0x10) / 4;
        if (v == 0xFFFFFFFFu) { f->sizing_writes++; if (f->command & 3u) f->sizing_with_decode++; }
        if (upper_half(f, b)) {
            uint64_t s = f->size[b - 1];
            f->bar[b] = v & (uint32_t)(~(s - 1) >> 32);
        } else if (f->size[b]) {
            uint32_t low = f->bar[b] & ((f->bar[b] & 1u) ? 3u : 15u);
            f->bar[b] = (v & (uint32_t)~(f->size[b] - 1u) & ((f->bar[b] & 1u) ? ~3u : ~15u)) | low;
        }
        return;
    }
    if (off && off == rom_offset(f)) {
        if ((v & 0xFFFFF800u) == 0xFFFFF800u) { f->sizing_writes++; if (f->command & 3u) f->sizing_with_decode++; }
        if (f->rom_size) f->rom = (v & ~(f->rom_size - 1u) & 0xFFFFF800u) | (v & 1u);
        return;
    }
    f->other_writes++;
}
/* Word writes (0CFCh + offset & 2): the command register only. */
static void cpu_outw(uint16_t port, uint16_t v)
{
    unsigned off;
    struct fn_model *f = addressed(&off);
    assert(f && port == 0xcfc && off == 0x04);
    config_writes++;
    if (eflags & 0x200) writes_with_irq++;
    f->word_cmd_writes++;
    f->command = v;
}
static uint32_t inl(uint16_t port)
{
    assert(port == 0xcfc);
    unsigned off;
    struct fn_model *f = addressed(&off);
    if (!f) return 0xFFFFFFFFu;
    if (off == 0) return f->id;
    if (off == 0x04) return f->command | (uint32_t)f->status << 16;
    if (off == 0x08) return f->class_rev;
    if (off == 0x0c) return f->header << 16;
    if (f->all_ones && off >= 0x10 && off <= 0x38) return 0xFFFFFFFFu;
    if (off >= 0x10 && off < 0x28) return f->bar[(off - 0x10) / 4];
    if (off && off == rom_offset(f)) return f->rom;
    return 0;
}

struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
static char last_line[160];
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(last_line, sizeof(last_line), fmt, ap); va_end(ap);
}

bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
static gen_t next_gen = 1;
gen_t gen_alloc(void) { return next_gen++; }
void stackprot_init(void) { }
#include "../../src/kernel/core/registry.c"

#define MEMF (PCI_RES_MEM | PCI_RES_SIZEALIGN)
int main(void)
{
    struct fn_model before[NFN];
    memcpy(before, fns, sizeof(fns));
    CHECK(!registry_buffers_reserve()); /* as kmain, before registry_init */
    g_boot.pci_bios = 0x101;                 /* PCI BIOS present, configuration mechanism #1 */
    CHECK(!registry_buffers_reserve());      /* fx-bootmap2: kmain's permanent registry backing (hosted kpages_alloc) */
    registry_init();
    CHECK(pci_count() == NFN);
    CHECK(!writes_with_irq && eflags == 0x200);
    const struct pci_func *host = pci_get(0), *gpu = pci_get(1), *wide = pci_get(2), *none = pci_get(3),
                          *bad = pci_get(4), *big = pci_get(5), *bridge = pci_get(6), *cardbus = pci_get(7),
                          *odd = pci_get(8), *invalid = pci_get(9);
    /* Sizes and flags (decode_bar, IORESOURCE_SIZEALIGN). */
    CHECK(pci_bar_bytes(host, 0) == 64u << 20 && !pci_bar_bytes(host, 1));
    CHECK(pci_bar_flags(host, 0) == (MEMF | PCI_RES_PREFETCH | 8u));
    CHECK(pci_bar_bytes(gpu, 0) == 128u << 20 && pci_bar_bytes(gpu, 1) == 512u << 10 && pci_bar_bytes(gpu, 2) == 256);
    CHECK(pci_bar_flags(gpu, 0) == (MEMF | PCI_RES_PREFETCH | 8u) && pci_bar_flags(gpu, 1) == MEMF &&
          pci_bar_flags(gpu, 2) == (PCI_RES_IO | PCI_RES_SIZEALIGN | 1u));
    CHECK(!pci_bar_bytes(gpu, 3) && !pci_bar_flags(gpu, 3) && !pci_bar_bytes(gpu, 7));
    /* The ROM: 128 KiB, enabled by the BIOS (IORESOURCE_ROM_ENABLE kept). */
    CHECK(pci_bar_bytes(gpu, PCI_BAR_ROM) == 128u << 10);
    CHECK(pci_bar_flags(gpu, PCI_BAR_ROM) ==
          (PCI_RES_MEM | PCI_RES_PREFETCH | PCI_RES_READONLY | PCI_RES_SIZEALIGN | PCI_RES_ROM_ENABLE));
    /* 64-bit: 16 KiB below 4 GiB; above 4 GiB and 8 GiB UNSET with no size;
     * the upper halves are no BAR of their own. */
    CHECK(pci_bar_bytes(wide, 0) == 16u << 10 && pci_bar_flags(wide, 0) == (MEMF | PCI_RES_MEM_64 | 4u));
    CHECK(!pci_bar_bytes(wide, 1) && !pci_bar_flags(wide, 1));
    CHECK(!pci_bar_bytes(wide, 2) && pci_bar_flags(wide, 2) == (MEMF | PCI_RES_MEM_64 | PCI_RES_UNSET | 4u));
    CHECK(!pci_bar_bytes(wide, 4) && pci_bar_flags(wide, 4) == (MEMF | PCI_RES_MEM_64 | PCI_RES_PREFETCH |
                                                                 PCI_RES_UNSET | PCI_RES_DISABLED | 12u));
    for (unsigned b = 0; b < PCI_BAR_SLOTS; b++)
        CHECK(!pci_bar_bytes(none, b) && !pci_bar_bytes(bad, b) && !pci_bar_flags(none, b) && !pci_bar_flags(bad, b));
    /* A 2 GiB BAR (round 5 refused it). */
    CHECK(pci_bar_bytes(big, 0) == 0x80000000u && pci_bar_flags(big, 0) == (MEMF | PCI_RES_PREFETCH | 8u));
    /* A PCI-PCI bridge: two BARs and the ROM at 38h; a CardBus bridge: one BAR. */
    CHECK(pci_bar_bytes(bridge, 0) == 4u << 10 && !pci_bar_bytes(bridge, 1) && pci_bar_bytes(bridge, PCI_BAR_ROM) == 64u << 10);
    CHECK(pci_bar_flags(bridge, PCI_BAR_ROM) == (PCI_RES_MEM | PCI_RES_PREFETCH | PCI_RES_READONLY | PCI_RES_SIZEALIGN));
    CHECK(pci_bar_bytes(cardbus, 0) == 4u << 10 && !pci_bar_bytes(cardbus, PCI_BAR_ROM));
    /* Never sized: a normal header with the PCI-PCI bridge class, a non-compliant device. */
    CHECK(!pci_bar_bytes(odd, 0) && !pci_bar_bytes(invalid, 0));
    CHECK(!fns[8].sizing_writes && !fns[9].sizing_writes && !fns[8].word_cmd_writes && !fns[9].word_cmd_writes);
    /* A copy (registry_inventory) names the same function. */
    struct pci_func copy = *gpu;
    CHECK(pci_bar_bytes(&copy, 1) == 512u << 10 && pci_bar_flags(&copy, 1) == MEMF && !pci_bar_bytes(NULL, 0));
    copy.dev = 31;
    CHECK(!pci_bar_bytes(&copy, 1) && !pci_bar_flags(&copy, 1));
    /* Every register and command as before (the ROM keeps its enable bit);
     * the inventory recorded the original BAR values of normal headers. */
    for (unsigned i = 0; i < NFN; i++) {
        CHECK(fns[i].command == before[i].command && fns[i].status == before[i].status);
        for (unsigned b = 0; b < 6; b++) CHECK(fns[i].bar[b] == before[i].bar[b]);
        CHECK(fns[i].rom == before[i].rom);
        CHECK(!fns[i].dword_cmd_writes && !fns[i].other_writes);   /* the status half is never written */
    }
    CHECK(gpu->bar[0] == 0xD0000008u && gpu->bar[2] == 0x0000C001u && wide->bar[3] == 1u);
    /* Decode: off around every sizing write, by a word write before and one
     * after each register that has decode on (Linux toggles per BAR), never
     * on the host bridge (mmio_always_on). Sizing writes per function: its
     * BARs (64-bit: both halves) and its ROM. */
    CHECK(fns[0].sizing_writes == 7 && fns[0].sizing_with_decode == 7 && !fns[0].word_cmd_writes);
    for (unsigned i = 1; i < NFN; i++) CHECK(!fns[i].sizing_with_decode);
    CHECK(fns[1].sizing_writes == 7 && fns[1].word_cmd_writes == 2 * 7);           /* 6 BARs + ROM */
    CHECK(fns[2].sizing_writes == 7 && fns[2].word_cmd_writes == 2 * 4);           /* 3 x 64-bit (both halves) + ROM */
    CHECK(!fns[3].word_cmd_writes && fns[3].sizing_writes == 7);                    /* decode already off */
    CHECK(fns[6].sizing_writes == 3 && fns[6].word_cmd_writes == 2 * 3);           /* 2 BARs + ROM at 38h */
    CHECK(fns[7].sizing_writes == 1 && fns[7].word_cmd_writes == 2);                /* 1 BAR, no ROM */
    CHECK(strstr(last_line, "PCI functions") && strstr(last_line, "BARs sized") && strstr(last_line, "ROMs sized"));
    printf("registry BAR sizing at enumeration, as Linux pci_read_bases/__pci_read_base: memory/prefetchable/I/O/"
           "64-bit sizes and flags, a 2 GiB BAR, 64-bit above or larger than 4 GiB UNSET, unimplemented and all-ones "
           "BARs 0, the ROM (30h/38h, enable kept), bridge 2 BARs, CardBus 1, mismatched class and non-compliant "
           "devices untouched; decode off per register by word writes (host bridge left on), status never written, "
           "every register restored, interrupts off; pci_bar_bytes/pci_bar_flags for entries and copies "
           "(%u config writes; \"%s\") PASS\n", config_writes, last_line);
    return 0;
}
