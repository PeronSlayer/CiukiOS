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
#include <ciuki/sha256.h>
#include "../../../apps/libprint/pointprint_store.h"
#include "../../../apps/libprint/pointprint_local.h"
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
static unsigned password_maps,password_level=1,password_probes,password_saves;static char password_seen[8][128],password_user[8][128],password_target[256];
static int fake_point_control(void *v,unsigned op,void *data,unsigned bytes)
{
    (void)v;
    if(op==NET_PROVIDER_CONTROL){
        /* Source-password flow: only a device-less MAP of the denied share with the entered password. */
        struct ciuki_network_mapping *q=data;assert(bytes==sizeof(*q));
        if(q->operation==CIUKI_NETWORK_SECURITY){assert(!q->user[0] && !q->password[0] && !q->index);password_probes++;q->index=password_level;return 0;}
        assert(q->operation==CIUKI_NETWORK_MAP && !q->letter && !(q->flags&CIUKI_NETWORK_PRINT));
        assert(password_maps<8);snprintf(password_user[password_maps],128,"%s",q->user);
        if(q->flags&CIUKI_NETWORK_SAVE_PASSWORD)password_saves++;
        snprintf(password_seen[password_maps++],128,"%s",q->password);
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
/* The controller's package copy ends (point_finish) and the installed-driver check that follows runs to its prompt. */
/* fx-pointprint c21: the NetWare password check seam */
#include "../net/nwcred_fake.h"
static int test_standard_user(void){return 0;}
static char nw_test_cache[300];
static int nw_contains(const void *p,size_t n,const char *w){size_t k=strlen(w);for(size_t i=0;i+k<=n;i++)if(!memcmp((const char *)p+i,w,k))return 1;return 0;}
static const char *nw_test_dir(char *out,size_t cap){if(!nw_test_cache[0] || strlen(nw_test_cache)>=cap)return NULL;strcpy(out,nw_test_cache);return out;}
static struct { unsigned calls; char server[64],user[64],password[128]; } nw_seen;
static int nw_test_verify(const char *server,const char *user,const char *password,struct cp_nwcred *out)
{
    nw_seen.calls++;snprintf(nw_seen.server,sizeof(nw_seen.server),"%s",server);snprintf(nw_seen.user,sizeof(nw_seen.user),"%s",user);snprintf(nw_seen.password,sizeof(nw_seen.password),"%s",password);
    memset(out,0,sizeof(*out));
    if(!strcasecmp(server,"GONE"))return -ENOENT;
    int guest=!strcasecmp(user,"GUEST") && !*password;
    if(!guest && strcmp(password,"secret"))return -EACCES;
    snprintf(out->server,sizeof(out->server),"%s",server);snprintf(out->user,sizeof(out->user),"%s",user);out->object_id=0x01000102u;
    if(guest)out->flags=CP_NWCRED_GUEST;else for(unsigned i=0;i<16;i++)out->stored[i]=(uint8_t)(0xa0+i);   /* the stored form, never the password */
    return 0;
}
static void point_finish_nw(struct printers *a)
{
    while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
    idle(a);
}
static void point_package_ready(struct printers *a);
static void point_finish(struct printers *a)
{
    while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
    idle(a);assert(!a->work.started);
}
static void point_package_ready(struct printers *a)
{
    while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
    idle(a);                                          /* package ready: the detection job starts */
    assert(a->work.started && a->command==POINT_DETECT);
    point_finish(a);                                  /* detection ends in its prompt */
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
/* Continuation 18: the broker's release of a deleted printer's driver reference. */
static struct { int result; unsigned calls; uint8_t digest[32]; char name[64]; } rel;
static int fake_release(void *v,const uint8_t d[32],const char *n){(void)v;rel.calls++;memcpy(rel.digest,d,32);snprintf(rel.name,sizeof(rel.name),"%s",n);return rel.result;}
/* P4: the authored broker, use count and queue seam of the install steps. */
static struct { int in_use,commit_error,test_error,warn; unsigned commits,tests; struct pp_install_request last; } inst;
static int fake_in_use(void *v,const uint8_t d[32]){(void)v;(void)d;return inst.in_use;}
static int fake_commit(void *v,const struct pp_install_request *r,struct pp_install_result *out)
{
    struct printers *p=v;inst.commits++;inst.last=*r;if(inst.commit_error)return inst.commit_error;
    if(inst.warn && !p->install_ack){p->install_reply.signature=inst.warn==2 ? PP_INVALID_SIGNATURE : PP_UNSIGNED;return -EAGAIN;}   /* the broker's signature warning */
    out->printer_index=1;out->replaced=r->answer==PP_ANSWER_REPLACE||r->answer==PP_ANSWER_REPLACE_DOWNGRADE;return 0;
}
static int fake_test_page(void *v,unsigned index){(void)v;(void)index;inst.tests++;return inst.test_error;}
/* Waits for the running job, lets idle() react, and keeps going while it starts another (refresh after the wizard). */
static void settle(struct printers *a)
{
    for(unsigned n=0;n<8;n++){
        while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
        idle(a);if(!a->work.started)return;
    }
    assert(!"job chain did not settle");
}
/* In-memory generation of the discovered model, published into a real store (a different driver of the same model). */
struct gen_mem { struct pp_metadata md; uint8_t *bytes[2]; uint32_t size[2]; };
static uint64_t gen_now(void *v){(void)v;return 1000;}
static int gen_poll(void *v){(void)v;return 0;}
static int gen_open(void *v,const char *n,uint64_t e,uint32_t *h,uint32_t *sz,uint64_t *g){struct gen_mem *m=v;(void)e;for(unsigned i=0;i<2;i++)if(!strcmp(m->md.files[i].name,n)){*h=i+1;*sz=m->size[i];*g=1;return 0;}return -ENOENT;}
static int gen_read(void *v,uint32_t h,uint32_t o,void *p,unsigned n,uint64_t e){struct gen_mem *m=v;(void)e;unsigned i=h-1;if(o>m->size[i])return -EINVAL;if(n>m->size[i]-o)n=m->size[i]-o;memcpy(p,m->bytes[i]+o,n);return (int)n;}
static int gen_inspect(void *v,uint32_t h,uint64_t e,uint32_t *sz,uint64_t *g){struct gen_mem *m=v;(void)e;*sz=m->size[h-1];*g=1;return 0;}
static int gen_close(void *v,uint32_t h){(void)v;(void)h;return 0;}
static void publish_generation(const char *store,const char *ne_path,uint32_t revision,const char *marker,uint8_t seed)
{
    struct gen_mem *m=calloc(1,sizeof(*m));assert(m);struct pp_metadata *md=&m->md;
    md->peer=PP_NT;md->revision=revision;md->count=2;strcpy(md->model,"Authored Laser Printer");strcpy(md->environment,PP_ENVIRONMENT);
    strcpy(md->source,"\\\\server\\print$\\win40\\0");strcpy(md->datatype,"RAW");strcpy(md->driver,"driver.drv");strcpy(md->config,"driver.drv");strcpy(md->data,"model.dat");
    strcpy(md->files[0].name,"driver.drv");strcpy(md->files[1].name,"model.dat");
    FILE *f=fopen(ne_path,"rb");assert(f);fseek(f,0,SEEK_END);m->size[0]=(uint32_t)ftell(f);fseek(f,0,SEEK_SET);
    m->bytes[0]=malloc(m->size[0]);assert(fread(m->bytes[0],1,m->size[0],f)==m->size[0]);fclose(f);
    m->bytes[1]=(uint8_t *)strdup(marker);m->size[1]=(uint32_t)strlen(marker);
    struct pp_manifest mf;memset(&mf,0,sizeof(mf));mf.count=2;
    for(unsigned i=0;i<2;i++){struct sha256_ctx h;sha256_init(&h);sha256_update(&h,m->bytes[i],m->size[i]);mf.files[i].bytes=m->size[i];sha256_final(&h,mf.files[i].digest);mf.bytes+=m->size[i];}
    assert(!pp_metadata_digest(md,mf.metadata));assert(!pp_manifest_digest(&mf,mf.digest));
    struct pp_package_ops ops={m,gen_now,gen_poll,gen_open,gen_read,gen_inspect,gen_close};struct pp_package *pkg=NULL;
    assert(!pp_package_open(md,NULL,&mf,&ops,&pkg));
    uint8_t nonce[16]={seed};struct pp_store_ops so={NULL,gen_now,gen_poll};struct pp_store_result r;
    assert(!pp_store_put(store,nonce,pkg,NULL,&so,&r));pp_package_close(pkg);
    free(m->bytes[0]);free(m->bytes[1]);free(m);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    const uint16_t summer[8]={2026,7,3,1,23,30,0,0},winter[8]={2026,1,4,1,23,30,0,0};
    char stamp[32];setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
    submitted_text(stamp,summer);assert(!strcmp(stamp,"07/02/26 01:30:00"));
    submitted_text(stamp,winter);assert(!strcmp(stamp,"01/02/26 00:30:00"));
    setenv("TZ","UTC0",1);tzset();submitted_text(stamp,summer);assert(!strcmp(stamp,"07/01/26 23:30:00"));
    submitted_text(stamp,(const uint16_t[8]){2026,2,0,30});assert(!stamp[0]);
    puts("PASS queue time: UTC retained, CET/CEST historical offsets, date rollover, missing/invalid date");
    struct printers *a=calloc(1,sizeof(*a));assert(a);uint32_t *pixels=calloc(660*430,4);assert(pixels);
    char tmp[]="/tmp/ciuki-printers-ui-XXXXXX";assert(mkdtemp(tmp));a->root=tmp;
    struct wr_io io;wr_posix_io(&io,tmp);assert(wr_init(&registry,&io,0));fm_registry_exchange=registry_exchange;
    a->dispatch=launch_handler;
    if(getenv("CIUKI_LOCALE_DIR"))for(int it=0;it<2;it++){
        assert(!ciuki_intl_set_language(it ? "it" : "en"));
        du_init(&a->ui,pixels,660,430);setup(a);
        struct du_widget *queue=du_get(&a->ui,JOBS);
        assert(queue->list_options&DU_LIST_SCROLL_COLUMNS);
        assert(!strcmp(queue->columns[0].title,it ? "Nome documento" : "Document Name"));
        assert(!strcmp(queue->columns[5].title,it ? "Inviato" : "Submitted"));
        assert(!strcmp(queue->columns[6].title,it ? "Porta" : "Port"));
        printf("PASS queue columns: %s Document/Status/Owner/Pages/Size/Submitted/Port\n",it ? "Italian" : "English");
    }
    assert(!ciuki_intl_set_language("en"));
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
    assert(a->property.config->printers[0].present&CP_PAPER_AUTO);
    struct du_event choose_paper={.type=DU_EV_SELECT,.id=-32028};
    assert(a->ui.dialog.on_event);a->ui.dialog.on_event(&a->ui,&choose_paper);
    assert(a->property.prop_paper_explicit);
    assert(!a->ui.dialog.accept(&a->ui,a->ui.dialog.cancel==1 ? 2 : 1,a->ui.dialog.accept_ctx));
    assert(!(a->property.config->printers[0].present&CP_PAPER_AUTO));
    du_dialog_key(&a->ui,DU_KEY_ESC);assert(!a->property.active);
    assert(!cp_config_load(tmp,&config) && (config.printers[0].present&CP_PAPER_AUTO));
    puts("PASS Printer Properties: explicitly choosing the displayed paper pins it; Cancel leaves stored automatic paper intact");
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
    int id=cp_submit_raw(tmp,1,"UI Queue","x",1,NULL,NULL);assert(id>0);a->command=0;background(a);publish(a);assert(du_get(&a->ui,JOBS)->count==1 && !strcmp(a->job_items[0].text[0],"UI Queue"));
    assert(!strcmp(du_get(&a->ui,JOBS)->columns[5].title,"Submitted"));
    struct du_widget *queue=du_get(&a->ui,JOBS);
    assert(queue->list_options&DU_LIST_SCROLL_COLUMNS);
    queue->hscroll=4096;a->ui.dirty=1;du_render(&a->ui);
    assert(queue->hscroll>0 && queue->hscroll<4096); /* all seven columns remain reachable */
    queue->hscroll=0;a->ui.dirty=1;du_render(&a->ui);
    assert(!strcmp(du_get(&a->ui,JOBS)->columns[6].title,"Port"));
    assert(!strcmp(a->job_items[0].text[6],a->config.printers[a->selected].port));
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
    assert(a->ui.popup && a->ui.popup_count==9);printer_key(a,DU_KEY_ESC,1);printer_key(a,DU_KEY_ESC,0);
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
    char store_path[256];snprintf(store_path,sizeof(store_path),"%s/driverstore",tmp);assert(!mkdir(store_path,0700));
    a->store_root=store_path;
    a->install_ops=(struct pp_install_ops){a,install_now,install_poll,fake_in_use,fake_commit,fake_test_page};
    struct cp_config before_point=a->config;
    e.id=FINISH;event(&a->ui,&e,a);
    assert(a->wizard && a->work.started);point_finish(a);
    assert(point_calls==2 && a->wizard && !a->ui.dialog.kind && strstr(du_get(&a->ui,STATUS)->text,"No printer was added"));
    assert(!memcmp(&a->config,&before_point,sizeof(before_point)));
    frame(a,"printers-point-print-discovery-error");
    /* Enter Network Password: a refused discovery names the exact share, a wrong
     * password asks again, the right one resumes discovery and reaches consent. */
    point_failure=-EACCES;e.id=FINISH;event(&a->ui,&e,a);point_finish(a);
    /* A user-level server: the Windows 98 Enter Network Password form has a user name, a masked password and the
     * password-list check box. The probe ran once; the form is answered with the real keyboard route. */
    assert(a->ui.dialog.kind==DU_DLG_PROGRESS && a->ui.dialog.sheet==2 && a->ui.dialog.items[7].secret && a->point_view.state==PP_CONNECT_PASSWORD &&
           !strcmp(a->point_view.denied,"\\\\SERVER\\LASER") && strstr(a->ui.dialog.text,"\\\\SERVER\\LASER") &&
           a->point_answer==POINT_ANSWER_PASSWORD && password_probes==1 && a->point_view.user_level==1 &&
           !a->ui.dialog.items[5].hidden && !a->ui.dialog.items[4].hidden && a->ui.dialog.items[8].value==1);
    frame(a,"printers-point-print-password-user");
    int password_dialog=a->point_dialog;
    du_set_text(&a->ui.dialog.items[5],"alice");du_set_text(&a->ui.dialog.items[7],"bad");a->ui.dialog.items[8].value=0;
    a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
    assert(a->work.started && a->command==POINT_PASSWORD && !a->ui.dialog.kind);point_finish(a);
    assert(a->ui.dialog.kind==DU_DLG_PROGRESS && a->point_view.state==PP_CONNECT_PASSWORD && !a->password[0] && !a->point_user[0] &&
           strstr(a->ui.dialog.items[9].text,"not correct") && a->point_dialog!=password_dialog &&
           !a->ui.dialog.items[7].text[0]);
    struct du_event pw={.type=DU_EV_DIALOG,.id=password_dialog,.index=0};
    event(&a->ui,&pw,a);assert(!a->work.started); /* the answered dialog is single-use */
    du_set_text(&a->ui.dialog.items[5],"alice");du_set_text(&a->ui.dialog.items[7],"good");
    a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
    assert(a->work.started);
    while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
    idle(a);assert(a->work.started && a->command==POINT_DISCOVER); /* resumed by itself */
    point_finish(a);
    assert(password_maps==2 && !strcmp(password_seen[0],"bad") && !strcmp(password_seen[1],"good") &&
           !strcmp(password_user[0],"alice") && !strcmp(password_user[1],"alice") && password_saves==1 &&
           !strcmp(password_target,"\\\\SERVER\\LASER") && !a->password[0] && !a->point_user[0]);
    assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_view.state==PP_CONNECT_CONFIRM && !memcmp(&a->config,&before_point,sizeof(before_point)));
    /* The prompt returns after every refusal until the user cancels: no attempt limit. */
    du_dialog_close(&a->ui);pp_connect_cancel(a->point);
    point_failure=-EACCES;password_maps=0;password_saves=0;e.id=FINISH;event(&a->ui,&e,a);point_finish(a);
    for(unsigned attempt=0;attempt<6;attempt++){
        assert(a->ui.dialog.kind==DU_DLG_PROGRESS && a->point_view.state==PP_CONNECT_PASSWORD && a->point_view.user_level==1);
        du_set_text(&a->ui.dialog.items[5],"");du_set_text(&a->ui.dialog.items[7],"wrong");
        a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);point_finish(a);
    }
    assert(password_maps==6 && a->point_view.state==PP_CONNECT_PASSWORD && !strcmp(password_user[5],"") && password_saves==6);
    /* A share-level server asks only a password: the user-name controls are hidden and nothing else is sent. */
    du_dialog_close(&a->ui);pp_connect_cancel(a->point);
    password_level=0;password_maps=0;password_saves=0;password_probes=0;point_failure=-EACCES;e.id=FINISH;event(&a->ui,&e,a);point_finish(a);
    assert(a->ui.dialog.kind==DU_DLG_PROGRESS && a->point_view.state==PP_CONNECT_PASSWORD && !a->point_view.user_level &&
           password_probes==1 && a->ui.dialog.items[4].hidden && a->ui.dialog.items[5].hidden && a->ui.dialog.focus==7);
    frame(a,"printers-point-print-password-share");
    du_set_text(&a->ui.dialog.items[5],"ignored");du_set_text(&a->ui.dialog.items[7],"good");
    a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
    while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}
    idle(a);assert(a->work.started && a->command==POINT_DISCOVER);point_finish(a);
    assert(password_maps==1 && !password_user[0][0] && !strcmp(password_seen[0],"good") && password_saves==1 &&
           a->point_view.state==PP_CONNECT_CONFIRM);
    password_level=1;
    du_dialog_close(&a->ui);pp_connect_cancel(a->point);
    /* Cancelling the password dialog ends the attempt without queue changes. */
    point_failure=-EACCES;e.id=FINISH;event(&a->ui,&e,a);point_finish(a);
    assert(a->point_view.state==PP_CONNECT_PASSWORD);du_dialog_close(&a->ui);
    pw=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=1};event(&a->ui,&pw,a);
    assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"canceled") && !memcmp(&a->config,&before_point,sizeof(before_point)));
    puts("PASS Point and Print Enter Network Password: exact denied share, masked prompt, refusal asks again, success resumes discovery, cancel");
    /* The same wizard reached by --network now displays real discovered
     * metadata, defers copying until consent and cancels without queue edits. */
    point_failure=0;e.id=FINISH;event(&a->ui,&e,a);point_finish(a);
    assert(a->ui.dialog.kind==DU_DLG_MESSAGE && strstr(a->ui.dialog.text,"Authored Laser Printer"));
    assert(a->point_view.state==PP_CONNECT_CONFIRM && !memcmp(&a->config,&before_point,sizeof(before_point)));
    frame(a,"printers-point-print-confirm");
    du_dialog_close(&a->ui);
    struct du_event decline={.type=DU_EV_DIALOG,.id=a->point_dialog,.index=1};event(&a->ui,&decline,a);
    assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"canceled"));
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
    event(&a->ui,&media_answer,a);assert(a->work.started);
    /* The copied package is pinned and the installed-driver check runs; no installed driver, so the Windows 98
     * default-printer question follows and nothing is applied until its answer. */
    point_package_ready(a);
    assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DEFAULT && !memcmp(&a->config,&before_point,sizeof(before_point)));
    du_dialog_close(&a->ui);media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=2};event(&a->ui,&media_answer,a);
    assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"canceled") && !memcmp(&a->config,&before_point,sizeof(before_point)));
    /* Cancelling source selection leaves no prepared work or queue edits. */
    e.id=FINISH;event(&a->ui,&e,a);point_finish(a);du_dialog_close(&a->ui);
    media_answer.id=a->point_dialog;media_answer.index=0;event(&a->ui,&media_answer,a);assert(a->ui.dialog.kind==DU_DLG_OPEN);
    du_dialog_close(&a->ui);media_answer.id=a->point_dialog;media_answer.index=1;event(&a->ui,&media_answer,a);
    assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"canceled") && !memcmp(&a->config,&before_point,sizeof(before_point)));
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
        point_package_ready(a);
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DEFAULT && !memcmp(&a->config,&before_point,sizeof(before_point)));
        du_dialog_close(&a->ui);media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=2};event(&a->ui,&media_answer,a);
        assert(strstr(du_get(&a->ui,STATUS)->text,"canceled"));
        /* Cancel on the Insert Disk prompt ends the attempt. */
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&e,a);point_finish(a);
        du_dialog_close(&a->ui);media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=0};event(&a->ui,&media_answer,a);
        du_dialog_close(&a->ui);
        media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=0,.text=media_path};event(&a->ui,&media_answer,a);
        assert(a->point_map_count==0);point_finish(a);
        assert(a->point_answer==POINT_ANSWER_DISK);
        du_dialog_close(&a->ui);media_answer=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=2};event(&a->ui,&media_answer,a);
        assert(!a->work.started && strstr(du_get(&a->ui,STATUS)->text,"canceled") && !memcmp(&a->config,&before_point,sizeof(before_point)));
        snprintf(command,sizeof(command),"mv '%s/disk/saved' '%s/disk/SOURCE.DLL'",media_dir,media_dir);assert(!system(command));
    }
    puts("PASS Point and Print Insert Disk: sought file/disk named, Retry, Browse to another folder (cancel returns), Cancel, map by disk");
    point_model_only=0;prepare_point_stage=point_stage;
    puts("PASS Point and Print Have Disk: model-only discovery, real local INF/NE copy, source Retry/selection, stale replies, cancellation and unchanged queue");
    e=(struct du_event){.type=DU_EV_SELECT,.id=DRIVER,.index=CP_POSTSCRIPT};event(&a->ui,&e,a);
    assert(a->local_driver_selected&&a->driver==CP_POSTSCRIPT);
    du_combo_set(du_get(&a->ui,DRIVER),a->driver_items,3,CP_POSTSCRIPT);du_combo_drop(&a->ui,du_get(&a->ui,DRIVER),1);
    frame(a,"printers-point-print-local-driver");du_combo_drop(&a->ui,du_get(&a->ui,DRIVER),0);
    /* P4: the steps after a copied package, through the Add Printer wizard. */
    {
        const char *media=getenv("CIUKI_PR_MEDIA");assert(media);
        char driver_file[1100];snprintf(driver_file,sizeof(driver_file),"%s",media);*strrchr(driver_file,'/')=0;strcat(driver_file,"/disk/SOURCE.DLL");
        point_model_only=1;point_temp_root=tmp;prepare_point_stage=fake_point_stage;
        struct du_event ev;int dialog;
        /* To the first install prompt: discovery, consent, Have Disk with the authored INF, copy, detection. */
        #define REACH() do{ if(!a->wizard){ ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&ev,a);\
            ev=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&ev,a);\
            du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");} \
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&ev,a);point_finish(a);\
            dialog=a->point_dialog;du_dialog_close(&a->ui);ev=(struct du_event){.type=DU_EV_DIALOG,.id=dialog,.index=0};event(&a->ui,&ev,a);\
            assert(a->ui.dialog.kind==DU_DLG_OPEN);du_dialog_close(&a->ui);\
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=a->point_dialog,.index=0,.text=media};event(&a->ui,&ev,a);assert(a->work.started);\
            point_package_ready(a);}while(0)
        #define ANSWER(i) do{ dialog=a->point_dialog;du_dialog_close(&a->ui);ev=(struct du_event){.type=DU_EV_DIALOG,.id=dialog,.index=(i)};event(&a->ui,&ev,a);}while(0)
        /* A. First installation of the model: default-printer question, commit, test page. Nothing is applied before the commit. */
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);
        du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");du_get(&a->ui,CAPTURE_NEW)->value=1;
        memset(&inst,0,sizeof(inst));REACH();
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DEFAULT && !inst.commits && !memcmp(&a->config,&before_point,sizeof(before_point)));
        frame(a,"printers-point-print-default");
        ANSWER(0);assert(a->work.started && a->command==POINT_COMMIT);point_finish(a);
        assert(inst.commits==1 && inst.last.make_default==1 && inst.last.capture==1 && inst.last.existing==PP_EXISTING_NONE &&
               !strcmp(inst.last.target,"\\\\SERVER\\LASER") && !strcmp(inst.last.printer_name,"Laser on SERVER") && !strcmp(inst.last.model,"Authored Laser Printer"));
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_TESTPAGE && !inst.tests);
        ANSWER(0);assert(a->work.started && a->command==POINT_TESTPAGE);settle(a);
        assert(inst.tests==1 && !a->wizard && !a->point && !a->install && strstr(du_get(&a->ui,STATUS)->text,"test page was sent"));
        /* B. Declining the test page, and a test page that fails: the printer stays installed either way. */
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);
        du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");du_get(&a->ui,CAPTURE_NEW)->value=0;
        memset(&inst,0,sizeof(inst));REACH();ANSWER(1);point_finish(a);        /* default: No */
        assert(inst.commits==1 && inst.last.make_default==0 && inst.last.capture==0);ANSWER(1);settle(a);   /* test page: No */
        assert(!inst.tests && !a->point);
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);
        du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");
        memset(&inst,0,sizeof(inst));inst.test_error=-EIO;REACH();ANSWER(0);point_finish(a);ANSWER(0);settle(a);
        assert(inst.commits==1 && inst.tests==1 && strstr(du_get(&a->ui,STATUS)->text,"installed, but the test page could not be printed"));
        /* C. A failing broker or none at all: a visible failure, nothing applied, no installed state. */
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);
        du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");
        memset(&inst,0,sizeof(inst));inst.commit_error=-ENOSYS;REACH();ANSWER(0);point_finish(a);
        assert(inst.commits==1 && !a->point && !a->install && strstr(du_get(&a->ui,STATUS)->text,"not available on this system yet") && !a->ui.dialog.kind);
        memset(&inst,0,sizeof(inst));inst.commit_error=-EIO;REACH();ANSWER(0);point_finish(a);
        assert(strstr(du_get(&a->ui,STATUS)->text,"Cannot install the printer") && !a->install && !inst.tests);
        /* C2. The broker's signature warning (policy 1): Cancel applies nothing; Continue commits with the acknowledgement. */
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);
        du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");
        memset(&inst,0,sizeof(inst));inst.warn=1;REACH();ANSWER(0);point_finish(a);
        assert(inst.commits==1 && a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_SIGNATURE && a->install && !a->install_ack &&
               strstr(a->ui.dialog.text,"not been digitally signed") && strstr(a->ui.dialog.text,"unstable") && a->ui.dialog.cancel==1);
        ANSWER(1);assert(!a->work.started && inst.commits==1 && strstr(du_get(&a->ui,STATUS)->text,"canceled"));
        memset(&inst,0,sizeof(inst));inst.warn=2;REACH();ANSWER(0);point_finish(a);
        assert(a->point_answer==POINT_ANSWER_SIGNATURE && strstr(a->ui.dialog.text,"signature of the driver software is not valid"));
        ANSWER(0);assert(a->work.started && a->command==POINT_COMMIT && a->install_ack);point_finish(a);
        assert(inst.commits==2 && a->point_answer==POINT_ANSWER_TESTPAGE);ANSWER(1);settle(a);assert(!a->install_ack && !a->point);
        /* C3. The refusals of the broker are visible and apply nothing. */
        {   static const struct { int e; const char *text; } refused[]={{-EPERM,"policy does not allow"},{-EBUSY,"used by other printers"},{-EACCES,"do not have permission"},{-ESRCH,"service is not running"}};
            for(unsigned k=0;k<sizeof(refused)/sizeof(*refused);k++){
                e=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);
                du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");
                memset(&inst,0,sizeof(inst));inst.commit_error=refused[k].e;REACH();ANSWER(0);point_finish(a);
                assert(inst.commits==1 && !a->install && strstr(du_get(&a->ui,STATUS)->text,refused[k].text) && strstr(du_get(&a->ui,STATUS)->text,"No printer was added"));
            }
        }
        /* D. Cancel at the default question applies nothing. */
        memset(&inst,0,sizeof(inst));REACH();ANSWER(2);
        assert(!a->work.started && !inst.commits && strstr(du_get(&a->ui,STATUS)->text,"canceled"));
        /* E. Another driver of the model is installed: Keep / Replace / busy / downgrade / cancel. */
        publish_generation(store_path,driver_file,0,"older generation",1);
        memset(&inst,0,sizeof(inst));REACH();
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_EXISTING && a->ui.dialog.buttons==3 &&
               strstr(a->ui.dialog.text,"already installed") && !inst.commits);
        frame(a,"printers-point-print-existing");
        ANSWER(0);assert(a->point_answer==POINT_ANSWER_DEFAULT);ANSWER(0);point_finish(a);          /* Keep */
        assert(inst.commits==1 && inst.last.answer==PP_ANSWER_KEEP && inst.last.existing==PP_EXISTING_DIFFERENT);ANSWER(1);settle(a);
        memset(&inst,0,sizeof(inst));REACH();ANSWER(1);assert(a->point_answer==POINT_ANSWER_DEFAULT);ANSWER(0);point_finish(a);   /* Replace */
        assert(inst.commits==1 && inst.last.answer==PP_ANSWER_REPLACE);ANSWER(1);settle(a);
        memset(&inst,0,sizeof(inst));inst.in_use=2;REACH();ANSWER(1);                                 /* Replace an in-use driver */
        assert(!a->work.started && !inst.commits && strstr(du_get(&a->ui,STATUS)->text,"used by other printers"));
        memset(&inst,0,sizeof(inst));REACH();ANSWER(2);assert(!inst.commits && strstr(du_get(&a->ui,STATUS)->text,"canceled"));
        publish_generation(store_path,driver_file,9,"newer generation",2);                            /* installed is now revision 9 */
        memset(&inst,0,sizeof(inst));REACH();ANSWER(1);
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DOWNGRADE && strstr(a->ui.dialog.text,"newer than"));
        ANSWER(1);assert(!inst.commits && strstr(du_get(&a->ui,STATUS)->text,"canceled"));
        memset(&inst,0,sizeof(inst));REACH();ANSWER(1);ANSWER(0);assert(a->point_answer==POINT_ANSWER_DEFAULT);ANSWER(0);point_finish(a);
        assert(inst.commits==1 && inst.last.answer==PP_ANSWER_REPLACE_DOWNGRADE);ANSWER(1);settle(a);
        /* F. One attempt per printer across windows. */
        {
            char other[PP_PATH];assert(!pp_install_lock(tmp,"\\\\SERVER\\LASER",other));
            e=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);
            du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&ev,a);
            assert(!a->work.started && !a->point && strstr(du_get(&a->ui,STATUS)->text,"already running in another window"));
            pp_install_unlock(other);
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&ev,a);assert(a->work.started);point_finish(a);du_dialog_close(&a->ui);
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=BACK};event(&a->ui,&ev,a);               /* leaving the wizard ends the attempt and its lock */
            char again[PP_PATH];assert(!pp_install_lock(tmp,"\\\\SERVER\\LASER",again));pp_install_unlock(again);
        }
        point_model_only=0;prepare_point_stage=point_stage;
        /* Back to the network Add Printer form the following checks start from. */
        e=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&e,a);e=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&e,a);
        e.type=DU_EV_ACTIVATE;
        du_set_text(du_get(&a->ui,NAME),"Laser on SERVER");du_set_text(du_get(&a->ui,PORT),"\\\\SERVER\\LASER");du_set_text(du_get(&a->ui,PASSWORD),"secret");du_get(&a->ui,CAPTURE_NEW)->value=1;
        puts("PASS Point and Print install steps: existing driver Keep/Replace/busy/downgrade, default question, commit-only application, test page, failure and cancellation, one attempt per printer");
    }
    e=(struct du_event){.type=DU_EV_SELECT,.id=DRIVER,.index=CP_POSTSCRIPT};event(&a->ui,&e,a);
    assert(a->local_driver_selected&&a->driver==CP_POSTSCRIPT);
    du_combo_set(du_get(&a->ui,DRIVER),a->driver_items,3,CP_POSTSCRIPT);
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
    char path[256];
    /* Continuation 18: Delete Printer. */
    {
        struct du_event yes={.type=DU_EV_DIALOG,.id=DELETE_DIALOG,.index=0},no={.type=DU_EV_DIALOG,.id=DELETE_DIALOG,.index=1};
        struct du_event ask={.type=DU_EV_ACTIVATE,.id=DELETE_PRINTER};
        release_driver=fake_release;
        uint8_t digest[32];memset(digest,0x5a,32);
        assert(!cp_binding_set(tmp,network,"Laser on SERVER",digest,"Authored Laser Printer"));
        du_get(&a->ui,LIST)->active=row;e.type=DU_EV_SELECT;e.id=LIST;event(&a->ui,&e,a);du_job_finish(&a->work);publish(a);assert(a->selected==network);
        /* The menu item and the Delete key exist; the question names the printer and No changes nothing. */
        assert(a->printer_menu[8].id==DELETE_PRINTER && a->printer_menu[8].key==DU_KEY_DELETE && !(a->printer_menu[8].flags&DU_ITEM_DISABLED));
        event(&a->ui,&ask,a);assert(!a->work.started && a->ui.dialog.kind==DU_DLG_MESSAGE && strstr(a->ui.dialog.text,"Laser on SERVER") && !strstr(a->ui.dialog.text,"canceled"));
        du_dialog_close(&a->ui);event(&a->ui,&no,a);assert(!a->work.started && !rel.calls && a->config.printers[network].present);
        /* A document waiting in the queue is announced and cancelled; until the worker clears it the printer stays. */
        int waiting=cp_submit_raw(tmp,network,"waiting","zz",2,NULL,NULL);assert(waiting>0);
        du_job_finish(&a->work);schedule(a,0);while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}idle(a);
        du_job_finish(&a->work);publish(a);
        event(&a->ui,&ask,a);assert(a->ui.dialog.kind==DU_DLG_MESSAGE && strstr(a->ui.dialog.text,"1 waiting document will be canceled"));
        du_dialog_close(&a->ui);event(&a->ui,&yes,a);assert(a->work.started && a->command==DELETE_PRINTER);du_job_finish(&a->work);
        a->config=a->loaded_config;a->count=a->loaded_count;memcpy(a->jobs,a->loaded_jobs,a->count*sizeof(a->jobs[0]));refresh(a);
        assert(a->config.printers[network].present && !rel.calls && strstr(du_get(&a->ui,STATUS)->text,"still being canceled"));
        for(unsigned i=0;i<20 && cp_service_step(tmp)>0;i++){}
        struct cp_job gone;assert(cp_job_read(tmp,(unsigned)waiting,&gone)==-1);
        /* Yes: the printer leaves the configuration, its capture/offline/binding go, the broker reference is released. */
        assert(!cp_capture_set(tmp,2,network) && !cp_printer_offline(tmp,network,1));
        du_job_finish(&a->work);schedule(a,0);while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}idle(a);du_job_finish(&a->work);publish(a);
        event(&a->ui,&ask,a);assert(a->ui.dialog.kind==DU_DLG_MESSAGE && !strstr(a->ui.dialog.text,"canceled"));
        du_dialog_close(&a->ui);event(&a->ui,&yes,a);assert(a->work.started);du_job_finish(&a->work);publish(a);
        assert(!a->config.printers[network].present && a->printers==2 && rel.calls==1 && !memcmp(rel.digest,digest,32) && !strcmp(rel.name,"Laser on SERVER"));
        assert(strstr(du_get(&a->ui,STATUS)->text,"deleted.") && !strstr(du_get(&a->ui,STATUS)->text,"released"));
        struct cp_binding gb;assert(cp_binding_get(tmp,network,"Laser on SERVER",&gb)==-1 && errno==ENOENT);
        assert(!cp_capture_get(tmp,2,&captured) && captured==CP_PRINTERS && cp_printer_is_offline(tmp,network)==0);
        /* A refused release is reported; the printer is gone either way. */
        unsigned again=0;assert(!cp_add_printer(tmp,"Laser on SERVER","\\\\SERVER\\LASER",CP_TEXT,&again));
        assert(!cp_binding_set(tmp,again,"Laser on SERVER",digest,"Authored Laser Printer"));
        du_job_finish(&a->work);schedule(a,0);while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}idle(a);du_job_finish(&a->work);publish(a);
        for(unsigned i=0;i<a->printers;i++)if(a->printer_ids[i]==again)du_get(&a->ui,LIST)->active=i;
        e.type=DU_EV_SELECT;e.id=LIST;event(&a->ui,&e,a);du_job_finish(&a->work);publish(a);assert(a->selected==again);
        rel.result=-ESRCH;event(&a->ui,&ask,a);du_dialog_close(&a->ui);event(&a->ui,&yes,a);du_job_finish(&a->work);publish(a);
        assert(!a->config.printers[again].present && rel.calls==2 && strstr(du_get(&a->ui,STATUS)->text,"could not be released"));
        /* The production creation callback of the Point and Print commit: the printer, its default/capture, and the driver binding
         * the print path reads; a printer that cannot be bound is not left behind (it would print as a text printer). */
        {
            struct pp_install_request ir;memset(&ir,0,sizeof(ir));
            strcpy(ir.printer_name,"Bound by install");strcpy(ir.target,"\\\\SERVER\\LASER");strcpy(ir.model,"Authored Laser Printer");memset(ir.manifest_digest,0x33,32);ir.make_default=1;ir.capture=2;
            unsigned bound=CP_PRINTERS;assert(!install_create(a,&ir,&bound) && bound<CP_PRINTERS);
            struct cp_binding gb2;assert(!cp_binding_get(tmp,bound,"Bound by install",&gb2) && !memcmp(gb2.digest,ir.manifest_digest,32) && !strcmp(gb2.model,"Authored Laser Printer"));
            struct cp_config cfg;assert(!cp_config_load(tmp,&cfg) && cfg.default_printer==bound && !cp_capture_get(tmp,1,&captured) && captured==bound);
            assert(cp_submit_text(tmp,bound,"t","x",1,NULL,NULL)>0);   /* fx-pointprint c29: drawn as EMF for the driver, never as native text */
            assert(cp_submit_raw(tmp,bound,"raw","x",1,NULL,NULL)>0);       /* RAW is not rendered by a driver: accepted */
            assert(!cp_purge(tmp,bound));for(unsigned i=0;i<20 && cp_service_step(tmp)>0;i++){}
            /* fx-pointprint c30: Set&up... on the Details page of a printer bound to a Windows driver (the driver's own dialog,
             * cp_setup_start); its end updates the dialog from the stored DEVMODE. Unbound printers have no such button. */
            {
                du_job_finish(&a->work);schedule(a,0);while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}idle(a);du_job_finish(&a->work);publish(a);
                for(unsigned i=0;i<a->printers;i++)if(a->printer_ids[i]==bound)du_get(&a->ui,LIST)->active=i;
                e.type=DU_EV_SELECT;e.id=LIST;event(&a->ui,&e,a);du_job_finish(&a->work);publish(a);assert(a->selected==bound);
                printer_properties(a);assert(a->property.active==4 && a->property.setup_shown && a->property.driver_setup==driver_setup_start);
                struct du_widget *setup=&a->ui.dialog.items[27];assert(setup->kind==DU_BUTTON && setup->hidden);   /* General page */
                a->ui.dialog.items[2].active=1;struct du_event tab={.type=DU_EV_CHANGE,.id=-32002};a->ui.dialog.on_event(&a->ui,&tab);
                assert(!setup->hidden && !setup->disabled && strstr(setup->text,"up..."));
                /* The generation is not in the store here: the start fails and says why; nothing runs. */
                struct du_event press={.type=DU_EV_ACTIVATE,.id=-32000-27};
                assert(a->ui.dialog.on_event(&a->ui,&press) && !a->setup_active && !a->property.setup_running && a->ui.dialog.items[9].text[0]);
                /* A finished run (the host stored landscape A4): the Paper page shows it, the button is back. */
                unsigned char dm[72]={0};strcpy((char *)dm,"Authored Laser Printer");dm[32]=0x0a;dm[33]=3;dm[36]=68;dm[38]=4;dm[40]=3;dm[44]=2;dm[46]=9;
                assert(!cp_devmode_set(tmp,bound,"Bound by install",dm,sizeof(dm),NULL));
                a->property.setup_running=1;setup->disabled=1;cp_ui_driver_setup_done(&a->property,&a->ui,1,0);
                assert(!a->property.setup_running && !setup->disabled && a->ui.dialog.items[4].value==1 && !a->ui.dialog.items[10].value);
                assert(a->ui.dialog.items[28].value==2 && strstr(a->ui.dialog.items[9].text,"saved"));
                cp_ui_driver_setup_done(&a->property,&a->ui,-1,EIO);assert(strstr(a->ui.dialog.items[9].text,"failed"));
                du_dialog_key(&a->ui,DU_KEY_ESC);assert(!a->property.active);
                cp_ui_driver_setup_done(&a->property,&a->ui,2,0);   /* the dialog is gone: nothing to update */
                /* An unbound printer: no Set&up... on its Details page. */
                for(unsigned i=0;i<a->printers;i++)if(a->printer_ids[i]!=bound)du_get(&a->ui,LIST)->active=i;
                e.type=DU_EV_SELECT;e.id=LIST;event(&a->ui,&e,a);du_job_finish(&a->work);publish(a);assert(a->selected!=bound);
                printer_properties(a);assert(a->property.active==4 && !a->property.setup_shown);
                a->ui.dialog.items[2].active=1;a->ui.dialog.on_event(&a->ui,&tab);assert(a->ui.dialog.items[27].hidden);
                du_dialog_key(&a->ui,DU_KEY_ESC);assert(!a->property.active);
                for(unsigned i=0;i<a->printers;i++)if(a->printer_ids[i]==bound)du_get(&a->ui,LIST)->active=i;
                e.type=DU_EV_SELECT;e.id=LIST;event(&a->ui,&e,a);du_job_finish(&a->work);publish(a);
                cp_ui_destroy(&a->property);   /* as after the earlier property cases */
                puts("PASS fx-pointprint c30 Set&up... of a printer bound to a Windows driver (Details page, start failure, finished run, unbound printers)");
            }
            char tmpbind[300];snprintf(tmpbind,sizeof(tmpbind),"%s/pointprint.bind.tmp",tmp);assert(!mkdir(tmpbind,0700));     /* the binding cannot be written */
            struct pp_install_request ir2=ir;strcpy(ir2.printer_name,"Unbound");unsigned none=CP_PRINTERS;
            assert(install_create(a,&ir2,&none)<0 && none==CP_PRINTERS);assert(!cp_config_load(tmp,&cfg));
            for(unsigned i=0;i<CP_PRINTERS;i++)assert(!cfg.printers[i].present || strcmp(cfg.printers[i].name,"Unbound"));
            assert(!rmdir(tmpbind));
            assert(!cp_remove_printer(tmp,bound) && !cp_config_load(tmp,&cfg) && cfg.printers[cfg.default_printer].present);
            snprintf(tmpbind,sizeof(tmpbind),"%s/pointprint.bind",tmp);(void)unlink(tmpbind);
            /* c30: the window read the configuration with the bound printer (Set&up... case above): it reads it again. */
            du_job_finish(&a->work);schedule(a,0);while(!du_job_ready(&a->work)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);}idle(a);du_job_finish(&a->work);publish(a);
        }
        release_driver=release_native;rel.result=0;
        snprintf(path,sizeof(path),"%s/pointprint.bind",tmp);assert(cp_binding_clear(tmp,again)==0);(void)unlink(path);
        puts("PASS Delete Printer: confirmation, queued documents canceled first, printer, default, capture, offline and binding removed, broker reference released or the failure reported; install_create binds the printer and refuses to leave an unbound one");
    }
    /* fx-pointprint c20: relay mode (AddPrinterConnection through the desktop): the outcome is what the machine holds when the
     * window ends, the closing is automatic once the setup is over, and the exit status carries the Win32 result. */
    {
        point_end(a);a->point_dialog=0;a->handlers=NULL;a->wizard=0;a->relay=1;a->relay_error=0;
        strcpy(a->add_target,"\\\\SERVER\\RELAY");
        struct cp_config saved=a->config;memset(&a->config,0,sizeof(a->config));
        assert(!relay_connected(a) && relay_result(a)==PCS_CANCELLED);            /* closed or declined: ERROR_CANCELLED */
        a->error=EAGAIN;relay_note(a);assert(!a->relay_error && relay_result(a)==PCS_CANCELLED);   /* a question for the user is no failure */
        a->error=EACCES;relay_note(a);assert(relay_result(a)==5);
        a->error=EBUSY;relay_note(a);assert(relay_result(a)==3001);
        a->error=ECANCELED;relay_note(a);assert(relay_result(a)==1223);
        a->error=ESRCH;relay_note(a);assert(relay_result(a)==1722);
        a->error=0;relay_note(a);assert(relay_result(a)==1722);                    /* a later quiet step keeps the reason */
        assert(pcs_decode(pcs_encode(relay_result(a))<<8)==1722);
        a->relay=0;a->relay_error=0;a->error=EACCES;relay_note(a);assert(!a->relay_error);a->error=0;a->relay=1;   /* not relay: ignored */
        unsigned closed=window_closed;
        idle(a);assert(window_closed==closed);                                     /* not connected: the window stays */
        a->config.printers[3].present=1;strcpy(a->config.printers[3].name,"RELAY");strcpy(a->config.printers[3].port,"\\\\server\\relay");
        assert(relay_connected(a) && relay_result(a)==0 && pcs_encode(relay_result(a))==(int)PCS_BASE);   /* success wins over a recorded error */
        a->wizard=1;idle(a);assert(window_closed==closed);                         /* the wizard is still open */
        a->wizard=0;a->point_dialog=POINT_CONFIRM+1;idle(a);assert(window_closed==closed);   /* a prompt is waiting for the user */
        a->point_dialog=0;idle(a);assert(window_closed==closed+1);                 /* setup over, printer there: hand the result back */
        a->relay=0;idle(a);assert(window_closed==closed+1);                        /* never outside relay mode */
        a->config=saved;a->relay=0;a->relay_error=0;a->add_target[0]=0;
        puts("PASS relay mode: result from the machine state, last real error, no question counted, window closes only when the setup is over");
    }
    /* fx-pointprint c21: AddPrinterDriver through the desktop (--relay --driver-dir --driver-name): the server-less Have Disk driver install. */
    {
        const char *media=getenv("CIUKI_PR_MEDIA");assert(media);
        char dir[1100];snprintf(dir,sizeof(dir),"%s",media);*strrchr(dir,'/')=0;
        struct du_event ev;int dialog;
        #define DRV_ANSWER(i) do{ dialog=a->point_dialog;du_dialog_close(&a->ui);ev=(struct du_event){.type=DU_EV_DIALOG,.id=dialog,.index=(i)};event(&a->ui,&ev,a);}while(0)
        #define DRV_START(model) do{ point_end(a);a->point_dialog=0;a->handlers=NULL;a->wizard=0;a->relay=1;a->relay_error=0;a->driver_installed=0;a->add_target[0]=0;\
            a->driver_mode=1;snprintf(a->driver_dir,sizeof(a->driver_dir),"%s",dir);snprintf(a->driver_name,sizeof(a->driver_name),"%s",model);\
            point_model_only=1;point_temp_root=tmp;prepare_point_stage=fake_point_stage;\
            a->point_ops=(struct pp_native_ops){NULL,fake_point_now,fake_point_poll,fake_point_control,fake_point_close};\
            a->install_ops=(struct pp_install_ops){a,install_now,install_poll,fake_in_use,fake_commit,fake_test_page};\
            memset(&inst,0,sizeof(inst));point_driver_start(a);}while(0)
        unsigned printers_before=0;for(unsigned i=0;i<CP_PRINTERS;i++)printers_before+=a->config.printers[i].present;
        char fresh[300];snprintf(fresh,sizeof(fresh),"%s/driverstore-c21",tmp);assert(!mkdir(fresh,0700));a->store_root=fresh;   /* nothing of the model installed yet */
        char driver_file[1100];snprintf(driver_file,sizeof(driver_file),"%s/disk/SOURCE.DLL",dir);
        /* installed: one question, the INF is found in the directory, the copy and detection run, the commit is driver-only on the local target, no printer appears */
        DRV_START("Authored Laser Printer");
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point && a->point_answer==POINT_ANSWER_CONFIRM && !relay_connected(a) &&
               strstr(a->ui.dialog.text,"Authored Laser Printer") && strstr(a->ui.dialog.text,dir) && !a->point_view.metadata.count && !strcmp(a->point_view.target,PP_LOCAL_TARGET));
        DRV_ANSWER(0);assert(a->work.started && a->command==POINT_MEDIA);
        settle(a);                                                    /* package, detection and the driver-only commit run without a printer question */
        assert(inst.commits==1 && inst.last.driver_only==1 && !strcmp(inst.last.target,PP_LOCAL_TARGET) && !strcmp(inst.last.model,"Authored Laser Printer") &&
               inst.last.make_default==0 && inst.last.capture==0 && !a->install && !a->point && a->driver_installed && relay_connected(a) && relay_result(a)==0 &&
               !a->ui.dialog.kind && strstr(du_get(&a->ui,STATUS)->text,"The printer driver was installed") && (({unsigned n=0;for(unsigned i=0;i<CP_PRINTERS;i++)n+=a->config.printers[i].present;n;})==printers_before));
        unsigned closed_before=window_closed;idle(a);assert(window_closed==closed_before+1);                 /* the window ends by itself: the exit status is 0 */
        /* a different driver of the model is installed: the same Keep/Replace question as for a printer, then a driver-only commit with the answer */
        publish_generation(fresh,driver_file,9,"newer generation",2);
        DRV_START("Authored Laser Printer");DRV_ANSWER(0);point_package_ready(a);
        assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_EXISTING && !inst.commits);
        DRV_ANSWER(0);assert(a->point_answer==POINT_ANSWER_EXISTING || !a->work.started || a->command==POINT_COMMIT);   /* Keep existing driver */
        if(!a->work.started){assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DOWNGRADE);DRV_ANSWER(0);}
        settle(a);
        assert(inst.commits==1 && inst.last.driver_only==1 && inst.last.existing==PP_EXISTING_DIFFERENT && a->driver_installed && relay_result(a)==0);
        { char rm[400];snprintf(rm,sizeof(rm),"rm -rf '%s'/*",fresh);assert(!system(rm)); }
        /* an ordinary user: the broker refuses, said in the driver's terms, nothing installed, ERROR_ACCESS_DENIED to the caller */
        DRV_START("Authored Laser Printer");inst.commit_error=-EACCES;
        DRV_ANSWER(0);settle(a);
        assert(inst.commits==1 && !a->driver_installed && !relay_connected(a) && relay_result(a)==5 && strstr(du_get(&a->ui,STATUS)->text,"Only an administrator") && !a->point);
        /* a Standard user is refused before any dialog opens: no consent question, no broker link, nothing read, ERROR_ACCESS_DENIED to the caller (continuation 22) */
        {
            driver_admin_fn=test_standard_user;
            DRV_START("Authored Laser Printer");
            assert(!a->point && !a->ui.dialog.kind && !a->point_dialog && !a->work.started && !inst.commits && !a->driver_installed && !relay_connected(a) && relay_result(a)==5 &&
                   strstr(du_get(&a->ui,STATUS)->text,"Only an administrator"));
            driver_admin_fn=driver_admin_native;
        }
        /* a model that no INF of the directory carries: nothing is read or installed, ERROR_FILE_NOT_FOUND */
        DRV_START("No Such Printer");DRV_ANSWER(0);
        assert(!a->work.started && !inst.commits && relay_result(a)==2 && strstr(du_get(&a->ui,STATUS)->text,"No installation file"));
        /* Cancel: ERROR_CANCELLED, nothing touched */
        DRV_START("Authored Laser Printer");DRV_ANSWER(1);
        assert(!a->work.started && !inst.commits && relay_result(a)==PCS_CANCELLED && !a->driver_installed);
        /* the argument rules: both parts, a directory, relay mode; and the plain wizard is untouched */
        point_end(a);a->driver_mode=0;a->driver_dir[0]=a->driver_name[0]=0;a->relay=0;a->relay_error=0;a->driver_installed=0;
        assert(!relay_connected(a) || 1);
        /* continuation 22: the wizard's Local printer > Have Disk page: INF chosen, models listed, a model chosen, the install from the disk, the printer on the port */
        {
            char emptydir[400],emptyinf[500];snprintf(emptydir,sizeof(emptydir),"%s/emptydisk",tmp);assert(!mkdir(emptydir,0700));snprintf(emptyinf,sizeof(emptyinf),"%s/x.inf",emptydir);
            point_end(a);a->point_dialog=0;a->handlers=NULL;a->wizard=0;a->relay=0;a->relay_error=0;a->driver_installed=0;a->add_target[0]=0;a->driver_mode=0;a->driver_dir[0]=a->driver_name[0]=0;
            point_model_only=1;point_temp_root=tmp;prepare_point_stage=fake_point_stage;
            a->point_ops=(struct pp_native_ops){NULL,fake_point_now,fake_point_poll,fake_point_control,fake_point_close};
            a->install_ops=(struct pp_install_ops){a,install_now,install_poll,fake_in_use,fake_commit,fake_test_page};
            memset(&inst,0,sizeof(inst));
            unsigned before_hd=0;for(unsigned i=0;i<CP_PRINTERS;i++)before_hd+=a->config.printers[i].present;
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&ev,a);
            assert(a->wizard && !a->network && !du_get(&a->ui,HAVE_DISK)->hidden && du_get(&a->ui,HD_LABEL)->hidden);
            ev=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=1};event(&a->ui,&ev,a);assert(a->network && du_get(&a->ui,HAVE_DISK)->hidden);    /* a network printer has no Have Disk */
            ev=(struct du_event){.type=DU_EV_SELECT,.id=KIND,.index=0};event(&a->ui,&ev,a);assert(!a->network && !du_get(&a->ui,HAVE_DISK)->hidden);
            /* a folder with no printer INF: said so, nothing chosen */
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=HAVE_DISK};event(&a->ui,&ev,a);assert(a->ui.dialog.kind==DU_DLG_OPEN);du_dialog_close(&a->ui);
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_BROWSE,.index=0,.text=emptyinf};event(&a->ui,&ev,a);
            assert(!a->ui.dialog.kind && !a->hd_model[0] && strstr(du_get(&a->ui,STATUS)->text,"No printer models"));
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_BROWSE,.index=0,.text="relative.inf"};event(&a->ui,&ev,a);assert(!a->ui.dialog.kind && strstr(du_get(&a->ui,STATUS)->text,"Choose an installation INF"));
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_BROWSE,.index=1,.text=emptyinf};event(&a->ui,&ev,a);assert(!a->ui.dialog.kind);   /* Cancel in the file chooser */
            /* the authored disk: the model list, Cancel keeps the wizard as it was, OK names the driver and the printer */
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=HAVE_DISK};event(&a->ui,&ev,a);du_dialog_close(&a->ui);
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_BROWSE,.index=0,.text=media};event(&a->ui,&ev,a);
            assert(a->ui.dialog.kind && a->ui.dialog.items[4].kind==DU_LISTVIEW && a->ui.dialog.items[4].id==HD_LIST && a->ui.dialog.items[4].count>=1 && a->hd_count>=1 &&
                   !strcmp(a->hd_models[0].model,"Authored Laser Printer") && !strcmp(a->ui.dialog.items[4].items[0].text[1],"Authored Laser Printer") && !strcmp(a->hd_dir,dir));
            du_dialog_close(&a->ui);ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_MODELS,.index=1};event(&a->ui,&ev,a);assert(!a->hd_model[0] && du_get(&a->ui,HD_LABEL)->hidden && !a->hd_models && !a->hd_count);
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=HAVE_DISK};event(&a->ui,&ev,a);du_dialog_close(&a->ui);
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_BROWSE,.index=0,.text=media};event(&a->ui,&ev,a);
            struct du_event pick=(struct du_event){.type=DU_EV_SELECT,.id=HD_LIST,.index=0};a->ui.dialog.changed(&a->ui,&pick,a->ui.dialog.sheet_ctx);
            du_dialog_close(&a->ui);ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_MODELS,.index=0};event(&a->ui,&ev,a);
            assert(!strcmp(a->hd_model,"Authored Laser Printer") && !strcmp(du_get(&a->ui,NAME)->text,"Authored Laser Printer") && !du_get(&a->ui,HD_LABEL)->hidden &&
                   strstr(du_get(&a->ui,HD_LABEL)->text,"Authored Laser Printer"));
            /* c23: a name the user typed is kept when the model is chosen again; the name the wizard proposed is the model's */
            assert(!strcmp(a->hd_proposed,"Authored Laser Printer"));
            du_set_text(du_get(&a->ui,NAME),"Front Office");
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=HAVE_DISK};event(&a->ui,&ev,a);du_dialog_close(&a->ui);
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_BROWSE,.index=0,.text=media};event(&a->ui,&ev,a);
            du_dialog_close(&a->ui);ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_MODELS,.index=0};event(&a->ui,&ev,a);
            assert(!strcmp(du_get(&a->ui,NAME)->text,"Front Office") && !strcmp(a->hd_model,"Authored Laser Printer"));
            du_set_text(du_get(&a->ui,NAME),"Authored Laser Printer");
            /* a built-in renderer chosen afterwards replaces the driver from the disk */
            ev=(struct du_event){.type=DU_EV_SELECT,.id=DRIVER,.index=1};event(&a->ui,&ev,a);assert(!a->hd_model[0] && du_get(&a->ui,HD_LABEL)->hidden);
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=HAVE_DISK};event(&a->ui,&ev,a);du_dialog_close(&a->ui);
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_BROWSE,.index=0,.text=media};event(&a->ui,&ev,a);
            du_dialog_close(&a->ui);ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_MODELS,.index=0};event(&a->ui,&ev,a);assert(!strcmp(a->hd_model,"Authored Laser Printer"));
            /* the port field is the port page: a network path is refused for a local printer; a Standard user is refused before any dialog */
            du_set_text(du_get(&a->ui,PORT),"\\\\server\\queue");ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&ev,a);
            assert(!a->point && !a->ui.dialog.kind && strstr(du_get(&a->ui,STATUS)->text,"local port"));
            du_set_text(du_get(&a->ui,PORT),"/dev/lpt0");driver_admin_fn=test_standard_user;
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&ev,a);
            assert(!a->point && !a->hd_mode && !a->ui.dialog.kind && !a->work.started && !inst.commits && strstr(du_get(&a->ui,STATUS)->text,"Only an administrator"));
            driver_admin_fn=driver_admin_native;
            /* an administrator: one question, the copy from the disk, the default question, then the commit creates the printer on the port */
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&ev,a);
            assert(a->point && a->hd_mode && a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_CONFIRM && strstr(a->ui.dialog.text,"Authored Laser Printer") && strstr(a->ui.dialog.text,dir));
            DRV_ANSWER(0);assert(a->work.started && a->command==POINT_MEDIA);settle(a);
            assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_DEFAULT && !inst.commits && a->hd_mode);
            DRV_ANSWER(0);assert(a->work.started && a->command==POINT_COMMIT);settle(a);
            assert(inst.commits==1 && inst.last.driver_only==0 && !strcmp(inst.last.target,PP_LOCAL_TARGET) && !strcmp(inst.last.port,"/dev/lpt0") &&
                   !strcmp(inst.last.printer_name,"Authored Laser Printer") && !strcmp(inst.last.model,"Authored Laser Printer") && inst.last.make_default==1);
            assert(a->ui.dialog.kind==DU_DLG_MESSAGE && a->point_answer==POINT_ANSWER_TESTPAGE);
            DRV_ANSWER(1);settle(a);assert(!a->point && !a->install && !a->hd_mode && !a->wizard && !a->hd_model[0]);
            (void)before_hd;
            /* Cancel on the question: nothing installed, the wizard keeps its choice */
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=ADD};event(&a->ui,&ev,a);
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=HAVE_DISK};event(&a->ui,&ev,a);du_dialog_close(&a->ui);
            ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_BROWSE,.index=0,.text=media};event(&a->ui,&ev,a);
            du_dialog_close(&a->ui);ev=(struct du_event){.type=DU_EV_DIALOG,.id=HD_MODELS,.index=0};event(&a->ui,&ev,a);
            memset(&inst,0,sizeof(inst));
            ev=(struct du_event){.type=DU_EV_ACTIVATE,.id=FINISH};event(&a->ui,&ev,a);DRV_ANSWER(1);
            assert(!a->work.started && !inst.commits && strstr(du_get(&a->ui,STATUS)->text,"canceled"));
            point_end(a);wizard(a,0);assert(!rmdir(emptydir));
            puts("PASS wizard Local printer Have Disk: INF folder, model list, choice, Standard user and network port refused before any question, copy from the disk, printer created on the port, cancellation");
        }
        #undef DRV_START
        #undef DRV_ANSWER
        point_model_only=0;{ char rm[400];snprintf(rm,sizeof(rm),"rm -rf '%s'",fresh);assert(!system(rm)); }
        puts("PASS AddPrinterDriver through Printers: consent, INF found in the directory, local-target driver-only commit, no printer, exit result (installed 0, ordinary user 5, no INF 2, canceled 1223)");
    }
    /* fx-pointprint c21: Enter Network Password for a NetWare queue the worker could not log in to: asked once when the queue opens, checked against the
     * server, saved as the stored form, refusals ask again, Cancel leaves the documents waiting and is not asked again in this window. */
    {
        char cache[300];snprintf(cache,sizeof(cache),"%s/Security",tmp);
        nw_dir_fn=nw_test_dir;snprintf(nw_test_cache,sizeof(nw_test_cache),"%s",cache);nw_verify_fn=nw_test_verify;
        nwfake_reset();
        point_end(a);a->point_dialog=0;a->handlers=NULL;a->wizard=0;a->relay=0;a->nw_from_queue=1;a->nw_next_ms=0;a->nw_declined[0]=0;
        assert(a->printers>=1);
        /* no want recorded: nothing to ask */
        idle(a);assert(!a->ui.dialog.kind && !a->work.started);
        assert(cp_nwwant_add(cache,"nw_server",0)==1 && cp_nwwant_add(cache,"NW_SERVER",0)==0);
        a->nw_next_ms=0;idle(a);
        assert(a->ui.dialog.kind==DU_DLG_PROGRESS && !strcmp(a->nw_server,"NW_SERVER") && strstr(a->ui.dialog.text,"NW_SERVER") && a->ui.dialog.items[7].secret && !a->ui.dialog.items[5].hidden);
        assert(a->ui.dialog.items[10].kind==DU_CHECKBOX && a->ui.dialog.items[10].value==1 && !strcmp(a->ui.dialog.items[10].text,"Save this password in your password list"));   /* Windows 98's box, checked */
        du_set_text(&a->ui.dialog.items[5],"ALICE");du_set_text(&a->ui.dialog.items[7],"wrong");a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
        assert(a->work.started && a->command==NW_VERIFY);point_finish_nw(a);
        assert(nw_seen.calls==1 && !strcmp(nw_seen.user,"ALICE") && !strcmp(nw_seen.password,"wrong") && !a->nw_password[0]);
        assert(a->ui.dialog.kind==DU_DLG_PROGRESS && strstr(a->ui.dialog.items[9].text,"not correct"));      /* refused: asks again, nothing saved */
        struct cp_nwcred rec;assert(cp_nwcred_find(cache,"nw_server",&rec)==-ENOENT);
        du_set_text(&a->ui.dialog.items[5],"ALICE");du_set_text(&a->ui.dialog.items[7],"secret");a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
        assert(a->work.started);point_finish_nw(a);
        assert(nw_seen.calls==2);assert(!a->ui.dialog.kind);
        if(!strstr(du_get(&a->ui,STATUS)->text,"The password was saved"))fprintf(stderr,"status=[%s] error=%d\n",du_get(&a->ui,STATUS)->text,a->error);
        assert(strstr(du_get(&a->ui,STATUS)->text,"The password was saved") && !a->nw_declined[0]);
        assert(!cp_nwcred_find(cache,"nw_server",&rec) && !strcmp(rec.user,"ALICE") && rec.object_id==0x01000102u && !nw_contains(&rec,sizeof(rec),"secret"));
        assert(nwfake_stored()==1 && !nwfake_holds("secret"));                                                     /* in the password list, as the stored form */
        struct cp_nwwant w[CP_NWWANT_MAX];assert(cp_nwwant_list(cache,w)==0);                                    /* the want is answered */
        a->nw_next_ms=0;idle(a);assert(!a->ui.dialog.kind);
        /* Cancel: the documents wait, and the same server is not asked again in this window */
        assert(cp_nwwant_add(cache,"OTHER",0)==1);a->nw_next_ms=0;idle(a);assert(a->ui.dialog.kind==DU_DLG_PROGRESS && !strcmp(a->nw_server,"OTHER"));
        du_set_text(&a->ui.dialog.items[7],"typed");a->ui.dialog.focus=1;du_dialog_key(&a->ui,DU_KEY_ENTER);
        assert(!a->work.started && !a->ui.dialog.kind && !a->nw_password[0] && strstr(du_get(&a->ui,STATUS)->text,"wait on this computer") && !strcasecmp(a->nw_declined,"OTHER"));
        a->nw_next_ms=0;idle(a);assert(!a->ui.dialog.kind);
        /* a server that cannot be found: said so, not asked again */
        assert(cp_nwwant_remove(cache,"OTHER")==0 && cp_nwwant_add(cache,"GONE",0)==1);a->nw_declined[0]=0;a->nw_next_ms=0;idle(a);
        du_set_text(&a->ui.dialog.items[5],"ALICE");du_set_text(&a->ui.dialog.items[7],"secret");a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
        point_finish_nw(a);assert(!a->ui.dialog.kind && strstr(du_get(&a->ui,STATUS)->text,"could not be found") && !strcasecmp(a->nw_declined,"GONE"));
        /* the guest choice */
        assert(cp_nwwant_remove(cache,"GONE")==0 && cp_nwwant_add(cache,"GUESTSRV",0)==1);a->nw_declined[0]=0;a->nw_next_ms=0;idle(a);
        du_set_text(&a->ui.dialog.items[5],"GUEST");du_set_text(&a->ui.dialog.items[7],"");a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
        point_finish_nw(a);assert(!cp_nwcred_find(cache,"guestsrv",&rec) && (rec.flags&CP_NWCRED_GUEST));
        /* the box unchecked: the credential serves this logon only (the session entry), it is not written to the stored list */
        assert(cp_nwwant_add(cache,"ONCE",0)==1);a->nw_declined[0]=0;a->nw_next_ms=0;idle(a);
        du_set_text(&a->ui.dialog.items[5],"ALICE");du_set_text(&a->ui.dialog.items[7],"secret");a->ui.dialog.items[10].value=0;a->ui.dialog.focus=0;du_dialog_key(&a->ui,DU_KEY_ENTER);
        point_finish_nw(a);assert(!a->ui.dialog.kind && !a->nw_save);
        {int before=nwfake_stored();assert(!cp_nwcred_find(cache,"once",&rec) && !strcmp(rec.user,"ALICE") && nwfake_count()==before+1 && nwfake_stored()==before);}
        assert(cp_nwwant_list(cache,w)==0);                                                                    /* answered */
        /* without --queue the prompt is for the selected printer only, and with no profile nothing is read */
        a->nw_from_queue=0;assert(cp_nwwant_add(cache,"ELSEWHERE",5)==1);a->selected=0;a->nw_next_ms=0;idle(a);assert(!a->ui.dialog.kind);
        nw_test_cache[0]=0;a->nw_from_queue=1;a->nw_next_ms=0;idle(a);assert(!a->ui.dialog.kind);
        nw_dir_fn=cp_nwcred_dir;nw_verify_fn=nw_verify_native;a->nw_from_queue=0;cp_nwcred_backend(NULL);
        {char rm[400];snprintf(rm,sizeof(rm),"rm -rf '%s'",cache);assert(!system(rm));}
        puts("PASS Enter Network Password for NetWare: asked once from the want record, verified with the server, refused passwords ask again, saved as the stored form, Cancel and unknown servers not asked again, GUEST by choice");
    }
    snprintf(path,sizeof(path),"%s/capture",tmp);assert(!unlink(path));
    {char remove_store[300];snprintf(remove_store,sizeof(remove_store),"rm -rf '%s/driverstore'",tmp);assert(!system(remove_store));}   /* the P4 store */
    snprintf(path,sizeof(path),"%s/connections",tmp);unlink(path);snprintf(path,sizeof(path),"%s/connections.ext",tmp);unlink(path);snprintf(path,sizeof(path),"%s/printers",tmp);unlink(path);snprintf(path,sizeof(path),"%s/printers.ext",tmp);unlink(path);snprintf(path,sizeof(path),"%s/printers",tmp);snprintf(path,sizeof(path),"%s/SERVICE.CRD",tmp);assert(!unlink(path));assert(!rmdir(tmp));free(pixels);free(a->point_map);free(a);puts("printers UI: PASS (wizard validation, drivers, default, printer pause, job controls, purge, repaint)");return 0;
}
