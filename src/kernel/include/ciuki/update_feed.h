/* fx-updatedist: the CiukiOS Update feed and the Automatic Updates setting
 * (docs/design/ciukios-update.md 14.2, 14.3 and 14.7). Pure parsing, shared
 * by the kernel (fs/update_cache.c checks a feed's grammar, channel and
 * sequence before it records it) and the update client (apps/update reads
 * its records). Freestanding: no libc, no errno; every function is bounded
 * by its arguments. No syscall ABI of its own (the records travel in
 * struct ciuki_update_cache, abi.h).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_UPDATE_FEED_H
#define CIUKI_UPDATE_FEED_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The signed message is the domain prefix (the text and one NUL, 22 bytes)
 * followed by feed.txt. A package manifest is ASCII without NUL, so a feed
 * signature never verifies as a package signature and the reverse (14.3). */
#define UPDATE_FEED_DOMAIN "CiukiOS-update-feed-1"
#define UPDATE_FEED_DOMAIN_BYTES 22u
/* Round 6 (D7): each row of the record of accepted feeds (FEEDSEQ.TXT,
 * fs/update_cache.c) ends with a check, the first 4 bytes (8 hex digits) of
 * SHA-256 over this domain prefix (the text and one NUL, 25 bytes) and the
 * row's "channel sequence sha256". */
#define UPDATE_FEED_ROW_DOMAIN "CiukiOS-update-feedseq-2"
#define UPDATE_FEED_ROW_DOMAIN_BYTES 25u
#define UPDATE_FEED_MAX 65536u
#define UPDATE_FEED_RECORDS 64u
#define UPDATE_FEED_KEY_MAX 32u
#define UPDATE_FEED_VALUE_MAX 255u
#define UPDATE_FEED_URL_MAX 160u
#define UPDATE_FEED_CHANNEL_MAX 31u
#define UPDATE_FEED_LABEL_MAX 47u     /* the device's char version[48] */
#define UPDATE_FEED_EDITION_MAX 16u
#define UPDATE_FEED_TIME_BYTES 20u    /* YYYY-MM-DDTHH:MM:SSZ */

/* The sealed per-machine cache (C:\SYSTEM\UPDATE, fs/update_cache.c,
 * 14.5): every session reads it; only the kernel writes it. */
#define UPDATE_CACHE_DIR "/System/Update/Cache"
#define UPDATE_CACHE_PACKAGE "/System/Update/Cache/PACKAGE.CUP"  /* the one download, appended in order */
#define UPDATE_CACHE_RECORD "/System/Update/Cache/PACKAGE.INF"   /* sha256, size, name, complete */
#define UPDATE_FEED_TEXT "/System/Update/FEED.TXT"               /* the last accepted feed (mtime: last check) */
#define UPDATE_FEED_SIGNATURE "/System/Update/FEED.SIG"
#define UPDATE_FEED_SEQUENCES "/System/Update/FEEDSEQ.TXT"       /* channel sequence sha256 check (round 6) */
#define UPDATE_FEED_SEQUENCES_NEW "/System/Update/FEEDSEQ.NEW"
/* Round 6: FEED.TXT and FEED.SIG are written whole as these, then renamed
 * (python-tuf _persist_file); a cut between the delete and the rename
 * leaves only the .NEW file, which the kernel and the client then read. */
#define UPDATE_FEED_TEXT_NEW "/System/Update/FEEDTXT.NEW"
#define UPDATE_FEED_SIGNATURE_NEW "/System/Update/FEEDSIG.NEW"

struct update_feed_header {
    uint32_t format, sequence, records;
    char channel[UPDATE_FEED_CHANNEL_MAX + 1];
    char issued[UPDATE_FEED_TIME_BYTES + 1], expires[UPDATE_FEED_TIME_BYTES + 1];
};
struct update_feed_record {
    uint32_t index, size;
    uint64_t free_space;
    bool restart, has_dos;
    char from_identity[65], to_identity[65], sha256[65], dos_sha256[65];
    char from_version[UPDATE_FEED_LABEL_MAX + 1], version[UPDATE_FEED_LABEL_MAX + 1];
    char edition[UPDATE_FEED_EDITION_MAX + 1];
    char url[UPDATE_FEED_URL_MAX + 1], notes_it[UPDATE_FEED_URL_MAX + 1], notes_en[UPDATE_FEED_URL_MAX + 1];
};

