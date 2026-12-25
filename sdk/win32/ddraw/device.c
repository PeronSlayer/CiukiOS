/* Display objects, mode enumeration and lease state. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "internal.h"
#include <ciuki/abi.h>
#include <w32/shims.h>
static struct dd_device *exclusive;
/* API attribution, once per call, never in the presentation loop. */
static void mode_call(struct dd_device *d,const char *api,DWORD w,DWORD h,DWORD bpp,
                      DWORD flags,DWORD refresh,uintptr_t caller,uintptr_t window) {
  const struct w32_services *s=w32_get_services();
  if (!s || !s->diagnostic) return;
  char line[240],*p=line;
  const char *names[]={"[ddraw] display-call api=", " hwnd=", " width=", " height=", " bpp=",
                       " flags=", " refresh=", " coop=", " caller="};
  DWORD values[]={(DWORD)window,w,h,bpp,flags,refresh,d->coop,(DWORD)caller};
  for (unsigned i=0;i<9;i++) {
    for (const char *q=names[i];*q && p<line+sizeof(line)-1;q++) *p++=*q;
    if (!i) { for (const char *q=api;*q && p<line+sizeof(line)-1;q++) *p++=*q; }
    else {
      char digits[10];unsigned n=0;DWORD v=values[i-1];
      do {digits[n++]=(char)('0'+v%10);v/=10;} while(v);
      while(n && p<line+sizeof(line)-1) *p++=digits[--n];
    }
  }
  *p=0;s->diagnostic(s->opaque,"info","ddraw.dll",line);
}
static DDRESULT dd_com_board_initialize(struct dd_device *, const DDGUID *);
/* fx-hlplay round 5: the 16-bit layout a lease of WxH gets. The ranks are
 * those of present_abi.h ciuki_present_choose_mode, the chooser the desktop
 * runs for the lease (apps/desktop/desktop.c win32_lease): a linear
 * 8/16/32-bit mode at least that large with a usable pitch; the exact size
 * at 16 bits first, then an integer scale of at most 3 (an 8-bit mode last),
 * then the smallest area. A 16-bit lease takes the chosen mode's own layout
 * (W32_DISPLAY_GRANT_NATIVE16): 1:5:5:5 on a CIUKI_DISPLAY_MODE_X1R5G5B5
 * mode. Without layout records nothing is chosen: 5:6:5, as before. */
