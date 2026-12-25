/* f6-21b: kernel PDEs 768-1022 stay identical in every address space.
 * Production vmm_init()/as_create() on synthetic RAM. The CPU's page walk
 * is modelled per Intel SDM Vol. 3A 4.8: every paging-structure entry used
 * for a translation gets the accessed flag (if not already set) in the
 * directory CR3 names; the dirty flag only in the leaf PTE. The isolation
 * probe's check (src/kernel/probes/probes.c probe_isolation) is applied to
 * two directories cloned around runtime kernel allocations, replaying the
 * QEMU run of image 8af310c2 (cr3_b=01bff000, pfn_b=7168: the first page of
 * the 28-32 MiB direct-map region was zeroed after both clones).
 * fx-tlb: the same production vmm_init with CPUID's PSE/PGE bits: 4 MiB
 * direct-map pages only on whole RAM blocks of one MTRR type outside the
 * first 16 MiB (mutable DMA cache types) and any framebuffer, read-only only inside the image's
 * read-only range, global kernel leaves, never a global user entry, CR4.PSE
 * before the CR3 load and CR4.PGE after it, and the 4 KiB fallback.
 * No privileged instruction is executed. ASan/UBSan host harness.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAIL kernel_pde:%d %s\n", __LINE__, #x); failures++; } } while (0)
struct ciuki_boot_info g_boot;
static uint32_t host_cr3, host_cr4, cr4_at_load;
static unsigned cr3_writes, wbinvds, pat_calls;
static bool pat_available;
static uint32_t host_cr0;
static bool dma_pat;
static uint64_t dma_pat_value=0x0007040600070406ull;
static void host_cpuid(uint32_t leaf,uint32_t *a,uint32_t *b,uint32_t *c,uint32_t *d)
{ (void)leaf; *a=*b=*c=0; *d=dma_pat ? (1u<<16)|(1u<<5) : 0; }
static uint64_t host_rdmsr(uint32_t reg) { CHECK(reg==0x277); return dma_pat_value; }
static unsigned cache_flushes, cache_invalidations;
static unsigned alias_invalidations;
static uint32_t host_read_cr0(void) { return host_cr0; }
static void host_write_cr0(uint32_t v) { host_cr0=v; }
/* Every WBINVD is counted (fx-gpuplat's memory-type changes); the ones
 * inside a cache-disabled window (fx-audioroute's vmm_dma_uncached) must
 * run with CD set and NW clear. */
static void host_wbinvd(void)
{
    wbinvds++;
    if (host_cr0 & CR0_CD) { CHECK((host_cr0 & (CR0_CD|CR0_NW)) == CR0_CD); cache_flushes++; }
}
static uint32_t host_read_cr3(void) { return host_cr3; }
static void host_write_cr3(uint32_t value) { host_cr3 = value; cr4_at_load = host_cr4; cr3_writes++; }
/* fx-gpuplat round 4: mtrr.c's PAT programming, as the CPU would answer. */
bool mtrr_pat_write_combining(void) { pat_calls++; return pat_available; }
static uint32_t host_read_cr4(void) { return host_cr4; }
static void host_write_cr4(uint32_t value) { host_cr4 = value; }
bool g_cpu_fxsr, g_cpu_sse, g_cpu_pse, g_cpu_pge, g_cpu_tsc;
/* Two memory types inside the 4 MiB block at `split`, when nonzero. */
#define LARGE_PAGE_TEST 0x400000u
static uint32_t mtrr_split;
/* fx-r300 round 8: the framebuffer's write-combining MTRR range (mtrr.c
 * mtrr_framebuffer_covers), as a test sets it; 0 bytes: none. */
static uint32_t fbwc_base, fbwc_bytes;
bool mtrr_framebuffer_covers(uint32_t phys, uint32_t bytes)
{ return fbwc_bytes && phys >= fbwc_base && (uint64_t)phys + bytes <= (uint64_t)fbwc_base + fbwc_bytes; }
/* fx-patwc: mtrr.c mtrr_wc_covers, the framebuffer's range or a device
 * pair's WC range (as a test sets it; 0 bytes: none). */
static uint32_t devwc_base, devwc_bytes;
bool mtrr_wc_covers(uint32_t phys, uint32_t bytes)
{
    return mtrr_framebuffer_covers(phys, bytes) ||
        (devwc_bytes && phys >= devwc_base && (uint64_t)phys + bytes <= (uint64_t)devwc_base + devwc_bytes);
}
bool mtrr_range_uniform(uint32_t base, uint32_t size)
{ return !mtrr_split || mtrr_split + LARGE_PAGE_TEST <= base || base + size <= mtrr_split; }
static uint32_t test_ro_start, test_ro_end;    /* kernel VAs of the read-only image */
static void host_invlpg(uint32_t va) { (void)va; alias_invalidations++; if (host_cr0 & CR0_CD) cache_invalidations++; }
static uint32_t host_irq_save(void) { return 0x200; }
static void host_irq_restore(uint32_t flags) { (void)flags; }
void klog(const char *fmt, ...) { (void)fmt; }
static bool expected_panic;
static jmp_buf panic_return;
static char panic_message[256];
void panic(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(panic_message, sizeof(panic_message), fmt, ap); va_end(ap);
    if (expected_panic) longjmp(panic_return, 1);
    printf("panic: %s\n", panic_message); abort();
}
void kpreempt_point(void) { }

/* Synthetic physical memory for page tables and directories only; the
 * direct map's RAM itself is never dereferenced by the model. */
static uint8_t ram[4 * 1024 * 1024] __attribute__((aligned(4096)));
static uint32_t next_page = 0x1000;
uint32_t pmm_alloc(void)
{
    if (next_page >= sizeof(ram)) return 0;
    uint32_t p = next_page; next_page += PAGE_SIZE; return p;
}
static uint32_t dma_pages_left = UINT32_MAX;
uint32_t pmm_zone_free(int zone) { return zone==ZONE_DMA ? dma_pages_left : 0; }
uint32_t pmm_alloc_zone(int zone)
{
    CHECK(zone==ZONE_DMA);
    if (!dma_pages_left) return 0;
    dma_pages_left--; return pmm_alloc();
}
void pmm_free(uint32_t phys) { (void)phys; }

#undef irq_save
#undef irq_restore
#define irq_save host_irq_save
#define irq_restore host_irq_restore
#define read_cr3 host_read_cr3
#define read_cr0 host_read_cr0
#define write_cr0 host_write_cr0
#define wbinvd host_wbinvd
#define cpuid host_cpuid
#define rdmsr host_rdmsr
#define write_cr3 host_write_cr3
#define read_cr4 host_read_cr4
#define write_cr4 host_write_cr4
#define invlpg host_invlpg
#define KERNEL_RO_START test_ro_start
#define KERNEL_RO_END test_ro_end
#undef P2V
#define P2V(p) ((void *)(ram + (uint32_t)(p)))
#define __rodata_end __text_start        /* the image range comes from test_ro_* */
char __text_start[1];
#include "../../src/kernel/core/vmm.c"

