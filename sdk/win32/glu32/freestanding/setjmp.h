/* Compiler nonlocal goto; this private buffer never crosses the DLL ABI. */
#ifndef CIUKI_GLU_SETJMP_H
#define CIUKI_GLU_SETJMP_H
#if defined(W32_HOST_MODEL) && !defined(CIUKI_GLU_BUILTIN_SETJMP)
/* The host CRT cooperates with ASan's stack bookkeeping. Keep the target
 * builtin path covered separately without sanitizer instrumentation. */
#include_next <setjmp.h>
#else
typedef void *jmp_buf[5];
#define setjmp(b) __builtin_setjmp(b)
#define longjmp(b,v) __builtin_longjmp(b,1)
#endif
#endif
