/* fx-gworms: the real Team17 DirectX2D.dll (Worms Armageddon 3.0, link date
 * 1999-04-20) on the production DirectDraw and GDI of this tree, in the i386
 * PE replay of test_ddraw.py. Local only: the DLL and the four font sheets
 * are read at run time from the owner's CD tree (extracted under build/ by
 * the test, never tracked); the test skips without them.
 *
 * DirectX2D.dll is mapped by a small loader below (sections, base
 * relocations, imports by name). Its DDRAW and GDI32 imports bind to the
 * production code linked into this EXE (DirectDrawCreate,
 * DirectDrawEnumerateA, GetObjectA, DeleteObject); KERNEL32 and USER32
 * imports bind to the minimal stand-ins below (its MSVC 5 CRT start-up, the
 * T17 window, LoadImageA(LR_LOADFROMFILE|LR_CREATEDIBSECTION) as the
 * production user32 dib_to_section builds it). Files and executable memory
 * come from Linux i386 system calls of the H1 adapter process.
 *
 * The sequence is the one wa.exe and Team17's DXMfc.dll run when the
 * frontend opens (wa.exe 483CC0h): _reDisplayOpenVideo(640, 480, 8, 3, 0),
 * the backdrop through _reBitmapLoad, the stars sheet through DXMfc's
 * CSpriteList::Create (2564Eh: CDXImage::Load 246F0h, then one
 * CSprite::Create(24, 24, 1) per frame), and CDxFont::InitFonts("Graphics")
 * (1292Fh): StdFont/MedFont/BigFont with CSprite::Create flags 4 and SmlFont
 * with flags 8, one sprite per glyph sized to its non-blank rows and columns
 * (CDxFont::Create 121C3h). CSprite::Create (24D8Ah) is
 * _reBitmapCreate(w, h, 10000h, flags); CDxFont::Create ignores its result
 * and copies the glyph through _reBitmapGetWritePtr (24855h), which is the
 * T23 crash DirectX2D.dll+23C7h when the bitmap handle is NULL.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/ddraw/internal.h"
#include <w32/gdi32.h>
#include "../../../../sdk/win32/user32/bmpfile.h"

/* ---- Linux i386 system calls of the adapter process ---------------------- */
/* The sixth argument (EBP) is always 0 here: mmap2's page offset. */
static LONG sys(DWORD n, DWORD a, DWORD b, DWORD c, DWORD d, DWORD e, DWORD f) {
  (void)f;
  LONG r;
  __asm__ volatile("push %%ebp\n\txor %%ebp, %%ebp\n\tint $0x80\n\tpop %%ebp"
                   : "=a"(r)
                   : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e)
                   : "memory", "cc");
  return r;
}
static DWORD length(const char *s) {
  DWORD n = 0;
  while (s[n])
    n++;
  return n;
}
static void say(const char *s) { sys(4, 1, (DWORD)(uintptr_t)s, length(s), 0, 0, 0); }
static void hex(DWORD v) {
  char b[11] = "0x";
  for (int i = 0; i < 8; i++)
    b[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
  b[10] = 0;
  say(b);
}
static void dec(DWORD v) {
  char b[12];
  int i = 11;
  b[i] = 0;
  do
    b[--i] = (char)('0' + v % 10);
  while ((v /= 10) && i);
  say(b + i);
}
static void *pages(DWORD n, DWORD prot) {
  LONG r = sys(192, 0, (n + 4095) & ~4095u, prot, 0x22, (DWORD)-1, 0);
  return (DWORD)r >= 0xfffff001u ? 0 : (void *)(uintptr_t)r;
}
/* Whole file, page-allocated; NULL when absent. '\\' becomes '/'. */
static uint8_t *slurp(const char *name, DWORD *size) {
  char path[260];
  DWORD i = 0;
  for (; name[i] && i < sizeof(path) - 1; i++)
    path[i] = name[i] == '\\' ? '/' : name[i];
  path[i] = 0;
  LONG fd = sys(5, (DWORD)(uintptr_t)path, 0, 0, 0, 0, 0);
  if (fd < 0)
    return 0;
  LONG n = sys(19, (DWORD)fd, 0, 2, 0, 0, 0);
  sys(19, (DWORD)fd, 0, 0, 0, 0, 0);
  uint8_t *p = n > 0 ? pages((DWORD)n, 3) : 0;
  DWORD got = 0;
  while (p && got < (DWORD)n) {
    LONG r = sys(3, (DWORD)fd, (DWORD)(uintptr_t)(p + got), (DWORD)n - got, 0, 0, 0);
    if (r <= 0)
      break;
    got += (DWORD)r;
  }
  sys(6, (DWORD)fd, 0, 0, 0, 0, 0);
  if (!p || got != (DWORD)n)
    return 0;
  *size = got;
  return p;
}
static DWORD u16(const uint8_t *p) { return p[0] | (DWORD)p[1] << 8; }
static DWORD u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }
static int same(const char *a, const char *b) {
  for (;; a++, b++) {
    unsigned x = (uint8_t)*a, y = (uint8_t)*b;
    if (x >= 'a' && x <= 'z')
      x -= 32;
    if (y >= 'a' && y <= 'z')
      y -= 32;
    if (x != y)
      return 0;
    if (!x)
      return 1;
  }
}

