/* WGL_EXT_swap_control: drawable state and provider capability admission.
 * Khronos EXT_swap_control rev. 1.5; Wine 10.0 winex11.drv/opengl.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "mesa.h"

/* Bounded DLL-lifetime drawable table. USER window handles / GDI DC handles
 * carry generations, so a destroyed drawable's handle is never its successor.
 * Context deletion, sharing and switching do not reset a window's interval. */
#define SWAP_DRAWABLES 64u
#define SWAP_MAX_INTERVAL 4
struct swap_drawable {
  unsigned key, window;
  int interval;
  uint64_t slot;
  unsigned rate;
};
static struct swap_drawable drawables[SWAP_DRAWABLES];
extern void W32API SetLastError(DWORD);
static struct swap_drawable *drawable(struct gl_context *c) {
  unsigned w,h,window;
  if(!c || c->capability || !GetPixelFormat(c->dc) ||
     !gl_target(c->dc,&w,&h,&window)) return 0;
  unsigned key=window?window:c->dc;
  struct swap_drawable *empty=0;
  for(unsigned i=0;i<SWAP_DRAWABLES;i++) {
    struct swap_drawable *d=&drawables[i];
    if(d->key==key && d->window==!!window) return d;
    if(!d->key && !empty) empty=d;
  }
  if(empty) *empty=(struct swap_drawable){.key=key,.window=!!window,.interval=1};
  return empty;
}
static int timed_wait_available(void) {
#ifdef W32_HOST_MODEL
  extern void gl_test_pause_ms(unsigned) __attribute__((weak));
  return gl_test_pause_ms && gl_now_ms()!=0;
#else
  extern void *W32API GetModuleHandleA(const char *);
  extern void *W32API GetProcAddress(void *,const char *);
  void *module=GetModuleHandleA("kernel32.dll");
  return module && GetProcAddress(module,"Sleep") && gl_now_ms()!=0;
#endif
}
static int supported(struct gl_context *c) {
  if(!c || c->capability || !c->doublebuffer) return 0;
  return c->mesa_private && !gl_mesa_software(c)?gl_mesa_swap_control(c):timed_wait_available();
}
static const char *W32API extensions_ext(void) {
  GL_GUARD;
  struct gl_context *c=gl_current();
  return supported(c) && drawable(c)?
    "WGL_EXT_extensions_string WGL_ARB_extensions_string WGL_EXT_swap_control":
    "WGL_EXT_extensions_string WGL_ARB_extensions_string";
}
static const char *W32API extensions_arb(HDC dc) {
  GL_GUARD;
  if(!GetPixelFormat(dc)) { SetLastError(2000); return 0; } /* ERROR_INVALID_PIXEL_FORMAT */
  struct gl_context *c=gl_current();
  /* Provider selection belongs to the bound drawable; another DC's provider
   * cannot be inferred from a matching pixel format. */
  if(!c || c->dc!=dc)
    return "WGL_EXT_extensions_string WGL_ARB_extensions_string";
  return extensions_ext();
}
static BOOL W32API swap_interval(int interval) {
  GL_GUARD;
  if(interval<0) { SetLastError(13); return 0; } /* ERROR_INVALID_DATA; no tear extension */
  struct gl_context *c=gl_current();
  struct swap_drawable *d=drawable(c);
  if(!d) { SetLastError(1425); return 0; } /* ERROR_DC_NOT_FOUND */
  if(!supported(c)) { SetLastError(50); return 0; } /* ERROR_NOT_SUPPORTED */
  if(interval>SWAP_MAX_INTERVAL) interval=SWAP_MAX_INTERVAL;
  if(c->mesa_private && !gl_mesa_software(c) && !gl_mesa_swap_interval(c,interval)) {
    SetLastError(1425); return 0;
  }
  d->interval=interval;
  if(!interval) d->slot=0;
  return 1;
}
static int W32API get_interval(void) {
  GL_GUARD;
  struct swap_drawable *d=drawable(gl_current());
  if(!d) { SetLastError(1425); return 0; }
  return d->interval;
}
void *gl_wgl_extension(const char *name) {
  if(!w32_strcmp(name,"wglGetExtensionsStringEXT")) return (void *)extensions_ext;
  if(!w32_strcmp(name,"wglGetExtensionsStringARB")) return (void *)extensions_arb;
  if(name[0]!='w' || name[1]!='g' || name[2]!='l') return 0;
  struct gl_context *c=gl_current();
  if(!supported(c) || !drawable(c)) return 0;
  if(!w32_strcmp(name,"wglSwapIntervalEXT")) return (void *)swap_interval;
  if(!w32_strcmp(name,"wglGetSwapIntervalEXT")) return (void *)get_interval;
  return 0;
}
int gl_swap_wait(struct gl_context *c) {
  if(!supported(c)) return 1;
  struct swap_drawable *d=drawable(c);
  if(!d) return 1; /* No advertised control after table exhaustion. */
  /* Apply on every swap: another context may have last used this window,
   * or the bound context may have moved to a different drawable. */
  if(c->mesa_private && !gl_mesa_software(c)) return gl_mesa_swap_interval(c,d->interval);
  if(!d->interval) return 1;
  int hz=GetDeviceCaps(c->dc,116); /* VREFRESH; 0/1 is firmware default. */
  /* The software presenter uses a 60 Hz timer grid when the running mode
   * has no refresh report (ddraw dd_slot_after / cvp_present_deadline). */
  unsigned rate=hz>=20 && hz<=200?(unsigned)hz:60u;
  uint64_t now=gl_now_ms(),slot=now*rate/1000;
  if(d->rate!=rate) { d->rate=rate; d->slot=0; }
  uint64_t due=(d->slot?d->slot:slot)+(unsigned)d->interval;
  uint64_t deadline=(due*1000+rate-1)/rate;
  if(deadline>now) {
    gl_pause_ms((unsigned)(deadline-now));
    /* A missing / stalled clock must not turn SwapBuffers into a spin. */
    if(gl_now_ms()<deadline) return 0;
  }
  return 1;
}
void gl_swap_completed(struct gl_context *c) {
  if(c->mesa_private || !supported(c)) return;
  struct swap_drawable *d=drawable(c);
  if(d && d->rate) d->slot=gl_now_ms()*d->rate/1000;
}
void gl_swap_shutdown(void) { w32_fill(drawables,0,sizeof(drawables)); }
