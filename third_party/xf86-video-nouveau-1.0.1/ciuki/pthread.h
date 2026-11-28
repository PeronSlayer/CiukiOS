/* The display owner serializes all entries into this private libdrm
 * instance. No pthread ABI is exported. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NOUVEAU_PTHREAD_H
#define CIUKI_NOUVEAU_PTHREAD_H
/* sys/types may already declare the host pthread types. Use private names. */
#define pthread_mutex_t nouveau_ddx_serial_mutex
#define pthread_mutex_init nouveau_ddx_mutex_init
#define pthread_mutex_destroy nouveau_ddx_mutex_destroy
#define pthread_mutex_lock nouveau_ddx_mutex_lock
#define pthread_mutex_unlock nouveau_ddx_mutex_unlock
typedef struct { unsigned held; } nouveau_ddx_serial_mutex;
static inline int nouveau_ddx_mutex_init(nouveau_ddx_serial_mutex *m, const void *a)
{ (void)a; m->held = 0; return 0; }
static inline int nouveau_ddx_mutex_destroy(nouveau_ddx_serial_mutex *m) { return m->held ? 16 : 0; }
static inline int nouveau_ddx_mutex_lock(nouveau_ddx_serial_mutex *m)
{ if (m->held) return 16; m->held = 1; return 0; }
static inline int nouveau_ddx_mutex_unlock(nouveau_ddx_serial_mutex *m)
{ if (!m->held) return 22; m->held = 0; return 0; }
#endif
