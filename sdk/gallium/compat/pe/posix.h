/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: the POSIX names Mesa 21.3.9 calls that
 * the existing msvcrt.dll does not export (sdk/mesa/compat-pe/
 * msvcrt-exports.json), as POSIX.1-2008 specifies them. The module
 * implements them itself over msvcrt and kernel32
 * (sdk/gallium/platform/pe_runtime.c, pe_pthread.c, pe_files.c); nothing
 * here selects Mesa's Windows code. */
#ifndef CIUKI_GALLIUM_PE_POSIX_H
#define CIUKI_GALLIUM_PE_POSIX_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>
#include <malloc.h>
#include <sys/types.h>
#include <sys/stat.h>
/* A 64-bit off_t, as _FILE_OFFSET_BITS=64 gives the host profile. Wine's
 * <sys/types.h> (third_party/wine/mesa-headers/sys/types.h:45,60) makes
 * off_t the 32-bit _off_t; Mesa's buffer-object mapping code requires large
 * offsets (src/gallium/auxiliary/os/os_mman.h:69-72 asserts a 64-bit off_t
 * in every winsys that maps objects), because a GEM object's fake mmap
 * offset lies above 4 GiB on 32-bit Linux too (drm_vma_manager.h:40-41:
 * 256 MiB + up to 4 GiB). No msvcrt.dll function the module imports takes
 * off_t (Wine declares them with _off_t or long, and struct stat's st_size
 * stays _off_t), so only the module's own declarations change: mmap
 * (sys/mman.h, platform/pe_files.c) takes this offset; lseek/ftruncate keep
 * msvcrt's long. */
#undef off_t
typedef long long ciuki_pe_off_t;
#define off_t ciuki_pe_off_t
/* POSIX <limits.h> PATH_MAX: Windows' MAX_PATH (Wine <stdlib.h> _MAX_PATH),
 * the longest path msvcrt.dll's file functions take
 * (nouveau_vp3_video.c:284, 418 size firmware paths with it). */
#include <stdlib.h>
#ifndef PATH_MAX
#define PATH_MAX _MAX_PATH
#endif
/* ERESTART: as upstream defines it on the BSDs (vmw_screen_ioctl.c:78-81);
 * Linux's never reaches user space (compat/ciuki/ciuki_gallium_config.h). */
#include <errno.h>
#ifndef ERESTART
#define ERESTART EINTR
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* Mesa's c99_math.h requires it under _MSC_VER (M_PI and friends). */
#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES 1
#endif
#ifndef _SSIZE_T_DEFINED
#define _SSIZE_T_DEFINED
typedef long ssize_t;
#endif
#ifndef alloca
#define alloca _alloca
#endif
#ifndef __gid_t_defined
typedef unsigned int gid_t;
#define __gid_t_defined 1
#endif
/* C99 classification macros in C++ (Mesa's c99_math.h expects <cmath> to
 * have them; Wine's <math.h> defines them for C only). */
#ifdef __cplusplus
#include <math.h>
#ifndef isnormal
#define isnormal(x) __builtin_isnormal(x)
#endif
#ifndef isfinite
#define isfinite(x) __builtin_isfinite(x)
#endif
#ifndef isinf
#define isinf(x) __builtin_isinf_sign(x)
#endif
#ifndef isnan
#define isnan(x) __builtin_isnan(x)
#endif
#ifndef signbit
#define signbit(x) __builtin_signbit(x)
#endif
#endif
/* <unistd.h>/<fcntl.h> names (descriptors: pe_files.c) */
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_DUPFD_CLOEXEC 1030
#define FD_CLOEXEC 1
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
int open(const char *, int, ...);
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
int close(int);
int dup(int);
int fcntl(int, int, ...);
int fstat(int, struct stat *);
int isatty(int);
int access(const char *, int);
ssize_t readlink(const char *, char *, size_t);
int ftruncate(int, long);
int mkdir(const char *, int);
void sync(void);
long lseek(int, long, int);
int mkstemp(char *);
unsigned getuid(void);
unsigned geteuid(void);
unsigned getgid(void);
unsigned getegid(void);
int getpid(void);
long sysconf(int);
#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE _SC_PAGESIZE
#define _SC_NPROCESSORS_ONLN 84
int usleep(unsigned);
int sched_yield(void);
/* fx-i915 round 7: libdrm 2.4.110 libdrm_intel (the i915 module,
 * ciukigl-i915.dll): getpagesize (intel_bufmgr_gem.c 675, the buffer cache
 * buckets) and posix_memalign (980, has_userptr's probe page): pe_runtime.c. */
int getpagesize(void);
int posix_memalign(void **, size_t, size_t);
/* <time.h> */
#ifndef CLOCK_REALTIME
typedef int clockid_t;
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3
#endif
int clock_gettime(clockid_t, struct timespec *);
int nanosleep(const struct timespec *, struct timespec *);
struct tm *localtime_r(const time_t *, struct tm *);
/* <stdlib.h>, <string.h>, <stdio.h> (Wine's headers already map strdup,
 * strcasecmp, fdopen, fileno, unlink and strtoll/strtoull onto msvcrt, and
 * declare the C99 functions msvcrt lacks as imports: the module defines
 * those imports itself, pe_runtime.c) */
void qsort_r(void *, size_t, size_t, int (*)(const void *, const void *, void *), void *);
char *strtok_r(char *, const char *, char **);
char *strndup(const char *, size_t);
int asprintf(char **, const char *, ...) __attribute__((format(printf, 2, 3)));
int vasprintf(char **, const char *, va_list);
FILE *open_memstream(char **, size_t *);
void flockfile(FILE *);
void funlockfile(FILE *);
#ifdef __cplusplus
}
#endif
#endif
