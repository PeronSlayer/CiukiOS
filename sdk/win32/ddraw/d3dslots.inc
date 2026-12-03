/* Typed slots derived from pinned Wine 9 include/d3d.h. LGPL-2.1-or-later. */
/* IDirect3D: typed SDK slots. */
static DDRESULT API b0_Initialize(DD *c, const DDGUID * riid) {
  GUARD;
  (void)c; (void)riid; return DDERR(5);
}
static DDRESULT API b0_EnumDevices(DD *c, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,0,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void *))dd_direct3d_vt[0][4])(c, cb, ctx);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,4))(call.private, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b0_CreateLight(DD *c, void ** light, void * outer) {
  GUARD;
  if (!light) return DDERR_INVALIDPARAMS;
  *light = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,0,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[0][5])(c, light, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,5))(call.private, &p_light, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_light,4,light);
  else bridge_private_release(call.root,p_light);
  return bridge_finish(&call,r);
}
static DDRESULT API b0_CreateMaterial(DD *c, void ** material, void * outer) {
  GUARD;
  if (!material) return DDERR_INVALIDPARAMS;
  *material = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,0,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[0][6])(c, material, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_material = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,6))(call.private, &p_material, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_material,5,material);
  else bridge_private_release(call.root,p_material);
  return bridge_finish(&call,r);
}
static DDRESULT API b0_CreateViewport(DD *c, void ** viewport, void * outer) {
  GUARD;
  if (!viewport) return DDERR_INVALIDPARAMS;
  *viewport = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,0,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[0][7])(c, viewport, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,7))(call.private, &p_viewport, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_viewport,10,viewport);
  else bridge_private_release(call.root,p_viewport);
  return bridge_finish(&call,r);
}
static DDRESULT API b0_FindDevice(DD *c, void * search, void * result) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,0,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void *))dd_direct3d_vt[0][8])(c, search, result);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,8))(call.private, search, result);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3D2: typed SDK slots. */
static DDRESULT API b1_EnumDevices(DD *c, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,1,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void *))dd_direct3d_vt[1][3])(c, cb, ctx);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,3))(call.private, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b1_CreateLight(DD *c, void ** light, void * outer) {
  GUARD;
  if (!light) return DDERR_INVALIDPARAMS;
  *light = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,1,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[1][4])(c, light, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,4))(call.private, &p_light, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_light,4,light);
  else bridge_private_release(call.root,p_light);
  return bridge_finish(&call,r);
}
static DDRESULT API b1_CreateMaterial(DD *c, void ** material, void * outer) {
  GUARD;
  if (!material) return DDERR_INVALIDPARAMS;
  *material = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,1,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[1][5])(c, material, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_material = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,5))(call.private, &p_material, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_material,6,material);
  else bridge_private_release(call.root,p_material);
  return bridge_finish(&call,r);
}
static DDRESULT API b1_CreateViewport(DD *c, void ** viewport, void * outer) {
  GUARD;
  if (!viewport) return DDERR_INVALIDPARAMS;
  *viewport = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,1,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[1][6])(c, viewport, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,6))(call.private, &p_viewport, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_viewport,11,viewport);
  else bridge_private_release(call.root,p_viewport);
  return bridge_finish(&call,r);
}
static DDRESULT API b1_FindDevice(DD *c, void * search, void * result) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,1,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void *))dd_direct3d_vt[1][7])(c, search, result);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,7))(call.private, search, result);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b1_CreateDevice(DD *c, const DDGUID * rclsid, DD * surface, void ** device) {
  GUARD;
  if (!device) return DDERR_INVALIDPARAMS;
  *device = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,1,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, const DDGUID *, DD *, void **))dd_direct3d_vt[1][8])(c, rclsid, surface, device);
  }
  if (r < 0) return bridge_finish(&call,r);
  if ((r = bridge_activate(&call)) < 0) return bridge_finish(&call,r == DDERR_SURFACELOST ? DDERR_OUTOFMEMORY : r);
  if (!surface || !rclsid) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,20,&p_surface)) < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, const DDGUID *, void *, void **))SLOT(call.private,8))(call.private, rclsid, p_surface, &p_device);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_device,15,device);
  else bridge_private_release(call.root,p_device);
  if (r >= 0 && *device) bridge_replace(&((struct dd_d3d_child *)((DD *)*device)->owner)->target,surface);
  return bridge_finish(&call,r);
}
/* IDirect3D3: typed SDK slots. */
static DDRESULT API b2_EnumDevices(DD *c, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void *))dd_direct3d_vt[2][3])(c, cb, ctx);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,3))(call.private, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b2_CreateLight(DD *c, void ** light, void * outer) {
  GUARD;
  if (!light) return DDERR_INVALIDPARAMS;
  *light = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[2][4])(c, light, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,4))(call.private, &p_light, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_light,4,light);
  else bridge_private_release(call.root,p_light);
  return bridge_finish(&call,r);
}
static DDRESULT API b2_CreateMaterial(DD *c, void ** material, void * outer) {
  GUARD;
  if (!material) return DDERR_INVALIDPARAMS;
  *material = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[2][5])(c, material, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_material = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,5))(call.private, &p_material, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_material,7,material);
  else bridge_private_release(call.root,p_material);
  return bridge_finish(&call,r);
}
static DDRESULT API b2_CreateViewport(DD *c, void ** viewport, void * outer) {
  GUARD;
  if (!viewport) return DDERR_INVALIDPARAMS;
  *viewport = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void **, void *))dd_direct3d_vt[2][6])(c, viewport, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **, void *))SLOT(call.private,6))(call.private, &p_viewport, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_viewport,12,viewport);
  else bridge_private_release(call.root,p_viewport);
  return bridge_finish(&call,r);
}
static DDRESULT API b2_FindDevice(DD *c, void * search, void * result) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void *))dd_direct3d_vt[2][7])(c, search, result);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,7))(call.private, search, result);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b2_CreateDevice(DD *c, const DDGUID * rclsid, DD * surface, void ** device, void * outer) {
  GUARD;
  if (!device) return DDERR_INVALIDPARAMS;
  *device = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, const DDGUID *, DD *, void **, void *))dd_direct3d_vt[2][8])(c, rclsid, surface, device, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  if ((r = bridge_activate(&call)) < 0) return bridge_finish(&call,r == DDERR_SURFACELOST ? DDERR_OUTOFMEMORY : r);
  if (!surface || !rclsid) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,23,&p_surface)) < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, const DDGUID *, void *, void **, void *))SLOT(call.private,8))(call.private, rclsid, p_surface, &p_device, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_device,16,device);
  else bridge_private_release(call.root,p_device);
  if (r >= 0 && *device) bridge_replace(&((struct dd_d3d_child *)((DD *)*device)->owner)->target,surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b2_CreateVertexBuffer(DD *c, void * desc, void ** buffer, DWORD flags, void * outer) {
  GUARD;
  if (!buffer) return DDERR_INVALIDPARAMS;
  *buffer = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void **, DWORD, void *))dd_direct3d_vt[2][9])(c, desc, buffer, flags, outer);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_buffer = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, DWORD, void *))SLOT(call.private,9))(call.private, desc, &p_buffer, flags, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_buffer,18,buffer);
  else bridge_private_release(call.root,p_buffer);
  return bridge_finish(&call,r);
}
static DDRESULT API b2_EnumZBufferFormats(DD *c, const DDGUID * device_iid, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, const DDGUID *, void *, void *))dd_direct3d_vt[2][10])(c, device_iid, cb, ctx);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, const DDGUID *, void *, void *))SLOT(call.private,10))(call.private, device_iid, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b2_EvictManagedTextures(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,2,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *))dd_direct3d_vt[2][11])(c);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,11))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3D7: typed SDK slots. */
static DDRESULT API b3_EnumDevices(DD *c, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,3,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void *))dd_direct3d_vt[3][3])(c, cb, ctx);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,3))(call.private, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b3_CreateDevice(DD *c, const DDGUID * rclsid, DD * surface, void ** device) {
  GUARD;
  if (!device) return DDERR_INVALIDPARAMS;
  *device = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,3,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, const DDGUID *, DD *, void **))dd_direct3d_vt[3][4])(c, rclsid, surface, device);
  }
  if (r < 0) return bridge_finish(&call,r);
  if ((r = bridge_activate(&call)) < 0) return bridge_finish(&call,r == DDERR_SURFACELOST ? DDERR_OUTOFMEMORY : r);
  if (!surface || !rclsid) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,24,&p_surface)) < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, const DDGUID *, void *, void **))SLOT(call.private,4))(call.private, rclsid, p_surface, &p_device);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_device,17,device);
  else bridge_private_release(call.root,p_device);
  if (r >= 0 && *device) bridge_replace(&((struct dd_d3d_child *)((DD *)*device)->owner)->target,surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b3_CreateVertexBuffer(DD *c, void * desc, void ** buffer, DWORD flags) {
  GUARD;
  if (!buffer) return DDERR_INVALIDPARAMS;
  *buffer = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,3,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, void *, void **, DWORD))dd_direct3d_vt[3][5])(c, desc, buffer, flags);
  }
  if (r < 0) return bridge_finish(&call,r);
  void *p_buffer = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, DWORD))SLOT(call.private,5))(call.private, desc, &p_buffer, flags);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_buffer,19,buffer);
  else bridge_private_release(call.root,p_buffer);
  return bridge_finish(&call,r);
}
static DDRESULT API b3_EnumZBufferFormats(DD *c, const DDGUID * device_iid, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,3,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *, const DDGUID *, void *, void *))dd_direct3d_vt[3][6])(c, device_iid, cb, ctx);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, const DDGUID *, void *, void *))SLOT(call.private,6))(call.private, device_iid, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b3_EvictManagedTextures(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,3,0);
  if (r < 0 && !call.root->com_pending && (r == DDERR_UNSUPPORTED || dd_direct3d_no_hal)) {
    bridge_finish(&call,r);
    return ((DDRESULT(API *)(DD *))dd_direct3d_vt[3][7])(c);
  }
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,7))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DLight: typed SDK slots. */
static DDRESULT API b4_Initialize(DD *c, DD * d3d) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,4,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  if ((r = bridge_import(&call,d3d,0,&p_d3d)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,3))(call.private, p_d3d);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b4_SetLight(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,4,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b4_GetLight(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,4,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,5))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DMaterial: typed SDK slots. */
static DDRESULT API b5_Initialize(DD *c, DD * d3d) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,5,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  if ((r = bridge_import(&call,d3d,0,&p_d3d)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,3))(call.private, p_d3d);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b5_SetMaterial(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,5,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b5_GetMaterial(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,5,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,5))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b5_GetHandle(DD *c, DD * device, DWORD * handle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,5,0);
  if (r < 0) return bridge_finish(&call,r);
  if (!device || !handle) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,14,&p_device)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_handle *handle_view = dd_alloc(sizeof(*handle_view));
  if (!handle_view) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD *))SLOT(call.private,6))(call.private, p_device, handle);
  bridge_resume(&call);
  if (r >= 0) {
    struct dd_d3d_child *device_view = device->owner;
    handle_view->handle = *handle; handle_view->object = c;
    struct dd_bridge_handle **p = &device_view->handles;
    while (*p && (*p)->handle != *handle) p = &(*p)->next;
    struct dd_bridge_handle *old = *p; handle_view->next = old ? old->next : 0; *p = handle_view; dd_free(old);
  } else dd_free(handle_view);
  return bridge_finish(&call,r);
}
static DDRESULT API b5_Reserve(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,5,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,7))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b5_Unreserve(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,5,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,8))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DMaterial2: typed SDK slots. */
static DDRESULT API b6_SetMaterial(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,6,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,3))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b6_GetMaterial(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,6,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b6_GetHandle(DD *c, DD * device, DWORD * handle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,6,0);
  if (r < 0) return bridge_finish(&call,r);
  if (!device || !handle) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,15,&p_device)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_handle *handle_view = dd_alloc(sizeof(*handle_view));
  if (!handle_view) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD *))SLOT(call.private,5))(call.private, p_device, handle);
  bridge_resume(&call);
  if (r >= 0) {
    struct dd_d3d_child *device_view = device->owner;
    handle_view->handle = *handle; handle_view->object = c;
    struct dd_bridge_handle **p = &device_view->handles;
    while (*p && (*p)->handle != *handle) p = &(*p)->next;
    struct dd_bridge_handle *old = *p; handle_view->next = old ? old->next : 0; *p = handle_view; dd_free(old);
  } else dd_free(handle_view);
  return bridge_finish(&call,r);
}
/* IDirect3DMaterial3: typed SDK slots. */
static DDRESULT API b7_SetMaterial(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,7,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,3))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b7_GetMaterial(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,7,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b7_GetHandle(DD *c, DD * device, DWORD * handle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,7,0);
  if (r < 0) return bridge_finish(&call,r);
  if (!device || !handle) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,16,&p_device)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_handle *handle_view = dd_alloc(sizeof(*handle_view));
  if (!handle_view) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD *))SLOT(call.private,5))(call.private, p_device, handle);
  bridge_resume(&call);
  if (r >= 0) {
    struct dd_d3d_child *device_view = device->owner;
    handle_view->handle = *handle; handle_view->object = c;
    struct dd_bridge_handle **p = &device_view->handles;
    while (*p && (*p)->handle != *handle) p = &(*p)->next;
    struct dd_bridge_handle *old = *p; handle_view->next = old ? old->next : 0; *p = handle_view; dd_free(old);
  } else dd_free(handle_view);
  return bridge_finish(&call,r);
}
/* IDirect3DTexture: typed SDK slots. */
static DDRESULT API b8_Initialize(DD *c, DD * device, DD * surface) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,8,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,14,&p_device)) < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,20,&p_surface)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,3))(call.private, p_device, p_surface);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b8_GetHandle(DD *c, DD * device, DWORD * handle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,8,0);
  if (r < 0) return bridge_finish(&call,r);
  if (!device || !handle) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,14,&p_device)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_handle *handle_view = dd_alloc(sizeof(*handle_view));
  if (!handle_view) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD *))SLOT(call.private,4))(call.private, p_device, handle);
  bridge_resume(&call);
  if (r >= 0) {
    struct dd_d3d_child *device_view = device->owner;
    handle_view->handle = *handle; handle_view->object = c;
    struct dd_bridge_handle **p = &device_view->handles;
    while (*p && (*p)->handle != *handle) p = &(*p)->next;
    struct dd_bridge_handle *old = *p; handle_view->next = old ? old->next : 0; *p = handle_view; dd_free(old);
  } else dd_free(handle_view);
  return bridge_finish(&call,r);
}
static DDRESULT API b8_PaletteChanged(DD *c, DWORD dwStart, DWORD dwCount) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,8,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD))SLOT(call.private,5))(call.private, dwStart, dwCount);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b8_Load(DD *c, DD * texture) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,8,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_texture = 0;
  if ((r = bridge_import(&call,texture,8,&p_texture)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,6))(call.private, p_texture);
  bridge_resume(&call);
  if (r >= 0) { dd_provider_written(c->owner); bridge_load_metadata(c->owner,texture ? texture->owner : 0,0); }
  return bridge_finish(&call,r);
}
static DDRESULT API b8_Unload(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,8,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,7))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DTexture2: typed SDK slots. */
static DDRESULT API b9_GetHandle(DD *c, DD * device, DWORD * handle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,9,0);
  if (r < 0) return bridge_finish(&call,r);
  if (!device || !handle) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,15,&p_device)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_handle *handle_view = dd_alloc(sizeof(*handle_view));
  if (!handle_view) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD *))SLOT(call.private,3))(call.private, p_device, handle);
  bridge_resume(&call);
  if (r >= 0) {
    struct dd_d3d_child *device_view = device->owner;
    handle_view->handle = *handle; handle_view->object = c;
    struct dd_bridge_handle **p = &device_view->handles;
    while (*p && (*p)->handle != *handle) p = &(*p)->next;
    struct dd_bridge_handle *old = *p; handle_view->next = old ? old->next : 0; *p = handle_view; dd_free(old);
  } else dd_free(handle_view);
  return bridge_finish(&call,r);
}
static DDRESULT API b9_PaletteChanged(DD *c, DWORD dwStart, DWORD dwCount) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,9,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD))SLOT(call.private,4))(call.private, dwStart, dwCount);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b9_Load(DD *c, DD * texture) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,9,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_texture = 0;
  if ((r = bridge_import(&call,texture,9,&p_texture)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,5))(call.private, p_texture);
  bridge_resume(&call);
  if (r >= 0) { dd_provider_written(c->owner); bridge_load_metadata(c->owner,texture ? texture->owner : 0,0); }
  return bridge_finish(&call,r);
}
/* IDirect3DViewport: typed SDK slots. */
static DDRESULT API b10_Initialize(DD *c, DD * d3d) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  if ((r = bridge_import(&call,d3d,0,&p_d3d)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,3))(call.private, p_d3d);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_GetViewport(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_SetViewport(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,5))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_TransformVertices(DD *c, DWORD vertex_count, void * data, DWORD flags, DWORD * offscreen) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD, DWORD *))SLOT(call.private,6))(call.private, vertex_count, data, flags, offscreen);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_LightElements(DD *c, DWORD element_count, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,7))(call.private, element_count, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_SetBackground(DD *c, DWORD hMat) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,8))(call.private, hMat);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_GetBackground(DD *c, DWORD * material, BOOL * valid) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *, BOOL *))SLOT(call.private,9))(call.private, material, valid);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_SetBackgroundDepth(DD *c, DD * surface) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,20,&p_surface)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_edge *edge = bridge_edge_new(1,0,surface);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,10))(call.private, p_surface);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_GetBackgroundDepth(DD *c, void ** surface, BOOL * valid) {
  GUARD;
  if (!surface) return DDERR_INVALIDPARAMS;
  *surface = 0;
  return bridge_background(c->owner,20,surface,valid);
}
static DDRESULT API b10_Clear(DD *c, DWORD count, void * rects, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD))SLOT(call.private,12))(call.private, count, rects, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_AddLight(DD *c, DD * light) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  if ((r = bridge_import(&call,light,4,&p_light)) < 0) return bridge_finish(&call,r);
  if (!light) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  struct dd_bridge_edge *edge = bridge_edge_new(2,(uintptr_t)light->owner,light);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,13))(call.private, p_light);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_DeleteLight(DD *c, DD * light) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  if ((r = bridge_import(&call,light,4,&p_light)) < 0) return bridge_finish(&call,r);
  if (!light) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,14))(call.private, p_light);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_delete(call.child,2,(uintptr_t)light->owner);
  return bridge_finish(&call,r);
}
static DDRESULT API b10_NextLight(DD *c, DD * ref, void ** light, DWORD flags) {
  GUARD;
  if (!light) return DDERR_INVALIDPARAMS;
  *light = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,10,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_ref = 0;
  if ((r = bridge_import(&call,ref,4,&p_ref)) < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, DWORD))SLOT(call.private,15))(call.private, p_ref, &p_light, flags);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_light,4,light);
  else bridge_private_release(call.root,p_light);
  return bridge_finish(&call,r);
}
/* IDirect3DViewport2: typed SDK slots. */
static DDRESULT API b11_Initialize(DD *c, DD * d3d) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  if ((r = bridge_import(&call,d3d,0,&p_d3d)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,3))(call.private, p_d3d);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_GetViewport(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_SetViewport(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,5))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_TransformVertices(DD *c, DWORD vertex_count, void * data, DWORD flags, DWORD * offscreen) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD, DWORD *))SLOT(call.private,6))(call.private, vertex_count, data, flags, offscreen);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_LightElements(DD *c, DWORD element_count, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,7))(call.private, element_count, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_SetBackground(DD *c, DWORD hMat) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,8))(call.private, hMat);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_GetBackground(DD *c, DWORD * material, BOOL * valid) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *, BOOL *))SLOT(call.private,9))(call.private, material, valid);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_SetBackgroundDepth(DD *c, DD * surface) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,20,&p_surface)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_edge *edge = bridge_edge_new(1,0,surface);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,10))(call.private, p_surface);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_GetBackgroundDepth(DD *c, void ** surface, BOOL * valid) {
  GUARD;
  if (!surface) return DDERR_INVALIDPARAMS;
  *surface = 0;
  return bridge_background(c->owner,20,surface,valid);
}
static DDRESULT API b11_Clear(DD *c, DWORD count, void * rects, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD))SLOT(call.private,12))(call.private, count, rects, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_AddLight(DD *c, DD * light) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  if ((r = bridge_import(&call,light,4,&p_light)) < 0) return bridge_finish(&call,r);
  if (!light) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  struct dd_bridge_edge *edge = bridge_edge_new(2,(uintptr_t)light->owner,light);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,13))(call.private, p_light);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_DeleteLight(DD *c, DD * light) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  if ((r = bridge_import(&call,light,4,&p_light)) < 0) return bridge_finish(&call,r);
  if (!light) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,14))(call.private, p_light);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_delete(call.child,2,(uintptr_t)light->owner);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_NextLight(DD *c, DD * ref, void ** light, DWORD flags) {
  GUARD;
  if (!light) return DDERR_INVALIDPARAMS;
  *light = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_ref = 0;
  if ((r = bridge_import(&call,ref,4,&p_ref)) < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, DWORD))SLOT(call.private,15))(call.private, p_ref, &p_light, flags);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_light,4,light);
  else bridge_private_release(call.root,p_light);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_GetViewport2(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,16))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b11_SetViewport2(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,11,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,17))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DViewport3: typed SDK slots. */
