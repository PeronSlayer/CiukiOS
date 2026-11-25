/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: POSIX threads (compat/pe/pthread.h) over
 * the CiukiOS kernel32.dll: CRITICAL_SECTION (InitializeCriticalSection,
 * Enter/Leave/TryEnterCriticalSection), CONDITION_VARIABLE
 * (SleepConditionVariableCS, WakeConditionVariable, WakeAllConditionVariable;
 * sdk/win32/kernel32/condition.c), TLS slots (TlsAlloc/TlsGetValue/
 * TlsSetValue) and CreateThread. Semantics follow POSIX.1-2008 for what
 * Mesa 21.3.9 uses (include/c11/threads_posix.h, src/util/u_thread.h,
 * src/util/u_queue.c): EBUSY/ETIMEDOUT/EINVAL answers, pthread_once runs its
 * routine exactly once, key destructors run when a thread created here ends
 * and at DLL_THREAD_DETACH for other threads (pe_runtime.c). */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "pthread.h"

typedef unsigned long DWORD;
typedef int BOOL;
typedef void *HANDLE;
__declspec(dllimport) void __stdcall InitializeCriticalSection(void *);
__declspec(dllimport) void __stdcall DeleteCriticalSection(void *);
__declspec(dllimport) void __stdcall EnterCriticalSection(void *);
__declspec(dllimport) void __stdcall LeaveCriticalSection(void *);
__declspec(dllimport) BOOL __stdcall TryEnterCriticalSection(void *);
__declspec(dllimport) void __stdcall InitializeConditionVariable(void **);
__declspec(dllimport) BOOL __stdcall SleepConditionVariableCS(void **, void *, DWORD);
__declspec(dllimport) void __stdcall WakeConditionVariable(void **);
__declspec(dllimport) void __stdcall WakeAllConditionVariable(void **);
__declspec(dllimport) DWORD __stdcall TlsAlloc(void);
__declspec(dllimport) BOOL __stdcall TlsFree(DWORD);
__declspec(dllimport) void *__stdcall TlsGetValue(DWORD);
__declspec(dllimport) BOOL __stdcall TlsSetValue(DWORD, void *);
__declspec(dllimport) HANDLE __stdcall CreateThread(void *, DWORD, DWORD(__stdcall *)(void *), void *, DWORD, DWORD *);
__declspec(dllimport) DWORD __stdcall WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) BOOL __stdcall CloseHandle(HANDLE);
__declspec(dllimport) void __stdcall ExitThread(DWORD) __attribute__((noreturn));
__declspec(dllimport) DWORD __stdcall GetLastError(void);
__declspec(dllimport) void __stdcall Sleep(DWORD);
#define CG_INFINITE 0xFFFFFFFFu
#define CG_TLS_OUT_OF_INDEXES 0xFFFFFFFFu
#define CG_ERROR_TIMEOUT 1460u

/* ---- one-time setup of statically initialized objects ---------------- */
/* state: 0 unset, 1 being set up by one thread, 2 ready. */
static int setup_begin(volatile long *state) {
    for (;;) {
        long s = __sync_val_compare_and_swap(state, 0, 1);
        if (s == 0)
            return 1;  /* this thread sets it up */
        if (s == 2)
            return 0;  /* ready */
        Sleep(0);      /* another thread is setting it up */
    }
}
static void setup_end(volatile long *state) { __sync_synchronize(); *state = 2; }

static void mutex_ready(pthread_mutex_t *m) {
    if (m->state != 2 && setup_begin(&m->state)) {
        InitializeCriticalSection(m->critical_section);
        setup_end(&m->state);
    }
}
static void cond_ready(pthread_cond_t *c) {
    if (c->state != 2 && setup_begin(&c->state)) {
        InitializeConditionVariable(&c->condition);
        setup_end(&c->state);
    }
}

int pthread_mutexattr_init(pthread_mutexattr_t *a) { a->type = PTHREAD_MUTEX_DEFAULT; return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { (void)a; return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int type) {
    if (type != PTHREAD_MUTEX_NORMAL && type != PTHREAD_MUTEX_RECURSIVE && type != PTHREAD_MUTEX_ERRORCHECK)
        return EINVAL;
    a->type = type;
    return 0;
}
int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) {
    (void)a;
    memset(m, 0, sizeof(*m));
    mutex_ready(m);
    return 0;
}
int pthread_mutex_destroy(pthread_mutex_t *m) {
    if (m->state == 2)
        DeleteCriticalSection(m->critical_section);
    m->state = 0;
    return 0;
}
int pthread_mutex_lock(pthread_mutex_t *m) { mutex_ready(m); EnterCriticalSection(m->critical_section); return 0; }
int pthread_mutex_unlock(pthread_mutex_t *m) { LeaveCriticalSection(m->critical_section); return 0; }
int pthread_mutex_trylock(pthread_mutex_t *m) {
    mutex_ready(m);
    return TryEnterCriticalSection(m->critical_section) ? 0 : EBUSY;
}
static int64_t realtime_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}
static int64_t deadline_ms(const struct timespec *t) { return (int64_t)t->tv_sec * 1000 + (t->tv_nsec + 999999) / 1000000; }
int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *deadline) {
    if (!deadline || deadline->tv_nsec < 0 || deadline->tv_nsec >= 1000000000L)
        return EINVAL;
    for (;;) {
        if (!pthread_mutex_trylock(m))
            return 0;
        if (realtime_ms() >= deadline_ms(deadline))
            return ETIMEDOUT;
        Sleep(1);
    }
}

