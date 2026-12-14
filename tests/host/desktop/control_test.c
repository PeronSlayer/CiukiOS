/* The Control Panel's Display page on the host: the five wallpaper Position
 * buttons (Center, Tile, Stretch, Fit, Fill), their layout beside the other
 * Display widgets, the desktop.cfg mode they save, and the preview of the
 * chosen mode (desk_wallpaper_render). Never guest evidence.
 *   control_test PORTRAIT.xrgb WALLPAPER_DIR [RENDER_DIR]
 * WALLPAPER_DIR holds Ciuk1..3.png (assets/wallpapers/ciuki), listed as
 * /system/wallpapers like the image installs them.
 * SPDX-License-Identifier: MIT */
#include "present_stub.h"
#include "control.h"
#include "acc_test.h"
#include "display_fixture.h"
#include "../../../apps/libdeskui/internal.h"
#include <errno.h>

static int autoplay_count=2, autoplay_error;
static int autoplay_list(void *ctx,struct ap_preference *out,unsigned cap)
{
    (void)ctx; assert(cap>=2); if (autoplay_error) return -1;
    out[0]=(struct ap_preference){.id="fat-12345678-100",.label="Music stick",.action=AP_MUSIC};
    out[1]=(struct ap_preference){.id="iso-1234567890123456",.label="Games CD",.action=AP_NOTHING};
    return autoplay_count;
}
static int autoplay_forget(void *ctx,const char *id)
{ (void)ctx; assert(!strcmp(id,"iso-1234567890123456")); autoplay_count--; return 0; }
static char saved[CFG_TEXT_MAX]; static size_t saved_n; static unsigned saves, applies, decodes; static const char *folder;
static int save_error, load_error;
static int load(void *c, char *t, size_t s, size_t *n) {
    (void)c;
    if (load_error) { memcpy(t,"theme=bad\n",10); *n=10; errno=load_error; return -1; }
    if (!saved_n || saved_n > s) { errno=saved_n ? EFBIG : ENOENT; return -1; }
    memcpy(t,saved,saved_n); *n=saved_n; return 0;
}
static int save(void *c, const char *t, size_t n) { (void)c; if (save_error || n >= sizeof(saved)) return -1; memcpy(saved, t, n); saved[n] = 0; saved_n = n; saves++; return 0; }
static int apply(void *c, unsigned r, int v, int m) { (void)c; (void)v; (void)m; assert(r == DESK_SETTINGS_RELOAD); applies++; return 0; }
static int mixer_volume=70;
static int mixer(void *c, int *v, int *m) { (void)c; *v = mixer_volume; *m = 0; return 0; }
static unsigned master_applies;
static int master_apply(void *c,unsigned request,int volume,int muted)
{ (void)c;if(request==DESK_SETTINGS_RELOAD) return 0;assert(request==DESK_SETTINGS_MASTER && volume==20 && muted==1);master_applies++;return 0; }
static uint64_t now(void *c) { (void)c; return 1791763200ull + 20 * 3600 + 46 * 60 + 12; }
static int display(void *c, struct ciuki_display_info *d) { (void)c; display_fixture(d); return 0; }
static int wallpapers(void *c, char names[][CFG_PATH_MAX], unsigned capacity)
{
    (void)c; assert(capacity >= 3);
    for (int k = 0; k < 3; k++) snprintf(names[k], CFG_PATH_MAX, "%s/Ciuk%d.png", CFG_WALLPAPER_DIR, k + 1);
    return 3;
}
static int decode(void *c, const char *path, struct desk_image *out)
{
    (void)c;
    assert(!strncmp(path, CFG_WALLPAPER_DIR "/", sizeof(CFG_WALLPAPER_DIR)));
    char host[1024]; snprintf(host, sizeof(host), "%s/%s", folder, path + sizeof(CFG_WALLPAPER_DIR));
    FILE *f = fopen(host, "rb"); assert(f && !fseek(f, 0, SEEK_END));
    long size = ftell(f); assert(size > 0 && !fseek(f, 0, SEEK_SET));
    uint8_t *data = malloc((size_t)size); assert(data && fread(data, 1, (size_t)size, f) == (size_t)size); fclose(f);
    int r = desk_image_decode(data, (size_t)size, out);
    free(data); decodes++;
    return r;
}

static uint32_t portrait[256 * 256], pixels[CP_WIDTH * CP_HEIGHT];
static struct cp_internet_options internet_saved;
static unsigned internet_saves,internet_programs_opened,internet_cleared;
static int internet_programs_open(void *ctx) { (void)ctx;internet_programs_opened++;return 0; }
static int internet_clear(void *ctx) { (void)ctx;internet_cleared++;return 0; }
static int internet_read(void *ctx,struct cp_internet_options *o)
{ (void)ctx;internet_defaults(o);return 0; }
static int internet_write(void *ctx,const struct cp_internet_options *o)
{ (void)ctx;assert(internet_valid(o));internet_saved=*o;internet_saves++;return 0; }
static struct cp_app a; static struct du_ui u;
/* These legacy field/geometry cases explicitly Apply after each edit. The
 * transaction fixture separately verifies pending edits and Cancel. */
static void apply_preferences(void)
{
    struct du_widget *w=du_get(&u,CP_APPLY);
    if((a.preferences || (a.page==CP_DISPLAY && a.display_dirty)) && w && !w->disabled && !u.dialog.kind) {
        struct du_event e={.type=DU_EV_ACTIVATE,.id=CP_APPLY}; u.event(&u,&e,u.user);
    }
}
static void setting_event(const struct du_event *e) { u.event(&u,e,u.user); if(a.preferences) apply_preferences(); }
/* upd13b: Internet Options pages 1720..1726 are tabs of the strip (id 1769), selected as the strip reports them. */
static void setting_click(int id)
{
    if(id>=1720 && id<=1726 && !du_get(&u,id) && du_get(&u,1769)) du_post(&u,DU_EV_SELECT,1769,id-1720);
    else at_click_widget(&u,id);
    if(a.preferences || id==CP_SAVER_PASSWORD) apply_preferences();
}
static const char *const labels[5] = {"Center", "Tile", "Stretch", "Fit", "Fill"};
static const int modes[5] = {CFG_WALL_CENTER, CFG_WALL_TILE, CFG_WALL_STRETCH, CFG_WALL_FIT, CFG_WALL_FILL};

static void attach(int page)
{
    memset(&a, 0, sizeof(a));
    a.host = (struct cp_host){.load = load, .save = save, .wallpapers = wallpapers, .decode = decode, .mixer = mixer,
                              .apply = apply, .now = now, .display = display, .portrait = portrait, .screen_w = 1024, .screen_h = 768,
                              .version = "0.9.0-prealpha", .build = "host-preview", .machine = "i686",
                              .mem_total_k = 511u * 1024, .mem_free_k = 480u * 1024, .processes = 6};
    du_init(&u, pixels, CP_WIDTH, CP_HEIGHT);
    u.focused_window = 1;
    assert(!cp_attach(&a, &u, page));
}
static void creation_keyboard(void)
{
    attach(CP_DISPLAY);
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LCTRL,.value=1};
    du_input(&u,&e);
    for (unsigned k=0;k<2;k++) {
        at_tap(&u,DU_KEY_TAB);
        assert(a.display_tab==(int)k+1);
        assert(u.keys[DU_KEY_LCTRL] && (u.modifiers&DU_CTRL));
    }
    e.value=0; du_input(&u,&e);
    assert(!u.modifiers && !u.keys[DU_KEY_LCTRL]);
    du_window_focus(&u,0); assert(!u.modifiers);
    cp_detach(&a);
    puts("PASS fx-inputlat Control Panel: held Ctrl survives consecutive page rebuilds, focus loss releases");
}
static struct du_widget *find(enum du_kind kind, const char *text)
{
    struct du_widget *found = NULL;
    for (unsigned i = 0; i < u.count; i++)
        if (u.widgets[i].kind == kind && !strcmp(u.widgets[i].text, text)) { assert(!found); found = &u.widgets[i]; }
    return found;
}
static int overlap(struct du_rect p, struct du_rect q)
{ return p.x < q.x + q.w && q.x < p.x + p.w && p.y < q.y + q.h && q.y < p.y + p.h; }
static int inside(struct du_rect p, struct du_rect outer)
{ return p.x >= outer.x && p.y >= outer.y && p.x + p.w <= outer.x + outer.w && p.y + p.h <= outer.y + outer.h; }
/* Exactly the button of the given mode is marked as the current one. */
static void check_marked(int mode)
{
    for (int k = 0; k < 5; k++) assert(find(DU_BUTTON, labels[k])->def == (modes[k] == mode));
}
/* The preview of an image wallpaper is decoded after the first paint (timer): render, tick, render. */
static void render_settled(struct du_ui *u) { du_render(u); du_tick(u, u->now + 1000000000ull); du_render(u); }
/* An image wallpaper is rendered straight at preview size (bars 32*144/768 =
 * 6 px, decoded image cached in the app); any other spec is the full 1024x768
 * render of the chosen mode scaled to 192x144. */
static void check_preview(void)
{
    assert(a.preview_valid);
    static uint32_t full[1024 * 768], expected[192 * 144];
    struct desk_image image;
    assert(!decode(NULL, a.cfg.wallpaper, &image));
    uint32_t colour = desk_theme_named(a.cfg.theme)->desktop;
    if (a.cfg.wallpaper[0] == '/') {
        assert(!desk_wallpaper_render(expected, 192, 144, 6, 6, a.cfg.wallpaper, a.cfg.wallpaper_mode, colour, &image, portrait));
        assert(a.image.pixels && !strcmp(a.image_path, a.cfg.wallpaper));
    } else {
        assert(!desk_wallpaper_render(full, 1024, 768, 32, 32, a.cfg.wallpaper, a.cfg.wallpaper_mode, colour, &image, portrait));
        for (size_t i = 0; i < 1024 * 768; i++) full[i] |= 0xff000000u;
        struct desk_image src = {full, 1024, 768};
        desk_image_scale(&src, expected, 192, 144, CFG_WALL_STRETCH, colour);
    }
    desk_image_free(&image);
    assert(!memcmp(expected, a.preview, sizeof(expected)));
}
/* Preview column 0 at mid-height: Fit leaves desktop-colour bands beside a
 * 4:3 scene in the 1024x704 work area, Fill covers it. */
static int preview_band(void) { return a.preview[72 * 192] == desk_theme_named(a.cfg.theme)->desktop; }

static unsigned program_removes,program_changes,program_installs,program_overflow;
static int installed_programs(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    (void)ctx;assert(cap>=2);
    memset(out,0,2*sizeof(*out));strcpy(out[0].name,"DOOM (shareware)");out[0].kind=DESK_PROGRAM_GAME;out[0].game=2;
    strcpy(out[0].version,"1.9");strcpy(out[0].publisher,"id Software");out[0].disk_bytes=8192;out[0].inventory_more=program_overflow;
    strcpy(out[1].name,"Desktop");out[1].no_remove=1;out[1].system_component=1;return 2;
}
static unsigned page_first,page_next,page_variant;
static int page_programs(void *ctx,int next){(void)ctx;if(next)page_next++;else page_first++;return 0;}
static int reordered_programs(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    int n=installed_programs(ctx,out,cap);strcpy(out[0].key,"game/2");strcpy(out[1].key,"native/desktop");
    if(page_variant==2)return 1;
    if(page_variant){struct desk_uninstall_entry r=out[0];out[0]=out[1];out[1]=r;}out[0].inventory_more=program_overflow;out[1].inventory_more=0;return n;
}
static int remove_program(void *ctx,const struct desk_uninstall_entry *r)
{(void)ctx;assert(r->game==2);program_removes++;return 0;}
static int install_program(void *ctx,const char *path)
{(void)ctx;assert(!strcmp(path,"/mnt/d/SETUP.EXE"));program_installs++;return 0;}
static void programs_changed(void *ctx){(void)ctx;program_changes++;}
static int standard_user(void *ctx) { (void)ctx; return 0; }   /* sec-user-04 */
/* fx-accuninst: a Standard user's own (HKCU) and an all-users (HKLM)
 * Win32 entry, and the selection record. */
