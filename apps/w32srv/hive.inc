/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 *
 * fx-xf5: the registry service side of RegLoadKey, RegUnLoadKey, RegSaveKey
 * and RegReplaceKey (W32R_HIVE, protocol in w32/server.h). Included by
 * registry.c (static helpers of the typed tree), as libreg includes
 * winreg.inc, so every program that links the service keeps its link line.
 *
 * Sources (docs/validation/fx-xf5.md): Microsoft Learn RegLoadKeyA,
 * RegUnLoadKeyA, RegSaveKeyA, RegReplaceKeyA, RegRestoreKeyA; the Win32 SDK
 * text of the Windows 95/98 era (Windows 95 notes: no security privileges,
 * RegSaveKey on an existing file fails with ERROR_REGISTRY_IO_FAILED,
 * RegRestoreKey unsupported); Microsoft KB 214775 (RegReplaceKey on a user
 * profile hive returns ERROR_INVALID_PARAMETER on Windows 95/98/Me); Wine
 * 10.0 server/registry.c load_registry/unload_registry/save_registry and
 * dlls/advapi32/tests/registry.c test_reg_load_key; libyal libcreg
 * "Windows 9x Registry File (CREG) format" through sdk/libreg/winreg.inc.
 *
 * This service (the SYSTEM broker) never opens a path a client names.
 * Round 3 (lead decision 1, the Windows NT model: ReactOS CmLoadKey opens
 * the hive and its .LOG in the caller's security context and keeps the
 * handles, HvSyncHive writes the log first, then the hive): the client
 * opens the hive file and <file>.LOG with its own rights in its own view
 * and hands the open files over its link (kernel call 101
 * CIUKI_SECURITY_SERVICE_FILE, s->handed.take); the service reads and
 * writes the hive only through those descriptors: the log record of the
 * whole image, the hive in place, the log cleared. A loaded hive's path is
 * recorded as an opaque string (RegLoadKey's "file in use", adoption).
 *
 * Round 2 (lead decision 4): the loaded hives are also kept in the
 * service's own record LOADED.CRG.<slot> beside the machine hive (round 3:
 * every loaded hive, committed by the hives' lazy rule and by wr_flush
 * before their files are written), and mounted again at the next start of
 * the service in the same boot (round 3 decision 2: a record of an earlier
 * boot is dropped), so a killed or restarted broker loses no committed
 * change; the owner's RegLoadKey (adoption) or RegUnLoadKey hands the
 * files again. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#define WINREG_API static __attribute__((unused))
#include "../../sdk/libreg/winreg.h"
#include "../../sdk/libreg/winreg.inc"
_Static_assert(W32R_HIVE_MAX == WINREG_FILE_MAX, "W32R_HIVE_MAX is the CREG file limit");

#define HIVE_MAGIC "CIUKIREP"
#define HIVE_RECORD 16u   /* magic, length, CRC-32 of the image */

/* ---- stages ------------------------------------------------------------------------------ */
static struct wr_hive_stage *stage_find(struct wr_server *s, uint32_t pid)
{
    for (unsigned i = 0; i < W32R_HIVE_STAGES; i++) if (s->stages[i].bytes && s->stages[i].pid == pid) return &s->stages[i];
    return NULL;
}
static void stage_drop(struct wr_hive_stage *g)
{
    if (!g) return;
    free(g->bytes); memset(g, 0, sizeof(*g));
}
/* Takes `bytes` (malloc'd image) as pid's complete stage: 0 or 8. */
static uint32_t stage_put(struct wr_server *s, uint32_t pid, uint8_t *bytes, size_t n)
{
    stage_drop(stage_find(s, pid));
    for (unsigned i = 0; i < W32R_HIVE_STAGES; i++) if (!s->stages[i].bytes) {
        s->stages[i] = (struct wr_hive_stage){.pid = pid, .size = n, .filled = n, .bytes = bytes};
        return 0;
    }
    free(bytes); return 8;
}
void wr_hive_exit(struct wr_server *s, uint32_t pid) { stage_drop(stage_find(s, pid)); }
static void hive_files_close(struct wr_server *, struct wr_file_hive *);   /* round 3, below */
static void hive_free(struct wr_server *s)
{
    for (unsigned i = 0; i < W32R_HIVE_STAGES; i++) stage_drop(&s->stages[i]);
    for (unsigned f = 0; s->files && f < s->file_count; f++) { hive_files_close(s, &s->files[f]); free(s->files[f].path); }
    free(s->files); s->files = NULL; s->file_count = 0;
}

/* ---- character sets ------------------------------------------------------------------------
 * The service keeps REG_SZ, REG_EXPAND_SZ and REG_MULTI_SZ as UTF-16LE; a
 * Windows 9x hive stores them as ANSI (Windows-1252, the code page the
 * pinned REGEDIT4 path of winreg.inc uses). Each code unit maps to one byte
 * and back, NULs included, so REG_MULTI_SZ lists and terminators survive. */
static uint8_t unit_ansi(uint32_t u)
{
    if (u < 0x80 || (u >= 0xa0 && u < 0x100)) return (uint8_t)u;
    for (unsigned i = 0; i < 32; i++) if (cp1252[i] == u) return (uint8_t)(0x80 + i);
    return '?';
}
static uint32_t ansi_unit(uint8_t c) { return c >= 0x80 && c < 0xa0 ? cp1252[c - 0x80] : c; }
static int string_value(uint32_t type) { return type == 1 || type == 2 || type == 7; }

/* ---- CREG image -> typed tree ----------------------------------------------------------------- */
struct hive_build { struct wr_server *s; struct wr_key *top; unsigned hive; };
static struct wr_key *build_key(struct hive_build *b, const char *path)
{
    struct wr_key *k = b->top; char part[W32R_NAME];
    while (*path) {
        const char *end = strchr(path, '\\'); size_t n = end ? (size_t)(end - path) : strlen(path);
        if (!n || n >= sizeof(part)) { errno = EINVAL; return NULL; }
        memcpy(part, path, n); part[n] = 0;
        struct wr_key *c = wr_child(b->s, k, part);
        if (!c) {
            if (!wr_name(part)) { errno = EINVAL; return NULL; }
            c = wr_add_key(b->s, k, part, b->hive);
            if (!c) { errno = E2BIG; return NULL; }   /* depth, path length, hive text or memory */
        }
        k = c; path += n; if (*path) path++;
    }
    return k;
}
static int build_sink(void *context, const struct winreg_event *e)
{
    struct hive_build *b = context;
    struct wr_key *k = build_key(b, e->key); if (!k) return -1;
    if (e->op == WINREG_KEY) return 0;
    if (e->op != WINREG_VALUE) return fail(EINVAL);
    struct bytes out = {0}; uint32_t type = e->type;
    if (type == WR_TYPE_SZ) { utf16_put(&out, e->data); put16(&out, 0); }          /* UTF-8 text, NUL */
    else if (string_value(type)) for (size_t i = 0; i < e->size; i++) put16(&out, ansi_unit(((const uint8_t *)e->data)[i]));
    else {
        /* Windows 9x stores any type; the service has 0, 3 and 4 besides the
         * strings, so another type is kept as REG_BINARY bytes. */
        if (type != 0 && type != 3 && type != 4) type = 3;
        put(&out, e->data, e->size);
    }
    if (out.error || out.n > W32R_DATA) { free(out.p); return fail(out.error == ENOMEM ? ENOMEM : E2BIG); }
    uint32_t r = wr_put(b->s, k, e->name, type, out.p, (uint32_t)out.n);
    free(out.p);
    return r ? fail(r == 8 ? E2BIG : EINVAL) : 0;
}
/* Parses image into scratch server c (zeroed, owned by the caller, freed with
 * wr_destroy) under its root `root`, below a key named `name` (NULL: at the
 * root itself), so names, depth and path lengths are checked exactly as at
 * the place the branch will hang. 0 with *top, 1009 not a CREG hive, 8. */