/* ---- display transport (T23: Savage IX, 1024x768x32 desktop) ------------- */
static struct dd_lease current;
static uint64_t now;
static DWORD frames, grants;
static BOOL display(struct dd_display *out) {
  static const struct dd_mode modes[] = {{640, 480, 8},   {640, 480, 16},
                                         {640, 480, 32},  {800, 600, 8},
                                         {800, 600, 16},  {800, 600, 32},
                                         {1024, 768, 8},  {1024, 768, 16},
                                         {1024, 768, 32}};
  *out = (struct dd_display){.width = 1024, .height = 768, .bpp = 32,
                             .vram = 15532032, .count = 9};
  for (DWORD i = 0; i < 9; i++)
    out->modes[i] = modes[i];
  return 1;
}
static DDRESULT lease(uintptr_t h, DWORD w, DWORD y, DWORD b, struct dd_lease *out) {
  (void)h;
  current = (struct dd_lease){1, current.token + 1, current.generation + 1, w, y, b, w * (b / 8), 0};
  grants++;
  *out = current;
  return 0;
}
static void revoke(uintptr_t h) { (void)h; current.active = 0; }
static void poll(uintptr_t h, struct dd_lease *out) { (void)h; *out = current; }
static DDRESULT frame(const struct dd_lease *l, const struct w32_dib *d) {
  (void)d;
  if (!l->active || l->token != current.token)
    return DDERR_SURFACELOST;
  frames++;
  return 0;
}
static DDRESULT palette(const struct dd_lease *l, DWORD first, DWORD count, const DWORD *in) {
  (void)first; (void)count; (void)in;
  return l->active && l->token == current.token ? 0 : DDERR_SURFACELOST;
}
static uint64_t clock_ns(void) { return now; }
static void wait_ns(uint64_t target) { now = target; }
const struct dd_backend dd_native_backend = {0};
void dd_native_start(void) {}
void dd_native_stop(void) {}
DDRESULT dd_native_window_mode(uintptr_t h, DWORD w, DWORD y) { (void)h; (void)w; (void)y; return DDERR_UNSUPPORTED; }
DDRESULT dd_native_exclusive_window(uintptr_t h, BOOL changes, BOOL band) { (void)h; (void)band; (void)changes; return DDERR_UNSUPPORTED; }
BOOL dd_native_window_live(uintptr_t h) { return !!h; }
DDRESULT dd_native_fullscreen_window(uintptr_t h, DWORD w, DWORD y) { (void)h; (void)w; (void)y; return DDERR_UNSUPPORTED; }
void dd_native_exclusive_end(uintptr_t o, uintptr_t h, BOOL c) { (void)o; (void)h; (void)c; }
void dd_native_exclusive_primary(uintptr_t h) { (void)h; }
DDRESULT dd_native_exclusive_show(uintptr_t h, BOOL mode) { (void)h; (void)mode; return 0; }
void dd_native_exclusive_shown(uintptr_t h) { (void)h; } /* fx-hlreturn round 7 */
void dd_native_record_modes(DWORD g, DWORD f, DWORD w, DWORD h, DWORD b, DWORD n, DWORD s) {
  (void)g; (void)f; (void)w; (void)h; (void)b; (void)n; (void)s;
}
static const struct dd_backend backend = {.display = display, .lease = lease, .release = revoke,
                                          .poll = poll, .frame = frame, .palette = palette,
                                          .clock_ns = clock_ns, .wait_ns = wait_ns};

/* ---- KERNEL32 stand-ins for DirectX2D's MSVC 5 CRT ----------------------- */
static uint8_t *arena;
static DWORD arena_used, last_error, tls[64], tls_count;
#define ARENA (64u << 20)
static void *W32API k_HeapAlloc(void *h, DWORD f, DWORD n) {
  (void)h; (void)f;
  DWORD need = (n + 15) & ~15u;
  if (!arena || need > ARENA - arena_used)
    return 0;
  void *p = arena + arena_used; /* fresh mmap pages: already zero */
  arena_used += need;
  return p;
}
static BOOL W32API k_HeapFree(void *h, DWORD f, void *p) { (void)h; (void)f; (void)p; return 1; }
static void *W32API k_HeapCreate(DWORD f, DWORD i, DWORD m) { (void)f; (void)i; (void)m; return (void *)0x00150000; }
static BOOL W32API k_HeapDestroy(void *h) { (void)h; return 1; }
static void *W32API k_VirtualAlloc(void *at, DWORD n, DWORD type, DWORD prot) {
  (void)type; (void)prot;
  return at ? at : pages(n, 3); /* reserve commits; a later commit is in place */
}
static BOOL W32API k_VirtualFree(void *p, DWORD n, DWORD type) { (void)p; (void)n; (void)type; return 1; }
static BOOL W32API k_FindClose(void *h) { (void)h; return 1; }
static void *W32API k_FindFirstFileA(const char *n, void *d) { (void)n; (void)d; last_error = 2; return (void *)-1; }
static void W32API k_Sleep(DWORD ms) { now += (uint64_t)ms * 1000000u; }
static void W32API k_SetLastError(DWORD e) { last_error = e; }
static DWORD W32API k_GetLastError(void) { return last_error; }
static void W32API k_GetStartupInfoA(DWORD *p) { for (int i = 0; i < 17; i++) p[i] = 0; p[0] = 68; }
#define FILE_HANDLE(h) ((DWORD)(uintptr_t)(h) >= 0x100u && (DWORD)(uintptr_t)(h) < 0x200u)
static DWORD W32API k_GetFileType(void *h) { return FILE_HANDLE(h) ? 1 : 0; }
static int W32API k_GetLocaleInfo(DWORD l, DWORD t, void *b, int n) { (void)l; (void)t; (void)b; (void)n; return 0; }
static char *W32API k_GetCommandLineA(void) { static char line[] = "wa.exe"; return line; }
static DWORD W32API k_GetVersion(void) { return 0xc0000000u | (2222u << 16) | 0x0a04u; }
static void *W32API k_GetProcAddress(void *m, const char *n) { (void)m; (void)n; return 0; }
static void *W32API k_GetModuleHandleA(const char *n) { (void)n; return 0; }
static void W32API k_CriticalSection(void *c) { (void)c; }
static void W32API k_ExitProcess(DWORD code) { say("DX2D ExitProcess\n"); sys(1, code, 0, 0, 0, 0, 0); }
/* Read-only files for the CRT's fopen (DirectX2D's palette reader): handle
 * = Linux fd + 0x100; names relative to the replay directory. */
