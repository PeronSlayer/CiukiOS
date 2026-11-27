/* Host Win32 model for the wab32.dll tests: the kernel32 and advapi32 calls
 * the DLL makes, over POSIX files below WAB_TEST_DIR ("C:\x" is
 * $WAB_TEST_DIR/c/x). SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <stdint.h>
/* The Win32 types of sdk/win32/include/w32 for W32_HOST_MODEL (no stdcall);
 * the CiukiOS ABI header those include clashes with the host's POSIX headers. */
#define W32API
typedef void *HANDLE; typedef int32_t BOOL; typedef uint32_t DWORD; typedef int32_t LONG; typedef uint16_t WCHAR;
typedef struct { DWORD low, high; } FILETIME;
typedef struct { DWORD length; void *descriptor; BOOL inherit; } SECURITY_ATTRIBUTES;
typedef struct { uintptr_t internal, internal_high; DWORD offset, offset_high; HANDLE event; } OVERLAPPED;
typedef struct { DWORD attributes; FILETIME creation, access, write; DWORD size_high, size_low, reserved[2]; char name[260], alternate[14]; } WIN32_FIND_DATAA;

static __thread DWORD last_error;
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
static DWORD win_error(int e) { return e == ENOENT ? 2 : e == ENOTDIR ? 3 : e == EEXIST ? 183 : e == EACCES || e == EPERM ? 5 : e == ENOTEMPTY ? 145 : 31; }
static int host_path(const char *p, char *out, size_t cap)
{
    const char *root = getenv("WAB_TEST_DIR");
    if (!root || !p || !((p[0] | 32) == 'c' && p[1] == ':')) { last_error = 3; return -1; }
    int n = snprintf(out, cap, "%s/c%s", root, p + 2);
    if (n < 0 || (size_t)n >= cap) { last_error = 206; return -1; }
    for (char *q = out + strlen(root); *q; q++) if (*q == '\\') *q = '/';
    return 0;
}
#define FD_HANDLE(fd) ((HANDLE)(intptr_t)((fd) + 0x100))
#define HANDLE_FD(h) ((int)((intptr_t)(h) - 0x100))
#define PROCESS_HANDLE ((HANDLE)(intptr_t)1)
HANDLE W32API CreateFileA(const char *p, DWORD access, DWORD share, SECURITY_ATTRIBUTES *sa, DWORD disposition, DWORD flags, HANDLE tpl)
{
    (void)share; (void)sa; (void)flags; (void)tpl;
    char path[1024];
    if (host_path(p, path, sizeof(path))) return (HANDLE)(intptr_t)-1;
    int mode = (access & 0x40000000u) ? ((access & 0x80000000u) ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (disposition == 1) mode |= O_CREAT | O_EXCL;
    else if (disposition == 2) mode |= O_CREAT | O_TRUNC;
    else if (disposition == 4) mode |= O_CREAT;
    int fd = open(path, mode | O_CLOEXEC, 0600);
    if (fd < 0) { last_error = win_error(errno); return (HANDLE)(intptr_t)-1; }
    return FD_HANDLE(fd);
}
BOOL W32API CloseHandle(HANDLE h)
{
    if (h == PROCESS_HANDLE) return 1;
    return !close(HANDLE_FD(h));
}
BOOL W32API ReadFile(HANDLE h, void *buffer, DWORD n, DWORD *done, OVERLAPPED *o)
{
    (void)o;
    ssize_t r = read(HANDLE_FD(h), buffer, n);
    if (r < 0) { last_error = win_error(errno); return 0; }
    *done = (DWORD)r;
    return 1;
}
BOOL W32API WriteFile(HANDLE h, const void *buffer, DWORD n, DWORD *done, OVERLAPPED *o)
{
    (void)o;
    if (getenv("WAB_TEST_DISK_FULL")) { last_error = 112; return 0; }
    ssize_t r = write(HANDLE_FD(h), buffer, n);
    if (r < 0) { last_error = win_error(errno); return 0; }
    *done = (DWORD)r;
    return 1;
}
BOOL W32API FlushFileBuffers(HANDLE h) { return !fsync(HANDLE_FD(h)); }
DWORD W32API GetFileSize(HANDLE h, DWORD *high)
{
    struct stat st;
    if (fstat(HANDLE_FD(h), &st)) return 0xffffffffu;
    if (high) *high = 0;
    return (DWORD)st.st_size;
}
BOOL W32API DeleteFileA(const char *p)
{
    char path[1024];
    if (host_path(p, path, sizeof(path))) return 0;
    if (unlink(path)) { last_error = win_error(errno); return 0; }
    return 1;
}
BOOL W32API CreateDirectoryA(const char *p, SECURITY_ATTRIBUTES *sa)
{
    (void)sa;
    char path[1024];
    if (host_path(p, path, sizeof(path))) return 0;
    if (mkdir(path, 0700)) { last_error = win_error(errno); return 0; }
    return 1;
}
BOOL W32API RemoveDirectoryA(const char *p)
{
    char path[1024];
    if (host_path(p, path, sizeof(path))) return 0;
    if (rmdir(path)) { last_error = win_error(errno); return 0; }
    return 1;
}
DWORD W32API GetFileAttributesA(const char *p)
{
    char path[1024]; struct stat st;
    if (host_path(p, path, sizeof(path))) return 0xffffffffu;
    if (stat(path, &st)) { last_error = win_error(errno); return 0xffffffffu; }
    return S_ISDIR(st.st_mode) ? 0x10 : 0x80;
}
/* Windows 98 MoveFile: fails when the target exists (sdk/win32/kernel32/files.c). */
BOOL W32API MoveFileA(const char *from, const char *to)
{
    char a[1024], b[1024];
    if (host_path(from, a, sizeof(a)) || host_path(to, b, sizeof(b))) return 0;
    struct stat st;
    if (!stat(b, &st)) { last_error = 183; return 0; }
    if (rename(a, b)) { last_error = win_error(errno); return 0; }
    return 1;
}
struct finder { DIR *d; char prefix[256]; };
static int next_match(struct finder *f, WIN32_FIND_DATAA *out)
{
    struct dirent *e;
    while ((e = readdir(f->d))) {
        if (strncmp(e->d_name, f->prefix, strlen(f->prefix))) continue;
        memset(out, 0, sizeof(*out));
        snprintf(out->name, sizeof(out->name), "%s", e->d_name);
        return 1;
    }
    return 0;
}
HANDLE W32API FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *out)
{
    char path[1024];
    if (host_path(pattern, path, sizeof(path))) return (HANDLE)(intptr_t)-1;
    char *slash = strrchr(path, '/'), *star = strchr(slash ? slash : path, '*');
    if (!slash || !star || star[1]) { last_error = 87; return (HANDLE)(intptr_t)-1; }
    struct finder *f = calloc(1, sizeof(*f));
    *slash = 0; *star = 0;
    snprintf(f->prefix, sizeof(f->prefix), "%s", slash + 1);
    if (!(f->d = opendir(path)) || !next_match(f, out)) { if (f->d) closedir(f->d); free(f); last_error = 2; return (HANDLE)(intptr_t)-1; }
    return f;
}
BOOL W32API FindNextFileA(HANDLE h, WIN32_FIND_DATAA *out) { if (next_match(h, out)) return 1; last_error = 18; return 0; }
BOOL W32API FindClose(HANDLE h) { struct finder *f = h; closedir(f->d); free(f); return 1; }
DWORD W32API GetCurrentProcessId(void) { return (DWORD)getpid(); }
DWORD W32API GetTickCount(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (DWORD)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
void W32API Sleep(DWORD ms) { struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000}; nanosleep(&t, 0); }
HANDLE W32API OpenProcess(DWORD access, BOOL inherit, DWORD pid)
{
    (void)access; (void)inherit;
    if (!kill((pid_t)pid, 0) || errno == EPERM) return PROCESS_HANDLE;
    last_error = 87;
    return 0;
}
HANDLE W32API GetProcessHeap(void) { return (HANDLE)(intptr_t)2; }
void *W32API HeapAlloc(HANDLE heap, DWORD flags, DWORD n) { (void)heap; return flags & 8 ? calloc(1, n) : malloc(n); }
BOOL W32API HeapFree(HANDLE heap, DWORD flags, void *p) { (void)heap; (void)flags; free(p); return 1; }
/* CP_ACP is Windows-1252 on the trial images; the model uses its Latin-1 subset. */
int W32API MultiByteToWideChar(DWORD cp, DWORD flags, const char *s, int n, WCHAR *w, int cap)
{
    (void)cp; (void)flags;
    int count = n < 0 ? (int)strlen(s) + 1 : n;
    if (!cap) return count;
    if (cap < count) { last_error = 122; return 0; }
    for (int i = 0; i < count; i++) w[i] = (unsigned char)s[i];
    return count;
}
int W32API WideCharToMultiByte(DWORD cp, DWORD flags, const WCHAR *w, int n, char *s, int cap, const char *def, BOOL *used)
{
    (void)cp; (void)flags; (void)def;
    int count = 0;
    if (n < 0) { while (w[count]) count++; count++; } else count = n;
    if (used) *used = 0;
    if (!cap) return count;
    if (cap < count) { last_error = 122; return 0; }
    for (int i = 0; i < count; i++) s[i] = w[i] < 256 ? (char)w[i] : '?';
    return count;
}
DWORD W32API GetEnvironmentVariableA(const char *name, char *out, DWORD cap)
{
    const char *v = strcmp(name, "USERPROFILE") ? 0 : getenv("WAB_TEST_PROFILE");
    if (!v) { last_error = 203; return 0; }
    size_t n = strlen(v);
    if (n + 1 > cap) return (DWORD)n + 1;
    memcpy(out, v, n + 1);
    return (DWORD)n;
}
/* fx-gap61 round 4: a small registry the tests fill (fake_reg_set): values by full key path
 * ("HKLM\\Software\\..."); keys exist when a value lies at or below them. */
