/* EDID regressions: actual production decoder, no firmware or image.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/edid.h>
#include <ciuki/panel.h>
#include <ciuki/dos_video_modes.h>
/* Public hardware capture, AUO laptop panel. Raw bytes (no donor code):
 * https://github.com/linuxhw/EDID/blob/master/Digital/AU%20Optronics/AUO4B2D/69C8C7B0F6C7
 * 1920x1080, 144.8 MHz, 60.053484 Hz; second DTD 40.034274 Hz. */
static const uint8_t auo[128]={
    0x00,0xff,0xff,0xff,0xff,0xff,0xff,0x00,0x06,0xaf,0x2d,0x4b,0,0,0,0,
    0x04,0x1d,0x01,0x04,0x95,0x1d,0x11,0x78,0x03,0x38,0x35,0x92,0x57,0x59,0x92,0x29,
    0x1e,0x50,0x54,0,0,0,1,1,1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,0x90,0x38,0x80,0xb8,0x70,0x38,0x42,0x40,0x10,0x10,
    0x3e,0,0x25,0xa5,0x10,0,0,0x18,0xb5,0x25,0x80,0xb8,0x70,0x38,0x42,0x40,
    0x10,0x10,0x3e,0,0x25,0xa5,0x10,0,0,0x18,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,
    0,0x10,0x40,0xff,0x0f,0x3c,0x7d,0x19,0x0e,0x1e,0x7d,0x20,0x20,0x20,0,0xf8
};
/* A second public capture, EDID 1.3, 1024x768 laptop panel:
 * https://github.com/linuxhw/EDID/blob/master/Digital/AU%20Optronics/AUO2351/3D2741F16D24 */
