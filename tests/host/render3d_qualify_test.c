/* Shared deadline control with independently advanced/frozen clocks.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../src/kernel/drivers/video/render3d_qualify.h"
static uint64_t clock_us,step;
static unsigned yields,slices;
static uint64_t now(void *ctx) { (void)ctx; return clock_us; }
static void pause_cpu(void *ctx) { (void)ctx; yields++; clock_us+=step; }
int render3d_scalar_slice(const struct render3d_request *q,struct render3d_resource *const refs[R3D_REFS],
                          struct render3d_job *job,const struct render3d_host *host)
{ (void)q; (void)refs; (void)job; (void)host; slices++; return 0; }
static struct render3d_qualification control(void)
{
    return (struct render3d_qualification){.now=now,.yield=pause_cpu,.active=true,
        .started=clock_us,.gate_started=clock_us,.gate="Q1"};
}
int main(void)
{
    struct render3d_request q={0};
    struct render3d_resource *refs[R3D_REFS]={0};
    struct render3d_qualification p=control();
    step=100000;
    assert(r3d_probe_scalar(&p,&q,refs,0)==-ETIMEDOUT);
    assert(!strcmp(p.reason,"budget_phase") && clock_us==R3D_PROBE_GATE_US && yields==15 && slices==14);
    /* Advancing gates renews only the gate budget, never the total. */
    clock_us=0; step=0; p=control();
    for (unsigned i=0;i<4;i++) { clock_us+=1000000; assert(!r3d_probe_gate(&p,"next")); }
    clock_us=R3D_PROBE_TOTAL_US;
    assert(r3d_probe_check(&p)==-ETIMEDOUT && !strcmp(p.reason,"budget_total"));
    assert(r3d_probe_gate(&p,"must_not_restart")==-ETIMEDOUT && !strcmp(p.gate,"next"));
    /* A stopped clock cannot leave a stalled scalar gate running forever. */
    clock_us=7; p=control(); yields=slices=0;
    assert(r3d_probe_scalar(&p,&q,refs,0)==-ETIMEDOUT);
    assert(!strcmp(p.reason,"budget_work") && yields<=500001 && slices<=500001);
    /* A regressing clock refuses too; inactive runtime controls are inert. */
    clock_us=6; p=control(); clock_us=5;
    assert(r3d_probe_check(&p)==-ETIMEDOUT && !strcmp(p.reason,"budget_total"));
    p.active=false; assert(!r3d_probe_checkpoint(&p) && !r3d_probe_checkpoint(0));
    puts("PASS shared qualification: stalled scalar, per-gate/total/frozen/regressing clocks, no deadline renewal");
    return 0;
}
