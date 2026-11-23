/* fx-d3dsav: authored Direct3D 7 and Direct3D 8 acceptance program.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * "d3dsav.exe 7 [frames]" uses DirectDraw 7 + IDirect3D7 (static ddraw.dll
 * import: the loader's automatic Direct3D-client selection binds it to Wine's
 * DirectDraw), "d3dsav.exe 8 [frames]" loads d3d8.dll at run time. Each runs
 * the texture-stage cases a 1998-2001 Direct3D game uses (MODULATE,
 * SELECTARG1/2, ADD, MODULATE2X, BLENDTEXTUREALPHA, alpha blending, alpha
 * test, fog, specular, two-stage multitexture, DXT1 when offered), validates
 * each with ValidateDevice, draws the accepted ones on a worker thread for
 * the requested frames and records the frame timings. Records go to the
 * kernel log ("[user N] [d3dsav] ...", int 0x80 function 2) and to standard
 * output (the H1 adapter). When the GL provider refuses WineD3D (round 2,
 * lead decision 2, as Windows 98 over a display driver without a Direct3D
 * HAL) the process keeps the authored DirectDraw, whose IDirect3D7 enumerates
 * no HAL device and whose CreateDevice answers DDERR_OUTOFMEMORY, and
 * Direct3DCreate8 returns an object whose GetDeviceCaps and CreateDevice
 * answer D3DERR_NOTAVAILABLE: "path=fallback", a pass of the fallback path,
 * never of rendering. "d3dsav.exe 8 [frames] w" renders Direct3D 8 in a
 * captioned window (D3DCAPS2_CANRENDERWINDOWED; fx-glwindow GPU region);
 * full screen, a device offering D3DCAPS2_FULLSCREENGAMMA gets a ramp
 * (SetGammaRamp, read back with GetGammaRamp: "gamma=hardware").
 * "d3dsav.exe 7 [frames] w" (round 3) renders Direct3D 7 in the same window
 * as the DirectX 7 SDK windowed framework does (d3dframe.cpp
 * CreateWindowedBuffers/ShowFrame): DDSCL_NORMAL, a primary surface with a
 * clipper on the window, an offscreen 3DDEVICE render target of the client
 * size and a Blt of it to the client rectangle in screen coordinates.
 * Round 7 (lead decision 3 on round 6): a device that cannot render in a
 * window switches the program to full screen itself, as the DirectX SDK
 * frameworks choose: the DirectX 7 d3denum.cpp marks a device windowed only
 * with DDCAPS2_CANRENDERWINDOWED (its last selection passes take full
 * screen), the DirectX 8 d3dapp.cpp BuildDeviceList sets bCanDoWindowed only
 * with D3DCAPS2_CANRENDERWINDOWED and a confirmed desktop format
 * (CheckDeviceType Windowed TRUE) and creates the device with
 * Windowed = bWindowed. The switch is recorded ("windowed refused ...
 * switch=fullscreen") and the run continues on the same objects full screen
 * ("device8 windowed=0", "RESULT ... windowed=0"). A windowed CreateDevice
 * that fails after the caps allowed it stays a failure (the frameworks fall
 * back to the reference rasterizer there, not to full screen).
 * Round 9 (lead decision 2 on round 8): "d3dsav.exe 7 [frames] [w] c" sets
 * the cooperative level again while the Direct3D 7 device exists, after the
 * rendered frames, as games do on every activation: the same exclusive
 * level (RestoreAllSurfaces, two more Flips: the flip chain bound to the new
 * swapchain) and, where the HAL cannot render windowed (no
 * DDCAPS2_CANRENDERWINDOWED, e.g. a 16 bpp desktop), the normal level and
 * back (Windows answers DD_OK and loses the exclusive surfaces: Wine's
 * conformance tests ddraw7.c test_lost_device/test_coop_level_d3d_state;
 * a frame drawn there, then the exclusive level, the mode, Restore and two
 * Flips). Records "coop7 again ..." and "coop7 normal ..."; a windowed run
 * ignores the switch ("coop7 skipped windowed=1").
 * Round 3 (lead item 0): every run ends with a RESULT line within a bounded
 * time. An unhandled exception (top-level filter, as kernel32's
 * SetUnhandledExceptionFilter runs it before the fault dialog) records
 * "RESULT fail stage=exception code=... address=... last=<stage>", and a
 * watchdog thread records "RESULT fail stage=watchdog last=<stage> ms=..."
 * after 120 s + 500 ms per frame (180 s for the 120-frame acceptance runs)
 * and ends the process: no path waits for a dialog or an unbounded call.
 * COM layouts and vtable slots are those of the DirectX 7/8 SDK headers
 * (checked against Wine 9 include/ddraw.h, d3d.h and d3d8.h by
 * tests/host/win32/d3d9/test_d3dsav.py). */
#include <stdint.h>
#define API __attribute__((stdcall))
#ifndef IMPORT
#define IMPORT __declspec(dllimport)
#endif
typedef uint32_t DWORD;
typedef int32_t HRESULT;
typedef struct { DWORD d1; uint16_t d2, d3; uint8_t d4[8]; } GUID;
struct window_class {
  DWORD style; intptr_t(API *procedure)(uintptr_t,DWORD,uintptr_t,intptr_t); int class_bytes,window_bytes;
  void *instance,*icon,*cursor,*brush; const char *menu,*name;
};
struct message { uintptr_t hwnd; DWORD message; uintptr_t wparam; intptr_t lparam; DWORD time; int32_t x,y; };
IMPORT uint16_t API RegisterClassA(const struct window_class *);
IMPORT uintptr_t API CreateWindowExA(DWORD,const char *,const char *,DWORD,int,int,int,int,uintptr_t,void *,void *,void *);
IMPORT intptr_t API DefWindowProcA(uintptr_t,DWORD,uintptr_t,intptr_t);
IMPORT int API DestroyWindow(uintptr_t);
IMPORT int API PeekMessageA(struct message *,uintptr_t,DWORD,DWORD,DWORD);
IMPORT intptr_t API DispatchMessageA(const struct message *);
IMPORT void API Sleep(DWORD);
IMPORT DWORD API GetTickCount(void);
IMPORT const char *API GetCommandLineA(void);
IMPORT void API ExitProcess(DWORD);
IMPORT void *API CreateThread(void *,DWORD,DWORD (API *)(void *),void *,DWORD,DWORD *);
IMPORT DWORD API WaitForSingleObject(void *,DWORD);
IMPORT int API CloseHandle(void *);
IMPORT void *API GetStdHandle(DWORD);
IMPORT int API WriteFile(void *,const void *,DWORD,DWORD *,void *);
IMPORT void *API LoadLibraryA(const char *);
IMPORT void *API GetProcAddress(void *,const char *);
IMPORT HRESULT API DirectDrawCreateEx(GUID *,void **,const GUID *,void *);
struct point { int32_t x, y; };
struct rect { int32_t left, top, right, bottom; };
IMPORT int API GetClientRect(uintptr_t, struct rect *);
IMPORT int API ClientToScreen(uintptr_t, struct point *);
struct exception_record { DWORD code, flags; void *next; void *address; DWORD count; uintptr_t info[15]; };
struct exception_pointers { struct exception_record *record; void *context; };
typedef int32_t (API *top_filter)(struct exception_pointers *);
IMPORT top_filter API SetUnhandledExceptionFilter(top_filter);
IMPORT void *API GetCurrentProcess(void);
IMPORT int API TerminateProcess(void *, DWORD);
int _fltused; /* MSVC floating-point marker; no C runtime is linked */

