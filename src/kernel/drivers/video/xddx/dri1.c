/* SPDX-License-Identifier: MIT */
#include "include/dri1.h"
int xddx_dri1_screen_init(struct xddx_dri1 *s,void *ctx,const struct xddx_dri1_ops *ops,uint32_t generation)
{
    if (!s || s->state || !ops || !ops->screen_init || !ops->finish_screen_init || !ops->resume || !ops->close_screen || !generation) return -22;
    int e=ops->screen_init(ctx);
    if (!e) {s->ctx=ctx;s->ops=ops;s->generation=generation;s->state=1;}
    return e;
}
int xddx_dri1_finish_screen_init(struct xddx_dri1 *s)
{
    if (!s || s->state!=1) return -16;
    int e=s->ops->finish_screen_init(s->ctx);if(!e)s->state=2;return e;
}
int xddx_dri1_resume(struct xddx_dri1 *s,uint32_t generation)
{
    if (!s || s->state!=2 || s->generation!=generation) return -16;
    return s->ops->resume(s->ctx);
}
int xddx_dri1_close_screen(struct xddx_dri1 *s)
{
    if (!s || !s->state) return -16;
    int e=s->ops->close_screen(s->ctx);if(!e)s->state=0;return e;
}
