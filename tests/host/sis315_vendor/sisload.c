/* Interoperability capture harness for the SiS 315/330 OpenGL ICD (fx-sis315 round 2).
 * Loads the owner-supplied sisgl.dll at its preferred base in a 32-bit Linux process, stands in for
 * the Windows APIs it imports and for the display driver's private escape, and records the command
 * stream the ICD writes. Investigation tool only: it lives in the ignored build tree and never ships.
 * Build: gcc -m32 -O1 -g -mstackrealign -o sisload sisload.c sisload_asm.S -lm
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <asm/ldt.h>
#include <pthread.h>
#include <time.h>

#define WINAPI __attribute__((stdcall))
typedef uint32_t DWORD;

/* ---------- bounded log ---------- */
static FILE *logf_;
static long log_bytes, log_cap = 4L << 20;
static void lg(const char *fmt, ...)
{
    if (!logf_ || log_bytes > log_cap) return;
    va_list ap; va_start(ap, fmt);
    log_bytes += vfprintf(logf_, fmt, ap);
    va_end(ap);
    fflush(logf_);
}

/* ---------- fake machine ---------- */
#define VRAM_SIZE (64u << 20)
#define MMIO_SIZE (256u << 10)
static uint8_t *vram, *mmio;
static uint8_t teb[0x2000] __attribute__((aligned(4096)));
static uint32_t tls_next;

static void mmio_w32(uint32_t r, uint32_t v) { *(volatile uint32_t *)(mmio + r) = v; }
static uint32_t mmio_r32(uint32_t r) { return *(volatile uint32_t *)(mmio + r); }