/* ---- small freestanding helpers ---- */
static inline bool update_feed_is(const char *s, size_t n, const char *word)
{
    size_t i = 0;
    while (i < n && word[i] && s[i] == word[i]) i++;
    return i == n && !word[i];
}
static inline void update_feed_copy(char *out, size_t cap, const char *s, size_t n)
{
    if (!cap) return;
    if (n >= cap) n = cap - 1;
    for (size_t i = 0; i < n; i++) out[i] = s[i];
    out[n] = 0;
}
static inline bool update_feed_hex64(const char *s, size_t n)
{
    if (n != 64) return false;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return false;
    return true;
}
/* The DOS image's hash from the text of UNIFIED.SHA (C:\SYSTEM\DOS, the
 * sidecar written by scripts/build_image.py, "<hex>\n"): the first 64 bytes,
 * A-F folded to a-f first, then checked as 64 lower-case hex digits. out
 * receives them, or "" when the text is shorter or not hex. The kernel
 * (fs/update_cache.c, admission) and the client (apps/update/ota_native.c,
 * the record it chooses) both read the file through this one function
 * (round 3), so they never disagree about an upper-case sidecar. */
static inline bool update_feed_dos_sha(const char *text, size_t n, char out[65])
{
    out[0] = 0;
    if (!text || n < 64) return false;
    char folded[65];
    for (size_t i = 0; i < 64; i++) {
        char c = text[i];
        folded[i] = c >= 'A' && c <= 'F' ? (char)(c + 32) : c;
    }
    folded[64] = 0;
    if (!update_feed_hex64(folded, 64)) return false;
    for (size_t i = 0; i <= 64; i++) out[i] = folded[i];
    return true;
}
/* Decimal without sign or leading zero, at most max. Round 7 (review r6
 * nit 9): a digit above max is refused before max - d, which wrapped for a
 * max below 9 ("9" read against a max of 8). */
