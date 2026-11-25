/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: the kernel's linuxdrm platform
 * (src/kernel/drivers/video/linuxdrm/kernel.c) on a fake PMM, ledger and
 * linear map: allocations by size class with the header that lets free tell
 * them apart, DMA runs below the mask, inside the linear map, write-back
 * only, charged to MM_DMA, pinned until freed and zeroed; refusals give
 * everything back; a pin the ledger keeps keeps its pages; ISA-DMA masks
 * take the constrained zone; interrupts are the polled mode (N9); the
 * layer is initialised once and a failed initialisation can be retried. */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include "src/kernel/drivers/video/linuxdrm/kernel.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- the fixture's physical memory: 256 pages from 16 MiB, 32 ISA pages
 * from 1 MiB, one page past the linear map ---- */
#define POOL_BASE 0x01000000u
#define POOL_PAGES 256u
#define ISA_BASE 0x00100000u
#define ISA_PAGES 32u
#define HIGH_PAGE 0x40000000u
static unsigned char pool[POOL_PAGES * 4096], isa[ISA_PAGES * 4096], high[4096];
static bool used[POOL_PAGES], isa_used[ISA_PAGES], high_used;
static unsigned frees, owned_frees, claims_dma, releases_dma, pins, unpins, irq_depth;
static int pin_error, unpin_error, alias_refuse, high_next, contig_fail, init_error, inits;
static const struct linuxdrm_platform *installed;
volatile uint64_t g_ticks = 5;
uint64_t g_tsc_per_ms;

void *ldk_test_p2v(uint32_t p)
{
    if (p >= POOL_BASE && p < POOL_BASE + sizeof(pool)) return pool + (p - POOL_BASE);
    if (p >= ISA_BASE && p < ISA_BASE + sizeof(isa)) return isa + (p - ISA_BASE);
    if (p == HIGH_PAGE) return high;
    CHECK(0);
    return NULL;
}
uint32_t ldk_test_irq_save(void) { return irq_depth++; }
void ldk_test_irq_restore(uint32_t f) { CHECK(irq_depth == f + 1); irq_depth = f; }

static uint32_t take(bool *map, unsigned count, uint32_t base, uint32_t pages)
{
    for (unsigned i = 0; i + pages <= count; i++) {
        bool free_run = true;
        for (unsigned j = 0; j < pages; j++) if (map[i + j]) free_run = false;
        if (!free_run) continue;
        for (unsigned j = 0; j < pages; j++) map[i + j] = true;
        return base + i * 4096u;
    }
    return 0;
}
uint32_t pmm_alloc_contig(uint32_t pages)
{
    if (contig_fail) return 0;
    if (high_next) { high_next = 0; CHECK(pages == 1 && !high_used); high_used = true; return HIGH_PAGE; }
    uint32_t p = take(used, POOL_PAGES, POOL_BASE, pages);
    if (p) memset(ldk_test_p2v(p), 0xa5, (size_t)pages * 4096u);   /* never zeroed by the PMM */
    return p;
}
uint32_t pmm_alloc_dma_run(uint32_t pages, uint32_t alignment)
{
    CHECK(alignment == 1);
    uint32_t p = take(isa_used, ISA_PAGES, ISA_BASE, pages);
    if (p) memset(ldk_test_p2v(p), 0x5a, (size_t)pages * 4096u);
    return p;
}
static void give(uint32_t p)
{
    if (p == HIGH_PAGE) { CHECK(high_used); high_used = false; return; }
    if (p >= ISA_BASE && p < ISA_BASE + sizeof(isa)) { CHECK(isa_used[(p - ISA_BASE) / 4096]); isa_used[(p - ISA_BASE) / 4096] = false; return; }
    CHECK(p >= POOL_BASE && p < POOL_BASE + sizeof(pool) && used[(p - POOL_BASE) / 4096]);
    used[(p - POOL_BASE) / 4096] = false;
}
void pmm_free(uint32_t p) { frees++; give(p); }
void pmm_free_owned(uint32_t p, enum mm_owner owner) { CHECK(owner == MM_DMA); owned_frees++; give(p); }
uint32_t pmm_total_usable(void) { return 4096; }
void ledger_move(uint32_t phys, uint32_t pages, enum mm_owner from, enum mm_owner to)
{
    (void)phys;
    if (from == MM_KERNEL && to == MM_DMA) claims_dma += pages;
    else if (from == MM_DMA && to == MM_KERNEL) releases_dma += pages;
    else CHECK(0);
}
bool vmm_cache_alias_ok(uint32_t physical, uint32_t bytes, uint32_t flags)
{ (void)bytes; CHECK(!flags); return !(alias_refuse && physical == (uint32_t)alias_refuse); }
uint32_t vmm_kernel_pte(uint32_t va) { (void)va; CHECK(0); return 0; }
int mm_pin(struct mm_pin *pin)
{
    CHECK(pin->generation == 1 && pin->pages && pin->alignment == 4096 && pin->direction == MM_PIN_BIDIRECTIONAL);
    if (pin_error) return pin_error;
    pins++; pin->ticket = pins; return 0;
}
int mm_unpin(struct mm_pin *pin, uint32_t generation)
{
    CHECK(generation == 1 && pin->ticket);
    if (unpin_error) return unpin_error;
    unpins++; return 0;
}
/* the small heap and its failures */
static unsigned heap_live;
void *(kmalloc)(size_t n) { CHECK(n <= KHEAP_MAX_REQUEST); heap_live++; return malloc(n); }
void kfree(void *p) { if (p) { heap_live--; free(p); } }
static char last_log[200];
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(last_log, sizeof(last_log), fmt, ap); va_end(ap);
}
int udelay(uint32_t us) { (void)us; return 0; }
void kpreempt_point(void) { }
int linuxdrm_init(const struct linuxdrm_platform *p)
{
    inits++;
    if (init_error) return init_error;
    installed = p;
    return 0;
}

