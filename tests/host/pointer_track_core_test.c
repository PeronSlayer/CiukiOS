/* fx-t31-ui: the kernel pointer tracker's log and publication rules
 * (src/kernel/drivers/pointer_track_core.h): replay of unread motion,
 * fallback to the desktop's position when the log lost motion it had not
 * read, sequence wrap, disarmed tracking, speed remainders and clip.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../src/kernel/drivers/pointer_track_core.h"
#include <assert.h>
#include <stdio.h>

static struct ptrack_publish at(int32_t x,int32_t y,uint32_t sequence,uint32_t num)
{
    return (struct ptrack_publish){.armed=true,.generation=1,.sequence=sequence,.num=num,.x=x,.y=y,
        .width=1024,.height=768,.hot_x=4,.hot_y=3};
}
int main(void)
{
    struct ptrack t={0};
    /* disarmed: logged, not applied */
    assert(!ptrack_motion(&t,0,5,10) && t.count==1);
    struct ptrack_publish p=at(100,100,9,8); ptrack_set(&t,&p);
    assert(t.x==105 && t.y==100);              /* the unread motion replayed */
    assert(ptrack_motion(&t,1,-7,11) && t.y==93);
    p=at(105,93,11,8); ptrack_set(&t,&p); assert(t.x==105 && t.y==93);   /* all read */
    /* log overflow past the published sequence: the desktop's position stands */
    for (uint32_t s=12;s<12+PTRACK_LOG+5;s++) ptrack_motion(&t,0,1,s);
    p=at(200,200,11,8); ptrack_set(&t,&p); assert(t.x==200 && t.y==200);
    p=at(200,200,12+PTRACK_LOG+3,8); ptrack_set(&t,&p); assert(t.x==201);   /* within the log */
    /* sequence wrap */
    struct ptrack w={0}; p=at(10,10,0xfffffffeu,8); ptrack_set(&w,&p);
    ptrack_motion(&w,0,3,0xffffffffu); ptrack_motion(&w,0,4,0u); ptrack_motion(&w,0,5,1u);
    assert(w.x==22);
    p=at(10,10,0xffffffffu,8); ptrack_set(&w,&p); assert(w.x==19);
    /* speed 12/8 with remainders: 3 * (5*12/8) */
    struct ptrack v={0}; p=at(500,500,100,12); ptrack_set(&v,&p);
    ptrack_motion(&v,0,5,101); ptrack_motion(&v,0,5,102); ptrack_motion(&v,0,5,103);
    assert(v.x==500+22 && v.rx==4);            /* 60 -> 7 r4, 64 -> 8 r0, 60 -> 7 r4 */
    ptrack_motion(&v,0,-1,104); assert(v.x==521 && v.rx==0);   /* -12+4=-8 -> -1 r0 */
    /* clip and edges */
    struct ptrack c={0}; p=at(150,150,200,8); p.clip=true; p.clip_x=100; p.clip_y=100; p.clip_w=100; p.clip_h=50;
    ptrack_set(&c,&p); ptrack_motion(&c,0,500,201); ptrack_motion(&c,1,-500,202);
    assert(c.x==199 && c.y==100);
    puts("PASS fx-t31-ui pointer track core: unread motion replayed, lost log falls back, sequence wrap, speed remainders, clip");
    return 0;
}
