/* Event conversion only: all register sequences are upstream's.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "ddx.h"
#if __STDC_HOSTED__
#include <errno.h>
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
bool cirrus_ddx_describe(uint16_t id, const struct fb_device *f, struct xddx_layout *l, struct xddx_mode *m)
{
    if (!f || !f->present || !f->mapped || !f->width || !f->height || !f->pitch || f->windowed) return false;
    unsigned bytes=f->bpp/8,depth=f->bpp;
    if (f->bpp==8) {}
    else if (f->blue_pos) return false;
    else if (f->bpp==16 && f->blue_size==5 && f->green_pos==5 && f->red_size==5 &&
             ((f->green_size==6 && f->red_pos==11) || (f->green_size==5 && f->red_pos==10)))
        depth=f->green_size==5?15:16;
    else if ((f->bpp==24 || f->bpp==32) && f->blue_size==8 && f->green_size==8 && f->green_pos==8 &&
             f->red_size==8 && f->red_pos==16) depth=24;
    else return false;
    if (!bytes || f->pitch%bytes || (uint64_t)f->pitch*f->height>f->size) return false;
    *l=(struct xddx_layout){f->bpp,depth,f->pitch/bytes};*m=(struct xddx_mode){f->width,f->height,0};
    return !cirrus_port_mode_valid(id,l,m,0);
}
unsigned cirrus_ddx_capabilities(struct cirrus_ddx *d)
{
    struct cirrus_info i;cirrus_port_info(d->port,&i);
    if (i.state!=XDDX_ACTIVE || cirrus_port_fault(d->port)) return 0;
    return (i.accel?1u:0u) | (i.hw_cursor && d->layout.depth>8?2u:0u);
}
static bool inside(struct cirrus_ddx *d,const struct fb_rect *r)
{
    return r && r->x>=0 && r->y>=0 && r->width>0 && r->height>0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=d->fb.width &&
        (uint64_t)(uint32_t)r->y+(uint32_t)r->height<=d->fb.height;
}
int cirrus_ddx_fill(struct cirrus_ddx *d,const struct fb_rect *r,uint32_t v)
{return inside(d,r)?cirrus_port_fill(d->port,r->x,r->y,r->width,r->height,v):-EOPNOTSUPP;}
int cirrus_ddx_copy(struct cirrus_ddx *d,const struct fb_rect *r,int32_t x,int32_t y)
{
    struct fb_rect to={x,y,r?r->width:0,r?r->height:0};
    return inside(d,r) && inside(d,&to)?cirrus_port_copy(d->port,r->x,r->y,x,y,r->width,r->height):-EOPNOTSUPP;
}
int cirrus_ddx_pattern(struct cirrus_ddx *d,const struct fb_rect *r,const uint8_t b[8],uint32_t fg,uint32_t bg)
{return inside(d,r) && b?cirrus_port_pattern(d->port,r->x,r->y,r->width,r->height,b,fg,bg):-EOPNOTSUPP;}
int cirrus_ddx_cursor_set(struct cirrus_ddx *d,const struct accel_cursor *cursor)
{
    if (!cursor) return -EINVAL;
    if (!(cirrus_ddx_capabilities(d)&2)) return -EOPNOTSUPP;
    memset(d->source,0,sizeof(d->source));memset(d->mask,0,sizeof(d->mask));
    for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++){
        if (cursor->image[y]&(1u<<(31-x))) d->source[y*8+x/8]|=(uint8_t)(1u<<(x&7));
        if (cursor->mask[y]&(1u<<(31-x))) d->mask[y*8+x/8]|=(uint8_t)(1u<<(x&7));
    }
    uint32_t colors[2]={cursor->background,cursor->foreground};
    if(d->layout.depth!=24)for(unsigned i=0;i<2;i++){
        unsigned shift=d->layout.depth==15?10:11,gbits=d->layout.depth==15?5:6;
        unsigned r=colors[i]>>shift&31,g=colors[i]>>5&((1u<<gbits)-1),b=colors[i]&31;
        colors[i]=(r*255/31)<<16 | (g*255/((1u<<gbits)-1))<<8 | b*255/31;
    }
    int e=cirrus_port_cursor_image(d->port,d->source,d->mask);
    if(!e)e=cirrus_port_cursor_colors(d->port,colors[0],colors[1]);
    d->shape=!e;return e;
}