static unsigned win32_removes; static char selection_log[256];
static int win32_programs(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    (void)ctx;assert(cap>=2);memset(out,0,2*sizeof(*out));
    strcpy(out[0].name,"Machine App");strcpy(out[0].key,"MachineApp");strcpy(out[0].command,"C:\\Program Files\\App\\remove.exe");
    strcpy(out[1].name,"Own App");strcpy(out[1].key,"HKCU/OwnApp");strcpy(out[1].command,"C:\\Own\\remove.exe");
    out[0].kind=out[1].kind=DESK_PROGRAM_WIN32;return 2;
}
static int remove_win32(void *ctx,const struct desk_uninstall_entry *r)
{(void)ctx;assert(!strcmp(r->key,"HKCU/OwnApp"));win32_removes++;return 0;}
static void selection(void *ctx,const char *line){(void)ctx;snprintf(selection_log,sizeof(selection_log),"%s",line);}
/* fx-accuninst G9: the host runs the removal on a worker. */
static int remove_async(void *ctx,const struct desk_uninstall_entry *r){(void)ctx;(void)r;program_removes++;return -EINPROGRESS;}
static int dos_busy_state(void *ctx){(void)ctx;return -EBUSY;}
static int setup_is_admin=1, setup_cd_present, setup_ready, setup_calls, setup_present=2;
static struct cp_setup_result setup_reply;
static int setup_test_admin(void *ctx) { (void)ctx; return setup_is_admin; }
static int setup_test_begin(void *ctx,int action,const char *id)
{
    (void)ctx; assert(action<0 || action==2 || !strcmp(id,"games-native")); setup_calls++;
    setup_reply=(struct cp_setup_result){.count=1,.action=action};
    if (action>=0 && !setup_is_admin) setup_reply.error=-EPERM;
    else if (action==1 && !setup_cd_present) setup_reply.error=CP_COMPONENT_NO_CD;
    else if (action>=0 && action!=2) setup_present=action ? 2 : 0;
    setup_reply.rows[0]=(struct cp_component){.id="games-native",.title="Games",.description="Two installed games.",.bytes=8192,.files=2,.present=(unsigned)setup_present};
    return 0;
}
static int setup_test_poll(void *ctx,struct cp_setup_result *out)
{ (void)ctx; if (!setup_ready) { out->progress=40; return 0; } *out=setup_reply; return 1; }
static void setup_select_tab(unsigned index)
{ struct du_event e={.id=CP_SETUP_TABS,.type=DU_EV_SELECT,.index=(int)index}; setting_event(&e); }
static void setup_page(void)
{
    attach(CP_HOME); a.host.self_admin=setup_test_admin; a.host.setup_begin=setup_test_begin; a.host.setup_poll=setup_test_poll;
    cp_open(&a,CP_UNINSTALL); assert(du_get(&u,CP_SETUP_TABS)->count==3);
    setup_select_tab(1); assert(a.setup_busy); cp_jobs_poll(&a);
    assert(du_get(&u,CP_SETUP_PROGRESS)->value==40);
    setup_ready=1; cp_jobs_poll(&a); assert(!a.setup_busy && a.setup.count==1 && du_get(&u,CP_SETUP_CHECK)->value);
    assert(strstr(du_get(&u,8450)->text,"8 KB"));
    setting_click(CP_SETUP_DETAILS); assert(strstr(u.dialog.text,"2 of 2 files") && strstr(u.dialog.text,"Two installed games")); du_dialog_close(&u);
    setting_click(CP_SETUP_CHECK); setting_click(CP_SETUP_APPLY); assert(a.setup_busy); cp_jobs_poll(&a);
    assert(!a.setup_busy && !a.setup.rows[0].present);
    setting_click(CP_SETUP_CHECK); setting_click(CP_SETUP_APPLY); cp_jobs_poll(&a);
    assert(du_dialog_id(&u)==CP_SETUP_CD && strstr(u.dialog.text,"Insert the CiukiOS Setup CD"));
    struct du_event cancel={.type=DU_EV_DIALOG,.id=CP_SETUP_CD,.index=1}; du_dialog_close(&u); setting_event(&cancel);
    assert(!a.setup_busy && !a.setup_todo && strstr(du_get(&u,3)->text,"canceled"));
    setting_click(CP_SETUP_APPLY); cp_jobs_poll(&a); assert(du_dialog_id(&u)==CP_SETUP_CD);
    setup_cd_present=1;
    struct du_event retry={.type=DU_EV_DIALOG,.id=CP_SETUP_CD,.index=0}; du_dialog_close(&u); setting_event(&retry); cp_jobs_poll(&a);
    assert(!a.setup_busy && a.setup.rows[0].present==2 && !a.setup_todo);
    /* Refreshed retry intent survives an applet restart even for a partial
     * group; Apply uses its retained direction and schedules pending work. */
    setting_click(CP_SETUP_REFRESH);
    setup_reply.rows[0].present=1; setup_reply.rows[0].pending=1; setup_reply.rows[0].retry_action=1;
    cp_jobs_poll(&a); assert(!a.setup_wanted && !du_get(&u,CP_SETUP_CHECK)->value);
    int retry_calls=setup_calls;
    setting_click(CP_SETUP_APPLY); cp_jobs_poll(&a);
    assert(setup_calls==retry_calls+1 && !a.setup.rows[0].present);
    setting_click(CP_SETUP_REFRESH);
    setup_reply.rows[0].present=0; setup_reply.rows[0].pending=1; setup_reply.rows[0].retry_action=2;
    cp_jobs_poll(&a); assert(a.setup_wanted==1 && du_get(&u,CP_SETUP_CHECK)->value);
    setting_click(CP_SETUP_APPLY); cp_jobs_poll(&a); assert(a.setup.rows[0].present==2);
    /* Warning and transitive dependency confirmations are real UI events. */
    a.setup.count=3;
    a.setup.rows[0]=(struct cp_component){.id="dos",.title="DOS application support",.warning="DOS applications will be unavailable. Remove DOS application support?",.files=1,.present=1};
    a.setup.rows[1]=(struct cp_component){.id="windows",.title="Windows application support",.files=1,.present=1};
    a.setup.rows[2]=(struct cp_component){.id="q3a-demo",.title="Quake III Arena demo installer",.requires=2,.files=1,.present=1};
    a.setup_wanted=7; setup_select_tab(1);
    setting_click(CP_SETUP_CHECK); assert(du_dialog_id(&u)==CP_SETUP_CONFIRM && strstr(u.dialog.text,"DOS applications will be unavailable"));
    assert(a.setup_wanted==7);
    struct du_event confirm={.type=DU_EV_DIALOG,.id=CP_SETUP_CONFIRM,.index=1};
    du_dialog_close(&u); setting_event(&confirm); assert(a.setup_wanted==7 && du_get(&u,CP_SETUP_CHECK)->value);
    setting_click(CP_SETUP_CHECK); confirm.index=0; du_dialog_close(&u); setting_event(&confirm); assert(a.setup_wanted==6);
    setting_click(CP_SETUP_CHECK+1); assert(du_dialog_id(&u)==CP_SETUP_CONFIRM && strstr(u.dialog.text,"Quake III Arena demo installer"));
    assert(a.setup_wanted==6); du_dialog_close(&u); setting_event(&confirm); assert(!a.setup_wanted);
    setting_click(CP_SETUP_CHECK+2); assert(du_dialog_id(&u)==CP_SETUP_CONFIRM && strstr(u.dialog.text,"Windows application support"));
    du_dialog_close(&u); setting_event(&confirm); assert(a.setup_wanted==6);
    setup_select_tab(2); assert(!du_get(&u,CP_SETUP_CREATE)->disabled);
    int calls=setup_calls;
    setting_click(CP_SETUP_CREATE);assert(du_dialog_id(&u)==CP_SETUP_CREATE);
    struct du_event disk={.id=CP_SETUP_CREATE,.type=DU_EV_DIALOG,.index=1};du_dialog_close(&u);setting_event(&disk);
    assert(setup_calls==calls);
    disk.index=0;setting_event(&disk);assert(a.setup_busy && setup_reply.action==2);cp_jobs_poll(&a);
    assert(!a.setup_busy && a.setup.action==2);
    cp_detach(&a); du_release(&u);
    setup_is_admin=0; attach(CP_HOME); a.host.self_admin=setup_test_admin; a.host.setup_begin=setup_test_begin; a.host.setup_poll=setup_test_poll;
    cp_open(&a,CP_UNINSTALL); setup_select_tab(1); cp_jobs_poll(&a);
    assert(du_get(&u,CP_SETUP_CHECK)->disabled && du_get(&u,CP_SETUP_APPLY)->disabled);
    int before=setup_calls;
    struct du_event forged={.type=DU_EV_ACTIVATE,.id=CP_SETUP_APPLY}; setting_event(&forged); assert(before==setup_calls);
    setup_select_tab(2); assert(du_get(&u,CP_SETUP_CREATE)->disabled);
    forged.id=CP_SETUP_CREATE;setting_event(&forged);assert(before==setup_calls && !a.setup_busy);
    forged.type=DU_EV_DIALOG;forged.index=0;setting_event(&forged);assert(before==setup_calls && !a.setup_busy);
    cp_detach(&a); du_release(&u); setup_is_admin=1;
    puts("PASS CiukiOS Setup UI: three tabs, group checkboxes/sizes/Details, async progress, removal, CD Retry, re-add and Standard-user refusal; DOS support warning and dependency confirmations; Startup Disk confirmation/cancel/worker completion and forged Standard-user refusal");
}
static void programs_page(void)
{
    attach(CP_HOME);
    a.host.uninstall_list=installed_programs;a.host.program_remove=remove_program;
    a.host.program_install=install_program;a.host.programs_changed=programs_changed;
    cp_open(&a,CP_UNINSTALL);assert(a.uninstall_count==2 && du_get(&u,982)->column_count==4);
    assert(!strcmp(a.uninstall_items[0].text[1],"1.9") && !strcmp(a.uninstall_items[0].text[2],"id Software"));
    assert(du_get(&u,983)->disabled && !du_get(&u,982)->selection_active);
    setting_click(983);assert(!du_dialog_id(&u) && !program_removes);
    struct du_event no_selection={.type=DU_EV_ACTIVATE,.id=983};setting_event(&no_selection);
    assert(!du_dialog_id(&u) && !program_removes);
    struct du_event first={.type=DU_EV_SELECT,.id=982,.index=0};setting_event(&first);
    assert(!du_get(&u,983)->disabled && du_get(&u,982)->selection_active);
    setting_click(983);
    assert(!program_removes && du_dialog_id(&u)==987 && u.dialog.cancel==1);
    assert(strstr(u.dialog.text,"DOOM") && strstr(u.dialog.text,"cannot be restored without reinstalling the system"));
    at_tap(&u,DU_KEY_ESC);assert(!program_removes);
    setting_click(983);
    struct du_rect b=du_dialog_button(&u,0);at_click(&u,b.x+b.w/2,b.y+b.h/2);
    assert(program_removes==1 && program_changes==1 && strstr(du_get(&u,3)->text,"Program removed"));
    struct du_event select={.type=DU_EV_SELECT,.id=982,.index=1};setting_event(&select);
    assert(du_get(&u,983)->disabled);setting_click(983);assert(!du_dialog_id(&u) && program_removes==1);
    setting_click(986);assert(du_dialog_id(&u)==988);
    du_dialog_close(&u);struct du_event chosen={.type=DU_EV_DIALOG,.id=988,.index=0,.text="/mnt/d/SETUP.EXE"};setting_event(&chosen);
    assert(program_installs==1);
    program_overflow=1;cp_open(&a,CP_UNINSTALL);
    assert(a.uninstall_count==2 && strstr(du_get(&u,985)->text,"More programs exist"));
    a.host.programs_page=page_programs;a.host.uninstall_list=reordered_programs;cp_open(&a,CP_UNINSTALL);
    struct du_event preserve={.type=DU_EV_SELECT,.id=982,.index=0};setting_event(&preserve);
    page_variant=1;cp_open(&a,CP_UNINSTALL);
    assert(a.uninstall_selected==1 && !strcmp(a.uninstall[a.uninstall_selected].key,"game/2") && !du_get(&u,983)->disabled);
    assert(du_get(&u,982)->selection_active && du_get(&u,982)->active==1);
    struct du_event clear={.type=DU_EV_SELECT,.id=982,.index=-1};setting_event(&clear);
    assert(du_get(&u,983)->disabled && !du_get(&u,982)->selection_active);
    setting_click(983);assert(!du_dialog_id(&u));
    setting_event(&preserve); /* The other program disappears on the next refresh. */
    page_variant=2;cp_open(&a,CP_UNINSTALL);
    assert(a.uninstall_selected==CP_PROGRAM_MAX && du_get(&u,983)->disabled && !du_get(&u,982)->selection_active);
    setting_click(990);assert(page_next==1);setting_click(989);assert(page_first==1);
    page_variant=0;
    program_overflow=0;
    cp_detach(&a);du_release(&u);
    /* sec-user-04: a Standard user sees the all-users bundled game but cannot remove it. */
    attach(CP_HOME);
    a.host.uninstall_list=installed_programs;a.host.program_remove=remove_program;a.host.self_admin=standard_user;
    cp_open(&a,CP_UNINSTALL);
    assert(du_get(&u,983)->disabled && !du_get(&u,982)->selection_active);
    struct du_event locked_select={.type=DU_EV_SELECT,.id=982,.index=0};setting_event(&locked_select);
    assert(a.machine_locked && du_get(&u,983)->disabled && !strcmp(du_get(&u,985)->text,"You must be an administrator to change this setting."));
    unsigned removes=program_removes; setting_click(983); assert(!du_dialog_id(&u) && program_removes==removes);
    cp_detach(&a);du_release(&u);
    /* fx-accuninst: own-profile uninstall (contract 7.1, Windows XP): the
     * Standard user removes his HKCU registration, never the HKLM one. */
    attach(CP_HOME);
    a.host.uninstall_list=win32_programs;a.host.program_remove=remove_win32;a.host.self_admin=standard_user;a.host.log=selection;
    cp_open(&a,CP_UNINSTALL);assert(a.machine_locked && a.uninstall_count==2 && du_get(&u,983)->disabled);
    struct du_event own={.type=DU_EV_SELECT,.id=982,.index=1};setting_event(&own);
    assert(!du_get(&u,983)->disabled && !strcmp(selection_log,"[control] programs select index=1 kind=win32 removable=1 name=Own App\n"));
    setting_click(983);assert(du_dialog_id(&u)==987);
    struct du_rect yes=du_dialog_button(&u,0);at_click(&u,yes.x+yes.w/2,yes.y+yes.h/2);
    assert(win32_removes==1 && strstr(du_get(&u,3)->text,"Program removed"));
    struct du_event machine={.type=DU_EV_SELECT,.id=982,.index=0};setting_event(&machine);
    assert(du_get(&u,983)->disabled && strstr(selection_log,"index=0 kind=win32 removable=0 name=Machine App"));
    setting_click(983);assert(!du_dialog_id(&u) && win32_removes==1);
    cp_detach(&a);du_release(&u);
    puts("PASS fx-accuninst Standard user: own HKCU program removable, all-users program refused; selection record");
    /* fx-accuninst G9: an asynchronous removal keeps the page live and busy
     * (Remove/Refresh/Install disabled, status), refuses Close until done,
     * then refreshes the list and reports the worker's result. */
    attach(CP_HOME);
    a.host.uninstall_list=installed_programs;a.host.program_remove=remove_async;a.host.programs_changed=programs_changed;
    a.host.dos_programs_state=dos_busy_state;
    cp_open(&a,CP_UNINSTALL);
    assert(!strcmp(du_get(&u,985)->text,"Close every DOS window to list the programs installed in your DOS Box."));
    struct du_event async_select={.type=DU_EV_SELECT,.id=982,.index=0};setting_event(&async_select);
    unsigned removes_before=program_removes,changes_before=program_changes;
    setting_click(983);assert(du_dialog_id(&u)==987 && strstr(u.dialog.text,"removed for every user") && strstr(u.dialog.text,"Saved games are kept"));
    struct du_rect go=du_dialog_button(&u,0);at_click(&u,go.x+go.w/2,go.y+go.h/2);
    assert(program_removes==removes_before+1 && a.remove_busy && program_changes==changes_before);
    assert(strstr(du_get(&u,3)->text,"Removing DOOM (shareware)...") && du_get(&u,983)->disabled && du_get(&u,984)->disabled && du_get(&u,986)->disabled);
    assert(!cp_close(&a) && a.close_pending && strstr(du_get(&u,3)->text,"Waiting for the program removal"));
    a.close_pending=0;
    cp_program_removed(&a,-EAGAIN);
    assert(!a.remove_busy && program_changes==changes_before+1 && strstr(du_get(&u,3)->text,"Removal incomplete"));
    a.remove_busy=1;cp_program_removed(&a,0);assert(strstr(du_get(&u,3)->text,"Program removed."));
    cp_detach(&a);du_release(&u);
    puts("PASS fx-accuninst asynchronous removal: live busy page, Close deferred, completion refreshes and reports; accurate bundled-title confirmation");
}
static struct ciuki_joystick_control joystick_pending;
static unsigned joystick_sent, joystick_game_saved;
static struct ciuki_joystick_control joystick_game_record;
static int joystick_save(void *ctx,unsigned game,const struct ciuki_joystick_control *c)
{ (void)ctx;joystick_game_saved=game;joystick_game_record=*c;return 0; }
static int joystick_submit(void *ctx,const struct ciuki_joystick_control *c)
{ (void)ctx;joystick_pending=*c;joystick_sent++;return 0; }
static void joystick_page(void)
{
    attach(CP_HOME);a.host.joystick=joystick_submit;a.host.joystick_save_game=joystick_save;cp_open(&a,CP_DEVICES);
    a.devices_ok=1;a.devices.count=1;a.properties_device=0;
    a.devices.devices[0]=(struct ciuki_device_record){.class_id=CIUKI_DEVICE_PORT,.state=CIUKI_DEVICE_READY};
    strcpy(a.devices.devices[0].driver,"gameport");
    struct du_event open={.type=DU_EV_DIALOG,.id=200,.index=0};setting_event(&open);
    assert(a.page==CP_JOYSTICK);
    assert(joystick_pending.operation==CIUKI_JOY_NEXT && a.joystick_busy);
    struct ciuki_joystick_control reply=joystick_pending;
    reply.device=257;reply.generation=42;reply.session=123456;reply.axes=3;reply.attached=1;
    cp_joystick_result(&a,&reply,0);assert(!a.joystick_busy && strstr(du_get(&u,1121)->text,"Analog"));
    setting_click(1101);assert(a.joystick_calibrating==1);
    for (unsigned phase=0;phase<3;phase++) {
        unsigned before=joystick_sent;setting_click(1102);
        assert(joystick_sent==before+1 && joystick_pending.operation==CIUKI_JOY_QUERY && a.joystick_capture_pending);
        reply=joystick_pending;reply.axes=3;reply.attached=1;reply.session=123456;
        reply.raw[0]=10+90*(int)phase;reply.raw[1]=20+180*(int)phase;
        cp_joystick_result(&a,&reply,0);
    }
    assert(joystick_pending.operation==CIUKI_JOY_CALIBRATE && joystick_pending.axis==0 &&
        joystick_pending.minimum==10 && joystick_pending.centre==100 && joystick_pending.maximum==190);
    reply=joystick_pending;cp_joystick_result(&a,&reply,0);
    assert(joystick_pending.axis==1 && joystick_pending.minimum==20 && joystick_pending.maximum==380);
    reply=joystick_pending;cp_joystick_result(&a,&reply,0);assert(!a.joystick_calibrating);
    setting_click(1103);assert(joystick_pending.operation==CIUKI_JOY_ROUTE && joystick_pending.device==257);
    reply=joystick_pending;cp_joystick_result(&a,&reply,0);
    setting_click(1100);reply=joystick_pending;reply.device=258;reply.generation=43;reply.session=123456;reply.axes=3;reply.attached=1;
    cp_joystick_result(&a,&reply,0);setting_click(1124);
    assert(joystick_pending.mode==1 && joystick_pending.device==257 && joystick_pending.second_device==258);
    reply=joystick_pending;cp_joystick_result(&a,&reply,-ENODEV);assert(!a.joystick_busy);
    setting_click(1104);assert(!joystick_pending.device && !joystick_pending.generation);
    reply=joystick_pending;cp_joystick_result(&a,&reply,0);
    /* f2-125: per-game joystick/COM/LPT choices moved to the shared Game
     * properties view (game_properties_test.c covers its saves and frames). */
    assert(!du_get(&u,1107) && du_get(&u,1106));
    if (a.joystick_busy) { reply=joystick_pending;cp_joystick_result(&a,&reply,0); } /* the page's own query */
    /* The DOS route persists by controller identity; the panel waits for it. */
    setting_click(1120);assert(!a.game_open && a.joystick_save_pending);
    cp_tick(&a);assert(joystick_pending.operation==CIUKI_JOY_SAVE_STATUS && a.joystick_busy);
    reply=joystick_pending;reply.buttons=1;cp_joystick_result(&a,&reply,0);assert(a.joystick_save_pending);
    cp_tick(&a);reply=joystick_pending;cp_joystick_result(&a,&reply,0);
    assert(!a.joystick_save_pending && !a.joystick_busy && strstr(du_get(&u,3)->text,"saved for future sessions"));
    setting_click(1120);
    assert(a.game_open && joystick_pending.operation==CIUKI_JOY_GET_GAME && joystick_pending.axis==1 && a.joystick_busy);
    reply=joystick_pending;reply.attached=0;cp_joystick_result(&a,&reply,0);
    assert(a.joystick_busy && a.game_discovering && joystick_pending.operation==CIUKI_JOY_NEXT);
    reply=joystick_pending;cp_joystick_result(&a,&reply,-ENODEV);
    assert(!a.joystick_busy && !a.game_discovering && a.game_joy_ready && du_get(&u,2200)->kind==DU_COMBO && du_get(&u,2200)->value==(int)a.joystick_game-1 && strstr(du_combo_text(du_get(&u,2201)),"DOS default"));
    setting_click(2210);assert(!a.game_open && du_get(&u,1121) && !joystick_game_saved && !joystick_game_record.device);
    assert(cp_page_index("joystick")==CP_JOYSTICK);
    cp_detach(&a);du_release(&u);
    puts("PASS joystick Control Panel: discovery, fresh three-point capture, per-axis calibration, A/B/off, stale refusal and the per-game properties entry");
}
static int power_fixture(void *ctx, struct ciuki_power_status *p)
{
    (void)ctx; memset(p,0xff,sizeof(*p)); p->version=1; p->size=sizeof(*p);
    p->ownership=CIUKI_POWER_FIRMWARE; p->error=0; p->battery_count=1; p->zone_count=0;
    p->batteries[0].id=7; p->batteries[0].present=1; return 0;
}
/* APM 1.2 provider record (power_source.c apm_record): one percent battery. */
static int apm_fixture(void *ctx, struct ciuki_power_status *p)
{
    (void)ctx; memset(p,0xff,sizeof(*p)); p->version=1; p->size=sizeof(*p);
    p->provider=CIUKI_POWER_PROVIDER_APM; p->ownership=CIUKI_POWER_OWNED; p->error=0; p->reserved=0;
    p->ac_online=CIUKI_POWER_AC_BACKUP; p->battery_count=1; p->zone_count=0;
    p->batteries[0].id=1; p->batteries[0].present=1; p->batteries[0].unit=CIUKI_POWER_UNIT_PERCENT;
    p->batteries[0].full=100; p->batteries[0].remaining=40; p->batteries[0].seconds=3720; p->batteries[0].state=5; return 0;
}
/* fx-18: the T23 under APM: main battery discharging, UltraBay empty. */
static int apm_t23_fixture(void *ctx, struct ciuki_power_status *p)
{
    (void)apm_fixture(ctx,p); p->ac_online=0; p->battery_count=2;
    p->batteries[0].remaining=75; p->batteries[0].seconds=5400; p->batteries[0].state=1;
    memset(&p->batteries[1],0xff,sizeof(p->batteries[1])); p->batteries[1].id=2; p->batteries[1].present=0; return 0;
}
/* G11 Power Management (apps/control/power.inc ids). */
enum { PW_TABS=1850, PW_SCHEME=1852, PW_SAVE_AS, PW_DELETE, PW_GROUP, PW_HEAD_AC, PW_HEAD_DC, PW_NOTE=1861, PW_SOURCE,
       PW_CELL=1870, PW_LOW=1881, PW_LOW_LEVEL, PW_LOW_VALUE, PW_LOW_ACTION=1887, PW_CRIT_LEVEL=1892, PW_CRIT_ACTION=1897,
       PW_METER_SOURCE=1900, PW_METER_TOTAL, PW_DETAILS, PW_SHOW_METER=1905, PW_PASSWORD, PW_BUTTON=1910, PW_LID=1912,
       PW_ADV_NOTE, PW_HIBERNATE=1914, PW_SAVE_NAME=1915, PW_DELETE_CONFIRM, PW_ITEM=1920 };   /* PW_HIBERNATE: fx-sshfix round 3 */
