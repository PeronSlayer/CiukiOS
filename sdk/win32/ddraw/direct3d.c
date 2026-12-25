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
 * object therefore answers QueryInterface within its creation-time family:
 * IID_IDirect3D/2/3 for DirectDrawCreate and CLSID_DirectDraw, IID_IDirect3D7
 * for DirectDrawCreateEx and CLSID_DirectDraw7 (DirectX 7 SDK d3d.h; Wine 9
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
 * Supported public root QI is unconditional. These methods are the operation
 * fallback when the private provider has no HAL or is unavailable.
 *
 * fx-wormsdd (2026-11-23): the Direct3D decision is taken here, at the
 * request, and nowhere else (the loader classifies nothing any more,
 * sdk/win32/ldr/loader.c): see dd_direct3d_query below. */
#include "internal.h"
#include <w32/shims.h>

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

/* Public roots keep authored identities. Lazy operations use d3dbridge.c.
 * The forwarding vtables below remain for the separately selected non-display
 * 3dfx COM adapter; ordinary primary-display QI never installs them. */
#define DD_E_NOINTERFACE ((DDRESULT)0x80004002u)
DWORD dd_direct3d_proven;
extern void *API LoadLibraryA(const char *);
extern void *API GetProcAddress(void *, const char *);
/* wineddraw.dll is loaded once, outside the DirectDraw lock (its DllMain
 * and WineD3D's initialization run inside LoadLibrary). */
static void *wine_proc_default(const char *name) {
  static void *module;
  static DWORD missing;
  void *m = __atomic_load_n(&module, __ATOMIC_ACQUIRE);
  if (!m) {
    if (__atomic_load_n(&missing, __ATOMIC_ACQUIRE))
      return 0;
    m = LoadLibraryA("wineddraw.dll");
    if (!m) {
      __atomic_store_n(&missing, 1, __ATOMIC_RELEASE);
      return 0;
    }
    void *expected = 0;
    if (!__atomic_compare_exchange_n(&module, &expected, m, 0, __ATOMIC_ACQ_REL,
                                     __ATOMIC_ACQUIRE))
      m = expected; /* another thread's load won; ours is one more reference */
  }
  return GetProcAddress(m, name);
}
void *(*dd_wine_proc)(const char *) = wine_proc_default;
#define WINE_SLOT(w, n) ((*(void *const *const *)(w))[n])
static DDRESULT wine_query(void *wine, const DDGUID *id, void **out) {
  return ((DDRESULT(API *)(void *, const DDGUID *, void **))WINE_SLOT(wine, 0))(wine, id, out);
}
static void wine_release(void *wine) {
  if (wine)
    ((DWORD(API *)(void *))WINE_SLOT(wine, 2))(wine);
}

/* The forwarding interfaces of a DD_KIND_FORWARD device: each slot calls the
 * same slot of Wine's interface of the same generation, with the authored
 * method's own parameter types (IDirectDraw..IDirectDraw7 of Wine 9
 * include/ddraw.h; the layout of dd_device_vt). */
static void *wine_of(DD *c) {
  struct dd_device *d = c->owner;
  return d->wine[c->generation == 7 ? 3 : c->generation == 4 ? 2 : c->generation == 2 ? 1 : 0];
}
#define FORWARD(name, slot, params, types, args)                               \
  static DDRESULT API name params {                                            \
    void *w = wine_of(c);                                                      \
    return ((DDRESULT(API *) types)WINE_SLOT(w, slot))args;                    \
  }
typedef DDRESULT(API *dd_mode_cb)(DDDESC *, void *);
typedef DDRESULT(API *dd_surface_cb)(DD *, DDDESC *, void *);
FORWARD(f_compact, 3, (DD *c), (void *), (w))
FORWARD(f_create_clipper, 4, (DD *c, DWORD flags, DD **out, void *outer), (void *, DWORD, DD **, void *),
        (w, flags, out, outer))
FORWARD(f_create_palette, 5, (DD *c, DWORD flags, PALETTEENTRY *entries, DD **out, void *outer),
        (void *, DWORD, PALETTEENTRY *, DD **, void *), (w, flags, entries, out, outer))
FORWARD(f_create_surface, 6, (DD *c, const DDDESC *desc, DD **out, void *outer),
        (void *, const DDDESC *, DD **, void *), (w, desc, out, outer))
FORWARD(f_duplicate, 7, (DD *c, DD *source, DD **out), (void *, DD *, DD **), (w, source, out))
FORWARD(f_enum_modes, 8, (DD *c, DWORD flags, const DDDESC *filter, void *context, dd_mode_cb callback),
        (void *, DWORD, const DDDESC *, void *, dd_mode_cb), (w, flags, filter, context, callback))
FORWARD(f_enum_surfaces, 9, (DD *c, DWORD flags, const DDDESC *filter, void *context, dd_surface_cb callback),
        (void *, DWORD, const DDDESC *, void *, dd_surface_cb), (w, flags, filter, context, callback))
FORWARD(f_flip_gdi, 10, (DD *c), (void *), (w))
FORWARD(f_get_caps, 11, (DD *c, void *hardware, void *software), (void *, void *, void *), (w, hardware, software))
FORWARD(f_get_mode, 12, (DD *c, DDDESC *out), (void *, DDDESC *), (w, out))
FORWARD(f_get_fourcc, 13, (DD *c, DWORD *count, DWORD *codes), (void *, DWORD *, DWORD *), (w, count, codes))
FORWARD(f_get_gdi, 14, (DD *c, DD **out), (void *, DD **), (w, out))
FORWARD(f_get_frequency, 15, (DD *c, DWORD *out), (void *, DWORD *), (w, out))
FORWARD(f_get_scanline, 16, (DD *c, DWORD *out), (void *, DWORD *), (w, out))
FORWARD(f_get_vblank, 17, (DD *c, BOOL *out), (void *, BOOL *), (w, out))
FORWARD(f_initialize, 18, (DD *c, const DDGUID *guid), (void *, const DDGUID *), (w, guid))
FORWARD(f_restore_mode, 19, (DD *c), (void *), (w))
FORWARD(f_set_cooperative, 20, (DD *c, uintptr_t hwnd, DWORD flags), (void *, uintptr_t, DWORD), (w, hwnd, flags))
FORWARD(f_set_mode_old, 21, (DD *c, DWORD width, DWORD height, DWORD bpp), (void *, DWORD, DWORD, DWORD),
        (w, width, height, bpp))
FORWARD(f_set_mode, 21, (DD *c, DWORD width, DWORD height, DWORD bpp, DWORD refresh, DWORD flags),
        (void *, DWORD, DWORD, DWORD, DWORD, DWORD), (w, width, height, bpp, refresh, flags))
FORWARD(f_wait_vblank, 22, (DD *c, DWORD flags, void *event), (void *, DWORD, void *), (w, flags, event))
FORWARD(f_available, 23, (DD *c, const DWORD *caps, DWORD *total, DWORD *free_bytes),
        (void *, const DWORD *, DWORD *, DWORD *), (w, caps, total, free_bytes))
FORWARD(f_from_dc, 24, (DD *c, HDC dc, DD **out), (void *, HDC, DD **), (w, dc, out))
FORWARD(f_restore_all, 25, (DD *c), (void *), (w))
FORWARD(f_test_cooperative, 26, (DD *c), (void *), (w))
FORWARD(f_identifier, 27, (DD *c, void *out, DWORD flags), (void *, void *, DWORD), (w, out, flags))
FORWARD(f_start_mode_test, 28, (DD *c, const SIZE *sizes, DWORD count, DWORD flags),
        (void *, const SIZE *, DWORD, DWORD), (w, sizes, count, flags))
FORWARD(f_evaluate_mode, 29, (DD *c, DWORD flags, DWORD *timeout), (void *, DWORD, DWORD *), (w, flags, timeout))

/* The Direct3D interfaces (entries 7-10) forward to Wine's IDirect3D of the
 * same generation (1, 2, 3, 7; the slots of Wine 9 include/d3d.h and of
 * dd_direct3d_vt above, with the same parameter types). */
static void *wine_d3d_of(DD *c) {
  struct dd_device *d = c->owner;
  return d->wine_d3d[c->generation == 7 ? 3 : c->generation == 3 ? 2 : c->generation == 2 ? 1 : 0];
}
#define FORWARD_D3D(name, slot, params, types, args)                           \
  static DDRESULT API name params {                                            \
    void *w = wine_d3d_of(c);                                                  \
    return ((DDRESULT(API *) types)WINE_SLOT(w, slot))args;                    \
  }
FORWARD_D3D(g1_initialize, 3, (DD *c, const DDGUID *id), (void *, const DDGUID *), (w, id))
FORWARD_D3D(g1_enum_devices, 4, (DD *c, void *callback, void *context), (void *, void *, void *),
            (w, callback, context))
FORWARD_D3D(g1_create_light, 5, (DD *c, void **out, void *outer), (void *, void **, void *), (w, out, outer))
FORWARD_D3D(g1_create_material, 6, (DD *c, void **out, void *outer), (void *, void **, void *), (w, out, outer))
FORWARD_D3D(g1_create_viewport, 7, (DD *c, void **out, void *outer), (void *, void **, void *), (w, out, outer))
FORWARD_D3D(g1_find_device, 8, (DD *c, void *search, void *result), (void *, void *, void *), (w, search, result))
/* IDirect3D2 and IDirect3D3 share slots 3-7 (no Initialize). */
FORWARD_D3D(g2_enum_devices, 3, (DD *c, void *callback, void *context), (void *, void *, void *),
            (w, callback, context))
FORWARD_D3D(g2_create_light, 4, (DD *c, void **out, void *outer), (void *, void **, void *), (w, out, outer))
FORWARD_D3D(g2_create_material, 5, (DD *c, void **out, void *outer), (void *, void **, void *), (w, out, outer))
FORWARD_D3D(g2_create_viewport, 6, (DD *c, void **out, void *outer), (void *, void **, void *), (w, out, outer))
FORWARD_D3D(g2_find_device, 7, (DD *c, void *search, void *result), (void *, void *, void *), (w, search, result))
FORWARD_D3D(g2_create_device, 8, (DD *c, const DDGUID *id, DD *surface, void **out),
            (void *, const DDGUID *, DD *, void **), (w, id, surface, out))
FORWARD_D3D(g3_create_device, 8, (DD *c, const DDGUID *id, DD *surface, void **out, void *outer),
            (void *, const DDGUID *, DD *, void **, void *), (w, id, surface, out, outer))
FORWARD_D3D(g3_create_buffer, 9, (DD *c, void *desc, void **out, DWORD flags, void *outer),
            (void *, void *, void **, DWORD, void *), (w, desc, out, flags, outer))
FORWARD_D3D(g3_enum_zbuffer, 10, (DD *c, const DDGUID *id, void *callback, void *context),
            (void *, const DDGUID *, void *, void *), (w, id, callback, context))
FORWARD_D3D(g3_evict, 11, (DD *c), (void *), (w))
FORWARD_D3D(g7_create_device, 4, (DD *c, const DDGUID *id, DD *surface, void **out),
            (void *, const DDGUID *, DD *, void **), (w, id, surface, out))
FORWARD_D3D(g7_create_buffer, 5, (DD *c, void *desc, void **out, DWORD flags), (void *, void *, void **, DWORD),
            (w, desc, out, flags))
FORWARD_D3D(g7_enum_zbuffer, 6, (DD *c, const DDGUID *id, void *callback, void *context),
            (void *, const DDGUID *, void *, void *), (w, id, callback, context))
FORWARD_D3D(g7_evict, 7, (DD *c), (void *), (w))

/* Round 2 (P2): QueryInterface of a forwarder answers the object's own
 * interfaces, as before the hand-over (dd_query: IUnknown is entry 0), so
 * the object's COM identity never changes. A Direct3D request still runs
 * Wine's QueryInterface each time (it records the program's Direct3D
 * version, Wine 9 ddraw.c 176-198, which EnumDevices (3869) and vertex
 * buffers (vertexbuffer.c 456) read); the first reference of each
 * generation is kept for the object's forwarding interface. Wine's
 * QueryInterface knows no other interface (E_NOINTERFACE, as dd_query). */
static DDRESULT forward_direct3d(struct dd_device *d, unsigned index, void **out) {
  if (!(d->d3d_mask & (1u << index)))
    return DD_E_NOINTERFACE;
  void *w = 0;
  DDRESULT r = wine_query(d->wine[3], &dd_direct3d_iids[index], &w);
  if (r < 0 || !w)
    return r < 0 ? r : DD_E_NOINTERFACE;
  void *extra = w;
  {
    GUARD;
    if (!d->wine_d3d[index]) {
      d->wine_d3d[index] = w;
      extra = 0;
    }
    d->base.refs++;
    *out = &d->base.interfaces[7 + index];
  }
  wine_release(extra);
  return DD_OK;
}
static DDRESULT API f_query(DD *c, const DDGUID *id, void **out) {
  struct dd_device *d = c->owner;
  if (!out || !id)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  for (unsigned i = 0; i < 4; i++)
    if (dd_equal(id, &dd_direct3d_iids[i]))
      return forward_direct3d(d, i, out);
  GUARD;
  if (dd_equal(id, &dd_unknown_iid))
    *out = &d->base.interfaces[0];
  for (unsigned i = 0; i < 4; i++)
    if (dd_equal(id, &dd_iids[i]))
      *out = &d->base.interfaces[i];
  if (!*out)
    return DD_E_NOINTERFACE;
  d->base.refs++;
  return DD_OK;
}
/* The program's references count on the authored object, which holds one
 * reference on each of Wine's interfaces until its last Release. */
static DWORD API f_add(DD *c) {
  GUARD;
  return ++((struct dd_object *)c->owner)->refs;
}
static DWORD API f_release(DD *c) {
  struct dd_device *d = c->owner;
  void *wine[8];
  {
    GUARD;
    DWORD refs = --d->base.refs;
    if (refs)
      return refs;
    dd_unlink(&d->base);
    w32_copy(wine, d->wine_d3d, sizeof(d->wine_d3d));
    w32_copy(wine + 4, d->wine, sizeof(d->wine));
  }
  for (unsigned i = 0; i < 8; i++)
    wine_release(wine[i]);
  dd_free(d);
  return 0;
}
#define FORWARD_COMMON                                                         \
  (const void *)f_query, (const void *)f_add, (const void *)f_release,          \
      (const void *)f_compact, (const void *)f_create_clipper,                 \
      (const void *)f_create_palette, (const void *)f_create_surface,          \
      (const void *)f_duplicate, (const void *)f_enum_modes,                   \
      (const void *)f_enum_surfaces, (const void *)f_flip_gdi,                 \
      (const void *)f_get_caps, (const void *)f_get_mode,                      \
      (const void *)f_get_fourcc, (const void *)f_get_gdi,                     \
      (const void *)f_get_frequency, (const void *)f_get_scanline,             \
      (const void *)f_get_vblank, (const void *)f_initialize,                  \
      (const void *)f_restore_mode, (const void *)f_set_cooperative
const void *const dd_forward_vt[4][30] = {
    {FORWARD_COMMON, (const void *)f_set_mode_old, (const void *)f_wait_vblank},
    {FORWARD_COMMON, (const void *)f_set_mode, (const void *)f_wait_vblank, (const void *)f_available},
    {FORWARD_COMMON, (const void *)f_set_mode, (const void *)f_wait_vblank, (const void *)f_available,
     (const void *)f_from_dc, (const void *)f_restore_all, (const void *)f_test_cooperative,
     (const void *)f_identifier},
    {FORWARD_COMMON, (const void *)f_set_mode, (const void *)f_wait_vblank, (const void *)f_available,
     (const void *)f_from_dc, (const void *)f_restore_all, (const void *)f_test_cooperative,
     (const void *)f_identifier, (const void *)f_start_mode_test, (const void *)f_evaluate_mode}};
#define FORWARD_D3D_COMMON (const void *)f_query, (const void *)f_add, (const void *)f_release
#define FORWARD_D3D_2(create) \
  (const void *)g2_enum_devices, (const void *)g2_create_light, (const void *)g2_create_material, \
      (const void *)g2_create_viewport, (const void *)g2_find_device, (const void *)(create)
const void *const dd_forward_d3d_vt[4][12] = {
    {FORWARD_D3D_COMMON, (const void *)g1_initialize, (const void *)g1_enum_devices,
     (const void *)g1_create_light, (const void *)g1_create_material, (const void *)g1_create_viewport,
     (const void *)g1_find_device},
    {FORWARD_D3D_COMMON, FORWARD_D3D_2(g2_create_device)},
    {FORWARD_D3D_COMMON, FORWARD_D3D_2(g3_create_device), (const void *)g3_create_buffer,
     (const void *)g3_enum_zbuffer, (const void *)g3_evict},
    {FORWARD_D3D_COMMON, (const void *)g2_enum_devices, (const void *)g7_create_device,
     (const void *)g7_create_buffer, (const void *)g7_enum_zbuffer, (const void *)g7_evict}};

/* fx-d3dctx: the process-use diagnostic of design record section 19.2 ("A
 * process-use diagnostic may remain; it must not decide object layout"):
 * the first QueryInterface(IID_IDirect3D*) the process's authored
 * DirectDraw answers is recorded once, as fx-wormsdd recorded it before
 * fx-d3dquery round 2 (9fefc6aa5) removed the handover and the record with
 * it. The request still decides nothing: the provider is opened, and its
 * choice recorded (provider.c), at the first Direct3D operation. Called
 * with the DD lock held; no allocation (QI stays allocation-free). */
DWORD dd_direct3d_requested;
DDRESULT dd_direct3d_query(DD *c, unsigned index, const DDGUID *id, void **out) {
  struct dd_device *d = c->owner;
  (void)id;
  *out = 0;
  if (!(d->d3d_mask & (1u << index))) return DD_E_NOINTERFACE;
  *out = &d->base.interfaces[7 + index];
  dd_add(*out);
  if (!__atomic_exchange_n(&dd_direct3d_requested, 1, __ATOMIC_SEQ_CST))
    w32_diag("load", "ddraw.dll", "direct3d:requested");
  return 0;
}