int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) {
    (void)a;
    memset(c, 0, sizeof(*c));
    cond_ready(c);
    return 0;
}
int pthread_cond_destroy(pthread_cond_t *c) { c->state = 0; return 0; }
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    cond_ready(c);
    return SleepConditionVariableCS(&c->condition, m->critical_section, CG_INFINITE) ? 0 : EINVAL;
}
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *deadline) {
    if (!deadline || deadline->tv_nsec < 0 || deadline->tv_nsec >= 1000000000L)
        return EINVAL;
    cond_ready(c);
    int64_t left = deadline_ms(deadline) - realtime_ms();
    if (left <= 0)
        return ETIMEDOUT;
    if (left > 0x7FFFFFFF)
        left = 0x7FFFFFFF;
    if (SleepConditionVariableCS(&c->condition, m->critical_section, (DWORD)left))
        return 0;
    return GetLastError() == CG_ERROR_TIMEOUT ? ETIMEDOUT : EINVAL;
}
int pthread_cond_signal(pthread_cond_t *c) { cond_ready(c); WakeConditionVariable(&c->condition); return 0; }
int pthread_cond_broadcast(pthread_cond_t *c) { cond_ready(c); WakeAllConditionVariable(&c->condition); return 0; }

/* once: 0 not run, 1 running, 2 done (routine runs exactly once). */
int pthread_once(pthread_once_t *once, void (*routine)(void)) {
    if (*once != 2 && setup_begin(once)) {
        routine();
        setup_end(once);
    }
    return 0;
}

/* ---- keys -------------------------------------------------------------- */
#define CG_KEYS 64u
static struct { DWORD slot; void (*destructor)(void *); int used; } keys[CG_KEYS];
static pthread_mutex_t keys_lock = PTHREAD_MUTEX_INITIALIZER;

int pthread_key_create(pthread_key_t *key, void (*destructor)(void *)) {
    pthread_mutex_lock(&keys_lock);
    for (unsigned i = 0; i < CG_KEYS; i++)
        if (!keys[i].used) {
            DWORD slot = TlsAlloc();
            if (slot == CG_TLS_OUT_OF_INDEXES) {
                pthread_mutex_unlock(&keys_lock);
                return EAGAIN;
            }
            keys[i].slot = slot;
            keys[i].destructor = destructor;
            keys[i].used = 1;
            *key = i;
            pthread_mutex_unlock(&keys_lock);
            return 0;
        }
    pthread_mutex_unlock(&keys_lock);
    return EAGAIN;
}
int pthread_key_delete(pthread_key_t key) {
    if (key >= CG_KEYS || !keys[key].used)
        return EINVAL;
    pthread_mutex_lock(&keys_lock);
    TlsFree(keys[key].slot);
    keys[key].used = 0;
    pthread_mutex_unlock(&keys_lock);
    return 0;
}
void *pthread_getspecific(pthread_key_t key) {
    return key < CG_KEYS && keys[key].used ? TlsGetValue(keys[key].slot) : NULL;
}
int pthread_setspecific(pthread_key_t key, const void *value) {
    if (key >= CG_KEYS || !keys[key].used)
        return EINVAL;
    return TlsSetValue(keys[key].slot, (void *)value) ? 0 : ENOMEM;
}
/* POSIX: up to PTHREAD_DESTRUCTOR_ITERATIONS (4) rounds over non-NULL values. */
void ciuki_pe_thread_keys_exit(void) {
    for (unsigned round = 0; round < 4; round++) {
        int again = 0;
        for (unsigned i = 0; i < CG_KEYS; i++) {
            if (!keys[i].used || !keys[i].destructor)
                continue;
            void *v = TlsGetValue(keys[i].slot);
            if (v) {
                TlsSetValue(keys[i].slot, NULL);
                keys[i].destructor(v);
                again = 1;
            }
        }
        if (!again)
            return;
    }
}

/* ---- threads ----------------------------------------------------------- */
struct ciuki_pe_thread {
    HANDLE handle;
    void *(*start)(void *);
    void *arg, *result;
    volatile long refs;   /* the thread itself and its joiner */
};
static volatile long self_once;
static DWORD self_slot = CG_TLS_OUT_OF_INDEXES;
static void self_setup(void) { self_slot = TlsAlloc(); }

