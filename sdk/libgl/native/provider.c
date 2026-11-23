/* Native render3d provider: the shared provider body (sdk/win32/opengl32/
 * provider.inc) over the copied W32_RENDER3D record of CIUKI_SYS_W32, which
 * the kernel accepts from native processes since f7-14. The capability
 * query is cached per frame so an unqualified machine pays one copied query
 * per frame, not per GL call. SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef CIUKI_GL_HOST_MODEL
/* The kernel ABI header spells these for the SDK; the host libc had them. */
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#endif
#include "../../win32/opengl32/internal.h"
#include "../../win32/opengl32/encode.h"
#include "../../win32/opengl32/admission.h"
#include "../include/ciuki/gl.h"
#ifndef CIUKI_GL_HOST_MODEL
#include <ciuki/runtime.h>
#endif
unsigned ciuki_gl_native_policy(void);
/* Per-frame capability cache: the engine probes at every call. A failed
 * exchange drops it, so the backend's revocation check after that failure
 * (a new display generation is not a hardware failure, f7-15) sees the
 * kernel's current answer instead of this frame's cached one. */
static struct { int valid, result; struct gl_hw_format format; struct gl_hw_caps caps; } cache;
static int exchange(struct ciuki_w32_render3d_args *a, void *payload) {
  a->header = (struct ciuki_w32_header){1, sizeof(*a), W32_RENDER3D, 0};
  a->result = a->error = 0;
  int e;
#ifdef CIUKI_GL_HOST_MODEL
  extern int ciuki_gl_host_exchange(struct ciuki_w32_render3d_args *, void *) __attribute__((weak));
  e = ciuki_gl_host_exchange ? ciuki_gl_host_exchange(a, payload) : -ENOSYS;
#else
  a->address = (uint32_t)(uintptr_t)payload;
  e = (int)ciuki_syscall(CIUKI_SYS_W32, (uint32_t)(uintptr_t)a, sizeof(*a), 0, 0, 0, 0);
  e = e < 0 ? e : a->error ? -(int)a->error : a->result ? 0 : -EIO;
#endif
  if (e) cache.valid = 0;
  return e;
}
static int gl_provider_exchange(struct ciuki_w32_render3d_args *a, void *payload) { return exchange(a, payload); }
static void *provider_alloc(unsigned n) { return calloc(1, n); }
static void provider_free(void *p, unsigned n) { (void)n; free(p); }
#define GL_PROVIDER_ALLOC(n) provider_alloc(n)
#define GL_PROVIDER_FREE(p,n) provider_free(p,n)
#define GL_PROVIDER_COPY(d,s,n) memcpy(d,s,n)
#define GL_PROVIDER_ZERO(p,n) memset(p,0,n)
#ifndef CIUKI_GL_HOST_MODEL
/* fx-q3-savage: 1 ms between back-pressure retries (provider.inc). */
#define GL_PROVIDER_PAUSE() ((void)ciuki_syscall(CIUKI_SYS_SLEEP_MS, 1, 0, 0, 0, 0, 0))
#endif
#include "../../win32/opengl32/provider.inc"

void ciuki_gl_native_frame(void) { cache.valid = 0; }
/* The last answered capability generation (the cache is dropped per frame). */
unsigned ciuki_gl_native_generation(void) { return cache.result ? cache.caps.generation : 0; }
static int cached_query(unsigned dc, const struct gl_hw_format *f, struct gl_hw_caps *out) {
  if (ciuki_gl_native_policy() == CIUKI_GL_BACKEND_SOFTWARE) return 0;
  if (!cache.valid || memcmp(&cache.format, f, sizeof(*f))) {
    cache.format = *f;
    cache.result = query(dc, f, &cache.caps);
    /* fx-glqual: a transient answer (the mode's admission still in
     * progress) is never kept for the frame; the next call asks again. */
    cache.valid = cache.result || (cache.caps.query_error != GL_HW_QUERY_BUSY &&
                                   cache.caps.query_error != GL_HW_QUERY_TIMEOUT);
  }
  if (cache.result) *out = cache.caps;
  else out->query_error = cache.caps.query_error;
  return cache.result;
}
int ciuki_gl_native_available(const struct gl_hw_format *f) {
  struct gl_hw_caps caps;
  cache.valid = 0;
  return cached_query(0, f, &caps);
}
static const struct gl_hw_driver native_provider = {GL_HW_VERSION, sizeof(native_provider), cached_query,
  open_provider, close_provider, accept, load, read_provider, texture, free_texture, submit, finish_provider, present,
  read_presented, waits_provider, present_window};
const struct gl_hw_driver *ciuki_gl_native_render3d(unsigned version) {
  return version == GL_HW_VERSION ? &native_provider : 0;
}
