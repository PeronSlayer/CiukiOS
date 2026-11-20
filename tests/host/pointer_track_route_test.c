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
int fbdev_cursor_track(uint32_t generation, int32_t x, int32_t y) { (void)generation; (void)x; (void)y; return 0; }
static unsigned wakes;
void kwait_init(struct kwait *q) { (void)q; }
void kwait_wake_irq(struct kwait *q, bool io) { (void)q; (void)io; wakes++; }
void kwait_wake_all(struct kwait *q) { (void)q; wakes++; }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{ (void)q; (void)cond; (void)arg; (void)deadline; return false; }
static struct task fake_task;
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{ (void)name; (void)fn; (void)arg; (void)prio; return &fake_task; }

int main(void)
{
    int32_t x, y;
    /* not armed: the route moves nothing */
    pointer_track_route(100, 100);
    assert(!pointer_track_position(91, &x, &y) && !wakes);
    struct ciuki_pointer_track t={.size=sizeof(t),.generation=91,.flags=CIUKI_POINTER_TRACK_ARMED|CIUKI_POINTER_TRACK_CLIP,
        .sequence=1,.x=320,.y=240,.hot_x=4,.hot_y=3,.speed=8,.clip_x=0,.clip_y=0,.clip_w=640,.clip_h=480};
    assert(!pointer_track_publish(&t));
    assert(pointer_track_position(91, &x, &y) && x==316 && y==237);
    unsigned before=wakes;
    pointer_track_route(500, 400);
    assert(pointer_track_position(91, &x, &y) && x==496 && y==397 && wakes==before+1);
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
    return 0;
}
