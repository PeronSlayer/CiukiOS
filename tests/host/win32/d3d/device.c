/* Direct3D 8/9 PE rendering gate. Build twice, with -DD3D_VERSION=8/9.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Uses the pinned Wine declarations, not a substitute Direct3D renderer.
 */
#define COBJMACROS
#include <windows.h>
#ifdef CIUKI_D3D_NATIVE
#include <stdio.h>
#include <stdlib.h>
#endif
#include "present.h"
#if D3D_VERSION == 8
#include <d3d8.h>
typedef D3DCAPS8 Caps;
typedef IDirect3D8 Direct3D;
typedef IDirect3DDevice8 Device;
typedef IDirect3DTexture8 Texture;
typedef IDirect3DSurface8 Surface;
#define DX_(name, method) IDirect3D##name##8_##method
#else
#include <d3d9.h>
typedef D3DCAPS9 Caps;
typedef IDirect3D9 Direct3D;
typedef IDirect3DDevice9 Device;
typedef IDirect3DTexture9 Texture;
typedef IDirect3DSurface9 Surface;
#define DX_(name, method) IDirect3D##name##9_##method
#endif
#define DX(name, method) DX_(name, method)
#define CALL(method, ...) DX(Device, method)(device, __VA_ARGS__)

#ifndef CIUKI_D3D_NATIVE
_Static_assert(sizeof(void *) == 4, "fixture must execute as i386 PE");
_Static_assert(sizeof(D3DLOCKED_RECT) == 8, "locked rect ABI");
_Static_assert(sizeof(D3DPRESENT_PARAMETERS) == (D3D_VERSION == 8 ? 52 : 56), "present ABI");
#endif
int _fltused; /* COFF compiler marker; the OS initializes the x87 context. */

#ifndef D3D_TEXTURE_EDGE
#define D3D_TEXTURE_EDGE 2
#endif
#define D3D_FIXTURE_ADDRESS (D3D_TEXTURE_EDGE == 2 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP)
#define D3D_FIXTURE_FILTER (D3D_TEXTURE_EDGE == 2 ? D3DTEXF_POINT : D3DTEXF_LINEAR)

struct vertex {
    float x, y, z, rhw;
    DWORD diffuse;
    float u, v;
};
_Static_assert(sizeof(struct vertex) == 28, "XYZRHW, diffuse, UV");

static const DWORD texels[4] = {0x00ffff00, 0x0000ffff, 0x00ff00ff, 0x00ffffff};
static const struct vertex quad[4] = {
    {-0.5f, -0.5f, 0.25f, 1.0f, 0xffffffff, 0.0f, 0.0f},
    {63.5f, -0.5f, 0.25f, 1.0f, 0xffffffff, 1.0f, 0.0f},
    {-0.5f, 63.5f, 0.25f, 1.0f, 0xffffffff, 0.0f, 1.0f},
    {63.5f, 63.5f, 0.25f, 1.0f, 0xffffffff, 1.0f, 1.0f}
};

static void output(const char *s) {
    DWORD size = 0, written;
    while (s[size]) ++size;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, size, &written, NULL);
}

static void hex(DWORD n) {
    char text[9];
    for (unsigned i = 0; i < 8; ++i) {
        text[7 - i] = "0123456789abcdef"[n & 15];
        n >>= 4;
    }
    text[8] = 0;
    output(text);
}

static DWORD hash_pixel(DWORD hash, DWORD pixel) {
    for (unsigned i = 0; i < 3; ++i) {
        hash = (hash ^ (pixel & 255)) * 16777619u;
        pixel >>= 8;
    }
    return hash;
}

static int readback(Surface *surface, DWORD *hash) {
    D3DLOCKED_RECT lock;
    if (FAILED(DX(Surface, LockRect)(surface, &lock, NULL, D3DLOCK_READONLY)))
        return 0;
    int valid = lock.pBits && lock.Pitch >= 64 * 4;
    *hash = 2166136261u;
    if (valid) {
        for (unsigned y = 0; y < 64; ++y) {
            const DWORD *row = (const DWORD *)((const BYTE *)lock.pBits + y * lock.Pitch);
            for (unsigned x = 0; x < 64; ++x) {
                DWORD pixel = row[x] & 0xffffff;
                if (pixel != texels[(y >= 32) * 2 + (x >= 32)]) {
#ifdef CIUKI_D3D_NATIVE
                    if (valid) fprintf(stderr,"first mismatch x=%u y=%u actual=%08x expected=%08x\n",x,y,pixel,texels[(y >= 32) * 2 + (x >= 32)]);
#endif
                    valid = 0;
                }
                *hash = hash_pixel(*hash, pixel);
            }
        }
    }
    return SUCCEEDED(DX(Surface, UnlockRect)(surface)) && valid;
}

