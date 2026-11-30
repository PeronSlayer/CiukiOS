/* SPDX-License-Identifier: MIT. XF-6 read-only compressed folder shell. */
#define C_ZIP_OPEN 7465
#define C_ZIP_EXTRACT 7462
#define D_ZIP_DEST 7463
#define D_ZIP_BUSY 7464
/* The delay before a progress dialog appears (a->progress_delay_ns) is measured against a timer that may fire
 * slightly early; this much early still counts. */
#define PROGRESS_DELAY_SLACK_NS 50000000ull
/* fx-extractprogress: Extract All is a long operation like copy and move. The
 * worker publishes its progress under the lock; the UI thread shows a
 * progress dialog (after a short delay, as Explorer does) with Cancel, logs
 * [files] job=extract like every job, and treats the window close like a
 * job: the question, then the close when the operation has ended. While it
 * runs a->job_active is set, so every poller and command that waits for a job
 * (folder polls, clipboard polls, navigation, a second job) waits too. */
struct files_zip_job {
    pthread_t thread;
    pthread_mutex_t lock;
    int done, error, cancel;
    struct fm_vfs fs;
    int (*extract)(const struct fm_vfs *,const char *,const char *,const struct files_zip_progress *);
    char source[FM_PATH], destination[FM_PATH];
    struct du_ui *ui;
    /* Worker-published, under lock. */
    unsigned files, total_files, publication;
    uint64_t bytes, total_bytes, woke_ns;
    char name[FM_NAME];
    /* UI-owned. */
    uint64_t started_ns, drawn_ns, logged_ns;
    int shown;
};
#define ZIP_REDRAW_NS 250000000ull
static int zip_file(const char *name)
{ size_t n=strlen(name); return n>4 && !strcasecmp(name+n-4,".zip"); }
static const char *zip_message(int error)
{
    switch (error) {
    case -EACCES: return _("Encrypted ZIP files cannot be opened or extracted.");
    case -EPERM: return _("The ZIP contains an unsafe filename, a link, or conflicting entries.");
    case -ENOTSUP: return _("The ZIP uses an unsupported compression method.");
    case -ENOMEM: return _("There is not enough memory to open or extract the compressed folder.");
    case -ENOSPC: return _("There is not enough disk space to extract the compressed folder.");
    case -EFBIG: return _("The destination file system cannot store this file size.");
    case -EILSEQ: return _("The compressed (zipped) folder is invalid or corrupted.");
    case -EEXIST: return _("The destination already exists. Choose a new folder.");
    default: return _("The compressed (zipped) folder could not be read or extracted.");
    }
}
static void zip_error_box(struct files_app *a,int error)
{ error_box(a,_("Compressed (zipped) Folders"),zip_message(error),error); }
static int zip_location(char out[FM_PATH],const char *archive)
{
    if (strchr(archive,'|')) return -EINVAL;
    int n=snprintf(out,FM_PATH,"zip:%s|",archive);
    return n<0 || n>=FM_PATH ? -ENAMETOOLONG : 0;
}
static void zip_open_folder(struct files_app *a,const char *path)
{
    char location[FM_PATH]; int error=zip_location(location,path);
    if (!error) error=files_navigate(a,location);
    if (error) zip_error_box(a,error);
}
static int ns_zip_claims(void *ctx,const char *path,int *augment)
{
    struct files_app *a=ctx; *augment=0;
    return (a->zip_list || a->zip_list_ex) && !strncmp(path,"zip:/",5) && strchr(path+4,'|');
}
static int ns_zip_list(void *ctx,const char *path,const struct fm_vfs *fs,fm_shell_emit emit,void *out)
{
    (void)fs; struct files_app *a=ctx;
    /* fx-explorerperf: on the UI thread (zip_adopt) only the kept index answers */
    if (a->zip_list_ex) return a->zip_list_ex(path,emit,out,a->zip_memory ? FILES_ZIP_MEMORY : 0u,&a->zip_stats);
    if (a->zip_memory) return -EWOULDBLOCK;
    return a->zip_list ? a->zip_list(path,emit,out) : -ENOTSUP;
}
static int ns_zip_parent(void *ctx,const char *path,char out[FM_PATH])
{
    (void)ctx;
    if (strncmp(path,"zip:/",5)) return -ENOENT;
    const char *sep=strchr(path+4,'|'); if (!sep) return -EINVAL;
    if (!sep[1]) {
        char archive[FM_PATH]; size_t n=(size_t)(sep-path-4);
        memcpy(archive,path+4,n); archive[n]=0; return fm_parent(out,archive);
    }
    snprintf(out,FM_PATH,"%s",path); size_t n=strlen(out);
    if (n && out[n-1]=='/') out[--n]=0;
    while (n>(size_t)(sep-path+1) && out[n-1]!='/') n--;
    out[n]=0; return 0;
}
static void zip_extract_dialog(struct files_app *a)
{
    if (!a->zip_extract || a->zip_job || a->loading) return;
    const char *sep=!strncmp(a->model.path,"zip:/",5) ? strchr(a->model.path+4,'|') : NULL;
    if (sep) {
        size_t n=(size_t)(sep-a->model.path-4); memcpy(a->zip_source,a->model.path+4,n); a->zip_source[n]=0;
    } else if (a->model.active>=a->model.count || !zip_file(a->model.entries[a->model.active].name) ||
               fm_entry_path(&a->model,a->model.active,a->zip_source)) return;
    char destination[FM_PATH]; snprintf(destination,sizeof(destination),"%s",a->zip_source);
    size_t n=strlen(destination); if (n>4 && zip_file(destination)) destination[n-4]=0;
    char shown[FM_PATH]; int error=fm_display_path(shown,destination);
    if (error || strlen(shown)>=DU_TEXT_MAX) { zip_error_box(a,error ? error : -ENAMETOOLONG); return; }
    du_input_box(a->ui,D_ZIP_DEST,_("Extract All..."),_("Select a new destination folder for the extracted files:"),shown);
}
static void zip_update(void *ctx,unsigned files,unsigned total_files,uint64_t bytes,uint64_t total_bytes,const char *name)
{
    struct files_zip_job *j=ctx; uint64_t now=job_now(); int wake=0, first=0;
    pthread_mutex_lock(&j->lock);
    first=!j->publication;
    j->files=files; j->total_files=total_files; j->bytes=bytes; j->total_bytes=total_bytes;
    snprintf(j->name,sizeof(j->name),"%.*s",(int)sizeof(j->name)-1,name ? fm_basename(name) : "");
    j->publication++;
    if (!j->woke_ns || now-j->woke_ns>=100000000ull) { j->woke_ns=now; wake=1; }
    pthread_mutex_unlock(&j->lock);
    if (first) job_record("[files] job=extract start items=%u bytes=%llu",total_files,(unsigned long long)total_bytes);
    if (wake) du_wake(j->ui);   /* one wake per 100 ms, never one per extracted file */
}
static int zip_cancelled(void *ctx)
{
    struct files_zip_job *j=ctx; pthread_mutex_lock(&j->lock); int c=j->cancel; pthread_mutex_unlock(&j->lock); return c;
}
static void *zip_extract_thread(void *ctx)
{
    struct files_zip_job *j=ctx; const struct files_zip_progress progress={j,zip_update,zip_cancelled,NULL};
    uint64_t started=job_now();
    int error=j->extract(&j->fs,j->source,j->destination,&progress);
    uint64_t ms=(job_now()-started)/1000000ull;
    pthread_mutex_lock(&j->lock); uint64_t bytes=j->bytes; pthread_mutex_unlock(&j->lock);
    if (error==-ECANCELED) job_record("[files] job=extract cancel");
    job_record("[files] job=extract done ms=%u bytes=%llu rate_kbs=%u errors=%u",(unsigned)ms,(unsigned long long)bytes,
        (unsigned)(ms ? bytes*1000/(ms*1024) : 0),error && error!=-ECANCELED ? 1u : 0u);
    pthread_mutex_lock(&j->lock); j->error=error; j->done=1; pthread_mutex_unlock(&j->lock);
    du_wake(j->ui); return NULL;
}
static void zip_cancel(struct files_app *a)
{
    struct files_zip_job *j=a->zip_job; if (!j) return;
    pthread_mutex_lock(&j->lock); j->cancel=1; pthread_mutex_unlock(&j->lock);
}
/* The progress dialog: after the delay (a->progress_delay_ns, 1 s in the
 * program, as Explorer) and no more often than ZIP_REDRAW_NS. */
