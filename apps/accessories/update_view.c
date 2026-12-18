/* SPDX-License-Identifier: MIT
 * CiukiOS Update window (fx-bc-ux1, SY-14): the installation's status, the
 * update packages found in the update folders, on removable disks or chosen
 * with Browse, Install (live when safe, otherwise restart consent), Confirm, Cancel and Restore
 * previous version, as Windows 98's Windows Update product list and Restore
 * page (Resource Kit wrkc27_2.htm).
 * fx-updatedist: Check Now, Download and Install from ciukios.com (the check
 * and the download run on the window's worker thread), the release notes
 * link, Install from File (the Browse flow), Update History and Automatic
 * Updates with Windows Me's three settings (KB 268331; administrators only,
 * as Windows XP, KB 306525).
 * Round 2: Download and Install always goes through the worker: the download
 * (OTA_OK at once when the cache holds the shown record's package complete),
 * then the installation of that record (host->install: drive C:'s free space,
 * then the kernel stages the download only if it is the record's package and
 * the accepted feed still offers it). No flag set at check time decides it. */
#include "update_centre.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <pthread.h>

/* The window's one worker thread: a staging (install, retry), a check or a download. */
enum { UPD_WORK_STAGE, UPD_WORK_CHECK, UPD_WORK_DOWNLOAD };
#define UPD_ONLINE_BOTTOM 122   /* the online text and its link end above the separator at y 124 */

struct upd_worker {
    pthread_t thread;
    const struct upd_host *host;
    int kind;
    struct ciuki_update_job job;
    int done,error;
    volatile int cancel;
    uint32_t held,total;
    enum ota_status status;
    int ready;
    struct update_config config;
    struct ota_local local;
    struct ota_check check;
    struct ciuki_update_cache cache;
    char reason[96];
    int cached;               /* round 2: a staging of the download of check.record (host->install) */
    uint64_t needed;          /* OTA_NO_SPACE: the free space needed on drive C: */
};
static int staging(const struct upd_app *a) { return a->worker && a->worker->kind==UPD_WORK_STAGE; }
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
/* fx-updatedist: the online part's text, the release notes link and the download's progress. */
static void online_text(struct upd_app *a)
{
    char *out=a->online_text; size_t cap=sizeof(a->online_text);
    switch(a->online) {
    case UPD_ONLINE_CHECKING: snprintf(out,cap,"%s",_("Looking for updates on ciukios.com...")); break;
    case UPD_ONLINE_DOWNLOADING: {
        char version[48],held[32],total[32]; size_t n=0;
        for(;a->check.record.version[n] && a->check.record.version[n]!='+' && n+1<sizeof(version);n++)version[n]=a->check.record.version[n];
        version[n]=0;
        upd_size_text(a->held,held,sizeof(held)); upd_size_text(a->total ? a->total : a->check.record.size,total,sizeof(total));
        snprintf(out,cap,_("Downloading CiukiOS %s: %s of %s."),version,held,total);
        break;
    }
    case UPD_ONLINE_RESULT: {
        int failed=a->download!=OTA_OK && a->check.status==OTA_FOUND && !a->ready;
        upd_check_text(&a->check,&a->local,failed ? UPD_FOUND_BRIEF : a->ready,out,cap);
        size_t at=strlen(out);
        if(failed && at<cap) snprintf(out+at,cap-at," %s",upd_ota_text(a->download));
        break;
    }
    default:
        snprintf(out,cap,"%s",!a->host || !a->host->check ? _("Updates from ciukios.com are not available in this session.") :
                 a->config.automatic==UPDATE_AUTO_OFF ? _("Automatic updating is turned off. Click Check Now to look for updates on ciukios.com.") :
                 _("Click Check Now to look for updates on ciukios.com."));
        break;
    }
    set_text(a,UPD_ONLINE,out);
    struct du_widget *notes=du_get(a->ui,UPD_NOTES),*text=du_get(a->ui,UPD_ONLINE);
    int shown=(a->online==UPD_ONLINE_RESULT || a->online==UPD_ONLINE_DOWNLOADING) && a->check.status==OTA_FOUND && a->notes_url[0];
    if(!notes || !text) return;
    /* The link follows the text's last line; the text takes the whole area above the separator without it. */
    int pitch=desk_font_line(desk_theme->font_ui)+1,lines=du_text_wrap(NULL,text->box,out,0);
    int link_y=text->box.y+lines*pitch+2; if(link_y>UPD_ONLINE_BOTTOM-20) link_y=UPD_ONLINE_BOTTOM-20;
    int height=shown ? link_y-text->box.y : UPD_ONLINE_BOTTOM-text->box.y;
    if(text->box.h!=height || notes->box.y!=link_y || notes->hidden!=!shown) {
        du_invalidate(a->ui,(struct du_rect){text->box.x-4,text->box.y,text->box.w+8,UPD_ONLINE_BOTTOM-text->box.y});
        text->box.h=height; notes->box.y=link_y; notes->hidden=(uint8_t)!shown;
        if(!shown && du_focused(a->ui)==UPD_NOTES) du_focus(a->ui,UPD_CHECK);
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
    /* fx-updatedist: the bar shows the download while it runs. */
    if(a->online==UPD_ONLINE_DOWNLOADING) {
        uint32_t total=a->total ? a->total : a->check.record.size;
        level=total ? (int)((uint64_t)a->held*100u/total) : 0;
    }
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
                       "insert the disk that holds it and click Check Removable Disks, or click Install from File."));
    else if (!upd_listed(p->state)) upd_unlisted_text(p->state, p->path, a->details, sizeof(a->details));
    else snprintf(a->details, sizeof(a->details),
                  _("Version %s, built %s: %u files (%u from patches, %u removed), %llu KB to copy. Source: %.160s. "
                    "CiukiOS checks the signature and every file before installing it."),
                  p->version, p->created[0] ? p->created : "?", p->files, p->patches, p->removes,
                  (unsigned long long)((p->payload + 1023) / 1024), p->path);
    set_text(a, UPD_DETAILS, a->details);
    int pending = (a->status.flags & CIUKI_UPDATE_FLAG_PENDING) != 0;
    int busy=a->worker || (a->status.flags & CIUKI_UPDATE_FLAG_BUSY);
    online_text(a);
    set_disabled(a, UPD_INSTALL, !p || p->state != UPD_READY || pending || busy);
    set_disabled(a, UPD_RETRY, !pending || !a->status.in_use[0] || busy);
    /* fx-updatedist: a check or a download is cancelled by Close; a staging is not interrupted. */
    set_disabled(a, UPD_CLOSE, staging(a) || (a->status.flags & CIUKI_UPDATE_FLAG_BUSY));
    set_disabled(a, UPD_CHECK, !a->host || !a->host->check || busy);
    set_disabled(a, UPD_DOWNLOAD, !a->host || !a->host->download || a->online!=UPD_ONLINE_RESULT || a->check.status!=OTA_FOUND || pending || busy);
    set_disabled(a, UPD_AUTO, !a->host || !a->host->config);
    /* round 8: History is disabled while its read runs and while this window installs (the installation holds the
     * update flag, so the read would only end with "cannot be read now"). */
    set_disabled(a, UPD_HISTORY, !a->host || !a->host->history || a->history_read || staging(a));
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
/* fx-updatedist round 7 (review r6 finding 1): the kernel answers EBUSY for an update waiting for confirmation
 * (STATUS ARMED) or a staged one (PENDING), and also while another update operation holds the update flag or a
 * program holds one of its files. The confirmation words are shown only when STATUS says ARMED or PENDING (read
 * again now); otherwise the "busy, try again later" words (OTA_BUSY). */