static BOOL W32API k_CloseHandle(void *h) {
  if (FILE_HANDLE(h))
    sys(6, (DWORD)(uintptr_t)h - 0x100u, 0, 0, 0, 0, 0);
  return 1;
}
static BOOL W32API k_ReadFile(void *h, void *d, DWORD n, DWORD *got, void *o) {
  (void)o;
  LONG r = FILE_HANDLE(h) ? sys(3, (DWORD)(uintptr_t)h - 0x100u, (DWORD)(uintptr_t)d, n, 0, 0, 0) : -9;
  if (got) *got = r > 0 ? (DWORD)r : 0;
  if (r < 0) { last_error = 6; return 0; }
  return 1;
}
static DWORD W32API k_SetFilePointer(void *h, LONG at, LONG *hi, DWORD how) {
  if (!FILE_HANDLE(h) || (hi && *hi != (at < 0 ? -1 : 0))) { last_error = 6; return 0xffffffffu; }
  LONG r = sys(19, (DWORD)(uintptr_t)h - 0x100u, (DWORD)at, how, 0, 0, 0);
  if (r < 0) { last_error = 131; return 0xffffffffu; }
  if (hi) *hi = 0;
  return (DWORD)r;
}
static BOOL W32API k_TerminateProcess(void *h, DWORD code) { (void)h; say("DX2D TerminateProcess\n"); sys(1, code, 0, 0, 0, 0, 0); return 0; }
static void *W32API k_GetCurrentProcess(void) { return (void *)-1; }
static DWORD W32API k_GetCurrentThreadId(void) { return 1; }
static DWORD W32API k_TlsAlloc(void) { return tls_count < 64 ? tls_count++ : 0xffffffffu; }
static BOOL W32API k_TlsSetValue(DWORD i, DWORD v) { if (i >= 64) return 0; tls[i] = v; return 1; }
static DWORD W32API k_TlsGetValue(DWORD i) { return i < 64 ? tls[i] : 0; }
static BOOL W32API k_TlsFree(DWORD i) { (void)i; return 1; }
static void W32API k_OutputDebugStringA(const char *s) { say("DX2D debug: "); say(s); say("\n"); }
static DWORD W32API k_SetHandleCount(DWORD n) { return n; }
static void *W32API k_GetStdHandle(DWORD n) { (void)n; return (void *)-1; }
static BOOL W32API k_WriteFile(void *h, const void *d, DWORD n, DWORD *got, void *o) {
  (void)h; (void)d; (void)o;
  if (got) *got = n;
  return 1;
}
static DWORD W32API k_GetModuleFileNameA(void *m, char *out, DWORD n) {
  (void)m;
  static const char name[] = "C:\\Team17\\Worms_Armageddon\\DirectX2D.dll";
  DWORD i = 0;
  for (; name[i] && i + 1 < n; i++)
    out[i] = name[i];
  if (n)
    out[i] = 0;
  return i;
}
static BOOL W32API k_GetCPInfo(DWORD cp, uint8_t *info) {
  (void)cp;
  for (int i = 0; i < 20; i++) info[i] = 0;
  info[0] = 1;  /* MaxCharSize */
  info[4] = '?';
  return 1;
}
static DWORD W32API k_GetACP(void) { return 1252; }
static DWORD W32API k_GetOEMCP(void) { return 437; }
static BOOL W32API k_FreeEnvironmentStrings(void *p) { (void)p; return 1; }
static char *W32API k_GetEnvironmentStrings(void) { static char empty[2]; return empty; }
static void *W32API k_GetEnvironmentStringsW(void) { return 0; }
static int W32API k_MultiByteToWideChar(DWORD cp, DWORD f, const char *s, int n, uint16_t *d, int m) {
  (void)cp; (void)f;
  if (n < 0) n = (int)length(s) + 1;
  if (!m) return n;
  int i = 0;
  for (; i < n && i < m; i++) d[i] = (uint8_t)s[i];
  return i;
}
static int W32API k_WideCharToMultiByte(DWORD cp, DWORD f, const uint16_t *s, int n, char *d, int m,
                                        const char *def, BOOL *used) {
  (void)cp; (void)f; (void)def;
  if (used) *used = 0;
  if (n < 0) { n = 0; while (s[n]) n++; n++; }
  if (!m) return n;
  int i = 0;
  for (; i < n && i < m; i++) d[i] = (char)(s[i] < 256 ? s[i] : '?');
  return i;
}
static LONG W32API k_InterlockedIncrement(LONG *p) { return ++*p; }
static LONG W32API k_InterlockedDecrement(LONG *p) { return --*p; }
static BOOL W32API k_SetStdHandle(DWORD n, void *h) { (void)n; (void)h; return 1; }
static BOOL W32API k_FlushFileBuffers(void *h) { (void)h; return 1; }
static void *W32API k_CreateFileA(const char *n, DWORD a, DWORD s, void *sa, DWORD c, DWORD f, void *t) {
  (void)s; (void)sa; (void)f; (void)t;
  char path[260];
  DWORD i = 0;
  for (; n[i] && i < sizeof(path) - 1; i++)
    path[i] = n[i] == '\\' ? '/' : n[i];
  path[i] = 0;
  LONG fd = (a & 0x40000000u) || c != 3 ? -13 : sys(5, (DWORD)(uintptr_t)path, 0, 0, 0, 0, 0);
  if (fd < 0 || fd >= 0x100) {
    if (fd >= 0) sys(6, (DWORD)fd, 0, 0, 0, 0, 0);
    last_error = fd == -13 ? 5 : 2;
    return (void *)-1;
  }
  return (void *)(uintptr_t)(fd + 0x100);
}
static int W32API k_LCMapString(DWORD l, DWORD f, const void *s, int n, void *d, int m) {
  (void)l; (void)f; (void)s; (void)n; (void)d; (void)m;
  return 0;
}
static BOOL W32API k_GetStringTypeA(DWORD l, DWORD t, const char *s, int n, uint16_t *o) {
  (void)l; (void)t; (void)s; (void)n; (void)o;
  return 0;
}
static BOOL W32API k_GetStringTypeW(DWORD t, const uint16_t *s, int n, uint16_t *o) {
  (void)t; (void)s; (void)n; (void)o;
  return 0;
}
static void *W32API k_LoadLibraryA(const char *n) { (void)n; return 0; }
static BOOL W32API k_SetEndOfFile(void *h) { (void)h; return 1; }

