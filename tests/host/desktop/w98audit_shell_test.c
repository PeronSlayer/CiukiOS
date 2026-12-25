/* fx-w98audit: Windows 98 everyday shell behaviour on the production desktop.
 * References: Windows 98 Resource Kit App. G ("Shortcuts for Objects, Folders,
 * and Windows Explorer", "General Keyboard-only Commands"); the Start button
 * menu (Open, Explore, Find), Start > Log Off confirmation, the clock tooltip
 * in the Regional Settings long date, Alt+Tab rows of seven.
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct desktop d;
static uint32_t portrait[256*256];
static uint32_t window_pixel;
static size_t bytes;
static const char *directory;

static void full(void)
{
    d.v3_cursor_hidden=1;
    desk_composite(&d,(struct desk_box){0,0,d.width,d.height}); d.frame_valid=1;
}
static void parity(void)
{
    d.v3_cursor_hidden=1; fake_presents=0; assert(!desk_redraw(&d));
    uint32_t *copy=malloc(bytes); assert(copy); memcpy(copy,d.pixels,bytes);
    full();
    if (memcmp(copy,d.pixels,bytes)) for (size_t k=0;k<bytes/4;k++) if (copy[k]!=d.pixels[k]) {
        fprintf(stderr,"w98audit parity %s %ux%u at %zu,%zu incremental=%06x full=%06x\n",desk_theme->name,d.width,d.height,
                k%d.width,k/d.width,copy[k],d.pixels[k]); break;
    }
    assert(!memcmp(copy,d.pixels,bytes)); free(copy); d.damage.count=0; d.cursor_dirty=0;
}
static void frame(const char *state)
{
    char path[1024];
    snprintf(path,sizeof(path),"%s/%s-%ux%u-%s.xrgb",directory,
        !strcmp(desk_theme->name,"Platinum") ? "platinum" : "ciuki-blue",d.width,d.height,state);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(d.pixels,1,bytes,f)==bytes && !fclose(f));
}
static void point(int x, int y)
{
    /* fx-integfix11: pixel destination, unscaled MouseKeys motion (fx-mouseaccel scales relative hardware counts). */
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,.value=x-d.mouse_x,.value2=y-d.mouse_y};
    desk_input(&d,&e);
}
static void press(int button)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_BUTTON,.code=button,.value=1};
    desk_input(&d,&e); e.value=0; desk_input(&d,&e);
}
static void key(int code) { desk_shell_key(&d,code,1); desk_shell_key(&d,code,0); }
static int find_internal(int kind)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].window && d.clients[i].internal==kind) return i;
    return -1;
}
static int menu_item(int level, int action)
{
    for (int k=0;k<d.sh.menus[level].count;k++) if (d.sh.menus[level].items[k].action==action) return k;
    return -1;
}
/* Hover the item: the production hit test sets the hot row. */
static void hover_item(int level, int k)
{
    struct desk_box b=d.sh.menus[level].box;
    for (int y=b.y;y<b.y+b.h;y++) { point(b.x+b.w/2,y); if (d.sh.menus[level].hot==k) return; }
    assert(!"menu item not reachable");
}
static void close_all(void)
{
    if (d.sh.levels) desk_menu_close(&d);
    for (int i=0;i<DESK_CLIENTS;i++) if (d.clients[i].window && d.clients[i].internal) desk_drop_client(&d,i);
    d.sh.confirm=0; d.sh.want_power=0;
    full(); d.damage.count=0;
}

