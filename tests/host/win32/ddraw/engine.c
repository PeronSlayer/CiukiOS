/* Authored fixture games: raw COM calls, real GDI, independent frame oracle in
 * Python. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/ddraw/internal.h"
#include <ciuki/abi.h>
#include <ciuki/present_abi.h>
#include <w32/shims.h>
#include <w32/pixelformat.h>
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../../win32/ddraw/scene.h"
/* Raw COM ABI, intentionally independent of com.c's private factory type. */
extern DDRESULT API DllGetClassObject(const DDGUID *, const DDGUID *, void **);
extern DDRESULT API DllCanUnloadNow(void);
static const DDGUID com_factory = {1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const DDGUID com_classes[] = {
  {0xd7b70ee0,0x4340,0x11cf,{0xb0,0x63,0,0x20,0xaf,0xc2,0xcd,0x35}},
  {0x3c305196,0x50db,0x11d3,{0x9c,0xfe,0,0xc0,0x4f,0xd9,0x30,0xc5}},
  {0x593817a0,0x7db3,0x11cf,{0xa2,0xde,0,0xaa,0,0xb9,0x33,0x56}}};
#define COM_SLOT(p,n) ((*(void *const *const *)(p))[n])
#define COM_RELEASE(p) ((DWORD(API *)(void *))COM_SLOT(p,2))(p)
#define COM_CREATE(f,o,id,out) ((DDRESULT(API *)(void *,void *,const DDGUID *,void **))COM_SLOT(f,3))(f,o,id,(void **)(out))
#define COM_INIT(d,g) METHOD(d,18,DDRESULT(API *)(DD *,const DDGUID *))(d,g)
extern long host_allocations, host_bytes, host_fail_after;
extern unsigned host_play_frames;
void host_canaries(void);
int host_replay(const uint8_t *, DWORD, struct dd_lease *);
void host_shim_mask(DWORD);
#define METHOD(o, n, signature) ((signature)((o)->vt[n]))
#define Q(o, id, out)                                                          \
  METHOD(o, 0, DDRESULT (*)(DD *, const DDGUID *, void **))(o, id,             \
                                                            (void **)(out))
#define ADD(o) METHOD(o, 1, DWORD (*)(DD *))(o)
#define RELEASE(o) METHOD(o, 2, DWORD (*)(DD *))(o)
#define COOP(o, h, f)                                                          \
  METHOD(o, 20, DDRESULT (*)(DD *, uintptr_t, DWORD))(o, h, f)
#define SETMODE(o, w, h, b)                                                    \
  METHOD(o, 21, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, DWORD, DWORD))(        \
      o, w, h, b, 60, 0)
#define CREATE(o, desc, out)                                                   \
  METHOD(o, 6, DDRESULT (*)(DD *, const DDDESC *, DD **, void *))(o, desc,     \
                                                                  out, 0)
#define BLT(o, dr, s, sr, f, fx)                                               \
  METHOD(o, 5,                                                                 \
         DDRESULT (*)(DD *, const RECT *, DD *, const RECT *, DWORD,           \
                      const DDFX *))(o, dr, s, sr, f, fx)
#define LOCK(o, r, desc, f)                                                    \
  METHOD(o, 25, DDRESULT (*)(DD *, const RECT *, DDDESC *, DWORD, void *))(    \
      o, r, desc, f, 0)
#define UNLOCK(o, r) METHOD(o, 32, DDRESULT (*)(DD *, const void *))(o, r)
#define LOST(o) METHOD(o, 24, DDRESULT (*)(DD *))(o)
#define RESTORE(o) METHOD(o, 27, DDRESULT (*)(DD *))(o)
#define FLIP(o, t, f) METHOD(o, 11, DDRESULT (*)(DD *, DD *, DWORD))(o, t, f)
#define KEY(o, f, k)                                                           \
  METHOD(o, 29, DDRESULT (*)(DD *, DWORD, const DDKEY *))(o, f, k)
#define ATTACHED(o, cap, out)                                                  \
  METHOD(o, 12, DDRESULT (*)(DD *, const DWORD *, DD **))(o, cap, out)
#define SETPAL(o, p) METHOD(o, 31, DDRESULT (*)(DD *, DD *))(o, p)
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include "../../../../apps/desktop/clipboard.h"
#include "../../../../apps/libdeskui/clipstore.h"
static BOOL capture_enabled;
static uint32_t capture_rgb[640*480];
static unsigned capture_calls;
struct desk_box desk_outer(const struct desk_client *c) { return c->frame; }
int desk_w32_capture(struct desktop *d,uint32_t **out,unsigned *w,unsigned *h) {
  assert(d->v3_lease_state==1 && capture_enabled);
  *out=malloc(sizeof(capture_rgb));assert(*out);
  memcpy(*out,capture_rgb,sizeof(capture_rgb));*w=640;*h=480;capture_calls++;return 0;
}
static uint64_t now;
static DWORD frame_count, window_count, palette_count, gamma_count;
static DWORD palette_last_first, palette_last_count, palette_entries; /* fx-ddraw8b */
static BOOL mode_refused;
static BOOL benchmark_enabled;
static DD *release_window_surface, *release_window_device;
static uint8_t benchmark_sink[640 * 480];
static struct dd_lease current;
static BOOL indexed_capture;
static DWORD indexed_palette[256];
static uint8_t indexed_pixels[640*480*3];
static DWORD budget = 4 * 1024 * 1024;
static unsigned edid_inventory;
static uint32_t digest(const void *data, DWORD bytes) {
  const uint8_t *p = data;
  uint32_t h = 2166136261u;
  for (DWORD i = 0; i < bytes; i++)
    h = (h ^ p[i]) * 16777619u;
  return h;
}
static DWORD display_bits_override;
static BOOL display(struct dd_display *d) {
  *d = (struct dd_display){
      .width = 800,
      .height = 600,
      .bpp = 32,
      .vram = budget,
      .count = 3,
      .modes = {{640, 480, 16}, {800, 600, 32}, {1024, 768, 32}}};
  if (edid_inventory==3) {
    /* fx-hlplay round 5: a 1:5:5:5 640x480 mode, a 5:6:5 800x600 mode, a
     * 32-bit 1024x768 mode and a banked 5:5:5 512x384 mode. */
    d->width=1024;d->height=768;d->bpp=32;d->count=4;
    d->modes[0]=(struct dd_mode){640,480,16};d->layout[0]=(struct dd_mode_layout){1280,3,0};
    d->modes[1]=(struct dd_mode){800,600,16};d->layout[1]=(struct dd_mode_layout){1600,1,0};
    d->modes[2]=(struct dd_mode){1024,768,32};d->layout[2]=(struct dd_mode_layout){4096,1,0};
    d->modes[3]=(struct dd_mode){512,384,16};d->layout[3]=(struct dd_mode_layout){1024,0,0};
    return 1;
  }
  if (edid_inventory) {
    d->width=1366;d->height=768;d->bpp=edid_inventory==2 ? 8 : 32;
    d->count=edid_inventory==2 ? 1 : DD_DISPLAY_MAX_MODES;
    for (unsigned i=0;i<d->count;i++) d->modes[i]=(struct dd_mode){1024,768,32};
    d->modes[d->count-1]=(struct dd_mode){1366,768,d->bpp};
  }
  if (display_bits_override) /* fx-d3dsav round 14: a 16 bpp screen */
    d->bpp = display_bits_override;
  return 1;
}
static DDRESULT lease(uintptr_t hwnd, DWORD w, DWORD h, DWORD b,
                      struct dd_lease *out) {
  assert(hwnd);
  if(mode_refused) {current.active=0;return DDERR_UNSUPPORTED;}
  current =
      (struct dd_lease){1, current.token + 1,      current.generation + 1, w, h,
                        b, (w * (b / 8) + 3) & ~3u, 0};
  *out = current;
  return 0;
}
static void revoke(uintptr_t hwnd) {
  (void)hwnd;
  current.active = 0;
}
static void lease_poll(uintptr_t hwnd, struct dd_lease *out) {   /* not poll(2): deskui.h includes <poll.h> (fx-filesresident) */
  (void)hwnd;
  *out = current;
}
static DDRESULT frame(const struct dd_lease *l, const struct w32_dib *d) {
  assert(l->active && l->token == current.token &&
         l->generation == current.generation);
  frame_count++;
  if (indexed_capture) {
    assert(d->bpp==8 && d->width<=640 && d->height<=480);
    for (DWORD y=0;y<d->height;y++) for (DWORD x=0;x<d->width;x++) {
      DWORD c=indexed_palette[d->bits[y*d->pitch+x]];
      DWORD at=(y*d->width+x)*3;
      indexed_pixels[at]=(uint8_t)(c>>16);
      indexed_pixels[at+1]=(uint8_t)(c>>8);
      indexed_pixels[at+2]=(uint8_t)c;
    }
  }
  if (capture_enabled) {
    assert(d->width==640 && d->height==480);
    for (unsigned y=0;y<480;y++) for(unsigned x=0;x<640;x++)
      capture_rgb[y*640+x]=w32_dib_rgb(d,x,y);
  }
  if (benchmark_enabled) {
    assert(d->size == sizeof(benchmark_sink));
    w32_copy(benchmark_sink, d->bits, d->size);
    return 0;
  }
  printf("PRESENT %u %u %u %08x\n", d->width, d->height, d->bpp,
         digest(d->bits, d->size));
  return 0;
}
static DDRESULT palette(const struct dd_lease *l, DWORD first, DWORD count,
                        const DWORD *colors) {
  assert(l->active && first + count <= 256 && colors);
  palette_count++;
  palette_last_first = first;
  palette_last_count = count;
  palette_entries += count;
  if (indexed_capture) memcpy(indexed_palette+first,colors,count*sizeof(*colors));
  return 0;
}
static DDRESULT gamma(const struct dd_lease *l, const DDGAMMA *g) {
  assert(l->active && g);
  gamma_count++;
  return 0;
}
static RECT visible_rects[] = {{2, 1, 8, 6}, {10, 3, 13, 9}};
static DDRESULT clip(uintptr_t hwnd, RECT *rects, DWORD *count) {
  if (hwnd != 1)
    return DDERR_INVALIDPARAMS;
  if (!rects) {
    *count = 2;
    return 0;
  }
  if (*count < 2) {
    *count = 2;
    return DDERR_MOREDATA;
  }
  memcpy(rects, visible_rects, sizeof(visible_rects));
  *count = 2;
  return 0;
}
static DDRESULT window(uintptr_t hwnd, const struct w32_dib *d,
                       const RECT *rects, DWORD count) {
  assert(hwnd == 1 && count == 2 && rects);
  window_count++;
  if (release_window_surface) {
    DD *surface = release_window_surface, *device = release_window_device;
    release_window_surface = release_window_device = 0;
    RELEASE(surface);
    RELEASE(device);
  }
  printf("WINDOW %u %u %u %08x\n", d->width, d->height, d->bpp,
         digest(d->bits, d->size));
  return 0;
}
static uint64_t clock_ns(void) { return now; }
static void wait_ns(uint64_t target) {
  assert(target >= now);
  now = target;
}
/* The recorded backend keeps the whole-frame entry (frame_rect NULL):
 * every fixture's PRESENT digest is of the whole primary. fx-scperf's
 * damage mode installs damage_backend below instead. */
static const struct dd_backend backend = {display, lease,    revoke, lease_poll,
                                          frame,   palette,  gamma,  clip,
                                          window,  clock_ns, wait_ns, 0};
static DD *device(void) {
  DD *d = 0;
  assert(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  return d;
}
static DD *surface(DD *d, DWORD w, DWORD h, DWORD bpp, DWORD caps) {
  DDDESC2 desc = {0};
  desc.old = (DDDESC){
      .size = sizeof(desc),
      .flags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT,
      .width = w,
      .height = h,
      .caps = caps,
      .pixel = {32, DDPF_RGB | (bpp == 8 ? DDPF_PALETTEINDEXED8 : 0), 0, bpp,
                bpp == 16  ? 0xf800
                : bpp == 8 ? 0
                           : 0xff0000,
                bpp == 16  ? 0x7e0
                : bpp == 8 ? 0
                           : 0xff00,
                bpp == 8 ? 0 : 255, 0}};
  if (bpp == 16)
    desc.old.pixel.blue = 31;
  DD *s = 0;
  assert(CREATE(d, &desc.old, &s) == 0);
  return s;
}
static DD *primary(DD *d, DWORD back) {
  DDDESC2 desc = {0};
  desc.old = (DDDESC){.size = sizeof(desc),
                      .flags = DDSD_CAPS | (back ? DDSD_BACKBUFFERCOUNT : 0),
                      .caps = DDSCAPS_PRIMARYSURFACE |
                              (back ? DDSCAPS_FLIP | DDSCAPS_COMPLEX : 0),
                      .backbuffers = back};
  DD *s = 0;
  assert(CREATE(d, &desc.old, &s) == 0);
  return s;
}
static void clean(DD *d) {
  RELEASE(d);
  w32_ddraw_process_exit();
  w32_gdi_process_exit();
  host_canaries();
  assert(host_allocations == 0 && host_bytes == 0 &&
         w32_ddraw_surface_bytes() == 0);
}
static void abi(void) {
  DD *d = device();
  void *out = (void *)1;
  assert(DirectDrawCreateEx(0, &out, &dd_iids[0], 0) == DDERR_INVALIDPARAMS &&
         out == 0);
  for (unsigned i = 0; i < 4; i++) {
    DD *view = 0;
    assert(Q(d, &dd_iids[i], &view) == 0);
    DD *identity = 0;
    assert(Q(view, &dd_unknown_iid, &identity) == 0);
    assert(identity == &((struct dd_device *)d->owner)->base.interfaces[0]);
    RELEASE(identity);
    uint8_t buffer[160];
    memset(buffer, 0xa5, sizeof(buffer));
    DDDESC *desc = (void *)buffer;
    desc->size = view->generation >= 4 ? sizeof(DDDESC2) : sizeof(DDDESC);
    DWORD size = desc->size;
    assert(METHOD(view, 12, DDRESULT (*)(DD *, DDDESC *))(view, desc) == 0);
    for (DWORD k = size; k < 160; k++)
      assert(buffer[k] == 0xa5);
    RELEASE(view);
  }
  /* fx-hlplay-gl: the authored DirectDraw has no Direct3D. Half-Life 1.0's
   * launcher offers "&Direct3D" in Video modes only when QueryInterface for
   * IID_IDirect3D3 succeeds on its own DirectDraw (hl.exe), so the dialog
   * refuses Direct3D cleanly; hw.dll's D3D renderer gets Wine's DirectDraw
   * through the ddraw-wined3d@1(hw.dll) shim instead. */
  static const DDGUID d3d_iids[] = {
      {0x3bba0080, 0x2421, 0x11cf, {0xa3, 0x1a, 0x00, 0xaa, 0x00, 0xb9, 0x33, 0x56}},
      {0x6aae1ec1, 0x662a, 0x11d0, {0x88, 0x9d, 0x00, 0xaa, 0x00, 0xbb, 0xb7, 0x6a}},
      {0xbb223240, 0xe72b, 0x11d0, {0xa9, 0xb4, 0x00, 0xaa, 0x00, 0xc0, 0x99, 0x3e}}};
  for (unsigned i = 0; i < 3; i++) {
    DD *view = (DD *)1;
    assert(Q(d, &d3d_iids[i], &view) == (DDRESULT)0x80004002u && view == 0);
  }
  const DWORD sizes[] = {172, 316, 364, 380};
  for (unsigned i = 0; i < 4; i++) {
    uint8_t caps[400];
    memset(caps, 0xa5, sizeof(caps));
    w32_put32(caps, sizes[i]);
    assert(METHOD(d, 11, DDRESULT (*)(DD *, void *, void *))(d, caps, 0) == 0);
    assert(w32_u32(caps + 60) == budget);
    for (DWORD k = sizes[i]; k < 400; k++)
      assert(caps[k] == 0xa5);
  }
  /* fx-d3dbeta: the levels Windows accepts and refuses (Wine 9
   * dlls/ddraw/tests/ddraw1.c 3494-3498 and 8386-8392, which pass on
   * Windows; ddraw.c ddraw_set_cooperative_level): DDSCL_NORMAL |
   * DDSCL_FULLSCREEN is the normal level, so a mode change still needs the
   * exclusive level. */
  assert(COOP(d, 1, 0) == DDERR_INVALIDPARAMS);
  assert(COOP(d, 1, DDSCL_FULLSCREEN) == DDERR_INVALIDPARAMS);
  assert(COOP(d, 1, DDSCL_EXCLUSIVE) == DDERR_INVALIDPARAMS);
  assert(COOP(d, 1, DDSCL_NORMAL | DDSCL_EXCLUSIVE) == DDERR_INVALIDPARAMS);
  assert(COOP(d, 1, DDSCL_NORMAL | DDSCL_FULLSCREEN) == 0);
  assert(SETMODE(d, 640, 480, 16) == DDERR_NOEXCLUSIVEMODE);
  assert(COOP(d, 1, DDSCL_NORMAL) == 0);
  DD *s = surface(d, 13, 9, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
  for (unsigned i = 0; i < 5; i++) {
    DD *view = 0;
    assert(Q(s, &dd_surface_iids[i], &view) == 0);
    DDDESC2 desc = {0};
    desc.old.size = view->generation >= 4 ? sizeof(desc) : sizeof(desc.old);
    assert(METHOD(view, 22, DDRESULT (*)(DD *, DDDESC *))(view, &desc.old) ==
           0);
    desc.old.size = 107;
    assert(METHOD(view, 22, DDRESULT (*)(DD *, DDDESC *))(view, &desc.old) ==
           DDERR_INVALIDPARAMS);
    RELEASE(view);
  }
  DD *g = 0, *color = 0;
  assert(Q(s, &dd_gamma_iid, &g) == 0 && Q(s, &dd_color_iid, &color) == 0);
  DDGAMMA ramp = {0};
  assert(METHOD(g, 4, DDRESULT (*)(DD *, DWORD, const DDGAMMA *))(g, 0,
                                                                  &ramp) == 0);
  RELEASE(g);
  RELEASE(color);
  assert(ADD(s) == 2);
  assert(RELEASE(s) == 1);
  RELEASE(s);
  clean(d);
  puts("PASS abi (IDirect3D/2/3 refused: E_NOINTERFACE; DDSCL_NORMAL | DDSCL_FULLSCREEN is the normal level)");
}
static void state(const char *path) {
  FILE *recording = fopen(path, "rb");
  assert(recording);
  uint8_t wire[88];
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  assert(SETMODE(d, 640, 480, 8) == 0);
  DD *p = primary(d, 2);
  DWORD caps = DDSCAPS_BACKBUFFER;
  DD *back = 0;
  assert(ATTACHED(p, &caps, &back) == 0);
  DDDESC2 lock = {0};
  lock.old.size = sizeof(lock);
  RECT r = {2, 3, 11, 8};
  assert(LOCK(back, &r, &lock.old, DDLOCK_WAIT) == 0);
  assert(lock.old.pitch == 640 && lock.old.width == 9 && lock.old.height == 5);
  void *locked_bits = lock.old.pixels;
  assert(locked_bits);
  /* fx-t31-ddraw: a failed lock returns lpSurface NULL (Wine surface_lock),
   * not the previous lock's pointer; an invalid rectangle likewise. */
  assert(LOCK(back, 0, &lock.old, DDLOCK_WAIT) == DDERR_SURFACEBUSY);
  assert(!lock.old.pixels);
  assert(FLIP(p, 0, DDFLIP_WAIT) == DDERR_SURFACEBUSY);
  assert(host_play_frames==frame_count);
  assert(BLT(back, 0, 0, 0, 0, 0) == DDERR_INVALIDPARAMS);
  memset(locked_bits, 0x19, 9);
  assert(UNLOCK(back, &r) == 0);
  assert(UNLOCK(back, 0) == DDERR_NOTLOCKED);
  {
    DDDESC2 bad = {0};
    bad.old.size = sizeof(bad);
    bad.old.pixels = locked_bits;
    RECT outside = {600, 400, 700, 500};
    assert(LOCK(back, &outside, &bad.old, DDLOCK_WAIT) == DDERR_INVALIDRECT && !bad.old.pixels);
  }
  assert(FLIP(p, 0, DDFLIP_WAIT) == 0);
  assert(FLIP(p, 0, DDFLIP_DONOTWAIT) == DDERR_WASSTILLDRAWING);
  assert(host_play_frames==frame_count);
  struct dd_surface *s = back->owner;
  s->busy = 1;
  assert(LOCK(back, 0, &lock.old, DDLOCK_DONOTWAIT) == DDERR_WASSTILLDRAWING);
  s->busy = 0;
  HDC dc = 0;
  assert(METHOD(p, 17, DDRESULT (*)(DD *, HDC *))(p, &dc) == 0);
  assert(LOCK(p, 0, &lock.old, DDLOCK_WAIT) == DDERR_SURFACEBUSY);
  assert(SetPixel(dc, 4, 5, RGB(255, 255, 255)) != CLR_INVALID);
  DWORD before = frame_count;
  now += DD_SLOT_NS;
  assert(METHOD(p, 26, DDRESULT (*)(DD *, HDC))(p, dc) == 0);
  assert(frame_count == before + 1);
  DD *sys = surface(d, 13, 9, 8, DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN),
     *video =
         surface(d, 13, 9, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
  ((struct dd_surface *)sys->owner)->dib.bits[0] = 73;
  ((struct dd_surface *)video->owner)->dib.bits[0] = 92;
  for (unsigned i = 0; i < 10; i++) {
    DWORD bytes = dd_bytes;
    long allocations = host_allocations;
    assert(fread(wire, 1, 88, recording) == 88 &&
           host_replay(wire, 88, &current));
    assert(LOST(p) == DDERR_SURFACELOST && LOST(back) == DDERR_SURFACELOST &&
           LOST(video) == DDERR_SURFACELOST && LOST(sys) == 0);
    assert(RESTORE(p) == DDERR_NOEXCLUSIVEMODE);
    assert(fread(wire, 1, 88, recording) == 88 &&
           host_replay(wire, 88, &current));
    assert(LOST(p) == DDERR_SURFACELOST);
    assert(RESTORE(p) == 0 && RESTORE(video) == 0);
    assert(LOST(back) == 0 &&
           ((struct dd_surface *)sys->owner)->dib.bits[0] == 73 &&
           ((struct dd_surface *)video->owner)->dib.bits[0] == 0);
    assert(dd_bytes == bytes && host_allocations == allocations);
  }
  DWORD before_unlock = frame_count;
  lock.old.size = sizeof(lock);
  assert(LOCK(p, 0, &lock.old, DDLOCK_WAIT) == 0);
  ((uint8_t *)lock.old.pixels)[0] = 37;
  assert(UNLOCK(p, 0) == 0);
  now += DD_SLOT_NS;
  w32_ddraw_tick();
  assert(frame_count > before_unlock);
  current.width = 800;
  current.token++;
  current.generation++;
  assert(LOST(p) == DDERR_SURFACELOST && RESTORE(p) == DDERR_WRONGMODE);
  current.width = 640;
  current.token++;
  current.generation++;
  assert(RESTORE(p) == 0);
  fclose(recording);
  RELEASE(sys);
  RELEASE(video);
  RELEASE(back);
  RELEASE(p);
  clean(d);
  puts("PASS state ten Alt+Tabs");
  assert(host_play_frames==frame_count);
}
static void palettes(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 &&
         SETMODE(d, 320, 200, 8) == 0);
  DD *p = primary(d, 0), *pal = 0;
  PALETTEENTRY entries[256];
  for (unsigned i = 0; i < 256; i++)
    entries[i] = (PALETTEENTRY){i, 255 - i, i ^ 73, 0};
  assert(METHOD(d, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
             d, DDPCAPS_8BIT | DDPCAPS_ALLOW256, entries, &pal, 0) == 0);
  assert(SETPAL(p, pal) == 0 && palette_count == 1);
  now += DD_SLOT_NS;
  DWORD frames = frame_count;
  entries[19] = (PALETTEENTRY){123, 45, 67, 0};
  assert(
      METHOD(pal, 6, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, PALETTEENTRY *))(
          pal, 0, 19, 1, entries + 19) == 0);
  assert(palette_count == 2 && frame_count == frames + 1);
  assert(((struct dd_surface *)p->owner)->dib.colors[19] == 0x7b2d43);
  assert(
      METHOD(pal, 6, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, PALETTEENTRY *))(
          pal, 0, 255, 2, entries) == DDERR_INVALIDPARAMS);
  RELEASE(pal);
  RELEASE(p);
  clean(d);
  puts("PASS palettes");
}
/* fx-ddraw8b: SetEntries reaches the hardware once per frame slot. A burst
 * inside one slot (a per-entry fade, or several full updates) is merged into
 * one load of the union of the changed entries, from the current colours,
 * at the next slot (pacing tick or the next present). Cost model of a fade:
 * kernel palette calls and DAC entries before (one call per SetEntries) and
 * after (one per frame). */
