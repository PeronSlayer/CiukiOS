/* fx-gamecursor: production drivers/pointer_track.c while the full-screen
 * lease route carries the mouse (proc/lease_input.c calls
 * pointer_track_route with its position). An armed tracker takes the
 * route's position at once (clamped to the leased mode), wakes the mover,
 * and fbdev's cursor requests then read it (pointer_track_position); a
 * disarmed tracker or another generation ignores it. The mover task is not
 * run: its body is fbdev_cursor_track with that position.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/cpu.h>
#undef irq_save
#undef irq_restore
static unsigned irq_depth;
#define irq_save() (++irq_depth)
#define irq_restore(f) do { assert((f)==irq_depth); irq_depth--; } while (0)
#include "../../src/kernel/drivers/pointer_track.c"

void klog(const char *fmt, ...) { (void)fmt; }
static struct fb_device fb={.width=640,.height=480,.generation=91};
const struct fb_device *fbdev_get(void) { return &fb; }
static unsigned tracked; static int32_t tracked_x, tracked_y; static uint32_t tracked_generation;
int fbdev_cursor_track(uint32_t generation, int32_t x, int32_t y)
{ tracked++; tracked_generation=generation; tracked_x=x; tracked_y=y; return 0; }
/* fx-hlmenu4: the lease route (proc/lease_input.c lease_input_route_position). */
static bool route_armed; static int32_t route_x, route_y;
bool lease_input_route_position(int32_t *x, int32_t *y)
{
    assert(irq_depth);   /* read with interrupts off, with the set */
    if (route_armed) { *x=route_x; *y=route_y; }
    return route_armed;
}
static unsigned wakes;
void kwait_init(struct kwait *q) { (void)q; }
void kwait_wake_irq(struct kwait *q, bool io) { (void)q; (void)io; wakes++; }
void kwait_wake_all(struct kwait *q) { (void)q; wakes++; }
/* fx-hlblack3: the scheduler's rule for a created kernel task (core/task.c
 * task_alloc: state T_BLOCKED, not on the run queue; task_start queues it).
 * A wake of a wait queue reaches only tasks that already wait on it, so a
 * task that was never started never runs. The model runs the mover's body
 * for one turn when the task was started: its wait returns when its
 * predicate holds and leaves the endless loop at the next wait. */
#include <setjmp.h>
static struct task fake_task;
static void (*mover_fn)(void *);
static bool mover_started;
static jmp_buf mover_out;
static unsigned mover_waits;
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{
    (void)q; (void)deadline;
    if (mover_waits++ || !cond(arg)) longjmp(mover_out,1);
    return true;
}
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{ (void)name; (void)arg; (void)prio; mover_fn=fn; return &fake_task; }
void task_start(struct task *t) { assert(t==&fake_task); mover_started=true; }
static void scheduler_turn(void)
{
    if (!mover_started || !mover_fn) return;
    mover_waits=0;
    if (!setjmp(mover_out)) mover_fn(0);
}

