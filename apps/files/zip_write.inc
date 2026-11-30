/* SPDX-License-Identifier: MIT. fx-explorerperf round 5: writable compressed (zipped) folders, included by zip.c.
 *
 * Windows XP's Compressed Folders are writable: "Moving files and folders to or from compressed folders works the
 * same as with normal uncompressed folders" (Microsoft KB 306531, How to manage compressed (zipped) folders in
 * Windows XP). files_zip_update applies one edit to an archive (members removed with everything below them, one
 * member or folder renamed, a new folder, files and folders added from disk) by writing a new archive to a temporary
 * file beside it and replacing the archive with it only when it is complete and on the disk: a cancel, a full disk,
 * a failure or a power cut before the replacement leaves the original archive as it was (lead decision 1, round 5).
 * The replacement is one POSIX rename, which replaces an existing file in one FAT transaction on CiukiOS
 * (apps/registry/restart_work.c px_rename: FAT_TX_RENAME_REPLACE) and atomically on POSIX hosts.
 *
 * Every structure is written as PKWARE APPNOTE.TXT 6.3.10 defines it
 * (https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT):
 * - 4.3.7 local file header; 4.3.12 central directory file header; 4.3.16 end of central directory record;
 * - 4.3.14 Zip64 end of central directory record and 4.3.15 its locator, written only when a count, size or offset
 *   does not fit the 16/32-bit fields (4.4.1.4: the field is then 0xFFFF or 0xFFFFFFFF);
 * - 4.5.3 Zip64 extended information extra field (0x0001): in a local header with BOTH sizes, in a central header
 *   only the fields that overflow, in the fixed order original size, compressed size, offset;
 * - 4.4.2/4.4.3 version made by (MS-DOS, 2.0, as Windows XP's zipfldr) and version needed (1.0 stored, 2.0 a folder
 *   or deflate, 4.5 Zip64); 4.4.4 general purpose flags: bit 3 (data descriptor) is cleared on every record written
 *   here (the sizes are in the local header; a member copied from an archive that used a descriptor loses it), bit 11
 *   (EFS, UTF-8 names) is set on a new name with bytes above 0x7F (CiukiOS names are UTF-8);
 * - 4.4.5 compression method 8 (deflate, RFC 1951, zlib 1.3.1 raw deflate) for added files, 0 for empty files and
 *   folders; 4.4.6 MS-DOS date and time (local time); 4.4.7 CRC-32; 4.4.15 external attributes (MS-DOS 0x20
 *   archive, 0x10 folder); 4.4.17 names with forward slashes, a folder's ending in '/';
 * - 4.6.9 the Info-ZIP Unicode Path extra field (0x7075) of a renamed member is dropped (it names the old path);
 *   the Info-ZIP extended timestamp (0x5455, Info-ZIP extrafld.txt, listed in APPNOTE 4.6.1) gives an added file
 *   its exact UTC modification time (ciukizip_entry_mtime reads it first, as UnZip 6.0 does).
 * A kept member's compressed bytes are copied as they are (no recompression): its CRC-32, sizes, method, flags,
 * times, attributes and extra fields (but 0x0001, rewritten as needed) are the original central record's; its local
 * extra field is the original local header's. An archive with data before its first record (a self-extractor stub)
 * or spanning disks is not rewritten (-ENOTSUP). */
#include "../../sdk/libzip/zlib.h"
#define ZW_CHUNK (64u << 10)
#define ZW_CD_MAX (64u << 20)            /* a central directory read whole (about 600,000 members) */
#define ZW_ZIP64_RESERVE 0xFF000000ull   /* an added file this large gets a Zip64 local field up front (deflate may grow it) */
static uint16_t zw_get16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t zw_get32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t zw_get64(const unsigned char *p) { return (uint64_t)zw_get32(p) | (uint64_t)zw_get32(p + 4) << 32; }
static void zw_put16(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void zw_put32(unsigned char *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i)); }
static void zw_put64(unsigned char *p, uint64_t v) { for (unsigned i = 0; i < 8; i++) p[i] = (unsigned char)(v >> (8 * i)); }

enum { ZW_KEPT = 0, ZW_ADDED, ZW_FOLDER };
struct zw_entry {
    int kind, directory, removed, renamed, replaced;
    char *path;                  /* '/' separators, no trailing '/': matching and conflicts (ASCII case folded) */
    char *name;                  /* the name written (a folder's ends in '/'); NULL: the original's */
    char *source;                /* ZW_ADDED: the file's fm_vfs path */
    const unsigned char *raw, *extra, *comment;   /* ZW_KEPT: the original central name, extra field, comment */
    uint16_t raw_len, extra_len, comment_len;
    uint16_t made_by, needed, flags, method, time, date, internal;
    uint32_t crc, external;
    uint64_t csize, usize, offset;   /* ZW_KEPT: the original's; after writing: the new archive's */
    int64_t mtime;               /* ZW_ADDED and ZW_FOLDER from disk: Unix time, 0 unknown */
};
struct zw_plan {
    struct zw_entry *v; unsigned count, capacity;
    unsigned char *cd; size_t cd_len;
    unsigned char *comment; uint16_t comment_len;
    void *slots; unsigned mask, used; /* struct zw_slot: live paths and the folders they imply (zw_find) */
    unsigned files; uint64_t bytes;   /* progress totals */
};
static void zw_plan_free(struct zw_plan *p)
{
    for (unsigned i = 0; i < p->count; i++) { free(p->v[i].path); free(p->v[i].name); free(p->v[i].source); }
    free(p->v); free(p->cd); free(p->comment); free(p->slots); memset(p, 0, sizeof(*p));
}
static int zw_push(struct zw_plan *p, struct zw_entry **out)
{
    if (p->count == p->capacity) {
        unsigned cap = p->capacity ? p->capacity * 2 : 64;
        if (cap > UINT_MAX / 2 / sizeof(*p->v)) return -ENOMEM;
        struct zw_entry *v = realloc(p->v, (size_t)cap * sizeof(*v)); if (!v) return -ENOMEM;
        p->v = v; p->capacity = cap;
    }
    *out = &p->v[p->count++]; memset(*out, 0, sizeof(**out)); return 0;
}
static char *zw_strndup(const char *s, size_t n) { char *c = malloc(n + 1); if (c) { memcpy(c, s, n); c[n] = 0; } return c; }
static int zw_fold_eq(const char *a, const char *b) { while (*a && fold((unsigned char)*a) == fold((unsigned char)*b)) { a++; b++; } return !*a && !*b; }
/* a is b or below it (b/...) */
static int zw_under(const char *a, const char *b)
{
    size_t n = strlen(b);
    for (size_t i = 0; i < n; i++) if (!a[i] || fold((unsigned char)a[i]) != fold((unsigned char)b[i])) return 0;
    return !a[n] || a[n] == '/';
}
static uint32_t zw_hash(const char *s, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) h = (h ^ fold((unsigned char)s[i])) * 16777619u; return h; }

