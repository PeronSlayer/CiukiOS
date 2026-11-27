/* fx-r300 round 8: the kernel platform's AGP seam (src/kernel/drivers/video/
 * linuxdrm/agp_kernel.c) over a fake agpgart port (include/ciuki/agp.h) and
 * a fake PCI registry: the bridge brought up once, at the first request of
 * a whole module being bound, with its owner function as the requester,
 * then pci_set_master; the port's DRM calls for acquire/release/info/
 * enable, its user-memory calls for alloc/bind/unbind/free, its flush;
 * cant_use_aperture 0; a refused bring-up answers -ENODEV for the boot
 * (upstream radeon then takes the PCI GART); no request before a module is
 * being bound reaches the port.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/agp.h>
#include <ciuki/registry.h>
#include "../../src/kernel/drivers/video/linuxdrm/linuxdrm.h"
#include "../../src/kernel/drivers/video/linuxdrm/agp_kernel.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

void klog(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); }

/* ---- the PCI registry ---- */
static struct pci_func funcs[3] = {
    {.bus = 0, .dev = 0, .fn = 0, .vendor = 0x8086, .device = 0x2570},                       /* i865 host bridge */
    {.bus = 0, .dev = 1, .fn = 0, .vendor = 0x8086, .device = 0x2571},                       /* its AGP port */
    {.bus = 1, .dev = 0, .fn = 0, .vendor = 0x1002, .device = 0x4e48, .sub_vendor = 0x1002, .sub_device = 0x0002,
     .class_code = 3, .subclass = 0, .revision = 1, .bar = {0xd0000008u, 0xc001u, 0xfe9f0000u}},
};
unsigned pci_count(void) { return 3; }
const struct pci_func *pci_get(unsigned i) { return i < 3 ? &funcs[i] : NULL; }

/* ---- the layer: the device being bound and its owner ---- */
static struct linuxdrm_owner owner = {.size = sizeof(owner), .name = "0000:01:00.0", .vendor = 0x1002,
                                      .device = 0x4e48, .bus = 1, .slot = 0, .function = 0};
static int binding;
struct linuxdrm_device *linuxdrm_active(void) { return binding ? (struct linuxdrm_device *)&owner : NULL; }
const struct linuxdrm_owner *linuxdrm_owner_of(const struct linuxdrm_device *d)
{ return d == (const struct linuxdrm_device *)&owner ? &owner : NULL; }

/* ---- the agpgart port ---- */
static struct {
    int bringup_error, acquired, enable_error, free_error, release_error;
    unsigned bringups, masters, acquires, releases, infos, enables, allocs, binds, unbinds, frees, flushes;
    struct ciuki_agp_pci requester;
    uint32_t mode, alloc_pages, bind_start, bind_pages, bind_first;
    bool alloc_cached;
} port;
int ciuki_agp_bringup(const struct ciuki_agp_pci *r, struct ciuki_agp_status *out)
{
    port.bringups++;
    port.requester = *r;
    *out = (struct ciuki_agp_status){.up = !port.bringup_error, .reason = port.bringup_error ? "no_bridge" : "up",
        .chipset = "Intel i865", .vendor = 0x8086, .device = 0x2570, .aperture_base = 0xe0000000u,
        .aperture_bytes = 128u << 20, .mode = 0x1f000a1bu, .major = 3, .minor = 0};
    return port.bringup_error;
}
int ciuki_agp_set_master(void) { port.masters++; return 0; }
int ciuki_agp_drm_acquire(void) { port.acquires++; if (port.acquired) return -EBUSY; port.acquired = 1; return 0; }
int ciuki_agp_drm_release(void) { port.releases++; if (port.release_error) return port.release_error; port.acquired = 0; return 0; }
int ciuki_agp_drm_info(struct ciuki_agp_info *out)
{
    port.infos++;
    *out = (struct ciuki_agp_info){.mode = 0x1f000a1bu, .aperture_base = 0xe0000000u, .aperture_bytes = 128u << 20,
        .memory_allowed = 112u << 20, .memory_used = 8192, .bridge_vendor = 0x8086, .bridge_device = 0x2570,
        .version_major = 3, .version_minor = 0};
    return 0;
}
int ciuki_agp_drm_enable(uint32_t mode) { port.enables++; port.mode = mode; return port.enable_error; }
int ciuki_agp_user_alloc(uint32_t pages, bool cached, uint32_t *handle)
{ port.allocs++; port.alloc_pages = pages; port.alloc_cached = cached; *handle = 0x40000003u; return 0; }
int ciuki_agp_user_bind(uint32_t handle, uint32_t pg_start, const uint32_t *phys, uint32_t pages)
{
    port.binds++; port.bind_start = pg_start; port.bind_pages = pages; port.bind_first = phys[0];
    return handle == 0x40000003u ? 0 : -EINVAL;
}
int ciuki_agp_user_unbind(uint32_t handle) { port.unbinds++; return handle == 0x40000003u ? 0 : -EINVAL; }
int ciuki_agp_user_free(uint32_t handle) { port.frees++; return port.free_error ? port.free_error : (handle == 0x40000003u ? 0 : -EINVAL); }
int ciuki_agp_flush(void) { port.flushes++; return 0; }

