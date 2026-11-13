/* Read-only panel discovery, with index/lock restoration.
 * Independent register equations from X.Org SavageGetPanelInfo and Linux
 * neo_scan_monitor; docs/validation/fx-edid.md. SPDX-License-Identifier: MIT */
#ifndef CIUKI_PANEL_H
#define CIUKI_PANEL_H
#include <stdint.h>
struct ciuki_panel_io {
    void *ctx;
    uint8_t (*in)(void *,uint16_t);
    void (*out)(void *,uint16_t,uint8_t);
};
static inline uint8_t ciuki_panel_read(const struct ciuki_panel_io *io,unsigned port,unsigned reg)
{ io->out(io->ctx,port,reg);return io->in(io->ctx,port+1); }
static inline void ciuki_panel_write(const struct ciuki_panel_io *io,unsigned port,unsigned reg,unsigned value)
{ io->out(io->ctx,port,reg);io->out(io->ctx,port+1,value); }
static inline int ciuki_panel_savage(const struct ciuki_panel_io *io,uint16_t *w,uint16_t *h)
{
    unsigned cp=(io->in(io->ctx,0x3cc)&1) ? 0x3d4 : 0x3b4;
    unsigned ci=io->in(io->ctx,cp),si=io->in(io->ctx,0x3c4);
    unsigned lock38=ciuki_panel_read(io,cp,0x38),lock39=ciuki_panel_read(io,cp,0x39);
    ciuki_panel_write(io,cp,0x38,0x48);ciuki_panel_write(io,cp,0x39,0xa5);
    unsigned lock8=ciuki_panel_read(io,0x3c4,8);
    ciuki_panel_write(io,0x3c4,8,6);
    unsigned active=ciuki_panel_read(io,cp,0x6b);
    unsigned x=ciuki_panel_read(io,0x3c4,0x61),xh=ciuki_panel_read(io,0x3c4,0x66);
    unsigned y=ciuki_panel_read(io,0x3c4,0x69),yh=ciuki_panel_read(io,0x3c4,0x6e);
    ciuki_panel_write(io,0x3c4,8,lock8);
    ciuki_panel_write(io,cp,0x39,lock39);ciuki_panel_write(io,cp,0x38,lock38);
    io->out(io->ctx,0x3c4,si);io->out(io->ctx,cp,ci);
    if (!(active&2) || (active&x&xh&y&yh)==255) return 0;
    unsigned width=(x+((xh&2)<<7)+1)*8,height=y+((yh&0x70)<<4)+1;
    if (width<320 || width>4096 || height<200 || height>4096) return 0;
    *w=width;*h=height;return 1;
}
static inline int ciuki_panel_neomagic(const struct ciuki_panel_io *io,uint16_t *w,uint16_t *h)
{
    unsigned index=io->in(io->ctx,0x3ce),lock=ciuki_panel_read(io,0x3ce,9);
    ciuki_panel_write(io,0x3ce,9,0x26);
    unsigned panel=ciuki_panel_read(io,0x3ce,0x20);
    ciuki_panel_write(io,0x3ce,9,lock);io->out(io->ctx,0x3ce,index);
    unsigned size=(panel>>3)&3;
    if (panel==255 || !(panel&2) || size==3) return 0;
    static const uint16_t widths[]={640,800,1024},heights[]={480,600,768};
    *w=widths[size];*h=heights[size];return 1;
}
#endif
