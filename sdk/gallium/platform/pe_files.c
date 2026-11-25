/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: POSIX descriptors (compat/pe/posix.h)
 * for the Gallium module, and the descriptors of the libdrm personality
 * (docs/design/gpu-platform-complete.md 7.4 amendment, PE profile).
 *
 * Mesa 21.3.9's winsys duplicate, inspect and close the DRM descriptor they
 * are given (radeon_drm_winsys.c:832-848, nouveau_drm_winsys.c:52-75,
 * vmw_screen.c:138-153: os_dupfd_cloexec = fcntl(F_DUPFD_CLOEXEC), fstat,
 * close; util/u_hash_table.c:57-90 keys screens by st_dev/st_ino/st_rdev).
 * msvcrt.dll has no fcntl and no device files, so the module's own
 * descriptor layer serves them:
 *  - descriptors below CG_PE_DRM_BASE are msvcrt's (_open/_read/_write/
 *    _close/_isatty/_fstat), passed through unchanged;
 *  - ciuki_pe_drm_descriptor() opens a DRM descriptor: a number at or above
 *    CG_PE_DRM_BASE naming one open description (an identity the
 *    personality maps to its display); fcntl(F_DUPFD[_CLOEXEC]) and dup give
 *    further numbers naming the same description; fstat reports a character
 *    device whose st_rdev is the DRM card's (major 226, minor 0, Linux's
 *    numbering) and whose st_ino names the description, so every duplicate
 *    has the same identity and different descriptions differ; close
 *    releases one number and the description with its last number. */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include "pthread.h"

#define CG_PE_DRM_BASE 0x4300
#define CG_PE_DRM_NUMBERS 64
#define CG_PE_DRM_DESCRIPTIONS 8

__declspec(dllimport) int __cdecl _open(const char *, int, ...);
__declspec(dllimport) int __cdecl _read(int, void *, unsigned);
__declspec(dllimport) int __cdecl _write(int, const void *, unsigned);
__declspec(dllimport) int __cdecl _close(int);
__declspec(dllimport) int __cdecl _isatty(int);
__declspec(dllimport) int __cdecl _chsize(int, long);

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int number_of[CG_PE_DRM_NUMBERS];  /* description + 1, 0 free */
static int references[CG_PE_DRM_DESCRIPTIONS];

static int drm_description(int fd) {
    if (fd < CG_PE_DRM_BASE || fd >= CG_PE_DRM_BASE + CG_PE_DRM_NUMBERS)
        return -1;
    return number_of[fd - CG_PE_DRM_BASE] - 1;
}
static int new_number(int description) {
    for (int i = 0; i < CG_PE_DRM_NUMBERS; i++)
        if (!number_of[i]) {
            number_of[i] = description + 1;
            references[description]++;
            return CG_PE_DRM_BASE + i;
        }
    errno = EMFILE;
    return -1;
}

/* A fresh DRM open description and its first number, or -1 (errno). */
int ciuki_pe_drm_descriptor(void) {
    pthread_mutex_lock(&lock);
    int fd = -1;
    for (int d = 0; d < CG_PE_DRM_DESCRIPTIONS; d++)
        if (!references[d]) {
            fd = new_number(d);
            break;
        }
    if (fd < 0 && errno != EMFILE)
        errno = ENFILE;
    pthread_mutex_unlock(&lock);
    return fd;
}

