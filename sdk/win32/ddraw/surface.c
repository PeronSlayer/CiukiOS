/* Personality-owned surfaces, visibility, loss and storage.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <ciuki/abi.h>
#include "../../../src/probes/win32_play/notify.h"
#include <w32/shims.h>
void dd_set_format(struct w32_dib *d, DWORD bpp) {
  d->bpp = bpp;
  d->top_down = 1;
  if (bpp == 8) {
    d->color_count = 256;
    for (DWORD i = 0; i < 256; i++)
      d->colors[i] = i * 0x010101;
  } else {
    d->masks[0] = bpp == 16 ? 0xf800 : 0xff0000;
    d->masks[1] = bpp == 16 ? 0x7e0 : 0xff00;
    d->masks[2] = bpp == 16 ? 31 : 255;
  }
}
void dd_pixel_format(const struct w32_dib *d, DDPF *p) {
  *p = (DDPF){32,          DDPF_RGB | (d->bpp == 8 ? DDPF_PALETTEINDEXED8 : 0),
              0,           d->bpp,
              d->masks[0], d->masks[1],
              d->masks[2], 0};
}
BOOL dd_rect_valid(RECT r, const struct w32_dib *d) {
  return r.left >= 0 && r.top >= 0 && r.right > r.left && r.bottom > r.top &&
         (DWORD)r.right <= d->width && (DWORD)r.bottom <= d->height;
}
static void init_surface(struct dd_surface *s, struct dd_device *d,
                         DWORD caps, DD *creator) {
  DWORD gens[] = {1, 2, 3, 4, 7, 1, 1};
  const void *const *tables[] = {
      dd_surface_vt[0], dd_surface_vt[1], dd_surface_vt[2], dd_surface_vt[3],
      dd_surface_vt[4], dd_gamma_vt,      dd_color_vt};
  dd_init(&s->base, 2, sizeof(*s), gens, tables, 7);
  s->base.interfaces[7] = (DD){dd_bridge_texture_vt[0], &s->base, 8, 2};
  s->base.interfaces[8] = (DD){dd_bridge_texture_vt[1], &s->base, 9, 2};
  s->device = d;
  s->created_generation = creator->generation;
  s->caps = caps;
  s->uniqueness = 1;
  s->color.size = sizeof(s->color);
  s->color.contrast = 10000;
  s->color.saturation = 10000;
  for (unsigned i = 0; i < 256; i++)
    s->gamma.red[i] = s->gamma.green[i] = s->gamma.blue[i] =
        (uint16_t)(i * 257);
  s->next = d->surfaces;
  d->surfaces = s;
  if (creator->generation >= 4) {
    s->parent = creator;
    dd_add(creator);
  } else
    d->legacy_surface_pins++;
}
static DDRESULT allocate_pixels(struct dd_surface *s) {
  DWORD size = s->dib.size;
  if (size > dd_storage_available())
    return DDERR_OUTOFVIDEOMEMORY;
  s->allocation = dd_alloc(size);
  if (!s->allocation)
    return DDERR_OUTOFMEMORY;
  s->dib.bits = s->allocation;
  s->allocation_bytes = size;
  s->charge = size;
  dd_bytes += size;
  if ((uint64_t)dd_bytes + dd_private_bytes > dd_storage_peak)
    dd_storage_peak = (uint64_t)dd_bytes + dd_private_bytes;
  return 0;
}
DDRESULT dd_create_surface(DD *c, const DDDESC *desc, DD **out, void *outer) {
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  if (outer)
    return DDERR_INVALIDPARAMS;
  if (!desc ||
      desc->size != (c->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC)) ||
      !(desc->flags & DDSD_CAPS))
    return DDERR_INVALIDPARAMS;
  struct dd_device *d = c->owner;
  dd_sync(d);
  DWORD caps = desc->caps;
  /* Extended storage layouts must not silently become a one-level DIB. */
  if ((desc->flags & 0x20000u) ||
      (c->generation >= 4 && (((const DDDESC2 *)desc)->caps2 ||
                            ((const DDDESC2 *)desc)->caps3 ||
                            ((const DDDESC2 *)desc)->caps4)))
    return DDERR_INVALIDCAPS;
  if (caps & DDSCAPS_OVERLAY)
    return DDERR_NOOVERLAYHW;
  /* fx-wormsrun: DDSCAPS_3DDEVICE only says the surface may become a
   * Direct3D render target. Without 3D, Wine 10.0 dlls/ddraw/surface.c
   * ddraw_surface_create still creates it ("Do not fail surface creation,
   * only fail 3D device creation"); Direct3D stays refused at
   * QueryInterface. Team17's DirectX2D.dll (Worms Armageddon) asks for an
   * 8-bpp PRIMARYSURFACE|FLIP|COMPLEX|3DDEVICE chain with two back buffers
   * and, refused, closed the display and crashed on a NULL bitmap.
   * The shared D3D provider also imports authored texture and depth storage. */
  if (caps &
      ~(DDSCAPS_PRIMARYSURFACE | DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY |
        DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM | DDSCAPS_COMPLEX |
        DDSCAPS_FLIP | DDSCAPS_BACKBUFFER | DDSCAPS_FRONTBUFFER |
        DDSCAPS_3DDEVICE | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER))
    return DDERR_INVALIDCAPS;
  if ((caps & DDSCAPS_SYSTEMMEMORY) && (caps & DDSCAPS_VIDEOMEMORY))
    return DDERR_INVALIDCAPS;
  BOOL primary = !!(caps & DDSCAPS_PRIMARYSURFACE);
  if ((caps & DDSCAPS_ZBUFFER) && (caps & (DDSCAPS_TEXTURE | DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP)))
    return DDERR_INVALIDCAPS;
  if (caps & DDSCAPS_ZBUFFER) {
    const DDPF *pf = &desc->pixel;
    BOOL stencil = !!(pf->flags & 0x4000u);
    BOOL valid = pf->size == 32 && !pf->fourcc && !pf->alpha && (pf->flags & 0x400u)
        && !(pf->flags & ~0x4400u);
    if (stencil) valid = valid && ((pf->bits == 16 && pf->red == 1) ||
        (pf->bits == 32 && (pf->red == 4 || pf->red == 8)));
    else valid = valid && (pf->bits == 16 || pf->bits == 24 ||
        (pf->bits == 32 && (pf->green == 0xffffffu || pf->green == 0xffffff00u || pf->green == 0xffffffffu)));
    if (!(desc->flags & DDSD_PIXELFORMAT) || !valid) return DDERR_INVALIDPIXELFORMAT;
  } else if ((desc->flags & DDSD_PIXELFORMAT) && (desc->pixel.flags & 0x4400u))
    return DDERR_INVALIDPIXELFORMAT;
  if ((caps & DDSCAPS_TEXTURE) && (desc->flags & DDSD_PIXELFORMAT) &&
      !dd_provider_rgb_supported(desc->pixel.flags, desc->pixel.bits,
          desc->pixel.red, desc->pixel.green, desc->pixel.blue, desc->pixel.alpha))
    return DDERR_INVALIDPIXELFORMAT;
  /* A plain 3D render target (3DDEVICE without OFFSCREENPLAIN) is an
   * off-screen surface too (Wine: WINED3D_BIND_RENDER_TARGET storage). */
  if (!primary && !(caps & (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER)))
    return DDERR_INVALIDCAPS;
  if (primary && !d->coop)
    return DDERR_NOCOOPERATIVELEVELSET;
  if (primary && d->primary)
    return DDERR_PRIMARYSURFACEALREADYEXISTS;
  if (primary && (desc->flags & (DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT |
                                 DDSD_LPSURFACE)))
    return DDERR_INVALIDPARAMS;
  if (primary && (d->coop & DDSCL_EXCLUSIVE) && !d->lease.active &&
      !d->windowed_shim)
    return DDERR_NOEXCLUSIVEMODE;
  DWORD back = (desc->flags & DDSD_BACKBUFFERCOUNT) ? desc->backbuffers : 0;
  if (back > 3 ||
      ((caps & DDSCAPS_FLIP) &&
       (!primary || !(caps & DDSCAPS_COMPLEX) || !back)) ||
      (!(caps & DDSCAPS_FLIP) && back))
    return DDERR_INVALIDCAPS;
  DWORD w = primary ? d->mode.width : desc->width,
        h = primary ? d->mode.height : desc->height;
  DWORD depth = desc->flags & DDSD_PIXELFORMAT ? desc->pixel.bits : d->mode.bpp;
  if (!w || !h || w > 8192 || h > 8192 ||
      (!primary && (desc->flags & (DDSD_WIDTH | DDSD_HEIGHT)) !=
                       (DDSD_WIDTH | DDSD_HEIGHT)))
    return DDERR_INVALIDPARAMS;
  if (depth != 8 && depth != 16 && depth != 24 && depth != 32)
    return DDERR_INVALIDPIXELFORMAT;
  if (!primary && (desc->flags & DDSD_PIXELFORMAT) &&
      (desc->pixel.size != 32 || desc->pixel.fourcc ||
       (desc->pixel.flags & ~(DDPF_RGB | DDPF_PALETTEINDEXED8 | 1u | 0x4400u))))
    return DDERR_INVALIDPIXELFORMAT;
  if (!(caps & DDSCAPS_SYSTEMMEMORY))
    caps |= DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
  struct dd_surface *s = dd_alloc(sizeof(*s));
  if (!s)
    return DDERR_OUTOFMEMORY;
  init_surface(s, d, caps, c);
  dd_set_format(&s->dib, (caps & DDSCAPS_ZBUFFER) && depth == 24 ? 32 : depth);
  if (caps & (DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER)) s->format = desc->pixel;
  /* fx-hlplay round 4: the primary (and its flip chain) has the leased
   * mode's own 16-bit layout, as on Windows 98 (DDPIXELFORMAT of a 5:5:5
   * mode: 7C00h/3E0h/1Fh); its frames then reach the screen unconverted. */
  if (primary)
    dd_lease_masks(&s->dib, d->lease.active && dd_lease_555(&d->lease));
  const struct ciuki_w32_compat *compat = w32_shim_current();
  if (depth == 16 && compat &&
      (compat->mask & W32_SHIM_BIT(W32_SH_DDRAW_555))) {
    s->dib.masks[0] = 0x7c00;
    s->dib.masks[1] = 0x3e0;
    s->dib.masks[2] = 31;
  }
  s->dib.width = w;
  s->dib.height = h;
  s->dib.pitch = (w * (s->dib.bpp / 8) + 3) & ~3u;
  s->dib.size = s->dib.pitch * h;
  if (!primary && (desc->flags & DDSD_PIXELFORMAT) && depth > 8 && !(caps & DDSCAPS_ZBUFFER)) {
    s->dib.masks[0] = desc->pixel.red;
    s->dib.masks[1] = desc->pixel.green;
    s->dib.masks[2] = desc->pixel.blue;
  }
  DDRESULT r = 0;
  if (desc->flags & DDSD_LPSURFACE) {
    if (!(caps & DDSCAPS_SYSTEMMEMORY) || !(desc->flags & DDSD_PITCH) ||
        desc->pitch <= 0 || (uint64_t)desc->pitch * h > 0x7fffffff)
      r = DDERR_INVALIDPARAMS;
    else {
      s->dib.bits = desc->pixels;
      s->dib.pitch = desc->pitch;
      s->dib.size = s->dib.pitch * h;
    }
  } else
    r = allocate_pixels(s);
  if (!r && !w32_dib_validate(&s->dib))
    r = DDERR_INVALIDPIXELFORMAT;
  if (!r && back)
    for (DWORD i = 0; i < back; i++) {
      struct dd_surface *b = dd_alloc(sizeof(*b));
      if (!b) {
        r = DDERR_OUTOFMEMORY;
        break;
      }
      init_surface(b, d,
                   (caps & ~(DDSCAPS_PRIMARYSURFACE | DDSCAPS_FRONTBUFFER)) |
                       DDSCAPS_BACKBUFFER, c);
      b->implicit = 1;
      b->dib = s->dib;
      b->dib.bits = 0;
      r = allocate_pixels(b);
      if (r) {
        dd_release(&b->base.interfaces[0]);
        break;
      }
      s->attached[s->count++] = b;
    }
  if (r) {
    dd_release(&s->base.interfaces[0]);
    return r;
  }
  if (primary && d->windowed_shim) {
    DD *clipper = 0;
    /* fx-wormsdd: always the authored clipper (never Wine's, which
     * DirectDrawCreateClipper gives a proven Direct3D process). */
    r = dd_create_clipper(&d->base.interfaces[0], 0, &clipper, 0);
    if (!r) {
      DDRESULT(API * set_hwnd)(DD *, DWORD, uintptr_t) = (void *)clipper->vt[8];
      r = set_hwnd(clipper, 0, d->hwnd);
    }
    if (r) {
      if (clipper)
        dd_release(clipper);
      dd_release(&s->base.interfaces[0]);
      return r;
    }
    s->clipper = clipper->owner;
  }
  if (primary) {
    s->caps |= DDSCAPS_FRONTBUFFER;
    d->primary = s;
    d->damage_any = 0;
    d->damage_whole = 1; /* fx-scperf: a new primary goes out whole */
    /* fx-ddrawtop round 4 (review F6): Wine 10.0 resets the device for an
     * exclusive primary (ddraw/surface.c ddraw_surface_create ->
     * wined3d_device_reset -> wined3d_swapchain_state_setup_fullscreen),
     * which gives the window HWND_TOPMOST again and re-arms the 1.5 s
     * timer unless the band was left alone at SetCooperativeLevel. */
    if ((d->coop & DDSCL_EXCLUSIVE) && dd_backend == &dd_native_backend)
      dd_native_exclusive_primary(d->hwnd);
  }
  *out = &s->base.interfaces[c->generation == 7   ? 4
                             : c->generation == 4 ? 3
                                                  : 0];
  return 0;
}
static void unlink_surface(struct dd_surface *s) {
  struct dd_surface **at = &s->device->surfaces;
  while (*at && *at != s)
    at = &(*at)->next;
  if (*at)
    *at = s->next;
}
/* fx-wormsrun: the implicit surfaces of a complex chain die with its root
 * "regardless of their refcount" (Wine 10.0 dlls/ddraw/surface.c
 * ddraw_surface_release_iface / ddraw_surface_cleanup: "the 2nd surface was
 * addref()ed when the app called GetAttachedSurface()"). Team17's
 * DirectX2D.dll never releases the back buffer it got from
 * GetAttachedSurface; keeping it alive leaked two 640x480 back buffers of
 * the video-memory budget per _reDisplayCloseVideo until OpenVideo's
 * primary failed with DDERR_OUTOFVIDEOMEMORY. The storage and the budget
 * are returned now; the object stays a lost, empty shell until its last
 * Release so a stale pointer never reaches freed memory. A surface still
 * locked or holding a DC keeps its storage until then. */
