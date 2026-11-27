/* fx-d3dsav round 14: WineD3D-internal regressions of the Wine upstream
 * backports (tests/host/win32/d3d9/backport.c runs them). The pinned Wine 9
 * WineD3D object code, called directly. SPDX-License-Identifier: MIT */
#include "wined3d_private.h"
#include <assert.h>
#include <fenv.h>
#include <math.h>
#include <stdio.h>

/* B1, Wine commit eb262acd (Wine-Bug 56969): wined3d_format_get_float_color_key
 * divided 0.5 by the zero mask of a missing component (RGB565's and XRGB's
 * alpha, A8's colour). A program that unmasks the FPU's divide-by-zero
 * exception faulted there; with the fix a missing component's tolerance is
 * infinite, so any value matches, without a division. The colour-key helper
 * runs for the shader blitters and ARB/GLSL colour keying. */
static void color_key_case(enum wined3d_format_id id, DWORD r, DWORD g, DWORD b, DWORD a, DWORD ro, DWORD go,
        DWORD bo, DWORD ao, unsigned int key, const float *low, const float *high)
{
    struct wined3d_format format = {.id = id, .red_size = r, .green_size = g, .blue_size = b, .alpha_size = a,
            .red_offset = ro, .green_offset = go, .blue_offset = bo, .alpha_offset = ao};
    struct wined3d_color_key color_key = {key, key};
    struct wined3d_color colors[2];

    feclearexcept(FE_ALL_EXCEPT);
    assert(feenableexcept(FE_DIVBYZERO | FE_INVALID) != -1);
    wined3d_format_get_float_color_key(&format, &color_key, colors);
    fedisableexcept(FE_DIVBYZERO | FE_INVALID);
    assert(!fetestexcept(FE_DIVBYZERO | FE_INVALID));
    const float got_low[4] = {colors[0].r, colors[0].g, colors[0].b, colors[0].a};
    const float got_high[4] = {colors[1].r, colors[1].g, colors[1].b, colors[1].a};
    for (unsigned int i = 0; i < 4; ++i)
    {
        if (isinf(low[i]))
            assert(isinf(got_low[i]) && got_low[i] < 0 && isinf(got_high[i]) && got_high[i] > 0);
        else
            assert(fabsf(got_low[i] - low[i]) < 1e-6f && fabsf(got_high[i] - high[i]) < 1e-6f);
    }
}

void d3d_backport_color_key(void)
{
    const float inf = INFINITY;
    /* RGB565 red key: red 1 -+ 0.5/31, green 0 -+ 0.5/63, blue 0 -+ 0.5/31, no alpha. */
    color_key_case(WINED3DFMT_B5G6R5_UNORM, 5, 6, 5, 0, 11, 5, 0, 0, 0xf800,
            (const float[]){1.0f - 0.5f / 31, -0.5f / 63, -0.5f / 31, inf},
            (const float[]){1.0f + 0.5f / 31, 0.5f / 63, 0.5f / 31, inf});
    /* XRGB8888 magenta key, no alpha. */
    color_key_case(WINED3DFMT_B8G8R8X8_UNORM, 8, 8, 8, 0, 16, 8, 0, 0, 0x00ff00ff,
            (const float[]){1.0f - 0.5f / 255, -0.5f / 255, 1.0f - 0.5f / 255, inf},
            (const float[]){1.0f + 0.5f / 255, 0.5f / 255, 1.0f + 0.5f / 255, inf});
    /* A8: alpha only. */
    color_key_case(WINED3DFMT_A8_UNORM, 0, 0, 0, 8, 0, 0, 0, 0, 0x80,
            (const float[]){inf, inf, inf, 128.0f / 255 - 0.5f / 255},
            (const float[]){inf, inf, inf, 128.0f / 255 + 0.5f / 255});
    puts("PASS B1 eb262acd: colour keys of formats without a component need no division by zero");
}

/* B7 (Wine commit 4d289c0c): the bytes DirectDraw/D3D8/D3D9 upload into
 * WineD3D's streaming vertex and index buffers (the link wraps the call). */
static unsigned long long streaming_bytes;
HRESULT CDECL __real_wined3d_streaming_buffer_upload(struct wined3d_device *device,
        struct wined3d_streaming_buffer *buffer, const void *data, unsigned int size, unsigned int stride,
        unsigned int *pos);
HRESULT CDECL __wrap_wined3d_streaming_buffer_upload(struct wined3d_device *device,
        struct wined3d_streaming_buffer *buffer, const void *data, unsigned int size, unsigned int stride,
        unsigned int *pos)
{
    streaming_bytes += size;
    return __real_wined3d_streaming_buffer_upload(device, buffer, data, size, stride, pos);
}
unsigned long long d3d_native_streaming_bytes(void)
{
    return streaming_bytes;
}
