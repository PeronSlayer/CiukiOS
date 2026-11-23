/* fx-ntfswrite round 3: the Compress attribute of a file's or folder's
 * Properties (Windows XP: General > Advanced... > "Compress contents to save
 * disk space"; Windows 98 had no NTFS writes, so XP is the reference).
 * SPDX-License-Identifier: MIT
 *
 * The sheet shows the check box on volumes that compress
 * (CIUKI_FILE_INFO_COMPRESSIBLE: writable NTFS with clusters of 4 KB at
 * most). For a folder, Windows XP then asks (Confirm Attribute Changes, KB
 * 326549) whether the change applies to the folder only or to its subfolders
 * and files as well, the second being the default. fx-nestdlg: that is a
 * modal dialog owned by the sheet (it replaced fx-ntfswrite's second check
 * box); Cancel returns to the sheet with nothing applied, OK applies the
 * sheet's changes with the choice. Applying runs on a worker thread, never on
 * the window's thread: converting a large file takes as long as rewriting it.
 *
 * fx-ntfswrite round 4 (lead decision 4): Windows XP's "Applying
 * attributes..." window, after the Confirm Attribute Changes answer. The
 * worker converts each object in bounded steps (system call 98,
 * CIUKI_FILE_INFO_COMPRESSION_STEP: in place and power-cut safe in the NTFS
 * engine); a first pass over the selection counts the bytes the progress bar
 * spans, the second converts, and the window shows the object being
 * converted and the bar. Cancel stops at the next step boundary (a
 * compression unit boundary): units already converted stay converted and
 * every object's compressed flag tells its real state (a compression marks a
 * file at its first step, an uncompression clears the mark at its last). The
 * window opens once the work has run for COMPRESS_SHOW_MS, so a small file
 * does not flash it; the folder view refreshes when the work ends and the
 * first error is reported then (the worker goes on with the other objects,
 * as COMPACT /I). */
#define PROPERTY_COMPRESS 428
#define PROPERTY_COMPRESS_SLOT 33u
#define D_CONFIRM_ATTRIBUTES 429                 /* fx-nestdlg: the dialog, reported through on_result */
#define CONFIRM_THIS_ONLY 430
#define CONFIRM_RECURSIVE 431
#define COMPRESS_DEPTH 32
#define D_COMPRESS_PROGRESS 433
#define COMPRESS_SHOW_MS 400u
struct files_compress {
    pthread_t thread;
    pthread_mutex_t lock;
    struct fm_vfs fs;
    int (*step)(const char *, struct ciuki_compression_step *);
    char **paths; unsigned count;
    int on, recurse;
    uint64_t started_ms;
    /* Under lock. */
    int stop, done, error, cancelled, counting;
    unsigned items;
    uint64_t total, finished;     /* progress weights: bytes, at least 1 per object */
    uint64_t weight, position, span; /* the object being converted: its weight and step position of span */
    char current[FM_PATH];        /* the object being counted or converted */
    char failed[FM_PATH];         /* the first object that failed */
    struct du_ui *ui;
};
static uint64_t compress_now_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static void compress_note_error(struct files_compress *c, int e, const char *path)
{
    pthread_mutex_lock(&c->lock);
    if (e && !c->error) { c->error = e; snprintf(c->failed, sizeof(c->failed), "%s", path); }
    pthread_mutex_unlock(&c->lock);
}
/* One object to the requested state, step by step; 1 when the work stops. */
static int compress_one(struct files_compress *c, const char *path, uint64_t weight)
{
    pthread_mutex_lock(&c->lock);
    snprintf(c->current, sizeof(c->current), "%s", path);
    c->weight = weight; c->position = c->span = 0;
    int stop = c->stop;
    pthread_mutex_unlock(&c->lock);
    du_wake(c->ui);
    struct ciuki_compression_step st = {.flags = c->on ? CIUKI_COMPRESSION_STEP_COMPRESS : 0u};
    int e = 0; unsigned stalled = 0;
    while (!stop) {
        uint64_t before = st.position;
        e = c->step(path, &st);
        if (e || (st.state & CIUKI_COMPRESSION_STEP_DONE)) break;
        stalled = st.position > before ? 0 : stalled + 1;
        if (stalled > 2) { e = -EIO; break; }
        pthread_mutex_lock(&c->lock);
        c->position = st.position; c->span = st.total; stop = c->stop;
        pthread_mutex_unlock(&c->lock);
        du_wake(c->ui);
    }
    compress_note_error(c, e, path);
    pthread_mutex_lock(&c->lock);
    if (!stop) { c->items++; c->finished += weight; }
    c->position = c->span = 0; stop = c->stop;
    pthread_mutex_unlock(&c->lock);
    du_wake(c->ui);
    return stop;
}
static uint64_t compress_weight(const struct fm_meta *m) { return m->type == FM_DIR || !m->size ? 1u : m->size; }
struct compress_names { char **v; unsigned count, cap; uint8_t *dir; uint64_t *weight; };
static int compress_collect(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct compress_names *l = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (l->count == l->cap) {
        unsigned cap = l->cap ? l->cap * 2 : 32;
        char **v = realloc(l->v, cap * sizeof(*v)); if (!v) return -ENOMEM; l->v = v;
        uint8_t *d = realloc(l->dir, cap); if (!d) return -ENOMEM; l->dir = d;
        uint64_t *w = realloc(l->weight, cap * sizeof(*w)); if (!w) return -ENOMEM; l->weight = w;
        l->cap = cap;
    }
    char *s = malloc(strlen(name) + 1); if (!s) return -ENOMEM;
    strcpy(s, name); l->dir[l->count] = meta->type == FM_DIR; l->weight[l->count] = compress_weight(meta);
    l->v[l->count++] = s; return 0;
}
/* Every object below folder (files, and each subfolder before its
 * contents): counted (the first pass) or converted. */
