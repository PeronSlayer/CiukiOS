/* CiukiOS host harness: Win32 shims for the Trident Blade OpenGL ICD
 * capture (fx-tridentxp round 2).  Adapted from the fx-i740 harness
 * (tests/host/i740_vendor/shims.c, CiukiOS code).
 *
 * Only what the vendor ICDs import is provided, with Windows 2000
 * behaviour where it matters (GetVersionExA, TLS at TEB+0x88).  The display
 * driver's escape interface (GDI ExtEscape 0x1100) is a recorder; the
 * DirectDraw objects the ICD creates are emulated in host memory with
 * stable fake video-memory addresses so the emitted command stream can be
 * decoded.  The MSVCRT entries are thin host wrappers.  Nothing here
 * touches hardware.
 */
#define _GNU_SOURCE
#include "capture.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef uint32_t DWORD;
typedef int32_t LONG;
typedef int BOOL;
typedef void *HANDLE;

static int verbose_calls;
void shim_set_verbose(int v) { verbose_calls = v; }
#define TRACE(...) do { if (verbose_calls) { fprintf(stderr, "  [shim] " __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* ------------------------------------------------------------------ */
/* KERNEL32                                                           */
/* ------------------------------------------------------------------ */

static DWORD last_error;
static char command_line[] = "tridcapture.exe";
static char env_block[] = "PATH=C:\\WINDOWS\0\0";
static uint16_t env_block_w[] = { 'P', '=', 'C', 0, 0 };

static DWORD W32 k_GetVersion(void) { return 0x08930005u; /* Windows 2000: 5.0 build 2195 */ }
static BOOL W32 k_GetVersionExA(uint8_t *vi)
{
    DWORD sz; memcpy(&sz, vi, 4);
    DWORD v[4] = { 5, 0, 2195, 2 /* Windows 2000, VER_PLATFORM_WIN32_NT */ };
    memcpy(vi + 4, v, sizeof v);
    if (sz >= 148) memset(vi + 20, 0, 128);
    return 1;
}
static char *W32 k_GetCommandLineA(void) { return command_line; }
static char *W32 k_GetEnvironmentStrings(void) { return env_block; }
static void *W32 k_GetEnvironmentStringsW(void) { return env_block_w; }
static BOOL W32 k_FreeEnvironmentStringsA(void *p) { (void)p; return 1; }
static BOOL W32 k_FreeEnvironmentStringsW(void *p) { (void)p; return 1; }
static void W32 k_GetStartupInfoA(uint8_t *si) { memset(si, 0, 68); DWORD cb = 68; memcpy(si, &cb, 4); }
static HANDLE W32 k_GetStdHandle(DWORD n) { return (HANDLE)(uintptr_t)(0x100 + (n & 0xff)); }
static DWORD W32 k_GetFileType(HANDLE h) { (void)h; return 2; /* FILE_TYPE_CHAR */ }
static DWORD W32 k_SetHandleCount(DWORD n) { return n; }
static DWORD W32 k_GetModuleFileNameA(HANDLE m, char *buf, DWORD n)
{
    (void)m;
    const char *s = "C:\\WINDOWS\\SYSTEM\\tridicdp.dll";
    size_t l = strlen(s);
    if (n == 0) return 0;
    if (l >= n) l = n - 1;
    memcpy(buf, s, l); buf[l] = 0;
    return (DWORD)l;
}
/* Windows 9x KERNEL32 exports by ordinal only the Win16Mutex services that
 * DirectX-era drivers locate by walking kernel32's export directory:
 * 93 GetpWin16Lock, 97 _EnterSysLevel, 98 _LeaveSysLevel. */
