/* fx-t31-ui: motion-time hardware pointer (see pointer_track_core.h).
 *
 * Windows 3.1 DDK, display drivers, MoveCursor: "The MoveCursor function is
 * called at mouse-interrupt time, outside of the main thread of Windows
 * processing" (ddag31qh.hlp, MoveCursor); Windows 95 DDK, "Cursor Position
 * and Appearance": as the user moves the mouse VMOUSE calls the cursor's
 * MOVECURSOR. ReactOS moves the pointer from its raw-input thread
 * (msgqueue.c co_MsqInsertMouseMessage -> GreMovePointer) before any
 * application reads the WM_MOUSEMOVE.
 *
 * CiukiOS decodes PS/2 bytes on the kernel work thread and USB reports in
 * their interrupt; every relative motion bound for the desktop passes
 * i8042.c enqueue(), which calls pointer_track_motion() under the queue's
 * exclusion. The register writes of a display driver's cursor_move are not
 * interrupt-safe (Savage: CRTC index/data pairs CR46-CR49), so the move runs
 * on a small P_DEVICE task, under the presenter lock every other display
 * request takes (fbdev_cursor_track). It never waits for the desktop, its
 * frames or its storage work. The desktop stays the owner: it publishes its
 * position, shape hotspot, speed and clip (INPUT_POINTER_TRACK), the kernel
 * only advances that position by the motion the desktop has not read yet.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/fbdev.h>
#include <ciuki/pointer_track.h>
#include "pointer_track_core.h"

/* fx-hlmenu4: the full-screen lease route's position while it carries the
 * mouse (proc/lease_input.c); weak for the host fixtures without it. */
extern bool lease_input_route_position(int32_t *x, int32_t *y) __attribute__((weak));
static struct ptrack track;
static struct kwait changed;
static struct task *mover;
static uint32_t moved_serial;
static struct ciuki_pointer_track_stats stats;

void pointer_track_motion(unsigned axis, int32_t delta, uint32_t sequence)
{
    uint32_t f = irq_save();
    bool moved = ptrack_motion(&track, axis, delta, sequence);
    if (moved) stats.motions++;
    irq_restore(f);
    /* fx-t31-ui review: USB and serial mice report with interrupts off
     * (input_external_event); sync.h allows only kwait_wake_irq there. */
    if (moved && mover) kwait_wake_irq(&changed, false);
}
/* fx-gamecursor: while the full-screen lease route carries the mouse
 * (proc/lease_input.c, INPUT_LEASE_ROUTE) the desktop reads no motion and
 * pointer_track_motion is not called. The route's own position, computed
 * with the same arithmetic in the desktop's coordinates (the leased screen
 * at the origin), is then the pointer's: an armed tracker takes it as is.
 * Any context, under the input queue's exclusion like pointer_track_motion. */
