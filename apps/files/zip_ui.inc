/* SPDX-License-Identifier: MIT. XF-6 read-only compressed folder shell. */
#define C_ZIP_OPEN 7465
#define C_ZIP_EXTRACT 7462
#define D_ZIP_DEST 7463
#define D_ZIP_BUSY 7464
/* The delay before a progress dialog appears (a->progress_delay_ns) is measured against a timer that may fire
 * slightly early; this much early still counts. */
#define PROGRESS_DELAY_SLACK_NS 50000000ull
/* fx-explorerperf round 6: a question a worker asks the window (Password Needed, the replace question); defined
 * before the jobs that embed it. */
struct files_zip_question {
    pthread_mutex_t *lock; int *cancel; struct du_ui *ui;
    pthread_cond_t cond; int ready;
    int pending, answered, answer, folder;   /* under *lock */
    int shown;                               /* UI-owned: its dialog is up */
    char name[FM_PATH], archive[FM_PATH];
    struct fm_meta existing, incoming;
};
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
    struct files_zip_question q;   /* fx-explorerperf round 6: Password Needed */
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

/* ---- fx-explorerperf round 6: a question a worker asks the window ----
 * Explorer asks during the operation, over the operation's own progress window: the replace question for each item that
 * clashes ("Confirm File Replace" / "Confirm Folder Replace": Yes, Yes to All, No, Cancel; lead decision 5) and Windows
 * XP's "Password Needed" for a protected member ("when you attempt to move or open a password-protected file, a
 * Password Needed dialog box appears", KB 306531). The worker (files_zip_progress replace and password) waits on
 * q->cond under its job's lock until the window answers or the job is cancelled; the window shows the question at its
 * next tick, stacked on the progress dialog when that is shown (fx-nestdlg), and answers from the dialog's result. */
enum { ZIP_ASK_REPLACE = 1, ZIP_ASK_PASSWORD };
static void wake_after(struct files_app *, uint64_t);
#define D_ZIP_REPLACE 7469
#define D_ZIP_PASSWORD 7470
#define D_ZIP_ADD_PASSWORD 7471
#define D_ZIP_REMOVE_PASSWORD 7472
#define D_ZIP_OPEN_PASSWORD 7473
#define C_ZIP_ADD_PASSWORD 7474
#define C_ZIP_REMOVE_PASSWORD 7475
#define FILES_ZIP_FILE_ITEMS 4u   /* the File menu of a compressed folder: a separator, Extract All, Add a Password, Remove Password */
enum { ZIP_PASSWORD_ADD = 1, ZIP_PASSWORD_REMOVE, ZIP_PASSWORD_OPEN };
static int zip_question_init(struct files_zip_question *q, pthread_mutex_t *lock, int *cancel, struct du_ui *ui, const char *archive)
{
    memset(q, 0, sizeof(*q)); q->lock = lock; q->cancel = cancel; q->ui = ui;
    snprintf(q->archive, sizeof(q->archive), "%s", archive);
    int rc = pthread_cond_init(&q->cond, NULL); q->ready = !rc; return -rc;
}
static void zip_question_destroy(struct files_zip_question *q) { if (q->ready) pthread_cond_destroy(&q->cond); q->ready = 0; }
/* The worker's question; its answer (enum fm_replace for a replace, 0 or -ECANCELED for a password). A cancelled job
 * answers Cancel. */
static int zip_question_ask(struct files_zip_question *q, int kind, const char *name, int folder, const struct fm_meta *existing, const struct fm_meta *incoming)
{
    int cancelled = kind == ZIP_ASK_REPLACE ? FM_CANCEL : -ECANCELED;
    if (!q->ready) return cancelled;
    pthread_mutex_lock(q->lock);
    snprintf(q->name, sizeof(q->name), "%s", name ? name : ""); q->folder = folder;
    memset(&q->existing, 0, sizeof(q->existing)); memset(&q->incoming, 0, sizeof(q->incoming));
    if (existing) q->existing = *existing;
    if (incoming) q->incoming = *incoming;
    q->answered = 0; q->pending = kind;
    pthread_mutex_unlock(q->lock);
    du_wake(q->ui);
    pthread_mutex_lock(q->lock);
    while (!q->answered && !*q->cancel) pthread_cond_wait(&q->cond, q->lock);
    int answer = q->answered ? q->answer : cancelled;
    q->pending = q->answered = 0;
    pthread_mutex_unlock(q->lock);
    return answer;
}
static void zip_question_answer(struct files_app *a, struct files_zip_question *q, int answer)
{
    if (a->zip_question == q) a->zip_question = NULL;
    q->shown = 0;
    if (!q->ready) return;
    pthread_mutex_lock(q->lock); q->answer = answer; q->answered = 1; pthread_cond_broadcast(&q->cond); pthread_mutex_unlock(q->lock);
}
/* The job was cancelled (its cancel flag set under the lock): a waiting worker wakes. */
static void zip_question_wake(struct files_app *a, struct files_zip_question *q)
{
    if (a->zip_question == q) { a->zip_question = NULL; q->shown = 0; }
    if (!q->ready) return;
    pthread_mutex_lock(q->lock); pthread_cond_broadcast(&q->cond); pthread_mutex_unlock(q->lock);
}
static int zip_secret_accept(struct du_ui *u, int button, void *ctx);
/* A password dialog (Password Needed, Add Password, Remove Password): the typed password goes to a->zip_secret when
 * OK closes it; the edit controls are cleared. */