static void start_button_menu(void)
{
    struct desk_box b=desk_start_button(&d);
    int cx=b.x+b.w/2, cy=b.y+b.h/2;
    /* Right click on Start: Open, Explore, Find (Windows 98), never the Start menu. */
    point(cx,cy); press(CIUKI_BUTTON_RIGHT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_START_BUTTON && d.sh.menus[0].count==3);
    for (int k=0;k<3;k++) assert(d.sh.menus[0].items[k].action==SH_ACT_START_BUTTON && d.sh.menus[0].items[k].arg==k);
    assert(d.sh.menus[0].items[0].flags&(SH_ITEM_DEFAULT|SH_ITEM_DISABLED));   /* Open is the default; greyed without /Programs/files */
    assert(!(d.sh.menus[0].items[2].flags&SH_ITEM_DISABLED));
    parity(); frame("start-button-menu");
    assert(desk_shell_key(&d,DU_KEY_ESC,1)); desk_shell_key(&d,DU_KEY_ESC,0); assert(!d.sh.levels); parity();
    /* With the Start menu open, a right click on the button gives the same menu. */
    point(cx,cy); press(CIUKI_BUTTON_LEFT); assert(d.sh.menus[0].kind==SH_MENU_START);
    press(CIUKI_BUTTON_RIGHT); assert(d.sh.levels==1 && !d.menu_open && d.sh.menus[0].kind==SH_MENU_START_BUTTON);
    close_all();
    /* Keyboard: Tab from the desktop focuses Start; Shift+F10 is the button's menu, not the taskbar's. */
    d.focus=-1; key(DU_KEY_TAB); assert(d.sh.taskbar_key && d.sh.task_pick==DESK_CLIENTS);
    desk_shell_key(&d,0x2a,1); desk_shell_key(&d,DU_KEY_F10,1); desk_shell_key(&d,DU_KEY_F10,0); desk_shell_key(&d,0x2a,0);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_START_BUTTON);
    close_all();
    /* Tooltip: "Click here to begin." */
    point(cx,cy); d.sh.tooltip=8; char tip[256]; desk_shell_tooltip_text(&d,tip,sizeof(tip));
    assert(!strcmp(tip,"Click here to begin.")); d.sh.tooltip=0; point(400,300);
    puts("PASS fx-w98audit Start button: right-click and Shift+F10 menu Open/Explore/Find, tooltip");
}

static void start_menu_right_click(void)
{
    struct desk_box b=desk_start_button(&d);
    point(b.x+b.w/2,b.y+b.h/2); press(CIUKI_BUTTON_LEFT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_START);
    int shutdown=menu_item(0,SH_ACT_SHUTDOWN), run=menu_item(0,SH_ACT_RUN), programs=-1;
    for (int k=0;k<d.sh.menus[0].count;k++)
        if (d.sh.menus[0].items[k].action==SH_ACT_SUBMENU && d.sh.menus[0].items[k].arg==SH_MENU_PROGRAMS) programs=k;
    assert(shutdown>=0 && run>=0);
    /* A right click on a command never runs it (it used to open Shut Down). */
    hover_item(0,shutdown); press(CIUKI_BUTTON_RIGHT);
    assert(find_internal(DESK_INTERNAL_SHUTDOWN)<0 && d.sh.levels==1);
    hover_item(0,run); press(CIUKI_BUTTON_RIGHT);
    assert(find_internal(DESK_INTERNAL_RUN)<0 && d.sh.levels==1);
    /* A right click on a submenu still opens it. */
    if (programs>=0) { hover_item(0,programs); press(CIUKI_BUTTON_RIGHT); assert(d.sh.levels==2); }
    /* The left click still runs the command. */
    if (d.sh.levels>1) desk_menu_close(&d), point(b.x+b.w/2,b.y+b.h/2), press(CIUKI_BUTTON_LEFT);
    shutdown=menu_item(0,SH_ACT_SHUTDOWN); hover_item(0,shutdown); press(CIUKI_BUTTON_LEFT);
    assert(find_internal(DESK_INTERNAL_SHUTDOWN)>=0);
    close_all();
    puts("PASS fx-w98audit Start menu: right click opens submenus only, never runs Shut Down or Run");
}

