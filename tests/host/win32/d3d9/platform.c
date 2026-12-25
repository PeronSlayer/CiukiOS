/* Native Windows-boundary fixture. Wine COM and WineD3D are upstream code;
 * window storage and all GL/GDI rendering are CiukiOS production code.
 * SPDX-License-Identifier: MIT */
#include <malloc.h>
#include "wined3d_private.h"
/* fx-d3dhl: the display mode of the fixture (default 320x240; --mode=WxH). */
unsigned d3d_mode_w=320,d3d_mode_h=240;
#include "wined3d_gl.h"
extern void *WINAPI d3d8_native_Direct3DCreate8(UINT);
extern void *WINAPI d3d9_native_Direct3DCreate9(UINT);
#include <ddraw.h>
extern HRESULT WINAPI ddraw_native_DirectDrawCreateEx(GUID *, void **, REFIID, IUnknown *);
extern HRESULT WINAPI ddraw_native_DirectDrawCreate(GUID *, IDirectDraw **, IUnknown *);
extern HRESULT WINAPI ddraw_native_DirectDrawEnumerateA(LPDDENUMCALLBACKA, void *);
extern HRESULT WINAPI ddraw_native_DirectDrawEnumerateExA(LPDDENUMCALLBACKEXA, void *, DWORD);
extern HRESULT WINAPI ddraw_native_DirectDrawCreateClipper(DWORD, IDirectDrawClipper **, IUnknown *);
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <assert.h>

void d3d_native_surface_open(int);
void d3d_native_surface_close(int);
unsigned int d3d_native_surface_dc(void);
extern unsigned d3d_native_color_bits(void);
static DWORD last_error;
static TEB host_teb;
static PEB host_peb;
static WNDPROC class_proc;
static struct { WNDPROC proc;LONG_PTR style,exstyle; } windows[24];
static HWND foreground_window=(HWND)7;
static struct { const void *key; pthread_mutex_t mutex; } locks[32];

TEB *NtCurrentTeb(void) { return &host_teb; }
HANDLE GetProcessHeap(void) { return (HANDLE)1; }
DWORD d3d_native_GetLastError(void) { return last_error; }
void d3d_native_SetLastError(DWORD value) { last_error = value; }
DWORD WINAPI d3d_native_GetVersion(void) { return 0xc0000a04; }
HANDLE WINAPI GetStdHandle(DWORD which) { (void)which; return (HANDLE)1; }
BOOL WINAPI d3d_native_WriteFile(HANDLE h, const void *data, DWORD n, DWORD *written, OVERLAPPED *o)
{ (void)h; (void)o; *written = fwrite(data, 1, n, stdout); return *written == n; }
void WINAPI d3d_native_ExitProcess(UINT code) { exit(code); }
/* fx-d3dsav --gl-refused: the GL provider offers no nominated driver
 * (opengl32 gl_caps_context absent), LoadLibraryA("ddraw.dll") is the
 * authored DirectDraw (module 2, stub entry points counting their calls) and
 * ntdll's w32_diag records Wine's choice. */
int d3d_gl_refused;
/* fx-d3dbeta round 2: a family boundary whose probe screen is refused
 * (mesa_common.inc D3D_CAPS_REFUSED, a strong definition) keeps opengl32's
 * gl_caps_context under --gl-refused: WineD3D's refusal is then the real one
 * (wglMakeCurrent of the capability context fails), not an absent export. */
__attribute__((weak)) int d3d_caps_screen_refused;
int d3d_windowed; /* fx-d3dsav round 2: D3D8/9 windowed swapchain (GPU window region) */
/* fx-d3dsav round 4 (--no-window-present): a family whose kernel driver has
 * no window present (every one but Savage, sdk/mesa cm_driver.window_present):
 * opengl32 answers WineD3D's window-target probe with 0 (mesa_common.inc). */
int d3d_no_window_present;
#define gl_refused d3d_gl_refused
static unsigned authored_calls[5];
static char fallback_records[256];
#define AUTHORED_DDRAW ((HMODULE)2)
#define AUTHORED_RESULT ((HRESULT)0x887600aa) /* distinct from every Wine result */
static HRESULT WINAPI authored_create(GUID *g, IDirectDraw **out, IUnknown *o)
{ (void)g;(void)o;authored_calls[0]++;*out=NULL;return AUTHORED_RESULT; }
static HRESULT WINAPI authored_create_ex(GUID *g, void **out, REFIID iid, IUnknown *o)
{ (void)g;(void)o;assert(IsEqualGUID(iid,&IID_IDirectDraw7));authored_calls[1]++;*out=NULL;return AUTHORED_RESULT; }
static HRESULT WINAPI authored_enumerate(LPDDENUMCALLBACKA cb, void *c)
{ (void)cb;(void)c;authored_calls[2]++;return AUTHORED_RESULT; }
static HRESULT WINAPI authored_enumerate_ex(LPDDENUMCALLBACKEXA cb, void *c, DWORD f)
{ (void)cb;(void)c;assert(f==DDENUM_ATTACHEDSECONDARYDEVICES);authored_calls[3]++;return AUTHORED_RESULT; }
static HRESULT WINAPI authored_clipper(DWORD f, IDirectDrawClipper **out, IUnknown *o)
{ (void)f;(void)o;authored_calls[4]++;*out=NULL;return AUTHORED_RESULT; }
/* fx-gtad3d round 2: d3d8/d3d9's answers (directx.c d3d8_ciuki_query), kept
 * apart from the other records, bounded (snprintf truncates). */
static char query_records[32768];
static unsigned query_count[2]; /* fx-gtad3d round 3: records sent by d3d8.dll and d3d9.dll */
/* fx-gtatexenv: wined3d's legacy texture-environment rejections (at most 32
 * per process, legacy_rejection), kept for the scene's checks; bounded. */
static char texenv_records[32*140];
const char *d3d_native_texenv_records(void) { return texenv_records; }
static int query_diag(const char *event, const char *module, const char *detail)
{
    if (!strcmp(event,"d3d-texenv") || !strcmp(event,"d3d-created")) {
        assert(!strcmp(module,"wined3d.dll"));
        printf("%s %s\n",event,detail);
        if (!strcmp(event,"d3d-texenv")) {
            size_t n=strlen(texenv_records);
            snprintf(texenv_records+n,sizeof(texenv_records)-n,"%s;",detail);
        }
        return 1;
    }
    if (strcmp(event, "d3d-query")) return 0;
    query_count[!strcmp(module,"d3d9.dll")]++;
    size_t n=strlen(query_records);
    snprintf(query_records+n,sizeof(query_records)-n,"%s %s;",module,detail);
    return 1;
}
const char *d3d_native_query_records(void) { return query_records; }
static void __cdecl fallback_diag(const char *event, const char *module, const char *detail)
{
    if (query_diag(event, module, detail)) return;
    size_t n=strlen(fallback_records);
    snprintf(fallback_records+n,sizeof(fallback_records)-n,"%s %s %s;",event,module,detail);
}
/* fx-d3dsav round 4: ntdll's diagnostics of every other run (Wine's
 * DirectDraw records its GL choice and window-target binding). */
static char diag_records[1024];
static void __cdecl record_diag(const char *event, const char *module, const char *detail)
{
    if (query_diag(event, module, detail)) return;
    size_t n=strlen(diag_records);
    snprintf(diag_records+n,sizeof(diag_records)-n,"%s %s %s;",event,module,detail);
}
const char *d3d_native_diag_records(void) { return diag_records; }
/* fx-d3dsav round 2: ntdll's private authored-DirectDraw load (a Direct3D
 * process maps LoadLibrary("ddraw.dll") to Wine's module) and the authored
 * DirectDraw's switch for its Direct3D object without a HAL. */
