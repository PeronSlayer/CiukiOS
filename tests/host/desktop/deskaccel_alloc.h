/* SPDX-License-Identifier: MIT
 * Test-only accounting of the two fx-u13leak allocation sites. Include after
 * replay_base.h so host libc declarations precede these call-site macros. */
#ifndef DESKACCEL_ALLOC_H
#define DESKACCEL_ALLOC_H
#include <stdlib.h>
void *deskaccel_malloc(size_t, const char *, const char *);
void *deskaccel_calloc(size_t, size_t, const char *, const char *);
void deskaccel_free(void *);
#define malloc(n) deskaccel_malloc((n),__FILE__,__func__)
#define calloc(n,s) deskaccel_calloc((n),(s),__FILE__,__func__)
#define free(p) deskaccel_free(p)
#endif