static DDRESULT API b12_Initialize(DD *c, DD * d3d) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  if ((r = bridge_import(&call,d3d,0,&p_d3d)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,3))(call.private, p_d3d);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_GetViewport(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_SetViewport(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,5))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_TransformVertices(DD *c, DWORD vertex_count, void * data, DWORD flags, DWORD * offscreen) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD, DWORD *))SLOT(call.private,6))(call.private, vertex_count, data, flags, offscreen);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_LightElements(DD *c, DWORD element_count, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,7))(call.private, element_count, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_SetBackground(DD *c, DWORD hMat) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,8))(call.private, hMat);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_GetBackground(DD *c, DWORD * material, BOOL * valid) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *, BOOL *))SLOT(call.private,9))(call.private, material, valid);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_SetBackgroundDepth(DD *c, DD * surface) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,20,&p_surface)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_edge *edge = bridge_edge_new(1,0,surface);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,10))(call.private, p_surface);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_GetBackgroundDepth(DD *c, void ** surface, BOOL * valid) {
  GUARD;
  if (!surface) return DDERR_INVALIDPARAMS;
  *surface = 0;
  return bridge_background(c->owner,20,surface,valid);
}
static DDRESULT API b12_Clear(DD *c, DWORD count, void * rects, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD))SLOT(call.private,12))(call.private, count, rects, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_AddLight(DD *c, DD * light) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  if ((r = bridge_import(&call,light,4,&p_light)) < 0) return bridge_finish(&call,r);
  if (!light) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  struct dd_bridge_edge *edge = bridge_edge_new(2,(uintptr_t)light->owner,light);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,13))(call.private, p_light);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_DeleteLight(DD *c, DD * light) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  if ((r = bridge_import(&call,light,4,&p_light)) < 0) return bridge_finish(&call,r);
  if (!light) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,14))(call.private, p_light);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_delete(call.child,2,(uintptr_t)light->owner);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_NextLight(DD *c, DD * ref, void ** light, DWORD flags) {
  GUARD;
  if (!light) return DDERR_INVALIDPARAMS;
  *light = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_ref = 0;
  if ((r = bridge_import(&call,ref,4,&p_ref)) < 0) return bridge_finish(&call,r);
  void *p_light = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, DWORD))SLOT(call.private,15))(call.private, p_ref, &p_light, flags);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_light,4,light);
  else bridge_private_release(call.root,p_light);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_GetViewport2(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,16))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_SetViewport2(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,17))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_SetBackgroundDepth2(DD *c, DD * surface) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,23,&p_surface)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_edge *edge = bridge_edge_new(1,0,surface);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,18))(call.private, p_surface);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b12_GetBackgroundDepth2(DD *c, void ** surface, BOOL * valid) {
  GUARD;
  if (!surface) return DDERR_INVALIDPARAMS;
  *surface = 0;
  return bridge_background(c->owner,23,surface,valid);
}
static DDRESULT API b12_Clear2(DD *c, DWORD count, void * rects, DWORD flags, DWORD color, float z, DWORD stencil) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,12,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD, DWORD, float, DWORD))SLOT(call.private,20))(call.private, count, rects, flags, color, z, stencil);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
/* IDirect3DExecuteBuffer: typed SDK slots. */
static DDRESULT API b13_Initialize(DD *c, DD * device, void * desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,13,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,14,&p_device)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,3))(call.private, p_device, desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b13_Lock(DD *c, void * desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,13,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b13_Unlock(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,13,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,5))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b13_SetExecuteData(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,13,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,6))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b13_GetExecuteData(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,13,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,7))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b13_Validate(DD *c, DWORD * offset, void * cb, void * ctx, DWORD reserved) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,13,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *, void *, void *, DWORD))SLOT(call.private,8))(call.private, offset, cb, ctx, reserved);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b13_Optimize(DD *c, DWORD dwDummy) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,13,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,9))(call.private, dwDummy);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DDevice: typed SDK slots. */
static DDRESULT API b14_Initialize(DD *c, DD * d3d, DDGUID * guid, void * desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  if ((r = bridge_import(&call,d3d,0,&p_d3d)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DDGUID *, void *))SLOT(call.private,3))(call.private, p_d3d, guid, desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_GetCaps(DD *c, void * hal_desc, void * hel_desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,4))(call.private, hal_desc, hel_desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_SwapTextureHandles(DD *c, DD * tex1, DD * tex2) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_tex1 = 0;
  if ((r = bridge_import(&call,tex1,8,&p_tex1)) < 0) return bridge_finish(&call,r);
  void *p_tex2 = 0;
  if ((r = bridge_import(&call,tex2,8,&p_tex2)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,5))(call.private, p_tex1, p_tex2);
  bridge_resume(&call);
  if (r >= 0) for (struct dd_bridge_handle *h = call.child->handles; h; h = h->next) {
    if (h->object->owner == tex1->owner) h->object = tex2;
    else if (h->object->owner == tex2->owner) h->object = tex1;
  }
  return bridge_finish(&call,r);
}
static DDRESULT API b14_CreateExecuteBuffer(DD *c, void * desc, void ** buffer, void * outer) {
  GUARD;
  if (!buffer) return DDERR_INVALIDPARAMS;
  *buffer = 0;
  if (outer) return BRIDGE_NOAGGREGATION;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_buffer = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, void *))SLOT(call.private,6))(call.private, desc, &p_buffer, outer);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_buffer,13,buffer);
  else bridge_private_release(call.root,p_buffer);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_GetStats(DD *c, void * stats) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,7))(call.private, stats);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_Execute(DD *c, DD * buffer, DD * viewport, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,1);
  if (r < 0) return bridge_finish(&call,r);
  void *p_buffer = 0;
  if ((r = bridge_import(&call,buffer,13,&p_buffer)) < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,10,&p_viewport)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *, DWORD))SLOT(call.private,8))(call.private, p_buffer, p_viewport, flags);
  bridge_resume(&call);
  if (r >= 0) r = bridge_binding(&call,0);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_AddViewport(DD *c, DD * viewport) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,10,&p_viewport)) < 0) return bridge_finish(&call,r);
  if (!viewport) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  struct dd_bridge_edge *edge = bridge_edge_new(3,(uintptr_t)viewport->owner,viewport);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,9))(call.private, p_viewport);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_DeleteViewport(DD *c, DD * viewport) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,10,&p_viewport)) < 0) return bridge_finish(&call,r);
  if (!viewport) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,10))(call.private, p_viewport);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_delete(call.child,3,(uintptr_t)viewport->owner);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_NextViewport(DD *c, DD * ref, void ** viewport, DWORD flags) {
  GUARD;
  if (!viewport) return DDERR_INVALIDPARAMS;
  *viewport = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  if (!ref || (flags != 1 && flags != 2 && flags != 4)) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_ref = 0;
  if ((r = bridge_import(&call,ref,10,&p_ref)) < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, DWORD))SLOT(call.private,11))(call.private, p_ref, &p_viewport, flags);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export_borrowed(&call,p_viewport,10,viewport);
  else bridge_private_release(call.root,p_viewport);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_Pick(DD *c, DD * buffer, DD * viewport, DWORD flags, void * rect) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_buffer = 0;
  if ((r = bridge_import(&call,buffer,13,&p_buffer)) < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,10,&p_viewport)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *, DWORD, void *))SLOT(call.private,12))(call.private, p_buffer, p_viewport, flags, rect);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_GetPickRecords(DD *c, DWORD * count, void * records) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *, void *))SLOT(call.private,13))(call.private, count, records);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_EnumTextureFormats(DD *c, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,14))(call.private, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_CreateMatrix(DD *c, DWORD * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *))SLOT(call.private,15))(call.private, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_SetMatrix(DD *c, DWORD handle, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,16))(call.private, handle, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_GetMatrix(DD *c, DWORD handle, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,17))(call.private, handle, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_DeleteMatrix(DD *c, DWORD D3DMatHandle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,18))(call.private, D3DMatHandle);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_BeginScene(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,19))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_EndScene(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,20))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b14_GetDirect3D(DD *c, void ** d3d) {
  GUARD;
  if (!d3d) return DDERR_INVALIDPARAMS;
  *d3d = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,14,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,21))(call.private, &p_d3d);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_d3d,0,d3d);
  else bridge_private_release(call.root,p_d3d);
  return bridge_finish(&call,r);
}
/* IDirect3DDevice2: typed SDK slots. */
static DDRESULT API b15_GetCaps(DD *c, void * hal_desc, void * hel_desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,3))(call.private, hal_desc, hel_desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_SwapTextureHandles(DD *c, DD * tex1, DD * tex2) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_tex1 = 0;
  if ((r = bridge_import(&call,tex1,9,&p_tex1)) < 0) return bridge_finish(&call,r);
  void *p_tex2 = 0;
  if ((r = bridge_import(&call,tex2,9,&p_tex2)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,4))(call.private, p_tex1, p_tex2);
  bridge_resume(&call);
  if (r >= 0) for (struct dd_bridge_handle *h = call.child->handles; h; h = h->next) {
    if (h->object->owner == tex1->owner) h->object = tex2;
    else if (h->object->owner == tex2->owner) h->object = tex1;
  }
  return bridge_finish(&call,r);
}
static DDRESULT API b15_GetStats(DD *c, void * stats) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,5))(call.private, stats);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_AddViewport(DD *c, DD * viewport) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,11,&p_viewport)) < 0) return bridge_finish(&call,r);
  if (!viewport) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  struct dd_bridge_edge *edge = bridge_edge_new(3,(uintptr_t)viewport->owner,viewport);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,6))(call.private, p_viewport);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_DeleteViewport(DD *c, DD * viewport) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,11,&p_viewport)) < 0) return bridge_finish(&call,r);
  if (!viewport) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,7))(call.private, p_viewport);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_delete(call.child,3,(uintptr_t)viewport->owner);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_NextViewport(DD *c, DD * ref, void ** viewport, DWORD flags) {
  GUARD;
  if (!viewport) return DDERR_INVALIDPARAMS;
  *viewport = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  if (!ref || (flags != 1 && flags != 2 && flags != 4)) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_ref = 0;
  if ((r = bridge_import(&call,ref,11,&p_ref)) < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, DWORD))SLOT(call.private,8))(call.private, p_ref, &p_viewport, flags);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export_borrowed(&call,p_viewport,11,viewport);
  else bridge_private_release(call.root,p_viewport);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_EnumTextureFormats(DD *c, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,9))(call.private, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_BeginScene(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,10))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_EndScene(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,11))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_GetDirect3D(DD *c, void ** d3d) {
  GUARD;
  if (!d3d) return DDERR_INVALIDPARAMS;
  *d3d = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,12))(call.private, &p_d3d);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_d3d,1,d3d);
  else bridge_private_release(call.root,p_d3d);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_SetCurrentViewport(DD *c, DD * viewport) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,11,&p_viewport)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_edge *edge = bridge_edge_new(4,0,viewport);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,13))(call.private, p_viewport);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_GetCurrentViewport(DD *c, void ** viewport) {
  GUARD;
  if (!viewport) return DDERR_INVALIDPARAMS;
  *viewport = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,14))(call.private, &p_viewport);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_viewport,11,viewport);
  else bridge_private_release(call.root,p_viewport);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_SetRenderTarget(DD *c, DD * surface, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,20,&p_surface)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD))SLOT(call.private,15))(call.private, p_surface, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_replace(&call.child->target,surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_GetRenderTarget(DD *c, void ** surface) {
  GUARD;
  if (!surface) return DDERR_INVALIDPARAMS;
  *surface = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,16))(call.private, &p_surface);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_surface,20,surface);
  else bridge_private_release(call.root,p_surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_Begin(DD *c, DWORD d3dpt, DWORD dwVertexTypeDesc, DWORD dwFlags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD))SLOT(call.private,17))(call.private, d3dpt, dwVertexTypeDesc, dwFlags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_BeginIndexed(DD *c, DWORD primitive_type, DWORD vertex_type, void * vertices, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, DWORD))SLOT(call.private,18))(call.private, primitive_type, vertex_type, vertices, vertex_count, flags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_Vertex(DD *c, void * vertex) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,19))(call.private, vertex);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_Index(DD *c, WORD wVertexIndex) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, WORD))SLOT(call.private,20))(call.private, wVertexIndex);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_End(DD *c, DWORD dwFlags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,21))(call.private, dwFlags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_GetRenderState(DD *c, DWORD dwRenderStateType, DWORD * lpdwRenderState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD *))SLOT(call.private,22))(call.private, dwRenderStateType, lpdwRenderState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_SetRenderState(DD *c, DWORD dwRenderStateType, DWORD dwRenderState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD))SLOT(call.private,23))(call.private, dwRenderStateType, dwRenderState);
  bridge_resume(&call);
  if (r >= 0 && dwRenderStateType == 1) r = bridge_binding(&call,0);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_GetLightState(DD *c, DWORD dwLightStateType, DWORD * lpdwLightState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD *))SLOT(call.private,24))(call.private, dwLightStateType, lpdwLightState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_SetLightState(DD *c, DWORD dwLightStateType, DWORD dwLightState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD))SLOT(call.private,25))(call.private, dwLightStateType, dwLightState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_SetTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,26))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_GetTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,27))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_MultiplyTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,28))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_DrawPrimitive(DD *c, DWORD primitive_type, DWORD vertex_type, void * vertices, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, DWORD))SLOT(call.private,29))(call.private, primitive_type, vertex_type, vertices, vertex_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_DrawIndexedPrimitive(DD *c, DWORD primitive_type, DWORD vertex_type, void * vertices, DWORD vertex_count, WORD * indices, DWORD index_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, WORD *, DWORD, DWORD))SLOT(call.private,30))(call.private, primitive_type, vertex_type, vertices, vertex_count, indices, index_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_SetClipStatus(DD *c, void * clip_status) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,31))(call.private, clip_status);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b15_GetClipStatus(DD *c, void * clip_status) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,15,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,32))(call.private, clip_status);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DDevice3: typed SDK slots. */
