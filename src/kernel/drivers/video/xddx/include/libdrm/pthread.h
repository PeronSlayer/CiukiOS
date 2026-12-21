/* Internal mutex vocabulary for serialized native libdrm callers. MIT. */
#ifndef XDDX_LIBDRM_PTHREAD_H
#define XDDX_LIBDRM_PTHREAD_H
struct xddx;
#if __STDC_HOSTED__
#include_next <pthread.h>
#endif
typedef struct { struct xddx *owner; unsigned held; } xddx_mutex_t;
int xddx_mutex_init(xddx_mutex_t *, const void *);
int xddx_mutex_lock(xddx_mutex_t *);
int xddx_mutex_unlock(xddx_mutex_t *);
int xddx_mutex_destroy(xddx_mutex_t *);
#define pthread_mutex_t xddx_mutex_t
#define pthread_mutex_init xddx_mutex_init
#define pthread_mutex_lock xddx_mutex_lock
#define pthread_mutex_unlock xddx_mutex_unlock
#define pthread_mutex_destroy xddx_mutex_destroy
#endif
