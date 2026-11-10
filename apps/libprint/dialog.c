/* SPDX-License-Identifier: MIT
 * Native Print and Page Setup: points, inclusive page range, copy count and
 * an explicit output path. Rendering and disk writes run off the UI thread. */
#include <unistd.h>
#ifdef __linux__
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include "dialog.h"
#include "internal.h"
#include "provider.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "l10n.h"
enum { PRINT_DIALOG=31000, PAGE_DIALOG, PRINT_NOTICE };
static void notice(struct du_ui *u, const char *text)
{ du_message(u,PRINT_NOTICE,_("Printing"),text,DU_DLG_ICON_INFO,NULL,0,0,0); }
static void discard(struct cp_ui *p)
{
    free(p->snapshot);p->snapshot=NULL;
    cp_doc_free(&p->doc);p->formatted=0;p->prepare=NULL;p->prepare_ctx=NULL;
    if(p->release && p->document)p->release(p->document);
    p->document=NULL;p->render=NULL;p->release=NULL;
    if(p->source[0]) {
        cp_temp_remove(p->source);
        p->source[0]=0;
    }
}
static int init(struct cp_ui *p)
{
    int first=!p->initialized;
    if (first) { cp_page_default(&p->page);p->printer=CP_PRINTERS; }
    if (!p->config) p->config=malloc(sizeof(*p->config));
    if (!p->config) { errno=ENOMEM;return -1; }
    int e=cp_config_load(p->root,p->config);
    if (!e && first) { if (!p->preset) p->page=p->config->printers[p->config->default_printer].page;p->initialized=1; }
    return e;
}
static struct du_widget *field(struct du_ui *u,unsigned n,enum du_kind kind,const char *text,int y)
{
    struct du_dialog *d=&u->dialog;struct du_widget *w=&d->items[n];
    memset(w,0,sizeof(*w));w->kind=kind;w->id=-32000-(int)n;
    w->box=(struct du_rect){d->box.x+12,d->box.y+y,d->box.w-24,20};
    du_set_text(w,text);if (d->count<=n) d->count=n+1;return w;
}
static void localize_tables(void);
static void box(struct du_ui *u,int id,const char *title,int desired)
{
    localize_tables();
    const char *const buttons[]={"OK",_("Cancel")};
    du_message(u,id,title,"",0,buttons,2,0,1);
    struct du_dialog *d=&u->dialog;
    int w=u->canvas.width-8,h=u->canvas.height-8;
    if (w>480) w=480;if (h>desired) h=desired;
    /* fx-owned-dialogs-2: the toolkit places it (centred in the window, or in
     * its own owned window); an owned dialog is not limited by the window. */
    if (u->dialog_owned) { w=480; h=desired; }
    du_dialog_place(u,w,h); w=d->box.w; h=d->box.h;
    d->items[0].box=(struct du_rect){d->box.x+w-174,d->box.y+h-30,75,23};
    d->items[1].box=(struct du_rect){d->box.x+w-93,d->box.y+h-30,75,23};
    d->focus=2;u->dirty=1;
}
static int integers(const char *text,unsigned *a,unsigned *b,unsigned *c,unsigned *d,unsigned count)
{
    unsigned *out[]={a,b,c,d};const char *s=text;
    for (unsigned i=0;i<count;i++) {
        while (*s==' ') s++;
        if (*s<'0'||*s>'9') return 0;
        char *end;unsigned long v=strtoul(s,&end,10);
        if (v>10000) return 0;*out[i]=(unsigned)v;s=end;
    }
    while (*s==' ') s++;
    return !*s;
}
static void position(struct du_ui *u,unsigned n,int x,int y,int w,int h)
{u->dialog.items[n].box=(struct du_rect){u->dialog.box.x+x,u->dialog.box.y+y,w,h};}
static void number(struct du_ui *u,unsigned n,unsigned value,int x,int y,int width)
{char text[24];snprintf(text,sizeof(text),"%u",value);field(u,n,DU_EDIT,text,y);position(u,n,x,y,width,22);}
static void label(struct du_ui *u,unsigned n,const char *text,int x,int y,int width)
{field(u,n,DU_LABEL,text,y);position(u,n,x,y,width,20);}
static struct du_item papers[]={
    {.text={N_("Letter (8.5 x 11 in)")}}, {.text={N_("Legal (8.5 x 14 in)")}},
    {.text={N_("A4 (210 x 297 mm)")}}, {.text={N_("Custom paper")}}
};
static struct du_item drivers[]={
    {.text={N_("Generic / Text Only")}}, {.text={"PostScript"}}, {.text={"PCL 5"}} /* l10n-ignore: product name */
};
static struct du_item property_tabs[]={
    {.text={N_("General")}},{.text={N_("Details")}},{.text={N_("Paper")}},{.text={N_("Graphics")}}
};
static const char *const paper_ids[]={N_("Letter (8.5 x 11 in)"),N_("Legal (8.5 x 14 in)"),N_("A4 (210 x 297 mm)"),N_("Custom paper")};
static const char *const driver_ids[]={N_("Generic / Text Only"),"PostScript","PCL 5"}; /* l10n-ignore: product name */
static const char *const tab_ids[]={N_("General"),N_("Details"),N_("Paper"),N_("Graphics")};
/* fx-l10n: the shared item tables carry the session language's labels. */
static void localize_tables(void)
{
    for(unsigned i=0;i<4;i++){papers[i].text[0]=_(paper_ids[i]);property_tabs[i].text[0]=_(tab_ids[i]);}
    for(unsigned i=0;i<3;i++)drivers[i].text[0]=_(driver_ids[i]);
}
static void property_visible(struct du_ui *u)
{
    unsigned tab=u->dialog.items[2].active;
    for(unsigned i=3;i<=20;i++)u->dialog.items[i].hidden=i!=9 && tab!=2;
    u->dialog.items[28].hidden=tab!=2;
    u->dialog.items[21].hidden=u->dialog.items[24].hidden=u->dialog.items[29].hidden=tab!=0;
    u->dialog.items[22].hidden=u->dialog.items[25].hidden=u->dialog.items[23].hidden=u->dialog.items[26].hidden=tab!=1;
    u->dialog.items[30].hidden=tab!=3;u->dirty=1;
}
static void print_status(struct cp_ui *p,struct du_ui *u)
{
    int index=u->dialog.items[2].value;if(index<0 || (unsigned)index>=u->dialog.items[2].count)return;
    unsigned printer=p->printer_ids[index];struct cp_printer *device=&p->config->printers[printer];
    char text[240];int deferred=cp_printer_is_offline(p->root,printer);
    snprintf(text,sizeof(text),"%s | %s | %s",deferred>0?_("Offline"):device->paused?_("Paused"):_("Ready"),drivers[device->driver].text[0],device->port);
    du_set_text(&u->dialog.items[8],text);u->dirty=1;
}
static void page_changed(struct du_ui *u,const struct du_event *event,void *arg)
{
    struct cp_ui *p=arg;
    if(p->active==4 && event->id==-32002){property_visible(u);return;}
    unsigned paper=p->active==4?28:2;
    if(event->id==-32000-(int)paper && (event->type==DU_EV_CHANGE || event->type==DU_EV_SELECT)){
        int selected=u->dialog.items[paper].value;static const unsigned sizes[][2]={{612,792},{612,1008},{595,842}};
        if(selected>=0 && selected<3){
            char text[24];snprintf(text,sizeof(text),"%u",sizes[selected][0]);du_set_text(&u->dialog.items[3],text);
            snprintf(text,sizeof(text),"%u",sizes[selected][1]);du_set_text(&u->dialog.items[15],text);u->dirty=1;
        }
    }
}
static int page_event(struct du_ui *u,const struct du_event *event)
{page_changed(u,event,u->dialog.accept_ctx);return 0;}
static int property_key(struct du_ui *u,unsigned code)
{
    if(code!=DU_KEY_TAB || !(u->modifiers&DU_CTRL))return 0;
    struct du_widget *tabs=&u->dialog.items[2];tabs->active=(tabs->active+((u->modifiers&DU_SHIFT)?3:1))%4;
    property_visible(u);return 1;
}
static int single(const char *text,unsigned *out)
{unsigned b,c,d;return integers(text,out,&b,&c,&d,1);}
static int print_accept(struct du_ui *u,int button,void *arg)
{
    struct cp_ui *p=arg;struct du_dialog *d=&u->dialog;
    if(button==d->cancel)return 0;
    struct cp_page page=p->page;
    if(d->id==PAGE_DIALOG){
        if(!single(d->items[3].text,&page.width) || !single(d->items[15].text,&page.height) ||
           !single(d->items[5].text,&page.left) || !single(d->items[6].text,&page.top) ||
           !single(d->items[7].text,&page.right) || !single(d->items[8].text,&page.bottom))goto invalid;
        page.landscape=!!d->items[4].value;
        if(p->active==4){
            struct cp_printer *printer=&p->config->printers[p->printer];
            const char *name=d->items[21].text,*port=d->items[22].text;
            if(!*name || strlen(name)>=sizeof(printer->name) || !cp_port_valid(port) || d->items[23].value<0 || d->items[23].value>CP_PCL)goto invalid;
            if(!cp_page_valid(&page))goto invalid;
            if(d->items[23].value==CP_PCL && !((page.width==612 && (page.height==792 || page.height==1008)) || (page.width==595 && page.height==842)))goto invalid;
            snprintf(printer->name,sizeof(printer->name),"%s",name);snprintf(printer->port,sizeof(printer->port),"%s",port);
            printer->driver=(unsigned)d->items[23].value;printer->page=page;
        }
    }else{
        int index=d->items[2].value;if(index<0 || (unsigned)index>=d->items[2].count)goto invalid;
        unsigned printer=p->printer_ids[index];
        if(p->image && p->image!=2 && p->config->printers[printer].driver==CP_TEXT){
            du_set_text(&d->items[9],_("Pictures require a PostScript or PCL printer."));u->dirty=1;return 1;
        }
        if(!single(d->items[5].text,&page.copies))goto invalid;
        if(d->items[13].value){
            if(!single(d->items[12].text,&page.first) || !single(d->items[14].text,&page.last) || !page.first || page.last<page.first)goto invalid;
        }else page.first=page.last=0;
        if(p->config->printers[printer].driver==CP_PCL && !((page.width==612 && (page.height==792 || page.height==1008)) || (page.width==595 && page.height==842))){
            du_set_text(&d->items[9],_("PCL supports Letter, Legal or A4 paper."));u->dirty=1;return 1;
        }
        if(d->items[6].value && (d->items[7].text[0]!='/' || d->items[7].text[1]=='/' || strlen(d->items[7].text)>=sizeof(p->target)))goto invalid;
        p->printer=printer;snprintf(p->target,sizeof(p->target),"%s",d->items[6].value?d->items[7].text:"");
    }
    if(!cp_page_valid(&page))goto invalid;
    p->page=page;return 0;
invalid:
    du_set_text(&d->items[9],_("Check the values and try again."));u->dirty=1;return 1;
}
static void page_dialog(struct cp_ui *p,struct du_ui *u,int properties)
{
    box(u,PAGE_DIALOG,properties?_("Printer Properties"):_("Page Setup"),properties?376:308);
    int y=properties?128:38;
    if(properties){
        struct cp_printer *device=&p->config->printers[p->printer];
        label(u,24,C_("dialog:page setup", "&Name:"),12,34,74);field(u,21,DU_EDIT,device->name,32);position(u,21,90,32,375,22);
        label(u,25,C_("dialog:page setup", "&Port:"),12,64,74);field(u,22,DU_EDIT,device->port,62);position(u,22,90,62,375,22);
        label(u,26,C_("dialog:page setup", "&Driver:"),12,94,74);struct du_widget *driver=field(u,23,DU_COMBO,"",92);
        position(u,23,90,92,270,22);driver->items=drivers;driver->count=3;driver->value=device->driver;
    }
    label(u,12,C_("dialog:page setup", "Paper &size:"),12,y,95);struct du_widget *paper=field(u,2,DU_COMBO,"",y-2);
    position(u,2,116,y-2,346,22);paper->items=papers;paper->count=4;
    paper->value=p->page.width==612 && p->page.height==792?0:p->page.width==612 && p->page.height==1008?1:p->page.width==595 && p->page.height==842?2:3;
    struct du_widget *w=field(u,10,DU_RADIO,C_("dialog:page setup", "&Portrait"),y+32);position(u,10,116,y+32,146,20);w->value=!p->page.landscape;w->total=1;
    w=field(u,4,DU_RADIO,C_("dialog:page setup", "&Landscape"),y+32);position(u,4,280,y+32,160,20);w->value=p->page.landscape;w->total=1;
    label(u,11,_("Orientation:"),12,y+32,100);
    label(u,13,_("Width (pt):"),12,y+66,100);number(u,3,p->page.width,116,y+64,80);
    label(u,14,_("Height (pt):"),238,y+66,100);number(u,15,p->page.height,360,y+64,102);
    label(u,16,_("Margins (72 points = 1 inch)"),12,y+102,440);
    const char *const names[]={C_("dialog:page setup", "&Left:"),C_("dialog:page setup", "&Top:"),C_("dialog:page setup", "&Right:"),C_("dialog:page setup", "&Bottom:")};
    unsigned values[]={p->page.left,p->page.top,p->page.right,p->page.bottom};
    for(unsigned i=0;i<4;i++){label(u,17+i,names[i],12+115*i,y+126,110);number(u,5+i,values[i],12+115*i,y+148,102);}
    field(u,9,DU_LABEL,"",y+178);u->dialog.accept=print_accept;u->dialog.accept_ctx=p;
    u->dialog.on_event=page_event;u->dialog.focus=2;
    if(properties){
        /* The tab body is rendered before its controls. All controls retain
         * their values when another page is selected; Cancel commits none. */
        u->dialog.items[28]=u->dialog.items[2];u->dialog.items[28].id=-32028;
        struct du_widget *tabs=field(u,2,DU_TABS,"",32);position(u,2,10,32,460,294);
        tabs->items=property_tabs;tabs->count=4;tabs->active=0;
        for(unsigned i=3;i<=20;i++)if(i!=9)u->dialog.items[i].box.y-=54;
        u->dialog.items[28].box.y-=54;
        position(u,21,90,78,375,22);position(u,24,22,80,60,20);
        position(u,22,90,78,375,22);position(u,25,22,80,60,20);
        position(u,23,90,116,270,22);position(u,26,22,118,60,20);
        label(u,29,_("Documents are kept on this computer until the printer is ready."),22,126,430);
        const char *graphics=p->config->printers[p->printer].driver==CP_TEXT?_("Text printer: characters only"):p->config->printers[p->printer].driver==CP_PCL?_("PCL 5: monochrome output"):_("PostScript: color output");
        label(u,30,graphics,22,82,430);
        u->dialog.count=31;position(u,9,12,330,450,18);u->dialog.on_key=property_key;property_visible(u);
    }
}
void cp_ui_setup(struct cp_ui *p,struct du_ui *u)
{
    if(p->active || p->job.started)return;
    if(init(p)){notice(u,ciuki_strerror(errno));return;}
    page_dialog(p,u,0);p->active=2;
}
void cp_ui_properties(struct cp_ui *p,struct du_ui *u,unsigned printer)
{
    if(p->active || p->job.started)return;
    if(init(p) || printer>=CP_PRINTERS || !p->config->printers[printer].present){notice(u,_("The printer is not available."));return;}
    p->printer=printer;p->page=p->config->printers[printer].page;p->result=0;
    page_dialog(p,u,1);p->active=4;
}
static void print_changed(struct du_ui *u,const struct du_event *event,void *arg)
{
    struct cp_ui *p=arg;
    if(event->id==-32002){print_status(p,u);return;}
    if(event->id==-32010 && event->type==DU_EV_ACTIVATE){
        /* fx-owned-dialogs-2: Printer Properties is a dialog owned by Print
         * (PrintDlg's Properties button); the toolkit keeps Print, with its
         * state, below it and brings it back when it closes. */
        unsigned depth=du_dialog_depth(u);
        du_dialog_nest(u);page_dialog(p,u,0);
        if(du_dialog_depth(u)!=depth+1){p->active=0;discard(p);return;}   /* Print could not be kept: no memory */
        u->dialog.items[0].text[0]=0;
        du_set_text(&u->dialog.items[0],"OK");snprintf(u->dialog.title,sizeof(u->dialog.title),"%s",_("Printer Properties"));p->active=3;
    }
}
static int print_event(struct du_ui *u,const struct du_event *event)
{
    struct cp_ui *p=u->dialog.accept_ctx;print_changed(u,event,p);
    return event->type==DU_EV_ACTIVATE && event->id==-32010;
}
static void print_dialog(struct cp_ui *p,struct du_ui *u)
{
    if(init(p)){discard(p);notice(u,ciuki_strerror(errno));return;}
    unsigned selected=p->printer<CP_PRINTERS?p->printer:p->config->default_printer;
    box(u,PRINT_DIALOG,C_("dialog:print", "Print"),352);du_set_text(&u->dialog.items[0],C_("dialog:print", "&Print"));
    label(u,3,C_("dialog:print", "&Name:"),12,36,70);struct du_widget *list=field(u,2,DU_COMBO,"",34);position(u,2,86,34,260,22);
    for(unsigned i=0;i<CP_PRINTERS;i++)if(p->config->printers[i].present){
        unsigned k=list->count++;p->printer_ids[k]=i;p->printer_rows[k].text[0]=p->config->printers[i].name;if(i==selected)list->value=k;
    }
    list->items=p->printer_rows;field(u,10,DU_BUTTON,C_("dialog:print", "P&roperties..."),34);position(u,10,356,34,108,24);
    field(u,8,DU_LABEL,"",68);print_status(p,u);
    label(u,17,C_("dialog:print", "Print range"),12,100,440);
    struct du_widget *all=field(u,11,DU_RADIO,C_("dialog:print", "&All"),126);position(u,11,16,126,90,20);all->total=2;all->value=!p->page.first;
    struct du_widget *range=field(u,13,DU_RADIO,C_("dialog:print", "Pa&ges"),154);position(u,13,16,154,90,20);range->total=2;range->value=!!p->page.first;
    label(u,15,C_("dialog:print", "&From:"),128,156,50);number(u,12,p->page.first?p->page.first:1,180,152,72);
    label(u,16,C_("dialog:print", "&To:"),278,156,40);number(u,14,p->page.last?p->page.last:1,324,152,72);
    label(u,4,C_("dialog:print", "Number of &copies:"),12,194,160);number(u,5,p->page.copies,180,190,72);
    field(u,6,DU_CHECKBOX,C_("dialog:print", "Print to &file"),228);field(u,7,DU_EDIT,"/Documents/print-output.prn",254);
    field(u,9,DU_LABEL,"",286);u->dialog.focus=2;u->dialog.accept=print_accept;u->dialog.accept_ctx=p;
    u->dialog.on_event=print_event;p->active=1;
}
void cp_ui_text(struct cp_ui *p,struct du_ui *u,const char *title,const char *text,size_t bytes)
{
    if (p->active || p->job.started) return;
    if (bytes>CP_MAX_BYTES || (!text&&bytes)) { notice(u,_("The document is too large to print."));return; }
    p->snapshot=malloc(bytes?bytes:1);
    if (!p->snapshot) { notice(u,_("Not enough memory to print."));return; }
    if (bytes) memcpy(p->snapshot,text,bytes);
    p->formatted=0;p->preset=0;p->bytes=bytes;p->image=0;snprintf(p->title,sizeof(p->title),"%s",title?title:_("Document"));print_dialog(p,u);
}
void cp_ui_image(struct cp_ui *p,struct du_ui *u,const char *title,const uint32_t *pixels,unsigned width,unsigned height)
{
    if (p->active || p->job.started) return;
    if (!pixels || !width || !height || width>CP_MAX_BYTES/4/height) { notice(u,_("The picture is too large to print."));return; }
    p->bytes=(size_t)width*height*4;p->snapshot=malloc(p->bytes);
    if (!p->snapshot) { notice(u,_("Not enough memory to print."));return; }
    memcpy(p->snapshot,pixels,p->bytes);p->width=width;p->height=height;p->image=1;p->formatted=0;p->preset=0;
    snprintf(p->title,sizeof(p->title),"%s",title?title:_("Picture"));print_dialog(p,u);
}
void cp_ui_doc(struct cp_ui *p,struct du_ui *u,const char *title,const struct cp_page *initial,cp_prepare_fn prepare,void *ctx)
{
    if (p->active || p->job.started || !prepare) return;
    p->formatted=1;p->image=0;p->prepare=prepare;p->prepare_ctx=ctx;
    if (initial && cp_page_valid(initial)) { p->page=*initial;p->preset=1;p->printer=CP_PRINTERS; }
    else p->preset=0;
    snprintf(p->title,sizeof(p->title),"%s",title?title:_("Document"));print_dialog(p,u);
}
static void submit(void *arg)
{
    struct cp_ui *p=arg;
    if (p->formatted) p->result=cp_submit_doc(p->root,p->printer,p->title,&p->doc,&p->page,p->target[0]?p->target:NULL);
    else if (p->image==2) p->result=cp_submit_file(p->root,p->printer,p->title,p->source,&p->page,p->target[0]?p->target:NULL);
    else if (p->image) p->result=cp_submit_image(p->root,p->printer,p->title,p->snapshot,p->width,p->height,&p->page,p->target[0]?p->target:NULL);
    else p->result=cp_submit_text(p->root,p->printer,p->title,p->snapshot,p->bytes,&p->page,p->target[0]?p->target:NULL);
    p->error=errno;
}
void cp_ui_document(struct cp_ui *p,struct du_ui *u,const char *title,void *document,
                    int (*render)(void *,FILE *,unsigned,const struct cp_page *),void (*release)(void *))
{
    if(p->active || p->job.started || !document || !render || !release) {
        if(document && release)release(document);return;
    }
    p->formatted=0;p->preset=0;p->document=document;p->render=render;p->release=release;p->image=2;
    snprintf(p->title,sizeof(p->title),"%s",title?title:_("Document"));print_dialog(p,u);
}
int cp_ui_event(struct cp_ui *p,struct du_ui *u,const struct du_event *e)
{
    if (e->type!=DU_EV_DIALOG || (e->id!=PRINT_DIALOG && e->id!=PAGE_DIALOG && e->id!=PRINT_NOTICE)) return 0;
    if (e->id==PRINT_NOTICE) return 1;
    int was=p->active;
    p->active=0;
    if(e->id==PAGE_DIALOG){
        p->result=e->index==0;
        if(was==3 && du_dialog_id(u)==PRINT_DIALOG){p->active=1;u->dirty=1;}   /* back in Print, as it was */
        return 1;
    }
    if (e->index!=0) { discard(p);return 1; }
    if(p->render) {
        FILE *f=cp_tempfile(p->root,p->source,sizeof(p->source));
        int failed=!f;
        if(!f)p->source[0]=0;
        if(f) {
            failed=p->render(p->document,f,p->config->printers[p->printer].driver,&p->page);
            if(!failed && (ferror(f) || fflush(f) || fsync(fileno(f))))failed=-1;
            int error=errno;if(fclose(f) && !failed) { failed=-1;error=errno; }errno=error;
        }
        int error=errno;
        p->release(p->document);p->document=NULL;p->render=NULL;p->release=NULL;
        if(failed) { discard(p);notice(u,ciuki_strerror(error));return 1; }
    } else if (p->formatted) { /* prepare on the UI owner; the worker only writes */
        cp_doc_free(&p->doc);
        int pr=p->prepare(p->prepare_ctx,&p->page,p->config->printers[p->printer].driver,&p->doc);
        if (pr) { discard(p);notice(u,pr==-ENOMEM?_("Not enough memory to print."):_("The document could not be prepared for printing."));return 1; }
    }
    int r=du_job_start_ui(&p->job,submit,p,u);
    if (r) { discard(p);notice(u,ciuki_strerror(-r)); }
    return 1;
}
void cp_ui_poll(struct cp_ui *p,struct du_ui *u)
{
    if (!du_job_ready(&p->job) || u->dialog.kind) return;
    du_job_finish(&p->job);discard(p);
    char text[128];
    if (p->result<0) snprintf(text,sizeof(text),_("The document could not be queued: %s"),ciuki_strerror(p->error));
    else snprintf(text,sizeof(text),_("Document queued as job %d. Open Printers to view or cancel it."),p->result);
    notice(u,text);
}
void cp_ui_destroy(struct cp_ui *p)
{ du_job_finish(&p->job);discard(p);free(p->config);p->config=NULL;free(p->parent_dialog);p->parent_dialog=NULL; }