static unsigned authored_loads, no_hal_calls;
static HMODULE __cdecl authored_load(void) { authored_loads++; return AUTHORED_DDRAW; }
static void WINAPI authored_no_hal(BOOL on) { assert(on); no_hal_calls++; }
/* fx-gtad3d: under --caps-mode-change too, so that Wine's DirectDraw, if
 * WineD3D refuses it, takes the authored DirectDraw as in production
 * (ddraw main.c ddraw_ciuki_authored) instead of resolving to itself. */
extern int d3d_caps_mode_change;
HMODULE WINAPI d3d_native_LoadLibraryA(const char *name)
{ return (gl_refused || d3d_caps_mode_change) && !strcasecmp(name,"ddraw.dll") ? AUTHORED_DDRAW : (HMODULE)1; }
HMODULE WINAPI d3d_native_LoadLibraryW(const WCHAR *name) { (void)name; return (HMODULE)1; }
HMODULE WINAPI d3d_native_GetModuleHandleA(const char *name) { (void)name; return (HMODULE)1; }
HMODULE WINAPI d3d_native_GetModuleHandleW(const WCHAR *name) { (void)name; return (HMODULE)1; }
BOOL WINAPI d3d_native_FreeLibrary(HMODULE module) { (void)module; return TRUE; }
FARPROC WINAPI d3d_native_GetProcAddress(HMODULE module, const char *name)
{
    if (module == AUTHORED_DDRAW)
    {
        if (!strcmp(name, "DirectDrawCreate")) return (FARPROC)authored_create;
        if (!strcmp(name, "DirectDrawCreateEx")) return (FARPROC)authored_create_ex;
        if (!strcmp(name, "DirectDrawEnumerateA")) return (FARPROC)authored_enumerate;
        if (!strcmp(name, "DirectDrawEnumerateExA")) return (FARPROC)authored_enumerate_ex;
        if (!strcmp(name, "DirectDrawCreateClipper")) return (FARPROC)authored_clipper;
        if (!strcmp(name, "w32_ddraw_direct3d_no_hal")) return (FARPROC)authored_no_hal;
        return NULL;
    }
    if (gl_refused && !d3d_caps_screen_refused && !strcmp(name, "gl_caps_context")) return NULL;
    if (gl_refused && !strcmp(name, "w32_ldr_authored_ddraw")) return (FARPROC)authored_load;
    if (gl_refused && !strcmp(name, "w32_diag")) return (FARPROC)fallback_diag;
    if (!strcmp(name, "w32_diag")) return (FARPROC)record_diag;
    if (!strcmp(name, "Direct3DCreate8")) return (FARPROC)d3d8_native_Direct3DCreate8;
    if (!strcmp(name, "Direct3DCreate9")) return (FARPROC)d3d9_native_Direct3DCreate9;
    if (!strcmp(name, "DirectDrawCreateEx")) return (FARPROC)ddraw_native_DirectDrawCreateEx;
    extern void *d3d_mesa_proc(const char *);
    return (FARPROC)d3d_mesa_proc(name);
}
size_t d3d_native_wcslen(const WCHAR *s) { size_t n = 0; while (s[n]) ++n; return n; }
WCHAR *d3d_native_wcscpy(WCHAR *d, const WCHAR *s) { WCHAR *p = d; while ((*p++ = *s++)) {} return d; }
int d3d_native_wcscmp(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) ++a, ++b; return *a - *b; }
int d3d_native_wcsncmp(const WCHAR *a, const WCHAR *b, size_t n)
{ while (n && *a && *a == *b) ++a, ++b, --n; return n ? *a - *b : 0; }
WCHAR *d3d_native_wcsncpy(WCHAR *d, const WCHAR *s, size_t n)
{ size_t i = 0; for (; i < n && s[i]; ++i) d[i] = s[i]; for (; i < n; ++i) d[i] = 0; return d; }
WCHAR *d3d_native_wcschr(const WCHAR *s, WCHAR c) { do { if (*s == c) return (WCHAR *)s; } while (*s++); return NULL; }
WCHAR *d3d_native_wcsrchr(const WCHAR *s, WCHAR c) { WCHAR *p = NULL; do { if (*s == c) p = (WCHAR *)s; } while (*s++); return p; }
static pthread_mutex_t *lock_for(const void *key)
{
    unsigned int i;
    for (i = 0; i < ARRAY_SIZE(locks); ++i) if (locks[i].key == key) return &locks[i].mutex;
    for (i = 0; i < ARRAY_SIZE(locks); ++i) if (!locks[i].key)
    {
        pthread_mutexattr_t attr; pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&locks[i].mutex, &attr); pthread_mutexattr_destroy(&attr);
        locks[i].key = key; return &locks[i].mutex;
    }
    abort();
}
void WINAPI EnterCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_lock(lock_for(cs)); }
void WINAPI LeaveCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_unlock(lock_for(cs)); }
/* fx-d3d89 round 4: kernel32's critical sections are the CiukiOS core's
 * (d3d9/core_critical.c builds sdk/win32/ntdll/critical.c): InitializeCriticalSection
 * and InitializeCriticalSectionAndSpinCount forward to ntdll (scripts/win32/kernel32.py
 * FORWARDS, kernel32/core.c), InitializeCriticalSectionEx checks its flags and passes
 * them to RtlInitializeCriticalSectionEx (kernel32/upper.c), DeleteCriticalSection is
 * RtlDeleteCriticalSection. The model never fills DebugInfo itself (it used to, which
 * hid the NULL DebugInfo Wine 9.0's wined3d_lock_init_ stores through); only the
 * locking is a host mutex. */
extern LONG core_RtlInitializeCriticalSection(CRITICAL_SECTION *);
extern LONG core_RtlInitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *, ULONG);
extern LONG core_RtlInitializeCriticalSectionEx(CRITICAL_SECTION *, ULONG, ULONG);
extern LONG core_RtlDeleteCriticalSection(CRITICAL_SECTION *);
void WINAPI InitializeCriticalSection(CRITICAL_SECTION *cs)
{ (void)lock_for(cs); core_RtlInitializeCriticalSection(cs); }
BOOL WINAPI InitializeCriticalSectionEx(CRITICAL_SECTION *cs, DWORD spin, DWORD flags)
{ if (!cs || (flags & 0x00ffffff)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    (void)lock_for(cs); return !core_RtlInitializeCriticalSectionEx(cs, spin & 0x00ffffff, flags); }
BOOL WINAPI InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *cs, DWORD spin)
{ (void)lock_for(cs); return !core_RtlInitializeCriticalSectionAndSpinCount(cs, spin); }
void WINAPI DeleteCriticalSection(CRITICAL_SECTION *cs)
{ unsigned int i; core_RtlDeleteCriticalSection(cs); for (i = 0; i < ARRAY_SIZE(locks); ++i) if (locks[i].key == cs)
    { pthread_mutex_destroy(&locks[i].mutex); locks[i].key = NULL; return; } }
void *WINAPI HeapAlloc(HANDLE heap, DWORD flags, SIZE_T size)
{ (void)heap; return flags & HEAP_ZERO_MEMORY ? calloc(1, size) : malloc(size); }
BOOL WINAPI HeapFree(HANDLE heap, DWORD flags, void *p) { (void)heap; (void)flags; free(p); return TRUE; }
/* fx-d3d89: HEAP_ZERO_MEMORY zeroes the bytes a reallocation adds (Microsoft
 * HeapReAlloc; WineD3D's wined3d_array_reserve grows its arrays this way, e.g.
 * the cached display-mode list). The old extent is the allocator's usable
 * size (exactly the requested size under ASan). */
