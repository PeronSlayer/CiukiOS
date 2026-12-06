/* SPDX-License-Identifier: MIT
 * PE platform services; libc is CiukiOS's existing msvcrt.dll (Wine), while
 * Mesa-owned allocations use a separate allocator namespace in the DLL. */
#include <stdint.h>
#include <stdlib.h>
#include <sys/time.h>
__declspec(dllimport) unsigned long __stdcall GetTickCount(void);
__declspec(dllimport) void __stdcall Sleep(unsigned long);
int gettimeofday(struct timeval *t,void *zone) {
    (void)zone; uint32_t ms=GetTickCount(); t->tv_sec=ms/1000; t->tv_usec=(ms%1000)*1000; return 0;
}
int usleep(unsigned us) { Sleep((us+999)/1000); return 0; }
int ffs(int x) { unsigned n; __asm__("bsfl %1,%0":"=r"(n):"r"((unsigned)x):"cc"); return x ? (int)n+1 : 0; }
int sched_yield(void) { Sleep(0); return 0; }
/* fx-glfast (compat-pe/threads/pthread.h): glapi's thread-specific data, the current
 * dispatch table and context of u_current.c, in the TEB's OpenGL client
 * fields glReserved1[0..28] (0xb68). A key is a slot number; Mesa never
 * deletes its keys. A new thread's slots are zero (no table, no context),
 * as a new pthread's values are NULL. */
#include <pthread.h>
#define CM_TSD_TEB 0xb68u
#define CM_TSD_KEYS 29u
static unsigned cm_tsd_keys;
int pthread_key_create(pthread_key_t *key,void (*destructor)(void *)) {
    (void)destructor;
    if(cm_tsd_keys==CM_TSD_KEYS) return 11; /* EAGAIN */
    *key=cm_tsd_keys++; return 0;
}
void *pthread_getspecific(pthread_key_t key) {
    return key<CM_TSD_KEYS ? *(void *__seg_fs *)(uintptr_t)(CM_TSD_TEB+4u*key) : 0;
}
int pthread_setspecific(pthread_key_t key,const void *value) {
    if(key>=CM_TSD_KEYS) return 22; /* EINVAL */
    *(const void *__seg_fs *)(uintptr_t)(CM_TSD_TEB+4u*key)=value; return 0;
}
/* glapi_x86.S (PTHREADS stubs, lines 74-84) calls `_x86_get_dispatch` by
 * its bare name but defines it as GLNAME(_x86_get_dispatch) (line 134),
 * which is the same symbol only where GLNAME adds nothing (ELF). On COFF
 * (assyntax.h 258-262, the C underscore) the call is to the C function
 * x86_get_dispatch, supplied here with upstream's body: the calling
 * thread's dispatch table from glapi's TSD key (EAX; the stubs then jump
 * through it). The vendored file is unchanged. */
#include "mapi/u_current.h"
extern struct u_tsd u_current_table_tsd;
void *x86_get_dispatch(void);
void *x86_get_dispatch(void) { return pthread_getspecific(u_current_table_tsd.key); }
/* fx-gap61: radeon_bo_legacy.c rounds buffer objects to the page size (i386: 4 KiB). */
int getpagesize(void) { return 4096; }

/* Wine's installed headers also describe newer CRT exports. Keep the ABI
 * of the existing msvcrt.dll: these small C99/platform adapters supply the
 * missing entries locally and call its original double-precision routines. */
#include <stdio.h>
#include <math.h>
#include <stddef.h>
__declspec(dllimport) FILE *__cdecl __iob_func(void);
static FILE *cm_iob(unsigned n) { return __iob_func()+n; }
FILE *(*const cm_iob_import)(unsigned) __asm__("__imp____acrt_iob_func")=cm_iob;
static short cm_fdclass(float x) {
    union { float f; uint32_t u; } v={x}; uint32_t a=v.u&0x7fffffffu;
    return a>0x7f800000u?FP_NAN:a==0x7f800000u?FP_INFINITE:a>=0x00800000u?FP_NORMAL:a?FP_SUBNORMAL:FP_ZERO;
}
short (*const cm_fdclass_import)(float) __asm__("__imp___fdclass")=cm_fdclass;
static float cm_acoshf(float x) { double d=x; return (float)log(d+sqrt(d*d-1)); }
static float cm_asinhf(float x) { if(fabs((double)x)<0.0001) return x; double d=x<0?-(double)x:x; double r=log(d+sqrt(d*d+1)); return (float)(x<0?-r:r); }
static float cm_atanhf(float x) { double d=x; return (float)(fabs(d)<0.0001 ? d+d*d*d/3 : .5*log((1+d)/(1-d))); }
static float cm_log2f(float x) { return (float)(log((double)x)*1.44269504088896340736); }
static float cm_exp2f(float x) { return (float)pow(2.0,(double)x); }
static float cm_strtof(const char *s,char **end) { return (float)strtod(s,end); }
static float cm_truncf(float x) {
    union { float f; uint32_t u; } v={x}; unsigned exponent=(v.u>>23)&255;
    if(exponent<127) v.u&=0x80000000u;
    else if(exponent<150) v.u&=~((1u<<(150-exponent))-1u);
    return v.f;
}
float (*const cm_acoshf_import)(float) __asm__("__imp__acoshf")=cm_acoshf;
float (*const cm_asinhf_import)(float) __asm__("__imp__asinhf")=cm_asinhf;
float (*const cm_atanhf_import)(float) __asm__("__imp__atanhf")=cm_atanhf;
float (*const cm_log2f_import)(float) __asm__("__imp__log2f")=cm_log2f;
float (*const cm_exp2f_import)(float) __asm__("__imp__exp2f")=cm_exp2f;
float (*const cm_strtof_import)(const char *,char **) __asm__("__imp__strtof")=cm_strtof;
float (*const cm_truncf_import)(float) __asm__("__imp__truncf")=cm_truncf;
void *cm_parser_malloc(size_t n) { return malloc(n); }
void cm_parser_free(void *p) { free(p); }
void *(*const cm_parser_malloc_import)(size_t) __asm__("__imp__cm_parser_malloc")=cm_parser_malloc;
void (*const cm_parser_free_import)(void *) __asm__("__imp__cm_parser_free")=cm_parser_free;

static void (*exit_callbacks[32])(void);
static unsigned exit_count;
int cm_atexit(void (*f)(void)) {
    if(exit_count==32) return -1; exit_callbacks[exit_count++]=f; return 0;
}
typedef void (*cm_ctor)(void);
#pragma section(".CRT$XCA",read)
#pragma section(".CRT$XCZ",read)
__declspec(allocate(".CRT$XCA")) const cm_ctor cm_ctor_begin[]={0};
__declspec(allocate(".CRT$XCZ")) const cm_ctor cm_ctor_end[]={0};
void cm_platform_initialize(void) {
    static int initialized;
    if(initialized) return; initialized=1;
    for(uintptr_t p=(uintptr_t)cm_ctor_begin+sizeof(cm_ctor);p<(uintptr_t)cm_ctor_end;p+=sizeof(cm_ctor)) {
        cm_ctor f=*(const cm_ctor *)p; if(f) f();
    }
}
void cm_platform_shutdown(void) { while(exit_count) exit_callbacks[--exit_count](); }
