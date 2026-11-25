/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 5 (fx-nv30 amendment 7; docs/design/gpu-platform-complete.md
 * 14.10): the production registry_init/pci_scan (src/kernel/core/registry.c)
 * sizing every BAR of a type-0 function at enumeration, on a configuration
 * space that answers as PCI Local Bus 3.0 6.2.5.1 describes: a BAR's
 * read-only low bits give its size, an all-ones write reads back as the
 * size mask. Checked: memory, prefetchable, I/O and 64-bit BARs; an
 * unimplemented BAR; a 64-bit BAR above 4 GiB; a function answering all
 * ones; every BAR and the command register restored; memory/I/O decode off
 * while a BAR holds all ones (never for a host bridge); no status bit
 * acknowledged; interrupts off throughout; pci_bar_bytes for entries and
 * for copies. */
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

/* ---- the configuration space: bus 0, five functions ---- */
struct fn_model {
    uint8_t dev, fn;
    uint32_t id, class_rev, header;
    uint16_t command, status;
    uint32_t bar[6], size[6];            /* size 0: not implemented; I/O: bit 0 of bar */
    bool all_ones;                       /* a function that answers every read with all ones */
};
static struct fn_model fns[] = {
    /* 0:00.0 host bridge (class 06/00) with an AGP aperture: decode stays on */
    { 0, 0, 0x71908086u, 0x06000003u, 0, 0x0006, 0x2210, { 0xE8000008u }, { 64u << 20 }, false },
    /* 0:01.0 display: 128 MiB prefetchable VRAM, 512 KiB MMIO, 256 bytes of I/O */
    { 1, 0, 0x5c611002u, 0x03000001u, 0, 0x0007, 0x02b0,
      { 0xD0000008u, 0xEFF80000u, 0x0000C001u }, { 128u << 20, 512u << 10, 256 }, false },
    /* 0:02.0 a 64-bit memory BAR below 4 GiB (16 KiB) and one above 4 GiB */
    { 2, 0, 0x10de0001u, 0x02000001u, 0, 0x0006, 0x0010,
      { 0xEF000004u, 0, 0x00000004u, 0x00000001u }, { 16u << 10, 0, 1u << 20, 0 }, false },
    /* 0:03.0 decode off already; no BAR implemented */
    { 3, 0, 0x12341234u, 0x0c030000u, 0, 0x0000, 0x0000, { 0 }, { 0 }, false },
    /* 0:04.0 BARs answering all ones (a device not decoding its BARs properly) */
    { 4, 0, 0x55551111u, 0x04010000u, 0, 0x0003, 0x0000, { 0 }, { 0 }, true },
};
#define NFN (sizeof(fns) / sizeof(fns[0]))
static uint32_t cf8;
static unsigned config_writes, ones_written, ones_with_decode, status_acks, writes_with_irq;

