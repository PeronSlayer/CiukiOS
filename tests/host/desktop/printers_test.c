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
#include <time.h>
#include "../../../apps/w32srv/registry.h"
#include <unistd.h>
static struct wr_server registry;
static uint32_t registry_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{ size_t size=0;uint32_t e=wr_dispatch(&registry,42,in,n,out,cap,&size);*used=(uint32_t)size;return e; }
static struct ciuki_message launched;
static unsigned queue_busy,window_closed;
void du_window_close(struct du_window *w){(void)w;window_closed++;}
int du_window_queue(struct du_window *w,struct ciuki_message *m)
{ (void)w;if(queue_busy){queue_busy--;errno=EAGAIN;return -1;}m->data[0]=DESK_SHELL_VERSION;m->data[2]=DESK_RESIZE_MINOR;launched=*m;return 0; }
static void publish(struct printers *a)
{
    a->config=a->loaded_config;a->count=a->loaded_count;
    memcpy(a->jobs,a->loaded_jobs,a->count*sizeof(a->jobs[0]));
    a->ui.dirty=0;refresh(a);assert(a->ui.dirty);
}
static void click(struct printers *a,int id)
{
    struct du_event e={.type=DU_EV_ACTIVATE,.id=id};
    event(&a->ui,&e,a);assert(a->work.started);du_job_finish(&a->work);publish(a);
}
static void finish_drop(struct printers *a)
{
    for(unsigned i=0;!du_job_ready(&a->work);i++){
        assert(i<3000);struct timespec pause={0,1000000};nanosleep(&pause,NULL);
    }
    idle(a);assert(!a->work.started && !a->drop_paths);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    struct printers *a=calloc(1,sizeof(*a));assert(a);uint32_t *pixels=calloc(660*430,4);assert(pixels);
    char tmp[]="/tmp/ciuki-printers-ui-XXXXXX";assert(mkdtemp(tmp));a->root=tmp;
    struct wr_io io;wr_posix_io(&io,tmp);assert(wr_init(&registry,&io,0));fm_registry_exchange=registry_exchange;
    a->dispatch=launch_handler;
    du_init(&a->ui,pixels,660,430);setup(a);assert(du_get(&a->ui,LIST)->hidden==0 && du_get(&a->ui,NAME)->hidden);
    background(a);publish(a);assert(a->printers==1 && strstr(a->labels[0],"Default"));
    a->ui.dirty=0;struct du_event e={.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);assert(a->wizard && a->ui.dirty && !du_get(&a->ui,NAME)->hidden && du_get(&a->ui,LIST)->hidden);
    e.id=DRIVER;event(&a->ui,&e,a);assert(a->driver==CP_POSTSCRIPT);event(&a->ui,&e,a);assert(a->driver==CP_PCL);
    du_set_text(du_get(&a->ui,PORT),"relative");e.id=FINISH;event(&a->ui,&e,a);assert(a->wizard && !a->work.started && strstr(du_get(&a->ui,STATUS)->text,"absolute"));
    du_set_text(du_get(&a->ui,NAME),"");du_set_text(du_get(&a->ui,PORT),"/dev/lpt0");event(&a->ui,&e,a);assert(a->wizard && !a->work.started);
    du_set_text(du_get(&a->ui,NAME),"Office Laser");char port[256];snprintf(port,sizeof(port),"%s/output",tmp);du_set_text(du_get(&a->ui,PORT),port);a->driver=CP_POSTSCRIPT;click(a,FINISH);assert(!a->wizard && !a->error && a->printers==2);
    du_get(&a->ui,LIST)->active=1;e.type=DU_EV_SELECT;e.id=LIST;a->ui.dirty=0;event(&a->ui,&e,a);assert(a->selected==1 && a->ui.dirty);
    click(a,DEFAULT);assert(a->config.default_printer==1 && strstr(a->labels[1],"Default"));
    click(a,PRINTER_PAUSE);assert(a->config.printers[1].paused);
    int id=cp_submit_raw(tmp,1,"UI Queue","x",1,NULL,NULL);assert(id>0);a->command=0;background(a);publish(a);assert(du_get(&a->ui,JOBS)->count==1 && !strcmp(a->job_items[0].text[1],"UI Queue"));
    click(a,PAUSE);assert(cp_service_step(tmp)==0);struct cp_job j;assert(!cp_job_read(tmp,id,&j) && j.state==CP_PAUSED);
    click(a,RESUME);assert(cp_service_step(tmp)==0);assert(!cp_job_read(tmp,id,&j) && j.state==CP_QUEUED);
    click(a,CANCEL);assert(!a->error && cp_service_step(tmp)==1);
    assert(cp_submit_raw(tmp,1,"Purge UI","x",1,NULL,NULL)>0);click(a,PURGE);assert(cp_service_step(tmp)==1);
    a->command=0;background(a);publish(a);assert(!du_get(&a->ui,JOBS)->count);
    char source[256],drag[256];snprintf(source,sizeof(source),"%s/document.txt",tmp);snprintf(drag,sizeof(drag),"%s/drag",tmp);
    FILE *file=fopen(source,"wb");assert(file);assert(fputs("Ciuki printer drop\n",file)>=0 && !fclose(file));
    file=fopen(drag,"wb");assert(file);assert(fprintf(file,"X\nF%s\n",source)>0 && !fclose(file));assert(!du_drop_source(drag));
    struct du_rect body=du_list_body(du_get(&a->ui,LIST));
    e=(struct du_event){.type=DU_EV_DROPFILES,.x=body.x+8,.y=body.y+8};event(&a->ui,&e,a);
    assert(a->work.started && a->command==PRINT_DROP && a->selected==0 && a->drop_count==1);
    finish_drop(a);assert(!a->error && a->drop_submitted==1 && du_get(&a->ui,JOBS)->count==1);
    struct cp_job dropped;assert(!cp_job_read(tmp,a->loaded_jobs[a->loaded_count-1].id,&dropped));
    assert(dropped.printer==0 && !strcmp(dropped.title,"document.txt") && dropped.bytes);
    /* Frame comes from the real toolkit at the printer that received the drop. */
    const char *frame=getenv("FX_BC_PRINTER_FRAME");
    if(frame){du_render(&a->ui);file=fopen(frame,"wb");assert(file);assert(fwrite(pixels,4,660*430,file)==660*430 && !fclose(file));}
    drop_free(a);click(a,PURGE);assert(cp_service_step(tmp)==1);
    char picture[256];snprintf(picture,sizeof(picture),"%s/picture.xrgb",tmp);
    uint32_t pixel=0x00204080;file=fopen(picture,"wb");assert(file);assert(fwrite(&pixel,4,1,file)==1 && !fclose(file));
    file=fopen(drag,"wb");assert(file);assert(fprintf(file,"X\nF%s\n",picture)>0 && !fclose(file));
    struct du_rect second=du_list_row(du_get(&a->ui,LIST),1);e.x=second.x+8;e.y=second.y+8;
    event(&a->ui,&e,a);assert(a->work.started && a->selected==1);finish_drop(a);
    assert(!a->error && a->drop_submitted==1 && du_get(&a->ui,JOBS)->count==1);
    drop_free(a);click(a,PURGE);assert(cp_service_step(tmp)==1);assert(!unlink(picture));
    char unsupported[256];snprintf(unsupported,sizeof(unsupported),"%s/document.doc",tmp);
    assert(!rename(source,unsupported));
    file=fopen(drag,"wb");assert(file);assert(fprintf(file,"X\nF%s\n",unsupported)>0 && !fclose(file));
    event(&a->ui,&e,a);assert(a->work.started);finish_drop(a);
    assert(a->error==EOPNOTSUPP && !a->drop_submitted);drop_free(a);
    e.x=650;e.y=400;event(&a->ui,&e,a);assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"onto a printer"));
    assert(!fm_registry_set(".doc","","PrinterFixture"));
    assert(!fm_registry_set("PrinterFixture\\shell\\printto\\command","","\"/Programs/print-fixture\" /pt \"%1\" \"%2\" \"%3\" \"%4\""));
    a->selected=1;a->handlers=calloc(1,sizeof(*a->handlers));assert(a->handlers);
    assert(print_file(a,unsupported)==1 && a->handler_count==1);
    FILE *record_file=fopen(a->handlers[0],"rb");assert(record_file);
    uint8_t record_bytes[DESK_LINK_BYTES];size_t record_n=fread(record_bytes,1,sizeof(record_bytes),record_file);assert(!fclose(record_file));
    struct desk_launch_record record;assert(desk_link_decode(record_bytes,(unsigned)record_n,&record));
    assert(!strcmp(record.target,"/Programs/print-fixture") && strstr(record.arguments,"Office Laser") && strstr(record.arguments,"CiukiOS native") && strstr(record.arguments,unsupported));
    a->drop_count=1;a->drop_paths=calloc(1,sizeof(char *));assert(a->drop_paths);a->drop_paths[0]=strdup(unsupported);assert(a->drop_paths[0]);
    a->drop_submitted=0;a->error=0;queue_busy=1;idle(a);assert(!a->pending_serial && !a->handler_next && !a->error);
    idle(a);assert(a->pending_serial && !a->drop_submitted && !a->handler_next);
    struct desk_packet request;assert(desk_parse(&launched,1,NULL,&request) && request.opcode==DESK_LAUNCH && !strcmp(request.title,"shell-open"));
    assert(!strcmp(request.argument,a->handlers[0]) && !close_request(&a->window,a));
    assert(query_end_session(&a->window,0,a)==DU_SESSION_VETO);
    struct desk_packet reply={.opcode=DESK_TASK_RESULT,.request=DESK_LAUNCH,.serial=a->pending_serial+1,.result=123};
    message(&a->window,&reply,a);assert(a->pending_serial && !a->drop_submitted);
    reply.serial=a->pending_serial;message(&a->window,&reply,a);assert(!a->pending_serial && a->drop_submitted==1);
    char staged[256];snprintf(staged,sizeof(staged),"%s",a->handlers[0]);idle(a);assert(!a->handlers && access(staged,F_OK)<0 && close_request(&a->window,a) && window_closed==1);
    assert(query_end_session(&a->window,0,a)==DU_SESSION_AGREE);
    /* Actual desktop printer shortcuts use the regular link codec, and retain
     * a queue name as well as its slot so removal never selects the default. */
    assert(!setenv("CIUKI_PROFILE","1",1) && !setenv("HOME",tmp,1));
    char desktop[256];snprintf(desktop,sizeof(desktop),"%s/Desktop",tmp);assert(!mkdir(desktop,0700));
    assert(!create_shortcut(a));record_file=fopen(a->shortcut,"rb");assert(record_file);
    record_n=fread(record_bytes,1,sizeof(record_bytes),record_file);assert(!fclose(record_file));
    assert(desk_link_decode(record_bytes,(unsigned)record_n,&record) && !strcmp(record.target,"/Programs/printers") && !strcmp(record.arguments,"\"--printer=1:Office Laser\""));
    assert(!unlink(a->shortcut) && !rmdir(desktop));assert(!unsetenv("CIUKI_PROFILE") && !unsetenv("HOME"));
    a->requested=1;a->selected=1;strcpy(a->requested_name,"Removed Printer");a->command=PRINT_DROP;background(a);assert(a->error==ENODEV && !a->handlers);a->requested=0;
    wr_destroy(&registry);fm_registry_exchange=NULL;
    puts("PASS fx-bc printer printto: real HKCR command, staged record, queue backpressure, correlated broker reply, cleanup, desktop shortcut and removed-printer refusal");
    assert(!unlink(drag) && !unlink(unsupported));assert(!du_drop_source(DESK_DRAG_FILE));
    puts("PASS fx-bc printer drop: text/image, hit target, worker, queue metadata, source preserved, unsupported document and invalid target");
    a->ui.dirty=0;e.type=DU_EV_ACTIVATE;e.id=ADD;event(&a->ui,&e,a);assert(a->wizard && a->ui.dirty);e.id=BACK;a->ui.dirty=0;event(&a->ui,&e,a);assert(!a->wizard && a->ui.dirty);
    char path[256];snprintf(path,sizeof(path),"%s/printers",tmp);unlink(path);snprintf(path,sizeof(path),"%s/SERVICE.CRD",tmp);assert(!unlink(path));assert(!rmdir(tmp));free(pixels);free(a);puts("printers UI: PASS (wizard validation, drivers, default, printer pause, job controls, purge, repaint)");return 0;
}