BOOL dd_lease_mode_555(const struct dd_display *dp, DWORD w, DWORD h) {
  int best = -1;
  DWORD rank = 4, area = 0;
  if (!w || !h)
    return 0;
  for (DWORD i = 0; i < dp->count && i < DD_DISPLAY_MAX_MODES; i++) {
    const struct dd_mode *m = &dp->modes[i];
    const struct dd_mode_layout *l = &dp->layout[i];
    if (!l->flags || /* present_abi.h tests the whole byte (LINEAR is set with every other bit) */
        (m->bpp != 8 && m->bpp != 16 && m->bpp != 32) || m->width < w ||
        m->height < h || l->pitch < m->width * (m->bpp / 8))
      continue;
    DWORD r = 2, a = m->width * m->height;
    if (m->width == w && m->height == h && m->bpp == 16)
      r = 0;
    else if (m->width % w == 0 && m->height % h == 0 &&
             m->width / w == m->height / h && m->width / w <= 3)
      r = 1;
    if (r && m->bpp == 8)
      r = 3;
    if (best < 0 || r < rank || (r == rank && a < area)) {
      best = (int)i;
      rank = r;
      area = a;
    }
  }
  return best >= 0 && dp->modes[best].bpp == 16 &&
         (dp->layout[best].flags & CIUKI_DISPLAY_MODE_X1R5G5B5);
}
static void describe_mode(const struct dd_mode *m, DDDESC2 *out,
                          DWORD generation, BOOL x555) {
  w32_fill(out, 0, sizeof(*out));
  out->old.size = generation >= 4 ? sizeof(*out) : sizeof(out->old);
  out->old.flags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT |
                   DDSD_REFRESHRATE;
  out->old.width = m->width;
  out->old.height = m->height;
  out->old.pitch = (m->width * (m->bpp / 8) + 3) & ~3u;
  out->old.refresh = 60;
  struct w32_dib dib = {0};
  dd_set_format(&dib, m->bpp);
  dd_lease_masks(&dib, x555);
  dd_pixel_format(&dib, &out->old.pixel);
}
static BOOL mode_supported(struct dd_device *d, DWORD w, DWORD h, DWORD bpp) {
  if (!w || !h || (bpp != 8 && bpp != 16 && bpp != 32))
    return 0;
  BOOL listed = w==d->display.width && h==d->display.height;
  const DWORD logical[][2] = {{320, 200}, {320, 240}, {400, 300}, {512, 384},
                              {640, 400}, {640, 480}, {800, 600}, {1024, 768}};
  for (unsigned i = 0; i < 8; i++)
    if (logical[i][0] == w && logical[i][1] == h)
      listed = 1;
  for (DWORD i = 0; i < d->display.count; i++)
    if (d->display.modes[i].width == w && d->display.modes[i].height == h)
      listed = 1;
  if (!listed)
    return 0;
  if (w==d->display.width && h==d->display.height &&
      (d->display.bpp==8 || d->display.bpp==16 || d->display.bpp==32)) return 1;
  for (DWORD i = 0; i < d->display.count; i++) {
    struct dd_mode *m = &d->display.modes[i];
    if (m->width >= w && m->height >= h && (m->bpp == 8 || m->bpp == 16 || m->bpp == 32))
      return 1;
  }
  return 0;
}
void dd_lose(struct dd_device *d) {
  d->stats.lost++; /* fx-wormsmatch */
  d->lease.active = 0;
  d->dirty = 0;
  d->damage_any = 0;
  d->damage_whole = 1; /* fx-scperf: the next lease's first frame is whole */
  for (struct dd_surface *s = d->surfaces; s; s = s->next)
    if (!((s->caps & DDSCAPS_SYSTEMMEMORY) &&
          (s->caps & (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER)) &&
          !(s->caps & DDSCAPS_PRIMARYSURFACE) && !s->implicit))
      s->lost = 1;
}
void dd_sync(struct dd_device *d) {
  if (!(d->coop & DDSCL_EXCLUSIVE) || d->windowed_shim || !d->mode_set ||
      !dd_backend->poll)
    return;
  struct dd_lease now = d->lease;
  dd_backend->poll(d->hwnd, &now);
  if (d->lease.active &&
      (!now.active || now.token != d->lease.token ||
       now.generation != d->lease.generation || now.width != d->mode.width ||
       now.height != d->mode.height || now.bpp != d->mode.bpp))
    dd_lose(d);
  BOOL regrant =
      now.active && (!d->lease.active || now.token != d->lease.token ||
                     now.generation != d->lease.generation);
  d->lease = now;
  if (regrant && d->primary) {
    struct dd_surface *s = d->primary;
    if (s->palette && dd_backend->palette) {
      /* fx-wormsmatch round 2: DD_PALETTE_SHOWN is a success too. */
      d->palette_pending =
          dd_backend->palette(&d->lease, 0, 256, s->dib.colors) < 0;
      d->palette_first = 0;
      d->palette_end = 256;
    }
    if (dd_backend->gamma)
      d->gamma_pending = dd_backend->gamma(&d->lease, &s->gamma) != 0;
  }
}
#define DEVICE_READY(c) do { \
  if (((struct dd_device *)(c)->owner)->com_pending) return DDERR(228); \
  if (((struct dd_device *)(c)->owner)->provider_busy) return DDERR_SURFACEBUSY; \
} while (0)
static DDRESULT API compact(DD *c) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  return 0;
}
static DDRESULT API create_surface(DD *c, const DDDESC *desc, DD **out,
                                   void *outer) {
  GUARD;
  DEVICE_READY(c);
  return dd_create_surface(c, desc, out, outer);
}
static DDRESULT API create_palette(DD *c, DWORD flags, PALETTEENTRY *entries,
                                   DD **out, void *outer) {
  GUARD;
  DEVICE_READY(c);
  return dd_create_palette(c, flags, entries, out, outer);
}
static DDRESULT API create_clipper(DD *c, DWORD flags, DD **out, void *outer) {
  GUARD;
  DEVICE_READY(c);
  return dd_create_clipper(c, flags, out, outer);
}
static DDRESULT API duplicate(DD *c, DD *source, DD **out) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  (void)source;
  if (out)
    *out = 0;
  return DDERR_UNSUPPORTED;
}
static DDRESULT API enum_modes(DD *c, DWORD flags, const DDDESC *filter,
                               void *context,
                               DDRESULT(API *callback)(DDDESC *, void *)) {
  GUARD;
  DEVICE_READY(c);
  struct dd_device *d = c->owner;
  if (!callback || (flags & ~3u))
    return DDERR_INVALIDPARAMS;
  if (filter &&
      filter->size != (c->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC)))
    return DDERR_INVALIDPARAMS;
  /* Every detected size is also available through the composed presenter
   * at each supported guest depth. Include the running desktop explicitly. */
  /* fx-followups8: the mode list (about 6 KiB) is heap memory, not a local: ciuki-cc's 4 KiB frame limit. It
   * stays per call because the callback may enumerate again (a nested EnumDisplayModes). */
  struct dd_mode *modes = dd_alloc(3*(DD_DISPLAY_MAX_MODES+9) * sizeof(*modes));
  if (!modes)
    return DDERR_OUTOFMEMORY;
  DWORD count = 0;
  const DWORD sizes[][2] = {{320, 200}, {320, 240}, {400, 300}, {512, 384},
                            {640, 400}, {640, 480}, {800, 600}, {1024, 768}};
  for (unsigned i = 0; i < d->display.count+9; i++) {
    DWORD width=i<8 ? sizes[i][0] : i==8 ? d->display.width : d->display.modes[i-9].width;
    DWORD height=i<8 ? sizes[i][1] : i==8 ? d->display.height : d->display.modes[i-9].height;
    for (DWORD b = 8; b <= 32; b *= 2) {
      if (!mode_supported(d, width, height, b))
        continue;
      BOOL found = 0;
      for (DWORD k = 0; k < count; k++)
        if (modes[k].width == width && modes[k].height == height &&
            modes[k].bpp == b)
          found = 1;
      if (!found)
        modes[count++] = (struct dd_mode){width, height, b};
    }
  }
  DWORD given = 0, stopped = 0;
  for (DWORD i = 0; i < count; i++) {
    struct dd_mode *m = &modes[i];
    if (filter &&
        (((filter->flags & DDSD_WIDTH) && filter->width != m->width) ||
         ((filter->flags & DDSD_HEIGHT) && filter->height != m->height) ||
         ((filter->flags & DDSD_PIXELFORMAT) && filter->pixel.bits != m->bpp) ||
         ((filter->flags & DDSD_REFRESHRATE) && filter->refresh &&
          filter->refresh != 60)))
      continue;
    DDDESC2 desc;
    /* fx-hlplay round 5: each mode in the layout its lease would get. */
    describe_mode(m, &desc, c->generation,
                  m->bpp == 16 && dd_lease_mode_555(&d->display, m->width, m->height));
    if (!(flags & DDEDM_REFRESHRATES))
      desc.old.flags &= ~DDSD_REFRESHRATE;
    given++;
    if (!callback(&desc.old, context)) {
      stopped = 1;
      break;
    }
  }
  dd_free(modes);
  if (dd_backend == &dd_native_backend)
    dd_native_record_modes(c->generation, flags,
                           filter && (filter->flags & DDSD_WIDTH) ? filter->width : 0,
                           filter && (filter->flags & DDSD_HEIGHT) ? filter->height : 0,
                           filter && (filter->flags & DDSD_PIXELFORMAT) ? filter->pixel.bits : 0,
                           given, stopped);
  return 0;
}
static DDRESULT API enum_surfaces(DD *c, DWORD flags, const DDDESC *filter,
                                  void *context,
                                  DDRESULT(API *callback)(DD *, DDDESC *,
                                                          void *)) {
  GUARD;
  DEVICE_READY(c);
  struct dd_device *d = c->owner;
  if (!callback || !(flags & 0x10u) || (flags & ~0x1fu))
    return DDERR_INVALIDPARAMS;
  if (filter &&
      filter->size != (c->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC)))
    return DDERR_INVALIDPARAMS;
  /* Retain a snapshot: callbacks may release or create surfaces. */
  DWORD count = 0;
  for (struct dd_surface *s = d->surfaces; s; s = s->next)
    count++;
  DD **list = dd_alloc(count * sizeof(*list));
  if (!list && count)
    return DDERR_OUTOFMEMORY;
  DWORD n = 0, index = c->generation == 7 ? 4 : c->generation == 4 ? 3 : 0;
  for (struct dd_surface *s = d->surfaces; s; s = s->next) {
    list[n++] = &s->base.interfaces[index];
    dd_add(list[n - 1]);
  }
  for (DWORD i = 0; i < n; i++) {
    DDDESC2 desc = {0};
    desc.old.size = c->generation >= 4 ? sizeof(desc) : sizeof(desc.old);
    dd_description(list[i], &desc.old, 0);
    BOOL match =
        !filter ||
        (!((filter->flags & DDSD_WIDTH) && filter->width != desc.old.width) &&
         !((filter->flags & DDSD_HEIGHT) &&
           filter->height != desc.old.height) &&
         !((filter->flags & DDSD_CAPS) &&
           (desc.old.caps & filter->caps) != filter->caps));
    BOOL select =
        (flags & 1u) || ((flags & 2u) && match) || ((flags & 4u) && !match);
    if (select) {
      dd_add(list[i]);
      if (!callback(list[i], &desc.old, context)) {
        for (DWORD j = i; j < n; j++)
          dd_release(list[j]);
        dd_free(list);
        return 0;
      }
    }
    dd_release(list[i]);
  }
  dd_free(list);
  return 0;
}
static DDRESULT API get_caps(DD *c, void *hardware, void *software) {
  GUARD;
  DEVICE_READY(c);
  if (!hardware && !software)
    return DDERR_INVALIDPARAMS;
  void *targets[2] = {hardware, software};
  for (unsigned i = 0; i < 2; i++)
    if (targets[i]) {
      DWORD size = w32_u32(targets[i]);
      if (size != 172 && size != 316 && size != 364 && size != 380)
        return DDERR_INVALIDPARAMS;
    }
  /* fx-d3dsav round 14 (lead decision 1 on round 13): CANRENDERWINDOWED is
   * Wine's DirectDraw answer for this family and depth (glcaps.c), asked once
   * per object outside the lock (window creation and the GL provider's
   * capability context run there); the caller's reference keeps D alive. */
  struct dd_device *d = (struct dd_device *)c->owner;
  if (!__atomic_load_n(&d->window_caps_asked, __ATOMIC_ACQUIRE)) {
    DWORD depth = dd_suspend();
    BOOL windowed = dd_gl_window_rendering(d->display.bpp);
    dd_resume(depth);
    d->window_caps = windowed ? 1u : 0u;
    __atomic_store_n(&d->window_caps_asked, 1u, __ATOMIC_RELEASE);
  }
  for (unsigned i = 0; i < 2; i++)
    if (targets[i]) {
      DWORD *p = targets[i], size = *p;
      w32_fill(p, 0, size);
      p[0] = size;
      /* BLT, BLTCOLORFILL, BLTSTRETCH, CANBLTSYSMEM, COLORKEY, PALETTE. */
      p[1] = 0x00000040u | 0x04000000u | 0x00000200u | 0x80000000u |
             0x00400000u | 0x00008000u | 0x60000000u;
      p[3] = 0x00000001u | 0x00000002u | 0x00000100u |
             0x00000200u; /* destination/source/range */
      /* NOPAGELOCKREQUIRED, PRIMARYGAMMA, CANRENDERWINDOWED (asked above). */
      p[2] = 0x00000800u | 0x00020000u | (d->window_caps ? 0x00080000u : 0u);
      p[4] = 0x00000040u | 0x00000080u | 0x00000400u | 0x00000800u |
             0x00001000u | 0x00002000u | 0x00004000u | 0x00008000u |
             0x00010000u | 0x00020000u;
      p[6] = 0x00000004u | 0x00000010u | 0x00000040u;
      p[15] = dd_budget;
      p[16] = dd_storage_available();
      const unsigned rops[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                               0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
      for (unsigned k = 0; k < 16; k++)
        p[25 + rops[k] / 32] |= 1u << (rops[k] % 32);
      p[33] = DDSCAPS_PRIMARYSURFACE | DDSCAPS_OFFSCREENPLAIN |
              DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY | DDSCAPS_FLIP |
              DDSCAPS_COMPLEX | DDSCAPS_BACKBUFFER | DDSCAPS_FRONTBUFFER;
      if (size >= 316)
        for (unsigned k = 0; k < 3; k++) {
          unsigned at = 43 + k * 11;
          p[at] = p[1];
          p[at + 1] = p[3];
          p[at + 2] = p[4];
          w32_copy(p + at + 3, p + 25, 32);
        }
      if (size >= 380)
        p[91] = p[33];
    }
  return 0;
}
static DDRESULT API get_mode(DD *c, DDDESC *out) {
  GUARD;
  DEVICE_READY(c);
  if (!out ||
      out->size != (c->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC)))
    return DDERR_INVALIDPARAMS;
  DDDESC2 desc;
  /* fx-hlplay round 4: the current mode in its leased layout (5:5:5 on an
   * x1r5g5b5 mode), the format the primary surface has. */
  struct dd_device *d = (struct dd_device *)c->owner;
  describe_mode(&d->mode, &desc, c->generation, d->lease.active && dd_lease_555(&d->lease));
  w32_copy(out, &desc, desc.old.size);
  return 0;
}
static DDRESULT API get_fourcc(DD *c, DWORD *count, DWORD *codes) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  (void)codes;
  if (!count)
    return DDERR_INVALIDPARAMS;
  *count = 0;
  return 0;
}
static DDRESULT API get_gdi(DD *c, DD **out) {
  GUARD;
  DEVICE_READY(c);
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  struct dd_surface *s = ((struct dd_device *)c->owner)->primary;
  if (!s)
    return DDERR_NOTFOUND;
  *out = &s->base.interfaces[c->generation == 7   ? 4
                             : c->generation == 4 ? 3
                                                  : 0];
  dd_add(*out);
  return 0;
}
static DDRESULT API flip_gdi(DD *c) {
  GUARD;
  DEVICE_READY(c);
  struct dd_surface *s = ((struct dd_device *)c->owner)->primary;
  if (s)
    dd_damage(s, 0); /* fx-scperf: the GDI surface, whole */
  return s ? dd_present(s, 1, 1) : DDERR_NOTFOUND;
}
static DDRESULT API get_frequency(DD *c, DWORD *out) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 60;
  return 0;
}
static DDRESULT API get_scanline(DD *c, DWORD *out) {
  GUARD;
  DEVICE_READY(c);
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = (DWORD)((dd_backend->clock_ns() % DD_SLOT_NS) *
                 ((struct dd_device *)c->owner)->mode.height / DD_SLOT_NS);
  return 0;
}
static DDRESULT API get_vblank(DD *c, BOOL *out) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  return 0;
}
static DDRESULT API initialize(DD *c, const DDGUID *guid) {
  GUARD;
  struct dd_device *d = c->owner;
  if (!d->com_pending)
    return DDERR(5);
  if (d->handover)
    return DDERR(600);
  if ((uintptr_t)guid > 2)
    return dd_com_board_initialize(d, guid);
  struct dd_display display = {0};
  if (!dd_backend->display || !dd_backend->display(&display) ||
      !display.vram || display.count > DD_DISPLAY_MAX_MODES)
    return DDERR(563);
  d->display = display;
  d->mode = (struct dd_mode){display.width, display.height, display.bpp};
  d->driver = (uintptr_t)guid;
  d->com_pending = 0;
  dd_budget = display.vram;
  if (dd_backend == &dd_native_backend)
    dd_native_start();
  return DD_OK;
}
static DDRESULT API restore_mode(DD *c) {
  GUARD;
  DEVICE_READY(c);
  struct dd_device *d = c->owner;
  mode_call(d,"RestoreDisplayMode",0,0,0,0,0,(uintptr_t)__builtin_return_address(0),d->hwnd);
  if (!(d->coop & DDSCL_EXCLUSIVE))
    return DDERR_NOEXCLUSIVEMODE;
  if (dd_backend->release)
    dd_backend->release(d->hwnd);
  dd_lose(d);
  d->mode_set = 0;
  d->mode =
      (struct dd_mode){d->display.width, d->display.height, d->display.bpp};
  return 0;
}
static DDRESULT API set_cooperative(DD *c, uintptr_t hwnd, DWORD flags) {
  GUARD;
  DEVICE_READY(c);
  struct dd_device *d = c->owner;
  mode_call(d,"SetCooperativeLevel",0,0,0,flags,0,(uintptr_t)__builtin_return_address(0),hwnd);
  const DWORD allowed = DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE | DDSCL_NORMAL |
                        DDSCL_ALLOWREBOOT | DDSCL_NOWINDOWCHANGES |
                        DDSCL_ALLOWMODEX | DDSCL_FPUSETUP | DDSCL_FPUPRESERVE;
  if (flags & ~allowed)
    return DDERR_INVALIDPARAMS;
  BOOL normal = !!(flags & DDSCL_NORMAL),
       full = (flags & (DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) ==
              (DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
  /* fx-d3dbeta: a level is DDSCL_NORMAL or DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN.
   * DDSCL_NORMAL | DDSCL_FULLSCREEN "behaves the same as just DDSCL_NORMAL"
   * (Wine 9 dlls/ddraw/tests/ddraw1.c 3494-3498 and ddraw2/4/7, which pass on
   * Windows; ddraw.c ddraw_set_cooperative_level takes its non-exclusive
   * branch); DDSCL_EXCLUSIVE needs DDSCL_FULLSCREEN, and DDSCL_FULLSCREEN
   * alone is no level. */
  if (normal == full || ((flags & DDSCL_EXCLUSIVE) && !full))
    return DDERR_INVALIDPARAMS;
  if (!full)
    flags &= ~(DWORD)DDSCL_FULLSCREEN;
  if (full && !hwnd)
    return DDERR_INVALIDPARAMS;
  /* USER's CLOSED already revoked the real lease. A surviving DirectDraw
   * object must not block another object after its window was destroyed. */
  if (full && exclusive && exclusive != d && dd_backend == &dd_native_backend &&
      !dd_native_window_live(exclusive->hwnd)) {
    dd_lose(exclusive);
    exclusive->mode_set=0; exclusive->coop=DDSCL_NORMAL; exclusive->hwnd=0;
    exclusive=0;
  }
  if (full && exclusive && exclusive != d)
    return DDERR_EXCLUSIVEMODEALREADYSET;
  if (full && dd_backend == &dd_native_backend) {
    /* fx-ddrawtop round 4 (review F4): a title under the ddraw-windowed
     * shim runs in a desktop window, so DirectDraw leaves its band alone
     * (no WS_EX_TOPMOST, no restore timer); the activation policy stays. */
    DDRESULT error = dd_native_exclusive_window(hwnd, !(flags & DDSCL_NOWINDOWCHANGES), !d->windowed_shim);
    if (error) return error;
    /* fx-ddrawtop: the exclusive level moved to another window; the old one
     * keeps its band, its restore timer ends (Wine 10.0 wined3d
     * wined3d_swapchain_state_restore_from_fullscreen). */
    if ((d->coop & DDSCL_EXCLUSIVE) && d->hwnd && d->hwnd != hwnd)
      dd_native_exclusive_end(d->hwnd, 0, 0);
  }
  if (normal && (d->coop & DDSCL_EXCLUSIVE)) {
    /* fx-ddrawtop: DDSCL_NORMAL from exclusive takes the window of this
     * call out of the topmost band unless this call says NOWINDOWCHANGES,
     * before the mode is restored (Wine 10.0 ddraw.c
     * ddraw_set_cooperative_level; native.c dd_native_exclusive_end). */
    if (dd_backend == &dd_native_backend)
      dd_native_exclusive_end(d->hwnd, hwnd, !(flags & DDSCL_NOWINDOWCHANGES) && !d->windowed_shim);
    if (dd_backend->release)
      dd_backend->release(d->hwnd);
    dd_lose(d);
    d->mode_set = 0;
    if (exclusive == d)
      exclusive = 0;
    d->mode =
        (struct dd_mode){d->display.width, d->display.height, d->display.bpp};
  }
  if (full)
    exclusive = d;
  d->hwnd = hwnd;
  d->coop = flags;
  return 0;
}
static DDRESULT API set_mode(DD *c, DWORD w, DWORD h, DWORD bpp, DWORD refresh,
                             DWORD flags) {
  GUARD;
  DEVICE_READY(c);
  struct dd_device *d = c->owner;
  mode_call(d,"SetDisplayMode",w,h,bpp,flags,refresh,(uintptr_t)__builtin_return_address(0),d->hwnd);
  if (!(d->coop & DDSCL_EXCLUSIVE))
    return DDERR_NOEXCLUSIVEMODE;
  if (flags || (refresh && refresh != 60) || !mode_supported(d, w, h, bpp))
    return DDERR_INVALIDMODE;
  struct dd_lease lease = {0};
  /* fx-hlreturn: a window the exclusive level left hidden takes the screen
   * with this mode (native.c dd_native_exclusive_show). */
  /* fx-hlreturn round 7 (review r6, finding 3): every return after the show
   * ends what it holds off the desktop (native.c dd_native_exclusive_shown),
   * for the window it showed, even when a handler moved the level meanwhile. */
  uintptr_t shown = d->hwnd;
  DDRESULT result = dd_backend == &dd_native_backend
                        ? dd_native_exclusive_show(shown, !d->windowed_shim) : 0;
  if (result) {
    dd_native_exclusive_shown(shown);
    return result;
  }
  result =
      d->windowed_shim    ? (dd_backend == &dd_native_backend
                                 ? dd_native_window_mode(d->hwnd, w, h)
                                 : 0)
      : dd_backend->lease ? dd_backend->lease(d->hwnd, w, h, bpp, &lease)
                          : DDERR_UNSUPPORTED;
  if (dd_backend == &dd_native_backend)
    dd_native_exclusive_shown(shown);
  if (result) {
    /* USER may have revoked the previous tuple before a replacement failed.
     * Reconcile it before the caller can lock or present an old primary. */
    dd_sync(d);
    return result;
  }
  if (d->surfaces)
    dd_lose(d);
  if (d->windowed_shim)
    lease = (struct dd_lease){1, 0, 0, w, h, bpp, (w * (bpp / 8) + 3) & ~3u, 0};
  d->mode = (struct dd_mode){w, h, bpp};
  d->lease = lease;
  d->mode_set = 1;
  d->generation++;
  d->next_frame = 0;
  /* fx-wormsplay: the exclusive window covers the new mode, as Windows'
   * DirectDraw makes it (native.c dd_native_fullscreen_window). The new
   * mode and lease are recorded first: its WM_SIZE may ask for them.
   * NOWINDOWCHANGES leaves the window to the program (fx-hlmode). */
  if (!d->windowed_shim && dd_backend == &dd_native_backend &&
      !(d->coop & DDSCL_NOWINDOWCHANGES))
    (void)dd_native_fullscreen_window(d->hwnd, w, h);
  return 0;
}
static DDRESULT API set_mode_old(DD *c, DWORD w, DWORD h, DWORD bpp) {
  GUARD;
  DEVICE_READY(c);
  return set_mode(c, w, h, bpp, 0, 0);
}
static DDRESULT API wait_vblank(DD *c, DWORD flags, void *event) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  if (event || (flags != 1 && flags != 4))
    return DDERR_INVALIDPARAMS;
  uint64_t now = dd_backend->clock_ns();
  dd_backend->wait_ns(dd_slot_after(now, 1)); /* fx-scperf round 2: the presenter's grid */
  return 0;
}
static DDRESULT API available(DD *c, const DWORD *caps, DWORD *total,
                              DWORD *free_bytes) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  if (!caps || (!total && !free_bytes))
    return DDERR_INVALIDPARAMS;
  if (total)
    *total = dd_budget;
  if (free_bytes)
    *free_bytes = dd_storage_available();
  return 0;
}
static DDRESULT API from_dc(DD *c, HDC dc, DD **out) {
  GUARD;
  DEVICE_READY(c);
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  for (struct dd_surface *s = ((struct dd_device *)c->owner)->surfaces; s;
       s = s->next)
    if (dc && s->dc == dc) {
      *out = &s->base.interfaces[c->generation == 7 ? 4 : 3];
      dd_add(*out);
      return 0;
    }
  return DDERR_NOTFOUND;
}
static DDRESULT API restore_all(DD *c) {
  GUARD;
  DEVICE_READY(c);
  struct dd_device *d = c->owner;
  dd_sync(d);
  for (struct dd_surface *s = d->surfaces; s; s = s->next)
    if (!s->implicit) {
      DD *i = &s->base.interfaces[4];
      DDRESULT(API * restore)(DD *) = (void *)i->vt[27];
      DDRESULT r = restore(i);
      if (r)
        return r;
    }
  return 0;
}
static DDRESULT API test_cooperative(DD *c) {
  GUARD;
  DEVICE_READY(c);
  struct dd_device *d = c->owner;
  dd_sync(d);
  if (d->mode_set && d->lease.active &&
      (d->lease.width != d->mode.width || d->lease.height != d->mode.height ||
       d->lease.bpp != d->mode.bpp))
    return DDERR_WRONGMODE;
  if ((d->coop & DDSCL_EXCLUSIVE) && d->mode_set && !d->lease.active)
    return DDERR_NOEXCLUSIVEMODE;
  return 0;
}
static DDRESULT API identifier(DD *c, void *out, DWORD flags) {
  GUARD;
  DEVICE_READY(c);
  if (!out || (flags & ~1u))
    return DDERR_INVALIDPARAMS;
  DDIDENT2 id = {0};
  DWORD adapter[4] = {0};
  w32_copy(id.old.driver, "ciukiddraw", 11);
  /* fx-d3d89 round 2: the display adapter's PCI identity and description,
   * as Windows 9x reports the display driver's (and as WineD3D's adapter
   * does after the Direct3D hand-over, glcaps.c dd_gl_adapter). */
  if (dd_gl_adapter(adapter, id.old.description, sizeof(id.old.description))) {
    id.old.vendor = adapter[0];
    id.old.device = adapter[1];
  } else
    w32_copy(id.old.description, "CiukiOS DirectDraw", 18);
  id.old.version = 0x0007000000000000ull;
  id.old.guid = dd_iids[3];
  w32_copy(out, &id, c->generation == 7 ? sizeof(id) : sizeof(id.old));
  return 0;
}
static DDRESULT API start_mode_test(DD *c, const SIZE *sizes, DWORD count,
                                    DWORD flags) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  (void)sizes;
  (void)count;
  (void)flags;
  return DDERR_UNSUPPORTED;
}
static DDRESULT API evaluate_mode(DD *c, DWORD flags, DWORD *timeout) {
  GUARD;
  DEVICE_READY(c);
  (void)c;
  (void)flags;
  if (timeout)
    *timeout = 0;
  return DDERR_UNSUPPORTED;
}
#define DEVICE_COMMON                                                          \
  dd_query, dd_add, dd_release, compact, create_clipper, create_palette,       \
      create_surface, duplicate, enum_modes, enum_surfaces, flip_gdi,          \
      get_caps, get_mode, get_fourcc, get_gdi, get_frequency, get_scanline,    \
      get_vblank, initialize, restore_mode, set_cooperative