/* Second process (argument "refused"): the port refuses the bring-up (no
 * AGP chipset driver for the host bridge): -ENODEV for every request, the
 * bring-up never tried again, nothing else reaches the port. */
static int refused(void)
{
    const struct linuxdrm_agp *a = &linuxdrm_kernel_agp;
    struct linuxdrm_agp_info info;
    struct linuxdrm_kernel_agp_stats st;
    uint32_t handle = 0;
    binding = 1;
    port.bringup_error = -ENODEV;
    CHECK(a->info(a->ctx, &info) == -ENODEV && a->acquire(a->ctx) == -ENODEV && a->enable(a->ctx, 4) == -ENODEV);
    CHECK(a->alloc(a->ctx, 1, 0, &handle) == -ENODEV && a->flush(a->ctx) == -ENODEV);
    CHECK(port.bringups == 1 && port.masters == 0 && port.acquires == 0 && port.infos == 0 && port.allocs == 0);
    linuxdrm_kernel_agp_stats(&st);
    CHECK(!st.up && st.bringup_refusals == 1 && !strcmp(st.reason, "no_bridge"));
    printf("agp seam (refused bring-up): -ENODEV for every request, no retry, nothing else reaches the port PASS\n");
    if (failures) { printf("linuxdrm_agp_kernel_test: %d/%d checks failed\n", failures, checks); return 1; }
    return 0;
}