/* ---- reading the original archive (APPNOTE 4.3.16, 4.3.15, 4.3.14, 4.3.12) ---- */
static int zw_pread(int fd, uint64_t at, void *buf, size_t len)
{
    unsigned char *b = buf;
    while (len) {
        if (at > (uint64_t)INT64_MAX) return -EFBIG;
        ssize_t got = pread(fd, b, len, (off_t)at);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return errno ? -errno : -EIO;
        if (!got) return -EILSEQ;   /* the archive ends inside a record */
        b += got; len -= (size_t)got; at += (uint64_t)got;
    }
    return 0;
}
/* The Zip64 extra field (4.5.3) of a central record: the fields whose 32-bit value is 0xFFFFFFFF, in order. */
static int zw_zip64_central(struct zw_entry *e)
{
    int need_u = e->usize == 0xFFFFFFFFu, need_c = e->csize == 0xFFFFFFFFu, need_o = e->offset == 0xFFFFFFFFu;
    if (!need_u && !need_c && !need_o) return 0;
    for (size_t at = 0; at + 4 <= e->extra_len;) {
        uint16_t id = zw_get16(e->extra + at), size = zw_get16(e->extra + at + 2);
        if (at + 4 + size > e->extra_len) break;
        if (id == 1) {
            const unsigned char *f = e->extra + at + 4; size_t left = size;
            if (need_u) { if (left < 8) return -EILSEQ; e->usize = zw_get64(f); f += 8; left -= 8; }
            if (need_c) { if (left < 8) return -EILSEQ; e->csize = zw_get64(f); f += 8; left -= 8; }
            if (need_o) { if (left < 8) return -EILSEQ; e->offset = zw_get64(f); }
            return 0;
        }
        at += 4u + size;
    }
    return -EILSEQ;
}
static int zw_read(struct zw_plan *p, int fd, uint64_t size)
{
    size_t n = size < ZIP_TAIL ? (size_t)size : ZIP_TAIL;
    if (n < 22) return -EILSEQ;
    unsigned char *tail = malloc(n); if (!tail) return -ENOMEM;
    int error = zw_pread(fd, size - n, tail, n);
    uint64_t base = size - n; size_t i = n - 22 + 1; int found = 0;
    while (!error && !found && i-- > 0) found = tail[i] == 'P' && tail[i + 1] == 'K' && tail[i + 2] == 5 && tail[i + 3] == 6 && zw_get16(tail + i + 20) <= n - i - 22;
    if (!error && !found) error = -EILSEQ;
    uint64_t entries = 0, cd_size = 0, cd_offset = 0, cd_end = base + i;
    if (!error) {
        const unsigned char *e = tail + i;
        if (zw_get16(e + 4) || zw_get16(e + 6) || zw_get16(e + 8) != zw_get16(e + 10)) error = -ENOTSUP;   /* spanned */
        entries = zw_get16(e + 10); cd_size = zw_get32(e + 12); cd_offset = zw_get32(e + 16);
        p->comment_len = zw_get16(e + 20);
        if (p->comment_len && !(p->comment = malloc(p->comment_len))) error = -ENOMEM;
        else if (p->comment_len) memcpy(p->comment, e + 22, p->comment_len);
    }
    if (!error && i >= 20 && zw_get32(tail + i - 20) == 0x07064b50u) {   /* 4.3.15 locator, 4.3.14 record */
        const unsigned char *l = tail + i - 20; uint64_t at = zw_get64(l + 8);
        if (zw_get32(l + 4) || zw_get32(l + 16) > 1) error = -ENOTSUP;
        unsigned char r[56];
        if (!error && (at + sizeof(r) > base + i - 20)) error = -EILSEQ;
        if (!error) error = zw_pread(fd, at, r, sizeof(r));
        if (!error && zw_get32(r) != 0x06064b50u) error = -EILSEQ;
        if (!error && (zw_get32(r + 16) || zw_get32(r + 20) || zw_get64(r + 24) != zw_get64(r + 32))) error = -ENOTSUP;
        if (!error) { entries = zw_get64(r + 32); cd_size = zw_get64(r + 40); cd_offset = zw_get64(r + 48); cd_end = at; }
    } else if (!error && (entries == 0xFFFFu || cd_size == 0xFFFFFFFFu || cd_offset == 0xFFFFFFFFu)) error = -EILSEQ;
    free(tail);
    /* No stub before the first record and nothing between the directory and its end records. */
    if (!error && (cd_offset > cd_end || cd_end - cd_offset != cd_size)) error = -ENOTSUP;
    if (!error && cd_size > ZW_CD_MAX) error = -ENOMEM;
    if (!error && entries > (uint64_t)cd_size / 46u) error = -EILSEQ;
    if (!error && cd_size) {
        if (!(p->cd = malloc((size_t)cd_size))) error = -ENOMEM;
        else { p->cd_len = (size_t)cd_size; error = zw_pread(fd, cd_offset, p->cd, p->cd_len); }
    }
    size_t at = 0;
    for (uint64_t k = 0; !error && k < entries; k++) {
        if (at + 46 > p->cd_len || zw_get32(p->cd + at) != 0x02014b50u) { error = -EILSEQ; break; }
        const unsigned char *h = p->cd + at;
        uint16_t nl = zw_get16(h + 28), ml = zw_get16(h + 30), kl = zw_get16(h + 32);
        if (at + 46u + nl + ml + kl > p->cd_len || !nl) { error = -EILSEQ; break; }
        struct zw_entry *e; if ((error = zw_push(p, &e))) break;
        e->kind = ZW_KEPT;
        e->made_by = zw_get16(h + 4); e->needed = zw_get16(h + 6); e->flags = zw_get16(h + 8); e->method = zw_get16(h + 10);
        e->time = zw_get16(h + 12); e->date = zw_get16(h + 14); e->crc = zw_get32(h + 16);
        e->csize = zw_get32(h + 20); e->usize = zw_get32(h + 24);
        e->internal = zw_get16(h + 36); e->external = zw_get32(h + 38); e->offset = zw_get32(h + 42);
        e->raw = h + 46; e->raw_len = nl; e->extra = h + 46 + nl; e->extra_len = ml; e->comment = h + 46 + nl + ml; e->comment_len = kl;
        if (zw_get16(h + 34) && zw_get16(h + 34) != 0xFFFFu) { error = -ENOTSUP; break; }   /* starts on another disk */
        if ((error = zw_zip64_central(e))) break;
        if (e->offset > cd_offset || e->csize > cd_offset - e->offset) { error = -EILSEQ; break; }
        /* the reader's normalisation (zip.c index_build): '\' separates, a trailing '/' marks a folder */
        if (!(e->path = zw_strndup((const char *)e->raw, nl))) { error = -ENOMEM; break; }
        for (char *c = e->path; *c; c++) if (*c == '\\') *c = '/';
        size_t len = strlen(e->path);
        if (len != nl) { error = -EPERM; break; }   /* a NUL inside a name */
        if (e->path[len - 1] == '/') { e->directory = 1; e->path[--len] = 0; }
        if (((e->external >> 16) & 0170000u) == 0040000u) e->directory = 1;
        if (!len || strstr(e->path, "//") || e->path[0] == '/') { error = -EPERM; break; }
        at += 46u + nl + ml + kl;
    }
    return error;
}

