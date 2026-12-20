/* SPDX-License-Identifier: MIT
 * fx-cpia: production navigation, search, ownership and staged persistence. */
#include "control.h"
#include "acc_test.h"
#include "display_fixture.h"
#include <errno.h>
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char saved[CFG_TEXT_MAX];
static size_t saved_n;
static unsigned writes;
static int launched;
static int load(void *ctx,char *out,size_t cap,size_t *n)
{ (void)ctx;assert(saved_n<=cap);memcpy(out,saved,saved_n);*n=saved_n;return 0; }
static int save(void *ctx,const char *text,size_t n)
{ (void)ctx;assert(n<sizeof(saved));memcpy(saved,text,n);saved[n]=0;saved_n=n;writes++;return 0; }
static int display(void *ctx,struct ciuki_display_info *out)
{ (void)ctx;display_fixture(out);return 0; }
static int launch(void *ctx,int page) { (void)ctx;launched=page;return 0; }
static void post(enum du_event_type type,int id,int index)
{ du_post(&ui,type,id,index); }
static struct du_widget *applet_list(void)
{
    for(unsigned k=0;k<ui.count;k++)if(ui.widgets[k].kind==DU_LISTVIEW)return &ui.widgets[k];
    assert(!"applet list");return NULL;
}
static void query(const char *text)
{
    du_set_text(du_get(&ui,CP_HOME_SEARCH),text);post(DU_EV_CHANGE,CP_HOME_SEARCH,0);
    assert(!strcmp(app.search,text));
    const struct du_widget *tree=du_get(&ui,CP_CATEGORY);
    assert(tree && tree->selection_external);
    assert(tree->active==(text[0] ? tree->count : (unsigned)app.category));
    for(unsigned k=0;k<tree->count;k++)
        assert(!!tree->items[k].selected==(!text[0] && (int)k==app.category));
}
static int result(int page)
{
    struct du_widget *list=applet_list();
    for(unsigned k=0;k<list->count;k++)if(app.applet_pages[k]==page)return (int)k;
    return -1;
}
int main(void)
{
    static struct ciuki_settings cfg;cfg_defaults(&cfg);
    strcpy(cfg.extra,"unrelated_owner=retained\n");saved_n=cfg_format(&cfg,saved,sizeof(saved));assert(saved_n);
    app.host=(struct cp_host){.load=load,.save=save,.display=display,.open_applet=launch};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;assert(!cp_attach(&app,&ui,CP_HOME));
    unsigned seen[CP_PAGES]={0};
    /* Every applet has its own subject, including results spanning categories. */
    for(unsigned k=0;k<CP_APPLETS;k++) for(unsigned j=0;j<k;j++) {
        assert(strcmp(cp_applets[k].icon,cp_applets[j].icon));
        const uint32_t *left=du_icon_argb(du_icon_name(cp_applets[k].icon),32);
        const uint32_t *right=du_icon_argb(du_icon_name(cp_applets[j].icon),32);
        assert(left && right && memcmp(left,right,32*32*sizeof(*left)));
    }
    for(int category=0;category<CP_CATEGORIES;category++) {
        post(DU_EV_SELECT,CP_CATEGORY,category);
        struct du_widget *list=applet_list();assert(list->view==DU_TILES && list->count);
        for(unsigned k=0;k<list->count;k++) {
            int page=app.applet_pages[k];assert(page>=0 && page<CP_PAGES);seen[page]++;
            assert(app.applet_items[k].text[0][0] && app.applet_items[k].text[1][0]);
            assert(app.applet_items[k].icon32);
            int tile_width,tile_height;assert(!du_list_cell(list,&tile_width,&tile_height));
            assert(du_text_width(app.applet_items[k].text[0])<=tile_width-44);
            assert(du_text_width(app.applet_items[k].text[1])<=tile_width-44);
        }
    }
    for(unsigned k=0;k<CP_APPLETS;k++)assert(seen[cp_applets[k].page]==1);
    cp_open(&app,CP_PERFORMANCE);assert(app.page==CP_SYSTEM && app.system_tab==4);
    assert(!strcmp(cp_window_title(&app),"Performance") && strstr(app.breadcrumb,"System and Maintenance > Performance"));
    cp_open(&app,CP_HOME);cp_open(&app,CP_SYSTEM);assert(app.system_tab==0);
    struct du_widget *system_tabs=NULL;
    for(unsigned k=0;k<ui.count;k++) if(ui.widgets[k].kind==DU_TABS) system_tabs=&ui.widgets[k];
    assert(system_tabs && system_tabs->count==7);
    post(DU_EV_SELECT,system_tabs->id,6);assert(app.system_tab==6 && du_get(&ui,CP_STARTUP_LIST));
    /* cpaudit: Default Programs is its own applet, no longer an Internet Options tab. */
    cp_open(&app,CP_DEFAULT_PROGRAMS);assert(app.page==CP_DEFAULT_PROGRAMS && du_get(&ui,DP_CHOICE0));
    assert(!strcmp(cp_window_title(&app),"Default Programs") && strstr(app.breadcrumb,"Programs > Default Programs"));
    cp_open(&app,CP_ACCESS_WIZARD);assert(app.page==CP_ACCESS && app.ac_view!=0);
    assert(!strcmp(cp_window_title(&app),"Accessibility Wizard") && strstr(app.breadcrumb,"Accessibility > Accessibility Wizard"));
    cp_open(&app,CP_KEYBOARD);assert(!strcmp(cp_window_title(&app),"Keyboard Properties"));
    cp_open(&app,CP_MOUSE);assert(!strcmp(cp_window_title(&app),"Mouse Properties"));
    cp_open(&app,CP_HOME);post(DU_EV_SELECT,CP_CATEGORY,CP_CAT_SYSTEM);
    /* Filtering keeps the edit instance, cursor and its production Undo state. */
    query("repeat");struct du_widget *search=du_get(&ui,CP_HOME_SEARCH);du_focus(&ui,CP_HOME_SEARCH);
    search->cursor=search->anchor=2;at_tap(&ui,0x1e /* A */);
    assert(!strcmp(app.search,"reapeat") && du_get(&ui,CP_HOME_SEARCH)==search && search->cursor==3);
    at_chord(&ui,DU_KEY_LCTRL,0x2c /* Z */);assert(!strcmp(app.search,"repeat"));
    query("ripetizione");assert(result(CP_KEYBOARD)>=0);
    query("Choose a cursor");assert(result(CP_MOUSE)>=0);
    query("REPEAT");assert(result(CP_KEYBOARD)>=0);
    query("SoundFonts");assert(result(CP_MULTIMEDIA)>=0);
    query("Time Zone");assert(result(CP_DATETIME)>=0);
    query("fuso");assert(result(CP_DATETIME)>=0);
    query("web content");int web=result(CP_DESKTOP_WEB);assert(web>=0 && result(CP_DISPLAY)<0);
    struct du_widget *list=applet_list();post(DU_EV_OPEN,list->id,web);
    assert(app.page==CP_DESKTOP_WEB && app.display_tab==CP_WEB && app.display_session);
    assert(du_get(&ui,CP_BREADCRUMB) && strstr(app.breadcrumb,"Internet Options"));
    post(DU_EV_ACTIVATE,CP_WEB_ENABLE,0);assert(app.display_dirty && !writes);
    cp_open(&app,CP_HOME);assert(!writes && !app.cfg.web_enabled && !strcmp(app.search,"web content"));
    assert(app.category==CP_CAT_SYSTEM);
    query("no-setting-has-this-name");assert(!applet_list()->count);
    query("");
    assert(app.category==CP_CAT_SYSTEM && result(CP_DEVICES)>=0 && result(CP_DRIVERS)>=0 && result(CP_PERFORMANCE)>=0);
    query("Virtual Memory");assert(result(CP_PERFORMANCE)>=0);
    /* Search matches words across an applet's index. Add Hardware now has
     * both virtual-adapter and out-of-memory labels; use the virtual-memory
     * dialog's size label to test ownership with distinctive words. */
    query("minimum and maximum sizes");
    assert(result(CP_PERFORMANCE)>=0 && result(CP_ADDHW)<0);
    query("Lettore musicale:");assert(result(CP_DEFAULT_PROGRAMS)>=0 && result(CP_INTERNET)<0);
    query("File Types / Open With");assert(result(CP_INTERNET)>=0);
    query("");
    cp_open(&app,CP_DISPLAY);struct du_widget *tabs=du_get(&ui,CP_DISPLAY_TABS_ID);assert(tabs && tabs->count==4);
    assert(!strcmp(cp_window_title(&app),"Display Properties"));
    assert(strstr(app.breadcrumb," > Display") && !strstr(app.breadcrumb,"Properties"));
    post(DU_EV_SELECT,CP_DISPLAY_TABS_ID,CP_WEB);assert(app.display_tab==CP_BACKGROUND);
    cp_open(&app,CP_VISUAL_EFFECTS);assert(app.display_tab==CP_EFFECTS && app.display_session);
    assert(!du_get(&ui,CP_DISPLAY_TABS_ID)->count);
    struct du_widget *effect=NULL;
    for(unsigned k=0;k<ui.count;k++)if(ui.widgets[k].kind==DU_CHECKBOX){effect=&ui.widgets[k];break;}
    assert(effect);unsigned before=app.cfg.appearance.effects;
    post(DU_EV_CHANGE,effect->id,!effect->value);assert(app.cfg.appearance.effects!=before && !writes);
    post(DU_EV_ACTIVATE,CP_APPLY,0);assert(writes==1);
    cfg_defaults(&cfg);assert(!cfg_parse(&cfg,saved,saved_n));assert(cfg.appearance.effects==app.cfg.appearance.effects);
    assert(strstr(saved,"unrelated_owner=retained"));
    cp_open(&app,CP_DESKTOP_THEMES);assert(app.page==CP_DESKTOP_THEMES && app.display_tab==CP_THEMES);
    assert(app.display_session && !du_get(&ui,CP_DISPLAY_TABS_ID)->count);
    cp_settings_reload_result(&app,-EIO);
    assert(app.display_dirty && app.settings_reload_error==-EIO);
    cp_settings_reload_result(&app,0);
    cp_open(&app,CP_DESKTOP_WEB);post(DU_EV_ACTIVATE,CP_WEB_ENABLE,0);assert(writes==1);
    post(DU_EV_ACTIVATE,CP_APPLY,0);assert(writes==2);
    cfg_defaults(&cfg);assert(!cfg_parse(&cfg,saved,saved_n) && cfg.web_enabled);
    cp_open(&app,CP_INTERNET);post(DU_EV_ACTIVATE,CP_INTERNET_WEB,0);
    assert(launched==CP_DESKTOP_WEB && app.page==CP_INTERNET);
    cp_open(&app,CP_DESKTOP_WEB);post(DU_EV_ACTIVATE,CP_INTERNET_PARENT,0);assert(app.page==CP_INTERNET);
    cp_open(&app,CP_PRINTERS_PAGE);post(DU_EV_ACTIVATE,CP_PRINTERS_OPEN,0);assert(launched==CP_PRINTERS_PAGE);
    struct ciuki_message message;
    assert(!cp_applet_message(&message,1,CP_PRINTERS_PAGE));assert(desk_get32(message.data+8)==8 && !memcmp(message.data+12,"printers",8));
    assert(!cp_applet_message(&message,2,CP_DESKTOP_WEB));
    cp_open(&app,CP_HOME);post(DU_EV_SELECT,CP_CATEGORY,CP_CAT_PROGRAMS);post(DU_EV_ACTIVATE,CP_HOME_TASK1,0);
    assert(app.page==CP_UNINSTALL && app.setup_tab==1);
    cp_open(&app,CP_HOME);post(DU_EV_SELECT,CP_CATEGORY,CP_CAT_ACCESS);post(DU_EV_ACTIVATE,CP_HOME_TASK1,0);
    assert(app.page==CP_ACCESS && app.ac_tab==2);
    /* Exercise links through toolkit input, including cancelled pointer capture. */
    cp_open(&app,CP_HOME);post(DU_EV_SELECT,CP_CATEGORY,CP_CAT_APPEARANCE);
    struct du_widget *link=du_get(&ui,CP_HOME_TASK0);
    assert(link && link->kind==DU_CANVAS && link->pointer_cursor==DESK_CURSOR_HAND);
    int x=link->box.x+8,y=link->box.y+8;
    struct ciuki_input_event input={.type=CIUKI_INPUT_MOTION,.value=x,.value2=y};du_input(&ui,&input);
    assert(link->hot);
    input=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};du_input(&ui,&input);
    input=(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.value=0,.value2=0};du_input(&ui,&input);
    input=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=0};du_input(&ui,&input);
    assert(app.page==CP_HOME && !link->pressed && !link->hot);
    input=(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.value=x,.value2=y};du_input(&ui,&input);
    input=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=1};du_input(&ui,&input);
    input.value=0;du_input(&ui,&input);assert(app.page==CP_DESKTOP_THEMES);
    cp_open(&app,CP_HOME);du_focus(&ui,CP_HOME_TASK0);at_tap(&ui,DU_KEY_TAB);
    assert(du_focused(&ui)==CP_HOME_TASK1);
    at_tap(&ui,DU_KEY_ENTER);assert(app.page==CP_DISPLAY && app.display_tab==CP_BACKGROUND);
    cp_open(&app,CP_HOME);du_focus(&ui,CP_HOME_TASK0);at_tap(&ui,DU_KEY_SPACE);
    assert(app.page==CP_DESKTOP_THEMES);
    assert(cp_page_index("adapter")==CP_ADAPTER && cp_page_index("passwords")==CP_PASSWORDS && cp_page_index("autoplay")==CP_AUTOPLAY);
    cp_detach(&app);
    puts("PASS taxonomy: category ownership, bilingual setting search, tasks, aliases, breadcrumbs, launches, staged Apply/Cancel and unchanged keys");
    fflush(stdout);
    return 0;
}
