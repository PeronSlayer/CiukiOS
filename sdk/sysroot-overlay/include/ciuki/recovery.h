/* G14: startup recovery (call 99, CIUKI_SYS_RECOVERY; records and flags in
 * ciuki/abi.h, docs/design/startup-recovery.md): the boot status, the
 * Automatic Skip Driver list, selective startup and ScanDisk.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_USER_RECOVERY_H
#define CIUKI_USER_RECOVERY_H
#include <stddef.h>
#include <ciuki/abi.h>
/* Each returns 0, or -1 with errno. Version and size are filled in.
 * status: this start's boot flags and the boot-status record (flags lacks
 * CIUKI_RECOVERY_VALID when the system volume has none). */
int ciuki_recovery_status(struct ciuki_recovery_status *status);
/* fx-hangdiag: how the previous boot ended (watchdog reset, unclean end,
 * orderly), what it was doing, and this boot's lockup counts; report->text
 * is the English summary. ENOSYS: a kernel without the detectors. */
int ciuki_hang_report(struct ciuki_hang_report *report);
/* fx-hangdiag2: a deliberate lockup (CIUKI_HANG_PROVOKE_SOFT or _HARD) that
 * qualifies the detectors; administrators only. Dirty data is written first
 * and the hardware watchdog restarts the computer, so it returns only when
 * refused: EPERM, ENODEV (no armed hardware watchdog), EBUSY, ENOTSUP,
 * ETIMEDOUT or EIO (the storage flush did not complete), EINVAL, ENOSYS. */
int ciuki_hang_provoke(unsigned kind);
/* fx-hungdump: the kernel's task-state dump (administrators): every task,
 * or with CIUKI_TASK_DUMP_BLOCKED only those in a dependent wait (as
 * Alt+SysRq+T and +W). The text ("[hungtask] ..." records, one per line) is
 * copied to text (at most capacity bytes, NUL-terminated when it fits);
 * out->bytes is the length copied, out->total the whole dump's. With
 * CIUKI_TASK_DUMP_LOG it also goes to the serial line, the boot log and the
 * network log when the kernel's log gate admits it (out->flags LOGGED).
 * EPERM, EBUSY (another dump is being written), ENOSYS, EINVAL. */
int ciuki_task_dump(uint32_t flags, char *text, size_t capacity, struct ciuki_task_dump *out);
/* Selective startup classes and requests for the next start (EPERM
 * without the recovery authority, ENODEV without a boot-status sector). */
int ciuki_recovery_configure(uint8_t disabled_classes, uint8_t requests);
/* The Automatic Skip Driver agent may load these classes again. */
int ciuki_recovery_enable(uint8_t classes);
/* An on-demand check of drive (0 = A:) with CIUKI_SCANDISK_* flags; the
 * report is in *out (out->result is the check's own outcome). */
int ciuki_scandisk(unsigned drive, uint32_t flags, struct ciuki_scandisk *out);
/* The check that ran on drive at this start (RAN clear: none). */
int ciuki_scandisk_report(unsigned drive, struct ciuki_scandisk *out);
/* Live startup integrity check: QUERY, SKIP, START. Mutations require an
 * administrator; Skip omits the repair but not the consistency proof (the
 * volume is writable at SKIPPED 100%); Start repairs a read-only volume. */
int ciuki_scan_progress(unsigned drive, unsigned action, struct ciuki_scan_progress *out);
/* sec-sysvc: SYSTEM services of call 99 (abi.h "SYSTEM services"). Each
 * returns 0, or -1 with errno (EPERM: not an administrator; ENOENT: no such
 * log, or LIST past the last entry).
 * boot_config_set: C:\SYSTEM\BOOT.CFG becomes text (administrators).
 * system_log_list/read: scope CIUKI_SYSTEM_LOG_MACHINE (the system logs,
 * administrators) or CIUKI_SYSTEM_LOG_USER (the caller's own logs); read
 * copies at most CIUKI_SYSTEM_LOG_DATA_MAX bytes from offset, *total is the
 * file size. system_log_write: append (replace 0; the file starts over past
 * limit, 0 for CIUKI_SYSTEM_LOG_LIMIT) or rewrite one of the caller's own
 * logs; MACHINE accepts only an administrator's append of SCANDISK.LOG and
 * SFC.LOG. driver_pack: the job record (version, size and action filled in by
 * the caller); job->reason receives the outcome even on failure. */