static struct ciuki_power_events power_events_record;
static int power_events_ok;
static int power_events(void *ctx, struct ciuki_power_events *e)
{ (void)ctx; if (!power_events_ok) return -ENOSYS; *e=power_events_record; return 0; }
static void power_emit(int type, int id, int index, const char *text)
{ struct du_event e={.type=type,.id=id,.index=index,.text=text}; setting_event(&e); }
/* The open dropdown's item whose label is `label`, chosen by the user. */
static void power_pick(const char *label)
{
    if(u.combo_open) {
        struct du_widget *w=u.combo_open;
        for(unsigned k=0;k<w->count;k++) if(!strcmp(w->items[k].text[0],label)) {
            int id=w->id;du_combo_drop(&u,w,0);power_emit(DU_EV_SELECT,id,(int)k,NULL);return;
        }
        assert(!"combo item");
    }
    assert(u.popup && u.popup_count);
    for (unsigned k=0;k<u.popup_count;k++) if (!strcmp(u.popup[k].label,label)) {
        int id=u.popup[k].id, owner=u.popup_owner; du_menu_close(&u); power_emit(DU_EV_ACTIVATE,id,owner,NULL); return;
    }
    assert(!"popup item");
}
static int popup_has(const char *label)
{ if(u.combo_open) for(unsigned k=0;k<u.combo_open->count;k++) if(!strcmp(u.combo_open->items[k].text[0],label)) return 1;
    for (unsigned k=0;k<u.popup_count;k++) if (!strcmp(u.popup[k].label,label)) return 1; return 0; }
/* fx-powerdisp: call-73 BRIGHTNESS fixtures (method, flags, levels, current) and the SETs seen. */
static struct ciuki_backlight backlight_record;
static uint32_t backlight_sets[8]; static unsigned backlight_set_count;
static int backlight_get(void *ctx, struct ciuki_backlight *b) { (void)ctx; *b=backlight_record; return 0; }
static int backlight_set(void *ctx, struct ciuki_backlight *b, uint32_t level)
{ (void)ctx; assert(backlight_set_count<8); backlight_sets[backlight_set_count++]=level; backlight_record.current=level; *b=backlight_record; return 0; }
static void backlight_fixture(uint32_t method, uint32_t flags, uint32_t current)
{
    backlight_record=(struct ciuki_backlight){.version=CIUKI_BACKLIGHT_VERSION,.size=sizeof(backlight_record),.method=method,.flags=flags,
        .levels=method==CIUKI_BACKLIGHT_NONE ? 0u : 8u,.current=current,.requested=CIUKI_POWER_UNKNOWN,.ac_level=CIUKI_POWER_UNKNOWN,
        .battery_level=CIUKI_POWER_UNKNOWN,.percent=CIUKI_POWER_UNKNOWN};
    backlight_set_count=0;
}
static int brightness_applet_page;
static int brightness_applet(void *ctx, int page) { (void)ctx; brightness_applet_page=page; return 0; }
enum { PW_BRIGHT_L=1940, PW_BRIGHT_AC, PW_BRIGHT_DC, PW_BRIGHT_AC_V, PW_BRIGHT_DC_V, PW_BRIGHT_HINT };
static void power_brightness_page(void)
{
    saved_n=0; saves=applies=0;
    power_events_record=(struct ciuki_power_events){.version=1,.size=sizeof(power_events_record),.standby_reason=CIUKI_POWER_STANDBY_AVAILABLE};
    power_events_ok=1;
    /* None: no row, no Brightness... on Display Settings. */
    backlight_fixture(CIUKI_BACKLIGHT_NONE,0,CIUKI_POWER_UNKNOWN);
    attach(CP_HOME); a.host.power_status=apm_t23_fixture; a.host.power_events=power_events; a.host.backlight_get=backlight_get; a.host.backlight_set=backlight_set;
    cp_open(&a,CP_POWER); assert(!du_get(&u,PW_BRIGHT_L) && !du_get(&u,PW_BRIGHT_AC) && !du_get(&u,PW_BRIGHT_DC)); cp_detach(&a);
    /* Read-only ThinkPad NVRAM: the level and the Fn keys, no slider; it follows the keys. */
    backlight_fixture(CIUKI_BACKLIGHT_THINKPAD,CIUKI_BACKLIGHT_HOTKEYS,5);
    attach(CP_HOME); a.host.power_status=apm_t23_fixture; a.host.power_events=power_events; a.host.backlight_get=backlight_get; a.host.backlight_set=backlight_set;
    cp_open(&a,CP_POWER);
    assert(!strcmp(du_get(&u,PW_BRIGHT_L)->text,"Brightness: 71%") && strstr(du_get(&u,PW_BRIGHT_HINT)->text,"Fn+Home") && !du_get(&u,PW_BRIGHT_AC));
    const char *frames=getenv("POWERDISP_FRAMES");   /* fx-powerdisp frame review */
    if (frames) { render_settled(&u); at_save(frames,"cp-power-readonly",&u); }
    backlight_record.current=7; cp_tick(&a); assert(!strcmp(du_get(&u,PW_BRIGHT_L)->text,"Brightness: 100%"));
    /* The method becomes settable (ACPI owned): the page is rebuilt with sliders. */
    backlight_record.method=CIUKI_BACKLIGHT_ACPI; backlight_record.flags|=CIUKI_BACKLIGHT_CAN_SET; cp_tick(&a);
    struct du_widget *ac=du_get(&u,PW_BRIGHT_AC), *dc=du_get(&u,PW_BRIGHT_DC);
    assert(ac && dc && ac->value==7 && dc->value==7 && !strcmp(du_get(&u,PW_BRIGHT_DC_V)->text,"100%") && !du_get(&u,PW_BRIGHT_HINT));
    if (frames) { render_settled(&u); at_save(frames,"cp-power-sliders",&u); }
    /* On batteries: the battery slider applies at once and is saved; the AC one is only saved. */
    dc->value=2; power_emit(DU_EV_CHANGE,PW_BRIGHT_DC,0,NULL);
    assert(backlight_set_count==1 && backlight_sets[0]==2 && strstr(saved,"power_brightness_dc=29\n") && !strcmp(du_get(&u,PW_BRIGHT_DC_V)->text,"29%"));
    ac=du_get(&u,PW_BRIGHT_AC); ac->value=6; power_emit(DU_EV_CHANGE,PW_BRIGHT_AC,0,NULL);
    assert(backlight_set_count==1 && strstr(saved,"power_brightness_ac=86\n"));
    /* Geometry: the row stays inside the tab body, the value labels beside their sliders. */
    assert(ac->box.y+ac->box.h<=CP_HEIGHT-70 && du_get(&u,PW_BRIGHT_AC_V)->box.x>=ac->box.x+ac->box.w &&
           du_get(&u,PW_BRIGHT_DC_V)->box.x+du_get(&u,PW_BRIGHT_DC_V)->box.w<=CP_WIDTH-16);
    cp_detach(&a);
    /* Display Properties Settings: Brightness... (Windows' "Adjust brightness") opens Power Management. */
    for (unsigned k=0;k<2;k++) {
        backlight_fixture(k ? CIUKI_BACKLIGHT_ACPI : CIUKI_BACKLIGHT_NONE, k ? CIUKI_BACKLIGHT_CAN_SET : 0u, k ? 3u : CIUKI_POWER_UNKNOWN);
        attach(CP_HOME); a.host.backlight_get=backlight_get; a.host.open_applet=brightness_applet; brightness_applet_page=-1;
        cp_open(&a,CP_DISPLAY); a.display_tab=CP_SCREEN_SETTINGS;
        struct du_event tab={.type=DU_EV_SELECT,.id=CP_DISPLAY_TABS_ID,.index=CP_SCREEN_SETTINGS};
        setting_event(&tab); cp_tick(&a);
        struct du_widget *button=du_get(&u,4138);
        if (!k) assert(!button);
        else {
            struct du_widget *refresh=du_get(&u,CP_REFRESH), *advanced=du_get(&u,4133);
            assert(button && refresh && advanced && button->box.x>=refresh->box.x+refresh->box.w && button->box.x+button->box.w<advanced->box.x);
            setting_click(4138); assert(brightness_applet_page==CP_POWER);
        }
        cp_detach(&a);
    }
    puts("PASS fx-powerdisp Control Panel: brightness row absent without a method, read-only level with the Fn keys, per-source sliders (current source applied, both saved), Display Settings Brightness... opens Power Management");
}
static void power_policy_page(void)
{
    saved_n=0; saves=applies=0;
    power_events_record=(struct ciuki_power_events){.version=1,.size=sizeof(power_events_record),.standby_reason=CIUKI_POWER_STANDBY_NO_RESUME};
    power_events_ok=1;
    /* A desktop (no battery bay): Power Schemes, Power Meter, Advanced. */
    attach(CP_HOME); a.host.power_status=power_fixture; a.host.power_events=power_events;
    struct ciuki_power_status none; (void)power_fixture(NULL,&none);
    a.host.power_status=NULL; cp_open(&a,CP_POWER);
    struct du_widget *tabs=du_get(&u,PW_TABS);
    assert(tabs && tabs->count==3 && !strcmp(tabs->items[0].text[0],"Power Schemes") && !strcmp(tabs->items[1].text[0],"Power Meter") &&
           !strcmp(tabs->items[2].text[0],"Advanced") && !tabs->active);
    assert(!strcmp(du_combo_text(du_get(&u,PW_SCHEME)),"Home/Office Desk") && du_get(&u,PW_DELETE)->disabled && !du_get(&u,PW_HEAD_DC));
    assert(!strcmp(du_combo_text(du_get(&u,PW_CELL+PP_MONITOR)),"After 15 mins") && du_get(&u,PW_CELL+PP_STANDBY)->disabled);
    assert(strstr(du_get(&u,PW_NOTE)->text,"cannot resume yet"));
    /* Turn off monitor: After 25 mins, saved as the user's scheme. */
    setting_click(PW_CELL+PP_MONITOR); assert(u.combo_open && u.combo_open->count==16 && popup_has("Never") && popup_has("After 5 hours"));
    power_pick("After 25 mins");
    assert(saves==1 && applies==1 && strstr(saved,"power_scheme=0\n") && strstr(saved,"power_scheme0=Home/Office Desk,1200,1500,0,1200,900,0\n"));
    assert(!strcmp(du_combo_text(du_get(&u,PW_CELL+PP_MONITOR)),"After 25 mins"));
    /* Save As, then Delete (built-ins cannot be deleted). */
    setting_click(PW_SAVE_AS); assert(du_dialog_id(&u)==PW_SAVE_NAME);
    du_dialog_close(&u); power_emit(DU_EV_DIALOG,PW_SAVE_NAME,0,"Always On");   /* OK closes the box */
    assert(saves==1 && strstr(du_get(&u,3)->text,"Type a new name"));
    power_emit(DU_EV_DIALOG,PW_SAVE_NAME,0,"Presentation");
    assert(saves==2 && !strcmp(du_combo_text(du_get(&u,PW_SCHEME)),"Presentation") && !du_get(&u,PW_DELETE)->disabled);
    assert(strstr(saved,"power_scheme=3\n") && strstr(saved,"power_scheme3=Presentation,1200,1500,0,1200,900,0\n"));
    setting_click(PW_SCHEME); assert(u.combo_open && u.combo_open->count==4); power_pick("Always On");
    assert(saves==3 && !strcmp(du_combo_text(du_get(&u,PW_SCHEME)),"Always On") && !strcmp(du_combo_text(du_get(&u,PW_CELL+PP_DISKS)),"Never"));
    setting_click(PW_SCHEME); power_pick("Presentation");
    setting_click(PW_DELETE); assert(du_dialog_id(&u)==PW_DELETE_CONFIRM);
    du_dialog_close(&u); power_emit(DU_EV_DIALOG,PW_DELETE_CONFIRM,0,NULL);
    assert(saves==5 && !strstr(saved,"Presentation") && strstr(saved,"power_scheme=auto\n"));
    /* Advanced: the meter, the password (G32), the button; no lid on a desktop with unknown lid. */
    power_emit(DU_EV_SELECT,PW_TABS,2,NULL);
    assert(du_get(&u,PW_SHOW_METER)->value && !du_get(&u,PW_PASSWORD)->disabled && !du_get(&u,PW_LID));
    setting_click(PW_BUTTON); assert(u.popup_count==1 && popup_has("Shut down")); du_menu_close(&u);
    setting_click(PW_SHOW_METER); assert(saves==6 && strstr(saved,"power_meter=0\n"));
    cp_detach(&a);
    /* The T23 shape: battery bays add Alarms; Stand by where qualified. */
    power_events_record.standby_reason=CIUKI_POWER_STANDBY_AVAILABLE;
    attach(CP_HOME); a.host.power_status=apm_t23_fixture; a.host.power_events=power_events; cp_open(&a,CP_POWER);
    tabs=du_get(&u,PW_TABS); assert(tabs->count==4 && !strcmp(tabs->items[1].text[0],"Alarms"));
    assert(!strcmp(du_combo_text(du_get(&u,PW_SCHEME)),"Portable/Laptop") && du_get(&u,PW_HEAD_DC) && !du_get(&u,PW_CELL+PP_STANDBY)->disabled);
    assert(!strcmp(du_combo_text(du_get(&u,PW_CELL+PP_TIMERS+PP_MONITOR)),"After 2 mins") && strstr(du_get(&u,PW_SOURCE)->text,"runs on batteries"));
    power_emit(DU_EV_SELECT,PW_TABS,1,NULL);
    assert(du_get(&u,PW_LOW)->value && du_get(&u,PW_LOW_LEVEL)->value==10 && !strcmp(du_get(&u,PW_LOW_VALUE)->text,"10%"));
    setting_click(PW_CRIT_ACTION); assert(u.popup_count==3 && popup_has("Stand by")); power_pick("Shut down");
    assert(strstr(saved,"power_alarm_critical=1,3,1,1,2,0\n"));
    du_get(&u,PW_LOW_LEVEL)->value=2; power_emit(DU_EV_CHANGE,PW_LOW_LEVEL,1,NULL);
    assert(strstr(saved,"power_alarm_low=1,2,0,1,0,0\n") && strstr(saved,"power_alarm_critical=1,1,1,1,2,0\n"));
    assert(du_get(&u,PW_CRIT_LEVEL)->value==1);   /* critical moved below low */
    power_emit(DU_EV_SELECT,PW_TABS,3,NULL);
    assert(!du_get(&u,PW_PASSWORD)->disabled);
    setting_click(PW_PASSWORD); assert(strstr(saved,"power_password=1\n"));
    setting_click(PW_PASSWORD); assert(strstr(saved,"power_password=0\n"));
    setting_click(PW_BUTTON); assert(u.popup_count==2); power_pick("Stand by"); assert(strstr(saved,"power_button=standby\n"));
    setting_click(PW_LID); assert(u.popup_count==3); power_pick("Stand by"); assert(strstr(saved,"power_lid=standby\n"));
    assert(!strcmp(du_get(&u,PW_ADV_NOTE)->text,"This computer can stand by."));
    /* Stand by withdrawn: the choices fall back to Shut down on screen. */
    power_events_record.standby_reason=CIUKI_POWER_STANDBY_NO_FIRMWARE; cp_tick(&a);
    assert(!strcmp(du_get(&u,PW_BUTTON)->text,"Shut down") && !strcmp(du_get(&u,PW_LID)->text,"Shut down"));
    assert(strstr(du_get(&u,PW_ADV_NOTE)->text,"no standby state"));
    /* Power Meter: the source and the total. */
    power_emit(DU_EV_SELECT,PW_TABS,2,NULL);
    assert(!strcmp(du_get(&u,PW_METER_SOURCE)->text,"Power source: Batteries"));
    assert(!strcmp(du_get(&u,PW_METER_TOTAL)->text,"Total battery power remaining: 75% (1 hr 30 min)"));
    setting_click(PW_DETAILS); assert(!du_get(&u,PW_DETAILS)->value && !du_get(&u,1800)->text[0]);
    cp_detach(&a);
    /* The tray's Open Power Meter. */
    assert(cp_page_index("power-meter")==CP_POWER);
    attach(CP_HOME); a.host.power_status=apm_t23_fixture; cp_open(&a,CP_POWER);
    assert(du_get(&u,PW_METER_SOURCE) && du_get(&u,PW_TABS)->active==2);
    power_events_ok=0; cp_tick(&a); power_emit(DU_EV_SELECT,PW_TABS,3,NULL);
    assert(strstr(du_get(&u,PW_ADV_NOTE)->text,"does not report"));
    cp_detach(&a);
    puts("PASS power Control Panel G11: Windows 98 tabs (Alarms with a battery bay), scheme dropdown, timers saved to desktop.cfg, Save As/Delete, alarms and levels, button and lid choices, standby availability, Power Meter, Open Power Meter");
}
static void power_page(void)
{
    assert(cp_page_index("power-meter")==CP_POWER);   /* the status lines are on the Power Meter tab */
    attach(CP_HOME); a.host.power_status=power_fixture; cp_open(&a,CP_POWER);
    /* fx-powerdisp: the tray's line for each battery comes first. */
    assert(!strcmp(du_get(&u,1800)->text,"Battery 1: unknown charge, state unknown"));
    assert(strstr(du_get(&u,1801)->text,"AC: Unknown") && strstr(du_get(&u,1801)->text,"Lid: Unknown"));
    assert(strstr(du_get(&u,1802)->text,"Firmware retained") && !strstr(du_get(&u,1802)->text,"APM"));
    assert(strstr(du_get(&u,1803)->text,"Unknown / Unknown") && strstr(du_get(&u,1803)->text,"units unknown"));
    a.host.power_status=apm_fixture; cp_tick(&a);
    assert(!strcmp(du_get(&u,1800)->text,"Battery 1: 40% remaining (1 hr 02 min), critical"));
    assert(strstr(du_get(&u,1801)->text,"AC: Backup power") && strstr(du_get(&u,1801)->text,"Lid: Unknown"));
    assert(strstr(du_get(&u,1802)->text,"CiukiOS (APM 1.2)"));
    assert(strstr(du_get(&u,1803)->text,"Discharging; capacity 40 / 100 %"));
    assert(!strcmp(du_get(&u,1804)->text,"Remaining life: 1 h 02 min; critical"));
    a.host.power_status=apm_t23_fixture; cp_tick(&a);
    assert(!strcmp(du_get(&u,1800)->text,"Battery 1: 75% remaining (1 hr 30 min), discharging") &&
           !strcmp(du_get(&u,1801)->text,"Battery 2: not installed"));
    assert(strstr(du_get(&u,1802)->text,"AC: Disconnected") && strstr(du_get(&u,1804)->text,"Battery 1: Discharging; capacity 75 / 100 %"));
    assert(!strcmp(du_get(&u,1805)->text,"Remaining life: 1 h 30 min") && !strcmp(du_get(&u,1806)->text,"Battery 2: Not installed"));
    a.host.power_status=NULL; (void)cp_page_index("power-meter"); cp_open(&a,CP_POWER);
    assert(!strcmp(du_get(&u,1800)->text,"Power status: Unknown"));
    assert(!du_get(&u,1802)->text[0]); cp_detach(&a);
    puts("PASS power Control Panel: firmware ownership, AC/lid/battery unknowns, APM percent/life refresh, T23 empty bay, stale-value clearing");
}
/* G32: actual applet actions and secret-only controller fields. */
static struct users_request user_pending;
static struct users_view user_view;
static int user_ready, user_error;
static int user_begin(void *ctx,const struct users_request *q)
{ (void)ctx; user_pending=*q; user_ready=1; return 0; }
static int user_poll(void *ctx,struct users_view *v,int *error)
{ (void)ctx; if (!user_ready) return 0; user_ready=0; *v=user_view; *error=user_error; return 1; }
static void user_key(int id,unsigned ch)
{ struct du_event e={.type=DU_EV_KEY,.id=id,.ch=ch}; setting_event(&e); }
static void users_controls(void)
{
    attach(CP_HOME); a.host.user_begin=user_begin; a.host.user_poll=user_poll;
    user_view.count=1; strcpy(user_view.names[0],"Alice"); user_view.ids[0]=1; user_view.flags=USERS_FLAGS;
    cp_open(&a,CP_USERS); assert(user_pending.operation==USERS_READ && a.user_busy);
    cp_tick(&a); assert(!a.user_busy && du_get(&u,1600)->count==1);
    du_set_text(du_get(&u,1601),"Bob");
    user_key(1603,'s'); user_key(1604,'s'); du_render(&u);
    assert(!du_get(&u,1603)->text[0] && !du_get(&u,1604)->text[0]);
    setting_click(1605); assert(user_pending.operation==USERS_CREATE);
    assert(!strcmp(user_pending.name,"Bob") && !strcmp(user_pending.password,"s") && !strcmp(user_pending.confirm,"s"));
    assert(!a.user_request.password[0] && !a.user_request.confirm[0]);
    user_view.count=2; strcpy(user_view.names[1],"Bob"); user_view.ids[1]=2;
    cp_tick(&a); assert(du_get(&u,1600)->count==2);
    du_get(&u,1608)->value=0; du_get(&u,1609)->value=1; du_get(&u,1610)->value=1;
    struct du_event policy_edit={.type=DU_EV_CHANGE,.id=1608}; setting_event(&policy_edit);
    setting_click(1611); assert(user_pending.operation==USERS_POLICY && user_pending.flags==(USERS_PROFILES|USERS_LOCK)); cp_tick(&a);
    du_set_text(du_get(&u,1601),"Bob"); setting_click(1606); assert(u.dialog.kind!=DU_DLG_NONE);
    struct du_event cancel={.type=DU_EV_DIALOG,.id=1613,.index=1}; setting_event(&cancel); du_dialog_close(&u);
    assert(!a.user_busy); cp_detach(&a);
    const char *old=getenv("USER"); char *previous=old ? strdup(old) : NULL;
    assert(!setenv("USER","Alice",1));
    attach(CP_HOME); a.host.user_begin=user_begin; a.host.user_poll=user_poll;
    cp_open(&a,CP_PASSWORDS); cp_tick(&a);
    user_key(1602,'o'); user_key(1603,'n'); user_key(1604,'n');
    setting_click(1607);
    assert(user_pending.operation==USERS_CHANGE && !strcmp(user_pending.name,"Alice") && !strcmp(user_pending.current,"Alice"));
    assert(!strcmp(user_pending.old_password,"o") && !strcmp(user_pending.password,"n"));
    user_error=-EACCES; cp_tick(&a); assert(!a.user_busy && strstr(du_get(&u,1612)->text,"incorrect")); user_error=0;
    setting_click(1614); assert(user_pending.operation==USERS_READ); cp_tick(&a); assert(!a.user_busy);
    cp_detach(&a);
    attach(CP_HOME); a.host.user_begin=user_begin; a.host.user_poll=user_poll;
    cp_open(&a,CP_DISPLAY); a.display_tab=CP_SCREEN_SAVER;
    struct du_event tab={.type=DU_EV_SELECT,.id=CP_DISPLAY_TABS_ID,.index=CP_SCREEN_SAVER};
    setting_event(&tab); cp_tick(&a);
    assert(du_get(&u,CP_SAVER_PASSWORD) && !du_get(&u,CP_SAVER_PASSWORD)->disabled);
    setting_click(CP_SAVER_PASSWORD);
    assert(user_pending.operation==USERS_POLICY && user_pending.flags==(USERS_LOGON|USERS_PROFILES));
    cp_tick(&a); cp_detach(&a);
    if (previous) { assert(!setenv("USER",previous,1)); free(previous); } else unsetenv("USER");
    puts("PASS G32 Users and Passwords: list, masked secret canvases, create, delete Cancel, options, old/new/confirm, asynchronous failure");
}

