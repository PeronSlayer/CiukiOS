/* Host model of the Win32 services tapi32.dll imports: kernel32 objects,
 * threads, waits, COM ports bound to simulated modems, files under a test
 * directory, a USER message queue, advapi32 over the in-memory registry and
 * process creation records. Not a Win32 implementation: just enough to run
 * the production tapi32 sources and the TAPI client fixture on the host.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "../../../../sdk/win32/tapi32/internal.h"
#include "memreg.h"
#include "modem_fixture.h"
#include "win32_fake.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

enum { O_FREE, O_EVENT, O_THREAD, O_COM, O_FILE, O_MUTEX, O_PROCESS };
struct object {
    int type, signaled, manual, named_ref; char name[64];
    struct fake_modem *modem; int com, primary; FILE *fp; DWORD read_timeout;
    pthread_t thread; DWORD (*fn)(void *); void *arg;
    struct object *target;   /* DuplicateHandle: the same kernel object */
};
#define OBJECTS 512
static struct object objects[OBJECTS];
static pthread_mutex_t big = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed_cond = PTHREAD_COND_INITIALIZER;
static struct fake_modem *ports[5];
static int port_open[5];
static struct memreg *registry;
static char directory[512];
static DWORD last_error;
static char launched[512];
static unsigned launches;
static DWORD alive_pid;
static unsigned slow_events;
void fake_slow_events(unsigned ms) { slow_events = ms; }

void fake_setup(struct memreg *r, const char *dir) { registry = r; snprintf(directory, sizeof(directory), "%s", dir); }
void fake_attach_modem(unsigned port, struct fake_modem *m) { if (port >= 1 && port <= 4) ports[port] = m; }
const char *fake_launched(unsigned *count) { if (count) *count = launches; return launched; }
void fake_set_alive(DWORD pid) { alive_pid = pid; }
int fake_port_open(unsigned port) { return port_open[port]; }