int ciuki_boot_config_set(const char *text, size_t length);
int ciuki_system_log_list(unsigned scope, unsigned index, char name[CIUKI_SYSTEM_LOG_NAME_MAX], uint32_t *total);
int ciuki_system_log_read(unsigned scope, const char *name, uint32_t offset, void *buffer, size_t capacity,
                          size_t *got, uint32_t *total);
int ciuki_system_log_write(unsigned scope, const char *name, int replace, const void *data, size_t bytes, uint32_t limit);
int ciuki_driver_pack(struct ciuki_driver_pack_job *job);
/* System File Checker "Restore file" (administrators): source + path must be
 * the baseline's original (EILSEQ otherwise, ENOENT: not in SFC.LST). */
/* Administrator-only sealed catalogue file and SFC verification job. */
int ciuki_component_change(struct ciuki_component_job *job);
int ciuki_sfc_restore(const char *path, const char *source);
/* sec-sysvc2: SYSTEM jobs and sealed boot settings of call 99 (abi.h
 * "sec-sysvc2"). Each returns 0, or -1 with errno.
 * system_job: run a CIUKI_SYSTEM_JOB_* as SYSTEM (every session, Guest too);
 * *done (optional) counts the work done, e.g. the ScanDisk reports appended.
 * system_setting_set: a sealed boot setting (CIUKI_SYSTEM_SETTING_HWPROFILES,
 * _PERFORMANCE, _ACCEL_RETRY) becomes text (administrators; EPERM otherwise,
 * EINVAL for text the kernel would not accept). */
int ciuki_system_job(unsigned job, uint32_t *done);
int ciuki_system_setting_set(unsigned setting, const char *text, size_t length);
/* fx-ota: CiukiOS update packages (abi.h CIUKI_RECOVERY_UPDATE). The caller
 * fills job->action (and job->path for STAGE); version/size are set here.
 * STATUS is read-only for every session. STAGE applies live if safe, otherwise
 * leaves the complete package pending; RETRY rechecks programs after they close.
 * No action initiates a restart. phase/progress/title/components/in_use describe
 * the installation and CIUKI_UPDATE_FLAG_RESTART marks deferred completion.
 * Returns 0, or -1 with errno (EPERM: not an administrator; EILSEQ: bad
 * signature or hash; ESTALE: built for another installed version; EBUSY: an
 * unconfirmed update is armed; ENOENT: nothing to roll back). job->reason
 * and the status fields are filled on every return. */
