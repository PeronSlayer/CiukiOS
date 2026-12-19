#include "../boot_buffers_fixture.h"
/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-xf5: RegLoadKey, RegUnLoadKey, RegSaveKey and RegReplaceKey (A and W),
 * the production ADVAPI32 client (registry.c, registry_hive.c) over the
 * production registry service (apps/w32srv), KERNEL32's file calls modelled
 * on POSIX files with fault injection and the kernel's FAT attribute rules
 * (a read-only file refuses an open for writing, DeleteFile and a rename;
 * MoveFile keeps the attributes). Round 3: the open files a RegLoadKey hands
 * travel as the kernel's call 101 CIUKI_SECURITY_SERVICE_FILE moves them
 * (a duplicate of the client's descriptor, taken by the service while it
 * serves that request: w32r_hive_exchange, hand_take), and the service's
 * writes through them can be cut (hand_pwrite). Driven by
 * test_registry_hive.py, which checks the files written here with an
 * independent CREG reader, the hive logs and the service's LOADED.CRG record
 * with independent parsers. */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/w32srv/registry.h"
#include "../../../apps/w32srv/driver_pack.h"
#include <w32/base.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)
#define CODE(call, want) do { long got_ = (long)(call); checks++; if (got_ != (long)(want)) { \
    fprintf(stderr, "%s:%d: %s = %ld, want %ld\n", __FILE__, __LINE__, #call, got_, (long)(want)); abort(); } } while (0)
static unsigned checks;
static struct wr_server server;
static uint32_t client = 10;
#define W(s) ((const WCHAR *)u##s)
#define HKCR 0x80000000u
#define HKCU 0x80000001u
#define HKLM 0x80000002u
#define HKU 0x80000003u
#define HKCC 0x80000005u

/* ---- transport and process services (the facade's ntdll/kernel32 seams) ---- */
uint32_t w32r_exchange(const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used)
{
    size_t size = 0;
    CHECK(!wr_dispatch(&server, client, in, n, out, cap, &size));
    *used = (uint32_t)size; return 0;
}
/* Round 3: ntdll's w32_registry_hive_exchange over the kernel's file
 * hand-over. A handed file is a duplicate of the client's descriptor (the
 * same open description, as the kernel moves it); the service takes it
 * while it serves the request (hand_take); one it does not take is closed,
 * as the kernel releases a link's slot. */
static struct { uint32_t pid; int fd[2]; } hand;
static unsigned hand_requests, hand_untaken;
static int fd_of(void *h);
uint32_t w32r_hive_exchange(const uint32_t files[2], const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used)
{
    hand_requests++; hand.pid = client;
    for (unsigned i = 0; i < 2; i++) { hand.fd[i] = files[i] ? dup(fd_of((void *)(uintptr_t)files[i])) : -1; if (files[i]) CHECK(hand.fd[i] >= 0); }
    uint32_t e = w32r_exchange(in, n, out, cap, used);
    for (unsigned i = 0; i < 2; i++) if (hand.fd[i] >= 0) { close(hand.fd[i]); hand_untaken++; }
    hand.fd[0] = hand.fd[1] = -1; hand.pid = 0;
    return e;
}
static int hand_take(void *o, uint32_t pid, unsigned slot, uint32_t *access)
{
    (void)o;
    if (slot >= 2 || !hand.pid || pid != hand.pid || hand.fd[slot] < 0) return -ENOENT;
    int fd = hand.fd[slot]; hand.fd[slot] = -1;
    int flags = fcntl(fd, F_GETFL); CHECK(flags >= 0);
    *access = (uint32_t)(flags & O_ACCMODE); return fd;
}
/* The service's writes through a handed file: HAND_CUT_HIVE cuts the next
 * write of a hive file in half (disk full), HAND_CUT_LOG the next write of
 * a log image (after its header), as a crash or a full disk would. */
enum { HAND_CUT_NONE, HAND_CUT_HIVE, HAND_CUT_LOG };
static int hand_cut;
static unsigned hand_writes;
static int is_log(int fd)
{
    char link[64], target[1024]; snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, target, sizeof(target) - 1); CHECK(n > 0); target[n] = 0;
    return n > 4 && !strcmp(target + n - 4, ".LOG");
}
static long hand_pwrite(void *o, int fd, const void *b, size_t n, uint64_t at)
{
    (void)o; hand_writes++;
    int log = is_log(fd);
    if ((hand_cut == HAND_CUT_HIVE && !log) || (hand_cut == HAND_CUT_LOG && log && at)) {
        hand_cut = HAND_CUT_NONE;
        CHECK(pwrite(fd, b, n / 2, (off_t)at) == (ssize_t)(n / 2));
        return -ENOSPC;
    }
    ssize_t r = pwrite(fd, b, n, (off_t)at); return r < 0 ? -errno : (long)r;
}
static unsigned open_fds(void)
{
    DIR *d = opendir("/proc/self/fd"); CHECK(d); unsigned n = 0;
    for (struct dirent *e; (e = readdir(d));) if (e->d_name[0] != '.') n++;
    closedir(d); return n;
}
void w32r_pause(void) {}
void w32r_last_error(uint32_t e) { (void)e; }
void w32_registry_forget(uint32_t key) { (void)key; }
void *w32r_alloc(uint32_t n) { return malloc(n ? n : 1); }
void w32r_free(void *p) { free(p); }

/* ---- KERNEL32 files on POSIX ---- */
static uint32_t k32_error;
static unsigned writes, moves, fail_write, fail_move;
static void (*write_hook)(void);
static char *narrow(const WCHAR *w)
{
    static char text[4][2048]; static unsigned turn;
    char *out = text[turn++ & 3]; unsigned i = 0;
    for (; w[i] && i < 2047; i++) out[i] = w[i] < 128 ? (char)w[i] : '?';
    out[i] = 0; return out;
}
static int fd_of(void *h) { return (int)(intptr_t)h - 1; }
static uint32_t boot = 7;   /* the kernel's boot counter the secured service starts with */
static uint32_t posix_error(void) { return errno == ENOENT ? 2 : errno == EEXIST ? 80 : errno == ENOTDIR ? 3 : 5; }
uint32_t GetLastError(void) { return k32_error; }
uint32_t GetTickCount(void) { return 0x1234; }
static uint32_t attributes_of(const char *p);
static int attr_slot(const char *p, int add);
static struct { char path[700]; uint32_t attributes; } attrs[64];
void *CreateFileW(const WCHAR *p, uint32_t access, uint32_t share, void *sa, uint32_t disposition, uint32_t flags, void *t)
{
    (void)share; (void)sa; (void)t;
    int mode = (access & 0xc0000000u) == 0xc0000000u ? O_RDWR : access & 0x40000000u ? O_WRONLY : O_RDONLY;
    if (disposition == 1) mode |= O_CREAT | O_EXCL; else if (disposition == 4) mode |= O_CREAT; else CHECK(disposition == 3);
    const char *name = narrow(p); struct stat st; int existed = !stat(name, &st);
    /* the kernel (posixpath.c px_open): a read-only file refuses an open for writing */
    if (existed && S_ISREG(st.st_mode) && (access & 0x40000000u) && (attributes_of(name) & 1u)) { k32_error = 5; return (void *)(intptr_t)-1; }
    int fd = open(name, mode, 0644);
    if (fd < 0) { k32_error = posix_error(); return (void *)(intptr_t)-1; }
    if (!existed && (flags & 0x27u)) attrs[attr_slot(name, 1)].attributes = flags & 0x27u;   /* the new file's attributes */
    k32_error = 0; return (void *)(intptr_t)(fd + 1);
}
int ReadFile(void *h, void *b, uint32_t n, uint32_t *got, void *o)
{
    (void)o; ssize_t r = read(fd_of(h), b, n);
    if (r < 0) { k32_error = 30; return 0; }
    *got = (uint32_t)r; return 1;
}
int WriteFile(void *h, const void *b, uint32_t n, uint32_t *wrote, void *o)
{
    (void)o; writes++;
    if (write_hook) { void (*hook)(void) = write_hook; write_hook = NULL; hook(); }
    if (fail_write && writes == fail_write) { k32_error = 112; return 0; }   /* ERROR_DISK_FULL */
    ssize_t r = write(fd_of(h), b, n);
    if (r < 0) { k32_error = 29; return 0; }
    *wrote = (uint32_t)r; return 1;
}
uint32_t GetFileSize(void *h, uint32_t *high)
{
    struct stat st; CHECK(!fstat(fd_of(h), &st)); *high = 0; k32_error = 0; return (uint32_t)st.st_size;
}
int CloseHandle(void *h) { return !close(fd_of(h)); }
int FlushFileBuffers(void *h) { return !fsync(fd_of(h)); }
/* FAT attributes of the model's files (a file without an entry has the
 * archive attribute, as a new FAT file does). */