static HANDLE to_handle(int i) { return (HANDLE)(uintptr_t)(i + 0x100); }
static struct object *from(HANDLE h)
{
    uintptr_t v = (uintptr_t)h;
    if (v < 0x100 || v >= 0x100 + OBJECTS) return 0;
    struct object *o = &objects[v - 0x100];
    if (o->type && o->target) return o->target->type ? o->target : 0;
    return o->type ? o : 0;
}
static int alloc(int type)
{
    for (int i = 0; i < OBJECTS; i++) if (!objects[i].type) { memset(&objects[i], 0, sizeof(objects[i])); objects[i].type = type; return i; }
    abort();
}
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
void *W32API HeapAlloc(HANDLE h, DWORD f, DWORD n) { (void)h; return f & 8 ? calloc(1, n) : malloc(n); }
BOOL W32API HeapFree(HANDLE h, DWORD f, void *p) { (void)h; (void)f; free(p); return 1; }
void W32API InitializeCriticalSection(TAPI_CS *c)
{
    pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_t *m = malloc(sizeof(*m)); pthread_mutex_init(m, &a); c->LockSemaphore = m;
}
void W32API EnterCriticalSection(TAPI_CS *c) { pthread_mutex_lock(c->LockSemaphore); }
void W32API LeaveCriticalSection(TAPI_CS *c) { pthread_mutex_unlock(c->LockSemaphore); }
void W32API DeleteCriticalSection(TAPI_CS *c) { pthread_mutex_destroy(c->LockSemaphore); free(c->LockSemaphore); }
void W32API Sleep(DWORD ms) { struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L}; nanosleep(&t, 0); }
DWORD W32API GetTickCount(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (DWORD)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static void *thread_main(void *a)
{
    struct object *o = a;
    o->fn(o->arg);
    pthread_mutex_lock(&big); o->signaled = 1; pthread_cond_broadcast(&changed_cond); pthread_mutex_unlock(&big);
    return 0;
}
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *s, DWORD stack, DWORD (W32API *fn)(void *), void *arg, DWORD flags, DWORD *id)
{
    (void)s; (void)stack; (void)flags;
    pthread_mutex_lock(&big);
    int i = alloc(O_THREAD); objects[i].fn = fn; objects[i].arg = arg; objects[i].manual = 1;
    pthread_mutex_unlock(&big);
    if (pthread_create(&objects[i].thread, 0, thread_main, &objects[i])) { objects[i].type = 0; return 0; }
    if (id) *id = (DWORD)i;
    return to_handle(i);
}
static HANDLE named(int type, BOOL manual, BOOL initial, const char *name)
{
    pthread_mutex_lock(&big);
    if (name) for (int i = 0; i < OBJECTS; i++) if (objects[i].type == type && !strcmp(objects[i].name, name)) { pthread_mutex_unlock(&big); return to_handle(i); }
    int i = alloc(type); objects[i].manual = manual; objects[i].signaled = initial;
    if (name) { snprintf(objects[i].name, sizeof(objects[i].name), "%s", name); objects[i].named_ref = 1; }
    pthread_mutex_unlock(&big);
    return to_handle(i);
}
HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *s, BOOL manual, BOOL initial, const char *name) { (void)s; if (slow_events) Sleep(slow_events); return named(O_EVENT, manual, initial, name); }
HANDLE W32API CreateMutexA(SECURITY_ATTRIBUTES *s, BOOL owner, const char *name) { (void)s; return named(O_MUTEX, 0, !owner, name); }
BOOL W32API ReleaseMutex(HANDLE h) { pthread_mutex_lock(&big); struct object *o = from(h); if (o) { o->signaled = 1; pthread_cond_broadcast(&changed_cond); } pthread_mutex_unlock(&big); return o != 0; }
BOOL W32API SetEvent(HANDLE h) { pthread_mutex_lock(&big); struct object *o = from(h); if (o) { o->signaled = 1; pthread_cond_broadcast(&changed_cond); } pthread_mutex_unlock(&big); return o != 0; }
BOOL W32API ResetEvent(HANDLE h) { pthread_mutex_lock(&big); struct object *o = from(h); if (o) o->signaled = 0; pthread_mutex_unlock(&big); return o != 0; }
static DWORD wait_any(DWORD n, const HANDLE *h, DWORD ms)
{
    struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
    if (ms != 0xffffffffu) { until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000L; if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; } }
    pthread_mutex_lock(&big);
    for (;;) {
        for (DWORD i = 0; i < n; i++) {
            struct object *o = from(h[i]);
            if (!o) { pthread_mutex_unlock(&big); return 0xffffffffu; }
            if (o->signaled) { if (!o->manual) o->signaled = 0; pthread_mutex_unlock(&big); return i; }
        }
        if (!ms) break;
        int r = ms == 0xffffffffu ? pthread_cond_wait(&changed_cond, &big) : pthread_cond_timedwait(&changed_cond, &big, &until);
        if (r == ETIMEDOUT) break;
    }
    pthread_mutex_unlock(&big);
    return 258;   /* WAIT_TIMEOUT */
}
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms) { return wait_any(1, &h, ms); }
DWORD W32API WaitForMultipleObjectsEx(DWORD n, const HANDLE *h, BOOL all, DWORD ms, BOOL alert) { (void)all; (void)alert; return wait_any(n, h, ms); }
BOOL W32API CloseHandle(HANDLE h)
{
    pthread_mutex_lock(&big);
    uintptr_t slot = (uintptr_t)h - 0x100;
    if (slot < OBJECTS && objects[slot].type && objects[slot].target) { objects[slot].type = 0; objects[slot].target = 0; pthread_mutex_unlock(&big); return 1; }
    struct object *o = from(h);
    if (!o) { pthread_mutex_unlock(&big); return 0; }
    if (o->named_ref) { pthread_mutex_unlock(&big); return 1; }
    pthread_t t = o->thread; int type = o->type;
    if (type == O_COM && o->primary) port_open[o->com] = 0;
    if (type == O_FILE && o->fp && o->primary) fclose(o->fp);
    o->type = 0;
    pthread_mutex_unlock(&big);
    if (type == O_THREAD) { if (pthread_equal(t, pthread_self())) pthread_detach(t); else pthread_join(t, 0); }
    return 1;
}
static void host_path(const char *in, char *out, size_t cap)
{
    const char *rest = in;
    if (!strncasecmp(in, "C:\\WINDOWS\\", 11)) rest = in + 11;
    snprintf(out, cap, "%s/%s", directory, rest);
    for (char *p = out + strlen(directory) + 1; *p; p++) if (*p == '\\') *p = '/';
}
HANDLE W32API CreateFileA(const char *name, DWORD access, DWORD share, SECURITY_ATTRIBUTES *s, DWORD disposition, DWORD flags, HANDLE t)
{
    (void)access; (void)share; (void)s; (void)flags; (void)t;
    const char *n = name;
    if (!strncmp(n, "\\\\.\\", 4)) n += 4;
    if (!strncasecmp(n, "COM", 3) && n[3] >= '1' && n[3] <= '4' && !n[4]) {
        unsigned p = (unsigned)(n[3] - '0');
        pthread_mutex_lock(&big);
        if (!ports[p] || port_open[p]) { pthread_mutex_unlock(&big); last_error = ports[p] ? 32 : 2; return (HANDLE)(intptr_t)-1; }
        int i = alloc(O_COM); objects[i].modem = ports[p]; objects[i].com = (int)p; objects[i].primary = 1; port_open[p] = 1;
        pthread_mutex_unlock(&big);
        return to_handle(i);
    }
    char path[1024]; host_path(name, path, sizeof(path));
    FILE *fp = disposition == 2 ? fopen(path, "w+b") : fopen(path, "r+b");
    if (!fp && disposition == 4) fp = fopen(path, "w+b");
    if (!fp) { last_error = 2; return (HANDLE)(intptr_t)-1; }
    pthread_mutex_lock(&big); int i = alloc(O_FILE); objects[i].fp = fp; objects[i].primary = 1; pthread_mutex_unlock(&big);
    return to_handle(i);
}
BOOL W32API ReadFile(HANDLE h, void *buf, DWORD n, DWORD *done, OVERLAPPED *o)
{
    (void)o;
    struct object *x = from(h);
    if (!x) return 0;
    if (x->type == O_COM) { *done = (DWORD)fm_read(x->modem, buf, n, x->read_timeout); return 1; }
    *done = (DWORD)fread(buf, 1, n, x->fp); return !ferror(x->fp);
}
BOOL W32API WriteFile(HANDLE h, const void *buf, DWORD n, DWORD *done, OVERLAPPED *o)
{
    (void)o;
    struct object *x = from(h);
    if (!x) return 0;
    if (x->type == O_COM) { fm_write(x->modem, buf, n); *done = n; return 1; }
    *done = (DWORD)fwrite(buf, 1, n, x->fp); fflush(x->fp); return *done == n;
}
DWORD W32API SetFilePointer(HANDLE h, LONG d, LONG *high, DWORD m) { (void)high; struct object *x = from(h); if (!x || x->type != O_FILE) return 0xffffffffu; fseek(x->fp, d, m == 2 ? SEEK_END : m == 1 ? SEEK_CUR : SEEK_SET); return (DWORD)ftell(x->fp); }
DWORD W32API GetFileSize(HANDLE h, DWORD *high) { if (high) *high = 0; struct object *x = from(h); if (!x || x->type != O_FILE) return 0xffffffffu; long c = ftell(x->fp); fseek(x->fp, 0, SEEK_END); long e = ftell(x->fp); fseek(x->fp, c, SEEK_SET); return (DWORD)e; }
BOOL W32API SetCommState(HANDLE h, const void *d) { (void)d; struct object *x = from(h); return x && x->type == O_COM; }
BOOL W32API SetCommTimeouts(HANDLE h, const void *t) { struct object *x = from(h); if (!x || x->type != O_COM) return 0; const uint8_t *b = t; x->read_timeout = (DWORD)b[8] | (DWORD)b[9] << 8 | (DWORD)b[10] << 16 | (DWORD)b[11] << 24; return 1; }
BOOL W32API EscapeCommFunction(HANDLE h, DWORD f) { struct object *x = from(h); if (!x || x->type != O_COM) return 0; if (f == 5 || f == 6) fm_dtr(x->modem, f == 5); return 1; }
BOOL W32API GetCommModemStatus(HANDLE h, DWORD *s) { struct object *x = from(h); if (!x || x->type != O_COM) return 0; *s = fm_online(x->modem) ? 0xb0u : 0x30u; return 1; }
HANDLE W32API GetCurrentProcess(void) { return (HANDLE)(intptr_t)-1; }
DWORD W32API GetCurrentProcessId(void) { return 1000; }
BOOL W32API DuplicateHandle(HANDLE sp, HANDLE h, HANDLE tp, HANDLE *out, DWORD access, BOOL inherit, DWORD options)
{
    (void)sp; (void)tp; (void)access; (void)inherit; (void)options;
    pthread_mutex_lock(&big);
    struct object *x = from(h);
    if (!x) { pthread_mutex_unlock(&big); return 0; }
    int i = alloc(x->type);
    objects[i].target = x;
    pthread_mutex_unlock(&big);
    *out = to_handle(i);
    return 1;
}
void W32API GetLocalTime(SYSTEMTIME *t) { memset(t, 0, sizeof(*t)); t->year = 2026; t->month = 11; t->day = 7; t->hour = 12; }
DWORD W32API GetWindowsDirectoryA(char *out, DWORD cap) { snprintf(out, cap, "C:\\WINDOWS"); return 10; }
BOOL W32API CreateProcessA(const char *app, char *cmd, SECURITY_ATTRIBUTES *a, SECURITY_ATTRIBUTES *b, BOOL inherit, DWORD flags, void *env, const char *dir,
                           TAPI_STARTUPINFO *si, TAPI_PROCESS_INFORMATION *pi)
{
    (void)cmd; (void)a; (void)b; (void)inherit; (void)flags; (void)env; (void)dir; (void)si;
    snprintf(launched, sizeof(launched), "%s", app ? app : cmd); launches++;
    pi->hProcess = CreateEventA(0, 1, 0, 0); pi->hThread = CreateEventA(0, 1, 0, 0); pi->dwProcessId = 2000;
    return 1;
}
HANDLE W32API OpenProcess(DWORD access, BOOL inherit, DWORD pid)
{
    (void)access; (void)inherit;
    if (!pid || pid != alive_pid) return 0;
    pthread_mutex_lock(&big); int i = alloc(O_PROCESS); pthread_mutex_unlock(&big);
    return to_handle(i);
}
BOOL W32API GetExitCodeProcess(HANDLE h, DWORD *code) { if (!from(h)) return 0; *code = 259; return 1; }
HANDLE W32API GetModuleHandleA(const char *n) { (void)n; return (HANDLE)1; }
DWORD W32API GetUserDefaultLCID(void) { return 0x0409; }
int W32API MultiByteToWideChar(DWORD cp, DWORD f, const char *s, int n, WCHAR *w, int cap)
{
    (void)cp; (void)f;
    int len = n < 0 ? (int)strlen(s) + 1 : n;
    if (!cap) return len;
    if (len > cap) return 0;
    for (int i = 0; i < len; i++) w[i] = (unsigned char)s[i];
    return len;
}
int W32API WideCharToMultiByte(DWORD cp, DWORD f, const WCHAR *w, int n, char *s, int cap, const char *d, BOOL *u)
{
    (void)cp; (void)f; (void)d; (void)u;
    int len = 0;
    if (n < 0) { while (w[len]) len++; len++; } else len = n;
    if (!cap) return len;
    if (len > cap) return 0;
    for (int i = 0; i < len; i++) s[i] = w[i] < 256 ? (char)w[i] : '?';
    return len;
}

