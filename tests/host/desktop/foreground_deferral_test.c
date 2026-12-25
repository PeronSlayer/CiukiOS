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
/* fx-areafix item 2: the launcher's record (win32_native.c launch_pid_origin). */
static uint32_t recorded_pid; static unsigned recorded_origin;
static unsigned record_origin(struct desktop *d, uint32_t pid) { (void)d; return pid && pid==recorded_pid ? recorded_origin : DESK_LAUNCH_SHELL; }
static char logged[4096];
static void log_begin(FILE **f) { fflush(stderr); *f=tmpfile(); assert(*f); assert(dup2(fileno(*f),2)==2); }
static const char *log_end(FILE *f)
{
    fflush(stderr); rewind(f); size_t n=fread(logged,1,sizeof(logged)-1,f); logged[n]=0; return logged;
}
/* Trial boot 197: Worms (pid 48) and rtfm-edit.exe (pid 89), started by
 * the self-test through shell-open, kept DESK_LAUNCH_SHELL (their transport
 * was accepted before the launcher recorded SELFTEST) and every request of
 * the run was refused EBUSY without a word, cleanup included. */
static void areafix_gate(void)
{
    static struct desktop d;
    for (unsigned i=0;i<DESK_CLIENTS;i++) d.clients[i].channel=-1;
    struct desk_client *fixture=&d.clients[1], *driver=&d.clients[2];
    driver->channel=12; driver->pid=77; driver->selftest=1;
    assert(desk_areatest_active(&d));   /* item 1: the driver is connected */
    fixture->channel=11; fixture->pid=89; fixture->w32_client=1; fixture->fg_grant_ns=1; fixture->launch_origin=DESK_LAUNCH_SHELL;
    uint32_t pid=0;
    assert(desk_areatest_busy(&d,&pid) && pid==89);   /* no record: a user's program, as before */
    d.launch_pid_origin=record_origin; recorded_pid=89; recorded_origin=DESK_LAUNCH_SELFTEST;
    assert(!desk_areatest_busy(&d,&pid) && !desk_areatest_interrupted(&d));   /* the record says the self-test started it */
    assert(desk_areatest_selftest_pid(&d,89) && !desk_areatest_selftest_pid(&d,90) && !desk_areatest_selftest_pid(&d,0));
    assert(!desk_areatest_admit(&d,"launch",0,0));
    /* A user's game starts meanwhile: the run stops driving the desktop, says why, and may still clean up. */
    struct desk_client *game=&d.clients[3];
    game->channel=13; game->pid=120; game->launch_origin=DESK_LAUNCH_GAME;
    FILE *f; log_begin(&f);
    assert(desk_areatest_admit(&d,"launch",0,0)==-EBUSY);
    assert(desk_areatest_admit(&d,"launch",0,0)==-EBUSY);   /* repeated: counted */
    assert(!desk_areatest_admit(&d,"end_task",89,1));        /* its own fixture's End Task: cleanup */
    assert(desk_areatest_admit(&d,"switch_to",0,0)==-EBUSY);
    const char *text=log_end(f); fclose(f);
    assert(strstr(text,"[desktop] areatest refused what=launch reason=user-session pid=120 origin=2 pending=0 target=0\n"));
    assert(strstr(text,"[desktop] areatest refused what=launch reason=user-session pid=120 target=0 repeated=1\n"));
    assert(strstr(text,"[desktop] areatest refused what=switch_to reason=user-session pid=120 origin=2 pending=0 target=0\n"));
    game->channel=-1; driver->channel=-1; fixture->channel=-1;
    assert(!desk_areatest_active(&d));
    puts("PASS fx-areafix gate: a self-test launch recorded after its transport is the self-test's, cleanup of its own process passes the gate, every refusal is logged with its reason");
}
int main(void)
{
    areafix_gate();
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
