/* Production MTRR planner/programmer and VMM mappings on synthetic hardware.
 * No privileged instruction is executed. ASan/UBSan host harness.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAIL mtrr:%d %s\n", __LINE__, #x); failures++; } } while (0)
struct ciuki_boot_info g_boot;
static uint64_t msrs[0x400];
static uint32_t host_cr0, host_cr3, host_cr4, host_flags;
static unsigned msr_reads, msr_writes, cpuid_reads;
static uint32_t revoked_aliases[3];
static uint32_t leaf_max, leaf_features, leaf_ecx, extended_max, physical_bits;
static uint32_t leaf_signature, vendor_words[3];   /* fx-bciwc round 2: CPUID.0 vendor, CPUID.1:EAX */
static bool tcg, ignored_writes;
static char log_line[240];
static unsigned logs;
struct event { char kind; uint32_t reg; uint64_t value; };
static struct event events[64];
static unsigned event_count;
static void event(char kind, uint32_t reg, uint64_t value)
{
    CHECK(event_count < ARRAY_SIZE(events));
    if (event_count < ARRAY_SIZE(events)) events[event_count++] = (struct event){kind, reg, value};
}
static uint32_t host_irq_save(void)
{
    uint32_t f = host_flags; host_flags &= ~0x200u; event('I', 0, f); return f;
}
static void host_irq_restore(uint32_t flags) { host_flags = flags; event('i', 0, flags); }
static void host_cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    cpuid_reads++; *a = *b = *c = *d = 0;
    if (!leaf) { *a = leaf_max; *b = vendor_words[0]; *d = vendor_words[1]; *c = vendor_words[2]; }
    else if (leaf == 1) { *a = leaf_signature; *d = leaf_features; *c = leaf_ecx; }
    else if (leaf == 0x80000000) *a = extended_max;
    else if (leaf == 0x80000008) *a = physical_bits;
    else if (leaf == 0x40000000 && tcg) {
        *a = 0x40000001; *b = 0x54474354; *c = 0x43544743; *d = 0x47435447;
    }
}
static uint64_t host_rdmsr(uint32_t reg)
{
    CHECK(reg < ARRAY_SIZE(msrs)); msr_reads++; return msrs[reg];
}
static void host_wrmsr(uint32_t reg, uint64_t value)
{
    CHECK(!(host_flags & 0x200) && (host_cr0 & CR0_CD) && !(host_cr0 & CR0_NW));
    CHECK(reg == 0x2FF || reg == 0x277 || (reg >= 0x200 && reg < 0x210));
    for (unsigned i = 0; i < ARRAY_SIZE(revoked_aliases); i++)
        if (revoked_aliases[i]) CHECK(!vmm_kernel_pte(revoked_aliases[i]));
    event('M', reg, value); msr_writes++;
    if (!ignored_writes) msrs[reg] = value;
}
static uint32_t host_read_cr0(void) { return host_cr0; }
static uint32_t host_read_cr3(void) { return host_cr3; }
static uint32_t host_read_cr4(void) { return host_cr4; }
static void host_write_cr0(uint32_t value) { CHECK(!(host_flags & 0x200)); event('0', 0, value); host_cr0 = value; }
static void host_write_cr3(uint32_t value) { event('3', 0, value); host_cr3 = value; }
static void host_write_cr4(uint32_t value) { event('4', 0, value); host_cr4 = value; }
static void host_wbinvd(void) { CHECK(!(host_flags & 0x200)); event('B', 0, 0); }
static unsigned invalidations;
static void host_invlpg(uint32_t va) { (void)va; invalidations++; }
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(log_line, sizeof(log_line), fmt, ap); va_end(ap); logs++;
}
void panic(const char *fmt, ...) { (void)fmt; abort(); }

#undef irq_save
#define irq_save host_irq_save
#define irq_restore host_irq_restore
#define cpuid host_cpuid
#define rdmsr host_rdmsr
#define wrmsr host_wrmsr
#define read_cr0 host_read_cr0
#define read_cr3 host_read_cr3
#define read_cr4 host_read_cr4
#define write_cr0 host_write_cr0
#define write_cr3 host_write_cr3
#define write_cr4 host_write_cr4
#define wbinvd host_wbinvd
#define invlpg host_invlpg
#include "../../src/kernel/core/mtrr.c"

/* fx-patwc round 2: the PCI inventory (registry.c), as a test sets it. */
static struct pci_func fake_pci[4];
static uint32_t fake_bar_size[4][6], fake_bar_flags[4][6];
static unsigned fake_pci_count;
unsigned pci_count(void) { return fake_pci_count; }
const struct pci_func *pci_get(unsigned i) { return i < fake_pci_count ? &fake_pci[i] : 0; }
uint32_t pci_bar_bytes(const struct pci_func *f, unsigned bar)
{ return f >= fake_pci && f < fake_pci + fake_pci_count && bar < 6 ? fake_bar_size[f - fake_pci][bar] : 0; }
uint32_t pci_bar_flags(const struct pci_func *f, unsigned bar)
{ return f >= fake_pci && f < fake_pci + fake_pci_count && bar < 6 ? fake_bar_flags[f - fake_pci][bar] : 0; }
static void fake_bar(unsigned fn, uint8_t class_code, unsigned bar, uint32_t base, uint32_t size)
{
    if (fn >= fake_pci_count) fake_pci_count = fn + 1;
    fake_pci[fn].vendor = 0x1002; fake_pci[fn].class_code = class_code; fake_pci[fn].fn = (uint8_t)fn;
    fake_pci[fn].bar[bar] = base | 8u;   /* memory, prefetchable */
    fake_bar_size[fn][bar] = size; fake_bar_flags[fn][bar] = PCI_RES_MEM | PCI_RES_PREFETCH;
}

/* Exercise the real framebuffer/MMIO PTE writer, including the console's
 * second alias. Unused VMM functions are removed at link time. */
static uint8_t ram[2 * 1024 * 1024] __attribute__((aligned(4096)));
#undef P2V
#define P2V(p) ((void *)(ram + (uint32_t)(p)))
void kpreempt_point(void) { }
#include "../../src/kernel/core/vmm.c"

