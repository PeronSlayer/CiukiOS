/* f5-11 DirectDraw through its production native adapter (sdk/win32/ddraw/
 * native.c) onto the production USER display seam and the production gdi32
 * engine. Only the desktop and kernel transports are fixtures.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/ddraw/internal.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#define CHECK(x)                                                               \
  do {                                                                         \
    if (!(x)) {                                                                \
      fprintf(stderr, "DDRAW SEAM CHECK %s:%d: %s\n", __FILE__, __LINE__, #x); \
      abort();                                                                 \
    }                                                                          \
  } while (0)
#define METHOD(o, n, signature) ((signature)((o)->vt[n]))
#define RELEASE(o) METHOD(o, 2, DWORD (*)(DD *))(o)
#define COOP(o, h, f)                                                          \
  METHOD(o, 20, DDRESULT (*)(DD *, uintptr_t, DWORD))(o, h, f)
#define SETMODE(o, w, h, b)                                                    \
  METHOD(o, 21, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, DWORD, DWORD))(        \
      o, w, h, b, 60, 0)
#define CREATE(o, desc, out)                                                   \
  METHOD(o, 6, DDRESULT (*)(DD *, const DDDESC *, DD **, void *))(o, desc,     \
                                                                  out, 0)
#define LOCK(o, r, desc, f)                                                    \
  METHOD(o, 25, DDRESULT (*)(DD *, const RECT *, DDDESC *, DWORD, void *))(    \
      o, r, desc, f, 0)
#define UNLOCK(o, r) METHOD(o, 32, DDRESULT (*)(DD *, const void *))(o, r)
#define LOST(o) METHOD(o, 24, DDRESULT (*)(DD *))(o)
#define RESTORE(o) METHOD(o, 27, DDRESULT (*)(DD *))(o)
#define FLIP(o, t, f) METHOD(o, 11, DDRESULT (*)(DD *, DD *, DWORD))(o, t, f)
#define ATTACHED(o, cap, out)                                                  \
  METHOD(o, 12, DDRESULT (*)(DD *, const DWORD *, DD **))(o, cap, out)
struct seam_hooks {
  void (*deactivate)(void);
  void (*regrant)(void);
  void (*hold_user)(int);
  DWORD (*frames)(DWORD *token, DWORD *generation, DWORD *refused);
  DWORD (*lease_token)(void);
  uintptr_t (*cover)(void);
  uint32_t (*pixel)(uintptr_t hwnd, int x, int y);
  void (*mode_prepare)(void);
  void (*alttab_leave)(int keep);
  void (*alttab_back)(int keep);
};
static DD *primary(DD *d, DWORD back) {
  DDDESC2 desc = {0};
  desc.old = (DDDESC){.size = sizeof(desc),
                      .flags = DDSD_CAPS | (back ? DDSD_BACKBUFFERCOUNT : 0),
                      .caps = DDSCAPS_PRIMARYSURFACE |
                              (back ? DDSCAPS_FLIP | DDSCAPS_COMPLEX : 0),
                      .backbuffers = back};
  DD *s = 0;
  DDRESULT r = CREATE(d, &desc.old, &s);
  if (r)
    fprintf(stderr, "CreateSurface primary back=%u: %08x\n", back, (unsigned)r);
  CHECK(!r);
  return s;
}
static void paint(DD *s, uint32_t value, DWORD bytes_per_pixel) {
  DDDESC2 lock = {0};
  lock.old.size = sizeof(lock);
  CHECK(LOCK(s, 0, &lock.old, DDLOCK_WAIT) == 0);
  for (DWORD y = 0; y < lock.old.height; y++)
    for (DWORD x = 0; x < lock.old.width; x++)
      memcpy((uint8_t *)lock.old.pixels + y * lock.old.pitch +
                 x * bytes_per_pixel,
             &value, bytes_per_pixel);
  CHECK(UNLOCK(s, 0) == 0);
}
static volatile int ticking;
void *host_ddraw_keep_exclusive(uintptr_t hwnd) {
  DD *d=0;CHECK(!DirectDrawCreateEx(0,(void **)&d,&dd_iids[3],0));
  CHECK(!COOP(d,hwnd,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
  CHECK(!SETMODE(d,640,480,16));return d;
}
void host_hm9_ddraw_release(void *object) {DD *d=object;CHECK(!COOP(d,0,DDSCL_NORMAL));CHECK(!RELEASE(d));}
void host_ddraw_replace_destroyed(void *old,uintptr_t hwnd) {
  DD *d=host_ddraw_keep_exclusive(hwnd),*previous=old;
  struct dd_device *retired=previous->owner;
  CHECK(!(retired->coop&DDSCL_EXCLUSIVE) && !retired->mode_set);
  CHECK(!RELEASE(previous) && !RELEASE(d));
  w32_ddraw_process_exit();
  puts("PASS fx-t23lease DirectDraw: destroyed exclusive window cannot block the next object");
}
static void *tick_worker(void *unused) {
  (void)unused;
  /* The pacing worker: polls USER's cached lease through dd_sync. */
  for (unsigned i = 0; i < 200; i++)
    w32_ddraw_tick();
  __atomic_store_n(&ticking, 0, __ATOMIC_RELEASE);
  return 0;
}
void host_ddraw_glerror(uintptr_t hwnd, unsigned normal) {
  DD *d = 0;
  CHECK(!DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0));
  CHECK(!COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
  CHECK(!SETMODE(d, 800, 600, 16));
  struct dd_lease l = {0};
  extern void API w32_user_display_poll(uintptr_t, struct dd_lease *);
  w32_user_display_poll(hwnd, &l);
  CHECK(l.active);
  if (normal) CHECK(!COOP(d, hwnd, DDSCL_NORMAL));
  else CHECK(!METHOD(d, 19, DDRESULT (*)(DD *))(d));
  w32_user_display_poll(hwnd, &l);
  CHECK(!l.active);
  CHECK(!COOP(d, hwnd, DDSCL_NORMAL));
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
}
void host_ddraw_seam(uintptr_t hwnd, const struct seam_hooks *h) {
  extern BOOL API IsWindowVisible(uintptr_t);
  DWORD token = 0, generation = 0, refused = 0;
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  /* Half-Life's hidden launcher: default exclusive mode shows/activates it
   * with the display mode, not at the exclusive level (fx-hlreturn: Wine
   * 10.0 ddraw7.c test_window_style, Windows' results; it was shown by
   * SetCooperativeLevel, three seconds before its mode), whereas
   * NOWINDOWCHANGES leaves the caller responsible for that. */
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_NOWINDOWCHANGES) == 0);
  CHECK(!IsWindowVisible(hwnd));
  CHECK(COOP(d, hwnd, DDSCL_NORMAL) == 0);
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  CHECK(!IsWindowVisible(hwnd));
  h->mode_prepare();
  CHECK(SETMODE(d, 640, 480, 16) == 0);
  CHECK(IsWindowVisible(hwnd));
  puts("PASS fx-hlmode DirectDraw SetDisplayMode: delayed prepare and answered timeout retries through production USER");
  CHECK(h->lease_token());
  CHECK(METHOD(d,19,DDRESULT (*)(DD *))(d)==0); /* RestoreDisplayMode */
  /* SetDisplayMode leases through w32_user_display_lease on this thread. */
  CHECK(SETMODE(d, 320, 200, 8) == 0);
  DWORD first = h->lease_token();
  DD *p = primary(d, 1), *back = 0;
  DWORD caps = DDSCAPS_BACKBUFFER;
  CHECK(ATTACHED(p, &caps, &back) == 0);
  DWORD frames = h->frames(&token, &generation, &refused);
  DWORD refused_before=refused;
  paint(back, 0x5a, 1);
  CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  DWORD delivered=h->frames(&token,&generation,&refused);
  if(delivered!=frames+1 || token!=first || refused)
    fprintf(stderr,"DDRAW first flip before=%u after=%u token=%u expected=%u refused_before=%u refused_after=%u\n",
        frames,delivered,token,first,refused_before,refused);
  CHECK(delivered == frames + 1 &&
        token == first && !refused);
  /* The pacing worker reads cached state while the GUI holds the USER lock. */
  paint(p, 0x21, 1);
  __atomic_store_n(&ticking, 1, __ATOMIC_RELEASE);
  h->hold_user(1);
  /* The native adapter passes 32-bit record addresses: a low worker stack. */
  pthread_t thread;
  pthread_attr_t attr;
  void *stack = mmap(0, 1u << 20, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  CHECK(stack != MAP_FAILED && !pthread_attr_init(&attr) &&
        !pthread_attr_setstack(&attr, stack, 1u << 20));
  CHECK(!pthread_create(&thread, &attr, tick_worker, 0));
  for (unsigned i = 0;
       i < 5000 && __atomic_load_n(&ticking, __ATOMIC_ACQUIRE); i++)
    usleep(1000);
  CHECK(!__atomic_load_n(&ticking, __ATOMIC_ACQUIRE));
  h->hold_user(0);
  CHECK(!pthread_join(thread, 0) && !pthread_attr_destroy(&attr));
  munmap(stack, 1u << 20);
  CHECK(h->frames(&token, &generation, &refused) > frames + 1 && !refused);
  /* Deactivation on the owner thread: the next poll loses the surfaces. */
  h->deactivate();
  CHECK(LOST(p) == DDERR_SURFACELOST && LOST(back) == DDERR_SURFACELOST);
  CHECK(RESTORE(p) == DDERR_NOEXCLUSIVEMODE);
  /* Same-mode regrant: a new token; Restore is still required. */
  h->regrant();
  CHECK(h->lease_token() != first);
  CHECK(LOST(p) == DDERR_SURFACELOST && RESTORE(p) == 0 && LOST(back) == 0);
  frames = h->frames(&token, &generation, &refused);
  paint(back, 0x33, 1);
  CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  CHECK(h->frames(&token, &generation, &refused) == frames + 1 &&
        token == h->lease_token() && !refused);
  RELEASE(back);
  RELEASE(p);
  /* Windowed: release the lease, clip lists and publication through USER
   * GetDC/ClientToScreen and gdi32 StretchDIBits into the window surface. */
  CHECK(COOP(d, hwnd, DDSCL_NORMAL) == 0);
  DD *w = primary(d, 0), *clipper = 0;
  CHECK(DirectDrawCreateClipper(0, &clipper, 0) == 0);
  CHECK(METHOD(clipper, 8, DDRESULT (*)(DD *, DWORD, uintptr_t))(clipper, 0,
                                                                  hwnd) == 0);
  CHECK(METHOD(w, 28, DDRESULT (*)(DD *, DD *))(w, clipper) == 0);
  DWORD bytes = 0;
  CHECK(METHOD(clipper, 3, DDRESULT (*)(DD *, RECT *, void *, DWORD *))(
            clipper, 0, 0, &bytes) == 0 &&
        bytes == 32 + 16);
  uintptr_t cover = h->cover();
  CHECK(cover);
  CHECK(METHOD(clipper, 3, DDRESULT (*)(DD *, RECT *, void *, DWORD *))(
            clipper, 0, 0, &bytes) == 0 &&
        bytes == 32 + 4 * 16);
  paint(w, 0x00336699, 4);
  w32_ddraw_tick();
  CHECK(h->pixel(hwnd, 10, 10) == 0x336699);
  RELEASE(clipper);
  RELEASE(w);
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
  printf("TRACE ddraw on USER seam: exclusive lease, flip frames with USER "
         "token, lock-free pacing worker, deactivation loss, same-mode regrant "
         "and Restore, windowed clip list and GDI publication\n");
}
/* fx-hlfix: Half-Life's software renderer (sw.dll) in full screen, as on
 * Windows 98: exclusive cooperative level, the chosen mode, a primary with
 * one back buffer, then Lock/write/Unlock of the back buffer and
 * Flip(DDFLIP_WAIT) per frame. Every frame reaches the lease with the
 * current token through the kernel's own record validator (the USER
 * fixture's display gate), at 640x480x16, 800x600x16 and 800x600x32. */