/* ---- records ---- */
static char line[256];
static DWORD used;
/* Records come from the main, render and watchdog threads; one line at a
 * time (bounded spin: a thread that faults inside a record cannot block
 * the exception filter's or the watchdog's final line). */
static volatile DWORD record_lock;
/* The last stage entered (CHECK and the explicit STAGE calls): what the
 * watchdog and the exception filter name. */
static const char *volatile stage_name = "start";
#define STAGE(name) (stage_name = (name))
static void put(const char *s) { while (*s && used < sizeof(line) - 2) line[used++] = *s++; }
static void num(DWORD v) {
  char d[12]; int n = 0;
  do d[n++] = (char)('0' + v % 10); while (v /= 10);
  while (n && used < sizeof(line) - 2) line[used++] = d[--n];
}
static void hex(DWORD v) {
  for (int i = 28; i >= 0 && used < sizeof(line) - 2; i -= 4) line[used++] = "0123456789abcdef"[(v >> i) & 15];
}
static void begin(void) {
  for (unsigned spin = 0; __atomic_exchange_n(&record_lock, 1u, __ATOMIC_ACQUIRE) && spin < 200; spin++) Sleep(1);
  used = 0; put("[d3dsav] ");
}
static void end(void) {
  line[used++] = '\n';
  unsigned result; DWORD written;
#ifndef D3DSAV_HOST_HARNESS /* tests/host/win32/d3d9/d3dsav_switch.c: standard output only */
  __asm__ volatile("int $0x80" : "=a"(result) : "a"(2), "b"(line), "c"(used - 1) : "memory", "cc");
#else
  (void)result;
#endif
  void *out = GetStdHandle((DWORD)-11);
  if (out && out != (void *)-1) WriteFile(out, line, used, &written, 0);
  __atomic_store_n(&record_lock, 0u, __ATOMIC_RELEASE);
}
/* The process ends without DLL detach (TerminateProcess on the current
 * process): another thread may hold the loader lock or a DirectDraw lock.
 * ExitProcess only if termination is refused. */
static void finish(DWORD code) {
  TerminateProcess(GetCurrentProcess(), code);
  ExitProcess(code);
}
static void fail(const char *stage, HRESULT hr) {
  begin(); put("RESULT fail stage="); put(stage); put(" hr="); hex((DWORD)hr); end();
  ExitProcess(1);
}
#define CHECK(stage, expr) do { STAGE(stage); HRESULT check_hr = (expr); if (check_hr < 0) fail(stage, check_hr); } while (0)
static int32_t API crashed(struct exception_pointers *p) {
  const struct exception_record *r = p ? p->record : 0;
  begin(); put("RESULT fail stage=exception code="); hex(r ? r->code : 0);
  put(" address="); hex(r ? (DWORD)(uintptr_t)r->address : 0); put(" last="); put(stage_name); end();
  finish(3);
  return 1; /* EXCEPTION_EXECUTE_HANDLER */
}
static DWORD watchdog_ms;
static DWORD API watchdog(void *unused) {
  (void)unused;
  DWORD start = GetTickCount();
  for (;;) {
    Sleep(250);
    DWORD ms = GetTickCount() - start;
    if (ms >= watchdog_ms) {
      begin(); put("RESULT fail stage=watchdog last="); put(stage_name); put(" ms="); num(ms); end();
      finish(4);
    }
  }
}

/* ---- COM ---- */
#define SLOT(obj, i) ((*(void ***)(obj))[i])
#define COM(ret, obj, i, sig, ...) ((ret (API *) sig)SLOT(obj, i))(obj, ##__VA_ARGS__)
/* Clears the pointer first: a released object is never used again (the
 * round 1 fallback released dd7 and close7 then called it: c0000005). */
#define RELEASE(obj) do { void *release_obj = (obj); (obj) = 0; if (release_obj) COM(DWORD, release_obj, 2, (void *)); } while (0)
static const GUID IID_IDirectDraw7 = {0x15e65ec0, 0x3b9c, 0x11d2, {0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b}};
static const GUID IID_IDirect3D7 = {0xf5049e77, 0x4861, 0x11d2, {0xa4, 0x07, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0xa8}};
static const GUID IID_IDirect3DHALDevice = {0x84e63de0, 0x46aa, 0x11cf, {0x81, 0x6f, 0x00, 0x00, 0xc0, 0x20, 0x15, 0x6e}};
/* Window mode for both APIs ("w"): DirectDraw DDSCL_NORMAL + clipper for D3D7, a windowed swapchain for D3D8. */
static unsigned windowed;
/* Round 9: "c", the cooperative level set again with the live D3D7 device. */
static unsigned coop_again;

/* DirectX 7 SDK ddraw.h / d3dtypes.h / d3dcaps.h layouts (i386). */
struct pixel_format { DWORD size, flags, fourcc, bits, r, g, b, a; };                  /* DDPIXELFORMAT, 32 */
struct caps2 { DWORD caps, caps2, caps3, caps4; };                                     /* DDSCAPS2, 16 */
struct surface_desc {                                                                    /* DDSURFACEDESC2, 124 */
  DWORD size, flags, height, width; int32_t pitch; DWORD back_buffers, mipmaps, alpha_depth, reserved;
  void *surface; DWORD color_keys[8]; struct pixel_format format; struct caps2 caps; DWORD stage;
};
struct device_desc7 { DWORD dev_caps, line[14], tri[14], render_depth, z_depth, min_w, min_h, max_w, max_h,
  max_repeat, max_aspect, max_aniso; float guard[4], extents; DWORD stencil, fvf, texture_op_caps;
  uint16_t max_stages, max_textures; DWORD max_lights; float max_w_value; GUID guid;
  uint16_t clip_planes, blend_matrices; DWORD vertex_caps, reserved[4]; };          /* D3DDEVICEDESC7, 236 */
