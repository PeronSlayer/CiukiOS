/* SiS cursor events on the upstream DDX. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "sis.h"
static int result(struct sis_engine *s,int e)
{
    if (e && e!=-EOPNOTSUPP && e!=-EINVAL && e!=-EBUSY) { s->cpu_safe=false; sis_quarantine(s,"ddx_cursor_fault"); }
    return e;
}
bool sis_cursor_hide(struct sis_engine *s)
{
    if (!s->ddx || !s->cursor_ok) { s->cursor_enabled=false; return true; }
    if (!s->ddx_ops.cursor_show || result(s,s->ddx_ops.cursor_show(s->ddx_ops.ctx,false))) return false;
    s->cursor_enabled=false; return true;
}
int sis_cursor_set(void *ctx,const struct accel_cursor *c)
{
    struct sis_engine *s=ctx;
    if (!c || !s->cursor_ok) return -EOPNOTSUPP;
    if (!s->active || s->quarantined || !s->ddx_ops.cursor_set) return -EIO;
    int e=result(s,s->ddx_ops.cursor_set(s->ddx_ops.ctx,c));
    if (!e) s->cursor_loaded=true;
    return e;
}
int sis_cursor_move(void *ctx,int32_t x,int32_t y)
{
    struct sis_engine *s=ctx;
    if (!s->cursor_ok) return -EOPNOTSUPP;
    if (!s->active || s->quarantined || !s->ddx_ops.cursor_move) return -EIO;
    return result(s,s->ddx_ops.cursor_move(s->ddx_ops.ctx,x,y));
}
int sis_cursor_show(void *ctx,bool show)
{
    struct sis_engine *s=ctx;
    if (!s->cursor_ok) return -EOPNOTSUPP;
    if (!s->active || s->quarantined || !s->ddx_ops.cursor_show) return -EIO;
    if (show && !s->cursor_loaded) return -EINVAL;
    int e=result(s,s->ddx_ops.cursor_show(s->ddx_ops.ctx,show));
    if (!e) s->cursor_enabled=show;
    return e;
}
