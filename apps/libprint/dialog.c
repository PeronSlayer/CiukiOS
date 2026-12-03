/* SPDX-License-Identifier: MIT
 * Native Print and Page Setup. They follow the Windows 98 common dialogs (PRINTDLG, PAGESETUPDLG, DEVMODE):
 * Print has the printer's Name, Status, Type, Where and Comment, Properties, Print to file, a print range of All,
 * Pages or Selection, the number of copies and Collate; Page Setup has the paper Size and Source, the orientation,
 * the margins in the regional unit, a sample page and a Printer button. Rendering and disk writes run off the UI
 * thread. Sources: Microsoft Learn "PRINTDLGA structure" (PD_ALLPAGES, PD_PAGENUMS, PD_SELECTION, PD_NOSELECTION,
 * PD_COLLATE, PD_PRINTTOFILE, nCopies), "PAGESETUPDLGA structure" (PSD_MARGINS, PSD_INTHOUSANDTHSOFINCHES,
 * PSD_INHUNDREDTHSOFMILLIMETERS), "DEVMODEA structure" (dmDefaultSource, dmCollate). */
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
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"   /* CIUKI_SIZEFMT_DECIMAL */
/* PROPS_DIALOG: the printer's Properties over Page Setup. It needs an id of its own: the toolkit rebuilds a dialog of the same
 * kind and id in place instead of stacking it. */
enum { PRINT_DIALOG=31000, PAGE_DIALOG, PRINT_NOTICE, PROPS_DIALOG };
/* Print dialog items. The first eleven and the range controls keep the numbers of the earlier dialog. */
enum { PI_OK, PI_CANCEL, PI_PRINTER, PI_NAME_L, PI_COPIES_L, PI_COPIES, PI_FILE_CHECK, PI_FILE, PI_STATUS, PI_MESSAGE, PI_PROPERTIES,
       PI_ALL, PI_FROM, PI_PAGES, PI_TO, PI_FROM_L, PI_TO_L, PI_RANGE_G, PI_STATUS_L, PI_TYPE_L, PI_TYPE, PI_WHERE_L, PI_WHERE,
       PI_COMMENT_L, PI_COMMENT, PI_SELECTION, PI_COLLATE, PI_PRINTER_G, PI_COPIES_G, PI_COUNT };
/* Page Setup and Printer Properties items (Properties adds the tab control as item 2 and moves the paper combo to 28). */
enum { PG_SIZE=2, PG_WIDTH, PG_LANDSCAPE, PG_LEFT, PG_TOP, PG_RIGHT, PG_BOTTOM, PG_MESSAGE, PG_PORTRAIT, PG_ORIENT_G, PG_SIZE_L,
       PG_WIDTH_L, PG_HEIGHT_L, PG_HEIGHT, PG_MARGIN_G, PG_LEFT_L, PG_TOP_L, PG_RIGHT_L, PG_BOTTOM_L,
       PG_NAME=21, PG_PORT, PG_DRIVER, PG_NAME_L, PG_PORT_L, PG_DRIVER_L, PG_SETUP, PG_PAPER=28, PG_NOTE, PG_GRAPHICS,
       PG_SOURCE, PG_SOURCE_L, PG_BUTTON, PG_COMMENT_L, PG_SAMPLE, PG_COUNT };
#define PG_COMMENT PG_BUTTON   /* Printer Properties shows the Comment edit where Page Setup has the Printer button */
static void notice(struct du_ui *u, const char *text)
{ du_message(u,PRINT_NOTICE,_("Printing"),text,DU_DLG_ICON_INFO,NULL,0,0,0); }
static void discard(struct cp_ui *p)
{
    free(p->snapshot);p->snapshot=NULL;
    cp_doc_free(&p->doc);p->formatted=0;p->prepare=NULL;p->prepare2=NULL;p->prepare_ctx=NULL;
    p->has_selection=p->selection_only=p->uncollated=0;p->sel_start=p->sel_end=0;
    if(p->release && p->document)p->release(p->document);
    p->document=NULL;p->render=NULL;p->release=NULL;
    if(p->source[0]) {
        cp_temp_remove(p->source);
        p->source[0]=0;
    }
}
const char *cp_error_text(int err)
{
    if(err==ENOTSUP)return _("This printer uses a Windows 98 printer driver that CiukiOS cannot run yet, so only raw data can be sent to it. Documents cannot be printed on it from programs.");
    return ciuki_strerror(err);
}
/* The text of a failed init(): Windows' comdlg32 message (PD32_NO_DEVICES) when no printer is installed. */
static const char *init_error(void)
{
    return errno==ENODEV ? _("Before you can perform printer-related tasks such as page setup or printing a document, you need to install a printer. Please install one and retry.") : ciuki_strerror(errno);
}
static int init(struct cp_ui *p)
{
    int first=!p->initialized;
    if (first) { cp_page_default(&p->page);p->printer=CP_PRINTERS; }
    if (!p->config) p->config=malloc(sizeof(*p->config));
    if (!p->config) { errno=ENOMEM;return -1; }
    int e=cp_config_load(p->root,p->config);
    /* Windows lets the user delete every printer: the dialogs then have nothing to speak for (continuation 19). */
    if (!e && !cp_config_has_default(p->config)) { errno=ENODEV;e=-1; }
    if (!e && first) { if (!p->preset) p->page=p->config->printers[p->config->default_printer].page;p->initialized=1; }
    /* The extension record is optional: a missing or damaged one means "no comments, automatic source". */
    if (!e) {
        if (!p->ext) p->ext=malloc(sizeof(*p->ext));
        if (p->ext && cp_ext_load(p->root,p->ext) && errno!=EINVAL) memset(p->ext->printers,0,sizeof(p->ext->printers));
    }
    return e;
}
static const struct cp_ext_entry *ext_of(const struct cp_ui *p,unsigned printer)
{ return p->ext && p->config ? cp_ext_for(p->ext,p->config,printer) : NULL; }
/* The printer the Page Setup and Print dialogs speak for: the chosen one, else the default. */
static unsigned current_printer(const struct cp_ui *p)
{ return p->printer<CP_PRINTERS && p->config->printers[p->printer].present?p->printer:p->config->default_printer; }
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
/* ---- lengths in the regional unit -------------------------------------------------------------------------------------- */
/* Windows 98 Page Setup shows inches, or millimetres where the regional setting is metric (PSD_INTHOUSANDTHSOFINCHES,
 * PSD_INHUNDREDTHSOFMILLIMETERS). The language catalog decides: its translation of the unit "in" is "mm" in a metric
 * locale. The stored page stays in points (1/72 inch). */