/* One translation by the CPU under `cr3`: SDM 4.8 accessed/dirty rules. */
static void cpu_access(uint32_t cr3, uint32_t va, bool write)
{
    uint32_t *pd = P2V(cr3), *pde = &pd[va >> 22];
    CHECK(*pde & PTE_P);
    if (!(*pde & PTE_P)) return;
    *pde |= PTE_A;
    if (*pde & PTE_PS) { *pde |= write ? PTE_D : 0; return; }   /* the PDE is the leaf */
    uint32_t *pte = &((uint32_t *)P2V(*pde & ~0xFFFu))[(va >> 12) & 1023];
    CHECK(*pte & PTE_P);
    *pte |= PTE_A | (write ? PTE_D : 0);
}
/* The kernel zeroes `bytes` of a fresh allocation through the direct map. */
static void kernel_zero(uint32_t cr3, uint32_t phys, uint32_t bytes)
{
    for (uint32_t at = 0; at < bytes; at += PAGE_SIZE) cpu_access(cr3, KERNEL_VBASE + phys + at, true);
}
/* probe_isolation: for i in 768..1022, pda[i] != kpd[i] || pdb[i] != kpd[i] || (pda[i] & PTE_U). */
static unsigned shared_kernel_errors(const struct aspace *a, const struct aspace *b, unsigned *first)
{
    uint32_t *pda = P2V(a->pd_phys), *pdb = P2V(b->pd_phys), *k = P2V(vmm_kernel_pd());
    unsigned errors = 0;
    *first = 0;
    for (unsigned i = 768; i < 1023; i++)
        if (pda[i] != k[i] || pdb[i] != k[i] || (pda[i] & PTE_U)) {
            if (!errors) *first = i;
            errors++;
        }
    return errors;
}
static void boot(bool preset)
{
    memset(ram, 0, sizeof(ram)); next_page = 0x1000;
    memset(&g_boot, 0, sizeof(g_boot)); mmio_next = MMIO_REGION; memset(stack_slot_used, 0, sizeof(stack_slot_used));
    sample_spaces = sample_space = 0; sample_va = 0;    /* the production sampler registry */
    g_boot.e820_count = 1;
    g_boot.e820[0] = (struct ciuki_e820){.base = 0, .length = 512u << 20, .type = CBI_E820_RAM};
    vmm_init();
    CHECK(host_cr3 == vmm_kernel_pd());
    if (!preset)                         /* the directory before f6-21b: no accessed flag */
        for (unsigned i = 768; i < 1023; i++) kpd[i] &= ~PTE_A;
    /* Boot and drivers used 16-28 MiB before the probe (the QEMU ledger:
     * about 3048 ZONE_NORMAL pages); 28 MiB and above is still untouched. */
    for (uint32_t p = 0x1000000u; p < 0x1C00000u; p += 0x400000u) kernel_zero(vmm_kernel_pd(), p, PAGE_SIZE);
}
/* The QEMU run: spawn(iso-a) clones, then zeroes its pages at pfn 7154;
 * spawn(iso-b) clones (pd at pfn 7167), then zeroes its data page at pfn
 * 7168 = 0x1C00000, the first page of PDE 775. Then the jitter task zeroes
 * its 256 KiB buffer in a fresh region, and process a's thread touches yet
 * another fresh kernel region in a syscall under its own CR3. */
static unsigned replay(bool preset, unsigned *after_spawn, unsigned *first_index, uint32_t *difference)
{
    boot(preset);
    static struct aspace a, b;
    CHECK(!as_create(&a));
    kernel_zero(vmm_kernel_pd(), 7154u << 12, 3 * PAGE_SIZE);
    CHECK(!as_create(&b));
    kernel_zero(vmm_kernel_pd(), 7168u << 12, 3 * PAGE_SIZE);
    *after_spawn = shared_kernel_errors(&a, &b, first_index);
    *difference = ((uint32_t *)P2V(a.pd_phys))[*first_index] ^ kpd[*first_index];
    kernel_zero(vmm_kernel_pd(), 0x2000000u, 262144);        /* jitter buffer, 32 MiB */
    kernel_zero(a.pd_phys, 0x2400000u, PAGE_SIZE);            /* a syscall in process a, 36 MiB */
    unsigned first;
    unsigned errors = shared_kernel_errors(&a, &b, &first);
    /* Kernel PTEs are shared tables: the accessed/dirty bits of leaves are
     * one copy, whichever directory walked them. */
    CHECK(vmm_kernel_pte(KERNEL_VBASE + 0x2400000u) & PTE_A);
    return errors;
}
/* fx-tlb: one boot of the production vmm_init on a 512 MiB machine with a
 * split RAM map, an ACPI tail, a reserved page at 100 MiB, a framebuffer at
 * 24 MiB, two MTRR types inside 32-36 MiB and a read-only image range. */
