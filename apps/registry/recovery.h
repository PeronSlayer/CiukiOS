/* fx-bc-st2: System Recovery capture in the SYSTEM registry broker
 * (recovery.c; wire ops RB_RECOVERY_* in sdk/private/registry_protocol.h).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_REGISTRY_RECOVERY_H
#define CIUKI_REGISTRY_RECOVERY_H
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
struct rb_identity;
struct rc_capture;
enum { RB_RECOVERY_IDLE, RB_RECOVERY_RUNNING, RB_RECOVERY_DONE, RB_RECOVERY_FAILED };
/* fx-w32fix round 4: the registry copy's states (rb_recovery.copy). */
enum { RB_COPY_NONE, RB_COPY_EXPECTED, RB_COPY_WANTED, RB_COPY_GIVEN };
#define RB_RECOVERY_COPY_WAIT_MS 30000u   /* the worker's wait for the copy (the barrier idles out at 120 s) */
struct rb_recovery {
    const char *root;                      /* "" on CiukiOS, a fixture directory on the host */
    void *context;
    /* One exchange with the account service's ACCOUNTS endpoint over the
     * kernel-routed REGISTRY link (__ciuki_account_rpc): 0 or a positive
     * errno (the service's error or EPIPE/ETIMEDOUT for the link). */
    int (*rpc)(void *, uint32_t op, const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used);
    int (*entropy)(void *, void *, size_t);
    void (*log)(void *, const char *);
    /* job state (worker thread; lock) */
    pthread_mutex_t lock;
    pthread_t thread;
    int started, held, error;
    unsigned state, drive;
    uint32_t files;
    uint64_t bytes, transaction, token, pinged;
    uint8_t owner[96 + 96 * 18];
    size_t owner_bytes;
    /* fx-w32fix round 4 (lead decision 2): the REGISTRY stream's registry
     * part is copied by the thread that owns this capture (the broker's,
     * rb_background_step), between its requests, while the worker holds the
     * ACCOUNT/OWNER barrier; the worker then adds the configuration files
     * and builds the CRB (rc_capture_export). copy: RB_COPY_EXPECTED from
     * CAPTURE until the worker asks, RB_COPY_WANTED while it waits (`wake`,
     * at most RB_RECOVERY_COPY_WAIT_MS), RB_COPY_GIVEN once handed over
     * (`copied`, `copy_error`); closing: rb_recovery_destroy ends the wait. */
    pthread_cond_t wake;
    int wake_ready, closing, copy_error;
    unsigned copy;
    struct rc_capture *copied;
    uint64_t copy_ms;
};
int rb_recovery_init(struct rb_recovery *);
void rb_recovery_destroy(struct rb_recovery *);   /* ends a copy wait, joins a running capture */
/* fx-w32fix round 4, on the owner's thread (the broker's service loop):
 * rb_recovery_pending 1 from CAPTURE until the copy is handed over (the loop
 * then wakes at least every RB_JOB_POLL_MS); rb_recovery_wanted 1 while the
 * worker waits for it; rb_recovery_copy takes it (error: refused with that
 * error; hive_given 1: `hive`, malloc-owned and taken in every case, is the
 * Win32 machine hive's record for slot file `hive_slot` from memory,
 * wr_hive_image, NULL when it has none; 0: no hive in memory, the committed
 * slot file is read) with the native roots' committed texts
 * (rc_capture_registry) and hands it to the waiting worker. */
int rb_recovery_pending(struct rb_recovery *);
int rb_recovery_wanted(struct rb_recovery *);
void rb_recovery_copy(struct rb_recovery *, int error, int hive_given, uint8_t *hive, size_t hive_bytes, unsigned hive_slot);
/* RB_RECOVERY_CAPTURE / RB_RECOVERY_STATUS of a live administrator. */
int rb_recovery_exchange(struct rb_recovery *, const struct rb_identity *, unsigned op,
                         const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *used);
#endif