static int metric(void)
{ return !strcmp(C_("page setup units","in"),"mm"); }
static void length_text(char *out,size_t n,unsigned pt)
{
    /* The user's decimal separator, as Windows 98's Page Setup; length_value reads "." and ",". */
    if (metric()) { unsigned t=(unsigned)(((uint64_t)pt*254+36)/72);snprintf(out,n,"%u%s%u",t/10,CIUKI_SIZEFMT_DECIMAL(),t%10); }
    else { unsigned h=(unsigned)(((uint64_t)pt*100+36)/72);snprintf(out,n,"%u%s%02u",h/100,CIUKI_SIZEFMT_DECIMAL(),h%100); }
}
/* A length with an optional unit (in, ", mm, cm, pt); a bare number is in the regional unit. 1 and the points, or 0. */
static int length_value(const char *text,unsigned *pt)
{
    const char *s=text;while (*s==' ') s++;
    if (*s<'0' || *s>'9') return 0;
    uint64_t whole=0,thousandths=0;unsigned digits=0;
    while (*s>='0' && *s<='9') { whole=whole*10+(unsigned)(*s-'0');if (whole>100000) return 0;s++; }
    if (*s=='.' || *s==',') {
        s++;
        if (*s<'0' || *s>'9') return 0;
        uint64_t scale=100;
        while (*s>='0' && *s<='9') { if (digits<3) { thousandths+=(uint64_t)(*s-'0')*scale;scale/=10;digits++; }s++; }
    }
    while (*s==' ') s++;
    int unit=metric()?1:0;   /* 0 in, 1 mm, 2 cm, 3 pt */
    if (*s) {
        if (!strcmp(s,"in") || !strcmp(s,"\"")) unit=0;
        else if (!strcmp(s,"mm")) unit=1;
        else if (!strcmp(s,"cm")) unit=2;
        else if (!strcmp(s,"pt")) unit=3;
        else return 0;
    }
    uint64_t v=whole*1000+thousandths,points;
    if (unit==0) points=(v*72+500)/1000;
    else if (unit==1) points=(v*72+12700)/25400;
    else if (unit==2) points=(v*720+12700)/25400;
    else points=(v+500)/1000;
    if (points>10000) return 0;
    *pt=(unsigned)points;return 1;
}
static void number(struct du_ui *u,unsigned n,unsigned value,int x,int y,int width)
{char text[24];snprintf(text,sizeof(text),"%u",value);field(u,n,DU_EDIT,text,y);position(u,n,x,y,width,22);}
static void length(struct du_ui *u,unsigned n,unsigned pt,int x,int y,int width)
{char text[24];length_text(text,sizeof(text),pt);field(u,n,DU_EDIT,text,y);position(u,n,x,y,width,22);}
static void label(struct du_ui *u,unsigned n,const char *text,int x,int y,int width)
{field(u,n,DU_LABEL,text,y);position(u,n,x,y,width,20);}
/* A label whose mnemonic moves to `target` (an item number). */
static void buddy(struct du_ui *u,unsigned n,const char *text,int x,int y,int width,unsigned target)
{label(u,n,text,x,y,width);u->dialog.items[n].buddy=-32000-(int)target;}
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
/* enum cp_source: Windows 98 DMBIN_AUTO, DMBIN_UPPER, DMBIN_LOWER, DMBIN_MANUAL. */
static struct du_item sources[CP_SOURCES]={
    {.text={N_("Automatically select")}},{.text={N_("Upper tray")}},{.text={N_("Lower tray")}},{.text={N_("Manual feed")}}
};
static const char *const paper_ids[]={N_("Letter (8.5 x 11 in)"),N_("Legal (8.5 x 14 in)"),N_("A4 (210 x 297 mm)"),N_("Custom paper")};
static const char *const driver_ids[]={N_("Generic / Text Only"),"PostScript","PCL 5"}; /* l10n-ignore: product name */
static const char *const tab_ids[]={N_("General"),N_("Details"),N_("Paper"),N_("Graphics")};
static const char *const source_ids[CP_SOURCES]={N_("Automatically select"),N_("Upper tray"),N_("Lower tray"),N_("Manual feed")};
/* fx-l10n: the shared item tables carry the session language's labels. */
static void localize_tables(void)
{
    for(unsigned i=0;i<4;i++){papers[i].text[0]=_(paper_ids[i]);property_tabs[i].text[0]=_(tab_ids[i]);}
    for(unsigned i=0;i<3;i++)drivers[i].text[0]=_(driver_ids[i]);
    for(unsigned i=0;i<CP_SOURCES;i++)sources[i].text[0]=_(source_ids[i]);
}
static int pcl_paper_ok(unsigned width,unsigned height)
{ return (width==612 && (height==792 || height==1008)) || (width==595 && height==842); }
/* The paper source combo follows the driver: a text-only printer has no trays (print.h cp_submit_options). */
static void source_state(struct du_ui *u,unsigned driver)
{
    struct du_widget *w=&u->dialog.items[PG_SOURCE];
    w->disabled=driver==CP_TEXT;if(w->disabled)w->value=CP_SOURCE_AUTO;
    u->dirty=1;
}
static unsigned printer_source(const struct cp_ui *p,unsigned printer)
{const struct cp_ext_entry *e=ext_of(p,printer);return e?e->source:CP_SOURCE_AUTO;}
static void property_visible(struct du_ui *u)
{
    unsigned tab=u->dialog.items[2].active;
    for(unsigned i=3;i<=20;i++)u->dialog.items[i].hidden=i!=PG_MESSAGE && tab!=2;
    u->dialog.items[PG_PAPER].hidden=u->dialog.items[PG_SOURCE].hidden=u->dialog.items[PG_SOURCE_L].hidden=u->dialog.items[PG_SAMPLE].hidden=tab!=2;
    u->dialog.items[PG_NAME].hidden=u->dialog.items[PG_NAME_L].hidden=u->dialog.items[PG_NOTE].hidden=
        u->dialog.items[PG_COMMENT].hidden=u->dialog.items[PG_COMMENT_L].hidden=tab!=0;
    u->dialog.items[PG_PORT].hidden=u->dialog.items[PG_PORT_L].hidden=u->dialog.items[PG_DRIVER].hidden=u->dialog.items[PG_DRIVER_L].hidden=tab!=1;
    u->dialog.items[PG_GRAPHICS].hidden=tab!=3;
    /* fx-pointprint c30: Set&up... beside the driver on the Details page, for a printer bound to a Windows driver. */
    const struct cp_ui *p=u->dialog.accept_ctx;
    u->dialog.items[PG_SETUP].hidden=tab!=1 || !p || !p->setup_shown;
    u->dirty=1;
}
/* ---- Print dialog state ----------------------------------------------------------------------------------------------- */
static int copies_value(const struct du_ui *u)
{
    unsigned n=0,b,c,d;
    return integers(u->dialog.items[PI_COPIES].text,&n,&b,&c,&d,1)?(int)n:0;
}
/* Collate is meaningful when several copies of a paginated document print (text, formatted document); a picture is one
 * page and an opaque document stream cannot be reordered. The check box follows the copy count, as in Windows. */
