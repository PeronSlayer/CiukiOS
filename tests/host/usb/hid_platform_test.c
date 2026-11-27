/* fx-phantomclick: the production HID platform allocator (usb/hid_platform.c,
 * patched only where it turns a physical page into a host pointer) under the
 * real Linux HID core. On the T23 (upd12a) ciuki_hid_create failed with
 * -ENOMEM on every receiver interface because the allocator refused the
 * 110832-byte struct hid_parser that hid_scan_report/hid_open_report take
 * with vzalloc; the receiver then ran on the fallback parser. The test builds
 * the Logitech receiver's mouse interface (the exact 148-byte capture) and
 * the boot mouse through the production allocator, sends a click and its
 * release, and checks that every page is returned.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/hid_linux.h>
#include "mouse_descriptor.h"

/* The kernel services hid_platform.c uses. A "physical page" number is
 * first[i] + k for page k of host region i. */
static uint8_t *region[64]; static uint32_t region_pages[64], first[64], freed[64], next_page = 16;
static unsigned regions_live, kheap_live, contig_requests;
static unsigned find(uint32_t page)
{
    for (unsigned i = 0; i < 64; i++) if (region[i] && page >= first[i] && page < first[i] + region_pages[i]) return i;
    abort();
}
void *host_p2v(uint32_t phys) { unsigned i = find(phys >> 12); return region[i] + (size_t)((phys >> 12) - first[i]) * 4096; }
uint32_t pmm_alloc_contig(uint32_t pages);
uint32_t pmm_alloc(void) { return pmm_alloc_contig(1); }
uint32_t pmm_alloc_contig(uint32_t pages)
{
    if (pages > 1) { contig_requests++; if (getenv("HID_PLAT_DBG")) fprintf(stderr, "contig %u\n", pages); }
    for (unsigned i = 0; i < 64; i++) if (!region[i]) {
        region[i] = calloc(pages, 4096); region_pages[i] = pages; first[i] = next_page; freed[i] = 0; regions_live++;
        next_page += pages + 1;
        return first[i] << 12;
    }
    return 0;
}
void pmm_free(uint32_t phys)
{
    unsigned i = find(phys >> 12);
    if (++freed[i] == region_pages[i]) { free(region[i]); region[i] = NULL; regions_live--; }
}
/* The boot reservation (pmm_alloc_normal_run) and the memory map figures. */
static unsigned normal_runs, normal_fail; static uint32_t usable_pages = 32768, free_normal = 28000;
uint32_t pmm_alloc_normal_run(uint32_t pages)
{
    normal_runs++;
    if (normal_fail) { normal_fail--; return 0; }
    return pmm_alloc_contig(pages);
}
uint32_t pmm_total_usable(void) { return usable_pages; }
uint32_t pmm_zone_free(int zone) { (void)zone; return free_normal; }
void *kzalloc(size_t n) { kheap_live++; return calloc(1, n); }
void kfree(void *p) { if (p) { kheap_live--; free(p); } }
static unsigned fallback_logs, pool_logs;
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    if (strstr(fmt, "parser pool fallback")) fallback_logs++;
    if (strstr(fmt, "parser pool pages")) pool_logs++;
    if (getenv("HID_LINUX_LOG")) { vprintf(fmt, ap); puts(""); }
    va_end(ap);
}
volatile uint64_t g_ticks;
#include "hid_platform_patched.c"

struct ev { int type; unsigned code; int value; };
static struct ev evs[64]; static unsigned nev;
static void sink(void *ctx, enum ciuki_hid_event type, unsigned code, int32_t value)
{
    (void)ctx;
    if (type == CIUKI_HID_EV_SYNC) return;
    assert(nev < 64); evs[nev++] = (struct ev){(int)type, code, value};
}
static int transport(void *ctx, uint8_t num, uint8_t *buf, size_t len, uint8_t rtype, int req)
{ (void)ctx; (void)rtype; if (req == 0x01) { memset(buf, 0, len); buf[0] = num; } (void)num; return (int)len; }
/* HID 1.11 Appendix E.10, the boot mouse. */
static const uint8_t boot_mouse[] = {
    0x05,0x01,0x09,0x02,0xa1,0x01,0x09,0x01,0xa1,0x00,0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,
    0x95,0x03,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x05,0x81,0x01,0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x81,
    0x25,0x7f,0x75,0x08,0x95,0x02,0x81,0x06,0xc0,0xc0};
