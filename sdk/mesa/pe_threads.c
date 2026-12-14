/* SPDX-License-Identifier: MIT
 * fx-glfast: the platform side of Mesa's own thread support in the classic
 * PE profile (sdk/mesa/build.py: -DPTHREADS, compat-pe/threads/pthread.h).
 * A unit of that recipe only: sdk/mesa/pe_runtime.c is also compiled for
 * the historical Mesa 6.5.3 modules (sdk/mesa-historical/target.py), which
 * are built without thread support, have no <pthread.h> on their path and
 * no src/mapi. */
#include <stdint.h>
/* glapi's thread-specific data (compat-pe/threads/pthread.h), the current
 * dispatch table and context of u_current.c, in the TEB's OpenGL client
 * fields glReserved1[0..28] (0xb68). A key is a slot number; Mesa never
 * deletes its keys. A new thread's slots are zero (no table, no context),
 * as a new pthread's values are NULL. */
#include <pthread.h>
#define CM_TSD_TEB 0xb68u
#define CM_TSD_KEYS 29u
static unsigned cm_tsd_keys;
int pthread_key_create(pthread_key_t *key,void (*destructor)(void *)) {
    (void)destructor;
    if(cm_tsd_keys==CM_TSD_KEYS) return 11; /* EAGAIN */
    *key=cm_tsd_keys++; return 0;
}
void *pthread_getspecific(pthread_key_t key) {
    return key<CM_TSD_KEYS ? *(void *__seg_fs *)(uintptr_t)(CM_TSD_TEB+4u*key) : 0;
}
int pthread_setspecific(pthread_key_t key,const void *value) {
    if(key>=CM_TSD_KEYS) return 22; /* EINVAL */
    *(const void *__seg_fs *)(uintptr_t)(CM_TSD_TEB+4u*key)=value; return 0;
}
/* glapi_x86.S (PTHREADS stubs, lines 74-84) calls `_x86_get_dispatch` by
 * its bare name but defines it as GLNAME(_x86_get_dispatch) (line 134),
 * which is the same symbol only where GLNAME adds nothing (ELF). On COFF
 * (assyntax.h 258-262, the C underscore) the call is to the C function
 * x86_get_dispatch, supplied here with upstream's body: the calling
 * thread's dispatch table from glapi's TSD key (EAX; the stubs then jump
 * through it). The vendored file is unchanged. */
#include "mapi/u_current.h"
extern struct u_tsd u_current_table_tsd;
void *x86_get_dispatch(void);
void *x86_get_dispatch(void) { return pthread_getspecific(u_current_table_tsd.key); }