int ciuki_update(struct ciuki_update_job *job);
/* fx-updatedist: CiukiOS Update's download cache in the sealed
 * C:\SYSTEM\UPDATE (abi.h CIUKI_RECOVERY_UPDATE_CACHE). The caller fills
 * action and its inputs; version/size are set here. INFO for every session;
 * FEED, BEGIN, WRITE, CLEAR for administrators and standard users (EPERM for
 * Guests); STAGE for administrators. FEED, BEGIN and STAGE accept only the
 * channel configured in update.cfg (EINVAL otherwise). BEGIN accepts only a
 * package (sha256, total, name) that the channel's accepted feed offers to
 * this computer; STAGE installs the complete download, as ciuki_update STAGE,
 * only if it is the package job->sha256 names and the feed still offers it.
 * CLEAR of a complete offered download needs an administrator (EACCES).
 * Round 3: FEED refuses an expired feed when the kernel's clock is valid
 * (EINVAL). Round 4: a damaged line of the record of accepted feeds
 * (FEEDSEQ.TXT) counts only for its own channel; when that channel's last
 * sequence cannot be read, FEED, BEGIN and STAGE are refused (EIO) until
 * REPAIR (administrators; job->channel, job->sequence the administrator's
 * sequence or 0) gives it a floor (EINVAL when no sequence is known). STAGE
 * refuses an accepted feed that has expired (ESTALE).
 * Round 5: the channel's floor is the highest of its record, what the
 * kernel saw in this boot and the stored FEED.TXT when that is the channel's
 * authentic feed; REPAIR uses job->sequence only when the floor is unknown
 * (never above a known one) and removes lines naming no channel only for
 * the configured channel or while its floor is known (EINVAL otherwise).
 * INFO sets CIUKI_UPDATE_CACHE_DAMAGED (REPAIR has work) and
 * CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN (REPAIR needs job->sequence) in flags.
 * Returns 0, or -1 with errno (EILSEQ: bad feed signature or a bad
 * download, which is removed; ESTALE: an older feed, a package the feed does
 * not offer, a download that is not the expected one, or at STAGE no
 * accepted feed or an expired one; ENOENT: BEGIN without an accepted feed,
 * STAGE without a complete download; ERANGE: WRITE at another offset than
 * job->held; ENOSPC; EBUSY: an update operation runs; EIO: the channel's
 * floor is unknown until REPAIR, or drive C: could not read or write the
 * record; EINVAL: also REPAIR without job->sequence for an unknown floor, or
 * while the configured channel's floor is unknown).
 * Round 6: RESET (CIUKI_UPDATE_CACHE_RESET, administrators and SYSTEM;
 * job->channel, job->sequence the new floor, EINVAL when 0) sets the
 * channel's floor to exactly job->sequence, lower or higher, and may be run
 * again; it removes the stored feed when that is the channel's feed above
 * the new floor. EBUSY also means that another program holds an update file
 * open, or that INFO waited two seconds for a running update operation: try
 * again later. CLEAR refuses a standard user (EACCES) only when the
 * channel's verified feed, at its floor, still offers the complete download.
 * Round 7: C:\SYSTEM\UPDATE's files (all but NATIVE.LAY) are open to no
 * session, administrators included, on both layouts and by every spelling
 * (round 8: on layout 1 /System/Update and /CiukiOS/System/Update are views
 * onto that physical folder); READ (CIUKI_UPDATE_CACHE_READ, every
 * session; job->name "" or FEED.TXT, APPLIED.TXT, BASE.TXT; job->data and
 * job->length a buffer of 1 to CIUKI_UPDATE_CACHE_FEED_MAX bytes) copies the
 * file and sets job->total (its size), job->held (bytes copied) and
 * job->offset (its write time, UTC seconds, 0 unknown); ENOENT absent.
 * INFO and READ never show as a busy update in op UPDATE STATUS. EIO also
 * means an update file is damaged (ScanDisk on drive C:).
 * flags/total/held/sequence/sha256/name/reason are filled on every return
 * (READ keeps job->name). */
int ciuki_update_cache(struct ciuki_update_cache *job);
/* fx-updatedist round 7: READ for a buffer. name "FEED.TXT" (FEEDTXT.NEW
 * when FEED.TXT is absent), "APPLIED.TXT" or "BASE.TXT"; up to capacity
 * bytes (1 to CIUKI_UPDATE_CACHE_FEED_MAX) into buffer, *got the bytes copied,
 * *total the file's size, *written_utc its last write (UTC seconds, 0
 * unknown); got, total and written_utc may be NULL. 0, or -1 with errno
 * (ENOENT absent, EINVAL another name or capacity, EBUSY, EIO). */
int ciuki_update_read(const char *name, void *buffer, size_t capacity, size_t *got, uint32_t *total, uint32_t *written_utc);
/* DOS_CONFIG/DOS_AUTOEXEC stage physical DOS startup text; DOS_BOOT accepts
 * one byte ('0' disarm, '1' arm). They retain the administrator policy and
 * sealed raw paths. Arm only after both startup files have committed. */
#endif