/* ---- the plan: what the new archive holds ----
 * A hash of every live entry's path and of each folder its path implies ("a/b/c" also names "a" and "a/b"):
 * slot = entry + 1 and the length of the prefix it stands for. */
struct zw_slot { uint32_t entry, length; };
static int zw_slot_put(struct zw_plan *p, uint32_t entry, uint32_t length)
{
    struct zw_slot *s = (struct zw_slot *)p->slots;
    unsigned at = zw_hash(p->v[entry].path, length) & p->mask;
    while (s[at].entry) at = (at + 1) & p->mask;
    s[at] = (struct zw_slot){entry + 1, length}; p->used++; return 0;
}
static int zw_index_entry(struct zw_plan *p, uint32_t i);
static int zw_index_grow(struct zw_plan *p)
{
    unsigned want = 64;
    for (unsigned i = 0; i < p->count; i++) if (!p->v[i].removed) for (const char *c = p->v[i].path; *c; c++) want += *c == '/';
    want += p->count;
    unsigned cap = 1024; while (cap < want * 2u) cap *= 2;
    free(p->slots); p->used = 0;
    p->slots = calloc(cap, sizeof(struct zw_slot)); if (!p->slots) { p->mask = 0; return -ENOMEM; }
    p->mask = cap - 1;
    for (unsigned i = 0; i < p->count; i++) if (!p->v[i].removed) zw_index_entry(p, i);
    return 0;
}
static int zw_index_entry(struct zw_plan *p, uint32_t i)
{
    const char *path = p->v[i].path; size_t n = strlen(path), parts = 1;
    for (size_t k = 0; k < n; k++) parts += path[k] == '/';
    if ((p->used + parts + 1) * 2 > p->mask + 1) return zw_index_grow(p);   /* rebuilds with i too */
    for (size_t k = 0; k < n; k++) if (path[k] == '/') zw_slot_put(p, i, (uint32_t)k);
    return zw_slot_put(p, i, (uint32_t)n);
}
/* 0 nothing at path; 1 a file; 2 a folder (its own record or implied by a deeper name). *entry: the live record
 * at path, or -1. */
