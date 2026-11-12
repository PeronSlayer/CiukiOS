/* fx-bc-st2: ST-14 production bindings below the private coordinator
 * (docs/design/backup-recovery-contract.md, docs/validation/fx-bc-st2.md).
 *
 * 1. The persistent recovery-set manifest: explicit little-endian, sealed
 *    with SHA-256, never a dump of struct sr_manifest.
 * 2. The recovery-set file (a Microsoft Backup-class "back up to a file"
 *    destination: hard disk, removable media or a network share): manifest
 *    followed by the four immutable streams. The reader is an sr_source that
 *    revalidates the open file's identity and size before every read.
 * 3. The Setup offline recovery binding: the exclusive destination lease,
 *    unpublished staging, the durable commit intent, idempotent participant
 *    application with per-part completion markers, the boot/volume marker
 *    written last, and reconstruction after a restart from the journal.
 *    While the lease file exists the volume is closed to ordinary logon.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "recovery_set.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }
static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t get64(const uint8_t *p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }
static int same(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b; uint8_t d = 0;
    for (size_t i = 0; i < n; i++) d |= x[i] ^ y[i];
    return !d;
}

int sr_manifest_encode(const struct sr_manifest *m, uint8_t out[SR_MANIFEST_BYTES])
{
    if (!m || !out || !sr_manifest_valid(m)) return -EINVAL;
    memset(out, 0, SR_MANIFEST_BYTES);
    memcpy(out, "CIUKIRSM", 8); put32(out + 8, 1); put32(out + 12, SR_MANIFEST_BYTES);
    put64(out + 16, m->identity.transaction); put64(out + 24, m->identity.source_volume);
    put64(out + 32, m->identity.account_generation); put64(out + 40, m->identity.owner_generation);
    for (unsigned i = 0; i < 3; i++) put32(out + 48 + 4 * i, m->identity.sid[i]);
    put32(out + 60, SR_PARTS);
    for (unsigned i = 0; i < SR_PARTS; i++) {
        uint8_t *s = out + 64 + 48 * i;
        put64(s, m->stream[i].bytes); put64(s + 8, m->stream[i].generation); memcpy(s + 16, m->stream[i].digest, 32);
    }
    sha256(out, 256, out + 256);
    return 0;
}
int sr_manifest_decode(struct sr_manifest *m, const uint8_t in[SR_MANIFEST_BYTES])
{
    if (!m || !in) return -EINVAL;
    uint8_t sum[32]; sha256(in, 256, sum);
    if (memcmp(in, "CIUKIRSM", 8) || get32(in + 8) != 1 || get32(in + 12) != SR_MANIFEST_BYTES ||
        get32(in + 60) != SR_PARTS || !same(sum, in + 256, 32)) return -EILSEQ;
    struct sr_manifest d; memset(&d, 0, sizeof(d));
    d.identity.transaction = get64(in + 16); d.identity.source_volume = get64(in + 24);
    d.identity.account_generation = get64(in + 32); d.identity.owner_generation = get64(in + 40);
    for (unsigned i = 0; i < 3; i++) d.identity.sid[i] = get32(in + 48 + 4 * i);
    for (unsigned i = 0; i < SR_PARTS; i++) {
        const uint8_t *s = in + 64 + 48 * i;
        d.stream[i].bytes = get64(s); d.stream[i].generation = get64(s + 8); memcpy(d.stream[i].digest, s + 16, 32);
    }
    if (!sr_manifest_valid(&d)) return -EILSEQ;
    *m = d;
    return 0;
}
int sr_manifest_digest(const struct sr_manifest *m, uint8_t digest[32])
{
    uint8_t b[SR_MANIFEST_BYTES];
    int e = sr_manifest_encode(m, b);
    if (!e) sha256(b, sizeof(b), digest);
    return e;
}

/* ---- file helpers ------------------------------------------------------ */
#define LEASE "/System/Recovery/LEASE"
#define DONE_MARKER "/System/Recovery/RESTORED"
static int join(char *out, size_t cap, const char *root, const char *path)
{
    int n = snprintf(out, cap, "%s%s", root ? root : "", path);
    return n < 0 || (size_t)n >= cap ? -ENAMETOOLONG : 0;
}
static int write_all(int fd, const void *p, size_t n, uint64_t at)
{
    const uint8_t *b = p;
    while (n) {
        ssize_t k = pwrite(fd, b, n, (off_t)at);
        if (k < 0) { if (errno == EINTR) continue; return -errno; }
        if (!k) return -EIO;
        b += k; n -= (size_t)k; at += (uint64_t)k;
    }
    return 0;
}
static int read_all(int fd, void *p, size_t n, uint64_t at)
{
    uint8_t *b = p;
    while (n) {
        ssize_t k = pread(fd, b, n, (off_t)at);
        if (k < 0) { if (errno == EINTR) continue; return -errno; }
        if (!k) return -EIO;
        b += k; n -= (size_t)k; at += (uint64_t)k;
    }
    return 0;
}
static int sync_dir(const char *path)
{
    char dir[SR_PATH]; snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash) return 0;
    if (slash == dir) slash[1] = 0; else *slash = 0;
    int fd = open(dir, O_RDONLY);
    if (fd < 0) return errno == EISDIR || errno == EACCES ? 0 : -errno;
    int e = fsync(fd) && errno != EINVAL && errno != EBADF ? -errno : 0;
    close(fd);
    return e;
}
static int small_file(const char *path, void *p, size_t cap, size_t *n);
/* Whole small file through temp + fsync + rename + directory fsync.
 * fx-sfix-r7 (review P0): CiukiOS rename never replaces an existing file
 * (FAT has no atomic replace; apps/accounts/storage_posix.c and the kernel's
 * namespace refuse an existing target), so a second RESTORED or PENDING, or
 * the same one again after a restart, failed with EEXIST, the lease stayed
 * and logon was closed for good. A file that already holds these bytes is
 * kept (a retried step); any other is removed before the rename. A cut
 * between the two leaves no file, which every caller treats as "not yet
 * written": the lease or PENDING that names the step is still there. */
