/* SPDX-License-Identifier: MIT
 * fx-d3dsav round 5 (lead decision 2026-11-23 02:20 item 2): Mesa's own
 * Windows limits for the native SDK configuration, forced first into every
 * native SDK unit by sdk/mesa/build.py (not into host or PE builds; the PE
 * build reads the same block through compat-pe/pe_config.h).
 *
 * Mesa 7.11.2 swrast keeps [MAX_WIDTH] temporaries on the stack. main/config.h
 * 153-167 ("hack to prevent stack overflow on windows until all temporary
 * arrays [MAX_WIDTH] are allocated from the heap") lowers MAX_WIDTH/MAX_HEIGHT
 * to 4096 and the texture limits with them (13/9/13 levels, rectangles 4096)
 * when WIN32 is defined; elsewhere MAX_WIDTH is 16384, sized for Linux's
 * 8 MiB thread stacks. Since fx-anim3d the window manager's shell, a native
 * program, links this configuration (its window animations, anim3d_mesa.c),
 * and a native thread has a 1 MiB stack (main thread: CIUKI_MAIN_STACK_BASE to
 * CIUKI_MAIN_STACK_LIMIT; others: CIUKI_THREAD_STACK_DEFAULT), the size of a
 * Win32 thread's default reserve, for which upstream chose these limits.
 * config.h is read here once with WIN32 defined; its include guard keeps
 * these values for every later #include "main/config.h", and nothing else in
 * it tests WIN32. The Mesa sources are unchanged. */
#ifndef CIUKI_MESA_SDK_LIMITS_H
#define CIUKI_MESA_SDK_LIMITS_H
#define WIN32 1
#include "main/config.h"
#undef WIN32
#endif
