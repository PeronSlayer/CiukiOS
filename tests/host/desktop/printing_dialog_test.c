/* G31 controller fixture: real queue/rendering, tiny modal host boundary.
 * SPDX-License-Identifier: MIT */
#include <unistd.h>
#include "../../../apps/libprint/dialog.h"
#include <assert.h>
#include <errno.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static struct du_ui ui;
void du_set_text(struct du_widget *w,const char *s) { snprintf(w->text,sizeof(w->text),"%s",s); }
int du_message(struct du_ui *u,int id,const char *title,const char *text,int icon,const char *const *buttons,unsigned count,int def,int cancel)
{
    (void)text;(void)icon;(void)buttons;(void)count;(void)def;
    memset(&u->dialog,0,sizeof(u->dialog));u->dialog.kind=DU_DLG_MESSAGE;
    u->dialog.id=id;u->dialog.count=2;u->dialog.cancel=cancel;
    snprintf(u->dialog.title,sizeof(u->dialog.title),"%s",title);
    return 0;
}
/* fx-owned-dialogs-2: the toolkit's placement and dialog stack, as libdeskui
 * has them without the window glue (centred in the window, no stack). */
void du_dialog_place(struct du_ui *u,int w,int h)
{
    if (w>u->canvas.width-8) w=u->canvas.width-8;
    if (h>u->canvas.height-8) h=u->canvas.height-8;
    u->dialog.box=(struct du_rect){(u->canvas.width-w)/2,(u->canvas.height-h)/2,w,h};
}
void du_dialog_nest(struct du_ui *u) { (void)u; }
/* The Sample is drawn only by the real toolkit (printers_test.c and the l10n review frames pin it). */
const struct desk_theme *desk_theme;
void du_fill(struct du_canvas *c,struct du_rect r,uint32_t color) { (void)c;(void)r;(void)color; }
void du_outline(struct du_canvas *c,struct du_rect r,uint32_t color) { (void)c;(void)r;(void)color; }
unsigned du_dialog_depth(const struct du_ui *u) { (void)u; return 0; }
int du_dialog_id(const struct du_ui *u) { return u->dialog.kind ? u->dialog.id : 0; }
struct prepare_seen { int calls, fail; unsigned last_driver; struct cp_page last_page; };
static int prepare(void *ctx,const struct cp_page *page,unsigned driver,struct cp_doc *out)
{
    struct prepare_seen *s=ctx;s->calls++;s->last_driver=driver;s->last_page=*page;
    if (s->fail) return s->fail;
    memset(out,0,sizeof(*out));out->pages=1;out->nops=1;out->ops=calloc(1,sizeof(*out->ops));
    out->text=strdup("x");out->text_bytes=1;out->plain=strdup("x");out->plain_bytes=1;
    out->ops[0]=(struct cp_op){.kind=CP_OP_TEXT,.size=20,.page=1,.x=100,.y=200,.length=1};
    return 0;
}
/* The toolkit's change event for an edit of the Print dialog; the controller refreshes Collate from the copy count. */
static int print_event_probe(struct cp_ui *p)
{
    struct du_event change={.type=DU_EV_CHANGE,.id=-32005};(void)p;
    return !ui.dialog.on_event(&ui,&change);
}
struct seen2_t { int calls,selection,uncollated;unsigned source,driver; };
static int prepare2(void *ctx,const struct cp_request *request,struct cp_doc *out)
{
    struct seen2_t *s=ctx;s->calls++;s->selection=request->selection;s->uncollated=request->uncollated;s->source=request->source;s->driver=request->driver;
    memset(out,0,sizeof(*out));out->pages=1;out->nops=1;out->ops=calloc(1,sizeof(*out->ops));
    out->text=strdup("x");out->text_bytes=1;out->plain=strdup("x");out->plain_bytes=1;
    out->ops[0]=(struct cp_op){.kind=CP_OP_TEXT,.size=20,.page=1,.x=100,.y=200,.length=1};
    return 0;
}
static void complete(struct cp_ui *p,int button)
{
    int id=ui.dialog.id;
    assert(!ui.dialog.accept || !ui.dialog.accept(&ui,button,ui.dialog.accept_ctx));
    ui.dialog.kind=0;
    struct du_event e={.type=DU_EV_DIALOG,.id=id,.index=button};
    assert(cp_ui_event(p,&ui,&e));
}
static unsigned rendered,released;
static int render_document(void *doc,FILE *f,unsigned driver,const struct cp_page *page)
{
    rendered++;assert(driver==CP_POSTSCRIPT && page->copies==2 && page->first==0 && page->last==0);
    fputs("%!PS-Adobe-3.0\n%%Page: 1 1\nshowpage\n%%Page: 2 2\nshowpage\n",f);
    if(*(int *)doc) { errno=EIO;return -1; }return 0;
}
static void release_document(void *doc) { released++;free(doc); }
static void document_offer(struct cp_ui *p)
{ int *doc=calloc(1,sizeof(*doc));assert(doc);cp_ui_document(p,&ui,"Web document",doc,render_document,release_document); }
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==2);
    struct cp_ui p={.root=argv[1]};ui.canvas.width=640;ui.canvas.height=440;
    assert(!cp_init(p.root));
    struct cp_config *cfg=malloc(sizeof(*cfg));assert(cfg && !cp_config_load(p.root,cfg));
    cfg->printers[0].driver=CP_POSTSCRIPT;assert(!cp_config_save(p.root,cfg));free(cfg);
    cp_ui_setup(&p,&ui);struct cp_page before=p.page;
    du_set_text(&ui.dialog.items[3],"0 0");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
    assert(!memcmp(&before,&p.page,sizeof(before)));
    du_set_text(&ui.dialog.items[3],"595pt");du_set_text(&ui.dialog.items[15],"842pt");complete(&p,1);
    assert(!memcmp(&before,&p.page,sizeof(before)) && !p.source_explicit);
    cp_ui_setup(&p,&ui);du_set_text(&ui.dialog.items[3],"595pt");du_set_text(&ui.dialog.items[15],"842pt");
    du_set_text(&ui.dialog.items[5],"18pt");du_set_text(&ui.dialog.items[6],"24pt");du_set_text(&ui.dialog.items[7],"30pt");du_set_text(&ui.dialog.items[8],"36pt");complete(&p,0);
    assert(p.page.width==595 && p.page.height==842 && p.page.left==18 && p.page.bottom==36);
    char text[]="unsaved text";
    cp_ui_text(&p,&ui,"Unsaved",text,strlen(text));assert(p.snapshot && !memcmp(p.snapshot,text,strlen(text)));
    text[0]='X';assert(((char *)p.snapshot)[0]=='u');complete(&p,1);assert(!p.snapshot && !p.job.started);
    struct cp_job job;assert(cp_job_read(p.root,1,&job));
    cp_ui_text(&p,&ui,"Unsaved","print me",8);
    ui.dialog.items[2].value=9;assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
    ui.dialog.items[2].value=0;du_set_text(&ui.dialog.items[5],"2");ui.dialog.items[13].value=1;du_set_text(&ui.dialog.items[12],"3");du_set_text(&ui.dialog.items[14],"1");
    assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
    du_set_text(&ui.dialog.items[5],"2");ui.dialog.items[13].value=0;ui.dialog.items[6].value=1;
    du_set_text(&ui.dialog.items[7],"relative.prn");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
    du_set_text(&ui.dialog.items[7],"/Documents/test-output.ps");complete(&p,0);
    struct timespec began,now;clock_gettime(CLOCK_MONOTONIC,&began);
    while(!du_job_ready(&p.job)) { struct timespec pause={.tv_sec=0,.tv_nsec=1000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&now);assert(now.tv_sec-began.tv_sec<10); }
    ui.dialog.kind=DU_DLG_MESSAGE;cp_ui_poll(&p,&ui);assert(p.job.started); /* preserve a save prompt */
    ui.dialog.kind=0;cp_ui_poll(&p,&ui);assert(!p.job.started && !p.snapshot && p.result>0);
    assert(!cp_job_read(p.root,(unsigned)p.result,&job));assert(job.page.copies==2 && !strcmp(job.title,"Unsaved"));
    assert(!strcmp(job.target,"/Documents/test-output.ps"));
    ui.dialog.kind=0;uint32_t image[]={0xff0000,0x00ff00,0x0000ff,0xffffff};
    cp_ui_image(&p,&ui,"Image",image,2,2);assert(p.image && p.width==2 && p.height==2 && p.bytes==16);
    image[0]=0;assert(((uint32_t *)p.snapshot)[0]==0xff0000);
    p.config->printers[0].driver=CP_TEXT;assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
    assert(strstr(ui.dialog.items[9].text,"Pictures require"));
    p.config->printers[0].driver=CP_PCL;p.page.width=600;
    assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx) && strstr(ui.dialog.items[9].text,"Letter, Legal or A4"));
    complete(&p,1);
    ui.dialog.kind=0;p.page.width=595;
    /* G28b: a formatted document is laid out for the chosen printer when OK is pressed, then written by the worker */
    {
        struct prepare_seen seen = {0};
        struct cp_page start = {595, 842, 1, 36, 54, 36, 54, 1, 0, 0};   /* A4 landscape, margins in points */
        cp_ui_doc(&p, &ui, "Formatted", &start, prepare, &seen);
        assert(ui.dialog.kind && p.formatted && p.page.width == 595 && p.page.landscape == 1 && p.page.left == 36 && !seen.calls);
        complete(&p, 1); assert(!p.formatted && !seen.calls && !p.job.started);   /* cancel: nothing is prepared */
        seen.fail = -ENOMEM;   /* the layout fails: the user is told and no job starts */
        cp_ui_doc(&p, &ui, "Formatted", &start, prepare, &seen);
        cp_ui_doc(&p, &ui, "Ignored", NULL, prepare, &seen);   /* a dialog is open: this request is ignored */
        assert(!ui.dialog.accept(&ui, 0, ui.dialog.accept_ctx));
        complete(&p, 0);
        assert(seen.calls == 1 && seen.last_driver == CP_POSTSCRIPT && seen.last_page.width == 595 && seen.last_page.landscape == 1 && !p.job.started && !p.formatted);
        seen.fail = 0;
        cp_ui_doc(&p, &ui, "Formatted", &start, prepare, &seen);
        du_set_text(&ui.dialog.items[5], "1");ui.dialog.items[13].value=0;
        complete(&p, 0);
        assert(seen.calls == 2 && p.job.started);
        clock_gettime(CLOCK_MONOTONIC,&began);
        while(!du_job_ready(&p.job)) { struct timespec pause={.tv_sec=0,.tv_nsec=1000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&now);assert(now.tv_sec-began.tv_sec<10); }
        ui.dialog.kind = 0; cp_ui_poll(&p, &ui);
        assert(!p.job.started && p.result > 0 && !p.doc.ops && !p.formatted);
        struct cp_job job; assert(!cp_job_read(p.root, (unsigned)p.result, &job) && !strcmp(job.title, "Formatted") && job.page.landscape == 1 && job.page.left == 36);
    }
    ui.dialog.kind=0;p.page.width=595;p.page.copies=2;p.page.first=0;p.page.last=0;
    document_offer(&p);assert(p.document && p.image==2);complete(&p,1);
    assert(released==1 && !rendered && !p.document && !p.source[0]);
    document_offer(&p);*(int *)p.document=1;complete(&p,0);
    assert(released==2 && rendered==1 && !p.job.started && !p.document && !p.source[0]);
    ui.dialog.kind=0;document_offer(&p);complete(&p,0);
    assert(released==3 && rendered==2 && p.job.started && p.source[0]);
    char staging[sizeof(p.source)];strcpy(staging,p.source);
    clock_gettime(CLOCK_MONOTONIC,&began);
    while(!du_job_ready(&p.job)) { struct timespec pause={.tv_sec=0,.tv_nsec=1000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&now);assert(now.tv_sec-began.tv_sec<10); }
    struct stat st;cp_ui_poll(&p,&ui);assert(!p.job.started && !p.source[0] && stat(staging,&st)==-1 && errno==ENOENT);
    *strrchr(staging,'/')=0;assert(stat(staging,&st)==-1 && errno==ENOENT);
    assert(p.result>0 && !cp_job_read(p.root,(unsigned)p.result,&job) && !strcmp(job.title,"Web document"));
    assert(job.page.copies==2 && rendered==2 && released==3);
    ui.dialog.kind=0;document_offer(&p);cp_ui_destroy(&p);assert(released==4 && !p.document);
    /* ---- fx-gap61 CD-3: Windows 98 Print and Page Setup parity ---------------------------------------------------------- */
    {
        enum { P_COMBO=2, P_COPIES=5, P_FILE_CHECK=6, P_STATUS=8, P_ALL=11, P_FROM=12, P_PAGES=13, P_TO=14, P_TYPE=20, P_WHERE=22, P_COMMENT=24, P_SELECTION=25, P_COLLATE=26,
               S_SOURCE=31, S_COMMENT=33 };
        struct timespec began2,now2;
        struct cp_ui q={.root=argv[1]};ui.canvas.width=640;ui.canvas.height=440;ui.dialog.kind=0;
        struct cp_config *config=malloc(sizeof(*config));assert(config && !cp_config_load(q.root,config));
        char name[64];snprintf(name,sizeof(name),"%s",config->printers[0].name);
        config->printers[0].driver=CP_POSTSCRIPT;snprintf(config->printers[0].port,sizeof(config->printers[0].port),"/dev/lpt1");assert(!cp_config_save(q.root,config));
        /* Printer group: Status (default printer), Type, Where, Comment from the extension record */
        assert(!cp_ext_set(q.root,0,name,"Front desk",CP_SOURCE_LOWER));
        cp_ui_text(&q,&ui,"Plain","text",4);assert(q.active==1 && !q.has_selection);
        assert(!strcmp(ui.dialog.items[P_STATUS].text,"Default printer; Ready") && !strcmp(ui.dialog.items[P_TYPE].text,"PostScript") &&
               !strcmp(ui.dialog.items[P_WHERE].text,"/dev/lpt1") && !strcmp(ui.dialog.items[P_COMMENT].text,"Front desk"));
        assert(ui.dialog.items[P_SELECTION].disabled && ui.dialog.items[P_COLLATE].disabled && ui.dialog.items[P_ALL].value);   /* no selection offered; one copy */
        /* Collate follows the copy count */
        du_set_text(&ui.dialog.items[P_COPIES],"3");assert(print_event_probe(&q));
        assert(!ui.dialog.items[P_COLLATE].disabled && ui.dialog.items[P_COLLATE].value);
        du_set_text(&ui.dialog.items[P_COPIES],"1");assert(print_event_probe(&q) && ui.dialog.items[P_COLLATE].disabled);
        complete(&q,1);assert(!q.active);
        /* Selection: offered with a selection, chosen first, and only those bytes print */
        static const char whole[]="0123456789";
        cp_ui_text_selection(&q,&ui,"Selected",whole,10,3,7);
        assert(q.has_selection && !ui.dialog.items[P_SELECTION].disabled && ui.dialog.items[P_SELECTION].value && !ui.dialog.items[P_ALL].value);
        complete(&q,0);assert(q.selection_only && q.job.started);
        clock_gettime(CLOCK_MONOTONIC,&began2);while(!du_job_ready(&q.job)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&now2);assert(now2.tv_sec-began2.tv_sec<10);}
        ui.dialog.kind=0;cp_ui_poll(&q,&ui);assert(q.result>0 && !q.has_selection);
        {
            char data[512];snprintf(data,sizeof(data),"%s/j%03d/data",q.root,q.result);FILE *f=fopen(data,"rb");assert(f);
            size_t n=fread(data,1,sizeof(data)-1,f);fclose(f);data[n]=0;
            assert(strstr(data,"(3456) show") && !strstr(data,"012") && !strstr(data,"789"));
        }
        /* the same text with All chosen prints everything */
        ui.dialog.kind=0;cp_ui_text_selection(&q,&ui,"Selected",whole,10,3,7);ui.dialog.items[P_SELECTION].value=0;ui.dialog.items[P_ALL].value=1;
        complete(&q,0);assert(!q.selection_only);
        clock_gettime(CLOCK_MONOTONIC,&began2);while(!du_job_ready(&q.job)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&now2);assert(now2.tv_sec-began2.tv_sec<10);}
        ui.dialog.kind=0;cp_ui_poll(&q,&ui);
        {
            char data[512];snprintf(data,sizeof(data),"%s/j%03d/data",q.root,q.result);FILE *f=fopen(data,"rb");assert(f);
            size_t n=fread(data,1,sizeof(data)-1,f);fclose(f);data[n]=0;assert(strstr(data,"(0123456789) show"));
        }
        /* an invalid selection (empty or beyond the text) is not offered */
        ui.dialog.kind=0;cp_ui_text_selection(&q,&ui,"Empty",whole,10,4,4);assert(!q.has_selection && ui.dialog.items[P_SELECTION].disabled);complete(&q,1);
        ui.dialog.kind=0;cp_ui_text_selection(&q,&ui,"Past",whole,10,4,11);assert(!q.has_selection);complete(&q,1);
        /* Collate: two form-feed pages, two copies, Collate cleared: 1 1 2 2 in one copy; Collate set: the document twice */
        static const char pages[]="page one\fpage two";
        for(unsigned collate=0;collate<2;collate++){
            ui.dialog.kind=0;cp_ui_text(&q,&ui,"Pages",pages,sizeof(pages)-1);
            du_set_text(&ui.dialog.items[P_COPIES],"2");assert(print_event_probe(&q) && !ui.dialog.items[P_COLLATE].disabled);
            ui.dialog.items[P_COLLATE].value=collate;complete(&q,0);assert(q.uncollated==!collate);
            clock_gettime(CLOCK_MONOTONIC,&began2);while(!du_job_ready(&q.job)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&now2);assert(now2.tv_sec-began2.tv_sec<10);}
            ui.dialog.kind=0;cp_ui_poll(&q,&ui);assert(q.result>0);
            struct cp_job queued;assert(!cp_job_read(q.root,(unsigned)q.result,&queued));assert(queued.page.copies==(collate?2u:1u));
            char data[1024];snprintf(data,sizeof(data),"%s/j%03d/data",q.root,q.result);FILE *f=fopen(data,"rb");assert(f);
            size_t n=fread(data,1,sizeof(data)-1,f);fclose(f);data[n]=0;
            const char *a=strstr(data,"(page one)"),*b=a?strstr(a+1,"(page one)"):NULL;
            if(collate)assert(a && !b && strstr(a,"(page two)") && !strstr(strstr(a,"(page two)")+1,"(page two)"));
            else{const char *c=b?strstr(b+1,"(page two)"):NULL;assert(a && b && c && strstr(c+1,"(page two)"));}
        }
        /* a picture is one page: Collate stays unavailable */
        ui.dialog.kind=0;uint32_t px[4]={1,2,3,4};cp_ui_image(&q,&ui,"Pic",px,2,2);du_set_text(&ui.dialog.items[P_COPIES],"3");assert(print_event_probe(&q) && ui.dialog.items[P_COLLATE].disabled);complete(&q,1);
        /* The formatted document learns the Selection choice; Collate and the source reach the spooler */
        struct seen2_t seen2={0};
        ui.dialog.kind=0;cp_ui_doc_ex(&q,&ui,"Formatted",NULL,prepare2,&seen2,1);
        assert(q.has_selection && ui.dialog.items[P_SELECTION].value && !ui.dialog.items[P_SELECTION].disabled);
        du_set_text(&ui.dialog.items[P_COPIES],"2");assert(print_event_probe(&q));ui.dialog.items[P_COLLATE].value=0;complete(&q,0);
        assert(seen2.calls==1 && seen2.selection && seen2.uncollated && seen2.driver==CP_POSTSCRIPT && seen2.source==CP_SOURCE_LOWER);   /* the printer's default tray */
        clock_gettime(CLOCK_MONOTONIC,&began2);while(!du_job_ready(&q.job)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&now2);assert(now2.tv_sec-began2.tv_sec<10);}
        ui.dialog.kind=0;cp_ui_poll(&q,&ui);assert(q.result>0);
        {
            struct cp_job queued;assert(!cp_job_read(q.root,(unsigned)q.result,&queued) && queued.page.copies==1);
            char data[1024];snprintf(data,sizeof(data),"%s/j%03d/data",q.root,q.result);FILE *f=fopen(data,"rb");assert(f);
            size_t n=fread(data,1,sizeof(data)-1,f);fclose(f);data[n]=0;assert(strstr(data,"<< /MediaPosition 1 >> setpagedevice"));
        }
        /* Page Setup: the source combo, the regional unit and the units typed; Cancel changes nothing, OK keeps the source for the next print */
        ui.dialog.kind=0;cp_ui_setup(&q,&ui);assert(q.active==2 && !ui.dialog.items[S_SOURCE].disabled && ui.dialog.items[S_SOURCE].value==CP_SOURCE_LOWER);
        assert(!strcmp(ui.dialog.items[3].text,"8.50") && !strcmp(ui.dialog.items[15].text,"11.00") && !strcmp(ui.dialog.items[5].text,"0.50") && !strcmp(ui.dialog.items[8].text,"0.50"));   /* inches, from the stored points */
        ui.dialog.items[S_SOURCE].value=CP_SOURCE_MANUAL;complete(&q,1);assert(!q.source_explicit);
        ui.dialog.kind=0;cp_ui_setup(&q,&ui);ui.dialog.items[S_SOURCE].value=CP_SOURCE_MANUAL;
        du_set_text(&ui.dialog.items[3],"8.5");du_set_text(&ui.dialog.items[15],"11 in");du_set_text(&ui.dialog.items[5],"1,5 cm");du_set_text(&ui.dialog.items[6],"10 mm");
        du_set_text(&ui.dialog.items[7],"0.5\"");du_set_text(&ui.dialog.items[8],"36 pt");complete(&q,0);
        assert(q.source_explicit && q.paper_source==CP_SOURCE_MANUAL && q.page.width==612 && q.page.height==792 && q.page.left==43 && q.page.top==28 && q.page.right==36 && q.page.bottom==36);
        ui.dialog.kind=0;cp_ui_setup(&q,&ui);
        du_set_text(&ui.dialog.items[5],"1 yard");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx) && strstr(ui.dialog.items[9].text,"Check the values"));
        du_set_text(&ui.dialog.items[5],"-1");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
        du_set_text(&ui.dialog.items[5],"99999");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
        du_set_text(&ui.dialog.items[5],"");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
        complete(&q,1);
        /* the manual tray reaches the next text job */
        ui.dialog.kind=0;cp_ui_text(&q,&ui,"Tray","tray",4);complete(&q,0);
        clock_gettime(CLOCK_MONOTONIC,&began2);while(!du_job_ready(&q.job)){struct timespec pause={0,1000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&now2);assert(now2.tv_sec-began2.tv_sec<10);}
        ui.dialog.kind=0;cp_ui_poll(&q,&ui);
        {
            char data[512];snprintf(data,sizeof(data),"%s/j%03d/data",q.root,q.result);FILE *f=fopen(data,"rb");assert(f);
            size_t n=fread(data,1,sizeof(data)-1,f);fclose(f);data[n]=0;assert(strstr(data,"<< /ManualFeed true >> setpagedevice"));
        }
        /* A text-only printer has no trays */
        config->printers[0].driver=CP_TEXT;assert(!cp_config_save(q.root,config));
        ui.dialog.kind=0;cp_ui_setup(&q,&ui);assert(ui.dialog.items[S_SOURCE].disabled);complete(&q,1);
        /* Printer Properties: the Comment and the default source are stored; the other fields are the caller's to persist */
        config->printers[0].driver=CP_PCL;assert(!cp_config_save(q.root,config));
        ui.dialog.kind=0;cp_ui_properties(&q,&ui,0);assert(q.active==4 && ui.dialog.items[S_COMMENT].kind==DU_EDIT && !strcmp(ui.dialog.items[S_COMMENT].text,"Front desk"));
        assert(ui.dialog.items[S_SOURCE].value==CP_SOURCE_LOWER && !ui.dialog.items[S_SOURCE].disabled);
        du_set_text(&ui.dialog.items[S_COMMENT],"Room 12");ui.dialog.items[S_SOURCE].value=CP_SOURCE_UPPER;
        du_set_text(&ui.dialog.items[S_COMMENT],"Room\x01 12");assert(ui.dialog.accept(&ui,0,ui.dialog.accept_ctx));
        du_set_text(&ui.dialog.items[S_COMMENT],"Room 12");complete(&q,0);
        { struct cp_ext x;assert(!cp_ext_load(q.root,&x) && !strcmp(x.printers[0].comment,"Room 12") && x.printers[0].source==CP_SOURCE_UPPER && !strcmp(x.printers[0].name,name)); }
        ui.dialog.kind=0;cp_ui_properties(&q,&ui,0);du_set_text(&ui.dialog.items[S_COMMENT],"Cancelled");complete(&q,1);
        { struct cp_ext x;assert(!cp_ext_load(q.root,&x) && !strcmp(x.printers[0].comment,"Room 12")); }
        /* the driver combo drives the tray combo */
        ui.dialog.kind=0;cp_ui_properties(&q,&ui,0);ui.dialog.items[23].value=CP_TEXT;
        { struct du_event change={.type=DU_EV_SELECT,.id=-32000-23};assert(!ui.dialog.on_event(&ui,&change));assert(ui.dialog.items[S_SOURCE].disabled && ui.dialog.items[S_SOURCE].value==CP_SOURCE_AUTO); }
        complete(&q,1);
        free(config);cp_ui_destroy(&q);
    }
    puts("PASS fx-gap61 CD-3 Print/Page Setup: Status/Type/Where/Comment, Selection, Collate (page order), paper source, regional units, Printer Properties comment and default tray");
    puts("PASS G31 Print/Page Setup: validation, cancel, immutable text/image, async publication, save-prompt preservation, streamed document cancel/render failure/queue/cleanup");
    return 0;
}
