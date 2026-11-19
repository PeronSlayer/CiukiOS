/* Existing GDI and delegated-present boundaries. No device access.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <ciuki/present_abi.h>
#include "internal.h"
#include "mesa.h"
#include "../../../src/probes/win32_play/notify.h"
#include <w32/shims.h>
#ifndef W32_HOST_MODEL
extern void *W32API GetModuleHandleA(const char *);
extern void *W32API GetProcAddress(void *, const char *);
extern DWORD w32r_gate(DWORD, DWORD, DWORD, DWORD);
#endif
/* q3gl16: the lease tuple is USER's own struct dd_lease (one definition,
 * w32/display_lease.h). A private 7-word copy here outlived fx-hlplay-soft
 * round 4, which appended the surface format: USER wrote 8 words into a
 * 7-word stack object, the format (RGB565 = 2) landed on gl_mesa_lease's
 * saved ESI and gl_mesa_bind continued with c = 2 (trial machine: crash in
 * gl_hw_coherent, opengl32.dll+0xb155, esi=00000002). */
#include <w32/display_lease.h>
_Static_assert(sizeof(struct dd_lease) == DD_LEASE_WORDS * sizeof(uint32_t), "dd_lease words");
static struct {
  BOOL(W32API *target)(DWORD, DWORD *);
  BOOL(W32API *damage)(DWORD);
  int32_t(W32API *lease)(uintptr_t, DWORD, DWORD, DWORD, struct dd_lease *);
  void(W32API *release)(uintptr_t);
  void(W32API *presented)(DWORD, DWORD); /* fx-hlvideo, optional */
} user;
static struct {
  DWORD(W32API *presenter)(BOOL);
  DWORD(W32API *blocker)(BOOL);
  DWORD(W32API *ramp)(uint16_t *);
} gdi_gamma;
static void bind_gamma(void) {
  if (gdi_gamma.presenter && gdi_gamma.ramp)
    return;
#ifdef W32_HOST_MODEL
  /* Optional until q3run's GDI seam is integrated. Never pretend a missing
   * presenter supports device gamma; production uses optional export lookup. */
  extern DWORD W32API w32_gdi_gamma_presenter(BOOL) __attribute__((weak));
  extern DWORD W32API w32_gdi_gamma_blocker(BOOL) __attribute__((weak));
  extern DWORD W32API w32_gdi_gamma(uint16_t *) __attribute__((weak));
  gdi_gamma.presenter = w32_gdi_gamma_presenter;
  gdi_gamma.blocker = w32_gdi_gamma_blocker;
  gdi_gamma.ramp = w32_gdi_gamma;
#else
  void *m = GetModuleHandleA("gdi32.dll");
  if (!m)
    return;
  gdi_gamma.presenter = GetProcAddress(m, "w32_gdi_gamma_presenter");
  gdi_gamma.blocker = GetProcAddress(m, "w32_gdi_gamma_blocker");
  gdi_gamma.ramp = GetProcAddress(m, "w32_gdi_gamma");
#endif
}
static void bind_user(void) {
  if (user.target)
    return;
#ifdef W32_HOST_MODEL
  extern BOOL w32_user_gl_target(DWORD, DWORD *);
  extern BOOL w32_user_gl_damage(DWORD);
  extern int32_t w32_user_display_lease(uintptr_t, DWORD, DWORD, DWORD, struct dd_lease *);
  extern void w32_user_display_release(uintptr_t);
  extern void w32_user_display_presented(DWORD, DWORD) __attribute__((weak));
  user.target = w32_user_gl_target;
  user.damage = w32_user_gl_damage;
  user.lease = w32_user_display_lease;
  user.release = w32_user_display_release;
  user.presented = w32_user_display_presented;
#else
  void *m = GetModuleHandleA("user32.dll");
  if (!m)
    return;
  user.target = GetProcAddress(m, "w32_user_gl_target");
  user.damage = GetProcAddress(m, "w32_user_gl_damage");
  user.lease = GetProcAddress(m, "w32_user_display_lease");
  user.release = GetProcAddress(m, "w32_user_display_release");
  user.presented = GetProcAddress(m, "w32_user_display_presented");
#endif
}
int gl_target(HDC dc, unsigned *w, unsigned *h, unsigned *window) {
  DWORD dw = 0, dh = 0;
  *window = 0;
  bind_user();
  DWORD values[4];
  int result = user.target ? user.target(dc, values) : 0;
  if (result < 0)
    return 0;
  if (result) {
    *w = values[0];
    *h = values[1];
    *window = values[2];
    return 1;
  }
  if (!w32_gdi_gl_size(dc, &dw, &dh))
    return 0;
  *w = dw;
  *h = dh;
  return 1;
}
void gl_render_size(unsigned *w, unsigned *h) {
  const struct ciuki_w32_compat *p = w32_shim_current();
  if (!p || !(p->mask & W32_SHIM_BIT(W32_SH_DDRAW_SCALE)))
    return;
  unsigned width = p->width, height = p->height;
  if (!width && p->scale > 1) {
    width = *w / p->scale;
    height = *h / p->scale;
  }
  static const unsigned sizes[][2] = {
      {320, 240}, {400, 300}, {512, 384}, {640, 480}};
  for (unsigned i = 0; i < 4; i++)
    if (width == sizes[i][0] && height == sizes[i][1]) {
      *w = width;
      *h = height;
      return;
    }
}
void gl_release_present(struct gl_context *c) {
  bind_user();
  if (c->leased_window && user.release)
    user.release(c->leased_window);
  c->leased_window = 0;
  if (c->gamma_registered)
    gdi_gamma.presenter(FALSE);
  if(c->gamma_blocked && gdi_gamma.blocker) gdi_gamma.blocker(FALSE);
  c->gamma_blocked=0;
  c->gamma_registered = c->gamma_valid = 0;
}
void gl_prepare_present(struct gl_context *c, HDC dc) {
  if(c->mesa_private) { gl_mesa_gamma_block(c); return; }
  bind_user();
  DWORD values[4];
  if (user.target && user.target(dc, values) > 0 && values[3] && user.lease) {
    bind_gamma();
    if (!c->gamma_registered && gdi_gamma.presenter && gdi_gamma.ramp)
      c->gamma_registered = !!gdi_gamma.presenter(TRUE);
  } else if (c->gamma_registered || c->leased_window)
    gl_release_present(c);
}
void gl_mesa_gamma_block(struct gl_context *c) {
  bind_gamma();
  if(c->gamma_registered && gdi_gamma.presenter) gdi_gamma.presenter(FALSE);
  c->gamma_registered=c->gamma_valid=0;
  if(!c->gamma_blocked && gdi_gamma.blocker) {
    gdi_gamma.blocker(TRUE);c->gamma_blocked=1;
  }
}
/* fx-hlplay-gl round 2: why gl_mesa_lease found no lease (last call), for
 * the one record of a permanent software-provider choice (mesa.c). */
