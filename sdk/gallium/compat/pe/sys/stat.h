/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: Wine's <sys/stat.h> with its inline
 * fstat (a direct call of msvcrt's _fstat) renamed out of the way, so the
 * units call the module's fstat (platform/pe_files.c), which also answers
 * the libdrm personality's DRM descriptors. */
#ifndef CIUKI_GALLIUM_PE_SYS_STAT_H
#define CIUKI_GALLIUM_PE_SYS_STAT_H
#define fstat ciuki_pe_wine_inline_fstat
#include_next <sys/stat.h>
#undef fstat
#ifdef __cplusplus
extern "C" {
#endif
int fstat(int, struct stat *);
#ifndef S_IFCHR
#define S_IFCHR _S_IFCHR
#endif
#ifndef S_ISCHR
#define S_ISCHR(m) (((m) & _S_IFMT) == _S_IFCHR)
#endif
#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#endif
#ifndef S_ISREG
#define S_ISREG(m) (((m) & _S_IFMT) == _S_IFREG)
#endif
#ifdef __cplusplus
}
#endif
#endif
