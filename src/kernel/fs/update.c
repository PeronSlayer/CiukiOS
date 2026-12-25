/* fx-ota: CiukiOS update packages: manifest parsing, staging, the boot-time
 * apply and the rollback set (docs/design/ciukios-update.md sections 3-6).
 * Model: Windows 98 WININIT.INI [rename] pending operations performed at the
 * next start before the system is up (Wine wineboot.c "wininit"), the
 * NT PendingFileRenameOperations ordering (MoveFileEx documentation), and
 * XP's Last Known Good for the fallback. Every step is idempotent: a power
 * cut anywhere resumes at the next start; the verified bytes go to
 * <path>.cup first, then delete + rename publish them (the storage contract's
 * operation-specific delete/rename ordering). Host-tested over the fake media
 * of tests/host/fs (test_update_apply.c).
 * fx-delta-update: `file patch` entries carry a CDL1 delta (fs/update_delta.c)
 * over the installed file; staging verifies the base and dry-runs the delta,
 * the apply rebuilds the target from its rollback copy (the base, kept until
 * the next update), and files of update_inplace_min_bytes or more are
 * rewritten in place from a source that outlives the operation. Space checks
 * count the real bytes, entry by entry (plan_space).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/update.h>
#include <ciuki/bootstat.h>
#include <ciuki/sha256.h>
#include <ciuki/abi.h>

void (*update_metadata_observer)(const struct update_header *);
void (*update_progress_observer)(unsigned,unsigned,unsigned);
void update_progress(unsigned phase,unsigned done,unsigned total)
{ if(update_progress_observer) update_progress_observer(phase,done,total); }
extern int proc_update_holders(const char *,char names[256]) __attribute__((weak));
extern void klog(const char *, ...) __attribute__((weak));
/* fx-sshdisk Part B: every space decision is a klog record (formerly a
 * compiled-out TRACE), so a refusal carries its numbers in the boot log:
 * free = vfs_free_space (exact, or the bound while the FAT is counted),
 * need = the bytes the decision required, known = the count was exact. */
static void space_record(const char *phase, uint64_t free_bytes, bool known, uint64_t staged, uint64_t peak,
                         uint64_t credit, uint64_t need, int result)
{
    if (klog) klog("[update] space %s free=%llu known=%u staged=%llu peak=%llu credit=%llu need=%llu result=%d",
                   phase, (unsigned long long)free_bytes, known ? 1u : 0u, (unsigned long long)staged,
                   (unsigned long long)peak, (unsigned long long)credit, (unsigned long long)need, result);
}
#include "vfs.h"
#include "path.h"

#define CHUNK 4096u
#ifdef UPDATE_DEBUG
#include <stdio.h>
#define TRACE(...) fprintf(stderr, "[update-trace] " __VA_ARGS__)
#else
#define TRACE(...) ((void)0)
#endif
#define FS_ESTALE_LOCAL 116 /* ESTALE: built for another installed version */
#define STAGE_NAME_BYTES 16u

/* ---- VFS helpers ---- */
struct work {
    struct vfs_table *t; unsigned drive;
    char a[FS_PATH_BYTES], b[FS_PATH_BYTES], c[FS_PATH_BYTES], d[FS_PATH_BYTES]; /* d: make_parents only */
    char s[FS_PATH_BYTES]; /* fx-delta-update: the apply's staged file (whole file or delta) */
    uint8_t buffer[CHUNK];
    char *manifest; size_t manifest_bytes;
    uint8_t signature[UPDATE_SIGNATURE_MAX]; size_t signature_bytes;
    struct update_header header;
    struct update_entry entry;
};
static int err(int e) { return e >= 0 ? e : e < -FS_EUCLEAN ? -FS_EIO : e; }
/* H2: the margin kept free beyond the apply's peak (plan_space; 1 MiB; the
 * host harness raises it to exercise the refusal). */