static uint32_t win16_lock_word;
static void W32 k_GetpWin16Lock(void **out) { *out = &win16_lock_word; }
static void W32 k_EnterSysLevel(void *lock) { (void)lock; win16_lock_word++; }
static void W32 k_LeaveSysLevel(void *lock) { (void)lock; win16_lock_word--; }
static uint8_t *fake_kernel32;
static uint8_t *kernel32_image(void)
{
    if (fake_kernel32) return fake_kernel32;
    uint8_t *b = mmap(NULL, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (b == MAP_FAILED) _exit(4);
    uint32_t base = (uint32_t)(uintptr_t)b;
    b[0] = 'M'; b[1] = 'Z';
    uint32_t pe = 0x80; memcpy(b + 0x3c, &pe, 4);
    memcpy(b + pe, "PE\0\0", 4);
    uint16_t mach = 0x14c; memcpy(b + pe + 4, &mach, 2);
    uint32_t exp = 0x400; memcpy(b + pe + 0x78, &exp, 4);       /* export directory RVA */
    uint32_t nfunc = 100, ordbase = 1, funcs = 0x500, name = 0x480;
    memcpy(b + exp + 0x0c, &name, 4);
    memcpy(b + exp + 0x10, &ordbase, 4);
    memcpy(b + exp + 0x14, &nfunc, 4);
    memcpy(b + exp + 0x1c, &funcs, 4);
    memcpy(b + 0x480, "KERNEL32.dll", 13);
    void *fn[100] = { 0 };
    fn[92] = (void *)k_GetpWin16Lock; fn[96] = (void *)k_EnterSysLevel; fn[97] = (void *)k_LeaveSysLevel;
    for (int i = 0; i < 100; i++) {
        char nm[32]; snprintf(nm, sizeof nm, "#%d", i + 1);
        void *f = fn[i] ? fn[i] : pe_make_trap("KERNEL32.dll", nm);
        uint32_t rva = (uint32_t)(uintptr_t)f - base;
        memcpy(b + funcs + 4 * i, &rva, 4);
    }
    fake_kernel32 = b;
    return b;
}
static void *kernel32_by_name(const char *n);

static HANDLE W32 k_GetModuleHandleA(const char *n)
{
    if (!n) return (HANDLE)0x400000;
    if (!strcasecmp(n, "kernel32") || !strcasecmp(n, "kernel32.dll")) return kernel32_image();
    struct pe_image *img = pe_find(n);
    if (!img) {
        char b[64]; snprintf(b, sizeof b, "%s.dll", n);
        img = pe_find(b);
    }
    TRACE("GetModuleHandleA(%s) -> %p", n, img ? img->base : NULL);
    return img ? img->base : NULL;
}
#define FAKE_DDRAW_MODULE ((HANDLE)0x7d000000)
static HANDLE W32 k_LoadLibraryA(const char *n)
{
    TRACE("LoadLibraryA(%s)", n ? n : "(null)");
    if (n && (!strcasecmp(n, "ddraw.dll") || !strcasecmp(n, "ddraw"))) return FAKE_DDRAW_MODULE;
    return k_GetModuleHandleA(n);
}
static BOOL W32 k_FreeLibrary(HANDLE m) { (void)m; return 1; }
static int W32 k_lstrcmpiA(const char *a, const char *b) { return strcasecmp(a ? a : "", b ? b : ""); }
static HANDLE W32 k_OpenProcess(DWORD a, BOOL i, DWORD pid) { (void)a; (void)i; (void)pid; return (HANDLE)0x7002; }
static void W32 k_Sleep(DWORD ms) { (void)ms; }
static void *W32 k_GetProcAddress(HANDLE m, const char *n)
{
    if (m == FAKE_DDRAW_MODULE) {
        void *p = ((uintptr_t)n >> 16) ? ddraw_resolve("DDRAW.dll", n) : NULL;
        TRACE("GetProcAddress(DDRAW,%s) -> %p", ((uintptr_t)n >> 16) ? n : "#", p);
        return p;
    }
    if (m && m == (HANDLE)fake_kernel32) {
        void *p = ((uintptr_t)n >> 16) ? kernel32_by_name(n) : NULL;
        TRACE("GetProcAddress(KERNEL32,%s) -> %p", ((uintptr_t)n >> 16) ? n : "#", p);
        return p;
    }
    for (int i = 0; i < 8; i++) {
        struct pe_image *img = pe_image_at(i);
        if (img && img->base == m) {
            void *p = ((uintptr_t)n >> 16) ? pe_export(img, n) : NULL;
            TRACE("GetProcAddress(%s,%s) -> %p", img->name, ((uintptr_t)n >> 16) ? n : "#", p);
            return p;
        }
    }
    TRACE("GetProcAddress(%p,%s) -> NULL", m, ((uintptr_t)n >> 16) ? n : "#");
    return NULL;
}

/* heaps */
static HANDLE W32 k_HeapCreate(DWORD f, DWORD i, DWORD m) { (void)f; (void)i; (void)m; return (HANDLE)0x5000; }
static BOOL W32 k_HeapDestroy(HANDLE h) { (void)h; return 1; }
static void *W32 k_HeapAlloc(HANDLE h, DWORD f, DWORD n)
{
    (void)h;
    void *p = (f & 8) ? calloc(1, n ? n : 1) : malloc(n ? n : 1);
    return p;
}
static void *W32 k_HeapReAlloc(HANDLE h, DWORD f, void *p, DWORD n)
{
    (void)h;
    if (f & 0x10) return NULL; /* HEAP_REALLOC_IN_PLACE_ONLY */
    size_t old = p ? malloc_usable_size_shim(p) : 0;
    void *q = realloc(p, n ? n : 1);
    if (q && (f & 8) && n > old) memset((uint8_t *)q + old, 0, n - old);
    return q;
}
static BOOL W32 k_HeapFree(HANDLE h, DWORD f, void *p) { (void)h; (void)f; free(p); return 1; }

struct vregion { uint8_t *base; uint32_t size; };
static struct vregion vregions[256];
static void *W32 k_VirtualAlloc(void *addr, DWORD size, DWORD type, DWORD prot)
{
    (void)prot;
    if (addr && (type & 0x1000) && !(type & 0x2000)) {
        uintptr_t a = (uintptr_t)addr & ~0xfffu;
        uintptr_t e = ((uintptr_t)addr + size + 0xfff) & ~0xfffu;
        if (mprotect((void *)a, e - a, PROT_READ | PROT_WRITE) != 0) return NULL;
        return addr;
    }
    void *p = mmap(addr, size, (type & 0x1000) ? PROT_READ | PROT_WRITE : PROT_NONE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT | (addr ? MAP_FIXED_NOREPLACE : 0), -1, 0);
    if (p == MAP_FAILED) return NULL;
    for (int i = 0; i < 256; i++) if (!vregions[i].base) { vregions[i].base = p; vregions[i].size = size; break; }
    return p;
}
static BOOL W32 k_VirtualFree(void *addr, DWORD size, DWORD type)
{
    if (type & 0x8000) {
        for (int i = 0; i < 256; i++) if (vregions[i].base == addr) { munmap(addr, vregions[i].size); vregions[i].base = NULL; return 1; }
        return 0;
    }
    uintptr_t a = (uintptr_t)addr & ~0xfffu;
    uintptr_t e = ((uintptr_t)addr + size + 0xfff) & ~0xfffu;
    return mprotect((void *)a, e - a, PROT_NONE) == 0;
}
static HANDLE W32 k_GlobalAlloc(DWORD f, DWORD n) { return (f & 0x40) ? calloc(1, n ? n : 1) : malloc(n ? n : 1); }
static HANDLE W32 k_GlobalFree(HANDLE h) { free(h); return NULL; }
static DWORD W32 k_GlobalSize(HANDLE h) { return h ? (DWORD)malloc_usable_size_shim(h) : 0; }

/* code pages: ASCII identity */
static DWORD W32 k_GetACP(void) { return 1252; }
static DWORD W32 k_GetOEMCP(void) { return 437; }
static BOOL W32 k_GetCPInfo(DWORD cp, uint8_t *info) { (void)cp; memset(info, 0, 20); DWORD m = 1; memcpy(info, &m, 4); info[4] = '?'; return 1; }
static int W32 k_MultiByteToWideChar(DWORD cp, DWORD f, const char *s, int n, uint16_t *d, int dn)
{
    (void)cp; (void)f;
    if (n < 0) n = (int)strlen(s) + 1;
    if (!dn) return n;
    int k = n < dn ? n : dn;
    for (int i = 0; i < k; i++) d[i] = (uint8_t)s[i];
    return k;
}
static int W32 k_WideCharToMultiByte(DWORD cp, DWORD f, const uint16_t *s, int n, char *d, int dn, const char *def, BOOL *used)
{
    (void)cp; (void)f; (void)def;
    if (used) *used = 0;
    if (n < 0) { n = 0; while (s[n]) n++; n++; }
    if (!dn) return n;
    int k = n < dn ? n : dn;
    for (int i = 0; i < k; i++) d[i] = (char)(s[i] < 0x100 ? s[i] : '?');
    return k;
}
static int W32 k_LCMapStringA(DWORD l, DWORD f, const char *s, int n, char *d, int dn)
{
    (void)l;
    if (n < 0) n = (int)strlen(s) + 1;
    if (!dn) return n;
    int k = n < dn ? n : dn;
    for (int i = 0; i < k; i++) d[i] = (f & 0x100) ? (char)toupper((unsigned char)s[i]) : (f & 0x200) ? (char)tolower((unsigned char)s[i]) : s[i];
    return k;
}
static int W32 k_LCMapStringW(DWORD l, DWORD f, const uint16_t *s, int n, uint16_t *d, int dn)
{
    (void)l;
    if (n < 0) { n = 0; while (s[n]) n++; n++; }
    if (!dn) return n;
    int k = n < dn ? n : dn;
    for (int i = 0; i < k; i++) d[i] = (f & 0x100) && s[i] < 128 ? (uint16_t)toupper(s[i]) : (f & 0x200) && s[i] < 128 ? (uint16_t)tolower(s[i]) : s[i];
    return k;
}
static BOOL W32 k_GetStringTypeA(DWORD l, DWORD t, const char *s, int n, uint16_t *out)
{
    (void)l; (void)t;
    if (n < 0) n = (int)strlen(s) + 1;
    for (int i = 0; i < n; i++) {
        unsigned c = (unsigned char)s[i];
        uint16_t v = 0;
        if (isupper(c)) v |= 1; if (islower(c)) v |= 2; if (isdigit(c)) v |= 4; if (isspace(c)) v |= 8;
        if (ispunct(c)) v |= 0x10; if (iscntrl(c)) v |= 0x20; if (c == ' ' || c == '\t') v |= 0x40; if (isxdigit(c)) v |= 0x80; if (isalpha(c)) v |= 0x100;
        out[i] = v;
    }
    return 1;
}
static BOOL W32 k_GetStringTypeW(DWORD t, const uint16_t *s, int n, uint16_t *out)
{
    (void)t;
    if (n < 0) { n = 0; while (s[n]) n++; n++; }
    for (int i = 0; i < n; i++) {
        unsigned c = s[i] < 128 ? s[i] : 0;
        uint16_t v = 0;
        if (isupper(c)) v |= 1; if (islower(c)) v |= 2; if (isdigit(c)) v |= 4; if (isspace(c)) v |= 8;
        if (ispunct(c)) v |= 0x10; if (iscntrl(c)) v |= 0x20; if (c == ' ' || c == '\t') v |= 0x40; if (isxdigit(c)) v |= 0x80; if (isalpha(c)) v |= 0x100;
        out[i] = v;
    }
    return 1;
}
static int W32 k_CompareStringA(DWORD l, DWORD f, const char *a, int na, const char *b, int nb)
{
    (void)l; (void)f;
    if (na < 0) na = (int)strlen(a);
    if (nb < 0) nb = (int)strlen(b);
    int r = memcmp(a, b, (size_t)(na < nb ? na : nb));
    if (!r) r = na - nb;
    return r < 0 ? 1 : r > 0 ? 3 : 2;
}
static int W32 k_CompareStringW(DWORD l, DWORD f, const uint16_t *a, int na, const uint16_t *b, int nb)
{
    (void)l; (void)f;
    if (na < 0) { na = 0; while (a[na]) na++; }
    if (nb < 0) { nb = 0; while (b[nb]) nb++; }
    for (int i = 0; i < na && i < nb; i++) if (a[i] != b[i]) return a[i] < b[i] ? 1 : 3;
    return na < nb ? 1 : na > nb ? 3 : 2;
}
static int W32 k_GetLocaleInfoA(DWORD l, DWORD t, char *d, int n) { (void)l; (void)t; if (n > 1) { d[0] = '1'; d[1] = 0; } return 2; }
static int W32 k_GetLocaleInfoW(DWORD l, DWORD t, uint16_t *d, int n) { (void)l; (void)t; if (n > 1) { d[0] = '1'; d[1] = 0; } return 2; }
static BOOL W32 k_SetEnvironmentVariableA(const char *a, const char *b) { (void)a; (void)b; return 1; }

/* TLS: Windows 98 keeps the slots in the thread database at TEB+0x88. */
static uint8_t tls_used[80];
static DWORD W32 k_TlsAlloc(void)
{
    for (int i = 0; i < 80; i++) if (!tls_used[i]) { tls_used[i] = 1; uint32_t z = 0; memcpy(teb_base() + 0x88 + 4 * i, &z, 4); return (DWORD)i; }
    return 0xffffffffu;
}
static BOOL W32 k_TlsFree(DWORD i) { if (i < 80) tls_used[i] = 0; return 1; }
static void *W32 k_TlsGetValue(DWORD i) { uint32_t v = 0; if (i < 80) memcpy(&v, teb_base() + 0x88 + 4 * i, 4); last_error = 0; return (void *)(uintptr_t)v; }
static BOOL W32 k_TlsSetValue(DWORD i, void *v) { uint32_t x = (uint32_t)(uintptr_t)v; if (i >= 80) return 0; memcpy(teb_base() + 0x88 + 4 * i, &x, 4); return 1; }

/* synchronisation: single-threaded harness */
static void W32 k_InitializeCriticalSection(void *c) { memset(c, 0, 24); }
static void W32 k_DeleteCriticalSection(void *c) { (void)c; }
static void W32 k_EnterCriticalSection(void *c) { (void)c; }
static void W32 k_LeaveCriticalSection(void *c) { (void)c; }
static LONG W32 k_InterlockedExchange(LONG *p, LONG v) { LONG o = *p; *p = v; return o; }
static HANDLE W32 k_CreateMutexA(void *sa, BOOL own, const char *n) { (void)sa; (void)own; TRACE("CreateMutexA(%s)", n ? n : "-"); return (HANDLE)0x7001; }
static DWORD W32 k_WaitForSingleObject(HANDLE h, DWORD t) { (void)h; (void)t; return 0; }
static BOOL W32 k_ReleaseMutex(HANDLE h) { (void)h; return 1; }
static BOOL W32 k_CloseHandle(HANDLE h) { (void)h; return 1; }
static DWORD W32 k_GetCurrentThreadId(void) { return 0x1234; }
static DWORD W32 k_GetCurrentProcessId(void) { return 0xFFF71234u; }
static HANDLE W32 k_GetCurrentProcess(void) { return (HANDLE)0xffffffff; }
static DWORD W32 k_GetLastError(void) { return last_error; }
static void W32 k_SetLastError(DWORD e) { last_error = e; }
static void W32 k_OutputDebugStringA(const char *s) { capture_note("debug", s); }
static void W32 k_ExitProcess(DWORD c) { fprintf(stderr, "trident-capture: vendor ExitProcess(%u)\n", c); _exit(5); }
static BOOL W32 k_TerminateProcess(HANDLE h, DWORD c) { (void)h; fprintf(stderr, "trident-capture: vendor TerminateProcess(%u)\n", c); _exit(5); }
static void W32 k_RaiseException(DWORD code, DWORD f, DWORD n, const DWORD *a) { (void)f; (void)n; (void)a; fprintf(stderr, "trident-capture: vendor RaiseException(%08x)\n", code); _exit(5); }
static BOOL W32 k_CreateProcessA(void *a, void *b, void *c, void *d, BOOL e, DWORD f, void *g, void *h, void *i, void *j)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; last_error = 2; return 0; }
static HANDLE W32 k_CreateToolhelp32Snapshot(DWORD f, DWORD p) { (void)f; (void)p; return (HANDLE)-1; }
static BOOL W32 k_Module32First(HANDLE h, void *m) { (void)h; (void)m; return 0; }
static BOOL W32 k_Module32Next(HANDLE h, void *m) { (void)h; (void)m; return 0; }

