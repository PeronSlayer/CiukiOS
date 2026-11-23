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
 * QueryInterface for Direct3D keeps answering E_NOINTERFACE (fx-wormsrun).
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

/* ---- fx-wormsdd: the Direct3D hand-over at QueryInterface ----
 *
 * Windows has one ddraw.dll; a program becomes a Direct3D 1-7 client only
 * when it asks a DirectDraw object for IDirect3D, 2, 3 or 7 through
 * QueryInterface (Wine 9 dlls/ddraw/ddraw.c ddraw7_QueryInterface; Wine's
 * tests, which run on Windows, reach Direct3D only that way: tests/ddraw2.c
 * 507, tests/ddraw7.c 542). A program that never asks - Worms Armageddon's
 * DirectX2D.dll, which holds the whole dxguid table but references
 * IID_IDirectDraw2 only - stays on this authored DirectDraw, the path that
 * passed on the trial machine (upd12n). CiukiOS's Direct3D is Wine 9's
 * DirectDraw over WineD3D (the separate module wineddraw.dll, owner
 * 2026-11-05), so the request is where the process moves:
 *
 * 1. Wine's DirectDraw handed the process back here because the GL provider
 *    refused WineD3D (dd_direct3d_no_hal): the Direct3D object without a
 *    HAL above, as before.
 * 2. An explicit ddraw-wined3d entry (SHIMS.INI, AppCompat override) decides
 *    the process's DirectDraw itself: E_NOINTERFACE here, the answer of the
 *    authored DirectDraw before fx-d3dsav (Half-Life's launcher hl.exe; its
 *    engine hw.dll is bound to Wine's DirectDraw by its entry).
 * 3. The object is pristine - no surface, palette or clipper of it is alive,
 *    and no clipper of DirectDrawCreateClipper either (Wine's surfaces accept
 *    only Wine's objects; ddraw.c unsafe_impl_from_*): the object is handed
 *    over. Wine's DirectDrawCreate or DirectDrawCreateEx (as the object was
 *    created) with the same driver argument makes the Wine object; the
 *    authored object gives its display lease back, Wine's object gets the
 *    cooperative level and display mode the program set, and every interface
 *    of the authored object forwards from then on to the same-generation
 *    interface of Wine's object (IDirectDraw, 2, 4, 7: the program keeps its
 *    pointers). The request itself is answered by Wine's QueryInterface.
 *    The process is then a proven Direct3D client: DirectDrawCreate, Ex and
 *    DirectDrawCreateClipper create Wine's objects directly (device.c,
 *    objects.c), so a program that creates its surfaces before asking for
 *    Direct3D on a second object (the DirectX 7 SDK framework after its
 *    device enumeration) gets Wine's surfaces.
 * 4. Otherwise (surfaces or palettes of this object exist; Wine's own test
 *    helper creates a surface and a clipper first, tests/ddraw2.c 495-507)
 *    the existing authored objects cannot move: E_NOINTERFACE, the request
 *    still proves the process (a program retrying with a new DirectDraw
 *    object gets Wine's).
 *
 * When Wine's DirectDraw refuses the GL provider during the hand-over it
 * calls back into this module (dd_direct3d_no_hal set, an authored object
 * returned): that object is released and case 1 answers. Without
 * wineddraw.dll in the image (or when its creation fails) the request is
 * answered E_NOINTERFACE, as before fx-d3dsav. Records (`[win32] load
 * check=<detail> module=ddraw.dll`): direct3d:requested (first request of
 * the process), direct3d:handover-wined3d, direct3d:handover-refused-objects,
 * direct3d:handover-unavailable, direct3d:handover-replay-failed,
 * direct3d:proven-wineddraw (first forwarded creation). */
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
static BOOL explicit_entry(void) {
  const struct ciuki_w32_compat *compat = w32_shim_current();
  return compat && (compat->mask & W32_SHIM_BIT(W32_SH_DDRAW_WINED3D));
}
static void record_once(DWORD *flag, const char *detail) {
  if (!__atomic_exchange_n(flag, 1, __ATOMIC_SEQ_CST))
    w32_diag("load", "ddraw.dll", detail);
}
void *dd_direct3d_forward(const char *name) {
  static DWORD logged;
  if (!__atomic_load_n(&dd_direct3d_proven, __ATOMIC_ACQUIRE) ||
      __atomic_load_n(&dd_direct3d_no_hal, __ATOMIC_ACQUIRE) || explicit_entry())
    return 0;
  void *entry = dd_wine_proc(name);
  if (entry)
    record_once(&logged, "direct3d:proven-wineddraw");
  return entry;
}

