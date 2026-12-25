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
 * Round 6 (14.15): every row carries a check (version 2 of the record, D7),
 * so a damaged row names no channel and its numbers are never a floor; the
 * header counts the rows; a row that holds the authentic FEED.TXT's SHA-256
 * with another channel or sequence is damage of FEED.TXT's channel at its
 * sequence; an administrator's RESET sets a channel's floor to exactly a
 * given number; FEED.SIG or the cache's PACKAGE.INF also prove that a lost
 * record had rows; FEED.TXT and FEED.SIG are written as .NEW and renamed;
 * another program's sharing mode or lock is EBUSY ("try again later"); the
 * SHA-256 of a FEED.TXT verified in this boot is remembered.
 * Round 7 (14.16): a read-only bit on an update file (damage: only SYSTEM
 * writes the folder, and no unprivileged program can open its files, which
 * are POLICY_SECRET) is cleared and the write retried, or reported as EIO
 * "an update file is damaged", never as "try again later"; an entry that
 * cannot be a file (the directory bit) is EIO with "run ScanDisk"; RESET
 * takes an unreadable record as a lost one; a failed signature check of
 * FEED.TXT is remembered for the boot like a verified one, and FEEDSIG.NEW
 * is tried when FEED.SIG does not verify; READ gives the caller the bytes of
 * FEED.TXT, APPLIED.TXT or BASE.TXT.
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
#define SEQUENCE_TEXT 2048u        /* round 6: FEEDSEQ.TXT as read and written (eight checked rows and kept lines) */
#define SEQUENCE_V1_TEXT 1024u     /* round 5's record (version 1) was read and written within 1023 bytes */
#define SEQUENCE_ROW_MAX_V1 107u   /* a version 1 row without its LF: channel (31), sequence (10), sha256 (64), two spaces */
#define SEQUENCE_ROW_MAX 116u      /* round 6: and the check (8), three spaces */
#define BUSY_TEXT "another program is using the update files; try again later"
/* Round 7 (finding 2): the words for a damaged update file. */
#define DAMAGED_TEXT "an update file is damaged and could not be repaired; run ScanDisk on drive C:"
#define DAMAGED_ENTRY_TEXT "an update file is damaged (a folder entry); an administrator must run ScanDisk on drive C:"

/* Round 4 (14.13): what the damaged lines of FEEDSEQ.TXT leave, channel by
 * channel; a channel's floor never comes from another channel's row. In a
 * version 1 record (round 5) a damaged line whose first field is a channel
 * name (no longer than a row, exactly two spaces) belongs to that channel:
 * when its sequence field reads as a number followed by a space, that number
 * is the channel's floor (a damaged SHA-256 alone keeps it); otherwise the
 * channel's floor is unknown. Round 6: in a version 2 record only a row
 * (exactly three spaces and its check) names a channel; a row that repeats a
 * channel or is a ninth one is damage of its channel at its checked
 * sequence; every other line names no channel. A damaged line that names no
 * channel, or a record longer than any the kernel writes, leaves every
 * channel without a row of its own an unknown floor. A record with no line
 * but its header (the kernel never writes one), a missing record next to an
 * existing FEED.TXT, FEED.SIG or PACKAGE.INF (round 6), or a version 2
 * record whose rows are not the number its header gives (round 6), has lost
 * its rows and names no channel either. Such a channel's floor is still
 * known when the boot memory or an authentic FEED.TXT of the channel gives
 * it. FEED, BEGIN and STAGE refuse a channel whose floor is unknown (EIO)
 * until an administrator's REPAIR or RESET gives it one. */
struct damaged_channel {
    char channel[UPDATE_FEED_CHANNEL_MAX + 1];
    uint32_t floor;                /* the highest sequence its damaged lines show */
    bool unknown;                  /* one of its damaged lines has no readable sequence */
    bool converted;                /* round 6, upgrade_v1: a row now holds its version 1 floor; its lines go */
    bool demoted;                  /* round 6, upgrade_v1: unknown in version 1; its row is kept as a line naming no channel */
};
struct sequence_damage {
    bool all;                      /* a damaged line that names no channel, or lost rows */
    bool lossy;                    /* longer than any list the kernel writes, or a ninth damaged channel */
    bool lost;                     /* round 5: the list lost its rows (none readable, missing, or round 6: a rows= mismatch) */
    unsigned count;                /* channels with damaged lines */
    struct damaged_channel ch[SEQUENCE_ROWS];
    unsigned lines;                /* damaged lines */
    unsigned unnamed;              /* damaged lines naming no channel */
};
/* Round 5: FEED.TXT, the last feed the kernel accepted (of any channel). */
struct stored_feed {
    bool present;                  /* it exists (round 6: or its FEEDTXT.NEW alone), or could not be opened for another reason */
    int error;                     /* a read error other than its absence or a sharing conflict (0: none) */
    bool trusted;                  /* it parses as a feed and its bytes are authentic: a readable row of the
                                    * list holds its SHA-256, FEED.SIG verifies with the built-in key, or
                                    * (round 6) this boot verified the same bytes */
    char channel[UPDATE_FEED_CHANNEL_MAX + 1];
    uint32_t sequence;
    char sha256[UPDATE_HEX];
    const char *text; size_t n;    /* its bytes, in feed_buf after the domain prefix (trusted only) */
};
enum list_source { LIST_NONE, LIST_TXT, LIST_NEW };
enum { DAMAGE_NONE, DAMAGE_ATTRIBUTE, DAMAGE_ENTRY };
struct cache_work {
    struct vfs_table *t; unsigned drive;
    char a[FS_PATH_BYTES], b[FS_PATH_BYTES], c[FS_PATH_BYTES];
    char d[FS_PATH_BYTES];         /* round 7: cfault's own path (a, b and c may hold its caller's) */
    unsigned damaged;              /* round 7: DAMAGE_* seen by this action (EIO with its words) */
    uint8_t buffer[CACHE_CHUNK];
    char text[SEQUENCE_TEXT];      /* small files; FEEDSEQ.TXT as written */
    char raw[SEQUENCE_TEXT];       /* round 4: FEEDSEQ.TXT as read (damaged lines are kept from it) */
    size_t raw_n;
    enum list_source list;         /* round 5: which file read_sequences read */
    unsigned version;              /* round 6: 1 (round 5's record) or 2 (checked rows) */
    int declared;                  /* round 6: version 2 header's rows=, -1 when it does not read */
    unsigned row_line[SEQUENCE_ROWS];      /* round 6: the line of w->raw each readable row came from */
    unsigned phantom_line[SEQUENCE_ROWS];  /* round 6 (finding 1): lines of rows that hold FEED.TXT's SHA-256 wrongly */
    unsigned phantoms;
    struct sequence_damage damage; /* round 3: set by read_sequences */
    struct stored_feed feed;       /* round 5: set by read_stored_feed */
    uint8_t *feed_buf;             /* the domain prefix and FEED.TXT (FEED_BUF bytes), allocated on demand */
    /* round 2: the offer check (the identities, a feed record and its header) */
    char identity[UPDATE_HEX], dos[UPDATE_HEX], channel[UPDATE_FEED_CHANNEL_MAX + 1];
    struct update_feed_header header;
    struct update_feed_record record;
};
/* Round 6 (finding 4): the kernel's own table may do anything in
 * C:\SYSTEM\UPDATE, so EACCES from an open there is another holder's sharing
 * mode (vfs_open turns VFS_ESHARE into EACCES) and a byte-range lock refuses
 * a read with VFS_ELOCK: both are EBUSY, which passes and ends. Other
 * internal VFS states are EIO. */
static int cerr(int e)
{
    if (e >= 0) return e;
    if (e == -FS_EACCES || e == -VFS_ESHARE || e == -VFS_ECRITICAL_SHARE || e == -VFS_ELOCK) return -FS_EBUSY;
    return e < -FS_EUCLEAN ? -FS_EIO : e;
}
static void csay(char reason[96], const char *text);
/* Round 7 (finding 2): damage on drive C: (a bit flip in a directory
 * entry's attribute byte) is EIO, recorded in w->damaged for the words. */