/* ---- USER32 stand-ins ------------------------------------------------------ */
static int W32API u_ShowCursor(BOOL b) { return b ? 1 : 0; }
static BOOL W32API u_LockWindowUpdate(uintptr_t h) { (void)h; return 1; }
static BOOL W32API u_UnregisterClassA(const char *n, void *h) { (void)n; (void)h; return 1; }
static BOOL W32API u_DestroyWindow(uintptr_t h) { (void)h; return 1; }
static uintptr_t W32API u_SetFocus(uintptr_t h) { (void)h; return 0; }
static LONG W32API u_DefWindowProcA(uintptr_t h, DWORD m, DWORD w, LONG l) { (void)h; (void)m; (void)w; (void)l; return 0; }
static uint16_t W32API u_RegisterClassA(const void *c) { (void)c; return 0xc017; }
static int W32API u_GetSystemMetrics(int i) { return i == 0 ? 1024 : i == 1 ? 768 : 0; }
static uintptr_t W32API u_CreateWindowExA(DWORD ex, const char *c, const char *t, DWORD s, int x, int y,
                                          int w, int h, uintptr_t p, void *m, void *i, void *param) {
  (void)ex; (void)c; (void)t; (void)s; (void)x; (void)y; (void)w; (void)h; (void)p; (void)m; (void)i; (void)param;
  return 2; /* the T17 window */
}
static BOOL W32API u_ShowWindow(uintptr_t h, int n) { (void)h; (void)n; return 1; }
static BOOL W32API u_UpdateWindow(uintptr_t h) { (void)h; return 1; }
/* LoadImageA(NULL, file, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE|LR_CREATEDIBSECTION)
 * as sdk/win32/user32/dialog.c builds it for an uncompressed DIB: the
 * production file framing and admission (bmpfile.h bmp_file_frame,
 * bmp_dib_admit, as bitmap_file and dib_to_bitmap_fixed call them), then
 * dib_to_section: a DIB section with the file's header and colour table and
 * the file's rows. Resource loads (no LR_LOADFROMFILE) find nothing. */
static DWORD loads, load_failures;
static HGDIOBJ W32API u_LoadImageA(void *instance, const char *name, DWORD type, int cx, int cy, DWORD flags) {
  (void)instance;
  if (type != 0 || cx || cy || (flags & 0x2010u) != 0x2010u)
    return 0;
  loads++;
  DWORD size = 0;
  uint32_t dib_bytes = 0, bits_off = 0, at = 0, rle = 0;
  struct dib_layout d;
  uint8_t *file = slurp(name, &size);
  const uint8_t *dib = file ? file + BMP_FILE_HEADER : 0;
  if (!file || !bmp_file_frame(file, size, &dib_bytes, &bits_off) ||
      !bmp_dib_admit(dib, dib_bytes, bits_off, &d, &at, &rle) || rle) {
    say("DX2D LoadImageA refused ");
    say(name);
    say("\n");
    load_failures++;
    return 0;
  }
  void *bits = 0;
  HGDIOBJ h = CreateDIBSection(0, (const BITMAPINFO *)dib, 0, &bits, 0, 0);
  if (!h || !bits) {
    load_failures++;
    return 0;
  }
  w32_copy(bits, dib + at, d.size);
  return h;
}

