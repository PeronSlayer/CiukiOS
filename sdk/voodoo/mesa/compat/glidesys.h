/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 2: Glide3x is built as its Linux configuration on both
 * targets (sdk/voodoo/glide/recipe.py: -D__linux__, platform.h), so its
 * glidesys.h selects GLIDE_OS_UNIX from __linux__ (glidesys.h:97-106). The
 * Mesa 6.2.1 units that include glide.h (drivers/glide, the frontend) must
 * not see __linux__ on the PE target: main/glheader.h:65 and :181 would
 * include glibc's <fpu_control.h> and <byteswap.h>, and drivers/glide/
 * fxapi.c:86 and :694 would install Linux signal handlers. This shim gives
 * glidesys.h the definition for its own test only; no other Glide header a
 * consumer reads tests __linux__. On the host target __linux__ is the
 * compiler's own and stays. */
#ifndef __linux__
#define __linux__ 1
#define CIUKI_VOODOO_GLIDESYS_LINUX 1
#endif
#include_next <glidesys.h>
#ifdef CIUKI_VOODOO_GLIDESYS_LINUX
#undef __linux__
#undef CIUKI_VOODOO_GLIDESYS_LINUX
#endif
