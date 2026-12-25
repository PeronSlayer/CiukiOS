/* DDCAPS2_CANRENDERWINDOWED of the authored DirectDraw. SPDX-License-Identifier:
 * LGPL-2.1-or-later
 *
 * fx-d3dsav round 14 (lead decision 1 on round 13, option a): a program that
 * calls IDirectDraw::GetCaps before QueryInterface(IID_IDirect3D*) reads the
 * authored object's caps. The bit must give the answer Wine's DirectDraw
 * gives after the hand-over: Microsoft, DDCAPS (DX7), "DDCAPS2_
 * CANRENDERWINDOWED: The driver is capable of rendering in windowed mode"
 * (Microsoft Learn, ddraw.h DDCAPS_DX7; link in design record section 18.1),
 * which the DirectX 7 SDK framework (d3denum.cpp) reads to decide whether a
 * device may run in a window. Wine's DirectDraw takes it from WineD3D's
 * adapter (Wine 9 platform patch, dlls/wined3d/adapter_gl.c): the private
 * opengl32 entry gl_caps_window over the read-only capability context of a
 * hidden window (wined3d_caps_gl_ctx_create: a WS_OVERLAPPEDWINDOW window of
 * the screen's size, a double-buffered RGBA pixel format of the current
 * display depth, gl_caps_context, made current with the caller's context
 * saved and restored). dd_gl_window_rendering asks the same question the
 * same way, for the display depth BITS the DirectDraw object found when it
 * was created (WineD3D reads EnumDisplaySettingsExW when Wine's object is
 * created). No GL provider, no capability context, or any missing entry:
 * the bit is clear (the program's Direct3D then has no HAL, which renders
 * nothing in any mode). */
#include "internal.h"
#include <w32/pixelformat.h>
extern void *API GetModuleHandleA(const char *);
extern void *API LoadLibraryA(const char *);
extern void *API GetProcAddress(void *, const char *);
extern BOOL API FreeLibrary(void *);
#define DD_WS_OVERLAPPEDWINDOW 0x00cf0000u
struct dd_wndclass {
  DWORD style;
  void *proc;
  int class_extra, window_extra;
  uintptr_t instance, icon, cursor, background;
  const char *menu, *name;
};
static const char dd_caps_class[] = "CiukiDDrawCaps";
/* An export of a loaded module: opengl32 is loaded by dd_gl_load first;
 * user32 and gdi32 are loaded in every DirectDraw process (native.c loads
 * user32 the same way if not). Host tests replace the three resolvers. */
static void *proc_default(const char *module, const char *name) {
  void *m = GetModuleHandleA(module);
  if (!m)
    m = LoadLibraryA(module);
  return m ? GetProcAddress(m, name) : 0;
}
static void *load_default(const char *module, BOOL *loaded) {
  void *m = GetModuleHandleA(module);
  *loaded = !m;
  return m ? m : LoadLibraryA(module);
}
static BOOL API free_default(void *module) { return FreeLibrary(module); }
void *(*dd_gl_proc)(const char *module, const char *name) = proc_default;
void *(*dd_gl_load)(const char *module, BOOL *loaded) = load_default;
BOOL(API *dd_gl_free)(void *module) = free_default;
/* fx-d3dbeta (lead decision 2 of 2026-12-19, the probe cost): a capability
 * probe of a family with a render node opens a render client, and on i915
 * and radeon without the KMS provider and on vmwgfx that loads and unloads
 * the family's Linux module (src/kernel/drivers/video/drm/drm.h). Windows'
 * DirectDraw reads this bit from the HAL information its display driver
 * reported (DrvGetDirectDrawInfo "returns the capabilities of the graphics
 * hardware": DD_HALINFO, whose ddCaps holds dwCaps2; Microsoft Learn,
 * winddi.h and ddrawint.h), not from a 3D context per object. No Microsoft
 * Learn page states when the driver is asked again. Here the answer is
 * asked once per process, display depth and display generation (the
 * kernel's frame-buffer generation, which a mode change replaces; opengl32
 * gl_caps_generation: a read-only DRM QUERY):
 *  - opengl32's record (gl_caps_recorded_window: 1 or 0, -1 for none of
 *    this generation) holds what any capability context of the process
 *    learned in this generation, WineD3D's adapter included;
 *  - dd_caps_answer holds this module's own answer, for a process in which
 *    opengl32 is loaded only for the question (and unloaded after it, its
 *    record with it): bits 40-47 the display depth asked for, bit 33
 *    valid, bit 32 the answer, the low word the generation it was asked in.
 * The capability window below is created only when neither has an answer of
 * the current generation. Its answer is kept when exactly one probe
 * answered it (gl_caps_probes) and that probe was not a refusal that may be
 * transient (opengl32 CAPS_TRANSIENT: EBUSY, ETIMEDOUT, EAGAIN, a local
 * allocation or context failure); a final refusal is an answer (0) of its
 * generation, as provider.c keeps a refusal for its display. */