static void bios_range(unsigned slot, uint64_t base, uint64_t size, unsigned type)
{
    msrs[MTRR_BASE + 2 * slot] = base | type;
    msrs[MTRR_BASE + 2 * slot + 1] = (address_mask(physical_bits) & ~(size - 1)) | MTRR_VALID;
}
static void fresh(void)
{
    memset(&g_boot, 0, sizeof(g_boot)); memset(msrs, 0, sizeof(msrs));
    memset(revoked_aliases, 0, sizeof(revoked_aliases)); memset(&state, 0, sizeof(state)); memset(&owned, 0, sizeof(owned)); memset(original, 0, sizeof(original)); attempted = enabled = false;
    memset(devices, 0, sizeof(devices)); memset(&device_state, 0, sizeof(device_state)); erratum_state = 0;
    memset(fake_pci, 0, sizeof(fake_pci)); memset(fake_bar_size, 0, sizeof(fake_bar_size));
    memset(fake_bar_flags, 0, sizeof(fake_bar_flags)); fake_pci_count = 0;
    host_cr0 = CR0_PE | CR0_PG | CR0_WP; host_cr3 = 0x1000; host_cr4 = CR4_PGE | CR4_PSE;
    host_flags = 0x202; leaf_max = 1; leaf_features = (1u << 5) | (1u << 12) | (1u << 16);
    leaf_ecx = 0; extended_max = 0x80000008; physical_bits = 36; tcg = ignored_writes = false;
    leaf_signature = 0; memset(vendor_words, 0, sizeof(vendor_words));
    msr_reads = msr_writes = cpuid_reads = event_count = logs = 0; log_line[0] = 0;
    msrs[MTRR_CAP] = 8 | MTRR_CAP_FIXED | MTRR_CAP_WC;
    msrs[MTRR_DEF] = MTRR_ENABLE | MTRR_FIXED | TYPE_WB;
    msrs[PAT_MSR] = 0x0007040600070406ull;
    msrs[0x259] = 0; /* BIOS UC VGA fixed range; must never be written */
    bios_range(0, 0, 128u << 20, TYPE_WB);
    g_boot.flags = CBI_F_VBE_CTRL_VALID;
    g_boot.fb_phys = 0xE0000000; g_boot.fb_pitch = 4096; g_boot.fb_height = 768;
    g_boot.vbe_ctrl[18] = 128; /* 8 MiB aperture */
    g_boot.e820_count = 2;
    g_boot.e820[0] = (struct ciuki_e820){.base = 0, .length = 128u << 20, .type = 1};
    g_boot.e820[1] = (struct ciuki_e820){.base = 0xE0000000, .length = 256u << 20, .type = 2};
    memset(ram, 0, sizeof(ram)); kpd_phys = 0x1000; kpd = P2V(kpd_phys); mmio_next = MMIO_REGION;
    mmio_released_count = 0;
    for (unsigned i = 768; i < 1023; i++) kpd[i] = (0x10000u + (i - 768) * PAGE_SIZE) | PTE_P | PTE_W;
}
static struct mtrr_state snapshot(void)
{
    struct mtrr_state s = {.bits = physical_bits, .count = 8, .cap = msrs[MTRR_CAP], .def = msrs[MTRR_DEF]};
    for (unsigned i = 0; i < s.count; i++) s.pair[i] = (struct mtrr_pair){msrs[0x200 + 2 * i], msrs[0x201 + 2 * i]};
    return s;
}
static void expect_plan(uint32_t base, uint32_t bytes, uint64_t aperture,
                        unsigned count, uint64_t first, uint64_t second)
{
    struct mtrr_state s = snapshot(); struct wc_plan p;
    CHECK(!strcmp(plan_wc(&s, base, bytes, aperture, &p), "ok")); CHECK(p.count == count);
    CHECK(p.range[0].base == base && p.range[0].size == first && p.range[0].slot == 1);
    if (count == 2) CHECK(p.range[1].base == (uint64_t)base + first && p.range[1].size == second && p.range[1].slot == 2);
}
static void arithmetic_tests(void)
{
    fresh();
    expect_plan(0xE0000000, 3u << 20, 8u << 20, 1, 4u << 20, 0);
    expect_plan(0xE0000000, PAGE_SIZE, PAGE_SIZE, 1, PAGE_SIZE, 0);
    expect_plan(0xE0000000, PAGE_SIZE - 1, PAGE_SIZE, 1, PAGE_SIZE, 0);
    expect_plan(0xE0100000, 3u << 20, 8u << 20, 2, 1u << 20, 2u << 20);
    expect_plan(0xE0200000, 3u << 20, 8u << 20, 2, 2u << 20, 1u << 20);
    expect_plan(0xE0300000, 5u << 20, 8u << 20, 2, 1u << 20, 4u << 20);
    expect_plan(0xFFFFE000, 8192, 8192, 1, 8192, 0); /* exclusive end at 4 GiB */
    struct mtrr_state s = snapshot(); struct wc_plan p;
    /* fx-dosvesa: three aligned pairs (1+2+2 MiB) instead of a refusal. */
    CHECK(!strcmp(plan_wc(&s, 0xE0100000, 5u << 20, 8u << 20, &p), "ok") && p.count == 3);
    CHECK(p.range[0].size == (1u << 20) && p.range[1].size == (2u << 20) && p.range[2].size == (2u << 20));
    CHECK(p.range[1].base == 0xE0200000 && p.range[2].base == 0xE0400000 && p.covered == (5u << 20));
    CHECK(!strcmp(plan_wc(&s, 0xE0000001, 1, PAGE_SIZE, &p), "invalid-range"));
    CHECK(!strcmp(plan_wc(&s, 0xA0000, 0x20000, 0x20000, &p), "invalid-range"));
    CHECK(!strcmp(plan_wc(&s, 0xE0000000, 0, 0, &p), "invalid-range"));
    CHECK(!strcmp(plan_wc(&s, 0xFFFFF000, 8192, 8192, &p), "invalid-range"));
    CHECK(!strcmp(plan_wc(&s, 0xE0000000, 3u << 20, 2u << 20, &p), "aperture-size"));
    expect_plan(0xE0000000, 3u << 20, 3u << 20, 2, 2u << 20, 1u << 20);
    bios_range(3, 0xE0300000, 1u << 20, 0); /* one range pads into BIOS UC; split avoids it */
    expect_plan(0xE0000000, 3u << 20, 8u << 20, 2, 2u << 20, 1u << 20);
    bios_range(3, 0xE0200000, 1u << 20, 0); s = snapshot();
    CHECK(!strcmp(plan_wc(&s, 0xE0000000, 3u << 20, 8u << 20, &p), "unsafe-range") && !p.count);
    fresh(); bios_range(3, 0x100000000ull, 1u << 20, TYPE_WB); /* upper bits preserved */
    expect_plan(0xE0000000, 3u << 20, 8u << 20, 1, 4u << 20, 0);
    msrs[0x207] ^= 1u << 22; s = snapshot();
    CHECK(!strcmp(plan_wc(&s, 0xE0000000, 3u << 20, 8u << 20, &p), "invalid-bios-range"));
    fresh(); msrs[0x200] |= 1ull << 50; s = snapshot();
    CHECK(!strcmp(plan_wc(&s, 0xE0000000, PAGE_SIZE, PAGE_SIZE, &p), "invalid-bios-range"));
    fresh();
    for (unsigned type = 1; type <= 4; type++) {
        if (type == 2) continue;
        g_boot.e820[1] = (struct ciuki_e820){.base = 0xE0200000, .length = 1u << 20, .type = type}; s = snapshot();
        CHECK(!strcmp(plan_wc(&s, 0xE0000000, 3u << 20, 8u << 20, &p), "unsafe-range"));
    }
}
static void expect_event(unsigned *at, char kind, uint32_t reg, uint64_t value)
{
    CHECK(*at < event_count);
    if (*at < event_count) CHECK(events[*at].kind == kind && events[*at].reg == reg && events[*at].value == value);
    (*at)++;
}
static void sequence_tests(bool global, bool interrupts, bool split)
{
    fresh(); if (!global) host_cr4 &= ~CR4_PGE; if (!interrupts) host_flags &= ~0x200u;
    if (split) g_boot.fb_phys = 0xE0100000;
    uint32_t cr0 = host_cr0, cr4 = host_cr4, flags = host_flags;
    uint64_t bios_base = msrs[0x200], bios_mask = msrs[0x201], pat = msrs[PAT_MSR], def = msrs[MTRR_DEF];
    CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20));
    unsigned at = 0;
    expect_event(&at, 'I', 0, flags);
    expect_event(&at, '0', 0, cr0 | CR0_CD);
    expect_event(&at, 'B', 0, 0);
    expect_event(&at, global ? '4' : '3', 0, global ? cr4 & ~CR4_PGE : 0x1000);
    expect_event(&at, 'M', MTRR_DEF, def & ~MTRR_ENABLE);
    expect_event(&at, 'M', 0x203, 0);
    expect_event(&at, 'M', 0x202, (uint64_t)g_boot.fb_phys | TYPE_WC);
    expect_event(&at, 'M', 0x203, split ? 0xFFFF00800ull : 0xFFFC00800ull);
    if (split) {
        expect_event(&at, 'M', 0x205, 0);
        expect_event(&at, 'M', 0x204, 0xE0200001);
        expect_event(&at, 'M', 0x205, 0xFFFE00800ull);
    }
    expect_event(&at, 'M', MTRR_DEF, def);
    expect_event(&at, 'B', 0, 0);
    expect_event(&at, '3', 0, 0x1000);
    expect_event(&at, '0', 0, cr0);
    if (global) expect_event(&at, '4', 0, cr4);
    expect_event(&at, 'i', 0, flags); CHECK(at == event_count);
    CHECK(host_cr0 == cr0 && host_cr4 == cr4 && host_flags == flags);
    CHECK(msrs[0x200] == bios_base && msrs[0x201] == bios_mask && msrs[PAT_MSR] == pat && msrs[0x259] == 0);
    CHECK(msr_writes == (split ? 8u : 5u));
    unsigned writes = msr_writes, reads = msr_reads, records = logs;
    CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && msr_writes == writes && msr_reads == reads && logs == records);
}
static void gating_tests(void)
{
    for (unsigned n = 0; n < 11; n++) {
        fresh();
        const char *reason;
        switch (n) {
        case 0: leaf_max = 0; reason = "no-cpuid"; break;
        case 1: leaf_features &= ~(1u << 12); reason = "no-mtrr"; break;
        case 2: leaf_features &= ~(1u << 5); reason = "no-msr"; break;
        case 3: msrs[MTRR_CAP] &= ~MTRR_CAP_WC; reason = "no-wc"; break;
        case 4: msrs[MTRR_DEF] &= ~MTRR_ENABLE; reason = "mtrrs-disabled"; break;
        case 5: msrs[MTRR_DEF] &= ~MTRR_FIXED; reason = "mtrrs-disabled"; break;
        case 6: msrs[PAT_MSR] &= ~0xFFull; reason = "pat-layout"; break;
        case 7: physical_bits = 0; reason = "physical-width"; break;
        case 8: physical_bits = 53; reason = "physical-width"; break;
        case 9: for (unsigned i = 1; i < 8; i++) bios_range(i, (uint64_t)i << 30, 1u << 20, TYPE_WB); reason = "no-free-range"; break;
        default: host_cr0 |= CR0_CD; reason = "caches-disabled"; break;
        }
        CHECK(!mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && !msr_writes);
        CHECK(strstr(log_line, reason) && host_flags == 0x202);
        if (n < 3 || n == 7 || n == 8 || n == 10) CHECK(!msr_reads);
    }
    fresh(); leaf_ecx = 1u << 31; tcg = true; leaf_features &= ~(1u << 12);
    CHECK(!mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && !msr_reads && !msr_writes);
    CHECK(strstr(log_line, "hypervisor=qemu-tcg") && strstr(log_line, "result=no-mtrr"));
    fresh(); leaf_ecx = 1u << 31; tcg = true;
    CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && msr_writes == 5);
    fresh(); leaf_ecx = 1u << 31; leaf_features &= ~(1u << 12);
    CHECK(!mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && !msr_reads && strstr(log_line, "hypervisor=other"));
    fresh(); ignored_writes = true; leaf_ecx = 1u << 31; tcg = true;
    CHECK(!mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && strstr(log_line, "readback-failed") && !enabled);
    fresh(); extended_max = 0x80000000; physical_bits = 36; leaf_features &= ~(1u << 16);
    CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && state.bits == 36 && msrs[0x203] == 0xFFFC00800ull);
    fresh(); physical_bits = 40; bios_range(0, 0, 128u << 20, TYPE_WB);
    CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && msrs[0x203] == 0xFFFFC00800ull);
    fresh(); physical_bits = 32; bios_range(0, 0, 128u << 20, TYPE_WB);
    CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && msrs[0x203] == 0xFFC00800ull);
    fresh(); g_boot.flags |= CBI_F_TEXT_MODE;
    CHECK(!mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && !cpuid_reads && !msr_reads);
    fresh(); CHECK(!mtrr_framebuffer_enable(0xA0000, 3u << 20) && !cpuid_reads && !msr_reads);
    fresh(); g_boot.fb_phys = 0xE0100000;
    for (unsigned i = 2; i < 8; i++) bios_range(i, (uint64_t)i << 30, 1u << 20, TYPE_WB);
    CHECK(!mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && !msr_writes && strstr(log_line, "no-free-range"));
}
static void mapping_tests(void)
{
    for (unsigned mode = 0; mode < 3; mode++) {
        fresh();
        if (mode == 1) leaf_features &= ~(1u << 12);
        if (mode == 2) ignored_writes = true;
        void *first = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
        CHECK(first != 0);
        void *second = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
        CHECK(second && second != first);
        uint32_t cache = mode ? PTE_PCD | PTE_PWT : 0;
        for (unsigned i = 0; i < 768; i++) {
            uint32_t va = (uint32_t)(uintptr_t)first + i * PAGE_SIZE;
            CHECK(vmm_kernel_pte(va) == (0xE0000000 + i * PAGE_SIZE) + (PTE_P | PTE_W | cache));
            CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)second + i * PAGE_SIZE) == vmm_kernel_pte(va));
        }
        CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)first + (3u << 20)));
        void *vga = vmm_map_mmio(0xA0000, 0x20000, true);
        CHECK((vmm_kernel_pte((uint32_t)(uintptr_t)vga) & 0xFFF) == (PTE_P | PTE_W | PTE_PCD | PTE_PWT));
    }
    fresh(); mmio_next = MMIO_END - PAGE_SIZE;
    CHECK(!vmm_map_framebuffer(g_boot.fb_phys, 3u << 20) && !msr_reads && !msr_writes);
}
/* Boot aliases, new pitch/base, slot retirement, repeated restore and UC
 * fallback all use the production range planner and PTE writer. */
