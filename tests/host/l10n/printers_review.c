/* fx-cpui: production Printers folder, wizard, properties and print dialogs.
 * Host-only fixture; filesystem writes stay in the runner's scratch folder.
 * SPDX-License-Identifier: MIT */
#define main printers_program_main
#include "../../../apps/printers/main.c"
#undef main
#include "../../../apps/libdeskui/internal.h"
#include "layout_audit.h"
#include <assert.h>
#include <errno.h>
#include <ciuki/spawn.h>
static struct printers fixture;
static uint32_t pixels[660*430];
void du_window_close(struct du_window *w) { (void)w; }
int du_window_queue(struct du_window *w,struct ciuki_message *m) { (void)w;(void)m;return 0; }
/* fx-pointprint c29/c30: the print path's process starts (the PostScript render, the driver's Setup) are not made here. */
ciuki_pid_t ciuki_spawn_cwd(const char *path,char *const argv[],char *const env[],const struct ciuki_spawn_fd *mapping,uint32_t count,uint32_t flags,const char *cwd)
{ (void)path;(void)argv;(void)env;(void)mapping;(void)count;(void)flags;(void)cwd;errno=ENOSYS;return -1; }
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
    /* fx-u13integ2: fx-u13uismall's seven queue columns must remain
     * reachable, including Port, in both languages and both schemes. */
    struct du_widget *queue=du_get(&fixture.ui,JOBS);
    assert(queue->column_count==7 && (queue->list_options&DU_LIST_SCROLL_COLUMNS));
    int total=0;
    for(unsigned col=0;col<queue->column_count;col++)total+=queue->columns[col].width;
    struct du_rect queue_body=du_list_body(queue);
    assert(total>queue_body.w);
    for(unsigned click=0;queue->hscroll<total-queue_body.w;click++) {
        assert(click<256);
        int before=queue->hscroll;
        assert(du_list_press(&fixture.ui,queue,1,queue_body.x+queue_body.w-4,queue_body.y+queue_body.h+4));
        du_list_release(&fixture.ui,queue);
        assert(queue->hscroll>before);
    }
    assert(queue->hscroll==total-queue_body.w);
    int port_x=queue_body.x+total-queue->columns[6].width-queue->hscroll;
    assert(port_x>=queue_body.x && port_x+queue->columns[6].width==queue_body.x+queue_body.w);
    assert(!strcmp(queue->items[0].text[6],"/dev/lpt0"));
    capture(argv[1],"printers-queue-port");
    assert(du_list_hwheel(queue,-1000) && !queue->hscroll);
    wizard(&fixture,1);capture(argv[1],"printers-add-local");
    fixture.network=1;wizard_kind(&fixture);capture(argv[1],"printers-add-network");
    wizard(&fixture,0);
    for(unsigned tab=0;tab<4;tab++) {
        cp_ui_properties(&fixture.property,&fixture.ui,printer);
        for(unsigned k=0;k<tab;k++) {fixture.ui.dialog.focus=2;du_dialog_key(&fixture.ui,DU_KEY_RIGHT);}
        char name[64];snprintf(name,sizeof(name),"printers-properties-tab%u",tab);capture(argv[1],name);
        du_dialog_key(&fixture.ui,DU_KEY_ESC);
    }
    /* fx-gap61 CD-3: Comment and default tray come from the extension record. */
    assert(!cp_ext_set(root,0,"Generic / Text Only","Shared by the whole office",CP_SOURCE_AUTO));
    assert(!cp_ext_set(root,printer,"Office Laser","Second floor, next to the copier",CP_SOURCE_UPPER));
    cp_ui_text(&fixture.property,&fixture.ui,"Document","Example",7);capture(argv[1],"printers-print");
    du_dialog_key(&fixture.ui,DU_KEY_ESC);
    /* A selection is offered and chosen; two copies enable Collate. */
    static const char body[]="Dear customer, thank you for your order. We ship it on Monday.";
    cp_ui_text_selection(&fixture.property,&fixture.ui,"Letter",body,sizeof(body)-1,6,14);
    du_set_text(&fixture.ui.dialog.items[5],"2");
    {struct du_event change={.type=DU_EV_CHANGE,.id=-32005};assert(!fixture.ui.dialog.on_event(&fixture.ui,&change));}
    capture(argv[1],"printers-print-selection");
    du_dialog_key(&fixture.ui,DU_KEY_ESC);
    cp_ui_setup(&fixture.property,&fixture.ui);capture(argv[1],"printers-page-setup");
    /* The Printer button opens the printer's Properties over Page Setup. */
    {struct du_event press={.type=DU_EV_ACTIVATE,.id=-32000-33};assert(fixture.ui.dialog.on_event(&fixture.ui,&press));}
    capture(argv[1],"printers-page-setup-printer");
    du_dialog_key(&fixture.ui,DU_KEY_ESC);du_dialog_key(&fixture.ui,DU_KEY_ESC);cp_ui_destroy(&fixture.property);
    du_release(&fixture.ui);puts("PASS Printers folder, local/network wizard, four properties pages, Print and Page Setup");
}