static uint64_t dd_caps_answer;
#define DD_CAPS_VALID (1ull << 33)
#define DD_CAPS_WINDOW (1ull << 32)
#define DD_CAPS_BITS(bits) ((uint64_t)((bits) & 0xffu) << 40)
#define DD_CAPS_TRANSIENT 2u /* opengl32 mesa.c CAPS_TRANSIENT */
BOOL dd_gl_window_rendering(DWORD bits) {
  BOOL loaded = 0;
  void *opengl = dd_gl_load("opengl32.dll", &loaded);
  if (!opengl)
    return 0;
  int(API *recorded)(DWORD) = dd_gl_proc("opengl32.dll", "gl_caps_recorded_window");
  BOOL(API *generation_now)(DWORD *) = dd_gl_proc("opengl32.dll", "gl_caps_generation");
  DWORD(API *probes)(DWORD *) = dd_gl_proc("opengl32.dll", "gl_caps_probes");
  int known = recorded ? recorded(bits) : -1;
  DWORD generation = 0, after = 0, last = 0, probes_before = 0;
  BOOL current = known < 0 && generation_now && probes && generation_now(&generation);
  if (current) {
    uint64_t kept = __atomic_load_n(&dd_caps_answer, __ATOMIC_ACQUIRE);
    if ((kept & DD_CAPS_VALID) && (DWORD)kept == generation && (kept & DD_CAPS_BITS(0xff)) == DD_CAPS_BITS(bits))
      known = (kept & DD_CAPS_WINDOW) ? 1 : 0;
  }
  if (known >= 0) {
    if (loaded)
      dd_gl_free(opengl);
    return known ? 1 : 0;
  }
  HGLRC(API *caps_context)(HDC) = dd_gl_proc("opengl32.dll", "gl_caps_context");
  BOOL(API *caps_window)(HDC) = dd_gl_proc("opengl32.dll", "gl_caps_window");
  BOOL(API *make_current)(HDC, HGLRC) = dd_gl_proc("opengl32.dll", "wglMakeCurrent");
  BOOL(API *delete_context)(HGLRC) = dd_gl_proc("opengl32.dll", "wglDeleteContext");
  HGLRC(API *current_context)(void) = dd_gl_proc("opengl32.dll", "wglGetCurrentContext");
  HDC(API *current_dc)(void) = dd_gl_proc("opengl32.dll", "wglGetCurrentDC");
  uint16_t(API *register_class)(const void *) = dd_gl_proc("user32.dll", "RegisterClassA");
  uintptr_t(API *create_window)(DWORD, const char *, const char *, DWORD, int, int, int, int,
                                uintptr_t, uintptr_t, uintptr_t, void *) =
      dd_gl_proc("user32.dll", "CreateWindowExA");
  BOOL(API *destroy_window)(uintptr_t) = dd_gl_proc("user32.dll", "DestroyWindow");
  uintptr_t(API *get_dc)(uintptr_t) = dd_gl_proc("user32.dll", "GetDC");
  int(API *release_dc)(uintptr_t, uintptr_t) = dd_gl_proc("user32.dll", "ReleaseDC");
  int(API *metrics)(int) = dd_gl_proc("user32.dll", "GetSystemMetrics");
  void *def_proc = dd_gl_proc("user32.dll", "DefWindowProcA");
  int(API *choose)(HDC, const PIXELFORMATDESCRIPTOR *) = dd_gl_proc("gdi32.dll", "ChoosePixelFormat");
  int(API *describe)(HDC, int, unsigned, PIXELFORMATDESCRIPTOR *) =
      dd_gl_proc("gdi32.dll", "DescribePixelFormat");
  BOOL(API *set_format)(HDC, int, const PIXELFORMATDESCRIPTOR *) = dd_gl_proc("gdi32.dll", "SetPixelFormat");
  BOOL answer = 0;
  if (current)
    probes_before = probes(&last);
  if (!caps_context || !caps_window || !make_current || !delete_context || !current_context ||
      !current_dc || !register_class || !create_window || !destroy_window || !get_dc || !release_dc ||
      !metrics || !def_proc || !choose || !describe || !set_format)
    goto out;
  struct dd_wndclass wc = {.proc = def_proc, .name = dd_caps_class};
  register_class(&wc); /* a second registration fails; the class stays */
  HDC restore_dc = current_dc();
  HGLRC restore_context = current_context();
  BOOL switched = 0;
  uintptr_t window = create_window(0, dd_caps_class, "CiukiOS DirectDraw caps window",
                                   DD_WS_OVERLAPPEDWINDOW, 0, 0, metrics(0), metrics(1), 0, 0, 0, 0);
  if (!window)
    goto out;
  uintptr_t dc = get_dc(window);
  if (dc) {
    PIXELFORMATDESCRIPTOR pfd = {.nSize = sizeof(pfd), .nVersion = 1,
        .dwFlags = PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_DRAW_TO_WINDOW,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = (uint8_t)bits, .iLayerType = PFD_MAIN_PLANE};
    int format = choose((HDC)dc, &pfd);
    if (format) {
      describe((HDC)dc, format, sizeof(pfd), &pfd);
      set_format((HDC)dc, format, &pfd);
      HGLRC context = caps_context((HDC)dc);
      if (context) {
        switched = 1;
        if (make_current((HDC)dc, context))
          answer = caps_window((HDC)dc) ? 1 : 0;
        make_current(0, 0);
        delete_context(context);
      }
    }
    release_dc(window, dc);
  }
  destroy_window(window);
  if (switched && restore_context)
    make_current(restore_dc, restore_context);
  /* Kept only when one final probe answered it and no mode change replaced
   * the generation meanwhile. */
  if (current && probes(&last) == probes_before + 1 && last != DD_CAPS_TRANSIENT &&
      generation_now(&after) && after == generation)
    __atomic_store_n(&dd_caps_answer,
                     DD_CAPS_BITS(bits) | DD_CAPS_VALID | (answer ? DD_CAPS_WINDOW : 0) | generation,
                     __ATOMIC_RELEASE);
out:
  if (loaded)
    dd_gl_free(opengl);
  return answer;
}
/* fx-voodoo12 round 3: the board's presence for DirectDraw's enumeration,
 * opengl32's own answer (gl_board_query: a QUERY of the kernel owner, no
 * session; FALSE without a board or with the 3dfx setting "disable"). */