static int zip_password_dialog(struct files_app *a, int id, const char *title, const char *text, int confirm)
{
    const char *buttons[] = {"OK", _("Cancel")};
    int r = du_form_dialog(a->ui, id, title, text, 460, confirm ? 214 : 182, buttons, 2, 1);
    if (r < 0) return r;
    struct du_dialog *d = &a->ui->dialog; d->accept = zip_secret_accept; d->accept_ctx = a;
    du_property_control(a->ui, 4, DU_LABEL, 0, (struct du_rect){14, 74, 140, 22}, _("&Password:"));
    struct du_widget *w = du_property_control(a->ui, 5, DU_EDIT, 7476, (struct du_rect){160, 72, 280, 22}, "");
    w->secret = 1;
    if (confirm) {
        du_property_control(a->ui, 6, DU_LABEL, 0, (struct du_rect){14, 106, 140, 22}, _("&Confirm Password:"));
        du_property_control(a->ui, 7, DU_EDIT, 7477, (struct du_rect){160, 104, 280, 22}, "")->secret = 1;
    }
    d->focus = 5; a->zip_secret[0] = 0;
    return 0;
}
static void zip_secret_clear(char *s, size_t n) { volatile char *v = s; for (size_t i = 0; i < n; i++) v[i] = 0; }
static int zip_secret_accept(struct du_ui *u, int button, void *ctx)
{
    struct files_app *a = ctx; struct du_dialog *d = &u->dialog;
    int confirm = du_dialog_id(u) == D_ZIP_ADD_PASSWORD;   /* the only one with Confirm Password */
    if (button == 0) {
        if (!d->items[5].text[0]) return du_dialog_problem(u, DU_DLG_ICON_WARNING, "%s", _("Type a password."));
        if (confirm && strcmp(d->items[5].text, d->items[7].text)) {
            zip_secret_clear(d->items[7].text, sizeof(d->items[7].text));
            return du_dialog_problem(u, DU_DLG_ICON_WARNING, "%s", _("The passwords you typed do not match. Type the same password in both boxes."));
        }
        snprintf(a->zip_secret, sizeof(a->zip_secret), "%s", d->items[5].text);
    }
    zip_secret_clear(d->items[5].text, sizeof(d->items[5].text));
    if (confirm) zip_secret_clear(d->items[7].text, sizeof(d->items[7].text));
    return 0;
}
/* Password Needed for `member` (a path inside the archive, or a location). */
static int zip_password_needed(struct files_app *a, int id, const char *member)
{
    char text[DU_DIALOG_TEXT];
    const char *slash = strrchr(member, '|'); const char *shown = slash ? slash + 1 : member;
    snprintf(text, sizeof(text), _("'%.100s' is protected by a password.\nType the password to go on."), fm_basename(shown));
    return zip_password_dialog(a, id, _("Password Needed"), text, 0);
}
/* The window's tick: the pending question of a job's worker, shown once (progress_id: that job's progress dialog). */
static void zip_question_show(struct files_app *a, struct files_zip_question *q, int progress_id)
{
    if (!q->ready || q->shown) return;
    pthread_mutex_lock(q->lock);
    int kind = q->pending && !q->answered ? q->pending : 0, folder = q->folder;
    struct transfer_view *v = kind == ZIP_ASK_REPLACE ? calloc(1, sizeof(*v)) : NULL;
    char name[FM_PATH]; snprintf(name, sizeof(name), "%s", q->name);
    if (v) { v->prompt_dir = folder; snprintf(v->target, sizeof(v->target), "%s", q->name); v->existing = q->existing; v->meta = q->incoming; }
    pthread_mutex_unlock(q->lock);
    if (!kind) { free(v); return; }
    int id = du_dialog_id(a->ui);
    if (id && id != progress_id) { free(v); wake_after(a, 100000000ull); return; }   /* another dialog owns the window: next tick */
    if (id && a->ui->dialog.kind == DU_DLG_PROGRESS && !a->ui->dialog.sheet) du_dialog_nest(a->ui);
    int r = kind == ZIP_ASK_REPLACE ? (v ? fm_replace_dialog(a->ui, D_ZIP_REPLACE, v) : -ENOMEM) : zip_password_needed(a, D_ZIP_PASSWORD, name);
    free(v);
    if (r < 0) { zip_question_answer(a, q, kind == ZIP_ASK_REPLACE ? FM_CANCEL : -ECANCELED); return; }
    q->shown = 1; a->zip_question = q;
}
/* dialog_result: the answer of the question shown (1: it was one). */
static int zip_question_result(struct files_app *a, const struct du_event *e)
{
    if (e->id != D_ZIP_REPLACE && e->id != D_ZIP_PASSWORD) return 0;
    struct files_zip_question *q = a->zip_question;
    if (!q) { zip_secret_clear(a->zip_secret, sizeof(a->zip_secret)); return 1; }
    if (e->id == D_ZIP_REPLACE) zip_question_answer(a, q, e->index == 0 ? FM_YES : e->index == 1 ? FM_YES_ALL : e->index == 2 ? FM_NO : FM_CANCEL);
    else {
        int ok = e->index == 0 && a->zip_secret[0] && a->zip_password && !a->zip_password(q->archive, a->zip_secret);
        zip_secret_clear(a->zip_secret, sizeof(a->zip_secret));
        zip_question_answer(a, q, ok ? 0 : -ECANCELED);
    }
    return 1;
}
/* The archive of a location zip:<archive>|<path inside it>. */
static int zip_archive_of(const char *location, char archive[FM_PATH])
{
    if (strncmp(location, "zip:/", 5)) return -EINVAL;
    const char *bar = strchr(location + 4, '|'); if (!bar) return -EINVAL;
    size_t n = (size_t)(bar - location - 4); if (n >= FM_PATH) return -ENAMETOOLONG;
    memcpy(archive, location + 4, n); archive[n] = 0; return 0;
}
/* scan_poll: opening a member answered -EACCES (no password kept, or a wrong one): Password Needed, then the member is
 * opened again (1: asked). */
