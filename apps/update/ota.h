/* SPDX-License-Identifier: MIT
 * fx-updatedist: the CiukiOS Update client core (docs/design/ciukios-update.md
 * 14.6). Pure logic over an I/O table, shared by the update centre
 * (/Programs/update), its background agent (/Programs/update --agent) and the
 * console command (ciuki-update check|download|install); host-tested with an
 * in-process HTTP double (tests/host/update/ota_test.c).
 *
 * Check: GET <feed>/<channel>/feed.txt and feed.sig, refuse an expired feed
 * against the UTC clock (TUF 1.0.37 5.4 freeze check), hand the text and
 * signature to the kernel (call 99 UPDATE_CACHE FEED: signature over the
 * domain prefix, channel, monotonic sequence), then match the installed
 * identity and DOS image hash against the records (14.2).
 * Download: the kernel cache selects the package by its feed SHA-256, size
 * and name; bytes come by HTTP/1.1 GET with "Range: bytes=<held>-" (RFC 9110
 * 14.2: a server may ignore it, 200 then skips the held prefix; 206 must
 * start at the held offset, 14.4; 416 starts over) and are appended through
 * the kernel, which verifies the SHA-256 and the package signature when the
 * last byte arrives. The kernel admits only the package the channel's
 * accepted feed offers to this computer (round 2).
 * Install (round 2): op UPDATE_CACHE STAGE with the SHA-256 of the record the
 * caller shows; the kernel stages the complete download only if it is that
 * package and the accepted feed still offers it (administrators only).
 * The feed's free_space is compared with drive C:'s free space before a
 * download and before an installation. A clock that cannot be read, or that
 * is outside the server certificate's validity, is OTA_CLOCK: never a silent
 * skip of the feed's expiry check.
 * Round 3: a certificate date failure is OTA_CLOCK only when the client's own
 * check of the date finds the clock wrong (ota_tls.h ota_tls_date), otherwise
 * OTA_CERTIFICATE; an EIO from FEED, BEGIN or STAGE (the record of accepted
 * feeds is damaged, or the disk failed; round 4: only when the channel's last
 * sequence cannot be read from it) is OTA_RECORD; the offline install
 * path checks the stored feed's channel and expiry (ota_stored_feed) as the
 * online path checks a fetched one. */
#ifndef CIUKI_UPDATE_OTA_H
#define CIUKI_UPDATE_OTA_H
#include <ciuki/abi.h>
#include <ciuki/update_feed.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum ota_status {
    OTA_OK = 0,            /* download: the package is in the cache, verified */
    OTA_UP_TO_DATE,        /* check: the installed identity is a record's to_identity (or no record applies and none is newer) */
    OTA_FOUND,             /* check: a record applies to this computer */
    OTA_OTHER_VERSION,     /* check: the feed has packages, none for this computer's version or edition */
    OTA_OFFLINE,           /* no network route: nothing was sent */
    OTA_CONNECTION,        /* DNS, TCP or a connection cut */
    OTA_TLS,
    OTA_TIMEOUT,
    OTA_HTTP,              /* the server answered with an error status */
    OTA_PROTOCOL,          /* a malformed or unexpected HTTP reply */
    OTA_BAD_FEED,          /* feed text malformed, or for another channel */
    OTA_BAD_SIGNATURE,     /* the kernel refused the feed signature */
    OTA_OLD_FEED,          /* lower sequence than one already accepted (replay) */
    OTA_EXPIRED,           /* the feed's expires time has passed (freeze) */
    OTA_INTERRUPTED,       /* download: the connection ended early; the next attempt resumes */
    OTA_DAMAGED,           /* download: the complete file was not the signed package; it was removed */
    OTA_NO_SPACE,
    OTA_BUSY,              /* an update operation runs (installation), or (round 6) another program holds the update files: try later */
    OTA_DENIED,            /* the kernel refused this account (Guest) */
    OTA_CANCELLED,
    OTA_SYSTEM,            /* any other local failure */
    OTA_CLOCK,             /* round 2: the clock is not set, or outside the server certificate's validity */
    OTA_NOT_OFFERED,       /* round 2: the accepted feed does not (or no longer) offer this package to this computer */
    OTA_CERTIFICATE,       /* round 3: the server's certificate is outside its validity while this computer's date is plausible */
    OTA_RECORD,            /* round 3: the record of accepted feeds (FEEDSEQ.TXT) is damaged or could not be read (EIO); round 4: the channel's sequence is unknown until ciuki-update repair, or the disk failed */
    OTA_STATUS_COUNT
};
/* A stable word for logs and the console (key=value output). */
const char *ota_status_word(enum ota_status);

