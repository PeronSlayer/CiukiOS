/* Production media notifications over an updating opaque client. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/desktop/media_notice.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct desktop d;
static uint32_t *expected;
static uint32_t portrait[256*256];
static const uint32_t *icon(const char *name,unsigned size) { return du_icon_argb(name,size); }
static void redraw(void)
{
    uint32_t *pixels=d.pixels; d.pixels=expected;
    desk_composite(&d,(struct desk_box){0,0,(int)d.width,(int)d.height}); d.pixels=pixels;
    fake_presents=0; assert(!desk_redraw(&d));
    if (memcmp(expected,pixels,(size_t)d.width*d.height*4)) {
        const char *path=getenv("CIUKI_MEDIA_FAILURE");
        if (path) { FILE *f=fopen(path,"wb");assert(f);assert(fwrite(pixels,4,(size_t)d.width*d.height,f)==(size_t)d.width*d.height);assert(!fclose(f)); }
        assert(!"notification differs from complete repaint");
    }
}
static void capture(const char *dir,const char *theme,const char *event)
{
    char path[512];snprintf(path,sizeof(path),"%s/%s-%ux%u-%s.xrgb",dir,theme,d.width,d.height,event);
    FILE *f=fopen(path,"wb");assert(f);assert(fwrite(d.pixels,4,(size_t)d.width*d.height,f)==(size_t)d.width*d.height);assert(!fclose(f));
}
static void settle(void) { d.now_ns+=160000000ull;desk_shell_tick(&d);assert(!d.sh.notification.slide);redraw(); }
static void blocker_overflow(unsigned width,unsigned height)
{
    for (int long_names=0;long_names<2;long_names++) {
        struct ciuki_media_blockers b={.count=long_names ? 64 : 30};
        for (unsigned i=0;i<b.count;i++) {
            b.programs[i].pid=i+1;
            snprintf(b.programs[i].name,sizeof(b.programs[i].name),long_names ? "WWWWWWWWWWWWWWWWWWWWWWWWWWW%02u" : "p%u",i);
        }
        char text[320];struct du_rect body=desk_media_notice_body(width,height);
        desk_media_blocker_text(text,sizeof(text),&b,body);
        assert(desk_media_text_fits(text,body));
        const char *tail=strstr(text,"\n... and ");
        unsigned shown=0,remaining=0;
        for (const char *s=text;*s;s++) if (*s=='(') shown++;
        if (tail) {
            assert(sscanf(tail,"\n... and %u more programs.",&remaining)==1 && shown+remaining==b.count && shown);
            assert(!strchr(tail+1,'\n')); /* the visible remaining count is last */
        } else assert(shown==b.count && !long_names && height>480);
        if (height==480 || long_names) assert(tail);
        if (long_names) {
            char first[64];snprintf(first,sizeof(first),"%s (%u)",b.programs[0].name,b.programs[0].pid);
            assert(du_text_wrap(NULL,body,first,0)>1); /* genuine wrapping */
        }
        desk_shell_notify(&d,"Drive is in use",text,DU_DLG_ICON_WARNING,SH_NOTIFY_DETAILS);
        settle(); /* incremental/full rendering parity with the fitted list */
        /* Its settled body has enough full rows, including the count. */
        int lines=du_text_wrap(NULL,body,d.sh.notification.text,0);
        assert(lines*(desk_font_line(desk_theme->font_ui)+1)<=body.h);
        desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    }
}
/* fx-21b: one "USB Device Not Recognized" balloon per device the kernel
 * counts in /dev/media usb_unrecognized, including one that failed before
 * the desktop started; the same count never raises it again. */