void host_ddraw_hl(uintptr_t hwnd, const struct seam_hooks *h, DWORD width, DWORD height,
                   DWORD bpp) {
  DWORD token = 0, generation = 0, refused = 0, refused_before = 0;
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  CHECK(SETMODE(d, width, height, bpp) == 0);
  DD *p = primary(d, 1), *back = 0;
  DWORD caps = DDSCAPS_BACKBUFFER;
  CHECK(ATTACHED(p, &caps, &back) == 0);
  DDDESC2 desc = {0};
  desc.old.size = sizeof(desc);
  CHECK(LOCK(back, 0, &desc.old, DDLOCK_WAIT) == 0);
  CHECK(desc.old.width == width && desc.old.height == height);
  CHECK(UNLOCK(back, 0) == 0);
  DWORD frames = h->frames(&token, &generation, &refused_before);
  for (unsigned i = 0; i < 10; i++) {
    paint(back, 0x00102030u + i, bpp / 8);
    CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  }
  CHECK(h->frames(&token, &generation, &refused) == frames + 10 &&
        token == h->lease_token() && refused == refused_before);
  RELEASE(back);
  RELEASE(p);
  CHECK(COOP(d, hwnd, DDSCL_NORMAL) == 0);
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
  printf("TRACE fx-hlfix DirectDraw software renderer %ux%ux%u: exclusive mode, flip chain, "
         "10 frames with the lease token, no refusal\n",
         (unsigned)width, (unsigned)height, (unsigned)bpp);
}
/* fx-hlplay round 2: with the ddraw-555 shim the 16-bit primary is RGB555
 * and every Flip converts it into an RGB565 frame for the lease. That frame
 * was allocated and released per Flip (a W32_VM_ALLOC, its demand-zero
 * faults and a W32_VM_FREE on CiukiOS); it is now kept between frames. */