static void orphan_implicit(struct dd_surface *b) {
  dd_resident_forget(b);
  dd_provider_forget(&b->base);
  unlink_surface(b);
  b->orphan = 1;
  b->lost = 1;
  if (b->palette)
    dd_release(&b->palette->base.interfaces[0]);
  b->palette = 0;
  if (b->clipper)
    dd_release(&b->clipper->base.interfaces[0]);
  b->clipper = 0;
  if (b->locked || b->dc)
    return;
  dd_bytes -= b->charge;
  b->charge = 0;
  dd_free(b->allocation);
  b->allocation = 0;
  b->allocation_bytes = 0;
  b->dib.bits = 0;
}
void dd_surface_detach_private(struct dd_surface *s) {
  struct dd_private *p = s->private_data;
  s->private_data = p->next;
  dd_add(&s->base.interfaces[0]);
  if (p->flags & DDSPD_IUNKNOWNPOINTER) {
    if (!w32_exit_takeover()) {
      DD *object = p->data;
      DWORD depth = dd_suspend();
      ((DWORD(API *)(DD *))object->vt[2])(object);
      dd_resume(depth);
    }
  } else dd_free(p->data);
  dd_free(p);
  dd_release(&s->base.interfaces[0]);
}
void dd_surface_destroy(struct dd_surface *s) {
  dd_resident_forget(s);
  struct dd_device *d = s->device;
  if (s->dc)
    DeleteDC(s->dc);
  for (DWORD i = 0; i < s->count; i++)
    if (s->attached[i]) {
      struct dd_surface *b = s->attached[i];
      if (b->implicit && !b->orphan && b->base.refs > 1)
        orphan_implicit(b);
      dd_release(&b->base.interfaces[0]);
    }
  if (s->depth)
    dd_release(&s->depth->base.interfaces[0]);
  if (s->palette)
    dd_release(&s->palette->base.interfaces[0]);
  if (s->clipper)
    dd_release(&s->clipper->base.interfaces[0]);
  while (s->private_data) {
    struct dd_private *p = s->private_data;
    s->private_data = p->next;
    if (p->flags & DDSPD_IUNKNOWNPOINTER) {
      /* fx-exitq3: in ExitProcess's DLL_PROCESS_DETACH the object belongs
       * to the application and may be owned by a thread ExitProcess
       * terminated; Release would run application code from DllMain. The
       * process ends, so the reference is dropped (Wine 10.0
       * dlls/ddraw/main.c DllMain releases no object when lpReserved is
       * non-NULL; Microsoft, DllMain: no cleanup when the process
       * terminates). FreeLibrary and IDirectDrawSurface::Release still
       * release it. */
      /* fx-exitq3b: not even the object or its vtable is read on the exit
       * path: it may lie on a terminated thread's reclaimed stack. */
      if (!w32_exit_takeover()) {
        DD *obj = p->data;
        DWORD(API * release)(DD *) = (void *)obj->vt[2];
        release(obj);
      }
    } else
      dd_free(p->data);
    dd_free(p);
  }
  unlink_surface(s);
  if (d->primary == s)
    d->primary = 0;
  dd_bytes -= s->charge;
  dd_free(s->allocation);
  if (s->parent)
    dd_release(s->parent);
  else
    dd_device_unpin(d);
}
DDRESULT dd_description(DD *c, DDDESC *out, BOOL lock) {
  struct dd_surface *s = c->owner;
  if (!out ||
      out->size != (c->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC)))
    return DDERR_INVALIDPARAMS;
  DDDESC2 result = {0};
  result.old.size = out->size;
  result.old.flags =
      DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT;
  result.old.width = s->dib.width;
  result.old.height = s->dib.height;
  result.old.pitch = s->dib.pitch;
  result.old.caps = s->caps;
  result.old.backbuffers = s->count;
  if (s->count)
    result.old.flags |= DDSD_BACKBUFFERCOUNT;
  if (lock) {
    result.old.flags |= DDSD_LPSURFACE;
    result.old.pixels = s->lock_pointer;
  }
  if (s->format.size) result.old.pixel = s->format;
  else dd_pixel_format(&s->dib, &result.old.pixel);
  w32_copy(out, &result, result.old.size);
  return 0;
}
DDRESULT dd_surface_ready(struct dd_surface *s, DWORD flags, DWORD wait_flag) {
  DDRESULT r = dd_surface_idle(s, flags, wait_flag);
  if (r)
    return r;
  r=dd_provider_read(s);
  if (!r) (void)dd_resident_ensure(s);
  return r;
}
/* fx-scperf round 2: one exclusive frame of D, its FRAME call from START to
 * DONE (CLOCK_MONOTONIC ns), R its result; BY_TICK: the pacing worker sent
 * it. Intervals are between successive frames the kernel accepted. */
