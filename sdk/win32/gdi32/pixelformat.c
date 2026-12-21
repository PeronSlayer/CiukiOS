/* System OpenGL driver formats and an acyclic swap dispatch into the GL owner.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <w32/pixelformat.h>
#include "../opengl32/backend.h"
extern const struct gl_hw_driver *W32API w32_gdi_render3d(unsigned);
/* fx-d3d89 round 4 (render3d.c): the system OpenGL's verdict on a format. */
int gdi_render3d_rank(const struct gl_hw_driver *,unsigned,const struct gl_hw_format *,struct gl_hw_caps *);
/* fx-intelops round 6 (render3d.c): the family's DRM driver's verdict. */
int gdi_render3d_drm_rank(const struct gl_hw_driver *,const struct gl_hw_format *);
#ifndef W32_HOST_MODEL
extern void *W32API GetModuleHandleA(const char *);
extern void *W32API GetProcAddress(void *, const char *);
#else
extern BOOL W32API w32_gl_swap(HDC) __attribute__((weak));
extern BOOL W32API w32_user_display_mode(DWORD *) __attribute__((weak));
extern BOOL W32API w32_user_display_caps(DWORD *) __attribute__((weak));
#endif
/* Keep the original four indices stable. XRGB uses 32 storage bits and
 * RGB 8/8/8; its unused high byte is not a destination-alpha attachment.
 * This is CiukiOS's system driver, not the generic GDI implementation.
 * fx-intelops round 6 (lead decision R5-2): indices 11-16 are the
 * single-buffered variants of formats 5-10, as Mesa's WGL frontend lists
 * every depth/stencil format for both buffer modes
 * (src/gallium/frontends/wgl/stw_pixelformat.c add_color_format_variants
 * 277-296); a family that renders no 16-bit depth buffer (gen3 Gallium)
 * thus has single-buffered formats too. Odd indices stay 32-bit colour. */
static const struct {
  unsigned char color, depth, stencil, doublebuffer;
} formats[] = {{32, 16, 0, 1}, {16, 16, 0, 1},
               {32, 16, 0, 0}, {16, 16, 0, 0},
               {32, 24, 0, 1}, {16, 24, 0, 1},
               {32, 16, 8, 1}, {16, 16, 8, 1},
               {32, 24, 8, 1}, {16, 24, 8, 1},
               {32, 24, 0, 0}, {16, 24, 0, 0},
               {32, 16, 8, 0}, {16, 16, 8, 0},
               {32, 24, 8, 0}, {16, 24, 8, 0}};
#define FORMAT_COUNT ((int)(sizeof(formats) / sizeof(formats[0])))
/* Read-only qualification, current extent and generation. No context or GPU
 * allocation, and no dependency on loading opengl32 before a game enumerates. */
static unsigned accelerated_formats(HDC h,struct dc *d,const DWORD *mode) {
  struct w32_dib *b=d ? gdi_target_raw(d) : 0;
  const struct gl_hw_driver *driver=w32_gdi_render3d(GL_HW_VERSION);
  if (!b || !driver || driver->version!=GL_HW_VERSION || driver->bytes!=sizeof(*driver) || !driver->query) return 0;
  unsigned width=(unsigned)b->width,height=(unsigned)b->height;
  if(mode[0] && mode[1]) {
    if(width>mode[0]) width=mode[0];
    if(height>mode[1]) height=mode[1];
  }
  unsigned mask=0;
  int transient=0;
  for (int n=0;n<FORMAT_COUNT;n++) {
    struct gl_hw_format f={width,height,formats[n].depth,
      formats[n].stencil,formats[n].color==16};
    struct gl_hw_caps caps={0};
    if (gdi_render3d_rank(driver,h,&f,&caps)) mask|=1u<<n;
    else if (caps.query_error==GL_HW_QUERY_TIMEOUT || caps.query_error==GL_HW_QUERY_BUSY) transient=1;
  }
  /* fx-intelops round 6 (lead decision R5-2): a family whose system OpenGL
   * has no render3d ranking (served only by its DRM driver: gen3 Gallium,
   * nouveau, radeon KMS) is ranked through the DRM QUERY, the layout its
   * driver would plan for the format, as a Windows ICD reports its own
   * formats (DescribePixelFormat). A family with a ranking keeps it; an
   * owner that did not answer (timeout, busy) is not ranked otherwise:
   * nothing is accelerated now, as before, and the next call asks again. */
  if (transient) return 0;
  if (mask) return mask;
  for (int n=0;n<FORMAT_COUNT;n++) {
    struct gl_hw_format f={width,height,formats[n].depth,
      formats[n].stencil,formats[n].color==16};
    int rank=gdi_render3d_drm_rank(driver,&f);
    /* A partial set loses formats permanently in WineD3D's enumeration.
     * Defer the whole answer on contention; the next call asks again. */
    if(rank<0) return 0;
    if(rank) mask|=1u<<n;
  }
  return mask;
}
static PIXELFORMATDESCRIPTOR describe(int n,unsigned accelerated) {
  PIXELFORMATDESCRIPTOR p = {0};
  p.nSize = 40;
  p.nVersion = 1;
  p.dwFlags = PFD_DRAW_TO_WINDOW | PFD_DRAW_TO_BITMAP | PFD_SUPPORT_OPENGL;
  if (formats[n - 1].doublebuffer)
    p.dwFlags |= PFD_DOUBLEBUFFER | PFD_SWAP_COPY;
  if (accelerated && !(accelerated&(1u<<(n-1)))) p.dwFlags|=PFD_GENERIC_FORMAT;
  p.cColorBits = formats[n - 1].color;
  p.cDepthBits = formats[n - 1].depth;
  p.cStencilBits = formats[n - 1].stencil;
  p.cRedBits = p.cBlueBits = (n & 1) ? 8 : 5;
  p.cGreenBits = (n & 1) ? 8 : 6;
  p.cRedShift = (n & 1) ? 16 : 11;
  p.cGreenShift = (n & 1) ? 8 : 5;
  return p;
}
/* fx-hlplay-gl round 2: the colour depth of the full-screen mode this
 * process set with ChangeDisplaySettings (or DirectDraw's SetDisplayMode,
 * which USER records the same way); 0 with no such mode. Read fresh: a game
 * calls ChoosePixelFormat right after its mode change. */