/* This computer, as the kernel and the installation report it. */
struct ota_local {
    char identity[65];     /* SHA-256 of C:\SYSTEM\SFC.LST (op UPDATE STATUS identity) */
    char dos_sha256[65];   /* C:\SYSTEM\DOS\UNIFIED.SHA (the DOS image), "" when absent */
    char version[48];      /* the installed release label, "" unknown (messages only) */
};
struct ota_check {
    enum ota_status status;
    struct update_feed_header header;
    struct update_feed_record record;   /* OTA_FOUND: the record for this computer */
    char latest[48];                    /* the newest version label the feed offers */
    char needs[160];                    /* OTA_OTHER_VERSION: the from_version labels, "1.0 Beta 1, 1.0 Beta 2" */
    unsigned http;                      /* the last HTTP status seen (0: none) */
    char reason[96];                    /* the kernel's or the parser's words */
};

/* The I/O table. Negative results are -OTA_* (open/send/recv) or -errno
 * (cache). Every callback obeys end_ms (now_ms clock) and cancellation. */
struct ota_io {
    void *ctx;
    uint64_t (*now_ms)(void *);
    int64_t (*utc)(void *);                         /* seconds since 1970-01-01 UTC; < 0 unknown */
    bool (*online)(void *);                         /* a network route other than loopback exists */
    int (*open)(void *, const struct update_url *, uint64_t end_ms);
    long (*send)(void *, const void *, size_t, uint64_t end_ms);   /* > 0 bytes taken */
    long (*recv)(void *, void *, size_t, uint64_t end_ms);         /* > 0 bytes, 0 end of stream */
    void (*close)(void *);
    /* call 99 UPDATE_CACHE: 0 or -errno, job filled. data (FEED/WRITE bytes,
     * job->length of them) travels beside the record: the platform side puts
     * the address in job->data (a 32-bit guest address on CiukiOS). */
    int (*cache)(void *, struct ciuki_update_cache *, const void *data);
    bool (*cancelled)(void *);                                     /* optional */
    void (*progress)(void *, uint32_t held, uint32_t total);       /* optional */
    void (*log)(void *, const char *line);                         /* optional: one "[update] ..." record */
    int (*disk_free)(void *, uint64_t *bytes);                     /* optional: drive C:'s free bytes; 0 or -errno */
};
#define OTA_TIMEOUT_MS 60000u          /* a connection idle this long fails */
#define OTA_REDIRECTS 3u
#define OTA_ATTEMPTS 3u                /* connections per download call while bytes keep coming */
#define OTA_USER_AGENT "CiukiOS-Update/1"

/* Resolve the configured feed base and channel to the URL of feed.txt,
 * feed.sig or a record's relative url ("packages/x.cup", "notes/x-en.html").
 * false when the result does not fit or the base does not parse. */
bool ota_url(const struct update_config *, const char *relative, struct update_url *out);
/* The same as text ("https://ciukios.com/updates/beta/notes/x-en.html"). */
bool ota_url_text(const struct update_config *, const char *relative, char *out, size_t cap);
/* The file name of a record's package (the last segment of url). */
const char *ota_package_name(const struct update_feed_record *);

