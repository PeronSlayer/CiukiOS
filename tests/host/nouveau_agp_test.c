/* SPDX-License-Identifier: MIT
 * Production private v3.3 AGP/TTM lifetime against the shared-service boundary.
 * Every successful case must return all allocations/handles/maps. Fault cases
 * prove callbacks stop and backing/ownership survives; the process then exits. */
#include "port.h"
#include "nouveau_drv.h"
#include "ttm/ttm_bo_driver.h"
#include "ttm/ttm_placement.h"
#include "../../src/kernel/drivers/video/linuxdrm/linuxdrm.h"
extern void *malloc(size_t);
extern void free(void *);
extern int printf(const char *, ...);
extern void abort(void);
#define CHECK(x) do { if (!(x)) { printf("CHECK failed line %u: %s\n", __LINE__, #x); abort(); } } while (0)
static struct ciuki_nv_port port;
static struct drm_device dev;
static struct drm_nouveau_private priv;
static struct drm_driver driver = {.driver_features = DRIVER_USE_AGP};
static unsigned allocs, calls, fail_at, handles, binds, unbinds, releases, flushes, maps, master = 1;
static int bound, cached, fail_bind, fail_unbind, fail_flush, fail_info, fail_enable, fail_acquire, fail_map;
static int fail_free, fail_release, sticky_error;
static uint32_t last_bus[2], last_start, status_mode = 0x207;
static char aperture[8192];
static void *alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    if (++calls == fail_at) return NULL;
    void *p = malloc(bytes);
    if (p) allocs++;
    return p;
}
static void release(void *ctx, void *p) { (void)ctx; if (p) { CHECK(allocs); allocs--; free(p); } }
static uint32_t read_reg(void *ctx, uint32_t reg) { (void)ctx; (void)reg; return 0; }
static void write_reg(void *ctx, uint32_t reg, uint32_t val) { (void)ctx; (void)reg; CHECK(!val); }
static int bus_master(void *ctx, int on) { (void)ctx; master = (unsigned)on; return 0; }
static int acquire(void *ctx) { CHECK(ctx == &port); return fail_acquire ? -EBUSY : 0; }
static void agp_release(void *ctx) { CHECK(ctx == &port && !handles && !maps); releases++; if (fail_release) sticky_error = -EIO; }
static int info(void *ctx, struct linuxdrm_agp_info *out)
{
    CHECK(ctx == &port);
    if (fail_info) return -EIO;
    *out = (struct linuxdrm_agp_info){.mode = status_mode, .aperture_base = 0x80000000,
        .aperture_bytes = 16u << 20, .max_memory_pages = 4096, .vendor = 0x8086, .device = 0x7190};
    return 0;
}
static int enable(void *ctx, uint32_t mode) { CHECK(ctx == &port && mode == 0x207); return fail_enable ? -EIO : 0; }
static int agp_alloc(void *ctx, uint32_t pages, int c, uint32_t *handle)
{
    CHECK(ctx == &port && pages == 2 && !handles);
    cached = c; *handle = 43; handles++; return 0;
}
static int bind(void *ctx, uint32_t handle, uint32_t start, const uint32_t *bus, uint32_t pages)
{
    CHECK(ctx == &port && handle == 43 && pages == 2 && handles && !bound);
    binds++; last_start = start; memcpy(last_bus, bus, sizeof(last_bus));
    if (fail_bind) return -ENOSPC;
    bound = 1; return 0;
}
static int unbind(void *ctx, uint32_t handle)
{
    CHECK(ctx == &port && handle == 43 && bound);
    unbinds++;
    if (fail_unbind) return -EIO;
    bound = 0; return 0;
}
static void agp_free(void *ctx, uint32_t handle) { CHECK(ctx == &port && handle == 43 && handles && !bound); if (fail_free) sticky_error = -EIO; else handles--; }
static int agp_status(void *ctx) { (void)ctx; return sticky_error; }
static int flush(void *ctx) { CHECK(ctx == &port); flushes++; return fail_flush ? -EIO : 0; }
static void *map(void *ctx, uint32_t bus, uint32_t bytes)
{
    (void)ctx; CHECK(bus == 0x80003000 && bytes == sizeof(aperture));
    if (fail_map) return NULL;
    maps++; return aperture;
}
static void unmap(void *ctx, void *ptr, uint32_t bytes)
{ (void)ctx; CHECK(ptr == aperture && bytes == sizeof(aperture) && maps); maps--; }
static void unpopulate(struct ttm_tt *ttm) { (void)ttm; }
static struct ttm_bo_driver bo_driver = {.ttm_tt_unpopulate = unpopulate};
static struct ttm_bo_device bdev = {.driver = &bo_driver};
static struct page pages[2] = {{.bus = 0x01000000}, {.bus = 0x02000000}};
static const struct linuxdrm_agp agp = {.ctx = &port, .acquire = acquire, .release = agp_release,
    .info = info, .enable = enable, .alloc = agp_alloc, .bind = bind, .unbind = unbind, .free = agp_free, .flush = flush};