/* files: no file system access is granted to the vendor code */
static HANDLE W32 k_CreateFileA(const char *n, DWORD a, DWORD s, void *sa, DWORD c, DWORD f, HANDLE t)
{ (void)a; (void)s; (void)sa; (void)c; (void)f; (void)t; TRACE("CreateFileA(%s) refused", n); last_error = 5; return (HANDLE)-1; }
static BOOL W32 k_ReadFile(HANDLE h, void *b, DWORD n, DWORD *got, void *o) { (void)h; (void)b; (void)n; (void)o; if (got) *got = 0; return 0; }
static BOOL W32 k_WriteFile(HANDLE h, const void *b, DWORD n, DWORD *got, void *o)
{
    (void)o;
    if ((uintptr_t)h >= 0x100 && (uintptr_t)h < 0x200) fprintf(stderr, "%.*s", (int)n, (const char *)b);
    if (got) *got = n;
    return 1;
}
static DWORD W32 k_SetFilePointer(HANDLE h, LONG d, LONG *hi, DWORD m) { (void)h; (void)d; (void)hi; (void)m; return 0xffffffffu; }
static BOOL W32 k_SetEndOfFile(HANDLE h) { (void)h; return 0; }
static BOOL W32 k_FlushFileBuffers(HANDLE h) { (void)h; return 1; }
static BOOL W32 k_SetStdHandle(DWORD n, HANDLE h) { (void)n; (void)h; return 1; }

