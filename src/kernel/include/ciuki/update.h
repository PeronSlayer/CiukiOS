/* fx-ota: CiukiOS update packages (.cup), staging, boot-time apply and the
 * rollback set (docs/design/ciukios-update.md). Pure parsing/verification
 * and the VFS state machine live in fs/update.c and are host-tested over
 * the storage harness; fs/update_boot.c is the kernel glue (init hook,
 * trial settings, bootstat, log record, reboot).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_UPDATE_H
#define CIUKI_UPDATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- package container (host tool scripts/make_update.py writes it) ----
 * "CUP1" | u32 manifest bytes | u32 signature bytes | u32 payload bytes |
 * manifest text | DER ECDSA P-256/SHA-256 signature of the manifest text |
 * the files' bytes, concatenated in manifest order, no padding. */
#define UPDATE_MAGIC "CUP1"
#define UPDATE_HEADER_BYTES 16u
#define UPDATE_MANIFEST_MAX (256u * 1024u)
#define UPDATE_SIGNATURE_MAX 80u
#define UPDATE_FILES_MAX 4096u
#define UPDATE_PATH_MAX 160u          /* the SFC.LST limit (abi.h sfc_restore.path) */
#define UPDATE_HEX 65u

enum update_action { UPDATE_REPLACE = 1, UPDATE_ADD = 2, UPDATE_REMOVE = 3,
    UPDATE_PATCH = 4 /* fx-delta-update: a CDL1 delta over the installed file (cup=2) */ };
/* Package formats this agent reads: cup=1 (whole files) and cup=2 (whole
 * files and `file patch` CDL1 deltas). The capability text is part of the
 * kernel image (the refusal reason of a newer format): scripts/make_update.py
 * looks for "patch=cdl1" in the installed VMM.ELF before it emits patches. */
#define UPDATE_CUP_MAX 2u
#define UPDATE_CAPABILITIES "cup=1,2 patch=cdl1 package-stream=u32 layout-migration=nlm1"

/* Header lines of the manifest (key=value, LF-terminated, in this order;
 * unknown keys are ignored, "file" lines follow). */
struct update_header {
    uint32_t cup;                       /* format version, 1 */
    char version[48];                   /* version_full of the new build */
    char created[32];                   /* ISO 8601 UTC */
    char base_image[UPDATE_HEX];        /* SHA-256 of the installed image, or "unknown" */
    char base_identity[UPDATE_HEX];     /* SHA-256 of the current SFC.LST, or "any" */
    char target_identity[UPDATE_HEX];   /* SHA-256 of the new SFC.LST */
    uint32_t files;                     /* "file" lines */
    bool layout_migration;              /* capability=layout-migration=nlm1: confirm, then migrate to the native layout */
    bool classified, restart;
    uint32_t restart_files;
    char title[64], components[192];
    size_t first_file;                  /* offset of the first "file" line */
};
struct update_entry {
    enum update_action action;
    uint32_t size;
    uint8_t sha256[32];
    char path[UPDATE_PATH_MAX];         /* "/System/VMM.ELF" style, as SFC.LST */
    uint32_t payload_offset;            /* within the payload section */
    /* fx-delta-update, UPDATE_PATCH only: the installed file the delta was
     * built against, and the delta (the entry's payload bytes). */
    uint32_t base_size, delta_size;
    uint8_t base_sha256[32], delta_sha256[32];
};
/* Payload bytes of one entry: the delta of a patch, the file of add/replace. */
static inline uint32_t update_entry_payload(const struct update_entry *e)
{ return e->action == UPDATE_REMOVE ? 0u : e->action == UPDATE_PATCH ? e->delta_size : e->size; }
/* 0 or -errno (EINVAL: malformed; E2BIG: limits; ENAMETOOLONG).
 * cup=2 adds "file patch <size> <sha256> <base size> <base sha256> <delta
 * size> <delta sha256> <path>"; a cup=1 manifest with a patch line is malformed. */
bool update_restart_path(const char *path);
int update_manifest_parse(const char *text, size_t n, struct update_header *out);
/* The index-th "file" line (0-based); -ENOENT past the last. Payload offsets
 * are the running sum of the payload bytes of the preceding entries
 * (update_entry_payload). */
int update_manifest_entry(const char *text, size_t n, const struct update_header *, unsigned index,
                          struct update_entry *out);
/* A path an update may touch: absolute, no ".", "..", "//" or "\", not under
 * the staging/rollback/secret trees (docs/design/ciukios-update.md 3.3). */