static int attr_slot(const char *p, int add)
{
    for (unsigned i = 0; i < 64; i++) if (attrs[i].path[0] && !strcmp(attrs[i].path, p)) return (int)i;
    if (!add) return -1;
    for (unsigned i = 0; i < 64; i++) if (!attrs[i].path[0]) { snprintf(attrs[i].path, sizeof(attrs[i].path), "%s", p); return (int)i; }
    CHECK(0); return -1;
}
static uint32_t attributes_of(const char *p) { int i = attr_slot(p, 0); return i < 0 ? 0x20 : attrs[i].attributes; }
static void attr_forget(const char *p) { int i = attr_slot(p, 0); if (i >= 0) attrs[i].path[0] = 0; }
int MoveFileW(const WCHAR *from, const WCHAR *to)
{
    moves++;
    if (fail_move && moves == fail_move) { k32_error = 5; return 0; }
    struct stat st;
    if (!stat(narrow(to), &st)) { k32_error = 183; return 0; }   /* Windows 9x MoveFile never replaces */
    char source[2048]; snprintf(source, sizeof(source), "%s", narrow(from));
    if (attributes_of(source) & 1u) { k32_error = 5; return 0; }   /* the kernel's px_rename refuses a read-only file */
    if (rename(source, narrow(to))) { k32_error = posix_error(); return 0; }
    int i = attr_slot(source, 0);   /* the entry, attributes included, takes the new name */
    attr_forget(narrow(to));
    if (i >= 0) snprintf(attrs[i].path, sizeof(attrs[i].path), "%s", narrow(to));
    return 1;
}
int SetFileAttributesW(const WCHAR *p, uint32_t a)
{
    struct stat st;
    if (stat(narrow(p), &st)) { k32_error = 2; return 0; }
    a &= 0x27u; attrs[attr_slot(narrow(p), 1)].attributes = a ? a : 0x80;   /* FILE_ATTRIBUTE_NORMAL alone */
    return 1;
}
int DeleteFileW(const WCHAR *p)
{
    if (attributes_of(narrow(p)) & 1u) { k32_error = 5; return 0; }   /* a read-only file: ERROR_ACCESS_DENIED */
    if (unlink(narrow(p))) { k32_error = posix_error(); return 0; }
    attr_forget(narrow(p)); return 1;
}
uint32_t GetFileAttributesW(const WCHAR *p)
{
    struct stat st; if (stat(narrow(p), &st)) { k32_error = 2; return 0xffffffffu; }
    return attributes_of(narrow(p));
}
uint32_t GetFullPathNameW(const WCHAR *in, uint32_t cap, WCHAR *out, WCHAR **part)
{
    (void)part; char cwd[1024]; const char *n = narrow(in); char full[2048];
    if (*n == '/') snprintf(full, sizeof(full), "%s", n);
    else { CHECK(getcwd(cwd, sizeof(cwd))); snprintf(full, sizeof(full), "%s/%s", cwd, n); }
    uint32_t len = (uint32_t)strlen(full);
    if (len >= cap) return len + 1;
    for (uint32_t i = 0; i <= len; i++) out[i] = (uint8_t)full[i];
    return len;
}

/* ---- public API ---- */
#define DECL(ret, n, args) extern ret n args
DECL(LONG, RegLoadKeyA, (uint32_t, const char *, const char *));
DECL(LONG, RegLoadKeyW, (uint32_t, const WCHAR *, const WCHAR *));
DECL(LONG, RegUnLoadKeyA, (uint32_t, const char *));
DECL(LONG, RegUnLoadKeyW, (uint32_t, const WCHAR *));
DECL(LONG, RegSaveKeyA, (uint32_t, const char *, void *));
DECL(LONG, RegSaveKeyW, (uint32_t, const WCHAR *, void *));
DECL(LONG, RegReplaceKeyA, (uint32_t, const char *, const char *, const char *));
DECL(LONG, RegReplaceKeyW, (uint32_t, const WCHAR *, const WCHAR *, const WCHAR *));
DECL(LONG, RegCreateKeyExA, (uint32_t, const char *, uint32_t, char *, uint32_t, uint32_t, void *, uint32_t *, uint32_t *));
DECL(LONG, RegCreateKeyExW, (uint32_t, const WCHAR *, uint32_t, WCHAR *, uint32_t, uint32_t, void *, uint32_t *, uint32_t *));
DECL(LONG, RegOpenKeyA, (uint32_t, const char *, uint32_t *));
DECL(LONG, RegOpenKeyExA, (uint32_t, const char *, uint32_t, uint32_t, uint32_t *));
DECL(LONG, RegOpenKeyExW, (uint32_t, const WCHAR *, uint32_t, uint32_t, uint32_t *));
DECL(LONG, RegCloseKey, (uint32_t));
DECL(LONG, RegSetValueExA, (uint32_t, const char *, uint32_t, uint32_t, const uint8_t *, uint32_t));
DECL(LONG, RegSetValueExW, (uint32_t, const WCHAR *, uint32_t, uint32_t, const uint8_t *, uint32_t));
DECL(LONG, RegQueryValueExA, (uint32_t, const char *, void *, uint32_t *, uint8_t *, uint32_t *));
DECL(LONG, RegDeleteKeyA, (uint32_t, const char *));
DECL(LONG, RegDeleteValueA, (uint32_t, const char *));
DECL(LONG, RegEnumKeyExW, (uint32_t, uint32_t, WCHAR *, uint32_t *, void *, WCHAR *, uint32_t *, void *));
DECL(LONG, RegEnumValueW, (uint32_t, uint32_t, WCHAR *, uint32_t *, void *, uint32_t *, uint8_t *, uint32_t *));
DECL(LONG, RegFlushKey, (uint32_t));

static char dir[512];
static const char *at(const char *name) { static char p[4][700]; static unsigned t; char *o = p[t++ & 3]; snprintf(o, 700, "%s/%s", dir, name); return o; }
static int exists(const char *p) { struct stat st; return !stat(p, &st); }
static size_t size_of(const char *p) { struct stat st; CHECK(!stat(p, &st)); return (size_t)st.st_size; }
static unsigned leftovers(void)   /* ~RG*.TMP / *.BAK temporaries in dir */
{
    char command[800]; snprintf(command, sizeof(command), "ls -a '%s' | grep -c '^~RG' > '%s/.count' 2>/dev/null", dir, dir);
    if (system(command) < 0) return 99;
    FILE *f = fopen(at(".count"), "r"); unsigned n = 99; if (f) { if (fscanf(f, "%u", &n) != 1) n = 99; fclose(f); }
    unlink(at(".count")); return n;
}
static unsigned fds_at_start;
static void start(const char *store, int secured)
{
    static char path[600]; snprintf(path, sizeof(path), "%s", store);
    static struct wr_io io; wr_posix_io(&io, path);
    CHECK(secured ? wr_init_secure_at(&server, &io, 0, boot) : wr_init(&server, &io, 0));
    server.handed = (struct wr_handed){.take = hand_take, .pwrite = hand_pwrite};   /* round 3, as the broker binds it */
}
/* A service that ends: its handed files are closed with it (no descriptor
 * leaks into the next start). */
static void killed(void) { wr_destroy(&server); CHECK(open_fds() == fds_at_start); }
static void stop(void) { CHECK(!wr_flush(&server)); killed(); }
static uint32_t create(uint32_t root, const char *path)
{
    uint32_t k = 0; CODE(RegCreateKeyExA(root, path, 0, NULL, 0, 0xf003f, NULL, &k, NULL), 0); return k;
}
static void set_text(uint32_t k, const char *name, const char *text)
{
    CODE(RegSetValueExA(k, name, 0, 1, (const uint8_t *)text, (uint32_t)strlen(text) + 1), 0);
}
static void set_dword(uint32_t k, const char *name, uint32_t v) { CODE(RegSetValueExA(k, name, 0, 4, (const uint8_t *)&v, 4), 0); }
static int text_is(uint32_t root, const char *path, const char *name, const char *want)
{
    uint32_t k = 0; if (RegOpenKeyExA(root, path, 0, 0x20019, &k)) return 0;
    char buf[256]; uint32_t n = sizeof(buf), type = 0;
    LONG e = RegQueryValueExA(k, name, NULL, &type, (uint8_t *)buf, &n); RegCloseKey(k);
    return !e && type == 1 && n == strlen(want) + 1 && !strcmp(buf, want);
}
static int key_exists(uint32_t root, const char *path)
{
    uint32_t k = 0; LONG e = RegOpenKeyExA(root, path, 0, 0x20019, &k); if (!e) RegCloseKey(k); return !e;
}
/* Raw request as another process (pid), for the service-only checks. */
static uint32_t raw_flags;   /* the next raw request's flags (then 0 again) */
static struct w32r_reply raw(uint32_t pid, unsigned op, uint32_t key, const char *path, uint32_t index, uint32_t access, const void *data, uint32_t n)
{
    static uint8_t in[W32R_MAX], out[W32R_MAX];
    struct w32r_request a = {1, op, key, index, 0, access, raw_flags, (uint32_t)strlen(path) + 1, 1, n};
    raw_flags = 0;
    memcpy(in, &a, sizeof(a)); memcpy(in + sizeof(a), path, a.path_bytes); in[sizeof(a) + a.path_bytes] = 0;
    if (n) memcpy(in + sizeof(a) + a.path_bytes + 1, data, n);
    size_t used = 0; CHECK(!wr_dispatch(&server, pid, in, sizeof(a) + a.path_bytes + 1 + n, out, sizeof(out), &used));
    struct w32r_reply r; memcpy(&r, out, sizeof(r)); return r;
}

