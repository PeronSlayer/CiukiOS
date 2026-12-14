/* SPDX-License-Identifier: MIT
 * Production panel/toolkit/Print-controller integration; no guest. */
#include "control.h"
#include "printing.h"
#include "acc_test.h"
#include "device_fixture.h"
#include <errno.h>
#include <time.h>
/* Spool inspection lives in a separate TU: control's worker and the disk
 * spool record retain their pre-existing cp_job tags. */
void cpc_spool_init(const char *);
void cpc_spool_check(const char *, const char *, const char *);
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH * CP_HEIGHT];
static struct ciuki_devices_info snapshot;
static struct cp_panel_print *printer;
static void (*panel_event)(struct du_ui *, const struct du_event *, void *);
static char report[128u * 1024u];
static unsigned print_calls, device_reads;
static int print_error;
static int administrator(void *ctx) { (void)ctx;return 1; }
static int setup_begin(void *ctx,int action,const char *id) { (void)ctx;assert(action==2 && !*id);return 0; }
static int devices(void *ctx, struct ciuki_devices_info *out)
{ (void)ctx; device_reads++; *out = snapshot; return 0; }
static int print_text(void *ctx, const char *title, const char *text, size_t bytes)
{
    (void)ctx; assert(bytes < sizeof(report));
    memcpy(report, text, bytes); report[bytes] = 0; print_calls++;
    return print_error ? print_error : cp_panel_print_text(&printer, &ui, title, text, bytes);
}
static void event(struct du_ui *u, const struct du_event *e, void *ctx)
{ if (!cp_panel_print_event(printer, u, e)) panel_event(u, e, ctx); }
static void button(unsigned index)
{
    struct du_rect r = du_dialog_button(&ui, index);
    assert(r.w); at_click(&ui, r.x + r.w / 2, r.y + r.h / 2);
}
static void frame(const char *folder, const char *name)
{ du_render(&ui); at_save(folder, name, &ui); }
static void select_device(unsigned index)
{
    struct du_widget *tree = du_get(&ui, 102); assert(tree);
    for (unsigned i = 0; i < app.tree_count; i++) if (app.tree_device[i] == (int)index) {
        tree->active = i; du_post(&ui, DU_EV_SELECT, tree->id, (int)i); return;
    }
    assert(!"device row");
}
static void choose_report(int type)
{
    at_click_widget(&ui, 1780);
    assert(ui.dialog.kind && ui.dialog.id == 1781 && ui.dialog.count >= 7);
    if (type) {
        const struct du_widget *w = &ui.dialog.items[4 + type];
        assert(!w->disabled); at_click(&ui, w->box.x + 12, w->box.y + 10);
    }
    assert(app.dm_report_kind == type);
}
int main(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc == 2);
    device_fixture(&snapshot);
    /* Explicit keyboard record for the Hardware route and class filtering. */
    unsigned keyboard = snapshot.count++;
    snapshot.devices[keyboard] = (struct ciuki_device_record){.id = 0x1234, .class_id = CIUKI_DEVICE_KEYBOARD,
        .state = CIUKI_DEVICE_READY, .name = "Standard PS/2 keyboard", .driver = "i8042"};
    cpc_spool_init(argv[1]);
    app.host = (struct cp_host){.devices = devices, .print_text = print_text,
        .mem_total_k = 524288, .mem_free_k = 409600, .version = "host-test", .build = "fx-bc-cp"};
    du_init(&ui, pixels, CP_WIDTH, CP_HEIGHT); ui.focused_window = 1;
    assert(!cp_attach(&app, &ui, CP_DEVICES));
    panel_event = ui.event; ui.event = event;
    assert(du_get(&ui,1780) && !du_get(&ui,1780)->disabled);
    frame(argv[1], "cp-device-manager-print");
    unsigned before = device_reads;
    /* Summary, root selection disables the selected-device report. */
    choose_report(0); assert(ui.dialog.items[5].disabled);
    frame(argv[1], "cp-report-choice");
    button(1); assert(!print_calls && !ui.dialog.kind);
    choose_report(0); button(0);
    assert(print_calls == 1 && strstr(report,"System summary") && !strstr(report,"Hardware ID"));
    assert(ui.dialog.id == 31000 && !strcmp(ui.dialog.title,"Print"));
    frame(argv[1], "cp-native-print");
    button(1); assert(!ui.dialog.kind); /* Cancel releases the snapshot. */
    /* Exact selected record and selected class, no other devices. */
    select_device(keyboard); choose_report(1); button(0);
    assert(print_calls == 2 && strstr(report,"Standard PS/2 keyboard") && !strstr(report,"System summary\n"));
    assert(!strstr(report,"Display adapters:") && !strstr(report,"Disk drives:")); button(1);
    struct du_widget *tree = du_get(&ui,102);
    for (unsigned i=0;i<app.tree_count;i++) if (app.tree_device[i] == -(int)CIUKI_DEVICE_KEYBOARD-2) {
        tree->active=i; du_post(&ui,DU_EV_SELECT,tree->id,(int)i); break;
    }
    choose_report(1); button(0);
    assert(strstr(report,"Selected class: Keyboards") && strstr(report,"Standard PS/2 keyboard"));
    assert(!strstr(report,"Display adapters:") && !strstr(report,"Disk drives:")); button(1);
    /* All devices retains unknown extents as bases and exclusive ends as
     * inclusive printed ranges. It opens the real queue producer. */
    snapshot.flags |= CIUKI_DEVICES_TRUNCATED; app.devices.flags |= CIUKI_DEVICES_TRUNCATED;
    choose_report(2); frame(argv[1],"cp-report-all"); button(0);
    assert(strstr(report,"System summary") && strstr(report,"Standard PS/2 keyboard") && strstr(report,"truncated inventory"));
    assert(strstr(report,"I/O:") && strstr(report,"inclusive") && strstr(report,"extent unknown"));
    assert(device_reads == before); /* Printing never triggers detection. */
    button(0);
    for (unsigned i=0;i<1000 && !ui.dialog.kind;i++) {
        struct timespec wait = {.tv_nsec = 1000000}; nanosleep(&wait, NULL);
        cp_panel_print_poll(printer,&ui);
    }
    assert(ui.dialog.id == 31002 && strstr(ui.dialog.text,"Document queued"));
    cpc_spool_check(argv[1],"Device Manager report","Standard PS/2 keyboard"); button(0);
    /* A producer refusal is visible and does not claim success. */
    print_error = -EBUSY; choose_report(0); button(0);
    assert(!ui.dialog.kind && strstr(du_get(&ui,3)->text,"could not be opened")); print_error=0;
    /* Keyboard language and physical hardware remain independent. */
    cp_open(&app,CP_KEYBOARD); int layout=app.cfg.keyboard;
    frame(argv[1],"cp-keyboard-hardware"); at_click_widget(&ui,1546);
    unsigned first_keyboard=0;
    while(snapshot.devices[first_keyboard].class_id!=CIUKI_DEVICE_KEYBOARD)first_keyboard++;
    assert(app.page==CP_DEVICES && app.selected_device_id==snapshot.devices[first_keyboard].id && app.cfg.keyboard==layout);
    at_click_widget(&ui,104); assert(ui.dialog.kind && strstr(ui.dialog.title,"keyboard")); button(2);
    cp_open(&app,CP_MULTIMEDIA);frame(argv[1],"cp-multimedia-hardware");
    struct du_widget *hardware=NULL;
    for(unsigned i=0;i<ui.count;i++)if(!strcmp(ui.widgets[i].text,"Hardware..."))hardware=&ui.widgets[i];
    assert(hardware);at_click_widget(&ui,hardware->id);assert(app.page==CP_DEVICES);
    if(app.selected_device_id) {
        unsigned i=0;while(i<app.devices.count && app.devices.devices[i].id!=app.selected_device_id)i++;
        assert(i<app.devices.count && app.devices.devices[i].class_id==CIUKI_DEVICE_SOUND);
    }
    cp_panel_print_destroy(printer);printer=NULL;
    cp_open(&app,CP_INTERNET);
    /* upd13b: the Internet Options pages are the sheet's tab strip (id 1769). */
    frame(argv[1],"cp-internet-general");du_post(&ui,DU_EV_SELECT,1769,2);at_click_widget(&ui,1750);
    assert(ui.dialog.sheet);frame(argv[1],"cp-internet-zone-actions");button(1);
    du_post(&ui,DU_EV_SELECT,1769,5);frame(argv[1],"cp-internet-content");
    cp_open(&app,CP_UNINSTALL);du_post(&ui,DU_EV_SELECT,CP_SETUP_TABS,2);
    frame(argv[1],"cp-startup-disk");
    app.host.self_admin=administrator;app.host.setup_begin=setup_begin;
    cp_open(&app,CP_UNINSTALL);du_post(&ui,DU_EV_SELECT,CP_SETUP_TABS,2);
    frame(argv[1],"cp-startup-disk-admin");
    assert(!du_get(&ui,CP_SETUP_CREATE)->disabled);at_click_widget(&ui,CP_SETUP_CREATE);
    frame(argv[1],"cp-startup-confirm");button(1);assert(!app.setup_busy);
    cp_detach(&app);
    puts("PASS cp completion: report scopes, cancel, production Print/spool, failures, keyboard hardware");
    return 0;
}
