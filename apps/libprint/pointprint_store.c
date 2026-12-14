/* Inert package persistence. The future checked broker owns authority and
 * serialization; no registration or vendor execution here. SPDX-License-Identifier: MIT */
#include "pointprint_store.h"
#include "pointprint_stage.h"
#include <ciuki/sha256.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct record {
    struct pp_metadata metadata;
    struct pp_manifest manifest;
    uint32_t bound;
    uint8_t binding[32];
};
struct work {
    struct pp_store_ops ops;
    char root[PP_PATH];
    uint64_t last, end;
};
struct codec { uint8_t *p; size_t at, size; int error, decode; };
static void hash(const void *p, size_t n, uint8_t out[32])
{ struct sha256_ctx h; sha256_init(&h); sha256_update(&h, p, n); sha256_final(&h, out); }
static int status(int e) { return e > 0 ? -EINVAL : e; }
static int poll_work(void *v)
{
    struct work *w = v;
    uint64_t t = w->ops.now(w->ops.ctx);
    if (t < w->last || t >= w->end) return -ETIMEDOUT;
    w->last = t;
    int e = status(w->ops.poll(w->ops.ctx));
    if (e) return e;
    /* A retained-session check can itself block. Include its time at the
     * final pre-rename fence, where no later poll could catch an overrun. */
    t = w->ops.now(w->ops.ctx);
    if (t < w->last || t >= w->end) return -ETIMEDOUT;
    w->last = t;
    return 0;
}
static uint64_t clock_work(void *v) { struct work *w = v; return w->ops.now(w->ops.ctx); }
static int start(struct work *w, const char *root, const struct pp_store_ops *o)
{
    if (!root || !o || !o->now || !o->poll) return -EINVAL;
    size_t n = strnlen(root, PP_PATH);
    /* Leave space for a generation and its longest payload basename. */
    if (n < 2 || n > PP_PATH - 144 || root[0] != '/' || root[n-1] == '/') return -EINVAL;
    for (const char *p = root + 1; *p;) {
        const char *q = strchr(p, '/'); size_t k = q ? (size_t)(q-p) : strlen(p);
        if (!k || (k == 1 && *p == '.') || (k == 2 && !memcmp(p, "..", 2))) return -EINVAL;
        p += k; if (*p) p++;
    }
    memset(w, 0, sizeof(*w)); memcpy(w->root, root, n+1); w->ops = *o;
    w->last = w->ops.now(w->ops.ctx);
    if (w->last > UINT64_MAX - PP_WORK_MS) return -ETIMEDOUT;
    w->end = w->last + PP_WORK_MS;
    return poll_work(w);
}
static int before(struct work *w, uint64_t *end)
{
    int e = poll_work(w);
    if (!e) *end = w->end - w->last < PP_OPERATION_MS ? w->end : w->last + PP_OPERATION_MS;
    return e;
}
static int after(struct work *w, uint64_t end, int e)
{
    if (e) return e;
    e = poll_work(w);
    return !e && w->last >= end ? -ETIMEDOUT : e;
}
static void bytes(struct codec *c, void *p, size_t n)
{
    if (c->error) return;
    if (n > c->size - c->at) { c->error = -EINVAL; return; }
    if (c->decode) memcpy(p, c->p+c->at, n); else memcpy(c->p+c->at, p, n);
    c->at += n;
}
static void word(struct codec *c, uint32_t *v)
{
    uint8_t b[4];
    if (!c->decode) for (unsigned i=0; i<4; i++) b[i] = (uint8_t)(*v >> (8*i));
    bytes(c, b, 4);
    if (c->decode && !c->error) *v = b[0] | (uint32_t)b[1]<<8 | (uint32_t)b[2]<<16 | (uint32_t)b[3]<<24;
}
static void text(struct codec *c, char *s, size_t cap)
{
    uint32_t n = c->decode ? 0 : (uint32_t)strnlen(s, cap);
    word(c, &n);
    if (c->error) return;
    if (n >= cap) { c->error = -EINVAL; return; }
    bytes(c, s, n);
    if (c->decode && !c->error) {
        if (memchr(s, 0, n)) c->error = -EINVAL;
        s[n] = 0;
    }
}
static int record_codec(struct record *r, uint8_t *wire, size_t *size, int decode)
{
    if (decode && (*size < 48 || *size > PP_STORE_RECORD_BYTES)) return -EINVAL;
    size_t body = decode ? *size - 32 : PP_STORE_RECORD_BYTES - 32;
    if (decode) {
        uint8_t digest[32]; hash(wire, body, digest);
        if (memcmp(digest, wire+body, 32)) return -ESTALE;
        memset(r, 0, sizeof(*r));
    }
    struct codec c = {wire, 0, body, 0, decode};
    uint8_t magic[8] = {'P','P','P','K',1,0,0,0}; bytes(&c, magic, 8);
    if (memcmp(magic, "PPPK\1\0\0\0", 8)) return -EOPNOTSUPP;
    struct pp_metadata *m = &r->metadata; struct pp_manifest *f = &r->manifest;
    uint32_t peer = (uint32_t)m->peer; word(&c, &peer); m->peer = (enum pp_peer)peer;
    word(&c, &m->revision);
    text(&c, m->model, sizeof(m->model)); text(&c, m->environment, sizeof(m->environment));
    text(&c, m->source, sizeof(m->source)); text(&c, m->driver, sizeof(m->driver));
    text(&c, m->data, sizeof(m->data)); text(&c, m->config, sizeof(m->config));
    text(&c, m->help, sizeof(m->help)); text(&c, m->monitor, sizeof(m->monitor));
    text(&c, m->datatype, sizeof(m->datatype)); word(&c, &m->count);
    if (c.error || !m->count || m->count > PP_FILES) return -EINVAL;
    for (unsigned i=0; i<m->count; i++) text(&c, m->files[i].name, PP_NAME);
    word(&c, &r->bound); bytes(&c, r->binding, 32);
    if (r->bound > 1) return -EINVAL;
    if (!r->bound) { uint8_t zero[32] = {0}; if (memcmp(zero, r->binding, 32)) return -EINVAL; }
    word(&c, &f->count); word(&c, &f->bytes); bytes(&c, f->metadata, 32); bytes(&c, f->digest, 32);
    if (c.error || f->count != m->count) return -EINVAL;
    for (unsigned i=0; i<f->count; i++) { word(&c, &f->files[i].bytes); bytes(&c, f->files[i].digest, 32); }
    if (c.error || (decode && c.at != body)) return -EINVAL;
    int e = pp_manifest_check(m, r->bound ? r->binding : NULL, f); if (e) return e;
    if (!decode) { hash(wire, c.at, wire+c.at); *size = c.at+32; }
    return 0;
}
static int path(char out[PP_PATH], const char *dir, const char *leaf)
{
    int n = snprintf(out, PP_PATH, "%s/%s", dir, leaf);
    return n < 0 || n >= (int)PP_PATH ? -ENAMETOOLONG : 0;
}
static int nofollow_flags(int flags)
{
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    return flags | O_CLOEXEC | O_NONBLOCK;
}
static int type(const char *name, int directory, int optional)
{
    struct stat st;
#ifdef __CIUKIOS__
    /* The current native namespace has no symlink operation or lstat ABI.
     * The service verifies its local root before this private boundary. */
    if (stat(name, &st)) return optional && errno == ENOENT ? 1 : -errno;
#else
    if (lstat(name, &st)) return optional && errno == ENOENT ? 1 : -errno;
    if (S_ISLNK(st.st_mode)) return -ELOOP;
#endif
    if (directory ? !S_ISDIR(st.st_mode) : (!S_ISREG(st.st_mode) || st.st_nlink != 1)) return -EOPNOTSUPP;
    return 0;
}
static int sync_path(const char *p, struct work *w)
{
    uint64_t end; int e = before(w, &end); if (e) return e;
    int fd = open(p, nofollow_flags(O_RDONLY)); if (fd < 0) return -errno;
    e = fsync(fd) ? -errno : 0;
    if (close(fd) && !e) e = -errno;
    return after(w, end, e);
}
static int write_all(int fd, const uint8_t *p, size_t n, struct work *w)
{
    while (n) {
        uint64_t end; int e = before(w, &end); if (e) return e;
        ssize_t k = write(fd, p, n > PP_COPY_BYTES ? PP_COPY_BYTES : n);
        if (k < 0 && errno == EINTR) continue;
        e = after(w, end, k < 0 ? -errno : !k || (size_t)k > n ? -EIO : 0);
        if (e) return e;
        n -= (size_t)k; p += k;
    }
    return 0;
}
static int write_record(const char *dir, const uint8_t *wire, size_t n, struct work *w)
{
    char p[PP_PATH]; int e = path(p, dir, "intent.pp"); if (e) return e;
    uint64_t end; e = before(w, &end); if (e) return e;
    int fd = open(p, nofollow_flags(O_WRONLY|O_CREAT|O_EXCL), 0600);
    if (fd < 0) return -errno;
    e = after(w, end, 0);
    if (!e) e = write_all(fd, wire, n, w);
    if (!e) { e = before(w, &end); if (!e) e = after(w, end, fsync(fd) ? -errno : 0); }
    if (close(fd) && !e) e = -errno;
    if (!e) e = sync_path(dir, w);
    return e;
}
static int read_record(const char *dir, struct record *r, uint8_t *wire, size_t *n, struct work *w)
{
    char p[PP_PATH]; int e = path(p, dir, "intent.pp"); if (e) return e;
    uint64_t end; e = before(w, &end); if (e) return e;
    int fd = open(p, nofollow_flags(O_RDONLY)); if (fd < 0) return -errno;
    struct stat st;
    e = fstat(fd, &st) ? -errno : !S_ISREG(st.st_mode) || st.st_nlink != 1 ? -EOPNOTSUPP : 0;
    if (!e && (st.st_size < 0 || (uint64_t)st.st_size > PP_STORE_RECORD_BYTES)) e = -EFBIG;
    if (!e) *n = (size_t)st.st_size;
    for (size_t at=0; !e && at<*n;) {
        e = before(w, &end); if (e) break;
        ssize_t k = read(fd, wire+at, *n-at);
        if (k < 0 && errno == EINTR) continue;
        e = after(w, end, k < 0 ? -errno : !k || (size_t)k > *n-at ? -EIO : 0);
        if (!e) at += (size_t)k;
    }
    if (!e) {
        uint8_t extra; e = before(w, &end);
        if (!e) { ssize_t k = read(fd, &extra, 1); e = after(w, end, k < 0 ? -errno : k ? -ESTALE : 0); }
    }
    if (close(fd) && !e) e = -errno;
    return e ? e : record_codec(r, wire, n, 1);
}
static void hex_name(char *out, char prefix, const uint8_t *id, unsigned n)
{
    static const char hex[] = "0123456789abcdef";
    out[0] = prefix; out[1] = '-';
    for (unsigned i=0; i<n; i++) { out[2+2*i] = hex[id[i]>>4]; out[3+2*i] = hex[id[i]&15]; }
    out[2+2*n] = 0;
}
/* Validate the entire namespace before deletion or snapshotting. No recursive
 * deletion, wildcard unlink or ownership claim based on a filename prefix. */
