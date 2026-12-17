/* fx-updatedist: the download cache and the accepted-feed record
 * (fs/update_cache.c, docs/design/ciukios-update.md 14.5) over the production
 * FAT/VFS on the fake media: feed acceptance (signature over the domain
 * prefix, channel, sequence monotonic per channel, equal sequence with other
 * bytes, too many channels, a cut between the delete and the rename of the
 * sequence list), the package download (selection, ordered appends, resume,
 * the free-space check, the final SHA-256 and signature check, removal of a
 * bad download, clear), and a power cut at every device event of a write
 * and of the completing write: after each cut the cache reports a consistent
 * prefix, the download resumes to the same verified file and both FAT copies
 * scan clean. The signature is a stub here (the first four bytes of the
 * message's SHA-256); tests/host/update/feed_test.c checks BearSSL with real
 * keys. Round 2: only the channel update.cfg configures is accepted; BEGIN
 * admits only the package (SHA-256, size, name) the channel's accepted feed
 * offers to this computer (SFC.LST identity, DOS image hash), so a standard
 * user can neither replace a download nor start one the feed does not name;
 * the admission before STAGE refuses an incomplete, unexpected or stale
 * download; CLEAR of a complete offered download needs an administrator; a
 * FEEDSEQ.TXT that cannot be read (other than absent) refuses the feed.
 * Round 3: a FEEDSEQ.TXT row that cannot be parsed is damage, never skipped;
 * REPAIR; FEED refuses an expired feed by a valid kernel clock. Round 4: a
 * damaged line counts only for its own channel (its readable sequence is the
 * floor; an unreadable one refuses the channel until REPAIR, which takes the
 * boot memory or an administrator's sequence); other channels' damaged lines
 * are kept as they are; STAGE's admission checks the feed's expiry.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main storage_fixture_main
#include "test_storage.c"
#undef main
#include <ciuki/update.h>
#include <ciuki/update_feed.h>
#include <ciuki/sha256.h>

int update_verify_signature(const uint8_t *m, size_t n, const uint8_t *sig, size_t sl)
{
    uint8_t h[32]; sha256(m, n, h);
    return sl == 4 && !memcmp(sig, h, 4) ? 0 : -FS_EILSEQ;
}
static void sign(const void *m, size_t n, uint8_t sig[4]) { uint8_t h[32]; sha256(m, n, h); memcpy(sig, h, 4); }
static void hexof(const void *d, size_t n, char out[65]) { uint8_t h[32]; sha256(d, n, h); update_hex(h, 32, out, 65); }
static bool present(const char *path) { struct fat_entry e; return vfs_stat(&table, path, &e) == 0; }
static bool file_is(const char *path, const void *data, size_t n)
{
    struct fat_entry e; if (vfs_stat(&table, path, &e) || e.size != n) return false;
    static uint8_t buf[1u << 17]; int h = vfs_open(&table, path, VFS_READ, VFS_DENY_WRITE, 0); if (h < 0) return false;
    size_t got = 0; int r = vfs_read(&table, h, buf, sizeof(buf), &got); (void)vfs_close(&table, h);
    return !r && got == n && !memcmp(buf, data, n);
}
static void write_file(const char *path, const void *data, size_t n)
{
    int h = vfs_open(&table, path, VFS_WRITE | VFS_CREATE | VFS_TRUNCATE, VFS_DENY_ALL, 0); CHECK(h >= 0);
    size_t done; OK(vfs_write(&table, h, data, n, &done)); CHECK(done == n); OK(vfs_commit(&table, h)); OK(vfs_close(&table, h));
}

/* ---- this computer and its settings ---- */
static char identity[65];               /* SHA-256 of SFC.LST, the feed's from_identity */
static void remove_if(const char *path) { int e = vfs_delete(&table, path); CHECK(!e || e == -FS_ENOENT); }
static void set_identity(void)
{
    static const char list[] = "/Programs/desktop 9000 0000000000000000000000000000000000000000000000000000000000000000\n";
    write_file("C:/System/SFC.LST", list, sizeof(list) - 1);
    hexof(list, sizeof(list) - 1, identity);
}
static void configure(const char *channel)
{
    int e = vfs_mkdir(&table, "C:/System/Settings", 0); CHECK(!e || e == -FS_EEXIST);
    if (!channel) { remove_if("C:/System/Settings/update.cfg"); return; }
    char text[64]; int n = snprintf(text, sizeof(text), "automatic=download\nchannel=%s\n", channel);
    write_file("C:/System/Settings/update.cfg", text, (size_t)n);
}

/* ---- the feed ---- */
static uint8_t message[UPDATE_FEED_DOMAIN_BYTES + 4096]; static size_t message_bytes; static uint8_t feed_sig[4];
static char offer_sha[65]; static uint32_t offer_size = 4096; static const char *offer_dos = "";
static void make_feed(const char *channel, unsigned sequence, const char *extra)
{
    char *t = (char *)message + UPDATE_FEED_DOMAIN_BYTES;
    char from[65], dos[80] = "";
    if (identity[0]) snprintf(from, sizeof(from), "%s", identity); else snprintf(from, sizeof(from), "%064x", 1u);
    if (offer_dos[0]) snprintf(dos, sizeof(dos), "dos_sha256=%s\n", offer_dos);
    char sha[65]; if (offer_sha[0]) snprintf(sha, sizeof(sha), "%s", offer_sha); else snprintf(sha, sizeof(sha), "%064x", 3u);
    int n = snprintf(t, sizeof(message) - UPDATE_FEED_DOMAIN_BYTES,
        "format=1\nchannel=%s\nsequence=%u\nissued=2026-12-25T10:00:00Z\nexpires=2027-03-25T10:00:00Z\n"
        "package=1\nfrom_identity=%s\nedition=base\n%sto_identity=%064x\nversion=1.0 Beta 2%s\n"
        "url=packages/ciukios-1.0-beta-2-from-1.0-beta-1-base.cup\nsize=%u\nsha256=%s\nrestart=restart\n"
        "notes_it=notes/1.0-beta-2-it.html\nnotes_en=notes/1.0-beta-2-en.html\nfree_space=9000000\n",
        channel, sequence, from, dos, 2u, extra, offer_size, sha);
    CHECK(n > 0 && (size_t)n < sizeof(message) - UPDATE_FEED_DOMAIN_BYTES);
    memcpy(message, UPDATE_FEED_DOMAIN, UPDATE_FEED_DOMAIN_BYTES);
    message_bytes = UPDATE_FEED_DOMAIN_BYTES + (size_t)n;
    sign(message, message_bytes, feed_sig);
}
static int64_t feed_now = -1;          /* round 3: the kernel clock passed to FEED (-1: not valid) */
static int feed(const char *channel, uint32_t *sequence, char reason[96])
{
    return update_cache_feed(&table, 2, message, message_bytes, feed_sig, 4, channel, feed_now, sequence, reason);
}
static unsigned sequence_of(const char *channel)
{
    struct update_cache_state s; OK(update_cache_info(&table, 2, channel, &s)); return s.sequence;
}