struct fake_reg_value { char key[256], name[128]; DWORD type, size; uint8_t data[256]; };
static struct fake_reg_value reg_values[32]; static unsigned reg_count;
static char reg_open[16][256];
void fake_reg_set(const char *key, const char *name, DWORD type, const void *data, DWORD size)
{
    if (reg_count >= 32 || size > 256) abort();
    struct fake_reg_value *v = &reg_values[reg_count++];
    snprintf(v->key, sizeof(v->key), "%s", key); snprintf(v->name, sizeof(v->name), "%s", name);
    v->type = type; v->size = size; memcpy(v->data, data, size);
}
static int reg_under(const char *key, const char *path) { size_t n = strlen(path); return !strncasecmp(key, path, n) && (!key[n] || key[n] == '\\'); }
LONG W32API RegOpenKeyExA(DWORD key, const char *path, DWORD options, DWORD access, DWORD *out)
{
    (void)options; (void)access;
    char full[256];
    const char *base = key == 0x80000002u ? "HKLM" : key == 0x80000001u ? "HKCU" : key >= 1 && key <= 16 && reg_open[key - 1][0] ? reg_open[key - 1] : 0;
    if (!base || !out) return 6;
    snprintf(full, sizeof(full), path && *path ? "%s\\%s" : "%s", base, path);
    int found = 0;
    for (unsigned i = 0; i < reg_count && !found; i++) found = reg_under(reg_values[i].key, full);
    if (!found) return 2;
    for (DWORD h = 0; h < 16; h++) if (!reg_open[h][0]) { snprintf(reg_open[h], sizeof(reg_open[h]), "%s", full); *out = h + 1; return 0; }
    return 8;
}
LONG W32API RegCloseKey(DWORD key) { if (key >= 1 && key <= 16) reg_open[key - 1][0] = 0; return 0; }
LONG W32API RegEnumKeyExA(DWORD key, DWORD index, char *name, DWORD *len, DWORD *reserved, char *klass, DWORD *klass_len, void *time)
{
    (void)reserved; (void)klass; (void)klass_len; (void)time;
    if (key < 1 || key > 16 || !reg_open[key - 1][0]) return 6;
    const char *path = reg_open[key - 1]; size_t n = strlen(path);
    char seen[32][128]; unsigned k = 0;
    for (unsigned i = 0; i < reg_count; i++) {
        const char *v = reg_values[i].key;
        if (!reg_under(v, path) || !v[n]) continue;
        char child[128]; size_t c = 0; for (const char *p = v + n + 1; *p && *p != '\\' && c + 1 < sizeof(child); p++) child[c++] = *p; child[c] = 0;
        int dup = 0; for (unsigned j = 0; j < k; j++) dup |= !strcasecmp(seen[j], child);
        if (!dup) snprintf(seen[k++], 128, "%s", child);
    }
    if (index >= k) return 259;
    if (strlen(seen[index]) + 1 > *len) return 234;
    strcpy(name, seen[index]); *len = (DWORD)strlen(name);
    return 0;
}
LONG W32API RegEnumValueA(DWORD key, DWORD index, char *name, DWORD *len, DWORD *reserved, DWORD *type, void *data, DWORD *size)
{
    (void)reserved;
    if (key < 1 || key > 16 || !reg_open[key - 1][0]) return 6;
    DWORD k = 0;
    for (unsigned i = 0; i < reg_count; i++) {
        struct fake_reg_value *v = &reg_values[i];
        if (strcasecmp(v->key, reg_open[key - 1]) || k++ != index) continue;
        if (strlen(v->name) + 1 > *len || v->size > *size) return 234;
        strcpy(name, v->name); *len = (DWORD)strlen(name); *type = v->type; memcpy(data, v->data, v->size); *size = v->size;
        return 0;
    }
    return 259;
}
LONG W32API RegQueryValueExA(DWORD key, const char *name, void *reserved, DWORD *type, void *data, DWORD *n)
{
    (void)reserved;
    if (key < 1 || key > 16 || !reg_open[key - 1][0]) return 2;
    for (unsigned i = 0; i < reg_count; i++) {
        struct fake_reg_value *v = &reg_values[i];
        if (strcasecmp(v->key, reg_open[key - 1]) || strcasecmp(v->name, name ? name : "")) continue;
        if (type) *type = v->type;
        if (data && n && v->size > *n) return 234;
        if (data) memcpy(data, v->data, v->size);
        if (n) *n = v->size;
        return 0;
    }
    return 2;
}