static inline bool update_feed_decimal(const char *s, size_t n, uint64_t max, uint64_t *out)
{
    if (!n || n > 20 || (n > 1 && s[0] == '0')) return false;
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        unsigned d = (unsigned)(s[i] - '0');
        if (d > max || v > (max - d) / 10u) return false;
        v = v * 10u + d;
    }
    *out = v; return true;
}
static inline bool update_feed_channel_ok(const char *s, size_t n)
{
    if (!n || n > UPDATE_FEED_CHANNEL_MAX) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (i && c == '-');
        if (!ok) return false;
    }
    return true;
}
static inline bool update_feed_edition_ok(const char *s, size_t n)
{
    if (!n || n > UPDATE_FEED_EDITION_MAX || s[0] < 'a' || s[0] > 'z') return false;
    for (size_t i = 1; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}
/* YYYY-MM-DDTHH:MM:SSZ with plausible fields; equal-format strings compare
 * in time order byte by byte. */
static inline bool update_feed_time_ok(const char *s, size_t n)
{
    static const char shape[] = "dddd-dd-ddTdd:dd:ddZ";
    if (n != UPDATE_FEED_TIME_BYTES) return false;
    for (size_t i = 0; i < n; i++) {
        if (shape[i] == 'd') { if (s[i] < '0' || s[i] > '9') return false; }
        else if (s[i] != shape[i]) return false;
    }
    unsigned month = (unsigned)(s[5] - '0') * 10u + (unsigned)(s[6] - '0'), day = (unsigned)(s[8] - '0') * 10u + (unsigned)(s[9] - '0');
    unsigned hour = (unsigned)(s[11] - '0') * 10u + (unsigned)(s[12] - '0'), minute = (unsigned)(s[14] - '0') * 10u + (unsigned)(s[15] - '0');
    unsigned second = (unsigned)(s[17] - '0') * 10u + (unsigned)(s[18] - '0');
    return month >= 1 && month <= 12 && day >= 1 && day <= 31 && hour <= 23 && minute <= 59 && second <= 60;
}
static inline int update_feed_time_cmp(const char *a, const char *b)
{
    for (size_t i = 0; i < UPDATE_FEED_TIME_BYTES; i++)
        if (a[i] != b[i]) return (unsigned char)a[i] < (unsigned char)b[i] ? -1 : 1;
    return 0;
}
/* Round 3: UTC seconds since 1970 as YYYY-MM-DDTHH:MM:SSZ (Howard Hinnant's
 * civil_from_days), so the kernel compares a feed's expires with its own
 * clock exactly as the client does (apps/update/ota.c ota_utc_text).
 * seconds below 0 count as 0; years above 9999 as 9999-12-31T23:59:59Z. */
static inline void update_feed_utc_text(int64_t seconds, char out[UPDATE_FEED_TIME_BYTES + 1])
{
    if (seconds < 0) seconds = 0;
    if (seconds > 253402300799LL) seconds = 253402300799LL;
    int64_t days = seconds / 86400, rest = seconds % 86400;
    int64_t z = days + 719468, era = z / 146097;
    int64_t doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    unsigned v[6] = { (unsigned)y, (unsigned)m, (unsigned)d, (unsigned)(rest / 3600), (unsigned)(rest / 60 % 60), (unsigned)(rest % 60) };
    static const char shape[] = "dddd-dd-ddTdd:dd:ddZ";
    int field = 5; unsigned value = v[5];
    for (int i = UPDATE_FEED_TIME_BYTES - 1; i >= 0; i--) {
        if (shape[i] == 'd') { out[i] = (char)('0' + value % 10u); value /= 10u; }
        else { out[i] = shape[i]; if (shape[i] != 'Z') value = v[--field]; }
    }
    out[UPDATE_FEED_TIME_BYTES] = 0;
}
/* Round 3: days since 1970-01-01 of a civil date (Howard Hinnant's
 * days_from_civil), and a checked YYYY-MM-DDTHH:MM:SSZ as UTC seconds (-1
 * when it is not one). */
static inline int64_t update_feed_days(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (int64_t)(m > 2 ? m - 3 : m + 9) + 2) / 5 + (int64_t)d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static inline int64_t update_feed_time_seconds(const char *s)
{
    if (!s || !update_feed_time_ok(s, UPDATE_FEED_TIME_BYTES)) return -1;
#define UFD(i) ((int64_t)(s[i] - '0'))
    int64_t y = UFD(0) * 1000 + UFD(1) * 100 + UFD(2) * 10 + UFD(3);
    unsigned m = (unsigned)(UFD(5) * 10 + UFD(6)), d = (unsigned)(UFD(8) * 10 + UFD(9));
    int64_t t = update_feed_days(y, m, d) * 86400 + (UFD(11) * 10 + UFD(12)) * 3600 + (UFD(14) * 10 + UFD(15)) * 60 + UFD(17) * 10 + UFD(18);
#undef UFD
    return t;
}
/* A relative location below the feed: [A-Za-z0-9._-] segments joined by
 * '/', no leading '/', no "." or ".." segment, no empty segment. */
static inline bool update_feed_relative_ok(const char *s, size_t n)
{
    if (!n || n > UPDATE_FEED_URL_MAX) return false;
    size_t segment = 0; bool dots = true;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || s[i] == '/') {
            if (!segment || (dots && segment <= 2)) return false;
            segment = 0; dots = true; continue;
        }
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return false;
        if (c != '.') dots = false;
        segment++;
    }
    return true;
}
/* Well-formed UTF-8 (no overlong form, surrogate or value above U+10FFFF)
 * without C0 controls (LF allowed only when lf) or DEL. */
