/* Queue pressure and physical VGA register effects without a guest/device.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../../src/kernel/audio/sound_events.h"
#include "../../../src/kernel/vm/vga_sentry.h"
struct adapter { uint8_t seq_index, attr_index, seq[8], attr[32]; int data; unsigned writes; };
static uint8_t read_port(void *arg,uint16_t port)
{
    struct adapter *a=arg;
    switch (port) {
    case 0x3CC: return 1;
    case 0x3C4: return a->seq_index;
    case 0x3C5: return a->seq[a->seq_index&7];
    case 0x3C0: return a->attr_index;
    case 0x3C1: return a->attr[a->attr_index&31];
    case 0x3DA: a->data=0; return 0;
    default: assert(0); return 0;
    }
}
static void write_port(void *arg,uint16_t port,uint8_t value)
{
    struct adapter *a=arg; a->writes++;
    switch (port) {
    case 0x3C4: a->seq_index=value; break;
    case 0x3C5: a->seq[a->seq_index&7]=value; break;
    case 0x3C0:
        if (a->data) a->attr[a->attr_index&31]=value;
        else a->attr_index=value;
        a->data=!a->data; break;
    default: assert(0);
    }
}
static void queue(void)
{
    struct sound_events q={0};
    struct ciuki_sound_event e={.pid=7,.window=88,.kind=CIUKI_SOUND_NATIVE};
    assert(sound_event_push(&q,e,0));
    for (unsigned i=0;i<10000;i++) assert(!sound_event_push(&q,e,1));
    assert(q.count==1);
    e.kind=CIUKI_SOUND_PLAYSOUND; assert(!sound_event_push(&q,e,1));
    struct ciuki_sound_event out=sound_event_pop(&q);
    assert(out.pid==7 && out.window==88 && out.kind==3 && out.count==10002);
    assert(!sound_event_push(&q,e,249)); /* draining must not reset the throttle */
    assert(sound_event_push(&q,e,250));
    e.window=89; assert(sound_event_push(&q,e,250)); /* separate source window */
    for (unsigned i=1;i<=100;i++) { e.pid=100+i; assert(sound_event_push(&q,e,500)); }
    assert(q.count==SOUND_EVENTS);
    for (unsigned i=185;i<=200;i++) { out=sound_event_pop(&q); assert(out.pid==i); }
    assert(!sound_event_pop(&q).kind);
    e.pid=0; assert(!sound_event_push(&q,e,501));
}
static void dos(void)
{
    struct adapter a={.seq_index=4,.attr_index=0x25};
    a.seq[1]=0x09; a.attr[0x11]=3;
    struct vga_hardware_bus bus={.arg=&a,.in=read_port,.out=write_port};
    struct vga_sentry s={0};
    vga_sentry_begin(&s,&bus,0,0,100); assert(!a.writes && !s.effect);
    vga_sentry_begin(&s,&bus,2,0,100);
    assert(s.effect==2 && s.until==350 && a.attr[0x11]==60 && a.attr_index==0x25);
    vga_sentry_begin(&s,&bus,2,0,200); assert(s.until==350);
    vga_sentry_restore(&s,&bus); assert(a.attr[0x11]==3 && a.attr_index==0x25);
    vga_sentry_begin(&s,&bus,3,0,400);
    assert(a.seq[1]==0x29 && a.seq_index==4);
    a.seq[1]|=0x10; /* unrelated guest register update survives restoration */
    vga_sentry_restore(&s,&bus); assert(a.seq[1]==0x19 && a.seq_index==4);
    vga_sentry_begin(&s,&bus,2,1,800); assert(s.effect==3); /* graphics has no reliable border */
    vga_sentry_restore(&s,&bus); assert(!s.effect && a.seq[1]==0x19);
    vga_sentry_begin(&s,&bus,2,0,1000); a.attr[0x11]=7;
    vga_sentry_restore(&s,&bus); assert(a.attr[0x11]==7);
}
int main(void)
{
    setvbuf(stdout,NULL,_IOLBF,0);
    queue(); dos();
    puts("PASS SoundSentry bounded/coalesced queue, text border, graphics/display, restoration");
}