int open(const char *path, int flags, ...) {
    va_list ap;
    va_start(ap, flags);
    int mode = (flags & _O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    return _open(path, flags & ~O_CLOEXEC, mode);
}
ssize_t read(int fd, void *buffer, size_t bytes) {
    if (drm_description(fd) >= 0) {
        errno = EINVAL;  /* a DRM descriptor has no read(2) data here */
        return -1;
    }
    return _read(fd, buffer, (unsigned)bytes);
}
ssize_t write(int fd, const void *buffer, size_t bytes) {
    if (drm_description(fd) >= 0) {
        errno = EINVAL;
        return -1;
    }
    return _write(fd, buffer, (unsigned)bytes);
}
int close(int fd) {
    pthread_mutex_lock(&lock);
    int d = drm_description(fd);
    if (d >= 0) {
        number_of[fd - CG_PE_DRM_BASE] = 0;
        references[d]--;
        pthread_mutex_unlock(&lock);
        return 0;
    }
    pthread_mutex_unlock(&lock);
    if (fd >= CG_PE_DRM_BASE && fd < CG_PE_DRM_BASE + CG_PE_DRM_NUMBERS) {
        errno = EBADF;
        return -1;
    }
    return _close(fd);
}
static int duplicate(int fd) {
    pthread_mutex_lock(&lock);
    int d = drm_description(fd), r = -1;
    if (d >= 0)
        r = new_number(d);
    else
        errno = EBADF;
    pthread_mutex_unlock(&lock);
    return r;
}
/* msvcrt.dll exports no _dup (sdk/mesa/compat-pe/msvcrt-exports.json):
 * only DRM descriptors can be duplicated. */
int dup(int fd) { return duplicate(fd); }
int fcntl(int fd, int command, ...) {
    switch (command) {
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
        return duplicate(fd);
    case F_GETFD:
        return drm_description(fd) >= 0 ? FD_CLOEXEC : 0;
    case F_SETFD:
    case F_GETFL:
        return 0;
    default:
        errno = EINVAL;
        return -1;
    }
}
int fstat(int fd, struct stat *st) {
    int d = drm_description(fd);
    if (d >= 0) {
        memset(st, 0, sizeof(*st));
        st->st_mode = _S_IFCHR | 0666;
        st->st_dev = CG_PE_DRM_BASE;
        st->st_ino = (unsigned short)(d + 1);
        st->st_rdev = (226u << 8) | 0u; /* DRM card 0 (Linux major 226) */
        st->st_nlink = 1;
        return 0;
    }
    return _fstat(fd, (struct _stat *)st);
}
int isatty(int fd) { return drm_description(fd) >= 0 ? 0 : _isatty(fd); }
int ftruncate(int fd, long bytes) { return _chsize(fd, bytes); }

__declspec(dllimport) long __cdecl _lseek(int, long, int);
long lseek(int fd, long offset, int whence) {
    if (drm_description(fd) >= 0) {
        errno = ESPIPE;
        return -1;
    }
    return _lseek(fd, offset, whence);
}

/* ---- poll (compat/pe/sys/poll.h) ---------------------------------------- */
#include <sys/poll.h>
__declspec(dllimport) void __stdcall Sleep(unsigned long);
int poll(struct pollfd *fds, nfds_t count, int timeout) {
    int ready = 0;
    for (nfds_t i = 0; i < count; i++) {
        fds[i].revents = fds[i].fd < 0 ? 0 : POLLNVAL;  /* negative fd: ignored (POSIX) */
        ready += fds[i].revents != 0;
    }
    if (!ready && timeout > 0)
        Sleep((unsigned long)timeout);  /* nothing can become ready */
    return ready;
}

/* ---- anonymous memory mappings (compat/pe/sys/mman.h) ------------------ */
#include <sys/mman.h>
typedef unsigned long DWORD;
__declspec(dllimport) void *__stdcall VirtualAlloc(void *, size_t, DWORD, DWORD);
__declspec(dllimport) int __stdcall VirtualFree(void *, size_t, DWORD);
__declspec(dllimport) int __stdcall VirtualProtect(void *, size_t, DWORD, DWORD *);
#define CG_MEM_COMMIT 0x1000u
#define CG_MEM_RESERVE 0x2000u
#define CG_MEM_RELEASE 0x8000u
static DWORD page_protection(int prot) {
    if (prot & PROT_EXEC)
        return prot & PROT_READ ? 0x20u /* PAGE_EXECUTE_READ */ : 0x10u /* PAGE_EXECUTE */;
    if (prot & PROT_WRITE)
        return 0x04u; /* PAGE_READWRITE */
    return prot & PROT_READ ? 0x02u /* PAGE_READONLY */ : 0x01u /* PAGE_NOACCESS */;
}
void *mmap(void *address, size_t bytes, int prot, int flags, int fd, long long offset) {
    (void)offset;
    if ((prot & PROT_WRITE) && (prot & PROT_EXEC)) {
        errno = EACCES; /* lead decision D6: never writable and executable */
        return MAP_FAILED;
    }
    if (!(flags & MAP_ANONYMOUS) || fd != -1) {
        errno = ENODEV;
        return MAP_FAILED;
    }
    if (!bytes || (flags & MAP_FIXED)) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    (void)address;
    /* VirtualAlloc'd pages are zeroed, as anonymous mappings are. */
    void *p = VirtualAlloc(NULL, bytes, CG_MEM_COMMIT | CG_MEM_RESERVE, page_protection(prot));
    if (!p) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return p;
}
int munmap(void *address, size_t bytes) {
    (void)bytes; /* mappings are whole VirtualAlloc regions (Mesa unmaps what it mapped) */
    return VirtualFree(address, 0, CG_MEM_RELEASE) ? 0 : (errno = EINVAL, -1);
}
/* W^X: write then execute, never both (lead decision D6). */
int mprotect(void *address, size_t bytes, int prot) {
    if ((prot & PROT_WRITE) && (prot & PROT_EXEC)) {
        errno = EACCES;
        return -1;
    }
    DWORD old;
    return VirtualProtect(address, bytes, page_protection(prot), &old) ? 0 : (errno = EINVAL, -1);
}
