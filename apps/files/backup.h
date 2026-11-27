/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_BACKUP_H
#define CIUKI_BACKUP_H
#include "model.h"
#define BK_MAX_FILES 4096u
struct bk_result { unsigned files, folders, skipped; uint64_t bytes; unsigned different; };
enum bk_replace { BK_NEVER, BK_OLDER, BK_ALWAYS, BK_ASK };
#define BK_QIC_RAW 1u
/* fx-bc-st2: General tab "Compare original and backup files to verify data
 * was successfully backed up" (Microsoft Backup 98): a create runs bk_compare
 * on the finished archive; differences are counted, not an error. */
#define BK_COMPARE_AFTER 2u
/* fx-bc-st2: after a Full backup, ask the SYSTEM registry broker for a
 * System Recovery set (registry, accounts, owners, every profile)
 * (Microsoft Backup's Back up Windows Registry / Full System Backup, the
 * input of Setup's System Recovery). fx-sfix-r7: always at
 * C:\System\SysBckup\SYSTEM.CRS, SYSTEM-only, whatever the archive's drive. */
#define BK_SYSTEM_RECOVERY 4u
struct bk_callbacks {
    void *ctx;
    int (*cancel)(void *);
    void (*progress)(void *, const char *, const struct bk_result *);
    int (*replace)(void *, const char *); /* 1 yes, 0 skip, negative cancel */
    unsigned options;
};
/* base=NULL is full. Differential compares the base catalogue's fixed file
 * set, not a fresh directory scan. All errors are negative CiukiOS errno. */
const struct fm_vfs *fm_native_backup_vfs(void);
int bk_create(const struct fm_vfs *, const char *archive, const char *const *sources,
              unsigned count, const char *base, const struct bk_callbacks *, struct bk_result *);
int bk_verify(const struct fm_vfs *, const char *, const struct bk_callbacks *, struct bk_result *);
/* root=NULL means original paths. Otherwise preserve the complete original
 * path below root. Verify the entire archive before creating any output. */
int bk_restore(const struct fm_vfs *, const char *, const char *root, enum bk_replace,
               const struct bk_callbacks *, struct bk_result *);
/* fx-bc-st2: System Recovery restores profiles whose root changed (the
 * account import's uid map): a path equal to `from` or below it is restored
 * at `to` instead, then placed below root as usual. */
struct bk_map { char from[FM_PATH], to[FM_PATH]; };
int bk_restore_mapped(const struct fm_vfs *, const char *, const char *root, enum bk_replace,
                      const struct bk_map *, unsigned count, const struct bk_callbacks *, struct bk_result *);
/* fx-bc-st2: Microsoft Backup's Compare job. The whole archive is verified
 * first; then every folder and file is compared with the disk (original
 * location, or the complete original path below root). result->files counts
 * compared files, result->different the missing or differing entries. */
int bk_compare(const struct fm_vfs *, const char *archive, const char *root,
               const struct bk_callbacks *, struct bk_result *);
/* Append one Windows 98-format job report ("Start Job Report" .. "End Job
 * Report", Resource Kit wrkc27_2) to `report`, creating its folders; the
 * history keeps its newest BK_REPORT_MAX bytes. operation: "Backup",
 * "Restore", "Verify" or "Compare". Times are seconds since 1970, local. */
#define BK_REPORT_MAX (64u * 1024u)
int bk_report(const struct fm_vfs *, const char *report, const char *job, const char *operation,
              const struct bk_result *, int error, int64_t started, int64_t ended);
#endif