/* Slots 21 and 23 were extended in generations 2 and 4 respectively. */
const void *const dd_device_vt[4][30] = {
    {DEVICE_COMMON, set_mode_old, wait_vblank},
    {DEVICE_COMMON, set_mode, wait_vblank, available},
    {DEVICE_COMMON, set_mode, wait_vblank, available, from_dc, restore_all,
     test_cooperative, identifier},
    {DEVICE_COMMON, set_mode, wait_vblank, available, from_dc, restore_all,
     test_cooperative, identifier, start_mode_test, evaluate_mode}};
/* fx-wormsdd: EX is 1 for DirectDrawCreateEx; recorded with the driver
 * argument for the Direct3D hand-over (direct3d.c). */
static DDRESULT create_device(const DDGUID *guid, DD **out, void *outer,
                              DWORD ex) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  if (outer)
    return DDERR_INVALIDPARAMS;
  if ((uintptr_t)guid > 2)
    return DDERR(561);
  struct dd_device *d = dd_alloc(sizeof(*d));
  if (!d)
    return DDERR_OUTOFMEMORY;
  if (ex != 2 && (!dd_backend->display || !dd_backend->display(&d->display) ||
      !d->display.vram || d->display.count > DD_DISPLAY_MAX_MODES)) {
    dd_free(d);
    return DDERR(563);
  }
  DWORD generations[] = {1, 2, 4, 7};
  const void *const *tables[] = {dd_device_vt[0], dd_device_vt[1],
                                 dd_device_vt[2], dd_device_vt[3]};
  dd_init(&d->base, 1, sizeof(*d), generations, tables, 4);
  /* Stable public Direct3D slots, independent of provider availability. */
  static const DWORD d3d_generations[] = {1, 2, 3, 7};
  for (unsigned i = 0; i < 4; i++)
    d->base.interfaces[7 + i] = (DD){dd_bridge_root_vt[i], &d->base, d3d_generations[i], 1};
  d->mode =
      (struct dd_mode){d->display.width, d->display.height, d->display.bpp};
  d->created_ex = ex;
  d->d3d_mask = ex == 1 ? 8u : 7u;
  d->com_pending = ex == 2;
  d->driver = (uintptr_t)guid;
  const struct ciuki_w32_compat *compat = w32_shim_current();
  if (compat)
    d->windowed_shim = !!(compat->mask & W32_SHIM_BIT(W32_SH_DDRAW_WINDOWED));
  if (!d->com_pending)
    dd_budget = d->display.vram;
  d->next = dd_devices;
  dd_devices = d;
  *out = &d->base.interfaces[0];
  if (!d->com_pending && dd_backend == &dd_native_backend)
    dd_native_start();
  return 0;
}
/* Wine main.c CF_CreateDirectDraw uses DDRAW_Create without Initialize. */
DDRESULT dd_com_create(const DDGUID *iid, void **out, BOOL modern) {
  GUARD;
  DD *device;
  DDRESULT r = create_device(0, &device, 0, 2);
  if (r)
    return r;
  ((struct dd_device *)device->owner)->d3d_mask = modern ? 8u : 7u;
  r = dd_query(device, iid, out);
  dd_release(device);
  return r;
}
/* fx-voodoo12 round 3 (docs/design/f7-family-3dfx-voodoo.md, "Direct3D: the
 * board as a secondary adapter"): the 3dfx Voodoo Graphics / Voodoo2 add-in
 * board is DirectDraw's non-display device, as Windows 9x lists the Voodoo
 * DirectDraw driver of the 3dfx kits (MM3DFX.DRV, 3dfxV2.DRV) beside the
 * primary display. DirectX 6 SDK: DirectDrawEnumerate "enumerates the primary
 * DirectDraw display device and a non-display device (such as a 3-D
 * accelerator that has no 2-D capabilities) if one is installed";
 * DirectDrawEnumerateEx with dwFlags 0 "will enumerate only the primary
 * display device and a non-display device if one is installed",
 * DDENUM_NONDISPLAYDEVICES "will enumerate non-display devices, such as 3-D
 * accelerators that have no 2-D capabilities"; the DDEnumCallbackEx monitor
 * "is NULL when the enumerated DirectDraw object is for ... a nondisplay
 * device". fx-voodoo12 round 4: the GUID, description and name are what the
 * 3dfx kit INFs register under HKLM\hardware\DirectDrawDrivers\<GUID>
 * ("Description", "DriverName"), the values DirectDrawEnumerate reports for
 * a non-display driver: Voodoo Graphics kit 3.01.00 (voodoo.inf
 * [Voodoo.AddReg], SHA-256 b56ea522...b272): {3A0CFD01-9320-11cf-ACA1-
 * 00A02413C2E2}, "3dfx DirectX Driver", "mm3dfx"; Voodoo2 kit 3.02.02
 * (voodoo2.inf [Voodoo2.AddReg], SHA-256 6aa9a699...3407): {472BEA00-40DF-
 * 11D1-A9DF-006097C2EDB2}, "Voodoo2 DirectX 7 Driver", "3dfxV2". Only the
 * present board's GUID is a driver here; the other chip's GUID is refused as
 * Windows refuses the GUID of a driver that is not installed. Creating the
 * device gives the program
 * Wine's DirectDraw on WineD3D's second adapter, the board's GL (Wine 9
 * platform patch, dlls/ddraw/main.c): the board has no 2D surface of the
 * desktop, so the authored DirectDraw keeps no object for it. */
