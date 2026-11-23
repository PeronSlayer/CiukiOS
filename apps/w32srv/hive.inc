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
 * The file bytes travel through the calling process, which opens the files
 * with its own rights: this service (the SYSTEM broker) never opens a path a
 * client names. A loaded hive's path is recorded as an opaque string handed
 * back to the client that writes the hive back. */
#include <errno.h>
#include <stdio.h>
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
static void hive_free(struct wr_server *s)
{
    for (unsigned i = 0; i < W32R_HIVE_STAGES; i++) stage_drop(&s->stages[i]);
    for (unsigned f = 0; s->files && f < s->file_count; f++) free(s->files[f].path);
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
 * one hive's cells). 0 with *image, or 8. */
static uint32_t hive_image(struct wr_server *s, struct wr_key *top, uint8_t **image, size_t *bytes)
{
    struct hive_save w = {s, top, NULL, 0, malloc(W32R_PATH)};
    size_t cap = 0; uint32_t result = 8;
    if (!w.path) return 8;
    for (unsigned l = 0; l < 2; l++)
        for (struct wr_key *k = l ? stash_of(s, top) : s->keys; k; k = k->next) {
            if (k->deleted || k->hive != top->hive || !descends(k, top) || wr_key_policy(s, k, 0)) continue;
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
    if (f) { free(f->path); memset(f, 0, sizeof(*f)); }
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
    /* HKLM hives belong to the administrators; an HKU hive to its loader,
     * the only account whose processes write it back (they recorded its
     * path), so another account never writes to a path it did not name. */
    return f->root ? s->subject.uid == f->uid : wr_administrator(s);
}
static uint32_t hive_load(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                          const char *file)
{
    struct wr_hive_stage *g = stage_find(s, pid);
    int root = hive_root(s, pid, a->key); const char *name = hive_name(path);
    uint32_t e = 0;
    if (root < 0 || !name || a->flags || a->access || !a->data_bytes || file[a->data_bytes - 1] || !*file ||
        strlen(file) + 1 != a->data_bytes || !g || g->filled != g->size || a->type != g->size) e = 87;
    else if (!root && !wr_administrator(s)) e = 5;
    /* HKU's S-1-* names are the profile hives the broker loads per account. */
    else if (root && (!strncmp(name, "S-1-", 4) || !strncmp(name, "s-1-", 4) || wr_equal(name, ".DEFAULT"))) e = 5;
    else if (wr_child(s, s->roots[root], name)) e = 183;
    for (unsigned f = 0; !e && s->files && f < s->file_count; f++) if (s->files[f].used && wr_equal(s->files[f].path, file)) e = 32;
    char *copy = e ? NULL : strdup(file);
    unsigned f = 0;
    if (!e && !copy) e = 8;
    if (!e) e = file_slot(s, &f);
    struct wr_server *c = e ? NULL : calloc(1, sizeof(*c));
    if (!e && !c) e = 8;
    struct wr_key *top = NULL;
    if (!e) { c->now = s->now; e = hive_parse(c, (unsigned)root, name, g->bytes, g->size, &top); }
    stage_drop(g);   /* the staged file is used once, whatever the outcome */
    if (e) { if (c) { wr_destroy(c); free(c); } free(copy); return e; }
    unsigned h = WR_HIVE_FILE + f;
    struct wr_key **at = &c->keys, **tail = &s->keys; while (*tail) tail = &(*tail)->next;
    while (*at) {
        struct wr_key *k = *at;
        if (k != top && !descends(k, top)) { at = &k->next; continue; }
        *at = k->next; k->next = NULL; k->hive = h; *tail = k; tail = &k->next;
    }
    top->parent = s->roots[root];
    s->files[f] = (struct wr_file_hive){.used = 1, .root = (unsigned)root, .uid = s->subject.uid, .path = copy};
    wr_destroy(c); free(c);
    s->files[f].state.text = hive_text(s, h);
    if (s->files[f].state.text > W32R_TEXT) { hive_remove(s, h); return 8; }
    return 0;
}
static uint32_t hive_unload(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                            struct w32r_reply *r, uint8_t *bytes, size_t cap)
{
    int root = hive_root(s, pid, a->key); const char *name = hive_name(path);
    if (root < 0 || !name || a->flags > 1 || a->access || a->data_bytes || (!a->flags && a->type)) return 87;
    if (s->secured && s->subject.group_count > 8) return 5;
    struct wr_key *k = wr_child(s, s->roots[root], name);
    if (!k) return 2;
    struct wr_file_hive *f = file_hive(s, k->hive);
    /* A profile hive (HKU\.DEFAULT, HKU\<SID>) is never unloaded here (Wine
     * test_reg_load_key: ERROR_ACCESS_DENIED); any other key was not loaded. */
    if (!f) return root ? 5 : 87;
    if (!hive_owner(s, f)) return 5;
    /* Open handles keep the hive (NT STATUS_CANNOT_DELETE, ERROR_ACCESS_DENIED). */
    if (hive_held(s, k->hive)) return 5;
    if (f->unsaved && !(a->flags == 1 && a->type == f->generation)) {
        size_t n = strlen(f->path) + 1;
        if (cap < n) return 87;
        uint8_t *image = NULL; size_t size = 0;
        uint32_t e = hive_image(s, k, &image, &size); if (e) return e;
        e = stage_put(s, pid, image, size); if (e) return e;
        r->disposition = 1; r->count = (uint32_t)size; r->type = f->generation;
        memcpy(bytes, f->path, n); r->data_bytes = (uint32_t)n;
        return 0;
    }
    hive_remove(s, k->hive);
    return 0;
}
static uint32_t hive_save(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                          struct w32r_reply *r)
{
    if (*path || a->flags || a->type || a->access || a->data_bytes) return 87;
    struct wr_key *k = NULL; uint32_t e = resolve(s, pid, a->key, 0, &k); if (e) return e;
    uint8_t *image = NULL; size_t size = 0;
    e = hive_image(s, k, &image, &size); if (e) return e;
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
        free(f->path); f->path = copy; return 0;
    }
    struct wr_hive_stage *g = stage_find(s, pid);
    if (!g || g->filled != g->size || a->type != g->size) { stage_drop(g); return 87; }
    struct wr_server *c = calloc(1, sizeof(*c)); if (!c) { stage_drop(g); return 8; }
    struct wr_key *top = NULL;
    e = hive_parse(c, f ? f->root : 0, f ? "X" : NULL, g->bytes, g->size, &top);
    if (!e && c->hive[f ? f->root : 0].text > W32R_TEXT) e = 8;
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
         * slots keep their sequence, so the commit writes the next one. */
        struct wr_key **at = &s->keys;
        while (*at) { struct wr_key *k = *at; if (k->hive) { at = &k->next; continue; } *at = k->next; free_values(k->values); free(k->name); free(k); }
        struct wr_key **tail = &s->keys; while (*tail) tail = &(*tail)->next;
        *tail = c->keys; c->keys = NULL;
        s->roots[0] = c->roots[0]; s->hive[0].text = c->hive[0].text;
        s->hive[0].dirty = 1; s->hive[0].dirty_since = s->now;
        wr_destroy(c); free(c);
        if (wr_commit(s, 0)) { s->io.log(s->io.opaque, "[win32] registry replace commit-failed"); return; }   /* kept for the next start */
        s->io.log(s->io.opaque, "[win32] registry replaced HKEY_LOCAL_MACHINE");
    }
    if (s->io.write(s->io.opaque, name, "", 0) || s->io.sync(s->io.opaque, name))
        s->io.log(s->io.opaque, "[win32] registry replace-record clear failed");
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
