/* SPDX-License-Identifier: MIT
 * Serving loop of the sealed ACCOUNT process (sec-int-01). main.c runs it on
 * the target; the host integration harness drives the same functions over
 * the kernel host harness. Not an SDK ABI.
 */
#ifndef ACCT_SERVER_H
#define ACCT_SERVER_H
#include "accounts.h"
#include "kernel_adapter.h"
#include "firstboot.h"

#define ACCT_SERVER_OPEN_RETRY_MS 30000u
#define ACCT_SERVER_FIRSTBOOT_RETRY_MS 100u
/* fx-acceptwake: the loop's idle bound when no own timer is due (poll -1).
 * New links wake it through the listening descriptors; the retry bound is
 * kept only for its own work (a queued job without a retry time) and for a
 * pass whose listening descriptor could not be created. */
#define ACCT_SERVER_WAIT_FOREVER 0xffffffffu
#define ACCT_SERVER_RETRY_MS 250u
struct acct_tree_io; /* sec-own: production.h */
struct acct_server {
    struct acct_kernel_adapter kernel;
    struct acct_store tables;   /* kernel table bound to the adapter above */
    struct acct_service service;
    struct acct_transport transport;
    struct acct_response response;
    uint64_t next_open;
    unsigned sweep;
    int opened, last_open_error, host_test;
    /* sec-user-02 first-boot adapter: the shared G32 settings binding (NULL:
     * no G32 migration) and the last adapter result, for diagnostics. */
    const struct acct_legacy_io *legacy;
    int firstboot_result, firstboot_pending;
    uint64_t firstboot_retries;
    unsigned firstboot_backoff; /* fx-ownertimeout: consecutive non-EAGAIN transient refusals */
    /* Each (step, errno) below 128 is reported once, even if a different
     * refusal intervenes. All errors supplied by these adapters fit. */
    uint64_t firstboot_refusals[ACCT_BOOT_STEP_COUNT][2];
    /* sec-own: native file access for the DOS saves migration (NULL: none). */
    const struct acct_tree_io *tree;
};
/* Binds the production kernel adapter beside the supplied OWNER/storage
 * tables and volume. host_test is set only by host harnesses; the image
 * passes 0, so acct_service_open demands real tables. 0 or -errno. */
int acct_server_init(struct acct_server *, const struct acct_store *tables, int host_test);
/* Opens or resumes unpublished startup when the retry time has come.
 * EAGAIN retries every FIRSTBOOT_RETRY_MS with no deadline; the other
 * transient results (acct_firstboot_transient: ETIMEDOUT, EBUSY, ...) retry
 * with acct_firstboot_backoff_ms, also with no deadline (fx-ownertimeout);
 * other open failures use OPEN_RETRY_MS. Returns 1 once open, 0 while closed. */
int acct_server_open(struct acct_server *, uint64_t now);
/* SERVICE_ACCEPT on AUTH and ACCOUNTS until both backlogs are empty. */
void acct_server_accept(struct acct_server *);
/* Drains one registered endpoint: frames go to the service while it is
 * open; a request that cannot be admitted gets a status-only reply
 * (acct_server_closed_status while closed). Closed/revoked links are retired. */
void acct_server_serve(struct acct_server *, int fd);
/* fx-safefirst: the status a closed service answers: EAGAIN while no open
 * attempt was refused for good (first boot still provisioning, transient
 * refusals retried), EIO after a definitive refusal; 0 once open. */
int acct_server_closed_status(const struct acct_server *);
/* Retires registered endpoints whose link is no longer live. */
void acct_server_sweep(struct acct_server *);
/* Runs queued work; returns the wait bound (ms) before the next pass. */
unsigned acct_server_work(struct acct_server *, unsigned idle_ms);
/* One pass of the image's loop: open, accept, work, wait, accept, serve,
 * sweep. The wait set is the accepted links plus the AUTH/ACCOUNTS listening
 * descriptors; it ends at the earliest own timer (next open attempt, work
 * retry) or, with none, only on readiness (idle_ms ACCT_SERVER_WAIT_FOREVER).
 * A connection that wakes the wait is accepted and served in the same pass. */
void acct_server_step(struct acct_server *, unsigned idle_ms);
/* Closes the service and every registered endpoint (host harness teardown). */
void acct_server_close(struct acct_server *);
#endif