void pointer_track_route(int32_t x, int32_t y)
{
    uint32_t f = irq_save();
    bool moved = track.armed && (track.x != x || track.y != y);
    if (moved) {
        track.x = ptrack_clamp(x, 0, track.width - 1); track.y = ptrack_clamp(y, 0, track.height - 1);
        /* fx-gamecursor2: and the published clip (the leased surface in the
         * desktop's space), as every motion is (ptrack_apply). */
        if (track.clip) {
            track.x = ptrack_clamp(track.x, track.clip_x, track.clip_x + track.clip_w - 1);
            track.y = ptrack_clamp(track.y, track.clip_y, track.clip_y + track.clip_h - 1);
        }
        track.serial++; stats.motions++;
    }
    irq_restore(f);
    if (moved && mover) kwait_wake_irq(&changed, false);
}
void pointer_track_disarm(void)
{
    uint32_t f = irq_save();
    if (track.armed) { track.armed = false; track.serial++; stats.disarms++; }
    irq_restore(f);
}
bool pointer_track_position(uint32_t generation, int32_t *x, int32_t *y)
{
    uint32_t f = irq_save();
    bool armed = track.armed && track.generation == generation;
    if (armed) ptrack_top_left(&track, x, y);   /* fx-gamecursor2: mapped onto a scaled lease */
    irq_restore(f);
    return armed;
}
static bool pending(void *arg)
{
    (void)arg;
    return track.armed && track.serial != moved_serial;
}
static void mover_main(void *arg)
{
    (void)arg;
    for (;;) {
        kwait_wait_until(&changed, pending, 0, UINT64_MAX);
        uint32_t f = irq_save();
        uint32_t serial = track.serial, generation = track.generation;
        bool armed = track.armed;
        int32_t x, y;
        ptrack_top_left(&track, &x, &y);
        moved_serial = serial;
        irq_restore(f);
        if (!armed) continue;
        int e = fbdev_cursor_track(generation, x, y);
        if (e) stats.refused++;
        else stats.moves++;
        /* Trial evidence without a record per motion: the first move, the
         * first refusal, then every 4096th move. */
        if ((!e && (stats.moves == 1 || !(stats.moves & 4095u))) || (e && stats.refused == 1))
            klog("[pointer] track moves=%u refused=%u last_error=%d motions=%u publications=%u disarms=%u",
                 stats.moves, stats.refused, e, stats.motions, stats.publications, stats.disarms);
    }
}
/* fx-gamecursor2: the record's size is CIUKI_POINTER_TRACK_V1_SIZE (no map
 * fields) or the whole record; flag MAP needs the whole record and CLIP. */
