/* SPDX-License-Identifier: MIT
 * Actual shared mapping/hold/teardown services; physical provider is a model.
 * A held native owner and an in-flight provider must retain every mapping.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xddx.h"

static unsigned maps, unmaps, heaps;
static int map_error;
static bool empty_map;
static const char identity;

static void unchanged_during_callback(void)
{
    struct xddx *p = xddx_current;
    assert(p && p->mapping_callbacks == 1);
    struct xddx before = *p;
    unsigned mapped = maps, unmapped = unmaps, allocated = heaps;
    unsigned long generation = serverGeneration;
    ScrnInfoPtr scrn = xf86Screens[0];
    const struct xddx_layout layout = {16, 16, 64};
    const struct xddx_mode mode = {64, 64, 60};
    void *out = (void *)1;
    assert(xddx_fbman_hold(p, &identity) == -16);
    assert(pci_device_map_range(&p->dev, 0x1000000, 4096, 0, &out) == 16 && !out);
    out = (void *)1;
    assert(pci_device_map_legacy(&p->dev, 0xa0000, 0x10000, 0, &out) == 16 && !out);
    assert(!xf86MapDomainMemory(0, 0, &p->dev, 0xa0000, 0x10000));
    assert(pci_device_unmap_range(&p->dev, (void *)1, 4096) == 16);
    assert(pci_device_unmap_legacy(&p->dev, p->vga_map, p->vga_bytes) == 16);
    xf86UnMapVidMem(0, p->vga_map, p->vga_bytes);
    assert(xddx_close(p) == -16 && xddx_destroy(p) == -16);
    assert(xddx_enter(p, &layout, &mode) == -16 && xddx_leave(p) == -16);
    xddx_free_owner(0);
    xddx_free_all();
    xddx_reset_server();
    xddx_forget_screen(0);
    assert(xddx_current == p && serverGeneration == generation && xf86Screens[0] == scrn);
    assert(!memcmp(p, &before, sizeof(before)));
    assert(maps == mapped && unmaps == unmapped && heaps == allocated);
}
static void *allocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    void *p = calloc(1, bytes);
    if (p) ++heaps;
    return p;
}
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; assert(p && bytes && heaps); --heaps; free(p); }
static int map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    (void)ctx; (void)kind; (void)physical;
    unchanged_during_callback();
    if (map_error) return map_error;
    if (empty_map) return 0;
    *out = calloc(1, bytes);
    assert(*out);
    ++maps;
    return 0;
}
static void unmap(void *ctx, enum xddx_map_kind kind, void *p, uint32_t bytes)
{
    (void)ctx; (void)kind;
    assert(p && bytes);
    unchanged_during_callback();
    free(p);
    ++unmaps;
}
static uint32_t read_reg(void *ctx, uint32_t offset, unsigned width)
{ (void)ctx; (void)offset; (void)width; return 0; }
static void write_reg(void *ctx, uint32_t offset, unsigned width, uint32_t value)
{ (void)ctx; (void)offset; (void)width; (void)value; }
static int physical_read(void *ctx, uint64_t address, unsigned width, uint32_t *value)
{ (void)ctx; (void)address; (void)width; *value = 0; return 0; }
static int physical_write(void *ctx, uint64_t address, unsigned width, uint32_t value)
{ (void)ctx; (void)address; (void)width; (void)value; return 0; }
static uint8_t port_in(void *ctx, uint16_t port) { (void)ctx; (void)port; return 0; }
static void port_out(void *ctx, uint16_t port, uint8_t value) { (void)ctx; (void)port; (void)value; }
static void delay(void *ctx, unsigned us) { (void)ctx; (void)us; }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static Bool probe(DriverPtr driver, int flags) { (void)driver; (void)flags; return TRUE; }
static int mode_valid(uint16_t device, const struct xddx_layout *layout, const struct xddx_mode *mode, unsigned kb)
{ (void)device; (void)layout; (void)mode; (void)kb; return 0; }
static int last_row(ScrnInfoPtr scrn) { (void)scrn; return 0; }
static DriverRec driver = {.Probe = probe};
static const struct xddx_driver descriptor = {.driver = &driver, .mode_valid = mode_valid, .last_row = last_row};
static const struct xddx_pci pci = {.vendor = 0x1023, .device = 0x8500};
static const struct xddx_services services = {
    .alloc = allocate, .free = release, .map = map, .unmap = unmap,
    .reg_read = read_reg, .reg_write = write_reg, .port_in = port_in, .port_out = port_out,
    .delay_us = delay, .now_us = now
};

static void mapping_lifetime(bool multiple, bool bulk)
{
    struct xddx_services sv = services;
    if (multiple) { sv.physical_read = physical_read; sv.physical_write = physical_write; }
    struct xddx *p = NULL;
    assert(!xddx_open(&descriptor, &pci, &sv, NULL, 0, &p) && p);
    assert(xddx_alloc(16, 0)); /* bulk cleanup from any provider must retain it */
    /* Native hold admission uses the actual current server/screen records. */
    ScrnInfoRec scrn = {.scrnIndex = 0};
    p->current = &p->screens[0];
    p->current->open = true; p->current->scrn = &scrn;
    p->state = XDDX_ACTIVE; scrn.pScreen = &p->current->screen;
    xf86Screens[0] = &scrn;
    p->dev.regions[0].base_addr = 0x1000000;
    p->dev.regions[0].size = 0x100000;
    unsigned baseline = maps;
    for (unsigned error = 0; error < 2; ++error) {
        map_error = error ? 0 : -12; empty_map = error != 0;
        void *out = (void *)1;
        assert(pci_device_map_range(&p->dev, 0x1000000, 4096, 0, &out) == 12 && !out);
        assert(!p->mapping_callbacks && maps == baseline);
        for (unsigned i = 0; i < 32; ++i) assert(!p->maps[i].address);
        assert(!p->reg_map);
        p->fault = NULL;
    }
    map_error = 0; empty_map = false;
    void *reg = NULL, *frame = NULL, *vga = NULL;
    assert(!pci_device_map_range(&p->dev, 0x1000000, 4096, 0, &reg) && reg);
    assert(!pci_device_map_range(&p->dev, 0x1001000, 4096, PCI_DEV_MAP_FLAG_WRITE_COMBINE, &frame) && frame);
    assert(!pci_device_map_legacy(&p->dev, 0xa0000, 0x10000, 0, &vga) && vga);
    assert(maps == baseline + 3 && !p->mapping_callbacks);
    assert(!xddx_fbman_hold(p, &identity));
    unsigned held_maps = maps, held_unmaps = unmaps;
    for (unsigned lost = 0; lost < 2; ++lost) {
        if (lost) { p->fault = "lost_generation"; ++serverGeneration; }
        struct xddx before = *p;
        void *out = (void *)1;
        assert(pci_device_map_range(&p->dev, 0x1002000, 4096, 0, &out) == 16 && !out);
        out = (void *)1;
        assert(pci_device_map_legacy(&p->dev, 0xa0000, 0x10000, 0, &out) == 16 && !out);
        assert(!xf86MapDomainMemory(0, 0, &p->dev, 0xa0000, 0x10000));
        assert(pci_device_unmap_range(&p->dev, reg, 4096) == 16);
        assert(pci_device_unmap_range(&p->dev, frame, 4096) == 16);
        assert(pci_device_unmap_legacy(&p->dev, vga, 0x10000) == 16);
        xf86UnMapVidMem(0, vga, 0x10000);
        assert(!memcmp(p, &before, sizeof(before)));
        assert(maps == held_maps && unmaps == held_unmaps);
        ((unsigned char *)reg)[0] = 0x12; ((unsigned char *)frame)[0] = 0x34;
        ((unsigned char *)vga)[0] = 0x56; /* ASan detects a prematurely unmapped/free alias */
    }
    assert(!xddx_fbman_release(p, &identity)); /* retained cleanup after loss */
    if (!bulk) {
        assert(!pci_device_unmap_range(&p->dev, reg, 4096));
        assert(!pci_device_unmap_range(&p->dev, frame, 4096));
        if (multiple) assert(!pci_device_unmap_legacy(&p->dev, vga, 0x10000));
        else xf86UnMapVidMem(0, vga, 0x10000);
        assert(!p->mapping_callbacks && unmaps == held_unmaps + 3);
        p->fault = NULL;
        /* The old domain mapper uses the same guarded provider and works again. */
        vga = xf86MapDomainMemory(0, 0, &p->dev, 0xa0000, 0x10000);
        assert(vga);
        xf86UnMapVidMem(0, vga, 0x10000);
    }
    p->fault = NULL; p->current = NULL; p->state = XDDX_CLOSED;
    assert(!xddx_destroy(p)); /* actual bulk release also runs callback probes */
    assert(!xddx_current && !heaps && maps == unmaps);
}
int main(void)
{
    mapping_lifetime(false, false);
    mapping_lifetime(true, false);
    mapping_lifetime(false, true);
    mapping_lifetime(true, true);
    puts("xddx native mapping retention: both mapping profiles, loss, retry, callback exclusion and bulk teardown PASS");
    return 0;
}
