/* Native Windows-boundary fixture. Wine COM and WineD3D are upstream code;
 * window storage and all GL/GDI rendering are CiukiOS production code.
 * SPDX-License-Identifier: MIT */
#include "wined3d_private.h"
extern void *WINAPI d3d8_native_Direct3DCreate8(UINT);
extern void *WINAPI d3d9_native_Direct3DCreate9(UINT);
#include <ddraw.h>
extern HRESULT WINAPI ddraw_native_DirectDrawCreateEx(GUID *, void **, REFIID, IUnknown *);
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

void d3d7_native_entry(void);
void d3d8_native_entry(void);
void d3d9_native_entry(void);
void d3d7_native_linear_entry(void);
void d3d8_native_linear_entry(void);
void d3d9_native_linear_entry(void);
extern BYTE ddraw_native_global_handle_table[];
extern BOOL ddraw_native_ddraw_handle_table_init(void *, UINT);
extern void ddraw_native_ddraw_handle_table_destroy(void *);
void d3d_native_surface_open(int);
void d3d_native_surface_close(int);
unsigned int d3d_native_surface_dc(void);
static jmp_buf exit_context;
static DWORD last_error;
static TEB host_teb;
static PEB host_peb;
static WNDPROC window_proc;
static LONG_PTR window_style = WS_OVERLAPPEDWINDOW | WS_VISIBLE, window_exstyle;
static int chosen_version;
static struct { const void *key; pthread_mutex_t mutex; } locks[32];