void host_ddraw_hl555(uintptr_t hwnd, const struct seam_hooks *h) {
  extern void host_shim_mask(uint32_t);           /* tests/host/win32/ddraw/shim.c */
  extern unsigned long host_service_allocations; /* gdi_host.c */
  host_shim_mask(1u << 1); /* W32_SHIM_BIT(W32_SH_DDRAW_555): ciuki/w32_diagnostics.h clashes with unistd.h here */
  DWORD token = 0, generation = 0, refused = 0, refused_before = 0;
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  CHECK(SETMODE(d, 640, 480, 16) == 0);
  DD *p = primary(d, 1), *back = 0;
  DWORD caps = DDSCAPS_BACKBUFFER;
  CHECK(ATTACHED(p, &caps, &back) == 0);
  DWORD frames = h->frames(&token, &generation, &refused_before);
  paint(back, 0x7c00, 2);
  CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0); /* the first conversion frame */
  unsigned long allocations = host_service_allocations;
  for (unsigned i = 0; i < 10; i++) {
    paint(back, 0x0400u + i, 2);
    CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  }
  CHECK(host_service_allocations == allocations);
  CHECK(h->frames(&token, &generation, &refused) == frames + 11 &&
        token == h->lease_token() && refused == refused_before);
  RELEASE(back);
  RELEASE(p);
  CHECK(COOP(d, hwnd, DDSCL_NORMAL) == 0);
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
  host_shim_mask(0);
  printf("TRACE fx-hlplay round 2 DirectDraw RGB555 primary: 10 flips converted to RGB565 with "
         "no allocation per frame\n");
}
/* fx-hlplay round 4: a 640x480x16 mode leased in its own 5:5:5 layout (the
 * desktop's lease event says XRGB1555). The primary and its flip chain have
 * the mode's masks (7C00h/3E0h/1Fh), as on a Windows 98 5:5:5 mode, and
 * GetDisplayMode reports them; every Flip submits the front buffer itself:
 * no conversion frame, no allocation. FRAME_ADDRESS is the fixture's last
 * FRAME record address. */
