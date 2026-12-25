/* SiS display event adapter. Chip programming belongs to the complete DDX.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "sis.h"
bool sis_mode_supported(const struct fb_device *d)
{
    if (!d || !d->present || !d->mapped || !d->width || !d->height ||
        d->width>2048 || d->height>2048 || !d->pitch || d->pitch>0xffff ||
        (d->pitch&7u) || (uint64_t)d->pitch*d->height>d->size) return false;
    if (d->bpp==16) return d->red_size==5 && d->red_pos==11 &&
        d->green_size==6 && d->green_pos==5 && d->blue_size==5 && !d->blue_pos &&
        d->pitch>=d->width*2;
    return d->bpp==32 && d->red_size==8 && d->red_pos==16 &&
        d->green_size==8 && d->green_pos==8 && d->blue_size==8 && !d->blue_pos &&
        d->pitch>=d->width*4;
}

void sis_quarantine(struct sis_engine *s,const char *reason)
{ s->quarantined=true; s->active=false; s->reason=reason; s->resident_first=s->resident_end=0; }
bool sis_cpu_ready(void *ctx) { return ((struct sis_engine *)ctx)->cpu_safe; }
unsigned sis_capabilities(void *ctx)
{
    struct sis_engine *s=ctx;
    return s->active && !s->quarantined ? 1u | (s->cursor_ok ? 2u : 0u) : 0;
}
void sis_pause(void *ctx,int (*pause)(void *),void *arg)
{ struct sis_engine *s=ctx; s->pause=pause; s->pause_arg=arg; }
static int checked(struct sis_engine *s,int e)
{
    if (e && e!=-EOPNOTSUPP && e!=-EINVAL && e!=-EBUSY) {
        s->cpu_safe=false; s->timeouts+=(e==-ETIMEDOUT);
        sis_quarantine(s,"ddx_fault");
    }
    return e;
}
int sis_engine_start(struct sis_engine *s)
{
    if (!s || s->quarantined || !sis_mode_supported(&s->fb) || !s->ddx_start) return -EOPNOTSUPP;
    return s->ddx_start(s);
}
int sis_sync(void *ctx)
{
    struct sis_engine *s=ctx;
    if (!s->ddx_ops.sync) return s->cpu_safe ? 0 : -EIO;
    s->waits++; if (s->io.drain) s->io.drain(s->io.ctx);
    int e=checked(s,s->ddx_ops.sync(s->ddx_ops.ctx));
    if (!e) s->cpu_safe=true;
    return e;
}
static bool rectangle(struct sis_engine *s,const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>=0 && r->height>=0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=s->fb.width &&
        ((uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->fb.height ||
         (s->resident_end && (uint32_t)r->y>=s->resident_first &&
          (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=s->resident_end));
}
int sis_fill(void *ctx,const struct fb_rect *r,uint32_t pixel)
{
    struct sis_engine *s=ctx;
    if (!rectangle(s,r)) return -EOPNOTSUPP;
    if (!s->active || s->quarantined || !s->ddx_ops.fill_rect) return -EIO;
    int e=checked(s,s->ddx_ops.fill_rect(s->ddx_ops.ctx,r,pixel));
    if (!e) { s->operations++; s->cpu_safe=true; }
    return e;
}
int sis_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    struct sis_engine *s=ctx;
    struct fb_rect dst={x,y,r ? r->width : 0,r ? r->height : 0};
    if (!rectangle(s,r) || !rectangle(s,&dst)) return -EOPNOTSUPP;
    if (!s->active || s->quarantined || !s->ddx_ops.copy_rect) return -EIO;
    int e=checked(s,s->ddx_ops.copy_rect(s->ddx_ops.ctx,r,x,y));
    if (!e) { s->operations++; s->cpu_safe=true; }
    return e;
}
int sis_pattern(void *ctx,const struct fb_rect *r,const uint8_t pattern[8],uint32_t fg,uint32_t bg)
{
    struct sis_engine *s=ctx;
    if (!rectangle(s,r) || !pattern) return -EOPNOTSUPP;
    if (!s->active || s->quarantined || !s->ddx_ops.pattern_rect) return -EIO;
    int e=checked(s,s->ddx_ops.pattern_rect(s->ddx_ops.ctx,r,pattern,fg,bg));
    if (!e) { s->operations++; s->cpu_safe=true; }
    return e;
}
int sis_invert(void *ctx,const struct fb_rect *r) { (void)ctx;(void)r; return -EOPNOTSUPP; }
int sis_wait_vblank(void *ctx)
{
    struct sis_engine *s=ctx;
    return s->active && !s->quarantined && s->ddx_ops.wait_vblank ? s->ddx_ops.wait_vblank(s->ddx_ops.ctx) : -EOPNOTSUPP;
}
int sis_dpms(void *ctx,int mode)
{
    struct sis_engine *s=ctx;
    if (mode<0 || mode>3 || !s->active || s->quarantined || !s->ddx_ops.dpms) return -EOPNOTSUPP;
    return checked(s,s->ddx_ops.dpms(s->ddx_ops.ctx,mode));
}
int sis_stop(void *ctx)
{
    struct sis_engine *s=ctx;
    if (!s->ddx_ops.stop) return s->configured ? -EIO : 0;
    int e=checked(s,s->ddx_ops.stop(s->ddx_ops.ctx));
    if (!e) { s->active=s->configured=s->touched=s->cursor_enabled=s->cursor_loaded=false; s->cpu_safe=true; }
    return e;
}