TEB *NtCurrentTeb(void) { return &host_teb; }
HANDLE GetProcessHeap(void) { return (HANDLE)1; }
DWORD d3d_native_GetLastError(void) { return last_error; }
void d3d_native_SetLastError(DWORD value) { last_error = value; }
DWORD WINAPI d3d_native_GetVersion(void) { return 0xc0000a04; }
HANDLE WINAPI GetStdHandle(DWORD which) { (void)which; return (HANDLE)1; }
BOOL WINAPI d3d_native_WriteFile(HANDLE h, const void *data, DWORD n, DWORD *written, OVERLAPPED *o)
{ (void)h; (void)o; *written = fwrite(data, 1, n, stdout); return *written == n; }
void WINAPI d3d_native_ExitProcess(UINT code) { longjmp(exit_context, code + 1); }
HMODULE WINAPI d3d_native_LoadLibraryA(const char *name) { (void)name; return (HMODULE)1; }
HMODULE WINAPI d3d_native_LoadLibraryW(const WCHAR *name) { (void)name; return (HMODULE)1; }
HMODULE WINAPI d3d_native_GetModuleHandleA(const char *name) { (void)name; return (HMODULE)1; }
HMODULE WINAPI d3d_native_GetModuleHandleW(const WCHAR *name) { (void)name; return (HMODULE)1; }
BOOL WINAPI d3d_native_FreeLibrary(HMODULE module) { (void)module; return TRUE; }
FARPROC WINAPI d3d_native_GetProcAddress(HMODULE module, const char *name)
{
    (void)module;
    if (!strcmp(name, "Direct3DCreate8")) return (FARPROC)d3d8_native_Direct3DCreate8;
    if (!strcmp(name, "Direct3DCreate9")) return (FARPROC)d3d9_native_Direct3DCreate9;
    if (!strcmp(name, "DirectDrawCreateEx")) return (FARPROC)ddraw_native_DirectDrawCreateEx;
    return NULL;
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
void *WINAPI HeapReAlloc(HANDLE heap, DWORD flags, void *p, SIZE_T size)
{ (void)heap; if (flags & HEAP_ZERO_MEMORY) abort(); return realloc(p, size); }
HDC WINAPI GetDC(HWND window) { (void)window; return (HDC)(uintptr_t)d3d_native_surface_dc(); }
HDC WINAPI GetDCEx(HWND window, HRGN region, DWORD flags) { (void)region; (void)flags; return GetDC(window); }
int WINAPI ReleaseDC(HWND window, HDC dc) { (void)window; return (uintptr_t)dc == d3d_native_surface_dc(); }
ATOM WINAPI RegisterClassA(const WNDCLASSA *wc) { window_proc = wc->lpfnWndProc; return 1; }
BOOL WINAPI UnregisterClassA(const char *name, HINSTANCE instance) { (void)name; (void)instance; return TRUE; }
HWND WINAPI CreateWindowExA(DWORD ex, const char *cls, const char *title, DWORD style,
    int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE instance, void *param)
{ (void)cls; (void)title; (void)x; (void)y; (void)w; (void)h; (void)parent; (void)menu; (void)instance; (void)param;
    window_style = style; window_exstyle = ex; return (HWND)7; }
BOOL WINAPI DestroyWindow(HWND window) { return window == (HWND)7; }
BOOL WINAPI IsWindow(HWND window) { return window == (HWND)7; }
BOOL WINAPI IsWindowVisible(HWND window) { return IsWindow(window) && (window_style & WS_VISIBLE); }
BOOL WINAPI IsWindowUnicode(HWND window) { (void)window; return FALSE; }
LRESULT WINAPI DefWindowProcA(HWND w, UINT m, WPARAM p, LPARAM l) { (void)w; (void)m; (void)p; (void)l; return 0; }
LRESULT WINAPI DefWindowProcW(HWND w, UINT m, WPARAM p, LPARAM l) { return DefWindowProcA(w,m,p,l); }
BOOL WINAPI AdjustWindowRect(RECT *r, DWORD s, BOOL menu) { (void)r; (void)s; (void)menu; return TRUE; }
BOOL WINAPI AdjustWindowRectEx(RECT *r, DWORD s, BOOL menu, DWORD ex) { (void)ex; return AdjustWindowRect(r,s,menu); }
BOOL WINAPI GetClientRect(HWND window, RECT *r) { (void)window; *r = (RECT){0,0,64,64}; return TRUE; }
BOOL WINAPI GetWindowRect(HWND window, RECT *r) { return GetClientRect(window,r); }
BOOL WINAPI ClientToScreen(HWND w, POINT *p) { (void)w; (void)p; return TRUE; }
BOOL WINAPI ScreenToClient(HWND w, POINT *p) { return ClientToScreen(w,p); }
LONG_PTR WINAPI GetWindowLongPtrW(HWND w, int index)
{ (void)w; return index == GWL_STYLE ? window_style : index == GWL_EXSTYLE ? window_exstyle : (LONG_PTR)window_proc; }
LONG_PTR WINAPI GetWindowLongPtrA(HWND w, int index) { return GetWindowLongPtrW(w,index); }
LONG_PTR WINAPI SetWindowLongPtrW(HWND w, int index, LONG_PTR value)
{ LONG_PTR old = GetWindowLongPtrW(w,index); if (index == GWL_STYLE) window_style = value;
    else if (index == GWL_EXSTYLE) window_exstyle = value; else window_proc = (WNDPROC)value; return old; }
LONG_PTR WINAPI SetWindowLongPtrA(HWND w, int i, LONG_PTR v) { return SetWindowLongPtrW(w,i,v); }
BOOL WINAPI EnumDisplayDevicesW(const WCHAR *name, DWORD index, DISPLAY_DEVICEW *d, DWORD flags)
{ (void)name; (void)flags; if (index) return FALSE; memset(d,0,sizeof(*d)); d->cb=sizeof(*d);
    d3d_native_wcscpy(d->DeviceName,L"\\\\.\\DISPLAY1");
    d3d_native_wcscpy(d->DeviceString,L"CiukiOS host display fixture");
    d->StateFlags=DISPLAY_DEVICE_ATTACHED_TO_DESKTOP|DISPLAY_DEVICE_PRIMARY_DEVICE; return TRUE; }
BOOL WINAPI EnumDisplaySettingsExW(const WCHAR *name, DWORD index, DEVMODEW *m, DWORD flags)
{ (void)name; (void)flags; if (index != ENUM_CURRENT_SETTINGS && index != ENUM_REGISTRY_SETTINGS && index) return FALSE;
    memset(m,0,sizeof(*m)); m->dmSize=sizeof(*m); m->dmPelsWidth=1024; m->dmPelsHeight=768;
    m->dmBitsPerPel=32; m->dmDisplayFrequency=60; m->dmFields=DM_PELSWIDTH|DM_PELSHEIGHT|DM_BITSPERPEL|DM_DISPLAYFREQUENCY;
    return TRUE; }
LONG WINAPI ChangeDisplaySettingsExW(const WCHAR *n, DEVMODEW *m, HWND w, DWORD f, void *p)
{ (void)n; (void)m; (void)w; (void)f; (void)p; return DISP_CHANGE_SUCCESSFUL; }
HMONITOR WINAPI MonitorFromPoint(POINT p, DWORD flags) { (void)p; (void)flags; return (HMONITOR)1; }
HMONITOR WINAPI MonitorFromWindow(HWND w, DWORD flags) { (void)w; (void)flags; return (HMONITOR)1; }
BOOL WINAPI GetMonitorInfoW(HMONITOR h, MONITORINFO *m)
{ (void)h; m->rcMonitor=m->rcWork=(RECT){0,0,1024,768}; m->dwFlags=MONITORINFOF_PRIMARY; return TRUE; }
void gl_wined3d_native(int version, int hardware)
{
    int code;
    unsigned int i;
    chosen_version = version;
    memset(&host_teb,0,sizeof(host_teb)); memset(&host_peb,0,sizeof(host_peb));
    host_teb.Peb=&host_peb; host_teb.ClientId.UniqueProcess=(HANDLE)1; host_teb.ClientId.UniqueThread=(HANDLE)1;
    d3d_native_surface_open(hardware);
    if (version == 7 && !ddraw_native_ddraw_handle_table_init(ddraw_native_global_handle_table, 64)) abort();
    code = setjmp(exit_context);
    if (!code)
    {
        if (hardware && version == 7) d3d7_native_linear_entry();
        else if (hardware && version == 8) d3d8_native_linear_entry();
        else if (hardware) d3d9_native_linear_entry();
        else if (version == 7) d3d7_native_entry();
        else if (version == 8) d3d8_native_entry();
        else d3d9_native_entry();
        abort();
    }
    if (version == 7) ddraw_native_ddraw_handle_table_destroy(ddraw_native_global_handle_table);
    d3d_native_surface_close(hardware);
    /* fx-d3d89 round 4: the sections still registered are Wine's static ones; only the host
     * mutexes go (the core's delete would read sections the run may have freed). */
    for (i = 0; i < ARRAY_SIZE(locks); ++i) if (locks[i].key) { pthread_mutex_destroy(&locks[i].mutex); locks[i].key = NULL; }
    if (code != 1) abort();
    printf("PASS native Wine D3D%d route=%s (native C; PE32 remains a separate gate)\n", chosen_version,
        hardware ? "savage-model" : "software");
}

/* Only the modeled Windows boundary is below. Unsupported facilities return
 * their documented failure; a path which would require SEH cannot recover in
 * this native fixture. PE32 retains CiukiOS's real exception implementation. */
#include <time.h>
#include <unistd.h>
unsigned char __wine_dbg_get_channel_flags(struct __wine_debug_channel *channel)
{ (void)channel; return 1u << __WINE_DBCL_ERR; }
const char *__wine_dbg_strdup(const char *s) { static _Thread_local char b[1024]; snprintf(b,sizeof(b),"%s",s); return b; }
int __wine_dbg_output(const char *s) { return fputs(s,stderr); }
int __wine_dbg_header(enum __wine_debug_class c, struct __wine_debug_channel *ch, const char *f)
{ if (c != __WINE_DBCL_ERR) return 0; fprintf(stderr,"wine:%s:%s: ", ch->name, f); return 1; }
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
    if (action==SPI_GETWORKAREA) { *(RECT *)out=(RECT){0,0,1024,768}; return TRUE; }
    if (action==SPI_SETSCREENSAVEACTIVE) return TRUE; return FALSE; }