void host_ddraw_native555(uintptr_t hwnd, const struct seam_hooks *h, DWORD (*frame_address)(void)) {
  extern unsigned long host_service_allocations; /* gdi_host.c */
  DWORD token = 0, generation = 0, refused = 0, refused_before = 0;
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  CHECK(SETMODE(d, 640, 480, 16) == 0);
  DDDESC2 mode = {0};
  mode.old.size = sizeof(mode);
  CHECK(METHOD(d, 12, DDRESULT (*)(DD *, DDDESC *))(d, &mode.old) == 0);
  CHECK(mode.old.pixel.bits == 16 && mode.old.pixel.red == 0x7c00 && mode.old.pixel.green == 0x3e0 &&
        mode.old.pixel.blue == 0x1f);
  DD *p = primary(d, 1), *back = 0;
  DWORD caps = DDSCAPS_BACKBUFFER;
  CHECK(ATTACHED(p, &caps, &back) == 0);
  DDDESC2 lock = {0};
  lock.old.size = sizeof(lock);
  CHECK(LOCK(p, 0, &lock.old, DDLOCK_WAIT) == 0);
  uintptr_t front_bits = (uintptr_t)lock.old.pixels;
  CHECK(lock.old.pixel.red == 0x7c00 && lock.old.pixel.green == 0x3e0 && lock.old.pixel.blue == 0x1f);
  CHECK(UNLOCK(p, 0) == 0);
  CHECK(LOCK(back, 0, &lock.old, DDLOCK_WAIT) == 0);
  uintptr_t back_bits = (uintptr_t)lock.old.pixels;
  CHECK(lock.old.pixel.red == 0x7c00 && UNLOCK(back, 0) == 0);
  DWORD frames = h->frames(&token, &generation, &refused_before);
  paint(back, 0x7c00, 2);
  CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  unsigned long allocations = host_service_allocations;
  for (unsigned i = 0; i < 10; i++) {
    paint(back, 0x0400u + i, 2);
    CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
    DWORD at = frame_address();
    CHECK(at == (DWORD)front_bits || at == (DWORD)back_bits); /* the surface itself */
  }
  CHECK(host_service_allocations == allocations);
  CHECK(h->frames(&token, &generation, &refused) == frames + 11 &&
        token == h->lease_token() && refused == refused_before);
  RELEASE(back);
  RELEASE(p);
  CHECK(COOP(d, hwnd, DDSCL_NORMAL) == 0);
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
  printf("TRACE fx-hlplay round 4 DirectDraw on a 5:5:5 lease: primary and GetDisplayMode report "
         "7C00/3E0/1F, 10 flips submit the surface itself (no conversion, no allocation)\n");
}
/* fx-alttab: StarCraft / Worms Armageddon in full screen (exclusive level,
 * SetDisplayMode, a primary with one back buffer, Flip), then Alt+Tab as the
 * production desktop sends it and the taskbar button. DirectDraw's side:
 * the surfaces are lost while the program is inactive (Restore refused),
 * restored once it is active again, and the next Flip presents with the new
 * token. With DDSCL_NOWINDOWCHANGES USER's lease request says KEEP_WINDOW
 * (the hooks check the request and what the window saw). */