static void feeds(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    char reason[96]; uint32_t seq = 99;
    struct update_cache_state st; OK(update_cache_info(&table, 2, "beta", &st));
    CHECK(!st.selected && !st.complete && !st.sequence && !st.held);
    make_feed("beta", 3, "");
    OK(feed("beta", &seq, reason)); CHECK(seq == 3 && strstr(reason, "accepted"));
    CHECK(file_is("C:/System/Update/FEED.TXT", message + UPDATE_FEED_DOMAIN_BYTES, message_bytes - UPDATE_FEED_DOMAIN_BYTES));
    CHECK(file_is("C:/System/Update/FEED.SIG", feed_sig, 4));
    CHECK(sequence_of("beta") == 3 && sequence_of("") == 3 && sequence_of("stable") == 0);
    /* the same feed again: accepted (the check time moves); no new sequence row */
    OK(feed("beta", &seq, reason)); CHECK(seq == 3);
    /* signature: tampered text, a signature over the bare feed (no domain), no domain at all */
    message[message_bytes - 3] ^= 1;
    CHECK(feed("beta", &seq, reason) == -FS_EILSEQ && strstr(reason, "signature") && seq == 0);
    message[message_bytes - 3] ^= 1;
    uint8_t bare[4]; sign(message + UPDATE_FEED_DOMAIN_BYTES, message_bytes - UPDATE_FEED_DOMAIN_BYTES, bare);
    CHECK(update_cache_feed(&table, 2, message, message_bytes, bare, 4, "beta", -1, &seq, reason) == -FS_EILSEQ);
    CHECK(update_cache_feed(&table, 2, message + UPDATE_FEED_DOMAIN_BYTES, message_bytes - UPDATE_FEED_DOMAIN_BYTES, bare, 4,
                            "beta", -1, &seq, reason) == -FS_EINVAL);
    /* a feed for another channel than the caller names; malformed text */
    CHECK(feed("stable", &seq, reason) == -FS_EINVAL && strstr(reason, "channel"));
    /* Round 2: a channel this computer is not configured for (update.cfg,
     * default beta) is refused before its signature, FEED.TXT untouched: a
     * test channel only on a computer set to it explicitly. */
    make_feed("qemu", 50, "");
    CHECK(feed("qemu", &seq, reason) == -FS_EINVAL && strstr(reason, "not set to receive") && sequence_of("qemu") == 0);
    configure("beta");
    CHECK(feed("qemu", &seq, reason) == -FS_EINVAL && sequence_of("qemu") == 0);
    configure("qemu");
    OK(feed("qemu", &seq, reason)); CHECK(seq == 50 && sequence_of("qemu") == 50);
    make_feed("beta", 3, "");
    CHECK(feed("beta", &seq, reason) == -FS_EINVAL && strstr(reason, "not set to receive"));
    configure(NULL);                                      /* no settings file: the default channel */
    make_feed("beta", 3, ""); OK(feed("beta", &seq, reason)); CHECK(seq == 3);
    write_file("C:/System/Settings/update.cfg", "channel=\x01\n", 10);    /* unreadable settings: the default */
    OK(feed("beta", &seq, reason));
    configure("beta");
    make_feed("beta", 7, "\nmystery");
    CHECK(feed("beta", &seq, reason) == -FS_EINVAL);
    /* the same sequence with other bytes; an older sequence */
    make_feed("beta", 3, " bis");
    CHECK(feed("beta", &seq, reason) == -116 && strstr(reason, "same sequence"));
    make_feed("beta", 2, "");
    CHECK(feed("beta", &seq, reason) == -116 && strstr(reason, "older"));
    CHECK(sequence_of("beta") == 3);
    /* newer: accepted */
    make_feed("beta", 4, "");
    OK(feed("beta", &seq, reason)); CHECK(seq == 4 && sequence_of("beta") == 4);
    /* other channels (each configured in turn): each its own sequence; the ninth is refused */
    const char *channels[] = { "c1", "c2", "c3", "c4", "c5", "c6" };
    for (unsigned i = 0; i < 6; i++) { configure(channels[i]); make_feed(channels[i], 10 + i, ""); OK(feed(channels[i], &seq, reason)); }
    for (unsigned i = 0; i < 6; i++) CHECK(sequence_of(channels[i]) == 10 + i);
    CHECK(sequence_of("beta") == 4 && sequence_of("qemu") == 50);
    configure("c8"); make_feed("c8", 1, "");
    CHECK(feed("c8", &seq, reason) == -FS_EINVAL && strstr(reason, "channels"));
    configure("beta");
    /* a cut between the delete of FEEDSEQ.TXT and the rename of FEEDSEQ.NEW:
     * the complete new list is read */
    make_feed("beta", 5, ""); OK(feed("beta", &seq, reason));
    static char list[1024]; struct fat_entry e;   /* round 3: the whole list (eight rows are over 512 bytes) */ OK(vfs_stat(&table, "C:/System/Update/FEEDSEQ.TXT", &e));
    int h = vfs_open(&table, "C:/System/Update/FEEDSEQ.TXT", VFS_READ, VFS_DENY_WRITE, 0); CHECK(h >= 0);
    size_t got = 0; OK(vfs_read(&table, h, list, sizeof(list), &got)); OK(vfs_close(&table, h));
    write_file("C:/System/Update/FEEDSEQ.NEW", list, got);
    OK(vfs_delete(&table, "C:/System/Update/FEEDSEQ.TXT"));
    CHECK(sequence_of("beta") == 5);
    make_feed("beta", 4, ""); CHECK(feed("beta", &seq, reason) == -116);
    make_feed("beta", 6, ""); OK(feed("beta", &seq, reason));
    CHECK(present("C:/System/Update/FEEDSEQ.TXT") && !present("C:/System/Update/FEEDSEQ.NEW") && sequence_of("beta") == 6);
    /* Round 2: a sequence list that exists but cannot be read is not "no
     * feed yet": the feed is refused and nothing is written */
    h = vfs_open(&table, "C:/System/Update/FEEDSEQ.TXT", VFS_READ, VFS_DENY_WRITE, 0); CHECK(h >= 0);
    got = 0; OK(vfs_read(&table, h, list, sizeof(list), &got)); OK(vfs_close(&table, h));
    static char feed_text[4096]; size_t feed_bytes = 0;
    h = vfs_open(&table, "C:/System/Update/FEED.TXT", VFS_READ, VFS_DENY_WRITE, 0); CHECK(h >= 0);
    OK(vfs_read(&table, h, feed_text, sizeof(feed_text), &feed_bytes)); OK(vfs_close(&table, h));
    OK(vfs_delete(&table, "C:/System/Update/FEEDSEQ.TXT")); OK(vfs_mkdir(&table, "C:/System/Update/FEEDSEQ.TXT", 0));
    make_feed("beta", 7, "");
    CHECK(feed("beta", &seq, reason) < 0 && strstr(reason, "could not be read") && seq == 0);
    CHECK(file_is("C:/System/Update/FEED.TXT", feed_text, feed_bytes));
    OK(vfs_rmdir(&table, "C:/System/Update/FEEDSEQ.TXT")); write_file("C:/System/Update/FEEDSEQ.TXT", list, got);
    CHECK(sequence_of("beta") == 6);
    stop(s, true); bootlog_reset();
    printf("PASS fx-updatedist feeds: domain-prefixed signature, configured channel (qemu only when set), monotonic sequence, "
           "equal-sequence bytes, 8 channels, NEW fallback, unreadable list refuses\n");
}