static void logoff_confirmation(void)
{
    for (int answer=0;answer<3;answer++) {
        struct desk_box b=desk_start_button(&d);
        point(b.x+b.w/2,b.y+b.h/2); press(CIUKI_BUTTON_LEFT);
        int k=menu_item(0,SH_ACT_LOGOFF); assert(k>=0);
        if (answer==2) key(0x26);   /* L: the &Log Off access key */
        else { hover_item(0,k); press(CIUKI_BUTTON_LEFT); }
        int m=find_internal(DESK_INTERNAL_MESSAGE);
        assert(m>=0 && d.sh.confirm==SH_CONFIRM_LOGOFF && !d.sh.want_power);
        assert(!strcmp(d.sh.message_title,"Log Off CiukiOS") && strstr(d.sh.message_text,"log off"));
        if (!answer) { parity(); frame("logoff-confirm"); }
        d.focus=m;
        key(answer==1 ? DU_KEY_ESC : DU_KEY_ENTER);
        assert(!d.sh.confirm && d.sh.want_power==(answer==1 ? 0 : 3));
        close_all();
    }
    /* Closing the question (title button) is No. */
    struct desk_box b=desk_start_button(&d);
    point(b.x+b.w/2,b.y+b.h/2); press(CIUKI_BUTTON_LEFT);
    hover_item(0,menu_item(0,SH_ACT_LOGOFF)); press(CIUKI_BUTTON_LEFT);
    int m=find_internal(DESK_INTERNAL_MESSAGE); assert(m>=0);
    desk_drop_client(&d,m); assert(!d.sh.confirm && !d.sh.want_power);
    close_all();
    puts("PASS fx-w98audit Log Off: Yes/No question before the session ends (Enter, Esc, access key, close box)");
}

static void line_up_with_auto_arrange(void)
{
    d.sh.cfg.icon_auto_arrange=1; desk_menu_open(&d,SH_MENU_DESKTOP,200,200);
    int k=menu_item(0,SH_ACT_ARRANGE); assert(k>=0 && (d.sh.menus[0].items[k].flags&SH_ITEM_DISABLED));
    desk_menu_close(&d); d.sh.cfg.icon_auto_arrange=0; desk_menu_open(&d,SH_MENU_DESKTOP,200,200);
    k=menu_item(0,SH_ACT_ARRANGE); assert(k>=0 && !(d.sh.menus[0].items[k].flags&SH_ITEM_DISABLED));
    close_all();
    puts("PASS fx-w98audit desktop menu: Line Up Icons greyed while Auto Arrange is on");
}

static void alt_print_screen(void)
{
    desk_shell_key(&d,0x38,1); desk_shell_key(&d,CIUKI_KEY_PRINTSCREEN,1); desk_shell_key(&d,CIUKI_KEY_PRINTSCREEN,0);
    assert(d.sh.alt_used);   /* releasing Alt is not a lone Alt tap for the program */
    desk_shell_key(&d,0x38,0); assert(!(d.sh.modifiers&DU_ALT));
    puts("PASS fx-w98audit Alt+Print Screen: the Alt release is consumed");
}