BOOL WINAPI EnumDisplaySettingsW(const WCHAR *n, DWORD i, DEVMODEW *m) { return EnumDisplaySettingsExW(n,i,m,0); }
BOOL WINAPI EnumDisplayMonitors(HDC dc, RECT *clip, MONITORENUMPROC fn, LPARAM p)
{ RECT r={0,0,1024,768}; if (clip && !IntersectRect(&r,&r,clip)) return TRUE; return fn((HMONITOR)1,dc,&r,p); }
BOOL WINAPI IntersectRect(RECT *r, const RECT *a, const RECT *b)
{ LONG l=max(a->left,b->left), t=max(a->top,b->top), x=min(a->right,b->right), y=min(a->bottom,b->bottom);
    if (l>=x || t>=y) { memset(r,0,sizeof(*r)); return FALSE; } *r=(RECT){l,t,x,y}; return TRUE; }
int WINAPI GetSystemMetrics(int which)
{ switch(which) { case SM_CXSCREEN:return 1024; case SM_CYSCREEN:return 768; case SM_CMONITORS:return 1; default:return 0; } }
HWND WINAPI GetDesktopWindow(void) { return (HWND)1; }
HWND WINAPI GetForegroundWindow(void) { return (HWND)7; }
DWORD WINAPI GetWindowThreadProcessId(HWND w, DWORD *process) { (void)w; if(process)*process=1; return 1; }
LONG WINAPI GetWindowLongW(HWND w, int i) { return GetWindowLongPtrW(w,i); }
LONG WINAPI SetWindowLongW(HWND w, int i, LONG v) { return SetWindowLongPtrW(w,i,v); }
BOOL WINAPI SetWindowPos(HWND w, HWND order, int x, int y, int width, int height, UINT flags)
{ (void)w;(void)order;(void)x;(void)y;(void)width;(void)height;(void)flags;return TRUE; }
BOOL WINAPI MoveWindow(HWND w,int x,int y,int width,int height,BOOL repaint)
{ (void)repaint;return SetWindowPos(w,0,x,y,width,height,0); }
BOOL WINAPI ShowWindow(HWND w, int show) { (void)w; window_style=show ? window_style|WS_VISIBLE : window_style&~WS_VISIBLE; return TRUE; }
BOOL WINAPI RedrawWindow(HWND w,const RECT *r,HRGN region,UINT flags) { (void)w;(void)r;(void)region;(void)flags;return TRUE; }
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
{ return (uintptr_t)dc==d3d_native_surface_dc() ? (HWND)7 : NULL; }