void host_ddraw_alttab(uintptr_t hwnd, const struct seam_hooks *h, int keep) {
  extern BOOL API IsWindowVisible(uintptr_t);
  DWORD token = 0, generation = 0, refused = 0;
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | (keep ? DDSCL_NOWINDOWCHANGES : 0)) == 0);
  CHECK(IsWindowVisible(hwnd) == !!keep); /* a hidden window appears with its mode (fx-hlreturn) */
  CHECK(SETMODE(d, 320, 200, 8) == 0);
  CHECK(IsWindowVisible(hwnd));
  DD *p = primary(d, 1), *back = 0;
  DWORD caps = DDSCAPS_BACKBUFFER;
  CHECK(ATTACHED(p, &caps, &back) == 0);
  paint(back, 0x44, 1);
  CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  DWORD first = h->lease_token();
  h->alttab_leave(keep);
  CHECK(LOST(p) == DDERR_SURFACELOST && LOST(back) == DDERR_SURFACELOST);
  CHECK(RESTORE(p) == DDERR_NOEXCLUSIVEMODE);
  h->alttab_back(keep);
  CHECK(h->lease_token() != first);
  CHECK(RESTORE(p) == 0 && LOST(back) == 0);
  DWORD frames = h->frames(&token, &generation, &refused);
  paint(back, 0x55, 1);
  CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  CHECK(h->frames(&token, &generation, &refused) == frames + 1 &&
        token == h->lease_token() && !refused);
  RELEASE(back);
  RELEASE(p);
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
}
/* A DirectDraw installer model: page changes reuse one cooperative mode,
 * with loss/restore at Alt-Tab. Authored stimuli, no private installer code. */
