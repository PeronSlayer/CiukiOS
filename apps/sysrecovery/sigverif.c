/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 SY-9: Signature Verification Tool (recovery.h). Windows 98 Sigverif.exe checks files against the
 * signed catalogues: "Signed", or "Not signed" when the file has no signature or was modified after signing; the
 * Advanced dialog chooses "Notify me if any system files are not signed" or "Look for other files that are not
 * digitally signed" (a folder, a file type, "Include subfolders") and the log SIGVERIF.TXT (append or overwrite).
 * CiukiOS's catalogue is SFC.LST; its authority is the signed update chain (recovery.h, SV_UPDATE_APPLIED). */
#define _POSIX_C_SOURCE 200809L
#include "../../sdk/private/namespace_walk.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "recovery.h"
#include <ciuki/sha256.h>

struct sv_entry { char path[160], sha[65]; };
struct sv_catalog { struct sv_entry *e; unsigned n, cap; };
struct sv_walk { const char *root; const struct sv_options *o; struct sv_catalog *cat; struct sv_result *r; int error; };

static int sv_full(char *out, size_t cap, const char *root, const char *path)
{
    int n = snprintf(out, cap, "%s%s", root ? root : "", path);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
static int sv_hash(const char *path, char hex[65])
{
    FILE *f = fopen(path, "rb");
    if (!f) return -errno;
    struct sha256_ctx c; sha256_init(&c);
    uint8_t *buf = malloc(32768), digest[32];
    if (!buf) { fclose(f); return -ENOMEM; }
    size_t n;
    while ((n = fread(buf, 1, 32768, f)) > 0) sha256_update(&c, buf, n);
    int e = ferror(f) ? -EIO : 0;
    fclose(f); free(buf);
    if (e) return e;
    sha256_final(&c, digest); sha256_hex(digest, hex);
    return 0;
}
static int sv_catalog_load(const char *root, struct sv_catalog *cat)
{
    char p[512], line[300];
    int e = sv_full(p, sizeof(p), root, SFC_LIST); if (e) return e;
    FILE *f = fopen(p, "r");
    if (!f) return -errno;
    while (fgets(line, sizeof(line), f)) {
        struct sv_entry en; unsigned long long size;
        if (line[0] == ';' || sscanf(line, "%64s %llu %159[^\n]", en.sha, &size, en.path) != 3 || strlen(en.sha) != 64 || en.path[0] != '/') continue;
        if (cat->n == cat->cap) {
            unsigned cap = cat->cap ? cat->cap * 2 : 256;
            struct sv_entry *grown = realloc(cat->e, cap * sizeof(*grown));
            if (!grown) { fclose(f); return -ENOMEM; }
            cat->e = grown; cat->cap = cap;
        }
        cat->e[cat->n++] = en;
    }
    e = ferror(f) ? -EIO : 0;
    fclose(f);
    return e;
}
/* APPLIED.TXT, up to cap - 1 bytes and a NUL; -errno. fx-updatedist round 7: on the running system
 * C:\SYSTEM\UPDATE is SYSTEM-only and the kernel reads the file for the session (op UPDATE_CACHE READ); another
 * root (a drive checked offline, the host test's folder) is read as a file. */
static int sv_applied(const char *root, char *text, size_t cap)
{
#if defined(__CIUKIOS__) && !defined(__linux__)   /* recovery.h: <ciuki/recovery.h> */
    if (!root || !root[0]) {
        size_t n = 0;
        if (ciuki_update_read("APPLIED.TXT", text, cap - 1, &n, NULL, NULL)) return -errno;
        text[n] = 0;
        return 0;
    }
#endif
    char p[512];
    if (sv_full(p, sizeof(p), root, SV_UPDATE_APPLIED)) return -ENAMETOOLONG;
    FILE *f = fopen(p, "r");
    if (!f) return -errno;
    size_t n = fread(text, 1, cap - 1, f);
    int e = ferror(f) ? -EIO : 0;          /* round 8: a read error is not an empty APPLIED.TXT */
    fclose(f); text[e ? 0 : n] = 0;
    return e;
}
/* 1: SFC.LST is the one the last signed update named; 0: no update yet (the image's own baseline); -1: mismatch.
 * fx-updatedist round 8 (review r7 finding 2): SV_CATALOG_UNKNOWN when APPLIED.TXT or SFC.LST cannot be read now
 * (EBUSY while an update operation runs, EIO, ENOMEM): the trust is not known, which is not a mismatch. Only an
 * absent APPLIED.TXT means that no update was installed; an absent SFC.LST after an update stays a mismatch. */
static int sv_catalog_trust(const char *root)
{
    char p[512], text[200], hex[65];
    int e = sv_applied(root, text, sizeof(text));
    if (e) return e == -ENOENT ? 0 : SV_CATALOG_UNKNOWN;
    const char *id = strstr(text, "identity=");
    if (!id || sv_full(p, sizeof(p), root, SFC_LIST)) return -1;
    if ((e = sv_hash(p, hex))) return e == -ENOENT ? -1 : SV_CATALOG_UNKNOWN;
    return !strncasecmp(id + 9, hex, 64) ? 1 : -1;
}

int sv_match(const char *pattern, const char *name)
{
    if (!*pattern) return !*name;
    if (*pattern == '*') {
        for (const char *s = name;; s++) { if (sv_match(pattern + 1, s)) return 1; if (!*s) return 0; }
    }
    if (!*name) return 0;
    if (*pattern != '?' && (*pattern | 32) != (*name | 32) && *pattern != *name) return 0;
    return sv_match(pattern + 1, name + 1);
}
static int sv_system_type(const char *name)
{
    static const char *const types[] = {"*.elf", "*.exe", "*.dll", "*.sys", "*.drv", "*.vxd", "*.com", "*.cpl", "*.ocx", "*.cup"};
    for (unsigned i = 0; i < sizeof(types) / sizeof(types[0]); i++) if (sv_match(types[i], name)) return 1;
    return 0;
}
static int sv_listed(const struct sv_catalog *cat, const char *path)
{
    for (unsigned i = 0; i < cat->n; i++) if (!strcasecmp(cat->e[i].path, path)) return 1;
    return 0;
}
static void sv_add(struct sv_walk *w, const char *path, enum sv_status status, const struct stat *st)
{
    struct sv_result *r = w->r;
    if (!(r->count % 64)) {
        struct sv_file *grown = realloc(r->files, (r->count + 64) * sizeof(*grown));
        if (!grown) { w->error = -ENOMEM; return; }
        r->files = grown;
    }
    struct sv_file *f = &r->files[r->count++];
    memset(f, 0, sizeof(*f));
    snprintf(f->path, sizeof(f->path), "%s", path);
    f->status = status; f->size = (uint64_t)st->st_size; f->modified = (int64_t)st->st_mtime;
}
static void sv_file(struct sv_walk *w, const char *path, const char *full, const struct stat *st)
{
    struct sv_result *r = w->r;
    r->scanned++;
    const struct sv_entry *hit = NULL;
    if (r->catalog >= 0) for (unsigned i = 0; i < w->cat->n && !hit; i++) if (!strcasecmp(w->cat->e[i].path, path)) hit = &w->cat->e[i];
    if (!hit) { r->unsigned_files++; sv_add(w, path, SV_UNSIGNED, st); return; }
    char hex[65];
    if (!sv_hash(full, hex) && !strcasecmp(hex, hit->sha)) { r->signed_files++; return; }
    r->unsigned_files++; sv_add(w, path, SV_MODIFIED, st);
}
static void sv_walk_dir(struct sv_walk *w, const char *dir, int recurse, unsigned depth)
{
    char full[512];
    if (depth > 24 || sv_full(full, sizeof(full), w->root, dir)) return;
    DIR *d = opendir(full);
    if (!d) return;                     /* unreadable (sealed) folders are not scanned, as Sigverif skips them */
    struct dirent *de;
    while (!w->error && (de = readdir(d))) {
        if (ciuki_walk_entry_view(de)) continue;
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char path[400], file[512]; struct stat st;
        int n = snprintf(path, sizeof(path), "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", de->d_name);
        if (n < 0 || (size_t)n >= sizeof(path) || sv_full(file, sizeof(file), w->root, path) || stat(file, &st)) continue;
        if (S_ISDIR(st.st_mode)) { if (recurse) sv_walk_dir(w, path, recurse, depth + 1); continue; }
        if (!S_ISREG(st.st_mode)) continue;
        const char *pattern = w->o->pattern;   /* "*.*" is every file, as in the Windows dialog */
        /* system files: the catalogue's files, every program under /Programs (native programs have no extension)
         * and the executable types of Windows (Sigverif's system file types) */
        int wanted = w->o->system ? sv_system_type(de->d_name) || !strncasecmp(path, "/Programs/", 10) || sv_listed(w->cat, path)
                                  : !pattern[0] || !strcmp(pattern, "*.*") || sv_match(pattern, de->d_name);
        if (!wanted) continue;
        sv_file(w, path, file, &st);
    }
    closedir(d);
}

int sv_scan(const char *root, const struct sv_options *o, struct sv_result *out)
{
    memset(out, 0, sizeof(*out));
    if (!o || (!o->system && o->folder[0] != '/')) return -EINVAL;
    struct sv_catalog cat = {0};
    int e = sv_catalog_load(root, &cat);
    if (e && e != -ENOENT) { free(cat.e); return e; }
    out->catalog = e ? -1 : sv_catalog_trust(root);
    struct sv_walk w = {root, o, &cat, out, 0};
    if (o->system) { sv_walk_dir(&w, "/System", 1, 0); sv_walk_dir(&w, "/Programs", 1, 0); }
    else sv_walk_dir(&w, o->folder, o->subfolders, 0);
    free(cat.e);
    if (w.error) { sv_free(out); return w.error; }
    return 0;
}
void sv_free(struct sv_result *r) { free(r->files); r->files = NULL; r->count = 0; }

int sv_log(const char *root, const char *log, const struct sv_options *o, const struct sv_result *r, int append, int64_t now)
{
    char p[512];
    int e = sv_full(p, sizeof(p), root, log && *log ? log : SV_LOG); if (e) return e;
    FILE *f = fopen(p, append ? "a" : "w");
    if (!f) return -errno;
    time_t t = (time_t)now; struct tm tm; char when[40] = "?";
    if (localtime_r(&t, &tm)) strftime(when, sizeof(when), "%Y-%m-%d at %H:%M", &tm);
    fprintf(f, "CiukiOS Signature Verification\r\n\r\nLog file generated on %s\r\n", when);   /* l10n-ignore: log file */
    fprintf(f, "Scan results: Total files: %u, Signed: %u, Unsigned: %u, Not scanned: 0\r\n", r->scanned, r->signed_files, r->unsigned_files);   /* l10n-ignore */
    fprintf(f, "Catalog: %s\r\n", r->catalog > 0 ? "SFC.LST, verified against the signed update package" :   /* l10n-ignore */
            r->catalog == 0 ? "SFC.LST, the installed image baseline" :   /* l10n-ignore */
            r->catalog == SV_CATALOG_UNKNOWN ? "not checked (the update record or SFC.LST could not be read now; try again later)" :   /* l10n-ignore */
            "not trusted (SFC.LST does not match the signed update package)");   /* l10n-ignore */
    if (o->system) fprintf(f, "Search: system files\r\n\r\n");   /* l10n-ignore */
    else fprintf(f, "Search path: %s%s, pattern: %s\r\n\r\n", o->folder, o->subfolders ? " (with subfolders)" : "", o->pattern);   /* l10n-ignore */
    fprintf(f, "%-60s %-16s %s\r\n", "File", "Modified", "Status");   /* l10n-ignore */
    for (unsigned i = 0; i < r->count; i++) {
        char date[20] = "?"; t = (time_t)r->files[i].modified;
        if (localtime_r(&t, &tm)) strftime(date, sizeof(date), "%Y-%m-%d", &tm);
        fprintf(f, "%-60s %-16s %s\r\n", r->files[i].path, date, r->files[i].status == SV_MODIFIED ? "Modified after signing" : "Not signed");   /* l10n-ignore */
    }
    fprintf(f, "\r\n");
    e = ferror(f) ? -EIO : 0;
    if (fclose(f) && !e) e = -errno;
    return e;
}
