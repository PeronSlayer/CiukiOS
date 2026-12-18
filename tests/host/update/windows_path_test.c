/* fx-f9update item 3: `ciuki-update trust add E:\FIXTURE.CER` typed in the
 * Terminal printed "root=- / result=invalid error=22" in QEMU run bf180dbc.
 * The program receives the argument as typed and fopen()s it; the native C
 * runtime handed "E:\FIXTURE.CER" to the kernel, whose public path parser
 * refuses a colon or backslash with EINVAL (src/kernel/proc/posixpath.c
 * px_validate; posix-subset.md). This test runs:
 *   1. cu_windows_path (sdk/libciuki/windows_path.h): the respelling table;
 *   2. the C runtime's path wrappers of sdk/libciuki/posix.c (taken from the
 *      source) against a recording kernel with px_validate's character rule:
 *      every wrapper hands the kernel the native spelling, POSIX spellings
 *      pass unchanged (same pointer), drive-relative X:name stays EINVAL;
 *   3. trust_command of apps/update/update_main.c (taken from the source)
 *      with the run's CA in DER on drive E (the kernel maps /mnt/e to a host
 *      directory), its fopen going through the wrapper's open: "base" mode
 *      (the system call without the respelling, as on ca3fc9272) must print
 *      the QEMU record result=invalid error=22, "fixed" mode root=<sha256>
 *      result=ok error=0.
 * SPDX-License-Identifier: MIT */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "windows_path.h"

struct _reent { int _errno; };
struct _reent shim_reent;
enum { CIUKI_SYS_OPEN = 1, CIUKI_SYS_STAT, CIUKI_SYS_MKDIR, CIUKI_SYS_RMDIR, CIUKI_SYS_RENAME, CIUKI_SYS_UNLINK,
       CIUKI_SYS_CHDIR, CIUKI_SYS_GETCWD };
int native__open_r(struct _reent *, const char *, int, int);
int native__stat_r(struct _reent *, const char *, struct stat *);
int native_mkdir(const char *, unsigned);
int native_rmdir(const char *);
int native__rename_r(struct _reent *, const char *, const char *);
int native__unlink_r(struct _reent *, const char *);
int native__mkdir_r(struct _reent *, const char *, int);
int native_chdir(const char *);

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the recording kernel ---------------------------------------------------- */
static const char *kernel_cwd = "/Documents";
static const char *kernel_root;          /* host directory holding c/ and mnt/<letter>/ */
static unsigned kernel_calls;
static uintptr_t kernel_seen[2];
static char kernel_text[2][1100];