static uint32_t hive_parse(struct wr_server *c, unsigned root, const char *name, const uint8_t *image, size_t n,
                           struct wr_key **top)
{
    if (!creg_signature(image, n)) return 1009;
    c->roots[root] = wr_add_key(c, NULL, root ? "HKU" : "HKLM", root);
    if (!c->roots[root]) return 8;
    struct wr_key *k = name ? wr_add_key(c, c->roots[root], name, root) : c->roots[root];
    if (!k) return 8;
    struct hive_build b = {c, k, root};
    errno = 0;
    if (creg_parse(image, n, build_sink, &b)) return errno == E2BIG || errno == ENOMEM ? 8 : 1009;
    *top = k; return 0;
}
/* The exact text accounting of hive h as built incrementally (wr_add_key,
 * wr_put): each key's escaped path, each value's cost. */
static size_t hive_text(struct wr_server *s, unsigned h)
{
    size_t n = 0;
    for (struct wr_key *k = s->keys; k; k = k->next) if (k->hive == h && !k->deleted) {
        n += key_path_size(k) + 3;
        for (struct wr_value *v = k->values; v; v = v->next) n += value_cost(v);
    }
    return n;
}

/* ---- typed tree -> CREG image ----------------------------------------------------------------- */
struct hive_node { struct wr_key *key; uintptr_t parent; size_t order; };
struct hive_save { struct wr_server *s; struct wr_key *top; struct hive_node *nodes; size_t count; char *path; };
static int node_order(const void *a, const void *b)
{
    const struct hive_node *x = a, *y = b;
    if (x->parent != y->parent) return x->parent < y->parent ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}
static int save_values(struct wr_key *k, const char *path, winreg_emit emit, void *out)
{
    for (struct wr_value *v = k->values; v; v = v->next) {
        struct bytes data = {0};
        if (string_value(v->type)) for (uint32_t i = 0; i + 1 < v->bytes; i += 2) {
            uint32_t u = v->data[i] | (uint32_t)v->data[i + 1] << 8;
            /* a surrogate pair is one character Windows-1252 lacks: one '?' */
            if (u >= 0xd800 && u < 0xdc00 && i + 3 < v->bytes) {
                uint32_t d = v->data[i + 2] | (uint32_t)v->data[i + 3] << 8;
                if (d >= 0xdc00 && d < 0xe000) i += 2;
            }
            uint8_t c = unit_ansi(u); put(&data, &c, 1);   /* an odd trailing byte is not a character */
        }
        else put(&data, v->data, v->bytes);
        if (data.error) { free(data.p); return fail(data.error); }
        struct winreg_event e = {WINREG_VALUE_RAW, path, v->name, v->type, data.p, data.n};
        int r = emit(out, &e); free(data.p);
        if (r) return -1;
    }
    return 0;
}
static int save_branch(struct hive_save *w, struct wr_key *k, size_t length, winreg_emit emit, void *out)
{
    struct winreg_event e = {WINREG_KEY, w->path, "", 0, NULL, 0};
    if (emit(out, &e) || save_values(k, w->path, emit, out)) return -1;
    size_t lo = 0, hi = w->count;   /* first node whose parent is k */
    while (lo < hi) { size_t m = (lo + hi) / 2; if (w->nodes[m].parent < (uintptr_t)k) lo = m + 1; else hi = m; }
    for (size_t i = lo; i < w->count && w->nodes[i].parent == (uintptr_t)k; i++) {
        struct wr_key *c = w->nodes[i].key; size_t n = strlen(c->name), at = length;
        if (at + n + 2 > W32R_PATH) return fail(E2BIG);
        if (at) w->path[at++] = '\\';
        memcpy(w->path + at, c->name, n + 1);
        if (save_branch(w, c, at + n, emit, out)) return -1;
        w->path[length] = 0;
    }
    return 0;
}
static int save_walk(void *context, winreg_emit emit, void *out)
{
    struct hive_save *w = context; w->path[0] = 0;
    return save_branch(w, w->top, 0, emit, out);
}
static int descends(const struct wr_key *k, const struct wr_key *top)
{
    for (k = k->parent; k; k = k->parent) if (k == top) return 1;
    return 0;
}
/* The CREG image of top's branch: the keys of top's own hive that the
 * caller may read (a nested hive's keys are not part of it, as Windows saves
 * one hive's cells); `all` (round 3, the service writing a loaded hive to
 * its own file): every key of that hive. 0 with *image, or 8. */
static uint32_t hive_image(struct wr_server *s, struct wr_key *top, int all, uint8_t **image, size_t *bytes)
{
    struct hive_save w = {s, top, NULL, 0, malloc(W32R_PATH)};
    size_t cap = 0; uint32_t result = 8;
    if (!w.path) return 8;
    for (unsigned l = 0; l < 2; l++)
        for (struct wr_key *k = l ? stash_of(s, top) : s->keys; k; k = k->next) {
            if (k->deleted || k->hive != top->hive || !descends(k, top) || (!all && wr_key_policy(s, k, 0))) continue;
            if (w.count == cap) {
                size_t grown = cap ? cap * 2 : 64; struct hive_node *n = realloc(w.nodes, grown * sizeof(*n));
                if (!n) goto done;
                w.nodes = n; cap = grown;
            }
            w.nodes[w.count] = (struct hive_node){k, (uintptr_t)k->parent, w.count}; w.count++;
        }
    if (w.count) qsort(w.nodes, w.count, sizeof(*w.nodes), node_order);
    errno = 0;
    *image = creg_write(save_walk, &w, bytes);
    result = *image ? 0 : 8;
done:
    free(w.nodes); free(w.path); return result;
}

/* ---- round 3: the handed files ----------------------------------------------------------------
 * Descriptors of files a client opened and handed over its link; NULL
 * members of s->handed use POSIX. Each returns 0 or -errno (pread/pwrite:
 * the bytes). */