static void dd_cadence_frame(struct dd_device *d, uint64_t start, uint64_t done, DDRESULT r,
                             BOOL by_tick) {
  struct dd_cadence *c = &d->cadence;
  if (!c->start)
    c->start = start ? start : 1;
  DWORD us = done > start ? (DWORD)((done - start) / 1000u) : 0;
  c->frame_total_us += us;
  if (us > c->frame_max_us)
    c->frame_max_us = us;
  if (!by_tick && us > c->game_max_us)
    c->game_max_us = us;
  if (r) {
    c->refused++;
    return;
  }
  c->presents++;
  if (by_tick)
    c->by_tick++;
  if (c->last && done >= c->last) {
    DWORD ms = (DWORD)((done - c->last) / 1000000u);
    c->gaps++;
    c->gap_total += ms;
    if (c->gaps == 1 || ms < c->gap_min)
      c->gap_min = ms;
    if (ms > c->gap_max)
      c->gap_max = ms;
    c->over20 += ms > 20;
    c->hist[ms <= 17 ? 0 : ms <= 20 ? 1 : ms <= 34 ? 2 : ms <= 50 ? 3 : 4]++;
  }
  c->last = done;
}
static char *cadence_text(char *at, char *end, const char *text) {
  while (*text && at < end)
    *at++ = *text++;
  return at;
}
static char *cadence_number(char *at, char *end, uint64_t value) {
  char digits[20];
  unsigned n = 0;
  do {
    digits[n++] = (char)('0' + value % 10);
    value /= 10;
  } while (value && n < sizeof(digits));
  while (n && at < end)
    *at++ = digits[--n];
  return at;
}
DWORD dd_cadence_line(struct dd_device *d, uint64_t now, char *line, DWORD size) {
  struct dd_cadence *c = &d->cadence;
  if (!size || !c->start || now < c->start || now - c->start < DD_CADENCE_NS ||
      (!c->presents && !c->refused))
    return 0;
  char *at = line, *end = line + size - 1;
  const char *names[] = {"[ddraw] cadence window_ms=", " presents=", " by_tick=", " refused=",
                         " updates=", " gaps=", " min_ms=", " avg_ms=", " max_ms=", " over20=",
                         " hist=", "/", "/", "/", "/", " frame_avg_us=", " frame_max_us=",
                         " game_max_us="};
  uint64_t values[] = {(now - c->start) / 1000000u, c->presents, c->by_tick, c->refused,
                       c->updates, c->gaps, c->gap_min, c->gaps ? c->gap_total / c->gaps : 0,
                       c->gap_max, c->over20, c->hist[0], c->hist[1], c->hist[2], c->hist[3],
                       c->hist[4],
                       c->presents + c->refused ? c->frame_total_us / (c->presents + c->refused) : 0,
                       c->frame_max_us, c->game_max_us};
  for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
    at = cadence_text(at, end, names[i]);
    at = cadence_number(at, end, values[i]);
  }
  *at = 0;
  uint64_t last = c->last;
  w32_fill(c, 0, sizeof(*c));
  c->start = now;
  c->last = last; /* the next window's first interval starts at this frame */
  return (DWORD)(at - line);
}
/* fx-scperf: S changed inside AREA (NULL: anywhere). Only the device's
 * primary is shown; its changes since the last exclusive frame are kept as
 * one bounding rectangle, as Wine 10.0 ddraw keeps primary_lock for the
 * front-buffer update of Unlock and hands the Blt rectangles to
 * ddraw_surface_update_frontbuffer (dlls/ddraw/surface.c). */
void dd_damage(struct dd_surface *s, const RECT *area) {
  if (s->resident_id && !s->resident_stale && dd_resident_write(s,area)<0) s->lost=1;
  if (!s->resident_id && s->device) { /* fx-hlblack2: only RAM holds it (resident.c dd_resident_ensure) */
    s->resident_ram=1; s->resident_ram_token=s->device->lease.token; s->resident_ram_generation=s->device->lease.generation;
  }
  dd_provider_modified(s);
  struct dd_device *d = s->device;
  if (!d || d->primary != s)
    return;
  d->cadence.updates++; /* fx-scperf round 2 */
  if (!area) {
    d->damage_whole = 1;
    return;
  }
  RECT r = *area;
  if (r.left < 0)
    r.left = 0;
  if (r.top < 0)
    r.top = 0;
  if (r.right > (LONG)s->dib.width)
    r.right = (LONG)s->dib.width;
  if (r.bottom > (LONG)s->dib.height)
    r.bottom = (LONG)s->dib.height;
  if (r.left >= r.right || r.top >= r.bottom)
    return;
  if (!r.left && !r.top && r.right == (LONG)s->dib.width && r.bottom == (LONG)s->dib.height) {
    d->damage_whole = 1;
    return;
  }
  if (!d->damage_any) {
    d->damage_rect = r;
    d->damage_any = 1;
    return;
  }
  RECT *u = &d->damage_rect;
  if (r.left < u->left)
    u->left = r.left;
  if (r.top < u->top)
    u->top = r.top;
  if (r.right > u->right)
    u->right = r.right;
  if (r.bottom > u->bottom)
    u->bottom = r.bottom;
}
/* fx-scperf: the caller holds the DirectDraw lock; it waits with the lock
 * released until no frame of D is in the kernel (a Flip rotating the
 * buffer a frame is still being read from, as a hardware flip waits for
 * the pending one). A thread that ExitProcess terminated mid-frame never
 * clears presenting: the exit path does not wait. */
void dd_present_settle(struct dd_device *d) {
  const struct w32_services *svc = w32_get_services();
  while (__atomic_load_n(&d->presenting, __ATOMIC_SEQ_CST) && !w32_exit_takeover()) {
    __atomic_add_fetch(&d->presenting_waiters, 1, __ATOMIC_SEQ_CST);
    DWORD depth = dd_suspend();
    if (__atomic_load_n(&d->presenting, __ATOMIC_SEQ_CST))
      svc->wait_word(svc->opaque, (volatile uint32_t *)&d->presenting, 1);
    dd_resume(depth);
    __atomic_sub_fetch(&d->presenting_waiters, 1, __ATOMIC_SEQ_CST);
  }
}
static void presented(struct dd_device *d) {
  __atomic_store_n(&d->presenting, 0, __ATOMIC_SEQ_CST);
  if (__atomic_load_n(&d->presenting_waiters, __ATOMIC_SEQ_CST)) {
    const struct w32_services *svc = w32_get_services();
    svc->wake_word(svc->opaque, (volatile uint32_t *)&d->presenting);
  }
}
/* fx-wormsmatch: one [ddraw] lease-frames record per DD_FRAMES_NS window of
 * exclusive frames, at most 300 per process (10 minutes of play). Round 2:
 * the window opens at its first frame and the pacing worker takes the line
 * (dd_frames_take) and writes it with no lock held, as fx-scperf's cadence
 * line; the presenting thread (the game's Flip) never writes the log. */
static DWORD stats_records;
void dd_stats_frame(struct dd_device *d, uint64_t now) {
  if (d->stats.since && now >= d->stats.since)
    return;
  d->stats.since = now ? now : 1;
  dd_pacing_signal(d->stats.since + DD_FRAMES_NS); /* the worker takes the line then */
}
DWORD dd_frames_line(struct dd_device *d, uint64_t now, char *line, DWORD size) {
  if (!size || !d->stats.since || now < d->stats.since || now - d->stats.since < DD_FRAMES_NS)
    return 0;
  if (stats_records >= 300) {
    w32_fill(&d->stats, 0, sizeof(d->stats)); /* closed: nothing left for the worker */
    return 0;
  }
  char *at = line, *end = line + size - 1;
  const char *names[] = {"[ddraw] lease-frames window_ms=", " mode=", "x", "x", " backs=", " flips=",
                         " frames=", " partial=", " ticks=", " refused=", " palette_sets=", " dac_loads=",
                         " front_locks=", " front_dcs=", " front_blts=", " lost=", " restores="};
  const struct dd_surface *p = d->primary;
  uint64_t values[] = {(now - d->stats.since) / 1000000u, d->mode.width, d->mode.height, d->mode.bpp,
                       p ? p->count : 0, d->stats.flips, d->stats.frames, d->stats.partial, d->stats.ticks,
                       d->stats.refused, d->stats.palette_sets, d->stats.dac_loads, d->stats.front_locks,
                       d->stats.front_dcs, d->stats.front_blts, d->stats.lost, d->stats.restores};
  for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
    at = cadence_text(at, end, names[i]);
    at = cadence_number(at, end, values[i]);
  }
  *at = 0;
  stats_records++;
  /* fx-wormsflick: the same window's "[ddraw] lease-sync" line (a debug
   * record holds CIUKI_DEBUG_WRITE_MAX 240 bytes; lease-frames fills ~200),
   * which the worker takes right after this one (dd_sync_line). */
  d->sync_record.window_ms = (DWORD)values[0];
  d->sync_record.flips = d->stats.flips;
  d->sync_record.overrides = d->stats.flip_overrides;
  d->sync_record.with_frame = d->stats.palette_with_frame;
  d->sync_record.alone = d->stats.palette_alone;
  d->sync_record.retrace = d->stats.retrace_frames;
  d->sync_record.due = 1;
  /* Closed: the next frame or palette load opens the next window, so a
   * program that stopped presenting leaves the worker nothing to wake for. */
  w32_fill(&d->stats, 0, sizeof(d->stats));
  return (DWORD)(at - line);
}
/* fx-wormsflick: "[ddraw] lease-sync window_ms= flips= flip_overrides=
 * palette_with_frame= palette_alone= retrace_frames=" of the window whose
 * lease-frames line was just taken (0: none due). flip_overrides: Flips
 * with a target (front and target exchange their memory); palette_with_frame:
 * palette loads sent in the same present as a frame; palette_alone: loads
 * sent on their own (a SetEntries or the pacing worker, no frame); and
 * retrace_frames: frames the kernel showed at a vertical retrace with the
 * entries sent just before them (W32_DISPLAY_FRAME_RETRACE). */
