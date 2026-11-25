/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the kernel's struct linuxdrm_platform (kernel.h has the
 * contract of every hook and why the NULL ones are NULL;
 * docs/design/gpu-platform-complete.md 12.1). */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/kpages.h>
#include <ciuki/kheap_limits.h>
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>
#include "kernel.h"

#if __STDC_HOSTED__
/* tests/host/linuxdrm_kernel_test.c: the CPU's interrupt flag and the
 * kernel's linear map are the fixture's (a user process cannot cli, and
 * physical addresses are offsets into its own pool). */
uint32_t ldk_test_irq_save(void);
void ldk_test_irq_restore(uint32_t);
void *ldk_test_p2v(uint32_t physical);
#define LDK_IRQ_SAVE() ldk_test_irq_save()
#define LDK_IRQ_RESTORE(f) ldk_test_irq_restore(f)
#define LDK_P2V(p) ldk_test_p2v(p)
#else
#define LDK_IRQ_SAVE() irq_save()
#define LDK_IRQ_RESTORE(f) irq_restore(f)
#define LDK_P2V(p) P2V(p)
#endif

#ifndef KPAGES_MAX_BYTES
#define KPAGES_MAX_BYTES (16u * 1024u * 1024u)   /* kpages.h, freestanding branch */
#endif
/* The kernel's linear map covers physical memory below 1 GiB (P2V,
 * KERNEL_VBASE 0xC0000000): a run the layer addresses linearly must lie
 * there (the rage128 pool's bound, mesa_platform.c). */
#define LDK_LINEAR_END 0x40000000ull
/* One wait step of a polled device (doc 12.5): short enough for the 1 ms R1
 * bound between safe points, long enough not to spin the bus. */
#define LDK_STEP_US 100u
#define LDK_MAGIC 0x4c444b31u          /* "LDK1" */
enum { LDK_HEAP = 1, LDK_PAGES = 2 };
/* The seam's free carries no size: the header records the block's kind. */
struct ldk_block { uint32_t magic, kind, bytes, pad; };
_Static_assert(sizeof(struct ldk_block) == 16, "8-byte alignment of the payload");
/* A pinned DMA run handed to the layer. */
struct ldk_run {
    struct ldk_run *next;
    uint32_t physical, pages;
    struct mm_pin pin;
};
/* Pins carry a caller generation that unpin must name; the layer's runs
 * live as long as the layer, which never ends. */
#define LDK_PIN_GENERATION 1u

static struct {
    struct ldk_run *runs, *retained;
    struct linuxdrm_kernel_stats stats;
    bool initialised;
} ldk = { .stats = { .init_result = 1 } };

static void *ldk_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > KPAGES_MAX_BYTES - sizeof(struct ldk_block)) { ldk.stats.alloc_refused++; return NULL; }
    size_t total = bytes + sizeof(struct ldk_block);
    struct ldk_block *b;
    uint32_t kind;
    if (total <= KHEAP_MAX_REQUEST) { b = kmalloc(total); kind = LDK_HEAP; }
    else { b = kpages_alloc(total); kind = LDK_PAGES; }
    if (!b) { ldk.stats.alloc_refused++; return NULL; }
    *b = (struct ldk_block){ LDK_MAGIC, kind, (uint32_t)total, 0 };
    if (kind == LDK_HEAP) ldk.stats.heap_blocks++; else ldk.stats.page_blocks++;
    return b + 1;
}

static void ldk_free(void *ctx, void *p)
{
    (void)ctx;
    if (!p) return;
    struct ldk_block *b = (struct ldk_block *)p - 1;
    if (b->magic != LDK_MAGIC || (b->kind != LDK_HEAP && b->kind != LDK_PAGES)) {
        /* Not ours: never free memory of unknown origin (kept, recorded). */
        ldk.stats.bad_frees++;
        return;
    }
    uint32_t kind = b->kind, bytes = b->bytes;
    b->magic = 0;
    if (kind == LDK_HEAP) { ldk.stats.heap_blocks--; kfree(b); }
    else { ldk.stats.page_blocks--; kpages_free(b, bytes); }
}

