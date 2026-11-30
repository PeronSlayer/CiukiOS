/* SPDX-License-Identifier: MIT. fx-explorerperf rounds 2-3: Copy, Copy To and drag out of a compressed folder.
 *
 * Windows XP: "A file that is moved from a compressed folder is automatically uncompressed" (Microsoft KB 306531,
 * How to manage compressed (zipped) folders in Windows XP). Lead decision 3 (round 2): the selected items are
 * extracted to the user's Temp folder (files_zip_stage: "Temporary Directory N for <archive>/<folder>/<item>",
 * ordinary writable files with the members' dates) and those paths are handed to the ordinary paths: the file
 * clipboard (Ctrl+C, Edit > Copy, the item's Copy), Copy To Folder (the folder dialog, then a copy job) and the
 * drag (fm_drag_save, then DESK_DRAG_BEGIN). A copy job then copies them like any file, with its replace prompts,
 * progress and Undo.
 *
 * The extraction runs on a thread of its own, never on the UI thread and never as a scan of the window's worker: a
 * navigation (Ctrl+C, then a click on the destination folder) must not cancel it. One request at a time.
 *
 * Round 3 (lead, 2026-11-30 15:10), as Windows XP does it:
 * - the extraction shows the standard file-copy progress dialog ("Copying...", fm_progress_dialog) with Cancel, after
 *   the same delay as every copy (a->progress_delay_ns, Explorer's "about a second"); Cancel stops it and
 *   files_zip_stage removes only what this request created (the selection's partial copy);
 * - delayed rendering (Microsoft Learn, Clipboard Operations, "Delayed Rendering": a format placed with no data is
 *   rendered when a program asks for it; the XP shell data object renders its files on demand, Shell Clipboard
 *   Formats CFSTR_FILEDESCRIPTOR/CFSTR_FILECONTENTS): Ctrl+C takes the clipboard at once with a promise
 *   (fm_clipboard_promise: CF_HDROP delayed), so a Paste made anywhere before the extraction ends waits for these
 *   files (fm_clipboard_load answers -EINPROGRESS; paste_wait_* below for another Files window, the desktop's paste
 *   job for the desktop) instead of pasting the previous clipboard; the files replace the promise when ready
 *   (fm_clipboard_publish); a cancel or failure empties the clipboard (fm_clipboard_withdraw);
 * - a drag begins at once with a pending data object (fm_drag_save_pending): the desktop keeps the drag loading and
 *   reads the object again until the items arrive (fm_drag_publish), so a drop made before the extraction ends is
 *   made, at its release point, when they do; a cancel removes the object (fm_drag_withdraw) and the drag ends.
 * Record, one stderr line per request:
 *   [files] zip-stage pid=<pid> purpose=<copy|copy-to|drag> items=<n> error=<e> worker_us=<us> files=<n> bytes=<n>
 *           promise=<0|1> shown=<0|1> */