static void runtime_mapping_tests(void)
{
    fresh();
    /* An invalid pair can contain stale fields; retirement restores them. */
    msrs[0x204] = 0xD0000006;
    msrs[0x205] = address_mask(36) & ~((1u << 20) - 1);
    uint64_t spare_base = msrs[0x204], spare_mask = msrs[0x205];
    g_boot.version = 2;
    g_boot.display.tag = CBI_DISPLAY_TAG;
    g_boot.display.size = sizeof(g_boot.display);
    g_boot.display.vram_bytes = 8u << 20;
    g_boot.flags &= ~CBI_F_VBE_CTRL_VALID; /* v2 extent supplies padding bounds */
    void *console = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
    void *presenter = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
    CHECK(console && presenter && enabled);
    vmm_revoke_mmio(console, 3u << 20);
    vmm_revoke_mmio(presenter, 3u << 20);
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)console));
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)presenter));
    void *window = vmm_reserve_mmio(9u << 20);
    CHECK(window != 0);
    revoked_aliases[0] = (uint32_t)(uintptr_t)console;
    revoked_aliases[1] = (uint32_t)(uintptr_t)presenter;
    revoked_aliases[2] = (uint32_t)(uintptr_t)window;
    uint64_t bios_base = msrs[0x200], bios_mask = msrs[0x201];
    const uint32_t bases[] = {0xE0000000, 0xE0100000, 0xE0000000, 0xE0100000, 0xE0000000};
    const uint32_t sizes[] = {5u << 20, 3u << 20, 1u << 20, 3u << 20, 3u << 20};
    for (unsigned n = 0; n < ARRAY_SIZE(bases); n++) {
        event_count = 0;
        CHECK(vmm_replace_framebuffer(window, 9u << 20, bases[n], sizes[n]) == window);
        CHECK(enabled && owned.count == (n == 1 || n == 3 ? 2u : 1u));
        for (unsigned i = 0; i < sizes[n]; i += PAGE_SIZE)
            CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)window + i) == (bases[n] + i + PTE_P + PTE_W));
        CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)window + sizes[n]));
        CHECK(msrs[0x200] == bios_base && msrs[0x201] == bios_mask);
        CHECK(!(msrs[0x205] & MTRR_VALID) || owned.count == 2);
        if (owned.count == 1) CHECK(msrs[0x204] == spare_base && msrs[0x205] == spare_mask);
        CHECK(owned.range[0].slot == 1 && !(msrs[0x207] & MTRR_VALID));
        CHECK(host_flags == 0x202 && !(host_cr0 & (CR0_CD | CR0_NW)));
    }
    unsigned writes = msr_writes;
    event_count = 0;
    CHECK(vmm_replace_mmio(window, 9u << 20, 0xE0000000, PAGE_SIZE) == window);
    CHECK(msr_writes == writes && (vmm_kernel_pte((uint32_t)(uintptr_t)window) & (PTE_PCD | PTE_PWT)) == (PTE_PCD | PTE_PWT));
    event_count = 0;
    CHECK(vmm_replace_framebuffer(window, 9u << 20, 0xE0000003, PAGE_SIZE));
    CHECK(!enabled && msr_writes == writes);
    CHECK((vmm_kernel_pte((uint32_t)(uintptr_t)window) & (PTE_PCD | PTE_PWT)) == (PTE_PCD | PTE_PWT));
    event_count = 0;
    CHECK(vmm_replace_framebuffer(window, 9u << 20, 0x100000, PAGE_SIZE));
    CHECK(!enabled && msr_writes == writes); /* BIOS RAM + E820 refuse WC */
    event_count = 0;
    CHECK(vmm_replace_framebuffer(window, 9u << 20, 0xE0000000, 3u << 20) && enabled);
    writes = msr_writes;
    msrs[0x202] = 0xE0000000; /* firmware changed owned WC into UC */
    event_count = 0;
    CHECK(vmm_replace_framebuffer(window, 9u << 20, 0xE1000000, 3u << 20));
    CHECK(!enabled && msr_writes == writes && msrs[0x202] == 0xE0000000);
    CHECK(strstr(log_line, "owned-range-changed"));
    CHECK((vmm_kernel_pte((uint32_t)(uintptr_t)window) & (PTE_PCD | PTE_PWT)) == (PTE_PCD | PTE_PWT));
    fresh(); leaf_features &= ~(1u << 12);
    window = vmm_reserve_mmio(4u << 20);
    CHECK(vmm_replace_framebuffer(window, 4u << 20, 0xE0000000, 3u << 20));
    CHECK(!enabled && !msr_reads && !msr_writes);
    CHECK((vmm_kernel_pte((uint32_t)(uintptr_t)window) & (PTE_PCD | PTE_PWT)) == (PTE_PCD | PTE_PWT));
    fresh(); window = vmm_reserve_mmio(PAGE_SIZE);
    CHECK(!vmm_replace_framebuffer(window, PAGE_SIZE, 0xE0000000, 3u << 20) && !msr_reads && !msr_writes);
}
static void firmware_mapping_tests(void)
{
    fresh();
    const uint32_t addresses[]={0x1ff7c000,0x1ff7cff0,0x40000ff0,0xfffffffau};
    const uint32_t lengths[]={1717,1717,UINT16_MAX,6};
    for(unsigned n=0;n<ARRAY_SIZE(addresses);n++) {
        uint32_t start=mmio_next,phys=addresses[n],bytes=lengths[n];
        uint32_t off=phys&(PAGE_SIZE-1),span=PAGE_ALIGN_UP(off+bytes);
        const void *mapped=vmm_map_physical_ro(phys,bytes);
        CHECK((uintptr_t)mapped==start+off && mmio_next==start+span+PAGE_SIZE);
        for(uint32_t i=0;i<span;i+=PAGE_SIZE)
            CHECK(vmm_kernel_pte(start+i)==(PAGE_ALIGN_DOWN(phys)+i+PTE_P));
        CHECK(!vmm_kernel_pte(start+span)); /* guard */
        unsigned before=invalidations;
        vmm_revoke_mmio((void *)mapped,bytes);
        CHECK(invalidations-before==span/PAGE_SIZE);
        for(uint32_t i=0;i<span+PAGE_SIZE;i+=PAGE_SIZE)CHECK(!vmm_kernel_pte(start+i));
    }
    CHECK(!msr_reads && !msr_writes); /* no framebuffer cache-policy changes */
    uint32_t next=mmio_next;
    CHECK(!vmm_map_physical_ro(0x1ff7c000,0) && mmio_next==next);
    CHECK(!vmm_map_physical_ro(0xfffffffa,7) && mmio_next==next);
    mmio_next=MMIO_END-2*PAGE_SIZE;
    CHECK(!vmm_map_physical_ro(0x1ff7cfff,2)); /* two pages plus guard do not fit */
    CHECK(mmio_next==MMIO_END-2*PAGE_SIZE && !vmm_kernel_pte(mmio_next));
    const void *last=vmm_map_physical_ro(0x1ff7c000,PAGE_SIZE);
    CHECK(last && mmio_next==MMIO_END);
    CHECK(!vmm_map_physical_ro(0x1ff7c000,1));
    vmm_revoke_mmio((void *)last,PAGE_SIZE);
    CHECK(!vmm_kernel_pte(MMIO_END-2*PAGE_SIZE) && !vmm_kernel_pte(MMIO_END-PAGE_SIZE));
    puts("VMM firmware window: bounded read-only supervisor PTEs, offsets, guard, revoke/TLB invalidation, 4 GiB bounds and arena exhaustion PASS");
}
/* fx-tlb: one memory type per 4 MiB direct-map page (SDM Vol. 3A 12.11.9,
 * Pentium III E106). Read-only: no MSR or CR write, no cache disable. */
static void uniform_tests(void)
{
    const uint32_t M = 1u << 20;
    fresh();
    CHECK(mtrr_range_uniform(4 * M, 4 * M) && mtrr_range_uniform(124 * M, 4 * M));   /* inside BIOS WB 0-128 MiB */
    CHECK(mtrr_range_uniform(128 * M, 4 * M) && mtrr_range_uniform(0xE0000000, 4 * M)); /* outside every pair */
    CHECK(!mtrr_range_uniform(0, 4 * M));                                             /* fixed ranges */
    CHECK(!mtrr_range_uniform(2 * M, 4 * M) && !mtrr_range_uniform(4 * M, 3 * M) && !mtrr_range_uniform(4 * M, 2048));
    bios_range(1, 33 * M, M, 0);                     /* a 1 MiB UC hole inside one block */
    CHECK(!mtrr_range_uniform(32 * M, 4 * M) && mtrr_range_uniform(36 * M, 4 * M) && mtrr_range_uniform(28 * M, 4 * M));
    CHECK(mtrr_range_uniform(33 * M, M) && mtrr_range_uniform(32 * M, M));
    bios_range(1, 32 * M, 8 * M, 0);                 /* a whole-block override: one type */
    CHECK(mtrr_range_uniform(32 * M, 4 * M) && mtrr_range_uniform(36 * M, 4 * M) && !mtrr_range_uniform(32 * M, 16 * M));
    bios_range(1, 0x100000000ull, 4 * M, 0);         /* upper address bits miss the block */
    CHECK(mtrr_range_uniform(0, 8 * M) == false && mtrr_range_uniform(4 * M, 4 * M));
    fresh(); bios_range(1, 0, 4 * M, 0);
    msrs[0x203] &= ~(1ull << 23);                    /* discontinuous mask: 0-4 and 8-12 MiB */
    CHECK(mtrr_range_uniform(4 * M, 4 * M) && mtrr_range_uniform(8 * M, 4 * M) && !mtrr_range_uniform(8 * M, 8 * M));
    msrs[0x203] |= 1ull << 21;                       /* now the low 2 MiB of 0-4 and 8-12 MiB */
    CHECK(!mtrr_range_uniform(8 * M, 4 * M) && mtrr_range_uniform(4 * M, 4 * M) && mtrr_range_uniform(16 * M, 4 * M));
    msrs[0x203] &= ~MTRR_VALID; CHECK(mtrr_range_uniform(4 * M, 4 * M));
    fresh(); bios_range(1, 33 * M, M, 0); msrs[MTRR_DEF] &= ~MTRR_ENABLE;   /* all UC: one type */
    CHECK(mtrr_range_uniform(32 * M, 4 * M) && mtrr_range_uniform(0, 4 * M));
    fresh(); bios_range(1, 33 * M, M, 0); leaf_features &= ~(1u << 12);      /* no MTRRs */
    CHECK(mtrr_range_uniform(32 * M, 4 * M));
    fresh(); bios_range(1, 33 * M, M, 0); leaf_features &= ~(1u << 5);       /* MTRRs without RDMSR */
    CHECK(!mtrr_range_uniform(32 * M, 4 * M));
    fresh(); leaf_max = 0; CHECK(mtrr_range_uniform(32 * M, 4 * M));
    fresh(); CHECK(mtrr_range_uniform(32 * M, 4 * M) && !msr_writes && !event_count);
}
/* fx-dosvesa (trial log duke3d-vesa-800: `mtrr wc base=e8000000
 * size=15532032 result=unsafe-range ranges=0`): the full-screen DOS window
 * maps the BIOS VRAM extent, 237 x 64 KiB, which no one or two power-of-two
 * pairs cover inside the aperture. The old planner left the guest's LFB UC. */
static void odd_aperture_tests(void)
{
    const uint32_t base = 0xE8000000u, vram = 15532032u; /* 0xED0000 */
    const uint64_t sizes[] = {8u << 20, 4u << 20, 2u << 20, 512u << 10, 256u << 10, 64u << 10};
    fresh();
    g_boot.e820[1] = (struct ciuki_e820){.base = 0xE0000000, .length = 512u << 20, .type = 2};
    struct mtrr_state s = snapshot(); struct wc_plan p;
    CHECK(!strcmp(plan_wc(&s, base, vram, vram, &p), "ok") && p.count == ARRAY_SIZE(sizes));
    uint64_t at = base;
    for (unsigned i = 0; i < p.count && i < ARRAY_SIZE(sizes); i++) {
        CHECK(p.range[i].base == at && p.range[i].size == sizes[i] && p.range[i].slot == i + 1);
        CHECK(!(p.range[i].base & (p.range[i].size - 1)));
        at += sizes[i];
    }
    CHECK(at == (uint64_t)base + vram && p.covered == vram);
    /* A larger aperture (the PCI BAR) lets the same window pad to 16 MiB. */
    CHECK(!strcmp(plan_wc(&s, base, vram, 16u << 20, &p), "ok") && p.count == 1 && p.range[0].size == (16u << 20));
    /* Only three free pairs: the 14 MiB prefix is WC when the default type is
     * UC and nothing cacheable covers the 1.3 MiB tail; otherwise refuse. */
    for (unsigned i = 4; i < 8; i++) bios_range(i, (uint64_t)(i + 8) << 30, 1u << 20, TYPE_WB);
    s = snapshot();
    CHECK(!strcmp(plan_wc(&s, base, vram, vram, &p), "no-free-range") && !p.count); /* default WB */
    msrs[MTRR_DEF] = MTRR_ENABLE | MTRR_FIXED; s = snapshot();                       /* default UC */
    CHECK(!strcmp(plan_wc(&s, base, vram, vram, &p), "partial") && p.count == 3);
    CHECK(p.range[0].size == (8u << 20) && p.range[1].size == (4u << 20) && p.range[2].size == (2u << 20));
    CHECK(p.covered == (14u << 20) && p.range[2].slot == 3);
    /* Any BIOS pair inside the frame still refuses the whole plan, WB or UC. */
    for (unsigned type = 0; type <= TYPE_WB; type += TYPE_WB) {
        bios_range(7, 0xE8E00000, 1u << 20, type); s = snapshot();
        CHECK(!strcmp(plan_wc(&s, base, vram, vram, &p), "unsafe-range") && !p.count);
    }
    /* The runtime path the DOS full screen uses (display.c fullscreen_map ->
     * vmm_replace_framebuffer): six pairs programmed, PAT index 0 PTEs, the
     * BIOS pair intact, and the next desktop remap returns the five slots. */
    fresh();
    g_boot.e820[1] = (struct ciuki_e820){.base = 0xE0000000, .length = 512u << 20, .type = 2};
    g_boot.version = 2; g_boot.display.tag = CBI_DISPLAY_TAG; g_boot.display.size = sizeof(g_boot.display);
    g_boot.display.vram_bytes = vram; g_boot.flags &= ~CBI_F_VBE_CTRL_VALID;
    for (unsigned i = 1; i < 8; i++) msrs[0x200 + 2 * i] = 0xD0000000u + i; /* stale invalid fields */
    void *window = vmm_reserve_mmio(16u << 20);
    CHECK(window && vmm_replace_framebuffer(window, 16u << 20, base, vram) == window);
    CHECK(enabled && owned.count == 6 && owned.covered == vram);
    CHECK(strstr(log_line, "result=ok slot=6") != 0);
    for (unsigned i = 0; i < 6; i++) {
        CHECK(msrs[0x202 + 2 * i] == (owned.range[i].base | TYPE_WC));
        CHECK(msrs[0x203 + 2 * i] == ((address_mask(36) & ~(owned.range[i].size - 1)) | MTRR_VALID));
    }
    CHECK(!(msrs[0x20F] & MTRR_VALID) && msrs[0x200] == TYPE_WB && (msrs[0x201] & MTRR_VALID));
    for (uint32_t i = 0; i < vram; i += 64u << 10)
        CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)window + i) == (base + i + PTE_P + PTE_W));
    CHECK(vmm_replace_framebuffer(window, 16u << 20, base, 3u << 20) == window && enabled && owned.count == 1);
    for (unsigned i = 2; i < 7; i++) CHECK(msrs[0x200 + 2 * i] == 0xD0000000u + i && !(msrs[0x201 + 2 * i] & MTRR_VALID));
    puts("MTRR odd VBE aperture: six aligned pairs, padded BAR, UC-default partial prefix, runtime replan PASS");
}
/* fx-animfluid round 4: the Savage desktop's off-screen rows. The boot frame
 * (1024x768x32, 3 MiB) is WC through one padded 4 MiB pair; the engine owner
 * grows the range to its leased rows (2048 lines: 8 MiB) with the console and
 * presenter aliases still mapped, then maps a kernel-only WC alias of rows
 * [768, 2048). Refused plans change nothing. */
