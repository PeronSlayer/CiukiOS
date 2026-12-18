/* SPDX-License-Identifier: MIT
 * G14 user-space recovery tools shared by the desktop, the Terminal,
 * ScanDisk and System Configuration (docs/design/startup-recovery.md
 * sections 2.4-2.7): Registry Checker (regcheck.c), System File Checker
 * (sfc.c) and the ScanDisk report text (scanreport.c). Every path is
 * absolute on the system drive and prefixed with `root` ("" on CiukiOS, a
 * fixture directory on the host). Functions return 0 or a negative errno. */
#ifndef CIUKI_SYSRECOVERY_H
#define CIUKI_SYSRECOVERY_H
#include <errno.h>
#include <stdio.h>
#include <ciuki/abi.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#if defined(__CIUKIOS__) && !defined(__linux__)
#include <ciuki/recovery.h>
#endif

/* ---- sec-sysvc: SYSTEM services (K-Q4) ------------------------------------
 * C:\SYSTEM\LOGS and BOOT.CFG are SYSTEM-only on a managed system volume. An
 * administrator appends the maintenance reports (SCANDISK.LOG, SFC.LOG)
 * through the SYSTEM log service and saves BOOT.CFG through the SYSTEM
 * boot-configuration service (ciuki/recovery.h). Host fixtures (root not ""),
 * an older kernel (ENOSYS) and Setup media without a managed system volume
 * (ENODEV) use the files directly. */
#define SR_LOG_LIMIT (256u * 1024u)   /* a report log starts over past this */
static inline int sr_log_append(const char *root, const char *name, const char *text, size_t n)
{
#if defined(__CIUKIOS__) && !defined(__linux__)
    if (!root || !*root) {
        int e = 0;
        for (size_t at = 0; !e && at < n;) {
            size_t part = n - at > CIUKI_SYSTEM_LOG_DATA_MAX ? CIUKI_SYSTEM_LOG_DATA_MAX : n - at;
            e = ciuki_system_log_write(CIUKI_SYSTEM_LOG_MACHINE, name, 0, text + at, part, SR_LOG_LIMIT) ? -errno : 0;
            at += part;
        }
        if (e != -ENOSYS && e != -ENODEV) return e;
    }
#endif
    char path[512];
    int k = snprintf(path, sizeof(path), "%s/System/LOGS/%s", root ? root : "", name);
    if (k < 0 || (size_t)k >= sizeof(path)) return -ENAMETOOLONG;
    FILE *f = fopen(path, "a");
    if (!f) return -errno;
    int e = n && fwrite(text, 1, n, f) != n ? -EIO : 0;
    if (!e && ferror(f)) e = -EIO;
    if (fclose(f) && !e) e = -errno;
    return e;
}
/* 0: saved by the service; 1: write the file yourself (host, older kernel). */
static inline int sr_boot_config(const char *root, const char *text, size_t n, int *error)
{
    *error = 0;
#if defined(__CIUKIOS__) && !defined(__linux__)
    if (!root || !*root) {
        if (!ciuki_boot_config_set(text, n)) return 0;
        if (errno != ENOSYS && errno != ENODEV) { *error = -errno; return 0; }
    }
#else
    (void)root; (void)text; (void)n;
#endif
    return 1;
}
/* ---- end sec-sysvc ---- */

/* ---- Registry Checker (Windows 98 ScanReg/ScanRegW) -------------------- */
/* sec-sysvc2: a backup holds the machine registry the SYSTEM registry broker
 * owns since sec-k06 (its native System and Programs roots and the Win32
 * machine hive slots, RC_MACHINE), BOOT.CFG, HWPROF.CFG and the .cfg files
 * of /system/settings. The backups are SYSTEM-only (the policy seals
 * RC_BACKUP_DIR). With root "" on CiukiOS each call below is a request to
 * the broker (regcheck.c): administrators only (EPERM otherwise), except
 * rc_daily (a SYSTEM job for every session) and rc_status. The broker and the
 * host fixtures run the same code locally. */