/* ------------------------------------------------------------------ */
/* ADVAPI32: an empty registry (driver defaults)                      */
/* ------------------------------------------------------------------ */
static LONG W32 a_RegOpenKeyExA(HANDLE k, const char *s, DWORD o, DWORD m, HANDLE *r)
{ (void)k; (void)o; (void)m; TRACE("RegOpenKeyExA(%s) -> not found", s ? s : "-"); if (r) *r = NULL; return 2; }
static LONG W32 a_RegQueryValueExA(HANDLE k, const char *n, DWORD *r, DWORD *t, uint8_t *d, DWORD *c)
{ (void)k; (void)r; (void)t; (void)d; (void)c; TRACE("RegQueryValueExA(%s) -> not found", n ? n : "-"); return 2; }
static LONG W32 a_RegCloseKey(HANDLE k) { (void)k; return 0; }

/* ------------------------------------------------------------------ */
/* USER32 / GDI32: one window, one DC                                 */
/* ------------------------------------------------------------------ */
#define FAKE_HDC ((HANDLE)0x1000)
#define FAKE_HWND ((HANDLE)0x2000)

struct rect { LONG l, t, r, b; };

static int __attribute__((force_align_arg_pointer)) u_wsprintfA(char *buf, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, 1024, fmt, ap);
    va_end(ap);
    return n;
}
static HANDLE W32 u_WindowFromDC(HANDLE dc) { return dc == FAKE_HDC ? FAKE_HWND : NULL; }
static BOOL W32 u_GetClientRect(HANDLE w, struct rect *r) { TRACE("GetClientRect(%p)", w); r->l = 0; r->t = 0; r->r = capture_width(); r->b = capture_height(); return 1; }
static BOOL W32 u_ClientToScreen(HANDLE w, LONG *pt) { (void)w; (void)pt; return 1; }
static BOOL W32 u_RedrawWindow(HANDLE w, void *r, HANDLE g, DWORD f) { (void)w; (void)r; (void)g; (void)f; return 1; }
static BOOL W32 u_IntersectRect(struct rect *d, const struct rect *a, const struct rect *b)
{
    TRACE("IntersectRect a=%d,%d,%d,%d b=%d,%d,%d,%d", a->l, a->t, a->r, a->b, b->l, b->t, b->r, b->b);
    d->l = a->l > b->l ? a->l : b->l; d->t = a->t > b->t ? a->t : b->t;
    d->r = a->r < b->r ? a->r : b->r; d->b = a->b < b->b ? a->b : b->b;
    if (d->l >= d->r || d->t >= d->b) { memset(d, 0, sizeof *d); return 0; }
    return 1;
}
static int W32 u_FillRect(HANDLE dc, const struct rect *r, HANDLE br) { (void)dc; (void)r; (void)br; return 1; }
static int hook_id;
static void *hook_proc;
void *shim_window_hook(int *id) { if (id) *id = hook_id; return hook_proc; }
static HANDLE W32 u_SetWindowsHookExA(int id, void *f, HANDLE m, DWORD t)
{
    (void)m;
    TRACE("SetWindowsHookExA(%d,%p,thread=%#x)", id, f, t);
    hook_id = id; hook_proc = f;
    return (HANDLE)0x3001;
}
static BOOL W32 u_UnhookWindowsHookEx(HANDLE h) { (void)h; return 1; }
static LONG W32 u_CallNextHookEx(HANDLE h, int c, DWORD w, LONG l) { (void)h; (void)c; (void)w; (void)l; return 0; }