static long hio_pread(struct wr_server *s, int fd, void *b, size_t n, uint64_t at)
{
    if (s->handed.pread) return s->handed.pread(s->handed.context, fd, b, n, at);
    ssize_t r = pread(fd, b, n, (off_t)at); return r < 0 ? -errno : (long)r;
}
static long hio_pwrite(struct wr_server *s, int fd, const void *b, size_t n, uint64_t at)
{
    if (s->handed.pwrite) return s->handed.pwrite(s->handed.context, fd, b, n, at);
    ssize_t r = pwrite(fd, b, n, (off_t)at); return r < 0 ? -errno : (long)r;
}
static int hio_truncate(struct wr_server *s, int fd, uint64_t n)
{
    if (s->handed.truncate) return s->handed.truncate(s->handed.context, fd, n);
    return ftruncate(fd, (off_t)n) ? -errno : 0;
}
static int hio_sync(struct wr_server *s, int fd)
{
    if (s->handed.sync) return s->handed.sync(s->handed.context, fd);
    return fsync(fd) ? -errno : 0;
}
static void hio_close(struct wr_server *s, int fd)
{
    if (fd < 0) return;
    if (s->handed.close) s->handed.close(s->handed.context, fd); else close(fd);
}
static void hive_files_close(struct wr_server *s, struct wr_file_hive *f)
{
    if (f->file) hio_close(s, f->file - 1);
    if (f->log) hio_close(s, f->log - 1);
    f->file = f->log = 0;
}
static int hio_write_all(struct wr_server *s, int fd, const void *data, size_t n, uint64_t at)
{
    const uint8_t *p = data;
    while (n) {
        long w = hio_pwrite(s, fd, p, n, at);
        if (w < 0) return (int)w;
        if (!w) return -EIO;
        p += w; n -= (size_t)w; at += (uint64_t)w;
    }
    return 0;
}
/* The whole file from offset 0, at most limit + 1 bytes (*n > limit: larger). */
static int hio_read_all(struct wr_server *s, int fd, size_t limit, uint8_t **out, size_t *n)
{
    size_t cap = 65536, have = 0; uint8_t *b = malloc(cap);
    if (!b) return -ENOMEM;
    while (have <= limit) {
        if (have == cap) {
            size_t grown = cap * 2 > limit + 1 ? limit + 1 : cap * 2;
            uint8_t *g = grown > cap ? realloc(b, grown) : NULL;
            if (!g) { free(b); return -ENOMEM; }
            b = g; cap = grown;
        }
        long r = hio_pread(s, fd, b + have, cap - have, have);
        if (r < 0) { free(b); return (int)r; }
        if (!r) break;
        have += (size_t)r;
    }
    *out = b; *n = have; return 0;
}
/* The log record (CiukiOS's; NT's .LOG holds dirty regf blocks, a CREG file
 * has no sequence numbers): "CIUKIHLG", version 1, the image's length, its
 * CRC-32, 8 zero bytes, the CRC-32 of the 28 bytes before it; the image. */
#define HLOG_MAGIC "CIUKIHLG"
#define HLOG_HEADER 32u
static void put_le32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void hlog_header(uint8_t h[HLOG_HEADER], const uint8_t *image, size_t n)
{
    memset(h, 0, HLOG_HEADER); memcpy(h, HLOG_MAGIC, 8);
    put_le32(h + 8, 1); put_le32(h + 12, (uint32_t)n); put_le32(h + 16, wr_crc(image, n));
    put_le32(h + 28, wr_crc(h, 28));
}
static size_t hlog_valid(const uint8_t *b, size_t n)
{
    if (n < HLOG_HEADER || memcmp(b, HLOG_MAGIC, 8) || le32(b + 8) != 1 || le32(b + 20) || le32(b + 24) ||
        le32(b + 28) != wr_crc(b, 28)) return 0;
    uint32_t length = le32(b + 12);
    if (length < 32 || length > W32R_HIVE_MAX || n - HLOG_HEADER < length || le32(b + 16) != wr_crc(b + HLOG_HEADER, length)) return 0;
    return length;
}
/* The hive in place, then the log cleared (a failure to clear it is only
 * logged: the log then holds the hive's own image). 0 or -errno. */
static int hive_store_file(struct wr_server *s, struct wr_file_hive *f, const uint8_t *image, size_t n)
{
    int fd = f->file - 1, e;
    if ((e = hio_write_all(s, fd, image, n, 0)) || (e = hio_truncate(s, fd, n)) || (e = hio_sync(s, fd))) return e;
    if (f->log && (hio_truncate(s, f->log - 1, 0) || hio_sync(s, f->log - 1)))
        s->io.log(s->io.opaque, "[win32] registry loaded-hive log clear failed");
    return 0;
}
/* Writes image to f's files in the NT order (ReactOS HvSyncHive): the log
 * record, flushed; the hive in place, flushed; the log cleared. Without a
 * log (it could not be opened, as NT tolerates) the hive is written in
 * place. 0 or -errno. */
static int hive_store(struct wr_server *s, struct wr_file_hive *f, const uint8_t *image, size_t n)
{
    if (f->log) {
        uint8_t h[HLOG_HEADER]; hlog_header(h, image, n);
        int fd = f->log - 1, e;
        if ((e = hio_write_all(s, fd, h, sizeof(h), 0)) || (e = hio_write_all(s, fd, image, n, HLOG_HEADER)) ||
            (e = hio_truncate(s, fd, HLOG_HEADER + n)) || (e = hio_sync(s, fd))) return e;
    }
    return hive_store_file(s, f, image, n);
}
/* At load, NT's recovery: a complete log record is the image a cut write
 * of the hive was storing: it replaces *image and is written to the hive
 * now; a torn record (a cut log write: the hive is intact) is cut. 0, or
 * 1016 when the recovered image cannot be written. */
static uint32_t hive_recover(struct wr_server *s, struct wr_file_hive *f, uint8_t **image, size_t *n)
{
    if (!f->log) return 0;
    uint8_t *b = NULL; size_t got = 0;
    int e = hio_read_all(s, f->log - 1, HLOG_HEADER + W32R_HIVE_MAX, &b, &got);
    if (e) { s->io.log(s->io.opaque, "[win32] registry loaded-hive log unreadable"); return e == -ENOMEM ? 8 : 1016; }
    size_t length = got <= HLOG_HEADER + W32R_HIVE_MAX ? hlog_valid(b, got) : 0;
    if (length) {
        memmove(b, b + HLOG_HEADER, length);
        if (hive_store_file(s, f, b, length)) { free(b); s->io.log(s->io.opaque, "[win32] registry loaded-hive recovery failed"); return 1016; }
        free(*image); *image = b; *n = length;
        s->io.log(s->io.opaque, "[win32] registry loaded-hive recovered from its log");
        return 0;
    }
    free(b);
    if (got) {
        if (hio_truncate(s, f->log - 1, 0) || hio_sync(s, f->log - 1)) return 1016;
        s->io.log(s->io.opaque, "[win32] registry loaded-hive torn log cut");
    }
    return 0;
}
/* The files the requesting client handed for this request (slot 0 the hive,
 * slot 1 its log), consumed whatever the outcome: the hive must be open for
 * reading and writing; a log that is not is not used. 0, 120 (no file
 * transport), 87 (no hive file), 5 (not writable), 4 (no descriptor). */
static uint32_t hive_take(struct wr_server *s, uint32_t pid, struct wr_file_hive *into)
{
    if (!s->handed.take) return 120;
    uint32_t access = 0, log_access = 0;
    int fd = s->handed.take(s->handed.context, pid, 0, &access);
    int log = s->handed.take(s->handed.context, pid, 1, &log_access);
    uint32_t e = fd == -EMFILE || log == -EMFILE ? 4 : fd < 0 ? 87 : (access & O_ACCMODE) != O_RDWR ? 5 : 0;
    if (log >= 0 && (log_access & O_ACCMODE) != O_RDWR) { hio_close(s, log); log = -1; }
    if (e) { hio_close(s, fd); hio_close(s, log); return e; }
    into->file = fd + 1; into->log = log >= 0 ? log + 1 : 0;
    return 0;
}