void *WINAPI HeapReAlloc(HANDLE heap, DWORD flags, void *p, SIZE_T size)
{ (void)heap; size_t old = (flags & HEAP_ZERO_MEMORY) && p ? malloc_usable_size(p) : 0;
    unsigned char *q = realloc(p, size);
    if (q && (flags & HEAP_ZERO_MEMORY) && size > old) memset(q + old, 0, size - old);
    return q; }
extern unsigned d3d_host_window_create(void);
extern unsigned d3d_host_window_dc(unsigned);
extern void d3d_host_window_destroy(unsigned);
extern unsigned d3d_dc_gets[24],d3d_dc_releases[24];
HDC WINAPI GetDC(HWND window)
{ if((uintptr_t)window<24)d3d_dc_gets[(uintptr_t)window]++;return (HDC)(uintptr_t)d3d_host_window_dc((uintptr_t)window); }
HDC WINAPI GetDCEx(HWND window, HRGN region, DWORD flags) { (void)region; (void)flags; return GetDC(window); }
int WINAPI ReleaseDC(HWND window, HDC dc)
{ int ok=(uintptr_t)dc == d3d_host_window_dc((uintptr_t)window);if(ok && (uintptr_t)window<24)d3d_dc_releases[(uintptr_t)window]++;return ok; }
ATOM WINAPI RegisterClassA(const WNDCLASSA *wc) { class_proc = wc->lpfnWndProc; return 1; }
BOOL WINAPI UnregisterClassA(const char *name, HINSTANCE instance) { (void)name; (void)instance; return TRUE; }
/* fx-gtad3d (--caps-mode-change): WineD3D's capability window (Wine 9
 * platform patch, adapter_gl.c wined3d_caps_gl_ctx_create: hidden
 * WS_OVERLAPPEDWINDOW at 0,0, SM_CXSCREEN x SM_CYSCREEN) keeps the client
 * extent it was created with when another program changes the display mode
 * afterwards: USER resizes no hidden window on a mode change. The T23 trial
 * (boot 187, GTA III pid 28) recorded that client as 1018x741 on the
 * 1024x768 desktop (CiukiOS USER's WS_OVERLAPPEDWINDOW frame takes 6 x 27
 * pixels), the model here. Only under the option; every other run keeps one extent for all
 * windows (the current mode). */
int d3d_caps_mode_change;
static unsigned caps_window, caps_window_w, caps_window_h;
BOOL d3d_native_caps_window_extent(HDC dc, DWORD *w, DWORD *h)
{
    if (!d3d_caps_mode_change || !caps_window || (uintptr_t)dc != d3d_host_window_dc(caps_window)) return FALSE;
    *w = caps_window_w; *h = caps_window_h; return TRUE;
}
HWND WINAPI CreateWindowExA(DWORD ex, const char *cls, const char *title, DWORD style,
    int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE instance, void *param)
{ (void)cls; (void)title; (void)x; (void)y; (void)w; (void)h; (void)parent; (void)menu; (void)instance; (void)param;
    int caps=!strcmp(title,"WineD3D fake window");
    if(caps) assert(!(style & (WS_VISIBLE|WS_POPUP)));
    unsigned id=d3d_host_window_create();windows[id].proc=class_proc;windows[id].style=style;windows[id].exstyle=ex;
    if(caps && d3d_caps_mode_change) {
        assert(!caps_window && (style & WS_OVERLAPPEDWINDOW) == WS_OVERLAPPEDWINDOW && w > 6 && h > 27);
        caps_window=id; caps_window_w=(unsigned)w-6; caps_window_h=(unsigned)h-27;
    }
    return (HWND)(uintptr_t)id; }
BOOL WINAPI DestroyWindow(HWND window)
{ if((uintptr_t)window==caps_window) caps_window=0;
    d3d_host_window_destroy((uintptr_t)window);return TRUE; }
BOOL WINAPI IsWindow(HWND window) { return (uintptr_t)window>=7 && (uintptr_t)window<24 && d3d_host_window_dc((uintptr_t)window); }
BOOL WINAPI IsWindowVisible(HWND window) { return IsWindow(window) && (windows[(uintptr_t)window].style & WS_VISIBLE); }
BOOL WINAPI IsWindowUnicode(HWND window) { (void)window; return FALSE; }
LRESULT WINAPI DefWindowProcA(HWND w, UINT m, WPARAM p, LPARAM l) { (void)w; (void)m; (void)p; (void)l; return 0; }
LRESULT WINAPI DefWindowProcW(HWND w, UINT m, WPARAM p, LPARAM l) { return DefWindowProcA(w,m,p,l); }
BOOL WINAPI AdjustWindowRect(RECT *r, DWORD s, BOOL menu) { (void)r; (void)s; (void)menu; return TRUE; }
BOOL WINAPI AdjustWindowRectEx(RECT *r, DWORD s, BOOL menu, DWORD ex) { (void)ex; return AdjustWindowRect(r,s,menu); }
extern int d3d_empty_client_rect;
BOOL WINAPI GetClientRect(HWND window, RECT *r)
{ *r = d3d_empty_client_rect && (uintptr_t)window==7 ? (RECT){0,0,0,0} : (RECT){0,0,(LONG)d3d_mode_w,(LONG)d3d_mode_h}; return TRUE; }
BOOL WINAPI GetWindowRect(HWND window, RECT *r) { return GetClientRect(window,r); }
BOOL WINAPI ClientToScreen(HWND w, POINT *p) { (void)w; (void)p; return TRUE; }
BOOL WINAPI ScreenToClient(HWND w, POINT *p) { return ClientToScreen(w,p); }
LONG_PTR WINAPI GetWindowLongPtrW(HWND w, int index)
{ assert((uintptr_t)w<ARRAY_SIZE(windows));
    return index == GWL_STYLE ? windows[(uintptr_t)w].style : index == GWL_EXSTYLE ? windows[(uintptr_t)w].exstyle : (LONG_PTR)windows[(uintptr_t)w].proc; }
LONG_PTR WINAPI GetWindowLongPtrA(HWND w, int index) { return GetWindowLongPtrW(w,index); }
LONG_PTR WINAPI SetWindowLongPtrW(HWND w, int index, LONG_PTR value)
{ LONG_PTR old = GetWindowLongPtrW(w,index); if (index == GWL_STYLE) windows[(uintptr_t)w].style = value;
    else if (index == GWL_EXSTYLE) windows[(uintptr_t)w].exstyle = value; else windows[(uintptr_t)w].proc = (WNDPROC)value; return old; }
LONG_PTR WINAPI SetWindowLongPtrA(HWND w, int i, LONG_PTR v) { return SetWindowLongPtrW(w,i,v); }
BOOL WINAPI EnumDisplayDevicesW(const WCHAR *name, DWORD index, DISPLAY_DEVICEW *d, DWORD flags)
{ (void)name; (void)flags; if (index) return FALSE; memset(d,0,sizeof(*d)); d->cb=sizeof(*d);
    d3d_native_wcscpy(d->DeviceName,L"\\\\.\\DISPLAY1");
    d3d_native_wcscpy(d->DeviceString,L"CiukiOS host display fixture");
    d->StateFlags=DISPLAY_DEVICE_ATTACHED_TO_DESKTOP|DISPLAY_DEVICE_PRIMARY_DEVICE; return TRUE; }
/* fx-d3d89: the mode list is the registry (start) mode and, when that is not
 * 640x480, 640x480 in the same depth (a period display lists both; WineD3D
 * caches the list, so it is static). While the mode-change Reset step tracks
 * it, ChangeDisplaySettingsExW changes the current mode (NULL restores the
 * registry mode); otherwise it is only counted, as before. */
