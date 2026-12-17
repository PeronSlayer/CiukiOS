/* fx-updatedist: the per-machine download cache of CiukiOS Update and the
 * record of accepted feeds (docs/design/ciukios-update.md 14.5). Both live
 * in the sealed C:\SYSTEM\UPDATE: only SYSTEM writes there, so a logged-on
 * session's Automatic Updates agent (Windows XP's BITS downloads as the
 * system for every user) asks the kernel through call 99 op UPDATE_CACHE.
 * The kernel admits only:
 *  - the update channel this computer is configured for (update.cfg,
 *    administrators only; "beta" by default), so a test or leaked feed of
 *    another channel never reaches the cache (round 2, 14.5.1);
 *  - a feed signed with the update key over the 22-byte domain prefix and
 *    the feed text, whose sequence is not lower than the channel's highest
 *    accepted one (TUF 1.0.37 section 5.4: never replace trusted metadata
 *    with a lower version; an equal one must be the same bytes);
 *  - one package download at a time, and only the package (SHA-256, size,
 *    file name) that the channel's accepted feed offers to this computer
 *    (its installed identity and DOS image), appended in order (HTTP Range
 *    resume, RFC 9110 section 14), within the free space, and marked
 *    complete only when its SHA-256 is the declared one and its manifest
 *    signature verifies. A bad download is removed;
 *  - staging of the download (op UPDATE_CACHE STAGE, administrators) only
 *    when it is complete, is the package the caller showed (expected
 *    SHA-256) and the accepted feed still offers it to this computer.
 * Staging (update_stage) then checks the package again, and its base
 * identity, as for any other .cup file.
 * Host-tested over the production FAT/VFS (tests/host/fs/test_update_cache.c).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/update.h>
#include <ciuki/update_feed.h>
#include <ciuki/sha256.h>
#include <ciuki/system_settings.h>   /* the SETTINGS and DOS folders by folder ID */
#include "vfs.h"
#include "path.h"

extern void klog(const char *, ...) __attribute__((weak));
#define FS_ERANGE_LOCAL 34
#define FS_ESTALE_LOCAL 116
#define CACHE_CHUNK 4096u
#define SEQUENCE_ROWS 8u

/* Round 3 (14.5.2): what the damaged rows of FEEDSEQ.TXT leave. A channel
 * with a damaged row keeps a floor, the highest sequence of every readable
 * row: FEED needs a higher sequence, BEGIN and STAGE are refused, until a
 * feed above the floor or an administrator's REPAIR rewrites the list. */