/* ---- the package ---- */
#define PAYLOAD 9000u
static uint8_t package[20000]; static uint32_t package_bytes; static char package_hex[65];
static void build_package(bool good_signature)
{
    static uint8_t payload[PAYLOAD];
    for (unsigned i = 0; i < PAYLOAD; i++) payload[i] = (uint8_t)(i * 13 + 5);
    char ph[65]; hexof(payload, PAYLOAD, ph);
    char manifest[1024];
    int n = snprintf(manifest, sizeof(manifest),
        "cup=1\nversion=1.0 Beta 2\ncreated=2026-12-25T00:00:00Z\nbase_image_sha256=unknown\nbase_identity=%064x\ntarget_identity=%064x\n"
        "file replace %u %s /Programs/desktop\n", 1u, 2u, PAYLOAD, ph);
    CHECK(n > 0 && (size_t)n < sizeof(manifest));
    uint8_t sig[4]; sign(manifest, (size_t)n, sig);
    if (!good_signature) sig[0] ^= 0xff;
    uint32_t at = 0;
    memcpy(package, "CUP1", 4); fs_wr32(package + 4, (uint32_t)n); fs_wr32(package + 8, 4); fs_wr32(package + 12, PAYLOAD); at = 16;
    memcpy(package + at, manifest, (size_t)n); at += (uint32_t)n;
    memcpy(package + at, sig, 4); at += 4;
    memcpy(package + at, payload, PAYLOAD); at += PAYLOAD;
    package_bytes = at; hexof(package, package_bytes, package_hex);
}
static const char NAME[] = "ciukios-1.0-beta-2-from-1.0-beta-1-base.cup";
static int put(uint32_t from, uint32_t to, struct update_cache_state *st, char reason[96])
{
    /* An empty write at the end checks a whole download a cut left unverified. */
    if (from == to) return update_cache_write(&table, 2, from, 0, 0, st, reason);
    int e = 0;
    for (uint32_t at = from; at < to && !e;) {
        uint32_t n = to - at > 3000u ? 3000u : to - at;
        e = update_cache_write(&table, 2, at, package + at, n, st, reason);
        at += n;
    }
    return e;
}
/* The channel's next feed offers the package sha/size to this computer. */
static void offer(const char *sha, uint32_t size)
{
    snprintf(offer_sha, sizeof(offer_sha), "%s", sha); offer_size = size;
    char reason[96]; uint32_t seq;
    make_feed("beta", sequence_of("beta") + 1, ""); OK(feed("beta", &seq, reason));
}
static int64_t admit_now = -1;          /* round 4: the kernel clock passed to STAGE's admission (-1: not valid) */
static int admit(const char *expected, char reason[96])
{
    struct update_cache_state st; return update_cache_admit(&table, 2, "beta", expected, admit_now, &st, reason);
}
static void downloads(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    char reason[96]; struct update_cache_state st;
    set_identity();
    build_package(true);
    /* Round 2: the accepted feed (beta 6) offers its package to another
     * computer: nothing is selected, nothing is written */
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason) == -116 && strstr(reason, "does not offer"));
    CHECK(!st.selected && !present("C:/System/Update/Cache/PACKAGE.INF"));
    CHECK(update_cache_begin(&table, 2, "stable", package_hex, package_bytes, NAME, &st, reason) == -FS_EINVAL);
    /* bad descriptions */
    CHECK(update_cache_begin(&table, 2, "beta", "xyz", package_bytes, NAME, &st, reason) == -FS_EINVAL);
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, 4, NAME, &st, reason) == -FS_EINVAL);
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, "../x.cup", &st, reason) == -FS_EINVAL);
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, "package.exe", &st, reason) == -FS_EINVAL);
    /* nothing selected */
    CHECK(update_cache_write(&table, 2, 0, package, 10, &st, reason) == -FS_ENOENT);
    /* no room: the package and 16 MiB must fit */
    uint64_t free_bytes = 0; uint32_t cluster = 0; OK(vfs_free_space(&table, 2, &free_bytes, &cluster));
    uint32_t too_big = free_bytes > 0xffffffffull - UPDATE_CACHE_RESERVE ? 0xffffffffu : (uint32_t)(free_bytes - UPDATE_CACHE_RESERVE + 1);
    offer(package_hex, too_big);
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, too_big, NAME, &st, reason) == -FS_ENOSPC && strstr(reason, "free space"));
    CHECK(!present("C:/System/Update/Cache/PACKAGE.INF"));
    /* the feed names this package with another size or name: not offered */
    offer(package_hex, package_bytes);
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes + 1, NAME, &st, reason) == -116);
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, "other.cup", &st, reason) == -116);
    CHECK(admit(package_hex, reason) == -FS_ENOENT && strstr(reason, "completely"));
    /* select, append in order */
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason));
    CHECK(st.selected && !st.complete && st.total == package_bytes && !strcmp(st.name, NAME) && !strcmp(st.sha256, package_hex));
    OK(update_cache_info(&table, 2, "beta", &st)); CHECK(st.selected && st.held == 0);
    CHECK(update_cache_write(&table, 2, 5, package + 5, 10, &st, reason) == -34);
    OK(put(0, 6000, &st, reason)); CHECK(st.held == 6000 && !st.complete);
    CHECK(update_cache_write(&table, 2, 5000, package + 5000, 10, &st, reason) == -34);   /* not a rewrite */
    CHECK(update_cache_write(&table, 2, 6000, package, UPDATE_CACHE_WRITE_MAX + 1u, &st, reason) == -FS_EINVAL);
    /* resume: the same description keeps the bytes */
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason));
    CHECK(st.selected && st.held == 6000 && strstr(reason, "continues"));
    /* more than the package has */
    CHECK(update_cache_write(&table, 2, 6000, package + 6000, package_bytes - 6000 + 1, &st, reason) == -FS_EINVAL);
    OK(put(6000, package_bytes, &st, reason));
    CHECK(st.complete && st.held == package_bytes && strstr(reason, "verified"));
    CHECK(file_is("C:/System/Update/Cache/PACKAGE.CUP", package, package_bytes));
    OK(update_cache_info(&table, 2, "beta", &st)); CHECK(st.selected && st.complete && st.held == package_bytes);
    OK(update_cache_write(&table, 2, 0, package, 10, &st, reason)); CHECK(st.complete && strstr(reason, "already"));
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); CHECK(st.complete && strstr(reason, "already"));
    /* Round 2: the admission before STAGE (update_cache_admit) */
    OK(admit(package_hex, reason)); CHECK(strstr(reason, "can be installed"));
    char other[65]; snprintf(other, sizeof(other), "%064x", 0xabcu);
    CHECK(admit(other, reason) == -116 && strstr(reason, "not the update shown"));
    CHECK(admit("xyz", reason) == -FS_EINVAL);
    CHECK(update_cache_admit(&table, 2, "stable", package_hex, -1, &st, reason) == -FS_EINVAL);
    /* a standard user can neither replace the complete download with a
     * package the feed does not name nor clear it while it is offered */
    CHECK(update_cache_begin(&table, 2, "beta", other, package_bytes, NAME, &st, reason) == -116);
    CHECK(st.selected && st.complete && !strcmp(st.sha256, package_hex));
    CHECK(update_cache_clear(&table, 2, false, reason) == -FS_EACCES && strstr(reason, "administrator"));
    CHECK(file_is("C:/System/Update/Cache/PACKAGE.CUP", package, package_bytes));
    /* the DOS image: a record naming one this computer does not have */
    offer_dos = other; offer(package_hex, package_bytes);
    CHECK(admit(package_hex, reason) == -116 && strstr(reason, "no longer offers"));
    int e = vfs_mkdir(&table, "C:/System/DOS", 0); CHECK(!e || e == -FS_EEXIST);
    write_file("C:/System/DOS/UNIFIED.SHA", other, 64);
    OK(admit(package_hex, reason));
    char upper[65];                     /* uppercase hex: folded as the client folds it */
    for (int i = 0; i < 65; i++) upper[i] = other[i] >= 'a' && other[i] <= 'f' ? (char)(other[i] - 32) : other[i];
    write_file("C:/System/DOS/UNIFIED.SHA", upper, 64);
    OK(admit(package_hex, reason));
    upper[3] = 'G'; write_file("C:/System/DOS/UNIFIED.SHA", upper, 64);   /* not hex: no DOS image known */
    CHECK(admit(package_hex, reason) == -116);
    write_file("C:/System/DOS/UNIFIED.SHA", other, 64);
    offer_dos = "";
    /* stale: the newer feed offers another package; the cached one is not
     * staged, and a standard user may now remove it */
    offer(other, package_bytes);
    CHECK(admit(package_hex, reason) == -116 && strstr(reason, "no longer offers"));
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason) == -116);
    OK(update_cache_info(&table, 2, "beta", &st)); CHECK(st.selected && st.complete);
    OK(update_cache_clear(&table, 2, false, reason));
    OK(update_cache_info(&table, 2, "beta", &st)); CHECK(!st.selected && !present("C:/System/Update/Cache/PACKAGE.CUP"));
    /* an administrator clears an offered complete download */
    offer(package_hex, package_bytes);
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); OK(put(0, package_bytes, &st, reason));
    CHECK(update_cache_clear(&table, 2, false, reason) == -FS_EACCES);
    OK(update_cache_clear(&table, 2, true, reason)); CHECK(strstr(reason, "removed"));
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); OK(put(0, package_bytes, &st, reason));
    /* a package that grew past its record is not this download */
    write_file("C:/System/Update/Cache/PACKAGE.CUP", package, package_bytes);
    int h = vfs_open(&table, "C:/System/Update/Cache/PACKAGE.CUP", VFS_WRITE, VFS_DENY_ALL, 0); CHECK(h >= 0);
    uint64_t pos = 0; size_t done = 0; OK(vfs_seek(&table, h, package_bytes, VFS_SEEK_SET, &pos)); OK(vfs_write(&table, h, "x", 1, &done));
    OK(vfs_commit(&table, h)); OK(vfs_close(&table, h));
    OK(update_cache_info(&table, 2, "beta", &st)); CHECK(!st.selected && !st.complete);
    /* another package replaces the selection */
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); CHECK(st.held == 0 && strstr(reason, "starts"));
    /* a download whose bytes are not the declared hash: removed */
    OK(put(0, package_bytes - 1, &st, reason));
    package[package_bytes - 1] ^= 0x55;
    CHECK(update_cache_write(&table, 2, package_bytes - 1, package + package_bytes - 1, 1, &st, reason) == -FS_EILSEQ);
    CHECK(strstr(reason, "removed") && !st.selected);
    package[package_bytes - 1] ^= 0x55;
    CHECK(!present("C:/System/Update/Cache/PACKAGE.CUP") && !present("C:/System/Update/Cache/PACKAGE.INF"));
    /* the right hash but no valid package signature: removed too */
    build_package(false); offer(package_hex, package_bytes);
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason));
    CHECK(put(0, package_bytes, &st, reason) == -FS_EILSEQ && !st.selected);
    CHECK(!present("C:/System/Update/Cache/PACKAGE.CUP"));
    /* a declared size other than the container's: refused at the end */
    build_package(true);
    package[12] ^= 1;   /* payload_total in the header: the container no longer adds up */
    hexof(package, package_bytes, package_hex); offer(package_hex, package_bytes);
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason));
    CHECK(put(0, package_bytes, &st, reason) == -FS_EILSEQ);
    build_package(true); offer(package_hex, package_bytes);
    /* clear: a partial download, by anyone */
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); OK(put(0, 100, &st, reason));
    OK(update_cache_clear(&table, 2, false, reason));
    OK(update_cache_info(&table, 2, "beta", &st)); CHECK(!st.selected && !present("C:/System/Update/Cache/PACKAGE.CUP"));
    stop(s, true); bootlog_reset();
    printf("PASS fx-updatedist downloads: only the offered package (identity, DOS image, size, name, channel), descriptions, "
           "free space, ordered appends, resume, admission (incomplete, unexpected, stale), hash/signature/container checks "
           "remove, clear authority\n");
}

/* ---- rounds 3 and 4: a damaged record of accepted feeds, REPAIR, the feed's expiry ---- */
#define SEQ_PATH "C:/System/Update/FEEDSEQ.TXT"
#define SEQ_HEADER "# CiukiOS Update accepted feeds: channel sequence sha256\n"
static size_t read_text(const char *path, char *buf, size_t cap)
{
    size_t got = 0; int h = vfs_open(&table, path, VFS_READ, VFS_DENY_WRITE, 0); CHECK(h >= 0);
    if (h >= 0) { OK(vfs_read(&table, h, buf, cap - 1, &got)); OK(vfs_close(&table, h)); }
    buf[got] = 0; return got;
}
/* FEEDSEQ.TXT as the list `good` with the row of `channel` replaced by `row`
 * (rn bytes, NUL bytes allowed), then `tail` (tn bytes) appended. */
static void damage(const char *good, const char *channel, const char *row, size_t rn, const char *tail, size_t tn)
{
    static char out[4096]; size_t at = 0, cl = channel ? strlen(channel) : 0;
    for (const char *p = good; *p;) {
        const char *end = strchr(p, '\n'); size_t len = end ? (size_t)(end - p) + 1 : strlen(p);
        if (channel && !strncmp(p, channel, cl) && p[cl] == ' ') { memcpy(out + at, row, rn); at += rn; }
        else { memcpy(out + at, p, len); at += len; }
        p += len;
    }
    if (tn) { memcpy(out + at, tail, tn); at += tn; }
    write_file(SEQ_PATH, out, at);
}
static void set_list(const char *text) { write_file(SEQ_PATH, text, strlen(text)); }
static bool list_is(const char *text) { return file_is(SEQ_PATH, text, strlen(text)); }
static int repair(const char *channel, uint32_t given, char reason[96]) { return update_cache_repair(&table, 2, channel, given, reason); }
/* The SHA-256 of the feed text make_feed last built (a row's third field). */
static void feed_hex(char out[65]) { hexof(message + UPDATE_FEED_DOMAIN_BYTES, message_bytes - UPDATE_FEED_DOMAIN_BYTES, out); }
/* FEED of channel at sequence seq (built now); configure(back) after. */
static int feed_as(const char *channel, unsigned seq, const char *back, char reason[96])
{
    uint32_t got = 0; configure(channel); make_feed(channel, seq, "");
    int e = feed(channel, &got, reason);
    if (back) configure(back);
    return e;
}
/* Round 5: a new boot after FEED.TXT was lost too: neither the boot memory
 * nor FEED.TXT gives a floor, only the record does. */
