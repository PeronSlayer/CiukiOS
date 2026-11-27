/* DirectDraw COM activation. SPDX-License-Identifier: LGPL-2.1-or-later
 * Semantics: Wine 9 dlls/ddraw/main.c and ddraw_classes.idl; see
 * docs/validation/integfix5.md for the Windows registration contract. */
#include "internal.h"

static const DDGUID factory_iid = {1, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const DDGUID classes[] = {
    {0xd7b70ee0, 0x4340, 0x11cf, {0xb0, 0x63, 0, 0x20, 0xaf, 0xc2, 0xcd, 0x35}},
    {0x3c305196, 0x50db, 0x11d3, {0x9c, 0xfe, 0, 0xc0, 0x4f, 0xd9, 0x30, 0xc5}},
    {0x593817a0, 0x7db3, 0x11cf, {0xa2, 0xde, 0, 0xaa, 0, 0xb9, 0x33, 0x56}}};

/* Private IClassFactory ABI: independent of the richer DD interface layout. */
struct factory;
struct factory_vtable {
  DDRESULT(API *query)(void *, const DDGUID *, void **);
  DWORD(API *add)(void *);
  DWORD(API *release)(void *);
  DDRESULT(API *create)(void *, void *, const DDGUID *, void **);
  DDRESULT(API *lock)(void *, BOOL);
};
struct factory {
  const struct factory_vtable *vt;
  DWORD refs, clipper, modern;
};
static DWORD API factory_add(void *iface) {
  struct factory *f = iface;
  GUARD;
  return ++f->refs;
}
static DWORD API factory_release(void *iface) {
  struct factory *f = iface;
  GUARD;
  DWORD refs = --f->refs;
  if (!refs)
    dd_free(f);
  return refs;
}
static DDRESULT API factory_query(void *iface, const DDGUID *iid, void **out) {
  struct factory *f = iface;
  if (!out)
    return (DDRESULT)0x80004003u;
  *out = 0;
  if (!dd_equal(iid, &factory_iid) && !dd_equal(iid, &dd_unknown_iid))
    return (DDRESULT)0x80004002u;
  factory_add(f);
  *out = f;
  return DD_OK;
}
static DDRESULT API factory_create(void *iface, void *outer,
                                    const DDGUID *iid, void **out) {
  struct factory *f = iface;
  if (!out)
    return (DDRESULT)0x80004003u;
  *out = 0;
  if (outer)
    return (DDRESULT)0x80040110u;
  if (!iid)
    return (DDRESULT)0x80004003u;
  if (!f->clipper)
    return dd_com_create(iid, out, f->modern);
  DD *clipper = 0;
  DDRESULT r = DirectDrawCreateClipper(0, &clipper, 0);
  if (r)
    return r;
  /* The exported creator may return Wine's clipper in a proven D3D
   * process. Dispatch through IUnknown, never interpret a foreign owner. */
  r = ((DDRESULT(API *)(DD *, const DDGUID *, void **))clipper->vt[0])(clipper, iid, out);
  ((DWORD(API *)(DD *))clipper->vt[2])(clipper);
  return r;
}
static DDRESULT API factory_lock(void *iface, BOOL lock) {
  struct factory *f = iface;
  (void)f;
  (void)lock;
  return DD_OK; /* The module stays resident, as Wine's ddraw does. */
}
static const struct factory_vtable factory_vt = {
    factory_query, factory_add, factory_release, factory_create, factory_lock};

DDRESULT API DllGetClassObject(const DDGUID *clsid, const DDGUID *iid, void **out) {
  if (!out)
    return (DDRESULT)0x80004003u;
  *out = 0;
  if (!clsid || !iid)
    return (DDRESULT)0x80004003u;
  if (!dd_equal(iid, &factory_iid) && !dd_equal(iid, &dd_unknown_iid))
    return (DDRESULT)0x80004002u;
  unsigned i;
  for (i = 0; i < 3 && !dd_equal(clsid, &classes[i]); i++) {}
  if (i == 3)
    return (DDRESULT)0x80040111u;
  DDRESULT(API *wine)(const DDGUID *, const DDGUID *, void **) =
      dd_direct3d_forward("DllGetClassObject");
  if (wine)
    return wine(clsid, iid, out);
  GUARD;
  struct factory *f = dd_alloc(sizeof(*f));
  if (!f)
    return DDERR_OUTOFMEMORY;
  *f = (struct factory){&factory_vt, 1, i == 2, i == 1};
  *out = f;
  return DD_OK;
}
DDRESULT API DllCanUnloadNow(void) {
  /* Wine 9 uses winecrt0/dll_canunload.c's S_FALSE. Our native pacing
   * thread also retains code pointers until DDrawDllMain tears it down. */
  return 1;
}