/* The display owners' clock (vmwaresvga/io.c now): TSC once calibrated,
 * PIT ticks before. */
static linuxdrm_u64 ldk_now_ns(void *ctx)
{
    (void)ctx;
    uint64_t per_ms = g_tsc_per_ms;
    if (!per_ms) return (linuxdrm_u64)g_ticks * 1000000ull;
    uint64_t cycles = read_tsc_unserialized();
    return cycles / per_ms * 1000000ull + cycles % per_ms * 1000000ull / per_ms;
}

static void ldk_delay_us(void *ctx, unsigned us)
{
    (void)ctx;
    (void)hw_delay_us(us, HW_DELAY_STEP_US, NULL);
}

static void ldk_step(void *ctx)
{
    (void)ctx;
    (void)hw_delay_us(LDK_STEP_US, LDK_STEP_US, NULL);
}

static void ldk_log(void *ctx, const char *line)
{
    (void)ctx;
    klog("[linuxdrm] %s", line);
}

/* A physically contiguous run of `pages` pages below `limit`, pinned for
 * the device (doc 12.1 dma_alloc_run). Interrupts masked only around the
 * run list (the layer may free from its interrupt frame). */
static void *ldk_dma_alloc_run(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    (void)ctx;
    if (!pages || !bus || pages > KPAGES_MAX_BYTES / PAGE_SIZE || !mm_pin || !mm_unpin) {
        ldk.stats.run_refused++;
        return NULL;
    }
    uint64_t bytes = (uint64_t)pages * PAGE_SIZE;
    struct ldk_run *r = kmalloc(sizeof(*r));
    if (!r) { ldk.stats.run_refused++; return NULL; }
    /* ISA-DMA masks (24 bits, GFP_DMA) take the constrained zone. */
    uint32_t p = limit < 0x1000000u ? pmm_alloc_dma_run(pages, 1) : pmm_alloc_contig(pages);
    if (!p) { kfree(r); ldk.stats.run_refused++; return NULL; }
    if ((uint64_t)p + bytes - 1 > limit || (uint64_t)p + bytes > LDK_LINEAR_END ||
        !vmm_cache_alias_ok(p, (uint32_t)bytes, 0))
        goto fail;
#if !__STDC_HOSTED__
    /* The linear map's own write-back, present, supervisor entries. */
    for (uint32_t i = 0; i < pages; i++) {
        uint32_t phys = p + i * PAGE_SIZE, pte = vmm_kernel_pte((uint32_t)(uintptr_t)P2V(phys));
        if ((pte & ~4095u) != phys || (pte & (PTE_P | PTE_W | PTE_U)) != (PTE_P | PTE_W)) goto fail;
    }
#endif
    mm_claim(p, pages, MM_DMA);
    r->pin = (struct mm_pin){ .generation = LDK_PIN_GENERATION, .first_pfn = p / PAGE_SIZE, .pages = pages,
                              .address_mask = limit, .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL };
    if (mm_pin(&r->pin)) { mm_release(p, pages, MM_DMA); goto fail; }
    void *virt = LDK_P2V(p);
    memset(virt, 0, (size_t)bytes);
    r->physical = p;
    r->pages = pages;
    uint32_t f = LDK_IRQ_SAVE();
    r->next = ldk.runs;
    ldk.runs = r;
    ldk.stats.runs_live++;
    ldk.stats.run_pages_live += pages;
    LDK_IRQ_RESTORE(f);
    *bus = p;
    return virt;
fail:
    for (uint32_t i = 0; i < pages; i++) pmm_free(p + i * PAGE_SIZE);
    kfree(r);
    ldk.stats.run_refused++;
    return NULL;
}