#include "fixed_function.h"

static int uniform_readback(Surface *surface, DWORD expected) {
    D3DLOCKED_RECT lock;
    if (FAILED(DX(Surface, LockRect)(surface, &lock, NULL, D3DLOCK_READONLY))) return 0;
    int valid = lock.pBits && lock.Pitch >= 64 * 4;
    if (valid) for (unsigned y=0;y<64;y++) for (unsigned x=0;x<64;x++)
        if ((((DWORD *)((BYTE *)lock.pBits + y * lock.Pitch))[x] & 0xffffff) != expected) {
#ifdef CIUKI_D3D_NATIVE
            if (valid) fprintf(stderr,"uniform mismatch actual=%08x expected=%08x\n",((DWORD *)((BYTE *)lock.pBits + y * lock.Pitch))[x],expected);
#endif
            valid=0;
        }
    return SUCCEEDED(DX(Surface, UnlockRect)(surface)) && valid;
}

void WINAPI entry(void) {
    Direct3D *d3d = NULL;
    Device *device = NULL;
    Texture *texture = NULL;
    Surface *surface = NULL;
    HMODULE dll = NULL;
    HWND window = NULL;
    DWORD before = 0, after = 0, presented = 0;
    const char *stage = "window";
    HRESULT hr = E_FAIL;
    int scene = 0, success = 0;
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "CiukiD3DFixture";
    if (!RegisterClassA(&wc)) goto done;
    RECT bounds = {0, 0, 64, 64};
    if (!AdjustWindowRect(&bounds, WS_OVERLAPPEDWINDOW, FALSE)) goto done;
    window = CreateWindowA(wc.lpszClassName, "CiukiOS Direct3D fixture",
            WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, bounds.right - bounds.left,
            bounds.bottom - bounds.top, NULL, NULL, wc.hInstance, NULL);
    if (!window) goto done;
    stage = "load";
#if D3D_VERSION == 8
    dll = LoadLibraryA("d3d8.dll");
    Direct3D *(WINAPI *create)(UINT) = dll ? (void *)GetProcAddress(dll, "Direct3DCreate8") : NULL;
#else
    dll = LoadLibraryA("d3d9.dll");
    Direct3D *(WINAPI *create)(UINT) = dll ? (void *)GetProcAddress(dll, "Direct3DCreate9") : NULL;
#endif
    if (!create) goto done;
    stage = "factory";
    if (!(d3d = create(D3D_SDK_VERSION))) goto done;
    stage = "device";
    D3DPRESENT_PARAMETERS pp = {0};
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.hDeviceWindow = window;
    pp.Windowed = TRUE;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D16;
    pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    hr = DX(, CreateDevice)(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
            D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &device);
    if (FAILED(hr) || !device) goto done;

#define CHECK(expr) do { hr = (expr); if (FAILED(hr)) goto done; } while (0)
    stage = "caps";
    Caps caps;
    CHECK(CALL(GetDeviceCaps, &caps));
    if ((caps.VertexShaderVersion & 0xffff) || (caps.PixelShaderVersion & 0xffff) || caps.MaxSimultaneousTextures != 1 ||
        caps.MaxTextureBlendStages != 1 || (caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT)) goto done;
    /* A fixed-function adapter must reject programmable shader creation. */
    /* ps_1_1: mov r0, v0; end (valid bytecode, unsupported shader model). */
    static const DWORD shader_code[] = {0xffff0101, 0x00000001, 0x800f0000, 0x90e40000, 0x0000ffff};
#if D3D_VERSION == 8
    DWORD shader = 0;
#else
    IDirect3DPixelShader9 *shader = NULL;
#endif
    if (SUCCEEDED(CALL(CreatePixelShader, shader_code, &shader))) goto done;
    stage = "fixed-function-review";
#if D3D_VERSION == 8
    CHECK(CALL(GetBackBuffer, 0, D3DBACKBUFFER_TYPE_MONO, &surface));
#else
    CHECK(CALL(GetBackBuffer, 0, 0, D3DBACKBUFFER_TYPE_MONO, &surface));
#endif
#ifdef CIUKI_D3D_NATIVE
    const char *only=getenv("CIUKI_D3D_CHECK");
    if(only) {
        if(!strcmp(only,"geometry")) success=ff_geometry(device,surface);
        else if(!strcmp(only,"alpha")) success=ff_alpha(device,d3d);
        else if(!strcmp(only,"npot")) success=ff_npot(device);
        else if(!strcmp(only,"states")) success=ff_states(device,surface,0);
        else if(!strcmp(only,"texture-stage")) success=ff_states(device,surface,1);
        else if(!strcmp(only,"flat")) success=ff_flat(device,surface);
        else if(!strcmp(only,"fill")) success=ff_fill(device,surface);
#if D3D_VERSION == 9
        else if(!strcmp(only,"bias")) success=ff_bias(device);
#endif
        goto done;
    }
#endif
    if(!ff_alpha(device,d3d) || !ff_npot(device) || !ff_geometry(device,surface) ||
        !ff_rtt(device,surface) || !ff_states(device,surface,0) ||
        !ff_flat(device,surface) || !ff_fill(device,surface)) goto done;
#if D3D_VERSION == 9
    if(!ff_bias(device)) goto done;
#endif
    DX(Surface,Release)(surface); surface=NULL;
    CHECK(CALL(Reset,&pp));
    stage = "texture";
#if D3D_VERSION == 8
    CHECK(CALL(CreateTexture, D3D_TEXTURE_EDGE, D3D_TEXTURE_EDGE, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture));
    CHECK(CALL(GetBackBuffer, 0, D3DBACKBUFFER_TYPE_MONO, &surface));
#else
    CHECK(CALL(CreateTexture, D3D_TEXTURE_EDGE, D3D_TEXTURE_EDGE, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, NULL));
    CHECK(CALL(GetBackBuffer, 0, 0, D3DBACKBUFFER_TYPE_MONO, &surface));
#endif
    D3DLOCKED_RECT lock;
    CHECK(DX(Texture, LockRect)(texture, 0, &lock, NULL, 0));
    if (!lock.pBits || lock.Pitch < D3D_TEXTURE_EDGE * 4) {
        DX(Texture, UnlockRect)(texture, 0);
        goto done;
    }
    for (unsigned y = 0; y < D3D_TEXTURE_EDGE; ++y) {
        DWORD *row = (DWORD *)((BYTE *)lock.pBits + y * lock.Pitch);
        for (unsigned x = 0; x < D3D_TEXTURE_EDGE; ++x) row[x] = texels[(y >= D3D_TEXTURE_EDGE/2) * 2 + (x >= D3D_TEXTURE_EDGE/2)] | 0xff000000;
    }
    CHECK(DX(Texture, UnlockRect)(texture, 0));
    CHECK(CALL(SetTexture, 0, (void *)texture));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_COLOROP, D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_ALPHAOP, D3D_TEXTURE_EDGE == 2 ? D3DTOP_SELECTARG1 : D3DTOP_MODULATE));
    CHECK(CALL(SetTextureStageState, 1, D3DTSS_COLOROP, D3DTOP_DISABLE));