/* ---- the loader ------------------------------------------------------------- */
struct bind {
  const char *dll, *name;
  void *proc;
};
#define K(n, f) {"KERNEL32.dll", n, (void *)f}
#define U(n, f) {"USER32.dll", n, (void *)f}
static const struct bind binds[] = {
    K("FindClose", k_FindClose), K("FindFirstFileA", k_FindFirstFileA), K("Sleep", k_Sleep),
    K("SetLastError", k_SetLastError), K("GetStartupInfoA", k_GetStartupInfoA),
    K("GetFileType", k_GetFileType), K("GetLocaleInfoW", k_GetLocaleInfo),
    K("GetLocaleInfoA", k_GetLocaleInfo), K("GetCommandLineA", k_GetCommandLineA),
    K("GetVersion", k_GetVersion), K("HeapAlloc", k_HeapAlloc), K("HeapFree", k_HeapFree),
    K("GetProcAddress", k_GetProcAddress), K("GetModuleHandleA", k_GetModuleHandleA),
    K("InitializeCriticalSection", k_CriticalSection), K("DeleteCriticalSection", k_CriticalSection),
    K("EnterCriticalSection", k_CriticalSection), K("LeaveCriticalSection", k_CriticalSection),
    K("ExitProcess", k_ExitProcess), K("GetLastError", k_GetLastError), K("CloseHandle", k_CloseHandle),
    K("ReadFile", k_ReadFile), K("SetFilePointer", k_SetFilePointer), K("TerminateProcess", k_TerminateProcess),
    K("GetCurrentProcess", k_GetCurrentProcess), K("GetCurrentThreadId", k_GetCurrentThreadId),
    K("TlsSetValue", k_TlsSetValue), K("TlsAlloc", k_TlsAlloc), K("TlsFree", k_TlsFree),
    K("OutputDebugStringA", k_OutputDebugStringA), K("TlsGetValue", k_TlsGetValue),
    K("SetHandleCount", k_SetHandleCount), K("GetStdHandle", k_GetStdHandle), K("WriteFile", k_WriteFile),
    K("GetModuleFileNameA", k_GetModuleFileNameA), K("GetCPInfo", k_GetCPInfo), K("GetACP", k_GetACP),
    K("GetOEMCP", k_GetOEMCP), K("FreeEnvironmentStringsA", k_FreeEnvironmentStrings),
    K("MultiByteToWideChar", k_MultiByteToWideChar), K("FreeEnvironmentStringsW", k_FreeEnvironmentStrings),
    K("GetEnvironmentStrings", k_GetEnvironmentStrings), K("GetEnvironmentStringsW", k_GetEnvironmentStringsW),
    K("WideCharToMultiByte", k_WideCharToMultiByte), K("HeapDestroy", k_HeapDestroy),
    K("HeapCreate", k_HeapCreate), K("VirtualFree", k_VirtualFree), K("VirtualAlloc", k_VirtualAlloc),
    K("InterlockedDecrement", k_InterlockedDecrement), K("InterlockedIncrement", k_InterlockedIncrement),
    K("SetStdHandle", k_SetStdHandle), K("FlushFileBuffers", k_FlushFileBuffers),
    K("CreateFileA", k_CreateFileA), K("LCMapStringA", k_LCMapString), K("LCMapStringW", k_LCMapString),
    K("GetStringTypeA", k_GetStringTypeA), K("GetStringTypeW", k_GetStringTypeW),
    K("LoadLibraryA", k_LoadLibraryA), K("SetEndOfFile", k_SetEndOfFile),
    U("ShowCursor", u_ShowCursor), U("LockWindowUpdate", u_LockWindowUpdate),
    U("UnregisterClassA", u_UnregisterClassA), U("DestroyWindow", u_DestroyWindow),
    U("LoadImageA", u_LoadImageA), U("SetFocus", u_SetFocus), U("DefWindowProcA", u_DefWindowProcA),
    U("RegisterClassA", u_RegisterClassA), U("GetSystemMetrics", u_GetSystemMetrics),
    U("CreateWindowExA", u_CreateWindowExA), U("ShowWindow", u_ShowWindow),
    U("UpdateWindow", u_UpdateWindow),
    {"GDI32.dll", "DeleteObject", (void *)DeleteObject},
    {"GDI32.dll", "GetObjectA", (void *)GetObjectA},
    {"DDRAW.dll", "DirectDrawCreate", (void *)DirectDrawCreate},
    {"DDRAW.dll", "DirectDrawEnumerateA", (void *)DirectDrawEnumerateA},
};
static uint8_t *image;
static DWORD image_size;
static int map_dll(const char *name) {
  DWORD size = 0;
  uint8_t *file = slurp(name, &size);
  if (!file || size < 0x400 || u16(file) != 0x5a4d)
    return 1;
  const uint8_t *nt = file + u32(file + 0x3c);
  if (u32(nt) != 0x4550 || u16(nt + 4) != 0x14c)
    return 2;
  DWORD sections = u16(nt + 6), optional = u16(nt + 20);
  const uint8_t *opt = nt + 24;
  DWORD base = u32(opt + 28);
  image_size = u32(opt + 56);
  image = pages(image_size, 7);
  if (!image)
    return 3;
  w32_copy(image, file, u32(opt + 60));
  const uint8_t *section = opt + optional;
  for (DWORD i = 0; i < sections; i++, section += 40) {
    DWORD va = u32(section + 12), raw = u32(section + 16), at = u32(section + 20);
    if (raw && at + raw <= size && va + raw <= image_size)
      w32_copy(image + va, file + at, raw);
  }
  DWORD delta = (DWORD)(uintptr_t)image - base;
  const uint8_t *dirs = opt + 96;
  for (DWORD at = u32(dirs + 5 * 8), end = at + u32(dirs + 5 * 8 + 4); at && at < end;) {
    DWORD page = u32(image + at), block = u32(image + at + 4);
    if (block < 8)
      return 4;
    for (DWORD e = 8; e < block; e += 2) {
      DWORD entry = u16(image + at + e);
      if ((entry >> 12) == 3)
        *(DWORD *)(image + page + (entry & 0xfff)) += delta;
      else if (entry >> 12)
        return 5;
    }
    at += block;
  }
  for (DWORD at = u32(dirs + 8); u32(image + at + 12); at += 20) {
    const char *dll = (const char *)image + u32(image + at + 12);
    DWORD names = u32(image + at) ? u32(image + at) : u32(image + at + 16);
    DWORD *slot = (DWORD *)(image + u32(image + at + 16));
    for (DWORD *thunk = (DWORD *)(image + names); *thunk; thunk++, slot++) {
      if (*thunk & 0x80000000u)
        return 6;
      const char *proc = (const char *)image + *thunk + 2;
      void *found = 0;
      for (DWORD i = 0; i < sizeof(binds) / sizeof(binds[0]) && !found; i++)
        if (same(binds[i].dll, dll) && same(binds[i].name, proc))
          found = binds[i].proc;
      if (!found) {
        say("MISSING import ");
        say(dll);
        say("!");
        say(proc);
        say("\n");
        return 7;
      }
      *slot = (DWORD)(uintptr_t)found;
    }
  }
  return 0;
}
static void *export(const char *name) {
  const uint8_t *nt = image + u32(image + 0x3c);
  DWORD dir = u32(nt + 24 + 96);
  DWORD count = u32(image + dir + 24), funcs = u32(image + dir + 28), names = u32(image + dir + 32),
        ordinals = u32(image + dir + 36);
  for (DWORD i = 0; i < count; i++)
    if (same((const char *)image + u32(image + names + 4 * i), name))
      return image + u32(image + funcs + 4 * u16(image + ordinals + 2 * i));
  return 0;
}