#define RC_BACKUP_DIR "/System/SysBckup"
#define RC_MACHINE "/System/Security/Registry/Machine"
#define RC_MAX_BACKUPS 5            /* Scanreg.ini MaxBackupCopies default */
#define RC_MAX_FILES 32
#define RC_MAX_BYTES (4u * 1024u * 1024u)
#define RC_COMMENT 40
#define RC_ROOTS 2                  /* the broker's native machine roots: System, Programs */
#define RC_SLOTS 2                  /* SYSTEM.CRG.0/.1, the Win32 machine hive */
#define RC_HIVE (1u << RC_ROOTS)    /* that hive in a restored mask (rc_root_name(RC_ROOTS)) */
#define RC_WIRE 80                  /* one rc_backup on the broker's wire */
struct rc_backup {
    char name[16];                  /* RB000.CRB .. RB004.CRB */
    int64_t created;                /* seconds since 1970, UTC */
    uint32_t files, bytes;
    bool started;                   /* made after a start that completed */
    bool valid;                     /* header, entries and checksums verified */
    char comment[RC_COMMENT];
};
/* Backups present, newest first. Returns the count (<= max) or -errno. */
int rc_list(const char *root, struct rc_backup *out, unsigned max);
/* A new backup; the oldest beyond RC_MAX_BACKUPS is deleted first. On
 * CiukiOS the broker takes the time and the started flag itself. */
int rc_backup(const char *root, const char *comment, int64_t now, bool started, struct rc_backup *made);
/* ST-14 export: the same CRB image in malloc-owned memory (caller wipes and
 * frees it). Writes nothing and never rotates the ScanReg backups. Local
 * engine only (the broker); remote clients get -EOPNOTSUPP. */
int rc_snapshot(const char *root, const char *comment, int64_t now, bool started, uint8_t **out, size_t *bytes);
/* Once a day (local calendar day of `now`, utc_offset_minutes east).
 * *made: 1 when a backup was written. On CiukiOS: the broker's clock. */
int rc_daily(const char *root, int64_t now, int utc_offset_minutes, int *made);
/* fx-w32fix round 3 (lead decision 2): a backup in two steps, local engine
 * only (the broker's checker.c; host fixtures). rc_capture_registry, where
 * the registry is consistent (the broker's thread, between requests): the
 * native roots' committed texts and the Win32 machine hive in memory, no
 * write. hive_given 1: `hive` (malloc-owned, taken in every case) is the
 * hive's committed record from the broker's memory (wr_hive_image) for slot
 * file `hive_slot`, NULL when the hive has none yet; 0: the committed slot
 * file is read. rc_capture_backup / rc_capture_daily, on a worker: the
 * configuration files, the archive, the rotation and the durable write, as
 * rc_backup / rc_daily (*made 0 when today's backup exists; *record: the new
 * backup). The capture stays the caller's (rc_capture_free). */
struct rc_capture;
int rc_capture_registry(const char *root, int hive_given, uint8_t *hive, size_t hive_bytes, unsigned hive_slot,
                        struct rc_capture **out);
int rc_capture_backup(const char *root, struct rc_capture *, const char *comment, int64_t now, bool started,
                      struct rc_backup *made);
int rc_capture_daily(const char *root, struct rc_capture *, int64_t now, int utc_offset_minutes, int *made,
                     struct rc_backup *record);
/* fx-w32fix round 4 (lead decision 2): the same capture as an in-memory CRB
 * (rc_snapshot's image: no write, no rotation), with the configuration files
 * added, on the worker of System Backup's export (the broker's checker.c) and
 * of System Recovery's REGISTRY stream (apps/registry/recovery.c). *out is
 * malloc-owned (wipe and free). A capture is used once. */
int rc_capture_export(const char *root, struct rc_capture *, const char *comment, int64_t now, bool started,
                      uint8_t **out, size_t *bytes);
void rc_capture_free(struct rc_capture *);
/* Registry roots that do not parse (bit i: rc_root_name(i)); a cut write is
 * first finished by libreg's recovery. */
int rc_scan(const char *root, unsigned *damaged);
const char *rc_root_name(unsigned i);
/* Restore every file of a backup (ScanReg /Restore); the registry roots use
 * libreg's journal protocol with a generation above the current one. On
 * CiukiOS the broker records the request and restores at the next start,
 * before any program uses the registry. */