static int durable_file(const char *path, const void *p, size_t n)
{
    char temp[SR_PATH];
    if (snprintf(temp, sizeof(temp), "%s.new", path) >= (int)sizeof(temp)) return -ENAMETOOLONG;
    uint8_t found[SR_INTENT_BYTES + 1]; size_t got = 0;
    if (n <= SR_INTENT_BYTES && !small_file(path, found, sizeof(found), &got) && got == n && same(found, p, n))
        return sync_dir(path);
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -errno;
    int e = write_all(fd, p, n, 0);
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    if (!e && unlink(path) && errno != ENOENT) e = -errno;
    if (!e && rename(temp, path)) e = -errno;
    if (e) unlink(temp);
    if (!e) e = sync_dir(path);
    return e;
}
static int small_file(const char *path, void *p, size_t cap, size_t *n)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -errno;
    struct stat st; int e = fstat(fd, &st) ? -errno : 0;
    if (!e && (st.st_size < 0 || (uint64_t)st.st_size > cap)) e = -EILSEQ;
    if (!e) { *n = (size_t)st.st_size; e = read_all(fd, p, *n, 0); }
    close(fd);
    return e;
}
static int staged_digest(const char *path, uint64_t bytes, uint8_t digest[32]);
static int remove_file(const char *path)
{ return unlink(path) && errno != ENOENT ? -errno : 0; }

