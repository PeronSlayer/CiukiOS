/* Kernel page tables, direct map, MMIO and stack regions, user address
 * spaces (docs/design/boot-memory.md "Virtual layout").
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/mtrr.h>
#include <ciuki/task.h>
#include <ciuki/kmod.h>

extern char __text_start[], __rodata_end[];

#define DIRECT_LIMIT   0x30000000u          /* 768 MiB direct map */
#define STACK_REGION   0xF0000000u
#define STACK_SLOT     (PAGE_SIZE + KSTACK_SIZE) /* guard + usable pages */
#define STACK_SLOTS    1360u
#define MMIO_REGION    0xF8000000u
#define MMIO_END       0xFF800000u
#define LARGE_PAGE     0x400000u
#ifndef KERNEL_RO_START                     /* host fixtures place a synthetic image */
#define KERNEL_RO_START ((uint32_t)__text_start)
#define KERNEL_RO_END   ((uint32_t)__rodata_end)
#endif

_Static_assert(KSTACK_SIZE % PAGE_SIZE == 0, "kernel stack must contain whole pages");
_Static_assert(STACK_REGION + STACK_SLOTS * STACK_SLOT <= MMIO_REGION, "kernel stack region");

static uint32_t kpd_phys;
static uint32_t *kpd;                        /* via direct map */
static uint32_t mmio_next = MMIO_REGION;
static uint8_t stack_slot_used[STACK_SLOTS];
/* fx-tlb: PTE_G on every kernel leaf once CR4.PGE is on; never on a user
 * entry (docs/validation/fx-tlb.md, invalidation audit). */
static uint32_t kglobal;
static struct vmm_tlb tlb;
/* Only the PFN descriptor reservation is borrowed before the full RAM map.
 * 4.5 MiB at an arbitrary 4 MiB offset needs at most three page tables. */
static uint32_t descriptor_boot_pt[3][1024] __attribute__((aligned(4096)));
void vmm_bootstrap_ram(uint32_t phys, uint32_t bytes)
{
    uint32_t *pd=P2V(read_cr3());
    uint32_t first=phys>>22, last=(phys+bytes-1)>>22;
    for (uint32_t i=first;i<=last;i++) {
        uint32_t *pt=descriptor_boot_pt[i-first];
        for (uint32_t j=0;j<1024;j++) {
            uint32_t p=(i<<22)+(j<<12);
            pt[j]=p>=phys && p-phys<bytes ? p|PTE_P|PTE_W : 0;
        }
        pd[768+i]=V2P(pt)|PTE_P|PTE_W;
    }
    write_cr3(read_cr3());
}
uint32_t g_user_mappings;

static uint32_t *table_va(uint32_t phys) { return (uint32_t *)P2V(phys); }

static uint32_t *kpte_ptr(uint32_t va)
{
    uint32_t pde = kpd[va >> 22];
    if (!(pde & PTE_P) || (pde & PTE_PS))
        return 0;
    return &table_va(pde & ~0xFFFu)[(va >> 12) & 1023];
}

/* Kernel leaves only change here. A new translation over a not-present
 * entry needs no invalidation (Intel SDM Vol. 3A 4.10.4.3); every other
 * change is followed by INVLPG, which also drops a global entry (SDM
 * INVLPG). A 4 MiB page is never remapped after vmm_init; fx-gpuplat
 * round 4: vmm_direct_caching may split one into a page table of the
 * identical translation (in every directory, then a global TLB flush). */
static void kmap(uint32_t va, uint32_t phys, uint32_t flags)
{
    uint32_t *pte = kpte_ptr(va);
    if (!pte)
        panic("kmap: no kernel table for %08x", va);
    *pte = (phys & ~0xFFFu) | flags | PTE_P | kglobal;
}

static void kunmap(uint32_t va)
{
    if (kpd[va >> 22] & PTE_PS)
        panic("kunmap: %08x is in a 4 MiB page", va);
    uint32_t *pte = kpte_ptr(va);
    if (pte) {
        *pte = 0;
        invlpg(va);
    }
}

uint32_t vmm_kernel_pd(void) { return kpd_phys; }

/* fx-kmod KM6. Kernel PDEs 768-1022 point at page tables shared by every
 * address space and the kernel is uniprocessor: one PTE store plus one
 * INVLPG per page reaches every context (no shootdown). */
void vmm_kernel_protect(void *va, uint32_t pages, bool writable)
{
    uint32_t base = (uint32_t)(uintptr_t)va;
    if ((base & 0xFFFu) || !pages || pages > (KMOD_BAND_END - KMOD_BAND_START) / PAGE_SIZE)
        panic("vmm_kernel_protect: bad run %08x+%u", base, pages);
    for (uint32_t i = 0; i < pages; i++) {
        uint32_t v = base + i * PAGE_SIZE;
        if (v < KERNEL_VBASE || !kmod_band_contains(V2P(v)))
            panic("vmm_kernel_protect: %08x outside the module band", v);
        uint32_t *pte = kpte_ptr(v);
        if (!pte || !(*pte & PTE_P) || (*pte & ~0xFFFu) != V2P(v))
            panic("vmm_kernel_protect: %08x has no 4 KiB direct-map leaf", v);
        *pte = writable ? *pte | PTE_W : *pte & ~PTE_W;
        invlpg(v);
    }
}

bool vmm_kernel_page_readonly(uint32_t phys)
{
    if (!kpd || phys >= DIRECT_LIMIT) return false;
    uint32_t pte = vmm_kernel_pte(KERNEL_VBASE + phys);
    return (pte & PTE_P) && !(pte & PTE_W);
}

/* A 4 MiB page reads as the 4 KiB entry that would map the same byte, so
 * frame checks (ATA DMA, SMBIOS, NDIS residency) see one rule. */
uint32_t vmm_kernel_pte(uint32_t va)
{
    uint32_t pde = kpd[va >> 22];
    if ((pde & (PTE_P | PTE_PS)) == (PTE_P | PTE_PS))
        return ((pde & ~(LARGE_PAGE - 1)) | (va & (LARGE_PAGE - 1) & ~0xFFFu)) | (pde & 0x17Fu);
    uint32_t *p = kpte_ptr(va);
    return p ? *p : 0;
}

void vmm_tlb_state(struct vmm_tlb *out) { *out = tlb; }

/* fx-tlb: a 4 MiB direct-map page for the physical block at `b` only when
 * one PDE can carry exactly what the 4 KiB entries would: every byte is
 * E820 RAM and no other descriptor touches it (the 4 KiB map covers RAM
 * only); no framebuffer alias; not the first 16 MiB (mutable DMA cache
 * types, fixed MTRRs and the uncached A0000-FFFFF window);
 * one MTRR type (SDM Vol. 3A 12.11.9, Pentium III erratum E106); wholly
 * inside or wholly outside the read-only image (CR0.WP keeps W^X).
 * *flags gets PTE_W, or 0 for a read-only block. */
static bool direct_large(uint32_t b, uint64_t fb_start, uint64_t fb_end, uint32_t *flags)
{
    uint64_t e = (uint64_t)b + LARGE_PAGE, at = b;
    uint32_t ro = V2P(KERNEL_RO_START), ro_end = V2P(KERNEL_RO_END);
    /* DMA RAM needs mutable 4-KiB cache types (440MX erratum workaround).
     * Never split a shared kernel PDE after address spaces have cloned it. */
    if (!g_cpu_pse || b < 0x1000000u || e > DIRECT_LIMIT || (fb_end > fb_start && fb_start < e && fb_end > b))
        return false;
    /* fx-kmod KM6: module text in the band [16, 24 MiB) needs read-only
     * 4 KiB leaves; a 4 MiB page would keep a writable alias of it. */
    if (b < KMOD_BAND_END && e > KMOD_BAND_START)
        return false;
    *flags = PTE_W;
    if (KERNEL_RO_START < KERNEL_RO_END && b < ro_end && e > ro) {
        if (b < ro || e > ro_end) return false;
        *flags = 0;
    }
    for (uint32_t i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *x = &g_boot.e820[i];
        if (x->type != CBI_E820_RAM && x->length && x->base < e && x->base + x->length > b) return false;
    }
    for (bool grew = true; at < e && grew;) {
        grew = false;
        for (uint32_t i = 0; i < g_boot.e820_count; i++) {
            const struct ciuki_e820 *x = &g_boot.e820[i];
            if (x->type == CBI_E820_RAM && x->base <= at && x->length > at - x->base) { at = x->base + x->length; grew = true; }
        }
    }
    return at >= e && mtrr_range_uniform(b, LARGE_PAGE);
}

