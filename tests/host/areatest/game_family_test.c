/* Real launch-family accounting, including orphaned children and zombies.
 * SPDX-License-Identifier: MIT */
#include <ciuki/abi.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#define FAMILY_MAX 8u
struct app { uint32_t family[FAMILY_MAX]; unsigned family_count; };
static struct ciuki_proc_record rows[8];
static int count;
static const struct ciuki_proc_record *process_list(int *n) { *n=count;return rows; }
#include "../../../apps/areatest/game_family.inc"
int main(void)
{
    struct app a={.family={41},.family_count=1};
    /* Reverse enumeration requires more than one pass to find grandchildren. */
    rows[0]=(struct ciuki_proc_record){.pid=43,.ppid=42,.state=CIUKI_PROC_LIVE};
    rows[1]=(struct ciuki_proc_record){.pid=42,.ppid=41,.state=CIUKI_PROC_LIVE};
    rows[2]=(struct ciuki_proc_record){.pid=41,.ppid=8,.state=CIUKI_PROC_LIVE};
    rows[3]=(struct ciuki_proc_record){.pid=99,.ppid=8,.state=CIUKI_PROC_LIVE};count=4;
    assert(family_refresh(&a)==3 && a.family_count==3 && !family_has(&a,99));
    rows[1].state=rows[2].state=CIUKI_PROC_ZOMBIE;
    assert(family_refresh(&a)==1); /* exited parents do not count as running */
    rows[0].ppid=1;count=1;
    assert(family_refresh(&a)==1 && family_has(&a,43)); /* orphan retains identity */
    count=-1;assert(family_refresh(&a)==-1); /* unavailable is never proof of exit */
    count=0;assert(!family_refresh(&a));
    a.family_count=FAMILY_MAX;
    for (unsigned i=0;i<FAMILY_MAX;i++) a.family[i]=41+i;
    rows[0]=(struct ciuki_proc_record){.pid=49,.ppid=41,.state=CIUKI_PROC_LIVE};count=1;
    assert(family_refresh(&a)==-1 && a.family_count==FAMILY_MAX);
    puts("PASS game family: descendants, orphan without windows, zombies, unrelated process, unavailable list and capacity refusal");
}
