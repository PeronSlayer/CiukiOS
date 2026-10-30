/* SPDX-License-Identifier: MIT */
#ifndef MP_RUNTIME_H
#define MP_RUNTIME_H
#include "media.h"
struct mp_runtime;
struct mp_runtime *mp_runtime_start(void (*)(void *),void *);
int mp_runtime_send(struct mp_runtime *,const struct mp_request *);
int mp_runtime_read(struct mp_runtime *,struct mp_reply *);
void mp_runtime_destroy(struct mp_runtime *);
#endif