struct viewport7 { DWORD x, y, width, height; float min_z, max_z; };
struct ddcaps7 { DWORD size, caps, caps2, rest[92]; };                                  /* DDCAPS_DX7, 380 */
struct tlvertex { float x, y, z, rhw; DWORD color, specular; float u, v; };            /* D3DTLVERTEX, 32 */
_Static_assert(sizeof(struct surface_desc) == 124, "DDSURFACEDESC2");
_Static_assert(sizeof(struct device_desc7) == 236, "D3DDEVICEDESC7");
_Static_assert(__builtin_offsetof(struct device_desc7, texture_op_caps) == 180, "D3DDEVICEDESC7.dwTextureOpCaps");
_Static_assert(sizeof(struct tlvertex) == 32, "D3DTLVERTEX");
_Static_assert(sizeof(struct ddcaps7) == 380, "DDCAPS_DX7");
/* Direct3D 8 (d3d8types.h / d3d8caps.h). */
struct present8 { DWORD width, height, format, count, multisample, swap, window, windowed, auto_depth, depth_format,
  flags, refresh, interval; };                                                         /* D3DPRESENT_PARAMETERS, 52 */
struct caps8 { DWORD words[53]; };                                                       /* D3DCAPS8, 212 */
struct locked8 { int32_t pitch; void *bits; };
struct mode8 { DWORD width, height, refresh, format; };                                 /* D3DDISPLAYMODE, 16 */
_Static_assert(sizeof(struct mode8) == 16, "D3DDISPLAYMODE");
_Static_assert(sizeof(struct present8) == 52 && sizeof(struct caps8) == 212, "D3D8 records");
enum { CAPS8_RASTER = 9, CAPS8_TEXTURE_OP = 36, CAPS8_STAGES = 37, CAPS8_TEXTURES = 38, CAPS8_CAPS2 = 3 };

/* Shared render states and stage states (identical values in d3d7 and d3d8). */
enum { RS_ALPHATESTENABLE = 15, RS_SRCBLEND = 19, RS_DESTBLEND = 20, RS_ALPHAREF = 24, RS_ALPHAFUNC = 25,
  RS_ALPHABLENDENABLE = 27, RS_FOGENABLE = 28, RS_SPECULARENABLE = 29, RS_FOGCOLOR = 34, RS_LIGHTING = 137 };
enum { TSS_COLOROP = 1, TSS_COLORARG1, TSS_COLORARG2, TSS_ALPHAOP, TSS_ALPHAARG1, TSS_ALPHAARG2 };
enum { TOP_DISABLE = 1, TOP_SELECTARG1, TOP_SELECTARG2, TOP_MODULATE, TOP_MODULATE2X, TOP_MODULATE4X, TOP_ADD,
  TOP_BLENDTEXTUREALPHA = 13 };
enum { TA_DIFFUSE = 0, TA_CURRENT = 1, TA_TEXTURE = 2 };
#define FOURCC_DXT1 0x31545844u

struct stage_case {
  const char *name; DWORD color, carg1, carg2, alpha, aarg1, aarg2;
  unsigned texture; /* 0 RGB565, 1 ARGB4444, 2 DXT1 */
  unsigned blend, alpha_test, fog, specular, stage1;
};
static const struct stage_case cases[] = {
  {"modulate", TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, 0, 0, 0, 0, 0, 0},
  {"selectarg1", TOP_SELECTARG1, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, 0, 0, 0, 0, 0, 0},
  {"selectarg2", TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, 0, 0, 0, 0, 0, 0},
  {"add", TOP_ADD, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, 0, 0, 0, 0, 0, 0},
  {"modulate2x", TOP_MODULATE2X, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, 0, 0, 0, 0, 0, 0},
  {"blendtexturealpha", TOP_BLENDTEXTUREALPHA, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE,
   1, 0, 0, 0, 0, 0},
  {"alphablend", TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, 1, 1, 0, 0, 0, 0},
  {"alphatest", TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, 1, 0, 1, 0, 0, 0},
  {"fog", TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, 0, 0, 0, 1, 0, 0},
  {"specular", TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, 0, 0, 0, 0, 1, 0},
  {"multitexture", TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, TOP_SELECTARG2, TA_TEXTURE, TA_DIFFUSE, 0, 0, 0, 0, 0, 1},
  {"dxt1", TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, TOP_MODULATE, TA_TEXTURE, TA_DIFFUSE, 2, 0, 0, 0, 0, 0},
};
#define CASES (sizeof(cases) / sizeof(cases[0]))
static unsigned accepted[CASES], accepted_count, frames = 300, dxt1;
static DWORD frame_min = 0xffffffffu, frame_max, total_ms;

static DWORD render_w = 640, render_h = 480; /* the client size when windowed */
/* Round 7: the windowed device is refused by its caps: run full screen. */
static void to_fullscreen(unsigned api, const char *reason, DWORD caps2, HRESULT hr) {
  begin(); put("windowed refused api="); num(api); put(" reason="); put(reason); put(" caps2="); hex(caps2);
  put(" hr="); hex((DWORD)hr); put(" switch=fullscreen"); end();
  windowed = 0; render_w = 640; render_h = 480;
}
/* IEEE single of a small integer (below 2^24) without FPU code: the PE is
 * built with -mno-80387, where (float)n would need a runtime helper. */
static float to_float(DWORD n) {
  union { DWORD bits; float value; } r = {0};
  if (n && n < (1u << 24)) {
    unsigned e = 23;
    while (!(n >> e)) e--;
    r.bits = ((127u + e) << 23) | ((n << (23 - e)) & 0x7fffffu);
  }
  return r.value;
}
static void quad(struct tlvertex v[4], DWORD frame) {
  for (unsigned i = 0; i < 4; i++) {
    v[i].x = i & 1 ? to_float(render_w) : 0.0f; v[i].y = i & 2 ? to_float(render_h) : 0.0f; v[i].z = 0.5f; v[i].rhw = 1.0f;
    v[i].color = 0x80ffffffu ^ ((frame & 63) << 2); v[i].specular = 0x40404040u;
    v[i].u = i & 1 ? 1.0f : 0.0f; v[i].v = i & 2 ? 1.0f : 0.0f;
  }
}
static void fill16(uint8_t *bits, int32_t pitch, unsigned rows, uint16_t a, uint16_t b) {
  for (unsigned y = 0; y < rows; y++)
    for (unsigned x = 0; x < 64; x++) ((uint16_t *)(bits + y * pitch))[x] = ((x ^ y) & 8) ? a : b;
}
static void fill_dxt1(uint8_t *bits, int32_t pitch) {
  for (unsigned y = 0; y < 16; y++)
    for (unsigned x = 0; x < 16; x++) {
      uint8_t *p = bits + y * pitch + x * 8;
      p[0] = 0x00; p[1] = 0xf8; p[2] = 0x1f; p[3] = 0x00; /* red, blue endpoints */
      p[4] = p[5] = p[6] = p[7] = ((x ^ y) & 1) ? 0x55 : 0x00;
    }
}

