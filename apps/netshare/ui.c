/* SPDX-License-Identifier: MIT */
#include "ui.h"
#include "browse_view.h"
#include <errno.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "l10n.h"
static void build(struct ns_ui *);
static int parse_ip(const char *s,uint32_t *address)
{
    unsigned a,b,c,d;char extra;
    if (sscanf(s,"%u.%u.%u.%u%c",&a,&b,&c,&d,&extra)!=4 || !a || a>=224 || b>255 || c>255 || d>255) return -1;
    uint8_t bytes[4]={(uint8_t)a,(uint8_t)b,(uint8_t)c,(uint8_t)d};memcpy(address,bytes,4);return 0;
}
static void format_ip(uint32_t address,char text[16])
{ const uint8_t *p=(const uint8_t *)&address;snprintf(text,16,"%u.%u.%u.%u",p[0],p[1],p[2],p[3]); }
static void note(struct ns_ui *a,const char *s)
{ struct du_widget *w=du_get(a->ui,S_STATUS);if (w) du_set_text(w,s); }
static struct du_widget *add(struct ns_ui *a,enum du_kind kind,int id,int x,int y,int w,int h,const char *s)
{ return du_add(a->ui,kind,id,(struct du_rect){x,y,w,h},s); }
static void background(void *v)
{
    struct ns_ui *a=v;a->error=0;
    if (a->operation==1 && ns_save(a->config_path,&a->work)) a->error=errno;
    if (a->operation==2) {
        char path[NS_PATH+16],temp[NS_PATH+20];snprintf(path,sizeof(path),"%s.request",a->cache_path);snprintf(temp,sizeof(temp),"%s.tmp",path);
        FILE *request=fopen(temp,"wb");if (!request) a->error=errno;
        else { int error=fwrite(a->requested,1,16,request)!=16 || fflush(request);if (fclose(request)) error=1;if (error || rename(temp,path)) { a->error=EIO;remove(temp); } }
    }
    if (ns_load(a->config_path,&a->work)) { a->error=errno;ns_defaults(&a->work); }
    memset(&a->printer_config,0,sizeof(a->printer_config));(void)cp_config_load(NULL,&a->printer_config);
    struct timespec now={0};clock_gettime(CLOCK_MONOTONIC,&now);(void)ns_view_load(a->cache_path,&a->found,(uint64_t)now.tv_sec*1000+(unsigned long)now.tv_nsec/1000000);
    if (!memchr(a->found.selected,0,16) || (a->found.selected[0] && !ns_name_valid(a->found.selected,15))) memset(&a->found,0,sizeof(a->found));
    for (unsigned list=0;list<2;list++) for (unsigned i=0;i<NS_PEERS;i++) { struct ns_peer *p=list ? &a->found.groups[i] : &a->found.peers[i];if (!memchr(p->name,0,16) || !memchr(p->comment,0,43) || !memchr(p->group,0,16) || (p->group[0] && !ns_name_valid(p->group,15)) || (p->name[0] && !ns_name_valid(p->name,15))) memset(p,0,sizeof(*p)); }
}
static void schedule(struct ns_ui *a,int save)
{
    if (a->job.started) return;a->operation=save;a->work=a->config;
    int e=du_job_start_ui(&a->job,background,a,a->ui);if (e) note(a,_("The sharing worker could not start."));
    else { for (unsigned i=0;i<a->ui->count;i++) a->ui->widgets[i].disabled=1;note(a,save ? _("Saving sharing settings...") : _("Reading network resources...")); }
}
static void label_edit(struct ns_ui *a,int id,int x,int y,int w,const char *caption,const char *value)
{ add(a,DU_LABEL,id+100,x,y,w,18,caption);add(a,DU_EDIT,id,x,y+19,w,24,value); }
static void passwords_paint(struct du_ui *u,void *v)
{
    struct ns_ui *a=v;if (a->page!=1 || !a->editing) return;
    for (unsigned i=0;i<2;i++) {
        struct du_widget *w=du_get(u,i ? S_FULL_PASS : S_READ_PASS);if (!w) continue;
        du_fill(&u->canvas,w->box,DU_WINDOW);du_edge(&u->canvas,w->box,DU_SUNKEN);
        char stars[15];size_t n=strlen(i ? a->full_password : a->read_password);memset(stars,'*',n);stars[n]=0;du_text(&u->canvas,w->box.x+5,w->box.y+5,stars,DU_INK);
        if (u->focus>=0 && &u->widgets[u->focus]==w) du_vline(&u->canvas,w->box.x+6+(int)n*8,w->box.y+4,15,DU_INK);
    }
}
static void editor(struct ns_ui *a)
{
    struct ns_share *s=&a->config.shares[a->selected];
    label_edit(a,S_NAME,20,58,180,_("Share name:"),s->name);
    label_edit(a,S_REMARK,220,58,398,_("Comment:"),s->comment);
    label_edit(a,S_PATH,20,112,598,_("Folder:"),s->path);
    add(a,DU_LABEL,5200,20,168,100,18,_("Resource type:"));
    a->types[0]=(struct du_item){.text={_("Disk folder")}};a->types[1]=(struct du_item){.text={_("Printer")}};
    struct du_widget *w=add(a,DU_COMBO,S_TYPE,130,164,200,25,"");du_combo_set(w,a->types,2,s->type);
    for (unsigned i=0;i<8;i++) {
        if (a->printer_config.printers[i].present) snprintf(a->printer_names[i],64,"%s",a->printer_config.printers[i].name);
        else snprintf(a->printer_names[i],64,_("Printer %u (not installed)"),i+1);
        a->printers[i]=(struct du_item){.text={a->printer_names[i]}};
    }
    w=add(a,DU_COMBO,S_PRINTER,350,164,268,25,"");du_combo_set(w,a->printers,8,s->printer);w->disabled=s->type!=NS_PRINTER;
    du_get(a->ui,S_PATH)->disabled=s->type==NS_PRINTER;
    add(a,DU_LABEL,5201,20,210,120,18,_("Access type:"));
    const char *const modes[]={_("Read-only"),_("Full access"),_("Depends on password")};for (unsigned i=0;i<3;i++) a->modes[i]=(struct du_item){.text={modes[i]}};
    w=add(a,DU_COMBO,S_ACCESS,150,206,300,25,"");du_combo_set(w,a->modes,3,s->access);
    add(a,DU_LABEL,5202,20,250,280,18,_("Read-only password:"));add(a,DU_CANVAS,S_READ_PASS,20,272,280,25,"");
    add(a,DU_LABEL,5203,330,250,280,18,_("Full-access password:"));add(a,DU_CANVAS,S_FULL_PASS,330,272,288,25,"");
    add(a,DU_LABEL,5204,20,306,598,18,_("Up to 14 characters. Leave blank to keep a saved password."));
    add(a,DU_LABEL,5208,20,326,598,18,_("A share name ending in $ is hidden when browsing."));
    add(a,DU_CHECKBOX,S_CLEAR,20,346,380,22,_("Remove saved passwords"));
    add(a,DU_BUTTON,S_BACK,20,382,112,26,_("Cancel"));add(a,DU_BUTTON,S_SAVE,488,382,130,26,_("&Apply Sharing"));
    add(a,DU_LABEL,5205,20,414,598,18,s->read_set || s->full_set ? _("This share has saved passwords.") : _("This share has no saved password."));
}
static void build(struct ns_ui *a)
{
    struct du_ui *u=a->ui;u->count=0;u->focus=-1;
    const char *const tabs[]={_("Identification and Services"),_("Sharing"),_("Network Neighborhood")};for (unsigned i=0;i<3;i++) a->tabs[i]=(struct du_item){.text={tabs[i]}};
    struct du_widget *w=add(a,DU_TABS,S_TABS,12,12,616,28,"");w->items=a->tabs;w->count=3;w->active=a->page;
    if (a->page==0) {
        label_edit(a,S_COMPUTER,20,62,280,_("Computer name:"),a->config.computer);
        label_edit(a,S_GROUP,330,62,288,_("Workgroup:"),a->config.workgroup);
        label_edit(a,S_COMMENT,20,120,598,_("Computer description:"),a->config.comment);
        w=add(a,DU_CHECKBOX,S_FILES,20,190,598,24,_("I want to be able to give others access to my files."));w->value=a->config.files;
        w=add(a,DU_CHECKBOX,S_PRINTERS,20,228,598,24,_("I want to be able to allow others to print to my printers."));w->value=a->config.printers;
        w=add(a,DU_CHECKBOX,S_BROWSE,20,266,598,24,_("Announce this computer in the workgroup."));w->value=a->config.browse;
        add(a,DU_LABEL,5206,20,310,598,18,_("Choose the folders and printers to share on the Sharing tab."));
        add(a,DU_LABEL,5208,20,330,598,18,_("Sharing uses the passwords and access type of each resource."));
        char wins1[16]="",wins2[16]="";
        if (a->config.wins[0]) format_ip(a->config.wins[0],wins1);
        if (a->config.wins[1]) format_ip(a->config.wins[1],wins2);
        label_edit(a,S_WINS1,20,350,220,_("Primary WINS server:"),wins1);
        label_edit(a,S_WINS2,260,350,220,_("Secondary WINS server:"),wins2);
        add(a,DU_BUTTON,S_APPLY,488,382,130,26,_("&Apply"));
    } else if (a->page==1 && a->editing) editor(a);
    else if (a->page==1) {
        unsigned n=0;
        for (unsigned i=0;i<NS_SHARES;i++) if (a->config.shares[i].present) {
            struct ns_share *s=&a->config.shares[i];a->ids[n]=i;a->shares[n++]=(struct du_item){.text={s->name,s->type ? _("Printer") : s->path,s->access==NS_READ ? _("Read-only") : s->access==NS_FULL ? _("Full") : _("Password")}};
        }
        w=add(a,DU_LISTVIEW,S_LIST,20,58,598,286,"");w->items=a->shares;w->count=n;w->view=DU_DETAILS;w->column_count=3;w->columns[0]=(struct du_column){_("Share"),120,0};w->columns[1]=(struct du_column){_("Resource"),330,0};w->columns[2]=(struct du_column){_("Access"),120,0};
        add(a,DU_BUTTON,S_NEW,20,366,150,26,C_("dialog:netshare sharing", "&New Share..."));add(a,DU_BUTTON,S_SAVE,186,366,150,26,C_("dialog:netshare sharing", "&Properties..."))->disabled=!n;
        add(a,DU_BUTTON,S_REMOVE,352,366,150,26,C_("dialog:netshare sharing", "&Stop Sharing"))->disabled=!n;
    } else {
        const struct ns_peer *list=a->entire ? a->browser.groups : a->browser.peers;
        unsigned n=0;for (unsigned i=0;i<NS_PEERS;i++) if (list[i].name[0] && (a->entire || ns_equal(list[i].group[0] ? list[i].group : a->config.workgroup,a->browser.selected[0] ? a->browser.selected : a->config.workgroup))) { a->peer_ids[n]=i;a->peers[n++]=(struct du_item){.text={list[i].name,a->entire ? _("Network workgroup") : list[i].comment}}; }
        w=add(a,DU_LISTVIEW,S_PEERS,20,58,598,286,"");w->items=a->peers;w->count=n;w->view=DU_DETAILS;w->column_count=2;w->columns[0]=(struct du_column){a->entire ? _("Workgroup") : _("Computer"),190,0};w->columns[1]=(struct du_column){_("Description"),380,0};
        du_set_text(w,_("No computers have announced themselves in this workgroup."));
        add(a,DU_BUTTON,S_OPEN,20,366,150,26,a->entire ? _("&Open Workgroup") : _("&Open Computer"))->disabled=!n;
        add(a,DU_BUTTON,S_REFRESH,186,366,150,26,_("&Refresh"));
        add(a,DU_BUTTON,S_ENTIRE,352,366,166,26,a->entire ? _("&Back to Workgroup") : _("&Entire Network"));
        add(a,DU_LABEL,5207,20,410,598,22,a->entire ? _("Open a workgroup to view its computers.") : _("Computers appear after browsing and resource announcements."));
    }
    add(a,DU_LABEL,S_STATUS,20,450,598,36,a->error ? ciuki_strerror(a->error) : _("Sharing settings are current."));u->dirty=1;
    if (a->job.started) for (unsigned i=0;i<u->count;i++) u->widgets[i].disabled=1;
}
static int copy_edit(struct ns_ui *a,int id,char *out,size_t cap)
{ struct du_widget *w=du_get(a->ui,id);if (!w || strlen(w->text)>=cap) return -1;strcpy(out,w->text);return 0; }
void ns_ui_event(struct du_ui *u,const struct du_event *e,void *v)
{
    struct ns_ui *a=v;if (a->job.started) return;
    if (e->type==DU_EV_SELECT && e->id==S_TYPE && a->editing) {
        du_get(u,S_PRINTER)->disabled=e->index!=NS_PRINTER;du_get(u,S_PATH)->disabled=e->index==NS_PRINTER;u->dirty=1;return;
    }
    if (e->type==DU_EV_SELECT && e->id==S_TABS && e->index>=0 && e->index<3) { a->page=(unsigned)e->index;memset(a->read_password,0,15);memset(a->full_password,0,15);build(a);return; }
    if (e->type==DU_EV_KEY && (e->id==S_READ_PASS || e->id==S_FULL_PASS)) {
        char *p=e->id==S_READ_PASS ? a->read_password : a->full_password;size_t n=strlen(p);
        if (e->key==DU_KEY_BACKSPACE && n) p[n-1]=0;
        else if (!(e->modifiers&(DU_ALT|DU_CTRL)) && e->ch>=32 && e->ch<127 && n<14) { p[n]=(char)e->ch;p[n+1]=0; }
        u->dirty=1;return;
    }
    if (e->type!=DU_EV_ACTIVATE && e->type!=DU_EV_OPEN) return;
    if (e->id==S_REFRESH) { schedule(a,0);return; }
    if (e->id==S_ENTIRE) { a->entire=!a->entire;build(a);return; }
    if (e->id==S_BACK) { a->editing=0;memset(a->read_password,0,15);memset(a->full_password,0,15);build(a);return; }
    if (e->id==S_OPEN || e->id==S_PEERS) {
        struct du_widget *w=du_get(u,S_PEERS);if (!w || w->active>=w->count) return;
        if (a->entire) { strcpy(a->requested,a->browser.groups[a->peer_ids[w->active]].name);a->entire=0;schedule(a,2);return; }
        char unc[40];snprintf(unc,sizeof(unc),"\\\\%s",a->browser.peers[a->peer_ids[w->active]].name);
        if (a->open && a->open(a->host,unc)) note(a,_("The network computer could not be opened."));return;
    }
    if (e->id==S_NEW) {
        unsigned i=0;while (i<NS_SHARES && a->config.shares[i].present) i++;
        if (i==NS_SHARES) { note(a,_("All share slots are in use."));return; }
        a->selected=i;memset(&a->config.shares[i],0,sizeof(a->config.shares[i]));strcpy(a->config.shares[i].path,"/Documents");a->editing=1;build(a);return;
    }
    if ((e->id==S_SAVE || e->id==S_LIST || e->id==S_REMOVE) && !a->editing) {
        struct du_widget *w=du_get(u,S_LIST);if (!w || w->active>=w->count) return;a->selected=a->ids[w->active];
        if (e->id==S_REMOVE) { memset(&a->config.shares[a->selected],0,sizeof(struct ns_share));schedule(a,1); }
        else { a->editing=1;build(a); }return;
    }
    if (e->id==S_APPLY) {
        uint32_t wins[2]={0};
        for (unsigned i=0;i<2;i++) { struct du_widget *w=du_get(u,i ? S_WINS2 : S_WINS1);
            if (w && w->text[0] && parse_ip(w->text,&wins[i])) { note(a,_("Enter a unicast IPv4 WINS address or leave it blank."));return; }
        }
        memcpy(a->config.wins,wins,sizeof(wins));
        if (copy_edit(a,S_COMPUTER,a->config.computer,16) || copy_edit(a,S_GROUP,a->config.workgroup,16) || copy_edit(a,S_COMMENT,a->config.comment,43)) { note(a,_("The computer name or description is too long."));return; }
        a->config.files=(uint8_t)!!du_get(u,S_FILES)->value;a->config.printers=(uint8_t)!!du_get(u,S_PRINTERS)->value;a->config.browse=(uint8_t)!!du_get(u,S_BROWSE)->value;
    } else if (e->id==S_SAVE && a->editing) {
        struct ns_share saved=a->config.shares[a->selected],*s=&a->config.shares[a->selected];
        if (copy_edit(a,S_NAME,s->name,13) || copy_edit(a,S_PATH,s->path,NS_PATH) || copy_edit(a,S_REMARK,s->comment,43)) { *s=saved;note(a,_("The share name, path or comment is too long."));return; }
        s->present=1;s->type=(uint8_t)du_get(u,S_TYPE)->value;s->access=(uint8_t)du_get(u,S_ACCESS)->value;s->printer=(uint8_t)du_get(u,S_PRINTER)->value;
        if (s->type==NS_PRINTER && (s->printer>=8 || !a->printer_config.printers[s->printer].present)) { *s=saved;note(a,_("Install or choose a local printer before sharing it."));return; }
        if (du_get(u,S_CLEAR)->value) { s->read_set=s->full_set=0;memset(s->read_hash,0,16);memset(s->full_hash,0,16); }
        if (a->read_password[0]) { ns_lm_hash(a->read_password,s->read_hash);s->read_set=1; }
        if (a->full_password[0]) { ns_lm_hash(a->full_password,s->full_hash);s->full_set=1; }
        memset(a->read_password,0,15);memset(a->full_password,0,15);
        if (!ns_config_valid(&a->config)) { *s=saved;note(a,_("Enter a unique share name, an absolute folder and passwords for password-dependent access."));return; }
        a->editing=0;
    } else return;
    if (!ns_config_valid(&a->config)) { note(a,_("Enter computer and workgroup names of 1 to 15 characters without spaces or punctuation."));return; }
    schedule(a,1);
}
void ns_ui_idle(void *v)
{
    struct ns_ui *a=v;struct timespec t={0};clock_gettime(CLOCK_MONOTONIC,&t);uint64_t now=(uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000;
    if (!a->job.started && a->loaded && a->page==2 && now>=a->refresh_at) { a->refresh_at=now+2000;schedule(a,0);return; }
    if (!du_job_ready(&a->job)) return;a->refresh_at=now+2000;du_job_finish(&a->job);a->config=a->work;a->browser=a->found;a->loaded=1;
    if (a->initial[0]) {
        unsigned slot=NS_SHARES;
        for (unsigned i=0;i<NS_SHARES;i++) if (a->config.shares[i].present && !strcmp(a->config.shares[i].path,a->initial)) { slot=i;break; }
        if (slot==NS_SHARES) for (unsigned i=0;i<NS_SHARES;i++) if (!a->config.shares[i].present) { slot=i;break; }
        if (slot<NS_SHARES) { a->selected=slot;a->page=1;a->editing=1;strcpy(a->config.shares[slot].path,a->initial); }a->initial[0]=0;
    }
    build(a);
}
void ns_ui_setup(struct ns_ui *a,struct du_ui *u,const char *config,const char *cache)
{ a->ui=u;a->config_path=config;a->cache_path=cache;ns_defaults(&a->config);u->event=ns_ui_event;u->paint=passwords_paint;u->user=a;build(a);schedule(a,0); }
void ns_ui_destroy(struct ns_ui *a)
{ if (a->job.started) du_job_finish(&a->job);memset(a->read_password,0,15);memset(a->full_password,0,15); }