/* ---- recovery-set file ------------------------------------------------- */
int sr_set_write(const char *path, const struct sr_manifest *m, const struct sr_source *s)
{
    if (!path || !*path || strlen(path) + 8 >= SR_PATH || !s || !s->validate || !s->read) return -EINVAL;
    uint8_t head[SR_MANIFEST_BYTES];
    int e = sr_manifest_encode(m, head);
    if (e) return e;
    char temp[SR_PATH], old[SR_PATH]; snprintf(temp, sizeof(temp), "%s.crs~", path); snprintf(old, sizeof(old), "%s.old", path);
    /* fx-sfix-r7 (review P1): finish a switch a cut interrupted (the previous
     * set was moved aside, the new one not yet in place), and drop the temp
     * file a cut left behind: before, O_EXCL on it refused every later set. */
    struct stat st;
    if (stat(path, &st) && errno == ENOENT && !stat(old, &st) && rename(old, path)) return -errno;
    if (unlink(temp) && errno != ENOENT) return -errno;
    int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return -errno;
    uint8_t *buffer = malloc(SR_CHUNK);
    e = buffer ? write_all(fd, head, sizeof(head), 0) : -ENOMEM;
    uint64_t at = sizeof(head);
    for (unsigned part = 0; !e && part < SR_PARTS; part++) {
        struct sha256_ctx h; sha256_init(&h);
        for (uint64_t done = 0; !e && done < m->stream[part].bytes;) {
            uint64_t left = m->stream[part].bytes - done;
            unsigned n = left < SR_CHUNK ? (unsigned)left : SR_CHUNK;
            e = s->validate(s->ctx, &m->identity);
            if (!e) e = s->read(s->ctx, part, done, buffer, n);
            if (!e) { sha256_update(&h, buffer, n); e = write_all(fd, buffer, n, at); }
            done += n; at += n;
        }
        uint8_t digest[32]; sha256_final(&h, digest);
        if (!e && !same(digest, m->stream[part].digest, 32)) e = -EILSEQ;   /* changed source */
    }
    if (buffer) { memset(buffer, 0, SR_CHUNK); free(buffer); }
    if (!e && fsync(fd)) e = -errno;
    if (close(fd) && !e) e = -errno;
    /* CiukiOS rename never replaces: the previous set moves aside, the new
     * one takes its name, then the previous one goes. A previous set
     * survives every failure, and a cut between the two renames leaves it
     * at <path>.old, which sr_set_open reads and the next write puts back. */
    if (!e && unlink(old) && errno != ENOENT) e = -errno;
    if (!e && !stat(path, &st) && rename(path, old)) e = -errno;
    if (!e && rename(temp, path)) { e = -errno; if (!stat(old, &st)) rename(old, path); }
    if (e) unlink(temp);
    if (!e) e = sync_dir(path);
    if (!e) unlink(old);
    return e;
}
static int set_valid(void *ctx, const struct sr_identity *id)
{
    struct sr_set_file *f = ctx;
    const struct sr_identity *m = &f->manifest.identity;
    if (f->fd < 0 || id->transaction != m->transaction || id->source_volume != m->source_volume ||
        id->account_generation != m->account_generation || id->owner_generation != m->owner_generation ||
        memcmp(id->sid, m->sid, sizeof(m->sid))) return -EAGAIN;
    struct stat st;
    if (fstat(f->fd, &st)) return -errno;
    /* Removable media replaced or the file rewritten under the reader. */
    if ((uint64_t)st.st_size != f->size || st.st_ino != f->inode || st.st_dev != f->device) return -EAGAIN;
    return 0;
}
static int set_read(void *ctx, unsigned part, uint64_t at, void *out, unsigned n)
{
    struct sr_set_file *f = ctx;
    if (part >= SR_PARTS || !out || !n || at > f->manifest.stream[part].bytes ||
        n > f->manifest.stream[part].bytes - at) return -EINVAL;
    uint64_t base = SR_MANIFEST_BYTES;
    for (unsigned i = 0; i < part; i++) base += f->manifest.stream[i].bytes;
    return read_all(f->fd, out, n, base + at);
}
int sr_set_open(struct sr_set_file *f, const char *path, struct sr_source *out)
{
    if (!f || !path || !out) return -EINVAL;
    memset(f, 0, sizeof(*f)); f->fd = -1;
    int fd = open(path, O_RDONLY);
    if (fd < 0 && errno == ENOENT) {
        /* A cut during sr_set_write's switch: the previous set is intact
         * under <path>.old (fx-sfix-r7). */
        char old[SR_PATH];
        if (snprintf(old, sizeof(old), "%s.old", path) >= (int)sizeof(old)) return -ENAMETOOLONG;
        fd = open(old, O_RDONLY);
        if (fd < 0) { errno = ENOENT; }
    }
    if (fd < 0) return -errno;
    uint8_t head[SR_MANIFEST_BYTES]; struct stat st;
    int e = fstat(fd, &st) ? -errno : 0;
    if (!e) e = read_all(fd, head, sizeof(head), 0);
    if (e == -EIO) e = -EILSEQ;
    if (!e) e = sr_manifest_decode(&f->manifest, head);
    uint64_t total = SR_MANIFEST_BYTES;
    for (unsigned i = 0; !e && i < SR_PARTS; i++) total += f->manifest.stream[i].bytes;
    if (!e && (uint64_t)st.st_size != total) e = -EILSEQ;   /* truncated or trailing bytes */
    if (e) { close(fd); memset(f, 0, sizeof(*f)); f->fd = -1; return e; }
    f->fd = fd; f->size = total; f->inode = (uint64_t)st.st_ino; f->device = (uint64_t)st.st_dev;
    *out = (struct sr_source){f, set_valid, set_read};
    return 0;
}
void sr_set_close(struct sr_set_file *f)
{
    if (f && f->fd >= 0) close(f->fd);
    if (f) { memset(f, 0, sizeof(*f)); f->fd = -1; }
}