/* ---- Direct3D 7 ---- */
static void *dd7, *d3d7, *primary7, *back7, *depth7, *device7, *clipper7, *textures7[3];
static unsigned mode7;     /* SetDisplayMode succeeded: close7 restores the desktop mode */
static uintptr_t window7;  /* the windowed Blt's destination: the window's client rectangle */
static HRESULT API zformat(struct pixel_format *f, void *context) {
  struct pixel_format *chosen = context;
  if (f->bits == 16 && !chosen->size) *chosen = *f;
  return 1;
}
static HRESULT API texformat(struct pixel_format *f, void *context) {
  (void)context;
  if ((f->flags & 4) && f->fourcc == FOURCC_DXT1) dxt1 = 1;
  return 1;
}
static void *texture7(unsigned kind) {
  struct surface_desc d = {.size = sizeof(d), .flags = 1 | 2 | 4 | 0x1000, .height = 64, .width = 64};
  d.caps.caps = 0x1000; d.caps.caps2 = 0x10; /* DDSCAPS_TEXTURE, DDSCAPS2_TEXTUREMANAGE */
  d.format.size = sizeof(d.format);
  if (kind == 2) { d.format.flags = 4; d.format.fourcc = FOURCC_DXT1; }
  else if (kind == 1) { d.format.flags = 0x41; d.format.bits = 16; d.format.a = 0xf000; d.format.r = 0xf00; d.format.g = 0xf0; d.format.b = 0xf; }
  else { d.format.flags = 0x40; d.format.bits = 16; d.format.r = 0xf800; d.format.g = 0x7e0; d.format.b = 0x1f; }
  void *surface = 0;
  CHECK("texture7", COM(HRESULT, dd7, 6, (void *, struct surface_desc *, void **, void *), &d, &surface, 0));
  struct surface_desc l = {.size = sizeof(l)};
  CHECK("lock7", COM(HRESULT, surface, 25, (void *, void *, struct surface_desc *, DWORD, void *), 0, &l, 1, 0));
  /* A DXTn surface is described by its linear size (DDSD_LINEARSIZE): 16 rows of 4x4 blocks. */
  if (kind == 2) fill_dxt1(l.surface, (l.flags & 0x80000) ? (int32_t)((DWORD)l.pitch / 16) : l.pitch);
  else fill16(l.surface, l.pitch, 64, kind ? 0x8f00 : 0xf800, kind ? 0xf0f0 : 0x07e0);
  CHECK("unlock7", COM(HRESULT, surface, 32, (void *, void *), 0));
  return surface;
}
static void states(void *device, unsigned d3d8, const struct stage_case *c) {
  void **t = d3d8 ? 0 : textures7;
  (void)t;
#define RS(state, value) (d3d8 ? COM(HRESULT, device, 50, (void *, DWORD, DWORD), state, value) \
                               : COM(HRESULT, device, 20, (void *, DWORD, DWORD), state, value))