static void lose_feed(void)
{
    update_cache_forget();
    remove_if("C:/System/Update/FEED.TXT"); remove_if("C:/System/Update/FEED.SIG");
}
/* A channel whose floor is unknown: FEED refused until REPAIR. */
static bool unknown(const char *channel)
{
    char reason[96]; int e = feed_as(channel, 1, "beta", reason);
    return e == -FS_EIO && strstr(reason, "administrator must repair");
}
static void round3(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    char reason[96]; uint32_t seq = 0; struct update_cache_state st;
    static char saved[1024], saved_feed[4096], list[1024], now_list[1024];
    configure("beta"); set_identity(); build_package(true);
    offer(package_hex, package_bytes);                 /* beta's accepted feed offers the package to this computer */
    read_text(SEQ_PATH, saved, sizeof(saved));
    size_t saved_feed_n = read_text("C:/System/Update/FEED.TXT", saved_feed, sizeof(saved_feed));
    unsigned beta = sequence_of("beta");
    CHECK(sequence_of("qemu") == 50 && beta < 50);
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "not damaged"));
    CHECK(file_is(SEQ_PATH, saved, strlen(saved)));     /* an undamaged list is left as it is */

    /* 1. beta's own row with a sequence field that cannot be read, in the
     * boot that accepted beta's feed: its floor is never the higher qemu
     * row's (round 4, finding 1); round 5, it is still known from the boot
     * memory and FEED.TXT. An older feed is refused, BEGIN and STAGE wait
     * for the next accepted feed (no row holds the floor). The new-boot case
     * without FEED.TXT (floor unknown, EIO until REPAIR) is round4() 2. */
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); OK(put(0, package_bytes, &st, reason));
    CHECK(st.complete); OK(admit(package_hex, reason));
    static const char bad_beta[] = "beta 1x2 zz\n";
    damage(saved, "beta", bad_beta, sizeof(bad_beta) - 1, 0, 0);
    size_t damaged_n = read_text(SEQ_PATH, list, sizeof(list));
    OK(update_cache_info(&table, 2, "beta", &st));
    CHECK(st.sequence == beta && st.damaged && !st.floor_unknown && sequence_of("qemu") == 50 && !unknown("beta") && !unknown("qemu"));
    make_feed("beta", beta - 1, "");
    CHECK(feed("beta", &seq, reason) == -116 && strstr(reason, "older") && seq == 0);
    CHECK(file_is(SEQ_PATH, list, damaged_n) && file_is("C:/System/Update/FEED.TXT", saved_feed, saved_feed_n));
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason) == -FS_ENOENT);
    CHECK(st.selected && st.complete);                 /* a refused BEGIN leaves the cache as it was */
    CHECK(admit(package_hex, reason) == -116 && strstr(reason, "check for updates"));
    /* REPAIR from FEED.TXT (and the boot memory): beta's row holds the floor
     * with FEED.TXT's SHA-256 again, so the download is offered again */
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "repaired"));
    char beta_hex[65]; hexof(saved_feed, saved_feed_n, beta_hex);
    char good_row[100]; snprintf(good_row, sizeof(good_row), "beta %u %s\n", beta, beta_hex);
    read_text(SEQ_PATH, now_list, sizeof(now_list));
    CHECK(strstr(now_list, good_row) && strstr(now_list, "qemu 50 ") && !strstr(now_list, "1x2") && sequence_of("beta") == beta);
    OK(admit(package_hex, reason));
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "not damaged"));
    /* the boot memory alone (FEED.TXT lost as well): a floor-only row */
    damage(saved, "beta", bad_beta, sizeof(bad_beta) - 1, 0, 0);
    remove_if("C:/System/Update/FEED.TXT"); remove_if("C:/System/Update/FEED.SIG");
    CHECK(!unknown("beta") && sequence_of("beta") == beta);
    CHECK(update_cache_clear(&table, 2, false, reason) == 0);   /* no accepted feed offers it: a standard user may remove it */
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "repaired"));
    read_text(SEQ_PATH, now_list, sizeof(now_list));
    char floor_row[100]; snprintf(floor_row, sizeof(floor_row), "beta %u %064u\n", beta, 0u);
    CHECK(strstr(now_list, floor_row) && strstr(now_list, "qemu 50 ") && !strstr(now_list, "1x2") && sequence_of("beta") == beta);
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "not damaged"));            /* a floor-only row is readable */
    make_feed("beta", beta - 1, ""); CHECK(feed("beta", &seq, reason) == -116 && strstr(reason, "older"));
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason) == -FS_ENOENT);  /* no accepted feed yet */
    snprintf(offer_sha, sizeof(offer_sha), "%s", package_hex); offer_size = package_bytes;
    make_feed("beta", beta, ""); OK(feed("beta", &seq, reason)); CHECK(seq == beta);   /* the floor's sequence: its bytes were unknown */
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); CHECK(st.selected);
    OK(update_cache_clear(&table, 2, true, reason));

    /* 2. another channel's damaged row is kept as it is through beta's
     * rewrite and keeps its own floor (round 4, finding 3); a new boot, so
     * that the boot memory (c3 12 from feeds()) does not hold c3 (round 5) */
    read_text(SEQ_PATH, list, sizeof(list));
    update_cache_forget();
    static const char bad_c3[] = "c3 7 nothex\n";
    damage(list, "c3", bad_c3, sizeof(bad_c3) - 1, 0, 0);
    CHECK(sequence_of("c3") == 7 && sequence_of("beta") == beta && !unknown("c3"));
    make_feed("beta", beta + 1, ""); OK(feed("beta", &seq, reason));   /* beta itself is not damaged */
    read_text(SEQ_PATH, list, sizeof(list));
    CHECK(strstr(list, "\nc3 7 nothex\n") && sequence_of("c3") == 7);
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "not damaged for this channel"));
    CHECK(file_is(SEQ_PATH, list, strlen(list)));
    CHECK(feed_as("c3", 6, "beta", reason) == -116 && strstr(reason, "older"));
    configure("c3");
    CHECK(update_cache_begin(&table, 2, "c3", package_hex, package_bytes, NAME, &st, reason) == -FS_ENOENT);
    configure("beta");
    OK(feed_as("c3", 12, "beta", reason)); CHECK(sequence_of("c3") == 12);   /* a genuine newer c3 feed is accepted */
    read_text(SEQ_PATH, list, sizeof(list)); CHECK(!strstr(list, "nothex"));
    offer(package_hex, package_bytes);                 /* beta's feed again (FEED.TXT was c3's) */

    /* 3. lines that cannot be parsed: no silent skip. A line naming no
     * channel leaves only the channels without a row of their own unknown
     * (c9); a list longer than the kernel writes leaves every channel
     * unknown; a channel's own damaged line counts for it alone. */
    read_text(SEQ_PATH, list, sizeof(list));
    unsigned cur = sequence_of("beta");
    char ninth[100]; snprintf(ninth, sizeof(ninth), "c9 5 %064u\n", 0u);
    char unterminated[100]; snprintf(unterminated, sizeof(unterminated), "c9 5 %064u", 0u);
    char dup[100]; snprintf(dup, sizeof(dup), "beta 3 %064u\n", 0u);
    static char longrow[1100]; memset(longrow, 'a', sizeof(longrow) - 1); longrow[sizeof(longrow) - 2] = '\n';
    enum { C9_UNKNOWN, C9_FLOOR5, C9_NONE };
    struct { const char *tail; size_t tn; bool beta_unknown; int c9; const char *what; } bad[] = {
        { "\n", 1, false, C9_UNKNOWN, "empty line" },
        { "%%% 5 abc\n", 10, false, C9_UNKNOWN, "unreadable channel" },
        { "# another comment\n", 18, false, C9_UNKNOWN, "second comment" },
        { "be\0ta 5 0\n", 10, false, C9_UNKNOWN, "NUL byte" },
        { "c9 5 1 2\n", 9, false, C9_UNKNOWN, "three spaces" },
        { longrow, sizeof(longrow) - 1, false, C9_UNKNOWN, "too long" },   /* round 5: beta keeps its boot memory and FEED.TXT */
        { dup, strlen(dup), false, C9_NONE, "duplicate beta row" },
        { ninth, strlen(ninth), false, C9_FLOOR5, "ninth row" },
        { unterminated, strlen(unterminated), false, C9_FLOOR5, "unterminated row" },
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        damage(list, 0, 0, 0, bad[i].tail, bad[i].tn);
        int b = update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason);
        if (b != (bad[i].beta_unknown ? -FS_EIO : 0)) printf("case %s: begin %d %s\n", bad[i].what, b, reason);
        CHECK(b == (bad[i].beta_unknown ? -FS_EIO : 0));
        OK(update_cache_clear(&table, 2, true, reason));
        make_feed("beta", cur, "");                    /* the accepted feed again, same bytes */
        int e = feed("beta", &seq, reason);
        if (bad[i].beta_unknown) CHECK(e == -FS_EIO && strstr(reason, "repair"));
        else OK(e);
        if (e != (bad[i].beta_unknown ? -FS_EIO : 0)) printf("case %s: feed %d %s\n", bad[i].what, e, reason);
        configure("c9"); make_feed("c9", 1, ""); int c = feed("c9", &seq, reason); configure("beta");
        int want = bad[i].c9 == C9_UNKNOWN ? -FS_EIO : bad[i].c9 == C9_FLOOR5 ? -116 : -FS_EINVAL;   /* EINVAL: a ninth channel */
        if (c != want) printf("case %s: c9 %d want %d (%s)\n", bad[i].what, c, want, reason);
        CHECK(c == want);
        if (bad[i].c9 == C9_FLOOR5) CHECK(sequence_of("c9") == 5);
        write_file(SEQ_PATH, list, strlen(list));
    }
    /* a damaged header line names no channel: beta (its own row) goes on and
     * keeps the line through its rewrite; REPAIR removes it */
    { char *nl = strchr(list, '\n'); CHECK(nl != NULL);
      static char head_damaged[1100]; static const char header[] = "# CiukiOS Update accepted feeds: channel sequence sha25X\n";
      size_t hn = strlen(header);
      memcpy(head_damaged, header, hn); strcpy(head_damaged + hn, nl + 1);
      write_file(SEQ_PATH, head_damaged, strlen(head_damaged));
      make_feed("beta", cur, ""); OK(feed("beta", &seq, reason));
      CHECK(unknown("c9"));
      make_feed("beta", cur + 1, ""); OK(feed("beta", &seq, reason));
      read_text(SEQ_PATH, now_list, sizeof(now_list));
      CHECK(!strncmp(now_list, SEQ_HEADER, strlen(SEQ_HEADER)) && strstr(now_list, "sha25X\n"));
      OK(repair("beta", 0, reason)); CHECK(strstr(reason, "repaired"));
      read_text(SEQ_PATH, now_list, sizeof(now_list)); CHECK(!strstr(now_list, "sha25X"));
      OK(repair("beta", 0, reason)); CHECK(strstr(reason, "not damaged"));
      CHECK(!unknown("c9")); }

    /* 4. the feed's expiry by the kernel clock (valid clock only) */
    size_t feed_n = read_text("C:/System/Update/FEED.TXT", saved_feed + 2048, 2048);
    unsigned top = sequence_of("beta");
    feed_now = 1805968800;                             /* 2027-03-25T10:00:00Z, the feed's expires */
    make_feed("beta", top + 1, "");
    CHECK(feed("beta", &seq, reason) == -FS_EINVAL && strstr(reason, "expired") && sequence_of("beta") == top);
    CHECK(file_is("C:/System/Update/FEED.TXT", saved_feed + 2048, feed_n));
    feed_now = 1893456000;                             /* 2030 */
    CHECK(feed("beta", &seq, reason) == -FS_EINVAL);
    feed_now = 1805968799;                             /* one second before: valid */
    OK(feed("beta", &seq, reason)); CHECK(seq == top + 1);
    feed_now = -1;                                     /* no valid kernel clock: the client reports it, the kernel cannot */
    make_feed("beta", top + 2, ""); OK(feed("beta", &seq, reason)); CHECK(seq == top + 2);
    char text[21]; update_feed_utc_text(1805968800, text); CHECK(!strcmp(text, "2027-03-25T10:00:00Z"));
    update_feed_utc_text(0, text); CHECK(!strcmp(text, "1970-01-01T00:00:00Z"));
    update_feed_utc_text(951782400, text); CHECK(!strcmp(text, "2000-02-29T00:00:00Z"));
    /* Round 4 (finding 4): STAGE's admission checks the accepted feed's
     * expiry by the kernel's valid clock, as FEED does */
    offer(package_hex, package_bytes);
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); OK(put(0, package_bytes, &st, reason));
    admit_now = 1805968799; OK(admit(package_hex, reason));
    admit_now = 1805968800; CHECK(admit(package_hex, reason) == -116 && strstr(reason, "expired"));
    admit_now = 1893456000; CHECK(admit(package_hex, reason) == -116 && strstr(reason, "expired"));
    admit_now = -1; OK(admit(package_hex, reason));     /* no valid clock: the client checks it */
    OK(update_cache_clear(&table, 2, true, reason));

    /* back to the list downloads() left (a new boot: the boot memory holds later feeds) */
    write_file(SEQ_PATH, saved, strlen(saved));
    write_file("C:/System/Update/FEED.TXT", saved_feed, saved_feed_n);
    update_cache_forget();
    CHECK(sequence_of("beta") == beta);
    stop(s, true); bootlog_reset();
    printf("PASS fx-updatedist rounds 3-4: damaged FEEDSEQ.TXT lines (a damaged sequence field leaves its channel unknown "
           "until REPAIR, never another channel's floor; another channel's damaged row kept as it is with its own floor; "
           "empty, unreadable, comment, NUL, spaced, long, duplicate, ninth, unterminated lines and a damaged header), "
           "REPAIR from the boot memory, expired feed by a valid kernel clock for FEED and STAGE\n");
}

