/* SPDX-License-Identifier: MIT. fx-explorerperf round 2: Copy, Copy To and drag out of a compressed folder.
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
 * navigation (Ctrl+C, then a click on the destination folder) must not cancel it. One request at a time; the status
 * bar says "Extracting..." meanwhile. A Paste in this window while a Copy is being prepared pastes once it is ready.
 * A drag starts when its copies are ready; the desktop starts it only if the button is still held (client.c
 * DESK_DRAG_BEGIN), as a drag released before it began is no drag. Record, one stderr line per request:
 *   [files] zip-stage pid=<pid> purpose=<copy|copy-to|drag> items=<n> error=<e> worker_us=<us> */
enum { ZIP_STAGE_COPY = 1, ZIP_STAGE_COPY_TO, ZIP_STAGE_DRAG };
struct files_zip_stage_job {
    pthread_t thread;
    pthread_mutex_t lock;
    int done, error;                     /* worker-published, under lock */
    struct fm_vfs fs;
    int (*stage)(const struct fm_vfs *, const char *, char *const *, unsigned, const char *, char ***, char **);
    char location[FM_PATH], temp[FM_PATH];
    char **names; unsigned count;
    char **paths; char *types;           /* the worker's result, valid once done */
    struct du_ui *ui;
    uint64_t started_ns, worker_us;
    int purpose, button;                 /* UI-owned */
    int paste_pending; char paste[FM_PATH];
};
static int zip_view(const struct files_app *a) { return !strncmp(a->model.path, "zip:/", 5) && strchr(a->model.path + 4, '|'); }
static void zip_stage_free(struct files_zip_stage_job *j)
{
    for (unsigned i = 0; i < j->count; i++) { free(j->names[i]); if (j->paths) free(j->paths[i]); }
    free(j->names); free(j->paths); free(j->types); free(j);
}
static void *zip_stage_thread(void *ctx)
{
    struct files_zip_stage_job *j = ctx;
    uint64_t t0 = mono_ns();
    char **paths = NULL; char *types = NULL;
    int error = j->stage(&j->fs, j->location, j->names, j->count, j->temp, &paths, &types);
    pthread_mutex_lock(&j->lock);
    j->error = error; j->paths = paths; j->types = types; j->worker_us = (mono_ns() - t0) / 1000u; j->done = 1;
    pthread_mutex_unlock(&j->lock);
    du_wake(j->ui);
    return NULL;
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
    j->fs = m->fs; j->stage = a->zip_stage; j->ui = a->ui; j->purpose = purpose; j->button = button; j->started_ns = mono_ns();
    int rc = pthread_mutex_init(&j->lock, NULL);
    if (rc) { zip_stage_free(j); return -rc; }
    rc = pthread_create(&j->thread, NULL, zip_stage_thread, j);
    if (rc) { pthread_mutex_destroy(&j->lock); zip_stage_free(j); return -rc; }
    a->zip_stage_job = j;
    snprintf(a->note, sizeof(a->note), "%s", _("Extracting..."));
    files_update(a);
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
        fm_clipboard_clear(m);
        m->clipboard = j->paths; m->clipboard_count = j->count; m->cut = 0; j->paths = NULL;
        e = fm_clipboard_save(m);
        if (e) { fm_operation_result("copy-clipboard", j->location, e); error_box(a, _("Clipboard"), _("The selected files could not be copied to the clipboard."), e); return; }
        files_update(a);
        if (j->paste_pending) paste(a, j->paste);
    } else if (j->purpose == ZIP_STAGE_COPY_TO) {
        struct files_operations *o = operations(a);
        if (!o) { error_box(a, _("Files"), _("Cannot open the file operation:"), -ENOMEM); return; }
        operations_paths_free(o);
        o->paths = j->paths; o->count = j->count; j->paths = NULL; o->action = FILES_COPY_TO;
        /* the folder dialog starts at the folder that holds the archive (a compressed folder takes no files) */
        char initial[FM_PATH] = "/"; const char *bar = strchr(j->location + 4, '|');
        if (bar && (size_t)(bar - j->location - 4) < sizeof(initial)) {
            char archive[FM_PATH]; memcpy(archive, j->location + 4, (size_t)(bar - j->location - 4)); archive[bar - j->location - 4] = 0;
            if (fm_parent(initial, archive)) snprintf(initial, sizeof(initial), "/");
        }
        struct du_folder_options options = {.title = _("Copy To Folder"), .prompt = _("Select a destination folder:"), .root = "/", .initial = initial,
                                             .lister = operation_list, .lister_ctx = a};
        e = du_folder_dialog(a->ui, D_OP_DEST, &options);
        if (e) { operations_paths_free(o); error_box(a, _("Files"), _("Cannot complete the file operation:"), e); }
    } else if (a->drag_begin) {
        e = fm_drag_save(&a->model.fs, j->paths, j->types, j->count);
        if (e) { fm_operation_result("drag", j->location, e); error_box(a, _("Files"), _("Cannot start dragging the selection:"), e); return; }
        if (!a->drag_begin(a, j->button == 2 ? 2 : 1, j->count)) a->note[0] = 0;
    }
}
/* files_service: the request ended. */
static void zip_stage_tick(struct files_app *a)
{
    struct files_zip_stage_job *j = a->zip_stage_job;
    if (!j) return;
    pthread_mutex_lock(&j->lock); int done = j->done; pthread_mutex_unlock(&j->lock);
    if (!done) return;
    pthread_join(j->thread, NULL); pthread_mutex_destroy(&j->lock);
    a->zip_stage_job = NULL;
    if (!strcmp(a->note, _("Extracting..."))) a->note[0] = 0;
    fprintf(stderr, "[files] zip-stage pid=%u purpose=%s items=%u error=%d worker_us=%llu\n", (unsigned)getpid(), zip_stage_purpose(j->purpose),
            j->count, -j->error, (unsigned long long)j->worker_us);
    if (j->error) zip_error_box(a, j->error);
    else zip_stage_deliver(a, j);
    files_update(a);
    zip_stage_free(j);
}
/* files_destroy: a request in flight ends before the window's state goes (its copies stay in Temp). */
static void zip_stage_stop(struct files_app *a)
{
    struct files_zip_stage_job *j = a->zip_stage_job;
    if (!j) return;
    pthread_join(j->thread, NULL); pthread_mutex_destroy(&j->lock);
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
