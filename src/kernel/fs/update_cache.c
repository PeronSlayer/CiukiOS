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
 *    SHA-256) and the accepted feed still offers it to this computer and has
 *    not expired (round 4).
 * Staging (update_stage) then checks the package again, and its base
 * identity, as for any other .cup file. Round 4 (14.13): a damaged line of
 * the record of accepted feeds affects only its own channel's floor; a
 * channel whose floor cannot be known waits for an administrator's REPAIR.
 * Round 5 (14.14): a channel's floor is the highest of its own record, the
 * boot memory and the stored FEED.TXT when that is the channel's authentic
 * feed (TUF keeps the trusted version in the persisted signed metadata), so
 * one damaged byte of the record, a truncated record or a lost one never
 * lowers it; the record is written before FEED.TXT.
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
#define SEQUENCE_TEXT 1024u        /* FEEDSEQ.TXT: the header and 8 rows of at most 108 bytes */
#define SEQUENCE_ROW_MAX 107u      /* a row without its LF: channel (31), sequence (10), sha256 (64), two spaces */

/* Round 4 (14.13): what the damaged lines of FEEDSEQ.TXT leave, channel by
 * channel; a channel's floor never comes from another channel's row. A
 * damaged line whose first field is a channel name (no longer than a row,
 * exactly two spaces, round 5) belongs to that channel: when its sequence field reads
 * as a number followed by a space, that number is the channel's floor (a
 * damaged SHA-256 alone keeps it); otherwise the channel's floor is unknown.
 * A damaged line that names no channel, or a list longer than any the
 * kernel writes, leaves every channel without a row of its own an unknown
 * floor. Round 5: a damaged line names a channel only when it has exactly
 * two spaces, as a row has; a list with no line but its header (the kernel
 * never writes one), or a missing list next to an existing FEED.TXT, has
 * lost its rows and names no channel either. Such a channel's floor is
 * still known when the boot memory or an authentic FEED.TXT of the channel
 * gives it.
 * FEED, BEGIN and STAGE refuse a channel whose floor is unknown (EIO) until
 * an administrator's REPAIR gives it one. */
