/* fx-kmod K2, lane unbind: the kernel-resident X server's retained pointers
 * into a display module's DDX port (docs/design/kernel-modules.md KM10.7
 * rules 2 and 3, KM10.9; section 12; directive K2: one X server in the
 * kernel, exported to the modules' ports). xddx_references(lo, hi) is the
 * scanner of the RETAINS table `xddx` (xddx_open, released by xddx_destroy);
 * xddx_forget(lo, hi) gives back, at the module's release, the ScrnInfo
 * private slots the port allocated, so a port loaded again finds them free.
 * Built by tests/host/test_xddx.py with the shared server sources (SHARED),
 * as xddx_hooks_test.c. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xddx.h"

static unsigned live;
static const void *glx_provider_root;
unsigned __real_xddx_glx_references(uint32_t, uint32_t);
unsigned __wrap_xddx_glx_references(uint32_t lo, uint32_t hi)
{
    uint32_t at = (uint32_t)(uintptr_t)glx_provider_root;
    return __real_xddx_glx_references(lo, hi) + (glx_provider_root && at >= lo && at < hi);
}
static void *allocate(void *ctx, unsigned long size) { (void)ctx; void *p = calloc(1, size); if (p) live++; return p; }
static void release(void *ctx, void *p, unsigned long size) { (void)ctx; assert(p && size && live); live--; free(p); }
static void delay(void *ctx, unsigned us) { (void)ctx; (void)us; }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static int map(void *ctx, enum xddx_map_kind kind, uint64_t phys, uint32_t size, void **out)
{ (void)ctx; (void)kind; (void)phys; (void)size; (void)out; return -1; }
static void unmap(void *ctx, enum xddx_map_kind kind, void *p, uint32_t size) { (void)ctx; (void)kind; (void)p; (void)size; }
static uint32_t reg_read(void *ctx, uint32_t at, unsigned width) { (void)ctx; (void)at; (void)width; return 0; }
static void reg_write(void *ctx, uint32_t at, unsigned width, uint32_t v) { (void)ctx; (void)at; (void)width; (void)v; }
static uint8_t port_in(void *ctx, uint16_t port) { (void)ctx; (void)port; return 0; }
static void port_out(void *ctx, uint16_t port, uint8_t v) { (void)ctx; (void)port; (void)v; }
static Bool probe(DriverPtr driver, int flags) { (void)driver; (void)flags; return TRUE; }
static int mode_valid(uint16_t dev, const struct xddx_layout *l, const struct xddx_mode *m, unsigned kb)
{ (void)dev; (void)l; (void)m; (void)kb; return 0; }
static int last_row(ScrnInfoPtr scrn) { (void)scrn; return 0; }

/* The fake module: the port's descriptor, its services table, the upstream
 * DriverRec and its data, all in one image as in a loaded module's runs. */
static struct {
    struct xddx_driver port;
    struct xddx_services sv;
    DriverRec driver;
    unsigned char data[64];
} module;
static const struct xddx_pci pci = {.vendor = 0x1234, .device = 0x5678};

/* The port's text: the server records the caller of
 * xf86AllocateScrnInfoPrivateIndex; this one lies in its own section, whose
 * bounds stand for the module's read-only run. No tail call: the recorded
 * return address must be inside it, as in a driver that stores the index. */
__attribute__((noinline, disable_tail_calls, section("xddx_module_text"))) int module_alloc_index(void)
{ return xf86AllocateScrnInfoPrivateIndex(); }
extern const char __start_xddx_module_text[], __stop_xddx_module_text[];
/* The server's own modules (vgaHW, crtc.c) allocate from kernel text. */
__attribute__((noinline, disable_tail_calls)) static int kernel_alloc_index(void) { return xf86AllocateScrnInfoPrivateIndex(); }

