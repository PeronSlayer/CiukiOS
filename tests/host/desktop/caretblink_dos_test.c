/* SPDX-License-Identifier: MIT */
#include "replay_base.h"
#include "../../../apps/dosbox/window.h"
#include "../../../src/kernel/vm/dosvm_caret.h"
#include <assert.h>
#include <stdio.h>
static uint32_t pixels[640*480],blank[640*480];
static cvga_state vga;
int main(void)
{
    struct dosbox_window w={.properties=1,.caret_blink_ms=100,.caret_focused=1};
    for(unsigned i=0;i<DB_FIELD_COUNT;i++)if(db_kind(i)==DB_KIND_TEXT) {w.field=(int)i;w.page=(int)db_fields[i].page;break;}
    db_caret_restart(&w);db_caret_tick(&w,1000000000ull);w.dirty=0;
    struct du_rect r=db_caret_rect(&w);assert(r.w==1 && r.h==14);
    db_caret_tick(&w,1100000000ull);assert(!w.caret_on && w.dirty==2 && w.caret_next==1200000000ull);
    struct du_canvas c={pixels,640,480,{0,0,640,480}};
    for(unsigned i=0;i<640*480;i++)pixels[i]=0x123456u;
    db_paint(&w,&c,blank);
    for(int y=0;y<480;y++)for(int x=0;x<640;x++)if(x!=r.x || y<r.y || y>=r.y+r.h)assert(pixels[y*640+x]==0x123456u);
    w.caret_blink_ms=0;db_caret_tick(&w,2000000000ull);assert(w.caret_on && w.caret_next==UINT64_MAX);
    w.caret_focused=0;db_caret_tick(&w,3000000000ull);assert(!w.caret_next && !db_caret_rect(&w).w);
    struct dosvm_caret_clock clock={.system=1,.focused=1,.blink_ms=100};
    unsigned phase=CVGA_BLINK_VISIBLE|CVGA_CURSOR_VISIBLE;
    assert(dosvm_caret_phase(&clock,&vga,1000,1,0,phase)==phase);
    assert(dosvm_caret_phase(&clock,&vga,1100,1,0,phase)==CVGA_BLINK_VISIBLE);
    vga.crtc[15]=1;
    assert(dosvm_caret_phase(&clock,&vga,1101,1,0,phase)==phase && clock.next==1201000000ull);
    clock.blink_ms=0;clock.next=0;
    assert(dosvm_caret_phase(&clock,&vga,5000,1,0,phase)==phase);
    clock.focused=0;assert(dosvm_caret_phase(&clock,&vga,5001,1,0,phase)==CVGA_BLINK_VISIBLE && !clock.next);
    clock.focused=1;vga.crtc[10]=32;
    assert(dosvm_caret_phase(&clock,&vga,5002,1,0,phase)==CVGA_BLINK_VISIBLE);
    assert(dosvm_caret_phase(&clock,&vga,5003,1,1,phase)==phase);
    clock.system=0;assert(dosvm_caret_phase(&clock,&vga,5004,1,0,phase)==phase);
    puts("PASS DOS caret: properties rectangle-only paint, steady/focus; VMM rate, guest position/disable, fullscreen and character-blink preservation");
    return 0;
}
