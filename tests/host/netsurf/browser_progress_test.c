/* Guest probe's actual policy on a virtual clock. SPDX-License-Identifier: MIT */
#include "src/kernel/probes/browser_progress.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    struct browser_progress p={0};uint64_t initial=120000;
    assert(browser_progress_deadline(&p,initial)==initial);
    for(unsigned second=1;second<214;second++) {
        assert(browser_progress_update(&p,0,second*154u*1024u,second*1000u));
        assert(browser_progress_deadline(&p,initial)==second*1000u+120000u);
    }
    uint64_t deadline=browser_progress_deadline(&p,initial);
    assert(deadline==333000);
    assert(!browser_progress_update(&p,0,p.bytes[0],332999));
    assert(!browser_progress_update(&p,0,1,332999));
    assert(!browser_progress_update(&p,0,268435457,332999));
    assert(!browser_progress_update(&p,2,1024,332999));
    assert(browser_progress_deadline(&p,initial)==deadline);
    assert(browser_progress_update(&p,1,65536,300000));
    assert(browser_progress_deadline(&p,initial)==420000);
    puts("PASS guest 120 s inactivity budget: progressing 213 s transfer, duplicate/backwards/quota/phase rejection and independent Save progress");
    return 0;
}