static void collate_state(struct cp_ui *p,struct du_ui *u)
{
    struct du_widget *w=&u->dialog.items[PI_COLLATE];
    int on=copies_value(u)>1 && p->image!=1 && p->image!=2;
    if(w->disabled!=!on){w->disabled=!on;u->dirty=1;}
}
static void print_status(struct cp_ui *p,struct du_ui *u)
{
    int index=u->dialog.items[PI_PRINTER].value;if(index<0 || (unsigned)index>=u->dialog.items[PI_PRINTER].count)return;
    unsigned printer=p->printer_ids[index];struct cp_printer *device=&p->config->printers[printer];
    char text[240];int deferred=cp_printer_is_offline(p->root,printer);
    const char *state=deferred>0?_("Offline"):device->paused?_("Paused"):_("Ready");
    if(printer==p->config->default_printer)snprintf(text,sizeof(text),_("Default printer; %s"),state);
    else snprintf(text,sizeof(text),"%s",state);
    du_set_text(&u->dialog.items[PI_STATUS],text);
    du_set_text(&u->dialog.items[PI_TYPE],drivers[device->driver<=CP_PCL?device->driver:0].text[0]);
    du_set_text(&u->dialog.items[PI_WHERE],device->port);
    const struct cp_ext_entry *e=ext_of(p,printer);
    du_set_text(&u->dialog.items[PI_COMMENT],e?e->comment:"");
    u->dirty=1;
}
/* ---- Page Setup state --------------------------------------------------------------------------------------------------- */
/* The page the Page Setup controls describe right now; a field that does not parse keeps the stored value. */
static void page_fields(const struct du_dialog *d,struct cp_page *page)
{
    unsigned v;
    if(length_value(d->items[PG_WIDTH].text,&v))page->width=v;
    if(length_value(d->items[PG_HEIGHT].text,&v))page->height=v;
    if(length_value(d->items[PG_LEFT].text,&v))page->left=v;
    if(length_value(d->items[PG_TOP].text,&v))page->top=v;
    if(length_value(d->items[PG_RIGHT].text,&v))page->right=v;
    if(length_value(d->items[PG_BOTTOM].text,&v))page->bottom=v;
    page->landscape=!!d->items[PG_LANDSCAPE].value;
}
/* The Sample group: the sheet in the orientation chosen, its text block inside the margins (PAGESETUPDLG's preview). */
static void sample_draw(struct du_ui *u)
{
    struct du_dialog *d=&u->dialog;struct cp_ui *p=d->accept_ctx;
    if((d->id!=PAGE_DIALOG && d->id!=PROPS_DIALOG) || !p || d->items[PG_SAMPLE].hidden)return;
    struct cp_page page=p->page;page_fields(d,&page);
    unsigned pw=page.landscape?page.height:page.width,ph=page.landscape?page.width:page.height;
    if(pw<1 || ph<1)return;
    struct du_rect g=d->items[PG_SAMPLE].box;
    int ax=g.x+14,ay=g.y+22,aw=g.w-28,ah=g.h-36;
    if(aw<8 || ah<8)return;
    int sw,sh;
    if((int64_t)pw*ah>(int64_t)ph*aw){sw=aw;sh=(int)((int64_t)ph*aw/pw);}else{sh=ah;sw=(int)((int64_t)pw*ah/ph);}
    if(sw<4)sw=4;
    if(sh<4)sh=4;
    int sx=ax+(aw-sw)/2,sy=ay+(ah-sh)/2;
    struct du_canvas *c=&u->canvas;
    du_fill(c,(struct du_rect){sx+3,sy+3,sw,sh},DU_SHADOW);
    du_fill(c,(struct du_rect){sx,sy,sw,sh},DU_WINDOW);
    du_outline(c,(struct du_rect){sx,sy,sw,sh},DU_INK);
    int l=(int)((int64_t)page.left*sw/pw),t=(int)((int64_t)page.top*sh/ph),r=(int)((int64_t)page.right*sw/pw),b=(int)((int64_t)page.bottom*sh/ph);
    int tx=sx+1+l,ty=sy+1+t,tw=sw-2-l-r,th=sh-2-t-b;
    if(tw<2 || th<2)return;
    for(int y=0,line=0;y+1<=th;y+=3,line++){
        int w=(line%5==4)?tw*2/3:tw;   /* a paragraph ends in a short line */
        du_fill(c,(struct du_rect){tx,ty+y,w,1},DU_SHADOW);
    }
}
static int properties_open(const struct cp_ui *p){return p->active==4 || p->active==5;}
static void page_changed(struct du_ui *u,const struct du_event *event,void *arg)
{
    struct cp_ui *p=arg;
    if(properties_open(p) && event->id==-32002){property_visible(u);return;}
    unsigned paper=properties_open(p)?PG_PAPER:PG_SIZE;
    if(properties_open(p) && (event->type==DU_EV_CHANGE || event->type==DU_EV_SELECT) &&
       (event->id==-32000-(int)paper || event->id==-32000-(int)PG_WIDTH || event->id==-32000-(int)PG_HEIGHT))
        p->prop_paper_explicit=1;
    if(event->id==-32000-(int)paper && (event->type==DU_EV_CHANGE || event->type==DU_EV_SELECT)){
        int selected=u->dialog.items[paper].value;static const unsigned sizes[][2]={{612,792},{612,1008},{595,842}};
        if(selected>=0 && selected<3){
            char text[24];length_text(text,sizeof(text),sizes[selected][0]);du_set_text(&u->dialog.items[PG_WIDTH],text);
            length_text(text,sizeof(text),sizes[selected][1]);du_set_text(&u->dialog.items[PG_HEIGHT],text);
        }
    }
    if(properties_open(p) && event->id==-32000-(int)PG_DRIVER){
        int driver=u->dialog.items[PG_DRIVER].value;source_state(u,driver<0?CP_TEXT:(unsigned)driver);
    }
    u->dirty=1;   /* the Sample follows every change */
}
static void page_dialog(struct cp_ui *,struct du_ui *,int,int);
static int page_event(struct du_ui *u,const struct du_event *event)
{
    struct cp_ui *p=u->dialog.accept_ctx;
    if(properties_open(p) && event->id==-32000-(int)PG_SETUP && event->type==DU_EV_ACTIVATE){
        /* fx-pointprint c30: the driver's own dialog, run by the caller; the button waits for its end (cp_ui_driver_setup_done). */
        if(p->driver_setup && p->setup_shown && !p->setup_running){
            int e=p->driver_setup(p->driver_setup_ctx,p->printer);
            if(e)du_set_text(&u->dialog.items[PG_MESSAGE],cp_error_text(-e));
            else{p->setup_running=1;u->dialog.items[PG_SETUP].disabled=1;du_set_text(&u->dialog.items[PG_MESSAGE],_("The printer driver's setup is open."));}
            u->dirty=1;
        }
        return 1;
    }
    if(p->active==2 && event->id==-32000-(int)PG_BUTTON && event->type==DU_EV_ACTIVATE){
        /* Page Setup's Printer button: the Properties of the printer this page is for, over Page Setup. They are stored
         * when accepted (cp_ui_event); Cancel leaves everything. */
        unsigned depth=du_dialog_depth(u),printer=current_printer(p);
        p->setup_page=p->page;p->setup_printer=p->printer;
        p->printer=printer;p->page=p->config->printers[printer].page;
        du_dialog_nest(u);page_dialog(p,u,1,PROPS_DIALOG);
        if(du_dialog_depth(u)!=depth+1){p->page=p->setup_page;p->printer=p->setup_printer;return 1;}
        p->active=5;return 1;
    }
    page_changed(u,event,p);
    return 0;
}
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
    if(d->id==PAGE_DIALOG || d->id==PROPS_DIALOG){
        if(!length_value(d->items[PG_WIDTH].text,&page.width) || !length_value(d->items[PG_HEIGHT].text,&page.height) ||
           !length_value(d->items[PG_LEFT].text,&page.left) || !length_value(d->items[PG_TOP].text,&page.top) ||
           !length_value(d->items[PG_RIGHT].text,&page.right) || !length_value(d->items[PG_BOTTOM].text,&page.bottom))goto invalid;
        page.landscape=!!d->items[PG_LANDSCAPE].value;
        int source=d->items[PG_SOURCE].value;
        if(source<0 || source>=CP_SOURCES)goto invalid;
        if(properties_open(p)){
            struct cp_printer *printer=&p->config->printers[p->printer];
            const char *name=d->items[PG_NAME].text,*port=d->items[PG_PORT].text,*comment=d->items[PG_COMMENT].text;
            if(!*name || strlen(name)>=sizeof(printer->name) || !cp_port_valid(port) || d->items[PG_DRIVER].value<0 || d->items[PG_DRIVER].value>CP_PCL)goto invalid;
            for(const char *c=comment;*c;c++)if((unsigned char)*c<32)goto invalid;
            if(strlen(comment)>=CP_COMMENT)goto invalid;
            if(!cp_page_valid(&page))goto invalid;
            if(d->items[PG_DRIVER].value==CP_PCL && !pcl_paper_ok(page.width,page.height))goto invalid;
            snprintf(printer->name,sizeof(printer->name),"%s",name);snprintf(printer->port,sizeof(printer->port),"%s",port);
            printer->driver=(unsigned)d->items[PG_DRIVER].value;printer->page=page;
            if(p->prop_paper_explicit)printer->present&=~CP_PAPER_AUTO;
            snprintf(p->prop_comment,sizeof(p->prop_comment),"%s",comment);p->prop_source=(unsigned)source;
        }else{p->source_explicit=1;p->paper_source=(unsigned)source;}
    }else{
        int index=d->items[PI_PRINTER].value;if(index<0 || (unsigned)index>=d->items[PI_PRINTER].count)goto invalid;
        unsigned printer=p->printer_ids[index];
        if(p->image && p->image!=2 && p->config->printers[printer].driver==CP_TEXT){
            du_set_text(&d->items[PI_MESSAGE],_("Pictures require a PostScript or PCL printer."));u->dirty=1;return 1;
        }
        if(!single(d->items[PI_COPIES].text,&page.copies))goto invalid;
        int selection=d->items[PI_SELECTION].value && !d->items[PI_SELECTION].disabled;
        if(d->items[PI_PAGES].value){
            if(!single(d->items[PI_FROM].text,&page.first) || !single(d->items[PI_TO].text,&page.last) || !page.first || page.last<page.first)goto invalid;
        }else page.first=page.last=0;
        if(p->config->printers[printer].driver==CP_PCL && !pcl_paper_ok(page.width,page.height)){
            du_set_text(&d->items[PI_MESSAGE],_("PCL supports Letter, Legal or A4 paper."));u->dirty=1;return 1;
        }
        if(d->items[PI_FILE_CHECK].value && (d->items[PI_FILE].text[0]!='/' || d->items[PI_FILE].text[1]=='/' || strlen(d->items[PI_FILE].text)>=sizeof(p->target)))goto invalid;
        p->printer=printer;snprintf(p->target,sizeof(p->target),"%s",d->items[PI_FILE_CHECK].value?d->items[PI_FILE].text:"");
        p->selection_only=selection;
        /* Collate is the default; unchecked with several copies of a paginated document means 1 1 2 2 (print.h). */
        p->uncollated=!d->items[PI_COLLATE].disabled && !d->items[PI_COLLATE].value;
    }
    if(!cp_page_valid(&page))goto invalid;
    p->page=page;return 0;