static const uint8_t auo13[128]={
    0,255,255,255,255,255,255,0,0x06,0xaf,0x51,0x23,0,0,0,0,
    0x01,0x0e,0x01,0x03,0x80,0x1e,0x17,0x78,0x0a,0x87,0xf5,0x94,0x57,0x4f,0x8c,0x27,
    0x27,0x50,0x54,0,0,0,1,1,1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,0x64,0x19,0,0x40,0x41,0,0x26,0x30,0x18,0x88,
    0x36,0,0x30,0xe4,0x10,0,0,0x18,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0xfe,0,0x4a,
    0x46,0x33,0x38,0x33,0,0x42,0x31,0x35,0x30,0x58,0x47,0x32,0,0,0,0xfe,
    0,0xe7,0xd4,0xc4,0xbc,0x98,0x70,0x4c,0,1,1,0x0a,0x20,0x20,0,0x3b
};
static void checksum(uint8_t *e)
{
    unsigned sum=0;
    for (unsigned i=0;i<127;i++) sum+=e[i];
    e[127]=(uint8_t)-sum;
}
static void base(uint8_t *e)
{
    memset(e,0,128);
    memset(e+1,255,6);
    e[8]=0x4c;e[9]=0x2d;e[18]=1;e[19]=3;
    memset(e+38,1,16);
}
static void detailed_tests(void)
{
    struct ciuki_monitor_info m={0};
    assert(ciuki_edid_decode(auo13,&m) && m.timing_count==1);
    assert(m.native_width==1024 && m.native_height==768 && m.timings[0].refresh_millihz==60004);
    assert(ciuki_edid_decode(auo,&m));
    assert(!strcmp(m.manufacturer,"AUO") && m.product==0x4b2d && m.timing_count==2);
    assert(m.native_width==1920 && m.native_height==1080);
    assert(m.timings[0].pixel_clock_khz==144800 && m.timings[0].refresh_millihz==60053);
    assert(m.timings[1].refresh_millihz==40034);
    uint8_t e[128];memcpy(e,auo,128);
    e[127]^=1;assert(!ciuki_edid_decode(e,&m));
    e[127]^=1;e[0]=1;e[127]--;assert(!ciuki_edid_decode(e,&m));
    memcpy(e,auo,128);memcpy(e+72,e+54,18);checksum(e);
    assert(ciuki_edid_decode(e,&m) && m.timing_count==1);
    puts("PASS real AUO laptop EDID 1.3/1.4: preferred/second DTD, exact rates, checksum/header, deduplication");
}
static void extension_tests(void)
{
    uint8_t e[128]={2,3,8,0,0x43,0x90,4,31};checksum(e);
    struct ciuki_monitor_info m={0};
    assert(ciuki_edid_decode(auo,&m) && ciuki_edid_extension(e,&m));
    unsigned before=m.timing_count;
    assert(before==5); /* 1080p60, 720p60 and 1080p50 added. */
    assert(m.native_width==1920 && m.native_height==1080);
    assert(ciuki_edid_extension(e,&m) && m.timing_count==before);
    e[4]=0x5f;checksum(e);assert(!ciuki_edid_extension(e,&m) && m.timing_count==before);
    assert(m.flags&CIUKI_MONITOR_INCOMPLETE);
    e[4]=0x43;checksum(e);e[127]^=1;assert(!ciuki_edid_extension(e,&m));
    for (unsigned end=0;end<256;end++) {
        e[2]=(uint8_t)end;checksum(e);(void)ciuki_edid_extension(e,&m);
        assert(m.timing_count<=CIUKI_MONITOR_MAX_TIMINGS);
    }
    for (unsigned vic=1;vic<=127;vic++) ciuki_edid_vic(vic,0,&m);
    assert(m.timing_count<=CIUKI_MONITOR_MAX_TIMINGS);
    m.timing_count=CIUKI_MONITOR_MAX_TIMINGS;
    ciuki_edid_add(&m,1111,777,61000,0,0,0,0);
    assert(m.timing_count==CIUKI_MONITOR_MAX_TIMINGS && (m.flags&CIUKI_MONITOR_INCOMPLETE));
    memset(e,0,sizeof(e));e[0]=2;e[1]=3;e[2]=8;e[4]=0x63;e[5]=3;e[6]=0x0c;
    checksum(e);m=(struct ciuki_monitor_info){0};
    assert(ciuki_edid_extension(e,&m) && !m.timing_count && (m.flags&CIUKI_MONITOR_INCOMPLETE));
    puts("PASS CTA VIC/native data, duplicate modes, malformed lengths/checksums/offsets and bounded capacity");
}
struct registers { uint8_t cr[256],sr[256],gr[256],ci,si,gi;unsigned writes,sr31_writes;int sr31_stuck; };
static uint8_t panel_in(void *arg,uint16_t port)
{
    struct registers *r=arg;
    switch (port) {
    case 0x3cc:return 1;
    case 0x3d4:return r->ci;
    case 0x3d5:return r->cr[r->ci];
    case 0x3c4:return r->si;
    case 0x3c5:return r->sr[r->si];
    case 0x3ce:return r->gi;
    case 0x3cf:return r->gr[r->gi];
    default:assert(0);return 255;
    }
}
static void panel_out(void *arg,uint16_t port,uint8_t value)
{
    struct registers *r=arg;r->writes++;
    switch (port) {
    case 0x3d4:r->ci=value;break;
    case 0x3d5:assert(r->ci==0x38 || r->ci==0x39);r->cr[r->ci]=value;break;
    case 0x3c4:r->si=value;break;
    case 0x3c5:
        /* fx-dosblack: SR31h (the panel output) is the only other write. */
        assert(r->si==8 || r->si==0x31);
        if (r->si==0x31) { r->sr31_writes++; if (r->sr31_stuck) break; }
        r->sr[r->si]=value;break;
    case 0x3ce:r->gi=value;break;
    case 0x3cf:assert(r->gi==9);r->gr[r->gi]=value;break;
    default:assert(0);
    }
}
static void panel_tests(void)
{
    /* A laptop with no EDID EEPROM: dimensions come only from registers. */
    struct registers r={.ci=7,.si=11,.gi=13};
    r.cr[0x38]=0x12;r.cr[0x39]=0x34;r.sr[8]=0x56;r.cr[0x6b]=2;
    r.sr[0x61]=127;r.sr[0x69]=255;r.sr[0x6e]=0x20;
    struct registers saved=r;uint16_t w=0,h=0;
    const struct ciuki_panel_io io={&r,panel_in,panel_out};
    assert(ciuki_panel_savage(&io,&w,&h) && w==1024 && h==768);
    r.writes=0;assert(!memcmp(&r,&saved,sizeof(r)));
    r.sr[0x61]=31;r.sr[0x66]=2;r.sr[0x69]=175;r.sr[0x6e]=0x40;
    assert(ciuki_panel_savage(&io,&w,&h) && w==2304 && h==1200);
    r.cr[0x6b]=1;assert(!ciuki_panel_savage(&io,&w,&h));
    r.cr[0x6b]=r.sr[0x61]=r.sr[0x66]=r.sr[0x69]=r.sr[0x6e]=255;
    assert(!ciuki_panel_savage(&io,&w,&h));
    r.gr[9]=0x77;r.gr[0x20]=0x12;
    assert(ciuki_panel_neomagic(&io,&w,&h) && w==1024 && h==768);
    assert(r.gr[9]==0x77 && r.gi==13);
    r.gr[0x20]=0x11;assert(!ciuki_panel_neomagic(&io,&w,&h));
    puts("PASS no-EDID Savage/NeoMagic panels: dimensions/overflow, inactive/floating bus, lock/index restoration, no timing writes");
}
/* fx-dosblack: the mobile Savage panel output, read and switched on as the
 * upstream DPMS "on" (SR31h |= 10h) only for an active panel (CR6Bh bit 1),
 * every lock and index given back, nothing else written. */
