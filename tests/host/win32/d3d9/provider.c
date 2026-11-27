/* Private Wine resource contract, real Wine storage and transfers.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define DD_PROVIDER_API WINAPI
#include "../../../../sdk/win32/ddraw/provider.h"
extern const struct dd_provider_ops *WINAPI ddraw_native_ciuki_ddraw_provider(uint32_t, uint32_t);
extern unsigned d3d_display_changes;
extern size_t d3d_calloc_fail_size;
extern unsigned d3d_calloc_failures;
#define OK(x) do { HRESULT r = (x); if (FAILED(r)) fprintf(stderr, "%s: %#x at %d\n", #x, (unsigned)r, __LINE__); assert(SUCCEEDED(r)); } while (0)
static uint64_t charged[2], peak, limit = UINT64_MAX;
static int32_t WINAPI account(void *context, uint32_t kind, uint64_t bytes, uint32_t reserve)
{
    assert(context == charged && kind >= 1 && kind <= 2);
    uint64_t used = charged[0] + charged[1];
    if (reserve) {
        if (used > limit || bytes > limit - used) return DDERR_OUTOFVIDEOMEMORY;
        charged[kind - 1] += bytes;
        if (used + bytes > peak) peak = used + bytes;
    } else {
        assert(charged[kind - 1] >= bytes);
        charged[kind - 1] -= bytes;
    }
    return S_OK;
}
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
    const struct dd_provider_budget budget = {charged, account};
    OK(ops->open(0, 1, &budget, &root)); assert(root);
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
    assert(!charged[0] && !charged[1] && peak);
    /* Refuse an actual private allocation before it consumes storage, then
     * retry on the same root. Failure may not leave an unowned reservation. */
    OK(ops->open(0, 1, &budget, &root));
    OK(ops->display(root, &display));
    limit = 0; view = (void *)1;
    HRESULT hr = ops->surface(root, &desc, &view);
    if (SUCCEEDED(hr)) {
        assert(FAILED(ops->transfer(view, DD_PROVIDER_UPLOAD, source, 60, 13, 9)));
        ops->release(view);
    } else assert(!view);
    assert(!charged[0] && !charged[1]);
    limit = UINT64_MAX;
    OK(ops->surface(root, &desc, &view));
    OK(ops->transfer(view, DD_PROVIDER_UPLOAD, source, 60, 13, 9));
    assert(charged[1]);
    uint64_t padded = charged[1];
    ops->release(view);
    assert(!charged[0] && !charged[1]);
    OK(ops->surface(root, &desc, &view));
    unsigned failures = d3d_calloc_failures;
    d3d_calloc_fail_size = padded;
    assert(FAILED(ops->transfer(view, DD_PROVIDER_UPLOAD, source, 60, 13, 9)));
    assert(d3d_calloc_failures == failures + 1 && !d3d_calloc_fail_size);
    /* Wine may keep successfully prepared helper resources on a failed
     * map. Releasing the candidate must also return the failed allocation's
     * reservation, which has no heap pointer for cleanup to discover. */
    ops->release(view);
    assert(!charged[0] && !charged[1]);
    OK(ops->surface(root, &desc, &view));
    OK(ops->transfer(view, DD_PROVIDER_UPLOAD, source, 60, 13, 9));
    ops->release(view); ops->release(root);
    assert(!charged[0] && !charged[1]);
    printf("Wine private resource accounting: peak=%llu balance=0, admission refusal/retry passed\n", (unsigned long long)peak);
    puts("PASS Wine private provider: version/size, pitched RGB/indexed transfers, palette/clipper, parent-first release, no display changes");
}