static int cdamaged(struct cache_work *w, const char *path, unsigned kind)
{
    if (kind > w->damaged) w->damaged = kind;
    if (klog) klog("[update] cache damaged file=%s kind=%s", path, kind == DAMAGE_ENTRY ? "entry" : "attribute");
    return -FS_EIO;
}
/* Round 7 (finding 2): what refused an open, delete or rename of an update
 * file (e is the VFS's own error). Only SYSTEM writes C:\SYSTEM\UPDATE and
 * its files are POLICY_SECRET, so:
 *  - EISDIR or ENOTDIR: the entry has the directory bit where a file is (or
 *    the reverse): damage that only ScanDisk mends (EIO, DAMAGE_ENTRY);
 *  - EACCES on a write, delete or rename of a file whose read-only bit is
 *    set: damage; the bit is cleared with vfs_attrib and *retry is set (the
 *    caller tries once more), or EIO when it cannot be cleared;
 *  - any other EACCES: another holder's sharing mode (EBUSY, cerr).
 * Win32: "If the file is a read-only file, the function fails with
 * ERROR_ACCESS_DENIED"; "To delete a read-only file, first you must remove
 * the read-only attribute" (DeleteFileA, Remarks). Windows 98 removes it
 * with Attrib.exe and leaves the "directory tree structure" to ScanDisk
 * (Resource Kit, appendix B "Setup Files Overview" and chapter 10 "Using
 * ScanDisk"): the bit is cleared here, a folder entry is left to ScanDisk.
 * Round 8 (review r7 finding 5): when the entry cannot be looked at after
 * the EACCES, the stat's own error is the answer (cerr: EIO stays EIO), not
 * "try again later". The callers that write, delete or rename pass mutate
 * (finding 4: publish's rename too). */
static int cfault(struct cache_work *w, const char *path, int e, bool mutate, bool *retry)
{
    *retry = false;
    if (e == -FS_EISDIR || e == -FS_ENOTDIR) return cdamaged(w, path, DAMAGE_ENTRY);
    if (e != -FS_EACCES) return cerr(e);
    struct fat_entry ent;
    size_t n = 0; while (path[n]) n++;
    if (3 + n > FS_PATH_BYTES) return -FS_EBUSY;
    w->d[0] = (char)('A' + w->drive); w->d[1] = ':'; __builtin_memcpy(w->d + 2, path, n + 1);
    int se = vfs_stat(w->t, w->d, &ent);
    if (se) return cerr(se);
    if (ent.attr & FAT_ATTR_DIR) return cdamaged(w, path, DAMAGE_ENTRY);
    if (!mutate || !(ent.attr & FAT_ATTR_RO)) return -FS_EBUSY;
    int a = vfs_attrib(w->t, w->d, (uint8_t)(ent.attr & ~FAT_ATTR_RO));
    if (klog) klog("[update] cache read-only bit file=%s cleared=%s", path, a ? "no" : "yes");
    if (a) return cdamaged(w, path, DAMAGE_ATTRIBUTE);
    *retry = true;
    return 0;
}
/* The reason of a failed action that met damage (round 7). */
static void csay_damaged(const struct cache_work *w, char reason[96], int e)
{
    if (e == -FS_EIO && w->damaged) csay(reason, w->damaged == DAMAGE_ENTRY ? DAMAGED_ENTRY_TEXT : DAMAGED_TEXT);
}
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
/* Round 6: the words for an error, "try again later" for a sharing conflict. */
static void csay_error(char reason[96], int e, const char *text) { csay(reason, e == -FS_EBUSY ? BUSY_TEXT : text); }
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
/* Round 7: an update file opened (w->a: its path), through cfault: a
 * damaged read-only bit is cleared and the open tried once more. Writers
 * deny all, readers deny writes. A handle, or -errno. */
