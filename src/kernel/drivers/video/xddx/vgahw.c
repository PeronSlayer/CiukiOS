/* X server vgaHW service over the existing standard VGA transport.
 * Caller pins VGA ports/aperture; no hardware lease is created here.
 * SPDX-License-Identifier: MIT */
#include "include/vgahw.h"
#define FONTS 2u
#define CMAP 4u
#if __STDC_HOSTED__
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
static void to_record(struct xddx_vga *v,const cvga_state *s)
{
    memcpy(v->CRTC,s->crtc,25);memcpy(v->Sequencer,s->seq,5);
    memcpy(v->Graphics,s->gc,9);memcpy(v->Attribute,s->attr,21);
    memcpy(v->DAC,s->dac,768);v->MiscOutReg=s->misc;
}
int xddx_vga_save(struct xddx_vgahw *h,struct xddx_vga *v,unsigned flags)
{
    if (!h || !v || !h->bus.in || !h->bus.out || (flags&~7u)) return -22;
    h->saved.enable=1;h->saved.attr_index=0x20;h->saved.dac_mask=255;
    vga_hardware_read_registers(&h->saved,&h->bus,false);
    if ((flags&FONTS) && !(h->saved.attr[16]&1)) {
        if (!h->bus.read || !h->bus.write) return -95;
        vga_hardware_capture_planes(&h->saved,&h->bus);h->fonts=true;
    }
    to_record(v,&h->saved);
    if((flags&FONTS) && h->fonts)return xddx_vga_restore(h,v,1);
    return 0;
}
static void current_record(const struct vga_hardware_bus *b,struct xddx_vga *v)
{
    v->MiscOutReg=b->in(b->arg,0x3cc);uint16_t c=(v->MiscOutReg&1)?0x3d4:0x3b4;
    for(unsigned i=0;i<5;i++){b->out(b->arg,0x3c4,(uint8_t)i);v->Sequencer[i]=b->in(b->arg,0x3c5);}
    for(unsigned i=0;i<25;i++){b->out(b->arg,c,(uint8_t)i);v->CRTC[i]=b->in(b->arg,c+1);}
    for(unsigned i=0;i<9;i++){b->out(b->arg,0x3ce,(uint8_t)i);v->Graphics[i]=b->in(b->arg,0x3cf);}
    for(unsigned i=0;i<21;i++){(void)b->in(b->arg,c+6);b->out(b->arg,0x3c0,(uint8_t)i);v->Attribute[i]=b->in(b->arg,0x3c1);}
    b->out(b->arg,0x3c7,0);for(unsigned i=0;i<768;i++)v->DAC[i]=b->in(b->arg,0x3c9);
}
int xddx_vga_restore(struct xddx_vgahw *h,const struct xddx_vga *v,unsigned flags)
{
    if (!h || !v || (flags&~7u)) return -22;
    /* Font storage belongs to this snapshot for the complete VT lifetime.
     * Native graphics restores never overwrite it with uninitialised planes. */
    if ((flags&FONTS) && h->fonts) {
        struct xddx_vga current;current_record(&h->bus,&current);
        vga_hardware_load_blanked(&h->saved,&h->bus);
        /* As vgaHWRestoreFonts, retain the caller's current mode and DAC
         * around the plane transfer. MODE/CMAP below apply only if asked. */
        int e=xddx_vga_restore(h,&current,1|CMAP);if(e)return e;
    }
    const struct vga_hardware_bus *b=&h->bus;
    uint16_t c=(v->MiscOutReg&1)?0x3d4:0x3b4;
    if (flags&1) {
        b->out(b->arg,0x3c2,v->MiscOutReg);
        for (unsigned i=0;i<5;i++) { b->out(b->arg,0x3c4,(uint8_t)i);b->out(b->arg,0x3c5,v->Sequencer[i]); }
        b->out(b->arg,c,17);b->out(b->arg,c+1,v->CRTC[17]&127);
        for (unsigned i=0;i<25;i++) { b->out(b->arg,c,(uint8_t)i);b->out(b->arg,c+1,v->CRTC[i]); }
        for (unsigned i=0;i<9;i++) { b->out(b->arg,0x3ce,(uint8_t)i);b->out(b->arg,0x3cf,v->Graphics[i]); }
        for (unsigned i=0;i<21;i++) {
            (void)b->in(b->arg,c+6);b->out(b->arg,0x3c0,(uint8_t)i);b->out(b->arg,0x3c0,v->Attribute[i]);
        }
        (void)b->in(b->arg,c+6);b->out(b->arg,0x3c0,0x20);
    }
    if (flags&CMAP) {
        b->out(b->arg,0x3c6,255);b->out(b->arg,0x3c8,0);
        for (unsigned i=0;i<768;i++) b->out(b->arg,0x3c9,v->DAC[i]);
    }
    return 0;
}
int xddx_vga_protect(struct xddx_vgahw *h,bool protect)
{
    if (!h || !h->bus.in || !h->bus.out) return -22;
    const struct vga_hardware_bus *b=&h->bus;
    b->out(b->arg,0x3c4,1);uint8_t sr=b->in(b->arg,0x3c5);
    b->out(b->arg,0x3c4,0);b->out(b->arg,0x3c5,protect?1:3);
    b->out(b->arg,0x3c4,1);b->out(b->arg,0x3c5,protect?(sr|32):(sr&~32));
    return 0;
}