static const char *install_error_text(struct upd_app *a,int error)
{
    if(error!=-EBUSY) return upd_error_text(error);
    struct ciuki_update_job previous=a->status;
    if(call(a,CIUKI_UPDATE_STATUS,NULL)) a->status=previous;
    if(a->status.state==CIUKI_UPDATE_STATE_ARMED || (a->status.flags & CIUKI_UPDATE_FLAG_PENDING)) return upd_error_text(error);
    return upd_ota_text(OTA_BUSY);
}
static void installed(struct upd_app *a,int error)
{
    const char *refused=error ? install_error_text(a,error) : NULL;
    classify_all(a); show(a);
    if(error)info(a,UPD_D_INFO,refused,DU_DLG_ICON_ERROR);
    else if(a->status.flags & CIUKI_UPDATE_FLAG_PENDING)restart_prompt(a);
    else info(a,UPD_D_INFO,_("The update was installed. No restart is needed."),DU_DLG_ICON_INFO);
}
int upd_install(struct upd_app *a)
{
    if(a->selected<0 || (unsigned)a->selected>=a->count || a->packages[a->selected].state!=UPD_READY)return -EINVAL;
    int r=call(a,CIUKI_UPDATE_STAGE,a->packages[a->selected].path);
    installed(a,r); return r;
}
static void *install_worker(void *arg)
{
    struct upd_worker *w=arg;
    if(w->cached) {
        /* Round 2: the download of the record shown; the staging's result is read back as STATUS. */
        w->status=w->host->install(w->host->ctx,&w->config,&w->check.record,&w->cache,&w->needed);
        w->error=w->status==OTA_OK ? 0 : w->cache.error ? w->cache.error : -EIO;
        if(!w->error) {
            memset(&w->job,0,sizeof(w->job)); w->job.version=CIUKI_UPDATE_VERSION; w->job.size=sizeof(w->job); w->job.action=CIUKI_UPDATE_STATUS;
            w->error=w->host->call ? w->host->call(w->host->ctx,&w->job) : -ENOSYS;
        }
    } else w->error=w->host && w->host->call ? w->host->call(w->host->ctx,&w->job) : -ENOSYS;
    __atomic_store_n(&w->done,1,__ATOMIC_RELEASE);
    return NULL;
}
/* fx-updatedist: the check and the download, on the worker thread. */
static void download_progress(void *ctx,uint32_t held,uint32_t total)
{
    struct upd_worker *w=ctx;
    __atomic_store_n(&w->total,total,__ATOMIC_RELEASE); __atomic_store_n(&w->held,held,__ATOMIC_RELEASE);
}
static void *online_worker(void *arg)
{
    struct upd_worker *w=arg; const struct upd_host *h=w->host;
    if(w->kind==UPD_WORK_CHECK) {
        int e=h->local ? h->local(h->ctx,&w->local) : -ENOSYS;
        w->status=e ? OTA_SYSTEM : h->check(h->ctx,&w->cancel,&w->config,&w->local,&w->check);
        w->check.status=w->status;
        if(w->status==OTA_FOUND && h->cached) w->ready=h->cached(h->ctx,&w->config,&w->check.record,&w->cache)==1;
    } else {
        w->status=h->download(h->ctx,&w->cancel,download_progress,w,&w->config,&w->check.record,&w->cache,w->reason);
        w->ready=w->status==OTA_OK;
    }
    __atomic_store_n(&w->done,1,__ATOMIC_RELEASE);
    return NULL;
}
static int start_online(struct upd_app *a,int kind)
{
    if(a->worker) return -EBUSY;
    if(!a->host || (kind==UPD_WORK_CHECK ? !a->host->check : !a->host->download)) return -ENOSYS;
    struct upd_worker *w=calloc(1,sizeof(*w));
    if(!w) { info(a,UPD_D_INFO,upd_error_text(-ENOMEM),DU_DLG_ICON_ERROR); return -ENOMEM; }
    w->host=a->host; w->kind=kind; w->config=a->config;
    if(kind==UPD_WORK_DOWNLOAD) { w->check=a->check; w->local=a->local; }
    int e=pthread_create(&w->thread,NULL,online_worker,w);
    if(e) { free(w); info(a,UPD_D_INFO,upd_error_text(-e),DU_DLG_ICON_ERROR); return -e; }
    a->worker=w;
    if(kind==UPD_WORK_CHECK) { a->online=UPD_ONLINE_CHECKING; a->ready=0; a->download=OTA_OK; a->notes_url[0]=0; }
    else { a->online=UPD_ONLINE_DOWNLOADING; a->held=0; a->total=a->check.record.size; a->download=OTA_OK; }
    show(a);
    return 0;
}
int upd_check_now(struct upd_app *a)
{
    if(a->host && a->host->config) a->host->config(a->host->ctx,&a->config);
    return start_online(a,UPD_WORK_CHECK);
}
static void start_install(struct upd_app *a,uint32_t action)
{
    if(a->worker)return;
    struct upd_worker *w=calloc(1,sizeof(*w));
    if(!w) { info(a,UPD_D_INFO,upd_error_text(-ENOMEM),DU_DLG_ICON_ERROR); return; }
    w->host=a->host; w->kind=UPD_WORK_STAGE; w->job.version=CIUKI_UPDATE_VERSION; w->job.size=sizeof(w->job); w->job.action=action;
    /* fx-updatedist round 2: the download is staged by the record shown (its SHA-256 and channel; the kernel admits it
     * only if the accepted feed still offers it, then checks the package as any other). */
    if(action==CIUKI_UPDATE_STAGE && a->install_cached) { w->cached=1; w->config=a->config; w->check=a->check; }
    else if(action==CIUKI_UPDATE_STAGE && a->selected>=0)
        snprintf(w->job.path,sizeof(w->job.path),"%s",a->packages[a->selected].path);
    int e=pthread_create(&w->thread,NULL,install_worker,w);
    if(e) { free(w); a->install_cached=0; info(a,UPD_D_INFO,upd_error_text(-e),DU_DLG_ICON_ERROR); return; }
    a->worker=w; a->installed_here=1; a->status.phase=CIUKI_UPDATE_PHASE_VERIFY; a->status.progress=0; show(a);
}
/* fx-updatedist: install the downloaded package. Only an administrator installs (Windows XP: "Only administrators
 * can add or remove programs, including updates"); CiukiOS has no Run as elevation yet
 * (docs/design/user-security-contract.md), so a standard user is told to log on as one. The restart that may
 * follow is asked as for any package (restart_prompt): never without consent. */
