/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "ciuki-icon32.h"
#include "unicode.h"
#include "../../../apps/libdeskui/dibparse.h"
#include "../../../apps/libdeskui/iconx.h"
#include "../../../apps/libdeskui/cursorx.h"
/* fx-exeicons: small[] is the icon's own 16x16 image (straight ARGB) when its
 * group has one (LoadIcon, ExtractIcon, the class and window icons the
 * desktop shows in captions and on the taskbar); USER draws the 32x32
 * colour image through its AND mask, as Windows 98 does. */
struct icon {
  DWORD id, resource;
  BOOL cursor, shared;
  /* fx-t31-ui review: a shared resource image's module and resource handle
   * (LoadCursor/LoadIcon return the same handle for the same resource, as
   * Wine's CURSORICON_Load finds an LR_SHARED image by module and HRSRC). */
  HANDLE module, rsrc;
  UINT hotx, hoty;
  uint8_t *cursor_file;
  UINT cursor_bytes, cursor_size;
  DWORD pixels[1024];
  uint8_t mask[1024];
  BOOL has_small;
  DWORD small[256];
};
static struct icon icons[64];
static DWORD serial = 0x10000;
static DWORD cached[16][4], cached_generation[16];
/* fx-q3perf4: the last DESK_SET_CURSOR sent on each connection slot, with
 * its window and generation. "The cursor is set only if the new cursor is
 * different from the previous cursor; otherwise, the function returns
 * immediately" (Microsoft Learn, SetCursor): an identical request is not
 * sent again, so a WM_SETCURSOR answered on every mouse move costs the
 * desktop nothing while a full-screen game holds the display. */
static struct { DWORD generation, value[3]; HWND window; BOOL valid; } sent[16];
void u32_icons_cleanup(void) {
  for (unsigned k=0;k<64;k++) u32_free(icons[k].cursor_file);
  w32_fill(icons, 0, sizeof(icons));
  w32_fill(cached, 0, sizeof(cached));
  w32_fill(cached_generation, 0, sizeof(cached_generation));
}
extern HANDLE W32API FindResourceA(HANDLE, const void *, const void *);
extern HANDLE W32API LoadResource(HANDLE, HANDLE);
extern DWORD W32API SizeofResource(HANDLE, HANDLE);
extern HANDLE W32API GetModuleHandleA(const char *);
extern void *W32API GetProcAddress(HANDLE, const char *);
static struct icon *find(HANDLE h) {
  if (!h) return 0;
  for (UINT i = 0; i < 64; i++)
    if (icons[i].id == U32_PTR(h))
      return &icons[i];
  return 0;
}
BOOL u32_tray_pixels(HICON handle,struct u32_surface *s) {
  struct icon *i=find(handle);
  if (handle && (!i || i->cursor)) return u32_fail(1402);
  if (!u32_backend.surface(16,16,s)) return 0;
  for (unsigned y=0;y<16;y++) for (unsigned x=0;x<16;x++) {
    unsigned at=y*64+x*2;
    w32_put32((uint8_t *)s->pixels+y*s->pitch+x*4,i && !i->mask[at] ? i->pixels[at] : 0);
  }
  return 1;
}
static struct icon *allocate(BOOL cursor) {
  for (UINT i = 0; i < 64; i++)
    if (!icons[i].id) {
      w32_fill(&icons[i], 0, sizeof(icons[i]));
      icons[i].id = ++serial;
      icons[i].cursor = cursor;
      return &icons[i];
    }
  u32_fail(8);
  return 0;
}
static UINT shape(HCURSOR h) {
  switch (U32_PTR(h)) {
  case 32513:
    return DESK_CURSOR_TEXT;
  case 32514:
    return DESK_CURSOR_BUSY;
  case 32515:
    return DESK_CURSOR_CROSSHAIR;
  case 32642:
    return DESK_CURSOR_RESIZE_NWSE;
  case 32643:
    return DESK_CURSOR_RESIZE_NESW;
  case 32644:
    return DESK_CURSOR_RESIZE_EW;
  case 32645:
    return DESK_CURSOR_RESIZE_NS;
  case 32646:
    return DESK_CURSOR_MOVE;
  case 32648:
    return DESK_CURSOR_FORBIDDEN;
  case 32649:
    return DESK_CURSOR_HAND;
  case 32650:
    return DESK_CURSOR_ARROW_BUSY;
  default:
    return DESK_CURSOR_ARROW;
  }
}
/* fx-gamecursor: Wine 10.0 dinput/mouse.c mouse_acquire calls
 * ShowCursor(FALSE) for an exclusive system mouse and mouse_unacquire
 * ShowCursor(TRUE) (Microsoft IDirectInputDevice8::SetCooperativeLevel: "If
 * the system mouse is acquired in exclusive mode, the pointer is removed from
 * the screen until the device is unacquired"). CiukiOS DirectInput keeps that
 * acquisition as USER's exclusive window (input.c u32_input_exclusive, set by
 * CiukiUserInputPointer) instead of a count change that a lost acquisition
 * could leave unpaired: the thread owning that window counts one lower while
 * it lasts, so ShowCursor's result, GetCursorInfo and the visibility sent to
 * the desktop are Wine's. */
int u32_cursor_count(const struct u32_thread *t) {
  struct u32_window *x = u32_input_exclusive ? u32_window(u32_input_exclusive) : 0;
  int n = t->cursor_count;
  return x && x->tid == t->id && n > -32768 ? n - 1 : n;
}
static BOOL publish(void) {
  struct u32_thread *t = u32_thread();
  if (!t) return 0;
  HCURSOR current = t->cursor;
  int cursor_count = u32_cursor_count(t);
  struct u32_window *target = u32_window(t->cursor_window);
  if (!target) target=u32_window(u32_foreground);
  if (target && target->tid != t->id) return 1;
  struct u32_window *w = u32_root(target);
  if (!w)
    return 1;
  UINT id = 0;
  struct icon *i = find(current);
  if (i) {
    UINT slot = w->wire - 1;
    if (cached_generation[slot] != w->generation) {
      w32_fill(cached[slot], 0, sizeof(cached[slot]));
      cached_generation[slot] = w->generation;
    }
    for (UINT k = 0; k < 4; k++)
      if (cached[slot][k] == i->id)
        id = k + 1;
    if (!id) {
      for (UINT k = 0; k < 4; k++)
        if (!cached[slot][k]) {
          id = k + 1;
          break;
        }
      if (!id)
        id = 1;
      struct u32_surface s = {.fd = -1};
      BOOL ok;
      uint8_t b[12];
      desk_put32(b,id);
      if (i->cursor_file) {
        UINT rows=(i->cursor_bytes+1023)/1024;
        if (!u32_backend.surface(256,rows,&s)) return 0;
        /* Tight 256-wide surface, independently checked by the server. */
        if (s.pitch!=1024) { u32_backend.drop_surface(&s); return u32_fail(87); }
        w32_copy(s.pixels,i->cursor_file,i->cursor_bytes);
        desk_put32(b+4,i->cursor_bytes); desk_put32(b+8,i->cursor_size);
        ok=u32_wire(w,DESK_V3_CURSOR_FILE,b,12,s.fd);
      } else {
        if (!u32_backend.surface(32,32,&s)) return 0;
        for (UINT y=0;y<32;y++) for (UINT x=0;x<32;x++)
          w32_put32((uint8_t *)s.pixels+y*s.pitch+x*4,i->mask[y*32+x] ? 0 : i->pixels[y*32+x]);
        desk_put32(b+4,i->hotx); desk_put32(b+8,i->hoty);
        ok=u32_wire(w,DESK_V3_CURSOR_BITMAP,b,12,s.fd);
      }
      u32_backend.drop_surface(&s);
      if (!ok) return 0;
      cached[slot][id - 1] = i->id;
    }
  }
  uint8_t b[12];
  DWORD value[3] = {shape(current), id, current ? (DWORD)cursor_count : (DWORD)-1};
  desk_put32(b, value[0]);
  desk_put32(b + 4, value[1]);
  desk_put32(b + 8, value[2]);
  UINT slot = w->wire - 1;
  if (sent[slot].valid && sent[slot].generation == w->generation && sent[slot].window == w->handle &&
      sent[slot].value[0] == value[0] && sent[slot].value[1] == value[1] && sent[slot].value[2] == value[2])
    return 1;
  if (!u32_wire(w, DESK_SET_CURSOR, b, 12, -1)) {
    sent[slot].valid = 0;
    return 0;
  }
  sent[slot].valid = 1; sent[slot].generation = w->generation; sent[slot].window = w->handle;
  for (UINT k = 0; k < 3; k++) sent[slot].value[k] = value[k];
  return 1;
}
int W32API ShowCursor(BOOL show) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  if (!t) return 0;
  int before = u32_cursor_count(t);
  if (show && t->cursor_count < 32767)
    t->cursor_count++;
  if (!show && t->cursor_count > -32768)
    t->cursor_count--;
  int after = u32_cursor_count(t);
  /* fx-hlrun: the cursor is shown while the display count is >= 0
   * (Microsoft ShowCursor); the desktop uses only that, so a call that keeps
   * the visibility sends nothing. Half-Life's launcher calls ShowCursor(TRUE)
   * and ShowCursor(FALSE) on every pass of its idle loop. */
  if ((before >= 0) != (after >= 0))
    publish();
  return after;
}
/* fx-gamecursor: an exclusive DirectInput acquisition began or ended. */
void u32_cursor_publish(void) { (void)publish(); }
HCURSOR W32API SetCursor(HCURSOR h) {
  U32_GUARD;
  if (h && U32_PTR(h) < 0x10000) {
    UINT n = U32_PTR(h);
    if (n < 32512 || n > 32651) {
      u32_fail(6);
      return 0;
    }
  } else if (h && !find(h)) {
    u32_fail(6);
    return 0;
  }
  struct u32_thread *t = u32_thread();
  if (!t) return 0;
  HCURSOR old = t->cursor;
  t->cursor = h;
  if (!publish())
    t->cursor = old;
  return old;
}
HCURSOR W32API GetCursor(void) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  return t ? t->cursor : 0;
}
HCURSOR W32API CreateCursor(HINSTANCE instance, int x, int y, int width,
                            int height, const void *and_bits,
                            const void *xor_bits) {
  U32_GUARD;
  (void)instance;
  if (width != 32 || height != 32 || x < 0 || x >= 32 || y < 0 || y >= 32 ||
      !and_bits || !xor_bits) {
    u32_fail(87);
    return 0;
  }
  struct icon *i = allocate(1);
  if (!i)
    return 0;
  i->hotx = x;
  i->hoty = y;
  const uint8_t *a = and_bits, *b = xor_bits;
  for (UINT p = 0; p < 1024; p++) {
    UINT bit = 7 - (p & 7), at = p / 8, mask = (a[at] >> bit) & 1,
         xor = (b[at] >> bit) & 1;
    if (mask && xor) {
      w32_fill(i, 0, sizeof(*i));
      u32_fail(120);
      return 0;
    }
    i->mask[p] = mask;
    i->pixels[p] = mask ? 0 : 0xff000000u | (xor ? 0xffffff : 0);
  }
  return (HCURSOR)(uintptr_t)i->id;
}
BOOL W32API DestroyCursor(HCURSOR h) {
  U32_GUARD;
  struct icon *i = find(h);
  if (!i || !i->cursor)
    return u32_fail(6);
  if (i->shared)
    return 1;
  if (GetCursor() == h)
    SetCursor((HCURSOR)(uintptr_t)32512);
  u32_free(i->cursor_file);
  w32_fill(i, 0, sizeof(*i));
  return 1;
}
BOOL W32API DestroyIcon(HICON h) {
  U32_GUARD;
  struct icon *i = find(h);
  if (!i || i->cursor)
    return u32_fail(6);
  if (!i->shared)
    w32_fill(i, 0, sizeof(*i));
  return 1;
}
int u32_icon_png(struct iconx *, uint32_t, uint32_t, unsigned, uint32_t *);
static struct icon *from_png(const uint8_t *b, DWORD n, UINT hotx, UINT hoty, BOOL cursor);
/* RT_ICON/RT_CURSOR images: CORE/INFO-family XOR and AND images (each
 * rectangular dimension resampled independently), 32-bit images with an alpha
 * channel (XP rule: any alpha byte set, or a V3+ alpha mask), and PNG
 * images (Vista extension; Wine 10.0 cursoricon.c). */