/* ---- DirectX2D exports (fastcall, as wa.exe and DXMfc.dll call them) ----- */
typedef DWORD(__fastcall *open_video_fn)(DWORD w, DWORD h, DWORD bpp, DWORD buffers, DWORD z);
typedef DWORD(__fastcall *create_fn)(void **out, DWORD w, DWORD h, DWORD format, DWORD flags);
typedef DWORD(__fastcall *load_fn)(void **out, const char *name, DWORD flags, void *palette);
typedef DWORD(__fastcall *write_ptr_fn)(void *bitmap, uint8_t **pixels, LONG *pitch);
typedef DWORD(__fastcall *release_ptr_fn)(void *bitmap, uint8_t *pixels);
typedef DWORD(__fastcall *destroy_fn)(void **bitmap);
/* fx-wormsflick: _reDisplaySwapBuffers@0 (100019C0h): Flip(primary,
 * mode 3 ? back buffer : NULL, DDFLIP_WAIT), Restore on SURFACELOST. */
typedef DWORD(__fastcall *swap_fn)(void);
static open_video_fn open_video;
static create_fn create;
static load_fn load;
static write_ptr_fn write_ptr;
static release_ptr_fn release_ptr;
static destroy_fn destroy;
/* DirectX2D's IDirectDraw2 (10002A7CCh): re-run a refused CreateSurface with
 * _reBitmapCreate's DDSURFACEDESC (10002480h) to name the DirectDraw result. */
static DDRESULT probe(DWORD w, DWORD h, DWORD flags) {
  DD *dd = *(DD **)(image + 0x2a7cc);
  DWORD caps = DDSCAPS_OFFSCREENPLAIN;
  if (flags & 2) caps = 0x1040;
  if (flags & 4) caps |= DDSCAPS_SYSTEMMEMORY;
  if (flags & 8) caps |= DDSCAPS_VIDEOMEMORY;
  DDDESC desc = {.size = sizeof(desc), .flags = 0x1007, .height = h, .width = w,
                 .pixel = {32, DDPF_RGB | DDPF_PALETTEINDEXED8, 0, 8, 0, 0, 0, 0}, .caps = caps};
  DD *s = 0;
  DDRESULT r = ((DDRESULT(W32API *)(DD *, const DDDESC *, DD **, void *))dd->vt[6])(dd, &desc, &s, 0);
  if (!r)
    ((DWORD(W32API *)(DD *))s->vt[2])(s);
  return r;
}
static DWORD sprites, refused, first_code, first_hr, first_w, first_h;
/* CSprite::Create(w, h, flags) + the copy CDxFont::Create (100124EEh) and
 * CSpriteList::Create (100257DCh) make through _reBitmapGetWritePtr. */
