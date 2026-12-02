/* SPDX-License-Identifier: MIT
 * CiukiOS Update window (fx-bc-ux1, SY-14): the installation's status, the
 * update packages found in the update folders, on removable disks or chosen
 * with Browse, Install (live when safe, otherwise restart consent), Confirm, Cancel and Restore
 * previous version, as Windows 98's Windows Update product list and Restore
 * page (Resource Kit wrkc27_2.htm). */
#include "update_centre.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <pthread.h>

static void set_text(struct upd_app *a, int id, const char *text)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(a->ui, w->box); }
}
static void set_disabled(struct upd_app *a, int id, int disabled)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && w->disabled != !!disabled) { w->disabled = (uint8_t)!!disabled; du_invalidate(a->ui, w->box); }
}
static int call(struct upd_app *a, uint32_t action, const char *path)
{
    struct ciuki_update_job j; memset(&j, 0, sizeof(j));
    j.version = CIUKI_UPDATE_VERSION; j.size = sizeof(j); j.action = action;
    if (path) snprintf(j.path, sizeof(j.path), "%s", path);
    int r = a->host && a->host->call ? a->host->call(a->host->ctx, &j) : -ENOSYS;
    if (!r || action == CIUKI_UPDATE_STATUS) { a->status = j; }
    return r;
}
static void info(struct upd_app *a, int id, const char *text, int icon)
{
    du_message(a->ui, id, _("CiukiOS Update"), text, icon, NULL, 0, 0, 0);
}
static void ask(struct upd_app *a, int id, const char *text)
{
    static const char *buttons[2]; buttons[0] = _("&Yes"); buttons[1] = _("&No");
    du_message(a->ui, id, _("CiukiOS Update"), text, DU_DLG_ICON_QUESTION, buttons, 2, 0, 1);
}
static const char *phase_name(uint32_t phase)
{
    switch(phase) {
    case CIUKI_UPDATE_PHASE_VERIFY:return _("Verifying package");
    case CIUKI_UPDATE_PHASE_COPY:return _("Copying files");
    case CIUKI_UPDATE_PHASE_FINALIZE:return _("Finalizing installation");
    case CIUKI_UPDATE_PHASE_PENDING:return _("Restart required");
    case CIUKI_UPDATE_PHASE_DONE:return _("Installed. No restart is needed.");
    case CIUKI_UPDATE_PHASE_FAILED:return _("Installation refused or failed");
    default:return _("Ready");
    }
}
static void component_text(const char *source,char out[256])
{
    static const char *const labels[]={N_("Core system"),N_("Applications and libraries"),
        N_("Help and documentation"),N_("Fonts and sound"),N_("Icons and artwork"),N_("Version records"),
        N_("Web browser"),N_("Hardware information"),N_("DOS programs")};
    out[0]=0;
    while(*source) {
        while(*source==' ' || *source==';')source++;
        if(!*source)break;
        const char *end=strchr(source,';');size_t n=end ? (size_t)(end-source) : strlen(source);
        const char *translated=NULL;
        for(unsigned i=0;i<sizeof(labels)/sizeof(*labels);i++)if(strlen(labels[i])==n && !strncmp(source,labels[i],n))translated=_(labels[i]);
        char item[192];if(!translated){snprintf(item,sizeof(item),"%.*s",(int)n,source);translated=item;}
        size_t at=strlen(out);snprintf(out+at,256-at,"%s%s",at ? "; " : "",translated);
        source+=n;
    }
}
static void show(struct upd_app *a)
{
    char activity[768],components[256];
    component_text(a->status.components,components);
    char headline[160];
    upd_activity_text(a->status.phase,phase_name(a->status.phase),a->status.title[0] ? a->status.title : _("CiukiOS Update"),
                      a->status.pending_version,headline,sizeof(headline));
    snprintf(activity,sizeof(activity),"%s\n%.255s%s%.255s",headline,components,
             a->status.in_use[0] ? _("\nSave your work and close: ") : "",a->status.in_use);
    if(a->status.phase==CIUKI_UPDATE_PHASE_FAILED) {
        size_t at=strlen(activity);
        snprintf(activity+at,sizeof(activity)-at,"\n%s",upd_error_text(a->status.error));
    }
    set_text(a,UPD_ACTIVITY,activity);
    struct du_widget *progress=du_get(a->ui,UPD_PROGRESS);
    /* upd13b: the bar moves only while a package is verified, copied or finalized; a job finished before this window
     * opened (the state after a restart) leaves it empty (upd13 self-test: a full bar with nothing in progress). */
    uint32_t ph=a->status.phase;
    int running=ph==CIUKI_UPDATE_PHASE_VERIFY || ph==CIUKI_UPDATE_PHASE_COPY || ph==CIUKI_UPDATE_PHASE_FINALIZE;
    int level=running ? (int)a->status.progress : ph==CIUKI_UPDATE_PHASE_DONE && a->installed_here ? 100 : 0;
    if(level<0)level=0; if(level>100)level=100;
    if(progress && progress->value!=level) { progress->value=level; du_invalidate_widget(a->ui,UPD_PROGRESS); }
    upd_status_text(&a->status, a->status_text, sizeof(a->status_text));
    if (a->status_error) snprintf(a->status_text, sizeof(a->status_text), "%s", upd_error_text(a->status_error));
    set_text(a, UPD_STATUS, a->status_text);
    /* fx-deskurgent: the list holds only the packages that can be installed. */
    unsigned rows = 0; int value = -1;
    for (unsigned i = 0; i < a->count; i++) {
        const struct upd_package *p = &a->packages[i];
        if (!upd_listed(p->state)) continue;
        const char *name = strrchr(p->path, '/');
        snprintf(a->labels[rows], sizeof(a->labels[rows]), "%.47s", p->version[0] ? p->version : (name ? name + 1 : p->path));
        a->items[rows] = (struct du_item){ .text = { a->labels[rows], upd_state_text(p->state), name ? name + 1 : p->path },
                                           .selected = (int)i == a->selected };
        if ((int)i == a->selected) value = (int)rows;
        a->visible[rows++] = (int)i;
    }
    a->visible_count = rows;
    struct du_widget *list = du_get(a->ui, UPD_LIST);
    list->items = a->items; list->count = (int)rows; list->value = value; du_invalidate(a->ui, list->box);
    const struct upd_package *p = a->selected >= 0 && (unsigned)a->selected < a->count ? &a->packages[a->selected] : NULL;
    if (!p) snprintf(a->details, sizeof(a->details), "%s", rows ? _("Select an update to see its details.") :
                     _("No updates are available to install. Copy a CiukiOS update package (.cup) to the Updates folder of Documents, "
                       "insert the disk that holds it and click Check Removable Disks, or click Browse."));
    else if (!upd_listed(p->state)) upd_unlisted_text(p->state, p->path, a->details, sizeof(a->details));
    else snprintf(a->details, sizeof(a->details),
                  _("Version %s, built %s: %u files (%u from patches, %u removed), %llu KB to copy. Source: %.160s. "
                    "CiukiOS checks the signature and every file before installing it."),
                  p->version, p->created[0] ? p->created : "?", p->files, p->patches, p->removes,
                  (unsigned long long)((p->payload + 1023) / 1024), p->path);
    set_text(a, UPD_DETAILS, a->details);
    int pending = (a->status.flags & CIUKI_UPDATE_FLAG_PENDING) != 0;
    int busy=a->worker || (a->status.flags & CIUKI_UPDATE_FLAG_BUSY);
    set_disabled(a, UPD_INSTALL, !p || p->state != UPD_READY || pending || busy);
    set_disabled(a, UPD_RETRY, !pending || !a->status.in_use[0] || busy);
    set_disabled(a, UPD_CLOSE, busy);
    set_disabled(a, UPD_RESTART, !pending || busy);
    set_disabled(a, UPD_CANCEL_STAGED, !pending || busy);
    set_disabled(a, UPD_CONFIRM, !(a->status.state == CIUKI_UPDATE_STATE_ARMED && (a->status.flags & CIUKI_UPDATE_FLAG_HELD)) || busy);
    set_disabled(a, UPD_RESTORE, !(a->status.flags & CIUKI_UPDATE_FLAG_ROLLBACK_SET) || pending || busy);
}
static void classify_all(struct upd_app *a)
{
    for (unsigned i = 0; i < a->count; i++) upd_classify(&a->packages[i], &a->status);
}
void upd_refresh(struct upd_app *a, int removable)
{
    char keep[256] = "";
    if (a->selected >= 0 && (unsigned)a->selected < a->count) snprintf(keep, sizeof(keep), "%s", a->packages[a->selected].path);
    a->status_error = call(a, CIUKI_UPDATE_STATUS, NULL);
    /* Browse-chosen packages stay listed while their file exists; the
     * folders are scanned again (upd_scan skips listed paths). */
    unsigned kept = 0;
    for (unsigned i = 0; i < a->count; i++) {
        struct upd_package p;
        if (upd_read(a->packages[i].path, &p) == -ENOENT) continue;
        a->packages[kept++] = p;
    }
    a->count = kept;
    a->count = upd_scan(UPD_FOLDER, a->packages, a->count, UPD_PACKAGES);
    if (removable && a->host && a->host->removable) {
        char roots[26][32]; unsigned n = a->host->removable(a->host->ctx, roots, 26);
        for (unsigned i = 0; i < n && i < 26; i++) {
            a->count = upd_scan(roots[i], a->packages, a->count, UPD_PACKAGES);
            char sub[48]; snprintf(sub, sizeof(sub), "%s/Updates", roots[i]);
            a->count = upd_scan(sub, a->packages, a->count, UPD_PACKAGES);
        }
    }
    classify_all(a);
    /* fx-deskurgent: applied, emptied and foreign packages found by a scan are dropped (they are not
     * offered, and they would use the 32 slots); only the one the user selected stays. */
    unsigned live = 0;
    for (unsigned i = 0; i < a->count; i++)
        if (upd_listed(a->packages[i].state) || (keep[0] && !strcmp(a->packages[i].path, keep))) a->packages[live++] = a->packages[i];
    a->count = live;
    a->selected = -1;
    for (unsigned i = 0; i < a->count; i++) if (keep[0] && !strcmp(a->packages[i].path, keep)) a->selected = (int)i;
    /* Windows Update offers what applies: select the newest ready package. */
    if (a->selected < 0) for (unsigned i = 0; i < a->count; i++) if (a->packages[i].state == UPD_READY) a->selected = (int)i;
    show(a);
}
static void add_path(struct upd_app *a, const char *path)
{
    int at = -1;
    for (unsigned i = 0; i < a->count; i++) if (!strcmp(a->packages[i].path, path)) at = (int)i;
    if (at < 0) {
        if (a->count == UPD_PACKAGES) { info(a, UPD_D_INFO, _("The list is full. Remove packages you do not need from the Updates folder."), DU_DLG_ICON_WARNING); return; }
        at = (int)a->count++;
    }
    (void)upd_read(path, &a->packages[at]);
    upd_classify(&a->packages[at], &a->status);
    a->selected = at; show(a);
    /* A package chosen with Browse that cannot be installed is not listed: say why. */
    if (!upd_listed(a->packages[at].state)) info(a, UPD_D_INFO, a->details, DU_DLG_ICON_WARNING);
}
static void restart_prompt(struct upd_app *a)
{
    static const char *buttons[2]; buttons[0]=_("Restart now"); buttons[1]=_("Later");
    a->prompted_sequence=a->status.sequence;
    snprintf(a->prompted_target,sizeof(a->prompted_target),"%s",a->status.target);
    du_message(a->ui,UPD_D_RESTART,_("CiukiOS Update"),
               _("A restart is required to finish installing this update. Restart now, or choose Later to keep it pending until your next normal restart."),
               DU_DLG_ICON_QUESTION,buttons,2,0,1);
}
static void installed(struct upd_app *a,int error)
{
    classify_all(a); show(a);
    if(error)info(a,UPD_D_INFO,upd_error_text(error),DU_DLG_ICON_ERROR);
    else if(a->status.flags & CIUKI_UPDATE_FLAG_PENDING)restart_prompt(a);
    else info(a,UPD_D_INFO,_("The update was installed. No restart is needed."),DU_DLG_ICON_INFO);
}
int upd_install(struct upd_app *a)
{
    if(a->selected<0 || (unsigned)a->selected>=a->count || a->packages[a->selected].state!=UPD_READY)return -EINVAL;
    int r=call(a,CIUKI_UPDATE_STAGE,a->packages[a->selected].path);
    installed(a,r); return r;
}
struct upd_worker {
    pthread_t thread;
    const struct upd_host *host;
    struct ciuki_update_job job;
    int done,error;
};
static void *install_worker(void *arg)
{
    struct upd_worker *w=arg;
    w->error=w->host && w->host->call ? w->host->call(w->host->ctx,&w->job) : -ENOSYS;
    __atomic_store_n(&w->done,1,__ATOMIC_RELEASE);
    return NULL;
}
static void start_install(struct upd_app *a,uint32_t action)
{
    if(a->worker)return;
    struct upd_worker *w=calloc(1,sizeof(*w));
    if(!w) { info(a,UPD_D_INFO,upd_error_text(-ENOMEM),DU_DLG_ICON_ERROR); return; }
    w->host=a->host; w->job.version=CIUKI_UPDATE_VERSION; w->job.size=sizeof(w->job); w->job.action=action;
    if(action==CIUKI_UPDATE_STAGE && a->selected>=0)
        snprintf(w->job.path,sizeof(w->job.path),"%s",a->packages[a->selected].path);
    int e=pthread_create(&w->thread,NULL,install_worker,w);
    if(e) { free(w); info(a,UPD_D_INFO,upd_error_text(-e),DU_DLG_ICON_ERROR); return; }
    a->worker=w; a->installed_here=1; a->status.phase=CIUKI_UPDATE_PHASE_VERIFY; a->status.progress=0; show(a);
}
void upd_poll(struct upd_app *a)
{
    if(a->worker && __atomic_load_n(&a->worker->done,__ATOMIC_ACQUIRE)) {
        struct upd_worker *w=a->worker; pthread_join(w->thread,NULL); a->worker=NULL;
        int e=w->error; if(!e)a->status=w->job; free(w); installed(a,e); return;
    }
    struct ciuki_update_job previous=a->status;
    int e=call(a,CIUKI_UPDATE_STATUS,NULL);
    if(e) { a->status=previous; return; }
    if(memcmp(&previous,&a->status,sizeof(previous))) { classify_all(a); show(a); }
    if(!a->worker && (a->status.flags & CIUKI_UPDATE_FLAG_PENDING) && !a->ui->dialog.kind &&
       (a->prompted_sequence!=a->status.sequence || strcmp(a->prompted_target,a->status.target)))restart_prompt(a);
}
static void update_service(struct du_ui *u,void *ctx)
{ (void)u; struct upd_app *a=ctx; if(a->worker && __atomic_load_n(&a->worker->done,__ATOMIC_ACQUIRE))upd_poll(a); }
void upd_destroy(struct upd_app *a)
{
    if(a->worker) { pthread_join(a->worker->thread,NULL); free(a->worker); a->worker=NULL; }
}
/* fx-areafix-life2: a close request during an install, retry or restore
 * step used to be refused without a word. The step is a kernel update
 * transaction that is not interrupted (Windows 98 setup and update programs
 * ask the user to wait and finish their step first, Resource Kit ch. 4/5);
 * the user is told the window closes when it ends, and it does: after the
 * step's result or restart question has been answered (upd_close_due), so
 * a pending restart is never hidden. */