/* Test controls: a native-style profile lock held by pid, released later. */
static char held_lock[1024];
int fake_lock_hold(const char *book, long pid)
{
    char owner[1100];
    snprintf(held_lock, sizeof(held_lock), "%s/.profile-lock", book);
    if (mkdir(held_lock, 0700)) return -1;
    snprintf(owner, sizeof(owner), "%s/owner-%ld-native", held_lock, pid);
    FILE *f = fopen(owner, "w");
    if (!f) return -1;
    fprintf(f, "%ld\n", pid);
    return fclose(f);
}
static void *release_later(void *ms)
{
    usleep((useconds_t)(uintptr_t)ms * 1000);
    DIR *d = opendir(held_lock);
    struct dirent *e;
    char path[1400];
    while (d && (e = readdir(d))) if (!strncmp(e->d_name, "owner-", 6)) { snprintf(path, sizeof(path), "%s/%s", held_lock, e->d_name); unlink(path); }
    if (d) closedir(d);
    rmdir(held_lock);
    return 0;
}
static pthread_t releaser;
void fake_lock_release_after(unsigned ms) { pthread_create(&releaser, 0, release_later, (void *)(uintptr_t)ms); }
void fake_lock_join(void) { pthread_join(releaser, 0); }
int fake_lock_exists(const char *book)
{
    char path[1100]; struct stat st;
    snprintf(path, sizeof(path), "%s/.profile-lock", book);
    return !stat(path, &st);
}
long fake_pid(void) { return (long)getpid(); }