/* px_validate's character rule (posixpath.c): ':' or '\' in a component is EINVAL. */
static int kernel_valid(const char *p)
{
    if ((p[0] == '/' || p[0] == '\\') && (p[1] == '/' || p[1] == '\\') && p[2] != '/' && p[2] != '\\') return 0;   /* UNC */
    return strpbrk(p, ":\\") ? -EINVAL : 0;
}
static int host_spelling(const char *native, char *out, size_t cap)
{
    int n = !strncmp(native, "/mnt/", 5) ? snprintf(out, cap, "%s%s", kernel_root, native)
                                          : snprintf(out, cap, "%s/c%s", kernel_root, native);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
uint32_t shim_call(uint32_t n, uintptr_t b, uintptr_t c, uintptr_t d)
{
    if (n == CIUKI_SYS_GETCWD) {
        if (!kernel_cwd) return (uint32_t)-ENOENT;
        if (strlen(kernel_cwd) + 1 > (size_t)c) return (uint32_t)-ERANGE;
        strcpy((char *)b, kernel_cwd);
        return (uint32_t)strlen(kernel_cwd);
    }
    kernel_calls++;
    const char *paths[2] = {(const char *)b, n == CIUKI_SYS_RENAME ? (const char *)c : NULL};
    for (unsigned i = 0; i < 2; i++) {
        kernel_seen[i] = (uintptr_t)paths[i];
        kernel_text[i][0] = 0;
        if (!paths[i]) continue;
        snprintf(kernel_text[i], sizeof(kernel_text[i]), "%s", paths[i]);
        int e = kernel_valid(paths[i]);
        if (e) return (uint32_t)e;
    }
    if (n != CIUKI_SYS_OPEN || !kernel_root) return 0;
    char host[1400];
    int e = host_spelling(paths[0], host, sizeof(host));
    if (e) return (uint32_t)e;
    int fd = open(host, (int)c, (int)d);
    return fd < 0 ? (uint32_t)-errno : (uint32_t)fd;
}

/* ---- 1. the respelling table ----------------------------------------------- */
static int with_cwd(char *o, size_t cap)
{
    uint32_t r = shim_call(CIUKI_SYS_GETCWD, (uintptr_t)o, cap, 0);
    return r >= (uint32_t)-4095 ? (int)r : 0;
}
static void table(void)
{
    static const struct { const char *in, *cwd; int result; const char *out; } rows[] = {
        {"E:\\FIXTURE.CER", "/Documents", 1, "/mnt/e/FIXTURE.CER"},
        {"e:/x/y", "/Documents", 1, "/mnt/e/x/y"},
        {"E:\\dir\\\\sub\\", "/Documents", 1, "/mnt/e/dir/sub/"},
        {"C:\\CiukiOS\\Users\\CiukiUser", "/mnt/e", 1, "/CiukiOS/Users/CiukiUser"},
        {"c:/System/Settings/HOSTS", "/Documents", 1, "/System/Settings/HOSTS"},
        {"C:", "/mnt/e", 1, "/"},
        {"C:\\", "/mnt/e", 1, "/"},
        {"E:", "/Documents", 1, "/mnt/e"},
        {"E:\\", "/Documents", 1, "/mnt/e/"},
        {"A:\\SETUP.EXE", "/Documents", 1, "/mnt/a/SETUP.EXE"},
        {"\\Programs\\x", "/mnt/e/data", 1, "/mnt/e/Programs/x"},
        {"\\Programs\\x", "/Documents", 1, "/Programs/x"},
        {"\\Programs\\x", NULL, 1, "/Programs/x"},
        {"\\", "/mnt/d/a/b", 1, "/mnt/d/"},
        {"sub\\file.txt", "/Documents", 1, "sub/file.txt"},
        {"sub\\", "/Documents", 1, "sub/"},
        {"..\\up", "/Documents", 1, "../up"},
        {"/mnt/e\\x", "/Documents", 1, "/mnt/e/x"},
        {"/mnt/e/x", "/Documents", 0, NULL},
        {"rel/x", "/Documents", 0, NULL},
        {"x", "/Documents", 0, NULL},
        {"", "/Documents", 0, NULL},
        {"/", "/Documents", 0, NULL},
        {"\\\\server\\share\\f", "/Documents", 0, NULL},
        {"//server/share/f", "/Documents", 0, NULL},
        {"\\\\?\\C:\\x", "/Documents", 0, NULL},
        {"zip:/a|b", "/Documents", 0, NULL},
        {"E:foo", "/mnt/e", -EINVAL, NULL},
        {"C:x", "/Documents", -EINVAL, NULL},
    };
    for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        char out[1040];
        kernel_cwd = rows[i].cwd;
        strcpy(out, "untouched");
        int r = cu_windows_path(rows[i].in, out, sizeof(out), NULL);
        if (rows[i].in[0] == '\\' && rows[i].in[1] != '\\')
            r = cu_windows_path(rows[i].in, out, sizeof(out), with_cwd);   /* \rest reads the current directory */
        CHECK(r == rows[i].result, "%s: result %d, expected %d", rows[i].in, r, rows[i].result);
        if (r == 1 && rows[i].out) CHECK(!strcmp(out, rows[i].out), "%s: %s, expected %s", rows[i].in, out, rows[i].out);
    }
    char longer[1200];
    memset(longer, 'a', sizeof(longer) - 1);
    longer[0] = 'E'; longer[1] = ':'; longer[2] = '\\'; longer[sizeof(longer) - 1] = 0;
    char out[1040];
    CHECK(cu_windows_path(longer, out, sizeof(out), NULL) == -ENAMETOOLONG, "over CIUKI_PATH_MAX: ENAMETOOLONG");
    kernel_cwd = "/Documents";
    printf("PASS windows path table (%u rows)\n", (unsigned)(sizeof(rows) / sizeof(rows[0])));
}
/* ---- 2. the C runtime's wrappers ---------------------------------------------- */
static void wrappers(void)
{
    kernel_root = NULL;
    kernel_cwd = "/mnt/e/data";
    struct stat st;
    unsigned count = 0;
#define WRAP(label, expr) do { \
        const char *in = "E:\\FIXTURE.CER"; kernel_calls = 0; shim_reent._errno = 0; \
        int r = (expr); \
        CHECK(r == 0 && kernel_calls == 1 && !strcmp(kernel_text[0], "/mnt/e/FIXTURE.CER"), \
              "%s(E:\\FIXTURE.CER): r=%d calls=%u kernel saw '%s'", label, r, kernel_calls, kernel_text[0]); \
        in = "/Programs/ciuki-update"; kernel_calls = 0; r = (expr); \
        CHECK(r == 0 && kernel_seen[0] == (uintptr_t)in, "%s(/Programs/...): the POSIX spelling is not passed unchanged", label); \
        in = "\\Programs\\x"; kernel_calls = 0; r = (expr); \
        CHECK(r == 0 && !strcmp(kernel_text[0], "/mnt/e/Programs/x"), "%s(\\Programs\\x): kernel saw '%s'", label, kernel_text[0]); \
        in = "E:foo"; kernel_calls = 0; shim_reent._errno = 0; r = (expr); \
        CHECK(r == -1 && kernel_calls == 0 && shim_reent._errno == EINVAL, \
              "%s(E:foo): r=%d calls=%u errno=%d", label, r, kernel_calls, shim_reent._errno); \
        count++; \
    } while (0)
    WRAP("open", native__open_r(&shim_reent, in, O_RDONLY, 0));
    WRAP("stat", native__stat_r(&shim_reent, in, &st));
    WRAP("mkdir", native_mkdir(in, 0755));
    WRAP("_mkdir_r", native__mkdir_r(&shim_reent, in, 0755));
    WRAP("rmdir", native_rmdir(in));
    WRAP("unlink", native__unlink_r(&shim_reent, in));
    WRAP("chdir", native_chdir(in));
    WRAP("rename (from)", native__rename_r(&shim_reent, in, "/x"));
    /* rename's target */
    kernel_calls = 0;
    int r = native__rename_r(&shim_reent, "/a", "E:\\B.TXT");
    CHECK(r == 0 && !strcmp(kernel_text[0], "/a") && !strcmp(kernel_text[1], "/mnt/e/B.TXT"),
          "rename(/a, E:\\B.TXT): kernel saw '%s' '%s'", kernel_text[0], kernel_text[1]);
    /* the system call as ca3fc9272 made it: the kernel refuses the Windows spelling */
    CHECK(shim_call(CIUKI_SYS_OPEN, (uintptr_t)"E:\\FIXTURE.CER", O_RDONLY, 0) == (uint32_t)-EINVAL,
          "the kernel model must refuse E:\\FIXTURE.CER with EINVAL (px_validate)");
    printf("PASS C runtime path wrappers (%u wrappers + rename target)\n", count);
}