static void panel_power_tests(void)
{
    struct registers r={.ci=7,.si=11,.gi=13};
    r.cr[0x38]=0x12;r.cr[0x39]=0x34;r.sr[8]=0x56;r.cr[0x6b]=2;
    r.sr[0x0d]=0x50;r.sr[0x30]=0x01;r.sr[0x31]=0x0c;
    const struct ciuki_panel_io io={&r,panel_in,panel_out};
    struct ciuki_panel_power p;
    /* Dark active panel: enabled, the other bits kept. */
    assert(ciuki_panel_savage_power(&io,1,&p)==CIUKI_PANEL_ENABLED && r.sr[0x31]==0x1c && r.sr31_writes==1);
    assert(p.cr6b==2 && p.sr31==0x0c && p.sr31_after==0x1c && p.sr0d==0x50 && p.sr30==0x01 && p.sr08==0x56);
    assert(r.cr[0x38]==0x12 && r.cr[0x39]==0x34 && r.sr[8]==0x56 && r.ci==7 && r.si==11);
    assert(!strcmp(ciuki_panel_action_name(p.action),"enabled"));
    /* Already on: no write. */
    assert(ciuki_panel_savage_power(&io,1,&p)==CIUKI_PANEL_ON && r.sr31_writes==1 && p.sr31_after==0x1c);
    /* Read only: a dark panel is reported, not written. */
    r.sr[0x31]=0x0c;
    assert(ciuki_panel_savage_power(&io,0,&p)==CIUKI_PANEL_OFF && r.sr31_writes==1 && r.sr[0x31]==0x0c);
    /* The bit does not stick (not a Savage, or a held panel): reported off. */
    r.sr31_stuck=1;
    assert(ciuki_panel_savage_power(&io,1,&p)==CIUKI_PANEL_OFF && r.sr31_writes==2 && p.sr31_after==0x0c);
    r.sr31_stuck=0;
    /* CRT only (ActiveLCD clear) or a floating bus: never written. */
    r.cr[0x6b]=1;
    assert(ciuki_panel_savage_power(&io,1,&p)==CIUKI_PANEL_INACTIVE && r.sr31_writes==2 && r.sr[0x31]==0x0c);
    r.cr[0x6b]=0xff;
    assert(ciuki_panel_savage_power(&io,1,&p)==CIUKI_PANEL_INACTIVE && r.sr31_writes==2);
    assert(r.cr[0x38]==0x12 && r.cr[0x39]==0x34 && r.sr[8]==0x56 && r.ci==7 && r.si==11);
    assert(ciuki_panel_savage_power(&io,1,0)==CIUKI_PANEL_INACTIVE);
    puts("PASS fx-dosblack Savage panel power: active dark panel enabled (SR31h bit 4 only), on/read-only/stuck/CRT-only/floating cases, locks and indexes given back");
}
/* fx-panelbios: a T23-like S3 video BIOS (boots 77-78). Its own panel state
 * (lcd_on) is what every one of its mode sets programs into SR31 bit 4; it
 * answers 4F14h/0103h with its device set (CX high bits set, as a real BIOS
 * may leave them; only the low nibble counts) and 4F14h/0003h updates both
 * and lights the panel unless the model plays a BIOS that answers 004Fh
 * without acting. */
