/* Private cooperative qualification control. No ABI or hardware programming.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RENDER3D_QUALIFY_H
#define CIUKI_RENDER3D_QUALIFY_H
#include <ciuki/kernel.h>
#include "render3d.h"
#define R3D_PROBE_TOTAL_US 5000000u
#define R3D_PROBE_GATE_US 1500000u
#define R3D_PROBE_MARKER_US 250000u
/* Strict comparisons are used by host oracle fixtures only. Production
 * admission relies on command completion, containment and restoration. */
static inline int r3d_probe_oracle(bool strict,unsigned *mismatches,int error)
{
    if (strict) return error;
    (*mismatches)++;
    return 0;
}
struct render3d_qualification {
    uint64_t (*now)(void *);
    void (*yield)(void *);
    void (*record)(void *, const char *, bool, uint64_t, uint64_t);
    void *ctx;
    uint64_t started, gate_started;
    const char *family, *gate, *reason;
    unsigned checkpoints;
    int result;
    bool active;
};
static inline int r3d_probe_check(struct render3d_qualification *p)
{
    if (!p || !p->active) return 0;
    uint64_t now=p->now(p->ctx);
    if (!p->reason) {
        if (now<p->started || now-p->started>=R3D_PROBE_TOTAL_US) p->reason="budget_total";
        else if (now<p->gate_started || now-p->gate_started>=R3D_PROBE_GATE_US) p->reason="budget_phase";
        else if (++p->checkpoints>1000000u) p->reason="budget_work";
    }
    return p->reason ? -ETIMEDOUT : 0;
}
/* Only call at restored scene boundaries or outside the presenter. */
static inline int r3d_probe_checkpoint(struct render3d_qualification *p)
{
    int e=r3d_probe_check(p);
    if (!e && p && p->active && p->yield) p->yield(p->ctx);
    return e ? e : r3d_probe_check(p);
}
static inline int r3d_probe_gate(struct render3d_qualification *p,const char *gate)
{
    if (!p || !p->active) return 0;
    int e=r3d_probe_checkpoint(p);
    if (e) return e;
    uint64_t now=p->now(p->ctx);
    if (p->record) p->record(p->ctx,p->gate,false,now-p->gate_started,now-p->started);
    p->gate=gate; p->gate_started=now;
    if (p->record) p->record(p->ctx,gate,true,0,now-p->started);
    return 0;
}
static inline int r3d_probe_scalar(struct render3d_qualification *p,
    const struct render3d_request *q,struct render3d_resource *const refs[R3D_REFS],
    const struct render3d_host *host)
{
    struct render3d_job job={0};
    int e=r3d_probe_checkpoint(p);
    while (!e && !render3d_scalar_slice(q,refs,&job,host)) {
        e=r3d_probe_checkpoint(p);
        if ((!p || !p->active) && host && host->yield) host->yield(host->ctx);
    }
    return e ? e : r3d_probe_check(p);
}
#endif