/* ---- fx-gap61 round 3: USER dialogs, the comctl32 property sheet and the
 * comdlg32 Open dialog as the Address Book dialogs (sdk/win32/wab32/dialogs.c)
 * call them. Each dialog is built from its in-memory DLGTEMPLATE (controls,
 * ids, captions), its procedure gets WM_INITDIALOG, then the test's script
 * acts as the user (types, selects, clicks) and the result is what the
 * procedure passed to EndDialog; a property sheet sends PSN_APPLY to every
 * page when the script presses OK. */
typedef intptr_t (*FAKE_DLGPROC)(void *, unsigned, uintptr_t, intptr_t);
struct fake_item { char *text; uintptr_t data; };
struct fake_control { unsigned id, klass; int enabled, readonly; char text[1024]; struct fake_item *items; int count, cursel; void *dialog; int position, range; };
struct fake_dialog { char caption[256]; FAKE_DLGPROC proc; struct fake_control control[96]; unsigned controls; const char *prop_name; void *prop; int ended; intptr_t result; };
int (*fake_ui_script)(void *dialog, const char *caption);
char fake_ui_open_path[260];
static unsigned rd16(const uint8_t *p) { return (unsigned)p[0] | (unsigned)p[1] << 8; }
static size_t wide_text(const uint8_t *p, char *out, size_t cap)
{
    size_t i = 0, o = 0;
    for (;; i += 2) { unsigned c = rd16(p + i); if (!c) break; if (o + 1 < cap) out[o++] = (char)c; }
    out[o] = 0; return i + 2;
}
static struct fake_dialog *fake_build(const void *template_bytes, FAKE_DLGPROC proc)
{
    const uint8_t *t = template_bytes;
    struct fake_dialog *d = calloc(1, sizeof(*d));
    if (!d) abort();
    d->proc = proc;
    unsigned count = rd16(t + 8);
    size_t at = 22 + wide_text(t + 22, d->caption, sizeof(d->caption));
    for (unsigned i = 0; i < count && d->controls < 96; i++) {
        at = (at + 3) & ~(size_t)3;
        struct fake_control *c = &d->control[d->controls++];
        c->id = rd16(t + at + 16); c->klass = rd16(t + at + 20); c->enabled = 1; c->cursel = -1; c->dialog = d;
        at += 22; at += wide_text(t + at, c->text, sizeof(c->text)); at += 2;
    }
    return d;
}
static struct fake_control *fake_control(void *h, int id)
{
    struct fake_dialog *d = h;
    for (unsigned i = 0; d && i < d->controls; i++) if (d->control[i].id == (unsigned)id) return &d->control[i];
    return 0;
}
static void fake_free(struct fake_dialog *d)
{
    for (unsigned i = 0; i < d->controls; i++) { for (int k = 0; k < d->control[i].count; k++) free(d->control[i].items[k].text); free(d->control[i].items); }
    free(d);
}
intptr_t W32API DialogBoxIndirectParamA(HANDLE instance, const void *template_bytes, void *owner, FAKE_DLGPROC proc, intptr_t param)
{
    (void)instance; (void)owner;
    struct fake_dialog *d = fake_build(template_bytes, proc);
    proc(d, 0x110, 0, param);
    if (fake_ui_script) fake_ui_script(d, d->caption);
    intptr_t r = d->ended ? d->result : 0;
    if (!d->ended) { proc(d, 16 /* WM_CLOSE */, 0, 0); r = d->ended ? d->result : -1; }
    proc(d, 2 /* WM_DESTROY */, 0, 0);
    fake_free(d);
    return r;
}
BOOL W32API EndDialog(void *h, intptr_t result) { struct fake_dialog *d = h; d->ended = 1; d->result = result; return 1; }
BOOL W32API SetPropA(void *h, const char *name, HANDLE value) { struct fake_dialog *d = h; d->prop_name = name; d->prop = value; return 1; }
HANDLE W32API GetPropA(void *h, const char *name) { struct fake_dialog *d = h; return d && d->prop_name && !strcmp(d->prop_name, name) ? d->prop : 0; }
HANDLE W32API RemovePropA(void *h, const char *name) { HANDLE p = GetPropA(h, name); if (p) ((struct fake_dialog *)h)->prop = 0; return p; }
BOOL W32API SetDlgItemTextA(void *h, int id, const char *s)
{ struct fake_control *c = fake_control(h, id); if (!c) return 0; snprintf(c->text, sizeof(c->text), "%s", s); return 1; }
unsigned W32API GetDlgItemTextA(void *h, int id, char *out, int cap)
{
    struct fake_control *c = fake_control(h, id);
    if (!c || cap <= 0) return 0;
    snprintf(out, (size_t)cap, "%s", c->text);
    return (unsigned)strlen(out);
}
void *W32API GetDlgItem(void *h, int id) { return fake_control(h, id); }
BOOL W32API EnableWindow(void *control, BOOL enable) { struct fake_control *c = control; if (c) c->enabled = enable; return 1; }
void *W32API SetFocus(void *control) { (void)control; return 0; }
intptr_t W32API SendDlgItemMessageA(void *h, int id, unsigned m, uintptr_t w, intptr_t l)
{
    struct fake_control *c = fake_control(h, id);
    if (!c) return -1;
    switch (m) {
    case 0xcf: c->readonly = (int)w; return 1;                                  /* EM_SETREADONLY */
    case 0x180: case 0x181: {                                                   /* LB_ADDSTRING, LB_INSERTSTRING */
        int at = m == 0x180 ? c->count : (int)w;
        if (at < 0 || at > c->count) at = c->count;
        c->items = realloc(c->items, (size_t)(c->count + 1) * sizeof(*c->items));
        memmove(c->items + at + 1, c->items + at, (size_t)(c->count - at) * sizeof(*c->items));
        c->items[at].text = strdup((const char *)l); c->items[at].data = 0; c->count++;
        return at;
    }
    case 0x182: if ((int)w < 0 || (int)w >= c->count) return -1;                 /* LB_DELETESTRING */
        free(c->items[w].text); memmove(c->items + w, c->items + w + 1, (size_t)(c->count - (int)w - 1) * sizeof(*c->items));
        c->count--; if (c->cursel >= c->count) c->cursel = -1; return c->count;
    case 0x184: for (int k = 0; k < c->count; k++) free(c->items[k].text); c->count = 0; c->cursel = -1; return 0;   /* LB_RESETCONTENT */
    case 0x186: c->cursel = (int)w < c->count ? (int)w : -1; return c->cursel;  /* LB_SETCURSEL */
    case 0x188: return c->cursel;                                                /* LB_GETCURSEL */
    case 0x189: if ((int)w < 0 || (int)w >= c->count) return -1; strcpy((char *)l, c->items[w].text); return (intptr_t)strlen(c->items[w].text);
    case 0x18a: if ((int)w < 0 || (int)w >= c->count) return -1; return (intptr_t)strlen(c->items[w].text);
    case 0x18b: return c->count;                                                 /* LB_GETCOUNT */
    case 0x402: c->position = (int)w; return 0;                                 /* PBM_SETPOS */
    case 0x406: c->range = (int)l; return 0;                                    /* PBM_SETRANGE32 (upper bound) */
    case 0x199: if ((int)w < 0 || (int)w >= c->count) return -1; return (intptr_t)c->items[w].data;
    case 0x19a: if ((int)w < 0 || (int)w >= c->count) return -1; c->items[w].data = (uintptr_t)l; return 0;
    default: return 0;
    }
}
/* fx-gap61 round 4: a modeless dialog (Import's progress window) stays until DestroyWindow;
 * the test reads what it showed last. */