#define MIB(n) ((uint32_t)(n) << 20)
static void tlb_boot(bool pse, bool pge, uint32_t ro_start, uint32_t ro_end)
{
    memset(ram, 0, sizeof(ram)); next_page = 0x1000;
    memset(&g_boot, 0, sizeof(g_boot)); mmio_next = MMIO_REGION; memset(stack_slot_used, 0, sizeof(stack_slot_used));
    sample_spaces = sample_space = 0; sample_va = 0;
    g_cpu_pse = pse; g_cpu_pge = pge; host_cr4 = 0; host_cr3 = 0; cr4_at_load = ~0u;
    mtrr_split = MIB(32); test_ro_start = ro_start; test_ro_end = ro_end;
    const struct ciuki_e820 map[] = {
        {.base = 0, .length = 0x9F000, .type = CBI_E820_RAM},
        {.base = MIB(1), .length = MIB(66) - MIB(1), .type = CBI_E820_RAM},
        {.base = MIB(66), .length = MIB(100) - MIB(66), .type = CBI_E820_RAM},   /* block 16 spans two entries */
        {.base = MIB(100), .length = PAGE_SIZE, .type = 2},
        {.base = MIB(100) + PAGE_SIZE, .length = MIB(510) - MIB(100) - PAGE_SIZE, .type = CBI_E820_RAM},
        {.base = MIB(510), .length = MIB(2), .type = 3},
    };
    g_boot.e820_count = ARRAY_SIZE(map);
    memcpy(g_boot.e820, map, sizeof(map));
    g_boot.fb_phys = MIB(24); g_boot.fb_pitch = 4096; g_boot.fb_height = 256;   /* 1 MiB inside RAM */
    vmm_init();
    CHECK(host_cr3 == vmm_kernel_pd());
}
/* fx-kmod KM6: blocks 4 and 5 are the module band [16, 24 MiB), 4 KiB leaves. */
static bool small_block(unsigned b, bool ro_block1)
{ (void)ro_block1; return b < 7 || b == 8 || b == 25 || b >= 127; }
static void tlb_tests(void)
{
    /* PSE and PGE, block 1 wholly read-only image (the layout that allows it). */
    tlb_boot(true, true, KERNEL_VBASE + MIB(4), KERNEL_VBASE + MIB(8));
    struct vmm_tlb t; vmm_tlb_state(&t);
    CHECK(t.pse && t.pge && t.large == 118 && t.large_ro == 0 && t.tables == 255 - 118);
    CHECK(cr4_at_load == CR4_PSE && host_cr4 == (CR4_PSE | CR4_PGE));    /* PSE before CR3, PGE after */
    for (unsigned b = 0; b < 255; b++) {
        uint32_t pde = kpd[768 + b];
        if (b >= 192 || small_block(b, true)) {
            CHECK((pde & (PTE_P | PTE_PS | PTE_W | PTE_A | PTE_U)) == (PTE_P | PTE_W | PTE_A) && !(pde & PTE_G));
            continue;
        }
        CHECK(pde == ((b << 22) | (b == 1 ? 0 : PTE_W) | PTE_P | PTE_A | PTE_D | PTE_PS | PTE_G));
    }
    /* The 4 KiB view of a 4 MiB page: frame of that byte, the PDE's bits. */
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(40) + 0x12345) == (MIB(40) + 0x12000 + (PTE_P | PTE_W | PTE_A | PTE_D | PTE_G)));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(5)) == (MIB(5) + (PTE_P | PTE_G)));
    /* Small blocks: global 4 KiB leaves, holes and the framebuffer unmapped. */
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(2)) == (MIB(2) | PTE_P | PTE_W | PTE_G));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + 0xB8000) == (0xB8000 | PTE_P | PTE_W | PTE_PCD | PTE_PWT | PTE_G));
    CHECK(!vmm_kernel_pte(KERNEL_VBASE + MIB(24)) && !vmm_kernel_pte(KERNEL_VBASE + MIB(25) - PAGE_SIZE));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(25)) == (MIB(25) | PTE_P | PTE_W | PTE_G));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(33)) == (MIB(33) | PTE_P | PTE_W | PTE_G));
    CHECK(!vmm_kernel_pte(KERNEL_VBASE + MIB(100)));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(100) + PAGE_SIZE) == ((MIB(100) + PAGE_SIZE) | PTE_P | PTE_W | PTE_G));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(508)) == (MIB(508) | PTE_P | PTE_W | PTE_G));
    CHECK(!vmm_kernel_pte(KERNEL_VBASE + MIB(510)));
    /* Cache-alias refusal sees the 4 MiB pages' write-back attribute. */
    CHECK(vmm_cache_alias_ok(MIB(40), PAGE_SIZE, 0) && !vmm_cache_alias_ok(MIB(40), PAGE_SIZE, PTE_PCD | PTE_PWT));
    CHECK(vmm_cache_alias_ok(MIB(24), MIB(1), PTE_PCD | PTE_PWT));
    /* Runtime kernel mappings are global and invalidated (MMIO, stacks). */
    uint32_t *mmio = vmm_map_mmio(0xFEB00000u, PAGE_SIZE, true);
    CHECK(mmio && vmm_kernel_pte((uint32_t)(uintptr_t)mmio) == (0xFEB00000u | PTE_P | PTE_W | PTE_PCD | PTE_PWT | PTE_G));
    void *stack = kstack_alloc();
    CHECK(stack && !(vmm_kernel_pte(kstack_guard_va(stack)) & PTE_P) && (vmm_kernel_pte((uint32_t)(uintptr_t)stack) & PTE_G));
    /* User spaces copy the 4 MiB PDEs bit for bit and hold no global entry;
     * kernel touches under either directory keep them identical. */
    static struct aspace a, b;
    CHECK(!as_create(&a) && !as_create(&b));
    unsigned first;
    /* fx-audioroute: DMA cache transitions preserve shared PDEs and all
     * unrelated PTE bits; a conflicting alias refuses the whole range. */
    uint32_t dma_va=KERNEL_VBASE+MIB(12), original_pte=vmm_kernel_pte(dma_va);
    host_cr0=CR0_PE|CR0_PG|CR0_WP;
    unsigned flushes=cache_flushes, invalidated=cache_invalidations;
    CHECK(!vmm_dma_uncached(MIB(12),2,true));
    CHECK(vmm_kernel_pte(dma_va)==(original_pte|PTE_PCD|PTE_PWT));
    CHECK(cache_flushes==flushes+2 && cache_invalidations==invalidated+2);
    CHECK(host_cr0==(CR0_PE|CR0_PG|CR0_WP));
    CHECK(!shared_kernel_errors(&a,&b,&first));
    CHECK(!vmm_dma_uncached(MIB(12),2,false));
    CHECK(vmm_kernel_pte(dma_va)==original_pte);
    void *alias=vmm_map_mmio(MIB(12)+PAGE_SIZE,PAGE_SIZE,false);
    flushes=cache_flushes;
    CHECK(vmm_dma_uncached(MIB(12),2,true)==-EINVAL && cache_flushes==flushes);
    CHECK(vmm_kernel_pte(dma_va)==original_pte);
    vmm_revoke_mmio(alias,PAGE_SIZE);
    CHECK(vmm_dma_uncached(MIB(12)+1,1,true)==-EINVAL);
    CHECK(vmm_dma_uncached(MIB(16),1,true)==-EINVAL);
    CHECK(vmm_dma_uncached(MIB(12),0,true)==-EINVAL);
    CHECK(vmm_dma_uncached(MIB(12),33,true)==-EINVAL);
    CHECK(vmm_dma_uncached(MIB(4),1,true)==-EINVAL); /* image read-only */
    CHECK(cache_flushes==flushes);
    dma_pat=true; dma_pat_value=0;
    CHECK(vmm_dma_uncached(MIB(12),1,true)==-EINVAL && cache_flushes==flushes);
    dma_pat_value=0x0007040600070406ull;
    CHECK(!vmm_dma_uncached(MIB(12),1,true) && !vmm_dma_uncached(MIB(12),1,false));
    dma_pat=false;
    CHECK(!as_map(&a, 0x400000u, MIB(40), PTE_W | PTE_U | PTE_G | PTE_PS));
    uint32_t pte = 0; CHECK(as_lookup(&a, 0x400000u, &pte) && !(pte & (PTE_G | PTE_PS)));
    CHECK(!(((uint32_t *)P2V(a.pd_phys))[1] & (PTE_G | PTE_PS)));
    kernel_zero(a.pd_phys, MIB(44), 3 * PAGE_SIZE);
    kernel_zero(vmm_kernel_pd(), MIB(48), PAGE_SIZE);
    kernel_zero(b.pd_phys, MIB(52), PAGE_SIZE);
    CHECK(!shared_kernel_errors(&a, &b, &first));
    uint32_t frames[1] = {MIB(41)}; CHECK(!as_replace_pages(&a, 0x400000u, frames, 1, PTE_W | PTE_U | PTE_G, 0, 0));
    CHECK(as_lookup(&a, 0x400000u, &pte) && !(pte & PTE_G));
    for (unsigned n = 0; n < 4096 && !vmm_sample_step(1); n++) ;   /* panics on a global user PTE */
    as_destroy(&a); as_destroy(&b);

    /* The real image layout (1 MiB to 5.3 MiB read-only): block 1 mixes
     * read-only and writable bytes and stays 4 KiB, read-only text pages. */
    tlb_boot(true, true, KERNEL_VBASE + MIB(1), KERNEL_VBASE + 0x549000u);
    vmm_tlb_state(&t);
    CHECK(t.large == 118 && t.large_ro == 0 && !(kpd[769] & PTE_PS));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(5)) == (MIB(5) | PTE_P | PTE_G));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + 0x549000u) == (0x549000u | PTE_P | PTE_W | PTE_G));

    /* PGE without PSE: no CR4.PSE write, 4 KiB global leaves. */
    tlb_boot(false, true, 0, 0);
    vmm_tlb_state(&t);
    CHECK(!t.pse && t.pge && !t.large && t.tables == 255 && cr4_at_load == 0 && host_cr4 == CR4_PGE);
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(40)) == (MIB(40) | PTE_P | PTE_W | PTE_G));

    /* PSE without PGE (an i586 part): 4 MiB pages, nothing global. */
    tlb_boot(true, false, 0, 0);
    vmm_tlb_state(&t);
    CHECK(t.pse && !t.pge && t.large == 118 && host_cr4 == CR4_PSE && cr4_at_load == CR4_PSE);
    CHECK(kpd[778] == ((10u << 22) | PTE_P | PTE_W | PTE_A | PTE_D | PTE_PS));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(2)) == (MIB(2) | PTE_P | PTE_W));

    /* Neither: the directory before fx-tlb, CR4 never written. */
    tlb_boot(false, false, 0, 0);
    vmm_tlb_state(&t);
    CHECK(!t.pse && !t.pge && !t.large && t.tables == 255 && host_cr4 == 0 && cr4_at_load == 0);
    for (unsigned i = 768; i < 1023; i++) CHECK(!(kpd[i] & (PTE_PS | PTE_G)));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(40)) == (MIB(40) | PTE_P | PTE_W));
    g_cpu_pse = g_cpu_pge = false; mtrr_split = 0; test_ro_start = test_ro_end = 0;
}
/* fx-gpuplat round 4 (docs/design/gpu-platform-complete.md 13.1): memory
 * types of direct-map RAM pages, the PAT encodings and page-list views. */