/* ---- dump: the branch through the public wide API, one line per key/value ---- */
static void utf8(FILE *f, const WCHAR *w)
{
    for (; *w; w++) {
        uint32_t c = *w;
        if (c >= 0xd800 && c < 0xdc00 && w[1] >= 0xdc00 && w[1] < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + (w[1] - 0xdc00); w++; }
        if (c < 0x80) fputc((int)c, f);
        else if (c < 0x800) { fputc(0xc0 | (int)(c >> 6), f); fputc(0x80 | (int)(c & 63), f); }
        else if (c < 0x10000) { fputc(0xe0 | (int)(c >> 12), f); fputc(0x80 | (int)(c >> 6 & 63), f); fputc(0x80 | (int)(c & 63), f); }
        else { fputc(0xf0 | (int)(c >> 18), f); fputc(0x80 | (int)(c >> 12 & 63), f); fputc(0x80 | (int)(c >> 6 & 63), f); fputc(0x80 | (int)(c & 63), f); }
    }
}
static void dump_key(FILE *f, uint32_t k, const char *path)
{
    fprintf(f, "K %s\n", path);
    for (uint32_t i = 0;; i++) {
        WCHAR name[300]; uint32_t nn = 300, type = 0, dn = W32R_DATA; static uint8_t data[W32R_DATA];
        LONG e = RegEnumValueW(k, i, name, &nn, NULL, &type, data, &dn);
        if (e == 259) break;
        CODE(e, 0);
        fprintf(f, "V %s|", path); utf8(f, name); fprintf(f, "|%u|", type);
        for (uint32_t b = 0; b < dn; b++) fprintf(f, "%02x", data[b]);
        fputc('\n', f);
    }
    for (uint32_t i = 0;; i++) {
        WCHAR name[300]; uint32_t nn = 300;
        LONG e = RegEnumKeyExW(k, i, name, &nn, NULL, NULL, NULL, NULL);
        if (e == 259) break;
        CODE(e, 0);
        char *child = malloc(4096); CHECK(child);
        FILE *m = fmemopen(child, 4096, "w"); CHECK(m);
        if (*path) fprintf(m, "%s\\", path);
        utf8(m, name); fputc(0, m); fclose(m);
        uint32_t sub = 0; CODE(RegOpenKeyExW(k, name, 0, 0x20019, &sub), 0);
        dump_key(f, sub, child); RegCloseKey(sub); free(child);
    }
}
static void dump(uint32_t root, const char *path, const char *file)
{
    uint32_t k = 0; CODE(RegOpenKeyExA(root, path, 0, 0x20019, &k), 0);
    FILE *f = fopen(file, "w"); CHECK(f); dump_key(f, k, ""); fclose(f); RegCloseKey(k);
}

/* A source branch with every value type of the service, Windows-1252
 * letters, characters Windows-1252 lacks and a surrogate pair. */
static void source_tree(uint32_t root, const char *path, unsigned wide_keys)
{
    uint32_t k = create(root, path), sub;
    set_text(k, "", "default value");
    set_text(k, "Version", "4.10.2222");
    static const uint8_t latin[] = {'c', 'a', 'f', 0xe9, ' ', 0x80, ' ', 0x8a, 0};   /* "café € Š" in Windows-1252 */
    CODE(RegSetValueExA(k, "Latin", 0, 1, latin, sizeof(latin)), 0);
    static const uint16_t greek[] = {'O', 'm', 'e', 'g', 'a', ' ', 0x3a9, ' ', 0xd83d, 0xde00, 0};
    CODE(RegSetValueExW(k, W("Wide"), 0, 1, (const uint8_t *)greek, sizeof(greek)), 0);
    static const char expand[] = "%WINDIR%\\SYSTEM";
    CODE(RegSetValueExA(k, "Expand", 0, 2, (const uint8_t *)expand, sizeof(expand)), 0);
    static const char multi[] = "one\0two\0\0";
    CODE(RegSetValueExA(k, "Multi", 0, 7, (const uint8_t *)multi, sizeof(multi) - 1), 0);
    static const uint8_t blob[] = {0, 1, 2, 0xfe, 0xff};
    CODE(RegSetValueExA(k, "Binary", 0, 3, blob, sizeof(blob)), 0);
    CODE(RegSetValueExA(k, "Empty", 0, 3, NULL, 0), 0);
    CODE(RegSetValueExA(k, "None", 0, 0, blob, 2), 0);
    static const uint8_t numeric[] = {0xff,0xee,0xdd,0xcc,0xbb,0xaa,0x99,0x88};
    CODE(RegSetValueExA(k, "BigEndian", 0, 5, numeric, 4), 0);
    CODE(RegSetValueExA(k, "Qword", 0, 11, numeric, 8), 0);
    CODE(RegSetValueExA(k, "Opaque", 0, 65535, blob, sizeof(blob)), 0);
    CODE(RegSetValueExA(k, "EmptyOpaque", 0, 0x38, NULL, 0), 0);
    set_dword(k, "Counter", 7);
    sub = create(k, "Software\\Microsoft\\Windows\\CurrentVersion\\Run"); set_text(sub, "Tray", "C:\\WINDOWS\\SYSTRAY.EXE"); RegCloseKey(sub);
    sub = create(k, "Empty Key"); RegCloseKey(sub);
    sub = create(k, "Caf\xe9"); set_dword(sub, "x", 1); RegCloseKey(sub);
    for (unsigned i = 0; i < wide_keys; i++) {   /* past one 64 KiB RGDB block and one 64 KiB exchange */
        char name[32]; snprintf(name, sizeof(name), "Many\\Key%04u", i);
        sub = create(k, name); set_text(sub, "Path", "C:\\Program Files\\Some Application\\With A Long Path\\PROGRAM.EXE"); set_dword(sub, "Index", i); RegCloseKey(sub);
    }
    RegCloseKey(k);
}

/* Wine 10.0 dlls/advapi32/tests/registry.c test_reg_load_key, adapted: the
 * privilege setup is absent (Windows 9x has none) and the "modifications
 * are saved" check, todo_wine on Wine, passes. */
static void wine_cases(void)
{
    start(at("store"), 0);
    uint32_t hkey_main = create(HKLM, "Software\\Wine\\Test");
    set_text(hkey_main, "TP1_EXP_SZ", "foo-%LONGSYSTEMVAR%-bar"); set_dword(hkey_main, "dw", 0x12345678);
    char saved_key[700]; snprintf(saved_key, sizeof(saved_key), "%s", at("saved_key"));
    CODE(RegSaveKeyA(hkey_main, saved_key, NULL), 0);
    CODE(RegLoadKeyA(HKLM, "Test", saved_key), 0);
    uint32_t key = 0;
    CODE(RegOpenKeyA(HKLM, "Test", &key), 0);
    CODE(RegSetValueExA(key, "test", 0, 1, (const uint8_t *)"value", 6), 0);
    /* try to unload though the key handle is live (NT STATUS_CANNOT_DELETE) */
    CODE(RegUnLoadKeyA(HKLM, "Test"), 5);
    /* the retained-handle rule: keys of a loaded hive are marked for ntdll */
    struct w32r_reply r = raw(client, W32R_OPEN, HKLM, "Test", 0, 0x20019, NULL, 0);
    CHECK(!r.error && r.key && r.type == W32R_KEY_LOADED);
    CODE(raw(client, W32R_CLOSE, r.key, "", 0, 0, NULL, 0).error, 0);
    r = raw(client, W32R_OPEN, HKLM, "Software", 0, 0x20019, NULL, 0);
    CHECK(!r.error && r.type == 0); CODE(raw(client, W32R_CLOSE, r.key, "", 0, 0, NULL, 0).error, 0);
    CODE(RegCloseKey(key), 0);
    CODE(RegUnLoadKeyA(HKLM, "Test"), 0);
    CHECK(!key_exists(HKLM, "Test"));
    CODE(RegLoadKeyA(HKLM, "Test", ""), 87);
    /* check if modifications are saved */
    CODE(RegLoadKeyA(HKLM, "Test", saved_key), 0);
    CHECK(text_is(HKLM, "Test", "test", "value"));
    CHECK(text_is(HKLM, "Test", "TP1_EXP_SZ", "foo-%LONGSYSTEMVAR%-bar"));
    CODE(RegUnLoadKeyA(HKLM, "Test"), 0);
    CODE(RegUnLoadKeyA(HKU, ".Default"), 5);
    RegCloseKey(hkey_main);
    CHECK(!leftovers());
    stop();
}