static struct icon *from_bits(const uint8_t *b, DWORD n, BOOL cursor) {
  UINT hotx = 0, hoty = 0;
  if (!b)
    return (struct icon *)(uintptr_t)u32_fail(87);
  if (cursor) {
    if (n < 4)
      return (struct icon *)(uintptr_t)u32_fail(13);
    hotx = w32_u16(b);
    hoty = w32_u16(b + 2);
    b += 4;
    n -= 4;
  }
  if (n >= 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G')
    return from_png(b, n, hotx, hoty, cursor);
  struct dib_layout d;
  if (!dib_layout_read(b,n,0,&d) || d.top_down ||
      (d.compression!=0 && d.compression!=3) || d.width>256 || d.height>512 || (d.height&1))
    return (struct icon *)(uintptr_t)u32_fail(13);
  d.height/=2; d.size=d.pitch*d.height;
  UINT mask_pitch=((d.width+31)/32)*4;
  if (d.size>n-d.offset || mask_pitch*d.height>n-d.offset-d.size ||
      (cursor && (hotx>=d.width || hoty>=d.height)) ||
      !dib_pixels_valid(&d,b+d.offset,d.size))
    return (struct icon *)(uintptr_t)u32_fail(13);
  struct icon *i=allocate(cursor);
  if (!i) return 0;
  i->hotx=hotx*32/d.width; i->hoty=hoty*32/d.height;
  /* Alpha channel: a V3+ alpha mask, or any nonzero fourth byte of a 32-bit
   * BI_RGB image (Windows XP rule). It replaces the AND mask. */
  uint32_t amask=0;
  if (d.bpp==32) {
    if (d.compression==3 && d.header>=56) amask=dib_u32(b+52);
    else if (d.compression==0)
      for (UINT y=0;y<d.height && !amask;y++) for (UINT x=0;x<d.width;x++)
        if (b[d.offset+y*d.pitch+x*4+3]) { amask=0xff000000u; break; }
  }
  for (UINT y=0;y<32;y++) for (UINT x=0;x<32;x++) {
    UINT sx=x*d.width/32, sy=y*d.height/32, p=y*32+x;
    const uint8_t *row=b+d.offset+(d.height-1-sy)*d.pitch;
    if (amask) {
      uint32_t a=dib_component(dib_u32(row+sx*4),amask);
      i->mask[p]=a<128;
      i->pixels[p]=i->mask[p] ? 0 : (dib_rgb(b,&d,row,sx)&0xffffffu)|0xff000000u;
    } else {
      i->mask[p]=!!(b[d.offset+d.size+(d.height-1-sy)*mask_pitch+sx/8] & (128>>(sx&7)));
      i->pixels[p]=dib_rgb(b,&d,row,sx)|0xff000000u;
    }
  }
  return i;
}
/* An iconx image (straight ARGB, 32x32) as USER's colour image and AND
 * mask: alpha below 128 is transparent. */
static void icon_set_argb(struct icon *i, const uint32_t *argb) {
  for (UINT p = 0; p < 1024; p++) {
    BOOL m = (argb[p] >> 24) < 128;
    i->mask[p] = m;
    i->pixels[p] = m ? 0 : argb[p] | 0xff000000u;
  }
}
static struct icon *from_png(const uint8_t *b, DWORD n, UINT hotx, UINT hoty, BOOL cursor) {
  struct iconx *x = u32_alloc(sizeof(*x));
  uint32_t *argb = u32_alloc(32 * 32 * 4);
  struct icon *i = 0;
  BOOL bad = 0;
  if (x && argb) {
    struct iconx_memory m = {b, n};
    iconx_init(x, iconx_memory_read, &m, n);
    x->png = u32_icon_png;
    bad = iconx_decode(x, 0, n, 32, argb) || (cursor && (hotx >= x->chosen.width || hoty >= x->chosen.height));
    if (!bad) {
      i = allocate(cursor);
      if (i) {
        icon_set_argb(i, argb);
        if (cursor) { i->hotx = hotx * 32 / x->chosen.width; i->hoty = hoty * 32 / x->chosen.height; }
      }
    }
  }
  u32_free(argb); u32_free(x);
  if (bad) u32_fail(13);
  return i;
}
/* The images of an in-memory RT_GROUP_ICON ranked for a size (iconx: the
 * closest size, then the deepest colour), decoded through the module's
 * RT_ICON resources. */
static BOOL group_image(HANDLE module, const uint8_t *g, DWORD gn, UINT size, uint32_t *out) {
  unsigned order[ICONX_TRIES];
  int n = iconx_rank(g, gn, 14, size, order, ICONX_TRIES);
  struct iconx *x = n > 0 ? u32_alloc(sizeof(*x)) : 0;
  BOOL ok = 0;
  for (int k = 0; x && k < n && !ok; k++) {
    UINT rid = w32_u16(g + 6 + order[k] * 14 + 12);
    HANDLE r = FindResourceA(module, (void *)(uintptr_t)rid, (void *)(uintptr_t)3);
    const uint8_t *b = r ? LoadResource(module, r) : 0;
    if (!b)
      continue;
    struct iconx_memory m = {b, SizeofResource(module, r)};
    iconx_init(x, iconx_memory_read, &m, m.size);
    x->png = u32_icon_png;
    ok = !iconx_decode(x, 0, m.size, size, out);
  }
  if (x)
    u32_free(x);
  return ok;
}
static void group_small(HANDLE module, const uint8_t *g, DWORD gn, struct icon *i) {
  i->has_small = group_image(module, g, gn, 16, i->small);
}
static HCURSOR cursor_memory(uint8_t *data,DWORD bytes,int cx,int cy,UINT flags);
static HANDLE shared_resource(HINSTANCE module, HANDLE rsrc, BOOL cursor) {
  for (UINT k = 0; k < 64; k++)
    if (icons[k].id && icons[k].shared && icons[k].rsrc == rsrc && icons[k].module == module &&
        icons[k].cursor == cursor)
      return (HANDLE)(uintptr_t)icons[k].id;
  return 0;
}
static HANDLE load(HINSTANCE instance, const char *name, BOOL cursor) {
  if (!instance) {
    if (cursor) {
      UINT n = U32_PTR(name);
      switch (n) {
      case 32512:
      case 32513:
      case 32514:
      case 32515:
      case 32642:
      case 32643:
      case 32644:
      case 32645:
      case 32646:
      case 32648:
      case 32649:
      case 32650:
        return (HANDLE)name;
      default:
        u32_fail(1814);
        return 0;
      }
    }
    DWORD resource = U32_PTR(name);
    const DWORD *pixels = resource == 32512   ? ciuki_icon32
                          : resource == 32513 ? tango_error
                          : resource == 32514 ? tango_question
                          : resource == 32515 ? tango_warning
                          : resource == 32516 ? tango_information
                                              : 0;
    if (!pixels) {
      u32_fail(1814);
      return 0;
    }
    for (UINT k = 0; k < 64; k++)
      if (icons[k].id && icons[k].shared && !icons[k].cursor &&
          icons[k].resource == resource)
        return (HANDLE)(uintptr_t)icons[k].id;
    struct icon *i = allocate(0);
    if (!i)
      return 0;
    i->shared = 1;
    i->resource = resource;
    for (UINT p = 0; p < 1024; p++) {
      i->pixels[p] = pixels[p];
      i->mask[p] = (pixels[p] >> 24) == 0;
    }
    return (HANDLE)(uintptr_t)i->id;
  }
  HANDLE group =
      FindResourceA(instance, name, (void *)(uintptr_t)(cursor ? 12 : 14));
  if (!group && cursor) {
    /* fx-t31-ui: an animated cursor resource. Wine's CURSORICON_Load
     * (dlls/user32/cursoricon.c) tries RT_ANICURSOR (21) when there is no
     * RT_GROUP_CURSOR of that name and builds the cursor from the RIFF ACON
     * data (CURSORICON_CreateIconFromANI); LoadCursor's handle is shared. */
    HANDLE ani = FindResourceA(instance, name, (void *)(uintptr_t)21);
    HANDLE known = ani ? shared_resource(instance, ani, 1) : 0;
    if (known)
      return known;
    const uint8_t *bits = ani ? LoadResource(instance, ani) : 0;
    DWORD bytes = ani ? SizeofResource(instance, ani) : 0;
    uint8_t *copy = bits && bytes && bytes <= CURSORX_FILE_MAX ? u32_alloc(bytes) : 0;
    if (!copy)
      return ani ? (HANDLE)(uintptr_t)u32_fail(13) : 0;
    w32_copy(copy, bits, bytes);
    HCURSOR h = cursor_memory(copy, bytes, 0, 0, 0x40);
    struct icon *i = h ? find(h) : 0;
    if (i) {
      i->shared = 1; i->module = instance; i->rsrc = ani;
    }
    return h;
  }
  if (!group)
    return 0;
  HANDLE known = shared_resource(instance, group, cursor);
  if (known)
    return known;
  const uint8_t *g = LoadResource(instance, group);
  DWORD gn = SizeofResource(instance, group);
  if (!g || gn < 6 || w32_u16(g + 2) != (cursor ? 2 : 1) || !w32_u16(g + 4) ||
      gn < 6u + 14u * w32_u16(g + 4)) {
    u32_fail(13);
    return 0;
  }
  UINT best = 0;
  if (cursor) {
    for (UINT k = 0; k < w32_u16(g + 4); k++)
      if (w32_u16(g + 6 + k * 14) == 32) {
        best = k;
        break;
      }
  } else {
    /* fx-exeicons: the 32x32 image Windows picks (Hornick, "Choosing an
     * Icon"): the closest size, then the greatest colour depth. */
    unsigned order[1];
    if (iconx_rank(g, gn, 14, 32, order, 1) == 1)
      best = order[0];
  }
  UINT rid = w32_u16(g + 6 + best * 14 + 12);
  HANDLE resource = FindResourceA(instance, (void *)(uintptr_t)rid,
                                  (void *)(uintptr_t)(cursor ? 1 : 3));
  if (!resource)
    return 0;
  const uint8_t *b = LoadResource(instance, resource);
  DWORD n = SizeofResource(instance, resource);
  struct icon *i = from_bits(b, n, cursor);
  if (!i)
    return 0;
  i->shared = 1; i->module = instance; i->rsrc = group;
  if (!cursor)
    group_small(instance, g, gn, i);
  return (HANDLE)(uintptr_t)i->id;
}
HCURSOR W32API LoadCursorA(HINSTANCE i, const char *name) {
  U32_GUARD;
  return load(i, name, 1);
}
HICON W32API LoadIconA(HINSTANCE i, const char *name) {
  U32_GUARD;
  return load(i, name, 0);
}
HICON W32API CreateIconIndirect(const ICONINFO *info) {
  U32_GUARD;
  u32_gdi_ensure(); /* fx-bc-w32q: app GDI handles before any DC */
  if (!info || !u32_gdi || !u32_gdi->bitmap) {
    u32_fail(120);
    return 0;
  }
  struct u32_surface color = {0}, mask = {0};
  if (info->hbmColor && !u32_gdi->bitmap(info->hbmColor, &color, 0))
    return 0;
  if (info->hbmMask && !u32_gdi->bitmap(info->hbmMask, &mask, 0)) {
    u32_gdi->bitmap(info->hbmColor, &color, 1);
    return 0;
  }
  /* g61w32r3 gate: any colour size (Wine comctl32 tab.c test_removeimage
   * and ImageList make 16x16 icons with CreateIcon). USER's icon store is
   * 32x32 XRGB, so a bitmap of another size is resampled by nearest
   * neighbour in each dimension, as from_bits does for resources; the mask
   * has the colour bitmap's width and at least its height (Microsoft
   * ICONINFO: a monochrome mask may be twice as high). */
  if (!color.pixels || color.width == 0 || color.height == 0 || color.width > 256 ||
      color.height > 256 || color.format != 1 ||
      (mask.pixels && (mask.width != color.width || mask.height < color.height)) ||
      (!info->fIcon && (info->xHotspot >= color.width || info->yHotspot >= color.height))) {
    u32_gdi->bitmap(info->hbmColor, &color, 1);
    u32_gdi->bitmap(info->hbmMask, &mask, 1);
    u32_fail(120);
    return 0;
  }
  struct icon *i = allocate(!info->fIcon);
  if (!i) {
    u32_gdi->bitmap(info->hbmColor, &color, 1);
    u32_gdi->bitmap(info->hbmMask, &mask, 1);
    return 0;
  }
  i->hotx = info->xHotspot * 32 / color.width;
  i->hoty = info->yHotspot * 32 / color.height;
  for (UINT y = 0; y < 32; y++)
    for (UINT x = 0; x < 32; x++) {
      UINT p = y * 32 + x, sx = x * color.width / 32, sy = y * color.height / 32;
      i->pixels[p] =
          w32_u32((uint8_t *)color.pixels + sy * color.pitch + sx * 4) |
          0xff000000;
      if (mask.pixels) {
        BOOL and = (w32_u32((uint8_t *)mask.pixels + sy * mask.pitch + sx * 4) &
                    0xffffff) != 0;
        i->mask[p] = and;
      }
    }
  u32_gdi->bitmap(info->hbmColor, &color, 1);
  u32_gdi->bitmap(info->hbmMask, &mask, 1);
  return (HICON)(uintptr_t)i->id;
}
/* fx-hlrun (MFC and OLEAUT32 import it): an icon from raw AND-mask and XOR
 * bits, as Windows does it: a monochrome mask bitmap and a color bitmap of
 * planes x bitsPixel are made from the bits and passed to CreateIconIndirect
 * with a centered hot spot (Wine 10.0 dlls/user32/cursoricon.c CreateIcon).
 * USER's icon store holds 32x32 XRGB pixels and a mask, so both bitmaps are
 * first converted to 32 bits per pixel by BitBlt (a monochrome bit is the
 * background color white when set, black when clear). */
static DWORD icon_plane(const struct u32_graphics *g, int w, int h, UINT planes, UINT bpp, const void *bits) {
  DWORD source = g->create_bitmap(w, h, planes, bpp, bits), out = g->create_bitmap(w, h, 1, 32, 0);
  DWORD sdc = g->memory_dc(0), ddc = g->memory_dc(0);
  BOOL ok = source && out && sdc && ddc;
  if (ok) {
    DWORD a = g->select(sdc, source), b = g->select(ddc, out);
    ok = g->bitblt(ddc, 0, 0, w, h, sdc, 0, 0, 0x00cc0020u /* SRCCOPY */);
    g->select(sdc, a);
    g->select(ddc, b);
  }
  if (sdc)
    g->delete_dc(sdc);
  if (ddc)
    g->delete_dc(ddc);
  if (source)
    g->delete_object(source);
  if (!ok && out) {
    g->delete_object(out);
    out = 0;
  }
  return out;
}
HICON W32API CreateIcon(HINSTANCE instance, int w, int h, uint8_t planes, uint8_t bpp, const uint8_t *and_bits,
                        const uint8_t *xor_bits) {
  U32_GUARD;
  (void)instance;
  const struct u32_graphics *g = u32_graphics();
  if (!and_bits || !xor_bits || w <= 0 || h <= 0 || !planes || !bpp) {
    u32_fail(87);
    return 0;
  }
  if (!g || !g->create_bitmap || !g->memory_dc || !g->select || !g->bitblt || !g->delete_dc ||
      !g->delete_object) {
    u32_fail(120);
    return 0;
  }
  DWORD mask = icon_plane(g, w, h, 1, 1, and_bits), color = icon_plane(g, w, h, planes, bpp, xor_bits);
  HICON icon = 0;
  if (mask && color) {
    ICONINFO info = {1, (DWORD)w / 2, (DWORD)h / 2, (HANDLE)(uintptr_t)mask, (HANDLE)(uintptr_t)color};
    icon = CreateIconIndirect(&info);
  } else
    u32_fail(8);
  if (mask)
    g->delete_object(mask);
  if (color)
    g->delete_object(color);
  return icon;
}
BOOL W32API DrawIconEx(HDC dc, int x, int y, HICON handle, int w, int h,
                       UINT frame, HBRUSH brush, UINT flags) {
  U32_GUARD;
  u32_gdi_ensure();
  if (frame)
    return u32_fail(87);
  struct icon *i = find(handle);
  if (!i || !u32_gdi || !u32_gdi->icon)
    return u32_fail(120);
  if (w < 0 || h < 0 || !(flags & 3) || (flags & ~0xf)) return u32_fail(87);
  RECT area = {x, y, x + (w ? w : 32), y + (h ? h : 32)};
  if (brush && (!u32_gdi->fill || !u32_gdi->fill(dc, &area, brush))) return 0;
  return u32_gdi->icon(dc, x, y, w ? w : 32, h ? h : 32, i->pixels, i->mask, 32,
                       flags);
}
BOOL W32API DrawIcon(HDC dc, int x, int y, HICON h) {
  U32_GUARD;
  return DrawIconEx(dc, x, y, h, 32, 32, 0, 0, 3);
}

/* ---- f5-20B: icon copies, ICONINFO, resource images, extraction ------- */
HICON u32_icon_copy(HICON h) {
  struct icon *src = find(h);
  if (!src)
    return (HICON)(uintptr_t)u32_fail(1402);
  /* allocate selects an unused slot; src has a live ID, so cannot alias it.
   * Copy directly instead of putting a 5 KiB icon on the UI thread stack. */
  struct icon *i = allocate(src->cursor);
  if (!i)
    return 0;
  DWORD id = i->id;
  *i = *src;
  i->id = id;
  i->shared = 0;
  if (src->cursor_file) {
    i->cursor_file=u32_alloc(src->cursor_bytes);
    if (!i->cursor_file) { w32_fill(i,0,sizeof(*i)); return 0; }
    w32_copy(i->cursor_file,src->cursor_file,src->cursor_bytes);
  }
  return (HICON)(uintptr_t)i->id;
}
HICON W32API CopyIcon(HICON h) {
  U32_GUARD;
  return u32_icon_copy(h);
}
BOOL u32_is_icon(HANDLE h, BOOL *cursor) {
  struct icon *i = find(h);
  if (i && cursor)
    *cursor = i->cursor;
  return i != 0;
}
/* GetIconInfo: new bitmaps the caller deletes, a 1-bpp AND mask and a
 * 32-bpp colour image (black where the mask is set); the icon hotspot is
 * its centre. */
BOOL u32_icon_info(HICON h, ICONINFO *out) {
  struct icon *i = find(h);
  const struct u32_graphics *g = u32_graphics();
  if (!i)
    return u32_fail(1402);
  if (!out)
    return u32_fail(87);
  if (!g || !g->create_bitmap)
    return u32_fail(120);
  uint8_t mask[32 * 4];
  w32_fill(mask, 0, sizeof(mask));
  for (UINT p = 0; p < 1024; p++)
    if (i->mask[p])
      mask[(p / 32) * 4 + (p % 32) / 8] |= (uint8_t)(128 >> (p & 7));
  DWORD m = g->create_bitmap(32, 32, 1, 1, mask);
  DWORD c = m ? g->create_bitmap(32, 32, 1, 32, i->pixels) : 0;
  if (!c) {
    if (m)
      g->delete_object(m);
    return u32_fail(8);
  }
  out->fIcon = !i->cursor;
  out->xHotspot = i->cursor ? i->hotx : 16;
  out->yHotspot = i->cursor ? i->hoty : 16;
  out->hbmMask = (HANDLE)(uintptr_t)m;
  out->hbmColor = (HANDLE)(uintptr_t)c;
  return 1;
}
BOOL W32API GetIconInfo(HICON h, ICONINFO *out) {
  U32_GUARD;
  return u32_icon_info(h, out);
}
HICON u32_icon_from_resource(const uint8_t *bits, DWORD size, BOOL icon,
                             BOOL shared) {
  struct icon *i = from_bits(bits, size, !icon);
  if (!i)
    return 0;
  i->shared = shared;
  return (HICON)(uintptr_t)i->id;
}
/* Version 0x00030000 (Win32) images; LR_SHARED (0x8000) makes the handle
 * survive DestroyIcon. Requested sizes are met by resampling to the 32x32
 * USER icon. */
HICON W32API CreateIconFromResourceEx(const uint8_t *bits, DWORD size,
                                      BOOL icon, DWORD version, int cx, int cy,
                                      UINT flags) {
  U32_GUARD;
  (void)cx, (void)cy;
  if (version != 0x00030000u && version != 0x00020000u)
    return (HICON)(uintptr_t)u32_fail(87);
  return u32_icon_from_resource(bits, size, icon, !!(flags & 0x8000u));
}
HICON W32API CreateIconFromResource(const uint8_t *bits, DWORD size, BOOL icon,
                                    DWORD version) {
  return CreateIconFromResourceEx(bits, size, icon, version, 0, 0, 0);
}
/* fx-ddraw8b: CopyImage(IMAGE_BITMAP, LR_CREATEDIBSECTION) as Wine 10.0
 * dlls/user32/cursoricon.c CopyImage: the copy is a DIB section. A DIB
 * section source keeps its own header (depth, colour table or masks); any
 * other source gets a BI_RGB header of its depth and GetDIBits' table. The
 * size is cx x cy (zero: the source's). The pixels are copied with
 * GetDIBits/StretchDIBits (HALFTONE above 1 bpp; the source may be
 * selected in a DC) when the source is a DIB section, monochrome or of the
 * display's depth; otherwise the section is left as created, as Wine does.
 * Microsoft CopyImage: LR_CREATEDIBSECTION "...the new image [is] a DIB
 * section bitmap rather than a compatible bitmap"; LR_MONOCHROME is
 * ignored with it. */
#define U32_LR_CREATEDIBSECTION 0x2000u
static HANDLE copy_section(const struct u32_graphics *g, HANDLE h, int cx, int cy,
                           UINT flags) {
  /* DIBSECTION (w32/gdi32.h layout: 84 bytes on the i686 target; the host
   * model's pointers widen it, so the record is declared, not counted). */
  struct {
    struct { int32_t type, width, height, pitch; uint16_t planes, bpp; void *bits; } bm;
    uint8_t bmih[40];
    uint32_t bitfields[3];
    void *section;
    uint32_t offset;
  } ds;
  w32_fill(&ds, 0, sizeof(ds));
  int size = g->object(U32_PTR(h), sizeof(ds), &ds);
  if (size <= 0)
    return (HANDLE)(uintptr_t)u32_fail(6);
  if (cx < 0 || cy < 0)
    return (HANDLE)(uintptr_t)u32_fail(87);
  if (!g->get_dib_bits || !g->stretch_dib_bits || !g->dib_section || !g->memory_dc)
    return (HANDLE)(uintptr_t)u32_fail(120);
  LONG width = ds.bm.width, height = ds.bm.height;
  unsigned planes = ds.bm.planes, bpp = ds.bm.bpp;
  if (!cx) cx = (int)width;
  if (!cy) cy = (int)height;
  /* BITMAPINFOHEADER and 256 RGBQUADs (or three masks). */
  uint8_t *bi = u32_alloc(40 + 256 * 4);
  if (!bi)
    return (HANDLE)(uintptr_t)u32_fail(8);
  w32_fill(bi, 0, 40 + 256 * 4);
  BOOL section = size == (int)sizeof(ds);
  if (section)
    w32_copy(bi, ds.bmih, 40);
  else {
    w32_put32(bi, 40);
    w32_put16(bi + 12, (uint16_t)planes);
    w32_put16(bi + 14, (uint16_t)bpp);
  }
  w32_put32(bi + 4, (DWORD)cx);
  w32_put32(bi + 8, (DWORD)cy);
  /* A BI_BITFIELDS source's own masks follow the header (Wine's GetDIBits
   * writes them there); the colour table comes from GetDIBits. */
  BOOL masks = section && w32_u32(bi + 16) == 3;
  if (masks)
    w32_copy(bi + 40, ds.bitfields, 12);
  DWORD dc = g->memory_dc(0);
  if (dc)
    g->get_dib_bits(dc, U32_PTR(h), 0, (UINT)height, 0, bi, 0);
  if (masks)
    w32_copy(bi + 40, ds.bitfields, 12);
  void *bits = 0;
  DWORD copy = dc ? g->dib_section(dc, bi, 0, &bits, 0, 0) : 0;
  if (copy) {
    int display = 0;
    if (g->display_dc && g->device_caps) {
      DWORD screen = g->display_dc();
      if (screen) {
        display = g->device_caps(screen, 12); /* BITSPIXEL */
        g->delete_dc(screen);
      }
    }
    if (section || bpp == 1 || (int)bpp == display) {
      if (bpp > 1 && g->stretch_mode)
        g->stretch_mode(dc, 4); /* HALFTONE */
      w32_put32(bi + 4, (DWORD)width);
      w32_put32(bi + 8, (DWORD)height);
      w32_put32(bi + 20, 0);
      w32_put32(bi + 32, 0);
      w32_put32(bi + 36, 0);
      g->get_dib_bits(dc, U32_PTR(h), 0, (UINT)height, 0, bi, 0); /* biSizeImage */
      DWORD image = w32_u32(bi + 20);
      uint8_t *pixels = image ? u32_alloc(image) : 0;
      if (pixels) {
        g->get_dib_bits(dc, U32_PTR(h), 0, (UINT)height, pixels, bi, 0);
        if (masks)
          w32_copy(bi + 40, ds.bitfields, 12);
        DWORD old = g->select(dc, copy);
        g->stretch_dib_bits(dc, 0, 0, cx, cy, 0, 0, (int)width, (int)height, pixels, bi, 0,
                            0xcc0020u);
        g->select(dc, old);
        u32_free(pixels);
      }
    }
    if (flags & 8)
      g->delete_object(U32_PTR(h));
  }
  if (dc)
    g->delete_dc(dc);
  u32_free(bi);
  return copy ? (HANDLE)(uintptr_t)copy : (HANDLE)(uintptr_t)u32_fail(8);
}
/* CopyImage: bitmaps are copied through two memory DCs (stretched to cx/cy
 * when given); icons and cursors are duplicated (USER icons are 32x32).
 * LR_COPYDELETEORG (8) deletes the original. */
HANDLE W32API CopyImage(HANDLE h, UINT type, int cx, int cy, UINT flags) {
  U32_GUARD;
  const struct u32_graphics *g = u32_graphics();
  if (type == 1 || type == 2) {
    HICON copy = u32_icon_copy(h);
    if (copy && (flags & 8)) {
      struct icon *i = find(h);
      if (i && !i->shared)
        w32_fill(i, 0, sizeof(*i));
    }
    return copy;
  }
  if (type != 0)
    return (HANDLE)(uintptr_t)u32_fail(87);
  if (flags & U32_LR_CREATEDIBSECTION) {
    if (!g || !g->object)
      return (HANDLE)(uintptr_t)u32_fail(6);
    return copy_section(g, h, cx, cy, flags);
  }
  struct {
    LONG type, width, height, pitch;
    uint16_t planes, bpp;
    void *bits;
  } bm;
  if (!g || !g->object || !g->memory_dc || !g->create_bitmap || !g->bitblt ||
      g->object(U32_PTR(h), sizeof(bm), &bm) <= 0)
    return (HANDLE)(uintptr_t)u32_fail(6);
  int w = cx > 0 ? cx : bm.width, height = cy > 0 ? cy : bm.height;
  DWORD from = g->memory_dc(0), to = g->memory_dc(0);
  DWORD copy = from && to ? g->create_bitmap(w, height, 1, bm.bpp, 0) : 0;
  BOOL ok = 0;
  if (copy) {
    DWORD old_from = g->select(from, U32_PTR(h)), old_to = g->select(to, copy);
    BOOL(W32API * stretch)(DWORD, int, int, int, int, DWORD, int, int, int,
                            int, DWORD) =
        (BOOL(W32API *)(DWORD, int, int, int, int, DWORD, int, int, int, int,
                        DWORD))GetProcAddress(GetModuleHandleA("gdi32.dll"),
                                              "StretchBlt");
    ok = w == bm.width && height == bm.height
             ? g->bitblt(to, 0, 0, w, height, from, 0, 0, 0xcc0020u)
             : stretch && stretch(to, 0, 0, w, height, from, 0, 0, bm.width,
                                  bm.height, 0xcc0020u);
    g->select(from, old_from);
    g->select(to, old_to);
  }
  if (from)
    g->delete_dc(from);
  if (to)
    g->delete_dc(to);
  if (!ok) {
    if (copy)
      g->delete_object(copy);
    return (HANDLE)(uintptr_t)u32_fail(8);
  }
  if (flags & 8)
    g->delete_object(U32_PTR(h));
  return (HANDLE)(uintptr_t)copy;
}

/* PrivateExtractIcons: icon groups of a PE image (loaded as a data file)
 * or the image of a .ICO file. index >= 0 counts groups in resource order;
 * a negative index names the group's resource identifier. */
struct extract {
  UINT wanted, seen, count;
  int index;
  HICON *icons;
  UINT *ids;
  HANDLE module;
};
static HICON group_icon(HANDLE module, const void *name) {
  HANDLE group = FindResourceA(module, name, (void *)(uintptr_t)14);
  const uint8_t *g = group ? LoadResource(module, group) : 0;
  DWORD gn = group ? SizeofResource(module, group) : 0;
  if (!g || gn < 6 || w32_u16(g + 2) != 1 || !w32_u16(g + 4) ||
      gn < 6u + 14u * w32_u16(g + 4))
    return 0;
  /* fx-exeicons: the closest size, then the deepest image (iconx_rank),
   * with the group's own 16x16 image for the small icon. */
  unsigned order[1];
  UINT best = iconx_rank(g, gn, 14, 32, order, 1) == 1 ? order[0] : 0;
  UINT rid = w32_u16(g + 6 + best * 14 + 12);
  HANDLE r = FindResourceA(module, (void *)(uintptr_t)rid, (void *)(uintptr_t)3);
  const uint8_t *b = r ? LoadResource(module, r) : 0;
  HICON icon = b ? u32_icon_from_resource(b, SizeofResource(module, r), 1, 0) : 0;
  struct icon *i = icon ? find(icon) : 0;
  if (i)
    group_small(module, g, gn, i);
  return icon;
}
static BOOL W32API group_found(HANDLE module, const char *type, char *name,
                               intptr_t context) {
  (void)type;
  struct extract *x = (struct extract *)context;
  UINT at = x->seen++;
  BOOL take = x->index >= 0 ? at >= (UINT)x->index
                            : (uintptr_t)name == (uintptr_t)(UINT)-x->index;
  if (!take)
    return 1;
  if (x->icons) {
    HICON icon = group_icon(module, name);
    if (icon) {
      x->icons[x->count] = icon;
      if (x->ids)
        x->ids[x->count] = U32_ATOM(name) ? (UINT)(uintptr_t)name : 0;
      x->count++;
    }
  } else
    x->count++;
  return x->count < x->wanted;
}
/* fx-exeicons: an icon file (.ico, .cur, .ani, .bmp) or a 16-bit NE
 * program or library, read whole (bounded) and extracted by iconx with the
 * ExtractIcon index rules. 1 handled (*result set), 0 not such a file (a PE
 * image goes through the loader's resource tree below), the file missing
 * reports UINT_MAX as ExtractIconEx does. */
#define U32_ICON_FILE_MAX (8u << 20)
static int file_icons(const char *path, int index, HICON *icons, UINT *ids, UINT wanted, UINT *result) {
  HANDLE f = CreateFileA(path, 0x80000000u, 1, 0, 3, 0, 0);
  if (!f || f == (HANDLE)(intptr_t)-1)
    return 0;
  DWORD size = GetFileSize(f, 0), head = size < 4096 ? size : 4096, got = 0;
  uint8_t *data = u32_alloc(head ? head : 1);
  int handled = 0;
  if (data && size != 0xffffffffu && ReadFile(f, data, head, &got, 0) && got == head) {
    struct iconx_memory m = {data, head};
    struct iconx *x = u32_alloc(sizeof(*x));
    if (x) {
      iconx_init(x, iconx_memory_read, &m, head);
      int kind = iconx_kind(x);
      if (kind == ICONX_DOS && head >= 64 && w32_u32(data + 60) + 4 > head && size > head)
        kind = ICONX_PE;   /* a header past the probe: the loader decides */
      if (kind == ICONX_DOS) { handled = 1; *result = 0; }
      else if (kind != ICONX_PE && kind != ICONX_UNKNOWN && size <= U32_ICON_FILE_MAX) {
        uint8_t *whole = size > head ? u32_alloc(size) : data;
        DWORD more = 0;
        if (whole && whole != data) {
          w32_copy(whole, data, head);
          if (!ReadFile(f, whole + head, size - head, &more, 0) || more != size - head) {
            u32_free(whole);
            whole = 0;
          }
        }
        if (whole) {
          m = (struct iconx_memory){whole, size};
          iconx_init(x, iconx_memory_read, &m, size); x->png = u32_icon_png;
          int count = iconx_count(x);
          handled = 1;
          *result = 0;
          if (!icons)
            *result = count > 0 ? (UINT)count : 0;
          else {
            uint32_t *argb = u32_alloc((1024 + 256) * 4);
            for (UINT k = 0; argb && k < wanted; k++) {
              if (index < 0 && k)
                break;
              int at = index >= 0 ? index + (int)k : index;
              if (iconx_extract(x, at, 32, argb))
                break;
              struct icon *i = allocate(0);
              if (!i)
                break;
              icon_set_argb(i, argb);
              if (!iconx_extract(x, at, 16, argb + 1024)) {
                w32_copy(i->small, argb + 1024, sizeof(i->small));
                i->has_small = 1;
              }
              icons[*result] = (HICON)(uintptr_t)i->id;
              if (ids)
                ids[*result] = x->group_id;
              (*result)++;
            }
            if (argb)
              u32_free(argb);
          }
          if (whole != data)
            u32_free(whole);
        }
      }
      u32_free(x);
    }
  }
  if (data)
    u32_free(data);
  CloseHandle(f);
  return handled;
}
static UINT extract(const char *path, int index, HICON *icons, UINT *ids,
                    UINT wanted) {
  if (!path)
    return (UINT)u32_fail(87);
  UINT handled;
  if (file_icons(path, index, icons, ids, icons ? wanted : 0, &handled))
    return handled;
  HANDLE(W32API * load)(const char *, HANDLE, DWORD) =
      (HANDLE(W32API *)(const char *, HANDLE, DWORD))u32_kernel("LoadLibraryExA");
  BOOL(W32API * unload)(HANDLE) = (BOOL(W32API *)(HANDLE))u32_kernel("FreeLibrary");
  BOOL(W32API * names)(HANDLE, const char *,
                       BOOL(W32API *)(HANDLE, const char *, char *, intptr_t),
                       intptr_t) =
      (BOOL(W32API *)(HANDLE, const char *,
                      BOOL(W32API *)(HANDLE, const char *, char *, intptr_t),
                      intptr_t))u32_kernel("EnumResourceNamesA");
  if (!load || !names)
    return (UINT)u32_fail(120);
  HANDLE module = load(path, 0, 2); /* LOAD_LIBRARY_AS_DATAFILE */
  if (!module)
    return icons ? 0xffffffffu : 0u;
  struct extract x = {icons ? wanted : 0xffffffffu, 0, 0, index, icons, ids,
                      module};
  if (!icons)
    x.index = 0;
  if (!icons || wanted)
    names(module, (const char *)(uintptr_t)14, group_found, (intptr_t)&x);
  if (unload)
    unload(module);
  return x.count;
}
UINT W32API PrivateExtractIconsA(const char *path, int index, int cx, int cy,
                                 HICON *icons, UINT *ids, UINT n,
                                 UINT flags) {
  U32_GUARD;
  (void)cx, (void)cy, (void)flags;
  return extract(path, index, icons, ids, icons ? n : 0);
}
UINT W32API PrivateExtractIconsW(const WCHAR *path, int index, int cx, int cy,
                                 HICON *icons, UINT *ids, UINT n,
                                 UINT flags) {
  U32_GUARD;
  (void)cx, (void)cy, (void)flags;
  char *a = path ? u32_narrow(path) : 0;
  if (!a)
    return 0;
  UINT r = extract(a, index, icons, ids, icons ? n : 0);
  u32_text_free(a);
  return r;
}
/* PrivateExtractIconEx: large and small icons (both the 32x32 USER icon);
 * index -1 with no outputs counts the icons. */
UINT W32API PrivateExtractIconExA(const char *path, int index, HICON *large,
                                  HICON *small, UINT n) {
  U32_GUARD;
  if (index == -1 && !large && !small)
    return extract(path, 0, 0, 0, 0);
  UINT got = 0;
  if (large)
    got = extract(path, index, large, 0, n);
  if (small) {
    UINT s = extract(path, index, small, 0, n);
    if (!large)
      got = s;
  }
  return got == 0xffffffffu ? 0 : got;
}
UINT W32API PrivateExtractIconExW(const WCHAR *path, int index, HICON *large,
                                  HICON *small, UINT n) {
  U32_GUARD;
  char *a = path ? u32_narrow(path) : 0;
  if (!a)
    return 0;
  UINT r = PrivateExtractIconExA(a, index, large, small, n);
  u32_text_free(a);
  return r;
}

/* ---- fx-exeicons: the icon a window shows on the desktop ------------------
 * Microsoft: WM_GETICON ("A window that has no icon explicitly set (with
 * WM_SETICON) uses the icon for the registered window class"), WNDCLASSEX
 * hIconSm ("If this member is NULL, the system searches the icon resource
 * specified by the hIcon member for an icon of the appropriate size").
 * A window with neither shows its executable's first icon group (the owner's
 * fx-exeicons requirement; Windows documents a default icon there). The
 * desktop draws the 16 px icon in the caption and on the taskbar button and
 * the 32 px one in Alt+Tab. Only captioned top-level windows have them. */
static HICON exe_icon(void) {
  static HICON cached;
  static BOOL tried;
  if (tried)
    return cached;
  tried = 1;
  BOOL(W32API * names)(HANDLE, const char *,
                       BOOL(W32API *)(HANDLE, const char *, char *, intptr_t),
                       intptr_t) =
      (BOOL(W32API *)(HANDLE, const char *,
                      BOOL(W32API *)(HANDLE, const char *, char *, intptr_t),
                      intptr_t))u32_kernel("EnumResourceNamesA");
  HANDLE module = GetModuleHandleA(0);
  HICON icon = 0;
  struct extract x = {1, 0, 0, 0, &icon, 0, module};
  if (names && module)
    names(module, (const char *)(uintptr_t)14, group_found, (intptr_t)&x);
  struct icon *i = x.count ? find(icon) : 0;
  if (i)
    i->shared = 1;
  return cached = i ? icon : 0;
}
static void icon_argb(const struct icon *i, uint32_t *out32, uint32_t *out16) {
  if (out32)
    for (UINT p = 0; p < 1024; p++)
      out32[p] = i->mask[p] ? 0 : i->pixels[p] | 0xff000000u;
  if (!out16)
    return;
  if (i->has_small) {
    w32_copy(out16, i->small, sizeof(i->small));
    return;
  }
  for (UINT y = 0; y < 16; y++)
    for (UINT x = 0; x < 16; x++) {
      UINT a = 0, r = 0, g = 0, b = 0;
      for (UINT k = 0; k < 4; k++) {
        UINT p = (2 * y + k / 2) * 32 + 2 * x + k % 2;
        if (i->mask[p])
          continue;
        a += 255; r += (i->pixels[p] >> 16 & 255) * 255;
        g += (i->pixels[p] >> 8 & 255) * 255; b += (i->pixels[p] & 255) * 255;
      }
      out16[y * 16 + x] = a ? ((a + 2) / 4) << 24 | ((r + a / 2) / a) << 16 |
                                  ((g + a / 2) / a) << 8 | (b + a / 2) / a
                            : 0;
    }
}
static BOOL send_icon_as(struct u32_window *w, UINT size, UINT code, const uint32_t *argb) {
  struct u32_surface s = {.fd = -1};
  if (!u32_backend.surface(size, size, &s))
    return 0;
  for (UINT y = 0; y < size; y++)
    w32_copy((uint8_t *)s.pixels + y * s.pitch, argb + y * size, size * 4);
  uint8_t b[4];
  desk_put32(b, code);
  BOOL ok = u32_wire(w, DESK_V3_WINDOW_ICON, b, 4, s.fd);
  u32_backend.drop_surface(&s);
  return ok;
}
static BOOL send_icon(struct u32_window *w, UINT size, const uint32_t *argb) {
  return send_icon_as(w, size, size, argb);
}
/* fx-aboutui: the hIcon of ShellAboutA/W (Microsoft ShellAboutW: "hIcon: the handle of an icon that the function
 * displays in the dialog box"). Sent just before the About request as a one-shot 32 x 32 icon for that request
 * (DESK_V3_WINDOW_ICON, size field 32 | DESK_V3_ICON_ABOUT); the window's own icons are not touched. A handle that
 * is not an icon is ignored and the request shows the window's icon (Windows then shows its default). 1 when
 * nothing had to be sent or the desktop accepted it. */
BOOL u32_about_icon(struct u32_window *w, HICON icon) {
  struct icon *i = icon ? find(icon) : 0;
  if (!i || i->cursor || !w || !w->wire)
    return 1;
  uint32_t *argb = u32_alloc(1024 * 4);
  if (!argb)
    return 0;
  icon_argb(i, argb, 0);
  BOOL ok = send_icon_as(w, 32, 32u | DESK_V3_ICON_ABOUT, argb);
  u32_free(argb);
  return ok;
}
/* fx-aboutui round 4: ShellAbout with hWnd NULL has no window to send the one-shot icon for. As Windows draws the given
 * icon whatever the owner is, the request itself carries it: one 32 x 32 ARGB surface attached to the DESK_LAUNCH
 * "ciukiabout:" request (apps/desktop/protocol.c). A handle that is not an icon sends the request without a surface. */
BOOL u32_about_wire(HICON icon, const void *payload, UINT n, DWORD *token) {
  struct icon *i = icon ? find(icon) : 0;
  if (!i || i->cursor)
    return u32_wire_token(0, DESK_LAUNCH, payload, n, -1, token);
  uint32_t *argb = u32_alloc(1024 * 4);
  if (!argb)
    return 0;
  struct u32_surface s = {.fd = -1};
  if (!u32_backend.surface(32, 32, &s)) {
    u32_free(argb);
    return 0;
  }
  icon_argb(i, argb, 0);
  for (UINT y = 0; y < 32; y++)
    w32_copy((uint8_t *)s.pixels + y * s.pitch, argb + y * 32, 32 * 4);
  BOOL ok = u32_wire_token(0, DESK_LAUNCH, payload, n, s.fd, token);
  u32_backend.drop_surface(&s);
  u32_free(argb);
  return ok;
}
BOOL u32_window_icon(struct u32_window *w) {
  if (!w || !w->wire || w->parent || (w->exstyle & WS_EX_TOOLWINDOW) ||
      ((w->style & WS_CAPTION) != WS_CAPTION && !(w->exstyle & 0x40000u /* WS_EX_APPWINDOW */)))
    return 1;
  struct icon *big = find(w->icon_big ? w->icon_big : w->cls ? w->cls->c.hIcon : 0);
  struct icon *small = find(w->icon_small ? w->icon_small : w->cls ? w->cls->c.hIconSm : 0);
  if (big && big->cursor)
    big = 0;
  if (small && small->cursor)
    small = 0;
  if (!big && !small)
    big = find(exe_icon());
  if (!big && !small)
    big = find(LoadIconA(0, (const char *)(uintptr_t)32512u)); /* IDI_APPLICATION */
  if (!big && !small) return 0;
  uint32_t *argb = u32_alloc((1024 + 256) * 4);
  if (!argb)
    return 0;
  icon_argb(big ? big : small, argb, 0);
  icon_argb(small ? small : big, 0, argb + 1024);
  BOOL ok = send_icon(w, 32, argb) && send_icon(w, 16, argb + 1024);
  u32_free(argb);
  return ok;
}

/* fx-exeicons: the shell's default icons for ciukishell's SHGetFileInfo, the
 * Tango 0.8.90 images the native shell shows for the same objects: 0 a file
 * without its own icon, 1 a folder, 2 a program without icons, 3 an open
 * folder. Shared handles (DestroyIcon keeps them), with their 16x16 image. */
HICON W32API CiukiShellIcon(UINT kind) {
  U32_GUARD;
  static const unsigned int *const large[4] = {tango_document32, tango_folder32, tango_program32, tango_folder_open32};
  static const unsigned int *const little[4] = {tango_document16, tango_folder16, tango_program16, tango_folder_open16};
  if (kind > 3)
    return (HICON)(uintptr_t)u32_fail(87);
  DWORD resource = 0x10000u + kind;
  for (UINT k = 0; k < 64; k++)
    if (icons[k].id && icons[k].shared && !icons[k].cursor && icons[k].resource == resource)
      return (HICON)(uintptr_t)icons[k].id;
  struct icon *i = allocate(0);
  if (!i)
    return 0;
  i->shared = 1;
  i->resource = resource;
  icon_set_argb(i, large[kind]);
  w32_copy(i->small, little[kind], sizeof(i->small));
  i->has_small = 1;
  return (HICON)(uintptr_t)i->id;
}


/* fx-rtfm round 3: LoadImage(IMAGE_ICON/IMAGE_CURSOR, LR_LOADFROMFILE) of a stand-alone .ico, .cur or .ani file,
 * as Wine 10.0 dlls/user32/cursoricon.c CURSORICON_LoadFromFile does it: a RIFF file is an animated cursor
 * (CURSORICON_CreateIconFromANI); otherwise the file is an icon directory (NEWHEADER, then 16-byte
 * ICONDIRENTRY/CURSORDIRENTRY records; idType is not checked, so an .ico loads as a cursor and a .cur as an icon),
 * whose best entry is chosen by CURSORICON_FindBestIcon (closest size, then the depth closest to the display's;
 * LR_MONOCHROME: 1 bpp) or CURSORICON_FindBestCursor (the largest not above the size, else the smallest above it),
 * with the entry sizes of CURSORICON_GetFileEntry (bit count from the image's own header or PNG IHDR). The size is
 * cx/cy; with LR_DEFAULTSIZE a zero dimension is SM_CXICON/SM_CYICON (SM_CXCURSOR for cursors); without it, cx = cy = 0
 * takes the first entry. The cursor hot spot is the chosen entry's wPlanes/wBitCount pair even for an .ico (Wine's
 * test_LoadImage expects 1,1 from such an entry on Windows); CiukiOS clamps it inside the image. Microsoft LoadImage:
 * LR_LOADFROMFILE "Loads the stand-alone image from the file specified by name (icon, cursor, or bitmap file)";
 * LR_DEFAULTSIZE "Uses the width or height specified by the system metric values for cursors or icons, if the cx or
 * cy values are set to zero". As in Wine, LR_LOADFROMFILE ignores LR_SHARED: the caller owns the handle. USER keeps
 * an icon as its 32x32 image (from_bits resamples the chosen entry); cursors use the compositor's bounded CUR/ANI
 * core (0..64 px), so the chosen entry is handed to it as a one-image .cur. */
#define U32_IMAGE_FILE_MAX ICONX_READ_BUDGET
static uint8_t *image_file(const char *path, DWORD *bytes) {
  HANDLE f=CreateFileA(path,0x80000000u,1,0,3,0,0);
  if (!f || f==(HANDLE)(intptr_t)-1) return (uint8_t *)(uintptr_t)u32_fail(2);
  DWORD n=GetFileSize(f,0),got=0;
  uint8_t *data=n && n!=~0u && n<=U32_IMAGE_FILE_MAX ? u32_alloc(n) : 0;
  BOOL read=data && ReadFile(f,data,n,&got,0) && got==n;
  CloseHandle(f);
  if (!read) { u32_free(data); return (uint8_t *)(uintptr_t)u32_fail(13); }
  *bytes=n; return data;
}
/* Wine CURSORICON_GetFileEntry; a zero bWidth/bHeight of a DIB entry is 256 (the ICONDIRENTRY definition). */
static BOOL file_entry(const uint8_t *d, DWORD size, int n, int *cx, int *cy, int *bits) {
  if (n>=(int)w32_u16(d+4) || 6u+16u*(DWORD)(n+1)>size) return 0;
  const uint8_t *e=d+6+n*16; DWORD off=w32_u32(e+12);
  if (off>size-4) return 0;
  const uint8_t *b=d+off;
  if (b[0]==0x89 && b[1]=='P' && b[2]=='N' && b[3]=='G') {   /* get_png_info */
    static const uint8_t ihdr[8]={0,0,0,13,'I','H','D','R'};
    if (size-off<29 || b[4]!=13 || b[5]!=10 || b[6]!=26 || b[7]!=10 || __builtin_memcmp(b+8,ihdr,8)) return 0;
    *cx=(int)((DWORD)b[16]<<24|(DWORD)b[17]<<16|(DWORD)b[18]<<8|b[19]);
    *cy=(int)((DWORD)b[20]<<24|(DWORD)b[21]<<16|(DWORD)b[22]<<8|b[23]);
    *bits=b[25]==6 ? 32 : 24;
    return *cx>0 && *cy>0;
  }
  if (w32_u32(b)!=12) { if (size-off<40) return 0; *bits=w32_u16(b+14); }
  else { if (size-off<12) return 0; *bits=w32_u16(b+10); }
  *cx=e[0] ? e[0] : 256; *cy=e[1] ? e[1] : 256;
  return 1;
}
static int file_absolute(int v) { return v<0 ? -v : v; }
/* Wine CURSORICON_FindBestIcon over the file directory. */
static int file_best_icon(const uint8_t *d, DWORD size, int width, int height, int depth, UINT flags) {
  UINT total=0xffffffffu,color=0xffffffffu,dx=0,dy=0; int cx,cy,bits,best=-1;
  if (flags&0x40) { if (!width) width=GetSystemMetrics(11); if (!height) height=GetSystemMetrics(12); }
  else if (!width && !height) { if (!file_entry(d,size,0,&width,&height,&bits)) return -1; total=0; }
  for (int i=0;total && file_entry(d,size,i,&cx,&cy,&bits);i++) {
    UINT x=(UINT)file_absolute(width-cx),y=(UINT)file_absolute(height-cy);
    if (total>x+y) { dx=x; dy=y; total=x+y; }
  }
  for (int i=0;file_entry(d,size,i,&cx,&cy,&bits);i++)
    if ((UINT)file_absolute(width-cx)==dx && (UINT)file_absolute(height-cy)==dy && color>(UINT)file_absolute(depth-bits)) {
      best=i; color=(UINT)file_absolute(depth-bits);
    }
  return best;
}
/* Wine CURSORICON_FindBestCursor over the file directory. */
static int file_best_cursor(const uint8_t *d, DWORD size, int width, int height, UINT flags) {
  int cx,cy,bits,best=-1,mw=0,mh=0,mb=0;
  if (flags&0x40) { if (!width) width=GetSystemMetrics(13); if (!height) height=GetSystemMetrics(14); }
  else if (!width && !height) return file_entry(d,size,0,&cx,&cy,&bits) ? 0 : -1;
  for (int pass=0;pass<2 && best<0;pass++) {
    if (pass) mw=mh=255;
    for (int i=0;file_entry(d,size,i,&cx,&cy,&bits);i++) {
      if (!pass && (cx>width || cy>height || cx<mw || cy<mh)) continue;
      if (pass && (cx>mw || cy>mh)) continue;
      if (cx==mw && cy==mh && ((flags&1) ? mb && bits>=mb : bits<=mb)) continue;
      best=i; mw=cx; mh=cy; mb=bits;
    }
  }
  return best<0 && file_entry(d,size,0,&cx,&cy,&bits) ? 0 : best;
}
static int display_depth(UINT flags) {
  if (flags&1) return 1;   /* LR_MONOCHROME */
  HDC dc=GetDC(0); const struct u32_graphics *g=u32_graphics();
  int depth=dc && g && g->device_caps ? (int)g->device_caps(U32_PTR(dc),12 /* BITSPIXEL */) : 32;
  if (dc) ReleaseDC(0,dc);
  return depth;
}
static HCURSOR cursor_memory(uint8_t *data,DWORD bytes,int cx,int cy,UINT flags);
HANDLE u32_image_file(const char *path, int cx, int cy, UINT flags, BOOL cursor) {
  if (!path || U32_ATOM(path) || cx<0 || cy<0 || (cursor && (cx>64 || cy>64 || (cx && cy && cx!=cy))))
    return (HANDLE)(uintptr_t)u32_fail(87);
  DWORD n=0; uint8_t *data=image_file(path,&n);
  if (!data) return 0;
  if (n>=4 && !__builtin_memcmp(data,"RIFF",4)) {
    if (n>CURSORX_FILE_MAX) { u32_free(data); return (HANDLE)(uintptr_t)u32_fail(13); }
    HCURSOR h=cursor_memory(data,n,cx<=64 ? cx : 0,cy<=64 ? cy : 0,flags);
    struct icon *i=!cursor && h ? find(h) : 0;
    if (i) {   /* an icon from an .ani file: its first frame, a static icon */
      i->cursor=0; i->hotx=i->hoty=0; u32_free(i->cursor_file); i->cursor_file=0; i->cursor_bytes=i->cursor_size=0;
    }
    return h;
  }
  UINT count=n>=6 ? w32_u16(data+4) : 0;
  int best=-1;
  if (n>=6 && !w32_u16(data) && count && n>=6u+16u*count)
    best=cursor ? file_best_cursor(data,n,cx,cy,flags) : file_best_icon(data,n,cx,cy,display_depth(flags),flags);
  const uint8_t *e=best>=0 ? data+6+best*16 : 0;
  DWORD off=e ? w32_u32(e+12) : 0,size=e ? w32_u32(e+8) : 0;
  if (!e || off>n || size>n-off || !size) { u32_free(data); return (HANDLE)(uintptr_t)u32_fail(13); }
  if (!cursor) {
    struct icon *i=from_bits(data+off,size,0);
    u32_free(data);
    return i ? (HANDLE)(uintptr_t)i->id : 0;
  }
  if (w32_u16(data+2)==2 && count==1) return cursor_memory(data,n,cx,cy,flags);
  /* the chosen entry as a one-image .cur for the bounded cursor core */
  int w=0,h=0,bits=0; (void)file_entry(data,n,best,&w,&h,&bits);
  UINT hx=w32_u16(e+4),hy=w32_u16(e+6);
  if (hx>=(UINT)w) hx=(UINT)w-1;
  if (hy>=(UINT)h) hy=(UINT)h-1;
  uint8_t *one=size<=CURSORX_FILE_MAX-22 ? u32_alloc(22+size) : 0;
  if (!one) { u32_free(data); return (HANDLE)(uintptr_t)u32_fail(size<=CURSORX_FILE_MAX-22 ? 8 : 13); }
  w32_fill(one,0,22); one[2]=2; one[4]=1;
  w32_copy(one+6,e,8); one[10]=(uint8_t)hx; one[11]=(uint8_t)(hx>>8); one[12]=(uint8_t)hy; one[13]=(uint8_t)(hy>>8);
  w32_put32(one+14,size); w32_put32(one+18,22);
  w32_copy(one+22,data+off,size); u32_free(data);
  return cursor_memory(one,22+size,cx,cy,flags);
}
/* CUR/ANI files use the same bounded parser as the compositor. Keep the
 * original file for one transport install; the desktop owns the timeline. */
HCURSOR u32_cursor_file(const char *path,int cx,int cy,UINT flags) {
  return (HCURSOR)u32_image_file(path,cx,cy,flags,1);
}
/* fx-t31-ui: a CUR/ANI image in memory (owned `data`, freed on failure),
 * shared by files and RT_ANICURSOR resources. */
static HCURSOR cursor_memory(uint8_t *data,DWORD bytes,int cx,int cy,UINT flags) {
  struct iconx *x=u32_alloc(sizeof(*x));
  uint32_t *pixels=u32_alloc(64*64*4);
  struct cursorx a;
  struct icon *i=0;
  if (x && pixels) {
    struct iconx_memory memory={data,bytes}; iconx_init(x,iconx_memory_read,&memory,bytes); x->png=u32_icon_png;
    if (!cursorx_parse(x,&a)) {
      unsigned size=cx ? (unsigned)cx : cy ? (unsigned)cy : flags&0x40 ? 32 :
          (a.offset[0]+6<bytes && data[a.offset[0]+6] ? data[a.offset[0]+6] : 256);
      BOOL valid=size && size<=64;
      unsigned hx=0,hy=0;
      for (unsigned frame=0;valid && frame<a.frames;frame++) {
        x->budget=ICONX_READ_BUDGET;
        if (cursorx_decode(x,&a,frame,size,pixels,&hx,&hy)) valid=0;
      }
      if (valid && (i=allocate(1))) {
        /* A static preview for legacy DrawIcon/GetIconInfo; publish keeps
         * the full native raster and animation in the compositor. */
        x->budget=ICONX_READ_BUDGET;
        if (cursorx_decode(x,&a,a.sequence[0],32,pixels,&hx,&hy)) {
          w32_fill(i,0,sizeof(*i)); i=0;
        } else {
          i->hotx=hx; i->hoty=hy;
          for (unsigned k=0;k<1024;k++) { i->pixels[k]=pixels[k]; i->mask[k]=!(pixels[k]>>24); }
          i->cursor_file=data; i->cursor_bytes=bytes; i->cursor_size=size; data=0;
        }
      }
    }
  }
  u32_free(pixels); u32_free(x); u32_free(data);
  if (!i) return (HCURSOR)(uintptr_t)u32_fail(13);
  return (HCURSOR)(uintptr_t)i->id;
}
/* Wine: LoadImage(IMAGE_CURSOR, LR_LOADFROMFILE | LR_DEFAULTSIZE). */
HCURSOR W32API LoadCursorFromFileA(const char *path) {
  U32_GUARD;
  return u32_cursor_file(path,0,0,0x40);
}