static void offscreen_extend_tests(void)
{
    fresh();
    void *console = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
    void *presenter = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
    CHECK(console && presenter && enabled && owned.count == 1 && owned.covered == (3u << 20));
    CHECK(owned.range[0].size == (4u << 20));
    uint32_t pte = vmm_kernel_pte((uint32_t)(uintptr_t)presenter);
    CHECK(mtrr_framebuffer_covers(0xE0000000u, 3u << 20));
    CHECK(!mtrr_framebuffer_covers(0xE0000000u + (768u * 4096u), 1280u * 4096u));
    /* Not yet covered: the alias is refused and maps nothing. */
    void *window = vmm_reserve_mmio(1280u * 4096u);
    CHECK(window && !vmm_alias_write_combined(window, 1280u * 4096u, 0xE0000000u + 768u * 4096u, 1280u * 4096u));
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)window));
    /* Grow with the aliases live: one 8 MiB pair, same slot, BIOS pair kept. */
    uint64_t bios_base = msrs[0x200], bios_mask = msrs[0x201];
    unsigned writes = msr_writes;
    CHECK(mtrr_framebuffer_extend(0xE0000000u, 2048u * 4096u));
    CHECK(msr_writes > writes && enabled && owned.count == 1 && owned.covered == (8u << 20));
    CHECK(owned.range[0].base == 0xE0000000u && owned.range[0].size == (8u << 20) && owned.range[0].slot == 1);
    CHECK(msrs[0x202] == (0xE0000000u | TYPE_WC) && msrs[0x203] == ((address_mask(36) & ~((8ull << 20) - 1)) | MTRR_VALID));
    CHECK(msrs[0x200] == bios_base && msrs[0x201] == bios_mask);
    CHECK(host_flags == 0x202 && !(host_cr0 & (CR0_CD | CR0_NW)));
    CHECK(strstr(log_line, "result=ok slot=1"));
    CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)presenter) == pte);   /* the live alias is untouched */
    /* Already covered: true, no MSR access. */
    writes = msr_writes; unsigned reads = msr_reads;
    CHECK(mtrr_framebuffer_extend(0xE0000000u, 1536u * 4096u) && msr_writes == writes && msr_reads == reads);
    /* The boot decision for a later identical alias stays WC. */
    void *third = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
    CHECK(third && !(vmm_kernel_pte((uint32_t)(uintptr_t)third) & (PTE_PCD | PTE_PWT)));
    /* The alias: PAT index 0 pages (WC under the MTRR), from row 768. */
    uint8_t *alias = vmm_alias_write_combined(window, 1280u * 4096u, 0xE0000000u + 768u * 4096u, 1280u * 4096u);
    CHECK(alias == window);
    for (unsigned i = 0; i < 1280u * 4096u; i += PAGE_SIZE)
        CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)window + i) == (0xE0000000u + 768u * 4096u + i + PTE_P + PTE_W));
    vmm_revoke_mmio(window, 1280u * 4096u);
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)window));
    /* An unaligned first row (800x600x32: pitch 3200, row 600 at 1,920,000):
     * mapped from its page, the pointer addresses the row. */
    uint8_t *odd = vmm_alias_write_combined(window, 1280u * 4096u, 0xE0000000u + 1920000u, 1000u * 3200u);
    CHECK(odd == (uint8_t *)window + (1920000u & (PAGE_SIZE - 1)));
    CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)window) == (0xE0000000u + (1920000u & ~(PAGE_SIZE - 1)) + PTE_P + PTE_W));
    vmm_revoke_mmio(window, 1280u * 4096u);
    /* Past the WC range or the window: refused. */
    CHECK(!vmm_alias_write_combined(window, 1280u * 4096u, 0xE0000000u + (8u << 20) - PAGE_SIZE, 2u * PAGE_SIZE));
    CHECK(!vmm_alias_write_combined(window, PAGE_SIZE, 0xE0000000u + 768u * 4096u, 2u * PAGE_SIZE));

    /* A BIOS pair inside the extension refuses it: nothing written, the
     * 4 MiB range and its decision stay. */
    fresh();
    bios_range(3, 0xE0600000u, 1u << 20, 0);   /* UC 1 MiB at +6 MiB */
    presenter = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
    CHECK(presenter && enabled && owned.covered == (3u << 20));
    writes = msr_writes;
    CHECK(!mtrr_framebuffer_extend(0xE0000000u, 2048u * 4096u));
    CHECK(msr_writes == writes && enabled && owned.count == 1 && owned.covered == (3u << 20));
    CHECK(strstr(log_line, "extend") && strstr(log_line, "unsafe-range"));
    /* Another base, or no WC range at all: refused without MSR access. */
    writes = msr_writes; reads = msr_reads;
    CHECK(!mtrr_framebuffer_extend(0xE1000000u, 8u << 20) && msr_writes == writes && msr_reads == reads && enabled);
    fresh(); leaf_features &= ~(1u << 12);
    presenter = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
    CHECK(presenter && !enabled && !mtrr_framebuffer_extend(0xE0000000u, 8u << 20) && !msr_writes);
    /* Firmware changed the owned pair: refused, the pair left as found. */
    fresh();
    presenter = vmm_map_framebuffer(g_boot.fb_phys, 3u << 20);
    msrs[0x202] = 0xE0000000u;   /* WC -> UC behind the kernel's back */
    writes = msr_writes;
    CHECK(!mtrr_framebuffer_extend(0xE0000000u, 8u << 20) && msr_writes == writes && msrs[0x202] == 0xE0000000u);
    CHECK(strstr(log_line, "owned-range-changed"));
    puts("MTRR fx-animfluid off-screen rows: live superset extension, WC alias, refusals change nothing PASS");
}
/* fx-gpuplat round 4: PAT index 1 write-combining (Linux v6.1.100 pat_init's
 * errata-safe layout under prepare_set/post_set), once, with its refusals. */
static void sequence_of(char *out, size_t n)
{
    size_t k = 0;
    for (unsigned i = 0; i < event_count && k + 1 < n; i++) out[k++] = events[i].kind;
    out[k] = 0;
}
static void pat_tests(void)
{
    char seq[64];
    fresh(); pat_state = 0;
    msrs[PAT_MSR] = PAT_POWER_ON; msrs[MTRR_DEF] = MTRR_ENABLE | MTRR_FIXED | TYPE_WB;
    uint32_t cr0 = host_cr0, cr4 = host_cr4;
    CHECK(mtrr_pat_write_combining());
    sequence_of(seq, sizeof(seq));
    CHECK(!strcmp(seq, "I0B43MBM3M04i"));                 /* the SDM 12.11.8 order of Linux's prepare/post_set */
    CHECK(events[1].value == (cr0 | CR0_CD) && events[3].value == (cr4 & ~CR4_PGE));
    CHECK(events[5].reg == MTRR_DEF && events[5].value == ((MTRR_ENABLE | MTRR_FIXED | TYPE_WB) & ~0xCFFull));
    CHECK(events[7].reg == PAT_MSR && events[7].value == 0x0007010600070106ull);
    CHECK(msrs[PAT_MSR] == PAT_CIUKI && msrs[MTRR_DEF] == (MTRR_ENABLE | MTRR_FIXED | TYPE_WB));
    CHECK(host_cr0 == cr0 && host_cr4 == cr4 && (host_flags & 0x200) && strstr(log_line, "result=ok"));
    CHECK(vmm_cache_pte(VMM_CACHE_WC) == PTE_PWT);
    unsigned writes = msr_writes, reads = cpuid_reads;
    CHECK(mtrr_pat_write_combining() && msr_writes == writes && cpuid_reads == reads);   /* once */
    /* Already this layout (a resume restored it): accepted, nothing written. */
    fresh(); pat_state = 0; msrs[PAT_MSR] = PAT_CIUKI;
    CHECK(mtrr_pat_write_combining() && !msr_writes);
    /* Refusals, nothing written, and they stay. */
    fresh(); pat_state = 0; msrs[PAT_MSR] = PAT_POWER_ON; leaf_features &= ~(1u << 16);
    CHECK(!mtrr_pat_write_combining() && !msr_writes && strstr(log_line, "result=no-pat"));
    CHECK(!mtrr_pat_write_combining() && vmm_cache_pte(VMM_CACHE_WC) == PTE_PCD);
    fresh(); pat_state = 0; msrs[PAT_MSR] = PAT_POWER_ON ^ (5ull << 40);   /* another owner's layout */
    CHECK(!mtrr_pat_write_combining() && !msr_writes && strstr(log_line, "result=pat-layout"));
    fresh(); pat_state = 0; msrs[PAT_MSR] = PAT_POWER_ON; host_cr0 |= CR0_CD;
    CHECK(!mtrr_pat_write_combining() && !msr_writes && strstr(log_line, "result=caches-disabled"));
    fresh(); pat_state = 0; msrs[PAT_MSR] = PAT_POWER_ON; ignored_writes = true;
    CHECK(!mtrr_pat_write_combining() && strstr(log_line, "result=readback-failed") && host_cr0 == (CR0_PE | CR0_PG | CR0_WP));
    /* PAT without MTRRs: no MTRRdefType access; PGE off: a CR3 reload flushes. */
    fresh(); pat_state = 0; msrs[PAT_MSR] = PAT_POWER_ON; leaf_features &= ~(1u << 12); host_cr4 = CR4_PSE;
    CHECK(mtrr_pat_write_combining());
    sequence_of(seq, sizeof(seq));
    CHECK(!strcmp(seq, "I0B3BM30i"));
    pat_state = 0;
}

/* fx-voodoo12 round 3: Glide's pairs for a Voodoo add-in board on a CPU
 * without PAT WC (mtrr_device_write_combining). */
