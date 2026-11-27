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
static void mouse_acceleration_table(void)
{
    static const struct {int raw; int result[3];} rows[]={
        {0,{0,0,0}},{1,{1,1,1}},{5,{5,5,5}},{6,{6,6,6}},
        {7,{7,14,14}},{9,{9,18,18}},{10,{10,20,20}},{11,{11,22,44}},
        {-6,{-6,-6,-6}},{-7,{-7,-14,-14}},{-10,{-10,-20,-20}},{-11,{-11,-22,-44}}};
    for(unsigned k=0;k<sizeof(rows)/sizeof(*rows);k++) for(unsigned a=0;a<3;a++) {
        int32_t r=0;
        assert(ciuki_mouse_motion(rows[k].raw,6,10,a,8,&r)==rows[k].result[a] && !r);
        struct ptrack t={.width=4096,.height=4096,.x=2000,.y=2000,.num=8,
                         .threshold1=6,.threshold2=10,.acceleration=a};
        ptrack_apply(&t,0,rows[k].raw); ptrack_apply(&t,1,rows[k].raw);
        assert(t.x==2000+rows[k].result[a] && t.y==t.x);
    }
    int32_t r=0;
    assert(ciuki_mouse_motion(INT32_MAX,6,10,2,64,&r)==INT32_MAX);
    assert(ciuki_mouse_motion(INT32_MIN,6,10,2,64,&r)==INT32_MIN);
    assert(ciuki_mouse_motion(7,6,10,2,3,&r)==5 && r==2);
    assert(ciuki_mouse_motion(-7,6,10,2,3,&r)==-5 && !r);
    /* The second test is independent, even for reversed thresholds. */
    assert(ciuki_mouse_motion(7,10,6,2,8,&r)==14);
    for(unsigned speed=1;speed<=20;speed++) assert(ciuki_mouse_numerator(speed)>0);
    assert(ciuki_mouse_numerator(10)==8);
    puts("PASS fx-mouseaccel table: strict original-distance thresholds, levels 0/1/2, both signs/axes, fractions, saturation");
}
/* Acceleration is per packet, so summing raw motion before a stale desktop
 * publication is replayed would change the path. Expected pixels come from
 * the documented 6/10 boundaries, independently of the shared transform. */
static void mouse_acceleration_replay(void)
{
    for(unsigned a=0;a<3;a++) for(int sign=-1;sign<=1;sign+=2) {
        int factor=a==2 ? 4 : a==1 ? 2 : 1;
        struct ptrack t={0}, combined={0};
        struct ptrack_publish p=at(300,300,10,8);
        p.threshold1=6; p.threshold2=10; p.acceleration=a;
        ptrack_set(&t,&p); ptrack_set(&combined,&p);
        ptrack_motion(&t,0,sign*6,11); ptrack_motion(&t,1,-sign*11,12);
        ptrack_motion(&t,0,sign*6,13); ptrack_motion(&t,1,-sign*11,14);
        int x=300+sign*12, y=300-sign*22*factor;
        assert(t.x==x && t.y==y && !t.rx && !t.ry);
        ptrack_set(&t,&p); /* nothing read: replay all four original records */
        assert(t.x==x && t.y==y && !t.rx && !t.ry);
        p.sequence=12; p.x=300+sign*6; p.y=300-sign*11*factor;
        ptrack_set(&t,&p); /* first pair read: replay only the second pair */
        assert(t.x==x && t.y==y && !t.rx && !t.ry);
        ptrack_motion(&combined,0,sign*12,11);
        ptrack_motion(&combined,1,-sign*22,12);
        assert(combined.x==300+sign*12*factor && combined.y==y);
        if(a) assert(combined.x!=t.x);
    }
    puts("PASS fx-mouseaccel replay: original packet boundaries, full/partial stale publications, both signs/axes and levels 0/1/2");
}
int main(void)
{
    mouse_acceleration_table();
    mouse_acceleration_replay();
    struct ptrack t={0};
    /* disarmed: logged, not applied */
    assert(!ptrack_motion(&t,0,5,10) && t.count==1);
    struct ptrack_publish p=at(100,100,9,8); ptrack_set(&t,&p);
    assert(t.x==105 && t.y==100);              /* the unread motion replayed */
    assert(ptrack_motion(&t,1,-7,11) && t.y==93);
    p=at(105,93,11,8); ptrack_set(&t,&p); assert(t.x==105 && t.y==93);   /* all read */
    /* fx-t31-ui review, input read, stall, publish: the desktop read up to
     * sequence 11 (x=105), stalled while more motion than the log holds
     * arrived (the kernel moved the pointer with it), then published its old
     * state. The pointer stays where the motion put it, never back at 105. */
    uint32_t seq=12;
    for (unsigned k=0;k<PTRACK_LOG+40;k++) ptrack_motion(&t,k&1,(k&1) ? 0 : 1,seq++);
    int32_t ahead=t.x; assert(ahead==105+(int32_t)(PTRACK_LOG+40)/2 && t.lost_valid);
    p=at(105,93,11,8); ptrack_set(&t,&p); assert(t.x==ahead && t.y==93);
    p=at(105,93,11,8); p.hot_x=15; p.hot_y=15; p.num=12; ptrack_set(&t,&p);   /* new shape and speed taken */
    assert(t.x==ahead && t.hot_x==15 && t.num==12);
    /* once the desktop has read everything, its position is the pointer */
    p=at(ahead,93,seq-1,8); ptrack_set(&t,&p); assert(t.x==ahead);
    /* a disarmed tracker that lost motion takes the desktop's position */
    struct ptrack q={0};
    for (uint32_t s=1;s<PTRACK_LOG+20;s++) ptrack_motion(&q,0,1,s);
    p=at(300,300,3,8); ptrack_set(&q,&p); assert(q.x==300 && q.y==300);
    p=at(300,300,PTRACK_LOG+15,8); ptrack_set(&q,&p); assert(q.x==304);   /* within the log: replayed */
    /* a lost log after a mode change (other screen) also takes the desktop's */
    p=at(200,200,1,8); p.width=800; p.height=600; ptrack_set(&t,&p); assert(t.x==200);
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
    /* fx-usbhid: an absolute position (USB tablet) lands where the desktop
     * puts it (x*(w-1)/65535), ignores the speed, keeps the remainders, is
     * clipped, and replays after a publication like relative motion. */
    struct ptrack a={0}; p=at(10,10,300,12); ptrack_set(&a,&p);
    a.rx=3;
    assert(ptrack_motion(&a,PTRACK_ABSOLUTE,(int32_t)(32768u | 65535u<<16),301));
    assert(a.x==(int32_t)(32768LL*1023/65535) && a.y==767 && a.rx==3);
    assert(ptrack_motion(&a,PTRACK_ABSOLUTE,0,302) && a.x==0 && a.y==0);   /* the top-left corner is a position too */
    p=at(10,10,300,12); ptrack_set(&a,&p); assert(a.x==0 && a.y==0);           /* replayed: absolute entries included */
    p=at(10,10,302,8); p.clip=true; p.clip_x=100; p.clip_y=100; p.clip_w=10; p.clip_h=10; ptrack_set(&a,&p);
    ptrack_motion(&a,PTRACK_ABSOLUTE,(int32_t)(65535u | 65535u<<16),303); assert(a.x==109 && a.y==109);
    puts("PASS fx-usbhid pointer track core: absolute positions scaled, clipped, replayed, speed-free");
    puts("PASS fx-t31-ui pointer track core: unread motion replayed, input read/stall/publish keeps the pointer, lost log after disarm or mode change takes the desktop, sequence wrap, speed remainders, clip");
    return 0;
}