static void errors(void)
{
    start(at("store"), 0);
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b");
    CODE(RegSaveKeyA(k, at("hive.dat"), NULL), 0);
    /* RegSaveKey: Windows 95 "If the file already exists, the function fails
     * with the ERROR_REGISTRY_IO_FAILED error"; the file is left alone. */
    size_t before = size_of(at("hive.dat"));
    CODE(RegSaveKeyA(k, at("hive.dat"), NULL), 1016);
    CHECK(size_of(at("hive.dat")) == before);
    CODE(RegSaveKeyA(k, "", NULL), 87);
    CODE(RegSaveKeyA(k, NULL, NULL), 87);
    CODE(RegSaveKeyA(0x1234, at("other.dat"), NULL), 6);
    CHECK(!exists(at("other.dat")));
    /* RegLoadKey: only HKLM and HKU, one new subkey name, a CREG file. */
    CODE(RegLoadKeyA(HKCU, "X", at("hive.dat")), 87);
    CODE(RegLoadKeyA(HKCR, "X", at("hive.dat")), 87);
    CODE(RegLoadKeyA(k, "X", at("hive.dat")), 87);
    CODE(RegLoadKeyA(HKLM, "A\\B", at("hive.dat")), 87);
    CODE(RegLoadKeyA(HKLM, "", at("hive.dat")), 87);
    CODE(RegLoadKeyA(HKLM, NULL, at("hive.dat")), 87);
    CODE(RegLoadKeyA(HKLM, "X", NULL), 87);
    CODE(RegLoadKeyA(HKLM, "Software", at("hive.dat")), 183);
    CODE(RegLoadKeyA(HKLM, "X", at("missing.dat")), 2);
    FILE *f = fopen(at("garbage.dat"), "wb"); CHECK(f); for (int i = 0; i < 200; i++) fputc(i, f); fclose(f);
    CODE(RegLoadKeyA(HKLM, "X", at("garbage.dat")), 1009);
    f = fopen(at("tiny.dat"), "wb"); CHECK(f); fputs("CREG", f); fclose(f);
    CODE(RegLoadKeyA(HKLM, "X", at("tiny.dat")), 1009);
    f = fopen(at("regf.dat"), "wb"); CHECK(f); fputs("regf", f); for (int i = 0; i < 4092; i++) fputc(0, f); fclose(f);
    CODE(RegLoadKeyA(HKLM, "X", at("regf.dat")), 1009);   /* an NT hive is not a Windows 9x one */
    CODE(RegLoadKeyA(HKLM, "X", at("hive.dat")), 0);
    CODE(RegLoadKeyA(HKLM, "Y", at("hive.dat")), 32);     /* the file is in use */
    CODE(RegLoadKeyA(HKU, "S-1-5-21-1-2-3-1000", at("hive.dat")), 5);
    CODE(RegLoadKeyA(HKU, ".DEFAULT", at("hive.dat")), 5);
    CHECK(text_is(HKLM, "X", "a", "b"));
    /* the hive root is not deleted as a key; a nested key is */
    CODE(RegDeleteKeyA(HKLM, "X"), 5);
    uint32_t x = create(HKLM, "X\\Child"); RegCloseKey(x);
    CODE(RegDeleteKeyA(HKLM, "X\\Child"), 0);
    /* RegUnLoadKey */
    CODE(RegUnLoadKeyA(HKLM, "Software"), 87);
    CODE(RegUnLoadKeyA(HKLM, "Nothing"), 2);
    CODE(RegUnLoadKeyA(HKCU, "X"), 87);
    CODE(RegUnLoadKeyA(HKLM, ""), 87);
    CODE(RegUnLoadKeyA(HKLM, "X"), 0);
    CODE(RegUnLoadKeyA(HKLM, "X"), 2);
    /* RegReplaceKey refusals */
    CODE(RegReplaceKeyA(HKLM, NULL, NULL, at("old.dat")), 87);
    CODE(RegReplaceKeyA(HKLM, NULL, at("hive.dat"), ""), 87);
    CODE(RegReplaceKeyA(HKU, ".DEFAULT", at("hive.dat"), at("old.dat")), 87);   /* KB 214775 */
    CODE(RegReplaceKeyA(HKCC, NULL, at("hive.dat"), at("old.dat")), 87);
    CHECK(!exists(at("old.dat")));
    /* protocol misuse from a client */
    CODE(raw(client, W32R_HIVE, 0, "", W32R_HIVE_READ, 0, NULL, 0).error, 87);
    CODE(raw(client, W32R_HIVE, 0, "", W32R_HIVE_STAGE, 0, "x", 1).error, 87);       /* type 0 */
    CODE(raw(client, W32R_HIVE, 0, "", 99, 0, NULL, 0).error, 87);
    /* round 3: LOAD needs the hive file handed, open for reading and writing */
    char full[700]; snprintf(full, sizeof(full), "%s", at("hive.dat"));
    CODE(raw(client, W32R_HIVE, HKLM, "Raw", W32R_HIVE_LOAD, 0, full, (uint32_t)strlen(full) + 1).error, 87);
    {
        WCHAR w[700]; size_t i = 0; for (; full[i]; i++) w[i] = (uint8_t)full[i]; w[i] = 0;
        void *h = CreateFileW(w, 0x80000000u, 1, NULL, 3, 0x80, NULL); CHECK(h != (void *)(intptr_t)-1);
        uint8_t in[W32R_MAX], out[W32R_MAX]; uint32_t used = 0, files[2] = {(uint32_t)(uintptr_t)h, 0};
        struct w32r_request q = {1, W32R_HIVE, HKLM, W32R_HIVE_LOAD, 0, 0, 0, 4, 1, (uint32_t)strlen(full) + 1};
        memcpy(in, &q, sizeof(q)); memcpy(in + sizeof(q), "Raw", 4); in[sizeof(q) + 4] = 0; memcpy(in + sizeof(q) + 5, full, q.data_bytes);
        CODE(w32r_hive_exchange(files, in, sizeof(q) + 5 + q.data_bytes, out, sizeof(out), &used), 0);
        struct w32r_reply rr; memcpy(&rr, out, sizeof(rr)); CODE(rr.error, 5);   /* opened for reading only */
        CloseHandle(h);
        server.handed.take = NULL;   /* a service without the file transport */
        h = CreateFileW(w, 0xc0000000u, 5, NULL, 3, 0x80, NULL);
        if (h == (void *)(intptr_t)-1) { CODE(SetFileAttributesW(w, 0x20), 1); h = CreateFileW(w, 0xc0000000u, 5, NULL, 3, 0x80, NULL); }
        CHECK(h != (void *)(intptr_t)-1); files[0] = (uint32_t)(uintptr_t)h;
        CODE(w32r_hive_exchange(files, in, sizeof(q) + 5 + q.data_bytes, out, sizeof(out), &used), 0);
        memcpy(&rr, out, sizeof(rr)); CODE(rr.error, 120);
        server.handed.take = hand_take; CloseHandle(h); CODE(SetFileAttributesW(w, 0x27), 1);
        CHECK(hand_untaken >= 1);   /* a refused request's files are not kept */
    }
    raw_flags = 1; CODE(raw(client, W32R_HIVE, HKLM, "Nothing", W32R_HIVE_UNLOAD, 0, NULL, 0).error, 87);   /* flags 1: files to hand */
    uint8_t part[8] = {0};
    for (unsigned i = 0; i < W32R_HIVE_STAGES; i++) {   /* at most W32R_HIVE_STAGES clients stage at once */
        uint8_t in[W32R_MAX], out[W32R_MAX];
        struct w32r_request q = {1, W32R_HIVE, 0, W32R_HIVE_STAGE, 100, 0, 0, 1, 1, 8};
        memcpy(in, &q, sizeof(q)); in[40] = in[41] = 0; memcpy(in + 42, part, 8);
        size_t used = 0; CHECK(!wr_dispatch(&server, 100 + i, in, 50, out, sizeof(out), &used));
        struct w32r_reply rr; memcpy(&rr, out, sizeof(rr)); CODE(rr.error, 0); CODE(rr.count, 8);
    }
    {
        uint8_t in[W32R_MAX], out[W32R_MAX];
        struct w32r_request q = {1, W32R_HIVE, 0, W32R_HIVE_STAGE, 100, 0, 0, 1, 1, 8};
        memcpy(in, &q, sizeof(q)); in[40] = in[41] = 0; memcpy(in + 42, part, 8);
        size_t used = 0; CHECK(!wr_dispatch(&server, 200, in, 50, out, sizeof(out), &used));
        struct w32r_reply rr; memcpy(&rr, out, sizeof(rr)); CODE(rr.error, 8);
        CODE(RegSaveKeyA(k, at("busy.dat"), NULL), 8);   /* no stage free for this client either */
        for (unsigned i = 0; i < W32R_HIVE_STAGES; i++) CODE(wr_exit(&server, 100 + i), 0);   /* exits release them */
        CODE(RegSaveKeyA(k, at("busy.dat"), NULL), 0);
    }
    RegCloseKey(k);
    CHECK(!leftovers());
    stop();
}

/* Save -> independent reader (python) -> load -> the same tree. */
static void roundtrip(void)
{
    start(at("store"), 0);
    source_tree(HKLM, "Software\\XF5Source", 1500);
    uint32_t k = 0; CODE(RegOpenKeyExA(HKLM, "Software\\XF5Source", 0, 0x20019, &k), 0);
    CHECK(!chdir(dir));   /* a relative name is in the current folder */
    CODE(RegSaveKeyW(k, W("roundtrip.dat"), NULL), 0);
    RegCloseKey(k);
    CHECK(size_of(at("roundtrip.dat")) > 128 * 1024);   /* several RGDB blocks, several READ parts */
    dump(HKLM, "Software\\XF5Source", at("source.txt"));
    CODE(RegLoadKeyW(HKLM, W("XF5Copy"), W("roundtrip.dat")), 0);
    dump(HKLM, "XF5Copy", at("copy.txt"));
    /* a second save of the loaded hive is byte-identical: the format is canonical */
    CODE(RegOpenKeyExA(HKLM, "XF5Copy", 0, 0x20019, &k), 0);
    CODE(RegSaveKeyA(k, at("resaved.dat"), NULL), 0);
    RegCloseKey(k);
    CODE(RegUnLoadKeyW(HKLM, W("XF5Copy")), 0);
    /* unchanged: nothing is written back */
    CHECK(!leftovers());
    stop();
}