/* Check now. 0 with out->status set, or out->status an error. */
enum ota_status ota_check(const struct ota_io *, const struct update_config *, const struct ota_local *, struct ota_check *out);
/* Match an accepted feed against this computer (no I/O; ota_check calls it). */
enum ota_status ota_match(const char *feed, size_t bytes, const struct ota_local *, struct ota_check *out);
/* Download the record's package into the kernel cache (resuming what is
 * there). OTA_OK when the cache holds it complete and verified (a complete
 * download answers OTA_OK without the network). OTA_NO_SPACE before any
 * byte when drive C: has less than ota_space_needed(record, held) free;
 * OTA_NOT_OFFERED when the kernel's accepted feed does not offer it. */
enum ota_status ota_download(const struct ota_io *, const struct update_config *, const struct update_feed_record *,
                             struct ciuki_update_cache *state, char reason[96]);
/* Round 5: what `ciuki-update repair` prints before REPAIR writes anything,
 * from op INFO for channel: "floor=<n>" or "floor=unknown" (the highest of
 * the channel's record, the boot memory and its authentic FEED.TXT; unknown
 * when none gives it), "record=damaged" or "record=sound" (whether REPAIR
 * has work), and "given=<n> used=no" when the administrator's sequence
 * given (0: none) will not be used because the floor is known. One LF after
 * each line; false when INFO fails or out is too small. */
bool ota_repair_preview(const struct ota_io *, const char *channel, uint32_t given, char *out, size_t cap);
/* Round 6: the channel's floor as op INFO reports it: 0 or INFO's -errno
 * (EBUSY: an update operation runs, or another program holds the update
 * files; reason gets the kernel's words). */
struct ota_floor_info { uint32_t floor; bool unknown, damaged; char reason[96]; };
int ota_floor(const struct ota_io *, const char *channel, struct ota_floor_info *out);
/* Round 7 (review r6 finding 9): whether `ciuki-update repair sequence=<n>`
 * asks for the number twice before REPAIR: when n is given and INFO says
 * the floor is unknown, and also when INFO fails (EBUSY, EIO...), since the
 * floor may then be unknown and the kernel would take n as it is. */
bool ota_repair_confirm_needed(const struct ota_io *, const char *channel, uint32_t given);
/* Round 6 (finding 2): what `ciuki-update reset` prints before RESET writes
 * anything: the floor and record lines of ota_repair_preview, then
 * "reset=<n>" and "change=lower|same|higher" against a known floor
 * ("change=unknown" when it is not). false when INFO fails, to is 0 or out
 * is too small. */
bool ota_reset_preview(const struct ota_io *, const char *channel, uint32_t to, char *out, size_t cap);
/* A sequence number as the CLI takes it: 1-4294967295 in decimal, no sign or
 * leading zero; trailing CR, LF and spaces (a typed line) are ignored. */
bool ota_sequence_text(const char *s, size_t n, uint32_t *out);
/* true when typed (the number entered the second time) is n. */
bool ota_confirm_number(const char *typed, uint32_t n);
/* The cache state for the channel (op INFO); true when the cache holds the
 * record's package complete (false also when INFO fails). */
bool ota_cached(const struct ota_io *, const struct update_config *, const struct update_feed_record *,
                struct ciuki_update_cache *state);
/* The free space the update still needs on drive C:: the feed's free_space
 * (the package, the files it adds or replaces, their rollback copies and a
 * margin; scripts/make_update.py free_space_bound) less the bytes of it the
 * cache already holds, which are on the disk. */
static inline uint64_t ota_space_needed(const struct update_feed_record *r, uint32_t held)
{ return r->free_space > held ? r->free_space - held : 0; }
/* OTA_OK when drive C: has ota_space_needed(record, held) free, or when its
 * free space cannot be read (the kernel refuses with ENOSPC itself);
 * OTA_NO_SPACE otherwise, *needed (optional) the bytes needed in all. */