static struct ciuki_hid *make(const uint8_t *d, unsigned n)
{
    struct ciuki_hid_params p = {.descriptor = d, .length = n, .vendor = 0x046d, .product = 0xc52b, .interface = 1,
                                 .boot_protocol = 2, .name = "platform", .raw_request = transport, .event = sink};
    struct ciuki_hid *h = NULL;
    int e = ciuki_hid_create(&h, &p);
    if (e) { fprintf(stderr, "ciuki_hid_create -> %d (the T23 value was -12)\n", e); abort(); }
    return h;
}
static unsigned buttons(int value)
{ unsigned c = 0; for (unsigned i = 0; i < nev; i++) c += evs[i].type == CIUKI_HID_EV_BUTTON && evs[i].value == value; return c; }
int main(void)
{
    /* The parser is bigger than the old 64 KiB bound. */
    void *big = ciuki_hid_platform_alloc(110832u);
    assert(big && contig_requests == 1);
    ciuki_hid_platform_free(big);
    assert(regions_live == 0 && !ciuki_hid_platform_alloc(HID_PLATFORM_MAX + 1u));
    contig_requests = 0;
    struct ciuki_hid *rx = make(receiver_mouse_descriptor, sizeof(receiver_mouse_descriptor));
    if (getenv("HID_PLAT_DBG")) { unsigned t = 0; for (unsigned i = 0; i < 64; i++) if (region[i]) t += region_pages[i]; fprintf(stderr, "receiver live pages %u\n", t); }
    assert(contig_requests >= 2);   /* hid_scan_report and hid_open_report: one parser each */
    for (unsigned i = 0; i < 64; i++) assert(!region[i] || region_pages[i] < 28);   /* the parser state is returned at once */
    const uint8_t press[] = {2, 1, 0, 0, 0, 0, 0, 0, 0, 0}, release[] = {2, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    nev = 0; ciuki_hid_report(rx, press, 7);
    assert(buttons(1) == 1 && buttons(0) == 0);
    nev = 0; ciuki_hid_report(rx, press, 7);   /* the same held report again: no new transition */
    assert(buttons(1) == 0 && buttons(0) == 0);
    nev = 0; ciuki_hid_report(rx, release, 7);
    assert(buttons(0) == 1 && buttons(1) == 0);
    ciuki_hid_destroy(rx);
    struct ciuki_hid *boot = make(boot_mouse, sizeof(boot_mouse));
    ciuki_hid_destroy(boot);
    assert(regions_live == 0 && kheap_live == 0);

    /* ---- the boot reservation, sized from the memory map ---- */
    assert(POOL_WANT_PAGES == 272);
    assert(ciuki_hid_parser_budget(32768, 28000) == 272);  /* 128 MiB: 1/64 = 512 pages, capped at what 4 parsers + 8 interfaces need */
    assert(ciuki_hid_parser_budget(16384, 14000) == 256);  /* 64 MiB scope target: 1/64 = 256 pages = 1 MiB */
    assert(ciuki_hid_parser_budget(8192, 7000) == 128);    /* 32 MiB */
    assert(ciuki_hid_parser_budget(4096, 3000) == 64);     /* 16 MiB */
    assert(ciuki_hid_parser_budget(2048, 1500) == 48);     /* 8 MiB: one parser and one interface */
    assert(ciuki_hid_parser_budget(2048, 200) == 0);       /* no room: the fallback alone */
    assert(ciuki_hid_parser_budget(32768, 300) == 44);     /* the zone keeps 1 MiB free: parser + one 16-page interface */

    /* Reservation refused at boot: no pool, the logged fallback carries it. */
    usable_pages = 32768; free_normal = 28000; normal_fail = 13; pool_logs = 0;
    ciuki_hid_platform_reserve();
    uint32_t pages, hits, fallbacks, refused;
    ciuki_hid_platform_stats(&pages, &hits, &fallbacks, &refused);
    if (getenv("HID_PLAT_DBG")) fprintf(stderr, "pages %u runs %u logs %u\n", pages, normal_runs, pool_logs);
    assert(pages == 0 && normal_runs == 13 && pool_logs == 1 && !pool_base);   /* 272, 252 ... 52, 32 */
    fallback_logs = 0;
    struct ciuki_hid *late = make(receiver_mouse_descriptor, sizeof(receiver_mouse_descriptor));
    assert(fallback_logs >= 2);   /* the old path is logged every time */
    ciuki_hid_destroy(late);
    assert(regions_live == 0);
    /* A smaller run is taken when the full one is refused. */
    normal_runs = 0; normal_fail = 2; pool_logs = 0;
    ciuki_hid_platform_reserve();
    ciuki_hid_platform_stats(&pages, &hits, &fallbacks, &refused);
    assert(pages == 232 && normal_runs == 3 && pool_logs == 1 && regions_live == 1);
    free(region[0]); region[0] = NULL; regions_live = 0; pool_base = NULL; pool_pages = 0;   /* test-only reset */

    /* The reservation proper: one run taken once, at boot. */
    normal_runs = 0; pool_logs = 0; fallback_logs = 0;
    ciuki_hid_platform_reserve();
    ciuki_hid_platform_stats(&pages, &hits, &fallbacks, &refused);
    assert(pages == 272 && normal_runs == 1 && pool_logs == 1 && regions_live == 1);
    ciuki_hid_platform_reserve();                          /* idempotent */
    assert(normal_runs == 1);
    contig_requests = 0;
    struct ciuki_hid *rx2 = make(receiver_mouse_descriptor, sizeof(receiver_mouse_descriptor));
    struct ciuki_hid *boot2 = make(boot_mouse, sizeof(boot_mouse));
    assert(contig_requests == 0 && fallback_logs == 0 && regions_live == 1);   /* no PMM request at attach time */
    assert(ciuki_hid_platform_peak() <= SLOT_PAGES + IFACE_PAGES);   /* parser + the receiver's 16 pages */
    nev = 0; ciuki_hid_report(rx2, press, 7);
    assert(buttons(1) == 1);
    ciuki_hid_destroy(rx2); ciuki_hid_destroy(boot2);

    /* The sized worst case: 8 interfaces alive and a parser on each of the 4 host workers. */
    struct ciuki_hid *live[CIUKI_HID_POOL_INTERFACES];
    for (unsigned i = 0; i < CIUKI_HID_POOL_INTERFACES; i++) live[i] = make(receiver_mouse_descriptor, sizeof(receiver_mouse_descriptor));
    void *held[CIUKI_HID_PARSER_SLOTS];
    for (unsigned i = 0; i < CIUKI_HID_PARSER_SLOTS; i++) {
        held[i] = ciuki_hid_platform_alloc(110832u);
        assert(held[i]);
        for (unsigned j = 0; j < 110832u; j += 4093) assert(((uint8_t *)held[i])[j] == 0);
        memset(held[i], 0xA5, 110832u);
    }
    assert(contig_requests == 0 && fallback_logs == 0 && regions_live == 1);   /* nothing left the reservation */
    contig_requests = 0;
    void *extra = ciuki_hid_platform_alloc(110832u);       /* beyond the reservation: the logged last resort */
    assert(extra && contig_requests == 1 && fallback_logs == 1 && regions_live == 2);
    ciuki_hid_platform_free(extra);
    assert(regions_live == 1);
    ciuki_hid_platform_free(held[1]);
    void *again = ciuki_hid_platform_alloc(110832u);       /* reuses the freed run, zeroed again */
    assert(again == held[1] && fallback_logs == 1);
    for (unsigned j = 0; j < 110832u; j += 4093) assert(((uint8_t *)again)[j] == 0);
    ciuki_hid_platform_free(again);
    for (unsigned i = 0; i < CIUKI_HID_PARSER_SLOTS; i++) if (i != 1) ciuki_hid_platform_free(held[i]);
    for (unsigned i = 0; i < CIUKI_HID_POOL_INTERFACES; i++) ciuki_hid_destroy(live[i]);
    assert(kheap_live == 0 && regions_live == 1 && pool_used == 0);   /* the permanent run is never returned */
    ciuki_hid_platform_stats(&pages, &hits, &fallbacks, &refused);
    assert(refused == 0);
    for (unsigned i = 0; i < 64; i++) if (region[i]) { free(region[i]); region[i] = NULL; }
    puts("PASS fx-phantomclick HID platform: the real Linux HID core builds receiver and boot mouse through the production allocator "
         "(boot-reserved HID pool sized from the memory map, no PMM request at attach, 8 interfaces + 4 parsers fit, logged last-resort fallback), no page or heap leak");
    return 0;
}
