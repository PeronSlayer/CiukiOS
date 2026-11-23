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
/* fx-dosblack: the flat-panel output of a mobile Savage (Savage/MX/IX,
 * SuperSavage), read and, with `enable`, switched on exactly as the
 * upstream drivers' DPMS "on" does for a panel display: X.Org
 * xf86-video-savage 2.3.9 SavageDPMS (savage_driver.c 4533-4543, DisplayType
 * MT_LCD outside the Twister/UseBIOS branch: "SR31 bit 4 - FP enable",
 * SR31 |= 10h) and Linux v6.12 savagefb_blank(FB_BLANK_UNBLANK) (same
 * write), which savagefb_resume calls after savage_init_hw and
 * savagefb_set_par. The panel counts only while the video BIOS marks it an
 * active display (CR6B bit 1 "ActiveLCD", X.Org SavageGetPanelInfo and
 * Linux savage_init_hw: otherwise DisplayType becomes CRT and SR31 is never
 * written). SR0Dh (CRT-only DPMS in all three drivers) and SR30h are read
 * for the record only. The CR38h/CR39h/SR08h locks and the CRTC/sequencer
 * indexes are given back as ciuki_panel_savage does. */
enum { CIUKI_PANEL_INACTIVE=0, CIUKI_PANEL_OFF=1, CIUKI_PANEL_ON=2, CIUKI_PANEL_ENABLED=3 };
struct ciuki_panel_power {
    uint8_t cr6b, sr08, sr0d, sr30, sr31, sr31_after;
    uint8_t action; /* CIUKI_PANEL_* */
};
static inline const char *ciuki_panel_action_name(unsigned action)
{
    return action==CIUKI_PANEL_ENABLED ? "enabled" : action==CIUKI_PANEL_ON ? "on" :
           action==CIUKI_PANEL_OFF ? "off" : "inactive";
}
static inline unsigned ciuki_panel_savage_power(const struct ciuki_panel_io *io,int enable,struct ciuki_panel_power *out)
{
    unsigned cp=(io->in(io->ctx,0x3cc)&1) ? 0x3d4 : 0x3b4;
    unsigned ci=io->in(io->ctx,cp),si=io->in(io->ctx,0x3c4);
    unsigned lock38=ciuki_panel_read(io,cp,0x38),lock39=ciuki_panel_read(io,cp,0x39);
    ciuki_panel_write(io,cp,0x38,0x48);ciuki_panel_write(io,cp,0x39,0xa5);
    unsigned lock8=ciuki_panel_read(io,0x3c4,8);
    ciuki_panel_write(io,0x3c4,8,6);
    struct ciuki_panel_power p={0};
    p.cr6b=(uint8_t)ciuki_panel_read(io,cp,0x6b);p.sr08=(uint8_t)lock8;
    p.sr0d=(uint8_t)ciuki_panel_read(io,0x3c4,0x0d);p.sr30=(uint8_t)ciuki_panel_read(io,0x3c4,0x30);
    p.sr31=p.sr31_after=(uint8_t)ciuki_panel_read(io,0x3c4,0x31);
    if (!(p.cr6b&2) || p.cr6b==0xff) p.action=CIUKI_PANEL_INACTIVE;
    else if (p.sr31&0x10) p.action=CIUKI_PANEL_ON;
    else if (!enable) p.action=CIUKI_PANEL_OFF;
    else {
        ciuki_panel_write(io,0x3c4,0x31,p.sr31|0x10u);
        p.sr31_after=(uint8_t)ciuki_panel_read(io,0x3c4,0x31);
        p.action=(p.sr31_after&0x10) ? CIUKI_PANEL_ENABLED : CIUKI_PANEL_OFF;
    }
    ciuki_panel_write(io,0x3c4,8,lock8);
    ciuki_panel_write(io,cp,0x39,lock39);ciuki_panel_write(io,cp,0x38,lock38);
    io->out(io->ctx,0x3c4,si);io->out(io->ctx,cp,ci);
    if (out) *out=p;
    return p.action;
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