uint64_t update_apply_margin_bytes = 1u << 20;
static int join(char out[FS_PATH_BYTES], unsigned drive, const char *a, const char *b)
{
    size_t x = update_slen(a), y = b ? update_slen(b) : 0;
    if (2 + x + y + 1 > FS_PATH_BYTES) return -FS_ENAMETOOLONG;
    out[0] = (char)('A' + drive); out[1] = ':';
    __builtin_memcpy(out + 2, a, x);
    if (y) __builtin_memcpy(out + 2 + x, b, y);
    out[2 + x + y] = 0;
    return 0;
}
static bool exists(struct work *w, const char *path, struct fat_entry *e)
{
    struct fat_entry tmp;
    return vfs_stat(w->t, path, e ? e : &tmp) == 0;
}
/* mkdir -p of every folder of a full path "C:/a/b/file" (the leaf excluded). */
static int make_parents(struct work *w, const char *path)
{
    size_t n = update_slen(path);
    if (n >= FS_PATH_BYTES) return -FS_ENAMETOOLONG;
    __builtin_memcpy(w->d, path, n + 1);
    for (size_t i = 3; i < n; i++) if (w->d[i] == '/') {
        w->d[i] = 0;
        int e = vfs_mkdir(w->t, w->d, 0);
        if (e && e != -FS_EEXIST) return err(e);
        w->d[i] = '/';
    }
    return 0;
}
static int hash_file(struct work *w, const char *path, uint8_t digest[32], uint32_t *size)
{
    int fd = vfs_open(w->t, path, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return err(fd);
    struct sha256_ctx h; sha256_init(&h); uint32_t total = 0; int e = 0;
    for (;;) {
        size_t got = 0;
        e = err(vfs_read(w->t, fd, w->buffer, sizeof(w->buffer), &got));
        if (e || !got) break;
        sha256_update(&h, w->buffer, got); total += (uint32_t)got;
    }
    int c = err(vfs_close(w->t, fd));
    if (!e) e = c;
    sha256_final(&h, digest);
    if (size) *size = total;
    return e;
}
static bool file_matches(struct work *w, const char *path, uint32_t size, const uint8_t sha[32])
{
    struct fat_entry e;
    if (!exists(w, path, &e) || e.size != size || (e.attr & FAT_ATTR_DIR)) return false;
    uint8_t d[32]; uint32_t n;
    return !hash_file(w, path, d, &n) && n == size && !__builtin_memcmp(d, sha, 32);
}
/* Write `size` bytes from the reader (file or package) to a new file at
 * `to`, hashing them; the digest must equal `sha` when given. Committed. */
typedef int (*reader_fn)(struct work *w, void *ctx, uint32_t at, void *buf, uint32_t n);
static int write_from(struct work *w, const char *to, reader_fn read, void *ctx, uint32_t base, uint32_t size, const uint8_t *sha)
{
    int e = make_parents(w, to);
    if (e) return e;
    int fd = vfs_open(w->t, to, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0);
    if (fd < 0) { TRACE("write_from open %s error=%d\n", to, fd); return err(fd); }
    struct sha256_ctx h; sha256_init(&h);
    for (uint32_t at = 0; !e && at < size;) {
        uint32_t want = size - at < CHUNK ? size - at : CHUNK; size_t done = 0;
        e = read(w, ctx, base + at, w->buffer, want);
        if (!e) { sha256_update(&h, w->buffer, want); e = err(vfs_write(w->t, fd, w->buffer, want, &done)); }
        if (!e && done != want) e = -FS_EIO;
        at += want;
    }
    if (!e) e = err(vfs_commit(w->t, fd));
    int c = err(vfs_close(w->t, fd));
    if (!e) e = c;
    uint8_t d[32]; sha256_final(&h, d);
    if (!e && sha && __builtin_memcmp(d, sha, 32)) e = -FS_EILSEQ;
    if (e) { TRACE("write_from %s size=%u error=%d\n", to, size, e); (void)vfs_delete(w->t, to); }
    return e;
}
struct file_reader { int fd; uint32_t at; };
static int read_file_at(struct work *w, void *ctx, uint32_t at, void *buf, uint32_t n)
{
    struct file_reader *r = ctx;
    if (r->at != at) { uint64_t pos; int e = err(vfs_seek(w->t, r->fd, (int64_t)at, VFS_SEEK_SET, &pos)); if (e) return e; r->at = at; }
    size_t got = 0; int e = err(vfs_read(w->t, r->fd, buf, n, &got));
    if (!e && got != n) e = -FS_EIO;
    r->at += n;
    return e;
}
static int read_package_at(struct work *w, void *ctx, uint32_t at, void *buf, uint32_t n)
{
    const struct update_source *s = ctx; (void)w;
    if (at > s->bytes || n > s->bytes - at) return -FS_EINVAL;
    return s->read(s->ctx, at, buf, n);
}
/* ---- fx-delta-update: a CDL1 delta over two FAT files ---- */
struct delta_files { struct work *w; struct file_reader delta, source; int out; };
static int delta_bytes(void *ctx, uint32_t at, void *buf, uint32_t n)
{ struct delta_files *d = ctx; return read_file_at(d->w, &d->delta, at, buf, n); }
static int source_bytes(void *ctx, uint32_t at, void *buf, uint32_t n)
{ struct delta_files *d = ctx; return read_file_at(d->w, &d->source, at, buf, n); }
static int target_bytes(void *ctx, const void *buf, uint32_t n)
{
    struct delta_files *d = ctx; size_t done = 0;
    int e = err(vfs_write(d->w->t, d->out, buf, n, &done));
    return e ? e : done != n ? -FS_EIO : 0;
}
/* Run the delta file `delta` over the base file `source`: into a new file
 * `to` (committed; deleted again on any failure) or, with to == 0, as a dry
 * run. The produced bytes must hash to sha; a malformed delta, a base of the
 * wrong size or a wrong result is -EILSEQ (it does not match what the
 * signed manifest says). */
static int run_delta(struct work *w, const char *to, const char *source, const char *delta, uint32_t size, const uint8_t sha[32])
{
    struct fat_entry s, d;
    if (!exists(w, source, &s) || (s.attr & FAT_ATTR_DIR) || !exists(w, delta, &d) || (d.attr & FAT_ATTR_DIR)) return -FS_ENOENT;
    struct delta_files f = { w, { -1, 0 }, { -1, 0 }, -1 };
    f.delta.fd = vfs_open(w->t, delta, VFS_READ, VFS_DENY_WRITE, 0);
    if (f.delta.fd < 0) return err(f.delta.fd);
    int e = 0;
    f.source.fd = vfs_open(w->t, source, VFS_READ, VFS_DENY_WRITE, 0);
    if (f.source.fd < 0) e = err(f.source.fd);
    if (!e && to) {
        e = make_parents(w, to);
        if (!e) { f.out = vfs_open(w->t, to, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0); if (f.out < 0) e = err(f.out); }
    }
    struct sha256_ctx h; sha256_init(&h);
    if (!e) {
        struct update_delta_io io = { .ctx = &f, .delta_bytes = d.size, .source_bytes = s.size,
                                      .delta = delta_bytes, .source = source_bytes, .sink = to ? target_bytes : 0 };
        e = update_delta_apply(&io, size, w->buffer, sizeof(w->buffer), &h);
        if (e == -FS_EINVAL) e = -FS_EILSEQ;
    }
    if (f.out >= 0) { if (!e) e = err(vfs_commit(w->t, f.out)); int c = err(vfs_close(w->t, f.out)); if (!e) e = c; }
    if (f.source.fd >= 0) { int c = err(vfs_close(w->t, f.source.fd)); if (!e) e = c; }
    { int c = err(vfs_close(w->t, f.delta.fd)); if (!e) e = c; }
    uint8_t got[32]; sha256_final(&h, got);
    if (!e && __builtin_memcmp(got, sha, 32)) e = -FS_EILSEQ;
    if (e) { TRACE("delta %s over %s -> %s size=%u error=%d\n", delta, source, to ? to : "(dry run)", size, e); if (f.out >= 0) (void)vfs_delete(w->t, to); }
    return e;
}
/* The bytes of a publication into a new file `to`: the whole file `source`
 * (verified against sha when given), or the delta `delta` over the base
 * `source` (fx-delta-update; `size` and sha from the manifest). */
static int produce(struct work *w, const char *to, const char *source, const char *delta, uint32_t size, const uint8_t *sha)
{
    if (delta) return run_delta(w, to, source, delta, size, sha);
    struct fat_entry e;
    if (!exists(w, source, &e) || (e.attr & FAT_ATTR_DIR)) return -FS_ENOENT;
    struct file_reader r = { vfs_open(w->t, source, VFS_READ, VFS_DENY_WRITE, 0), 0 };
    if (r.fd < 0) return err(r.fd);
    int x = write_from(w, to, read_file_at, &r, 0, e.size, sha);
    int c = err(vfs_close(w->t, r.fd));
    return x ? x : c;
}
/* Copy a whole file (size from its entry) to `to` (a torn copy fails, the
 * caller retries). */
static int copy_file(struct work *w, const char *from, const char *to) { return produce(w, to, from, 0, 0, 0); }
/* Publish `source` (or the delta `delta` over the base `source`) as
 * `target`: <target>.cup gets the bytes (verified against sha when given),
 * then delete + rename. A cut between the delete and the rename leaves
 * <target>.cup, found again by the next run.
 * fx-delta-update: in_place (update_in_place) rewrites the target itself
 * (truncate, write, commit): its source outlives the operation (the staged
 * copy until PENDING goes, the rollback copy until the set is replaced), so a
 * cut leaves a torn target that the resumed run, which reads only the source,
 * rewrites; the volume needs no room for a second copy of a large file. */
static int install_file(struct work *w, const char *target, const char *source, const char *delta, const uint8_t *sha,
                        uint32_t size, bool in_place)
{
    if (in_place) {
        int r = produce(w, target, source, delta, size, sha);
        if (r) TRACE("install in place %s error=%d\n", target, r);
        return r;
    }
    size_t n = update_slen(target);
    if (n + 5 > FS_PATH_BYTES) return -FS_ENAMETOOLONG;
    char *temp = w->b; __builtin_memcpy(temp, target, n); __builtin_memcpy(temp + n, UPDATE_TEMP_SUFFIX, 5);
    struct fat_entry s;
    bool temp_ok = false;
    if (exists(w, temp, &s) && sha) {
        uint8_t d[32]; uint32_t size;
        temp_ok = !hash_file(w, temp, d, &size) && !__builtin_memcmp(d, sha, 32);
    }
    int e = 0;
    if (!temp_ok) {
        if (!exists(w, source, &s)) return -FS_ENOENT;
        (void)vfs_delete(w->t, temp);
        e = produce(w, temp, source, delta, size, sha);
        if (e) return e;
    }
    e = vfs_delete(w->t, target);
    if (e && e != -FS_ENOENT) { TRACE("install delete %s error=%d\n", target, e); return err(e); }
    e = err(vfs_rename(w->t, temp, target));
    if (e == -FS_ENOSPC) {
        /* A torn earlier rename can leave the temp as a bare short entry;
         * the in-place FAT rename then has no LFN slot before it. A fresh
         * copy gets a complete entry set in free slots (fat_rename). */
        TRACE("install rename %s -> %s: no slot, recopying\n", temp, target);
        (void)vfs_delete(w->t, temp);
        e = produce(w, temp, source, delta, size, sha);
        if (!e) e = err(vfs_rename(w->t, temp, target));
    }
    if (e) TRACE("install rename %s -> %s error=%d\n", temp, target, e);
    /* Maintenance publication is durable before its retained source can
     * be reclaimed; ordinary rename now only accepts shared cache state. */
    if (!e) e=err(vfs_flush_drive(w->t,w->drive));
    return e;
}
/* Delete a whole tree below `root` (a full "C:/..." path) and the root
 * itself, without recursion: one path buffer walks down into the first
 * entry of each folder and back up when a folder is empty. Names an
 * interrupted apply left as bare short aliases (LFN entries lost) are
 * removed too, since the listing names them. */
static int purge_tree(struct work *w, const char *root, const char *keep_last)
{
    size_t rn = update_slen(root);
    if (rn + 3 > FS_PATH_BYTES) return -FS_ENAMETOOLONG;
    __builtin_memcpy(w->c, root, rn + 1);
    struct fat_entry probe;
    if (vfs_stat(w->t, w->c, &probe)) return 0;                 /* nothing there */
    if (!(probe.attr & FAT_ATTR_DIR)) { int r = vfs_delete(w->t, w->c); return r == -FS_ENOENT ? 0 : err(r); }
    for (unsigned guard = 0; guard < 100000; guard++) {
        size_t n = update_slen(w->c);
        if (n + 3 > FS_PATH_BYTES) return -FS_ENAMETOOLONG;
        __builtin_memcpy(w->b, w->c, n); __builtin_memcpy(w->b + n, "/*", 3);
        struct vfs_find find; struct fat_entry e; bool found = false;
        /* DOS find semantics: the mask admits hidden, system and folder entries.
         * keep_last (the set's manifest) goes after everything else, so an
         * interrupted purge never leaves a tree without the manifest that
         * names it. */
        int r = vfs_find_first(w->t, w->b, FAT_ATTR_HIDDEN | FAT_ATTR_SYSTEM | FAT_ATTR_DIR, &find, &e);
        while (!r) {
            bool dots = e.name[0] == '.' && (!e.name[1] || (e.name[1] == '.' && !e.name[2]));
            bool kept = keep_last && n == rn && update_same_fold(e.name, keep_last);
            if (!dots && !kept) { found = true; break; }
            r = vfs_find_next(w->t, &find, &e);
        }
        if (r && r != -FS_ENOENT) return err(r);
        if (found) {
            size_t k = update_slen(e.name);
            if (n + 1 + k + 1 > FS_PATH_BYTES) return -FS_ENAMETOOLONG;
            w->c[n] = '/'; __builtin_memcpy(w->c + n + 1, e.name, k + 1);
            if (e.attr & FAT_ATTR_DIR) continue;                /* descend */
            r = vfs_delete(w->t, w->c);
            if (r && r != -FS_ENOENT) return err(r);
            w->c[n] = 0;
            continue;
        }
        if (n <= rn && keep_last) {                             /* the root: the kept file last */
            r=vfs_flush_drive(w->t,w->drive); if (r) return err(r);
            size_t k = update_slen(keep_last);
            if (n + 1 + k + 1 > FS_PATH_BYTES) return -FS_ENAMETOOLONG;
            w->c[n] = '/'; __builtin_memcpy(w->c + n + 1, keep_last, k + 1);
            r = vfs_delete(w->t, w->c);
            if (r && r != -FS_ENOENT) return err(r);
            w->c[n] = 0;
        }
        r = vfs_rmdir(w->t, w->c);                              /* empty: remove and ascend */
        if (r && r != -FS_ENOENT) return err(r);
        if (n <= rn) return 0;
        while (n > rn && w->c[n] != '/') n--;
        w->c[n] = 0;
    }
    return -FS_ELOOP;
}
static int purge_dir(struct work *w, const char *dir) { return purge_tree(w, dir, 0); }
static void stage_name(char out[STAGE_NAME_BYTES], unsigned i)
{
    static const char digits[] = "0123456789";
    out[0] = 'F';
    for (unsigned k = 0; k < 7; k++) { out[7 - k] = digits[i % 10]; i /= 10; }
    __builtin_memcpy(out + 8, ".BIN", 5);
}
static int stage_path(struct work *w, char out[FS_PATH_BYTES], unsigned i)
{
    char name[STAGE_NAME_BYTES]; stage_name(name, i);
    int e = join(out, w->drive, UPDATE_STAGE_DIR "/", name);
    return e;
}
/* Read MANIFEST.CUP (header + manifest + signature) into w; verifies the
 * signature and parses. */
static int load_manifest(struct work *w, const char *path)
{
    int e = join(w->a, w->drive, path, 0);
    if (e) return e;
    struct fat_entry f;
    if (!exists(w, w->a, &f)) return -FS_ENOENT;
    if (f.size < UPDATE_HEADER_BYTES || f.size > UPDATE_HEADER_BYTES + UPDATE_MANIFEST_MAX + UPDATE_SIGNATURE_MAX) return -FS_EINVAL;
    int fd = vfs_open(w->t, w->a, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return err(fd);
    uint8_t head[UPDATE_HEADER_BYTES]; size_t got = 0;
    e = err(vfs_read(w->t, fd, head, sizeof(head), &got));
    if (!e && (got != sizeof(head) || __builtin_memcmp(head, UPDATE_MAGIC, 4))) e = -FS_EINVAL;
    uint32_t m = fs_rd32(head + 4), s = fs_rd32(head + 8);
    if (!e && (!m || m > UPDATE_MANIFEST_MAX || !s || s > UPDATE_SIGNATURE_MAX || f.size != UPDATE_HEADER_BYTES + m + s)) e = -FS_EINVAL;
    if (!e) {
        if (w->manifest) fs_contig_free(w->manifest, w->manifest_bytes);
        w->manifest = fs_contig_alloc(m); w->manifest_bytes = m;
        if (!w->manifest) e = -FS_ENOMEM;
    }
    for (uint32_t at = 0; !e && at < m;) {
        e = err(vfs_read(w->t, fd, w->manifest + at, m - at, &got));
        if (!e && !got) e = -FS_EIO;
        at += (uint32_t)got;
    }
    if (!e) { e = err(vfs_read(w->t, fd, w->signature, s, &got)); if (!e && got != s) e = -FS_EIO; w->signature_bytes = s; }
    int c = err(vfs_close(w->t, fd));
    if (!e) e = c;
    if (!e) e = update_verify_signature((const uint8_t *)w->manifest, m, w->signature, s);
    if (!e) e = update_manifest_parse(w->manifest, m, &w->header);
    return e;
}
static struct work *work_new(struct vfs_table *t, unsigned drive)
{
    struct work *w = fs_contig_alloc(sizeof(*w));
    if (!w) return 0;
    __builtin_memset(w, 0, sizeof(*w));
    w->t = t; w->drive = drive;
    return w;
}
static void work_free(struct work *w)
{
    if (w->manifest) fs_contig_free(w->manifest, w->manifest_bytes);
    fs_contig_free(w, sizeof(*w));
}
/* A small text file, committed. */
static int write_text(struct work *w, const char *path, const char *text, size_t n)
{
    int e = join(w->a, w->drive, path, 0);
    if (e) return e;
    e = make_parents(w, w->a);
    if (e) return e;
    int fd = vfs_open(w->t, w->a, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0);
    if (fd < 0) return err(fd);
    size_t done = 0;
    e = n ? err(vfs_write(w->t, fd, text, n, &done)) : 0;
    if (!e && done != n) e = -FS_EIO;
    if (!e) e = err(vfs_commit(w->t, fd));
    int c = err(vfs_close(w->t, fd));
    return e ? e : c;
}
static int read_text(struct work *w, const char *path, char *out, size_t cap, size_t *n)
{
    int e = join(w->a, w->drive, path, 0);
    if (e) return e;
    int fd = vfs_open(w->t, w->a, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return err(fd);
    e = err(vfs_read(w->t, fd, out, cap - 1, n));
    int c = err(vfs_close(w->t, fd));
    if (!e) e = c;
    if (!e) out[*n] = 0;
    return e;
}

/* ---- fx-delta-update: the real bytes of a staging and an apply ----
 * Every size is rounded up to the volume's cluster. The apply walks the
 * manifest in order; for each entry it may make the rollback copy of an
 * existing target (kept: + its size), then publish the new bytes through
 * <path>.cup (transient + new size, then the old file goes) or in place
 * (truncate and rewrite: + new - old). The peak of that running total is what
 * the volume must hold beyond its current use; an older rollback set is
 * purged before any copy (step 3), so its bytes count as room. Remove
 * entries free nothing until the end (conservative); a target that already
 * holds the new bytes is still counted (no hashing here). */
static uint64_t round_up(uint64_t bytes, uint32_t cluster) { return cluster > 1 ? (bytes + cluster - 1) / cluster * cluster : bytes; }
struct space_plan { uint64_t staged, peak, credit; };
static int plan_space(struct work *w, bool same_set, uint32_t cluster, struct space_plan *out)
{
    int64_t running = 0, peak = 0;
    out->staged = 0;
    for (unsigned i = 0; i < w->header.files; i++) {
        int e = update_manifest_entry(w->manifest, w->manifest_bytes, &w->header, i, &w->entry);
        if (e) return e;
        out->staged += round_up(update_entry_payload(&w->entry), cluster);
        if (join(w->a, w->drive, w->entry.path, 0) || join(w->c, w->drive, UPDATE_ROLLBACK_DIR, w->entry.path)) continue;
        struct fat_entry cur; bool present = exists(w, w->a, &cur) && !(cur.attr & FAT_ATTR_DIR);
        int64_t old = present ? (int64_t)round_up(cur.size, cluster) : 0;
        if (present && !(same_set && exists(w, w->c, 0))) { running += old; if (running > peak) peak = running; }
        if (w->entry.action == UPDATE_REMOVE) continue;
        int64_t fresh = (int64_t)round_up(w->entry.size, cluster);
        int64_t transient = update_in_place(w->entry.path, w->entry.size) ? fresh - old : fresh;
        if (running + transient > peak) peak = running + transient;
        running += fresh - old;
        if (running > peak) peak = running;
    }
    out->peak = (uint64_t)peak;
    return 0;
}
/* The bytes of the rollback set on the volume (its copies; the manifest and
 * the .absent records are within the margins), 0 without a valid set. */
static uint64_t rollback_set_bytes(struct vfs_table *t, unsigned drive, uint32_t cluster)
{
    struct work *o = work_new(t, drive);
    if (!o) return 0;
    uint64_t total = 0;
    if (!load_manifest(o, UPDATE_ROLLBACK_MANIFEST)) {
        for (unsigned i = 0; i < o->header.files; i++) {
            struct fat_entry f;
            if (update_manifest_entry(o->manifest, o->manifest_bytes, &o->header, i, &o->entry) ||
                join(o->c, drive, UPDATE_ROLLBACK_DIR, o->entry.path)) continue;
            if (exists(o, o->c, &f) && !(f.attr & FAT_ATTR_DIR)) total += round_up(f.size, cluster);
        }
    }
    work_free(o);
    return total;
}
static uint64_t room_needed(const struct space_plan *p) { return p->peak > p->credit ? p->peak - p->credit : 0; }

/* ---- public VFS operations ---- */
int update_identity(struct vfs_table *t, unsigned drive, char out[UPDATE_HEX])
{
    struct work *w = work_new(t, drive);
    if (!w) return -FS_ENOMEM;
    uint8_t d[32]; uint32_t n;
    int e = join(w->a, drive, UPDATE_SFC_LIST, 0);
    if (!e) e = hash_file(w, w->a, d, &n);
    if (e == -FS_ENOENT) { __builtin_memcpy(out, "none", 5); e = 0; }
    else if (!e) update_hex(d, 32, out, UPDATE_HEX);
    work_free(w);
    return e;
}
int update_status(struct vfs_table *t, unsigned drive, struct update_status *out)
{
    __builtin_memset(out, 0, sizeof(*out));
    __builtin_memcpy(out->base, "unknown", 8);
    int e = update_identity(t, drive, out->identity);
    if (e) return e;
    struct work *w = work_new(t, drive);
    if (!w) return -FS_ENOMEM;
    size_t n = 0; char text[80];
    if(!join(w->a,drive,UPDATE_RECOVER,0) && exists(w,w->a,0)) {
        out->recovering=true;
        out->rollback_recovery=read_text(w,UPDATE_RECOVER,text,sizeof(text),&n) ||
            n!=6 || __builtin_memcmp(text,"apply\n",6);
    }
    if (!read_text(w, UPDATE_BASE, text, sizeof(text), &n) && n >= 64 && update_hex_text(text, 64)) { __builtin_memcpy(out->base, text, 64); out->base[64] = 0; }
    if (!join(w->a, drive, UPDATE_PENDING, 0) && exists(w, w->a, 0)) {
        out->pending = true;
        if (!load_manifest(w, UPDATE_MANIFEST)) {
            __builtin_memcpy(out->target, w->header.target_identity, UPDATE_HEX);
            __builtin_memcpy(out->version, w->header.version, sizeof(out->version));
            out->pending_files = w->header.files;
            out->layout_migration = w->header.layout_migration;
            out->restart = w->header.restart;
            out->restart_files = w->header.restart_files;
            __builtin_memcpy(out->title,w->header.title,sizeof(out->title));
            __builtin_memcpy(out->components,w->header.components,sizeof(out->components));
        }
    }
    if (!join(w->a, drive, UPDATE_ROLLBACK_MANIFEST, 0) && exists(w, w->a, 0)) {
        out->rollback_set = true;
        if (!load_manifest(w, UPDATE_ROLLBACK_MANIFEST)) {
            if(!out->pending)out->layout_migration = w->header.layout_migration;
            if(!out->pending) {
                __builtin_memcpy(out->target,w->header.target_identity,sizeof(out->target));
                __builtin_memcpy(out->version,w->header.version,sizeof(out->version));
                __builtin_memcpy(out->title,w->header.title,sizeof(out->title));
                __builtin_memcpy(out->components,w->header.components,sizeof(out->components));
            }
        }
    }
    work_free(w);
    return 0;
}
int update_cancel(struct vfs_table *t, unsigned drive)
{
    struct work *w = work_new(t, drive);
    if (!w) return -FS_ENOMEM;
    int e = join(w->a, drive, UPDATE_PENDING, 0);
    if (!e) { e = vfs_delete(w->t, w->a); if (e == -FS_ENOENT) e = 0; else e = err(e); }
    /* Retire the arm marker before reclaiming any staged source it names. */
    if (!e) e=err(vfs_flush_drive(w->t,drive));
    if (!e) e = join(w->a, drive, UPDATE_MANIFEST, 0);
    if (!e) { int d = vfs_delete(w->t, w->a); if (d && d != -FS_ENOENT) e = err(d); }
    if (!e) e = join(w->a, drive, UPDATE_STAGE_DIR, 0);
    if (!e) e = purge_dir(w, w->a);
    if (!e) e=err(vfs_flush_drive(w->t, drive));
    work_free(w);
    return e;
}
int update_recovery_finish(struct vfs_table *t,unsigned drive)
{
    struct work *w=work_new(t,drive); if(!w)return -FS_ENOMEM;
    int e=join(w->a,drive,UPDATE_RECOVER,0);
    if(!e) { e=err(vfs_delete(t,w->a)); if(e==-FS_ENOENT)e=0; }
    if(!e)e=err(vfs_flush_drive(t,drive));
    work_free(w); return e;
}
static void say(char reason[96], const char *text)
{
    size_t n = update_slen(text); if (n > 95) n = 95;
    __builtin_memcpy(reason, text, n); reason[n] = 0;
}
int update_stage(struct vfs_table *t, unsigned drive, const struct update_source *pkg, const char *current_identity,
                 bool armed, char reason[96])
{
    say(reason, "");
    update_progress(CIUKI_UPDATE_PHASE_VERIFY,0,1);
    if (armed) { say(reason, "an update is waiting for confirmation: ciuki-update confirm or rollback first"); return -FS_EBUSY; }
    if (!pkg || !pkg->read || pkg->bytes < UPDATE_HEADER_BYTES) { say(reason, "not a CiukiOS update package"); return -FS_EINVAL; }
    struct work *w = work_new(t, drive);
    if (!w) return -FS_ENOMEM;
    bool staging_started = false;
    uint8_t head[UPDATE_HEADER_BYTES] = {0};
    int e = pkg->read(pkg->ctx, 0, head, sizeof(head));
    uint32_t m = fs_rd32(head + 4), s = fs_rd32(head + 8), p = fs_rd32(head + 12);
    if (!e && (__builtin_memcmp(head, UPDATE_MAGIC, 4) || !m || m > UPDATE_MANIFEST_MAX || !s || s > UPDATE_SIGNATURE_MAX ||
               (uint64_t)UPDATE_HEADER_BYTES + m + s + p != pkg->bytes)) { say(reason, "not a CiukiOS update package"); e = -FS_EINVAL; }
    if (!e) { w->manifest = fs_contig_alloc(m); w->manifest_bytes = m; if (!w->manifest) e = -FS_ENOMEM; }
    if (!e) e = pkg->read(pkg->ctx, UPDATE_HEADER_BYTES, w->manifest, m);
    if (!e) { e = pkg->read(pkg->ctx, UPDATE_HEADER_BYTES + m, w->signature, s); w->signature_bytes = s; }
    if (!e) { e = update_verify_signature((const uint8_t *)w->manifest, m, w->signature, s); if (e) say(reason, "the package signature is not the CiukiOS update key's"); }
    if (!e) {
        e = update_manifest_parse(w->manifest, m, &w->header);
        if (e) say(reason, e == -FS_EACCES ? "the manifest names a file updates may not touch" :
                   w->header.cup > UPDATE_CUP_MAX ? "the package needs a newer update agent (this one reads " UPDATE_CAPABILITIES ")" :
                   "malformed manifest");
    }
    if(!e && update_metadata_observer) update_metadata_observer(&w->header);
    if (!e && update_payload_total(w->manifest, m, &w->header) != p) { say(reason, "payload size does not match the manifest"); e = -FS_EINVAL; }
    if(!e) {
        struct update_status previous;
        e=update_status(t,drive,&previous);
        if(!e && (previous.pending || previous.recovering))e=-FS_EBUSY;
        if(e)say(reason,"an update is already pending; finish or cancel it first");
    }
    if (!e && (!current_identity || !update_same_fold(w->header.base_identity, current_identity))) {
        say(reason, "the package was built for another installed version (base identity)"); e = -FS_ESTALE_LOCAL;
    }
    size_t n = 0; char text[80];
    if (!e && !update_same(w->header.base_image, "unknown") && !read_text(w, UPDATE_BASE, text, sizeof(text), &n) && n >= 64 &&
        update_hex_text(text, 64) && !update_same_fold(w->header.base_image, text)) {
        text[64] = 0;
        say(reason, "the package was built for another base image"); e = -FS_ESTALE_LOCAL;
    }
    /* fx-delta-update: a patch applies only to the exact file it was built
     * against (size and SHA-256 from the signed manifest). */
    for (unsigned i = 0; !e && i < w->header.files; i++) {
        e = update_manifest_entry(w->manifest, m, &w->header, i, &w->entry);
        if (e || w->entry.action != UPDATE_PATCH) continue;
        e = join(w->a, drive, w->entry.path, 0);
        if (!e && !file_matches(w, w->a, w->entry.base_size, w->entry.base_sha256)) {
            say(reason, "a file to patch differs from the version the package was built for"); e = -FS_ESTALE_LOCAL;
        }
    }
    /* fx-delta-update: the real bytes (plan_space): the staged files (whole
     * files, deltas), then the apply's peak less an older set it purges,
     * and 4 MiB; formerly twice the payload, which a patch no longer measures. */
    uint64_t free_bytes = 0; uint32_t cluster = 0;
    if (!e && !vfs_free_space(w->t, drive, &free_bytes, &cluster)) {
        struct space_plan plan;
        e = plan_space(w, false, cluster, &plan);
        if (!e) {
            plan.credit = rollback_set_bytes(t, drive, cluster);
            uint64_t need = plan.staged + room_needed(&plan) + 4u * 1024u * 1024u;
            if (free_bytes < need) { say(reason, "not enough free space on the system volume for the staged files and the rollback set"); e = -FS_ENOSPC; }
            space_record("stage", free_bytes, vfs_free_space_known(w->t, drive), plan.staged, plan.peak, plan.credit, need, e);
        }
    }
    if (!e) {
        staging_started = true;
        e = update_cancel(t, drive); /* leftovers of an earlier staging */
    }
    if (!e) e = join(w->a, drive, UPDATE_STAGE_DIR, 0);
    if (!e) {
        e = make_parents(w, w->a);                           /* C:/System/Update */
        if (!e) { int d = vfs_mkdir(w->t, w->a, 0); if (d && d != -FS_EEXIST) e = err(d); }
        if (e) say(reason, "cannot create the staging folder");
    }
    for (unsigned i = 0; !e && i < w->header.files; i++) {
        update_progress(CIUKI_UPDATE_PHASE_VERIFY,i,w->header.files);
        e = update_manifest_entry(w->manifest, m, &w->header, i, &w->entry);
        if (e || w->entry.action == UPDATE_REMOVE) continue;
        bool patch = w->entry.action == UPDATE_PATCH;
        if (!e) e = stage_path(w, w->a, i);
        if (!e) e = write_from(w, w->a, read_package_at, (void *)pkg, UPDATE_HEADER_BYTES + m + s + w->entry.payload_offset,
                               update_entry_payload(&w->entry), patch ? w->entry.delta_sha256 : w->entry.sha256);
        if (e == -FS_EILSEQ) { say(reason, "a file's bytes do not match the signed manifest"); continue; }
        if (e) { say(reason, "cannot write the staged files"); continue; }
        /* fx-delta-update: the staged delta, run over the installed base with
         * its output hashed, must give the signed target before PENDING arms
         * the apply (the apply runs it again over the rollback copy). */
        if (patch) {
            e = join(w->c, drive, w->entry.path, 0);
            if (!e) e = run_delta(w, 0, w->c, w->a, w->entry.size, w->entry.sha256);
            if (e == -FS_EILSEQ) say(reason, "a patch does not produce the file the signed manifest names");
            else if (e) say(reason, "cannot verify a staged patch");
        }
    }
    if (!e) {
        /* MANIFEST.CUP: header + manifest + signature, exactly as the package. */
        e = join(w->a, drive, UPDATE_MANIFEST, 0);
        int fd = e ? e : vfs_open(w->t, w->a, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0);
        if (!e && fd < 0) e = err(fd);
        if (fd >= 0) {
            size_t done = 0;
            fs_wr32(head + 12, 0); /* the staged copy carries no payload */
            e = err(vfs_write(w->t, fd, head, sizeof(head), &done));
            if (!e) e = err(vfs_write(w->t, fd, w->manifest, m, &done));
            if (!e) e = err(vfs_write(w->t, fd, w->signature, s, &done));
            if (!e) e = err(vfs_commit(w->t, fd));
            int c = err(vfs_close(w->t, fd));
            if (!e) e = c;
        }
        if (e) say(reason, "cannot write the staged manifest");
    }
    if (!e) { e = write_text(w, UPDATE_PENDING, "staged\n", 7); if (e) say(reason, "cannot arm the pending update"); }
    if (!e) e=err(vfs_flush_drive(w->t, drive));
    if (e) {
        if (staging_started) (void)update_cancel(t, drive);
    } else say(reason, "staged; the update is applied at the next start");
    work_free(w);
    return e;
}
static void holder_add(char names[256],const char *name)
{
    size_t n=update_slen(names),k=update_slen(name);
    if(!k || n+k+3>=256)return;
    /* Bounded list, duplicates are harmless but avoid the common repeated owner. */
    for(size_t i=0;i<n;i++) if(!__builtin_strncmp(names+i,name,k) &&
       (i==0 || names[i-1]==' ') && (!names[i+k] || names[i+k]==';'))return;
    if(n) { names[n++]=';'; names[n++]=' '; }
    __builtin_memcpy(names+n,name,k+1);
}
int update_live_apply(struct vfs_table *t,unsigned drive,struct update_result *out,char names[256])
{
    __builtin_memset(out,0,sizeof(*out)); names[0]=0;
    struct work *w=work_new(t,drive); if(!w)return -FS_ENOMEM;
    int e=load_manifest(w,UPDATE_MANIFEST);
    if(!e && w->header.restart)e=-FS_EBUSY;
    bool fenced=false;
    if(!e) { e=vfs_update_begin(); fenced=!e; }
    if(!e) {
        e=vfs_update_barrier(t,drive);
        if(e) { vfs_update_end();fenced=false; }
    }
    for(unsigned i=0;fenced && i<w->header.files;i++) {
        struct update_entry entry;
        int r=update_manifest_entry(w->manifest,w->manifest_bytes,&w->header,i,&entry);
        char name[32]={0};
        char programs[256]={0};
        if(!r && proc_update_holders)r=proc_update_holders(entry.path,programs);
        if(r==-FS_EBUSY) { holder_add(names,programs); e=r; }
        else if(r) { e=r; break; }
        r=join(w->a,drive,entry.path,0);
        if(!r)r=vfs_update_in_use(t,w->a,name);
        if(r==-FS_EBUSY) { holder_add(names,name); e=r; }
        else if(r) { e=r; break; }
    }
    work_free(w);
    if(!e)e=update_boot_apply(t,drive,out);
    if(fenced)vfs_update_end();
    return e;
}
int update_boot_apply(struct vfs_table *t, unsigned drive, struct update_result *out)
{
    __builtin_memset(out, 0, sizeof(*out));
    struct work *w = work_new(t, drive);
    if (!w) return -FS_ENOMEM;
    int e = join(w->a, drive, UPDATE_PENDING, 0);
    bool pending=!e && exists(w,w->a,0);
    if (!e && !pending) e = -FS_ENOENT;
    if (!e) e = load_manifest(w, UPDATE_MANIFEST);
    if (e) {
        /* If publication already began, an unreadable manifest must not
         * discard the recovery evidence over a partly installed set. */
        bool recovering=pending && !join(w->a,drive,UPDATE_RECOVER,0) && exists(w,w->a,0);
        work_free(w);
        if(recovering) {
            struct update_result back;
            out->rolled_back=update_boot_rollback(t,drive,&back)==0;
        } else if(e!=-FS_ENOENT) (void)update_cancel(t,drive);
        return e;
    }
    update_progress(CIUKI_UPDATE_PHASE_COPY,0,w->header.files);
    out->files = w->header.files;
    __builtin_memcpy(out->target, w->header.target_identity, UPDATE_HEX);
    __builtin_memcpy(out->version, w->header.version, sizeof(out->version));
    /* The rollback set: a previous (confirmed) set makes room; the same
     * manifest means an interrupted run of this very update. */
    e = join(w->a, drive, UPDATE_ROLLBACK_MANIFEST, 0);
    bool same_set = false;
    if (!e && exists(w, w->a, 0)) {
        uint8_t have[32], want[32]; uint32_t n;
        /* The rollback manifest is MANIFEST.CUP's exact copy: compare files. */
        e = join(w->b, drive, UPDATE_MANIFEST, 0);
        if (!e) e = hash_file(w, w->b, want, &n);
        int r = e ? 0 : hash_file(w, w->a, have, &n);
        /* fx-delta-update: different bytes (an older set, or a torn copy of
         * this manifest) mean another set; a read error is evidence of
         * neither: purging could drop the copies a resumed in-place rewrite
         * rebuilds from, and restoring could undo a confirmed version, so
         * this start changes nothing and PENDING stays for the next one. */
        if (!e && !r) same_set = !__builtin_memcmp(have, want, 32);
        else if (!e) e = r;
        if (e) { TRACE("apply: rollback manifest unreadable error=%d\n", e); work_free(w); return e; }
    }
    /* H2: the room the apply still needs (plan_space: the rollback copies not
     * made yet, every publication's temp or in-place growth, in order, less
     * an older set this apply purges first), with a 1 MiB margin. Checked
     * before anything is touched. */
    if (!e) {
        uint64_t free_bytes = 0; uint32_t cluster = 0; struct space_plan plan = { 0, 0, 0 };
        if (!vfs_free_space(w->t, drive, &free_bytes, &cluster)) {
            e = plan_space(w, same_set, cluster, &plan);
            if (!e && !same_set) plan.credit = rollback_set_bytes(t, drive, cluster);
            if (!e && free_bytes < room_needed(&plan) + update_apply_margin_bytes) e = -FS_ENOSPC;
            space_record("apply", free_bytes, vfs_free_space_known(w->t, drive), plan.staged, plan.peak, plan.credit,
                         room_needed(&plan) + update_apply_margin_bytes, e);
        }
        /* nothing changed yet: cancel. A resumed run (same_set) has already
         * changed files: its failure takes the H2 path below and restores the set. */
        if (e && !same_set) { (void)update_cancel(t, drive); work_free(w); return e; }
    }
    if (!e && !same_set) {
        e = join(w->a, drive, UPDATE_ROLLBACK_DIR, 0);
        if (!e) e = purge_tree(w, w->a, "MANIFEST.CUP");
        if (!e) e = join(w->a, drive, UPDATE_MANIFEST, 0);
        if (!e) e = join(w->b, drive, UPDATE_ROLLBACK_MANIFEST, 0);
        if (!e) e = copy_file(w, w->a, w->b);
    }
    if(!e)e=write_text(w,UPDATE_RECOVER,"apply\n",6);
    for (unsigned i = 0; !e && i < w->header.files; i++) {
        update_progress(CIUKI_UPDATE_PHASE_COPY,i,w->header.files);
        e = update_manifest_entry(w->manifest, w->manifest_bytes, &w->header, i, &w->entry);
        if (e) break;
        e = join(w->a, drive, w->entry.path, 0);                       /* target */
        if (!e) e = join(w->c, drive, UPDATE_ROLLBACK_DIR, w->entry.path);  /* rollback copy */
        if (e) break;
        struct fat_entry cur; bool present = exists(w, w->a, &cur) && !(cur.attr & FAT_ATTR_DIR);
        size_t n = update_slen(w->c);
        if (n + 8 > FS_PATH_BYTES) { e = -FS_ENAMETOOLONG; break; }
        char temp[FS_PATH_BYTES]; __builtin_memcpy(temp, w->c, n); __builtin_memcpy(temp + n, UPDATE_TEMP_SUFFIX, 5);
        char absent[FS_PATH_BYTES]; __builtin_memcpy(absent, w->c, n); __builtin_memcpy(absent + n, UPDATE_ABSENT_SUFFIX, 8);
        /* M2: whatever the action says, an existing target is backed up and an
         * absent one is recorded, so the rollback restores exactly what was. */
        if (!exists(w, w->c, 0) && !exists(w, absent, 0)) {
            if (present) {
                /* the copy goes to <rb>.cup, then rename: a torn copy is redone */
                (void)vfs_delete(w->t, temp);
                e = copy_file(w, w->a, temp);
                if (!e) e = err(vfs_rename(w->t, temp, w->c));
                if (e == -FS_ENOSPC) {               /* same torn-rename case as install_file */
                    (void)vfs_delete(w->t, temp);
                    e = copy_file(w, w->a, temp);
                    if (!e) e = err(vfs_rename(w->t, temp, w->c));
                }
            } else {
                e = make_parents(w, absent);
                int fd = e ? e : vfs_open(w->t, absent, VFS_WRITE | VFS_CREATE, VFS_DENY_ALL, 0);
                if (!e && fd < 0) e = err(fd);
                if (fd >= 0) { e = err(vfs_commit(w->t, fd)); int c = err(vfs_close(w->t, fd)); if (!e) e = c; }
            }
            if (e) { TRACE("rollback record %s -> %s error=%d\n", w->a, w->c, e); break; }
        }
        /* Includes a record accepted by a previous interrupted attempt.
         * The rollback name and bytes must survive before the original changes. */
        e=err(vfs_flush_drive(w->t,drive)); if (e) break;
        if (w->entry.action == UPDATE_REMOVE) {
            int d = vfs_delete(w->t, w->a);
            if (d && d != -FS_ENOENT) { e = err(d); break; }
            out->applied++;
            continue;
        }
        if (present && file_matches(w, w->a, w->entry.size, w->entry.sha256)) { out->skipped++; continue; }
        e = stage_path(w, w->s, i);
        /* fx-delta-update: a patch rebuilds the target from its rollback copy
         * (the base, checked at staging) and the staged delta. */
        bool patch = w->entry.action == UPDATE_PATCH;
        if (!e) e = install_file(w, w->a, patch ? w->c : w->s, patch ? w->s : 0, w->entry.sha256, w->entry.size,
                                 update_in_place(w->entry.path, w->entry.size));
        if (!e) {
            out->applied++;
            if (update_same_fold(w->entry.path, "/System/VMM.ELF") || update_same_fold(w->entry.path, "/CiukiOS/System/VMM.ELF")) out->kernel_changed = true;
        }
    }
    if (!e) {
        update_progress(CIUKI_UPDATE_PHASE_FINALIZE,0,1);
        char text[200]; size_t n = 0;
        static const char k1[] = "identity=", k2[] = "\nversion=", k3[] = "\n";
        __builtin_memcpy(text + n, k1, sizeof(k1) - 1); n += sizeof(k1) - 1;
        __builtin_memcpy(text + n, w->header.target_identity, update_slen(w->header.target_identity)); n += update_slen(w->header.target_identity);
        __builtin_memcpy(text + n, k2, sizeof(k2) - 1); n += sizeof(k2) - 1;
        __builtin_memcpy(text + n, w->header.version, update_slen(w->header.version)); n += update_slen(w->header.version);
        __builtin_memcpy(text + n, k3, sizeof(k3) - 1); n += sizeof(k3) - 1;
        e = write_text(w, UPDATE_APPLIED, text, n);
    }
    if (!e && !update_same(w->header.base_image, "unknown")) {
        size_t n = 0; char text[80];
        if (read_text(w, UPDATE_BASE, text, sizeof(text), &n) || n < 64) {
            char line[66]; __builtin_memcpy(line, w->header.base_image, 64); line[64] = '\n'; line[65] = 0;
            e = write_text(w, UPDATE_BASE, line, 65);
        }
    }
    if (!e) e = update_cancel(t, drive); /* PENDING first, then the staged bytes */
    if(!e)e=update_recovery_finish(t,drive);
    work_free(w);
    if (e) {
        /* H2: a failure once the set exists (I/O, a torn staged file, no
         * room) never leaves a mixed system: the set goes back and the
         * package is cancelled; the caller reports applied=failed. A second
         * failure inside the restore is reported as it is (rolled_back 0). */
        struct update_result back;
        int r = update_boot_rollback(t, drive, &back);
        TRACE("apply failed error=%d: rollback result=%d restored=%u\n", e, r, back.applied);
        out->rolled_back = r == 0;
        if (r == -FS_ENOENT) (void)update_cancel(t, drive);
    }
    return e;
}
int update_boot_rollback(struct vfs_table *t, unsigned drive, struct update_result *out)
{
    __builtin_memset(out, 0, sizeof(*out));
    struct work *w = work_new(t, drive);
    if (!w) return -FS_ENOMEM;
    int e = load_manifest(w, UPDATE_ROLLBACK_MANIFEST);
    if (e) {
        /* No manifest, no set: a folder an interrupted purge left behind goes. */
        if (e == -FS_ENOENT && !join(w->a, drive, UPDATE_ROLLBACK_DIR, 0)) {
            (void)purge_tree(w, w->a, 0); (void)update_recovery_finish(t,drive);
        }
        work_free(w);
        return e;
    }
    out->files = w->header.files;
    __builtin_memcpy(out->version, w->header.version, sizeof(out->version));
    /* A pending package of a version being rolled back never applies. */
    e=write_text(w,UPDATE_RECOVER,"rollback\n",9);
    if(!e)e = update_cancel(t, drive);
    for (unsigned i = w->header.files; !e && i-- > 0;) {
        e = update_manifest_entry(w->manifest, w->manifest_bytes, &w->header, i, &w->entry);
        if (e) break;
        e = join(w->a, drive, w->entry.path, 0);
        if (!e) e = join(w->c, drive, UPDATE_ROLLBACK_DIR, w->entry.path);
        if (e) break;
        struct fat_entry rb;
        size_t n = update_slen(w->c);
        if (n + 8 > FS_PATH_BYTES) { e = -FS_ENAMETOOLONG; break; }
        char absent[FS_PATH_BYTES]; __builtin_memcpy(absent, w->c, n); __builtin_memcpy(absent + n, UPDATE_ABSENT_SUFFIX, 8);
        if (exists(w, w->c, &rb) && !(rb.attr & FAT_ATTR_DIR)) {
            uint8_t d[32]; uint32_t size;
            if (!hash_file(w, w->c, d, &size) && file_matches(w, w->a, size, d)) { out->skipped++; continue; }
            e = install_file(w, w->a, w->c, 0, 0, rb.size, update_in_place(w->entry.path, rb.size));
            if (!e) { out->applied++; if (update_same_fold(w->entry.path, "/System/VMM.ELF") || update_same_fold(w->entry.path, "/CiukiOS/System/VMM.ELF")) out->kernel_changed = true; }
        } else if (exists(w, absent, 0)) {   /* M2: the target did not exist before the update */
            int d = vfs_delete(w->t, w->a);
            if (d && d != -FS_ENOENT) e = err(d); else out->applied++;
        } else out->skipped++; /* never backed up: the apply had not reached it */
    }
    if (!e) {
        out->target[0] = 0;
        (void)update_identity(t, drive, out->target);
        e=err(vfs_flush_drive(w->t,drive)); /* restored targets precede rollback-set reclamation */
        if (!e) e = join(w->a, drive, UPDATE_ROLLBACK_DIR, 0);
        if (!e) e = purge_tree(w, w->a, "MANIFEST.CUP");
        if (!e) {
            static const char text[] = "rolled_back=1\n";
            e = write_text(w, UPDATE_APPLIED, text, sizeof(text) - 1);
        }
        if (!e) e=update_recovery_finish(t,drive);
        if (!e) e=err(vfs_flush_drive(w->t, drive));
    }
    work_free(w);
    return e;
}

/* fx-safedisc round 7: a user file Windows 98 always has, created from its
 * read-only default when absent (C:\WINDOWS\WIN.INI from
 * C:\System\Win32\WIN.INI; the Resource Kit, chapter 31: "the System.ini,
 * Win.ini, and Winfile.ini files still appear in the \Windows directory").
 * Packages carry SFC paths only and never the user's own copy, so a system
 * updated from a version without it would have none. Never replaces an
 * existing file: the copy is written beside it (<path>.NEW, a torn earlier
 * one deleted), committed, then renamed into place. 0: created; 1: present,
 * or no default (a directory or absent); < 0: an error, the file absent. */
#define SEED_MAX 65536u                  /* a profile file's limit (Win32 profile API) */
struct seed_work { char to[FS_PATH_BYTES], from[FS_PATH_BYTES], temp[FS_PATH_BYTES]; uint8_t buffer[2048]; };
static int seed_copy(struct vfs_table *t, struct seed_work *s, uint32_t size)
{
    int in = vfs_open(t, s->from, VFS_READ, VFS_DENY_WRITE, 0);
    if (in < 0) return err(in);
    int out = vfs_open(t, s->temp, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0), e = out < 0 ? err(out) : 0;
    for (uint32_t at = 0; !e && at < size;) {
        size_t want = size - at < sizeof(s->buffer) ? size - at : sizeof(s->buffer), got = 0, done = 0;
        e = err(vfs_read(t, in, s->buffer, want, &got));
        if (!e && got != want) e = -FS_EIO;
        if (!e) e = err(vfs_write(t, out, s->buffer, got, &done));
        if (!e && done != got) e = -FS_EIO;
        at += (uint32_t)want;
    }
    if (!e) e = err(vfs_commit(t, out));
    if (out >= 0) { int c = err(vfs_close(t, out)); if (!e) e = c; }
    (void)vfs_close(t, in);
    return e;
}
int update_seed_absent(struct vfs_table *t, unsigned drive, const char *path, const char *source)
{
    struct seed_work *s = fs_contig_alloc(sizeof(*s));
    if (!s) return -FS_ENOMEM;
    struct fat_entry entry;
    int e = join(s->to, drive, path, 0);
    if (!e) e = join(s->from, drive, source, 0);
    if (!e) e = join(s->temp, drive, path, ".NEW");
    if (!e && !vfs_stat(t, s->to, &entry)) e = 1;
    else if (!e && (vfs_stat(t, s->from, &entry) || (entry.attr & FAT_ATTR_DIR))) e = 1;
    else if (!e && entry.size > SEED_MAX) e = -FS_EFBIG;
    if (!e) {
        (void)vfs_delete(t, s->temp);
        e = seed_copy(t, s, entry.size);
        if (!e) e = err(vfs_rename(t, s->temp, s->to));
        if (e) (void)vfs_delete(t, s->temp);
        if (e == -FS_EEXIST) e = 1;      /* created meanwhile: kept */
    }
    fs_contig_free(s, sizeof(*s));
    return e;
}
