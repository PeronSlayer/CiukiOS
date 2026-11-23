/* Builder-owned shared shell links, reconciled before any user session.
 * cup=1/2 and its device path rules are unchanged. See ciukios-update.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "shell_links.h"
#include "vfs.h"
#include <ciuki/sha256.h>
#include <ciuki/system_settings.h>
#include <stddef.h>
#include <ciuki/kernel.h>   /* memcpy/memset/memcmp/strlen/strncmp: freestanding kernel, no <string.h> */

/* fx-folderids: the shared link objects are in the ASSETS folder (ID 53),
 * the reconciliation state in the SETTINGS folder (ID 50); both are placed by
 * folder_path at the one entry (shell_links_install) and kept in this table,
 * one install at a time (the boot service). */
#define ROOT_LEAF "shell-links/"
#define STATE_LEAF "ShellLinks/"
#define PATH_BYTES 96u
static struct {
    char root[PATH_BYTES], pending[PATH_BYTES], state[2][PATH_BYTES], list[2][PATH_BYTES];
} names;
#define ROOT (names.root)
#define PENDING (names.pending)
#define LIMIT 256u
#define NAME_BYTES 741u
#define LINK_BYTES 4096u
#define TEXT_BYTES (LIMIT * (65u + NAME_BYTES))
static char *sl_copy(char *d, const char *s) { size_t n = strlen(s); memcpy(d, s, n + 1); return d; }
static const void *sl_mem(const void *v, int c, size_t n) { const unsigned char *p = v; for (size_t i = 0; i < n; i++) if (p[i] == (unsigned char)c) return p + i; return NULL; }
static char *sl_find(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; } }
enum { INSTALLED = 1, BLOCKED, RETIRED, USER_OWNED, INSTALLING, REMOVING };
struct item {
    char name[NAME_BYTES];
    uint8_t hash[32], next[32], status, group;
};
struct state {
    uint32_t magic, generation, count;
    uint8_t digest[32];
    struct item items[LIMIT];
};
struct wanted { char name[NAME_BYTES]; uint8_t hash[32], group; };
struct work {
    struct vfs_table *t;
    struct state state, other;
    struct wanted wanted[LIMIT];
    unsigned count;
    char text[TEXT_BYTES + 1u], path[FS_PATH_BYTES], temp[FS_PATH_BYTES];
    uint8_t bytes[LINK_BYTES];
};
#define HEADER offsetof(struct state, items)
#define MAGIC 0x314c5343u /* CSL1, little endian kernel/host */
/* All call sites use validated bounded names or fixed-size hash filenames. */
static void append(char *out, const char *s) { memcpy(out + strlen(out), s, strlen(s) + 1); }
static bool zero(const uint8_t h[32])
{
    uint8_t bits = 0; for (unsigned i = 0; i < 32; i++) bits |= h[i]; return !bits;
}
static bool same(const uint8_t a[32], const uint8_t b[32]) { return !memcmp(a, b, 32); }
static void hex(const uint8_t h[32], char out[65])
{
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < 32; i++) { out[i * 2] = digits[h[i] >> 4]; out[i * 2 + 1] = digits[h[i] & 15]; }
    out[64] = 0;
}
static int unhex(const char *s, uint8_t h[32])
{
    for (unsigned i = 0; i < 32; i++) {
        unsigned v = 0;
        for (unsigned j = 0; j < 2; j++) {
            unsigned char c = (unsigned char)s[i * 2 + j];
            if (c >= '0' && c <= '9') v = v * 16 + c - '0';
            else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10;
            else return -FS_EINVAL;
        }
        h[i] = (uint8_t)v;
    }
    return zero(h) ? -FS_EINVAL : 0;
}
/* Exactly the common scanner roots/depths; no StartUp, aliases or traversal. */
static bool valid_name(const char *s)
{
    size_t n = strlen(s), start; unsigned depth;
    if (n >= NAME_BYTES || n < 5 || !path_equal(s + n - 4, ".lnk")) return false;
    if (!strncmp(s, "Desktop/", 8)) { start = 8; depth = 1; }
    else if (!strncmp(s, "Start Menu/Programs/", 20)) { start = 20; depth = 3; }
    else return false;
    char full[FS_PATH_BYTES]; sl_copy(full, "/Windows/"); append(full, s);
    uint16_t units[FS_PATH_CHARS + 1]; unsigned length;
    if (path_to_ucs2(full, units, FS_PATH_CHARS, &length)) return false;
    const char *part = s + start;
    for (const char *p = part;; p++) if (*p == '/' || !*p) {
        size_t len = (size_t)(p - part);
        if (!depth-- || !len || part[0] == ' ' || p[-1] == ' ' || p[-1] == '.') return false;
        char component[NAME_BYTES]; memcpy(component, part, len); component[len] = 0;
        uint16_t chars[256]; unsigned used;
        if (path_validate_name(component, chars, &used)) return false;
        for (unsigned i = 0; i < used; i++)
            if (chars[i] < 32 || (chars[i] >= 127 && chars[i] < 160) || chars[i] == '~') return false;
        if (!*p) return len > 4;
        part = p + 1;
    }
    return false;
}
static int read_file(struct work *w, const char *path, void *data, size_t cap, size_t *n)
{
    int fd = vfs_open(w->t, path, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return fd;
    struct fat_entry e; int r = vfs_handle_stat(w->t, fd, &e, 0);
    if (!r && ((e.attr & FAT_ATTR_DIR) || e.size > cap)) r = -FS_EINVAL;
    *n = 0;
    while (!r && *n < e.size) {
        size_t got = 0; r = vfs_read(w->t, fd, (uint8_t *)data + *n, e.size - *n, &got);
        if (!r && !got) r = -FS_EIO;
        *n += got;
    }
    int c = vfs_close(w->t, fd); return r ? r : c;
}
static int write_file(struct work *w, const char *path, const void *data, size_t n)
{
    int fd = vfs_open(w->t, path, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0);
    if (fd < 0) return fd;
    size_t done = 0; int r = vfs_write(w->t, fd, data, n, &done);
    if (!r && done != n) r = -FS_EIO;
    if (!r) r = vfs_commit(w->t, fd);
    int c = vfs_close(w->t, fd); return r ? r : c;
}
static void checksum(struct state *s, uint8_t h[32])
{
    struct sha256_ctx c; sha256_init(&c);
    sha256_update(&c, s, offsetof(struct state, digest));
    sha256_update(&c, s->items, s->count * sizeof(s->items[0])); sha256_final(&c, h);
}
static int load_state(struct work *w)
{
    bool found = false, exists = false;
    for (unsigned slot = 0; slot < 2; slot++) {
        size_t n; const char *p = names.state[slot];
        int r = read_file(w, p, &w->other, sizeof(w->other), &n);
        if (r == -FS_ENOENT) continue;
        if (r && r != -FS_EINVAL) return r;
        exists = true;
        struct state *s = &w->other;
        if (r || n < HEADER || s->magic != MAGIC || s->count > LIMIT ||
            n != HEADER + s->count * sizeof(s->items[0])) continue;
        uint8_t h[32]; checksum(s, h); if (!same(h, s->digest)) continue;
        bool valid = true; unsigned pending = 0;
        for (unsigned i = 0; i < s->count; i++) {
            struct item *a = &s->items[i];
            if (!sl_mem(a->name, 0, NAME_BYTES) || !valid_name(a->name) || a->group > 1 ||
                a->status < INSTALLED || a->status > REMOVING) { valid = false; break; }
            if (a->status >= INSTALLING) pending++;
            for (unsigned j = 0; j < i; j++) if (path_equal(a->name, s->items[j].name)) valid = false;
        }
        if (!valid || pending > 1) continue;
        if (!found || (int32_t)(s->generation - w->state.generation) > 0) {
            memcpy(&w->state, s, n); found = true;
        }
    }
    if (exists && !found) return -FS_EILSEQ; /* never reset ownership after corruption */
    if (!found) w->state.magic = MAGIC;
    return 0;
}
static int save(struct work *w)
{
    w->state.generation++; checksum(&w->state, w->state.digest);
    return write_file(w, names.state[w->state.generation & 1],
                      &w->state, HEADER + w->state.count * sizeof(w->state.items[0]));
}
static int parents(struct work *w, const char *path)
{
    sl_copy(w->temp, path);
    for (unsigned i = 3; w->temp[i]; i++) if (w->temp[i] == '/') {
        w->temp[i] = 0; int r = vfs_mkdir(w->t, w->temp, 0); w->temp[i] = '/';
        if (r && r != -FS_EEXIST) return r;
    }
    return 0;
}
static void target(struct work *w, const char *name)
{
    sl_copy(w->path, "C:/Windows/"); append(w->path, name);
}
/* Large or non-file user objects are conflicts, never errors to overwrite. */
static int current(struct work *w, uint8_t h[32], bool *present)
{
    size_t n; memset(h, 0, 32);
    int r = read_file(w, w->path, w->bytes, sizeof(w->bytes), &n);
    *present = r != -FS_ENOENT;
    if (r == -FS_ENOENT || r == -FS_EINVAL || r == -FS_EISDIR) return 0;
    if (!r) sha256(w->bytes, n, h);
    return r;
}
static int object(struct work *w, const struct wanted *want, size_t *n)
{
    char h[65]; hex(want->hash, h);
    sl_copy(w->path, ROOT); append(w->path, want->group ? "private/" : "public/");
    append(w->path, h); append(w->path, ".lnk");
    int r = read_file(w, w->path, w->bytes, sizeof(w->bytes), n);
    uint8_t digest[32]; if (r) return r;
    sha256(w->bytes, *n, digest);
    return *n && same(digest, want->hash) ? 0 : -FS_EILSEQ;
}
static int catalogue(struct work *w, unsigned group)
{
    size_t n; int r = read_file(w, names.list[group ? 1 : 0], w->text, TEXT_BYTES, &n);
    if (r == -FS_ENOENT) return 0; /* previous image may predate catalogues */
    if (r) return r;
    w->text[n] = 0;
    if (sl_mem(w->text, 0, n)) return -FS_EINVAL;
    char *p = w->text;
    while (*p) {
        char *end = sl_find(p, '\n');
        if (!end || end - p < 67 || p[64] != ' ' || w->count == LIMIT) return -FS_EINVAL;
        *end = 0;
        if (!valid_name(p + 65)) return -FS_EINVAL;
        for (unsigned i = 0; i < w->count; i++) if (path_equal(p + 65, w->wanted[i].name)) return -FS_EINVAL;
        struct wanted *a = &w->wanted[w->count++]; sl_copy(a->name, p + 65); a->group = (uint8_t)group;
        if ((r = unhex(p, a->hash))) return r;
        size_t bytes; if ((r = object(w, a, &bytes))) return r;
        p = end + 1;
    }
    return 0;
}
/* A committed intent permits resuming the delete/rename gap. A conflicting
 * file is preserved even if a failed previous boot let a user session run. */
static int finish(struct work *w, struct item *a)
{
    uint8_t h[32]; bool present; target(w, a->name);
    int r = current(w, h, &present); if (r) return r;
    bool installing = a->status == INSTALLING;
    if (present && ((installing && same(h, a->next)) || (!zero(a->hash) && same(h, a->hash)))) {
        if (installing && same(h, a->next)) goto complete;
    } else if (present) { a->status = USER_OWNED; return save(w); }
    if (installing) {
        size_t n; r = read_file(w, PENDING, w->bytes, sizeof(w->bytes), &n);
        if (r == -FS_ENOENT) {
            /* A cut after the cross-directory rename's source tombstone
             * loses pending.lnk as well as the target. The committed intent
             * still identifies immutable staged bytes; verify before reuse. */
            struct wanted want = {.group = a->group};
            memcpy(want.hash, a->next, 32);
            r = object(w, &want, &n);
            if (!r) r = write_file(w, PENDING, w->bytes, n);
            target(w, a->name); /* object() used the shared path buffer */
        }
        if (r) return r;
        sha256(w->bytes, n, h); if (!same(h, a->next)) return -FS_EILSEQ;
        if ((r = parents(w, w->path))) return r;
    }
    if (present && (r = vfs_delete(w->t, w->path))) return r;
    if (installing && (r = vfs_rename(w->t, PENDING, w->path))) return r;
complete:
    a->status = installing ? INSTALLED : RETIRED;
    if (installing) memcpy(a->hash, a->next, 32);
    memset(a->next, 0, 32);
    return save(w);
}
static bool join(char out[PATH_BYTES], const char *a, const char *b)
{
    size_t n = strlen(a), m = strlen(b);
    if (n + m + 1 > PATH_BYTES) return false;
    memcpy(out, a, n); memcpy(out + n, b, m + 1); return true;
}
static bool link_names(void)
{
    char state[PATH_BYTES];
    return folder_path(names.root, sizeof(names.root), "C:", FOLDER_ID_ASSETS, ROOT_LEAF) &&
        system_settings_path(state, sizeof(state), "C:", STATE_LEAF) &&
        join(names.pending, state, "pending.lnk") && join(names.state[0], state, "state0") &&
        join(names.state[1], state, "state1") && join(names.list[0], names.root, "public.lst") &&
        join(names.list[1], names.root, "private.lst");
}
int shell_links_install(struct vfs_table *t)
{
    if (!t) return -FS_EINVAL;
    if (!link_names()) return -FS_EINVAL;
    struct work *w = fs_contig_alloc(sizeof(*w)); if (!w) return -FS_ENOMEM;
    memset(w, 0, sizeof(*w)); w->t = t;
    int r = load_state(w);
    /* Validate the entire desired set and its objects before any mutation. */
    if (!r) r = catalogue(w, 0);
    if (!r) r = catalogue(w, 1);
    if (!r && (w->count || w->state.count)) r = parents(w, PENDING);
    for (unsigned i = 0; !r && i < w->state.count; i++)
        if (w->state.items[i].status >= INSTALLING) r = finish(w, &w->state.items[i]);
    for (unsigned i = 0; !r && i < w->count; i++) {
        struct wanted *want = &w->wanted[i]; struct item *a = 0;
        for (unsigned j = 0; j < w->state.count; j++)
            if (path_equal(want->name, w->state.items[j].name)) a = &w->state.items[j];
        bool unseen = !a;
        if (!a) {
            if (w->state.count == LIMIT) { r = -FS_ENOSPC; break; }
            a = &w->state.items[w->state.count++]; sl_copy(a->name, want->name); a->group = want->group;
        }
        if (a->status == BLOCKED || a->status == USER_OWNED) continue;
        uint8_t h[32]; bool present; target(w, a->name);
        if ((r = current(w, h, &present))) break;
        if ((!unseen && a->status == INSTALLED && (!present || !same(h, a->hash))) ||
            ((unseen || a->status == RETIRED) && present && !same(h, want->hash))) {
            a->status = unseen ? BLOCKED : USER_OWNED; r = save(w); continue;
        }
        if (present && same(h, want->hash)) {
            if (unseen || a->status != INSTALLED || !same(a->hash, h)) {
                a->status = INSTALLED; memcpy(a->hash, h, 32); r = save(w);
            }
            continue;
        }
        size_t n; if ((r = object(w, want, &n))) break;
        if ((r = write_file(w, PENDING, w->bytes, n))) break;
        if (!present) memset(a->hash, 0, 32);
        a->status = INSTALLING; a->group = want->group; memcpy(a->next, want->hash, 32);
        if (!(r = save(w))) r = finish(w, a);
    }
    for (unsigned i = 0; !r && i < w->state.count; i++) {
        struct item *a = &w->state.items[i]; bool found = false;
        for (unsigned j = 0; j < w->count; j++) if (path_equal(a->name, w->wanted[j].name)) found = true;
        if (found || a->status != INSTALLED) continue;
        target(w, a->name); uint8_t h[32]; bool present;
        if ((r = current(w, h, &present))) break;
        if (!present || !same(h, a->hash)) { a->status = USER_OWNED; r = save(w); continue; }
        a->status = REMOVING;
        if (!(r = save(w))) r = finish(w, a);
    }
    fs_contig_free(w, sizeof(*w)); return r;
}