static int sprite(DWORD w, DWORD h, DWORD flags, const uint8_t *from, DWORD from_pitch) {
  void *bitmap = 0;
  DWORD code = create(&bitmap, w, h, 0x10000, flags);
  sprites++;
  if (code || !bitmap) {
    if (!refused++) {
      first_code = code;
      /* _reBitmapCreate refuses a non-positive size before CreateSurface. */
      first_hr = (LONG)w > 0 && (LONG)h > 0 ? (DWORD)probe(w, h, flags) : 0;
      first_w = w;
      first_h = h;
    }
    return 0; /* DXMfc's font path would now call _reBitmapGetWritePtr(NULL) */
  }
  uint8_t *pixels = 0;
  LONG pitch = 0;
  /* 0, or 100003Ch after DDERR_SURFACELOST -> Restore -> Lock (100023E6h). */
  DWORD locked = write_ptr(bitmap, &pixels, &pitch);
  if ((locked && locked != 0x100003cu) || !pixels || pitch < (LONG)w)
    return 1;
  for (DWORD y = 0; y < h; y++)
    for (DWORD x = 0; x < w; x++)
      pixels[y * (DWORD)pitch + x] = from[y * from_pitch + x];
  release_ptr(bitmap, pixels);
  return 0;
}
/* DXMfc CDXImage::Load (100246F0h): LoadImageA(resource), then
 * LoadImageA(NULL, name, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE|LR_CREATEDIBSECTION),
 * GetObjectA(sizeof(DIBSECTION)), 8 bpp only, rows copied top-down from
 * dsBm.bmBits (bottom-up when bmHeight > 0). */
struct dx_image {
  uint8_t *bits;
  DWORD width, height;
};
static int dx_image_load(struct dx_image *out, const char *name) {
  HGDIOBJ h = u_LoadImageA((void *)0x400000, name, 0, 0, 0, 0x2000);
  if (!h)
    h = u_LoadImageA(0, name, 0, 0, 0, 0x2010);
  DIBSECTION ds;
  if (!h || GetObjectA(h, 0x54, &ds) == 0 || ds.dsBm.bmBitsPixel != 8)
    return 1;
  out->width = (DWORD)ds.dsBm.bmWidth;
  out->height = (DWORD)(ds.dsBm.bmHeight < 0 ? -ds.dsBm.bmHeight : ds.dsBm.bmHeight);
  out->bits = k_HeapAlloc(0, 0, out->width * out->height);
  const uint8_t *row = ds.dsBm.bmBits;
  LONG step = ds.dsBm.bmWidthBytes;
  if (ds.dsBm.bmHeight > 0) {
    row += (out->height - 1) * (DWORD)step;
    step = -step;
  }
  for (DWORD y = 0; y < out->height; y++, row += step)
    w32_copy(out->bits + y * out->width, row, out->width);
  DeleteObject(h);
  return 0;
}
static int blank_row(const uint8_t *p, DWORD n) {
  while (n--) if (*p++) return 0;
  return 1;
}
static int blank_column(const uint8_t *p, DWORD n, DWORD stride) {
  for (; n--; p += stride) if (*p) return 0;
  return 1;
}
/* CDxFont::Create (121C3h): 256 character codes, the 160 present in the
 * sheet's order table (DXMfc 10029C40h) each have a cell; space is skipped. */
