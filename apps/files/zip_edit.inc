/* SPDX-License-Identifier: MIT. fx-explorerperf round 5: compressed (zipped) folders are writable, as Windows XP's.
 *
 * Lead decision 1 (round 5): follow Windows XP. Microsoft KB 306531 (How to manage compressed (zipped) folders in
 * Windows XP): "Moving files and folders to or from compressed folders works the same as with normal uncompressed
 * folders"; "A file that is moved from a compressed folder is automatically uncompressed". A compressed folder's
 * window therefore takes what a folder's takes: Delete (a confirmation, then the members are removed: an archive has
 * no Recycle Bin, so the wording is the permanent delete's), Rename (F2, in place), New > Folder (created and named in
 * place), Paste and a drop (the files are compressed into the shown folder of the archive; a Cut or a Shift-drag
 * moves them in), Cut and a Shift-drag out (the copies are extracted as for a Copy, round 2; the members go once the
 * target has taken the copies: delete-on-paste below), a drop on a .zip file's icon (added to its root), Send To >
 * Compressed (zipped) Folder (a new archive beside the selection, named after its first item: "the new compressed
 * folder is created in the same location", PCstats, Windows XP tips, tip 23) and File > New > Compressed (zipped)
 * Folder (the registry's ShellNew Data, apps/w32srv/defaults.c). Every change runs files_zip_update (zip_write.inc) on
 * a thread of its own with the standard progress dialog (after the delay every copy waits) and Cancel; the archive is
 * rewritten to a temporary file beside it and replaced only when complete, so a Cancel, a full disk or a power cut
 * leaves it as it was. One change at a time per window.
 *
 * Delete-on-paste (Microsoft Learn, Handling Shell Data Transfer Scenarios, "Delete-on-paste" and "Optimized and
 * unoptimized move": the target copies the data and the source deletes the originals once told the move was made):
 * a Cut or a Shift-drag out of an archive hands the target extracted copies in Temp; the target's move takes them
 * away. Their disappearance is the notification here: the window that made them watches them every
 * ZIP_WATCH_NS and removes the members whose copies the target took (one rewrite once nothing changed for one
 * period). A target that only copies leaves the copies, and the members stay, as Windows leaves them.
 *
 * Round 6 (lead decisions, 2026-11-30): the replace question is Explorer's, for each item that clashes, asked during
 * the change (Yes, Yes to All, No, Cancel; zip_ui.inc's worker question); the delete question uses Windows' terms
 * (Confirm File Delete, Confirm Folder Delete, Confirm Multiple File Delete) in our own words; a drag between folders
 * of the same archive moves the items inside it (Ctrl copies), one rewrite with the compressed bytes as they are
 * (ZIP_EDIT_RELOCATE); File > Add a Password and Remove Password (KB 306531: "On the File menu, click Add a Password",
 * a Password box and a Confirm Password box; the traditional PKWARE encryption, APPNOTE 6.1; files added later are not
 * protected) are ZIP_EDIT_ENCRYPT and ZIP_EDIT_DECRYPT; Password Needed (zip_ui.inc) when a protected member is opened,
 * copied, moved or extracted. Archive changes record no Undo: Explorer's Undo is SHFileOperation's FOF_ALLOWUNDO record
 * of file system operations ("If the source file parameter does not contain fully qualified path and file names, this
 * flag is ignored", SHFILEOPSTRUCT), which a compressed folder's own namespace does not use; Files' Undo keeps the last
 * file system operation, as Explorer's does.
 * Record, one stderr line per change:
 *   [files] zip-edit pid=<pid> kind=<delete|rename|mkdir|add|move-in|create|move-out|move|copy|add-password|
 *           remove-password> items=<n> error=<e> worker_us=<us> removed=<n> added=<n> written=<0|1> shown=<0|1>
 *           appended=<0|1> skipped=<n> questions=<n> reads=<n> read_bytes=<n> writes=<n> write_bytes=<n> */
enum { ZIP_EDIT_DELETE = 1, ZIP_EDIT_RENAME, ZIP_EDIT_MKDIR, ZIP_EDIT_ADD, ZIP_EDIT_CREATE, ZIP_EDIT_MOVE_OUT,
       ZIP_EDIT_RELOCATE, ZIP_EDIT_ENCRYPT, ZIP_EDIT_DECRYPT };   /* RELOCATE, ENCRYPT, DECRYPT: round 6 */
