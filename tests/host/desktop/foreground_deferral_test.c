/* fx-fglock: production deferral policy on authenticated client identities.
 * Exclusive ownership is supplied by the existing desktop arbiter seam.
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "areatest_desk.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t exclusive;
uint32_t desk_fg_exclusive_pid(const struct desktop *d) { (void)d; return exclusive; }
int main(void)
{
    static struct desktop d;
    for (unsigned i=0;i<DESK_CLIENTS;i++) d.clients[i].channel=-1;
    uint32_t pid=0;
    assert(!desk_areatest_busy(&d,&pid));
    struct desk_client *c=&d.clients[0];
    c->channel=10; c->pid=42; c->w32_client=1; c->fg_grant_ns=1; c->launch_origin=DESK_LAUNCH_RUN;
    assert(desk_areatest_busy(&d,&pid) && pid==42);
    c->minimized=1;
    assert(desk_areatest_busy(&d,&pid));
    strcpy(c->application,"files");
    assert(!desk_areatest_busy(&d,&pid));   /* native broker transport is not Win32 identity */
    strcpy(c->application,"ciuknote"); assert(!desk_areatest_busy(&d,&pid));
    strcpy(c->application,"mines"); assert(desk_areatest_busy(&d,&pid));
    c->launch_origin=DESK_LAUNCH_SELFTEST; assert(!desk_areatest_busy(&d,&pid));
    c->launch_origin=DESK_LAUNCH_SCHEDULE; assert(!desk_areatest_busy(&d,&pid));
    c->launch_origin=DESK_LAUNCH_STARTUP; assert(!desk_areatest_busy(&d,&pid));
    c->launch_origin=DESK_LAUNCH_RUN; strcpy(c->application,"dosbox"); c->dosbox=1;
    assert(desk_areatest_busy(&d,&pid));
    c->dosbox=0; c->gpu_state=1; strcpy(c->application,"gfxdemo");
    assert(desk_areatest_busy(&d,&pid));
    c->gpu_state=0; c->v3_lease_wanted=1; assert(desk_areatest_busy(&d,&pid));
    c->v3_lease_wanted=0;
    exclusive=42; d.v3_lease_pid=42; d.v3_lease_state=1;
    assert(desk_areatest_busy(&d,&pid) && pid==42 && desk_areatest_interrupted(&d));
    c->launch_origin=DESK_LAUNCH_SELFTEST;
    assert(!desk_areatest_interrupted(&d));   /* the battery drives its own fixture */
    d.v3_lease_state=0; d.sh.lowres.memory.fullscreen=1;
    assert(desk_areatest_busy(&d,&pid) && pid==42);
    d.sh.lowres.memory.fullscreen=0; exclusive=0; c->channel=-1;
    assert(!desk_areatest_busy(&d,&pid));
    puts("PASS fx-fglock deferral: native broker identities, external/minimized sessions, provenance, graphics/DOS ownership and exit");
    return 0;
}