static void cache_tests(void)
{
    tlb_boot(true, true, KERNEL_VBASE + MIB(1), KERNEL_VBASE + 0x549000u);
    memset(vmap_used, 0, sizeof(vmap_used)); memset(&cache_stats, 0, sizeof(cache_stats));
    /* WB 0, UC PCD|PWT (PAT 0 and 3 as at power-on); WC PWT with the PAT
     * programmed, PCD (UC-) without it, as Linux's __cachemode2pte_tbl. */
    pat_available = true;
    CHECK(vmm_cache_pte(VMM_CACHE_WB) == 0 && vmm_cache_pte(VMM_CACHE_UC) == (PTE_PCD | PTE_PWT));
    CHECK(vmm_cache_pte(VMM_CACHE_WC) == PTE_PWT);
    pat_available = false;
    CHECK(vmm_cache_pte(VMM_CACHE_WC) == PTE_PCD && pat_calls == 2);
    pat_available = true;
    static struct aspace a, b, c;
    CHECK(!as_create(&a) && !as_create(&b));
    struct vmm_tlb t0, t1; vmm_tlb_state(&t0);
    CHECK(kpd[778] & PTE_PS);                                  /* 40-44 MiB: one 4 MiB page */
    unsigned w0 = wbinvds, c0 = cr3_writes;
    uint32_t cr4 = host_cr4;
    CHECK(!vmm_direct_caching(MIB(41), 2, PTE_PWT));
    /* Split: a table of the identical translation, in every directory. */
    CHECK(!(kpd[778] & PTE_PS) && (kpd[778] & (PTE_P | PTE_W | PTE_A | PTE_U)) == (PTE_P | PTE_W | PTE_A));
    const uint32_t *pt = P2V(kpd[778] & ~0xFFFu);
    unsigned same = 0;
    for (uint32_t j = 0; j < 1024; j++) {
        uint32_t want = (MIB(40) + j * PAGE_SIZE) | PTE_P | PTE_W | PTE_A | PTE_D | PTE_G |
                        (j == 256 || j == 257 ? PTE_PWT : 0);
        same += pt[j] == want;
    }
    CHECK(same == 1024);
    unsigned first; CHECK(!shared_kernel_errors(&a, &b, &first));
    CHECK(cr3_writes > c0 && host_cr4 == cr4);                 /* a global flush, PGE back on */
    CHECK(wbinvds == w0 + 1);                                  /* a non-WB type: caches written back */
    vmm_tlb_state(&t1);
    CHECK(t1.large == t0.large - 1 && t1.tables == t0.tables + 1);
    CHECK(vmm_cache_alias_ok(MIB(41), 2 * PAGE_SIZE, PTE_PWT) && !vmm_cache_alias_ok(MIB(41), PAGE_SIZE, 0));
    CHECK(vmm_cache_alias_ok(MIB(41) + 2 * PAGE_SIZE, PAGE_SIZE, 0));
    CHECK(!as_create(&c) && ((uint32_t *)P2V(c.pd_phys))[778] == kpd[778]);   /* new spaces copy the split */
    /* In the split block: no second split. Back to WB: no write-back
     * (Linux cpa_flush with cache = 0). */
    CHECK(!vmm_direct_caching(MIB(43), 1, PTE_PCD | PTE_PWT));
    vmm_tlb_state(&t1);
    CHECK(t1.tables == t0.tables + 1);
    unsigned w1 = wbinvds;
    CHECK(!vmm_direct_caching(MIB(41), 2, 0) && wbinvds == w1 && vmm_cache_alias_ok(MIB(41), 2 * PAGE_SIZE, 0));
    CHECK(!vmm_direct_caching(MIB(43), 1, 0));
    /* A 4 KiB block changes in place; the framebuffer hole has no alias. */
    CHECK(!(kpd[769] & PTE_PS) && vmm_kernel_pte(KERNEL_VBASE + MIB(6)) == (MIB(6) | PTE_P | PTE_W | PTE_G));
    CHECK(!vmm_direct_caching(MIB(6), 1, PTE_PWT) && vmm_kernel_pte(KERNEL_VBASE + MIB(6)) == (MIB(6) | PTE_P | PTE_W | PTE_PWT | PTE_G));
    CHECK(!vmm_direct_caching(MIB(6), 1, 0) && vmm_kernel_pte(KERNEL_VBASE + MIB(6)) == (MIB(6) | PTE_P | PTE_W | PTE_G));
    CHECK(!vmm_direct_caching(MIB(24), 1, PTE_PWT) && !vmm_kernel_pte(KERNEL_VBASE + MIB(24)));
    /* Refusals: read-only image pages, unaligned, foreign bits, beyond the
     * direct map, nothing. */
    CHECK(vmm_direct_caching(MIB(5), 1, PTE_PWT) == -EINVAL && vmm_kernel_pte(KERNEL_VBASE + MIB(5)) == (MIB(5) | PTE_P | PTE_G));
    CHECK(vmm_direct_caching(MIB(41) + 8, 1, 0) == -EINVAL && vmm_direct_caching(MIB(41), 1, PTE_PS) == -EINVAL);
    CHECK(vmm_direct_caching(DIRECT_LIMIT, 1, 0) == -EINVAL && vmm_direct_caching(MIB(41), 0, 0) == -EINVAL);
    /* vmap: pages of the requested type only, a guard page after each
     * mapping, global kernel leaves, reuse after vunmap. */
    CHECK(!vmm_direct_caching(MIB(41), 3, PTE_PWT));
    uint32_t frames[3] = { MIB(41) + 2 * PAGE_SIZE, MIB(41), MIB(41) + PAGE_SIZE };
    void *v = vmm_vmap(frames, 3, PTE_PWT);
    uint32_t va = (uint32_t)(uintptr_t)v;
    CHECK(va == VMAP_REGION);
    for (unsigned k = 0; k < 3; k++) CHECK(vmm_kernel_pte(va + k * PAGE_SIZE) == (frames[k] | PTE_P | PTE_W | PTE_PWT | PTE_G));
    CHECK(!(vmm_kernel_pte(va + 3 * PAGE_SIZE) & PTE_P));
    CHECK(!vmm_vmap(frames, 3, 0) && !vmm_vmap(frames, 3, PTE_PCD | PTE_PWT));   /* never a mixed alias */
    uint32_t wb[1] = { MIB(60) }, far[1] = { DIRECT_LIMIT }, hole[1] = { MIB(24) }, odd[1] = { MIB(60) + 4 };
    void *v2 = vmm_vmap(wb, 1, 0);
    CHECK((uint32_t)(uintptr_t)v2 == VMAP_REGION + 4 * PAGE_SIZE);
    CHECK(!vmm_vmap(far, 1, 0) && !vmm_vmap(hole, 1, 0) && !vmm_vmap(odd, 1, 0) && !vmm_vmap(wb, VMAP_PAGES, 0));
    vmm_vunmap(v, 3);
    for (unsigned k = 0; k < 3; k++) CHECK(!vmm_kernel_pte(va + k * PAGE_SIZE));
    void *v3 = vmm_vmap(frames, 2, PTE_PWT);
    CHECK(v3 == v);
    vmm_vunmap(v2, 1); vmm_vunmap(v3, 2);
    struct vmm_cache_stats st; vmm_cache_state(&st);
    CHECK(st.splits == 1 && st.vmap_pages == 0 && st.vmap_refused == 6 && st.changed_pages == 11);
    CHECK(!vmm_direct_caching(MIB(41), 3, 0));
    as_destroy(&a); as_destroy(&b); as_destroy(&c);
    /* A read-only 4 MiB image page is never split (above 16 MiB: since
     * fx-audioroute the first 16 MiB is never mapped with 4 MiB pages; since
     * fx-kmod neither is the module band, 16-24 MiB). */
    tlb_boot(true, true, KERNEL_VBASE + MIB(28), KERNEL_VBASE + MIB(32));
    CHECK((kpd[775] & (PTE_PS | PTE_W)) == PTE_PS && vmm_direct_caching(MIB(29), 1, PTE_PWT) == -EINVAL &&
          (kpd[775] & PTE_PS));
    /* fx-kmod KM6: the band is 4 KiB writable leaves even where a 4 MiB page
     * would be allowed; vmm_kernel_protect flips W per leaf and back. */
    tlb_boot(true, true, KERNEL_VBASE + MIB(1), KERNEL_VBASE + 0x549000u);
    CHECK(!(kpd[772] & PTE_PS) && !(kpd[773] & PTE_PS) && (kpd[774] & PTE_PS) == 0 && (kpd[775] & PTE_PS));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(16)) == (MIB(16) | PTE_P | PTE_W | PTE_G));
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(24) - PAGE_SIZE) == ((MIB(24) - PAGE_SIZE) | PTE_P | PTE_W | PTE_G));
    CHECK(!vmm_kernel_page_readonly(MIB(17)));
    vmm_kernel_protect((void *)(uintptr_t)(KERNEL_VBASE + MIB(17)), 3, false);
    for (unsigned k = 0; k < 3; k++)
        CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(17) + k * PAGE_SIZE) == ((MIB(17) + k * PAGE_SIZE) | PTE_P | PTE_G));
    CHECK(vmm_kernel_page_readonly(MIB(17)) && !vmm_kernel_page_readonly(MIB(17) + 3 * PAGE_SIZE));
    vmm_kernel_protect((void *)(uintptr_t)(KERNEL_VBASE + MIB(17)), 3, true);
    CHECK(vmm_kernel_pte(KERNEL_VBASE + MIB(17)) == (MIB(17) | PTE_P | PTE_W | PTE_G) && !vmm_kernel_page_readonly(MIB(17)));
    expected_panic = true;
    if (!setjmp(panic_return)) { vmm_kernel_protect((void *)(uintptr_t)(KERNEL_VBASE + MIB(40)), 1, false); CHECK(false); }
    CHECK(strstr(panic_message, "outside the module band") != 0);
    if (!setjmp(panic_return)) { vmm_kernel_protect((void *)(uintptr_t)(KERNEL_VBASE + MIB(24) - PAGE_SIZE), 2, false); CHECK(false); }
    CHECK(strstr(panic_message, "outside the module band") != 0);
    expected_panic = false;
    g_cpu_pse = g_cpu_pge = false; mtrr_split = 0; test_ro_start = test_ro_end = 0;
}
/* fx-r300 round 8 (lead decision D24): vmm_ioremap/vmm_iounmap, Linux
 * ioremap_wc/ioremap_uc/iounmap for device memory in the vmap region. */