static int W32 g_GetDeviceCaps(HANDLE dc, int idx)
{
    int v = 0;
    switch (idx) {
    case 8: v = 640; break;                    /* HORZRES: the desktop, not the window */
    case 10: v = 480; break;                   /* VERTRES */
    case 12: v = 16; break;                    /* BITSPIXEL */
    case 14: v = 1; break;                     /* PLANES */
    case 2: v = 0; break;                      /* TECHNOLOGY: DT_RASDISPLAY */
    case 24: v = 1 << 16; break;               /* NUMCOLORS */
    case 38: v = 0x7e99; break;                /* RASTERCAPS */
    case 104: v = 0; break;                    /* SIZEPALETTE */
    case 116: v = 75; break;                   /* VREFRESH */
    case 117: v = 480; break;                  /* DESKTOPVERTRES */
    case 118: v = 640; break;                  /* DESKTOPHORZRES */
    default: v = 0;
    }
    TRACE("GetDeviceCaps(%p,%d) -> %d", dc, idx, v);
    return v;
}
static int W32 g_GetPixelFormat(HANDLE dc) { (void)dc; return capture_pixel_format(); }
static int W32 g_DescribePixelFormat(HANDLE dc, int i, DWORD n, void *pfd) { return capture_describe_pixel_format(dc, i, n, pfd); }
static DWORD W32 g_GetObjectType(HANDLE h)
{
    if (h == FAKE_HDC) return 3;          /* OBJ_DC */
    if (h == (HANDLE)0x1100) return 10;   /* OBJ_MEMDC */
    if (h && ((struct { uint32_t m; } *)h)->m == 0x44494231u) return 7; /* OBJ_BITMAP */
    return 0;
}
static BOOL W32 g_GdiFlush(void) { return 1; }
static HANDLE W32 g_GetStockObject(int i) { return (HANDLE)(uintptr_t)(0x6000 + i); }
static HANDLE W32 g_CreateSolidBrush(DWORD c) { (void)c; return (HANDLE)0x6100; }
static HANDLE W32 g_SelectObject(HANDLE dc, HANDLE o) { (void)dc; return o; }
static HANDLE W32 g_CreateCompatibleDC(HANDLE dc) { (void)dc; return (HANDLE)0x1100; }
/* DIB sections: host memory bitmaps (the ICD's software side buffers) */
struct dib { uint32_t magic; int32_t w, h; uint16_t planes, bpp; uint32_t stride; void *bits; uint8_t bih[40]; };
#define DIB_MAGIC 0x44494231u
static HANDLE W32 g_CreateDIBSection(HANDLE dc, const uint8_t *bi, DWORD u, void **bits, HANDLE s, DWORD o)
{
    (void)dc; (void)u; (void)s; (void)o;
    struct dib *d = calloc(1, sizeof *d);
    int32_t w, h; uint16_t bpp;
    memcpy(&w, bi + 4, 4); memcpy(&h, bi + 8, 4); memcpy(&bpp, bi + 14, 2);
    d->magic = DIB_MAGIC; d->w = w; d->h = h; d->planes = 1; d->bpp = bpp;
    d->stride = (uint32_t)((w * bpp + 31) / 32 * 4);
    uint32_t rows = (uint32_t)(h < 0 ? -h : h);
    d->bits = calloc(1, d->stride * rows + 16);
    memcpy(d->bih, bi, 40);
    if (bits) *bits = d->bits;
    TRACE("CreateDIBSection %dx%d bpp=%u -> %p", w, h, bpp, d->bits);
    return d;
}
static int W32 g_GetObjectA(HANDLE h, int n, void *p)
{
    struct dib *d = h;
    if (d && d->magic == DIB_MAGIC) {
        /* BITMAP (24 bytes), then DIBSECTION adds BITMAPINFOHEADER, masks, handle, offset */
        uint8_t buf[84];
        memset(buf, 0, sizeof buf);
        int32_t ah = d->h < 0 ? -d->h : d->h;
        uint32_t v;
        v = 0; memcpy(buf, &v, 4);
        memcpy(buf + 4, &d->w, 4); memcpy(buf + 8, &ah, 4); memcpy(buf + 12, &d->stride, 4);
        memcpy(buf + 16, &d->planes, 2); memcpy(buf + 18, &d->bpp, 2);
        uint32_t bp = (uint32_t)(uintptr_t)d->bits; memcpy(buf + 20, &bp, 4);
        memcpy(buf + 24, d->bih, 40);
        int k = n < (int)sizeof buf ? n : (int)sizeof buf;
        memcpy(p, buf, (size_t)k);
        return k;
    }
    memset(p, 0, (size_t)n);
    return 0;
}

