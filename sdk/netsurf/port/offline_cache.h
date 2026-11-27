/* Temporary Internet Files: bounded, atomic, per-profile. SPDX-License-Identifier: MIT */
#ifndef CIUKI_OFFLINE_CACHE_H
#define CIUKI_OFFLINE_CACHE_H
#include <stddef.h>
#include <stdio.h>
struct ciuki_offline_cache { FILE *file; char temporary[640],target[640]; size_t bytes,limit,quota; long digest_at,payload_at; int denied; };
/* A record is a normalized HTTP/1.0 response with decoded entity data.
 * caller must reject authenticated/cookie-bearing/non-GET requests. */
int ciuki_offline_begin(struct ciuki_offline_cache *,const char *,const char *,size_t);
void ciuki_offline_header(struct ciuki_offline_cache *,const void *,size_t);
void ciuki_offline_data(struct ciuki_offline_cache *,const void *,size_t);
void ciuki_offline_finish(struct ciuki_offline_cache *,int);
FILE *ciuki_offline_open(const char *,const char *,size_t);
int ciuki_offline_fresh(FILE *);
#endif