bool update_path_allowed(const char *path);
/* ECDSA P-256 over SHA-256(manifest) with the built-in key (update_key.h);
 * fs/update_sign.c (BearSSL). 0, -EILSEQ (bad signature), -EINVAL (format). */
int update_verify_signature(const uint8_t *manifest, size_t n, const uint8_t *sig, size_t sig_len);
/* The same check against an explicit uncompressed public key (tests, tools). */
int update_verify_signature_key(const uint8_t *manifest, size_t n, const uint8_t *sig, size_t sig_len,
                                const uint8_t *q, size_t qlen);
int update_hex(const uint8_t *digest, size_t n, char *out, size_t cap); /* lowercase */
/* Freestanding string helpers of update_manifest.c, shared with update.c. */
size_t update_slen(const char *);
bool update_same(const char *, const char *);
bool update_same_fold(const char *, const char *);
bool update_hex_text(const char *, size_t n);   /* n hex digits then NUL */
/* Sum of the entries' payload bytes (the package's payload section). */
uint32_t update_payload_total(const char *text, size_t n, const struct update_header *);
int update_unhex(const char *hex, uint8_t *out, size_t n);

/* ---- fx-delta-update: CDL1 deltas (fs/update_delta.c, pure) ----
 * "CDL1" | u32 base bytes | u32 target bytes | u32 op count | ops, where an op
 * is a u32 word (bit 31: COPY, else ADD; bits 0-30: length, 1 or more) then
 * COPY: u32 base offset; ADD: the literal bytes. Little-endian, no padding,
 * nothing after the last op. */
#define UPDATE_DELTA_MAGIC "CDL1"
#define UPDATE_DELTA_HEADER 16u
#define UPDATE_DELTA_OPS_MAX (1u << 22)
struct sha256_ctx;
struct update_delta_io {
    void *ctx;
    uint32_t delta_bytes, source_bytes;
    int (*delta)(void *ctx, uint32_t at, void *buf, uint32_t n);    /* the delta's bytes */
    int (*source)(void *ctx, uint32_t at, void *buf, uint32_t n);   /* the base file's bytes */
    int (*sink)(void *ctx, const void *buf, uint32_t n);            /* the target in order; 0: a dry run */
};
int update_delta_header(const struct update_delta_io *, uint32_t *source_bytes, uint32_t *target_bytes, uint32_t *ops);
/* Decode the whole delta: the target's bytes go to sink and into hash. 0, or
 * -EINVAL (malformed, wrong base or target size, out of bounds) or the
 * callbacks' error. buf: the caller's work buffer (16 bytes or more). */
int update_delta_apply(const struct update_delta_io *, uint32_t target_bytes, uint8_t *buf, uint32_t buf_bytes,
                       struct sha256_ctx *hash);

/* ---- VFS side ---- */
struct vfs_table;
/* A package as the kernel reads it: a caller-authorized, write/delete-denied
 * stream (ciuki_file) or a host buffer. No executable loader size limit.
 * Total container <= UINT32_MAX including header/manifest/signature; disk
 * space and manifest limits also apply (docs/validation/fx-cupsize.md).
 * read(ctx, at, buf, n) copies exactly n bytes or fails. */
struct update_source {
    void *ctx;
    uint32_t bytes;
    int (*read)(void *ctx, uint32_t at, void *buf, uint32_t n);
};
#define UPDATE_DIR "/System/Update"
#define UPDATE_STAGE_DIR "/System/Update/Stage"
#define UPDATE_MANIFEST "/System/Update/MANIFEST.CUP"   /* header + manifest + signature */
#define UPDATE_PENDING "/System/Update/PENDING"          /* written last: arms the apply */
#define UPDATE_RECOVER "/System/Update/RECOVER" /* apply/rollback, durable until transaction completes */
#define UPDATE_BASE "/System/Update/BASE.TXT"            /* base image SHA-256, once known */
#define UPDATE_APPLIED "/System/Update/APPLIED.TXT"      /* last applied: identity, version */
#define UPDATE_ROLLBACK_DIR "/System/Rollback"
#define UPDATE_ROLLBACK_MANIFEST "/System/Rollback/MANIFEST.CUP"
#define UPDATE_SFC_LIST "/System/SFC.LST"
#define UPDATE_TEMP_SUFFIX ".cup"                        /* <path>.cup: a verified copy in flight */