static unsigned usb_balloons(void)
{
    return d.sh.notification.active && !strcmp(d.sh.notification.title,DESK_USB_UNRECOGNIZED_TITLE);
}
static void usb_unrecognized(struct ciuki_media_state *m,unsigned width,unsigned height)
{
    assert(desk_media_text_fits(DESK_USB_UNRECOGNIZED_TEXT,desk_media_notice_body((int)width,(int)height)));
    /* fx-notify: notifications stack; Esc closes them one at a time. */
    for (int k=0;k<8 && d.sh.notification.active;k++) desk_shell_key(&d,DU_KEY_ESC,1);
    settle();
    m->usb_unrecognized++;desk_shell_media_update(&d,m);
    assert(usb_balloons() && d.sh.notification.balloon && d.sh.notification.icon==DU_DLG_ICON_WARNING);
    assert(strstr(d.sh.notification.text,"has malfunctioned") && strstr(d.sh.notification.text,"plug it in again"));
    settle();
    assert(desk_shell_key(&d,DU_KEY_ESC,1) && !d.sh.notification.active);redraw();
    desk_shell_media_update(&d,m);assert(!d.sh.notification.active); /* same count: no second balloon */
    m->removable_mask=1u<<4;m->type[4]=CIUKI_MEDIA_USB;m->generation[4]++;desk_shell_media_update(&d,m);
    assert(d.sh.notification.active && !usb_balloons()); /* the re-plugged stick: an ordinary media event */
    settle();desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    m->usb_unrecognized++;desk_shell_media_update(&d,m);assert(usb_balloons());settle();
    desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    /* A desktop started after the failure reports it once. */
    struct ciuki_media_state fresh=*m;memset(&d.sh.media,0,sizeof(d.sh.media));
    desk_shell_media_update(&d,&fresh);assert(usb_balloons());settle();
    desk_shell_key(&d,DU_KEY_ESC,1);redraw();desk_shell_media_update(&d,&fresh);assert(!d.sh.notification.active);
    m->removable_mask=0;m->type[4]=0;desk_shell_media_update(&d,m);settle();desk_shell_key(&d,DU_KEY_ESC,1);redraw();
}
/* fx-endsave: the notification's diagnostic record (diag_record.h, stderr on
 * host builds with CIUKI_DESK_DIAG) captured around one update. */
/* <unistd.h> clashes with ciuki/abi.h's _SC_* names; POSIX declarations. */
int dup(int); int dup2(int,int); int close(int);
static char record[4096];
static void record_update(const struct ciuki_media_state *m)
{
    fflush(stderr);
    FILE *f=tmpfile(); assert(f);
    int saved=dup(2); assert(saved>=0 && dup2(fileno(f),2)==2);
    setenv("CIUKI_DESK_DIAG","1",1);
    desk_shell_media_update(&d,m);
    fflush(stderr); unsetenv("CIUKI_DESK_DIAG");
    assert(dup2(saved,2)==2); close(saved);
    rewind(f); size_t n=fread(record,1,sizeof(record)-1,f); record[n]=0; fclose(f);
}
/* fx-endsave B: a disc that disappears because the kernel quarantined its
 * CD-ROM drive (MEDIA_CD_STATE fault) is a drive error, never "Disc
 * ejected"; a real eject keeps its wording. The record's delimiters are
 * plain double quotes (the trial read title="...' text='...'). */