/* ---- loaded hives ------------------------------------------------------------------------------ */
static uint32_t file_slot(struct wr_server *s, unsigned *out)
{
    for (unsigned f = 0; s->files && f < s->file_count; f++) if (!s->files[f].used) { *out = f; return 0; }
    unsigned n = s->file_count ? s->file_count * 2 : 4;
    if (n > 0x10000u) return 8;
    struct wr_file_hive *grown = realloc(s->files, (size_t)n * sizeof(*grown)); if (!grown) return 8;
    memset(grown + s->file_count, 0, (size_t)(n - s->file_count) * sizeof(*grown));
    *out = s->file_count; s->files = grown; s->file_count = n; return 0;
}
static void hive_remove(struct wr_server *s, unsigned h)
{
    struct wr_key **at = &s->keys;
    while (*at) { struct wr_key *k = *at; if (k->hive != h) { at = &k->next; continue; } *at = k->next; free_values(k->values); free(k->name); free(k); }
    struct wr_file_hive *f = file_hive(s, h);
    if (f) { hive_files_close(s, f); free(f->path); memset(f, 0, sizeof(*f)); }
}
static int hive_held(const struct wr_server *s, unsigned h)
{
    for (const struct wr_handle *x = s->handles; x; x = x->next) if (x->key->hive == h) return 1;
    return 0;
}
/* HKLM or HKU, as the predefined value or a handle on that root: 0/1, or -1. */
static int hive_root(struct wr_server *s, uint32_t pid, uint32_t key)
{
    if (key == W32R_HKLM) return 0;
    if (key == W32R_HKU) return 1;
    if (key & 0x80000000u) return -1;
    struct wr_key *k = NULL;
    if (resolve(s, pid, key, 0, &k)) return -1;
    return k == s->roots[0] ? 0 : k == s->roots[1] ? 1 : -1;
}
/* RegLoadKey's subkey: one component, as Windows loads "at the top of the
 * registry hierarchy" (an optional leading backslash is ignored). */
static const char *hive_name(const char *path)
{
    if (*path == '\\') path++;
    return *path && !strchr(path, '\\') && wr_name(path) ? path : NULL;
}
static int hive_owner(const struct wr_server *s, const struct wr_file_hive *f)
{
    /* HKLM hives belong to the administrators; an HKU hive to its loader:
     * only that account unloads or replaces it, the account that named and
     * opened its file. */
    return f->root ? s->subject.uid == f->uid : wr_administrator(s);
}
/* Moves top's branch out of scratch server c (built by hive_parse or the
 * record reader; the caller destroys c) into s as loaded hive
 * WR_HIVE_FILE+f under root, owned by uid, recorded with `path`
 * (malloc-owned, taken). 0 with *out, or 8. */
static uint32_t hive_graft(struct wr_server *s, struct wr_server *c, struct wr_key *top, unsigned root, uint32_t uid,
                           char *path, struct wr_file_hive **out)
{
    unsigned f = 0;
    uint32_t e = file_slot(s, &f); if (e) { free(path); return e; }
    unsigned h = WR_HIVE_FILE + f;
    struct wr_key **at = &c->keys, **tail = &s->keys; while (*tail) tail = &(*tail)->next;
    while (*at) {
        struct wr_key *k = *at;
        if (k != top && !descends(k, top)) { at = &k->next; continue; }
        *at = k->next; k->next = NULL; k->hive = h; *tail = k; tail = &k->next;
    }
    top->parent = s->roots[root];
    s->files[f] = (struct wr_file_hive){.used = 1, .root = root, .uid = uid, .path = path};
    s->files[f].state.text = hive_text(s, h);
    if (s->files[f].state.text > W32R_TEXT) { hive_remove(s, h); return 8; }
    if (out) *out = &s->files[f];
    return 0;
}
static struct wr_key *hive_top(struct wr_server *s, unsigned h, const struct wr_file_hive *f)
{
    for (struct wr_key *k = s->keys; k; k = k->next) if (k->hive == h && !k->deleted && k->parent == s->roots[f->root]) return k;
    return NULL;
}
static void loaded_dirty(struct wr_server *s)
{
    if (!s->loaded.dirty) s->loaded.dirty_since = s->now;
    s->loaded.dirty = 1;
}
/* Writes loaded hive h (with its files) through them: 0, or 1016 (it stays
 * changed; logged). */