int rc_restore(const char *root, const char *name);
/* Each damaged root from the newest backup that holds a valid copy.
 * *restored: roots restored; from: that backup's name. */
int rc_autorestore(const char *root, unsigned *restored, char from[16]);
/* The same at the broker's start, before its hive is loaded: also the Win32
 * machine hive when no slot is valid (RC_HIVE in *restored). */
int rc_autorestore_start(const char *root, unsigned *restored, char from[16]);
/* What Registry Checker did at this start (the broker's boot work) and now. */
struct rc_status {
    unsigned damaged;               /* roots that do not parse now */
    unsigned restored;              /* roots restored from a backup at this start */
    char from[16];                  /* ... from this backup */
    char applied[16];               /* a requested restore done at this start */
    char pending[16];               /* a restore requested for the next start */
};
int rc_status(const char *root, struct rc_status *);
/* The broker's own steps (local only): record a restore for the next start,
 * read the request (1: name set, 0: none, -errno), and carry it out (applied:
 * its name; a damaged or missing backup drops the request). */
int rc_stage_restore(const char *root, const char *name);
int rc_pending(const char *root, char name[16]);
/* fx-bc-st2: System Recovery installs a recovery set's verified CRB as a
 * ScanReg backup (an identical one is reused) and requests its restore at
 * the next start. Local engine only (Setup offline); *name: its backup. */
int rc_import(const char *root, const char *crb, char name[16]);
/* fx-bc-st2: ask the SYSTEM registry broker for a System Recovery set on a
 * drive (2..25 = C..Z): it writes the set itself. fx-sfix-r7: only C: (2),
 * at C:\System\SysBckup\SYSTEM.CRS (SYSTEM-only); any other drive is
 * -EACCES (a removable or other volume is readable by every user).
 * status: state 0 idle, 1 running, 2 done, 3 failed; administrators only.
 * Local engines (host, Setup) return -EOPNOTSUPP. */
struct rc_recovery { unsigned state, drive, files; int error; uint64_t bytes, transaction; };
int rc_recovery_capture(unsigned drive);
int rc_recovery_status(struct rc_recovery *);
int rc_apply_pending(const char *root, char applied[16]);
void rc_wire_put(const struct rc_backup *, uint8_t out[RC_WIRE]);
void rc_wire_get(struct rc_backup *, const uint8_t in[RC_WIRE]);

/* ---- System File Checker (Sfc.exe, Default.sfc) ------------------------- */
#define SFC_LIST "/System/SFC.LST"
#define SFC_OVERRIDES "/System/SFC.DAT"
#define SFC_HELPDESK "/System/Helpdesk/SFC"
#define SFC_LOG "/System/LOGS/SFC.LOG"
enum sfc_state { SFC_OK, SFC_CHANGED, SFC_DELETED, SFC_REMOVED_COMPONENT };
struct sfc_problem {
    char path[160];
    char component[96];
    enum sfc_state state;
    uint64_t expected_size, size;
    char expected[65];              /* SHA-256 hex of the baseline */
};
struct sfc_result { unsigned checked, changed, deleted, count, removed; struct sfc_problem *problems; };
/* Scan every baseline entry; problems are allocated (sfc_free). */
int sfc_scan(const char *root, struct sfc_result *out);
void sfc_free(struct sfc_result *);
/* "Update verification information": the current file becomes the baseline. */
int sfc_update(const char *root, const char *path);
/* "Restore file" from source_root + path, after checking it is the original
 * (EILSEQ otherwise); the current file is first copied to SFC_HELPDESK. */
int sfc_restore(const char *root, const char *path, const char *source_root);
/* Append one line per problem (or "no changes") to SFC_LOG. */
int sfc_log(const char *root, const struct sfc_result *, int64_t now);

/* ---- Signature Verification Tool (Sigverif.exe; sigverif.c) -------------
 * fx-bc-acc1 SY-9. Windows 98 Resource Kit, "Windows 98 System Tools": the tool determines whether a file has
 * been granted a digital signature and whether it was modified after being granted one. The CiukiOS catalogue is
 * SFC.LST: SEALED (only SYSTEM writes it), produced by the image builder and replaced only by signed update
 * packages, whose ECDSA-signed manifest names its SHA-256 (APPLIED.TXT identity=). SFC.DAT records a user's
 * "update verification information": it is not a signature. */