static int namespace_check(const char *dir, const struct record *r, int complete, struct work *w)
{
    int e = type(dir, 1, 0); if (e) return e;
    DIR *d = opendir(dir); if (!d) return -errno;
    unsigned intent = 0, files = 0, entries = 0;
    for (;;) {
        e = poll_work(w); if (e) break;
        errno = 0; struct dirent *de = readdir(d); if (!de) { if (errno) e = -errno; break; }
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (++entries > 2) { e = -EINVAL; break; }
        char p[PP_PATH]; e = path(p, dir, de->d_name); if (e) break;
        if (!strcmp(de->d_name, "intent.pp")) { intent++; e = type(p, 0, 0); }
        else if (!strcmp(de->d_name, "files")) { files++; e = type(p, 1, 0); }
        else e = -EINVAL;
        if (e) break;
    }
    if (closedir(d) && !e) e = -errno;
    if (!e && (intent != 1 || (complete && files != 1))) e = -EINVAL;
    if (e || !files) return e;
    char sub[PP_PATH]; e = path(sub, dir, "files"); if (e) return e;
    d = opendir(sub); if (!d) return -errno;
    unsigned count = 0; uint8_t seen[PP_FILES] = {0};
    for (;;) {
        e = poll_work(w); if (e) break;
        errno = 0; struct dirent *de = readdir(d); if (!de) { if (errno) e = -errno; break; }
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        unsigned i = 0; for (; i<r->metadata.count; i++) if (!strcmp(de->d_name, r->metadata.files[i].name)) break;
        if (i == r->metadata.count || seen[i]) { e = -EINVAL; break; }
        seen[i] = 1; count++;
        char p[PP_PATH]; e = path(p, sub, de->d_name); if (!e) e = type(p, 0, 0);
        if (e) break;
    }
    if (closedir(d) && !e) e = -errno;
    if (!e && complete && count != r->metadata.count) e = -ENOENT;
    return e;
}
static int snapshot(const char *dir, const struct record *r, struct work *w, struct pp_package **out)
{
    int e = namespace_check(dir, r, 1, w); if (e) return e;
    struct pp_stage *s = calloc(1, sizeof(*s)); if (!s) return -ENOMEM;
    e = path(s->path, dir, "files");
    s->owned = s->sealed = 1; s->fd = -1; s->count = r->metadata.count;
    for (unsigned i=0; i<s->count; i++) strcpy(s->names[i], r->metadata.files[i].name);
    if (!e) e = pp_stage_package(s, &r->metadata, r->bound ? r->binding : NULL,
                                  &r->manifest, w, clock_work, poll_work, out);
    free(s); return e;
}
static int get_inner(struct work *w, const uint8_t id[32], struct pp_package **out,
                       uint8_t *expected, size_t expected_n)
{
    char leaf[67], dir[PP_PATH]; hex_name(leaf, 'p', id, 32);
    int e = path(dir, w->root, leaf); if (e) return e;
    e = type(dir, 1, 0); if (e) return e;
    struct record *r = calloc(1, sizeof(*r)); uint8_t *wire = malloc(PP_STORE_RECORD_BYTES);
    if (!r || !wire) { free(r); free(wire); return -ENOMEM; }
    size_t n = 0; e = read_record(dir, r, wire, &n, w);
    if (!e && memcmp(id, r->manifest.digest, 32)) e = -ESTALE;
    if (!e && expected && (n != expected_n || memcmp(wire, expected, n))) e = -ESTALE;
    if (!e) e = snapshot(dir, r, w, out);
    free(wire); free(r); return e;
}
static int check_record(const char *dir, const uint8_t *expected, size_t expected_n, struct work *w)
{
    struct record *r = calloc(1, sizeof(*r)); uint8_t *wire = malloc(PP_STORE_RECORD_BYTES);
    if (!r || !wire) { free(r); free(wire); return -ENOMEM; }
    size_t n = 0; int e = read_record(dir, r, wire, &n, w);
    if (!e && (n != expected_n || memcmp(wire, expected, n))) e = -ESTALE;
    free(wire); free(r); return e;
}
int pp_store_get(const char *root, const uint8_t digest[32], const struct pp_store_ops *ops,
                 struct pp_package **out)
{
    if (!out) return -EINVAL;
    *out = NULL; if (!digest) return -EINVAL;
    uint8_t id[32]; memcpy(id, digest, 32);
    struct work w; int e = start(&w, root, ops);
    if (!e) e = type(w.root, 1, 0);
    if (!e) e = get_inner(&w, id, out, NULL, 0);
    if (!e) e = poll_work(&w);
    if (e && *out) { pp_package_close(*out); *out = NULL; }
    return e;
}
/* Called only for an attempt created by this call or with a validated intent
 * at exclusive startup. A cleanup failure leaves the intent until payloads
 * are gone; an empty directory after the last unlink is safe to retry. */