/* ---- 3. ciuki-update trust add E:\FIXTURE.CER ---------------------------------- */
static int base_mode;
static FILE *native_fopen(const char *path, const char *mode)
{
    (void)mode;
    int fd;
    if (base_mode) {   /* ca3fc9272's _open_r: the path goes to the kernel as given */
        uint32_t r = shim_call(CIUKI_SYS_OPEN, (uintptr_t)path, O_RDONLY, 0);
        fd = r >= (uint32_t)-4095 ? -1 : (int)r;
        if (fd < 0) shim_reent._errno = -(int32_t)r;
    } else fd = native__open_r(&shim_reent, path, O_RDONLY, 0);
    if (fd < 0) { errno = shim_reent._errno; return NULL; }
    return fdopen(fd, "rb");
}
#define fopen native_fopen
#include "trust_store.h"
#include "trust_command.inc"

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "table")) { table(); wrappers(); return failures ? 1 : 0; }
    if (argc != 4 || (strcmp(argv[1], "base") && strcmp(argv[1], "fixed"))) {
        fprintf(stderr, "usage: windows-path table | base|fixed <kernel-root> <argument>\n");
        return 2;
    }
    base_mode = !strcmp(argv[1], "base");
    kernel_root = argv[2];
    kernel_cwd = "/CiukiOS/Users/CiukiUser/Documents";   /* the Terminal's cwd in bf180dbc */
    char *args[] = {"add", argv[3], NULL};
    setvbuf(stdout, NULL, _IONBF, 0);
    return trust_command(2, args);
}