/* Round 4: the review's cases on a single-channel record. */
static void round4(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    char reason[96]; uint32_t seq = 0; struct update_cache_state st;
    static char saved[1024], saved_feed[4096], list[1024];
    configure("beta"); set_identity(); build_package(true);
    read_text(SEQ_PATH, saved, sizeof(saved));
    size_t saved_feed_n = read_text("C:/System/Update/FEED.TXT", saved_feed, sizeof(saved_feed));
    snprintf(offer_sha, sizeof(offer_sha), "%s", package_hex); offer_size = package_bytes;
    char hex[65], row[400];

    /* 1. finding 1: only "beta 57 <hash>", one bad character in the hash.
     * Its own sequence is the floor: an older signed feed 3 is refused, 58
     * is accepted; INFO reports 57. */
    update_cache_forget();
    make_feed("beta", 57, ""); feed_hex(hex); hex[10] = 'x';
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\n", hex); set_list(row);
    CHECK(sequence_of("beta") == 57);
    make_feed("beta", 3, ""); CHECK(feed("beta", &seq, reason) == -116 && strstr(reason, "older") && list_is(row));
    make_feed("beta", 56, ""); CHECK(feed("beta", &seq, reason) == -116 && list_is(row));
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason) == -FS_ENOENT);   /* no accepted feed */
    make_feed("beta", 58, ""); OK(feed("beta", &seq, reason)); CHECK(seq == 58 && sequence_of("beta") == 58);
    feed_hex(hex); snprintf(row, sizeof(row), SEQ_HEADER "beta 58 %s\n", hex); CHECK(list_is(row));
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason));
    OK(put(0, package_bytes, &st, reason)); OK(admit(package_hex, reason));
    /* the same with the floor's own sequence on a new boot without FEED.TXT
     * (round 5: otherwise the boot memory and FEED.TXT hold 58): its bytes
     * are unknown, so the published feed 57 itself restores the record (TUF
     * 5.4.3.1) */
    make_feed("beta", 57, ""); feed_hex(hex); hex[63] = 'Z';
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\n", hex); set_list(row);
    CHECK(admit(package_hex, reason) == -116 && strstr(reason, "check for updates"));          /* no accepted feed: not "incomplete" */
    make_feed("beta", 57, ""); CHECK(feed("beta", &seq, reason) == -116 && strstr(reason, "older"));   /* round 5: the boot memory says 58 */
    lose_feed();
    make_feed("beta", 57, ""); OK(feed("beta", &seq, reason)); CHECK(seq == 57);
    make_feed("beta", 57, " bis"); CHECK(feed("beta", &seq, reason) == -116 && strstr(reason, "same sequence"));   /* now its bytes are known */
    OK(admit(package_hex, reason));
    OK(update_cache_clear(&table, 2, true, reason));
    /* REPAIR of a damaged hash keeps the row's own sequence (no boot memory
     * or FEED.TXT needed) */
    lose_feed();
    make_feed("beta", 57, ""); feed_hex(hex); hex[0] = '#';
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\n", hex); set_list(row);
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "repaired"));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %064u\n", 0u); CHECK(list_is(row));
    make_feed("beta", 3, ""); CHECK(feed("beta", &seq, reason) == -116);
    make_feed("beta", 57, ""); OK(feed("beta", &seq, reason));

    /* 2. the sequence field damaged ("beta 5x <hash>") on a new boot after
     * FEED.TXT was lost too (round 5: else FEED.TXT gives the floor): the
     * floor is unknown, FEED (older or newer) and BEGIN are refused until an
     * administrator repairs; REPAIR without a sequence is refused (nothing
     * seen in this boot), with one it writes a floor-only row (finding 2).
     * Round 5: the variants with one space name no channel (LINE_NONE), with
     * the same effect on a single-channel record. */
    lose_feed();
    make_feed("beta", 57, ""); feed_hex(hex);
    static const char *const damaged_seq[] = { "beta 5x %s\n", "beta %s\n", "beta 57\n", "beta 5%s\n", "beta  %s\n" };
    for (unsigned i = 0; i < sizeof(damaged_seq) / sizeof(*damaged_seq); i++) {
        char one[160]; snprintf(one, sizeof(one), damaged_seq[i], hex);
        snprintf(row, sizeof(row), SEQ_HEADER "%s", one); set_list(row);
        if (!unknown("beta")) printf("damaged sequence case %u: %s", i, one);
        struct update_cache_state info; OK(update_cache_info(&table, 2, "beta", &info));
        CHECK(unknown("beta") && sequence_of("beta") == 0 && info.damaged && info.floor_unknown);
        make_feed("beta", 3, ""); CHECK(feed("beta", &seq, reason) == -FS_EIO);
        make_feed("beta", 900, ""); CHECK(feed("beta", &seq, reason) == -FS_EIO && list_is(row));
        CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason) == -FS_EIO);
        CHECK(repair("beta", 0, reason) == -FS_EINVAL && strstr(reason, "administrator must give") && list_is(row));
        CHECK(repair("", 0, reason) == -FS_EINVAL);   /* "" is the configured channel */
    }
    CHECK(repair("Beta!", 57, reason) == -FS_EINVAL && strstr(reason, "channel name") && list_is(row));
    OK(repair("beta", 57, reason)); CHECK(strstr(reason, "repaired"));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %064u\n", 0u); CHECK(list_is(row) && sequence_of("beta") == 57);
    make_feed("beta", 3, ""); CHECK(feed("beta", &seq, reason) == -116 && strstr(reason, "older"));    /* after repair an older feed stays refused */
    make_feed("beta", 56, ""); CHECK(feed("beta", &seq, reason) == -116);
    make_feed("beta", 57, ""); OK(feed("beta", &seq, reason)); CHECK(seq == 57);
    feed_hex(hex); snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\n", hex); CHECK(list_is(row));
    OK(repair("beta", 3, reason)); CHECK(strstr(reason, "not damaged") && list_is(row));   /* a sound record is never lowered */

    /* 3. the boot memory: a sequence the kernel saw for beta in this boot
     * (a clean row, an accepted feed) recovers a damaged sequence field; an
     * administrator's lower sequence never lowers it. Round 5: the floor is
     * known (the boot memory), so FEED keeps refusing older feeds without a
     * repair, and the given sequence is not used at all */
    make_feed("beta", 60, ""); OK(feed("beta", &seq, reason));
    char hex60[65]; feed_hex(hex60); snprintf(row, sizeof(row), SEQ_HEADER "beta 6x %s\n", hex60); set_list(row);
    remove_if("C:/System/Update/FEED.TXT"); remove_if("C:/System/Update/FEED.SIG");   /* the boot memory alone */
    CHECK(!unknown("beta") && sequence_of("beta") == 60);
    make_feed("beta", 59, ""); CHECK(feed("beta", &seq, reason) == -116 && list_is(row));
    OK(repair("beta", 10, reason));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 60 %064u\n", 0u); CHECK(list_is(row));
    make_feed("beta", 59, ""); CHECK(feed("beta", &seq, reason) == -116);
    make_feed("beta", 60, ""); OK(feed("beta", &seq, reason));
    /* round 5 (finding 3, probe H): a higher administrator sequence never raises a known floor */
    set_list(SEQ_HEADER "beta 6x 0\n"); OK(repair("beta", 70, reason));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 60 %s\n", hex60); CHECK(list_is(row));       /* FEED.TXT's own row */
    make_feed("beta", 59, ""); CHECK(feed("beta", &seq, reason) == -116);
    make_feed("beta", 61, ""); OK(feed("beta", &seq, reason));

    /* 4. finding 3: another channel's damaged rows are kept as they are and
     * never borrow the active channel's sequence; a higher leftover row of
     * another channel never refuses the active one (a new boot without
     * FEED.TXT, which would hold beta 61) */
    lose_feed();
    make_feed("beta", 7, ""); feed_hex(hex);
    char three[400];
    snprintf(three, sizeof(three), SEQ_HEADER "beta 7 %s\nqemu 1x %064u\nc3 900 nothex\n", hex, 5u);
    set_list(three);
    CHECK(sequence_of("c3") == 900 && sequence_of("beta") == 7 && unknown("qemu") && !unknown("beta"));
    make_feed("beta", 8, ""); OK(feed("beta", &seq, reason)); CHECK(seq == 8);
    feed_hex(hex); snprintf(three, sizeof(three), SEQ_HEADER "beta 8 %s\nqemu 1x %064u\nc3 900 nothex\n", hex, 5u);
    CHECK(list_is(three));                             /* the other lines byte for byte */
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "not damaged for this channel") && list_is(three));
    CHECK(feed_as("c3", 899, "beta", reason) == -116 && list_is(three));
    OK(feed_as("c3", 901, "beta", reason));
    read_text(SEQ_PATH, list, sizeof(list)); CHECK(!strstr(list, "nothex") && strstr(list, "qemu 1x ") && strstr(list, "c3 901 "));
    configure("qemu");
    CHECK(repair("", 0, reason) == -FS_EINVAL);        /* qemu's sequence was never seen in this boot */
    OK(repair("", 40, reason));
    CHECK(feed_as("qemu", 39, "qemu", reason) == -116);
    OK(feed_as("qemu", 40, "beta", reason));
    read_text(SEQ_PATH, list, sizeof(list)); CHECK(!strstr(list, "1x") && strstr(list, "beta 8 ") && strstr(list, "c3 901 "));

    /* 5. a line that may hold other rows (an LF lost between two rows) names
     * no channel: beta, whose row it held, is unknown; REPAIR removes it and
     * gives the channels seen in this boot their floor back */
    lose_feed(); remove_if(SEQ_PATH);                  /* round 5: a header-only list is damage; start from none */
    OK(feed_as("qemu", 50, "beta", reason)); feed_hex(hex);
    char qemu_hex[65]; memcpy(qemu_hex, hex, sizeof(qemu_hex));
    make_feed("beta", 57, ""); OK(feed("beta", &seq, reason)); feed_hex(hex);     /* seen: qemu 50, beta 57 */
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %sqemu 50 %s\n", hex, qemu_hex); set_list(row);
    /* round 5: the boot memory (and FEED.TXT for beta) still gives both floors */
    CHECK(!unknown("beta") && !unknown("qemu") && sequence_of("beta") == 57 && sequence_of("qemu") == 50);
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "repaired; other channels may have lost their record"));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\nqemu 50 %064u\n", hex, 0u); CHECK(list_is(row) && !unknown("qemu"));
    CHECK(feed_as("qemu", 49, "beta", reason) == -116);
    /* on a new boot without FEED.TXT, the same merged line leaves both unknown */
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %sqemu 50 %s\n", hex, qemu_hex); set_list(row); lose_feed();
    CHECK(unknown("beta") && unknown("qemu") && sequence_of("beta") == 0);

    /* 6. a list longer than the kernel writes: every channel unknown, even
     * one with a clean row; REPAIR keeps the clean rows, gives the other
     * damaged channels their known floor, drops the rest and says so */
    { static char longlist[1400]; lose_feed(); make_feed("beta", 57, ""); feed_hex(hex);
      int n = snprintf(longlist, sizeof(longlist), SEQ_HEADER "beta 57 %s\nc3 9 nothex\nc4 4x\n", hex);
      while (n < 1300) longlist[n++] = 'z';
      longlist[n++] = '\n'; longlist[n] = 0;
      set_list(longlist);
      CHECK(unknown("beta") && unknown("c3"));
      CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason) == -FS_EIO);
      OK(repair("beta", 0, reason)); CHECK(strstr(reason, "lost their record"));
      snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\nc3 9 %064u\n", hex, 0u); CHECK(list_is(row));
      CHECK(!unknown("beta") && sequence_of("c3") == 9); }

    /* back to the list rounds 1-3 left */
    write_file(SEQ_PATH, saved, strlen(saved));
    write_file("C:/System/Update/FEED.TXT", saved_feed, saved_feed_n);
    update_cache_forget();
    stop(s, true); bootlog_reset();
    printf("PASS fx-updatedist round 4: a channel's floor is its own (single channel, one bad hash character: feed 3 refused, "
           "58 and the floor's own 57 accepted); a damaged sequence field refuses FEED and BEGIN until REPAIR, which needs "
           "the boot memory or the administrator's sequence and writes a floor-only row (older feeds refused after it); "
           "other channels' damaged rows kept byte for byte; merged and over-long lists; STAGE checks expiry\n");
}

