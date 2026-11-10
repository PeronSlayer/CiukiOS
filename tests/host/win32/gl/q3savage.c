/* fx-q3-savage: the Quake III states the T23 refused (982b2c54) through the
 * production GL/GDI/wire on the fake Savage, and the back-pressure that
 * retired the context (`[gl] hardware lost site=171 code=-110 permanent=1`).
 * Synthesized geometry and textures; no game assets.
 * SPDX-License-Identifier: MIT */
#include "../gdi32/support.h"
#include "aliases.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <w32/opengl32.h>
#ifndef GL_ADD
#define GL_ADD 0x0104
#endif
#if !defined(GL_KERNEL_FAMILY_TDFX) && !defined(GL_KERNEL_FAMILY_I810) && !defined(GL_KERNEL_FAMILY_I830) && \
    !defined(GL_KERNEL_FAMILY_RAGE128) && !defined(GL_KERNEL_FAMILY_RADEON) && !defined(GL_KERNEL_FAMILY_MATROX) && \
    !defined(GL_KERNEL_FAMILY_MACH64) && !defined(GL_KERNEL_FAMILY_SIS300) && !defined(GL_KERNEL_FAMILY_VMWARE) && \
    !defined(GL_KERNEL_FAMILY_VIRGE) && !defined(GL_KERNEL_FAMILY_UNICHROME)
extern void gl_hardware_native(int), gl_hardware_disable(void), gl_kernel_teardown(void);
extern void gl_kernel_mode(unsigned, unsigned), gl_kernel_fullscreen_setup(unsigned, unsigned);
extern unsigned gl_kernel_draws(void);
extern void gl_kernel_t23_costs(unsigned write_ns, unsigned read_us);
extern void gl_kernel_inject_wait_timeouts(unsigned);
extern unsigned gl_kernel_transfer_slices(void);
extern void gl_kernel_scissored(unsigned out[2]);
extern unsigned gl_hw_waits(void);
extern void gl_kernel_host_draws(unsigned out[2]);
/* [gl] records seen through the host debug sink (census.c forwards them). */
static unsigned refused_lines, lost_transient, lost_permanent, lost_timeout;
void gl_q3_line(const char *line) {
  if (!strncmp(line, "[gl] refused state ", 19)) { refused_lines++; printf("Q3_REFUSED %s\n", line); }
  if (!strncmp(line, "[gl] hardware lost ", 19)) {
    if (strstr(line, " permanent=0")) lost_transient++;
    if (strstr(line, " permanent=1")) lost_permanent++;
    if (strstr(line, " code=-110")) lost_timeout++;
  }
}
static void q3_texture(unsigned name, unsigned w, unsigned h, int components, GLenum wrap, unsigned seed) {
  unsigned char *data = malloc(w * h * 4); assert(data);
  for (unsigned i = 0; i < w * h; i++) {
    data[i*4] = (unsigned char)(48 + (i * 13 + seed) % 200);
    data[i*4+1] = (unsigned char)(48 + (i * 7 + seed * 3) % 200);
    data[i*4+2] = (unsigned char)(48 + (i * 3 + seed * 5) % 200);
    data[i*4+3] = components == 4 ? (unsigned char)(96 + (i * 11) % 160) : 255;
  }
  glBindTexture(GL_TEXTURE_2D, name);
  glTexImage2D(GL_TEXTURE_2D, 0, components, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
  free(data);
}
/* A receding grid in perspective: varying 1/w, REPEAT coordinates up to 8. */
static unsigned q3_grid(float x0, float x1, float y, float z0, float z1, unsigned n, float repeat, int units) {
  glBegin(GL_TRIANGLES);
  for (unsigned j = 0; j < n; j++) for (unsigned i = 0; i < n; i++) {
    float xa = x0 + (x1 - x0) * i / n, xb = x0 + (x1 - x0) * (i + 1) / n;
    float za = z0 + (z1 - z0) * j / n, zb = z0 + (z1 - z0) * (j + 1) / n;
    float ua = repeat * i / n, ub = repeat * (i + 1) / n, va = repeat * j / n, vb = repeat * (j + 1) / n;
    const float p[6][4] = {{xa,za,ua,va},{xb,za,ub,va},{xa,zb,ua,vb},{xb,za,ub,va},{xb,zb,ub,vb},{xa,zb,ua,vb}};
    for (unsigned k = 0; k < 6; k++) {
      glMultiTexCoord2fARB(GL_TEXTURE0_ARB, p[k][2], p[k][3]);
      if (units > 1) glMultiTexCoord2fARB(GL_TEXTURE0_ARB + 1, p[k][2] * 0.5f, p[k][3] * 0.5f);
      glVertex3f(p[k][0], y, p[k][1]);
    }
  }
  glEnd();
  return 2 * n * n;
}
/* A screen-space HUD quad with texture coordinates exactly 0..1 (the
 * border texels of GL_CLAMP, which the old interior rule refused). */
static unsigned q3_hud(float x, float y, float w, float h) {
  glBegin(GL_TRIANGLES);
  const float p[6][4] = {{x,y,0,0},{x+w,y,1,0},{x,y+h,0,1},{x+w,y,1,0},{x+w,y+h,1,1},{x,y+h,0,1}};
  for (unsigned k = 0; k < 6; k++) { glTexCoord2f(p[k][2], p[k][3]); glVertex2f(p[k][0], p[k][1]); }
  glEnd();
  return 2;
}
static void q3_unit(unsigned unit, int enable, GLint env) {
  glActiveTextureARB(GL_TEXTURE0_ARB + unit);
  if (enable) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D);
  glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, env);
  glActiveTextureARB(GL_TEXTURE0_ARB);
}
/* One frame of the eight refused states, in the T23 log's order. Returns
 * the triangles submitted. The view is scissored as Quake III scissors it. */