static int zw_find(const struct zw_plan *p, const char *path, int *entry)
{
    size_t n = strlen(path); int kind = 0; *entry = -1;
    if (!p->mask) return 0;
    const struct zw_slot *s = (const struct zw_slot *)p->slots;
    for (unsigned at = zw_hash(path, n) & p->mask; s[at].entry; at = (at + 1) & p->mask) {
        const struct zw_entry *e = &p->v[s[at].entry - 1];
        if (e->removed || s[at].length != n || fold_cmp_n(path, e->path, n)) continue;
        if (strlen(e->path) == n) { *entry = (int)(s[at].entry - 1); return e->directory ? 2 : 1; }
        kind = 2;
    }
    return kind;
}
static int zw_exists(const struct zw_plan *p, const char *path) { int e; return zw_find(p, path, &e); }
static int zw_name_ok(const char *name)
{
    return name && name[0] && !strchr(name, '/') && !strchr(name, '\\') && !fm_valid_name(name) && ciukizip_safe_name(name) &&
           name[strlen(name) - 1] != '.' && name[strlen(name) - 1] != ' ' && strlen(name) < FM_NAME;
}
static int zw_folder_entry(struct zw_plan *p, const char *path, int64_t mtime)
{
    struct zw_entry *e; int error = zw_push(p, &e); if (error) return error;
    e->kind = ZW_FOLDER; e->directory = 1; e->mtime = mtime;
    size_t n = strlen(path);
    if (!(e->path = zw_strndup(path, n)) || !(e->name = malloc(n + 2))) return -ENOMEM;
    memcpy(e->name, path, n); e->name[n] = '/'; e->name[n + 1] = 0;
    return zw_index_entry(p, p->count - 1);
}
/* Additions: a file or a folder with everything below it (fm_vfs), as `path` inside the archive. */
struct zw_walk { const struct fm_vfs *fs; struct zw_plan *p; struct files_zip_edit *edit; const char *archive; unsigned depth; int error; };
static int zw_add(struct zw_walk *w, const char *source, const struct fm_meta *m, const char *path);
struct zw_children { char **v; unsigned count, cap; };
static int zw_child(const char *name, const struct fm_meta *meta, void *ctx)
{
    (void)meta; struct zw_children *c = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 0;
    if (c->count == c->cap) {
        unsigned cap = c->cap ? c->cap * 2 : 32; char **v = realloc(c->v, (size_t)cap * sizeof(*v)); if (!v) return -ENOMEM;
        c->v = v; c->cap = cap;
    }
    return (c->v[c->count] = strdup(name)) ? (c->count++, 0) : -ENOMEM;
}
static int zw_add(struct zw_walk *w, const char *source, const struct fm_meta *m, const char *path)
{
    struct zw_plan *p = w->p; struct files_zip_edit *edit = w->edit;
    if (strlen(path) >= FM_PATH || strlen(path) > CIUKIZIP_NAME_MAX - 1) return -ENAMETOOLONG;
    /* the archive cannot hold itself (Windows refuses a copy of a folder into itself the same way) */
    if (fm_same_path(source, w->archive) || fm_beneath(w->archive, source)) return -EINVAL;
    int k, there = zw_find(p, path, &k);
    if (m->type == FM_DIR) {
        if (there == 1) { snprintf(edit->conflict, sizeof(edit->conflict), "%s", fm_basename(path)); return -ENOTDIR; }
        if (!there) { int error = zw_folder_entry(p, path, m->modified); if (error) return error; p->v[p->count - 1].kind = ZW_ADDED; p->files++; }
        if (++w->depth > 64) return -ENAMETOOLONG;   /* deeper than any path FM_PATH holds */
        struct zw_children c = {0};
        int error = w->fs->list(w->fs->ctx, source, FM_LIST_NAMES_ONLY, zw_child, &c);
        char *child = error ? NULL : malloc(FM_PATH), *inside = error ? NULL : malloc(FM_PATH);
        if (!error && (!child || !inside)) error = -ENOMEM;
        for (unsigned i = 0; !error && i < c.count; i++) {
            struct fm_meta cm;
            error = fm_join(child, source, c.v[i]);
            if (!error && snprintf(inside, FM_PATH, "%s/%s", path, c.v[i]) >= FM_PATH) error = -ENAMETOOLONG;
            if (!error) error = w->fs->stat_path(w->fs->ctx, child, &cm);
            if (!error && cm.type != FM_DIR && cm.type != FM_FILE) continue;   /* devices and the like are not archived */
            if (!error) error = zw_add(w, child, &cm, inside);
        }
        for (unsigned i = 0; i < c.count; i++) free(c.v[i]);
        free(c.v); free(child); free(inside); w->depth--;
        return error;
    }
    if (m->type != FM_FILE) return -EINVAL;
    if (there == 2) { snprintf(edit->conflict, sizeof(edit->conflict), "%s", fm_basename(path)); return -EISDIR; }
    if (there == 1) {
        if (!(edit->flags & FILES_ZIP_REPLACE) || p->v[k].kind != ZW_KEPT) { snprintf(edit->conflict, sizeof(edit->conflict), "%s", fm_basename(path)); return -EEXIST; }
        p->v[k].removed = p->v[k].replaced = 1;   /* "Would you like to replace the existing file?" Yes */
    }
    struct zw_entry *e; int error = zw_push(p, &e); if (error) return error;
    e->kind = ZW_ADDED; e->usize = m->size; e->mtime = m->modified;
    size_t n = strlen(path);
    if (!(e->path = zw_strndup(path, n)) || !(e->name = zw_strndup(path, n)) || !(e->source = strdup(source))) return -ENOMEM;
    p->files++; p->bytes += m->size;
    return zw_index_entry(p, p->count - 1);
}
static int zw_plan_edit(struct zw_plan *p, const struct fm_vfs *fs, const char *archive, struct files_zip_edit *edit)
{
    int error = zw_index_grow(p); if (error) return error;
    const char *folder = edit->folder ? edit->folder : "";
    size_t fl = strlen(folder);
    if (fl && (folder[fl - 1] != '/' || folder[0] == '/' || !ciukizip_safe_name(folder))) return -EINVAL;
    char base[FM_PATH]; if (fl >= sizeof(base)) return -ENAMETOOLONG;
    memcpy(base, folder, fl); base[fl ? fl - 1 : 0] = 0;   /* without its trailing '/' */
    if (base[0] && zw_exists(p, base) != 2) return -ENOENT;
    /* Removed: each named member with everything below it; its folder keeps existing (below). */
    for (unsigned r = 0; r < edit->remove_count; r++) {
        unsigned hits = 0;
        for (unsigned i = 0; i < p->count; i++) if (!p->v[i].removed && zw_under(p->v[i].path, edit->remove[r])) { p->v[i].removed = 1; hits++; }
        if (!hits) { snprintf(edit->conflict, sizeof(edit->conflict), "%s", fm_basename(edit->remove[r])); return -ENOENT; }
    }
    if (edit->remove_count && (error = zw_index_grow(p))) return error;   /* the removed paths and the folders only they implied go */
    if (edit->rename_from) {
        const char *from = edit->rename_from, *slash = strrchr(from, '/');
        if (!zw_name_ok(edit->rename_to)) return -EINVAL;
        char target[FM_PATH]; int n = snprintf(target, sizeof(target), "%.*s%s", slash ? (int)(slash - from + 1) : 0, from, edit->rename_to);
        if (n < 0 || n >= (int)sizeof(target)) return -ENAMETOOLONG;
        if (!strcmp(target, from)) { if (!zw_exists(p, from)) return -ENOENT; goto renamed; }   /* the same name: nothing to write */
        if (!zw_fold_eq(target, from) && zw_exists(p, target)) { snprintf(edit->conflict, sizeof(edit->conflict), "%s", edit->rename_to); return -EEXIST; }
        size_t from_len = strlen(from), target_len = (size_t)n; unsigned hits = 0;
        for (unsigned i = 0; i < p->count; i++) {
            struct zw_entry *e = &p->v[i];
            if (e->removed || !zw_under(e->path, from)) continue;
            size_t rest = strlen(e->path) - from_len;
            if (target_len + rest + 2 > FM_PATH || target_len + rest + 1 > CIUKIZIP_NAME_MAX) return -ENAMETOOLONG;
            char *path = malloc(target_len + rest + 1), *name = malloc(target_len + rest + 2);
            if (!path || !name) { free(path); free(name); return -ENOMEM; }
            memcpy(path, target, target_len); memcpy(path + target_len, e->path + from_len, rest + 1);
            memcpy(name, path, target_len + rest); name[target_len + rest] = e->directory ? '/' : 0; name[target_len + rest + (e->directory ? 1 : 0)] = 0;
            free(e->path); free(e->name); e->path = path; e->name = name; e->renamed = 1; hits++;
        }
        if (!hits) return -ENOENT;
        if ((error = zw_index_grow(p))) return error;
    }
renamed:
    if (edit->mkdir) {
        if (!zw_name_ok(edit->mkdir)) return -EINVAL;
        char path[FM_PATH]; int n = snprintf(path, sizeof(path), "%s%s", folder, edit->mkdir);
        if (n < 0 || n >= (int)sizeof(path)) return -ENAMETOOLONG;
        if (zw_exists(p, path)) { snprintf(edit->conflict, sizeof(edit->conflict), "%s", edit->mkdir); return -EEXIST; }
        if ((error = zw_folder_entry(p, path, 0))) return error;
        p->files++;
    }
    struct zw_walk w = {fs, p, edit, archive, 0, 0};
    char *path = edit->add_count ? malloc(FM_PATH) : NULL;
    if (edit->add_count && !path) return -ENOMEM;
    for (unsigned i = 0; !error && i < edit->add_count; i++) {
        struct fm_meta m; const char *name = fm_basename(edit->add[i]);
        if (!zw_name_ok(name)) { error = -EINVAL; break; }
        if (snprintf(path, FM_PATH, "%s%s", folder, name) >= FM_PATH) { error = -ENAMETOOLONG; break; }
        error = fs->stat_path(fs->ctx, edit->add[i], &m);
        if (!error) error = zw_add(&w, edit->add[i], &m, path);
    }
    free(path);
    if (error) return error;
    /* A folder that held only removed members stays, as its own record (Explorer does not take the folder away
     * when its last file is deleted or moved out). */
    for (unsigned r = 0; r < edit->remove_count; r++) {
        const char *slash = strrchr(edit->remove[r], '/'); if (!slash) continue;
        char parent[FM_PATH]; size_t n = (size_t)(slash - edit->remove[r]);
        if (n >= sizeof(parent)) return -ENAMETOOLONG;
        memcpy(parent, edit->remove[r], n); parent[n] = 0;
        int removed_too = 0;
        for (unsigned q = 0; q < edit->remove_count; q++) if (zw_under(parent, edit->remove[q])) removed_too = 1;
        if (!removed_too && !zw_exists(p, parent) && (error = zw_folder_entry(p, parent, 0))) return error;
    }
    return 0;
}