static void thread_put(struct ciuki_pe_thread *t) {
    if (__sync_sub_and_fetch(&t->refs, 1) == 0) {
        if (t->handle)
            CloseHandle(t->handle);
        free(t);
    }
}
static DWORD __stdcall trampoline(void *p) {
    struct ciuki_pe_thread *t = p;
    pthread_once(&self_once, self_setup);
    TlsSetValue(self_slot, t);
    t->result = t->start(t->arg);
    ciuki_pe_thread_keys_exit();
    thread_put(t);
    return 0;
}
int pthread_attr_init(pthread_attr_t *a) { a->stack = 0; a->detached = 0; return 0; }
int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int d) { a->detached = d == PTHREAD_CREATE_DETACHED; return 0; }
int pthread_attr_setstacksize(pthread_attr_t *a, size_t s) { a->stack = s; return 0; }
int pthread_create(pthread_t *out, const pthread_attr_t *a, void *(*start)(void *), void *arg) {
    struct ciuki_pe_thread *t = calloc(1, sizeof(*t));
    if (!t)
        return EAGAIN;
    t->start = start;
    t->arg = arg;
    t->refs = a && a->detached ? 1 : 2;
    DWORD id;
    t->handle = CreateThread(NULL, a ? (DWORD)a->stack : 0, trampoline, t, 0, &id);
    if (!t->handle) {
        free(t);
        return EAGAIN;
    }
    *out = t;
    return 0;
}
int pthread_join(pthread_t t, void **result) {
    if (!t || !t->handle)
        return EINVAL;
    WaitForSingleObject(t->handle, CG_INFINITE);
    if (result)
        *result = t->result;
    thread_put(t);
    return 0;
}
int pthread_detach(pthread_t t) {
    if (!t)
        return EINVAL;
    thread_put(t);
    return 0;
}
pthread_t pthread_self(void) {
    pthread_once(&self_once, self_setup);
    struct ciuki_pe_thread *t = TlsGetValue(self_slot);
    if (!t) {
        /* A thread this module did not create (the program's): one record
         * for its lifetime, released at DLL_THREAD_DETACH (pe_runtime.c). */
        t = calloc(1, sizeof(*t));
        if (!t)
            abort();
        t->refs = 1;
        TlsSetValue(self_slot, t);
    }
    return t;
}
void ciuki_pe_thread_detach(void) {
    if (self_slot == CG_TLS_OUT_OF_INDEXES)
        return;
    struct ciuki_pe_thread *t = TlsGetValue(self_slot);
    if (t && !t->start) {
        TlsSetValue(self_slot, NULL);
        free(t);
    }
}
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
void pthread_exit(void *result) {
    pthread_t t = pthread_self();
    t->result = result;
    ciuki_pe_thread_keys_exit();
    if (t->start)
        thread_put(t);
    ExitThread(0);
}

/* ---- barriers: util/u_thread.h's own mutex/condvar algorithm ------------ */
int pthread_barrier_init(pthread_barrier_t *b, const pthread_barrierattr_t *a, unsigned count) {
    (void)a;
    if (!count)
        return EINVAL;
    memset(b, 0, sizeof(*b));
    b->count = count;
    pthread_mutex_init(&b->mutex, NULL);
    pthread_cond_init(&b->condvar, NULL);
    return 0;
}
int pthread_barrier_destroy(pthread_barrier_t *b) {
    if (b->waiters)
        return EBUSY;
    pthread_cond_destroy(&b->condvar);
    return pthread_mutex_destroy(&b->mutex);
}
int pthread_barrier_wait(pthread_barrier_t *b) {
    int serial = 0;
    pthread_mutex_lock(&b->mutex);
    if (++b->waiters < b->count) {
        unsigned long long sequence = b->sequence;
        do
            pthread_cond_wait(&b->condvar, &b->mutex);
        while (sequence == b->sequence);
    } else {
        b->waiters = 0;
        b->sequence++;
        pthread_cond_broadcast(&b->condvar);
        serial = PTHREAD_BARRIER_SERIAL_THREAD;
    }
    pthread_mutex_unlock(&b->mutex);
    return serial;
}

/* ---- signals: a Win32 thread has no POSIX signal mask ------------------ */
int pthread_sigmask(int how, const sigset_t *set, sigset_t *old) {
    (void)how; (void)set;
    if (old)
        *old = 0;
    return 0;
}
int sigfillset(sigset_t *set) { *set = ~0u; return 0; }
int sigdelset(sigset_t *set, int sig) {
    if (sig <= 0 || sig > 32)
        return -1;
    *set &= ~(1u << (sig - 1));
    return 0;
}
/* No per-thread CPU clock on the Win98-class API: CLOCK_THREAD_CPUTIME_ID
 * reads the monotonic clock (pe_runtime.c clock_gettime). */
int pthread_getcpuclockid(pthread_t t, clockid_t *clock) {
    (void)t;
    *clock = CLOCK_THREAD_CPUTIME_ID;
    return 0;
}