struct fake_modeless_seen { char caption[256]; int created, destroyed, position, range, steps; } fake_progress;
static struct fake_dialog *modeless;
void *W32API CreateDialogIndirectParamA(HANDLE instance, const void *template_bytes, void *owner, FAKE_DLGPROC proc, intptr_t param)
{
    (void)instance; (void)owner;
    if (modeless) return 0;
    modeless = fake_build(template_bytes, proc);
    proc(modeless, 0x110, 0, param);
    snprintf(fake_progress.caption, sizeof(fake_progress.caption), "%s", modeless->caption); fake_progress.created++;
    return modeless;
}
BOOL W32API DestroyWindow(void *h)
{
    if (!h || h != modeless) return 0;
    struct fake_control *bar = fake_control(h, 1301);
    if (bar) { fake_progress.position = bar->position; fake_progress.range = bar->range; }
    modeless->proc(modeless, 2, 0, 0); fake_free(modeless); modeless = 0; fake_progress.destroyed++;
    return 1;
}
BOOL W32API PeekMessageA(void *msg, void *h, unsigned first, unsigned last, unsigned remove)
{ (void)msg; (void)h; (void)first; (void)last; (void)remove; fake_progress.steps++; return 0; }
BOOL W32API IsDialogMessageA(void *h, void *msg) { (void)h; (void)msg; return 0; }
BOOL W32API TranslateMessage(const void *msg) { (void)msg; return 0; }
intptr_t W32API DispatchMessageA(const void *msg) { (void)msg; return 0; }
/* PROPSHEETPAGEA / PROPSHEETHEADERA as sdk/win32/include/w32/propsheet.h lays them out. */
struct fake_page { DWORD size, flags; HANDLE instance; const void *resource; HANDLE icon; const char *title; FAKE_DLGPROC proc; intptr_t param;
                   void *callback; unsigned *ref; const char *header, *subheader; };
