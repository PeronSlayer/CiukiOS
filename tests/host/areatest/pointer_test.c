/* SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/pointer.h"
#include <assert.h>
static unsigned calls,fail_at,held,presses,releases,moves,waits;
static int step(void) { return ++calls==fail_at ? -5:0; }
static int move(void *ctx,int x,int y) { (void)ctx; assert(x>=0 && y>=0); moves++; return step(); }
static int button(void *ctx,unsigned b,int down) {
    (void)ctx; assert(b==1 || b==2);
    if(down) {held|=1u<<b; presses++;} else {held&=~(1u<<b); releases++;}
    return step();
}
static int wait_ms(void *ctx,unsigned ms) {(void)ctx;assert(ms<=10000); waits++;return step();}
int main(void) {
    const char *good[]={"move,caption","click,client,20,30","double,task","right,caption","drag,se,30,40","rdrag,client,10,10,80,-5","hover,network,1200","click,close","hover,listbottom,1200"};
    const char *bad[]={"","click","click,else","move,caption,1","hover,network,99","hover,network,10001","drag,se,0,0","drag,se,2049,0","click,client,-1,1","click,client,1,1,1","click,client,1,+1","hover,network,1x","rdrag,caption,1","move,caption,1,2,3,4,5,6"};
    struct at_pointer p;
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) assert(at_pointer_parse(bad[i],&p)<0);
    struct at_pointer_io io={NULL,move,button,wait_ms};
    for(unsigned i=0;i<sizeof(good)/sizeof(*good);i++) {
        assert(!at_pointer_parse(good[i],&p));
        calls=fail_at=held=presses=releases=moves=waits=0;
        assert(!at_pointer_run(&p,100,100,&io) && !held);
        unsigned total=calls;
        if(p.action==ATP_DOUBLE) assert(presses==2 && releases==2);
        if(p.action==ATP_DRAG || p.action==ATP_RDRAG) assert(moves==13);
        for(unsigned f=1;f<=total;f++) {
            calls=held=presses=releases=moves=waits=0; fail_at=f;
            assert(at_pointer_run(&p,100,100,&io)<0);
            assert(!held && presses==releases);
        }
    }
    calls=fail_at=held=presses=releases=moves=waits=0;
    assert(!at_pointer_drag_hold(100,100,250,300,&io) && held==(1u<<1) && presses==1 && releases==0);
    unsigned total=calls;assert(!button(NULL,1,0) && !held);
    for(unsigned f=1;f<=total;f++) {
        calls=held=presses=releases=moves=waits=0;fail_at=f;
        assert(at_pointer_drag_hold(100,100,250,300,&io)<0);
        assert(!held && presses==releases);
    }
    puts("PASS pointer recipes: grammar, pacing, held drag and release on every injected failure");
}
