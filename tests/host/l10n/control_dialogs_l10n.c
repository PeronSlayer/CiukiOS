#include "../desktop/present_stub.h"
#include "../desktop/tabnav_walk.h"
/* SPDX-License-Identifier: MIT
 * Instantiate the production form constructors even when a page's fixture
 * has no live device/provider to enable its Properties button. app.c is
 * compiled only here (the harness link omits its separate translation unit). */
#include "../../../apps/control/app.c"
#include "display_fixture.h"
#include "layout_audit.h"
#include <assert.h>

static struct cp_app fixture;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static int fixture_print(void *ctx,const char *title,const char *body,size_t bytes)
{ (void)ctx;(void)title;(void)body;(void)bytes;return 0; }
static int fixture_display(void *ctx,struct ciuki_display_info *info)
{(void)ctx;display_fixture(info);return 0;}
static void capture(const char *folder,const char *name)
{
#if defined(CIUKI_CPUI) && !defined(CIUKI_CPUI_BASELINE_BUILD)
    cpui_title=cp_window_title(&fixture);
#endif
    assert(ui.dialog.kind);
    la_prepare();
    ui.dirty=1;du_render(&ui);la_save(folder,name,pixels,CP_WIDTH,CP_HEIGHT);
    tabnav_walk(&ui,name);
    (void)la_audit(&ui,name,CP_WIDTH);
#ifdef CIUKI_CPUI
    cpui_dialog_pages(&ui,folder,name,pixels);
#endif
    du_dialog_close_all(&ui);
}
#include "control_display_states.inc"
#ifdef CIUKI_CPUI
static int review_power_caps(void *ctx) { (void)ctx;return CIUKI_POWER_CAN_HIBERNATE|CIUKI_POWER_CAN_STANDBY; }
static int review_power(void *ctx,struct ciuki_power_status *p)
{
    (void)ctx;*p=(struct ciuki_power_status){.version=CIUKI_POWER_VERSION,.size=sizeof(*p),
        .ac_online=1,.lid_open=1,.battery_count=1};
    p->batteries[0].present=1;p->batteries[0].remaining=75;p->batteries[0].full=100;return 0;
}
static void capture_page(const char *folder,const char *name)
{
#ifndef CIUKI_CPUI_BASELINE_BUILD
    cpui_title=cp_window_title(&fixture);
#endif
    if(fixture.page==CP_JOYSTICK && fixture.game_open) {
        const int ids[]={G_JOY,G_COM1,G_COM2,G_COM3,G_COM4,G_LPT,G_PORT};
        for(unsigned k=0;k<sizeof(ids)/sizeof(ids[0]);k++) {
            const struct du_widget *w=du_get(&ui,ids[k]);
            if(w && !w->hidden) assert(du_label_width(du_combo_text(w))+24<=w->box.w);
        }
    }
    la_prepare();ui.dirty=1;du_render(&ui);la_save(folder,name,pixels,CP_WIDTH,CP_HEIGHT);tabnav_walk(&ui,name);la_audit(&ui,name,CP_WIDTH);
}
static void extra_pages(const char *folder)
{
    cp_open(&fixture,CP_ACCESS);fixture.ac_view=AC_V_WIZARD;fixture.ac_wiz_options=15;
    for(int page=0;page<WZ_PAGES;page++) {
        fixture.ac_wiz_page=page;build(&fixture);char name[64];snprintf(name,sizeof(name),"access-wizard-page%d",page);capture_page(folder,name);
    }
    cp_open(&fixture,CP_ADDHW);
    for(int page=AW_WELCOME;page<=AW_DONE;page++) {
        fixture.aw.page=(enum aw_page)page;build(&fixture);char name[64];snprintf(name,sizeof(name),"hardware-wizard-page%d",page);capture_page(folder,name);
    }
    fixture.host.power_status=review_power;fixture.host.power_capabilities=review_power_caps;
    cp_open(&fixture,CP_POWER);
    for(int tab=0;tab<5;tab++) {
        fixture.pw_tab=tab;build(&fixture);char name[64];snprintf(name,sizeof(name),"power-battery-tab%d",tab);capture_page(folder,name);
    }
    cp_open(&fixture,CP_JOYSTICK);fixture.game_open=1;fixture.joystick_game=1;
    fixture.game_loaded=fixture.game_joy_ready=1;fixture.game_discovering=0;
    game_ports_defaults(&fixture.game_ports);fixture.game_ports_original=fixture.game_ports;
    fixture.game_joystick=fixture.game_joystick_original=(struct ciuki_joystick_control){.version=1,.size=sizeof(fixture.game_joystick)};
    fixture.game_controller_count=1;
    fixture.game_controllers[0]=(struct ciuki_joystick_control){.version=1,.size=sizeof(fixture.game_joystick),.device=257,.generation=12};
    fixture.devices_ok=1;fixture.devices.count=1;
    fixture.devices.devices[0]=(struct ciuki_device_record){.id=1,.state=CIUKI_DEVICE_READY,.class_id=CIUKI_DEVICE_PORT,.resource_count=1};
    strcpy(fixture.devices.devices[0].name,"COM1");strcpy(fixture.devices.devices[0].driver,"uart");
    fixture.devices.devices[0].resources[0]=(struct ciuki_device_resource){.type=CIUKI_RESOURCE_IO,.start=0x3f8,.end=0x3ff};
    build(&fixture);capture_page(folder,"game-properties-ready");
    fixture.game_ports.com[0]=0x3f8;strcpy(fixture.devices.devices[0].reason,"Owner: Native application");
    fixture.game_ports.lpt_mode=GAME_LPT_RAW;game_notes(&fixture);build(&fixture);capture_page(folder,"game-properties-ports");
    fixture.game_joystick=fixture.game_joystick_original=(struct ciuki_joystick_control){.version=1,.size=sizeof(fixture.game_joystick),.attached=3};
    fixture.devices_ok=0;game_notes(&fixture);build(&fixture);capture_page(folder,"game-properties-missing");
    fixture.game_open=0;
}
#endif
int main(int argc,char **argv)
{
    const char *folder=argc>1 ? argv[1] : NULL;
    fixture.host=(struct cp_host){.print_text=fixture_print,.display=fixture_display};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;
    assert(!cp_attach(&fixture,&ui,CP_INTERNET));
    internet_colors_open(&fixture);capture(folder,"control-dialog-colors");
    internet_fonts_open(&fixture);capture(folder,"control-dialog-fonts");
    internet_languages_open(&fixture);capture(folder,"control-dialog-languages");
    internet_accessibility_open(&fixture);capture(folder,"control-dialog-formatting");
    internet_lan_open(&fixture);capture(folder,"control-dialog-proxy");
    internet_policy_open(&fixture);capture(folder,"control-dialog-security");
    internet_advisor_open(&fixture);capture(folder,"control-dialog-content-advisor");
    np_wins_open(&fixture);capture(folder,"control-dialog-wins");
    np_client_open(&fixture);capture(folder,"control-dialog-network-client");
    const unsigned kinds[]={NPK_ADAPTER,NPK_TCPIP,NPK_IPX};
    const char *const bindings[]={"control-dialog-adapter-bindings","control-dialog-tcp-bindings","control-dialog-ipx-bindings"};
    for(unsigned i=0;i<3;i++){np_bindings_open(&fixture,kinds[i],0);capture(folder,bindings[i]);}
    cp_open(&fixture,CP_SYSTEM);
    const int perf[]={H_PF_BTN_FILE,H_PF_GFX,H_PF_VM};
    const char *const names[]={"control-dialog-filesystem","control-dialog-graphics","control-dialog-virtual-memory"};
    for(unsigned i=0;i<3;i++){perf_open(&fixture,perf[i]);capture(folder,names[i]);}
    fixture.devices_ok=1;dm_report_open(&fixture);capture(folder,"control-dialog-print-devices");
    if(fixture.hp.count){hp_properties(&fixture);capture(folder,"control-dialog-hardware-profile");}
    cp_open(&fixture,CP_DISPLAY);advanced_open(&fixture);capture(folder,"control-dialog-advanced-display");
    display_states(folder);
#ifdef CIUKI_CPUI
    extra_pages(folder);
#endif
    cp_detach(&fixture);puts("PASS production Control Panel form constructors");
}