/* ---------- KERNEL32 ---------- */
static DWORD last_error;
static DWORD WINAPI k_CloseHandle(DWORD h) { lg("CloseHandle %x\n", h); return 1; }
static DWORD WINAPI k_DeviceIoControl(DWORD h, DWORD code, void *in, DWORD insz, void *out, DWORD outsz,
                                      DWORD *ret, void *ov)
{
    lg("DeviceIoControl h=%x code=%x in=%u out=%u\n", h, code, insz, outsz);
    if (in && insz) { lg("  in:"); for (DWORD i = 0; i < insz / 4 && i < 16; i++) lg(" %08x", ((DWORD *)in)[i]); lg("\n"); }
    (void)ov; if (ret) *ret = 0; return 0;
}
static int WINAPI k_lstrcmpiA(const char *a, const char *b) { return strcasecmp(a, b); }
static char *WINAPI k_lstrcpyA(char *a, const char *b) { return strcpy(a, b); }
static DWORD WINAPI k_GetCurrentProcessId(void) { return 0x100; }
struct mapping { DWORD size; void *mem; char name[64]; };
static struct mapping maps[16]; static int nmaps;
static DWORD WINAPI k_CreateFileMappingA(DWORD file, void *sa, DWORD prot, DWORD hi, DWORD lo, const char *name)
{
    lg("CreateFileMappingA file=%x prot=%x size=%x name=%s\n", file, prot, lo, name ? name : "(null)");
    (void)sa; (void)hi;
    if (nmaps >= 16) return 0;
    struct mapping *m = &maps[nmaps];
    m->size = lo; m->mem = calloc(1, lo ? lo : 4096);
    snprintf(m->name, sizeof m->name, "%s", name ? name : "");
    return 0x5000 + nmaps++;
}
static DWORD WINAPI k_OpenFileMappingA(DWORD acc, DWORD inh, const char *name)
{
    lg("OpenFileMappingA %s\n", name ? name : "(null)"); (void)acc; (void)inh;
    for (int i = 0; i < nmaps; i++) if (name && !strcmp(maps[i].name, name)) return 0x5000 + i;
    last_error = 2; return 0;
}
static void *WINAPI k_MapViewOfFile(DWORD h, DWORD acc, DWORD hi, DWORD lo, DWORD n)
{
    lg("MapViewOfFile %x off=%x n=%x\n", h, lo, n); (void)acc; (void)hi;
    if (h < 0x5000 || h >= 0x5000u + nmaps) return 0;
    return (uint8_t *)maps[h - 0x5000].mem + lo;
}
static DWORD WINAPI k_UnmapViewOfFile(void *p) { (void)p; return 1; }
static DWORD WINAPI k_FormatMessageA(DWORD a, void *b, DWORD c, DWORD d, char *e, DWORD f, void *g)
{ (void)a; (void)b; (void)c; (void)d; (void)f; (void)g; if (e) e[0] = 0; return 0; }
static DWORD next_handle = 0x7000;
static DWORD WINAPI k_CreateMutexA(void *sa, DWORD own, const char *n) { lg("CreateMutexA %s\n", n ? n : ""); (void)sa; (void)own; return next_handle++; }
static DWORD WINAPI k_OpenMutexA(DWORD a, DWORD i, const char *n) { lg("OpenMutexA %s\n", n ? n : ""); (void)a; (void)i; return 0; }
static void *WINAPI k_LocalFree(void *p) { free(p); return 0; }
static DWORD WINAPI k_GetLastError(void) { return last_error; }
static void WINAPI k_SetLastError(DWORD e) { last_error = e; }
static void WINAPI k_Sleep(DWORD ms) { (void)ms; sched_yield(); }
static void WINAPI k_CritNop(void *p) { (void)p; }
static DWORD WINAPI k_ReleaseMutex(DWORD h) { (void)h; return 1; }
static DWORD WINAPI k_WaitForSingleObject(DWORD h, DWORD ms) { (void)h; (void)ms; return 0; }
static DWORD WINAPI k_GetModuleHandleA(const char *n)
{
    lg("GetModuleHandleA %s\n", n ? n : "(null)");
    if (!n) return 0x400000;
    if (!strcasecmp(n, "sisgl.dll") || !strcasecmp(n, "ogldrv.dll")) return 0x69000000;
    if (!strcasecmp(n, "opengl32.dll") || !strcasecmp(n, "opengl32")) return 0x6a000000;
    return 0;
}
static DWORD WINAPI k_TlsAlloc(void) { DWORD i = tls_next++; lg("TlsAlloc -> %u\n", i); return i; }
static DWORD WINAPI k_TlsFree(DWORD i) { (void)i; return 1; }
static DWORD WINAPI k_TlsSetValue(DWORD i, DWORD v) { *(DWORD *)(teb + 0xe10 + 4 * i) = v; return 1; }
static DWORD WINAPI k_TlsGetValue(DWORD i) { return *(DWORD *)(teb + 0xe10 + 4 * i); }
static DWORD WINAPI k_LoadLibraryA(const char *n)
{
    lg("LoadLibraryA %s\n", n);
    if (!strcasecmp(n, "ddraw.dll") || !strcasecmp(n, "ddraw")) return 0x6b000000;
    if (!strcasecmp(n, "opengl32.dll") || !strcasecmp(n, "opengl32")) return 0x6a000000;
    if (!strcasecmp(n, "kernel32.dll")) return 0x6c000000;
    return 0;
}
extern void *ddraw_proc(const char *);
static void *WINAPI k_GetProcAddress(DWORD m, const char *n)
{
    if ((uintptr_t)n < 0x10000) { lg("GetProcAddress %x #%u\n", m, (unsigned)(uintptr_t)n); return 0; }
    lg("GetProcAddress %x %s\n", m, n);
    if (m == 0x6b000000) return ddraw_proc(n);
    return 0;
}
static DWORD WINAPI k_GetCurrentProcess(void) { return 0xffffffff; }
static DWORD WINAPI k_FreeLibrary(DWORD m) { (void)m; return 1; }
static DWORD WINAPI k_GetVersionExA(DWORD *vi)
{
    vi[1] = 5; vi[2] = 1; vi[3] = 2600; vi[4] = 2; /* Windows XP */
    return 1;
}
static DWORD WINAPI k_GetCurrentThreadId(void) { return 0x200; }
static DWORD WINAPI k_WriteFile(DWORD h, const void *b, DWORD n, DWORD *w, void *ov)
{ (void)h; (void)ov; lg("WriteFile %x %u\n", h, n); (void)b; if (w) *w = n; return 1; }
static void *WINAPI k_GlobalAlloc(DWORD f, DWORD n) { DWORD *p = calloc(1, n + 16); lg("GlobalAlloc %x %u\n", f, n); p[0] = n; return p + 4; }
static DWORD WINAPI k_GlobalSize(DWORD *p) { return p ? p[-4] : 0; }
static void *WINAPI k_GlobalFree(DWORD *p) { if (p) free(p - 4); return 0; }
static void WINAPI k_OutputDebugStringA(const char *s) { lg("ODS: %.200s", s); if (!strchr(s, '\n')) lg("\n"); }
static DWORD WINAPI k_CreateFileA(const char *n, DWORD acc, DWORD sh, void *sa, DWORD cd, DWORD fl, DWORD t)
{ lg("CreateFileA %s acc=%x cd=%x\n", n, acc, cd); (void)sh; (void)sa; (void)fl; (void)t; last_error = 2; return 0xffffffff; }

