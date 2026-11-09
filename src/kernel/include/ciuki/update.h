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

enum update_action { UPDATE_REPLACE = 1, UPDATE_ADD = 2, UPDATE_REMOVE = 3 };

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
    size_t first_file;                  /* offset of the first "file" line */
};
struct update_entry {
    enum update_action action;
    uint32_t size;
    uint8_t sha256[32];
    char path[UPDATE_PATH_MAX];         /* "/System/VMM.ELF" style, as SFC.LST */
    uint32_t payload_offset;            /* within the payload section */
};
/* 0 or -errno (EINVAL: malformed; E2BIG: limits; ENAMETOOLONG). */
int update_manifest_parse(const char *text, size_t n, struct update_header *out);
/* The index-th "file" line (0-based); -ENOENT past the last. Payload offsets
 * are the running sum of the sizes of the preceding add/replace entries. */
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
/* Sum of the add/replace sizes (the package's payload section). */
uint32_t update_payload_total(const char *text, size_t n, const struct update_header *);
int update_unhex(const char *hex, uint8_t *out, size_t n);

/* ---- VFS side ---- */
struct vfs_table;
/* A package as the kernel reads it: the caller's frozen file (ciuki_file) or
 * a host buffer. read(ctx, at, buf, n) copies exactly n bytes or fails. */
struct update_source {
    void *ctx;
    uint32_t bytes;
    int (*read)(void *ctx, uint32_t at, void *buf, uint32_t n);
};
#define UPDATE_DIR "/System/Update"
#define UPDATE_STAGE_DIR "/System/Update/Stage"
#define UPDATE_MANIFEST "/System/Update/MANIFEST.CUP"   /* header + manifest + signature */
#define UPDATE_PENDING "/System/Update/PENDING"          /* written last: arms the apply */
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
    bool pending, rollback_set;
    uint32_t pending_files;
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

/* Boot-time apply (the old kernel, before any system file is opened): copies
 * each current file to /System/Rollback/<path> (and the manifest), then puts
 * the verified staged bytes in place (<path>.cup, commit, delete, rename).
 * Idempotent: a power cut anywhere resumes at the next start. *applied is the
 * number of files changed this run; result 0 means PENDING is gone and the
 * caller must arm the boot status and reboot. -ENOENT: nothing pending. */
struct update_result { uint32_t files, applied, skipped; char target[UPDATE_HEX]; char version[48]; bool kernel_changed;
    bool rolled_back; /* H2: the failed apply restored the rollback set and cancelled the package */ };
#define UPDATE_ABSENT_SUFFIX ".absent"  /* <rollback path>.absent: the target did not exist (M2) */
int update_boot_apply(struct vfs_table *t, unsigned drive, struct update_result *out);
extern uint64_t update_apply_margin_bytes; /* free bytes required beyond copies + temp (1 MiB) */
/* Restore every file of the rollback set (reverse order), delete added files,
 * then remove the set. Idempotent. -ENOENT: no rollback set. */
int update_boot_rollback(struct vfs_table *t, unsigned drive, struct update_result *out);
/* SHA-256 hex of /System/SFC.LST ("none" when absent). */
int update_identity(struct vfs_table *t, unsigned drive, char out[UPDATE_HEX]);
/* Trial settings file C:\SYSTEM\SETTINGS\trial.cfg (key=value lines). */
#define UPDATE_TRIAL_CFG "/System/Settings/trial.cfg"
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

/* ---- kernel glue (fs/update_boot.c; every symbol weak for host harnesses) ---- */
/* core/init.c, right after storage_init: trial settings, rollback or apply
 * (then restart), the "[update] identity=..." record. */
void update_boot_service(void);
/* The storage writer's one-second turn (core/bootstat.c): trial boot watchdog. */
void update_watchdog_poll(void);
/* The trial settings this start read (NULL: no trial.cfg). */
const struct update_trial *update_trial_settings(void);
/* core/fatal.c: seconds before an automatic restart from the fatal screen. */
extern uint32_t fatal_restart_seconds;
#pragma weak update_boot_service
#pragma weak update_watchdog_poll
#pragma weak update_trial_settings
#pragma weak fatal_restart_seconds
#endif