/* ---- Setup offline recovery binding ------------------------------------ */
static int fault(struct sr_setup *s, const char *step)
{ return s->platform.fault ? s->platform.fault(s->platform.ctx, step) : 0; }
static int path_of(struct sr_setup *s, char out[SR_PATH], const char *fmt, unsigned part)
{
    char rel[96];
    snprintf(rel, sizeof(rel), fmt, (unsigned long long)s->transaction, part);
    return join(out, SR_PATH, s->root, rel);
}
static void lease_record(const struct sr_setup *s, const uint8_t digest[32], uint8_t out[96])
{
    memset(out, 0, 96); memcpy(out, "CIUKIRLS", 8); put32(out + 8, 1); put32(out + 12, 96);
    put64(out + 16, s->transaction); put64(out + 24, s->confirmed_volume); memcpy(out + 32, digest, 32);
    sha256(out, 64, out + 64);
}
static int lease_read(const char *root, uint8_t record[96])
{
    char path[SR_PATH]; size_t n = 0;
    int e = join(path, sizeof(path), root, LEASE);
    if (!e) e = small_file(path, record, 96, &n);
    if (e) return e;
    uint8_t sum[32]; sha256(record, 64, sum);
    return n != 96 || memcmp(record, "CIUKIRLS", 8) || get32(record + 8) != 1 || get32(record + 12) != 96 ||
           !same(sum, record + 64, 32) ? -EILSEQ : 0;
}
int sr_logon_blocked(const char *root)
{
    uint8_t r[96];
    int e = lease_read(root, r);
    if (e != -ENOENT) return 1;         /* a damaged lease also keeps logon closed */
    char path[SR_PATH]; struct stat st;
    if (join(path, sizeof(path), root, SR_BOOT_PENDING)) return 1;
    return stat(path, &st) ? (errno == ENOENT ? 0 : 1) : 1;   /* the first start has not finished it */
}
/* ---- the part of System Recovery the first normal start finishes ------
 * Setup cannot reach the kernel OWNER of an installation it does not run, so
 * (as ScanReg restores the registry at the next start) it leaves the verified
 * ACCOUNT, OWNER and FILES streams in /System/Recovery and this sealed
 * marker; the account service imports them before any logon. */
int sr_boot_pending_write(const char *root, const struct sr_manifest *m)
{
    uint8_t b[32 + SR_MANIFEST_BYTES + 32]; char path[SR_PATH];
    memset(b, 0, sizeof(b)); memcpy(b, "CIUKIRBP", 8); put32(b + 8, 1); put32(b + 12, sizeof(b));
    int e = sr_manifest_encode(m, b + 32);
    if (!e) { put64(b + 16, m->identity.transaction); sha256(b, 32 + SR_MANIFEST_BYTES, b + 32 + SR_MANIFEST_BYTES); }
    if (!e) e = join(path, sizeof(path), root, SR_BOOT_PENDING);
    return e ? e : durable_file(path, b, sizeof(b));
}
int sr_boot_pending_read(const char *root, struct sr_manifest *m)
{
    uint8_t b[32 + SR_MANIFEST_BYTES + 33]; char path[SR_PATH]; size_t n = 0;
    int e = join(path, sizeof(path), root, SR_BOOT_PENDING);
    if (!e) e = small_file(path, b, sizeof(b), &n);
    if (e == -ENOENT) return 0;
    if (e) return e;
    uint8_t sum[32]; sha256(b, 32 + SR_MANIFEST_BYTES, sum);
    if (n != 32 + SR_MANIFEST_BYTES + 32 || memcmp(b, "CIUKIRBP", 8) || get32(b + 8) != 1 ||
        !same(sum, b + 32 + SR_MANIFEST_BYTES, 32)) return -EILSEQ;
    e = sr_manifest_decode(m, b + 32);
    if (!e && m->identity.transaction != get64(b + 16)) e = -EILSEQ;
    return e ? e : 1;
}
int sr_boot_pending_clear(const char *root)
{
    char path[SR_PATH];
    int e = join(path, sizeof(path), root, SR_BOOT_PENDING);
    if (!e) e = remove_file(path);
    if (!e) e = sync_dir(path);
    return e;
}
/* fx-sfix-r7 (review P0): what the first start leaves once PENDING is gone.
 * The streams carry the account verifiers and every profile, so they are
 * overwritten before they are unlinked; UIDMAP and the RESTORED boot marker
 * go too. Nothing is swept while a Setup lease exists: an interrupted
 * offline run still owns the streams it installed. */