static DDRESULT API b16_GetCaps(DD *c, void * hal_desc, void * hel_desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,3))(call.private, hal_desc, hel_desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetStats(DD *c, void * stats) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,4))(call.private, stats);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_AddViewport(DD *c, DD * viewport) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,12,&p_viewport)) < 0) return bridge_finish(&call,r);
  if (!viewport) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  struct dd_bridge_edge *edge = bridge_edge_new(3,(uintptr_t)viewport->owner,viewport);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,5))(call.private, p_viewport);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_DeleteViewport(DD *c, DD * viewport) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,12,&p_viewport)) < 0) return bridge_finish(&call,r);
  if (!viewport) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,6))(call.private, p_viewport);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_delete(call.child,3,(uintptr_t)viewport->owner);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_NextViewport(DD *c, DD * ref, void ** viewport, DWORD flags) {
  GUARD;
  if (!viewport) return DDERR_INVALIDPARAMS;
  *viewport = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  if (!ref || (flags != 1 && flags != 2 && flags != 4)) return bridge_finish(&call,DDERR_INVALIDPARAMS);
  void *p_ref = 0;
  if ((r = bridge_import(&call,ref,12,&p_ref)) < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void **, DWORD))SLOT(call.private,7))(call.private, p_ref, &p_viewport, flags);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export_borrowed(&call,p_viewport,12,viewport);
  else bridge_private_release(call.root,p_viewport);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_EnumTextureFormats(DD *c, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,8))(call.private, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_BeginScene(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,9))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_EndScene(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,10))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetDirect3D(DD *c, void ** d3d) {
  GUARD;
  if (!d3d) return DDERR_INVALIDPARAMS;
  *d3d = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,11))(call.private, &p_d3d);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_d3d,2,d3d);
  else bridge_private_release(call.root,p_d3d);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_SetCurrentViewport(DD *c, DD * viewport) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  if ((r = bridge_import(&call,viewport,12,&p_viewport)) < 0) return bridge_finish(&call,r);
  struct dd_bridge_edge *edge = bridge_edge_new(4,0,viewport);
  if (!edge) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,12))(call.private, p_viewport);
  bridge_resume(&call);
  if (r >= 0) bridge_edge_commit(call.child,edge); else bridge_edge_free(edge);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetCurrentViewport(DD *c, void ** viewport) {
  GUARD;
  if (!viewport) return DDERR_INVALIDPARAMS;
  *viewport = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_viewport = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,13))(call.private, &p_viewport);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_viewport,12,viewport);
  else bridge_private_release(call.root,p_viewport);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_SetRenderTarget(DD *c, DD * surface, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,23,&p_surface)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD))SLOT(call.private,14))(call.private, p_surface, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_replace(&call.child->target,surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetRenderTarget(DD *c, void ** surface) {
  GUARD;
  if (!surface) return DDERR_INVALIDPARAMS;
  *surface = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,15))(call.private, &p_surface);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_surface,23,surface);
  else bridge_private_release(call.root,p_surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_Begin(DD *c, DWORD d3dptPrimitiveType, DWORD dwVertexTypeDesc, DWORD dwFlags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD))SLOT(call.private,16))(call.private, d3dptPrimitiveType, dwVertexTypeDesc, dwFlags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_BeginIndexed(DD *c, DWORD primitive_type, DWORD fvf, void * vertices, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, DWORD))SLOT(call.private,17))(call.private, primitive_type, fvf, vertices, vertex_count, flags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_Vertex(DD *c, void * vertex) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,18))(call.private, vertex);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_Index(DD *c, WORD wVertexIndex) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, WORD))SLOT(call.private,19))(call.private, wVertexIndex);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_End(DD *c, DWORD dwFlags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,20))(call.private, dwFlags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetRenderState(DD *c, DWORD dwRenderStateType, DWORD * lpdwRenderState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD *))SLOT(call.private,21))(call.private, dwRenderStateType, lpdwRenderState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_SetRenderState(DD *c, DWORD dwRenderStateType, DWORD dwRenderState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD))SLOT(call.private,22))(call.private, dwRenderStateType, dwRenderState);
  bridge_resume(&call);
  if (r >= 0 && dwRenderStateType == 1) r = bridge_binding(&call,0);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetLightState(DD *c, DWORD dwLightStateType, DWORD * lpdwLightState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD *))SLOT(call.private,23))(call.private, dwLightStateType, lpdwLightState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_SetLightState(DD *c, DWORD dwLightStateType, DWORD dwLightState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD))SLOT(call.private,24))(call.private, dwLightStateType, dwLightState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_SetTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,25))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,26))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_MultiplyTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,27))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_DrawPrimitive(DD *c, DWORD primitive_type, DWORD vertex_type, void * vertices, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, DWORD))SLOT(call.private,28))(call.private, primitive_type, vertex_type, vertices, vertex_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_DrawIndexedPrimitive(DD *c, DWORD primitive_type, DWORD fvf, void * vertices, DWORD vertex_count, WORD * indices, DWORD index_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, WORD *, DWORD, DWORD))SLOT(call.private,29))(call.private, primitive_type, fvf, vertices, vertex_count, indices, index_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_SetClipStatus(DD *c, void * clip_status) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,30))(call.private, clip_status);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetClipStatus(DD *c, void * clip_status) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,31))(call.private, clip_status);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_DrawPrimitiveStrided(DD *c, DWORD primitive_type, DWORD fvf, void * strided_data, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, DWORD))SLOT(call.private,32))(call.private, primitive_type, fvf, strided_data, vertex_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_DrawIndexedPrimitiveStrided(DD *c, DWORD primitive_type, DWORD fvf, void * strided_data, DWORD vertex_count, WORD * indices, DWORD index_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, WORD *, DWORD, DWORD))SLOT(call.private,33))(call.private, primitive_type, fvf, strided_data, vertex_count, indices, index_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_DrawPrimitiveVB(DD *c, DWORD primitive_type, DD * vb, DWORD start_vertex, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,1);
  if (r < 0) return bridge_finish(&call,r);
  void *p_vb = 0;
  if ((r = bridge_import(&call,vb,18,&p_vb)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD, DWORD, DWORD))SLOT(call.private,34))(call.private, primitive_type, p_vb, start_vertex, vertex_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_DrawIndexedPrimitiveVB(DD *c, DWORD primitive_type, DD * vb, WORD * indices, DWORD index_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,1);
  if (r < 0) return bridge_finish(&call,r);
  void *p_vb = 0;
  if ((r = bridge_import(&call,vb,18,&p_vb)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, WORD *, DWORD, DWORD))SLOT(call.private,35))(call.private, primitive_type, p_vb, indices, index_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_ComputeSphereVisibility(DD *c, void * centers, float * radii, DWORD sphere_count, DWORD flags, DWORD * ret) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, float *, DWORD, DWORD, DWORD *))SLOT(call.private,36))(call.private, centers, radii, sphere_count, flags, ret);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetTexture(DD *c, DWORD stage, void ** texture) {
  GUARD;
  if (!texture) return DDERR_INVALIDPARAMS;
  *texture = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_texture = 0;
  bridge_enter(&call);
  r = call.root->provider_ops->bound_texture(call.private,3,stage,&p_texture);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_texture,9,texture);
  else bridge_private_release(call.root,p_texture);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_SetTexture(DD *c, DWORD stage, DD * texture) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_texture = 0;
  if ((r = bridge_import(&call,texture,9,&p_texture)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,38))(call.private, stage, p_texture);
  bridge_resume(&call);
  if (r >= 0 && stage < BRIDGE_STAGES) r = bridge_binding(&call,stage);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_GetTextureStageState(DD *c, DWORD dwStage, DWORD d3dTexStageStateType, DWORD * lpdwState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD *))SLOT(call.private,39))(call.private, dwStage, d3dTexStageStateType, lpdwState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_SetTextureStageState(DD *c, DWORD dwStage, DWORD d3dTexStageStateType, DWORD dwState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD))SLOT(call.private,40))(call.private, dwStage, d3dTexStageStateType, dwState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b16_ValidateDevice(DD *c, DWORD * lpdwPasses) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,16,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *))SLOT(call.private,41))(call.private, lpdwPasses);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DDevice7: typed SDK slots. */