/* ---------- USER32 ---------- */
static int win_w = 256, win_h = 256;
#define FAKE_HWND 0x1000
#define FAKE_HDC 0x2000
static DWORD WINAPI u_WindowFromDC(DWORD dc) { (void)dc; return FAKE_HWND; }
static DWORD WINAPI u_GetWindowRect(DWORD w, int32_t *r) { (void)w; r[0] = 0; r[1] = 0; r[2] = win_w; r[3] = win_h; return 1; }
static DWORD WINAPI u_GetClientRect(DWORD w, int32_t *r) { (void)w; r[0] = 0; r[1] = 0; r[2] = win_w; r[3] = win_h; return 1; }
static DWORD WINAPI u_FillRect(DWORD a, void *b, DWORD c) { (void)a; (void)b; (void)c; return 1; }
static DWORD WINAPI u_Unhook(DWORD h) { (void)h; return 1; }
static DWORD WINAPI u_SetWindowsHookExA(DWORD a, void *b, DWORD c, DWORD d) { lg("SetWindowsHookExA %d\n", a); (void)b; (void)c; (void)d; return 0x8000; }
static DWORD WINAPI u_CallNextHookEx(DWORD a, DWORD b, DWORD c, DWORD d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static void WINAPI u_PostQuitMessage(DWORD c) { (void)c; }
static DWORD WINAPI u_DefWindowProcA(DWORD a, DWORD b, DWORD c, DWORD d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static DWORD WINAPI u_CreateWindowExA(DWORD a, const char *cls, const char *t, DWORD s, DWORD x, DWORD y, DWORD w, DWORD h,
                                      DWORD p, DWORD m, DWORD i, void *pp)
{ lg("CreateWindowExA %s\n", cls && (uintptr_t)cls > 0xffff ? cls : "#"); (void)a; (void)t; (void)s; (void)x; (void)y; (void)w; (void)h; (void)p; (void)m; (void)i; (void)pp; return 0x1100; }
static DWORD WINAPI u_RegisterClassExA(void *c) { (void)c; return 0xc001; }
static DWORD WINAPI u_LoadCursorA(DWORD a, DWORD b) { (void)a; (void)b; return 0x9000; }
static DWORD WINAPI u_AdjustWindowRectEx(void *r, DWORD s, DWORD m, DWORD e) { (void)r; (void)s; (void)m; (void)e; return 1; }
static DWORD WINAPI u_DestroyWindow(DWORD w) { (void)w; return 1; }
static DWORD WINAPI u_PostMessageA(DWORD a, DWORD b, DWORD c, DWORD d) { (void)a; (void)b; (void)c; (void)d; return 1; }
static DWORD WINAPI u_IsWindow(DWORD w) { (void)w; return 1; }
static DWORD WINAPI u_GetDC(DWORD w) { (void)w; return FAKE_HDC; }
static DWORD WINAPI u_ReleaseDC(DWORD w, DWORD d) { (void)w; (void)d; return 1; }
static DWORD WINAPI u_ClientToScreen(DWORD w, int32_t *p) { (void)w; (void)p; return 1; }
static DWORD WINAPI u_GetParent(DWORD w) { (void)w; return 0; }
static int u_wsprintfA(char *b, const char *f, ...) { va_list ap; va_start(ap, f); int n = vsprintf(b, f, ap); va_end(ap); return n; }
static DWORD WINAPI u_MessageBoxA(DWORD w, const char *t, const char *c, DWORD f) { lg("MessageBox: %s / %s\n", t, c); (void)w; (void)f; return 1; }
static DWORD WINAPI u_GetWindowTextA(DWORD w, char *b, DWORD n) { (void)w; if (n) b[0] = 0; return 0; }
static DWORD WINAPI u_GetWindowLongA(DWORD w, int i) { (void)w; (void)i; return 0; }
static DWORD WINAPI u_GetClassNameA(DWORD w, char *b, DWORD n) { (void)w; snprintf(b, n, "CiukiCapture"); return 12; }

/* ---------- GDI32 ---------- */
static void fill_pfd(uint8_t *p)
{
    memset(p, 0, 40);
    *(uint16_t *)p = 40; *(uint16_t *)(p + 2) = 1;
    *(DWORD *)(p + 4) = 0x4 | 0x20 | 0x1; /* DRAW_TO_WINDOW | SUPPORT_OPENGL | DOUBLEBUFFER */
    p[8] = 0; p[9] = 32; p[10] = 8; p[11] = 16; p[12] = 8; p[13] = 8; p[14] = 8; p[15] = 0;
    p[23] = 24; p[24] = 8; /* depth, stencil */
}
static int WINAPI g_DescribePixelFormat(DWORD dc, int i, DWORD n, uint8_t *p)
{ lg("GDI DescribePixelFormat %d\n", i); (void)dc; if (p && n >= 40) fill_pfd(p); return 1; }
static DWORD WINAPI g_GetObjectType(DWORD h) { (void)h; return 3; /* OBJ_DC */ }
static DWORD WINAPI g_GetCurrentObject(DWORD dc, DWORD t) { (void)dc; (void)t; return 0x3000; }
static int cur_pf = 1;
static int WINAPI g_GetPixelFormat(DWORD dc) { (void)dc; return cur_pf; }
static DWORD WINAPI g_one1(DWORD a) { (void)a; return 1; }
static DWORD WINAPI g_CreateDIBSection(DWORD dc, void *bi, DWORD u, void **bits, DWORD s, DWORD o)
{ (void)dc; (void)bi; (void)u; (void)s; (void)o; if (bits) *bits = calloc(1, 4 << 20); return 0x3100; }
static DWORD WINAPI g_GetObjectA(DWORD h, int n, void *b) { (void)h; memset(b, 0, n); return n; }
extern int escape_1100(DWORD *in, DWORD insz, DWORD *out, DWORD outsz);
static int WINAPI g_ExtEscape(DWORD dc, int code, int insz, void *in, int outsz, void *out)
{
    lg("ExtEscape code=%x in=%d out=%d", code, insz, outsz);
    if (in && insz >= 4) lg(" sub=%x", *(DWORD *)in);
    lg("\n");
    (void)dc;
    if (code == 0x1100) return escape_1100(in, insz, out, outsz);
    if (in && insz) { lg("  in:"); for (int i = 0; i < insz / 4 && i < 12; i++) lg(" %08x", ((DWORD *)in)[i]); lg("\n"); }
    if (out && outsz) memset(out, 0, outsz);
    return 1;
}
static DWORD WINAPI g_SetDIBColorTable(DWORD a, DWORD b, DWORD c, void *d) { (void)a; (void)b; (void)d; return c; }
static DWORD WINAPI g_GetPaletteEntries(DWORD a, DWORD b, DWORD c, void *d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static int WINAPI g_GetDeviceCaps(DWORD dc, int i)
{
    (void)dc;
    switch (i) { case 8: return 1024; case 10: return 768; case 12: return 32; case 14: return 1; case 24: return -1; }
    lg("GetDeviceCaps %d\n", i); return 0;
}
static DWORD WINAPI g_SetPixelFormat(DWORD dc, int i, void *p) { (void)dc; (void)p; cur_pf = i; return 1; }
static DWORD WINAPI g_GetStockObject(DWORD i) { return 0x3200 + i; }
static DWORD WINAPI g_GetDIBits(DWORD a, DWORD b, DWORD c, DWORD d, void *e, uint8_t *bi, DWORD g)
{
    (void)a; (void)b; (void)c; (void)e; (void)g;
    if (bi) {
        *(DWORD *)bi = 40; *(int32_t *)(bi + 4) = 1; *(int32_t *)(bi + 8) = 1; *(uint16_t *)(bi + 12) = 1;
        if (getenv("SIS_BPP16")) {
            *(uint16_t *)(bi + 14) = 16; *(DWORD *)(bi + 16) = 3;
            *(DWORD *)(bi + 40) = 0xf800; *(DWORD *)(bi + 44) = 0x7e0; *(DWORD *)(bi + 48) = 0x1f;
        } else {
            *(uint16_t *)(bi + 14) = 32; *(DWORD *)(bi + 16) = 3;
            *(DWORD *)(bi + 40) = 0xff0000; *(DWORD *)(bi + 44) = 0xff00; *(DWORD *)(bi + 48) = 0xff;
        }
    }
    return d ? d : 1;
}
static DWORD WINAPI g_CreateCompatibleBitmap(DWORD a, DWORD b, DWORD c) { (void)a; (void)b; (void)c; return 0x3300; }
static DWORD WINAPI g_CreateCompatibleDC(DWORD a) { (void)a; return 0x2100; }
static DWORD WINAPI g_SelectObject(DWORD a, DWORD b) { (void)a; (void)b; return 0x3400; }

/* ---------- ADVAPI32 ---------- */
struct regval { const char *name; DWORD v; };
static struct regval regvals[64]; static int nregvals;
static DWORD WINAPI a_RegCreateKeyExA(DWORD k, const char *s, DWORD r, void *c, DWORD o, DWORD sam, void *sa, DWORD *res, DWORD *disp)
{ lg("RegCreateKeyExA %x %s\n", k, s); (void)r; (void)c; (void)o; (void)sam; (void)sa; *res = 0x6000; if (disp) *disp = 2; return 0; }
static DWORD WINAPI a_RegOpenKeyExA(DWORD k, const char *s, DWORD o, DWORD sam, DWORD *res)
{ lg("RegOpenKeyExA %x %s\n", k, s ? s : ""); (void)o; (void)sam; *res = 0x6000; return 0; }
static DWORD WINAPI a_RegQueryValueExA(DWORD k, const char *n, DWORD *r, DWORD *t, uint8_t *d, DWORD *cb)
{
    (void)k; (void)r;
    if (n && !strcasecmp(n, "\\Device\\Video0")) {
        static const char v[] = "\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Video\\{CIUKI}\\0000";
        lg("RegQueryValueExA %s -> %s\n", n, v);
        if (t) *t = 1;
        if (d && cb && *cb >= sizeof v) memcpy(d, v, sizeof v);
        if (cb) *cb = sizeof v;
        return 0;
    }
    for (int i = 0; i < nregvals; i++)
        if (n && !strcasecmp(regvals[i].name, n)) {
            lg("RegQueryValueExA %s -> %x\n", n, regvals[i].v);
            if (t) *t = 4;
            if (d && cb && *cb >= 4) memcpy(d, &regvals[i].v, 4);
            if (cb) *cb = 4;
            return 0;
        }
    lg("RegQueryValueExA %s -> missing\n", n ? n : "");
    return 2;
}
static DWORD WINAPI a_RegCloseKey(DWORD k) { (void)k; return 0; }

/* ---------- MSVCRT ---------- */
static char *c_itoa(int v, char *b, int r) { if (r == 16) sprintf(b, "%x", v); else sprintf(b, "%d", v); return b; }
static FILE *c_fopen(const char *n, const char *m)
{
    /* The ICD's optional dump files: reads find nothing, writes are discarded. */
    lg("fopen %s (%s)\n", n, m);
    return m && m[0] != 'r' ? fopen("/dev/null", "w") : 0;
}
static size_t c_fwrite(const void *p, size_t s, size_t n, FILE *f)
{
    if (ftell(f) > (32L << 20)) return 0; /* bound dump files */
    return fwrite(p, s, n, f);
}
static int c_printf(const char *f, ...) { va_list ap; va_start(ap, f); char b[512]; vsnprintf(b, sizeof b, f, ap); va_end(ap); lg("printf: %s", b); return 0; }
static char *c_getenv(const char *n) { lg("getenv %s\n", n); return 0; }
static void c_exit(int c) { lg("exit %d\n", c); fprintf(stderr, "DLL called exit(%d)\n", c); _exit(3); }
static void c_abort(void) { fprintf(stderr, "DLL abort\n"); _exit(4); }
extern void asm_CIpow(void), asm_CIexp(void), asm_ftol(void);

struct imp { const char *dll, *name; void *fn; };
static const struct imp imps[] = {
#define K(n, f) {"KERNEL32.dll", n, (void *)f}
    K("CloseHandle", k_CloseHandle), K("DeviceIoControl", k_DeviceIoControl), K("lstrcmpiA", k_lstrcmpiA),
    K("lstrcpyA", k_lstrcpyA), K("GetCurrentProcessId", k_GetCurrentProcessId), K("MapViewOfFile", k_MapViewOfFile),
    K("CreateFileMappingA", k_CreateFileMappingA), K("FormatMessageA", k_FormatMessageA), K("CreateMutexA", k_CreateMutexA),
    K("OpenMutexA", k_OpenMutexA), K("UnmapViewOfFile", k_UnmapViewOfFile), K("LocalFree", k_LocalFree),
    K("GetLastError", k_GetLastError), K("Sleep", k_Sleep), K("DeleteCriticalSection", k_CritNop),
    K("InitializeCriticalSection", k_CritNop), K("ReleaseMutex", k_ReleaseMutex), K("WaitForSingleObject", k_WaitForSingleObject),
    K("GetModuleHandleA", k_GetModuleHandleA), K("TlsAlloc", k_TlsAlloc), K("LoadLibraryA", k_LoadLibraryA),
    K("GetProcAddress", k_GetProcAddress), K("GetCurrentProcess", k_GetCurrentProcess), K("FreeLibrary", k_FreeLibrary),
    K("TlsFree", k_TlsFree), K("TlsSetValue", k_TlsSetValue), K("GetVersionExA", k_GetVersionExA),
    K("GetCurrentThreadId", k_GetCurrentThreadId), K("TlsGetValue", k_TlsGetValue), K("LeaveCriticalSection", k_CritNop),
    K("EnterCriticalSection", k_CritNop), K("WriteFile", k_WriteFile), K("GlobalAlloc", k_GlobalAlloc),
    K("OutputDebugStringA", k_OutputDebugStringA), K("CreateFileA", k_CreateFileA), K("SetLastError", k_SetLastError),
    K("GlobalSize", k_GlobalSize), K("GlobalFree", k_GlobalFree), K("OpenFileMappingA", k_OpenFileMappingA),
#define U(n, f) {"USER32.dll", n, (void *)f}
    U("WindowFromDC", u_WindowFromDC), U("GetWindowRect", u_GetWindowRect), U("FillRect", u_FillRect),
    U("UnhookWindowsHookEx", u_Unhook), U("SetWindowsHookExA", u_SetWindowsHookExA), U("CallNextHookEx", u_CallNextHookEx),
    U("PostQuitMessage", u_PostQuitMessage), U("DefWindowProcA", u_DefWindowProcA), U("CreateWindowExA", u_CreateWindowExA),
    U("RegisterClassExA", u_RegisterClassExA), U("LoadCursorA", u_LoadCursorA), U("LoadIconA", u_LoadCursorA),
    U("AdjustWindowRectEx", u_AdjustWindowRectEx), U("DestroyWindow", u_DestroyWindow), U("PostMessageA", u_PostMessageA),
    U("IsWindow", u_IsWindow), U("GetDC", u_GetDC), U("ReleaseDC", u_ReleaseDC), U("ClientToScreen", u_ClientToScreen),
    U("GetClientRect", u_GetClientRect), U("GetParent", u_GetParent), U("wsprintfA", u_wsprintfA),
    U("MessageBoxA", u_MessageBoxA), U("GetWindowTextA", u_GetWindowTextA), U("GetWindowLongA", u_GetWindowLongA),
    U("GetClassNameA", u_GetClassNameA),
#define G(n, f) {"GDI32.dll", n, (void *)f}
    G("DescribePixelFormat", g_DescribePixelFormat), G("GetObjectType", g_GetObjectType), G("GetCurrentObject", g_GetCurrentObject),
    G("GetPixelFormat", g_GetPixelFormat), G("DeleteDC", g_one1), G("CreateDIBSection", g_CreateDIBSection),
    G("DeleteObject", g_one1), G("CreateSolidBrush", g_one1), G("GetObjectA", g_GetObjectA), G("ExtEscape", g_ExtEscape),
    G("SetDIBColorTable", g_SetDIBColorTable), G("GetPaletteEntries", g_GetPaletteEntries), G("GetDeviceCaps", g_GetDeviceCaps),
    G("SetPixelFormat", g_SetPixelFormat), G("GetStockObject", g_GetStockObject), G("GetDIBits", g_GetDIBits),
    G("CreateCompatibleBitmap", g_CreateCompatibleBitmap), G("CreateCompatibleDC", g_CreateCompatibleDC),
    G("SelectObject", g_SelectObject),
#define A(n, f) {"ADVAPI32.dll", n, (void *)f}
    A("RegCreateKeyExA", a_RegCreateKeyExA), A("RegOpenKeyExA", a_RegOpenKeyExA), A("RegQueryValueExA", a_RegQueryValueExA),
    A("RegCloseKey", a_RegCloseKey),
#define C(n, f) {"MSVCRT.dll", n, (void *)f}
    C("strstr", strstr), C("_CIexp", asm_CIexp), C("fwrite", c_fwrite), C("_CIpow", asm_CIpow), C("ceil", ceil),
    C("floor", floor), C("memmove", memmove), C("_strnicmp", strncasecmp), C("free", free), C("malloc", malloc),
    C("_ftol", asm_ftol), C("sprintf", sprintf), C("atoi", atoi), C("getenv", c_getenv), C("abort", c_abort),
    C("printf", c_printf), C("fprintf", fprintf), C("fopen", c_fopen), C("strncpy", strncpy), C("_itoa", c_itoa),
    C("fclose", fclose), C("exit", c_exit), C("strncmp", strncmp),
};

/* ---------- DirectDraw stand-in (logs every method; filled in as the ICD needs it) ---------- */
#define DD_SLOTS 64
static void *dd_vtbl[DD_SLOTS], *dds_vtbl[DD_SLOTS], *ddc_vtbl[DD_SLOTS];
static int dd_unknown(const char *what, int i) { lg("DDRAW %s method %d (unhandled)\n", what, i); fprintf(stderr, "ddraw %s %d\n", what, i); _exit(5); }
#define TR(kind, n) static DWORD WINAPI kind##_m##n(void) { return dd_unknown(#kind, n); }
#define TR8(k, b) TR(k, b##0) TR(k, b##1) TR(k, b##2) TR(k, b##3) TR(k, b##4) TR(k, b##5) TR(k, b##6) TR(k, b##7)
TR8(dd, 0) TR8(dd, 1) TR8(dd, 2) TR8(dd, 3)
TR8(dds, 0) TR8(dds, 1) TR8(dds, 2) TR8(dds, 3) TR8(dds, 4) TR8(dds, 5)
TR8(ddc, 0)
#define FILL8(t, k, b) t[b##0] = (void *)k##_m##b##0; t[b##1] = (void *)k##_m##b##1; t[b##2] = (void *)k##_m##b##2; t[b##3] = (void *)k##_m##b##3; \
    t[b##4] = (void *)k##_m##b##4; t[b##5] = (void *)k##_m##b##5; t[b##6] = (void *)k##_m##b##6; t[b##7] = (void *)k##_m##b##7;
#include "sisload_dd.inc"

/* ---------- PE loader ---------- */
static uint8_t *image;
static void load_pe(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc(n); if (fread(d, 1, n, f) != (size_t)n) exit(1); fclose(f);
    uint32_t pe = *(uint32_t *)(d + 0x3c), opt = pe + 24;
    uint16_t nsec = *(uint16_t *)(d + pe + 6), optsz = *(uint16_t *)(d + pe + 20);
    uint32_t base = *(uint32_t *)(d + opt + 28), size = *(uint32_t *)(d + opt + 56), hdrs = *(uint32_t *)(d + opt + 60);
    image = mmap((void *)base, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (image != (void *)base) { perror("mmap image"); exit(1); }
    memcpy(image, d, hdrs);
    for (int i = 0; i < nsec; i++) {
        uint8_t *s = d + opt + optsz + 40 * i;
        uint32_t va = *(uint32_t *)(s + 12), rs = *(uint32_t *)(s + 16), ro = *(uint32_t *)(s + 20);
        memcpy(image + va, d + ro, rs);
    }
    uint32_t imp = *(uint32_t *)(d + opt + 96 + 8);
    int missing = 0;
    for (uint32_t *desc = (uint32_t *)(image + imp); desc[3]; desc += 5) {
        const char *dll = (char *)image + desc[3];
        uint32_t *olt = (uint32_t *)(image + (desc[0] ? desc[0] : desc[4])), *iat = (uint32_t *)(image + desc[4]);
        for (int j = 0; olt[j]; j++) {
            const char *nm = (char *)image + olt[j] + 2;
            void *fn = 0;
            for (size_t k = 0; k < sizeof imps / sizeof imps[0]; k++)
                if (!strcasecmp(imps[k].dll, dll) && !strcmp(imps[k].name, nm)) fn = imps[k].fn;
            if (!fn) { fprintf(stderr, "missing import %s!%s\n", dll, nm); missing++; }
            iat[j] = (uint32_t)(uintptr_t)fn;
        }
    }
    if (missing) exit(2);
    free(d);
}
static void *export_of(const char *name)
{
    uint32_t pe = *(uint32_t *)(image + 0x3c), ex = *(uint32_t *)(image + pe + 24 + 96);
    uint32_t *e = (uint32_t *)(image + ex);
    uint32_t n = e[6], *names = (uint32_t *)(image + e[8]), *funcs = (uint32_t *)(image + e[7]);
    uint16_t *ords = (uint16_t *)(image + e[9]);
    for (uint32_t i = 0; i < n; i++) if (!strcmp((char *)image + names[i], name)) return image + funcs[ords[i]];
    fprintf(stderr, "no export %s\n", name); exit(2);
}

static void setup_fs(void)
{
    *(uint32_t *)(teb + 0x18) = (uint32_t)(uintptr_t)teb;
    *(uint32_t *)(teb + 0x20) = 0x100; *(uint32_t *)(teb + 0x24) = 0x200;
    struct user_desc u = { .entry_number = 1, .base_addr = (uint32_t)(uintptr_t)teb, .limit = 1, .seg_32bit = 1,
                           .limit_in_pages = 1, .useable = 1 };
    if (syscall(SYS_modify_ldt, 1, &u, sizeof u)) { perror("modify_ldt"); exit(1); }
    uint16_t sel = (1 << 3) | 7;
    __asm__ volatile("movw %0, %%fs" ::"r"(sel));
}

static void segv(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    fprintf(stderr, "signal %d at eip=%08x addr=%p eax=%08x ebx=%08x ecx=%08x edx=%08x esi=%08x edi=%08x esp=%08x ebp=%08x\n", sig,
            uc->uc_mcontext.gregs[REG_EIP], si->si_addr, uc->uc_mcontext.gregs[REG_EAX], uc->uc_mcontext.gregs[REG_EBX],
            uc->uc_mcontext.gregs[REG_ECX], uc->uc_mcontext.gregs[REG_EDX], uc->uc_mcontext.gregs[REG_ESI],
            uc->uc_mcontext.gregs[REG_EDI], uc->uc_mcontext.gregs[REG_ESP], uc->uc_mcontext.gregs[REG_EBP]);
    uint32_t *sp = (uint32_t *)uc->uc_mcontext.gregs[REG_ESP];
    fprintf(stderr, "stack:"); for (int i = 0; i < 24; i++) fprintf(stderr, " %08x", sp[i]); fprintf(stderr, "\n");
    lg("SIGNAL %d eip=%08x\n", sig, uc->uc_mcontext.gregs[REG_EIP]);
    _exit(6);
}

#include "sisload_hw.inc"
#include "sisload_scene.inc"
#include "sisload_main.inc"