static void wipe_file(const char *path)
{
    int fd = open(path, O_WRONLY);
    if (fd >= 0) {
        struct stat st; uint8_t zero[512]; memset(zero, 0, sizeof(zero));
        if (!fstat(fd, &st))
            for (uint64_t at = 0; at < (uint64_t)st.st_size; at += sizeof(zero)) {
                uint64_t left = (uint64_t)st.st_size - at;
                if (write_all(fd, zero, left < sizeof(zero) ? (size_t)left : sizeof(zero), at)) break;
            }
        (void)fsync(fd); close(fd);
    }
    (void)unlink(path);
}
int sr_boot_sweep(const char *root)
{
    if (!root) return -EINVAL;
    uint8_t record[96]; char path[SR_PATH];
    int e = lease_read(root, record);
    if (e != -ENOENT) return e ? e : -EBUSY;
    if (join(path, sizeof(path), root, SR_BOOT_PENDING)) return -ENAMETOOLONG;
    struct stat st;
    if (!stat(path, &st)) return -EBUSY;                 /* the import has not finished */
    static const char *const names[] = {"/System/Recovery/" SR_ACCOUNT_STREAM, "/System/Recovery/" SR_OWNER_STREAM,
                                        "/System/Recovery/" SR_FILES_STREAM, SR_UID_MAP, DONE_MARKER};
    unsigned found = 0;
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (join(path, sizeof(path), root, names[i])) return -ENAMETOOLONG;
        if (stat(path, &st)) continue;
        found++;
        if (i < 3) wipe_file(path); else (void)unlink(path);
    }
    if (found && !join(path, sizeof(path), root, SR_BOOT_PENDING)) (void)sync_dir(path);
    return (int)found;
}
/* The unfinished first-start import is given up: PENDING goes first (logon
 * opens again), then the streams are swept. The installation keeps the
 * accounts it has. The account service does this for a damaged marker or
 * set; the Setup rescue page for a marker the first start cannot finish. */
int sr_boot_abandon(const char *root)
{
    int e = sr_boot_pending_clear(root);
    if (!e) { int swept = sr_boot_sweep(root); if (swept < 0 && swept != -EBUSY) e = swept; }
    return e;
}
/* A verified copy of one stream at a fixed name below /System/Recovery:
 * the staged file is moved (same volume); an existing file of the right
 * size and digest is kept (a retried application). */
