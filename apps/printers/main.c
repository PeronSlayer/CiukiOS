/* SPDX-License-Identifier: MIT */
#include "../libprint/print.h"
#include "../libprint/dialog.h"
#include "../libprint/provider.h"
#include "../libprint/details.h"
#include "../libdeskui/deskui.h"
#include "../libdeskui/job.h"
#include "../accessories/acc.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LIST=1,JOBS,ADD,DEFAULT,PRINTER_PAUSE,PURGE,PAUSE,RESUME,CANCEL,STATUS,NAME,PORT,DRIVER,FINISH,BACK,INTRO,OFFLINE,NAME_LABEL,PORT_LABEL,PROPERTIES,SAVE_PROPERTIES,RESTART,REFRESH,ABOUT };
struct printers {
    struct du_window window;
    struct du_ui ui;
    struct du_job work;
    struct cp_ui property;
    struct cp_printer edited;
    struct du_menu menus[4];
    struct du_menu_item printer_menu[6],document_menu[4],view_menu[1],help_menu[1];
    const char *root;
    struct cp_config config,loaded_config;
    struct cp_job jobs[CP_JOBS],loaded_jobs[CP_JOBS];
    struct cp_details details[CP_JOBS],loaded_details[CP_JOBS];
    unsigned loaded_count;
    unsigned ids[CP_JOBS],printer_ids[CP_PRINTERS],count,printers;
    struct du_item printer_items[CP_PRINTERS],job_items[CP_JOBS];
    char labels[CP_PRINTERS][96],job_labels[CP_JOBS][32],states[CP_JOBS][48];
    char pages[CP_JOBS][24],sizes[CP_JOBS][24],submitted[CP_JOBS][32];
    int command,error,wizard;
    int offline,loaded_offline;
    unsigned offline_mask,loaded_offline_mask;
    unsigned selected,id,driver;
    char name[64],port[CP_PATH];
};
static void background(void *v)
{
    struct printers *a=v;int e=0;
    if(cp_init(a->root))e=-1;
    if(!e)switch(a->command){
    case DEFAULT:e=cp_set_default(a->root,a->selected);break;
    case PRINTER_PAUSE:e=cp_printer_pause(a->root,a->selected,!a->config.printers[a->selected].paused);break;
    case PURGE:e=cp_purge(a->root,a->selected);break;
    case PAUSE:e=cp_job_control(a->root,a->id,CP_PAUSE);break;
    case RESUME:e=cp_job_control(a->root,a->id,CP_RESUME);break;
    case CANCEL:e=cp_job_control(a->root,a->id,CP_CANCEL);break;
    case OFFLINE:e=cp_printer_offline(a->root,a->selected,!a->offline);break;
    case RESTART:e=cp_job_control(a->root,a->id,CP_RESTART);break;
    case SAVE_PROPERTIES:e=cp_printer_update(a->root,a->selected,&a->edited);break;
    case FINISH:e=cp_add_printer(a->root,a->name,a->port,a->driver,NULL);break;
    }
    a->error=e?errno:0;
    if(cp_config_load(a->root,&a->loaded_config)){a->error=errno;return;}
    a->loaded_offline_mask=0;
    for(unsigned i=0;i<CP_PRINTERS;i++)if(a->loaded_config.printers[i].present){
        int deferred=cp_printer_is_offline(a->root,i);
        if(deferred<0)a->error=errno;
        else if(deferred)a->loaded_offline_mask|=1u<<i;
    }
    a->loaded_offline=(a->loaded_offline_mask>>a->selected)&1;
    a->loaded_count=0;
    unsigned ids[CP_JOBS];int n=cp_job_ids(a->root,ids);
    for(int i=0;i<n;i++)if(!cp_job_read(a->root,ids[i],&a->loaded_jobs[a->loaded_count])){
        struct cp_details *details=&a->loaded_details[a->loaded_count];
        if(cp_job_details(a->root,ids[i],details))memset(details,0,sizeof(*details));
        a->loaded_count++;
    }
}
static void schedule(struct printers *a,int command)
{
    if(a->work.started)return;a->command=command;
    int e=du_job_start_ui(&a->work,background,a,&a->ui);
    if(e)du_set_text(du_get(&a->ui,STATUS),"Cannot start print queue worker.");
}
static void refresh(struct printers *a)
{
    a->printers=0;
    for(unsigned i=0;i<CP_PRINTERS;i++)if(a->config.printers[i].present){
        unsigned k=a->printers++;a->printer_ids[k]=i;
        snprintf(a->labels[k],sizeof(a->labels[k]),"%s%s%s%s",a->config.printers[i].name,i==a->config.default_printer?" (Default)":"",a->config.printers[i].paused?" [Paused]":"",a->offline_mask&(1u<<i)?" [Offline]":"");
        a->printer_items[k].text[0]=a->labels[k];a->printer_items[k].text[1]=a->config.printers[i].port;
    }
    struct du_widget *w=du_get(&a->ui,LIST);w->items=a->printer_items;w->count=a->printers;if(w->active>=w->count)w->active=0;
    if(a->printers)a->selected=a->printer_ids[w->active];
    a->offline=(a->offline_mask>>a->selected)&1;
    unsigned n=0;
    for(unsigned i=0;i<a->count;i++)if(a->jobs[i].printer==a->selected){
        snprintf(a->job_labels[n],sizeof(a->job_labels[n]),"%u",a->jobs[i].id);
        snprintf(a->states[n],sizeof(a->states[n]),"%s (%u/%u)",cp_state_name(a->jobs[i].state),a->jobs[i].offset,a->jobs[i].bytes);
        a->job_items[n].text[0]=a->job_labels[n];a->job_items[n].text[1]=a->jobs[i].title;a->job_items[n].text[2]=a->states[n];n++;
        struct cp_details *details=&a->details[i];
        if(details->pages)snprintf(a->pages[n-1],sizeof(a->pages[n-1]),"%u",details->pages);
        else snprintf(a->pages[n-1],sizeof(a->pages[n-1]),"%s","?");
        snprintf(a->sizes[n-1],sizeof(a->sizes[n-1]),"%u",a->jobs[i].bytes);
        const uint16_t *t=details->submitted;
        if(t[0])snprintf(a->submitted[n-1],sizeof(a->submitted[n-1]),"%04u-%02u-%02u %02u:%02u",t[0],t[1],t[3],t[4],t[5]);
        else a->submitted[n-1][0]=0;
        a->job_items[n-1].text[3]=details->user;a->job_items[n-1].text[4]=a->pages[n-1];
        a->job_items[n-1].text[5]=a->sizes[n-1];a->job_items[n-1].text[6]=a->submitted[n-1];
    }
    w=du_get(&a->ui,JOBS);w->items=a->job_items;w->count=n;if(w->active>=n)w->active=0;
    du_set_text(du_get(&a->ui,STATUS),a->error?strerror(a->error):"Print jobs continue in the background. Offline jobs retry automatically.");
    du_set_text(du_get(&a->ui,OFFLINE),a->offline?"Use Printer Online":"Use Printer Offline");
    du_set_text(du_get(&a->ui,PRINTER_PAUSE),a->config.printers[a->selected].paused?"Resume Printer":"Pause Printer");
    a->printer_menu[2].flags=a->config.printers[a->selected].paused?DU_ITEM_CHECKED:0;
    a->printer_menu[3].flags=a->offline?DU_ITEM_CHECKED:0;
    du_invalidate(&a->ui,(struct du_rect){0,0,660,430});
}
static void wizard(struct printers *a,int show)
{
    a->wizard=show;
    a->ui.menu_count=show?0:4;
    du_get(&a->ui,OFFLINE)->hidden=show;
    du_get(&a->ui,PROPERTIES)->hidden=show;
    du_get(&a->ui,NAME_LABEL)->hidden=!show;du_get(&a->ui,PORT_LABEL)->hidden=!show;
    for(int id=LIST;id<=CANCEL;id++){struct du_widget *w=du_get(&a->ui,id);if(w)w->hidden=show;}
    for(int id=NAME;id<=INTRO;id++){struct du_widget *w=du_get(&a->ui,id);if(w)w->hidden=!show;}
    if(show){du_set_text(du_get(&a->ui,NAME),"My Printer");du_set_text(du_get(&a->ui,PORT),"/dev/lpt0");a->driver=CP_TEXT;du_set_text(du_get(&a->ui,DRIVER),"Driver: Generic Text");}
    du_invalidate(&a->ui,(struct du_rect){0,0,660,430});
}
static void event(struct du_ui *u,const struct du_event *e,void *v)
{
    struct printers *a=v;
    if(e->type==DU_EV_DIALOG && cp_ui_event(&a->property,u,e)){
        if(a->property.result && a->property.config){a->edited=a->property.config->printers[a->selected];a->property.result=0;schedule(a,SAVE_PROPERTIES);}
        return;
    }
    if(a->property.active)return;
    if(e->type==DU_EV_TICK){if(!a->wizard)schedule(a,0);return;}
    if(e->type==DU_EV_SELECT && e->id==LIST && !a->work.started){refresh(a);schedule(a,0);return;}
    if(e->type!=DU_EV_ACTIVATE || a->work.started)return;
    if(e->id==ADD){wizard(a,1);return;}
    if(e->id==BACK){wizard(a,0);return;}
    if(e->id==PROPERTIES){a->property.root=a->root;cp_ui_properties(&a->property,u,a->selected);return;}
    if(e->id==ABOUT){du_message(u,33000,"Printers","Documents print in the background. Use Printer Offline keeps jobs on this computer. Resume or Restart a document from the Document menu.",DU_DLG_ICON_INFO,NULL,0,0,0);return;}
    if(e->id==DRIVER){static const char *const names[]={"Driver: Generic Text","Driver: PostScript","Driver: PCL 5"};a->driver=(a->driver+1)%3;du_set_text(du_get(u,DRIVER),names[a->driver]);return;}
    if(e->id==FINISH){
        const char *name=du_get(u,NAME)->text,*port=du_get(u,PORT)->text;
        if(!*name || strlen(name)>=sizeof(a->name) || !cp_port_valid(port)){du_set_text(du_get(u,STATUS),"Enter a printer name and an absolute port/file path or a UNC printer name.");return;}
        strcpy(a->name,name);strcpy(a->port,port);wizard(a,0);schedule(a,FINISH);return;
    }
    struct du_widget *j=du_get(u,JOBS);a->id=j->active<j->count?(unsigned)strtoul(a->job_labels[j->active],NULL,10):0;
    if(((e->id>=PAUSE && e->id<=CANCEL) || e->id==RESTART) && !a->id)return;
    schedule(a,e->id);
}
static void idle(void *v)
{struct printers *a=v;if(du_job_ready(&a->work)){du_job_finish(&a->work);a->config=a->loaded_config;a->offline_mask=a->loaded_offline_mask;a->count=a->loaded_count;memcpy(a->jobs,a->loaded_jobs,a->count*sizeof(a->jobs[0]));memcpy(a->details,a->loaded_details,a->count*sizeof(a->details[0]));refresh(a);}}
static void setup(struct printers *a)
{
    struct du_ui *u=&a->ui;u->event=event;u->user=a;
    a->printer_menu[0]=(struct du_menu_item){"&Add Printer...",ADD,0,0,0};
    a->printer_menu[1]=(struct du_menu_item){"Set as &Default",DEFAULT,0,0,0};
    a->printer_menu[2]=(struct du_menu_item){"&Pause Printing",PRINTER_PAUSE,0,0,0};
    a->printer_menu[3]=(struct du_menu_item){"Use Printer &Offline",OFFLINE,0,0,0};
    a->printer_menu[4]=(struct du_menu_item){"Cancel All &Documents",PURGE,0,0,0};
    a->printer_menu[5]=(struct du_menu_item){"P&roperties",PROPERTIES,0,0,0};
    a->document_menu[0]=(struct du_menu_item){"&Pause",PAUSE,0,0,0};a->document_menu[1]=(struct du_menu_item){"&Resume",RESUME,0,0,0};
    a->document_menu[2]=(struct du_menu_item){"R&estart",RESTART,0,0,0};a->document_menu[3]=(struct du_menu_item){"&Cancel",CANCEL,0,0,0};
    a->view_menu[0]=(struct du_menu_item){"&Refresh",REFRESH,DU_KEY_F5,0,0};a->help_menu[0]=(struct du_menu_item){"&About Printing",ABOUT,0,0,0};
    a->menus[0]=(struct du_menu){"&Printer",a->printer_menu,6};a->menus[1]=(struct du_menu){"&Document",a->document_menu,4};
    a->menus[2]=(struct du_menu){"&View",a->view_menu,1};a->menus[3]=(struct du_menu){"&Help",a->help_menu,1};u->menus=a->menus;u->menu_count=4;
    struct du_widget *w=du_add(u,DU_LISTVIEW,LIST,(struct du_rect){12,32,636,80},"");w->view=DU_DETAILS;w->column_count=2;w->columns[0]=(struct du_column){"Printer",280,0};w->columns[1]=(struct du_column){"Port / output file",330,0};
    du_add(u,DU_BUTTON,ADD,(struct du_rect){12,120,116,26},"Add Printer...");
    du_add(u,DU_BUTTON,DEFAULT,(struct du_rect){136,120,120,26},"Set as Default");
    du_add(u,DU_BUTTON,PRINTER_PAUSE,(struct du_rect){264,120,164,26},"Pause / Resume Printer");
    du_add(u,DU_BUTTON,PURGE,(struct du_rect){436,120,140,26},"Purge Queue");
    w=du_add(u,DU_LISTVIEW,JOBS,(struct du_rect){12,158,636,174},"");w->view=DU_DETAILS;w->column_count=7;
    const char *headings[]={"Job","Document Name","Status / progress","Owner","Pages","Size","Submitted (UTC)"};
    unsigned widths[]={32,146,112,72,44,62,144};
    for(unsigned i=0;i<7;i++)w->columns[i]=(struct du_column){headings[i],widths[i],0};
    du_add(u,DU_BUTTON,PAUSE,(struct du_rect){12,342,100,26},"Pause Job");du_add(u,DU_BUTTON,RESUME,(struct du_rect){120,342,100,26},"Resume Job");du_add(u,DU_BUTTON,CANCEL,(struct du_rect){228,342,100,26},"Cancel Job");
    du_add(u,DU_BUTTON,OFFLINE,(struct du_rect){336,342,204,26},"Use Printer Offline");
    du_add(u,DU_BUTTON,PROPERTIES,(struct du_rect){548,342,100,26},"Properties...");
    du_add(u,DU_LABEL,STATUS,(struct du_rect){12,382,636,34},"Reading print queue...");
    du_add(u,DU_EDIT,NAME,(struct du_rect){12,74,450,26},"");du_add(u,DU_EDIT,PORT,(struct du_rect){12,132,610,26},"");
    du_add(u,DU_BUTTON,DRIVER,(struct du_rect){12,190,220,28},"");du_add(u,DU_BUTTON,FINISH,(struct du_rect){12,250,100,28},"Finish");du_add(u,DU_BUTTON,BACK,(struct du_rect){124,250,100,28},"Cancel");
    du_add(u,DU_LABEL,INTRO,(struct du_rect){12,16,626,24},"Add Printer: choose a local port, file or UNC network printer.");
    du_add(u,DU_LABEL,NAME_LABEL,(struct du_rect){12,54,450,16},"Printer name:");
    du_add(u,DU_LABEL,PORT_LABEL,(struct du_rect){12,112,610,16},"Port or output file:");
    wizard(a,0);
}
int main(int argc,char **argv)
{
    int channel,test;const char *path;if(acc_args(argc,argv,"printers",&channel,&test,&path)||path)return 2;
    struct printers *a=calloc(1,sizeof(*a));if(!a)return 1;
    if(du_window_open(&a->window,&a->ui,channel,660,430,"Printers")){free(a);return 1;}
    setup(a);
    wizard(a,0);du_timer_start(&a->ui,1,1000000000ull,1);schedule(a,0);
    int r=du_run(&a->window,idle,a);du_job_finish(&a->work);cp_ui_destroy(&a->property);du_window_destroy(&a->window);free(a);return r<0;
}
