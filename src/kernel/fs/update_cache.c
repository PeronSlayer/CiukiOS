/* fx-updatedist: the per-machine download cache of CiukiOS Update and the
 * record of accepted feeds (docs/design/ciukios-update.md 14.5). Both live
 * in the sealed C:\SYSTEM\UPDATE: only SYSTEM writes there, so a logged-on
 * session's Automatic Updates agent (Windows XP's BITS downloads as the
 * system for every user) asks the kernel through call 99 op UPDATE_CACHE.
 * The kernel admits only:
 *  - a feed signed with the update key over the 22-byte domain prefix and
 *    the feed text, whose sequence is not lower than the channel's highest
 *    accepted one (TUF 1.0.37 section 5.4: never replace trusted metadata
 *    with a lower version; an equal one must be the same bytes);
 *  - one package download at a time, appended in order (HTTP Range resume,
 *    RFC 9110 section 14), within the free space, and marked complete only
 *    when its SHA-256 is the declared one and its manifest signature
 *    verifies. A bad download is removed. The cache never decides what is
 *    installed: staging (update_stage) checks the package again, and its
 *    base identity, as for any other .cup file.
 * Host-tested over the production FAT/VFS (tests/host/fs/test_update_cache.c).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/update.h>
#include <ciuki/update_feed.h>
#include <ciuki/sha256.h>
#include "vfs.h"
#include "path.h"

extern void klog(const char *, ...) __attribute__((weak));
#define FS_ERANGE_LOCAL 34
#define FS_ESTALE_LOCAL 116
#define CACHE_CHUNK 4096u
#define SEQUENCE_ROWS 8u

struct cache_work {
    struct vfs_table *t; unsigned drive;
    char a[FS_PATH_BYTES], b[FS_PATH_BYTES];
    uint8_t buffer[CACHE_CHUNK];
    char text[1024];               /* FEEDSEQ.TXT: 8 rows of at most 108 bytes and a comment */
};
static int cerr(int e) { return e >= 0 ? e : e < -FS_EUCLEAN ? -FS_EIO : e; }
static int cjoin(char out[FS_PATH_BYTES], unsigned drive, const char *path)
{
    size_t n = update_slen(path);
    if (3 + n > FS_PATH_BYTES) return -FS_ENAMETOOLONG;
    out[0] = (char)('A' + drive); out[1] = ':';
    __builtin_memcpy(out + 2, path, n + 1);
    return 0;
}
static void csay(char reason[96], const char *text)
{
    if (!reason) return;
    size_t n = update_slen(text); if (n > 95) n = 95;
    __builtin_memcpy(reason, text, n); reason[n] = 0;
}
static struct cache_work *cwork(struct vfs_table *t, unsigned drive)
{
    struct cache_work *w = fs_contig_alloc(sizeof(*w));
    if (!w) return 0;
    __builtin_memset(w, 0, sizeof(*w));
    w->t = t; w->drive = drive;
    return w;
}
static void cfree(struct cache_work *w) { fs_contig_free(w, sizeof(*w)); }
static int cmkdir(struct cache_work *w, const char *path)
{
    int e = cjoin(w->b, w->drive, path);
    if (!e) { e = vfs_mkdir(w->t, w->b, 0); if (e == -FS_EEXIST) e = 0; }
    return cerr(e);
}
/* A whole file, committed (the parent folders exist). */
static int cwrite(struct cache_work *w, const char *path, const void *data, size_t n)
{
    int e = cjoin(w->a, w->drive, path);
    if (e) return e;
    int fd = vfs_open(w->t, w->a, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0);
    if (fd < 0) return cerr(fd);
    size_t done = 0;
    e = n ? cerr(vfs_write(w->t, fd, data, n, &done)) : 0;
    if (!e && done != n) e = -FS_EIO;
    if (!e) e = cerr(vfs_commit(w->t, fd));
    int c = cerr(vfs_close(w->t, fd));
    return e ? e : c;
}
/* A small text file into w->text (NUL-terminated); -ENOENT when absent. */
static int cread(struct cache_work *w, const char *path, size_t *n)
{
    int e = cjoin(w->a, w->drive, path);
    if (e) return e;
    int fd = vfs_open(w->t, w->a, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return cerr(fd);
    *n = 0;
    e = cerr(vfs_read(w->t, fd, w->text, sizeof(w->text) - 1, n));
    int c = cerr(vfs_close(w->t, fd));
    if (!e) e = c;
    w->text[e ? 0 : *n] = 0;
    return e;
}
static int cdelete(struct cache_work *w, const char *path)
{
    int e = cjoin(w->a, w->drive, path);
    if (!e) { e = vfs_delete(w->t, w->a); if (e == -FS_ENOENT) e = 0; }
    return cerr(e);
}
static size_t cput(char *out, size_t at, size_t cap, const char *s)
{
    while (*s && at + 1 < cap) out[at++] = *s++;
    out[at] = 0;
    return at;
}
static size_t cnum(char *out, size_t at, size_t cap, uint64_t v)
{
    char digits[24]; unsigned k = 0;
    do { digits[k++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (k && at + 1 < cap) out[at++] = digits[--k];
    out[at] = 0;
    return at;
}
/* The value of "key=" in a key=value text (one line), or 0. */
static const char *cvalue(const char *text, const char *key, size_t *n)
{
    size_t k = update_slen(key);
    for (const char *p = text; *p;) {
        const char *end = p; while (*end && *end != '\n') end++;
        if ((size_t)(end - p) > k && !__builtin_memcmp(p, key, k) && p[k] == '=') { *n = (size_t)(end - p) - k - 1; return p + k + 1; }
        p = *end ? end + 1 : end;
    }
    return 0;
}
static bool name_ok(const char *s, size_t n)
{
    if (n < 5 || n > 63 || s[0] == '.') return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
    }
    const char *x = s + n - 4;
    return x[0] == '.' && (x[1] | 32) == 'c' && (x[2] | 32) == 'u' && (x[3] | 32) == 'p';
}

/* ---- the accepted feeds: FEEDSEQ.TXT, one "channel sequence sha256" row each ---- */
struct sequence_row { char channel[UPDATE_FEED_CHANNEL_MAX + 1]; uint32_t sequence; char sha256[UPDATE_HEX]; };
static unsigned read_sequences(struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS])
{
    size_t n = 0;
    /* A cut between the delete of the old list and the rename of the new one
     * leaves only FEEDSEQ.NEW, complete (written and committed first). */
    if (cread(w, UPDATE_FEED_SEQUENCES, &n) && cread(w, UPDATE_FEED_SEQUENCES_NEW, &n)) return 0;
    unsigned count = 0;
    for (const char *p = w->text; *p && count < SEQUENCE_ROWS;) {
        const char *end = p; while (*end && *end != '\n') end++;
        const char *s1 = p; while (s1 < end && *s1 != ' ') s1++;
        const char *s2 = s1 < end ? s1 + 1 : end; while (s2 < end && *s2 != ' ') s2++;
        uint64_t seq = 0;
        if (*p != '#' && s1 < end && s2 < end && update_feed_channel_ok(p, (size_t)(s1 - p)) &&
            update_feed_decimal(s1 + 1, (size_t)(s2 - s1 - 1), UINT32_MAX, &seq) && update_feed_hex64(s2 + 1, (size_t)(end - s2 - 1))) {
            update_feed_copy(rows[count].channel, sizeof(rows[count].channel), p, (size_t)(s1 - p));
            rows[count].sequence = (uint32_t)seq;
            update_feed_copy(rows[count].sha256, sizeof(rows[count].sha256), s2 + 1, 64);
            count++;
        }
        p = *end ? end + 1 : end;
    }
    return count;
}
static int write_sequences(struct cache_work *w, const struct sequence_row *rows, unsigned count)
{
    size_t at = cput(w->text, 0, sizeof(w->text), "# CiukiOS Update accepted feeds: channel sequence sha256\n");
    for (unsigned i = 0; i < count; i++) {
        at = cput(w->text, at, sizeof(w->text), rows[i].channel);
        at = cput(w->text, at, sizeof(w->text), " ");
        at = cnum(w->text, at, sizeof(w->text), rows[i].sequence);
        at = cput(w->text, at, sizeof(w->text), " ");
        at = cput(w->text, at, sizeof(w->text), rows[i].sha256);
        at = cput(w->text, at, sizeof(w->text), "\n");
    }
    int e = cwrite(w, UPDATE_FEED_SEQUENCES_NEW, w->text, at);
    if (!e) e = cdelete(w, UPDATE_FEED_SEQUENCES);
    if (!e) e = cjoin(w->a, w->drive, UPDATE_FEED_SEQUENCES_NEW);
    if (!e) e = cjoin(w->b, w->drive, UPDATE_FEED_SEQUENCES);
    if (!e) e = cerr(vfs_rename(w->t, w->a, w->b));
    if (!e) e = cerr(vfs_flush_drive(w->t, w->drive));
    return e;
}

/* ---- the package record: PACKAGE.INF ---- */
static void read_record(struct cache_work *w, struct update_cache_state *s)
{
    size_t n = 0, vn = 0; uint64_t number = 0;
    s->selected = s->complete = false; s->total = s->held = 0; s->sha256[0] = s->name[0] = 0;
    if (cread(w, UPDATE_CACHE_RECORD, &n)) return;
    const char *v = cvalue(w->text, "sha256", &vn);
    if (!v || !update_feed_hex64(v, vn)) return;
    update_feed_copy(s->sha256, sizeof(s->sha256), v, vn);
    v = cvalue(w->text, "size", &vn);
    if (!v || !update_feed_decimal(v, vn, UINT32_MAX, &number) || number < UPDATE_HEADER_BYTES) { s->sha256[0] = 0; return; }
    s->total = (uint32_t)number;
    v = cvalue(w->text, "name", &vn);
    if (!v || !name_ok(v, vn)) { s->sha256[0] = 0; s->total = 0; return; }
    update_feed_copy(s->name, sizeof(s->name), v, vn);
    v = cvalue(w->text, "complete", &vn);
    s->complete = v && vn == 1 && v[0] == '1';
    s->selected = true;
    struct fat_entry e;
    if (!cjoin(w->a, w->drive, UPDATE_CACHE_PACKAGE) && !vfs_stat(w->t, w->a, &e) && !(e.attr & FAT_ATTR_DIR)) {
        if (e.size > s->total) { s->selected = s->complete = false; return; } /* not this package: begin starts over */
        s->held = e.size;
    } else s->complete = false;
    if (s->complete && s->held != s->total) s->complete = false;
}
static int write_record(struct cache_work *w, const struct update_cache_state *s)
{
    char *t = w->text; size_t at = 0, cap = sizeof(w->text);
    at = cput(t, at, cap, "sha256="); at = cput(t, at, cap, s->sha256);
    at = cput(t, at, cap, "\nsize="); at = cnum(t, at, cap, s->total);
    at = cput(t, at, cap, "\nname="); at = cput(t, at, cap, s->name);
    at = cput(t, at, cap, s->complete ? "\ncomplete=1\n" : "\ncomplete=0\n");
    return cwrite(w, UPDATE_CACHE_RECORD, t, at);
}
static int remove_package(struct cache_work *w)
{
    /* The record goes first: a package file without a record is not selected. */
    int e = cdelete(w, UPDATE_CACHE_RECORD);
    if (!e) e = cdelete(w, UPDATE_CACHE_PACKAGE);
    if (!e) e = cerr(vfs_flush_drive(w->t, w->drive));
    return e;
}
static void channel_sequence(struct cache_work *w, const char *channel, struct update_cache_state *s)
{
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = read_sequences(w, rows);
    s->sequence = 0; s->channel[0] = 0;
    for (unsigned i = 0; i < count; i++)
        if (channel && channel[0] ? update_same(rows[i].channel, channel) : i == 0) {
            s->sequence = rows[i].sequence;
            update_feed_copy(s->channel, sizeof(s->channel), rows[i].channel, update_slen(rows[i].channel));
        }
}

int update_cache_info(struct vfs_table *t, unsigned drive, const char *channel, struct update_cache_state *s)
{
    __builtin_memset(s, 0, sizeof(*s));
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    read_record(w, s);
    channel_sequence(w, channel, s);
    cfree(w);
    return 0;
}

int update_cache_feed(struct vfs_table *t, unsigned drive, const uint8_t *message, size_t bytes,
                      const uint8_t *sig, size_t sig_len, const char *channel, uint32_t *sequence, char reason[96])
{
    if (sequence) *sequence = 0;
    if (!message || bytes <= UPDATE_FEED_DOMAIN_BYTES || bytes - UPDATE_FEED_DOMAIN_BYTES > UPDATE_FEED_MAX ||
        __builtin_memcmp(message, UPDATE_FEED_DOMAIN, UPDATE_FEED_DOMAIN_BYTES)) {
        csay(reason, "the feed is too large or empty"); return -FS_EINVAL;
    }
    const char *feed = (const char *)message + UPDATE_FEED_DOMAIN_BYTES; size_t n = bytes - UPDATE_FEED_DOMAIN_BYTES;
    struct update_feed_header h; const char *why = 0;
    if (!update_feed_parse(feed, n, &h, 0, 0, &why)) { csay(reason, why); return -FS_EINVAL; }
    if (!channel || !channel[0] || !update_same(channel, h.channel)) { csay(reason, "the feed is for another channel"); return -FS_EINVAL; }
    int e = update_verify_signature(message, bytes, sig, sig_len);
    if (e) { csay(reason, e == -FS_EILSEQ ? "the feed signature is not valid" : "the feed signature is malformed"); return e == -FS_EILSEQ ? e : -FS_EINVAL; }
    uint8_t digest[32]; char hex[UPDATE_HEX];
    sha256(feed, n, digest); (void)update_hex(digest, 32, hex, sizeof(hex));
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = read_sequences(w, rows), at = count;
    for (unsigned i = 0; i < count; i++) if (update_same(rows[i].channel, h.channel)) at = i;
    if (at < count && h.sequence < rows[at].sequence) { csay(reason, "the feed is older than one already accepted"); e = -FS_ESTALE_LOCAL; }
    else if (at < count && h.sequence == rows[at].sequence && !update_same(rows[at].sha256, hex)) {
        csay(reason, "a different feed has the same sequence"); e = -FS_ESTALE_LOCAL;
    }
    else if (at == count && count == SEQUENCE_ROWS) { csay(reason, "too many update channels"); e = -FS_EINVAL; }
    /* The accepted feed (its time stamp is the last successful check, as the
     * Critical Update Notification tool's registry time record), then the
     * sequence record, published by rename. */
    if (!e) e = cmkdir(w, UPDATE_DIR);
    if (!e) e = cwrite(w, UPDATE_FEED_TEXT, feed, n);
    if (!e) e = cwrite(w, UPDATE_FEED_SIGNATURE, sig, sig_len);
    if (!e && (at == count || rows[at].sequence != h.sequence)) {
        if (at == count) { count++; update_feed_copy(rows[at].channel, sizeof(rows[at].channel), h.channel, update_slen(h.channel)); }
        rows[at].sequence = h.sequence;
        update_feed_copy(rows[at].sha256, sizeof(rows[at].sha256), hex, 64);
        e = write_sequences(w, rows, count);
    } else if (!e) e = cerr(vfs_flush_drive(w->t, w->drive));
    if (!e) { csay(reason, "feed accepted"); if (sequence) *sequence = h.sequence; }
    else if (reason && !reason[0]) csay(reason, "the feed could not be recorded");
    if (klog) klog("[update] feed channel=%s sequence=%u result=%d", h.channel, h.sequence, e);
    cfree(w);
    return e;
}

int update_cache_begin(struct vfs_table *t, unsigned drive, const char *sha, uint32_t total, const char *name,
                       struct update_cache_state *s, char reason[96])
{
    __builtin_memset(s, 0, sizeof(*s));
    if (!sha || !update_feed_hex64(sha, update_slen(sha)) || total < UPDATE_HEADER_BYTES || !name || !name_ok(name, update_slen(name))) {
        csay(reason, "bad package description"); return -FS_EINVAL;
    }
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    read_record(w, s);
    int e = 0;
    if (s->selected && update_same(s->sha256, sha) && s->total == total && update_same(s->name, name)) {
        csay(reason, s->complete ? "the package is already downloaded" : "the download continues");
        cfree(w); return 0;                                     /* resume */
    }
    e = remove_package(w);                                      /* one package at a time */
    uint64_t free_bytes = 0; uint32_t cluster = 0;
    if (!e) e = cerr(vfs_free_space(w->t, w->drive, &free_bytes, &cluster));
    if (!e && free_bytes < (uint64_t)total + UPDATE_CACHE_RESERVE) { csay(reason, "not enough free space on drive C: for the download"); e = -FS_ENOSPC; }
    if (!e) e = cmkdir(w, UPDATE_DIR);
    if (!e) e = cmkdir(w, UPDATE_CACHE_DIR);
    __builtin_memset(s, 0, sizeof(*s));
    update_feed_copy(s->sha256, sizeof(s->sha256), sha, 64);
    update_feed_copy(s->name, sizeof(s->name), name, update_slen(name));
    s->total = total;
    if (!e) e = cwrite(w, UPDATE_CACHE_PACKAGE, "", 0);         /* empty, then the record selects it */
    if (!e) e = write_record(w, s);
    if (!e) { s->selected = true; csay(reason, "the download starts"); }
    else { (void)remove_package(w); s->selected = false; if (reason && !reason[0]) csay(reason, "the download could not start"); }
    if (klog) klog("[update] cache begin bytes=%u result=%d", total, e);
    cfree(w);
    return e;
}

/* The completed file: its SHA-256 must be the declared one, its container
 * well-formed and its manifest signed with the update key. */
static int verify_package(struct cache_work *w, const struct update_cache_state *s)
{
    int e = cjoin(w->a, w->drive, UPDATE_CACHE_PACKAGE);
    if (e) return e;
    int fd = vfs_open(w->t, w->a, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return cerr(fd);
    struct sha256_ctx h; sha256_init(&h);
    uint8_t head[UPDATE_HEADER_BYTES]; uint32_t at = 0, m = 0, sl = 0, payload = 0;
    char *manifest = 0; size_t manifest_cap = 0; uint8_t sig[UPDATE_SIGNATURE_MAX];
    while (!e) {
        size_t got = 0;
        e = cerr(vfs_read(w->t, fd, w->buffer, sizeof(w->buffer), &got));
        if (e || !got) break;
        sha256_update(&h, w->buffer, got);
        /* the header, the manifest and the signature as they pass */
        for (size_t i = 0; i < got; i++, at++) {
            uint8_t b = w->buffer[i];
            if (at < UPDATE_HEADER_BYTES) {
                head[at] = b;
                if (at == UPDATE_HEADER_BYTES - 1) {
                    m = fs_rd32(head + 4); sl = fs_rd32(head + 8); payload = fs_rd32(head + 12);
                    if (__builtin_memcmp(head, UPDATE_MAGIC, 4) || !m || m > UPDATE_MANIFEST_MAX || !sl || sl > UPDATE_SIGNATURE_MAX ||
                        (uint64_t)UPDATE_HEADER_BYTES + m + sl > s->total) { e = -FS_EILSEQ; break; }
                    manifest_cap = m;
                    manifest = fs_contig_alloc(manifest_cap);
                    if (!manifest) { e = -FS_ENOMEM; break; }
                }
            } else if (at < UPDATE_HEADER_BYTES + m) manifest[at - UPDATE_HEADER_BYTES] = (char)b;
            else if (at < UPDATE_HEADER_BYTES + m + sl) sig[at - UPDATE_HEADER_BYTES - m] = b;
        }
    }
    int c = cerr(vfs_close(w->t, fd));
    if (!e) e = c;
    uint8_t digest[32]; char hex[UPDATE_HEX];
    sha256_final(&h, digest); (void)update_hex(digest, 32, hex, sizeof(hex));
    if (!e && (at != s->total || !manifest || !update_same(hex, s->sha256))) e = -FS_EILSEQ;
    if (!e && update_verify_signature((const uint8_t *)manifest, m, sig, sl)) e = -FS_EILSEQ;
    if (!e) {
        struct update_header header;
        if (update_manifest_parse(manifest, m, &header) || update_payload_total(manifest, m, &header) != payload ||
            (uint64_t)UPDATE_HEADER_BYTES + m + sl + payload != s->total) e = -FS_EILSEQ;
    }
    if (manifest) fs_contig_free(manifest, manifest_cap);
    return e;
}

int update_cache_write(struct vfs_table *t, unsigned drive, uint32_t offset, const void *data, uint32_t n,
                       struct update_cache_state *s, char reason[96])
{
    __builtin_memset(s, 0, sizeof(*s));
    if ((n && !data) || n > UPDATE_CACHE_WRITE_MAX) { csay(reason, "bad write"); return -FS_EINVAL; }
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    read_record(w, s);
    int e = 0;
    if (!s->selected) { csay(reason, "no download is selected"); e = -FS_ENOENT; }
    else if (s->complete) { csay(reason, "the package is already downloaded"); e = 0; n = 0; }
    else if (offset != s->held) { csay(reason, "the download is at another offset"); e = -FS_ERANGE_LOCAL; }
    else if (n > s->total - s->held) { csay(reason, "more bytes than the package has"); e = -FS_EINVAL; }
    if (!e && n) {
        e = cjoin(w->a, w->drive, UPDATE_CACHE_PACKAGE);
        int fd = e ? e : vfs_open(w->t, w->a, VFS_WRITE | VFS_CREATE, VFS_DENY_ALL, 0);
        if (fd < 0) e = cerr(fd);
        else {
            uint64_t position = 0; size_t done = 0;
            e = cerr(vfs_seek(w->t, fd, offset, VFS_SEEK_SET, &position));
            if (!e && position != offset) e = -FS_EIO;
            if (!e) e = cerr(vfs_write(w->t, fd, data, n, &done));
            if (!e && done != n) e = -FS_EIO;
            if (!e) e = cerr(vfs_commit(w->t, fd));
            int c = cerr(vfs_close(w->t, fd));
            if (!e) e = c;
        }
        if (!e) s->held = offset + n;
        if (e && reason) csay(reason, e == -FS_ENOSPC ? "drive C: is full" : "the download could not be written");
    }
    /* The completing write verifies; so does an empty write at the end, for a
     * whole download whose check a power cut interrupted. */
    if (!e && s->selected && !s->complete && s->held == s->total) {
        e = verify_package(w, s);
        if (!e) { s->complete = true; e = write_record(w, s); if (!e) e = cerr(vfs_flush_drive(w->t, w->drive)); }
        if (!e) csay(reason, "the package is downloaded and verified");
        else if (e == -FS_EILSEQ) {
            csay(reason, "the downloaded package is damaged or not signed by CiukiOS; it was removed");
            (void)remove_package(w); s->selected = false; s->held = 0;
        } else csay(reason, "the downloaded package could not be checked");
        if (klog) klog("[update] cache verify bytes=%u result=%d", s->total, e);
    } else if (!e && n) csay(reason, "written");
    cfree(w);
    return e;
}

int update_cache_clear(struct vfs_table *t, unsigned drive)
{
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    int e = remove_package(w);
    cfree(w);
    return e;
}
