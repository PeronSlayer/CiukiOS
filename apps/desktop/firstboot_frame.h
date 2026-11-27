/* SPDX-License-Identifier: MIT -- first-boot toolkit scene on the compositor. */
#ifndef CIUKI_FIRSTBOOT_FRAME_H
#define CIUKI_FIRSTBOOT_FRAME_H
#include "firstboot.h"
#include "desktop.h"
struct fb_frame { struct firstboot *view; uint32_t *canvas; unsigned dpi; };
static inline void fb_frame_update(struct fb_frame *f,const uint32_t *portrait)
{
    struct du_canvas c={f->canvas,640,480,{0,0,640,480}};
    desk_theme_logical(1);fb_draw(f->view,&c,portrait);desk_theme_logical(0);
}
static inline void fb_frame_origin(const struct desktop *d,const struct fb_frame *f,int *x,int *y)
{
    *x=((int)d->width-(640*(int)f->dpi+48)/96)/2;
    *y=((int)d->height-(480*(int)f->dpi+48)/96)/2;
}
static inline void fb_frame_paint(struct desktop *d,struct desk_box clip)
{
    struct fb_frame *f=d->system_context;
    int w=(640*(int)f->dpi+48)/96,h=(480*(int)f->dpi+48)/96,ox,oy;
    fb_frame_origin(d,f,&ox,&oy);
    for(int y=clip.y;y<clip.y+clip.h;y++)for(int x=clip.x;x<clip.x+clip.w;x++) {
        int sx=((2*(x-ox)+1)*640)/(2*w),sy=((2*(y-oy)+1)*480)/(2*h);
        d->pixels[(size_t)y*d->width+x]=x<ox||y<oy||x>=ox+w||y>=oy+h ? 0x0a3d62 : f->canvas[sy*640+sx];
    }
}
#endif