static DDRESULT API b17_GetCaps(DD *c, void * desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,3))(call.private, desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_EnumTextureFormats(DD *c, void * cb, void * ctx) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, void *))SLOT(call.private,4))(call.private, cb, ctx);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_BeginScene(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,5))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_EndScene(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,6))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetDirect3D(DD *c, void ** d3d) {
  GUARD;
  if (!d3d) return DDERR_INVALIDPARAMS;
  *d3d = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_d3d = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,7))(call.private, &p_d3d);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_d3d,3,d3d);
  else bridge_private_release(call.root,p_d3d);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetRenderTarget(DD *c, DD * surface, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,24,&p_surface)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD))SLOT(call.private,8))(call.private, p_surface, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_replace(&call.child->target,surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetRenderTarget(DD *c, void ** surface) {
  GUARD;
  if (!surface) return DDERR_INVALIDPARAMS;
  *surface = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void **))SLOT(call.private,9))(call.private, &p_surface);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_surface,24,surface);
  else bridge_private_release(call.root,p_surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_Clear(DD *c, DWORD count, void * rects, DWORD flags, DWORD color, float z, DWORD stencil) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD, DWORD, float, DWORD))SLOT(call.private,10))(call.private, count, rects, flags, color, z, stencil);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,11))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,12))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetViewport(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,13))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_MultiplyTransform(DD *c, DWORD state, void * matrix) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,14))(call.private, state, matrix);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetViewport(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,15))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetMaterial(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,16))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetMaterial(DD *c, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,17))(call.private, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetLight(DD *c, DWORD idx, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,18))(call.private, idx, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetLight(DD *c, DWORD idx, void * data) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,19))(call.private, idx, data);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetRenderState(DD *c, DWORD dwRenderStateType, DWORD dwRenderState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD))SLOT(call.private,20))(call.private, dwRenderStateType, dwRenderState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetRenderState(DD *c, DWORD dwRenderStateType, DWORD * lpdwRenderState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD *))SLOT(call.private,21))(call.private, dwRenderStateType, lpdwRenderState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_BeginStateBlock(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  struct dd_bridge_block *block = dd_alloc(sizeof(*block));
  if (!block) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,22))(call.private);
  bridge_resume(&call);
  if (r >= 0) call.child->recording = block; else bridge_block_free(block);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_EndStateBlock(DD *c, DWORD * lpdwBlockHandle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *))SLOT(call.private,23))(call.private, lpdwBlockHandle);
  bridge_resume(&call);
  struct dd_bridge_block *b = call.child->recording;
  if (r >= 0 && b) { call.child->recording = 0; b->handle = *lpdwBlockHandle; b->next = call.child->blocks; call.child->blocks = b; }
  else if (r == DDERR_OUTOFMEMORY) { call.child->recording = 0; bridge_block_free(b); }
  return bridge_finish(&call,r);
}
static DDRESULT API b17_PreLoad(DD *c, DD * surface) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,24,&p_surface)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,24))(call.private, p_surface);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_DrawPrimitive(DD *c, DWORD primitive_type, DWORD fvf, void * vertices, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, DWORD))SLOT(call.private,25))(call.private, primitive_type, fvf, vertices, vertex_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_DrawIndexedPrimitive(DD *c, DWORD primitive_type, DWORD fvf, void * vertices, DWORD vertex_count, WORD * indices, DWORD index_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, WORD *, DWORD, DWORD))SLOT(call.private,26))(call.private, primitive_type, fvf, vertices, vertex_count, indices, index_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetClipStatus(DD *c, void * clip_status) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,27))(call.private, clip_status);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetClipStatus(DD *c, void * clip_status) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,28))(call.private, clip_status);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_DrawPrimitiveStrided(DD *c, DWORD primitive_type, DWORD fvf, void * strided_data, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, DWORD))SLOT(call.private,29))(call.private, primitive_type, fvf, strided_data, vertex_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_DrawIndexedPrimitiveStrided(DD *c, DWORD primitive_type, DWORD fvf, void * strided_data, DWORD vertex_count, WORD * indices, DWORD index_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,1);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, void *, DWORD, WORD *, DWORD, DWORD))SLOT(call.private,30))(call.private, primitive_type, fvf, strided_data, vertex_count, indices, index_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_DrawPrimitiveVB(DD *c, DWORD primitive_type, DD * vb, DWORD start_vertex, DWORD vertex_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,1);
  if (r < 0) return bridge_finish(&call,r);
  void *p_vb = 0;
  if ((r = bridge_import(&call,vb,19,&p_vb)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD, DWORD, DWORD))SLOT(call.private,31))(call.private, primitive_type, p_vb, start_vertex, vertex_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_DrawIndexedPrimitiveVB(DD *c, DWORD primitive_type, DD * vb, DWORD start_vertex, DWORD vertex_count, WORD * indices, DWORD index_count, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,1);
  if (r < 0) return bridge_finish(&call,r);
  void *p_vb = 0;
  if ((r = bridge_import(&call,vb,19,&p_vb)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD, DWORD, WORD *, DWORD, DWORD))SLOT(call.private,32))(call.private, primitive_type, p_vb, start_vertex, vertex_count, indices, index_count, flags);
  bridge_resume(&call);
  if (r >= 0) bridge_writes(call.render);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_ComputeSphereVisibility(DD *c, void * centers, float * radii, DWORD sphere_count, DWORD flags, DWORD * ret) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, float *, DWORD, DWORD, DWORD *))SLOT(call.private,33))(call.private, centers, radii, sphere_count, flags, ret);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetTexture(DD *c, DWORD stage, void ** surface) {
  GUARD;
  if (!surface) return DDERR_INVALIDPARAMS;
  *surface = 0;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void **))SLOT(call.private,34))(call.private, stage, &p_surface);
  bridge_resume(&call);
  if (r >= 0) r = bridge_export(&call,p_surface,24,surface);
  else bridge_private_release(call.root,p_surface);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetTexture(DD *c, DWORD stage, DD * surface) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_surface = 0;
  if ((r = bridge_import(&call,surface,24,&p_surface)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *))SLOT(call.private,35))(call.private, stage, p_surface);
  bridge_resume(&call);
  if (r >= 0 && stage < BRIDGE_STAGES) {
    DD *effective = surface && (((struct dd_surface *)surface->owner)->caps & DDSCAPS_TEXTURE) ? surface : 0;
    struct dd_bridge_block *b = call.child->recording;
    if (b) { bridge_replace(&b->textures[stage],effective); b->mask |= 1u << stage; }
    else bridge_replace(&call.child->textures[stage],effective);
  }
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetTextureStageState(DD *c, DWORD dwStage, DWORD d3dTexStageStateType, DWORD * lpdwState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD *))SLOT(call.private,36))(call.private, dwStage, d3dTexStageStateType, lpdwState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetTextureStageState(DD *c, DWORD dwStage, DWORD d3dTexStageStateType, DWORD dwState) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD))SLOT(call.private,37))(call.private, dwStage, d3dTexStageStateType, dwState);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_ValidateDevice(DD *c, DWORD * lpdwPasses) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD *))SLOT(call.private,38))(call.private, lpdwPasses);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_ApplyStateBlock(DD *c, DWORD dwBlockHandle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,39))(call.private, dwBlockHandle);
  bridge_resume(&call);
  struct dd_bridge_block *b = bridge_block(call.child,dwBlockHandle);
  if (r >= 0 && b) for (DWORD i = 0; i < BRIDGE_STAGES; i++) if (b->mask & (1u << i)) bridge_replace(&call.child->textures[i],b->textures[i]);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_CaptureStateBlock(DD *c, DWORD dwBlockHandle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  struct dd_bridge_block *block = bridge_block(call.child,dwBlockHandle);
  struct dd_bridge_block replacement = {0};
  if (block) bridge_snapshot(&replacement,call.child->textures,block->mask);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,40))(call.private, dwBlockHandle);
  bridge_resume(&call);
  if (r >= 0 && block) {
    for (DWORD i = 0; i < BRIDGE_STAGES; i++) { DD *old = block->textures[i]; block->textures[i] = replacement.textures[i]; replacement.textures[i] = old; }
  }
  for (DWORD i = 0; i < BRIDGE_STAGES; i++) if (replacement.textures[i]) dd_release(replacement.textures[i]);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_DeleteStateBlock(DD *c, DWORD dwBlockHandle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD))SLOT(call.private,41))(call.private, dwBlockHandle);
  bridge_resume(&call);
  if (r >= 0) {
    struct dd_bridge_block **p = &call.child->blocks; while (*p && (*p)->handle != dwBlockHandle) p = &(*p)->next;
    struct dd_bridge_block *b = *p; if (b) { *p = b->next; bridge_block_free(b); }
  }
  return bridge_finish(&call,r);
}
static DDRESULT API b17_CreateStateBlock(DD *c, DWORD d3dsbType, DWORD * lpdwBlockHandle) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  struct dd_bridge_block *block = dd_alloc(sizeof(*block));
  if (!block) return bridge_finish(&call,DDERR_OUTOFMEMORY);
  bridge_snapshot(block,call.child->textures,d3dsbType == 1 ? 255u : 0);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD *))SLOT(call.private,42))(call.private, d3dsbType, lpdwBlockHandle);
  bridge_resume(&call);
  if (r >= 0) { block->handle = *lpdwBlockHandle; block->next = call.child->blocks; call.child->blocks = block; }
  else bridge_block_free(block);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_Load(DD *c, DD * dst_surface, POINT * dst_point, DD * src_surface, RECT * src_rect, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_dst_surface = 0;
  if ((r = bridge_import(&call,dst_surface,24,&p_dst_surface)) < 0) return bridge_finish(&call,r);
  void *p_src_surface = 0;
  if ((r = bridge_import(&call,src_surface,24,&p_src_surface)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, POINT *, void *, RECT *, DWORD))SLOT(call.private,43))(call.private, p_dst_surface, dst_point, p_src_surface, src_rect, flags);
  bridge_resume(&call);
  if (r >= 0 && dst_surface) { dd_provider_written(dst_surface->owner); bridge_load_metadata(dst_surface->owner,src_surface ? src_surface->owner : 0,1); }
  return bridge_finish(&call,r);
}
static DDRESULT API b17_LightEnable(DD *c, DWORD dwLightIndex, BOOL bEnable) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, BOOL))SLOT(call.private,44))(call.private, dwLightIndex, bEnable);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetLightEnable(DD *c, DWORD dwLightIndex, BOOL * pbEnable) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, BOOL *))SLOT(call.private,45))(call.private, dwLightIndex, pbEnable);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_SetClipPlane(DD *c, DWORD dwIndex, float * pPlaneEquation) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, float *))SLOT(call.private,46))(call.private, dwIndex, pPlaneEquation);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetClipPlane(DD *c, DWORD dwIndex, float * pPlaneEquation) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, float *))SLOT(call.private,47))(call.private, dwIndex, pPlaneEquation);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b17_GetInfo(DD *c, DWORD info_id, void * info, DWORD info_size) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,17,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void *, DWORD))SLOT(call.private,48))(call.private, info_id, info, info_size);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DVertexBuffer: typed SDK slots. */
static DDRESULT API b18_Lock(DD *c, DWORD flags, void ** data, DWORD * data_size) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,18,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void **, DWORD *))SLOT(call.private,3))(call.private, flags, data, data_size);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b18_Unlock(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,18,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,4))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b18_ProcessVertices(DD *c, DWORD vertex_op, DWORD dst_idx, DWORD count, DD * src_buffer, DWORD src_idx, DD * device, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,18,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_src_buffer = 0;
  if ((r = bridge_import(&call,src_buffer,18,&p_src_buffer)) < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,16,&p_device)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD, void *, DWORD, void *, DWORD))SLOT(call.private,5))(call.private, vertex_op, dst_idx, count, p_src_buffer, src_idx, p_device, flags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b18_GetVertexBufferDesc(DD *c, void * desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,18,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,6))(call.private, desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b18_Optimize(DD *c, DD * device, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,18,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,16,&p_device)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD))SLOT(call.private,7))(call.private, p_device, flags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
/* IDirect3DVertexBuffer7: typed SDK slots. */
static DDRESULT API b19_Lock(DD *c, DWORD flags, void ** data, DWORD * data_size) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,19,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, void **, DWORD *))SLOT(call.private,3))(call.private, flags, data, data_size);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b19_Unlock(DD *c) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,19,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *))SLOT(call.private,4))(call.private);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b19_ProcessVertices(DD *c, DWORD vertex_op, DWORD dst_idx, DWORD count, DD * src_buffer, DWORD src_idx, DD * device, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,19,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_src_buffer = 0;
  if ((r = bridge_import(&call,src_buffer,19,&p_src_buffer)) < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,17,&p_device)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD, void *, DWORD, void *, DWORD))SLOT(call.private,5))(call.private, vertex_op, dst_idx, count, p_src_buffer, src_idx, p_device, flags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b19_GetVertexBufferDesc(DD *c, void * desc) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,19,0);
  if (r < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *))SLOT(call.private,6))(call.private, desc);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b19_Optimize(DD *c, DD * device, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,19,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,17,&p_device)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, void *, DWORD))SLOT(call.private,7))(call.private, p_device, flags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static DDRESULT API b19_ProcessVerticesStrided(DD *c, DWORD vertex_op, DWORD dst_idx, DWORD count, void * data, DWORD fvf, DD * device, DWORD flags) {
  GUARD;
  struct dd_bridge_call call = {0};
  DDRESULT r = bridge_prepare(&call,c,19,0);
  if (r < 0) return bridge_finish(&call,r);
  void *p_device = 0;
  if ((r = bridge_import(&call,device,17,&p_device)) < 0) return bridge_finish(&call,r);
  bridge_enter(&call);
  r = ((DDRESULT(DD_WINE_API *)(void *, DWORD, DWORD, DWORD, void *, DWORD, void *, DWORD))SLOT(call.private,8))(call.private, vertex_op, dst_idx, count, data, fvf, p_device, flags);
  bridge_resume(&call);
  return bridge_finish(&call,r);
}
static const void *const bridge_vt_4[] = {bridge_query, dd_add, dd_release, b4_Initialize, b4_SetLight, b4_GetLight};
static const void *const bridge_vt_5[] = {bridge_query, dd_add, dd_release, b5_Initialize, b5_SetMaterial, b5_GetMaterial, b5_GetHandle, b5_Reserve, b5_Unreserve};
static const void *const bridge_vt_6[] = {bridge_query, dd_add, dd_release, b6_SetMaterial, b6_GetMaterial, b6_GetHandle};
static const void *const bridge_vt_7[] = {bridge_query, dd_add, dd_release, b7_SetMaterial, b7_GetMaterial, b7_GetHandle};
static const void *const bridge_vt_10[] = {bridge_query, dd_add, dd_release, b10_Initialize, b10_GetViewport, b10_SetViewport, b10_TransformVertices, b10_LightElements, b10_SetBackground, b10_GetBackground, b10_SetBackgroundDepth, b10_GetBackgroundDepth, b10_Clear, b10_AddLight, b10_DeleteLight, b10_NextLight};
static const void *const bridge_vt_11[] = {bridge_query, dd_add, dd_release, b11_Initialize, b11_GetViewport, b11_SetViewport, b11_TransformVertices, b11_LightElements, b11_SetBackground, b11_GetBackground, b11_SetBackgroundDepth, b11_GetBackgroundDepth, b11_Clear, b11_AddLight, b11_DeleteLight, b11_NextLight, b11_GetViewport2, b11_SetViewport2};
static const void *const bridge_vt_12[] = {bridge_query, dd_add, dd_release, b12_Initialize, b12_GetViewport, b12_SetViewport, b12_TransformVertices, b12_LightElements, b12_SetBackground, b12_GetBackground, b12_SetBackgroundDepth, b12_GetBackgroundDepth, b12_Clear, b12_AddLight, b12_DeleteLight, b12_NextLight, b12_GetViewport2, b12_SetViewport2, b12_SetBackgroundDepth2, b12_GetBackgroundDepth2, b12_Clear2};
static const void *const bridge_vt_13[] = {bridge_query, dd_add, dd_release, b13_Initialize, b13_Lock, b13_Unlock, b13_SetExecuteData, b13_GetExecuteData, b13_Validate, b13_Optimize};
static const void *const bridge_vt_14[] = {bridge_query, dd_add, dd_release, b14_Initialize, b14_GetCaps, b14_SwapTextureHandles, b14_CreateExecuteBuffer, b14_GetStats, b14_Execute, b14_AddViewport, b14_DeleteViewport, b14_NextViewport, b14_Pick, b14_GetPickRecords, b14_EnumTextureFormats, b14_CreateMatrix, b14_SetMatrix, b14_GetMatrix, b14_DeleteMatrix, b14_BeginScene, b14_EndScene, b14_GetDirect3D};
static const void *const bridge_vt_15[] = {bridge_query, dd_add, dd_release, b15_GetCaps, b15_SwapTextureHandles, b15_GetStats, b15_AddViewport, b15_DeleteViewport, b15_NextViewport, b15_EnumTextureFormats, b15_BeginScene, b15_EndScene, b15_GetDirect3D, b15_SetCurrentViewport, b15_GetCurrentViewport, b15_SetRenderTarget, b15_GetRenderTarget, b15_Begin, b15_BeginIndexed, b15_Vertex, b15_Index, b15_End, b15_GetRenderState, b15_SetRenderState, b15_GetLightState, b15_SetLightState, b15_SetTransform, b15_GetTransform, b15_MultiplyTransform, b15_DrawPrimitive, b15_DrawIndexedPrimitive, b15_SetClipStatus, b15_GetClipStatus};
static const void *const bridge_vt_16[] = {bridge_query, dd_add, dd_release, b16_GetCaps, b16_GetStats, b16_AddViewport, b16_DeleteViewport, b16_NextViewport, b16_EnumTextureFormats, b16_BeginScene, b16_EndScene, b16_GetDirect3D, b16_SetCurrentViewport, b16_GetCurrentViewport, b16_SetRenderTarget, b16_GetRenderTarget, b16_Begin, b16_BeginIndexed, b16_Vertex, b16_Index, b16_End, b16_GetRenderState, b16_SetRenderState, b16_GetLightState, b16_SetLightState, b16_SetTransform, b16_GetTransform, b16_MultiplyTransform, b16_DrawPrimitive, b16_DrawIndexedPrimitive, b16_SetClipStatus, b16_GetClipStatus, b16_DrawPrimitiveStrided, b16_DrawIndexedPrimitiveStrided, b16_DrawPrimitiveVB, b16_DrawIndexedPrimitiveVB, b16_ComputeSphereVisibility, b16_GetTexture, b16_SetTexture, b16_GetTextureStageState, b16_SetTextureStageState, b16_ValidateDevice};
static const void *const bridge_vt_17[] = {bridge_query, dd_add, dd_release, b17_GetCaps, b17_EnumTextureFormats, b17_BeginScene, b17_EndScene, b17_GetDirect3D, b17_SetRenderTarget, b17_GetRenderTarget, b17_Clear, b17_SetTransform, b17_GetTransform, b17_SetViewport, b17_MultiplyTransform, b17_GetViewport, b17_SetMaterial, b17_GetMaterial, b17_SetLight, b17_GetLight, b17_SetRenderState, b17_GetRenderState, b17_BeginStateBlock, b17_EndStateBlock, b17_PreLoad, b17_DrawPrimitive, b17_DrawIndexedPrimitive, b17_SetClipStatus, b17_GetClipStatus, b17_DrawPrimitiveStrided, b17_DrawIndexedPrimitiveStrided, b17_DrawPrimitiveVB, b17_DrawIndexedPrimitiveVB, b17_ComputeSphereVisibility, b17_GetTexture, b17_SetTexture, b17_GetTextureStageState, b17_SetTextureStageState, b17_ValidateDevice, b17_ApplyStateBlock, b17_CaptureStateBlock, b17_DeleteStateBlock, b17_CreateStateBlock, b17_Load, b17_LightEnable, b17_GetLightEnable, b17_SetClipPlane, b17_GetClipPlane, b17_GetInfo};
static const void *const bridge_vt_18[] = {bridge_query, dd_add, dd_release, b18_Lock, b18_Unlock, b18_ProcessVertices, b18_GetVertexBufferDesc, b18_Optimize};
static const void *const bridge_vt_19[] = {bridge_query, dd_add, dd_release, b19_Lock, b19_Unlock, b19_ProcessVertices, b19_GetVertexBufferDesc, b19_Optimize, b19_ProcessVerticesStrided};
const void *const dd_bridge_root_vt[4][12] = {
  {dd_query, dd_add, dd_release, b0_Initialize, b0_EnumDevices, b0_CreateLight, b0_CreateMaterial, b0_CreateViewport, b0_FindDevice},
  {dd_query, dd_add, dd_release, b1_EnumDevices, b1_CreateLight, b1_CreateMaterial, b1_CreateViewport, b1_FindDevice, b1_CreateDevice},
  {dd_query, dd_add, dd_release, b2_EnumDevices, b2_CreateLight, b2_CreateMaterial, b2_CreateViewport, b2_FindDevice, b2_CreateDevice, b2_CreateVertexBuffer, b2_EnumZBufferFormats, b2_EvictManagedTextures},
  {dd_query, dd_add, dd_release, b3_EnumDevices, b3_CreateDevice, b3_CreateVertexBuffer, b3_EnumZBufferFormats, b3_EvictManagedTextures},
};
const void *const dd_bridge_texture_vt[2][8] = {
  {dd_query, dd_add, dd_release, b8_Initialize, b8_GetHandle, b8_PaletteChanged, b8_Load, b8_Unload},
  {dd_query, dd_add, dd_release, b9_GetHandle, b9_PaletteChanged, b9_Load},
};
static const void *const *const bridge_tables[20] = {
  dd_bridge_root_vt[0],
  dd_bridge_root_vt[1],
  dd_bridge_root_vt[2],
  dd_bridge_root_vt[3],
  bridge_vt_4,
  bridge_vt_5,
  bridge_vt_6,
  bridge_vt_7,
  dd_bridge_texture_vt[0],
  dd_bridge_texture_vt[1],
  bridge_vt_10,
  bridge_vt_11,
  bridge_vt_12,
  bridge_vt_13,
  bridge_vt_14,
  bridge_vt_15,
  bridge_vt_16,
  bridge_vt_17,
  bridge_vt_18,
  bridge_vt_19,
};
static const DDGUID bridge_iids[20] = {
  {0x3BBA0080, 0x2421, 0x11CF, {0xA3, 0x1A, 0x00, 0xAA, 0x00, 0xB9, 0x33, 0x56}},
  {0x6aae1ec1, 0x662a, 0x11d0, {0x88, 0x9d, 0x00, 0xaa, 0x00, 0xbb, 0xb7, 0x6a}},
  {0xbb223240, 0xe72b, 0x11d0, {0xa9, 0xb4, 0x00, 0xaa, 0x00, 0xc0, 0x99, 0x3e}},
  {0xf5049e77, 0x4861, 0x11d2, {0xa4, 0x07, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8}},
  {0x4417C142, 0x33AD, 0x11CF, {0x81, 0x6F, 0x00, 0x00, 0xC0, 0x20, 0x15, 0x6E}},
  {0x4417C144, 0x33AD, 0x11CF, {0x81, 0x6F, 0x00, 0x00, 0xC0, 0x20, 0x15, 0x6E}},
  {0x93281503, 0x8CF8, 0x11D0, {0x89, 0xAB, 0x00, 0xA0, 0xC9, 0x05, 0x41, 0x29}},
  {0xca9c46f4, 0xd3c5, 0x11d1, {0xb7, 0x5a, 0x00, 0x60, 0x08, 0x52, 0xb3, 0x12}},
  {0x2CDCD9E0, 0x25A0, 0x11CF, {0xA3, 0x1A, 0x00, 0xAA, 0x00, 0xB9, 0x33, 0x56}},
  {0x93281502, 0x8CF8, 0x11D0, {0x89, 0xAB, 0x00, 0xA0, 0xC9, 0x05, 0x41, 0x29}},
  {0x4417C146, 0x33AD, 0x11CF, {0x81, 0x6F, 0x00, 0x00, 0xC0, 0x20, 0x15, 0x6E}},
  {0x93281500, 0x8CF8, 0x11D0, {0x89, 0xAB, 0x00, 0xA0, 0xC9, 0x05, 0x41, 0x29}},
  {0xb0ab3b61, 0x33d7, 0x11d1, {0xa9, 0x81, 0x00, 0xc0, 0x4f, 0xd7, 0xb1, 0x74}},
  {0x4417C145, 0x33AD, 0x11CF, {0x81, 0x6F, 0x00, 0x00, 0xC0, 0x20, 0x15, 0x6E}},
  {0x64108800, 0x957d, 0x11D0, {0x89, 0xAB, 0x00, 0xA0, 0xC9, 0x05, 0x41, 0x29}},
  {0x93281501, 0x8CF8, 0x11D0, {0x89, 0xAB, 0x00, 0xA0, 0xC9, 0x05, 0x41, 0x29}},
  {0xb0ab3b60, 0x33d7, 0x11d1, {0xa9, 0x81, 0x00, 0xc0, 0x4f, 0xd7, 0xb1, 0x74}},
  {0xf5049e79, 0x4861, 0x11d2, {0xa4, 0x07, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8}},
  {0x7a503555, 0x4a83, 0x11d1, {0xa5, 0xdb, 0x00, 0xa0, 0xc9, 0x03, 0x67, 0xf8}},
  {0xf5049e7d, 0x4861, 0x11d2, {0xa4, 0x07, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8}},
};