const char *gl_mesa_lease_refusal;
int gl_mesa_lease_error;
int gl_mesa_lease(struct gl_context *c,struct ciuki_w32_render3d_args *out) {
  bind_user(); DWORD values[4]={0,0,0,0};
  gl_mesa_lease_refusal="target"; gl_mesa_lease_error=0;
  if(!user.target || user.target(c->dc,values)<=0) return 0;
  /* USER's answer: not a top-level captionless popup, or a hidden one not
   * sized to the full-screen mode (user32 u32_gl_lease_eligible). */
  if(!values[3] || !user.lease) { gl_mesa_lease_refusal="window"; return 0; }
  struct dd_lease lease={0};
  int32_t e=user.lease(values[2],c->sw.width,c->sw.height,c->sw.rgb565?16:32,&lease);
  if(e || !lease.active) { gl_mesa_lease_refusal="refused"; gl_mesa_lease_error=e; return 0; }
  if(lease.width!=c->sw.width || lease.height!=c->sw.height) { gl_mesa_lease_refusal="size"; return 0; }
  /* q3gl16: a 16-bit DRM colour buffer is RGB565 (Mesa 7.11 savage_xmesa.c
   * savageCreateScreen/savageInitDriver: cpp 2 is r5g6b5, no 5:5:5 visual);
   * scanning it out on a x1r5g5b5 mode would show wrong colours. Such a
   * mode keeps the CPU provider, whose present packs 5:5:5. */
  if(dd_lease_555(&lease)) { gl_mesa_lease_refusal="format"; return 0; }
  gl_mesa_lease_refusal=0;
  c->leased_window=values[2];
  *out=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.token=lease.token,.generation=lease.generation,
      .width=lease.width,.height=lease.height,.format=c->sw.rgb565?16:32,.levels=c->depth_bits};
  return 1;
}
static int32_t display_call(struct ciuki_w32_display_args *a, const void *payload) {
#ifdef W32_HOST_MODEL
  extern int32_t gl_host_display_frame(struct ciuki_w32_display_args *, const void *);
  return gl_host_display_frame(a, payload);
#else
  (void)payload;
  return (int32_t)w32r_gate(CIUKI_SYS_W32, (DWORD)(uintptr_t)a, sizeof(*a), 0);
#endif
}
static int present_gamma(struct gl_context *c, const struct dd_lease *lease) {
  if (!c->gamma_registered)
    return 1;
  DWORD serial = gdi_gamma.ramp(0);
  if (c->gamma_valid && c->gamma_serial == serial && c->gamma_token == lease->token &&
      c->gamma_generation == lease->generation)
    return 1;
  uint16_t ramp[768];
  serial = gdi_gamma.ramp(ramp);
  struct ciuki_w32_display_args a = {.header = {1, sizeof(a), W32_DISPLAY, 0},
    .action = W32_DISPLAY_GAMMA, .token = lease->token, .generation = lease->generation,
    .address = (DWORD)(uintptr_t)ramp};
  if (display_call(&a, ramp) < 0 || a.error || !a.result)
    return 0;
  c->gamma_valid = 1;
  c->gamma_serial = serial;
  c->gamma_token = lease->token;
  c->gamma_generation = lease->generation;
  return 1;
}
static void display_size(unsigned *dw, unsigned *dh) {
#ifndef W32_HOST_MODEL
  struct ciuki_display_info info = {.version = CIUKI_DISPLAY_VERSION,
                                    .size = sizeof(info)};
  if ((int32_t)w32r_gate(CIUKI_SYS_DISPLAY, CIUKI_DISPLAY_QUERY,
                         (DWORD)(uintptr_t)&info, 0) >= 0) {
    *dw = info.width;
    *dh = info.height;
  } else {
    *dw = 0;
    *dh = 0;
  }
#else
  (void)dw;
  (void)dh;
#endif
}
BOOL W32API CiukiGLGetSizes(HDC dc, DWORD *values) {
  GL_GUARD;
  struct gl_context *c = gl_current();
  if (!c || c->dc != dc || !values || !gl_refresh_target(c, dc))
    return 0;
  values[0] = c->sw.width; values[1] = c->sw.height;
  values[2] = c->drawable_width; values[3] = c->drawable_height;
  unsigned dw = values[2], dh = values[3];
  display_size(&dw, &dh);
  values[4] = dw; values[5] = dh;
  return 1;
}
static void size_log(struct gl_context *c, unsigned dw, unsigned dh) {
  display_size(&dw, &dh);
  if (!c->census || c->logged_presents)
    return;
  char line[100] = "render=";
  unsigned used = w32_strlen(line),
           values[4] = {c->sw.width, c->sw.height, dw, dh};
  for (unsigned k = 0; k < 4; k++) {
    char n[12];
    unsigned len = 0, v = values[k];
    do {
      n[len++] = (char)('0' + v % 10);
      v /= 10;
    } while (v);
    while (len)
      line[used++] = n[--len];
    if (k == 0 || k == 2)
      line[used++] = 'x';
    else if (k == 1) {
      const char *text = " display=";
      while (*text)
        line[used++] = *text++;
    }
  }
  line[used] = 0;
  gl_debug_write(line, used);
}
struct frame_line { char data[240]; unsigned used; };
static void frame_text(struct frame_line *l, const char *text) {
  while (*text && l->used + 1 < sizeof(l->data)) l->data[l->used++] = *text++;
  l->data[l->used] = 0;
}
static void frame_number(struct frame_line *l, const char *key, uint64_t n) {
  frame_text(l, key);
  char text[24]; unsigned count = 0;
  do { text[count++] = (char)('0' + n % 10); n /= 10; } while (n);
  while (count) { char digit[2] = {text[--count], 0}; frame_text(l, digit); }
}
/* Opt-in with CIUKI_GL_CENSUS: this debug sink can wait for serial capacity.
 * Normal presentation must not call it, even when paths change every frame.
 * Counts distinguish queued provider draws from scalar draws;
 * path=gpu additionally proves completed provider presentation. */
