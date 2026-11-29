/* Functional admission and durable attempt sequencing. No evidence oracle.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_ACTIVATION_H
#define CIUKI_NDIS_ACTIVATION_H
#include <stdint.h>
#include <stdbool.h>
/* fx-ndis round 27 (lead decision 3): NDIS_ACT_BUS, a WDM bus driver's
 * host running without a network function: no child package is installed,
 * or the child has a device problem; initialized() returns 2 for it. Its
 * bring-up passed (the attempt is closed); there is no packet check. */
enum ndis_activation_state { NDIS_ACT_NEW,NDIS_ACT_STARTING,NDIS_ACT_TESTING,NDIS_ACT_READY,NDIS_ACT_DISABLED,NDIS_ACT_FAILED,NDIS_ACT_SKIPPED,
                             NDIS_ACT_BUS };
struct ndis_activation_ops {
    void *context;
    /* previous includes an unended previous-boot attempt, not this boot's. */
    bool (*previous)(void *);
    int (*begin)(void *);
    int (*clear)(void *);
    int (*start)(void *);
    int (*initialized)(void *); /* -1 fault, 0 pending, 1 initialize + OIDs, 2 bus running alone (round 27) */
    int (*admin)(void *,bool enabled); /* completed control/drain, no reclamation */
    void (*stop)(void *,const char *);
};
struct ndis_activation {
    struct ndis_activation_ops ops;
    enum ndis_activation_state state;
    uint64_t deadline;
    bool attempt,tx,rx,tested;
};
int ndis_activation_start(struct ndis_activation *,const struct ndis_activation_ops *,uint64_t now);
void ndis_activation_poll(struct ndis_activation *,uint64_t now);
int ndis_activation_probe(struct ndis_activation *,uint64_t now);
void ndis_activation_packet(struct ndis_activation *,bool transmit,bool success);
int ndis_activation_enable(struct ndis_activation *,bool enabled);
void ndis_activation_fault(struct ndis_activation *,const char *);
#endif
