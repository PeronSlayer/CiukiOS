/* fx-accreg: replay acceptance Tab/type/Remove on the real property page. MIT */
#include "control.h"
#include "acc_test.h"
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char record[256];
static int inventory(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    (void)ctx;assert(cap>=2);
    out[0]=(struct desk_uninstall_entry){.kind=DESK_PROGRAM_NATIVE};
    strcpy(out[0].name,"Another app");strcpy(out[0].key,"native/other");
    out[1]=(struct desk_uninstall_entry){.kind=DESK_PROGRAM_DOSC};
    strcpy(out[1].name,"CIUKTEST (MS-DOS program)");strcpy(out[1].key,"dos/test");
    return 2;
}
static void log_line(void *ctx,const char *line) { (void)ctx;snprintf(record,sizeof(record),"%s",line); }
static int remove_program(void *ctx,const struct desk_uninstall_entry *entry)
{ (void)ctx;(void)entry;assert(!"Remove must still require confirmation");return 0; }
int main(void)
{
    app.host=(struct cp_host){.uninstall_list=inventory,.program_remove=remove_program,.log=log_line};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;
    assert(!cp_attach(&app,&ui,CP_UNINSTALL));
    /* ACC_TABS is read from the suite, not a second copy of its stimulus. */
    for(unsigned i=0;i<ACC_TABS;i++)at_tap(&ui,DU_KEY_TAB);
    assert(du_focused(&ui)==982);
    const unsigned keys[]={0x2e,0x17,0x16,0x25,0x14,0x12,0x1f,0x14}; /* ciuktest */
    for(unsigned i=0;i<sizeof(keys)/sizeof(*keys);i++)at_tap(&ui,keys[i]);
    assert(app.uninstall_selected==1 && strstr(record,"kind=dos-c removable=1 name=CIUKTEST"));
    at_tap(&ui,DU_KEY_TAB);assert(du_focused(&ui)==983);
    at_tap(&ui,DU_KEY_ENTER);assert(du_dialog_id(&ui)==987);
    at_tap(&ui,DU_KEY_ESC);assert(!du_dialog_id(&ui));
    cp_detach(&app);du_release(&ui);
    puts("PASS acceptance keyboard selects the intended program and reaches Remove confirmation");
}
