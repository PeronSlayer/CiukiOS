/* Value-only USER/kernel boundaries; present.c itself runs its production path.
 * SPDX-License-Identifier: MIT */
#include <w32/opengl32.h>
#include <w32/shims.h>
#include <ciuki/present_abi.h>
#include <assert.h>
#include <pthread.h>
#include <string.h>
/* q3gl16: USER's real lease tuple (8 words, surface format last). */
#include <w32/display_lease.h>
struct ciuki_w32_compat gl_test_compat;
HDC gl_test_dc;
unsigned gl_test_width, gl_test_height, gl_test_popup, gl_test_dead;
unsigned gl_test_lease, gl_test_releases, gl_test_damage, gl_test_failure;
unsigned gl_test_generation=12, gl_test_token=11;
unsigned gl_test_gamma_presenters, gl_test_gamma_updates, gl_test_gamma_serial;
unsigned gl_test_gamma_failure, gl_test_frames;
unsigned gl_test_observed_frames;
unsigned gl_test_pitch_padding;
const uint32_t *gl_test_expected_source;
static unsigned frame_bpp, frame_pitch, frame_width, frame_height;
void w32_diag(const char *event,const char *module,const char *detail)
{
  if (!strcmp(event,"play") && !strcmp(module,"opengl32.dll") && !strcmp(detail,"frame"))
    gl_test_observed_frames++;
}
unsigned *gl_test_frame_pixel;
uint16_t gl_test_gamma_ramp[768];
#ifndef GL_TEST_NO_GAMMA
DWORD W32API w32_gdi_gamma_presenter(BOOL on) {
  if (on) gl_test_gamma_presenters++;
  else { assert(gl_test_gamma_presenters); gl_test_gamma_presenters--; }
  return gl_test_gamma_presenters;
}
DWORD W32API w32_gdi_gamma(uint16_t *out) {
  if (out) memcpy(out, gl_test_gamma_ramp, sizeof(gl_test_gamma_ramp));
  return gl_test_gamma_serial;
}
#endif
pthread_t gl_test_owner;
const struct ciuki_w32_compat *w32_shim_current(void) { return &gl_test_compat; }
BOOL w32_user_gl_target(DWORD dc, DWORD *v) {
  if (dc != gl_test_dc) return 0;
  if (gl_test_dead) return -1;
  v[0] = gl_test_width; v[1] = gl_test_height; v[2] = 7; v[3] = gl_test_popup;
  return pthread_equal(pthread_self(), gl_test_owner) ? 1 : -1;
}
BOOL w32_user_gl_damage(DWORD dc) {
  assert(dc == gl_test_dc && !gl_test_lease);
  gl_test_damage++;
  return !gl_test_failure && !gl_test_dead;
}
int32_t w32_user_display_lease(uintptr_t w, DWORD x, DWORD y, DWORD bpp, struct dd_lease *l) {
  assert(w == 7);
  /* A grant may switch the display mode (kernel fixture, f7-15 review). */
  extern void gl_test_lease_hook(void) __attribute__((weak));
  if (!gl_test_lease && gl_test_lease_hook) gl_test_lease_hook();
  frame_bpp = bpp; frame_width = x; frame_height = y;
  frame_pitch = x * (bpp / 8) + gl_test_pitch_padding;
  *l = (struct dd_lease){1, gl_test_token, gl_test_generation, x, y, bpp, frame_pitch,bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};
  gl_test_lease = 1;
  return 0;
}
void w32_user_display_release(uintptr_t w) {
  assert(w == 7 && gl_test_lease);
  gl_test_lease = 0; gl_test_releases++;
}
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) {
  assert(gl_test_lease && p && a->token == gl_test_token && a->generation == gl_test_generation);
  assert(a->header.operation == W32_DISPLAY && a->header.size == sizeof(*a));
  if (a->action == W32_DISPLAY_GAMMA) {
    assert(!memcmp(p, gl_test_gamma_ramp, sizeof(gl_test_gamma_ramp)));
    gl_test_gamma_updates++;
    if (gl_test_gamma_failure == 1) return -1;
    if (gl_test_gamma_failure == 2) { a->error=5; return 0; }
    if (gl_test_gamma_failure == 3) return 0;
    a->result=1;
    return 0;
  }
  assert(a->action == W32_DISPLAY_FRAME);
  if (gl_test_expected_source) {
    const uint8_t *bytes = p;
    assert((p == gl_test_expected_source) == (frame_bpp == 32 && !gl_test_pitch_padding));
    assert(a->address == (DWORD)(uintptr_t)p);
    for (unsigned y = 0; y < frame_height; y++) {
      if (y==frame_height/2) {
        extern void gl_perfgl_read_pause(void);
        gl_perfgl_read_pause();
        /* Model the synchronous kernel's revalidation before each band. */
        if (!gl_test_lease || a->token!=gl_test_token || a->generation!=gl_test_generation) {
          a->error=5; return -1;
        }
      }
      for (unsigned x = 0; x < frame_width; x++) {
        uint32_t rgb = gl_test_expected_source[y * frame_width + x], actual = 0;
        memcpy(&actual, bytes + y * frame_pitch + x * (frame_bpp / 8), frame_bpp / 8);
        uint32_t expected = frame_bpp == 32 ? rgb :
          ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x7e0) | ((rgb >> 3) & 31);
        assert(actual == expected);
      }
      for (unsigned x = frame_width * (frame_bpp / 8); x < frame_pitch; x++)
        assert(!bytes[y * frame_pitch + x]);
    }
  }
  if (gl_test_frame_pixel) memcpy(gl_test_frame_pixel, p, sizeof(*gl_test_frame_pixel));
  gl_test_frames++;
  a->result = !gl_test_failure;
  return gl_test_failure ? -1 : 0;
}