/* ---- writing ---- */
struct zw_out {
    int fd, error; uint64_t at;          /* bytes written so far: the next record's offset */
    unsigned char *buf; size_t used;
    const struct files_zip_progress *progress; unsigned files, total_files; uint64_t bytes, total;
};
static int zw_flush(struct zw_out *o)
{
    size_t done = 0;
    while (!o->error && done < o->used) {
        ssize_t put = write(o->fd, o->buf + done, o->used - done);
        if (put < 0 && errno == EINTR) continue;
        if (put <= 0) o->error = put < 0 && errno ? -errno : -EIO;
        else done += (size_t)put;
    }
    o->used = 0; return o->error;
}
static int zw_write(struct zw_out *o, const void *data, size_t n)
{
    const unsigned char *b = data;
    while (!o->error && n) {
        if (o->used == ZW_CHUNK && zw_flush(o)) break;
        size_t take = ZW_CHUNK - o->used < n ? ZW_CHUNK - o->used : n;
        memcpy(o->buf + o->used, b, take); o->used += take; b += take; n -= take; o->at += take;
    }
    return o->error;
}
static int zw_cancelled(const struct zw_out *o) { return o->progress && o->progress->cancelled && o->progress->cancelled(o->progress->ctx); }
static void zw_report(struct zw_out *o, const char *name)
{
    if (o->progress && o->progress->update) o->progress->update(o->progress->ctx, o->files, o->total_files, o->bytes, o->total, name);
}
/* An extra field without the blocks of the ids in drop[] (0-terminated). */
static size_t zw_filter_extra(unsigned char *out, const unsigned char *in, size_t n, const uint16_t *drop)
{
    size_t used = 0;
    for (size_t at = 0; at + 4 <= n;) {
        uint16_t id = zw_get16(in + at), size = zw_get16(in + at + 2);
        if (at + 4 + size > n) break;   /* a malformed tail is not copied */
        int keep = 1; for (const uint16_t *d = drop; *d; d++) if (*d == id) keep = 0;
        if (keep) { memcpy(out + used, in + at, 4u + size); used += 4u + size; }
        at += 4u + size;
    }
    return used;
}
static int zw_utf8(const char *s) { for (; *s; s++) if ((unsigned char)*s >= 0x80) return 1; return 0; }
static void zw_dos_time(int64_t when, uint16_t *time_out, uint16_t *date_out)
{
    /* 4.4.6: MS-DOS format, the zipper's local time; before 1980 (or unknown): 1980-01-01 00:00 */
    time_t t = when > 315532800 ? (time_t)when : (time_t)315532800; struct tm tm;
    if (!localtime_r(&t, &tm) || tm.tm_year < 80) { *time_out = 0; *date_out = (1u << 5) | 1u; return; }
    if (tm.tm_year > 207) tm.tm_year = 207;
    *time_out = (uint16_t)((unsigned)tm.tm_hour << 11 | (unsigned)tm.tm_min << 5 | (unsigned)tm.tm_sec / 2u);
    *date_out = (uint16_t)((unsigned)(tm.tm_year - 80) << 9 | (unsigned)(tm.tm_mon + 1) << 5 | (unsigned)tm.tm_mday);
}
/* The local header (4.3.7) of e, written at o->at; zip64_local: a Zip64 field with both sizes (4.5.3). */
static int zw_local(struct zw_out *o, struct zw_entry *e, const unsigned char *extra, size_t extra_len, int zip64_local)
{
    const char *name = e->name ? e->name : NULL; size_t nl = name ? strlen(name) : e->raw_len;
    unsigned char h[30 + 20];
    uint16_t needed = e->needed; if (zip64_local && needed < 45) needed = 45;
    zw_put32(h, 0x04034b50u); zw_put16(h + 4, needed); zw_put16(h + 6, e->flags); zw_put16(h + 8, e->method);
    zw_put16(h + 10, e->time); zw_put16(h + 12, e->date); zw_put32(h + 14, e->crc);
    zw_put32(h + 18, zip64_local ? 0xFFFFFFFFu : (uint32_t)e->csize); zw_put32(h + 22, zip64_local ? 0xFFFFFFFFu : (uint32_t)e->usize);
    zw_put16(h + 26, (uint32_t)nl); zw_put16(h + 28, (uint32_t)(extra_len + (zip64_local ? 20 : 0)));
    int error = zw_write(o, h, 30);
    if (!error) error = zw_write(o, name ? (const void *)name : (const void *)e->raw, nl);
    if (!error && extra_len) error = zw_write(o, extra, extra_len);
    if (!error && zip64_local) {
        unsigned char z[20]; zw_put16(z, 1); zw_put16(z + 2, 16); zw_put64(z + 4, e->usize); zw_put64(z + 12, e->csize);
        error = zw_write(o, z, sizeof(z));
    }
    return error;
}
/* A member of the original archive: a new local header and its compressed bytes as they are. */
static int zw_copy(struct zw_out *o, int in, struct zw_entry *e, unsigned char *scratch)
{
    unsigned char h[30]; int error = zw_pread(in, e->offset, h, sizeof(h));
    if (!error && zw_get32(h) != 0x04034b50u) error = -EILSEQ;
    if (error) return error;
    uint16_t nl = zw_get16(h + 26), ml = zw_get16(h + 28);
    uint64_t data = e->offset + 30u + nl + ml;
    unsigned char *local = ml ? malloc(ml) : NULL, *extra = ml ? malloc(ml) : NULL;
    if (ml && (!local || !extra)) error = -ENOMEM;
    if (!error && ml) error = zw_pread(in, e->offset + 30u + nl, local, ml);
    static const uint16_t drop_plain[] = {0x0001, 0}, drop_renamed[] = {0x0001, 0x7075, 0};
    size_t extra_len = error || !ml ? 0 : zw_filter_extra(extra, local, ml, e->renamed ? drop_renamed : drop_plain);
    free(local);
    uint64_t offset = o->at;
    e->flags &= (uint16_t)~0x0008u;   /* the sizes are in the local header: no data descriptor (4.4.4 bit 3) */
    if (e->renamed && zw_utf8(e->name)) e->flags |= 0x0800u;
    if (!error) error = zw_local(o, e, extra, extra_len, e->usize >= 0xFFFFFFFFu || e->csize >= 0xFFFFFFFFu);
    free(extra);
    for (uint64_t left = e->csize; !error && left;) {
        if (zw_cancelled(o)) return -ECANCELED;
        size_t n = left < ZW_CHUNK ? (size_t)left : ZW_CHUNK;
        error = zw_pread(in, data, scratch, n);
        if (!error) error = zw_write(o, scratch, n);
        data += n; left -= n; o->bytes += n;
        zw_report(o, e->name ? e->name : e->path);
    }
    e->offset = offset;
    return error;
}
/* A file from disk, deflated (4.4.5 method 8; an empty file is the 2-byte final empty block); its header gets the CRC
 * and sizes afterwards (the archive is written to a file of its own, so no data descriptor is needed). */