#define TSS(stage, state, value) (d3d8 ? COM(HRESULT, device, 63, (void *, DWORD, DWORD, DWORD), stage, state, value) \
                                       : COM(HRESULT, device, 37, (void *, DWORD, DWORD, DWORD), stage, state, value))
  CHECK("rs", RS(RS_LIGHTING, 0));
  CHECK("rs", RS(RS_ALPHABLENDENABLE, c->blend));
  CHECK("rs", RS(RS_SRCBLEND, 5)); CHECK("rs", RS(RS_DESTBLEND, 6));
  CHECK("rs", RS(RS_ALPHATESTENABLE, c->alpha_test));
  CHECK("rs", RS(RS_ALPHAREF, 0x80)); CHECK("rs", RS(RS_ALPHAFUNC, 5));
  CHECK("rs", RS(RS_FOGENABLE, c->fog)); CHECK("rs", RS(RS_FOGCOLOR, 0x00406080));
  CHECK("rs", RS(RS_SPECULARENABLE, c->specular));
  CHECK("tss", TSS(0, TSS_COLOROP, c->color)); CHECK("tss", TSS(0, TSS_COLORARG1, c->carg1));
  CHECK("tss", TSS(0, TSS_COLORARG2, c->carg2)); CHECK("tss", TSS(0, TSS_ALPHAOP, c->alpha));
  CHECK("tss", TSS(0, TSS_ALPHAARG1, c->aarg1)); CHECK("tss", TSS(0, TSS_ALPHAARG2, c->aarg2));
  CHECK("tss", TSS(1, TSS_COLOROP, c->stage1 ? TOP_MODULATE : TOP_DISABLE));
  CHECK("tss", TSS(1, TSS_COLORARG1, TA_TEXTURE)); CHECK("tss", TSS(1, TSS_COLORARG2, TA_CURRENT));
  CHECK("tss", TSS(1, TSS_ALPHAOP, c->stage1 ? TOP_SELECTARG2 : TOP_DISABLE));
  CHECK("tss", TSS(1, TSS_ALPHAARG2, TA_CURRENT));
}
static void report_case(const struct stage_case *c, HRESULT hr, DWORD passes) {
  begin(); put("case="); put(c->name); put(" validate="); hex((DWORD)hr); put(" passes="); num(passes); end();
}
static void timing(DWORD start, DWORD frame) {
  DWORD now = GetTickCount(), ms = now - start;
  if (ms < frame_min) frame_min = ms;
  if (ms > frame_max) frame_max = ms;
  total_ms += ms;
  if (frame && !(frame % 60)) { begin(); put("frame="); num(frame); put(" total_ms="); num(total_ms); end(); }
}
/* One frame of the accepted cases (no present). */
static void scene_frame7(DWORD frame) {
  struct tlvertex v[4];
  CHECK("clear7", COM(HRESULT, device7, 10, (void *, DWORD, void *, DWORD, DWORD, float, DWORD), 0, 0, 3,
                      0x00203040, 1.0f, 0));
  CHECK("begin7", COM(HRESULT, device7, 5, (void *)));
  for (unsigned i = 0; i < accepted_count; i++) {
    const struct stage_case *c = &cases[accepted[i]];
    states(device7, 0, c);
    CHECK("settexture7", COM(HRESULT, device7, 35, (void *, DWORD, void *), 0, textures7[c->texture]));
    CHECK("settexture7", COM(HRESULT, device7, 35, (void *, DWORD, void *), 1, c->stage1 ? textures7[1] : 0));
    quad(v, frame + i);
    CHECK("draw7", COM(HRESULT, device7, 25, (void *, DWORD, DWORD, void *, DWORD, DWORD), 5, 0x1c4, v, 4, 0));
  }
  CHECK("end7", COM(HRESULT, device7, 6, (void *)));
}
static DWORD API render7(void *unused) {
  (void)unused;
  for (DWORD frame = 1; frame <= frames; frame++) {
    DWORD start = GetTickCount();
    scene_frame7(frame);
    HRESULT hr;
    if (windowed) {
      /* DX7 SDK ShowFrame (windowed): Blt the render target to the client
       * rectangle in screen coordinates (DDBLT_WAIT); the primary's clipper
       * clips it to the window's visible region. */
      struct rect r; struct point origin = {0, 0};
      STAGE("blt7-rect");
      GetClientRect(window7, &r); ClientToScreen(window7, &origin);
      r.left += origin.x; r.right += origin.x; r.top += origin.y; r.bottom += origin.y;
      STAGE("blt7");
      hr = COM(HRESULT, primary7, 5, (void *, struct rect *, void *, struct rect *, DWORD, void *), &r, back7, 0,
               0x01000000, 0);
    } else {
      STAGE("flip7");
      hr = COM(HRESULT, primary7, 11, (void *, void *, DWORD), 0, 1); /* DDFLIP_WAIT */
    }
    if (hr == (HRESULT)0x887601c2) { /* DDERR_SURFACELOST: restore and continue */
      STAGE("restore7");
      COM(HRESULT, dd7, 25, (void *));
      begin(); put("lost frame="); num(frame); end();
    } else CHECK(windowed ? "blt7" : "flip7", hr);
    timing(start, frame);
  }
  return 0;
}
static unsigned hal_devices;
static DWORD ddcaps2_7; /* the HAL's DDCAPS.dwCaps2 (round 9: coop7) */
static HRESULT API device7_enum(char *description, char *name, struct device_desc7 *desc, void *context) {
  (void)description; (void)name; (void)context;
  const uint8_t *a = (const uint8_t *)&desc->guid, *b = (const uint8_t *)&IID_IDirect3DHALDevice;
  unsigned same = 1;
  for (unsigned i = 0; i < 16; i++) same &= a[i] == b[i];
  hal_devices += same;
  return 1; /* D3DENUMRET_OK */
}
static int run7(uintptr_t window) {
  CHECK("ddraw", DirectDrawCreateEx(0, &dd7, &IID_IDirectDraw7, 0));
  STAGE("query-direct3d7");
  HRESULT hr = COM(HRESULT, dd7, 0, (void *, const GUID *, void **), &IID_IDirect3D7, &d3d7);
  if (hr < 0) {
    begin(); put("path=fallback api=7 reason=no-direct3d hr="); hex((DWORD)hr); end();
    RELEASE(dd7); /* clears dd7: close7 skips it */
    return 2;
  }
  CHECK("enumdevices7", COM(HRESULT, d3d7, 3, (void *, void *, void *), (void *)device7_enum, 0));
  if (!hal_devices) {
    /* The authored DirectDraw after the GL provider refused WineD3D: its
     * Direct3D has no HAL; device creation fails as on Windows 98 without
     * a Direct3D HAL, and a game takes its own fallback path. */
    void *target = 0, *device = 0;
    CHECK("cooperative", COM(HRESULT, dd7, 20, (void *, uintptr_t, DWORD), window, 0x8)); /* NORMAL */
    struct surface_desc sd = {.size = sizeof(sd), .flags = 1 | 2 | 4, .height = 64, .width = 64};
    sd.caps.caps = 0x40 | 0x800 | 0x2000; /* OFFSCREENPLAIN|SYSTEMMEMORY|3DDEVICE */
    CHECK("target7", COM(HRESULT, dd7, 6, (void *, struct surface_desc *, void **, void *), &sd, &target, 0));
    STAGE("no-hal-createdevice");
    hr = COM(HRESULT, d3d7, 4, (void *, const GUID *, void *, void **), &IID_IDirect3DHALDevice, target, &device);
    begin(); put("path=fallback api=7 reason=no-hal-device createdevice="); hex((DWORD)hr); end();
    if (hr >= 0 || device) fail("no-hal-createdevice", hr >= 0 ? -1 : hr);
    RELEASE(target);
    return 2;
  }
  struct ddcaps7 hal = {.size = sizeof(hal)};
  CHECK("ddcaps7", COM(HRESULT, dd7, 11, (void *, struct ddcaps7 *, struct ddcaps7 *), &hal, 0));
  ddcaps2_7 = hal.caps2;
  /* DDCAPS2_CANRENDERWINDOWED says the HAL renders in a window (DX7 SDK
   * d3denum.cpp: bWindowed only with it); without it, full screen. */
  if (windowed && !(hal.caps2 & 0x80000)) to_fullscreen(7, "ddcaps2", hal.caps2, 0);
  if (windowed) {
    /* DX7 SDK d3dframe.cpp CreateWindowedBuffers: DDSCL_NORMAL, a primary
     * surface clipped to the window, an offscreen render target of the
     * client size (the desktop's pixel format). */
    window7 = window;
    struct rect client = {0, 0, 0, 0};
    STAGE("client-rect");
    if (!GetClientRect(window, &client) || client.right <= client.left || client.bottom <= client.top) fail("client", -1);
    render_w = (DWORD)(client.right - client.left); render_h = (DWORD)(client.bottom - client.top);
    CHECK("cooperative", COM(HRESULT, dd7, 20, (void *, uintptr_t, DWORD), window, 0x8)); /* NORMAL */
    struct surface_desc d = {.size = sizeof(d), .flags = 1};
    d.caps.caps = 0x200; /* PRIMARYSURFACE */
    CHECK("primary", COM(HRESULT, dd7, 6, (void *, struct surface_desc *, void **, void *), &d, &primary7, 0));
    CHECK("clipper7", COM(HRESULT, dd7, 4, (void *, DWORD, void **, void *), 0, &clipper7, 0));
    CHECK("sethwnd7", COM(HRESULT, clipper7, 8, (void *, DWORD, uintptr_t), 0, window));
    CHECK("setclipper7", COM(HRESULT, primary7, 28, (void *, void *), clipper7));
    struct surface_desc b = {.size = sizeof(b), .flags = 1 | 2 | 4, .height = render_h, .width = render_w};
    b.caps.caps = 0x40 | 0x2000; /* OFFSCREENPLAIN|3DDEVICE */
    CHECK("target7", COM(HRESULT, dd7, 6, (void *, struct surface_desc *, void **, void *), &b, &back7, 0));
  } else {
    CHECK("cooperative", COM(HRESULT, dd7, 20, (void *, uintptr_t, DWORD), window, 0x11)); /* FULLSCREEN|EXCLUSIVE */
    CHECK("mode", COM(HRESULT, dd7, 21, (void *, DWORD, DWORD, DWORD, DWORD, DWORD), 640, 480, 16, 0, 0));
    mode7 = 1;
    struct surface_desc d = {.size = sizeof(d), .flags = 1 | 0x20, .back_buffers = 1};
    d.caps.caps = 0x200 | 0x10 | 0x8 | 0x2000; /* PRIMARYSURFACE|FLIP|COMPLEX|3DDEVICE */
    CHECK("primary", COM(HRESULT, dd7, 6, (void *, struct surface_desc *, void **, void *), &d, &primary7, 0));
    struct caps2 back = {.caps = 0x4};
    CHECK("backbuffer", COM(HRESULT, primary7, 12, (void *, struct caps2 *, void **), &back, &back7));
  }
  struct pixel_format z = {0};
  CHECK("zformats", COM(HRESULT, d3d7, 6, (void *, const GUID *, void *, void *), &IID_IDirect3DHALDevice,
                        (void *)zformat, &z));
  if (!z.size) fail("zformat", -1);
  struct surface_desc zd = {.size = sizeof(zd), .flags = 1 | 2 | 4 | 0x1000, .height = render_h, .width = render_w,
                            .format = z};
  zd.caps.caps = 0x20000 | 0x4000; /* ZBUFFER|VIDEOMEMORY */
  CHECK("depth", COM(HRESULT, dd7, 6, (void *, struct surface_desc *, void **, void *), &zd, &depth7, 0));
  CHECK("attach", COM(HRESULT, back7, 3, (void *, void *), depth7));
  CHECK("device7", COM(HRESULT, d3d7, 4, (void *, const GUID *, void *, void **), &IID_IDirect3DHALDevice, back7,
                       &device7));
  struct device_desc7 caps = {0};
  CHECK("caps7", COM(HRESULT, device7, 3, (void *, struct device_desc7 *), &caps));
  CHECK("texformats", COM(HRESULT, device7, 4, (void *, void *, void *), (void *)texformat, 0));
  begin(); put("device api=7 ops="); hex(caps.texture_op_caps); put(" stages="); num(caps.max_stages);
  put(" textures="); num(caps.max_textures); put(" raster="); hex(caps.tri[2]); put(" ddcaps2="); hex(hal.caps2);
  put(" dxt1="); num(dxt1); end();
  begin(); put("device7 windowed="); num(windowed); put(" width="); num(render_w); put(" height="); num(render_h); end();
  struct viewport7 view = {0, 0, render_w, render_h, 0.0f, 1.0f};
  CHECK("viewport7", COM(HRESULT, device7, 13, (void *, struct viewport7 *), &view));
  textures7[0] = texture7(0); textures7[1] = texture7(1);
  if (dxt1) textures7[2] = texture7(2);
  for (unsigned i = 0; i < CASES; i++) {
    if (cases[i].texture == 2 && !dxt1) { begin(); put("case=dxt1 validate=unsupported-format"); end(); continue; }
    STAGE("validate7");
    states(device7, 0, &cases[i]);
    CHECK("settexture7", COM(HRESULT, device7, 35, (void *, DWORD, void *), 0, textures7[cases[i].texture]));
    CHECK("settexture7", COM(HRESULT, device7, 35, (void *, DWORD, void *), 1, cases[i].stage1 ? textures7[1] : 0));
    DWORD passes = 0;
    HRESULT v = COM(HRESULT, device7, 38, (void *, DWORD *), &passes);
    report_case(&cases[i], v, passes);
    if (v >= 0) accepted[accepted_count++] = i;
  }
  return 0;
}
/* Round 9: the cooperative level set again with the live device ("c"). */
static unsigned flips7(DWORD first) {
  unsigned done = 0;
  for (DWORD frame = first; frame < first + 2; frame++) {
    scene_frame7(frame);
    STAGE("coop7-flip");
    if (COM(HRESULT, primary7, 11, (void *, void *, DWORD), 0, 1) >= 0) done++; /* DDFLIP_WAIT */
  }
  return done;
}
static void coop7(uintptr_t window) {
  if (windowed) { begin(); put("coop7 skipped windowed=1"); end(); return; }
  STAGE("coop7-again");
  HRESULT level = COM(HRESULT, dd7, 20, (void *, uintptr_t, DWORD), window, 0x11); /* FULLSCREEN|EXCLUSIVE */
  HRESULT restore = COM(HRESULT, dd7, 25, (void *));                                /* RestoreAllSurfaces */
  unsigned flips = flips7(frames + 1);
  begin(); put("coop7 again level="); hex((DWORD)level); put(" restore="); hex((DWORD)restore);
  put(" flips="); num(flips); end();
  if (level < 0 || restore < 0 || flips != 2) fail("coop7-again", level < 0 ? level : restore < 0 ? restore : -1);
  if (ddcaps2_7 & 0x80000) return; /* the HAL renders windowed: no parked swapchain */
  STAGE("coop7-normal");
  HRESULT normal = COM(HRESULT, dd7, 20, (void *, uintptr_t, DWORD), window, 0x8); /* NORMAL */
  HRESULT test = COM(HRESULT, dd7, 26, (void *));                                  /* TestCooperativeLevel */
  HRESULT lost = COM(HRESULT, primary7, 24, (void *));                             /* IsLost */
  scene_frame7(frames + 3); /* no present */
  STAGE("coop7-back");
  HRESULT back = COM(HRESULT, dd7, 20, (void *, uintptr_t, DWORD), window, 0x11);
  HRESULT mode = COM(HRESULT, dd7, 21, (void *, DWORD, DWORD, DWORD, DWORD, DWORD), 640, 480, 16, 0, 0);
  HRESULT restore_primary = COM(HRESULT, primary7, 27, (void *));                  /* Restore */
  HRESULT restore_depth = COM(HRESULT, depth7, 27, (void *));
  flips = flips7(frames + 4);
  begin(); put("coop7 normal level="); hex((DWORD)normal); put(" test="); hex((DWORD)test); put(" lost=");
  hex((DWORD)lost); put(" back="); hex((DWORD)back); put(" mode="); hex((DWORD)mode); put(" restore=");
  hex((DWORD)restore_primary); put(","); hex((DWORD)restore_depth); put(" flips="); num(flips); end();
  if (normal < 0 || test < 0 || lost != (HRESULT)0x887601c2 || back < 0 || mode < 0 || restore_primary < 0
      || restore_depth < 0 || flips != 2)
    fail("coop7-normal", normal < 0 ? normal : lost != (HRESULT)0x887601c2 ? lost : -1);
}
static void close7(void) {
  STAGE("close7");
  for (unsigned i = 0; i < 3; i++) RELEASE(textures7[i]);
  RELEASE(device7); RELEASE(depth7); RELEASE(back7); RELEASE(primary7); RELEASE(clipper7);
  if (dd7 && mode7) COM(HRESULT, dd7, 19, (void *)); /* RestoreDisplayMode */
  mode7 = 0;
  RELEASE(d3d7); RELEASE(dd7);
}

