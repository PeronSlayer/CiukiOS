/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: force-included first into every unit of the Glide
 * game DLLs (glide2x.dll, glide3x.dll: dll.py), in place of platform.h.
 * Glide is still built as its Linux configuration (recipe.py: -D__linux__,
 * INIT_LINUX), so _MSC_VER is removed as platform.h does (Glide's MSVC
 * branches are inline-asm fences and pragmas). Unlike the Mesa modules, the
 * game DLLs need the Windows calling convention of 3dfx's own DLLs: Glide's
 * FX_ENTRY/FX_CALL are `extern __stdcall` for every Windows compiler 3dfx.h
 * names (MSVC, Watcom, MinGW, IBM VisualAge; swlibs/fxmisc/3dfx.h:64-84),
 * and fxdll.h gives FX_CALL/FX_CSTYLE __stdcall when FX_DLL_ENABLE is unset
 * (:84-89). __IBMC__ selects that 3dfx.h branch and nothing else (no other
 * Glide unit, CRT header or glue tests it; MSVC's or MinGW's identity would
 * also switch Glide's asm and the CRT headers). The exports are the API's
 * decorated stdcall names (_grGlideInit@0), as MSVC's `link -dll` gives
 * 3dfx's Makefile.win32 builds; dll.py writes them in a .def. */
#ifndef CM_VOODOO_GLIDE_PLATFORM_H
#define CM_VOODOO_GLIDE_PLATFORM_H
#ifdef _MSC_VER
#undef _MSC_VER
#endif
#ifdef _MSC_FULL_VER
#undef _MSC_FULL_VER
#endif
#define __IBMC__ 1
#define CIUKI_GLIDE_DLL 1
/* Private original-source adapters, same cdecl boundary as platform.h. */
unsigned int ciuki_glide_color_buffers(void);
unsigned int ciuki_glide_aux_buffers(void);
unsigned int ciuki_glide_front_buffer(void);
#endif
