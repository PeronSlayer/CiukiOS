/* VGA SoundSentry register effect; caller owns adapter, with IRQs disabled.
 * Never touches guest VRAM or the saved guest register model.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VGA_SENTRY_H
#define CIUKI_VGA_SENTRY_H
#include "vga_hardware.h"
struct vga_sentry { unsigned effect; uint8_t saved, shown; uint64_t until; };
static inline uint16_t sentry_status(const struct vga_hardware_bus *b)
{ return b->in(b->arg,0x3CC)&1 ? 0x3DA : 0x3BA; }
static inline void vga_sentry_restore(struct vga_sentry *s,const struct vga_hardware_bus *b)
{
    if (s->effect==3) {
        uint8_t index=b->in(b->arg,0x3C4);
        b->out(b->arg,0x3C4,1);
        uint8_t current=b->in(b->arg,0x3C5);
        b->out(b->arg,0x3C5,(current&~0x20u)|(s->saved&0x20u));
        b->out(b->arg,0x3C4,index);
    } else if (s->effect==2) {
        uint8_t index=b->in(b->arg,0x3C0);
        b->in(b->arg,sentry_status(b)); b->out(b->arg,0x3C0,0x31);
        /* A guest may have changed its border meanwhile. Keep that write. */
        if (b->in(b->arg,0x3C1)==s->shown) b->out(b->arg,0x3C0,s->saved);
        b->in(b->arg,sentry_status(b)); b->out(b->arg,0x3C0,index);
    }
    s->effect=0;
}
static inline void vga_sentry_begin(struct vga_sentry *s,const struct vga_hardware_bus *b,
                                     unsigned effect,int graphics,uint64_t now)
{
    if (s->effect || !effect) return;
    if (graphics && effect==2) effect=3;
    if (effect==3) {
        uint8_t index=b->in(b->arg,0x3C4);
        b->out(b->arg,0x3C4,1); s->saved=b->in(b->arg,0x3C5);
        b->out(b->arg,0x3C5,s->saved|0x20); b->out(b->arg,0x3C4,index);
    } else if (effect==2) {
        uint8_t index=b->in(b->arg,0x3C0);
        b->in(b->arg,sentry_status(b)); b->out(b->arg,0x3C0,0x31);
        s->saved=b->in(b->arg,0x3C1); s->shown=s->saved^0x3f;
        b->out(b->arg,0x3C0,s->shown);
        b->in(b->arg,sentry_status(b)); b->out(b->arg,0x3C0,index);
    } else return;
    s->effect=effect; s->until=now+250;
}
#endif
