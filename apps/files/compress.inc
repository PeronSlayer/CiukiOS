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
 * sheet's changes with the choice. Applying runs on a worker thread, never on the
 * window's thread: converting a large file takes as long as rewriting it
 * (system call 98, CIUKI_FILE_INFO_COMPRESSION: in place and power-cut safe
 * in the NTFS engine). The folder view refreshes when it ends; the first
 * error is reported then (the worker goes on with the other items, as
 * COMPACT /I). */
#define PROPERTY_COMPRESS 428
#define PROPERTY_COMPRESS_SLOT 33u
#define D_CONFIRM_ATTRIBUTES 429                 /* fx-nestdlg: the dialog, reported through on_result */
#define CONFIRM_THIS_ONLY 430
#define CONFIRM_RECURSIVE 431
#define COMPRESS_DEPTH 32
struct files_compress {
    pthread_t thread;
    pthread_mutex_t lock;
    struct fm_vfs fs;
    int (*set)(const char *, int, int);
    char **paths; unsigned count;
    int on, recurse;
    int stop, done, error;        /* under lock */
    unsigned items;               /* under lock */
    char failed[FM_PATH];         /* the first item that failed */
    struct du_ui *ui;
};
static int compress_one(struct files_compress *c, const char *path)
{
    int e = c->set(path, c->on, 0);
    pthread_mutex_lock(&c->lock);
    c->items++;
    if (e && !c->error) { c->error = e; snprintf(c->failed, sizeof(c->failed), "%s", path); }
    int stop = c->stop;
    pthread_mutex_unlock(&c->lock);
    return stop;
}
struct compress_names { char **v; unsigned count, cap; uint8_t *dir; };
static int compress_collect(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct compress_names *l = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (l->count == l->cap) {
        unsigned cap = l->cap ? l->cap * 2 : 32;
        char **v = realloc(l->v, cap * sizeof(*v)); if (!v) return -ENOMEM; l->v = v;
        uint8_t *d = realloc(l->dir, cap); if (!d) return -ENOMEM; l->dir = d;
        l->cap = cap;
    }
    char *s = malloc(strlen(name) + 1); if (!s) return -ENOMEM;
    strcpy(s, name); l->dir[l->count] = meta->type == FM_DIR; l->v[l->count++] = s; return 0;
}
/* Every item below folder (files, and each subfolder before its contents). */
static int compress_tree(struct files_compress *c, const char *folder, int depth)
{
    struct compress_names l = {0};
    int e = c->fs.list(c->fs.ctx, folder, FM_LIST_METADATA, compress_collect, &l), stop = 0;
    char *path = malloc(FM_PATH);
    if (!path) e = -ENOMEM;
    for (unsigned i = 0; !e && !stop && i < l.count; i++) {
        if (fm_hidden(folder, l.v[i]) || fm_join(path, folder, l.v[i])) continue;
        stop = compress_one(c, path);
        if (!stop && l.dir[i] && depth < COMPRESS_DEPTH) stop = compress_tree(c, path, depth + 1);
    }
    if (e) {
        pthread_mutex_lock(&c->lock);
        if (!c->error) { c->error = e; snprintf(c->failed, sizeof(c->failed), "%s", folder); }
        pthread_mutex_unlock(&c->lock);
    }
    for (unsigned i = 0; i < l.count; i++) free(l.v[i]);
    free(l.v); free(l.dir); free(path);
    return stop;
}
static void *compress_run(void *arg)
{
    struct files_compress *c = arg; int stop = 0;
    for (unsigned k = 0; !stop && k < c->count; k++) {
        stop = compress_one(c, c->paths[k]);
        struct fm_meta meta;
        if (!stop && c->recurse && !c->fs.stat_path(c->fs.ctx, c->paths[k], &meta) && meta.type == FM_DIR)
            stop = compress_tree(c, c->paths[k], 0);
    }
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
    c->fs = a->model.fs; c->set = a->set_compression; c->on = on; c->recurse = recurse; c->ui = a->ui;
    if (pthread_create(&c->thread, NULL, compress_run, c)) { compress_free(c); return -EAGAIN; }
    a->compress = c;
    return 0;
}
/* The window's tick: a finished worker is joined, the view refreshed and
 * its first error shown. */
static void compress_service(struct files_app *a)
{
    struct files_compress *c = a->compress;
    if (!c) return;
    pthread_mutex_lock(&c->lock); int done = c->done; pthread_mutex_unlock(&c->lock);
    if (!done) return;
    pthread_join(c->thread, NULL);
    a->compress = NULL;
    fm_operation_result("compress", c->error ? c->failed : c->paths[0], c->error);
    if (c->error) {
        char shown[FM_PATH], text[FM_PATH + 64];
        if (fm_display_path(shown, c->failed)) snprintf(shown, sizeof(shown), "%s", c->failed);
        snprintf(text, sizeof(text), _("An error occurred applying attributes to %.200s"), shown);
        error_box(a, _("Error Applying Attributes"), text, c->error);
    }
    compress_free(c);
    scan_submit(a, SCAN_REFRESH, NULL, 0);
}
/* Window teardown: the worker is asked to stop after its current item. */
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
    if (a->property_compress_confirmed || !a->property_compress_folders || a->property_compress < 0 || !a->set_compression ||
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
