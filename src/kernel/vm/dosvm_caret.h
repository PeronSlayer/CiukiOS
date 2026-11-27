/* SPDX-License-Identifier: GPL-2.0-only
 * Window-only caret policy. Character blink and physical VGA stay guest-owned. */
#ifndef CIUKI_DOSVM_CARET_H
#define CIUKI_DOSVM_CARET_H
#include "../../shared/caret_clock.h"
#include "virtual_vga.h"
struct dosvm_caret_clock {
    uint64_t next;
    uint32_t blink_ms, position;
    int on, system, focused;
};
static inline unsigned dosvm_caret_phase(struct dosvm_caret_clock *c,const cvga_state *v,
                                       uint64_t tick,int text,int fullscreen,unsigned phase)
{
    if(!c->system || fullscreen)return phase;
    uint32_t position=((uint32_t)v->crtc[14]<<24)|((uint32_t)v->crtc[15]<<16)|
        ((uint32_t)v->crtc[10]<<8)|v->crtc[11];
    if(position!=c->position) {c->position=position;c->next=0;}
    int active=c->focused && text && !(v->crtc[10]&32);
    du_caret_step(tick*1000000,c->blink_ms,active,&c->on,&c->next);
    return (phase&~CVGA_CURSOR_VISIBLE)|(active && c->on ? CVGA_CURSOR_VISIBLE : 0);
}
#endif
