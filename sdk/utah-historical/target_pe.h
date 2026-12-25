/* SPDX-License-Identifier: MIT
 * Private PE/COFF prelude of the Utah-GLX NV03 module (never an SDK header).
 * The 2001 sources call POSIX/BSD names through glibc headers; the Windows 98
 * CRT headers of third_party/wine/mesa-headers spell them differently. */
/* Windows 98 msvcrt.dll level (the Mesa 6 target's choice, sdk/mesa/compat-pe/
 * pe_config.h): _MSVCR_VER 120 selects the msvcrt-style declarations, and
 * _WIN32 is dropped after corecrt.h so the 2001 gl.h takes its non-Windows
 * branch (cdecl, no dllimport) as on the host. */
#define _MSVCR_VER 120
#include <corecrt.h>
#undef _WIN32
#undef WIN32
#undef __WIN32__
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include <fcntl.h>
/* glx_macros.h and the clip/copy loops use BSD bcopy(src, dst, n) on overlapping
 * ranges; memmove has that contract. */
#define bcopy(src, dst, n) memmove((dst), (src), (n))