DWORD dd_sync_line(struct dd_device *d, char *line, DWORD size) {
  if (!size || !d->sync_record.due)
    return 0;
  char *at = line, *end = line + size - 1;
  const char *names[] = {"[ddraw] lease-sync window_ms=", " flips=", " flip_overrides=",
                         " palette_with_frame=", " palette_alone=", " retrace_frames="};
  uint64_t values[] = {d->sync_record.window_ms, d->sync_record.flips, d->sync_record.overrides,
                       d->sync_record.with_frame, d->sync_record.alone, d->sync_record.retrace};
  for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
    at = cadence_text(at, end, names[i]);
    at = cadence_number(at, end, values[i]);
  }
  *at = 0;
  w32_fill(&d->sync_record, 0, sizeof(d->sync_record));
  return (DWORD)(at - line);
}
/* fx-wormsmatch round 2: the pending entries of D's primary palette to the
 * display (the caller checked the lease); on success the next load waits
 * for the next slot. */
static DDRESULT palette_load(struct dd_device *d, struct dd_surface *s, uint64_t now) {
  DWORD first = d->palette_first < 256 ? d->palette_first : 0;
  DWORD end = d->palette_end > first && d->palette_end <= 256 ? d->palette_end : 256;
  DDRESULT r = dd_backend->palette(&d->lease, first, end - first, s->dib.colors + first);
  if (r < 0)
    return r;
  dd_stats_frame(d, now); /* a palette fade without frames has its record too */
  d->stats.dac_loads++; /* fx-wormsmatch */
  d->palette_pending = 0;
  d->palette_first = 256;
  d->palette_end = 0;
  d->palette_due = dd_slot_after(now, 1);
  return r;
}
/* fx-wormsmatch round 2: a palette change on the exclusive primary. Windows
 * 98 DirectDraw changes only the hardware palette (DirectX 6 SDK,
 * IDirectDrawPalette::SetEntries: an 8-bit primary's palette is the
 * hardware's; DDPCAPS_VSYNC waits for the vertical blank): the pixels shown
 * do not change, and no frame of the front buffer is sent. The kernel says
 * which scanout it has: DD_PALETTE_SHOWN, the DAC showed the change; 0, a
 * scanout that converts the indices, whose next whole frame shows it, as
 * Wine 10.0 ddraw_palette_SetEntries redraws the front buffer
 * (ddraw_surface_update_frontbuffer). One load per 60 Hz slot (fx-ddraw8b),
 * on its own slot grid: a fade's SetEntries no longer moves the next
 * Flip's slot. Before, every change sent a whole frame of the current
 * front (host replay of Worms Armageddon's fade: flips=28 frames=37
 * palette_sets=9 per 2 s), which also shows a front buffer the game is
 * still drawing (Unlock, GetDC on the primary between Flips). */