/* An authored CREG file (python fixture) loaded under HKLM and HKU. */
static void import(const char *file)
{
    start(at("store"), 0);
    CODE(RegLoadKeyA(HKU, "Imported", file), 0);
    dump(HKU, "Imported", at("import.txt"));
    CODE(RegUnLoadKeyA(HKU, "Imported"), 0);
    stop();
}
static void import_error(const char *file)
{
    start(at("store"), 0);
    CODE(RegLoadKeyA(HKU, "Imported", file), 1009);
    uint32_t key=0;
    CODE(RegOpenKeyExA(HKU, "Imported", 0, 1, &key), 2);
    CHECK(!leftovers());
    stop();
}

/* Another process sees and changes the loaded hive and its open handle
 * keeps it loaded; the service writes every change through the file the
 * loading process handed. A client that exits releases its stage. */
static void concurrent(void)
{
    start(at("store"), 0);
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b");
    CODE(RegSaveKeyA(k, at("shared.dat"), NULL), 0); RegCloseKey(k);
    CODE(RegLoadKeyA(HKLM, "Shared", at("shared.dat")), 0);
    client = 77;   /* another process sees and changes the loaded hive */
    CHECK(text_is(HKLM, "Shared", "a", "b"));
    uint32_t other = create(HKLM, "Shared\\FromOther"); set_text(other, "x", "1");
    client = 10;
    CHECK(text_is(HKLM, "Shared\\FromOther", "x", "1"));
    CODE(RegUnLoadKeyA(HKLM, "Shared"), 5);   /* its handle is open */
    client = 77; set_text(other, "x", "2"); CODE(RegCloseKey(other), 0); client = 10;
    unsigned before = hand_writes;
    CODE(RegUnLoadKeyA(HKLM, "Shared"), 0);
    CHECK(hand_writes > before);   /* written by the service, through the handed files */
    CHECK(!key_exists(HKLM, "Shared"));
    CODE(RegLoadKeyA(HKLM, "Shared", at("shared.dat")), 0);
    CHECK(text_is(HKLM, "Shared\\FromOther", "x", "2"));
    CODE(RegUnLoadKeyA(HKLM, "Shared"), 0);
    /* a client that exits with a staged image releases it */
    k = create(HKLM, "Software\\XF5");
    CODE(raw(client, W32R_HIVE, k, "", W32R_HIVE_SAVE, 0, NULL, 0).error, 0);
    CHECK(server.stages[0].bytes || server.stages[1].bytes);
    RegCloseKey(k);
    wr_exit(&server, client);
    for (unsigned i = 0; i < W32R_HIVE_STAGES; i++) CHECK(!server.stages[i].bytes);
    CHECK(!leftovers());
    stop();
}

/* Atomic files. RegSaveKey: a failed write leaves no file and no
 * temporary. A loaded hive (round 3, the NT order): its log record is
 * written and flushed before the hive is written in place, so a write of the
 * hive cut by a full disk or a crash is completed from the log at the next
 * load, and a cut log record leaves the hive as it was (the next load cuts
 * the record). A log that cannot be opened is left out, as NT tolerates. */