static void quarantined_drive(struct ciuki_media_state *m)
{
    if (d.sh.notification.active) {desk_shell_key(&d,DU_KEY_ESC,1);redraw();}
    m->removable_mask=1u<<3;m->type[3]=CIUKI_MEDIA_OPTICAL;m->generation[3]=89;desk_shell_media_update(&d,m);
    assert(strstr(d.sh.notification.text,"Disc inserted"));settle();desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    struct ciuki_media_cd_state cd[4]={{.present=1,.fault=1,.letter=3},{.present=0,.fault=1,.letter=4},{.present=1,.letter=5}};
    assert(desk_media_fault_mask(cd,4)==1u<<3);   /* absent or healthy drives never count */
    d.sh.media_fault=desk_media_fault_mask(cd,4);
    m->removable_mask=0;record_update(m);
    assert(d.sh.notification.active && strstr(d.sh.notification.text,"D: CD drive stopped responding"));
    assert(!strstr(d.sh.notification.text,"ejected") && d.sh.notification.icon==DU_DLG_ICON_WARNING);
    assert(strstr(record,"[desktop] notify icon=warning title=\"Removable media\" text=\"D: CD drive stopped responding\"\n"));
    assert(!strchr(record,'\''));
    settle();desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    /* The same drive's next disc and its real eject: "Disc ejected" again. */
    d.sh.media_fault=0;
    m->removable_mask=1u<<3;m->generation[3]=90;desk_shell_media_update(&d,m);settle();desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    m->removable_mask=0;record_update(m);
    assert(strstr(d.sh.notification.text,"D: Disc ejected") && d.sh.notification.icon==DU_DLG_ICON_INFO);
    assert(strstr(record,"[desktop] notify icon=info title=\"Removable media\" text=\"D: Disc ejected\"\n"));
    settle();desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    m->generation[3]=88;
}
static void replay(const char *dir,unsigned width,unsigned height,unsigned theme)
{
    fake_reset(); desk_init(&d,&fake_ops,width,height);
    desk_shell_enable(&d);desk_theme_use(desk_theme_at(theme)->name);d.mouse_x=-100;d.mouse_y=-100;d.now_ns=1000000000ull;d.icon=icon;d.portrait=portrait;
    size_t bytes=(size_t)width*height*4;d.pixels=calloc(1,bytes);expected=calloc(1,bytes);assert(d.pixels&&expected);
    struct desk_client *c=&d.clients[0];c->window=1;c->order=1;c->frame=(struct desk_box){40,40,(int)width-80,(int)height-80};
    struct desk_box content=desk_content(c);c->info.width=(unsigned)content.w;c->info.height=(unsigned)content.h;
    c->pixels=calloc((size_t)content.w*content.h,4);assert(c->pixels);strcpy(c->title,"Files - E:");
    struct ciuki_media_state m={.version=CIUKI_MEDIA_VERSION,.size=sizeof(m)};desk_shell_media_update(&d,&m);redraw();
    m.removable_mask=1u<<4;m.generation[4]=77;m.type[4]=CIUKI_MEDIA_USB;desk_shell_media_update(&d,&m);
    assert(d.sh.notification.active && d.sh.notification.slide>0);redraw();   /* fx-notify: sliding in from the right */
    const char *name=theme==0 ? "platinum" : "ciuki-blue";
    capture(dir,name,"attach-enter");settle();capture(dir,name,"attach");
    /* This precise client-only damage used to overwrite the notice. */
    struct desk_box dirty={(int)width-280,(int)height-130,200,40};
    desk_damage_add(&d.damage,dirty,width,height);redraw();
    /* Writes/client redraw while the panel lives: keep all overlay pixels. */
    for (unsigned i=0;i<(unsigned)content.w*content.h;i++) ((uint32_t *)c->pixels)[i]=0x345678;
    desk_damage_add(&d.damage,content,width,height);redraw();capture(dir,name,"write");
    struct ciuki_media_blockers b={.count=2,.programs={{42,"ciuknote"},{43,"terminal"}}};char text[320];
    desk_media_blocker_text(text,sizeof(text),&b,desk_media_notice_body(width,height));desk_shell_notify(&d,"Drive is in use",text,DU_DLG_ICON_WARNING,SH_NOTIFY_DETAILS);
    settle();capture(dir,name,"busy");
    /* fx-notify: the attach notification is stacked under it; Esc closes both in turn. */
    assert(desk_shell_key(&d,DU_KEY_ESC,1)&&d.sh.notification.active);desk_shell_key(&d,DU_KEY_ESC,1);
    assert(!d.sh.notification.active);settle();redraw();
    m.removable_mask=0;m.type[4]=CIUKI_MEDIA_SAFE_REMOVED;desk_shell_media_update(&d,&m);
    assert(strstr(d.sh.notification.text,"Safe to unplug") && !d.sh.notification.balloon);settle();capture(dir,name,"safe");
    uint64_t expires=d.sh.notification.expires;
    desk_shell_media_update(&d,&m);assert(d.sh.notification.expires==expires);redraw(); /* physical detach: no second event */
    d.now_ns=expires-1;desk_shell_tick(&d);assert(d.sh.notification.active);redraw();
    d.now_ns=expires;desk_shell_tick(&d);assert(!d.sh.notification.active);redraw();capture(dir,name,"dismissed");
    m.removable_mask=1u<<3;m.type[3]=CIUKI_MEDIA_OPTICAL;m.generation[3]=88;desk_shell_media_update(&d,&m);settle();capture(dir,name,"cd-insert");
    assert(strstr(d.sh.notification.text,"Disc inserted"));
    m.removable_mask=0;desk_shell_media_update(&d,&m);settle();capture(dir,name,"cd-eject");
    assert(strstr(d.sh.notification.text,"Disc ejected"));
    /* Close affordance dismisses without opening the media menu/dialog
     * (fx-notify N1: the 7x7 cross 16 px from the right, 9 px down, acting
     * on the release). */
    int panel_w=(int)width-16<300 ? (int)width-16 : 300;
    d.mouse_x=(int)width-8-panel_w+panel_w-13; d.mouse_y=DESK_TOPBAR+6+12;
    assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,1));assert(desk_shell_button(&d,CIUKI_BUTTON_LEFT,0));
    /* The Disc inserted panel stacked below moves up; Esc dismisses it. */
    assert(d.sh.notification.active && strstr(d.sh.notification.text,"Disc inserted") && !d.sh.media_open);settle();redraw();
    desk_shell_key(&d,DU_KEY_ESC,1);assert(!d.sh.notification.active);settle();redraw();
    desk_shell_notify(&d,"Removable media","A notification to dismiss.",DU_DLG_ICON_INFO,SH_NOTIFY_MEDIA);settle();
    /* fx-notify: an outside click leaves the notification (it does not
     * steal the ordinary click either); Esc dismisses it. */
    d.mouse_x=0;d.mouse_y=100;desk_shell_button(&d,CIUKI_BUTTON_LEFT,1);assert(d.sh.notification.active);
    desk_shell_button(&d,CIUKI_BUTTON_LEFT,0);desk_shell_key(&d,DU_KEY_ESC,1);assert(!d.sh.notification.active);settle();redraw();
    quarantined_drive(&m);
    m.removable_mask=1u<<4;m.type[4]=CIUKI_MEDIA_USB;m.generation[4]++;desk_shell_media_update(&d,&m);
    m.removable_mask=0;m.type[4]=CIUKI_MEDIA_USB_QUARANTINED;desk_shell_media_update(&d,&m);
    assert(strstr(d.sh.notification.text,"E: USB drive stopped responding") && d.sh.notification.icon==DU_DLG_ICON_WARNING);
    settle();desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    m.removable_mask=1u<<4;m.type[4]=CIUKI_MEDIA_USB;m.generation[4]++;desk_shell_media_update(&d,&m);settle();desk_shell_key(&d,DU_KEY_ESC,1);redraw();
    m.removable_mask=0;m.type[4]=0;desk_shell_media_update(&d,&m);settle();capture(dir,name,"unsafe");assert(d.sh.notification.balloon);
    blocker_overflow(width,height);
    usb_unrecognized(&m,width,height);
    free((void *)c->pixels);c->pixels=NULL;c->window=0;desk_render_release(&d);free(d.pixels);free(expected);assert(!fake_live());
}
int main(int argc,char **argv)
{
    assert(argc==3);FILE *f=fopen(argv[2],"rb");assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    for (unsigned theme=0;theme<(unsigned)desk_theme_count();theme++) { replay(argv[1],640,480,theme);replay(argv[1],1024,768,theme); }
    puts("PASS blocker notification rows: 30 short/64 long wrapped names, visible exact remainder, both themes and two resolutions");
    puts("PASS removable notification replay: attach/write/busy/safe/detach/CD/unsafe, entry/expiry/Escape/outside click, opaque client damage, both themes and two resolutions");
    puts("PASS fx-21b USB Device Not Recognized: one warning balloon per counted device (also before the desktop started), none for an unchanged count, ordinary media notice for the re-plugged stick");
    return 0;
}
