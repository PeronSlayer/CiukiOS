/* SPDX-License-Identifier: MIT
 * Force-included first into every unit of the Glide3x sst1/cvg client builds
 * (recipe.py), as sdk/mesa/drivers/tdfx/glide_platform.h is for h5. Glide is
 * built as its Linux configuration on both targets. On the PE target clang
 * predefines _MSC_VER, which would select Glide's MSVC branches (__stdcall
 * entry points in swlibs/fxmisc/3dfx.h and fxdll.h that the module's cdecl
 * callers cannot call, and MSVC __asm fences); without it Glide keeps the
 * gcc paths the host build compiles. gcc on Linux predefines __unix__, which
 * makes FX_CALL, FX_CSTYLE and FX_ENTRY cdecl/extern. */
#ifndef CM_VOODOO_GLIDE_PLATFORM_H
#define CM_VOODOO_GLIDE_PLATFORM_H
#ifdef _MSC_VER
#undef _MSC_VER
#endif
#ifdef _MSC_FULL_VER
#undef _MSC_FULL_VER
#endif
#ifndef __unix__
#define __unix__ 1
#endif
/* Private original-source adapters, never installed in the Glide SDK. */
unsigned int ciuki_glide_color_buffers(void);
unsigned int ciuki_glide_aux_buffers(void);
unsigned int ciuki_glide_front_buffer(void);
#endif
