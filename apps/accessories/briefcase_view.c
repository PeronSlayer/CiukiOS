/* SPDX-License-Identifier: MIT */
#include "briefcase.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <poll.h>
#include <stdlib.h>
static void layout(struct du_ui *u,void *ctx)
{
    (void)ctx;
    du_get(u,BC_LIST)->box=(struct du_rect){2,24,u->canvas.width-4,u->canvas.height-46};
    du_get(u,BC_STATUS)->box=(struct du_rect){0,u->canvas.height-20,u->canvas.width,20};
}
static void error(struct bc_app *a,int e)
{
    if (!e) return;
    const char *s=e==-EAGAIN ? _("The files or Briefcase changed during the update. Refresh or open the Briefcase again before retrying.") :
                  e==-EBUSY ? _("This Briefcase is in use, or its lock owner cannot be verified. Retry after the other update finishes.") : ciuki_strerror(-e);
    du_message(a->ui,BC_D_INFO,_("Briefcase"),s,DU_DLG_ICON_ERROR,NULL,0,0,0);
}
static void refresh(struct bc_app *a)
{
    if (a->model.entries) (void)bc_refresh(&a->model);
    for (unsigned i=0;i<a->model.count;i++) {
        struct bc_entry *r=&a->model.entries[i];
        a->items[i]=(struct du_item){.text={r->name,bc_status_name(r->status),r->original}};
    }
    struct du_widget *w=du_get(a->ui,BC_LIST); w->items=a->items; w->count=a->model.count;
    if (w->active>=w->count) w->active=0;
    a->file[2].flags=a->model.entries ? 0 : DU_ITEM_DISABLED;
    a->file[3].flags=a->model.entries ? 0 : DU_ITEM_DISABLED;
    for (unsigned i=0;i<4;i++) a->edit[i].flags=a->model.count ? 0 : DU_ITEM_DISABLED;
    a->edit[4].flags=a->model.entries ? 0 : DU_ITEM_DISABLED;
    char text[DU_TEXT_MAX];
    if (a->model.entries) snprintf(text,sizeof(text),_("%u file(s) - %.*s"),a->model.count,DU_TEXT_MAX-40,a->model.folder);
    else snprintf(text,sizeof(text),_("File > New Briefcase or Open Briefcase to begin."));
    du_set_text(du_get(a->ui,BC_STATUS),text);
    du_invalidate(a->ui,(struct du_rect){0,0,a->ui->canvas.width,a->ui->canvas.height});
}
static int app_checkpoint(void *ctx)
{
    struct bc_app *a=ctx;
    if(a->cancel)return -ECANCELED;
    if(a->pump)a->pump(a->host);
    return a->cancel ? -ECANCELED : 0;
}
int bc_app_open(struct bc_app *a,const char *folder,int create)
{
    struct briefcase next={0}; int e=bc_open(&next,a->fs,folder,create);
    if (e) return e;
    bc_close(&a->model); a->model=next;
    a->model.checkpoint=app_checkpoint;a->model.checkpoint_ctx=a;
    a->model.reconcile=a->reconcile;a->model.reconcile_ctx=a->host;
    a->model.notify=a->notify;a->model.propagate=a->propagate;
    int busy=a->busy;a->busy=1;refresh(a);a->busy=busy;return 0;
}
static void update(struct bc_app *a,unsigned i)
{
    int e=bc_update(&a->model,i,BC_AUTOMATIC);
    if (e==-EEXIST && a->model.entries[i].status==BC_CONFLICT) {
        const char *buttons[]={C_("dialog:briefcase-conflict","Use &Original"),C_("dialog:briefcase-conflict","Use &Copy"),_("Cancel")};
        a->pending=i;
        char text[DU_TEXT_MAX]; snprintf(text,sizeof(text),_("Both copies of %.*s have changed.\nChoose the version to keep in both locations.\nCancel keeps both versions unchanged."),300,a->model.entries[i].name);
        du_message(a->ui,BC_D_CONFLICT,_("Resolve Conflict"),text,DU_DLG_ICON_WARNING,buttons,3,2,2);
    } else error(a,e);
    refresh(a);
}
/* Add, then report a failed INotifyReplica (the copy itself was added). */
static int add(struct bc_app *a,const char *path)
{
    int e=bc_add(&a->model,path);
    if (e) { error(a,e); return e; }
    if (a->model.notify_error && a->model.notify_error!=-ECANCELED) {
        char text[DU_TEXT_MAX];
        snprintf(text,sizeof(text),_("%.*s was added, but its application could not be told that it is now a Briefcase replica (%s)."),
                 200,fm_basename(path),ciuki_strerror(-a->model.notify_error));
        du_message(a->ui,BC_D_INFO,_("Briefcase"),text,DU_DLG_ICON_WARNING,NULL,0,0,0);
    }
    return 0;
}
int bc_attach(struct bc_app *a,struct du_ui *u,const struct fm_vfs *fs)
{
    a->ui=u; a->fs=fs; u->event=bc_event; u->user=a; u->layout=layout; a->dock_fd=-1;
    const struct du_menu_item file[]={
        {C_("menu:briefcase-file", "&New Briefcase..."),BC_NEW,0,0,0},{C_("menu:briefcase-file", "&Open Briefcase..."),BC_OPEN,0x18,DU_CTRL,0},
        {C_("menu:briefcase-file", "&Add File..."),BC_ADD,0,0,0},{C_("menu:briefcase-file", "Add &Folder..."),BC_ADD_FOLDER,0,0,0},{"",0,0,0,DU_ITEM_SEPARATOR},{C_("menu:briefcase-file", "E&xit"),BC_EXIT,0,0,0}};
    const struct du_menu_item edit[]={
        {C_("menu:briefcase-briefcase", "&Update Selection"),BC_UPDATE,0,0,0},{C_("menu:briefcase-briefcase", "Update &All"),BC_UPDATE_ALL,0,0,0},
        {C_("menu:briefcase-briefcase", "&Split from Original..."),BC_SPLIT,0,0,0},{C_("menu:briefcase-briefcase", "Find &Original"),BC_ORIGINAL,0,0,0},{C_("menu:briefcase-briefcase", "&Refresh"),BC_REFRESH,DU_KEY_F5,0,0}};
    memcpy(a->file,file,sizeof(file)); memcpy(a->edit,edit,sizeof(edit));
    a->help[0]=(struct du_menu_item){C_("menu:briefcase-help","&About Briefcase"),BC_ABOUT,0,0,0};
    a->menus[0]=(struct du_menu){C_("menu:briefcase-bar","&File"),a->file,6}; a->menus[1]=(struct du_menu){C_("menu:briefcase-bar","&Briefcase"),a->edit,5}; a->menus[2]=(struct du_menu){C_("menu:briefcase-bar","&Help"),a->help,1};
    u->menus=a->menus; u->menu_count=3;
    struct du_widget *w=du_add(u,DU_LISTVIEW,BC_LIST,(struct du_rect){0},"");
    if (!w || !du_add(u,DU_STATUS,BC_STATUS,(struct du_rect){0},"")) return -ENOMEM;
    w->view=DU_DETAILS; w->inactive_selection=1; w->column_count=3;
    w->columns[0]=(struct du_column){_("Name"),180,0}; w->columns[1]=(struct du_column){_("Status"),190,0}; w->columns[2]=(struct du_column){_("Original location"),450,0};
    layout(u,a); refresh(a); du_focus(u,BC_LIST); return 0;
}
void bc_detach(struct bc_app *a) { bc_close(&a->model); }
static void handle_event(struct du_ui *u,const struct du_event *ev,void *ctx)
{
    struct bc_app *a=ctx;
    unsigned i=du_get(u,BC_LIST)->active;
    if (ev->type==DU_EV_DIALOG) {
        if (ev->id==BC_D_FOLDER && !ev->index && ev->text && *ev->text) error(a,bc_app_open(a,ev->text,a->create));
        else if ((ev->id==BC_D_ADD || ev->id==BC_D_ADD_FOLDER) && !ev->index && ev->text && *ev->text) { add(a,ev->text); refresh(a); }
        else if (ev->id==BC_D_CONFLICT && ev->index>=0 && ev->index<2 && a->pending<a->model.count) {
            error(a,bc_update(&a->model,a->pending,ev->index ? BC_USE_COPY : BC_USE_ORIGINAL)); refresh(a);
        } else if (ev->id==BC_D_SPLIT && !ev->index && a->pending<a->model.count) { error(a,bc_split(&a->model,a->pending)); refresh(a); }
        return;
    }
    if (ev->type==DU_EV_DROPFILES && a->model.entries && !u->dialog.kind) {
        char p[FM_PATH]; for (unsigned n=0;n<BC_FILES && du_drop_file(n,p,sizeof(p))>0;n++) if (add(a,p)) break;
        refresh(a); return;
    }
    int id=ev->type==DU_EV_OPEN && ev->id==BC_LIST ? BC_UPDATE : ev->id;
    if (ev->type!=DU_EV_ACTIVATE && ev->type!=DU_EV_OPEN) return;
    if (id==BC_NEW || id==BC_OPEN) {
        a->create=id==BC_NEW;
        struct du_folder_options o={.title=a->create ? _("New Briefcase") : _("Open Briefcase"),
            .prompt=a->create ? _("Select a folder, or use Make New Folder to create a Briefcase.") : _("Select a Briefcase folder."),
            .initial=a->model.entries ? a->model.folder : "/",.lister=a->list,.lister_ctx=a->list_ctx,.list_each=a->list_each};
        error(a,du_folder_dialog(u,BC_D_FOLDER,&o));
    } else if (id==BC_EXIT) { if (a->quit) a->quit(a->host); }
    else if (id==BC_ABOUT) { if (du_about(u,_("Briefcase"),_("Track originals, update copies, resolve conflicts.\nCode: MIT; SHA-256: GPL-2.0-only."))) du_message(u,BC_D_INFO,_("About Briefcase"),_("CiukiOS Briefcase\nClassic computing, one woof at a time.\nTrack originals, update copies and resolve conflicts.\nNative relationship format. Code: MIT; SHA-256: GPL-2.0-only."),DU_DLG_ICON_INFO,NULL,0,0,0); }
    else if (!a->model.entries) return;
    else if (id==BC_ADD) {
        /* fx-bigfolders round 2: the folder's stream when the host has one (du_file_dialog takes a du_lister only) */
        struct du_file_options o={.flags=0,.title=_("Add File to Briefcase"),.folder="/",.name="",.lister=a->list,.lister_ctx=a->list_ctx,.list_each=a->list_each};
        error(a,du_file_open(u,BC_D_ADD,&o));
    }
    else if (id==BC_ADD_FOLDER) {
        struct du_folder_options o={.title=_("Add Folder to Briefcase"),.prompt=_("Choose the original folder to synchronize."),.initial="/",.lister=a->list,.lister_ctx=a->list_ctx,.list_each=a->list_each};
        error(a,du_folder_dialog(u,BC_D_ADD_FOLDER,&o));
    }
    else if (id==BC_REFRESH) refresh(a);
    else if (id==BC_UPDATE_ALL) {
        unsigned failed=0,updated=0;
        for (unsigned n=0;n<a->model.count;n++) { int e=bc_update(&a->model,n,BC_AUTOMATIC); if(e==-ECANCELED) { failed+=a->model.count-n;break; } if (e) failed++; else updated++; }
        refresh(a); char text[120]; snprintf(text,sizeof(text),_("%u file(s) updated or already current.\n%u file(s) need attention. Select a conflict to resolve it."),updated,failed);
        du_message(u,BC_D_INFO,_("Update All"),text,failed ? DU_DLG_ICON_WARNING : DU_DLG_ICON_INFO,NULL,0,0,0);
    } else if (i<a->model.count) {
        if (id==BC_UPDATE) update(a,i);
        else if (id==BC_ORIGINAL) du_message(u,BC_D_INFO,_("Original Location"),a->model.entries[i].original,DU_DLG_ICON_INFO,NULL,0,0,0);
        else if (id==BC_SPLIT) {
            const char *buttons[]={C_("dialog:briefcase-split","&Split"),_("Cancel")}; a->pending=i;
            du_message(u,BC_D_SPLIT,_("Split from Original"),_("Keep this copy as an independent file?\nNeither file will be deleted. Future updates will stop."),DU_DLG_ICON_QUESTION,buttons,2,1,1);
        }
    }
}
void bc_event(struct du_ui *u,const struct du_event *ev,void *ctx)
{
    struct bc_app *a=ctx;
    if(a->busy) {
        if((ev->type==DU_EV_ACTIVATE && ev->id==BC_EXIT) || (ev->type==DU_EV_KEY && ev->key==DU_KEY_ESC))a->cancel=1;
        return;
    }
    int key_wait=u->key_wait;u->key_wait=1;
    a->busy=1;a->cancel=0;handle_event(u,ev,ctx);a->busy=0;u->key_wait=key_wait;
}
/* WM_DEVICECHANGE: consume the observer's event at once, so the wait does
 * not spin while a dialog or an update defers the model work. */
