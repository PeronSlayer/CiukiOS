/* fx-usbhid: kernel services under the Linux v6.12 HID port
 * (include/ciuki/hid_linux.h). Small objects come from the kernel heap;
 * larger ones (struct hid_device is about 4 KiB, a 256-key array field
 * several KiB) from whole contiguous pages, recorded in an 8-byte header.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/hid_linux.h>

/* Header kinds: pages == 0 kernel heap; POOL_FLAG | n a run of n pages of the
 * boot reservation (phys = first page index in it); anything else a run of
 * whole pages from the PMM (phys = first). */
struct header { uint32_t pages, phys; };
#define POOL_FLAG 0x80000000u
/* fx-phantomclick: the largest object is hid-core's parser state, which
 * hid_scan_report and hid_open_report take with vzalloc(sizeof(struct
 * hid_parser)): 110832 bytes in this tree (HID_MAX_USAGES 12288, three
 * arrays: usage, usage_size, collection_index; measured with clang -m32 on
 * third_party/linux-hid/include/linux/hid.h). The former 64 KiB bound made
 * every ciuki_hid_create fail with -ENOMEM (T23, upd12a: result=-12 on all
 * three receiver interfaces), so every HID device ran on the CiukiOS
 * fallback parser. 28 contiguous pages (110832 + block header + this
 * header = 110848 bytes <= 114688). */
#define HID_PLATFORM_MAX (128u * 1024u)
/* Early boot reservation. Linux never needs a large contiguous run at attach
 * time (hid-core takes the parser with vzalloc, backed by virtual memory);
 * this kernel has no vmalloc, so the run is taken once, from the NORMAL
 * zone while it is still unfragmented, and kept (memory-map budget below).
 * Everything the Linux port allocates beyond the kernel heap's 2 KiB
 * requests is served from it with a first-fit page-run allocator:
 *   - CIUKI_HID_PARSER_SLOTS parsers at once (SLOT_PAGES each; one per USB
 *     host worker, usb_core.c runs one enumeration worker per controller,
 *     USB_HOST_MAX of them; hid_scan_report and hid_open_report each return
 *     theirs before the next starts);
 *   - CIUKI_HID_POOL_INTERFACES interfaces' persistent objects (struct
 *     hid_device, input_dev and their bitmaps: 16 pages measured for the
 *     Logitech receiver's mouse interface, IFACE_PAGES = 20 with margin).
 * Past that, or when no reservation could be made, the PMM page-run path of
 * before remains the last resort and every use of it is logged. */
#define SLOT_PAGES 28u
#define IFACE_PAGES 20u
#define POOL_WANT_PAGES (SLOT_PAGES * CIUKI_HID_PARSER_SLOTS + IFACE_PAGES * CIUKI_HID_POOL_INTERFACES)
static uint8_t *pool_base;                 /* kernel virtual */
static uint32_t pool_phys, pool_pages;
static volatile uint32_t pool_map[(POOL_WANT_PAGES + 31u) / 32u];   /* 1 = page in use */
static uint32_t pool_hits, pool_fallbacks, pool_refused, pool_peak, pool_used;

/* Pages the memory map allows: at most 1/64 of the usable RAM pages (1.6 %;
 * 256 pages = 1 MiB on the 64 MiB scope target of hardware-baseline.md),
 * never above POOL_WANT_PAGES, at least one parser plus one interface when
 * the NORMAL zone can spare it, and always 1 MiB (256 pages) left free in
 * the zone. 0 = no reservation (the fallback alone). */
