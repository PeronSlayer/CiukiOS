/* fx-d3dsav round 2: Direct3D of a DirectDraw object without a Direct3D HAL.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Lead decision 2 (2026-11-22): when the GL provider refuses WineD3D for a
 * Direct3D process (no nominated Mesa driver for the display: a display
 * without 3D acceleration, QEMU's VGA), Wine's DirectDraw hands the process
 * to this authored DirectDraw (Wine 9 platform patch, dlls/ddraw/main.c
 * ddraw_ciuki_authored) and switches this object on through
 * w32_ddraw_direct3d_no_hal. Windows 98 creates the Direct3D object of every
 * DirectDraw object, also over a display driver without a Direct3D HAL, and
 * only device creation fails, so a Direct3D 3-7 program takes its own
 * fallback path (software renderer, lower detail, or its own message). The
 * object therefore answers QueryInterface for IID_IDirect3D, IID_IDirect3D2,
 * IID_IDirect3D3 and IID_IDirect3D7 (DirectX 7 SDK d3d.h; Wine 9
 * include/d3d.h 32-35), with the vtables of Wine 9 include/d3d.h:
 *
 * - EnumDevices enumerates no device and succeeds: no HAL, and CiukiOS has
 *   no software rasterizer behind DirectDraw (Wine's RGB device also renders
 *   through WineD3D's GL adapter).
 * - FindDevice: DDERR_NOTFOUND (Wine 9 dlls/ddraw/ddraw.c d3d3_FindDevice
 *   answers the HAL GUID so on a NO3D object).
 * - CreateDevice: DDERR_OUTOFMEMORY, the answer of the Windows DirectX
 *   runtime for a HAL device the display cannot create (Wine 9
 *   dlls/ddraw/tests/d3d.c 164-166 accepts E_OUTOFMEMORY from
 *   IDirect3D7_CreateDevice of IID_IDirect3DTnLHalDevice on such systems and
 *   falls back) and of Wine's own NO3D path (dlls/ddraw/device.c
 *   d3d_device_create). CreateVertexBuffer, CreateLight, CreateMaterial and
 *   CreateViewport create nothing either (DDERR_OUTOFMEMORY).
 * - EnumZBufferFormats enumerates no format; EvictManagedTextures succeeds;
 *   IDirect3D::Initialize answers DDERR_ALREADYINITIALIZED (Wine).
 *
 * The interfaces belong to the DirectDraw object (one COM identity and
 * reference count, as Wine's struct ddraw), so QueryInterface back to
 * IDirectDraw* and Release work through the object's common methods.
 * DirectDraw-only processes never switch the object on: their
 * QueryInterface for Direct3D keeps answering E_NOINTERFACE (fx-wormsrun). */
#include "internal.h"

const DDGUID dd_direct3d_iids[4] = {
    {0x3bba0080, 0x2421, 0x11cf, {0xa3, 0x1a, 0x00, 0xaa, 0x00, 0xb9, 0x33, 0x56}},
    {0x6aae1ec1, 0x662a, 0x11d0, {0x88, 0x9d, 0x00, 0xaa, 0x00, 0xbb, 0xb7, 0x6a}},
    {0xbb223240, 0xe72b, 0x11d0, {0xa9, 0xb4, 0x00, 0xaa, 0x00, 0xc0, 0x99, 0x3e}},
    {0xf5049e77, 0x4861, 0x11d2, {0xa4, 0x07, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8}}};
DWORD dd_direct3d_no_hal;
#define D3D_OK ((DDRESULT)0)
#define DDERR_ALREADYINITIALIZED DDERR(5)
#define CLASS_E_NOAGGREGATION ((DDRESULT)0x80040110u)

static void refused_once(void) {
  static DWORD logged;
  if (!__atomic_exchange_n(&logged, 1, __ATOMIC_SEQ_CST))
    w32_diag("load", "ddraw.dll", "direct3d:create-device-no-hal");
}
static DDRESULT API initialize(DD *c, const DDGUID *id) {
  (void)c;
  (void)id;
  return DDERR_ALREADYINITIALIZED;
}
static DDRESULT API enum_devices(DD *c, void *callback, void *context) {
  (void)c;
  (void)context;
  return callback ? D3D_OK : DDERR_INVALIDPARAMS;
}
static DDRESULT API create_object(DD *c, void **out, void *outer) {
  (void)c;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  return outer ? CLASS_E_NOAGGREGATION : DDERR_OUTOFMEMORY;
}
/* D3DFINDDEVICESEARCH and D3DFINDDEVICERESULT (each starts with dwSize). */
static DDRESULT API find_device(DD *c, void *search, void *result) {
  (void)c;
  if (!search || !result)
    return DDERR_INVALIDPARAMS;
  return DDERR_NOTFOUND;
}
static DDRESULT refuse_device(void **out) {
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  refused_once();
  return DDERR_OUTOFMEMORY;
}
static DDRESULT API create_device2(DD *c, const DDGUID *id, DD *surface, void **out) {
  (void)c;
  (void)id;
  (void)surface;
  return refuse_device(out);
}
static DDRESULT API create_device3(DD *c, const DDGUID *id, DD *surface, void **out, void *outer) {
  (void)c;
  (void)id;
  (void)surface;
  return outer ? CLASS_E_NOAGGREGATION : refuse_device(out);
}
static DDRESULT API create_buffer3(DD *c, void *desc, void **out, DWORD flags, void *outer) {
  (void)c;
  (void)flags;
  if (!desc || !out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  return outer ? CLASS_E_NOAGGREGATION : DDERR_OUTOFMEMORY;
}
static DDRESULT API create_buffer7(DD *c, void *desc, void **out, DWORD flags) {
  return create_buffer3(c, desc, out, flags, 0);
}
static DDRESULT API enum_zbuffer(DD *c, const DDGUID *id, void *callback, void *context) {
  (void)c;
  (void)context;
  return id && callback ? D3D_OK : DDERR_INVALIDPARAMS;
}
static DDRESULT API evict(DD *c) {
  (void)c;
  return D3D_OK;
}
#define D3D_COMMON (const void *)dd_query, (const void *)dd_add, (const void *)dd_release
const void *const dd_direct3d_vt[4][12] = {
    {D3D_COMMON, initialize, enum_devices, create_object, create_object, create_object, find_device},
    {D3D_COMMON, enum_devices, create_object, create_object, create_object, find_device, create_device2},
    {D3D_COMMON, enum_devices, create_object, create_object, create_object, find_device, create_device3,
     create_buffer3, enum_zbuffer, evict},
    {D3D_COMMON, enum_devices, create_device2, create_buffer7, enum_zbuffer, evict}};

/* Wine's DirectDraw switches the object on for this process (main.c). */
void API w32_ddraw_direct3d_no_hal(BOOL on) {
  GUARD;
  if (on && !dd_direct3d_no_hal)
    w32_diag("load", "ddraw.dll", "direct3d:no-hal");
  dd_direct3d_no_hal = !!on;
}