static size_t file_bytes(const char *p, uint8_t *b, size_t cap)
{
    FILE *f = fopen(p, "rb"); CHECK(f); size_t n = fread(b, 1, cap, f); fclose(f); return n;
}
static uint32_t crc32_of(const uint8_t *p, size_t n)   /* an independent CRC-32 (IEEE, reflected) */
{
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xedb88320u : c >> 1; }
    return ~c;
}
static uint32_t u32_at(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
/* The hive log's record (hive.inc): 0 when empty or torn, else the image's length. */
static size_t log_record(const char *log, uint8_t *b, size_t cap)
{
    size_t n = file_bytes(log, b, cap);
    if (n < 32 || memcmp(b, "CIUKIHLG", 8) || u32_at(b + 8) != 1 || u32_at(b + 28) != crc32_of(b, 28)) return 0;
    size_t length = u32_at(b + 12);
    return n >= 32 + length && u32_at(b + 16) == crc32_of(b + 32, length) ? length : 0;
}
static void atomic(void)
{
    static uint8_t original[1 << 16], now[1 << 16], log[1 << 17], valid_log[1 << 17];
    start(at("store"), 0);
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b");
    writes = 0; fail_write = 1;
    CODE(RegSaveKeyA(k, at("new.dat"), NULL), 112);
    fail_write = 0;
    CHECK(!exists(at("new.dat")) && !leftovers());
    CODE(RegSaveKeyA(k, at("new.dat"), NULL), 0);
    RegCloseKey(k);
    size_t n = file_bytes(at("new.dat"), original, sizeof(original));
    CODE(RegLoadKeyA(HKLM, "Atom", at("new.dat")), 0);
    CHECK(exists(at("new.dat.LOG")) && size_of(at("new.dat.LOG")) == 0);   /* NT: <file>.LOG, created */
    uint32_t a = create(HKLM, "Atom\\Changed"); RegCloseKey(a);
    /* the hive's own write is cut (disk full) after its log record: the unload
     * fails and the hive stays loaded with its change; the log holds it all */
    hand_cut = HAND_CUT_HIVE;
    CODE(RegUnLoadKeyA(HKLM, "Atom"), 1016);
    CHECK(hand_cut == HAND_CUT_NONE && key_exists(HKLM, "Atom\\Changed"));
    size_t logged = log_record(at("new.dat.LOG"), log, sizeof(log));
    CHECK(logged > 0);
    memcpy(valid_log, log, 32 + logged);
    CHECK(file_bytes(at("new.dat"), now, sizeof(now)) >= logged / 2 && memcmp(now, log + 32, logged / 2) == 0);   /* torn */
    /* killed now: the next load completes the cut write from the log */
    killed();
    start(at("store"), 0);
    CHECK(!key_exists(HKLM, "Atom"));   /* never in a record: nothing to mount */
    CODE(RegLoadKeyA(HKLM, "Atom", at("new.dat")), 0);
    CHECK(key_exists(HKLM, "Atom\\Changed"));
    CHECK(size_of(at("new.dat.LOG")) == 0);
    CHECK(file_bytes(at("new.dat"), now, sizeof(now)) == logged && !memcmp(now, log + 32, logged));
    CODE(RegUnLoadKeyA(HKLM, "Atom"), 0);
    /* the log record itself is cut (a crash while it is written): the hive
     * file is as it was, and the next load cuts the torn record */
    CODE(RegLoadKeyA(HKLM, "Atom", at("new.dat")), 0);
    a = create(HKLM, "Atom\\Second"); RegCloseKey(a);
    size_t kept = file_bytes(at("new.dat"), original, sizeof(original));
    hand_cut = HAND_CUT_LOG;
    CODE(RegUnLoadKeyA(HKLM, "Atom"), 1016);
    CHECK(hand_cut == HAND_CUT_NONE && size_of(at("new.dat.LOG")) > 0 && !log_record(at("new.dat.LOG"), log, sizeof(log)));
    CHECK(file_bytes(at("new.dat"), now, sizeof(now)) == kept && !memcmp(now, original, kept));
    killed();
    start(at("store"), 0);
    CODE(RegLoadKeyA(HKLM, "Atom", at("new.dat")), 0);
    CHECK(key_exists(HKLM, "Atom\\Changed") && !key_exists(HKLM, "Atom\\Second"));
    CHECK(size_of(at("new.dat.LOG")) == 0);
    /* a failed write, then a good one: unloaded with both changes */
    a = create(HKLM, "Atom\\Third"); RegCloseKey(a);
    hand_cut = HAND_CUT_HIVE;
    CODE(RegUnLoadKeyA(HKLM, "Atom"), 1016);
    CODE(RegUnLoadKeyA(HKLM, "Atom"), 0);
    CHECK(size_of(at("new.dat.LOG")) == 0);
    CODE(RegLoadKeyA(HKLM, "Atom", at("new.dat")), 0);
    CHECK(key_exists(HKLM, "Atom\\Changed") && key_exists(HKLM, "Atom\\Third"));
    CODE(RegUnLoadKeyA(HKLM, "Atom"), 0);
    /* a new hive file supersedes a log left under its name by an earlier
     * file (NT CmpOpenHiveFiles): RegSaveKey removes it, so the next load
     * does not recover that record into the new file */
    {
        FILE *f = fopen(at("fresh.dat.LOG"), "wb"); CHECK(f); CHECK(fwrite(valid_log, 1, 32 + logged, f) == 32 + logged); fclose(f);
        CHECK(log_record(at("fresh.dat.LOG"), log, sizeof(log)) == logged);   /* a valid record of another hive */
        k = create(HKLM, "Software\\Fresh"); set_text(k, "fresh", "yes");
        CODE(RegSaveKeyA(k, at("fresh.dat"), NULL), 0); RegCloseKey(k);
        CHECK(!exists(at("fresh.dat.LOG")));
        CODE(RegLoadKeyA(HKLM, "Fresh", at("fresh.dat")), 0);
        CHECK(text_is(HKLM, "Fresh", "fresh", "yes") && !key_exists(HKLM, "Fresh\\Changed"));
        CODE(RegUnLoadKeyA(HKLM, "Fresh"), 0);
    }
    /* a log that cannot be opened (a folder of that name): the hive loads
     * without one and is written in place */
    CHECK(!unlink(at("new.dat.LOG")) && !mkdir(at("new.dat.LOG"), 0700));
    CODE(RegLoadKeyA(HKLM, "Atom", at("new.dat")), 0);
    a = create(HKLM, "Atom\\NoLog"); RegCloseKey(a);
    CODE(RegUnLoadKeyA(HKLM, "Atom"), 0);
    CODE(RegLoadKeyA(HKLM, "Atom", at("new.dat")), 0);
    CHECK(key_exists(HKLM, "Atom\\NoLog"));
    CODE(RegUnLoadKeyA(HKLM, "Atom"), 0);
    CHECK(!rmdir(at("new.dat.LOG")));
    (void)n;
    CHECK(!leftovers());
    stop();
}

/* The CiukiOS role model on the SYSTEM broker's secured service. */
static void subject(uint32_t uid, int admin)
{
    server.subject.uid = uid; server.subject.group_count = 1; server.subject.groups[0] = admin ? 544 : 545;
}
static void secure(void)
{
    start(at("store"), 1);
    subject(1000, 1);
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b");
    CODE(RegSaveKeyA(k, at("machine.dat"), NULL), 0); RegCloseKey(k);
    /* a Standard user reads HKLM (RegSaveKey needs no privilege on 9x) */
    subject(1001, 0); client = 11;
    CODE(RegOpenKeyExA(HKLM, "Software\\XF5", 0, 0x20019, &k), 0);
    CODE(RegSaveKeyA(k, at("standard.dat"), NULL), 0); RegCloseKey(k);
    /* ... but only an administrator loads under HKEY_LOCAL_MACHINE */
    CODE(RegLoadKeyA(HKLM, "Machine", at("machine.dat")), 5);
    CHECK(!key_exists(HKLM, "Machine"));
    /* a Standard user loads its own hive under HKEY_USERS */
    CODE(RegLoadKeyA(HKU, "Mine", at("standard.dat")), 0);
    CHECK(text_is(HKU, "Mine", "a", "b"));
    k = create(HKU, "Mine\\Edited"); RegCloseKey(k);
    /* another Standard user neither reads nor unloads it */
    subject(1002, 0); client = 12;
    CHECK(!key_exists(HKU, "Mine"));
    CODE(RegUnLoadKeyA(HKU, "Mine"), 5);
    CODE(RegReplaceKeyA(HKU, "Mine", at("machine.dat"), at("x.dat")), 5);
    /* an administrator reads it but does not write it back to its loader's path */
    subject(1000, 1); client = 10;
    CHECK(key_exists(HKU, "Mine\\Edited"));
    CODE(RegUnLoadKeyA(HKU, "Mine"), 5);
    CODE(RegLoadKeyA(HKLM, "Machine", at("machine.dat")), 0);
    /* a Standard user reads an HKLM hive and cannot change or unload it */
    subject(1001, 0); client = 11;
    CHECK(text_is(HKLM, "Machine", "a", "b"));
    CODE(RegCreateKeyExA(HKLM, "Machine\\No", 0, NULL, 0, 0xf003f, NULL, &k, NULL), 5);
    CODE(RegUnLoadKeyA(HKLM, "Machine"), 5);
    CODE(RegReplaceKeyA(HKLM, NULL, at("machine.dat"), at("x.dat")), 5);
    CHECK(!exists(at("x.dat")));
    CODE(RegUnLoadKeyA(HKU, "Mine"), 0);
    subject(1000, 1); client = 10;
    CODE(RegUnLoadKeyA(HKLM, "Machine"), 0);
    /* the Standard user's change reached its file */
    CODE(RegLoadKeyA(HKLM, "Again", at("standard.dat")), 0);
    CHECK(key_exists(HKLM, "Again\\Edited"));
    CODE(RegUnLoadKeyA(HKLM, "Again"), 0);
    CHECK(!leftovers());
    stop();
}

/* RegReplaceKey: the machine hive at the next start, a loaded hive by rename. */
static void replace(void)
{
    start(at("store"), 0);
    uint32_t k = create(HKLM, "Software\\OldMarker"); set_text(k, "v", "old"); RegCloseKey(k);
    k = create(HKLM, "Software\\NewMarker"); set_text(k, "v", "new"); RegCloseKey(k);
    /* Trusted broker metadata, saved into the caller's replacement too.
     * Ordinary whole-hive replacement must relinquish the old claim and
     * must not import the image's copy, even if its bytes are identical. */
    struct wr_key *software=wr_walk(&server,0,"Software"),*ciukios=wr_child(&server,software,"CiukiOS");CHECK(software);
    if(!ciukios) ciukios=wr_add_key(&server,software,"CiukiOS",0);CHECK(ciukios);
    struct wr_key *packs=wr_add_key(&server,ciukios,"DriverPacks",0);CHECK(packs);
    struct wr_key *metadata=wr_add_key(&server,packs,"Ownership",0);CHECK(metadata);
    struct { uint32_t version,size;struct ndp_reg_object object;uint8_t owner[32]; } claim={.version=1,.owner={1}};
    claim.size=sizeof(claim);claim.object.root=NDP_HKLM;claim.object.kind=NDP_OBJECT_VALUE;
    strcpy(claim.object.key,"Software\\OldMarker");strcpy(claim.object.name,"v");
    CODE(wr_put(&server,metadata,"00000000",3,&claim,sizeof(claim)),0);
    /* the new machine hive: the current one with OldMarker removed */
    CODE(RegSaveKeyA(HKLM, at("system.new"), NULL), 0);
    CODE(RegLoadKeyA(HKLM, "Edit", at("system.new")), 0);
    CODE(RegDeleteKeyA(HKLM, "Edit\\Software\\OldMarker"), 0);
    CODE(RegUnLoadKeyA(HKLM, "Edit"), 0);
    CODE(RegDeleteKeyA(HKLM, "Software\\NewMarker"), 0);
    /* a bad new file is refused and leaves no backup */
    FILE *f = fopen(at("bad.dat"), "wb"); CHECK(f); for (int i = 0; i < 100; i++) fputc('x', f); fclose(f);
    CODE(RegReplaceKeyA(HKLM, "Software", at("bad.dat"), at("system.old")), 1009);
    CHECK(!exists(at("system.old")));
    CODE(RegReplaceKeyA(HKLM, "Software", at("system.new"), at("system.old")), 0);   /* walks up to the hive root */
    CHECK(exists(at("system.old")));
    CODE(RegReplaceKeyA(HKLM, NULL, at("system.new"), at("system.old")), 183);    /* the backup is a new file */
    /* nothing changes before the next start */
    CHECK(text_is(HKLM, "Software\\OldMarker", "v", "old"));
    CHECK(!key_exists(HKLM, "Software\\NewMarker"));
    stop();
    char record[700]; snprintf(record, sizeof(record), "%s/SYSTEM.NEW", at("store"));
    CHECK(size_of(record) > 16);
    start(at("store"), 0);
    CHECK(!key_exists(HKLM, "Software\\OldMarker"));
    CHECK(text_is(HKLM, "Software\\NewMarker", "v", "new"));
    CHECK(!key_exists(HKLM,WR_RESERVED_DRIVER_PACKS));
    CHECK(size_of(record) == 0);
    stop();
    /* the replacement persisted through the commit */
    start(at("store"), 0);
    CHECK(text_is(HKLM, "Software\\NewMarker", "v", "new"));
    /* the backup holds the hive as it was before */
    CODE(RegLoadKeyA(HKLM, "Before", at("system.old")), 0);
    CHECK(text_is(HKLM, "Before\\Software\\OldMarker", "v", "old"));
    CODE(RegUnLoadKeyA(HKLM, "Before"), 0);
    stop();
    /* a torn record is ignored, logged and cleared */
    f = fopen(record, "wb"); CHECK(f); fputs("CIUKIREP", f); for (int i = 0; i < 40; i++) fputc(1, f); fclose(f);
    start(at("store"), 0);
    CHECK(text_is(HKLM, "Software\\NewMarker", "v", "new"));
    CHECK(size_of(record) == 0);
    /* a loaded hive: its file becomes the backup, the new file takes its name */
    k = create(HKLM, "Software\\Loaded"); set_text(k, "gen", "1"); CODE(RegSaveKeyA(k, at("loaded.dat"), NULL), 0);
    set_text(k, "gen", "2"); CODE(RegSaveKeyA(k, at("loaded2.dat"), NULL), 0); RegCloseKey(k);
    CODE(RegLoadKeyA(HKLM, "L", at("loaded.dat")), 0);
    CODE(RegReplaceKeyA(HKLM, "L", at("loaded2.dat"), at("loaded.bak")), 0);
    CHECK(!exists(at("loaded2.dat")) && exists(at("loaded.bak")));
    CHECK(text_is(HKLM, "L", "gen", "1"));          /* the loaded keys are unchanged */
    k = create(HKLM, "L\\After"); RegCloseKey(k);   /* ... and write back to the backup */
    CODE(RegUnLoadKeyA(HKLM, "L"), 0);
    CODE(RegLoadKeyA(HKLM, "L", at("loaded.dat")), 0);
    CHECK(text_is(HKLM, "L", "gen", "2") && !key_exists(HKLM, "L\\After"));
    CODE(RegUnLoadKeyA(HKLM, "L"), 0);
    CODE(RegLoadKeyA(HKLM, "L", at("loaded.bak")), 0);
    CHECK(text_is(HKLM, "L", "gen", "1") && key_exists(HKLM, "L\\After"));
    CODE(RegUnLoadKeyA(HKLM, "L"), 0);
    CHECK(!leftovers());
    stop();
}

/* Round 2, lead decision 2: RegSaveKey's new file has the Windows 95/98
 * attributes (archive, hidden, read-only, system); a write-back keeps the
 * file's attributes, and its read-only backup name is still removed. */
static int remove_file(const char *p)   /* as a 9x program deletes a read-only file */
{
    WCHAR w[700]; size_t i = 0; for (; p[i] && i < 699; i++) w[i] = (uint8_t)p[i]; w[i] = 0;
    return SetFileAttributesW(w, 0x80) && DeleteFileW(w);
}
static uint32_t attributes_at(const char *p) { return attributes_of(p); }
static void attributes(void)
{
    start(at("store"), 0);
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b");
    CODE(RegSaveKeyA(k, at("saved.dat"), NULL), 0);
    CODE(attributes_at(at("saved.dat")), 0x27);
    CODE(RegSaveKeyA(k, at("saved.dat"), NULL), 1016);    /* still the 9x code for an existing file */
    WCHAR w[700]; { const char *p = at("saved.dat"); size_t i = 0; for (; p[i]; i++) w[i] = (uint8_t)p[i]; w[i] = 0; }
    CODE(DeleteFileW(w), 0); CODE(GetLastError(), 5);    /* read-only: a 9x program clears it first */
    CODE(RegLoadKeyA(HKLM, "Attr", at("saved.dat")), 0);  /* a read-only hive file loads */
    uint32_t c = create(HKLM, "Attr\\Changed"); RegCloseKey(c);
    CODE(RegUnLoadKeyA(HKLM, "Attr"), 0);
    CODE(attributes_at(at("saved.dat")), 0x27);          /* the write-back keeps them */
    CHECK(!leftovers());                                   /* the read-only backup name was removed */
    CODE(RegLoadKeyA(HKLM, "Attr", at("saved.dat")), 0);
    CHECK(key_exists(HKLM, "Attr\\Changed"));
    CODE(RegUnLoadKeyA(HKLM, "Attr"), 0);
    /* a plain file keeps its plain attribute through a write-back */
    CHECK(remove_file(at("saved.dat")));
    CODE(RegSaveKeyA(k, at("plain.dat"), NULL), 0);
    WCHAR plain[700]; { const char *p = at("plain.dat"); size_t i = 0; for (; p[i]; i++) plain[i] = (uint8_t)p[i]; plain[i] = 0; }
    CHECK(SetFileAttributesW(plain, 0x20));
    CODE(RegLoadKeyA(HKLM, "Plain", at("plain.dat")), 0);
    c = create(HKLM, "Plain\\Changed"); RegCloseKey(c);
    CODE(RegUnLoadKeyA(HKLM, "Plain"), 0);
    CODE(attributes_at(at("plain.dat")), 0x20);
    /* RegReplaceKey's backup copy is not a RegSaveKey file: as created */
    CODE(RegSaveKeyA(HKLM, at("system.new"), NULL), 0);
    CODE(RegReplaceKeyA(HKLM, NULL, at("system.new"), at("system.old")), 0);
    CODE(attributes_at(at("system.old")), 0x20);
    RegCloseKey(k);
    CHECK(!leftovers());
    stop();
}

/* Round 2, lead decision 4: a changed loaded hive survives a killed broker.
 * The secured service (the SYSTEM broker's registry) runs in a child
 * process that is killed with SIGKILL after the lazy commit; round 3: that
 * commit also wrote the hive files through the handed descriptors; the
 * next start in the same boot mounts the loaded hives again, and the
 * owner's RegLoadKey adopts one (handing the files again) or its
 * RegUnLoadKey hands them to write it. */
static void set_now(uint64_t now) { server.now = now; }
static void copy_file(const char *from, const char *to)
{
    char command[1600]; snprintf(command, sizeof(command), "cp '%s' '%s'", from, to); CHECK(!system(command));
}
static void persist_child(void)
{
    start(at("store"), 1);
    subject(1000, 1); client = 10;
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b"); RegCloseKey(k);
    CODE(RegSaveKeyA(HKLM, at("machine.dat"), NULL), 0);   /* the whole machine hive: a large hive */
    k = create(HKLM, "Software\\XF5"); CODE(RegSaveKeyA(k, at("user.dat"), NULL), 0); RegCloseKey(k);
    CODE(wr_flush(&server), 0);
    /* an administrator's HKLM hive and a Standard user's HKU hive */
    set_now(1000);
    CODE(RegLoadKeyA(HKLM, "KeptM", at("machine.dat")), 0);
    k = create(HKLM, "KeptM\\Committed"); set_text(k, "v", "machine"); RegCloseKey(k);
    subject(1001, 0); client = 11;
    CODE(RegLoadKeyA(HKU, "Kept", at("user.dat")), 0);
    k = create(HKU, "Kept\\Committed"); set_text(k, "v", "user"); set_dword(k, "n", 42); RegCloseKey(k);
    CODE(RegLoadKeyA(HKU, "Clean", at("machine.dat")), 32);   /* in use */
    /* the lazy rule: nothing before 2000 ms after the first change ... */
    CHECK(wr_hive_deadline(&server) == 3000);
    CODE(wr_tick(&server, 2999), 0);
    char record[700]; snprintf(record, sizeof(record), "%s/System/Security/Registry/Machine/LOADED.CRG.0", at("store"));
    CHECK(!exists(record));
    /* ... and while requests flow, until 2000 ms after the last one */
    set_now(2500); CHECK(key_exists(HKU, "Kept\\Committed"));
    CHECK(wr_hive_deadline(&server) == 4500);
    CODE(wr_tick(&server, 4499), 0); CHECK(!exists(record));
    CODE(wr_tick(&server, 4500), 0); CHECK(exists(record));
    CHECK(wr_hive_deadline(&server) == UINT64_MAX);
    /* round 3: the lazy commit wrote the hive files too */
    copy_file(at("user.dat"), at("user-lazy.dat"));
    /* a later change, never committed */
    set_now(5000);
    k = create(HKU, "Kept\\Lost"); RegCloseKey(k);
    fflush(NULL);
    raise(SIGKILL);
}
static void persist(void)
{
    pid_t child = fork(); CHECK(child >= 0);
    if (!child) { persist_child(); _exit(3); }
    int status = 0; CHECK(waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    char machine[700]; snprintf(machine, sizeof(machine), "%s/System/Security/Registry/Machine", at("store"));
    char record[800]; snprintf(record, sizeof(record), "%s/LOADED.CRG.0", machine);
    char slot1[800]; snprintf(slot1, sizeof(slot1), "%s/LOADED.CRG.1", machine);
    CHECK(exists(record) && !exists(slot1));
    copy_file(record, at("killed.crg"));       /* the independent parser reads it (python) */
    copy_file(at("user.dat"), at("user-before.dat"));
    /* the next start: both hives are back with the committed change only */
    start(at("store"), 1);
    subject(1000, 1); client = 10;
    CHECK(text_is(HKLM, "KeptM\\Committed", "v", "machine"));
    subject(1001, 0); client = 11;
    CHECK(text_is(HKU, "Kept\\Committed", "v", "user"));
    CHECK(!key_exists(HKU, "Kept\\Lost"));
    /* still the loader's: another Standard user neither reads nor unloads it */
    subject(1002, 0); client = 12;
    CHECK(!key_exists(HKU, "Kept"));
    CODE(RegUnLoadKeyA(HKU, "Kept"), 5);
    CODE(RegLoadKeyA(HKU, "Kept", at("user.dat")), 183);   /* not the owner: no adoption */
    CHECK(!server.files[0].file && !server.files[1].file);   /* restored without files */
    /* the owner's program loads the same file again: it adopts the hive */
    subject(1001, 0); client = 11;
    CODE(RegLoadKeyA(HKU, "Other", at("user.dat")), 32);
    CODE(RegLoadKeyA(HKU, "Kept", at("user.dat")), 0);
    CHECK(text_is(HKU, "Kept\\Committed", "v", "user"));
    CODE(RegLoadKeyA(HKU, "Kept", at("user.dat")), 183);   /* adopted once */
    CODE(RegUnLoadKeyA(HKU, "Kept"), 0);                   /* written to its file now */
    copy_file(at("user.dat"), at("user-after.dat"));
    CODE(RegLoadKeyA(HKU, "Again", at("user.dat")), 0);
    CHECK(text_is(HKU, "Again\\Committed", "v", "user"));
    CODE(RegUnLoadKeyA(HKU, "Again"), 0);
    /* an administrator unloads the recovered HKLM hive without reloading it:
     * the service answers "hand the files" and the client opens them again */
    subject(1000, 1); client = 10;
    unsigned handed_before = hand_requests;
    CODE(RegUnLoadKeyA(HKLM, "KeptM"), 0);
    CHECK(hand_requests == handed_before + 1);
    CHECK(!leftovers());
    /* the record no longer names them: a restart mounts nothing */
    stop();
    start(at("store"), 1);
    subject(1000, 1); client = 10;
    CHECK(!key_exists(HKLM, "KeptM"));
    /* an orderly stop (wr_flush: RegFlushKey, shutdown) commits a change at once */
    CODE(RegLoadKeyA(HKLM, "Flushed", at("machine.dat")), 0);
    uint32_t k = create(HKLM, "Flushed\\AtStop"); RegCloseKey(k);
    stop();
    start(at("store"), 1);
    subject(1000, 1); client = 10;
    CHECK(key_exists(HKLM, "Flushed\\AtStop"));
    /* RegFlushKey commits it too; then a torn newer slot falls back to the older one */
    k = create(HKLM, "Flushed\\Second"); CODE(RegFlushKey(k), 0); RegCloseKey(k);
    uint64_t newer = server.loaded.sequence; unsigned slot = server.loaded.slot;
    CHECK(newer >= 2);
    killed();   /* no commit */
    char torn[800]; snprintf(torn, sizeof(torn), "%s/LOADED.CRG.%u", machine, slot);
    FILE *f = fopen(torn, "r+b"); CHECK(f); CHECK(!fseek(f, 40, SEEK_SET)); fputc('X', f); fclose(f);
    start(at("store"), 1);
    subject(1000, 1); client = 10;
    CHECK(server.loaded.sequence == newer - 1);
    CHECK(key_exists(HKLM, "Flushed\\AtStop") && !key_exists(HKLM, "Flushed\\Second"));
    CODE(RegUnLoadKeyA(HKLM, "Flushed"), 0);
    CHECK(!leftovers());
    killed();   /* killed right after the unload: the record already dropped it */
    start(at("store"), 1);
    CHECK(!key_exists(HKLM, "Flushed"));
    stop();
}

/* Round 3, lead decision 1: a program that never unloads its hive keeps
 * its changes. The service writes the hive through the handed files by the
 * lazy rule and at a clean shutdown (wr_flush); after a new boot the hive
 * is not mounted (decision 2) and its file holds every committed change. */
static void lazy(void)
{
    start(at("store"), 1);
    subject(1000, 1); client = 10;
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b");
    CODE(RegSaveKeyA(k, at("program.dat"), NULL), 0); RegCloseKey(k);
    CODE(wr_flush(&server), 0);
    copy_file(at("program.dat"), at("lazy-0.dat"));
    subject(1001, 0); client = 11;   /* a Standard user's program */
    set_now(1000);
    CODE(RegLoadKeyA(HKU, "Prog", at("program.dat")), 0);
    k = create(HKU, "Prog\\Lazy"); set_text(k, "v", "1"); RegCloseKey(k);
    CODE(wr_tick(&server, 2999), 0);
    copy_file(at("program.dat"), at("lazy-1.dat"));   /* not yet */
    CODE(wr_tick(&server, 3000), 0);
    copy_file(at("program.dat"), at("lazy-2.dat"));   /* the lazy write, through the handed file */
    set_now(4000);
    k = create(HKU, "Prog\\AtShutdown"); set_text(k, "v", "2"); RegCloseKey(k);
    stop();   /* a clean shutdown: wr_flush, then the service ends; never unloaded */
    copy_file(at("program.dat"), at("lazy-3.dat"));
    boot = 8;   /* the next boot */
    start(at("store"), 1);
    subject(1001, 0); client = 11;
    CHECK(!key_exists(HKU, "Prog"));
    CODE(RegLoadKeyA(HKU, "Prog", at("program.dat")), 0);
    CHECK(text_is(HKU, "Prog\\Lazy", "v", "1") && text_is(HKU, "Prog\\AtShutdown", "v", "2"));
    CODE(RegUnLoadKeyA(HKU, "Prog"), 0);
    stop();
    boot = 7;
}

/* Round 3, lead decision 1: the service writes the file the loading
 * process opened. Another program that moves that file away and puts a
 * decoy at its path after the load does not redirect the write. */
static void swap(void)
{
    start(at("store"), 1);
    subject(1000, 1); client = 10;
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b");
    CODE(RegSaveKeyA(k, at("swap.dat"), NULL), 0); RegCloseKey(k);
    subject(1001, 0); client = 11;
    set_now(1000);
    CODE(RegLoadKeyA(HKU, "Swap", at("swap.dat")), 0);
    CHECK(!rename(at("swap.dat"), at("moved.dat")));
    FILE *f = fopen(at("swap.dat"), "wb"); CHECK(f); fputs("DECOY: not a hive, never written by the service", f); fclose(f);
    copy_file(at("swap.dat"), at("decoy.dat"));
    k = create(HKU, "Swap\\AfterSwap"); set_text(k, "v", "lazy"); RegCloseKey(k);
    CODE(wr_tick(&server, 3000), 0);   /* the lazy write */
    copy_file(at("moved.dat"), at("moved-lazy.dat"));
    k = create(HKU, "Swap\\AtUnload"); RegCloseKey(k);
    CODE(RegUnLoadKeyA(HKU, "Swap"), 0);   /* the unload's write */
    stop();
}

/* Round 3, lead decision 2: the loaded hives come back after a restart of
 * the service in the same boot, never after a new boot (Windows has no
 * loaded hive after a restart); an unknown boot (0) keeps round 2's rule. */
static void boot_identity(void)
{
    boot = 7;
    start(at("store"), 1);
    subject(1000, 1); client = 10;
    uint32_t k = create(HKLM, "Software\\XF5"); set_text(k, "a", "b");
    CODE(RegSaveKeyA(k, at("boot.dat"), NULL), 0); RegCloseKey(k);
    CODE(RegLoadKeyA(HKLM, "BootM", at("boot.dat")), 0);
    k = create(HKLM, "BootM\\Changed"); RegCloseKey(k);
    CODE(wr_flush(&server), 0);   /* the record of boot 7 */
    killed();
    start(at("store"), 1);   /* a restart of the service, same boot */
    CHECK(key_exists(HKLM, "BootM\\Changed"));
    killed();
    boot = 8;   /* a new boot */
    start(at("store"), 1);
    CHECK(!key_exists(HKLM, "BootM"));
    char record[800]; snprintf(record, sizeof(record), "%s/System/Security/Registry/Machine/LOADED.CRG.%u", at("store"), server.loaded.slot);
    copy_file(record, at("boot-dropped.crg"));   /* the cleared record (python) */
    killed();
    boot = 7;   /* the cleared record mounts nothing, whatever the boot */
    start(at("store"), 1);
    CHECK(!key_exists(HKLM, "BootM"));
    subject(1000, 1); client = 10;
    CODE(RegLoadKeyA(HKLM, "BootM", at("boot.dat")), 0);
    CHECK(key_exists(HKLM, "BootM\\Changed"));   /* the file had it */
    CODE(wr_flush(&server), 0);
    killed();
    boot = 0;   /* the kernel cannot say: restored, as in round 2 */
    start(at("store"), 1);
    CHECK(key_exists(HKLM, "BootM"));
    subject(1000, 1); client = 10;
    CODE(RegUnLoadKeyA(HKLM, "BootM"), 0);
    stop();
    boot = 7;
}

int main(int argc, char **argv)
{
    CHECK(argc >= 3); snprintf(dir, sizeof(dir), "%s", argv[2]);
    hand.fd[0] = hand.fd[1] = -1;
    CHECK(!mkdir(at("store"), 0700) || errno == EEXIST);
    char machine[700]; snprintf(machine, sizeof(machine), "%s/System/Security/Registry/Machine", at("store"));
    char command[800]; snprintf(command, sizeof(command), "mkdir -p '%s'", machine); CHECK(!system(command));
    fds_at_start = open_fds();
    if (!strcmp(argv[1], "wine")) wine_cases();
    else if (!strcmp(argv[1], "errors")) errors();
    else if (!strcmp(argv[1], "roundtrip")) roundtrip();
    else if (!strcmp(argv[1], "import")) { CHECK(argc == 4); import(argv[3]); }
    else if (!strcmp(argv[1], "import-error")) { CHECK(argc == 4); import_error(argv[3]); }
    else if (!strcmp(argv[1], "concurrent")) concurrent();
    else if (!strcmp(argv[1], "atomic")) atomic();
    else if (!strcmp(argv[1], "secure")) secure();
    else if (!strcmp(argv[1], "replace")) replace();
    else if (!strcmp(argv[1], "attributes")) attributes();
    else if (!strcmp(argv[1], "persist")) persist();
    else if (!strcmp(argv[1], "lazy")) lazy();
    else if (!strcmp(argv[1], "swap")) swap();
    else if (!strcmp(argv[1], "boot")) boot_identity();
    else CHECK(0);
    printf("registry hive %s checks=%u PASS\n", argv[1], checks);
    return 0;
}