static int track_display_mode;
static unsigned registry_w, registry_h;
void d3d_native_track_display_mode(int on)
{
    if (on && !track_display_mode) { registry_w = d3d_mode_w; registry_h = d3d_mode_h; }
    if (!on && track_display_mode) { d3d_mode_w = registry_w; d3d_mode_h = registry_h; }
    track_display_mode = on;
}
BOOL WINAPI EnumDisplaySettingsExW(const WCHAR *name, DWORD index, DEVMODEW *m, DWORD flags)
{ (void)name; (void)flags;
    unsigned base_w = track_display_mode ? registry_w : d3d_mode_w, base_h = track_display_mode ? registry_h : d3d_mode_h;
    unsigned w = d3d_mode_w, h = d3d_mode_h;
    if (index == ENUM_REGISTRY_SETTINGS || !index) { w = base_w; h = base_h; }
    else if (index == 1 && !(base_w == 640 && base_h == 480)) { w = 640; h = 480; }
    else if (index != ENUM_CURRENT_SETTINGS) return FALSE;
    memset(m,0,sizeof(*m)); m->dmSize=sizeof(*m); m->dmPelsWidth=w; m->dmPelsHeight=h;
    m->dmBitsPerPel=d3d_native_color_bits(); m->dmDisplayFrequency=60; m->dmFields=DM_PELSWIDTH|DM_PELSHEIGHT|DM_BITSPERPEL|DM_DISPLAYFREQUENCY;
    return TRUE; }
unsigned d3d_display_changes;
LONG WINAPI ChangeDisplaySettingsExW(const WCHAR *n, DEVMODEW *m, HWND w, DWORD f, void *p)
{ (void)n; (void)w; (void)f; (void)p; d3d_display_changes++;
    if (track_display_mode) {
        if (!m) { d3d_mode_w = registry_w; d3d_mode_h = registry_h; }
        else if ((m->dmFields & (DM_PELSWIDTH|DM_PELSHEIGHT)) == (DM_PELSWIDTH|DM_PELSHEIGHT) && m->dmPelsWidth && m->dmPelsHeight)
        { d3d_mode_w = m->dmPelsWidth; d3d_mode_h = m->dmPelsHeight; }
    }
    return DISP_CHANGE_SUCCESSFUL; }
HMONITOR WINAPI MonitorFromPoint(POINT p, DWORD flags) { (void)p; (void)flags; return (HMONITOR)1; }
HMONITOR WINAPI MonitorFromWindow(HWND w, DWORD flags) { (void)w; (void)flags; return (HMONITOR)1; }
BOOL WINAPI GetMonitorInfoW(HMONITOR h, MONITORINFO *m)
{ (void)h; m->rcMonitor=m->rcWork=(RECT){0,0,(LONG)d3d_mode_w,(LONG)d3d_mode_h}; m->dwFlags=MONITORINFOF_PRIMARY; return TRUE; }
/* Only the modeled Windows boundary is below. Unsupported facilities return
 * their documented failure; a path which would require SEH cannot recover in
 * this native fixture. PE32 retains CiukiOS's real exception implementation. */
#include <time.h>
#include <unistd.h>
unsigned char __wine_dbg_get_channel_flags(struct __wine_debug_channel *channel)
{ (void)channel; return 1u << __WINE_DBCL_ERR; }
const char *__wine_dbg_strdup(const char *s) { static _Thread_local char b[1024]; snprintf(b,sizeof(b),"%s",s); return b; }
/* fx-gtad3d round 3: the run's ERR messages, also kept (bounded: snprintf
 * truncates), so that a case can name the message behind a winediag record
 * (--caps-mode-change=none). */
static char wine_errors[8192];
static int wine_error_open;
static void wine_error_append(const char *s)
{ size_t n=strlen(wine_errors); snprintf(wine_errors+n,sizeof(wine_errors)-n,"%s",s); }
const char *d3d_native_wine_errors(void) { return wine_errors; }
int __wine_dbg_output(const char *s)
{ if (wine_error_open) { wine_error_append(s); wine_error_open=!strchr(s,'\n'); } return fputs(s,stderr); }
int __wine_dbg_header(enum __wine_debug_class c, struct __wine_debug_channel *ch, const char *f)
{ if (c != __WINE_DBCL_ERR) return 0; fprintf(stderr,"wine:%s:%s: ", ch->name, f);
  char head[160]; snprintf(head,sizeof(head),"wine:%s:%s: ",ch->name,f); wine_error_append(head); wine_error_open=1; return 1; }
int __wine_setjmpex(void *buf, void *frame) { (void)buf; (void)frame; return 0; }
DWORD __wine_exception_handler_page_fault(void *a, void *b, void *c, void *d)
{ (void)a; (void)b; (void)c; (void)d; abort(); }
BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart=1000000000; return TRUE; }
BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *t)
{ struct timespec n; clock_gettime(CLOCK_MONOTONIC,&n); t->QuadPart=(LONGLONG)n.tv_sec*1000000000+n.tv_nsec; return TRUE; }
BOOL WINAPI GlobalMemoryStatusEx(MEMORYSTATUSEX *s)
{ s->ullTotalPhys=(ULONGLONG)sysconf(_SC_PHYS_PAGES)*sysconf(_SC_PAGESIZE);
    s->ullAvailPhys=(ULONGLONG)sysconf(_SC_AVPHYS_PAGES)*sysconf(_SC_PAGESIZE);
    s->ullTotalVirtual=s->ullAvailVirtual=2ull*1024*1024*1024; return TRUE; }
BOOL WINAPI IsBadReadPtr(const void *p, UINT_PTR n) { return !p && n; }
BOOL WINAPI GetVersionExW(OSVERSIONINFOW *v)
{ v->dwMajorVersion=4; v->dwMinorVersion=10; v->dwBuildNumber=2222; v->dwPlatformId=VER_PLATFORM_WIN32_WINDOWS; v->szCSDVersion[0]=0; return TRUE; }
BOOL WINAPI SystemParametersInfoW(UINT action, UINT p, void *out, UINT flags)
{ (void)p; (void)flags; if (action==SPI_GETSCREENSAVEACTIVE) { *(BOOL *)out=FALSE; return TRUE; }
    if (action==SPI_GETWORKAREA) { *(RECT *)out=(RECT){0,0,(LONG)d3d_mode_w,(LONG)d3d_mode_h}; return TRUE; }
    if (action==SPI_SETSCREENSAVEACTIVE) return TRUE; return FALSE; }
BOOL WINAPI EnumDisplaySettingsW(const WCHAR *n, DWORD i, DEVMODEW *m) { return EnumDisplaySettingsExW(n,i,m,0); }
BOOL WINAPI EnumDisplayMonitors(HDC dc, RECT *clip, MONITORENUMPROC fn, LPARAM p)
{ RECT r={0,0,(LONG)d3d_mode_w,(LONG)d3d_mode_h}; if (clip && !IntersectRect(&r,&r,clip)) return TRUE; return fn((HMONITOR)1,dc,&r,p); }
BOOL WINAPI IntersectRect(RECT *r, const RECT *a, const RECT *b)
{ LONG l=max(a->left,b->left), t=max(a->top,b->top), x=min(a->right,b->right), y=min(a->bottom,b->bottom);
    if (l>=x || t>=y) { memset(r,0,sizeof(*r)); return FALSE; } *r=(RECT){l,t,x,y}; return TRUE; }