static unsigned q3_frame(unsigned w, unsigned h) {
  unsigned triangles = 0;
  glEnable(GL_SCISSOR_TEST); glScissor(16, 24, w - 40, h - 48);
  glDepthMask(GL_TRUE); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
  glClear(GL_DEPTH_BUFFER_BIT);                                   /* n=3: scissor clear mask=100 */
  glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -0.75, 0.75, 1, 64);
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
  glDisable(GL_BLEND); glColor4f(1, 1, 1, 1);
  q3_unit(1, 0, GL_MODULATE); q3_unit(0, 1, GL_MODULATE);
  glBindTexture(GL_TEXTURE_2D, 2);                                 /* n=2: 512x512 RGB REPEAT */
  triangles += q3_grid(-6, 6, -1.5f, -1.5f, -40, 8, 8, 1);
  glBindTexture(GL_TEXTURE_2D, 4);                                 /* n=4: 128x128 RGB REPEAT */
  triangles += q3_grid(-4, 4, 1.5f, -2, -30, 4, 4, 1);
  glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE); glDepthMask(GL_FALSE);
  glBindTexture(GL_TEXTURE_2D, 5);                                 /* n=5: blend 1/1, 128x128 */
  triangles += q3_grid(-2, 2, -1, -3, -12, 2, 2, 1);
  glActiveTextureARB(GL_TEXTURE0_ARB + 1); glBindTexture(GL_TEXTURE_2D, 7); glActiveTextureARB(GL_TEXTURE0_ARB);
  glBindTexture(GL_TEXTURE_2D, 6); q3_unit(1, 1, GL_ADD);         /* n=6: 256x128 x2, GL_ADD */
  triangles += q3_grid(-3, 3, -0.5f, -4, -16, 2, 4, 2);
  q3_unit(1, 0, GL_MODULATE);
  glBindTexture(GL_TEXTURE_2D, 8);                                 /* n=7: 64x128 RGBA */
  triangles += q3_grid(-1, 1, 0.5f, -3, -9, 2, 2, 1);
  glDepthMask(GL_TRUE); glDisable(GL_DEPTH_TEST);
  glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, w, h, 0, -1, 1);
  glMatrixMode(GL_MODELVIEW); glLoadIdentity();
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glBindTexture(GL_TEXTURE_2D, 9);                                 /* n=8: 32x32 RGBA CLAMP */
  triangles += q3_hud(40, 40, 64, 64);
  glDisable(GL_SCISSOR_TEST); glScissor(0, 0, w, h); glEnable(GL_SCISSOR_TEST);
  glBindTexture(GL_TEXTURE_2D, 1);                                 /* n=1: 512x256 RGB CLAMP */
  triangles += q3_hud(0, 0, (float)w, h * 0.25f);
  glDisable(GL_BLEND);
  return triangles;
}
static void q3_setup(unsigned w, unsigned h, unsigned *pixels, HDC *dc, HGLRC *rc) {
  struct w32_dib dib = test_dib(pixels, w, h, 32, 0, 1);
  *dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0); assert(*dc);
  /* T23 Quake III: depth=24 stencil=8 (`[gl] path=render3d ... depth=24 stencil=8`). */
  PIXELFORMATDESCRIPTOR p = {.nSize=40,.nVersion=1,.dwFlags=PFD_DOUBLEBUFFER|PFD_SUPPORT_OPENGL,
    .cColorBits=32,.cDepthBits=24,.cStencilBits=8};
  assert(SetPixelFormat(*dc, ChoosePixelFormat(*dc, &p), &p));
  *rc = wglCreateContext(*dc); assert(*rc && wglMakeCurrent(*dc, *rc));
  glViewport(0, 0, w, h); glClearColor(0.1f, 0.2f, 0.3f, 1); glClearDepth(1);
  glDisable(GL_SCISSOR_TEST); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  q3_texture(1, 512, 256, 3, GL_CLAMP, 1);
  q3_texture(2, 512, 512, 3, GL_REPEAT, 2);
  q3_texture(4, 128, 128, 3, GL_REPEAT, 4);
  q3_texture(5, 128, 128, 3, GL_REPEAT, 5);
  q3_texture(6, 256, 128, 4, GL_REPEAT, 6);
  q3_texture(7, 256, 128, 4, GL_REPEAT, 7);
  q3_texture(8, 64, 128, 4, GL_REPEAT, 8);
  q3_texture(9, 32, 32, 4, GL_CLAMP, 9);
}
static void q3_compare(const uint8_t *a, const uint8_t *b, unsigned n, unsigned *over8, unsigned *maximum) {
  *over8 = *maximum = 0;
  for (unsigned i = 0; i < n; i++) {
    unsigned worst = 0;
    for (unsigned k = 0; k < 3; k++) {
      unsigned d = a[i*4+k] > b[i*4+k] ? a[i*4+k] - b[i*4+k] : b[i*4+k] - a[i*4+k];
      if (d > worst) worst = d;
    }
    if (worst > 8) (*over8)++;
    if (worst > *maximum) *maximum = worst;
  }
}
void gl_q3_savage(void) {
  const unsigned w = 640, h = 480;
  unsigned *pixels = calloc(w * h, 4); assert(pixels);
  uint8_t *reference = malloc(w * h * 4), *frame = malloc(w * h * 4); assert(reference && frame);
  HDC dc; HGLRC rc;
  /* Software reference: no provider. */
  gl_hardware_disable(); gl_hardware_native(0);
  q3_setup(w, h, pixels, &dc, &rc);
  unsigned triangles = q3_frame(w, h);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, reference);
  assert(glGetError() == GL_NO_ERROR);
  assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && DeleteDC(dc));
  /* Production path over the fake Savage, T23 heap, T23 transfer costs:
   * 0.4 us per aperture write, 1 us per read. The first job uploads the
   * 640x480 colour and D24S8 targets (246 ms, over the 200 ms bound) and
   * glReadPixels downloads them (2 x 307 ms). */
  gl_hardware_native(1); gl_kernel_mode(w, h); gl_kernel_fullscreen_setup(w, h);
  memset(pixels, 0, w * h * 4);
  q3_setup(w, h, pixels, &dc, &rc);
  const char *renderer = (const char *)glGetString(GL_RENDERER);
  assert(renderer && strstr(renderer, "render3d"));
  gl_kernel_t23_costs(400, 1);
  refused_lines = lost_transient = lost_permanent = lost_timeout = 0;
  unsigned before = gl_kernel_draws(), slices = gl_kernel_transfer_slices(), waits = gl_hw_waits();
  unsigned scissored[2], scissored_after[2]; gl_kernel_scissored(scissored);
  unsigned host[2], host_after[2]; gl_kernel_host_draws(host);
  unsigned submitted = q3_frame(w, h);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, frame);
  assert(glGetError() == GL_NO_ERROR && submitted == triangles);
  unsigned gpu = gl_kernel_draws() - before;
  gl_kernel_scissored(scissored_after); gl_kernel_host_draws(host_after);
  unsigned cpu = host_after[0] - host[0], queued = host_after[1] - host[1];
  unsigned over8, maximum;
  q3_compare(frame, reference, w * h, &over8, &maximum);
  printf("GL_Q3_SAVAGE states=8 triangles=%u clipped_triangles=%u gpu_draws=%u cpu_draws=%u refused_states=%u scissored_draws=%u scissored_clears=%u "
         "transfer_slices=%u provider_waits=%u lost=%u diagnostic_over8=%u max_delta=%u\n",
         triangles, queued + cpu, gpu, cpu, refused_lines, scissored_after[0] - scissored[0], scissored_after[1] - scissored[1],
         gl_kernel_transfer_slices() - slices, gl_hw_waits() - waits, lost_transient + lost_permanent, over8, maximum);
  /* Every refused state of the T23 log now runs on the GPU; the transfers
   * over the bound were sliced and waited for, not counted as faults. */
  /* (Frustum clipping splits the 188 submitted triangles.) */
  assert(gpu == queued && !cpu && queued >= triangles && !refused_lines && !lost_transient && !lost_permanent);
  assert(scissored_after[0] > scissored[0] && scissored_after[1] > scissored[1]);
  assert(gl_kernel_transfer_slices() > slices && gl_hw_waits() > waits);
  renderer = (const char *)glGetString(GL_RENDERER);
  assert(renderer && strstr(renderer, "render3d"));
  /* Driver method: the comparison with the software rendering is a
   * diagnostic; it only guards against a gross error (wrong box, lost pass). */
  assert(over8 * 20 <= w * h);
  /* A submit wait that times out through every provider retry (64): one
   * back-pressure loss, replayed and reopened, never permanent. */
  gl_kernel_t23_costs(0, 0);
  gl_kernel_inject_wait_timeouts(64);
  before = gl_kernel_draws();
  q3_frame(w, h); glFinish();
  q3_frame(w, h); glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, frame);
  assert(glGetError() == GL_NO_ERROR);
  printf("GL_Q3_SAVAGE_TIMEOUT injected_waits=64 lost_transient=%u lost_permanent=%u code_110=%u gpu_draws=%u\n",
         lost_transient, lost_permanent, lost_timeout, gl_kernel_draws() - before);
  assert(lost_transient == 1 && !lost_permanent && lost_timeout == 1);
  renderer = (const char *)glGetString(GL_RENDERER);
  assert(renderer && strstr(renderer, "render3d"));
  before = gl_kernel_draws(); gl_kernel_host_draws(host);
  q3_frame(w, h); glFinish(); gl_kernel_host_draws(host_after);
  assert(gl_kernel_draws() - before == queued && host_after[1] - host[1] == queued && host_after[0] == host[0]); /* reopened: back on the GPU */
  /* A device that never completes: eight losses without a completed frame
   * in between are a hang, the ninth is permanent (software for good). */
  lost_transient = lost_permanent = 0;
  gl_kernel_inject_wait_timeouts(64 * 9);
  for (unsigned f = 0; f < 32 && !lost_permanent; f++) { q3_frame(w, h); glFinish(); }
  gl_kernel_inject_wait_timeouts(0);
  printf("GL_Q3_SAVAGE_HANG lost_transient=%u lost_permanent=%u\n", lost_transient, lost_permanent);
  assert(lost_transient == 8 && lost_permanent == 1);
  renderer = (const char *)glGetString(GL_RENDERER);
  assert(renderer && !strstr(renderer, "render3d"));
  before = gl_kernel_draws();
  q3_frame(w, h); glFinish();
  assert(gl_kernel_draws() == before && glGetError() == GL_NO_ERROR);
  assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && DeleteDC(dc));
  free(pixels); free(reference); free(frame);
  gl_kernel_teardown(); gl_kernel_mode(640, 480); gl_hardware_native(0);
  puts("PASS fx-q3-savage: T23 982b2c54 refused states (scissor, 512x256/512x512, GL_CLAMP 32x32) drawn on the fake Savage, "
       "640x480 colour+D24S8 transfers sliced, a timed-out submit reopened (permanent=0), a hang retired after 8 losses");
}
#else
void gl_q3_savage(void) {}
#endif