static int zip_open_denied(struct files_app *a, const char *member)
{
    char archive[FM_PATH];
    if (!a->zip_password || zip_archive_of(member, archive) || du_dialog_id(a->ui)) return 0;
    (void)a->zip_password(archive, "");   /* a kept password that did not open it is forgotten (asked again) */
    if (zip_password_needed(a, D_ZIP_OPEN_PASSWORD, member) < 0) return 0;
    a->zip_password_for = ZIP_PASSWORD_OPEN; snprintf(a->zip_password_target, sizeof(a->zip_password_target), "%s", member);
    return 1;
}
static int zip_file(const char *name)
{ size_t n=strlen(name); return n>4 && !strcasecmp(name+n-4,".zip"); }
static const char *zip_message(int error)
{
    switch (error) {
    case -EACCES: return _("The password is not correct, or the compressed (zipped) folder uses an encryption method that is not supported.");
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
static int zip_extract_password(void *ctx,const char *member)
{ struct files_zip_job *j=ctx; return zip_question_ask(&j->q,ZIP_ASK_PASSWORD,member,0,NULL,NULL); }
static void *zip_extract_thread(void *ctx)
{
    struct files_zip_job *j=ctx; const struct files_zip_progress progress={j,zip_update,zip_cancelled,NULL,NULL,zip_extract_password};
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
    zip_question_wake(a,&j->q);   /* round 6: a Password Needed in wait ends */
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
    if (a->zip_question==&j->q) { du_dialog_close(a->ui); a->zip_question=NULL; }
    zip_question_destroy(&j->q);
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
    zip_question_show(a,&j->q,D_ZIP_BUSY);   /* round 6: Password Needed */
    if (a->zip_question==&j->q) return;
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
        else if ((rc=-zip_question_init(&j->q,&j->lock,&j->cancel,a->ui,j->source))) { pthread_mutex_destroy(&j->lock); error=-rc; }
        else { rc=pthread_create(&j->thread,NULL,zip_extract_thread,j); if (rc) { zip_question_destroy(&j->q); pthread_mutex_destroy(&j->lock); error=-rc; } }
    }
    if (error) { free(j); zip_error_box(a,error); return 1; }
    a->zip_job=j; a->job_active=1; a->note[0]=0;
    j->started_ns=j->logged_ns=job_now();
    du_timer_start(a->ui,T_JOB,a->progress_delay_ns ? a->progress_delay_ns+PROGRESS_DELAY_SLACK_NS : 1000000000ull,0);
    zip_progress(a,0);
    return 1;
}