/* ---- USER ---- */
struct window { int used; WNDPROC proc; };
static struct window windows[64];
static struct { char name[64]; WNDPROC proc; } classes[16];
struct posted { HWND w; UINT m; WPARAM wp; LPARAM lp; };
static struct posted queue[4096]; static unsigned q_head, q_tail;
ATOM W32API RegisterClassA(const WNDCLASSA *c)
{
    for (int i = 0; i < 16; i++) if (!classes[i].name[0]) { snprintf(classes[i].name, sizeof(classes[i].name), "%s", c->lpszClassName); classes[i].proc = c->lpfnWndProc; return (ATOM)(i + 1); }
    return 0;
}
HWND W32API CreateWindowExA(DWORD ex, const char *klass, const char *title, DWORD style, int x, int y, int w, int h, HWND parent, HMENU menu, HANDLE inst, void *param)
{
    (void)ex; (void)title; (void)style; (void)x; (void)y; (void)w; (void)h; (void)parent; (void)menu; (void)inst; (void)param;
    for (int c = 0; c < 16; c++) if (!strcmp(classes[c].name, klass))
        for (int i = 1; i < 64; i++) if (!windows[i].used) { windows[i].used = 1; windows[i].proc = classes[c].proc; return (HWND)(uintptr_t)(0x9000 + i); }
    return 0;
}
BOOL W32API DestroyWindow(HWND w) { uintptr_t i = (uintptr_t)w - 0x9000; if (i < 64) windows[i].used = 0; return 1; }
LRESULT W32API DefWindowProcA(HWND w, UINT m, WPARAM wp, LPARAM lp) { (void)w; (void)m; (void)wp; (void)lp; return 0; }
BOOL W32API PostMessageA(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    pthread_mutex_lock(&big);
    queue[q_tail++ % 4096] = (struct posted){w, m, wp, lp};
    pthread_cond_broadcast(&changed_cond);
    pthread_mutex_unlock(&big);
    return 1;
}
/* Dispatch posted messages for up to MS milliseconds (the app's loop). */
unsigned fake_pump(unsigned ms)
{
    unsigned n = 0; DWORD start = GetTickCount();
    for (;;) {
        pthread_mutex_lock(&big);
        int have = q_head != q_tail;
        struct posted p = have ? queue[q_head++ % 4096] : (struct posted){0};
        if (!have) {
            struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_nsec += 20000000L; if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&changed_cond, &big, &t);
        }
        pthread_mutex_unlock(&big);
        if (have) {
            uintptr_t i = (uintptr_t)p.w - 0x9000;
            if (i < 64 && windows[i].used && windows[i].proc) windows[i].proc(p.w, p.m, p.wp, p.lp);
            n++;
        } else if (GetTickCount() - start >= ms) return n;
    }
}
LRESULT W32API SendMessageA(HWND w, UINT m, WPARAM wp, LPARAM lp) { (void)w; (void)m; (void)wp; (void)lp; return 0; }
/* Modal dialogs end at once as cancelled (-1: never created); the counts let
 * tests see which top-level windows a Control Panel entry opened. */