struct update_status {
    char identity[UPDATE_HEX];    /* SHA-256 of /System/SFC.LST ("none" without it) */
    char base[UPDATE_HEX];        /* BASE.TXT or "unknown" */
    char target[UPDATE_HEX];      /* pending package's target identity, or "" */
    char version[48];             /* pending package's version */
    bool pending, rollback_set, recovering, rollback_recovery;
    bool layout_migration;        /* the applied package (the rollback set's manifest) carries the capability */
    uint32_t pending_files, restart_files;
    char title[64], components[192];
    bool restart;
};
int update_status(struct vfs_table *t, unsigned drive, struct update_status *out);

/* Stage: verify the signature and every file hash, then write Stage/Fnnnnnnn
 * and MANIFEST.CUP, and PENDING last (committed). reason[96] says why not.
 * -EPERM is the caller's; -EILSEQ bad signature/hash; -ESTALE base identity
 * or base image mismatch; -EBUSY an unconfirmed update (ARMED) exists. */
int update_stage(struct vfs_table *t, unsigned drive, const struct update_source *pkg,
                 const char *current_identity, bool armed, char reason[96]);
/* Remove a pending (not yet applied) package. */
int update_cancel(struct vfs_table *t, unsigned drive);
/* Startup cleanup after durable publication but interrupted staging cleanup. */
int update_recovery_finish(struct vfs_table *, unsigned);

/* Boot-time apply (the old kernel, before any system file is opened): copies
 * each current file to /System/Rollback/<path> (and the manifest), then puts
 * the verified staged bytes in place (<path>.cup, commit, delete, rename).
 * Idempotent: a power cut anywhere resumes at the next start. *applied is the
 * number of files changed this run; result 0 means PENDING is gone and the
 * caller publishes the boot status; only a changed kernel needs reloading.
 * -ENOENT: nothing pending. */
struct update_result { uint32_t files, applied, skipped; char target[UPDATE_HEX]; char version[48]; bool kernel_changed;
    bool rolled_back; /* H2: the failed apply restored the rollback set and cancelled the package */ };
#define UPDATE_ABSENT_SUFFIX ".absent"  /* <rollback path>.absent: the target did not exist (M2) */
/* Live uses the complete boot transaction, after fencing opens and checking
 * every holder. EBUSY leaves the package staged; names lists programs to close. */
int update_live_apply(struct vfs_table *, unsigned, struct update_result *, char names[256]);
void update_progress(unsigned phase, unsigned done, unsigned total);
extern void (*update_metadata_observer)(const struct update_header *);
extern void (*update_progress_observer)(unsigned phase, unsigned done, unsigned total);
int update_boot_apply(struct vfs_table *t, unsigned drive, struct update_result *out);
extern uint64_t update_apply_margin_bytes; /* free bytes required beyond the apply's peak (1 MiB) */
/* fx-delta-update: files of at least this size (8 MiB) are published in place
 * (truncate and rewrite the target from its source, which stays until the
 * operation ends) instead of through <path>.cup, except the files the loader
 * reads (/System/VMM.ELF, /System/DOS/KERNEL.SYS). The host harness lowers it. */
extern uint64_t update_inplace_min_bytes;
bool update_in_place(const char *path, uint32_t size);
/* Restore every file of the rollback set (reverse order), delete added files,
 * then remove the set. Idempotent. -ENOENT: no rollback set. */
int update_boot_rollback(struct vfs_table *t, unsigned drive, struct update_result *out);
/* SHA-256 hex of /System/SFC.LST ("none" when absent). */
int update_identity(struct vfs_table *t, unsigned drive, char out[UPDATE_HEX]);
/* fx-safedisc round 7: create `path` from `source` only when `path` is
 * absent (never replaced). 0 created; 1 present or no source; < 0 error. */
int update_seed_absent(struct vfs_table *t, unsigned drive, const char *path, const char *source);
/* Trial settings file trial.cfg (key=value lines) in the SETTINGS folder,
 * placed by its folder ID (fx-folderids: system_settings_path, ciuki/
 * system_settings.h; C:\SYSTEM\SETTINGS\trial.cfg on a layout-0 volume). */
#define UPDATE_TRIAL_LEAF "trial.cfg"
struct update_trial {
    bool trial;                   /* trial=1 */
    uint8_t fallback_boots;       /* update_fallback_boots= (default 2) */
    bool confirm_manual;          /* update_confirm=manual|desktop */
    uint16_t fatal_restart_seconds; /* fatal_restart_seconds= (0: wait for a key) */
    uint16_t boot_watchdog_seconds; /* boot_watchdog_seconds= (0: off) */
};
/* Parses the text (every line key=value, LF); false on any malformed line. */
bool update_trial_parse(const char *text, size_t n, struct update_trial *out);
void update_trial_defaults(struct update_trial *out);

