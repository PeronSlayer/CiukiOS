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
/* fx-netprint: the redirector connection made by Add Printer and Connect. */
static int connect_result;static char connected_target[256],connected_password[128];
static int fake_connect(const char *target,const char *password)
{
    snprintf(connected_target,sizeof(connected_target),"%s",target);snprintf(connected_password,sizeof(connected_password),"%s",password);
    if(connect_result){errno=connect_result;return -1;}return 0;
}
static int point_failure=-EOPNOTSUPP,point_calls,point_model_only;
static const char *point_temp_root;
static int fake_point_stage(struct pp_stage *stage)
{ uint8_t nonce[16]={4};return pp_stage_init(stage,point_temp_root,nonce); }
static uint64_t fake_point_now(void *v){(void)v;return 1000;}
static int fake_point_poll(void *v){(void)v;return 0;}
static int fake_point_close(void *v,int fd){(void)v;(void)fd;assert(0);return -EBADF;}
static unsigned password_maps;static char password_seen[4][128],password_target[256];
static int fake_point_control(void *v,unsigned op,void *data,unsigned bytes)
{
    (void)v;
    if(op==NET_PROVIDER_CONTROL){
        /* Source-password flow: only a device-less MAP of the denied share with the entered password. */
        struct ciuki_network_mapping *q=data;assert(bytes==sizeof(*q) && q->operation==CIUKI_NETWORK_MAP &&
                                                    !q->letter && !(q->flags&CIUKI_NETWORK_PRINT) && !q->user[0]);
        assert(password_maps<4);snprintf(password_seen[password_maps++],128,"%s",q->password);
        snprintf(password_target,sizeof(password_target),"%s",q->target);
        if(strcmp(q->password,"good"))return -EACCES;
        point_failure=0;return 0;
    }
    point_calls++;assert(op==NET_PRINT_DISCOVER && bytes==sizeof(struct ciuki_print_discovery));
    if(point_failure)return point_failure;
    struct ciuki_print_discovery *q=data;
    q->result=point_model_only ? CIUKI_PRINT_DISCOVERY_MODEL_ONLY : CIUKI_PRINT_DISCOVERY_FILES;q->count=point_model_only ? 0 : 1;
    strcpy(q->model,"Authored Laser Printer");strcpy(q->environment,PP_ENVIRONMENT);
    strcpy(q->source,"\\\\server\\print$\\win40\\0");strcpy(q->driver,"authored.drv");
    strcpy(q->config,"authored.drv");strcpy(q->data,"authored.drv");
    strcpy(q->datatype,"RAW");strcpy(q->files[0],"authored.drv");return 0;
}
static void point_finish(struct printers *a)
{
    while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
    idle(a);assert(!a->work.started);
}
static uint32_t registry_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{ size_t size=0;uint32_t e=wr_dispatch(&registry,42,in,n,out,cap,&size);*used=(uint32_t)size;return e; }
static struct ciuki_message launched;
static unsigned queue_busy,window_closed;
void du_window_close(struct du_window *w){(void)w;window_closed++;}
int du_window_queue(struct du_window *w,struct ciuki_message *m)
{ (void)w;if(queue_busy){queue_busy--;errno=EAGAIN;return -1;}m->data[0]=DESK_SHELL_VERSION;m->data[2]=DESK_RESIZE_MINOR;launched=*m;return 0; }
#include "../../../apps/libdeskui/internal.h"
static void frame(struct printers *a,const char *name)
{
    const char *folder=getenv("CIUKI_PR_FRAMES");if(!folder)return;
    du_render(&a->ui);char p[1024];snprintf(p,sizeof(p),"%s/%s.xrgb",folder,name);
    FILE *f=fopen(p,"wb");assert(f && fwrite(a->ui.canvas.pixels,4,660*430,f)==660*430 && !fclose(f));
}
static void publish(struct printers *a)
{
    a->config=a->loaded_config;a->count=a->loaded_count;a->offline_mask=a->loaded_offline_mask;memcpy(a->capture,a->loaded_capture,sizeof(a->capture));
    memcpy(a->jobs,a->loaded_jobs,a->count*sizeof(a->jobs[0]));memcpy(a->details,a->loaded_details,a->count*sizeof(a->details[0]));
    a->ui.dirty=0;refresh(a);assert(a->ui.dirty);
}
static void click(struct printers *a,int id)
{
    struct du_event e={.type=DU_EV_ACTIVATE,.id=id};
    event(&a->ui,&e,a);assert(a->work.started && du_get(&a->ui,ADD)->disabled && !strcmp(du_get(&a->ui,STATUS)->text,"Working..."));du_job_finish(&a->work);publish(a);
}
static void printer_key(struct printers *a,int code,int down)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=down};du_input(&a->ui,&e);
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
    assert(printer_add_argument(a,"--add")==1);
    assert(printer_add_argument(a,"--network=//SERVER/LASER")==1);
    printer_add_requested(a); assert(a->wizard && a->network);
    assert(!strcmp(du_get(&a->ui,PORT)->text,"\\\\SERVER\\LASER") && !strcmp(du_get(&a->ui,NAME)->text,"LASER"));
    assert(printer_add_argument(a,"--network=relative")==-EINVAL);
    a->requested_add=0; a->add_target[0]=0; wizard(a,0);
    background(a);publish(a);assert(a->printers==1 && strstr(a->labels[0],"Default"));
    assert(du_get(&a->ui,PAUSE)->disabled && du_get(&a->ui,RESUME)->disabled && du_get(&a->ui,CANCEL)->disabled);
    struct cp_config config=a->config;memset(&a->config,0,sizeof(a->config));refresh(a);
    assert(!a->printers && du_get(&a->ui,DEFAULT)->disabled && du_get(&a->ui,PROPERTIES)->disabled && du_get(&a->ui,SHORTCUT)->disabled);
    struct du_event empty={.type=DU_EV_ACTIVATE,.id=DEFAULT};event(&a->ui,&empty,a);assert(!a->work.started);
    a->config=config;refresh(a);
    /* Wizard Cancel discards choices and wipes its password without any write. */
    wizard(a,1);assert(du_get(&a->ui,KIND)->kind==DU_COMBO && du_get(&a->ui,DRIVER)->kind==DU_COMBO);
    du_set_text(du_get(&a->ui,PASSWORD),"discard me");empty.id=BACK;event(&a->ui,&empty,a);
    assert(!a->wizard && !a->work.started && !du_get(&a->ui,PASSWORD)->text[0]);
    a->requested=1;a->requested_properties=1;strcpy(a->requested_name,a->config.printers[0].name);
    schedule(a,0);while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}idle(a);
    assert(a->property.active==4 && !a->requested_properties);
    du_dialog_key(&a->ui,DU_KEY_ESC);assert(!a->property.active);
    a->requested_properties=1;strcpy(a->requested_name,"Replaced printer");
    schedule(a,0);while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}idle(a);
    assert(!a->property.active && strstr(du_get(&a->ui,STATUS)->text,"no longer available"));a->requested=0;
    a->ui.dirty=0;struct du_event e={.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);assert(a->wizard && a->ui.dirty && !du_get(&a->ui,NAME)->hidden && du_get(&a->ui,LIST)->hidden);
    e=(struct du_event){.type=DU_EV_SELECT,.id=DRIVER,.index=CP_POSTSCRIPT};event(&a->ui,&e,a);assert(a->driver==CP_POSTSCRIPT);
    e.index=CP_PCL;event(&a->ui,&e,a);assert(a->driver==CP_PCL);e=(struct du_event){.type=DU_EV_ACTIVATE};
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
    const char *frame_path=getenv("FX_BC_PRINTER_FRAME");
    if(frame_path){du_render(&a->ui);file=fopen(frame_path,"wb");assert(file);assert(fwrite(pixels,4,660*430,file)==660*430 && !fclose(file));}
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
    a->ui.dirty=0;e.type=DU_EV_ACTIVATE;e.id=ADD;event(&a->ui,&e,a);assert(a->wizard && a->ui.dirty);frame(a,"printers-add");e.id=BACK;a->ui.dirty=0;event(&a->ui,&e,a);assert(!a->wizard && a->ui.dirty);
    du_focus(&a->ui,LIST);printer_key(a,DU_KEY_LALT,1);printer_key(a,DU_KEY_ENTER,1);
    printer_key(a,DU_KEY_ENTER,0);printer_key(a,DU_KEY_LALT,0);
    assert(a->property.active==4 && a->ui.dialog.items[2].kind==DU_TABS);
    frame(a,"printer-properties-general");
    a->ui.dialog.focus=2;du_dialog_key(&a->ui,DU_KEY_RIGHT);assert(a->ui.dialog.items[2].active==1 && !a->ui.dialog.items[22].hidden);
    frame(a,"printer-properties-details");
    du_dialog_key(&a->ui,DU_KEY_RIGHT);assert(a->ui.dialog.items[2].active==2 && !a->ui.dialog.items[28].hidden);
    frame(a,"printer-properties-paper");
    du_dialog_key(&a->ui,DU_KEY_RIGHT);assert(a->ui.dialog.items[2].active==3 && !a->ui.dialog.items[30].hidden);
    frame(a,"printer-properties-graphics");
    du_set_text(&a->ui.dialog.items[21],"Cancelled rename");du_dialog_key(&a->ui,DU_KEY_ESC);
    assert(!a->property.active && !a->work.started && !strcmp(a->config.printers[1].name,"Office Laser"));
    du_focus(&a->ui,LIST);printer_key(a,DU_KEY_MENU,1);printer_key(a,DU_KEY_MENU,0);
    assert(a->ui.popup && a->ui.popup_count==8);printer_key(a,DU_KEY_ESC,1);printer_key(a,DU_KEY_ESC,0);
    /* Alt+double-click can arrive while selection is refreshing the queue. */
    schedule(a,0);
    struct du_event inspect={.type=DU_EV_OPEN,.id=LIST,.index=1,.modifiers=DU_ALT};event(&a->ui,&inspect,a);
    assert(a->requested_properties && !a->property.active);
    while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}idle(a);
    assert(a->property.active==4);du_dialog_key(&a->ui,DU_KEY_ESC);
    e.id=PROPERTIES;event(&a->ui,&e,a);du_set_text(&a->ui.dialog.items[3],"595pt");du_set_text(&a->ui.dialog.items[15],"842pt");
    a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);assert(a->work.started);du_job_finish(&a->work);publish(a);
    assert(a->config.printers[1].page.width==595 && a->config.printers[1].page.height==842);
    cp_ui_text(&a->property,&a->ui,"Unsaved document","Full document",13);assert(a->property.active==1);
    frame(a,"native-print");a->ui.dialog.focus=10;du_dialog_key(&a->ui,DU_KEY_ENTER);
    /* fx-owned-dialogs-2: Printer Properties stacks on Print, which it owns. */
    assert(a->property.active==3 && du_dialog_depth(&a->ui)==1 && du_dialog_level(&a->ui,0)->id==31000);frame(a,"native-print-properties");
    du_dialog_key(&a->ui,DU_KEY_ESC);assert(a->property.active==1 && !du_dialog_depth(&a->ui) && du_dialog_id(&a->ui)==31000);   /* Print (libprint PRINT_DIALOG) */
    du_dialog_key(&a->ui,DU_KEY_ESC);assert(!a->property.active && !a->property.snapshot && !a->work.started);
    cp_ui_setup(&a->property,&a->ui);frame(a,"native-page-setup");
    /* fx-gap61 CD-3: Page Setup's Printer button shows the default printer's Properties over it; OK stores the Comment (extension
     * record) and the printer's configuration, and returns to Page Setup with its own page; Cancel stores nothing. */
    {
        struct cp_config *stored=malloc(sizeof(*stored));assert(stored && !cp_config_load(tmp,stored));unsigned slot=stored->default_printer;
        struct cp_page page_before=a->property.page;
        struct du_event press={.type=DU_EV_ACTIVATE,.id=-32000-33};
        int consumed=a->ui.dialog.on_event(&a->ui,&press);
        assert(consumed && a->property.active==5 && du_dialog_depth(&a->ui)==1 && a->ui.dialog.items[2].kind==DU_TABS);
        du_set_text(&a->ui.dialog.items[33],"Cancelled comment");du_dialog_key(&a->ui,DU_KEY_ESC);
        assert(a->property.active==2 && !du_dialog_depth(&a->ui) && du_dialog_id(&a->ui)==31001 && !memcmp(&page_before,&a->property.page,sizeof(page_before)));
        struct cp_ext *ext=malloc(sizeof(*ext));assert(ext && !cp_ext_load(tmp,ext));
        char old_comment[CP_COMMENT]="";if(cp_ext_for(ext,stored,slot))snprintf(old_comment,sizeof(old_comment),"%s",cp_ext_for(ext,stored,slot)->comment);
        assert(strcmp(old_comment,"Cancelled comment") && strcmp(old_comment,"Hallway, ground floor"));   /* Cancel stored nothing */
        assert(a->ui.dialog.on_event(&a->ui,&press) && a->property.active==5);
        du_set_text(&a->ui.dialog.items[33],"Hallway, ground floor");a->ui.dialog.items[31].value=CP_SOURCE_AUTO;
        a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
        assert(a->property.active==2 && !du_dialog_depth(&a->ui) && du_dialog_id(&a->ui)==31001 && !memcmp(&page_before,&a->property.page,sizeof(page_before)));
        assert(!cp_ext_load(tmp,ext) && cp_ext_for(ext,stored,slot) && !strcmp(cp_ext_for(ext,stored,slot)->comment,"Hallway, ground floor"));
        assert(!cp_config_load(tmp,stored) && stored->printers[slot].present);   /* the configuration was rewritten whole and still loads */
        free(ext);free(stored);
    }
    du_dialog_key(&a->ui,DU_KEY_ESC);
    /* The Printers folder saves the selected printer after an accepted property dialog (its own persistence): let that finish. */
    while(a->work.started && !du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
    if(a->work.started){du_job_finish(&a->work);publish(a);}
    cp_ui_destroy(&a->property);
    /* fx-netprint: Add Printer for a network printer, Connect and Capture Printer Port. */
    connect_printer=fake_connect;e.type=DU_EV_ACTIVATE;e.id=ADD;event(&a->ui,&e,a);
    assert(a->wizard && !a->network && !du_get(&a->ui,KIND)->hidden && du_get(&a->ui,PASSWORD)->hidden && du_get(&a->ui,CAPTURE_NEW)->hidden);
    e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);e.type=DU_EV_ACTIVATE;
    assert(a->network && !du_get(&a->ui,PASSWORD)->hidden && du_get(&a->ui,PASSWORD)->secret && !du_get(&a->ui,CAPTURE_NEW)->hidden && !strcmp(du_get(&a->ui,PORT)->text,"\\\\"));
    du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"/dev/lpt0");e.id=FINISH;event(&a->ui,&e,a);
    assert(a->wizard && !a->work.started && strstr(du_get(&a->ui,STATUS)->text,"network path"));
    du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");du_set_text(du_get(&a->ui,PASSWORD),"secret");du_get(&a->ui,CAPTURE_NEW)->value=1;frame(a,"printers-add-network");
    a->point_ops=(struct pp_native_ops){NULL,fake_point_now,fake_point_poll,fake_point_control,fake_point_close};
    struct cp_config before_point=a->config;
    e.id=FINISH;event(&a->ui,&e,a);
    assert(a->wizard && a->work.started);point_finish(a);
    assert(point_calls==2 && a->wizard && !a->ui.dialog.kind && strstr(du_get(&a->ui,STATUS)->text,"No printer was added"));
    assert(!memcmp(&a->config,&before_point,sizeof(before_point)));
    frame(a,"printers-point-print-discovery-error");
    /* Enter Network Password: a refused discovery names the exact share, a wrong
     * password asks again, the right one resumes discovery and reaches consent. */
    point_failure=-EACCES;e.id=FINISH;event(&a->ui,&e,a);point_finish(a);
    assert(a->ui.dialog.kind==DU_DLG_INPUT && a->ui.dialog.items[2].secret && a->point_view.state==PP_CONNECT_PASSWORD &&
           !strcmp(a->point_view.denied,"\\\\SERVER\\LASER") && strstr(a->ui.dialog.text,"\\\\SERVER\\LASER") &&
           a->point_answer==POINT_ANSWER_PASSWORD);
    int password_dialog=a->point_dialog;a->ui.dialog.kind=DU_DLG_NONE;
    struct du_event pw={.type=DU_EV_DIALOG,.id=password_dialog,.index=0,.text="bad"};
    event(&a->ui,&pw,a);assert(a->work.started && a->command==POINT_PASSWORD);point_finish(a);
    assert(a->ui.dialog.kind==DU_DLG_INPUT && a->point_view.state==PP_CONNECT_PASSWORD && !a->password[0] &&
           strstr(a->ui.dialog.text,"not accepted") && a->point_dialog!=password_dialog);
    event(&a->ui,&pw,a);assert(!a->work.started); /* the answered dialog is single-use */
    pw.id=a->point_dialog;a->ui.dialog.kind=DU_DLG_NONE;pw.text="good";event(&a->ui,&pw,a);
    assert(a->work.started);
    while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
    idle(a);assert(a->work.started && a->command==POINT_DISCOVER); /* resumed by itself */
    point_finish(a);
    assert(password_maps==2 && !strcmp(password_seen[0],"bad") && !strcmp(password_seen[1],"good") &&
           !strcmp(password_target,"\\\\SERVER\\LASER") && !a->password[0]);
    assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_view.state==PP_CONNECT_CONFIRM && !memcmp(&a->config,&before_point,sizeof(before_point)));
    du_dialog_close(&a->ui);pp_connect_cancel(a->point);
    /* Cancelling the password dialog ends the attempt without queue changes. */
    point_failure=-EACCES;e.id=FINISH;event(&a->ui,&e,a);point_finish(a);
    assert(a->point_view.state==PP_CONNECT_PASSWORD);du_dialog_close(&a->ui);
    pw=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=1};event(&a->ui,&pw,a);
    assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"cancelled") && !memcmp(&a->config,&before_point,sizeof(before_point)));
    puts("PASS Point and Print Enter Network Password: exact denied share, masked prompt, refusal asks again, success resumes discovery, cancel");
    /* The same wizard reached by --network now displays real discovered
     * metadata, defers copying until consent and cancels without queue edits. */
    point_failure=0;e.id=FINISH;event(&a->ui,&e,a);point_finish(a);
    assert(a->ui.dialog.kind==DU_DLG_MESSAGE && strstr(a->ui.dialog.text,"Authored Laser Printer"));
    assert(a->point_view.state==PP_CONNECT_CONFIRM && !memcmp(&a->config,&before_point,sizeof(before_point)));
    frame(a,"printers-point-print-confirm");
    du_dialog_close(&a->ui);
    struct du_event decline={.type=DU_EV_DIALOG,.id=a->point_dialog,.index=1};event(&a->ui,&decline,a);
    assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"cancelled"));
    e.id=FINISH;event(&a->ui,&e,a);e.id=BACK;event(&a->ui,&e,a);point_finish(a);
    assert(a->point_view.state==PP_CONNECT_CANCELLED && !memcmp(&a->config,&before_point,sizeof(before_point)));
    /* An edited target invalidates a displayed confirmation. */
    e.id=FINISH;event(&a->ui,&e,a);point_finish(a);du_dialog_close(&a->ui);
    decline.index=0;event(&a->ui,&decline,a); /* old window attempt cannot consent */
    assert(!a->work.started && a->point_view.state==PP_CONNECT_CONFIRM && a->point_dialog!=decline.id);
    decline.id=a->point_dialog;
    du_set_text(du_get(&a->ui,PORT),"\\\\OTHER\\LASER");decline.index=0;event(&a->ui,&decline,a);
    assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"selection changed"));
    du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");
    /* Model-only discovery enters Have Disk. Each retry/source answer is
     * single-use, and none of these paths publishes a native printer. */
    point_model_only=1;point_temp_root=tmp;prepare_point_stage=fake_point_stage;
    e=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&e,a);point_finish(a);
    int confirmation=a->point_dialog;du_dialog_close(&a->ui);
    struct du_event media_answer={.type=DU_EV_DIALOG,.id=confirmation,.index=0};event(&a->ui,&media_answer,a);
    assert(a->ui.dialog.kind==DU_DLG_OPEN && a->point_dialog!=confirmation && a->point_answer==POINT_ANSWER_MEDIA);
    int source_dialog=a->point_dialog;event(&a->ui,&media_answer,a);assert(a->point_dialog==source_dialog && !a->work.started);
    const char *media_path=getenv("CIUKI_PR_MEDIA");assert(media_path);char missing[1024];snprintf(missing,sizeof(missing),"%s.missing",media_path);
    du_dialog_close(&a->ui);media_answer.id=source_dialog;media_answer.text=missing;event(&a->ui,&media_answer,a);assert(a->work.started);point_finish(a);
    assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_RETRY && a->ui.dialog.cancel==2 && a->ui.dialog.focus==2);
    assert(!memcmp(&a->config,&before_point,sizeof(before_point)));
    int retry_dialog=a->point_dialog;du_dialog_close(&a->ui);media_answer.id=retry_dialog;media_answer.index=0;event(&a->ui,&media_answer,a);point_finish(a);
    assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_dialog!=retry_dialog);
    retry_dialog=a->point_dialog;du_dialog_close(&a->ui);media_answer.id=retry_dialog;media_answer.index=1;event(&a->ui,&media_answer,a);
    assert(a->ui.dialog.kind==DU_DLG_OPEN && a->point_answer==POINT_ANSWER_MEDIA);
    source_dialog=a->point_dialog;du_dialog_close(&a->ui);media_answer.id=source_dialog;media_answer.index=0;media_answer.text=media_path;
    event(&a->ui,&media_answer,a);assert(a->work.started);point_finish(a);
    assert(!a->point && strstr(du_get(&a->ui,STATUS)->text,"not supported") && !memcmp(&a->config,&before_point,sizeof(before_point)));
    /* Cancelling source selection leaves no prepared work or queue edits. */
    e.id=FINISH;event(&a->ui,&e,a);point_finish(a);du_dialog_close(&a->ui);
    media_answer.id=a->point_dialog;media_answer.index=0;event(&a->ui,&media_answer,a);assert(a->ui.dialog.kind==DU_DLG_OPEN);
    du_dialog_close(&a->ui);media_answer.id=a->point_dialog;media_answer.index=1;event(&a->ui,&media_answer,a);
    assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"cancelled") && !memcmp(&a->config,&before_point,sizeof(before_point)));
    /* Insert Disk: the driver file is on another disk. Retry asks again, Cancel in
     * Browse returns to the prompt, and Browse to the file's folder completes. */
    {
        char media_dir[1024],alt[1024],from[1100],to[1100];snprintf(media_dir,sizeof(media_dir),"%s",media_path);
        *strrchr(media_dir,'/')=0;snprintf(alt,sizeof(alt),"%s",media_dir);*strrchr(alt,'/')=0;strcat(alt,"/alt");
        char command[2300];snprintf(command,sizeof(command),"mkdir -p '%s/disk' && cp '%s/disk/SOURCE.DLL' '%s/disk/SOURCE.DLL' && mv '%s/disk/SOURCE.DLL' '%s/disk/saved'",
                                    alt,media_dir,alt,media_dir,media_dir);
        assert(!system(command));
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&e,a);point_finish(a);
        du_dialog_close(&a->ui);media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=0};event(&a->ui,&media_answer,a);
        assert(a->ui.dialog.kind==DU_DLG_OPEN);du_dialog_close(&a->ui);
        media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=0,.text=media_path};event(&a->ui,&media_answer,a);point_finish(a);
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DISK && a->ui.dialog.cancel==2 &&
               a->point_view.need.reason==PP_NEED_FILE && strstr(a->ui.dialog.text,"Authored disk") && strstr(a->ui.dialog.text,"disk\\source.dll"));
        int disk_dialog=a->point_dialog;du_dialog_close(&a->ui);
        media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=disk_dialog,.index=0};event(&a->ui,&media_answer,a);point_finish(a); /* Retry */
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DISK && a->point_dialog!=disk_dialog);
        disk_dialog=a->point_dialog;du_dialog_close(&a->ui);
        media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=disk_dialog,.index=1};event(&a->ui,&media_answer,a); /* Browse */
        assert(a->ui.dialog.kind==DU_DLG_OPEN && a->point_answer==POINT_ANSWER_BROWSE && !a->work.started);
        int browse_dialog=a->point_dialog;du_dialog_close(&a->ui);
        media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=browse_dialog,.index=1};event(&a->ui,&media_answer,a); /* Cancel Browse */
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DISK && !a->work.started);
        disk_dialog=a->point_dialog;du_dialog_close(&a->ui);
        media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=disk_dialog,.index=1};event(&a->ui,&media_answer,a);
        browse_dialog=a->point_dialog;du_dialog_close(&a->ui);
        snprintf(from,sizeof(from),"%s/disk/SOURCE.DLL",alt);snprintf(to,sizeof(to),"%s/disk/saved",media_dir);(void)to;
        media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=browse_dialog,.index=0,.text=from};
        event(&a->ui,&media_answer,a);assert(a->work.started && a->point_map_count==1 && a->point_map[0].disk==1 && !a->point_map[0].flags);
        point_finish(a);
        assert(!a->point && strstr(du_get(&a->ui,STATUS)->text,"not supported") && !memcmp(&a->config,&before_point,sizeof(before_point)));
        /* Cancel on the Insert Disk prompt ends the attempt. */
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&e,a);point_finish(a);
        du_dialog_close(&a->ui);media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=0};event(&a->ui,&media_answer,a);
        du_dialog_close(&a->ui);
        media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=0,.text=media_path};event(&a->ui,&media_answer,a);
        assert(a->point_map_count==0);point_finish(a);
        assert(a->point_answer==POINT_ANSWER_DISK);
        du_dialog_close(&a->ui);media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=2};event(&a->ui,&media_answer,a);
        assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"cancelled") && !memcmp(&a->config,&before_point,sizeof(before_point)));
        snprintf(command,sizeof(command),"mv '%s/disk/saved' '%s/disk/SOURCE.DLL'",media_dir,media_dir);assert(!system(command));
    }
    puts("PASS Point and Print Insert Disk: sought file/disk named, Retry, Browse to another folder (cancel returns), Cancel, map by disk");
    point_model_only=0;prepare_point_stage=point_stage;
    puts("PASS Point and Print Have Disk: model-only discovery, real local INF/NE copy, source Retry/selection, stale replies, cancellation and unchanged queue");
    e=(struct du_event){.type=DU_EV_SELECT,.id=DRIVER,.index=CP_POSTSCRIPT};event(&a->ui,&e,a);
    assert(a->local_driver_selected&&a->driver==CP_POSTSCRIPT);
    du_combo_set(du_get(&a->ui,DRIVER),a->driver_items,3,CP_POSTSCRIPT);du_combo_drop(&a->ui,du_get(&a->ui,DRIVER),1);
    frame(a,"printers-point-print-local-driver");du_combo_drop(&a->ui,du_get(&a->ui,DRIVER),0);
    connect_result=EHOSTUNREACH;click(a,FINISH);
    assert(!a->wizard && !a->error && a->printers==3 && a->notice==EHOSTUNREACH && !strcmp(connected_target,"\\\\SERVER\\LASER") && !strcmp(connected_password,"secret") && !a->password[0]);
    unsigned network=CP_PRINTERS;for(unsigned i=0;i<CP_PRINTERS;i++)if(a->config.printers[i].present && !strcmp(a->config.printers[i].name,"Laser on SERVER"))network=i;
    assert(network<CP_PRINTERS && cp_printer_is_offline(tmp,network)==1 && (a->offline_mask&(1u<<network)));
    unsigned captured=CP_PRINTERS;assert(!cp_capture_get(tmp,0,&captured) && captured==network);
    unsigned row=0;while(a->printer_ids[row]!=network)row++;assert(!strcmp(a->port_labels[row],"LPT1: (\\\\SERVER\\LASER)"));
    idle(a);
    du_get(&a->ui,LIST)->active=row;e.type=DU_EV_SELECT;e.id=LIST;event(&a->ui,&e,a);du_job_finish(&a->work);publish(a);assert(a->selected==network);
    e.type=DU_EV_ACTIVATE;e.id=CONNECT;event(&a->ui,&e,a);assert(a->ui.dialog.kind==DU_DLG_INPUT && a->ui.dialog.items[2].secret);
    a->ui.dialog.kind=DU_DLG_NONE;connect_result=0;
    struct du_event answer={.type=DU_EV_DIALOG,.id=CONNECT_DIALOG,.index=0,.text="secret2"};event(&a->ui,&answer,a);assert(a->work.started);du_job_finish(&a->work);publish(a);
    assert(!a->notice && !strcmp(connected_password,"secret2") && !a->password[0] && cp_printer_is_offline(tmp,network)==0);
    e.id=CAPTURE;event(&a->ui,&e,a);assert(a->ui.dialog.kind==DU_DLG_INPUT);a->ui.dialog.kind=DU_DLG_NONE;
    answer=(struct du_event){.type=DU_EV_DIALOG,.id=CAPTURE_DIALOG,.index=0,.text="LPT4"};event(&a->ui,&answer,a);assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"LPT3"));
    answer.text="lpt2:";event(&a->ui,&answer,a);du_job_finish(&a->work);publish(a);assert(!cp_capture_get(tmp,1,&captured) && captured==network);
    answer.text="";event(&a->ui,&answer,a);du_job_finish(&a->work);publish(a);
    assert(!cp_capture_get(tmp,0,&captured) && captured==CP_PRINTERS && !cp_capture_get(tmp,1,&captured) && captured==CP_PRINTERS && !strcmp(a->port_labels[row],"\\\\SERVER\\LASER"));
    puts("PASS fx-netprint Add Printer network path, masked password, unavailable printer added offline, Connect, Capture Printer Port LPT1/LPT2 and end capture");
    char path[256];snprintf(path,sizeof(path),"%s/capture",tmp);assert(!unlink(path));
    snprintf(path,sizeof(path),"%s/printers",tmp);unlink(path);snprintf(path,sizeof(path),"%s/printers.ext",tmp);unlink(path);snprintf(path,sizeof(path),"%s/printers",tmp);snprintf(path,sizeof(path),"%s/SERVICE.CRD",tmp);assert(!unlink(path));assert(!rmdir(tmp));free(pixels);free(a);puts("printers UI: PASS (wizard validation, drivers, default, printer pause, job controls, purge, repaint)");return 0;
}