static void install_downloaded(struct upd_app *a)
{
    if(a->worker || a->check.status!=OTA_FOUND) return;
    if(!a->host || !a->host->install) { info(a,UPD_D_INFO,upd_error_text(-ENOSYS),DU_DLG_ICON_ERROR); return; }
    if(!a->host->admin || !a->host->admin(a->host->ctx)) {
        info(a,UPD_D_INFO,_("Installing updates requires an administrator. Log on as an administrator to install this update."),DU_DLG_ICON_WARNING);
        return;
    }
    a->install_cached=1; start_install(a,CIUKI_UPDATE_STAGE);
}
static void notes_url(struct upd_app *a)
{
    a->notes_url[0]=0;
    if(a->check.status!=OTA_FOUND || !a->host || !a->host->url_text) return;
    const char *relative=!strcmp(ciuki_intl_language_code(),"it") ? a->check.record.notes_it : a->check.record.notes_en;
    if(!relative[0]) relative=a->check.record.notes_en;
    if(relative[0] && a->host->url_text(a->host->ctx,&a->config,relative,a->notes_url,sizeof(a->notes_url))) a->notes_url[0]=0;
}
static void online_done(struct upd_app *a,struct upd_worker *w)
{
    int cancelled=w->status==OTA_CANCELLED || w->cancel;
    if(w->kind==UPD_WORK_CHECK) {
        if(cancelled) { a->online=UPD_ONLINE_IDLE; show(a); return; }
        a->check=w->check; a->local=w->local; a->ready=w->ready; a->online=UPD_ONLINE_RESULT;
        notes_url(a); show(a);
        if(a->check.status==OTA_FOUND && !du_get(a->ui,UPD_DOWNLOAD)->disabled) du_focus(a->ui,UPD_DOWNLOAD);
        return;
    }
    a->online=UPD_ONLINE_RESULT; a->held=w->held; a->total=w->total;
    if(w->status==OTA_OK) { a->ready=1; a->download=OTA_OK; show(a); install_downloaded(a); return; }
    a->ready=0; a->download=cancelled ? OTA_CANCELLED : w->status; show(a);
    if(cancelled) return;
    if(w->status==OTA_NO_SPACE) {
        char text[200]; upd_space_text(ota_space_needed(&w->check.record,w->cache.held),0,text,sizeof(text));
        info(a,UPD_D_INFO,text,DU_DLG_ICON_ERROR);
    } else info(a,UPD_D_INFO,upd_ota_text(w->status),w->status==OTA_DAMAGED ? DU_DLG_ICON_ERROR : DU_DLG_ICON_WARNING);
}
/* Round 8: an Update History read on its own thread (history_open, history_done). */
struct upd_history_read {
    pthread_t thread;
    const struct upd_host *host;
    int done, result;
    char text[1024];
};
static void history_done(struct upd_app *a);
/* The read ended and its dialog may open: never over another dialog (a check's result, Automatic Updates), which
 * it waits for; a closing window takes it at once and shows nothing. */