static int compress_tree(struct files_compress *c, const char *folder, int depth, int counting)
{
    struct compress_names l = {0};
    if (counting) {
        pthread_mutex_lock(&c->lock); snprintf(c->current, sizeof(c->current), "%s", folder); pthread_mutex_unlock(&c->lock);
        du_wake(c->ui);
    }
    int e = c->fs.list(c->fs.ctx, folder, FM_LIST_METADATA, compress_collect, &l), stop = 0;
    char *path = malloc(FM_PATH);
    if (!path) e = -ENOMEM;
    for (unsigned i = 0; !e && !stop && i < l.count; i++) {
        if (fm_hidden(folder, l.v[i]) || fm_join(path, folder, l.v[i])) continue;
        if (counting) {
            pthread_mutex_lock(&c->lock); c->total += l.weight[i]; stop = c->stop; pthread_mutex_unlock(&c->lock);
        } else stop = compress_one(c, path, l.weight[i]);
        if (!stop && l.dir[i] && depth < COMPRESS_DEPTH) stop = compress_tree(c, path, depth + 1, counting);
    }
    if (e && !counting) compress_note_error(c, e, folder);
    for (unsigned i = 0; i < l.count; i++) free(l.v[i]);
    free(l.v); free(l.dir); free(l.weight); free(path);
    return stop;
}
static void *compress_run(void *arg)
{
    struct files_compress *c = arg; int stop = 0;
    uint64_t *weight = calloc(c->count ? c->count : 1, sizeof(*weight));
    uint8_t *dir = calloc(c->count ? c->count : 1, 1);
    if (!weight || !dir) { compress_note_error(c, -ENOMEM, c->paths[0]); stop = 1; }
    /* Pass 1: what the bar spans. */
    for (unsigned k = 0; !stop && k < c->count; k++) {
        struct fm_meta meta;
        weight[k] = 1;
        if (!c->fs.stat_path(c->fs.ctx, c->paths[k], &meta)) { weight[k] = compress_weight(&meta); dir[k] = meta.type == FM_DIR; }
        pthread_mutex_lock(&c->lock); c->total += weight[k]; stop = c->stop; pthread_mutex_unlock(&c->lock);
        if (!stop && c->recurse && dir[k]) stop = compress_tree(c, c->paths[k], 0, 1);
    }
    pthread_mutex_lock(&c->lock); c->counting = 0; pthread_mutex_unlock(&c->lock);
    /* Pass 2: the conversion. */
    for (unsigned k = 0; !stop && k < c->count; k++) {
        stop = compress_one(c, c->paths[k], weight[k]);
        if (!stop && c->recurse && dir[k]) stop = compress_tree(c, c->paths[k], 0, 0);
    }
    free(weight); free(dir);
    pthread_mutex_lock(&c->lock); c->done = 1; pthread_mutex_unlock(&c->lock);
    du_wake(c->ui);
    return NULL;
}
static void compress_free(struct files_compress *c)
{
    for (unsigned k = 0; k < c->count; k++) free(c->paths[k]);
    free(c->paths); pthread_mutex_destroy(&c->lock); free(c);
}
/* Starts the worker on the sheet's items; -EBUSY while another runs. */
static int compress_start(struct files_app *a, int on, int recurse)
{
    if (a->compress) return -EBUSY;
    struct files_compress *c = calloc(1, sizeof(*c));
    if (!c) return -ENOMEM;
    c->paths = calloc(a->job.count ? a->job.count : 1, sizeof(*c->paths));
    if (!c->paths || pthread_mutex_init(&c->lock, NULL)) { free(c->paths); free(c); return -ENOMEM; }
    for (unsigned k = 0; k < a->job.count; k++) {
        c->paths[k] = malloc(strlen(a->job.sources[k]) + 1);
        if (!c->paths[k]) { compress_free(c); return -ENOMEM; }
        strcpy(c->paths[k], a->job.sources[k]); c->count = k + 1;
    }
    if (!c->count) { compress_free(c); return -EINVAL; }
    c->fs = a->model.fs; c->step = a->compression_step; c->on = on; c->recurse = recurse; c->ui = a->ui;
    c->counting = 1; c->started_ms = compress_now_ms();
    snprintf(c->current, sizeof(c->current), "%s", c->paths[0]);
    if (pthread_create(&c->thread, NULL, compress_run, c)) { compress_free(c); return -EAGAIN; }
    a->compress = c;
    return 0;
}
/* The path as Explorer shows it, its middle elided past 52 characters. */
static void compress_shown(char *out, size_t n, const char *path)
{
    char shown[FM_PATH];
    if (fm_display_path(shown, path)) snprintf(shown, sizeof(shown), "%s", path);
    size_t len = strlen(shown);
    if (len <= 52) { snprintf(out, n, "%s", shown); return; }
    const char *tail = shown + len - 45, *cut = strchr(tail, '\\');
    if (cut && cut[1]) tail = cut;
    snprintf(out, n, "%.3s...%s", shown, tail);
}
/* The "Applying attributes..." window: the object and the bar (0-1000). */
static void compress_window(struct files_app *a, struct files_compress *c)
{
    pthread_mutex_lock(&c->lock);
    uint64_t total = c->total, finished = c->finished, weight = c->weight, position = c->position, span = c->span;
    int cancelled = c->cancelled, counting = c->counting;
    char current[FM_PATH]; snprintf(current, sizeof(current), "%s", c->current);
    pthread_mutex_unlock(&c->lock);
    int id = du_dialog_id(a->ui);
    if (id != D_COMPRESS_PROGRESS) {
        if (compress_now_ms() - c->started_ms < COMPRESS_SHOW_MS) return;
        if (id && id != D_PROPERTIES) return;          /* another window first */
        if (id == D_PROPERTIES) {                       /* Apply: over the sheet */
            if (du_dialog_depth(a->ui) >= DU_DIALOG_DEPTH) return;   /* fx-nestdlg: it would be refused (a beep a turn) */
            du_dialog_nest(a->ui);
        }
    }
    char text[FM_PATH + 64], shown[FM_PATH];
    if (cancelled) snprintf(text, sizeof(text), "%s", _("Cancelling..."));
    else { compress_shown(shown, sizeof(shown), current); snprintf(text, sizeof(text), _("Applying attributes to:\n%s"), shown); }
    uint64_t per = span ? (position < span ? position : span) * 1000u / span : 0;   /* of the object, 0-1000 */
    uint64_t done = finished + weight / 1000u * per + weight % 1000u * per / 1000u;
    unsigned value = total && !counting ? (unsigned)((done < total ? done : total) * 1000u / total) : 0;
    if (du_progress(a->ui, D_COMPRESS_PROGRESS, _("Applying attributes..."), text, value, total && !counting ? 1000u : 0u) < 0) return;
    a->ui->dialog.items[0].disabled = cancelled != 0;
}
/* The window's tick: progress while the worker runs; once it ends it is
 * joined, its window closed, the view refreshed and its first error shown
 * (none after Cancel, as Windows). */