static void device_tests(void)
{
    const uint64_t board = 0xD8000000ull;
    /* Voodoo2, cvg sst1InitCaching: WC 8 MiB + UC 4 KiB, SDM 12.11.8 order */
    fresh(); leaf_features &= ~(1u << 16);
    uint32_t cr0 = host_cr0, cr4 = host_cr4, flags = host_flags;
    uint64_t def = msrs[MTRR_DEF], bios_base = msrs[0x200], bios_mask = msrs[0x201];
    CHECK(mtrr_device_write_combining((uint32_t)board, 8u << 20, 4096));
    unsigned at = 0;
    expect_event(&at, 'I', 0, flags);
    expect_event(&at, '0', 0, cr0 | CR0_CD);
    expect_event(&at, 'B', 0, 0);
    expect_event(&at, '4', 0, cr4 & ~CR4_PGE);
    expect_event(&at, 'M', MTRR_DEF, def & ~MTRR_ENABLE);
    expect_event(&at, 'M', 0x203, 0);
    expect_event(&at, 'M', 0x202, board | TYPE_WC);
    expect_event(&at, 'M', 0x203, 0xFFF800800ull);
    expect_event(&at, 'M', 0x205, 0);
    expect_event(&at, 'M', 0x204, board | TYPE_UC);
    expect_event(&at, 'M', 0x205, 0xFFFFFF800ull);
    expect_event(&at, 'M', MTRR_DEF, def);
    expect_event(&at, 'B', 0, 0);
    expect_event(&at, '3', 0, 0x1000);
    expect_event(&at, '0', 0, cr0);
    expect_event(&at, '4', 0, cr4);
    expect_event(&at, 'i', 0, flags); CHECK(at == event_count);
    CHECK(host_cr0 == cr0 && host_cr4 == cr4 && host_flags == flags);
    CHECK(msrs[0x200] == bios_base && msrs[0x201] == bios_mask && msrs[0x259] == 0 && msr_writes == 8);
    CHECK(strstr(log_line, "[mm] mtrr device wc base=d8000000 size=8388608 uc=4096 result=ok programmed=2 reused=0"));
    unsigned writes = msr_writes, reads = msr_reads;
    CHECK(mtrr_device_write_combining((uint32_t)board, 8u << 20, 4096) && msr_writes == writes && msr_reads == reads);
    /* fx-patwc: another device range has its own pair; an overlapping one is refused */
    CHECK(!mtrr_device_write_combining((uint32_t)board, 16u << 20, 0) && msr_writes == writes &&
          strstr(log_line, "result=range-in-use"));
    CHECK(mtrr_device_write_combining(0xD9000000u, 16u << 20, 0) && msrs[0x206] == (0xD9000000u | TYPE_WC) &&
          msrs[0x207] == (0xFFF000800ull));
    CHECK(msrs[0x202] == (board | TYPE_WC) && msrs[0x204] == (board | TYPE_UC));   /* the first's pairs kept */
    /* Voodoo Graphics, sst1InitCachingOn: one WC pair over 16 MiB */
    fresh(); leaf_features &= ~(1u << 16);
    CHECK(mtrr_device_write_combining((uint32_t)board, 16u << 20, 0) && msr_writes == 5);
    CHECK(msrs[0x202] == (board | TYPE_WC) && msrs[0x203] == 0xFFF000800ull && !(msrs[0x205] & MTRR_VALID));
    /* an exact pair already there is reused (pciFindMTRRMatch) */
    fresh(); bios_range(4, board, 16u << 20, TYPE_WC);
    CHECK(mtrr_device_write_combining((uint32_t)board, 16u << 20, 0) && !msr_writes && strstr(log_line, "programmed=0 reused=1"));
    fresh(); bios_range(4, board, 8u << 20, TYPE_WC);
    CHECK(mtrr_device_write_combining((uint32_t)board, 8u << 20, 4096) && strstr(log_line, "programmed=1 reused=1"));
    CHECK(msrs[0x202] == (board | TYPE_UC) && msrs[0x203] == 0xFFFFFF800ull && msrs[0x208] == (board | TYPE_WC));
    /* refusals, nothing written */
    for (unsigned n = 0; n < 8; n++) {
        fresh(); leaf_features &= ~(1u << 16);
        const char *reason;
        uint32_t base = (uint32_t)board, wc = 8u << 20, uc = 4096;
        switch (n) {
        case 0: bios_range(4, 0xC0000000, 1u << 30, TYPE_UC); reason = "range-in-use"; break;   /* BIOS UC over the hole */
        case 1: bios_range(4, board, 8u << 20, TYPE_WB); reason = "range-in-use"; break;
        case 2: g_boot.e820[0] = (struct ciuki_e820){.base = board + (1u << 20), .length = 1u << 20, .type = 1};
                reason = "unsafe-range"; break;
        case 3: for (unsigned i = 1; i < 7; i++) bios_range(i, (uint64_t)(i + 1) << 32, 1u << 20, TYPE_WB);
                reason = "no-free-range"; break;                       /* both or none, as Glide */
        case 4: leaf_features &= ~(1u << 12); reason = "no-mtrr"; break;
        case 5: msrs[MTRR_CAP] &= ~MTRR_CAP_WC; reason = "no-wc"; break;
        case 6: host_cr0 |= CR0_CD; reason = "caches-disabled"; break;
        default: base = 0xD8100000u; reason = "invalid-range"; break;
        }
        CHECK(!mtrr_device_write_combining(base, wc, uc) && !msr_writes && strstr(log_line, reason));
        CHECK(host_flags == 0x202);
        if (n == 7) CHECK(!devices[0].tried && !cpuid_reads);     /* a bad request takes no entry */
    }
    /* one free pair still serves a Voodoo Graphics */
    fresh(); leaf_features &= ~(1u << 16);
    for (unsigned i = 1; i < 7; i++) bios_range(i, (uint64_t)(i + 1) << 32, 1u << 20, TYPE_WB);
    CHECK(mtrr_device_write_combining((uint32_t)board, 16u << 20, 0) && msrs[0x20E] == (board | TYPE_WC));
    /* beside the framebuffer's pairs: other free slots, and the frame's
     * later extension leaves the device pairs alone */
    fresh(); leaf_features &= ~(1u << 16);
    CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && owned.range[0].slot == 1);
    CHECK(mtrr_device_write_combining((uint32_t)board, 8u << 20, 4096));
    CHECK(msrs[0x204] == (board | TYPE_WC) && msrs[0x206] == (board | TYPE_UC));
    uint64_t pairs[4] = {msrs[0x204], msrs[0x205], msrs[0x206], msrs[0x207]};
    CHECK(mtrr_framebuffer_extend(g_boot.fb_phys, 6u << 20));
    CHECK(msrs[0x204] == pairs[0] && msrs[0x205] == pairs[1] && msrs[0x206] == pairs[2] && msrs[0x207] == pairs[3]);
    CHECK(owned.count == 1 && owned.range[0].slot == 1 && owned.covered >= (6u << 20));
}

/* fx-xddxinteg round 4 (kernel-modules.md KM10.5): a loadable module gives
 * the windows of its load back (CIRRUS.CKM's exit); a reload reuses them, so
 * load/unload cycles do not grow the MMIO region. */
static void window_release_tests(void)
{
    fresh();
    void *a = vmm_reserve_mmio(4u << 20), *b = vmm_reserve_mmio(0x1000), *c = vmm_reserve_mmio(0x10000);
    uint32_t next = mmio_next;
    CHECK(a && b && c && next == MMIO_REGION + (4u << 20) + 0x1000 + 0x10000 + 3 * PAGE_SIZE);
    CHECK(vmm_replace_mmio(b, 0x1000, 0xE1000000, 0x1000) == b && vmm_kernel_pte((uint32_t)(uintptr_t)b));
    vmm_release_mmio(b, 0x1000);
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)b) && mmio_released_count == 1 && mmio_next == next);
    vmm_release_mmio(b, 0x1000);                                   /* twice: ignored */
    CHECK(mmio_released_count == 1);
    vmm_release_mmio(c, 0x10000);                                  /* the top window returns to the bump pointer */
    CHECK(mmio_next == (uint32_t)(uintptr_t)c && mmio_released_count == 1);
    CHECK(vmm_reserve_mmio(0x1000) == b && !mmio_released_count);   /* same span: reused */
    CHECK(vmm_reserve_mmio(0x10000) == c && mmio_next == next);
    vmm_release_mmio(0, 0x1000); vmm_release_mmio((char *)a + 1, 4u << 20);
    vmm_release_mmio((void *)(uintptr_t)(MMIO_REGION - PAGE_SIZE), PAGE_SIZE);
    vmm_release_mmio((void *)(uintptr_t)next, PAGE_SIZE);          /* never reserved */
    vmm_release_mmio(a, 0);
    CHECK(!mmio_released_count && mmio_next == next);
    /* Thirty-two unload/reload cycles of a three-window module: the region does not grow. */
    vmm_release_mmio(a, 4u << 20); vmm_release_mmio(b, 0x1000); vmm_release_mmio(c, 0x10000);
    uint32_t settled = mmio_next;
    for (unsigned i = 0; i < 32; i++) {
        void *x = vmm_reserve_mmio(4u << 20), *y = vmm_reserve_mmio(0x1000), *z = vmm_reserve_mmio(0x10000);
        CHECK(x && y && z && mmio_next <= next);
        vmm_release_mmio(x, 4u << 20); vmm_release_mmio(y, 0x1000); vmm_release_mmio(z, 0x10000);
    }
    CHECK(mmio_next == settled && mmio_next <= next);
}

/* fx-bciwc: the second, write-combining alias of the Savage BCI window
 * (vmm_alias_device_wc): PAT index 1 where the PAT gives WC, else a WC MTRR
 * over exactly the window with a UC- PTE, else nothing; the register
 * mapping keeps PCD|PWT (UC) in every case. */
static void device_alias_tests(void)
{
    const uint32_t bar = 0xC0100000u, bci = bar + 0x10000u, bytes = 0x10000u;
    int method = -1;
    /* PAT: PWT pages, no MTRR pair written */
    fresh(); pat_state = 0;
    void *regs = vmm_reserve_mmio(0x80000), *window = vmm_reserve_mmio(bytes);
    CHECK(regs && window && vmm_replace_mmio(regs, 0x80000, bar, 0x80000) == regs);
    unsigned pairs_before = 0, pairs_after = 0;
    for (unsigned i = 0; i < 8; i++) pairs_before += !!(msrs[0x201 + 2 * i] & MTRR_VALID);
    CHECK(vmm_alias_device_wc(window, bytes, bci, bytes, &method) == window && method == VMM_DEVICE_WC_PAT);
    for (unsigned i = 0; i < 8; i++) pairs_after += !!(msrs[0x201 + 2 * i] & MTRR_VALID);
    CHECK(pairs_after == pairs_before && msrs[PAT_MSR] == PAT_CIUKI);
    for (uint32_t i = 0; i < bytes; i += PAGE_SIZE) {
        CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)window + i) == (bci + i + PTE_P + PTE_W + PTE_PWT));
        CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)regs + 0x10000u + i) == (bci + i + PTE_P + PTE_W + PTE_PCD + PTE_PWT));
    }
    vmm_revoke_mmio(window, bytes);
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)window) && vmm_kernel_pte((uint32_t)(uintptr_t)regs + 0x10000u));
    /* no PAT: one WC pair over exactly the 64 KiB window, UC- pages */
    fresh(); pat_state = 0; leaf_features &= ~(1u << 16);
    regs = vmm_reserve_mmio(0x80000); window = vmm_reserve_mmio(bytes);
    CHECK(vmm_replace_mmio(regs, 0x80000, bar, 0x80000) == regs);
    CHECK(vmm_alias_device_wc(window, bytes, bci, bytes, &method) == window && method == VMM_DEVICE_WC_MTRR);
    CHECK(msrs[0x202] == (bci | TYPE_WC) && msrs[0x203] == ((address_mask(36) & ~(uint64_t)(bytes - 1)) | MTRR_VALID));
    CHECK(msrs[PAT_MSR] == PAT_POWER_ON);
    for (uint32_t i = 0; i < bytes; i += PAGE_SIZE) {
        CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)window + i) == (bci + i + PTE_P + PTE_W + PTE_PCD));
        CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)regs + 0x10000u + i) == (bci + i + PTE_P + PTE_W + PTE_PCD + PTE_PWT));
    }
    /* neither PAT nor MTRRs: nothing mapped */
    fresh(); pat_state = 0; leaf_features &= ~((1u << 16) | (1u << 12));
    window = vmm_reserve_mmio(bytes); method = -1;
    CHECK(!vmm_alias_device_wc(window, bytes, bci, bytes, &method) && method == VMM_DEVICE_WC_NONE);
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)window) && !msr_writes);
    /* fx-patwc: no PAT and a Voodoo board's pair held: the window has its own pair */
    fresh(); pat_state = 0; leaf_features &= ~(1u << 16);
    CHECK(mtrr_device_write_combining(0xD8000000u, 16u << 20, 0) && msrs[0x202] == (0xD8000000u | TYPE_WC));
    window = vmm_reserve_mmio(bytes);
    CHECK(vmm_alias_device_wc(window, bytes, bci, bytes, &method) == window && method == VMM_DEVICE_WC_MTRR);
    CHECK(msrs[0x204] == (bci | TYPE_WC) && msrs[0x202] == (0xD8000000u | TYPE_WC));
    /* no PAT and every free pair taken: nothing */
    fresh(); pat_state = 0; leaf_features &= ~(1u << 16);
    for (unsigned i = 1; i < 8; i++) bios_range(i, (uint64_t)(i + 1) << 32, 1u << 20, TYPE_WB);
    window = vmm_reserve_mmio(bytes);
    CHECK(!vmm_alias_device_wc(window, bytes, bci, bytes, &method) && method == VMM_DEVICE_WC_NONE);
    CHECK(strstr(log_line, "result=no-free-range") && !vmm_kernel_pte((uint32_t)(uintptr_t)window));
    /* refused shapes: not a power of two, unaligned, larger than the window, RAM */
    fresh(); pat_state = 0;
    window = vmm_reserve_mmio(bytes);
    CHECK(!vmm_alias_device_wc(window, bytes, bci, 0x3000, &method));
    CHECK(!vmm_alias_device_wc(window, bytes, bci + 0x1000, bytes, &method));
    CHECK(!vmm_alias_device_wc(window, 0x1000, bci, bytes, &method));
    CHECK(!vmm_alias_device_wc(0, bytes, bci, bytes, &method) && method == VMM_DEVICE_WC_NONE);
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)window));
    pat_state = 0;
}

/* fx-bciwc round 2 (review F2): no PAT write-combining for the device alias
 * on the CPUs Linux v6.1 turns PAT off for (intel.c 309-319: Intel family
 * 6, model < 15); review F6: the device pair given back. */