void host_ddraw_installer(uintptr_t hwnd,const struct seam_hooks *h,DWORD (*address)(void)) {
  DD *d=0,*back=0;
  CHECK(!DirectDrawCreateEx(0,(void **)&d,&dd_iids[3],0));
  CHECK(!COOP(d,hwnd,DDSCL_EXCLUSIVE|DDSCL_FULLSCREEN));
  CHECK(!SETMODE(d,640,480,16));
  DD *p=primary(d,1); DWORD caps=DDSCAPS_BACKBUFFER;
  CHECK(!ATTACHED(p,&caps,&back));
  DWORD held=h->lease_token(),token=0,generation=0,refused=0;
  for (unsigned page=0;page<8;page++) {
    if (page==4) {
      h->alttab_leave(0);
      CHECK(LOST(p)==DDERR_SURFACELOST && LOST(back)==DDERR_SURFACELOST);
      CHECK(RESTORE(p)==DDERR_NOEXCLUSIVEMODE);
      h->alttab_back(0); CHECK(!RESTORE(p));
      CHECK(h->lease_token()!=held); held=h->lease_token();
    }
    CHECK(h->lease_token()==held); /* page changes do not request a mode */
    DWORD before=h->frames(&token,&generation,&refused);
    uint16_t colour=(uint16_t)(0x1821+page*0x103);
    paint(back,colour,2); CHECK(!FLIP(p,0,DDFLIP_WAIT));
    CHECK(h->frames(&token,&generation,&refused)==before+1 && token==held && !refused);
    const uint16_t *pixels=(const uint16_t *)(uintptr_t)address(); CHECK(pixels);
    for (unsigned i=0;i<640*480;i++) CHECK(pixels[i]==colour);
  }
  RELEASE(back); RELEASE(p);
  CHECK(!METHOD(d,19,DDRESULT (*)(DD *))(d));
  struct dd_lease ended={0};
  dd_backend->poll(hwnd,&ended);
  struct dd_device *device=d->owner;
  CHECK(!ended.active && !device->mode_set);
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
  puts("PASS fx-fslife DirectDraw installer model: eight complete page frames, retained token/mode, Alt-Tab lost/restore, one quit restore");
}
/* fx-alttab round 2: Worms Armageddon's shape with fx-wormsplay's window
 * sizing. The cooperative window is a WS_POPUP of the 1024x768 desktop;
 * SetDisplayMode(640, 480, 8) leaves it 0,0-640,480 (Wine 10.0 ddraw.c
 * device_parent_mode_changed). Alt+Tab minimises it with its rectangle
 * kept; the taskbar button gives it back at 0,0 640x480, the mode's size,
 * never the desktop's: Wine 10.0 wined3d swapchain.c
 * wined3d_swapchain_activate places it at the output's origin with the
 * back buffer's size, then sets the mode again (whose WM_DISPLAYCHANGE
 * places it at the mode's rectangle). After the return Restore succeeds,
 * Flip presents with the regranted token and a SetDisplayMode to the same
 * mode leaves the window alone. RECTS receives the window rectangle after
 * SetDisplayMode, while minimised and after the return. */
void host_ddraw_alttab_worms(uintptr_t hwnd, const struct seam_hooks *h, RECT rects[3]) {
  extern BOOL API GetWindowRect(uintptr_t, RECT *);
  extern BOOL API IsWindowVisible(uintptr_t);
  extern BOOL API IsIconic(uintptr_t);
  DWORD token = 0, generation = 0, refused = 0;
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  CHECK(SETMODE(d, 640, 480, 8) == 0);
  CHECK(GetWindowRect(hwnd, &rects[0]));
  DD *p = primary(d, 1), *back = 0;
  DWORD caps = DDSCAPS_BACKBUFFER;
  CHECK(ATTACHED(p, &caps, &back) == 0);
  paint(back, 0x44, 1);
  CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  DWORD first = h->lease_token();
  h->alttab_leave(0);
  CHECK(IsIconic(hwnd) && GetWindowRect(hwnd, &rects[1]));
  CHECK(LOST(p) == DDERR_SURFACELOST && RESTORE(p) == DDERR_NOEXCLUSIVEMODE);
  h->alttab_back(0);
  CHECK(!IsIconic(hwnd) && IsWindowVisible(hwnd) && GetWindowRect(hwnd, &rects[2]));
  CHECK(h->lease_token() != first);
  CHECK(RESTORE(p) == 0 && LOST(back) == 0);
  DWORD frames = h->frames(&token, &generation, &refused);
  paint(back, 0x55, 1);
  CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
  CHECK(h->frames(&token, &generation, &refused) == frames + 1 && token == h->lease_token() && !refused);
  RELEASE(back);
  RELEASE(p);
  /* A program that sets its mode again after the return (no surfaces held):
   * the window already covers it and is left alone. */
  CHECK(SETMODE(d, 640, 480, 8) == 0);
  RECT again;
  CHECK(GetWindowRect(hwnd, &again) && again.left == rects[2].left && again.top == rects[2].top &&
        again.right == rects[2].right && again.bottom == rects[2].bottom);
  CHECK(METHOD(d, 19, DDRESULT (*)(DD *))(d) == 0); /* RestoreDisplayMode */
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
}
/* fx-wormsplay: Worms Armageddon's DirectX2D.dll (wa.exe 483CC0h,
 * _reDisplayOpenVideo(640, 480, 8, ...)) takes the exclusive full-screen
 * level on the program's WAGame frame, a WS_POPUP sized to the 1024x768
 * desktop, then sets 640x480x8. Windows' DirectDraw leaves that window the
 * size of the new mode (Wine 10.0 dlls/ddraw/tests/ddraw1.c
 * test_coop_level_mode_set, run on Windows: GetWindowRect(window) is the new
 * mode right after SetDisplayMode). The object stays exclusive for the
 * caller's front-end checks; host_ddraw_worms_end releases it. */