const DDGUID dd_voodoo_guids[2] = {
    {0x3a0cfd01u, 0x9320, 0x11cf, {0xac, 0xa1, 0x00, 0xa0, 0x24, 0x13, 0xc2, 0xe2}},
    {0x472bea00u, 0x40df, 0x11d1, {0xa9, 0xdf, 0x00, 0x60, 0x97, 0xc2, 0xed, 0xb2}}};
static unsigned board_index(DWORD device) { return device == 1 ? 0u : 1u; }
/* 1: the present board's GUID; -1: a 3dfx kit GUID without that board (one
 * opengl32 QUERY, answered from the kept detection); 0: another GUID. */
static int board_guid(const DDGUID *guid) {
  if ((uintptr_t)guid <= 2 || (!dd_equal(guid, &dd_voodoo_guids[0]) && !dd_equal(guid, &dd_voodoo_guids[1])))
    return 0;
  DWORD info[4];
  return dd_gl_board(info) && dd_equal(guid, &dd_voodoo_guids[board_index(info[0])]) ? 1 : -1;
}
static const char *board_description(DWORD device) {
  return device == 1 ? "3dfx DirectX Driver" : "Voodoo2 DirectX 7 Driver";
}
static const char *board_name(DWORD device) { return device == 1 ? "mm3dfx" : "3dfxV2"; }
static void text_copy(char *out, const char *in, unsigned size) {
  unsigned i = 0;
  for (; in[i] && i + 1 < size; i++)
    out[i] = in[i];
  out[i] = 0;
}
static void widen(WCHAR *out, const char *in, unsigned size) {
  unsigned i = 0;
  for (; in[i] && i + 1 < size; i++)
    out[i] = (WCHAR)(unsigned char)in[i];
  out[i] = 0;
}
static void *board_create(const char *export_name) {
  void *wine = dd_wine_proc(export_name);
  if (wine && !__atomic_exchange_n(&dd_direct3d_proven, 1, __ATOMIC_SEQ_CST))
    w32_diag("load", "ddraw.dll", "direct3d:board-wineddraw");
  return wine;
}
/* A COM client's Initialize can select the same non-display board as
 * DirectDrawCreateEx. Keep this object's IUnknown identity across the bind. */