static uint32_t hive_write(struct wr_server *s, unsigned h, struct wr_file_hive *f)
{
    struct wr_key *top = hive_top(s, h, f);
    uint8_t *image = NULL; size_t size = 0;
    uint32_t e = !f->file || !top ? 87 : hive_image(s, top, 1, &image, &size);
    if (!e && hive_store(s, f, image, size)) e = 1016;
    free(image);
    if (e) { s->io.log(s->io.opaque, "[win32] registry loaded-hive write failed"); return 1016; }
    f->unsaved = 0;
    return 0;
}
static uint32_t hive_load(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                          const char *file)
{
    struct wr_file_hive handed = {0};
    uint32_t e = hive_take(s, pid, &handed);   /* consumed whatever the outcome */
    int root = hive_root(s, pid, a->key); const char *name = hive_name(path);
    if (!e && (root < 0 || !name || a->flags || a->access || a->type || !a->data_bytes || file[a->data_bytes - 1] ||
               !*file || strlen(file) + 1 != a->data_bytes)) e = 87;
    else if (!e && !root && !wr_administrator(s)) e = 5;
    /* HKU's S-1-* names are the profile hives the broker loads per account. */
    else if (!e && root && (!strncmp(name, "S-1-", 4) || !strncmp(name, "s-1-", 4) || wr_equal(name, ".DEFAULT"))) e = 5;
    else if (!e) {
        /* Round 2: a hive restored from LOADED.CRG at this start is still
         * loaded with the changes its file may lack; its owner's RegLoadKey
         * of the same file under the same name adopts it (the program that
         * loaded it before the restart goes on) with the files it handed
         * now (round 3), and the lazy flush writes it to them. */
        struct wr_key *k = wr_child(s, s->roots[root], name);
        struct wr_file_hive *f = k ? file_hive(s, k->hive) : NULL;
        if (f && f->recovered && f->root == (unsigned)root && hive_owner(s, f) && wr_equal(f->path, file)) {
            hive_files_close(s, f);
            f->file = handed.file; f->log = handed.log; f->recovered = 0; f->unsaved = 1;
            loaded_dirty(s);
            return 0;
        }
        if (k) e = 183;
    }
    for (unsigned f = 0; !e && s->files && f < s->file_count; f++) if (s->files[f].used && wr_equal(s->files[f].path, file)) e = 32;
    uint8_t *image = NULL; size_t size = 0;
    if (!e) {
        int r = hio_read_all(s, handed.file - 1, W32R_HIVE_MAX, &image, &size);
        e = r == -ENOMEM ? 8 : r ? 1016 : size > W32R_HIVE_MAX ? 8 : 0;
    }
    if (!e) e = hive_recover(s, &handed, &image, &size);   /* NT: a cut write is completed from the log */
    if (!e && size < 32) e = 1009;   /* ERROR_BADDB: not a registry file */
    char *copy = e ? NULL : strdup(file);
    if (!e && !copy) e = 8;
    struct wr_server *c = e ? NULL : calloc(1, sizeof(*c));
    if (!e && !c) e = 8;
    struct wr_key *top = NULL;
    if (!e) { c->now = s->now; e = hive_parse(c, (unsigned)root, name, image, size, &top); }
    free(image);
    struct wr_file_hive *f = NULL;
    if (!e) { e = hive_graft(s, c, top, (unsigned)root, s->subject.uid, copy, &f); copy = NULL; }
    if (c) { wr_destroy(c); free(c); }
    free(copy);
    if (e) { hive_files_close(s, &handed); return e; }
    f->file = handed.file; f->log = handed.log;
    loaded_dirty(s);   /* round 3: the record of the loaded hives names it at the next commit */
    return 0;
}
static uint32_t hive_unload(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                            struct w32r_reply *r, uint8_t *bytes, size_t cap)
{
    struct wr_file_hive handed = {0};
    uint32_t e = a->flags == 1 ? hive_take(s, pid, &handed) : 0;   /* consumed whatever the outcome */
    int root = hive_root(s, pid, a->key); const char *name = hive_name(path);
    struct wr_key *k = NULL; struct wr_file_hive *f = NULL;
    if (!e && (root < 0 || !name || a->flags > 1 || a->access || a->data_bytes || a->type)) e = 87;
    else if (!e && s->secured && s->subject.group_count > 8) e = 5;
    else if (!e && !(k = wr_child(s, s->roots[root], name))) e = 2;
    /* A profile hive (HKU\.DEFAULT, HKU\<SID>) is never unloaded here (Wine
     * test_reg_load_key: ERROR_ACCESS_DENIED); any other key was not loaded. */
    else if (!e && !(f = file_hive(s, k->hive))) e = root ? 5 : 87;
    else if (!e && !hive_owner(s, f)) e = 5;
    /* Open handles keep the hive (NT STATUS_CANNOT_DELETE, ERROR_ACCESS_DENIED). */
    else if (!e && hive_held(s, k->hive)) e = 5;
    if (e) { hive_files_close(s, &handed); return e; }
    if (handed.file) { hive_files_close(s, f); f->file = handed.file; f->log = handed.log; f->recovered = 0; }
    else if (f->unsaved && !f->file) {
        /* Restored after a restart of the service: its owner hands the files. */
        size_t n = strlen(f->path) + 1;
        if (cap < n) return 87;
        r->disposition = W32R_HIVE_REOPEN; memcpy(bytes, f->path, n); r->data_bytes = (uint32_t)n;
        return 0;
    }
    /* NT flushes the hive before unloading it (CmUnloadKey -> CmFlushKey);
     * a failed write keeps it loaded here, with its changes. */
    if (f->unsaved && (e = hive_write(s, k->hive, f))) return e;
    int recorded = f->recorded;
    hive_remove(s, k->hive);
    /* Round 2: the record drops it at once, so a restart does not mount it
     * again; a failed commit stays dirty for the lazy rule. */
    if (recorded) { loaded_dirty(s); (void)wr_loaded_commit(s); }
    return 0;
}
static uint32_t hive_save(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                          struct w32r_reply *r)
{
    if (*path || a->flags || a->type || a->access || a->data_bytes) return 87;
    struct wr_key *k = NULL; uint32_t e = resolve(s, pid, a->key, 0, &k); if (e) return e;
    uint8_t *image = NULL; size_t size = 0;
    e = hive_image(s, k, 0, &image, &size); if (e) return e;
    e = stage_put(s, pid, image, size); if (!e) r->count = (uint32_t)size;
    return e;
}
static uint32_t hive_stage(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                           const void *data, struct w32r_reply *r)
{
    if (*path || a->key || a->flags || !a->type || a->type > W32R_HIVE_MAX || !a->data_bytes ||
        a->access > a->type || a->data_bytes > a->type - a->access) return 87;
    struct wr_hive_stage *g = stage_find(s, pid);
    if (!a->access) {
        stage_drop(g); g = NULL;
        for (unsigned i = 0; i < W32R_HIVE_STAGES && !g; i++) if (!s->stages[i].bytes) g = &s->stages[i];
        if (!g) return 8;
        uint8_t *b = malloc(a->type); if (!b) return 8;
        *g = (struct wr_hive_stage){.pid = pid, .size = a->type, .bytes = b};
    } else if (!g || g->size != a->type || g->filled != a->access) return 87;
    memcpy(g->bytes + g->filled, data, a->data_bytes); g->filled += a->data_bytes;
    r->count = (uint32_t)g->filled; return 0;
}
static uint32_t hive_read(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                          struct w32r_reply *r, uint8_t *bytes, size_t cap)
{
    if (*path || a->key || a->flags || a->type || a->data_bytes) return 87;
    struct wr_hive_stage *g = stage_find(s, pid);
    if (!g || g->filled != g->size || a->access >= g->size) return 87;
    size_t n = g->size - a->access; if (n > W32R_DATA) n = W32R_DATA; if (n > cap) n = cap;
    if (!n) return 87;
    memcpy(bytes, g->bytes + a->access, n);
    r->count = (uint32_t)g->size; r->data_bytes = (uint32_t)n;
    if (a->access + n == g->size) stage_drop(g);
    return 0;
}
void wr_hive_pending_name(const struct wr_server *s, char *out, size_t cap)
{
    snprintf(out, cap, "%sSYSTEM.NEW", s->secured ? "/System/Security/Registry/Machine/" : "");
}
static uint32_t hive_reserved_fit(struct wr_server *, struct wr_server *, struct wr_key **, struct wr_key **);
static uint32_t hive_replace(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                             const char *data, struct w32r_reply *r, uint8_t *bytes, size_t cap)
{
    if (a->flags > 2 || a->access || (a->flags != 1 && a->type) || (a->flags != 2 && a->data_bytes)) return 87;
    if (s->secured && s->subject.group_count > 8) return 5;
    struct wr_key *k = NULL; uint32_t disposition = 0;
    uint32_t e = resolve(s, pid, a->key, 0, &k); if (e) return e;
    /* "If the subkey does not exist, it is created." */
    if (*path) { e = walk(s, k, path, 1, &k, &disposition); if (e) return e; }
    struct wr_file_hive *f = file_hive(s, k->hive);
    /* Windows 9x replaces SYSTEM.DAT or USER.DAT; with user profiles (always
     * on here) the user's file is refused with ERROR_INVALID_PARAMETER
     * (KB 214775), and HKCC/HKDD have no file. */
    if (!f && k->hive) return 87;
    if (f ? !hive_owner(s, f) : !wr_administrator(s)) return 5;
    if (!a->flags) {
        r->disposition = f ? W32R_HIVE_FILE : W32R_HIVE_SYSTEM;
        if (f) {
            size_t n = strlen(f->path) + 1; if (cap < n) return 87;
            memcpy(bytes, f->path, n); r->data_bytes = (uint32_t)n;
        }
        return 0;
    }
    if (a->flags == 2) {
        if (!f || !a->data_bytes || data[a->data_bytes - 1] || strlen(data) + 1 != a->data_bytes) return 87;
        for (unsigned i = 0; i < s->file_count; i++)
            if (s->files[i].used && &s->files[i] != f && wr_equal(s->files[i].path, data)) return 32;
        char *copy = strdup(data); if (!copy) return 8;
        free(f->path); f->path = copy;
        if (f->unsaved || f->recorded) loaded_dirty(s);   /* round 2: the recorded path */
        return 0;
    }
    struct wr_hive_stage *g = stage_find(s, pid);
    if (!g || g->filled != g->size || a->type != g->size) { stage_drop(g); return 87; }
    struct wr_server *c = calloc(1, sizeof(*c)); if (!c) { stage_drop(g); return 8; }
    struct wr_key *top = NULL;
    e = hive_parse(c, f ? f->root : 0, f ? "X" : NULL, g->bytes, g->size, &top);
    if (!e && c->hive[f ? f->root : 0].text > W32R_TEXT) e = 8;
    /* fx-instacc round 7 (fourth review, item 1): the machine hive as the
     * next start applies it, with the live broker subtree, within the limit */
    if (!e && !f) { struct wr_key *live, *home; if (hive_reserved_fit(s, c, &live, &home)) e = 8; }
    wr_destroy(c); free(c);
    if (e || f) { stage_drop(g); return e; }
    /* The machine hive: a CRC-checked record beside its slots, applied by
     * wr_hive_pending at the service's next start ("the next time the
     * system is started", RegReplaceKey). */
    size_t n = HIVE_RECORD + g->size; uint8_t *record = malloc(n);
    if (!record) { stage_drop(g); return 8; }
    memcpy(record, HIVE_MAGIC, 8);
    for (unsigned i = 0; i < 4; i++) { record[8 + i] = (uint8_t)(g->size >> (8 * i)); record[12 + i] = (uint8_t)(wr_crc(g->bytes, g->size) >> (8 * i)); }
    memcpy(record + HIVE_RECORD, g->bytes, g->size); stage_drop(g);
    char name[96]; wr_hive_pending_name(s, name, sizeof(name));
    int failed = s->io.write(s->io.opaque, name, record, n) || s->io.sync(s->io.opaque, name);
    free(record);
    if (failed) { s->io.log(s->io.opaque, "[win32] registry replace-record failed"); return 1016; }
    return 0;
}
/* fx-instacc round 6 (third review, item 4): a RegReplaceKey image of the
 * machine hive does not carry the REGISTRY broker's subtree
 * (WR_RESERVED_RESTART, registry.h): the image's copy is dropped and the
 * live subtree, values included, is moved under the new tree, so a
 * replacement can neither forge nor drop a restart consumption receipt.
 * Round 7 (fourth review, item 1): two steps, so nothing of the live tree
 * changes before the whole candidate is known to fit.
 * hive_reserved_fit drops the image's copy and recomputes c's text
 * accounting whether or not a live subtree exists (before, a live tree
 * without one left c's count with the dropped keys in it, and the adopted
 * count made every later HKLM commit fail at serialise's size check); it
 * then sizes the live subtree at the place it will hang (below c's copy
 * of its two parent keys, created when missing) and checks the combined
 * candidate against W32R_TEXT: a replacement within the limit can exceed
 * it once the retained receipts are added. It changes c only; *live and
 * *home: the live subtree and the key of c it will hang from (NULL: nothing
 * to carry). 0; 8 memory; 1 the combined hive exceeds W32R_TEXT. */
