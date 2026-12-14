/* Allocation/string portability for the fixed kernel discovery component.
 * No vendor driver is executed here. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_PORT_H
#define CIUKI_POINTPRINT_PORT_H
#ifdef CIUKI_POINTPRINT_KERNEL
#include <ciuki/abi.h>
#include "../../src/kernel/fs/fs_port.h"
static inline void *pp_allocate(size_t n)
{
    if (n > SIZE_MAX - sizeof(uint64_t)) return NULL;
    size_t *p = fs_contig_alloc(n + sizeof(uint64_t));
    if (!p) return NULL;
    *p = n + sizeof(uint64_t);
    return (unsigned char *)p + sizeof(uint64_t);
}
static inline void pp_deallocate(void *v)
{
    if (!v) return;
    size_t *p = (void *)((unsigned char *)v - sizeof(uint64_t));
    fs_contig_free(p, *p);
}
static inline void *pp_zero_allocate(size_t n, size_t k)
{
    if (k && n > SIZE_MAX / k) return NULL;
    void *p = pp_allocate(n * k);
    if (p) memset(p, 0, n * k);
    return p;
}
static inline int pp_strcmp(const char *a, const char *b) { return strncmp(a, b, SIZE_MAX); }
static inline const char *pp_strchr(const char *s, int c)
{ do { if ((unsigned char)*s == (unsigned char)c) return s; } while (*s++); return NULL; }
static inline const void *pp_memchr(const void *v, int c, size_t n)
{ const unsigned char *p = v; for (size_t i = 0; i < n; i++) if (p[i] == (unsigned char)c) return p + i; return NULL; }
#define malloc pp_allocate
#define calloc pp_zero_allocate
#define free pp_deallocate
#define strcmp pp_strcmp
#define strchr pp_strchr
#define memchr pp_memchr
#define snprintf ksnprintf
#else
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#endif
#endif