enum { ZIP_STAGE_COPY = 1, ZIP_STAGE_COPY_TO, ZIP_STAGE_DRAG };
#define D_ZIP_STAGE 7466
#define ZIP_STAGE_WAIT_NS 100000000ull   /* a Paste waiting for another window's promise asks again every 100 ms */
struct files_zip_stage_job {
    pthread_t thread;
    pthread_mutex_t lock;
    int done, error, cancel;             /* under lock */
    unsigned files, total_files;         /* worker progress, under lock */
    uint64_t bytes, total_bytes, file_base, file_total, woke_ns;
    char name[FM_PATH];
    struct fm_vfs fs;
    int (*stage)(const struct fm_vfs *, const char *, char *const *, unsigned, const char *, const struct files_zip_progress *, char ***, char **);
    char location[FM_PATH], temp[FM_PATH], archive[FM_PATH];
    char **names; unsigned count;
    char **paths; char *types;           /* the worker's result, valid once done */
    struct du_ui *ui;
    uint64_t started_ns, worker_us, drawn_ns;   /* UI-owned from here */
    int purpose, button, shown;
    uint32_t token, promise;             /* the clipboard promise (copy) or the drag's pending data object, 0: none */
    int paste_pending; char paste[FM_PATH];
    struct transfer_view view;           /* fm_progress_dialog scratch */
};
static int zip_view(const struct files_app *a) { return !strncmp(a->model.path, "zip:/", 5) && strchr(a->model.path + 4, '|'); }
static void zip_stage_free(struct files_zip_stage_job *j)
{
    for (unsigned i = 0; i < j->count; i++) { free(j->names[i]); if (j->paths) free(j->paths[i]); }
    free(j->names); free(j->paths); free(j->types); free(j);
}
static void zip_stage_update(void *ctx, unsigned files, unsigned total_files, uint64_t bytes, uint64_t total_bytes, const char *name)
{
    struct files_zip_stage_job *j = ctx; uint64_t now = job_now(); int wake = 0;
    pthread_mutex_lock(&j->lock);
    j->files = files; j->total_files = total_files; j->bytes = bytes; j->total_bytes = total_bytes;
    if (name && name[0]) snprintf(j->name, sizeof(j->name), "%s", name);
    if (!j->woke_ns || now - j->woke_ns >= ZIP_STAGE_WAIT_NS) { j->woke_ns = now; wake = 1; }
    pthread_mutex_unlock(&j->lock);
    if (wake) du_wake(j->ui);   /* one wake per 100 ms, never one per chunk */
}
static void zip_stage_member(void *ctx, const char *name, uint64_t size)
{
    struct files_zip_stage_job *j = ctx; (void)name;
    pthread_mutex_lock(&j->lock); j->file_base = j->bytes; j->file_total = size; pthread_mutex_unlock(&j->lock);
}
static int zip_stage_cancelled(void *ctx)
{
    struct files_zip_stage_job *j = ctx; pthread_mutex_lock(&j->lock); int c = j->cancel; pthread_mutex_unlock(&j->lock); return c;
}
static void *zip_stage_thread(void *ctx)
{
    struct files_zip_stage_job *j = ctx;
    const struct files_zip_progress progress = {j, zip_stage_update, zip_stage_cancelled, zip_stage_member};
    uint64_t t0 = mono_ns();
    char **paths = NULL; char *types = NULL;
    int error = j->stage(&j->fs, j->location, j->names, j->count, j->temp, &progress, &paths, &types);
    pthread_mutex_lock(&j->lock);
    j->error = error; j->paths = paths; j->types = types; j->worker_us = (mono_ns() - t0) / 1000u; j->done = 1;
    pthread_mutex_unlock(&j->lock);
    du_wake(j->ui);
    return NULL;
}
/* The copy dialog, after the delay every copy waits and no more often than ZIP_REDRAW_NS (zip_ui.inc). */
static void zip_stage_progress(struct files_app *a, int force)
{
    struct files_zip_stage_job *j = a->zip_stage_job;
    if (!j || (du_dialog_id(a->ui) && du_dialog_id(a->ui) != D_ZIP_STAGE)) return;   /* another dialog owns the window */
    uint64_t now = job_now(), elapsed = now - j->started_ns;
    if (!j->shown && !force && elapsed + PROGRESS_DELAY_SLACK_NS < a->progress_delay_ns) { wake_after(a, a->progress_delay_ns - elapsed); return; }
    if (j->shown && !force && du_dialog_id(a->ui) == D_ZIP_STAGE && now - j->drawn_ns < ZIP_REDRAW_NS) { wake_after(a, ZIP_REDRAW_NS - (now - j->drawn_ns)); return; }
    struct transfer_view *v = &j->view; memset(v, 0, sizeof(*v));
    v->kind = FM_COPY; v->state = FM_RUNNING;
    pthread_mutex_lock(&j->lock);
    v->bytes = j->bytes; v->total = j->total_bytes; v->items = j->files; v->count = j->total_files;
    v->file_total = j->file_total; v->file_bytes = j->bytes > j->file_base ? j->bytes - j->file_base : 0;
    if (v->file_bytes > v->file_total) v->file_bytes = v->file_total;
    /* From: the folder inside the archive, as the archive were a folder ("...\RetroRobaCiuki.zip\DOS\Game 085") */
    if (j->name[0]) snprintf(v->source, sizeof(v->source), "%s/%s", j->archive, j->name);
    else v->preparing = 1;
    pthread_mutex_unlock(&j->lock);
    if (elapsed >= 1000000000ull) v->rate = v->bytes * 1000000000ull / elapsed;
    j->shown = 1; j->drawn_ns = now;
    fm_progress_dialog(a->ui, D_ZIP_STAGE, FM_COPY, j->temp, v, j->started_ns);
    wake_after(a, ZIP_REDRAW_NS);
}
static uint32_t zip_stage_token(void)
{
    static uint32_t counter;
    uint32_t t = ((uint32_t)getpid() << 16) ^ ++counter;
    return t ? t : 1;
}
/* The selected items of the shown compressed folder go to the Temp folder; purpose says where their copies go next.
 * 0, or -errno (-ENOENT: nothing selected; -EBUSY: a request is in flight). */