bool vmm_cache_alias_ok(uint32_t physical,uint32_t bytes,uint32_t flags)
{
    if (!bytes || (physical&4095) || (bytes&4095) || bytes-1>UINT32_MAX-physical) return false;
    uint64_t end=(uint64_t)physical+bytes;
    for (unsigned i=768;i<1024;i++) if (kpd[i]&PTE_P) {
        if (kpd[i]&PTE_PS) {                 /* fx-tlb: one 4 MiB direct-map page */
            uint64_t frame=kpd[i]&~0x3FFFFFu;
            if (frame<end && frame+0x400000u>physical &&
                (kpd[i]&(PTE_PCD|PTE_PWT))!=(flags&(PTE_PCD|PTE_PWT))) return false;
            continue;
        }
        uint32_t *pt=table_va(kpd[i]&~4095u);
        for (unsigned j=0;j<1024;j++) {
            uint32_t p=pt[j], frame=p&~4095u;
            if ((p&PTE_P) && frame>=physical && frame<end &&
                (p&(PTE_PCD|PTE_PWT))!=(flags&(PTE_PCD|PTE_PWT))) return false;
            if (!((j+1)&15)) kpreempt_point();
        }
    }
    return true;
}

int vmm_dma_uncached(uint32_t physical, unsigned pages, bool uncached)
{
    if (!pages || pages > 32 || physical < 0x100000u || (physical & 4095) ||
        physical >= 0x1000000u || pages > (0x1000000u - physical) / PAGE_SIZE) return -EINVAL;
    uint32_t a,b,c,d;
    cpuid(1,&a,&b,&c,&d);
    if (d & (1u<<16)) {
        if (!(d & (1u<<5))) return -EINVAL;
        uint64_t pat=rdmsr(0x277);
        if ((pat & 255)!=6 || ((pat>>24)&255)!=0) return -EINVAL;
    }
    uint32_t end = physical + pages * PAGE_SIZE;
    /* Validate every target and every kernel alias before the first mutation.
     * DMA ownership excludes user mappings; callers hold their device lock. */
    for (uint32_t p = physical; p < end; p += PAGE_SIZE) {
        uint32_t *pte = kpte_ptr(KERNEL_VBASE + p);
        if (!pte || (*pte & (~4095u | PTE_P | PTE_W | PTE_U | 0x80u)) != (p | PTE_P | PTE_W)) return -EINVAL;
    }
    for (unsigned i = 768; i < 1023; i++) if (kpd[i] & PTE_P) {
        if (kpd[i] & PTE_PS) {
            uint32_t p = kpd[i] & ~(LARGE_PAGE - 1);
            if (p < end && (uint64_t)p + LARGE_PAGE > physical) return -EINVAL;
            continue;
        }
        uint32_t *pt = table_va(kpd[i] & ~4095u);
        for (unsigned j = 0; j < 1024; j++) {
            uint32_t p = pt[j] & ~4095u, va = (i << 22) | (j << 12);
            if ((pt[j] & PTE_P) && p >= physical && p < end && va != KERNEL_VBASE + p) return -EINVAL;
        }
        kpreempt_point();
    }
    /* UP kernel: caller's private DMA allocation cannot acquire another
     * alias while this finite cache/TLB transition excludes interrupts. */
    uint32_t irq = irq_save(), cr0 = read_cr0();
    write_cr0((cr0 | CR0_CD) & ~CR0_NW);
    wbinvd();
    for (uint32_t p = physical; p < end; p += PAGE_SIZE) {
        uint32_t *pte = kpte_ptr(KERNEL_VBASE + p);
        *pte = (*pte & ~(PTE_PCD | PTE_PWT)) | (uncached ? PTE_PCD | PTE_PWT : 0);
        invlpg(KERNEL_VBASE + p);
    }
    wbinvd();
    write_cr0(cr0);
    irq_restore(irq);
    return 0;
}

