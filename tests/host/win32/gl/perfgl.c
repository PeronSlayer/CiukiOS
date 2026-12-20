/* Production presentation: zero staging for packed XRGB, exact conversion and
 * failure semantics for all other layouts. SPDX-License-Identifier: MIT */
#include "../../../../sdk/win32/opengl32/internal.h"
#include "../gdi32/support.h"
#undef NDEBUG
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
extern HDC gl_test_dc;
extern pthread_t gl_test_owner;
extern unsigned gl_test_width, gl_test_height, gl_test_popup;
extern unsigned gl_test_pitch_padding, gl_test_failure;
extern const uint32_t *gl_test_expected_source;
extern unsigned gl_test_generation, gl_test_token, gl_test_lease, gl_test_observed_frames;
void gl_census_test_setting(const char *);
static unsigned samples;
static unsigned saturated;
static char last_sample[240];
static void diagnostic(void *opaque, const char *level, const char *module, const char *line) {
  (void)opaque; (void)level;
  assert(!strcmp(module, "opengl32.dll"));
  assert(!saturated); /* A full sink must never be entered without opt-in. */
  if (strncmp(line, "GL_FRAME ", 9)) return;
  assert(strlen(line) < sizeof(last_sample));
  strcpy(last_sample, line); samples++;
}
static pthread_mutex_t rendezvous=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static unsigned pause_read, read_paused, competitor_waiting, read_release, competitor_done, revoke_mode;
static HGLRC competing_context;
static void (*original_wait)(void *,volatile uint32_t *,uint32_t);
static void competing_wait(void *opaque,volatile uint32_t *word,uint32_t value) {
  assert(!pthread_mutex_lock(&rendezvous));
  competitor_waiting=1; assert(!pthread_cond_broadcast(&changed));
  assert(!pthread_mutex_unlock(&rendezvous));
  original_wait(opaque,word,value);
}
void gl_perfgl_read_pause(void) {
  if (!pause_read) return;
  assert(!pthread_mutex_lock(&rendezvous));
  read_paused=1; assert(!pthread_cond_broadcast(&changed));
  while (!read_release) assert(!pthread_cond_wait(&changed,&rendezvous));
  assert(!competitor_done);
  assert(!pthread_mutex_unlock(&rendezvous));
}
static void *compete(void *unused) {
  (void)unused;
  assert(!pthread_mutex_lock(&rendezvous));
  while (!read_paused) assert(!pthread_cond_wait(&changed,&rendezvous));
  assert(!pthread_mutex_unlock(&rendezvous));
  /* Deletion would free the very attachment being read. It must wait for
   * GL_GUARD, then refuse because the context is current on the swap thread. */
  assert(!wglDeleteContext(competing_context));
  assert(!pthread_mutex_lock(&rendezvous)); competitor_done=1;
  assert(!pthread_mutex_unlock(&rendezvous));
  return 0;
}
static void *release_read(void *unused) {
  (void)unused;
  assert(!pthread_mutex_lock(&rendezvous));
  while (!competitor_waiting) assert(!pthread_cond_wait(&changed,&rendezvous));
  assert(read_paused && !competitor_done);
  if (revoke_mode==1) gl_test_generation++;
  if (revoke_mode==2) { gl_test_lease=0; gl_test_token++; gl_test_generation++; }
  read_release=1; assert(!pthread_cond_broadcast(&changed));
  assert(!pthread_mutex_unlock(&rendezvous));
  return 0;
}
static void paused_swaps(struct gl_context *c,HDC dc,HGLRC rc,struct w32_services *services) {
  original_wait=services->wait_word; services->wait_word=competing_wait;
  competing_context=rc;
  for (revoke_mode=0;revoke_mode<3;revoke_mode++) {
    assert(SwapBuffers(dc)); /* renew after previous generation/revoke */
    c->back_color[0]^=0x123456;
    uint32_t front=c->front_color[0],back=c->back_color[0];
    unsigned completed=gl_test_observed_frames,logged=samples;
    pause_read=1; read_paused=competitor_waiting=read_release=competitor_done=0;
    pthread_t competitor,controller;
    assert(!pthread_create(&competitor,0,compete,0));
    assert(!pthread_create(&controller,0,release_read,0));
    assert(SwapBuffers(dc)==(revoke_mode==0));
    assert(!pthread_join(controller,0) && !pthread_join(competitor,0));
    pause_read=0;
    assert(read_paused && competitor_waiting && competitor_done);
    assert(c->back_color[0]==back && c->front_color[0]==(revoke_mode ? front : back));
    assert(gl_test_observed_frames==completed+!revoke_mode);
    if (revoke_mode) assert(samples==logged);
  }
  services->wait_word=original_wait;
  assert(SwapBuffers(dc)); /* leave a valid lease for ordinary cleanup */
  puts("PASS perfgl paused direct-source swap: competing deletion waits, stable source, revoke/generation rejects stale completion");
}
void gl_perfgl_tests(void) {
  struct w32_services services = *w32_get_services();
  services.diagnostic = diagnostic; test_services_override = &services;
  for (unsigned format = 0; format < 2; format++) {
    unsigned bits = format ? 16 : 32;
    uint32_t pixels[16 * 16] = {0};
    struct w32_dib dib = test_dib(pixels, 16, 16, 32, 0, 1);
    HDC dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    PIXELFORMATDESCRIPTOR p = {.nSize=40, .nVersion=1,
      .dwFlags=PFD_DOUBLEBUFFER|PFD_SUPPORT_OPENGL, .cColorBits=bits, .cDepthBits=16};
    assert(dc && SetPixelFormat(dc, ChoosePixelFormat(dc, &p), &p));
    gl_test_dc=dc; gl_test_owner=pthread_self();
    gl_test_width=gl_test_height=16; gl_test_popup=1;
    HGLRC rc = wglCreateContext(dc);
    assert(rc && wglMakeCurrent(dc, rc));
    struct gl_context *c = gl_current(); assert(c && !gl_hw_active(c));
    /* A saturated sink is unreachable by default, including rapid path
     * changes. The assertion in diagnostic models a queue with no capacity. */
    saturated=1;
    struct timespec begin,end; assert(!clock_gettime(CLOCK_MONOTONIC,&begin));
    for (unsigned i=0;i<64;i++) {
      gl_test_pitch_padding=(i&1)*8;
      assert(SwapBuffers(dc));
    }
    assert(!clock_gettime(CLOCK_MONOTONIC,&end));
    assert((end.tv_sec-begin.tv_sec)*1000000000LL+end.tv_nsec-begin.tv_nsec<2000000000LL);
    saturated=0; gl_test_pitch_padding=0;
    gl_census_test_setting("10000"); gl_census_open(c); gl_census_test_setting(0);
    assert(c->census);
    c->logged_presents=c->logged_present_path=0;
    assert(SwapBuffers(dc)); /* bind optional interfaces before fault injection */
    for (unsigned i = 0; i < 256; i++) c->back_color[i] = 0xff123456u + i * 7919u;
    gl_test_expected_source=c->back_color;
    for (unsigned padding = 0; padding <= 8; padding += 8) {
      gl_test_pitch_padding=padding;
      if (bits==32 && !padding) test_fail_after=0;
      unsigned before=samples;
      assert(SwapBuffers(dc)); /* packed 32-bit must work with no allocation */
      test_fail_after=-1;
      assert(!memcmp(c->back_color,c->front_color,256*4));
      unsigned changed=bits==32 && padding;
      assert(samples==before+changed);
      assert(strstr(last_sample, bits==32 && !padding ? "path=lease-source" : "path=lease-convert"));
      if (bits!=32 || padding) {
        /* fx-glcost: the converting path keeps its copy buffer between
         * frames, so a further swap allocates nothing; only a first or a
         * larger frame allocates, and that allocation failing fails it. */
        test_fail_after=0;
        assert(SwapBuffers(dc) && !memcmp(c->back_color,c->front_color,256*4));
        gl_present_copy_release();
        assert(!SwapBuffers(dc));
        test_fail_after=-1;
      }
      gl_test_failure=1;
      c->back_color[0]^=0xffffffu;
      uint32_t front=c->front_color[0];
      assert(!SwapBuffers(dc) && c->front_color[0]==front && samples==before+changed);
      gl_test_failure=0;
      assert(SwapBuffers(dc));
      assert(!memcmp(c->back_color,c->front_color,256*4));
    }
    assert(strstr(last_sample,"hardware=0") && strstr(last_sample,"gpu_queued=0"));
    gl_test_pitch_padding=0;
    if (bits==32) paused_swaps(c,dc,rc,&services);
    gl_test_expected_source=0; gl_test_pitch_padding=0;
    unsigned before=samples;
    for (unsigned i=0;i<40;i++) assert(gl_present(c,1));
    assert(samples>=before+2 && samples<=before+4); /* front flushes are throttled too */
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && DeleteDC(dc));
    gl_test_dc=0; gl_test_popup=0;
  }
  test_services_override=0;
  puts("PASS perfgl: allocation-free packed XRGB, padded/565 conversion, stable source, failed swap preserves front, opt-in path records, saturated sink bypassed");
}
