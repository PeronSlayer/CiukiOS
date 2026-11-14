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
    assert(ui.dialog.kind);
    ui.dirty=1;du_render(&ui);la_save(folder,name,pixels,CP_WIDTH,CP_HEIGHT);
    (void)la_audit(&ui,name,CP_WIDTH);
    du_dialog_close_all(&ui);
}
#include "control_display_states.inc"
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
    cp_detach(&fixture);puts("PASS production Control Panel form constructors");
}
