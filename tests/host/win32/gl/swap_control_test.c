/* Production WGL entry points with a deterministic clock; no wall-clock sleeps.
 * SPDX-License-Identifier: MIT */
#include "../../../../sdk/win32/opengl32/internal.h"
#include "../gdi32/support.h"
#undef NDEBUG
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <pthread.h>
#include <string.h>
unsigned gl_swap_test_active;
uint64_t gl_swap_test_ms;
extern _Thread_local DWORD test_last_error;
extern HDC gl_test_dc;
extern unsigned gl_test_width,gl_test_height;
extern pthread_t gl_test_owner;
void gl_swap_control_tests(void) {
  unsigned pixels[16*16]={0};
  struct w32_dib dib=test_dib(pixels,16,16,32,0,1);
  HDC dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);
  assert(dc && SetPixelFormat(dc,1,0));
  HGLRC a=wglCreateContext(dc),b=wglCreateContext(dc);
  assert(a && b && !wglGetProcAddress("wglSwapIntervalEXT"));
  gl_swap_test_active=1; gl_swap_test_ms=1000;
  assert(wglMakeCurrent(dc,a));
  const char *(W32API *ext)(void)=wglGetProcAddress("wglGetExtensionsStringEXT");
  const char *(W32API *arb)(HDC)=wglGetProcAddress("wglGetExtensionsStringARB");
  BOOL (W32API *set)(int)=wglGetProcAddress("wglSwapIntervalEXT");
  int (W32API *get)(void)=wglGetProcAddress("wglGetSwapIntervalEXT");
  assert(ext && arb && set && get && get()==1);
  assert(strstr(ext(),"WGL_EXT_swap_control") && !strcmp(ext(),arb(dc)));
  assert(!arb(0) && test_last_error==2000);
  assert(!set(-1) && test_last_error==13 && get()==1);
  assert(!wglGetProcAddress("wglSwapIntervalEXTgarbage"));
  assert(!wglGetProcAddress("wglSwapIntervalEXT_tear"));
  assert(set(2) && get()==2 && w32_gl_swap(dc) && gl_swap_test_ms==1034);
  assert(wglMakeCurrent(dc,b) && get()==2); /* same drawable, another context */
  assert(w32_gl_swap(dc) && gl_swap_test_ms==1067); /* rational 60 Hz grid */
  assert(set(0) && w32_gl_swap(dc) && gl_swap_test_ms==1067);
  assert(set(INT_MAX) && get()==4);
  assert(w32_gl_swap(dc) && gl_swap_test_ms==1134);
  gl_swap_test_ms+=200; /* render overrun: no extra wait */
  assert(w32_gl_swap(dc) && gl_swap_test_ms==1334);
  HDC second=w32_gdi_surface_dc(&dib,(POINT){0},0,0);
  assert(second && SetPixelFormat(second,1,0) && wglMakeCurrent(second,b));
  uint64_t before=gl_swap_test_ms;
  assert(get()==1 && w32_gl_swap(second) && gl_swap_test_ms>before && gl_swap_test_ms-before<=17);
  assert(set(3));
  assert(wglMakeCurrent(dc,b) && get()==4); /* context state cannot carry it */
  /* USER may hand out distinct HDCs for one window. */
  gl_test_dc=dc;gl_test_width=gl_test_height=16;gl_test_owner=pthread_self();
  assert(wglMakeCurrent(dc,b) && get()==1 && set(2));
  gl_test_dc=second;
  assert(wglMakeCurrent(second,b) && get()==2);
  gl_test_dc=0;
  assert(wglMakeCurrent(dc,b) && get()==4);
  assert(wglMakeCurrent(0,0) && !set(1) && test_last_error==1425 && get()==0);
  assert(wglMakeCurrent(dc,a) && get()==4);
  assert(wglDeleteContext(a) && wglMakeCurrent(dc,b) && get()==4);
  gl_swap_test_ms=0; /* provider clock disappeared */
  assert(!strstr(ext(),"WGL_EXT_swap_control") && !wglGetProcAddress("wglSwapIntervalEXT"));
  assert(!set(1) && test_last_error==50 && get()==4);
  assert(wglMakeCurrent(0,0) && wglDeleteContext(b));
  HGLRC again=wglCreateContext(dc);assert(again && wglMakeCurrent(dc,again));
  gl_swap_test_ms=2000; assert(get()==4); /* drawable outlives contexts */
  assert(set(0) && wglDeleteContext(again));
  assert(DeleteDC(second) && DeleteDC(dc));
  gl_swap_shutdown();
  for(unsigned i=0;i<65;i++) {
    HDC target=w32_gdi_surface_dc(&dib,(POINT){0},0,0);
    assert(target && SetPixelFormat(target,1,0));
    HGLRC context=wglCreateContext(target);assert(context && wglMakeCurrent(target,context));
    assert(!!strstr(ext(),"WGL_EXT_swap_control")== (i<64));
    if(i==64) { before=gl_swap_test_ms;assert(w32_gl_swap(target) && gl_swap_test_ms==before); }
    assert(wglDeleteContext(context) && DeleteDC(target));
  }
  gl_swap_test_active=0;
  gl_swap_shutdown();
  puts("PASS WGL swap-control lookup, errors, drawable lifetime, 0/1/n, clamp, software cadence and capability loss");
}