static struct fn_model *addressed(unsigned *off)
{
    if (!(cf8 & 0x80000000u) || ((cf8 >> 16) & 0xff)) return NULL;
    unsigned dev = (cf8 >> 11) & 31, fn = (cf8 >> 8) & 7;
    *off = cf8 & 0xfc;
    for (unsigned i = 0; i < NFN; i++) if (fns[i].dev == dev && fns[i].fn == fn) return &fns[i];
    return NULL;
}
static void outl(uint16_t port, uint32_t v)
{
    if (port == 0xcf8) { cf8 = v; return; }
    assert(port == 0xcfc);
    unsigned off;
    struct fn_model *f = addressed(&off);
    assert(f);
    config_writes++;
    if (eflags & 0x200) writes_with_irq++;
    if (off == 0x04) {
        f->command = (uint16_t)v;
        if ((v >> 16) & f->status) status_acks++;          /* a 1 written to a set RW1C status bit */
        return;
    }
    assert(off >= 0x10 && off < 0x28);
    unsigned b = (off - 0x10) / 4;
    if (v == 0xFFFFFFFFu) { ones_written++; if (f->command & 3u) ones_with_decode++; }
    if (!f->size[b]) {                                     /* not implemented: reads 0 */
        bool upper = b && (f->bar[b - 1] & 7u) == 4u;     /* the upper half of a 64-bit BAR */
        if (upper) f->bar[b] = v;
        return;
    }
    uint32_t low = f->bar[b] & ((f->bar[b] & 1u) ? 3u : 15u);
    f->bar[b] = (v & ~(f->size[b] - 1u)) | low;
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
    if (off >= 0x10 && off < 0x28) return f->all_ones ? 0xFFFFFFFFu : f->bar[(off - 0x10) / 4];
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

int main(void)
{
    struct fn_model before[NFN];
    memcpy(before, fns, sizeof(fns));
    g_boot.pci_bios = 0x101;                 /* PCI BIOS present, configuration mechanism #1 */
    registry_init();
    CHECK(pci_count() == NFN);
    CHECK(!writes_with_irq && eflags == 0x200);
    /* Sizes: host bridge 64 MiB; display 128 MiB, 512 KiB, 256 bytes of I/O;
     * 64-bit 16 KiB (upper half 0), above 4 GiB 0; none; all ones none. */
    const struct pci_func *host = pci_get(0), *gpu = pci_get(1), *wide = pci_get(2), *none = pci_get(3), *bad = pci_get(4);
    CHECK(pci_bar_bytes(host, 0) == 64u << 20 && !pci_bar_bytes(host, 1));
    CHECK(pci_bar_bytes(gpu, 0) == 128u << 20 && pci_bar_bytes(gpu, 1) == 512u << 10 && pci_bar_bytes(gpu, 2) == 256);
    CHECK(!pci_bar_bytes(gpu, 3) && !pci_bar_bytes(gpu, 6));
    CHECK(pci_bar_bytes(wide, 0) == 16u << 10 && !pci_bar_bytes(wide, 1) && !pci_bar_bytes(wide, 2) &&
          !pci_bar_bytes(wide, 3));
    for (unsigned b = 0; b < 6; b++) CHECK(!pci_bar_bytes(none, b) && !pci_bar_bytes(bad, b));
    /* A copy (registry_inventory) names the same function. */
    struct pci_func copy = *gpu;
    CHECK(pci_bar_bytes(&copy, 1) == 512u << 10 && !pci_bar_bytes(NULL, 0));
    copy.dev = 9;
    CHECK(!pci_bar_bytes(&copy, 1));
    /* Every BAR and command register as before; the inventory recorded the
     * original BAR values; no status bit acknowledged. */
    for (unsigned i = 0; i < NFN; i++) {
        CHECK(fns[i].command == before[i].command && fns[i].status == before[i].status);
        for (unsigned b = 0; b < 6; b++) CHECK(fns[i].bar[b] == before[i].bar[b]);
    }
    CHECK(gpu->bar[0] == 0xD0000008u && gpu->bar[2] == 0x0000C001u && wide->bar[3] == 1u && !status_acks);
    /* All ones written with decode off, except into the host bridge's BARs
     * (6 BAR writes there with decode left on, as Linux's mmio_always_on). */
    /* Every BAR of the five functions takes one all-ones write; the function
     * whose BARs read all ones also gets its read value back (6 more), as
     * __pci_read_base writes back what it read. */
    CHECK(ones_written == NFN * 6 + 6 && ones_with_decode == 6);
    CHECK(strstr(last_line, "PCI functions") && strstr(last_line, "BARs sized"));
    printf("registry BAR sizing at enumeration: memory/prefetchable/I/O/64-bit sizes, unimplemented, above 4 GiB "
           "and all-ones BARs 0; BARs, command and status restored; decode off while sizing (host bridge left on); "
           "interrupts off; pci_bar_bytes for entries and copies (%u config writes; \"%s\") PASS\n",
           config_writes, last_line);
    return 0;
}