static DDRESULT dd_com_board_initialize(struct dd_device *d, const DDGUID *guid) {
  if (board_guid(guid) != 1)
    return DDERR(561);
  DDRESULT(API *create)(const DDGUID *, void **, const DDGUID *, void *) =
      board_create("DirectDrawCreateEx");
  if (!create)
    return DDERR(561);
  d->handover = 1;
  d->base.refs++;
  void *object = 0, *wine[4] = {0};
  DWORD depth = dd_suspend();
  DDRESULT r = create(guid, &object, &dd_iids[3], 0);
  if (!r && !object)
    r = (DDRESULT)0x80004002u;
  for (unsigned i = 0; i < 4 && !r; i++) {
    r = ((DDRESULT(API *)(void *, const DDGUID *, void **))(*(void ***)object)[0])(
        object, &dd_iids[i], &wine[i]);
    if (!r && !wine[i])
      r = (DDRESULT)0x80004002u;
  }
  if (object)
    ((DWORD(API *)(void *))(*(void ***)object)[2])(object);
  dd_resume(depth);
  if (r) {
    depth = dd_suspend();
    for (unsigned i = 0; i < 4; i++)
      if (wine[i])
        ((DWORD(API *)(void *))(*(void ***)wine[i])[2])(wine[i]);
    dd_resume(depth);
  } else {
    struct dd_device **p = &dd_devices;
    while (*p && *p != d)
      p = &(*p)->next;
    if (*p)
      *p = d->next;
    w32_copy(d->wine, wine, sizeof(wine));
    d->base.kind = DD_KIND_FORWARD;
    d->com_pending = 0;
    for (unsigned i = 0; i < 4; i++) {
      d->base.interfaces[i].vt = dd_forward_vt[i];
      d->base.interfaces[i].kind = DD_KIND_FORWARD;
      d->base.interfaces[7 + i].vt = dd_forward_d3d_vt[i];
      d->base.interfaces[7 + i].kind = DD_KIND_FORWARD;
    }
  }
  d->handover = 0;
  dd_release(&d->base.interfaces[0]);
  return r;
}
DDRESULT API DirectDrawCreate(const DDGUID *guid, DD **out, void *outer) {
  int listed = board_guid(guid);
  if (listed) {
    DDRESULT(API * board)(const DDGUID *, DD **, void *) = listed > 0 ? board_create("DirectDrawCreate") : 0;
    if (!board && out)
      *out = 0;
    return board ? board(guid, out, outer) : DDERR(561);
  }
  return create_device(guid, out, outer, 0);
}
DDRESULT API DirectDrawCreateEx(const DDGUID *guid, void **out,
                                const DDGUID *iid, void *outer) {
  int listed = board_guid(guid);
  if (listed) {
    DDRESULT(API * board)(const DDGUID *, void **, const DDGUID *, void *) =
        listed > 0 ? board_create("DirectDrawCreateEx") : 0;
    if (!board && out)
      *out = 0;
    return board ? board(guid, out, iid, outer) : DDERR(561);
  }
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  if (!dd_equal(iid, &dd_iids[3]) || outer)
    return DDERR_INVALIDPARAMS;
  DD *d;
  DDRESULT r = create_device(guid, &d, 0, 1);
  if (r)
    return r;
  r = dd_query(d, iid, out);
  dd_release(d);
  return r;
}
/* The non-display device follows the primary unless the callback stopped
 * the enumeration; DirectDrawEnumerateEx lists it for dwFlags 0 and with
 * DDENUM_NONDISPLAYDEVICES (4), never as an attached or detached display. */