int WINAPI GetSystemMetrics(int which)
{ switch(which) { case SM_CXSCREEN:return (int)d3d_mode_w; case SM_CYSCREEN:return (int)d3d_mode_h; case SM_CMONITORS:return 1; default:return 0; } }
HWND WINAPI GetDesktopWindow(void) { return (HWND)1; }
HWND WINAPI GetForegroundWindow(void) { return foreground_window; }
void d3d_native_focus(int active) {
    assert(windows[7].proc);foreground_window=active?(HWND)7:(HWND)1;
    windows[7].proc((HWND)7,WM_ACTIVATEAPP,active,0);
}
DWORD WINAPI GetWindowThreadProcessId(HWND w, DWORD *process) { (void)w; if(process)*process=1; return 1; }
LONG WINAPI GetWindowLongW(HWND w, int i) { return GetWindowLongPtrW(w,i); }
LONG WINAPI SetWindowLongW(HWND w, int i, LONG v) { return SetWindowLongPtrW(w,i,v); }
BOOL WINAPI SetWindowPos(HWND w, HWND order, int x, int y, int width, int height, UINT flags)
{ (void)w;(void)order;(void)x;(void)y;(void)width;(void)height;(void)flags;return TRUE; }
BOOL WINAPI MoveWindow(HWND w,int x,int y,int width,int height,BOOL repaint)
{ (void)repaint;return SetWindowPos(w,0,x,y,width,height,0); }
BOOL WINAPI ShowWindow(HWND w, int show) { assert((uintptr_t)w<ARRAY_SIZE(windows));
    if(show)windows[(uintptr_t)w].style|=WS_VISIBLE;else windows[(uintptr_t)w].style&=~WS_VISIBLE;return TRUE; }
extern unsigned d3d_redraws[24];
BOOL WINAPI RedrawWindow(HWND w,const RECT *r,HRGN region,UINT flags)
{ (void)r;(void)region;(void)flags;if((uintptr_t)w<24)d3d_redraws[(uintptr_t)w]++;return TRUE; }
void d3d_native_set_foreground(unsigned window) { foreground_window=(HWND)(uintptr_t)window; }
int WINAPI MapWindowPoints(HWND a,HWND b,POINT *p,UINT n) { (void)a;(void)b;(void)p;(void)n;return 0; }
LRESULT WINAPI CallWindowProcA(WNDPROC proc,HWND w,UINT m,WPARAM p,LPARAM l) { return proc(w,m,p,l); }
LRESULT WINAPI CallWindowProcW(WNDPROC proc,HWND w,UINT m,WPARAM p,LPARAM l) { return proc(w,m,p,l); }
HHOOK WINAPI SetWindowsHookExW(int id,HOOKPROC proc,HINSTANCE instance,DWORD tid)
{ (void)id;(void)proc;(void)instance;(void)tid;return (HHOOK)1; }
BOOL WINAPI UnhookWindowsHookEx(HHOOK h) { return h==(HHOOK)1; }
LRESULT WINAPI CallNextHookEx(HHOOK h,int c,WPARAM w,LPARAM l) { (void)h;(void)c;(void)w;(void)l;return 0; }
UINT_PTR WINAPI SetTimer(HWND w,UINT_PTR id,UINT ms,TIMERPROC proc) { (void)w;(void)ms;(void)proc;return id ? id : 1; }
BOOL WINAPI KillTimer(HWND w,UINT_PTR id) { (void)w;return id!=0; }
BOOL WINAPI ClipCursor(const RECT *r) { (void)r;return TRUE; }
BOOL WINAPI GetCursorPos(POINT *p) { *p=(POINT){0,0};return TRUE; }
BOOL WINAPI SetCursorPos(int x,int y) { (void)x;(void)y;return TRUE; }
HCURSOR WINAPI SetCursor(HCURSOR c) { return c; }
HICON WINAPI CreateIconIndirect(ICONINFO *i) { (void)i;return NULL; }
BOOL WINAPI DestroyCursor(HCURSOR c) { (void)c;return FALSE; }
HANDLE WINAPI LoadImageA(HINSTANCE i,const char *n,UINT t,int x,int y,UINT f) { (void)i;(void)n;(void)t;(void)x;(void)y;(void)f;return NULL; }
DWORD WINAPI GetModuleFileNameA(HMODULE m,char *out,DWORD n)
{ const char *name="C:\\D3d\\fixture.exe"; DWORD len=strlen(name);(void)m;if(n<=len)return 0;memcpy(out,name,len+1);return len; }
BOOL WINAPI GetModuleHandleExA(DWORD flags,const char *name,HMODULE *m) { (void)flags;(void)name;*m=(HMODULE)1;return TRUE; }
BOOL WINAPI GetModuleHandleExW(DWORD flags,const WCHAR *name,HMODULE *m) { (void)flags;(void)name;*m=(HMODULE)1;return TRUE; }
void WINAPI FreeLibraryAndExitThread(HMODULE m,DWORD code) { (void)m;(void)code;abort(); }
HRSRC WINAPI FindResourceA(HMODULE m,const char *name,const char *type) { (void)m;(void)name;(void)type;return NULL; }
HGLOBAL WINAPI LoadResource(HMODULE m,HRSRC r) { (void)m;(void)r;return NULL; }
void *WINAPI LockResource(HGLOBAL m) { (void)m;return NULL; }
BOOL WINAPI FreeResource(HGLOBAL m) { (void)m;return FALSE; }
DWORD WINAPI SizeofResource(HMODULE m,HRSRC r) { (void)m;(void)r;return 0; }
int WINAPI lstrcmpiW(const WCHAR *a,const WCHAR *b)
{ while(*a && *b) { WCHAR x=*a++,y=*b++;if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y)return x-y; }return *a-*b; }
int WINAPI WideCharToMultiByte(UINT cp,DWORD flags,const WCHAR *in,int count,char *out,int size,const char *def,BOOL *used)
{ int n=0;(void)cp;(void)flags;(void)def;if(used)*used=FALSE;if(count<0)count=d3d_native_wcslen(in)+1;
    if(!out)return count;if(size<count)return 0;for(;n<count;n++)out[n]=in[n]<128?in[n]:'?';return count; }
HANDLE WINAPI CreateThread(SECURITY_ATTRIBUTES *a,SIZE_T stack,LPTHREAD_START_ROUTINE proc,void *p,DWORD flags,DWORD *id)
{ (void)a;(void)stack;(void)proc;(void)p;(void)flags;(void)id;return NULL; }
HANDLE WINAPI CreateEventW(SECURITY_ATTRIBUTES *a,BOOL manual,BOOL initial,const WCHAR *name)
{ (void)a;(void)manual;(void)initial;(void)name;return NULL; }
BOOL WINAPI SetEvent(HANDLE h) { (void)h;return FALSE; }
DWORD WINAPI WaitForSingleObject(HANDLE h,DWORD timeout) { (void)h;(void)timeout;return WAIT_FAILED; }
NTSTATUS WINAPI NtWaitForSingleObject(HANDLE h,BOOLEAN alert,const LARGE_INTEGER *time)
{ (void)h;(void)alert;(void)time;return (NTSTATUS)0xc0000008; }
NTSTATUS WINAPI NtDelayExecution(BOOLEAN alert,const LARGE_INTEGER *time)
{ (void)alert;(void)time;return (NTSTATUS)0xc0000002; }
BOOL WINAPI RtlIsCriticalSectionLockedByThread(RTL_CRITICAL_SECTION *cs) { (void)cs;return FALSE; }
HRESULT WINAPI SetThreadDescription(HANDLE h,const WCHAR *s) { (void)h;(void)s;return E_NOTIMPL; }
const char *const vkd3d_dbg_env_name = "VKD3D_SHADER_DEBUG";
HANDLE WINAPI HeapCreate(DWORD flags,SIZE_T initial,SIZE_T maximum)
{ (void)flags;(void)initial;(void)maximum;return malloc(1); }
BOOL WINAPI HeapDestroy(HANDLE heap) { if(!heap || heap==(HANDLE)1)return FALSE;free(heap);return TRUE; }
static _Thread_local void *tls_values[64];
void *WINAPI TlsGetValue(DWORD slot) { return slot<ARRAY_SIZE(tls_values)?tls_values[slot]:NULL; }
BOOL WINAPI TlsSetValue(DWORD slot,void *value)
{ if(slot>=ARRAY_SIZE(tls_values))return FALSE;tls_values[slot]=value;return TRUE; }
HWND WINAPI WindowFromDC(HDC dc)
{ for(unsigned w=7;w<24;w++)if(d3d_host_window_dc(w)==(uintptr_t)dc)return (HWND)(uintptr_t)w;return NULL; }