static void compress_service(struct files_app *a)
{
    struct files_compress *c = a->compress;
    if (!c) return;
    pthread_mutex_lock(&c->lock); int done = c->done, cancelled = c->cancelled; pthread_mutex_unlock(&c->lock);
    if (!done) { compress_window(a, c); return; }
    pthread_join(c->thread, NULL);
    a->compress = NULL;
    if (du_dialog_id(a->ui) == D_COMPRESS_PROGRESS) du_dialog_close(a->ui);
    fm_operation_result("compress", c->error ? c->failed : c->paths[0], cancelled ? -ECANCELED : c->error);
    if (c->error && !cancelled) {
        char shown[FM_PATH], text[FM_PATH + 64];
        if (fm_display_path(shown, c->failed)) snprintf(shown, sizeof(shown), "%s", c->failed);
        snprintf(text, sizeof(text), _("An error occurred applying attributes to %.200s"), shown);
        error_box(a, _("Error Applying Attributes"), text, c->error);
    }
    compress_free(c);
    scan_submit(a, SCAN_REFRESH, NULL, 0);
}
/* Cancel in the window: the worker stops at its next step boundary. */
static void compress_cancel(struct files_app *a)
{
    struct files_compress *c = a->compress;
    if (!c) return;
    pthread_mutex_lock(&c->lock); c->stop = 1; c->cancelled = 1; pthread_mutex_unlock(&c->lock);
    compress_window(a, c);   /* "Cancelling..." until the step in progress ends */
}
/* Window teardown: the worker is asked to stop after its current step. */
static void compress_stop(struct files_app *a)
{
    struct files_compress *c = a->compress;
    if (!c) return;
    pthread_mutex_lock(&c->lock); c->stop = 1; pthread_mutex_unlock(&c->lock);
    pthread_join(c->thread, NULL);
    a->compress = NULL; compress_free(c);
}