enum ota_status ota_space(const struct ota_io *, const struct update_feed_record *, uint32_t held, uint64_t *needed);
/* Install the downloaded package of the record the caller shows (op
 * UPDATE_CACHE STAGE with its SHA-256 and the channel), after the free-space
 * check. OTA_OK: staged; the caller reads op UPDATE STATUS for the result.
 * Otherwise state->error is the -errno (0 for a refusal before the kernel)
 * and state->reason the kernel's words: OTA_NO_SPACE (*needed),
 * OTA_INTERRUPTED (the download is not complete), OTA_NOT_OFFERED (another
 * package, or the feed no longer offers it), OTA_DENIED (not an
 * administrator), OTA_DAMAGED (signature or hash), OTA_BUSY (round 6: also
 * when op INFO answers EBUSY), OTA_SYSTEM. */
enum ota_status ota_install(const struct ota_io *, const struct update_config *, const struct update_feed_record *,
                            struct ciuki_update_cache *state, uint64_t *needed);

/* ---- the background agent's schedule (Windows Me Automatic Updates and
 * the Critical Update Notification tool, KB 224420 / KB 268331) ---- */
#define OTA_FIRST_CHECK_MS (5u * 60u * 1000u)   /* after logon, with a network route */
#define OTA_INTERVAL_S (24u * 3600u)            /* after a successful check */
#define OTA_RETRY_MS (60u * 60u * 1000u)        /* after a failed attempt */
#define OTA_OFFLINE_POLL_MS (5u * 60u * 1000u)  /* how often a session without a route looks again */
struct ota_schedule {
    uint64_t logon_ms;        /* now_ms when the agent started */
    uint64_t failed_ms;       /* now_ms of the last failed attempt, 0 none */
    int64_t last_check_utc;   /* the last accepted feed (FEED.TXT time), < 0 never */
    uint64_t retry_ms;        /* the wait after failed_ms (0: OTA_RETRY_MS) */
};
/* true when a check is due now. automatic is UPDATE_AUTO_*: off never checks. */
bool ota_due(const struct ota_schedule *, unsigned automatic, bool online, uint64_t now_ms, int64_t now_utc);
/* A failed attempt at now_ms: the next one an hour later, or after the
 * normal 24 hours when the clock is wrong (OTA_CLOCK: retrying sooner cannot
 * succeed until someone sets the date and time). OTA_CERTIFICATE (round 3)
 * is a server fault: the ordinary hourly retry. */
void ota_schedule_failed(struct ota_schedule *, enum ota_status, uint64_t now_ms);
/* What the agent does after a check (pure): */
enum ota_agent_step { OTA_STEP_NOTHING, OTA_STEP_DOWNLOAD, OTA_STEP_NOTIFY_AVAILABLE, OTA_STEP_NOTIFY_READY };
enum ota_agent_step ota_agent_step(unsigned automatic, enum ota_status checked, bool cached_complete, bool pending);

/* Round 3 (finding 7): the stored feed (FEED.TXT, the kernel's last accepted
 * feed) read for the offline install path as the online path reads a fetched
 * one: OTA_OK with *header filled when it parses, is the configured channel's
 * and has not expired at now_utc; OTA_CLOCK when now_utc < 0 (the expiry
 * cannot be checked: never skipped), OTA_BAD_FEED (malformed or another
 * channel), OTA_EXPIRED. reason (optional) gets the words. */
enum ota_status ota_stored_feed(const char *text, size_t bytes, const char *channel, int64_t now_utc,
                                struct update_feed_header *header, char reason[96]);
/* The issue time of an accepted feed as UTC seconds (-1 when it does not
 * parse): a moment this computer's clock is known to have passed (ota_tls.h). */
int64_t ota_feed_issued(const char *text, size_t bytes);

/* Format UTC seconds as YYYY-MM-DDTHH:MM:SSZ (the feed's time format). */
void ota_utc_text(int64_t seconds, char out[21]);
#endif
