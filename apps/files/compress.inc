/* fx-ntfswrite round 3: the Compress attribute of a file's or folder's
 * Properties (Windows XP: General > Advanced... > "Compress contents to save
 * disk space"; Windows 98 had no NTFS writes, so XP is the reference).
 * SPDX-License-Identifier: MIT
 *
 * The sheet shows the check box on volumes that compress
 * (CIUKI_FILE_INFO_COMPRESSIBLE: writable NTFS with clusters of 4 KB at
 * most). For a folder, Windows XP then asks (Confirm Attribute Changes)
 * whether the change applies to the folder only or to its subfolders and
 * files as well, the second being the default; libdeskui shows one dialog at
 * a time, so the sheet carries that choice as a second check box under the
 * first, checked by default. Applying runs on a worker thread, never on the
 * window's thread: converting a large file takes as long as rewriting it
 * (system call 98, CIUKI_FILE_INFO_COMPRESSION: in place and power-cut safe
 * in the NTFS engine). The folder view refreshes when it ends; the first
 * error is reported then (the worker goes on with the other items, as
 * COMPACT /I). */
#define PROPERTY_COMPRESS 428
#define PROPERTY_COMPRESS_SLOT 33u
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