static int zw_store(struct zw_out *o, const struct fm_vfs *fs, struct zw_entry *e, unsigned char *scratch)
{
    zw_dos_time(e->mtime, &e->time, &e->date);
    e->made_by = 20; e->external = 0x20u;   /* MS-DOS 2.0 (4.4.2); the archive attribute (4.4.15) */
    e->flags = zw_utf8(e->name) ? 0x0800u : 0;
    e->method = 8; e->needed = 20;
    /* Info-ZIP extended timestamp: flags 1 (modification time), the time as a 32-bit Unix time */
    unsigned char ut[9]; size_t ut_len = 0;
    if (e->mtime > 0 && e->mtime <= INT32_MAX) { zw_put16(ut, 0x5455); zw_put16(ut + 2, 5); ut[4] = 1; zw_put32(ut + 5, (uint32_t)e->mtime); ut_len = 9; }
    int zip64 = e->usize >= ZW_ZIP64_RESERVE;
    uint64_t header = o->at; e->offset = header; e->crc = 0; e->csize = 0; e->usize = 0;
    int error = zw_local(o, e, ut, ut_len, zip64);
    if (error) return error;
    int fd = fs->open(fs->ctx, e->source, 0); if (fd < 0) return fd;
    z_stream z; memset(&z, 0, sizeof(z));
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) { fs->close(fs->ctx, fd); return -ENOMEM; }
    unsigned char *packed = malloc(ZW_CHUNK);
    if (!packed) error = -ENOMEM;
    uLong crc = crc32(0L, Z_NULL, 0);
    for (int end = 0; !error && !end;) {
        if (zw_cancelled(o)) { error = -ECANCELED; break; }
        int got = fs->read(fs->ctx, fd, scratch, ZW_CHUNK);
        if (got == -EINTR) continue;
        if (got < 0) { error = got; break; }
        end = !got;
        crc = crc32(crc, scratch, (uInt)got); e->usize += (unsigned)got;
        z.next_in = scratch; z.avail_in = (uInt)got;
        int rc;
        do {   /* zlib's usage example (zpipe.c): until a call leaves output space */
            z.next_out = packed; z.avail_out = ZW_CHUNK;
            rc = deflate(&z, end ? Z_FINISH : Z_NO_FLUSH);
            if (rc == Z_STREAM_ERROR) { error = -EIO; break; }
            size_t made = ZW_CHUNK - z.avail_out;
            if (made) { error = zw_write(o, packed, made); e->csize += made; }
        } while (!error && z.avail_out == 0);
        if (!error && end && rc != Z_STREAM_END) error = -EIO;
        o->bytes += (unsigned)got; zw_report(o, e->name);
    }
    deflateEnd(&z); free(packed);
    int closed = fs->close(fs->ctx, fd); if (!error) error = closed;
    if (error) return error;
    if (!zip64 && (e->usize >= 0xFFFFFFFFu || e->csize >= 0xFFFFFFFFu)) return -EFBIG;   /* grew past the reserve while read */
    e->crc = (uint32_t)crc;
    /* the header's CRC-32 and sizes (4.3.7), or its Zip64 field's sizes (4.5.3) */
    if ((error = zw_flush(o))) return error;
    unsigned char fix[12]; zw_put32(fix, e->crc);
    zw_put32(fix + 4, zip64 ? 0xFFFFFFFFu : (uint32_t)e->csize); zw_put32(fix + 8, zip64 ? 0xFFFFFFFFu : (uint32_t)e->usize);
    ssize_t put = pwrite(o->fd, fix, sizeof(fix), (off_t)(header + 14));
    if (put != (ssize_t)sizeof(fix)) return put < 0 && errno ? -errno : -EIO;
    if (zip64) {
        unsigned char z64[16]; zw_put64(z64, e->usize); zw_put64(z64 + 8, e->csize);
        put = pwrite(o->fd, z64, sizeof(z64), (off_t)(header + 30 + strlen(e->name) + ut_len + 4));
        if (put != (ssize_t)sizeof(z64)) return put < 0 && errno ? -errno : -EIO;
        if (e->needed < 45) e->needed = 45;
    }
    return 0;
}
static int zw_folder(struct zw_out *o, struct zw_entry *e)
{
    zw_dos_time(e->mtime, &e->time, &e->date);
    e->made_by = 20; e->needed = 20; e->method = 0; e->crc = 0; e->csize = e->usize = 0; e->external = 0x10u;
    e->flags = zw_utf8(e->name) ? 0x0800u : 0;
    e->offset = o->at;
    return zw_local(o, e, NULL, 0, 0);
}
/* The central record (4.3.12) of e, with the Zip64 fields it needs (4.5.3). */
static int zw_central(struct zw_out *o, const struct zw_entry *e, unsigned char *scratch)
{
    const char *name = e->name; size_t nl = name ? strlen(name) : e->raw_len;
    int zu = e->usize >= 0xFFFFFFFFu, zc = e->csize >= 0xFFFFFFFFu, zo = e->offset >= 0xFFFFFFFFu;
    size_t extra_len = 0;
    if (e->kind == ZW_KEPT) {
        static const uint16_t drop_plain[] = {0x0001, 0}, drop_renamed[] = {0x0001, 0x7075, 0};
        extra_len = zw_filter_extra(scratch, e->extra, e->extra_len, e->renamed ? drop_renamed : drop_plain);
    } else if (e->kind == ZW_ADDED && !e->directory && e->mtime > 0 && e->mtime <= INT32_MAX) {
        zw_put16(scratch, 0x5455); zw_put16(scratch + 2, 5); scratch[4] = 1; zw_put32(scratch + 5, (uint32_t)e->mtime); extra_len = 9;
    }
    if (zu || zc || zo) {
        unsigned char *z = scratch + extra_len; size_t at = 4;
        if (zu) { zw_put64(z + at, e->usize); at += 8; }
        if (zc) { zw_put64(z + at, e->csize); at += 8; }
        if (zo) { zw_put64(z + at, e->offset); at += 8; }
        zw_put16(z, 1); zw_put16(z + 2, (uint32_t)(at - 4)); extra_len += at;
    }
    if (extra_len > 0xFFFFu) return -E2BIG;
    uint16_t needed = e->needed; if ((zu || zc || zo) && needed < 45) needed = 45;
    unsigned char h[46];
    zw_put32(h, 0x02014b50u); zw_put16(h + 4, e->made_by); zw_put16(h + 6, needed); zw_put16(h + 8, e->flags); zw_put16(h + 10, e->method);
    zw_put16(h + 12, e->time); zw_put16(h + 14, e->date); zw_put32(h + 16, e->crc);
    zw_put32(h + 20, zc ? 0xFFFFFFFFu : (uint32_t)e->csize); zw_put32(h + 24, zu ? 0xFFFFFFFFu : (uint32_t)e->usize);
    zw_put16(h + 28, (uint32_t)nl); zw_put16(h + 30, (uint32_t)extra_len); zw_put16(h + 32, e->kind == ZW_KEPT ? e->comment_len : 0);
    zw_put16(h + 34, 0); zw_put16(h + 36, e->kind == ZW_KEPT ? e->internal : 0); zw_put32(h + 38, e->external);
    zw_put32(h + 42, zo ? 0xFFFFFFFFu : (uint32_t)e->offset);
    int error = zw_write(o, h, sizeof(h));
    if (!error) error = zw_write(o, name ? (const void *)name : (const void *)e->raw, nl);
    if (!error && extra_len) error = zw_write(o, scratch, extra_len);
    if (!error && e->kind == ZW_KEPT && e->comment_len) error = zw_write(o, e->comment, e->comment_len);
    return error;
}
/* 4.3.14-4.3.16: the end records, Zip64 ones when a count, size or offset needs them. */
static int zw_end(struct zw_out *o, uint64_t entries, uint64_t cd_offset, const struct zw_plan *p)
{
    uint64_t cd_size = o->at - cd_offset; int error = 0;
    int zip64 = entries >= 0xFFFFu || cd_size >= 0xFFFFFFFFu || cd_offset >= 0xFFFFFFFFu;
    if (zip64) {
        uint64_t record = o->at; unsigned char r[56], l[20];
        zw_put32(r, 0x06064b50u); zw_put64(r + 4, 44); zw_put16(r + 12, 45); zw_put16(r + 14, 45); zw_put32(r + 16, 0); zw_put32(r + 20, 0);
        zw_put64(r + 24, entries); zw_put64(r + 32, entries); zw_put64(r + 40, cd_size); zw_put64(r + 48, cd_offset);
        zw_put32(l, 0x07064b50u); zw_put32(l + 4, 0); zw_put64(l + 8, record); zw_put32(l + 16, 1);
        error = zw_write(o, r, sizeof(r)); if (!error) error = zw_write(o, l, sizeof(l));
    }
    unsigned char e[22];
    zw_put32(e, 0x06054b50u); zw_put16(e + 4, 0); zw_put16(e + 6, 0);
    zw_put16(e + 8, zip64 ? 0xFFFFu : (uint32_t)entries); zw_put16(e + 10, zip64 ? 0xFFFFu : (uint32_t)entries);
    zw_put32(e + 12, zip64 ? 0xFFFFFFFFu : (uint32_t)cd_size); zw_put32(e + 16, zip64 ? 0xFFFFFFFFu : (uint32_t)cd_offset);
    zw_put16(e + 20, p->comment_len);
    if (!error) error = zw_write(o, e, sizeof(e));
    if (!error && p->comment_len) error = zw_write(o, p->comment, p->comment_len);
    return error;
}
/* A temporary file beside the archive, created exclusively: "<folder>/~ZWnnnnn.TMP". */
static int zw_temp(const char *archive, char out[FM_PATH], int *fd)
{
    static unsigned counter; char folder[FM_PATH];
    int error = fm_parent(folder, archive); if (error) return error;
    for (unsigned attempt = 0; attempt < 64; attempt++) {
        unsigned n = (((unsigned)getpid() * 7919u) + __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED)) % 100000u;
        int w = snprintf(out, FM_PATH, "%s%s~ZW%05u.TMP", folder, strcmp(folder, "/") ? "/" : "", n);
        if (w < 0 || w >= FM_PATH) return -ENAMETOOLONG;
        *fd = open(out, O_RDWR | O_CREAT | O_EXCL, 0644);
        if (*fd >= 0) return 0;
        if (errno != EEXIST) return errno ? -errno : -EIO;
    }
    return -EEXIST;
}
/* The cached member index of archive goes (the next listing reads the new archive). */
static void zw_forget(const char *archive)
{
    pthread_mutex_lock(&zip_cache_lock);
    for (unsigned i = 0; i < ZIP_CACHE_SLOTS; i++) if (zip_cache[i] && !strcmp(zip_cache[i]->path, archive)) cache_drop(i);
    pthread_mutex_unlock(&zip_cache_lock);
}
/* Removes a moved source with everything below it (fm_vfs), deepest first. */
static int zw_remove_source(const struct fm_vfs *fs, const char *path, unsigned depth)
{
    struct fm_meta m; int error = fs->stat_path(fs->ctx, path, &m);
    if (error) return error == -ENOENT ? 0 : error;
    if (m.type != FM_DIR) return fs->unlink(fs->ctx, path);
    if (depth > 64) return -ENAMETOOLONG;   /* deeper than any path FM_PATH holds */
    struct zw_children c = {0};
    error = fs->list(fs->ctx, path, FM_LIST_NAMES_ONLY, zw_child, &c);
    char *child = error ? NULL : malloc(FM_PATH);
    if (!error && !child) error = -ENOMEM;
    for (unsigned i = 0; !error && i < c.count; i++) { error = fm_join(child, path, c.v[i]); if (!error) error = zw_remove_source(fs, child, depth + 1); }
    for (unsigned i = 0; i < c.count; i++) free(c.v[i]);
    free(c.v); free(child);
    return error ? error : fs->rmdir(fs->ctx, path);
}
int files_zip_update(const struct fm_vfs *fs, const char *archive, struct files_zip_edit *edit, const struct files_zip_progress *progress)
{
    if (!fs || !archive || archive[0] != '/' || strlen(archive) >= FM_PATH || !edit) return -EINVAL;
    edit->conflict[0] = 0; edit->move_error = 0;
    edit->written = edit->removed = edit->added = 0;
    struct zw_plan p = {0};
    int in = -1, error = 0;
    struct stat st;
    if (edit->flags & FILES_ZIP_CREATE) {
        if (!stat(archive, &st)) return -EEXIST;
        if (errno != ENOENT) return errno ? -errno : -EIO;
    } else {
        /* only an archive the reader takes is rewritten (the same refusals: zip.c index_build) */
        struct zip_index *x; error = index_get(archive, 0, NULL, &x);
        if (!error) { error = x->error; index_release(x); }
        if (!error) { in = open(archive, O_RDONLY); if (in < 0) error = errno ? -errno : -EIO; }
        if (!error && fstat(in, &st)) error = errno ? -errno : -EIO;
        if (!error && !S_ISREG(st.st_mode)) error = -EISDIR;
        if (!error) error = zw_read(&p, in, (uint64_t)st.st_size);
        if (error) { if (in >= 0) close(in); zw_plan_free(&p); return error; }
    }
    unsigned original = p.count;
    error = zw_plan_edit(&p, fs, archive, edit);
    unsigned entries = 0;
    for (unsigned i = 0; i < p.count; i++) if (!p.v[i].removed) entries++;
    for (unsigned i = 0; i < original; i++) if (p.v[i].removed && !p.v[i].replaced) edit->removed++;
    int changed = !error && (entries != original || p.count != original);
    for (unsigned i = 0; !changed && !error && i < p.count; i++) changed = p.v[i].renamed;
    if (!error && !changed && !(edit->flags & FILES_ZIP_CREATE)) { close(in); zw_plan_free(&p); return 0; }   /* nothing to write */
    struct zw_out o = {.fd = -1, .progress = progress};
    char temp[FM_PATH]; temp[0] = 0;
    unsigned char *scratch = NULL;
    if (!error) {
        o.buf = malloc(ZW_CHUNK); scratch = malloc(ZW_CHUNK > 0x10000u + 64u ? ZW_CHUNK : 0x10000u + 64u);
        if (!o.buf || !scratch) error = -ENOMEM;
    }
    if (!error) error = zw_temp(archive, temp, &o.fd);
    if (!error) {
        for (unsigned i = 0; i < p.count; i++) {
            if (p.v[i].removed) continue;
            o.total_files++;
            o.total += p.v[i].kind == ZW_KEPT ? p.v[i].csize : p.v[i].kind == ZW_ADDED && !p.v[i].directory ? p.v[i].usize : 0;
        }
        zw_report(&o, "");
    }
    for (unsigned i = 0; !error && i < p.count; i++) {
        struct zw_entry *e = &p.v[i];
        if (e->removed) continue;
        if (zw_cancelled(&o)) { error = -ECANCELED; break; }
        if (progress && progress->member) progress->member(progress->ctx, e->name ? e->name : e->path, e->kind == ZW_KEPT ? e->csize : e->usize);
        if (e->kind == ZW_KEPT) error = zw_copy(&o, in, e, scratch);
        else if (e->directory) error = zw_folder(&o, e);
        else error = zw_store(&o, fs, e, scratch);
        if (!error) { o.files++; zw_report(&o, e->name ? e->name : e->path); if (e->kind != ZW_KEPT) edit->added++; }
    }
    uint64_t cd_offset = o.at;
    for (unsigned i = 0; !error && i < p.count; i++) if (!p.v[i].removed) error = zw_central(&o, &p.v[i], scratch);
    if (!error) error = zw_end(&o, entries, cd_offset, &p);
    if (!error) error = zw_flush(&o);
    if (!error && fsync(o.fd)) error = errno ? -errno : -EIO;   /* on the disk before it replaces anything */
    if (o.fd >= 0 && close(o.fd) && !error) error = errno ? -errno : -EIO;
    if (in >= 0) close(in);
    if (!error && (edit->flags & FILES_ZIP_CREATE) && !stat(archive, &st)) error = -EEXIST;   /* created meanwhile */
    if (!error && zw_cancelled(&o)) error = -ECANCELED;   /* the last moment a Cancel still leaves the archive as it was */
    if (!error && rename(temp, archive)) error = errno ? -errno : -EIO;
    if (error && temp[0]) unlink(temp);
    if (!error) {
        char folder[FM_PATH];   /* the directory entry too, on a POSIX host (CiukiOS's FSYNC already flushed the volume) */
        if (!fm_parent(folder, archive)) { int d = open(folder, O_RDONLY); if (d >= 0) { (void)fsync(d); close(d); } }
        edit->written = 1;
    }
    zw_forget(archive);
    free(o.buf); free(scratch);
    /* A move into the archive: the sources go once the archive holding them is on the disk. */
    for (unsigned i = 0; !error && (edit->flags & FILES_ZIP_MOVE) && i < edit->add_count; i++) {
        int e = zw_remove_source(fs, edit->add[i], 0);
        if (e && !edit->move_error) edit->move_error = e;
    }
    zw_plan_free(&p);
    return error;
}
