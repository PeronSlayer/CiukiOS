/* fx-cpui: production Printers folder, wizard, properties and print dialogs.
 * Host-only fixture; filesystem writes stay in the runner's scratch folder.
 * SPDX-License-Identifier: MIT */
#define main printers_program_main
#include "../../../apps/printers/main.c"
#undef main
#include "../../../apps/libdeskui/internal.h"
#include "layout_audit.h"
#include <assert.h>
static struct printers fixture;
static uint32_t pixels[660*430];
void du_window_close(struct du_window *w) { (void)w; }
int du_window_queue(struct du_window *w,struct ciuki_message *m) { (void)w;(void)m;return 0; }
static void capture(const char *folder,const char *name)
{
    la_prepare();fixture.ui.dirty=1;du_render(&fixture.ui);
    la_save(folder,name,pixels,660,430);la_audit(&fixture.ui,name,660);
    cpui_dialog_pages(&fixture.ui,folder,name,pixels);
}
int main(int argc,char **argv)
{
    assert(argc==2);
    char root[1024];snprintf(root,sizeof(root),"%s/spool",argv[1]);
    fixture.root=root;fixture.property.root=root;
    assert(!cp_init(root));unsigned printer;
    assert(!cp_add_printer(root,"Office Laser","/dev/lpt0",CP_POSTSCRIPT,&printer));
    du_init(&fixture.ui,pixels,660,430);setup(&fixture);
    assert(!cp_config_load(root,&fixture.config));
    fixture.printers=1;fixture.printer_ids[0]=printer;fixture.selected=printer;
    fixture.requested=1;for(unsigned i=0;i<3;i++)fixture.capture[i]=CP_PRINTERS;
    fixture.count=1;fixture.jobs[0]=(struct cp_job){.id=1,.printer=printer,.state=CP_PAUSED,.bytes=4096};
    snprintf(fixture.jobs[0].title,sizeof(fixture.jobs[0].title),"Readme");
    snprintf(fixture.details[0].user,sizeof(fixture.details[0].user),"CiukiUser");fixture.details[0].pages=2;
    snprintf(fixture.labels[0],sizeof(fixture.labels[0]),"Office Laser");refresh(&fixture);
    capture(argv[1],"printers-folder");
    wizard(&fixture,1);capture(argv[1],"printers-add-local");
    fixture.network=1;wizard_kind(&fixture);capture(argv[1],"printers-add-network");
    wizard(&fixture,0);
    for(unsigned tab=0;tab<4;tab++) {
        cp_ui_properties(&fixture.property,&fixture.ui,printer);
        for(unsigned k=0;k<tab;k++) {fixture.ui.dialog.focus=2;du_dialog_key(&fixture.ui,DU_KEY_RIGHT);}
        char name[64];snprintf(name,sizeof(name),"printers-properties-tab%u",tab);capture(argv[1],name);
        du_dialog_key(&fixture.ui,DU_KEY_ESC);
    }
    cp_ui_text(&fixture.property,&fixture.ui,"Document","Example",7);capture(argv[1],"printers-print");
    du_dialog_key(&fixture.ui,DU_KEY_ESC);
    cp_ui_setup(&fixture.property,&fixture.ui);capture(argv[1],"printers-page-setup");
    du_dialog_key(&fixture.ui,DU_KEY_ESC);cp_ui_destroy(&fixture.property);
    du_release(&fixture.ui);puts("PASS Printers folder, local/network wizard, four properties pages, Print and Page Setup");
}
