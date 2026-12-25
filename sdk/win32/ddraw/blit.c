/* Scalar transfers over the existing DIB engine. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "internal.h"
static BOOL in_key(DWORD pixel, DDKEY key) {
  return pixel >= key.low && pixel <= key.high;
}
static BOOL visible(const RECT *rects, DWORD n, int x, int y) {
  for (DWORD i = 0; i < n; i++)
    if (x >= rects[i].left && x < rects[i].right && y >= rects[i].top &&
        y < rects[i].bottom)
      return 1;
  return 0;
}
/* fx-gamesquit: the transfer works span by span, row by row, as Wine 10.0's
 * software blitter does (dlls/wined3d/surface.c surface_cpu_blt: memcpy of
 * whole rows for an unscaled same-format copy, a fixed-point step for a
 * stretch). The trial upd12n (T23) measured the earlier per-pixel loop at
 * about 300 ms for one 640x480x8 frame of Worms Armageddon's front end, whose
 * quit fade is 66 frames (wa.exe 4331D0h OnClose -> 411260h: InitialiseFade
 * of 16 frames, then 16 + 50 OnIdle frames, then EndDialog(15)): Alt+F4 took
 * 20 s instead of about one second. The result is the per-pixel loop's for
 * every input, which the host differential test keeps checking
 * (tests/host/win32/ddraw/engine.c blt-differential): a pixel is written
 * once when it lies in any clip rectangle (lists whose rectangles overlap,
 * and sub-byte formats, keep the per-pixel walk), the source coordinate is
 * floor((x - left) * sw / dw) (exact stepping instead of two 64-bit divisions
 * per pixel), raw pixels are masked as w32_dib_raw/w32_dib_put mask them,
 * and an unused mask bit keeps its destination value. */
