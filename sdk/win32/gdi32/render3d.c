/* GDI's optional process-local OpenGL provider. Copied native wire only.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "../opengl32/encode.h"
#include "../opengl32/admission.h"
static int exchange(struct ciuki_w32_render3d_args *a, void *payload) {
  a->header=(struct ciuki_w32_header){1,sizeof(*a),W32_RENDER3D,0};
  a->result=a->error=0;
#ifdef W32_HOST_MODEL
  extern int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *,void *) __attribute__((weak));
  if (!w32_render3d_host_exchange) return -ENOSYS;
  return w32_render3d_host_exchange(a,payload);
#else
  extern DWORD w32r_gate(DWORD,DWORD,DWORD,DWORD);
  a->address=(DWORD)(uintptr_t)payload;
  int e=(int)w32r_gate(CIUKI_SYS_W32,(DWORD)(uintptr_t)a,sizeof(*a),0);
  return e<0 ? e : a->error ? -(int)a->error : a->result ? 0 : -EIO;
#endif
}
static int gl_provider_exchange(struct ciuki_w32_render3d_args *a,void *payload) { return exchange(a,payload); }
#define GL_PROVIDER_ALLOC(n) gdi_alloc(n)
#define GL_PROVIDER_FREE(p,n) gdi_free(p,n)
#define GL_PROVIDER_COPY(d,s,n) w32_copy(d,s,n)
#define GL_PROVIDER_ZERO(p,n) w32_fill(p,0,n)
#ifndef W32_HOST_MODEL
/* fx-q3-savage: 1 ms between back-pressure retries (provider.inc), the
 * gate user32's pause_ms uses. */
extern DWORD w32r_gate(DWORD,DWORD,DWORD,DWORD);
#define GL_PROVIDER_PAUSE() ((void)w32r_gate(CIUKI_SYS_SLEEP_MS,1,0,0))
#endif
#include "../opengl32/provider.inc"
/* fx-d3d89 round 4 (lead decision 2): pixel-format ranking (pixelformat.c
 * accelerated_formats) asks the kernel for the formats the system OpenGL
 * renders (CIUKI_R3D_QUERY_SYSTEM_GL), as Windows lists the ICD's formats:
 * on a family served by Mesa through its DRM driver they may differ from
 * the native encoder's (the VSA-100 at 32 bpp: Mesa's D24S8, the encoder's
 * D16). Another provider (a host model's) answers with its own query. */
int gdi_render3d_rank(const struct gl_hw_driver *d,unsigned dc,const struct gl_hw_format *f,struct gl_hw_caps *out) {
  return d==&provider ? query_as(dc,f,out,CIUKI_R3D_QUERY_SYSTEM_GL) : d->query(dc,f,out);
}
#ifdef W32_HOST_MODEL
const struct gl_hw_driver *w32_gdi_render3d_native(unsigned version) {
  return version==GL_HW_VERSION ? &provider : 0;
}
__attribute__((weak))
#endif
const struct gl_hw_driver *W32API w32_gdi_render3d(unsigned version) {
  return version==GL_HW_VERSION ? &provider : 0;
}