int d3d_expected_rejection, d3d_draw_only, d3d_formats_only;
int d3d_selected_scene=-1;
int d3d_xyz;
int d3d_readback;
int d3d_unbound_flip;
unsigned d3d_texture_format=21, d3d_depth_format=80;
#include "legacy_texenv.inc"
extern void scene7(void),scene8(void),scene9(void);
extern void scene6(void); /* fx-d3dhl: Half-Life-class DirectX 6 sequence */
extern void scene5(void); /* fx-d3dhl: its software renderer under the same DirectDraw */
extern unsigned d3d_native_driver(void);
/* fx-d3dsav: Wine's DirectDraw when the GL provider refuses WineD3D (the
 * platform patch, dlls/ddraw/main.c ddraw_ciuki_authored): every DirectDraw
 * entry point goes to the authored DirectDraw, decided once with one record.
 * Round 2 (lead decision 2): the authored module comes from ntdll's private
 * load and gets its Direct3D object without a HAL switched on; Wine's
 * d3d8/d3d9 return their objects over the NO3D adapter, whose adapter
 * queries answer and whose device-type queries and CreateDevice return
 * D3DERR_NOTAVAILABLE (raw vtable slots: d3d8.h and d3d9.h cannot share a
 * translation unit). */
#define D3DERR_NOTAVAILABLE_HR ((HRESULT)0x8876086a)
#define D3DERR_INVALIDCALL_HR ((HRESULT)0x8876086c)
#define SLOT(o, n, type) ((type)((*(void ***)(o))[n]))
static void no_hal_object(void *d3d, unsigned api) {
    unsigned shift=api==9; /* IDirect3D9 has CheckDeviceFormatConversion at 13 */
    struct { UINT w,h,refresh,format; } mode={0};
    unsigned char caps[1024], identifier[1200]; void *device=(void *)1;
    assert(SLOT(d3d,4,UINT (WINAPI *)(void *))(d3d)==1);
    assert(SLOT(d3d,8,HRESULT (WINAPI *)(void *,UINT,void *))(d3d,0,&mode)==S_OK && mode.w==d3d_mode_w && mode.h==d3d_mode_h);
    assert(SLOT(d3d,5,HRESULT (WINAPI *)(void *,UINT,DWORD,void *))(d3d,0,0,identifier)==S_OK);
    assert(SLOT(d3d,9,HRESULT (WINAPI *)(void *,UINT,UINT,UINT,UINT,BOOL))(d3d,0,1,mode.format,mode.format,FALSE)==D3DERR_NOTAVAILABLE_HR);
    assert(SLOT(d3d,9,HRESULT (WINAPI *)(void *,UINT,UINT,UINT,UINT,BOOL))(d3d,1,1,mode.format,mode.format,FALSE)==D3DERR_INVALIDCALL_HR);
    assert(SLOT(d3d,10,HRESULT (WINAPI *)(void *,UINT,UINT,UINT,DWORD,UINT,UINT))(d3d,0,1,mode.format,0,3,mode.format)==D3DERR_NOTAVAILABLE_HR);
    DWORD levels=0;
    if(shift) assert(SLOT(d3d,11,HRESULT (WINAPI *)(void *,UINT,UINT,UINT,BOOL,UINT,DWORD *))(d3d,0,1,mode.format,TRUE,0,&levels)==D3DERR_NOTAVAILABLE_HR);
    else assert(SLOT(d3d,11,HRESULT (WINAPI *)(void *,UINT,UINT,UINT,BOOL,UINT))(d3d,0,1,mode.format,TRUE,0)==D3DERR_NOTAVAILABLE_HR);
    assert(SLOT(d3d,12,HRESULT (WINAPI *)(void *,UINT,UINT,UINT,UINT,UINT))(d3d,0,1,mode.format,mode.format,80)==D3DERR_NOTAVAILABLE_HR);
    if(shift) assert(SLOT(d3d,13,HRESULT (WINAPI *)(void *,UINT,UINT,UINT,UINT))(d3d,0,1,mode.format,mode.format)==D3DERR_NOTAVAILABLE_HR);
    for(UINT type=1;type<=3;type++)
        assert(SLOT(d3d,13+shift,HRESULT (WINAPI *)(void *,UINT,UINT,void *))(d3d,0,type,caps)==D3DERR_NOTAVAILABLE_HR);
    unsigned char params[64]={0};
    assert(SLOT(d3d,15+shift,HRESULT (WINAPI *)(void *,UINT,UINT,HWND,DWORD,void *,void **))(d3d,0,1,(HWND)7,0x20,params,&device)==D3DERR_NOTAVAILABLE_HR);
    assert(SLOT(d3d,2,ULONG (WINAPI *)(void *))(d3d)==0);
}
static void gl_refused_check(void) {
    void *object=(void *)1;IDirectDraw *legacy=(IDirectDraw *)1;IDirectDrawClipper *clipper=(IDirectDrawClipper *)1;
    assert(ddraw_native_DirectDrawEnumerateA((LPDDENUMCALLBACKA)1,NULL)==AUTHORED_RESULT);
    assert(ddraw_native_DirectDrawEnumerateExA((LPDDENUMCALLBACKEXA)1,NULL,DDENUM_ATTACHEDSECONDARYDEVICES)==AUTHORED_RESULT);
    assert(ddraw_native_DirectDrawCreateEx(NULL,&object,&IID_IDirectDraw7,NULL)==AUTHORED_RESULT && !object);
    assert(ddraw_native_DirectDrawCreate(NULL,&legacy,NULL)==AUTHORED_RESULT && !legacy);
    assert(ddraw_native_DirectDrawCreateClipper(0,&clipper,NULL)==AUTHORED_RESULT && !clipper);
    for(unsigned i=0;i<5;i++)assert(authored_calls[i]==1);
    assert(authored_loads==1 && no_hal_calls==1);
    printf("FALLBACK records: %s\n",fallback_records);
    assert(!strcmp(fallback_records,"load wineddraw.dll direct3d:authored-fallback-gl-refused;"));
    void *d3d8=d3d8_native_Direct3DCreate8(220),*d3d9=d3d9_native_Direct3DCreate9(32);
    assert(d3d8 && d3d9);
    no_hal_object(d3d8,8);no_hal_object(d3d9,9);
    printf("FALLBACK records: %s\n",fallback_records);
    assert(!strcmp(fallback_records,"load wineddraw.dll direct3d:authored-fallback-gl-refused;"
                   "load d3d8.dll direct3d8:no-hal-gl-refused;load d3d9.dll direct3d9:no-hal-gl-refused;"));
    /* fx-gtad3d round 2 (review r1 finding 3): the answers of the objects
     * without a HAL are recorded, numbers only, once per distinct answer:
     * the device queries' D3DERR_NOTAVAILABLE that the T23 trial's log could
     * not show. */
    printf("QUERY records: %s\n",query_records);
    char want[160];
    for(unsigned v=8;v<=9;v++) {
        snprintf(want,sizeof(want),"d3d%u.dll GetAdapterCount:0:0:0:0:1:0:0:0:0;",v);assert(strstr(query_records,want));
        snprintf(want,sizeof(want),"d3d%u.dll GetAdapterDisplayMode:0:0:0:0:0:%x:%x:",v,d3d_mode_w,d3d_mode_h);
        assert(strstr(query_records,want));
        for(unsigned type=1;type<=3;type++) {
            snprintf(want,sizeof(want),"d3d%u.dll GetDeviceCaps:0:%x:0:0:8876086a:0:0:0:0;",v,type);
            assert(strstr(query_records,want));
        }
        snprintf(want,sizeof(want),"d3d%u.dll CreateDevice:0:1:20:0:8876086a:0:0:0:0;",v);assert(strstr(query_records,want));
        snprintf(want,sizeof(want),"d3d%u.dll CheckDeviceType:1:1:",v);assert(strstr(query_records,want)); /* adapter 1: INVALIDCALL */
    }
    assert(!strstr(query_records,"NVIDIA")&&!strstr(query_records,"Wine")); /* no identifier strings */
    size_t before=strlen(query_records);
    void *again=d3d8_native_Direct3DCreate8(220);
    assert(again);no_hal_object(again,8);
    assert(strlen(query_records)==before); /* the same answers again: no new record */
    /* fx-gtad3d round 3 (review r2 findings 1 and 3): 96 records per module,
     * then 16 kept for the answers that decide a program's path
     * (GetDeviceCaps, CreateDevice, a failed call); the counters stop at
     * their caps. A long run of distinct routine answers (GetAdapterIdentifier
     * with 200 flag values) fills the 96 first. */
    for(unsigned v=8;v<=9;v++) {
        unsigned shift=v==9,*count=&query_count[v==9];
        void *d3d=v==8?d3d8_native_Direct3DCreate8(220):d3d9_native_Direct3DCreate9(32);
        unsigned char identifier[1200],caps[1024],params[64]={0};void *device=(void *)1;
        assert(d3d && *count<96);
        for(DWORD f=0;f<200;f++)
            assert(SLOT(d3d,5,HRESULT (WINAPI *)(void *,UINT,DWORD,void *))(d3d,0,0x100+f,identifier)==S_OK);
        assert(*count==96);
        assert(SLOT(d3d,5,HRESULT (WINAPI *)(void *,UINT,DWORD,void *))(d3d,0,0x1000,identifier)==S_OK);
        assert(*count==96); /* routine and over the cap: dropped */
        SLOT(d3d,13+shift,HRESULT (WINAPI *)(void *,UINT,UINT,void *))(d3d,0,4,caps);
        assert(*count==97);
        assert(SLOT(d3d,15+shift,HRESULT (WINAPI *)(void *,UINT,UINT,HWND,DWORD,void *,void **))(d3d,0,1,(HWND)7,0x40,params,&device)==D3DERR_NOTAVAILABLE_HR);
        assert(*count==98);
        snprintf(want,sizeof(want),"d3d%u.dll GetDeviceCaps:0:4:",v);assert(strstr(query_records,want));
        snprintf(want,sizeof(want),"d3d%u.dll CreateDevice:0:1:40:0:8876086a:",v);assert(strstr(query_records,want));
        for(UINT format=100;format<130;format++) /* adapter 1: D3DERR_INVALIDCALL, failed calls */
            assert(SLOT(d3d,9,HRESULT (WINAPI *)(void *,UINT,UINT,UINT,UINT,BOOL))(d3d,1,1,format,format,FALSE)==D3DERR_INVALIDCALL_HR);
        assert(*count==112);
        SLOT(d3d,13+shift,HRESULT (WINAPI *)(void *,UINT,UINT,void *))(d3d,0,5,caps);
        assert(*count==112); /* the reserve is spent too */
        assert(SLOT(d3d,2,ULONG (WINAPI *)(void *))(d3d)==0);
    }
    printf("PASS fx-gtad3d round 3 d3d-query budget: d3d8 and d3d9 each stop at 96 routine answers "
           "and keep 16 more for GetDeviceCaps, CreateDevice and failed calls\n");
    printf("PASS fx-d3dsav GL provider refused: DirectDrawEnumerateA/ExA, DirectDrawCreate/Ex and "
           "DirectDrawCreateClipper reach the authored DirectDraw (private load, Direct3D without a HAL), "
           "Direct3D8/9 objects over NO3D: adapter queries answer, device queries and CreateDevice "
           "D3DERR_NOTAVAILABLE\n");
}
/* fx-d3dsav round 14 (scene.c, D3D7): a DirectDraw-first program's caps. */
extern void ddraw_first(void);
extern void provider_resources(void), public_bridge(void), public_presentation(void), public_no_hal(void);
extern void caps_mode_change7(void), caps_mode_change8(void), caps_mode_change9(void); /* fx-gtad3d (scene.c) */
extern void probe_cost7(void), probe_cost8(void), probe_cost9(void); /* fx-d3dbeta (scene.c) */
static int d3d_probe_cost;
static int d3d_public_bridge, d3d_public_present, d3d_public_no_hal;
int d3d_provider_resources;
int d3d_ddraw_first;
/* fx-d3dsav round 14: the upstream backport regressions (backport.c). */
extern void backport7(void),backport8(void),backport9(void);
int d3d_backport_mode;
/* fx-gtatexconv: GTA III's first-run texture conversion on D3D8 (rwconv.c). */
extern void rwconv8(void);
int d3d_rwconv_mode,d3d_rwconv_draw,d3d_rwstream;
#include "rwframe.h"
int d3d_rwframe;
struct rw_metrics rw;

