/* SPDX-License-Identifier: GPL-2.0-only */
#include "activation.h"
static uint64_t after(uint64_t now,uint64_t delta) { return delta>UINT64_MAX-now?UINT64_MAX:now+delta; }
void ndis_activation_fault(struct ndis_activation *a,const char *why)
{
    if(!a || a->state==NDIS_ACT_FAILED || a->state==NDIS_ACT_SKIPPED) return;
    a->state=NDIS_ACT_FAILED;
    /* An unended attempt remains durable: the next boot skips it. */
    a->ops.stop(a->ops.context,why);
}
int ndis_activation_start(struct ndis_activation *a,const struct ndis_activation_ops *ops,uint64_t now)
{
    if(!a || a->state!=NDIS_ACT_NEW || !ops || !ops->previous || !ops->begin || !ops->clear ||
       !ops->start || !ops->initialized || !ops->admin || !ops->stop) return 0;
    a->ops=*ops;
    if(ops->previous(ops->context)) { a->state=NDIS_ACT_SKIPPED;return 0; }
    if(!ops->begin(ops->context)) { a->state=NDIS_ACT_SKIPPED;return 0; }
    a->attempt=true;a->state=NDIS_ACT_STARTING;a->deadline=after(now,10000000);
    if(!ops->start(ops->context)) { ndis_activation_fault(a,"ndis-start-failed");return 0; }
    return 1;
}
void ndis_activation_poll(struct ndis_activation *a,uint64_t now)
{
    if(!a) return;
    if(a->state==NDIS_ACT_STARTING) {
        int r=a->ops.initialized(a->ops.context);
        if(r<0 || now>=a->deadline) { ndis_activation_fault(a,r<0?"ndis-bringup-failed":"ndis-bringup-timeout");return; }
        if(!r) return;
        if(r==2) {                                                    /* round 27: the bus runs, no network function */
            if(!a->ops.clear(a->ops.context)) { ndis_activation_fault(a,"ndis-attempt-clear");return; }
            a->attempt=false;a->state=NDIS_ACT_BUS;a->deadline=0;return;
        }
        /* Waiting for a cable/ARP peer is not a hung driver. No open marker
         * during idle observation; arm again before submitting the probe. */
        if(!a->ops.clear(a->ops.context)) { ndis_activation_fault(a,"ndis-attempt-clear");return; }
        a->attempt=false;a->state=NDIS_ACT_TESTING;a->deadline=0;
    }
    if(a->state==NDIS_ACT_TESTING && a->attempt) {
        if(a->tx && a->rx) {
            if(!a->ops.clear(a->ops.context)) { ndis_activation_fault(a,"ndis-attempt-clear");return; }
            a->attempt=false;a->tested=true;a->state=NDIS_ACT_READY;
        } else if(now>=a->deadline) ndis_activation_fault(a,"ndis-packet-check-timeout");
    }
}
int ndis_activation_probe(struct ndis_activation *a,uint64_t now)
{
    if(!a || a->state!=NDIS_ACT_TESTING || a->attempt || !a->ops.begin(a->ops.context)) return 0;
    a->attempt=true;a->tx=a->rx=false;a->deadline=after(now,2000000);return 1;
}
void ndis_activation_packet(struct ndis_activation *a,bool transmit,bool success)
{
    if(!a || a->state!=NDIS_ACT_TESTING || !a->attempt) return;
    if(!success) { ndis_activation_fault(a,"ndis-packet-check-failed");return; }
    if(transmit) a->tx=true;else a->rx=true;
}
int ndis_activation_enable(struct ndis_activation *a,bool enabled)
{
    if(a && a->state==NDIS_ACT_BUS) return enabled;                    /* round 27: Disable stops the host (installed.c) */
    if(!a || (a->state!=NDIS_ACT_READY && a->state!=NDIS_ACT_DISABLED &&
              (a->state!=NDIS_ACT_TESTING || a->attempt))) return 0;
    if(a->state==NDIS_ACT_TESTING && enabled) return 1;
    if((a->state==NDIS_ACT_READY)==enabled) return 1;
    if(!a->ops.begin(a->ops.context)) return 0;
    a->attempt=true;
    if(!a->ops.admin(a->ops.context,enabled)) { ndis_activation_fault(a,"ndis-admin-failed");return 0; }
    if(!a->ops.clear(a->ops.context)) { ndis_activation_fault(a,"ndis-attempt-clear");return 0; }
    a->attempt=false;a->state=enabled?(a->tested?NDIS_ACT_READY:NDIS_ACT_TESTING):NDIS_ACT_DISABLED;return 1;
}