static int discard(const char *dir, const struct record *r, struct work *w)
{
    int e = namespace_check(dir, r, 0, w); if (e) return e;
    char sub[PP_PATH], p[PP_PATH]; e = path(sub, dir, "files"); if (e) return e;
    for (unsigned i=0; !e && i<r->metadata.count; i++) {
        e = poll_work(w); if (!e) e = path(p, sub, r->metadata.files[i].name);
        if (!e && unlink(p) && errno != ENOENT) e = -errno;
    }
    if (!e && rmdir(sub) && errno != ENOENT) e = -errno;
    if (!e) e = sync_path(dir, w);
    if (!e) e = path(p, dir, "intent.pp");
    if (!e && unlink(p) && errno != ENOENT) e = -errno;
    if (!e && rmdir(dir)) e = -errno;
    if (!e) e = sync_path(w->root, w);
    return e;
}
static int copy_files(const char *dir, const struct record *r, const struct pp_package *p, struct work *w)
{
    char sub[PP_PATH]; int e = path(sub, dir, "files"); if (e) return e;
    if (mkdir(sub, 0700)) return -errno;
    uint8_t *buffer = malloc(PP_COPY_BYTES); if (!buffer) return -ENOMEM;
    for (unsigned i=0; !e && i<r->metadata.count; i++) {
        char file[PP_PATH]; e = path(file, sub, r->metadata.files[i].name); if (e) break;
        uint64_t end; e = before(w, &end); if (e) break;
        int fd = open(file, nofollow_flags(O_WRONLY|O_CREAT|O_EXCL), 0600); if (fd < 0) { e = -errno; break; }
        e = after(w, end, 0);
        for (uint32_t off=0; !e && off<r->manifest.files[i].bytes;) {
            e = poll_work(w); if (e) break;
            unsigned n = r->manifest.files[i].bytes - off; if (n > PP_COPY_BYTES) n = PP_COPY_BYTES;
            int k = pp_package_read(p, i, off, buffer, n);
            if (k != (int)n) { e = k < 0 ? k : -EIO; break; }
            e = write_all(fd, buffer, n, w); if (!e) off += n;
        }
        if (!e) { e = before(w, &end); if (!e) e = after(w, end, fsync(fd) ? -errno : 0); }
        if (close(fd) && !e) e = -errno;
    }
    free(buffer);
    if (!e) e = sync_path(sub, w);
    if (!e) e = sync_path(dir, w);
    return e;
}
int pp_store_put(const char *root, const uint8_t nonce[16], const struct pp_package *package,
                 const uint8_t binding[32], const struct pp_store_ops *ops, struct pp_store_result *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!nonce || !package) return -EINVAL;
    /* Pin records, nonce and optional binding before the first callback. */
    struct record *r = calloc(1, sizeof(*r)); uint8_t *wire = malloc(PP_STORE_RECORD_BYTES);
    if (!r || !wire) { free(r); free(wire); return -ENOMEM; }
    uint8_t unique[16]; memcpy(unique, nonce, 16);
    if (binding) { r->bound = 1; memcpy(r->binding, binding, 32); }
    int e = pp_package_records(package, &r->metadata, &r->manifest);
    size_t n = 0; if (!e) e = record_codec(r, wire, &n, 0);
    struct work w; if (!e) e = start(&w, root, ops);
    if (!e) e = type(w.root, 1, 0);
    char leaf[67], dest[PP_PATH], attempt[PP_PATH]; int owned = 0, renamed = 0;
    if (!e) { hex_name(leaf, 'p', r->manifest.digest, 32); e = path(dest, w.root, leaf); }
    if (!e) {
        int present = type(dest, 1, 1);
        if (present <= 0) {
            struct pp_package *existing = NULL;
            e = present ? present : get_inner(&w, r->manifest.digest, &existing, wire, n);
            pp_package_close(existing);
            if (!e) e = sync_path(w.root, &w);
            if (!e) { out->state = PP_STORE_DURABLE; out->reused = 1; memcpy(out->digest, r->manifest.digest, 32); }
            goto done;
        }
    }
    if (!e) { hex_name(leaf, 't', unique, 16); e = path(attempt, w.root, leaf); }
    if (!e) { e = poll_work(&w); if (!e && mkdir(attempt, 0700)) e = -errno; if (!e) owned = 1; }
    if (!e) e = write_record(attempt, wire, n, &w);
    if (!e) e = sync_path(w.root, &w);
    if (!e) e = copy_files(attempt, r, package, &w);
    if (!e) e = check_record(attempt, wire, n, &w);
    if (!e) {
        struct pp_package *checked = NULL;
        e = snapshot(attempt, r, &w, &checked); pp_package_close(checked);
    }
    if (!e) {
        /* One serialized service owns this protected root. Recheck absence;
         * POSIX/native rename can otherwise replace a preexisting empty dir. */
        int absent = type(dest, 1, 1); if (absent != 1) e = absent < 0 ? absent : -EEXIST;
    }
    if (!e) e = poll_work(&w); /* cancellation/subject check at this storage fence */
    if (!e && rename(attempt, dest)) e = -errno;
    else if (!e) {
        renamed = 1; out->state = PP_STORE_VISIBLE; memcpy(out->digest, r->manifest.digest, 32);
        /* The fence passed. No cancellation/deadline callback can undo it.
         * Still propagate every synchronous durability error. */
        int fd = open(w.root, nofollow_flags(O_RDONLY));
        e = fd < 0 ? -errno : fsync(fd) ? -errno : 0;
        if (fd >= 0 && close(fd) && !e) e = -errno;
        if (!e) out->state = PP_STORE_DURABLE;
    }
    if (e && owned && !renamed) {
        /* Best effort with an independent cleanup budget, without accepting
         * new work or ignoring a foreign file. Cancellation must not strand
         * ordinary fully described attempt files. Recovery handles failures. */
        struct work cleanup = w;
        cleanup.last = cleanup.ops.now(cleanup.ops.ctx);
        cleanup.end = cleanup.last > UINT64_MAX-PP_WORK_MS ? UINT64_MAX : cleanup.last+PP_WORK_MS;
        /* poll still enforces session lifetime: revoked attempts are cleaned
         * later by the exclusive service, not by an unowned background task. */
        (void)discard(attempt, r, &cleanup);
    }
