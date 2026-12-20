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
  int32_t(W32API *gl_window)(DWORD, DWORD, DWORD *); /* fx-glwindow, optional */
  BOOL(W32API *display_mode)(DWORD *);               /* fx-gpuhist round 21: width, height, bpp of the desktop, optional */
  BOOL(W32API *display_caps)(DWORD *);               /* round 22: the same of the physical desktop (user32 w32_user_display_caps), optional */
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
  extern int32_t w32_user_gl_window(DWORD, DWORD, DWORD *) __attribute__((weak));
  extern BOOL w32_user_display_mode(DWORD *) __attribute__((weak));
  extern BOOL w32_user_display_caps(DWORD *) __attribute__((weak));
  user.gl_window = w32_user_gl_window;
  user.display_mode = w32_user_display_mode;
  user.display_caps = w32_user_display_caps;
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
  user.gl_window = GetProcAddress(m, "w32_user_gl_window");
  user.display_mode = GetProcAddress(m, "w32_user_display_mode");
  user.display_caps = GetProcAddress(m, "w32_user_display_caps");
#endif
}
/* fx-gpuhist round 21: the desktop's mode (width, height, bits per pixel) as USER reports it; 0 when USER has none.
 * Round 22 (a defect of round 21, found while writing decision 3): user32's w32_user_display_mode is only the full-screen
 * mode THIS process set with ChangeDisplaySettings (it answers 0 for an ordinary window process), so the desktop's own
 * mode is the physical one programs see, w32_user_display_caps (what GetDeviceCaps answers: width, height, bpp with 24
 * and 32 as 32); the process's own mode is the fallback for a host seam that has no caps export. */