int sr_install_stream(const char *root, const char *staged, const char *name, const struct sr_stream *stream)
{
    char target[SR_PATH], rel[96];
    snprintf(rel, sizeof(rel), "/System/Recovery/%s", name);
    int e = join(target, sizeof(target), root, rel);
    if (e) return e;
    uint8_t digest[32];
    if (!staged_digest(target, stream->bytes, digest) && same(digest, stream->digest, 32)) return 0;
    e = staged_digest(staged, stream->bytes, digest);
    if (!e && !same(digest, stream->digest, 32)) e = -EILSEQ;
    if (!e) { remove_file(target); if (rename(staged, target)) e = -errno; }
    if (!e) e = sync_dir(target);
    return e;
}
/* The digest check of an installed stream (the first start's import). */
int sr_stream_check(const char *path, const struct sr_stream *stream)
{
    uint8_t digest[32];
    int e = staged_digest(path, stream->bytes, digest);
    return e ? e : same(digest, stream->digest, 32) ? 0 : -EILSEQ;
}
static int platform_check(struct sr_setup *s, uintptr_t auth)
{
    int e = s->platform.recovery_subject(s->platform.ctx, auth);
    uint64_t volume = 0;
    if (!e) e = s->platform.volume(s->platform.ctx, &volume);
    if (!e && (!volume || volume != s->confirmed_volume)) e = -ENODEV;   /* not the confirmed disk */
    return e;
}
static int setup_admit(void *ctx, uintptr_t auth, const struct sr_manifest *m, uintptr_t *lease)
{
    struct sr_setup *s = ctx;
    uint8_t digest[32];
    int e = sr_manifest_digest(m, digest);
    if (!e && !same(digest, s->confirmed_set, 32)) e = -EACCES;   /* not the set the user confirmed */
    if (!e) e = platform_check(s, auth);
    if (!e) e = s->platform.exclusive(s->platform.ctx);
    if (e) return e;
    s->transaction = m->identity.transaction;
    uint8_t record[96], found[96]; lease_record(s, digest, record);
    char path[SR_PATH], dir[SR_PATH];
    e = join(path, sizeof(path), s->root, LEASE);
    if (!e) e = join(dir, sizeof(dir), s->root, "/System/Recovery");
    if (e) return e;
    if (mkdir(dir, 0700) && errno != EEXIST) return -errno;
    int existing = lease_read(s->root, found);
    if (!existing) {
        /* Only the same transaction resumes; any other lease is busy. */
        if (!same(found, record, 96)) return -EBUSY;
    } else if (existing != -ENOENT) return existing;
    else {
        e = fault(s, "lease");
        if (!e) e = durable_file(path, record, sizeof(record));
        if (e) { remove_file(path); return e; }
    }
    if (path_of(s, dir, "/System/Recovery/g%016llx", 0)) return -ENAMETOOLONG;
    if (mkdir(dir, 0700) && errno != EEXIST) return -errno;
    /* The manifest beside the lease lets a restart reconstruct the
     * coordinator (finish or abort) from stable identities alone. */
    uint8_t head[SR_MANIFEST_BYTES];
    if (path_of(s, dir, "/System/Recovery/g%016llx/MANIFEST", 0)) return -ENAMETOOLONG;
    e = sr_manifest_encode(m, head);
    struct stat st;
    if (!e && stat(dir, &st)) e = durable_file(dir, head, sizeof(head));
    if (e) return e;
    s->leased = 1; memcpy(s->digest, digest, 32);
    *lease = (uintptr_t)s;
    return 0;
}
static int setup_authorize(void *ctx, uintptr_t auth, uintptr_t lease)
{
    struct sr_setup *s = ctx;
    if (lease != (uintptr_t)s || !s->leased) return -EINVAL;
    int e = platform_check(s, auth);
    uint8_t record[96], found[96];
    lease_record(s, s->digest, record);
    if (!e) e = lease_read(s->root, found);
    if (!e && !same(found, record, 96)) e = -EBUSY;
    return e;
}
static int setup_prepare(void *ctx, uintptr_t lease, unsigned part, const struct sr_stream *stream)
{
    struct sr_setup *s = ctx; char path[SR_PATH];
    if (lease != (uintptr_t)s || part >= SR_PARTS || !stream) return -EINVAL;
    int e = path_of(s, path, "/System/Recovery/g%016llx/part%u.stg", part);
    if (!e) e = fault(s, "prepare");
    if (e) return e;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -errno;
    close(fd);
    s->staged[part] = 0;
    return 0;
}
static int setup_stage(void *ctx, uintptr_t lease, unsigned part, uint64_t at, const void *p, unsigned n)
{
    struct sr_setup *s = ctx; char path[SR_PATH];
    if (lease != (uintptr_t)s || part >= SR_PARTS || at != s->staged[part]) return -EINVAL;
    int e = path_of(s, path, "/System/Recovery/g%016llx/part%u.stg", part);
    if (!e) e = fault(s, "stage");
    if (e) return e;
    int fd = open(path, O_WRONLY);
    if (fd < 0) return -errno;
    e = write_all(fd, p, n, at);
    if (close(fd) && !e) e = -errno;
    if (!e) s->staged[part] += n;
    return e;
}
static int staged_digest(const char *path, uint64_t bytes, uint8_t digest[32])
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -errno;
    struct stat st; int e = fstat(fd, &st) ? -errno : 0;
    if (!e && (uint64_t)st.st_size != bytes) e = -EILSEQ;
    uint8_t *buffer = e ? NULL : malloc(SR_CHUNK);
    if (!e && !buffer) e = -ENOMEM;
    struct sha256_ctx h; sha256_init(&h);
    for (uint64_t at = 0; !e && at < bytes;) {
        unsigned n = bytes - at < SR_CHUNK ? (unsigned)(bytes - at) : SR_CHUNK;
        e = read_all(fd, buffer, n, at);
        if (!e) sha256_update(&h, buffer, n);
        at += n;
    }
    sha256_final(&h, digest);
    free(buffer);
    close(fd);
    return e;
}
static int setup_seal(void *ctx, uintptr_t lease, unsigned part, const uint8_t digest[32])
{
    struct sr_setup *s = ctx; char path[SR_PATH];
    if (lease != (uintptr_t)s || part >= SR_PARTS) return -EINVAL;
    int e = path_of(s, path, "/System/Recovery/g%016llx/part%u.stg", part);
    if (!e) e = fault(s, "seal");
    if (e) return e;
    int fd = open(path, O_WRONLY);
    if (fd < 0) return -errno;
    if (fsync(fd)) e = -errno;
    close(fd);
    uint8_t actual[32];
    if (!e) e = staged_digest(path, s->staged[part], actual);
    if (!e && !same(actual, digest, 32)) e = -EILSEQ;
    if (!e) e = sync_dir(path);
    return e;
}
static int setup_abort(void *ctx, uintptr_t lease, unsigned part)
{
    struct sr_setup *s = ctx; char path[SR_PATH];
    if (lease != (uintptr_t)s || part >= SR_PARTS) return -EINVAL;
    int e = fault(s, "abort");
    if (!e) e = path_of(s, path, "/System/Recovery/g%016llx/part%u.stg", part);
    if (!e) e = remove_file(path);
    if (!e) e = path_of(s, path, "/System/Recovery/g%016llx/part%u.done", part);
    if (!e) e = remove_file(path);
    s->aborted = 1;
    return e;
}
static void intent_record(const struct sr_setup *s, const struct sr_manifest *m, uint8_t out[SR_INTENT_BYTES])
{
    memset(out, 0, SR_INTENT_BYTES); memcpy(out, "CIUKIRCI", 8); put32(out + 8, 1); put32(out + 12, SR_INTENT_BYTES);
    put64(out + 16, s->transaction); put64(out + 24, s->confirmed_volume);
    sr_manifest_encode(m, out + 32);
    sha256(out, 32 + SR_MANIFEST_BYTES, out + 32 + SR_MANIFEST_BYTES);
}
static int setup_decide(void *ctx, uintptr_t lease, const struct sr_manifest *m)
{
    struct sr_setup *s = ctx; char path[SR_PATH];
    if (lease != (uintptr_t)s || m->identity.transaction != s->transaction) return -EINVAL;
    uint8_t record[SR_INTENT_BYTES]; intent_record(s, m, record);
    int e = path_of(s, path, "/System/Recovery/g%016llx/INTENT", 0);
    if (!e) e = fault(s, "decide");
    if (!e) e = durable_file(path, record, sizeof(record));
    if (!e) e = fault(s, "decided");          /* the write landed, the reply is lost */
    return e;
}
static int intent_status(const char *root, uint64_t transaction, struct sr_manifest *m, uint64_t *volume)
{
    char path[SR_PATH], rel[96]; uint8_t record[SR_INTENT_BYTES + 1]; size_t n = 0;
    snprintf(rel, sizeof(rel), "/System/Recovery/g%016llx/INTENT", (unsigned long long)transaction);
    int e = join(path, sizeof(path), root, rel);
    if (!e) e = small_file(path, record, sizeof(record), &n);
    if (e == -ENOENT) return 0;
    if (e) return e;
    uint8_t sum[32]; sha256(record, 32 + SR_MANIFEST_BYTES, sum);
    if (n != SR_INTENT_BYTES || memcmp(record, "CIUKIRCI", 8) || get32(record + 8) != 1 ||
        get32(record + 12) != SR_INTENT_BYTES || get64(record + 16) != transaction ||
        !same(sum, record + 32 + SR_MANIFEST_BYTES, 32)) return -EILSEQ;
    struct sr_manifest d;
    e = sr_manifest_decode(&d, record + 32);
    if (e) return e;
    if (d.identity.transaction != transaction) return -EILSEQ;
    if (m) *m = d;
    if (volume) *volume = get64(record + 24);
    return 1;
}
static int setup_decision(void *ctx, uintptr_t lease, const struct sr_manifest *m)
{
    struct sr_setup *s = ctx;
    if (lease != (uintptr_t)s) return -EINVAL;
    int e = fault(s, "status");
    if (e) return e;
    struct sr_manifest saved; uint64_t volume = 0;
    e = intent_status(s->root, s->transaction, &saved, &volume);
    if (e != 1) return e;
    uint8_t a[SR_MANIFEST_BYTES], b[SR_MANIFEST_BYTES];
    if (sr_manifest_encode(m, a) || sr_manifest_encode(&saved, b) || !same(a, b, sizeof(a)) ||
        volume != s->confirmed_volume) return -EILSEQ;     /* a different decision is never adopted */
    return 1;
}
static int setup_apply(void *ctx, uintptr_t lease, unsigned part, const struct sr_manifest *m)
{
    struct sr_setup *s = ctx; char path[SR_PATH], done[SR_PATH];
    if (lease != (uintptr_t)s || part >= SR_PARTS) return -EINVAL;
    int e = path_of(s, done, "/System/Recovery/g%016llx/part%u.done", part);
    if (e) return e;
    struct stat st;
    if (!stat(done, &st)) return 0;           /* completed before a restart: not repeated */
    e = path_of(s, path, "/System/Recovery/g%016llx/part%u.stg", part);
    uint8_t actual[32];
    /* A participant may move the verified staging into place (same volume);
     * after a cut between that move and the marker it verifies its own
     * installed copy, so a missing staging file is passed on. */
    int present = e ? e : stat(path, &st) ? -errno : 0;
    if (!e && present && present != -ENOENT) e = present;
    if (!e && !present) e = staged_digest(path, m->stream[part].bytes, actual);
    if (!e && !present && !same(actual, m->stream[part].digest, 32)) e = -EILSEQ;
    if (!e) e = fault(s, "apply");
    if (!e) e = s->participant.apply(s->participant.ctx, part, path, m);
    if (!e) { uint8_t mark[8]; memcpy(mark, "CIUKIRPD", 8); e = durable_file(done, mark, sizeof(mark)); }
    return e;
}
static int setup_publish(void *ctx, uintptr_t lease, const struct sr_manifest *m)
{
    struct sr_setup *s = ctx; char path[SR_PATH];
    if (lease != (uintptr_t)s) return -EINVAL;
    int e = fault(s, "publish");
    if (!e) e = s->participant.publish(s->participant.ctx, m);
    uint8_t marker[96]; memset(marker, 0, sizeof(marker));
    memcpy(marker, "CIUKIRDN", 8); put32(marker + 8, 1); put32(marker + 12, 96); put64(marker + 16, s->transaction);
    put64(marker + 24, s->confirmed_volume); memcpy(marker + 32, s->digest, 32); sha256(marker, 64, marker + 64);
    if (!e) e = join(path, sizeof(path), s->root, DONE_MARKER);
    if (!e) e = fault(s, "marker");
    if (!e) e = durable_file(path, marker, sizeof(marker));   /* the boot/volume marker is last */
    if (!e) s->published = 1;
    return e;
}
static void setup_release(void *ctx, uintptr_t lease)
{
    struct sr_setup *s = ctx; char path[SR_PATH];
    if (lease != (uintptr_t)s || !s->leased) return;
    /* Cleanup failures leave only unreachable staging; the lease goes last. */
    for (unsigned i = 0; i < SR_PARTS; i++) {
        if (!path_of(s, path, "/System/Recovery/g%016llx/part%u.stg", i)) remove_file(path);
        if (!path_of(s, path, "/System/Recovery/g%016llx/part%u.done", i)) remove_file(path);
    }
    if (!path_of(s, path, "/System/Recovery/g%016llx/INTENT", 0)) remove_file(path);
    if (!path_of(s, path, "/System/Recovery/g%016llx/MANIFEST", 0)) remove_file(path);
    if (!path_of(s, path, "/System/Recovery/g%016llx", 0)) rmdir(path);
    if (!join(path, sizeof(path), s->root, LEASE)) { remove_file(path); sync_dir(path); }
    s->leased = 0;
}
int sr_setup_init(struct sr_setup *s, const char *root, uint64_t confirmed_volume, const uint8_t set_digest[32],
                  const struct sr_setup_platform *platform, const struct sr_participant *participant)
{
    if (!s || !root || strlen(root) >= sizeof(s->root) || !confirmed_volume || !set_digest || !platform ||
        !platform->recovery_subject || !platform->volume || !platform->exclusive || !participant ||
        !participant->apply || !participant->publish) return -EINVAL;
    memset(s, 0, sizeof(*s));
    snprintf(s->root, sizeof(s->root), "%s", root);
    s->confirmed_volume = confirmed_volume; memcpy(s->confirmed_set, set_digest, 32);
    s->platform = *platform; s->participant = *participant;
    return 0;
}
void sr_setup_ops(struct sr_setup *s, struct sr_restore_ops *ops)
{
    *ops = (struct sr_restore_ops){s, setup_admit, setup_authorize, setup_prepare, setup_stage, setup_seal,
                                   setup_abort, setup_decide, setup_decision, setup_apply, setup_publish, setup_release};
}
/* After a restart: the transaction in the surviving lease and its intent. */
int sr_setup_pending(const char *root, uint64_t *transaction, struct sr_manifest *m)
{
    if (!root || !transaction || !m) return -EINVAL;
    uint8_t record[96];
    int e = lease_read(root, record);
    if (e == -ENOENT) return 0;
    if (e) return e;
    *transaction = get64(record + 16);
    e = intent_status(root, *transaction, m, NULL);
    if (e < 0) return e;
    if (e) return 1;          /* decided: finish */
    char path[SR_PATH], rel[96]; uint8_t head[SR_MANIFEST_BYTES + 1]; size_t n = 0;
    snprintf(rel, sizeof(rel), "/System/Recovery/g%016llx/MANIFEST", (unsigned long long)*transaction);
    e = join(path, sizeof(path), root, rel);
    if (!e) e = small_file(path, head, sizeof(head), &n);
    if (!e && n != SR_MANIFEST_BYTES) e = -EILSEQ;
    if (!e) e = sr_manifest_decode(m, head);
    if (!e && m->identity.transaction != *transaction) e = -EILSEQ;
    return e ? e : 2;         /* undecided: abort */
}