static void palette_batching(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 &&
         SETMODE(d, 640, 480, 8) == 0);
  DD *p = primary(d, 0), *pal = 0;
  PALETTEENTRY entries[256];
  for (unsigned i = 0; i < 256; i++)
    entries[i] = (PALETTEENTRY){i, 255 - i, i ^ 73, 0};
  assert(METHOD(d, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
             d, DDPCAPS_8BIT | DDPCAPS_ALLOW256, entries, &pal, 0) == 0);
  DWORD initial = palette_count;
  assert(SETPAL(p, pal) == 0 && palette_count == initial + 1);
  DDRESULT (*set)(DD *, DWORD, DWORD, DWORD, PALETTEENTRY *) =
      METHOD(pal, 6, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, PALETTEENTRY *));
  indexed_capture = 1;
  /* 1. A burst inside the slot: nothing loads until the slot is due. */
  DWORD calls = palette_count, frames = frame_count;
  for (unsigned i = 40; i < 60; i++) {
    entries[i] = (PALETTEENTRY){(uint8_t)(i * 3), 7, (uint8_t)i, 0};
    assert(set(pal, 0, i, 1, entries + i) == 0);
  }
  entries[50] = (PALETTEENTRY){1, 2, 3, 0}; /* a later change of one entry wins */
  assert(set(pal, 0, 50, 1, entries + 50) == 0);
  assert(palette_count == calls && frame_count == frames);
  now += DD_SLOT_NS;
  w32_ddraw_tick();
  assert(palette_count == calls + 1 && palette_last_first == 40 && palette_last_count == 20);
  assert(frame_count == frames + 1);
  for (unsigned i = 40; i < 60; i++)
    assert(indexed_palette[i] == (((DWORD)entries[i].peRed << 16) | ((DWORD)entries[i].peGreen << 8) | entries[i].peBlue));
  w32_ddraw_tick(); /* nothing pending: no second load */
  assert(palette_count == calls + 1);
  /* 2. Fade model: 32 steps, each one SetEntries per entry (256 calls) in
   * one frame slot, as a per-entry fade loop does. */
  calls = palette_count;
  DWORD entries_before = palette_entries, setentries = 0;
  for (unsigned step = 0; step < 32; step++) {
    for (unsigned i = 0; i < 256; i++) {
      entries[i].peRed = (uint8_t)((i * (31 - step)) / 31);
      assert(set(pal, 0, i, 1, entries + i) == 0);
      setentries++;
    }
    now += DD_SLOT_NS;
    w32_ddraw_tick();
  }
  DWORD loads = palette_count - calls, dac_entries = palette_entries - entries_before;
  for (unsigned i = 0; i < 256; i++)
    assert((indexed_palette[i] >> 16) == entries[i].peRed);
  /* Before fx-ddraw8b every SetEntries was one kernel palette call. */
  printf("COST fx-ddraw8b fade 32 steps x 256 per-entry SetEntries: palette_calls before=%u after=%u "
         "dac_entries before=%u after=%u\n", setentries, loads, setentries, dac_entries);
  assert(loads <= 33 && dac_entries <= 33 * 256);
  /* 3. One full SetEntries per step (the common fade): unchanged, one load
   * per step. */
  calls = palette_count;
  for (unsigned step = 0; step < 8; step++) {
    for (unsigned i = 0; i < 256; i++) entries[i].peGreen = (uint8_t)(step * 30);
    assert(set(pal, 0, 0, 256, entries) == 0);
    now += DD_SLOT_NS;
    w32_ddraw_tick();
  }
  assert(palette_count - calls == 8 && palette_last_first == 0 && palette_last_count == 256);
  indexed_capture = 0;
  RELEASE(pal);
  RELEASE(p);
  clean(d);
  puts("PASS fx-ddraw8b SetEntries batched per frame slot (union of changed entries, latest colours, one load per frame)");
}
static void memory_test(void) {
  budget = 4096;
  DD *d = device();
  DD *surfaces[4];
  for (unsigned i = 0; i < 4; i++)
    surfaces[i] =
        surface(d, 32, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
  DDDESC2 desc = {0};
  desc.old = (DDDESC){.size = sizeof(desc),
                      .flags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT,
                      .width = 1,
                      .height = 1,
                      .caps = DDSCAPS_OFFSCREENPLAIN};
  DD *out = (void *)1;
  assert(CREATE(d, &desc.old, &out) == DDERR_OUTOFVIDEOMEMORY && out == 0);
  RELEASE(surfaces[0]);
  surfaces[0] = surface(d, 32, 32, 8, DDSCAPS_OFFSCREENPLAIN);
  for (unsigned i = 0; i < 4; i++)
    RELEASE(surfaces[i]);
  for (long fail = 0; fail < 8; fail++) {
    long n = host_allocations;
    host_fail_after = fail;
    out = 0;
    DDRESULT r = CREATE(d, &desc.old, &out);
    host_fail_after = -1;
    if (!r)
      RELEASE(out);
    assert(host_allocations == n);
  }
  clean(d);
  budget = 4 * 1024 * 1024;
  puts("PASS memory");
}
static void windowed(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_NORMAL) == 0);
  DD *p = primary(d, 0), *clipper = 0;
  DDFX fill = {.size = sizeof(fill), .fill = 0x345678};
  assert(BLT(p, 0, 0, 0, DDBLT_COLORFILL, &fill) == DDERR_NOCLIPLIST);
  assert(DirectDrawCreateClipper(0, &clipper, 0) == 0);
  assert(METHOD(clipper, 8, DDRESULT (*)(DD *, DWORD, uintptr_t))(clipper, 0,
                                                                  1) == 0);
  assert(METHOD(p, 28, DDRESULT (*)(DD *, DD *))(p, clipper) == 0);
  assert(BLT(p, 0, 0, 0, DDBLT_COLORFILL, &fill) == 0 && window_count == 1);
  struct dd_surface *surface = p->owner;
  assert(w32_dib_raw(&surface->dib, 3, 2) == 0x345678 &&
         w32_dib_raw(&surface->dib, 9, 2) == 0);
  DWORD bytes = 0;
  assert(METHOD(clipper, 3, DDRESULT (*)(DD *, RECT *, RGNDATA *, DWORD *))(
             clipper, 0, 0, &bytes) == 0 &&
         bytes == 64);
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 &&
         SETMODE(d, 640, 480, 32) == 0);
  DD *gamma_control = 0;
  assert(Q(p, &dd_gamma_iid, &gamma_control) == 0);
  DDGAMMA gamma_ramp = {0};
  assert(METHOD(gamma_control, 4, DDRESULT (*)(DD *, DWORD, const DDGAMMA *))(
             gamma_control, 0, &gamma_ramp) == 0 &&
         gamma_count == 1);
  RELEASE(gamma_control);
  RELEASE(clipper);
  RELEASE(p);
  clean(d);
  puts("PASS windowed clipping gamma");
}
static DWORD mode_count;
static unsigned native_count,native_depths;
/* fx-hlplay round 5: the 16-bit masks each enumerated size reports. */
struct mask16 { DWORD width, height, red, green, blue; };
static struct mask16 masks16[64];
static unsigned masks16_count;
static DDRESULT mode_callback(DDDESC *desc, void *opaque) {
  (void)opaque;
  if (desc->pixel.bits==16 && masks16_count<64)
    masks16[masks16_count++]=(struct mask16){desc->width,desc->height,desc->pixel.red,desc->pixel.green,desc->pixel.blue};
  assert(desc->refresh == 60);
  assert(desc->pixel.bits == 8 || desc->pixel.bits == 16 ||
         desc->pixel.bits == 32);
  mode_count++;
  if (desc->width==1366 && desc->height==768) {
    native_count++;
    native_depths|=desc->pixel.bits==8 ? 1u : desc->pixel.bits==16 ? 2u : 4u;
  }
  return 1;
}
static DDRESULT surface_callback(DD *surface, DDDESC *desc, void *opaque) {
  DWORD *count = opaque;
  assert(desc->width);
  (*count)++;
  RELEASE(surface);
  return 1;
}
static void edid_modes(void) {
  for (edid_inventory=1;edid_inventory<=2;edid_inventory++) {
    DD *d=device();native_count=native_depths=mode_count=0;
    assert(COOP(d,1,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN)==0);
    assert(METHOD(d,8,DDRESULT (*)(DD *,DWORD,const DDDESC *,void *,DDRESULT (*)(DDDESC *,void *)))(
        d,0,0,0,mode_callback)==0);
    assert(native_count==3 && native_depths==7);
    assert(SETMODE(d,1366,768,8)==0);
    assert(SETMODE(d,1366,768,16)==0);
    assert(SETMODE(d,1366,768,32)==0);
    clean(d);
  }
  edid_inventory=0;
  puts("PASS fx-edid DirectDraw: 128 physical records, native size once per 8/16/32-bit format, indexed-only desktop and mode changes");
  /* fx-hlplay round 5: per-mode masks. A 16-bit size whose lease lands on
   * the 1:5:5:5 mode (640x480 exact, 320x240 at scale 2) reports 7C00h/
   * 3E0h/1Fh; one on the 5:6:5 mode (800x600, 400x300) or on the 32-bit
   * mode (1024x768) reports F800h/7E0h/1Fh; a banked mode is never leased. */
  edid_inventory=3;
  {
    DD *d=device();masks16_count=0;mode_count=0;
    assert(COOP(d,1,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN)==0);
    assert(METHOD(d,8,DDRESULT (*)(DD *,DWORD,const DDDESC *,void *,DDRESULT (*)(DDDESC *,void *)))(
        d,0,0,0,mode_callback)==0);
    static const DWORD want[][3]={{640,480,1},{320,240,1},{800,600,0},{400,300,0},{1024,768,0},{512,384,0}};
    for (unsigned k=0;k<6;k++) {
      unsigned found=0;
      for (unsigned i=0;i<masks16_count;i++) if (masks16[i].width==want[k][0] && masks16[i].height==want[k][1]) {
        found++;
        if (want[k][2]) assert(masks16[i].red==0x7c00 && masks16[i].green==0x3e0 && masks16[i].blue==0x1f);
        else assert(masks16[i].red==0xf800 && masks16[i].green==0x7e0 && masks16[i].blue==0x1f);
      }
      assert(found==1);
    }
    clean(d);
  }
  edid_inventory=0;
  /* The ranker equals the desktop's chooser on random inventories. */
  uint32_t seed=12345;
  for (unsigned round=0;round<2000;round++) {
    struct dd_display dp={0};
    struct ciuki_display_info info={.mode_count=0};
    static const DWORD sizes[][2]={{320,200},{320,240},{640,400},{640,480},{800,600},{960,720},{1024,768},{1280,960}};
    static const DWORD depths[]={8,15,16,24,32};
    unsigned count=1+(seed>>5)%12;
    for (unsigned i=0;i<count;i++) {
      seed=seed*1103515245u+12345u; DWORD wh=(seed>>8)%8, b=depths[(seed>>12)%5];
      seed=seed*1103515245u+12345u; uint8_t flags=(uint8_t)((seed>>9)%4); uint16_t pitch=(uint16_t)(sizes[wh][0]*((b+7)/8)-((seed>>14)%7==0));
      dp.modes[i]=(struct dd_mode){sizes[wh][0],sizes[wh][1],b}; dp.layout[i]=(struct dd_mode_layout){pitch,flags,0};
      info.modes[i]=(struct ciuki_display_mode){(uint16_t)(0x100+i),(uint16_t)sizes[wh][0],(uint16_t)sizes[wh][1],
                                                (uint16_t)b,pitch,flags,0};
    }
    dp.count=count; info.mode_count=count;
    for (unsigned k=0;k<8;k++) {
      struct ciuki_present_surface src={.width=sizes[k][0],.height=sizes[k][1],.format=CIUKI_PRESENT_RGB565};
      int index=ciuki_present_choose_mode(&info,&src);
      BOOL desktop=index>=0 && info.modes[index].bpp==16 && (info.modes[index].linear&CIUKI_DISPLAY_MODE_X1R5G5B5);
      assert(dd_lease_mode_555(&dp,sizes[k][0],sizes[k][1])==desktop);
    }
  }
  puts("PASS fx-hlplay DirectDraw mode list: per-mode 16-bit masks (5:5:5 where the lease lands on a 1:5:5:5 mode), ranker equal to ciuki_present_choose_mode on 2000 inventories");
}
static void failed_mode(void) {
  DD *d=device();
  assert(!COOP(d,1,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN)&&!SETMODE(d,640,480,16));
  DD *p=primary(d,0);
  assert(!((struct dd_surface *)p->owner)->lost);
  DWORD before=frame_count;mode_refused=1;
  assert(SETMODE(d,320,200,8)==DDERR_UNSUPPORTED);
  /* Inspect before another surface method polls: SetDisplayMode itself
   * must reconcile the revoked old tuple on its failure path. */
  assert(((struct dd_surface *)p->owner)->lost&&!((struct dd_device *)d->owner)->lease.active);
  DDDESC2 desc={.old={.size=sizeof(desc)}};
  assert(LOCK(p,0,&desc.old,DDLOCK_WAIT)==DDERR_SURFACELOST&&frame_count==before);
  mode_refused=0;
  assert(!SETMODE(d,640,480,16)&&!RESTORE(p)&&!LOST(p));
  RELEASE(p);clean(d);
  puts("PASS fx-hlmode DirectDraw failed replacement: old primary lost before next call, stale Lock refused, new mode and Restore recover");
}
/* fx-wormsrun: Team17's DirectX2D.dll (Worms Armageddon 3.0, link date
 * 1999-04-20), replayed call for call from its disassembly on IDirectDraw2:
 * _reDisplayOpenVideo(640, 480, 8, 3, 0) at 10001250h (SetCooperativeLevel
 * EXCLUSIVE|FULLSCREEN twice, SetDisplayMode, a PRIMARYSURFACE|FLIP|COMPLEX|
 * 3DDEVICE chain with two back buffers, GetAttachedSurface(BACKBUFFER), two
 * 8-bit palettes on primary and back buffer, Flip(WAIT)); _reDisplayCloseVideo
 * at 10001740h (RestoreDisplayMode, Release of the primary only, the
 * GetAttachedSurface reference and the palettes never released);
 * _reBitmapCreate(.., 10000h, 11h) at 10002480h (8-bit palettised
 * OFFSCREENPLAIN, no memory caps); _reBitmapGetWritePtr at 100023B0h
 * (Lock(NULL, WAIT), DDERR_SURFACELOST -> Restore -> Lock) and
 * _reBitmapBlitToLFB's BltFast at 10002A5Eh. wa.exe ignores OpenVideo's
 * result (call sites 483CDDh, 483DBBh, 484033h) and reopens the display on
 * the same object after every CloseVideo (game end 48AA7Fh, minimise
 * 483D86h). */
struct dx2d {
  DD *dd, *primary, *back, *palette[2];
};
static DDRESULT dx2d_open(struct dx2d *x, uintptr_t owner) {
  DDRESULT r = COOP(x->dd, owner, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
  if (r)
    return r;
  assert(COOP(x->dd, owner, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  r = METHOD(x->dd, 21, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, DWORD, DWORD))(
      x->dd, 640, 480, 8, 0, 0);
  if (r)
    return r;
  DDDESC desc = {.size = sizeof(desc),
                 .flags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT,
                 .backbuffers = 2,
                 .caps = DDSCAPS_3DDEVICE | DDSCAPS_PRIMARYSURFACE |
                         DDSCAPS_FLIP | DDSCAPS_COMPLEX};
  assert(desc.caps == 0x2218);
  if ((r = CREATE(x->dd, &desc, &x->primary)))
    return r;
  DWORD caps = DDSCAPS_BACKBUFFER;
  if ((r = ATTACHED(x->primary, &caps, &x->back)))
    return r;
  PALETTEENTRY zero[256], rgb332[256];
  memset(zero, 0, sizeof(zero));
  for (unsigned i = 0; i < 256; i++)
    rgb332[i] = (PALETTEENTRY){(uint8_t)((i >> 5 & 7) * 255 / 7),
                               (uint8_t)((i >> 2 & 7) * 255 / 7),
                               (uint8_t)((i & 3) * 255 / 3), 0x40};
  for (unsigned i = 0; i < 2; i++)
    if ((r = METHOD(x->dd, 5,
                    DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
             x->dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, i ? rgb332 : zero,
             &x->palette[i], 0)))
      return r;
  if ((r = SETPAL(x->primary, x->palette[0])) ||
      (r = SETPAL(x->back, x->palette[0])))
    return r;
  return FLIP(x->primary, 0, DDFLIP_WAIT);
}
static void dx2d_close(struct dx2d *x) {
  assert(METHOD(x->dd, 19, DDRESULT (*)(DD *))(x->dd) == 0);
  RELEASE(x->primary);
  x->primary = 0;
}
static DDRESULT dx2d_bitmap(DD *dd, DWORD w, DWORD h, DD **out) {
  DDDESC desc = {.size = sizeof(desc),
                 .flags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PIXELFORMAT,
                 .width = w,
                 .height = h,
                 .caps = DDSCAPS_OFFSCREENPLAIN,
                 .pixel = {32, DDPF_RGB | DDPF_PALETTEINDEXED8, 0, 8, 0, 0, 0, 0}};
  return CREATE(dd, &desc, out);
}
static uint8_t *dx2d_lock(DD *s, LONG *pitch) {
  DDDESC desc = {.size = sizeof(desc)};
  DDRESULT r = LOCK(s, 0, &desc, DDLOCK_WAIT);
  if (r == DDERR_SURFACELOST) {
    if (RESTORE(s))
      return 0;
    desc = (DDDESC){.size = sizeof(desc)};
    r = LOCK(s, 0, &desc, DDLOCK_WAIT);
  }
  if (r)
    return 0;
  *pitch = desc.pitch;
  return desc.pixels;
}
#define BLTFAST(o, x, y, s, r, f)                                              \
  METHOD(o, 7, DDRESULT (*)(DD *, DWORD, DWORD, DD *, const RECT *, DWORD))(   \
      o, x, y, s, r, f)
static void team17(void) {
  DD *first = 0, *dd = 0;
  assert(DirectDrawCreate(0, &first, 0) == 0 && Q(first, &dd_iids[1], &dd) == 0);
  RELEASE(first);
  struct dx2d x = {.dd = dd};
  /* wa.exe 409000h/4091A0h: a 480x100 bitmap and ten 4..40 square glyph
   * bitmaps exist before the display opens. */
  DD *banner = 0, *glyph[10];
  assert(dx2d_bitmap(dd, 480, 100, &banner) == 0);
  for (unsigned i = 0; i < 10; i++)
    assert(dx2d_bitmap(dd, (i + 1) * 4, (i + 1) * 4, &glyph[i]) == 0);
  LONG pitch = 0;
  uint8_t *bits = dx2d_lock(banner, &pitch);
  assert(bits && pitch == 480);
  assert(UNLOCK(banner, 0) == 0);
  DWORD token = current.token, idle_bytes = dd_bytes;
  DD *stale = 0;
  for (unsigned cycle = 0; cycle < 12; cycle++) {
    /* Before fx-wormsrun the 3DDEVICE chain failed with DDERR_INVALIDCAPS,
     * OpenVideo closed the display again, and wa.exe dereferenced a NULL
     * reBitmap (crash DirectX2D.dll+23C7h, T23 upd12h). */
    assert(dx2d_open(&x, 1) == 0);
    assert(current.active && current.token == token + cycle + 1 &&
           current.width == 640 && current.height == 480 && current.bpp == 8);
    struct dd_surface *front = x.primary->owner;
    assert(front->count == 2 && (front->caps & DDSCAPS_3DDEVICE) &&
           (front->attached[0]->caps & DDSCAPS_3DDEVICE) &&
           x.back->owner == front->attached[0]);
    /* The mode change lost the video-memory bitmaps; DX2D relocks them. */
    assert(LOST(banner) == DDERR_SURFACELOST);
    bits = dx2d_lock(banner, &pitch);
    assert(bits && pitch == 480);
    memset(bits, (int)(0x20 + cycle), 480 * 100);
    assert(UNLOCK(banner, 0) == 0);
    RECT whole = {0, 0, 480, 100};
    assert(BLTFAST(x.back, 80, 190, banner, &whole, DDBLTFAST_WAIT) == 0);
    DWORD frames = frame_count;
    now += DD_SLOT_NS;
    assert(FLIP(x.primary, 0, DDFLIP_WAIT) == 0 && frame_count == frames + 1);
    struct dd_surface *front_now = x.primary->owner;
    assert(front_now->dib.bits[190 * 640 + 80] == 0x20 + cycle);
    DWORD open_bytes = dd_bytes;
    stale = x.back;
    dx2d_close(&x);
    assert(!current.active);
    /* The chain's storage went back to the budget with its root although
     * DX2D still holds the back buffer (Wine ddraw_surface_cleanup). */
    assert(dd_bytes == open_bytes - 3u * 640 * 480 && dd_bytes == idle_bytes);
    struct dd_surface *shell = stale->owner;
    assert(shell->orphan && shell->lost && !shell->dib.bits);
    DDDESC probe = {.size = sizeof(probe)};
    assert(LOCK(stale, 0, &probe, DDLOCK_WAIT) == DDERR_SURFACELOST &&
           !probe.pixels);
    assert(LOST(stale) == DDERR_SURFACELOST &&
           RESTORE(stale) == DDERR_IMPLICITLYCREATED &&
           BLTFAST(stale, 0, 0, banner, &whole, DDBLTFAST_WAIT) ==
               DDERR_SURFACELOST &&
           BLTFAST(banner, 0, 0, stale, &whole, DDBLTFAST_WAIT) ==
               DDERR_SURFACELOST);
    /* Between CloseVideo and the next OpenVideo the exclusive owner relocks
     * its bitmaps (Wine: RestoreDisplayMode -> NOT_RESTORED -> OK). */
    bits = dx2d_lock(glyph[cycle % 10], &pitch);
    assert(bits && pitch == (LONG)(((cycle % 10 + 1) * 4 + 3) & ~3u));
    assert(UNLOCK(glyph[cycle % 10], 0) == 0);
    if (cycle == 11)
      RELEASE(stale); /* a well-behaved owner may still release it */
  }
  /* A lease revoked under a set mode (Alt+Tab) still refuses Restore. */
  assert(dx2d_open(&x, 1) == 0);
  current.active = 0;
  assert(LOST(banner) == DDERR_SURFACELOST &&
         RESTORE(banner) == DDERR_NOEXCLUSIVEMODE &&
         RESTORE(x.primary) == DDERR_NOEXCLUSIVEMODE);
  /* Process exit reclaims the eleven orphaned shells and the leaked
   * palettes while their device is alive (clean asserts zero bytes). */
  RELEASE(banner);
  for (unsigned i = 0; i < 10; i++)
    RELEASE(glyph[i]);
  clean(dd);
  puts("PASS fx-wormsrun Team17 DirectX2D: 3DDEVICE flip chain, twelve "
       "close/reopen lease cycles, orphaned back buffers return their storage, "
       "bitmaps relock between CloseVideo and OpenVideo");
}
/* fx-wormsrun class: DDSCAPS_3DDEVICE is a creation hint, never a refusal
 * and never advertised; Direct3D, textures and Z-buffers stay refused. */
static void caps_class(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_NORMAL) == 0);
  DD *s = surface(d, 16, 16, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE);
  RELEASE(s);
  s = surface(d, 16, 16, 32, DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY);
  struct dd_surface *target = s->owner;
  assert(target->caps & DDSCAPS_3DDEVICE);
  DDDESC2 desc = {0};
  desc.old = (DDDESC){.size = sizeof(desc),
                      .flags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT,
                      .width = 8,
                      .height = 8};
  DD *refused = (DD *)1;
  const DWORD bad[] = {DDSCAPS_SYSTEMMEMORY,
      DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY};
  for (unsigned i = 0; i < 2; i++) {
    desc.old.caps = bad[i];
    assert(CREATE(d, &desc.old, &refused) == DDERR_INVALIDCAPS && !refused);
  }
  desc.old.caps = DDSCAPS_ZBUFFER;
  assert(CREATE(d,&desc.old,&refused) == DDERR_INVALIDPIXELFORMAT && !refused);
  for (unsigned i = 0; i < 2; i++) {
    desc.old.caps = DDSCAPS_TEXTURE | (i ? DDSCAPS_3DDEVICE : DDSCAPS_OFFSCREENPLAIN);
    assert(CREATE(d,&desc.old,&refused) == 0 && refused); RELEASE(refused);
  }
  static const DDGUID d3d_texture = {
      0x2cdcd9e0, 0x25a0, 0x11cf, {0xa3, 0x1a, 0x00, 0xaa, 0x00, 0xb9, 0x33, 0x56}};
  DD *view = (DD *)1;
  assert(Q(s, &d3d_texture, &view) == (DDRESULT)0x80004002u && !view);
  uint8_t caps[380];
  w32_put32(caps, sizeof(caps));
  assert(METHOD(d, 11, DDRESULT (*)(DD *, void *, void *))(d, caps, 0) == 0);
  assert(!(w32_u32(caps + 33 * 4) & DDSCAPS_3DDEVICE) &&
         !(w32_u32(caps + 91 * 4) & DDSCAPS_3DDEVICE));
  /* An explicit system-memory 3D target survives a mode change, as an
   * OFFSCREENPLAIN system-memory surface does (Wine can_be_lost). */
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 &&
         SETMODE(d, 640, 480, 16) == 0 && LOST(s) == 0);
  /* A primary of the exclusive owner without a lease is still refused. */
  assert(METHOD(d, 19, DDRESULT (*)(DD *))(d) == 0);
  DDDESC2 pdesc = {0};
  pdesc.old = (DDDESC){.size = sizeof(pdesc), .flags = DDSD_CAPS,
                       .caps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_3DDEVICE};
  refused = (DD *)1;
  assert(CREATE(d, &pdesc.old, &refused) == DDERR_NOEXCLUSIVEMODE && !refused);
  RELEASE(s);
  clean(d);
  puts("PASS fx-wormsrun 3DDEVICE caps class");
}
/* fx-d3dsav round 2 (lead decision 2): the Direct3D object without a HAL
 * that Wine's DirectDraw switches on when the GL provider refuses WineD3D. */
void API w32_ddraw_direct3d_no_hal(BOOL);
static unsigned no_hal_devices;
static DDRESULT API no_hal_enum(void *guid, char *desc, char *name, void *d1, void *d2, void *ctx) {
  (void)guid; (void)desc; (void)name; (void)d1; (void)d2; (void)ctx;
  no_hal_devices++;
  return 1;
}
static void direct3d_no_hal(void) {
  DD *d = device();
  DD *legacy_first = 0, *legacy = 0;
  assert(DirectDrawCreate(0, &legacy_first, 0) == 0);
  assert(Q(legacy_first, &dd_iids[3], &legacy) == 0);
  RELEASE(legacy_first);
  assert(COOP(d, 1, DDSCL_NORMAL) == 0);
  DD *d3d = (DD *)1;
  /* A DirectDraw-only process: Direct3D stays refused (fx-wormsrun). */
  assert(Q(d, &dd_direct3d_iids[3], &d3d) == 0 && RELEASE(d3d));
  w32_ddraw_direct3d_no_hal(1);
  struct dd_object *o = d->owner;
  DWORD refs = o->refs;
  for (unsigned i = 0; i < 4; i++) {
    DD *root = i == 3 ? d : legacy;
    struct dd_object *owner = root->owner;
    DWORD root_refs = owner->refs;
    DD *v = 0;
    assert(Q(root, &dd_direct3d_iids[i], &v) == 0 && v == &owner->interfaces[7 + i] &&
           owner->refs == root_refs + 1);
    /* The factory family survives QI to another DD generation. */
    DD *back = 0, *other = 0;
    unsigned next = i == 3 ? 3 : (i + 1) % 3;
    assert(Q(v, &dd_iids[3], &back) == 0 && back == root);
    assert(Q(v, &dd_direct3d_iids[next], &other) == 0 && other == &owner->interfaces[7 + next]);
    assert(RELEASE(other) && RELEASE(back) && RELEASE(v) == root_refs);
  }
  DD *d7 = 0, *d3 = 0, *d1 = 0;
  assert(Q(d, &dd_direct3d_iids[3], &d7) == 0 && Q(legacy, &dd_direct3d_iids[2], &d3) == 0 &&
         Q(legacy, &dd_direct3d_iids[0], &d1) == 0);
  static const DDGUID hal = {0x84e63de0, 0x46aa, 0x11cf, {0x81, 0x6f, 0x00, 0x00, 0xc0, 0x20, 0x15, 0x6e}};
  no_hal_devices = 0;
  assert(METHOD(d7, 3, DDRESULT (*)(DD *, void *, void *))(d7, (void *)no_hal_enum, 0) == 0 && !no_hal_devices);
  assert(METHOD(d3, 3, DDRESULT (*)(DD *, void *, void *))(d3, (void *)no_hal_enum, 0) == 0 && !no_hal_devices);
  assert(METHOD(d7, 3, DDRESULT (*)(DD *, void *, void *))(d7, 0, 0) == DDERR_INVALIDPARAMS);
  DD *target = surface(d, 16, 16, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY);
  void *device7 = (void *)1, *device3 = (void *)1;
  assert(METHOD(d7, 4, DDRESULT (*)(DD *, const DDGUID *, DD *, void **))(d7, &hal, target, &device7) ==
             DDERR_OUTOFMEMORY && !device7);
  assert(METHOD(d3, 8, DDRESULT (*)(DD *, const DDGUID *, DD *, void **, void *))(d3, &hal, target, &device3, 0) ==
             DDERR_OUTOFMEMORY && !device3);
  DWORD search[8] = {sizeof(search)}, result[200] = {sizeof(result)};
  assert(METHOD(d3, 7, DDRESULT (*)(DD *, void *, void *))(d3, search, result) == DDERR_NOTFOUND);
  void *buffer = (void *)1; DWORD desc[4] = {16};
  assert(METHOD(d7, 5, DDRESULT (*)(DD *, void *, void **, DWORD))(d7, desc, &buffer, 0) == DDERR_OUTOFMEMORY &&
         !buffer);
  assert(METHOD(d7, 6, DDRESULT (*)(DD *, const DDGUID *, void *, void *))(d7, &hal, (void *)no_hal_enum, 0) == 0 &&
         !no_hal_devices);
  assert(METHOD(d7, 7, DDRESULT (*)(DD *))(d7) == 0);
  assert(METHOD(d1, 3, DDRESULT (*)(DD *, const DDGUID *))(d1, &hal) == DDERR(5));
  void *light = (void *)1;
  assert(METHOD(d1, 5, DDRESULT (*)(DD *, void **, void *))(d1, &light, 0) == DDERR_OUTOFMEMORY && !light);
  RELEASE(target);
  assert(RELEASE(d1) && RELEASE(d3) && RELEASE(d7) == refs);
  w32_ddraw_direct3d_no_hal(0);
  assert(Q(d, &dd_direct3d_iids[3], &d3d) == 0 && RELEASE(d3d));
  RELEASE(legacy);
  clean(d);
  puts("PASS fx-d3dsav Direct3D without a HAL: factory families, root identities, no device, "
       "CreateDevice DDERR_OUTOFMEMORY, FindDevice DDERR_NOTFOUND");
}
/* fx-d3dsav round 14 (lead decision 1 on round 13): a DirectDraw-first
 * program's GetCaps (before any QueryInterface(IID_IDirect3D*)) reports
 * DDCAPS2_CANRENDERWINDOWED exactly where opengl32's gl_caps_window says the
 * family renders windowed at the object's display depth (glcaps.c), as Wine's
 * DirectDraw does: the same hidden WS_OVERLAPPEDWINDOW capability window
 * (never visible), a double-buffered RGBA format of the display depth, the
 * private capability context made current and the caller's context restored;
 * every resource released; asked once per object, without the DirectDraw
 * lock; no GL provider, no capability context or a missing entry: clear. */