static uint32_t hive_reserved_fit(struct wr_server *s, struct wr_server *c, struct wr_key **live, struct wr_key **home)
{
    *live = *home = NULL;
    /* An ordinary whole-hive replacement relinquishes every machine driver
     * claim, including identical-byte values. Never import forged ownership
     * from the caller's image. The old claims go with the old machine tree. */
    struct wr_key *claims=wr_walk(c,0,WR_RESERVED_DRIVER_PACKS);
    if(claims) {
        for(struct wr_key *x=c->keys;x;x=x->next) if(descendant(x,claims)) x->seen=2;
        struct wr_key **at=&c->keys;
        while(*at) { struct wr_key *x=*at;if(x->seen!=2) { at=&x->next;continue; }*at=x->next;free_values(x->values);free(x->name);free(x); }
    }
    struct wr_key *fresh = wr_walk(c, 0, WR_RESERVED_RESTART);
    if (fresh && !fresh->deleted) {
        for (struct wr_key *x = c->keys; x; x = x->next) if (descendant(x, fresh)) x->seen = 2;   /* mark, then free */
        struct wr_key **at = &c->keys;
        while (*at) { struct wr_key *x = *at; if (x->seen != 2) { at = &x->next; continue; } *at = x->next; free_values(x->values); free(x->name); free(x); }
    }
    struct wr_key *l = wr_walk(s, 0, WR_RESERVED_RESTART);
    if (l && !l->deleted) {
        /* the limit applies to the combined total below, not to these two keys alone */
        c->hive[0].text = 0;
        struct wr_key *software = wr_child(c, c->roots[0], "Software");
        if (!software) software = wr_add_key(c, c->roots[0], "Software", 0);
        struct wr_key *ciukios = software ? wr_child(c, software, "CiukiOS") : NULL;
        if (software && !ciukios) ciukios = wr_add_key(c, software, "CiukiOS", 0);
        if (!ciukios) { c->hive[0].text = hive_text(c, 0); return 8; }
        *live = l; *home = ciukios;
    }
    c->hive[0].text = hive_text(c, 0);
    size_t carried = 0;
    if (*live) {
        struct wr_key *parent = l->parent; l->parent = *home;   /* each key's path as it will be */
        for (struct wr_key *x = s->keys; x; x = x->next) if (!x->hive && !x->deleted && descendant(x, l)) {
            carried += key_path_size(x) + 3;
            for (struct wr_value *v = x->values; v; v = v->next) carried += value_cost(v);
        }
        l->parent = parent;
    }
    return c->hive[0].text > W32R_TEXT || carried > W32R_TEXT - c->hive[0].text ? 1 : 0;
}
/* The live subtree's keys unlinked from s->keys into *kept (appended back by
 * the caller once the old machine keys are freed), hung from home. */
static void hive_reserved_move(struct wr_server *s, struct wr_key *live, struct wr_key *home, struct wr_key **kept)
{
    *kept = NULL;
    if (!live) return;
    struct wr_key **at = &s->keys, **tail = kept;
    while (*at) {
        struct wr_key *x = *at;
        if (x->hive || x->deleted || !descendant(x, live)) { at = &x->next; continue; }
        *at = x->next; x->next = NULL; *tail = x; tail = &x->next;
    }
    live->parent = home;
}
void wr_hive_pending(struct wr_server *s)
{
    char name[96]; wr_hive_pending_name(s, name, sizeof(name));
    uint8_t *b = NULL; size_t n = 0;
    int status = s->io.read(s->io.opaque, name, &b, &n);
    if (status <= 0 || !n) { free(b); if (status < 0) s->io.log(s->io.opaque, "[win32] registry replace-record unreadable"); return; }
    uint32_t length = 0, crc = 0;
    for (unsigned i = 0; n >= HIVE_RECORD && i < 4; i++) { length |= (uint32_t)b[8 + i] << (8 * i); crc |= (uint32_t)b[12 + i] << (8 * i); }
    struct wr_server *c = NULL; struct wr_key *top = NULL; uint32_t e = 1009;
    if (n >= HIVE_RECORD && !memcmp(b, HIVE_MAGIC, 8) && length == n - HIVE_RECORD && wr_crc(b + HIVE_RECORD, length) == crc &&
        (c = calloc(1, sizeof(*c)))) {
        c->now = s->now;
        e = hive_parse(c, 0, NULL, b + HIVE_RECORD, length, &top);
        if (!e && c->hive[0].text > W32R_TEXT) e = 8;
    }
    free(b);
    if (e) {
        s->io.log(s->io.opaque, "[win32] registry replace-record invalid");
        if (c) { wr_destroy(c); free(c); }
    } else {
        /* Start-up: no handle exists. HKLM's keys are replaced whole; the
         * slots keep their sequence, so the commit writes the next one.
         * fx-instacc round 6: except the broker's subtree, kept live.
         * Round 7: refused before the live tree changes when the candidate
         * with the live subtree exceeds the limit; the record stays for the
         * next start (the receipts are transient: the boot step removes
         * those of jobs no longer consuming). */
        struct wr_key *live = NULL, *home = NULL, *kept = NULL;
        uint32_t fit = hive_reserved_fit(s, c, &live, &home);
        if (fit) {
            s->io.log(s->io.opaque, fit == 1 ? "[win32] registry replace-record over the hive limit with the reserved subtree"
                                             : "[win32] registry replace reserved-subtree memory");   /* kept for the next start */
            wr_destroy(c); free(c); return;
        }
        hive_reserved_move(s, live, home, &kept);
        struct wr_key **at = &s->keys;
        while (*at) { struct wr_key *k = *at; if (k->hive) { at = &k->next; continue; } *at = k->next; free_values(k->values); free(k->name); free(k); }
        struct wr_key **tail = &s->keys; while (*tail) tail = &(*tail)->next;
        *tail = c->keys; c->keys = NULL;
        while (*tail) tail = &(*tail)->next;
        *tail = kept;
        s->roots[0] = c->roots[0]; s->hive[0].text = hive_text(s, 0);   /* round 7: always the exact accounting */
        s->hive[0].dirty = 1; s->hive[0].dirty_since = s->now;
        wr_destroy(c); free(c);
        if (wr_commit(s, 0)) { s->io.log(s->io.opaque, "[win32] registry replace commit-failed"); return; }   /* kept for the next start */
        s->io.log(s->io.opaque, "[win32] registry replaced HKEY_LOCAL_MACHINE");
    }
    if (s->io.write(s->io.opaque, name, "", 0) || s->io.sync(s->io.opaque, name))
        s->io.log(s->io.opaque, "[win32] registry replace-record clear failed");
}
/* ---- round 2: LOADED.CRG, the changed loaded hives -------------------------------------------
 * Header (LOADED_HEADER bytes, little-endian): "CIUKILHV", the version, the
 * 64-bit sequence, the body's length, the body's CRC-32 and the CRC-32 of
 * the 28 bytes before it. Body: (version 2, round 3: the boot identity it
 * was written in, 0 unknown) the hive count, then per hive its root (0
 * HKLM, 1 HKU), loader uid, recorded path, name, key count, and per key its
 * path below the hive root ("" for the root), value count and values (name,
 * type, length, bytes). Strings are a 32-bit length and UTF-8 bytes.
 * A slot rewritten in place may be longer than its record: only the
 * declared length counts (the fx-w32fix round 2 slot rule). */
