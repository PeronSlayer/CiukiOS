/* SPDX-License-Identifier: MIT
 * fx-gpuplat, host (glibc) builds only: glibc 2.43+ declares the C23
 * call_once/once_flag in <stdlib.h> whenever _GNU_SOURCE is defined
 * (stdlib.h: `#if __GLIBC_USE (ISOC23)`), and Mesa 21.3.9's
 * include/c11/threads_posix.h defines its own static call_once and
 * `typedef pthread_once_t once_flag`. Rename Mesa's pair in C translation
 * units, after glibc's declaration, so both coexist. The vendored bytes are
 * unchanged; CiukiOS target builds do not include this header. */
#ifndef CIUKI_GALLIUM_HOST_GLIBC_C11_H
#define CIUKI_GALLIUM_HOST_GLIBC_C11_H
#if !defined(__cplusplus) && !defined(__ASSEMBLER__)
#include <stdlib.h>
#undef ONCE_FLAG_INIT
#define once_flag cm21_once_flag
#define call_once cm21_call_once
#endif
#endif