static struct {
  int library, loaded, frees, context_ok, answer, missing, registers, windows, destroyed, dcs, released;
  int deleted, probes, made, bits_seen, lock_checked;
  uintptr_t current_dc, current_rc;
  /* fx-d3dbeta (lead decision 2): opengl32's probe-cost entries. kernel: the
   * entries answer (else gl_caps_generation FALSE, as without a family);
   * generation: the display generation now; recorded: gl_caps_recorded_window
   * (-1: no record of this generation); bind: the capability bind's result
   * (0 ready, 1 refused final, 2 refused transient); kernel_probes and last:
   * gl_caps_probes; bump: the generation changes during the probe. */
  int kernel, recorded, bind, kernel_probes, last, bump, recorded_bits;
  DWORD generation;
} glq;
#define GLQ_WINDOW 0x99u
#define GLQ_DC 0x55u
#define GLQ_RC 0x77u
static intptr_t W32API glq_defproc(uintptr_t w, uint32_t m, uintptr_t p, intptr_t l) { (void)w; (void)m; (void)p; (void)l; return 0; }
static HGLRC W32API glq_caps_context(HDC dc) { assert(dc == GLQ_DC); return glq.context_ok ? GLQ_RC : 0; }
static void *glq_other_object(void *arg) {
  (void)arg; /* takes the DirectDraw lock: it must be free during the probe */
  DD *other = 0;
  assert(DirectDrawCreateEx(0, (void **)&other, &dd_iids[3], 0) == 0);
  RELEASE(other);
  return 0;
}
static BOOL W32API glq_caps_window(HDC dc) {
  assert(dc == GLQ_DC && glq.current_rc == GLQ_RC && glq.current_dc == GLQ_DC);
  glq.probes++;
  if (!glq.lock_checked) {
    glq.lock_checked = 1;
    pthread_t thread;
    assert(!pthread_create(&thread, 0, glq_other_object, 0) && !pthread_join(thread, 0));
  }
  return glq.answer && glq.bits_seen >= 24;
}
static BOOL W32API glq_make_current(HDC dc, HGLRC rc) {
  glq.made++;
  if (rc == GLQ_RC) { /* opengl32 binds the capability context: the probe */
    glq.kernel_probes++; glq.last = glq.bind;
    if (glq.bump) glq.generation++;
    if (glq.bind) return 0;
  }
  glq.current_dc = (uintptr_t)dc; glq.current_rc = rc; return 1;
}
static BOOL W32API glq_generation(DWORD *out) {
  if (!glq.kernel) return 0;
  *out = glq.generation; return 1;
}
static int W32API glq_recorded(DWORD bits) { glq.recorded_bits = (int)bits; return glq.kernel ? glq.recorded : -1; }
static DWORD W32API glq_probes(DWORD *last) { *last = (DWORD)glq.last; return (DWORD)glq.kernel_probes; }
static BOOL W32API glq_delete(HGLRC rc) { assert(rc == GLQ_RC && glq.current_rc != GLQ_RC); glq.deleted++; return 1; }
static HGLRC W32API glq_current_rc(void) { return (HGLRC)glq.current_rc; }
static HDC W32API glq_current_dc(void) { return (HDC)glq.current_dc; }
static uint16_t W32API glq_register(const void *wc) {
  struct { DWORD style; void *proc; int ce, we; uintptr_t inst, icon, cursor, brush; const char *menu, *name; } c;
  memcpy(&c, wc, sizeof(c));
  assert(c.proc == (void *)glq_defproc && !strcmp(c.name, "CiukiDDrawCaps"));
  return (uint16_t)++glq.registers;
}
static uintptr_t W32API glq_create(DWORD ex, const char *cls, const char *title, DWORD style, int x, int y, int w,
                                   int h, uintptr_t parent, uintptr_t menu, uintptr_t inst, void *param) {
  (void)title; (void)inst; (void)param;
  /* Wine's capability window: overlapped, never visible, the screen's size. */
  assert(!ex && !strcmp(cls, "CiukiDDrawCaps") && style == 0x00cf0000u && !x && !y && w == 800 && h == 600 &&
         !parent && !menu);
  glq.windows++;
  return GLQ_WINDOW;
}
static BOOL W32API glq_destroy(uintptr_t w) { assert(w == GLQ_WINDOW); glq.destroyed++; return 1; }
static uintptr_t W32API glq_get_dc(uintptr_t w) { assert(w == GLQ_WINDOW); glq.dcs++; return GLQ_DC; }
static int W32API glq_release_dc(uintptr_t w, uintptr_t dc) { assert(w == GLQ_WINDOW && dc == GLQ_DC); glq.released++; return 1; }
static int W32API glq_metrics(int i) { return i == 0 ? 800 : i == 1 ? 600 : 0; }
static int W32API glq_choose(HDC dc, const PIXELFORMATDESCRIPTOR *pfd) {
  assert(dc == GLQ_DC && pfd->nSize == sizeof(*pfd) && pfd->nVersion == 1 && pfd->iPixelType == PFD_TYPE_RGBA &&
         pfd->dwFlags == (PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_DRAW_TO_WINDOW));
  glq.bits_seen = pfd->cColorBits;
  return 3;
}
static int W32API glq_describe(HDC dc, int f, unsigned n, PIXELFORMATDESCRIPTOR *pfd) {
  assert(dc == GLQ_DC && f == 3 && n == sizeof(*pfd)); (void)pfd; return 3;
}
static BOOL W32API glq_set_format(HDC dc, int f, const PIXELFORMATDESCRIPTOR *pfd) {
  assert(dc == GLQ_DC && f == 3); (void)pfd; return 1;
}
static void *glq_proc(const char *module, const char *name) {
  static const struct { const char *module, *name; void *proc; } table[] = {
      {"opengl32.dll", "gl_caps_context", (void *)glq_caps_context},
      {"opengl32.dll", "gl_caps_window", (void *)glq_caps_window},
      {"opengl32.dll", "gl_caps_generation", (void *)glq_generation},
      {"opengl32.dll", "gl_caps_recorded_window", (void *)glq_recorded},
      {"opengl32.dll", "gl_caps_probes", (void *)glq_probes},
      {"opengl32.dll", "wglMakeCurrent", (void *)glq_make_current},
      {"opengl32.dll", "wglDeleteContext", (void *)glq_delete},
      {"opengl32.dll", "wglGetCurrentContext", (void *)glq_current_rc},
      {"opengl32.dll", "wglGetCurrentDC", (void *)glq_current_dc},
      {"user32.dll", "RegisterClassA", (void *)glq_register},
      {"user32.dll", "CreateWindowExA", (void *)glq_create},
      {"user32.dll", "DestroyWindow", (void *)glq_destroy},
      {"user32.dll", "GetDC", (void *)glq_get_dc},
      {"user32.dll", "ReleaseDC", (void *)glq_release_dc},
      {"user32.dll", "GetSystemMetrics", (void *)glq_metrics},
      {"user32.dll", "DefWindowProcA", (void *)glq_defproc},
      {"gdi32.dll", "ChoosePixelFormat", (void *)glq_choose},
      {"gdi32.dll", "DescribePixelFormat", (void *)glq_describe},
      {"gdi32.dll", "SetPixelFormat", (void *)glq_set_format}};
  if (glq.missing && !strcmp(name, "gl_caps_window"))
    return 0; /* an opengl32 without the entry */
  for (unsigned i = 0; i < sizeof(table) / sizeof(*table); i++)
    if (!strcmp(table[i].module, module) && !strcmp(table[i].name, name))
      return table[i].proc;
  abort();
}
static void *glq_load(const char *module, BOOL *loaded) {
  assert(!strcmp(module, "opengl32.dll"));
  *loaded = glq.loaded;
  return glq.library ? (void *)0x1234 : 0;
}
static BOOL W32API glq_free(void *module) { assert(module == (void *)0x1234); glq.frees++; return 1; }
static DWORD glq_caps2(DD *d) {
  DWORD hal[95] = {380}, hel[95] = {380};
  assert(METHOD(d, 11, DDRESULT (*)(DD *, void *, void *))(d, hal, hel) == 0);
  assert(hal[2] == hel[2]);
  return hal[2];
}
static DWORD glq_case(int library, int loaded, int context_ok, int answer, int missing, DWORD bits) {
  memset(&glq, 0, sizeof(glq));
  glq.library = library; glq.loaded = loaded; glq.context_ok = context_ok; glq.answer = answer;
  glq.missing = missing; glq.current_dc = 0x43; glq.current_rc = 0x42; /* the program's own context */
  glq.recorded = -1;
  display_bits_override = bits;
  DD *d = device();
  DWORD first = glq_caps2(d), again = glq_caps2(d);
  assert(first == again);
  /* Always NOPAGELOCKREQUIRED and PRIMARYGAMMA; CANRENDERWINDOWED asked. */
  assert((first & ~0x00080000u) == (0x00000800u | 0x00020000u));
  if (library && !missing) {
    /* One capability window per object, everything released, the program's
     * context current again, the probe made without the DirectDraw lock. */
    assert(glq.registers == 1 && glq.windows == 1 && glq.destroyed == 1 && glq.dcs == 1 && glq.released == 1);
    assert(glq.bits_seen == (int)bits);
    assert(glq.deleted == (context_ok ? 1 : 0) && glq.probes == (context_ok ? 1 : 0));
    assert(glq.lock_checked == (context_ok ? 1 : 0));
  } else
    assert(!glq.windows && !glq.probes);
  assert(glq.current_dc == 0x43 && glq.current_rc == 0x42);
  assert(glq.frees == (library && loaded ? 1 : 0));
  clean(d);
  display_bits_override = 0;
  printf("GLCAPS library=%d loaded=%d context=%d answer=%d missing=%d bits=%u caps2=%08x\n", library, loaded,
         context_ok, answer, missing, (unsigned)bits, (unsigned)first);
  return first & 0x00080000u;
}
static void window_caps(void) {
  void *(*proc)(const char *, const char *) = dd_gl_proc;
  void *(*load)(const char *, BOOL *) = dd_gl_load;
  BOOL(W32API *unload)(void *) = dd_gl_free;
  dd_gl_proc = glq_proc; dd_gl_load = glq_load; dd_gl_free = glq_free;
  assert(glq_case(1, 0, 1, 1, 0, 32));   /* a family presenting windows, 32 bpp */
  assert(glq_case(1, 1, 1, 1, 0, 32));   /* opengl32 loaded for the question, unloaded after */
  assert(!glq_case(1, 0, 1, 1, 0, 16));  /* the same family on a 16 bpp screen */
  assert(!glq_case(1, 0, 1, 0, 0, 32));  /* a family without window presents */
  assert(!glq_case(1, 1, 0, 1, 0, 32));  /* no hardware capability context (GL provider refused) */
  assert(!glq_case(1, 1, 1, 1, 1, 32));  /* an opengl32 without gl_caps_window */
  assert(!glq_case(0, 0, 1, 1, 0, 32));  /* no opengl32 */
  dd_gl_proc = proc; dd_gl_load = load; dd_gl_free = unload;
  puts("PASS fx-d3dsav authored DDCAPS2_CANRENDERWINDOWED: gl_caps_window per family and depth");
}
/* fx-d3dbeta (lead decision 2 of 2026-12-19, the probe cost): the authored
 * DirectDraw asks the capability question once per process, display
 * generation and depth (glcaps.c): opengl32's record of the generation
 * answers without a capability window; else this module's own kept answer;
 * else one probe, kept when it was the only probe of the question, not a
 * transient refusal, and the generation did not change meanwhile. */
static void glq_step(DWORD generation, DWORD bits, int recorded, int bind, int bump, int loaded,
                     int expect_windows, int expect_answer, const char *what) {
  int windows = glq.windows, probes = glq.kernel_probes, frees = glq.frees;
  glq.generation = generation; glq.recorded = recorded; glq.bind = bind; glq.bump = bump; glq.loaded = loaded;
  glq.current_dc = 0x43; glq.current_rc = 0x42;
  display_bits_override = bits;
  DD *d = device();
  DWORD first = glq_caps2(d), again = glq_caps2(d);
  assert(first == again);
  clean(d);
  assert(glq.windows - windows == expect_windows && glq.kernel_probes - probes == expect_windows);
  assert(glq.recorded_bits == (int)bits);
  assert(glq.frees - frees == (loaded ? 1 : 0)); /* opengl32 loaded for the question is unloaded after it */
  assert(glq.current_dc == 0x43 && glq.current_rc == 0x42);
  assert(!!(first & 0x00080000u) == expect_answer);
  printf("GLCAPS-GENERATION generation=%u bits=%u recorded=%d bind=%d bump=%d windows=%d answer=%d %s\n",
         (unsigned)generation, (unsigned)bits, recorded, bind, bump, expect_windows, expect_answer, what);
}
static void window_caps_generation(void) {
  void *(*proc)(const char *, const char *) = dd_gl_proc;
  void *(*load)(const char *, BOOL *) = dd_gl_load;
  BOOL(W32API *unload)(void *) = dd_gl_free;
  dd_gl_proc = glq_proc; dd_gl_load = glq_load; dd_gl_free = glq_free;
  memset(&glq, 0, sizeof(glq));
  glq.library = 1; glq.context_ok = 1; glq.answer = 1; glq.kernel = 1; glq.lock_checked = 1;
  glq_step(5, 32, -1, 0, 0, 0, 1, 1, "first object: one probe");
  glq_step(5, 32, -1, 0, 0, 0, 0, 1, "second object, same generation: kept answer, no probe");
  glq_step(5, 32, -1, 0, 0, 1, 0, 1, "opengl32 loaded for the question: the module's kept answer");
  glq_step(5, 16, -1, 0, 0, 0, 1, 0, "another depth: asked again");
  glq_step(5, 32, -1, 0, 0, 0, 1, 1, "back to 32 bpp: the kept answer is the 16 bpp one, asked again");
  glq_step(6, 32, -1, 0, 0, 0, 1, 1, "new display generation: asked again");
  glq_step(6, 32, -1, 0, 0, 0, 0, 1, "same generation: kept");
  glq_step(7, 32, 1, 0, 0, 0, 0, 1, "opengl32's record of this generation (WineD3D's probe): no window");
  glq_step(7, 32, 0, 0, 0, 0, 0, 0, "opengl32's record without window presents: no window");
  glq_step(8, 32, -1, 2, 0, 0, 1, 0, "transient refusal: answer 0, not kept");
  glq_step(8, 32, -1, 2, 0, 0, 1, 0, "transient refusal again: asked again");
  glq_step(8, 32, -1, 0, 0, 0, 1, 1, "the provider answers now");
  glq_step(9, 32, -1, 1, 0, 0, 1, 0, "final refusal: answer 0, kept");
  glq_step(9, 32, -1, 0, 0, 0, 0, 0, "final refusal of this generation: no probe");
  glq_step(10, 32, -1, 0, 1, 0, 1, 1, "the generation changed during the probe: not kept");
  glq_step(11, 32, -1, 0, 0, 0, 1, 1, "after the change: asked");
  glq.kernel = 0;
  glq_step(12, 32, -1, 0, 0, 0, 1, 1, "an opengl32 without the generation: every object asks (round 14)");
  glq_step(12, 32, -1, 0, 0, 0, 1, 1, "an opengl32 without the generation: asked again");
  display_bits_override = 0;
  dd_gl_proc = proc; dd_gl_load = load; dd_gl_free = unload;
  puts("PASS fx-d3dbeta authored DDCAPS2_CANRENDERWINDOWED once per process, display generation and depth");
}
/* fx-d3d89 round 2: GetDeviceIdentifier names the display adapter the
 * kernel reports (opengl32 gl_adapter_query, glcaps.c dd_gl_adapter), the
 * answer WineD3D's primary adapter takes too; without it the generic name. */
static struct { int library, loaded, missing, answer, frees, queries; } adq;
static BOOL W32API adq_query(DWORD *info, char *description, DWORD size) {
  adq.queries++;
  assert(size == 512 && description[0] == 0);
  if (!adq.answer)
    return 0;
  info[0] = 0x5333; info[1] = 0x8c2e; info[2] = 16u << 20; info[3] = 0;
  strcpy(description, "S3 Graphics SuperSavage IX/C SDR");
  return 1;
}
static void *adq_proc(const char *module, const char *name) {
  assert(!strcmp(module, "opengl32.dll") && !strcmp(name, "gl_adapter_query"));
  return adq.missing ? 0 : (void *)adq_query;
}
static void *adq_load(const char *module, BOOL *loaded) {
  assert(!strcmp(module, "opengl32.dll"));
  *loaded = adq.loaded;
  return adq.library ? (void *)0x1234 : 0;
}
static BOOL W32API adq_free(void *module) { assert(module == (void *)0x1234); adq.frees++; return 1; }
static void adapter_case(int library, int loaded, int missing, int answer) {
  memset(&adq, 0, sizeof(adq));
  adq.library = library; adq.loaded = loaded; adq.missing = missing; adq.answer = answer;
  DD *d = device();
  DDIDENT2 id;
  memset(&id, 0xa5, sizeof(id));
  assert(METHOD(d, 27, DDRESULT(API *)(DD *, void *, DWORD))(d, &id, 0) == 0);
  int named = library && !missing && answer;
  assert(adq.queries == (library && !missing ? 1 : 0) && adq.frees == (library && loaded ? 1 : 0));
  assert(!strcmp(id.old.driver, "ciukiddraw") && id.old.version == 0x0007000000000000ull);
  if (named)
    assert(id.old.vendor == 0x5333 && id.old.device == 0x8c2e &&
           !strcmp(id.old.description, "S3 Graphics SuperSavage IX/C SDR"));
  else
    assert(!id.old.vendor && !id.old.device && !strcmp(id.old.description, "CiukiOS DirectDraw"));
  assert(!id.old.subsystem && !id.old.revision && !id.whql);
  /* DDGDI_GETHOSTIDENTIFIER is the only flag; an unknown one is refused. */
  assert(METHOD(d, 27, DDRESULT(API *)(DD *, void *, DWORD))(d, &id, 2) == DDERR_INVALIDPARAMS);
  assert(METHOD(d, 27, DDRESULT(API *)(DD *, void *, DWORD))(d, 0, 0) == DDERR_INVALIDPARAMS);
  printf("ADAPTER library=%d loaded=%d missing=%d answer=%d vendor=%04x device=%04x description=\"%s\"\n", library,
         loaded, missing, answer, (unsigned)id.old.vendor, (unsigned)id.old.device, id.old.description);
  clean(d);
}
static void adapter_identity(void) {
  void *(*proc)(const char *, const char *) = dd_gl_proc;
  void *(*load)(const char *, BOOL *) = dd_gl_load;
  BOOL(W32API *unload)(void *) = dd_gl_free;
  dd_gl_proc = adq_proc; dd_gl_load = adq_load; dd_gl_free = adq_free;
  adapter_case(1, 0, 0, 1); /* opengl32 already loaded: the board's name and PCI ids */
  adapter_case(1, 1, 0, 1); /* loaded for the question, unloaded after */
  adapter_case(1, 1, 0, 0); /* no display record: the generic identity */
  adapter_case(1, 1, 1, 1); /* an opengl32 without gl_adapter_query */
  adapter_case(0, 0, 0, 1); /* no opengl32 */
  dd_gl_proc = proc; dd_gl_load = load; dd_gl_free = unload;
  puts("PASS fx-d3d89 authored GetDeviceIdentifier: the display adapter's PCI ids and name from gl_adapter_query");
}
/* fx-wormsdd: the Direct3D decision at QueryInterface (direct3d.c). A
 * stand-in for Wine's DirectDraw (wineddraw.dll) answers the resolver
 * dd_wine_proc: DirectDrawCreate, DirectDrawCreateEx and
 * DirectDrawCreateClipper; each object has IDirectDraw, 2, 4, 7 and
 * IDirect3D, 2, 3, 7 sharing one count, records what reaches it and the
 * Direct3D version its QueryInterface was asked for (Wine 9
 * ddraw7_QueryInterface), and (round 2) can refuse the replayed level or
 * mode or the Direct3D interface. Its methods take the interface as void *
 * (the forwarders call them so). */
extern char host_load_records[];
struct fake_wine;
struct fake_iface {
  const void *const *vt;
  struct fake_wine *owner;
};
struct fake_wine {
  struct fake_iface dd[4], d3d[4];
  int refs, ex, destroyed, old_mode, d3dversion, pending;
  uintptr_t driver, hwnd;
  DWORD coop, width, height, bpp, surfaces, clippers;
};
static struct fake_wine fakes[8];
static unsigned fake_count, fake_lookups, fake_clippers;
static BOOL fake_refused, fake_fail_coop, fake_fail_mode, fake_fail_d3d, fake_fail_dd;
static DD fake_surface_marker, fake_clipper_marker;
/* The last Direct3D method of Wine's that a forwarder reached: 1
 * EnumDevices, 2 CreateDevice, 3 EvictManagedTextures. */
static struct fake_wine *fake_of(void *i) { return ((struct fake_iface *)i)->owner; }
static DDRESULT API fw_query(void *i, const DDGUID *id, void **out) {
  struct fake_wine *w = fake_of(i);
  *out = 0;
  if (fake_fail_dd && dd_equal(id, &dd_iids[1])) return (DDRESULT)0x80004002u;
  for (unsigned k = 0; k < 4; k++) {
    if (dd_equal(id, &dd_iids[k]))
      *out = &w->dd[k];
    if (dd_equal(id, &dd_direct3d_iids[k]) && !fake_fail_d3d) {
      *out = &w->d3d[k];
      w->d3dversion = k == 3 ? 7 : (int)k + 1;
    }
  }
  if (!*out)
    return (DDRESULT)0x80004002u;
  w->refs++;
  return 0;
}
static DWORD API fw_add(void *i) { return (DWORD)++fake_of(i)->refs; }
static DWORD API fw_release(void *i) {
  struct fake_wine *w = fake_of(i);
  assert(w->refs > 0);
  if (!--w->refs)
    w->destroyed = 1;
  return (DWORD)w->refs;
}
static DDRESULT API fw_initialize(void *i, const DDGUID *guid) {
  struct fake_wine *w = fake_of(i);
  if (!w->pending) return DDERR(5);
  w->pending = 0; w->driver = (uintptr_t)guid; return 0;
}
static DDRESULT API fw_coop(void *i, uintptr_t hwnd, DWORD flags) {
  if (fake_of(i)->pending) return DDERR(228);
  if (fake_fail_coop)
    return DDERR_INVALIDPARAMS;
  fake_of(i)->hwnd = hwnd;
  fake_of(i)->coop = flags;
  return 0;
}
static DDRESULT API fw_mode(void *i, DWORD w, DWORD h, DWORD b, DWORD refresh, DWORD flags) {
  assert(!flags && (!refresh || refresh == 60));
  if (fake_fail_mode)
    return DDERR_INVALIDMODE;
  fake_of(i)->width = w;
  fake_of(i)->height = h;
  fake_of(i)->bpp = b;
  return 0;
}
static DDRESULT API fw_mode_old(void *i, DWORD w, DWORD h, DWORD b) {
  fake_of(i)->old_mode = 1;
  return fw_mode(i, w, h, b, 0, 0);
}
static DDRESULT API fw_create_surface(void *i, const DDDESC *desc, DD **out, void *outer) {
  assert(desc && !outer);
  fake_of(i)->surfaces++;
  *out = &fake_surface_marker;
  return 0;
}
/* Wine 9 ddraw7_CreateClipper is DirectDrawCreateClipper. */
static DDRESULT API fw_create_clipper(void *i, DWORD flags, DD **out, void *outer) {
  assert(!flags && !outer);
  fake_of(i)->clippers++;
  *out = &fake_clipper_marker;
  return 0;
}
#define FW_COMMON                                                              \
  [0] = (const void *)fw_query, [1] = (const void *)fw_add,                    \
  [2] = (const void *)fw_release, [4] = (const void *)fw_create_clipper,       \
  [6] = (const void *)fw_create_surface, [18] = (const void *)fw_initialize, [20] = (const void *)fw_coop
static const void *const fw_dd_vt[4][30] = {{FW_COMMON, [21] = (const void *)fw_mode_old},
                                            {FW_COMMON, [21] = (const void *)fw_mode},
                                            {FW_COMMON, [21] = (const void *)fw_mode},
                                            {FW_COMMON, [21] = (const void *)fw_mode}};
static DDRESULT API fw3d_enum(void *i, void *callback, void *context) {
  (void)i; (void)callback;
  assert(!context);
  return 0;
}
static DDRESULT API fw3d_create_device(void *i, const DDGUID *id, DD *surface, void **out) {
  (void)i; (void)surface;
  assert(id && out);
  *out = 0;
  return 0;
}
static DDRESULT API fw3d_evict(void *i) {
  (void)i;
  return 0;
}
/* IDirect3D: EnumDevices is slot 4 (after Initialize); IDirect3D2, 3 and 7:
 * slot 3. CreateDevice: IDirect3D2 slot 8, IDirect3D7 slot 4.
 * EvictManagedTextures: IDirect3D3 slot 11 (Wine 9 include/d3d.h). */
#define FW3D_COMMON                                                            \
  [0] = (const void *)fw_query, [1] = (const void *)fw_add,                    \
  [2] = (const void *)fw_release
static const void *const fw_d3d_vt[4][12] = {
    {FW3D_COMMON, [4] = (const void *)fw3d_enum},
    {FW3D_COMMON, [3] = (const void *)fw3d_enum, [8] = (const void *)fw3d_create_device},
    {FW3D_COMMON, [3] = (const void *)fw3d_enum, [11] = (const void *)fw3d_evict},
    {FW3D_COMMON, [3] = (const void *)fw3d_enum, [4] = (const void *)fw3d_create_device}};
#define FW_RELEASE(p) ((DWORD(API *)(void *))(*(void *const *const *)(p))[2])(p)
static struct fake_wine *fake_new(const DDGUID *guid, int ex) {
  assert(fake_count < 8);
  struct fake_wine *w = &fakes[fake_count++];
  memset(w, 0, sizeof(*w));
  w->ex = ex;
  w->driver = (uintptr_t)guid;
  w->refs = 1;
  for (unsigned k = 0; k < 4; k++) {
    w->dd[k] = (struct fake_iface){fw_dd_vt[k], w};
    w->d3d[k] = (struct fake_iface){fw_d3d_vt[k], w};
  }
  return w;
}
/* Wine 9 dlls/ddraw/main.c with the CiukiOS platform patch: when the GL
 * provider refuses WineD3D it switches the authored Direct3D without a HAL
 * on and hands the call to the authored DirectDraw. */
static DDRESULT API fake_create_ex(const DDGUID *guid, void **out, const DDGUID *iid, void *outer) {
  assert(dd_equal(iid, &dd_iids[3]) && !outer);
  if (fake_refused) {
    w32_ddraw_direct3d_no_hal(1);
    return DirectDrawCreateEx(guid, out, iid, outer);
  }
  *out = &fake_new(guid, 1)->dd[3];
  return 0;
}
static DDRESULT API fake_create(const DDGUID *guid, DD **out, void *outer) {
  if (fake_refused) {
    w32_ddraw_direct3d_no_hal(1);
    return DirectDrawCreate(guid, out, outer);
  }
  *out = (DD *)&fake_new(guid, 0)->dd[0];
  return 0;
}
static DDRESULT API fake_create_clipper(DWORD flags, DD **out, void *outer) {
  assert(!flags && !outer);
  fake_clippers++;
  *out = &fake_clipper_marker;
  return 0;
}
static unsigned fake_factory_refs;
static const void *const fake_factory_vt[];
static const void *const *fake_factory_object = fake_factory_vt;
static DWORD API fake_factory_release(void *f) {
  assert(f == &fake_factory_object && fake_factory_refs);
  return --fake_factory_refs;
}
static DDRESULT API fake_factory_create(void *f, void *outer, const DDGUID *id, void **out) {
  assert(f == &fake_factory_object && !outer && dd_equal(id, &dd_iids[3]));
  struct fake_wine *w = fake_new(0,2);
  w->pending = 1;
  *out = &w->dd[3];
  return 0;
}
static const void *const fake_factory_vt[] = {
  0, 0, (const void *)fake_factory_release, (const void *)fake_factory_create, 0};
