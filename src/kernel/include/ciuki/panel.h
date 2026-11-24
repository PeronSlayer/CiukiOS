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
 * indexes are given back as ciuki_panel_savage does.
 *
 * fx-panelbios round 2: `enable` CIUKI_PANEL_POWER_OFF switches a lit
 * active panel off the same way, as the upstream DPMS "off" does for a
 * panel outside the Twister/UseBIOS branch (SavageDPMS DPMSModeStandby/
 * Suspend/Off: SR31 &= ~10h; Linux savagefb_blank for any blank level other
 * than FB_BLANK_UNBLANK: same write); the action is then
 * CIUKI_PANEL_DISABLED. */
enum { CIUKI_PANEL_INACTIVE=0, CIUKI_PANEL_OFF=1, CIUKI_PANEL_ON=2, CIUKI_PANEL_ENABLED=3, CIUKI_PANEL_DISABLED=4 };
enum { CIUKI_PANEL_POWER_READ=0, CIUKI_PANEL_POWER_ON=1, CIUKI_PANEL_POWER_OFF=2 };
struct ciuki_panel_power {
    uint8_t cr6b, sr08, sr0d, sr30, sr31, sr31_after;
    uint8_t action; /* CIUKI_PANEL_* */
};
static inline const char *ciuki_panel_action_name(unsigned action)
{
    return action==CIUKI_PANEL_ENABLED ? "enabled" : action==CIUKI_PANEL_ON ? "on" :
           action==CIUKI_PANEL_OFF ? "off" : action==CIUKI_PANEL_DISABLED ? "disabled" : "inactive";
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
    else if (enable==CIUKI_PANEL_POWER_OFF) {
        if (!(p.sr31&0x10)) p.action=CIUKI_PANEL_OFF;
        else {
            ciuki_panel_write(io,0x3c4,0x31,p.sr31&~0x10u);
            p.sr31_after=(uint8_t)ciuki_panel_read(io,0x3c4,0x31);
            p.action=(p.sr31_after&0x10) ? CIUKI_PANEL_ON : CIUKI_PANEL_DISABLED;
        }
    }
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
/* fx-panelbios (T23 boots 77-78: the video BIOS came up with the flat panel
 * disabled, SR31 bit 4 clear while CR6B still named the LCD, and every
 * later video BIOS mode set turned it off again, so a Quake III mode set
 * through the Savage DDX left the screen dark while the game ran).
 *
 * The BIOS is told first, the upstream way: xf86-video-savage 2.3.9
 * savage_vbe.c SavageSetPanelEnabled(psav, TRUE) is SavageGetDevice (INT 10h
 * AX=4F14h BX=0103h "get active devices", CX low nibble), CX |= LCD_ACTIVE
 * (savage_regs.h: CRT_ACTIVE 01h, LCD_ACTIVE 02h, TV_ACTIVE 04h) and
 * AX=4F14h BX=0003h "set active devices" (savage_vbe.h S3_GET_ACTIVE_DISP,
 * S3_SET_ACTIVE_DISP; the S3 Mobile/Desktop Video BIOS External Interface
 * Specification 3.02+ that header cites). The s3switch 0.1 utility (T. N.
 * Roberts) issues the same 0003h call on a running mode with no mode set
 * after it. Upstream reads neither status; here a transport failure or a
 * status other than 004Fh is a refusal, and the panel is then switched on
 * by its register exactly as before (SR31 |= 10h, ciuki_panel_savage_power:
 * upstream SavageDPMS and Linux savagefb_blank). The BIOS's answer is
 * verified in SR31: a call that returned 004Fh but left the panel dark also
 * falls back to the register. */
#define CIUKI_PANEL_S3_EXTBIOS 0x4f14u
#define CIUKI_PANEL_S3_GET_ACTIVE 0x0103u
#define CIUKI_PANEL_S3_SET_ACTIVE 0x0003u
#define CIUKI_PANEL_LCD_ACTIVE 0x02u
#define CIUKI_PANEL_DEVICES_UNKNOWN 0xffu
enum { CIUKI_PANEL_METHOD_NONE=0, CIUKI_PANEL_METHOD_BIOS=1, CIUKI_PANEL_METHOD_REGISTER=2 };
struct ciuki_panel_bios {
    void *ctx;
    /* One INT 10h AX=4F14h call, BX=function, CX=*cx in and out (all other
     * input registers zero, as SavageClearVM86Regs leaves them). 0 when the
     * firmware ran (*ax = its AX), a negative errno when it did not. */
    int (*s3)(void *ctx,uint16_t function,uint16_t *cx,uint16_t *ax);
};
struct ciuki_panel_fix {
    struct ciuki_panel_power power; /* sr31: found, sr31_after: left; action: the result */
    uint8_t method;                 /* CIUKI_PANEL_METHOD_*: what switched it on (or off, or stands) */
    uint8_t devices_old, devices_new; /* 4F14h/0103h CX & 0Fh, or CIUKI_PANEL_DEVICES_UNKNOWN */
    uint16_t bios_ax;               /* AX of the get or the set that decided (the set when it ran) */
    int bios_error;                 /* 0, its transport error, or -5 for a status other than 004Fh */
    /* fx-panelbios round 2: the read-back after a successful set, kept apart
     * from the set's result (readback_ax 0000h: it did not run). */
    uint16_t readback_ax;
    int readback_error;             /* 0, its transport error, or -5 for a status other than 004Fh */
    /* The first transport failure of any of these 4F14h calls (the firmware
     * did not complete: fault, timeout, spent budget), 0 when every call ran.
     * A BIOS status refusal is not one. The firmware broker returns it as the
     * result of its transaction (biosvm.c ddx_int10, biosvm_video_panel_sync). */
    int transport_error;
};
static inline const char *ciuki_panel_method_name(unsigned method)
{
    return method==CIUKI_PANEL_METHOD_BIOS ? "bios" : method==CIUKI_PANEL_METHOD_REGISTER ? "register" : "none";
}
/* One S3 call: 0, the transport error (also kept in f->transport_error), or
 * -5 for a status other than 004Fh. *ax is the firmware's AX (0 if it did
 * not run). */
static inline int ciuki_panel_s3_call(const struct ciuki_panel_bios *b,uint16_t function,uint16_t *cx,uint16_t *ax,
    struct ciuki_panel_fix *f)
{
    *ax=0;
    int e=b->s3(b->ctx,function,cx,ax);
    if (e) { if (!f->transport_error) f->transport_error=e; return e; }
    return *ax!=0x004f ? -5 : 0;
}
/* SavageSetPanelEnabled(psav, TRUE), with the device set read back. The
 * return is the get/set result only; the read-back's own result is in
 * f->readback_ax/readback_error (and a transport failure of it in
 * f->transport_error). */
static inline int ciuki_panel_bios_enable(const struct ciuki_panel_bios *b,struct ciuki_panel_fix *f)
{
    uint16_t cx=0;
    int e=ciuki_panel_s3_call(b,CIUKI_PANEL_S3_GET_ACTIVE,&cx,&f->bios_ax,f);
    if (e) return e;
    f->devices_old=(uint8_t)(cx&0xf);
    cx=(uint16_t)(f->devices_old|CIUKI_PANEL_LCD_ACTIVE);
    e=ciuki_panel_s3_call(b,CIUKI_PANEL_S3_SET_ACTIVE,&cx,&f->bios_ax,f);
    if (e) return e;
    cx=0;
    f->readback_error=ciuki_panel_s3_call(b,CIUKI_PANEL_S3_GET_ACTIVE,&cx,&f->readback_ax,f);
    if (!f->readback_error) f->devices_new=(uint8_t)(cx&0xf);
    return 0;
}
/* Make the BIOS and the panel agree. Acts only on an active panel (CR6B
 * names the LCD: the owner's display choice, Fn+F7 or the BIOS setup, is
 * kept) that is dark, or, with bios_stale, also on a lit one whose light
 * the BIOS did not set (the boot lit it by register before the firmware
 * broker existed). Returns the final CIUKI_PANEL_* action; a transport
 * failure of the BIOS calls is in out->transport_error (the register
 * fallback has still run). */
static inline unsigned ciuki_panel_savage_sync(const struct ciuki_panel_io *io,const struct ciuki_panel_bios *b,
    int bios_stale,struct ciuki_panel_fix *out)
{
    struct ciuki_panel_fix f={.devices_old=CIUKI_PANEL_DEVICES_UNKNOWN,.devices_new=CIUKI_PANEL_DEVICES_UNKNOWN};
    unsigned found=ciuki_panel_savage_power(io,CIUKI_PANEL_POWER_READ,&f.power);
    if (found==CIUKI_PANEL_INACTIVE || (found==CIUKI_PANEL_ON && !bios_stale)) { if (out) *out=f; return found; }
    struct ciuki_panel_power now;
    if (b && b->s3) {
        f.bios_error=ciuki_panel_bios_enable(b,&f);
        if (!f.bios_error && ciuki_panel_savage_power(io,CIUKI_PANEL_POWER_READ,&now)==CIUKI_PANEL_ON) {
            f.method=CIUKI_PANEL_METHOD_BIOS;f.power.sr31_after=now.sr31;
            f.power.action=found==CIUKI_PANEL_ON ? CIUKI_PANEL_ON : CIUKI_PANEL_ENABLED;
            if (out) *out=f;
            return f.power.action;
        }
        if (!f.bios_error) f.bios_error=-5; /* 004Fh, but SR31 still dark */
    } else f.bios_error=-95;
    unsigned after=ciuki_panel_savage_power(io,CIUKI_PANEL_POWER_ON,&now);
    f.power.sr31_after=now.sr31_after;
    f.method=after==CIUKI_PANEL_ENABLED || after==CIUKI_PANEL_ON ? CIUKI_PANEL_METHOD_REGISTER : CIUKI_PANEL_METHOD_NONE;
    f.power.action=(uint8_t)(after==CIUKI_PANEL_ON && found!=CIUKI_PANEL_ON ? CIUKI_PANEL_ENABLED : after);
    if (out) *out=f;
    return f.power.action;
}
/* A video BIOS call that sets a mode: VBE 4F02h, INT 10h AH=00h, and the
 * VBE 4F04h DL=02h state restore (it reloads the mode registers). */
static inline int ciuki_panel_mode_call(unsigned interrupt,uint16_t ax,uint16_t dx)
{ return interrupt==0x10 && (ax==0x4f02 || (ax>>8)==0 || (ax==0x4f04 && (dx&0xff)==2)); }
/* Every video BIOS mode set ends with the panel as it was before the call
 * (dosvm_fullscreen.c does this for a DOS full screen since fx-dosblack).
 * begin reads it. end, for a panel lit before the call whose LCD CR6B still
 * names and SR31 now shows dark, relights it (ciuki_panel_savage_sync: BIOS
 * first, register fallback) and returns CIUKI_PANEL_ENABLED.
 *
 * fx-panelbios round 2: an active panel that was dark before the call
 * (upstream SavageDPMS/savagefb_blank switched it off by SR31 alone, the
 * screen blanking or DPMS off, which leaves the BIOS's device set naming
 * the LCD, for instance after the boot sync told it) stays dark even when
 * the BIOS mode set programs SR31 bit 4 from that device set: end switches
 * it off again the way it was switched off (SR31 &= ~10h,
 * CIUKI_PANEL_DISABLED, method register). A panel CR6B does not name
 * (Fn+F7, the BIOS setup, upstream CrtOnly) is the BIOS's choice and is
 * left alone in both directions. */
struct ciuki_panel_guard { uint8_t armed; struct ciuki_panel_power before; };
static inline void ciuki_panel_guard_begin(const struct ciuki_panel_io *io,struct ciuki_panel_guard *g)
{ g->armed=ciuki_panel_savage_power(io,CIUKI_PANEL_POWER_READ,&g->before)==CIUKI_PANEL_ON; }
static inline unsigned ciuki_panel_guard_end(const struct ciuki_panel_io *io,const struct ciuki_panel_bios *b,
    const struct ciuki_panel_guard *g,struct ciuki_panel_fix *out)
{
    struct ciuki_panel_fix f={.devices_old=CIUKI_PANEL_DEVICES_UNKNOWN,.devices_new=CIUKI_PANEL_DEVICES_UNKNOWN};
    if (!g->armed) {
        if (g->before.action!=CIUKI_PANEL_OFF) { f.power=g->before; if (out) *out=f; return g->before.action; }
        unsigned now=ciuki_panel_savage_power(io,CIUKI_PANEL_POWER_OFF,&f.power);
        if (now==CIUKI_PANEL_DISABLED) f.method=CIUKI_PANEL_METHOD_REGISTER;
        if (out) *out=f;
        return now;
    }
    unsigned now=ciuki_panel_savage_power(io,CIUKI_PANEL_POWER_READ,&f.power);
    if (now!=CIUKI_PANEL_OFF) { if (out) *out=f; return now; }
    return ciuki_panel_savage_sync(io,b,0,out);
}
/* Whether a guarded call changed (or could not keep) the panel's state, so
 * the broker records it: a lit panel that is not simply still lit, or a
 * dark one that is not simply still dark. */
static inline int ciuki_panel_guard_changed(const struct ciuki_panel_guard *g,unsigned action)
{
    return g->armed ? action!=CIUKI_PANEL_ON :
        g->before.action==CIUKI_PANEL_OFF && action!=CIUKI_PANEL_OFF && action!=CIUKI_PANEL_INACTIVE;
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