/* ---- Direct3D 8 ---- */
static void *d3d8, *device8, *textures8[3];
struct gamma8 { uint16_t red[256], green[256], blue[256]; }; /* D3DGAMMARAMP */
/* fx-d3dsav round 2: D3DCAPS2_FULLSCREENGAMMA: a brighter ramp (exponent
 * about 0.8) set with SetGammaRamp and read back with GetGammaRamp. */
static void gamma8(DWORD caps2) {
  if (windowed || !(caps2 & 0x20000)) { begin(); put("gamma=unsupported caps2="); hex(caps2); end(); return; }
  static struct gamma8 set, back;
  for (unsigned i = 0; i < 256; i++) {
    unsigned v = i * 257u, boost = (65535u - v) / 5u; /* lift the dark end, keep white */
    set.red[i] = set.green[i] = set.blue[i] = (uint16_t)(v + (i ? boost * (255u - i) / 255u : 0));
  }
  COM(void, device8, 18, (void *, DWORD, const struct gamma8 *), 0, &set); /* SetGammaRamp */
  COM(void, device8, 19, (void *, struct gamma8 *), &back);              /* GetGammaRamp */
  unsigned same = 1;
  for (unsigned i = 0; i < 256; i++) same &= back.red[i] == set.red[i] && back.blue[i] == set.blue[i];
  begin(); put("gamma=hardware readback="); num(same); put(" caps2="); hex(caps2); end();
}
static void *texture8(unsigned kind) {
  static const DWORD formats[3] = {23, 26, FOURCC_DXT1}; /* R5G6B5, A4R4G4B4, DXT1 */
  void *texture = 0;
  CHECK("texture8", COM(HRESULT, device8, 20, (void *, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, void **), 64, 64, 1,
                        0, formats[kind], 1, &texture)); /* D3DPOOL_MANAGED */
  struct locked8 l = {0};
  CHECK("lock8", COM(HRESULT, texture, 16, (void *, DWORD, struct locked8 *, void *, DWORD), 0, &l, 0, 0));
  if (kind == 2) fill_dxt1(l.bits, l.pitch);
  else fill16(l.bits, l.pitch, 64, kind ? 0x8f00 : 0xf800, kind ? 0xf0f0 : 0x07e0);
  CHECK("unlock8", COM(HRESULT, texture, 17, (void *, DWORD), 0));
  return texture;
}
static DWORD API render8(void *unused) {
  (void)unused;
  struct tlvertex v[4];
  CHECK("shader8", COM(HRESULT, device8, 76, (void *, DWORD), 0x1c4));
  for (DWORD frame = 1; frame <= frames; frame++) {
    DWORD start = GetTickCount();
    CHECK("clear8", COM(HRESULT, device8, 36, (void *, DWORD, void *, DWORD, DWORD, float, DWORD), 0, 0, 3,
                        0x00203040, 1.0f, 0));
    CHECK("begin8", COM(HRESULT, device8, 34, (void *)));
    for (unsigned i = 0; i < accepted_count; i++) {
      const struct stage_case *c = &cases[accepted[i]];
      states(device8, 1, c);
      CHECK("settexture8", COM(HRESULT, device8, 61, (void *, DWORD, void *), 0, textures8[c->texture]));
      CHECK("settexture8", COM(HRESULT, device8, 61, (void *, DWORD, void *), 1, c->stage1 ? textures8[1] : 0));
      quad(v, frame + i);
      CHECK("draw8", COM(HRESULT, device8, 72, (void *, DWORD, DWORD, const void *, DWORD), 5, 2, v, sizeof(v[0])));
    }
    CHECK("end8", COM(HRESULT, device8, 35, (void *)));
    STAGE("present8");
    HRESULT hr = COM(HRESULT, device8, 15, (void *, void *, void *, void *, void *), 0, 0, 0, 0);
    if (hr == (HRESULT)0x88760868) { /* D3DERR_DEVICELOST */
      begin(); put("lost frame="); num(frame); end();
      Sleep(50);
    } else CHECK("present8", hr);
    timing(start, frame);
  }
  return 0;
}
static int run8(uintptr_t window) {
  STAGE("load-d3d8");
  void *module = LoadLibraryA("d3d8.dll");
  void *(API *create)(DWORD) = module ? (void *(API *)(DWORD))GetProcAddress(module, "Direct3DCreate8") : 0;
  if (!create) fail("d3d8.dll", -1);
  STAGE("direct3dcreate8");
  if (!(d3d8 = create(220))) {
    begin(); put("path=fallback api=8 reason=no-direct3d8"); end();
    return 2;
  }
  struct caps8 caps = {{0}};
  STAGE("caps8");
  HRESULT hr = COM(HRESULT, d3d8, 13, (void *, DWORD, DWORD, struct caps8 *), 0, 1, &caps);
  if (hr == (HRESULT)0x8876086a) {
    /* No Direct3D HAL (the GL provider refused WineD3D): the object exists,
     * device creation answers D3DERR_NOTAVAILABLE as on Windows 98. */
    struct present8 q = {.width = 640, .height = 480, .format = 23, .count = 1, .swap = 1, .window = (DWORD)window};
    void *device = 0;
    STAGE("no-hal-createdevice8");
    hr = COM(HRESULT, d3d8, 15, (void *, DWORD, DWORD, uintptr_t, DWORD, struct present8 *, void **), 0, 1, window,
             0x20, &q, &device);
    begin(); put("path=fallback api=8 reason=no-hal-device createdevice="); hex((DWORD)hr); end();
    if (hr != (HRESULT)0x8876086a || device) fail("no-hal-createdevice", hr >= 0 ? -1 : hr);
    return 2;
  }
  CHECK("caps8", hr);
  dxt1 = COM(HRESULT, d3d8, 10, (void *, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD), 0, 1, 22, 0, 3, FOURCC_DXT1) >= 0;
  begin(); put("device api=8 ops="); hex(caps.words[CAPS8_TEXTURE_OP]); put(" stages="); num(caps.words[CAPS8_STAGES]);
  put(" textures="); num(caps.words[CAPS8_TEXTURES]); put(" raster="); hex(caps.words[CAPS8_RASTER]);
  put(" caps2="); hex(caps.words[CAPS8_CAPS2]); put(" dxt1="); num(dxt1); end();
  /* Full screen 640x480 X8R8G8B8 with D16: the Savage applies a device gamma
   * ramp only at 32 bpp (xf86-video-savage SR1B = 18h; 16 bpp bypasses the
   * CLUT), so the gamma case below needs the 32 bpp mode. */
  struct present8 p = {.width = 640, .height = 480, .format = 22, .count = 1, .swap = 1, .window = (DWORD)window,
                       .auto_depth = 1, .depth_format = 80};
  if (windowed) {
    /* DX8 SDK d3dapp.cpp BuildDeviceList: windowed only with
     * D3DCAPS2_CANRENDERWINDOWED and the desktop format confirmed by
     * CheckDeviceType(Windowed TRUE); else the device runs full screen. */
    struct mode8 desktop = {0, 0, 0, 0};
    HRESULT type = (HRESULT)0x8876086a; /* D3DERR_NOTAVAILABLE until confirmed */
    STAGE("windowed-type8");
    if (COM(HRESULT, d3d8, 8, (void *, DWORD, struct mode8 *), 0, &desktop) >= 0)
      type = COM(HRESULT, d3d8, 9, (void *, DWORD, DWORD, DWORD, DWORD, DWORD), 0, 1, desktop.format, desktop.format, 1);
    if (!(caps.words[CAPS8_CAPS2] & 0x80000)) to_fullscreen(8, "caps2", caps.words[CAPS8_CAPS2], type);
    else if (type < 0) to_fullscreen(8, "checkdevicetype", caps.words[CAPS8_CAPS2], type);
  }
  if (windowed) {
    /* Windowed: the back buffer is the client area in the desktop format
     * (D3DFMT_UNKNOWN, width/height 0: the window's client size). */
    p.width = p.height = 0; p.format = 0; p.windowed = 1; p.swap = 1; /* DISCARD */
    struct rect client = {0, 0, 0, 0};
    if (GetClientRect(window, &client) && client.right > client.left && client.bottom > client.top) {
      render_w = (DWORD)(client.right - client.left); render_h = (DWORD)(client.bottom - client.top);
    }
  }
  CHECK("device8", COM(HRESULT, d3d8, 15, (void *, DWORD, DWORD, uintptr_t, DWORD, struct present8 *, void **), 0, 1,
                       window, 0x20 | 0x4, &p, &device8)); /* SOFTWARE_VERTEXPROCESSING|MULTITHREADED */
  begin(); put("device8 windowed="); num(windowed); end();
  gamma8(caps.words[CAPS8_CAPS2]);
  textures8[0] = texture8(0); textures8[1] = texture8(1);
  if (dxt1) textures8[2] = texture8(2);
  for (unsigned i = 0; i < CASES; i++) {
    if (cases[i].texture == 2 && !dxt1) { begin(); put("case=dxt1 validate=unsupported-format"); end(); continue; }
    STAGE("validate8");
    states(device8, 1, &cases[i]);
    CHECK("settexture8", COM(HRESULT, device8, 61, (void *, DWORD, void *), 0, textures8[cases[i].texture]));
    CHECK("settexture8", COM(HRESULT, device8, 61, (void *, DWORD, void *), 1, cases[i].stage1 ? textures8[1] : 0));
    DWORD passes = 0;
    HRESULT v = COM(HRESULT, device8, 64, (void *, DWORD *), &passes);
    report_case(&cases[i], v, passes);
    if (v >= 0) accepted[accepted_count++] = i;
  }
  return 0;
}
static void close8(void) {
  STAGE("close8");
  for (unsigned i = 0; i < 3; i++) RELEASE(textures8[i]);
  RELEASE(device8); RELEASE(d3d8);
}

