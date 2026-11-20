/* SPDX-License-Identifier: MIT
 * Force-included first into every Glide3x unit and glue.c (recipe.py).
 * Glide is built as its Linux DRI configuration (Makefile.linux DRI=1) on
 * both targets. On the PE target clang predefines _MSC_VER, which would
 * select Glide's MSVC branches: __stdcall entry points (swlibs/fxmisc/
 * 3dfx.h, fxdll.h) that Mesa's cdecl function pointers (tdfx_context.h)
 * cannot call, and MSVC __asm fences. Without it Glide keeps the gcc paths
 * the host build compiles; the Wine CRT headers take their gcc branches
 * (-fgnuc-version, as for the Mesa units). */
#ifndef CM_GLIDE_PLATFORM_H
#define CM_GLIDE_PLATFORM_H
#ifdef _MSC_VER
#undef _MSC_VER
#endif
#ifdef _MSC_FULL_VER
#undef _MSC_FULL_VER
#endif
/* gcc on Linux predefines __unix__: fxdll.h and 3dfx.h then make FX_CALL,
 * FX_CSTYLE and FX_ENTRY cdecl/extern; elsewhere they default to __stdcall.
 * The Wine CRT headers do not test it. */
#ifndef __unix__
#define __unix__ 1
#endif
#endif