static void ioremap_tests(void)
{
    tlb_boot(true, true, KERNEL_VBASE + MIB(1), KERNEL_VBASE + 0x549000u);
    pat_available = true;
    const uint32_t bar = 0xE0000000u;
    int applied = -1;
    /* WC with the PAT, no MTRR: PAT index 1 (PWT), the sub-page offset kept,
     * three pages for 8 KiB at +0x123, then an unmapped guard page. */
    char *a = vmm_ioremap(bar + 0x123, 8192, VMM_CACHE_WC, &applied);
    uint32_t va = (uint32_t)(uintptr_t)a & ~0xFFFu;
    CHECK(a && va == VMAP_REGION && ((uintptr_t)a & 0xFFFu) == 0x123 && applied == VMM_CACHE_WC);
    for (unsigned k = 0; k < 3; k++) CHECK(vmm_kernel_pte(va + k * PAGE_SIZE) == ((bar + k * PAGE_SIZE) | PTE_P | PTE_W | PTE_PWT | PTE_G));
    CHECK(!(vmm_kernel_pte(va + 3 * PAGE_SIZE) & PTE_P));
    /* vmap shares the region: the next mapping starts after the guard page. */
    CHECK(!vmm_direct_caching(MIB(41), 1, PTE_PWT));
    uint32_t frame[1] = { MIB(41) };
    void *v = vmm_vmap(frame, 1, PTE_PWT);
    CHECK((uint32_t)(uintptr_t)v == VMAP_REGION + 4 * PAGE_SIZE);
    /* Uncached: PCD|PWT; a write-combining request on frames that already
     * have an uncached alias gets uncached (Linux is_new_memtype_allowed),
     * never a mixed alias. */
    char *u = vmm_ioremap(bar + MIB(1), 4096, VMM_CACHE_UC, &applied);
    uint32_t uva = (uint32_t)(uintptr_t)u;
    CHECK(u && applied == VMM_CACHE_UC && vmm_kernel_pte(uva) == ((bar + MIB(1)) | PTE_P | PTE_W | PTE_PCD | PTE_PWT | PTE_G));
    char *w = vmm_ioremap(bar + MIB(1), 4096, VMM_CACHE_WC, &applied);
    CHECK(w && w != u && applied == VMM_CACHE_UC && (vmm_kernel_pte((uint32_t)(uintptr_t)w) & (PTE_PCD | PTE_PWT)) == (PTE_PCD | PTE_PWT));
    /* ... and an uncached request on frames with a write-combined alias is
     * refused (only UC would do, and it would be a second type). */
    CHECK(!vmm_ioremap(bar + 0x1000, 4096, VMM_CACHE_UC, &applied) && applied == VMM_CACHE_UC);
    /* Under the framebuffer's WC MTRR: PAT index 0, as fbdev's own alias
     * (vmm_map_framebuffer), effectively WC (SDM Table 12-7). */
    fbwc_base = bar + MIB(8); fbwc_bytes = MIB(8);
    char *f = vmm_ioremap(bar + MIB(9), 16384, VMM_CACHE_WC, &applied);
    CHECK(f && applied == VMM_CACHE_WC && vmm_kernel_pte((uint32_t)(uintptr_t)f) == ((bar + MIB(9)) | PTE_P | PTE_W | PTE_G));
    /* Partly outside the MTRR range: PAT WC. */
    char *g = vmm_ioremap(bar + MIB(16) - 4096, 8192, VMM_CACHE_WC, &applied);
    CHECK(g && applied == VMM_CACHE_WC && (vmm_kernel_pte((uint32_t)(uintptr_t)g) & (PTE_PCD | PTE_PWT)) == PTE_PWT);
    /* Without the PAT and outside the MTRR: UC- (PCD), effectively uncached. */
    pat_available = false;
    char *h = vmm_ioremap(bar + MIB(32), 4096, VMM_CACHE_WC, &applied);
    CHECK(h && applied == VMM_CACHE_UC && (vmm_kernel_pte((uint32_t)(uintptr_t)h) & (PTE_PCD | PTE_PWT)) == PTE_PCD);
    /* ... and under the MTRR: PAT 0, WC. */
    char *h2 = vmm_ioremap(bar + MIB(10), 4096, VMM_CACHE_WC, &applied);
    CHECK(h2 && applied == VMM_CACHE_WC && !(vmm_kernel_pte((uint32_t)(uintptr_t)h2) & (PTE_PCD | PTE_PWT)));
    pat_available = true;
    /* Refusals: RAM of the direct map, write-back, nothing, past 4 GiB, more
     * than the region. */
    struct vmm_cache_stats st0; vmm_cache_state(&st0);
    CHECK(!vmm_ioremap(MIB(60), 4096, VMM_CACHE_WC, &applied) && !vmm_ioremap(bar, 4096, VMM_CACHE_WB, &applied));
    CHECK(!vmm_ioremap(bar, 0, VMM_CACHE_WC, &applied) && !vmm_ioremap(0xFFFFF000u, 8192, VMM_CACHE_UC, &applied));
    CHECK(!vmm_ioremap(bar, VMAP_PAGES * PAGE_SIZE, VMM_CACHE_WC, &applied));
    struct vmm_cache_stats st1; vmm_cache_state(&st1);
    CHECK(st1.ioremap_refused == st0.ioremap_refused + 5);
    /* iounmap frees: PTEs gone, the space reused by the next mapping. */
    CHECK(st1.ioremap_pages == 3 + 1 + 1 + 4 + 2 + 1 + 1);
    vmm_iounmap(a, 8192);
    for (unsigned k = 0; k < 3; k++) CHECK(!vmm_kernel_pte(va + k * PAGE_SIZE));
    char *a2 = vmm_ioremap(bar + 0x40000, 4096, VMM_CACHE_WC, &applied);
    CHECK((uint32_t)(uintptr_t)a2 == VMAP_REGION);
    vmm_iounmap(a2, 4096); vmm_iounmap(u, 4096); vmm_iounmap(w, 4096); vmm_iounmap(f, 16384);
    vmm_iounmap(g, 8192); vmm_iounmap(h, 4096); vmm_iounmap(h2, 4096);
    vmm_vunmap(v, 1);
    struct vmm_cache_stats st2; vmm_cache_state(&st2);
    CHECK(st2.ioremap_pages == 0 && st2.vmap_pages == 0);
    for (uint32_t p = 0; p < VMAP_PAGES / 32; p++) CHECK(vmap_used[p] == 0);
    CHECK(!vmm_direct_caching(MIB(41), 1, 0));
    /* fx-patwc: no PAT WC (no PAT, or the PAT-erratum CPUs, where
     * mtrr_pat_write_combining is false): UC- (PCD), reported WC only under
     * a WC MTRR the kernel holds, a device pair (arch_phys_wc_add, Voodoo)
     * as well as the framebuffer's; partly outside it, UC. With the PAT,
     * the same range is PAT WC (PWT) whatever the MTRRs. */
    pat_available = false;
    devwc_base = bar + MIB(64); devwc_bytes = MIB(16);
    char *d = vmm_ioremap(bar + MIB(65), 8192, VMM_CACHE_WC, &applied);
    CHECK(d && applied == VMM_CACHE_WC && (vmm_kernel_pte((uint32_t)(uintptr_t)d) & (PTE_PCD | PTE_PWT)) == PTE_PCD);
    char *d2 = vmm_ioremap(bar + MIB(80) - 4096, 8192, VMM_CACHE_WC, &applied);
    CHECK(d2 && applied == VMM_CACHE_UC && (vmm_kernel_pte((uint32_t)(uintptr_t)d2) & (PTE_PCD | PTE_PWT)) == PTE_PCD);
    char *d3 = vmm_ioremap(bar + MIB(66), 4096, VMM_CACHE_UC, &applied);   /* uncached stays uncached */
    CHECK(d3 && applied == VMM_CACHE_UC);
    vmm_iounmap(d, 8192); vmm_iounmap(d2, 8192); vmm_iounmap(d3, 4096);
    pat_available = true;
    char *d4 = vmm_ioremap(bar + MIB(70), 4096, VMM_CACHE_WC, &applied);
    CHECK(d4 && applied == VMM_CACHE_WC && (vmm_kernel_pte((uint32_t)(uintptr_t)d4) & (PTE_PCD | PTE_PWT)) == PTE_PWT);
    vmm_iounmap(d4, 4096);
    devwc_base = devwc_bytes = 0;
    fbwc_base = fbwc_bytes = 0;
    g_cpu_pse = g_cpu_pge = false; mtrr_split = 0; test_ro_start = test_ro_end = 0;
}
static void movable_views(void)
{
    boot(true);
    void *view = vmm_reserve_mmio(3 * PAGE_SIZE);
    uint32_t va = (uint32_t)(uintptr_t)view;
    uint32_t frames[] = {MIB(40), MIB(43), MIB(41)};
    CHECK(view && !vmm_replace_frames(view, 3 * PAGE_SIZE, frames, 3, 0));
    for (unsigned i = 0; i < 3; i++)
        CHECK((vmm_kernel_pte(va + i * PAGE_SIZE) & ~(PTE_A | PTE_D)) == (frames[i] | PTE_P | PTE_W | kglobal));
    CHECK(!vmm_kernel_pte(va + 3 * PAGE_SIZE));
    uint32_t before[3];
    for (unsigned i = 0; i < 3; i++) before[i] = vmm_kernel_pte(va + i * PAGE_SIZE);
    CHECK(vmm_replace_frames(view, 3 * PAGE_SIZE, frames, 3, PTE_PCD | PTE_PWT) == -EINVAL);
    frames[2]++;
    CHECK(vmm_replace_frames(view, 3 * PAGE_SIZE, frames, 3, 0) == -EINVAL);
    frames[2]--;
    CHECK(vmm_replace_frames(view, 2 * PAGE_SIZE, frames, 3, 0) == -EINVAL);
    CHECK(vmm_replace_frames(view, 3 * PAGE_SIZE, frames, 3, PTE_U) == -EINVAL);
    CHECK(vmm_replace_frames((void *)(uintptr_t)(MMIO_REGION - PAGE_SIZE), 3 * PAGE_SIZE, frames, 3, 0) == -EINVAL);
    for (unsigned i = 0; i < 3; i++) CHECK(vmm_kernel_pte(va + i * PAGE_SIZE) == before[i]);
    /* A missing final table must refuse before changing earlier leaves. */
    uint32_t last = kpd[va >> 22]; kpd[va >> 22] = 0;
    CHECK(vmm_replace_frames(view, 3 * PAGE_SIZE, frames, 3, 0) == -EINVAL);
    kpd[va >> 22] = last;
    vmm_revoke_mmio(view, 3 * PAGE_SIZE);
    for (unsigned i = 0; i < 3; i++) CHECK(!vmm_kernel_pte(va + i * PAGE_SIZE));
    frames[0] = MIB(44); frames[1] = MIB(42);
    CHECK(!vmm_replace_frames(view, 3 * PAGE_SIZE, frames, 3, 0));
    for (unsigned i = 0; i < 3; i++) CHECK((vmm_kernel_pte(va + i * PAGE_SIZE) & ~0xfffu) == frames[i]);
    vmm_release_mmio(view, 3 * PAGE_SIZE);
    for (unsigned i = 0; i < 4; i++) CHECK(!vmm_kernel_pte(va + i * PAGE_SIZE));
    CHECK(vmm_reserve_mmio(3 * PAGE_SIZE) == view);
    vmm_release_mmio(view, 3 * PAGE_SIZE);
    puts("native movable views: scatter frames, stable VA, revoke/rebind, guards, cache and table preflight, atomic refusal PASS");
}
static void boot_map_exhaustion(void)
{
    expected_panic = true;
    dma_pages_left = 0;
    if (!setjmp(panic_return)) { vmm_init(); CHECK(false); }
    CHECK(strstr(panic_message,"16 MiB boot-map DMA exhausted for kernel directory; free DMA=0 pages"));
    dma_pages_left = 253; next_page = 0x1000;
    if (!setjmp(panic_return)) { vmm_init(); CHECK(false); }
    CHECK(strstr(panic_message,"kernel table 1020; free DMA=0 pages"));
    expected_panic = false; dma_pages_left = UINT32_MAX;
}
static void native_alias_tests(void)
{
    tlb_boot(true, true, KERNEL_VBASE + MIB(1), KERNEL_VBASE + 0x549000u);
    pat_available = true;
    struct vmm_alias a = {0}, b = {0}, foreign = {0};
    struct vmm_cache_stats before, after;
    vmm_cache_state(&before);
    CHECK(vmm_alias_reserve(NULL, 1) == -EINVAL && vmm_alias_reserve(&a, 0) == -EINVAL);
    CHECK(vmm_alias_reserve(&a, VMAP_PAGES) == -EINVAL);
    CHECK(!vmm_alias_reserve(&a, 3) && a.address == VMAP_REGION && a.pages == 3);
    CHECK(vmm_alias_reserve(&a, 1) == -EBUSY);
    CHECK(!vmm_alias_reserve(&b, 1) && b.address == a.address + 4 * PAGE_SIZE);
    for (unsigned i = 0; i < 4; i++) CHECK(!vmm_kernel_pte(a.address + i * PAGE_SIZE));
    /* WB RAM, a read-only alias, global leaf, and no executable/user PTE. */
    CHECK(!vmm_alias_insert(&a, 0, MIB(41), VMM_CACHE_WB, true, false));
    CHECK(vmm_kernel_pte(a.address) == (MIB(41) | PTE_P | PTE_G));
    CHECK(!vmm_alias_insert(&a, 0, MIB(41), VMM_CACHE_WB, true, false));
    cpu_access(vmm_kernel_pd(), a.address, false); /* accessed-bit identity */
    CHECK(!vmm_alias_insert(&a, 0, MIB(41), VMM_CACHE_WB, true, false));
    CHECK(vmm_alias_insert(&a, 0, MIB(42), VMM_CACHE_WB, true, false) == -EBUSY);
    CHECK(vmm_alias_insert(&a, 3, MIB(41), VMM_CACHE_WB, true, true) == -EINVAL);
    CHECK(vmm_alias_insert(&foreign, 0, MIB(41), VMM_CACHE_WB, true, true) == -EINVAL);
    CHECK(vmm_alias_insert(&a, 1, MIB(41)+1, VMM_CACHE_WB, true, true) == -EINVAL);
    CHECK(vmm_alias_insert(&a, 1, MIB(41), 3, true, true) == -EINVAL);
    CHECK(vmm_alias_insert(&a, 1, MIB(5), VMM_CACHE_WB, true, true) == -EACCES);
    CHECK(vmm_alias_insert(&a, 1, MIB(41), VMM_CACHE_WC, true, true) == -EACCES);
    CHECK(vmm_alias_insert(&a, 1, DIRECT_LIMIT, VMM_CACHE_WB, true, true) == -EACCES);
    CHECK(vmm_alias_insert(&a, 1, MIB(41), VMM_CACHE_WC, false, true) == -EACCES);
    /* Revoke invalidates globals synchronously before a changed cache type
     * or frame can be installed. Invalid ranges leave all entries alone. */
    unsigned invalidations = alias_invalidations;
    vmm_alias_revoke(&a, 2, 2);
    CHECK(alias_invalidations == invalidations && vmm_kernel_pte(a.address));
    vmm_alias_revoke(&a, 0, 1);
    CHECK(alias_invalidations == invalidations + 1 && !vmm_kernel_pte(a.address));
    CHECK(!vmm_direct_caching(MIB(41), 1, PTE_PWT));
    CHECK(!vmm_alias_insert(&a, 0, MIB(41), VMM_CACHE_WC, true, true));
    CHECK(vmm_kernel_pte(a.address) == (MIB(41) | PTE_P | PTE_G | PTE_W | PTE_PWT));
    /* Aperture views keep existing aliases' effective type. */
    const uint32_t bar = 0xE0000000u;
    fbwc_base = bar; fbwc_bytes = MIB(8);
    CHECK(!vmm_alias_insert(&a, 1, bar, VMM_CACHE_WC, false, true));
    CHECK(vmm_kernel_pte(a.address + PAGE_SIZE) == (bar | PTE_P | PTE_G | PTE_W));
    CHECK(vmm_alias_insert(&b, 0, bar, VMM_CACHE_UC, false, true) == -EACCES);
    CHECK(vmm_alias_insert(&a, 2, bar, VMM_CACHE_WB, false, true) == -EACCES);
    int applied;
    void *uc = vmm_ioremap(bar + MIB(16), PAGE_SIZE, VMM_CACHE_UC, &applied);
    CHECK(uc && applied == VMM_CACHE_UC);
    CHECK(!vmm_alias_insert(&a, 2, bar + MIB(16), VMM_CACHE_WC, false, true));
    CHECK((vmm_kernel_pte(a.address + 2 * PAGE_SIZE) & (PTE_PCD | PTE_PWT)) == (PTE_PCD | PTE_PWT));
    vmm_iounmap(uc, PAGE_SIZE);
    uint32_t old = a.address;
    CHECK(!vmm_alias_release(&a) && !a.address && !a.pages && !a.next);
    CHECK(vmm_alias_release(&a) == -EINVAL && vmm_alias_release(&foreign) == -EINVAL);
    for (unsigned i = 0; i < 4; i++) CHECK(!vmm_kernel_pte(old + i * PAGE_SIZE));
    CHECK(!vmm_alias_reserve(&a, 3) && a.address == old);
    CHECK(!vmm_alias_release(&a) && !vmm_alias_release(&b) && !driver_aliases);
    CHECK(!vmm_direct_caching(MIB(41), 1, 0));
    vmm_cache_state(&after);
    CHECK(after.vmap_pages == before.vmap_pages);
    /* Exhaustion and a missing kernel page table fail before reservation. */
    memset(vmap_used, 0xff, sizeof(vmap_used));
    CHECK(vmm_alias_reserve(&a, 1) == -ENOMEM && !a.address);
    memset(vmap_used, 0, sizeof(vmap_used));
    uint32_t pde = kpd[VMAP_REGION >> 22]; kpd[VMAP_REGION >> 22] = 0;
    CHECK(vmm_alias_reserve(&a, 1) == -EFAULT && !a.address && !vmap_used[0]);
    kpd[VMAP_REGION >> 22] = pde;
    fbwc_base = fbwc_bytes = 0;
    g_cpu_pse = g_cpu_pge = false; mtrr_split = 0; test_ro_start = test_ro_end = 0;
    puts("native BO VMM aliases: lazy reservation, RAM/aperture cache types, guards, global revocation, release/reuse and refusal PASS");
}
int main(void)
{
    unsigned spawn_errors, index, total; uint32_t xor;
    boot_map_exhaustion();
    tlb_tests();
    cache_tests();
    ioremap_tests();
    movable_views();
    native_alias_tests();
    total = replay(false, &spawn_errors, &index, &xor);
    printf("f6-21b negative control (PDE without the accessed flag): after the two spawns shared_kernel_errors=%u first=%u xor=%03x; "
           "after the jitter buffer and a syscall touch %u\n", spawn_errors, index, xor, total);
    CHECK(spawn_errors == 1 && index == 775 && xor == PTE_A);   /* the QEMU record, exactly */
    CHECK(total == 3);
    total = replay(true, &spawn_errors, &index, &xor);
    CHECK(spawn_errors == 0 && total == 0);
    for (unsigned i = 768; i < 1023; i++) CHECK((kpd[i] & (PTE_P | PTE_W | PTE_A | PTE_U)) == (PTE_P | PTE_W | PTE_A));
    CHECK((kpd[1023] & ~0xFFFu) == vmm_kernel_pd() && !(kpd[1023] & PTE_U));
    if (failures) { printf("kernel_pde: %u/%u checks failed\n", failures, checks); return 1; }
    printf("f6-21b kernel PDEs: preset accessed flag keeps 768-1022 identical in every directory across runtime kernel "
           "allocations (probe spawn, 256 KiB jitter buffer, syscall under a process CR3); fx-tlb 4 MiB/global kernel "
           "pages, W^X, holes, MTRR split, user entries never global, PSE/PGE fallbacks; fx-gpuplat round 4 memory types "
           "(PAT encodings, a 4 MiB split in every directory with a global flush, WBINVD, vmap guard/reuse/no mixed "
           "alias); fx-r300 round 8 ioremap (WC by PAT or under the framebuffer MTRR, UC, the existing alias's type, RAM "
           "and write-back refused, guard page, freed and reused, shared with vmap); %u checks PASS\n", checks);
    return 0;
}
