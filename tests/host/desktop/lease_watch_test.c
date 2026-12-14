/* SPDX-License-Identifier: MIT
 * fx-q3cpu2: the desktop's watches under an exclusive full-screen lease
 * (apps/desktop/lease_watch.h) on the trial machine's boot 128 pattern:
 * 273 s of lease with a shortcut-folder watch signalled 3.9 times a second,
 * the mixer watch 805 times and 478 worker completions.
 *
 * The model is the kernel's contract for both watches: level-triggered
 * (readable from the first change until the desktop re-arms or reads it),
 * so a descriptor left out of the poll set keeps its signal. Fails on the
 * code before fx-q3cpu2 (no lease_watch.h; with every watch polled the
 * lease's wakes are the 2347 of the `old` run). */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "lease_watch.h"

struct source { enum desk_watch_kind kind; uint64_t period_us, next_us; unsigned signals, served, pending; };
struct run { unsigned wakes, wakes_by[DESK_WATCH_KINDS], completion_wakes, lost; };
#define LEASE_US 273000000ull
#define TURN_US 2000000ull      /* DESK_LEASE_TURN_NS: the lease's own turn */
static struct run replay(int policy)
{
    struct source s[]={
        {DESK_WATCH_LINKS,LEASE_US/1064u,0,0,0,0},
        {DESK_WATCH_MIXER,LEASE_US/805u,0,0,0,0},
        {DESK_WATCH_MEDIA,90000000ull,0,0,0,0},     /* a disc change during play */
    };
    const unsigned n=sizeof(s)/sizeof(*s);
    struct run r={0};
    uint64_t completion_period=LEASE_US/478u, completion_next=completion_period, turn_next=TURN_US;
    for (unsigned k=0;k<n;k++) s[k].next_us=s[k].period_us;
    /* The lease, then one second of desktop after it. */
    for (uint64_t now=0;now<LEASE_US+1000000ull;now+=1000) {
        int leased=now<LEASE_US;
        for (unsigned k=0;k<n;k++) if (leased && now>=s[k].next_us) { s[k].next_us+=s[k].period_us; s[k].signals++; s[k].pending=1; }
        int completion=0;
        if (leased && now>=completion_next) { completion_next+=completion_period; completion=1; }
        /* poll(): the set of this turn */
        int woke=0;
        for (unsigned k=0;k<n;k++) {
            int polled=policy ? desk_lease_watch_polled(leased,s[k].kind) : 1;
            if (polled && s[k].pending) {
                s[k].pending=0; s[k].served++;   /* one re-arm or read serves every change since the last */
                if (leased) { r.wakes_by[s[k].kind]++; woke=1; }
            }
        }
        if (completion) { r.completion_wakes++; woke=1; }
        if (leased && now>=turn_next) turn_next+=TURN_US;   /* timer turns are not "other" wakes */
        if (leased && woke) r.wakes++;
    }
    for (unsigned k=0;k<n;k++) {
        assert(s[k].signals && s[k].served && !s[k].pending);   /* every watch was served after its last change */
        r.lost+=s[k].pending;
    }
    return r;
}
int main(void)
{
    /* Without a lease every watch is polled; under it all but the mixer's
     * and the shortcut folders'. */
    for (int k=0;k<DESK_WATCH_KINDS;k++) {
        assert(desk_lease_watch_polled(0,(enum desk_watch_kind)k)==1);
        assert(desk_lease_watch_polled(1,(enum desk_watch_kind)k)==(k!=DESK_WATCH_MIXER && k!=DESK_WATCH_LINKS));
    }
    struct run old=replay(0), fix=replay(1);
    printf("fx-q3cpu2 lease wakes: old=%u (links=%u mixer=%u media=%u completion=%u) new=%u (links=%u mixer=%u media=%u completion=%u)\n",
        old.wakes,old.wakes_by[DESK_WATCH_LINKS],old.wakes_by[DESK_WATCH_MIXER],old.wakes_by[DESK_WATCH_MEDIA],old.completion_wakes,
        fix.wakes,fix.wakes_by[DESK_WATCH_LINKS],fix.wakes_by[DESK_WATCH_MIXER],fix.wakes_by[DESK_WATCH_MEDIA],fix.completion_wakes);
    assert(old.wakes_by[DESK_WATCH_LINKS]>=1060 && old.wakes_by[DESK_WATCH_MIXER]>=800 && old.wakes>=2300);
    assert(!fix.wakes_by[DESK_WATCH_LINKS] && !fix.wakes_by[DESK_WATCH_MIXER]);
    assert(fix.wakes_by[DESK_WATCH_MEDIA]==old.wakes_by[DESK_WATCH_MEDIA] && fix.wakes_by[DESK_WATCH_MEDIA]==3);
    assert(fix.completion_wakes==old.completion_wakes && fix.wakes<=fix.completion_wakes+3u);
    assert(!old.lost && !fix.lost);
    puts("PASS fx-q3cpu2 lease watch");
    return 0;
}
