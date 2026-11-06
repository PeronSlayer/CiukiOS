/* Real DirectDraw7 / Direct3D7 HAL texture, Z and presentation gate.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include "present.h"
#ifndef CIUKI_D3D_NATIVE
_Static_assert(sizeof(void *) == 4, "i386 fixture");
_Static_assert(sizeof(DDSURFACEDESC2) == 124, "DirectDraw7 surface ABI");
#endif
_Static_assert(sizeof(D3DVIEWPORT7) == 24, "Direct3D7 viewport ABI");
int _fltused;
#ifndef D3D_TEXTURE_EDGE
#define D3D_TEXTURE_EDGE 2
#endif
#define D3D_FIXTURE_ADDRESS (D3D_TEXTURE_EDGE == 2 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP)
#define D3D_FIXTURE_FILTER (D3D_TEXTURE_EDGE == 2 ? D3DTFN_POINT : D3DTFN_LINEAR)

struct vertex { float x, y, z, rhw; DWORD color; float u, v; };
_Static_assert(sizeof(struct vertex) == 28, "XYZRHW diffuse UV");
static const DWORD colors[] = {0xffff00, 0x00ffff, 0xff00ff, 0xffffff};
static struct vertex quad[] = {
    {-0.5f,-0.5f,0.25f,1,0xffffffff,0,0}, {63.5f,-0.5f,0.25f,1,0xffffffff,1,0},
    {-0.5f,63.5f,0.25f,1,0xffffffff,0,1}, {63.5f,63.5f,0.25f,1,0xffffffff,1,1}};
static void output(const char *s) {
    DWORD n = 0, done; while (s[n]) n++;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &done, NULL);
}
static void hex(DWORD v) {
    char s[9]; s[8] = 0;
    for (unsigned i = 0; i < 8; i++) { s[7-i] = "0123456789abcdef"[v & 15]; v >>= 4; }
    output(s);
}
static int readback(IDirectDrawSurface7 *surface, DWORD *hash) {
    DDSURFACEDESC2 desc = {.dwSize = sizeof(desc)};
    if (FAILED(IDirectDrawSurface7_Lock(surface, NULL, &desc, DDLOCK_WAIT | DDLOCK_READONLY, NULL))) return 0;
    int ok = desc.lpSurface && desc.lPitch >= 256;
    *hash = 2166136261u;
    if (ok) for (unsigned y = 0; y < 64; y++) for (unsigned x = 0; x < 64; x++) {
        DWORD rgb = ((DWORD *)((BYTE *)desc.lpSurface + y * desc.lPitch))[x] & 0xffffff;
        if (rgb != colors[(y >= 32) * 2 + (x >= 32)]) ok = 0;
        for (unsigned k = 0; k < 3; k++) { *hash = (*hash ^ (rgb & 255)) * 16777619u; rgb >>= 8; }
    }
    return SUCCEEDED(IDirectDrawSurface7_Unlock(surface, NULL)) && ok;
}
static DDPIXELFORMAT rgb(void) {
    DDPIXELFORMAT p = {.dwSize = sizeof(p), .dwFlags = DDPF_RGB,
        .dwRGBBitCount = 32, .dwRBitMask = 0xff0000, .dwGBitMask = 0xff00, .dwBBitMask = 255};
    return p;
}
void WINAPI entry(void) {
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IDirect3DDevice7 *device = NULL;
    IDirectDrawSurface7 *target = NULL, *depth = NULL, *texture = NULL, *primary = NULL;
    IDirectDrawClipper *clipper = NULL;
    HWND window = NULL;
    HMODULE dll = NULL;
    DWORD before = 0, after = 0, presented = 0;
    HRESULT hr = E_FAIL;
    int scene = 0, success = 0;
    const char *stage = "window";
    WNDCLASSA wc = {.lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL),
        .lpszClassName = "CiukiD3D7Fixture"};
    if (!RegisterClassA(&wc)) goto done;
    RECT r = {0, 0, 64, 64};
    if (!AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE)) goto done;
    window = CreateWindowA(wc.lpszClassName, "CiukiOS Direct3D 7 fixture", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        0, 0, r.right-r.left, r.bottom-r.top, NULL, NULL, wc.hInstance, NULL);
    if (!window) goto done;
    stage = "load";
    dll = LoadLibraryA("ddraw.dll");
    HRESULT (WINAPI *create)(GUID *, void **, REFIID, IUnknown *) =
        dll ? (void *)GetProcAddress(dll, "DirectDrawCreateEx") : NULL;
    if (!create) goto done;
#define CHECK(x) do { hr = (x); if (FAILED(hr)) goto done; } while (0)
    CHECK(create(NULL, (void **)&dd, &IID_IDirectDraw7, NULL));
    CHECK(IDirectDraw7_SetCooperativeLevel(dd, window, DDSCL_NORMAL));
    CHECK(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d));
    stage = "device";
    DDSURFACEDESC2 desc = {.dwSize = sizeof(desc),
        .dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT,
        .dwWidth = 64, .dwHeight = 64, .ddsCaps = {.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE},
        .ddpfPixelFormat = rgb()};
    CHECK(IDirectDraw7_CreateSurface(dd, &desc, &target, NULL));
    desc.ddsCaps.dwCaps = DDSCAPS_ZBUFFER;
    desc.ddpfPixelFormat = (DDPIXELFORMAT){.dwSize = sizeof(DDPIXELFORMAT),
        .dwFlags = DDPF_ZBUFFER, .dwZBufferBitDepth = 16, .dwZBitMask = 0xffff};
    CHECK(IDirectDraw7_CreateSurface(dd, &desc, &depth, NULL));
    CHECK(IDirectDrawSurface7_AddAttachedSurface(target, depth));
    CHECK(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, target, &device));
    D3DVIEWPORT7 viewport = {0, 0, 64, 64, 0, 1};
    CHECK(IDirect3DDevice7_SetViewport(device, &viewport));
    stage = "texture";
    desc.dwWidth = desc.dwHeight = D3D_TEXTURE_EDGE;
    desc.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
    desc.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
    desc.ddpfPixelFormat = rgb();
    CHECK(IDirectDraw7_CreateSurface(dd, &desc, &texture, NULL));
    DDSURFACEDESC2 lock = {.dwSize = sizeof(lock)};
    CHECK(IDirectDrawSurface7_Lock(texture, NULL, &lock, DDLOCK_WAIT, NULL));
    int valid = lock.lpSurface && lock.lPitch >= D3D_TEXTURE_EDGE * 4;
    if (valid) for (unsigned y = 0; y < D3D_TEXTURE_EDGE; y++) for (unsigned x = 0; x < D3D_TEXTURE_EDGE; x++)
        ((DWORD *)((BYTE *)lock.lpSurface + y * lock.lPitch))[x] = colors[(y >= D3D_TEXTURE_EDGE/2) * 2 + (x >= D3D_TEXTURE_EDGE/2)];
    CHECK(IDirectDrawSurface7_Unlock(texture, NULL));
    if (!valid) goto done;
    CHECK(IDirect3DDevice7_SetTexture(device, 0, texture));
    CHECK(IDirect3DDevice7_SetTextureStageState(device, 0, D3DTSS_COLOROP, D3DTOP_MODULATE));
    CHECK(IDirect3DDevice7_SetTextureStageState(device, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
    CHECK(IDirect3DDevice7_SetTextureStageState(device, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
    CHECK(IDirect3DDevice7_SetTextureStageState(device, 0, D3DTSS_ALPHAOP, D3D_TEXTURE_EDGE == 2 ? D3DTOP_SELECTARG1 : D3DTOP_MODULATE));
    CHECK(IDirect3DDevice7_SetTextureStageState(device, 0, D3DTSS_MINFILTER, D3D_FIXTURE_FILTER));
    CHECK(IDirect3DDevice7_SetTextureStageState(device, 0, D3DTSS_MAGFILTER, D3D_FIXTURE_FILTER));
    CHECK(IDirect3DDevice7_SetTextureStageState(device, 0, D3DTSS_ADDRESSU, D3D_FIXTURE_ADDRESS));
    CHECK(IDirect3DDevice7_SetTextureStageState(device, 0, D3DTSS_ADDRESSV, D3D_FIXTURE_ADDRESS));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_LIGHTING, FALSE));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_ZWRITEENABLE, TRUE));
    CHECK(IDirect3DDevice7_SetRenderState(device, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS));
    stage = "draw";
    CHECK(IDirect3DDevice7_Clear(device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xff000000, 1, 0));
    CHECK(IDirect3DDevice7_BeginScene(device)); scene = 1;
    CHECK(IDirect3DDevice7_DrawPrimitive(device, D3DPT_TRIANGLESTRIP,
        D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1, quad, 4, 0));
    for (unsigned i = 0; i < 4; i++) { quad[i].z = 0.75f; quad[i].color = 0xff000000; }
    static WORD indices[6] = {0, 1, 2, 2, 1, 3};
    CHECK(IDirect3DDevice7_DrawIndexedPrimitive(device, D3DPT_TRIANGLELIST,
        D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1, quad, 4, indices, 6, 0));
    CHECK(IDirect3DDevice7_EndScene(device)); scene = 0;
    stage = "readback";
    if (!readback(target, &before)) goto done;
    stage = "present";
    desc = (DDSURFACEDESC2){.dwSize = sizeof(desc), .dwFlags = DDSD_CAPS,
        .ddsCaps = {.dwCaps = DDSCAPS_PRIMARYSURFACE}};
    CHECK(IDirectDraw7_CreateSurface(dd, &desc, &primary, NULL));
    CHECK(IDirectDraw7_CreateClipper(dd, 0, &clipper, NULL));
    CHECK(IDirectDrawClipper_SetHWnd(clipper, 0, window));
    CHECK(IDirectDrawSurface7_SetClipper(primary, clipper));
    POINT origin = {0, 0}; if (!ClientToScreen(window, &origin)) goto done;
    RECT dst = {origin.x, origin.y, origin.x+64, origin.y+64}, src = {0, 0, 64, 64};
    CHECK(IDirectDrawSurface7_Blt(primary, &dst, target, &src, DDBLT_WAIT, NULL));
    if (!readback(target, &after) || before != after || !presented_window(window, &presented) || before != presented) goto done;
    success = 1;
done:
    if (scene) IDirect3DDevice7_EndScene(device);
    if (primary) IDirectDrawSurface7_Release(primary);
    if (clipper) IDirectDrawClipper_Release(clipper);
    if (device) IDirect3DDevice7_Release(device);
    if (texture) IDirectDrawSurface7_Release(texture);
    if (target) IDirectDrawSurface7_Release(target);
    if (depth) IDirectDrawSurface7_Release(depth);
    if (d3d) IDirect3D7_Release(d3d);
    if (dd && IDirectDraw7_Release(dd) && success) { stage = "factory-teardown"; success = 0; }
    if (dll) FreeLibrary(dll);
    if (window) DestroyWindow(window);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    output(success ? "PASS D3D7 stage=" : "FAIL D3D7 stage="); output(stage);
    output(" hr="); hex(hr); output(" checksum="); hex(before);
    output(" after="); hex(after); output(" presented="); hex(presented); output("\n");
    ExitProcess(success ? 0 : 1);
}