#define DD_ENUM_NONDISPLAY 4u
static BOOL board_listed(DWORD flags, DWORD info[4]) {
  return (!flags || (flags & DD_ENUM_NONDISPLAY)) && dd_gl_board(info);
}
DDRESULT API DirectDrawEnumerateA(dd_enum_a callback, void *context) {
  if (!callback)
    return DDERR_INVALIDPARAMS;
  char desc[] = "CiukiOS DirectDraw", name[] = "display";
  DWORD info[4];
  if (callback(0, desc, name, context) && board_listed(0, info)) {
    char board_desc[48], board_driver[16];
    text_copy(board_desc, board_description(info[0]), sizeof(board_desc));
    text_copy(board_driver, board_name(info[0]), sizeof(board_driver));
    callback((DDGUID *)&dd_voodoo_guids[board_index(info[0])], board_desc, board_driver, context);
  }
  return 0;
}
DDRESULT API DirectDrawEnumerateW(dd_enum_w callback, void *context) {
  if (!callback)
    return DDERR_INVALIDPARAMS;
  WCHAR desc[] = {'C', 'i', 'u', 'k', 'i', 'O', 'S', ' ', 'D', 'i',
                  'r', 'e', 'c', 't', 'D', 'r', 'a', 'w', 0},
        name[] = {'d', 'i', 's', 'p', 'l', 'a', 'y', 0};
  DWORD info[4];
  if (callback(0, desc, name, context) && board_listed(0, info)) {
    WCHAR board_desc[48], board_driver[16];
    widen(board_desc, board_description(info[0]), 48);
    widen(board_driver, board_name(info[0]), 16);
    callback((DDGUID *)&dd_voodoo_guids[board_index(info[0])], board_desc, board_driver, context);
  }
  return 0;
}
DDRESULT API DirectDrawEnumerateExA(dd_enum_exa callback, void *context,
                                    DWORD flags) {
  if (!callback || (flags & ~7u))
    return DDERR_INVALIDPARAMS;
  char desc[] = "CiukiOS DirectDraw", name[] = "display";
  DWORD info[4];
  if (callback(0, desc, name, context, 0) && board_listed(flags, info)) {
    char board_desc[48], board_driver[16];
    text_copy(board_desc, board_description(info[0]), sizeof(board_desc));
    text_copy(board_driver, board_name(info[0]), sizeof(board_driver));
    callback((DDGUID *)&dd_voodoo_guids[board_index(info[0])], board_desc, board_driver, context, 0);
  }
  return 0;
}
DDRESULT API DirectDrawEnumerateExW(dd_enum_exw callback, void *context,
                                    DWORD flags) {
  if (!callback || (flags & ~7u))
    return DDERR_INVALIDPARAMS;
  WCHAR desc[] = {'C', 'i', 'u', 'k', 'i', 'O', 'S', ' ', 'D', 'i',
                  'r', 'e', 'c', 't', 'D', 'r', 'a', 'w', 0},
        name[] = {'d', 'i', 's', 'p', 'l', 'a', 'y', 0};
  DWORD info[4];
  if (callback(0, desc, name, context, 0) && board_listed(flags, info)) {
    WCHAR board_desc[48], board_driver[16];
    widen(board_desc, board_description(info[0]), 48);
    widen(board_driver, board_name(info[0]), 16);
    callback((DDGUID *)&dd_voodoo_guids[board_index(info[0])], board_desc, board_driver, context, 0);
  }
  return 0;
}
void dd_device_finalized(struct dd_device *d) {
  if (exclusive == d)
    exclusive = 0;
}