#define D_ZIP_EDIT 7467
#define D_ZIP_DELETE 7468
#define ZIP_WATCH_NS 500000000ull
#define ZIP_WATCH_STATS 32u   /* stats of the watched copies per period: a large Cut never costs the UI thread more */
struct files_zip_edit_job {
    pthread_t thread;
    pthread_mutex_t lock;
    int done, error, cancel;             /* under lock */
    unsigned files, total_files;         /* worker progress, under lock */
    uint64_t bytes, total_bytes, file_base, file_total, woke_ns;
    char name[FM_PATH];
    struct fm_vfs fs;
    int (*update)(const struct fm_vfs *, const char *, struct files_zip_edit *, const struct files_zip_progress *);
    char archive[FM_PATH], folder[FM_PATH], rename_from[FM_PATH], rename_to[FM_NAME], mkdir[FM_NAME];
    char **remove, **add, **relocate; unsigned remove_count, add_count, relocate_count;   /* relocate: round 6 */
    char password[FM_NAME];              /* round 6: ENCRYPT / DECRYPT (cleared when the job goes) */
    unsigned flags, questions; int kind, consume;
    struct files_zip_edit edit;          /* the worker's result */
    struct files_zip_question q;         /* round 6: the replace question per item (zip_ui.inc) */
    struct du_ui *ui;
    uint64_t started_ns, worker_us, drawn_ns;   /* UI-owned from here */
    int shown;
    struct transfer_view view;
};
static int zip_writable(const struct files_app *a) { return zip_view(a) && a->zip_update; }
static void zip_strings_free(char **v, unsigned n) { for (unsigned i = 0; i < n; i++) free(v[i]); free(v); }
static void zip_edit_free(struct files_zip_edit_job *j)
{
    if (!j) return;
    zip_strings_free(j->remove, j->remove_count); zip_strings_free(j->add, j->add_count); zip_strings_free(j->relocate, j->relocate_count);
    zip_secret_clear(j->password, sizeof(j->password)); free(j);
}
static char **zip_strings_copy(char *const *v, unsigned n)
{
    char **c = calloc(n ? n : 1, sizeof(*c)); if (!c) return NULL;
    for (unsigned i = 0; i < n; i++) if (!(c[i] = strdup(v[i]))) { zip_strings_free(c, i); return NULL; }
    return c;
}
/* The archive and the folder inside it ("" or "a/b/") of a location zip:<archive>|<folder>. Parsed here, not with
 * zip.c's files_zip_parts: the window's code reaches the archive only through its hooks (a->zip_update and the rest),
 * so programs and harnesses that build Files without the ZIP consumer still link (as zip_ui.inc's zip_location). */