static inline bool update_feed_utf8(const unsigned char *s, size_t n, bool lf)
{
    for (size_t i = 0; i < n;) {
        unsigned c = s[i++], more = 0, min = 0;
        if (c < 0x80) {
            if ((c < 0x20 && !(lf && c == '\n')) || c == 0x7f) return false;
            continue;
        }
        if (c >= 0xc2 && c <= 0xdf) { c &= 0x1f; more = 1; min = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { c &= 0x0f; more = 2; min = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { c &= 0x07; more = 3; min = 0x10000; }
        else return false;
        if (more > n - i) return false;
        for (unsigned k = 0; k < more; k++) {
            unsigned b = s[i++];
            if ((b & 0xc0) != 0x80) return false;
            c = (c << 6) | (b & 0x3f);
        }
        if (c < min || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return false;
    }
    return true;
}

/* ---- the feed ---- */
enum update_feed_key {
    UFK_FORMAT, UFK_CHANNEL, UFK_SEQUENCE, UFK_ISSUED, UFK_EXPIRES,
    UFK_FROM_IDENTITY, UFK_FROM_VERSION, UFK_EDITION, UFK_DOS_SHA256, UFK_TO_IDENTITY, UFK_VERSION,
    UFK_URL, UFK_SIZE, UFK_SHA256, UFK_RESTART, UFK_NOTES_IT, UFK_NOTES_EN, UFK_FREE_SPACE, UFK_UNKNOWN
};
static inline enum update_feed_key update_feed_key(const char *k, size_t n)
{
    static const char *const names[UFK_UNKNOWN] = { "format", "channel", "sequence", "issued", "expires",
        "from_identity", "from_version", "edition", "dos_sha256", "to_identity", "version",
        "url", "size", "sha256", "restart", "notes_it", "notes_en", "free_space" };
    for (unsigned i = 0; i < UFK_UNKNOWN; i++) if (update_feed_is(k, n, names[i])) return (enum update_feed_key)i;
    return UFK_UNKNOWN;
}
#define UPDATE_FEED_HEADER_KEYS ((1u << UFK_FORMAT) | (1u << UFK_CHANNEL) | (1u << UFK_SEQUENCE) | (1u << UFK_ISSUED) | (1u << UFK_EXPIRES))
#define UPDATE_FEED_RECORD_REQUIRED ((1u << UFK_FROM_IDENTITY) | (1u << UFK_EDITION) | (1u << UFK_TO_IDENTITY) | \
    (1u << UFK_VERSION) | (1u << UFK_URL) | (1u << UFK_SIZE) | (1u << UFK_SHA256) | (1u << UFK_RESTART) | \
    (1u << UFK_NOTES_IT) | (1u << UFK_NOTES_EN) | (1u << UFK_FREE_SPACE))
#define UPDATE_FEED_RECORD_KEYS (UPDATE_FEED_RECORD_REQUIRED | (1u << UFK_FROM_VERSION) | (1u << UFK_DOS_SHA256))

/* One record value into r (validated). */
static inline bool update_feed_record_value(struct update_feed_record *r, enum update_feed_key key, const char *v, size_t n)
{
    uint64_t number = 0;
    switch (key) {
    case UFK_FROM_IDENTITY: if (!update_feed_hex64(v, n)) return false; update_feed_copy(r->from_identity, 65, v, n); return true;
    case UFK_TO_IDENTITY: if (!update_feed_hex64(v, n)) return false; update_feed_copy(r->to_identity, 65, v, n); return true;
    case UFK_SHA256: if (!update_feed_hex64(v, n)) return false; update_feed_copy(r->sha256, 65, v, n); return true;
    case UFK_DOS_SHA256: if (!update_feed_hex64(v, n)) return false; update_feed_copy(r->dos_sha256, 65, v, n); r->has_dos = true; return true;
    case UFK_FROM_VERSION: if (!n || n > UPDATE_FEED_LABEL_MAX) return false; update_feed_copy(r->from_version, sizeof(r->from_version), v, n); return true;
    case UFK_VERSION: if (!n || n > UPDATE_FEED_LABEL_MAX) return false; update_feed_copy(r->version, sizeof(r->version), v, n); return true;
    case UFK_EDITION: if (!update_feed_edition_ok(v, n)) return false; update_feed_copy(r->edition, sizeof(r->edition), v, n); return true;
    case UFK_URL: if (!update_feed_relative_ok(v, n)) return false; update_feed_copy(r->url, sizeof(r->url), v, n); return true;
    case UFK_NOTES_IT: if (!update_feed_relative_ok(v, n)) return false; update_feed_copy(r->notes_it, sizeof(r->notes_it), v, n); return true;
    case UFK_NOTES_EN: if (!update_feed_relative_ok(v, n)) return false; update_feed_copy(r->notes_en, sizeof(r->notes_en), v, n); return true;
    case UFK_SIZE: if (!update_feed_decimal(v, n, UINT32_MAX, &number) || !number) return false; r->size = (uint32_t)number; return true;
    case UFK_FREE_SPACE: if (!update_feed_decimal(v, n, (uint64_t)1 << 62, &number)) return false; r->free_space = number; return true;
    case UFK_RESTART:
        if (update_feed_is(v, n, "live")) r->restart = false;
        else if (update_feed_is(v, n, "restart")) r->restart = true;
        else return false;
        return true;
    default: return false;
    }
}
/* Checks the whole feed (14.2). On success fills h and, when want is
 * 1..h->records and rec is given, that record. On failure *why (when given)
 * names the first problem, a static English text for logs. */
static inline bool update_feed_parse(const char *text, size_t n, struct update_feed_header *h, uint32_t want,
                                     struct update_feed_record *rec, const char **why)
{
    const char *unused; if (!why) why = &unused;
    *why = "malformed feed";
    if (!text || !h) return false;
    for (size_t i = 0; i < sizeof(*h); i++) ((char *)h)[i] = 0;
    if (rec) for (size_t i = 0; i < sizeof(*rec); i++) ((char *)rec)[i] = 0;
    if (!n || n > UPDATE_FEED_MAX) { *why = "feed size"; return false; }
    if (text[n - 1] != '\n') { *why = "feed does not end with a line feed"; return false; }
    if (!update_feed_utf8((const unsigned char *)text, n, true)) { *why = "feed is not UTF-8 text without control bytes"; return false; }
    uint32_t header_seen = 0, record_seen = 0, record = 0; uint64_t number;
    bool got = false;
    struct update_feed_record scratch;
    for (size_t at = 0; at < n;) {
        size_t end = at; while (text[end] != '\n') end++;
        const char *line = text + at; size_t len = end - at;
        at = end + 1;
        size_t eq = 0; while (eq < len && line[eq] != '=') eq++;
        if (!len || eq == len || !eq || eq > UPDATE_FEED_KEY_MAX) { *why = "line is not key=value"; return false; }
        if (line[0] < 'a' || line[0] > 'z') { *why = "bad key"; return false; }
        for (size_t i = 1; i < eq; i++) {
            char c = line[i];
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) { *why = "bad key"; return false; }
        }
        const char *v = line + eq + 1; size_t vn = len - eq - 1;
        if (vn > UPDATE_FEED_VALUE_MAX) { *why = "value too long"; return false; }
        if (update_feed_is(line, eq, "package")) {
            if (!record && header_seen != UPDATE_FEED_HEADER_KEYS) { *why = "header key missing"; return false; }
            if (record && (record_seen & UPDATE_FEED_RECORD_REQUIRED) != UPDATE_FEED_RECORD_REQUIRED) { *why = "record key missing"; return false; }
            if (!update_feed_decimal(v, vn, UPDATE_FEED_RECORDS, &number) || number != record + 1u) { *why = "record number out of order"; return false; }
            record = (uint32_t)number; record_seen = 0;
            for (size_t i = 0; i < sizeof(scratch); i++) ((char *)&scratch)[i] = 0;
            scratch.index = record;
            continue;
        }
        enum update_feed_key key = update_feed_key(line, eq);
        if (!record) {
            if (key == UFK_UNKNOWN) continue;                       /* a newer tool's header field */
            if (!((1u << key) & UPDATE_FEED_HEADER_KEYS)) { *why = "record key before the first package"; return false; }
            if (header_seen & (1u << key)) { *why = "repeated header key"; return false; }
            header_seen |= 1u << key;
            switch (key) {
            case UFK_FORMAT: if (!update_feed_decimal(v, vn, UINT32_MAX, &number) || number != 1) { *why = "unknown feed format"; return false; }
                h->format = 1; break;
            case UFK_CHANNEL: if (!update_feed_channel_ok(v, vn)) { *why = "bad channel"; return false; }
                update_feed_copy(h->channel, sizeof(h->channel), v, vn); break;
            case UFK_SEQUENCE: if (!update_feed_decimal(v, vn, UINT32_MAX, &number) || !number) { *why = "bad sequence"; return false; }
                h->sequence = (uint32_t)number; break;
            case UFK_ISSUED: if (!update_feed_time_ok(v, vn)) { *why = "bad issued time"; return false; }
                update_feed_copy(h->issued, sizeof(h->issued), v, vn); break;
            default: if (!update_feed_time_ok(v, vn)) { *why = "bad expiry time"; return false; }
                update_feed_copy(h->expires, sizeof(h->expires), v, vn); break;
            }
            continue;
        }
        if (key == UFK_UNKNOWN) continue;                           /* a newer tool's record field */
        if (!((1u << key) & UPDATE_FEED_RECORD_KEYS)) { *why = "header key inside a record"; return false; }
        if (record_seen & (1u << key)) { *why = "repeated record key"; return false; }
        record_seen |= 1u << key;
        if (!update_feed_record_value(&scratch, key, v, vn)) { *why = "bad record value"; return false; }
        if (rec && record == want && (record_seen & UPDATE_FEED_RECORD_REQUIRED) == UPDATE_FEED_RECORD_REQUIRED) {
            *rec = scratch; got = true;
        }
    }
    if (!record && header_seen != UPDATE_FEED_HEADER_KEYS) { *why = "header key missing"; return false; }
    if (record && (record_seen & UPDATE_FEED_RECORD_REQUIRED) != UPDATE_FEED_RECORD_REQUIRED) { *why = "record key missing"; return false; }
    if (update_feed_time_cmp(h->expires, h->issued) <= 0) { *why = "feed expires before it was issued"; return false; }
    h->records = record;
    if (rec && want && want <= record && !got) { *why = "record missing"; return false; }
    *why = "";
    return true;
}

/* ---- the package a feed offers to this computer (round 2, 14.5.1) ---- */
static inline bool update_feed_same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
/* The package file name of a record: the last segment of its url. */
static inline const char *update_feed_leaf(const char *url)
{
    const char *leaf = url;
    for (const char *p = url; *p; p++) if (*p == '/') leaf = p + 1;
    return leaf;
}
/* A record applies to this computer when its from_identity is the installed
 * identity and, when it names one, its dos_sha256 is the DOS image's hash
 * (dos "" when the computer has none: such a record does not apply). The
 * client's choice (apps/update/ota.c ota_match) and the kernel's admission
 * (fs/update_cache.c) both use this rule. */
static inline bool update_feed_applies(const struct update_feed_record *r, const char *identity, const char *dos)
{
    return update_feed_same(r->from_identity, identity) && (!r->has_dos || (dos[0] && update_feed_same(r->dos_sha256, dos)));
}
/* The index (1..) of a record of the feed that offers the package with this
 * SHA-256, size and file name to this computer, or 0 (none, or a malformed
 * feed). h and rec are the caller's scratch (rec is about 900 bytes, too large
 * for a kernel frame of its own). Each record is found by a parse from the
 * start: at most 64 records of a feed of at most 64 KB. */
static inline uint32_t update_feed_offer(const char *text, size_t n, const char *identity, const char *dos,
                                         const char *sha256, uint32_t size, const char *name,
                                         struct update_feed_header *h, struct update_feed_record *rec)
{
    if (!update_feed_parse(text, n, h, 0, 0, 0)) return 0;
    uint32_t records = h->records;
    for (uint32_t i = 1; i <= records; i++) {
        if (!update_feed_parse(text, n, h, i, rec, 0)) return 0;
        if (update_feed_applies(rec, identity, dos) && rec->size == size && update_feed_same(rec->sha256, sha256) &&
            update_feed_same(update_feed_leaf(rec->url), name)) return i;
    }
    return 0;
}

/* ---- C:\SYSTEM\SETTINGS\update.cfg (14.7): per machine, administrators ----
 * One key=value per line (LF or CRLF, '#'/';' comments, blank lines); only
 * these keys, each at most once: automatic=download|notify|off (Windows Me's
 * three Automatic Updates choices; default download), feed=<http:// or
 * https:// base, no query or fragment> (default UPDATE_FEED_DEFAULT),
 * channel=<channel> (default beta). */
#define UPDATE_CONFIG_LEAF "update.cfg"
#define UPDATE_CONFIG_MAX 511u
#define UPDATE_FEED_DEFAULT "https://ciukios.com/updates"
#define UPDATE_CHANNEL_DEFAULT "beta"
enum { UPDATE_AUTO_DOWNLOAD = 0, UPDATE_AUTO_NOTIFY = 1, UPDATE_AUTO_OFF = 2 };
struct update_config {
    unsigned automatic;
    char feed[UPDATE_FEED_URL_MAX + 1];
    char channel[UPDATE_FEED_CHANNEL_MAX + 1];
};
static inline void update_config_defaults(struct update_config *c)
{
    for (size_t i = 0; i < sizeof(*c); i++) ((char *)c)[i] = 0;
    c->automatic = UPDATE_AUTO_DOWNLOAD;
    update_feed_copy(c->feed, sizeof(c->feed), UPDATE_FEED_DEFAULT, sizeof(UPDATE_FEED_DEFAULT) - 1);
    update_feed_copy(c->channel, sizeof(c->channel), UPDATE_CHANNEL_DEFAULT, sizeof(UPDATE_CHANNEL_DEFAULT) - 1);
}
/* The parts of an http:// or https:// base: host [A-Za-z0-9.-] (1-63), an
 * optional port 1-65535, an optional path of [A-Za-z0-9._~-] segments (no
 * "." or ".." segment); no user info, query or fragment. A trailing '/' is
 * allowed. path receives "" or "/a/b" without the trailing '/'. */
struct update_url { bool https; uint16_t port; char host[64]; char path[UPDATE_FEED_URL_MAX + 1]; };
static inline bool update_url_parse(const char *s, size_t n, struct update_url *u)
{
    for (size_t i = 0; i < sizeof(*u); i++) ((char *)u)[i] = 0;
    if (!n || n > UPDATE_FEED_URL_MAX) return false;
    size_t at;
    if (n > 8 && update_feed_is(s, 8, "https://")) { u->https = true; u->port = 443; at = 8; }
    else if (n > 7 && update_feed_is(s, 7, "http://")) { u->port = 80; at = 7; }
    else return false;
    size_t host = at;
    while (at < n && s[at] != '/' && s[at] != ':') {
        char c = s[at];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
        at++;
    }
    if (at == host || at - host > 63 || s[host] == '.' || s[host] == '-' || s[at - 1] == '.') return false;
    update_feed_copy(u->host, sizeof(u->host), s + host, at - host);
    if (at < n && s[at] == ':') {
        size_t p = ++at; uint64_t port = 0;
        while (at < n && s[at] != '/') at++;
        if (!update_feed_decimal(s + p, at - p, 65535, &port) || !port) return false;
        u->port = (uint16_t)port;
    }
    size_t path = at, out = 0, segment = 0; bool dots = true;
    for (; at < n; at++) {
        char c = s[at];
        if (c == '/') {
            if (at > path && (!segment || (dots && segment <= 2))) return false;
            segment = 0; dots = true;
        } else {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '~' || c == '-'))
                return false;
            if (c != '.') dots = false;
            segment++;
        }
        u->path[out++] = c;
    }
    if (segment && dots && segment <= 2) return false;
    while (out && u->path[out - 1] == '/') out--;
    u->path[out] = 0;
    return true;
}
static inline bool update_config_parse(const char *text, size_t n, struct update_config *out)
{
    struct update_config c; update_config_defaults(&c);
    unsigned seen = 0;
    if (n > UPDATE_CONFIG_MAX || (n && !text)) return false;
    for (size_t at = 0; at < n;) {
        size_t first = at; while (at < n && text[at] != '\n') at++;
        size_t end = at; if (at < n) at++;
        if (end > first && text[end - 1] == '\r') end--;
        const char *p = text + first; size_t len = end - first;
        if (!len || p[0] == '#' || p[0] == ';') continue;
        for (size_t i = 0; i < len; i++) if ((unsigned char)p[i] < 0x20 || (unsigned char)p[i] >= 0x7f) return false;
        size_t eq = 0; while (eq < len && p[eq] != '=') eq++;
        if (eq == len) return false;
        const char *v = p + eq + 1; size_t vn = len - eq - 1;
        if (update_feed_is(p, eq, "automatic")) {
            if (seen & 1u) return false;
            seen |= 1u;
            if (update_feed_is(v, vn, "download")) c.automatic = UPDATE_AUTO_DOWNLOAD;
            else if (update_feed_is(v, vn, "notify")) c.automatic = UPDATE_AUTO_NOTIFY;
            else if (update_feed_is(v, vn, "off")) c.automatic = UPDATE_AUTO_OFF;
            else return false;
        } else if (update_feed_is(p, eq, "feed")) {
            struct update_url u;
            if ((seen & 2u) || !update_url_parse(v, vn, &u)) return false;
            seen |= 2u;
            while (vn && v[vn - 1] == '/') vn--;
            update_feed_copy(c.feed, sizeof(c.feed), v, vn);
        } else if (update_feed_is(p, eq, "channel")) {
            if ((seen & 4u) || !update_feed_channel_ok(v, vn)) return false;
            seen |= 4u;
            update_feed_copy(c.channel, sizeof(c.channel), v, vn);
        } else return false;
    }
    if (out) *out = c;
    return true;
}
#endif