static void clock_tooltip(void)
{
    char text[256];
    int tray_width=desk_shell_tray_box(&d).w;
    d.app_test=0; d.local_offset=0; d.realtime_second=1794830400ull;   /* Monday 16 November 2026 12:00 UTC */
    reg_defaults(&d.sh.cfg.regional,0); d.sh.tooltip=1;
    desk_shell_tooltip_text(&d,text,sizeof(text)); assert(!strcmp(text,"Monday, November 16, 2026"));
    strcpy(d.sh.cfg.regional.value[REG_LONG_DATE],"d MMMM yyyy");
    desk_shell_tooltip_text(&d,text,sizeof(text)); assert(!strcmp(text,"16 November 2026"));
    strcpy(d.sh.cfg.regional.value[REG_LONG_DATE],"ddd dd/MM/yy 'week'");
    desk_shell_tooltip_text(&d,text,sizeof(text)); assert(!strcmp(text,"Mon 16/11/26 week"));
    reg_defaults(&d.sh.cfg.regional,1);   /* Italian region: day month year, no comma */
    desk_shell_tooltip_text(&d,text,sizeof(text)); assert(!strcmp(text,"Monday 16 November 2026"));
    d.sh.cfg.regional.value[REG_LONG_DATE][0]=0;   /* no picture: the translated fallback */
    desk_shell_tooltip_text(&d,text,sizeof(text)); assert(strstr(text,"November") && strstr(text,"2026"));
    /* fx-startbar: the bar's one-line clock shows the Regional Settings short date. */
    reg_defaults(&d.sh.cfg.regional,1);
    desk_shell_date_text_at(&d,d.realtime_second,text,sizeof(text)); assert(!strcmp(text,"16/11/2026"));
    reg_defaults(&d.sh.cfg.regional,0); d.sh.tooltip=0;
    desk_shell_date_text_at(&d,d.realtime_second,text,sizeof(text)); assert(!strcmp(text,"11/16/26"));
    strcpy(d.sh.cfg.regional.value[REG_DATE],"not a date");   /* not a date picture: ISO 8601 */
    desk_shell_date_text_at(&d,d.realtime_second,text,sizeof(text)); assert(!strcmp(text,"2026-11-16"));
    reg_defaults(&d.sh.cfg.regional,0);
    desk_shell_tray_damage(&d,tray_width);   /* the date column follows the month, as desktop.c does on a clock change */
    puts("PASS fx-w98audit clock tooltip: Regional Settings long date (dddd, MMMM dd, yyyy), pictures and fallback");
}

/* Windows 98 SE: the speaker icon's own menu; the clock gives the taskbar menu
 * headed by Adjust Date/Time; the language and accessibility indicators have
 * tooltips. */
static void tray_menus_and_tips(void)
{
    struct desk_box v=desk_shell_tray_icon_box(&d,SH_TRAY_VOLUME);
    assert(v.w>0);
    point(v.x+v.w/2,v.y+v.h/2); press(CIUKI_BUTTON_RIGHT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_TRAY_VOLUME && d.sh.menus[0].count==2);
    assert(d.sh.menus[0].items[0].action==SH_ACT_VOLUME_CONTROLS);
    assert(d.sh.menus[0].items[1].action==SH_ACT_CONTROL && d.sh.menus[0].items[1].arg==CP_MULTIMEDIA+1);
    assert(!strcmp(d.sh.menus[0].items[0].label,"Open Volume Controls") && !strcmp(d.sh.menus[0].items[1].label,"Adjust Audio Properties"));
    parity(); frame("tray-volume-menu");
    close_all();
    struct desk_box c=desk_shell_clock_box(&d);
    point(c.x+c.w/2,c.y+c.h/2); press(CIUKI_BUTTON_RIGHT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_TASKBAR);
    assert(d.sh.menus[0].items[0].action==SH_ACT_CONTROL && d.sh.menus[0].items[0].arg==CP_DATETIME+1);
    assert(!strcmp(d.sh.menus[0].items[0].label,"Adjust Date/Time") && (d.sh.menus[0].items[1].flags&SH_ITEM_SEPARATOR));
    assert(menu_item(0,SH_ACT_CASCADE)>=0 && menu_item(0,SH_ACT_TASKBAR_PROPERTIES)>=0);
    close_all();
    /* An empty taskbar spot keeps the plain taskbar menu. */
    struct desk_box bar=desk_taskbar(&d);
    point(bar.x+bar.w/2,bar.y+bar.h/2); press(CIUKI_BUTTON_RIGHT);
    assert(d.sh.levels==1 && d.sh.menus[0].kind==SH_MENU_TASKBAR && d.sh.menus[0].items[0].action==SH_ACT_CASCADE);
    close_all();
    char tip[256];
    d.sh.cfg.language_indicator=1; d.sh.cfg.keyboard_mask=3; d.sh.cfg.keyboard=1;   /* US + Italian installed, Italian active */
    struct desk_box l=desk_shell_tray_icon_box(&d,SH_TRAY_LANGUAGE); assert(l.w>0);
    point(l.x+l.w/2,l.y+l.h/2); d.sh.tooltip=9; desk_shell_tooltip_text(&d,tip,sizeof(tip));
    assert(!strcmp(tip,"Italian"));
    d.acc.shown_visible=1; d.acc.shown_bits=(1u<<ACC_F_STICKY)|(1u<<ACC_F_MOUSE);
    d.sh.tooltip=10; desk_shell_tooltip_text(&d,tip,sizeof(tip));
    assert(!strcmp(tip,"StickyKeys, MouseKeys"));
    d.sh.tooltip=0; d.acc.shown_visible=0; d.acc.shown_bits=0;
    d.sh.cfg.language_indicator=0; d.sh.cfg.keyboard_mask=1; d.sh.cfg.keyboard=0;
    point(400,300); close_all();
    puts("PASS fx-w98audit tray: speaker menu (Open Volume Controls, Adjust Audio Properties), clock Adjust Date/Time, language and accessibility tooltips");
}