struct damaged_channel {
    char channel[UPDATE_FEED_CHANNEL_MAX + 1];
    uint32_t floor;                /* the highest sequence its damaged lines show */
    bool unknown;                  /* one of its damaged lines has no readable sequence */
};
struct sequence_damage {
    bool all;                      /* a damaged line that names no channel, or lost rows */
    bool lossy;                    /* longer than any list the kernel writes, or a ninth damaged channel */
    bool lost;                     /* round 5: the list lost its rows (none readable, or missing next to FEED.TXT) */
    unsigned count;                /* channels with damaged lines */
    struct damaged_channel ch[SEQUENCE_ROWS];
    unsigned lines;                /* damaged lines */
    unsigned unnamed;              /* damaged lines naming no channel */
};
/* Round 5: FEED.TXT, the last feed the kernel accepted (of any channel). */
struct stored_feed {
    bool present;                  /* it exists, or could not be opened for another reason than its absence */
    int error;                     /* a read error other than its absence (0: none) */
    bool trusted;                  /* it parses as a feed and its bytes are authentic: a readable row of the
                                    * list holds its SHA-256, or FEED.SIG verifies with the built-in key */
    char channel[UPDATE_FEED_CHANNEL_MAX + 1];
    uint32_t sequence;
    char sha256[UPDATE_HEX];
    const char *text; size_t n;    /* its bytes, in feed_buf after the domain prefix (trusted only) */
};
enum list_source { LIST_NONE, LIST_TXT, LIST_NEW };
struct cache_work {
    struct vfs_table *t; unsigned drive;
    char a[FS_PATH_BYTES], b[FS_PATH_BYTES], c[FS_PATH_BYTES];
    uint8_t buffer[CACHE_CHUNK];
    char text[SEQUENCE_TEXT];      /* small files; FEEDSEQ.TXT as written */
    char raw[SEQUENCE_TEXT];       /* round 4: FEEDSEQ.TXT as read (damaged lines are kept from it) */
    size_t raw_n;
    enum list_source list;         /* round 5: which file read_sequences read */
    struct sequence_damage damage; /* round 3: set by read_sequences */
    struct stored_feed feed;       /* round 5: set by read_stored_feed */
    uint8_t *feed_buf;             /* the domain prefix and FEED.TXT (FEED_BUF bytes), allocated on demand */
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
#define FEED_BUF (UPDATE_FEED_DOMAIN_BYTES + UPDATE_FEED_MAX + 1u)
static void cfree(struct cache_work *w)
{
    if (w->feed_buf) fs_contig_free(w->feed_buf, FEED_BUF);
    fs_contig_free(w, sizeof(*w));
}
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
/* Up to cap bytes of a file into buf; -ENOENT when absent. */
static int cload(struct cache_work *w, const char *path, void *buf, size_t cap, size_t *n)
{
    *n = 0;
    int e = cjoin(w->a, w->drive, path);
    if (e) return e;
    int fd = vfs_open(w->t, w->a, VFS_READ, VFS_DENY_WRITE, 0);
    if (fd < 0) return cerr(fd);
    e = cerr(vfs_read(w->t, fd, buf, cap, n));
    int c = cerr(vfs_close(w->t, fd));
    return e ? e : c;
}
/* A small text file into w->text (NUL-terminated); -ENOENT when absent. */
static int cread(struct cache_work *w, const char *path, size_t *n)
{
    int e = cload(w, path, w->text, sizeof(w->text) - 1, n);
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
 * that sequence or a higher one arrives (round 4: the same sequence too, as
 * its bytes are not known; TUF 1.0.37 5.4.3.1 treats an equal version as
 * the trusted one, never as a rollback). */
#define SEQUENCE_FLOOR_ONLY "0000000000000000000000000000000000000000000000000000000000000000"
/* Round 5: the line a rewrite keeps after a list lost its rows (it names no
 * channel, so every channel without a row stays unknown until REPAIR). */
#define SEQUENCE_LOST "# rows lost: a channel without a row needs ciuki-update repair"

/* Round 4: the highest sequence the kernel has seen for each channel in this
 * boot (clean readable rows, accepted feeds, repairs; round 5: authentic
 * FEED.TXT), which is part of a channel's floor (round 5) and which REPAIR
 * recovers. Written only under the update flag (every mutating UPDATE_CACHE
 * action and STAGE's admission hold it); round 5: INFO reads it without the
 * flag, so an entry is complete before the count that publishes it
 * (release/acquire) and a sequence is one aligned 32-bit word. */
static struct { char channel[UPDATE_FEED_CHANNEL_MAX + 1]; uint32_t sequence; } seen[SEQUENCE_ROWS];
static unsigned seen_count;
static void remember(const char *channel, size_t n, uint32_t sequence)
{
    if (!update_feed_channel_ok(channel, n)) return;
    unsigned count = __atomic_load_n(&seen_count, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < count; i++)
        if (update_feed_is(channel, n, seen[i].channel)) {
            if (sequence > __atomic_load_n(&seen[i].sequence, __ATOMIC_RELAXED)) __atomic_store_n(&seen[i].sequence, sequence, __ATOMIC_RELAXED);
            return;
        }
    if (count == SEQUENCE_ROWS) return;               /* the kernel admits at most eight channels */
    update_feed_copy(seen[count].channel, sizeof(seen[count].channel), channel, n);
    __atomic_store_n(&seen[count].sequence, sequence, __ATOMIC_RELAXED);
    __atomic_store_n(&seen_count, count + 1u, __ATOMIC_RELEASE);
}
static bool recall(const char *channel, uint32_t *sequence)
{
    unsigned count = __atomic_load_n(&seen_count, __ATOMIC_ACQUIRE);
    for (unsigned i = 0; i < count; i++)
        if (update_same(seen[i].channel, channel)) { *sequence = __atomic_load_n(&seen[i].sequence, __ATOMIC_RELAXED); return true; }
    return false;
}
void update_cache_forget(void) { __atomic_store_n(&seen_count, 0u, __ATOMIC_RELEASE); __builtin_memset(seen, 0, sizeof(seen)); }

/* One line of FEEDSEQ.TXT (p, len without its LF). */
enum line_kind { LINE_HEADER, LINE_ROW, LINE_CHANNEL, LINE_NONE };
struct sequence_line {
    const char *p; size_t len; bool terminated;
    size_t s1;                     /* the channel field's length */
    bool known; uint32_t sequence; /* the sequence field reads as a number followed by a space */
};
/* LINE_ROW: a well-formed row (still damage when it repeats a channel or is
 * a ninth); LINE_CHANNEL: a damaged line of the channel in its first field;
 * LINE_NONE: a damaged line naming no channel, including one longer than a
 * row (it may hold other channels' rows). Round 5: a damaged line names its
 * channel only with exactly the two spaces of a row; with fewer or more its
 * first field may be a channel name damaged into another one, or a row cut
 * or merged ("bet", "betax57 <hash>"), so it names none. */
static enum line_kind classify(const char *p, size_t len, bool terminated, bool first, struct sequence_line *l)
{
    l->p = p; l->len = len; l->terminated = terminated; l->known = false; l->sequence = 0;
    if (first && terminated && update_feed_is(p, len, SEQUENCE_HEADER)) return LINE_HEADER;
    size_t s1 = 0; while (s1 < len && p[s1] != ' ') s1++;
    l->s1 = s1;
    if (!update_feed_channel_ok(p, s1)) return LINE_NONE;
    unsigned spaces = 0;
    for (size_t i = 0; i < len; i++) spaces += p[i] == ' ';
    if (len > SEQUENCE_ROW_MAX || spaces != 2) return LINE_NONE;
    size_t s2 = s1 < len ? s1 + 1 : len; while (s2 < len && p[s2] != ' ') s2++;
    uint64_t seq = 0;
    if (s2 < len && update_feed_decimal(p + s1 + 1, s2 - s1 - 1, UINT32_MAX, &seq)) { l->known = true; l->sequence = (uint32_t)seq; }
    return terminated && l->known && update_feed_hex64(p + s2 + 1, len - s2 - 1) ? LINE_ROW : LINE_CHANNEL;
}
/* The next line of w->raw from *at (false at the end). readable: a row that
 * is its channel's first and among the first eight, as read_sequences takes
 * it; names[] and *named track those channels across the calls. */
static bool next_line(const struct cache_work *w, size_t *at, unsigned *line, char names[SEQUENCE_ROWS][UPDATE_FEED_CHANNEL_MAX + 1],
                      unsigned *named, struct sequence_line *l, enum line_kind *kind, bool *readable)
{
    if (*at >= w->raw_n) return false;
    size_t end = *at; while (end < w->raw_n && w->raw[end] != '\n') end++;
    bool terminated = end < w->raw_n;
    *kind = classify(w->raw + *at, end - *at, terminated, !*line, l);
    *at = terminated ? end + 1 : w->raw_n;
    ++*line;
    *readable = false;
    if (*kind == LINE_ROW && *named < SEQUENCE_ROWS) {
        bool repeated = false;
        for (unsigned i = 0; i < *named; i++) if (update_feed_is(l->p, l->s1, names[i])) repeated = true;
        if (!repeated) { update_feed_copy(names[*named], sizeof(names[*named]), l->p, l->s1); ++*named; *readable = true; }
    }
    return true;
}
static void damage_channel(struct sequence_damage *d, const struct sequence_line *l)
{
    unsigned k = 0;
    while (k < d->count && !update_feed_is(l->p, l->s1, d->ch[k].channel)) k++;
    if (k == d->count) {
        if (d->count == SEQUENCE_ROWS) { d->lossy = d->all = true; return; }
        update_feed_copy(d->ch[k].channel, sizeof(d->ch[k].channel), l->p, l->s1);
        d->count++;
    }
    if (!l->known) d->ch[k].unknown = true;
    else if (l->sequence > d->ch[k].floor) d->ch[k].floor = l->sequence;
}
/* The readable rows into rows[], their number into *count_out, the list's
 * bytes into w->raw and what any damaged line leaves into w->damage. Only a
 * list that does not exist is empty: any other read error is returned
 * (round 2: an I/O error must never lower the sequence floor), and the
 * caller refuses. Round 3: a line that cannot be parsed is not skipped. The
 * kernel writes exactly one header comment, then at most eight LF-terminated
 * rows with distinct channels; anything else (a NUL byte, another comment,
 * an unterminated, duplicate or ninth row, a list too long to be one the
 * kernel wrote) is damage. remember (the mutating callers, under the update
 * flag): the sequences read go into the boot memory. */
static int read_sequences(struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count_out, bool remember_rows)
{
    size_t n = 0;
    *count_out = 0; w->raw_n = 0; w->list = LIST_NONE;
    __builtin_memset(&w->damage, 0, sizeof(w->damage));
    /* A cut between the delete of the old list and the rename of the new one
     * leaves only FEEDSEQ.NEW, complete (written and committed first). */
    int e = cread(w, UPDATE_FEED_SEQUENCES, &n);
    if (!e) w->list = LIST_TXT;
    if (e == -FS_ENOENT) { e = cread(w, UPDATE_FEED_SEQUENCES_NEW, &n); if (!e) w->list = LIST_NEW; }
    if (e == -FS_ENOENT) return 0;                     /* round 5: read_state decides whether that is damage */
    if (e) return e;
    __builtin_memcpy(w->raw, w->text, n); w->raw_n = n;
    struct sequence_damage *d = &w->damage;
    /* Longer than any list the kernel writes: what follows the first 1023
     * bytes is unknown, so no channel's floor is known until REPAIR. */
    if (n >= SEQUENCE_TEXT - 1) { d->lossy = d->all = true; d->lines++; }
    char names[SEQUENCE_ROWS][UPDATE_FEED_CHANNEL_MAX + 1];
    unsigned named = 0, line = 0, count = 0; size_t at = 0;
    struct sequence_line l; enum line_kind kind; bool readable;
    while (next_line(w, &at, &line, names, &named, &l, &kind, &readable)) {
        if (kind == LINE_HEADER) continue;
        if (readable) {
            update_feed_copy(rows[count].channel, sizeof(rows[count].channel), l.p, l.s1);
            rows[count].sequence = l.sequence;
            update_feed_copy(rows[count].sha256, sizeof(rows[count].sha256), l.p + l.len - 64, 64);
            count++;
            continue;
        }
        d->lines++;
        if (kind == LINE_NONE) { d->all = true; d->unnamed++; }
        else damage_channel(d, &l);
    }
    *count_out = count;
    /* Only what the list shows cleanly is remembered: the readable row of a
     * channel without damaged lines, in a list the kernel could have written
     * (a damaged channel's lines may hide its real sequence). */
    if (remember_rows && !d->lossy)
        for (unsigned i = 0; i < count; i++) {
            bool clean = true;
            for (unsigned k = 0; k < d->count; k++) if (update_same(d->ch[k].channel, rows[i].channel)) clean = false;
            if (clean) remember(rows[i].channel, update_slen(rows[i].channel), rows[i].sequence);
        }
    return 0;
}
/* Round 5 (14.14): FEED.TXT into w->feed. It counts for a channel's floor
 * only when it parses as a feed and its bytes are authentic: a readable row
 * of the list holds its SHA-256 (the kernel wrote that row after verifying
 * the feed), or FEED.SIG verifies over the domain prefix and the text with
 * the built-in update key. TUF 1.0.37 keeps the trusted version in the
 * persisted signed metadata itself (5.4.5 persists timestamp.json; 5.4.3.1
 * compares with "the trusted timestamp metadata file"), so the stored feed
 * is a floor the list cannot lower. Only an allocation failure is returned;
 * a read error leaves it present and not trusted (feed.error). */
static int read_stored_feed(struct cache_work *w, const struct sequence_row *rows, unsigned count)
{
    struct stored_feed *f = &w->feed;
    __builtin_memset(f, 0, sizeof(*f));
    if (!w->feed_buf && !(w->feed_buf = fs_contig_alloc(FEED_BUF))) return -FS_ENOMEM;
    char *text = (char *)w->feed_buf + UPDATE_FEED_DOMAIN_BYTES;
    size_t n = 0;
    int e = cload(w, UPDATE_FEED_TEXT, text, UPDATE_FEED_MAX + 1u, &n);
    if (e == -FS_ENOENT) return 0;
    f->present = true;
    if (e) { f->error = e; return 0; }
    struct update_feed_header h;
    if (!n || n > UPDATE_FEED_MAX || !update_feed_parse(text, n, &h, 0, 0, 0)) return 0;
    uint8_t digest[32]; char hex[UPDATE_HEX];
    sha256(text, n, digest); (void)update_hex(digest, 32, hex, sizeof(hex));
    bool authentic = false;
    for (unsigned i = 0; i < count && !authentic; i++) authentic = update_same(rows[i].sha256, hex);
    if (!authentic) {
        uint8_t sig[UPDATE_SIGNATURE_MAX]; size_t sl = 0;
        if (!cload(w, UPDATE_FEED_SIGNATURE, sig, sizeof(sig), &sl) && sl) {
            __builtin_memcpy(w->feed_buf, UPDATE_FEED_DOMAIN, UPDATE_FEED_DOMAIN_BYTES);
            authentic = !update_verify_signature(w->feed_buf, UPDATE_FEED_DOMAIN_BYTES + n, sig, sl);
        }
    }
    if (!authentic) return 0;
    f->trusted = true;
    update_feed_copy(f->channel, sizeof(f->channel), h.channel, update_slen(h.channel));
    f->sequence = h.sequence;
    update_feed_copy(f->sha256, sizeof(f->sha256), hex, 64);
    f->text = text; f->n = n;
    return 0;
}
/* Round 5: the list (read_sequences), then FEED.TXT. The kernel writes the
 * list before FEED.TXT, and every list it writes has a row; so a list with
 * no line but its header (FEEDSEQ.TXT empty or truncated to the header, or
 * such a FEEDSEQ.NEW next to a FEED.TXT: a first list cut short leaves an
 * empty FEEDSEQ.NEW and no FEED.TXT), or a missing list next to a FEED.TXT,
 * has lost its rows: no channel's floor is known from it (a damaged line
 * of its own, or one naming no channel, already says what it can).
 * remember_rows: the mutating callers also put an authentic FEED.TXT into
 * the boot memory. */
static int read_state(struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count, bool remember_rows)
{
    int e = read_sequences(w, rows, count, remember_rows);
    if (!e) e = read_stored_feed(w, rows, *count);
    if (e) return e;
    if (!*count && !w->damage.lines && (w->list == LIST_TXT || w->feed.present)) {
        w->damage.lost = w->damage.all = true; w->damage.lines++;
    }
    if (remember_rows && w->feed.trusted) remember(w->feed.channel, update_slen(w->feed.channel), w->feed.sequence);
    return 0;
}
/* What the list, the boot memory and FEED.TXT say about one channel. */
struct channel_view {
    int row;                       /* its readable row in rows[], -1 none */
    int damaged;                   /* its entry in w->damage.ch[], -1 none */
    bool record_unknown;           /* the list alone cannot give its floor */
    bool other;                    /* round 5: the boot memory or an authentic FEED.TXT of the channel gives a floor */
    bool unknown;                  /* its floor cannot be known: refused until REPAIR */
    bool row_at_floor;             /* its readable row holds the floor with a feed's SHA-256 */
    bool feed_at_floor;            /* round 5: FEED.TXT is its authentic feed at the floor */
    bool repair;                   /* round 5: the list needs REPAIR for it (damaged or lost lines, a row behind the floor) */
    uint32_t record_floor;         /* what its own lines show */
    uint32_t floor;                /* the lowest sequence FEED accepts */
    const char *source;            /* where the floor comes from: record, boot or feed */
};
static void channel_view(const struct cache_work *w, const struct sequence_row *rows, unsigned count, const char *channel,
                         struct channel_view *v)
{
    const struct sequence_damage *d = &w->damage;
    __builtin_memset(v, 0, sizeof(*v));
    v->row = v->damaged = -1; v->source = "record";
    for (unsigned i = 0; i < count; i++) if (update_same(rows[i].channel, channel)) v->row = (int)i;
    for (unsigned k = 0; k < d->count; k++) if (update_same(d->ch[k].channel, channel)) v->damaged = (int)k;
    if (v->row >= 0) v->record_floor = rows[v->row].sequence;
    if (v->damaged >= 0) {
        if (d->ch[v->damaged].floor > v->record_floor) v->record_floor = d->ch[v->damaged].floor;
        if (d->ch[v->damaged].unknown) v->record_unknown = true;
    }
    /* A line naming no channel (or lost rows) may have been this channel's only row. */
    if (d->lossy || (d->all && v->row < 0 && v->damaged < 0)) v->record_unknown = true;
    /* Round 5 (finding 1a): the highest of the record, the boot memory and
     * an authentic FEED.TXT of this channel. */
    v->floor = v->record_floor;
    uint32_t boot = 0;
    if (recall(channel, &boot)) { v->other = true; if (boot > v->floor) { v->floor = boot; v->source = "boot"; } }
    const struct stored_feed *f = &w->feed;
    bool mine = f->trusted && update_same(f->channel, channel);
    if (mine) { v->other = true; if (f->sequence > v->floor) { v->floor = f->sequence; v->source = "feed"; } }
    v->unknown = v->record_unknown && !v->other;
    v->row_at_floor = v->row >= 0 && rows[v->row].sequence == v->floor && !update_same(rows[v->row].sha256, SEQUENCE_FLOOR_ONLY);
    v->feed_at_floor = mine && f->sequence == v->floor;
    v->repair = v->damaged >= 0 || v->record_unknown || d->all || d->lossy || v->floor > v->record_floor;
}
/* The list to write into w->text: the header, rows[] (the caller's final
 * rows), then the damaged lines of w->raw kept as they are (round 4:
 * another channel's damage is never rewritten with a borrowed sequence),
 * except the lines of channel drop, lines naming no channel when drop_none,
 * and every damaged line when compact. Round 5: a list that lost its rows
 * keeps saying so (SEQUENCE_LOST, a line naming no channel, right after the
 * rows) until a REPAIR removes lines naming no channel. -FS_EIO when the
 * result would be longer than a list the kernel reads back whole. */
static int compose_sequences(struct cache_work *w, const struct sequence_row *rows, unsigned count, const char *drop,
                             bool drop_none, bool compact, size_t *out)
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
    if (w->damage.lost && !drop_none) at = cput(w->text, at, sizeof(w->text), SEQUENCE_LOST "\n");
    char names[SEQUENCE_ROWS][UPDATE_FEED_CHANNEL_MAX + 1];
    unsigned named = 0, line = 0; size_t from = 0;
    struct sequence_line l; enum line_kind kind; bool readable;
    while (!compact && next_line(w, &from, &line, names, &named, &l, &kind, &readable)) {
        if (kind == LINE_HEADER || readable) continue;             /* rows[] holds the readable rows */
        if (kind == LINE_NONE ? drop_none : drop && update_feed_is(l.p, l.s1, drop)) continue;
        size_t bytes = l.len + (l.terminated ? 1u : 0u);
        if (at + bytes > SEQUENCE_TEXT - 2) return -FS_EIO;
        __builtin_memcpy(w->text + at, l.p, bytes);
        at += bytes;
    }
    if (at > SEQUENCE_TEXT - 2) return -FS_EIO;
    w->text[at] = 0;
    *out = at;
    return 0;
}
/* Publish w->text (n bytes) as the list: FEEDSEQ.NEW, then renamed. */
static int write_sequences(struct cache_work *w, size_t n)
{
    int e = cwrite(w, UPDATE_FEED_SEQUENCES_NEW, w->text, n);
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
    s->sequence = 0; s->channel[0] = 0; s->damaged = s->floor_unknown = false;
    /* INFO reports no sequence; FEED refuses. Round 5: and says the floor is unknown. */
    if (read_state(w, rows, &count, false)) { s->floor_unknown = true; return; }
    /* "": the first row's channel (round 5: else the authentic FEED.TXT's) */
    const char *c = channel && channel[0] ? channel : count ? rows[0].channel : w->feed.trusted ? w->feed.channel : 0;
    if (!c) return;
    /* Round 4: a damaged channel reports its own floor, never another channel's; round 5: the highest of its record,
     * the boot memory and its authentic FEED.TXT, and whether REPAIR has work (damaged) or needs a sequence (unknown). */
    struct channel_view v; channel_view(w, rows, count, c, &v);
    s->sequence = v.floor; s->damaged = v.repair; s->floor_unknown = v.unknown;
    if (v.row >= 0 || !(channel && channel[0])) update_feed_copy(s->channel, sizeof(s->channel), c, update_slen(c));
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
 * does not offer it. Round 4: -EIO only while the channel's floor is
 * unknown (REPAIR); a channel whose floor is known but whose row does not
 * hold it with a SHA-256 (a damaged hash, a higher damaged line, a
 * floor-only row; round 5: a row behind the boot memory or FEED.TXT, or no
 * row) has no accepted feed until the next one (-ENOENT). */
static int offered(struct cache_work *w, const char *channel, const char *sha, uint32_t size, const char *name, char reason[96])
{
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0;
    int e = read_state(w, rows, &count, true);
    if (e) { csay(reason, "the record of accepted feeds could not be read"); return e; }
    struct channel_view v; channel_view(w, rows, count, channel, &v);
    if (v.unknown) { csay(reason, "the record of accepted feeds is damaged; an administrator must repair it"); return -FS_EIO; }
    if (!v.row_at_floor) { csay(reason, "no update feed has been accepted for this channel"); return -FS_ENOENT; }
    if (w->feed.error) { csay(reason, "the accepted feed could not be read"); return w->feed.error; }
    /* FEED.TXT is the last feed of any channel; only the one this channel's
     * row names is its accepted feed (round 5: the row is written first, so
     * a cut between the two writes leaves an older FEED.TXT until the next
     * check). */
    const struct stored_feed *f = &w->feed;
    if (!f->trusted || !update_same(f->sha256, rows[v.row].sha256) || !update_same(f->channel, channel)) {
        csay(reason, "no update feed has been accepted for this channel"); return -FS_ENOENT;
    }
    e = local_identity(w);
    if (!e && !update_feed_offer(f->text, f->n, w->identity, w->dos, sha, size, name, &w->header, &w->record)) {
        csay(reason, "the update feed does not offer this package to this computer"); e = -FS_ESTALE_LOCAL;
    }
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

/* rows[] with channel c's row set to (seq, sha), added when absent; false
 * when it would be a ninth channel. */
static bool set_row(struct sequence_row rows[SEQUENCE_ROWS], unsigned *count, const char *c, uint32_t seq, const char *sha)
{
    unsigned n = *count, at = n;
    for (unsigned i = 0; i < n; i++) if (update_same(rows[i].channel, c)) at = i;
    if (at == n) {
        if (n == SEQUENCE_ROWS) return false;
        update_feed_copy(rows[at].channel, sizeof(rows[at].channel), c, update_slen(c));
        n++;
    }
    rows[at].sequence = seq;
    update_feed_copy(rows[at].sha256, sizeof(rows[at].sha256), sha, 64);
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
    unsigned count = 0;
    e = read_state(w, rows, &count, true);
    if (e) { csay(reason, "the record of accepted feeds could not be read"); cfree(w); return e; }
    /* Round 4: the channel's own floor (TUF 1.0.37 5.4.3.1: never lower than
     * the trusted version); round 5: the highest of its record, the boot
     * memory and its authentic FEED.TXT. An unknown floor waits for REPAIR;
     * a floor whose feed bytes are known (its row's SHA-256, or FEED.TXT at
     * the floor) refuses other bytes at that sequence; one whose bytes are
     * not known (a damaged hash, a floor-only row) accepts that sequence
     * again, the only feed the publisher signs with it. */
    struct channel_view v; channel_view(w, rows, count, h.channel, &v);
    bool damaged = v.repair;
    bool same_bytes = (v.row_at_floor && update_same(rows[v.row].sha256, hex)) || (v.feed_at_floor && update_same(w->feed.sha256, hex));
    if (v.unknown) { csay(reason, "the record of accepted feeds is damaged; an administrator must repair it"); e = -FS_EIO; }
    else if (h.sequence < v.floor) { csay(reason, "the feed is older than one already accepted"); e = -FS_ESTALE_LOCAL; }
    else if (h.sequence == v.floor && (v.row_at_floor || v.feed_at_floor) && !same_bytes) {
        csay(reason, "a different feed has the same sequence"); e = -FS_ESTALE_LOCAL;
    }
    bool rewrite = !e && (v.damaged >= 0 || v.row < 0 || rows[v.row].sequence != h.sequence || !update_same(rows[v.row].sha256, hex));
    size_t list = 0;
    if (rewrite && !set_row(rows, &count, h.channel, h.sequence, hex)) { csay(reason, "too many update channels"); e = -FS_EINVAL; }
    /* The channel's own damaged lines go; every other damaged line stays as
     * it is (round 5: and lost rows leave SEQUENCE_LOST). */
    else if (rewrite && compose_sequences(w, rows, count, h.channel, false, false, &list)) {
        csay(reason, "the record of accepted feeds is damaged; an administrator must repair it"); e = -FS_EIO;
    }
    /* Round 5: the sequence record first, published by rename, then the
     * accepted feed (its time stamp is the last successful check, as the
     * Critical Update Notification tool's registry time record) and its
     * signature: a cut leaves the new floor with the older FEED.TXT (no
     * accepted feed until the next check), never a FEED.TXT without a list
     * (TUF 1.0.37 5.4.5: the new metadata is persisted after its checks). */
    if (!e) e = cmkdir(w, UPDATE_DIR);
    if (!e && rewrite) e = write_sequences(w, list);
    if (!e) e = cwrite(w, UPDATE_FEED_TEXT, feed, n);
    if (!e) e = cwrite(w, UPDATE_FEED_SIGNATURE, sig, sig_len);
    if (!e) e = cerr(vfs_flush_drive(w->t, w->drive));
    if (!e) { csay(reason, "feed accepted"); if (sequence) *sequence = h.sequence; remember(h.channel, update_slen(h.channel), h.sequence); }
    else if (reason && !reason[0]) csay(reason, "the feed could not be recorded");
    if (klog) klog("[update] feed channel=%s sequence=%u result=%d%s", h.channel, h.sequence, e,
                   v.unknown ? " record=unknown" : damaged ? " record=damaged" : "");
    cfree(w);
    return e;
}

/* Round 5: a row for a channel the boot memory or an authentic FEED.TXT
 * knows and the list has no line of: at the highest of the two, with
 * FEED.TXT's SHA-256 when FEED.TXT is that channel's feed at that floor (the
 * row the accepted feed wrote), else floor-only. false: no room. */
static bool restore_row(const struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count, const char *c)
{
    for (unsigned r = 0; r < *count; r++) if (update_same(rows[r].channel, c)) return true;
    for (unsigned k = 0; k < w->damage.count; k++) if (update_same(w->damage.ch[k].channel, c)) return true;
    uint32_t floor = 0, boot = 0;
    bool known = recall(c, &boot);
    if (known) floor = boot;
    const struct stored_feed *f = &w->feed;
    bool mine = f->trusted && update_same(f->channel, c);
    if (mine && f->sequence > floor) floor = f->sequence;
    if (!known && !mine) return true;
    return set_row(rows, count, c, floor, mine && f->sequence == floor ? f->sha256 : SEQUENCE_FLOOR_ONLY);
}
/* Rounds 4-5 (14.13, 14.14): an administrator's repair of a damaged
 * FEEDSEQ.TXT for one channel (op UPDATE_CACHE REPAIR; "" is the configured
 * channel). The channel's row is written at its recovered floor: the
 * highest of its own readable row and damaged lines, the boot memory (the
 * highest sequence the kernel saw for it in this boot) and an authentic
 * FEED.TXT of the channel (round 5), so a repair after a restart needs no
 * sequence whenever FEED.TXT is the channel's. The row holds FEED.TXT's
 * SHA-256 when FEED.TXT is the channel's feed at that floor (the row its
 * acceptance wrote), else 64 zeros (floor-only). Round 5: the
 * administrator's sequence (given, 0: none) is used only when none of these
 * is known, and never raises a known floor; with none known and none given
 * the repair is refused (EINVAL) and the administrator must give it. A
 * readable row that already holds the floor with its SHA-256 is kept. Lines
 * that name no channel (and lost rows) are removed only when the repair is
 * for the configured channel or the configured channel's floor is known
 * without them (its own lines, the boot memory or FEED.TXT; round 5):
 * otherwise EINVAL, "repair the configured channel first". The channels the
 * boot memory or FEED.TXT knows that then have no line get a row back, and
 * the reason says that other channels may have lost their record; other
 * channels' damaged lines stay as they are, or, when the list cannot hold
 * them (one longer than the kernel writes, more than eight damaged
 * channels), become floor-only rows at their known floors, the others
 * counted as lost. A channel whose record is not damaged is left as it is. */
int update_cache_repair(struct vfs_table *t, unsigned drive, const char *channel, uint32_t given, char reason[96])
{
    if (reason) reason[0] = 0;
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    char c[UPDATE_FEED_CHANNEL_MAX + 1]; c[0] = 0;
    /* The configured channel (w->channel): the default target, and round 5's
     * condition for removing lines that name no channel. */
    int ce = configured_channel(w), e = 0;
    if (channel && channel[0]) update_feed_copy(c, sizeof(c), channel, update_slen(channel));
    else if ((e = ce)) csay(reason, "the update settings could not be read");
    else update_feed_copy(c, sizeof(c), w->channel, update_slen(w->channel));
    if (!e && (!update_feed_channel_ok(c, update_slen(c)) || (channel && update_slen(channel) > UPDATE_FEED_CHANNEL_MAX))) {
        csay(reason, "not an update channel name"); e = -FS_EINVAL;
    }
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0, lost = 0, lines = 0;
    const char *source = "-";
    uint32_t floor = 0;
    bool work = false;
    if (!e && (e = read_state(w, rows, &count, true))) csay(reason, "the record of accepted feeds could not be read");
    const struct sequence_damage *d = &w->damage;
    struct channel_view v; __builtin_memset(&v, 0, sizeof(v));
    if (!e) {
        lines = d->lines;
        channel_view(w, rows, count, c, &v);
        work = v.repair;
        if (!work) csay(reason, "the record of accepted feeds is not damaged for this channel");
    }
    if (!e && work) {
        floor = v.floor; source = v.source;
        /* A clean readable row of its own is known even in a list too long to keep. */
        bool known = !v.unknown || (v.row >= 0 && v.damaged < 0);
        if (!known && given) { if (given > floor) floor = given; source = "given"; known = true; }
        if (!known) { csay(reason, "the last feed sequence of this channel is unknown; an administrator must give it"); e = -FS_EINVAL; }
    }
    /* Round 5 (finding 2): lines naming no channel may hold the configured
     * channel's row; they go only when that channel keeps a known floor. */
    bool drops = d->all || d->lossy;
    if (!e && work && drops && (ce || !update_same(c, w->channel))) {
        struct channel_view cv; channel_view(w, rows, count, w->channel, &cv);
        bool own = (cv.row >= 0 && cv.damaged < 0) || (cv.damaged >= 0 && !d->ch[cv.damaged].unknown);
        if (ce || !(own || cv.other)) {
            csay(reason, "repair the record for the configured update channel first"); e = -FS_EINVAL;
        }
    }
    if (!e && work) {
        bool keep = v.row >= 0 && rows[v.row].sequence == floor && !update_same(rows[v.row].sha256, SEQUENCE_FLOOR_ONLY);
        const struct stored_feed *f = &w->feed;
        const char *sha = f->trusted && update_same(f->channel, c) && f->sequence == floor ? f->sha256 : SEQUENCE_FLOOR_ONLY;
        if (!keep && !set_row(rows, &count, c, floor, sha)) { csay(reason, "too many update channels"); e = -FS_EINVAL; }
    }
    /* What the removed lines naming no channel may have held: the channels
     * the boot memory or FEED.TXT knows keep that floor. */
    if (!e && work && drops) {
        unsigned known = __atomic_load_n(&seen_count, __ATOMIC_ACQUIRE);
        for (unsigned i = 0; i < known; i++) if (!restore_row(w, rows, &count, seen[i].channel)) lost++;
        if (w->feed.trusted && !restore_row(w, rows, &count, w->feed.channel)) lost++;
    }
    size_t list = 0;
    if (!e && work && (d->lossy || compose_sequences(w, rows, count, c, true, false, &list))) {
        /* The other channels' damaged lines cannot be kept: each becomes a
         * floor-only row at its known floor (its readable sequence, the boot
         * memory or FEED.TXT); a channel with none, or without room, is lost. */
        for (unsigned k = 0; k < d->count; k++) {
            const struct damaged_channel *ch = &d->ch[k];
            if (update_same(ch->channel, c)) continue;
            struct channel_view o; channel_view(w, rows, count, ch->channel, &o);
            uint32_t at = ch->floor, boot = 0;
            bool ok = !ch->unknown;
            if (recall(ch->channel, &boot)) { if (boot > at) at = boot; ok = true; }
            if (w->feed.trusted && update_same(w->feed.channel, ch->channel)) { if (w->feed.sequence > at) at = w->feed.sequence; ok = true; }
            if (o.row >= 0 && rows[o.row].sequence >= at && ok) continue;    /* its readable row holds it */
            if (!ok || !set_row(rows, &count, ch->channel, at, SEQUENCE_FLOOR_ONLY)) lost++;
        }
        if (d->lossy) lost++;                          /* what the list held past what the kernel reads */
        e = compose_sequences(w, rows, count, c, true, true, &list);
        if (e) csay(reason, "the record of accepted feeds could not be rewritten");
    }
    if (!e && work) e = cmkdir(w, UPDATE_DIR);
    if (!e && work) e = write_sequences(w, list);
    if (!e && work) {
        remember(c, update_slen(c), floor);
        /* A removed line naming no channel (or lost rows) may have held the
         * row of a channel this boot never saw: say so, it cannot be known. */
        csay(reason, lost ? "the record of accepted feeds was repaired; other channels lost their record"
                     : d->unnamed || d->lost ? "the record of accepted feeds was repaired; other channels may have lost their record"
                     : "the record of accepted feeds was repaired");
    } else if (e && reason && !reason[0]) csay(reason, "the record of accepted feeds could not be rewritten");
    if (klog) klog("[update] cache repair channel=%s sequence=%u source=%s rows=%u dropped=%u lost=%u result=%d",
                   c[0] ? c : "-", floor, source, count, work ? lines : 0u, lost, e);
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
 * to this computer; round 4: and that feed has not expired by the kernel's
 * clock (now_utc, < 0 when not valid). Nothing is changed here. */
int update_cache_admit(struct vfs_table *t, unsigned drive, const char *channel, const char *expected, int64_t now_utc,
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
        /* Round 4: no accepted feed (a damaged record's next check restores
         * it) is a package no feed offers now, not a missing download. */
        else if (e == -FS_ENOENT) { csay(reason, "no accepted update feed offers the download now; check for updates again"); e = -FS_ESTALE_LOCAL; }
    }
    /* Round 4 (finding 4): the accepted feed's expiry by the kernel's clock
     * when it is valid, as FEED checks it (TUF 1.0.37 5.4.4): an expired
     * feed no longer vouches for its packages. */
    if (!e && now_utc >= 0) {
        char now[UPDATE_FEED_TIME_BYTES + 1];
        update_feed_utc_text(now_utc, now);
        if (update_feed_time_cmp(now, w->header.expires) >= 0) {
            csay(reason, "the accepted update feed has expired; check for updates again"); e = -FS_ESTALE_LOCAL;
        }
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
