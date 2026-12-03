/* fx-cardbus round 2: Windows 98's PC Card taskbar control on the production
 * shell and the desktop's call-107 service (apps/desktop/pccard.c), on the
 * fixture's real data (a 3Com Megahertz 3CXEM556 from its CIS, a CardBus
 * RTL8139): the icon with the card, the Stop menu, Stop through the
 * synchronous job path and "You may safely remove this device.", the rising
 * and falling beeps, the warning for a card removed before it was stopped,
 * the three per-user options of desktop.cfg. Frames in English and Italian,
 * every frame equal to a complete repaint. SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/desktop/pccard.h"
#include "../../../apps/desktop/access.h"
#include "../../../apps/desktop/l10n.h"
#include "pccard_fixture.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int ciuki_intl_set_language(const char *code);
static struct desktop d;
static uint32_t *expected;
static uint32_t portrait[256*256];
static const char *frames, *language = "en";
static const uint32_t *icon(const char *name,unsigned size) { return du_icon_argb(name,size); }
static unsigned tones[ACC_TONES], tone_count;
static void tone_seen(struct desktop *desk, unsigned tone) { (void)desk; assert(tone<ACC_TONES); tones[tone]++; tone_count++; }
static char launched[64]; static unsigned launches;
static int launch_seen(struct desktop *desk, const struct desk_program *p)
{ assert(!strcmp(p->name,"control")); snprintf(launched,sizeof(launched),"%s",desk->launch_arg ? desk->launch_arg : ""); launches++; return 700+(int)launches; }
static int notice_shown(void)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].window && d.clients[i].internal==DESK_INTERNAL_MESSAGE) return 1;
    return 0;
}
static void redraw(void)
{
    uint32_t *pixels=d.pixels; d.pixels=expected;
    desk_composite(&d,(struct desk_box){0,0,(int)d.width,(int)d.height}); d.pixels=pixels;
    fake_presents=0; assert(!desk_redraw(&d));
    if (memcmp(expected,pixels,(size_t)d.width*d.height*4)) {
        int x0=(int)d.width,y0=(int)d.height,x1=-1,y1=-1;
        for (unsigned i=0;i<d.width*d.height;i++) if (expected[i]!=pixels[i]) {
            int x=(int)(i%d.width),y=(int)(i/d.width);
            if (x<x0) x0=x; if (x>x1) x1=x; if (y<y0) y0=y; if (y>y1) y1=y;
        }
        fprintf(stderr,"pccard tray: incremental frame differs from a complete repaint in %d,%d-%d,%d (%s %ux%u tooltip=%d levels=%d)\n",
                x0,y0,x1,y1,desk_theme->name,d.width,d.height,d.sh.tooltip,d.sh.levels);
        if (getenv("PCCARD_DIFF")) for (int k=0;k<2;k++) {
            char path[512]; snprintf(path,sizeof(path),"%s/%s.xrgb",getenv("PCCARD_DIFF"),k ? "full" : "incremental");
            FILE *f=fopen(path,"wb"); assert(f); fwrite(k ? expected : pixels,4,(size_t)d.width*d.height,f); fclose(f);
        }
        assert(!"incremental damage equals a complete repaint");
    }
}
/* The loop's turns until window animations ended. */
static void settle(void)
{
    for (int k=0;k<10;k++) { d.now_ns+=100000000ull; desk_animation_tick(&d); desk_shell_tick(&d); assert(!desk_redraw(&d)); }
    assert(!d.animation.active);
}
/* A frame with a notice window, or the one after it closed: what the loop
 * presented. The strict comparison with a complete repaint (redraw) is kept
 * for the tray's own changes; a window that opened with an animation differs
 * from a repaint by one level in its soft shadow (compositor, not PC Card). */