struct fake_sheet { DWORD size, flags; void *parent; HANDLE instance; HANDLE icon; const char *caption; unsigned pages; const void *start;
                    const struct fake_page *page; void *callback; HANDLE watermark, palette, header; };
static struct fake_dialog *sheet_pages[8]; static unsigned sheet_count;
void *fake_ui_page(unsigned i) { return i < sheet_count ? sheet_pages[i] : 0; }
intptr_t W32API PropertySheetA(const struct fake_sheet *h)
{
    struct fake_dialog *saved[8]; unsigned saved_count = sheet_count;
    memcpy(saved, sheet_pages, sizeof(saved));
    sheet_count = h->pages > 8 ? 8 : h->pages;
    for (unsigned i = 0; i < sheet_count; i++) { sheet_pages[i] = fake_build(h->page[i].resource, h->page[i].proc); sheet_pages[i]->proc(sheet_pages[i], 0x110, 0, (intptr_t)&h->page[i]); }
    int ok = fake_ui_script ? fake_ui_script(sheet_pages[0], h->caption) : 0;
    struct { void *from; uintptr_t id; unsigned code; } apply = {0, 0, 0u - 202u};   /* PSN_APPLY */
    if (ok == 1) for (unsigned i = 0; i < sheet_count; i++) sheet_pages[i]->proc(sheet_pages[i], 0x4e, 0, (intptr_t)&apply);
    for (unsigned i = 0; i < sheet_count; i++) { sheet_pages[i]->proc(sheet_pages[i], 2, 0, 0); fake_free(sheet_pages[i]); }
    sheet_count = saved_count; memcpy(sheet_pages, saved, sizeof(saved));
    return ok == 1 ? 1 : 0;
}
/* The script's hands. */
void fake_ui_type(void *h, int id, const char *s)
{
    struct fake_control *c = fake_control(h, id);
    if (!c) { printf("FAIL no control %d in %s\n", id, ((struct fake_dialog *)h)->caption); exit(1); }
    snprintf(c->text, sizeof(c->text), "%s", s);
    ((struct fake_dialog *)h)->proc(h, 0x111, (uintptr_t)id | (uintptr_t)0x300 << 16, 0);   /* EN_CHANGE */
}
void fake_ui_click(void *h, int id)
{
    struct fake_control *c = fake_control(h, id);
    if (!c || !c->enabled) { printf("FAIL control %d of %s missing or disabled\n", id, ((struct fake_dialog *)h)->caption); exit(1); }
    ((struct fake_dialog *)h)->proc(h, 0x111, (uintptr_t)id, 0);
}
void fake_ui_double_click(void *h, int id) { ((struct fake_dialog *)h)->proc(h, 0x111, (uintptr_t)id | (uintptr_t)2 << 16, 0); }
int fake_ui_select(void *h, int id, const char *prefix)
{
    struct fake_control *c = fake_control(h, id);
    for (int i = 0; c && i < c->count; i++) if (!strncmp(c->items[i].text, prefix, strlen(prefix))) { c->cursel = i; return i; }
    return -1;
}
int fake_ui_count(void *h, int id) { struct fake_control *c = fake_control(h, id); return c ? c->count : -1; }
const char *fake_ui_item(void *h, int id, int i) { struct fake_control *c = fake_control(h, id); return c && i >= 0 && i < c->count ? c->items[i].text : ""; }
const char *fake_ui_text(void *h, int id) { struct fake_control *c = fake_control(h, id); return c ? c->text : 0; }
int fake_ui_enabled(void *h, int id) { struct fake_control *c = fake_control(h, id); return c && c->enabled; }
int fake_ui_readonly(void *h, int id) { struct fake_control *c = fake_control(h, id); return c && c->readonly; }
/* comdlg32 through LoadLibraryA/GetProcAddress, and the UI language. */
struct fake_open { DWORD size; void *owner; HANDLE instance; const char *filter; char *custom; DWORD max_custom, index; char *file; DWORD max_file;
                   char *title; DWORD max_title; const char *directory, *caption; DWORD flags; uint16_t offset, extension; const char *def;
                   intptr_t user; void *hook; const char *template_name; };