/* Round 5: review r4's probes A-H (build/codex/evidence/r4probe/t.c), each
 * of which was accepted or wrongly refused on 3b10944eb, and the other
 * round 5 rules. "beta 57" is the last accepted feed: FEED.TXT, FEED.SIG and
 * the row, written by fresh57(). */
static char hex57[65];
static void fresh57(void)
{
    char reason[96]; uint32_t seq = 0;
    lose_feed(); remove_if(SEQ_PATH); remove_if("C:/System/Update/FEEDSEQ.NEW");
    make_feed("beta", 57, ""); OK(feed("beta", &seq, reason)); CHECK(seq == 57);
    feed_hex(hex57);
    char row[200]; snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\n", hex57); CHECK(list_is(row));
}
static int feed_seq(unsigned sequence, char reason[96])
{
    uint32_t seq = 0; make_feed("beta", sequence, ""); return feed("beta", &seq, reason);
}
static struct update_cache_state info_of(const char *channel)
{
    struct update_cache_state st; OK(update_cache_info(&table, 2, channel, &st)); return st;
}
static void round5(void)
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    char reason[96], row[400]; struct update_cache_state st;
    static char saved[1024], saved_feed[4096], saved_sig[16];
    configure("beta"); set_identity(); build_package(true);
    read_text(SEQ_PATH, saved, sizeof(saved));
    size_t saved_feed_n = read_text("C:/System/Update/FEED.TXT", saved_feed, sizeof(saved_feed));
    size_t saved_sig_n = present("C:/System/Update/FEED.SIG") ? read_text("C:/System/Update/FEED.SIG", saved_sig, sizeof(saved_sig)) : 0;
    snprintf(offer_sha, sizeof(offer_sha), "%s", package_hex); offer_size = package_bytes;

    /* A: one character of the channel field changed into another valid name
     * ("bfta"): beta's floor is FEED.TXT's (a row holds its SHA-256), INFO
     * says 57 and damaged; feed 3 refused, 58 accepted */
    fresh57(); update_cache_forget();
    snprintf(row, sizeof(row), SEQ_HEADER "bfta 57 %s\n", hex57); set_list(row);
    st = info_of("beta"); CHECK(st.sequence == 57 && st.damaged && !st.floor_unknown);
    CHECK(feed_seq(3, reason) == -116 && strstr(reason, "older") && list_is(row));
    OK(feed_seq(58, reason)); CHECK(sequence_of("beta") == 58);

    /* B: the list cut inside the channel field ("bet", no LF): a line naming
     * no channel; FEED.TXT gives 57. Without FEED.TXT (new boot): unknown */
    fresh57(); update_cache_forget();
    set_list(SEQ_HEADER "bet");
    CHECK(feed_seq(3, reason) == -116 && list_is(SEQ_HEADER "bet") && sequence_of("beta") == 57);
    lose_feed();
    CHECK(feed_seq(3, reason) == -FS_EIO && strstr(reason, "repair") && sequence_of("beta") == 0);

    /* C: the list cut to its header (a list the kernel never writes): rows
     * lost; FEED.TXT gives 57; without it every channel is unknown */
    fresh57(); update_cache_forget();
    set_list(SEQ_HEADER);
    st = info_of("beta"); CHECK(st.sequence == 57 && st.damaged && !st.floor_unknown);
    CHECK(feed_seq(3, reason) == -116 && list_is(SEQ_HEADER));
    lose_feed();
    st = info_of("beta"); CHECK(st.sequence == 0 && st.damaged && st.floor_unknown);
    CHECK(feed_seq(3, reason) == -FS_EIO && list_is(SEQ_HEADER));
    write_file(SEQ_PATH, "", 0);                       /* an empty FEEDSEQ.TXT too */
    CHECK(feed_seq(3, reason) == -FS_EIO);

    /* D: the same boot accepted 57, then FEEDSEQ.TXT was lost: the boot
     * memory and FEED.TXT keep 57; after a restart FEED.TXT alone does, and
     * REPAIR needs no sequence; with FEED.SIG damaged too it is unknown */
    fresh57();
    remove_if(SEQ_PATH);
    CHECK(feed_seq(3, reason) == -116 && strstr(reason, "older") && !present(SEQ_PATH));
    update_cache_forget();
    st = info_of("beta"); CHECK(st.sequence == 57 && st.damaged && !st.floor_unknown);
    CHECK(feed_seq(56, reason) == -116);
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "repaired; other channels may have lost their record"));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\n", hex57); CHECK(list_is(row));
    CHECK(feed_seq(56, reason) == -116);
    OK(feed_seq(57, reason)); CHECK(list_is(row));    /* FEED.TXT's own bytes: the accepted feed again */
    fresh57(); update_cache_forget(); remove_if(SEQ_PATH);
    write_file("C:/System/Update/FEED.SIG", "\x01\x02\x03\x04", 4);
    st = info_of("beta"); CHECK(st.floor_unknown);
    CHECK(feed_seq(3, reason) == -FS_EIO && feed_seq(900, reason) == -FS_EIO && !present(SEQ_PATH));
    CHECK(repair("beta", 0, reason) == -FS_EINVAL && strstr(reason, "administrator must give"));
    /* the lost list next to beta's FEED.TXT: a newer beta feed is accepted and
     * the rewrite keeps saying that the rows were lost, so another channel
     * (configured later by an administrator) stays unknown until REPAIR */
    fresh57(); update_cache_forget(); remove_if(SEQ_PATH);
    OK(feed_seq(58, reason));
    char list[1024]; read_text(SEQ_PATH, list, sizeof(list));
    CHECK(strstr(list, "\n# rows lost") && strstr(list, "beta 58 ") && unknown("qemu") && !unknown("beta"));
    OK(repair("beta", 0, reason)); CHECK(strstr(reason, "may have lost"));
    read_text(SEQ_PATH, list, sizeof(list)); CHECK(!strstr(list, "# rows lost") && !unknown("qemu"));

    /* E: one digit of the sequence changed (57 -> 17): the row still holds
     * FEED.TXT's SHA-256, so FEED.TXT says 57; REPAIR restores the row */
    fresh57(); update_cache_forget();
    snprintf(row, sizeof(row), SEQ_HEADER "beta 17 %s\n", hex57); set_list(row);
    st = info_of("beta"); CHECK(st.sequence == 57 && st.damaged && !st.floor_unknown);
    CHECK(feed_seq(20, reason) == -116 && list_is(row));
    CHECK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason) == -FS_ENOENT);
    OK(repair("beta", 0, reason));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\n", hex57); CHECK(list_is(row));
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason)); OK(update_cache_clear(&table, 2, true, reason));

    /* F: the configured channel's only row damaged into a line naming no
     * channel ("bEta"). With FEED.TXT the floor is known: an older feed is
     * ESTALE, and a REPAIR of another channel may remove the line because
     * beta keeps 57 (its row is written back from FEED.TXT). On a new boot
     * without FEED.TXT, REPAIR of another channel is refused: repair the
     * configured channel first; nothing is written, beta 3 stays refused */
    fresh57(); update_cache_forget();
    snprintf(row, sizeof(row), SEQ_HEADER "bEta 57 %s\n", hex57); set_list(row);
    CHECK(feed_seq(3, reason) == -116);
    OK(repair("qemu", 5, reason));
    read_text(SEQ_PATH, list, sizeof(list));
    char want[200]; snprintf(want, sizeof(want), "beta 57 %s\n", hex57);
    CHECK(strstr(list, want) && strstr(list, "qemu 5 0000") && !strstr(list, "bEta"));
    CHECK(feed_seq(3, reason) == -116 && feed_as("qemu", 4, "beta", reason) == -116);
    lose_feed(); set_list(row);
    CHECK(feed_seq(3, reason) == -FS_EIO);
    CHECK(repair("qemu", 5, reason) == -FS_EINVAL && strstr(reason, "configured update channel first") && list_is(row));
    CHECK(feed_seq(3, reason) == -FS_EIO && list_is(row));
    OK(repair("beta", 57, reason)); CHECK(feed_seq(3, reason) == -116);   /* the configured channel first, then the other */
    OK(repair("qemu", 5, reason));
    /* a REPAIR of another channel with its own damage only (no line naming
     * no channel) needs nothing of the configured channel */
    set_list(SEQ_HEADER "qemu 5x 0\n"); lose_feed();
    OK(repair("qemu", 6, reason)); CHECK(list_is(SEQ_HEADER "qemu 6 0000000000000000000000000000000000000000000000000000000000000000\n"));

    /* G: a floor-only row at 57. With FEED.TXT (beta 57) the bytes at the
     * floor are known: other bytes at 57 are refused. Without it, D1: the
     * same sequence is accepted (its bytes unknown) */
    fresh57(); update_cache_forget();
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %064u\n", 0u); set_list(row);
    uint32_t got = 0;
    make_feed("beta", 57, " other"); CHECK(feed("beta", &got, reason) == -116 && strstr(reason, "same sequence") && list_is(row));
    OK(feed_seq(57, reason));                          /* FEED.TXT's bytes are */
    set_list(row); lose_feed();
    make_feed("beta", 57, " other"); OK(feed("beta", &got, reason)); CHECK(got == 57);

    /* H: an administrator's mistyped sequence never raises a known floor (the
     * stored feed, or the boot memory); the next real feed is accepted */
    fresh57(); update_cache_forget();
    set_list(SEQ_HEADER "beta 5x 0\n");
    st = info_of("beta"); CHECK(st.sequence == 57 && st.damaged && !st.floor_unknown);
    OK(repair("beta", 570000, reason));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %s\n", hex57); CHECK(list_is(row));
    OK(repair("beta", 57, reason)); CHECK(strstr(reason, "not damaged"));
    OK(feed_seq(58, reason)); CHECK(sequence_of("beta") == 58);
    fresh57(); remove_if("C:/System/Update/FEED.TXT"); remove_if("C:/System/Update/FEED.SIG");   /* the boot memory alone */
    set_list(SEQ_HEADER "beta 5x 0\n");
    OK(repair("beta", 570000, reason));
    snprintf(row, sizeof(row), SEQ_HEADER "beta 57 %064u\n", 0u); CHECK(list_is(row));
    OK(feed_seq(58, reason));
    /* with nothing known (new boot, no FEED.TXT) the given sequence is the
     * only floor there is: INFO says unknown first (ciuki-update repair
     * prints floor=unknown before writing) */
    set_list(SEQ_HEADER "beta 5x 0\n"); lose_feed();
    st = info_of("beta"); CHECK(st.floor_unknown && st.damaged && st.sequence == 0);
    OK(repair("beta", 57, reason)); CHECK(sequence_of("beta") == 57 && !info_of("beta").damaged);

    /* rule 2: a damaged line names a channel only with exactly two spaces */
    static const char *const unnamed[] = { "betax57 %s\n", "beta 57\n", "beta%s\n", "beta 57 %s extra\n", "beta 5 7 %s\n" };
    for (unsigned i = 0; i < sizeof(unnamed) / sizeof(*unnamed); i++) {
        char one[200]; snprintf(one, sizeof(one), unnamed[i], hex57);
        snprintf(row, sizeof(row), SEQ_HEADER "qemu 9 %064u\n%s", 0u, one);
        set_list(row); lose_feed();
        bool qemu_known = !unknown("qemu");            /* qemu's own row: still known */
        bool beta_unknown = unknown("beta");           /* the line may have been beta's row */
        if (!qemu_known || !beta_unknown) printf("rule 2 case %u: %s", i, one);
        CHECK(qemu_known && beta_unknown);
    }
    /* exactly two spaces: the line is its first field's (here an unknown floor of "bfta" only) */
    snprintf(row, sizeof(row), SEQ_HEADER "beta 9 %064u\nbfta 5x %s\n", 0u, hex57); set_list(row); lose_feed();
    CHECK(!unknown("beta") && sequence_of("beta") == 9 && unknown("bfta"));

    /* INFO without the update flag never changes the boot memory */
    fresh57(); update_cache_forget(); remove_if("C:/System/Update/FEED.TXT");
    st = info_of("beta"); CHECK(st.sequence == 57 && !st.damaged);
    set_list(SEQ_HEADER "beta 5x 0\n");
    st = info_of("beta"); CHECK(st.floor_unknown);    /* INFO above did not remember 57 */

    /* back to the list rounds 1-4 left */
    write_file(SEQ_PATH, saved, strlen(saved));
    write_file("C:/System/Update/FEED.TXT", saved_feed, saved_feed_n);
    if (saved_sig_n) write_file("C:/System/Update/FEED.SIG", saved_sig, saved_sig_n); else remove_if("C:/System/Update/FEED.SIG");
    update_cache_forget();
    stop(s, true); bootlog_reset();
    printf("PASS fx-updatedist round 5: a channel's floor is the highest of its record, the boot memory and its authentic FEED.TXT "
           "(probes A-H: changed channel name, cut list, header-only list, lost list, changed digit, unnamed line with another "
           "channel's REPAIR refused, equal bytes known at the floor, a mistyped sequence never raises a known floor); a damaged line "
           "names a channel only with two spaces; lost rows stay marked until REPAIR; INFO flags\n");
}