static int W32 u_GetClassNameA(HANDLE w, char *b, int n) { (void)w; if (n > 0) snprintf(b, (size_t)n, "CiukiCapture"); return (int)strlen(b); }
static int W32 u_GetWindowTextA(HANDLE w, char *b, int n) { (void)w; if (n > 0) snprintf(b, (size_t)n, "capture"); return (int)strlen(b); }
static BOOL W32 u_IsChild(HANDLE p, HANDLE c) { (void)p; (void)c; return 0; }
static HANDLE W32 u_GetDC(HANDLE w) { (void)w; return FAKE_HDC; }
static int W32 u_ReleaseDC(HANDLE w, HANDLE dc) { (void)w; (void)dc; return 1; }
static BOOL W32 g_DeleteDC(HANDLE dc) { (void)dc; return 1; }
static BOOL W32 g_DeleteObject(HANDLE o) { (void)o; return 1; }
static HANDLE W32 g_GetCurrentObject(HANDLE dc, DWORD type) { (void)dc; (void)type; return NULL; }
static HANDLE W32 g_CreatePalette(const void *lp) { (void)lp; return (HANDLE)0x6200; }
static DWORD W32 g_GetNearestPaletteIndex(HANDLE p, DWORD c) { (void)p; (void)c; return 0; }
static DWORD W32 g_GetSystemPaletteEntries(HANDLE dc, DWORD s, DWORD n, void *e) { (void)dc; (void)s; if (e) memset(e, 0, 4 * n); return 0; }
static DWORD W32 g_RealizePalette(HANDLE dc) { (void)dc; return 0; }
static int W32 g_ExtEscape(HANDLE dc, int code, int in_size, const void *in, int out_size, void *out)
{
    (void)dc;
    return capture_escape(code, in_size, in, out_size, out);
}

/* ------------------------------------------------------------------ */
/* MSVCRT: host wrappers (cdecl matches the i386 System V convention)  */
/* ------------------------------------------------------------------ */
static uint8_t msvcrt_iob[3 * 32];
static int __attribute__((force_align_arg_pointer)) c_fprintf(void *f, const char *fmt, ...)
{
    char b[512];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    (void)f;
    capture_note("crt", b);
    return n;
}
static int __attribute__((force_align_arg_pointer)) c_sprintf(char *d, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int n = vsprintf(d, fmt, ap);
    va_end(ap);
    return n;
}
static char *c_getenv(const char *n) { (void)n; return NULL; }
static int c_except_handler3(void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; return 1; }
static void c_abort(void) { fprintf(stderr, "trident-capture: vendor abort()\n"); _exit(5); }
static int c_rand(void) { static uint32_t x = 1; x = x * 214013u + 2531011u; return (int)((x >> 16) & 0x7fff); }
double c_pow(double x, double y);
double __attribute__((used)) c_pow(double x, double y) { return pow(x, y); }
/* _ftol: st(0) truncated to a 64-bit integer in edx:eax, popped.
 * _CIpow: st(1) ** st(0), both popped, result in st(0). */
extern void c_ftol(void), c_CIpow(void);
__asm__(".text\n"
        "c_ftol:\n"
        "  sub $12, %esp\n"
        "  fnstcw 8(%esp)\n"
        "  movw 8(%esp), %ax\n"
        "  orw $0x0c00, %ax\n"
        "  movw %ax, 10(%esp)\n"
        "  fldcw 10(%esp)\n"
        "  fistpll (%esp)\n"
        "  fldcw 8(%esp)\n"
        "  movl (%esp), %eax\n"
        "  movl 4(%esp), %edx\n"
        "  add $12, %esp\n"
        "  ret\n"
        "c_CIpow:\n"
        "  push %ecx\n"
        "  push %edx\n"
        "  sub $16, %esp\n"
        "  fstpl 8(%esp)\n"
        "  fstpl (%esp)\n"
        "  call c_pow\n"
        "  add $16, %esp\n"
        "  pop %edx\n"
        "  pop %ecx\n"
        "  ret\n");

/* regions: one rectangle each (the harness window is never obscured) */
struct region { struct rect r; };
static struct region regions[64];
static int region_count;
static HANDLE W32 g_CreateRectRgn(LONG l, LONG t, LONG r, LONG b)
{
    TRACE("%s", "g_CreateRectRgn");
    if (region_count >= 64) return NULL;
    struct region *g = &regions[region_count++];
    g->r.l = l; g->r.t = t; g->r.r = r; g->r.b = b;
    return g;
}
static HANDLE W32 g_CreateRectRgnIndirect(const struct rect *r) { return g_CreateRectRgn(r->l, r->t, r->r, r->b); }
static int W32 g_CombineRgn(struct region *d, struct region *a, struct region *b, int mode)
{
    TRACE("%s", "g_CombineRgn");
    if (!d || !a) return 0;
    if (mode == 5 /* RGN_COPY */ || !b) d->r = a->r;
    else if (mode == 1 /* RGN_AND */) u_IntersectRect(&d->r, &a->r, &b->r);
    else d->r = a->r;
    return 2; /* SIMPLEREGION */
}
static HANDLE W32 g_ExtCreateRegion(const void *x, DWORD n, const uint8_t *data)
{
    TRACE("%s", "g_ExtCreateRegion");
    (void)x; (void)n;
    struct rect r; memcpy(&r, data + 16, sizeof r);
    return g_CreateRectRgnIndirect(&r);
}
static BOOL W32 g_FillRgn(HANDLE dc, HANDLE r, HANDLE b) { (void)dc; (void)r; (void)b; return 1; }
static DWORD W32 g_GetRegionData(struct region *g, DWORD n, uint8_t *d)
{
    TRACE("%s", "g_GetRegionData");
    DWORD need = 32 + 16;
    if (!d || n < need) return need;
    DWORD hdr[4] = { 32, 1 /* RDH_RECTANGLES */, 1, 16 };
    memcpy(d, hdr, 16);
    memcpy(d + 16, &g->r, 16);
    memcpy(d + 32, &g->r, 16);
    return need;
}

