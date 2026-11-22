/* fx-ntfswrite round 3: COMPACT, as Windows XP's compact.exe (Windows 98
 * could not write NTFS, so XP is the reference: lead decision 3).
 * SPDX-License-Identifier: MIT
 *
 *   COMPACT [/C | /U] [/S[:dir]] [/A] [/I] [/F] [/Q] [filename [...]]
 *
 * Switches as the Windows XP Command-line reference ("Compact", Microsoft
 * TechNet bb490884): /C compresses and /U uncompresses the specified
 * directory or file; /S applies the action to every subdirectory of the
 * given directory (the current one by default); /A shows hidden and system
 * files (omitted otherwise); /I ignores errors (COMPACT otherwise stops at
 * the first); /F forces the compression of a file already marked
 * compressed (one a crash left partly compressed); /Q reports only the most
 * essential information. Without /C or /U it lists the compression state.
 * Output lines follow a published Windows sample (blogs.lessthandot.com,
 * "compressing files with NTFS compression": " Listing ...", " New files
 * added to this directory will [not] be compressed.", " Setting the
 * directory ... to compress new files [OK]", " Compressing files in ...",
 * "name  size :  stored = r to 1 [OK]", "N files within M directories were
 * compressed.", "... total bytes of data are stored in ... bytes.", "The
 * compression ratio is r to 1."); the uncompression and per-file listing
 * lines, which no source showed, use the same layout.
 * Without a file name, /C and /U act on the current directory and the files
 * in it (the sample); a directory named explicitly changes only its own
 * state (what new files become) unless /S is given, as the reference says
 * that setting a directory does not change the files already in it. The
 * change itself is the host's compression call (system call 98,
 * CIUKI_FILE_INFO_COMPRESSION), done in place and power-cut safe by the
 * NTFS engine; FAT and network drives answer EOPNOTSUPP. */