/* ---- fx-updatedist: the download cache and the accepted feeds (fs/update_cache.c,
 * docs/design/ciukios-update.md 14.5). Everything lives in the sealed
 * C:\SYSTEM\UPDATE; the feed format is ciuki/update_feed.h. ---- */
/* The cache paths (UPDATE_CACHE_*, UPDATE_FEED_TEXT...) are in ciuki/update_feed.h. */
#define UPDATE_CACHE_WRITE_MAX 32768u                            /* bytes per write call */
#define UPDATE_CACHE_RESERVE (16u << 20)                          /* free space left after a download */
struct update_cache_state {
    bool selected, complete;      /* a download is recorded; it is whole and verified */
    uint32_t total, held;         /* declared size; bytes in PACKAGE.CUP */
    uint32_t sequence;            /* the channel's highest accepted feed sequence (0: none); round 5: its floor */
    char sha256[UPDATE_HEX];
    char name[64];                /* the package's file name from the feed */
    char channel[32];
    bool damaged;                 /* round 5 (INFO): the channel's record needs REPAIR */
    bool floor_unknown;           /* round 5 (INFO): its floor cannot be known; REPAIR needs the administrator's sequence
                                   * (round 6: the same flag FEED, BEGIN and STAGE refuse with EIO) */
};
/* Round 5: sequence is the channel's floor, the highest of its record, the
 * boot memory and an authentic FEED.TXT of the channel ("" the first row's
 * channel); damaged/floor_unknown as REPAIR would find them. Round 6:
 * -EBUSY when another program holds one of the files (the syscall also
 * takes the update flag for INFO); never writes the boot memory, but
 * remembers a FEED.TXT whose signature it verified. */
int update_cache_info(struct vfs_table *, unsigned drive, const char *channel, struct update_cache_state *);
/* Round 7 (review r6 finding 3): op UPDATE_CACHE READ. name "" or
 * FEED.TXT (FEEDTXT.NEW when FEED.TXT is absent), APPLIED.TXT or BASE.TXT
 * (any case), else -EINVAL: up to cap bytes into buf (*got), the file's size
 * (*total) and its FAT write date and time (local time). -ENOENT when
 * absent, -EBUSY for a sharing conflict, -EIO for a damaged entry. */
int update_cache_read(struct vfs_table *, unsigned drive, const char *name, void *buf, size_t cap,
                      uint32_t *total, size_t *got, uint16_t *write_date, uint16_t *write_time);
/* message = the 22-byte domain prefix and the feed text; sig = feed.sig (DER).
 * -EILSEQ bad signature; -ESTALE (116) older sequence, or the same sequence
 * with other bytes; -EINVAL malformed, another channel, or a channel other
 * than the configured one (update.cfg, round 2). Round 3: -EINVAL also for
 * a feed whose expires is not after now_utc (UTC seconds; < 0 when the
 * kernel's clock is not valid: no expiry check here, the client reports it).
 * Round 4: a damaged line of FEEDSEQ.TXT counts only for its own channel:
 * its readable sequence is that channel's floor (-ESTALE below it; the same
 * sequence is accepted, its bytes being unknown); -EIO while the channel's
 * floor is unknown (its sequence field damaged, or a line naming no channel
 * and no row of its own) until update_cache_repair. Round 5: the floor is
 * the highest of the channel's record, the boot memory and FEED.TXT when
 * that is the channel's authentic feed (a readable row holds its SHA-256 or
 * FEED.SIG verifies); a damaged line names a channel only with exactly two
 * spaces; a list with no line but its header, or a missing list next to
 * FEED.TXT, has lost its rows. The list is written before FEED.TXT.
 * Round 6: the list is version 2 (rows "channel sequence sha256 check",
 * header "rows=<n>"; a version 1 list is read and upgraded by its next
 * write): only a checked row names a channel; a row holding the authentic
 * FEED.TXT's SHA-256 with another channel or sequence is damage of
 * FEED.TXT's channel at FEED.TXT's sequence; FEED.SIG or PACKAGE.INF next
 * to a missing list mean lost rows; FEED.TXT and FEED.SIG are published as
 * FEEDTXT.NEW and FEEDSIG.NEW, then renamed; -EBUSY when another program
 * holds one of the files. */
int update_cache_feed(struct vfs_table *, unsigned drive, const uint8_t *message, size_t bytes,
                      const uint8_t *sig, size_t sig_len, const char *channel, int64_t now_utc, uint32_t *sequence,
                      char reason[96]);
