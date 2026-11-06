/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#define main printers_program_main
#include "../../../apps/printers/main.c"
#undef main
#include <assert.h>
#include "../../../apps/libdeskui/internal.h"
#include <unistd.h>
static void frame(struct printers *a,const char *name)
{
    const char *folder=getenv("CIUKI_PR_FRAMES");if(!folder)return;
    du_render(&a->ui);char p[1024];snprintf(p,sizeof(p),"%s/%s.xrgb",folder,name);
    FILE *f=fopen(p,"wb");assert(f && fwrite(a->ui.canvas.pixels,4,660*430,f)==660*430 && !fclose(f));
}
static void publish(struct printers *a)
{
    a->config=a->loaded_config;a->count=a->loaded_count;a->offline_mask=a->loaded_offline_mask;
    memcpy(a->jobs,a->loaded_jobs,a->count*sizeof(a->jobs[0]));memcpy(a->details,a->loaded_details,a->count*sizeof(a->details[0]));
    a->ui.dirty=0;refresh(a);assert(a->ui.dirty);
}
static void click(struct printers *a,int id)
{
    struct du_event e={.type=DU_EV_ACTIVATE,.id=id};
    event(&a->ui,&e,a);assert(a->work.started);du_job_finish(&a->work);publish(a);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    struct printers *a=calloc(1,sizeof(*a));assert(a);uint32_t *pixels=calloc(660*430,4);assert(pixels);
    char tmp[]="/tmp/ciuki-printers-ui-XXXXXX";assert(mkdtemp(tmp));a->root=tmp;
    du_init(&a->ui,pixels,660,430);setup(a);assert(du_get(&a->ui,LIST)->hidden==0 && du_get(&a->ui,NAME)->hidden);
    background(a);publish(a);assert(a->printers==1 && strstr(a->labels[0],"Default"));
    a->ui.dirty=0;struct du_event e={.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);assert(a->wizard && a->ui.dirty && !du_get(&a->ui,NAME)->hidden && du_get(&a->ui,LIST)->hidden);
    e.id=DRIVER;event(&a->ui,&e,a);assert(a->driver==CP_POSTSCRIPT);event(&a->ui,&e,a);assert(a->driver==CP_PCL);
    du_set_text(du_get(&a->ui,PORT),"relative");e.id=FINISH;event(&a->ui,&e,a);assert(a->wizard && !a->work.started && strstr(du_get(&a->ui,STATUS)->text,"absolute"));
    du_set_text(du_get(&a->ui,NAME),"");du_set_text(du_get(&a->ui,PORT),"/dev/lpt0");event(&a->ui,&e,a);assert(a->wizard && !a->work.started);
    du_set_text(du_get(&a->ui,NAME),"Office Laser");char port[256];snprintf(port,sizeof(port),"%s/output",tmp);du_set_text(du_get(&a->ui,PORT),port);a->driver=CP_POSTSCRIPT;click(a,FINISH);assert(!a->wizard && !a->error && a->printers==2);
    du_get(&a->ui,LIST)->active=1;e.type=DU_EV_SELECT;e.id=LIST;a->ui.dirty=0;event(&a->ui,&e,a);assert(a->selected==1 && a->ui.dirty);du_job_finish(&a->work);publish(a);
    click(a,DEFAULT);assert(a->config.default_printer==1 && strstr(a->labels[1],"Default"));
    click(a,OFFLINE);frame(a,"printers-offline");assert(a->offline && !strcmp(du_get(&a->ui,OFFLINE)->text,"Use Printer Online"));
    click(a,OFFLINE);assert(!a->offline && !strcmp(du_get(&a->ui,OFFLINE)->text,"Use Printer Offline"));
    click(a,PRINTER_PAUSE);assert(a->config.printers[1].paused);
    int id=cp_submit_raw(tmp,1,"UI Queue","x",1,NULL,NULL);assert(id>0);a->command=0;background(a);publish(a);assert(du_get(&a->ui,JOBS)->count==1 && !strcmp(a->job_items[0].text[1],"UI Queue"));
    click(a,PAUSE);frame(a,"printers-queue");assert(cp_service_step(tmp)==0);struct cp_job j;assert(!cp_job_read(tmp,id,&j) && j.state==CP_PAUSED);
    click(a,RESUME);assert(cp_service_step(tmp)==0);assert(!cp_job_read(tmp,id,&j) && j.state==CP_QUEUED);
    click(a,CANCEL);assert(!a->error && cp_service_step(tmp)==1);
    assert(cp_submit_raw(tmp,1,"Purge UI","x",1,NULL,NULL)>0);click(a,PURGE);assert(cp_service_step(tmp)==1);
    a->command=0;background(a);publish(a);assert(!du_get(&a->ui,JOBS)->count);
    a->ui.dirty=0;e.type=DU_EV_ACTIVATE;e.id=ADD;event(&a->ui,&e,a);assert(a->wizard && a->ui.dirty);frame(a,"printers-add");e.id=BACK;a->ui.dirty=0;event(&a->ui,&e,a);assert(!a->wizard && a->ui.dirty);
    e.id=PROPERTIES;event(&a->ui,&e,a);assert(a->property.active==4 && a->ui.dialog.items[2].kind==DU_TABS);
    frame(a,"printer-properties-general");
    a->ui.dialog.focus=2;du_dialog_key(&a->ui,DU_KEY_RIGHT);assert(a->ui.dialog.items[2].active==1 && !a->ui.dialog.items[22].hidden);
    frame(a,"printer-properties-details");
    du_dialog_key(&a->ui,DU_KEY_RIGHT);assert(a->ui.dialog.items[2].active==2 && !a->ui.dialog.items[28].hidden);
    frame(a,"printer-properties-paper");
    du_dialog_key(&a->ui,DU_KEY_RIGHT);assert(a->ui.dialog.items[2].active==3 && !a->ui.dialog.items[30].hidden);
    frame(a,"printer-properties-graphics");
    du_set_text(&a->ui.dialog.items[21],"Cancelled rename");du_dialog_key(&a->ui,DU_KEY_ESC);
    assert(!a->property.active && !a->work.started && !strcmp(a->config.printers[1].name,"Office Laser"));
    e.id=PROPERTIES;event(&a->ui,&e,a);du_set_text(&a->ui.dialog.items[3],"595");du_set_text(&a->ui.dialog.items[15],"842");
    a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);assert(a->work.started);du_job_finish(&a->work);publish(a);
    assert(a->config.printers[1].page.width==595 && a->config.printers[1].page.height==842);
    cp_ui_text(&a->property,&a->ui,"Unsaved document","Full document",13);assert(a->property.active==1);
    frame(a,"native-print");a->ui.dialog.focus=10;du_dialog_key(&a->ui,DU_KEY_ENTER);
    assert(a->property.active==3 && a->property.parent_dialog);frame(a,"native-print-properties");
    du_dialog_key(&a->ui,DU_KEY_ESC);assert(a->property.active==1 && !a->property.parent_dialog);
    du_dialog_key(&a->ui,DU_KEY_ESC);assert(!a->property.active && !a->property.snapshot && !a->work.started);
    cp_ui_setup(&a->property,&a->ui);frame(a,"native-page-setup");du_dialog_key(&a->ui,DU_KEY_ESC);
    cp_ui_destroy(&a->property);
    char path[256];snprintf(path,sizeof(path),"%s/printers",tmp);unlink(path);assert(!rmdir(tmp));free(pixels);free(a);puts("printers UI: PASS (wizard validation, drivers, default, printer pause, job controls, purge, repaint)");return 0;
}