/* fx-hltrain: asked before GDI's lock is taken, never under it (the lookup
 * takes the loader's lock, the query took USER's). USER's
 * lock order is USER -> GDI (every window DC draw from inside USER); a GDI
 * call that waited for USER while it held GDI closed the cycle with any
 * thread drawing from USER (trial upd13h: Half-Life's hw.dll in
 * ChoosePixelFormat against the launcher's animation thread, the game never
 * started). Windows 98 runs most USER and GDI calls under one lock (Win16Mutex),
 * so no order exists between them there; with two locks the order is fixed
 * and GDI takes nothing of USER's while it holds its own. */
static unsigned screen_depth(DWORD *extent) {
  DWORD mode[3] = {0, 0, 0};
  BOOL(W32API * full)(DWORD *) = 0;
  BOOL(W32API * caps)(DWORD *) = 0;
#ifdef W32_HOST_MODEL
  full = w32_user_display_mode;
  caps = w32_user_display_caps;
#else
  void *m = GetModuleHandleA("user32.dll");
  full = m ? GetProcAddress(m, "w32_user_display_mode") : 0;
  caps = m ? GetProcAddress(m, "w32_user_display_caps") : 0;
#endif
  unsigned depth=0;
  if(full && full(mode)) {
    depth=mode[2] == 16 || mode[2] == 15 ? 16 : mode[2] >= 24 ? 32 : 0;
    extent[0]=mode[0];extent[1]=mode[1];
  }
  /* Like opengl32 caps_extent_mode: physical desktop first, this
   * process's full-screen mode as fallback. Both calls precede GDI's lock. */
  if(caps && caps(mode) && mode[0] && mode[1]) { extent[0]=mode[0];extent[1]=mode[1]; }
  return depth;
}
/* fx-hlplay-gl round 2 (lead decision 4): the formats the driver offers as
 * accelerated are those of the current display depth, as a Windows 98 ICD
 * offers them: its formats belong to the display mode, every other format
 * is Microsoft's generic implementation (PFD_GENERIC_FORMAT). Applied while
 * the program holds a full-screen mode it set: a program on the desktop
 * (and WineD3D's adapter enumeration, made on the desktop before a game's
 * mode change) keeps the driver's whole set, unchanged. A program in
 * a 16 bpp mode therefore gets RGB565 formats from ChoosePixelFormat and
 * sees only RGB565 formats accelerated when it enumerates them with
 * DescribePixelFormat (Quake III's GLW_ChoosePFD skips generic formats), in
 * a 32 bpp mode XRGB8888; neither is moved to the other depth by a second
 * mode switch. The indices never change; a format of the other depth stays
 * selectable (closest match) and renders, as Windows' generic formats do.
 * Only a qualified driver's set is narrowed (no driver: nothing is
 * accelerated and nothing is described generic, as before), and only when
 * the driver accelerates some format of the current depth (an RGB565-only
 * chip on a 32 bpp desktop keeps its RGB565 formats).
 * Sources: Microsoft, ChoosePixelFormat ("the closest pixel format the
 * device context supports"; a request for more colour bits than the device
 * offers gets the depth it offers) and PIXELFORMATDESCRIPTOR
 * (PFD_GENERIC_FORMAT, PFD_GENERIC_ACCELERATED); OpenGL FAQ 5.030
 * "Microsoft Windows Specifics" (hardware acceleration depends on the
 * desktop colour depth); Khronos forum "PixelFormat enumeration" (the
 * accelerated formats enumerated have the colour depth of the current
 * display mode). */