/* Use upstream SDK types as the caps-layout oracle for the authored bridge. */
struct format_list { unsigned count; DDPIXELFORMAT formats[32]; };
static HRESULT CALLBACK format7(DDPIXELFORMAT *pf, void *context)
{
    struct format_list *list = context;
    assert(dd_provider_rgb_supported(pf->dwFlags, pf->dwRGBBitCount,
            pf->dwRBitMask, pf->dwGBitMask, pf->dwBBitMask, pf->dwRGBAlphaBitMask));
    assert(list->count < 32);
    list->formats[list->count++] = *pf;
    return DDENUMRET_OK;
}
static HRESULT CALLBACK format1(DDSURFACEDESC *d, void *context)
{
    assert(d->dwFlags == (DDSD_CAPS | DDSD_PIXELFORMAT) && d->ddsCaps.dwCaps == DDSCAPS_TEXTURE);
    return format7(&d->ddpfPixelFormat, context);
}
void provider_format_contract(void *object, unsigned version, void (*create)(void *, const void *), void *context)
{
    D3DDEVICEDESC7 modern = {0};
    D3DDEVICEDESC old = {.dwSize = sizeof(old)}, hel = {.dwSize = sizeof(hel)};
    D3DPRIMCAPS line, triangle;
    DWORD operations;
    struct format_list list = {0};
    if (version == 7) {
        IDirect3DDevice7 *d = object;
        OK(IDirect3DDevice7_GetCaps(d, &modern));
        OK(IDirect3DDevice7_EnumTextureFormats(d, format7, &list));
        line = modern.dpcLineCaps; triangle = modern.dpcTriCaps; operations = modern.dwTextureOpCaps;
    } else {
        if (version == 1) {
            OK(IDirect3DDevice_GetCaps((IDirect3DDevice *)object, &old, &hel));
            OK(IDirect3DDevice_EnumTextureFormats((IDirect3DDevice *)object, format1, &list));
        } else if (version == 2) {
            OK(IDirect3DDevice2_GetCaps((IDirect3DDevice2 *)object, &old, &hel));
            OK(IDirect3DDevice2_EnumTextureFormats((IDirect3DDevice2 *)object, format1, &list));
        } else {
            OK(IDirect3DDevice3_GetCaps((IDirect3DDevice3 *)object, &old, &hel));
            OK(IDirect3DDevice3_EnumTextureFormats((IDirect3DDevice3 *)object, format7, &list));
        }
        line = old.dpcLineCaps; triangle = old.dpcTriCaps; operations = old.dwTextureOpCaps;
    }
    assert(list.count && !(line.dwTextureCaps & D3DPTEXTURECAPS_CUBEMAP));
    const DWORD mip = D3DPTFILTERCAPS_MIPNEAREST | D3DPTFILTERCAPS_MIPLINEAR
            | D3DPTFILTERCAPS_LINEARMIPNEAREST | D3DPTFILTERCAPS_LINEARMIPLINEAR
            | D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR;
    assert(!(line.dwTextureFilterCaps & mip) && !(triangle.dwTextureFilterCaps & mip));
    assert(!(operations & (D3DTEXOPCAPS_BUMPENVMAP | D3DTEXOPCAPS_BUMPENVMAPLUMINANCE)));
    for (unsigned i=0; i<list.count; ++i) create(context, &list.formats[i]);
    printf("PASS public D3D%u caps/formats: %u created layouts, no unsupported mip/cube/bump claims\n", version, list.count);
}
static HRESULT CALLBACK depth_format(DDPIXELFORMAT *pf, void *context)
{
    struct format_list *list = context;
    assert((pf->dwFlags & DDPF_ZBUFFER) && list->count < 32);
    list->formats[list->count++] = *pf;
    return DDENUMRET_OK;
}
void provider_depth_contract(void *object, unsigned version, void (*create)(void *, const void *), void *context)
{
    struct format_list list = {0};
    if (version == 7) OK(IDirect3D7_EnumZBufferFormats((IDirect3D7 *)object,&IID_IDirect3DHALDevice,depth_format,&list));
    else OK(IDirect3D3_EnumZBufferFormats((IDirect3D3 *)object,&IID_IDirect3DHALDevice,depth_format,&list));
    assert(list.count);
    for (unsigned i=0;i<list.count;i++) create(context,&list.formats[i]);
    printf("PASS public D3D%u depth formats: %u created and imported layouts\n",version,list.count);
}