static unsigned dialog_boxes, property_sheets;
void fake_ui_counts(unsigned *dialogs, unsigned *sheets) { *dialogs = dialog_boxes; *sheets = property_sheets; }
intptr_t W32API DialogBoxIndirectParamA(HANDLE i, const DLGTEMPLATE *t, HWND o, DLGPROC p, LPARAM l) { (void)i; (void)t; (void)o; (void)p; (void)l; dialog_boxes++; return -1; }
intptr_t W32API PropertySheetA(const PROPSHEETHEADERA *h) { (void)h; property_sheets++; return -1; }
BOOL W32API EndDialog(HWND w, intptr_t r) { (void)w; (void)r; return 1; }
HWND W32API GetDlgItem(HWND w, int id) { (void)w; (void)id; return 0; }
BOOL W32API SetDlgItemTextA(HWND w, int id, const char *s) { (void)w; (void)id; (void)s; return 1; }
UINT W32API GetDlgItemTextA(HWND w, int id, char *s, int n) { (void)w; (void)id; if (n) s[0] = 0; return 0; }
LRESULT W32API SendDlgItemMessageA(HWND w, int id, UINT m, WPARAM wp, LPARAM lp) { (void)w; (void)id; (void)m; (void)wp; (void)lp; return 0; }
BOOL W32API CheckDlgButton(HWND w, int id, UINT c) { (void)w; (void)id; (void)c; return 1; }
UINT W32API IsDlgButtonChecked(HWND w, int id) { (void)w; (void)id; return 0; }
BOOL W32API EnableWindow(HWND w, BOOL e) { (void)w; (void)e; return 1; }
int W32API MessageBoxA(HWND w, const char *t, const char *c, UINT f) { (void)w; (void)t; (void)c; (void)f; return IDOK; }
BOOL W32API SetPropA(HWND w, const char *n, HANDLE d) { (void)w; (void)n; (void)d; return 1; }
HANDLE W32API GetPropA(HWND w, const char *n) { (void)w; (void)n; return 0; }
HANDLE W32API RemovePropA(HWND w, const char *n) { (void)w; (void)n; return 0; }
LONG W32API SetWindowLongA(HWND w, int i, LONG v) { (void)w; (void)i; (void)v; return 0; }
HWND W32API GetParent(HWND w) { (void)w; return 0; }
HICON W32API LoadIconA(HANDLE i, const char *n) { (void)i; (void)n; return (HICON)1; }

