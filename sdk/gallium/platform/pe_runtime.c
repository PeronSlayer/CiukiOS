/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: the module's DLL entry and the POSIX/C99
 * names msvcrt.dll does not export (compat/pe/posix.h), over msvcrt and
 * kernel32. The classic PE recipe's technique (sdk/mesa/pe_runtime.c): an
 * import that msvcrt.dll lacks is answered inside the DLL by defining its
 * import pointer (__imp__name), so the units keep Wine's declarations.
 *
 * DLL entry (CgDllMain): at process attach the C/C++ initializers of the
 * .ctors list run once, last to first (libgcc's __do_global_ctors, which
 * this DLL has no runtime for); the functions registered with
 * atexit (Mesa's and C++ static destructors) run in reverse order at
 * process detach, as a DLL's own _onexit table does; thread detach runs the
 * POSIX key destructors and releases the thread record (pe_pthread.c). */
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pthread.h"
#include <signal.h>

typedef unsigned long DWORD;
typedef int BOOL;
typedef void *HANDLE;
typedef struct { DWORD low, high; } cg_filetime;
__declspec(dllimport) void __stdcall Sleep(DWORD);
__declspec(dllimport) DWORD __stdcall GetTickCount(void);
__declspec(dllimport) BOOL __stdcall QueryPerformanceCounter(int64_t *);
__declspec(dllimport) BOOL __stdcall QueryPerformanceFrequency(int64_t *);
__declspec(dllimport) void __stdcall GetSystemTimeAsFileTime(cg_filetime *);
__declspec(dllimport) DWORD __stdcall GetCurrentProcessId(void);

void ciuki_pe_thread_keys_exit(void);
void ciuki_pe_thread_detach(void);

/* ---- DLL entry, initializers, atexit ------------------------------------ */
/* The MinGW link (profiles.link_pe: lld in MinGW mode) lays every object's
 * .ctors entries between __CTOR_LIST__ (a -1 sentinel) and a 0 terminator;
 * libgcc's __do_global_ctors runs them from the last to the first. */
typedef void (*cg_initializer)(void);
extern const cg_initializer __CTOR_LIST__[];

#define CG_EXIT_FUNCTIONS 256u
static void (*exit_functions[CG_EXIT_FUNCTIONS])(void);
static unsigned exit_count;
static pthread_mutex_t exit_lock = PTHREAD_MUTEX_INITIALIZER;

/* atexit of this DLL: the C units' calls (through Wine's dllimport
 * declaration, __imp__atexit) and the C++ static destructors' (a direct
 * call of atexit or __cxa_atexit) all land here. */
static int cg_atexit(void (*f)(void)) {
    pthread_mutex_lock(&exit_lock);
    int e = -1;
    if (exit_count < CG_EXIT_FUNCTIONS) {
        exit_functions[exit_count++] = f;
        e = 0;
    }
    pthread_mutex_unlock(&exit_lock);
    return e;
}
int cg_atexit_direct(void (*f)(void)) __asm__("_atexit");
int cg_atexit_direct(void (*f)(void)) { return cg_atexit(f); }
int (*const cg_atexit_import)(void (*)(void)) __asm__("__imp__atexit") = cg_atexit;
#define CG_DTORS 256u
static struct { void (*f)(void *); void *arg; } dtors[CG_DTORS];
static unsigned dtor_count;
static void run_dtors(void) {
    while (dtor_count) {
        dtor_count--;
        dtors[dtor_count].f(dtors[dtor_count].arg);
    }
}
int __cxa_atexit(void (*f)(void *), void *arg, void *dso) {
    (void)dso;
    pthread_mutex_lock(&exit_lock);
    int e = -1;
    if (dtor_count < CG_DTORS) {
        if (!dtor_count && exit_count < CG_EXIT_FUNCTIONS)
            exit_functions[exit_count++] = run_dtors; /* in order with atexit */
        dtors[dtor_count].f = f;
        dtors[dtor_count].arg = arg;
        dtor_count++;
        e = 0;
    }
    pthread_mutex_unlock(&exit_lock);
    return e;
}
void *__dso_handle = &__dso_handle;

BOOL __stdcall CgDllMain(HANDLE module, DWORD reason, void *reserved) {
    (void)module; (void)reserved;
    switch (reason) {
    case 1: { /* DLL_PROCESS_ATTACH */
        unsigned n = 0;
        while (__CTOR_LIST__[n + 1])
            n++;
        while (n)
            __CTOR_LIST__[n--]();
        break;
    }
    case 0: /* DLL_PROCESS_DETACH */
        while (exit_count)
            exit_functions[--exit_count]();
        break;
    case 3: /* DLL_THREAD_DETACH */
        ciuki_pe_thread_keys_exit();
        ciuki_pe_thread_detach();
        break;
    }
    return 1;
}

/* ---- time, sleep, identity --------------------------------------------- */
int clock_gettime(clockid_t clock, struct timespec *t) {
    if (clock == CLOCK_REALTIME) {
        cg_filetime ft;
        GetSystemTimeAsFileTime(&ft);
        /* 100 ns units since 1601-01-01; 11644473600 s to 1970-01-01. */
        uint64_t units = ((uint64_t)ft.high << 32 | ft.low) - 116444736000000000ull;
        t->tv_sec = (time_t)(units / 10000000u);
        t->tv_nsec = (long)(units % 10000000u) * 100;
        return 0;
    }
    if (clock != CLOCK_MONOTONIC && clock != CLOCK_PROCESS_CPUTIME_ID && clock != CLOCK_THREAD_CPUTIME_ID) {
        errno = EINVAL;
        return -1;
    }
    /* No CPU-time API on the Win98-class kernel32: the CPU clocks read the
     * monotonic clock (only util_thread_get_time_nano asks, for the HUD). */
    int64_t count, frequency;
    if (QueryPerformanceFrequency(&frequency) && frequency > 0 && QueryPerformanceCounter(&count)) {
        t->tv_sec = (time_t)(count / frequency);
        t->tv_nsec = (long)((count % frequency) * 1000000000 / frequency);
    } else {
        DWORD ms = GetTickCount();
        t->tv_sec = ms / 1000;
        t->tv_nsec = (long)(ms % 1000) * 1000000;
    }
    return 0;
}
int nanosleep(const struct timespec *t, struct timespec *left) {
    if (!t || t->tv_nsec < 0 || t->tv_nsec >= 1000000000L) {
        errno = EINVAL;
        return -1;
    }
    uint64_t ms = (uint64_t)t->tv_sec * 1000u + ((uint64_t)t->tv_nsec + 999999u) / 1000000u;
    Sleep(ms > 0xFFFFFFFEu ? 0xFFFFFFFEu : (DWORD)ms);
    if (left)
        left->tv_sec = 0, left->tv_nsec = 0;
    return 0;
}
int usleep(unsigned us) { Sleep((us + 999u) / 1000u); return 0; }
int sched_yield(void) { Sleep(0); return 0; }
unsigned getuid(void) { return 0; }   /* a Win32 process has no set-user-ID: */
unsigned geteuid(void) { return 0; }  /* effective == real (util/u_debug.h */
unsigned getgid(void) { return 0; }   /* __normal_user)                     */
unsigned getegid(void) { return 0; }
int getpid(void) { return (int)GetCurrentProcessId(); }
long sysconf(int name) {
    if (name == _SC_PAGESIZE)
        return 4096;
    if (name == _SC_NPROCESSORS_ONLN)
        return 1; /* the module never assumes more (baseline: one CPU) */
    errno = EINVAL;
    return -1;
}
struct tm *localtime_r(const time_t *t, struct tm *out) {
    struct tm *r = localtime(t);
    if (!r)
        return NULL;
    *out = *r;
    return out;
}
int access(const char *path, int mode) {
    (void)mode;
    FILE *f = fopen(path, "rb");
    if (!f) {
        errno = ENOENT;
        return -1;
    }
    fclose(f);
    return 0;
}
ssize_t readlink(const char *path, char *buffer, size_t bytes) {
    (void)path; (void)buffer; (void)bytes;
    errno = ENOENT; /* no /proc/self/exe: util_get_process_exec_path answers 0 */
    return -1;
}
int mkstemp(char *template) {
    (void)template;
    errno = EINVAL; /* only the shader disk cache and anon files use it; neither is built */
    return -1;
}
void flockfile(FILE *f) { _lock_file(f); }
void funlockfile(FILE *f) { _unlock_file(f); }
/* POSIX memory streams need a stdio that can call back into the program at
 * fflush/fclose, which msvcrt.dll's FILE cannot; only nir_print.c's
 * nir_shader_as_str (debug output) asks, and handles the refusal (empty). */
FILE *open_memstream(char **buffer, size_t *bytes) {
    (void)buffer; (void)bytes;
    errno = ENOSYS;
    return NULL;
}

/* ---- strings ------------------------------------------------------------ */
int vasprintf(char **out, const char *format, va_list ap) {
    va_list count;
    va_copy(count, ap);
    int length = _vscprintf(format, count);
    va_end(count);
    if (length < 0 || !(*out = malloc((size_t)length + 1)))
        return -1;
    vsnprintf(*out, (size_t)length + 1, format, ap);
    return length;
}
int asprintf(char **out, const char *format, ...) {
    va_list ap;
    va_start(ap, format);
    int length = vasprintf(out, format, ap);
    va_end(ap);
    return length;
}

/* ---- small POSIX names --------------------------------------------------- */
__declspec(dllimport) int __cdecl _mkdir(const char *);
int mkdir(const char *path, int mode) { (void)mode; return _mkdir(path); }
void sync(void) {} /* msvcrt writes through at fflush/close; no global flush call */
int ffs(int x) { return __builtin_ffs(x); }
int sigaction(int signal, const struct sigaction *action, struct sigaction *old) {
    (void)signal; (void)action; (void)old;
    errno = ENOSYS;
    return -1;
}
int sigemptyset(sigset_t *set) { *set = 0; return 0; }

/* ---- the UCRT stdio accessor Wine's headers call -------------------------
 * msvcrt.dll exports __iob_func (the _iob array); Wine's <stdio.h> names
 * the streams through the UCRT's __acrt_iob_func(n), as the classic PE
 * recipe answers it (sdk/mesa/pe_runtime.c cm_iob). */
__declspec(dllimport) FILE *__cdecl __iob_func(void);
FILE *__acrt_iob_func(unsigned n) { return __iob_func() + n; }

/* ---- gettimeofday (the classic recipe's struct timeval: sys/time.h) ------ */
#include <sys/time.h>
int gettimeofday(struct timeval *t, void *zone) {
    (void)zone;
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    t->tv_sec = (long)now.tv_sec;
    t->tv_usec = now.tv_nsec / 1000;
    return 0;
}

/* ---- stack probe of the GNU i386 Windows target -------------------------
 * Functions with frames above 4 KiB call _alloca (alias ___chkstk) with the
 * size in EAX; it touches every 4 KiB page of the new frame from the top
 * down (Win32 stacks commit on demand behind a guard page), moves ESP down
 * by EAX and returns to the caller (libgcc's i386 __chkstk contract). */
__asm__(".text\n"
        ".globl __alloca\n"
        ".globl ___chkstk\n"
        "__alloca:\n"
        "___chkstk:\n"
        "    pushl %ecx\n"
        "    leal 8(%esp), %ecx\n"
        "1:  cmpl $0x1000, %eax\n"
        "    jb 2f\n"
        "    subl $0x1000, %ecx\n"
        "    orl $0, (%ecx)\n"
        "    subl $0x1000, %eax\n"
        "    jmp 1b\n"
        "2:  subl %eax, %ecx\n"
        "    orl $0, (%ecx)\n"
        "    movl %esp, %eax\n"
        "    movl %ecx, %esp\n"
        "    movl (%eax), %ecx\n"
        "    movl 4(%eax), %eax\n"
        "    pushl %eax\n"
        "    ret\n");

/* fx-i915 round 7: the two POSIX calls libdrm 2.4.110 libdrm_intel makes
 * that msvcrt.dll does not export (sdk/mesa/compat-pe/msvcrt-exports.json).
 * getpagesize: the i386 page, as sysconf(_SC_PAGESIZE) answers
 * (above). posix_memalign (POSIX.1-2008): the block must be
 * releasable with free() (libdrm frees it so, intel_bufmgr_gem.c 997, 1989),
 * and msvcrt's free accepts only its own malloc blocks, whose alignment is
 * 8 bytes on i386; a larger alignment is answered ENOMEM ("insufficient
 * memory ... with the requested alignment"), a non-power-of-two multiple
 * of sizeof(void *) EINVAL. Its one caller, has_userptr (980), runs only at
 * a first drm_intel_bo_alloc_userptr (check_bo_alloc_userptr 1015-1026),
 * which Mesa's Gallium i915 never makes, and then reports no userptr
 * support without asking the kernel; the CiukiOS i915 module has none
 * either (its I915_GEM_USERPTR table entry is NULL, intel2d/i915/device.c,
 * which drm_ioctl answers -EINVAL), although Linux v6.1.100 offers it on
 * gen2/gen3 (has_snoop, i915_pci.c 187/208/247; i915_gem_userptr_ioctl). */
int getpagesize(void) { return 4096; }
int posix_memalign(void **out, size_t alignment, size_t size) {
    if (!alignment || (alignment & (alignment - 1)) || alignment % sizeof(void *))
        return EINVAL;
    if (alignment > 8)
        return ENOMEM;
    void *p = malloc(size ? size : 1);
    if (!p)
        return ENOMEM;
    *out = p;
    return 0;
}
