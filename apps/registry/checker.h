/* sec-sysvc2: Registry Checker as the SYSTEM registry broker's work
 * (checker.c; engine apps/sysrecovery/regcheck.c; wire ops in
 * sdk/private/registry_protocol.h). SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGISTRY_CHECKER_H
#define CIUKI_REGISTRY_CHECKER_H
#include <stddef.h>
#include <stdint.h>
struct rb_identity;
struct rb_checker {
    const char *root;                              /* "" on CiukiOS, a fixture directory on the host */
    void *context;
    int (*started)(void *);                        /* 1: this start completed (call 99 STATUS) */
    int64_t (*now)(void *, int *offset_minutes);   /* UTC seconds and the local offset */
    void (*log)(void *, const char *);             /* optional, one line */
    /* This start's work (rb_checker_boot), reported by STATUS. */
    unsigned restored;
    char from[16], applied[16];
    int boot_error;
    /* fx-w32fix round 3 (lead decision 2): the backup being written by the
     * worker (rb_checker_begin), NULL when none. job_gate: fixtures only,
     * called by the worker before its first file access. */
    struct rb_checker_job *job;
    void (*job_gate)(void *);
};
/* At the broker's start, before any hive or root is loaded: a restore an
 * administrator requested, then each damaged root from the newest good
 * backup (Windows 98 ScanRegW at every start). */
void rb_checker_boot(struct rb_checker *);
/* One RB_CHECKER_* request of a live peer (identity already revalidated by
 * rb_exchange): 0 or -errno; administrators only except DAILY and STATUS. */
int rb_checker_exchange(struct rb_checker *, const struct rb_identity *, unsigned op,
                        const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *used);/* Broker-only immutable CRB capture. No client path or filename is used.
 * malloc-owned output, <= RC_MAX_BYTES; caller wipes it before free. */
int rb_checker_snapshot(struct rb_checker *, const struct rb_identity *, uint8_t **, size_t *);
/* fx-w32fix round 3 (lead decision 2): a backup (RB_CHECKER_BACKUP, DAILY)
 * no longer holds the broker while it is written (5.7-6.6 s on the trial
 * images, every registry client waiting behind it). rb_checker_begin runs on
 * the broker's thread between requests: it checks the request as
 * rb_checker_exchange does, takes a consistent copy of the registry in
 * memory (rc_capture_registry: the native roots' committed texts and the
 * Win32 machine hive image the broker passes, wr_hive_image; hive_given 0:
 * the committed slot file) and starts one worker, which reads the
 * configuration files, rotates the backups and writes and syncs the archive
 * (rc_capture_backup / rc_capture_daily). `hive` is taken in every case.
 * -EINPROGRESS: started; any other result: answered now, nothing started.
 * One job at a time (-EBUSY otherwise). rb_checker_job: 0 none, 1 running,
 * 2 finished. rb_checker_finish (broker thread, finished job): joins the
 * worker and writes the reply the synchronous request gave (out NULL: the
 * requester left; the backup stands, the reply is dropped); returns its
 * status. rb_checker_join: waits for a running job and drops its reply (an
 * orderly stop). */
int rb_checker_begin(struct rb_checker *, const struct rb_identity *, unsigned op, const uint8_t *in, size_t n,
                     int hive_given, uint8_t *hive, size_t hive_bytes, unsigned hive_slot);
int rb_checker_job(const struct rb_checker *);
int rb_checker_finish(struct rb_checker *, uint8_t *out, size_t cap, size_t *used);
void rb_checker_join(struct rb_checker *);
#endif