/* --- sec-user-04 block: User Accounts over the account service (accounts.inc),
 * the Passwords alias, per-user saver/resume preferences and the machine
 * fields of Power for a Standard user. The service itself is H12. --- */
static struct cpa_request acct_pending; static struct cpa_view acct_view;
static int acct_ready, acct_error, acct_admin=1; static unsigned acct_begins, password_notices;
static int acct_begin(void *ctx,const struct cpa_request *q)
{ (void)ctx; acct_pending=*q; acct_ready=1; acct_begins++; return 0; }
static int acct_poll(void *ctx,struct cpa_view *v,int *e)
{ (void)ctx; if (!acct_ready) return 0; acct_ready=0; *v=acct_view; *e=acct_error; return 1; }
static int acct_self_admin(void *ctx) { (void)ctx; return acct_admin; }
static int acct_apply(void *ctx,unsigned r,int v,int m)
{ (void)ctx; (void)v; (void)m; if (r==DESK_SETTINGS_PASSWORD_SET) password_notices++; else { assert(r==DESK_SETTINGS_RELOAD); applies++; } return 0; }
static void acct_record(unsigned i,uint32_t uid,const char *name,uint32_t flags,uint32_t groups)
{ acct_view.records[i]=(struct cpa_record){.uid=uid,.flags=flags,.groups=groups}; snprintf(acct_view.records[i].name,32,"%s",name); }
static struct du_widget *acct_widget(int id)
{
    for(unsigned i=0;u.dialog.kind && i<u.dialog.count;i++)
        if(u.dialog.items[i].id==id)return &u.dialog.items[i];
    return du_get(&u,id);
}
static void acct_click(int id)
{
    if(id==1650 || id==1651) {
        assert(u.dialog.kind);
        struct du_rect b=du_dialog_button(&u,id==1651 ? 1 : 0);
        at_click(&u,b.x+b.w/2,b.y+b.h/2);return;
    }
    if(id>=1630 && id<=1636 && !acct_widget(id))setting_click(1655);
    struct du_widget *w=acct_widget(id);assert(w);
    at_click(&u,w->box.x+w->box.w/2,w->box.y+w->box.h/2);
}
static int acct_disabled(int id)
{
    int opened=!acct_widget(id);
    if(opened)setting_click(1655);
    struct du_widget *w=acct_widget(id);assert(w);int disabled=w->disabled;
    if(opened)at_tap(&u,DU_KEY_ESC);
    return disabled;
}
static void acct_type(int id,const char *text)
{
    assert(u.dialog.kind && u.dialog.on_key);
    for(unsigned i=4;i<u.dialog.count;i++)if(u.dialog.items[i].id==id)u.dialog.focus=(int)i;
    for(const char *p=text;*p;p++) {
        u.input_text_ready=1;u.input_text_count=1;u.input_text[0]=(unsigned char)*p;
        du_dialog_key(&u,0x1e);u.input_text_ready=0;
    }
}
/* CIUKI_ACCOUNTS_FRAMES=<dir> keeps the User Accounts renders for review. */
static void accounts_frame(const char *name)
{ const char *dir=getenv("CIUKI_ACCOUNTS_FRAMES"); if (dir) { render_settled(&u); at_save(dir,name,&u); } }
static void accounts_controls(void)
{
    memset(&acct_view,0,sizeof(acct_view)); acct_view.valid=1; acct_view.self_uid=1000; acct_view.self_admin=1; acct_view.count=3;
    acct_record(0,500,"CiukiAdministrator",CPA_ADMIN,3); acct_record(1,501,"Guest",0,4); acct_record(2,1000,"Alice",CPA_ENABLED|CPA_ADMIN,3);
    attach(CP_HOME); a.host.accounts_begin=acct_begin; a.host.accounts_poll=acct_poll; a.host.self_admin=acct_self_admin; a.host.apply=acct_apply;
    assert(cp_page_index("users")==CP_USERS && cp_page_index("passwords")==CP_PASSWORDS);
    unsigned listed=0; for (unsigned k=0;k<CP_APPLETS;k++) listed+=cp_applets[k].page==CP_USERS || cp_applets[k].page==CP_PASSWORDS;
    assert(listed==1);   /* one User Accounts applet; "passwords" stays a launch alias */
    cp_open(&a,CP_USERS); assert(acct_pending.action==CPA_READ && a.account_busy);
    cp_tick(&a); assert(!a.account_busy && du_get(&u,1620)->count==3 && a.account_uid==1000);
    /* The account in use: create is offered, delete/type/turn off are not. */
    assert(!acct_disabled(1630) && acct_disabled(1634) && acct_disabled(1635) && acct_disabled(1636));
    assert(strstr(du_get(&u,1652)->text,"account you are using"));
    accounts_frame("accounts-admin");
    acct_click(1630); assert(a.account_task==1 && acct_widget(1642) && acct_widget(1647) && acct_widget(1649));
    du_set_text(acct_widget(1642),"Bob"); acct_type(1647,"bobpass12"); acct_type(1649,"bobpass12"); du_render(&u);
    assert(!strcmp(a.account_request.password,"bobpass12") && !acct_widget(1647)->text[0]);   /* masked canvas, no widget text */
    accounts_frame("accounts-create");
    acct_click(1650);
    assert(acct_pending.action==CPA_CREATE && !strcmp(acct_pending.name,"Bob") && !strcmp(acct_pending.password,"bobpass12") &&
           !strcmp(acct_pending.confirm,"bobpass12") && acct_pending.enable && !acct_pending.admin);
    assert(!a.account_request.password[0] && !a.account_request.confirm[0] && a.account_busy);
    acct_record(3,1001,"Bob",CPA_ENABLED,2); acct_view.count=4;
    cp_tick(&a); assert(!a.account_task && strstr(a.account_note,"created") && du_get(&u,1620)->count==4);
    struct du_event pick={.type=DU_EV_SELECT,.id=1620,.index=3}; setting_event(&pick);
    assert(a.account_uid==1001 && !acct_disabled(1636) && !acct_disabled(1634));
    /* fx-acctpics: every row carries its account's picture (the uid's default
     * while the field is empty) and the picture well beside the list stays
     * inside the page; Change Picture is a 5 x 3 grid of the catalogue with
     * keyboard navigation, and OK submits the catalogue name. */
    {
        const struct du_widget *list=du_get(&u,1620);
        for(unsigned i=0;i<list->count;i++) assert(list->items[i].icon16);
        assert(list->box.x+list->box.w+8+64+4<=CP_WIDTH-8 && list->columns[0].width>=120);
        accounts_frame("accounts-pictures");
        acct_click(1633); assert(a.account_task==4);
        struct du_widget *grid=acct_widget(1658);
        assert(grid && grid->view==DU_THUMBS && grid->count==DU_ACCOUNT_PICTURES && u.dialog.items[u.dialog.focus].id==1658);
        assert(grid->active==1);   /* Bob, uid 1001: the default Cat */
        assert(grid->box.x>=u.dialog.box.x && grid->box.x+grid->box.w<=u.dialog.box.x+u.dialog.box.w &&
               grid->box.y+grid->box.h<=u.dialog.items[0].box.y);
        for(unsigned i=0;i<DU_ACCOUNT_PICTURES;i++) {
            assert(a.account_previews[i] && grid->previews[i]==a.account_previews[i]);
            int x=grid->box.x+2+(int)(i%5)*96+48, y=grid->box.y+2+(int)(i/5)*96+34;
            assert(du_list_hit(grid,x,y)==(int)i);   /* 5 columns, 3 rows, no scrolling */
            struct du_rect label=du_list_label(grid,i);
            assert(label.x>=grid->box.x && label.x+label.w<=grid->box.x+grid->box.w && label.y+label.h<=grid->box.y+grid->box.h);
        }
        accounts_frame("accounts-picture-grid");
        at_tap(&u,DU_KEY_RIGHT); assert(grid->active==2);
        at_tap(&u,DU_KEY_DOWN); assert(grid->active==7);
        at_tap(&u,DU_KEY_END); assert(grid->active==14);
        at_tap(&u,DU_KEY_HOME); assert(grid->active==0);
        at_tap(&u,DU_KEY_RIGHT); at_tap(&u,DU_KEY_RIGHT); assert(grid->active==2);
        at_tap(&u,DU_KEY_ENTER);
        assert(!u.dialog.kind && acct_pending.action==CPA_PICTURE && acct_pending.uid==1001 && !strcmp(acct_pending.picture,"horse.qoi"));
        strcpy(acct_view.records[3].picture,"horse.qoi");
        cp_tick(&a); assert(strstr(a.account_note,"picture was changed") && !a.account_task);
        acct_click(1633); assert(acct_widget(1658)->active==2); at_tap(&u,DU_KEY_ESC); assert(!u.dialog.kind);
        setting_click(1655); accounts_frame("accounts-properties-picture"); at_tap(&u,DU_KEY_ESC);
        puts("PASS fx-acctpics User Accounts pictures: row pictures, picture well, 5 x 3 Change Picture grid with keys, catalogue name submitted");
    }
    acct_click(1636); assert(a.account_task==7); acct_click(1650);
    assert(acct_pending.action==CPA_DELETE && acct_pending.uid==1001);
    acct_error=-EBUSY; cp_tick(&a); assert(strstr(a.account_note,"logged on") && !a.account_task && !u.dialog.kind); acct_error=0;
    /* Built-in Guest: no rename/type; password reset and turn on offered. */
    struct du_event guest={.type=DU_EV_SELECT,.id=1620,.index=1}; setting_event(&guest);
    assert(acct_disabled(1631) && acct_disabled(1634) && !acct_disabled(1632) && !acct_disabled(1635));
    assert(!strcmp(acct_widget(1632)->text,"Set &Password..."));
    /* fx-accguest: Alt+letter reaches a task by its mnemonic, whatever the disabled buttons do to the Tab order. */
    { struct ciuki_input_event alt={.type=CIUKI_INPUT_KEY,.code=DU_KEY_LALT,.value=1};
      du_input(&u,&alt); at_tap(&u,0x19 /* P */); assert(a.account_task==3 && acct_pending.action!=CPA_PASSWORD);
      alt.value=0; du_input(&u,&alt);
      acct_click(1651); assert(!a.account_task);
      alt.value=1; du_input(&u,&alt); at_tap(&u,0x17 /* I: Properties */); at_tap(&u,0x18 /* O */); assert(a.account_task==6); alt.value=0; du_input(&u,&alt);
      acct_click(1651); assert(!a.account_task);
      alt.value=1; du_input(&u,&alt); at_tap(&u,0x17 /* I: Properties */); at_tap(&u,0x20 /* D: disabled for Guest */); assert(!a.account_task && u.dialog.kind); alt.value=0; du_input(&u,&alt); at_tap(&u,DU_KEY_ESC); }
    cp_detach(&a);
    puts("PASS sec-user-04 User Accounts (administrator): one applet, account list, task gating for the account in use and "
         "built-ins, masked create form, request then wipe, result notes");

    /* A Standard user: only his own account; the reason is shown. */
    acct_view.self_uid=1001; acct_view.self_admin=0;
    attach(CP_HOME); a.host.accounts_begin=acct_begin; a.host.accounts_poll=acct_poll; a.host.self_admin=acct_self_admin; a.host.apply=acct_apply;
    cp_open(&a,CP_USERS); cp_tick(&a);
    assert(du_get(&u,1620)->count==1 && a.account_uid==1001 && acct_disabled(1630) && acct_disabled(1631) &&
           !acct_disabled(1632) && !acct_disabled(1633) && acct_disabled(1634));
    assert(!strcmp(a.account_note,"Only a computer administrator can add, remove or change other accounts. To do it, log off and log on as an administrator."));
    accounts_frame("accounts-standard");
    cp_detach(&a);
    /* fx-areafix-life2: --panel=passwords opens Windows 98's Passwords Properties
     * sheet (Change Passwords, User Profiles; Remote Administration only for an
     * administrator with the network service); Change Windows Password... opens the
     * own password task; success tells the desktop. 1660 tabs, 1661 Change Windows
     * Password..., 1666/1667 the profile radios, 1669/1670 the profile options. */
    attach(CP_HOME); a.host.accounts_begin=acct_begin; a.host.accounts_poll=acct_poll; a.host.self_admin=acct_self_admin; a.host.apply=acct_apply;
    cp_open(&a,CP_PASSWORDS); cp_tick(&a);
    assert(!a.account_task && !u.dialog.kind && !strcmp(cp_window_title(&a),"Passwords Properties"));
    struct du_widget *pw_tabs=du_get(&u,1660);
    assert(pw_tabs && pw_tabs->count==2 && pw_tabs->active==0 && !strcmp(pw_tabs->items[0].text[0],"Change Passwords") &&
           !strcmp(pw_tabs->items[1].text[0],"User Profiles"));
    assert(du_get(&u,1661) && !du_get(&u,1661)->disabled && du_get(&u,CP_PROVIDER_OPEN) && du_get(&u,CP_PROVIDER_OPEN)->disabled);
    accounts_frame("passwords-change");
    struct du_event profiles_tab={.type=DU_EV_SELECT,.id=1660,.index=1}; setting_event(&profiles_tab);
    assert(a.password_tab==2 && !du_get(&u,1661) && du_get(&u,1667)->value && !du_get(&u,1666)->value && du_get(&u,1666)->disabled &&
           du_get(&u,1669)->value && du_get(&u,1670)->value && du_get(&u,1669)->disabled && du_get(&u,1659));
    accounts_frame("passwords-profiles");
    struct du_event change_tab={.type=DU_EV_SELECT,.id=1660,.index=0}; setting_event(&change_tab);
    assert(a.password_tab==0 && du_get(&u,1661)); acct_click(1661);
    assert(a.account_task==3 && a.account_uid==1001 && acct_widget(1645) && acct_widget(1647) && acct_widget(1649));
    accounts_frame("accounts-password");
    acct_type(1645,"oldpass12"); acct_type(1647,"newpass12"); acct_type(1649,"newpass12");
    acct_click(1650);
    assert(acct_pending.action==CPA_PASSWORD && acct_pending.uid==1001 && !strcmp(acct_pending.old_password,"oldpass12"));
    acct_error=-EACCES; cp_tick(&a); assert(strstr(a.account_note,"current password is incorrect") && !password_notices); acct_error=0;
    acct_click(1661);
    acct_type(1645,"oldpass12"); acct_type(1647,"newpass12"); acct_type(1649,"newpass12"); acct_click(1650);
    cp_tick(&a); assert(password_notices==1 && strstr(a.account_note,"password was changed") && !a.account_task);
    assert(du_get(&u,1652) && strstr(du_get(&u,1652)->text,"password was changed") && du_get(&u,1661));   /* the note on the sheet */
    cp_detach(&a);
    puts("PASS sec-user-04 User Accounts (Standard user, Passwords alias): own account only with the administrator reason, "
         "old/new/confirm password task, wrong password note, success notifies the desktop once");

    /* Per-user saver and resume preferences; machine power fields locked. */
    saved_n=0; acct_admin=0;
    attach(CP_HOME); a.host.accounts_begin=acct_begin; a.host.accounts_poll=acct_poll; a.host.self_admin=acct_self_admin; a.host.apply=acct_apply;
    cp_open(&a,CP_DISPLAY); a.display_tab=CP_SCREEN_SAVER;
    struct du_event tab={.type=DU_EV_SELECT,.id=CP_DISPLAY_TABS_ID,.index=CP_SCREEN_SAVER}; setting_event(&tab); cp_tick(&a);
    assert(du_get(&u,CP_SAVER_PASSWORD)->value && !du_get(&u,CP_SAVER_PASSWORD)->disabled && !strcmp(du_get(&u,CP_SAVER_PASSWORD)->text,"On resume, password protect"));
    unsigned begins_before=acct_begins;
    setting_click(CP_SAVER_PASSWORD); assert(strstr(saved,"secure_saver=0\n") && acct_begins==begins_before);   /* a preference, not an account change */
    cp_open(&a,CP_POWER);
    assert(a.machine_locked && du_get(&u,1870+PP_STANDBY)->disabled && !du_get(&u,1870+PP_MONITOR)->disabled && !du_get(&u,1870+PP_DISKS)->disabled);
    assert(strstr(du_get(&u,1861)->text,"Stand by is not available"));
    int advanced=-1; for (int k=0;k<a.pw_tab_count;k++) if (a.pw_tabs_map[k]==3) advanced=k;
    struct du_event power_tab={.type=DU_EV_SELECT,.id=1850,.index=advanced}; setting_event(&power_tab);
    assert(a.pw_tab==3 && du_get(&u,1906)->value==1 && du_get(&u,1910)->disabled);
    setting_click(1906); assert(strstr(saved,"secure_resume=0\n") && strstr(saved,"secure_saver=0\n"));
    cp_detach(&a); acct_admin=1; saved_n=0;
    puts("PASS sec-user-04 preferences: On resume, password protect and the resume prompt are per user (secure_saver/"
         "secure_resume), scheme timers are per user and power buttons stay with administrators");
}
/* --- end sec-user-04 block --- */
/* --- sec-k08 block (lead decision U4-6): in a LOGON session the power
 * button and lid are the machine's power.cfg, saved through the SYSTEM
 * setting service; the user's own desktop.cfg lines neither show nor change
 * them. The service itself is H16. --- */