#define LOADED_MAGIC "CIUKILHV"
#define LOADED_HEADER 32u
#define LOADED_VERSION 2u
void wr_loaded_name(const struct wr_server *s, unsigned slot, char *out, size_t cap)
{
    snprintf(out, cap, "%sLOADED.CRG.%u", s->secured ? "/System/Security/Registry/Machine/" : "", slot);
}
static void put_text(struct bytes *b, const char *t) { size_t n = strlen(t); put32(b, (uint32_t)n); put(b, t, n); }
/* k's path below top, components joined by '\\' ("" for top): 0, or -1. */
static int below(const struct wr_key *k, const struct wr_key *top, char *out)
{
    const struct wr_key *chain[256]; unsigned n = 0; size_t at = 0;
    for (; k && k != top; k = k->parent) { if (n == 256) return -1; chain[n++] = k; }
    if (!k) return -1;
    while (n) {
        const char *name = chain[--n]->name; size_t l = strlen(name);
        if (at + l + 2 > W32R_PATH) return -1;
        memcpy(out + at, name, l); at += l;
        if (n) out[at++] = '\\';
    }
    out[at] = 0; return 0;
}
static int record_hive(struct wr_server *s, unsigned h, const struct wr_file_hive *f, struct bytes *b, char *path)
{
    struct wr_key *top = hive_top(s, h, f); if (!top) return -1;
    put32(b, f->root); put32(b, f->uid); put_text(b, f->path); put_text(b, top->name);
    uint32_t keys = 0;
    for (struct wr_key *k = s->keys; k; k = k->next) if (k->hive == h && !k->deleted) keys++;
    put32(b, keys);
    for (struct wr_key *k = s->keys; k; k = k->next) {
        if (k->hive != h || k->deleted) continue;
        if (below(k, top, path)) return -1;
        uint32_t values = 0; for (struct wr_value *v = k->values; v; v = v->next) values++;
        put_text(b, path); put32(b, values);
        for (struct wr_value *v = k->values; v; v = v->next) { put_text(b, v->name); put32(b, v->type); put32(b, v->bytes); put(b, v->data, v->bytes); }
    }
    return 0;
}
/* Round 3: writes the record of every loaded hive, its current keys and
 * values (f->recorded: the newest record holds it): what a restart of the
 * service in this boot mounts again. 0, 8 or 1016 (logged; it stays dirty). */
static uint32_t loaded_record(struct wr_server *s)
{
    struct wr_hive *v = &s->loaded;
    if (v->sequence >= UINT64_MAX - 1) return 1016;
    uint32_t count = 0;
    for (unsigned f = 0; s->files && f < s->file_count; f++) if (s->files[f].used) count++;
    if (!count && !v->sequence) { v->dirty = 0; return 0; }   /* nothing to keep and no record to clear */
    struct bytes b = {0}; uint8_t head[LOADED_HEADER] = {0};
    put(&b, head, sizeof(head)); put32(&b, s->boot_epoch); put32(&b, count);
    char *path = malloc(W32R_PATH);
    int bad = !path;
    for (unsigned f = 0; !bad && s->files && f < s->file_count; f++)
        if (s->files[f].used) bad = record_hive(s, WR_HIVE_FILE + f, &s->files[f], &b, path);
    free(path);
    if (bad || b.error || b.n - LOADED_HEADER > UINT32_MAX) { free(b.p); s->io.log(s->io.opaque, "[win32] registry loaded-hive record failed"); return 8; }
    uint64_t sequence = v->sequence + 1; uint32_t length = (uint32_t)(b.n - LOADED_HEADER);
    struct bytes h = {0};
    put(&h, LOADED_MAGIC, 8); put32(&h, LOADED_VERSION); put32(&h, (uint32_t)sequence); put32(&h, (uint32_t)(sequence >> 32));
    put32(&h, length); put32(&h, wr_crc(b.p + LOADED_HEADER, length));
    if (h.error) { free(h.p); free(b.p); return 8; }
    put32(&h, wr_crc(h.p, 28));
    if (h.error) { free(h.p); free(b.p); return 8; }
    memcpy(b.p, h.p, LOADED_HEADER); free(h.p);
    unsigned slot = v->sequence ? 1 - v->slot : 0;
    char name[96]; wr_loaded_name(s, slot, name, sizeof(name));
    /* The hives' commit rule (wr_commit): an existing slot is overwritten in
     * place, a missing one created; then one fsync (the CRCs make a torn
     * write detectable, so no separate marker is needed). */
    int written;
    if (v->file_bytes[slot]) {
        written = s->io.patch(s->io.opaque, name, 0, b.p, b.n);
        if (written) v->file_bytes[slot] = 0; else if (b.n > v->file_bytes[slot]) v->file_bytes[slot] = b.n;
    } else {
        written = s->io.write(s->io.opaque, name, b.p, b.n);
        if (!written) v->file_bytes[slot] = b.n;
    }
    int ok = !written && !s->io.sync(s->io.opaque, name);
    free(b.p);
    if (!ok) { s->io.log(s->io.opaque, "[win32] registry loaded-hive commit-failed"); return 1016; }
    v->sequence = sequence; v->slot = slot; v->dirty = 0;
    for (unsigned f = 0; s->files && f < s->file_count; f++) if (s->files[f].used) s->files[f].recorded = 1;
    return 0;
}
/* Round 3: the record first (every loaded hive as it is now, so what a
 * restart in this boot mounts again is never older than a file), then each
 * changed hive with its files is written through them. 0, 8 or 1016 (it
 * stays dirty; a failed hive keeps its changes). */
uint32_t wr_loaded_commit(struct wr_server *s)
{
    if (!s->loaded.dirty) return 0;
    uint32_t e = loaded_record(s);
    if (e) return e;
    int failed = 0;
    for (unsigned f = 0; s->files && f < s->file_count; f++) {
        struct wr_file_hive *x = &s->files[f];
        if (x->used && x->unsaved && x->file && hive_write(s, WR_HIVE_FILE + f, x)) failed = 1;
    }
    if (failed) { loaded_dirty(s); return 1016; }
    return 0;
}
/* ---- reading a record ---- */
struct cursor_in { const uint8_t *p; size_t n, at; int bad; };
static uint32_t take32(struct cursor_in *c)
{
    if (c->bad || c->n - c->at < 4) { c->bad = 1; return 0; }
    uint32_t v = le32(c->p + c->at); c->at += 4; return v;
}
/* A string into out (cap bytes, NUL added), refused when it does not fit. */
static void take_text(struct cursor_in *c, char *out, size_t cap)
{
    uint32_t n = take32(c);
    if (c->bad || n >= cap || c->n - c->at < n || memchr(c->p + c->at, 0, n)) { c->bad = 1; out[0] = 0; return; }
    memcpy(out, c->p + c->at, n); out[n] = 0; c->at += n;
}
/* The record's length (header included) with its sequence and version, 0
 * when torn; version 1 (round 2) has no boot identity. */