static int zip_stage_start(struct files_app *a, int purpose, int button)
{
    if (!zip_view(a) || a->loading) return -ENOENT;
    if (!a->zip_stage) return -ENOSYS;
    if (a->zip_stage_job) return -EBUSY;
    struct fm_model *m = &a->model;
    unsigned n = 0;
    for (unsigned i = 0; i < m->count; i++) n += m->entries[i].selected && m->entries[i].shell;
    if (!n) return -ENOENT;
    struct files_zip_stage_job *j = calloc(1, sizeof(*j));
    if (!j || !(j->names = calloc(n, sizeof(*j->names)))) { free(j); return -ENOMEM; }
    for (unsigned i = 0; i < m->count && j->count < n; i++) {
        if (!m->entries[i].selected || !m->entries[i].shell) continue;
        /* a member's entry name is its own name (a path component has no '/', so collect_shell kept it) */
        if (!(j->names[j->count] = strdup(m->entries[i].name))) { zip_stage_free(j); return -ENOMEM; }
        j->count++;
    }
    snprintf(j->location, sizeof(j->location), "%s", m->path);
    snprintf(j->temp, sizeof(j->temp), "%s", profile_temp());
    const char *bar = strchr(j->location + 4, '|');
    size_t al = bar ? (size_t)(bar - j->location - 4) : 0;
    if (al < sizeof(j->archive)) { memcpy(j->archive, j->location + 4, al); j->archive[al] = 0; }
    j->fs = m->fs; j->stage = a->zip_stage; j->ui = a->ui; j->purpose = purpose; j->button = button; j->started_ns = job_now();
    j->token = zip_stage_token();
    int rc = pthread_mutex_init(&j->lock, NULL);
    if (rc) { zip_stage_free(j); return -rc; }
    /* round 3: the clipboard or the drag says "these files" at once (delayed rendering); without it (the clipboard is
     * open elsewhere, the session folder refuses the object) the files go there when ready, as in round 2 */
    if (purpose == ZIP_STAGE_COPY) {
        int e = fm_clipboard_promise(m, j->token);
        if (!e) { j->promise = m->clipboard_promise; files_update(a); }
        else fm_operation_result("copy-clipboard-promise", j->location, e);
    } else if (purpose == ZIP_STAGE_DRAG && a->drag_begin) {
        int e = fm_drag_save_pending(&m->fs, j->token);
        if (!e && !(e = a->drag_begin(a, button == 2 ? 2 : 1, j->count))) j->promise = j->token;
        else { if (!e) (void)fm_drag_withdraw(&m->fs, j->token); fm_operation_result("drag-promise", j->location, e); }
    }
    rc = pthread_create(&j->thread, NULL, zip_stage_thread, j);
    if (rc) {
        if (j->promise && purpose == ZIP_STAGE_COPY) (void)fm_clipboard_withdraw(m);
        if (j->promise && purpose == ZIP_STAGE_DRAG) (void)fm_drag_withdraw(&m->fs, j->token);
        pthread_mutex_destroy(&j->lock); zip_stage_free(j); return -rc;
    }
    a->zip_stage_job = j;
    snprintf(a->note, sizeof(a->note), "%s", _("Extracting..."));
    files_update(a);
    zip_stage_progress(a, 0);
    return 0;
}
static const char *zip_stage_purpose(int purpose)
{ return purpose == ZIP_STAGE_COPY ? "copy" : purpose == ZIP_STAGE_COPY_TO ? "copy-to" : "drag"; }
/* The copies are ready: they go to the clipboard, Copy To or the drag, as a plain folder's selection does. */
static void zip_stage_deliver(struct files_app *a, struct files_zip_stage_job *j)
{
    int e = 0;
    if (j->purpose == ZIP_STAGE_COPY) {
        struct fm_model *m = &a->model;
        if (j->promise && m->clipboard_promise != j->promise) {
            /* a newer copy (here or in another program) replaced the promise: the clipboard is not ours to write */
        } else {
            fm_clipboard_clear(m);
            m->clipboard = j->paths; m->clipboard_count = j->count; m->cut = 0; j->paths = NULL;
            e = j->promise ? fm_clipboard_publish(m) : fm_clipboard_save(m);
            if (e == -ESTALE) { fm_clipboard_clear(m); m->clipboard_sequence = 0; e = 0; }   /* replaced meanwhile: read it again */
            if (e) { fm_operation_result("copy-clipboard", j->location, e); error_box(a, _("Clipboard"), _("The selected files could not be copied to the clipboard."), e); return; }
        }
        files_update(a);
        if (j->paste_pending) paste(a, j->paste);
    } else if (j->purpose == ZIP_STAGE_COPY_TO) {
        struct files_operations *o = operations(a);
        if (!o) { error_box(a, _("Files"), _("Cannot open the file operation:"), -ENOMEM); return; }
        operations_paths_free(o);
        o->paths = j->paths; o->count = j->count; j->paths = NULL; o->action = FILES_COPY_TO;
        /* the folder dialog starts at the folder that holds the archive (a compressed folder takes no files) */
        char initial[FM_PATH] = "/";
        if (fm_parent(initial, j->archive)) snprintf(initial, sizeof(initial), "/");
        struct du_folder_options options = {.title = _("Copy To Folder"), .prompt = _("Select a destination folder:"), .root = "/", .initial = initial,
                                             .lister = operation_list, .lister_ctx = a};
        e = du_folder_dialog(a->ui, D_OP_DEST, &options);
        if (e) { operations_paths_free(o); error_box(a, _("Files"), _("Cannot complete the file operation:"), e); }
    } else if (j->promise) {
        /* round 3: the drag is the desktop's already; the items replace its pending data object (a drag that ended
         * meanwhile left no object of ours: nothing to do) */
        e = fm_drag_publish(&a->model.fs, j->token, j->paths, j->types, j->count);
        if (e && e != -ESTALE) { fm_operation_result("drag", j->location, e); error_box(a, _("Files"), _("Cannot start dragging the selection:"), e); }
    } else if (a->drag_begin) {
        e = fm_drag_save(&a->model.fs, j->paths, j->types, j->count);
        if (e) { fm_operation_result("drag", j->location, e); error_box(a, _("Files"), _("Cannot start dragging the selection:"), e); return; }
        if (!a->drag_begin(a, j->button == 2 ? 2 : 1, j->count)) a->note[0] = 0;
    }
}
/* A cancelled or failed request: its promise goes (the clipboard is emptied, the drag ends). */
static void zip_stage_withdraw(struct files_app *a, struct files_zip_stage_job *j)
{
    if (!j->promise) return;
    if (j->purpose == ZIP_STAGE_COPY && a->model.clipboard_promise == j->promise) { (void)fm_clipboard_withdraw(&a->model); files_update(a); }
    else if (j->purpose == ZIP_STAGE_DRAG) (void)fm_drag_withdraw(&a->model.fs, j->token);
}
static void paste_wait_tick(struct files_app *a);
/* files_service: the request ended, or its dialog is due. */
static void zip_stage_tick(struct files_app *a)
{
    paste_wait_tick(a);
    struct files_zip_stage_job *j = a->zip_stage_job;
    if (!j) return;
    pthread_mutex_lock(&j->lock); int done = j->done; pthread_mutex_unlock(&j->lock);
    if (!done) { zip_stage_progress(a, 0); return; }
    pthread_join(j->thread, NULL); pthread_mutex_destroy(&j->lock);
    a->zip_stage_job = NULL;
    if (du_dialog_id(a->ui) == D_ZIP_STAGE) du_dialog_close(a->ui);
    if (!strcmp(a->note, _("Extracting..."))) a->note[0] = 0;
    fprintf(stderr, "[files] zip-stage pid=%u purpose=%s items=%u error=%d worker_us=%llu files=%u bytes=%llu promise=%d shown=%d\n",
            (unsigned)getpid(), zip_stage_purpose(j->purpose), j->count, -j->error, (unsigned long long)j->worker_us, j->files,
            (unsigned long long)j->bytes, !!j->promise, j->shown);
    if (j->error) { zip_stage_withdraw(a, j); if (j->error != -ECANCELED) zip_error_box(a, j->error); }
    else zip_stage_deliver(a, j);
    files_update(a);
    zip_stage_free(j);
}
/* dialog_result: Cancel in the copy dialog stops the request; the dialog stays until the thread has ended. */
static int zip_stage_dialog_result(struct files_app *a, const struct du_event *e)
{
    if (e->id != D_ZIP_STAGE) return 0;
    struct files_zip_stage_job *j = a->zip_stage_job;
    if (j) { pthread_mutex_lock(&j->lock); j->cancel = 1; pthread_mutex_unlock(&j->lock); zip_stage_progress(a, 1); }
    return 1;
}
/* files_destroy: a request in flight is cancelled and ends before the window's state goes (its partial copy goes). */
static void zip_stage_stop(struct files_app *a)
{
    struct files_zip_stage_job *j = a->zip_stage_job;
    if (!j) return;
    pthread_mutex_lock(&j->lock); j->cancel = 1; pthread_mutex_unlock(&j->lock);
    pthread_join(j->thread, NULL); pthread_mutex_destroy(&j->lock);
    if (j->error) zip_stage_withdraw(a, j);
    else if (j->purpose == ZIP_STAGE_DRAG && j->promise) (void)fm_drag_publish(&a->model.fs, j->token, j->paths, j->types, j->count);
    a->zip_stage_job = NULL; zip_stage_free(j);
}
/* command(): Copy and Copy To in a compressed folder (1: handled). */
static int zip_stage_command(struct files_app *a, int id)
{
    if ((id != C_COPY && id != FILES_COPY_TO) || !zip_view(a)) return 0;
    if (a->loading || a->job_active || du_dialog_id(a->ui)) return 1;
    int e = zip_stage_start(a, id == C_COPY ? ZIP_STAGE_COPY : ZIP_STAGE_COPY_TO, 0);
    if (e && e != -ENOENT && e != -EBUSY) zip_error_box(a, e);
    return 1;
}
/* paste(): a Paste asked for while this window prepares a Copy waits for it (1: deferred). */
static int zip_stage_paste(struct files_app *a, const char *destination)
{
    struct files_zip_stage_job *j = a->zip_stage_job;
    if (!j || j->purpose != ZIP_STAGE_COPY || !destination) return 0;
    j->paste_pending = 1; snprintf(j->paste, sizeof(j->paste), "%s", destination);
    return 1;
}
/* round 3: the clipboard holds another window's promise (fm_clipboard_load answered -EINPROGRESS): this Paste waits
 * for its files, as a Paste of a delayed-rendered format waits for the owner's rendering. kind: PASTE_WAIT_CLIPBOARD
 * (the clipboard's copy or move), PASTE_WAIT_COPY or PASTE_WAIT_MOVE (a clipboard drop). A later Paste replaces it. */