#if D3D_VERSION == 8
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_MINFILTER, D3D_FIXTURE_FILTER));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_MAGFILTER, D3D_FIXTURE_FILTER));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_ADDRESSU, D3D_FIXTURE_ADDRESS));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_ADDRESSV, D3D_FIXTURE_ADDRESS));
    CHECK(CALL(SetVertexShader, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1));
#else
    CHECK(CALL(SetSamplerState, 0, D3DSAMP_MINFILTER, D3D_FIXTURE_FILTER));
    CHECK(CALL(SetSamplerState, 0, D3DSAMP_MAGFILTER, D3D_FIXTURE_FILTER));
    CHECK(CALL(SetSamplerState, 0, D3DSAMP_ADDRESSU, D3D_FIXTURE_ADDRESS));
    CHECK(CALL(SetSamplerState, 0, D3DSAMP_ADDRESSV, D3D_FIXTURE_ADDRESS));
    CHECK(CALL(SetFVF, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1));
#endif
    CHECK(CALL(SetRenderState, D3DRS_CULLMODE, D3DCULL_NONE));
    CHECK(CALL(SetRenderState, D3DRS_LIGHTING, FALSE));
    CHECK(CALL(SetRenderState, D3DRS_ZENABLE, D3DZB_TRUE));
    CHECK(CALL(SetRenderState, D3DRS_ZWRITEENABLE, TRUE));
    CHECK(CALL(SetRenderState, D3DRS_ZFUNC, D3DCMP_LESS));
    stage = "draw";
    CHECK(CALL(Clear, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xff000000, 1.0f, 0));
    CHECK(DX(Device, BeginScene)(device));
    scene = 1;
    CHECK(CALL(DrawPrimitiveUP, D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0])));
    struct vertex far_quad[4];
    for (unsigned i = 0; i < 4; ++i) {
        far_quad[i] = quad[i];
        far_quad[i].z = 0.75f;
        far_quad[i].diffuse = 0xff000000;
    }
    static const WORD indices[6] = {0, 1, 2, 2, 1, 3};
    CHECK(CALL(DrawIndexedPrimitiveUP, D3DPT_TRIANGLELIST, 0, 4, 2, indices,
        D3DFMT_INDEX16, far_quad, sizeof(far_quad[0])));
    CHECK(DX(Device, EndScene)(device));
    scene = 0;
    stage = "readback";
    if (!readback(surface, &before)) goto done;
    stage = "present";
    CHECK(CALL(Present, NULL, NULL, NULL, NULL));
    if (!readback(surface, &after) || before != after) goto done;
    stage = "presented-client";
    if (!presented_window(window, &presented) || before != presented) goto done;
    stage = "texture-arguments";
    CHECK(CALL(SetRenderState, D3DRS_ZENABLE, D3DZB_FALSE));
    CHECK(CALL(SetRenderState, D3DRS_TEXTUREFACTOR, 0x80112233));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_COLORARG1,
        D3DTA_TFACTOR | D3DTA_COMPLEMENT | D3DTA_ALPHAREPLICATE));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1));
    CHECK(CALL(SetTextureStageState, 0, D3DTSS_ALPHAARG1, D3DTA_TFACTOR));
    CHECK(DX(Device, BeginScene)(device)); scene=1;
    CHECK(CALL(DrawPrimitiveUP, D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0])));
    CHECK(DX(Device, EndScene)(device)); scene=0;
    if (!uniform_readback(surface, 0x7f7f7f)) goto done;
    stage = "reset";
    CHECK(CALL(SetTexture, 0, NULL));
    DX(Surface, Release)(surface); surface = NULL;
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    CHECK(CALL(Reset, &pp));
    CHECK(DX(Device, TestCooperativeLevel)(device));
    /* Managed texture contents survive Reset; the implicit back buffer
     * must be acquired again, not reused through an expired reference. */
    D3DLOCKED_RECT retained;
    CHECK(DX(Texture, LockRect)(texture, 0, &retained, NULL, D3DLOCK_READONLY));
    int kept = retained.pBits && retained.Pitch >= D3D_TEXTURE_EDGE * 4;
    if (kept) for (unsigned y = 0; y < D3D_TEXTURE_EDGE; y++) for (unsigned x = 0; x < D3D_TEXTURE_EDGE; x++)
        if ((((DWORD *)((BYTE *)retained.pBits + y * retained.Pitch))[x] & 0xffffff) != texels[(y >= D3D_TEXTURE_EDGE/2) * 2 + (x >= D3D_TEXTURE_EDGE/2)]) kept = 0;
    CHECK(DX(Texture, UnlockRect)(texture, 0));
    if (!kept) goto done;