static const char order[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789`!@#$%^&*()-_=+[{]};:'\"\\|,<.>/?"
    "\xa3~\x9f\xc0\xc1\xc2\xc3\xc4\xc5\xc6\xc7\xc8\xc9\xca\xcb\xcc\xcd\xce\xcf\xd0\xd1\xd2\xd3\xd4"
    "\xd5\xd6\xd7\xd8\xd9\xda\xdb\xdc\xdd\xde\xdf\xe0\xe1\xe2\xe3\xe4\xe5\xe6\xe7\xe8\xe9\xea\xeb"
    "\xec\xed\xee\xef\xf0\xf1\xf2\xf3\xf4\xf5\xf6\xf7\xf8\xf9\xfa\xfb\xfc\xfd\xfe\xff";
static int font(const char *name, DWORD cell, DWORD flags, DWORD *glyphs) {
  /* CDxFont::Create (100121F7h) ignores CDXImage::Load's result: a sheet
   * that did not load is 0 pixels wide and every glyph rectangle is empty. */
  struct dx_image sheet = {0, 0, 0};
  if (dx_image_load(&sheet, name)) {
    say("DX2D font sheet not loaded: ");
    say(name);
    say("\n");
    sheet = (struct dx_image){0, 0, 0};
  }
  DWORD w = sheet.width;
  for (DWORD c = 0; c < 256; c++) {
    if (c == 0x20)
      continue;
    DWORD index = 0;
    while (index < 160 && (uint8_t)order[index] != c)
      index++;
    if (index == 160)
      continue;
    const uint8_t *base = sheet.bits + w * cell * index;
    DWORD top = 0, left = 0;
    LONG bottom = (LONG)cell - 1, right = (LONG)w - 1;
    while (top < cell && blank_row(base + w * top, w)) top++;
    while (bottom >= 0 && blank_row(base + w * (DWORD)bottom, w)) bottom--;
    while (left < w && blank_column(base + left, cell, w)) left++;
    while (right >= 0 && blank_column(base + right, cell, w)) right--;
    LONG gw = right + 1 - (LONG)left, gh = bottom + 1 - (LONG)top;
    if (sprite((DWORD)gw, (DWORD)gh, flags, base + top * w + left, w))
      return 3;
    ++*glyphs;
  }
  return 0;
}
#define CHECK(e) do { if (!(e)) { say("FAIL line "); dec(__LINE__); say("\n"); return __LINE__; } } while (0)
int W32API entry(void) {
  w32_ddraw_set_backend(&backend);
  arena = pages(ARENA, 3);
  int mapped = map_dll("DirectX2D.dll");
  if (mapped) {
    say("FAIL map ");
    dec((DWORD)mapped);
    say("\n");
    return 200 + mapped;
  }
  BOOL(W32API * dll_main)(void *, DWORD, void *) =
      (void *)(image + u32(image + u32(image + 0x3c) + 24 + 16));
  CHECK(dll_main(image, 1, 0));
  open_video = export("@_reDisplayOpenVideo@20");
  create = export("@_reBitmapCreate@20");
  load = export("@_reBitmapLoad@16");
  write_ptr = export("@_reBitmapGetWritePtr@12");
  release_ptr = export("@_reBitmapReleaseWritePtr@8");
  destroy = export("@_reBitmapDestroy@4");
  DWORD *owner_window = export("ghOwnerWindow"), *owner_instance = export("ghOwnerInstance");
  CHECK(open_video && create && load && write_ptr && release_ptr && destroy && owner_window && owner_instance);
  CHECK(*(DD **)(image + 0x2a7cc));
  *owner_window = 1;  /* WAGame (wa.exe sets the DLL's ghOwnerWindow) */
  *owner_instance = 0x400000;
  /* wa.exe 409000h/4091A0h: bitmaps that exist before the display opens. */
  void *banner = 0;
  CHECK(create(&banner, 480, 100, 0x10000, 0x11) == 0 && banner);
  DWORD code = open_video(640, 480, 8, 3, 0);
  say("DX2D open-video ");
  hex(code);
  say(" grants ");
  dec(grants);
  say(" frames ");
  dec(frames);
  say("\n");
  CHECK(code == 0 && current.active && current.bpp == 8);
  void *backdrop = 0;
  code = load(&backdrop, "Graphics\\backdrop.bmp", 1, 0);
  say("DX2D backdrop ");
  hex(code);
  say("\n");
  CHECK(code == 0 && backdrop);
  struct dx_image stars;
  CHECK(dx_image_load(&stars, "Graphics\\Background Stuff\\stars.bmp") == 0 && stars.width == 24);
  DWORD before = refused;
  for (DWORD y = 0; y + 24 <= stars.height; y += 24)
    CHECK(sprite(24, 24, 1, stars.bits + y * 24, 24) == 0);
  say("DX2D stars sprites ");
  dec(stars.height / 24);
  say(" refused ");
  dec(refused - before);
  say("\n");
  static const struct { const char *name; DWORD cell, flags; } fonts[] = {
      {"Graphics\\StdFont.bmp", 16, 4}, {"Graphics\\MedFont.bmp", 24, 4},
      {"Graphics\\BigFont.bmp", 32, 4}, {"Graphics\\SmlFont.bmp", 12, 8}};
  for (DWORD i = 0; i < 4; i++) {
    DWORD glyphs = 0;
    before = refused;
    int r = font(fonts[i].name, fonts[i].cell, fonts[i].flags, &glyphs);
    say("DX2D font ");
    say(fonts[i].name);
    say(" result ");
    dec((DWORD)r);
    say(" glyphs ");
    dec(glyphs);
    say(" refused ");
    dec(refused - before);
    say("\n");
    CHECK(r == 0);
  }
  say("DX2D sprites ");
  dec(sprites);
  say(" refused ");
  dec(refused);
  if (refused) {
    say(" first _reBitmapCreate ");
    hex(first_code);
    say(" CreateSurface ");
    hex(first_hr);
    say(" size ");
    dec(first_w);
    say("x");
    dec(first_h);
  }
  say(" loads ");
  dec(loads);
  say(" load-failures ");
  dec(load_failures);
  say(" surface-bytes ");
  dec(w32_ddraw_surface_bytes());
  say("\n");
  CHECK(!refused && !load_failures);
  /* fx-wormsflick: the intro's SwapBuffers on the 3-buffer chain. The DLL
   * keeps its primary at 1002A838h and its back buffer (GetAttachedSurface
   * DDSCAPS_BACKBUFFER) at 10014880h. A Windows Flip with a target swaps
   * the front and that target only (Wine 9.0 ddraw2 test_flip, run on
   * Windows): after each swap the back buffer holds the frame shown before,
   * which DXMfc's two-frame redraw relies on. */
  swap_fn swap = export("@_reDisplaySwapBuffers@0");
  CHECK(swap);
  DD *front = *(DD **)(image + 0x2a838), *back = *(DD **)(image + 0x14880);
  CHECK(front && back && front->owner && back->owner);
  struct dd_surface *fs = front->owner, *bs = back->owner;
  CHECK(fs->count == 2 && fs->attached[0] == bs);
  DWORD overrides = fs->device->stats.flip_overrides, swaps_ok = 0;
  for (DWORD k = 1; k <= 6; k++) {
    bs->dib.bits[0] = (uint8_t)(0x70 + k); /* DXMfc draws frame k */
    now += 16666667u;
    CHECK(swap() == 0);
    CHECK(fs->dib.bits[0] == (uint8_t)(0x70 + k)); /* frame k is shown */
    if (k == 1 || bs->dib.bits[0] == (uint8_t)(0x70 + k - 1)) swaps_ok++; /* and k-1 is back */
  }
  say("DX2D swap-buffers flips ");
  dec(fs->device->stats.flip_overrides - overrides);
  say(" with the back buffer as target, back buffer holds the frame shown before: ");
  dec(swaps_ok);
  say("/6\n");
  CHECK(fs->device->stats.flip_overrides - overrides == 6 && swaps_ok == 6);
  destroy(&backdrop);
  destroy(&banner);
  say("PASS fx-gworms real DirectX2D.dll: OpenVideo, backdrop, stars and the four DXMfc font sheets\n");
  say("PASS fx-wormsflick real DirectX2D.dll SwapBuffers: Flip(primary, back buffer) swaps front and back only\n");
  return 0;
}