static unsigned offered_formats(HDC h, struct dc *d, unsigned depth, const DWORD *mode, unsigned *depth_out) {
  unsigned mask = accelerated_formats(h, d, mode), same = 0;
  for (int n = 0; depth && n < FORMAT_COUNT; n++)
    if (formats[n].color == depth && (mask & (1u << n)))
      same |= 1u << n;
  if (depth_out)
    *depth_out = depth;
  return same ? same : mask;
}
int W32API DescribePixelFormat(HDC h, int n, unsigned size,
                               PIXELFORMATDESCRIPTOR *out) {
  DWORD mode[2]={0};
  unsigned screen = out ? screen_depth(mode) : 0;
  GDI_GUARD;
  if (!gdi_dc(h))
    return 0;
  /* A NULL descriptor asks only for the count (WineD3D uses index zero). */
  if (!out)
    return FORMAT_COUNT;
  if (n < 1 || n > FORMAT_COUNT)
    return 0;
  if (out) {
    if (size < 40)
      return 0;
    *out = describe(n,offered_formats(h,gdi_dc(h),screen,mode,0));
  }
  return FORMAT_COUNT;
}
/* Prefer sufficient precision, then the smallest excess, then a lower index.
 * Zero color/depth requests keep the original XRGB/D16 default. */
static unsigned precision_cost(unsigned have, unsigned want) {
  return have >= want ? have - want : 256 + want - have;
}
int W32API ChoosePixelFormat(HDC h, const PIXELFORMATDESCRIPTOR *p) {
  DWORD mode[2]={0};
  unsigned screen = screen_depth(mode);
  GDI_GUARD;
  if (!gdi_dc(h) || !p || p->nSize != 40 || p->nVersion != 1 ||
      p->iPixelType != PFD_TYPE_RGBA ||
      ((p->dwFlags & PFD_STEREO) && !(p->dwFlags & 0x80000000u)) ||
      p->iLayerType)
    return 0;
  unsigned required = p->dwFlags & (PFD_DRAW_TO_WINDOW | PFD_DRAW_TO_BITMAP |
                                     PFD_SUPPORT_OPENGL | PFD_SUPPORT_GDI);
  unsigned depth_now=0, accelerated=offered_formats(h,gdi_dc(h),screen,mode,&depth_now);
  unsigned best_class=~0u;
  unsigned best_cost = ~0u;
  int best = 0;
  for (int n = 1; n <= FORMAT_COUNT; n++) {
    PIXELFORMATDESCRIPTOR candidate = describe(n,accelerated);
    if ((candidate.dwFlags & required) != required ||
        (!(p->dwFlags & 0x40000000u) &&
         !!(p->dwFlags & PFD_DOUBLEBUFFER) !=
             !!(candidate.dwFlags & PFD_DOUBLEBUFFER)))
      continue;
    unsigned color = precision_cost(candidate.cColorBits,
                                     p->cColorBits ? p->cColorBits : 32);
    unsigned depth = (p->dwFlags & 0x20000000u)
                         ? 0
                         : precision_cost(candidate.cDepthBits,
                                          p->cDepthBits ? p->cDepthBits : 16);
    unsigned stencil = precision_cost(candidate.cStencilBits, p->cStencilBits);
    unsigned cost = (color * 512 + depth) * 512 + stencil;
    /* Accelerated first, then the mode's depth (also when no driver is
     * qualified: the closest match to the display), then precision. */
    unsigned implementation=accelerated && !(accelerated&(1u<<(n-1))) ? 4u : 0u;
    if (depth_now && candidate.cColorBits != depth_now) implementation+=2u;
    /* q3gl16: in a 16 bpp mode the hardware GL (Mesa) draws 16-bit colour
     * with a 16-bit depth buffer. Mesa 7.11 savage_xmesa.c savageInitScreen
     * (savageFillInModes(cpp*8, cpp==2 ? 16 : 24, ...)), mga_xmesa.c,
     * r128_screen.c and i810screen.c pair an RGB565 screen with Z16 only;
     * CiukiOS's Savage DRM refuses RGB565 with D24 (savage3d_owner.c
     * mesa_open). The qualification above is the render3d encoder's, which
     * may also be pending while the new mode's 3D admission runs, so a
     * 24/32-bit depth request (Half-Life's hw.dll) took RGB565 D24 and
     * fell to the CPU. Z16 ranks first among a 16 bpp mode's formats. */
    if (depth_now == 16 && candidate.cColorBits == 16 && candidate.cDepthBits != 16) implementation++;
    if (implementation<best_class || (implementation==best_class && cost < best_cost)) {
      best_class=implementation;
      best_cost = cost;
      best = n;
    }
  }
  return best;
}
int W32API GetPixelFormat(HDC h) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  return d ? (d->window_pixel_format ? *d->window_pixel_format
                                     : d->pixel_format)
           : 0;
}
BOOL W32API SetPixelFormat(HDC h, int n, const PIXELFORMATDESCRIPTOR *p) {
  GDI_GUARD;
  (void)p;
  struct dc *d = gdi_dc(h);
  if (!d || n < 1 || n > FORMAT_COUNT)
    return 0;
  int *slot =
      d->window_pixel_format ? d->window_pixel_format : &d->pixel_format;
  if (*slot)
    return 0;
  *slot = n;
  return 1;
}
/* Bind once while USER holds the owning window alive with its DC count. */
BOOL W32API w32_gdi_gl_window_format(HDC h, int *slot) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || d->memory || !slot || d->window_pixel_format || d->pixel_format)
    return 0;
  d->window_pixel_format = slot;
  return 1;
}
BOOL W32API w32_gdi_gl_size(HDC h, DWORD *w, DWORD *height) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  struct w32_dib *b = d ? gdi_target_raw(d) : 0;
  if (!b || !w || !height)
    return 0;
  *w = b->width;
  *height = b->height;
  return 1;
}
BOOL W32API SwapBuffers(HDC h) {
#ifdef W32_HOST_MODEL
  return w32_gl_swap ? w32_gl_swap(h) : 0;
#else
  void *m = GetModuleHandleA("opengl32.dll");
  BOOL(W32API * swap)(HDC) = m ? GetProcAddress(m, "w32_gl_swap") : 0;
  return swap ? swap(h) : 0;
#endif
}