/* Round 4: an administrator's repair of a damaged FEEDSEQ.TXT for channel
 * ("" or NULL: the configured one): a row at the highest of its own
 * readable sequences, the sequence the kernel saw for it in this boot and
 * (round 5) its authentic FEED.TXT, with FEED.TXT's SHA-256 when that is the
 * feed at the floor, else floor-only. Round 5: given (0: none) only when
 * none of these is known, never above a known floor; -EINVAL when none is
 * known and none given (the administrator must give it) or the name is not
 * a channel. Lines naming no channel are removed only when repairing the
 * configured channel or when its floor is known without them (-EINVAL
 * otherwise: repair the configured channel first); other channels' damaged
 * lines are kept. 0 also when the channel's record is not damaged (nothing
 * written). */
int update_cache_repair(struct vfs_table *, unsigned drive, const char *channel, uint32_t given, char reason[96]);
/* Round 6 (finding 2): an administrator's reset of channel's floor ("" or
 * NULL: the configured one) to exactly sequence (> 0; EINVAL otherwise),
 * damaged record or not: a floor-only row (with FEED.TXT's SHA-256 when
 * FEED.TXT is the channel's authentic feed at exactly that sequence), the
 * boot memory set to it, and a FEED.TXT of the channel above it deleted
 * after the record. Lines naming no channel are handled as by REPAIR. May
 * be run again. */
int update_cache_reset(struct vfs_table *, unsigned drive, const char *channel, uint32_t sequence, char reason[96]);
/* Host tests: forget what this boot has seen (a new boot; round 6: and the
 * verified FEED.TXT). */
void update_cache_forget(void);
/* Select a download (the same sha256, size and name resume it). Round 2:
 * only the package the configured channel's accepted feed offers to this
 * computer (identity and DOS image): -ESTALE (116) otherwise, -ENOENT
 * without an accepted feed, -EINVAL another channel; the cache is left as
 * it was. -ENOSPC. Round 4: -EIO while the channel's floor is unknown
 * (update_cache_feed); -ENOENT while its row does not hold its floor with a
 * feed's SHA-256 (until the next accepted feed). */
int update_cache_begin(struct vfs_table *, unsigned drive, const char *channel, const char *sha256, uint32_t total,
                       const char *name, struct update_cache_state *, char reason[96]);
/* Append n bytes at offset (must equal held: -ERANGE (34) otherwise). The
 * last write verifies the SHA-256 and the signature; -EILSEQ removes it. */
int update_cache_write(struct vfs_table *, unsigned drive, uint32_t offset, const void *data, uint32_t n,
                       struct update_cache_state *, char reason[96]);
/* Round 2: a complete, verified download that is the expected package and
 * that the configured channel's accepted feed still offers to this
 * computer: 0. -ENOENT no complete download; -ESTALE (116) another package,
 * one the feed no longer offers, no accepted feed (round 4), or (round 4)
 * an accepted feed whose expires is not after now_utc (< 0: the kernel's
 * clock is not valid, not checked); -EINVAL another channel; -EIO the
 * channel's floor is unknown. Read-only; op UPDATE_CACHE STAGE runs it
 * before staging. */
int update_cache_admit(struct vfs_table *, unsigned drive, const char *channel, const char *expected_sha256, int64_t now_utc,
                       struct update_cache_state *, char reason[96]);
/* Remove the download. A non-administrator may remove a partial download or
 * one the feed no longer offers, not a complete offered one (-EACCES).
 * Round 6: "offered" is the stored FEED.TXT's word alone: authentic, the
 * configured channel's feed at its floor, offering the package to this
 * computer; -EBUSY when another program holds one of the files. */
int update_cache_clear(struct vfs_table *, unsigned drive, bool administrator, char reason[96]);

/* ---- kernel glue (fs/update_boot.c; every symbol weak for host harnesses) ---- */
/* core/init.c, right after storage_init: trial settings, rollback or apply
 * (reload a changed kernel), the "[update] identity=..." record. */
void update_boot_service(void);
/* The storage writer's one-second turn (core/bootstat.c): trial boot watchdog. */
void update_watchdog_poll(void);
/* fx-layout-exec: a start that ran the native layout executor is exempt
 * from the trial boot watchdog. */
void update_watchdog_suspend(void);
/* The trial settings this start read (NULL: no trial.cfg). */
const struct update_trial *update_trial_settings(void);
/* core/fatal.c: seconds before an automatic restart from the fatal screen. */
extern uint32_t fatal_restart_seconds;
#pragma weak update_boot_service
#pragma weak update_watchdog_poll
#pragma weak update_watchdog_suspend
#pragma weak update_trial_settings
#pragma weak fatal_restart_seconds
#endif