/* Count the upstream work even if a redundant load or sampler call
 * returns early. Only linked into the Savage runner. */
extern void __real_wined3d_buffer_load(struct wined3d_buffer *,struct wined3d_context *,const struct wined3d_state *);
void __wrap_wined3d_buffer_load(struct wined3d_buffer *b,struct wined3d_context *c,const struct wined3d_state *s) {
    if(d3d_rwframe) rw.loads++;
    __real_wined3d_buffer_load(b,c,s);
}
extern void __real_wined3d_device_context_set_samplers(struct wined3d_device_context *,enum wined3d_shader_type,
        unsigned,unsigned,struct wined3d_sampler *const *);
void __wrap_wined3d_device_context_set_samplers(struct wined3d_device_context *c,enum wined3d_shader_type type,
        unsigned start,unsigned count,struct wined3d_sampler *const *samplers) {
    if(d3d_rwframe) rw.samplers++;
    __real_wined3d_device_context_set_samplers(c,type,start,count,samplers);
}
struct gl_context;
extern void __real__mesa_validate_all_lighting_tables(struct gl_context *);
void __wrap__mesa_validate_all_lighting_tables(struct gl_context *c) {
    if(d3d_rwframe) rw.tables++;
    __real__mesa_validate_all_lighting_tables(c);
}
/* One calloc of d3d_calloc_fail_size bytes fails (the link wraps calloc). */
extern void *__real_calloc(size_t,size_t);
size_t d3d_calloc_fail_size;
unsigned d3d_calloc_failures;
void (*d3d_calloc_hook)(void);
void *__wrap_calloc(size_t count,size_t size) {
    if(d3d_calloc_hook) { void (*hook)(void)=d3d_calloc_hook; d3d_calloc_hook=NULL; hook(); }
    if(d3d_calloc_fail_size && count*size==d3d_calloc_fail_size) { d3d_calloc_fail_size=0;d3d_calloc_failures++;return NULL; }
    return __real_calloc(count,size);
}
/* GetDC/ReleaseDC of each fixture window (B1 5b4237d2). */
unsigned d3d_dc_gets[24],d3d_dc_releases[24];
/* One malloc of d3d_malloc_fail_size bytes fails (B4 12444052; the link wraps malloc). */
extern void *__real_malloc(size_t);
size_t d3d_malloc_fail_size;
unsigned d3d_malloc_failures;
void *__wrap_malloc(size_t size) {
    if(d3d_rwframe) rw.allocations++;
    if(d3d_malloc_fail_size && size==d3d_malloc_fail_size) { d3d_malloc_fail_size=0;d3d_malloc_failures++;return NULL; }
    return __real_malloc(size);
}
/* RedrawWindow per fixture window (B8 b2494e99); window 7's client rectangle
 * empty (B8 3c99dab7, Fallout 3's restored window); the foreground window
 * changed without WM_ACTIVATEAPP (B8 98d1f8bb, a popup in front). */
