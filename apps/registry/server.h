/* Private sealed service loop. SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGISTRY_SERVER_H
#define CIUKI_REGISTRY_SERVER_H
#include "kernel_adapter.h"
#include "driver_pack.h"
struct rb_client {
    uintptr_t lease;
    int fd;
    unsigned slot;
    uint32_t endpoint,op,total,received;
    uint64_t request,last,expected,deadline;
    uint8_t *body;
    /* fx-gamesquit: the link's cost since its last link-cost record (the
     * T23 trial upd12n: hl.exe waited about 6 s on this service at start). */
    uint32_t pid,requests,win32_requests;
    uint64_t service_ms,max_ms,account_calls,account_ms,peer_checks;
    /* fx-w32fix round 3: its request is parked behind the Registry Checker
     * backup job (rb_exchange -EINPROGRESS) since parked_at; op and request
     * are kept for the answer, which resume_parked sends. */
    int parked;
    uint64_t parked_at;
};
struct rb_server {
    struct rb_kernel kernel;
    struct rb_broker broker;
    struct rb_ndp_store driver_store;
    struct rb_client clients[RB_LINK_MAX];
    /* Main's failed-commit retry bound, also applied after serving requests. */
    uint64_t commit_not_before;
};
int rb_server_init(struct rb_server *,const struct rb_storage *,struct wr_server *,
                   int (*account)(void *,uint32_t,struct rb_identity *,int *),void *context);
/* One pass: retire, accept, serve, then wait at most idle_ms (RB_WAIT_FOREVER:
 * poll -1) on the links and the listening descriptor (fx-acceptwake). */
#define RB_WAIT_FOREVER 0xffffffffu
#define RB_ACCEPT_RETRY_MS 20u /* only while no listening descriptor exists */
/* fx-w32fix round 3: while a backup job runs or a request is parked, the
 * wait lasts at most this long, so the finished job is answered promptly
 * (a worker thread cannot end the channel wait). fx-w32fix round 4: also
 * while a System Recovery capture waits for its registry copy
 * (rb_background_step, every pass). */
#define RB_JOB_POLL_MS 50u
void rb_server_step(struct rb_server *,unsigned idle_ms);
int rb_server_slot_free(const struct rb_server *);
unsigned rb_server_wait_ms(const struct rb_server *,uint64_t now,uint64_t not_before);
void rb_server_destroy(struct rb_server *);
int rb_installation_identity(struct rb_identity *);
int rb_account_users(void *,const struct rb_identity *,char **,size_t *);
int rb_account_current(void *,uint32_t,struct rb_identity *,int *);
/* fx-q3ping: the persistent ACCOUNTS link of rb_account_current and its
 * cost (connects made, lookups, milliseconds spent in them). */
/* fx-sessionr2: profile_calls counts the profile (op 8) round trips, made
 * only when an account generation changes; machine_reads the reads of
 * /System/Security/machine.sid (one per service life once verified). */
struct rb_account_stats { unsigned connects; uint64_t calls, ms; unsigned profile_calls, machine_reads; };
void rb_account_close(void);
void rb_account_stats(struct rb_account_stats *);
#endif