BOOL dd_palette_flush(struct dd_device *d) {
  struct dd_surface *s = d->primary;
  if (!d->palette_pending || !s || s->lost || !s->palette || !dd_backend->palette ||
      !d->lease.active || __atomic_load_n(&d->presenting, __ATOMIC_SEQ_CST))
    return 0; /* a frame in the kernel signals the worker at its end (dd_present) */
  uint64_t now = dd_backend->clock_ns();
  if (now < d->palette_due) {
    dd_pacing_signal(d->palette_due);
    return 0;
  }
  DDRESULT r = palette_load(d, s, now);
  if (r < 0) {
    d->palette_due = dd_slot_after(now, 1); /* retried at the next slot */
    dd_pacing_signal(d->palette_due);
    return 0;
  }
  d->stats.palette_alone++; /* fx-wormsflick */
  if (r != DD_PALETTE_SHOWN) {
    d->damage_whole = 1; /* every visible pixel may change */
    d->dirty = 1;
    dd_present(s, 0, 1);
  }
  return 1;
}
DDRESULT dd_present(struct dd_surface *s, BOOL wait, DWORD interval) {
  struct dd_device *d = s->device;
  if (d->primary != s)
    return 0;
  dd_sync(d);
  if (s->lost)
    return DDERR_SURFACELOST;
  if (d->provider_busy || s->base.provider_busy) return DDERR_SURFACEBUSY;
  if (s->busy) {
    d->dirty = 1;
    return DDERR_WASSTILLDRAWING;
  }
  if (s->locked || s->dc) {
    d->dirty = 1;
    return 0;
  }
  DDRESULT synchronized = dd_provider_read(s);
  if (synchronized < 0) {
    d->dirty = 1;
    return synchronized;
  }
  (void)dd_resident_ensure(s);
  /* fx-scperf: a frame of this device is in the kernel (another thread's
   * present, the lock released): this change goes with the next slot. */
  if (__atomic_load_n(&d->presenting, __ATOMIC_SEQ_CST)) {
    d->dirty = 1;
    return 0;
  }
  uint64_t now = dd_backend->clock_ns();
  if (now < d->next_frame) {
    d->dirty = 1;
    if (!wait) {
      dd_pacing_signal(d->next_frame); /* fx-wormsmatch round 2: the worker sends it */
      return 0;
    }
    dd_backend->wait_ns(d->next_frame);
    dd_sync(d);
    if (s->lost)
      return DDERR_SURFACELOST;
    now = dd_backend->clock_ns();
  }
  DDRESULT r;
  BOOL retained = 0, exclusive = 0, retraced = 0;
  DWORD snapshot_unique = s->uniqueness;
  uint64_t started = now; /* fx-wormsflick: the slot this frame belongs to */
  if ((d->coop & DDSCL_EXCLUSIVE) && !d->windowed_shim) {
    if (!d->lease.active)
      return DDERR_NOEXCLUSIVEMODE;
    /* fx-wormsmatch round 2: entries changed since the last load go with
     * this frame. fx-wormsflick: always, whatever their slot: the program
     * set them for the frame it presents now (Worms Armageddon's DXMfc:
     * CDxPalette::StepFade -> SetEntries(0, 256) + SetPalette, then the
     * frame is drawn and flipped), and the kernel loads them in this
     * frame's own turn, at the vertical retrace before the copy. Waiting
     * for their slot sent this frame with the previous palette and loaded
     * the new one alone a slot later. */
    if (d->palette_pending && s->palette && dd_backend->palette) {
      r = palette_load(d, s, now);
      if (r < 0) {
        d->dirty = 1;
        d->palette_due = dd_slot_after(now, 1);
        dd_pacing_signal(d->palette_due);
        return r;
      }
      d->stats.palette_with_frame++;
    }
    if (d->gamma_pending && dd_backend->gamma) {
      r = dd_backend->gamma(&d->lease, &s->gamma);
      if (r) {
        d->dirty = 1;
        dd_pacing_signal(d->next_frame); /* fx-wormsmatch round 2: retried at a slot */
        return r;
      }
      d->gamma_pending = 0;
    }
    if (!s->resident_id && !dd_backend->frame && !dd_backend->frame_rect)
      return DDERR_UNSUPPORTED;
    /* fx-scperf: only the area changed since the last frame (the whole
     * primary when unknown, and at least once a second), and the kernel's
     * copy runs with the DirectDraw lock released. That lock used to be
     * held across the whole kernel present (trial upd12q, StarCraft
     * 640x480x8: 8.5 ms average, 52 ms peak per frame), so the program's
     * next Lock, Unlock or Blt waited behind the pacing worker's frame,
     * and the worker behind the program's (WaitOnAddress 450-770 ms per
     * second). The surface stays referenced, so its storage stays; a Lock
     * meanwhile writes the frame being read, as a program's writes to a
     * Windows 98 primary in video memory race the scan-out; a Flip waits
     * for the frame (dd_present_settle). */
    BOOL whole = d->damage_whole || !d->damage_any || now >= d->whole_due ||
                 !dd_backend->frame_rect;
    RECT area = d->damage_rect;
    struct w32_dib snapshot = s->dib;
    struct dd_lease lease = d->lease;
    BOOL by_tick = d->in_tick;
    d->damage_any = d->damage_whole = 0;
    d->dirty = 0;
    __atomic_store_n(&d->presenting, 1, __ATOMIC_SEQ_CST);
    dd_add(&s->base.interfaces[0]);
    retained = exclusive = 1;
    DWORD depth = dd_suspend();
    r=dd_resident_show(s,0);
    if (r==1) r = dd_backend->frame_rect ? dd_backend->frame_rect(&lease, &snapshot, whole ? 0 : &area)
                                        : dd_backend->frame(&lease, &snapshot);
    dd_resume(depth);
    if (r == DD_FRAME_RETRACE) { /* fx-wormsflick */
      retraced = 1;
      r = 0;
      d->stats.retrace_frames++;
    }
    /* fx-scperf round 2: the slot grid is taken after the kernel's copy,
     * as the kernel takes its own (display_present.c frame: next_frame
     * from the completion tick). */
    uint64_t done = dd_backend->clock_ns();
    dd_cadence_frame(d, now, done, r, by_tick);
    now = done;
    presented(d);
    if (r) {
      /* The change is still to be shown. */
      if (whole)
        d->damage_whole = 1;
      else
        dd_damage(s, &area);
      d->stats.refused++; /* fx-wormsmatch */
    } else {
      if (whole)
        d->whole_due = now + DD_WHOLE_REFRESH_NS;
      d->stats.frames++; /* fx-wormsmatch */
      d->stats.partial += !whole;
      d->stats.ticks += !!by_tick;
    }
    dd_stats_frame(d, now);
  } else {
    DWORD n = DD_MAX_RECTS;
    if (!s->clipper || !s->clipper->hwnd)
      return DDERR_NOCLIPLIST;
    /* fx-wormsflick: the clip list (up to DD_MAX_RECTS rectangles, 16 KiB)
     * from the heap, as Blt's since fx-gamesquit: the CiukiOS toolchain's
     * 4 KiB frame limit (ciuki-cc) holds for dd_present again. Allocated
     * and freed with the DirectDraw lock held. */
    RECT *rects = dd_alloc(DD_MAX_RECTS * sizeof(RECT));
    if (!rects)
      return DDERR_OUTOFMEMORY;
    /* USER may enter DirectDraw from a window procedure. Never take USER's
     * window lock while retaining ours; pin the buffer and its parent instead.
     * Busy blocks mutation/rebinding while the borrowed DIB is published. */
    uintptr_t hwnd = s->clipper->hwnd;
    struct w32_dib snapshot = s->dib;
    dd_add(&s->base.interfaces[0]);
    retained = 1;
    /* fx-d3dsav2d: a Blt, Lock or GetDC with its wait flag waits for this
     * present (dd_surface_idle); this thread's own reentrant calls do not. */
    const struct w32_services *svc = w32_get_services();
    s->busy_tid = svc->thread_id(svc->opaque);
    __atomic_store_n(&s->busy, 1, __ATOMIC_SEQ_CST);
    DWORD depth = dd_suspend();
    r = dd_backend->clip ? dd_backend->clip(hwnd, rects, &n) : DDERR_NOCLIPLIST;
    if (!r)
      r = dd_backend->window ? dd_backend->window(hwnd, &snapshot, rects, n)
                             : DDERR_UNSUPPORTED;
    dd_resume(depth);
    dd_free(rects);
    s->busy_tid = 0;
    __atomic_store_n(&s->busy, 0, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&s->busy_waiters, __ATOMIC_SEQ_CST))
      svc->wake_word(svc->opaque, (volatile uint32_t *)&s->busy);
    if (s->lost)
      r = DDERR_SURFACELOST;
  }
  if (!r) {
    if (d->lease.active) play_notify("ddraw.dll","frame");
    /* fx-scperf: an exclusive frame leaves dirty to the presents that
     * arrived while it was in the kernel. */
    if (!exclusive)
      d->dirty = retained && s->uniqueness != snapshot_unique;
    /* fx-wormsflick: a frame the kernel held for the vertical retrace ends
     * up to a refresh after its slot began; its next slot follows the slot
     * it was sent in, as the kernel's own deadline does
     * (display_present.c frame), so the wait never costs the next refresh
     * (the 60 Hz grid and the panel's 59.988 Hz drift through every phase). */
    d->next_frame = dd_slot_after(retraced ? started : now, interval);
  } else if (r == DDERR_SURFACELOST)
    dd_lose(d);
  else {
    d->dirty = 1;
    d->next_frame = dd_slot_after(now, 1);
  }
  if (retained)
    dd_release(&s->base.interfaces[0]);
  /* fx-wormsmatch round 2: what is left (a change that arrived during this
   * frame, a refused frame, entries waiting for their slot) is the pacing
   * worker's, at its slot. */
  if (d->dirty)
    dd_pacing_signal(d->next_frame);
  if (d->palette_pending)
    dd_pacing_signal(d->palette_due);
  return r;
}
void dd_palette_update(struct dd_palette *p, DWORD first, DWORD count) {
  for (struct dd_device *d = dd_devices; d; d = d->next)
    for (struct dd_surface *s = d->surfaces; s; s = s->next)
      if (s->palette == p) {
        s->uniqueness++;
        for (DWORD i = first; i < first + count; i++)
          s->dib.colors[i] = ((DWORD)p->colors[i].peRed << 16) |
                             ((DWORD)p->colors[i].peGreen << 8) |
                             p->colors[i].peBlue;
        if (s->dc)
          w32_gdi_bind_surface(s->dc, &s->dib);
        if (d->primary == s) {
          d->stats.palette_sets++; /* fx-wormsmatch */
          /* fx-ddraw8b: the hardware palette is loaded once per frame slot
           * from the entries changed since the last load. A fade that
           * calls SetEntries for every entry or several times per refresh
           * cost one DAC load per call (one VBE 4F09h each, a retrace wait
           * apiece with BL=80h). Windows 98 drivers that honour
           * DDPCAPS_VSYNC show the change at the next retrace too.
           * fx-wormsmatch round 2: with no frame of the front buffer when
           * the DAC shows it (dd_palette_flush). */
          dd_sync(d);
          if (d->lease.active && count && dd_backend->palette) {
            if (!d->palette_pending) {
              d->palette_first = first;
              d->palette_end = first + count;
            } else {
              if (first < d->palette_first)
                d->palette_first = first;
              if (first + count > d->palette_end)
                d->palette_end = first + count;
            }
            d->palette_pending = 1;
          }
          if ((d->coop & DDSCL_EXCLUSIVE) && !d->windowed_shim)
            dd_palette_flush(d);
          else
            dd_present(s, 0, 1); /* a window's frame converts with the new colours */
        }
      }
}
static DDRESULT API get_desc(DD *c, DDDESC *out) {
  GUARD;
  return dd_description(c, out, 0);
}
static DDRESULT API get_pixel(DD *c, DDPF *out) {
  GUARD;
  if (!out || out->size != 32)
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  if (s->format.size) *out = s->format;
  else dd_pixel_format(&s->dib, out);
  return 0;
}
static DDRESULT API get_caps(DD *c, DWORD *out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  out[0] = ((struct dd_surface *)c->owner)->caps;
  if (c->generation >= 4)
    out[1] = out[2] = out[3] = 0;
  return 0;
}
static DDRESULT API is_lost(DD *c) {
  GUARD;
  struct dd_surface *s = c->owner;
  dd_sync(s->device);
  return s->lost ? DDERR_SURFACELOST : 0;
}
static DDRESULT API restore(DD *c) {
  GUARD;
  struct dd_surface *s = c->owner;
  struct dd_device *d = s->device;
  dd_sync(d);
  if (!s->lost)
    return 0;
  if (s->implicit)
    return DDERR_IMPLICITLYCREATED;
  if (s->locked || s->dc || s->busy || s->base.provider_busy || d->provider_busy)
    return DDERR_SURFACEBUSY;
  if (d->mode_set && d->lease.active &&
      (d->lease.width != d->mode.width || d->lease.height != d->mode.height ||
       d->lease.bpp != d->mode.bpp))
    return DDERR_WRONGMODE;
  /* fx-wormsrun: an exclusive owner that put the desktop mode back itself
   * (RestoreDisplayMode: no mode outstanding, mode_set 0) still owns the
   * device; its lost off-screen surfaces restore at once, as Wine 10.0
   * ddraw_surface7_Restore does after ddraw7_RestoreDisplayMode moved the
   * device to NOT_RESTORED (ddraw_update_lost_surfaces -> OK). Team17's
   * DirectX2D.dll relocks its bitmaps through Lock -> DDERR_SURFACELOST ->
   * Restore between _reDisplayCloseVideo and the next OpenVideo. A lease
   * revoked under a set mode (deactivation) and the primary chain, which
   * needs a lease to be shown, keep DDERR_NOEXCLUSIVEMODE. */
  if ((d->coop & DDSCL_EXCLUSIVE) && !d->lease.active && !d->windowed_shim &&
      (d->mode_set || (s->caps & DDSCAPS_PRIMARYSURFACE)))
    return DDERR_NOEXCLUSIVEMODE;
  if ((s->caps & DDSCAPS_PRIMARYSURFACE) &&
      (s->dib.width != d->mode.width || s->dib.height != d->mode.height ||
       s->dib.bpp != d->mode.bpp))
    return DDERR_WRONGMODE;
  for (DWORD i = 0; i < s->count; i++)
    if (s->attached[i]->locked || s->attached[i]->dc)
      return DDERR_SURFACEBUSY;
  s->lost = 0;
  dd_resident_forget(s);
  s->uniqueness++;
  if (s->device && s->device->primary == s)
    s->device->stats.restores++; /* fx-wormsmatch */
  dd_damage(s, 0); /* fx-scperf: the restored primary goes out whole */
  if (s->allocation)
    w32_fill(s->allocation, 0, s->allocation_bytes);
  for (DWORD i = 0; i < s->count; i++)
    if (s->attached[i]->implicit) {
      struct dd_surface *b = s->attached[i];
      dd_resident_forget(b);
      b->lost = 0;
      b->uniqueness++;
      if (b->allocation)
        w32_fill(b->allocation, 0, b->allocation_bytes);
      dd_provider_modified(b);
    }
  return 0;
}
static DDRESULT API lock_surface(DD *c, const RECT *rect, DDDESC *out,
                                 DWORD flags, void *event) {
  GUARD;
  struct dd_surface *s = c->owner;
  dd_sync(s->device);
  if (!out || event ||
      out->size != (c->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC)) ||
      (flags & ~0x70b9u))
    return DDERR_INVALIDPARAMS;
  if (s->lost)
    return DDERR_SURFACELOST;
  /* fx-t31-ddraw: a lock that fails past the lost check (busy, still
   * drawing, invalid rectangle) hands back lpSurface NULL, never the
   * caller's stale pointer: Wine 10.0 dlls/ddraw/surface.c surface_lock
   * ("Windows zeroes this if the rect is invalid"), reached after
   * ddraw_surface7_Lock's DDERR_SURFACELOST return. */
  out->pixels = 0;
  if (s->locked || s->dc)
    return DDERR_SURFACEBUSY;
  DWORD waiting = (flags & DDLOCK_WAIT) ||
                  (c->generation == 7 && !(flags & DDLOCK_DONOTWAIT));
  DDRESULT r = dd_surface_ready(s, waiting, 1);
  if (r)
    return r;
  RECT area = rect ? *rect : (RECT){0, 0, s->dib.width, s->dib.height};
  if (!dd_rect_valid(area, &s->dib))
    return DDERR_INVALIDRECT;
  r=dd_resident_read(s);
  if (r<0) return r;
  s->locked = 1;
  s->lock_flags = flags;
  s->lock_rect = area;
  s->lock_pointer =
      s->dib.bits + area.top * s->dib.pitch + area.left * (s->dib.bpp / 8);
  dd_description(c, out, 1);
  out->width = area.right - area.left;
  out->height = area.bottom - area.top;
  return 0;
}
static DDRESULT API unlock_surface(DD *c, const void *rect_or_pointer) {
  GUARD;
  struct dd_surface *s = c->owner;
  if (!s->locked)
    return DDERR_NOTLOCKED;
  if (rect_or_pointer) {
    if (c->generation < 4) {
      if (rect_or_pointer != s->lock_pointer)
        return DDERR_INVALIDPARAMS;
    } else {
      const RECT *r = rect_or_pointer;
      if (r->left != s->lock_rect.left || r->top != s->lock_rect.top ||
          r->right != s->lock_rect.right || r->bottom != s->lock_rect.bottom)
        return DDERR_INVALIDRECT;
    }
  }
  DWORD flags = s->lock_flags;
  s->locked = 0;
  s->lock_pointer = 0;
  dd_sync(s->device);
  if (s->lost)
    return DDERR_SURFACELOST;
  if (!(flags & DDLOCK_READONLY)) {
    s->uniqueness++;
    if (s->device && s->device->primary == s)
      s->device->stats.front_locks++; /* fx-wormsmatch */
    dd_damage(s, &s->lock_rect); /* fx-scperf: Wine 10.0 primary_lock */
    return dd_present(s, 0, 1);
  }
  return 0;
}
static DDRESULT API get_dc(DD *c, HDC *out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  struct dd_surface *s = c->owner;
  if (s->dc)
    return DDERR_DCALREADYCREATED;
  DDRESULT r = dd_surface_ready(s, 1, 1);
  if (r)
    return r;
  dd_resident_dc(s,1);
  if (!s->resident_dc && dd_resident_read(s)<0) return DDERR_SURFACELOST;
  s->dc = w32_gdi_surface_dc(&s->dib, (POINT){0, 0}, 0, 0);
  if (!s->dc)
    return DDERR_OUTOFMEMORY;
  *out = s->dc;
  return 0;
}
static DDRESULT API release_dc(DD *c, HDC dc) {
  GUARD;
  struct dd_surface *s = c->owner;
  if (!dc || dc != s->dc)
    return DDERR_INVALIDPARAMS;
  if (!DeleteDC(dc))
    return DDERR_INVALIDPARAMS;
  if (s->resident_dc) s->resident_stale=1; /* every GDI write already reached VRAM */
  dd_resident_dc(s,0);
  s->dc = 0;
  s->uniqueness++;
  if (s->device && s->device->primary == s)
    s->device->stats.front_dcs++; /* fx-wormsmatch */
  dd_damage(s, 0); /* fx-scperf: GDI may have drawn anywhere */
  dd_sync(s->device);
  return s->lost ? DDERR_SURFACELOST : dd_present(s, 0, 1);
}
static DDRESULT API set_palette(DD *c, DD *palette) {
  GUARD;
  if ((((struct dd_surface *)c->owner)->base.provider_busy || ((struct dd_surface *)c->owner)->device->provider_busy))
    return DDERR_SURFACEBUSY;
  struct dd_surface *s = c->owner;
  if (s->dib.bpp != 8)
    return DDERR(320);
  /* fx-wormsdd round 2: by vtable (objects.c dd_interface_is). */
  if (palette && !dd_interface_is(palette, 3))
    return DDERR_INVALIDPARAMS;
  struct dd_palette *p = palette ? palette->owner : 0;
  if (p)
    dd_add(palette);
  if (s->palette)
    dd_release(&s->palette->base.interfaces[0]);
  s->palette = p;
  if (p)
    dd_palette_update(p, 0, 256);
  return 0;
}
static DDRESULT API get_palette(DD *c, DD **out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  struct dd_palette *p = ((struct dd_surface *)c->owner)->palette;
  if (!p)
    return DDERR_NOPALETTEATTACHED;
  *out = &p->base.interfaces[0];
  dd_add(*out);
  return 0;
}
static DDRESULT API set_clipper(DD *c, DD *clipper) {
  GUARD;
  if ((((struct dd_surface *)c->owner)->base.provider_busy || ((struct dd_surface *)c->owner)->device->provider_busy))
    return DDERR_SURFACEBUSY;
  if (clipper && !dd_interface_is(clipper, 4))
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  if (clipper)
    dd_add(clipper);
  if (s->clipper)
    dd_release(&s->clipper->base.interfaces[0]);
  s->clipper = clipper ? clipper->owner : 0;
  return 0;
}
static DDRESULT API get_clipper(DD *c, DD **out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  struct dd_clipper *p = ((struct dd_surface *)c->owner)->clipper;
  if (!p)
    return DDERR_NOCLIPPERATTACHED;
  *out = &p->base.interfaces[0];
  dd_add(*out);
  return 0;
}
static DDRESULT API set_key(DD *c, DWORD flags, const DDKEY *key) {
  GUARD;
  struct dd_surface *s = c->owner;
  if (s->base.provider_busy || s->device->provider_busy) return DDERR_SURFACEBUSY;
  DWORD kind = flags & ~DDCKEY_COLORSPACE;
  if (kind != DDCKEY_SRCBLT && kind != DDCKEY_DESTBLT)
    return DDERR_INVALIDPARAMS;
  if (key && key->low > key->high && (flags & DDCKEY_COLORSPACE))
    return DDERR_INVALIDPARAMS;
  if (!key) {
    s->keys &= ~kind;
    return 0;
  }
  DDKEY value = *key;
  if (!(flags & DDCKEY_COLORSPACE))
    value.high = value.low;
  if (kind == DDCKEY_SRCBLT)
    s->source_key = value;
  else
    s->dest_key = value;
  s->keys |= kind;
  return 0;
}
static DDRESULT API get_key(DD *c, DWORD flags, DDKEY *out) {
  GUARD;
  struct dd_surface *s = c->owner;
  if (!out || (flags != DDCKEY_SRCBLT && flags != DDCKEY_DESTBLT))
    return DDERR_INVALIDPARAMS;
  if (!(s->keys & flags))
    return DDERR_NOCOLORKEY;
  *out = flags == DDCKEY_SRCBLT ? s->source_key : s->dest_key;
  return 0;
}
static DDRESULT API add_attached(DD *c, DD *other) {
  GUARD;
  if ((((struct dd_surface *)c->owner)->base.provider_busy || ((struct dd_surface *)c->owner)->device->provider_busy))
    return DDERR_SURFACEBUSY;
  if (!dd_interface_is(other, 2))
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner, *b = other->owner;
  if ((b->caps & DDSCAPS_ZBUFFER) && s != b && b->device == s->device
      && b->dib.width == s->dib.width && b->dib.height == s->dib.height
      && !(s->caps & DDSCAPS_ZBUFFER) && !b->implicit) {
    if (s->depth) return s->depth == b ? DDERR(10) : DDERR_INVALIDCAPS;
    s->depth = b; dd_add(other); return 0;
  }
  if (s == b || s->count >= 3 || b->device != s->device ||
      b->dib.width != s->dib.width || b->dib.height != s->dib.height ||
      (!(b->caps & DDSCAPS_ZBUFFER) && (b->dib.bpp != s->dib.bpp || b->dib.pitch != s->dib.pitch ||
      b->dib.masks[0] != s->dib.masks[0] || b->dib.masks[1] != s->dib.masks[1] ||
      b->dib.masks[2] != s->dib.masks[2])) || b->count || b->implicit)
    return DDERR_INVALIDCAPS;
  for (DWORD i = 0; i < s->count; i++)
    if (s->attached[i] == b)
      return DDERR(10);
  s->attached[s->count++] = b;
  dd_add(other);
  return 0;
}
static DDRESULT API delete_attached(DD *c, DWORD flags, DD *other) {
  GUARD;
  if ((((struct dd_surface *)c->owner)->base.provider_busy || ((struct dd_surface *)c->owner)->device->provider_busy))
    return DDERR_SURFACEBUSY;
  if (flags || !dd_interface_is(other,2))
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  if (s->depth && s->depth == other->owner) {
    struct dd_surface *depth = s->depth; s->depth = 0;
    dd_release(&depth->base.interfaces[0]); return 0;
  }
  for (DWORD i = 0; i < s->count; i++)
    if (s->attached[i] == other->owner) {
      if (s->attached[i]->implicit)
        return DDERR_IMPLICITLYCREATED;
      struct dd_surface *b = s->attached[i];
      for (DWORD k = i + 1; k < s->count; k++)
        s->attached[k - 1] = s->attached[k];
      s->count--;
      dd_release(&b->base.interfaces[0]);
      return 0;
    }
  return DDERR_NOTFOUND;
}
static DDRESULT API get_attached(DD *c, const DWORD *caps, DD **out) {
  GUARD;
  if (!out || !caps)
    return DDERR_INVALIDPARAMS;
  *out = 0;
  struct dd_surface *s = c->owner;
  if (s->depth && (s->depth->caps & *caps) == *caps) {
    DWORD index = c->generation == 7 ? 4 : c->generation == 4 ? 3 : c->generation == 3 ? 2 : c->generation == 2 ? 1 : 0;
    *out = &s->depth->base.interfaces[index]; dd_add(*out); return 0;
  }
  for (DWORD i = 0; i < s->count; i++)
    if ((s->attached[i]->caps & *caps) == *caps) {
      *out = &s->attached[i]->base.interfaces[c->generation == 7   ? 4
                                              : c->generation == 4 ? 3
                                              : c->generation == 3 ? 2
                                              : c->generation == 2 ? 1
                                                                   : 0];
      dd_add(*out);
      return 0;
    }
  return DDERR_NOTFOUND;
}
static DDRESULT API enum_attached(DD *c, void *context,
                                  DDRESULT(API *callback)(DD *, DDDESC *,
                                                          void *)) {
  GUARD;
  if (!callback)
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  DD *snapshot[4];
  BOOL modern = c->generation >= 4;
  DWORD count = s->count, index = c->generation == 7   ? 4
                                  : c->generation == 4 ? 3
                                  : c->generation == 3 ? 2
                                  : c->generation == 2 ? 1
                                                       : 0;
  for (DWORD i = 0; i < count; i++) {
    snapshot[i] = &s->attached[i]->base.interfaces[index];
    dd_add(snapshot[i]);
  }
  if (s->depth) { snapshot[count] = &s->depth->base.interfaces[index]; dd_add(snapshot[count++]); }
  BOOL more = 1;
  for (DWORD i = 0; i < count; i++) {
    if (more) {
      DDDESC2 desc = {0};
      desc.old.size = modern ? sizeof(desc) : sizeof(desc.old);
      dd_description(snapshot[i], &desc.old, 0);
      dd_add(snapshot[i]);
      DWORD depth = dd_suspend();
      more = callback(snapshot[i], &desc.old, context) != 0;
      dd_resume(depth);
    }
    dd_release(snapshot[i]);
  }
  return 0;
}
static DDRESULT API flip(DD *c, DD *target, DWORD flags) {
  GUARD;
  struct dd_surface *s = c->owner;
  if (target && !dd_interface_is(target,2)) return DDERR_INVALIDPARAMS;
  if (flags & ~(DDFLIP_WAIT | DDFLIP_NOVSYNC | DDFLIP_DONOTWAIT | 0x07000000u))
    return DDERR_INVALIDPARAMS;
  DWORD interval = (flags >> 24) & 7;
  if (interval > 4)
    return DDERR_INVALIDPARAMS;
  if (!interval)
    interval = 1;
  /* fx-scperf: a frame still in the kernel reads the front buffer's
   * storage, which the rotation hands to a back buffer the program draws
   * into next: wait for it first, as a flip waits for the pending one.
   * From here the lock stays held, so no other frame starts. Without
   * DDFLIP_WAIT the caller hears DDERR_WASSTILLDRAWING instead, as for a
   * flip still pending in hardware. */
  if (__atomic_load_n(&s->device->presenting, __ATOMIC_SEQ_CST) &&
      !((flags & DDFLIP_WAIT) || (c->generation == 7 && !(flags & DDFLIP_DONOTWAIT))))
    return DDERR_WASSTILLDRAWING;
  dd_present_settle(s->device);
  DWORD gpu_flags = flags;
  if (c->generation == 7 && !(flags & DDFLIP_DONOTWAIT)) gpu_flags |= DDFLIP_WAIT;
  DDRESULT gpu = dd_provider_flip(s,target,gpu_flags,interval);
  if (gpu != 1) return gpu;
  /* fx-d3dsav2d review (Low 2): the DirectDraw 7 default is DDFLIP_WAIT. */
  DDRESULT r = dd_surface_ready(s, gpu_flags, DDFLIP_WAIT);
  if (r)
    return r;
  if (!(s->caps & DDSCAPS_FLIP) || !s->count)
    return DDERR_NOTFLIPPABLE;
  DWORD offset = 1;
  if (target) {
    for (offset = 1; offset <= s->count; offset++)
      if (s->attached[offset - 1] == target->owner)
        break;
    if (offset > s->count)
      return DDERR_INVALIDPARAMS;
  }
  for (DWORD i = 0; i < s->count; i++) {
    struct dd_surface *back = s->attached[i];
    if (back->dib.pitch != s->dib.pitch || back->dib.size != s->dib.size ||
        back->dib.masks[0] != s->dib.masks[0] ||
        back->dib.masks[1] != s->dib.masks[1] ||
        back->dib.masks[2] != s->dib.masks[2])
      return DDERR_INVALIDCAPS;
    r = dd_surface_ready(back, gpu_flags, DDFLIP_WAIT);
    if (r)
      return r;
  }
  struct dd_device *d = s->device;
  BOOL wait = (flags & DDFLIP_WAIT) ||
              (c->generation == 7 && !(flags & DDFLIP_DONOTWAIT));
  if (!(flags & DDFLIP_NOVSYNC) && dd_backend->clock_ns() < d->next_frame &&
      !wait)
    return DDERR_WASSTILLDRAWING;
  if (!(d->coop & DDSCL_EXCLUSIVE) || d->windowed_shim) {
    struct dd_surface *b = s->attached[offset - 1];
    for (DWORD y = 0; y < s->dib.height; y++)
      w32_copy(s->dib.bits + y * s->dib.pitch, b->dib.bits + y * b->dib.pitch,
               s->dib.width * (s->dib.bpp / 8));
    s->uniqueness++;
    dd_provider_modified(s);
    dd_damage(s, 0);
    return dd_present(s, wait, interval);
  }
  d->stats.flips++; /* fx-wormsmatch */
  BOOL resident_chain=dd_resident_ensure(s);
  uint64_t resident_started=dd_backend->clock_ns();
  for (DWORD i=0;i<s->count;i++) resident_chain=dd_resident_ensure(s->attached[i]) && resident_chain;
  if (resident_chain) {
    if (!(flags&DDFLIP_NOVSYNC) && dd_backend->clock_ns()<d->next_frame) dd_backend->wait_ns(d->next_frame);
    dd_sync(d);
    if (s->lost) return DDERR_SURFACELOST;
    if (d->palette_pending && s->palette && dd_backend->palette) {
      r=palette_load(d,s,dd_backend->clock_ns());
      if (r<0) return r;
      d->stats.palette_with_frame++;
    }
    if (d->gamma_pending && dd_backend->gamma) {
      r=dd_backend->gamma(&d->lease,&s->gamma);
      if (r) return r;
      d->gamma_pending=0;
    }
    /* A failed hardware flip leaves memory associations unchanged. */
    DWORD show_flags=((flags&DDFLIP_NOVSYNC) ? CIUKI_PRESENT2D_NOVSYNC:0) |
        (!wait ? CIUKI_PRESENT2D_DONOTWAIT:0);
    r=dd_resident_show(s->attached[offset-1],show_flags);
    if (r) return r;
    /* The departing front may contain USER/GDI writes unknown to its RAM
     * staging. Its new back-buffer owner must read that shared image on
     * CPU access, even if the primary's last Lock had cleared stale. */
    s->resident_stale=1;
  } else {
    r=dd_resident_read(s);
    if (r<0) return r;
    dd_resident_forget(s);
    for (DWORD i=0;i<s->count;i++) {
      r=dd_resident_read(s->attached[i]);
      if (r<0) return r;
      dd_resident_forget(s->attached[i]);
    }
  }
  d->stats.flip_overrides += !!target; /* fx-wormsflick */
  /* Rotate backing ownership, preserving identity and attached palettes/DCs.
   * fx-wormsflick: with a target override only the front buffer and that
   * target exchange their memory; the other back buffers keep theirs.
   * Wine 9.0 dlls/ddraw/surface.c ddraw_surface1_Flip (src_impl: the front
   * takes the target's texture, the target the front's) and its conformance
   * test dlls/ddraw/tests/ddraw2.c test_flip, which runs on Windows:
   * Flip(frontbuffer, backbuffer1/2/3) leaves the other back buffers'
   * colours unchanged. Worms Armageddon's DirectX2D.dll opens its 3-buffer
   * mode (_reDisplayOpenVideo(640, 480, 8, 3, 0): dwBackBufferCount 2) and
   * flips every frame with Flip(primary, back buffer, DDFLIP_WAIT)
   * (_reDisplaySwapBuffers, 100019C0h); the whole-chain rotation made the
   * buffer it draws into the one shown two flips earlier, not the one shown
   * last, and DXMfc's renderer redraws a change into the two buffers of a
   * swap pair only (trial upd12t: "le intro flickerano tanto"). */
  if (target) {
    struct dd_surface *t = s->attached[offset - 1];
    void *allocation = s->allocation;
    DWORD bytes = s->allocation_bytes;
    uint8_t *bits = s->dib.bits;
    DWORD resident_id=s->resident_id, resident_stale=s->resident_stale;
    s->resident_id=t->resident_id; s->resident_stale=t->resident_stale;
    t->resident_id=resident_id; t->resident_stale=resident_stale;
    s->allocation = t->allocation;
    s->allocation_bytes = t->allocation_bytes;
    s->dib.bits = t->dib.bits;
    t->allocation = allocation;
    t->allocation_bytes = bytes;
    t->dib.bits = bits;
    s->uniqueness++;
    t->uniqueness++;
    dd_provider_modified(t);
  } else {
    void *allocation = s->allocation;
    DWORD bytes = s->allocation_bytes;
    uint8_t *bits = s->dib.bits;
    struct dd_surface *previous = s;
    DWORD resident_id=s->resident_id, resident_stale=s->resident_stale;
    for (DWORD i = 0; i < s->count; i++) {
      struct dd_surface *b = s->attached[i];
      previous->resident_id=b->resident_id; previous->resident_stale=b->resident_stale;
      previous->allocation = b->allocation;
      previous->allocation_bytes = b->allocation_bytes;
      previous->dib.bits = b->dib.bits;
      previous->uniqueness++;
      dd_provider_modified(previous);
      previous = b;
    }
    previous->allocation = allocation;
    previous->resident_id=resident_id; previous->resident_stale=resident_stale;
    previous->allocation_bytes = bytes;
    previous->dib.bits = bits;
    previous->uniqueness++;
    dd_provider_modified(previous);
  }
  dd_provider_modified(s);
  if (resident_chain) {
    /* SHOW already presented this exact allocation before rotation. A
     * second ordinary present would lose NOVSYNC/DONOTWAIT and could fail
     * after the front associations have committed. Complete accounting here. */
    uint64_t done=dd_backend->clock_ns();
    dd_cadence_frame(d,resident_started,done,0,0);
    d->stats.frames++;
    dd_stats_frame(d,done);
    d->dirty=d->damage_any=d->damage_whole=0;
    d->next_frame=dd_slot_after(done,interval);
    play_notify("ddraw.dll","frame");
    return 0;
  }
  dd_damage(s, 0); /* fx-scperf: a flip shows another whole buffer */
  return dd_present(s, wait, interval);
}
static DDRESULT API status(DD *c, DWORD flags) {
  GUARD;
  if (flags != 1 && flags != 2)
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  dd_sync(s->device);
  return s->lost ? DDERR_SURFACELOST : s->busy ? DDERR_WASSTILLDRAWING : 0;
}
static DDRESULT API get_dd(DD *c, void **out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  *out = &s->device->base.interfaces[c->generation == 7   ? 3
                                     : c->generation >= 4 ? 2
                                                          : 0];
  dd_add(*out);
  return 0;
}
static DDRESULT API page(DD *c, DWORD flags) {
  (void)c;
  return flags ? DDERR_INVALIDPARAMS : 0;
}
static DDRESULT API set_desc(DD *c, const DDDESC *in, DWORD flags) {
  GUARD;
  struct dd_surface *s = c->owner;
  if (!in || flags ||
      in->size != (c->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC)) ||
      (in->flags & ~(DDSD_LPSURFACE | DDSD_PITCH)) ||
      !(in->flags & DDSD_LPSURFACE) || !in->pixels ||
      !(s->caps & DDSCAPS_SYSTEMMEMORY) || s->implicit)
    return DDERR_INVALIDPARAMS;
  /* fx-scperf: never free storage a frame in the kernel still reads; the
   * checks below run after the wait, with the lock held throughout. */
  if (s->device && s->device->primary == s)
    dd_present_settle(s->device);
  DDRESULT r = dd_surface_ready(s, 1, 1);
  if (r)
    return r;
  struct w32_dib d = s->dib;
  d.bits = in->pixels;
  if (in->flags & DDSD_PITCH) {
    if (in->pitch <= 0)
      return DDERR_INVALIDPARAMS;
    d.pitch = in->pitch;
  }
  if ((uint64_t)d.pitch * d.height > 0x7fffffff)
    return DDERR_INVALIDPARAMS;
  d.size = d.pitch * d.height;
  if (!w32_dib_validate(&d))
    return DDERR_INVALIDPARAMS;
  dd_free(s->allocation);
  dd_bytes -= s->charge;
  s->allocation = 0;
  s->allocation_bytes = 0;
  s->charge = 0;
  s->dib = d;
  s->uniqueness++;
  dd_damage(s, 0); /* fx-scperf: new storage */
  return 0;
}
static struct dd_private **private_slot(struct dd_surface *s,
                                        const DDGUID *key) {
  struct dd_private **at = &s->private_data;
  while (*at && !dd_equal(&(*at)->key, key))
    at = &(*at)->next;
  return at;
}
static DDRESULT API free_private(DD *c, const DDGUID *key) {
  GUARD;
  if (!key)
    return DDERR_INVALIDPARAMS;
  struct dd_private **at = private_slot(c->owner, key), *p = *at;
  if (!p)
    return DDERR_NOTFOUND;
  *at = p->next;
  if (p->flags & DDSPD_IUNKNOWNPOINTER) {
    DD *o = p->data;
    DWORD(API * release)(DD *) = (void *)o->vt[2];
    release(o);
  } else
    dd_free(p->data);
  dd_free(p);
  return 0;
}
static DDRESULT API set_private(DD *c, const DDGUID *key, void *in, DWORD size,
                                DWORD flags) {
  GUARD;
  if (!key || !in || (flags & ~3u) || size > 16 * 1024 * 1024 ||
      ((flags & DDSPD_IUNKNOWNPOINTER) && size != sizeof(void *)))
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  struct dd_private *p = dd_alloc(sizeof(*p));
  if (!p)
    return DDERR_OUTOFMEMORY;
  p->key = *key;
  p->size = size;
  p->flags = flags;
  p->uniqueness = s->uniqueness;
  if (flags & DDSPD_IUNKNOWNPOINTER) {
    p->data = in;
    DD *o = in;
    DWORD(API * add)(DD *) = (void *)o->vt[1];
    add(o);
  } else {
    p->data = dd_alloc(size);
    if (!p->data) {
      dd_free(p);
      return DDERR_OUTOFMEMORY;
    }
    w32_copy(p->data, in, size);
  }
  free_private(c, key);
  p->next = s->private_data;
  s->private_data = p;
  return 0;
}
static DDRESULT API get_private(DD *c, const DDGUID *key, void *out,
                                DWORD *size) {
  GUARD;
  if (!key || !size)
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  struct dd_private *p = *private_slot(s, key);
  if (!p)
    return DDERR_NOTFOUND;
  if ((p->flags & DDSPD_VOLATILE) && p->uniqueness != s->uniqueness)
    return DDERR_EXPIRED;
  DWORD capacity = *size;
  *size = p->size;
  if (!out || capacity < p->size)
    return DDERR_MOREDATA;
  if (p->flags & DDSPD_IUNKNOWNPOINTER) {
    *(void **)out = p->data;
    DD *o = p->data;
    DWORD(API * add)(DD *) = (void *)o->vt[1];
    add(o);
  } else
    w32_copy(out, p->data, p->size);
  return 0;
}
static DDRESULT API get_unique(DD *c, DWORD *out) {
  GUARD;
  if (!out)
    return DDERR_INVALIDPARAMS;
  *out = ((struct dd_surface *)c->owner)->uniqueness;
  return 0;
}
static DDRESULT API change_unique(DD *c) {
  GUARD;
  struct dd_surface *s = c->owner;
  if (!++s->uniqueness)
    s->uniqueness++;
  return 0;
}
static DDRESULT API gamma_get(DD *c, DWORD flags, DDGAMMA *out) {
  GUARD;
  if (flags || !out)
    return DDERR_INVALIDPARAMS;
  *out = ((struct dd_surface *)c->owner)->gamma;
  return 0;
}
static DDRESULT API gamma_set(DD *c, DWORD flags, const DDGAMMA *in) {
  GUARD;
  if ((flags & ~1u) || !in)
    return DDERR_INVALIDPARAMS;
  struct dd_surface *s = c->owner;
  s->gamma = *in;
  dd_sync(s->device);
  if (s->device->lease.active && dd_backend->gamma) {
    DDRESULT result = dd_backend->gamma(&s->device->lease, in);
    s->device->gamma_pending = result != 0;
    return result;
  }
  return 0;
}
static DDRESULT API color_get(DD *c, DDCOLOR *out) {
  GUARD;
  if (!out || out->size != sizeof(*out))
    return DDERR_INVALIDPARAMS;
  *out = ((struct dd_surface *)c->owner)->color;
  return 0;
}
static DDRESULT API color_set(DD *c, const DDCOLOR *in) {
  GUARD;
  if (!in || in->size != sizeof(*in))
    return DDERR_INVALIDPARAMS;
  ((struct dd_surface *)c->owner)->color = *in;
  return 0;
}
const void *const dd_gamma_vt[] = {dd_query, dd_add, dd_release, gamma_get,
                                   gamma_set};