struct blt_job {
  struct w32_dib *d;
  const struct w32_dib *s;
  RECT dr, sr;
  DWORD dmask, smask, effects, rop, fill_value;
  DDKEY sk, dk;
  BOOL fill, raw, source_key, dest_key;
};
static uint8_t *blt_row(const struct w32_dib *d, LONG y) {
  return d->bits + (d->top_down ? (DWORD)y : d->height - 1 - (DWORD)y) * d->pitch;
}
static DWORD blt_read(const uint8_t *p, DWORD bytes) {
  if (bytes == 1)
    return p[0];
  if (bytes == 2)
    return p[0] | (DWORD)p[1] << 8;
  if (bytes == 3)
    return p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16;
  return p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16 | (DWORD)p[3] << 24;
}
static void blt_write(uint8_t *p, DWORD bytes, DWORD mask, DWORD v) {
  if (bytes == 1) {
    p[0] = (uint8_t)((p[0] & ~mask) | (v & mask));
    return;
  }
  v = (blt_read(p, bytes) & ~mask) | (v & mask);
  for (DWORD i = 0; i < bytes; i++)
    p[i] = (uint8_t)(v >> (i * 8));
}
/* One row of one clip rectangle: destination pixels [x0, x1) of row y. */
static void blt_span(const struct blt_job *j, LONG y, LONG x0, LONG x1) {
  DWORD bytes = j->d->bpp / 8;
  uint8_t *dp = blt_row(j->d, y) + (DWORD)x0 * bytes;
  DWORD full = bytes == 4 ? 0xffffffffu : (1u << (bytes * 8)) - 1;
  if (j->fill && !j->dest_key) {
    if (bytes == 1 && (j->dmask & 255) == 255) {
      w32_fill(dp, (uint8_t)j->fill_value, (DWORD)(x1 - x0));
      return;
    }
    if (j->dmask == full && bytes != 3) {
      /* Every bit is written: the value's bytes, pixel after pixel. */
      uint8_t b0 = (uint8_t)j->fill_value, b1 = (uint8_t)(j->fill_value >> 8),
              b2 = (uint8_t)(j->fill_value >> 16), b3 = (uint8_t)(j->fill_value >> 24);
      for (LONG x = x0; x < x1; x++, dp += bytes) {
        dp[0] = b0;
        dp[1] = b1;
        if (bytes == 4) {
          dp[2] = b2;
          dp[3] = b3;
        }
      }
      return;
    }
    for (LONG x = x0; x < x1; x++, dp += bytes)
      blt_write(dp, bytes, j->dmask, j->fill_value);
    return;
  }
  const uint8_t *sp = 0;
  DWORD sbytes = 0;
  LONG sy = 0, sw = j->sr.right - j->sr.left, dw = j->dr.right - j->dr.left;
  /* q: floor(i * sw / dw) for i = x - dr.left, carried as q + r/dw. */
  DWORD q = 0, r = 0, qstep = 0, rstep = 0;
  if (j->s && !j->fill) {
    LONG sh = j->sr.bottom - j->sr.top, dh = j->dr.bottom - j->dr.top;
    sy = (LONG)((uint64_t)(y - j->dr.top) * (DWORD)sh / (DWORD)dh);
    if (j->effects & DDBLTFX_MIRRORUPDOWN)
      sy = sh - 1 - sy;
    sy += j->sr.top;
    sbytes = j->s->bpp / 8;
    sp = blt_row(j->s, sy);
    uint64_t start = (uint64_t)(DWORD)(x0 - j->dr.left) * (DWORD)sw;
    q = (DWORD)(start / (DWORD)dw);
    r = (DWORD)(start % (DWORD)dw);
    qstep = (DWORD)sw / (DWORD)dw;
    rstep = (DWORD)sw % (DWORD)dw;
    /* Unscaled, unmirrored SRCCOPY of the same layout with no colour key:
     * the row itself, when the mask covers every bit of the pixel. */
    if (j->raw && j->rop == 0xcc && sw == dw && !j->source_key &&
        !j->dest_key && !(j->effects & DDBLTFX_MIRRORLEFTRIGHT) &&
        j->dmask == full && j->smask == full) {
      w32_copy(dp, sp + (DWORD)(j->sr.left + (LONG)q) * sbytes,
               (DWORD)(x1 - x0) * bytes);
      return;
    }
    /* The same copy with a source colour key (sprites, the Worms front
     * end's BltFast with DDBLTFAST_SRCCOLORKEY): key test and store only. */
    if (j->raw && j->rop == 0xcc && sw == dw && j->source_key &&
        !j->dest_key && !(j->effects & DDBLTFX_MIRRORLEFTRIGHT) &&
        j->dmask == full && j->smask == full && bytes <= 2) {
      const uint8_t *from = sp + (DWORD)(j->sr.left + (LONG)q) * sbytes;
      DWORD low = j->sk.low, high = j->sk.high;
      if (bytes == 1) {
        for (LONG x = x0; x < x1; x++, from++, dp++)
          if (*from < low || *from > high)
            *dp = *from;
      } else
        for (LONG x = x0; x < x1; x++, from += 2, dp += 2) {
          DWORD v = from[0] | (DWORD)from[1] << 8;
          if (v < low || v > high) {
            dp[0] = from[0];
            dp[1] = from[1];
          }
        }
      return;
    }
  }
  for (LONG x = x0; x < x1; x++, dp += bytes) {
    LONG sx = 0;
    if (sp) {
      sx = (LONG)q;
      q += qstep;
      r += rstep;
      if (r >= (DWORD)dw) {
        r -= (DWORD)dw;
        q++;
      }
    }
    DWORD d = blt_read(dp, bytes) & j->dmask;
    if (j->dest_key && !in_key(d, j->dk))
      continue;
    DWORD s = 0;
    if (sp) {
      if (j->effects & DDBLTFX_MIRRORLEFTRIGHT)
        sx = sw - 1 - sx;
      sx += j->sr.left;
      s = blt_read(sp + (DWORD)sx * sbytes, sbytes) & j->smask;
      if (j->source_key && in_key(s, j->sk))
        continue;
      if (!j->raw)
        s = w32_dib_encode(j->d, w32_dib_rgb(j->s, sx, sy));
    }
    DWORD v = j->fill ? j->fill_value
              : j->rop == 0xcc ? s
                               : w32_gdi_rop3(j->rop, 0, s, d);
    blt_write(dp, bytes, j->dmask, v);
  }
}
/* Whether no two of the n rectangles share a pixel (then each pixel lies in
 * at most one of them and the spans of each can be written in turn). */