static int explicit_binding(const char *mode)
{
    struct linuxdrm_kernel_agp_binding b = {0}, other = {0};
    uint32_t lo = (uint32_t)(uintptr_t)&b, hi = lo + sizeof(b);
    CHECK(linuxdrm_kernel_agp_unbind(NULL) == -EINVAL);
    CHECK(!linuxdrm_kernel_agp_unbind(&b) && !linuxdrm_kernel_agp_references(lo, hi));
    struct pci_func invalid = funcs[2]; invalid.device++;
    CHECK(linuxdrm_kernel_agp_bind(NULL, &b) == -EINVAL);
    CHECK(linuxdrm_kernel_agp_bind(&invalid, &b) == -ENODEV && !b.ops.ctx);
    CHECK(!linuxdrm_kernel_agp_bind(&funcs[2], &b) && b.ops.ctx == &b && b.requester == &funcs[2]);
    CHECK(!binding && !port.bringups); /* binding is lazy; no active v6.1 device */
    const struct linuxdrm_agp *a = &b.ops;
    struct linuxdrm_agp_info i;
    CHECK(a->enable(a->ctx, 1) == -ENODEV && !port.enables);
    CHECK(a->alloc(a->ctx, 2, 0, NULL) == -ENODEV && !port.allocs);
    if (!strcmp(mode, "bound-refused")) port.bringup_error = -ENODEV;
    int e = a->info(a->ctx, &i);
    if (port.bringup_error) {
        CHECK(e == -ENODEV && a->acquire(a->ctx) == -ENODEV && port.bringups == 1);
    } else {
        CHECK(!e && !binding && port.bringups == 1 && port.requester.device == funcs[2].device);
        CHECK(!linuxdrm_kernel_agp_bind(&funcs[0], &other));
        CHECK(other.ops.info(other.ops.ctx, &i) == -EBUSY && other.ops.acquire(other.ops.ctx) == -EBUSY);
        port.acquired = 1; /* another classic DRI client holds the shared bridge */
        CHECK(a->acquire(a->ctx) == -EBUSY && !b.acquired);
        a->release(a->ctx); CHECK(!port.releases && port.acquired);
        port.acquired = 0;
        CHECK(!a->acquire(a->ctx) && a->acquire(a->ctx) == -EBUSY);
        CHECK(linuxdrm_kernel_agp_references(lo, hi) == 1);
        CHECK(!linuxdrm_kernel_agp_references(lo, lo) && !linuxdrm_kernel_agp_references(hi, hi+1));
        struct linuxdrm_kernel_agp_binding saved = b;
        CHECK(linuxdrm_kernel_agp_unbind(&b) == -EBUSY && !memcmp(&saved, &b, sizeof(b)));
        CHECK(linuxdrm_kernel_agp_bind(&funcs[2], &b) == -EBUSY && b.acquired);
        const struct linuxdrm_agp *legacy = &linuxdrm_kernel_agp;
        unsigned releases_before = port.releases, frees_before = port.frees;
        legacy->release(legacy->ctx); legacy->free(legacy->ctx, 0x40000003u);
        CHECK(port.releases == releases_before && port.frees == frees_before && port.acquired);
        CHECK(legacy->enable(legacy->ctx, 1) == -EBUSY && legacy->flush(legacy->ctx) == -EBUSY);
        CHECK(!a->enable(a->ctx, 0x207));
        uint32_t h = 0, bus[2] = {0x01000000, 0x02000000};
        CHECK(!a->alloc(a->ctx, 2, 1, &h) && !a->bind(a->ctx, h, 4, bus, 2));
        CHECK(!a->flush(a->ctx) && !a->unbind(a->ctx, h));
        if (!strcmp(mode, "bound-free")) port.free_error = -EIO;
        a->free(a->ctx, h);
        if (port.free_error) {
            CHECK(b.error == -EIO && b.acquired && a->flush(a->ctx) == -EIO);
            a->release(a->ctx); CHECK(!port.releases && port.acquired);
        } else {
            if (!strcmp(mode, "bound-release")) port.release_error = -EIO;
            a->release(a->ctx);
            CHECK(b.acquired == !!port.release_error && b.error == port.release_error);
            if (!port.release_error) {
                CHECK(!port.acquired && a->flush(a->ctx) == -ENODEV);
                CHECK(!a->acquire(a->ctx)); a->release(a->ctx);
            }
        }
        if (b.error) CHECK(linuxdrm_kernel_agp_bind(&funcs[2], &b) == -EBUSY && b.acquired);
        CHECK(port.bringups == 1 && !binding);
    }
    if (b.error) {
        struct linuxdrm_kernel_agp_binding saved = b;
        CHECK(linuxdrm_kernel_agp_unbind(&b) == -EBUSY && !memcmp(&saved, &b, sizeof(b)));
        CHECK(linuxdrm_kernel_agp_references(lo, hi) == 1);
    } else {
        CHECK(!linuxdrm_kernel_agp_unbind(&b) && !b.requester && !b.ops.ctx);
        CHECK(!linuxdrm_kernel_agp_references(lo, hi) && !linuxdrm_kernel_agp_unbind(&b));
    }
    printf("AGP explicit %s: %u checks, %d failures\n", mode, checks, failures);
    return failures ? 1 : 0;
}
int main(int argc, char **argv)
{
    if (argc > 1 && !strncmp(argv[1], "bound", 5)) return explicit_binding(argv[1]);
    if (argc > 1 && !strcmp(argv[1], "refused")) return refused();
    const struct linuxdrm_agp *a = &linuxdrm_kernel_agp;
    struct linuxdrm_agp_info info;
    struct linuxdrm_kernel_agp_stats st;
    /* No whole module being bound: nothing reaches the port (no requester). */
    CHECK(a->info(a->ctx, &info) == -ENODEV && a->acquire(a->ctx) == -ENODEV && port.bringups == 0);
    linuxdrm_kernel_agp_stats(&st);
    CHECK(st.no_requester == 2 && !st.up);
    /* radeon_agp_head_init during the module's probe: agp_find_bridge (info)
     * brings the bridge up for the owner function, then pci_set_master. */
    binding = 1;
    CHECK(a->info(a->ctx, &info) == 0 && port.bringups == 1 && port.masters == 1 && port.infos == 1);
    CHECK(port.requester.bus == 1 && port.requester.dev == 0 && port.requester.vendor == 0x1002 &&
          port.requester.device == 0x4e48 && port.requester.sub_vendor == 0x1002 && port.requester.sub_device == 2 &&
          port.requester.bar[0] == 0xd0000008u && port.requester.class_code == 3);
    CHECK(info.mode == 0x1f000a1bu && info.aperture_base == 0xe0000000u && info.aperture_bytes == 128u << 20 &&
          info.max_memory_pages == (112u << 20) / 4096u && info.current_memory_pages == 2 && info.vendor == 0x8086 &&
          info.device == 0x2570 && info.version_major == 3 && info.cant_use_aperture == 0);
    /* acquire/enable/release: the port's DRM calls; a second acquire (a
     * classic DRI1 user holds it) answers -EBUSY. */
    CHECK(a->acquire(a->ctx) == 0 && port.acquires == 1 && a->acquire(a->ctx) == -EBUSY);
    CHECK(a->enable(a->ctx, 0x1f00020au) == 0 && port.mode == 0x1f00020au);
    /* user memory: alloc (cached flag), bind of the caller's pages, unbind, free, flush */
    uint32_t handle = 0, phys[2] = {0x01234000u, 0x05678000u};
    CHECK(a->alloc(a->ctx, 2, 1, &handle) == 0 && handle == 0x40000003u && port.alloc_pages == 2 && port.alloc_cached);
    CHECK(a->bind(a->ctx, handle, 16, phys, 2) == 0 && port.bind_start == 16 && port.bind_pages == 2 &&
          port.bind_first == 0x01234000u);
    CHECK(a->flush(a->ctx) == 0 && port.flushes == 1);
    CHECK(a->unbind(a->ctx, handle) == 0 && port.unbinds == 1);
    a->free(a->ctx, handle);
    CHECK(port.frees == 1);
    a->release(a->ctx);
    CHECK(port.releases == 1 && !port.acquired);
    /* Up once: later requests do not bring it up again. */
    CHECK(a->info(a->ctx, &info) == 0 && port.bringups == 1 && port.masters == 1);
    linuxdrm_kernel_agp_stats(&st);
    CHECK(st.up && st.bringups == 1 && st.masters == 1 && !strcmp(st.reason, "up"));
    printf("agp seam: no request before a module is bound; bring-up for the owner function (01:00.0 1002:4e48) at the "
           "first info, pci_set_master once; info with cant_use_aperture 0; acquire (-EBUSY when held), enable, "
           "release; alloc/bind/unbind/free/flush through the port's user-memory calls PASS\n");
    if (failures) { printf("linuxdrm_agp_kernel_test: %d/%d checks failed\n", failures, checks); return 1; }
    printf("linuxdrm_agp_kernel_test: %d checks PASS\n", checks);
    return 0;
}