BOOL dd_gl_board(DWORD info[4]) {
  BOOL loaded = 0, answer = 0;
  void *opengl = dd_gl_load("opengl32.dll", &loaded);
  if (!opengl)
    return 0;
  BOOL(API *query)(DWORD *) = dd_gl_proc("opengl32.dll", "gl_board_query");
  if (query)
    answer = query(info) ? 1 : 0;
  if (loaded)
    dd_gl_free(opengl);
  return answer;
}
/* fx-d3d89 round 2: the primary display adapter's identity, the answer
 * WineD3D's primary adapter takes too (opengl32 gl_adapter_query: the
 * kernel's display record, PCI vendor and device and video memory, and the
 * device's name in Control Panel). FALSE without opengl32, the entry or an
 * answer; DESCRIPTION then holds an empty string. */
BOOL dd_gl_adapter(DWORD info[4], char *description, DWORD size) {
  BOOL loaded = 0, answer = 0;
  if (size)
    description[0] = 0;
  void *opengl = dd_gl_load("opengl32.dll", &loaded);
  if (!opengl)
    return 0;
  BOOL(API *query)(DWORD *, char *, DWORD) = dd_gl_proc("opengl32.dll", "gl_adapter_query");
  if (query)
    answer = query(info, description, size) ? 1 : 0;
  if (loaded)
    dd_gl_free(opengl);
  return answer;
}