static int history_ready(const struct upd_app *a)
{
    return a->history_read && __atomic_load_n(&a->history_read->done, __ATOMIC_ACQUIRE) &&
           (!a->ui->dialog.kind || a->closing || a->close_after);
}
/* Round 2: the refused installation of the download. */
static void cached_refused(struct upd_app *a,const struct upd_worker *w)
{
    char text[200];
    /* Nothing was installed: the kernel's view keeps the last installation (the admission runs before it). */
    struct ciuki_update_job previous=a->status;
    if(call(a,CIUKI_UPDATE_STATUS,NULL)) a->status=previous;
    if(a->status.phase==CIUKI_UPDATE_PHASE_VERIFY && !(a->status.flags & CIUKI_UPDATE_FLAG_BUSY)) a->status.phase=CIUKI_UPDATE_PHASE_IDLE;
    show(a);
    if(w->status==OTA_NO_SPACE) { upd_space_text(w->needed,1,text,sizeof(text)); info(a,UPD_D_INFO,text,DU_DLG_ICON_ERROR); }
    else if(w->status==OTA_NOT_OFFERED || w->status==OTA_INTERRUPTED) {
        a->ready=0; if(w->status==OTA_INTERRUPTED) a->download=OTA_INTERRUPTED;
        show(a); info(a,UPD_D_INFO,upd_ota_text(w->status),DU_DLG_ICON_WARNING);
    } else info(a,UPD_D_INFO,install_error_text(a,w->error),DU_DLG_ICON_ERROR);
}
void upd_poll(struct upd_app *a)
{
    if(history_ready(a)) history_done(a);   /* round 8 */
    if(a->worker && __atomic_load_n(&a->worker->done,__ATOMIC_ACQUIRE)) {
        struct upd_worker *w=a->worker; pthread_join(w->thread,NULL); a->worker=NULL;
        if(w->kind!=UPD_WORK_STAGE) { online_done(a,w); free(w); return; }
        int e=w->error; if(!e)a->status=w->job;
        if(e && w->cached && w->status!=OTA_OK) { a->install_cached=0; classify_all(a); show(a); cached_refused(a,w); free(w); return; }
        free(w); a->install_cached=0; installed(a,e); return;
    }
    if(a->worker && a->worker->kind==UPD_WORK_DOWNLOAD) {
        uint32_t held=__atomic_load_n(&a->worker->held,__ATOMIC_ACQUIRE),total=__atomic_load_n(&a->worker->total,__ATOMIC_ACQUIRE);
        if(held!=a->held || (total && total!=a->total)) { a->held=held; if(total)a->total=total; show(a); }
    }
    struct ciuki_update_job previous=a->status;
    int e=call(a,CIUKI_UPDATE_STATUS,NULL);
    if(e) { a->status=previous; return; }
    if(memcmp(&previous,&a->status,sizeof(previous))) { classify_all(a); show(a); }
    if(!a->worker && (a->status.flags & CIUKI_UPDATE_FLAG_PENDING) && !a->ui->dialog.kind &&
       (a->prompted_sequence!=a->status.sequence || strcmp(a->prompted_target,a->status.target)))restart_prompt(a);
}
static void update_service(struct du_ui *u,void *ctx)
{
    (void)u; struct upd_app *a=ctx;
    if((a->worker && __atomic_load_n(&a->worker->done,__ATOMIC_ACQUIRE)) || history_ready(a))upd_poll(a);
}
void upd_destroy(struct upd_app *a)
{
    if(a->worker) { __atomic_store_n(&a->worker->cancel,1,__ATOMIC_RELEASE); pthread_join(a->worker->thread,NULL); free(a->worker); a->worker=NULL; }
    /* round 8: the history read ends by itself (the kernel's wait is at most two seconds) */
    if(a->history_read) { pthread_join(a->history_read->thread,NULL); free(a->history_read); a->history_read=NULL; }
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
    /* fx-updatedist: a check or a download stops at once (the download resumes next time) and the window closes then. */
    if(!staging(a)) { __atomic_store_n(&a->worker->cancel,1,__ATOMIC_RELEASE); a->close_after=1; return 0; }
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
    struct du_file_options o = { .flags = DU_FILE_FILE_MUST_EXIST | DU_FILE_NO_NEW_FOLDER, .title = _("Install from File"),
                                 .folder = UPD_FOLDER, .filters = filter, .filter_count = 2,
                                 .lister = a->host ? a->host->lister : NULL, .lister_ctx = a->host ? a->host->ctx : NULL,
                                 .list_each = a->host ? a->host->list_each : NULL };
    if (du_file_open(a->ui, UPD_D_BROWSE, &o)) { o.folder = "/"; (void)du_file_open(a->ui, UPD_D_BROWSE, &o); }
}
/* fx-updatedist: the release notes page in the browser (the desktop starts NetSurf with the URL). */
static void open_notes(struct upd_app *a)
{
    if (!a->notes_url[0]) return;
    int r = a->host && a->host->open_url ? a->host->open_url(a->host->ctx, a->notes_url) : -ENOSYS;
    if (r) upd_notes_refused(a, r);
}
void upd_notes_refused(struct upd_app *a, int result)
{
    (void)result;
    info(a, UPD_D_INFO, _("CiukiOS could not open the release notes. Open ciukios.com in the web browser to read them."), DU_DLG_ICON_WARNING);
}
/* fx-updatedist: Update History: the last applied update (APPLIED.TXT) and Restore Previous Version, as the
 * Restore page of Windows 98's Windows Update (Resource Kit wrkc27_2.htm).
 * Round 8 (review r7 finding 2): APPLIED.TXT is read through the kernel (op UPDATE_CACHE READ), which waits up to
 * two seconds while an update operation holds the update flag and then answers EBUSY; the read runs on its own
 * thread, so the window never stops answering, and the dialog opens when it ends (upd_poll). Only an absent
 * APPLIED.TXT (ENOENT) means that no update was installed; any other error says that the history cannot be read
 * now. */