/* f7: device gamma ramps (GetDeviceGammaRamp/SetDeviceGammaRamp). On
 * Windows 98 the ramp belongs to the display device and works "only on
 * display devices that support gamma ramps in hardware"; otherwise both
 * functions fail (return FALSE). On CiukiOS a process owns the display only
 * in full screen: after ChangeDisplaySettings(CDS_FULLSCREEN) its frames go
 * to a display lease, where the kernel presenter applies a 3x256 ramp
 * (W32_DISPLAY_GAMMA). The composed desktop of a windowed program has no
 * device ramp. So the ramp exists while USER reports a full-screen display
 * mode for this process and a presenter (opengl32/ddraw) has registered that
 * it applies the ramp on its lease (w32_gdi_gamma_presenter), with no active
 * GPU presenter lacking device-ramp support; otherwise both
 * calls fail with ERROR_NOT_SUPPORTED and the program uses its own software
 * gamma (Quake III: "GAMMA: software w/ 0 overbright bits"). The presenter
 * reads the ramp and its serial with w32_gdi_gamma and sends it again after
 * every grant (the kernel resets the lease ramp to identity). */
static uint16_t gamma_ramp[3][256];
static DWORD gamma_serial, gamma_presenters, gamma_blockers;
static int gamma_ready;
static int display_full_screen(void) {
  DWORD mode[3] = {0, 0, 0};
#ifdef W32_HOST_MODEL
  return w32_user_display_mode && w32_user_display_mode(mode);
#else
  void *m = GetModuleHandleA("user32.dll");
  BOOL(W32API * query)(DWORD *) = m ? GetProcAddress(m, "w32_user_display_mode") : 0;
  return query && query(mode);
#endif
}
static void gamma_identity(void) {
  if (gamma_ready)
    return;
  for (unsigned c = 0; c < 3; c++)
    for (unsigned i = 0; i < 256; i++)
      gamma_ramp[c][i] = (uint16_t)(i * 257u);
  gamma_ready = 1;
}
static int gamma_device(HDC h, const void *ramp, int full_screen) {
  struct dc *d = gdi_dc(h);
  if (!d || d->printer || !ramp) {
    SetLastError(87);
    return 0;
  }
  if (!gamma_presenters || gamma_blockers || !full_screen) {
    SetLastError(50); /* ERROR_NOT_SUPPORTED */
    return 0;
  }
  gamma_identity();
  return 1;
}
BOOL W32API GetDeviceGammaRamp(HDC h, void *ramp) {
  int full_screen = display_full_screen(); /* fx-hltrain: USER before GDI's lock */
  GDI_GUARD;
  if (!gamma_device(h, ramp, full_screen))
    return 0;
  w32_copy(ramp, gamma_ramp, sizeof(gamma_ramp));
  return 1;
}
BOOL W32API SetDeviceGammaRamp(HDC h, const void *ramp) {
  int full_screen = display_full_screen(); /* fx-hltrain: USER before GDI's lock */
  GDI_GUARD;
  if (!gamma_device(h, ramp, full_screen))
    return 0;
  w32_copy(gamma_ramp, ramp, sizeof(gamma_ramp));
  if (!++gamma_serial)
    gamma_serial = 1;
  return 1;
}
/* In the host model the opengl32 tests link GDI's pixelformat.c together
 * with their own counting stand-ins of these two seams (tests/host/win32/gl/
 * transport.c): the stand-ins win, GDI's own tests get these, and the
 * "no gamma seam" build of those tests (GL_TEST_NO_GAMMA) gets none, as a
 * GDI without the device ramp. */