invalid:
    du_set_text(&d->items[PG_MESSAGE],_("Check the values and try again."));u->dirty=1;return 1;
}
static void page_dialog(struct cp_ui *p,struct du_ui *u,int properties,int id)
{
    if(properties)p->prop_paper_explicit=0;
    box(u,id,properties?_("Printer Properties"):_("Page Setup"),properties?376:340);
    /* The tab strip of Printer Properties takes the top of the dialog: the paper controls start 40 below. */
    int oy=properties?40:0;
    unsigned printer=current_printer(p);
    struct cp_printer *device=&p->config->printers[properties?p->printer:printer];
    label(u,PG_SIZE_L,C_("dialog:page setup", "Paper &size:"),12,38+oy,88);u->dialog.items[PG_SIZE_L].buddy=-32000-(int)PG_SIZE;
    struct du_widget *paper=field(u,PG_SIZE,DU_COMBO,"",34+oy);
    position(u,PG_SIZE,100,34+oy,196,22);paper->items=papers;paper->count=4;
    paper->value=p->page.width==612 && p->page.height==792?0:p->page.width==612 && p->page.height==1008?1:p->page.width==595 && p->page.height==842?2:3;
    buddy(u,PG_SOURCE_L,C_("dialog:page setup", "Sourc&e:"),12,68+oy,88,PG_SOURCE);
    struct du_widget *source=field(u,PG_SOURCE,DU_COMBO,"",64+oy);
    position(u,PG_SOURCE,100,64+oy,196,22);source->items=sources;source->count=CP_SOURCES;
    unsigned chosen=properties?printer_source(p,p->printer):p->source_explicit?p->paper_source:printer_source(p,printer);
    source->value=chosen<CP_SOURCES?(int)chosen:0;
    source_state(u,device->driver);
    field(u,PG_ORIENT_G,DU_GROUP,_("Orientation"),96+oy);position(u,PG_ORIENT_G,12,96+oy,284,46);
    struct du_widget *w=field(u,PG_PORTRAIT,DU_RADIO,C_("dialog:page setup", "&Portrait"),114+oy);position(u,PG_PORTRAIT,24,114+oy,124,20);w->value=!p->page.landscape;w->total=1;
    w=field(u,PG_LANDSCAPE,DU_RADIO,C_("dialog:page setup", "&Landscape"),114+oy);position(u,PG_LANDSCAPE,158,114+oy,130,20);w->value=p->page.landscape;w->total=1;
    buddy(u,PG_WIDTH_L,C_("dialog:page setup", "&Width:"),12,156+oy,50,PG_WIDTH);length(u,PG_WIDTH,p->page.width,64,152+oy,70);
    buddy(u,PG_HEIGHT_L,C_("dialog:page setup", "&Height:"),150,156+oy,54,PG_HEIGHT);length(u,PG_HEIGHT,p->page.height,206,152+oy,70);
    field(u,PG_MARGIN_G,DU_GROUP,metric()?_("Margins (millimeters)"):_("Margins (inches)"),184+oy);position(u,PG_MARGIN_G,12,184+oy,284,86);
    const char *const names[]={C_("dialog:page setup", "Le&ft:"),C_("dialog:page setup", "&Top:"),C_("dialog:page setup", "&Right:"),C_("dialog:page setup", "&Bottom:")};
    const unsigned values[]={p->page.left,p->page.top,p->page.right,p->page.bottom};
    const unsigned edits[]={PG_LEFT,PG_TOP,PG_RIGHT,PG_BOTTOM},labels[]={PG_LEFT_L,PG_TOP_L,PG_RIGHT_L,PG_BOTTOM_L};
    for(unsigned i=0;i<4;i++){
        /* Left and Top in the first column, Right and Bottom in the second; Left and Right above Top and Bottom */
        int x=i<2?24:152,row=(i==0||i==2?208:238)+oy;
        buddy(u,labels[i],names[i],x,row+2,50,edits[i]);length(u,edits[i],values[i],x+52,row,64);
    }
    field(u,PG_SAMPLE,DU_GROUP,_("Sample"),28+oy);position(u,PG_SAMPLE,312,28+oy,156,176);
    field(u,PG_MESSAGE,DU_LABEL,"",properties?330:278);u->dialog.accept=print_accept;u->dialog.accept_ctx=p;
    u->dialog.on_event=page_event;u->dialog.on_draw=sample_draw;u->dialog.focus=2;
    if(properties){
        /* The tab body is rendered before its controls. All controls retain
         * their values when another page is selected; Cancel commits none. */
        u->dialog.items[PG_PAPER]=u->dialog.items[PG_SIZE];u->dialog.items[PG_PAPER].id=-32000-(int)PG_PAPER;
        struct du_widget *tabs=field(u,2,DU_TABS,"",32);position(u,2,10,32,460,294);
        tabs->items=property_tabs;tabs->count=4;tabs->active=0;
        u->dialog.items[PG_SIZE_L].buddy=-32000-(int)PG_PAPER;
        label(u,PG_NAME_L,C_("dialog:page setup", "&Name:"),22,80,60);u->dialog.items[PG_NAME_L].buddy=-32000-(int)PG_NAME;
        field(u,PG_NAME,DU_EDIT,device->name,78);position(u,PG_NAME,90,78,375,22);
        label(u,PG_PORT_L,C_("dialog:page setup", "&Port:"),22,80,60);u->dialog.items[PG_PORT_L].buddy=-32000-(int)PG_PORT;
        field(u,PG_PORT,DU_EDIT,device->port,78);position(u,PG_PORT,90,78,375,22);
        label(u,PG_DRIVER_L,C_("dialog:page setup", "&Driver:"),22,118,60);u->dialog.items[PG_DRIVER_L].buddy=-32000-(int)PG_DRIVER;
        struct du_widget *driver=field(u,PG_DRIVER,DU_COMBO,"",116);position(u,PG_DRIVER,90,116,270,22);
        driver->items=drivers;driver->count=3;driver->value=device->driver;
        const struct cp_ext_entry *entry=ext_of(p,p->printer);
        label(u,PG_COMMENT_L,C_("dialog:page setup", "C&omment:"),22,110,66);u->dialog.items[PG_COMMENT_L].buddy=-32000-(int)PG_COMMENT;
        field(u,PG_COMMENT,DU_EDIT,entry?entry->comment:"",108);position(u,PG_COMMENT,90,108,375,22);
        label(u,PG_NOTE,_("Documents are kept on this computer until the printer is ready."),22,146,430);
        const char *graphics=device->driver==CP_TEXT?_("Text printer: characters only"):device->driver==CP_PCL?_("PCL 5: monochrome output"):_("PostScript: color output");
        label(u,PG_GRAPHICS,graphics,22,82,430);
        struct cp_binding bound;
        p->setup_shown=p->driver_setup && !cp_binding_get(p->root,p->printer,device->name,&bound);
        struct du_widget *setup=field(u,PG_SETUP,DU_BUTTON,C_("dialog:page setup", "Set&up..."),115);position(u,PG_SETUP,370,115,95,24);
        setup->disabled=p->setup_running;
        u->dialog.count=PG_COUNT;position(u,PG_MESSAGE,12,330,450,18);u->dialog.on_key=property_key;property_visible(u);
    }else{
        /* Page Setup's Printer button: the properties of the printer this page is for (PSD_DISABLEPRINTER off). */
        struct du_widget *b=field(u,PG_BUTTON,DU_BUTTON,C_("dialog:page setup", "Pri&nter..."),310);position(u,PG_BUTTON,12,310,104,23);
        (void)b;
        u->dialog.count=PG_COUNT;
        for(unsigned i=PG_NAME;i<PG_COUNT;i++)if(i!=PG_BUTTON && i!=PG_SAMPLE && i!=PG_SOURCE && i!=PG_SOURCE_L)u->dialog.items[i].hidden=1;   /* the Properties-only slots stay empty */
    }
}
void cp_ui_driver_setup_done(struct cp_ui *p,struct du_ui *u,int result,int error)
{
    p->setup_running=0;
    int open=properties_open(p) && (du_dialog_id(u)==PAGE_DIALOG || du_dialog_id(u)==PROPS_DIALOG) && p->printer<CP_PRINTERS;
    if(!open)return;
    struct du_dialog *d=&u->dialog;d->items[PG_SETUP].disabled=0;
    if(result==1){
        /* The driver's new orientation and paper become the printer's page in this dialog (stored with OK, as the others). */
        static uint8_t dm[CP_DEVMODE_MAX];size_t n=0;
        struct cp_page page=p->page;page_fields(d,&page);
        if(!cp_devmode_get(p->root,p->printer,p->config->printers[p->printer].name,dm,sizeof(dm),&n) && cp_devmode_page(dm,n,&page)){
            char text[24];
            length_text(text,sizeof(text),page.width);du_set_text(&d->items[PG_WIDTH],text);
            length_text(text,sizeof(text),page.height);du_set_text(&d->items[PG_HEIGHT],text);
            d->items[PG_LANDSCAPE].value=(int)page.landscape;d->items[PG_PORTRAIT].value=!page.landscape;
            int paper=page.width==612 && page.height==792?0:page.width==612 && page.height==1008?1:page.width==595 && page.height==842?2:3;
            d->items[PG_PAPER].value=d->items[PG_SIZE].value=paper;
        }
        du_set_text(&d->items[PG_MESSAGE],_("The printer driver's settings were saved."));
    }else if(result==2)du_set_text(&d->items[PG_MESSAGE],"");
    else{
        char text[160];snprintf(text,sizeof(text),_("The printer driver's setup failed: %s"),cp_error_text(error));
        du_set_text(&d->items[PG_MESSAGE],text);
    }
    u->dirty=1;
}
void cp_ui_setup(struct cp_ui *p,struct du_ui *u)
{
    if(p->active || p->job.started)return;
    if(init(p)){notice(u,init_error());return;}
    page_dialog(p,u,0,PAGE_DIALOG);p->active=2;
}
void cp_ui_properties(struct cp_ui *p,struct du_ui *u,unsigned printer)
{
    if(p->active || p->job.started)return;
    int failed=init(p);
    if(failed){notice(u,init_error());return;}
    if(printer>=CP_PRINTERS || !p->config->printers[printer].present){notice(u,_("The printer is not available."));return;}
    p->printer=printer;p->page=p->config->printers[printer].page;p->result=0;
    page_dialog(p,u,1,PAGE_DIALOG);p->active=4;
}
static void print_changed(struct du_ui *u,const struct du_event *event,void *arg)
{
    struct cp_ui *p=arg;
    if(event->id==-32000-(int)PI_PRINTER){print_status(p,u);return;}
    if(event->id==-32000-(int)PI_PROPERTIES && event->type==DU_EV_ACTIVATE){
        /* fx-owned-dialogs-2: Printer Properties is a dialog owned by Print
         * (PrintDlg's Properties button); the toolkit keeps Print, with its
         * state, below it and brings it back when it closes. Its paper,
         * orientation, margins and source apply to this document. */
        unsigned depth=du_dialog_depth(u);
        int chosen=u->dialog.items[PI_PRINTER].value;
        if(chosen>=0 && (unsigned)chosen<u->dialog.items[PI_PRINTER].count)p->printer=p->printer_ids[chosen];
        du_dialog_nest(u);page_dialog(p,u,0,PAGE_DIALOG);
        if(du_dialog_depth(u)!=depth+1){p->active=0;discard(p);return;}   /* Print could not be kept: no memory */
        u->dialog.items[0].text[0]=0;
        du_set_text(&u->dialog.items[0],"OK");snprintf(u->dialog.title,sizeof(u->dialog.title),"%s",_("Printer Properties"));p->active=3;
        u->dialog.items[PG_BUTTON].hidden=1;   /* the Printer button belongs to Page Setup */
        return;
    }
    collate_state(p,u);
}
static int print_event(struct du_ui *u,const struct du_event *event)
{
    struct cp_ui *p=u->dialog.accept_ctx;print_changed(u,event,p);
    return event->type==DU_EV_ACTIVATE && event->id==-32000-(int)PI_PROPERTIES;
}
static void print_dialog(struct cp_ui *p,struct du_ui *u)
{
    if(init(p)){discard(p);notice(u,init_error());return;}
    unsigned selected=p->printer<CP_PRINTERS?p->printer:p->config->default_printer;
    box(u,PRINT_DIALOG,C_("dialog:print", "Print"),352);du_set_text(&u->dialog.items[0],C_("dialog:print", "&Print"));
    field(u,PI_PRINTER_G,DU_GROUP,_("Printer"),26);position(u,PI_PRINTER_G,12,26,456,134);
    buddy(u,PI_NAME_L,C_("dialog:print", "&Name:"),22,50,70,PI_PRINTER);struct du_widget *list=field(u,PI_PRINTER,DU_COMBO,"",48);position(u,PI_PRINTER,96,48,240,22);
    for(unsigned i=0;i<CP_PRINTERS;i++)if(p->config->printers[i].present){
        unsigned k=list->count++;p->printer_ids[k]=i;p->printer_rows[k].text[0]=p->config->printers[i].name;if(i==selected)list->value=k;
    }
    list->items=p->printer_rows;field(u,PI_PROPERTIES,DU_BUTTON,C_("dialog:print", "P&roperties..."),47);position(u,PI_PROPERTIES,346,47,112,24);
    label(u,PI_STATUS_L,_("Status:"),22,78,70);field(u,PI_STATUS,DU_LABEL,"",78);position(u,PI_STATUS,96,78,360,20);
    label(u,PI_TYPE_L,_("Type:"),22,98,70);field(u,PI_TYPE,DU_LABEL,"",98);position(u,PI_TYPE,96,98,360,20);
    label(u,PI_WHERE_L,_("Where:"),22,118,70);field(u,PI_WHERE,DU_LABEL,"",118);position(u,PI_WHERE,96,118,360,20);
    label(u,PI_COMMENT_L,_("Comment:"),22,138,70);field(u,PI_COMMENT,DU_LABEL,"",138);position(u,PI_COMMENT,96,138,360,20);
    field(u,PI_RANGE_G,DU_GROUP,C_("dialog:print", "Print range"),168);position(u,PI_RANGE_G,12,168,226,96);
    struct du_widget *all=field(u,PI_ALL,DU_RADIO,C_("dialog:print", "&All"),190);position(u,PI_ALL,24,190,120,20);all->total=2;all->value=!p->page.first;
    struct du_widget *range=field(u,PI_PAGES,DU_RADIO,C_("dialog:print", "Pa&ges"),212);position(u,PI_PAGES,24,212,72,20);range->total=2;range->value=!!p->page.first;
    buddy(u,PI_FROM_L,C_("dialog:print", "Fro&m:"),98,214,36,PI_FROM);number(u,PI_FROM,p->page.first?p->page.first:1,136,210,36);
    buddy(u,PI_TO_L,C_("dialog:print", "&To:"),176,214,22,PI_TO);number(u,PI_TO,p->page.last?p->page.last:1,198,210,36);
    struct du_widget *selection=field(u,PI_SELECTION,DU_RADIO,C_("dialog:print", "&Selection"),234);position(u,PI_SELECTION,24,234,120,20);
    selection->total=2;selection->disabled=!p->has_selection;selection->value=0;
    field(u,PI_COPIES_G,DU_GROUP,C_("dialog:print", "Copies"),168);position(u,PI_COPIES_G,250,168,218,96);
    buddy(u,PI_COPIES_L,C_("dialog:print", "Number of &copies:"),262,194,108,PI_COPIES);number(u,PI_COPIES,p->page.copies,372,190,50);
    struct du_widget *collate=field(u,PI_COLLATE,DU_CHECKBOX,C_("dialog:print", "C&ollate"),226);position(u,PI_COLLATE,262,226,190,20);collate->value=!p->uncollated;
    field(u,PI_FILE_CHECK,DU_CHECKBOX,C_("dialog:print", "Print to fil&e"),274);position(u,PI_FILE_CHECK,12,274,108,20);
    field(u,PI_FILE,DU_EDIT,"/Documents/print-output.prn",272);position(u,PI_FILE,124,272,344,22);
    field(u,PI_MESSAGE,DU_LABEL,"",302);position(u,PI_MESSAGE,12,302,456,18);
    u->dialog.count=PI_COUNT;
    print_status(p,u);collate_state(p,u);
    u->dialog.focus=2;u->dialog.accept=print_accept;u->dialog.accept_ctx=p;
    u->dialog.on_event=print_event;p->active=1;
}
void cp_ui_text(struct cp_ui *p,struct du_ui *u,const char *title,const char *text,size_t bytes)
{
    if (p->active || p->job.started) return;
    if (bytes>CP_MAX_BYTES || (!text&&bytes)) { notice(u,_("The document is too large to print."));return; }
    p->snapshot=malloc(bytes?bytes:1);
    if (!p->snapshot) { notice(u,_("Not enough memory to print."));return; }
    if (bytes) memcpy(p->snapshot,text,bytes);
    p->formatted=0;p->preset=0;p->bytes=bytes;p->image=0;p->has_selection=0;p->selection_only=0;
    snprintf(p->title,sizeof(p->title),"%s",title?title:_("Document"));print_dialog(p,u);
}
void cp_ui_text_selection(struct cp_ui *p,struct du_ui *u,const char *title,const char *text,size_t bytes,size_t sel_start,size_t sel_end)
{
    if (p->active || p->job.started) return;
    cp_ui_text(p,u,title,text,bytes);
    /* cp_ui_text builds the dialog; the Selection radio is offered only for a real selection inside the text. */
    if (!p->active || !p->snapshot || p->image) return;
    if (sel_start<sel_end && sel_end<=bytes) {
        p->has_selection=1;p->sel_start=sel_start;p->sel_end=sel_end;
        u->dialog.items[PI_SELECTION].disabled=0;
        /* Windows opens Print with Selection chosen when there is one. */
        u->dialog.items[PI_ALL].value=0;u->dialog.items[PI_SELECTION].value=1;u->dirty=1;
    }
}
void cp_ui_image(struct cp_ui *p,struct du_ui *u,const char *title,const uint32_t *pixels,unsigned width,unsigned height)
{
    if (p->active || p->job.started) return;
    if (!pixels || !width || !height || width>CP_MAX_BYTES/4/height) { notice(u,_("The picture is too large to print."));return; }
    p->bytes=(size_t)width*height*4;p->snapshot=malloc(p->bytes);
    if (!p->snapshot) { notice(u,_("Not enough memory to print."));return; }
    memcpy(p->snapshot,pixels,p->bytes);p->width=width;p->height=height;p->image=1;p->formatted=0;p->preset=0;p->has_selection=0;
    snprintf(p->title,sizeof(p->title),"%s",title?title:_("Picture"));print_dialog(p,u);
}
void cp_ui_doc_ex(struct cp_ui *p,struct du_ui *u,const char *title,const struct cp_page *initial,cp_prepare2_fn prepare,void *ctx,int has_selection)
{
    if (p->active || p->job.started || !prepare) return;
    p->formatted=1;p->image=0;p->prepare=NULL;p->prepare2=prepare;p->prepare_ctx=ctx;p->has_selection=has_selection!=0;
    if (initial && cp_page_valid(initial)) { p->page=*initial;p->preset=1;p->printer=CP_PRINTERS; }
    else p->preset=0;
    snprintf(p->title,sizeof(p->title),"%s",title?title:_("Document"));print_dialog(p,u);
    if (p->active && has_selection) {
        u->dialog.items[PI_SELECTION].disabled=0;u->dialog.items[PI_ALL].value=0;u->dialog.items[PI_SELECTION].value=1;u->dirty=1;
    }
}
void cp_ui_doc(struct cp_ui *p,struct du_ui *u,const char *title,const struct cp_page *initial,cp_prepare_fn prepare,void *ctx)
{
    if (p->active || p->job.started || !prepare) return;
    p->formatted=1;p->image=0;p->prepare=prepare;p->prepare2=NULL;p->prepare_ctx=ctx;p->has_selection=0;
    if (initial && cp_page_valid(initial)) { p->page=*initial;p->preset=1;p->printer=CP_PRINTERS; }
    else p->preset=0;
    snprintf(p->title,sizeof(p->title),"%s",title?title:_("Document"));print_dialog(p,u);
}
/* What the spooler needs besides the page: Collate and the paper source of this document (Page Setup's choice, else
 * the printer's default). */