static size_t loaded_valid(const uint8_t *b, size_t n, uint64_t *sequence, uint32_t *version)
{
    if (n < LOADED_HEADER || memcmp(b, LOADED_MAGIC, 8) || (le32(b + 8) != 1 && le32(b + 8) != LOADED_VERSION) ||
        le32(b + 28) != wr_crc(b, 28)) return 0;
    uint32_t length = le32(b + 20);
    if (n - LOADED_HEADER < length || le32(b + 24) != wr_crc(b + LOADED_HEADER, length)) return 0;
    *sequence = (uint64_t)le32(b + 12) | (uint64_t)le32(b + 16) << 32;
    *version = le32(b + 8);
    return *sequence && *sequence != UINT64_MAX ? LOADED_HEADER + (size_t)length : 0;
}
/* One recorded hive into a scratch server, then into s. 0, 1 to skip it
 * (logged by the caller), or -1 for a malformed record. */
static int restore_hive(struct wr_server *s, struct cursor_in *in, char *text, char *path)
{
    uint32_t root = take32(in), uid = take32(in);
    take_text(in, path, W32R_PATH);
    char name[W32R_NAME]; take_text(in, name, sizeof(name));
    uint32_t keys = take32(in);
    if (in->bad || root > 1 || !*path || !wr_name(name) || strchr(name, '\\')) return -1;
    struct wr_server *c = calloc(1, sizeof(*c)); if (!c) return -1;
    c->now = s->now;
    c->roots[root] = wr_add_key(c, NULL, root ? "HKU" : "HKLM", root);
    struct wr_key *top = c->roots[root] ? wr_add_key(c, c->roots[root], name, root) : NULL;
    struct hive_build b = {c, top, root};
    int result = top ? 0 : -1;
    for (uint32_t i = 0; !result && i < keys; i++) {
        take_text(in, text, W32R_PATH);
        uint32_t values = take32(in);
        struct wr_key *k = in->bad ? NULL : build_key(&b, text);
        if (!k) { result = -1; break; }
        for (uint32_t j = 0; j < values; j++) {
            char value[W32R_NAME]; take_text(in, value, sizeof(value));
            uint32_t type = take32(in), bytes = take32(in);
            if (in->bad || bytes > W32R_DATA || in->n - in->at < bytes) { result = -1; break; }
            if (wr_put(c, k, value, type, in->p + in->at, bytes)) { result = -1; break; }
            in->at += bytes;
        }
    }
    int taken = 0;
    for (unsigned f = 0; s->files && f < s->file_count; f++) if (s->files[f].used && wr_equal(s->files[f].path, path)) taken = 1;
    if (!result && (taken || wr_child(s, s->roots[root], name))) result = 1;   /* the name or the file is in use */
    char *copy = result ? NULL : strdup(path);
    if (!result && !copy) result = 1;
    struct wr_file_hive *f = NULL;
    if (!result && hive_graft(s, c, top, root, uid, copy, &f)) result = 1;
    if (f) { f->unsaved = 1; f->recovered = 1; f->recorded = 1; f->generation = 1; }
    wr_destroy(c); free(c);
    return result;
}
void wr_loaded_restore(struct wr_server *s)
{
    uint8_t *b[2] = {NULL, NULL}; size_t n[2] = {0, 0}, record[2] = {0, 0}; uint64_t sequence[2] = {0, 0};
    uint32_t version[2] = {0, 0};
    int status[2];
    for (unsigned i = 0; i < 2; i++) {
        char name[96]; wr_loaded_name(s, i, name, sizeof(name));
        status[i] = s->io.read(s->io.opaque, name, &b[i], &n[i]);
        if (status[i] > 0) record[i] = loaded_valid(b[i], n[i], &sequence[i], &version[i]);
        s->loaded.file_bytes[i] = status[i] > 0 ? (n[i] ? n[i] : 1) : 0;   /* rewritten in place */
    }
    int chosen = record[1] && (!record[0] || sequence[1] > sequence[0]) ? 1 : record[0] ? 0 : -1;
    if ((status[0] > 0 && !record[0]) || (status[1] > 0 && !record[1]) || status[0] < 0 || status[1] < 0)
        s->io.log(s->io.opaque, "[win32] registry loaded-hive invalid-slot fallback");
    if (chosen >= 0) {
        s->loaded.sequence = sequence[chosen]; s->loaded.slot = (unsigned)chosen; s->loaded.dirty = 0;
        struct cursor_in in = {b[chosen] + LOADED_HEADER, record[chosen] - LOADED_HEADER, 0, 0};
        uint32_t boot = version[chosen] >= 2 ? take32(&in) : 0;
        uint32_t count = take32(&in);
        char line[128];
        if (!in.bad && boot && s->boot_epoch && boot != s->boot_epoch) {
            /* Round 3 (lead decision 2): written in an earlier boot. Windows has
             * no loaded hive after a restart; the record is cleared now. */
            if (count) {
                snprintf(line, sizeof(line), "[win32] registry loaded-hives dropped at a new boot count=%u", count);
                s->io.log(s->io.opaque, line);
                s->loaded.dirty = 1; s->loaded.dirty_since = s->now;
                (void)loaded_record(s);
            }
            free(b[0]); free(b[1]);
            return;
        }
        char *text = malloc(W32R_PATH), *path = malloc(W32R_PATH);
        unsigned restored = 0, skipped = 0;
        for (uint32_t i = 0; text && path && !in.bad && i < count; i++) {
            int r = restore_hive(s, &in, text, path);
            if (r < 0) { s->io.log(s->io.opaque, "[win32] registry loaded-hive record malformed"); break; }
            if (r) skipped++; else restored++;
        }
        free(text); free(path);
        if (restored || skipped) {
            snprintf(line, sizeof(line), "[win32] registry loaded-hives restored=%u skipped=%u", restored, skipped);
            s->io.log(s->io.opaque, line);
        }
        /* A skipped hive (its name or file already in use at start-up) stays
         * in this record until the next commit, which records only what is
         * loaded then; the log line above names the loss. */
    }
    free(b[0]); free(b[1]);
}
uint32_t wr_hive_call(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                      const void *data, struct w32r_reply *r, uint8_t *bytes, size_t cap)
{
    if (s->secured && s->subject.group_count > 8) return 5;
    switch (a->index) {
    case W32R_HIVE_STAGE: return hive_stage(s, pid, a, path, data, r);
    case W32R_HIVE_LOAD: return hive_load(s, pid, a, path, data);
    case W32R_HIVE_UNLOAD: return hive_unload(s, pid, a, path, r, bytes, cap);
    case W32R_HIVE_SAVE: return hive_save(s, pid, a, path, r);
    case W32R_HIVE_READ: return hive_read(s, pid, a, path, r, bytes, cap);
    case W32R_HIVE_REPLACE: {
        uint32_t e = hive_replace(s, pid, a, path, data, r, bytes, cap);
        if (a->flags == 1) stage_drop(stage_find(s, pid));   /* the staged new file is used once */
        return e;
    }
    default: return 87;
    }
}