static void *history_worker(void *arg)
{
    struct upd_history_read *r = arg;
    r->result = r->host->history(r->host->ctx, r->text, sizeof(r->text) - 1);
    __atomic_store_n(&r->done, 1, __ATOMIC_RELEASE);
    return NULL;
}
static void history_open(struct upd_app *a)
{
    if (a->history_read || !a->host || !a->host->history) return;
    struct upd_history_read *r = calloc(1, sizeof(*r));
    if (!r) { info(a, UPD_D_INFO, upd_error_text(-ENOMEM), DU_DLG_ICON_ERROR); return; }
    r->host = a->host;
    int e = pthread_create(&r->thread, NULL, history_worker, r);
    if (e) { free(r); info(a, UPD_D_INFO, upd_error_text(-e), DU_DLG_ICON_ERROR); return; }
    a->history_read = r; show(a);
}
static void history_show(struct upd_app *a, int n, char *text, size_t cap)
{
    if (n < 0 && n != -ENOENT) {
        du_message(a->ui, UPD_D_INFO, _("Update History"), _("The update history cannot be read now. Try again later."),
                   DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
        return;
    }
    char body[512]; struct upd_history h;
    if (n < 0 || (size_t)n >= cap) n = 0;
    text[n] = 0;
    (void)upd_history_parse(text, (size_t)n, &h);
    int restore = (a->status.flags & CIUKI_UPDATE_FLAG_ROLLBACK_SET) && !(a->status.flags & CIUKI_UPDATE_FLAG_PENDING) && !a->worker &&
                  !(a->status.flags & CIUKI_UPDATE_FLAG_BUSY);
    upd_history_text(&h, a->status.generation, restore, body, sizeof(body));
    static const char *buttons[2];
    buttons[0] = restore ? _("&Restore Previous Version") : "OK"; buttons[1] = _("Close");
    du_message(a->ui, UPD_D_HISTORY, _("Update History"), body, DU_DLG_ICON_INFO, buttons, restore ? 2 : 1, 0, restore ? 1 : 0);
}
/* The read ended: the dialog, unless the window is closing (no question is left behind it). */
static void history_done(struct upd_app *a)
{
    struct upd_history_read *r = a->history_read;
    pthread_join(r->thread, NULL); a->history_read = NULL;
    show(a);
    if (!a->closing && !a->close_after) history_show(a, r->result, r->text, sizeof(r->text));
    free(r);
}
/* fx-updatedist: Automatic Updates, Windows Me's three settings (KB 268331, the default the first). Only an
 * administrator changes them (the setting is per machine, call 99 SETTING UPDATES); for others they are shown
 * disabled. The feed address and channel are kept as stored. */
static int auto_accept(struct du_ui *u, int button, void *ctx)
{
    struct upd_app *a = ctx;
    if (button != 0 || !a->host || !a->host->admin || !a->host->admin(a->host->ctx)) return 0;
    unsigned choice = UPDATE_AUTO_DOWNLOAD;
    for (unsigned k = 0; k < 3; k++) if (u->dialog.items[4 + k].value) choice = k;
    if (choice == a->config.automatic) return 0;
    struct update_config next = a->config; next.automatic = choice;
    int r = a->host->save_config ? a->host->save_config(a->host->ctx, &next) : -ENOSYS;
    if (r) return du_dialog_problem(u, DU_DLG_ICON_ERROR, "%s", r == -EPERM ? _("Only administrators can change Automatic Updates settings.") :
                                    _("The Automatic Updates settings could not be saved."));
    a->config = next; show(a);
    return 0;
}
static void auto_open(struct upd_app *a)
{
    if (!a->host || !a->host->config) return;
    a->host->config(a->host->ctx, &a->config);
    int admin = a->host->admin && a->host->admin(a->host->ctx);
    static const char *buttons[2]; buttons[0] = "OK"; buttons[1] = _("Cancel");
    if (du_form_dialog(a->ui, UPD_D_AUTO, _("Automatic Updates"),
                       _("CiukiOS can look for updates on ciukios.com while this computer is connected to the Internet."),
                       560, 290, buttons, 2, 1)) return;
    a->ui->dialog.accept = auto_accept; a->ui->dialog.accept_ctx = a;
    du_property_control(a->ui, 7, DU_LABEL, 0, (struct du_rect){ 16, 40, 528, 18 }, _("How do you want to be notified about updates?"));
    for (unsigned k = 0; k < 3; k++) {
        struct du_widget *w = du_property_control(a->ui, 4 + k, DU_RADIO, UPD_AUTO_DOWNLOAD + (int)k,
                                                  (struct du_rect){ 24, 64 + (int)k * 40, 520, 36 }, upd_auto_text(k));
        w->total = 1; w->value = a->config.automatic == k; w->disabled = (uint8_t)!admin;
    }
    du_property_control(a->ui, 8, DU_LABEL, 0, (struct du_rect){ 16, 188, 528, 18 },
                        admin ? "" : _("Only administrators can change Automatic Updates settings."));
    a->ui->dialog.focus = admin ? 4 + (int)(a->config.automatic < 3 ? a->config.automatic : 0) : 0;
}
/* Round 2: always the worker: a complete download of the record shown answers OTA_OK without the network and goes
 * on to its installation, which the kernel admits or refuses at that moment. */
static void download_now(struct upd_app *a)
{
    (void)start_online(a, UPD_WORK_DOWNLOAD);
}
void upd_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct upd_app *a = user; (void)u;
    if(e->type==DU_EV_TICK) { upd_poll(a); return; }
    if (e->id == UPD_NOTES && ((e->type == DU_EV_POINTER && e->index == DU_POINTER_UP && e->key == 1) ||
                               (e->type == DU_EV_KEY && (e->key == DU_KEY_ENTER || e->key == DU_KEY_SPACE)))) {
        struct du_widget *w = du_get(u, UPD_NOTES);
        if (w && !w->hidden && (e->type == DU_EV_KEY || (e->x >= w->box.x && e->x < w->box.x + w->box.w && e->y >= w->box.y && e->y < w->box.y + w->box.h)))
            open_notes(a);
        return;
    }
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
        else if (e->id == UPD_D_HISTORY && !e->index && (a->status.flags & CIUKI_UPDATE_FLAG_ROLLBACK_SET) && !du_get(u, UPD_RESTORE)->disabled)
            ask(a, UPD_D_RESTORE, _("Restore the previous version of CiukiOS? The files of the last update are replaced by the saved ones."));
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
    case UPD_CANCEL_STAGED: simple(a, CIUKI_UPDATE_CANCEL, _("The update was canceled. Nothing changes at the next restart.")); break;
    case UPD_RESTORE: ask(a, UPD_D_RESTORE, _("Restore the previous version of CiukiOS? The files of the last update are replaced by the saved ones.")); break;
    case UPD_RETRY: start_install(a,CIUKI_UPDATE_RETRY); break;
    case UPD_CHECK: (void)upd_check_now(a); break;
    case UPD_DOWNLOAD: download_now(a); break;
    case UPD_AUTO: auto_open(a); break;
    case UPD_HISTORY: history_open(a); break;
    case UPD_CLOSE:
        if (!a->worker) a->closing = 1;
        else if (!staging(a)) { __atomic_store_n(&a->worker->cancel, 1, __ATOMIC_RELEASE); a->closing = 1; }   /* fx-updatedist */
        break;
    default: break;
    }
}
void upd_paint(struct du_ui *u, void *user)
{
    (void)user;
    static const int ids[4] = { UPD_STATUS, UPD_DETAILS, UPD_ACTIVITY, UPD_ONLINE };
    for (unsigned i = 0; i < 4; i++) {
        struct du_widget *w = du_get(u, ids[i]);
        if (!w || w->hidden) continue;
        du_fill(&u->canvas, w->box, DU_FACE); du_text_wrap(&u->canvas, w->box, w->text, DU_INK);
    }
    /* fx-updatedist: the release notes link, underlined in the theme's accent, with the focus cue when focused. */
    struct du_widget *w = du_get(u, UPD_NOTES);
    if (w && !w->hidden) {
        du_fill(&u->canvas, w->box, DU_FACE);
        int width = du_text_width(w->text), y = w->box.y + 2;
        du_text(&u->canvas, w->box.x + 2, y, w->text, DU_ACCENT);
        du_hline(&u->canvas, w->box.x + 2, w->box.y + w->box.h - 3, width, DU_ACCENT);
        if (du_focused(u) == UPD_NOTES && u->focused_window) du_focus_ring(&u->canvas, w->box);
    }
}
/* Buttons in a row, widened to their translated labels. */
static int button(struct du_ui *u, int id, int x, int y, int w, const char *text)
{
    int need = du_label_width(text) + 16; if (need > w) w = need;
    du_add(u, DU_BUTTON, id, (struct du_rect){ x, y, w, 26 }, text);
    return x + w + 8;
}
static int widest(const char *const *labels, unsigned count, int least)
{
    for (unsigned k = 0; k < count; k++) { int need = du_label_width(labels[k]) + 16; if (need > least) least = need; }
    return least;
}
void upd_attach(struct upd_app *a, struct du_ui *u, const struct upd_host *host)
{
    memset(a, 0, sizeof(*a)); a->ui = u; a->host = host; a->selected = -1;
    update_config_defaults(&a->config);
    if (host && host->config) host->config(host->ctx, &a->config);
    du_add(u, DU_LABEL, UPD_HEADING, (struct du_rect){ 16, 8, 588, 20 }, _("CiukiOS Update keeps this computer up to date with signed CiukiOS packages."));
    /* fx-updatedist: the online part, Windows Update's place: the result and the release notes link on the left,
     * Check Now, Download and Install and Automatic Updates in a column on the right. */
    const char *online[3] = { _("Chec&k Now"), _("Do&wnload and Install"), _("A&utomatic Updates...") };
    int column = widest(online, 3, 150), cx = 604 - column;
    du_add(u, DU_CANVAS, UPD_ONLINE, (struct du_rect){ 16, 32, cx - 24, UPD_ONLINE_BOTTOM - 32 }, "")->no_tabstop = 1;
    const char *notes = _("Release notes");
    struct du_widget *link = du_add(u, DU_CANVAS, UPD_NOTES, (struct du_rect){ 14, UPD_ONLINE_BOTTOM - 20, du_text_width(notes) + 6, 20 }, notes);
    link->hidden = 1;
    du_add(u, DU_BUTTON, UPD_CHECK, (struct du_rect){ cx, 32, column, 26 }, online[0]);
    du_add(u, DU_BUTTON, UPD_DOWNLOAD, (struct du_rect){ cx, 62, column, 26 }, online[1]);
    du_add(u, DU_BUTTON, UPD_AUTO, (struct du_rect){ cx, 92, column, 26 }, online[2]);
    du_add(u, DU_SEPARATOR, 0, (struct du_rect){ 16, 124, 588, 2 }, "");
    du_add(u, DU_CANVAS, UPD_STATUS, (struct du_rect){ 16, 130, 588, 36 }, "")->no_tabstop=1;
    du_add(u, DU_LABEL, UPD_LIST_LABEL, (struct du_rect){ 16, 258, 588, 18 }, _("&Available updates:"));
    struct du_widget *list = du_add(u, DU_LISTVIEW, UPD_LIST, (struct du_rect){ 16, 278, 588, 84 }, "");
    list->view = DU_DETAILS; list->inactive_selection = 1; list->column_count = 3;
    list->columns[0] = (struct du_column){ _("Version"), 170, 0 };
    list->columns[1] = (struct du_column){ _("Status"), 190, 0 };
    list->columns[2] = (struct du_column){ _("Package"), 140, 0 };
    du_add(u, DU_CANVAS, UPD_DETAILS, (struct du_rect){ 16, 366, 588, 56 }, "")->no_tabstop=1;
    du_add(u,DU_CANVAS,UPD_ACTIVITY,(struct du_rect){16,168,588,64},"")->no_tabstop=1;
    struct du_widget *progress=du_add(u,DU_PROGRESS,UPD_PROGRESS,(struct du_rect){16,236,588,16},"");
    progress->total=100;
    int x = button(u, UPD_INSTALL, 16, 428, 100, _("&Install..."));
    x = button(u, UPD_BROWSE, x, 428, 100, _("Install from Fi&le..."));
    (void)button(u, UPD_SCAN, x, 428, 170, _("Check Removable &Disks"));
    x = button(u, UPD_RESTART, 16, 464, 100, _("Restart &Now"));
    x = button(u, UPD_CONFIRM, x, 464, 100, _("Con&firm"));
    x = button(u, UPD_CANCEL_STAGED, x, 464, 110, _("&Cancel Update"));
    (void)button(u, UPD_HISTORY, x, 464, 120, _("Update &History..."));
    (void)button(u, UPD_RESTORE, 16, 500, 150, _("&Restore Previous Version"));
    (void)button(u,UPD_RETRY,300,500,140,_("&Retry after closing"));
    du_add(u, DU_BUTTON, UPD_CLOSE, (struct du_rect){ 524, 500, 80, 26 }, _("Close"));
    u->event = upd_event; u->user = a; u->paint = upd_paint; u->service=update_service;
    upd_refresh(a, 0);
    du_focus(u, UPD_LIST);
    du_timer_start(u,1,250000000ull,1);
}
/* fx-updatedist: /Programs/update --page=install (the agent's notification, Start > Programs > ... with the page)
 * checks at once and lands on the update found or ready to install. */
void upd_open_install(struct upd_app *a)
{
    a->page_install = 1;
    (void)upd_check_now(a);   /* online_done focuses Download and Install when an update is found */
}
/* fx-updatedist: /Programs/update <file.cup> (the .cup file association): the file selected, ready to install;
 * one that cannot be installed here says why (add_path). */
void upd_open_file(struct upd_app *a, const char *path)
{
    add_path(a, path);
    if (a->selected >= 0 && !du_get(a->ui, UPD_INSTALL)->disabled) du_focus(a->ui, UPD_INSTALL);
}
