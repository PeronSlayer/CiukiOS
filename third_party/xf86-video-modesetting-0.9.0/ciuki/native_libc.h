/* Serialized kernel libdrm personality; upstream units remain unchanged.
 * No host libc/FD/errno interposition. SPDX-License-Identifier: MIT */
#ifndef CIUKI_MODESETTING_NATIVE_LIBC_H
#define CIUKI_MODESETTING_NATIVE_LIBC_H
#ifndef NDEBUG
#define NDEBUG 1
#endif
#define HAVE_LIBDRM_ATOMIC_PRIMITIVES 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "xddx.h"
#include <inttypes.h>
#include "xddx_drm.h"
int *xddx_errno_location(void);
const char *xddx_drm_getenv(const char *);
int xddx_drm_fprintf(FILE *, const char *, ...);
FILE *xddx_drm_fopen(const char *, const char *);
long xddx_drm_strtol(const char *, char **, int);
void xddx_drm_qsort(void *, size_t, size_t, int (*)(const void *, const void *));
#undef errno
#define errno (*xddx_errno_location())
#undef malloc
#undef calloc
#undef realloc
#undef free
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#define getenv xddx_drm_getenv
#define strtol xddx_drm_strtol
#define fprintf xddx_drm_fprintf
#define fopen xddx_drm_fopen
#undef stderr
#define stderr ((FILE *)0)
#define qsort xddx_drm_qsort
#undef mmap
#undef munmap
#define mmap xddx_mmap
#define munmap xddx_munmap
#endif