#define COMPACT_DEPTH 32
struct compact_run {
    struct terminal *t;
    int set, on, recurse, all, ignore, force, quiet, stop, error;
    uint64_t files, dirs, done, compressed, plain, bytes, stored;
    char *line;   /* FM_PATH + 160 bytes */
    char *last;   /* the folder counted last (FM_PATH): several names in one folder count it once */
};
struct compact_item { char *name; struct fm_meta meta; };
struct compact_list { struct compact_item *v; unsigned count, cap; };
static int compact_collect(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct compact_list *l = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (l->count == l->cap) {
        unsigned cap = l->cap ? l->cap * 2 : 32;
        struct compact_item *v = realloc(l->v, cap * sizeof(*v)); if (!v) return -ENOMEM;
        l->v = v; l->cap = cap;
    }
    char *s = malloc(strlen(name) + 1); if (!s) return -ENOMEM;
    strcpy(s, name); l->v[l->count].name = s; l->v[l->count++].meta = *meta; return 0;
}
static void compact_free(struct compact_list *l)
{ for (unsigned i = 0; i < l->count; i++) free(l->v[i].name); free(l->v); l->v = NULL; l->count = l->cap = 0; }
static int compact_name_order(const void *a, const void *b)
{ return strcasecmp(((const struct compact_item *)a)->name, ((const struct compact_item *)b)->name); }
/* 1,833,822 */
static void compact_number(uint64_t v, char out[32])
{
    char digits[24]; int n = snprintf(digits, sizeof(digits), "%llu", (unsigned long long)v), k = 0;
    for (int i = 0; i < n; i++) { if (i && (n - i) % 3 == 0) out[k++] = ','; out[k++] = digits[i]; }
    out[k] = 0;
}
/* "4.2": bytes over stored, one decimal, without floating point. */
static void compact_ratio(uint64_t bytes, uint64_t stored, char out[32])
{
    if (!bytes) { snprintf(out, 32, "1.0"); return; }
    if (!stored) stored = 1;
    uint64_t tenths = (bytes * 10 + stored / 2) / stored;
    snprintf(out, 32, "%llu.%llu", (unsigned long long)(tenths / 10), (unsigned long long)(tenths % 10));
}
static void compact_display(char *out, const char *path)
{ if (fm_display_path(out, path)) snprintf(out, FM_PATH, "%s", path); }
static uint64_t compact_stored(const struct fm_meta *m) { return m->allocated_known ? m->allocated : m->size; }
/* A refusal: "[ERR]" and the reason; COMPACT stops unless /I. */
static int compact_fail(struct compact_run *r, const char *what, int e)
{
    term_printf(r->t, _("%s [ERR]\n%s\n"), what, term_strerror(-e));
    if (!r->error) r->error = e;
    if (!r->ignore) r->stop = 1;
    return r->ignore ? 0 : e;
}
/* The directory's own state ("Setting the directory ..."). */
static int compact_directory(struct compact_run *r, const char *path)
{
    char *shown = malloc(FM_PATH); if (!shown) return -ENOMEM;
    compact_display(shown, path);
    int e = r->t->host.compression(r->t->host.ctx, path, r->on, r->force);
    snprintf(r->line, FM_PATH + 160, r->on ? _(" Setting the directory %s to compress new files") : _(" Setting the directory %s not to compress new files"), shown);
    free(shown);
    if (e) return compact_fail(r, r->line, e);
    if (!r->quiet) term_printf(r->t, _("%s [OK]\n"), r->line);
    return 0;
}
/* Every matching file of one folder (pattern), then, with /S, its subfolders. */
static int compact_folder(struct compact_run *r, const char *folder, const char *pattern, int depth)
{
    struct terminal *t = r->t; struct compact_list l = {0};
    int e = t->host.fs.list(t->host.fs.ctx, folder, FM_LIST_METADATA, compact_collect, &l);
    if (e) { compact_free(&l); return e; }
    qsort(l.v, l.count, sizeof(*l.v), compact_name_order);
    char *path = malloc(FM_PATH), *shown = malloc(FM_PATH);
    if (!path || !shown) { free(path); free(shown); compact_free(&l); return -ENOMEM; }
    compact_display(shown, folder);
    size_t sl = strlen(shown);
    const char *sep = sl && shown[sl - 1] == '\\' ? "" : "\\";
    struct fm_meta self; int known = !t->host.fs.stat_path(t->host.fs.ctx, folder, &self);
    if (!r->set) {
        term_printf(t, _("\n Listing %s%s\n"), shown, sep);
        term_printf(t, known && (self.attributes & CIUKI_ATTR_COMPRESSED) ? _(" New files added to this directory will be compressed.\n\n")
                                                                           : _(" New files added to this directory will not be compressed.\n\n"));
    }
    int header = 0;
    if (strcmp(r->last, folder)) { r->dirs++; snprintf(r->last, FM_PATH, "%s", folder); }
    for (unsigned i = 0; !e && !r->stop && i < l.count; i++) {
        const struct compact_item *it = &l.v[i];
        if (it->meta.type == FM_DIR || !term_wildcard(pattern, it->name)) continue;
        if (!r->all && (it->meta.attributes & (CIUKI_ATTR_HIDDEN | CIUKI_ATTR_SYSTEM))) continue;
        int packed = (it->meta.attributes & CIUKI_ATTR_COMPRESSED) != 0;
        uint64_t size = it->meta.size, stored = compact_stored(&it->meta);
        char ratio[32];
        if (!r->set) {
            r->files++; r->bytes += size; r->stored += stored; if (packed) r->compressed++; else r->plain++;
            if (!r->quiet) { compact_ratio(size, stored, ratio); term_printf(t, "%9llu : %9llu = %s to 1 %c %s\n", (unsigned long long)size, (unsigned long long)stored, ratio, packed ? 'C' : 'U', it->name); }  /* l10n-ignore: compact's columns */
            continue;
        }
        if (packed == r->on && !(r->on && r->force)) continue;   /* already so: skipped, as compact.exe */
        if (!header) {
            header = 1;
            if (!r->quiet) term_printf(t, r->on ? _("\n Compressing files in %s%s\n\n") : _("\n Uncompressing files in %s%s\n\n"), shown, sep);
        }
        if ((e = fm_join(path, folder, it->name))) break;
        if (t->host.pump) t->host.pump(t->host.ctx);
        int c = t->host.compression(t->host.ctx, path, r->on, r->force);
        struct fm_meta after = it->meta;
        if (!c) c = t->host.fs.stat_path(t->host.fs.ctx, path, &after);
        if (c) { snprintf(r->line, FM_PATH + 160, "%s", it->name); e = compact_fail(r, r->line, c); continue; }
        stored = compact_stored(&after);
        r->files++; r->done++; r->bytes += size; r->stored += stored;
        if (!r->quiet) {
            if (r->on) { compact_ratio(size, stored, ratio); term_printf(t, _("%-20s %9llu : %9llu = %s to 1 [OK]\n"), it->name, (unsigned long long)size, (unsigned long long)stored, ratio); }
            else term_printf(t, _("%s [OK]\n"), it->name);
        }
    }
    if (!e && !r->stop && r->recurse && depth < COMPACT_DEPTH) {
        for (unsigned i = 0; !e && !r->stop && i < l.count; i++) {
            const struct compact_item *it = &l.v[i];
            if (it->meta.type != FM_DIR || fm_hidden(folder, it->name) || (it->meta.attributes & FM_ATTR_VIEW)) continue;
            if ((e = fm_join(path, folder, it->name))) break;
            /* Each subdirectory's own state when the whole directory is meant. */
            if (r->set && !strcmp(pattern, "*")) e = compact_directory(r, path);
            if (!e && !r->stop) e = compact_folder(r, path, pattern, depth + 1);
            if (e == -EACCES || e == -EPERM) e = r->ignore ? 0 : e;
        }
    }
    free(path); free(shown); compact_free(&l);
    return e;
}
static int cmd_compact(struct terminal *t, int n, char **a)
{
    struct compact_run r = {.t = t};
    const char *root = NULL; int names = 0;
    for (int i = 1; i < n; i++) {
        if (a[i][0] != '/') { names++; continue; }
        const char *s = a[i] + 1;
        if (same(s, "C")) { r.set = 1; r.on = 1; }
        else if (same(s, "U")) { r.set = 1; r.on = 0; }
        else if (same(s, "S")) r.recurse = 1;
        else if ((s[0] | 0x20) == 's' && s[1] == ':' && s[2]) { r.recurse = 1; root = s + 2; }
        else if (same(s, "A")) r.all = 1;
        else if (same(s, "I")) r.ignore = 1;
        else if (same(s, "F")) r.force = 1;
        else if (same(s, "Q")) r.quiet = 1;
        else return -EINVAL;
    }
    if (r.set && !t->host.compression) return -ENOSYS;
    r.line = malloc(FM_PATH + 160); r.last = calloc(1, FM_PATH);
    char *base = malloc(FM_PATH), *folder = malloc(FM_PATH);
    if (!r.line || !r.last || !base || !folder) { free(r.line); free(r.last); free(base); free(folder); return -ENOMEM; }
    int e = 0;
    if (root) e = term_path(t, root, base); else snprintf(base, FM_PATH, "%s", t->cwd);
    if (!e && !names) {
        /* The current (or /S) directory and its files. */
        if (r.set) e = compact_directory(&r, base);
        if (!e && !r.stop) e = compact_folder(&r, base, "*", 0);
    }
    for (int i = 1; !e && !r.stop && i < n; i++) {
        if (a[i][0] == '/') continue;
        char *path = malloc(FM_PATH); if (!path) { e = -ENOMEM; break; }
        e = root && !strpbrk(a[i], "/\\:") ? fm_join(path, base, a[i]) : term_path(t, a[i], path);
        struct fm_meta meta;
        int dir = !e && !strpbrk(path, "*?") && !t->host.fs.stat_path(t->host.fs.ctx, path, &meta) && meta.type == FM_DIR;
        if (!e && dir) {
            /* A directory named: its own state; with /S its tree too. */
            if (r.set) e = compact_directory(&r, path);
            if (!e && !r.stop && (r.recurse || !r.set)) e = compact_folder(&r, path, "*", 0);
        } else if (!e) {
            fm_parent(folder, path);
            if (r.recurse && !root) snprintf(folder, FM_PATH, "%s", strpbrk(a[i], "/\\:") ? folder : base);
            e = compact_folder(&r, folder, fm_basename(path), 0);
        }
        free(path);
    }
    if (r.ignore) e = 0;   /* /I: every error was reported, none stops the command */
    if (!e || r.done || r.files) {
        char x[32], y[32], ratio[32];
        compact_number(r.bytes, x); compact_number(r.stored, y); compact_ratio(r.bytes, r.stored, ratio);
        if (!r.set) {
            term_printf(t, _("\nOf %llu files within %llu directories\n%llu are compressed and %llu are not compressed.\n"),
                        (unsigned long long)r.files, (unsigned long long)r.dirs, (unsigned long long)r.compressed, (unsigned long long)r.plain);
        } else term_printf(t, r.on ? _("\n%llu files within %llu directories were compressed.\n") : _("\n%llu files within %llu directories were uncompressed.\n"),
                           (unsigned long long)r.done, (unsigned long long)r.dirs);
        term_printf(t, _("%s total bytes of data are stored in %s bytes.\nThe compression ratio is %s to 1.\n"), x, y, ratio);
    }
    free(r.line); free(r.last); free(base); free(folder);
    return e ? e : r.ignore ? 0 : r.error;
}