const void *const dd_color_vt[] = {dd_query, dd_add, dd_release, color_get,
                                   color_set};
static DDRESULT API batch(DD *c, void *batch, DWORD count, DWORD flags) {
  (void)c;
  (void)batch;
  (void)count;
  (void)flags;
  return DDERR_UNSUPPORTED;
}
static DDRESULT API overlay_dirty(DD *c, RECT *r) {
  (void)c;
  (void)r;
  return DDERR_NOOVERLAYHW;
}
static DDRESULT API overlay_enum(DD *c, DWORD flags, void *context,
                                 void *callback) {
  (void)c;
  (void)flags;
  (void)context;
  (void)callback;
  return DDERR_NOOVERLAYHW;
}
static DDRESULT API overlay_position(DD *c, LONG *x, LONG *y) {
  (void)c;
  (void)x;
  (void)y;
  return DDERR_NOOVERLAYHW;
}
static DDRESULT API surface_initialize(DD *c, DD *d, DDDESC *desc) {
  (void)c;
  (void)d;
  (void)desc;
  return DDERR(5);
}
static DDRESULT API overlay_set_position(DD *c, LONG x, LONG y) {
  (void)c;
  (void)x;
  (void)y;
  return DDERR_NOOVERLAYHW;
}
static DDRESULT API overlay_update(DD *c, RECT *source, DD *dest,
                                   RECT *destination, DWORD flags, void *fx) {
  (void)c;
  (void)source;
  (void)dest;
  (void)destination;
  (void)flags;
  (void)fx;
  return DDERR_NOOVERLAYHW;
}
static DDRESULT API overlay_display(DD *c, DWORD flags) {
  (void)c;
  (void)flags;
  return DDERR_NOOVERLAYHW;
}
static DDRESULT API overlay_order(DD *c, DWORD flags, DD *reference) {
  (void)c;
  (void)flags;
  (void)reference;
  return DDERR_NOOVERLAYHW;
}
static DDRESULT API texture_set(DD *c, DWORD value) {
  (void)c;
  (void)value;
  return DDERR_INVALIDCAPS;
}
static DDRESULT API texture_get(DD *c, DWORD *value) {
  (void)c;
  if (value)
    *value = 0;
  return DDERR_INVALIDCAPS;
}
DDRESULT API dd_blt(DD *, const RECT *, DD *, const RECT *, DWORD,
                    const DDFX *);
DDRESULT API dd_blt_fast(DD *, DWORD, DWORD, DD *, const RECT *, DWORD);
#define SURFACE_COMMON                                                         \
  dd_query, dd_add, dd_release, add_attached, overlay_dirty, dd_blt, batch,    \
      dd_blt_fast, delete_attached, enum_attached, overlay_enum, flip,         \
      get_attached, status, get_caps, get_clipper, get_key, get_dc, status,    \
      overlay_position, get_palette, get_pixel, get_desc, surface_initialize,  \
      is_lost, lock_surface, release_dc, restore, set_clipper, set_key,        \
      overlay_set_position, set_palette, unlock_surface, overlay_update,       \
      overlay_display, overlay_order
const void *const dd_surface_vt[5][49] = {
    {SURFACE_COMMON},
    {SURFACE_COMMON, get_dd, page, page},
    {SURFACE_COMMON, get_dd, page, page, set_desc},
    {SURFACE_COMMON, get_dd, page, page, set_desc, set_private, get_private,
     free_private, get_unique, change_unique},
    {SURFACE_COMMON, get_dd, page, page, set_desc, set_private, get_private,
     free_private, get_unique, change_unique, texture_set, texture_get,
     texture_set, texture_get}};
