/* The metadata-only fixture must never invoke an execution backend.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <stdlib.h>
int w16ui_fail(struct w16ui *c,uint32_t error,const char *why) { c->error=error;c->reason=why;return 0; }
int w16ui_special(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,struct w16ui_scope *s,uintptr_t *v) {
    (void)c;(void)e;(void)a;(void)s;(void)v;abort();
}
int w16ui_begin(struct w16ui *c,struct w16ui_scope *s,const struct w16ui_message *m,uintptr_t p,int post) {
    (void)c;(void)s;(void)m;(void)p;(void)post;abort();
}
void w16ui_cancel(struct w16ui *c,struct w16ui_scope *s) { (void)c;(void)s;abort(); }
int w16ui_handle32(struct w16ui *c,unsigned k,uint16_t h,uintptr_t *v) { (void)c;(void)k;(void)h;(void)v;abort(); }
int w16ui_window32(struct w16ui *c,uint16_t h,uintptr_t *v) { (void)c;(void)h;(void)v;abort(); }
int w16ui_handle16(struct w16ui *c,unsigned k,uintptr_t h,uint16_t *v) { (void)c;(void)k;(void)h;(void)v;abort(); }
int w16ui_forget(struct w16ui *c,unsigned k,uint16_t h) { (void)c;(void)k;(void)h;abort(); }
int w16ui_multimedia_poll(struct w16ui *c){(void)c;abort();}
int w16ui_modeless_collect(struct w16ui *c){(void)c;abort();}
int (*w16ui_comm_poll_hook)(struct w16ui *);   /* core.c's, not linked here */
void *w16ui_scope_block(struct w16ui *c,struct w16ui_scope *s,uint32_t n) { (void)c;(void)s;(void)n;abort(); }
void *w16ui_scope_string(struct w16ui *c,struct w16ui_scope *s,uint32_t n,int a) { (void)c;(void)s;(void)n;(void)a;abort(); }
uint32_t w16ui_record_size16(unsigned r) { (void)r;abort(); }
uint32_t w16ui_record_size32(unsigned r) { (void)r;abort(); }
int w16ui_record16(struct w16ui *c,unsigned r,const void *in,void *out) { (void)c;(void)r;(void)in;(void)out;abort(); }
int w16ui_record32(struct w16ui *c,unsigned r,const void *in,void *out) { (void)c;(void)r;(void)in;(void)out;abort(); }