static void make_windows(unsigned count)
{
    for (unsigned k=0;k<count;k++) {
        struct desk_client *c=&d.clients[k];
        memset(c,0,sizeof(*c));
        c->window=1; c->order=++d.order; c->channel=-1; c->resizable=1;
        c->min_width=c->min_height=c->step_width=c->step_height=1; c->max_width=c->max_height=2048;
        c->pixels=&window_pixel; c->info.width=c->info.height=1;
        c->frame=desk_frame(40+(int)k*8,60+(int)k*8,160,100);
        snprintf(c->title,sizeof(c->title),"Window %u",k+1);
    }
    d.focus=(int)count-1;
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
}
static void alt_tab_rows(void)
{
    window_pixel=desk_theme->window;
    make_windows(20); parity();
    desk_shell_key(&d,0x38,1); desk_shell_key(&d,DU_KEY_TAB,1); desk_shell_key(&d,DU_KEY_TAB,0);
    assert(d.sh.switcher && d.sh.switch_count==20);
    parity();
    struct desk_box s=d.popup_shown[SH_LEVELS+4];
    assert(s.w>0 && s.x>=0 && s.y>=0 && s.x+s.w<=(int)d.width && s.y+s.h<=(int)d.height);
    assert(s.w<=7*44+24+16 && s.h>=92+2*44);   /* three rows of seven */
    frame("alt-tab-20");
    desk_shell_key(&d,DU_KEY_ESC,1); desk_shell_key(&d,DU_KEY_ESC,0);
    assert(!d.sh.switcher && d.focus==19);   /* Esc keeps the active window */
    desk_shell_key(&d,0x38,0);
    parity();
    for (unsigned k=0;k<20;k++) { memset(&d.clients[k],0,sizeof(d.clients[k])); d.clients[k].channel=-1; }
    d.focus=-1; full(); d.damage.count=0;
    puts("PASS fx-w98audit Alt+Tab: 20 windows wrap into rows of seven inside an 800x600 screen, Esc keeps the window");
}

int main(int argc, char **argv)
{
    assert(argc==3);
    FILE *f=fopen(argv[1],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    directory=argv[2];
    for (int theme=0; theme<desk_theme_count(); theme++) {
        fake_reset(); desk_init(&d,&fake_ops,800,600);
        d.portrait=portrait; d.v3_cursor_hidden=1; desk_shell_enable(&d);
        strcpy(d.sh.cfg.theme,desk_theme_at(theme)->name); desk_shell_apply(&d);
        d.realtime_second=12*3600; d.sh.cfg.clock_24h=1;
        bytes=(size_t)d.width*d.height*4;
        d.pixels=calloc((size_t)d.width*d.height,4); assert(d.pixels);
        full(); d.damage.count=0;
        start_button_menu();
        start_menu_right_click();
        logoff_confirmation();
        line_up_with_auto_arrange();
        alt_print_screen();
        alt_tab_rows();
        clock_tooltip();
        tray_menus_and_tips();
        free(d.pixels);
    }
    puts("PASS fx-w98audit shell");
    return 0;
}