done:
    free(wire); free(r); return e;
}
static int attempt_name(const char *s)
{
    if (strlen(s) != 34 || s[0] != 't' || s[1] != '-') return 0;
    for (unsigned i=2; i<34; i++) if (!((s[i]>='0' && s[i]<='9') || (s[i]>='a' && s[i]<='f'))) return 0;
    return 1;
}
static int empty(const char *dir)
{
    int e = type(dir, 1, 0); if (e) return e;
    DIR *d = opendir(dir); if (!d) return -errno;
    int result = 1;
    for (;;) {
        errno = 0; struct dirent *de = readdir(d);
        if (!de) { if (errno) result = -errno; break; }
        if (strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) { result = 0; break; }
    }
    if (closedir(d) && result >= 0) result = -errno;
    return result;
}
int pp_store_recover(const char *root, const struct pp_store_ops *ops, unsigned *removed)
{
    if (!removed) return -EINVAL;
    *removed = 0;
    struct work w; int e = start(&w, root, ops); if (e) return e;
    e = type(w.root, 1, 0); if (e) return e;
    /* Collect first: removing entries while using readdir is not portable. */
    char (*names)[35] = calloc(PP_STORE_ATTEMPTS, 35);
    struct record *r = calloc(1, sizeof(*r)); uint8_t *wire = malloc(PP_STORE_RECORD_BYTES);
    if (!names || !r || !wire) { free(names); free(r); free(wire); return -ENOMEM; }
    DIR *d = opendir(w.root); unsigned count = 0, entries = 0;
    if (!d) e = -errno;
    while (d && !e) {
        e = poll_work(&w); if (e) break;
        errno = 0; struct dirent *de = readdir(d); if (!de) { if (errno) e = -errno; break; }
        if (++entries > 4096) { e = -E2BIG; break; }
        if (!attempt_name(de->d_name)) continue;
        if (count == PP_STORE_ATTEMPTS) { e = -E2BIG; break; }
        strcpy(names[count++], de->d_name);
    }
    if (d && closedir(d) && !e) e = -errno;
    for (unsigned i=0; !e && i<count; i++) {
        char dir[PP_PATH]; e = path(dir, w.root, names[i]); if (e) break;
        int vacant = empty(dir); if (vacant < 0) { e = vacant; break; }
        if (vacant) { if (rmdir(dir)) e = -errno; if (!e) e = sync_path(w.root, &w); }
        else {
            size_t n = 0; e = read_record(dir, r, wire, &n, &w);
            if (!e) e = discard(dir, r, &w);
        }
        if (!e) (*removed)++;
    }
    if (!e) e = sync_path(w.root, &w);
    free(wire); free(r); free(names); return e;
}