static void paste_wait_start(struct files_app *a, const char *destination, int kind)
{
    snprintf(a->paste_wait, sizeof(a->paste_wait), "%s", destination); a->paste_wait_kind = kind;
    snprintf(a->note, sizeof(a->note), "%s", _("Extracting..."));
    files_update(a);
    wake_after(a, ZIP_STAGE_WAIT_NS);
    fprintf(stderr, "[files] paste-wait pid=%u state=start\n", (unsigned)getpid());
}
static void paste_wait_tick(struct files_app *a)
{
    if (!a->paste_wait[0]) return;
    if (a->loading || a->job_active || du_dialog_id(a->ui)) { wake_after(a, ZIP_STAGE_WAIT_NS); return; }
    int r = fm_clipboard_load(&a->model);
    if (r == -EINPROGRESS) { wake_after(a, ZIP_STAGE_WAIT_NS); return; }
    char destination[FM_PATH]; snprintf(destination, sizeof(destination), "%s", a->paste_wait);
    int kind = a->paste_wait_kind; a->paste_wait[0] = 0;
    if (!strcmp(a->note, _("Extracting..."))) a->note[0] = 0;
    fprintf(stderr, "[files] paste-wait pid=%u state=end error=%d items=%u\n", (unsigned)getpid(), -r, a->model.clipboard_count);
    files_update(a);
    if (r) { fm_operation_result("paste", destination, r); error_box(a, _("Clipboard"), _("The file clipboard could not be read."), r); return; }
    if (!a->model.clipboard_count) return;   /* the copy was cancelled: nothing to paste */
    enum fm_job_kind job = kind == PASTE_WAIT_COPY ? FM_COPY : kind == PASTE_WAIT_MOVE ? FM_MOVE : a->model.cut ? FM_MOVE : FM_COPY;
    start_job(a, job, a->model.clipboard, a->model.clipboard_count, destination);
}