static void cpu(const char *vendor, uint32_t signature)
{
    memcpy(vendor_words, vendor, 12); leaf_signature = signature;
}
static void pat_erratum_tests(void)
{
    const uint32_t bar = 0xC0100000u, bci = bar + 0x10000u, bytes = 0x10000u;
    static const struct { const char *vendor; uint32_t signature; bool erratum; } cpus[] = {
        {"GenuineIntel", 0x00000611u, true},    /* Pentium Pro */
        {"GenuineIntel", 0x00000652u, true},    /* Pentium II */
        {"GenuineIntel", 0x000006B1u, true},    /* Pentium III-M (Tualatin), the trial machine */
        {"GenuineIntel", 0x000006D8u, true},    /* Pentium M (Dothan) */
        {"GenuineIntel", 0x000006E8u, true},    /* Core Duo (Yonah) */
        {"GenuineIntel", 0x000006F6u, false},   /* Core 2 (Merom): model 15 */
        {"GenuineIntel", 0x00010676u, false},   /* Core 2 (Penryn): model 0x17 */
        {"GenuineIntel", 0x00000F29u, false},   /* Pentium 4 (Northwood) */
        {"AuthenticAMD", 0x00000681u, false},   /* Athlon XP */
        {"CentaurHauls", 0x00000698u, false},   /* VIA C3: not Intel */
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cpus); i++) {
        fresh(); pat_state = 0; cpu(cpus[i].vendor, cpus[i].signature);
        CHECK(mtrr_pat_wc_erratum() == cpus[i].erratum);
        void *regs = vmm_reserve_mmio(0x80000), *window = vmm_reserve_mmio(bytes);
        CHECK(vmm_replace_mmio(regs, 0x80000, bar, 0x80000) == regs);
        int method = -1;
        CHECK(vmm_alias_device_wc(window, bytes, bci, bytes, &method) == window);
        if (cpus[i].erratum) {
            /* the WC MTRR over the window and UC- pages; the PAT is not touched */
            CHECK(method == VMM_DEVICE_WC_MTRR && msrs[PAT_MSR] == PAT_POWER_ON);
            CHECK(msrs[0x202] == (bci | TYPE_WC) && (msrs[0x203] & MTRR_VALID));
            CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)window) == (bci + PTE_P + PTE_W + PTE_PCD));
        } else {
            CHECK(method == VMM_DEVICE_WC_PAT && msrs[PAT_MSR] == PAT_CIUKI && !(msrs[0x203] & MTRR_VALID));
            CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)window) == (bci + PTE_P + PTE_W + PTE_PWT));
        }
        CHECK(vmm_kernel_pte((uint32_t)(uintptr_t)regs + 0x10000u) == (bci + PTE_P + PTE_W + PTE_PCD + PTE_PWT));
    }
    /* the erratum part whose BIOS covers the PCI hole with a UC pair: no WC at all (safe) */
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u);
    bios_range(1, 0xC0000000u, 0x40000000u, TYPE_UC);
    void *window = vmm_reserve_mmio(bytes); int method = -1;
    CHECK(!vmm_alias_device_wc(window, bytes, bci, bytes, &method) && method == VMM_DEVICE_WC_NONE);
    CHECK(!vmm_kernel_pte((uint32_t)(uintptr_t)window) && msrs[PAT_MSR] == PAT_POWER_ON);
    /* review F6: the holder gives the pair back; a Voodoo board can then have it */
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u);
    window = vmm_reserve_mmio(bytes);
    CHECK(vmm_alias_device_wc(window, bytes, bci, bytes, &method) == window && method == VMM_DEVICE_WC_MTRR);
    CHECK(mtrr_device_write_combining(0xD8000000u, 16u << 20, 0));         /* fx-patwc: a pair of its own */
    CHECK(msrs[0x204] == (0xD8000000u | TYPE_WC) && (msrs[0x205] & MTRR_VALID));
    CHECK(!mtrr_device_release(bci + 0x1000u, bytes) && !mtrr_device_release(bci, bytes * 2));   /* not the holder */
    CHECK(msrs[0x203] & MTRR_VALID);
    vmm_revoke_mmio(window, bytes);
    unsigned writes = msr_writes;
    CHECK(mtrr_device_release(bci, bytes));
    CHECK(!(msrs[0x203] & MTRR_VALID) && !msrs[0x202] && msr_writes > writes && msrs[MTRR_DEF] == (MTRR_ENABLE | MTRR_FIXED | TYPE_WB));
    CHECK(strstr(log_line, "release base=c0110000 size=65536 result=ok released=1"));
    CHECK(msrs[0x204] == (0xD8000000u | TYPE_WC) && (msrs[0x205] & MTRR_VALID));   /* the Voodoo's kept */
    CHECK(!mtrr_device_release(bci, bytes));                               /* once */
    CHECK(mtrr_device_write_combining(bci, bytes, 0) && msrs[0x202] == (bci | TYPE_WC));   /* decided afresh */
    /* a pair that was already there (the BIOS's, exact) is reused and left in place */
    fresh(); pat_state = 0; leaf_features &= ~(1u << 16);
    bios_range(1, bci, bytes, TYPE_WC);
    window = vmm_reserve_mmio(bytes);
    CHECK(vmm_alias_device_wc(window, bytes, bci, bytes, &method) == window && method == VMM_DEVICE_WC_MTRR);
    vmm_revoke_mmio(window, bytes);
    writes = msr_writes;
    CHECK(mtrr_device_release(bci, bytes) && msr_writes == writes && (msrs[0x203] & MTRR_VALID));
    CHECK(strstr(log_line, "result=ok released=0"));
    /* fx-patwc: a Glide-style holder gives both pairs back (sst1InitCaching FALSE) */
    fresh(); pat_state = 0; leaf_features &= ~(1u << 16);
    CHECK(mtrr_device_write_combining(0xD8000000u, 8u << 20, 4096));
    CHECK((msrs[0x203] & MTRR_VALID) && (msrs[0x205] & MTRR_VALID));
    CHECK(mtrr_device_release(0xD8000000u, 8u << 20) && !devices[0].tried);
    CHECK(!(msrs[0x203] & MTRR_VALID) && !(msrs[0x205] & MTRR_VALID) && strstr(log_line, "released=2"));
    /* a pair changed under the holder (another owner rewrote it) is left alone */
    fresh(); pat_state = 0; leaf_features &= ~(1u << 16);
    CHECK(mtrr_device_write_combining(0xD8000000u, 16u << 20, 0));
    msrs[0x202] = 0xD8000000u | TYPE_UC;
    CHECK(!mtrr_device_release(0xD8000000u, 16u << 20) && strstr(log_line, "result=changed released=0"));
    CHECK(msrs[0x202] == (0xD8000000u | TYPE_UC) && (msrs[0x203] & MTRR_VALID) && !devices[0].tried);
    pat_state = 0;
}

/* fx-patwc: the class audit of the PAT write-combining users. On the CPUs
 * Linux v6.1 turns PAT off for (intel.c 309-319: Intel family 6, model <
 * 15) mtrr_pat_write_combining refuses, nothing written, so every user
 * takes its no-PAT path: vmm_cache_pte gives UC- (PCD), vmm_ioremap
 * reports WC only under a WC MTRR this kernel holds, arch_phys_wc_add
 * (mtrr_phys_wc_add) takes a device pair; on the others PAT WC as before. */
static const struct { const char *vendor; uint32_t signature; bool erratum; } patwc_cpus[] = {
    {"GenuineIntel", 0x00000611u, true},    /* Pentium Pro */
    {"GenuineIntel", 0x00000652u, true},    /* Pentium II */
    {"GenuineIntel", 0x00000683u, true},    /* Pentium III (Katmai/Coppermine) */
    {"GenuineIntel", 0x000006B1u, true},    /* Pentium III-M (Tualatin), the trial machine */
    {"GenuineIntel", 0x000006D8u, true},    /* Pentium M (Dothan) */
    {"GenuineIntel", 0x000006E8u, true},    /* Core Duo (Yonah) */
    {"GenuineIntel", 0x000006F6u, false},   /* Core 2 (Merom): model 15 */
    {"GenuineIntel", 0x00010676u, false},   /* Core 2 (Penryn): model 0x17 */
    {"GenuineIntel", 0x00000F29u, false},   /* Pentium 4 (Northwood) */
    {"AuthenticAMD", 0x00000681u, false},   /* Athlon XP */
    {"CentaurHauls", 0x00000698u, false},   /* VIA C3 */
};
static void patwc_pat_tests(void)
{
    for (unsigned i = 0; i < ARRAY_SIZE(patwc_cpus); i++) {
        fresh(); pat_state = 0; cpu(patwc_cpus[i].vendor, patwc_cpus[i].signature);
        char want[32];
        snprintf(want, sizeof(want), "cpu=%08x", patwc_cpus[i].signature);
        const bool wc = mtrr_pat_write_combining();
        CHECK(strstr(log_line, want) != NULL);
        if (patwc_cpus[i].erratum) {
            CHECK(!wc && !msr_writes && msrs[PAT_MSR] == PAT_POWER_ON && strstr(log_line, "result=pat-erratum"));
            event_count = 0; CHECK(vmm_cache_pte(VMM_CACHE_WC) == PTE_PCD && mtrr_pat_wc_erratum());
        } else {
            CHECK(wc && msrs[PAT_MSR] == PAT_CIUKI && strstr(log_line, "result=ok"));
            event_count = 0; CHECK(vmm_cache_pte(VMM_CACHE_WC) == PTE_PWT && !mtrr_pat_wc_erratum());
        }
    }
    /* an erratum part whose PAT already holds the CiukiOS layout (a resume,
     * another loader): still refused, nothing written */
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u); msrs[PAT_MSR] = PAT_CIUKI;
    event_count = 0; CHECK(!mtrr_pat_write_combining() && !msr_writes && strstr(log_line, "result=pat-erratum"));
    /* the answer is read once: CPUID is not asked again */
    unsigned reads = cpuid_reads;
    event_count = 0; CHECK(mtrr_pat_wc_erratum() && cpuid_reads == reads);
    pat_state = 0;
}
/* vmm_ioremap (Linux ioremap_wc) on an erratum part and on a modern one:
 * outside every WC MTRR, under the framebuffer's pairs, under a device
 * pair taken by mtrr_phys_wc_add (Linux arch_phys_wc_add). */
static void patwc_ioremap_tests(void)
{
    const uint32_t vram = 0xD0000000u;
    for (unsigned modern = 0; modern < 2; modern++) {
        fresh(); pat_state = 0; cpu("GenuineIntel", modern ? 0x6F6u : 0x6B1u);
        (void)mtrr_pat_write_combining();
        event_count = 0; CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20));
        int applied = -1;
        event_count = 0; char *outside = vmm_ioremap(vram + 0x123, 8192, VMM_CACHE_WC, &applied);
        uint32_t va = (uint32_t)(uintptr_t)outside & ~0xFFFu;
        CHECK(outside && ((uintptr_t)outside & 0xFFFu) == 0x123);
        if (modern) CHECK(applied == VMM_CACHE_WC && (vmm_kernel_pte(va) & (PTE_PCD | PTE_PWT)) == PTE_PWT);
        else CHECK(applied == VMM_CACHE_UC && (vmm_kernel_pte(va) & (PTE_PCD | PTE_PWT)) == PTE_PCD);
        event_count = 0; char *frame = vmm_ioremap(g_boot.fb_phys + (1u << 20), 4096, VMM_CACHE_WC, &applied);
        CHECK(frame && applied == VMM_CACHE_WC && !(vmm_kernel_pte((uint32_t)(uintptr_t)frame) & (PTE_PCD | PTE_PWT)));
        unsigned writes = msr_writes;
        event_count = 0; const int handle = mtrr_phys_wc_add(vram, 16u << 20);
        if (modern) {
            CHECK(handle == 0 && msr_writes == writes);                    /* pat_enabled(): nothing to do */
        } else {
            CHECK(handle == MTRR_PHYS_WC_OFFSET && msr_writes > writes);
            CHECK(msrs[0x204] == (vram | TYPE_WC) && msrs[0x205] == (0xFFF000800ull));
            event_count = 0; CHECK(mtrr_phys_wc_add(vram, 16u << 20) == handle);            /* the same range: the same entry */
        }
        /* a new mapping under the pair: UC- (PCD), reported WC on the erratum part */
        event_count = 0; char *under = vmm_ioremap(vram + (1u << 20), 4096, VMM_CACHE_WC, &applied);
        CHECK(under && applied == VMM_CACHE_WC);
        CHECK((vmm_kernel_pte((uint32_t)(uintptr_t)under) & (PTE_PCD | PTE_PWT)) == (modern ? PTE_PWT : PTE_PCD));
        vmm_iounmap(outside, 8192); vmm_iounmap(frame, 4096); vmm_iounmap(under, 4096);
        writes = msr_writes;
        /* round 2 (F5): two adds, two uses; the first del keeps the pair */
        if (!modern) {
            event_count = 0; CHECK(mtrr_phys_wc_del(handle) && (msrs[0x205] & MTRR_VALID) && msr_writes == writes);
        }
        event_count = 0; mtrr_phys_wc_del(handle);
        if (!modern) {
            CHECK(!(msrs[0x205] & MTRR_VALID) && !msrs[0x204] && msr_writes > writes);
            event_count = 0; CHECK(!mtrr_wc_covers(vram, 4096));
            event_count = 0; char *after = vmm_ioremap(vram, 4096, VMM_CACHE_WC, &applied);
            CHECK(after && applied == VMM_CACHE_UC);                       /* UC- outside any WC MTRR: UC */
            vmm_iounmap(after, 4096);
        }
        writes = msr_writes;
        mtrr_phys_wc_del(0); mtrr_phys_wc_del(-ENOSPC); mtrr_phys_wc_del(MTRR_PHYS_WC_OFFSET + 99);
        CHECK(msr_writes == writes);
    }
    pat_state = 0;
}
/* mtrr_phys_wc_add's rules on an erratum part: the framebuffer's base
 * grows its own pairs, a covered range needs nothing, a range holding the
 * frame elsewhere is refused, a BIOS pair or full pairs refuse, a bad
 * shape refuses; the entries are a budget of their own. */