int main(void)
{
    int32_t x, y;
    /* not armed: the route moves nothing */
    pointer_track_route(100, 100);
    assert(!pointer_track_position(91, &x, &y) && !wakes);
    struct ciuki_pointer_track t={.size=sizeof(t),.generation=91,.flags=CIUKI_POINTER_TRACK_ARMED|CIUKI_POINTER_TRACK_CLIP,
        .sequence=1,.x=320,.y=240,.hot_x=4,.hot_y=3,.speed=8,.clip_x=0,.clip_y=0,.clip_w=640,.clip_h=480};
    t.acceleration=3; assert(pointer_track_publish(&t)==-EINVAL);
    t.acceleration=1; t.threshold1=6; t.threshold2=10;
    assert(!pointer_track_publish(&t));
    assert(track.threshold1==6 && track.threshold2==10 && track.acceleration==1);
    /* Older producers keep their existing linear behavior. */
    t.size=CIUKI_POINTER_TRACK_V2_SIZE;
    assert(!pointer_track_publish(&t) && !track.acceleration);
    t.size=sizeof(t); assert(!pointer_track_publish(&t) && track.acceleration==1);
    t.acceleration=0; assert(!pointer_track_publish(&t));
    assert(pointer_track_position(91, &x, &y) && x==316 && y==237);
    unsigned before=wakes;
    pointer_track_route(500, 400);
    assert(pointer_track_position(91, &x, &y) && x==496 && y==397 && wakes==before+1);
    /* fx-hlblack3: the mover task runs (it was never started: trial records
     * ptrack=P/M/0/0/D, moves 0 for thousands of motions) and gives the
     * display driver the routed position, once per change. */
    unsigned moved=tracked;
    scheduler_turn();
    assert(tracked==moved+1 && tracked_generation==91 && tracked_x==496 && tracked_y==397);
    scheduler_turn();
    assert(tracked==moved+1);
    struct ciuki_pointer_track_stats st; pointer_track_snapshot(&st);
    assert(st.moves>=1 && !st.refused);
    puts("PASS fx-hlblack3 pointer mover: the created task is started and moves the hardware pointer to the routed position");
    /* the same position wakes nobody; outside the mode is clamped */
    pointer_track_route(500, 400); assert(wakes==before+1);
    pointer_track_route(900, -5);
    assert(pointer_track_position(91, &x, &y) && x==639-4 && y==0-3);
    /* another generation (the desktop's own mode after the lease) reads nothing */
    assert(!pointer_track_position(55, &x, &y));
    /* disarmed at the revoke: the route is ignored again */
    pointer_track_disarm(); before=wakes;
    pointer_track_route(10, 10);
    assert(!pointer_track_position(91, &x, &y) && wakes==before && !irq_depth);
    puts("PASS fx-gamecursor pointer track route: an armed tracker takes the routed position (clamped), wakes the mover once per change, ignores it disarmed or on another generation");

    /* fx-gamecursor2: a 320x200 surface at scale 2 centred on 640x480 (oy
     * 40), the lease window's client at (16,24) of an 800x600 desktop, window
     * scale 1: the tracker keeps the desktop's coordinates and maps them as
     * compositor.c lease_pointer_map does. */
    struct ciuki_pointer_track m={.size=sizeof(m),.generation=91,
        .flags=CIUKI_POINTER_TRACK_ARMED|CIUKI_POINTER_TRACK_CLIP|CIUKI_POINTER_TRACK_MAP,
        .sequence=10,.x=116,.y=74,.hot_x=4,.hot_y=3,.speed=8,.clip_x=16,.clip_y=24,.clip_w=320,.clip_h=200,
        .map_x=0,.map_y=40,.origin_x=16,.origin_y=24,.divisor=1,.scale=2,.space_width=800,.space_height=600};
    assert(!pointer_track_publish(&m));
    assert(pointer_track_position(91, &x, &y) && x==0+(116-16)*2-4 && y==40+(74-24)*2-3);
    /* motion at interrupt time, in desktop units: one unit is two pixels */
    pointer_track_motion(0, 5, 11); pointer_track_motion(1, -3, 12);
    assert(pointer_track_position(91, &x, &y) && x==(121-16)*2-4 && y==40+(71-24)*2-3);
    /* the clip is the leased surface in the desktop's space (800x600 is not
     * the 640x480 mode: a position past the mode's width is valid) */
    pointer_track_route(700, 500);
    assert(pointer_track_position(91, &x, &y) && x==(335-16)*2-4 && y==40+(223-24)*2-3);
    /* window scale 2 (divisor): C integer division as the desktop's */
    m.divisor=2; m.sequence=13; m.x=117; m.y=75; m.clip_w=640; m.clip_h=400;
    assert(!pointer_track_publish(&m));
    assert(pointer_track_position(91, &x, &y) && x==((117-16)/2)*2-4 && y==40+((75-24)/2)*2-3);
    /* the record before the map (60 bytes) is still accepted, without MAP */
    struct ciuki_pointer_track v1=t; v1.size=CIUKI_POINTER_TRACK_V1_SIZE; v1.sequence=14;
    assert(!pointer_track_publish(&v1) && pointer_track_position(91, &x, &y) && x==320-4 && y==240-3);
    v1.flags|=CIUKI_POINTER_TRACK_MAP; assert(pointer_track_publish(&v1)==-EINVAL);
    /* MAP needs CLIP, a divisor and scale 1..8, a bounded space; the position
     * and clip lie in the space */
    struct ciuki_pointer_track bad=m; bad.flags&=~CIUKI_POINTER_TRACK_CLIP; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.divisor=0; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.scale=9; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.space_width=0; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.space_height=20000; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.x=800; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.clip_w=800; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.map_x=70000; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.flags|=8u; assert(pointer_track_publish(&bad)==-EINVAL);
    bad=m; bad.size=sizeof(bad)-4; assert(pointer_track_publish(&bad)==-EINVAL);
    /* without MAP the space is the mode: 700 is past 640 */
    bad=t; bad.x=700; assert(pointer_track_publish(&bad)==-EINVAL);
    assert(!irq_depth);
    {
        /* fx-hlmenu4: T23 upd13r boot 151, Half-Life's 640x480 launcher.
         * The desktop armed the route with its pointer at the centre and
         * reads no motion while the route carries the mouse; the user moves
         * to a menu text at (90,190); each SetCursor over the owner-drawn
         * buttons changes the hotspot and the desktop publishes its stale
         * (320,240). The pointer stays where the route put it: one cursor. */
        struct ciuki_pointer_track h={.size=sizeof(h),.generation=91,
            .flags=CIUKI_POINTER_TRACK_ARMED|CIUKI_POINTER_TRACK_CLIP|CIUKI_POINTER_TRACK_MAP,
            .sequence=40,.x=320,.y=240,.hot_x=0,.hot_y=0,.speed=8,.clip_x=0,.clip_y=0,.clip_w=640,.clip_h=480,
            .map_x=0,.map_y=0,.origin_x=0,.origin_y=0,.divisor=1,.scale=1,.space_width=640,.space_height=480};
        route_armed=true; route_x=320; route_y=240;
        assert(!pointer_track_publish(&h));
        assert(pointer_track_position(91, &x, &y) && x==320 && y==240);
        /* the routed mouse moves (lease_input_divert -> pointer_track_route);
         * a motion bound for the desktop before the arm (sequence 41, unread
         * when it published) is in the log and must not be replayed again */
        pointer_track_motion(0, 7, 41);
        route_x=90; route_y=190; pointer_track_route(90, 190);
        assert(pointer_track_position(91, &x, &y) && x==90 && y==190);
        scheduler_turn();
        assert(tracked_x==90 && tracked_y==190);
        struct ciuki_pointer_track_stats s0; pointer_track_snapshot(&s0);
        for (int k=0;k<34;k++) {   /* lease 6735: hw_shapes=34 */
            h.hot_x=k&1 ? 6 : 0; h.hot_y=k&1 ? 1 : 0; h.sequence=40+(uint32_t)k;
            assert(!pointer_track_publish(&h));
            assert(pointer_track_position(91, &x, &y) && x==90-h.hot_x && y==190-h.hot_y);
            scheduler_turn();
            /* the mover never shows the desktop's stale centre */
            assert(tracked_x==90-h.hot_x && tracked_y==190-h.hot_y);
        }
        struct ciuki_pointer_track_stats s1; pointer_track_snapshot(&s1);
        assert(s1.routed==s0.routed+34 && s1.publications==s0.publications+34);
        /* the route ends: the desktop takes the route's position
         * (input.c lease_route_apply) and publishes it; its own again */
        route_armed=false;
        h.x=90; h.y=190; h.hot_x=h.hot_y=0; h.sequence=80;
        assert(!pointer_track_publish(&h) && pointer_track_position(91, &x, &y) && x==90 && y==190);
        pointer_track_snapshot(&s0); assert(s0.routed==s1.routed);
        /* without the route a publication is the desktop's (no change) */
        h.x=200; h.y=100; h.sequence=81;
        assert(!pointer_track_publish(&h) && pointer_track_position(91, &x, &y) && x==200 && y==100);
        /* a routed position outside the clip is clamped into it */
        route_armed=true; route_x=700; route_y=-3; h.clip_w=320; h.clip_h=200; h.x=10; h.y=10; h.sequence=82;
        assert(!pointer_track_publish(&h) && pointer_track_position(91, &x, &y) && x==319 && y==0);
        route_armed=false;
        assert(!irq_depth);
        puts("PASS fx-hlmenu4 pointer track route: a publication during the lease route keeps the routed position (no jump to the desktop's stale centre at each SetCursor), no replay; the desktop's position again after the route");
    }
    {
        /* fx-hlmenu4 round 4 (review F2): an absolute pointer (USB tablet)
         * under an armed route. Its motion is not routed: the desktop and the
         * tracker follow it, and proc/lease_input.c then answers no route
         * position (lease.absolute). The route stays armed at the centre;
         * each SetCursor publication over the menu's texts is the desktop's
         * tablet point, so the pointer never alternates with the centre. */
        struct ciuki_pointer_track h={.size=sizeof(h),.generation=91,
            .flags=CIUKI_POINTER_TRACK_ARMED|CIUKI_POINTER_TRACK_CLIP|CIUKI_POINTER_TRACK_MAP,
            .sequence=100,.x=320,.y=240,.hot_x=0,.hot_y=0,.speed=8,.clip_x=0,.clip_y=0,.clip_w=640,.clip_h=480,
            .map_x=0,.map_y=0,.origin_x=0,.origin_y=0,.divisor=1,.scale=1,.space_width=640,.space_height=480};
        route_armed=true; route_x=320; route_y=240;
        assert(!pointer_track_publish(&h));
        assert(pointer_track_position(91, &x, &y) && x==320 && y==240);
        /* the tablet moves to (159,359): i8042.c enqueue logs it; lease_input
         * saw INPUT_POINTER_ABS and gives no route position any more */
        route_armed=false;
        pointer_track_motion(PTRACK_ABSOLUTE, (int32_t)(16384u | 49152u << 16), 101);
        assert(pointer_track_position(91, &x, &y) && x==159 && y==359);
        scheduler_turn();
        assert(tracked_x==159 && tracked_y==359);
        struct ciuki_pointer_track_stats s0; pointer_track_snapshot(&s0);
        for (int k=0;k<16;k++) {
            /* even k: the desktop has not read the tablet's motion yet (its
             * sequence and position are older): the tracker replays it */
            h.hot_x=k&1 ? 6 : 0; h.hot_y=k&1 ? 1 : 0;
            if (k&1) { h.sequence=101; h.x=159; h.y=359; } else { h.sequence=100; h.x=320; h.y=240; }
            assert(!pointer_track_publish(&h));
            assert(pointer_track_position(91, &x, &y) && x==159-h.hot_x && y==359-h.hot_y);
            scheduler_turn();
            assert(tracked_x==159-h.hot_x && tracked_y==359-h.hot_y);
        }
        /* the next tablet point, then a publication: still the tablet's */
        pointer_track_motion(PTRACK_ABSOLUTE, (int32_t)(32768u | 16384u << 16), 102);
        h.hot_x=h.hot_y=0; h.sequence=101; h.x=159; h.y=359;
        assert(!pointer_track_publish(&h) && pointer_track_position(91, &x, &y) && x==319 && y==119);
        struct ciuki_pointer_track_stats s1; pointer_track_snapshot(&s1);
        assert(s1.routed==s0.routed && s1.publications==s0.publications+17);
        assert(!irq_depth);
        puts("PASS fx-hlmenu4 round 4 pointer track absolute: with a tablet under an armed route every publication keeps the tablet's point (the desktop's, with its unread motion replayed), never the route's centre");
    }
    puts("PASS fx-gamecursor2 pointer track map: a scaled, centred lease maps the desktop's position (motion, route, window scale) onto the leased mode; the 60-byte record still works; map validation");
    return 0;
}