void vmm_init(void)
{
    /* Tables must be reachable through the boot map (0-16 MiB). */
    kpd_phys = pmm_alloc_zone(ZONE_DMA);
    if (!kpd_phys)
        panic("vmm: 16 MiB boot-map DMA exhausted for kernel directory; free DMA=%u pages", pmm_zone_free(ZONE_DMA));
    mm_claim(kpd_phys, 1, MM_TABLE);
    kpd = table_va(kpd_phys);
    memset(kpd, 0, PAGE_SIZE);
    uint64_t fb_start = 0, fb_end = 0;
    if (g_boot.fb_phys && !(g_boot.flags & CBI_F_TEXT_MODE)) {
        fb_start = g_boot.fb_phys;
        fb_end = fb_start + (uint64_t)g_boot.fb_pitch * g_boot.fb_height;
    }
    /* fx-tlb: CR4.PGE makes every kernel leaf global: a CR3 load (task
     * switch) keeps the kernel's translations (SDM Vol. 3A 4.10.2.4,
     * 4.10.4.1). Kernel leaves change only in kmap/kunmap and the MTRR
     * sequence, which toggles PGE (mtrr.c program_wc). */
    kglobal = g_cpu_pge ? PTE_G : 0;
    tlb = (struct vmm_tlb){ .pse = false, .pge = g_cpu_pge };
    /* Every address space copies PDEs 768-1022 at creation (as_create), and
     * they never change afterwards. The CPU sets the accessed flag of a PDE
     * in the directory it walks (Intel SDM Vol. 3A 4.8; the dirty flag only
     * in leaf entries), so a first kernel touch of a 4 MiB region would set
     * it in one copy only. Preset it, as Linux's _KERNPG_TABLE does: kernel
     * PDEs then stay identical in every directory (f6-21b). A 4 MiB page
     * is its own leaf: the CPU sets A and D in the PDE of the directory it
     * walks, so both are preset (Linux __PAGE_KERNEL has both). */
    for (unsigned i = 768; i < 1023; i++) {
        uint32_t flags, b = (i - 768) << 22;
        if (direct_large(b, fb_start, fb_end, &flags)) {
            kpd[i] = b | flags | PTE_P | PTE_A | PTE_D | PTE_PS | kglobal;
            tlb.large++; tlb.large_ro += !flags;
            continue;
        }
        uint32_t pt = pmm_alloc_zone(ZONE_DMA);
        if (!pt)
            panic("vmm: 16 MiB boot-map DMA exhausted for kernel table %u; free DMA=%u pages", i, pmm_zone_free(ZONE_DMA));
        mm_claim(pt, 1, MM_TABLE);
        memset(table_va(pt), 0, PAGE_SIZE);
        kpd[i] = pt | PTE_P | PTE_W | PTE_A;
        tlb.tables++;
    }
    kpd[1023] = kpd_phys | PTE_P | PTE_W;   /* recursive window */

    /* First MiB: RAM below A0000, uncached VGA/ROM window above. */
    for (uint32_t p = 0; p < 0x100000u; p += PAGE_SIZE)
        kmap(KERNEL_VBASE + p, p, PTE_W | (p >= 0xA0000u ? (PTE_PCD | PTE_PWT) : 0));

    /* Direct map of RAM descriptors; 4 MiB pages already cover their blocks. */
    for (uint32_t i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (e->type != CBI_E820_RAM)
            continue;
        uint64_t s = (e->base + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
        uint64_t t = (e->base + e->length) & ~(uint64_t)(PAGE_SIZE - 1);
        if (s < 0x100000u)
            s = 0x100000u;
        if (t > DIRECT_LIMIT)
            t = DIRECT_LIMIT;
        for (uint64_t p = s; p < t; p += PAGE_SIZE) {
            if (kpd[768 + (uint32_t)(p >> 22)] & PTE_PS) { p |= LARGE_PAGE - PAGE_SIZE; continue; }
            /* Never alias the framebuffer with a cacheable mapping. */
            if (fb_end > fb_start && p + PAGE_SIZE > fb_start && p < fb_end)
                continue;
            kmap(KERNEL_VBASE + (uint32_t)p, (uint32_t)p, PTE_W);
        }
    }
    /* Kernel text and read-only data are read-only (CR0.WP is set). */
    for (uint32_t va = KERNEL_RO_START; va < KERNEL_RO_END; va += PAGE_SIZE)
        if (!(kpd[va >> 22] & PTE_PS)) kmap(va, V2P(va), 0);

    /* CR4.PSE before the directory holding 4 MiB entries is loaded; PGE
     * after paging is on (SDM Vol. 3A 2.5: "paging must be enabled ...
     * before the PGE flag is set"). Neither write runs without CPUID's bit
     * (i586 parts without PGE, or without PSE, keep 4 KiB entries); the
     * CR3 load and the PGE change flush the boot map's translations. */
    if (tlb.large) { write_cr4(read_cr4() | CR4_PSE); tlb.pse = true; }
    write_cr3(kpd_phys);
    if (kglobal) write_cr4(read_cr4() | CR4_PGE);
}

static void *map_physical(uint32_t phys, uint32_t bytes, uint32_t flags)
{
    uint32_t off = phys & 0xFFFu;
    uint64_t span64 = ((uint64_t)bytes + off + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    /* The mapping plus its unmapped guard page must stay inside the region. */
    if (!bytes || (uint64_t)phys + bytes > 0x100000000ull || mmio_next >= MMIO_END ||
        span64 + PAGE_SIZE > MMIO_END - mmio_next)
        return 0;
    uint32_t span = (uint32_t)span64;
    uint32_t va = mmio_next;
    /* Reserve the private window before yielding so another mapper cannot
     * borrow it. The caller publishes the device pointer only on return.
     * 128 completed PTE updates * 1 us =128 us per preparation slice. */
    mmio_next += span + PAGE_SIZE;
    for (uint32_t i = 0; i < span; i += PAGE_SIZE) {
        kmap(va + i, (phys & ~0xFFFu) + i, flags);
        if (!((i / PAGE_SIZE + 1) & 127u)) kpreempt_point();
    }
    return (void *)(uintptr_t)(va + off);
}

void *vmm_map_mmio(uint32_t phys, uint32_t bytes, bool uncached)
{ return map_physical(phys, bytes, PTE_W | (uncached ? (PTE_PCD | PTE_PWT) : 0)); }

const void *vmm_map_physical_ro(uint32_t phys, uint32_t bytes)
{ return map_physical(phys, bytes, 0); }

void *vmm_map_framebuffer(uint32_t phys, uint32_t bytes)
{
    uint64_t span = ((uint64_t)bytes + (phys & 0xFFFu) + PAGE_SIZE - 1) &
                    ~(uint64_t)(PAGE_SIZE - 1);
    /* Check capacity before changing cache policy. This path runs first from
     * the early console; the direct map excludes the LFB, so no alias exists. */
    if (!bytes || (g_boot.flags & CBI_F_TEXT_MODE) || !phys || phys != g_boot.fb_phys ||
        (uint64_t)g_boot.fb_pitch * g_boot.fb_height != bytes ||
        (uint64_t)phys + bytes > 0x100000000ull || mmio_next >= MMIO_END ||
        span + PAGE_SIZE > MMIO_END - mmio_next) return 0;
    bool wc = mtrr_framebuffer_enable(phys, bytes);
    /* PCD=PWT=PAT=0: verified PAT[0]=WB, combined with MTRR WC gives WC.
     * Failure keeps PCD=PWT=1 (PAT[3]=UC). No PAT MSR is rewritten. */
    return vmm_map_mmio(phys, bytes, !wc);
}

/* fx-xddxinteg round 4 (docs/design/kernel-modules.md KM10.5, "unloading
 * returns memory"): windows a loadable module gave back. A later reservation
 * of the same span takes one again, so a driver that reserves its windows
 * once per load (CIRRUS.CKM) does not grow the region on every reload. The
 * window that ends at the bump pointer returns to it instead. A full table
 * keeps the window reserved, as every reservation was before. */
#define MMIO_RELEASED_MAX 32u
static struct { uint32_t va, span; } mmio_released[MMIO_RELEASED_MAX];
static unsigned mmio_released_count;

void *vmm_reserve_mmio(uint32_t capacity)
{
    uint64_t span = ((uint64_t)capacity + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (!capacity) return 0;
    for (unsigned i = 0; i < mmio_released_count; i++)
        if (mmio_released[i].span == span) {
            uint32_t va = mmio_released[i].va;
            mmio_released[i] = mmio_released[--mmio_released_count];
            return (void *)(uintptr_t)va;
        }
    if (mmio_next >= MMIO_END || span + PAGE_SIZE > MMIO_END - mmio_next) return 0;
    uint32_t va = mmio_next;
    mmio_next += (uint32_t)span + PAGE_SIZE;
    return (void *)(uintptr_t)va;
}

void vmm_release_mmio(void *window, uint32_t capacity)
{
    uint32_t va = (uint32_t)(uintptr_t)window;
    uint64_t span = ((uint64_t)capacity + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (!window || !capacity || va < MMIO_REGION || (va & (PAGE_SIZE - 1)) ||
        (uint64_t)va + span + PAGE_SIZE > mmio_next) return;
    for (unsigned i = 0; i < mmio_released_count; i++)
        if (va < mmio_released[i].va + mmio_released[i].span + PAGE_SIZE &&
            mmio_released[i].va < va + span + PAGE_SIZE) return;   /* released twice: keep the first */
    vmm_revoke_mmio(window, (uint32_t)span);
    if ((uint64_t)va + span + PAGE_SIZE == mmio_next) { mmio_next = va; return; }
    if (mmio_released_count < MMIO_RELEASED_MAX) {
        mmio_released[mmio_released_count].va = va;
        mmio_released[mmio_released_count].span = (uint32_t)span;
        mmio_released_count++;
    }
}

void vmm_revoke_mmio(void *mapped, uint32_t bytes)
{
    uint32_t va = (uint32_t)(uintptr_t)mapped, start = PAGE_ALIGN_DOWN(va);
    uint64_t end = ((uint64_t)va + bytes + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (!bytes || start < MMIO_REGION || end > MMIO_END) return;
    for (uint32_t p = start; p < end; p += PAGE_SIZE) kunmap(p);
}

static void *replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes, bool framebuffer)
{
    uint32_t va = (uint32_t)(uintptr_t)window, off = phys & (PAGE_SIZE - 1);
    uint64_t span = ((uint64_t)bytes + off + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (!bytes || span > capacity || va < MMIO_REGION || (va & (PAGE_SIZE - 1)) ||
        (uint64_t)va + capacity > MMIO_END || (uint64_t)phys + bytes > 0x100000000ull) return 0;
    vmm_revoke_mmio(window, capacity);
    bool wc = framebuffer && mtrr_framebuffer_reconfigure(phys, bytes);
    for (uint32_t i = 0; i < span; i += PAGE_SIZE) {
        kmap(va + i, PAGE_ALIGN_DOWN(phys) + i, PTE_W | (wc ? 0 : PTE_PCD | PTE_PWT));
        invlpg(va + i);
    }
    return (void *)(uintptr_t)(va + off);
}

void *vmm_replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{ return replace_mmio(window, capacity, phys, bytes, false); }

int vmm_replace_frames(void *window, uint32_t capacity, const uint32_t *frames,
                       uint32_t count, uint32_t cache)
{
    uint32_t va = (uint32_t)(uintptr_t)window;
    if (!window || !frames || !count || (capacity & (PAGE_SIZE - 1)) ||
        (uint64_t)count * PAGE_SIZE != capacity || va < MMIO_REGION ||
        (va & (PAGE_SIZE - 1)) || (uint64_t)va + capacity > mmio_next ||
        (cache & ~(PTE_PCD | PTE_PWT))) return -EINVAL;
    /* Preflight tables as well: this entry never reaches kmap's panic. */
    for (uint32_t i = 0; i < count; i++)
        if ((frames[i] & (PAGE_SIZE - 1)) || !kpte_ptr(va + i * PAGE_SIZE)) return -EINVAL;
    for (uint32_t i = 0; i < count;) {
        uint32_t end = i + 1;
        while (end < count && (uint64_t)frames[end - 1] + PAGE_SIZE == frames[end]) end++;
        if (!vmm_cache_alias_ok(frames[i], (end - i) * PAGE_SIZE, cache)) return -EINVAL;
        i = end;
    }
    for (uint32_t i = 0; i < count; i++) {
        *kpte_ptr(va + i * PAGE_SIZE) = frames[i] | PTE_P | PTE_W | kglobal | cache;
        invlpg(va + i * PAGE_SIZE);
    }
    return 0;
}

void *vmm_replace_framebuffer(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{ return replace_mmio(window, capacity, phys, bytes, true); }

/* fx-animfluid round 4: a second kernel alias of video memory the framebuffer
 * MTRR already makes write-combined (Linux ioremap_wc inside an
 * arch_phys_wc_add range; Windows MmMapIoSpaceEx PAGE_WRITECOMBINE). The pages
 * use PAT index 0 (verified WB), so MTRR WC applies (Intel SDM Vol. 3A
 * Table 12-7); no MSR is touched. Refused (0, nothing mapped) unless every
 * page of the range is inside the programmed WC range: an uncached alias
 * would be no faster than the engine's host-data path it replaces. The
 * pointer returned addresses `phys` (the window maps from its page start). */
void *vmm_alias_write_combined(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    uint32_t va = (uint32_t)(uintptr_t)window, off = phys & (PAGE_SIZE - 1);
    uint64_t span = ((uint64_t)bytes + off + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (!bytes || span > capacity || span > UINT32_MAX || va < MMIO_REGION || (va & (PAGE_SIZE - 1)) ||
        (uint64_t)va + capacity > MMIO_END || (uint64_t)PAGE_ALIGN_DOWN(phys) + span > 0x100000000ull ||
        !mtrr_framebuffer_covers(PAGE_ALIGN_DOWN(phys), (uint32_t)span)) return 0;
    vmm_revoke_mmio(window, capacity);
    for (uint32_t i = 0; i < span; i += PAGE_SIZE) {
        kmap(va + i, PAGE_ALIGN_DOWN(phys) + i, PTE_W);
        invlpg(va + i);
        if (!((i / PAGE_SIZE + 1) & 127u)) kpreempt_point();
    }
    return (void *)(uintptr_t)(va + off);
}

/* fx-bciwc (owner decision 2026-12-06, docs/validation/fx-bciwc.md): a
 * second, write-combining kernel alias of device memory whose first mapping
 * stays uncached (the S3 Savage BCI command window inside the register
 * BAR). Unlike vmm_ioremap this deliberately creates a mixed alias, UC and
 * WC of the same frames: neither is cacheable, so the hazard Intel names for
 * aliases with different types (SDM Vol. 3A 12.12.4: "a WC page must never
 * be aliased to a cacheable page because WC writes may not check the
 * processor caches") does not arise, and the caller orders the two views
 * itself (s3savage/bci_wc.h). Never RAM: a frame of the direct map is
 * refused. The type, in this order:
 *   VMM_DEVICE_WC_PAT   PTE PWT, once PAT index 1 is write-combining
 *                       (mtrr_pat_write_combining; SDM Table 12-7: PAT WC is
 *                       WC under every MTRR type), except on the CPUs whose
 *                       PAT erratum may turn WC under an MTRR UC range into
 *                       UC (round 2: mtrr_pat_wc_erratum, Linux v6.1
 *                       intel.c 309-319; Pentium Pro to Core Duo);
 *   VMM_DEVICE_WC_MTRR  a WC variable MTRR over exactly [phys, phys+bytes)
 *                       (mtrr_device_write_combining: a power of two,
 *                       aligned, one device a boot) and a UC- PTE (PCD) under
 *                       it; the first mapping's PCD|PWT stays UC under that
 *                       MTRR (Table 12-6 without PAT, PAT index 3 with it).
 * NULL, nothing mapped and *method = VMM_DEVICE_WC_NONE otherwise. The
 * pointer addresses `phys`. Thread context. */
void *vmm_alias_device_wc(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes, int *method)
{
    uint32_t va = (uint32_t)(uintptr_t)window;
    int ignored;
    if (!method) method = &ignored;
    *method = VMM_DEVICE_WC_NONE;
    if (!bytes || (bytes & (bytes - 1)) || bytes < PAGE_SIZE || (phys & (bytes - 1)) || bytes > capacity ||
        va < MMIO_REGION || (va & (PAGE_SIZE - 1)) || (uint64_t)va + capacity > MMIO_END ||
        (uint64_t)phys + bytes > 0x100000000ull) return 0;
    for (uint32_t i = 0; i < bytes; i += PAGE_SIZE)
        if (phys + i < DIRECT_LIMIT && (vmm_kernel_pte(KERNEL_VBASE + phys + i) & PTE_P)) return 0;
    uint32_t pte;
    /* fx-bciwc round 2 (review F2): not PAT on the erratum parts, as Linux
     * (mtrr.c mtrr_pat_wc_erratum): the WC MTRR, or nothing. fx-patwc:
     * mtrr_pat_write_combining refuses those parts itself; the explicit
     * test stays so this alias never depends on that order. */
    if (!mtrr_pat_wc_erratum() && mtrr_pat_write_combining()) { pte = PTE_PWT; *method = VMM_DEVICE_WC_PAT; }
    else if (mtrr_device_write_combining(phys, bytes, 0)) { pte = PTE_PCD; *method = VMM_DEVICE_WC_MTRR; }
    else return 0;
    vmm_revoke_mmio(window, capacity);
    for (uint32_t i = 0; i < bytes; i += PAGE_SIZE) {
        kmap(va + i, phys + i, PTE_W | pte);
        invlpg(va + i);
    }
    return window;
}

void *kstack_alloc(void)
{
    for (unsigned s = 0; s < STACK_SLOTS; s++) {
        if (stack_slot_used[s])
            continue;
        uint32_t base = STACK_REGION + s * STACK_SLOT;
        uint32_t pages[KSTACK_SIZE / PAGE_SIZE];
        for (unsigned i = 0; i < ARRAY_SIZE(pages); i++) {
            pages[i] = pmm_alloc();
            mm_claim(pages[i], 1, MM_STACK);
            if (!pages[i]) {
                while (i) mm_free(pages[--i], MM_STACK);
                return 0;
            }
        }
        stack_slot_used[s] = 1;
        kunmap(base);                         /* guard page stays unmapped */
        for (unsigned i = 0; i < ARRAY_SIZE(pages); i++) {
            uint32_t va = base + (i + 1) * PAGE_SIZE;
            kmap(va, pages[i], PTE_W);
            invlpg(va);
        }
        return (void *)(uintptr_t)(base + PAGE_SIZE);
    }
    return 0;
}

uint32_t kstack_guard_va(void *base) { return (uint32_t)(uintptr_t)base - PAGE_SIZE; }

void kstack_free(void *base)
{
    uint32_t b = (uint32_t)(uintptr_t)base - PAGE_SIZE;
    unsigned s = (b - STACK_REGION) / STACK_SLOT;
    if (b < STACK_REGION || s >= STACK_SLOTS || !stack_slot_used[s])
        panic("kstack_free: bad stack %p", base);
    for (unsigned i = 1; i <= KSTACK_SIZE / PAGE_SIZE; i++) {
        uint32_t pte = vmm_kernel_pte(b + i * PAGE_SIZE);
        kunmap(b + i * PAGE_SIZE);
        mm_free(pte & ~0xFFFu, MM_STACK);
    }
    stack_slot_used[s] = 0;
}

/* Global alias sampling is incremental even for sparse spaces. The cursor
 * is repaired before teardown can free an address-space owner. No user PTEs
 * are global and no user PDE is a 4 MiB page (vmm_sample_step stops the
 * kernel on either), so inactive spaces flush on their next CR3 load, also
 * with CR4.PGE (UP kernel). */
#define CIUKI_VMM_SAMPLER 1
static struct aspace *sample_spaces, *sample_space;
static uint32_t sample_va;
void vmm_sample_reset(void)
{
    uint32_t f=irq_save(); sample_space=sample_spaces; sample_va=0; irq_restore(f);
}
void vmm_sample_register(struct aspace *as)
{
    uint32_t f=irq_save();
    as->sample_next=sample_spaces; as->sample_prev=0;
    if (sample_spaces) sample_spaces->sample_prev=as;
    sample_spaces=as; irq_restore(f);
}
void vmm_sample_unregister(struct aspace *as)
{
    uint32_t f=irq_save();
    if (sample_space==as) { sample_space=as->sample_next; sample_va=0; }
    if (as->sample_prev) as->sample_prev->sample_next=as->sample_next;
    else if (sample_spaces==as) sample_spaces=as->sample_next;
    if (as->sample_next) as->sample_next->sample_prev=as->sample_prev;
    as->sample_prev=as->sample_next=0;
    irq_restore(f);
}
/* ---- fx-gpuplat round 4: caching of RAM pages and page-list views ---------
 * docs/design/gpu-platform-complete.md 13.1. Three services for the shared
 * Linux DRM layer's page service (its set_pages_array_* and vmap):
 *
 * vmm_cache_pte: the PTE bits of a memory type. WB is 0 and UC is PCD|PWT
 * (PAT indices 0 and 3 as at power-on); WC is PWT alone once mtrr.c has
 * made PAT index 1 write-combining (never on the PAT-erratum CPUs since
 * fx-patwc: mtrr_pat_write_combining), else PCD alone (UC-), the encoding
 * Linux v6.1.100 uses for WC without PAT (arch/x86/mm/init.c 54-61).
 *
 * vmm_direct_caching: the memory type of RAM pages in the direct map, so
 * every alias of a page has one type (Intel SDM Vol. 3A 12.12.4: mapping
 * one page with different memory types is unsupported; vmm_cache_alias_ok
 * refuses such aliases). Linux changes the same entries with change_page_
 * attr (arch/x86/mm/pat/set_memory.c): a 4 MiB direct-map page that holds
 * one of the pages is first split into a page table carrying the identical
 * translation and attributes, the new directory entry is written into the
 * kernel directory and into every address space's copy of it (CONFIG_X86_32
 * __set_pmd_pte 803-825 walks pgd_list; here the registry of as_create),
 * and every TLB entry is flushed, globals too, before any attribute
 * changes (the TLB application note quoted at set_memory.c 1125-1144: a
 * 4 KiB and a 4 MiB translation of one address must never coexist with
 * different attributes). Then each 4 KiB entry gets its type and INVLPG;
 * a change to a non-WB type writes the caches back with WBINVD (cpa_flush
 * 363-373 without CLFLUSH: cpa_flush_all; the baseline Pentium III has no
 * CLFLUSH). A split page is never merged back (as Linux). Pages outside the
 * direct map have no alias to change. The kernel image's read-only pages
 * are refused (-EINVAL).
 *
 * vmm_vmap/vmm_vunmap: one kernel mapping of a list of RAM pages (mm/
 * vmalloc.c vmap) in a 64 MiB region of its own between the stacks and the
 * MMIO windows, each mapping followed by an unmapped guard page, never
 * executable code (no NX without PAE, Intel SDM Vol. 3A 4.3: nothing ever
 * jumps there, decision D6). Every page must be in the direct map with
 * exactly the requested type (no mixed alias): callers set the type with
 * vmm_direct_caching first, as ttm_pool does with set_pages_array_wc. */
#define VMAP_REGION 0xF3000000u
#define VMAP_END    0xF7000000u
#define VMAP_PAGES  ((VMAP_END - VMAP_REGION) / PAGE_SIZE)
_Static_assert(STACK_REGION + STACK_SLOTS * STACK_SLOT <= VMAP_REGION && VMAP_END <= MMIO_REGION, "vmap region");
static uint32_t vmap_used[VMAP_PAGES / 32];
static struct vmm_cache_stats cache_stats;

uint32_t vmm_cache_pte(int mode)
{
    if (mode == VMM_CACHE_UC) return PTE_PCD | PTE_PWT;
    if (mode == VMM_CACHE_WC) return mtrr_pat_write_combining() ? PTE_PWT : PTE_PCD;
    return 0;
}

void vmm_cache_state(struct vmm_cache_stats *out) { uint32_t f = irq_save(); *out = cache_stats; irq_restore(f); }

/* Every directory: the kernel's and each address space's copy (UP, IRQs off). */
static void set_kernel_pde(unsigned i, uint32_t value)
{
    kpd[i] = value;
    for (struct aspace *as = sample_spaces; as; as = as->sample_next)
        table_va(as->pd_phys)[i] = value;
}
static void flush_all_tlb(void)
{
    uint32_t cr4 = read_cr4();
    if (cr4 & CR4_PGE) { write_cr4(cr4 & ~CR4_PGE); write_cr3(read_cr3()); write_cr4(cr4); }
    else write_cr3(read_cr3());
}
static int split_large(unsigned i)
{
    uint32_t pde = kpd[i];
    if (!(pde & PTE_W)) return -EINVAL;                 /* the read-only kernel image */
    uint32_t pt = pmm_alloc();
    if (!pt) return -ENOMEM;
    mm_claim(pt, 1, MM_TABLE);
    uint32_t *t = table_va(pt), base = pde & ~(LARGE_PAGE - 1);
    for (uint32_t j = 0; j < 1024; j++)
        t[j] = (base + j * PAGE_SIZE) | (pde & (PTE_W | PTE_PCD | PTE_PWT)) | PTE_P | PTE_A | PTE_D | kglobal;
    set_kernel_pde(i, pt | PTE_P | PTE_W | PTE_A);
    flush_all_tlb();
    tlb.large--; tlb.tables++; cache_stats.splits++;
    return 0;
}

int vmm_direct_caching(uint32_t phys, uint32_t pages, uint32_t cache)
{
    if (!pages || (phys & (PAGE_SIZE - 1)) || (cache & ~(PTE_PCD | PTE_PWT)) || pages > (DIRECT_LIMIT >> 12) ||
        phys > DIRECT_LIMIT - pages * PAGE_SIZE) return -EINVAL;
    uint32_t flags = irq_save();
    int err = 0;
    for (uint32_t k = 0; k < pages && !err; k++) {
        uint32_t va = KERNEL_VBASE + phys + k * PAGE_SIZE;
        if ((kpd[va >> 22] & (PTE_P | PTE_PS)) == (PTE_P | PTE_PS)) err = split_large(va >> 22);
    }
    uint32_t changed = 0;
    for (uint32_t k = 0; k < pages && !err; k++) {
        uint32_t va = KERNEL_VBASE + phys + k * PAGE_SIZE;
        uint32_t *pte = kpte_ptr(va);
        if (!pte || !(*pte & PTE_P)) continue;           /* no direct-map alias (a hole) */
        if (!(*pte & PTE_W)) { err = -EINVAL; break; }
        if ((*pte & (PTE_PCD | PTE_PWT)) == cache) continue;
        *pte = (*pte & ~(PTE_PCD | PTE_PWT)) | cache;
        invlpg(va);
        changed++;
    }
    if (changed && cache) wbinvd();
    cache_stats.changed_pages += changed;
    irq_restore(flags);
    return err;
}

void *vmm_vmap(const uint32_t *frames, uint32_t count, uint32_t cache)
{
    bool ok = frames && count && count < VMAP_PAGES && !(cache & ~(PTE_PCD | PTE_PWT));
    for (uint32_t k = 0; ok && k < count; k++) {
        uint32_t f = frames[k], pte = (f & (PAGE_SIZE - 1)) || f >= DIRECT_LIMIT ? 0 : vmm_kernel_pte(KERNEL_VBASE + f);
        ok = (pte & PTE_P) && (pte & ~0xFFFu) == f && (pte & (PTE_PCD | PTE_PWT)) == cache;
    }
    if (!ok) { cache_stats.vmap_refused++; return 0; }
    uint32_t flags = irq_save(), first = VMAP_PAGES, run = 0, need = count + 1;   /* + the guard page */
    for (uint32_t p = 0; p < VMAP_PAGES; p++) {
        if (vmap_used[p >> 5] & (1u << (p & 31))) { run = 0; continue; }
        if (++run == need) { first = p + 1 - need; break; }
    }
    if (first == VMAP_PAGES) { irq_restore(flags); cache_stats.vmap_refused++; return 0; }
    for (uint32_t p = first; p < first + need; p++) vmap_used[p >> 5] |= 1u << (p & 31);
    cache_stats.vmap_pages += count;
    irq_restore(flags);
    uint32_t va = VMAP_REGION + first * PAGE_SIZE;
    /* A new translation over a not-present entry needs no invalidation
     * (SDM Vol. 3A 4.10.4.3); vunmap invalidated the previous one. */
    for (uint32_t k = 0; k < count; k++) kmap(va + k * PAGE_SIZE, frames[k], PTE_W | cache);
    return (void *)(uintptr_t)va;
}

void vmm_vunmap(void *mapping, uint32_t count)
{
    uint32_t va = (uint32_t)(uintptr_t)mapping;
    if (!count || va < VMAP_REGION || (va & (PAGE_SIZE - 1)) || count >= VMAP_PAGES ||
        (va - VMAP_REGION) / PAGE_SIZE + count + 1 > VMAP_PAGES) return;
    for (uint32_t k = 0; k < count; k++) kunmap(va + k * PAGE_SIZE);
    uint32_t first = (va - VMAP_REGION) / PAGE_SIZE, flags = irq_save();
    for (uint32_t p = first; p < first + count + 1; p++) vmap_used[p >> 5] &= ~(1u << (p & 31));
    cache_stats.vmap_pages -= count;
    irq_restore(flags);
}

/* Lazy aliases share the existing vmap arena. Membership is checked before
 * dereferencing a caller record; only this list may release its reservations.
 * The display service serializes a fault with every backing/cache change. */
static struct vmm_alias *driver_aliases;
/* Same memory-type selection as ioremap: keep any existing alias's type,
 * with the framebuffer MTRR's WC view preferred and UC as the safe fallback.
 * Thread context: the established alias walk may yield. */
static bool io_alias_cache(uint32_t phys, uint32_t bytes, int mode, uint32_t *cache)
{
    uint32_t candidates[3], n = 0;
    if (mode == VMM_CACHE_WC) {
        if (mtrr_framebuffer_covers(phys, bytes)) candidates[n++] = 0;
        candidates[n++] = vmm_cache_pte(VMM_CACHE_WC);
    }
    candidates[n++] = PTE_PCD | PTE_PWT;
    for (uint32_t c = 0; c < n; c++)
        if (vmm_cache_alias_ok(phys, bytes, candidates[c])) { *cache = candidates[c]; return true; }
    return false;
}
static bool alias_live(const struct vmm_alias *view)
{
    for (const struct vmm_alias *a = driver_aliases; a; a = a->next)
        if (a == view) return true;
    return false;
}
int vmm_alias_reserve(struct vmm_alias *view, uint32_t pages)
{
    if (!view || !pages || pages >= VMAP_PAGES) return -EINVAL;
    uint32_t flags = irq_save();
    if (alias_live(view) || view->address || view->pages || view->next) {
        irq_restore(flags); return -EBUSY;
    }
    uint32_t first = VMAP_PAGES, run = 0, need = pages + 1;
    for (uint32_t p = 0; p < VMAP_PAGES; p++) {
        if (vmap_used[p >> 5] & (1u << (p & 31))) { run = 0; continue; }
        if (++run == need) { first = p + 1 - need; break; }
    }
    if (first == VMAP_PAGES) { irq_restore(flags); return -ENOMEM; }
    uint32_t va = VMAP_REGION + first * PAGE_SIZE;
    /* No new panic path, including an uninitialized/large-page directory. */
    for (uint32_t p = 0; p < need; p++) {
        uint32_t *pte = kpte_ptr(va + p * PAGE_SIZE);
        if (!pte || (*pte & PTE_P)) { irq_restore(flags); return -EFAULT; }
    }
    for (uint32_t p = first; p < first + need; p++) vmap_used[p >> 5] |= 1u << (p & 31);
    *view = (struct vmm_alias){ .next = driver_aliases, .address = va, .pages = pages };
    driver_aliases = view;
    cache_stats.vmap_pages += pages;
    irq_restore(flags);
    return 0;
}
int vmm_alias_insert(struct vmm_alias *view, uint32_t index, uint32_t frame,
                     int caching, bool ram, bool writable)
{
    if ((frame & (PAGE_SIZE - 1)) || caching < VMM_CACHE_WB || caching > VMM_CACHE_UC) return -EINVAL;
    uint32_t flags = irq_save();
    if (!alias_live(view) || index >= view->pages) { irq_restore(flags); return -EINVAL; }
    uint32_t cache = vmm_cache_pte(caching);
    if (ram) {
        uint32_t pte = frame < DIRECT_LIMIT ? vmm_kernel_pte(KERNEL_VBASE + frame) : 0;
        if (!(pte & PTE_P) || (pte & ~0xFFFu) != frame ||
            (pte & (PTE_PCD | PTE_PWT)) != cache || (writable && !(pte & PTE_W))) {
            irq_restore(flags); return -EACCES;
        }
    } else if (caching == VMM_CACHE_WB ||
               (frame < DIRECT_LIMIT && (vmm_kernel_pte(KERNEL_VBASE + frame) & PTE_P))) {
        irq_restore(flags); return -EACCES;
    }
    if (!ram) {
        /* Do not scan page tables with interrupts disabled. The caller's
         * service reservation keeps this alias and backing live meanwhile. */
        irq_restore(flags);
        if (!io_alias_cache(frame, PAGE_SIZE, caching, &cache)) return -EACCES;
        flags = irq_save();
        if (!alias_live(view) || index >= view->pages) { irq_restore(flags); return -EINVAL; }
    }
    uint32_t va = view->address + index * PAGE_SIZE, *pte = kpte_ptr(va);
    if (!pte) { irq_restore(flags); return -EFAULT; }
    uint32_t value = frame | cache | PTE_P | kglobal | (writable ? PTE_W : 0);
    if (*pte & PTE_P) {
        /* Accessed/dirty bits do not make an otherwise identical leaf stale. */
        if ((*pte & ~(PTE_A | PTE_D)) != value) { irq_restore(flags); return -EBUSY; }
    } else *pte = value;
    irq_restore(flags);
    return 0;
}
void vmm_alias_revoke(struct vmm_alias *view, uint32_t first, uint32_t pages)
{
    uint32_t flags = irq_save();
    if (alias_live(view) && first < view->pages && pages <= view->pages - first) {
        for (uint32_t p = first; p < first + pages; p++) {
            uint32_t va = view->address + p * PAGE_SIZE, *pte = kpte_ptr(va);
            if (pte) { *pte = 0; invlpg(va); }
        }
    }
    irq_restore(flags);
}
int vmm_alias_release(struct vmm_alias *view)
{
    uint32_t flags = irq_save();
    struct vmm_alias **link = &driver_aliases;
    while (*link && *link != view) link = &(*link)->next;
    if (!*link) { irq_restore(flags); return -EINVAL; }
    vmm_alias_revoke(view, 0, view->pages);
    uint32_t first = (view->address - VMAP_REGION) / PAGE_SIZE;
    for (uint32_t p = first; p < first + view->pages + 1; p++) vmap_used[p >> 5] &= ~(1u << (p & 31));
    cache_stats.vmap_pages -= view->pages;
    *link = view->next;
    memset(view, 0, sizeof(*view));
    irq_restore(flags);
    return 0;
}

/* fx-r300 round 8 (lead decision D24): a freeable kernel mapping of device
 * memory, as Linux ioremap_wc/ioremap_uc and iounmap (arch/x86/mm/ioremap.c
 * __ioremap_caller: get_vm_area_caller in the vmalloc space, then
 * ioremap_page_range; iounmap: free_vm_area), in the vmap region above (the
 * region vmap shares with it, as vmalloc space is shared on Linux), each
 * mapping followed by an unmapped guard page and given back at
 * vmm_iounmap. Only device memory: a frame of the direct map (RAM) is
 * refused, as __ioremap_caller refuses RAM ("ioremap on RAM"), and so is a
 * write-back request. The memory type follows Linux's memtype rule for an
 * existing alias (memtype_reserve, is_new_memtype_allowed: a write-combining
 * request may get uncached, never write-back): the PTE bits are the first
 * candidate that every existing kernel alias of those frames already has
 * (vmm_cache_alias_ok: never a mixed alias). Write-combining: PAT index 0
 * when the framebuffer's write-combining MTRR covers the whole range (the
 * type fbdev's own alias of the framebuffer has, vmm_map_framebuffer), then
 * vmm_cache_pte(VMM_CACHE_WC) (PAT WC; UC- without PAT), then UC; uncached:
 * UC only. *applied tells the effective type (VMM_CACHE_WC or VMM_CACHE_UC).
 * Returns the address of `phys` (its offset in the page kept), NULL with
 * nothing mapped. Thread context: the alias walk may yield. */
/* fx-patwc: the effective type names the method really in effect. PAT 0
 * or UC- (PCD) is WC only under a WC variable MTRR this kernel holds: the
 * framebuffer's or a device range's (mtrr_wc_covers: Voodoo, Savage BCI,
 * a Linux DRM port's arch_phys_wc_add); PWT alone only while PAT index 1
 * is WC, which mtrr_pat_write_combining refuses on the PAT-erratum CPUs
 * (Linux v6.1 intel.c 309-319), so there WC comes from an MTRR or not at
 * all (UC- elsewhere is UC: SDM Vol. 3A Table 12-7). */
static bool ioremap_wc_effective(uint32_t pte, uint32_t base, uint32_t span)
{
    if (pte == 0 || pte == PTE_PCD) return mtrr_wc_covers(base, span);
    return pte == PTE_PWT && mtrr_pat_write_combining();
}

void *vmm_ioremap(uint32_t phys, uint32_t bytes, int mode, int *applied)
{
    int ignored;
    if (!applied) applied = &ignored;
    *applied = VMM_CACHE_UC;
    uint32_t base = PAGE_ALIGN_DOWN(phys);
    uint64_t span64 = ((uint64_t)(phys - base) + bytes + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (!bytes || (uint64_t)base + span64 > 0x100000000ull || span64 / PAGE_SIZE + 1 >= VMAP_PAGES ||
        (mode != VMM_CACHE_WC && mode != VMM_CACHE_UC)) { cache_stats.ioremap_refused++; return 0; }
    uint32_t span = (uint32_t)span64, count = span / PAGE_SIZE;
    for (uint32_t k = 0; k < count; k++) {
        uint32_t f = base + k * PAGE_SIZE;
        if (f < DIRECT_LIMIT && (vmm_kernel_pte(KERNEL_VBASE + f) & PTE_P)) { cache_stats.ioremap_refused++; return 0; }
    }
    uint32_t pte = 0;
    if (!io_alias_cache(base, span, mode, &pte)) { cache_stats.ioremap_refused++; return 0; }
    uint32_t flags = irq_save(), first = VMAP_PAGES, run = 0, need = count + 1;   /* + the guard page */
    for (uint32_t p = 0; p < VMAP_PAGES; p++) {
        if (vmap_used[p >> 5] & (1u << (p & 31))) { run = 0; continue; }
        if (++run == need) { first = p + 1 - need; break; }
    }
    if (first == VMAP_PAGES) { irq_restore(flags); cache_stats.ioremap_refused++; return 0; }
    for (uint32_t p = first; p < first + need; p++) vmap_used[p >> 5] |= 1u << (p & 31);
    cache_stats.ioremap_pages += count;
    irq_restore(flags);
    uint32_t va = VMAP_REGION + first * PAGE_SIZE;
    for (uint32_t k = 0; k < count; k++) {
        kmap(va + k * PAGE_SIZE, base + k * PAGE_SIZE, PTE_W | pte);
        if (!((k + 1) & 127u)) kpreempt_point();
    }
    *applied = mode == VMM_CACHE_WC && ioremap_wc_effective(pte, base, span) ? VMM_CACHE_WC : VMM_CACHE_UC;
    return (void *)(uintptr_t)(va + (phys - base));
}

void vmm_iounmap(void *mapping, uint32_t bytes)
{
    uint32_t at = (uint32_t)(uintptr_t)mapping, va = PAGE_ALIGN_DOWN(at);
    uint64_t span = ((uint64_t)(at - va) + bytes + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (!bytes || va < VMAP_REGION || span / PAGE_SIZE + 1 >= VMAP_PAGES ||
        (va - VMAP_REGION) / PAGE_SIZE + span / PAGE_SIZE + 1 > VMAP_PAGES) return;
    uint32_t count = (uint32_t)(span / PAGE_SIZE), first = (va - VMAP_REGION) / PAGE_SIZE;
    /* INVLPG for every page (kunmap): the next owner of the range may map
     * other frames there (SDM Vol. 3A 4.10.4.1). */
    for (uint32_t k = 0; k < count; k++) {
        kunmap(va + k * PAGE_SIZE);
        if (!((k + 1) & 127u)) kpreempt_point();
    }
    uint32_t flags = irq_save();
    for (uint32_t p = first; p < first + count + 1; p++) vmap_used[p >> 5] &= ~(1u << (p & 31));
    cache_stats.ioremap_pages -= count;
    irq_restore(flags);
}

/* f3-46: replacement history is sampled (and A/D cleared) only for frames
 * of the replaceable owners, and never for a pinned frame. Device, kernel
 * and VM-private translations keep their bits for their owners: the DOS
 * VM's VGA window and pinned VBE buffer harvest by PTE dirty bits. */
static bool sample_owner(uint32_t pte)
{
    struct mm_page_descriptor *d=pmm_descriptor?pmm_descriptor(pte&~4095u):0;
    if (!d || d->pins) return false;
    unsigned owner=d->reserved&MM_PAGE_OWNER_MASK;
    return owner==MM_USER_PRIVATE || owner==MM_USER_SHARED || owner==MM_VM_POOL;
}
uint32_t as_sample_page(struct aspace *as, uint32_t va)
{
    uint32_t f=irq_save(), value=0;
    if (as->pd_phys && va<KERNEL_VBASE) {
        uint32_t de=table_va(as->pd_phys)[va>>22];
        if (de&PTE_P) {
            uint32_t *p=&table_va(de&~4095u)[(va>>12)&1023];
            value=*p;
            if ((value&(PTE_A|PTE_D)) && !sample_owner(value)) value&=~(PTE_A|PTE_D);
            else if (value&(PTE_A|PTE_D)) {
                *p=value&~(PTE_A|PTE_D);
                if (read_cr3()==as->pd_phys) invlpg(va);
            }
        }
    }
    irq_restore(f); return value;
}
bool vmm_sample_step(uint32_t epoch)
{
    uint32_t f=irq_save();
    if (!sample_space) { sample_space=sample_spaces; sample_va=0; }
    if (!sample_space) { irq_restore(f); return true; }
    struct aspace *as=sample_space;
    uint32_t de=table_va(as->pd_phys)[sample_va>>22];
    if ((de&(PTE_P|PTE_PS))==(PTE_P|PTE_PS)) panic("vmm: user 4 MiB page %08x at %08x",de,sample_va);
    if (de&PTE_P) {
        uint32_t old=as_sample_page(as,sample_va);
        if (old&PTE_G) panic("vmm: global user PTE %08x at %08x",old,sample_va);
        /* PTE_OWN also retains PROT_NONE translations. They cannot count as
         * physical references twice and a cleared bit never authorizes reuse. */
        if (old&(PTE_P|0x200u)) {
            struct mm_page_descriptor *d=pmm_descriptor?pmm_descriptor(old&~4095u):0;
            if (d && (d->reserved&MM_PAGE_OWNER_MASK)!=MM_RESERVED) {
                if (old&PTE_A) { d->accessed_epoch=epoch; d->reserved|=MM_PAGE_TOUCHED; }
                if (old&PTE_D) d->dirty_epoch=d->dirty_epoch==UINT32_MAX?1:d->dirty_epoch+1;
            }
        }
        sample_va+=PAGE_SIZE;
    } else sample_va=(sample_va&~0x3fffffu)+0x400000u;
    bool done=false;
    if (sample_va>=KERNEL_VBASE) {
        sample_space=as->sample_next; sample_va=0; done=!sample_space;
    }
    irq_restore(f); return done;
}

/* ---- user address spaces ---- */

/* O(1) registry mutation; fixtures that extract just address-space routines
 * deliberately omit the global sampler. */
#ifndef CIUKI_VMM_SAMPLER
void vmm_sample_register(struct aspace *) __attribute__((weak));
void vmm_sample_unregister(struct aspace *) __attribute__((weak));
#endif

int as_create(struct aspace *as)
{
#ifndef CIUKI_VMM_SAMPLER
    extern void vmm_sample_register(struct aspace *) __attribute__((weak));
#endif
    uint32_t pd = pmm_alloc();
    if (!pd)
        return -ENOMEM;
    mm_claim(pd, 1, MM_TABLE);
    uint32_t *v = table_va(pd);
    memset(v, 0, PAGE_SIZE);
    for (unsigned i = 768; i < 1023; i++)
        v[i] = kpd[i];
    v[1023] = pd | PTE_P | PTE_W;
    as->pd_phys = pd;
    as->memory = 0;
    as->owner = MM_KERNEL; as->pool_base = 0;
    as->pages = 0;
    as->tables = 0;
    as->sample_prev=as->sample_next=0;
    if (&vmm_sample_register) vmm_sample_register(as);
    return 0;
}

static int as_map_internal(struct aspace *as, uint32_t va, uint32_t phys,
                           uint32_t flags, bool borrowed)
{
    if (!as->pd_phys || va >= KERNEL_VBASE || (borrowed &&
        (as->memory || (va & 4095) || (phys & 4095))))
        return -EINVAL;
    uint32_t *pd = table_va(as->pd_phys);
    uint32_t *pde = &pd[va >> 22];
    if (!(*pde & PTE_P)) {
        uint32_t pt = pmm_alloc();
        if (!pt)
            return -ENOMEM;
        mm_claim(pt, 1, MM_TABLE);
        memset(table_va(pt), 0, PAGE_SIZE);
        *pde = pt | PTE_P | PTE_W | PTE_U;
        as->tables++;
    }
    uint32_t *pte = &table_va(*pde & ~0xFFFu)[(va >> 12) & 1023];
    if ((*pte & PTE_BORROWED) && !as->memory) return -EINVAL;
    if (borrowed && *pte) return -EINVAL;
    if (!(*pte & PTE_P)) {
        as->pages++;
        g_user_mappings++;
        if (ledger_mapping) ledger_mapping(1, 0);
    }
    *pte = (phys & ~0xFFFu) | (flags & (PTE_W | PTE_U)) | PTE_P |
        (borrowed ? PTE_BORROWED | (flags & (PTE_PCD | PTE_PWT)) : 0);
    if (read_cr3() == as->pd_phys)
        invlpg(va);
    return 0;
}

int as_map(struct aspace *as, uint32_t va, uint32_t phys, uint32_t flags)
{ return as_map_internal(as, va, phys, flags, false); }

int as_map_borrowed(struct aspace *as, uint32_t va, uint32_t phys, uint32_t flags)
{ return as_map_internal(as, va, phys, flags, true); }

int as_seal_borrowed(struct aspace *as,uint32_t va,uint32_t phys)
{
    if (!as->pd_phys || as->memory || va>=KERNEL_VBASE || (va&4095) || (phys&4095)) return -EINVAL;
    uint32_t de=table_va(as->pd_phys)[va>>22];
    if (!(de&PTE_P)) return -EFAULT;
    uint32_t *p=&table_va(de&~4095u)[(va>>12)&1023];
    if ((*p&(PTE_P|PTE_BORROWED))!=(PTE_P|PTE_BORROWED) || (*p&~4095u)!=phys) return -EFAULT;
    *p &= ~PTE_W;
    if (read_cr3()==as->pd_phys) invlpg(va);
    return 0;
}

int as_revoke_borrowed(struct aspace *as, uint32_t va, uint32_t phys)
{
    if (!as->pd_phys || as->memory || va>=KERNEL_VBASE || (va&4095) || (phys&4095)) return -EINVAL;
    uint32_t de=table_va(as->pd_phys)[va>>22];
    if (!(de&PTE_P)) return -EFAULT;
    uint32_t *p=&table_va(de&~4095u)[(va>>12)&1023];
    if ((*p & (PTE_P|PTE_BORROWED))!=(PTE_P|PTE_BORROWED) || (*p&~4095u)!=phys) return -EFAULT;
    *p=0; as->pages--; g_user_mappings--;
    if (ledger_mapping) ledger_mapping(-1,0);
    if (read_cr3()==as->pd_phys) invlpg(va);
    return 0;
}

int as_replace_pages(struct aspace *as, uint32_t va, const uint32_t *frames,
                     unsigned count, uint32_t flags, uint32_t *dirty, uint32_t *accessed)
{
    if (!as->pd_phys || !count || count > 32 || (va & (PAGE_SIZE - 1)) ||
        va >= KERNEL_VBASE || count > 1024u - ((va >> 12) & 1023u)) return -EINVAL;
    uint32_t pde = table_va(as->pd_phys)[va >> 22];
    if (!(pde & PTE_P)) return -EFAULT;
    volatile uint32_t *pt = &table_va(pde & ~0xFFFu)[(va >> 12) & 1023];
    /* Validate the whole span before changing any entry. */
    for (unsigned i = 0; i < count; i++)
        if (!(pt[i] & PTE_P) || (!as->memory && (pt[i]&PTE_BORROWED)) ||
            (frames && (frames[i] & (PAGE_SIZE - 1)))) return -EFAULT;
    uint32_t d = 0, a = 0, stale = 0;
    for (unsigned i = 0; i < count; i++) {
        uint32_t old = pt[i];
        uint32_t next = frames ? frames[i] | (flags & (PTE_U | PTE_W)) | PTE_P : old & ~0x40u;
        if (old != next) {
            /* fx-doswin3: an entry read with A (or D) set is invalidated
             * whatever happens next; D implies A for a translation the
             * processor set it through. One read with both clear may still
             * meet a page walk (speculative ones included) before the
             * store, so that store is one locked exchange and its result
             * decides (Intel SDM Vol. 3A rev. 090, 11.1.2.1 "Automatic
             * Locking": XCHG with a memory operand). A later walk loads
             * the new entry. */
            if (old & 0x60u) { pt[i] = next; stale |= 1u << i; }
            else {
                old = __atomic_exchange_n(&pt[i], next, __ATOMIC_SEQ_CST);
                if (old & 0x60u) stale |= 1u << i;
            }
        }
        if (old & 0x40u) d |= 1u << i;
        if (old & 0x20u) a |= 1u << i;
    }
    /* fx-27: invalidate exactly the changed entries (at most 32, below
     * Linux's 33-page tlb_single_page_flush_ceiling). A CR3 reload would
     * discard every guest translation (and, without CR4.PGE, every kernel
     * one) the rest of the exit and the guest's next instructions need
     * (Intel SDM Vol. 3A 4.10.4.1).
     * INVLPG of an entry whose D was cleared makes the CPU set D again on
     * the next native store, so the next collection still sees it.
     * fx-doswin3: only a changed entry whose replaced value had A (or D) set.
     * "The processor does not cache a translation for a page number unless
     * the accessed flag is 1 in each of the paging-structure entries used
     * during translation" (Intel SDM Vol. 3A rev. 090, 5.10.2.3 "Details of
     * TLB Use"; this includes speculative and prefetch translations), and
     * every path that clears A in a present entry invalidates it while its
     * space is current (this function, as_sample_page, dosvm_pool
     * pte_sample; a CR3 load flushes the others: user entries are never
     * global, fx-tlb), so an entry
     * replaced with A clear has no TLB entry to invalidate; SDM 5.10.4.3
     * "Optional Invalidation": changing the accessed flag from 0 to 1 needs
     * no invalidation (assuming one was performed when it last changed from
     * 1 to 0), "because no TLB entry or paging-structure cache entry is
     * created with information from a paging-structure entry in which the
     * accessed flag is 0". Preconditions, revisit if any changes: one CPU
     * (no application processor is started, so no other TLB), no global
     * user entry (vmm_init sets CR4.PGE for kernel leaves only, fx-tlb;
     * vmm_sample_step panics on a global user PTE), CR4.PCIDE clear
     * (nothing sets it), and the A 1->0 writers named above invalidate
     * while their space is current.
     * FreeBSD's i386 pmap_enter applies the same rule on every x86 vendor
     * (sys/i386/i386/pmap.c: invalidate only when the old PTE had PG_A),
     * the basis for the baseline's AMD desktops. INVLPG is a serializing instruction
     * (SDM Vol. 3A, "Serializing Instructions"). A Mode Y plane switch
     * touches about four of the window's sixteen pages per column (one
     * page holds 51 rows of a plane), so most of each switch's sixteen
     * INVLPGs were redundant. */
    if (stale && read_cr3() == as->pd_phys)
        for (unsigned i = 0; i < count; i++) if (stale & (1u << i)) invlpg(va + i * PAGE_SIZE);
    if (dirty) *dirty = d;
    if (accessed) *accessed = a;
    return 0;
}

uint32_t as_lookup(const struct aspace *as, uint32_t va, uint32_t *pte_out)
{
    if (va >= KERNEL_VBASE)
        return 0;
    uint32_t pde = table_va(as->pd_phys)[va >> 22];
    if (!(pde & PTE_P))
        return 0;
    uint32_t pte = table_va(pde & ~0xFFFu)[(va >> 12) & 1023];
    if (pte_out)
        *pte_out = pte;
    return (pte & PTE_P) ? ((pte & ~0xFFFu) | (va & 0xFFFu)) : 0;
}

void as_destroy(struct aspace *as)
{
#ifndef CIUKI_VMM_SAMPLER
    extern void vmm_sample_unregister(struct aspace *) __attribute__((weak));
#endif
    if (!as->pd_phys)
        return;
    if (&vmm_sample_unregister) vmm_sample_unregister(as);
    if (read_cr3() == as->pd_phys)
        write_cr3(kpd_phys);
    uint32_t *pd = table_va(as->pd_phys);
    /* 16 * (6 us release + 1 us PTE check) = 112 us. Count absent
     * entries too: a sparse address space must not evade the batch bound.
     * The owner is quiescent; clear ownership before any service point. */
    for (unsigned i = 0; i < 768; i++) {
        if (pd[i] & PTE_P) {
            uint32_t *pt = table_va(pd[i] & ~0xFFFu);
            for (unsigned j = 0; j < 1024; j++) {
                uint32_t old = pt[j];
                if (old & PTE_P) {
                    pt[j] = 0;
                    bool borrowed=!as->memory && (old&PTE_BORROWED);
                    if (!borrowed) mm_free(old & ~0xFFFu, as->pool_base && (i * 1024u + j) * PAGE_SIZE >= as->pool_base ? MM_VM_POOL : as->owner);
                    if (!borrowed && as->owner==MM_USER_PRIVATE && ledger_promise) ledger_promise(MM_USER_PRIVATE,0,-1);
                    as->pages--; g_user_mappings--;
                    if (ledger_mapping) ledger_mapping(-1, 0);
                }
                if (!((j + 1) & 15u)) kpreempt_point();
            }
            uint32_t table = pd[i] & ~0xFFFu;
            pd[i] = 0; as->tables--;
            mm_free(table, MM_TABLE);
        }
        if (!((i + 1) & 15u)) kpreempt_point();
    }
    mm_free(as->pd_phys, MM_TABLE);
    as->pd_phys = 0;
    as->pages = as->tables = 0;
}

/* Guest validation calls this for at most one page inside an indivisible
 * emulation transaction. Legacy syscall buffers are capped at their public
 * limits; keep their validation atomic too (see F0-44 caller inventory). */
bool as_range_ok(const struct aspace *as, uint32_t va, uint32_t len, bool write)
{
    if (len == 0)
        return true;
    if (va + len < va || va + len > KERNEL_VBASE)
        return false;
    for (uint32_t p = va & ~0xFFFu; p < va + len; p += PAGE_SIZE) {
        uint32_t pte = 0;
        if (!as_lookup(as, p, &pte))
            return false;
        if (!(pte & PTE_U) || (write && !(pte & PTE_W)))
            return false;
        if (p + PAGE_SIZE < p)
            break;
    }
    return true;
}
