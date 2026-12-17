/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-d3dsav round 7 (lead decision 3 on round 6): the authored acceptance
 * program tests/win32/d3d/d3dsav.c, compiled as i686 code for Linux, against
 * mock DirectDraw 7 / Direct3D 7 / Direct3D 8 COM objects (stdcall vtables
 * at the slots the program calls, the slots test_d3dsav.HeaderTests checks
 * against Wine 9's headers) and mock user32/kernel32 entry points. It runs
 * the program's own control flow on a HAL whose caps refuse or allow a
 * window, which the H1 loader run cannot reach (no GL provider there):
 * the switch to full screen of a refused windowed device, the windowed path
 * where the caps allow it, and a windowed CreateDevice failure after
 * positive caps, which stays a failure. Records go to standard output (the
 * program's int 0x80 kernel-log call is compiled out by D3DSAV_HOST_HARNESS);
 * every mock call the tests check prints a "MOCK ..." line.
 *
 * Round 10: "2" (DirectDraw 2D at the normal level) against mock surfaces
 * with their own RGB565 memory (Lock, Blt with nearest stretching, colour
 * fill) and a 640x480 RGB565 screen the primary's Blts write at their screen
 * rectangle, read back through GetDC/GetPixel at the window's client origin.
 * MOCK_BROKEN_WINDOW=1 drops the primary's Blts, MOCK_BROKEN_STRETCH=1
 * stretches wrongly: the program must fail those runs.
 *
 * Round 12: "r" (the device created before the primary) against a 640x480
 * RGB565 mock render target (Lock, Blt of a mock surface, a 1:1 textured
 * draw copying the stage-0 mock texture), mock video-memory textures, and a
 * device that keeps its render target, render states and viewport.
 * MOCK_BLANK_CONTENTS=1 clears every mock surface when the primary is created
 * (upstream's discard), MOCK_BROKEN_STATE=1 answers FOGCOLOR 0 afterwards
 * (upstream's state reset): the program must fail those runs.
 *
 * usage: d3dsav_switch <caps2 hex> <windowed CheckDeviceType hex> <windowed CreateDevice hex> "<command line>"
 * caps2 is D3DCAPS8.Caps2 for Direct3D 8 and DDCAPS.dwCaps2 for DirectDraw 7. */
#define D3DSAV_HOST_HARNESS 1
#define IMPORT
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "tests/win32/d3d/d3dsav.c"

static struct { DWORD caps2; HRESULT type, create_windowed; const char *command; unsigned presents, blts, flips;
                DWORD level; unsigned direct3d_requested; } cfg;
static uint8_t pixels[64 * 64 * 4];

/* ---- kernel32 ---- */
void API Sleep(DWORD ms) { usleep(ms * 1000u); }
DWORD API GetLastError(void) { return 0; }
DWORD API GetTickCount(void) {
  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  return (DWORD)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}
const char *API GetCommandLineA(void) { return cfg.command; }
void API ExitProcess(DWORD code) {
  printf("MOCK exit code=%u presents=%u blts=%u flips=%u\n", code, cfg.presents, cfg.blts, cfg.flips);
  fflush(stdout); _exit((int)code);
}
struct thread { pthread_t id; DWORD (API *start)(void *); void *argument; volatile int done; };
static void *trampoline(void *p) { struct thread *t = p; t->start(t->argument); t->done = 1; return 0; }
void *API CreateThread(void *attributes, DWORD stack, DWORD (API *start)(void *), void *argument, DWORD flags, DWORD *id) {
  (void)attributes; (void)stack; (void)flags;
  static DWORD ids = 40;
  struct thread *t = calloc(1, sizeof(*t));
  if (!t) return 0;
  t->start = start; t->argument = argument;
  if (pthread_create(&t->id, 0, trampoline, t)) { free(t); return 0; }
  if (id) *id = ++ids;
  return t;
}
DWORD API WaitForSingleObject(void *handle, DWORD ms) {
  struct thread *t = handle;
  if (!t->done) usleep(ms * 1000u);
  return t->done ? 0 : 0x102; /* WAIT_TIMEOUT */
}
int API CloseHandle(void *handle) { (void)handle; return 1; }
void *API GetStdHandle(DWORD which) { return which == (DWORD)-11 ? (void *)1 : 0; }
int API WriteFile(void *handle, const void *data, DWORD bytes, DWORD *written, void *overlapped) {
  (void)handle; (void)overlapped;
  fwrite(data, 1, bytes, stdout); fflush(stdout);
  if (written) *written = bytes;
  return 1;
}
top_filter API SetUnhandledExceptionFilter(top_filter filter) { (void)filter; return 0; }
void *API GetCurrentProcess(void) { return (void *)-1; }
int API TerminateProcess(void *process, DWORD code) { (void)process; ExitProcess(code); return 0; }

/* ---- user32 ---- */
uint16_t API RegisterClassA(const struct window_class *c) { (void)c; return 1; }
uintptr_t API CreateWindowExA(DWORD exstyle, const char *cls, const char *title, DWORD style, int x, int y, int w, int h,
                              uintptr_t parent, void *menu, void *instance, void *param) {
  (void)cls; (void)title; (void)parent; (void)menu; (void)instance; (void)param;
  printf("MOCK window exstyle=%08x style=%08x %dx%d at %d,%d\n", exstyle, style, w, h, x, y);
  return 7;
}
intptr_t API DefWindowProcA(uintptr_t h, DWORD m, uintptr_t w, intptr_t l) { (void)h; (void)m; (void)w; (void)l; return 0; }
int API DestroyWindow(uintptr_t h) { (void)h; return 1; }
int API PeekMessageA(struct message *m, uintptr_t h, DWORD a, DWORD b, DWORD r) { (void)m; (void)h; (void)a; (void)b; (void)r; return 0; }
intptr_t API DispatchMessageA(const struct message *m) { (void)m; return 0; }
/* WS_OVERLAPPEDWINDOW 480x360: a 472x332 client area at 104,126 on the screen. */
int API GetClientRect(uintptr_t h, struct rect *r) { (void)h; *r = (struct rect){0, 0, 472, 332}; return 1; }
int API ClientToScreen(uintptr_t h, struct point *p) { (void)h; p->x += 104; p->y += 126; return 1; }

/* ---- COM ---- */
struct object { void **vtable; };
static DWORD API release(void *self) { (void)self; return 0; }

/* Direct3D 8 texture */
static HRESULT API lock8(void *self, DWORD level, struct locked8 *l, void *rect, DWORD flags) {
  (void)self; (void)level; (void)rect; (void)flags; l->pitch = 128; l->bits = pixels; return 0;
}
static HRESULT API unlock8(void *self, DWORD level) { (void)self; (void)level; return 0; }
static void *texture8_slots[18] = {[2] = (void *)release, [16] = (void *)lock8, [17] = (void *)unlock8};
static struct object texture8_object = {texture8_slots};

/* Direct3D 8 device */
static struct gamma8 ramp;
static HRESULT API present8(void *self, void *a, void *b, void *c, void *d) {
  (void)self; (void)a; (void)b; (void)c; (void)d; cfg.presents++; return 0;
}
static void API set_gamma8(void *self, DWORD flags, const struct gamma8 *g) { (void)self; (void)flags; ramp = *g; }
static void API get_gamma8(void *self, struct gamma8 *g) { (void)self; *g = ramp; }
static HRESULT API create_texture8(void *self, DWORD w, DWORD h, DWORD levels, DWORD usage, DWORD format, DWORD pool,
                                   void **out) {
  (void)self; (void)w; (void)h; (void)levels; (void)usage; (void)format; (void)pool; *out = &texture8_object; return 0;
}
static HRESULT API scene8(void *self) { (void)self; return 0; }
static HRESULT API clear8(void *self, DWORD count, void *rects, DWORD flags, DWORD color, float z, DWORD stencil) {
  (void)self; (void)count; (void)rects; (void)flags; (void)color; (void)z; (void)stencil; return 0;
}
static HRESULT API state8(void *self, DWORD state, DWORD value) { (void)self; (void)state; (void)value; return 0; }
static HRESULT API set_texture8(void *self, DWORD stage, void *texture) { (void)self; (void)stage; (void)texture; return 0; }
static HRESULT API stage_state8(void *self, DWORD stage, DWORD type, DWORD value) {
  (void)self; (void)stage; (void)type; (void)value; return 0;
}
static HRESULT API validate(void *self, DWORD *passes) { (void)self; *passes = 1; return 0; }
static HRESULT API draw_up8(void *self, DWORD type, DWORD count, const void *data, DWORD stride) {
  (void)self; (void)type; (void)count; (void)data; (void)stride; return 0;
}
static HRESULT API shader8(void *self, DWORD handle) { (void)self; (void)handle; return 0; }
static void *device8_slots[80] = {[2] = (void *)release, [15] = (void *)present8, [18] = (void *)set_gamma8,
  [19] = (void *)get_gamma8, [20] = (void *)create_texture8, [34] = (void *)scene8, [35] = (void *)scene8,
  [36] = (void *)clear8, [50] = (void *)state8, [61] = (void *)set_texture8, [63] = (void *)stage_state8,
  [64] = (void *)validate, [72] = (void *)draw_up8, [76] = (void *)shader8};
static struct object device8_object = {device8_slots};

/* IDirect3D8 */
static HRESULT API display_mode8(void *self, DWORD adapter, struct mode8 *m) {
  (void)self; (void)adapter; *m = (struct mode8){1024, 768, 60, 22}; return 0; /* X8R8G8B8 desktop */
}
static HRESULT API device_type8(void *self, DWORD adapter, DWORD type, DWORD display, DWORD back, DWORD windowed) {
  (void)self; (void)adapter;
  printf("MOCK CheckDeviceType type=%u display=%u back=%u windowed=%u\n", type, display, back, windowed);
  return windowed ? cfg.type : 0;
}
static HRESULT API device_format8(void *self, DWORD a, DWORD t, DWORD f, DWORD u, DWORD r, DWORD c) {
  (void)self; (void)a; (void)t; (void)f; (void)u; (void)r; (void)c; return (HRESULT)0x8876086a; /* no DXT1 */
}
static HRESULT API device_caps8(void *self, DWORD adapter, DWORD type, struct caps8 *caps) {
  (void)self; (void)adapter; (void)type;
  memset(caps, 0, sizeof(*caps));
  caps->words[CAPS8_CAPS2] = cfg.caps2; caps->words[CAPS8_TEXTURE_OP] = 0x104f;
  caps->words[CAPS8_STAGES] = 2; caps->words[CAPS8_TEXTURES] = 2;
  return 0;
}
static HRESULT API create_device8(void *self, DWORD adapter, DWORD type, uintptr_t window, DWORD flags,
                                  struct present8 *p, void **out) {
  (void)self; (void)adapter; (void)type; (void)flags;
  printf("MOCK CreateDevice8 window=%u windowed=%u width=%u height=%u format=%u\n", (unsigned)window, p->windowed,
         p->width, p->height, p->format);
  if (p->windowed && cfg.create_windowed) { *out = 0; return cfg.create_windowed; }
  *out = &device8_object; return 0;
}
static void *direct3d8_slots[16] = {[2] = (void *)release, [8] = (void *)display_mode8, [9] = (void *)device_type8,
  [10] = (void *)device_format8, [13] = (void *)device_caps8, [15] = (void *)create_device8};
static struct object direct3d8_object = {direct3d8_slots};
static void *API create8(DWORD sdk) { printf("MOCK Direct3DCreate8 sdk=%u\n", sdk); return &direct3d8_object; }
void *API LoadLibraryA(const char *name) { return strcasecmp(name, "d3d8.dll") ? 0 : (void *)0x1000; }
void *API GetProcAddress(void *module, const char *name) {
  return module == (void *)0x1000 && !strcmp(name, "Direct3DCreate8") ? (void *)create8 : 0;
}

/* Round 10: 64x64 RGB565 offscreen surfaces with their own memory, and the screen. */
struct msurf { void **vtable; uint16_t px[64 * 64]; };
static void *msurf_slots[40];
static uint16_t screen[640 * 480];
static int msurf(void *object) { return object && ((struct msurf *)object)->vtable == msurf_slots; }
static void copy_rect(uint16_t *dst, unsigned dst_pitch, const struct rect *d, const struct msurf *src, const struct rect *s,
                      DWORD flags, const struct bltfx *fx) {
  struct rect sr = s ? *s : (struct rect){0, 0, 64, 64};
  int dw = d->right - d->left, dh = d->bottom - d->top, sw = sr.right - sr.left, sh = sr.bottom - sr.top;
  int broken = getenv("MOCK_BROKEN_STRETCH") && (dw != sw || dh != sh);
  for (int y = 0; y < dh; y++)
    for (int x = 0; x < dw; x++) {
      uint16_t v;
      if (flags & 0x400) v = (uint16_t)fx->fill;
      else v = src->px[(sr.top + (y * sh) / dh) * 64 + ((sr.left + (x * sw) / dw + 2 * broken) & 63)];
      dst[(d->top + y) * dst_pitch + d->left + x] = v;
    }
}
static HRESULT API mblt(void *self, struct rect *d, void *src, struct rect *s, DWORD flags, void *fx) {
  struct rect full = {0, 0, 64, 64};
  copy_rect(((struct msurf *)self)->px, 64, d ? d : &full, src, s, flags, fx);
  return 0;
}
static HRESULT API mlock(void *self, void *rect, struct surface_desc *d, DWORD flags, void *event) {
  (void)rect; (void)flags; (void)event;
  d->pitch = 128; d->surface = ((struct msurf *)self)->px; d->width = d->height = 64;
  d->format = (struct pixel_format){.size = sizeof(d->format), .flags = 0x40, .bits = 16, .r = 0xf800, .g = 0x7e0, .b = 0x1f};
  return 0;
}
static HRESULT API munlock(void *self, void *rect) { (void)self; (void)rect; return 0; }
void *API GetDC(uintptr_t window) { printf("MOCK GetDC window=%u\n", (unsigned)window); return (void *)0x77; }
int API ReleaseDC(uintptr_t window, void *dc) { (void)window; (void)dc; return 1; }
DWORD API GetPixel(void *dc, int x, int y) {
  if (dc != (void *)0x77 || x < 0 || y < 0 || x + 104 >= 640 || y + 126 >= 480) return 0xffffffffu;
  uint16_t v = screen[(y + 126) * 640 + x + 104];
  DWORD r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
  r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
  return r | (g << 8) | (b << 16);
}

/* Round 12: the 640x480 RGB565 render target, and every mock surface (MOCK_BLANK_CONTENTS). */
struct mtarget { void **vtable; uint16_t px[640 * 480]; };
static void *mtarget_slots[40];
static struct msurf *msurfs[8];
static unsigned msurf_count;
static struct mtarget *mtarget_object;
static void *current_target, *stage0_texture;
static int mtarget(void *object) { return object && ((struct mtarget *)object)->vtable == mtarget_slots; }
static HRESULT API tblt(void *self, struct rect *d, void *src, struct rect *s, DWORD flags, void *fx) {
  if (!d || !msurf(src)) return (HRESULT)0x80070057;
  printf("MOCK target Blt dst=%d,%d,%d,%d\n", d->left, d->top, d->right, d->bottom);
  copy_rect(((struct mtarget *)self)->px, 640, d, src, s, flags, fx);
  return 0;
}
static HRESULT API tlock(void *self, void *rect, struct surface_desc *d, DWORD flags, void *event) {
  (void)rect; (void)flags; (void)event;
  d->pitch = 1280; d->surface = ((struct mtarget *)self)->px; d->width = 640; d->height = 480;
  d->format = (struct pixel_format){.size = sizeof(d->format), .flags = 0x40, .bits = 16, .r = 0xf800, .g = 0x7e0, .b = 0x1f};
  return 0;
}

/* DirectDraw 7 surfaces and clipper */
static HRESULT API attach7(void *self, void *other) { (void)self; (void)other; return 0; }
static HRESULT API blt7(void *self, struct rect *d, void *src, struct rect *s, DWORD flags, void *fx) {
  (void)self;
  if (!cfg.blts++) printf("MOCK Blt dst=%d,%d,%d,%d flags=%08x\n", d->left, d->top, d->right, d->bottom, flags);
  /* Round 10: the primary's Blts of a mock surface or a colour fill reach the screen. */
  if (d && (msurf(src) || (flags & 0x400)) && !getenv("MOCK_BROKEN_WINDOW")
      && d->left >= 0 && d->top >= 0 && d->right <= 640 && d->bottom <= 480)
    copy_rect(screen, 640, d, src, s, flags, fx);
  return 0;
}
static HRESULT API flip7(void *self, void *target, DWORD flags) { (void)self; (void)target; (void)flags; cfg.flips++; return 0; }
static void *surface7_slots[40];
static struct object surface7_object = {surface7_slots};
static HRESULT API attached7(void *self, struct caps2 *caps, void **out) { (void)self; (void)caps; *out = &surface7_object; return 0; }
static HRESULT API lock7(void *self, void *rect, struct surface_desc *d, DWORD flags, void *event) {
  (void)self; (void)rect; (void)flags; (void)event; d->pitch = 128; d->surface = pixels; return 0;
}
static HRESULT API set_clipper7(void *self, void *clipper) { (void)self; (void)clipper; return 0; }
/* fx-d3dsav round 9: the normal level loses the exclusive surfaces (Windows, ddraw7.c test_lost_device). */
static HRESULT API is_lost7(void *self) { (void)self; return cfg.level == 0x8 ? (HRESULT)0x887601c2 : 0; }
static HRESULT API restore7(void *self) { (void)self; printf("MOCK Restore\n"); return 0; }
static HRESULT API unlock7(void *self, void *rect) { (void)self; (void)rect; return 0; }
static HRESULT API set_hwnd7(void *self, DWORD flags, uintptr_t window) { (void)self; (void)flags; (void)window; return 0; }
static void *clipper7_slots[10] = {[2] = (void *)release, [8] = (void *)set_hwnd7};
static struct object clipper7_object = {clipper7_slots};

/* IDirect3DDevice7 */
static HRESULT API caps7(void *self, struct device_desc7 *d) {
  (void)self; memset(d, 0, sizeof(*d)); d->texture_op_caps = 0x104f; d->max_stages = 2; d->max_textures = 2; return 0;
}
static HRESULT API texture_formats7(void *self, HRESULT (API *callback)(struct pixel_format *, void *), void *context) {
  (void)self;
  struct pixel_format f = {.size = sizeof(f), .flags = 0x40, .bits = 16, .r = 0xf800, .g = 0x7e0, .b = 0x1f};
  callback(&f, context); return 0;
}
static HRESULT API scene7(void *self) { (void)self; return 0; }
static HRESULT API clear7(void *self, DWORD count, void *rects, DWORD flags, DWORD color, float z, DWORD stencil) {
  (void)self; (void)count; (void)rects; (void)flags; (void)color; (void)z; (void)stencil; return 0;
}
static struct viewport7 viewport_kept;
static DWORD render_states[256];
static unsigned primary_created;
static HRESULT API viewport7(void *self, struct viewport7 *v) {
  (void)self; printf("MOCK SetViewport %ux%u\n", v->width, v->height); viewport_kept = *v; return 0;
}
static HRESULT API state7(void *self, DWORD state, DWORD value) { (void)self; render_states[state & 255] = value; return 0; }
/* Round 12: a textured quad into the mock target copies the stage-0 mock texture 1:1. */
static HRESULT API draw7(void *self, DWORD type, DWORD fvf, void *vertices, DWORD count, DWORD flags) {
  (void)self; (void)type; (void)flags;
  const struct tlvertex *v = vertices;
  if (mtarget(current_target) && msurf(stage0_texture) && fvf == 0x1c4 && count == 4
      && v[3].x - v[0].x == 64.0f && v[3].y - v[0].y == 64.0f) {
    struct rect d = {(int)v[0].x, (int)v[0].y, (int)v[0].x + 64, (int)v[0].y + 64};
    copy_rect(((struct mtarget *)current_target)->px, 640, &d, stage0_texture, 0, 0, 0);
  }
  return 0;
}
static HRESULT API set_texture7(void *self, DWORD stage, void *texture) {
  (void)self; if (!stage) stage0_texture = texture; return 0;
}
static HRESULT API stage_state7(void *self, DWORD stage, DWORD type, DWORD value) {
  (void)self; (void)stage; (void)type; (void)value; return 0;
}
/* Round 12: the state a device keeps (render target, render states, viewport). */
static HRESULT API set_target7(void *self, void *target, DWORD flags) {
  (void)self; (void)flags; printf("MOCK SetRenderTarget %s\n", mtarget(target) ? "offscreen" : "chain"); current_target = target;
  return 0;
}
static HRESULT API get_target7(void *self, void **out) { (void)self; *out = current_target; return 0; }
static HRESULT API get_state7(void *self, DWORD state, DWORD *value) {
  (void)self;
  *value = state == RS_FOGCOLOR && getenv("MOCK_BROKEN_STATE") && primary_created ? 0 : render_states[state & 255];
  return 0;
}
static HRESULT API get_viewport7(void *self, struct viewport7 *v) { (void)self; *v = viewport_kept; return 0; }
static void *device7_slots[40] = {[2] = (void *)release, [3] = (void *)caps7, [4] = (void *)texture_formats7,
  [5] = (void *)scene7, [6] = (void *)scene7, [8] = (void *)set_target7, [9] = (void *)get_target7,
  [10] = (void *)clear7, [13] = (void *)viewport7, [15] = (void *)get_viewport7, [20] = (void *)state7,
  [21] = (void *)get_state7, [25] = (void *)draw7, [35] = (void *)set_texture7, [37] = (void *)stage_state7,
  [38] = (void *)validate};
static struct object device7_object = {device7_slots};

/* IDirect3D7 */
static HRESULT API enum_devices7(void *self, HRESULT (API *callback)(char *, char *, struct device_desc7 *, void *),
                                 void *context) {
  (void)self;
  struct device_desc7 d; memset(&d, 0, sizeof(d)); d.guid = IID_IDirect3DHALDevice;
  callback("HAL", "Direct3D HAL", &d, context); return 0;
}
static HRESULT API create_device7(void *self, const GUID *guid, void *target, void **out) {
  (void)self; (void)guid; printf("MOCK CreateDevice7\n"); current_target = target; *out = &device7_object; return 0;
}
static HRESULT API zbuffer_formats7(void *self, const GUID *guid, HRESULT (API *callback)(struct pixel_format *, void *),
                                    void *context) {
  (void)self; (void)guid;
  struct pixel_format f = {.size = sizeof(f), .flags = 0x400, .bits = 16, .g = 0xffff}; /* DDPF_ZBUFFER, D16 */
  callback(&f, context); return 0;
}
static void *direct3d7_slots[10] = {[2] = (void *)release, [3] = (void *)enum_devices7, [4] = (void *)create_device7,
  [6] = (void *)zbuffer_formats7};
static struct object direct3d7_object = {direct3d7_slots};

/* IDirectDraw7 */
/* round 13 (fx-wormsdd on the integration line): the first QueryInterface(IID_IDirect3D7)
 * of a pristine authored DirectDraw object hands it to Wine's DirectDraw
 * (sdk/win32/ddraw/direct3d.c dd_direct3d_query); GetCaps answers the authored
 * DirectDraw's caps before it and the configured HAL's after it. */
static HRESULT API query7(void *self, const GUID *iid, void **out) {
  (void)self;
  if (!memcmp(iid, &IID_IDirect3D7, sizeof(*iid))) cfg.direct3d_requested = 1;
  *out = &direct3d7_object; return 0;
}
static HRESULT API create_clipper7(void *self, DWORD flags, void **out, void *outer) {
  (void)self; (void)flags; (void)outer; *out = &clipper7_object; return 0;
}
static HRESULT API create_surface7(void *self, struct surface_desc *d, void **out, void *outer) {
  (void)self; (void)outer;
  if (d->caps.caps == (0x40 | 0x4000) || d->caps.caps == (0x1000 | 0x4000)) {
    /* round 10: an OFFSCREENPLAIN|VIDEOMEMORY 2D surface; round 12: a TEXTURE|VIDEOMEMORY texture */
    struct msurf *m = calloc(1, sizeof(*m));
    if (!m) return (HRESULT)0x8007000e;
    m->vtable = msurf_slots; *out = m;
    if (msurf_count < 8) msurfs[msurf_count++] = m;
    printf("MOCK CreateSurface %s %ux%u\n", d->caps.caps & 0x1000 ? "texture" : "offscreen", d->width, d->height);
    return 0;
  }
  if (d->caps.caps == (0x40 | 0x2000 | 0x4000)) { /* round 12: the video-memory render target */
    if (!mtarget_object && !(mtarget_object = calloc(1, sizeof(*mtarget_object)))) return (HRESULT)0x8007000e;
    mtarget_object->vtable = mtarget_slots; *out = mtarget_object;
    printf("MOCK CreateSurface target %ux%u caps=%08x\n", d->width, d->height, d->caps.caps);
    return 0;
  }
  if (d->caps.caps & 0x200) {
    printf("MOCK CreateSurface primary caps=%08x back_buffers=%u\n", d->caps.caps, d->back_buffers);
    primary_created = 1;
    if (getenv("MOCK_BLANK_CONTENTS")) { /* upstream's unload: every video-memory surface discarded */
      for (unsigned i = 0; i < msurf_count; i++) memset(msurfs[i]->px, 0, sizeof(msurfs[i]->px));
      if (mtarget_object) memset(mtarget_object->px, 0, sizeof(mtarget_object->px));
    }
  }
  else if (d->caps.caps & 0x2000) printf("MOCK CreateSurface target %ux%u caps=%08x\n", d->width, d->height, d->caps.caps);
  *out = &surface7_object; return 0;
}
static HRESULT API ddcaps7(void *self, struct ddcaps7 *hal, struct ddcaps7 *hel) {
  (void)self; (void)hel;
  /* sdk/win32/ddraw/device.c get_caps: round 14, CANRENDERWINDOWED is the
   * HAL's own windowed answer (glcaps.c asks gl_caps_window as Wine does). */
  hal->caps2 = cfg.direct3d_requested ? cfg.caps2 : 0x00000800u | 0x00020000u | (cfg.caps2 & 0x00080000u);
  return 0;
}
static HRESULT API restore_mode7(void *self) { (void)self; printf("MOCK RestoreDisplayMode\n"); return 0; }
static HRESULT API cooperative7(void *self, uintptr_t window, DWORD flags) {
  (void)self; printf("MOCK SetCooperativeLevel window=%u flags=%x\n", (unsigned)window, flags); cfg.level = flags; return 0;
}
static HRESULT API test_cooperative7(void *self) { (void)self; return 0; }
static HRESULT API display_mode7(void *self, DWORD w, DWORD h, DWORD bpp, DWORD refresh, DWORD flags) {
  (void)self; (void)refresh; (void)flags; printf("MOCK SetDisplayMode %ux%ux%u\n", w, h, bpp); return 0;
}
static HRESULT API restore_all7(void *self) { (void)self; printf("MOCK RestoreAllSurfaces\n"); return 0; }
static void *directdraw7_slots[30] = {[0] = (void *)query7, [2] = (void *)release, [4] = (void *)create_clipper7,
  [6] = (void *)create_surface7, [11] = (void *)ddcaps7, [19] = (void *)restore_mode7, [20] = (void *)cooperative7,
  [21] = (void *)display_mode7, [25] = (void *)restore_all7, [26] = (void *)test_cooperative7};
static struct object directdraw7_object = {directdraw7_slots};
HRESULT API DirectDrawCreateEx(GUID *guid, void **out, const GUID *iid, void *outer) {
  (void)guid; (void)iid; (void)outer; *out = &directdraw7_object; return 0;
}

int main(int argc, char **argv) {
  if (argc != 5) { fprintf(stderr, "usage: %s caps2 type create_windowed command\n", argv[0]); return 2; }
  setvbuf(stdout, 0, _IONBF, 0);
  surface7_slots[2] = (void *)release; surface7_slots[3] = (void *)attach7; surface7_slots[5] = (void *)blt7;
  surface7_slots[11] = (void *)flip7; surface7_slots[12] = (void *)attached7; surface7_slots[25] = (void *)lock7;
  surface7_slots[28] = (void *)set_clipper7; surface7_slots[32] = (void *)unlock7;
  surface7_slots[24] = (void *)is_lost7; surface7_slots[27] = (void *)restore7;
  msurf_slots[2] = (void *)release; msurf_slots[5] = (void *)mblt; msurf_slots[25] = (void *)mlock;
  msurf_slots[32] = (void *)munlock;
  mtarget_slots[2] = (void *)release; mtarget_slots[3] = (void *)attach7; mtarget_slots[5] = (void *)tblt;
  mtarget_slots[12] = (void *)attached7; mtarget_slots[25] = (void *)tlock; mtarget_slots[32] = (void *)munlock;
  cfg.caps2 = (DWORD)strtoul(argv[1], 0, 16); cfg.type = (HRESULT)strtoul(argv[2], 0, 16);
  cfg.create_windowed = (HRESULT)strtoul(argv[3], 0, 16); cfg.command = argv[4];
  entry();
  return 99; /* entry ends the process itself */
}