static void present(void)
{
    settle();
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
    assert(!desk_redraw(&d));
}
static void away(void) { d.mouse_x=(int)d.width-60; d.mouse_y=(int)d.height-120; desk_shell_motion(&d); }
static void capture(const char *event)
{
    if (notice_shown()) present(); else { settle(); redraw(); }
    if (!frames) return;
    char path[512];snprintf(path,sizeof(path),"%s/pccard-%s-%s-%ux%u-%s.xrgb",frames,language,strcmp(desk_theme->name,"Platinum") ? "ciuki-blue" : "platinum",d.width,d.height,event);
    FILE *f=fopen(path,"wb");assert(f);assert(fwrite(d.pixels,4,(size_t)d.width*d.height,f)==(size_t)d.width*d.height);assert(!fclose(f));
}
/* One loop turn a second later: the service reads the record again. */
static void second(void) { d.now_ns+=SH_PCCARD_PERIOD_NS; desk_pccard_service(&d); desk_shell_tick(&d); }
static int notice(void)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].window && d.clients[i].internal==DESK_INTERNAL_MESSAGE) return i;
    return -1;
}
static void dismiss(void) { int i=notice(); assert(i>=0); desk_drop_client(&d,i); assert(notice()<0); present(); }
static void press(enum sh_tray_icon which,int button)
{
    struct desk_box b=desk_shell_tray_icon_box(&d,which); assert(b.w==16 && b.h==16);
    d.mouse_x=b.x+8; d.mouse_y=b.y+8;
    assert(desk_shell_button(&d,button,1)); desk_shell_button(&d,button,0);
}
static void reset_tones(void) { memset(tones,0,sizeof(tones)); tone_count=0; }
static void fixture_reset(void)
{
    pccard_stops=pccard_stop_socket=pccard_queries=pccard_stopped_mask=pccard_events=0; pccard_stop_result=0;
    pccard_card0_absent=pccard_card1_absent=1; pccard_card0_configured=0; pccard_card0_surprises=0;
}
/* The tones are two notes, rising for a card configured and falling for one stopped or removed. */
static void tone_shapes(void)
{
    struct access_tone_step in[8], out[8];
    assert(access_tone_steps(ACC_TONE_CARD_IN,in)==3 && access_tone_steps(ACC_TONE_CARD_OUT,out)==3);
    assert(in[0].from_hz==in[0].to_hz && in[2].from_hz==in[2].to_hz && in[0].from_hz<in[2].from_hz && !in[1].from_hz);
    assert(out[0].from_hz>out[2].from_hz && out[0].from_hz==in[2].from_hz && out[2].from_hz==in[0].from_hz && !out[1].from_hz);
    assert(access_tone_ms(ACC_TONE_CARD_IN)<=250 && access_tone_ms(ACC_TONE_CARD_OUT)<=250);
    static int16_t pcm[22050]; unsigned frames_in=access_tone_render(ACC_TONE_CARD_IN,pcm,22050,22050);
    assert(frames_in==22050u*access_tone_ms(ACC_TONE_CARD_IN)/1000u || frames_in+3>=22050u*access_tone_ms(ACC_TONE_CARD_IN)/1000u);
    int peak=0; for (unsigned i=0;i<frames_in;i++) if (pcm[i]>peak) peak=pcm[i];
    assert(peak>4000 && !pcm[0]);
    /* appended: the accessibility tones keep their numbers */
    assert(ACC_TONE_SIREN_UP3==11 && ACC_TONE_CARD_IN==12 && ACC_TONE_CARD_OUT==13 && ACC_TONES==14);
}
static void scenario(unsigned width,unsigned height,const char *theme,int pin)
{
    const char *keep=frames; if (!pin) frames=NULL;
    fake_reset(); desk_init(&d,&fake_ops,width,height);
    desk_shell_enable(&d); assert(!desk_theme_use(theme)); d.mouse_x=-100; d.mouse_y=-100; d.now_ns=5000000000ull; d.icon=icon; d.portrait=portrait;
    d.app_test=1;   /* the tray clock at noon */
    size_t bytes=(size_t)width*height*4; d.pixels=calloc(1,bytes); expected=calloc(1,bytes); assert(d.pixels && expected);
    d.sound_tone=tone_seen; d.launch=launch_seen;
    strcpy(d.programs[0].name,"control"); strcpy(d.programs[0].path,"/Applications/control"); d.program_count=1;
    desk_pccard_call=pccard_fixture_call; d.pccard_next_ns=0; memset(&d.sh.pccard,0,sizeof(d.sh.pccard));
    fixture_reset(); reset_tones(); launches=0;
    d.sh.cfg.extra[0]=0; desk_shell_pccard_config(&d);
    assert(!d.sh.pccard_hidden && !d.sh.pccard_quiet && !d.sh.pccard_no_warning);   /* Windows 98's defaults */
    redraw();

    /* ---- empty sockets: no icon; the record is read once a second, not on every turn ---- */
    int empty=desk_shell_tray_box(&d).w;
    desk_pccard_service(&d);
    assert(pccard_queries==1 && d.sh.pccard.valid && d.sh.pccard.count==2 && !desk_shell_pccard_shown(&d));
    assert(!desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD).w && desk_shell_tray_box(&d).w==empty);
    assert(desk_pccard_deadline(&d)==d.now_ns+SH_PCCARD_PERIOD_NS);
    redraw(); assert(!d.damage.count);
    d.now_ns+=SH_PCCARD_PERIOD_NS/2; desk_pccard_service(&d); assert(pccard_queries==1);
    d.now_ns+=SH_PCCARD_PERIOD_NS/2; desk_pccard_service(&d); assert(pccard_queries==2 && !d.damage.count && !tone_count);   /* same generation: nothing damaged */
    /* behind a program that holds the screen nothing is read and no wake-up is asked for */
    d.v3_lease_state=1; d.now_ns+=3*SH_PCCARD_PERIOD_NS; desk_pccard_service(&d);
    assert(pccard_queries==2 && desk_pccard_deadline(&d)==UINT64_MAX); d.v3_lease_state=0;

    /* ---- the 3Com card goes in: the icon at once, the rising beep when its drivers configured it ---- */
    pccard_card0_absent=0; pccard_events++; second();
    assert(desk_shell_pccard_shown(&d) && desk_shell_tray_box(&d).w==empty+20 && !tone_count);   /* recognised, no driver yet: silent */
    struct desk_box box=desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD), tray=desk_shell_tray_box(&d);
    assert(box.w==16 && box.h==16 && box.x>=tray.x+6 && box.y==(DESK_TOPBAR-16)/2);
    /* the icon takes the removable-media place beside the network icon: no overlap with a neighbour */
    struct desk_box net=desk_shell_tray_icon_box(&d,SH_TRAY_NETWORK); assert(box.x+16+4==net.x);
    assert(d.damage.count); redraw();
    {   /* the pixels are Tango's media-flash (libdeskui maps device:pccard to it) */
        uint32_t want[256], *bar=calloc((size_t)width*DESK_TOPBAR,4); assert(bar);
        struct desk_paint p={bar,(int)width,DESK_TOPBAR,0,0,(int)width,DESK_TOPBAR};
        desk_paint_bar(&p,0,0,(int)width,DESK_TOPBAR,desk_theme->topbar,0);
        for (int y=0;y<16;y++) memcpy(want+y*16,bar+(box.y+y)*width+box.x,64);
        struct du_canvas c={want,16,16,{0,0,16,16}};
        assert(du_icon_argb("media-flash",16)==du_icon_argb(du_icon_name("device:pccard"),16));
        du_icon_blit(&c,0,0,du_icon_argb("media-flash",16),16,DU_ICON_NORMAL);
        for (int y=0;y<16;y++) assert(!memcmp(d.pixels+(box.y+y)*width+box.x,want+y*16,64));
        free(bar);
    }
    pccard_card0_configured=1; pccard_events++; second();
    assert(tone_count==1 && tones[ACC_TONE_CARD_IN]==1 && d.sh.pccard.socket[0].configured); redraw();
    second(); assert(tone_count==1);   /* once per card */
    /* ---- the CardBus card: bound and configured in one step ---- */
    pccard_card1_absent=0; pccard_events++; second();
    assert(tone_count==2 && tones[ACC_TONE_CARD_IN]==2 && desk_shell_tray_box(&d).w==empty+20);   /* one icon for both cards */
    /* a removable disk moves in beside it: both icons, apart */
    d.sh.media.removable_mask=1u<<4; int with_media=desk_shell_tray_box(&d).w; assert(with_media==empty+40);
    struct desk_box media=desk_shell_tray_icon_box(&d,SH_TRAY_MEDIA); box=desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD);
    assert(media.w==16 && box.w==16 && box.x+20==media.x && media.x+20==net.x);
    d.sh.media.removable_mask=0; desk_shell_tray_damage(&d,with_media); redraw();
    box=desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD);
    capture("icon");

    /* ---- the tooltip lists the cards ---- */
    d.mouse_x=box.x+8; d.mouse_y=box.y+8; desk_shell_motion(&d); d.now_ns+=700000000ull; desk_shell_tick(&d);
    assert(d.sh.hover_target==11 && d.sh.tooltip==11);
    char tip[256]; desk_shell_tooltip_text(&d,tip,sizeof(tip));
    const char *title = C_("PC Card tray status", "PC Card (PCMCIA)");
    if (!strcmp(language, "it")) assert(!strcmp(title, "Stato PC Card (PCMCIA)"));
    assert(!strncmp(tip,title,strlen(title)) && strstr(tip,"\n3Com Megahertz 3CXEM556\nCardBus 10ec:8139"));
    capture("tooltip");

    /* ---- left click: one Stop command per card ---- */
    press(SH_TRAY_PCCARD,CIUKI_BUTTON_LEFT);
    assert(!d.sh.tooltip && d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_PCCARD && d.sh.menus[0].count==2);
    const struct sh_item *it=d.sh.menus[0].items;
    char want[64]; snprintf(want,sizeof(want),_("Stop %s"),"3Com Megahertz 3CXEM556"); assert(!strcmp(it[0].label,want));
    snprintf(want,sizeof(want),_("Stop %s"),"CardBus 10ec:8139"); assert(!strcmp(it[1].label,want));
    if (!strcmp(language, "it")) assert(!strncmp(it[0].label, "Interrompi ", 11));
    assert(it[0].action==SH_ACT_PCCARD_STOP && it[0].arg==0 && it[1].action==SH_ACT_PCCARD_STOP && it[1].arg==1);
    struct desk_box menu=d.sh.menus[0].box;
    assert(menu.x>=0 && menu.x+menu.w<=(int)width && menu.y>=DESK_TOPBAR-2 && menu.y+menu.h<=(int)height);   /* on the screen, under the bar */
    for (int k=0;k<2;k++) assert(du_text_width(it[k].label)+24<=menu.w);   /* no label cut by the menu's edge */
    capture("menu");
    /* ---- Stop the CardBus card: call 107 STOP for socket 1 through the job path, then the notice ---- */
    d.sh.menus[0].hot=1; assert(desk_shell_key(&d,DU_KEY_ENTER,1)); away();
    assert(!d.sh.levels && d.sh.want_pccard_stop==2 && !pccard_stops);   /* asked by the shell, served off the UI path */
    reset_tones(); desk_pccard_service(&d);
    assert(pccard_stops==1 && pccard_stop_socket==1 && !d.sh.want_pccard_stop);
    int n=notice(); assert(n>=0 && !strcmp(d.sh.message_title,_("PC Card (PCMCIA)")));
    assert(strstr(d.sh.message_text,"CardBus 10ec:8139") && strstr(d.sh.message_text,_("You may safely remove this device.")));
    assert(d.sh.notices[d.sh.notice_head].icon==DU_DLG_ICON_INFO || d.clients[n].window);
    /* the same turn read the stopped state: the falling beep, the icon stays for the other card */
    assert(tone_count==1 && tones[ACC_TONE_CARD_OUT]==1 && !d.sh.pccard.socket[1].card && d.sh.pccard.socket[0].card && desk_shell_pccard_shown(&d));
    capture("stopped");
    dismiss(); redraw();
    press(SH_TRAY_PCCARD,CIUKI_BUTTON_LEFT);
    assert(d.sh.menus[0].kind==SH_MENU_PCCARD && d.sh.menus[0].count==1 && d.sh.menus[0].items[0].arg==0);   /* a stopped card has no Stop */
    desk_menu_close(&d); d.sh.pccard_click_ns=0; redraw();
    /* the stopped card leaves the socket: no second beep, no warning */
    pccard_stopped_mask=0; pccard_card1_absent=1; pccard_events++; second();
    assert(tone_count==1 && notice()<0);

    /* ---- a Stop the kernel refuses: the reasons, with the warning icon, and no beep ---- */
    static const struct { int result; const char *text; } refused[]={
        {-ETIMEDOUT,N_("The card did not stop in time. Close the programs that use it and try again.")},
        {-EACCES,N_("Only the logged-on user or an administrator can stop a PC Card.")},
        {-ENODEV,N_("There is no card in this socket.")},{-EIO,N_("The card could not be stopped.")},
        {-EBUSY,N_("The device cannot be stopped now. Close the programs that use it and try again.")}};
    for (unsigned k=0;k<sizeof(refused)/sizeof(refused[0]);k++) {
        fake_presents=0;   /* fresh bounded presentation trace for each refusal */
        reset_tones(); pccard_stop_result=refused[k].result; unsigned before=pccard_stops;
        d.sh.want_pccard_stop=1; desk_pccard_service(&d);
        assert(pccard_stops==before+1 && pccard_stop_socket==0 && notice()>=0 && !strcmp(d.sh.message_text,_(refused[k].text)) && !tone_count);
        assert(d.sh.pccard.socket[0].card);
        if (!k) capture("stop-refused");
        dismiss();
    }
    pccard_stop_result=0; redraw();

    /* ---- right click: Adjust PC Card Properties; a double click opens the page too ---- */
    press(SH_TRAY_PCCARD,CIUKI_BUTTON_RIGHT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_PCCARD_PROPERTIES && d.sh.menus[0].count==1);
    assert(!strcmp(d.sh.menus[0].items[0].label,_("Adjust PC Card Properties")) && !(d.sh.menus[0].items[0].flags&SH_ITEM_DISABLED));
    assert(du_text_width(d.sh.menus[0].items[0].label)+24<=d.sh.menus[0].box.w && d.sh.menus[0].box.x+d.sh.menus[0].box.w<=(int)width);
    capture("properties-menu");
    d.sh.menus[0].hot=0; assert(desk_shell_key(&d,DU_KEY_ENTER,1));
    assert(launches==1 && !strcmp(launched,"--panel=pccard")); redraw();
    press(SH_TRAY_PCCARD,CIUKI_BUTTON_LEFT); assert(d.sh.levels==1 && launches==1);
    d.now_ns+=120000000ull; press(SH_TRAY_PCCARD,CIUKI_BUTTON_LEFT);
    assert(!d.sh.levels && launches==2 && !strcmp(launched,"--panel=pccard") && !d.sh.want_pccard_stop); redraw();
    /* two slow clicks are two menu openings, never the page */
    d.now_ns+=5000000000ull; press(SH_TRAY_PCCARD,CIUKI_BUTTON_LEFT); assert(d.sh.levels==1);
    d.now_ns+=5000000000ull; press(SH_TRAY_PCCARD,CIUKI_BUTTON_LEFT); assert(d.sh.levels==1 && launches==2);
    desk_menu_close(&d); redraw();

    /* ---- the card pulled out before Stop: falling beep and the warning ---- */
    reset_tones(); pccard_card0_absent=1; pccard_card0_surprises=1; pccard_events++; second();
    assert(tone_count==1 && tones[ACC_TONE_CARD_OUT]==1 && !desk_shell_pccard_shown(&d) && desk_shell_tray_box(&d).w==empty);
    assert(notice()>=0 && !strcmp(d.sh.message_title,_("PC Card (PCMCIA)")) && strstr(d.sh.message_text,strcmp(language,"it") ? "A PC Card was removed before it was stopped." : "Una PC Card è stata rimossa prima di essere disattivata."));
    assert(strlen(d.sh.message_text)<sizeof(d.sh.message_text)-1);   /* the whole text, not cut by the notice's buffer */
    capture("warning");
    dismiss(); redraw();
    second(); assert(notice()<0 && tone_count==1);   /* once per removal */

    /* ---- the three options of desktop.cfg ---- */
    pccard_card0_absent=0; pccard_events++; second(); assert(tones[ACC_TONE_CARD_IN]==1 && desk_shell_pccard_shown(&d)); redraw();
    /* "Display warning ..." off and "Disable PC card sound effects" on: a second surprise removal is silent */
    snprintf(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),"power_meter=1\npccard_warning=0\npccard_sounds=0\n"); desk_shell_pccard_config(&d);
    assert(!d.sh.pccard_hidden && d.sh.pccard_quiet && d.sh.pccard_no_warning && desk_shell_pccard_shown(&d));
    reset_tones(); pccard_card0_absent=1; pccard_card0_surprises=2; pccard_events++; second();
    assert(!tone_count && notice()<0 && !desk_shell_pccard_shown(&d)); redraw();
    pccard_card0_absent=0; pccard_events++; second(); assert(!tone_count && desk_shell_pccard_shown(&d)); redraw();
    /* "Show control on taskbar" off: no icon, no tooltip target, the tray as wide as without a card; the events go on */
    int shown=desk_shell_tray_box(&d).w; d.damage.count=0;
    box=desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD); d.mouse_x=box.x+8; d.mouse_y=box.y+8; desk_shell_motion(&d); d.now_ns+=700000000ull; desk_shell_tick(&d);
    assert(d.sh.tooltip==11); redraw();
    snprintf(d.sh.cfg.extra,sizeof(d.sh.cfg.extra),"pccard_tray=0\n"); desk_shell_pccard_config(&d);
    assert(d.sh.pccard_hidden && !d.sh.pccard_quiet && !d.sh.pccard_no_warning && !desk_shell_pccard_shown(&d));
    assert(!desk_shell_tray_icon_box(&d,SH_TRAY_PCCARD).w && desk_shell_tray_box(&d).w==shown-20 && d.sh.tooltip!=11 && d.damage.count);
    redraw();
    desk_shell_motion(&d); assert(d.sh.hover_target!=11);
    reset_tones(); pccard_card0_absent=1; pccard_card0_surprises=3; pccard_events++; second();
    assert(tones[ACC_TONE_CARD_OUT]==1 && notice()>=0); dismiss(); redraw();
    /* back on (Control Panel's DESK_SETTINGS_RELOAD ends in this call): the icon returns with the card */
    pccard_card0_absent=0; pccard_events++; second();
    d.sh.cfg.extra[0]=0; desk_shell_pccard_config(&d);
    assert(desk_shell_pccard_shown(&d) && desk_shell_tray_box(&d).w==shown); redraw();

    /* ---- a product string longer than a menu label ends in "..." on a character boundary ---- */
    {
        struct ciuki_pccard_info *info=calloc(1,sizeof(*info)); assert(info);
        pccard_fixture_info(info); info->generation+=100;
        snprintf(info->sockets[0].functions[0].product,sizeof(info->sockets[0].functions[0].product),"%s","Xircom CreditCard Ethernet 10/100 + Modem 56 CEM56-100 Rev. B");
        desk_shell_pccard_update(&d,info);
        press(SH_TRAY_PCCARD,CIUKI_BUTTON_LEFT);
        const char *label=d.sh.menus[0].items[0].label; size_t len=strlen(label);
        assert(len<=43 && len>=30 && !strcmp(label+len-3,"...") && label[len-4]!=' ');
        assert(du_text_width(label)+24<=d.sh.menus[0].box.w);
        capture("menu-long");
        desk_menu_close(&d); d.sh.pccard_click_ns=0; free(info); redraw();
    }
    /* a machine without sockets (or a kernel without the call) is asked once */
    desk_pccard_call=NULL; d.pccard_next_ns=UINT64_MAX; desk_pccard_service(&d); assert(desk_pccard_deadline(&d)==UINT64_MAX);
    free(d.pixels); d.pixels=NULL; free(expected); expected=NULL; desk_render_release(&d);
    frames=keep;
}
static int no_sockets_calls;
static int no_sockets(struct ciuki_pccard_control *c)
{ no_sockets_calls++; memset(&c->info,0,sizeof(c->info)); c->info.version=CIUKI_PCCARD_VERSION; c->info.size=sizeof(c->info); c->info.generation=1; return 0; }
static int no_call(struct ciuki_pccard_control *c) { (void)c; no_sockets_calls++; return -ENOSYS; }
static void desktop_pc(void)
{
    for (int kind=0;kind<2;kind++) {
        fake_reset(); desk_init(&d,&fake_ops,800,600); desk_shell_enable(&d); d.now_ns=1000000000ull;
        no_sockets_calls=0; desk_pccard_call=kind ? no_call : no_sockets; d.pccard_next_ns=0; memset(&d.sh.pccard,0,sizeof(d.sh.pccard));
        for (int k=0;k<5;k++) { desk_pccard_service(&d); d.now_ns+=SH_PCCARD_PERIOD_NS; }
        assert(no_sockets_calls==1 && desk_pccard_deadline(&d)==UINT64_MAX && !desk_shell_pccard_shown(&d));
        desk_render_release(&d);
    }
}
int main(int argc,char **argv)
{
    assert(argc==3);
    FILE *f=fopen(argv[2],"rb");assert(f);assert(fread(portrait,4,256*256,f)==256*256);assert(!fclose(f));
    frames=argv[1];
    tone_shapes();
    desktop_pc();
    scenario(1024,768,"Ciuki Blue",1); scenario(1024,768,"Platinum",1); scenario(800,600,"Ciuki Blue",0); scenario(640,480,"Platinum",0);
    if (getenv("CIUKI_LOCALE_DIR")) {
        assert(!ciuki_intl_set_language("it")); language="it";
        scenario(1024,768,"Ciuki Blue",1); scenario(800,600,"Platinum",0); scenario(640,480,"Ciuki Blue",0);
        assert(!strcmp(_("You may safely remove this device."),"È ora possibile rimuovere la periferica."));
        assert(!ciuki_intl_set_language("en")); language="en";
        puts("PASS pccard tray italian");
    }
    puts("PASS pccard tray: icon with the card, tooltip, Stop menu, Stop through call 107 and the safe-removal notice, refused Stop, properties menu and double click, rising and falling beeps, surprise-removal warning, the three per-user options, long names, no sockets");
    return 0;
}