void *host_ddraw_worms(uintptr_t hwnd, RECT *after) {
  extern BOOL API GetWindowRect(uintptr_t, RECT *);
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  CHECK(SETMODE(d, 640, 480, 8) == 0);
  CHECK(GetWindowRect(hwnd, after));
  /* A second SetDisplayMode to the same mode leaves the window alone. */
  CHECK(SETMODE(d, 640, 480, 8) == 0);
  return d;
}
/* fx-wormsmatch: DirectX2D.dll's presentation as the front end uses it
 * (trial upd12r): an exclusive 640x480x8 primary with one back buffer and a
 * palette on both, every frame drawn into the back buffer (DXMfc's renderer,
 * reBitmapBlitToLFB, GDI text through GetDC on the back buffer) and shown by
 * Flip(DDFLIP_WAIT) (reDisplaySwapBuffers, 100019C0h), a palette fade step
 * every fourth frame (CDxPalette::StepFade); once, a write to the front
 * buffer between two Flips. The [ddraw] lease-frames records follow.
 * fx-wormsmatch round 2: after each Flip the fixture does what the pacing
 * worker does when a record window ends (dd_frames_take, then the line to
 * the log); TOTALS sums the records: [0] lines, [1] flips, [2] frames,
 * [3] palette_sets, [4] dac_loads, [5] front_locks, [6] ticks. */
static DWORD frames_field(const char *line, const char *key) {
  const char *at = strstr(line, key);
  return at ? (DWORD)strtoul(at + strlen(key), 0, 10) : 0;
}
static void frames_take(DWORD *totals) {
  char line[240]; /* CIUKI_DEBUG_WRITE_MAX, the line the worker writes */
  DWORD n;
  while ((n = dd_frames_take(line, sizeof(line)))) {
    printf("%.*s\n", (int)n, line);
    static const char *const keys[] = {" flips=", " frames=", " palette_sets=", " dac_loads=", " front_locks=",
                                       " ticks="};
    totals[0]++;
    for (unsigned k = 0; k < 6; k++)
      totals[k + 1] += frames_field(line, keys[k]);
  }
}
DWORD host_ddraw_worms_frames(uintptr_t hwnd, DWORD frames, DWORD *totals) {
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  CHECK(COOP(d, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) == 0);
  CHECK(SETMODE(d, 640, 480, 8) == 0);
  DD *p = primary(d, 1), *back = 0, *pal = 0;
  DWORD caps = DDSCAPS_BACKBUFFER;
  CHECK(ATTACHED(p, &caps, &back) == 0);
  PALETTEENTRY entries[256];
  for (unsigned i = 0; i < 256; i++)
    entries[i] = (PALETTEENTRY){(uint8_t)i, (uint8_t)i, (uint8_t)i, 0};
  CHECK(METHOD(d, 5, DDRESULT (*)(DD *, DWORD, PALETTEENTRY *, DD **, void *))(d, 0x44, entries, &pal, 0) == 0);
  CHECK(METHOD(p, 31, DDRESULT (*)(DD *, DD *))(p, pal) == 0);
  CHECK(METHOD(back, 31, DDRESULT (*)(DD *, DD *))(back, pal) == 0);
  DWORD flips = 0;
  for (DWORD f = 0; f < frames; f++) {
    DDDESC2 lock = {0};
    lock.old.size = sizeof(lock);
    CHECK(LOCK(back, 0, &lock.old, DDLOCK_WAIT) == 0);
    for (DWORD y = 0; y < lock.old.height; y++)
      memset((uint8_t *)lock.old.pixels + y * lock.old.pitch, (int)(f & 255), lock.old.width);
    CHECK(UNLOCK(back, 0) == 0);
    HDC dc = 0;
    CHECK(METHOD(back, 17, DDRESULT (*)(DD *, HDC *))(back, &dc) == 0 && dc);
    CHECK(METHOD(back, 26, DDRESULT (*)(DD *, HDC))(back, dc) == 0);
    if (!(f % 4)) {
      entries[1].peRed = (uint8_t)(f * 4);
      CHECK(METHOD(pal, 6, DDRESULT (*)(DD *, DWORD, DWORD, DWORD, PALETTEENTRY *))(pal, 0, 1, 1, &entries[1]) == 0);
    }
    CHECK(FLIP(p, 0, DDFLIP_WAIT) == 0);
    flips++;
    if (f == frames / 2) { /* a write to the front buffer between two Flips */
      DDDESC2 front = {0};
      front.old.size = sizeof(front);
      CHECK(LOCK(p, 0, &front.old, DDLOCK_WAIT) == 0);
      *(uint8_t *)front.old.pixels = 7;
      CHECK(UNLOCK(p, 0) == 0);
    }
    frames_take(totals);
  }
  /* The last window, as the worker writes it once it ends (each clock read
   * of this fixture is 20 ms later). */
  DWORD lines = totals[0];
  for (unsigned i = 0; i < 200 && totals[0] == lines; i++)
    frames_take(totals);
  CHECK(totals[0] == lines + 1);
  RELEASE(pal);
  RELEASE(back);
  RELEASE(p);
  CHECK(METHOD(d, 19, DDRESULT (*)(DD *))(d) == 0); /* RestoreDisplayMode */
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
  return flips;
}
void host_ddraw_worms_end(void *p) {
  DD *d = p;
  CHECK(METHOD(d, 19, DDRESULT (*)(DD *))(d) == 0); /* RestoreDisplayMode */
  CHECK(!RELEASE(d));
  w32_ddraw_process_exit();
}
/* fx-ddrawtop: one DirectDraw object driven step by step by the USER side
 * (ddrawtop_test.inc), which checks the window's band after each call. */