#if defined(W32_HOST_MODEL) && defined(GL_TEST_NO_GAMMA)
#define GDI_GAMMA_SEAM_ABSENT 1
#elif defined(W32_HOST_MODEL)
#define GDI_GAMMA_SEAM __attribute__((weak))
#else
#define GDI_GAMMA_SEAM
#endif
#ifndef GDI_GAMMA_SEAM_ABSENT
/* Presenter seam: a presenter that applies the ramp on its full-screen
 * lease registers (TRUE) and unregisters (FALSE). Returns the count. */
DWORD W32API GDI_GAMMA_SEAM w32_gdi_gamma_presenter(BOOL on) {
  GDI_GUARD;
  if (on)
    gamma_presenters++;
  else if (gamma_presenters)
    gamma_presenters--;
  return gamma_presenters;
}
/* A direct GPU presenter without a qualified device-ramp path prevents
 * advertising software lease gamma as hardware device gamma. */
DWORD W32API GDI_GAMMA_SEAM w32_gdi_gamma_blocker(BOOL on) {
  GDI_GUARD;
  if(on) gamma_blockers++;
  else if(gamma_blockers) gamma_blockers--;
  return gamma_blockers;
}
/* Copies the current ramp (identity until SetDeviceGammaRamp) into out
 * (768 WORDs, red, green, blue) and returns its serial (0: never set). */
DWORD W32API GDI_GAMMA_SEAM w32_gdi_gamma(uint16_t *out) {
  GDI_GUARD;
  gamma_identity();
  if (out)
    w32_copy(out, gamma_ramp, sizeof(gamma_ramp));
  return gamma_serial;
}
#endif

/* Selected-font raster boundary, shared by bridge-backed and native/provider
 * fonts. Coverage ownership stays in GDI; the caller receives packed bits. */
DWORD W32API w32_gdi_gl_glyph(HDC h, DWORD cp, BOOL wide, GLYPHMETRICS *m,
                              DWORD size, void *bits) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  struct object *o = d ? gdi_object(d->s.font, GDI_FONT) : 0;
  if (!o || !m || !o->u.font.provider.raster)
    return GDI_ERROR;
  if (!wide && cp < 256)
    cp = gdi_cp1252_unicode(cp);
  struct w32_gdi_glyph g = {0};
  struct font *f = &o->u.font;
  if (!f->provider.raster(f->face, f->em, cp, 0, &g))
    return GDI_ERROR;
  DWORD pitch = (g.width + 31) / 32 * 4, need = pitch * g.height;
  *m = (GLYPHMETRICS){
      g.width, g.height, {g.left, g.top}, (int16_t)((g.advance + 32) / 64), 0};
  DWORD result = need;
  if (bits && size) {
    if (size < need)
      result = GDI_ERROR;
    else {
      w32_fill(bits, 0, need);
      for (DWORD y = 0; y < g.height; y++)
        for (DWORD x = 0; x < g.width; x++)
          if (g.coverage[y * g.pitch + x] >= 128)
            ((uint8_t *)bits)[y * pitch + x / 8] |= (uint8_t)(128 >> (x & 7));
    }
  }
  if (f->provider.free_glyph)
    f->provider.free_glyph(f->face, &g);
  return result;
}