static void patwc_budget_tests(void)
{
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u);
    event_count = 0; CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20) && owned.count == 1 && owned.range[0].slot == 1);
    /* the framebuffer's own pair, even an exact copy of the request, is never reused */
    CHECK(owned.range[0].base == g_boot.fb_phys && owned.range[0].size == (4u << 20));
    event_count = 0; CHECK(!mtrr_device_write_combining(g_boot.fb_phys, 4u << 20, 0) && strstr(log_line, "result=range-in-use"));
    unsigned writes = msr_writes;
    event_count = 0; CHECK(mtrr_phys_wc_add(g_boot.fb_phys + (1u << 20), 4096) == 0 && msr_writes == writes);   /* covered */
    event_count = 0; CHECK(mtrr_phys_wc_add(g_boot.fb_phys, 8u << 20) == 0 && owned.covered >= (8u << 20));     /* extended */
    event_count = 0; CHECK(mtrr_wc_covers(g_boot.fb_phys + (7u << 20), 4096));
    event_count = 0; CHECK(mtrr_phys_wc_add(0xC0000000u, 1u << 30) == -ENOSPC && strstr(log_line, "result=framebuffer-range"));
    event_count = 0; CHECK(mtrr_phys_wc_add(0xD0000000u, 0) == -EINVAL && mtrr_phys_wc_add(0xFFFFF000u, 8192) == -EINVAL);
    event_count = 0; CHECK(mtrr_phys_wc_add(0xD0100000u, 16u << 20) == -ENOSPC && strstr(log_line, "result=invalid-range"));
    /* a BIOS UC pair over the range: refused, nothing written */
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u);
    bios_range(1, 0xC0000000u, 0x20000000u, TYPE_UC);
    event_count = 0; CHECK(mtrr_phys_wc_add(0xD0000000u, 16u << 20) == -ENOSPC && !msr_writes && strstr(log_line, "result=range-in-use"));
    /* MTRR exhaustion: every pair valid */
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u);
    for (unsigned i = 1; i < 8; i++) bios_range(i, (uint64_t)(i + 1) << 32, 1u << 20, TYPE_WB);
    event_count = 0; CHECK(mtrr_phys_wc_add(0xD0000000u, 16u << 20) == -ENOSPC && !msr_writes && strstr(log_line, "result=no-free-range"));
    /* the pairs shared out: Savage BCI window, Voodoo2 (WC + UC), an AGP
     * aperture, until none is free; releases give them back */
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u);
    event_count = 0; CHECK(mtrr_framebuffer_enable(g_boot.fb_phys, 3u << 20));                     /* slot 1 */
    event_count = 0; CHECK(mtrr_device_write_combining(0xC0110000u, 0x10000u, 0));                 /* slot 2 */
    event_count = 0; CHECK(mtrr_device_write_combining(0xD8000000u, 8u << 20, 4096));              /* slots 3, 4 */
    event_count = 0; const int agp = mtrr_phys_wc_add(0xA0000000u, 64u << 20);                     /* slot 5 */
    CHECK(agp >= MTRR_PHYS_WC_OFFSET && msrs[0x20A] == (0xA0000000u | TYPE_WC));
    event_count = 0; CHECK(mtrr_device_write_combining(0xD9000000u, 16u << 20, 0));                /* slot 6 */
    event_count = 0; CHECK(mtrr_device_write_combining(0xDA000000u, 16u << 20, 0));                /* slot 7 */
    event_count = 0; CHECK(!mtrr_device_write_combining(0xDB000000u, 16u << 20, 0) && strstr(log_line, "no-free-range"));
    event_count = 0; CHECK(mtrr_wc_covers(0xD8001000u, 4096) && !mtrr_wc_covers(0xD8000000u, 4096));   /* the UC part wins */
    event_count = 0; CHECK(!mtrr_wc_covers(0xD8000000u + (8u << 20) - 4096u, 8192));
    event_count = 0; CHECK(mtrr_device_release(0xD8000000u, 8u << 20) && strstr(log_line, "released=2"));
    CHECK(!(msrs[0x207] & MTRR_VALID) && !(msrs[0x209] & MTRR_VALID));
    event_count = 0; CHECK(mtrr_device_write_combining(0xDC000000u, 16u << 20, 0) && msrs[0x206] == (0xDC000000u | TYPE_WC));
    /* the framebuffer's replan keeps every device pair */
    uint64_t kept[14];
    for (unsigned i = 0; i < 14; i++) kept[i] = msrs[0x204 + i];
    event_count = 0; CHECK(mtrr_framebuffer_extend(g_boot.fb_phys, 6u << 20));
    for (unsigned i = 0; i < 14; i++) CHECK(msrs[0x204 + i] == kept[i]);
    event_count = 0; mtrr_phys_wc_del(agp);
    CHECK(!(msrs[0x20B] & MTRR_VALID));
    /* the entry budget: round 2 (review F4), a range-in-use refusal is not
     * kept (the pair over it may go), so a repeated request is decided
     * again and the refusals hold no entry: a ninth range is still decided
     * (patwc_round2_tests covers kept refusals and a full table) */
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u);
    bios_range(1, 0xC0000000u, 0x20000000u, TYPE_UC);
    for (unsigned i = 0; i < 8; i++) {
        event_count = 0; CHECK(!mtrr_device_write_combining(0xC0000000u + i * (16u << 20), 16u << 20, 0) && strstr(log_line, "range-in-use"));
    }
    unsigned reads = msr_reads, logged = logs;
    event_count = 0; CHECK(!mtrr_device_write_combining(0xC0000000u, 16u << 20, 0) && msr_reads > reads && logs == logged + 1);
    for (unsigned i = 0; i < DEVICE_RANGES; i++) CHECK(!devices[i].tried);
    event_count = 0; CHECK(mtrr_device_write_combining(0x80000000u, 16u << 20, 0) && strstr(log_line, "result=ok"));
    pat_state = 0;
}

/* fx-patwc round 2 (review of 071f2737e): F2 enclosure and partial growth
 * of the framebuffer's pairs, F3 no device pair over a display BAR, F4
 * transient refusals retried and kept refusals never filling the table,
 * F5 Linux's use counts. Every case on the trial machine's Pentium III-M. */