/* ------------------------------------------------------------------ */
/* resolver                                                           */
/* ------------------------------------------------------------------ */
struct shim { const char *dll, *name; void *fn; };
#define S(d, n, f) { d, n, (void *)(f) }
static const struct shim shims[] = {
    S("KERNEL32.dll", "GetVersion", k_GetVersion), S("KERNEL32.dll", "GetVersionExA", k_GetVersionExA),
    S("KERNEL32.dll", "GetCommandLineA", k_GetCommandLineA), S("KERNEL32.dll", "GetEnvironmentStrings", k_GetEnvironmentStrings),
    S("KERNEL32.dll", "GetEnvironmentStringsW", k_GetEnvironmentStringsW), S("KERNEL32.dll", "FreeEnvironmentStringsA", k_FreeEnvironmentStringsA),
    S("KERNEL32.dll", "FreeEnvironmentStringsW", k_FreeEnvironmentStringsW), S("KERNEL32.dll", "GetStartupInfoA", k_GetStartupInfoA),
    S("KERNEL32.dll", "GetStdHandle", k_GetStdHandle), S("KERNEL32.dll", "GetFileType", k_GetFileType),
    S("KERNEL32.dll", "SetHandleCount", k_SetHandleCount), S("KERNEL32.dll", "GetModuleFileNameA", k_GetModuleFileNameA),
    S("KERNEL32.dll", "GetModuleHandleA", k_GetModuleHandleA), S("KERNEL32.dll", "LoadLibraryA", k_LoadLibraryA),
    S("KERNEL32.dll", "GetProcAddress", k_GetProcAddress), S("KERNEL32.dll", "HeapCreate", k_HeapCreate),
    S("KERNEL32.dll", "HeapDestroy", k_HeapDestroy), S("KERNEL32.dll", "HeapAlloc", k_HeapAlloc),
    S("KERNEL32.dll", "HeapReAlloc", k_HeapReAlloc), S("KERNEL32.dll", "HeapFree", k_HeapFree),
    S("KERNEL32.dll", "VirtualAlloc", k_VirtualAlloc), S("KERNEL32.dll", "VirtualFree", k_VirtualFree),
    S("KERNEL32.dll", "GlobalAlloc", k_GlobalAlloc), S("KERNEL32.dll", "GlobalFree", k_GlobalFree),
    S("KERNEL32.dll", "GlobalSize", k_GlobalSize), S("KERNEL32.dll", "GetACP", k_GetACP),
    S("KERNEL32.dll", "GetOEMCP", k_GetOEMCP), S("KERNEL32.dll", "GetCPInfo", k_GetCPInfo),
    S("KERNEL32.dll", "MultiByteToWideChar", k_MultiByteToWideChar), S("KERNEL32.dll", "WideCharToMultiByte", k_WideCharToMultiByte),
    S("KERNEL32.dll", "LCMapStringA", k_LCMapStringA), S("KERNEL32.dll", "LCMapStringW", k_LCMapStringW),
    S("KERNEL32.dll", "GetStringTypeA", k_GetStringTypeA), S("KERNEL32.dll", "GetStringTypeW", k_GetStringTypeW),
    S("KERNEL32.dll", "CompareStringA", k_CompareStringA), S("KERNEL32.dll", "CompareStringW", k_CompareStringW),
    S("KERNEL32.dll", "GetLocaleInfoA", k_GetLocaleInfoA), S("KERNEL32.dll", "GetLocaleInfoW", k_GetLocaleInfoW),
    S("KERNEL32.dll", "SetEnvironmentVariableA", k_SetEnvironmentVariableA),
    S("KERNEL32.dll", "TlsAlloc", k_TlsAlloc), S("KERNEL32.dll", "TlsFree", k_TlsFree),
    S("KERNEL32.dll", "TlsGetValue", k_TlsGetValue), S("KERNEL32.dll", "TlsSetValue", k_TlsSetValue),
    S("KERNEL32.dll", "InitializeCriticalSection", k_InitializeCriticalSection), S("KERNEL32.dll", "DeleteCriticalSection", k_DeleteCriticalSection),
    S("KERNEL32.dll", "EnterCriticalSection", k_EnterCriticalSection), S("KERNEL32.dll", "LeaveCriticalSection", k_LeaveCriticalSection),
    S("KERNEL32.dll", "InterlockedExchange", k_InterlockedExchange), S("KERNEL32.dll", "CreateMutexA", k_CreateMutexA),
    S("KERNEL32.dll", "WaitForSingleObject", k_WaitForSingleObject), S("KERNEL32.dll", "ReleaseMutex", k_ReleaseMutex),
    S("KERNEL32.dll", "CloseHandle", k_CloseHandle), S("KERNEL32.dll", "GetCurrentThreadId", k_GetCurrentThreadId),
    S("KERNEL32.dll", "GetCurrentProcessId", k_GetCurrentProcessId), S("KERNEL32.dll", "GetCurrentProcess", k_GetCurrentProcess),
    S("KERNEL32.dll", "GetLastError", k_GetLastError), S("KERNEL32.dll", "SetLastError", k_SetLastError),
    S("KERNEL32.dll", "OutputDebugStringA", k_OutputDebugStringA), S("KERNEL32.dll", "ExitProcess", k_ExitProcess),
    S("KERNEL32.dll", "TerminateProcess", k_TerminateProcess), S("KERNEL32.dll", "RaiseException", k_RaiseException),
    S("KERNEL32.dll", "CreateProcessA", k_CreateProcessA), S("KERNEL32.dll", "CreateToolhelp32Snapshot", k_CreateToolhelp32Snapshot),
    S("KERNEL32.dll", "Module32First", k_Module32First), S("KERNEL32.dll", "Module32Next", k_Module32Next),
    S("KERNEL32.dll", "CreateFileA", k_CreateFileA), S("KERNEL32.dll", "ReadFile", k_ReadFile),
    S("KERNEL32.dll", "WriteFile", k_WriteFile), S("KERNEL32.dll", "SetFilePointer", k_SetFilePointer),
    S("KERNEL32.dll", "SetEndOfFile", k_SetEndOfFile), S("KERNEL32.dll", "FlushFileBuffers", k_FlushFileBuffers),
    S("KERNEL32.dll", "SetStdHandle", k_SetStdHandle),
    S("ADVAPI32.dll", "RegOpenKeyExA", a_RegOpenKeyExA), S("ADVAPI32.dll", "RegQueryValueExA", a_RegQueryValueExA),
    S("ADVAPI32.dll", "RegCloseKey", a_RegCloseKey),
    S("USER32.dll", "wsprintfA", u_wsprintfA), S("USER32.dll", "WindowFromDC", u_WindowFromDC),
    S("USER32.dll", "GetClientRect", u_GetClientRect), S("USER32.dll", "ClientToScreen", u_ClientToScreen),
    S("USER32.dll", "RedrawWindow", u_RedrawWindow), S("USER32.dll", "IntersectRect", u_IntersectRect),
    S("USER32.dll", "FillRect", u_FillRect), S("USER32.dll", "SetWindowsHookExA", u_SetWindowsHookExA),
    S("USER32.dll", "UnhookWindowsHookEx", u_UnhookWindowsHookEx), S("USER32.dll", "CallNextHookEx", u_CallNextHookEx),
    S("GDI32.dll", "GetDeviceCaps", g_GetDeviceCaps), S("GDI32.dll", "GetPixelFormat", g_GetPixelFormat),
    S("GDI32.dll", "DescribePixelFormat", g_DescribePixelFormat), S("GDI32.dll", "GetObjectType", g_GetObjectType),
    S("GDI32.dll", "GdiFlush", g_GdiFlush), S("GDI32.dll", "GetStockObject", g_GetStockObject),
    S("GDI32.dll", "CreateSolidBrush", g_CreateSolidBrush), S("GDI32.dll", "SelectObject", g_SelectObject),
    S("GDI32.dll", "CreateCompatibleDC", g_CreateCompatibleDC), S("GDI32.dll", "GetObjectA", g_GetObjectA),
    S("GDI32.dll", "CreateDIBSection", g_CreateDIBSection), S("GDI32.dll", "CreateRectRgn", g_CreateRectRgn),
    S("GDI32.dll", "CreateRectRgnIndirect", g_CreateRectRgnIndirect), S("GDI32.dll", "CombineRgn", g_CombineRgn),
    S("GDI32.dll", "ExtCreateRegion", g_ExtCreateRegion), S("GDI32.dll", "FillRgn", g_FillRgn),
    S("GDI32.dll", "GetRegionData", g_GetRegionData),
    S("GDI32.dll", "ExtEscape", g_ExtEscape), S("GDI32.dll", "DeleteDC", g_DeleteDC),
    S("GDI32.dll", "DeleteObject", g_DeleteObject), S("GDI32.dll", "GetCurrentObject", g_GetCurrentObject),
    S("GDI32.dll", "CreatePalette", g_CreatePalette), S("GDI32.dll", "GetNearestPaletteIndex", g_GetNearestPaletteIndex),
    S("GDI32.dll", "GetSystemPaletteEntries", g_GetSystemPaletteEntries), S("GDI32.dll", "RealizePalette", g_RealizePalette),
    S("USER32.dll", "GetClassNameA", u_GetClassNameA), S("USER32.dll", "GetWindowTextA", u_GetWindowTextA),
    S("USER32.dll", "IsChild", u_IsChild), S("USER32.dll", "GetDC", u_GetDC), S("USER32.dll", "ReleaseDC", u_ReleaseDC),
    S("KERNEL32.dll", "FreeLibrary", k_FreeLibrary), S("KERNEL32.dll", "lstrcmpiA", k_lstrcmpiA),
    S("KERNEL32.dll", "OpenProcess", k_OpenProcess), S("KERNEL32.dll", "Sleep", k_Sleep),
    S("MSVCRT.dll", "abort", c_abort), S("MSVCRT.dll", "atoi", atoi), S("MSVCRT.dll", "calloc", calloc),
    S("MSVCRT.dll", "ceil", ceil), S("MSVCRT.dll", "floor", floor), S("MSVCRT.dll", "_CIpow", c_CIpow),
    S("MSVCRT.dll", "_ftol", c_ftol), S("MSVCRT.dll", "_except_handler3", c_except_handler3),
    S("MSVCRT.dll", "fprintf", c_fprintf), S("MSVCRT.dll", "sprintf", c_sprintf), S("MSVCRT.dll", "free", free),
    S("MSVCRT.dll", "malloc", malloc), S("MSVCRT.dll", "memmove", memmove), S("MSVCRT.dll", "rand", c_rand),
    S("MSVCRT.dll", "getenv", c_getenv), S("MSVCRT.dll", "_iob", msvcrt_iob),
};

static void *kernel32_by_name(const char *n)
{
    for (size_t i = 0; i < sizeof shims / sizeof shims[0]; i++)
        if (!strcmp(shims[i].dll, "KERNEL32.dll") && !strcmp(shims[i].name, n)) return shims[i].fn;
    return NULL;
}

void *shim_resolve(const char *dll, const char *name, uint16_t ordinal)
{
    (void)ordinal;
    for (size_t i = 0; i < sizeof shims / sizeof shims[0]; i++)
        if (strcasecmp(shims[i].dll, dll) == 0 && strcmp(shims[i].name, name) == 0) return shims[i].fn;
    return ddraw_resolve(dll, name);
}
