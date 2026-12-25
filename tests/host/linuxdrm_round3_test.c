/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3: host tests of the shared Linux DRM layer's TTM,
 * page/DMA, AGP, IRQ/vblank and firmware services
 * (docs/design/gpu-platform-complete.md sections 4.3-4.9), built by
 * tests/host/test_linuxdrm.py from the same objects as the kernel layer.
 *
 * The platform is a model of the kernel's:
 *  - RAM: a 64 MiB memfd arena with fake bus addresses from 8 MiB; runs
 *    from the top for 32-bit requests and from the bottom for lower DMA
 *    limits (so a 24-bit mask can be refused or served); a run-size cap
 *    forces ttm_pool's order fallback; vmap maps the same memfd pages at a
 *    fresh address (real aliasing, as a kernel page-table mapping);
 *    set_caching records each page's attribute and checks pages come back
 *    write-back when freed;
 *  - interrupts: irq_save/irq_restore block/unblock SIGUSR1 and SIGALRM
 *    (the uniprocessor kernel's interrupt masking), the line is SIGUSR1
 *    (raise(): delivered at once, or at the unmasking), whose handler is
 *    the chain member calling linuxdrm_irq; an ITIMER_REAL stress runs the
 *    hardware and the line asynchronously against the thread; malloc/free
 *    mask them as the kernel heap does (irq_save);
 *  - AGP: a bridge with a 16384-entry GATT; firmware: an image table with
 *    a good file, a hash mismatch and missing names.
 * Modes: "main" (everything), "irqbug" (a BUG in the handler). */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>
#include <linux/types.h>
#include <asm/ioctl.h>
#include "third_party/linux-drm-6.1.100/include/uapi/drm/drm.h"
#include "src/kernel/drivers/video/linuxdrm/linuxdrm.h"
#include "tests/host/linuxdrm/round3_test.h"

extern const struct linuxdrm_module ciuki_r3_ttm_module, ciuki_r3_ttm_dma_module, ciuki_r3_agp_module,
    ciuki_r3_irq_module, ciuki_r3_irq_threaded_module;

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static int linux_fail_line;
void ciuki_r3_fail(const char *what, int line)
{
    fprintf(stderr, "FAIL round3_driver.c:%d: %s\n", line, what);
    linux_fail_line = line;
}
#define RUN(fn, arg) do { int __r = linuxdrm_call((fn), (arg)); if (__r) { fprintf(stderr, "FAIL %s: %d\n", #fn, __r); exit(1); } } while (0)

/* ---- masking (the kernel's irq_save) -------------------------------------- */
static sigset_t irq_signals;
static unsigned long long saves;
static unsigned long p_irq_save(void *c)
{
    (void)c;
    sigset_t old;
    sigprocmask(SIG_BLOCK, &irq_signals, &old);
    saves++;
    return sigismember(&old, SIGUSR1) ? 1ul : 0ul;
}
static void p_irq_restore(void *c, unsigned long f)
{
    (void)c;
    if (!f) sigprocmask(SIG_UNBLOCK, &irq_signals, NULL);
}

/* ---- clock, log, heap ------------------------------------------------------- */
static volatile uint64_t clock_ns = 1000000000ull;
static uint64_t steps;
static char last_log[256];
static unsigned logs;
static int async_mode;
static unsigned heap_calls, heap_fail_at;
static void *p_alloc(void *c, size_t n)
{
    unsigned long f = p_irq_save(c);
    void *p = ++heap_calls == heap_fail_at ? NULL : malloc(n);
    p_irq_restore(c, f);
    return p;
}
static void p_free(void *c, void *p)
{
    unsigned long f = p_irq_save(c);
    free(p);
    p_irq_restore(c, f);
}
static linuxdrm_u64 p_now(void *c) { (void)c; return clock_ns; }
static void p_delay(void *c, unsigned us) { (void)c; clock_ns += us * 1000ull; }
static void p_log(void *c, const char *line)
{
    (void)c;
    logs++;
    snprintf(last_log, sizeof(last_log), "%s", line);
    if (getenv("LINUXDRM_TEST_VERBOSE") || strstr(line, "BUG") || strstr(line, "WARN"))
        printf("  [layer] %s\n", line);
}

/* ---- RAM arena ------------------------------------------------------------- */
#define ARENA_PAGES 16384u
#define BUS_BASE 0x00800000u
static int memfd = -1;
static unsigned char *arena;
static unsigned char used[ARENA_PAGES];
static signed char caching[ARENA_PAGES];
static unsigned max_run = 1024, runs_alloc, runs_freed, caching_calls[3], freed_not_wb, vmaps_live, vmaps_made;
static unsigned long long low_requests;

static void arena_init(void)
{
    memfd = memfd_create("ciuki-ram", 0);
    CHECK(memfd >= 0 && !ftruncate(memfd, (off_t)ARENA_PAGES * 4096));
    arena = mmap(NULL, (size_t)ARENA_PAGES * 4096, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
    CHECK(arena != MAP_FAILED);
}

static void *p_dma_alloc_run(void *c, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    (void)c;
    if (!pages || pages > max_run) return NULL;
    uint32_t top = limit >= BUS_BASE + ARENA_PAGES * 4096u - 1 ? ARENA_PAGES : (limit < BUS_BASE ? 0 : (limit - BUS_BASE + 1) / 4096);
    if (top < pages) return NULL;
    bool low = limit < 0xffffffffu;
    if (low) low_requests++;
    for (uint32_t k = 0; k + pages <= top; k++) {
        uint32_t i = low ? k : top - pages - k;
        bool free_run = true;
        for (uint32_t j = 0; j < pages && free_run; j++) free_run = !used[i + j];
        if (!free_run) continue;
        for (uint32_t j = 0; j < pages; j++) { used[i + j] = 1; caching[i + j] = 0; }
        memset(arena + (size_t)i * 4096, 0, (size_t)pages * 4096);
        *bus = BUS_BASE + i * 4096u;
        runs_alloc++;
        return arena + (size_t)i * 4096;
    }
    return NULL;
}

static void p_dma_free_run(void *c, void *virt, uint32_t bus, uint32_t pages)
{
    (void)c;
    uint32_t i = (uint32_t)(((unsigned char *)virt - arena) / 4096);
    CHECK(bus == BUS_BASE + i * 4096u && i + pages <= ARENA_PAGES);
    for (uint32_t j = 0; j < pages; j++) {
        CHECK(used[i + j]);
        if (caching[i + j]) freed_not_wb++;
        used[i + j] = 0;
    }
    runs_freed++;
}

static void *p_vmap(void *c, void *const *pages, const uint32_t *bus, uint32_t count, int cach)
{
    (void)c; (void)cach;
    unsigned char *va = mmap(NULL, (size_t)count * 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(va != MAP_FAILED);
    for (uint32_t i = 0; i < count; i++) {
        CHECK((unsigned char *)pages[i] == arena + (bus[i] - BUS_BASE));
        void *m = mmap(va + (size_t)i * 4096, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, memfd,
                       (off_t)(bus[i] - BUS_BASE));
        CHECK(m == va + (size_t)i * 4096);
    }
    vmaps_live++;
    vmaps_made++;
    return va;
}

static void p_vunmap(void *c, void *map, uint32_t count)
{
    (void)c;
    CHECK(!munmap(map, (size_t)count * 4096));
    vmaps_live--;
}

/* Round 6 (N7): a CPU without PAT: write-combining requests answer
 * LINUXDRM_CACHING_KEPT_WB and leave the pages write-back. */
static int no_pat;
static unsigned kept_wb_calls;
static int p_set_caching(void *c, void *virt, uint32_t bus, uint32_t pages, int mode)
{
    (void)c;
    if (no_pat && mode == LINUXDRM_CACHING_WC) { kept_wb_calls++; return LINUXDRM_CACHING_KEPT_WB; }
    uint32_t i = (bus - BUS_BASE) / 4096;
    CHECK((unsigned char *)virt == arena + (size_t)i * 4096 && i + pages <= ARENA_PAGES && mode >= 0 && mode <= 2);
    for (uint32_t j = 0; j < pages; j++) caching[i + j] = (signed char)mode;
    caching_calls[mode]++;
    return 0;
}

static linuxdrm_u64 p_ram(void *c) { (void)c; return 128ull << 20; }

/* ---- interrupts ---------------------------------------------------------------- */
static struct linuxdrm_device *dev;
static int attach_result;
static unsigned attached, detach_refusals, wakes;
static unsigned long long irqs_delivered, irqs_claimed;
static int p_irq_attach(void *c, uint32_t irq) { (void)c; if (attach_result) return attach_result; attached = irq; return 0; }
static int p_irq_detach(void *c, uint32_t irq)
{
    (void)c;
    if (detach_refusals) { detach_refusals--; return -EBUSY; }
    CHECK(attached == irq);
    attached = 0;
    return 0;
}
static void p_wake(void *c) { (void)c; wakes++; }

/* The chain member (IRQ context). */
static void line_handler(int sig)
{
    (void)sig;
    irqs_delivered++;
    /* Round 6: the platform's chain member enters the active device (the
     * one being bound during its probe, else the bound one), as
     * src/kernel/drivers/video/linuxdrm/irq_kernel.c lk_handler does. */
    if (attached && linuxdrm_irq(linuxdrm_active())) irqs_claimed++;
}

static void assert_line(unsigned bits)
{
    ciuki_r3_hw.status |= bits;
    if (attached) raise(SIGUSR1);
}

/* The hardware model at each wait step (interrupt and polled modes): a
 * vblank every 16 steps while enabled, the emitted fences completed
 * 8 steps after each other; the TTM test's GPU. */
static unsigned fence_emitted, hw_period;
static void hw_step(void)
{
    if (async_mode) return;
    hw_period++;
    if ((ciuki_r3_hw.enable & R3_HW_VBLANK) && hw_period % 16 == 0) assert_line(R3_HW_VBLANK);
    if (hw_period % 8 == 0 && (int)(fence_emitted - ciuki_r3_hw.fence_done) > 0) {
        ciuki_r3_hw.fence_done++;
        assert_line(R3_HW_FENCE);
    }
}

static void p_step(void *c)
{
    (void)c;
    clock_ns += async_mode ? 1000 : 50000;
    steps++;
    hw_step();
    ciuki_r3_ttm_gpu_step();
}

/* The asynchronous stress: the timer is the hardware and the line. */
static void timer_handler(int sig)
{
    (void)sig;
    if ((int)(fence_emitted - ciuki_r3_hw.fence_done) > 0) { ciuki_r3_hw.fence_done++; ciuki_r3_hw.status |= R3_HW_FENCE; }
    if (ciuki_r3_hw.enable & R3_HW_VBLANK) ciuki_r3_hw.status |= R3_HW_VBLANK;
    line_handler(SIGUSR1);
}

/* ---- firmware image ------------------------------------------------------------ */
static unsigned char fw_data[3000];
static int fw_cookies;
static int p_firmware(void *c, const char *name, const void **data, size_t *bytes, void **cookie)
{
    (void)c;
    if (!strcmp(name, "ciuki/bad.bin")) return -EBADMSG;
    if (strcmp(name, "ciuki/r3_cp.bin")) return -ENOENT;
    *data = fw_data;
    *bytes = sizeof(fw_data);
    *cookie = &fw_cookies;
    fw_cookies++;
    return 0;
}
static void p_firmware_release(void *c, void *cookie) { (void)c; CHECK(cookie == &fw_cookies); fw_cookies--; }

/* ---- AGP bridge ------------------------------------------------------------------ */
#define GATT_ENTRIES 16384u
static uint32_t gatt[GATT_ENTRIES];
static struct { int used, bound; uint32_t pages, start, bound_pages; } agp_mem[64];
static int agp_acquired;
static uint32_t agp_mode_enabled, agp_current;
static int a_acquire(void *c) { (void)c; if (agp_acquired) return -EBUSY; agp_acquired = 1; return 0; }
static void a_release(void *c) { (void)c; CHECK(agp_acquired); agp_acquired = 0; }
static int a_info(void *c, struct linuxdrm_agp_info *i)
{
    (void)c;
    memset(i, 0, sizeof(*i));
    i->mode = 0x1f000203u;
    i->aperture_base = 0xe0000000u;
    i->aperture_bytes = 64u << 20;
    i->max_memory_pages = 4096;
    i->current_memory_pages = agp_current;
    i->vendor = 0x8086; i->device = 0x1130;
    i->version_major = 2; i->version_minor = 0;
    return 0;
}
static int a_enable(void *c, uint32_t mode) { (void)c; agp_mode_enabled = mode; return 0; }
static int a_alloc(void *c, uint32_t pages, int cached, uint32_t *handle)
{
    (void)c; (void)cached;
    for (uint32_t h = 1; h < 64; h++) if (!agp_mem[h].used) {
        agp_mem[h].used = 1; agp_mem[h].pages = pages; agp_current += pages; *handle = h; return 0;
    }
    return -ENOMEM;
}
static int a_bind(void *c, uint32_t h, uint32_t start, const uint32_t *bus, uint32_t pages)
{
    (void)c;
    if (h >= 64 || !agp_mem[h].used || agp_mem[h].bound || pages > agp_mem[h].pages || start + pages > GATT_ENTRIES)
        return -EINVAL;
    for (uint32_t i = 0; i < pages; i++) if (gatt[start + i]) return -EBUSY;
    for (uint32_t i = 0; i < pages; i++) gatt[start + i] = bus[i] | 1u;
    agp_mem[h].bound = 1; agp_mem[h].start = start; agp_mem[h].bound_pages = pages;
    return 0;
}
static int a_unbind(void *c, uint32_t h)
{
    (void)c;
    if (h >= 64 || !agp_mem[h].bound) return -EINVAL;
    for (uint32_t i = 0; i < agp_mem[h].bound_pages; i++) gatt[agp_mem[h].start + i] = 0;
    agp_mem[h].bound = 0;
    return 0;
}
static void a_free(void *c, uint32_t h) { (void)c; CHECK(h < 64 && agp_mem[h].used && !agp_mem[h].bound); agp_current -= agp_mem[h].pages; agp_mem[h].used = 0; }
static unsigned agp_flushes;
static int a_flush(void *c) { (void)c; agp_flushes++; return 0; }
static const struct linuxdrm_agp agp_seam = { NULL, a_acquire, a_release, a_info, a_enable, a_alloc, a_bind, a_unbind, a_free,
                                              a_flush };

/* fx-r300 round 8 (D24): the platform's freeable device-memory ioremap
 * (the kernel: core/vmm.c vmm_ioremap), into a host area standing for the
 * owner's unmapped BAR 1. */
static unsigned char bar1_area[2 * 4096];
static struct { linuxdrm_u64 bus; uint32_t bytes; int caching, live; unsigned maps, unmaps; } pio;
static void *p_ioremap(void *c, linuxdrm_u64 bus, uint32_t bytes, int caching, int *applied)
{
    (void)c;
    if (pio.live || (bus & 4095u) + bytes > sizeof(bar1_area)) return NULL;
    pio.bus = bus; pio.bytes = bytes; pio.caching = caching; pio.live = 1; pio.maps++;
    /* Query tests: actual platform result may strengthen WC to UC, or
     * lack usable metadata. Mapping still exists until its paired unmap. */
    *applied = bus == 0xd8003010ull ? LINUXDRM_CACHING_UC :
               bus == 0xd8004010ull ? LINUXDRM_CACHING_CACHED :
               bus == 0xd8005010ull ? 99 : caching;
    return bar1_area + (bus & 4095u);
}
static void p_iounmap(void *c, void *mapping, uint32_t bytes)
{
    (void)c;
    CHECK(pio.live && mapping == bar1_area + (pio.bus & 4095u) && bytes == pio.bytes);
    pio.live = 0; pio.unmaps++;
}

static const struct linuxdrm_platform platform = {
    .alloc = p_alloc, .free = p_free, .now_ns = p_now, .delay_us = p_delay, .step = p_step, .log = p_log,
    .dma_alloc_run = p_dma_alloc_run, .dma_free_run = p_dma_free_run, .vmap = p_vmap, .vunmap = p_vunmap,
    .set_caching = p_set_caching, .ram_bytes = p_ram,
    .irq_attach = p_irq_attach, .irq_detach = p_irq_detach, .irq_save = p_irq_save, .irq_restore = p_irq_restore,
    .wake = p_wake, .firmware = p_firmware, .firmware_release = p_firmware_release, .agp = &agp_seam,
    .ioremap = p_ioremap, .iounmap = p_iounmap,
};

/* ---- the calling process's memory and the transport (as linuxdrm_test.c) ---- */
#define UBASE 0x10000000u
static unsigned char umem[1u << 16];
static uint32_t ubrk = UBASE;
static int u_read(void *ctx, void *dst, uint32_t a, uint32_t n)
{
    (void)ctx;
    if (a < UBASE || n > sizeof(umem) || a - UBASE > sizeof(umem) - n) return -14;
    memcpy(dst, umem + (a - UBASE), n);
    return 0;
}
static int u_write(void *ctx, uint32_t a, const void *src, uint32_t n)
{
    (void)ctx;
    if (a < UBASE || n > sizeof(umem) || a - UBASE > sizeof(umem) - n) return -14;
    memcpy(umem + (a - UBASE), src, n);
    return 0;
}
/* struct linuxdrm_user carries 64-bit addresses (N-S1); this harness's
 * memory lies below 4 GiB. */
static int u_read64(void *ctx, void *dst, linuxdrm_u64 a, uint32_t n)
{ return a > UINT32_MAX ? -14 : u_read(ctx, dst, (uint32_t)a, n); }
static int u_write64(void *ctx, linuxdrm_u64 a, const void *src, uint32_t n)
{ return a > UINT32_MAX ? -14 : u_write(ctx, (uint32_t)a, src, n); }
static const struct linuxdrm_user user = { NULL, u_read64, u_write64 };
static uint32_t ualloc(uint32_t n)
{
    uint32_t a = ubrk;
    ubrk += (n + 15u) & ~15u;
    if (ubrk - UBASE > sizeof(umem)) { ubrk = UBASE; a = ubrk; ubrk += (n + 15u) & ~15u; }
    memset(umem + (a - UBASE), 0, n);
    return a;
}
static void *uptr(uint32_t a) { return umem + (a - UBASE); }
static int xioctl(struct linuxdrm_file *f, uint32_t cmd, uint32_t uaddr)
{
    uint32_t n = _IOC_SIZE(cmd);
    unsigned char k[4096];
    if (n && u_read(NULL, k, uaddr, n)) return -14;
    int e = linuxdrm_ioctl(f, cmd, n ? k : NULL, n, n ? uaddr : 0, &user);
    uint32_t out = linuxdrm_ioctl_out(dev, cmd, n);
    if (out) CHECK(!u_write(NULL, uaddr, k, out));
    return e;
}
static struct linuxdrm_stats stats(void) { struct linuxdrm_stats s; linuxdrm_get_stats(dev, &s); return s; }
/* After an unbind the device is freed: the harness forgets it. */
static void unbind(void) { CHECK(!linuxdrm_unbind(dev)); dev = NULL; }

/* ---- owners -------------------------------------------------------------------- */
static unsigned char *vram_bar;
static struct linuxdrm_owner ttm_owner(void)
{
    struct linuxdrm_owner o = { .size = sizeof(o), .name = "0000:01:00.0", .vendor = 0x1002, .device = 0x5960 };
    o.bar[0] = 0xd0000000u; o.bar_bytes[0] = 8u << 20; o.bar_map[0] = vram_bar;
    o.bar[1] = 0xd8000000u; o.bar_bytes[1] = 1u << 20;   /* fx-r300 round 8: no bar_map, no io_map */
    o.vram_first = 2u << 20; o.vram_bytes = 1u << 20;
    o.ram_budget = 16u << 20;
    return o;
}

/* ---- TTM ------------------------------------------------------------------------ */
static void ttm_tests(void)
{
    struct linuxdrm_owner o = ttm_owner();
    struct r3_ttm_report rep = {0};
    unsigned wb_before = caching_calls[0];
    uint64_t live0 = stats().allocations_live;
    CHECK(!linuxdrm_bind(&ciuki_r3_ttm_module, &o, &dev));
    linuxdrm_u64 bus = 99;
    int applied = 99;
    CHECK(linuxdrm_iomap_query(vram_bar, 1, &bus, &applied) == -19 && bus == 99 && applied == 99);
    struct linuxdrm_stats s = stats();
    CHECK(s.pages_live == 1);                         /* the dummy read page */
    uint64_t shmem_allocs = s.allocations_live;
    unsigned shmem_pages = s.pages_live;
    heap_calls = 0;
    RUN(ciuki_r3_shmem, NULL);
    unsigned shmem_calls = heap_calls;
    unsigned shmem_refused = 0;
    for (unsigned ordinal = 1; ordinal <= shmem_calls; ordinal++) {
        heap_calls = 0; heap_fail_at = ordinal;
        int error = linuxdrm_call(ciuki_r3_shmem, NULL);
        heap_fail_at = 0;
        /* XArray may retry its allocation; either a real ENOMEM or a
         * completed operation is valid, with the same final balance. */
        CHECK(error == -ENOMEM || error == 0);
        if (error == -ENOMEM) shmem_refused++;
        CHECK(stats().allocations_live == shmem_allocs && stats().pages_live == shmem_pages);
        RUN(ciuki_r3_shmem, NULL);
    }
    CHECK(shmem_refused);
    unsigned saved_run = max_run; max_run = 0;
    CHECK(linuxdrm_call(ciuki_r3_shmem, NULL) == -ENOMEM);
    max_run = saved_run;
    CHECK(stats().allocations_live == shmem_allocs && stats().pages_live == shmem_pages);
    RUN(ciuki_r3_shmem, NULL);
    printf("resident shmem: cached page identity, zeroing, dirty/write/truncate, references beyond last fput, "
           "%u allocation injections (%u ENOMEM) and PMM refusal with complete cleanup/retry PASS\n",
           shmem_calls, shmem_refused);
    RUN(ciuki_r3_ttm_basic, &rep);
    printf("TTM (drivers/gpu/drm/ttm, unchanged): SYSTEM -> TT (GART entries = pool DMA addresses) -> VRAM "
           "(CPU copy into the owner's BAR at heap offset 0x%x) -> SYSTEM -> TT, contents kept; 3-page kmap %s PASS\n",
           rep.vram_offset, rep.sys_vmapped ? "through the platform vmap (two runs)" : "linear (one run)");
    RUN(ciuki_r3_ttm_evict, &rep);
    printf("TTM eviction: full VRAM heap evicts the LRU object to TT with its contents (%u), pinned objects "
           "stay, no room -> %d PASS\n", rep.evicted, rep.pinned_refusal);
    unsigned wc_before = caching_calls[1];
    RUN(ciuki_r3_ttm_wc, &rep);
    CHECK(caching_calls[1] > wc_before);
    s = stats();
    unsigned live = s.pages_live;
    unsigned long freed = linuxdrm_shrink(1000);
    s = stats();
    CHECK(freed == rep.pooled && s.pages_live == live - rep.pooled && caching_calls[0] > wb_before && !freed_not_wb);
    printf("ttm_pool write-combined pages: set_caching(WC) on allocation, %u pages kept by the pool at free, "
           "linuxdrm_shrink -> ttm_pool shrinker freed %lu (back to write-back) PASS\n", rep.pooled, freed);
    RUN(ciuki_r3_ttm_execbuf, &rep);
    printf("ttm_execbuf_util reserve/fence, ttm_bo_wait (no_wait -EBUSY, then bounded), fence-delayed destroy "
           "(%s) completed by the device's delayed work PASS\n", rep.delayed_pending ? "pending" : "immediate");
    max_run = 1;
    unsigned made = vmaps_made;
    RUN(ciuki_r3_ttm_vmap, &rep);
    max_run = 1024;
    CHECK(rep.vmap_runs == 8 && vmaps_made > made && !vmaps_live);
    printf("order fallback: 8 one-page runs (platform refuses larger), ttm_bo_kmap and ttm_bo_vmap through the "
           "platform vmap (aliased pages), writes land in the pages PASS\n");
    RUN(ciuki_r3_ttm_fault, &rep);
    printf("client-mapping faults (ttm_bo_mmap_obj, upstream ttm_bo_vm_fault): %u pages reported to the collector, "
           "TT = the object's page frames (cached), VRAM = BAR frames (WC); outside a request SIGBUS PASS\n",
           rep.fault_pages);
    RUN(ciuki_r3_ttm_limits, &rep);
    CHECK(rep.coherent_bus < (1u << 24) && low_requests);
    /* fx-r300 round 8 (D24): BAR 1 (not mapped by the owner, no io_map) went
     * through the platform's ioremap, only the range asked for, WC then UC,
     * each given back; a cached request never reached it. */
    CHECK(pio.maps == 2 && pio.unmaps == 2 && !pio.live && pio.bus == 0xd8000000u + 0x2000u + 0x10u &&
          pio.bytes == 64 && pio.caching == LINUXDRM_CACHING_UC && bar1_area[0x10] == 0x5a);
    printf("limits: object beyond the 16 MiB page budget -> %d; dma_set_mask 20-bit -EIO; 24-bit coherent "
           "allocation at bus 0x%x; dma_map_page above the mask refused; ioremap only inside the owner's BARs (fx-r300 "
           "round 8: a BAR the owner does not map through the platform's freeable ioremap, WC/UC, cached refused) PASS\n",
           rep.budget_refusal, rep.coherent_bus);
    RUN(ciuki_r3_iomap_queries, NULL);
    puts("I/O mapping query: platform/owner/BAR provenance, actual UC/WC, range/stale/loss/quarantine checks and unchanged failure outputs PASS");
    RUN(ciuki_r3_ttm_kernel_bo, NULL);
    printf("kernel-owned command memory (round 5, amendment 8): a ttm_bo_type_kernel object has no mmap offset "
           "(no client MAP can name it), kmapped in TT, VRAM and SYSTEM with its contents kept PASS\n");
    unbind();
    s = stats();
    CHECK(s.pages_live == 0 && s.runs_live == 0 && s.vmaps_live == 0 && s.ioremaps_live == 0 && !vmaps_live);
    /* The first bind fills the radix-tree preload pool (lib/radix-tree.c
     * radix_tree_preloads: drm_minor_alloc's idr_preload keeps up to
     * RADIX_TREE_PRELOAD_SIZE = 11 nodes per CPU, as Linux does), and the
     * task keeps its pid object: the strict leak checks are the later
     * bind/unbind cycles. */
    CHECK(s.allocations_live <= live0 + 1 + 11);
    CHECK(runs_alloc == runs_freed);
    printf("unbind: every page run back to the platform (%u runs allocated and freed; ttm_device_fini -> "
           "ttm_global_release), no vmap or ioremap left PASS\n", runs_freed);

    o = ttm_owner();
    live0 = stats().allocations_live;
    CHECK(!linuxdrm_bind(&ciuki_r3_ttm_dma_module, &o, &dev));
    RUN(ciuki_r3_ttm_dma_alloc, &rep);
    unbind();
    s = stats();
    CHECK(s.pages_live == 0 && s.allocations_live == live0 && runs_alloc == runs_freed);
    printf("ttm_pool use_dma_alloc: dma_alloc_attrs runs, virt_to_page, DMA addresses into the GART; unbind leaves "
           "no page and no allocation (%llu before bind, %llu after) PASS\n", (unsigned long long)live0,
           (unsigned long long)s.allocations_live);
}

static unsigned gatt_entry(void *ctx, unsigned page) { (void)ctx; return page < GATT_ENTRIES ? gatt[page] : 0; }

static void agp_tests(void)
{
    struct linuxdrm_owner o = ttm_owner();
    struct r3_agp_report rep = { .gatt_after_unbind = gatt_entry };
    uint64_t live0 = stats().allocations_live;
    CHECK(!linuxdrm_bind(&ciuki_r3_agp_module, &o, &dev));
    CHECK(agp_acquired && agp_mode_enabled == 0x1f000203u);
    RUN(ciuki_r3_agp, &rep);
    CHECK(rep.direct_ok && rep.unbinds >= 1);
    /* The bound pages were in the GATT (checked against the bus addresses
     * the test kept); round 5 (N8, patch 0001): the move back into TT
     * entered every page again at the new place, twice, and the object
     * destroyed while bound left no agp_memory (checked below). */
    CHECK(rep.rebind_gatt != 0 && rep.rebind_bound == 1 && rep.rebind_pages_ok && rep.rebind_twice_ok);
    CHECK(agp_flushes == 1);                       /* flush_agp_cache() from the module */
    for (unsigned i = 0; i < GATT_ENTRIES; i++) CHECK(!gatt[i]);     /* unbound: cleared */
    unbind();
    CHECK(!agp_acquired && agp_current == 0 && stats().allocations_live == live0 && !stats().pages_live);
    for (unsigned h = 0; h < 64; h++) CHECK(!agp_mem[h].used);
    printf("AGP (ttm_agp_backend.c with the listed patch 0001 over the layer's agp_*): find/acquire/copy_info/enable, "
           "a TT object bound at GATT page %u with its %u page bus addresses, unbound on leaving TT, bound again at "
           "page %u after TT -> SYSTEM -> TT (twice, contents kept, N8), destroyed while bound without a leaked "
           "agp_memory; user types only, bridge limit, double bind -EINVAL, free unbinds; bridge released at unbind "
           "PASS\n", rep.bound_start, rep.bound_pages, rep.rebind_start);
}

/* Round 6 (lead decision N7): without PAT the AGP TT pages stay write-back
 * (the layer records them cached), and while they are bound every client
 * request first writes the CPU caches back (flush_agp_cache through the
 * seam); with nothing bound, no write-back. */
static void agp_wb_tests(void)
{
    struct linuxdrm_owner o = ttm_owner();
    struct linuxdrm_file *f;
    /* The global write-combined pools of ttm_pool keep pages the earlier
     * cases made WC (with PAT): emptied first, so this case's pages are
     * new (a CPU never loses PAT). */
    (void)linuxdrm_shrink(~0ul);
    no_pat = 1;
    unsigned kept0 = kept_wb_calls;
    CHECK(!linuxdrm_bind(&ciuki_r3_agp_module, &o, &dev));
    int hold = 1;
    RUN(ciuki_r3_agp_hold, &hold);
    CHECK(kept_wb_calls > kept0 && stats().caching_kept_wb >= 1);
    CHECK(!linuxdrm_open(dev, 78, 0, &f));
    uint32_t va = ualloc(sizeof(struct drm_version));
    unsigned flushes = agp_flushes;
    uint32_t coherence = stats().agp_coherence_flushes;
    CHECK(!xioctl(f, DRM_IOCTL_VERSION, va));
    CHECK(agp_flushes == flushes + 1 && stats().agp_coherence_flushes == coherence + 1);
    hold = 0;
    RUN(ciuki_r3_agp_hold, &hold);
    flushes = agp_flushes;
    CHECK(!xioctl(f, DRM_IOCTL_VERSION, va));
    CHECK(agp_flushes == flushes);                 /* nothing bound: no write-back */
    CHECK(!linuxdrm_close(f));
    unbind();
    (void)linuxdrm_shrink(~0ul);                   /* its write-back pages leave the WC pools */
    no_pat = 0;
    printf("AGP without PAT (N7): the write-combined TT pages stay write-back (recorded cached, never UC-), a client "
           "request while they are bound writes the CPU caches back first, none once unbound PASS\n");
}

/* ---- IRQ, vblank, firmware -------------------------------------------------------- */
static struct linuxdrm_owner irq_owner(uint32_t irq)
{
    struct linuxdrm_owner o = { .size = sizeof(o), .name = "0000:01:00.0", .vendor = 0x1002, .device = 0x5159 };
    o.irq = irq;
    o.ram_budget = 4u << 20;
    return o;
}

static uint32_t emit_fence(struct linuxdrm_file *f)
{
    uint32_t a = ualloc(sizeof(struct drm_ciukir3_fence));
    CHECK(!xioctl(f, DRM_IOCTL_CIUKIR3_FENCE, a));
    fence_emitted = ((struct drm_ciukir3_fence *)uptr(a))->seq;
    return fence_emitted;
}

static int64_t wait_fence(struct linuxdrm_file *f, uint32_t cmd, uint32_t seq, uint32_t ms)
{
    uint32_t a = ualloc(sizeof(struct drm_ciukir3_wait));
    struct drm_ciukir3_wait *w = uptr(a);
    w->seq = seq;
    w->timeout_ms = ms;
    CHECK(!xioctl(f, cmd, a));
    return ((struct drm_ciukir3_wait *)uptr(a))->result;
}

static union drm_wait_vblank wait_vblank(struct linuxdrm_file *f, uint32_t type, uint32_t seq, uint64_t signal, int *err)
{
    uint32_t a = ualloc(sizeof(union drm_wait_vblank));
    union drm_wait_vblank *v = uptr(a);
    v->request.type = type;
    v->request.sequence = seq;
    v->request.signal = (unsigned long)signal;
    *err = xioctl(f, DRM_IOCTL_WAIT_VBLANK, a);
    return *(union drm_wait_vblank *)uptr(a);
}

static void fence_round(struct linuxdrm_file *f, const char *mode)
{
    uint32_t seq = emit_fence(f);
    int64_t left = wait_fence(f, DRM_IOCTL_CIUKIR3_WAIT, seq, 1000);
    CHECK(left > 0 && ciuki_r3_hw.fence_done == seq);
    seq = emit_fence(f);
    left = wait_fence(f, DRM_IOCTL_CIUKIR3_WAITQ, seq, 1000);
    CHECK(left > 0 && ciuki_r3_hw.fence_done == seq);
    printf("%s: dma_fence_wait_timeout and wait_event on the module's queue end when the handler signals/wakes "
           "PASS\n", mode);
}

static void vblank_round(struct linuxdrm_file *f, const char *mode)
{
    int e;
    struct r3_irq_report r = {0};
    union drm_wait_vblank v = wait_vblank(f, _DRM_VBLANK_RELATIVE, 0, 0, &e);
    CHECK(e == 0);
    uint32_t base = v.reply.sequence;
    v = wait_vblank(f, _DRM_VBLANK_RELATIVE, 2, 0, &e);
    CHECK(e == 0 && v.reply.sequence == base + 2 && (v.reply.tval_sec || v.reply.tval_usec));
    RUN(ciuki_r3_vblank_state, &r);
    CHECK(r.enables >= 1 && r.vblank_enabled);
    v = wait_vblank(f, _DRM_VBLANK_ABSOLUTE | _DRM_VBLANK_EVENT, base + 4, 0xfeed, &e);
    CHECK(e == 0 && v.reply.sequence == base + 4);
    struct r3_events ev = { .file = f };
    for (unsigned i = 0; i < 400 && !ev.count; i++) { CHECK(!linuxdrm_poll(dev)); RUN(ciuki_r3_events, &ev); }
    CHECK(ev.count == 1 && ev.user_data[0] == 0xfeed && ev.sequence[0] == base + 4);
    v = wait_vblank(f, _DRM_VBLANK_SIGNAL, 1, 0, &e);
    CHECK(e == -EINVAL);
    /* fx-gpunv A9 (linuxdrm.h linuxdrm_wait_vblank): the WGL client's wait
     * restarts outside the service reservation. A target ahead ends after
     * one wait step as a signalled wait (upstream -EINTR) with the absolute
     * request left for the restart; the restarts reach it; the caller's
     * bound (restart 2) is upstream's -EBUSY with the reply, at once. */
    {
        struct linuxdrm_vblank k = {_DRM_VBLANK_RELATIVE, 0, 0, 0};
        CHECK(!linuxdrm_wait_vblank(f, &k, 1));
        uint32_t now = k.sequence, target = now + 3;
        k = (struct linuxdrm_vblank){_DRM_VBLANK_RELATIVE, 3, 0, 0};
        uint64_t t0 = clock_ns;
        unsigned restarts = 0;
        while ((e = linuxdrm_wait_vblank(f, &k, 1)) == LINUXDRM_VBLANK_PENDING) {
            CHECK(k.type == _DRM_VBLANK_ABSOLUTE && k.sequence == target && ++restarts < 400);
            CHECK(!linuxdrm_poll(dev));
        }
        CHECK(!e && (int32_t)(k.sequence - target) >= 0 && (k.tval_sec || k.tval_usec) && restarts);
        k = (struct linuxdrm_vblank){_DRM_VBLANK_ABSOLUTE | _DRM_VBLANK_NEXTONMISS, k.sequence - 1, 0, 0};
        uint32_t seen = k.sequence + 1;
        e = linuxdrm_wait_vblank(f, &k, 1);
        CHECK(e == LINUXDRM_VBLANK_PENDING ? k.type == _DRM_VBLANK_ABSOLUTE && (int32_t)(k.sequence - seen) >= 1 : !e);
        k = (struct linuxdrm_vblank){_DRM_VBLANK_RELATIVE, 1000, 0, 0};
        uint64_t t1 = clock_ns;
        CHECK(linuxdrm_wait_vblank(f, &k, 2) == -EBUSY && (int32_t)(k.sequence - target) >= 0 &&
              (int32_t)(target + 1000 - k.sequence) > 0 && clock_ns - t1 < 1000000000ull);
        k = (struct linuxdrm_vblank){_DRM_VBLANK_SIGNAL, 1, 0, 0};
        CHECK(linuxdrm_wait_vblank(f, &k, 1) == -EINVAL && linuxdrm_wait_vblank(f, &k, 3) == -EINVAL);
        k = (struct linuxdrm_vblank){_DRM_VBLANK_RELATIVE | _DRM_VBLANK_EVENT, 1, 0, 0};   /* abi.h: no event */
        CHECK(linuxdrm_wait_vblank(f, &k, 1) == -EINVAL);
        /* fx-gpunv review r1 finding 4: a device held across Stand by
         * refuses the wait for now (-EAGAIN), at once, nothing copied back,
         * and on the bound too: -EBUSY stays the expired bound only. */
        CHECK(!linuxdrm_device_hold(dev));
        k = (struct linuxdrm_vblank){_DRM_VBLANK_RELATIVE, 1, 0x5a5a, 0};
        t1 = clock_ns;
        CHECK(linuxdrm_wait_vblank(f, &k, 1) == -EAGAIN && linuxdrm_wait_vblank(f, &k, 2) == -EAGAIN &&
              k.type == _DRM_VBLANK_RELATIVE && k.sequence == 1 && k.tval_sec == 0x5a5a && clock_ns == t1);
        CHECK(!linuxdrm_device_release(dev));
        /* Restart mode reaches no other wait: the module's own queue waits. */
        fence_round(f, mode);
        printf("%s vblank restart (linuxdrm_wait_vblank): %u restarts to the absolute target, NEXTONMISS, "
               "bound -EBUSY with the reply in %llu ms, held device -EAGAIN at once PASS\n", mode, restarts,
               (unsigned long long)((clock_ns - t0) / 1000000ull));
    }
    RUN(ciuki_r3_vblank_work, &r);
    /* drm_vblank_put's off delay (drm_vblank_offdelay 5000 ms): the
     * interrupt is disabled again once the clock passes it. */
    uint64_t t0 = clock_ns;
    for (unsigned i = 0; i < 200000; i++) {
        CHECK(!linuxdrm_poll(dev));
        RUN(ciuki_r3_vblank_state, &r);
        if (!r.vblank_enabled) break;
    }
    CHECK(!r.vblank_enabled && r.disables >= 1 && clock_ns - t0 >= 4000000000ull);
    printf("%s vblank (drm_vblank.c unchanged): WAIT_VBLANK relative/absolute, reply sequence and time, "
           "EVENT delivered to the file (user_data 0x%llx), SIGNAL refused, drm_vblank_work after %llu vblanks, "
           "off after %llu ms PASS\n", mode, (unsigned long long)ev.user_data[0], r.vblank_work_count,
           (unsigned long long)((clock_ns - t0) / 1000000ull));
}

static void raise_line(void *ctx) { (void)ctx; assert_line(R3_HW_FENCE); }
static void probe_raise(void) { assert_line(R3_HW_FENCE); }

static void irq_tests(void)
{
    struct linuxdrm_owner o = irq_owner(11);
    struct linuxdrm_file *f;
    /* Round 6: an interrupt raised inside the probe, after its
     * request_irq, is handled there (Linux delivers it at once). */
    unsigned long long claimed_before = irqs_claimed;
    ciuki_r3_probe_irq_hook = probe_raise;
    CHECK(!linuxdrm_active());
    CHECK(!linuxdrm_bind(&ciuki_r3_irq_module, &o, &dev));
    ciuki_r3_probe_irq_hook = NULL;
    CHECK(ciuki_r3_probe_handled == 1 && irqs_claimed == claimed_before + 1);
    CHECK(linuxdrm_active() == dev && linuxdrm_bound() == dev);
    printf("interrupt during the probe: raised after request_irq, handled before the probe returns "
           "(linuxdrm_irq serves the device being bound, linuxdrm_active) PASS\n");
    CHECK(attached == 11 && stats().irq_mode == LINUXDRM_IRQ_INTERRUPT);
    CHECK(!linuxdrm_open(dev, 77, 0, &f));
    fence_round(f, "interrupt mode (request_irq on the owner's line, SIGUSR1 as the line)");
    vblank_round(f, "interrupt-mode");
    struct linuxdrm_stats s = stats();
    CHECK(s.interrupts > 0 && s.interrupts_handled > 0 && s.interrupts_polled == 0 && wakes > 0);
    /* Masking: raised under spin_lock_irqsave, taken at the restore. */
    struct r3_mask_report m = { raise_line, NULL, 0, 0 };
    RUN(ciuki_r3_irq_mask, &m);
    CHECK(m.handled_inside == 0 && m.handled_after == 1);
    RUN(ciuki_r3_irq_disable, &m);
    CHECK(m.handled_inside == 0 && m.handled_after == 1);
    printf("masking: an interrupt raised under spin_lock_irqsave is taken at spin_unlock_irqrestore; "
           "disable_irq/enable_irq keep the handler out PASS\n");
    /* fx-nvops round A6 (linuxdrm.h linuxdrm_irq_suspend/_resume): the PM
     * core's suspend_device_irqs/resume_device_irqs (kernel/irq/pm.c) for
     * the bound device only: a line raised in between never enters the
     * module; the module's interrupts flow again after the resume. */
    {
        struct linuxdrm_stats s0 = stats();
        unsigned long long claimed0 = irqs_claimed, delivered0 = irqs_delivered;
        CHECK(linuxdrm_irq_suspend(NULL) == -EINVAL && linuxdrm_irq_resume(NULL) == -EINVAL);
        CHECK(!linuxdrm_irq_suspended(dev) && !linuxdrm_irq_suspended(NULL));
        CHECK(!linuxdrm_irq_suspend(dev) && linuxdrm_irq_suspended(dev) && !linuxdrm_irq_suspend(dev));
        assert_line(R3_HW_FENCE);
        struct linuxdrm_stats s1 = stats();
        CHECK(irqs_delivered == delivered0 + 1 && irqs_claimed == claimed0 &&
              s1.interrupts == s0.interrupts && s1.interrupts_handled == s0.interrupts_handled);
        CHECK(!linuxdrm_irq_resume(dev) && !linuxdrm_irq_suspended(dev));
        fence_round(f, "after resume_device_irqs");
        CHECK(stats().interrupts_handled > s1.interrupts_handled && !linuxdrm_quarantined(dev));
        printf("dispatch suspend (round A6): a line raised while suspended is not handled, the module's interrupts "
               "are handled again after the resume PASS\n");
    }
    struct r3_fw_report fr = {0};
    RUN(ciuki_r3_firmware, &fr);
    CHECK(fr.ok && fw_cookies == 0 && stats().firmware_loaded >= 4 && stats().firmware_refused >= 10);
    printf("firmware (D8): request_firmware of a declared image file (%u bytes), hash mismatch -EBADMSG, "
           "missing -ENOENT, undeclared -ENOENT, 8 malformed names -EINVAL, NULL/empty -EINVAL, into_buf (-EFBIG "
           "when short), partial read, request_firmware_nowait (file and NULL), every platform copy released PASS\n",
           fr.size);
    /* Asynchronous stress: the timer delivers the hardware and the line
     * against the thread's fence/vblank traffic. */
    async_mode = 1;
    struct sigaction sa = { .sa_handler = timer_handler };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGALRM, &sa, NULL);
    struct itimerval it = { { 0, 100 }, { 0, 100 } };
    unsigned long long claimed0 = irqs_claimed;
    setitimer(ITIMER_REAL, &it, NULL);
    unsigned rounds = 0;
    int e;
    for (; rounds < 400; rounds++) {
        uint32_t seq = emit_fence(f);
        CHECK(wait_fence(f, rounds & 1 ? DRM_IOCTL_CIUKIR3_WAITQ : DRM_IOCTL_CIUKIR3_WAIT, seq, 5000) > 0);
        if (rounds % 50 == 0) {
            union drm_wait_vblank v = wait_vblank(f, _DRM_VBLANK_RELATIVE, 1, 0, &e);
            CHECK(e == 0 && v.reply.sequence);
        }
    }
    struct itimerval off = { { 0, 0 }, { 0, 0 } };
    setitimer(ITIMER_REAL, &off, NULL);
    async_mode = 0;
    CHECK(!linuxdrm_quarantined(dev));
    printf("asynchronous interrupts (100 us timer against %u fence/vblank rounds): %llu interrupts claimed, "
           "no quarantine PASS\n", rounds, irqs_claimed - claimed0);
    CHECK(!linuxdrm_close(f));
    unbind();
    CHECK(!attached && stats().irq_mode == LINUXDRM_IRQ_NONE);

    /* Polled mode: no route (irq 0), and an attach that answers -ENODEV. */
    for (int variant = 0; variant < 2; variant++) {
        o = irq_owner(variant ? 10 : 0);
        attach_result = variant ? -ENODEV : 0;
        CHECK(!linuxdrm_bind(&ciuki_r3_irq_module, &o, &dev));
        CHECK(!attached && stats().irq_mode == LINUXDRM_IRQ_POLLED);
        CHECK(!linuxdrm_open(dev, 78, 0, &f));
        fence_round(f, variant ? "polled mode (irq_attach -ENODEV)" : "polled mode (no route, irq 0)");
        if (!variant) vblank_round(f, "polled-mode");
        s = stats();
        CHECK(s.interrupts_polled > 0 && s.interrupts_handled > 0 && s.interrupts == 0);
        CHECK(!linuxdrm_close(f));
        unbind();
        attach_result = 0;
    }

    /* Threaded handler: IRQ_WAKE_THREAD, the thread function as a work item. */
    o = irq_owner(11);
    CHECK(!linuxdrm_bind(&ciuki_r3_irq_threaded_module, &o, &dev));
    unsigned threaded = ciuki_r3_hw.threaded;
    assert_line(R3_HW_THREAD);
    CHECK(ciuki_r3_hw.threaded == threaded);           /* not in the interrupt */
    CHECK(!linuxdrm_poll(dev));
    CHECK(ciuki_r3_hw.threaded == threaded + 1);
    /* fx-nvops round A6: no suspend with the thread function still queued
     * (the PM core's suspend waits for it: synchronize_irq); once it ran,
     * the suspend holds it out, the resume lets it run again. */
    assert_line(R3_HW_THREAD);
    CHECK(linuxdrm_irq_suspend(dev) == -EBUSY && !linuxdrm_irq_suspended(dev));
    CHECK(!linuxdrm_poll(dev) && ciuki_r3_hw.threaded == threaded + 2);
    CHECK(!linuxdrm_irq_suspend(dev) && linuxdrm_irq_suspended(dev));
    assert_line(R3_HW_THREAD);
    CHECK(!linuxdrm_poll(dev) && ciuki_r3_hw.threaded == threaded + 2);
    CHECK(!linuxdrm_irq_resume(dev));
    assert_line(R3_HW_THREAD);
    CHECK(!linuxdrm_poll(dev) && ciuki_r3_hw.threaded == threaded + 3);
    threaded += 2;
    /* A queued thread must not enter a module the owner has lost. */
    assert_line(R3_HW_THREAD);
    CHECK(!linuxdrm_quarantine_by_owner(dev, "threaded owner loss"));
    CHECK(!linuxdrm_poll(dev));
    CHECK(ciuki_r3_hw.threaded == threaded + 1);
    printf("request_threaded_irq: IRQ_WAKE_THREAD runs the thread function in thread context afterwards PASS\n");
    unbind();CHECK(!attached);
}

/* A platform that cannot detach at final teardown leaves a quarantined
 * device and its module alive. It cannot be replaced by a later bind. */
static void detach_busy_tests(void)
{
    struct linuxdrm_owner o=irq_owner(11);
    CHECK(!linuxdrm_bind(&ciuki_r3_irq_threaded_module,&o,&dev));
    detach_refusals=3;
    struct linuxdrm_device *retained=dev,*other=NULL;
    CHECK(linuxdrm_unbind(dev)==-EBUSY && linuxdrm_bound()==retained && linuxdrm_quarantined(retained));
    CHECK(attached==11 && !linuxdrm_irq(retained) && linuxdrm_poll(retained)==-EIO);
    CHECK(linuxdrm_bind(&ciuki_r3_irq_module,&o,&other)==-EBUSY && !other && linuxdrm_bound()==retained);
    uint32_t lo=(uint32_t)(uintptr_t)&ciuki_r3_irq_threaded_module;
    CHECK(linuxdrm_layer_references(lo,lo+sizeof(ciuki_r3_irq_threaded_module)));
    printf("refused final IRQ detach: device quarantined, module referenced, no dispatch or replacement PASS\n");
}

static int refused_probe(struct linuxdrm_device *device, const struct linuxdrm_owner *owner)
{
    int ret = ciuki_r3_irq_threaded_module.probe(device, owner);
    if (ret) return ret;
    ciuki_r3_irq_threaded_module.remove(device);
    return -EIO;
}
static void probe_busy_tests(void)
{
    struct linuxdrm_owner o = irq_owner(11);
    static struct linuxdrm_module module;
    module = ciuki_r3_irq_threaded_module;
    module.probe = refused_probe;
    detach_refusals = 4;
    CHECK(linuxdrm_bind(&module, &o, &dev) == -EIO && !dev && !linuxdrm_bound());
    uint32_t lo = (uint32_t)(uintptr_t)&module;
    CHECK(linuxdrm_layer_references(lo, lo + sizeof(module)));
    CHECK(linuxdrm_bind(&ciuki_r3_irq_module, &o, &dev) == -EBUSY && !dev);
    CHECK(attached == 11);
    printf("failed probe: unpublished device and module retained, replacement refused PASS\n");
}

/* Round 5: the verifier sync service (linuxdrm_vsync, doc 14.2) in polled
 * mode: the prefix's fence completes through the hardware model at the
 * layer's wait steps, then the engines are polled idle. */
static void vsync_emit(void *ctx, unsigned seq) { (void)ctx; fence_emitted = seq; }
static void vsync_tests(void)
{
    struct linuxdrm_owner o = irq_owner(0);
    CHECK(!linuxdrm_bind(&ciuki_r3_irq_module, &o, &dev));
    struct linuxdrm_stats s0 = stats();
    struct r3_vsync_report r = { .emit = vsync_emit, .mode = R3_VSYNC_FENCE };
    RUN(ciuki_r3_vsync, &r);
    if (r.result || r.queued != 1 || !r.completed || r.idle_polls != 3)
        fprintf(stderr, "vsync: result %d queued %u seq %u completed %u polls %u done %u\n", r.result, r.queued, r.seq,
                r.completed, r.idle_polls, ciuki_r3_hw.fence_done);
    CHECK(!r.result && r.queued == 1 && r.completed && r.idle_polls == 3);
    r = (struct r3_vsync_report){ .emit = vsync_emit, .mode = R3_VSYNC_NOTHING };
    RUN(ciuki_r3_vsync, &r);
    CHECK(!r.result && r.queued == 1 && !r.seq && r.idle_polls == 3);
    r = (struct r3_vsync_report){ .emit = vsync_emit, .mode = R3_VSYNC_ERROR };
    RUN(ciuki_r3_vsync, &r);
    CHECK(r.result == -ENOSPC && !r.idle_polls);
    r = (struct r3_vsync_report){ .emit = vsync_emit, .mode = R3_VSYNC_IDLE_ERR };
    RUN(ciuki_r3_vsync, &r);
    CHECK(r.result == -EIO && r.idle_polls == 1 && !linuxdrm_quarantined(dev));
    /* Outside an operation (the host thread, no entry frame): refused. */
    const struct linuxdrm_vsync v = { NULL, NULL, NULL };
    CHECK(linuxdrm_vsync(&v, 0, 0, 100) == -EINVAL);
    struct linuxdrm_stats s = stats();
    CHECK(s.syncs == s0.syncs + 2 && s.sync_refused == s0.sync_refused + 1 + 4 * 4 && s.sync_wait_ns > s0.sync_wait_ns);
    CHECK(!linuxdrm_quarantined(dev) && s.hangs == s0.hangs);
    unbind();
    printf("verifier sync (linuxdrm_vsync): the prefix's fence completed by the hardware at wait steps, engines "
           "polled idle (3 polls); nothing queued; queue_prefix and engines_idle errors returned; NULL record, no "
           "queue_prefix, zero/unbounded timeout and a call outside an operation refused; counted PASS\n");
}

/* The hung cases (separate processes: the device stays quarantined). */
static void vsync_hang(int busy)
{
    struct linuxdrm_owner o = irq_owner(0);
    CHECK(!linuxdrm_bind(&ciuki_r3_irq_module, &o, &dev));
    struct r3_vsync_report r = { .emit = vsync_emit, .mode = busy ? R3_VSYNC_BUSY : R3_VSYNC_STUCK, .result = 1 };
    CHECK(linuxdrm_call(ciuki_r3_vsync, &r) == -ETIMEDOUT);
    struct linuxdrm_stats s = stats();
    CHECK(r.result == 1 && r.queued == 1 && s.hangs == 1 && linuxdrm_quarantined(dev) && !s.syncs);
    CHECK(busy ? r.idle_polls > 3 : !r.idle_polls);
    /* Later syncs on the quarantined device: -EIO without queueing. */
    r = (struct r3_vsync_report){ .emit = vsync_emit, .mode = R3_VSYNC_FENCE };
    CHECK(linuxdrm_call(ciuki_r3_vsync, &r) == -EIO || r.result == -EIO);
    printf("verifier sync %s: hung wait after the bound, device quarantined, the operation unwound with "
           "-ETIMEDOUT, later syncs -EIO PASS\n", busy ? "(engines never idle)" : "(prefix never completes)");
}

static void refusals(void)
{
    struct linuxdrm_owner o = irq_owner(0);
    struct linuxdrm_module m = ciuki_r3_irq_module;
    /* Round 4: the KMS object core is provided; a module that asks to be
     * the mode provider must declare the service (doc 13.2). */
    m.services &= ~LINUXDRM_SVC_KMS;
    m.kms = LINUXDRM_KMS_PROVIDER;
    CHECK(linuxdrm_bind(&m, &o, &dev) == -EINVAL && strstr(last_log, "mode provider without LINUXDRM_SVC_KMS"));
    printf("bind refusal: a D3 mode provider without LINUXDRM_SVC_KMS (round 4) PASS\n");
}

static void irq_bug(void)
{
    struct linuxdrm_owner o = irq_owner(11);
    struct linuxdrm_file *f;
    CHECK(!linuxdrm_bind(&ciuki_r3_irq_module, &o, &dev));
    CHECK(!linuxdrm_open(dev, 79, 0, &f));
    RUN(ciuki_r3_irq_bug_setup, NULL);
    unsigned long long claimed = irqs_claimed;
    uint32_t seq = emit_fence(f);
    /* The wait's steps raise the line; the handler BUGs inside the
     * interrupt frame: quarantine, "not mine", the waiting thread goes on
     * to its timeout. */
    int64_t left = wait_fence(f, DRM_IOCTL_CIUKIR3_WAIT, seq, 50);
    struct linuxdrm_stats s = stats();
    CHECK(left == 0 && s.bugs == 1 && linuxdrm_quarantined(dev) && irqs_claimed == claimed);
    CHECK(linuxdrm_irq(dev) == 0);
    uint32_t a = ualloc(sizeof(struct drm_ciukir3_fence));
    CHECK(xioctl(f, DRM_IOCTL_CIUKIR3_FENCE, a) == -EIO);
    printf("BUG in the interrupt handler: unwound to the interrupt frame, device quarantined, interrupt "
           "answered not-mine, the interrupted wait ended by its own timeout, later requests -EIO PASS\n");
}

/* Round 6 (fx-r300 D20): the owner takes the bound device out of service.
 * Its interrupt action is no longer dispatched (interrupt and polled), the
 * clients' requests are refused (GEM_CLOSE, close still release), the
 * owner's own calls still run and unbind unloads the module. */
static int owner_call(void *arg) { return *(int *)arg; }
static void owner_lost_tests(void)
{
    for (int polled = 0; polled < 2; polled++) {
        struct linuxdrm_owner o = irq_owner(polled ? 0 : 11);
        struct linuxdrm_file *f, *g;
        CHECK(!linuxdrm_bind(&ciuki_r3_irq_module, &o, &dev));
        CHECK(!linuxdrm_open(dev, 79, 0, &f));
        uint32_t seq = emit_fence(f);
        CHECK(wait_fence(f, DRM_IOCTL_CIUKIR3_WAIT, seq, 5000) > 0);
        struct linuxdrm_stats s0 = stats();
        CHECK(linuxdrm_quarantine_by_owner((struct linuxdrm_device *)&o, "foreign") == -EINVAL);
        CHECK(!linuxdrm_quarantine_by_owner(dev, "test: mapping revoked"));
        CHECK(!linuxdrm_quarantine_by_owner(dev, "again") && stats().owner_lost == s0.owner_lost + 1);
        CHECK(linuxdrm_owner_lost(dev) && !linuxdrm_quarantined(dev));
        unsigned long long claimed = irqs_claimed, handled = stats().interrupts_handled;
        if (!polled) assert_line(R3_HW_FENCE);           /* the line rises: the action is not entered */
        else ciuki_r3_hw.status |= R3_HW_FENCE;
        CHECK(!linuxdrm_poll(dev));                     /* polled progress runs, the polled action does not */
        CHECK(irqs_claimed == claimed && stats().interrupts_handled == handled);
        uint32_t a = ualloc(sizeof(struct drm_ciukir3_fence));
        CHECK(xioctl(f, DRM_IOCTL_CIUKIR3_FENCE, a) == -EIO);
        CHECK(linuxdrm_open(dev, 80, 0, &g) == -EIO);
        uint32_t c = ualloc(sizeof(struct drm_gem_close));
        ((struct drm_gem_close *)uptr(c))->handle = 12345;
        CHECK(xioctl(f, DRM_IOCTL_GEM_CLOSE, c) == -EINVAL);   /* still dispatched: releases (here: no such handle) */
        int value = 42;
        CHECK(linuxdrm_call(owner_call, &value) == 42);       /* the owner's teardown still runs module code */
        CHECK(stats().owner_lost_refusals >= s0.owner_lost_refusals + 2);
        CHECK(!linuxdrm_close(f));
        ciuki_r3_hw.status = 0;
        unbind();                                       /* unloaded, not retained */
        CHECK(!attached);
    }
    printf("owner quarantine (D20): the interrupt action no longer dispatched (interrupt and polled), requests and "
           "opens -EIO, GEM_CLOSE and close still release, the owner's linuxdrm_call still runs, unbind unloads PASS\n");
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "main";
    setvbuf(stdout, NULL, _IONBF, 0);
    sigemptyset(&irq_signals);
    sigaddset(&irq_signals, SIGUSR1);
    sigaddset(&irq_signals, SIGALRM);
    struct sigaction sa = { .sa_handler = line_handler };
    sigemptyset(&sa.sa_mask);
    sigaddset(&sa.sa_mask, SIGALRM);
    sigaction(SIGUSR1, &sa, NULL);
    for (unsigned i = 0; i < sizeof(fw_data); i++) fw_data[i] = (unsigned char)(i * 7);
    fw_data[0] = 0x5a;
    arena_init();
    vram_bar = aligned_alloc(4096, 8u << 20);
    CHECK(vram_bar);
    memset(vram_bar, 0xcc, 8u << 20);
    CHECK(!linuxdrm_init(&platform));
    if (!strcmp(mode, "main")) {
        refusals();
        ttm_tests();
        agp_tests();
        agp_wb_tests();
        irq_tests();
        owner_lost_tests();
        vsync_tests();
        struct linuxdrm_stats s = stats();
        CHECK(s.warns == 0 && s.bugs == 0 && s.hangs == 0);    /* no upstream WARN on any path above */
    } else if (!strcmp(mode,"detachbusy")) {
        detach_busy_tests();
    } else if (!strcmp(mode,"probebusy")) {
        probe_busy_tests();
    } else if (!strcmp(mode, "irqbug")) {
        irq_bug();
    } else if (!strcmp(mode, "vsyncstuck") || !strcmp(mode, "vsyncbusy")) {
        vsync_hang(!strcmp(mode, "vsyncbusy"));
    } else {
        fprintf(stderr, "unknown mode %s\n", mode);
        return 2;
    }
    CHECK(!linux_fail_line);
    printf("linuxdrm round 3 %s: %llu wait steps, %llu masked sections, %llu interrupts delivered, %u records PASS\n",
           mode, (unsigned long long)steps, saves, irqs_delivered, logs);
    free(vram_bar);
    return 0;
}