static void reset(void)
{
    memset(used, 0, sizeof(used)); memset(isa_used, 0, sizeof(isa_used)); high_used = false;
    frees = owned_frees = claims_dma = releases_dma = pins = unpins = 0;
    pin_error = unpin_error = alias_refuse = high_next = contig_fail = 0;
}
static unsigned pool_used(void) { unsigned n = 0; for (unsigned i = 0; i < POOL_PAGES; i++) n += used[i]; return n; }

int main(void)
{
    /* Initialisation: a refused linuxdrm_init installs nothing and may be
     * retried; once installed, later calls are no-ops. */
    struct linuxdrm_kernel_stats st;
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.init_result == 1);
    init_error = -ENOMEM;
    CHECK(linuxdrm_kernel_init() == -ENOMEM && inits == 1 && !installed && strstr(last_log, "error=-12"));
    init_error = 0;
    CHECK(!linuxdrm_kernel_init() && inits == 2 && installed == linuxdrm_kernel_platform());
    CHECK(!linuxdrm_kernel_init() && inits == 2);
    const struct linuxdrm_platform *p = installed;
    /* The 12.1 table: what the kernel provides and what it refuses. */
    CHECK(p->alloc && p->free && p->now_ns && p->delay_us && p->step && p->log && p->dma_alloc && p->dma_free &&
          p->dma_alloc_run && p->dma_free_run && p->ram_bytes && p->irq_attach && p->irq_detach && p->irq_save &&
          p->irq_restore);
    CHECK(!p->vmap && !p->vunmap && !p->set_caching && !p->firmware && !p->firmware_release && !p->agp && !p->unmap &&
          !p->wake);
    CHECK(p->ram_bytes(p->ctx) == 4096ull * 4096u);
    /* Clock: PIT ticks before the TSC is calibrated, monotonic after. */
    CHECK(p->now_ns(p->ctx) == 5000000ull);
    g_tsc_per_ms = 1000000;
    uint64_t a = p->now_ns(p->ctx), b = p->now_ns(p->ctx);
    CHECK(a && b >= a);
    p->delay_us(p->ctx, 2500);
    p->step(p->ctx);
    p->log(p->ctx, "record");
    CHECK(!strcmp(last_log, "[linuxdrm] record"));
    /* Allocations: the small heap up to KHEAP_MAX_REQUEST with the header,
     * a page run above, 8-byte aligned, told apart by free. */
    void *small = p->alloc(p->ctx, 64), *edge = p->alloc(p->ctx, KHEAP_MAX_REQUEST - 16),
         *large = p->alloc(p->ctx, KHEAP_MAX_REQUEST - 15);
    CHECK(small && edge && large && !((uintptr_t)small & 7) && !((uintptr_t)large & 7));
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.heap_blocks == 2 && st.page_blocks == 1 && heap_live == 2);
    memset(large, 1, KHEAP_MAX_REQUEST - 15);
    CHECK(!p->alloc(p->ctx, 0) && !p->alloc(p->ctx, 16u * 1024u * 1024u));
    unsigned char foreign[32] = {0};
    p->free(p->ctx, foreign + 16);    /* not ours: kept, counted */
    p->free(p->ctx, small); p->free(p->ctx, edge); p->free(p->ctx, large); p->free(p->ctx, NULL);
    linuxdrm_kernel_get_stats(&st);
    CHECK(!st.heap_blocks && !st.page_blocks && st.bad_frees == 1 && st.alloc_refused == 2 && !heap_live);
    /* DMA runs: contiguous, zeroed, MM_DMA, pinned, on the run list. */
    reset();
    uint32_t bus = 0;
    unsigned char *run = p->dma_alloc_run(p->ctx, 4, 0xffffffffu, &bus);
    CHECK(run && bus >= POOL_BASE && run == ldk_test_p2v(bus) && claims_dma == 4 && pins == 1 && pool_used() == 4);
    for (unsigned i = 0; i < 4 * 4096; i++) CHECK(!run[i]);
    uint32_t one = 0;
    void *page = p->dma_alloc(p->ctx, &one);
    CHECK(page && one && pins == 2 && irq_depth == 0);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.runs_live == 2 && st.run_pages_live == 5);
    /* A free that names no run (wrong size, wrong address) changes nothing. */
    p->dma_free_run(p->ctx, run, bus, 3);
    p->dma_free_run(p->ctx, run + 4096, bus + 4096, 1);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.runs_live == 2 && st.bad_frees == 3 && !unpins);
    p->dma_free_run(p->ctx, run, bus, 4);
    p->dma_free(p->ctx, page, one);
    linuxdrm_kernel_get_stats(&st);
    CHECK(!st.runs_live && !st.run_pages_live && unpins == 2 && owned_frees == 5 && !pool_used() && !heap_live);
    /* Refusals: above the device's mask, past the linear map, a cache alias,
     * a refused pin, no run at all: the pages and the record go back. */
    reset();
    CHECK(!p->dma_alloc_run(p->ctx, 2, POOL_BASE + 4096, &bus) && frees == 2 && !claims_dma && !pool_used());
    high_next = 1;
    CHECK(!p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus) && !high_used);
    alias_refuse = POOL_BASE;
    CHECK(!p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus) && !pool_used());
    alias_refuse = 0; pin_error = -EBUSY;
    CHECK(!p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus) && claims_dma == 1 && releases_dma == 1 && !pool_used());
    pin_error = 0; contig_fail = 1;
    CHECK(!p->dma_alloc_run(p->ctx, 1, 0xffffffffu, &bus));
    contig_fail = 0;
    CHECK(!p->dma_alloc_run(p->ctx, 0, 0xffffffffu, &bus) && !p->dma_alloc_run(p->ctx, 1, 0xffffffffu, NULL));
    CHECK(!heap_live);
    /* An ISA-DMA mask (GFP_DMA, 24 bits) takes the constrained zone. */
    reset();
    unsigned char *low = p->dma_alloc_run(p->ctx, 2, 0x00ffffffu, &bus);
    CHECK(low && bus >= ISA_BASE && bus < ISA_BASE + sizeof(isa) && !low[0] && !low[8191] && !pool_used());
    /* A pin the ledger keeps (stale token, retired range) keeps its pages. */
    unpin_error = -EIO;
    p->dma_free_run(p->ctx, low, bus, 2);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.runs_retained == 1 && !st.runs_live && !owned_frees && isa_used[(bus - ISA_BASE) / 4096]);
    /* Interrupts: no routed-line service, polled (N9); masking nests. */
    CHECK(p->irq_attach(p->ctx, 11) == -ENODEV && !p->irq_detach(p->ctx, 11));
    unsigned long f0 = p->irq_save(p->ctx), f1 = p->irq_save(p->ctx);
    CHECK(irq_depth == 2);
    p->irq_restore(p->ctx, f1); p->irq_restore(p->ctx, f0);
    CHECK(!irq_depth);
    linuxdrm_kernel_get_stats(&st);
    CHECK(st.irq_polled == 1 && st.init_result == 0);
    printf("linuxdrm kernel platform: alloc classes, DMA runs (mask, linear map, alias, pin, zero, ISA zone, retained pins), "
           "polled IRQ, masking, clock, one initialisation PASS\n");
    return 0;
}