static int copen(struct cache_work *w, const char *path, unsigned flags)
{
    int e = cjoin(w->a, w->drive, path);
    if (e) return e;
    for (unsigned attempt = 0;; attempt++) {
        int fd = vfs_open(w->t, w->a, flags, (flags & VFS_WRITE) ? VFS_DENY_ALL : VFS_DENY_WRITE, 0);
        if (fd >= 0) return fd;
        bool again = false;
        e = cfault(w, path, fd, (flags & VFS_WRITE) != 0, &again);
        if (!again) return e;
        if (attempt) return cdamaged(w, path, DAMAGE_ATTRIBUTE);
    }
}
/* A whole file, committed (the parent folders exist). */
static int cwrite(struct cache_work *w, const char *path, const void *data, size_t n)
{
    int fd = copen(w, path, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE);
    if (fd < 0) return fd;
    size_t done = 0;
    int e = n ? cerr(vfs_write(w->t, fd, data, n, &done)) : 0;
    if (!e && done != n) e = -FS_EIO;
    if (!e) e = cerr(vfs_commit(w->t, fd));
    int c = cerr(vfs_close(w->t, fd));
    return e ? e : c;
}
/* Up to cap bytes of a file into buf; -ENOENT when absent. */
static int cload(struct cache_work *w, const char *path, void *buf, size_t cap, size_t *n)
{
    *n = 0;
    int fd = copen(w, path, VFS_READ);
    if (fd < 0) return fd;
    int e = cerr(vfs_read(w->t, fd, buf, cap, n));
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
/* Round 7: through cfault; a read-only bit is cleared and the delete tried
 * once more; an entry with the directory bit is never removed here (EIO:
 * run ScanDisk). */
static int cdelete(struct cache_work *w, const char *path)
{
    int e = cjoin(w->a, w->drive, path);
    for (unsigned attempt = 0; !e; attempt++) {
        e = vfs_delete(w->t, w->a);
        if (!e || e == -FS_ENOENT) return 0;
        bool again = false;
        e = cfault(w, path, e, true, &again);
        if (!again) return e;
        if (attempt) return cdamaged(w, path, DAMAGE_ATTRIBUTE);
    }
    return e;
}
/* Round 6: whether a file exists; any answer but "absent" counts as yes. */
static bool cexists(struct cache_work *w, const char *path)
{
    struct fat_entry e;
    if (cjoin(w->a, w->drive, path)) return true;
    return vfs_stat(w->t, w->a, &e) != -FS_ENOENT;
}
/* Round 8 (review r7 finding 4): staged renamed to final through cfault
 * as a change (mutate): a read-only bit on staged (fat_rename refuses such a
 * source with EACCES) is cleared and the rename tried once more, as
 * cdelete does; a folder entry is EIO with ScanDisk. */
static int crename(struct cache_work *w, const char *staged, const char *final)
{
    int e = cjoin(w->a, w->drive, staged);
    if (!e) e = cjoin(w->b, w->drive, final);
    for (unsigned attempt = 0; !e; attempt++) {
        e = vfs_rename(w->t, w->a, w->b);
        if (!e) return 0;
        bool again = false;
        e = cfault(w, staged, e, true, &again);
        if (!again) return e;
        if (attempt) return cdamaged(w, staged, DAMAGE_ATTRIBUTE);
    }
    return e;
}
/* Round 6 (finding 3b): a whole file published as python-tuf's
 * _persist_file does (a temporary file in the same folder, then
 * os.replace): staged is written and committed, final deleted, staged
 * renamed. A cut leaves the old file, or the complete staged one alone
 * (read in its place), never a partial final file. */
static int publish(struct cache_work *w, const char *staged, const char *final, const void *data, size_t n)
{
    int e = cwrite(w, staged, data, n);
    if (!e) e = cdelete(w, final);
    if (!e) e = crename(w, staged, final);
    return e;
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

/* ---- the accepted feeds: FEEDSEQ.TXT ----
 * Version 2 (round 6, D7): the header "# CiukiOS Update accepted feeds 2:
 * rows=<n>", then one row "channel sequence sha256 check" per channel; the
 * check is the first 4 bytes (8 lowercase hex digits) of SHA-256 over the
 * 25-byte domain prefix UPDATE_FEED_ROW_DOMAIN and "channel sequence
 * sha256". Version 1 (round 5): the header SEQUENCE_HEADER_V1 and rows
 * "channel sequence sha256", still read; the next write upgrades it. */
struct sequence_row { char channel[UPDATE_FEED_CHANNEL_MAX + 1]; uint32_t sequence; char sha256[UPDATE_HEX]; };
#define SEQUENCE_HEADER_V1 "# CiukiOS Update accepted feeds: channel sequence sha256"
#define SEQUENCE_HEADER "# CiukiOS Update accepted feeds 2: rows="
/* A row whose sha256 is 64 zeros records only a floor (round 3): no feed
 * text hashes to it, so the channel has no accepted feed until a feed with
 * that sequence or a higher one arrives (round 4: the same sequence too, as
 * its bytes are not known; TUF 1.0.37 5.4.3.1 treats an equal version as
 * the trusted one, never as a rollback). */
#define SEQUENCE_FLOOR_ONLY "0000000000000000000000000000000000000000000000000000000000000000"
/* Round 5: the line a rewrite keeps after a list lost its rows (it names no
 * channel, so every channel without a row stays unknown until REPAIR). */
#define SEQUENCE_LOST "# rows lost: a channel without a row needs ciuki-update repair"

/* Round 6: the check of a version 2 row over its first n bytes ("channel sequence sha256"). */
static void row_check(const char *row, size_t n, char out[9])
{
    struct sha256_ctx h; uint8_t digest[32];
    sha256_init(&h);
    sha256_update(&h, UPDATE_FEED_ROW_DOMAIN, UPDATE_FEED_ROW_DOMAIN_BYTES);
    sha256_update(&h, row, n);
    sha256_final(&h, digest);
    (void)update_hex(digest, 4, out, 9);
}
/* Round 6: the rows= of a version 2 header line (p, n without its LF), -1
 * when it is not one. Round 7 (review r6 nit 9): up to twice the row limit,
 * since compose_sequences counts the checked rows it keeps as damage (a
 * repeated row, a ninth channel, a row unbound from FEED.TXT) beside the
 * eight rows: eight rows and two kept rows write rows=10. */
#define SEQUENCE_ROWS_DECLARED (2u * SEQUENCE_ROWS)
static int header_rows(const char *p, size_t n)
{
    size_t k = sizeof(SEQUENCE_HEADER) - 1;
    uint64_t rows = 0;
    if (n <= k || __builtin_memcmp(p, SEQUENCE_HEADER, k) || !update_feed_decimal(p + k, n - k, SEQUENCE_ROWS_DECLARED, &rows)) return -1;
    return (int)rows;
}

/* Round 4: the highest sequence the kernel has seen for each channel in this
 * boot (clean readable rows, accepted feeds, repairs; round 5: authentic
 * FEED.TXT; round 6: RESET sets it exactly), which is part of a channel's
 * floor (round 5) and which REPAIR recovers. Written only under the update
 * flag (every UPDATE_CACHE action and STAGE's admission hold it; round 6:
 * INFO too, which still never writes it); an entry is complete before the
 * count that publishes it (release/acquire) and a sequence is one aligned
 * 32-bit word. */
static struct { char channel[UPDATE_FEED_CHANNEL_MAX + 1]; uint32_t sequence; } seen[SEQUENCE_ROWS];
static unsigned seen_count;
/* Round 6 (finding 7): the SHA-256 of a FEED.TXT this boot has found
 * authentic by its signature (FEED.SIG verified, or FEED accepted the same
 * bytes), so no action verifies the same bytes again; under the update flag. */
static char verified[UPDATE_HEX];
/* Round 7 (finding 4): the SHA-256 of a FEED.TXT whose signature files did
 * not verify in this boot, and the key of those signature files
 * (signature_key: FEED.SIG and FEEDSIG.NEW as they were), so INFO does not
 * run ECDSA again for the same bytes; under the update flag (a writer's or
 * the one reader's). */
static char rejected[UPDATE_HEX], rejected_key[UPDATE_HEX];
static void remember_as(const char *channel, size_t n, uint32_t sequence, bool exact)
{
    if (!update_feed_channel_ok(channel, n)) return;
    unsigned count = __atomic_load_n(&seen_count, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < count; i++)
        if (update_feed_is(channel, n, seen[i].channel)) {
            if (exact || sequence > __atomic_load_n(&seen[i].sequence, __ATOMIC_RELAXED)) __atomic_store_n(&seen[i].sequence, sequence, __ATOMIC_RELAXED);
            return;
        }
    if (count == SEQUENCE_ROWS) return;               /* the kernel admits at most eight channels */
    update_feed_copy(seen[count].channel, sizeof(seen[count].channel), channel, n);
    __atomic_store_n(&seen[count].sequence, sequence, __ATOMIC_RELAXED);
    __atomic_store_n(&seen_count, count + 1u, __ATOMIC_RELEASE);
}
static void remember(const char *channel, size_t n, uint32_t sequence) { remember_as(channel, n, sequence, false); }
static bool recall(const char *channel, uint32_t *sequence)
{
    unsigned count = __atomic_load_n(&seen_count, __ATOMIC_ACQUIRE);
    for (unsigned i = 0; i < count; i++)
        if (update_same(seen[i].channel, channel)) { *sequence = __atomic_load_n(&seen[i].sequence, __ATOMIC_RELAXED); return true; }
    return false;
}
void update_cache_forget(void)
{
    __atomic_store_n(&seen_count, 0u, __ATOMIC_RELEASE); __builtin_memset(seen, 0, sizeof(seen));
    verified[0] = 0; rejected[0] = rejected_key[0] = 0;
}

/* One line of FEEDSEQ.TXT (p, len without its LF). */
enum line_kind { LINE_HEADER, LINE_ROW, LINE_CHANNEL, LINE_NONE };
struct sequence_line {
    const char *p; size_t len; bool terminated;
    size_t s1;                     /* the channel field's length */
    bool known; uint32_t sequence; /* the sequence field reads as a number followed by a space */
    const char *sha;               /* LINE_ROW: its 64 hex digits */
};
/* LINE_ROW: a well-formed row (still damage when it repeats a channel or is
 * a ninth); LINE_CHANNEL: a damaged line of the channel in its first field
 * (version 1 only); LINE_NONE: a damaged line naming no channel, including
 * one longer than a row (it may hold other channels' rows). Round 5: in
 * version 1 a damaged line names its channel only with exactly the two
 * spaces of a row; with fewer or more its first field may be a channel name
 * damaged into another one, or a row cut or merged ("bet", "betax57
 * <hash>"), so it names none. Round 6 (D7): in version 2 a line is a row
 * only with exactly three spaces, an LF and the check of its first three
 * fields; every other line names no channel, whatever its fields read. */
static enum line_kind classify(const struct cache_work *w, const char *p, size_t len, bool terminated, bool first,
                               struct sequence_line *l)
{
    l->p = p; l->len = len; l->terminated = terminated; l->known = false; l->sequence = 0; l->sha = 0;
    if (first && terminated && (w->version == 1 ? update_feed_is(p, len, SEQUENCE_HEADER_V1) : header_rows(p, len) >= 0)) return LINE_HEADER;
    size_t s1 = 0; while (s1 < len && p[s1] != ' ') s1++;
    l->s1 = s1;
    if (!update_feed_channel_ok(p, s1)) return LINE_NONE;
    unsigned spaces = 0;
    for (size_t i = 0; i < len; i++) spaces += p[i] == ' ';
    size_t s2 = s1 < len ? s1 + 1 : len; while (s2 < len && p[s2] != ' ') s2++;
    uint64_t seq = 0;
    bool number = s2 < len && update_feed_decimal(p + s1 + 1, s2 - s1 - 1, UINT32_MAX, &seq);
    if (w->version == 1) {
        if (len > SEQUENCE_ROW_MAX_V1 || spaces != 2) return LINE_NONE;
        if (number) { l->known = true; l->sequence = (uint32_t)seq; }
        if (!(terminated && l->known && update_feed_hex64(p + s2 + 1, len - s2 - 1))) return LINE_CHANNEL;
        l->sha = p + s2 + 1;
        return LINE_ROW;
    }
    if (len > SEQUENCE_ROW_MAX || spaces != 3 || !terminated || !number) return LINE_NONE;
    size_t s3 = s2 + 1 + 64;
    if (s3 + 9 != len || p[s3] != ' ' || !update_feed_hex64(p + s2 + 1, 64)) return LINE_NONE;
    char check[9]; row_check(p, s3, check);
    if (__builtin_memcmp(p + s3 + 1, check, 8)) return LINE_NONE;
    l->known = true; l->sequence = (uint32_t)seq; l->sha = p + s2 + 1;
    return LINE_ROW;
}
/* The next line of w->raw from *at (false at the end); *line counts the
 * lines (the current one is *line - 1 after the call). readable: a row that
 * is its channel's first and among the first eight, as read_sequences takes
 * it; names[] and *named track those channels across the calls. */
static bool next_line(const struct cache_work *w, size_t *at, unsigned *line, char names[SEQUENCE_ROWS][UPDATE_FEED_CHANNEL_MAX + 1],
                      unsigned *named, struct sequence_line *l, enum line_kind *kind, bool *readable)
{
    if (*at >= w->raw_n) return false;
    size_t end = *at; while (end < w->raw_n && w->raw[end] != '\n') end++;
    bool terminated = end < w->raw_n;
    *kind = classify(w, w->raw + *at, end - *at, terminated, !*line, l);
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
/* A damaged line of channel (n bytes): its sequence, or unknown. */
static void damage_of(struct sequence_damage *d, const char *channel, size_t n, bool known, uint32_t sequence)
{
    unsigned k = 0;
    while (k < d->count && !update_feed_is(channel, n, d->ch[k].channel)) k++;
    if (k == d->count) {
        if (d->count == SEQUENCE_ROWS) { d->lossy = d->all = true; return; }
        update_feed_copy(d->ch[k].channel, sizeof(d->ch[k].channel), channel, n);
        d->count++;
    }
    if (!known) d->ch[k].unknown = true;
    else if (sequence > d->ch[k].floor) d->ch[k].floor = sequence;
}
/* The readable rows into rows[], their number into *count_out, the list's
 * bytes into w->raw and what any damaged line leaves into w->damage. Only a
 * list that does not exist is empty: any other read error is returned
 * (round 2: an I/O error must never lower the sequence floor; round 6: a
 * sharing conflict is EBUSY), and the caller refuses. Round 3: a line that
 * cannot be parsed is not skipped. The kernel writes exactly one header,
 * then at most eight LF-terminated rows with distinct channels (and the
 * damaged lines it keeps); anything else (a NUL byte, another comment, an
 * unterminated, duplicate or ninth row, a list too long to be one the
 * kernel wrote; round 6: a version 2 row without its check, or rows other
 * than the header's count) is damage. Nothing is remembered here (round 6:
 * read_state remembers after it has checked the rows against FEED.TXT). */
static int read_sequences(struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count_out)
{
    size_t n = 0;
    *count_out = 0; w->raw_n = 0; w->list = LIST_NONE; w->version = 2; w->declared = -1; w->phantoms = 0;
    __builtin_memset(&w->damage, 0, sizeof(w->damage));
    /* A cut between the delete of the old list and the rename of the new one
     * leaves only FEEDSEQ.NEW, complete (written and committed first). */
    int e = cread(w, UPDATE_FEED_SEQUENCES, &n);
    if (!e) w->list = LIST_TXT;
    if (e == -FS_ENOENT) { e = cread(w, UPDATE_FEED_SEQUENCES_NEW, &n); if (!e) w->list = LIST_NEW; }
    if (e == -FS_ENOENT) return 0;                     /* round 5: read_state decides whether that is damage */
    if (e) return e;
    __builtin_memcpy(w->raw, w->text, n);
    struct sequence_damage *d = &w->damage;
    size_t first = 0; while (first < n && w->raw[first] != '\n') first++;
    if (first < n && update_feed_is(w->raw, first, SEQUENCE_HEADER_V1)) {
        /* Round 5 read 1023 bytes: a longer version 1 list is not one the kernel wrote. */
        w->version = 1;
        if (n >= SEQUENCE_V1_TEXT - 1) { n = SEQUENCE_V1_TEXT - 1; d->lossy = d->all = true; d->lines++; }
    } else {
        if (first < n) w->declared = header_rows(w->raw, first);
        /* Longer than any list the kernel writes: what follows is unknown. */
        if (n >= SEQUENCE_TEXT - 1) { d->lossy = d->all = true; d->lines++; }
    }
    w->raw_n = n;
    char names[SEQUENCE_ROWS][UPDATE_FEED_CHANNEL_MAX + 1];
    unsigned named = 0, line = 0, count = 0, checked = 0; size_t at = 0;
    struct sequence_line l; enum line_kind kind; bool readable;
    while (next_line(w, &at, &line, names, &named, &l, &kind, &readable)) {
        if (kind == LINE_HEADER) continue;
        if (kind == LINE_ROW) checked++;
        if (readable) {
            update_feed_copy(rows[count].channel, sizeof(rows[count].channel), l.p, l.s1);
            rows[count].sequence = l.sequence;
            update_feed_copy(rows[count].sha256, sizeof(rows[count].sha256), l.sha, 64);
            w->row_line[count] = line - 1u;
            count++;
            continue;
        }
        d->lines++;
        if (kind == LINE_NONE) { d->all = true; d->unnamed++; }
        else damage_of(d, l.p, l.s1, l.known, l.sequence);
    }
    *count_out = count;
    /* Round 6: a version 2 list whose rows are not the header's count (a
     * damaged header, a cut at a line boundary, a damaged row) lost rows. */
    if (w->version == 2 && n && (w->declared < 0 || (unsigned)w->declared != checked)) { d->lost = d->all = true; d->lines++; }
    return 0;
}
/* Round 7 (finding 4): the key of the signature files as read (FEED.SIG and
 * FEEDSIG.NEW, each its length and bytes; an absent one has length 0):
 * SHA-256 as 64 hex digits. */
static void signature_key(const uint8_t *sig, size_t sl, const uint8_t *next, size_t nl, char out[UPDATE_HEX])
{
    struct sha256_ctx h; uint8_t digest[32], len[2];
    sha256_init(&h);
    len[0] = (uint8_t)sl; len[1] = (uint8_t)(sl >> 8); sha256_update(&h, len, 2); sha256_update(&h, sig, sl);
    len[0] = (uint8_t)nl; len[1] = (uint8_t)(nl >> 8); sha256_update(&h, len, 2); sha256_update(&h, next, nl);
    sha256_final(&h, digest);
    (void)update_hex(digest, 32, out, UPDATE_HEX);
}
/* Round 5 (14.14): FEED.TXT into w->feed. It counts for a channel's floor
 * only when it parses as a feed and its bytes are authentic: a readable row
 * of the list holds its SHA-256 (the kernel wrote that row after verifying
 * the feed), FEED.SIG verifies over the domain prefix and the text with the
 * built-in update key, or (round 6, finding 7) this boot verified the same
 * bytes. TUF 1.0.37 keeps the trusted version in the persisted signed
 * metadata itself (5.4.5 persists timestamp.json; 5.4.3.1 compares with "the
 * trusted timestamp metadata file"), so the stored feed is a floor the list
 * cannot lower. Round 6: FEEDTXT.NEW and FEEDSIG.NEW stand in for a FEED.TXT
 * or FEED.SIG that a cut between the delete and the rename removed. An
 * allocation failure or a sharing conflict (EBUSY: another program holds
 * the file; its floor must not be ignored) is returned; another read error
 * leaves it present and not trusted (feed.error). */
static int read_stored_feed(struct cache_work *w, const struct sequence_row *rows, unsigned count)
{
    struct stored_feed *f = &w->feed;
    __builtin_memset(f, 0, sizeof(*f));
    if (!w->feed_buf && !(w->feed_buf = fs_contig_alloc(FEED_BUF))) return -FS_ENOMEM;
    char *text = (char *)w->feed_buf + UPDATE_FEED_DOMAIN_BYTES;
    size_t n = 0;
    int e = cload(w, UPDATE_FEED_TEXT, text, UPDATE_FEED_MAX + 1u, &n);
    if (e == -FS_ENOENT) e = cload(w, UPDATE_FEED_TEXT_NEW, text, UPDATE_FEED_MAX + 1u, &n);
    if (e == -FS_ENOENT) return 0;
    f->present = true;
    if (e == -FS_EBUSY) return e;
    if (e) { f->error = e; return 0; }
    struct update_feed_header h;
    if (!n || n > UPDATE_FEED_MAX || !update_feed_parse(text, n, &h, 0, 0, 0)) return 0;
    uint8_t digest[32]; char hex[UPDATE_HEX];
    sha256(text, n, digest); (void)update_hex(digest, 32, hex, sizeof(hex));
    bool authentic = verified[0] && update_same(verified, hex);
    for (unsigned i = 0; i < count && !authentic; i++) authentic = update_same(rows[i].sha256, hex);
    if (!authentic) {
        /* Round 7 (finding 5): FEED.SIG, and FEEDSIG.NEW when FEED.SIG does
         * not verify (FEED renames FEEDTXT.NEW before FEEDSIG.NEW: a cut or a
         * held FEED.SIG between the two leaves the new FEED.TXT beside the
         * old FEED.SIG and the new FEEDSIG.NEW). Round 7 (finding 4): a
         * failed check is remembered for these bytes and signature files. */
        uint8_t sig[UPDATE_SIGNATURE_MAX], next[UPDATE_SIGNATURE_MAX]; size_t sl = 0, nl = 0;
        e = cload(w, UPDATE_FEED_SIGNATURE, sig, sizeof(sig), &sl);
        int en = cload(w, UPDATE_FEED_SIGNATURE_NEW, next, sizeof(next), &nl);
        if (e == -FS_EBUSY || en == -FS_EBUSY) return -FS_EBUSY;
        if (e) sl = 0;
        if (en) nl = 0;
        char key[UPDATE_HEX];
        signature_key(sig, sl, next, nl, key);
        bool known_bad = rejected[0] && update_same(rejected, hex) && update_same(rejected_key, key);
        if ((sl || nl) && !known_bad) {
            __builtin_memcpy(w->feed_buf, UPDATE_FEED_DOMAIN, UPDATE_FEED_DOMAIN_BYTES);
            if (sl) authentic = !update_verify_signature(w->feed_buf, UPDATE_FEED_DOMAIN_BYTES + n, sig, sl);
            if (!authentic && nl) authentic = !update_verify_signature(w->feed_buf, UPDATE_FEED_DOMAIN_BYTES + n, next, nl);
            if (authentic) update_feed_copy(verified, sizeof(verified), hex, 64);
            else { update_feed_copy(rejected, sizeof(rejected), hex, 64); update_feed_copy(rejected_key, sizeof(rejected_key), key, 64); }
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
/* Round 6 (finding 1): the kernel writes a row with a feed's SHA-256 only
 * with that feed's own channel and sequence (FEED, and REPAIR/RESET when
 * FEED.TXT is the feed at the floor), so a readable row holding the
 * authentic FEED.TXT's SHA-256 with another channel or sequence has a
 * damaged field (probe N6: "beta 57" became "beta 77"; probe A's "bfta 57").
 * It is no row: it is damage of FEED.TXT's channel at FEED.TXT's exact
 * sequence, which REPAIR mends. Which row it was cannot be known (the
 * channel field may be the damaged one), so for every other channel it is a
 * line naming no channel: one without a row of its own is unknown. */
static void unbind_rows(struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count)
{
    const struct stored_feed *f = &w->feed;
    unsigned kept = 0;
    for (unsigned i = 0; i < *count; i++) {
        if (!update_same(rows[i].sha256, f->sha256) || (update_same(rows[i].channel, f->channel) && rows[i].sequence == f->sequence)) {
            if (kept != i) { rows[kept] = rows[i]; w->row_line[kept] = w->row_line[i]; }
            kept++;
            continue;
        }
        w->phantom_line[w->phantoms++] = w->row_line[i];
        damage_of(&w->damage, f->channel, update_slen(f->channel), true, f->sequence);
        w->damage.lines++; w->damage.all = true; w->damage.unnamed++;
    }
    *count = kept;
}
/* Round 5: the list (read_sequences), then FEED.TXT. The kernel writes the
 * list before FEED.TXT, and every list it writes has a row; so a list with
 * no line but its header (FEEDSEQ.TXT empty or truncated to the header, or
 * such a FEEDSEQ.NEW next to a FEED.TXT: a first list cut short leaves an
 * empty FEEDSEQ.NEW and no FEED.TXT), or a missing list next to a FEED.TXT,
 * has lost its rows: no channel's floor is known from it (a damaged line
 * of its own, or one naming no channel, already says what it can). Round 6
 * (finding 3a): FEED.SIG (or FEEDSIG.NEW) and Cache\PACKAGE.INF are written
 * only after a list, so either one proves the same; then the rows are
 * checked against FEED.TXT (unbind_rows). remember_rows: the mutating
 * callers put the clean rows and an authentic FEED.TXT into the boot memory. */
static int read_state(struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count, bool remember_rows)
{
    int e = read_sequences(w, rows, count);
    if (!e) e = read_stored_feed(w, rows, *count);
    if (e) return e;
    struct sequence_damage *d = &w->damage;
    if (!*count && !d->lines &&
        (w->list == LIST_TXT || w->feed.present || cexists(w, UPDATE_FEED_SIGNATURE) || cexists(w, UPDATE_FEED_SIGNATURE_NEW) ||
         cexists(w, UPDATE_CACHE_RECORD))) {
        d->lost = d->all = true; d->lines++;
    }
    if (w->feed.trusted) unbind_rows(w, rows, count);
    if (!remember_rows) return 0;
    /* Only what the list shows cleanly is remembered: the readable row of a
     * channel without damaged lines, in a list the kernel could have written
     * (a damaged channel's lines may hide its real sequence). */
    if (!d->lossy)
        for (unsigned i = 0; i < *count; i++) {
            bool clean = true;
            for (unsigned k = 0; k < d->count; k++) if (update_same(d->ch[k].channel, rows[i].channel)) clean = false;
            if (clean) remember(rows[i].channel, update_slen(rows[i].channel), rows[i].sequence);
        }
    if (w->feed.trusted) remember(w->feed.channel, update_slen(w->feed.channel), w->feed.sequence);
    return 0;
}
/* What the list, the boot memory and FEED.TXT say about one channel. */
struct channel_view {
    int row;                       /* its readable row in rows[], -1 none */
    int damaged;                   /* its entry in w->damage.ch[], -1 none */
    bool record_unknown;           /* the list alone cannot give its floor */
    bool other;                    /* round 5: the boot memory or an authentic FEED.TXT of the channel gives a floor */
    bool known;                    /* round 6 (finding 5): its floor is known; else FEED, BEGIN and STAGE are
                                    * refused until REPAIR, INFO says FLOOR_UNKNOWN and REPAIR needs a sequence */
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
    /* Round 6 (finding 5): one flag for every action and for INFO. A clean
     * readable row of its own is known even in a list too long to keep (it
     * is the one row the kernel wrote for the channel; in version 2 its
     * check vouches for it). */
    v->known = !v->record_unknown || v->other || (v->row >= 0 && v->damaged < 0);
    v->row_at_floor = v->row >= 0 && rows[v->row].sequence == v->floor && !update_same(rows[v->row].sha256, SEQUENCE_FLOOR_ONLY);
    v->feed_at_floor = mine && f->sequence == v->floor;
    v->repair = v->damaged >= 0 || v->record_unknown || d->all || d->lossy || v->floor > v->record_floor;
}
static bool phantom_line(const struct cache_work *w, unsigned line)
{
    for (unsigned i = 0; i < w->phantoms; i++) if (w->phantom_line[i] == line) return true;
    return false;
}
static struct damaged_channel *damaged_entry(struct cache_work *w, const char *channel, size_t n)
{
    for (unsigned k = 0; k < w->damage.count; k++) if (update_feed_is(channel, n, w->damage.ch[k].channel)) return &w->damage.ch[k];
    return 0;
}
static bool set_row(struct sequence_row rows[SEQUENCE_ROWS], unsigned *count, const char *c, uint32_t seq, const char *sha);
/* Round 6 (D7): the first write of a version 1 list upgrades it, keeping
 * what version 1 says of every channel other than `writing` (the channel
 * the caller writes a row for). In version 2 only checked rows name a
 * channel, so a version 1 damaged line kept as it is would name none: a
 * channel whose floor is known gets the row a REPAIR would write instead,
 * at that floor (floor-only, or FEED.TXT's SHA-256 when FEED.TXT is its
 * authentic feed at exactly that sequence; a readable row at or above it is
 * kept), and its lines go; a channel whose floor is unknown loses its
 * readable row too, which is kept as it is with its lines, so in version 2
 * it is unknown until REPAIR, as before. Round 7 (review r6 finding 7):
 * "known" and the floor are channel_view's, the highest of the channel's
 * version 1 lines, the boot memory and an authentic FEED.TXT of the channel
 * (design 14.15), so a channel whose version 1 line is unknown but whose
 * FEED.TXT gives the floor keeps it in a checked row (probe U1: beta at 57
 * through FEED.TXT stays 57 after another channel's feed replaces FEED.TXT
 * and a restart). Lines naming no channel stay as they are (they name none
 * in either version). When there is no room for a row (eight rows, one kept
 * for `writing`), the channel's lines stay as they are: unknown, never a
 * lower floor. */
static void upgrade_v1(struct cache_work *w, struct sequence_row rows[SEQUENCE_ROWS], unsigned *count, const char *writing)
{
    if (w->version != 1) return;
    bool writing_has_row = false;
    for (unsigned r = 0; r < *count; r++) if (writing && update_same(rows[r].channel, writing)) writing_has_row = true;
    for (unsigned k = 0; k < w->damage.count; k++) {
        struct damaged_channel *ch = &w->damage.ch[k];
        if (writing && update_same(ch->channel, writing)) continue;
        struct channel_view v; channel_view(w, rows, *count, ch->channel, &v);
        int r = v.row;
        if (!v.known) {
            if (r >= 0) {
                for (unsigned i = (unsigned)r; i + 1 < *count; i++) { rows[i] = rows[i + 1]; w->row_line[i] = w->row_line[i + 1]; }
                --*count;
            }
            ch->demoted = true;
            continue;
        }
        if (r >= 0 && rows[r].sequence >= v.floor) { ch->converted = true; continue; }
        const char *sha = v.feed_at_floor ? w->feed.sha256 : SEQUENCE_FLOOR_ONLY;
        if (r < 0 && *count + (writing && !writing_has_row ? 1u : 0u) >= SEQUENCE_ROWS) continue;
        if (set_row(rows, count, ch->channel, v.floor, sha)) ch->converted = true;
    }
}
/* The list to write into w->text, always version 2 (round 6: a version 1
 * list is upgraded by its first write): the header with the number of
 * rows, rows[] (the caller's final rows) with their checks, then the damaged
 * lines of w->raw kept as they are (round 4: another channel's damage is
 * never rewritten with a borrowed sequence), except the lines of channel
 * drop, lines naming no channel when drop_none, and every damaged line when
 * compact. Round 5: a list that lost its rows keeps saying so
 * (SEQUENCE_LOST, a line naming no channel, right after the rows) until a
 * REPAIR removes lines naming no channel. Round 6: a row unbound from
 * FEED.TXT (unbind_rows) is its channel's damaged line; when another
 * channel's FEED keeps it, FEED.TXT is about to change and with it the only
 * proof of whose line it was, so SEQUENCE_LOST is written too (the channel
 * waits for REPAIR, never for floor 0). -FS_EIO when the result would be
 * longer than a list the kernel reads back whole. */
/* Whether compose_sequences keeps this line of w->raw (not a header, not a
 * readable row: rows[] holds those). */
static bool keep_line(struct cache_work *w, unsigned line, enum line_kind kind, bool readable, const struct sequence_line *l,
                      const char *drop, bool drop_none, bool keep_phantoms)
{
    if (kind == LINE_HEADER) return false;
    if (phantom_line(w, line)) return keep_phantoms;
    if (w->version == 1 && kind != LINE_NONE && !(drop && update_feed_is(l->p, l->s1, drop))) {
        const struct damaged_channel *ch = damaged_entry(w, l->p, l->s1);
        if (ch && ch->converted && !readable) return false;       /* upgrade_v1: its row holds the floor */
        if (ch && ch->demoted) return true;                       /* upgrade_v1: unknown, kept as it is */
    }
    if (readable) return false;
    return kind == LINE_NONE ? !drop_none : !(drop && update_feed_is(l->p, l->s1, drop));
}
static int compose_sequences(struct cache_work *w, const struct sequence_row *rows, unsigned count, const char *drop,
                             bool drop_none, bool compact, size_t *out)
{
    char *t = w->text; size_t cap = sizeof(w->text);
    const struct damaged_channel *fc = w->phantoms ? damaged_entry(w, w->feed.channel, update_slen(w->feed.channel)) : 0;
    bool keep_phantoms = w->phantoms && !compact && !(drop && update_same(drop, w->feed.channel)) && !(fc && fc->converted);
    /* rows= counts every checked row the list will hold: rows[] and the
     * checked rows kept as damage (a repeated or ninth row, a row unbound
     * from FEED.TXT), so that the reader finds the count it reads. */
    char names[SEQUENCE_ROWS][UPDATE_FEED_CHANNEL_MAX + 1];
    unsigned named = 0, line = 0, kept_rows = 0; size_t from = 0;
    struct sequence_line l; enum line_kind kind; bool readable;
    while (!compact && w->version == 2 && next_line(w, &from, &line, names, &named, &l, &kind, &readable))
        if (kind == LINE_ROW && keep_line(w, line - 1u, kind, readable, &l, drop, drop_none, keep_phantoms)) kept_rows++;
    size_t at = cput(t, 0, cap, SEQUENCE_HEADER);
    at = cnum(t, at, cap, count + kept_rows);
    at = cput(t, at, cap, "\n");
    for (unsigned i = 0; i < count; i++) {
        size_t start = at;
        at = cput(t, at, cap, rows[i].channel);
        at = cput(t, at, cap, " ");
        at = cnum(t, at, cap, rows[i].sequence);
        at = cput(t, at, cap, " ");
        at = cput(t, at, cap, rows[i].sha256);
        char check[9]; row_check(t + start, at - start, check);
        at = cput(t, at, cap, " ");
        at = cput(t, at, cap, check);
        at = cput(t, at, cap, "\n");
    }
    if ((w->damage.lost || keep_phantoms) && !drop_none) at = cput(t, at, cap, SEQUENCE_LOST "\n");
    named = 0; line = 0; from = 0;
    while (!compact && next_line(w, &from, &line, names, &named, &l, &kind, &readable)) {
        if (!keep_line(w, line - 1u, kind, readable, &l, drop, drop_none, keep_phantoms)) continue;
        size_t bytes = l.len + (l.terminated ? 1u : 0u);
        if (at + bytes > SEQUENCE_TEXT - 2) return -FS_EIO;
        __builtin_memcpy(t + at, l.p, bytes);
        at += bytes;
    }
    if (at > SEQUENCE_TEXT - 2) return -FS_EIO;
    t[at] = 0;
    *out = at;
    return 0;
}
/* Publish w->text (n bytes) as the list: FEEDSEQ.NEW, then renamed. */
static int write_sequences(struct cache_work *w, size_t n)
{
    int e = publish(w, UPDATE_FEED_SEQUENCES_NEW, UPDATE_FEED_SEQUENCES, w->text, n);
    if (!e) e = cerr(vfs_flush_drive(w->t, w->drive));
    return e;
}

/* ---- the package record: PACKAGE.INF ---- */
/* Round 6: -EBUSY when another program holds it; any other read error reads
 * as no download (BEGIN starts over). */
static int read_record(struct cache_work *w, struct update_cache_state *s)
{
    size_t n = 0, vn = 0; uint64_t number = 0;
    s->selected = s->complete = false; s->total = s->held = 0; s->sha256[0] = s->name[0] = 0;
    int e = cread(w, UPDATE_CACHE_RECORD, &n);
    if (e) return e == -FS_EBUSY ? e : 0;
    const char *v = cvalue(w->text, "sha256", &vn);
    if (!v || !update_feed_hex64(v, vn)) return 0;
    update_feed_copy(s->sha256, sizeof(s->sha256), v, vn);
    v = cvalue(w->text, "size", &vn);
    if (!v || !update_feed_decimal(v, vn, UINT32_MAX, &number) || number < UPDATE_HEADER_BYTES) { s->sha256[0] = 0; return 0; }
    s->total = (uint32_t)number;
    v = cvalue(w->text, "name", &vn);
    if (!v || !name_ok(v, vn)) { s->sha256[0] = 0; s->total = 0; return 0; }
    update_feed_copy(s->name, sizeof(s->name), v, vn);
    v = cvalue(w->text, "complete", &vn);
    s->complete = v && vn == 1 && v[0] == '1';
    s->selected = true;
    struct fat_entry e2;
    if (!cjoin(w->a, w->drive, UPDATE_CACHE_PACKAGE) && !vfs_stat(w->t, w->a, &e2) && !(e2.attr & FAT_ATTR_DIR)) {
        if (e2.size > s->total) { s->selected = s->complete = false; return 0; } /* not this package: begin starts over */
        s->held = e2.size;
    } else s->complete = false;
    if (s->complete && s->held != s->total) s->complete = false;
    return 0;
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
/* INFO's view of a channel. Round 6: -EBUSY when another program holds a
 * file; any other read error reports an unknown floor. */
static int channel_sequence(struct cache_work *w, const char *channel, struct update_cache_state *s)
{
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0;
    s->sequence = 0; s->channel[0] = 0; s->damaged = s->floor_unknown = false;
    /* INFO reports no sequence; FEED refuses. Round 5: and says the floor is unknown. */
    int e = read_state(w, rows, &count, false);
    if (e == -FS_EBUSY) return e;
    if (e) { s->floor_unknown = true; return 0; }
    /* "": the first row's channel (round 5: else the authentic FEED.TXT's) */
    const char *c = channel && channel[0] ? channel : count ? rows[0].channel : w->feed.trusted ? w->feed.channel : 0;
    if (!c) return 0;
    /* Round 4: a damaged channel reports its own floor, never another channel's; round 5: the highest of its record,
     * the boot memory and its authentic FEED.TXT, and whether REPAIR has work (damaged) or needs a sequence (unknown). */
    struct channel_view v; channel_view(w, rows, count, c, &v);
    s->sequence = v.floor; s->damaged = v.repair; s->floor_unknown = !v.known;
    if (v.row >= 0 || !(channel && channel[0])) update_feed_copy(s->channel, sizeof(s->channel), c, update_slen(c));
    return 0;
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
    if (e) { csay_error(reason, e, "the update settings could not be read"); return e; }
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
 * row) has no accepted feed until the next one (-ENOENT). Round 6: -EBUSY
 * while another program holds one of the files. */
static int offered(struct cache_work *w, const char *channel, const char *sha, uint32_t size, const char *name, char reason[96])
{
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0;
    int e = read_state(w, rows, &count, true);
    if (e) { csay_error(reason, e, "the record of accepted feeds could not be read"); return e; }
    struct channel_view v; channel_view(w, rows, count, channel, &v);
    if (!v.known) { csay(reason, "the record of accepted feeds is damaged; an administrator must repair it"); return -FS_EIO; }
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
    int e = read_record(w, s);
    if (!e) e = channel_sequence(w, channel, s);
    cfree(w);
    return e;
}

/* Round 7 (review r6 finding 3): C:\SYSTEM\UPDATE's files are
 * POLICY_SECRET, so a session reads FEED.TXT (or FEEDTXT.NEW alone, the
 * state a cut leaves), APPLIED.TXT and BASE.TXT here (op UPDATE_CACHE
 * READ): the only handle is the kernel's, denying writes for the length of
 * this call under the reader flag, so no unprivileged program can hold one
 * open and block FEED, CLEAR or an installation. Up to cap bytes into buf
 * (*got), the file's size (*total) and FAT write date and time (local; 0 0
 * when unknown). Names are matched without regard to case; any other name
 * is EINVAL. */
int update_cache_read(struct vfs_table *t, unsigned drive, const char *name, void *buf, size_t cap,
                      uint32_t *total, size_t *got, uint16_t *write_date, uint16_t *write_time)
{
    *total = 0; *got = 0; *write_date = 0; *write_time = 0;
    const char *path = 0, *fallback = 0;
    if (!name[0] || update_same_fold(name, "FEED.TXT")) { path = UPDATE_FEED_TEXT; fallback = UPDATE_FEED_TEXT_NEW; }
    else if (update_same_fold(name, "APPLIED.TXT")) path = UPDATE_APPLIED;
    else if (update_same_fold(name, "BASE.TXT")) path = UPDATE_BASE;
    else return -FS_EINVAL;
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    int fd = copen(w, path, VFS_READ);
    if (fd == -FS_ENOENT && fallback) fd = copen(w, path = fallback, VFS_READ);
    int e = fd < 0 ? fd : 0;
    struct fat_entry ent;
    if (!e) e = cerr(vfs_stat(w->t, w->a, &ent));   /* w->a: the opened file's path (copen) */
    if (!e && (ent.attr & FAT_ATTR_DIR)) e = cdamaged(w, path, DAMAGE_ENTRY);
    if (!e) {
        *total = ent.size; *write_date = ent.times.write_date; *write_time = ent.times.write_time;
        size_t want = ent.size < cap ? ent.size : cap;
        while (!e && *got < want) {
            size_t n = 0;
            e = cerr(vfs_read(w->t, fd, (uint8_t *)buf + *got, want - *got, &n));
            if (!e && !n) break;                    /* shorter than its entry said: what was read */
            *got += n;
        }
    }
    if (fd >= 0) { int c = cerr(vfs_close(w->t, fd)); if (!e) e = c; }
    if (e) { *got = 0; *total = 0; *write_date = 0; *write_time = 0; }
    cfree(w);
    return e;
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
    if (e) { csay_error(reason, e, "the record of accepted feeds could not be read"); csay_damaged(w, reason, e); cfree(w); return e; }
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
    if (!v.known) { csay(reason, "the record of accepted feeds is damaged; an administrator must repair it"); e = -FS_EIO; }
    else if (h.sequence < v.floor) { csay(reason, "the feed is older than one already accepted"); e = -FS_ESTALE_LOCAL; }
    else if (h.sequence == v.floor && (v.row_at_floor || v.feed_at_floor) && !same_bytes) {
        csay(reason, "a different feed has the same sequence"); e = -FS_ESTALE_LOCAL;
    }
    /* Round 6: a version 1 list is rewritten (upgraded) by its first feed. */
    bool rewrite = !e && (v.damaged >= 0 || v.row < 0 || rows[v.row].sequence != h.sequence || !update_same(rows[v.row].sha256, hex) ||
                          w->version != 2);
    size_t list = 0;
    if (rewrite) upgrade_v1(w, rows, &count, h.channel);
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
     * (TUF 1.0.37 5.4.5: the new metadata is persisted after its checks).
     * Round 6 (finding 3b): FEED.TXT and FEED.SIG are published like the
     * list (FEEDTXT.NEW, FEEDSIG.NEW, then renamed), so ENOSPC, an I/O error
     * or a cut never leaves a partial one; another program holding one of
     * them is EBUSY. */
    if (!e) e = cmkdir(w, UPDATE_DIR);
    if (!e && rewrite) e = write_sequences(w, list);
    if (!e) e = publish(w, UPDATE_FEED_TEXT_NEW, UPDATE_FEED_TEXT, feed, n);
    if (!e) e = publish(w, UPDATE_FEED_SIGNATURE_NEW, UPDATE_FEED_SIGNATURE, sig, sig_len);
    if (!e) e = cerr(vfs_flush_drive(w->t, w->drive));
    if (!e) {
        csay(reason, "feed accepted"); if (sequence) *sequence = h.sequence; remember(h.channel, update_slen(h.channel), h.sequence);
        update_feed_copy(verified, sizeof(verified), hex, 64);  /* round 6 (finding 7): FEED.TXT's bytes, verified above */
    }
    else if (e == -FS_EBUSY) csay(reason, BUSY_TEXT);
    else if (reason && !reason[0]) csay(reason, "the feed could not be recorded");
    csay_damaged(w, reason, e);
    if (klog) klog("[update] feed channel=%s sequence=%u result=%d%s", h.channel, h.sequence, e,
                   !v.known ? " record=unknown" : damaged ? " record=damaged" : "");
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
 * counted as lost. A channel whose record is not damaged is left as it is.
 * Round 6 (finding 2): reset (op UPDATE_CACHE RESET) does the same for a
 * damaged record or a sound one, with the channel's floor exactly given
 * (never higher nor lower, whatever the record, the boot memory or FEED.TXT
 * say): a floor-only row (FEED.TXT's SHA-256 when FEED.TXT is the channel's
 * authentic feed at exactly that sequence), the boot memory set to it, and
 * a FEED.TXT of the channel above it deleted after the record is written
 * (a cut before leaves the higher floor: run it again). It can be run again
 * at any time; it is how an administrator undoes a floor that a damaged
 * number or a mistyped sequence raised. Round 7 (review r6 finding 2):
 * RESET is the last resort, so a record it cannot read (any error but
 * EBUSY, which passes, and ENOMEM) counts as a lost record and a new one is
 * written; an entry that cannot be removed (the directory bit) is EIO with
 * "run ScanDisk". Round 7 (finding 8): RESET keeps FEED.SIG and FEEDSIG.NEW,
 * which without FEED.TXT give no floor but prove that a record existed. */
static int repair_or_reset(struct vfs_table *t, unsigned drive, const char *channel, uint32_t given, bool reset, char reason[96])
{
    if (reason) reason[0] = 0;
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    char c[UPDATE_FEED_CHANNEL_MAX + 1]; c[0] = 0;
    /* The configured channel (w->channel): the default target, and round 5's
     * condition for removing lines that name no channel. */
    int ce = configured_channel(w), e = 0;
    if (channel && channel[0]) update_feed_copy(c, sizeof(c), channel, update_slen(channel));
    else if ((e = ce)) csay_error(reason, e, "the update settings could not be read");
    else update_feed_copy(c, sizeof(c), w->channel, update_slen(w->channel));
    if (!e && (!update_feed_channel_ok(c, update_slen(c)) || (channel && update_slen(channel) > UPDATE_FEED_CHANNEL_MAX))) {
        csay(reason, "not an update channel name"); e = -FS_EINVAL;
    }
    if (!e && reset && !given) { csay(reason, "the sequence to set must be given"); e = -FS_EINVAL; }
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0, lost = 0, lines = 0;
    const char *source = "-";
    uint32_t floor = 0, previous = 0;
    bool work = false, previous_known = false;
    bool unread = false;
    if (!e && (e = read_state(w, rows, &count, true))) unread = true;
    if (unread && reset && e != -FS_EBUSY && e != -FS_ENOMEM) {
        /* Round 7: an unreadable record is a lost one for RESET; FEED.TXT is
         * read as usual (its channel's row and the stored feed above N). */
        int unreadable = e;
        count = 0; w->raw_n = 0; w->version = 2; w->declared = -1; w->phantoms = 0; w->list = LIST_NONE;
        __builtin_memset(&w->damage, 0, sizeof(w->damage));
        w->damage.lost = w->damage.all = true; w->damage.lines = 1;
        w->damaged = DAMAGE_NONE;
        e = read_stored_feed(w, rows, 0);
        if (!e && w->feed.trusted) remember(w->feed.channel, update_slen(w->feed.channel), w->feed.sequence);
        if (klog) klog("[update] cache reset record=unreadable error=%d", unreadable);
    }
    if (e && unread) csay_error(reason, e, "the record of accepted feeds could not be read");
    const struct sequence_damage *d = &w->damage;
    struct channel_view v; __builtin_memset(&v, 0, sizeof(v));
    if (!e) {
        lines = d->lines;
        channel_view(w, rows, count, c, &v);
        previous = v.floor; previous_known = v.known;
        work = reset || v.repair;
        if (!work) csay(reason, "the record of accepted feeds is not damaged for this channel");
    }
    if (!e && work && reset) { floor = given; source = "reset"; }
    else if (!e && work) {
        /* Round 6 (finding 5): the same "known" INFO reports (FLOOR_UNKNOWN). */
        floor = v.floor; source = v.source;
        if (!v.known && given) { if (given > floor) floor = given; source = "given"; }
        else if (!v.known) { csay(reason, "the last feed sequence of this channel is unknown; an administrator must give it"); e = -FS_EINVAL; }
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
    const struct stored_feed *f = &w->feed;
    bool feed_above = reset && f->trusted && update_same(f->channel, c) && f->sequence > floor;
    if (!e && work) {
        bool keep = !reset && v.row >= 0 && rows[v.row].sequence == floor && !update_same(rows[v.row].sha256, SEQUENCE_FLOOR_ONLY);
        const char *sha = f->trusted && update_same(f->channel, c) && f->sequence == floor ? f->sha256 : SEQUENCE_FLOOR_ONLY;
        if (!keep && !set_row(rows, &count, c, floor, sha)) { csay(reason, "too many update channels"); e = -FS_EINVAL; }
    }
    if (!e && work && !d->lossy) upgrade_v1(w, rows, &count, c);    /* round 6: a version 1 list becomes version 2 */
    /* What the removed lines naming no channel may have held: the channels
     * the boot memory or FEED.TXT knows keep that floor. */
    if (!e && work && drops) {
        unsigned known = __atomic_load_n(&seen_count, __ATOMIC_ACQUIRE);
        for (unsigned i = 0; i < known; i++) if (!restore_row(w, rows, &count, seen[i].channel)) lost++;
        if (f->trusted && !restore_row(w, rows, &count, f->channel)) lost++;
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
            if (f->trusted && update_same(f->channel, ch->channel)) { if (f->sequence > at) at = f->sequence; ok = true; }
            if (o.row >= 0 && rows[o.row].sequence >= at && ok) continue;    /* its readable row holds it */
            if (!ok || !set_row(rows, &count, ch->channel, at, SEQUENCE_FLOOR_ONLY)) lost++;
        }
        if (d->lossy) lost++;                          /* what the list held past what the kernel reads */
        e = compose_sequences(w, rows, count, c, true, true, &list);
        if (e) csay(reason, "the record of accepted feeds could not be rewritten");
    }
    if (!e && work) e = cmkdir(w, UPDATE_DIR);
    if (!e && work) e = write_sequences(w, list);
    /* RESET: a stored feed of the channel above the new floor would raise
     * it again; it goes after the record (with any staged copy). Round 7
     * (finding 8): FEED.SIG and FEEDSIG.NEW stay: without FEED.TXT they give
     * no floor, and they prove that a record existed if it is lost later. */
    if (!e && work && feed_above) {
        e = cdelete(w, UPDATE_FEED_TEXT);
        if (!e) e = cdelete(w, UPDATE_FEED_TEXT_NEW);
        if (!e) e = cerr(vfs_flush_drive(w->t, w->drive));
    }
    if (!e && work) {
        remember_as(c, update_slen(c), floor, reset);
        /* A removed line naming no channel (or lost rows) may have held the
         * row of a channel this boot never saw: say so, it cannot be known. */
        csay(reason, lost ? reset ? "the floor was set; other channels lost their record" : "the record of accepted feeds was repaired; other channels lost their record"
                     : d->unnamed || d->lost ? reset ? "the floor was set; other channels may have lost their record"
                                                                : "the record of accepted feeds was repaired; other channels may have lost their record"
                     : reset ? "the floor of the update channel was set" : "the record of accepted feeds was repaired");
    } else if (e == -FS_EBUSY) csay(reason, BUSY_TEXT);
    else if (e && reason && !reason[0]) csay(reason, "the record of accepted feeds could not be rewritten");
    csay_damaged(w, reason, e);
    if (klog) {
        if (reset) klog("[update] cache reset channel=%s sequence=%u previous=%u%s rows=%u dropped=%u lost=%u result=%d",
                        c[0] ? c : "-", floor, previous, previous_known ? "" : "(unknown)", count, work ? lines : 0u, lost, e);
        else klog("[update] cache repair channel=%s sequence=%u source=%s rows=%u dropped=%u lost=%u result=%d",
                  c[0] ? c : "-", floor, source, count, work ? lines : 0u, lost, e);
    }
    cfree(w);
    return e;
}
int update_cache_repair(struct vfs_table *t, unsigned drive, const char *channel, uint32_t given, char reason[96])
{
    return repair_or_reset(t, drive, channel, given, false, reason);
}
int update_cache_reset(struct vfs_table *t, unsigned drive, const char *channel, uint32_t sequence, char reason[96])
{
    return repair_or_reset(t, drive, channel, sequence, true, reason);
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
    if (!e && (e = read_record(w, s))) csay(reason, BUSY_TEXT);
    if (e) {
        csay_damaged(w, reason, e);
        if (klog) klog("[update] cache begin bytes=%u result=%d", total, e);
        (void)read_record(w, s); cfree(w); return e;
    }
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
    else {
        if (e != -FS_EBUSY) (void)remove_package(w);
        s->selected = false;
        if (e == -FS_EBUSY) csay(reason, BUSY_TEXT);
        else if (reason && !reason[0]) csay(reason, "the download could not start");
        csay_damaged(w, reason, e);
    }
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
    if (!e && (e = read_record(w, s))) csay(reason, BUSY_TEXT);
    if (!e) {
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
    csay_damaged(w, reason, e);
    if (klog) klog("[update] cache admit bytes=%u result=%d", s->total, e);
    cfree(w);
    return e;
}

/* The completed file: its SHA-256 must be the declared one, its container
 * well-formed and its manifest signed with the update key. */
static int verify_package(struct cache_work *w, const struct update_cache_state *s)
{
    int e = 0;
    int fd = copen(w, UPDATE_CACHE_PACKAGE, VFS_READ);
    if (fd < 0) return fd;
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
    int e = read_record(w, s);
    if (e) csay(reason, BUSY_TEXT);
    else if (!s->selected) { csay(reason, "no download is selected"); e = -FS_ENOENT; }
    else if (s->complete) { csay(reason, "the package is already downloaded"); e = 0; n = 0; }
    else if (offset != s->held) { csay(reason, "the download is at another offset"); e = -FS_ERANGE_LOCAL; }
    else if (n > s->total - s->held) { csay(reason, "more bytes than the package has"); e = -FS_EINVAL; }
    if (!e && n) {
        int fd = copen(w, UPDATE_CACHE_PACKAGE, VFS_WRITE | VFS_CREATE);   /* round 7: a read-only bit is repaired */
        if (fd < 0) e = fd;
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
        if (e && reason) csay(reason, e == -FS_ENOSPC ? "drive C: is full" : e == -FS_EBUSY ? BUSY_TEXT : "the download could not be written");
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
        } else csay_error(reason, e, "the downloaded package could not be checked");
        if (klog) klog("[update] cache verify bytes=%u result=%d", s->total, e);
    } else if (!e && n) csay(reason, "written");
    csay_damaged(w, reason, e);
    cfree(w);
    return e;
}

/* Round 6 (finding 6): whether the stored feed vouches for the complete
 * download s: FEED.TXT is authentic, is the configured channel's feed at
 * the channel's floor and offers the package to this computer. 1 yes, 0 no,
 * or a read error (-EBUSY, -EIO: the caller refuses rather than guess). */
static int feed_vouches(struct cache_work *w, const struct update_cache_state *s)
{
    struct sequence_row rows[SEQUENCE_ROWS];
    unsigned count = 0;
    int e = configured_channel(w);
    if (!e) e = read_state(w, rows, &count, true);
    if (e) return e;
    const struct stored_feed *f = &w->feed;
    if (f->error) return f->error;
    if (!f->trusted || !update_same(f->channel, w->channel)) return 0;
    struct channel_view v; channel_view(w, rows, count, w->channel, &v);
    if (!v.feed_at_floor) return 0;
    e = local_identity(w);
    if (e) return e;
    return update_feed_offer(f->text, f->n, w->identity, w->dos, s->sha256, s->total, s->name, &w->header, &w->record) ? 1 : 0;
}
/* Round 2: a complete download the configured channel's feed still offers
 * to this computer is removed only by an administrator (any session may
 * remove a partial one, which anyone may resume, or one no longer offered).
 * Round 6 (finding 6): "still offers" is the stored feed's word alone
 * (feed_vouches), whatever the state of its row: Windows Update's download
 * store belongs to the service, not to the user. */
int update_cache_clear(struct vfs_table *t, unsigned drive, bool administrator, char reason[96])
{
    if (reason) reason[0] = 0;
    struct cache_work *w = cwork(t, drive);
    if (!w) return -FS_ENOMEM;
    int e = 0;
    if (!administrator) {
        struct update_cache_state s;
        e = read_record(w, &s);
        if (!e && s.selected && s.complete) {
            int vouch = feed_vouches(w, &s);
            if (vouch > 0) { csay(reason, "only an administrator can remove a downloaded update"); e = -FS_EACCES; }
            else if (vouch < 0) e = vouch;
        }
    }
    if (!e) e = remove_package(w);
    if (!e) csay(reason, "the download was removed");
    else if (reason && !reason[0]) csay_error(reason, e, "the download could not be removed");
    csay_damaged(w, reason, e);
    cfree(w);
    return e;
}