unsigned d3d_redraws[24];
int d3d_empty_client_rect;
void d3d_native_set_foreground(unsigned window);
int main(int argc,char **argv) {
    assert(argc>=2);int version=atoi(argv[1]);setbuf(stdout,NULL);
    for(int i=2;i<argc;i++) {
        if(!strcmp(argv[i],"--draw-only"))d3d_draw_only=1;
        else if(!strcmp(argv[i],"--expect-unsupported"))d3d_expected_rejection=1;
        else if(!strcmp(argv[i],"--formats"))d3d_formats_only=1;
        else if(!strcmp(argv[i],"--xyz"))d3d_xyz=1;
        else if(!strcmp(argv[i],"--readback"))d3d_readback=1;
        else if(!strcmp(argv[i],"--unbound-flip"))d3d_unbound_flip=1;
        else if(!strcmp(argv[i],"--gl-refused"))gl_refused=1;
        else if(!strcmp(argv[i],"--windowed"))d3d_windowed=1;
        else if(!strcmp(argv[i],"--no-window-present"))d3d_no_window_present=1;
        else if(!strcmp(argv[i],"--ddraw-first"))d3d_ddraw_first=1; /* fx-d3dsav round 14 */
        else if(!strcmp(argv[i],"--probe-cost"))d3d_probe_cost=1; /* fx-d3dbeta */
        else if(!strcmp(argv[i],"--public-bridge"))d3d_public_bridge=1;
        else if(!strcmp(argv[i],"--public-no-hal"))d3d_public_no_hal=gl_refused=1;
        else if(!strcmp(argv[i],"--public-present"))d3d_public_present=1;
        else if(!strcmp(argv[i],"--provider-resources"))d3d_provider_resources=1;
        else if(!strcmp(argv[i],"--backport"))d3d_backport_mode=1; /* fx-d3dsav round 14 */
        else if(!strcmp(argv[i],"--rwconv"))d3d_rwconv_mode=1; /* fx-gtatexconv */
        else if(!strcmp(argv[i],"--rwconv-draw"))d3d_rwconv_mode=d3d_rwconv_draw=1;
        else if(!strcmp(argv[i],"--rwstream"))d3d_rwconv_mode=d3d_rwstream=1;
        else if(!strcmp(argv[i],"--rwstream-local")) { d3d_rwconv_mode=1;d3d_rwstream=2; }
        else if(!strcmp(argv[i],"--rwframe")) { d3d_rwconv_mode=d3d_rwframe=1;d3d_rwstream=2; }
        else if(!strncmp(argv[i],"--texture=",10))d3d_texture_format=strtoul(argv[i]+10,NULL,0);
        else if(!strncmp(argv[i],"--depth=",8))d3d_depth_format=strtoul(argv[i]+8,NULL,0);
        else if(!strncmp(argv[i],"--mode=",7)) {
            char *x;d3d_mode_w=strtoul(argv[i]+7,&x,10);assert(*x=='x');d3d_mode_h=strtoul(x+1,NULL,10);
            assert(d3d_mode_w>=320 && d3d_mode_w<=1024 && d3d_mode_h>=240 && d3d_mode_h<=768);
        }
        else if(!strcmp(argv[i],"--caps-mode-change=context"))d3d_caps_mode_change=1; /* fx-gtad3d */
        else if(!strcmp(argv[i],"--caps-mode-change=formats"))d3d_caps_mode_change=2;
        else if(!strcmp(argv[i],"--caps-mode-change=none"))d3d_caps_mode_change=3; /* fx-gtad3d round 3 */
        else if(!strncmp(argv[i],"--scene=",8)) { d3d_selected_scene=atoi(argv[i]+8);assert(d3d_selected_scene>=0 && d3d_selected_scene<=2); }
        else { fprintf(stderr,"Unknown fixture option: %s\n",argv[i]);return 2; }
    }
    /* Lock must never prepopulate the texture used by the default Flip gate. */
    assert(!d3d_readback || (version==7 && d3d_draw_only));
    assert(!d3d_unbound_flip || (version==7 && !d3d_draw_only && !d3d_readback));
    assert(!d3d_no_window_present || d3d_windowed);
    memset(&host_teb,0,sizeof(host_teb));memset(&host_peb,0,sizeof(host_peb));
    host_teb.Peb=&host_peb;host_teb.ClientId.UniqueProcess=(HANDLE)1;host_teb.ClientId.UniqueThread=(HANDLE)1;
    legacy_texenv_checks();
    windows[7].proc=DefWindowProcA;windows[7].style=WS_OVERLAPPEDWINDOW|WS_VISIBLE;
    d3d_native_surface_open(1);
    /* Only the Savage boundary models other modes (its kernel layout rule). */
    assert((d3d_mode_w==320 && d3d_mode_h==240) || d3d_native_driver()==1);
    if(d3d_public_no_hal)public_no_hal();
    else if(d3d_public_present)public_presentation();
    else if(d3d_public_bridge)public_bridge();
    else if(d3d_provider_resources)provider_resources();
    else if(gl_refused)gl_refused_check();
    else if(d3d_caps_mode_change) { if(version==7)caps_mode_change7();else if(version==8)caps_mode_change8();else {assert(version==9);caps_mode_change9();} }
    else if(d3d_ddraw_first) { assert(version==7);ddraw_first(); }
    else if(d3d_probe_cost) { if(version==7)probe_cost7();else if(version==8)probe_cost8();else {assert(version==9);probe_cost9();} }
    else if(d3d_rwconv_mode) { assert(version==8);rwconv8(); }
    else if(d3d_backport_mode) { if(version==7)backport7();else if(version==8)backport8();else {assert(version==9);backport9();} }
    else if(version==5)scene5();else if(version==6)scene6();else if(version==7)scene7();else if(version==8)scene8();else {assert(version==9);scene9();}
    d3d_native_surface_close(1);
    /* fx-d3d89 round 4: the sections still registered are Wine's static ones (never deleted);
     * only the host mutexes go. Their debug blocks stay reachable from them. */
    extern unsigned d3d_core_debug_blocks;
    printf("D3D_CORE critical-section debug blocks still live at exit=%u\n",d3d_core_debug_blocks);
    for(unsigned i=0;i<ARRAY_SIZE(locks);i++)if(locks[i].key){pthread_mutex_destroy(&locks[i].mutex);locks[i].key=NULL;}
    return 0;
}

void WINAPI DebugBreak(void) { abort(); }