static int fold_equal(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
static int generation_name(const char *s, uint8_t id[32])
{
    if (s[0] != 'p' || s[1] != '-' || strlen(s) != 66) return 0;
    for (unsigned i = 0; i < 32; i++) {
        int hi = -1, lo = -1;
        char a = s[2 + 2*i], b = s[3 + 2*i];
        hi = a >= '0' && a <= '9' ? a - '0' : a >= 'a' && a <= 'f' ? a - 'a' + 10 : -1;
        lo = b >= '0' && b <= '9' ? b - '0' : b >= 'a' && b <= 'f' ? b - 'a' + 10 : -1;
        if (hi < 0 || lo < 0) return 0;
        id[i] = (uint8_t)(hi * 16 + lo);
    }
    return 1;
}
int pp_store_find(const char *root, const char *model, const struct pp_store_ops *ops,
                  struct pp_store_entry *out, unsigned capacity, unsigned *count)
{
    if (!count) return -EINVAL;
    *count = 0;
    if (!model || !*model || strnlen(model, 128) == 128 || (capacity && !out)) return -EINVAL;
    if (out && capacity) memset(out, 0, capacity * sizeof(*out));
    struct work w; int e = start(&w, root, ops); if (e) return e;
    e = type(w.root, 1, 0); if (e) return e;
    char (*names)[67] = calloc(PP_STORE_ATTEMPTS, 67);
    struct record *r = calloc(1, sizeof(*r)); uint8_t *wire = malloc(PP_STORE_RECORD_BYTES);
    if (!names || !r || !wire) { free(names); free(r); free(wire); return -ENOMEM; }
    DIR *d = opendir(w.root); unsigned found = 0, entries = 0;
    if (!d) e = -errno;
    while (d && !e) {
        e = poll_work(&w); if (e) break;
        errno = 0; struct dirent *de = readdir(d); if (!de) { if (errno) e = -errno; break; }
        if (++entries > 4096) { e = -E2BIG; break; }
        uint8_t id[32]; if (!generation_name(de->d_name, id)) continue;
        if (found == PP_STORE_ATTEMPTS) { e = -E2BIG; break; }
        strcpy(names[found++], de->d_name);
    }
    if (d && closedir(d) && !e) e = -errno;
    unsigned matches = 0;
    for (unsigned i = 0; !e && i < found; i++) {
        char dir[PP_PATH]; uint8_t id[32];
        if (!generation_name(names[i], id)) { e = -EINVAL; break; }
        e = path(dir, w.root, names[i]); if (e) break;
        e = type(dir, 1, 0); if (e) break;
        size_t n = 0; e = read_record(dir, r, wire, &n, &w); if (e) break;
        if (memcmp(id, r->manifest.digest, 32)) { e = -ESTALE; break; }
        if (!fold_equal(r->metadata.model, model)) continue;
        if (out && matches < capacity) {
            memcpy(out[matches].digest, id, 32); out[matches].revision = r->metadata.revision;
            memcpy(out[matches].model, r->metadata.model, sizeof(out[matches].model));
            memcpy(out[matches].driver, r->metadata.driver, sizeof(out[matches].driver));
        }
        matches++;
    }
    if (!e) e = poll_work(&w);
    free(wire); free(r); free(names);
    if (e) { if (out && capacity) memset(out, 0, capacity * sizeof(*out)); return e; }
    *count = matches; return 0;
}