const char *fake_ui_open_filter = "*.wab";        /* the dialog the test expects (its filter names this pattern) */
char fake_ui_save_path[260];
static BOOL W32API fake_open_file(struct fake_open *o)
{
    if (!fake_ui_open_path[0] || o->size != sizeof(*o) || !strstr(o->filter, fake_ui_open_filter)) return 0;
    snprintf(o->file, o->max_file, "%s", fake_ui_open_path);
    return 1;
}
static BOOL W32API fake_save_file(struct fake_open *o)
{
    if (!fake_ui_save_path[0] || o->size != sizeof(*o) || !strstr(o->filter, fake_ui_open_filter)) return 0;
    snprintf(o->file, o->max_file, "%s", fake_ui_save_path);
    return 1;
}
/* fx-gap61 round 4: wsock32 for IWABObject::LDAPUrl: one connection to a scripted LDAP server.
 * Every whole request message goes to fake_ldap_answer (the test's server); its replies come
 * back from recv a few bytes at a time, so the client has to reassemble them. */
size_t (*fake_ldap_answer)(const uint8_t *msg, size_t n, uint8_t *out, size_t cap);
struct fake_ldap_seen { char host[64]; unsigned port, connects, closes; } fake_ldap;
static uint8_t ldap_in[8192], ldap_out[65536]; static size_t ldap_in_n, ldap_out_n, ldap_out_at;
static int W32API fake_wsa_startup(uint16_t v, void *data) { (void)v; (void)data; return 0; }
static uintptr_t W32API fake_socket(int f, int t, int p) { (void)f; (void)t; (void)p; ldap_in_n = ldap_out_n = ldap_out_at = 0; return 77; }
static int W32API fake_setsockopt(uintptr_t s, int l, int o, const char *v, int n) { (void)s; (void)l; (void)o; (void)v; (void)n; return 0; }
static uint32_t W32API fake_inet_addr(const char *t) { return !strcmp(t, "127.0.0.1") ? 0x0100007fu : 0xffffffffu; }
static void *W32API fake_gethostbyname(const char *name)
{
    static char address[4] = {127, 0, 0, 1}, *list[2] = {address, 0};
    static struct { char *name; char **aliases; short type, length; char **list; } h = {0, 0, 2, 4, list};
    snprintf(fake_ldap.host, sizeof(fake_ldap.host), "%s", name);
    return strcmp(name, "nohost.example") ? &h : 0;
}
static int W32API fake_connect(uintptr_t s, const void *a, int n)
{ (void)s; (void)n; const uint8_t *sa = a; fake_ldap.port = (unsigned)sa[2] << 8 | sa[3]; fake_ldap.connects++; return 0; }
static int W32API fake_send(uintptr_t s, const char *p, int n, int f)
{
    (void)s; (void)f;
    if (ldap_in_n + (size_t)n > sizeof(ldap_in)) return -1;
    memcpy(ldap_in + ldap_in_n, p, (size_t)n); ldap_in_n += (size_t)n;
    for (;;) {                                                  /* each whole message: SEQUENCE, short or long length */
        if (ldap_in_n < 2) break;
        size_t head = 2, len = ldap_in[1];
        if (len & 0x80) { size_t k = len & 0x7f; if (ldap_in_n < 2 + k) break; len = 0; for (size_t i = 0; i < k; i++) len = len << 8 | ldap_in[2 + i]; head += k; }
        if (ldap_in_n < head + len) break;
        if (fake_ldap_answer) ldap_out_n += fake_ldap_answer(ldap_in, head + len, ldap_out + ldap_out_n, sizeof(ldap_out) - ldap_out_n);
        memmove(ldap_in, ldap_in + head + len, ldap_in_n - head - len); ldap_in_n -= head + len;
    }
    return n;
}
static int W32API fake_recv(uintptr_t s, char *p, int n, int f)
{
    (void)s; (void)f;
    size_t left = ldap_out_n - ldap_out_at, k = left < 7 ? left : 7;
    if ((size_t)n < k) k = (size_t)n;
    memcpy(p, ldap_out + ldap_out_at, k); ldap_out_at += k;
    return (int)k;
}
static int W32API fake_closesocket(uintptr_t s) { (void)s; fake_ldap.closes++; return 0; }
HANDLE W32API LoadLibraryA(const char *name)
{ return !strcmp(name, "comdlg32.dll") ? (HANDLE)(intptr_t)0x7000 : !strcmp(name, "wsock32.dll") ? (HANDLE)(intptr_t)0x7100 : 0; }
void *W32API GetProcAddress(HANDLE module, const char *name)
{
    if (module == (HANDLE)(intptr_t)0x7100) {
        static const struct { const char *name; void *f; } table[] = {{"WSAStartup", (void *)fake_wsa_startup}, {"socket", (void *)fake_socket},
            {"connect", (void *)fake_connect}, {"send", (void *)fake_send}, {"recv", (void *)fake_recv}, {"closesocket", (void *)fake_closesocket},
            {"setsockopt", (void *)fake_setsockopt}, {"gethostbyname", (void *)fake_gethostbyname}, {"inet_addr", (void *)fake_inet_addr}};
        for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) if (!strcmp(table[i].name, name)) return table[i].f;
        return 0;
    }
    if (module != (HANDLE)(intptr_t)0x7000) return 0;
    return !strcmp(name, "GetOpenFileNameA") ? (void *)fake_open_file : !strcmp(name, "GetSaveFileNameA") ? (void *)fake_save_file : 0;
}
uint16_t W32API GetUserDefaultUILanguage(void) { return 0x409; }
