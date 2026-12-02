/* SPDX-License-Identifier: MIT
 * Private print-worker seam for the nw1 SMB client. No public SDK/ABI.
 * The provider resolves credentials through the user's network session.
 * Its durable key is (queue, token, copy); offsets are acknowledged bytes.
 * Repeated writes/completion after restart must be idempotent for that key.
 * A missing provider or unavailable server leaves the local job Offline.
 * No callback may return success before accepting the requested operation.
 */
#ifndef CIUKI_PRINT_PROVIDER_H
#define CIUKI_PRINT_PROVIDER_H
#include <stddef.h>
#include <stdint.h>
struct cp_network_job {
    const char *queue;
    const char *target;
    unsigned id;
    unsigned copy;
    uint32_t bytes;
    uint32_t token[4]; /* persisted random reservation identity; survives restart */
};
/* Return accepted bytes (0 is backpressure), or -1/errno.
 * CP_NETWORK_RESTART (write or finish): no remote spool file can continue
 * this copy at that offset (the session or worker was lost and the server
 * discarded the unfinished file). The spooler restarts this copy at 0. */
#define CP_NETWORK_RESTART (-2)
/* write or finish (continuation 21): the provider works on its own thread and has not finished yet; nothing changed. The spooler leaves the job as it is, serves
 * its other jobs and repeats the same call when the provider has rung the doorbell (cp_service_notify) or after a short wait. */
#define CP_NETWORK_PENDING (-3)
/* A provider defines cp_network_provider=1 with the calls below. */
extern const int cp_network_provider;
int cp_network_write(const struct cp_network_job *, uint32_t offset, const void *, size_t);
/* Return 0 only after the server has accepted the entire job. */
int cp_network_finish(const struct cp_network_job *);
/* Cancels a partially transmitted remote job; ENOENT means already absent. */
int cp_network_cancel(const struct cp_network_job *);
/* Valid UNC printer: \\server\share or //server/share, no traversal. */
int cp_port_valid(const char *);
int cp_port_network(const char *);
#endif
