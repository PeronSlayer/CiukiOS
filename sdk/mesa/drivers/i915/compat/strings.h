/* SPDX-License-Identifier: MIT
 * fx-i915 round 2: <strings.h> for the i915 family units. Mesa 7.11.2
 * i915_program.c includes it for ffs(); the CiukiOS PE CRT (opengl32.dll
 * profile) has no such header, so there ffs is the compiler builtin, as
 * Mesa's own main/imports.h defines it for its builtin platforms. Every
 * other profile uses the C library's header. */
#ifndef CM_I915_STRINGS_H
#define CM_I915_STRINGS_H
#if defined(CIUKI_MESA_PE)
#ifndef ffs
#define ffs __builtin_ffs
#endif
#else
#include_next <strings.h>
#endif
#endif