/* ---- power cuts ---- */
static void scans_clean(void)
{
    for (unsigned copy = 0; copy < 2; copy++) {
        struct scan_result scan = independent_scan(media[0].fd, copy);
        CHECK(!scan.lost && !scan.crosslinks && !scan.corrupt && !scan.divergent && !scan.dirty);
    }
}
static uint32_t cut_from;
static int write_work(void)
{
    char reason[96]; struct update_cache_state st;
    return update_cache_write(&table, 2, cut_from, package + cut_from, package_bytes - cut_from, &st, reason);
}
static int feed_work(void) { char reason[96]; uint32_t seq; return feed("beta", &seq, reason); }
static unsigned count_events(int (*work)(void))
{
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    unsigned base = media[0].events; OK(work()); unsigned events = media[0].events - base;
    stop(s, false); fake_reset(&media[0]); bootlog_reset();
    return events;
}
static void cut_every_event(const char *what, int (*work)(void), void (*after)(void))
{
    update_cache_forget(); unsigned events = count_events(work);
    CHECK(events > 0);
    for (unsigned cut = 1; cut <= events; cut++) {
        update_cache_forget();                         /* round 5: the baseline's boot */
        struct storage *s = start(); OK(storage_enable_write(s, 2));
        media[0].cut_at = media[0].events + cut;
        int e = work();
        CHECK(media[0].cut && (e < 0 || cut == events));
        media[0].cut = true; stop(s, false); fake_power_loss(&media[0]); bootlog_reset();
        update_cache_forget();                         /* the power cut restarts: nothing seen in the new boot */
        s = start(); OK(storage_enable_write(s, 2));
        after();
        stop(s, true); bootlog_reset();
        scans_clean();
        fake_reset(&media[0]);
    }
    printf("PASS fx-updatedist %s cuts: %u device events, consistent and resumed after each, two clean FAT scans\n", what, events);
    fflush(stdout);
}
static void after_write_cut(void)
{
    char reason[96]; struct update_cache_state st;
    OK(update_cache_info(&table, 2, "beta", &st));
    CHECK(st.selected && st.held >= cut_from && st.held <= package_bytes);
    if (st.complete) CHECK(file_is("C:/System/Update/Cache/PACKAGE.CUP", package, package_bytes));
    /* the resumed client: BEGIN with the same description, then from held on */
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason));
    CHECK(st.selected && st.held >= cut_from);
    if (!st.complete) OK(put(st.held, package_bytes, &st, reason));
    CHECK(st.complete && file_is("C:/System/Update/Cache/PACKAGE.CUP", package, package_bytes));
}
static unsigned cut_base;
static void after_feed_cut(void)
{
    /* the previous sequence or the new one, never lower, never lost */
    unsigned seq = sequence_of("beta");
    CHECK(seq == cut_base || seq == cut_base + 2);
    char reason[96]; uint32_t got;
    OK(feed("beta", &got, reason)); CHECK(got == cut_base + 2 && sequence_of("beta") == cut_base + 2);
    make_feed("beta", cut_base, ""); CHECK(feed("beta", &got, reason) == -116);
    make_feed("beta", cut_base + 2, "");
}
/* Round 5 (rule 8): a feed while the list keeps other channels' damaged
 * lines and a line naming no channel; they survive every cut byte for byte. */
