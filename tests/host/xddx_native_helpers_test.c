/* Native PCI byte transfers, metadata and borrowed EXA payload lifetimes.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "picturestr.h"
#include "xf86xvmc.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx instance;
static unsigned live, attempts, refuse, reads, writes, fail_read, fail_write;
static unsigned char config[256];
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++attempts == refuse) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(ptr && live); live--; free(ptr); }
static int cfg_read(void *ctx, unsigned offset, uint32_t *value)
{
    (void)ctx; assert(!(offset & 3) && offset <= 252);
    if (++reads == fail_read) return -5;
    memcpy(value, config + offset, 4); return 0;
}
static int cfg_write(void *ctx, unsigned offset, uint32_t mask, uint32_t value)
{
    (void)ctx; assert(!(offset & 3) && offset <= 252);
    if (++writes == fail_write) return -5;
    uint32_t before; memcpy(&before, config + offset, 4);
    before = (before & ~mask) | (value & mask); memcpy(config + offset, &before, 4); return 0;
}
static void pci_tests(struct xddx_services *sv)
{
    unsigned cases = 0;
    for (unsigned offset = 0; offset <= 256; offset++) for (unsigned bytes = 0; bytes <= 16 && bytes <= 256-offset; bytes++) {
        unsigned char out[18], input[16], expected[256];
        for (unsigned i = 0; i < 256; i++) config[i] = (unsigned char)(i * 29 + 3);
        for (unsigned i = 0; i < 16; i++) input[i] = (unsigned char)(i * 7 + 11);
        memset(out, 0xa5, sizeof(out)); reads = writes = 0;
        pciaddr_t count = 999;
        assert(!pci_device_cfg_read(&instance.dev, out + 1, offset, bytes, &count));
        assert(count == bytes && !memcmp(out + 1, config + offset, bytes));
        assert(out[0] == 0xa5 && out[bytes + 1] == 0xa5);
        assert(reads == (bytes ? ((offset & 3) + bytes + 3) / 4 : 0));
        memcpy(expected, config, 256); memcpy(expected + offset, input, bytes);
        assert(!pci_device_cfg_write(&instance.dev, input, offset, bytes, &count));
        assert(count == bytes && !memcmp(config, expected, 256));
        assert(writes == (bytes ? ((offset & 3) + bytes + 3) / 4 : 0));
        cases++;
    }
    unsigned char out[8]; memset(out, 0xa5, sizeof(out)); pciaddr_t count = 99;
    reads = 0; fail_read = 2;
    assert(pci_device_cfg_read(&instance.dev, out, 1, 7, &count) == 5 && count == 3 && reads == 2);
    assert(out[3] == 0xa5 && instance.fault); fail_read = 0; instance.fault = NULL;
    writes = 0; fail_write = 2;
    assert(pci_device_cfg_write(&instance.dev, out, 1, 7, &count) == 5 && count == 3 && writes == 2);
    assert(instance.fault);
    assert(pci_device_cfg_write(&instance.dev, out, 0, 1, &count) == 5 && !count && writes == 2);
    instance.fault = NULL; fail_write = 0;
    sv->config_write = NULL; writes = 0;
    assert(pci_device_cfg_write(&instance.dev, out, 1, 7, &count) == 19 && !count && !writes);
    sv->config_write = cfg_write;
    assert(pci_device_cfg_read(&instance.dev, out, 255, 2, &count) == 22 && !count);
    assert(pci_device_cfg_write(&instance.dev, NULL, 0, 1, &count) == 22 && !count);
    assert(pci_device_cfg_read(&instance.dev, out, (pciaddr_t)-1, 1, &count) == 22 && !count);
    struct pci_device foreign = instance.dev;
    assert(pci_device_cfg_write(&foreign, out, 0, 4, &count) == 19 && !count);
    printf("xddx native PCI: %u ranges, boundaries, partial failure and write refusal PASS\n", cases);
}
int main(void)
{
    struct xddx_services sv = {.alloc = allocate, .free = release, .config_read = cfg_read, .config_write = cfg_write};
    instance.sv = &sv; xddx_current = &instance; pci_tests(&sv);
    assert(xorgGetVersion() == 10707000);
    unsigned long failures = instance.alloc_failures;
    assert(!xddx_alloc(0, 0) && !xddx_calloc(0, 42) && instance.alloc_failures == failures);
    assert(!xddx_calloc((size_t)-1, 2) && instance.alloc_failures == failures + 1);
    instance.alloc_owner = 1;
    ScreenPtr screen = &instance.screens[0].screen;
    *screen = (ScreenRec){.totalPixmapSize = sizeof(PixmapRec), .CreatePixmap = fbCreatePixmap,
        .DestroyPixmap = fbDestroyPixmap, .ModifyPixmapHeader = miModifyPixmapHeader};
    ScrnInfoRec scrn = {.pScreen = screen, .depth = 24};
    instance.screens[0].scrn = &scrn; instance.current = &instance.screens[0]; xf86Screens[0] = &scrn;
    assert(xf86GetDepth() == 24);
    for (int order = 0; order <= 5; order++) assert(PictureSetSubpixelOrder(screen, order) && screen->subpixel_order == order);
    assert(!PictureSetSubpixelOrder(screen, 6) && screen->subpixel_order == 5);
    ScreenRec foreign_screen = {0}; assert(!PictureSetSubpixelOrder(&foreign_screen, 0));
    int payload = 42;
    for (unsigned cut = 1; cut <= 4; cut++) {
        PixmapPtr pixmap = fbCreatePixmap(screen, 4, 2, 24, 0); assert(pixmap);
        unsigned before = attempts;
        assert(!exaGetPixmapDriverPrivate(pixmap) && attempts == before);
        refuse = attempts + cut;
        Bool bound = xddx_bind_pixmap_driver_private(pixmap, &payload); refuse = 0;
        assert(exaGetPixmapDriverPrivate(pixmap) == (bound ? &payload : NULL));
        assert(xddx_bind_pixmap_driver_private(pixmap, &payload));
        before = attempts; assert(exaGetPixmapDriverPrivate(pixmap) == &payload && attempts == before);
        struct xddx other = {.sv = &sv}; xddx_current = &other;
        assert(!exaGetPixmapDriverPrivate(pixmap) && !xddx_bind_pixmap_driver_private(pixmap, &payload));
        xddx_current = &instance;
        assert(xddx_bind_pixmap_driver_private(pixmap, NULL) && !exaGetPixmapDriverPrivate(pixmap));
        assert(fbDestroyPixmap(pixmap) && !live);
    }
    refuse = attempts + 1; assert(!xf86XvMCCreateAdaptorRec()); refuse = 0;
    XF86MCAdaptorPtr adaptor = xf86XvMCCreateAdaptorRec(); assert(adaptor);
    assert(!xf86XvMCScreenInit(screen, 1, &adaptor)); xf86XvMCDestroyAdaptorRec(adaptor);
    xddx_objects_reset(); xddx_free_all(); assert(!live);
    xddx_current = NULL; assert(xf86GetDepth() == -1);
    puts("xddx native payloads: allocation cuts, read-only getter, instance/lifetime, subpixel and XvMC refusal PASS");
    return 0;
}