static char machine_text[160]; static size_t machine_n; static int machine_saves, machine_error;
static int hibernate_caps(void *ctx) { (void)ctx; return CIUKI_POWER_CAN_STANDBY|CIUKI_POWER_CAN_HIBERNATE; }   /* fx-sshfix round 3 */
static int machine_load(void *ctx,char *t,size_t cap,size_t *n)
{ (void)ctx; if (!machine_n) return -ENOENT; assert(machine_n<cap); memcpy(t,machine_text,machine_n); *n=machine_n; return 0; }
static int machine_save(void *ctx,const char *t,size_t n)
{ (void)ctx; if (machine_error) return machine_error; assert(n<sizeof(machine_text)); memcpy(machine_text,t,n); machine_text[n]=0; machine_n=n; machine_saves++; return 0; }
static void machine_power_buttons(void)
{
    power_events_record=(struct ciuki_power_events){.version=1,.size=sizeof(power_events_record),.standby_reason=CIUKI_POWER_STANDBY_AVAILABLE};
    power_events_ok=1; saved_n=0; saves=applies=0; machine_saves=0; machine_error=0; acct_admin=1;
    /* The user's own file says Stand by; the machine file says Shut down. */
    strcpy(saved,"power_button=standby\npower_lid=standby\n"); saved_n=strlen(saved);
    strcpy(machine_text,"power_button=shutdown\npower_lid=none\n"); machine_n=strlen(machine_text);
    attach(CP_HOME); a.host.power_status=apm_t23_fixture; a.host.power_events=power_events;
    a.host.accounts_begin=acct_begin; a.host.accounts_poll=acct_poll; a.host.self_admin=acct_self_admin; a.host.apply=acct_apply;
    a.host.power_machine_load=machine_load; a.host.power_machine_save=machine_save;
    cp_open(&a,CP_POWER); power_emit(DU_EV_SELECT,PW_TABS,3,NULL);
    assert(!strcmp(du_get(&u,PW_BUTTON)->text,"Shut down") && !strcmp(du_get(&u,PW_LID)->text,"None"));
    /* An administrator: the choice goes to the SYSTEM service, not to desktop.cfg. */
    setting_click(PW_BUTTON); power_pick("Stand by");
    /* fx-sshfix round 3: the first save of a record without power_hibernate
     * migrates this administrator's own value (the default, enabled). */
    assert(machine_saves==1 && !strcmp(machine_text,"power_button=standby\npower_lid=none\npower_hibernate=1\n") && !saves && applies==1);
    setting_click(PW_LID); power_pick("Shut down");
    assert(machine_saves==2 && !strcmp(machine_text,"power_button=standby\npower_lid=shutdown\npower_hibernate=1\n") && !saves);
    assert(!strcmp(du_get(&u,PW_BUTTON)->text,"Stand by") && !strcmp(du_get(&u,PW_LID)->text,"Shut down"));
    cp_detach(&a);
    /* A Standard user: controls disabled; a forced change is refused by the
     * service and the page shows the machine's values again. */
    acct_admin=0; machine_error=-EPERM;
    attach(CP_HOME); a.host.power_status=apm_t23_fixture; a.host.power_events=power_events;
    a.host.accounts_begin=acct_begin; a.host.accounts_poll=acct_poll; a.host.self_admin=acct_self_admin; a.host.apply=acct_apply;
    a.host.power_machine_load=machine_load; a.host.power_machine_save=machine_save;
    cp_open(&a,CP_POWER); power_emit(DU_EV_SELECT,PW_TABS,3,NULL);
    assert(du_get(&u,PW_BUTTON)->disabled && du_get(&u,PW_LID)->disabled && !strcmp(du_get(&u,PW_BUTTON)->text,"Stand by"));
    setting_click(PW_BUTTON); assert(!u.popup_count);
    power_emit(DU_EV_ACTIVATE,PW_ITEM,PW_BUTTON,NULL);   /* a forged menu choice */
    assert(machine_saves==2 && !saves && !strcmp(machine_text,"power_button=standby\npower_lid=shutdown\npower_hibernate=1\n"));
    cp_detach(&a);
    /* sec-k08b / K8-2: the page's only role input is self_admin, so Standard
     * and Guest share the non-admin branch. Both branches may edit every
     * AC/battery timer without writing the sealed machine settings. */
    for (int admin=0; admin<=1; admin++) {
        acct_admin=admin; machine_error=admin ? 0 : -EPERM;
        attach(CP_HOME); a.host.power_status=apm_t23_fixture; a.host.power_events=power_events;
        a.host.accounts_begin=acct_begin; a.host.accounts_poll=acct_poll; a.host.self_admin=acct_self_admin; a.host.apply=acct_apply;
        a.host.power_machine_load=machine_load; a.host.power_machine_save=machine_save;
        cp_open(&a,CP_POWER);
        for (int src=0; src<PP_SOURCES; src++) for (int timer=0; timer<PP_TIMERS; timer++) {
            assert(!du_get(&u,PW_CELL+src*PP_TIMERS+timer)->disabled);
            unsigned before=saves, applied=applies;
            int active=pp_active(&a.pw_cfg,&a.pw_summary);
            int edited=a.pw_cfg.active!=active || a.pw_cfg.schemes[active].timer[src][timer]!=1500;
            setting_click(PW_CELL+src*PP_TIMERS+timer); assert(u.combo_open);
            power_pick("After 25 mins");
            assert(saves==before+(unsigned)edited && applies==applied+(unsigned)edited && machine_saves==2);
            struct pp_config stored; assert(!pp_load(&stored,saved));
            assert(stored.schemes[stored.active].timer[src][timer]==1500);
        }
        cp_open(&a,CP_POWER);   /* re-read the user's timers and machine actions */
        for (int src=0; src<PP_SOURCES; src++) for (int timer=0; timer<PP_TIMERS; timer++)
            assert(!strcmp(du_combo_text(du_get(&u,PW_CELL+src*PP_TIMERS+timer)),"After 25 mins"));
        power_events_record.standby_reason=CIUKI_POWER_STANDBY_NO_FIRMWARE; cp_tick(&a);
        assert(du_get(&u,PW_CELL+PP_STANDBY)->disabled && du_get(&u,PW_CELL+PP_TIMERS+PP_STANDBY)->disabled);
        assert(!du_get(&u,PW_CELL+PP_DISKS)->disabled && strstr(du_get(&u,PW_NOTE)->text,"no standby state"));
        power_events_record.standby_reason=CIUKI_POWER_STANDBY_AVAILABLE; cp_tick(&a);
        power_emit(DU_EV_SELECT,PW_TABS,3,NULL);
        assert(du_get(&u,PW_BUTTON)->disabled==!admin && du_get(&u,PW_LID)->disabled==!admin);
        assert(!strcmp(du_get(&u,PW_BUTTON)->text,"Stand by") && !strcmp(du_get(&u,PW_LID)->text,"Shut down"));
        cp_detach(&a);
    }
    /* fx-sshfix round 3 (lead decision 3): "Enable hibernation" is the
     * computer's: the Hibernate tab shows power.cfg's value over the user's
     * own, an administrator's change goes to the SYSTEM service (not to
     * desktop.cfg), a Standard user sees it disabled and a forged change
     * writes nothing. */
    for (int admin=1; admin>=0; admin--) {
        acct_admin=admin; machine_error=admin ? 0 : -EPERM;
        strcpy(saved,"power_hibernate=1\n"); saved_n=strlen(saved); saves=0;
        strcpy(machine_text,"power_button=standby\npower_lid=shutdown\npower_hibernate=0\n"); machine_n=strlen(machine_text);
        unsigned writes=(unsigned)machine_saves;
        attach(CP_HOME); a.host.power_status=apm_t23_fixture; a.host.power_events=power_events; a.host.power_capabilities=hibernate_caps;
        a.host.accounts_begin=acct_begin; a.host.accounts_poll=acct_poll; a.host.self_admin=acct_self_admin; a.host.apply=acct_apply;
        a.host.power_machine_load=machine_load; a.host.power_machine_save=machine_save;
        cp_open(&a,CP_POWER);
        int tab=-1; for (int k=0;k<a.pw_tab_count;k++) if (a.pw_tabs_map[k]==4) tab=k;
        assert(tab>=0); power_emit(DU_EV_SELECT,PW_TABS,tab,NULL);
        struct du_widget *w=du_get(&u,PW_HIBERNATE); assert(w && !w->value && w->disabled==!admin && !a.pw_cfg.hibernate);
        assert(strstr(du_get(&u,PW_ADV_NOTE)->text,admin ? "applies to every user" : "administrator to change hibernation"));
        power_emit(DU_EV_CHANGE,PW_HIBERNATE,1,NULL);
        if (admin) assert((unsigned)machine_saves==writes+1 && !strcmp(machine_text,"power_button=standby\npower_lid=shutdown\npower_hibernate=1\n") &&
                          !saves && a.pw_cfg.hibernate);
        else assert((unsigned)machine_saves==writes && !saves && !a.pw_cfg.hibernate && du_get(&u,PW_HIBERNATE)->disabled &&
                    !strcmp(machine_text,"power_button=standby\npower_lid=shutdown\npower_hibernate=0\n"));
        cp_detach(&a);
    }
    puts("PASS fx-sshfix round 3 machine hibernation: the Hibernate tab shows power.cfg's value, administrators save it through the SYSTEM "
         "setting service (migrating the own value into an older record), Standard users see it disabled and a forged change writes nothing");
    acct_admin=1; machine_error=0; saved_n=0; machine_n=0;
    puts("PASS sec-k08 machine power buttons: power.cfg shown over the user's own lines, administrators save through the SYSTEM "
         "setting service (desktop reloads), Standard users see them disabled and the service refusal keeps the machine's values");
}
/* --- end sec-k08 block --- */
#include "regional_control_test.h"
/* fx-cpfunc: typing posts DU_EV_CHANGE, which enables Apply; du_set_text alone does not. */
static void typed(int id) { struct du_event e={.type=DU_EV_CHANGE,.id=id}; u.event(&u,&e,u.user); }
static void internet_page(void)
{
    attach(CP_INTERNET);a.host.internet_load=internet_read;a.host.internet_save=internet_write;
    a.host.internet_programs=internet_programs_open;a.host.internet_clear_history=internet_clear;cp_open(&a,CP_INTERNET);
    assert(cp_page_index("internet")==CP_INTERNET && du_get(&u,1700) && du_get(&u,1704));
    assert(du_get(&u,1718) && !strcmp(du_get(&u,1718)->text,INTERNET_SEARCH_DEFAULT));
    du_set_text(du_get(&u,1718),"https://example.test/search?mode=lite");typed(1718);
    du_set_text(du_get(&u,1700),"https://example.test/home");typed(1700);du_set_text(du_get(&u,1701),"proxy.example.test");typed(1701);
    du_set_text(du_get(&u,1702),"3128");typed(1702);du_set_text(du_get(&u,1703),"4");typed(1703);setting_click(1704);
    assert(internet_saves==1 && internet_saved.port==3128 && internet_saved.cache_mb==4 && !strcmp(internet_saved.home,"https://example.test/home"));
    assert(!strcmp(internet_saved.search,"https://example.test/search?mode=lite"));
    du_set_text(du_get(&u,1718),"javascript:bad");typed(1718);setting_click(1704);assert(internet_saves==1);
    du_set_text(du_get(&u,1718),"https://example.test/search?mode=lite");typed(1718);
    du_set_text(du_get(&u,1703),"17");typed(1703);setting_click(1704);assert(internet_saves==1);
    du_set_text(du_get(&u,1703),"2");typed(1703);du_set_text(du_get(&u,1700),"javascript:bad");typed(1700);setting_click(1704);assert(internet_saves==1);
    du_set_text(du_get(&u,1700),"https://example.test/home");typed(1700);
    setting_click(1721);assert(a.internet_tab==1 && du_get(&u,1705));
    du_set_text(du_get(&u,1705),"30");typed(1705);setting_click(1704);assert(internet_saves==2 && internet_saved.history_days==30);
    setting_click(1706);assert(internet_cleared==1);
    setting_click(1722);assert(a.internet_tab==2 && du_get(&u,1707));
    du_set_text(du_get(&u,1707),"trusted.example");typed(1707);du_set_text(du_get(&u,1708),"blocked.example");typed(1708);
    setting_click(1704);assert(internet_saves==3 && !strcmp(internet_saved.restricted,"blocked.example"));
    setting_click(1723);assert(a.internet_tab==3 && du_get(&u,1713));
    du_set_text(du_get(&u,1713),"user");typed(1713);du_set_text(du_get(&u,1714),"password");typed(1714);
    setting_click(1704);assert(internet_saves==4 && !strcmp(internet_saved.proxy_password,"password"));
    setting_click(1724);assert(a.internet_tab==4 && !du_get(&u,1716)->disabled && !du_get(&u,1717)->disabled);
    setting_click(1717);assert(internet_programs_opened==1);
    /* cpaudit: the default browser is chosen in Default Programs (its worker). */
    setting_click(1716);assert(a.page==CP_DEFAULT_PROGRAMS);cp_open(&a,CP_INTERNET);assert(a.page==CP_INTERNET);
    setting_click(1722);setting_click(1750);assert(u.dialog.sheet);
    u.dialog.items[4].value=0;u.dialog.items[5].value=0;u.dialog.items[6].value=0;
    assert(!u.dialog.accept(&u,0,u.dialog.accept_ctx));du_dialog_close(&u);
    setting_click(1704);assert(!internet_saved.cookies[0] && !internet_saved.forms[0] && !internet_saved.downloads[0]);
    setting_click(1725);assert(a.internet_tab==5);
    du_set_text(du_get(&u,1751),"deny.example");typed(1751);setting_click(1704);
    assert(!internet_allowed(&internet_saved,"deny.example",INTERNET_CONTENT));
    assert(!internet_allowed(&internet_saved,"elsewhere.example",INTERNET_FORM));
    assert(internet_allowed(&internet_saved,"workstation",INTERNET_FORM));
    setting_click(1723);
    du_set_text(du_get(&u,1841),"https://config.example/proxy.pac");typed(1841);
    du_set_text(du_get(&u,1842),"ISP");typed(1842);du_get(&u,1843)->value=1;typed(1843);
    setting_click(1704);assert(!strcmp(internet_saved.pac_url,"https://config.example/proxy.pac") && internet_saved.auto_dial && !strcmp(internet_saved.dial_entry,"ISP"));
    du_set_text(du_get(&u,1841),"http://user:secret@config.example/pac");typed(1841);setting_click(1704);
    assert(!strcmp(internet_saved.pac_url,"https://config.example/proxy.pac"));
    du_set_text(du_get(&u,1841),internet_saved.pac_url);typed(1841);
    du_get(&u,1844)->value=1;typed(1844);setting_click(1704);assert(internet_saved.work_offline);
    setting_click(1720);setting_click(1845);assert(u.dialog.id==18900);
    u.dialog.items[4].value=3;du_set_text(&u.dialog.items[6],"/Documents/BrowserCache");du_set_text(&u.dialog.items[8],"8");
    assert(!u.dialog.accept(&u,0,u.dialog.accept_ctx));du_dialog_close(&u);setting_click(1704);
    assert(internet_saved.cache_check==3 && internet_saved.cache_mb==8 && !strcmp(internet_saved.cache_folder,"/Documents/BrowserCache"));
    cp_detach(&a);puts("PASS Internet Properties: home/proxy/cache, PAC credential rejection, automatic DUN entry, offline mode, cache folder/recheck/quota Apply");
}
/* fx-bc-nw5: the remaining IE 5 Internet Options: Use Default/Blank, Colors,
 * Fonts, Languages, Accessibility, Security Reset levels and Logon, LAN
 * Settings (Secure proxy, Exceptions), the Advanced tab, their storage and
 * the helpers the browser applies. */
