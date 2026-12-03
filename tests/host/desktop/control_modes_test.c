/* SPDX-License-Identifier: MIT
 * Production Control Panel display model, widgets and protocol; host evidence. */
#include "../../../apps/control/control.h"
#include "acc_test.h"
#include "display_fixture.h"
#include "../../../apps/libdeskui/internal.h"
#include <errno.h>
#include <stddef.h>
_Static_assert(sizeof(struct ciuki_display_mode) == 12, "f1-23 mode ABI");
_Static_assert(offsetof(struct ciuki_display_info, modes) == 228, "f1-23 info ABI");
_Static_assert(sizeof(struct ciuki_display_info) == 1764, "fx-edid info size");
static struct cp_app a;
static struct du_ui u;
static struct ciuki_display_info info;
static uint32_t pixels[CP_WIDTH * CP_HEIGHT];
static uint32_t portrait[256 * 256];
static char saved[CFG_TEXT_MAX]; static size_t saved_n;
static int query_error, save_error, queue_error, requests, saves;
static uint16_t requested;
static uint32_t requested_rate,current_rate;
static uint32_t current_request;
static int rates_enabled, target_rates, rates_error, query_invalidates_rates;
static uint16_t rate_query_mode;
static int rates(void *ctx,struct ciuki_display_refresh *r)
{
    (void)ctx;assert(rates_enabled);rate_query_mode=r->mode_id;
    if(rates_error)return -EIO;
    r->current_millihz=current_rate;
    if(target_rates && r->mode_id!=0x118) {r->supported_count=1;r->rates_millihz[0]=59940;return 0;}
    r->supported_count=2;r->rates_millihz[0]=60004;r->rates_millihz[1]=75000;return 0;
}
static int rate_request(void *ctx,struct ciuki_display_refresh *r)
{(void)ctx;r->current_millihz=current_request;return 0;}
static struct ciuki_message wire;
/* The SDK query symbol is supplied only by this host harness. */
int ciuki_display_query(struct ciuki_display_info *d)
{
    assert(d->version == CIUKI_DISPLAY_VERSION && d->size == sizeof(*d));
    if (query_error) return -ENOSYS;
    *d = info; return 0;
}
static int query(void *ctx, struct ciuki_display_info *d) {
    (void)ctx;if(query_invalidates_rates)rates_error=1;return ciuki_display_query(d);
}
static int native_monitor(void *ctx,struct ciuki_monitor_info *m)
{
    (void)ctx;assert(m->version==CIUKI_MONITOR_VERSION && m->size==sizeof(*m));
    m->flags=CIUKI_MONITOR_PANEL|CIUKI_MONITOR_PANEL_ACTIVE;
    m->native_width=1024;m->native_height=768;return 0;
}
static int load(void *ctx, char *out, size_t cap, size_t *n)
{ (void)ctx; assert(saved_n < cap); memcpy(out, saved, saved_n); *n = saved_n; return 0; }
static int save(void *ctx, const char *s, size_t n)
{ (void)ctx; if (save_error) return -1; assert(n < sizeof(saved)); memcpy(saved, s, n); saved[n] = 0; saved_n = n; saves++; return 0; }
static int apply(void *ctx, unsigned request, int value, int flag)
{
    (void)ctx; if (queue_error) return -1;
    cp_settings_message(&wire, (unsigned)++requests, request, value, flag);
    static struct desk_packet p;
    assert(desk_parse(&wire, 1, NULL, &p) && p.request == request && p.serial == (unsigned)requests);
    if (request == DESK_SETTINGS_DISPLAY || request == DESK_SETTINGS_DISPLAY_PREVIEW) { assert((rates_enabled || !flag) && p.values[1]==(uint32_t)flag && !p.values[2]); requested = (uint16_t)p.values[0];requested_rate=(uint32_t)flag; }
    return 0;
}
static int open_applet(void *ctx,int page)
{
    (void)ctx; return cp_applet_message(&wire,(unsigned)++requests,page);
}
static void changed_mode(uint16_t id)
{
    int found = 0;
    for (unsigned i = 0; i < info.mode_count; i++) {
        struct ciuki_display_mode *m = &info.modes[i]; m->current = m->id == id;
        if (m->current) { info.width = m->width; info.height = m->height; info.bpp = m->bpp; info.pitch = m->pitch; found = 1; }
    }
    assert(found);
}
static void select(int id, int index)
{
    if(id==CP_DISPLAY_TABS_ID) {
        if(index==CP_EFFECTS || index==CP_THEMES || index==CP_WEB) {
            cp_open(&a,index==CP_EFFECTS ? CP_VISUAL_EFFECTS : index==CP_THEMES ? CP_DESKTOP_THEMES : CP_DESKTOP_WEB);return;
        }
        assert(index>=CP_BACKGROUND && index<=CP_SCREEN_SAVER); /* this fixture has no board */
        if(a.page!=CP_DISPLAY)cp_open(&a,CP_DISPLAY);
    }
    struct du_event e = {.type = DU_EV_SELECT, .id = id, .index = index}; u.event(&u, &e, u.user);
}
static void select_desktop_picture(unsigned icon,unsigned picture)
{
    /* fx-cxdeskicons: system-icon selector -> Change Icon -> picture list. */
    select(4395,(int)icon); at_click_widget(&u,4396);
    assert(du_dialog_id(&u)==4398);
    struct du_widget *list=&u.dialog.items[4];
    assert(list->kind==DU_LISTVIEW && list->count==2 && picture<list->count);
    assert(list->items[0].icon32 && list->items[1].icon32);
    at_click(&u,list->box.x+40,list->box.y+12); at_tap(&u,DU_KEY_HOME);
    if(picture) at_tap(&u,DU_KEY_RIGHT);
    assert(a.desktop_picture_choice==picture);
    at_tap(&u,DU_KEY_ENTER); assert(!du_dialog_id(&u));
    assert((unsigned)(icon==CFG_ICON_DOCUMENTS ? a.cfg.document_icon : a.cfg.recycle_icon)==picture);
}
static unsigned hwid_calls;
static int hwid_lookup(void *ctx,unsigned vendor,unsigned device,char *out,size_t size)
{
    (void)ctx; hwid_calls++;
    return cp_hwid_lookup_json("{\"5333:8c2e\":\"S3 SuperSavage IX/C SDR\",\"1002:4c52\":\"ATI Rage Mobility M/P\"}",vendor,device,out,size);
}
static void attach(int page)
{
    memset(&a, 0, sizeof(a));
    a.host = (struct cp_host){.load = load, .save = save, .apply = apply, .open_applet=open_applet, .display = query, .portrait = portrait, .hwid_name=hwid_lookup,
                             .screen_w = 1024, .screen_h = 768, .machine = "i686"};
    du_init(&u, pixels, CP_WIDTH, CP_HEIGHT); u.focused_window = 1;
    assert(!cp_attach(&a, &u, page) && u.count < DU_WIDGETS);
}
static void init(void)
{
    rates_enabled=target_rates=rates_error=query_invalidates_rates=0;current_rate=requested_rate=0;
    display_fixture(&info); query_error = save_error = queue_error = requests = saves = 0; requested = 0;
    strcpy(saved, "wallpaper=none\ndisplay_mode=280\nfuture_key=kept\nrecent=/Documents/note.txt\n"); saved_n = strlen(saved);
    attach(CP_ADAPTER);
}
static struct sh_edit_request menu_request;
static char menu_arguments[1024],explored[CFG_PATH_MAX];
static int menu_pending,menu_error;
static int menu_begin_fake(void *ctx,const struct sh_edit_request *r,const char *args)
{ (void)ctx;if (menu_pending) return -EBUSY;menu_request=*r;snprintf(menu_arguments,sizeof(menu_arguments),"%s",args);menu_pending=1;return 0; }
static int menu_poll_fake(void *ctx,struct cp_menu_result *r)
{
    (void)ctx;if (!menu_pending) return 0;menu_pending=0;memset(r,0,sizeof(*r));r->operation=menu_request.operation;r->error=menu_error;
    r->count=1;strcpy(r->entries[0].label,"Test shortcut");strcpy(r->entries[0].path,SH_PROGRAMS_FOLDER "/Test.lnk");r->entries[0].folder=-1;return 1;
}
static int menu_explore_fake(void *ctx,const char *path)
{ (void)ctx;snprintf(explored,sizeof(explored),"%s",path);return 0; }
static void menu_dialog(int id,int button,const char *value)
{ du_dialog_close(&u);struct du_event e={.type=DU_EV_DIALOG,.id=id,.index=button,.text=value};u.event(&u,&e,u.user); }
static void taskbar_settings(void)
{
    enum { TASKBAR_CLOCK_WIDGET=1960, QUICK_LAUNCH_WIDGET=1961 };
    init(); cp_open(&a,CP_TASKBAR);
    assert(du_get(&u,TASKBAR_CLOCK_WIDGET) && du_get(&u,QUICK_LAUNCH_WIDGET));
    assert(du_get(&u,TASKBAR_CLOCK_WIDGET)->value && du_get(&u,QUICK_LAUNCH_WIDGET)->value);
    at_click_widget(&u,TASKBAR_CLOCK_WIDGET); at_click_widget(&u,QUICK_LAUNCH_WIDGET);
    at_click_widget(&u,CP_APPLY);
    assert(strstr(saved,"taskbar_clock=0\n") && strstr(saved,"quick_launch=0\n"));
    assert(strstr(saved,"future_key=kept\n") && strstr(saved,"recent=/Documents/note.txt\n"));
    static struct ciuki_settings roundtrip; cfg_defaults(&roundtrip); assert(!cfg_parse(&roundtrip,saved,saved_n));
    assert(!roundtrip.taskbar_clock && !roundtrip.quick_launch);
    at_click_widget(&u,1962);at_click_widget(&u,1963);at_click_widget(&u,1964);at_click_widget(&u,CP_APPLY);
    assert(strstr(saved,"taskbar_top=0\n") && strstr(saved,"taskbar_autohide=1\n") && strstr(saved,"start_small=1\n"));
    a.host.menu_begin=menu_begin_fake;a.host.menu_poll=menu_poll_fake;a.host.menu_explore=menu_explore_fake;
    menu_pending=menu_error=0;select(CP_TASKBAR_TABS,1);assert(a.menu_busy && menu_request.operation==SH_EDIT_REFRESH);cp_menu_poll(&a);
    assert(du_get(&u,CP_START_ADD) && du_get(&u,CP_START_REMOVE) && du_get(&u,CP_START_ADVANCED) && du_get(&u,CP_START_CLEAR) && du_get(&u,CP_START_LIST)->count==1);
    at_click_widget(&u,CP_START_ADD);assert(du_dialog_id(&u)==CP_ADD_TARGET);
    menu_dialog(CP_ADD_TARGET,0,"/Programs/ciuknote");assert(du_dialog_id(&u)==CP_ADD_ARGS);
    menu_dialog(CP_ADD_ARGS,0,"/Documents/note.txt");menu_dialog(CP_ADD_FOLDER,0,SH_PROGRAMS_FOLDER "/Accessories");menu_dialog(CP_ADD_NAME,0,"My Note");
    assert(a.menu_busy && menu_request.operation==SH_EDIT_ADD && !strcmp(menu_request.path,"/Programs/ciuknote") && !strcmp(menu_request.destination,SH_PROGRAMS_FOLDER "/Accessories") && !strcmp(menu_request.name,"My Note") && !strcmp(menu_arguments,"/Documents/note.txt"));cp_menu_poll(&a);
    at_click_widget(&u,CP_START_REMOVE);assert(du_dialog_id(&u)==CP_REMOVE_CONFIRM);menu_dialog(CP_REMOVE_CONFIRM,1,NULL);assert(!a.menu_busy);
    at_click_widget(&u,CP_START_REMOVE);menu_dialog(CP_REMOVE_CONFIRM,0,NULL);assert(menu_request.operation==SH_EDIT_DELETE && !strcmp(menu_request.path,SH_PROGRAMS_FOLDER "/Test.lnk"));cp_menu_poll(&a);
    at_click_widget(&u,CP_START_ADVANCED);assert(!strcmp(explored,SH_START_FOLDER));
    menu_error=-EIO;at_click_widget(&u,CP_START_CLEAR);cp_menu_poll(&a);assert(strstr(saved,"recent=/Documents/note.txt\n"));
    menu_error=0;at_click_widget(&u,CP_START_CLEAR);assert(menu_request.operation==SH_EDIT_CLEAR);cp_menu_poll(&a);at_click_widget(&u,CP_APPLY);assert(!strstr(saved,"recent=") && !a.cfg.recent_count);
    puts("PASS G20 Control Panel: all four taskbar options, Programs Add wizard/arguments/folder/title, Remove/cancel, Advanced, Clear/error preserving history");
    cp_detach(&a);
}
static void start(void)
{
    select(CP_AREA, 0); /* 640 x 480 only has 16-bit */
    assert(a.depth_count == 1 && a.depths[0] == 16);
    at_click_widget(&u, CP_APPLY);
    assert(a.mode_state == CP_MODE_WAIT && requested == 0x111 && saves == 0 && a.previous_mode == 0x118);
    assert(!u.dialog.kind && du_get(&u, CP_APPLY)->disabled);
}
static void ack(void)
{ changed_mode(requested); cp_display_result(&a, 0); assert(a.mode_state == CP_MODE_CONFIRM && du_dialog_id(&u) == CP_CONFIRM); }
static void choose(int button)
{ struct du_rect b = du_dialog_button(&u, (unsigned)button); at_click(&u, b.x + b.w/2, b.y + b.h/2); }
static void check_layout(void)
{
    for (unsigned i = 0; i < u.count; i++) {
        const struct du_widget *p = &u.widgets[i];
        if (p->hidden || (p->kind == DU_TABS || p->kind == DU_GROUP)) continue;
        assert(p->box.x >= 8 && p->box.x + p->box.w <= CP_WIDTH - 8 && p->box.y + p->box.h <= CP_HEIGHT);
        for (unsigned j = i + 1; j < u.count; j++) {
            const struct du_widget *q = &u.widgets[j];
            if (q->hidden || (q->kind == DU_TABS || q->kind == DU_GROUP)) continue;
            assert(!(p->box.x < q->box.x + q->box.w && q->box.x < p->box.x + p->box.w && p->box.y < q->box.y + q->box.h && q->box.y < p->box.y + p->box.h));
        }
    }
}
static void advanced_tab(unsigned page)
{
    struct du_widget *tabs=&u.dialog.items[3];
    for(int x=tabs->box.x;x<tabs->box.x+tabs->box.w;x++)
        if(du_tabs_hit(tabs,x,tabs->box.y+8)==(int)page) {
            at_click(&u,x,tabs->box.y+8);assert(tabs->active==page);return;
        }
    assert(!"advanced tab");
}
static void refresh_transactions(const char *renders)
{
    init();rates_enabled=1;a.host.refresh_rates=rates;cp_open(&a,CP_DISPLAY);
    select(CP_DISPLAY_TABS_ID,CP_SCREEN_SETTINGS);assert(!cp_display_refresh(&a));
    at_click_widget(&u,4133);assert(du_dialog_id(&u)==4134);
    assert(!u.dialog.items[14].disabled && u.dialog.items[14].count==3);
    advanced_tab(2);u.dialog.focus=14;at_tap(&u,DU_KEY_DOWN);assert(u.dialog.items[14].value==1);
    du_invalidate(&u,u.dialog.box);
    du_render(&u);at_save(renders,"control-display-refresh",&u);
    assert(u.dialog.accept(&u,0,u.dialog.accept_ctx)==1);
    assert(a.mode_state==CP_MODE_WAIT && requested==0x118 && requested_rate==60004 && !saves);
    current_rate=requested_rate;cp_display_result(&a,0);assert(a.mode_state==CP_MODE_CONFIRM);
    choose(1);assert(a.mode_state==CP_MODE_REVERT && requested_rate==0 && !a.cfg.display_refresh);
    current_rate=0;cp_display_result(&a,0);assert(a.mode_state==CP_MODE_IDLE && !saves);
    a.cfg.display_refresh=75000;a.display_dirty=1;cp_display_sync(&a);at_click_widget(&u,CP_APPLY);
    assert(a.mode_state==CP_MODE_WAIT && requested_rate==75000);
    current_rate=75000;cp_display_result(&a,0);choose(0);
    assert(a.mode_state==CP_MODE_IDLE && saves==1 && strstr(saved,"display_refresh=75000\n"));
    a.cfg.display_refresh=60004;a.display_dirty=1;cp_display_sync(&a);at_click_widget(&u,CP_APPLY);
    cp_display_result(&a,-EOPNOTSUPP);assert(a.mode_state==CP_MODE_IDLE && a.cfg.display_refresh==75000);
    assert(cp_display_leave(&a) && a.mode_state==CP_MODE_IDLE && a.cfg.display_refresh==75000 && !a.display_session);
    cp_detach(&a);rates_enabled=0;
    puts("PASS refresh properties: real Advanced combo, same-mode preview/ack, Revert, Keep persistence and firmware refusal");
}
static void rounded_refresh_transactions(void)
{
    init();assert(cp_display_leave(&a));rates_enabled=1;current_rate=60013;current_request=60004;
    a.host.refresh_rates=rates;a.host.refresh_request=rate_request;cp_open(&a,CP_DISPLAY);
    select(CP_DISPLAY_TABS_ID,CP_SCREEN_SETTINGS);
    a.cfg.display_refresh=75000;a.display_dirty=1;cp_display_sync(&a);at_click_widget(&u,CP_APPLY);
    assert(a.mode_state==CP_MODE_WAIT && requested_rate==75000);
    current_rate=current_request=75000;cp_display_result(&a,0);choose(1);
    assert(a.mode_state==CP_MODE_REVERT && requested_rate==60004);
    current_rate=60013;current_request=60004;cp_display_result(&a,0);assert(a.mode_state==CP_MODE_IDLE && !saves);
    a.cfg.display_refresh=75000;a.display_dirty=1;cp_display_sync(&a);at_click_widget(&u,CP_APPLY);
    current_rate=current_request=75000;cp_display_result(&a,0);choose(0);
    assert(saves==1 && a.mode_state==CP_MODE_IDLE);
    assert(cp_display_leave(&a) && a.mode_state==CP_MODE_IDLE && a.cfg.display_refresh==75000);
    cp_detach(&a);rates_enabled=0;
    puts("PASS rounded refresh properties: Revert sends the validated EDID request while checking the normalized actual rate");
}
static void selected_refresh_transactions(void)
{
    init();rates_enabled=target_rates=1;a.host.refresh_rates=rates;
    cp_open(&a,CP_DISPLAY);select(CP_DISPLAY_TABS_ID,CP_SCREEN_SETTINGS);
    select(CP_AREA,1); /* 800x600, while 1024x768 remains active. */
    at_click_widget(&u,4133);assert(du_dialog_id(&u)==4134);
    assert(rate_query_mode==0x114 && a.rate_count==2 && a.rate_values[1]==59940);
    advanced_tab(2);u.dialog.focus=14;at_tap(&u,DU_KEY_DOWN);
    assert(u.dialog.accept(&u,0,u.dialog.accept_ctx)==1);
    assert(a.mode_state==CP_MODE_WAIT && requested==0x114 && requested_rate==59940);
    cp_display_result(&a,-EOPNOTSUPP);
    select(CP_AREA,1);at_click_widget(&u,4133);assert(du_dialog_id(&u)==4134);
    advanced_tab(2);u.dialog.focus=14;at_tap(&u,DU_KEY_DOWN);rates_error=1;
    unsigned stale_before=requests;uint32_t old_rate=a.cfg.display_refresh;
    assert(u.dialog.accept(&u,0,u.dialog.accept_ctx)==1);
    /* fx-nestdlg (bc904c246): the stale rate is a warning box owned by Advanced
     * (du_dialog_problem), which stays below with its state and comes back. */
    unsigned depth=du_dialog_depth(&u);
    assert(depth>=1 && u.dialog.kind==DU_DLG_MESSAGE && strstr(u.dialog.text,"no longer available"));
    at_tap(&u,DU_KEY_ENTER);assert(du_dialog_id(&u)==4134 && du_dialog_depth(&u)==depth-1);
    assert(requests==(int)stale_before && a.cfg.display_refresh==old_rate && a.mode_state==CP_MODE_IDLE);
    rates_error=0;du_dialog_close(&u);
    /* A rate retained from another resolution or colour depth is invalid. */
    a.cfg.display_refresh=60004;select(CP_AREA,1);assert(!a.cfg.display_refresh);
    select(CP_AREA,2);a.cfg.display_refresh=60004;
    select(CP_DEPTH,0);assert(rate_query_mode==0x117 && !a.cfg.display_refresh);
    /* Capability loss after selection must be caught before any request. */
    a.cfg.display_refresh=59940;a.display_dirty=1;rates_error=1;
    unsigned before=requests;at_click_widget(&u,CP_APPLY);
    assert(a.mode_state==CP_MODE_IDLE && requests==(int)before && !saves);
    assert(strstr(du_get(&u,3)->text,"refresh rate"));
    rates_error=0;query_invalidates_rates=1;at_click_widget(&u,CP_APPLY);
    assert(a.mode_state==CP_MODE_IDLE && requests==(int)before && !saves);
    assert(strstr(du_get(&u,3)->text,"refresh rate"));
    query_invalidates_rates=rates_error=0;cp_detach(&a);rates_enabled=0;
    puts("PASS selected refresh: target mode enumeration, resolution/depth revalidation and stale Apply refusal");
}
static void unchanged_refresh_store(void)
{
    /* An unchanged active mode/request pair needs no capability query:
     * a failed query must neither block storing the other display settings
     * nor drop the active rate when the active resolution is reselected. */
    init();rates_enabled=1;current_rate=60013;current_request=60004;
    a.host.refresh_rates=rates;a.host.refresh_request=rate_request;cp_open(&a,CP_DISPLAY);
    select(CP_DISPLAY_TABS_ID,CP_SCREEN_SETTINGS);assert(!cp_display_refresh(&a) && a.host.active_refresh_request==60004);
    a.cfg.display_refresh=60004;rates_error=1;
    select(CP_AREA,2);assert(cp_display_selected_mode(&a)==0x118 && a.cfg.display_refresh==60004);
    a.cfg.saver_seconds=600;a.display_dirty=1;cp_display_sync(&a);
    at_click_widget(&u,CP_APPLY);
    assert(a.mode_state==CP_MODE_IDLE && !requested && !requested_rate && saves==1);
    assert(strstr(saved,"display_refresh=60004\n"));
    rates_error=0;cp_detach(&a);rates_enabled=0;
    puts("PASS unchanged refresh: settings stored and active rate kept while the capability query fails");
}
int main(int argc, char **argv)
{
    taskbar_settings();
    assert(argc == 3);
    FILE *f = fopen(argv[2], "rb"); assert(f && fread(portrait, 4, 256 * 256, f) == 256 * 256); fclose(f);
    refresh_transactions(argv[1]);
    rounded_refresh_transactions();
    selected_refresh_transactions();
    unchanged_refresh_store();
    init(); cp_open(&a,CP_DISPLAY); select(CP_DISPLAY_TABS_ID,CP_SCREEN_SAVER);
    assert(du_get(&u,CP_SAVER_KIND) && du_get(&u,CP_SAVER_WAIT)); check_layout();
    assert(!strcmp(du_get(&u,CP_SAVER_KIND)->text,"(None)"));
    assert(du_get(&u,CP_SAVER_PASSWORD)->disabled && du_get(&u,CP_SAVER_CHANGE)->disabled);
    assert(du_get(&u,CP_SAVER_PREVIEW)->disabled);
    at_click_widget(&u,CP_SAVER_KIND); assert(u.popup_count==4 && !strcmp(u.popup[0].label,"(None)"));
    du_menu_close(&u);
    struct du_event choice={.type=DU_EV_ACTIVATE,.id=CP_SAVER_STARS}; u.event(&u,&choice,u.user);
    assert(a.cfg.saver_kind==2 && a.cfg.saver_enabled && a.display_dirty);
    du_set_text(du_get(&u,CP_SAVER_WAIT),"3");
    struct du_event wait={.type=DU_EV_CHANGE,.id=CP_SAVER_WAIT,.index=3};
    u.event(&u,&wait,u.user); assert(a.cfg.saver_seconds==180);
    at_click_widget(&u,CP_SAVER_UP); assert(a.cfg.saver_seconds==240);
    at_click_widget(&u,CP_SAVER_DOWN); assert(a.cfg.saver_seconds==180);
    at_tap(&u,DU_KEY_UP); assert(a.cfg.saver_seconds==240);
    at_tap(&u,DU_KEY_DOWN); assert(a.cfg.saver_seconds==180);
    du_set_text(du_get(&u,CP_SAVER_WAIT),"1441");u.event(&u,&wait,u.user);assert(a.cfg.saver_seconds==180);
    du_set_text(du_get(&u,CP_SAVER_WAIT),"bad");u.event(&u,&wait,u.user);assert(a.cfg.saver_seconds==180);
    du_set_text(du_get(&u,CP_SAVER_WAIT),"3");
    du_render(&u); at_save(argv[1],"control-screen-saver",&u);
    uint32_t *old=malloc(sizeof(pixels)); assert(old); memcpy(old,pixels,sizeof(pixels));
    du_tick(&u,u.now+100000000ull); du_render(&u); assert(memcmp(old,pixels,sizeof(pixels)));
    memcpy(old,pixels,sizeof(pixels)); u.dirty=1;du_render(&u);assert(!memcmp(old,pixels,sizeof(pixels)));free(old);
    at_click_widget(&u,CP_SAVER_POWER); static struct desk_packet power;
    assert(desk_parse(&wire,1,NULL,&power) && power.opcode==DESK_LAUNCH && !strcmp(power.title,"control") && !strcmp(power.argument,"--panel=power"));
    at_click_widget(&u,CP_SAVER_SETTINGS); assert(du_dialog_id(&u)==CP_SAVER_SETTINGS); du_dialog_close(&u);
    at_click_widget(&u,CP_SAVER_PREVIEW);
    static struct desk_packet preview; assert(desk_parse(&wire,1,NULL,&preview));
    assert(preview.request==DESK_SETTINGS_SAVER_PREVIEW && preview.values[0]==2);
    choice.id=CP_SAVER_NONE;u.event(&u,&choice,u.user);assert(!a.cfg.saver_enabled && a.cfg.saver_kind==2);
    choice.id=CP_SAVER_STARS;u.event(&u,&choice,u.user);assert(a.cfg.saver_enabled && a.cfg.saver_seconds==180);
    at_click_widget(&u,CP_APPLY);
    assert(strstr(saved,"saver_kind=2\n") && strstr(saved,"saver_seconds=180\n"));
    assert(cp_close(&a) && a.cfg.saver_kind==2 && a.cfg.saver_enabled);
    cp_detach(&a);
    init(); cp_open(&a,CP_POWER);
    wait.id=CP_MONITOR_WAIT; wait.index=5; u.event(&u,&wait,u.user); at_click_widget(&u,CP_APPLY);
    assert(strstr(saved,"monitor_seconds=300\n"));
    du_render(&u); at_save(argv[1],"control-monitor-power",&u); cp_detach(&a);
    puts("PASS G10 Control Panel: saver choice, enable, minutes, preview wire, Apply/Cancel rollback, Power monitor timeout");
    /* G23: real controls, all items, save/delete, effects and Advanced DPI. */
    init(); cp_open(&a,CP_DISPLAY);
    static const int display_pages[]={CP_BACKGROUND,CP_APPEARANCE,CP_SCREEN_SETTINGS,CP_SCREEN_SAVER,CP_EFFECTS,CP_THEMES,CP_WEB};
    for(unsigned i=0;i<sizeof(display_pages)/sizeof(*display_pages);i++) {
        int tab=display_pages[i];
        select(CP_DISPLAY_TABS_ID,tab); check_layout(); du_render(&u);
        assert(a.display_tab==tab);
        if(tab==CP_APPEARANCE) at_save(argv[1],"control-appearance",&u);
        if(tab==CP_EFFECTS) at_save(argv[1],"control-effects",&u);
        if(tab==CP_THEMES) at_save(argv[1],"control-desktop-themes",&u);
    }
    select(CP_DISPLAY_TABS_ID,CP_APPEARANCE); select(4100,0);
    assert(a.cfg.appearance_set && !strcmp(a.cfg.scheme,"Windows Standard"));
    for(int item=0;item<AP_ITEMS;item++) {
        select(4104,item); assert(a.appearance_item==item);
        struct du_event size={.type=DU_EV_CHANGE,.id=4108,.index=2}; u.event(&u,&size,u.user);
        assert(a.cfg.appearance.item[item].size==ap_size_min(item)+2);
    }
    {   /* fx-cpfunc: Bold and Italic are check boxes; the mark follows the font style bit. */
        struct du_widget *bold=du_get(&u,4111),*italic=du_get(&u,4112);
        assert(bold && italic && bold->kind==DU_CHECKBOX && italic->kind==DU_CHECKBOX && !strchr(bold->text,':'));
        unsigned style=a.cfg.appearance.item[a.appearance_item].style;
        at_click_widget(&u,4111); assert((a.cfg.appearance.item[a.appearance_item].style^style)==1u);
        assert(du_get(&u,4111)->value==!!(a.cfg.appearance.item[a.appearance_item].style&1u));
        at_click_widget(&u,4111); assert(a.cfg.appearance.item[a.appearance_item].style==style);
    }
    select(4104,AP_SCROLLBAR);
    struct du_widget *slider=du_get(&u,4108);
    /* A Win98 trackbar: grab the thumb at its centre (the thumb travels box.w-13 px from box.x+6). */
    assert(slider->kind==DU_TRACKBAR && slider->lo==0 && slider->hi==ap_size_max(AP_SCROLLBAR)-ap_size_min(AP_SCROLLBAR));
    int grab=slider->box.x+6+slider->value*(slider->box.w-13)/slider->hi;
    at_move(&u,grab,slider->box.y+slider->box.h/2);
    struct ciuki_input_event down={.type=CIUKI_INPUT_BUTTON,.code=1,.value=1}; du_input(&u,&down);
    unsigned old_size=a.cfg.appearance.item[AP_SCROLLBAR].size;
    at_move(&u,grab+30,slider->box.y+slider->box.h/2);
    assert(a.cfg.appearance.item[AP_SCROLLBAR].size>old_size && u.capture>=0 && u.widgets[u.capture].id==4108);
    down.value=0; du_input(&u,&down);
    struct du_event save_scheme={.type=DU_EV_DIALOG,.id=4120,.index=0,.text="My Appearance"};
    u.event(&u,&save_scheme,u.user);
    assert(!strcmp(a.cfg.schemes[0].name,"My Appearance"));
    at_click_widget(&u,4102); assert(!a.cfg.schemes[0].name[0]);
    /* Save As uses a modal response through its own ID. */
    select(CP_DISPLAY_TABS_ID,CP_EFFECTS);
    /* The first three boxes flip their own bit. The fourth, Windows 98's one "Animate windows, menus and lists"
     * box (KB187222: SPI_SETANIMATION and SPI_SETMENUANIMATION together), flips both the menu animation bit and the
     * (inverted) window animation bit, so each follows the check mark. */
    for(int i=0;i<3;i++) { unsigned old=a.cfg.appearance.effects; at_click_widget(&u,4113+i); assert((a.cfg.appearance.effects^old)==(1u<<i)); }
    for(int round=0;round<1;round++) {
        unsigned old=a.cfg.appearance.effects; int was=!!(old&AP_MENU_ANIMATION);
        assert(was==!(old&AP_NO_WINDOW_ANIMATION));
        at_click_widget(&u,4116);
        unsigned now=a.cfg.appearance.effects;
        assert((now^old)==(AP_MENU_ANIMATION|AP_NO_WINDOW_ANIMATION));
        assert(!!(now&AP_MENU_ANIMATION)==!was && !(now&AP_NO_WINDOW_ANIMATION)==!was);
        struct du_widget *box=du_get(&u,4116); assert(box && box->kind==DU_CHECKBOX && !!box->value==!was);
    }
    /* A program that set only one of the two (SPI) shows the box checked; a click makes both off (the state the
     * review renders below expect: every effect flipped once). */
    a.cfg.appearance.effects=(a.cfg.appearance.effects|AP_MENU_ANIMATION)|AP_NO_WINDOW_ANIMATION; select(CP_DISPLAY_TABS_ID,CP_EFFECTS);
    { struct du_widget *box=du_get(&u,4116); assert(box && box->value); }
    at_click_widget(&u,4116); assert(!(a.cfg.appearance.effects&AP_MENU_ANIMATION) && (a.cfg.appearance.effects&AP_NO_WINDOW_ANIMATION));
    /* Effects remain checkboxes; fx-cxdeskicons replaced the two old icon
     * combos with a selector and Windows' Change Icon dialog. */
    for(int i=0;i<4;i++) { struct du_widget *c=du_get(&u,4113+i); assert(c && c->kind==DU_CHECKBOX && c->value==!!(a.cfg.appearance.effects&(1u<<i)) && !strchr(c->text,'[')); }
    { struct du_widget *icons=du_get(&u,4395);
      assert(icons && icons->kind==DU_COMBO && icons->count==CFG_SYSTEM_ICONS);
      assert(!du_get(&u,4121) && !du_get(&u,4122));
      int was=a.cfg.document_icon;
      select_desktop_picture(CFG_ICON_DOCUMENTS,(unsigned)!was);
      select_desktop_picture(CFG_ICON_BIN,1);
      select_desktop_picture(CFG_ICON_BIN,0);
      select_desktop_picture(CFG_ICON_DOCUMENTS,(unsigned)was); }
    select(CP_DISPLAY_TABS_ID,CP_SCREEN_SETTINGS);
    at_click_widget(&u,4133); assert(du_dialog_id(&u)==4134);
    struct du_rect large_font=u.dialog.items[6].box;
    at_click(&u,large_font.x+10,large_font.y+10); assert(a.cfg.appearance.dpi==120 && du_dialog_id(&u)==4134);
    du_render(&u); at_save(argv[1],"control-advanced-fonts",&u);
    struct du_rect cancel_font=du_dialog_button(&u,1); at_click(&u,cancel_font.x+5,cancel_font.y+5);
    assert(!du_dialog_id(&u) && a.cfg.appearance.dpi==96);
    at_click_widget(&u,4133);
    large_font=u.dialog.items[6].box; at_click(&u,large_font.x+10,large_font.y+10);
    save_error=1; choose(2);
    /* fx-nestdlg: the failed store is an error box owned by Advanced; Advanced comes back with its state. */
    assert(u.dialog.kind==DU_DLG_MESSAGE && strstr(u.dialog.text,"could not be saved"));
    at_tap(&u,DU_KEY_ENTER); assert(du_dialog_id(&u)==4134 && a.cfg.appearance.dpi==120);
    save_error=0; choose(2); assert(du_dialog_id(&u)==4134 && a.cfg.appearance.dpi==120);
    choose(1); assert(!du_dialog_id(&u) && a.cfg.appearance.dpi==120);
    at_click_widget(&u,4133); choose(0); assert(!du_dialog_id(&u));
    at_click_widget(&u,4133);
    large_font=u.dialog.items[6].box;at_click(&u,large_font.x+10,large_font.y+10);
    assert(a.cfg.appearance.dpi==120);
    struct du_rect small_font=u.dialog.items[5].box;at_click(&u,small_font.x+10,small_font.y+10);
    assert(a.cfg.appearance.dpi==96);
    struct du_event custom={.type=DU_EV_CHANGE,.id=4119,.index=96};
    u.dialog.changed(&u,&custom,u.dialog.sheet_ctx);
    assert(a.cfg.appearance.dpi==144);choose(0);
    assert(cp_close(&a)); cp_detach(&a);
    puts("PASS G23 Control Panel: every Appearance item, Effects toggles, Advanced 96/120/custom DPI and tab geometry");
    init(); cp_open(&a,CP_HOME);
    struct du_event home={.type=DU_EV_SELECT,.id=CP_CATEGORY,.index=CP_CAT_APPEARANCE};u.event(&u,&home,u.user);
    struct du_event display={.type=DU_EV_OPEN,.id=101,.index=0};u.event(&u,&display,u.user);
    assert(a.page==CP_HOME && desk_parse(&wire,1,NULL,&power) && !strcmp(power.argument,"--panel=display"));
    assert(cp_applet_message(&wire,999,CP_MOUSE)==-EINVAL);cp_detach(&a);
    init(); check_layout();
    assert(a.area_count == 4 && !strcmp(a.area_items[2].text[0], "1024 x 768") && a.area == 2);
    assert(a.depth_count == 2 && a.depths[0] == 16 && a.depths[1] == 32 && a.depth == 1);
    struct du_widget *area = du_get(&u, CP_AREA);
    assert(area->kind==DU_TRACKBAR && area->lo==0 && area->hi==3 && area->value==2);
    assert(du_get(&u,CP_DEPTH)->kind==DU_COMBO);
    du_focus(&u, CP_AREA); at_tap(&u, DU_KEY_UP);
    assert(a.area == 1 && a.depth_count == 1 && a.depths[0] == 24);
    at_tap(&u, DU_KEY_DOWN); assert(a.area == 2);
    du_focus(&u, CP_DEPTH); at_tap(&u, DU_KEY_DOWN);
    assert(a.depths[a.depth] == 32 && du_get(&u, CP_APPLY)->disabled);
    select(CP_AREA, 1); assert(a.depth_count == 1 && a.depths[0] == 24);
    select(CP_AREA, 2); select(CP_DEPTH, 0); assert(!du_get(&u, CP_APPLY)->disabled);
    du_render(&u); at_save(argv[1], "control-display-modes", &u);
    start(); assert(desk_get32(wire.data + 12) == 0x111 && wire.length == 24);
    ack(); assert(strstr(u.dialog.text, "15 seconds"));
    du_render(&u); at_save(argv[1], "control-display-confirm", &u);
    du_tick(&u, u.now + 14000000000ull); assert(strstr(u.dialog.text, "1 second.") && a.mode_state == CP_MODE_CONFIRM);
    du_tick(&u, u.now + 1000000000ull); assert(a.mode_state == CP_MODE_REVERT && requested == 0x118 && saves == 0 && !u.dialog.kind);
    changed_mode(requested); cp_display_result(&a, 0); assert(a.mode_state == CP_MODE_IDLE && !strcmp(saved, "wallpaper=none\ndisplay_mode=280\nfuture_key=kept\nrecent=/Documents/note.txt\n"));
    cp_detach(&a);
    init(); start(); ack(); choose(0); assert(a.mode_state == CP_MODE_IDLE && saves == 1);
    assert(strstr(saved, "display_mode=273\n") && strstr(saved, "future_key=kept\n") && strstr(saved, "recent=/Documents/note.txt\n"));
    assert(desk_get32(wire.data + 8) == DESK_SETTINGS_RELOAD);
    static struct ciuki_settings cfg; cfg_defaults(&cfg); assert(!cfg_parse(&cfg, saved, saved_n) && cfg.display_mode == 0x111);
    assert(cfg_parse(&cfg, "display_mode=65536\n", 19) == 1 && cfg.display_mode == 0x111);
    cp_detach(&a);
    /* f1-67: the existing 1024x768 RGB565 alternative must be selectable,
     * previewed and persisted without changing resolution. */
    init(); select(CP_DEPTH, 0);
    assert(a.area_w[a.area] == 1024 && a.area_h[a.area] == 768 && a.depths[a.depth] == 16);
    at_click_widget(&u, CP_APPLY);
    assert(a.mode_state == CP_MODE_WAIT && requested == 0x117 && a.previous_mode == 0x118 && !saves);
    ack(); assert(info.width == 1024 && info.height == 768 && info.bpp == 16 && info.pitch == 2048);
    choose(0); assert(a.mode_state == CP_MODE_IDLE && saves == 1);
    cfg_defaults(&cfg); assert(!cfg_parse(&cfg, saved, saved_n) && cfg.display_mode == 0x117);
    assert(strstr(saved, "future_key=kept\n") && strstr(saved, "recent=/Documents/note.txt\n"));
    cp_detach(&a);
    init(); start(); ack(); choose(1); assert(a.mode_state == CP_MODE_REVERT && requested == 0x118 && !saves);
    changed_mode(requested); cp_display_result(&a, 0); cp_detach(&a);
    init(); start(); ack(); at_tap(&u, DU_KEY_ESC); assert(a.mode_state == CP_MODE_REVERT && !saves); cp_display_result(&a, -EIO); cp_detach(&a);
    init(); start(); cp_display_result(&a, -EBUSY);
    assert(a.mode_state == CP_MODE_WAIT && a.mode_retry && !saves && !u.dialog.kind);
    int retries=requests; du_tick(&u,u.now+1000000000ull);
    assert(requests==retries+1 && !a.mode_retry); ack(); choose(1);
    cp_display_result(&a,-EBUSY); assert(a.mode_state==CP_MODE_REVERT && a.mode_retry);
    du_tick(&u,u.now+1000000000ull); changed_mode(requested); cp_display_result(&a,0);
    assert(a.mode_state==CP_MODE_IDLE && !saves); cp_detach(&a);
    init(); start(); cp_display_result(&a,-EBUSY); du_tick(&u,u.now+16000000000ull);
    assert(a.mode_state==CP_MODE_REVERT); cp_display_result(&a,-EBUSY);
    du_tick(&u,u.now+16000000000ull); assert(a.mode_state==CP_MODE_IDLE); cp_detach(&a);
    init(); a.host.save_async=1; start(); ack(); choose(0);
    assert(a.mode_state==CP_MODE_SAVE); cp_settings_saved(&a,0); assert(a.mode_state==CP_MODE_IDLE); cp_detach(&a);
    init(); a.host.save_async=1; start(); ack(); choose(0); cp_settings_saved(&a,EIO);
    assert(a.mode_state==CP_MODE_REVERT && requested==0x118); cp_detach(&a);
    init(); start(); ack(); save_error = 1; choose(0); assert(a.mode_state == CP_MODE_REVERT && !saves && requested == 0x118); changed_mode(requested); cp_display_result(&a, 0); cp_detach(&a);
    init(); start(); du_tick(&u, u.now + 15000000000ull); assert(a.mode_state == CP_MODE_REVERT && requested == 0x118); du_tick(&u, u.now + 15000000000ull); assert(a.mode_state == CP_MODE_IDLE && !saves); cp_detach(&a);
    init(); queue_error = 1; select(CP_AREA, 0); at_click_widget(&u, CP_APPLY); assert(a.mode_state == CP_MODE_IDLE && !requests && !saves); cp_detach(&a);
    init(); queue_error=1; select(CP_AREA,0); at_click_widget(&u,CP_OK);
    assert(!a.quit && !a.display_accept && a.mode_state==CP_MODE_IDLE); cp_detach(&a);
    init(); start(); ack(); cp_open(&a, CP_SOUNDS);
    assert(a.page == CP_DISPLAY && a.navigation_pending && a.mode_state == CP_MODE_REVERT && requested == 0x118 && !saves);
    changed_mode(requested); cp_display_result(&a, 0); cp_tick(&a); assert(a.page==CP_SOUNDS);
    cp_open(&a, CP_DISPLAY); assert(a.mode_state == CP_MODE_IDLE && !u.dialog.kind); cp_detach(&a);
    init(); start(); ack(); cp_detach(&a); assert(a.mode_state == CP_MODE_REVERT && requested == 0x118 && !saves);
    init(); start(); ack(); du_tick(&u, u.now + 16000000000ull); assert(a.mode_state == CP_MODE_REVERT && !saves); changed_mode(requested); cp_display_result(&a, 0); cp_detach(&a);
    init(); start(); /* changed query despite successful acknowledgement must revert */
    cp_display_result(&a, 0); assert(a.mode_state == CP_MODE_REVERT && !saves); cp_display_result(&a, 0); cp_detach(&a);
    init(); info.modes[0].current = 0; cp_display_refresh(&a); assert(du_get(&u, CP_APPLY)->disabled); cp_detach(&a);
    init(); info.mode_count = CIUKI_DISPLAY_MAX_MODES+1; cp_display_refresh(&a); assert(!a.display_ok && !a.area_count && du_get(&u, CP_APPLY)->disabled); cp_detach(&a);
    init(); info.mode_count = 0; cp_display_refresh(&a); assert(!a.area_count && du_get(&u, CP_APPLY)->disabled); cp_detach(&a);
    init(); info.version = 99; cp_display_refresh(&a); assert(!a.display_ok); cp_detach(&a);
    init(); info.size = 48; cp_display_refresh(&a); assert(!a.display_ok); cp_detach(&a);
    init(); query_error = 1; cp_display_refresh(&a); assert(!a.display_ok && du_get(&u, CP_APPLY)->disabled); cp_detach(&a);
    init(); info.mode_count = CIUKI_DISPLAY_MAX_MODES; /* maximum table: remaining entries have zero IDs */
    cp_display_refresh(&a); assert(a.area_count == 4); cp_detach(&a);
    init(); cp_open(&a, CP_ADAPTER); check_layout(); assert(!du_get(&u, CP_REFRESH)->hidden && du_get(&u, CP_AREA));
    assert(strstr(a.adapter_lines[0], "1024 x 768") && strstr(a.adapter_lines[1], "4096") && strstr(a.adapter_lines[2], "2.00") && strstr(a.adapter_lines[2], "16.0 MB"));
    assert(strstr(a.adapter_lines[4], "SuperSavage") && strstr(a.adapter_lines[9], "not detected"));
    du_render(&u); at_save(argv[1], "control-settings-adapter", &u);
    info.pci_vendor = 0x1002; info.pci_device = 0x4c52; at_click_widget(&u, CP_REFRESH); assert(strstr(a.adapter_lines[4], "ATI Rage Mobility"));
    cp_open(&a, CP_SYSTEM); assert(strstr(du_get(&u, CP_SUMMARY)->text, "32-bit")); du_render(&u); at_save(argv[1], "control-system-display", &u);
    int system_tabs = -1;
    for (unsigned i = 0; i < u.count; i++) if (u.widgets[i].kind == DU_TABS) system_tabs = u.widgets[i].id;
    assert(system_tabs >= 0); select(system_tabs, 1); assert(!du_get(&u, CP_SUMMARY));
    select(system_tabs, 0); assert(strstr(du_get(&u, CP_SUMMARY)->text, "32-bit"));
    char name[64];
    assert(hwid_calls && !strcmp(cp_adapter_name(0x5333,0x8c2e,name,sizeof(name)),"Unknown adapter (5333:8c2e)"));
    assert(!strcmp(cp_adapter_name(0xdead, 0xbeef, name, sizeof(name)), "Unknown adapter (dead:beef)"));
    info.pci_vendor = 0xdead; info.pci_device = 0xbeef; cp_open(&a, CP_ADAPTER); du_render(&u); at_save(argv[1], "control-adapter-unknown", &u);
    query_error = 1; at_click_widget(&u, CP_REFRESH); du_render(&u);
    {   /* The monitor preview changes aspect with the display information: the
         * partial render must already show what a full repaint shows. */
        static uint32_t partial[CP_WIDTH * CP_HEIGHT]; memcpy(partial, pixels, sizeof(partial));
        u.dirty = 1; du_render(&u); assert(!memcmp(partial, pixels, sizeof(partial)));
    }
    at_save(argv[1], "control-adapter-unavailable", &u); cp_detach(&a);
    /* Confirmed Apply is the Cancel boundary, including several mode changes. */
    init(); start(); ack(); choose(0); assert(info.width==640 && !a.display_preview);
    select(CP_AREA,1); at_click_widget(&u,CP_APPLY); ack(); choose(0); assert(info.width==800);
    assert(cp_close(&a) && a.mode_state==CP_MODE_IDLE && a.quit && info.width==800);
    cp_detach(&a);
    init(); start(); ack(); choose(0); queue_error=1;
    assert(cp_close(&a) && a.quit && !a.display_session && !a.display_preview);
    cp_detach(&a);
    /* Closing during an admitted Apply waits for its durable completion. */
    init(); a.host.save_async=1; start(); ack(); choose(0);
    uint16_t preview_mode=requested;
    assert(!cp_close(&a) && a.display_write && a.close_pending && requested==preview_mode);
    cp_settings_saved(&a,0); cp_tick(&a);
    assert(a.mode_state==CP_MODE_IDLE && requested==preview_mode && a.quit && info.width==640);
    cp_detach(&a);
    static struct desk_packet p;
    cp_settings_message(&wire, 42, DESK_SETTINGS_DISPLAY, 0x118, 0); assert(desk_parse(&wire, 1, NULL, &p));
    assert(!desk_parse(&wire, 0, NULL, &p)); desk_put32(wire.data + 16, 75000);assert(desk_parse(&wire,1,NULL,&p) && p.values[1]==75000);
    desk_put32(wire.data + 16, 300001); assert(!desk_parse(&wire, 1, NULL, &p));
    cp_settings_message(&wire, 42, DESK_SETTINGS_DISPLAY, 0x118, 0); wire.data[0] = DESK_VERSION; assert(!desk_parse(&wire, 1, NULL, &p));
    cp_settings_message(&wire, 42, DESK_SETTINGS_DISPLAY, 0x118, 0); wire.length = 20; assert(!desk_parse(&wire, 1, NULL, &p));
    cp_settings_message(&wire, 42, DESK_SETTINGS_DISPLAY, 65536, 0); assert(!desk_parse(&wire, 1, NULL, &p));
    cp_settings_message(&wire, 42, DESK_SETTINGS_DISPLAY, 0, 0); assert(desk_parse(&wire, 1, NULL, &p) && !p.values[0]); /* main delegates id validation to the kernel */
    cp_settings_message(&wire, 42, DESK_SETTINGS_MASTER, 70, 1); assert(desk_parse(&wire, 1, NULL, &p) && p.values[0] == 70 && p.values[1] == 70 && p.values[2] == 1);
    cp_settings_message(&wire, 43, DESK_SETTINGS_SOUND_RELOAD, 0, 0);
    assert(desk_parse(&wire, 1, NULL, &p) && p.request == DESK_SETTINGS_SOUND_RELOAD && !p.values[0]);
    desk_put32(wire.data + 12, 1); assert(!desk_parse(&wire, 1, NULL, &p));
    cp_settings_message(&wire, 44, DESK_SETTINGS_SOUND_TEST, SOUND_ERROR, 0);
    assert(desk_parse(&wire, 1, NULL, &p) && p.request == DESK_SETTINGS_SOUND_TEST && p.values[0] == SOUND_ERROR);
    cp_settings_message(&wire, 44, DESK_SETTINGS_SOUND_TEST, SOUND_EVENTS, 0); assert(!desk_parse(&wire, 1, NULL, &p));
    cp_settings_message(&wire, 45, DESK_SETTINGS_AUDIO_TEST, 0, 0);
    assert(desk_parse(&wire, 1, NULL, &p) && p.request == DESK_SETTINGS_AUDIO_TEST && !p.values[0]);
    desk_put32(wire.data + 20, 1); assert(!desk_parse(&wire, 1, NULL, &p));
    cp_settings_message(&wire,46,DESK_SETTINGS_OPEN_POWER,0,0);
    assert(desk_parse(&wire,1,NULL,&p) && p.request==DESK_SETTINGS_OPEN_POWER);
    desk_put32(wire.data+12,1);assert(!desk_parse(&wire,1,NULL,&p));
    cp_settings_message(&wire,47,DESK_SETTINGS_RESTART,0,0);   /* fx-ndis round 33: System Settings Change, Yes */
    assert(desk_parse(&wire,1,NULL,&p) && p.request==DESK_SETTINGS_RESTART);
    desk_put32(wire.data+12,1);assert(!desk_parse(&wire,1,NULL,&p));
    init(); cp_open(&a,CP_DISPLAY); select(CP_DISPLAY_TABS_ID,CP_BACKGROUND);
    struct du_widget *wall=NULL,*red=NULL;
    for (unsigned i=0;i<u.count;i++) {
        struct du_widget *w=&u.widgets[i];
        if (w->kind==DU_LISTVIEW && w->box.x==248 && w->box.y==64) wall=w;
        if (w->kind==DU_TRACKBAR && w->box.x==292 && w->box.y==256) red=w;
    }
    /* fx-cpia3 (3fd690550): the Picture list holds pictures only (None, Ciuki, six built-ins
     * here); a pattern is chosen in the Pattern control, enabled with no picture or Center. */
    assert(wall && wall->count==8 && red && red->hi==255 && du_get(&u,CP_WALL_PATTERN) && !du_get(&u,CP_WALL_PATTERN)->disabled);
    select(CP_WALL_PATTERN,1); assert(!strcmp(a.cfg.wallpaper,"none") && a.cfg.wallpaper_pattern==1 && a.display_dirty);
    struct du_event colour={.type=DU_EV_CHANGE,.id=red->id,.index=18}; u.event(&u,&colour,u.user);
    assert(a.cfg.desktop_color==0x125564u && a.display_dirty);
    at_click_widget(&u,CP_APPLY);
    assert(strstr(saved,"wallpaper=none\n") && strstr(saved,"wallpaper_pattern=bricks\n") && strstr(saved,"desktop_color=125564\n"));
    cp_detach(&a);
    init();a.host.monitor=native_monitor;
    info.modes[info.mode_count++]=(struct ciuki_display_mode){0x105,1024,768,8,1024,1,0};
    info.modes[info.mode_count++]=(struct ciuki_display_mode){0x11c,1024,768,24,3072,1,0};
    assert(!cp_display_refresh(&a) && a.depth_count==4);
    assert(strstr(a.area_labels[a.area],"(native)") && strstr(a.monitor_line,"1024 x 768"));
    for (unsigned i=0;i<40;i++) info.modes[i]=(struct ciuki_display_mode){0x100+i,640+8*i,480,32,(640+8*i)*4,1,0};
    info.mode_count=40;
    assert(!cp_display_refresh(&a) && a.area_count==40);
    cp_detach(&a);
    puts("PASS fx-edid Control Panel: native panel label, 8/16/24/32-bit formats, more than 32 resolutions");
    puts("PASS Control Panel wire coexistence: display, sound reload/preview, hardware test, reserved fields");
    puts("PASS control display modes: ABI, synthetic mode lists, filtering, layout, Apply/ack/Keep/Revert/Esc, monotonic timeout, save/queue/query failures, close rollback, settings merge, wire validation, adapter lookup/render/refresh, System summary");
    return 0;
}