static void dock_consume(struct bc_app *a)
{
    if (a->dock_fd<0) return;
    struct pollfd p={a->dock_fd,POLLIN,0};
    if (poll(&p,1,0)<=0) return;
    int e=p.revents&(POLLERR|POLLHUP|POLLNVAL) ? -EIO : a->dock_ack ? a->dock_ack(a->host,a->dock_fd) : 0;
    if (e) {
        /* A broken observer leaves the wait list; reconnect polling remains. */
        for (unsigned i=0;i<a->ui->wait_count && i<4;i++) if (a->ui->wait_fds[i]==a->dock_fd) a->ui->wait_fds[i]=-1;
        a->dock_fd=-1; return;
    }
    if (p.revents&POLLIN) a->dock_pending=1;
}
/* Shell change notification of an Add from another process (Files Send To,
 * a second Briefcase window): reload the catalogue and keep the selection. */
static int reload(struct bc_app *a)
{
    int changed=bc_catalog_changed(&a->model);
    if (changed!=1) return changed;
    char folder[FM_PATH],selected[FM_NAME]=""; strcpy(folder,a->model.folder);
    unsigned active=du_get(a->ui,BC_LIST)->active;
    if (active<a->model.count) strcpy(selected,a->model.entries[active].name);
    int e=bc_app_open(a,folder,0); if (e) return e;
    a->reloaded++;
    for (unsigned i=0;i<a->model.count;i++) if (!strcmp(a->model.entries[i].name,selected)) du_get(a->ui,BC_LIST)->active=i;
    return 0;
}
void bc_poll(struct bc_app *a)
{
    dock_consume(a);
    if (a->busy || !a->model.entries || a->ui->dialog.kind) return;
    struct timespec ts; if (clock_gettime(CLOCK_MONOTONIC,&ts)) return;
    uint64_t now=(uint64_t)ts.tv_sec*1000+(unsigned long)ts.tv_nsec/1000000;
    if (!a->dock_pending && now<a->poll_at) return;
    int docking=a->dock_pending; a->dock_pending=0;
    a->poll_at=now+2000;a->busy=1;a->cancel=0;
    int key_wait=a->ui->key_wait;a->ui->key_wait=1;
    /* Absent originals are remembered by name across a catalogue reload. */
    unsigned char absent[BC_FILES]={0};
    char (*missing)[FM_NAME]=a->model.count ? malloc(a->model.count*sizeof(*missing)) : NULL;
    unsigned gone=0;
    for (unsigned i=0;missing && i<a->model.count;i++)
        if (a->model.entries[i].status==BC_ORIGINAL_MISSING || a->model.entries[i].status==BC_UNAVAILABLE) strcpy(missing[gone++],a->model.entries[i].name);
    int e=a->model.count && !missing ? -ENOMEM : reload(a);
    if (e<0) { free(missing);a->busy=0;a->ui->key_wait=key_wait;error(a,e);return; }
    for (unsigned i=0;i<a->model.count;i++) for (unsigned k=0;k<gone;k++) if (!strcmp(missing[k],a->model.entries[i].name)) absent[i]=1;
    free(missing);
    if (bc_refresh(&a->model)) { a->busy=0;a->ui->key_wait=key_wait;return; }
    if (docking) a->docked++;
    /* RK-mobile: docking updates the files automatically. The event of an
     * undock refreshes every status (an undocked original is unavailable,
     * never a deletion); the event of a dock updates each replica whose
     * original has just arrived, in its changed direction. Conflicts, and
     * replicas whose originals stayed attached, wait for the user. */
    for (unsigned i=0;i<a->model.count;i++) if (absent[i]) {
        enum bc_status s=a->model.entries[i].status;
        if (s==BC_CURRENT || s==BC_FROM_ORIGINAL || s==BC_TO_ORIGINAL || s==BC_COPY_MISSING) {
            e=bc_update(&a->model,i,BC_AUTOMATIC); if (e) { error(a,e); break; }
            if (docking && s!=BC_CURRENT) a->dock_updates++;
        }
    }
    refresh(a);a->busy=0;a->ui->key_wait=key_wait;
}