static struct nv_mesa_io io = {.alloc = alloc, .free = release, .read = read_reg, .write = write_reg, .bus_master = bus_master,
    .agp = &agp, .agp_status = agp_status, .agp_map = map, .agp_unmap = unmap};
static struct ttm_tt *create(void)
{
    struct ttm_tt *ttm = ttm_agp_tt_create(&bdev, &port.agp_bridge, 8192, 0, &pages[1]);
    if (ttm) { ttm->pages[0] = &pages[0]; ttm->pages[1] = NULL; }
    return ttm;
}
/* Independent libc oracle for the private Linux string service, including
 * exact-length copies, zero padding and destination guards. */
extern char *libc_strncpy(char *, const char *, size_t) __asm__("strncpy");
static void string_service(void)
{
    char src[11], actual[12], expected[12];
    for (unsigned len = 0; len <= 10; len++) {
        memset(src, 'N', sizeof(src)); src[len] = 0;
        for (unsigned n = 0; n <= 10; n++) {
            memset(actual, 0x5a, sizeof(actual)); memset(expected, 0x5a, sizeof(expected));
            CHECK(ciuki_nv_strncpy(actual+1, src, n) == actual+1);
            CHECK(libc_strncpy(expected+1, src, n) == expected+1);
            CHECK(!memcmp(actual, expected, sizeof(actual)));
        }
    }
}
int main(int argc, char **argv)
{
    string_service();
    port.io = &io; port.dev = &dev; dev.driver = &driver;
    port.cfg.mmio_cookie = 0x10000000;
    priv.mmio = (void *)port.cfg.mmio_cookie; priv.dev = &dev; priv.chipset = 0x18;
    dev.dev_private = &priv;
    ciuki_nv_enter(&port);
    INIT_LIST_HEAD(&port.works);
    io.agp_map = NULL;
    ciuki_nv_agp_init(&port, &dev); CHECK(!dev.agp); /* incomplete service group -> PCI */
    io.agp_map = map;
    fail_info = 1; ciuki_nv_agp_init(&port, &dev); CHECK(!dev.agp);
    fail_info = 0; ciuki_nv_agp_init(&port, &dev); CHECK(dev.agp);
    fail_acquire = 1; CHECK(drm_agp_acquire(&dev) == -EBUSY && !dev.agp->acquired);
    fail_acquire = 0; CHECK(!drm_agp_acquire(&dev)); CHECK(drm_agp_acquire(&dev) == -EBUSY);
    struct drm_agp_info i; CHECK(!drm_agp_info(&dev, &i) && i.aperture_size == 16u << 20);
    struct drm_agp_mode mode = {.mode = 0x207};
    fail_enable = 1; CHECK(drm_agp_enable(&dev, mode) == -EIO && !dev.agp->enabled);
    fail_enable = 0;
    status_mode = 0x217; /* original NV18 workaround must suppress fast writes */
    CHECK(!nouveau_mem_init_agp(&dev));
    CHECK(priv.gart_info.type == NOUVEAU_GART_AGP && priv.gart_info.aper_base == 0x80000000 &&
          priv.gart_info.aper_size == 16u << 20 && dev.agp->mode == 0x207);
    CHECK(!ciuki_nv_agp_map(0x7fffffff, 4)); CHECK(!ciuki_nv_agp_map(0x80ffffff, 2));
    CHECK(!ciuki_nv_agp_map(0x81000000, 4096));
    fail_map = 1; CHECK(!ciuki_nv_agp_map(0x80003000, sizeof(aperture)) && !allocs);
    fail_map = 0;
    void *mapped = ciuki_nv_ioremap(0x80003000, sizeof(aperture)); CHECK(mapped == aperture && maps == 1);
    ciuki_nv_iounmap(mapped); CHECK(!maps && !allocs);
    /* Original tt_init destructor owns its failed page-directory allocation. */
    fail_at = calls + 2; CHECK(!create() && !allocs); fail_at = 0;
    struct ttm_tt *ttm = create(); CHECK(ttm);
    struct drm_mm_node node = {.start = 3};
    struct ttm_mem_reg mem = {.mm_node = &node, .placement = TTM_PL_FLAG_CACHED};
    fail_bind = 1; CHECK(ttm->func->bind(ttm, &mem) == -ENOSPC && handles == 1 && !bound);
    fail_bind = 0; CHECK(!ttm->func->bind(ttm, &mem) && bound && cached);
    CHECK(last_bus[0] == pages[0].bus && last_bus[1] == pages[1].bus && last_start == 3);
    ciuki_nv_agp_flush(); CHECK(flushes == 1);
    if (argc == 2) {
        if (!strcmp(argv[1], "unbind")) {
            fail_unbind = 1; ttm->state = tt_bound; ttm_tt_destroy(ttm);
            CHECK(port.lost && !master && handles == 1 && bound && allocs);
        } else if (!strcmp(argv[1], "flush")) {
            fail_flush = 1; ciuki_nv_agp_flush(); CHECK(port.lost && !master && bound && handles && allocs);
        } else if (!strcmp(argv[1], "release")) {
            CHECK(drm_agp_release(&dev) == -EBUSY && port.lost && !master && bound);
        } else if (!strcmp(argv[1], "free-error")) {
            fail_free = 1; ttm_tt_destroy(ttm);
            CHECK(port.lost && !master && handles && !bound && allocs && dev.agp->acquired);
        } else if (!strcmp(argv[1], "rebind-free")) {
            CHECK(!ttm->func->unbind(ttm) && !bound && handles);
            fail_free = 1; unsigned before = calls;
            CHECK(ttm->func->bind(ttm, &mem) == -EIO && calls == before);
            CHECK(port.lost && !master && handles && !bound && allocs && dev.agp->acquired);
        } else if (!strcmp(argv[1], "release-error")) {
            ttm_tt_destroy(ttm); CHECK(!allocs && !handles && !bound);
            fail_release = 1;
            CHECK(drm_agp_release(&dev) == -EIO && port.lost && !master && dev.agp->acquired && releases == 1);
            printf("AGP release-error: quarantine, DMA off, bridge retained PASS\n");
            return 0;
        } else abort();
        CHECK(drm_agp_release(&dev) == -EIO && !releases && dev.agp->acquired);
        CHECK(agp_unbind_memory(NULL) == -EINVAL);
        printf("AGP %s: quarantine, DMA off, allocations/bridge retained PASS\n", argv[1]);
        return 0; /* intentional quarantine; OS reclaims this fixture process */
    }
    CHECK(!ttm->func->unbind(ttm) && !bound && handles); /* v3.3 keeps unbound record */
    node.start = 9; CHECK(!ttm->func->bind(ttm, &mem) && bound && last_start == 9 && handles == 1);
    /* Destructor sees a bound record even if TTM already marked it unbound. */
    ttm_tt_destroy(ttm); CHECK(!allocs && !handles && !bound && binds == 3 && unbinds == 2);
    /* Allocation failures at every backend/AGP helper allocation are clean. */
    for (unsigned n = 1; n <= 5; n++) {
        unsigned before = calls; fail_at = before + n;
        ttm = create();
        if (ttm) { CHECK(ttm->func->bind(ttm, &mem) == -ENOMEM); ttm_tt_destroy(ttm); }
        fail_at = 0; CHECK(!allocs && !handles);
    }
    CHECK(!drm_agp_release(&dev) && releases == 1 && !dev.agp->acquired);
    ciuki_nv_agp_fini(&dev); CHECK(!dev.agp && !allocs);
    printf("AGP: shared ownership, TTM bind/failure/rebind/destroy, dummy page, mappings, allocation unwind PASS\n");
    return 0;
}