/* fx-nestdlg: Confirm Attribute Changes (Windows XP, KB 326549: "Apply
 * changes to this folder only" / "Apply changes to this folder, subfolders
 * and files"), opened from the sheet's accept callback, so libdeskui stacks
 * it on the sheet as a window owned by the sheet. */
static int property_accept(struct du_ui *u,int button,void *ctx);
static int confirm_attributes_accept(struct du_ui *u, int button, void *ctx)
{
    struct files_app *a = ctx;
    if (button == 0) a->property_compress_recurse = u->dialog.items[5].value == 1;
    return 0;
}
static void confirm_attributes_result(struct du_ui *u, int index, const char *text, void *ctx)
{
    (void)text; struct files_app *a = ctx;
    if (index != 0 || !u->dialog.sheet || du_dialog_id(u) != D_PROPERTIES) return;   /* Cancel: back to the sheet, nothing applied */
    int button = a->property_confirm_button;
    a->property_compress_confirmed = 1;
    int keep = property_accept(u, button, a);
    a->property_compress_confirmed = 0;
    if (!keep && u->dialog.sheet && du_dialog_id(u) == D_PROPERTIES) du_dialog_finish(u, button, "");
}
/* 1: the sheet's Compress change on a selection with a folder waits for the
 * dialog (opened here, on the sheet); 0: nothing to confirm. */
static int confirm_attributes(struct files_app *a, struct du_ui *u, int button)
{
    if (a->property_compress_confirmed || !a->property_compress_folders || a->property_compress < 0 || !a->compression_step ||
        u->dialog.count <= PROPERTY_COMPRESS_SLOT || u->dialog.items[PROPERTY_COMPRESS_SLOT].id != PROPERTY_COMPRESS) return 0;
    int value = u->dialog.items[PROPERTY_COMPRESS_SLOT].value;
    if (value == 2 || value == a->property_compress) return 0;
    char text[DU_DIALOG_TEXT];
    snprintf(text, sizeof(text), _("You have chosen to make the following attribute changes:\n\n        %s\n\n"
             "Do you want to apply this change to this folder only, or do you\nwant to apply it to all subfolders and files as well?"),
             value == 1 ? _("compress") : _("uncompress"));
    static const char *const buttons[] = {N_("OK"), N_("Cancel")};
    const char *shown[2] = {_(buttons[0]), _(buttons[1])};
    /* Refused (fx-nestdlg round 2: the sheet sits at full depth): the beep
     * was the answer; the sheet stays open with nothing applied (Cancel). */
    if (du_form_dialog(u, D_CONFIRM_ATTRIBUTES, _("Confirm Attribute Changes"), text, 470, 250, shown, 2, 1) < 0) return 1;
    if (du_dialog_id(u) != D_CONFIRM_ATTRIBUTES) return 0;
    struct du_dialog *d = &u->dialog;
    d->accept = confirm_attributes_accept; d->accept_ctx = a;
    d->on_result = confirm_attributes_result; d->result_ctx = a;
    struct du_widget *w = du_property_control(u, 4, DU_RADIO, CONFIRM_THIS_ONLY, (struct du_rect){24, 112, 420, 22},
                                              C_("dialog:files-confirm-attributes", "Apply changes to this folder &only"));
    w->total = D_CONFIRM_ATTRIBUTES; w->value = 0;
    w = du_property_control(u, 5, DU_RADIO, CONFIRM_RECURSIVE, (struct du_rect){24, 138, 420, 22},
                            C_("dialog:files-confirm-attributes", "Apply changes to this folder, &subfolders and files"));
    w->total = D_CONFIRM_ATTRIBUTES; w->value = 1;
    d->focus = 5;
    a->property_confirm_button = button;
    return 1;
}
