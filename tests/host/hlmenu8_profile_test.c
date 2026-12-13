/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <ciuki/abi.h>
#include <ciuki/w32_transport.h>
#include "../../src/kernel/proc/win32/paint_profile.h"
#include "../../src/kernel/proc/win32/gdi_profile.h"
int main(void) {
    struct w32_paint_slot page={.hwnd=74757,.tid=84};
    w32_paint_wait_charge(&page,W32_WORD,0x703c1234,0,0,93,72,65);
    w32_paint_wait_charge(&page,W32_WORD,0x703c1234,0,0,93,52,48);
    w32_paint_wait_charge(&page,W32_WORD,0x703c1234,0,0,95,21,19);
    assert(page.waits[0].count==2 && page.waits[0].blocked==113 && page.waits[0].max_wall==72);
    assert(!page.waits[0].owner && page.waits[0].value==93 && page.waits[1].value==95);
    for (unsigned i=0;i<20;i++) w32_paint_wait_charge(&page,W32_WAIT,i,3,95,0,10,9);
    assert(page.wait_dropped==14);
    struct w32_gdi_thread thread={.tid=95};
    w32_gdi_charge(&thread,1,true,100,10,200);
    w32_gdi_charge(&thread,3,true,102,11,205);
    w32_gdi_charge(&thread,3,false,105,12,250);
    assert(thread.depth==1 && !thread.costs[1].calls);
    w32_gdi_charge(&thread,1,false,110,15,300);
    assert(!thread.depth && thread.costs[1].calls==1 && thread.costs[1].user==10 &&
        thread.costs[1].kernel==5 && thread.costs[1].wall==100 && thread.costs[1].max_wall==100);
    w32_gdi_charge(&thread,1,false,999,999,999);assert(thread.costs[1].calls==1);
    puts("PASS fx-hlmenu8 wait object/value separation, overflow and thread CPU excludes 85 ms off CPU");
    return 0;
}