static void zip_progress(struct files_app *a,int force)
{
    struct files_zip_job *j=a->zip_job; if (!j || du_dialog_id(a->ui)==D_CANCEL_JOB) return;
    uint64_t now=job_now();
    if (!j->shown && !force && now-j->started_ns+PROGRESS_DELAY_SLACK_NS<a->progress_delay_ns) return;
    if (j->shown && !force && du_dialog_id(a->ui)==D_ZIP_BUSY && now-j->drawn_ns<ZIP_REDRAW_NS) return;   /* a dialog that was covered is redrawn at once */
    unsigned files,total_files; uint64_t bytes,total; char name[FM_NAME];
    pthread_mutex_lock(&j->lock);
    files=j->files; total_files=j->total_files; bytes=j->bytes; total=j->total_bytes;
    snprintf(name,sizeof(name),"%s",j->name);
    pthread_mutex_unlock(&j->lock);
    j->shown=1; j->drawn_ns=now;
    fm_extract_progress_dialog(a->ui,D_ZIP_BUSY,j->source,j->destination,name,files,total_files,bytes,total,now-j->started_ns);
}
static void zip_finish(struct files_app *a)
{
    struct files_zip_job *j=a->zip_job;
    pthread_join(j->thread,NULL);
    int error=j->error; unsigned files=j->files;
    pthread_mutex_destroy(&j->lock); a->zip_job=NULL; a->job_active=0;
    du_timer_stop(a->ui,T_JOB);
    if (du_dialog_id(a->ui)==D_ZIP_BUSY || du_dialog_id(a->ui)==D_CANCEL_JOB) du_dialog_close(a->ui);
    char destination[FM_PATH]; snprintf(destination,sizeof(destination),"%s",j->destination);
    free(j);
    /* A close asked for during the operation happens now it has ended or been cancelled. */
    if (a->close_pending) { if (a->close) a->close(a); return; }
    folder_cache_clear(a);
    if (error==-ECANCELED) {
        snprintf(a->note,sizeof(a->note),P_("Cancelled; %u item(s) extracted","Cancelled; %u item(s) extracted",files),files);
        scan_submit(a,SCAN_REFRESH,NULL,0);
    } else if (error) zip_error_box(a,error);
    else (void)files_navigate(a,destination);
}
/* Called from job_tick and from every tick/wake: finish, or keep the dialog current. */
static void zip_tick(struct files_app *a)
{
    struct files_zip_job *j=a->zip_job; if (!j) return;
    if (du_dialog_id(a->ui)==D_CANCEL_JOB) return;   /* the close question owns the screen */
    pthread_mutex_lock(&j->lock); int done=j->done; unsigned files=j->files; uint64_t bytes=j->bytes; pthread_mutex_unlock(&j->lock);
    if (done) { zip_finish(a); return; }
    uint64_t now=job_now();
    du_timer_start(a->ui,T_JOB,1000000000ull,0);
    if (now-j->logged_ns>=5000000000ull) {
        j->logged_ns=now; job_record("[files] job=extract progress items=%u bytes=%llu",files,(unsigned long long)bytes);
    }
    zip_progress(a,0);
}
static int zip_dialog_result(struct files_app *a,const struct du_event *e)
{
    if (e->id==D_ZIP_BUSY) {   /* Cancel: stop cleanly; the dialog stays until the worker has ended */
        zip_cancel(a); zip_progress(a,1); return 1;
    }
    if (e->id!=D_ZIP_DEST) return 0;
    if (e->index || !e->text || !e->text[0]) return 1;
    if (a->job_active || a->zip_job) return 1;
    struct files_zip_job *j=calloc(1,sizeof(*j)); if (!j) { zip_error_box(a,-ENOMEM); return 1; }
    int error=fm_posix_path(j->destination,e->text);
    if (!error && (!j->destination[0] || fm_is_namespace(j->destination) || fm_is_recycle(j->destination))) error=-EINVAL;
    if (!error) {
        j->fs=a->model.fs; j->extract=a->zip_extract; j->ui=a->ui;
        snprintf(j->source,sizeof(j->source),"%s",a->zip_source);
        int rc=pthread_mutex_init(&j->lock,NULL); if (rc) error=-rc;
        else { rc=pthread_create(&j->thread,NULL,zip_extract_thread,j); if (rc) { pthread_mutex_destroy(&j->lock); error=-rc; } }
    }
    if (error) { free(j); zip_error_box(a,error); return 1; }
    a->zip_job=j; a->job_active=1; a->note[0]=0;
    j->started_ns=j->logged_ns=job_now();
    du_timer_start(a->ui,T_JOB,a->progress_delay_ns ? a->progress_delay_ns+PROGRESS_DELAY_SLACK_NS : 1000000000ull,0);
    zip_progress(a,0);
    return 1;
}