struct s3bios {
    struct registers *r;
    unsigned devices,calls,sets,gets;
    int lcd_on,inert,transport;
    uint16_t refuse,last_set;
    /* fx-panelbios round 2: the get_fail_at-th get (1-based, counted in
     * gets) fails: in transport with get_transport, else with get_fail_ax. */
    unsigned get_fail_at;
    int get_transport;
    uint16_t get_fail_ax;
};
static int s3bios_call(void *ctx,uint16_t function,uint16_t *cx,uint16_t *ax)
{
    struct s3bios *b=ctx;b->calls++;
    if (b->transport) return b->transport;
    if (function==b->refuse) { *ax=0x014f;return 0; }
    if (function==CIUKI_PANEL_S3_GET_ACTIVE && b->get_fail_at && b->gets+1==b->get_fail_at) {
        b->gets++;
        if (b->get_transport) return b->get_transport;
        *ax=b->get_fail_ax;return 0;
    }
    if (function==CIUKI_PANEL_S3_GET_ACTIVE) { b->gets++;*cx=(uint16_t)(0xa0|b->devices);*ax=0x004f;return 0; }
    assert(function==CIUKI_PANEL_S3_SET_ACTIVE);
    b->sets++;b->last_set=*cx;
    if (!b->inert) {
        b->devices=*cx&0xf;b->lcd_on=!!(*cx&CIUKI_PANEL_LCD_ACTIVE);
        b->r->sr[0x31]=(uint8_t)(b->lcd_on ? b->r->sr[0x31]|0x10 : b->r->sr[0x31]&~0x10);
    }
    *ax=0x004f;return 0;
}
static void s3bios_mode_set(struct s3bios *b)
{ b->r->sr[0x31]=(uint8_t)(b->lcd_on ? b->r->sr[0x31]|0x10 : b->r->sr[0x31]&~0x10); }
/* One guarded mode set, as biosvm.c ddx_int10 runs it. */
static unsigned guarded_mode_set(const struct ciuki_panel_io *io,struct s3bios *b,int bios,struct ciuki_panel_fix *f)
{
    struct ciuki_panel_guard g;
    const struct ciuki_panel_bios s3={b,s3bios_call};
    ciuki_panel_guard_begin(io,&g);
    s3bios_mode_set(b);
    return ciuki_panel_guard_end(io,bios ? &s3 : 0,&g,f);
}
static void panel_bios_tests(void)
{
    struct registers r={.ci=7,.si=11,.gi=13};
    r.cr[0x38]=0x12;r.cr[0x39]=0x34;r.sr[8]=0x56;r.cr[0x6b]=2;
    r.sr[0x0d]=0x50;r.sr[0x30]=0x01;r.sr[0x31]=0x0c;
    const struct ciuki_panel_io io={&r,panel_in,panel_out};
    struct s3bios b={.r=&r,.devices=0,.lcd_on=0};
    const struct ciuki_panel_bios s3={&b,s3bios_call};
    struct ciuki_panel_fix f;struct ciuki_panel_power p;
    /* Which firmware calls set a mode. */
    assert(ciuki_panel_mode_call(0x10,0x4f02,0) && ciuki_panel_mode_call(0x10,0x0003,0) && ciuki_panel_mode_call(0x10,0x0083,0));
    assert(ciuki_panel_mode_call(0x10,0x4f04,0x0002) && !ciuki_panel_mode_call(0x10,0x4f04,0x0001));
    assert(!ciuki_panel_mode_call(0x10,0x4f14,0) && !ciuki_panel_mode_call(0x10,0x4f10,0) && !ciuki_panel_mode_call(0x10,0x4f01,0));
    assert(!ciuki_panel_mode_call(0x15,0x0003,0) && !ciuki_panel_mode_call(0x10,0x1200,0));
    /* Boot 77: the BIOS came up with the panel off. The early boot (no
     * broker yet) lights it by register; the boot sync then tells the BIOS:
     * get (00), set 02, get (02), and the panel stays on. */
    assert(ciuki_panel_savage_power(&io,1,&p)==CIUKI_PANEL_ENABLED && r.sr[0x31]==0x1c && r.sr31_writes==1);
    assert(ciuki_panel_savage_sync(&io,&s3,1,&f)==CIUKI_PANEL_ON);
    assert(f.method==CIUKI_PANEL_METHOD_BIOS && f.devices_old==0 && f.devices_new==2 && f.bios_error==0 && f.bios_ax==0x004f);
    assert(b.gets==2 && b.sets==1 && b.last_set==CIUKI_PANEL_LCD_ACTIVE && b.lcd_on && r.sr31_writes==1);
    assert(!strcmp(ciuki_panel_method_name(f.method),"bios"));
    assert(r.cr[0x38]==0x12 && r.cr[0x39]==0x34 && r.sr[8]==0x56 && r.ci==7 && r.si==11);
    /* With the BIOS told, its mode sets keep the panel: no firmware call, no write. */
    unsigned calls=b.calls;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ON && b.calls==calls && r.sr31_writes==1 && r.sr[0x31]==0x1c);
    /* A healthy boot: nothing to tell, no call. */
    assert(ciuki_panel_savage_sync(&io,&s3,0,&f)==CIUKI_PANEL_ON && f.method==CIUKI_PANEL_METHOD_NONE && b.calls==calls);
    /* Without the boot sync (the BIOS still has it off, the other devices
     * kept): Quake III's mode set turns the lit panel dark; the guard tells
     * the BIOS (01 -> 03) and the panel is on again, no register write. */
    b.lcd_on=0;b.devices=1;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && r.sr[0x31]==0x1c);
    assert(f.method==CIUKI_PANEL_METHOD_BIOS && f.devices_old==1 && f.devices_new==3 && b.last_set==3 && r.sr31_writes==1);
    assert(f.power.sr31==0x0c && f.power.sr31_after==0x1c && f.power.action==CIUKI_PANEL_ENABLED);
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ON); /* and the native return keeps it */
    /* The BIOS refuses the set (014Fh): the register fallback. */
    b.lcd_on=0;b.devices=0;b.refuse=CIUKI_PANEL_S3_SET_ACTIVE;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && r.sr[0x31]==0x1c && r.sr31_writes==2);
    assert(f.method==CIUKI_PANEL_METHOD_REGISTER && f.bios_error==-5 && f.bios_ax==0x014f && f.devices_old==0 &&
        f.devices_new==CIUKI_PANEL_DEVICES_UNKNOWN && !b.lcd_on);
    assert(!strcmp(ciuki_panel_method_name(f.method),"register"));
    /* ... or the get (014Fh): no set is attempted. */
    b.refuse=CIUKI_PANEL_S3_GET_ACTIVE;unsigned sets=b.sets;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && f.method==CIUKI_PANEL_METHOD_REGISTER &&
        f.devices_old==CIUKI_PANEL_DEVICES_UNKNOWN && b.sets==sets && r.sr31_writes==3);
    b.refuse=0;
    /* The firmware call does not run (transport failure). */
    b.transport=-110;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && f.method==CIUKI_PANEL_METHOD_REGISTER &&
        f.bios_error==-110 && r.sr31_writes==4);
    b.transport=0;
    /* 004Fh but the panel stays dark: verified in SR31, register fallback. */
    b.inert=1;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && f.method==CIUKI_PANEL_METHOD_REGISTER &&
        f.bios_error==-5 && f.bios_ax==0x004f && r.sr31_writes==5);
    b.inert=0;
    /* No firmware service at all (the text console path): register only. */
    assert(guarded_mode_set(&io,&b,0,&f)==CIUKI_PANEL_ENABLED && f.method==CIUKI_PANEL_METHOD_REGISTER &&
        f.bios_error==-95 && r.sr31_writes==6);
    /* Dark before the call (DPMS off, blanking): left dark, nothing called. */
    r.sr[0x31]=0x0c;calls=b.calls;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_OFF && r.sr[0x31]==0x0c && b.calls==calls && r.sr31_writes==6);
    /* The BIOS moved the output off the LCD (CR6B, Fn+F7): respected. */
    r.sr[0x31]=0x1c;
    { struct ciuki_panel_guard g;ciuki_panel_guard_begin(&io,&g);
      r.cr[0x6b]=1;r.sr[0x31]=0x0c;
      assert(ciuki_panel_guard_end(&io,&s3,&g,&f)==CIUKI_PANEL_INACTIVE && b.calls==calls && r.sr31_writes==6); }
    r.cr[0x6b]=2;
    /* A boot sync without the broker leaves the register light and says so. */
    r.sr[0x31]=0x1c;
    assert(ciuki_panel_savage_sync(&io,0,1,&f)==CIUKI_PANEL_ON && f.method==CIUKI_PANEL_METHOD_REGISTER && f.bios_error==-95);
    /* An inactive panel is never synced. */
    r.cr[0x6b]=0xff;calls=b.calls;
    assert(ciuki_panel_savage_sync(&io,&s3,1,&f)==CIUKI_PANEL_INACTIVE && b.calls==calls);
    assert(r.cr[0x38]==0x12 && r.cr[0x39]==0x34 && r.sr[8]==0x56 && r.ci==7 && r.si==11);
    puts("PASS fx-panelbios Savage panel and video BIOS: boot sync 4F14h 0103h/0003h, guarded mode sets keep a lit panel lit (BIOS first, SR31 fallback on refusal/transport/inert BIOS), dark/CRT-only panels untouched");
}
/* fx-panelbios round 2 (Codex design review, findings 1, 2 and 4). */
static void panel_bios_round2_tests(void)
{
    struct registers r={.ci=7,.si=11,.gi=13};
    r.cr[0x38]=0x12;r.cr[0x39]=0x34;r.sr[8]=0x56;r.cr[0x6b]=2;
    r.sr[0x0d]=0x50;r.sr[0x30]=0x01;r.sr[0x31]=0x0c;
    const struct ciuki_panel_io io={&r,panel_in,panel_out};
    /* The boot sync has told the BIOS (LCD in its device set); then the
     * screen blanking or DPMS off cleared SR31 bit 4 alone, as upstream
     * SavageDPMS (non-Twister) and Linux savagefb_blank do. */
    struct s3bios b={.r=&r,.devices=2,.lcd_on=1};
    const struct ciuki_panel_bios s3={&b,s3bios_call};
    struct ciuki_panel_fix f;struct ciuki_panel_guard g;
    /* Finding 1: the BIOS mode set programs SR31 from its device set and
     * lights the dark panel; the guard switches it off again by register. */
    ciuki_panel_guard_begin(&io,&g);
    assert(!g.armed && g.before.action==CIUKI_PANEL_OFF);
    s3bios_mode_set(&b);assert(r.sr[0x31]==0x1c);
    assert(ciuki_panel_guard_end(&io,&s3,&g,&f)==CIUKI_PANEL_DISABLED && r.sr[0x31]==0x0c && r.sr31_writes==1 && !b.calls);
    assert(f.method==CIUKI_PANEL_METHOD_REGISTER && f.power.sr31==0x1c && f.power.sr31_after==0x0c &&
        f.power.action==CIUKI_PANEL_DISABLED && !f.transport_error && f.devices_old==CIUKI_PANEL_DEVICES_UNKNOWN);
    assert(ciuki_panel_guard_changed(&g,CIUKI_PANEL_DISABLED) && !strcmp(ciuki_panel_action_name(CIUKI_PANEL_DISABLED),"disabled"));
    assert(r.cr[0x38]==0x12 && r.cr[0x39]==0x34 && r.sr[8]==0x56 && r.ci==7 && r.si==11);
    /* Every later mode set (the game's SwitchMode, the native return) too,
     * with or without a firmware service (the text console). */
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_DISABLED && r.sr[0x31]==0x0c && r.sr31_writes==2 && !b.calls);
    assert(guarded_mode_set(&io,&b,0,&f)==CIUKI_PANEL_DISABLED && r.sr[0x31]==0x0c && r.sr31_writes==3);
    /* A mode set that leaves it dark: no write, nothing to record. */
    b.lcd_on=0;
    ciuki_panel_guard_begin(&io,&g);s3bios_mode_set(&b);
    assert(ciuki_panel_guard_end(&io,&s3,&g,&f)==CIUKI_PANEL_OFF && r.sr31_writes==3 && f.method==CIUKI_PANEL_METHOD_NONE);
    assert(!ciuki_panel_guard_changed(&g,CIUKI_PANEL_OFF));
    b.lcd_on=1;
    /* SR31 bit 4 that will not clear: reported lit, and recorded. */
    r.sr31_stuck=1;
    ciuki_panel_guard_begin(&io,&g);s3bios_mode_set(&b);
    assert(ciuki_panel_guard_end(&io,&s3,&g,&f)==CIUKI_PANEL_ON && r.sr31_writes==4 && f.method==CIUKI_PANEL_METHOD_NONE);
    assert(ciuki_panel_guard_changed(&g,CIUKI_PANEL_ON));
    r.sr31_stuck=0;r.sr[0x31]=0x0c;
    /* The BIOS moved the output to the CRT during the call (CR6B): its
     * choice, nothing written. */
    ciuki_panel_guard_begin(&io,&g);r.cr[0x6b]=1;r.sr[0x31]=0x1c;
    assert(ciuki_panel_guard_end(&io,&s3,&g,&f)==CIUKI_PANEL_INACTIVE && r.sr[0x31]==0x1c && r.sr31_writes==4);
    assert(!ciuki_panel_guard_changed(&g,CIUKI_PANEL_INACTIVE));
    /* CRT only before the call: never touched, whatever SR31 shows after. */
    r.sr[0x31]=0x0c;
    ciuki_panel_guard_begin(&io,&g);assert(g.before.action==CIUKI_PANEL_INACTIVE);
    s3bios_mode_set(&b);
    assert(ciuki_panel_guard_end(&io,&s3,&g,&f)==CIUKI_PANEL_INACTIVE && r.sr[0x31]==0x1c && r.sr31_writes==4 && !b.calls);
    r.cr[0x6b]=2;
    /* The read-back power helper on its own: off writes only SR31 bit 4. */
    struct ciuki_panel_power p;
    assert(ciuki_panel_savage_power(&io,CIUKI_PANEL_POWER_OFF,&p)==CIUKI_PANEL_DISABLED && r.sr[0x31]==0x0c && r.sr31_writes==5);
    assert(ciuki_panel_savage_power(&io,CIUKI_PANEL_POWER_OFF,&p)==CIUKI_PANEL_OFF && r.sr31_writes==5);
    /* Finding 4: the read-back's result is kept apart from the set's. A
     * refused read-back: the set (004Fh) lit the panel, devices unknown. */
    r.sr[0x31]=0x1c;b.lcd_on=0;b.devices=0;b.calls=b.gets=0;b.get_fail_at=2;b.get_fail_ax=0x014f;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && f.method==CIUKI_PANEL_METHOD_BIOS && b.lcd_on);
    assert(f.bios_error==0 && f.bios_ax==0x004f && f.readback_ax==0x014f && f.readback_error==-5 && !f.transport_error);
    assert(f.devices_old==0 && f.devices_new==CIUKI_PANEL_DEVICES_UNKNOWN && b.gets==2 && b.sets==1);
    /* Its transport failure: the set stands and the failure is reported. */
    b.lcd_on=0;b.devices=0;b.gets=0;b.get_transport=-110;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && f.method==CIUKI_PANEL_METHOD_BIOS);
    assert(f.bios_error==0 && f.bios_ax==0x004f && !f.readback_ax && f.readback_error==-110 && f.transport_error==-110);
    b.get_fail_at=0;b.get_transport=0;
    /* A complete read-back: 004Fh and the new set. */
    b.lcd_on=0;b.devices=0;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && f.readback_ax==0x004f && !f.readback_error &&
        f.devices_new==2 && !f.transport_error);
    /* Finding 2 (the helper's part): a get/set that did not complete is a
     * transport failure, the register fallback still lights the panel; a
     * BIOS status refusal is not one. */
    unsigned writes=r.sr31_writes;
    b.lcd_on=0;b.transport=-110;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && f.method==CIUKI_PANEL_METHOD_REGISTER &&
        f.bios_error==-110 && f.transport_error==-110 && !f.bios_ax && r.sr31_writes==writes+1);
    b.transport=0;b.refuse=CIUKI_PANEL_S3_SET_ACTIVE;b.lcd_on=0;
    assert(guarded_mode_set(&io,&b,1,&f)==CIUKI_PANEL_ENABLED && f.method==CIUKI_PANEL_METHOD_REGISTER &&
        f.bios_error==-5 && f.bios_ax==0x014f && !f.transport_error && !f.readback_ax && !f.readback_error);
    b.refuse=0;
    /* The boot sync's transport failure leaves the register light, reported. */
    r.sr[0x31]=0x1c;b.lcd_on=0;b.transport=-110;
    assert(ciuki_panel_savage_sync(&io,&s3,1,&f)==CIUKI_PANEL_ON && f.method==CIUKI_PANEL_METHOD_REGISTER &&
        f.transport_error==-110 && (r.sr[0x31]&0x10));
    b.transport=0;
    assert(r.cr[0x38]==0x12 && r.cr[0x39]==0x34 && r.sr[8]==0x56 && r.ci==7 && r.si==11);
    puts("PASS fx-panelbios round 2: a panel dark before a mode set stays dark when the BIOS lights SR31 (register off, recorded; CRT-only and stuck cases), read-back result kept apart from the set, transport failures reported apart from BIOS refusals");
}
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    uint8_t e[512];base(e);
    e[35]=0x21; /* 640x480@60, 800x600@60 */
    e[38]=0x81;e[39]=0x80; /* 1280x1024@60 */
    checksum(e);
    struct ciuki_monitor_info m={0};
    assert(ciuki_edid_decode(e,&m));
    assert(m.timing_count==3);
    unsigned found=0;
    for (unsigned i=0;i<m.timing_count;i++)
        found+=m.timings[i].width==1280 && m.timings[i].height==1024;
    assert(found==1);
    puts("PASS EDID established and standard timing enumeration");
    detailed_tests();extension_tests();panel_tests();panel_power_tests();panel_bios_tests();panel_bios_round2_tests();
    return 0;
}