static struct cp_submit_options submit_options(const struct cp_ui *p)
{
    return (struct cp_submit_options){.uncollated=(uint32_t)p->uncollated,.source=p->source_explicit?p->paper_source:CP_SOURCE_PRINTER};
}
static void submit(void *arg)
{
    struct cp_ui *p=arg;struct cp_submit_options options=submit_options(p);
    const char *target=p->target[0]?p->target:NULL;
    if (p->formatted) p->result=cp_submit_doc_ex(p->root,p->printer,p->title,&p->doc,&p->page,target,&options);
    else if (p->image==2) p->result=cp_submit_file(p->root,p->printer,p->title,p->source,&p->page,target);
    else if (p->image) p->result=cp_submit_image_ex(p->root,p->printer,p->title,p->snapshot,p->width,p->height,&p->page,target,&options);
    else if (p->selection_only) p->result=cp_submit_text_ex(p->root,p->printer,p->title,(const char *)p->snapshot+p->sel_start,p->sel_end-p->sel_start,&p->page,target,&options);
    else p->result=cp_submit_text_ex(p->root,p->printer,p->title,p->snapshot,p->bytes,&p->page,target,&options);
    p->error=errno;
}
void cp_ui_document(struct cp_ui *p,struct du_ui *u,const char *title,void *document,
                    int (*render)(void *,FILE *,unsigned,const struct cp_page *),void (*release)(void *))
{
    if(p->active || p->job.started || !document || !render || !release) {
        if(document && release)release(document);return;
    }
    p->formatted=0;p->preset=0;p->document=document;p->render=render;p->release=release;p->image=2;p->has_selection=0;
    snprintf(p->title,sizeof(p->title),"%s",title?title:_("Document"));print_dialog(p,u);
}
/* The Printer Properties of Page Setup or of the Printers folder were accepted: the comment and default source are
 * stored in the extension record (print.h; the config and job records keep their layout). From Page Setup the
 * printer's configuration is stored too: nobody else would. 0 or -errno. */