int main(void)
{
    module.driver.Probe = probe;
    module.port = (struct xddx_driver){.driver = &module.driver, .mode_valid = mode_valid, .last_row = last_row};
    module.sv = (struct xddx_services){.alloc = allocate, .free = release, .delay_us = delay, .now_us = now, .map = map,
        .unmap = unmap, .reg_read = reg_read, .reg_write = reg_write, .port_in = port_in, .port_out = port_out};
    uint32_t lo = (uint32_t)(uintptr_t)&module, hi = lo + (uint32_t)sizeof(module);
    uint32_t tlo = (uint32_t)(uintptr_t)__start_xddx_module_text, thi = (uint32_t)(uintptr_t)__stop_xddx_module_text;
    assert(tlo < thi && (thi <= lo || tlo >= hi));

    /* No run: nothing of the module is retained. */
    assert(!xddx_current && !xddx_references(lo, hi));
    /* The port runs the server: the run names its descriptor and services. */
    struct xddx *p = NULL;
    assert(xddx_open(&module.port, &pci, &module.sv, NULL, 0, &p) == 0 && p && xddx_current == p);
    unsigned open_refs = xddx_references(lo, hi);
    /* The common scanner must dispatch the GLX retained-provider scan,
     * even if the run's ordinary port/services roots did not change. */
    glx_provider_root = module.data;
    assert(xddx_references(lo, hi) == open_refs + 1);
    glx_provider_root = NULL;
    assert(xddx_references(lo, hi) == open_refs);
    assert(open_refs == 2);                              /* p->driver, p->sv (p itself is the allocator's) */
    assert(!xddx_references(hi, hi + 4096));             /* only the module's range counts */
    /* Exported mutable data a driver may store into is scanned too. */
    inputInfo.pointer = module.data;
    assert(xddx_references(lo, hi) == open_refs + 1);
    inputInfo.pointer = NULL;
    struct xddx_services kernel_services=module.sv;
    kernel_services.drm=(const struct xddx_drm_ops *)module.data;
    kernel_services.drm_ctx=module.data;
    p->sv=&kernel_services;
    assert(xddx_references(lo,hi)==open_refs+1); /* one table root replaced by two DRM roots */
    p->sv=&module.sv;
    /* Even without a published DRI backend, a retained physical setup's
     * kernel identity pins the module, screen and allocator. No callback
     * or other module's unbind is allowed to erase that identity. */
    p->framebuffer_owner = module.data;
    assert(xddx_references(lo, hi) == open_refs + 1);
    assert(xddx_unbind(lo, hi) == -16 && xddx_current == p && live);
    assert(p->framebuffer_owner == module.data);
    assert(xddx_fbman_release(p, module.data + 1) == -13);
    assert(!xddx_fbman_release(p, module.data));
    assert(xddx_references(lo, hi) == open_refs);
    /* A native scanout also retains its module identity until fbdev has
     * withdrawn every CPU view. It permits drawing, but pins topology. */
    p->scanout_owner = module.data;
    assert(xddx_references(lo, hi) == open_refs + 1);
    assert(xddx_unbind(lo, hi) == -16 && xddx_current == p && live);
    assert(xddx_scanout_release(p, module.data + 1) == -13);
    p->mapping_callbacks = 1;
    assert(xddx_scanout_release(p, module.data) == -16 && p->scanout_owner == module.data);
    p->mapping_callbacks = 0;
    assert(!xddx_scanout_release(p, module.data));
    assert(xddx_references(lo, hi) == open_refs);
    puts("PASS xddx unbind: an open run retains the port's descriptor and services (and an input pointer a driver stored)");

    /* ScrnInfo private slots: the server's own module keeps one for the
     * kernel's life; the port takes the other seven, an eighth is refused. */
    int server_index = kernel_alloc_index();
    assert(server_index >= 0);
    int taken[8], n = 0;
    for (int i; (i = module_alloc_index()) >= 0;) taken[n++] = i;
    assert(n == 7);
    /* The release with the run still open frees nothing. */
    xddx_forget(tlo, thi);
    assert(module_alloc_index() == -1);
    /* The display binding's end destroys the run of the module's port (the
     * port's stop only left the VT); another range is not this run's. */
    assert(!xddx_unbind(hi, hi + 4096) && xddx_current == p);
    assert(xddx_unbind(lo, hi) == 0 && !xddx_current && !xddx_references(lo, hi) && !live);
    assert(!xddx_unbind(lo, hi));                       /* no run: nothing to do */
    for (unsigned i = 0; i < MAXSCREENS; i++) assert(!xf86Screens[i] && !screenInfo.screens[i]);
    assert(!ConfiguredMonitor);
    puts("PASS xddx unbind: the binding's end destroys the module port's run (xddx_unbind); nothing of it survives: "
         "no screen, monitor or run record, the scan finds nothing");

    /* The module's release gives the port's slots back; the server's stays. */
    xddx_forget(tlo, thi);
    int again[8], m = 0;
    for (int i; (i = module_alloc_index()) >= 0;) again[m++] = i;
    assert(m == 7);
    for (int i = 0; i < m; i++) assert(again[i] != server_index && again[i] == taken[i]);
    /* Ten reloads in a row never exhaust the eight slots. */
    for (unsigned reload = 0; reload < 10; reload++) {
        xddx_forget(tlo, thi);
        int k = 0;
        for (int i; (i = module_alloc_index()) >= 0;) k++;
        assert(k == 7);
    }
    puts("PASS xddx unbind: the module's release frees the ScrnInfo private slots its port allocated (the server's "
         "own slot kept); ten reloads allocate the same seven slots");
    return 0;
}