struct sequence_damage {
    bool all;                      /* a row whose channel cannot be read: every channel */
    unsigned count;                /* channels named by a damaged row */
    char channel[SEQUENCE_ROWS][UPDATE_FEED_CHANNEL_MAX + 1];
    uint32_t floor;                /* the highest sequence of every readable row */
    unsigned rows;                 /* damaged rows */
};
struct cache_work {
    struct vfs_table *t; unsigned drive;
    char a[FS_PATH_BYTES], b[FS_PATH_BYTES], c[FS_PATH_BYTES];
    uint8_t buffer[CACHE_CHUNK];
    char text[1024];               /* FEEDSEQ.TXT: 8 rows of at most 108 bytes and a comment */
    struct sequence_damage damage; /* round 3: set by read_sequences */
    /* round 2: the offer check (the identities, a feed record and its header) */
    char identity[UPDATE_HEX], dos[UPDATE_HEX], channel[UPDATE_FEED_CHANNEL_MAX + 1];
    struct update_feed_header header;
    struct update_feed_record record;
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
#define SEQUENCE_HEADER "# CiukiOS Update accepted feeds: channel sequence sha256"
/* A row whose sha256 is 64 zeros records only a floor (round 3): no feed
 * text hashes to it, so the channel has no accepted feed until a feed with
 * a higher sequence arrives. */
#define SEQUENCE_FLOOR_ONLY "0000000000000000000000000000000000000000000000000000000000000000"
static void damage_channel(struct sequence_damage *d, const char *p, size_t n)
{
    d->rows++;
    if (!update_feed_channel_ok(p, n)) { d->all = true; return; }
    for (unsigned i = 0; i < d->count; i++) if (update_feed_is(p, n, d->channel[i])) return;
    if (d->count == SEQUENCE_ROWS) { d->all = true; return; }
    update_feed_copy(d->channel[d->count], sizeof(d->channel[d->count]), p, n);
    d->count++;
}
static bool sequence_damaged(const struct sequence_damage *d, const char *channel)
{
    if (d->all) return true;
    for (unsigned i = 0; i < d->count; i++) if (update_same(d->channel[i], channel)) return true;
    return false;
}
/* The readable rows into rows[], their number into *count, and what any
 * damaged row leaves into w->damage. Only a list that does not exist is
 * empty: any other read error is returned (round 2: an I/O error must never
 * lower the sequence floor), and the caller refuses the feed. Round 3: a
 * row that cannot be parsed is not skipped. The kernel writes exactly one
 * header comment, then at most eight LF-terminated rows with distinct
 * channels (write_sequences); anything else (a NUL byte, another comment, an
 * unterminated, duplicate or ninth row, a list too long to be one the kernel
 * wrote) is damage. A damaged row whose first field is a channel name
 * damages that channel; any other damages every channel. */
static int read_sequences(struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count_out)
{
    size_t n = 0;
    *count_out = 0;
    __builtin_memset(&w->damage, 0, sizeof(w->damage));
    /* A cut between the delete of the old list and the rename of the new one
     * leaves only FEEDSEQ.NEW, complete (written and committed first). */
    int e = cread(w, UPDATE_FEED_SEQUENCES, &n);
    if (e == -FS_ENOENT) e = cread(w, UPDATE_FEED_SEQUENCES_NEW, &n);
    if (e == -FS_ENOENT) return 0;
    if (e) return e;
    struct sequence_damage *d = &w->damage;
    if (n >= sizeof(w->text) - 1) { d->all = true; d->rows++; }   /* longer than any list the kernel writes */
    unsigned count = 0, line = 0;
    for (size_t at = 0; at < n; line++) {
        size_t end = at; while (end < n && w->text[end] != '\n') end++;
        const char *p = w->text + at; size_t len = end - at;
        bool terminated = end < n;
        at = terminated ? end + 1 : n;
        if (!line && terminated && update_feed_is(p, len, SEQUENCE_HEADER)) continue;
        size_t s1 = 0; while (s1 < len && p[s1] != ' ') s1++;
        size_t s2 = s1 < len ? s1 + 1 : len; while (s2 < len && p[s2] != ' ') s2++;
        uint64_t seq = 0;
        bool ok = terminated && s1 < len && s2 < len && update_feed_channel_ok(p, s1) &&
                  update_feed_decimal(p + s1 + 1, s2 - s1 - 1, UINT32_MAX, &seq) && update_feed_hex64(p + s2 + 1, len - s2 - 1);
        bool repeated = false;
        for (unsigned i = 0; ok && i < count; i++) if (update_feed_is(p, s1, rows[i].channel)) repeated = true;
        if (ok && seq > d->floor) d->floor = (uint32_t)seq;           /* every readable row raises the floor */
        if (ok && !repeated && count < SEQUENCE_ROWS) {
            update_feed_copy(rows[count].channel, sizeof(rows[count].channel), p, s1);
            rows[count].sequence = (uint32_t)seq;
            update_feed_copy(rows[count].sha256, sizeof(rows[count].sha256), p + s2 + 1, 64);
            count++;
            continue;
        }
        damage_channel(d, p, s1);
    }
    *count_out = count;
    return 0;
}
static int write_sequences(struct cache_work *w, const struct sequence_row *rows, unsigned count)
{
    size_t at = cput(w->text, 0, sizeof(w->text), SEQUENCE_HEADER "\n");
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
    unsigned count = 0;
    s->sequence = 0; s->channel[0] = 0;
    if (read_sequences(w, rows, &count)) return;   /* INFO reports no sequence; FEED refuses */
    for (unsigned i = 0; i < count; i++)
        if (channel && channel[0] ? update_same(rows[i].channel, channel) : i == 0) {
            s->sequence = rows[i].sequence;
            update_feed_copy(s->channel, sizeof(s->channel), rows[i].channel, update_slen(rows[i].channel));
        }
    /* round 3: a damaged channel reports its floor, the sequence a feed must pass */
    if (channel && channel[0] && sequence_damaged(&w->damage, channel) && w->damage.floor > s->sequence) s->sequence = w->damage.floor;
}

/* ---- round 2 (14.5.1): the configured channel and the package the feed offers ---- */
/* update.cfg's channel (C:\SYSTEM\SETTINGS, written only through system
 * setting UPDATES by an administrator), as the client reads it: the
 * defaults when the file is absent or not valid. Another read error is
 * returned: the caller refuses rather than guess. */
static int configured_channel(struct cache_work *w)
{
    struct update_config config;
    update_config_defaults(&config);
    size_t n = 0; int e = 0;
    if (!system_settings_path(w->c, sizeof(w->c), "", UPDATE_CONFIG_LEAF)) e = -FS_ENAMETOOLONG;
    if (!e) e = cread(w, w->c, &n);
    if (!e && (n > UPDATE_CONFIG_MAX || !update_config_parse(w->text, n, &config))) update_config_defaults(&config);
    if (e == -FS_ENOENT) e = 0;
    update_feed_copy(w->channel, sizeof(w->channel), config.channel, update_slen(config.channel));
    return e;
}
static int channel_admitted(struct cache_work *w, const char *channel, char reason[96])
{
    int e = configured_channel(w);
    if (e) { csay(reason, "the update settings could not be read"); return e; }
    if (!channel || !channel[0] || !update_same(channel, w->channel)) {
        csay(reason, "this computer is not set to receive updates from that channel"); return -FS_EINVAL;
    }
    return 0;
}
/* This computer: the installed identity (SFC.LST) and the DOS image's hash
 * (UNIFIED.SHA in the DOS folder through update_feed_dos_sha: case folded
 * first, then checked; "" when absent or malformed), read with the same
 * function apps/update/ota_native.c uses. */
static int local_identity(struct cache_work *w)
{
    int e = update_identity(w->t, w->drive, w->identity);
    if (e) return e;
    w->dos[0] = 0;
    size_t n = 0;
    if (!folder_path(w->c, sizeof(w->c), "", FOLDER_ID_DOS, "UNIFIED.SHA")) return -FS_ENAMETOOLONG;
    e = cread(w, w->c, &n);
    if (e == -FS_ENOENT) return 0;
    if (e) return e;
    (void)update_feed_dos_sha(w->text, n, w->dos);
    return 0;
}
/* 0 when the channel's accepted feed (FEED.TXT, bound to its FEEDSEQ.TXT
 * row by SHA-256) offers the package sha/size/name to this computer;
 * -ENOENT without an accepted feed for the channel; -ESTALE (116) when it
 * does not offer it. */
static int offered(struct cache_work *w, const char *channel, const char *sha, uint32_t size, const char *name, char reason[96])
{
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0, at = SEQUENCE_ROWS;
    int e = read_sequences(w, rows, &count);
    if (e) { csay(reason, "the record of accepted feeds could not be read"); return e; }
    /* Round 3: a damaged row of this channel may have been its accepted feed. */
    if (sequence_damaged(&w->damage, channel)) { csay(reason, "the record of accepted feeds is damaged"); return -FS_EIO; }
    for (unsigned i = 0; i < count; i++) if (update_same(rows[i].channel, channel)) at = i;
    if (at == SEQUENCE_ROWS) { csay(reason, "no update feed has been accepted for this channel"); return -FS_ENOENT; }
    char *feed = fs_contig_alloc(UPDATE_FEED_MAX + 1);
    if (!feed) return -FS_ENOMEM;
    size_t n = 0;
    e = cjoin(w->a, w->drive, UPDATE_FEED_TEXT);
    int fd = e ? e : vfs_open(w->t, w->a, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) e = cerr(fd);
    else {
        e = cerr(vfs_read(w->t, fd, feed, UPDATE_FEED_MAX + 1, &n));
        int c = cerr(vfs_close(w->t, fd));
        if (!e) e = c;
    }
    if (e == -FS_ENOENT) { csay(reason, "no update feed has been accepted for this channel"); }
    else if (e) csay(reason, "the accepted feed could not be read");
    else {
        uint8_t digest[32]; char hex[UPDATE_HEX];
        sha256(feed, n, digest); (void)update_hex(digest, 32, hex, sizeof(hex));
        /* FEED.TXT is the last feed of any channel; only the one this
         * channel's row names is its accepted feed (a cut between the two
         * writes leaves a newer FEED.TXT: the next check repairs it). */
        if (n > UPDATE_FEED_MAX || !update_same(hex, rows[at].sha256) ||
            !update_feed_parse(feed, n, &w->header, 0, 0, 0) || !update_same(w->header.channel, channel)) {
            csay(reason, "no update feed has been accepted for this channel"); e = -FS_ENOENT;
        }
    }
    if (!e) e = local_identity(w);
    if (!e && !update_feed_offer(feed, n, w->identity, w->dos, sha, size, name, &w->header, &w->record)) {
        csay(reason, "the update feed does not offer this package to this computer"); e = -FS_ESTALE_LOCAL;
    }
    fs_contig_free(feed, UPDATE_FEED_MAX + 1);
    return e;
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

/* Round 3: the rows to write after a feed of channel c with sequence seq
 * (sha hex) is accepted: the readable rows, c's row, and a floor-only row
 * (SEQUENCE_FLOOR_ONLY) for every other channel a damaged row named, so it
 * keeps its floor; a damaged row whose channel cannot be read is dropped
 * (the accepted feed was above its floor). false: no room for them. */
static bool next_sequences(const struct sequence_damage *d, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count,
                           const char *c, uint32_t seq, const char *hex)
{
    unsigned n = *count, at = n;
    for (unsigned i = 0; i < n; i++) if (update_same(rows[i].channel, c)) at = i;
    if (at == n) { if (n == SEQUENCE_ROWS) return false; n++; update_feed_copy(rows[at].channel, sizeof(rows[at].channel), c, update_slen(c)); }
    rows[at].sequence = seq;
    update_feed_copy(rows[at].sha256, sizeof(rows[at].sha256), hex, 64);
    for (unsigned k = 0; k < d->count; k++) {
        if (update_same(d->channel[k], c)) continue;
        unsigned r = n;
        for (unsigned i = 0; i < n; i++) if (update_same(rows[i].channel, d->channel[k])) r = i;
        if (r < n && rows[r].sequence >= d->floor) continue;       /* its readable row already holds the floor */
        if (r == n) { if (n == SEQUENCE_ROWS) return false; n++; update_feed_copy(rows[r].channel, sizeof(rows[r].channel), d->channel[k], update_slen(d->channel[k])); }
        rows[r].sequence = d->floor;
        update_feed_copy(rows[r].sha256, sizeof(rows[r].sha256), SEQUENCE_FLOOR_ONLY, 64);
    }
    *count = n;
    return true;
}
int update_cache_feed(struct vfs_table *t, unsigned drive, const uint8_t *message, size_t bytes,
                      const uint8_t *sig, size_t sig_len, const char *channel, int64_t now_utc, uint32_t *sequence, char reason[96])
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
    /* Round 3 (TUF 1.0.37 5.4, freeze): an expired feed is refused against
     * the kernel's clock whenever that clock is valid (the caller passes -1
     * otherwise), whoever submits it; the client checks the same before. */
    if (now_utc >= 0) {
        char now[UPDATE_FEED_TIME_BYTES + 1];
        update_feed_utc_text(now_utc, now);
        if (update_feed_time_cmp(now, h.expires) >= 0) {
            csay(reason, "the feed has expired");
            if (klog) klog("[update] feed channel=%s sequence=%u result=%d expired", h.channel, h.sequence, -FS_EINVAL);
            return -FS_EINVAL;
        }
    }
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    /* The configured channel before the signature: a feed of another channel
     * (a test feed included) is refused without an ECDSA verification. */
    int e = channel_admitted(w, h.channel, reason);
    if (!e) {
        e = update_verify_signature(message, bytes, sig, sig_len);
        if (e) { csay(reason, e == -FS_EILSEQ ? "the feed signature is not valid" : "the feed signature is malformed"); if (e != -FS_EILSEQ) e = -FS_EINVAL; }
    }
    if (e) { cfree(w); return e; }
    uint8_t digest[32]; char hex[UPDATE_HEX];
    sha256(feed, n, digest); (void)update_hex(digest, 32, hex, sizeof(hex));
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0, at = 0;
    e = read_sequences(w, rows, &count);
    if (e) { csay(reason, "the record of accepted feeds could not be read"); cfree(w); return e; }
    at = count;
    for (unsigned i = 0; i < count; i++) if (update_same(rows[i].channel, h.channel)) at = i;
    bool damaged = sequence_damaged(&w->damage, h.channel);
    /* Round 3: a damaged row of this channel leaves the floor of every
     * readable row; only a feed above it rewrites the list. */
    if (damaged && h.sequence <= w->damage.floor) {
        csay(reason, "the record of accepted feeds is damaged; only a newer feed is accepted"); e = -FS_EIO;
    }
    else if (at < count && h.sequence < rows[at].sequence) { csay(reason, "the feed is older than one already accepted"); e = -FS_ESTALE_LOCAL; }
    else if (at < count && h.sequence == rows[at].sequence && !update_same(rows[at].sha256, hex)) {
        csay(reason, "a different feed has the same sequence"); e = -FS_ESTALE_LOCAL;
    }
    bool rewrite = !e && (damaged || at == count || rows[at].sequence != h.sequence);
    if (rewrite && !next_sequences(&w->damage, rows, &count, h.channel, h.sequence, hex)) { csay(reason, "too many update channels"); e = -FS_EINVAL; rewrite = false; }
    /* The accepted feed (its time stamp is the last successful check, as the
     * Critical Update Notification tool's registry time record), then the
     * sequence record, published by rename. */
    if (!e) e = cmkdir(w, UPDATE_DIR);
    if (!e) e = cwrite(w, UPDATE_FEED_TEXT, feed, n);
    if (!e) e = cwrite(w, UPDATE_FEED_SIGNATURE, sig, sig_len);
    if (!e && rewrite) e = write_sequences(w, rows, count);
    else if (!e) e = cerr(vfs_flush_drive(w->t, w->drive));
    if (!e) { csay(reason, "feed accepted"); if (sequence) *sequence = h.sequence; }
    else if (reason && !reason[0]) csay(reason, "the feed could not be recorded");
    if (klog) klog("[update] feed channel=%s sequence=%u result=%d%s", h.channel, h.sequence, e, damaged ? " record=damaged" : "");
    cfree(w);
    return e;
}

/* Round 3: an administrator's repair of a damaged FEEDSEQ.TXT (op
 * UPDATE_CACHE REPAIR): the list is rewritten with its readable rows only,
 * so every channel's floor is again its own readable row (or none). The
 * administrator's decision replaces the floor that the damaged rows kept;
 * an undamaged list is left as it is. */
int update_cache_repair(struct vfs_table *t, unsigned drive, char reason[96])
{
    if (reason) reason[0] = 0;
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0;
    int e = read_sequences(w, rows, &count);
    unsigned dropped = w->damage.rows;
    if (e) csay(reason, "the record of accepted feeds could not be read");
    else if (!dropped) csay(reason, "the record of accepted feeds is not damaged");
    else {
        e = cmkdir(w, UPDATE_DIR);
        if (!e) e = write_sequences(w, rows, count);
        csay(reason, e ? "the record of accepted feeds could not be rewritten" : "the record of accepted feeds was repaired");
    }
    if (klog) klog("[update] cache repair rows=%u dropped=%u result=%d", count, dropped, e);
    cfree(w);
    return e;
}

int update_cache_begin(struct vfs_table *t, unsigned drive, const char *channel, const char *sha, uint32_t total, const char *name,
                       struct update_cache_state *s, char reason[96])
{
    __builtin_memset(s, 0, sizeof(*s));
    if (!sha || !update_feed_hex64(sha, update_slen(sha)) || total < UPDATE_HEADER_BYTES || !name || !name_ok(name, update_slen(name))) {
        csay(reason, "bad package description"); return -FS_EINVAL;
    }
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    /* Round 2: only the package the channel's accepted feed offers to this
     * computer is downloaded; anything else leaves the cache as it is (a
     * standard user can neither replace an administrator's download with
     * another package nor start one the feed does not name). */
    int e = channel_admitted(w, channel, reason);
    if (!e) e = offered(w, channel, sha, total, name, reason);
    if (e) {
        if (klog) klog("[update] cache begin bytes=%u result=%d", total, e);
        read_record(w, s); cfree(w); return e;
    }
    read_record(w, s);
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

/* Round 2: the download may be staged when it is complete, it is the package
 * the caller showed (expected) and the channel's accepted feed still offers it
 * to this computer. Nothing is changed here. */
int update_cache_admit(struct vfs_table *t, unsigned drive, const char *channel, const char *expected,
                       struct update_cache_state *s, char reason[96])
{
    __builtin_memset(s, 0, sizeof(*s));
    if (!expected || !update_feed_hex64(expected, update_slen(expected))) { csay(reason, "bad package description"); return -FS_EINVAL; }
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    int e = channel_admitted(w, channel, reason);
    if (!e) {
        read_record(w, s);
        if (!s->selected || !s->complete) { csay(reason, "the update has not been downloaded completely"); e = -FS_ENOENT; }
        else if (!update_same(s->sha256, expected)) { csay(reason, "the downloaded package is not the update shown"); e = -FS_ESTALE_LOCAL; }
    }
    if (!e) {
        e = offered(w, channel, s->sha256, s->total, s->name, reason);
        if (e == -FS_ESTALE_LOCAL) csay(reason, "the update feed no longer offers the downloaded package to this computer");
    }
    if (!e) csay(reason, "the downloaded package can be installed");
    if (klog) klog("[update] cache admit bytes=%u result=%d", s->total, e);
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

/* Round 2: a complete download the configured channel's feed still offers
 * to this computer is removed only by an administrator (any session may
 * remove a partial one, which anyone may resume, or one no longer offered). */
int update_cache_clear(struct vfs_table *t, unsigned drive, bool administrator, char reason[96])
{
    if (reason) reason[0] = 0;
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    int e = 0;
    if (!administrator) {
        struct update_cache_state s;
        read_record(w, &s);
        if (s.selected && s.complete) {
            e = configured_channel(w);
            if (!e) {
                char channel[UPDATE_FEED_CHANNEL_MAX + 1];
                update_feed_copy(channel, sizeof(channel), w->channel, update_slen(w->channel));
                int offer = offered(w, channel, s.sha256, s.total, s.name, 0);
                if (!offer) { csay(reason, "only an administrator can remove a downloaded update"); e = -FS_EACCES; }
                else if (offer != -FS_ESTALE_LOCAL && offer != -FS_ENOENT) e = offer;
            }
        }
    }
    if (!e) e = remove_package(w);
    if (!e) csay(reason, "the download was removed");
    else if (reason && !reason[0]) csay(reason, "the download could not be removed");
    cfree(w);
    return e;
}