/* fx-nestdlg: an Internet Options accept error is a message box owned by the
 * dialog, which stays below it; close the box (1 when it was there with `needle`). */
static int internet_owned_error(const char *needle)
{
    if (u.dialog.kind!=DU_DLG_MESSAGE || du_dialog_depth(&u)!=1 || !strstr(u.dialog.text,needle)) return 0;
    du_dialog_close(&u); return !du_dialog_depth(&u) && u.dialog.kind;
}
static void internet_nw5_page(const char *renders)
{
    /* Helpers first: Accept-Language, exceptions, zone levels, logon. */
    struct cp_internet_options o;internet_defaults(&o);char header[200];
    assert(internet_accept_language(&o,header,sizeof(header))==-1);
    strcpy(o.languages,"it-IT,en-US");assert(!internet_accept_language(&o,header,sizeof(header)) && !strcmp(header,"it-IT,en-US;q=0.5"));
    strcpy(o.languages,"it,en-us,de");assert(!internet_accept_language(&o,header,sizeof(header)) && !strcmp(header,"it,en-us;q=0.7,de;q=0.3"));
    strcpy(o.languages,"it IT");assert(!internet_valid(&o));strcpy(o.languages,"");
    strcpy(o.proxy_exceptions,"*.intranet.example;192.168.*;<local>");
    assert(internet_proxy_exception(&o,"wiki.intranet.example") && internet_proxy_exception(&o,"192.168.1.5") && internet_proxy_exception(&o,"printer"));
    assert(!internet_proxy_exception(&o,"intranet.example.com") && !internet_proxy_exception(&o,"www.example.com"));
    strcpy(o.proxy_exceptions,"bad|entry");assert(!internet_valid(&o));o.proxy_exceptions[0]=0;
    internet_zone_level(&o,0,INTERNET_LEVEL_HIGH);assert(!o.scripts[0] && !o.cookies[0] && !o.downloads[0] && o.forms[0] && o.logon[0]);
    internet_zone_level(&o,0,INTERNET_LEVEL_MEDIUM);assert(o.scripts[0] && o.cookies[0] && o.downloads[0]);
    o.logon[0]=0;assert(!internet_logon_allowed(&o,"www.example.com") && internet_logon_allowed(&o,"intranet"));
    o.text_color=0x1000000;assert(!internet_valid(&o));
    /* The applet. */
    attach(CP_INTERNET);a.host.internet_load=internet_read;a.host.internet_save=internet_write;cp_open(&a,CP_INTERNET);
    unsigned saves_before=internet_saves;
    assert(du_get(&u,1727) && du_get(&u,1728) && du_get(&u,1729) && du_get(&u,1732) && du_get(&u,1769));
    setting_click(1728);assert(!strcmp(du_get(&u,1700)->text,"about:blank"));
    setting_click(1727);assert(!strcmp(du_get(&u,1700)->text,"about:welcome"));
    du_render(&u);at_save(renders,"internet-general",&u);
    /* Colors: invalid text keeps the dialog open; OK keeps the values pending. */
    setting_click(1729);assert(u.dialog.id==1810);
    u.dialog.items[4].value=0;du_set_text(&u.dialog.items[6],"blue");
    assert(u.dialog.accept(&u,0,u.dialog.accept_ctx)==1 && internet_owned_error("#rrggbb") && u.dialog.focus==6);
    du_set_text(&u.dialog.items[6],"#202020");u.dialog.items[5].value=1;du_set_text(&u.dialog.items[10],"#ff8000");
    du_render(&u);at_save(renders,"internet-colors",&u);
    assert(!u.dialog.accept(&u,0,u.dialog.accept_ctx));du_dialog_close(&u);
    assert(!a.internet.windows_colors && a.internet.text_color==0x202020 && a.internet.use_hover && a.internet.hover_color==0xff8000);
    setting_click(1730);assert(u.dialog.id==1811);u.dialog.items[5].value=1;u.dialog.items[7].value=3;
    assert(!u.dialog.accept(&u,0,u.dialog.accept_ctx));du_dialog_close(&u);assert(a.internet.font_family==1 && a.internet.font_size==3);
    setting_click(1731);assert(u.dialog.id==1812);du_set_text(&u.dialog.items[5],"it_IT");
    assert(u.dialog.accept(&u,0,u.dialog.accept_ctx)==1 && internet_owned_error("language tags"));du_set_text(&u.dialog.items[5],"it-IT, en-US");
    du_render(&u);at_save(renders,"internet-languages",&u);
    assert(!u.dialog.accept(&u,0,u.dialog.accept_ctx));du_dialog_close(&u);assert(!strcmp(a.internet.languages,"it-IT,en-US"));
    setting_click(1732);assert(u.dialog.id==1813);u.dialog.items[4].value=1;u.dialog.items[7].value=1;
    assert(u.dialog.accept(&u,0,u.dialog.accept_ctx)==1 && internet_owned_error("style sheet"));du_set_text(&u.dialog.items[8],"/Documents/my.css");
    du_render(&u);at_save(renders,"internet-accessibility",&u);
    assert(!u.dialog.accept(&u,0,u.dialog.accept_ctx));du_dialog_close(&u);
    assert(a.internet.ignore_colors && !strcmp(a.internet.user_css,"/Documents/my.css"));
    setting_click(1704);assert(internet_saves==saves_before+1 && internet_saved.font_size==3 && !strcmp(internet_saved.languages,"it-IT,en-US") && internet_saved.ignore_colors);
    /* Security: Reset a zone to High, and Anonymous logon for the Internet. */
    setting_click(1722);setting_click(1750);assert(u.dialog.sheet);
    u.dialog.items[26].value=3;u.dialog.items[27].value=0;
    struct du_event reset={.type=DU_EV_ACTIVATE,.id=1820};u.dialog.changed(&u,&reset,u.dialog.sheet_ctx);
    assert(!u.dialog.items[4+3*3].value && !u.dialog.items[6+3*3].value && u.dialog.items[21+3].value);
    u.dialog.items[21].value=0;
    du_render(&u);at_save(renders,"internet-security-level",&u);
    assert(!u.dialog.accept(&u,0,u.dialog.accept_ctx));du_dialog_close(&u);
    assert(!a.internet.scripts[3] && !du_get(&u,1712)->value && !a.internet.logon[0]);
    setting_click(1704);assert(!internet_saved.scripts[3] && !internet_saved.cookies[3] && !internet_saved.logon[0] && internet_saved.logon[1]);
    /* Connections > LAN Settings. */
    setting_click(1723);setting_click(1733);assert(u.dialog.id==1814);
    u.dialog.items[4].value=0;du_set_text(&u.dialog.items[5],"secure.example");du_set_text(&u.dialog.items[6],"99999");
    assert(u.dialog.accept(&u,0,u.dialog.accept_ctx)==1 && internet_owned_error("Secure proxy"));du_set_text(&u.dialog.items[6],"8443");
    du_set_text(&u.dialog.items[7],"*.intranet.example;<local>");
    du_render(&u);at_save(renders,"internet-lan",&u);
    assert(!u.dialog.accept(&u,0,u.dialog.accept_ctx));du_dialog_close(&u);
    setting_click(1704);assert(!internet_saved.same_proxy && !strcmp(internet_saved.secure_proxy,"secure.example") && internet_saved.secure_port==8443);
    assert(!strcmp(internet_saved.proxy_exceptions,"*.intranet.example;<local>"));
    /* Advanced tab. */
    setting_click(1726);assert(a.internet_tab==9 && du_get(&u,1734));
    du_get(&u,1734)->value=0;du_get(&u,1736)->value=1;du_get(&u,1738)->value=2;
    du_render(&u);at_save(renders,"internet-advanced",&u);
    /* fx-cpfunc: Apply is enabled by a change event, as a user's click on the option posts one. */
    { struct du_event changed={.type=DU_EV_CHANGE,.id=1734,.index=0}; u.event(&u,&changed,u.user); }
    assert(!du_get(&u,1704)->disabled);
    setting_click(1704);assert(!internet_saved.show_pictures && internet_saved.print_backgrounds && internet_saved.underline_links==INTERNET_UNDERLINE_HOVER);
    setting_click(1720);assert(a.internet_tab==0);
    cp_detach(&a);
    puts("PASS fx-bc-nw5 Internet Options: Use Default/Blank, Colors, Fonts, Languages, Accessibility, Security Reset and Logon, LAN Settings, Advanced, storage, Accept-Language, exceptions");
}
static void failed_snapshot_reads(void)
{
    static struct ciuki_settings prior,parsed;
    cfg_defaults(&prior); strcpy(prior.wallpaper,"/Documents/Normal.png");
    strcpy(prior.extra,"audit_unknown=keep\n"); prior.display_mode=0x144;
    saved_n=cfg_format(&prior,saved,sizeof(saved)); assert(saved_n);
    static char before[CFG_TEXT_MAX]; memcpy(before,saved,saved_n); size_t before_n=saved_n;
    attach(CP_TASKBAR); unsigned writes=saves,notifications=applies;
    load_error=EIO; setting_click(1960);
    assert(saves==writes && applies==notifications && saved_n==before_n && !memcmp(saved,before,before_n));
    assert(strstr(du_get(&u,3)->text,"could not be read"));
    cp_open(&a,CP_DISPLAY); assert(!strcmp(a.cfg.wallpaper,prior.wallpaper));
    a.display_dirty=1; assert(cp_display_store(&a)==-1 && saves==writes);
    a.display_dirty=0; cp_open(&a,CP_POWER);
    struct du_event power={.type=DU_EV_ACTIVATE,.id=1905}; setting_event(&power);
    assert(saves==writes && applies==notifications);
    cp_open(&a,CP_REGIONAL);
    struct du_event regional={.type=DU_EV_ACTIVATE,.id=1802}; setting_event(&regional);
    assert(saves==writes && applies==notifications);
    cp_detach(&a);
    /* A failed first read leaves a usable UI but cannot authorize defaults. */
    attach(CP_TASKBAR); setting_click(1960); assert(saves==writes);
    /* fx-cpfunc: the failed Apply kept the staged edit; Apply again once the file is readable. */
    assert(!du_get(&u,CP_APPLY)->disabled && strstr(du_get(&u,3)->text,"could not be read"));
    load_error=0; apply_preferences(); assert(saves==writes+1);
    cfg_defaults(&parsed); cfg_parse(&parsed,saved,saved_n);
    assert(parsed.display_mode==prior.display_mode && !strcmp(parsed.wallpaper,prior.wallpaper) && strstr(parsed.extra,"audit_unknown=keep"));
    /* Disappearance after a known snapshot is not first boot. */
    saved_n=0; writes=saves; setting_click(1960); assert(saves==writes);
    cp_detach(&a);
    attach(CP_TASKBAR); setting_click(1960); assert(saves==writes+1 && saved_n);
    cp_detach(&a); saved_n=0; saves=applies=0;
    puts("PASS Round 2 Control Panel: partial EIO preserves snapshot, merge/display saves stop, retry preserves unrelated keys, ENOENT only at first boot");
}
/* fx-shotfix1 item 7: a click gives a list the keyboard focus, a rebuild on the same page keeps it, the arrows move the
 * selection and a typed letter jumps to the first item starting with it (Windows 98 list box). */