int upd_close_request(struct upd_app *a)
{
    if(!a->worker) return 1;
    if(!a->close_after && !a->ui->dialog.kind)
        info(a,UPD_D_INFO,_("CiukiOS Update is installing. It will close when the current step has finished."),DU_DLG_ICON_INFO);
    a->close_after=1;
    return 0;
}
int upd_close_due(const struct upd_app *a)
{
    return a->close_after && !a->worker && !a->ui->dialog.kind;
}
static void simple(struct upd_app *a, uint32_t action, const char *done)
{
    int r = call(a, action, NULL);
    (void)call(a, CIUKI_UPDATE_STATUS, NULL); classify_all(a); show(a);
    if (r) info(a, UPD_D_INFO, upd_error_text(r), DU_DLG_ICON_ERROR);
    else if (action == CIUKI_UPDATE_ROLLBACK) ask(a, UPD_D_RESTART, done);
    else info(a, UPD_D_INFO, done, DU_DLG_ICON_INFO);
}
static void restart(struct upd_app *a)
{
    int r = a->host && a->host->restart ? a->host->restart(a->host->ctx) : -ENOSYS;
    if (r) info(a, UPD_D_INFO, _("CiukiOS could not restart now. Restart from Start > Shut Down to install the update."), DU_DLG_ICON_WARNING);
}
void upd_restart_refused(struct upd_app *a, int result)
{
    info(a, UPD_D_INFO, result == -EBUSY ?
         _("CiukiOS cannot restart now because the desktop is busy. Try again in a moment, or restart from Start > Shut Down.") :
         _("CiukiOS could not restart now. Restart from Start > Shut Down to install the update."), DU_DLG_ICON_WARNING);
}
static void browse(struct upd_app *a)
{
    static struct du_file_filter filter[2];
    filter[0] = (struct du_file_filter){ _("CiukiOS update packages (*.cup)"), "*.cup" };
    filter[1] = (struct du_file_filter){ _("All files (*.*)"), "*.*" };
    struct du_file_options o = { .flags = DU_FILE_FILE_MUST_EXIST | DU_FILE_NO_NEW_FOLDER, .title = _("Browse"),
                                 .folder = UPD_FOLDER, .filters = filter, .filter_count = 2,
                                 .lister = a->host ? a->host->lister : NULL, .lister_ctx = a->host ? a->host->ctx : NULL,
                                 .list_each = a->host ? a->host->list_each : NULL };
    if (du_file_open(a->ui, UPD_D_BROWSE, &o)) { o.folder = "/"; (void)du_file_open(a->ui, UPD_D_BROWSE, &o); }
}
void upd_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct upd_app *a = user; (void)u;
    if(e->type==DU_EV_TICK) { upd_poll(a); return; }
    if ((e->type == DU_EV_SELECT || e->type == DU_EV_OPEN) && e->id == UPD_LIST) {
        a->selected = e->index >= 0 && (unsigned)e->index < a->visible_count ? a->visible[e->index] : -1; show(a);
        if (e->type == DU_EV_OPEN && a->selected >= 0 && a->packages[a->selected].state == UPD_READY && !du_get(u, UPD_INSTALL)->disabled)
            upd_event(u, &(struct du_event){ .type = DU_EV_ACTIVATE, .id = UPD_INSTALL }, a);
        return;
    }
    if (e->type == DU_EV_DIALOG) {
        if (e->id == UPD_D_BROWSE && !e->index && e->text && e->text[0]) add_path(a, e->text);
        else if (e->id == UPD_D_INSTALL && !e->index) start_install(a,CIUKI_UPDATE_STAGE);
        else if (e->id == UPD_D_RESTORE && !e->index)
            simple(a, CIUKI_UPDATE_ROLLBACK, _("The previous version of CiukiOS is restored while restarting. Restart now?"));
        else if (e->id == UPD_D_RESTART && !e->index) restart(a);
        return;
    }
    if (e->type != DU_EV_ACTIVATE) return;
    switch (e->id) {
    case UPD_INSTALL: {
        if (a->selected < 0) break;
        char text[240];
        snprintf(text, sizeof(text), _("Install CiukiOS version %.40s? CiukiOS checks the files and installs them now when possible. You will be asked if a restart is required."),
                 a->packages[a->selected].version);
        ask(a, UPD_D_INSTALL, text); break;
    }
    case UPD_BROWSE: browse(a); break;
    case UPD_SCAN: upd_refresh(a, 1); break;
    case UPD_RESTART: restart(a); break;
    case UPD_CONFIRM: simple(a, CIUKI_UPDATE_CONFIRM, _("The new version is confirmed. The previous version stays available from the Startup menu.")); break;
    case UPD_CANCEL_STAGED: simple(a, CIUKI_UPDATE_CANCEL, _("The update was cancelled. Nothing changes at the next restart.")); break;
    case UPD_RESTORE: ask(a, UPD_D_RESTORE, _("Restore the previous version of CiukiOS? The files of the last update are replaced by the saved ones.")); break;
    case UPD_RETRY: start_install(a,CIUKI_UPDATE_RETRY); break;
    case UPD_CLOSE: if(!a->worker)a->closing = 1; break;
    default: break;
    }
}
void upd_paint(struct du_ui *u, void *user)
{
    (void)user;
    static const int ids[3] = { UPD_STATUS, UPD_DETAILS, UPD_ACTIVITY };
    for (unsigned i = 0; i < 3; i++) {
        struct du_widget *w = du_get(u, ids[i]);
        if (!w || w->hidden) continue;
        du_fill(&u->canvas, w->box, DU_FACE); du_text_wrap(&u->canvas, w->box, w->text, DU_INK);
    }
}
/* Buttons in a row, widened to their translated labels. */
static int button(struct du_ui *u, int id, int x, int y, int w, const char *text)
{
    int need = du_label_width(text) + 16; if (need > w) w = need;
    du_add(u, DU_BUTTON, id, (struct du_rect){ x, y, w, 26 }, text);
    return x + w + 8;
}
void upd_attach(struct upd_app *a, struct du_ui *u, const struct upd_host *host)
{
    memset(a, 0, sizeof(*a)); a->ui = u; a->host = host; a->selected = -1;
    du_add(u, DU_LABEL, UPD_HEADING, (struct du_rect){ 16, 10, 588, 20 }, _("CiukiOS Update keeps this computer up to date with signed CiukiOS packages."));
    du_add(u, DU_CANVAS, UPD_STATUS, (struct du_rect){ 16, 34, 588, 54 }, "")->no_tabstop=1;
    du_add(u, DU_LABEL, UPD_LIST_LABEL, (struct du_rect){ 16, 216, 588, 18 }, _("&Available updates:"));
    struct du_widget *list = du_add(u, DU_LISTVIEW, UPD_LIST, (struct du_rect){ 16, 238, 588, 110 }, "");
    list->view = DU_DETAILS; list->inactive_selection = 1; list->column_count = 3;
    list->columns[0] = (struct du_column){ _("Version"), 170, 0 };
    list->columns[1] = (struct du_column){ _("Status"), 190, 0 };
    list->columns[2] = (struct du_column){ _("Package"), 140, 0 };
    du_add(u, DU_CANVAS, UPD_DETAILS, (struct du_rect){ 16, 354, 588, 64 }, "")->no_tabstop=1;
    du_add(u,DU_CANVAS,UPD_ACTIVITY,(struct du_rect){16,98,588,90},"")->no_tabstop=1;
    struct du_widget *progress=du_add(u,DU_PROGRESS,UPD_PROGRESS,(struct du_rect){16,192,588,16},"");
    progress->total=100;
    int x = button(u, UPD_INSTALL, 16, 426, 100, _("&Install..."));
    x = button(u, UPD_BROWSE, x, 426, 100, _("&Browse..."));
    (void)button(u, UPD_SCAN, x, 426, 170, _("Check Removable &Disks"));
    x = button(u, UPD_RESTART, 16, 462, 100, _("Restart &Now"));
    x = button(u, UPD_CONFIRM, x, 462, 100, _("Con&firm"));
    x = button(u, UPD_CANCEL_STAGED, x, 462, 110, _("&Cancel Update"));
    (void)button(u, UPD_RESTORE, 16, 498, 150, _("&Restore Previous Version"));
    (void)button(u,UPD_RETRY,300,498,140,_("&Retry after closing"));
    du_add(u, DU_BUTTON, UPD_CLOSE, (struct du_rect){ 524, 498, 80, 26 }, _("Close"));
    u->event = upd_event; u->user = a; u->paint = upd_paint; u->service=update_service;
    upd_refresh(a, 0);
    du_focus(u, UPD_LIST);
    du_timer_start(u,1,250000000ull,1);
}
