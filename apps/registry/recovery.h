/* fx-bc-st2: System Recovery capture in the SYSTEM registry broker
 * (recovery.c; wire ops RB_RECOVERY_* in sdk/private/registry_protocol.h).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_REGISTRY_RECOVERY_H
#define CIUKI_REGISTRY_RECOVERY_H
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
struct rb_identity;
enum { RB_RECOVERY_IDLE, RB_RECOVERY_RUNNING, RB_RECOVERY_DONE, RB_RECOVERY_FAILED };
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
};
int rb_recovery_init(struct rb_recovery *);
void rb_recovery_destroy(struct rb_recovery *);   /* joins a running capture */
/* RB_RECOVERY_CAPTURE / RB_RECOVERY_STATUS of a live administrator. */
int rb_recovery_exchange(struct rb_recovery *, const struct rb_identity *, unsigned op,
                         const uint8_t *in, size_t n, uint8_t *out, size_t cap, size_t *used);
#endif