static void list_focus(void)
{
    attach(CP_HOME);
    a.display_tab = CP_APPEARANCE; cp_open(&a, CP_DISPLAY); a.display_tab = CP_APPEARANCE; cp_open(&a, CP_DISPLAY);
    struct du_widget *scheme = du_get(&u, 4100);
    assert(scheme && scheme->kind == DU_LISTVIEW && scheme->count > 3);
    struct du_rect row = du_list_row(scheme, (unsigned)scheme->scroll + 1);
    at_click(&u, row.x + row.w / 2, row.y + row.h / 2);
    assert(du_focused(&u) == 4100);                       /* the click chose the list, not the Control Panel button */
    scheme = du_get(&u, 4100);
    unsigned before = scheme->active;
    at_tap(&u, DU_KEY_DOWN);
    scheme = du_get(&u, 4100);
    assert(du_focused(&u) == 4100 && scheme->active == before + 1);
    at_tap(&u, DU_KEY_UP);
    assert(du_get(&u, 4100)->active == before && du_focused(&u) == 4100);
    /* Type-ahead: "H" jumps to the first scheme starting with H, a second "H" within a second to the next one. */
    at_tap(&u, 0x23);
    scheme = du_get(&u, 4100);
    assert(scheme->items[scheme->active].text[0][0] == 'H' && du_focused(&u) == 4100);
    unsigned first = scheme->active;
    u.now += 3000000000ull;
    at_tap(&u, 0x23);
    scheme = du_get(&u, 4100);
    assert(scheme->items[scheme->active].text[0][0] == 'H' && scheme->active != first);
    /* Every selection callback rebuilds the page: the prefix and deadline must survive all four keys. */
    u.now += 3000000000ull;
    static const unsigned high_keys[] = {0x23, 0x17, 0x22, 0x23};
    for (unsigned k = 0; k < 4; k++) {
        u.now += 50000000ull;
        at_tap(&u, high_keys[k]);
        scheme = du_get(&u, 4100);
        assert(du_focused(&u) == 4100 && scheme->find_len == k + 1 && scheme->find_ns == u.now);
        assert(!memcmp(scheme->find, "high", k + 1));
        assert(!strncmp(scheme->items[scheme->active].text[0], "High", k + 1));
    }
    cp_open(&a, CP_DESKTOP_THEMES);
    assert(!du_get(&u, 4100)->find_len);   /* the same list ID on another tab starts fresh */
    a.display_tab = CP_APPEARANCE; cp_open(&a, CP_DISPLAY);
    assert(!du_get(&u, 4100)->find_len);   /* a different tab starts a fresh search */
    cp_detach(&a); du_release(&u);
    /* The other Control Panel lists (resolution, colours, wallpaper) take the focus the same way. */
    attach(CP_HOME);
    a.display_tab = CP_SCREEN_SETTINGS; cp_open(&a, CP_DISPLAY); a.display_tab = CP_SCREEN_SETTINGS; cp_open(&a, CP_DISPLAY);
    for (unsigned i = 0; i < u.count; i++) if (u.widgets[i].kind == DU_LISTVIEW && !u.widgets[i].hidden && !u.widgets[i].disabled && u.widgets[i].count) {
        int id = u.widgets[i].id; struct du_rect r = du_list_row(&u.widgets[i], (unsigned)u.widgets[i].scroll);
        du_focus(&u, CP_CANCEL); at_click(&u, r.x + r.w / 2, r.y + r.h / 2);
        assert(du_focused(&u) == id);
    }
    cp_detach(&a); du_release(&u);
}
/* The native toolkit controls carry the actual PE manager inventory. */
static struct cpc_request codec_request_fixture;
static struct cpc_result codec_result_fixture;
static int codec_pending_fixture,codec_ready_fixture;
static int codec_begin_fixture(void *ctx,const struct cpc_request *q)
{ (void)ctx;assert(!codec_pending_fixture);codec_pending_fixture=1;codec_ready_fixture=0;codec_request_fixture=*q;return 0; }
static int codec_poll_fixture(void *ctx,struct cpc_result *out)
{ (void)ctx;if(!codec_pending_fixture || !codec_ready_fixture)return 0;*out=codec_result_fixture;codec_pending_fixture=0;return 1; }
static void codec_fixture_list(void)
{
    codec_result_fixture=(struct cpc_result){.count=2};
    codec_result_fixture.rows[0]=(struct cpc_row){.kind=CPC_AUDIO,.flags=CPC_BUILTIN,.name="System PCM",.path="msacm32.dll"};
    codec_result_fixture.rows[1]=(struct cpc_row){.kind=CPC_VIDEO,.flags=CPC_CONFIGURABLE,.handler=0x54534554,.identity=123,.name="Authored codec",.alias="vidc.TEST",.path="C:\\Codecs\\peer.dll"};
    codec_ready_fixture=1;
}
static void multimedia_codecs(void)
{
    attach(CP_MULTIMEDIA);a.host.codec_begin=codec_begin_fixture;a.host.codec_poll=codec_poll_fixture;
    struct du_widget *advanced=find(DU_BUTTON,"Advanced...");assert(advanced);setting_click(advanced->id);
    int id=du_dialog_id(&u);assert(id);du_dialog_close(&u);power_emit(DU_EV_DIALOG,id,1,NULL);
    assert(a.codec_open && a.codec_busy && codec_request_fixture.operation==CPC_LIST);
    cp_jobs_poll(&a);assert(a.codec_busy);codec_fixture_list();cp_jobs_poll(&a);
    assert(!a.codec_busy && a.codec_catalog.count==2 && du_get(&u,9400)->count==2);
    assert(du_get(&u,9402)->disabled && du_get(&u,9404)->disabled);
    power_emit(DU_EV_SELECT,9400,1,NULL);assert(a.codec_selected==1 && !du_get(&u,9402)->disabled && !du_get(&u,9404)->disabled);
    setting_click(9401);assert(du_dialog_id(&u)==9411);du_dialog_close(&u);
    power_emit(DU_EV_OPEN,9400,1,NULL);assert(du_dialog_id(&u)==9411);du_dialog_close(&u);
    power_emit(DU_EV_DIALOG,9408,0,"BAD");assert(!u.dialog.kind && strstr(a.codec_note,"exactly four"));
    setting_click(9402);assert(a.codec_busy && codec_request_fixture.operation==CPC_CONFIGURE && codec_request_fixture.identity==123);
    codec_result_fixture=(struct cpc_result){0};codec_ready_fixture=1;cp_jobs_poll(&a);
    assert(du_dialog_id(&u)==9411 && !a.codec_busy && a.codec_refresh_needed);
    du_dialog_close(&u);cp_jobs_poll(&a);assert(a.codec_busy && codec_request_fixture.operation==CPC_LIST);codec_fixture_list();cp_jobs_poll(&a);
    setting_click(9404);assert(du_dialog_id(&u)==9410);du_dialog_close(&u);power_emit(DU_EV_DIALOG,9410,0,NULL);
    assert(codec_request_fixture.operation==CPC_REMOVE && codec_request_fixture.handler==0x54534554);
    codec_result_fixture=(struct cpc_result){.error=1223};codec_ready_fixture=1;cp_jobs_poll(&a);assert(!a.codec_busy && strstr(a.codec_note,"canceled"));du_dialog_close(&u);
    a.codec_install_kind=CPC_AUDIO;power_emit(DU_EV_DIALOG,9409,0,"/media/peer.acm");
    assert(codec_request_fixture.operation==CPC_INSTALL && codec_request_fixture.kind==CPC_AUDIO && !strcmp(codec_request_fixture.text,"/media/peer.acm"));
    setting_click(9406);assert(!a.codec_open && find(DU_BUTTON,"Sound Recorder"));
    codec_result_fixture=(struct cpc_result){.error=193};codec_ready_fixture=1;cp_jobs_poll(&a);assert(!a.codec_busy && !u.dialog.kind);
    cp_detach(&a);du_release(&u);puts("PASS native Multimedia codecs: installed list, selection, properties, owner dialog request, registry install/remove requests, asynchronous adoption and page leave");
}
/* fx-notify section 7: Control Panel > Notifications. The page shows the
 * desktop.cfg keys, each change merges only them and asks the desktop to
 * reload (live), a selection writes nothing, and a mute added by the
 * desktop's right-click can be removed. CIUKI_NOTIFY_FRAMES=<dir> keeps the
 * render for review. */