/* The forwarding interfaces of a DD_KIND_FORWARD device: each slot calls the
 * same slot of Wine's interface of the same generation, with the authored
 * method's own parameter types (IDirectDraw..IDirectDraw7 of Wine 9
 * include/ddraw.h; the layout of dd_device_vt). */
static void *wine_of(DD *c) {
  struct dd_device *d = c->owner;
  return d->wine[c->generation == 7 ? 3 : c->generation == 4 ? 2 : c->generation == 2 ? 1 : 0];
}
#define WINE_SLOT(w, n) ((*(void *const *const *)(w))[n])
#define FORWARD(name, slot, params, types, args)                               \
  static DDRESULT API name params {                                            \
    void *w = wine_of(c);                                                      \
    return ((DDRESULT(API *) types)WINE_SLOT(w, slot))args;                    \
  }
typedef DDRESULT(API *dd_mode_cb)(DDDESC *, void *);
typedef DDRESULT(API *dd_surface_cb)(DD *, DDDESC *, void *);
FORWARD(f_query, 0, (DD *c, const DDGUID *id, void **out), (void *, const DDGUID *, void **), (w, id, out))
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
/* The program's references count on the authored object, which holds one
 * reference on each of Wine's four interfaces until its last Release. */
static DWORD API f_add(DD *c) {
  GUARD;
  return ++((struct dd_object *)c->owner)->refs;
}
static DWORD API f_release(DD *c) {
  struct dd_device *d = c->owner;
  void *wine[4];
  {
    GUARD;
    DWORD refs = --d->base.refs;
    if (refs)
      return refs;
    dd_unlink(&d->base);
    w32_copy(wine, d->wine, sizeof(wine));
  }
  for (unsigned i = 4; i-- > 0;)
    if (wine[i])
      ((DWORD(API *)(void *))WINE_SLOT(wine[i], 2))(wine[i]);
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

static DDRESULT wine_query(void *wine, const DDGUID *id, void **out) {
  return ((DDRESULT(API *)(void *, const DDGUID *, void **))WINE_SLOT(wine, 0))(wine, id, out);
}
static void wine_release(void *wine) {
  if (wine)
    ((DWORD(API *)(void *))WINE_SLOT(wine, 2))(wine);
}
static BOOL authored_device(void *object) {
  if (!object)
    return 0;
  const void *vt = *(const void *const *)object;
  for (unsigned i = 0; i < 4; i++)
    if (vt == dd_device_vt[i])
      return 1;
  return 0;
}
/* Wine's object for D's creation call, its four interfaces in WINE (one
 * reference each). Runs without the DirectDraw lock. 0, or 1 when Wine's
 * DirectDraw refused the GL provider and handed the call back here. */
static DDRESULT wine_create(DWORD ex, uintptr_t driver, void **wine) {
  void *object = 0;
  DDRESULT r;
  if (ex) {
    DDRESULT(API * create)(const DDGUID *, void **, const DDGUID *, void *) =
        dd_wine_proc("DirectDrawCreateEx");
    r = create ? create((const DDGUID *)driver, &object, &dd_iids[3], 0) : DD_E_NOINTERFACE;
  } else {
    DDRESULT(API * create)(const DDGUID *, DD **, void *) = dd_wine_proc("DirectDrawCreate");
    DD *first = 0;
    r = create ? create((const DDGUID *)driver, &first, 0) : DD_E_NOINTERFACE;
    object = first;
  }
  if (r < 0 || !object)
    return r < 0 ? r : DD_E_NOINTERFACE;
  if (authored_device(object)) {
    /* GL refused: Wine's DirectDraw created this module's own object. */
    dd_release(object);
    return 1;
  }
  for (unsigned i = 0; i < 4 && r >= 0; i++)
    r = wine_query(object, &dd_iids[i], &wine[i]);
  wine_release(object);
  if (r < 0)
    for (unsigned i = 0; i < 4; i++) {
      wine_release(wine[i]);
      wine[i] = 0;
    }
  return r < 0 ? r : 0;
}
static DDRESULT no_hal_answer(struct dd_device *d, unsigned index, void **out) {
  *out = &d->base.interfaces[7 + index];
  d->base.refs++;
  return D3D_OK;
}
DDRESULT dd_direct3d_query(DD *c, unsigned index, const DDGUID *id, void **out) {
  static DWORD requested, refused, unavailable, replay;
  struct dd_device *d = c->owner;
  *out = 0;
  if (dd_direct3d_no_hal)
    return no_hal_answer(d, index, out);
  if (explicit_entry())
    return DD_E_NOINTERFACE;
  record_once(&requested, "direct3d:requested");
  if (d->handover || !dd_device_pristine(d)) {
    __atomic_store_n(&dd_direct3d_proven, 1, __ATOMIC_RELEASE);
    record_once(&refused, "direct3d:handover-refused-objects");
    return DD_E_NOINTERFACE;
  }
  d->handover = 1;
  const DWORD ex = d->created_ex;
  const uintptr_t driver = d->driver;
  void *wine[4] = {0, 0, 0, 0};
  DWORD depth = dd_suspend();
  DDRESULT r = wine_create(ex, driver, wine);
  dd_resume(depth);
  if (r) {
    d->handover = 0;
    if (r == 1 && dd_direct3d_no_hal)
      return no_hal_answer(d, index, out);
    record_once(&unavailable, "direct3d:handover-unavailable");
    return DD_E_NOINTERFACE;
  }
  if (!dd_device_pristine(d)) {
    /* Another thread created an object of D while Wine's was made. */
    d->handover = 0;
    depth = dd_suspend();
    for (unsigned i = 4; i-- > 0;)
      wine_release(wine[i]);
    dd_resume(depth);
    __atomic_store_n(&dd_direct3d_proven, 1, __ATOMIC_RELEASE);
    record_once(&refused, "direct3d:handover-refused-objects");
    return DD_E_NOINTERFACE;
  }
  /* The authored object gives the display back (device.c set_cooperative's
   * DDSCL_NORMAL path) and becomes the forwarder of Wine's object. */
  const uintptr_t hwnd = d->hwnd;
  const DWORD coop = d->coop, mode_set = d->mode_set;
  const struct dd_mode mode = d->mode;
  if ((d->mode_set || (d->coop & DDSCL_EXCLUSIVE)) && dd_backend->release)
    dd_backend->release(d->hwnd);
  dd_lose(d);
  d->mode_set = 0;
  d->coop = 0;
  dd_device_finalized(d);
  struct dd_device **p = &dd_devices;
  while (*p && *p != d)
    p = &(*p)->next;
  if (*p)
    *p = d->next;
  w32_copy(d->wine, wine, sizeof(wine));
  d->base.kind = DD_KIND_FORWARD;
  for (unsigned i = 0; i < 4; i++) {
    d->base.interfaces[i].vt = dd_forward_vt[i];
    d->base.interfaces[i].kind = DD_KIND_FORWARD;
  }
  d->base.refs++; /* this call's own reference while unlocked */
  __atomic_store_n(&dd_direct3d_proven, 1, __ATOMIC_RELEASE);
  w32_diag("load", "ddraw.dll", "direct3d:handover-wined3d");
  depth = dd_suspend();
  DDRESULT replayed = 0;
  if (coop)
    replayed = ((DDRESULT(API *)(void *, uintptr_t, DWORD))WINE_SLOT(wine[3], 20))(wine[3], hwnd, coop);
  if (replayed >= 0 && mode_set)
    replayed = ((DDRESULT(API *)(void *, DWORD, DWORD, DWORD, DWORD, DWORD))WINE_SLOT(wine[3], 21))(
        wine[3], mode.width, mode.height, mode.bpp, 0, 0);
  if (replayed < 0)
    record_once(&replay, "direct3d:handover-replay-failed");
  r = wine_query(wine[c->generation == 7 ? 3 : c->generation == 4 ? 2 : c->generation == 2 ? 1 : 0], id, out);
  dd_resume(depth);
  d->handover = 0;
  d->base.refs--; /* never the last: the caller holds C */
  return r;
}