static void frame_log(struct gl_context *c, unsigned path) {
  uint64_t completed = ++c->logged_presents;
  if (!c->census) return;
  if (c->logged_present_path == path && completed % 16 != 1) return;
  const char *const paths[] = {"none", "gpu", "lease-source", "lease-convert", "window"};
  struct frame_line l = {0};
  frame_text(&l, "GL_FRAME");
  frame_number(&l, " context=", c->handle);
  frame_number(&l, " frame=", completed);
  frame_number(&l, " hardware=", gl_hw_active(c));
  frame_number(&l, " gpu_queued=", c->hardware_draws);
  frame_number(&l, " cpu_draws=", c->software_draws);
  frame_number(&l, " fallbacks=", c->fallbacks);
  frame_text(&l, " path="); frame_text(&l, paths[path]);
  frame_number(&l, " width=", c->sw.width);
  frame_number(&l, " height=", c->sw.height);
  frame_number(&l, " depth=", c->depth_bits);
  frame_number(&l, " stencil=", c->stencil_bits);
  gl_debug_write(l.data, l.used);
  c->logged_present_path = path;
}
BOOL gl_present(struct gl_context *c, int front) {
  unsigned w, h, window;
  if (!gl_refresh_target(c, c->dc) || !gl_target(c->dc, &w, &h, &window))
    return 0;
  int mesa=gl_mesa_present(c,front);
  if(mesa>=0) return mesa;
  gl_hw_probe(c);
  const uint32_t *source = front ? c->front_color : c->back_color;
  bind_user();
  DWORD values[4];
  if (user.target && user.target(c->dc, values) > 0 && values[3]) {
    if (c->leased_window && c->leased_window != window)
      gl_release_present(c);
    gl_prepare_present(c, c->dc);
    if (!user.lease)
      return 0;
    /* A first lease may switch the display mode (Quake III's full screen),
     * which revokes the GPU copy with the old generation: make RAM coherent
     * once before it, then probe the new generation for a fresh context. */
    int first_lease = c->leased_window != window;
    if (first_lease) gl_hw_coherent(c);
    struct dd_lease lease = {0};
    if (user.lease(window, c->sw.width, c->sw.height, c->sw.rgb565 ? 16 : 32,
                   &lease) ||
        !lease.active)
      return 0;
    c->leased_window = window;
    if (first_lease) gl_hw_probe(c);
    if (lease.width != c->sw.width || lease.height != c->sw.height ||
        (lease.bpp != 16 && lease.bpp != 32) ||
        lease.pitch < c->sw.width * (lease.bpp / 8) || lease.pitch > 65536)
      return 0;
    if (!present_gamma(c, &lease))
      return 0;
    /* q3gl16: the GPU copy path writes RGB565 at 16 bpp; a 5:5:5 lease
     * takes the CPU copy below, which packs the lease's own layout. */
    int x555 = dd_lease_555(&lease);
    int gpu = front || x555 ? 0 : gl_hw_present(c, lease.token, lease.generation,
        lease.width, lease.height, lease.bpp, lease.pitch);
    if (gpu < 0) return 0;
    /* GPU frame: the attachments stay resident, nothing is read back. */
    if (gpu > 0) {
      if (user.presented) user.presented(lease.token, lease.generation); /* fx-hlvideo */
      play_notify("opengl32.dll","frame"); size_log(c, w, h); frame_log(c, 1); return 1;
    }
    gl_hw_sync(c);
    /* FRAME copies the complete source synchronously. A packed XRGB target
     * already has its exact byte layout; keep it alive under the GL lock
     * through the syscall instead of allocating/zeroing/copying it again. */
    uint8_t *copy = 0;
    const void *pixels = source;
    if (lease.bpp != 32 || lease.pitch != c->sw.width * 4) {
      copy = gl_alloc(lease.pitch * lease.height);
      if (!copy) return 0;
      pixels = copy;
    }
    /* fx-hlfix: whole-word stores and inline RGB565 packing; a call to the
     * out-of-line byte helpers per pixel cost several ms per 640x480 frame
     * (Half-Life's OpenGL renderer at 16 bpp on the copy path). */
    for (unsigned y = 0; copy && y < lease.height; y++) {
      const uint32_t *row = source + y * c->sw.width;
      uint8_t *out = copy + y * lease.pitch;
      if (lease.bpp == 32)
        for (unsigned x = 0; x < lease.width; x++) {
          uint32_t p = row[x];
          __builtin_memcpy(out + x * 4, &p, 4);
        }
      else if (x555)
        for (unsigned x = 0; x < lease.width; x++) {
          uint32_t p = row[x];
          uint16_t v = (uint16_t)(((p >> 9) & 0x7c00u) | ((p >> 6) & 0x3e0u) | ((p >> 3) & 31u));
          __builtin_memcpy(out + x * 2, &v, 2);
        }
      else
        for (unsigned x = 0; x < lease.width; x++) {
          uint32_t p = row[x];
          uint16_t v = (uint16_t)(((p >> 8) & 0xf800u) | ((p >> 5) & 0x7e0u) | ((p >> 3) & 31u));
          __builtin_memcpy(out + x * 2, &v, 2);
        }
    }
    struct ciuki_w32_display_args a = {.header = {1, sizeof(a), W32_DISPLAY, 0},
                                       .action = W32_DISPLAY_FRAME,
                                       .token = lease.token,
                                       .generation = lease.generation,
                                       .address = (DWORD)(uintptr_t)pixels};
    unsigned path = copy ? 3 : 2;
    int32_t result = display_call(&a, pixels);
    gl_dealloc(copy);
    if (result < 0 || a.error || !a.result)
      return 0;
    if (user.presented) user.presented(lease.token, lease.generation); /* fx-hlvideo */
    c->leased_window = window;
    play_notify("opengl32.dll","frame");
    size_log(c, w, h);
    frame_log(c, path);
    return 1;
  }
  /* LEASE(0) is synchronous: composition must be restored before PRESENT. */
  gl_hw_sync(c);
  gl_release_present(c);
  BITMAPINFO info = {.bmiHeader = {.biSize = 40,
                                   .biWidth = c->sw.width,
                                   .biHeight = -(LONG)c->sw.height,
                                   .biPlanes = 1,
                                   .biBitCount = 32}};
  if (!StretchDIBits(c->dc, 0, 0, w, h, 0, 0, c->sw.width, c->sw.height,
                     source, &info, DIB_RGB_COLORS, SRCCOPY))
    return 0;
  if (window && (!user.damage || !user.damage(c->dc)))
    return 0;
  /* Window swaps are counted by completed compositor pixels. PRESENT can
   * acknowledge covered/identical content without touching the screen. */
  size_log(c, w, h);
  frame_log(c, 4);
  return 1;
}