int pointer_track_publish(const struct ciuki_pointer_track *p)
{
    if (!p || (p->size != sizeof(*p) && p->size != CIUKI_POINTER_TRACK_V1_SIZE && p->size != CIUKI_POINTER_TRACK_V2_SIZE)) return -EINVAL;
    if (p->size==sizeof(*p) && (p->threshold1>INT32_MAX || p->threshold2>INT32_MAX || p->acceleration>2)) return -EINVAL;
    const struct fb_device *fb = fbdev_get();
    bool armed = (p->flags & CIUKI_POINTER_TRACK_ARMED) != 0;
    if (!armed) { pointer_track_disarm(); return 0; }
    if (!fb->width || !fb->height) return -ENODEV;
    if (p->generation != fb->generation) return -EAGAIN;
    bool map = (p->flags & CIUKI_POINTER_TRACK_MAP) != 0;
    bool clip = (p->flags & CIUKI_POINTER_TRACK_CLIP) != 0;
    /* Without a map the space is the screen; with one, the desktop's. */
    uint32_t width = map ? p->space_width : fb->width, height = map ? p->space_height : fb->height;
    if (map && (p->size < CIUKI_POINTER_TRACK_V2_SIZE || !clip || !width || !height || width > 16384u || height > 16384u ||
                !p->divisor || p->divisor > 8u || !p->scale || p->scale > 8u ||
                p->map_x < -65536 || p->map_x > 65535 || p->map_y < -65536 || p->map_y > 65535 ||
                p->origin_x < -65536 || p->origin_x > 65535 || p->origin_y < -65536 || p->origin_y > 65535))
        return -EINVAL;
    if (p->x < 0 || p->y < 0 || (uint32_t)p->x >= width || (uint32_t)p->y >= height ||
        p->hot_x < 0 || p->hot_y < 0 || p->hot_x > 63 || p->hot_y > 63 || !p->speed || p->speed > 64 ||
        p->rx <= -8 || p->rx >= 8 || p->ry <= -8 || p->ry >= 8 || (p->flags & ~7u)) return -EINVAL;
    if (clip && (p->clip_x < 0 || p->clip_y < 0 || p->clip_w <= 0 || p->clip_h <= 0 ||
                 (uint32_t)p->clip_x + (uint32_t)p->clip_w > width ||
                 (uint32_t)p->clip_y + (uint32_t)p->clip_h > height)) return -EINVAL;
    if (!mover) {
        kwait_init(&changed);
        struct task *created = task_create_kernel("pointer", mover_main, 0, P_DEVICE);
        if (!created) return -ENOMEM;
        /* fx-hlblack3: task_create_kernel returns a task that is not on the
         * run queue (state T_BLOCKED, no waiter record); only task_start
         * makes it run. Without it mover_main never executed: no wake of
         * `changed` finds a waiter that never waited. Every trial log has
         * ptrack=P/M/0/0/D (moves and refusals both 0 with thousands of
         * motions) and no "[pointer] track" record; the pointer of a leased
         * screen whose mouse is routed to the game (the desktop reads no
         * motion then) stood where the lease began. */
        mover = created;
        task_start(created);
    }
    struct ptrack_publish q = { .armed = true, .clip = clip, .generation = p->generation, .sequence = p->sequence,
        .threshold1=p->size==sizeof(*p) ? p->threshold1 : 0,
        .threshold2=p->size==sizeof(*p) ? p->threshold2 : 0,
        .acceleration=p->size==sizeof(*p) ? p->acceleration : 0,
        .num = p->speed, .x = p->x, .y = p->y, .rx = p->rx, .ry = p->ry, .hot_x = p->hot_x, .hot_y = p->hot_y,
        .width = (int32_t)width, .height = (int32_t)height,
        .clip_x = p->clip_x, .clip_y = p->clip_y, .clip_w = p->clip_w, .clip_h = p->clip_h,
        .map = map, .map_x = map ? p->map_x : 0, .map_y = map ? p->map_y : 0,
        .origin_x = map ? p->origin_x : 0, .origin_y = map ? p->origin_y : 0,
        .divisor = map ? (int32_t)p->divisor : 1, .scale = map ? (int32_t)p->scale : 1 };
    uint32_t f = irq_save();
    /* fx-hlmenu4 (T23 upd13r boot 151, Half-Life's launcher: "the cursor is
     * seen both where it is and at the centre of the screen" over the menu's
     * texts; lease-cursor-hw ptrack=419/2211/1414/0/3, 419 publications in
     * one lease). While the lease route carries the mouse the desktop reads
     * no motion (lease_input_divert takes it before pointer_track_motion
     * logs it), so its mouse_x/mouse_y stay where the route was armed (the
     * centre, where the program put the pointer) until the route ends
     * (input.c lease_route_apply). Every publication during the route (a
     * new hotspot at each SetCursor over the owner-drawn buttons, a clip, a
     * sequence) set the tracker to that stale position and the mover put
     * the hardware cursor there, until the next routed motion put it back.
     * The position is the route's then: a shape change never moves the
     * pointer (Win32 SetCursor: "Sets the cursor shape.",
     * learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcursor;
     * the display driver's SetCursor and MoveCursor are separate entries,
     * Windows 95 DDK "Cursor Support"). Read with interrupts off, so no
     * routed motion falls between the read and the set. */
    int32_t route_x, route_y;
    if (lease_input_route_position && lease_input_route_position(&route_x, &route_y)) {
        q.x = route_x; q.y = route_y; q.exact = true;
        stats.routed++;
    }
    int32_t x, y, nx, ny;
    ptrack_top_left(&track, &x, &y);
    bool was = track.armed && track.generation == q.generation;
    ptrack_set(&track, &q);
    ptrack_top_left(&track, &nx, &ny);
    /* Move when the pointer's top-left changes: newer motion replayed, a
     * new hotspot or a new map. */
    bool ahead = !was || x != nx || y != ny;
    if (!ahead) moved_serial = track.serial;     /* nothing new to show */
    stats.publications++;
    irq_restore(f);
    if (ahead) kwait_wake_all(&changed);
    return 0;
}
void pointer_track_snapshot(struct ciuki_pointer_track_stats *out)
{
    uint32_t f = irq_save(); *out = stats; irq_restore(f);
}
