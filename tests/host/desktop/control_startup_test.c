/* SPDX-License-Identifier: MIT
 * fx-animfluid round 4: the Control Panel's deferred start (apps/control/app.c
 * cp_attach, cp_startup_step). A Home start builds and renders its first frame
 * without one host read (settings, device inventory, hardware profiles, sound
 * scheme, mixer) and without one icon file read; the loads then run one a
 * step, icons first, and the finished window is byte-identical to a complete
 * start. A navigation before they ran reads everything first. Production
 * app.c and toolkit; a fake host that counts its calls. Never guest evidence.
 *   control_startup_test [RENDER_DIR] */
#include "control.h"
#include "acc_test.h"
#include "display_fixture.h"
#include "device_fixture.h"
#include <errno.h>

enum { C_STATUS = 3 };   /* app.c: the status line under every page */
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT], first[CP_WIDTH*CP_HEIGHT], filled[CP_WIDTH*CP_HEIGHT], reference[CP_WIDTH*CP_HEIGHT];
static char saved[CFG_TEXT_MAX];
static size_t saved_n;
static unsigned loads, inventories, profiles, schemes, mixers, order[8], ordered;
static void called(unsigned *counter,unsigned step) { (*counter)++; if (ordered<8) order[ordered++]=step; }
static int load(void *ctx,char *out,size_t cap,size_t *n)
{ (void)ctx;called(&loads,CP_START_SETTINGS);assert(saved_n<=cap);memcpy(out,saved,saved_n);*n=saved_n;return 0; }
static int devices(void *ctx,struct ciuki_devices_info *out)
{ (void)ctx;called(&inventories,CP_START_INVENTORY);device_fixture(out);return 0; }
static int hw_load(void *ctx,char *text,size_t cap,size_t *n)
{ (void)ctx;(void)text;(void)cap;(void)n;called(&profiles,CP_START_HARDWARE);return -ENOENT; }
static int load_sounds(void *ctx,char *text,size_t cap,size_t *n)
{
    (void)ctx;called(&schemes,CP_START_SOUNDS);
    struct sound_scheme s;sound_defaults(&s);s.volume=35;*n=sound_format(&s,text,cap);return *n ? 0 : -1;
}
static int mixer(void *ctx,int *volume,int *muted)
{ (void)ctx;called(&mixers,CP_START_MIXER);*volume=70;*muted=0;return 0; }
static int display(void *ctx,struct ciuki_display_info *out)
{ (void)ctx;display_fixture(out);return 0; }
static unsigned host_calls(void) { return loads+inventories+profiles+schemes+mixers; }
static void attach(int page,int deferred)
{
    if (app.ui) cp_detach(&app);
    memset(&app,0,sizeof(app));
    loads=inventories=profiles=schemes=mixers=ordered=0;
    app.host=(struct cp_host){.load=load,.devices=devices,.hw_load=hw_load,.load_sounds=load_sounds,.mixer=mixer,
        .display=display,.deferred_start=deferred,.screen_w=1024,.screen_h=768};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;
    assert(!cp_attach(&app,&ui,page));
}
static void frame(uint32_t *out) { ui.dirty=1;du_render(&ui);memcpy(out,pixels,sizeof(pixels)); }
static unsigned differing(const uint32_t *a,const uint32_t *b)
{ unsigned n=0;for(size_t k=0;k<CP_WIDTH*CP_HEIGHT;k++)n+=a[k]!=b[k];return n; }
static void write_frame(const char *directory,const char *name,const uint32_t *image)
{
    if (!directory) return;
    char path[1024];snprintf(path,sizeof(path),"%s/%s.xrgb",directory,name);
    FILE *f=fopen(path,"wb");assert(f && fwrite(image,4,CP_WIDTH*CP_HEIGHT,f)==CP_WIDTH*CP_HEIGHT);assert(!fclose(f));
    snprintf(path,sizeof(path),"%s/%s.size",directory,name);
    f=fopen(path,"wb");assert(f);fprintf(f,"%d %d\n",CP_WIDTH,CP_HEIGHT);assert(!fclose(f));
}
static struct du_widget *applet_list(void)
{
    for(unsigned k=0;k<ui.count;k++)if(ui.widgets[k].kind==DU_LISTVIEW)return &ui.widgets[k];
    assert(!"applet list");return NULL;
}
int main(int argc,char **argv)
{
    const char *renders=argc>1 ? argv[1] : NULL;
    static struct ciuki_settings cfg;cfg_defaults(&cfg);
    saved_n=cfg_format(&cfg,saved,sizeof(saved));assert(saved_n);

    /* 1. The deferred Home start comes first in this process: the icon store
     * has not been opened, so its counters show what the first frame read. */
    struct du_icon_stats before,after;du_icon_snapshot(&before);
    attach(CP_HOME,1);
    assert(app.startup_deferred && cp_startup_pending(&app) && app.startup_pending==(1u<<CP_START_STEPS)-1u);
    assert(!host_calls());
    frame(first);
    du_icon_snapshot(&after);
    assert(!host_calls());                                  /* nothing read to build or to paint it */
    assert(after.read_requests==before.read_requests && after.decoded==before.decoded);
    struct du_widget *list=applet_list();
    assert(list->view==DU_TILES && list->count>=5);          /* the applet list is there, with its texts */
    for(unsigned k=0;k<list->count;k++) {
        assert(app.applet_items[k].text[0][0] && app.applet_items[k].text[1][0]);
        assert(!app.applet_items[k].icon16 && !app.applet_items[k].icon32);
    }
    const struct du_widget *tree=du_get(&ui,CP_CATEGORY);assert(tree && tree->count==CP_CATEGORIES);
    const struct du_widget *status=du_get(&ui,C_STATUS);assert(status && strstr(status->text,"setting"));
    char status_text[96];snprintf(status_text,sizeof(status_text),"%s",status->text);
    struct du_rect list_box=list->box,tree_box=tree->box;

    /* 2. First step: the icons, and only the icons. Same boxes, same texts. */
    assert(cp_startup_step(&app)==1 && !host_calls());
    du_icon_snapshot(&after);assert(after.read_requests>before.read_requests);
    list=applet_list();tree=du_get(&ui,CP_CATEGORY);
    assert(!memcmp(&list->box,&list_box,sizeof(list_box)) && !memcmp(&tree->box,&tree_box,sizeof(tree_box)));
    for(unsigned k=0;k<list->count;k++) assert(app.applet_items[k].icon16 && app.applet_items[k].icon32);
    for(int k=0;k<CP_CATEGORIES;k++) assert(app.category_items[k].icon16);
    assert(ui.dirty);
    frame(filled);
    unsigned icon_pixels=differing(first,filled);
    /* Eight 16-pixel category icons, two task arrows and the tiles' 32-pixel
     * icons at most: the first frame differs from the filled one in icon
     * pixels only (every tile and row keeps its place). */
    assert(icon_pixels>0 && icon_pixels<=(unsigned)(CP_CATEGORIES+2)*256u+list->count*1024u);

    /* 3. Then one host read a step, in the declared order. */
    assert(cp_startup_step(&app)==1 && loads==1 && host_calls()==1 && app.cfg_loaded);
    assert(cp_startup_step(&app)==1 && inventories==1 && host_calls()==2 && app.devices_ok);
    assert(cp_startup_step(&app)==1 && profiles==1 && host_calls()==3 && app.hp_ready);
    assert(cp_startup_step(&app)==1 && schemes==1 && host_calls()==4 && app.sounds.volume==35);
    assert(cp_startup_step(&app)==0 && mixers==1 && host_calls()==5 && app.mixer_ok && app.volume==70);
    assert(!cp_startup_pending(&app) && !app.startup_forced && !cp_startup_step(&app) && host_calls()==5);
    const unsigned expected[5]={CP_START_SETTINGS,CP_START_INVENTORY,CP_START_HARDWARE,CP_START_SOUNDS,CP_START_MIXER};
    assert(ordered==5 && !memcmp(order,expected,sizeof(expected)));
    status=du_get(&ui,C_STATUS);assert(status && !strcmp(status->text,status_text));   /* Home's own line, not the inventory's */
    static uint32_t done[CP_WIDTH*CP_HEIGHT];frame(done);
    assert(!differing(filled,done));                          /* the loads change no Home pixel */
    static struct ciuki_settings deferred_cfg;deferred_cfg=app.cfg;
    static struct sound_scheme deferred_sounds;deferred_sounds=app.sounds;

    /* 4. A complete start (hosts without deferred_start: every harness) is
     * unchanged, and the deferred one ends on the same pixels and state. */
    attach(CP_HOME,0);
    assert(!app.startup_deferred && !cp_startup_pending(&app) && host_calls()==5 && !cp_startup_step(&app));
    assert(ordered==5 && !memcmp(order,expected,sizeof(expected)));
    frame(reference);
    assert(!differing(reference,done));
    assert(!memcmp(&deferred_cfg,&app.cfg,sizeof(app.cfg)) && !memcmp(&deferred_sounds,&app.sounds,sizeof(app.sounds)));
    assert(app.devices_ok && app.mixer_ok && app.volume==70);
    write_frame(renders,"control-startup-first",first);
    write_frame(renders,"control-startup-filled",done);

    /* 5. A page opened before the loads ran reads everything first and is the
     * page a complete start shows. */
    static uint32_t page_deferred[CP_WIDTH*CP_HEIGHT],page_complete[CP_WIDTH*CP_HEIGHT];
    attach(CP_HOME,1);assert(!host_calls());
    cp_open(&app,CP_SOUNDS);
    assert(app.page==CP_SOUNDS && !cp_startup_pending(&app) && app.startup_forced && host_calls()>=5);
    assert(loads>=1 && inventories==1 && profiles==1 && schemes>=1 && mixers>=1);
    assert(!memcmp(order,expected,sizeof(expected)));
    frame(page_deferred);
    attach(CP_HOME,0);cp_open(&app,CP_SOUNDS);frame(page_complete);
    assert(!differing(page_deferred,page_complete));
    /* The category change and the search on a Home whose icons are still
     * pending keep working and read nothing. */
    attach(CP_HOME,1);
    du_post(&ui,DU_EV_SELECT,CP_CATEGORY,CP_CAT_SYSTEM);
    assert(app.category==CP_CAT_SYSTEM && !host_calls() && cp_startup_pending(&app));
    assert(cp_startup_step(&app)==1);
    list=applet_list();for(unsigned k=0;k<list->count;k++) assert(app.applet_items[k].icon32);
    /* A game's properties sheet (Start menu "Properties" of a game) too. */
    attach(CP_HOME,1);cp_game_open(&app,1);
    assert(!cp_startup_pending(&app) && app.startup_forced && loads>=1 && inventories>=1);

    /* 6. A start on any other page reads its state before the page, as before. */
    attach(CP_SOUNDS,1);
    assert(!app.startup_deferred && !cp_startup_pending(&app) && host_calls()>=5 && app.page==CP_SOUNDS);
    frame(page_deferred);assert(!differing(page_deferred,page_complete));

    /* 7. A profile whose theme is not the one the toolkit holds: the first
     * frame uses the toolkit's, the settings step switches, the end state is
     * the complete start's. */
    snprintf(cfg.theme,sizeof(cfg.theme),"%s",cfg_theme_names[0]);
    saved_n=cfg_format(&cfg,saved,sizeof(saved));assert(saved_n);
    attach(CP_HOME,0);frame(reference);
    char complete_theme[64];snprintf(complete_theme,sizeof(complete_theme),"%s",du_theme_name());
    assert(!du_theme_use(&ui,cfg_theme_names[1]));           /* the session's theme before this start */
    attach(CP_HOME,1);
    assert(!strcmp(du_theme_name(),cfg_theme_names[1]));
    while (cp_startup_step(&app)) {}
    assert(!strcmp(du_theme_name(),complete_theme));
    frame(done);assert(!differing(reference,done));
    cp_detach(&app);
    printf("PASS control startup: first frame host_calls=0 icon_reads=0; icons step fills %u px; "
           "5 loads in order; final frame equals the complete start\n",icon_pixels);
    return 0;
}