void *host_ddraw_object(void) {
  DD *d = 0;
  CHECK(DirectDrawCreateEx(0, (void **)&d, &dd_iids[3], 0) == 0);
  return d;
}
DWORD host_ddraw_coop(void *o, uintptr_t hwnd, DWORD flags) { return COOP((DD *)o, hwnd, flags); }
DWORD host_ddraw_mode(void *o, DWORD w, DWORD h, DWORD bpp) { return SETMODE((DD *)o, w, h, bpp); }
void host_ddraw_free(void *o) {
  CHECK(!RELEASE((DD *)o));
  w32_ddraw_process_exit();
}
/* fx-ddrawtop round 4: the exclusive primary surface (review F6) and the
 * ddraw-windowed shim's device flag (review F4; w32_shim_current sets it from
 * SHIMS.INI at DirectDrawCreate, the fixture sets it directly). */
void *host_ddraw_primary(void *o) { return primary((DD *)o, 0); }
void host_ddraw_surface_free(void *s) { (void)RELEASE((DD *)s); }
void host_ddraw_windowed_shim(void *o, int on) { ((struct dd_device *)((DD *)o)->owner)->windowed_shim = !!on; }
/* Round 8: the DD DC owns a separate DIB. ReleaseDC presents that image
 * through native.c window(), which obtains a USER window DC and blits. */
void host_ddraw_window_dc(void *surface,BOOL publish,uintptr_t hwnd) {
  DD *s=surface;HDC dc=0;
  if (!publish) {
    DD *clipper=0;CHECK(!DirectDrawCreateClipper(0,&clipper,0));
    CHECK(!METHOD(clipper,8,DDRESULT (*)(DD *,DWORD,uintptr_t))(clipper,0,hwnd));
    CHECK(!METHOD(s,28,DDRESULT (*)(DD *,DD *))(s,clipper));RELEASE(clipper);
  }
  CHECK(!METHOD(s,17,DDRESULT (*)(DD *,HDC *))(s,&dc) && dc);
  HBRUSH b=CreateSolidBrush(publish ? RGB(0,0,255) : RGB(32,48,64));CHECK(b);
  HGDIOBJ old=SelectObject(dc,b);CHECK(PatBlt(dc,0,0,12,12,0x00f00021));
  SelectObject(dc,old);CHECK(DeleteObject(b));
  CHECK(!METHOD(s,26,DDRESULT (*)(DD *,HDC))(s,dc));
}
