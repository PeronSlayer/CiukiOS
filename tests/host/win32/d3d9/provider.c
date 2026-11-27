/* Private Wine resource contract, real Wine storage and transfers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define DD_PROVIDER_API WINAPI
#include "../../../../sdk/win32/ddraw/provider.h"
extern const struct dd_provider_ops *WINAPI ddraw_native_ciuki_ddraw_provider(uint32_t, uint32_t);
extern unsigned d3d_display_changes;
#define OK(x) do { HRESULT r = (x); if (FAILED(r)) fprintf(stderr, "%s: %#x at %d\n", #x, (unsigned)r, __LINE__); assert(SUCCEEDED(r)); } while (0)
void provider_resources(void)
{
    const struct dd_provider_ops *ops;
    struct dd_provider_display display = {(uintptr_t)7, DDSCL_NORMAL, 320, 240, 32, 1};
    struct dd_provider_surface desc = {13, 9, DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN,
        DDPF_RGB, 32, 0xff0000, 0xff00, 0xff, 0, 7};
    struct dd_provider_palette palette = {.flags = DDPCAPS_8BIT | DDPCAPS_ALLOW256};
    int32_t rectangles[] = {0, 0, 7, 9, 9, 1, 13, 8};
    struct dd_provider_clipper clipper = {0, 2, rectangles};
    void *root = NULL, *view = NULL, *p = NULL, *c = NULL, *alias = NULL;
    uint8_t source[9 * 60], result[9 * 64];
    unsigned baseline = d3d_display_changes;
    assert(!ddraw_native_ciuki_ddraw_provider(DD_PROVIDER_VERSION + 1, sizeof(*ops)));
    assert(!ddraw_native_ciuki_ddraw_provider(DD_PROVIDER_VERSION, sizeof(*ops) - 1));
    ops = ddraw_native_ciuki_ddraw_provider(DD_PROVIDER_VERSION, sizeof(*ops));
    assert(ops && ops->version == DD_PROVIDER_VERSION && ops->size == sizeof(*ops));
    OK(ops->open(0, 1, &root)); assert(root);
    OK(ops->display(root, &display));
    OK(ops->query(root, &IID_IDirect3D7, &alias)); assert(alias); ops->release(alias);
    OK(ops->surface(root, &desc, &view)); assert(view);
    {
        struct dd_provider_surface depth = {13, 9, DDSCAPS_SYSTEMMEMORY | DDSCAPS_ZBUFFER,
            DDPF_ZBUFFER, 16, 0, 0xffff, 0, 0, 7};
        void *z = NULL;
        OK(ops->surface(root, &depth, &z));
        OK(ops->attach(view, z, 1));
        OK(ops->attach(view, z, 1));
        ops->release(z); /* the private target owns its depth edge */
        OK(ops->attach(view, NULL, 0));
        OK(ops->attach(view, NULL, 0));
    }
    memset(source, 0xa5, sizeof(source));
    for (unsigned y = 0; y < 9; ++y)
        for (unsigned x = 0; x < 52; ++x) source[y * 60 + x] = x * 17 + y * 29;
    OK(ops->transfer(view, DD_PROVIDER_UPLOAD, source, 60, 52, 9));
    memset(result, 0xcc, sizeof(result));
    OK(ops->transfer(view, DD_PROVIDER_DOWNLOAD, result, 64, 52, 9));
    for (unsigned y = 0; y < 9; ++y)
        for (unsigned x = 0; x < 64; ++x)
            assert(result[y * 64 + x] == (x < 52 ? (uint8_t)(x * 17 + y * 29) : 0xcc));
    assert(ops->transfer(view, DD_PROVIDER_DOWNLOAD, result, 64, 51, 9) == E_INVALIDARG);
    OK(ops->transfer(view, DD_PROVIDER_DOWNLOAD, result, 64, 52, 9)); /* invalid transfer unlocked */
    OK(ops->clipper(root, &clipper, &c)); OK(ops->bind(view, DD_PROVIDER_CLIPPER, c));
    ops->release(c);
    OK(ops->bind(view, DD_PROVIDER_CLIPPER, NULL));
    ops->release(view);
    desc.bits = 8; desc.pixel_flags = DDPF_RGB | DDPF_PALETTEINDEXED8;
    desc.red = desc.green = desc.blue = 0;
    OK(ops->surface(root, &desc, &view));
    OK(ops->palette(root, &palette, &p)); OK(ops->bind(view, DD_PROVIDER_PALETTE, p));
    ops->release(p);
    /* Private DD7 surfaces keep their private root, independently of the
     * public creation-interface ownership tests in the authored engine. */
    ops->release(root);
    OK(ops->transfer(view, DD_PROVIDER_UPLOAD, source, 60, 13, 9));
    OK(ops->transfer(view, DD_PROVIDER_DOWNLOAD, result, 64, 13, 9));
    for (unsigned y = 0; y < 9; ++y) assert(!memcmp(source + y * 60, result + y * 64, 13));
    ops->release(view);
    assert(d3d_display_changes == baseline);
    puts("PASS Wine private provider: version/size, pitched RGB/indexed transfers, palette/clipper, parent-first release, no display changes");
}