static DDRESULT API fake_get_class(const DDGUID *clsid, const DDGUID *iid, void **out) {
  assert(dd_equal(clsid, &com_classes[1]) && dd_equal(iid, &com_factory));
  fake_factory_refs++;
  *out = &fake_factory_object;
  return 0;
}
static void *fake_proc(const char *name) {
  fake_lookups++;
  if (!strcmp(name, "DllGetClassObject"))
    return (void *)fake_get_class;
  if (!strcmp(name, "DirectDrawCreate"))
    return (void *)fake_create;
  if (!strcmp(name, "DirectDrawCreateEx"))
    return (void *)fake_create_ex;
  if (!strcmp(name, "DirectDrawCreateClipper"))
    return (void *)fake_create_clipper;
  return 0;
}
static void *absent_proc(const char *name) {
  (void)name;
  fake_lookups++;
  return 0;
}
static void fake_reset(void) {
  memset(fakes, 0, sizeof(fakes));
  fake_count = fake_lookups = fake_clippers = 0;
  fake_refused = fake_fail_coop = fake_fail_mode = fake_fail_d3d = fake_fail_dd = 0;
  host_load_records[0] = 0;
  dd_direct3d_proven = 0;
  dd_wine_proc = fake_proc;
  host_shim_mask(0);
}
static void exit_clean(void) {
  w32_ddraw_process_exit();
  w32_gdi_process_exit();
  host_canaries();
  assert(host_allocations == 0 && host_bytes == 0 && w32_ddraw_surface_bytes() == 0);
}
#define D3D_REFUSED ((DDRESULT)0x80004002u)
static void direct3d_handover(void) {
  void *(*saved)(const char *) = dd_wine_proc;
  fake_reset(); dd_wine_proc = absent_proc;
  /* Every order queries with all authored objects alive, including another
   * root and its standalone/cross-root objects; no module, replay or loss. */
  for (DWORD family = 0; family < 4; family++)
   for (DWORD exclusive = 0; exclusive < 2; exclusive++)
    for (DWORD parent_first = 0; parent_first < 2; parent_first++)
      for (DWORD creation = 0; creation < 7; creation++) {
      DD *a = 0, *b = device(), *clip = 0, *palette = 0, *early = 0;
      if (family == 3) a = device();
      else {
        DD *legacy = 0;
        assert(DirectDrawCreate(0,&legacy,0)==0);
        assert(Q(legacy,&dd_iids[2],&a)==0); RELEASE(legacy);
      }
      assert(COOP(a,1,exclusive ? DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN : DDSCL_NORMAL) == 0);
      if (exclusive) assert(SETMODE(a,320,200,32) == 0);
      if (creation == 6) assert(Q(a,&dd_direct3d_iids[family],&early)==0);
      DD *s=0,*other=0;
      uint8_t client[13*9*4];memset(client,0x36,sizeof(client));
      static const unsigned order[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
      for(unsigned step=0;step<3;step++) {
        unsigned kind=order[creation%6][step];
        if(kind==0) {
          if(creation==6) {
            DDDESC2 desc={.old={.size=sizeof(desc),.flags=DDSD_CAPS|DDSD_WIDTH|DDSD_HEIGHT|DDSD_PIXELFORMAT|DDSD_LPSURFACE|DDSD_PITCH,
                .width=13,.height=9,.pitch=52,.pixels=client,.caps=DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN,
                .pixel={32,DDPF_RGB,0,32,0xff0000,0xff00,0xff,0}}};
            assert(CREATE(a,&desc.old,&s)==0);
          } else s=surface(a,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
          other=surface(b,13,9,8,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
        } else if(kind==1) {
          if(creation&1) assert(METHOD(b,4,DDRESULT (*)(DD *,DWORD,DD **,void *))(b,0,&clip,0)==0);
          else assert(DirectDrawCreateClipper(0,&clip,0)==0);
        } else {
          PALETTEENTRY colors[256]={{0}};
          assert(METHOD(a,5,DDRESULT (*)(DD *,DWORD,PALETTEENTRY *,DD **,void *))(
              a,DDPCAPS_8BIT|DDPCAPS_ALLOW256,colors,&palette,0)==0);
        }
      }
      assert(METHOD(s,28,DDRESULT (*)(DD *,DD *))(s,clip)==0);
      assert(SETPAL(other,palette) == 0);
      if (creation == 5) {
        RELEASE(clip); clip = 0; RELEASE(palette); palette = 0;
        /* The surface attachments are the only remaining public references. */
      }
      struct dd_device *d = a->owner;
      DWORD token = current.token, generation = d->generation;
      struct dd_surface *ss = s->owner;
      DDDESC2 locked = {.old.size=sizeof(locked)};
      assert(LOCK(s,0,&locked.old,0) == 0);
      void *pointer = locked.old.pixels;
      DD *d3d = 0, *again = 0, *identity = 0;
      host_fail_after = 0; /* QI must be allocation-free. */
      assert(Q(a,&dd_direct3d_iids[family],&d3d) == 0);
      assert(Q(d3d,&dd_unknown_iid,&identity) == 0 && identity == &d->base.interfaces[0]);
      assert(Q(b,&dd_direct3d_iids[3],&again) == 0);
      host_fail_after = -1;
      assert(!fake_lookups && !fake_count && !d->provider_root && !d->provider_busy);
      assert(a->vt == dd_device_vt[family == 3 ? 3 : 2] && d3d->vt == dd_bridge_root_vt[family]);
      assert(!ss->lost && ss->locked && ss->lock_pointer == pointer && current.token == token && generation == d->generation);
      assert(UNLOCK(s,0) == 0);
      HDC dc = 0; assert(METHOD(s,17,DDRESULT (*)(DD *,HDC *))(s,&dc) == 0);
      DD *repeated = 0; assert(Q(a,&dd_direct3d_iids[family],&repeated) == 0 && repeated == d3d);
      assert(((struct dd_surface *)s->owner)->dc == dc && RELEASE(repeated));
      assert(METHOD(s,26,DDRESULT (*)(DD *,HDC))(s,dc) == 0);
      RELEASE(identity); RELEASE(again);
      if(early) {assert(early==d3d && pointer==client);RELEASE(early);}
      if(exclusive && creation==5) {
        DD *video=surface(a,13,9,32,DDSCAPS_OFFSCREENPLAIN|DDSCAPS_VIDEOMEMORY),*lost_query=0;
        current.active=0;assert(LOST(video)==DDERR_SURFACELOST);
        assert(Q(a,&dd_direct3d_iids[family],&lost_query)==0 && lost_query==d3d);RELEASE(lost_query);RELEASE(video);
      }
      DD *later = device(), *later_clip = 0;
      assert(DirectDrawCreateClipper(0,&later_clip,0) == 0 && later_clip->vt == dd_clipper_vt);
      assert(later->vt == dd_device_vt[3]); RELEASE(later_clip); RELEASE(later);
      if (parent_first) { RELEASE(a); RELEASE(b); }
      if (clip) RELEASE(clip);
      if (palette) RELEASE(palette);
      RELEASE(other); RELEASE(s); RELEASE(d3d);
      if (!parent_first) { RELEASE(a); RELEASE(b); }
      exit_clean();
    }
  /* 10. Round 2: the authored surface methods recognise their objects by
   * vtable (objects.c dd_interface_is). A foreign interface - Wine's, which
   * an explicit ddraw-wined3d process can hold beside authored objects -
   * carrying the authored kind value where the authored field sits is
   * refused, never read as an authored object; authored ones still work. */
  fake_reset();
  {
    DD *d = device();
    assert(COOP(d, 1, DDSCL_NORMAL) == 0);
    DD *s = surface(d, 16, 16, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    DD *t = surface(d, 16, 16, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    DD foreign_surface = {fw_dd_vt[0], &fakes[0], 1, 2}, foreign_palette = {fw_dd_vt[0], &fakes[0], 1, 3},
       foreign_clipper = {fw_dd_vt[0], &fakes[0], 1, 4};
    assert(METHOD(s, 28, DDRESULT (*)(DD *, DD *))(s, &foreign_clipper) == DDERR_INVALIDPARAMS);
    assert(SETPAL(s, &foreign_palette) == DDERR_INVALIDPARAMS);
    assert(BLT(s, 0, &foreign_surface, 0, DDBLT_WAIT, 0) == DDERR_INVALIDPARAMS);
    assert(METHOD(s, 7, DDRESULT (*)(DD *, DWORD, DWORD, DD *, const RECT *, DWORD))(s, 0, 0, &foreign_surface, 0,
                                                                                        0) == DDERR_INVALIDPARAMS);
    assert(METHOD(s, 3, DDRESULT (*)(DD *, DD *))(s, &foreign_surface) == DDERR_INVALIDPARAMS);
    assert(BLT(s, 0, t, 0, DDBLT_WAIT, 0) == 0);
    DD *clip = 0, *palette = 0;
    assert(DirectDrawCreateClipper(0, &clip, 0) == 0 && METHOD(s, 28, DDRESULT (*)(DD *, DD *))(s, clip) == 0);
    PALETTEENTRY colors[256];
    memset(colors, 0, sizeof(colors));
    assert(METHOD(d, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
               d, DDPCAPS_8BIT | DDPCAPS_ALLOW256, colors, &palette, 0) == 0 &&
           SETPAL(s, palette) == 0);
    RELEASE(palette);
    RELEASE(clip);
    RELEASE(t);
    RELEASE(s);
    clean(d);
  }
  dd_wine_proc = saved;
  puts("PASS fx-d3dquery late public QI: live cross-root objects, held Lock/DC, static identity, no allocation/provider/display change, both release orders, foreign objects refused");
}
static void operations(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_NORMAL) == 0);
  assert(METHOD(d, 8,
                DDRESULT (*)(DD *, DWORD, const DDDESC *, void *,
                             DDRESULT (*)(DDDESC *, void *)))(
             d, DDEDM_REFRESHRATES, 0, 0, mode_callback) == 0 &&
         mode_count >= 24);
  DWORD line = 0;
  assert(METHOD(d, 22, DDRESULT (*)(DD *, DWORD, void *))(d, 1, 0) == 0 &&
         now == DD_SLOT_NS);
  assert(METHOD(d, 16, DDRESULT (*)(DD *, DWORD *))(d, &line) == 0 &&
         line == 0);
  DD *s = surface(d, 13, 9, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY),
     *t = surface(d, 13, 9, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
  DWORD count = 0;
  assert(METHOD(d, 9,
                DDRESULT (*)(DD *, DWORD, const DDDESC *, void *,
                             DDRESULT (*)(DD *, DDDESC *, void *)))(
             d, 0x11, 0, &count, surface_callback) == 0 &&
         count == 2);
  assert(METHOD(s, 3, DDRESULT (*)(DD *, DD *))(s, t) == 0);
  DWORD caps = DDSCAPS_OFFSCREENPLAIN;
  DD *attached = 0;
  assert(ATTACHED(s, &caps, &attached) == 0 && attached == t);
  RELEASE(attached);
  assert(METHOD(s, 8, DDRESULT (*)(DD *, DWORD, DD *))(s, 0, t) == 0);
  DDGUID key = {1, 2, 3, {4}};
  DWORD payload = 0x12345678, copy = 0, bytes = 4;
  assert(
      METHOD(s, 40, DDRESULT (*)(DD *, const DDGUID *, void *, DWORD, DWORD))(
          s, &key, &payload, 4, DDSPD_VOLATILE) == 0);
  assert(METHOD(s, 41, DDRESULT (*)(DD *, const DDGUID *, void *, DWORD *))(
             s, &key, &copy, &bytes) == 0 &&
         copy == payload);
  assert(METHOD(s, 44, DDRESULT (*)(DD *))(s) == 0);
  assert(METHOD(s, 41, DDRESULT (*)(DD *, const DDGUID *, void *, DWORD *))(
             s, &key, &copy, &bytes) == DDERR_EXPIRED);
  assert(METHOD(s, 42, DDRESULT (*)(DD *, const DDGUID *))(s, &key) == 0);
  uint8_t client[9 * 20 + 64];
  memset(client, 0xa5, sizeof(client));
  DDDESC2 desc = {0};
  desc.old = (DDDESC){.size = sizeof(desc),
                      .flags = DDSD_LPSURFACE | DDSD_PITCH,
                      .pitch = 20,
                      .pixels = client + 32};
  assert(METHOD(s, 39, DDRESULT (*)(DD *, const DDDESC *, DWORD))(s, &desc.old,
                                                                  0) == 0);
  assert(METHOD(s, 3, DDRESULT (*)(DD *, DD *))(s, t) == DDERR_INVALIDCAPS);
  assert(METHOD(s, 37, DDRESULT (*)(DD *, DWORD))(s, 0) == 0 &&
         METHOD(s, 38, DDRESULT (*)(DD *, DWORD))(s, 0) == 0);
  DDFX fill = {.size = sizeof(fill), .fill = 17};
  assert(BLT(s, 0, 0, 0, DDBLT_COLORFILL, &fill) == 0);
  assert(
      METHOD(t, 7, DDRESULT (*)(DD *, DWORD, DWORD, DD *, const RECT *, DWORD))(
          t, 0, 0, s, 0, DDBLTFAST_WAIT) == 0);
  struct dd_surface *target = t->owner;
  assert(target->dib.bits[0] == 17 && target->dib.bits[12] == 17);
  for (unsigned i = 0; i < 32; i++)
    assert(client[i] == 0xa5 && client[9 * 20 + 32 + i] == 0xa5);
  HDC dc = 0;
  assert(METHOD(t, 17, DDRESULT (*)(DD *, HDC *))(t, &dc) == 0);
  DD *from = 0;
  assert(METHOD(d, 24, DDRESULT (*)(DD *, HDC, DD **))(d, dc, &from) == 0 &&
         from == t);
  RELEASE(from);
  assert(METHOD(t, 26, DDRESULT (*)(DD *, HDC))(t, dc) == 0);
  DD *parent = 0;
  assert(METHOD(t, 36, DDRESULT (*)(DD *, void **))(t, (void **)&parent) == 0 &&
         parent == d);
  RELEASE(parent);
  assert(METHOD(s, 6, DDRESULT (*)(DD *, void *, DWORD, DWORD))(s, 0, 0, 0) ==
         DDERR_UNSUPPORTED);
  RELEASE(s);
  RELEASE(t);
  clean(d);
  puts("PASS modes clippers private data client storage bltfast");
}
/* fx-exitq3: an application object stored with DDSPD_IUNKNOWNPOINTER is
 * application code. ExitProcess's DLL_PROCESS_DETACH (lpReserved non-NULL,
 * the other threads terminated) drops the reference without calling its
 * Release, as Wine's ddraw releases no object then; FreeLibrary-time
 * teardown and FreePrivateData still release it. */
extern int host_process_exiting;
static unsigned app_refs, app_releases;
static DWORD API app_add(DD *o) { (void)o; return ++app_refs; }
static DWORD API app_release(DD *o) { (void)o; app_releases++; return --app_refs; }
static const void *const app_vt[] = {0, (const void *)app_add, (const void *)app_release};
/* fx-exitq3b: the application object lies on a terminated worker's stack,
 * which the kernel has reclaimed: the page is made inaccessible before the
 * teardown. The old code read obj->vt[2] before testing the exit path and
 * faulted (SIGSEGV) even though it skipped the call. */
void *host_page(void);
void host_page_access(void *, int);
void host_page_free(void *);
static void exit_private(void) {
  DD *app = host_page();
  DDGUID key = {7, 8, 9, {1}};
  for (int exiting = 1; exiting >= 0; exiting--) {
    *app = (DD){.vt = app_vt};
    DD *d = device();
    DD *s = surface(d, 8, 8, 32, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    assert(METHOD(s, 40, DDRESULT (*)(DD *, const DDGUID *, void *, DWORD, DWORD))(
               s, &key, app, sizeof(DD *), DDSPD_IUNKNOWNPOINTER) == 0 &&
           app_refs == 1);
    app_releases = 0;
    RELEASE(d); /* the surface outlives its device until the detach */
    host_process_exiting = exiting;
    if (exiting)
      host_page_access(app, 0);
    w32_ddraw_process_exit();
    host_process_exiting = 0;
    host_page_access(app, 1);
    assert(app_releases == (exiting ? 0u : 1u));
    app_refs = 0;
    w32_gdi_process_exit();
    host_canaries();
    assert(host_allocations == 0 && host_bytes == 0 && w32_ddraw_surface_bytes() == 0);
  }
  host_page_free(app);
  puts("PASS process-exit detach makes no call into, and no read of, an application IUnknown");
}
/* fx-exitq3b: DLL_PROCESS_DETACH with lpReserved non-NULL (ExitProcess)
 * after the other threads were terminated inside DirectDraw. The state a
 * terminated thread leaves is modelled exactly: a device and a surface in
 * use, and an object published on the list before its interfaces were set
 * (the old dd_init order: objects = o, then the interface owners), as left
 * by a worker killed at that instruction. The old detach ran
 * w32_ddraw_process_exit, released that object through its NULL interface
 * owner and crashed (SIGSEGV), and freed every live object. The detach now
 * frees, releases and calls nothing (Microsoft, DllMain; Wine 10.0
 * dlls/ddraw/main.c). FreeLibrary, lpReserved NULL, still tears down. */
BOOL API DDrawDllMain(void *, DWORD, void *);
static void exit_terminate(void) {
  DD *d = device();
  DD *s = surface(d, 8, 8, 32, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
  (void)s;
  struct dd_object *half = dd_alloc(sizeof(struct dd_palette));
  assert(half);
  {
    GUARD;
    dd_init(half, 3, sizeof(struct dd_palette), 0, 0, 0); /* published, no interfaces */
  }
  assert(!half->interfaces[0].owner);
  long allocations = host_allocations, bytes = host_bytes;
  DWORD surface_bytes = w32_ddraw_surface_bytes();
  host_process_exiting = 1;
  assert(DDrawDllMain(0, 0, (void *)1));
  host_process_exiting = 0;
  assert(host_allocations == allocations && host_bytes == bytes &&
         w32_ddraw_surface_bytes() == surface_bytes);
  /* The process continues only in this fixture: finish the object and let
   * FreeLibrary's detach reclaim everything. */
  half->interfaces[0] = (DD){0, half, 1, 3};
  assert(DDrawDllMain(0, 0, 0));
  w32_gdi_process_exit();
  host_canaries();
  assert(host_allocations == 0 && host_bytes == 0 && w32_ddraw_surface_bytes() == 0);
  puts("PASS process-termination detach touches no DirectDraw state; FreeLibrary detach reclaims it");
}
static void shims(void) {
  host_shim_mask((1u << 3) | (1u << 1));
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 &&
         SETMODE(d, 640, 480, 16) == 0);
  DD *p = primary(d, 1);
  assert(((struct dd_surface *)p->owner)->dib.masks[0] == 0x7c00);
  assert(((struct dd_device *)d->owner)->windowed_shim);
  RELEASE(p);
  clean(d);
  host_shim_mask(0);
  puts("PASS windowed and 555 shims");
}
static DWORD pattern(unsigned x, unsigned y, unsigned seed, DWORD bpp) {
  DWORD v = (x * 37 + y * 61 + seed * 19) ^ (x * y * 13 + seed * 71);
  return bpp == 8    ? v & 255
         : bpp == 16 ? v * 149 & 0xffff
                     : v * 0x010307u & 0xffffff;
}
static void authored(DD *surface, unsigned seed) {
  struct dd_surface *s = surface->owner;
  memset(s->dib.bits, 0xa5, s->dib.size);
  for (DWORD y = 0; y < s->dib.height; y++)
    for (DWORD x = 0; x < s->dib.width; x++)
      w32_dib_put(&s->dib, x, y, pattern(x, y, seed, s->dib.bpp));
}
static void frame_cases(const char *folder) {
  DD *d = device();
  char path[1024];
  for (DWORD bpp = 8; bpp <= 32; bpp *= 2)
    for (unsigned variant = 0; variant < 27; variant++) {
      DD *s = surface(d, 13, 9, bpp,
                      DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY),
         *t = surface(d, 13, 9, bpp,
                      DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
      authored(s, 1);
      authored(t, 3);
      RECT sr = {1, 1, 12, 8}, dr = {0, 0, 13, 9};
      DWORD flags = DDBLT_WAIT;
      DDFX fx = {.size = sizeof(fx)};
      DD *input = s;
      if (variant < 16) {
        flags |= DDBLT_ROP;
        fx.rop = ((variant << 4) | variant) << 16;
      } else if (variant == 16) {
        input = t;
        sr = (RECT){0, 0, 10, 7};
        dr = (RECT){2, 1, 12, 8};
      } else if (variant == 17) {
        DDKEY key = {pattern(3, 2, 1, bpp), pattern(3, 2, 1, bpp)};
        assert(KEY(s, DDCKEY_SRCBLT, &key) == 0);
        flags |= DDBLT_KEYSRC;
      } else if (variant == 18) {
        DDKEY key = {0, bpp == 8 ? 120 : bpp == 16 ? 30000 : 0x800000};
        assert(KEY(t, DDCKEY_DESTBLT | DDCKEY_COLORSPACE, &key) == 0);
        flags |= DDBLT_KEYDEST;
      } else if (variant == 19) {
        flags |= DDBLT_KEYSRCOVERRIDE | DDBLT_KEYDESTOVERRIDE;
        fx.srckey = (DDKEY){0, bpp == 8 ? 120 : bpp == 16 ? 30000 : 0x800000};
        fx.destkey = fx.srckey;
      } else if (variant == 20) {
        dr = (RECT){-3, -2, 16, 11};
      } else if (variant == 21 || variant == 22 || variant == 23) {
        flags |= DDBLT_DDFX;
        fx.effects = variant == 21 ? 2 : variant == 22 ? 4 : 6;
      } else if (variant == 24) {
        DD *clipper = 0;
        assert(DirectDrawCreateClipper(0, &clipper, 0) == 0);
        assert(METHOD(clipper, 8, DDRESULT (*)(DD *, DWORD, uintptr_t))(
                   clipper, 0, 1) == 0);
        assert(METHOD(t, 28, DDRESULT (*)(DD *, DD *))(t, clipper) == 0);
        RELEASE(clipper);
      } else if (variant == 25) {
        flags |= DDBLT_COLORFILL;
        fx.fill = 0x3b4c5d;
        input = 0;
      } else {
        input = t;
        sr = (RECT){2, 1, 12, 8};
        dr = (RECT){0, 0, 13, 9};
        flags |= DDBLT_DDFX;
        fx.effects = 6;
      }
      assert(BLT(t, &dr, input, &sr, flags, &fx) == 0);
      struct dd_surface *v = t->owner;
      snprintf(path, sizeof(path), "%s/%u-%02u.bin", folder, bpp, variant);
      FILE *file = fopen(path, "wb");
      assert(file && fwrite(v->dib.bits, 1, v->dib.size, file) == v->dib.size);
      fclose(file);
      printf("FRAME %u-%02u %u %u %u %u\n", bpp, variant, v->dib.width,
             v->dib.height, v->dib.pitch, v->dib.size);
      host_canaries();
      RELEASE(s);
      RELEASE(t);
    }
  clean(d);
  puts("PASS frames");
}
static void game_scenes(const char *folder) {
  for (DWORD bpp = 8; bpp <= 32; bpp *= 2)
    for (unsigned fullscreen = 0; fullscreen < 2; fullscreen++) {
      DD *d = device();
      assert(COOP(d, 1,
                  fullscreen ? DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN
                             : DDSCL_NORMAL) == 0);
      if (fullscreen)
        assert(SETMODE(d, 320, 200, bpp) == 0);
      DD *p = primary(d, fullscreen ? 3 : 0),
         *s = surface(d, 13, 9, bpp,
                      DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
      if (!fullscreen) {
        DD *clipper = 0;
        assert(DirectDrawCreateClipper(0, &clipper, 0) == 0);
        assert(METHOD(clipper, 8, DDRESULT (*)(DD *, DWORD, uintptr_t))(
                   clipper, 0, 1) == 0);
        assert(METHOD(p, 28, DDRESULT (*)(DD *, DD *))(p, clipper) == 0);
        RELEASE(clipper);
      }
      authored(s, 1);
      DDKEY key = {pattern(3, 2, 1, bpp), pattern(3, 2, 1, bpp)};
      assert(KEY(s, DDCKEY_SRCBLT, &key) == 0);
      RECT destination = {2, 1, 15, 10};
      assert(BLT(p, &destination, s, 0, DDBLT_KEYSRC | DDBLT_WAIT, 0) == 0);
      HDC dc = 0;
      assert(METHOD(p, 17, DDRESULT (*)(DD *, HDC *))(p, &dc) == 0);
      assert(SetPixel(dc, 4, 5, RGB(255, 255, 255)) != CLR_INVALID);
      assert(METHOD(p, 26, DDRESULT (*)(DD *, HDC))(p, dc) == 0);
      now += DD_SLOT_NS;
      w32_ddraw_tick();
      struct dd_surface *image = p->owner;
      char name[1024];
      snprintf(name, sizeof(name), "%s/game-%s-%u.bin", folder,
               fullscreen ? "full" : "window", bpp);
      FILE *file = fopen(name, "wb");
      assert(file && fwrite(image->dib.bits, 1, image->dib.size, file) ==
                         image->dib.size);
      fclose(file);
      host_canaries();
      RELEASE(s);
      RELEASE(p);
      clean(d);
    }
  puts("PASS authored fixture game scenes 8 16 32 windowed fullscreen");
}
static void *concurrent_worker(void *opaque) {
  (void)opaque;
  DD *d = device();
  assert(COOP(d, 1, DDSCL_NORMAL) == 0);
  for (unsigned i = 0; i < 200; i++) {
    DD *s = surface(d, 13, 9, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    DDDESC2 desc = {0};
    desc.old.size = sizeof(desc);
    assert(LOCK(s, 0, &desc.old, DDLOCK_WAIT) == 0);
    ((uint8_t *)desc.old.pixels)[0] = 42;
    assert(UNLOCK(s, 0) == 0);
    RELEASE(s);
  }
  RELEASE(d);
  return 0;
}
static void concurrency(void) {
  pthread_t threads[4];
  for (unsigned i = 0; i < 4; i++)
    assert(!pthread_create(&threads[i], 0, concurrent_worker, 0));
  for (unsigned i = 0; i < 4; i++)
    assert(!pthread_join(threads[i], 0));
  w32_ddraw_process_exit();
  host_canaries();
  assert(!host_allocations && !host_bytes && !dd_bytes);
  puts("PASS concurrent lifetimes");
}
static void callback_lifetime(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_NORMAL) == 0);
  DD *p = primary(d, 0), *clipper = 0;
  assert(DirectDrawCreateClipper(0, &clipper, 0) == 0);
  assert(METHOD(clipper, 8, DDRESULT (*)(DD *, DWORD, uintptr_t))(clipper, 0,
                                                                  1) == 0);
  assert(METHOD(p, 28, DDRESULT (*)(DD *, DD *))(p, clipper) == 0);
  RELEASE(clipper);
  DDFX fill = {.size = sizeof(fill), .fill = 0x375564};
  assert(BLT(p, 0, 0, 0, DDBLT_COLORFILL, &fill) == 0);
  assert(BLT(p, 0, 0, 0, DDBLT_COLORFILL, &fill) == 0);
  release_window_surface = p;
  release_window_device = d;
  now += DD_SLOT_NS;
  w32_ddraw_tick();
  assert(!release_window_surface && window_count == 2);
  w32_ddraw_process_exit();
  w32_gdi_process_exit();
  host_canaries();
  assert(!host_allocations && !host_bytes && !dd_bytes);
  puts("PASS reentrant USER callback lifetime");
}
static void benchmark(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 &&
         SETMODE(d, 640, 480, 8) == 0);
  DD *p = primary(d, 1);
  benchmark_enabled = 1;
  struct timespec start, end;
  clock_gettime(CLOCK_MONOTONIC, &start);
  for (unsigned i = 0; i < 1000; i++) {
    now += DD_SLOT_NS;
    assert(FLIP(p, 0, DDFLIP_WAIT) == 0);
  }
  clock_gettime(CLOCK_MONOTONIC, &end);
  benchmark_enabled = 0;
  uint64_t elapsed = (uint64_t)(end.tv_sec - start.tv_sec) * 1000000000ull +
                     end.tv_nsec - start.tv_nsec;
  printf("BENCH flip_640480x8_scalar_ns=%llu iterations=1000 bytes=307200\n",
         (unsigned long long)(elapsed / 1000));
  RELEASE(p);
  clean(d);
  puts("PASS benchmark");
}
static void clipboard_capture(void) {
  DD *d=device();
  assert(!COOP(d,1,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));assert(!SETMODE(d,640,480,32));
  DD *p=primary(d,2),*back=0;DWORD caps=DDSCAPS_BACKBUFFER;
  assert(!ATTACHED(p,&caps,&back));
  DDDESC2 lock={.old.size=sizeof(lock)};
  assert(!LOCK(back,0,&lock.old,DDLOCK_WAIT));
  for(unsigned y=0;y<480;y++)for(unsigned x=0;x<640;x++)
    *(uint32_t *)((uint8_t *)lock.old.pixels+y*lock.old.pitch+x*4)=(x*37+y*61)&0xffffff;
  assert(!UNLOCK(back,0));capture_enabled=1;assert(!FLIP(p,0,DDFLIP_WAIT));
  /* An unpresented back buffer must not leak into the screenshot. */
  lock.old.size=sizeof(lock);assert(!LOCK(back,0,&lock.old,DDLOCK_WAIT));
  memset(lock.old.pixels,0xff,lock.old.pitch*480);assert(!UNLOCK(back,0));
  struct desktop *desk=calloc(1,sizeof(*desk));assert(desk);desk->v3_lease_state=1;
  for(int i=0;i<DESK_CLIENTS;i++)desk->clients[i].channel=-1;
  for(int alt=0;alt<2;alt++) {
    unsigned before=frame_count,copies=capture_calls;
    assert(desk_clip_key(desk,CIUKI_KEY_PRINTSCREEN,1,alt)==1);
    assert(desk_clip_key(desk,CIUKI_KEY_PRINTSCREEN,2,alt)==1);
    assert(desk_clip_key(desk,CIUKI_KEY_PRINTSCREEN,0,alt)==1);
    assert(frame_count==before && capture_calls==copies+1);
    struct desk_clip_wire w={.serial=1,.op=DESK_CLIP_OPEN},r;void *data=0;
    assert(!desk_clip_local(desk,&w,0,&r,&data));w.op=DESK_CLIP_GET;w.format=DESK_CF_DIB;
    assert(!desk_clip_local(desk,&w,0,&r,&data));
    uint32_t *pixels;unsigned width,height;
    assert(!clip_dib_decode(data,r.bytes,&pixels,&width,&height) && width==640 && height==480);
    for(unsigned y=0;y<480;y++)for(unsigned x=0;x<640;x++)assert(pixels[y*640+x]==((x*37+y*61)&0xffffff));
    free(data);free(pixels);data=0;w.op=DESK_CLIP_CLOSE;assert(!desk_clip_local(desk,&w,0,&r,&data));
  }
  desk_clip_destroy(desk);free(desk);capture_enabled=0;RELEASE(back);RELEASE(p);clean(d);
  puts("PASS fx-keys2 exclusive DirectDraw Flip -> Print Screen/Alt+Print Screen -> system CF_DIB exact pixels, unpresented back buffer and repeat isolation");
}
static void indexed_save(const char *folder,DWORD generation,DWORD width,DWORD height,DWORD stage) {
  char path[1024];
  snprintf(path,sizeof(path),"%s/indexed-%u-%u-%u.rgb",folder,generation,width,stage);
  FILE *f=fopen(path,"wb"); assert(f);
  assert(fwrite(indexed_pixels,3,width*height,f)==width*height);
  assert(fclose(f)==0);
}
static void indexed(const char *folder,const char *recording_path) {
  const DWORD generations[]={1,2,4,7};
  indexed_capture=1;
  for (unsigned g=0;g<4;g++) for (unsigned large=0;large<2;large++) {
    DWORD width=large?640:320,height=large?480:200;
    struct dd8_scene s;
    assert(dd8_open(&s,1,width,height,generations[g])==0);
    indexed_save(folder,generations[g],width,height,0);
    now+=DD_SLOT_NS;
    DWORD frames=frame_count,palettes=palette_count;
    assert(dd8_cycle(&s,1)==0);
    assert(frame_count>frames && palette_count>palettes);
    indexed_save(folder,generations[g],width,height,1);
    long allocations=host_allocations,bytes=host_bytes;
    DWORD surface_bytes=w32_ddraw_surface_bytes();
    FILE *recording=fopen(recording_path,"rb"); assert(recording);
    for (DWORD i=0;i<10;i++) {
      uint8_t wire[88];
      assert(fread(wire,1,88,recording)==88 && host_replay(wire,88,&current));
      current.width=width;current.height=height;current.pitch=width;
      frames=frame_count;palettes=palette_count;
      assert(dd8_loss(&s)==0);
      assert(frame_count==frames && palette_count==palettes);
      assert(fread(wire,1,88,recording)==88 && host_replay(wire,88,&current));
      current.width=width;current.height=height;current.pitch=width;
      /* A regrant alone never makes a lost surface usable. */
      assert(DD8_LOST(s.primary)==DDERR_SURFACELOST);
      now+=DD_SLOT_NS;
      assert(dd8_restore(&s)==0);
      indexed_save(folder,generations[g],width,height,i+2);
      assert(host_allocations==allocations && host_bytes==bytes && w32_ddraw_surface_bytes()==surface_bytes);
      host_canaries();
    }
    assert(fgetc(recording)==EOF && fclose(recording)==0);
    assert(dd8_close(&s)==0);
    w32_ddraw_process_exit(); w32_gdi_process_exit();
    assert(host_allocations==0 && host_bytes==0 && w32_ddraw_surface_bytes()==0);
  }
  indexed_capture=0;
  puts("PASS indexed generations=1,2,4,7 sizes=320x200,640x480 rounds=80 allocation_baseline=0");
}
/* fx-hlfix: the word-wide XRGB1555->RGB565 present conversion equals the
 * DIB engine's per-pixel path (w32_dib_rgb then w32_dib_encode) for all
 * 65536 inputs, and the row helper writes exactly WIDTH pixels. */
static void convert555_exhaustive(void) {
  static uint16_t source[65536], fast[65536 + 2], slow[65536];
  for (unsigned v = 0; v < 65536; v++) source[v] = (uint16_t)v;
  struct w32_dib from = {.bits = (uint8_t *)source, .width = 65536, .height = 1,
                         .pitch = 65536 * 2, .size = 65536 * 2};
  dd_set_format(&from, 16);
  from.masks[0] = 0x7c00; from.masks[1] = 0x3e0; from.masks[2] = 0x1f;
  struct w32_dib to = {.bits = (uint8_t *)slow, .width = 65536, .height = 1,
                       .pitch = 65536 * 2, .size = 65536 * 2};
  dd_set_format(&to, 16);
  assert(to.masks[0] == 0xf800 && to.masks[1] == 0x7e0 && to.masks[2] == 0x1f);
  for (int x = 0; x < 65536; x++)
    w32_dib_put(&to, x, 0, w32_dib_encode(&to, w32_dib_rgb(&from, x, 0)));
  fast[65536] = fast[65537] = 0xa5a5;
  dd_555_to_565_row((uint8_t *)fast, (const uint8_t *)source, 65536);
  for (unsigned v = 0; v < 65536; v++) {
    assert(fast[v] == slow[v]);
    assert(dd_555_to_565((uint16_t)v) == slow[v]);
  }
  assert(fast[65536] == 0xa5a5 && fast[65537] == 0xa5a5);
  puts("PASS fx-hlfix 555 shim: word-wide conversion equals the DIB engine for all 65536 values");
}
/* fx-gamesquit: the span-based Blt (sdk/win32/ddraw/blit.c) against the
 * earlier per-pixel loop, kept here verbatim as the reference: random
 * formats (8, 16 565/555, 24, 32 bpp, mixed layouts for the converting
 * path), rectangles reaching outside the surface, stretches, mirrors, the
 * sixteen source/destination ROPs, colour fills, source and destination keys
 * (surface and override), clip lists of 1..4 rectangles that may overlap or
 * lie outside, and a source that is the destination itself. Every byte of the
 * destination, pitch padding included, must equal the reference. */
static uint32_t blt_seed = 0x9e3779b9u;
static uint32_t blt_rand(uint32_t n) {
  blt_seed ^= blt_seed << 13;
  blt_seed ^= blt_seed >> 17;
  blt_seed ^= blt_seed << 5;
  return n ? blt_seed % n : 0;
}
static BOOL blt_ref_key(DWORD v, DDKEY k) { return v >= k.low && v <= k.high; }
static void blt_reference(struct w32_dib *d, const struct w32_dib *input,
                          RECT dr, RECT sr, BOOL use_source, BOOL fill,
                          DWORD fill_value, unsigned rop, DWORD effects,
                          const RECT *clips, DWORD count, BOOL source_key,
                          DDKEY sk, BOOL dest_key, DDKEY dk) {
  BOOL raw = use_source && input->bpp == d->bpp &&
             input->masks[0] == d->masks[0] && input->masks[1] == d->masks[1] &&
             input->masks[2] == d->masks[2];
  LONG left = dr.left < 0 ? 0 : dr.left, top = dr.top < 0 ? 0 : dr.top,
       right = dr.right, bottom = dr.bottom;
  if (right > (LONG)d->width) right = d->width;
  if (bottom > (LONG)d->height) bottom = d->height;
  for (LONG y = top; y < bottom; y++)
    for (LONG x = left; x < right; x++) {
      BOOL in = 0;
      for (DWORD i = 0; i < count; i++)
        if (x >= clips[i].left && x < clips[i].right && y >= clips[i].top && y < clips[i].bottom) in = 1;
      if (!in) continue;
      DWORD mask = d->bpp == 8 ? 255 : d->masks[0] | d->masks[1] | d->masks[2];
      DWORD dp = w32_dib_raw(d, x, y) & mask;
      if (dest_key && !blt_ref_key(dp, dk)) continue;
      DWORD sp = 0;
      if (use_source && !fill) {
        LONG sx = (LONG)((uint64_t)(x - dr.left) * (sr.right - sr.left) / (dr.right - dr.left));
        LONG sy = (LONG)((uint64_t)(y - dr.top) * (sr.bottom - sr.top) / (dr.bottom - dr.top));
        if (effects & DDBLTFX_MIRRORLEFTRIGHT) sx = sr.right - sr.left - 1 - sx;
        if (effects & DDBLTFX_MIRRORUPDOWN) sy = sr.bottom - sr.top - 1 - sy;
        DWORD source_mask = input->bpp == 8 ? 255 : input->masks[0] | input->masks[1] | input->masks[2];
        sx += sr.left; sy += sr.top;
        sp = w32_dib_raw(input, sx, sy) & source_mask;
        if (source_key && blt_ref_key(sp, sk)) continue;
        if (!raw) sp = w32_dib_encode(d, w32_dib_rgb(input, sx, sy));
      }
      w32_dib_put(d, x, y, fill ? fill_value : w32_gdi_rop3(rop, 0, sp, dp));
    }
}
static void blt_set_format(DD *surface, DWORD bpp, BOOL x555) {
  struct w32_dib *dib = &((struct dd_surface *)surface->owner)->dib;
  if (bpp == 16 && x555) { dib->masks[0] = 0x7c00; dib->masks[1] = 0x3e0; dib->masks[2] = 31; }
  if (bpp == 8) for (unsigned i = 0; i < 256; i++) dib->colors[i] = (i * 0x9b1d3u) & 0xffffff;
}
static RECT blt_rect(LONG w, LONG h, BOOL outside) {
  LONG l, t, r, b;
  if (outside) {
    l = (LONG)blt_rand((DWORD)w + 8) - 6; t = (LONG)blt_rand((DWORD)h + 8) - 6;
    r = l + 1 + (LONG)blt_rand((DWORD)w + 10); b = t + 1 + (LONG)blt_rand((DWORD)h + 10);
  } else {
    l = (LONG)blt_rand((DWORD)w); t = (LONG)blt_rand((DWORD)h);
    r = l + 1 + (LONG)blt_rand((DWORD)(w - l)); b = t + 1 + (LONG)blt_rand((DWORD)(h - t));
  }
  return (RECT){l, t, r, b};
}
static void blt_differential(void) {
  static const DWORD depths[4] = {8, 16, 24, 32};
  DD *d = device();
  unsigned compared = 0, spans = 0;
  for (unsigned iteration = 0; iteration < 6000; iteration++) {
    DWORD dbpp = depths[blt_rand(4)], sbpp = blt_rand(5) ? dbpp : depths[blt_rand(4)];
    BOOL d555 = dbpp == 16 && blt_rand(3) == 0, s555 = sbpp == dbpp ? d555 : sbpp == 16 && blt_rand(2);
    LONG tw = 1 + (LONG)blt_rand(40), th = 1 + (LONG)blt_rand(24);
    LONG sw = 1 + (LONG)blt_rand(40), sh = 1 + (LONG)blt_rand(24);
    BOOL same = blt_rand(6) == 0;
    DD *t = surface(d, (DWORD)tw, (DWORD)th, dbpp, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    blt_set_format(t, dbpp, d555);
    DD *s = same ? t : surface(d, (DWORD)sw, (DWORD)sh, sbpp, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    if (!same) blt_set_format(s, sbpp, s555);
    struct w32_dib *td = &((struct dd_surface *)t->owner)->dib, *sd = &((struct dd_surface *)s->owner)->dib;
    if (same) { sw = tw; sh = th; }
    for (DWORD i = 0; i < td->size; i++) td->bits[i] = (uint8_t)blt_rand(256);
    if (!same) for (DWORD i = 0; i < sd->size; i++) sd->bits[i] = (uint8_t)blt_rand(256);
    if (blt_rand(4) == 0) {   /* long runs: equal values make keys and fills meet */
      for (DWORD i = 0; i < td->size; i++) td->bits[i] &= 3;
      for (DWORD i = 0; i < sd->size; i++) sd->bits[i] &= 3;
    }
    DWORD flags = DDBLT_WAIT, effects = 0;
    DDFX fx = {.size = sizeof(fx)};
    BOOL fill = blt_rand(8) == 0, use_source = !fill;
    unsigned rop = 0xcc;
    if (!fill && blt_rand(3) == 0) {
      unsigned v = blt_rand(16);
      rop = (v << 4) | v;
      flags |= DDBLT_ROP;
      fx.rop = (DWORD)rop << 16;
    }
    if (fill) { flags |= DDBLT_COLORFILL; fx.fill = blt_seed; }
    RECT sr = blt_rect(sw, sh, 0);
    BOOL unscaled = blt_rand(2);
    RECT dr = unscaled ? (RECT){0, 0, sr.right - sr.left, sr.bottom - sr.top} : blt_rect(tw, th, blt_rand(3) == 0);
    if (unscaled) {
      LONG ox = (LONG)blt_rand((DWORD)tw + 6) - 3, oy = (LONG)blt_rand((DWORD)th + 6) - 3;
      dr.left += ox; dr.right += ox; dr.top += oy; dr.bottom += oy;
    }
    if (!fill && blt_rand(6) == 0) { effects = 1 + blt_rand(3); effects = (effects & 1 ? 2 : 0) | (effects & 2 ? 4 : 0); flags |= DDBLT_DDFX; fx.effects = effects; }
    DWORD smask = sd->bpp == 8 ? 255 : sd->masks[0] | sd->masks[1] | sd->masks[2];
    DWORD dmask = td->bpp == 8 ? 255 : td->masks[0] | td->masks[1] | td->masks[2];
    BOOL source_key = !fill && blt_rand(4) == 0, dest_key = blt_rand(6) == 0;
    DDKEY sk = {0, 0}, dk = {0, 0};
    if (source_key) {
      DWORD a = w32_dib_raw(sd, (int)blt_rand((DWORD)sw), (int)blt_rand((DWORD)sh)) & smask, b = a + blt_rand(3);
      sk = (DDKEY){a, b};
      if (blt_rand(2)) { flags |= DDBLT_KEYSRCOVERRIDE; fx.srckey = sk; }
      else { assert(KEY(s, DDCKEY_SRCBLT | (b != a ? DDCKEY_COLORSPACE : 0), &sk) == 0); flags |= DDBLT_KEYSRC; }
    }
    if (dest_key) {
      DWORD a = w32_dib_raw(td, (int)blt_rand((DWORD)tw), (int)blt_rand((DWORD)th)) & dmask, b = a + blt_rand(200);
      dk = (DDKEY){a, b};
      if (blt_rand(2)) { flags |= DDBLT_KEYDESTOVERRIDE; fx.destkey = dk; }
      else { assert(KEY(t, DDCKEY_DESTBLT | (b != a ? DDCKEY_COLORSPACE : 0), &dk) == 0); flags |= DDBLT_KEYDEST; }
    }
    RECT clips[4] = {{0, 0, tw, th}};
    DWORD count = 1;
    DD *clipper = 0;
    if (blt_rand(3) == 0) {
      count = 1 + blt_rand(4);
      struct { RGNDATAHEADER h; RECT r[4]; } region = {{32, 1, count, count * sizeof(RECT), {0, 0, 0, 0}}, {{0}}};
      for (DWORD i = 0; i < count; i++) region.r[i] = clips[i] = blt_rect(tw, th, blt_rand(2));
      assert(DirectDrawCreateClipper(0, &clipper, 0) == 0);
      assert(METHOD(clipper, 7, DDRESULT (*)(DD *, RGNDATA *, DWORD))(clipper, (RGNDATA *)&region, 0) == 0);
      assert(METHOD(t, 28, DDRESULT (*)(DD *, DD *))(t, clipper) == 0);
    }
    uint8_t *expected = malloc(td->size), *source = malloc(sd->size);
    assert(expected && source);
    memcpy(expected, td->bits, td->size);
    memcpy(source, sd->bits, sd->size);
    struct w32_dib ref = *td, input = *sd;
    ref.bits = expected;
    input.bits = source;
    blt_reference(&ref, &input, dr, sr, use_source, fill, fx.fill, rop, effects, clips, count,
                  source_key, sk, dest_key, dk);
    DDRESULT r = BLT(t, &dr, fill ? 0 : s, fill ? 0 : &sr, flags, &fx);
    assert(r == 0);
    if (memcmp(td->bits, expected, td->size)) {
      printf("FAIL blt-differential iteration=%u dbpp=%u sbpp=%u d555=%d s555=%d same=%d fill=%d rop=%02x effects=%u "
             "sk=%d dk=%d clips=%u dr=%ld,%ld,%ld,%ld sr=%ld,%ld,%ld,%ld\n", iteration, dbpp, sbpp, d555, s555, same,
             fill, rop, effects, source_key, dest_key, count, (long)dr.left, (long)dr.top, (long)dr.right,
             (long)dr.bottom, (long)sr.left, (long)sr.top, (long)sr.right, (long)sr.bottom);
      abort();
    }
    compared++;
    spans += count;
    free(expected);
    free(source);
    if (clipper) RELEASE(clipper);
    if (!same) RELEASE(s);
    RELEASE(t);
  }
  clean(d);
  printf("PASS blt-differential compared=%u clip_rects=%u\n", compared, spans);
}
/* The cost of one full 640x480 frame through Blt (the Worms front end's
 * per-frame copies): unscaled copy, keyed copy and colour fill. */
static void blt_benchmark(void) {
  DD *d = device();
  static const DWORD depths[2] = {8, 16};
  for (unsigned k = 0; k < 2; k++) {
    DWORD bpp = depths[k];
    DD *s = surface(d, 640, 480, bpp, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY),
       *t = surface(d, 640, 480, bpp, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    authored(s, 1);
    DDKEY key = {pattern(3, 2, 1, bpp), pattern(3, 2, 1, bpp)};
    assert(KEY(s, DDCKEY_SRCBLT, &key) == 0);
    DDFX fill = {.size = sizeof(fill), .fill = 0x21};
    static const char *const names[3] = {"copy", "keyed", "fill"};
    for (unsigned op = 0; op < 3; op++) {
      struct timespec start, end;
      clock_gettime(CLOCK_MONOTONIC, &start);
      for (unsigned i = 0; i < 50; i++)
        assert(BLT(t, 0, op == 2 ? 0 : s, 0, DDBLT_WAIT | (op == 1 ? DDBLT_KEYSRC : 0) | (op == 2 ? DDBLT_COLORFILL : 0),
                   op == 2 ? &fill : 0) == 0);
      clock_gettime(CLOCK_MONOTONIC, &end);
      uint64_t ns = (uint64_t)(end.tv_sec - start.tv_sec) * 1000000000ull + end.tv_nsec - start.tv_nsec;
      printf("BENCH blt_640480x%u_%s_ns=%llu iterations=50\n", bpp, names[op], (unsigned long long)(ns / 50));
    }
    RELEASE(s);
    RELEASE(t);
  }
  clean(d);
}
/* fx-scperf: the exclusive primary's damage and the frame without the
 * DirectDraw lock (trial upd12q: StarCraft 640x480x8, every frame whole,
 * the lock held across the kernel's 8.5 ms average copy). Wine 10.0 ddraw
 * updates the front buffer with the rectangle a Lock/Unlock or Blt changed
 * (dlls/ddraw/surface.c primary_lock, ddraw_surface_update_frontbuffer). */
static unsigned rect_calls, rect_whole, rect_refuse, rect_probe;
/* rect_calls when the rect_probe == 2 frame ran: once that frame returns, the probe thread's waiting
 * Flip may present (rect_calls + 1) before the main thread reads the counter (2026-12-24 sweep). */
static unsigned rect_calls_probe2;
static RECT rect_last;
static DD *probe_surface;
static volatile int probe_done;
static DDRESULT probe_result;
static void *probe_lock(void *arg) {
  (void)arg;
  DDDESC2 desc = {0};
  desc.old.size = sizeof(desc);
  DDRESULT r = LOCK(probe_surface, 0, &desc.old, DDLOCK_WAIT);
  if (!r) {
    desc.old.pixels ? (void)(((uint8_t *)desc.old.pixels)[5 * 640 + 7] = 0x5a) : (void)0;
    r = UNLOCK(probe_surface, 0);
  }
  probe_result = r;
  __atomic_store_n(&probe_done, 1, __ATOMIC_SEQ_CST);
  return 0;
}
static void *probe_flip(void *arg) {
  (void)arg;
  probe_result = FLIP(probe_surface, 0, DDFLIP_WAIT);
  __atomic_store_n(&probe_done, 1, __ATOMIC_SEQ_CST);
  return 0;
}
static void probe_join(pthread_t t) {
  struct timespec limit;
  clock_gettime(CLOCK_REALTIME, &limit);
  limit.tv_sec += 10;
  assert(!pthread_timedjoin_np(t, 0, &limit)); /* a held DirectDraw lock deadlocks here */
}
static DDRESULT damage_frame(const struct dd_lease *l, const struct w32_dib *d,
                             const RECT *r) {
  assert(l->active && l->token == current.token && d->bpp == 8);
  struct dd_device *dev = dd_devices;
  assert(dev && dev->presenting);
  if (rect_refuse) {
    rect_refuse--;
    return DDERR_WASSTILLDRAWING;
  }
  rect_calls++;
  if (r) {
    assert(r->left >= 0 && r->top >= 0 && r->left < r->right && r->top < r->bottom &&
           (DWORD)r->right <= d->width && (DWORD)r->bottom <= d->height);
    rect_last = *r;
  } else {
    rect_whole++;
    rect_last = (RECT){0};
  }
  if (rect_probe == 1) {
    /* Another thread's whole Lock/Unlock completes while this frame is in
     * the kernel; its present leaves the change for the next slot. */
    rect_probe = 0;
    pthread_t t;
    probe_done = 0;
    assert(!pthread_create(&t, 0, probe_lock, 0));
    probe_join(t);
    assert(probe_done && !probe_result && dev->dirty && dev->damage_whole);
  } else if (rect_probe == 2) {
    /* A Flip waits for this frame: the buffer being read is not rotated. */
    rect_probe = 0;
    rect_calls_probe2 = rect_calls;
    pthread_t t;
    probe_done = 0;
    assert(!pthread_create(&t, 0, probe_flip, 0));
    struct timespec pause = {0, 50000000};
    nanosleep(&pause, 0);
    assert(!__atomic_load_n(&probe_done, __ATOMIC_SEQ_CST));
    pthread_detach(t);
  } else if (rect_probe == 3) {
    rect_probe = 0;
    assert(FLIP(probe_surface, 0, DDFLIP_DONOTWAIT) == DDERR_WASSTILLDRAWING);
  }
  return 0;
}
static const struct dd_backend damage_backend = {display, lease,    revoke, lease_poll,
                                                 frame,   palette,  gamma,  clip,
                                                 window,  clock_ns, wait_ns, damage_frame};
static void lock_rect(DD *p, RECT r) {
  DDDESC2 desc = {0};
  desc.old.size = sizeof(desc);
  assert(LOCK(p, &r, &desc.old, DDLOCK_WAIT) == 0);
  memset(desc.old.pixels, 0x33, (size_t)(r.right - r.left));
  assert(UNLOCK(p, &r) == 0);
}
static BOOL same_rect(RECT a, RECT b) {
  return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}
static void damage(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 &&
         SETMODE(d, 640, 480, 8) == 0);
  DD *p = primary(d, 0);
  struct dd_device *dev = dd_devices;
  /* A new primary goes out whole. */
  now += DD_SLOT_NS;
  lock_rect(p, (RECT){10, 20, 110, 70});
  assert(rect_calls == 1 && rect_whole == 1);
  /* The locked rectangle only (Wine primary_lock). */
  now += DD_SLOT_NS;
  lock_rect(p, (RECT){10, 20, 110, 70});
  assert(rect_calls == 2 && same_rect(rect_last, (RECT){10, 20, 110, 70}));
  /* Several changes inside one slot: one frame of their union, from the
   * pacing tick at the next slot. */
  now += DD_SLOT_NS;
  lock_rect(p, (RECT){300, 300, 310, 305});
  assert(rect_calls == 3);
  lock_rect(p, (RECT){5, 400, 25, 410});
  lock_rect(p, (RECT){600, 10, 640, 12});
  assert(rect_calls == 3 && dev->dirty);
  now += DD_SLOT_NS;
  w32_ddraw_tick();
  assert(rect_calls == 4 && same_rect(rect_last, (RECT){5, 10, 640, 410}) && !dev->dirty);
  /* A colour fill: its destination rectangle, clamped to the surface. */
  now += DD_SLOT_NS;
  DDFX fill = {.size = sizeof(fill), .fill = 7};
  RECT fill_rect = {-20, 470, 30, 500};
  assert(BLT(p, &fill_rect, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &fill) == 0);
  assert(rect_calls == 5 && same_rect(rect_last, (RECT){0, 470, 30, 480}));
  /* A whole lock is a whole frame. */
  now += DD_SLOT_NS;
  DDDESC2 desc = {0};
  desc.old.size = sizeof(desc);
  assert(LOCK(p, 0, &desc.old, DDLOCK_WAIT) == 0 && UNLOCK(p, 0) == 0);
  assert(rect_calls == 6 && rect_whole == 2);
  /* A refused frame keeps its rectangle for the next slot. */
  now += DD_SLOT_NS;
  rect_refuse = 1;
  {
    /* Unlock reports the refused frame as before (DDERR_WASSTILLDRAWING). */
    RECT r = {40, 50, 60, 70};
    assert(LOCK(p, &r, &desc.old, DDLOCK_WAIT) == 0);
    assert(UNLOCK(p, &r) == DDERR_WASSTILLDRAWING);
  }
  assert(rect_calls == 6 && dev->dirty && dev->damage_any);
  now += DD_SLOT_NS;
  lock_rect(p, (RECT){100, 100, 101, 101});
  assert(rect_calls == 7 && same_rect(rect_last, (RECT){40, 50, 101, 101}));
  /* At least one whole frame a second. */
  now += DD_WHOLE_REFRESH_NS;
  lock_rect(p, (RECT){1, 1, 2, 2});
  assert(rect_calls == 8 && rect_whole == 3);
  /* The frame runs without the DirectDraw lock: another thread's Lock and
   * Unlock complete meanwhile; their change goes out with the next slot. */
  now += DD_SLOT_NS;
  probe_surface = p;
  rect_probe = 1;
  lock_rect(p, (RECT){8, 8, 16, 16});
  assert(rect_calls == 9 && !dev->presenting && dev->dirty && dev->damage_whole);
  now += DD_SLOT_NS;
  w32_ddraw_tick();
  assert(rect_calls == 10 && rect_whole == 4 && !dev->dirty);
  RELEASE(p);
  /* A flip chain: Flip waits for a frame in the kernel (DDFLIP_WAIT), or
   * returns DDERR_WASSTILLDRAWING (DDFLIP_DONOTWAIT). */
  p = primary(d, 1);
  dev = dd_devices;
  probe_surface = p;
  now += DD_SLOT_NS;
  rect_probe = 3;
  lock_rect(p, (RECT){0, 0, 4, 4});
  assert(rect_calls == 11 && rect_whole == 5); /* a new primary: whole */
  now += DD_SLOT_NS;
  rect_probe = 2;
  lock_rect(p, (RECT){0, 0, 4, 4});
  assert(rect_calls_probe2 == 12);
  struct timespec pause = {0, 1000000};
  for (unsigned i = 0; i < 10000 && !__atomic_load_n(&probe_done, __ATOMIC_SEQ_CST); i++)
    nanosleep(&pause, 0);
  assert(probe_done && !probe_result && rect_calls == 13 && rect_whole == 6); /* the flip: whole */
  RELEASE(p);
  clean(d);
  printf("PASS fx-scperf primary damage: lock rectangle, union per slot, Blt rectangle, "
         "whole for Lock(NULL)/new primary/once a second, kept after a refused frame; "
         "frames=%u whole=%u\n", rect_calls, rect_whole);
  puts("PASS fx-scperf frame without the DirectDraw lock: another thread's Lock/Unlock "
       "completes during a frame, Flip waits for it (DDFLIP_WAIT) or returns "
       "DDERR_WASSTILLDRAWING (DDFLIP_DONOTWAIT)");
}
/* fx-scperf round 2: the kernel's FRAME as display_present.c frame() runs
 * it: the tick clock (CLOCK_MONOTONIC = g_ticks ms), a sleep in 1 ms steps
 * while g_ticks * 1e6 < next_frame, the copy, then next_frame =
 * cvp_present_deadline(completion tick) (vga_presenter.c, copied below).
 * Trial upd12r (StarCraft 640x480x8, 59 frames/s): the game thread's
 * longest call was the FRAME in 161 of 223 gameplay seconds (median 19 ms,
 * max 27 ms), 215 ms a second blocked. */
static uint64_t kernel_next, kernel_copy_ns, kernel_wait_ns, kernel_wait_max;
static unsigned kernel_frames, kernel_waits;
static uint64_t model_deadline(uint64_t now_ns) {
  uint64_t sec = now_ns / 1000000000u;
  uint32_t ns = (uint32_t)(now_ns % 1000000000u);
  unsigned slot = (unsigned)((uint64_t)ns * 60 / 1000000000u) + 1;
  return sec * 1000000000u + ((uint64_t)slot * 1000000000u + 59) / 60;
}
static uint64_t tick_clock(void) { return now / 1000000u * 1000000u; }
static unsigned long cadence_field(const char *line, const char *key) {
  char probe[32];
  snprintf(probe, sizeof(probe), " %s=", key);
  const char *at = strstr(line, probe);
  assert(at);
  return strtoul(at + strlen(probe), 0, 10);
}
static void tick_wait(uint64_t target) {
  uint64_t ms = (target + 999999u) / 1000000u * 1000000u;
  if (ms > now)
    now = ms;
}
static DDRESULT pacing_frame(const struct dd_lease *l, const struct w32_dib *d, const RECT *r) {
  assert(l->active && d->bpp == 8);
  (void)r;
  uint64_t entered = now;
  while (tick_clock() < kernel_next)
    now = tick_clock() + 1000000u; /* task_sleep_ms(1) */
  if (now > entered) {
    kernel_waits++;
    kernel_wait_ns += now - entered;
    if (now - entered > kernel_wait_max)
      kernel_wait_max = now - entered;
  }
  now += kernel_copy_ns;
  kernel_frames++;
  kernel_next = model_deadline(tick_clock());
  return 0;
}
static const struct dd_backend pacing_backend = {display, lease,      revoke,    lease_poll,
                                                 frame,   palette,    gamma,     clip,
                                                 window,  tick_clock, tick_wait, pacing_frame};
/* One second of a game that changes its whole primary every millisecond
 * (StarCraft's 60 FRAME calls a second: Lock(NULL)/Unlock from its loop),
 * the pacing worker's 1 ms tick in between. */
static uint64_t pacing_second(DD *p, uint64_t *blocked_max) {
  uint64_t blocked = 0, end = now + 1000000000u;
  DDDESC2 desc = {0};
  desc.old.size = sizeof(desc);
  while (now < end) {
    now += 1000000u;
    uint64_t before = now;
    assert(LOCK(p, 0, &desc.old, DDLOCK_WAIT) == 0 && UNLOCK(p, 0) == 0);
    blocked += now - before;
    if (now - before > *blocked_max)
      *blocked_max = now - before;
    w32_ddraw_tick();
  }
  return blocked;
}
static void pacing(void) {
  /* The grid is the kernel's: every 60th of a second from each whole
   * second, a frame due from the slot's start. */
  for (uint64_t t = 0; t < 3000000000ull; t += 999983u)
    for (DWORD k = 1; k <= 4; k++) {
      uint64_t next = dd_slot_after(t, k), expect = t;
      for (DWORD j = 0; j < k; j++)
        expect = model_deadline(expect);
      assert(next == expect && next > t);
    }
  assert(dd_slot_after(0, 1) == DD_SLOT_NS);
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 &&
         SETMODE(d, 640, 480, 8) == 0);
  DD *p = primary(d, 0);
  struct dd_device *dev = dd_devices;
  /* The trial's regime: a 3 ms copy that starts late in a slot ends in
   * the next one. */
  now = 7 * 1000000000ull + 15000000u;
  kernel_copy_ns = 3000000u;
  uint64_t blocked_max = 0, blocked = 0;
  for (unsigned s = 0; s < 3; s++)
    blocked += pacing_second(p, &blocked_max);
  printf("TRACE fx-scperf pacing frames=%u kernel_waits=%u kernel_wait_ms=%llu "
         "kernel_wait_max_us=%llu game_blocked_ms_per_s=%llu game_blocked_max_us=%llu\n",
         kernel_frames, kernel_waits, (unsigned long long)(kernel_wait_ns / 1000000u),
         (unsigned long long)(kernel_wait_max / 1000u),
         (unsigned long long)(blocked / 3000000u), (unsigned long long)(blocked_max / 1000u));
  /* No call waits in the kernel's pacing sleep; one frame per slot; the
   * game thread is held only for the copy. */
  assert(kernel_waits == 0 && kernel_wait_ns == 0);
  assert(kernel_frames >= 170 && kernel_frames <= 181);
  assert(blocked_max <= kernel_copy_ns);
  /* The cadence record of the last window. */
  char line[240]; /* CIUKI_DEBUG_WRITE_MAX */
  dev->cadence.start = now - DD_CADENCE_NS; /* a whole window is due */
  DWORD n = dd_cadence_take(line, sizeof(line));
  assert(n && n < sizeof(line) && strlen(line) == n);
  printf("TRACE fx-scperf %s\n", line);
  assert(strstr(line, "[ddraw] cadence window_ms=2000 presents="));
  assert(cadence_field(line, "refused") == 0 && cadence_field(line, "over20") == 0 &&
         cadence_field(line, "max_ms") <= 18 && cadence_field(line, "min_ms") >= 16 &&
         cadence_field(line, "presents") >= 115 && cadence_field(line, "game_max_us") == 3000);
  assert(!dd_cadence_take(line, sizeof(line))); /* the window restarted */
  /* An interval over 20 ms is counted: the game stops changing the screen
   * for 40 ms (frame to frame), then changes it again. */
  now = dev->cadence.last + 40000000u - kernel_copy_ns;
  DDDESC2 desc = {0};
  desc.old.size = sizeof(desc);
  assert(LOCK(p, 0, &desc.old, DDLOCK_WAIT) == 0 && UNLOCK(p, 0) == 0);
  dev->cadence.start = now - DD_CADENCE_NS;
  n = dd_cadence_take(line, sizeof(line));
  printf("TRACE fx-scperf %s\n", line);
  assert(n && strstr(line, " presents=1 ") && strstr(line, " gaps=1 ") &&
         strstr(line, " over20=1 ") && strstr(line, " hist=0/0/0/1/0 "));
  RELEASE(p);
  clean(d);
  printf("PASS fx-scperf pacing on the kernel's grid: no FRAME waits in the kernel's pacing sleep, "
         "one frame per slot, the game held only for the copy; cadence record\n");
}
/* fx-wormsmatch round 2: the pacing worker as native.c's pacing_worker runs
 * it, on this fixture's clock: a pass (w32_ddraw_tick, the record lines,
 * dd_pacing_due), then a sleep until its deadline or a wake. A program call
 * that wakes it (support.c counts wake_word) is followed by a pass at once.
 * Before, the worker slept 1 ms and passed a thousand times a second
 * whatever there was to present (trial upd12r, Worms Armageddon's black
 * screen: 65535.4 ~980/s). */
extern unsigned host_wakes;
static unsigned worker_passes, worker_lines;
static uint64_t worker_at = DD_PACING_IDLE;
static DWORD worker_refuse;
static DDRESULT shown_palette(const struct dd_lease *l, DWORD first, DWORD count, const DWORD *colors) {
  DDRESULT r = palette(l, first, count, colors);
  return r ? r : DD_PALETTE_SHOWN; /* the T23's indexed scanout: the DAC shows it */
}
static DDRESULT worker_frame(const struct dd_lease *l, const struct w32_dib *d, const RECT *r) {
  (void)r;
  assert(l->active && d->bpp == 8);
  if (worker_refuse) {
    worker_refuse--;
    return DDERR_WASSTILLDRAWING; /* the kernel's EBUSY */
  }
  frame_count++;
  return 0;
}
static const struct dd_backend worker_backend = {display, lease,    revoke,  lease_poll,
                                                 frame,   shown_palette, gamma, clip,
                                                 window,  clock_ns, wait_ns, worker_frame};
static unsigned worker_rewaits;
static void worker_pass(void) {
  /* CIUKI_SYS_WAIT_WORD returns at once when the word moved since the
   * worker read it (its own signals during the pass included): another
   * pass, at once. Two in a row at most, never a spin. */
  for (unsigned again = 0;; again++) {
    assert(again < 3);
    uint32_t seen = __atomic_load_n(&dd_pacing_word, __ATOMIC_SEQ_CST);
    __atomic_store_n(&dd_pacing_sleep, 0u, __ATOMIC_SEQ_CST);
    w32_ddraw_tick();
    char line[240]; /* CIUKI_DEBUG_WRITE_MAX */
    worker_lines += !!dd_cadence_take(line, sizeof(line));
    worker_lines += !!dd_frames_take(line, sizeof(line));
    worker_passes++;
    worker_at = dd_pacing_due(now);
    assert(worker_at == DD_PACING_IDLE || worker_at > now); /* never a busy loop */
    if (worker_at != DD_PACING_IDLE)
      __atomic_store_n(&dd_pacing_until, (uint32_t)(worker_at / 1000000u), __ATOMIC_SEQ_CST);
    __atomic_store_n(&dd_pacing_sleep, worker_at != DD_PACING_IDLE ? 1u : 2u, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&dd_pacing_word, __ATOMIC_SEQ_CST) == seen)
      return;
    worker_rewaits++;
  }
}
/* Time moves to TO; the worker makes every pass that falls due on the way. */
static void worker_advance(uint64_t to) {
  while (worker_at != DD_PACING_IDLE && worker_at <= to) {
    if (worker_at > now)
      now = worker_at;
    worker_pass();
  }
  if (to > now)
    now = to;
}
static void worker_woken(unsigned wakes) {
  if (host_wakes != wakes)
    worker_pass();
}
static void touch(DD *p) {
  DDDESC2 desc = {0};
  desc.old.size = sizeof(desc);
  unsigned wakes = host_wakes;
  DWORD refusing = worker_refuse;
  DDRESULT locked = LOCK(p, 0, &desc.old, DDLOCK_WAIT), unlocked = UNLOCK(p, 0);
  /* Unlock reports the frame the kernel refused (scenario 4). */
  assert(!locked && (!unlocked || (unlocked == DDERR_WASSTILLDRAWING && refusing)));
  worker_woken(wakes);
}
static void worker(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 && SETMODE(d, 640, 480, 8) == 0);
  DD *p = primary(d, 0), *pal = 0;
  struct dd_device *dev = dd_devices;
  PALETTEENTRY entries[256];
  for (unsigned i = 0; i < 256; i++)
    entries[i] = (PALETTEENTRY){(uint8_t)i, (uint8_t)i, (uint8_t)i, 0};
  assert(METHOD(d, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
             d, DDPCAPS_8BIT | DDPCAPS_ALLOW256, entries, &pal, 0) == 0);
  now = 5 * 1000000000ull + 3000000u;
  assert(SETPAL(p, pal) == 0);
  worker_pass(); /* dd_native_start */
  /* 1. Trial upd12r's black screen: the game's last frame, then nothing for
   * ten seconds. The worker wakes for the record windows' end and sleeps. */
  touch(p);
  unsigned passes = worker_passes, wakes = host_wakes, frames = frame_count;
  worker_advance(now + 10 * 1000000000ull);
  unsigned idle_passes = worker_passes - passes;
  printf("TRACE fx-wormsmatch pacing worker, nothing to present for 10 s: %u passes, %u wakes, %u frames "
         "(the 1 ms poll: 10000 passes)\n", idle_passes, host_wakes - wakes, frame_count - frames);
  assert(idle_passes <= 3 && worker_at == DD_PACING_IDLE && host_wakes == wakes && worker_lines >= 1);
  /* 2. A program that changes its primary every millisecond for 3 s
   * (StarCraft's Lock/Unlock loop): one frame per 60 Hz slot, the worker
   * at the slots only, no wake per frame (it lingers one slot after a
   * frame it sent). */
  passes = worker_passes;
  wakes = host_wakes;
  frames = frame_count;
  uint64_t end = now + 3 * 1000000000ull;
  while (now < end) {
    worker_advance(now + 1000000u);
    touch(p);
  }
  worker_advance(now + 100000000u);
  unsigned busy_passes = worker_passes - passes, busy_frames = frame_count - frames;
  printf("TRACE fx-wormsmatch pacing worker, the primary changed every 1 ms for 3 s: %u frames, %u passes, "
         "%u wakes (the 1 ms poll: 3000 passes)\n", busy_frames, busy_passes, host_wakes - wakes);
  assert(busy_frames >= 175 && busy_frames <= 182);
  assert(busy_passes <= busy_frames + 8 && host_wakes - wakes <= 4);
  assert(worker_at == DD_PACING_IDLE || !dev->dirty);
  /* 3. A palette fade over a still screen (indexed scanout): SetEntries
   * every 5 ms for 1 s, one DAC load per slot from the latest colours,
   * no frame. */
  worker_advance(now + 3 * 1000000000ull); /* the record windows close */
  DDRESULT (*set)(DD *, DWORD, DWORD, DWORD, PALETTEENTRY *) =
      METHOD(pal, 6, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, PALETTEENTRY *));
  indexed_capture = 1;
  passes = worker_passes;
  wakes = host_wakes;
  frames = frame_count;
  DWORD loads = palette_count;
  for (unsigned step = 0; step < 200; step++) {
    worker_advance(now + 5000000u);
    for (unsigned i = 0; i < 256; i++)
      entries[i].peRed = (uint8_t)(255 - step);
    unsigned before = host_wakes;
    assert(set(pal, 0, 0, 256, entries) == 0);
    worker_woken(before);
  }
  worker_advance(now + 100000000u);
  loads = palette_count - loads;
  printf("TRACE fx-wormsmatch pacing worker, palette fade 200 SetEntries in 1 s: %u DAC loads, %u frames, "
         "%u passes, %u wakes\n", loads, frame_count - frames, worker_passes - passes, host_wakes - wakes);
  assert(frame_count == frames && !dev->palette_pending);
  assert(loads >= 55 && loads <= 62);
  for (unsigned i = 0; i < 256; i++)
    assert((indexed_palette[i] >> 16) == 56); /* the last step's colour */
  assert(worker_passes - passes <= loads + 4);
  indexed_capture = 0;
  /* 4. Refused frames are retried at the next slots, never in a loop. */
  worker_advance(now + 3 * 1000000000ull);
  passes = worker_passes;
  frames = frame_count;
  worker_refuse = 3;
  uint64_t start = now;
  touch(p);
  worker_advance(now + 200000000u);
  printf("TRACE fx-wormsmatch pacing worker, 3 refused frames: %u passes, shown after %llu ms\n",
         worker_passes - passes, (unsigned long long)((dev->cadence.last - start) / 1000000u));
  assert(!worker_refuse && frame_count == frames + 1 && worker_passes - passes <= 8);
  printf("TRACE fx-wormsmatch pacing worker: %u passes in all, %u of them at once after the word moved "
         "during the pass\n", worker_passes, worker_rewaits);
  /* 5. Stopping: a sleeping worker is woken. */
  worker_advance(now + 5 * 1000000000ull);
  assert(worker_at == DD_PACING_IDLE && dd_pacing_sleep == 2);
  wakes = host_wakes;
  dd_pacing_signal(0);
  assert(host_wakes == wakes + 1);
  __atomic_store_n(&dd_pacing_sleep, 0u, __ATOMIC_SEQ_CST);
  RELEASE(pal);
  RELEASE(p);
  clean(d);
  puts("PASS fx-wormsmatch pacing worker: no pass with nothing to present, one per slot while the program "
       "draws, palette loads without frames, refused frames retried per slot, woken to stop");
}
/* fx-wormsflick: Flip with a target override exchanges the front buffer
 * with that target only; without one it rotates the chain. Wine 9.0
 * dlls/ddraw/surface.c ddraw_surface1_Flip and its conformance test
 * dlls/ddraw/tests/ddraw2.c test_flip, which runs on Windows, replayed with
 * the 8-bit indices 1, 2, 3 for its red, green and blue fills. */
static void fill8(DD *s, uint8_t v) {
  DDDESC desc = {.size = sizeof(desc)};
  assert(LOCK(s, 0, &desc, DDLOCK_WAIT) == 0 && desc.pixels);
  memset(desc.pixels, v, (size_t)desc.pitch * desc.height);
  assert(UNLOCK(s, 0) == 0);
}
static uint8_t at8(DD *s, DWORD x, DWORD y) {
  struct dd_surface *o = s->owner;
  return o->dib.bits[y * o->dib.pitch + x];
}
static unsigned flip_override_conformance(void) {
  DD *d = device();
  assert(COOP(d, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0 && SETMODE(d, 640, 480, 8) == 0);
  DD *front = primary(d, 3);
  struct dd_surface *f = front->owner;
  assert(f->count == 3);
  DD *bb[3];
  for (unsigned i = 0; i < 3; i++)
    bb[i] = &f->attached[i]->base.interfaces[0];
  unsigned wrong = 0;
#define EXPECT(s, v) wrong += at8(s, 320, 240) != (v)
  fill8(bb[0], 1); fill8(bb[1], 2); fill8(bb[2], 3);
  assert(FLIP(front, 0, DDFLIP_WAIT) == 0);
  EXPECT(bb[0], 2); EXPECT(bb[1], 3); fill8(bb[2], 1);
  assert(FLIP(front, 0, DDFLIP_WAIT) == 0);
  EXPECT(bb[0], 3); EXPECT(bb[1], 1); fill8(bb[2], 2);
  assert(FLIP(front, 0, DDFLIP_WAIT) == 0);
  EXPECT(bb[0], 1); EXPECT(bb[1], 2); fill8(bb[2], 3);
  assert(FLIP(front, bb[0], DDFLIP_WAIT) == 0);
  EXPECT(bb[1], 2); EXPECT(bb[2], 3); fill8(bb[0], 1);
  assert(FLIP(front, bb[1], DDFLIP_WAIT) == 0);
  EXPECT(bb[0], 1); EXPECT(bb[2], 3); fill8(bb[1], 2);
  assert(FLIP(front, bb[2], DDFLIP_WAIT) == 0);
  EXPECT(bb[0], 1); EXPECT(bb[1], 2);
  /* The override shows the target's buffer: before the last flip the
   * front held 1 (the swap of the second override), bb3 held 3. */
  EXPECT(front, 3);
#undef EXPECT
  RELEASE(front);
  clean(d);
  return wrong;
}
/* DirectX2D's 3-buffer mode as Worms Armageddon's intro runs it:
 * _reDisplayOpenVideo(640, 480, 8, 3, 0) ends with Flip(primary, NULL,
 * DDFLIP_WAIT) (100016F8h) and every _reDisplaySwapBuffers is
 * Flip(primary, back buffer, DDFLIP_WAIT) (100019DFh: mode 3 pushes the
 * back buffer). DXMfc's renderer keeps a change for two frames (the
 * window's +94h/+98h flags: this frame's and the previous frame's
 * redraw), so a change is drawn into both buffers of the swap pair and
 * never again. Eight 16x16 elements change at different rates; every
 * frame shown must show each element's latest state. Returns the stale
 * element-frames seen. */
static unsigned dx2d_dirty_pairs(unsigned *frames_out) {
  DD *first = 0, *dd = 0;
  assert(DirectDrawCreate(0, &first, 0) == 0 && Q(first, &dd_iids[1], &dd) == 0);
  RELEASE(first);
  struct dx2d x = {.dd = dd};
  assert(dx2d_open(&x, 1) == 0);
  uint8_t state[8] = {0}, pending[8] = {0};
  unsigned stale = 0, frames = 0;
  for (unsigned k = 1; k <= 48; k++) {
    for (unsigned e = 0; e < 8; e++)
      if (k % (e + 2) == 0) {
        state[e]++;
        pending[e] = 2; /* this frame and the next */
      }
    DDDESC desc = {.size = sizeof(desc)};
    assert(LOCK(x.back, 0, &desc, DDLOCK_WAIT) == 0);
    for (unsigned e = 0; e < 8; e++) {
      if (!pending[e])
        continue;
      pending[e]--;
      for (unsigned y = 0; y < 16; y++)
        memset((uint8_t *)desc.pixels + (size_t)(100 + y) * desc.pitch + 40 + e * 64, state[e], 16);
    }
    assert(UNLOCK(x.back, 0) == 0);
    assert(FLIP(x.primary, x.back, DDFLIP_WAIT) == 0);
    frames++;
    for (unsigned e = 0; e < 8; e++)
      stale += at8(x.primary, 40 + e * 64 + 8, 108) != state[e];
  }
  struct dd_device *dev = ((struct dd_surface *)x.primary->owner)->device;
  assert(dev->stats.flip_overrides == 48);
  dx2d_close(&x);
  clean(dd);
  *frames_out = frames;
  return stale;
}
static void flip_override(void) {
  unsigned wrong = flip_override_conformance();
  printf("TRACE fx-wormsflick Wine ddraw2 test_flip (Windows-run) replay: %u wrong buffer contents\n", wrong);
  unsigned frames = 0, stale = dx2d_dirty_pairs(&frames);
  printf("TRACE fx-wormsflick DirectX2D 3-buffer swaps, DXMfc two-frame redraw: %u frames, %u stale "
         "element-frames\n", frames, stale);
  assert(!wrong && !stale);
  puts("PASS fx-wormsflick Flip override: front and target exchange their memory, the other back buffers "
       "keep theirs (Windows test_flip); DirectX2D's per-frame Flip(primary, back buffer) shows every change "
       "DXMfc draws into the swap pair");
}
/* fx-wormsflick: the fade as DXMfc runs it on the T23's indexed lease, on
 * the kernel contract: a palette the kernel received before a FRAME is the
 * one that FRAME is shown with (the kernel loads it at the frame's
 * retrace), and with flick_retrace the kernel holds each frame until the
 * panel's next retrace (one every FLICK_PERIOD_NS: 17 ms, so the retrace
 * drifts through every phase of the 60 Hz grid), spends FLICK_COPY_NS on
 * the DAC load and the copy, and answers DD_FRAME_RETRACE. */
#define FLICK_PERIOD_NS 17000000ull
#define FLICK_COPY_NS 2000000ull
static DWORD flick_entry0, flick_frames, flick_mismatch;
static uint64_t flick_base, flick_last_frame, flick_gap_max;
static BOOL flick_retrace;
static DWORD flick_colour(uint8_t n) { return (DWORD)n * 0x010307u & 0xffffffu; }
static DDRESULT flick_palette(const struct dd_lease *l, DWORD first, DWORD count, const DWORD *colors) {
  assert(l->active && first + count <= 256 && colors);
  palette_count++;
  if (!first)
    flick_entry0 = colors[0];
  return DD_PALETTE_SHOWN;
}
static DDRESULT flick_frame(const struct dd_lease *l, const struct w32_dib *d, const RECT *r) {
  (void)r;
  assert(l->active && d->bpp == 8);
  flick_frames++;
  flick_mismatch += flick_entry0 != flick_colour(d->bits[0]);
  if (!flick_retrace)
    return 0;
  uint64_t shown = flick_base + ((now - flick_base) / FLICK_PERIOD_NS + 1) * FLICK_PERIOD_NS;
  if (flick_last_frame && shown - flick_last_frame > flick_gap_max)
    flick_gap_max = shown - flick_last_frame;
  flick_last_frame = shown;
  now = shown + FLICK_COPY_NS;
  return DD_FRAME_RETRACE;
}
static const struct dd_backend flick_backend = {display, lease,    revoke,  lease_poll,
                                                frame,   flick_palette, gamma, clip,
                                                window,  clock_ns, wait_ns, flick_frame};
static void step_fade(DD *pal, DD *primary_surface, uint8_t n) {
  PALETTEENTRY e[256];
  DWORD c = flick_colour(n);
  for (unsigned i = 0; i < 256; i++)
    e[i] = (PALETTEENTRY){(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, 0};
  /* CDxPalette::StepFade -> SetScreenPalette: SetEntries(0, 0, 256), then
   * _reDisplaySetPalette: SetPalette on the primary. */
  assert(METHOD(pal, 6, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, PALETTEENTRY *))(pal, 0, 0, 256, e) == 0);
  assert(SETPAL(primary_surface, pal) == 0);
}
static void wormsflick(void) {
  DD *first = 0, *dd = 0;
  assert(DirectDrawCreate(0, &first, 0) == 0 && Q(first, &dd_iids[1], &dd) == 0);
  RELEASE(first);
  struct dx2d x = {.dd = dd};
  now = 7 * 1000000000ull; /* a whole second: slot 0 starts here */
  assert(dx2d_open(&x, 1) == 0);
  struct dd_device *dev = ((struct dd_surface *)x.primary->owner)->device;
  DD *pal = x.palette[1];
  /* 1. The last change before a present goes with it: after a pause, a
   *    first change loads alone (its slot is due), a second one within the
   *    same slot is pending, and the program presents at once. */
  now += 100000000u;
  step_fade(pal, x.primary, 1);
  DWORD loads = palette_count;
  step_fade(pal, x.primary, 2);
  assert(palette_count == loads && dev->palette_pending); /* within the slot */
  fill8(x.back, 2);
  DWORD mismatched = flick_mismatch;
  assert(FLIP(x.primary, x.back, DDFLIP_WAIT) == 0);
  DWORD last_before_present = flick_mismatch - mismatched;
  printf("TRACE fx-wormsflick last change before a present: frame shown with %s entries\n",
         last_before_present ? "the previous" : "its own");
  assert(!last_before_present && palette_count == loads + 1 && !dev->palette_pending);
  /* 2. The fade: StepFade, draw, Flip; the kernel holds each frame for the
   *    panel's retrace (whatever its phase in the slot). */
  flick_retrace = 1;
  flick_gap_max = flick_last_frame = 0;
  flick_base = now;
  DWORD frames = flick_frames;
  uint64_t start = now;
  for (unsigned n = 3; n < 3 + 120; n++) {
    now += 4000000u; /* DXMfc draws */
    step_fade(pal, x.primary, (uint8_t)n);
    fill8(x.back, (uint8_t)n);
    assert(FLIP(x.primary, x.back, DDFLIP_WAIT) == 0);
  }
  frames = flick_frames - frames;
  uint64_t elapsed = now - start;
  printf("TRACE fx-wormsflick fade of 120 steps with retrace frames: %u frames in %llu ms, longest interval "
         "between shown frames %llu us (panel %llu us), %u frames with another step's entries\n", frames,
         (unsigned long long)(elapsed / 1000000u), (unsigned long long)(flick_gap_max / 1000u),
         (unsigned long long)(FLICK_PERIOD_NS / 1000u), flick_mismatch);
  assert(frames == 120 && !flick_mismatch);
  assert(flick_gap_max == FLICK_PERIOD_NS); /* one frame per refresh, none skipped */
  assert(dev->stats.retrace_frames >= 120 && dev->stats.palette_with_frame >= 120);
  /* The window's records: lease-frames, then lease-sync. */
  char line[240]; /* CIUKI_DEBUG_WRITE_MAX */
  dev->stats.since = now - DD_FRAMES_NS;
  DWORD n = dd_frames_take(line, sizeof(line));
  assert(n && n < sizeof(line));
  printf("TRACE fx-wormsflick %s\n", line);
  n = dd_sync_take(line, sizeof(line));
  assert(n && n < sizeof(line) && strlen(line) == n);
  printf("TRACE fx-wormsflick %s\n", line);
  assert(strstr(line, "[ddraw] lease-sync window_ms=2000 flips=") && strstr(line, " retrace_frames="));
  assert(!dd_sync_take(line, sizeof(line)));
  flick_retrace = 0;
  dx2d_close(&x);
  clean(dd);
  puts("PASS fx-wormsflick palette with its frame: StepFade's SetEntries+SetPalette go with the Flip that "
       "follows them (also the last change before a present), one frame per slot when the kernel holds "
       "frames for the retrace; lease-sync record");
}
static BOOL API com_board_query(DWORD *info) {
  info[0] = 1; info[1] = 4; info[2] = 2; info[3] = 0; return 1;
}
static void *com_board_proc(const char *module, const char *name) {
  assert(!strcmp(module,"opengl32.dll") && !strcmp(name,"gl_board_query"));
  return (void *)com_board_query;
}
static void *com_board_load(const char *name, BOOL *loaded) {
  assert(!strcmp(name,"opengl32.dll")); *loaded = 0; return (void *)1;
}
static void com_activation(void) {
  void *(*saved)(const char *) = dd_wine_proc;
  fake_reset();
  assert(DllCanUnloadNow() == 1);
  void *f = (void *)1;
  assert(DllGetClassObject(&com_classes[0], &com_factory, 0) == (DDRESULT)0x80004003u);
  assert(DllGetClassObject(0, &com_factory, &f) == (DDRESULT)0x80004003u && !f);
  assert(DllGetClassObject(&dd_unknown_iid, &com_factory, &f) == (DDRESULT)0x80040111u && !f);
  assert(DllGetClassObject(&com_classes[0], &dd_iids[0], &f) == D3D_REFUSED && !f);
  host_fail_after = 0;
  assert(DllGetClassObject(&com_classes[0], &com_factory, &f) == DDERR_OUTOFMEMORY && !f);
  host_fail_after = -1;
  for (unsigned cls = 0; cls < 3; cls++) {
    assert(DllGetClassObject(&com_classes[cls], &dd_unknown_iid, &f) == 0 && f);
    void *same = 0;
    assert(((DDRESULT(API *)(void *,const DDGUID *,void **))COM_SLOT(f,0))(f,&com_factory,&same) == 0 && same == f);
    assert(COM_RELEASE(same) == 1);
    assert(((DDRESULT(API *)(void *,BOOL))COM_SLOT(f,4))(f,1) == 0);
    assert(((DDRESULT(API *)(void *,BOOL))COM_SLOT(f,4))(f,0) == 0);
    DD *o = (DD *)1;
    assert(COM_CREATE(f,(void *)1,&dd_unknown_iid,&o) == (DDRESULT)0x80040110u && !o);
    assert(COM_CREATE(f,0,&dd_unknown_iid,0) == (DDRESULT)0x80004003u);
    host_fail_after = 0;
    assert(COM_CREATE(f,0,cls == 2 ? &dd_clipper_iid : &dd_iids[0],&o) == DDERR_OUTOFMEMORY && !o);
    host_fail_after = -1;
    assert(COM_CREATE(f,0,&com_factory,&o) == D3D_REFUSED && !o);
    if (cls == 2) {
      assert(COM_CREATE(f,0,&dd_clipper_iid,&o) == 0);
      DD *identity = 0;
      assert(Q(o,&dd_unknown_iid,&identity) == 0 && identity == o);
      RELEASE(identity);
      assert(METHOD(o,5,DDRESULT(API *)(DD *,DD *,DWORD))(o,0,0) == DDERR(5));
      assert(RELEASE(o) == 0);
    } else for (unsigned gen = 0; gen < 4; gen++) {
      DWORD saved_budget = budget;
      budget = 0;
      assert(COM_CREATE(f,0,&dd_iids[gen],&o) == 0);
      assert(COM_INIT(o,0) == DDERR(563)); /* initialization can be retried */
      budget = saved_budget;
      assert(COOP(o,1,DDSCL_NORMAL) == DDERR(228));
      DDDESC2 mode = {.old.size = gen >= 2 ? sizeof(mode) : sizeof(mode.old)};
      assert(METHOD(o,12,DDRESULT(API *)(DD *,DDDESC *))(o,&mode.old) == DDERR(228));
      DD *identity = 0, *again = 0;
      assert(Q(o,&dd_unknown_iid,&identity) == 0);
      assert(Q(identity,&dd_iids[gen],&again) == 0 && again == o);
      RELEASE(again); RELEASE(identity);
      DDGUID invalid = {0xdeadbeef,0,0,{0}};
      assert(COM_INIT(o,&invalid) == DDERR(561));
      assert(COM_INIT(o,(const DDGUID *)2) == 0);
      assert(COM_INIT(o,0) == DDERR(5));
      assert(COOP(o,1,DDSCL_NORMAL) == 0);
      assert(METHOD(o,12,DDRESULT(API *)(DD *,DDDESC *))(o,&mode.old) == 0 && mode.old.width == 800);
      DD *d7 = 0;
      assert(Q(o,&dd_iids[3],&d7) == 0);
      DD *s = surface(d7,8,8,32,DDSCAPS_OFFSCREENPLAIN|DDSCAPS_SYSTEMMEMORY);
      RELEASE(s); RELEASE(d7);
      assert(RELEASE(o) == 0);
    }
    assert(COM_RELEASE(f) == 0);
    exit_clean();
  }
  /* Querying an uninitialized COM root neither opens Wine nor initializes it. */
  for (unsigned initialized = 0; initialized < 2; initialized++) {
    fake_reset();
    DD *d = 0, *d3d = 0;
    assert(DllGetClassObject(&com_classes[1],&com_factory,&f) == 0);
    assert(COM_CREATE(f,0,&dd_iids[3],&d) == 0); COM_RELEASE(f);
    if (initialized) assert(COM_INIT(d,(const DDGUID *)2) == 0);
    assert(Q(d,&dd_direct3d_iids[3],&d3d) == 0 && !fake_count && !fake_lookups);
    assert(((struct dd_device *)d->owner)->com_pending == !initialized);
    if (!initialized) {
      assert(COOP(d,1,DDSCL_NORMAL) == DDERR(228));
      assert(COM_INIT(d,(const DDGUID *)2) == 0);
    }
    assert(COOP(d,1,DDSCL_NORMAL) == 0);
    RELEASE(d3d); RELEASE(d);
    assert(DllGetClassObject(&com_classes[1],&com_factory,&f) == 0 && f != &fake_factory_object);
    assert(COM_RELEASE(f) == 0); exit_clean();
  }
  /* Selecting a non-display board via COM keeps this IUnknown and must
   * unwind all Wine references on a partial interface acquisition failure. */
  void *(*saved_gl_proc)(const char *,const char *) = dd_gl_proc;
  void *(*saved_gl_load)(const char *,BOOL *) = dd_gl_load;
  dd_gl_proc = com_board_proc; dd_gl_load = com_board_load;
  for (unsigned fail = 0; fail < 2; fail++) {
    fake_reset();
    DD *d = 0, *identity = 0, *primary = device();
    assert(DllGetClassObject(&com_classes[1],&com_factory,&f) == 0);
    assert(COM_CREATE(f,0,&dd_iids[3],&d) == 0); COM_RELEASE(f);
    fake_fail_dd = fail;
    DDRESULT r = COM_INIT(d,&dd_voodoo_guids[0]);
    if (fail) {
      assert(r == D3D_REFUSED && fakes[0].destroyed && fakes[0].refs == 0);
      assert(COOP(d,1,DDSCL_NORMAL) == DDERR(228));
      assert(COM_INIT(d,0) == 0); /* failed bind leaves it retryable */
    } else {
      assert(r == 0 && fakes[0].driver == (uintptr_t)&dd_voodoo_guids[0]);
      assert(Q(d,&dd_unknown_iid,&identity) == 0 && identity->owner == d->owner);
      RELEASE(identity);
      assert(COOP(d,1,DDSCL_NORMAL) == 0);
      assert(COM_INIT(d,0) == DDERR(5));
    }
    RELEASE(d);
    assert(fakes[0].destroyed);
    RELEASE(primary);
    exit_clean();
  }
  dd_gl_proc = saved_gl_proc; dd_gl_load = saved_gl_load;
  dd_wine_proc = saved;
  puts("PASS DirectDraw COM: all classes, generations, initialization, errors, lifetime and Direct3D handover");
}

static void check_d3d_family(DD *root, BOOL modern) {
  struct dd_object *object = root->owner;
  DWORD initial = object->refs;
  for (unsigned gen = 0; gen < 4; gen++) {
    DD *dd = 0;
    assert(Q(root, &dd_iids[gen], &dd) == 0);
    for (unsigned version = 0; version < 4; version++) {
      DD *d3d = (void *)1, *identity = 0, *back = 0;
      DWORD before = object->refs;
      BOOL supported = modern ? version == 3 : version != 3;
      DDRESULT result = Q(dd, &dd_direct3d_iids[version], &d3d);
      if (!supported) {
        assert(result == D3D_REFUSED && !d3d && object->refs == before);
        continue;
      }
      assert(result == 0 && d3d == &object->interfaces[7 + version] && object->refs == before + 1);
      assert(Q(d3d, &dd_unknown_iid, &identity) == 0 && identity == &object->interfaces[0]);
      assert(Q(d3d, &dd_iids[gen], &back) == 0 && back == dd);
      RELEASE(back);
      RELEASE(identity);
      assert(RELEASE(d3d) == before);
    }
    RELEASE(dd);
  }
  assert(object->refs == initial);
}
static void factory_families(void) {
  void *(*saved)(const char *) = dd_wine_proc;
  fake_reset();
  w32_ddraw_direct3d_no_hal(1);
  for (unsigned modern = 0; modern < 2; modern++) {
    DD *d = 0;
    if (modern)
      assert(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
    else
      assert(DirectDrawCreate(0, &d, 0) == 0);
    check_d3d_family(d, modern);
    if (modern) {
      DD *dd4=0,*child=0,*legacy_device=(void *)1;
      assert(Q(d,&dd_iids[2],&dd4)==0);
      child=surface(dd4,8,8,32,DDSCAPS_3DDEVICE|DDSCAPS_SYSTEMMEMORY);
      const DDGUID hal={0x84e63de0,0x46aa,0x11cf,{0x81,0x6f,0,0,0xc0,0x20,0x15,0x6e}};
      assert(Q(child,&hal,&legacy_device)==D3D_REFUSED && !legacy_device && !fake_lookups);
      RELEASE(child); RELEASE(dd4);
    }
    assert(RELEASE(d) == 0);
    void *factory = 0;
    assert(DllGetClassObject(&com_classes[modern], &com_factory, &factory) == 0);
    /* Asking either class for DD7 at activation must not select its D3D family. */
    assert(COM_CREATE(factory, 0, &dd_iids[3], &d) == 0);
    COM_RELEASE(factory);
    assert(((struct dd_device *)d->owner)->com_pending);
    check_d3d_family(d, modern);
    assert(((struct dd_device *)d->owner)->com_pending);
    assert(COM_INIT(d, 0) == 0);
    check_d3d_family(d, modern);
    assert(RELEASE(d) == 0);
  }
  assert(!fake_count && !fake_lookups && !dd_direct3d_proven);
  w32_ddraw_direct3d_no_hal(0);
  dd_wine_proc = saved;
  exit_clean();
  puts("PASS fx-d3dquery factory families: legacy and Ex, COM before/after Initialize, all DD aliases and identities");
}
static void surface_parents(void) {
  for (unsigned gen = 0; gen < 4; gen++) {
    for (unsigned parent_first = 0; parent_first < 2; parent_first++) {
      DD *root = device(), *creator = 0, *s = 0, *alias = 0;
      struct dd_device *d = root->owner;
      assert(COOP(root, 1, DDSCL_NORMAL) == 0);
      assert(Q(root, &dd_iids[gen], &creator) == 0);
      DDDESC2 desc = {.old = {.size = gen >= 2 ? sizeof(desc) : sizeof(desc.old),
          .flags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT, .width = 8, .height = 8,
          .caps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY}};
      BOOL retains = gen >= 2;
      host_fail_after = 0;
      assert(CREATE(creator, &desc.old, &s) == DDERR_OUTOFMEMORY && !s && d->base.refs == 2);
      host_fail_after = 1;
      assert(CREATE(creator, &desc.old, &s) == DDERR_OUTOFMEMORY && !s && d->base.refs == 2 &&
             !d->legacy_surface_pins && !d->surfaces);
      host_fail_after = -1;
      assert(CREATE(creator, &desc.old, &s) == 0);
      assert(d->base.refs == 2u + retains && d->legacy_surface_pins == (DWORD)!retains);
      assert(((struct dd_surface *)s->owner)->parent == (retains ? creator : 0));
      assert(Q(s, &dd_surface_iids[4], &alias) == 0);
      RELEASE(creator);
      if (parent_first)
        assert(RELEASE(root) == (DWORD)retains);
      /* Changing the surface interface does not change its creating parent.
       * GetDDInterface acquires its own public reference, even when only the
       * legacy surface's internal storage pin keeps the root allocated. */
      DD *returned = 0;
      assert(METHOD(alias, 36, DDRESULT (*)(DD *, void **))(alias, (void **)&returned) == 0);
      assert(returned == &d->base.interfaces[3]);
      RELEASE(returned);
      DDDESC2 locked = {.old.size = sizeof(locked)};
      assert(LOCK(alias, 0, &locked.old, DDLOCK_WAIT) == 0 && locked.old.pixels);
      memset(locked.old.pixels, 0x5a, 8 * 8 * 4);
      assert(UNLOCK(alias, 0) == 0);
      RELEASE(alias);
      assert(RELEASE(s) == 0);
      if (!parent_first)
        assert(RELEASE(root) == 0);
      exit_clean();
    }
  }
  puts("PASS fx-d3dquery surface parents: creating interface, private legacy pins, both release orders, GetDDInterface, lock and allocation rollback");
}
static void palette_parents(void) {
  PALETTEENTRY colors[256] = {{0}};
  const DWORD flags = DDPCAPS_8BIT | DDPCAPS_ALLOW256;
  for (unsigned gen = 0; gen < 4; gen++) {
    DD *root = device(), *creator = 0, *palette = 0;
    struct dd_device *d = root->owner;
    assert(COOP(root, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
    assert(SETMODE(root, 640, 480, 8) == 0);
    assert(Q(root, &dd_iids[gen], &creator) == 0 && d->base.refs == 2);
    host_fail_after = 0;
    assert(METHOD(creator, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
        creator, flags, colors, &palette, 0) == DDERR_OUTOFMEMORY && !palette && d->base.refs == 2);
    host_fail_after = -1;
    assert(METHOD(creator, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
        creator, flags, colors, &palette, 0) == 0);
    BOOL retains = gen >= 2;
    assert(((struct dd_palette *)palette->owner)->parent == (retains ? creator : 0));
    assert(d->base.refs == 2u + retains);
    RELEASE(creator);
    assert(RELEASE(root) == (DWORD)retains);
    assert(current.active == (DWORD)retains);
    assert(RELEASE(palette) == 0 && !current.active);
    exit_clean();
  }
  /* The original parent survives cross-root use, even with attachment-only
   * palette ownership and application references released first. */
  DD *a = device(), *a4 = 0, *palette = 0;
  assert(COOP(a, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  assert(SETMODE(a, 640, 480, 8) == 0);
  assert(Q(a, &dd_iids[2], &a4) == 0);
  assert(METHOD(a4, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
      a4, flags, colors, &palette, 0) == 0);
  RELEASE(a4);
  DD *b = device();
  assert(COOP(b, 1, DDSCL_NORMAL) == 0);
  DD *s = surface(b, 8, 8, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
  assert(SETPAL(s, palette) == 0);
  assert(RELEASE(palette) == 1 && RELEASE(a) == 1 && current.active);
  assert(RELEASE(b) == 1);
  assert(RELEASE(s) == 0 && !current.active);
  exit_clean();
  /* A standalone clipper and a factory clipper have no such parent edge. */
  for (unsigned standalone = 0; standalone < 2; standalone++) {
    DD *root = device(), *clipper = 0;
    assert(COOP(root, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
    assert(SETMODE(root, 640, 480, 8) == 0);
    if (standalone)
      assert(DirectDrawCreateClipper(0, &clipper, 0) == 0);
    else
      assert(METHOD(root, 4, DDRESULT (*)(DD *, DWORD, DD **, void *))(root, 0, &clipper, 0) == 0);
    assert(RELEASE(root) == 0 && !current.active && !dd_devices);
    assert(METHOD(clipper, 8, DDRESULT (*)(DD *, DWORD, uintptr_t))(clipper, 0, 1) == 0);
    assert(RELEASE(clipper) == 0);
    exit_clean();
  }
  /* FreeLibrary cleanup breaks creation-time edges before forcing root
   * destruction, also when a palette lives on another root's surface. */
  for (unsigned attached = 0; attached < 2; attached++) {
    DD *parent = device(), *retained = 0;
    assert(COOP(parent, 1, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
    assert(SETMODE(parent, 640, 480, 8) == 0);
    assert(METHOD(parent, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(
        parent, flags, colors, &retained, 0) == 0);
    assert(RELEASE(parent) == 1);
    if (attached) {
      DD *other = device();
      assert(COOP(other, 1, DDSCL_NORMAL) == 0);
      DD *target = surface(other, 8, 8, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
      assert(SETPAL(target, retained) == 0 && RELEASE(retained) == 1);
      assert(RELEASE(other) == 1);
    }
    exit_clean();
    assert(!current.active && !dd_devices);
  }
  puts("PASS fx-d3dquery palette parents: DD1/2 versus DD4/7, allocation failure, last child, cross-root attachment, independent clippers");
}

/* fx-d3dquery: strict private provider, independent storage and failure points. */
struct provider_fake {
  const void *const *vt;
  unsigned refs;
  unsigned magic, kind;
  unsigned width,height;
  uint8_t pixels[320 * 240 * 4];
  struct provider_fake *root;
  struct dd_provider_budget budget;
};
static void pb_destroy(struct provider_fake *);
static unsigned pv_bridge;
static const void *const pb_root_vt[];
static DDRESULT pb_query(void *,const void *,void **);
static unsigned pv_live, pv_roots, pv_views, pv_uploads, pv_downloads, pv_fail, pv_get_version;
/* fx-d3dctx: pv_refuse makes the open answer as ciuki_provider_open does
 * when the GL provider refuses WineD3D (its NO3D root released,
 * DDERR_UNSUPPORTED); pv_opens counts the opens asked. */
static unsigned pv_refuse, pv_opens;
static uint64_t pv_upload_bytes,pv_download_bytes;
static DD *pv_surface;
static struct dd_provider_ops pv_ops;
static pthread_mutex_t pv_gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pv_gate_changed = PTHREAD_COND_INITIALIZER;
static int pv_gate, pv_entered;
static void *pv_lock_thread(void *unused) {
  (void)unused;
  GUARD;
  return 0;
}
static struct provider_fake *pv_checked(void *v, unsigned kind) {
  struct provider_fake *p = v;
  assert(p && p->magic == 0xc10c1u && p->kind == kind);
  return p;
}
static DDRESULT API pv_open(uintptr_t driver, uint32_t modern, const struct dd_provider_budget *budget, void **out) {
  assert(driver == 0 && modern <= 1);
  assert(budget && budget->account && budget->context);
  *out = 0;
  pv_opens++;
  if (pv_refuse) return DDERR_UNSUPPORTED;
  if (pv_fail == 1) return DDERR_OUTOFMEMORY;
  struct provider_fake *p = calloc(1, sizeof(*p)); assert(p);
  p->vt = pb_root_vt; p->refs = 1; p->magic = 0xc10c1u; p->kind = 1; pv_live++; pv_roots++;
  p->budget = *budget;
  *out = p;
  return 0;
}
static void API pv_release(void *v) {
  struct provider_fake *p = v; assert(p && p->magic == 0xc10c1u);
  assert(p->refs); if (--p->refs) return;
  if (p->kind == 6) pb_destroy(p);
  p->magic = 0; pv_live--; if (p->kind == 1) pv_roots--; else pv_views--;
  free(p);
}
static DDRESULT API pv_display(void *v, const struct dd_provider_display *d) {
  pv_checked(v, 1); assert(d->width && d->height && d->bits);
  return pv_fail == 2 ? DDERR_OUTOFMEMORY : 0;
}
static DDRESULT pv_new(void *root, unsigned kind, void **out) {
  pv_checked(root, 1); *out = 0;
  if (pv_fail == 3) return DDERR_OUTOFMEMORY;
  struct provider_fake *p = calloc(1, sizeof(*p)); assert(p);
  p->refs = 1; p->magic = 0xc10c1u; p->kind = kind; p->root = root; pv_live++; pv_views++;
  *out = p; return 0;
}
static DDRESULT API pv_create_surface(void *root, const struct dd_provider_surface *d, void **out) {
  assert(d->bits == 32 && ((d->width == 13 && d->height == 9) || (pv_bridge && d->width == 320 && d->height == 200)));
  assert(d->red == 0xff0000 && d->green == 0xff00 && d->blue == 0xff);
  DDRESULT r = pv_new(root, 2, out);
  if (r >= 0) { ((struct provider_fake *)*out)->width = d->width; ((struct provider_fake *)*out)->height = d->height; }
  return r;
}
static DDRESULT API pv_create_palette(void *root, const struct dd_provider_palette *d, void **out) {
  assert(d->flags & DDPCAPS_8BIT); return pv_new(root, 3, out);
}
static DDRESULT API pv_create_clipper(void *root, const struct dd_provider_clipper *d, void **out) {
  assert(!d->count || d->rectangles); return pv_new(root, 4, out);
}
static DDRESULT API pv_transfer(void *v, uint32_t direction, void *pixels, int32_t pitch,
                                uint32_t row, uint32_t height) {
  struct provider_fake *p = pv_checked(v, 2);
  assert(row == p->width * 4 && height == p->height && pitch >= (int32_t)row);
  pthread_mutex_lock(&pv_gate_lock);
  if (pv_gate) {
    pv_entered = 1;
    pthread_cond_broadcast(&pv_gate_changed);
    while (pv_gate)
      pthread_cond_wait(&pv_gate_changed,&pv_gate_lock);
  }
  pthread_mutex_unlock(&pv_gate_lock);
  /* A real authored call from a different thread must finish while Wine is
   * executing. This detects retaining the DD lock, even though it is recursive. */
  if (pv_surface) {
    assert(((struct dd_surface *)pv_surface->owner)->base.provider_busy);
    assert(((struct dd_surface *)pv_surface->owner)->device->provider_busy);
    pthread_t thread;
    assert(pthread_create(&thread,0,pv_lock_thread,0) == 0);
    assert(pthread_join(thread,0) == 0);
  }
  for (unsigned y = 0; y < height; y++) {
    if (direction == DD_PROVIDER_UPLOAD)
      memcpy(p->pixels + y * row, (uint8_t *)pixels + y * pitch, row);
    else
      memcpy((uint8_t *)pixels + y * pitch, p->pixels + y * row, row);
  }
  if (direction == DD_PROVIDER_UPLOAD) { pv_uploads++; pv_upload_bytes += (uint64_t)row*height; }
  else { pv_downloads++; pv_download_bytes += (uint64_t)row*height; }
  return pv_fail == (direction == DD_PROVIDER_UPLOAD ? 4u : 6u) ? DDERR_OUTOFMEMORY : 0;
}
static DDRESULT API pv_attach(void *v, void *other, uint32_t add) {
  struct provider_fake *p = pv_checked(v, 2);
  assert(add <= 1 && (!add || other));
  if (other) assert(p->root == pv_checked(other,2)->root);
  return pv_fail == 5 ? DDERR_OUTOFMEMORY : 0;
}
static DDRESULT API pv_bind(void *v, uint32_t kind, void *other) {
  struct provider_fake *p = pv_checked(v, 2);
  if (other) assert(pv_checked(other, kind)->root == p->root);
  return pv_fail == 5 ? DDERR_OUTOFMEMORY : 0;
}
static DDRESULT API pv_query(void *v, const void *iid, void **out) {
  assert(v && iid && out);
  if (pv_bridge) return pb_query(v,iid,out);
  *out = 0; return D3D_REFUSED;
}
static DDRESULT API pv_activate(void *root) { pv_checked(root,1); return 0; }
static DDRESULT API pv_keys(void *view,uint32_t flags,const uint32_t *ranges) {
  pv_checked(view,2); assert(ranges && !(flags & ~(DDCKEY_SRCBLT|DDCKEY_DESTBLT))); return 0;
}
static DDRESULT API pv_bound_texture(void *device,uint32_t generation,uint32_t stage,void **out) {
  (void)device; (void)generation; (void)stage; *out=0; return 0;
}
static const struct dd_provider_ops *API pv_get(uint32_t version, uint32_t size) {
  assert(version == DD_PROVIDER_VERSION && size == sizeof(pv_ops));
  pv_get_version++;
  return &pv_ops;
}
static int32_t API pv_drawable(void *root, void *front, void *back) {
  (void)root; (void)front; (void)back; return 1;
}
static int32_t API pv_flip(void *root, void *front, void *back, uint32_t interval) {
  (void)root; (void)front; (void)back; (void)interval; return 1;
}
static int32_t API pv_window(void *root, void *source, uintptr_t window, const int32_t *dest, const int32_t *src) {
  (void)root; (void)source; (void)window; (void)dest; (void)src; return 1;
}
static void *pv_proc(const char *name) {
  assert(!strcmp(name, "ciuki_ddraw_provider")); return pv_get;
}
static DDRESULT pv_view(DD *root, DD *source, void **out) {
  GUARD; return dd_provider_view(root->owner, source, out);
}
static void pv_setup(void) {
  pv_ops = (struct dd_provider_ops){DD_PROVIDER_VERSION, sizeof(pv_ops), pv_open, pv_release,
      pv_display, pv_create_surface, pv_create_palette, pv_create_clipper, pv_transfer,
      pv_attach, pv_bind, pv_query, pv_activate, pv_keys, pv_bound_texture, pv_drawable, pv_flip, pv_window};
  dd_wine_proc = pv_proc;
}
static void provider_resources(void) {
  void *(*saved)(const char *) = dd_wine_proc;
  pv_setup();
  /* Each allocation/creation/bind stage must fail without publishing a view,
   * changing pixels, counts, outstanding Lock/DC, or the display state. */
  for (pv_fail = 1; pv_fail <= 5; pv_fail++) {
    DD *root = device(), *s = surface(root,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
    struct dd_device *d = root->owner;
    struct dd_surface *ss = s->owner;
    DWORD refs = d->base.refs;
    void *v = (void *)1;
    assert(pv_view(root,s,&v) == DDERR_OUTOFMEMORY && !v);
    assert(d->base.refs == refs && ss->base.refs == 1 && !ss->base.provider_busy && !d->provider_busy);
    assert(!d->provider_views && !pv_views && !memcmp(ss->dib.bits,(uint8_t[13*9*4]){0},13*9*4));
    assert(!d->mode_set && !d->coop);
    RELEASE(s); RELEASE(root); assert(!pv_live && !pv_roots); exit_clean();
  }
  pv_fail = 0;
  DD *a = device(), *b = device();
  DD *s = surface(a,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN), *other = surface(b,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
  struct dd_surface *ss = s->owner;
  memset(ss->dib.bits,0x36,ss->dib.size);
  void *v = 0, *again = 0, *wrong = (void *)1;
  assert(pv_view(a,other,&wrong) == DDERR_INVALIDPARAMS && !wrong && !pv_live);
  const void *foreign_vt[3] = {0}; const void *foreign = foreign_vt;
  assert(pv_view(a,(DD *)&foreign,&wrong) == DDERR_INVALIDPARAMS && !wrong);
  pv_surface = s;
  host_fail_after = 0;
  assert(pv_view(a,s,&v) == DDERR_OUTOFMEMORY && !v && pv_roots == 1 && !pv_views);
  host_fail_after = -1;
  assert(pv_view(a,s,&v) == 0 && v && pv_live == 2 && pv_roots == 1);
  unsigned uploads = pv_uploads;
  assert(pv_view(a,s,&again) == 0 && again == v && pv_uploads == uploads);
  struct provider_fake *private = pv_checked(v,2);
  assert(!memcmp(private->pixels,ss->dib.bits,13*9*4));
  memset(private->pixels,0x74,sizeof(private->pixels));
  { GUARD; dd_provider_written(ss); }
  DDDESC2 locked = {.old.size=sizeof(locked)};
  pv_fail = 6;
  assert(LOCK(s,0,&locked.old,DDLOCK_READONLY) == DDERR_OUTOFMEMORY && !ss->locked);
  assert(((uint8_t *)ss->dib.bits)[0] == 0x36); /* failed partial readback is not exposed */
  pv_fail = 0;
  assert(LOCK(s,0,&locked.old,DDLOCK_READONLY) == 0 && ((uint8_t *)locked.old.pixels)[0] == 0x74);
  void *pointer = locked.old.pixels;
  assert(pv_view(a,s,&again) == DDERR_SURFACEBUSY && !again && ss->lock_pointer == pointer);
  assert(UNLOCK(s,0) == 0);
  assert(pv_downloads == 2 && pv_get_version >= 6);
  locked.old.size = sizeof(locked);
  assert(LOCK(s,0,&locked.old,0) == 0); memset(locked.old.pixels,0x19,13*9*4); assert(UNLOCK(s,0) == 0);
  assert(pv_view(a,s,&again) == 0 && again == v && private->pixels[0] == 0x19);
  HDC dc = 0;
  assert(METHOD(s,17,DDRESULT(API *)(DD *,HDC *))(s,&dc) == 0 && dc);
  assert(pv_view(a,s,&again) == DDERR_SURFACEBUSY && !again && ss->dc == dc);
  assert(METHOD(s,26,DDRESULT(API *)(DD *,HDC))(s,dc) == 0);
  assert(COOP(a,1,DDSCL_NORMAL) == 0);
  pv_fail = 2;
  assert(pv_view(a,s,&again) == DDERR_OUTOFMEMORY && !again && pv_roots == 1 && pv_views == 1);
  pv_fail = 0;
  assert(pv_view(a,s,&again) == 0 && again == v && ss->device->hwnd == 1 && ss->device->coop == DDSCL_NORMAL);
  DD *clip = 0; assert(DirectDrawCreateClipper(0,&clip,0) == 0);
  void *ca = 0,*cb = 0;
  assert(pv_view(a,clip,&ca) == 0 && pv_view(b,clip,&cb) == 0 && ca != cb);
  assert(((struct dd_clipper *)clip->owner)->base.refs == 1);
  RELEASE(clip); /* Both provider maps must drop this independent object. */
  assert(pv_views == 1 && pv_roots == 2);
  pv_surface = 0;
  RELEASE(a); RELEASE(b); /* Existing surfaces keep both roots valid. */
  RELEASE(other); RELEASE(s); assert(!pv_live && !pv_views && !pv_roots); exit_clean();
  pv_ops.version++;
  a = device(); s = surface(a,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
  assert(pv_view(a,s,&v) == DDERR_UNSUPPORTED && !v && !pv_live);
  RELEASE(s); RELEASE(a); exit_clean();
  pv_ops.version--;
  pv_ops.size--;
  a = device(); s = surface(a,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
  assert(pv_view(a,s,&v) == DDERR_UNSUPPORTED && !v && !pv_live);
  RELEASE(s); RELEASE(a); exit_clean(); pv_ops.size++;
  DD *legacy = 0, *modern = 0;
  assert(DirectDrawCreate(0,&legacy,0) == 0 && Q(legacy,&dd_iids[3],&modern) == 0);
  s = surface(modern,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
  RELEASE(modern);
  assert(pv_view(legacy,s,&v) == 0 && v);
  RELEASE(legacy); RELEASE(s); assert(!pv_live); exit_clean();
  /* Both public available-memory APIs share the private/staging budget.
   * The strict provider supplies independent reservations, including values
   * too large for DWORD, and cannot make the counters wrap. */
  a = device(); s = surface(a,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
  assert(pv_view(a,s,&v)==0);
  struct provider_fake *root=((struct dd_device *)a->owner)->provider_root;
  struct dd_provider_budget budget=root->budget;
  assert(!budget.account(budget.context,DD_PROVIDER_VIDEO,4096,1));
  assert(!budget.account(budget.context,DD_PROVIDER_SYSMEM,2048,1));
  assert(dd_private_bytes==6144);
  DWORD mc=DDSCAPS_TEXTURE,total=0,free_bytes=0;
  assert(METHOD(a,23,DDRESULT (*)(DD *,const DWORD *,DWORD *,DWORD *))(a,&mc,&total,&free_bytes)==0);
  assert(total==dd_budget && free_bytes==dd_budget-dd_bytes-6144);
  assert(budget.account(budget.context,DD_PROVIDER_VIDEO,UINT64_MAX,1)==DDERR_OUTOFVIDEOMEMORY);
  assert(budget.account(budget.context,DD_PROVIDER_VIDEO,4097,0)==DDERR_INVALIDPARAMS);
  assert(dd_private_bytes==6144);
  DWORD saved_budget=dd_budget;
  dd_budget=dd_bytes+6144;
  dd_provider_written(s->owner);
  DDDESC2 lock={.old.size=sizeof(lock)};
  unsigned downloads=pv_downloads;
  assert(LOCK(s,0,&lock.old,DDLOCK_READONLY)==DDERR_OUTOFVIDEOMEMORY && pv_downloads==downloads);
  assert(dd_storage_available()==0 && dd_private_bytes==6144);
  dd_budget--; assert(dd_storage_available()==0); /* no unsigned wrap after a mode change */
  dd_budget=saved_budget;
  assert(LOCK(s,0,&lock.old,DDLOCK_READONLY)==0 && UNLOCK(s,0)==0);
  assert(dd_private_bytes==6144);
  assert(!budget.account(budget.context,DD_PROVIDER_VIDEO,4096,0));
  assert(!budget.account(budget.context,DD_PROVIDER_SYSMEM,2048,0));
  assert(!dd_private_bytes);
  RELEASE(s); RELEASE(a); assert(!pv_live); exit_clean();
  dd_wine_proc = saved;
  puts("PASS private provider resources: rollback, formats, identity, cross-root clippers, busy and content synchronization");
}
struct pv_async {
  DD *root, *source;
  DDRESULT result;
  void *view;
  unsigned settled;
};
static void *pv_import_thread(void *context) {
  struct pv_async *a = context;
  a->result = pv_view(a->root,a->source,&a->view);
  return 0;
}
static void *pv_settle_thread(void *context) {
  struct pv_async *a = context;
  GUARD;
  dd_provider_settle(a->root->owner);
  __atomic_store_n(&a->settled,1,__ATOMIC_SEQ_CST);
  return 0;
}
static void provider_concurrency(void) {
  void *(*saved)(const char *) = dd_wine_proc;
  pv_setup();
  DD *root = device(), *source = surface(root,13,9,32,DDSCAPS_SYSTEMMEMORY|DDSCAPS_OFFSCREENPLAIN);
  struct dd_device *d = root->owner;
  struct pv_async async = {root,source,DDERR_UNSUPPORTED,0,0};
  pthread_t importer,settler;
  pv_gate = 1;
  assert(pthread_create(&importer,0,pv_import_thread,&async) == 0);
  pthread_mutex_lock(&pv_gate_lock);
  while (!pv_entered) pthread_cond_wait(&pv_gate_changed,&pv_gate_lock);
  pthread_mutex_unlock(&pv_gate_lock);
  assert(pthread_create(&settler,0,pv_settle_thread,&async) == 0);
  while (!__atomic_load_n(&d->provider_waiters,__ATOMIC_SEQ_CST)) sched_yield();
  assert(!__atomic_load_n(&async.settled,__ATOMIC_SEQ_CST));
  assert(d->provider_busy && ((struct dd_surface *)source->owner)->base.provider_busy);
  pthread_mutex_lock(&pv_gate_lock); pv_gate = 0;
  pthread_cond_broadcast(&pv_gate_changed); pthread_mutex_unlock(&pv_gate_lock);
  assert(pthread_join(importer,0) == 0 && pthread_join(settler,0) == 0);
  assert(async.result == 0 && async.view && async.settled && !d->provider_busy && !d->provider_waiters);
  assert(pv_live == 2 && pv_views == 1 && pv_roots == 1);
  RELEASE(source); RELEASE(root); assert(!pv_live); exit_clean(); dd_wine_proc = saved;
  puts("PASS provider concurrency: in-flight transfer pins storage; detach wait releases the authored lock");
}

#include "d3dbridge.inc"
#include "resident_test.inc"
/* fx-d3dctx: the process-use diagnostics of a Direct3D 3-7 process. The
 * QEMU acceptance run a12a86a4 of acc-d3dsav-d3d7 (image a2a28c938ca2fdfd,
 * 6ee6fa421) reached the authored fallback as designed (the GL provider
 * refused WineD3D twice: wined3d_caps_gl_ctx_create's capability context
 * found no nominated Mesa driver, exactly as in the passing D3D8 cases) but
 * its log had neither "direct3d:requested" nor a provider choice: both went
 * with fx-d3dquery round 2 (9fefc6aa5), whose public authored roots open
 * the private Wine provider lazily (provider.c dd_provider_open) instead of
 * handing the object over at QueryInterface. The case replays d3dsav.c
 * run7's calls on that path, then the trial machine's (the provider
 * accepted), a change of choice within a process (bounded), a missing
 * provider module and a transient open failure. */
static void records_reset(void) {
  host_load_records[0] = 0;
  dd_direct3d_requested = dd_provider_choice = 0;
  pv_opens = pv_refuse = pv_fail = 0;
}
static unsigned records_count(const char *record) {
  unsigned n = 0;
  for (const char *p = host_load_records; (p = strstr(p, record)); p += strlen(record))
    n++;
  return n;
}
#define REC_REQUESTED "ddraw.dll/direct3d:requested;"
#define REC_REFUSED "ddraw.dll/direct3d:authored-fallback-gl-refused;"
#define REC_ACCEPTED "ddraw.dll/direct3d:wined3d-gl;"
#define REC_ABSENT "ddraw.dll/direct3d:authored-fallback-no-provider;"
#define REC_NO_HAL "ddraw.dll/direct3d:create-device-no-hal;"
#define ENUM7(d3d) METHOD(d3d, 3, DDRESULT (*)(DD *, void *, void *))(d3d, (void *)no_hal_enum, 0)
#define CREATE7(d3d, target, out) \
  METHOD(d3d, 4, DDRESULT (*)(DD *, const DDGUID *, DD *, void **))(d3d, &pb_hal, target, (void **)(out))
static void direct3d_records(void) {
  void *(*saved)(const char *) = dd_wine_proc;
  pv_setup();
  /* 1. QEMU (run a12a86a4): QueryInterface(IID_IDirect3D7) right after
   * DirectDrawCreateEx, EnumDevices (the first open: refused), the normal
   * level and a 3DDEVICE target (another display: a second open, refused
   * again), CreateDevice DDERR_OUTOFMEMORY. */
  records_reset();
  pv_refuse = 1;
  {
    DD *dd = device(), *d3d = 0, *again = 0, *other = device(), *other_d3d = 0;
    host_fail_after = 0; /* QueryInterface stays allocation-free with its record */
    assert(Q(dd, &dd_direct3d_iids[3], &d3d) == 0);
    host_fail_after = -1;
    assert(!strcmp(host_load_records, REC_REQUESTED) && !pv_opens);
    /* Once per process: the same root again, another root. */
    assert(Q(dd, &dd_direct3d_iids[3], &again) == 0 && again == d3d && RELEASE(again));
    assert(Q(other, &dd_direct3d_iids[3], &other_d3d) == 0);
    assert(!strcmp(host_load_records, REC_REQUESTED));
    no_hal_devices = 0;
    assert(ENUM7(d3d) == 0 && !no_hal_devices && pv_opens == 1);
    assert(!strcmp(host_load_records, REC_REQUESTED REC_REFUSED));
    /* The refusal is final for its display: no second GL attempt. */
    assert(ENUM7(d3d) == 0 && pv_opens == 1);
    assert(COOP(dd, 1, DDSCL_NORMAL) == 0);
    DD *target = surface(dd, 13, 9, 32, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY | DDSCAPS_3DDEVICE);
    void *device3d = (void *)1;
    assert(CREATE7(d3d, target, &device3d) == DDERR_OUTOFMEMORY && !device3d && pv_opens == 2);
    /* The second refusal repeats no record; the other root's neither. */
    assert(ENUM7(other_d3d) == 0 && !no_hal_devices && pv_opens == 3);
    assert(!strcmp(host_load_records, REC_REQUESTED REC_REFUSED REC_NO_HAL));
    RELEASE(target); RELEASE(other_d3d); RELEASE(d3d); RELEASE(other); RELEASE(dd);
    assert(!pv_live); exit_clean();
  }
  /* 2. The trial machine: the provider accepted at the first open; a second
   * device and another root make the same choice and add nothing. */
  records_reset();
  pv_bridge = 1;
  {
    DD *dd = device(), *d3d = 0, *device3d = 0, *other = device(), *other_d3d = 0, *other_device = 0;
    DD *target = surface(dd, 13, 9, 32, DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY);
    DD *other_target = surface(other, 13, 9, 32, DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY);
    assert(Q(dd, &dd_direct3d_iids[3], &d3d) == 0);
    assert(CREATE7(d3d, target, &device3d) == 0 && device3d && pb_devices == 1 && pv_opens == 1);
    assert(!strcmp(host_load_records, REC_REQUESTED REC_ACCEPTED));
    assert(Q(other, &dd_direct3d_iids[3], &other_d3d) == 0);
    assert(CREATE7(other_d3d, other_target, &other_device) == 0 && pb_devices == 2 && pv_opens == 2);
    assert(!strcmp(host_load_records, REC_REQUESTED REC_ACCEPTED));
    RELEASE(other_device); RELEASE(other_target); RELEASE(other_d3d); RELEASE(other);
    RELEASE(device3d); RELEASE(target); RELEASE(d3d); RELEASE(dd);
    assert(!pv_live && !pb_devices); exit_clean();
  }
  /* 3. A choice that changes within the process (a refused root, then an
   * accepted one, and so on) is recorded at each change, at most eight
   * lines: a program that alternates for ever cannot fill the log. */
  records_reset();
  for (unsigned i = 0; i < 12; i++) {
    pv_refuse = !(i & 1);
    DD *dd = device(), *d3d = 0, *device3d = 0;
    DD *target = surface(dd, 13, 9, 32, DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY);
    assert(Q(dd, &dd_direct3d_iids[3], &d3d) == 0);
    DDRESULT r = CREATE7(d3d, target, &device3d);
    assert(pv_refuse ? r == DDERR_OUTOFMEMORY && !device3d : r == 0 && device3d);
    if (device3d) RELEASE(device3d);
    RELEASE(target); RELEASE(d3d); RELEASE(dd);
    assert(!pv_live && !pb_devices); exit_clean();
    unsigned lines = i + 1 < 8 ? i + 1 : 8;
    assert(records_count(REC_REQUESTED) == 1 && records_count(REC_REFUSED) == (lines + 1) / 2 &&
           records_count(REC_ACCEPTED) == lines / 2);
  }
  static const char order[] = REC_REQUESTED REC_REFUSED REC_ACCEPTED REC_REFUSED;
  assert(!strncmp(host_load_records, order, sizeof(order) - 1));
  /* 4. No provider module (wineddraw.dll or its entry missing): the same
   * fallback, its own record. */
  records_reset();
  dd_wine_proc = absent_proc;
  {
    DD *dd = device(), *d3d = 0;
    assert(Q(dd, &dd_direct3d_iids[3], &d3d) == 0);
    no_hal_devices = 0;
    assert(ENUM7(d3d) == 0 && !no_hal_devices && !pv_opens);
    assert(!strcmp(host_load_records, REC_REQUESTED REC_ABSENT));
    RELEASE(d3d); RELEASE(dd); exit_clean();
  }
  /* 5. A transient failure (out of memory at the open) decides nothing and
   * is retried: the open that succeeds records the choice. */
  records_reset();
  dd_wine_proc = pv_proc;
  {
    DD *dd = device(), *d3d = 0, *device3d = 0;
    DD *target = surface(dd, 13, 9, 32, DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY);
    assert(Q(dd, &dd_direct3d_iids[3], &d3d) == 0);
    pv_fail = 1;
    assert(CREATE7(d3d, target, &device3d) == DDERR_OUTOFMEMORY && !device3d && pv_opens == 1);
    assert(!strcmp(host_load_records, REC_REQUESTED));
    pv_fail = 0;
    assert(CREATE7(d3d, target, &device3d) == 0 && device3d && pv_opens == 2);
    assert(!strcmp(host_load_records, REC_REQUESTED REC_ACCEPTED));
    RELEASE(device3d); RELEASE(target); RELEASE(d3d); RELEASE(dd);
    assert(!pv_live && !pb_devices); exit_clean();
  }
  pv_bridge = 0; dd_wine_proc = saved;
  puts("PASS fx-d3dctx Direct3D process records: direct3d:requested once at QueryInterface, the provider choice at "
       "the first open (refused on QEMU, accepted on the trial machine), each later change up to 8 lines, "
       "no provider, transient failures retried");
}
/* fx-d3dsav2d: the program's Blt, Lock and GetDC on a windowed primary
 * while the pacing worker presents it. The normal-level present (surface.c
 * dd_present) marks the primary busy and releases the DirectDraw lock for
 * USER's GetDC, GDI's StretchDIBits and ReleaseDC (here busy_window, a
 * present held until the program has made its call or 300 ms pass). The
 * release suite acc-d3dsav-d3d7-2d (chain20, a4446a3dd) failed there:
 * "RESULT fail stage=normal2d-primary-blt hr=887601ae" (DDERR_SURFACEBUSY)
 * from a Blt with DDBLT_WAIT, the desktop's open animation holding the
 * worker's present. Microsoft, IDirectDrawSurface7::Blt: DDBLT_WAIT
 * "Postpones the DDERR_WASSTILLDRAWING return value if the bitbltter is
 * busy, and returns as soon as the bitblt can be set up or another error
 * occurs"; DDBLT_DONOTWAIT "returns DDERR_WASSTILLDRAWING if the bitbltter
 * is busy". IDirectDrawSurface7::Lock: DDLOCK_WAIT "retries until a lock is
 * obtained", the IDirectDrawSurface7 default. Wine 10.0 has no such state:
 * its front-buffer update runs under the wined3d mutex the next Blt waits
 * for, and wined3d_texture_blt answers WINEDDERR_SURFACEBUSY only for a
 * mapped (locked or GetDC) sub-resource. */
static volatile int busy_presenting, busy_release, busy_done;
static DD *busy_reenter;
static DDRESULT busy_reenter_result;
static uint64_t busy_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static DDRESULT busy_window(uintptr_t hwnd, const struct w32_dib *d, const RECT *rects, DWORD count) {
  assert(hwnd == 1 && count == 2 && rects && d);
  window_count++;
  if (busy_reenter) {
    /* The presenting thread's own USER/GDI call enters DirectDraw again
     * (callback_lifetime's case): never a wait for itself. */
    DDFX fill = {.size = sizeof(fill), .fill = 0x112233};
    busy_reenter_result = BLT(busy_reenter, 0, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &fill);
  }
  __atomic_store_n(&busy_presenting, 1, __ATOMIC_SEQ_CST);
  uint64_t start = busy_ms();
  while (!__atomic_load_n(&busy_release, __ATOMIC_SEQ_CST) && busy_ms() - start < 300) {
    struct timespec pause = {0, 1000000};
    nanosleep(&pause, 0);
  }
  __atomic_store_n(&busy_done, 1, __ATOMIC_SEQ_CST);
  return 0;
}
static const struct dd_backend busywait_backend = {display, lease,    revoke,    lease_poll,
                                                   frame,   palette,  gamma,     clip,
                                                   busy_window, clock_ns, wait_ns, 0};
static void *busy_tick(void *unused) {
  (void)unused;
  w32_ddraw_tick(); /* native.c pacing_worker's pass */
  return 0;
}
/* The worker's present of the dirty primary, held in busy_window. */
static pthread_t busy_begin(struct dd_device *dev) {
  __atomic_store_n(&busy_presenting, 0, __ATOMIC_SEQ_CST);
  __atomic_store_n(&busy_release, 0, __ATOMIC_SEQ_CST);
  __atomic_store_n(&busy_done, 0, __ATOMIC_SEQ_CST);
  dev->dirty = 1;
  if (now < dev->next_frame)
    now = dev->next_frame;
  pthread_t t;
  assert(!pthread_create(&t, 0, busy_tick, 0));
  uint64_t start = busy_ms();
  while (!__atomic_load_n(&busy_presenting, __ATOMIC_SEQ_CST)) {
    assert(busy_ms() - start < 5000);
    sched_yield();
  }
  return t;
}
static void busy_end(pthread_t t) {
  __atomic_store_n(&busy_release, 1, __ATOMIC_SEQ_CST);
  assert(!pthread_join(t, 0));
}
static void *busy_watchdog(void *unused) {
  (void)unused;
  struct timespec limit = {20, 0};
  nanosleep(&limit, 0);
  fputs("FAIL fx-d3dsav2d: a call still waits after 20 s (deadlock)\n", stderr);
  _Exit(3);
}
static void busy_wait(void) {
  pthread_t watchdog;
  assert(!pthread_create(&watchdog, 0, busy_watchdog, 0) && !pthread_detach(watchdog));
  DD *d = device();
  assert(COOP(d, 1, DDSCL_NORMAL) == 0);
  DD *p = primary(d, 0), *clipper = 0;
  assert(DirectDrawCreateClipper(0, &clipper, 0) == 0);
  assert(METHOD(clipper, 8, DDRESULT (*)(DD *, DWORD, uintptr_t))(clipper, 0, 1) == 0);
  assert(METHOD(p, 28, DDRESULT (*)(DD *, DD *))(p, clipper) == 0);
  RELEASE(clipper);
  /* d3dsav.c normal2d: a 64x64 offscreen pattern in the desktop format. */
  DD *s = surface(d, 64, 64, 32, DDSCAPS_OFFSCREENPLAIN);
  DDFX pattern = {.size = sizeof(pattern), .fill = 0x00ff00};
  assert(BLT(s, 0, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &pattern) == 0);
  DDFX fill = {.size = sizeof(fill), .fill = 0x345678};
  assert(BLT(p, 0, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &fill) == 0); /* presented at once */
  struct dd_device *dev = dd_devices;
  struct dd_surface *front = p->owner;
  RECT target = {2, 1, 8, 6};
  /* 1. The fixture's frame: the pattern Blt and the colour fill, both with
   * DDBLT_WAIT, while the worker presents: each waits for the present. */
  pthread_t t = busy_begin(dev);
  DDRESULT hr = BLT(p, &target, s, 0, DDBLT_WAIT, 0);
  int waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
  printf("TRACE fx-d3dsav2d source Blt DDBLT_WAIT during the worker's present: hr=%08x waited=%d\n",
         (unsigned)hr, waited);
  busy_end(t);
  assert(hr == 0 && waited);
  assert(w32_dib_raw(&front->dib, 3, 2) == 0x00ff00);
  t = busy_begin(dev);
  hr = BLT(p, 0, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &fill);
  waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
  printf("TRACE fx-d3dsav2d colour fill DDBLT_WAIT during the worker's present: hr=%08x waited=%d\n",
         (unsigned)hr, waited);
  busy_end(t);
  assert(hr == 0 && waited && w32_dib_raw(&front->dib, 3, 2) == 0x345678);
  /* 2. Without DDBLT_WAIT, or with DDBLT_DONOTWAIT: DDERR_WASSTILLDRAWING
   * at once, the primary untouched. */
  DDFX other = {.size = sizeof(other), .fill = 0x0000ff};
  t = busy_begin(dev);
  hr = BLT(p, 0, 0, 0, DDBLT_COLORFILL | DDBLT_DONOTWAIT, &other);
  waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
  DDRESULT plain = BLT(p, 0, 0, 0, DDBLT_COLORFILL, &other);
  int plain_waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
  busy_end(t);
  assert(hr == DDERR_WASSTILLDRAWING && !waited && plain == DDERR_WASSTILLDRAWING && !plain_waited);
  assert(w32_dib_raw(&front->dib, 3, 2) == 0x345678);
  /* 3. Lock: DDLOCK_WAIT and the IDirectDrawSurface7 default wait;
   * DDLOCK_DONOTWAIT answers DDERR_WASSTILLDRAWING. */
  DWORD lock_flags[3] = {DDLOCK_WAIT, 0, DDLOCK_DONOTWAIT};
  for (unsigned i = 0; i < 3; i++) {
    DDDESC2 desc = {0};
    desc.old.size = sizeof(desc);
    t = busy_begin(dev);
    hr = LOCK(p, 0, &desc.old, lock_flags[i]);
    waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
    printf("TRACE fx-d3dsav2d Lock flags=%08x during the worker's present: hr=%08x waited=%d\n",
           (unsigned)lock_flags[i], (unsigned)hr, waited);
    if (!hr)
      assert(UNLOCK(p, 0) == 0);
    busy_end(t);
    assert(i < 2 ? !hr && waited : hr == DDERR_WASSTILLDRAWING && !waited);
  }
  /* 4. GetDC waits too (an internal Lock). */
  HDC dc = 0;
  t = busy_begin(dev);
  hr = METHOD(p, 17, DDRESULT (*)(DD *, HDC *))(p, &dc);
  waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
  busy_end(t);
  printf("TRACE fx-d3dsav2d GetDC during the worker's present: hr=%08x waited=%d\n", (unsigned)hr, waited);
  assert(!hr && waited && dc);
  assert(METHOD(p, 26, DDRESULT (*)(DD *, HDC))(p, dc) == 0);
  /* 5. The presenting thread's own reentrant call answers at once, as
   * before (DDERR_SURFACEBUSY), never a wait for itself. */
  busy_reenter = p;
  t = busy_begin(dev);
  busy_end(t);
  busy_reenter = 0;
  printf("TRACE fx-d3dsav2d reentrant Blt DDBLT_WAIT from the presenting thread: hr=%08x\n",
         (unsigned)busy_reenter_result);
  assert(busy_reenter_result == DDERR_SURFACEBUSY);
  /* 6. ExitProcess's thread (the other threads terminated, a present
   * possibly left busy): no wait (dd_present_settle's rule). */
  t = busy_begin(dev);
  host_process_exiting = 1;
  hr = BLT(p, 0, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &fill);
  waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
  host_process_exiting = 0;
  busy_end(t);
  assert(hr == DDERR_SURFACEBUSY && !waited);
  /* 7. A locked primary keeps DDERR_SURFACEBUSY for a Blt (Microsoft,
   * Lock remarks; Wine wined3d_texture_blt): unchanged. */
  DDDESC2 locked = {0};
  locked.old.size = sizeof(locked);
  assert(LOCK(p, 0, &locked.old, DDLOCK_WAIT) == 0);
  assert(BLT(p, 0, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &fill) == DDERR_SURFACEBUSY);
  assert(UNLOCK(p, 0) == 0);
  /* 8. The trial machine's path (the GL provider accepted): a source with
   * a provider view goes through provider.c dd_provider_window first, whose
   * ready() refused the busy primary whatever the flags. */
  void *(*saved_proc)(const char *) = dd_wine_proc;
  pv_setup();
  DD *viewed = surface(d, 13, 9, 32, DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN);
  void *view = 0;
  assert(pv_view(d, viewed, &view) == 0 && view && dev->provider_root);
  t = busy_begin(dev);
  hr = BLT(p, &target, viewed, 0, DDBLT_DONOTWAIT, 0);
  waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
  busy_end(t);
  printf("TRACE fx-d3dsav2d provider-view source Blt DDBLT_DONOTWAIT during the worker's present: hr=%08x "
         "waited=%d\n", (unsigned)hr, waited);
  assert(hr == DDERR_WASSTILLDRAWING && !waited);
  t = busy_begin(dev);
  hr = BLT(p, &target, viewed, 0, DDBLT_WAIT, 0);
  waited = __atomic_load_n(&busy_done, __ATOMIC_SEQ_CST);
  busy_end(t);
  printf("TRACE fx-d3dsav2d provider-view source Blt DDBLT_WAIT during the worker's present: hr=%08x waited=%d\n",
         (unsigned)hr, waited);
  assert(hr == 0 && waited);
  RELEASE(viewed);
  RELEASE(s);
  RELEASE(p);
  clean(d);
  assert(!pv_live);
  dd_wine_proc = saved_proc;
  puts("PASS fx-d3dsav2d windowed primary during the worker's present: Blt/Lock/GetDC with WAIT wait for it, "
       "DONOTWAIT and no flag answer DDERR_WASSTILLDRAWING, the presenting thread and the exit thread never wait, "
       "a locked primary stays DDERR_SURFACEBUSY, the provider-view path the same");
}
int main(int argc, char **argv) {
  assert(argc >= 2);
  if (!strcmp(argv[1],"resident")) { resident_ddraw_test(); return 0; }
  if (!strcmp(argv[1], "damage")) {
    w32_ddraw_set_backend(&damage_backend);
    damage();
    return 0;
  }
  if (!strcmp(argv[1], "pacing")) {
    w32_ddraw_set_backend(&pacing_backend);
    pacing();
    return 0;
  }
  if (!strcmp(argv[1], "wormsflick")) {
    w32_ddraw_set_backend(&flick_backend);
    wormsflick();
    return 0;
  }
  if (!strcmp(argv[1], "worker")) { /* fx-wormsmatch round 2 */
    w32_ddraw_set_backend(&worker_backend);
    worker();
    return 0;
  }
  if (!strcmp(argv[1], "busy-wait")) { /* fx-d3dsav2d */
    w32_ddraw_set_backend(&busywait_backend);
    busy_wait();
    return 0;
  }
  w32_ddraw_set_backend(&backend);
  if (!strcmp(argv[1], "com")) com_activation();
  else if (!strcmp(argv[1], "convert555")) convert555_exhaustive();
  else if (!strcmp(argv[1], "indexed")) { assert(argc==4); indexed(argv[2],argv[3]); }
  else if (!strcmp(argv[1],"edid")) edid_modes();
  else if (!strcmp(argv[1],"adapter-identity")) adapter_identity(); /* fx-d3d89 round 2 */
  else if (!strcmp(argv[1],"failed-mode")) failed_mode();
  else if (!strcmp(argv[1],"team17")) team17();
  else if (!strcmp(argv[1],"flip-override")) flip_override();
  else if (!strcmp(argv[1],"caps-class")) caps_class();
  else if (!strcmp(argv[1],"direct3d-no-hal")) direct3d_no_hal();
  else if (!strcmp(argv[1],"direct3d-handover")) direct3d_handover();
  else if (!strcmp(argv[1],"direct3d-records")) direct3d_records(); /* fx-d3dctx */
  else if (!strcmp(argv[1],"public-bridge")) public_bridge_fake();
  else if (!strcmp(argv[1],"provider-resources")) provider_resources();
  else if (!strcmp(argv[1],"provider-concurrency")) provider_concurrency();
  else if (!strcmp(argv[1],"d3d-families")) factory_families();
  else if (!strcmp(argv[1],"surface-parents")) surface_parents();
  else if (!strcmp(argv[1],"palette-parents")) palette_parents();
  else if (!strcmp(argv[1],"window-caps")) window_caps();
  else if (!strcmp(argv[1],"window-caps-generation")) window_caps_generation();
  else if (!strcmp(argv[1], "clipboard")) clipboard_capture();
  else if (!strcmp(argv[1], "games")) {
    assert(argc == 3);
    game_scenes(argv[2]);
  } else if (!strcmp(argv[1], "callback-lifetime"))
    callback_lifetime();
  else if (!strcmp(argv[1], "concurrency"))
    concurrency();
  else if (!strcmp(argv[1], "benchmark")) {
    benchmark();
    blt_benchmark();
  } else if (!strcmp(argv[1], "blt-differential"))
    blt_differential();
  else if (!strcmp(argv[1], "abi"))
    abi();
  else if (!strcmp(argv[1], "state")) {
    assert(argc == 3);
    state(argv[2]);
  } else if (!strcmp(argv[1], "palettes")) {
    palettes();
    palette_batching();
  }
  else if (!strcmp(argv[1], "memory"))
    memory_test();
  else if (!strcmp(argv[1], "windowed"))
    windowed();
  else if (!strcmp(argv[1], "operations"))
    operations();
  else if (!strcmp(argv[1], "exit-private"))
    exit_private();
  else if (!strcmp(argv[1], "exit-terminate"))
    exit_terminate();
  else if (!strcmp(argv[1], "shims"))
    shims();
  else if (!strcmp(argv[1], "frames")) {
    assert(argc == 3);
    frame_cases(argv[2]);
  } else
    abort();
  return 0;
}