static const char KEPT[] = "c3 7 nothex\n%%% junk\n";
/* The list as the kernel reads it: a cut between the delete and the rename
 * leaves only FEEDSEQ.NEW (until the next rewrite). */
static void read_list(char *buf, size_t cap)
{
    read_text(present(SEQ_PATH) ? SEQ_PATH : "C:/System/Update/FEEDSEQ.NEW", buf, cap);
}
static void after_kept_cut(void)
{
    char list[1024]; read_list(list, sizeof(list));
    CHECK(strstr(list, KEPT) != NULL);
    after_feed_cut();
    read_list(list, sizeof(list));
    CHECK(strstr(list, KEPT) != NULL && feed_as("c3", 6, "beta", 0) == -116);
    make_feed("beta", cut_base + 2, "");               /* the next cut's work */
}
/* REPAIR of an unknown floor (no FEED.TXT) with the administrator's
 * sequence: after any cut the floor is unknown (the old list) or the given
 * one, never lower; the repair then completes. */
static uint32_t cut_given;
static int repair_work(void) { char reason[96]; return repair("beta", cut_given, reason); }
static void after_repair_cut(void)
{
    char reason[96]; uint32_t got = 0;
    make_feed("beta", cut_given - 1, "");
    int e = feed("beta", &got, reason);
    CHECK(e == -FS_EIO || e == -116);
    OK(repair("beta", cut_given, reason));
    CHECK(feed("beta", &got, reason) == -116);
    make_feed("beta", cut_given, ""); OK(feed("beta", &got, reason)); CHECK(sequence_of("beta") == cut_given);
}
/* REPAIR after a restart whose floor FEED.TXT gives (no sequence): an older
 * feed is refused before, after and across every cut. */
static void after_repair_feed_cut(void)
{
    char reason[96]; uint32_t got = 0;
    make_feed("beta", cut_base - 1, ""); CHECK(feed("beta", &got, reason) == -116);
    OK(repair("beta", 0, reason));
    char row[200], hex[65]; make_feed("beta", cut_base, ""); feed_hex(hex);
    snprintf(row, sizeof(row), "beta %u %s\n", cut_base, hex);
    char list[1024]; read_list(list, sizeof(list)); CHECK(strstr(list, row) != NULL);
    make_feed("beta", cut_base - 1, ""); CHECK(feed("beta", &got, reason) == -116);
}
/* The first feed of a computer: the list is written before FEED.TXT, so a
 * cut never leaves a damaged record (no EIO), only none or the new one. */
static void after_first_cut(void)
{
    struct update_cache_state st; OK(update_cache_info(&table, 2, "beta", &st));
    CHECK(!st.floor_unknown && (st.sequence == 0 || st.sequence == 3));
    char reason[96]; uint32_t got = 0;
    make_feed("beta", 3, ""); OK(feed("beta", &got, reason)); CHECK(got == 3 && sequence_of("beta") == 3);
    make_feed("beta", 2, ""); CHECK(feed("beta", &got, reason) == -116);
    make_feed("beta", 3, "");
}
static void cuts(void)
{
    build_package(true);
    /* baseline: half the package held (a whole chunk written, the rest to come) */
    struct storage *s = start(); OK(storage_enable_write(s, 2));
    char reason[96]; struct update_cache_state st;
    OK(update_cache_clear(&table, 2, true, reason));
    offer(package_hex, package_bytes); cut_base = sequence_of("beta");
    OK(update_cache_begin(&table, 2, "beta", package_hex, package_bytes, NAME, &st, reason));
    cut_from = package_bytes / 2; OK(put(0, cut_from, &st, reason));
    stop(s, true); media[0].undo_count = 0; fake_power_loss(&media[0]); bootlog_reset();
    cut_every_event("completing write", write_work, after_write_cut);
    /* the feed record: the accepted sequence, then a feed two above it */
    make_feed("beta", cut_base + 2, "");
    cut_every_event("feed", feed_work, after_feed_cut);
    /* round 5 (rule 8): the same feed while the list keeps damaged lines */
    s = start(); OK(storage_enable_write(s, 2));
    { char list[1024]; read_text(SEQ_PATH, list, sizeof(list));
      static char with[1100]; snprintf(with, sizeof(with), "%s%s", list, KEPT); set_list(with); }
    stop(s, true); media[0].undo_count = 0; fake_power_loss(&media[0]); bootlog_reset();
    make_feed("beta", cut_base + 2, "");
    cut_every_event("feed with kept damaged lines", feed_work, after_kept_cut);
    /* REPAIR: FEED.TXT gives the floor (no sequence) */
    s = start(); OK(storage_enable_write(s, 2));
    set_list(SEQ_HEADER "beta 5x zz\n");
    stop(s, true); media[0].undo_count = 0; fake_power_loss(&media[0]); bootlog_reset();
    cut_given = 0;
    cut_every_event("repair from FEED.TXT", repair_work, after_repair_feed_cut);
    /* REPAIR: unknown floor, the administrator's sequence */
    s = start(); OK(storage_enable_write(s, 2));
    set_list(SEQ_HEADER "beta 5x zz\nc3 7 nothex\n");
    remove_if("C:/System/Update/FEED.TXT"); remove_if("C:/System/Update/FEED.SIG");
    stop(s, true); media[0].undo_count = 0; fake_power_loss(&media[0]); bootlog_reset();
    cut_given = cut_base + 5;
    cut_every_event("repair with a given sequence", repair_work, after_repair_cut);
    /* the first feed of a computer */
    s = start(); OK(storage_enable_write(s, 2));
    remove_if(SEQ_PATH); remove_if("C:/System/Update/FEEDSEQ.NEW");
    remove_if("C:/System/Update/FEED.TXT"); remove_if("C:/System/Update/FEED.SIG");
    stop(s, true); media[0].undo_count = 0; fake_power_loss(&media[0]); bootlog_reset();
    make_feed("beta", 3, "");
    cut_every_event("first feed", feed_work, after_first_cut);
    /* leave the volume as the harness baseline expects */
    s = start(); OK(storage_enable_write(s, 2));
    OK(update_cache_clear(&table, 2, true, reason));
    const char *paths[] = { "C:/System/Update/FEED.TXT", "C:/System/Update/FEED.SIG", "C:/System/Update/FEEDSEQ.TXT", "C:/System/Update/FEEDSEQ.NEW",
                            "C:/System/Settings/update.cfg", "C:/System/SFC.LST", "C:/System/DOS/UNIFIED.SHA" };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(*paths); i++) remove_if(paths[i]);
    (void)vfs_rmdir(&table, "C:/System/Update/Cache"); (void)vfs_rmdir(&table, "C:/System/Update");
    (void)vfs_rmdir(&table, "C:/System/Settings"); (void)vfs_rmdir(&table, "C:/System/DOS");
    stop(s, true); bootlog_reset(); media[0].undo_count = 0;
}

int main(int argc, char **argv)
{
    CHECK(argc == 4);
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (unsigned i = 0; i < 3; i++) OK(fake_open(&media[i], argv[i + 1]));
    baseline();
    feeds();
    downloads();
    round3();
    round4();
    round5();
    cuts();
    for (unsigned i = 0; i < 3; i++) fake_close(&media[i]);
    printf("fx-updatedist update cache: %u checks\n", checks);
    return 0;
}