/* ---- advapi32 over memreg ---- */
struct hkey { int root; char path[512]; };
static int root_of(HKEY k, char *path, size_t cap)
{
    uintptr_t v = (uintptr_t)k;
    if (v == 0x80000001u) { path[0] = 0; return TC_HKCU; }
    if (v == 0x80000002u) { path[0] = 0; return TC_HKLM; }
    struct hkey *h = k; snprintf(path, cap, "%s", h->path); return h->root;
}
static void join(char *out, size_t cap, const char *a, const char *b)
{ if (!a[0]) snprintf(out, cap, "%s", b ? b : ""); else if (!b || !b[0]) snprintf(out, cap, "%s", a); else snprintf(out, cap, "%s\\%s", a, b); }
LONG W32API RegCreateKeyExA(HKEY k, const char *sub, DWORD r, char *c, DWORD o, DWORD a, SECURITY_ATTRIBUTES *s, HKEY *out, DWORD *disp)
{
    (void)r; (void)c; (void)o; (void)a; (void)s;
    char base[512]; int root = root_of(k, base, sizeof(base));
    struct hkey *h = calloc(1, sizeof(*h)); h->root = root; join(h->path, sizeof(h->path), base, sub);
    if (disp) *disp = memreg_key_exists(registry, root, h->path) ? 2 : 1;
    memreg_create_key(registry, root, h->path);
    *out = h; return 0;
}
LONG W32API RegOpenKeyExA(HKEY k, const char *sub, DWORD o, DWORD a, HKEY *out)
{
    (void)o; (void)a;
    char base[512]; int root = root_of(k, base, sizeof(base));
    struct hkey *h = calloc(1, sizeof(*h)); h->root = root; join(h->path, sizeof(h->path), base, sub);
    if (!memreg_key_exists(registry, root, h->path)) { free(h); return 2; }
    *out = h; return 0;
}
LONG W32API RegCloseKey(HKEY k) { uintptr_t v = (uintptr_t)k; if (v != 0x80000001u && v != 0x80000002u) free(k); return 0; }
LONG W32API RegQueryValueExA(HKEY k, const char *name, DWORD *r, DWORD *type, uint8_t *data, DWORD *size)
{
    (void)r;
    char path[512]; int root = root_of(k, path, sizeof(path));
    static __thread uint8_t buf[65536];
    uint32_t t = 0, n = sizeof(buf);
    if (memreg_get(registry, root, path, name ? name : "", &t, buf, &n)) return 2;
    if (t == TC_REG_SZ) buf[n++] = 0;   /* Windows lengths include the terminator */
    if (type) *type = t;
    if (data && *size < n) { *size = n; return 234; }
    if (data) memcpy(data, buf, n);
    *size = n; return 0;
}
LONG W32API RegSetValueExA(HKEY k, const char *name, DWORD r, DWORD type, const uint8_t *data, DWORD size)
{
    (void)r;
    char path[512]; int root = root_of(k, path, sizeof(path));
    return memreg_set(registry, root, path, name ? name : "", type, data, size) ? 5 : 0;
}
LONG W32API RegEnumKeyExA(HKEY k, DWORD i, char *name, DWORD *n, DWORD *r, char *c, DWORD *cn, FILETIME *t)
{
    (void)r; (void)c; (void)cn; (void)t;
    char path[512]; int root = root_of(k, path, sizeof(path));
    if (memreg_enum_keys(registry, root, path, i, name, *n)) return 259;
    *n = (DWORD)strlen(name); return 0;
}
LONG W32API RegEnumValueA(HKEY k, DWORD i, char *name, DWORD *n, DWORD *r, DWORD *type, uint8_t *data, DWORD *size)
{
    (void)r;
    char path[512]; int root = root_of(k, path, sizeof(path));
    uint32_t t = 0, s = size ? *size : 0;
    int e = memreg_enum_values(registry, root, path, i, name, *n, &t, data, &s);
    if (e == 1) return 259;
    if (e) return 234;
    *n = (DWORD)strlen(name); if (type) *type = t; if (size) *size = s; return 0;
}
LONG W32API RegDeleteKeyA(HKEY k, const char *sub)
{
    char base[512], path[512]; int root = root_of(k, base, sizeof(base)); join(path, sizeof(path), base, sub);
    return memreg_delete_tree(registry, root, path) ? 2 : 0;
}
LONG W32API RegDeleteValueA(HKEY k, const char *name)
{
    char path[512]; int root = root_of(k, path, sizeof(path));
    return memreg_delete_value(registry, root, path, name) ? 2 : 0;
}