static int zip_edit_split(const char *location, char archive[FM_PATH], char folder[FM_PATH])
{
    if (!location || strncmp(location, "zip:/", 5)) return -EINVAL;
    const char *bar = strchr(location + 4, '|');
    if (!bar || strchr(bar + 1, '|')) return -EINVAL;
    size_t n = (size_t)(bar - location - 4), f = strlen(bar + 1);
    if (n >= FM_PATH || f >= FM_PATH) return -ENAMETOOLONG;
    if (f && bar[f] != '/') return -EINVAL;   /* a folder of the archive ends in '/' */
    memcpy(archive, location + 4, n); archive[n] = 0;
    memcpy(folder, bar + 1, f + 1);
    return 0;
}
static void zip_edit_update(void *ctx, unsigned files, unsigned total_files, uint64_t bytes, uint64_t total_bytes, const char *name)
{
    struct files_zip_edit_job *j = ctx; uint64_t now = job_now(); int wake = 0;
    pthread_mutex_lock(&j->lock);
    j->files = files; j->total_files = total_files; j->bytes = bytes; j->total_bytes = total_bytes;
    if (name && name[0]) snprintf(j->name, sizeof(j->name), "%s", name);
    if (!j->woke_ns || now - j->woke_ns >= ZIP_STAGE_WAIT_NS) { j->woke_ns = now; wake = 1; }
    pthread_mutex_unlock(&j->lock);
    if (wake) du_wake(j->ui);
}
static void zip_edit_member(void *ctx, const char *name, uint64_t size)
{
    struct files_zip_edit_job *j = ctx; (void)name;
    pthread_mutex_lock(&j->lock); j->file_base = j->bytes; j->file_total = size; pthread_mutex_unlock(&j->lock);
}
static int zip_edit_cancelled(void *ctx)
{
    struct files_zip_edit_job *j = ctx; pthread_mutex_lock(&j->lock); int c = j->cancel; pthread_mutex_unlock(&j->lock); return c;
}
/* round 6: Explorer's question for an item that clashes, asked of the window while the worker waits */
static int zip_edit_replace(void *ctx, const char *name, int folder, const struct fm_meta *existing, const struct fm_meta *incoming)
{
    struct files_zip_edit_job *j = ctx;
    pthread_mutex_lock(&j->lock); j->questions++; pthread_mutex_unlock(&j->lock);
    return zip_question_ask(&j->q, ZIP_ASK_REPLACE, name, folder, existing, incoming);
}
static void *zip_edit_thread(void *ctx)
{
    struct files_zip_edit_job *j = ctx;
    const struct files_zip_progress progress = {j, zip_edit_update, zip_edit_cancelled, zip_edit_member, zip_edit_replace, NULL};
    struct files_zip_edit e = {.folder = j->folder, .remove = j->remove, .remove_count = j->remove_count,
                               .rename_from = j->rename_from[0] ? j->rename_from : NULL, .rename_to = j->rename_to,
                               .mkdir = j->mkdir[0] ? j->mkdir : NULL, .add = j->add, .add_count = j->add_count,
                               .relocate = j->relocate, .relocate_count = j->relocate_count,
                               .password = j->password[0] ? j->password : NULL, .flags = j->flags};
    uint64_t t0 = mono_ns();
    int error = j->update(&j->fs, j->archive, &e, &progress);
    pthread_mutex_lock(&j->lock);
    j->edit = e; j->edit.folder = NULL; j->edit.remove = j->edit.add = j->edit.relocate = NULL; j->edit.password = NULL;
    j->edit.rename_from = j->edit.rename_to = j->edit.mkdir = NULL;
    j->error = error; j->worker_us = (mono_ns() - t0) / 1000u; j->done = 1;
    pthread_mutex_unlock(&j->lock);
    du_wake(j->ui);
    return NULL;
}
static enum fm_job_kind zip_edit_dialog_kind(const struct files_zip_edit_job *j)
{
    return j->kind == ZIP_EDIT_DELETE || j->kind == ZIP_EDIT_MOVE_OUT ? FM_DELETE :
           (j->flags & FILES_ZIP_MOVE) || (j->kind == ZIP_EDIT_RELOCATE && !(j->flags & FILES_ZIP_COPY)) ? FM_MOVE : FM_COPY;
}
/* The progress dialog, after the delay every copy waits and no more often than ZIP_REDRAW_NS. */
static void zip_edit_progress(struct files_app *a, int force)
{
    struct files_zip_edit_job *j = a->zip_edit_job;
    if (!j || (du_dialog_id(a->ui) && du_dialog_id(a->ui) != D_ZIP_EDIT)) return;
    uint64_t now = job_now(), elapsed = now - j->started_ns;
    if (!j->shown && !force && elapsed + PROGRESS_DELAY_SLACK_NS < a->progress_delay_ns) { wake_after(a, a->progress_delay_ns - elapsed); return; }
    if (j->shown && !force && du_dialog_id(a->ui) == D_ZIP_EDIT && now - j->drawn_ns < ZIP_REDRAW_NS) { wake_after(a, ZIP_REDRAW_NS - (now - j->drawn_ns)); return; }
    struct transfer_view *v = &j->view; memset(v, 0, sizeof(*v));
    enum fm_job_kind kind = zip_edit_dialog_kind(j);
    v->kind = kind; v->state = FM_RUNNING;
    pthread_mutex_lock(&j->lock);
    v->bytes = j->bytes; v->total = j->total_bytes; v->items = j->files; v->count = j->total_files;
    v->file_total = j->file_total; v->file_bytes = j->bytes > j->file_base ? j->bytes - j->file_base : 0;
    if (v->file_bytes > v->file_total) v->file_bytes = v->file_total;
    /* the member being written, as the archive were a folder ("...\Documents\Games.zip\DOS\README.TXT") */
    if (j->name[0]) snprintf(v->source, sizeof(v->source), "%s/%s", j->archive, j->name);
    else v->preparing = 1;
    pthread_mutex_unlock(&j->lock);
    if (elapsed >= 1000000000ull) v->rate = v->bytes * 1000000000ull / elapsed;
    j->shown = 1; j->drawn_ns = now;
    fm_progress_dialog(a->ui, D_ZIP_EDIT, kind, j->archive, v, j->started_ns);
    wake_after(a, ZIP_REDRAW_NS);
}
/* Starts a change (the job owns j); 0, or -errno and j is freed. */
static int zip_edit_launch(struct files_app *a, struct files_zip_edit_job *j)
{
    if (!a->zip_update) { zip_edit_free(j); return -ENOSYS; }
    if (a->zip_edit_job || a->zip_stage_job) { zip_edit_free(j); return -EBUSY; }   /* one archive request at a time */
    j->fs = a->model.fs; j->update = a->zip_update; j->ui = a->ui; j->started_ns = job_now();
    int rc = pthread_mutex_init(&j->lock, NULL);
    if (rc) { zip_edit_free(j); return -rc; }
    if ((rc = -zip_question_init(&j->q, &j->lock, &j->cancel, a->ui, j->archive))) { pthread_mutex_destroy(&j->lock); zip_edit_free(j); return -rc; }
    rc = pthread_create(&j->thread, NULL, zip_edit_thread, j);
    if (rc) { zip_question_destroy(&j->q); pthread_mutex_destroy(&j->lock); zip_edit_free(j); return -rc; }
    a->zip_edit_job = j;
    zip_edit_progress(a, 0);
    return 0;
}
static struct files_zip_edit_job *zip_edit_new(int kind, const char *archive, const char *folder)
{
    struct files_zip_edit_job *j = calloc(1, sizeof(*j)); if (!j) return NULL;
    j->kind = kind;
    snprintf(j->archive, sizeof(j->archive), "%s", archive); snprintf(j->folder, sizeof(j->folder), "%s", folder ? folder : "");
    return j;
}
static const char *zip_edit_name(const struct files_zip_edit_job *j)
{
    int kind = j->kind;
    return kind == ZIP_EDIT_DELETE ? "delete" : kind == ZIP_EDIT_RENAME ? "rename" : kind == ZIP_EDIT_MKDIR ? "mkdir" :
           kind == ZIP_EDIT_ADD ? ((j->flags & FILES_ZIP_MOVE) ? "move-in" : "add") : kind == ZIP_EDIT_CREATE ? "create" :
           kind == ZIP_EDIT_RELOCATE ? ((j->flags & FILES_ZIP_COPY) ? "copy" : "move") : kind == ZIP_EDIT_ENCRYPT ? "add-password" :
           kind == ZIP_EDIT_DECRYPT ? "remove-password" : "move-out";
}
static void zip_edit_error(struct files_app *a, const struct files_zip_edit_job *j, int error)
{
    char what[FM_NAME + 80];
    const char *item = j->edit.conflict[0] ? j->edit.conflict : j->kind == ZIP_EDIT_RENAME ? fm_basename(j->rename_from) :
                       j->kind == ZIP_EDIT_MKDIR ? j->mkdir : j->add_count ? fm_basename(j->add[0]) : j->remove_count ? fm_basename(j->remove[0]) : fm_basename(j->archive);
    if (j->kind == ZIP_EDIT_RENAME) {
        snprintf(what, sizeof(what), _("Cannot rename %s:"), fm_basename(j->rename_from));
        if (error == -EEXIST) { du_message(a->ui, D_ERROR, _("Error Renaming File or Folder"), _("Cannot rename the item: A file with the name you specified already exists. Specify a different file name."), DU_DLG_ICON_ERROR, NULL, 0, 0, 0); return; }
        error_box(a, _("Error Renaming File or Folder"), what, error);
    } else if (j->kind == ZIP_EDIT_MKDIR) error_box(a, _("Error Creating Folder"), _("Cannot create the folder:"), error);
    else if (j->kind == ZIP_EDIT_DELETE || j->kind == ZIP_EDIT_MOVE_OUT) {
        snprintf(what, sizeof(what), _("Cannot delete %s:"), item); error_box(a, _("Error Deleting File or Folder"), what, error);
    } else if (error == -EISDIR || error == -ENOTDIR) {
        snprintf(what, sizeof(what), _("Cannot copy %s: A file and a folder cannot have the same name in one folder."), item);
        du_message(a->ui, D_ERROR, _("Error Copying File or Folder"), what, DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
    } else if (error == -EINVAL && j->add_count) {
        snprintf(what, sizeof(what), _("Cannot copy %s: The compressed folder cannot contain itself."), item);
        du_message(a->ui, D_ERROR, _("Error Copying File or Folder"), what, DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
    } else if (error == -EINVAL && j->kind == ZIP_EDIT_RELOCATE) {   /* round 6: a folder into itself, as Explorer refuses it */
        snprintf(what, sizeof(what), _("Cannot move %s: The destination folder is a subfolder of the source folder."), item);
        du_message(a->ui, D_ERROR, _("Error Moving File or Folder"), what, DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
    } else if (j->kind == ZIP_EDIT_DECRYPT && error == -EACCES) {   /* round 6: Remove Password with a wrong password */
        du_message(a->ui, D_ERROR, _("Remove Password"), _("The password is not correct. The files are still protected."), DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
    } else if (j->kind == ZIP_EDIT_ENCRYPT && error == -EEXIST) {
        du_message(a->ui, D_ERROR, _("Add Password"), _("Files of this compressed (zipped) folder are protected by a password already. Remove the password first."), DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
    } else zip_error_box(a, error);
}
/* files_service: the change ended, or its dialog is due. */
static void zip_watch_tick(struct files_app *a);
static void zip_edit_tick(struct files_app *a)
{
    zip_watch_tick(a);
    struct files_zip_edit_job *j = a->zip_edit_job;
    if (!j) return;
    pthread_mutex_lock(&j->lock); int done = j->done; pthread_mutex_unlock(&j->lock);
    if (!done) {
        zip_question_show(a, &j->q, D_ZIP_EDIT);   /* round 6: Explorer's replace question, item by item */
        if (a->zip_question != &j->q) zip_edit_progress(a, 0);
        return;
    }
    pthread_join(j->thread, NULL);
    if (a->zip_question == &j->q) { du_dialog_close(a->ui); a->zip_question = NULL; }
    zip_question_destroy(&j->q); pthread_mutex_destroy(&j->lock);
    a->zip_edit_job = NULL;
    if (du_dialog_id(a->ui) == D_ZIP_EDIT) du_dialog_close(a->ui);
    int error = j->error;
    fprintf(stderr, "[files] zip-edit pid=%u kind=%s items=%u error=%d worker_us=%llu removed=%u added=%u written=%d shown=%d appended=%d "
            "skipped=%u questions=%u reads=%u read_bytes=%llu writes=%u write_bytes=%llu\n",
            (unsigned)getpid(), zip_edit_name(j), j->remove_count + j->add_count + j->relocate_count + (j->rename_from[0] || j->mkdir[0]),
            -error, (unsigned long long)j->worker_us, j->edit.removed, j->edit.added, j->edit.written, j->shown, j->edit.appended,
            j->edit.skipped, j->questions, j->edit.reads, (unsigned long long)j->edit.read_bytes, j->edit.writes, (unsigned long long)j->edit.write_bytes);
    folder_cache_clear(a);
    if (error && error != -ECANCELED) zip_edit_error(a, j, error);
    if (!error && j->edit.move_error) { char what[FM_NAME + 80]; snprintf(what, sizeof(what), _("Cannot delete %s:"), fm_basename(j->add[0])); error_box(a, _("Error Moving File or Folder"), what, j->edit.move_error); }
    if (!error && j->consume && a->model.cut) fm_clipboard_consume(&a->model);   /* a Cut pasted: the clipboard is spent, as after a move */
    if (a->worker && !a->loading) {
        (void)scan_submit(a, SCAN_REFRESH, NULL, 0);
        const char *select = !error && j->kind == ZIP_EDIT_MKDIR ? j->mkdir : !error && j->kind == ZIP_EDIT_CREATE ? fm_basename(j->archive) :
                             !error && j->kind == ZIP_EDIT_RENAME ? j->rename_to : NULL;
        if (select) {
            /* the new item is selected when the refreshed rows arrive; a new folder is then named in place */
            snprintf(a->select_request, sizeof(a->select_request), "/%s", select);
            a->select_revision = __atomic_load_n(&a->worker->revision, __ATOMIC_ACQUIRE);
            if (j->kind == ZIP_EDIT_MKDIR) a->tree_pending = C_RENAME;
        }
    }
    files_update(a);
    zip_edit_free(j);
}
static int zip_edit_dialog_result(struct files_app *a, const struct du_event *e)
{
    if (e->id == D_ZIP_EDIT) {   /* Cancel: the dialog stays until the worker has ended; the archive is as it was */
        struct files_zip_edit_job *j = a->zip_edit_job;
        if (j) { pthread_mutex_lock(&j->lock); j->cancel = 1; pthread_mutex_unlock(&j->lock); zip_question_wake(a, &j->q); zip_edit_progress(a, 1); }
        return 1;
    }
    if (zip_question_result(a, e)) return 1;   /* round 6: the replace question or Password Needed of a worker */
    if (e->id == D_ZIP_ADD_PASSWORD || e->id == D_ZIP_REMOVE_PASSWORD || e->id == D_ZIP_OPEN_PASSWORD) {
        /* round 6: File > Add a Password / Remove Password, and Password Needed for a member being opened */
        int purpose = a->zip_password_for; a->zip_password_for = 0;
        char target[FM_PATH]; snprintf(target, sizeof(target), "%s", a->zip_password_target); a->zip_password_target[0] = 0;
        int ok = e->index == 0 && a->zip_secret[0];
        if (ok && purpose == ZIP_PASSWORD_OPEN && e->id == D_ZIP_OPEN_PASSWORD) {
            char archive[FM_PATH]; int r = zip_archive_of(target, archive);
            if (!r && a->zip_password) r = a->zip_password(archive, a->zip_secret);
            if (!r) r = scan_submit(a, SCAN_ZIP_OPEN, target, 0);   /* the member opens again with the password */
            if (r) zip_error_box(a, r);
        } else if (ok && (purpose == ZIP_PASSWORD_ADD || purpose == ZIP_PASSWORD_REMOVE)) {
            struct files_zip_edit_job *j = zip_edit_new(purpose == ZIP_PASSWORD_ADD ? ZIP_EDIT_ENCRYPT : ZIP_EDIT_DECRYPT, target, "");
            int r = -ENOMEM;
            if (j) {
                snprintf(j->password, sizeof(j->password), "%s", a->zip_secret);
                j->flags = purpose == ZIP_PASSWORD_ADD ? FILES_ZIP_ENCRYPT : FILES_ZIP_DECRYPT;
                r = zip_edit_launch(a, j);
            }
            if (r && r != -EBUSY) zip_error_box(a, r);
        }
        zip_secret_clear(a->zip_secret, sizeof(a->zip_secret));
        return 1;
    }
    if (e->id == D_ZIP_DELETE) {
        char **names = a->zip_delete_names; unsigned n = a->zip_delete_count;
        a->zip_delete_names = NULL; a->zip_delete_count = 0;
        if (e->index || !n) { zip_strings_free(names, n); return 1; }
        char archive[FM_PATH], folder[FM_PATH];
        int r = zip_edit_split(a->zip_delete_location, archive, folder);
        struct files_zip_edit_job *j = r ? NULL : zip_edit_new(ZIP_EDIT_DELETE, archive, folder);
        if (!r && !j) r = -ENOMEM;
        if (!r) {
            j->remove = calloc(n, sizeof(*j->remove)); j->remove_count = 0;
            for (unsigned i = 0; j->remove && i < n; i++) {
                char *p = malloc(FM_PATH); if (!p) break;
                snprintf(p, FM_PATH, "%s%s", folder, names[i]); j->remove[j->remove_count++] = p;
            }
            if (!j->remove || j->remove_count != n) { zip_edit_free(j); r = -ENOMEM; }
            else r = zip_edit_launch(a, j);
        }
        zip_strings_free(names, n);
        if (r && r != -EBUSY) zip_error_box(a, r);
        return 1;
    }
    return 0;
}
/* round 6 (lead decision 5): the delete question in Windows' terms (Confirm File Delete, Confirm Folder Delete, Confirm
 * Multiple File Delete; a compressed (zipped) folder; the Recycle Bin), our own sentences: an archive has no Recycle
 * Bin, so the members go for good. */
static void zip_delete_prompt(unsigned count, int folder, const char *name, char *title, size_t title_size, char *text, size_t text_size)
{
    if (count > 1) {
        snprintf(title, title_size, "%s", _("Confirm Multiple File Delete"));
        snprintf(text, text_size, _("Delete these %u items from this compressed (zipped) folder?\n\nThey are removed for good: items of a compressed folder do not go to the Recycle Bin."), count);
    } else if (folder) {
        snprintf(title, title_size, "%s", _("Confirm Folder Delete"));
        snprintf(text, text_size, _("Delete the folder '%.120s' and everything in it from this compressed (zipped) folder?\n\nIt is removed for good: items of a compressed folder do not go to the Recycle Bin."), name);
    } else {
        snprintf(title, title_size, "%s", _("Confirm File Delete"));
        snprintf(text, text_size, _("Delete '%.120s' from this compressed (zipped) folder?\n\nIt is removed for good: items of a compressed folder do not go to the Recycle Bin."), name);
    }
}
/* Delete: the confirmation, then the members go. */
static int zip_edit_delete(struct files_app *a)
{
    char **names = NULL, *types = NULL; unsigned n = 0;
    int e = zip_stage_selection(a, &names, &types, &n);
    if (e) return e;
    zip_strings_free(a->zip_delete_names, a->zip_delete_count);
    a->zip_delete_names = names; a->zip_delete_count = n;
    snprintf(a->zip_delete_location, sizeof(a->zip_delete_location), "%s", a->model.path);
    char title[64], text[FM_NAME + 300];
    zip_delete_prompt(n, n == 1 && types[0] == 'D', names[0], title, sizeof(title), text, sizeof(text));
    free(types);
    du_message(a->ui, D_ZIP_DELETE, title, text, DU_DLG_ICON_WARNING, yes_no, 2, 0, 1);
    return 0;
}
/* rename_commit: the member `original` of the shown folder gets `name`. */
static int zip_edit_rename(struct files_app *a, const char *original, const char *name)
{
    char archive[FM_PATH], folder[FM_PATH]; int e = zip_edit_split(a->model.path, archive, folder);
    if (e) return e;
    struct files_zip_edit_job *j = zip_edit_new(ZIP_EDIT_RENAME, archive, folder); if (!j) return -ENOMEM;
    if (snprintf(j->rename_from, sizeof(j->rename_from), "%s%s", folder, original) >= (int)sizeof(j->rename_from)) { zip_edit_free(j); return -ENAMETOOLONG; }
    snprintf(j->rename_to, sizeof(j->rename_to), "%s", name);
    return zip_edit_launch(a, j);
}
/* New > Folder: "New Folder", "New Folder (2)"... among the shown rows, created, then named in place. */
static int zip_edit_mkdir(struct files_app *a)
{
    char archive[FM_PATH], folder[FM_PATH]; int e = zip_edit_split(a->model.path, archive, folder);
    if (e) return e;
    char name[FM_NAME]; int found = 0;
    for (unsigned n = 1; n < 1000 && !found; n++) {
        if (n == 1) snprintf(name, sizeof(name), "%s", _("New Folder"));
        else snprintf(name, sizeof(name), "%s (%u)", _("New Folder"), n);
        found = 1;
        for (unsigned i = 0; i < a->model.count && found; i++) if (!strcasecmp(a->model.entries[i].name, name)) found = 0;
    }
    if (!found) return -EEXIST;
    struct files_zip_edit_job *j = zip_edit_new(ZIP_EDIT_MKDIR, archive, folder); if (!j) return -ENOMEM;
    snprintf(j->mkdir, sizeof(j->mkdir), "%s", name);
    return zip_edit_launch(a, j);
}
/* start_job's destination is a compressed folder (a Paste, a drop, a waited Paste): the items are compressed into it;
 * move: a Cut or a Shift-drag (the sources go once the archive holds them). */
static int zip_edit_add(struct files_app *a, char *const *paths, unsigned n, const char *destination, int move)
{
    if (!n) return 0;
    char archive[FM_PATH], folder[FM_PATH]; int e = zip_edit_split(destination, archive, folder);
    if (e) { zip_error_box(a, e); return e; }
    struct files_zip_edit_job *j = zip_edit_new(ZIP_EDIT_ADD, archive, folder);
    if (!j || !(j->add = zip_strings_copy(paths, n))) { zip_edit_free(j); zip_error_box(a, -ENOMEM); return -ENOMEM; }
    j->add_count = n; j->flags = move ? FILES_ZIP_MOVE : 0;
    j->consume = move && paths == (char *const *)a->model.clipboard;
    job_record("[files] zip-add items=%u move=%d", n, move);
    e = zip_edit_launch(a, j);
    if (e) zip_error_box(a, e);
    return e;
}
/* Send To > Compressed (zipped) Folder: a new archive in the selection's folder, named after its first item (a file
 * without its extension), "<name> (2).zip" when the name is taken. */
static int zip_edit_sendto(struct files_app *a, char *const *paths, unsigned n)
{
    if (!n) return -ENOENT;
    if (!a->zip_update) return -ENOSYS;
    char folder[FM_PATH], base[FM_NAME], name[FM_NAME], archive[FM_PATH];
    int e = fm_parent(folder, paths[0]);
    if (e) return e;
    snprintf(base, sizeof(base), "%s", fm_basename(paths[0]));
    struct fm_meta m;
    if (!a->model.fs.stat_path(a->model.fs.ctx, paths[0], &m) && m.type == FM_FILE) { char *dot = strrchr(base, '.'); if (dot && dot != base) *dot = 0; }
    struct fm_model *place = calloc(1, sizeof(*place)); if (!place) return -ENOMEM;
    fm_init(place, &a->model.fs); snprintf(place->path, sizeof(place->path), "%s", folder);
    e = fm_unique(place, base, ".zip", name);
    fm_destroy(place); free(place);
    if (!e) e = fm_join(archive, folder, name);
    if (e) return e;
    struct files_zip_edit_job *j = zip_edit_new(ZIP_EDIT_CREATE, archive, "");
    if (!j || !(j->add = zip_strings_copy(paths, n))) { zip_edit_free(j); return -ENOMEM; }
    j->add_count = n; j->flags = FILES_ZIP_CREATE;
    return zip_edit_launch(a, j);
}
/* round 6: a drag between folders of the same archive (files_drag_drop): members (paths inside the archive) move into
 * the folder `destination` (a location), or are copied there (Ctrl), in one rewrite. */
static int zip_edit_relocate(struct files_app *a, char *const *members, unsigned n, const char *destination, int copy)
{
    if (!n) return 0;
    char archive[FM_PATH], folder[FM_PATH]; int e = zip_edit_split(destination, archive, folder);
    if (e) { zip_error_box(a, e); return e; }
    struct files_zip_edit_job *j = zip_edit_new(ZIP_EDIT_RELOCATE, archive, folder);
    if (!j || !(j->relocate = zip_strings_copy(members, n))) { zip_edit_free(j); zip_error_box(a, -ENOMEM); return -ENOMEM; }
    j->relocate_count = n; j->flags = copy ? FILES_ZIP_COPY : 0;
    job_record("[files] zip-relocate items=%u copy=%d", n, copy);
    e = zip_edit_launch(a, j);
    if (e) zip_error_box(a, e);
    return e;
}
/* round 6: File > Add a Password and Remove Password (KB 306531). Remove Password asks for the password unless one is
 * kept for the archive (Explorer keeps a ZIP's password for the session: Raymond Chen, 2025-09-02). */
static int zip_password_command(struct files_app *a, int id)
{
    char archive[FM_PATH], folder[FM_PATH]; int e = zip_edit_split(a->model.path, archive, folder);
    if (e) return e;
    int state = a->zip_protected ? a->zip_protected(a->model.path) : -ENOSYS;
    if (state < 0) return state;
    a->zip_password_for = id == C_ZIP_ADD_PASSWORD ? ZIP_PASSWORD_ADD : ZIP_PASSWORD_REMOVE;
    snprintf(a->zip_password_target, sizeof(a->zip_password_target), "%s", archive);
    if (id == C_ZIP_ADD_PASSWORD)
        return zip_password_dialog(a, D_ZIP_ADD_PASSWORD, _("Add Password"),
            _("Type a password for the files of this compressed (zipped) folder, then type it again to confirm it.\nFiles added to the folder later are not protected."), 1);
    if (a->zip_password && a->zip_password(archive, NULL) == 1) {   /* kept: no question */
        a->zip_password_for = 0; a->zip_password_target[0] = 0;
        struct files_zip_edit_job *j = zip_edit_new(ZIP_EDIT_DECRYPT, archive, "");
        if (!j) return -ENOMEM;
        j->flags = FILES_ZIP_DECRYPT;
        return zip_edit_launch(a, j);
    }
    return zip_password_dialog(a, D_ZIP_REMOVE_PASSWORD, _("Remove Password"),
        _("Type the password of this compressed (zipped) folder. Its files will then no longer be protected."), 0);
}
/* command(): the writing commands of a compressed folder's window (1: handled). */
static int zip_edit_command(struct files_app *a, int id)
{
    if ((id == C_ZIP_ADD_PASSWORD || id == C_ZIP_REMOVE_PASSWORD) && zip_writable(a)) {
        if (a->loading || a->job_active || du_dialog_id(a->ui) || a->zip_edit_job || a->zip_stage_job) return 1;
        int e = zip_password_command(a, id);
        if (e && e != -EWOULDBLOCK && e != -EBUSY) zip_error_box(a, e);
        return 1;
    }
    if (!zip_writable(a) || (id != C_DELETE && id != C_DELETE_NOW && id != C_RENAME && id != C_NEW_FOLDER && id != C_PASTE && id != C_CUT)) return 0;
    struct fm_model *m = &a->model;
    if (a->loading || a->job_active || du_dialog_id(a->ui) || m->searching) return 1;
    int e = 0;
    if (id == C_DELETE || id == C_DELETE_NOW) e = zip_edit_delete(a);
    else if (id == C_RENAME) { if (fm_selected(m, NULL) == 1 && m->active < m->count && m->entries[m->active].selected) rename_start(a, m->active, 0); }
    else if (id == C_NEW_FOLDER) e = zip_edit_mkdir(a);
    else if (id == C_PASTE) paste(a, m->path);
    else e = zip_stage_start(a, ZIP_STAGE_CUT, 0);
    if (e && e != -ENOENT && e != -EBUSY) zip_error_box(a, e);
    return 1;
}

/* ---- delete-on-paste: the members of a Cut or a Shift-drag out go once the target took their copies ---- */
struct files_zip_watch {
    char location[FM_PATH];             /* the folder the items came from */
    char **names, **paths; unsigned count;   /* the members (names in that folder) and their copies in Temp */
    uint8_t *gone;                      /* the copy was taken */
    uint32_t sequence;                  /* a Cut: the clipboard sequence of the published copies (0: a drag) */
    unsigned taken, stable;             /* copies taken; polls with no change */
    unsigned cursor;                    /* the next copy to look at (at most ZIP_WATCH_STATS a period, on the UI thread) */
};
static void zip_watch_free(struct files_app *a)
{
    struct files_zip_watch *w = a->zip_watch; a->zip_watch = NULL;
    if (!w) return;
    zip_strings_free(w->names, w->count); zip_strings_free(w->paths, w->count); free(w->gone); free(w);
}
/* zip_stage_deliver: the copies of a Cut or of a drag that moves are watched. */
static void zip_watch_start(struct files_app *a, const char *location, char *const *names, char *const *paths, unsigned count, uint32_t sequence)
{
    zip_watch_free(a);
    struct files_zip_watch *w = calloc(1, sizeof(*w)); if (!w) return;
    snprintf(w->location, sizeof(w->location), "%s", location);
    w->names = zip_strings_copy(names, count); w->paths = zip_strings_copy(paths, count); w->gone = calloc(count ? count : 1, 1);
    w->count = count; w->sequence = sequence;
    if (!w->names || !w->paths || !w->gone) { a->zip_watch = w; zip_watch_free(a); return; }
    a->zip_watch = w;
    wake_after(a, ZIP_WATCH_NS);
    fprintf(stderr, "[files] zip-watch pid=%u state=start items=%u cut=%d\n", (unsigned)getpid(), count, sequence != 0);
}
static void zip_watch_tick(struct files_app *a)
{
    struct files_zip_watch *w = a->zip_watch;
    if (!w) return;
    if (a->ui->now < a->zip_watch_at) { wake_after(a, a->zip_watch_at - a->ui->now); return; }
    a->zip_watch_at = a->ui->now + ZIP_WATCH_NS;
    /* per item: 0 its copy is still in Temp, 1 the target took it, 2 its member's removal was started */
    unsigned pending = 0, present = 0;
    for (unsigned k = 0, looked = 0; k < w->count && looked < ZIP_WATCH_STATS; k++) {
        unsigned i = (w->cursor + k) % w->count;
        if (w->gone[i]) continue;
        struct fm_meta m; looked++;
        if (a->model.fs.stat_path(a->model.fs.ctx, w->paths[i], &m) == -ENOENT) w->gone[i] = 1;
        w->cursor = (i + 1) % w->count;
    }
    for (unsigned i = 0; i < w->count; i++) { pending += w->gone[i] == 1; present += !w->gone[i]; }
    w->stable = pending == w->taken ? w->stable + 1 : 0; w->taken = pending;
    /* the members go once the target is done with them: every copy taken, or nothing changed for one period */
    if (pending && (!present || w->stable >= 1) && !a->zip_edit_job && !a->zip_stage_job && !du_dialog_id(a->ui)) {
        char archive[FM_PATH], folder[FM_PATH]; struct files_zip_edit_job *j = NULL;
        if (!zip_edit_split(w->location, archive, folder) && (j = zip_edit_new(ZIP_EDIT_MOVE_OUT, archive, folder)) &&
            (j->remove = calloc(pending, sizeof(*j->remove)))) {
            for (unsigned i = 0; i < w->count; i++) if (w->gone[i] == 1) {
                char *p = malloc(FM_PATH); if (!p) break;
                snprintf(p, FM_PATH, "%s%s", folder, w->names[i]); j->remove[j->remove_count++] = p;
            }
            fprintf(stderr, "[files] zip-watch pid=%u state=taken items=%u of=%u\n", (unsigned)getpid(), j->remove_count, w->count);
            if (j->remove_count == pending) {
                int e = zip_edit_launch(a, j); j = NULL;
                if (!e) { for (unsigned i = 0; i < w->count; i++) if (w->gone[i] == 1) w->gone[i] = 2; pending = 0; w->taken = 0; }
            }
        }
        zip_edit_free(j);
    }
    /* ends: nothing is left to take, or (a Cut) the clipboard no longer holds it and nothing more was taken */
    int spent = w->sequence && a->model.clipboard_sequence != w->sequence;
    if ((!present && !pending) || (spent && !pending && w->stable >= 1)) {
        unsigned removed = 0; for (unsigned i = 0; i < w->count; i++) removed += w->gone[i] == 2;
        fprintf(stderr, "[files] zip-watch pid=%u state=end taken=%u of=%u\n", (unsigned)getpid(), removed, w->count);
        zip_watch_free(a); return;
    }
    wake_after(a, ZIP_WATCH_NS);
}
/* A Move To Folder out of the archive that was cancelled (or failed to start) leaves its copies: nothing to watch. */
static void zip_watch_abandon(struct files_app *a, char *const *paths, unsigned n)
{
    struct files_zip_watch *w = a->zip_watch;
    if (!w || w->sequence || !n || !paths || w->count != n || strcmp(w->paths[0], paths[0])) return;
    for (unsigned i = 0; i < w->count; i++) if (w->gone[i]) return;   /* a move already took some: keep watching them */
    fprintf(stderr, "[files] zip-watch pid=%u state=abandoned items=%u\n", (unsigned)getpid(), w->count);
    zip_watch_free(a);
}
/* files_destroy: a change in flight is cancelled (the archive stays as it was) and ends before the window's state goes. */
static void zip_edit_stop(struct files_app *a)
{
    struct files_zip_edit_job *j = a->zip_edit_job;
    if (j) {
        pthread_mutex_lock(&j->lock); j->cancel = 1; pthread_mutex_unlock(&j->lock);
        zip_question_wake(a, &j->q);   /* round 6: a question in wait answers Cancel */
        pthread_join(j->thread, NULL); zip_question_destroy(&j->q); pthread_mutex_destroy(&j->lock);
        a->zip_edit_job = NULL; zip_edit_free(j);
    }
    zip_secret_clear(a->zip_secret, sizeof(a->zip_secret));
    zip_strings_free(a->zip_delete_names, a->zip_delete_count); a->zip_delete_names = NULL; a->zip_delete_count = 0;
    zip_watch_free(a);
}