static int store_properties(struct cp_ui *p,int persist_printer)
{
    if(p->printer>=CP_PRINTERS)return 0;
    const struct cp_printer *printer=&p->config->printers[p->printer];
    if(persist_printer && cp_printer_update(p->root,p->printer,printer))return -errno;
    if(cp_ext_set(p->root,p->printer,printer->name,p->prop_comment,p->prop_source<CP_SOURCES?p->prop_source:CP_SOURCE_AUTO))return -errno;
    return 0;
}
int cp_ui_event(struct cp_ui *p,struct du_ui *u,const struct du_event *e)
{
    if (e->type!=DU_EV_DIALOG || (e->id!=PRINT_DIALOG && e->id!=PAGE_DIALOG && e->id!=PROPS_DIALOG && e->id!=PRINT_NOTICE)) return 0;
    if (e->id==PRINT_NOTICE) return 1;
    int was=p->active;
    p->active=0;
    if(e->id==PAGE_DIALOG || e->id==PROPS_DIALOG){
        p->result=e->index==0;
        if(p->result && (was==4 || was==5)){
            int error=store_properties(p,was==5);
            if(error)notice(u,ciuki_strerror(-error));
        }
        if(was==3 && du_dialog_id(u)==PRINT_DIALOG){p->active=1;u->dirty=1;}   /* back in Print, as it was */
        else if(was==5 && du_dialog_id(u)==PAGE_DIALOG){p->active=2;p->page=p->setup_page;p->printer=p->setup_printer;u->dirty=1;}   /* back in Page Setup */
        else if(was==5){p->page=p->setup_page;p->printer=p->setup_printer;}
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
        if(failed) { discard(p);notice(u,cp_error_text(error));return 1; }
    } else if (p->formatted) { /* prepare on the UI owner; the worker only writes */
        cp_doc_free(&p->doc);
        int pr;
        if(p->prepare2){
            struct cp_request request={.page=p->page,.driver=p->config->printers[p->printer].driver,.selection=p->selection_only,.uncollated=p->uncollated,
                                       .source=p->source_explicit?p->paper_source:printer_source(p,p->printer)};
            pr=p->prepare2(p->prepare_ctx,&request,&p->doc);
        }else pr=p->prepare(p->prepare_ctx,&p->page,p->config->printers[p->printer].driver,&p->doc);
        if (pr) { discard(p);notice(u,pr==-ENOMEM?_("Not enough memory to print."):_("The document could not be prepared for printing."));return 1; }
    }
    int r=du_job_start_ui(&p->job,submit,p,u);
    if (r) { discard(p);notice(u,cp_error_text(-r)); }
    return 1;
}
void cp_ui_poll(struct cp_ui *p,struct du_ui *u)
{
    if (!du_job_ready(&p->job) || u->dialog.kind) return;
    du_job_finish(&p->job);discard(p);
    char text[128];
    if (p->result<0) snprintf(text,sizeof(text),_("The document could not be queued: %s"),cp_error_text(p->error));
    else snprintf(text,sizeof(text),_("Document queued as job %d. Open Printers to view or cancel it."),p->result);
    notice(u,text);
}
void cp_ui_destroy(struct cp_ui *p)
{ du_job_finish(&p->job);discard(p);free(p->config);p->config=NULL;free(p->ext);p->ext=NULL;free(p->parent_dialog);p->parent_dialog=NULL; }