int gl_screen_mode(DWORD *out) {
  bind_user();
  return (user.display_caps && user.display_caps(out)) || (user.display_mode && user.display_mode(out));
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
/* fx-glwindow: the window's GPU region goes back to RAM composition. */
static void gpu_window_release(struct gl_context *c) {
  if (c->gpu_window_state && user.gl_window) (void)user.gl_window(c->dc, 0, 0);
  c->gpu_window_state = c->gpu_window_handle = c->gpu_window_generation = 0;
}
/* fx-modeseam round 2: these records sit on the presentation path, which
 * writes telemetry only when the GL census is opted in (fx-t23-perfgl:
 * non-blocking presentation telemetry, tests/host/win32/gl/perfgl.c). Every
 * lease is still recorded by USER ([user32] display phase=lease), the desktop
 * ([win32] display transition=...) and the kernel ([display] mode-switch). */
static void display_call_record(const struct gl_context *c,const char *api,uintptr_t window,DWORD token,DWORD generation) {
  if(!c->census) return;
  char line[160],*p=line;
  const char *names[]={"[wgl] display-call api="," hwnd="," token="," generation="};
  DWORD values[]={(DWORD)window,token,generation};
  for(unsigned i=0;i<4;i++) {
    for(const char *q=names[i];*q && p<line+sizeof(line)-1;q++) *p++=*q;
    if(!i){for(const char *q=api;*q && p<line+sizeof(line)-1;q++) *p++=*q;}
    else {
      char digits[10];unsigned n=0;DWORD v=values[i-1];
      do{digits[n++]=(char)('0'+v%10);v/=10;}while(v);
      while(n && p<line+sizeof(line)-1)*p++=digits[--n];
    }
  }
  *p=0;gl_debug_write(line,(unsigned)(p-line));
}
/* fx-glcost: the CPU present's packed copy of a frame (a 16 bpp lease, or
 * a pitch other than the back buffer's) is kept between frames and grown to
 * the largest frame, as the Mesa glue keeps its staging buffer
 * (sdk/mesa/device.c cm_device_staging). Each present used to allocate and free
 * it: 600 KiB at 640x480x16, a block above the heap's large-block threshold
 * (Wine 10.0 ntdll/heap.c HEAP_MIN_LARGE_BLOCK_SIZE, about 508 KiB), so a
 * W32_VM_ALLOC, a W32_VM_FREE and a demand-zero fault per page every frame.
 * Used under the GL lock only; released with the presentation. */
static uint8_t *present_copy;
static unsigned present_copy_bytes;
static uint8_t *present_copy_get(unsigned bytes) {
  if (bytes > present_copy_bytes) {
    gl_dealloc(present_copy);
    present_copy = gl_alloc(bytes);
    present_copy_bytes = present_copy ? bytes : 0;
  }
  return present_copy;
}
void gl_present_copy_release(void) {
  gl_dealloc(present_copy);
  present_copy = 0;
  present_copy_bytes = 0;
}
void gl_release_present(struct gl_context *c) {
  bind_user();
  /* Only the full-screen (leased) context owns the shared copy buffer; a
   * windowed context closing must not bring back the per-frame allocation. */
  if (c->leased_window) gl_present_copy_release();
  gpu_window_release(c);
  if (c->leased_window && user.release) {
    display_call_record(c,"release-present",c->leased_window,0,0);
    user.release(c->leased_window);
  }
  c->leased_window = 0;
  if (c->gamma_registered)
    gdi_gamma.presenter(FALSE);
  if(c->gamma_blocked && gdi_gamma.blocker) gdi_gamma.blocker(FALSE);
  c->gamma_blocked=0;
  c->gamma_registered = c->gamma_valid = c->gamma_hw_refused = 0;
}
void gl_prepare_present(struct gl_context *c, HDC dc) {
  /* fx-d3dsav round 2: a Mesa context decides on its lease (gl_mesa_bind). */
  if(c->mesa_private) return;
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
static int32_t display_call(struct ciuki_w32_display_args *a, const void *payload);
/* The current GDI ramp to the lease TOKEN/GENERATION (FIRST: 0 software
 * correction of CPU frames, W32_DISPLAY_GAMMA_HARDWARE the colormap). */
static int gamma_send(struct gl_context *c, uint32_t token, uint32_t generation, uint32_t first) {
  uint16_t ramp[768];
  DWORD serial = gdi_gamma.ramp(ramp);
  struct ciuki_w32_display_args a = {.header = {1, sizeof(a), W32_DISPLAY, 0},
    .action = W32_DISPLAY_GAMMA, .token = token, .generation = generation,
    .address = (DWORD)(uintptr_t)ramp, .first = first};
  if (display_call(&a, ramp) < 0 || a.error || !a.result)
    return 0;
  c->gamma_valid = 1;
  c->gamma_serial = serial;
  c->gamma_token = token;
  c->gamma_generation = generation;
  return 1;
}
/* fx-d3dsav round 2 (lead decision 4): a Mesa GPU context scans its frames
 * out directly, so only a ramp in the display hardware can correct them.
 * Windows 98 offers SetDeviceGammaRamp "only on display devices that support
 * gamma ramps in hardware" (GDI); X.Org programs that hardware through the
 * driver's LoadPalette (xf86cmap.c with CMAP_PALETTED_TRUECOLOR, the S3
 * Savage colormap: savage_driver.c SavageLoadPalette). When the family has
 * that path (cm_driver.lease_gamma) and the kernel accepts the ramp on this
 * full-screen lease (W32_DISPLAY_GAMMA_HARDWARE: a 32 bpp lease set by the
 * native provider), the context registers as GDI's device-ramp presenter
 * and sends every new ramp (serial) and the ramp after every new grant
 * (token/generation; the kernel resets the colormap ramp with the lease);
 * otherwise it blocks device gamma, as before, and the program keeps its
 * own software gamma. A windowed region (fx-glwindow) is composed with the
 * rest of the screen under one colormap and has no device ramp. */
void gl_mesa_gamma_lease(struct gl_context *c, uint32_t token, uint32_t generation, int family) {
  bind_gamma();
  if (!family || c->mesa_window || !gdi_gamma.presenter || !gdi_gamma.ramp) {
    gl_mesa_gamma_block(c);
    return;
  }
  if (c->gamma_hw_refused && c->gamma_token == token && c->gamma_generation == generation)
    return;
  if (c->gamma_registered && c->gamma_valid && c->gamma_token == token &&
      c->gamma_generation == generation && c->gamma_serial == gdi_gamma.ramp(0))
    return;
  if (!gamma_send(c, token, generation, W32_DISPLAY_GAMMA_HARDWARE)) {
    gl_mesa_gamma_block(c);
    c->gamma_hw_refused = 1;
    c->gamma_token = token;
    c->gamma_generation = generation;
    return;
  }
  c->gamma_hw_refused = 0;
  if (c->gamma_blocked && gdi_gamma.blocker) {
    gdi_gamma.blocker(FALSE);
    c->gamma_blocked = 0;
  }
  if (!c->gamma_registered)
    c->gamma_registered = !!gdi_gamma.presenter(TRUE);
}
/* fx-hlplay-gl round 2: why gl_mesa_lease found no lease (last call), for
 * the one record of a permanent software-provider choice (mesa.c). */
const char *gl_mesa_lease_refusal;
int gl_mesa_lease_error;
/* Round 22: a window's hardware frame is copied into the desktop's boxes at the desktop's own depth (no conversion), so a
 * 16-bit context needs a 16-bit desktop whose family renders it (gl_mesa_window_16bit_family), and a 32-bit one must not
 * meet a 16-bit desktop (its XRGB8888 plane cannot be copied onto a 16 bpp screen: the kernel refuses that swap). A desktop
 * whose mode USER does not report keeps the 32-bit window branch as before. */
static int gl_mesa_window_depth_ok(struct gl_context *c) {
  DWORD mode[4]={0,0,0,0};
  if(c->sw.rgb565) return gl_mesa_window_16bit_family(c);
  return !(gl_screen_mode(mode) && mode[2]==16);
}
int gl_mesa_lease(struct gl_context *c,struct ciuki_w32_render3d_args *out) {
  bind_user(); DWORD values[4]={0,0,0,0};
  struct ciuki_w32_render3d_args *args_out=out;
  gl_mesa_lease_refusal="target"; gl_mesa_lease_error=0;
  if(!user.target || user.target(c->dc,values)<=0) return 0;
  /* USER's answer: not a top-level captionless popup, or a hidden one not
   * sized to the full-screen mode (user32 u32_gl_lease_eligible). */
  if(!values[3] || !user.lease) {
    /* fx-glwindow: a window's GPU region authorises the DRM client instead
     * of a lease (the X.Org DRI1 drawable); its region is the GL target. */
    DWORD out[4]={0,0,0,0};
    /* fx-gpuhist round 21 (lead decision 1): a 15/16-bit desktop takes the window branch for a family whose
     * hardware renders at the desktop's own depth and format (the kernel admits no other 16-bit mode for it:
     * gl_module_family_555, as Windows 98's ViRGE and Riva 128 ICDs drew windows at the desktop depth). The
     * request names the context's format, 16 there. A family that does not say so keeps the software provider. */
    if(user.gl_window && values[0]==c->sw.width && values[1]==c->sw.height &&
       gl_mesa_window_depth_ok(c) &&
       !user.gl_window(c->dc,1,out) && out[0] && out[2]==c->sw.width && out[3]==c->sw.height) {
      gl_mesa_lease_refusal=0; c->mesa_window=1;
      *args_out=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.token=out[0],
          .generation=out[1],.width=out[2],.height=out[3],.format=c->sw.rgb565?16:32,.levels=c->depth_bits};
      return 1;
    }
    gl_mesa_lease_refusal="window"; return 0;
  }
  c->mesa_window=0;
  struct dd_lease lease={0};
  int32_t e=user.lease(values[2],c->sw.width,c->sw.height,c->sw.rgb565?16:32,&lease);
  if(e || !lease.active) { gl_mesa_lease_refusal="refused"; gl_mesa_lease_error=e; return 0; }
  if(lease.width!=c->sw.width || lease.height!=c->sw.height) { gl_mesa_lease_refusal="size"; return 0; }
  /* q3gl16: a 16-bit DRM colour buffer is RGB565 (Mesa 7.11 savage_xmesa.c
   * savageCreateScreen/savageInitDriver: cpp 2 is r5g6b5, no 5:5:5 visual),
   * and until fx-gpuhist round 25 a x1r5g5b5 mode kept the CPU provider
   * (round 17: except for a 5:5:5 family, the Riva 128 and the ViRGE).
   * Round 25 (lead decision 5): the kernel converts a frame whose layout is
   * not the mode's after the family's present, as the X server composites
   * differing formats through pixman (drm.c drm_present_convert), so the
   * lease is no longer refused here; the family's DRM OPEN stays the
   * authority on the modes its owner qualifies for. */
  gl_mesa_lease_refusal=0;
  if(c->leased_window!=values[2])display_call_record(c,"mesa-lease",values[2],lease.token,lease.generation);
  c->leased_window=values[2];
  *out=(struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.token=lease.token,.generation=lease.generation,
      .width=lease.width,.height=lease.height,.format=c->sw.rgb565?16:32,.levels=c->depth_bits};
  return 1;
}
/* fx-hlreturn: a Mesa frame is on the leased screen. USER decides from this
 * whether the screen is the program's renderer's or still GDI's (display.c
 * app_frames), and gl_present reported only the frames it presented itself:
 * a Mesa context's swap returned before that, for every family. GDI then
 * went on composing the whole lease: hiding the menu under the game wrote
 * the menu's 640x480 rectangle black over the first frame (trial hl184.log
 * 4645-4660, path=direct-damage bytes=614400), and showing it again wrote
 * it once more (9335). */
void gl_lease_presented(DWORD token, DWORD generation) {
  bind_user();
  if (user.presented) user.presented(token, generation);
}
void gl_mesa_window_swapping(struct gl_context *c) {
  bind_user();
  if (user.gl_window) (void)user.gl_window(c->dc, 2, 0);
}
/* fx-d3dsav round 5 (lead decision 2026-11-23 02:20 item 1): the kernel
 * refused the window drawable's DRM client (EOPNOTSUPP: the family's kernel
 * driver presents no windows, core/display_drawable.c; or any other final
 * OPEN answer). The HGLRC stays on the software provider for good
 * (gl_mesa_bind), whose frames reach the window through the RAM
 * composition of the window manager (gl_present: StretchDIBits + damage),
 * so the GPU region the lease step asked for is given back at once (USER
 * action 0) instead of staying granted and unused, and the provider record
 * names the refusal. */
void gl_mesa_window_refused(struct gl_context *c, int error) {
  bind_user();
  if (c->mesa_window && user.gl_window) (void)user.gl_window(c->dc, 0, 0);
  c->mesa_window = 0;
  gl_mesa_lease_refusal = "window-open";
  gl_mesa_lease_error = error;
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
  return gamma_send(c, lease->token, lease->generation, 0);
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
  const char *const paths[] = {"none", "gpu", "lease-source", "lease-convert", "window", "gpu-window"};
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
/* fx-glwindow: a hardware context in a window swaps on the GPU into the
 * window's region (the Windows 98 ICD / X.Org DRI1 model: the back buffer
 * stays in VRAM, the swap copies it to the visible part of the window), not
 * by reading colour and depth back for StretchDIBits. 1 when the frame was
 * swapped; 0 leaves this frame (and the window) to the RAM path. */
static int gpu_window_swap(struct gl_context *c, unsigned w, unsigned h) {
  if (!user.gl_window || c->gpu_window_off || !gl_hw_active(c) || c->sw.width != w || c->sw.height != h ||
      c->sw.rgb565) {
    if (c->gpu_window_state) gpu_window_release(c);
    return 0;
  }
  DWORD out[4] = {0, 0, 0, 0};
  /* Cached while the region keeps its place and size in the window. */
  if (user.gl_window(c->dc, 1, out) || out[2] != w || out[3] != h || !out[0]) {
    gpu_window_release(c); c->gpu_window_off = 1; return 0;
  }
  if (!c->gpu_window_state) c->gpu_window_state = 1;
  c->gpu_window_handle = out[0]; c->gpu_window_generation = out[1]; c->gpu_window_w = w; c->gpu_window_h = h;
  unsigned result[4];
  int gpu = gl_hw_present_window(c, c->gpu_window_handle, c->gpu_window_generation, w, h, result);
  if (gpu > 0) {
    if (c->gpu_window_state == 1 && !user.gl_window(c->dc, 2, 0)) c->gpu_window_state = 2;
    play_notify("opengl32.dll","frame"); size_log(c, w, h); frame_log(c, 5);
    return 1;
  }
  /* -ENODEV: a mode change; USER learns the new generation from the desktop. */
  if (gpu != -ENODEV) { gpu_window_release(c); c->gpu_window_off = 1; }
  return 0;
}
BOOL gl_present(struct gl_context *c, int front) {
  unsigned w, h, window;
  if (!gl_refresh_target(c, c->dc) || !gl_target(c->dc, &w, &h, &window))
    return 0;
  int mesa=gl_mesa_present(c,front);
  if(mesa>=0) return mesa;
  /* fx-gpuplat round 4: a softpipe frame is in the RAM back buffer. */
  if(mesa==-2) front=0;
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
    if(first_lease)display_call_record(c,"gdi-lease",window,lease.token,lease.generation);
    c->leased_window = window;
    if (first_lease) gl_hw_select(c);   /* fx-glqual: the lease mode's admission */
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
      copy = present_copy_get(lease.pitch * lease.height);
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
    if (result < 0 || a.error || !a.result)
      return 0;
    if (user.presented) user.presented(lease.token, lease.generation); /* fx-hlvideo */
    c->leased_window = window;
    play_notify("opengl32.dll","frame");
    size_log(c, w, h);
    frame_log(c, path);
    return 1;
  }
  if (window && !front && gpu_window_swap(c, w, h))
    return 1;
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