unsigned ciuki_hid_parser_budget(uint32_t usable_pages, uint32_t free_normal_pages)
{
    uint32_t n = usable_pages / 64u;
    if (n > POOL_WANT_PAGES) n = POOL_WANT_PAGES;
    if (n < SLOT_PAGES + IFACE_PAGES) n = SLOT_PAGES + IFACE_PAGES;
    while (n && n + 256u > free_normal_pages) n--;
    return n < SLOT_PAGES ? 0 : n;
}
void ciuki_hid_platform_reserve(void)
{
    if (pool_base) return;
    uint32_t usable = pmm_total_usable(), normal = pmm_zone_free(ZONE_NORMAL);
    uint32_t want = ciuki_hid_parser_budget(usable, normal);
    for (uint32_t n = want; n >= SLOT_PAGES; n -= n > SLOT_PAGES + IFACE_PAGES ? IFACE_PAGES : n) {
        uint32_t phys = pmm_alloc_normal_run(n);
        if (!phys) continue;
        mm_claim(phys, n, MM_KERNEL);
        pool_base = P2V(phys); pool_phys = phys; pool_pages = n;
        memset(pool_base, 0, (size_t)n * 4096u);
        break;
    }
    klog("[hid] parser pool pages=%u wanted=%u of=%u phys=%08x zone=NORMAL usable_pages=%u free_normal_before=%u%s",
         pool_pages, want, POOL_WANT_PAGES, pool_phys, usable, normal, pool_pages ? "" : " reason=no_contiguous_run");
}
void ciuki_hid_platform_stats(uint32_t *pages, uint32_t *hits, uint32_t *fallbacks, uint32_t *refused)
{
    if (pages) *pages = pool_pages;
    if (hits) *hits = pool_hits;
    if (fallbacks) *fallbacks = pool_fallbacks;
    if (refused) *refused = pool_refused;
}
static bool pool_claim(uint32_t pg)
{ uint32_t m = 1u << (pg & 31u); return !(__sync_fetch_and_or(&pool_map[pg >> 5], m) & m); }
static void pool_release(uint32_t pg)
{ __sync_fetch_and_and(&pool_map[pg >> 5], ~(1u << (pg & 31u))); }
/* First fit; each page is taken with an atomic bit set, so tasks need no lock
 * (a run that loses a page to a concurrent taker is rolled back, and retried
 * after the page that stopped it). */
static struct header *pool_take(uint32_t pages)
{
    if (!pool_base || pages > pool_pages) return NULL;
    for (uint32_t start = 0; start + pages <= pool_pages;) {
        uint32_t k = 0;
        while (k < pages && pool_claim(start + k)) k++;
        if (k == pages) {
            struct header *h = (struct header *)(void *)(pool_base + (size_t)start * 4096u);
            memset(h, 0, (size_t)pages * 4096u);   /* vzalloc semantics: a previous user's bytes are gone */
            h->pages = POOL_FLAG | pages; h->phys = start;
            pool_hits++;
            uint32_t used = __sync_add_and_fetch(&pool_used, pages);
            if (used > pool_peak) pool_peak = used;   /* statistics only */
            return h;
        }
        for (uint32_t j = 0; j < k; j++) pool_release(start + j);
        start += k + 1;
    }
    return NULL;
}
unsigned ciuki_hid_platform_peak(void) { return pool_peak; }
void *ciuki_hid_platform_alloc(size_t bytes)
{
    if (bytes > HID_PLATFORM_MAX) return NULL;   /* no HID object needs more than the parser */
    size_t total = bytes + sizeof(struct header);
    struct header *h;
    if (total <= KHEAP_MAX_REQUEST) {
        h = (kzalloc)(total);
        if (!h) return NULL;
        h->pages = 0; h->phys = 0;
    } else {
        uint32_t pages = (uint32_t)((total + 4095u) / 4096u);
        if ((h = pool_take(pages))) return h + 1;
        /* Last resort: no free run in the reservation, or none was made. */
        uint32_t phys = pages == 1 ? pmm_alloc() : pmm_alloc_contig(pages);
        pool_fallbacks++;
        klog("[hid] parser pool fallback bytes=%u pages=%u pool_pages=%u used=%u result=%s fallbacks=%u",
             (unsigned)bytes, pages, pool_pages, pool_used, phys ? "ok" : "no_memory", pool_fallbacks);
        if (!phys) { pool_refused++; return NULL; }
        mm_claim(phys, pages, MM_KERNEL);
        h = P2V(phys);
        memset(h, 0, (size_t)pages * 4096u);
        h->pages = pages; h->phys = phys;
    }
    return h + 1;
}
void ciuki_hid_platform_free(void *p)
{
    if (!p) return;
    struct header *h = (struct header *)p - 1;
    if (!h->pages) { kfree(h); return; }
    if (h->pages & POOL_FLAG) {
        uint32_t n = h->pages & ~POOL_FLAG, start = h->phys;
        __sync_fetch_and_sub(&pool_used, n);
        for (uint32_t i = 0; i < n; i++) pool_release(start + i);
        return;
    }
    uint32_t phys = h->phys, pages = h->pages;
    for (uint32_t i = 0; i < pages; i++) mm_free(phys + i * 4096u, MM_KERNEL);
}
void ciuki_hid_platform_log(const char *line) { klog("%s", line); }
uint64_t ciuki_hid_platform_ms(void) { return g_ticks; }
