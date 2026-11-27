/* SPDX-License-Identifier: MIT; private DRI platform hooks. */
#ifndef CM_UC_PLATFORM_H
#define CM_UC_PLATFORM_H
#include <stddef.h>
struct via_context;
struct via_renderbuffer;
int cm_uc_draw(struct via_context *,struct via_renderbuffer *);
void cm_uc_front(struct via_context *);
int cm_uc_memory(int,unsigned long,void *);
int cm_uc_idle(int);
void cm_uc_yield(void);
void cm_uc_span(struct via_context *,int);
#endif