static uint64_t pair_mask(uint64_t size) { return (address_mask(physical_bits) & ~(size - 1)) | MTRR_VALID; }
static void erratum_cpu(void) { fresh(); pat_state = 0; cpu("GenuineIntel", 0x6B1u); }
static void patwc_round2_tests(void)
{
    const uint32_t fb = 0xE0000000u;
    /* F2: a 128 MiB VRAM BAR, the VBE extent 8 MiB, a 3 MiB frame on one
     * 4 MiB pair (slot 1): radeon_bo_init's arch_phys_wc_add(BAR) replaces
     * it by one 128 MiB pair in the same 12.11.8 sequence. */
    erratum_cpu();
    fake_bar(0, 0x03, 0, fb, 128u << 20);
    event_count = 0; CHECK(mtrr_framebuffer_enable(fb, 3u << 20) && owned.count == 1 && owned.range[0].size == (4u << 20));
    unsigned writes = msr_writes;
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 128u << 20) == 0 && msr_writes > writes);
    CHECK(strstr(log_line, "[mm] mtrr phys wc base=e0000000 size=134217728 result=enclosed covered=134217728"));
    CHECK(owned.count == 1 && owned.range[0].slot == 1 && owned.covered == (128u << 20));
    CHECK(msrs[0x202] == (fb | TYPE_WC) && msrs[0x203] == pair_mask(128u << 20));
    for (unsigned i = 2; i < 8; i++) CHECK(!(msrs[0x201 + 2 * i] & MTRR_VALID));
    CHECK(msrs[MTRR_DEF] == (MTRR_ENABLE | MTRR_FIXED | TYPE_WB) && host_cr0 == (CR0_PE | CR0_PG | CR0_WP));
    /* one sequence: the old pair retired and the new one written while
     * caches are off (host_wrmsr checks CD), MTRRs re-enabled once */
    unsigned def_enables = 0;
    for (unsigned i = 0; i < event_count; i++)
        if (events[i].kind == 'M' && events[i].reg == MTRR_DEF && (events[i].value & MTRR_ENABLE)) def_enables++;
    CHECK(def_enables == 1);
    event_count = 0; CHECK(mtrr_framebuffer_covers(fb + (100u << 20), 4096) && mtrr_wc_covers(fb + (127u << 20), 4096));
    int applied = -1;
    event_count = 0; char *vram = vmm_ioremap(fb + (64u << 20), 8192, VMM_CACHE_WC, &applied);
    CHECK(vram && applied == VMM_CACHE_WC && !(vmm_kernel_pte((uint32_t)(uintptr_t)vram) & (PTE_PCD | PTE_PWT)));
    vmm_iounmap(vram, 8192);
    event_count = 0; CHECK(mtrr_phys_wc_add(fb + (16u << 20), 1u << 20) == 0 && strstr(log_line, "result=framebuffer covered=1048576"));
    /* the boot frame's later checks still see it write-combined */
    event_count = 0; CHECK(mtrr_framebuffer_enable(fb, 3u << 20));
    /* modern CPU: PAT WC, nothing written, nothing recorded as a pair */
    fresh(); pat_state = 0; cpu("GenuineIntel", 0x6F6u); fake_bar(0, 0x03, 0, fb, 128u << 20);
    event_count = 0; CHECK(mtrr_pat_write_combining() && mtrr_framebuffer_enable(fb, 3u << 20));
    writes = msr_writes;
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 128u << 20) == 0 && msr_writes == writes && owned.range[0].size == (4u << 20));
    /* the frame inside the BAR, above its base: the enclosing pair starts
     * below the frame and still holds it (i915 GMADR with the frame after
     * other memory) */
    erratum_cpu(); g_boot.fb_phys = fb + (16u << 20);
    fake_bar(0, 0x03, 0, fb, 64u << 20);
    event_count = 0; CHECK(mtrr_framebuffer_enable(fb + (16u << 20), 3u << 20));
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 64u << 20) == 0 && strstr(log_line, "result=enclosed covered=67108864"));
    CHECK(msrs[0x202] == (fb | TYPE_WC) && msrs[0x203] == pair_mask(64u << 20) && owned.covered == (48u << 20));
    event_count = 0; CHECK(mtrr_wc_covers(fb, 4096) && !mtrr_framebuffer_covers(fb, 4096) &&
                           mtrr_framebuffer_covers(fb + (16u << 20), 48u << 20));
    /* outside every PCI memory BAR (no inventory): no enclosure, the pairs
     * grow to the VBE extent instead (partial), the rest stays UC */
    erratum_cpu();
    event_count = 0; CHECK(mtrr_framebuffer_enable(fb, 3u << 20));
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 128u << 20) == 0 && strstr(log_line, "result=partial covered=8388608"));
    CHECK(owned.covered == (8u << 20) && msrs[0x203] == pair_mask(8u << 20));
    event_count = 0; CHECK(mtrr_wc_covers(fb + (7u << 20), 4096) && !mtrr_wc_covers(fb + (9u << 20), 4096));
    event_count = 0; char *tail = vmm_ioremap(fb + (9u << 20), 4096, VMM_CACHE_WC, &applied);
    CHECK(tail && applied == VMM_CACHE_UC);   /* UC- under the default type: UC, and said so */
    vmm_iounmap(tail, 4096);
    /* enclosure refused (a BIOS UC pair inside the BAR past the VRAM):
     * partial growth to the real memory, never less than the frame */
    erratum_cpu(); fake_bar(0, 0x03, 0, fb, 128u << 20);
    bios_range(7, fb + (64u << 20), 64u << 20, TYPE_UC);
    event_count = 0; CHECK(mtrr_framebuffer_enable(fb, 3u << 20));
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 128u << 20) == 0 && strstr(log_line, "result=partial covered=8388608"));
    CHECK(msrs[0x202] == (fb | TYPE_WC) && msrs[0x203] == pair_mask(8u << 20) && msrs[0x20E] == ((fb + (64u << 20)) | TYPE_UC));
    /* a BAR request that is not a power of two: no enclosure, partial */
    erratum_cpu(); fake_bar(0, 0x03, 0, fb, 128u << 20);
    event_count = 0; CHECK(mtrr_framebuffer_enable(fb, 3u << 20));
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 96u << 20) == 0 && strstr(log_line, "result=partial covered=8388608"));
    /* the real memory already covered: nothing added, the frame keeps its
     * pairs, the call refuses (kept) */
    erratum_cpu(); g_boot.vbe_ctrl[18] = 64;   /* 4 MiB */
    event_count = 0; CHECK(mtrr_framebuffer_enable(fb, 3u << 20) && owned.covered == (3u << 20));
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 128u << 20) == 0 && strstr(log_line, "result=partial covered=4194304"));
    writes = msr_writes;
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 128u << 20) == -ENOSPC && strstr(log_line, "result=kept covered=4194304") &&
                           msr_writes == writes);
    CHECK(mtrr_framebuffer_covers(fb, 4u << 20));
    /* a range over the frame that neither starts at its base nor encloses
     * it: refused, the frame's pairs untouched */
    erratum_cpu(); fake_bar(0, 0x03, 0, fb, 128u << 20);
    event_count = 0; CHECK(mtrr_framebuffer_enable(fb, 3u << 20));
    writes = msr_writes;
    event_count = 0; CHECK(mtrr_phys_wc_add(fb + (2u << 20), 4u << 20) == -ENOSPC && msr_writes == writes &&
                           strstr(log_line, "result=framebuffer-range"));
    event_count = 0; CHECK(mtrr_phys_wc_add(fb + (2u << 20), 2u << 20) == 0 && msr_writes == writes &&
                           strstr(log_line, "result=framebuffer covered=2097152"));   /* inside its pair */

    /* F3: a text-mode boot. A device pair over the VRAM BAR would block the
     * framebuffer's first mode set; arch_phys_wc_add is refused there
     * (display-bar), so the mode set still gets its WC pairs. A BAR of
     * another class (the AGP aperture of the host bridge) still gets one. */
    erratum_cpu(); g_boot.flags |= CBI_F_TEXT_MODE;
    fake_bar(0, 0x03, 0, fb, 128u << 20);
    fake_bar(1, 0x06, 0, 0xA0000000u, 64u << 20);
    writes = msr_writes;
    event_count = 0; CHECK(mtrr_phys_wc_add(fb, 128u << 20) == -ENOSPC && msr_writes == writes &&
                           strstr(log_line, "result=display-bar"));
    event_count = 0; CHECK(mtrr_phys_wc_add(fb + (64u << 20), 4096) == -ENOSPC && strstr(log_line, "result=display-bar"));
    event_count = 0; const int agp = mtrr_phys_wc_add(0xA0000000u, 64u << 20);
    CHECK(agp >= MTRR_PHYS_WC_OFFSET);
    event_count = 0; CHECK(mtrr_framebuffer_reconfigure(fb, 3u << 20) && strstr(log_line, "result=ok"));
    /* what the refusal prevents: with a device pair there, the mode set's
     * plan is refused and the scanout would stay UC */
    erratum_cpu(); g_boot.flags |= CBI_F_TEXT_MODE;
    event_count = 0; CHECK(mtrr_device_write_combining(fb, 128u << 20, 0));
    event_count = 0; CHECK(!mtrr_framebuffer_reconfigure(fb, 3u << 20) && strstr(log_line, "result=unsafe-range"));

    /* F4: no-free-range is not kept: a pair freed later is used by the
     * next request for the same range */
    erratum_cpu();
    for (unsigned i = 1; i < 8; i++) bios_range(i, (uint64_t)(i + 1) << 32, 1u << 20, TYPE_WB);
    event_count = 0; CHECK(!mtrr_device_write_combining(0xD0000000u, 16u << 20, 0) && strstr(log_line, "result=no-free-range"));
    CHECK(!devices[0].tried && strstr(log_line, "programmed=0"));
    msrs[0x20F] = 0;                                  /* a firmware pair goes away */
    event_count = 0; CHECK(mtrr_device_write_combining(0xD0000000u, 16u << 20, 0) && msrs[0x20E] == (0xD0000000u | TYPE_WC));
    /* range-in-use behind another holder: retried after its release */
    erratum_cpu();
    event_count = 0; CHECK(mtrr_device_write_combining(0xD0000000u, 16u << 20, 0));
    event_count = 0; CHECK(!mtrr_device_write_combining(0xD0000000u, 32u << 20, 0) && strstr(log_line, "result=range-in-use"));
    event_count = 0; CHECK(mtrr_device_release(0xD0000000u, 16u << 20));
    event_count = 0; CHECK(mtrr_device_write_combining(0xD0000000u, 32u << 20, 0) && strstr(log_line, "result=ok programmed=1"));
    /* kept refusals (E820 RAM) answer from the table without MSR reads,
     * and give their entries to new ranges: never no-entry because of them */
    erratum_cpu(); msrs[0x201] = 0;                   /* no BIOS pair: the E820 rule decides */
    for (unsigned i = 0; i < 8; i++) {
        event_count = 0; CHECK(!mtrr_device_write_combining(0x01000000u + i * (1u << 20), 1u << 20, 0) && strstr(log_line, "unsafe-range"));
    }
    unsigned reads = msr_reads, logged = logs;
    event_count = 0; CHECK(!mtrr_device_write_combining(0x01000000u, 1u << 20, 0) && msr_reads == reads && logs == logged);
    event_count = 0; CHECK(mtrr_device_write_combining(0xD0000000u, 16u << 20, 0) && strstr(log_line, "result=ok"));
    /* eight held ranges fill the table (seven exact firmware WC pairs
     * reused, one programmed): the ninth has no entry, nothing written */
    erratum_cpu(); msrs[0x201] = 0;
    for (unsigned i = 1; i < 8; i++) bios_range(i, 0xD0000000u + i * (16u << 20), 16u << 20, TYPE_WC);
    for (unsigned i = 0; i < 8; i++) {
        event_count = 0; CHECK(mtrr_device_write_combining(0xD0000000u + i * (16u << 20), 16u << 20, 0));
    }
    writes = msr_writes;
    event_count = 0; CHECK(!mtrr_device_write_combining(0xC0000000u, 16u << 20, 0) && strstr(log_line, "result=no-entry") &&
                           msr_writes == writes);

    /* F5: Linux's use counts for arch_phys_wc_add. Two adds of one range:
     * one pair, two uses; the first del keeps it, the second clears it, a
     * third del is ignored. */
    erratum_cpu();
    event_count = 0; const int h = mtrr_phys_wc_add(0xA0000000u, 64u << 20);
    CHECK(h == MTRR_PHYS_WC_OFFSET && msrs[0x202] == (0xA0000000u | TYPE_WC));
    writes = msr_writes;
    event_count = 0; CHECK(mtrr_phys_wc_add(0xA0000000u, 64u << 20) == h && msr_writes == writes && devices[0].phys_uses == 2);
    /* a range inside the pair counts a use of it (mtrr_add_page "New region
     * is enclosed by an existing region") */
    event_count = 0; CHECK(mtrr_phys_wc_add(0xA0100000u, 1u << 20) == h && devices[0].phys_uses == 3 &&
                           strstr(log_line, "result=device-range pair=a0000000/67108864 users=3"));
    event_count = 0; CHECK(mtrr_phys_wc_del(h) && (msrs[0x203] & MTRR_VALID) && strstr(log_line, "result=shared released=0 users=2"));
    event_count = 0; CHECK(mtrr_phys_wc_del(h) && (msrs[0x203] & MTRR_VALID));
    event_count = 0; CHECK(mtrr_phys_wc_del(h) && !(msrs[0x203] & MTRR_VALID) && strstr(log_line, "result=ok released=1 users=0"));
    writes = msr_writes;
    event_count = 0; CHECK(!mtrr_phys_wc_del(h) && msr_writes == writes);   /* a stale handle: nothing */
    /* a direct holder and an arch_phys_wc_add use of the same range: the
     * pair goes with the last of them, in either order */
    erratum_cpu();
    event_count = 0; CHECK(mtrr_device_write_combining(0xA0000000u, 64u << 20, 0));
    event_count = 0; CHECK(mtrr_device_write_combining(0xA0000000u, 64u << 20, 0));   /* a remap: still one holder */
    event_count = 0; const int h2 = mtrr_phys_wc_add(0xA0000000u, 64u << 20);
    CHECK(h2 == MTRR_PHYS_WC_OFFSET && devices[0].phys_uses == 1 && devices[0].direct);
    event_count = 0; CHECK(mtrr_device_release(0xA0000000u, 64u << 20) && strstr(log_line, "result=shared released=0 users=1") &&
                           (msrs[0x203] & MTRR_VALID));
    event_count = 0; CHECK(mtrr_wc_covers(0xA0000000u, 4096));
    event_count = 0; CHECK(mtrr_phys_wc_del(h2) && !(msrs[0x203] & MTRR_VALID) && !devices[0].tried);
    erratum_cpu();
    event_count = 0; const int h3 = mtrr_phys_wc_add(0xA0000000u, 64u << 20);
    event_count = 0; CHECK(mtrr_device_write_combining(0xA0000000u, 64u << 20, 0) && devices[0].direct);
    event_count = 0; CHECK(mtrr_phys_wc_del(h3) && (msrs[0x203] & MTRR_VALID) && strstr(log_line, "users=1"));
    event_count = 0; CHECK(mtrr_device_release(0xA0000000u, 64u << 20) && !(msrs[0x203] & MTRR_VALID));
    /* a Voodoo2-style holder (WC + UC) never counts arch_phys_wc_add uses */
    erratum_cpu();
    event_count = 0; CHECK(mtrr_device_write_combining(0xD8000000u, 8u << 20, 4096));
    event_count = 0; CHECK(mtrr_phys_wc_add(0xD8100000u, 4096) == -ENOSPC && strstr(log_line, "result=range-in-use"));
    pat_state = 0;
}

int main(void)
{
    window_release_tests();
    device_alias_tests();
    pat_erratum_tests();
    pat_tests();
    patwc_pat_tests();
    patwc_ioremap_tests();
    patwc_budget_tests();
    patwc_round2_tests();
    printf("MTRR fx-patwc: no PAT WC on the PAT-erratum CPUs (nothing written, record), ioremap type under "
           "framebuffer and device pairs, arch_phys_wc_add/del, pair and entry budget, overlap, release\n");
    arithmetic_tests();
    for (unsigned g = 0; g < 2; g++) for (unsigned i = 0; i < 2; i++) for (unsigned s = 0; s < 2; s++)
        sequence_tests(g, i, s);
    gating_tests(); mapping_tests(); runtime_mapping_tests(); firmware_mapping_tests(); uniform_tests();
    odd_aperture_tests();
    offscreen_extend_tests();
    device_tests();
    printf("MTRR host tests: %s (%u checks, %u failures)\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