static BOOL blt_disjoint(const RECT *rects, DWORD n) {
  if (n > 64)
    return 0;
  for (DWORD i = 0; i < n; i++)
    for (DWORD k = i + 1; k < n; k++)
      if (rects[i].left < rects[k].right && rects[k].left < rects[i].right &&
          rects[i].top < rects[k].bottom && rects[k].top < rects[i].bottom &&
          rects[i].left < rects[i].right && rects[i].top < rects[i].bottom &&
          rects[k].left < rects[k].right && rects[k].top < rects[k].bottom)
        return 0;
  return 1;
}
/* fx-d3dsav2d review (Low 1): the source check may release the DirectDraw
 * lock while it waits, so a worker present can start before this Blt's own
 * present. dd_present then keeps the frame queued (device dirty) and answers
 * DDERR_WASSTILLDRAWING; with DDBLT_WAIT the Blt itself is complete, and
 * Microsoft's Blt documentation gives a waiting caller no busy result. */
static DDRESULT dd_present_waited(struct dd_surface *d, DWORD flags) {
  DDRESULT r = dd_present(d, 0, 1);
  return r == DDERR_WASSTILLDRAWING && (flags & DDBLT_WAIT) ? 0 : r;
}

DDRESULT API dd_blt(DD *c, const RECT *dest, DD *source, const RECT *src,
                    DWORD flags, const DDFX *fx) {
  GUARD;
  /* fx-wormsdd round 2: the source by vtable (objects.c dd_interface_is). */
  if (!c || c->kind != 2 || (source && !dd_interface_is(source, 2)))
    return DDERR_INVALIDPARAMS;
  struct dd_surface *d = c->owner, *s = source ? source->owner : 0;
  if (flags & ~(DDBLT_COLORFILL | DDBLT_DDFX | DDBLT_KEYDEST |
                DDBLT_KEYDESTOVERRIDE | DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE |
                DDBLT_ROP | DDBLT_WAIT | DDBLT_DONOTWAIT))
    return DDERR_UNSUPPORTED;
  if ((flags & (DDBLT_COLORFILL | DDBLT_DDFX | DDBLT_KEYDESTOVERRIDE |
                DDBLT_KEYSRCOVERRIDE | DDBLT_ROP)) &&
      (!fx || fx->size != sizeof(*fx)))
    return DDERR_INVALIDPARAMS;
  if ((flags & DDBLT_DDFX) &&
      (fx->effects & ~(DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN)))
    return DDERR_UNSUPPORTED;
  unsigned rop = flags & DDBLT_ROP ? (fx->rop >> 16) & 255 : 0xcc;
  /* All sixteen source/destination ROPs; pattern ROPs have no DirectDraw brush.
   */
  if ((rop & 15) != (rop >> 4))
    return DDERR_UNSUPPORTED;
  BOOL fill = !!(flags & DDBLT_COLORFILL),
       uses_source =
           !fill && rop != 0 && rop != 0x55 && rop != 0xaa && rop != 0xff;
  if (uses_source && !s)
    return DDERR_INVALIDPARAMS;
  if ((flags & (DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE)) && !s)
    return DDERR_INVALIDPARAMS;
  DDRESULT gpu = dd_provider_window(d,dest,s,src,flags);
  if (gpu != 1) return gpu;
  DDRESULT r = dd_surface_ready(d, flags, DDBLT_WAIT);
  if (r)
    return r;
  if (s) {
    r = dd_surface_ready(s, flags, DDBLT_WAIT);
    if (r)
      return r;
  }
  RECT dr = dest ? *dest : (RECT){0, 0, d->dib.width, d->dib.height};
  if (dr.left >= dr.right || dr.top >= dr.bottom || dr.left < -32767 ||
      dr.top < -32767 || dr.right > 32767 || dr.bottom > 32767)
    return DDERR_INVALIDRECT;
  RECT sr = {0};
  if (s) {
    sr = src ? *src : (RECT){0, 0, s->dib.width, s->dib.height};
    if (!dd_rect_valid(sr, &s->dib))
      return DDERR_INVALIDRECT;
  }
  /* fx-gamesquit: a clip list (up to DD_MAX_RECTS rectangles, 16 KiB) is
   * taken from the heap only when a clipper is attached; the 4 KiB frame
   * limit of the CiukiOS toolchain holds for this function again. */
  RECT whole[1], *clips = whole;
  DWORD count = DD_MAX_RECTS;
  if (d->clipper) {
    clips = dd_alloc(DD_MAX_RECTS * sizeof(RECT));
    if (!clips)
      return DDERR_OUTOFMEMORY;
    r = dd_clip_rects(d->clipper, clips, &count);
    if (r) {
      dd_free(clips);
      return r;
    }
  } else {
    if ((d->caps & DDSCAPS_PRIMARYSURFACE) &&
        !(d->device->coop & DDSCL_EXCLUSIVE))
      return DDERR_NOCLIPLIST;
    count = 1;
    clips[0] = (RECT){0, 0, d->dib.width, d->dib.height};
  }
  DDKEY sk = {0}, dk = {0};
  BOOL source_key = !!(flags & (DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE)),
       dest_key = !!(flags & (DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE));
  if (source_key) {
    if (flags & DDBLT_KEYSRCOVERRIDE)
      sk = fx->srckey;
    else {
      if (!(s->keys & DDCKEY_SRCBLT))
        { r = DDERR_NOCOLORKEY; goto done; }
      sk = s->source_key;
    }
  }
  if (dest_key) {
    if (flags & DDBLT_KEYDESTOVERRIDE)
      dk = fx->destkey;
    else {
      if (!(d->keys & DDCKEY_DESTBLT))
        { r = DDERR_NOCOLORKEY; goto done; }
      dk = d->dest_key;
    }
  }
  if ((source_key && sk.low > sk.high) || (dest_key && dk.low > dk.high))
    { r = DDERR_INVALIDPARAMS; goto done; }
  if (!source_key && !dest_key && !(flags&DDBLT_DDFX) && (fill || rop==0xcc) && !d->clipper) {
    r=dd_resident_blt(d,&dr,s,&sr,fill,fill ? (DWORD)fx->fill : 0);
    if (r!=1) {
      if (!r) { d->uniqueness++; dd_damage(d,&dr); r=dd_present_waited(d,flags); }
      goto done;
    }
  }
  r=dd_resident_read(d);
  if (!r && s) r=dd_resident_read(s);
  if (r<0) goto done;
  struct w32_dib input = {0};
  void *snapshot = 0;
  if (s) {
    input = s->dib;
    uintptr_t a = (uintptr_t)d->dib.bits, b = (uintptr_t)s->dib.bits;
    if (a < b + s->dib.size && b < a + d->dib.size) {
      snapshot = dd_alloc(s->dib.size);
      if (!snapshot)
        { r = DDERR_OUTOFMEMORY; goto done; }
      w32_copy(snapshot, s->dib.bits, s->dib.size);
      input.bits = snapshot;
    }
  }
  BOOL raw =
      s && input.bpp == d->dib.bpp && input.masks[0] == d->dib.masks[0] &&
      input.masks[1] == d->dib.masks[1] && input.masks[2] == d->dib.masks[2];
  LONG left = dr.left < 0 ? 0 : dr.left, top = dr.top < 0 ? 0 : dr.top,
       right = dr.right, bottom = dr.bottom;
  if (right > (LONG)d->dib.width)
    right = d->dib.width;
  if (bottom > (LONG)d->dib.height)
    bottom = d->dib.height;
  DWORD effects = flags & DDBLT_DDFX ? fx->effects : 0;
  DWORD mask = d->dib.bpp == 8
                   ? 255
                   : d->dib.masks[0] | d->dib.masks[1] | d->dib.masks[2];
  DWORD source_mask =
      !s ? 0
      : input.bpp == 8 ? 255
                       : input.masks[0] | input.masks[1] | input.masks[2];
  if (d->dib.bpp >= 8 && (!s || fill || input.bpp >= 8) &&
      blt_disjoint(clips, count)) {
    struct blt_job job = {.d = &d->dib, .s = s ? &input : 0, .dr = dr, .sr = sr,
                          .dmask = mask, .smask = source_mask,
                          .effects = effects, .rop = rop,
                          .fill_value = fill ? (DWORD)fx->fill : 0,
                          .sk = sk, .dk = dk, .fill = fill, .raw = raw,
                          .source_key = source_key, .dest_key = dest_key};
    for (DWORD i = 0; i < count; i++) {
      LONG x0 = clips[i].left > left ? clips[i].left : left,
           x1 = clips[i].right < right ? clips[i].right : right,
           y0 = clips[i].top > top ? clips[i].top : top,
           y1 = clips[i].bottom < bottom ? clips[i].bottom : bottom;
      if (x0 >= x1)
        continue;
      for (LONG y = y0; y < y1; y++)
        blt_span(&job, y, x0, x1);
    }
  } else
    for (LONG y = top; y < bottom; y++)
      for (LONG x = left; x < right; x++) {
        if (!visible(clips, count, x, y))
          continue;
        DWORD dp = w32_dib_raw(&d->dib, x, y) & mask;
        if (dest_key && !in_key(dp, dk))
          continue;
        DWORD sp = 0;
        if (s && !fill) {
          LONG sx = (LONG)((uint64_t)(x - dr.left) * (sr.right - sr.left) /
                           (dr.right - dr.left));
          LONG sy = (LONG)((uint64_t)(y - dr.top) * (sr.bottom - sr.top) /
                           (dr.bottom - dr.top));
          if (effects & DDBLTFX_MIRRORLEFTRIGHT)
            sx = sr.right - sr.left - 1 - sx;
          if (effects & DDBLTFX_MIRRORUPDOWN)
            sy = sr.bottom - sr.top - 1 - sy;
          sx += sr.left;
          sy += sr.top;
          sp = w32_dib_raw(&input, sx, sy) & source_mask;
          if (source_key && in_key(sp, sk))
            continue;
          if (!raw)
            sp = w32_dib_encode(&d->dib, w32_dib_rgb(&input, sx, sy));
        }
        w32_dib_put(&d->dib, x, y,
                    fill ? (DWORD)fx->fill : w32_gdi_rop3(rop, 0, sp, dp));
      }
  dd_free(snapshot);
  d->uniqueness++;
  /* fx-scperf: the destination rectangle inside the surface, as Wine 10.0
   * ddraw_surface_blt_clipped updates the front buffer with dst_rect. */
  RECT changed = {left, top, right, bottom};
  if (d->device && d->device->primary == d)
    d->device->stats.front_blts++; /* fx-wormsmatch */
  dd_damage(d, &changed);
  r = dd_present_waited(d, flags);
done:
  if (clips != whole)
    dd_free(clips);
  return r;
}
DDRESULT API dd_blt_fast(DD *c, DWORD x, DWORD y, DD *source, const RECT *src,
                         DWORD flags) {
  GUARD;
  if (!c || !dd_interface_is(source, 2) || c->kind != 2 || (flags & ~0x33u))
    return DDERR_INVALIDPARAMS;
  struct dd_surface *d = c->owner, *s = source->owner;
  if (d->clipper)
    return DDERR(574);
  RECT sr = src ? *src : (RECT){0, 0, s->dib.width, s->dib.height};
  if (!dd_rect_valid(sr, &s->dib) || x > d->dib.width || y > d->dib.height ||
      (DWORD)(sr.right - sr.left) > d->dib.width - x ||
      (DWORD)(sr.bottom - sr.top) > d->dib.height - y)
    return DDERR_INVALIDRECT;
  RECT dr = {(LONG)x, (LONG)y, (LONG)x + sr.right - sr.left,
             (LONG)y + sr.bottom - sr.top};
  DWORD mapped = (flags & DDBLTFAST_WAIT ? DDBLT_WAIT : 0) |
                 (flags & DDBLTFAST_SRCCOLORKEY ? DDBLT_KEYSRC : 0) |
                 (flags & DDBLTFAST_DESTCOLORKEY ? DDBLT_KEYDEST : 0);
  return dd_blt(c, &dr, source, &sr, mapped, 0);
}