#if D3D_VERSION == 8
    CHECK(CALL(GetBackBuffer, 0, D3DBACKBUFFER_TYPE_MONO, &surface));
#else
    CHECK(CALL(GetBackBuffer, 0, 0, D3DBACKBUFFER_TYPE_MONO, &surface));
#endif
    CHECK(CALL(Clear, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xff00ff00, 1.0f, 0));
    CHECK(CALL(Present, NULL, NULL, NULL, NULL));
    if (!presented_green(window)) goto done;
    success = 1;
done:
    if (scene) DX(Device, EndScene)(device);
    if (surface) DX(Surface, Release)(surface);
    if (texture) DX(Texture, Release)(texture);
    if (device && DX(Device, Release)(device) && success) { stage = "device-teardown"; success = 0; }
    if (d3d && DX(, Release)(d3d) && success) { stage = "factory-teardown"; success = 0; }
    if (dll) FreeLibrary(dll);
    if (window) DestroyWindow(window);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    output(success ? "PASS D3D" : "FAIL D3D");
    output(D3D_VERSION == 8 ? "8" : "9");
    output(" stage="); output(stage);
    output(" hr="); hex((DWORD)hr);
    output(" checksum="); hex(before);
    output(" after="); hex(after);
    output(" presented="); hex(presented);
    output("\n");
    ExitProcess(success ? 0 : 1);
}