static void notifications_page(void)
{
    assert(cp_page_index("notifications")==CP_NOTIFICATIONS);
    unsigned listed=0; for (unsigned k=0;k<CP_APPLETS;k++) listed+=cp_applets[k].page==CP_NOTIFICATIONS && cp_applets[k].category==CP_CAT_APPEARANCE;
    assert(listed==1);
    /* The desktop saved two right-click mutes. */
    static struct ciuki_settings seed; cfg_defaults(&seed);
    snprintf(seed.notify_mute[0],sizeof(seed.notify_mute[0]),"NetSurf"); snprintf(seed.notify_mute[1],sizeof(seed.notify_mute[1]),"Volume Control");
    saved_n=cfg_format(&seed,saved,sizeof(saved)); assert(saved_n && strstr(saved,"notify_mute=NetSurf|Volume Control\n"));
    attach(CP_HOME);
    unsigned before=saves, applied=applies;
    cp_open(&a,CP_NOTIFICATIONS); render_settled(&u);
    assert(saves==before);   /* opening the page writes nothing */
    struct du_widget *show=du_get(&u,8960), *sounds=du_get(&u,8961), *dnd=du_get(&u,8962), *list=du_get(&u,8963), *unmute=du_get(&u,8964);
    assert(show && sounds && dnd && list && unmute);
    assert(show->value && sounds->value && dnd->value && list->count==2 && !strcmp(list->items[0].text[0],"NetSurf") && !unmute->disabled);
    at_save(getenv("CIUKI_NOTIFY_FRAMES"),"control-notifications",&u);
    /* Selecting a row writes nothing. */
    at_click(&u,list->box.x+40,list->box.y+list->box.h/2-6); assert(saves==before);
    /* Do not disturb off: one save of notify_fullscreen=1, then a live reload. */
    setting_click(8962); assert(saves==before+1 && applies==applied+1 && strstr(saved,"notify_fullscreen=1\n"));
    assert(!du_get(&u,8962)->value);
    /* Sounds off, then notifications off (which greys the two options). */
    setting_click(8961); assert(saves==before+2 && strstr(saved,"notify_sounds=0\n"));
    setting_click(8960); assert(saves==before+3 && strstr(saved,"notify_show=0\n") && du_get(&u,8961)->disabled && du_get(&u,8962)->disabled);
    setting_click(8960); assert(saves==before+4 && !strstr(saved,"notify_show=0"));
    /* "Show again" removes the selected application; the other stays. */
    a.nf_selected=0; setting_click(8964);
    assert(saves==before+5 && strstr(saved,"notify_mute=Volume Control\n") && !strstr(saved,"NetSurf") && du_get(&u,8963)->count==1);
    setting_click(8964); assert(saves==before+6 && !strstr(saved,"notify_mute") && du_get(&u,8964)->disabled);
    /* The other settings survive the merges. */
    assert(strstr(saved,"theme=") && strstr(saved,"taskbar_clock="));
    static struct ciuki_settings back; cfg_defaults(&back); assert(cfg_parse(&back,saved,saved_n)>=0);
    assert(back.notify_silent && back.notify_fullscreen && !back.notify_off && !back.notify_mute[0][0]);
    cp_detach(&a); saved_n=0;
    puts("PASS fx-notify Control Panel Notifications: shows the keys, saves only on change with a live reload, removes right-click mutes");
}
int main(int argc, char **argv)
{
    if(argc==2 && !strcmp(argv[1],"--internet-only")) { setvbuf(stdout,NULL,_IONBF,0);internet_page();return 0; }
    if(argc>=2 && !strcmp(argv[1],"--internet-nw5")) { setvbuf(stdout,NULL,_IONBF,0);internet_nw5_page(argc==3?argv[2]:NULL);return 0; }
    multimedia_codecs();
    users_controls();
    accounts_controls();   /* sec-user-04 */
    machine_power_buttons();   /* sec-k08 */
    assert(argc == 3 || argc == 4);
    FILE *f = fopen(argv[1], "rb"); assert(f && fread(portrait, 4, 256 * 256, f) == 256 * 256); fclose(f);
    folder = argv[2];
    failed_snapshot_reads();
    const char *renders = argc == 4 ? argv[3] : NULL;

    creation_keyboard();
    notifications_page();   /* fx-notify */
    list_focus();
    joystick_page();
    programs_page();
    setup_page();
    power_page();
    power_policy_page(); power_brightness_page();   /* fx-powerdisp */
    /* No desktop.cfg yet: the defaults, Ciuk2 filled. */
    attach(CP_DISPLAY);
    assert(!strcmp(a.cfg.theme, "Ciuki Blue") && !strcmp(desk_theme->name, "Ciuki Blue"));
    for (int k = 0; k < CFG_THEMES; k++) assert(a.theme_items[k].selected == (k == cfg_theme_index("Ciuki Blue")));
    assert(a.cfg.wallpaper_mode == CFG_WALL_FILL && !strcmp(a.cfg.wallpaper, "/system/wallpapers/Ciuk2.png"));
    struct du_widget *list = NULL;
    for (unsigned i = 0; i < u.count; i++) if (u.widgets[i].kind == DU_LISTVIEW && u.widgets[i].count == 2 + DESK_BUILTIN_WALLPAPERS + 3) list = &u.widgets[i];
    assert(list && !strcmp(list->items[list->active].text[0], "Ciuk2.png") && list->items[list->active].selected);
    check_marked(CFG_WALL_FILL);

    /* Layout: the label, then two rows of three 68 px buttons under the 208 px
     * monitor (x 24..232, y 44..215), clear of every other Display widget. */
    struct du_widget *label = find(DU_LABEL, "Position:"), *tabs = NULL;
    assert(label && !label->hidden);
    for (unsigned i = 0; i < u.count; i++) if (u.widgets[i].kind == DU_TABS) tabs = &u.widgets[i];
    assert(tabs);
    struct du_rect monitor = {24, 44, 208, 172}, column = {24, 216, 208, CP_HEIGHT - 62 + 8 - 216};
    for (int k = 0; k < 5; k++) {
        struct du_widget *b = find(DU_BUTTON, labels[k]);
        assert(b && !b->hidden && !b->disabled && b->box.w == 68 && b->box.h == 22);
        assert(b->box.x == 24 + k % 3 * 70 && b->box.y == 240 + k / 3 * 24);
        assert(inside(b->box, column) && du_text_width(labels[k]) + 8 <= b->box.w);
        assert(b->box.y > label->box.y + label->box.h - 1);
        if (k) assert(b->id == find(DU_BUTTON, labels[k - 1])->id + 1);
    }
    unsigned visible = 0;
    for (unsigned i = 0; i < u.count; i++) {
        struct du_widget *p = &u.widgets[i];
        if (p->hidden || p->kind == DU_TABS) continue;
        visible++;
        if (p->box.y + p->box.h <= tabs->box.y + tabs->box.h) {   /* inside the tab sheet (the status line and Close are below it) */
            assert(inside(p->box, tabs->box) && !overlap(p->box, monitor));
        }
        for (unsigned j = i + 1; j < u.count; j++) {
            struct du_widget *q = &u.widgets[j];
            if (!q->hidden && q->kind != DU_TABS) assert(!overlap(p->box, q->box));
        }
    }
    assert(visible >= 5 + 6 + 7);

    render_settled(&u);
    check_preview();
    assert(!preview_band());
    at_save(renders, "control-display-fill", &u);

    /* Each button saves its desktop.cfg name, applies, marks itself and
     * rebuilds the preview with that mode. */
    for (int k = 0; k < 5; k++) {
        unsigned s0 = saves, a0 = applies, d0 = decodes;
        setting_click( find(DU_BUTTON, labels[k])->id);
        assert(a.cfg.wallpaper_mode == modes[k] && saves == s0 && applies == a0);
        setting_click(CP_APPLY);
        assert(saves==s0+1 && applies==a0+1);
        char line[64]; snprintf(line, sizeof(line), "\nwallpaper_mode=%s\n", cfg_mode_names[modes[k]]);
        assert(strstr(saved, line) && strstr(saved, "\nwallpaper=/system/wallpapers/Ciuk2.png\n"));
        /* fx-cpfunc: Apply commits (PSN_APPLY); Cancel discards only edits made after the last Apply
         * (PSN_RESET), so the status no longer promises that Cancel undoes an applied mode. The
         * preview-then-Cancel restore is covered before Apply in control_preferences_test.c. */
        assert(find(DU_LABEL,"Display settings saved and applied."));
        check_marked(modes[k]);
        assert(!a.preview_valid);
        render_settled(&u);
        assert(decodes == d0);   /* a mode change reuses the decoded image cached per path */
        check_preview();
        assert(preview_band() == (modes[k] == CFG_WALL_FIT));
        if (modes[k] == CFG_WALL_FIT) at_save(renders, "control-display-fit", &u);
    }
    static struct ciuki_settings parsed;
    cfg_defaults(&parsed); parsed.wallpaper_mode = CFG_WALL_CENTER;
    assert(!cfg_parse(&parsed, saved, saved_n) && parsed.wallpaper_mode == CFG_WALL_FILL);

    cp_detach(&a);
    /* Other pages hide the buttons. */
    attach(CP_MOUSE);
    for (int k = 0; k < 5; k++) assert(!find(DU_BUTTON, labels[k]));
    /* Win98 look: value sliders are trackbars; Mouse Properties shows its
     * two tabs, Buttons and Motion and Pointers (WM-21). */
    {
        unsigned tracks = 0, scrolls = 0, tabs = 0;
        for (unsigned i = 0; i < u.count; i++) { tracks += u.widgets[i].kind == DU_TRACKBAR; scrolls += u.widgets[i].kind == DU_SCROLLBAR; }
        for (unsigned i = 0; i < u.count; i++) if (u.widgets[i].kind == DU_TABS) tabs += !u.widgets[i].hidden && u.widgets[i].count == 2;
        assert(tracks == 4 && !scrolls && tabs == 1);
    }
    render_settled(&u); at_save(renders, "control-mouse", &u);
    /* WM-21: the Pointers tab, Windows 98's scheme list above the roles. */
    { struct du_event pointers={.type=DU_EV_SELECT,.id=1,.index=1}; setting_event(&pointers); }
    assert(find(DU_BUTTON,"Save As...") && find(DU_BUTTON,"Browse...") && find(DU_BUTTON,"Delete")->disabled);
    render_settled(&u); at_save(renders, "control-mouse-pointers", &u);
    cp_detach(&a);
    attach(CP_KEYBOARD);
    {
        struct du_widget *choice=NULL,*switches=NULL;
        for(unsigned i=0;i<u.count;i++)if(u.widgets[i].kind==DU_COMBO) {
            if(u.widgets[i].count==CFG_KEYS_COUNT)choice=&u.widgets[i];
            if(u.widgets[i].count==3)switches=&u.widgets[i];
        }
        assert(choice && switches);
        struct du_event e={.type=DU_EV_SELECT,.id=choice->id,.index=CFG_KEYS_DE};
        setting_event(&e);
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(DU_BUTTON,"&Add")->id};setting_event(&e);
        assert(a.key_count==3 && (a.cfg.keyboard_mask&(1u<<CFG_KEYS_DE)));
        e.id=find(DU_BUTTON,"Set as &Default")->id;setting_event(&e);
        assert(a.cfg.keyboard==CFG_KEYS_DE && a.cfg.keyboard_default==CFG_KEYS_DE);
        e=(struct du_event){.type=DU_EV_SELECT,.id=choice->id,.index=CFG_KEYS_US_INTL};setting_event(&e);
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(DU_BUTTON,"&Properties")->id};setting_event(&e);
        assert(a.cfg.keyboard==CFG_KEYS_US_INTL && a.cfg.keyboard_default==CFG_KEYS_US_INTL);
        assert(!(a.cfg.keyboard_mask&(1u<<CFG_KEYS_DE)));
        e=(struct du_event){.type=DU_EV_SELECT,.id=switches->id,.index=CFG_SWITCH_CTRL_SHIFT};setting_event(&e);
        cfg_defaults(&parsed);assert(!cfg_parse(&parsed,saved,saved_n));
        assert(parsed.layout_switch==CFG_SWITCH_CTRL_SHIFT && parsed.keyboard_default==CFG_KEYS_US_INTL);
        e=(struct du_event){.type=DU_EV_SELECT,.id=switches->id,.index=CFG_SWITCH_NONE};setting_event(&e);
        assert(!a.cfg.layout_switch && a.cfg.language_indicator);
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(DU_BUTTON,"&Remove")->id};setting_event(&e);
        assert(a.key_count==2 && a.cfg.keyboard_default!=CFG_KEYS_US_INTL);
        assert(a.cfg.keyboard_mask==3);
        puts("PASS fx-layouts Language page: Add, Remove, Properties, Set as Default, switch and persisted preferences");
    }
    render_settled(&u); at_save(renders, "control-keyboard", &u); cp_detach(&a);
    attach(CP_KEYBOARD);
    {
        /* Another writer changes the user's default while this applet retains
         * its opening snapshot. Repeat speed only owns the repeat-speed key. */
        cfg_defaults(&parsed);assert(!cfg_parse(&parsed,saved,saved_n));
        parsed.keyboard=parsed.keyboard_default=CFG_KEYS_IT;
        saved_n=cfg_format(&parsed,saved,sizeof(saved));assert(saved_n);
        struct du_event e={.type=DU_EV_CHANGE,.id=1501,.index=17};
        setting_event(&e);
        cfg_defaults(&parsed);assert(!cfg_parse(&parsed,saved,saved_n));
        assert(parsed.keyboard_default==CFG_KEYS_IT && parsed.keyboard==CFG_KEYS_IT && parsed.repeat_speed==17);
        parsed.keyboard_mask|=1u<<CFG_KEYS_FR;
        saved_n=cfg_format(&parsed,saved,sizeof(saved));assert(saved_n);
        struct du_widget *choice=NULL;
        for(unsigned k=0;k<u.count;k++)if(u.widgets[k].kind==DU_COMBO && u.widgets[k].count==CFG_KEYS_COUNT)choice=&u.widgets[k];
        assert(choice);
        e=(struct du_event){.type=DU_EV_SELECT,.id=choice->id,.index=CFG_KEYS_DE};setting_event(&e);
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=find(DU_BUTTON,"&Add")->id};setting_event(&e);
        cfg_defaults(&parsed);assert(!cfg_parse(&parsed,saved,saved_n));
        assert((parsed.keyboard_mask&(1u<<CFG_KEYS_FR)) && (parsed.keyboard_mask&(1u<<CFG_KEYS_DE)) && parsed.keyboard_default==CFG_KEYS_IT);
        puts("PASS fx-kbdlayout stale Keyboard page: repeat-speed save preserves another writer's Italian default");
    }
    cp_detach(&a);
    attach(CP_TASKBAR);
    {
        unsigned tabs = 0, visible = 0;
        for (unsigned i = 0; i < u.count; i++) if (u.widgets[i].kind == DU_TABS) { tabs++; visible += !u.widgets[i].hidden && u.widgets[i].count == 2; }
        assert(tabs == 1 && visible == 1);   /* the two taskbar tabs sit on the sheet, not in a second tab control */
    }
    render_settled(&u); at_save(renders, "control-taskbar", &u); cp_detach(&a);
    /* The category home has icon/description tiles, a setting count and no Close button. */
    attach(CP_HOME);
    {
        struct du_widget *grid = NULL, *status = NULL;
        for (unsigned i = 0; i < u.count; i++) {
            if (u.widgets[i].kind == DU_LISTVIEW) grid = &u.widgets[i];
            if (u.widgets[i].kind == DU_STATUS) status = &u.widgets[i];
        }
        assert(grid && grid->view == DU_TILES && grid->count && grid->items[0].icon32 && status);
        char want[32]; snprintf(want, sizeof(want), grid->count==1 ? "%u setting" : "%u settings", grid->count);
        assert(!strcmp(status->text, want) && !find(DU_BUTTON, "Close"));
    }
    render_settled(&u); at_save(renders, "control-home", &u);
    cp_detach(&a);

    /* A file written before fill keeps its mode; Ciuk1 is selected. */
    static const char old[] = "version=1\ntheme=Classic 98\nwallpaper=/system/wallpapers/Ciuk1.png\nwallpaper_mode=center\n";
    memcpy(saved, old, sizeof(old)); saved_n = sizeof(old) - 1;
    attach(CP_DISPLAY);
    assert(a.cfg.wallpaper_mode == CFG_WALL_CENTER && !strcmp(a.cfg.theme, "Ciuki Blue"));
    for (int k = 0; k < CFG_THEMES; k++) assert(a.theme_items[k].selected == (k == cfg_theme_index("Ciuki Blue")));
    check_marked(CFG_WALL_CENTER);
    for (int k = 0; k < 5; k++) assert(du_text_width(labels[k]) + 8 <= find(DU_BUTTON, labels[k])->box.w);
    render_settled(&u);
    check_preview();
    setting_click( find(DU_BUTTON, "Fill")->id);
    setting_click(CP_APPLY);
    assert(a.cfg.wallpaper_mode == CFG_WALL_FILL && strstr(saved, "\nwallpaper=/system/wallpapers/Ciuk1.png\nwallpaper_mode=fill\n"));
    render_settled(&u);
    check_preview();
    at_save(renders, "control-display-migrated-fill", &u);
    cp_detach(&a);
    /* Platinum remains a valid persisted choice, including its selection. */
    cfg_defaults(&parsed); strcpy(parsed.theme, "Platinum");
    saved_n = cfg_format(&parsed, saved, sizeof(saved)); assert(saved_n);
    attach(CP_DISPLAY);
    assert(!strcmp(a.cfg.theme, "Platinum") && !strcmp(desk_theme->name, "Platinum"));
    for (int k = 0; k < CFG_THEMES; k++) assert(a.theme_items[k].selected == (k == cfg_theme_index("Platinum")));
    cp_detach(&a);
    attach(CP_HOME);
    a.host.autoplay_list=autoplay_list; a.host.autoplay_forget=autoplay_forget;
    assert(cp_page_index("autoplay")==CP_AUTOPLAY); cp_open(&a,CP_AUTOPLAY);
    struct du_widget *choices=du_get(&u,950);
    assert(choices && choices->count==2 && !strcmp(choices->items[0].text[0],"Music stick") && !strcmp(choices->items[0].text[1],"Play music"));
    assert(!strcmp(choices->items[1].text[1],"Do nothing"));
    struct du_event selected={.type=DU_EV_SELECT,.id=950,.index=1}; setting_event(&selected);
    setting_click(951); assert(a.autoplay_count==1 && strstr(du_get(&u,3)->text,"ask every time"));
    autoplay_count=0; setting_click(952); assert(!a.autoplay_count && du_get(&u,951)->disabled);
    autoplay_error=1; setting_click(952); assert(strstr(du_get(&u,950)->text,"could not be read"));
    cp_detach(&a);
    /* F1-63's QMP case opens --panel=sounds, presses Tab twice and
     * Space. Verify the actual toolkit targets master Mute, not UI sounds. */
    mixer_volume=20;attach(CP_SOUNDS);a.host.apply=master_apply;
    assert(u.focus>=0 && !strcmp(u.widgets[u.focus].text,"Control Panel") && a.volume==20 && !a.muted);
    /* The two volume trackbars are now tab stops (Back, Close, Master volume, UI sounds volume, Mute). */
    for (unsigned i=0;i<5;i++) {
        at_tap(&u,DU_KEY_TAB);
        if (i==2) assert(u.focus>=0 && u.widgets[u.focus].kind==DU_TRACKBAR);
    }
    /* fx-cpfunc: Mute is a check box named "Mute all"; its state is the check mark. */
    assert(u.focus>=0 && u.widgets[u.focus].kind==DU_CHECKBOX && strstr(u.widgets[u.focus].text,"Mute all") && !u.widgets[u.focus].value);
    at_tap(&u,DU_KEY_SPACE);apply_preferences();assert(master_applies==1 && a.muted);
    cp_detach(&a);mixer_volume=70;
    attach(CP_HOME); cp_settings_saved(&a,EROFS);
    assert(u.dialog.kind==DU_DLG_MESSAGE && u.dialog.icon==DU_DLG_ICON_ERROR);
    assert(!strcmp(u.dialog.text,"Read-only file system (30)"));
    assert(!strcmp(du_get(&u,3)->text,"Read-only file system (30)"));
    du_dialog_close(&u); cp_detach(&a);
    /* A failed profile migration names the file once, including after a
     * second Apply. A successful save re-arms reporting for a new failure. */
    setenv("CIUKI_SETTINGS","/Windows/Profiles/Guest/Settings/desktop.cfg",1);
    attach(CP_HOME); cp_settings_saved(&a,EISDIR);
    assert(u.dialog.kind==DU_DLG_MESSAGE && strstr(u.dialog.text,"Guest/Settings/desktop.cfg"));
    du_dialog_close(&u); cp_settings_saved(&a,-EISDIR);
    assert(u.dialog.kind!=DU_DLG_MESSAGE && strstr(du_get(&u,3)->text,"desktop.cfg"));
    cp_settings_saved(&a,0); cp_settings_saved(&a,EISDIR);
    assert(u.dialog.kind==DU_DLG_MESSAGE);
    du_dialog_close(&u); cp_detach(&a); unsetenv("CIUKI_SETTINGS");
    /* Cancel preserves the last successful Apply and another window's keys. */
    cfg_defaults(&parsed); strcpy(parsed.wallpaper,"none"); parsed.wallpaper_mode=CFG_WALL_CENTER;
    saved_n=cfg_format(&parsed,saved,sizeof(saved)); attach(CP_DISPLAY);
    unsigned before=saves;
    setting_click(find(DU_BUTTON,"Fill")->id); assert(saves==before && a.display_dirty);
    setting_click(CP_APPLY); assert(saves==before+1 && !a.display_preview);
    static struct ciuki_settings concurrent;
    cfg_defaults(&concurrent); assert(!cfg_parse(&concurrent,saved,saved_n));
    concurrent.mouse_speed=9; concurrent.clock_seconds=1; strcpy(concurrent.extra,"future_setting=preserved\n");
    saved_n=cfg_format(&concurrent,saved,sizeof(saved));
    assert(cp_close(&a) && a.quit && !a.display_session);
    cfg_defaults(&parsed); assert(!cfg_parse(&parsed,saved,saved_n));
    assert(parsed.wallpaper_mode==CFG_WALL_FILL && parsed.mouse_speed==9 && parsed.clock_seconds==1 && strstr(parsed.extra,"future_setting=preserved"));
    cp_detach(&a);
    /* OK waits for durable completion; detach must keep the accepted values. */
    attach(CP_DISPLAY); a.host.save_async=1; before=saves;
    setting_click(find(DU_BUTTON,"Tile")->id); setting_click(CP_OK);
    assert(a.display_write && !a.quit && saves==before+1);
    cp_settings_saved(&a,0); assert(a.quit && !a.display_session);
    cp_detach(&a); assert(saves==before+1);
    /* Caption close while Apply is saving waits, then keeps that Apply. */
    attach(CP_DISPLAY); a.host.save_async=1;
    setting_click(find(DU_BUTTON,"Fit")->id); setting_click(CP_APPLY);
    setting_click(CP_CANCEL); assert(a.close_pending && !a.quit);
    cp_settings_saved(&a,0); cp_tick(&a);
    assert(!a.display_write && a.quit && !a.display_session);
    cfg_defaults(&parsed); assert(!cfg_parse(&parsed,saved,saved_n) && parsed.wallpaper_mode==CFG_WALL_FIT); cp_detach(&a);
    /* An asynchronous failure keeps the window open with a retryable draft. */
    attach(CP_DISPLAY); a.host.save_async=1;
    setting_click(find(DU_BUTTON,"Center")->id); setting_click(CP_OK);
    cp_settings_saved(&a,EROFS); assert(!a.quit && !a.display_accept && a.display_dirty && a.display_session);
    du_dialog_close(&u); a.host.save_async=0; cp_close(&a); cp_detach(&a);
    regional_page();
    internet_page();
    attach(CP_DISPLAY);
    struct du_widget *browse=find(DU_BUTTON,"Browse..."); assert(browse);
    struct du_event choose={.type=DU_EV_ACTIVATE,.id=browse->id}; setting_event(&choose);
    assert(u.dialog.kind==DU_DLG_OPEN);
    int filter_seen=0;
    for(unsigned i=0;i<u.dialog.count;i++) {
        struct du_widget *w=&u.dialog.items[i];
        if(w->kind==DU_COMBO && w->count==5 && strstr(w->items[0].text[0],"Pictures")) {
            assert(strstr(w->items[0].text[0],"BMP") && strstr(w->items[0].text[0],"GIF"));filter_seen=1;
        }
    }
    assert(filter_seen);du_dialog_close(&u);
    struct du_event selected_wall={.type=DU_EV_DIALOG,.id=browse->id+1,.index=0,.text="/Documents/Desktop/Scene.png"};
    setting_event(&selected_wall);
    assert(!strcmp(a.cfg.wallpaper,"/Documents/Desktop/Scene.png") && a.display_dirty);
    unsigned browsed_count=a.wall_count;
    assert(browsed_count==4 && !strcmp(a.wall_names[3],selected_wall.text));
    struct du_widget *pictures=find(DU_LISTVIEW,"");
    /* The active row is the new external picture, after built-ins. */
    assert(pictures && pictures->active==2+DESK_BUILTIN_WALLPAPERS+3);
    setting_event(&selected_wall);assert(a.wall_count==browsed_count);
    unsigned old_saves=saves,old_applies=applies;
    u.event(&u,&(struct du_event){.type=DU_EV_ACTIVATE,.id=CP_OK},u.user);
    assert(saves==old_saves+1 && applies==old_applies+1);
    cp_detach(&a);attach(CP_DISPLAY);
    assert(!strcmp(a.cfg.wallpaper,selected_wall.text) && a.wall_count==4);
    assert(!strcmp(a.wall_names[3],selected_wall.text));
    a.display_dirty=0;
    static const char *const invalid_wall[]={"/Documents/Desktop/not-an-image.txt","/Documents/../Scene.png",
                                           "/Documents/./Scene.png","Scene.png"};
    for (unsigned k=0;k<sizeof(invalid_wall)/sizeof(*invalid_wall);k++) {
        selected_wall.text=invalid_wall[k]; setting_event(&selected_wall);
        assert(!a.display_dirty && !strcmp(a.cfg.wallpaper,"/Documents/Desktop/Scene.png"));
        assert(strstr(du_get(&u,3)->text,"Choose a BMP, PNG, JPEG or GIF"));
    }
    selected_wall.index=1;selected_wall.text="/Documents/Desktop/Cancelled.gif";
    setting_event(&selected_wall);assert(a.wall_count==4 && !a.display_dirty);
    selected_wall.index=0;selected_wall.text="/Documents/Desktop/Scene.GIF";
    setting_event(&selected_wall);assert(a.wall_count==5 && a.display_dirty);
    selected_wall.text="/Documents/Desktop/Scene.JPG"; setting_event(&selected_wall);
    assert(a.display_dirty && !strcmp(a.cfg.wallpaper,selected_wall.text));
    assert(!cp_wallpaper_set(&a,"/Documents/Desktop/Paint.bmp") && !strcmp(a.cfg.wallpaper,"/Documents/Desktop/Paint.bmp"));
    assert(cp_wallpaper_set(&a,"/Documents/Desktop/not-an-image.txt")==-EINVAL);
    old_saves=saves;old_applies=applies;save_error=1;
    assert(cp_wallpaper_set(&a,"/Documents/Desktop/Failed.bmp")==-EIO);
    assert(!strcmp(a.cfg.wallpaper,"/Documents/Desktop/Paint.bmp") && saves==old_saves && applies==old_applies);
    save_error=0;
    for(unsigned i=0;i<CP_WALLPAPERS+3;i++) {
        char next[CFG_PATH_MAX];snprintf(next,sizeof(next),"/Pictures/Browsed-%u.png",i);
        selected_wall.text=next;setting_event(&selected_wall);
    }
    assert(a.wall_count==CP_WALLPAPERS && !strcmp(a.wall_names[CP_WALLPAPERS-1],a.cfg.wallpaper));
    cp_assets_ready(&a);
    assert(a.wall_count==4 && !strcmp(a.wall_names[3],a.cfg.wallpaper));
    cp_close(&a); cp_detach(&a);
    cfg_defaults(&parsed); strcpy(parsed.wallpaper,"none"); saved_n=cfg_format(&parsed,saved,sizeof(saved));
    attach(CP_DISPLAY); assert(du_get(&u,CP_WALL_PATTERN)->count==DESK_WALL_PATTERNS);
    render_settled(&u); static uint32_t plain_preview[192*144]; memcpy(plain_preview,a.preview,sizeof(plain_preview));
    struct du_event pattern={.type=DU_EV_SELECT,.id=CP_WALL_PATTERN,.index=3}; setting_event(&pattern);
    assert(a.display_dirty && a.cfg.wallpaper_pattern==3); render_settled(&u);
    assert(a.preview_valid && memcmp(plain_preview,a.preview,sizeof(plain_preview))); setting_click(CP_APPLY);
    cfg_defaults(&parsed); assert(!cfg_parse(&parsed,saved,saved_n) && parsed.wallpaper_pattern==3);
    assert(cp_close(&a)); cp_detach(&a);
    /* fx-cpfunc (PSN_APPLY/PSN_RESET): Cancel after Apply keeps what was applied; it discards only
     * edits made after the last Apply. */
    cfg_defaults(&parsed); assert(!cfg_parse(&parsed,saved,saved_n) && parsed.wallpaper_pattern==3);
    attach(CP_DISPLAY); { struct du_event none={.type=DU_EV_SELECT,.id=CP_WALL_PATTERN,.index=0}; setting_event(&none); }
    assert(a.cfg.wallpaper_pattern==0 && cp_close(&a)); cp_detach(&a);
    cfg_defaults(&parsed); assert(!cfg_parse(&parsed,saved,saved_n) && parsed.wallpaper_pattern==3);
    parsed.wallpaper_pattern=0; saved_n=cfg_format(&parsed,saved,sizeof(saved));
    attach(CP_DISPLAY); setting_event(&pattern); setting_click(CP_OK); assert(a.quit); cp_detach(&a);
    cfg_defaults(&parsed); assert(!cfg_parse(&parsed,saved,saved_n) && parsed.wallpaper_pattern==3);
    puts("PASS Background Pattern: chooser, preview, Apply, Cancel restore and OK persistence");
    puts("PASS Display Properties: staged edits, preview/Cancel merge, durable OK, pending-close rollback and failed save");
    puts("PASS F1-63 Control Panel: two Tab presses and Space apply master preference 20/20/muted");
    printf("PASS control display: five positions, layout, desktop.cfg modes, preview\n");
    return 0;
}