#define SV_UPDATE_APPLIED "/System/Update/APPLIED.TXT"
#define SV_LOG "/WINDOWS/SIGVERIF.TXT"
enum sv_status { SV_SIGNED, SV_MODIFIED, SV_UNSIGNED };
struct sv_file { char path[200]; enum sv_status status; uint64_t size; int64_t modified; };
struct sv_options {
    int system;                     /* 1: the system files (executable types under /System and /Programs) */
    char folder[160], pattern[32];  /* otherwise: this folder and a pattern such as "*.*" or "*.dll" */
    int subfolders;
};
#define SV_CATALOG_UNKNOWN (-2)
struct sv_result {
    unsigned scanned, signed_files, unsigned_files;
    int catalog;                    /* 1 catalogue verified against the signed update, 0 image baseline, -1 mismatch,
                                     * SV_CATALOG_UNKNOWN not checked now (fx-updatedist round 8: the update record or
                                     * SFC.LST could not be read, for example while an update runs); below 1 no file is trusted */
    unsigned count; struct sv_file *files;   /* the files that are not signed (unsigned or modified) */
};
int sv_scan(const char *root, const struct sv_options *, struct sv_result *out);
void sv_free(struct sv_result *);
/* SIGVERIF.TXT: append or overwrite, a header and one row per scanned problem. */
int sv_log(const char *root, const char *log, const struct sv_options *, const struct sv_result *, int append, int64_t now);
/* "*.dll" style pattern, case-insensitive. */
int sv_match(const char *pattern, const char *name);

/* ---- Version Conflict Manager (Vcmui.exe; vcm.c) --------------------------
 * fx-bc-acc1 SY-9. Windows 98 Resource Kit ("Version Conflicts", "Windows 98 System Tools"): Setup installs its
 * files over newer ones without a dialog and keeps each newer file in %WinDir%\VCM; Version Conflict Manager lists
 * them and restores the selected ones. In CiukiOS the installer path is VerInstallFile with VIFF_FORCEINSTALL over a
 * newer version (sdk/win32/version/install.c), which keeps the newer file here. */
#define VCM_DIR "/WINDOWS/VCM"
#define VCM_INDEX "/WINDOWS/VCM/VCM.LST"
struct vcm_entry { char target[200], backup[64], backed_version[32], current_version[32]; int64_t date; };
/* The index, newest last; *count entries are allocated (free). */
int vcm_list(const char *root, struct vcm_entry **out, unsigned *count);
/* Puts the backed-up file back and keeps the replaced one in its place, swapping the versions (the same entry
 * restores again). */
int vcm_restore(const char *root, unsigned index);
/* Records a newer file before an installer replaces it (the native side of the Win32 hook). */
int vcm_record(const char *root, const char *target, const char *backed_version, const char *current_version, int64_t now);

/* ---- BOOT.CFG Advanced options (bootcfg.c) -------------------------------- */
#define BOOTCFG_MAX 127u            /* the loader's limit */
struct bootcfg_options { int menu, autoscan, serial; };   /* autoscan 0, 1 (message) or 2 */
void bootcfg_read(const char *text, size_t n, struct bootcfg_options *);
/* Replace the options' tokens, keep the rest; -EFBIG beyond 127 bytes. */
int bootcfg_apply(const char *text, size_t n, const struct bootcfg_options *, char out[BOOTCFG_MAX + 1], size_t *length);
int bootcfg_update(const char *root, const struct bootcfg_options *);

/* ---- ScanDisk report (Windows 98 "ScanDisk Results") --------------------- */
/* The summary paragraph and the statistics, as text with '\n'. */
size_t scandisk_text(const struct ciuki_scandisk *r, char *out, size_t cap);
/* Append the report to /System/LOGS/SCANDISK.LOG (SCANDISK.LOG of Win98). */
int scandisk_log(const char *root, const struct ciuki_scandisk *r, int64_t now);
#endif
