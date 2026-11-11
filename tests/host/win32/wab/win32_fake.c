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
LONG W32API RegOpenKeyExA(DWORD key, const char *path, DWORD options, DWORD access, DWORD *out)
{ (void)key; (void)path; (void)options; (void)access; (void)out; return 2; }
LONG W32API RegQueryValueExA(DWORD key, const char *name, void *reserved, DWORD *type, void *data, DWORD *n)
{ (void)key; (void)name; (void)reserved; (void)type; (void)data; (void)n; return 2; }
LONG W32API RegCloseKey(DWORD key) { (void)key; return 0; }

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