static void ldk_dma_free_run(void *ctx, void *virt, uint32_t bus, uint32_t pages)
{
    (void)ctx;
    uint32_t f = LDK_IRQ_SAVE();
    struct ldk_run **at = &ldk.runs;
    while (*at && !((*at)->physical == bus && (*at)->pages == pages && LDK_P2V(bus) == virt)) at = &(*at)->next;
    struct ldk_run *r = *at;
    if (r) {
        *at = r->next;
        ldk.stats.runs_live--;
        ldk.stats.run_pages_live -= pages;
    } else ldk.stats.bad_frees++;
    LDK_IRQ_RESTORE(f);
    if (!r) return;
    /* A pin the ledger does not end (a stale or retired token) keeps its
     * pages: never free memory a device may still address. */
    if (mm_unpin(&r->pin, LDK_PIN_GENERATION)) {
        f = LDK_IRQ_SAVE();
        r->next = ldk.retained;          /* the token and its pages, for the record */
        ldk.retained = r;
        ldk.stats.runs_retained++;
        LDK_IRQ_RESTORE(f);
        return;
    }
    for (uint32_t i = 0; i < pages; i++) mm_free(bus + i * PAGE_SIZE, MM_DMA);
    kfree(r);
}

static void *ldk_dma_alloc(void *ctx, uint32_t *bus) { return ldk_dma_alloc_run(ctx, 1, 0xffffffffu, bus); }
static void ldk_dma_free(void *ctx, void *page, uint32_t bus) { ldk_dma_free_run(ctx, page, bus, 1); }

static linuxdrm_u64 ldk_ram_bytes(void *ctx)
{
    (void)ctx;
    return (linuxdrm_u64)pmm_total_usable() * PAGE_SIZE;
}

/* No routed-line service for whole modules in this tree: the layer's
 * request_irq becomes a polled registration (doc 12.5, N9). */
static int ldk_irq_attach(void *ctx, uint32_t irq)
{
    (void)ctx; (void)irq;
    ldk.stats.irq_polled++;
    return -ENODEV;
}
static int ldk_irq_detach(void *ctx, uint32_t irq) { (void)ctx; (void)irq; return 0; }
static unsigned long ldk_irq_save(void *ctx) { (void)ctx; return LDK_IRQ_SAVE(); }
static void ldk_irq_restore(void *ctx, unsigned long flags) { (void)ctx; LDK_IRQ_RESTORE((uint32_t)flags); }

static const struct linuxdrm_platform platform = {
    .alloc = ldk_alloc, .free = ldk_free, .now_ns = ldk_now_ns, .delay_us = ldk_delay_us, .step = ldk_step,
    .log = ldk_log, .dma_alloc = ldk_dma_alloc, .dma_free = ldk_dma_free, .unmap = NULL,
    .dma_alloc_run = ldk_dma_alloc_run, .dma_free_run = ldk_dma_free_run, .vmap = NULL, .vunmap = NULL,
    .set_caching = NULL, .ram_bytes = ldk_ram_bytes, .irq_attach = ldk_irq_attach, .irq_detach = ldk_irq_detach,
    .irq_save = ldk_irq_save, .irq_restore = ldk_irq_restore, .wake = NULL, .firmware = NULL,
    .firmware_release = NULL, .agp = NULL,
};

int linuxdrm_kernel_init(void)
{
    if (ldk.initialised) return 0;
    /* A failed initialisation left nothing installed (device.c clears
     * ldrm.initialised): a later caller may try again. */
    int e = linuxdrm_init(&platform);
    ldk.stats.init_result = e;
    if (!e) ldk.initialised = true;
    else klog("[linuxdrm] kernel platform: linuxdrm_init error=%d", e);
    return e;
}

const struct linuxdrm_platform *linuxdrm_kernel_platform(void) { return &platform; }

void linuxdrm_kernel_get_stats(struct linuxdrm_kernel_stats *out)
{
    uint32_t f = LDK_IRQ_SAVE();
    *out = ldk.stats;
    LDK_IRQ_RESTORE(f);
}