static intptr_t API procedure(uintptr_t h, DWORD m, uintptr_t w, intptr_t l) { return DefWindowProcA(h, m, w, l); }
void API entry(void) {
  const char *cmd = GetCommandLineA();
  unsigned api = 7, quoted = 0, i = 0;
  /* Skip the program name (quoted or not), then "<7|8> [frames]". */
  if (cmd[0] == '"') { quoted = 1; i = 1; }
  while (cmd[i] && (quoted ? cmd[i] != '"' : cmd[i] != ' ')) i++;
  if (cmd[i] == '"') i++;
  while (cmd[i] == ' ') i++;
  if (cmd[i] == '8') api = 8;
  if (cmd[i]) i++;
  while (cmd[i] == ' ') i++;
  if (cmd[i] >= '0' && cmd[i] <= '9') {
    frames = 0;
    while (cmd[i] >= '0' && cmd[i] <= '9' && frames < 100000) frames = frames * 10 + (unsigned)(cmd[i++] - '0');
    if (!frames) frames = 1;
  }
  while (cmd[i] == ' ') i++;
  if (cmd[i] == 'w' || cmd[i] == 'W') { windowed = 1; i++; }
  while (cmd[i] == ' ') i++;
  if (cmd[i] == 'c' || cmd[i] == 'C') { coop_again = 1; i++; }
  while (cmd[i] == ' ') i++;
  /* Guard self-test for the host H1 run only (never an acceptance case):
   * "x" faults, "h" hangs under a 2 s watchdog. */
  char selftest = cmd[i] == 'x' || cmd[i] == 'h' ? cmd[i] : 0;
  /* Round 3: bounded run (see the header): crash and watchdog records. */
  SetUnhandledExceptionFilter(crashed);
  watchdog_ms = selftest == 'h' ? 2000u : 120000u + frames * 500u;
  DWORD watchdog_id = 0;
  void *guard = CreateThread(0, 0, watchdog, 0, 0, &watchdog_id);
  begin(); put("start api="); num(api); put(" frames="); num(frames); put(" windowed="); num(windowed); end();
  /* The acceptance cases match the start record exactly: "c" has its own. */
  if (coop_again) { begin(); put("coop7 requested api="); num(api); end(); }
  if (!guard) fail("watchdog", -1);
  begin(); put("watchdog ms="); num(watchdog_ms); end();
  if (selftest == 'x') {
    STAGE("selftest-fault");
    volatile uintptr_t zero = 0;
    *(volatile DWORD *)zero = 1; /* a write to address 0: c0000005 */
  } else if (selftest == 'h') {
    STAGE("selftest-hang");
    for (;;) Sleep(100);
  }
  struct window_class c = {.procedure = procedure, .name = "CiukiD3DSav"};
  if (!RegisterClassA(&c)) fail("class", -1);
  /* Full screen: a topmost captionless popup (WS_POPUP|WS_VISIBLE); windowed:
   * WS_OVERLAPPEDWINDOW|WS_VISIBLE at 100,100. */
  uintptr_t window = windowed
      ? CreateWindowExA(0, c.name, "CiukiOS Direct3D acceptance (windowed)", 0x10cf0000u, 100, 100, 480, 360, 0, 0, 0, 0)
      : CreateWindowExA(8, c.name, "CiukiOS Direct3D acceptance", 0x90000000u, 0, 0, 640, 480, 0, 0, 0, 0);
  if (!window) fail("window", -1);
  int setup = api == 8 ? run8(window) : run7(window);
  if (setup == 2) {
    if (api == 8) { STAGE("close8"); RELEASE(d3d8); } else close7();
    STAGE("destroywindow");
    DestroyWindow(window);
    begin(); put("RESULT pass path=fallback api="); num(api); end();
    ExitProcess(0);
  }
  DWORD thread_id = 0;
  STAGE("render-thread");
  void *thread = CreateThread(0, 0, api == 8 ? render8 : render7, 0, 0, &thread_id);
  if (!thread) fail("thread", -1);
  begin(); put("render thread="); num(thread_id); put(" cases="); num(accepted_count); end();
  /* The window thread pumps messages while the render thread draws; the
   * watchdog bounds the whole run. */
  while (WaitForSingleObject(thread, 10) != 0) {
    struct message m;
    while (PeekMessageA(&m, 0, 0, 0, 1)) DispatchMessageA(&m);
  }
  CloseHandle(thread);
  begin(); put("frames="); num(frames); put(" ms="); num(total_ms); put(" min_ms="); num(frame_min);
  put(" max_ms="); num(frame_max); put(" fps_x10="); num(total_ms ? frames * 10000u / total_ms : 0); end();
  if (api == 7 && coop_again) coop7(window); /* round 9, on the window's thread */
  if (api == 8) close8(); else close7();
  STAGE("destroywindow");
  DestroyWindow(window);
  begin(); put("RESULT pass path=hardware api="); num(api); put(" cases="); num(accepted_count);
  put(" windowed="); num(windowed); end();
  ExitProcess(0);
}
