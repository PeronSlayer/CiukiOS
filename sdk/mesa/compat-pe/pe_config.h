/* SPDX-License-Identifier: MIT
 * Use Wine's CRT declarations without selecting Mesa's legacy Windows ICD
 * or WGL implementation. Ciuki's WGL front end serializes the static core. */
#define _MSVCR_VER 120
#include <corecrt.h>
#undef _WIN32
#undef WIN32
#undef __WIN32__
#ifdef __cplusplus
extern "C" {
#endif
int ffs(int);
#ifdef __cplusplus
}
#endif

#ifndef __gid_t_defined
typedef unsigned int gid_t;
#define __gid_t_defined 1
#endif
