/* fx-dinputdirect: mouse input straight to the full-screen game.
 *
 * Windows 98: the mouse VxD's interrupt-time event procedure hands each
 * packet to DirectInput's VxD (DINPUT.VXD keeps the buffered device data of
 * an acquired device) and to USER's raw input queue; an exclusive full-screen
 * DirectX/OpenGL program reads them without the shell ever running
 * (DirectX 7 SDK, "DirectInput Device Data", "Cooperative Levels"; Wine 9
 * dlls/dinput/mouse.c keeps the same split: raw deltas for the device,
 * WM_MOUSEMOVE positions for USER). In CiukiOS the session desktop read every
 * event of the merged queue and forwarded each motion to the game as two
 * channel messages (DESK_V3_RELATIVE_EVENT for DirectInput, DESK_MOTION for
 * USER): about 250 messages a second and a full desktop turn each while Quake
 * III played (fx-q3perf4).
 *
 * While the desktop arms the route (abi.h INPUT_LEASE_ROUTE), the merged
 * queue's relative motion, wheel and the three main buttons go to the lease
 * holder here instead, already in the desktop's form: the raw delta, the
 * client position computed with the desktop's own integer arithmetic
 * (Control Panel speed with remainders, screen and DESK_V3_CLIP clamps,
 * drivers/pointer_track_core.h), the button swap. Keys keep the desktop path.
 * The route only exists for the Win32 holder of the active present lease,
 * from the session desktop, outside the trusted console; secure attention,
 * the lease revoke and the holder's exit disarm it here, and the desktop's
 * next ROUTE call reads back the final pointer state.
 *
 * fx-phantomclick: button transitions are never invented or lost by the
 * route's own bookkeeping (Linux 6.12 drivers/hid/hid-input.c and
 * drivers/input/input.c: state is per device, a lost report never invents a
 * press; Windows 98 mouse VxD hands every button transition to its sinks).
 * - A full ring gives up its oldest motion or wheel record, never a button
 *   transition: a dropped release left the game's button held (continuous
 *   fire after one click) and a dropped press delivered a release alone.
 * - The state the holder has read (read_buttons) is kept apart from the
 *   authoritative one (buttons). When the desktop ends the route, the
 *   transitions the holder never read are handed back to the desktop's own
 *   path (input_lease_handback) in the physical (unswapped) form, so the
 *   program's view converges on the final state exactly once; the records
 *   themselves are not replayed and a kernel-side disarm (secure attention,
 *   revoke, holder exit) hands nothing back: the program's DirectInput state
 *   is cleared by the deactivation that caused it.
 *
 * fx-scperf round 3: the route is also armed for a full-screen program that
 * neither captures the pointer nor uses DirectInput (StarCraft: every mouse
 * event took a whole desktop turn, up to the desktop's 25 % share, and
 * preempted the game's frame copy; trial upd12r route=no-pointer-window).
 * Windows 98's mouse VxD hands each packet to USER's raw input thread, which
 * queues WM_MOUSEMOVE/WM_xBUTTONx to the window under the cursor in the
 * foreground program; the shell is never involved. When the desktop arms
 * with flag COVER, its target window covers the leased screen and is
 * topmost there, so every position hits it as desk_hit would. Every record
 * carries the desktop's id of the target window (window, in the record's
 * generation field): USER delivers it to that window exactly as the
 * desktop's DESK_MOTION/DESK_BUTTON packet named it. USER reads the ring
 * without a capture only while the route is a COVER route (queue status
 * CIUKI_W32_QUEUE_LEASE_COVER); a captured route's records still wait for
 * the capture, or for the desktop's disarm and its hand-back.
 * Latency record: the time from each record's queueing to the holder's read
 * (TSC when calibrated, else the 1 ms tick), "[input] lease latency" every
 * 2 s of reads, and its totals in the disarm records.
 *
 * fx-sclat: the read is USER's pump, which runs only inside the program's
 * own message calls (PeekMessage, GetMessage, MsgWaitForMultipleObjects);
 * Windows 98 too hands input to "the appropriate message queue" (Resource
 * Kit, chapter 28, User) and the program sees it when it next asks. Trial
 * upd12t (StarCraft, pid 44): every bad 2 s window (avg 158-396 ms, max
 * 0.76-1.44 s) was a menu or mission transition after a click, the game's
 * PeekMessage yields down from about 10,000 to 715-4,177 a second and 0.58 s
 * of a second spent polling GetTickCount, the frames stopped for 0.7-1.1 s.
 * So the record now splits each record's wait at the program's first message
 * call that could have taken it: before it the program was not asking (its
 * own work: a load, a fade, a blocking call); after it the record waited on
 * us (USER skipped it, the status page lagged, a woken waiter was not
 * scheduled). The calls are seen where they end, after their pump
 * (lease_input_message_call): an empty PeekMessage's yield, a SELECT that
 * returned a message, and a message wait (W32_WAIT_SERVICES, which a routed
 * record ends) from entry to return. A thread's call that ends now began
 * after its previous call ended, so it passed every record queued before
 * that; a record queued while a thread of the holder waits for messages is
 * asked for at once. Records whose program part is LEASE_NOT_READING_US or
 * more are "not reading"; the others, the latency of a program in its
 * message loop, are "reading".
 *
 * fx-wormsmouse: one cursor position, which SetCursorPos sets. Windows 98
 * keeps a single system cursor position: the mouse VxD's motion moves it at
 * interrupt time and SetCursorPos sets it (Microsoft Learn, SetCursorPos,
 * GetCursorPos: "the position of the mouse cursor, in screen coordinates";
 * GetMessagePos is the one tied to the last message). Wine 10.0 has the
 * same single position in the server: queue_mouse_message adds a relative
 * move to desktop cursor.x/y when the input is queued, set_cursor_pos sets
 * it and queues a WM_MOUSEMOVE at the new position with always_queue, and
 * merge_mousemove gives the newest queued WM_MOUSEMOVE that position, so no
 * move computed before the call is delivered after it with the old origin.
 * Worms Armageddon's game window (wa.exe, WM_MOUSEMOVE handler at 0x48b060)
 * adds each WM_MOUSEMOVE's lParam minus its centre to the camera and calls
 * SetCursorPos(centre); a WM_MOUSEMOVE exactly at the centre is ignored.
 * While routed, USER's SetCursorPos only reached the desktop (DESK_V3_WARP),
 * which no longer moves the routed mouse: the kernel position was never
 * recentred, so every routed WM_MOUSEMOVE carried the whole distance from
 * the centre since the route was armed, and the camera ran away (trial
 * upd12t, 85-152 SetCursorPos per 2 s with route=armed; owner: the mouse
 * "schizza all'improvviso in ogni visuale"). lease_input_cursor is USER's
 * GetCursorPos/SetCursorPos on the route: the warp sets the position in the
 * exclusion of the IRQ-time divert, the unread position records after the
 * ring's last button or wheel record are superseded and one position record
 * is queued at the new position, as Wine's merged or new WM_MOUSEMOVE (the
 * superseded ones never reach the program or the latency record). Record:
 * "[input] lease cursor" every 2 s of holder calls: SetCursorPos calls,
 * races (warps that found unread pre-warp positions) and the records they
 * superseded, cursor descriptor reads, the largest distance from the last
 * warp seen by those reads and by the delivered position records, and the
 * per-axis multiplier the route's ballistics applied to each hardware
 * motion (x1 only at speed 8: the route scales linearly, num/8).
 * fx-cursorshm: USER reads the queue page directly on a current kernel.
 * Only legacy GetCursorPos calls contribute to gets and get_dx/get_dy.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/abi.h>
#include <ciuki/process.h>
#include <ciuki/task.h>
#include <ciuki/uaddr.h>
#include <ciuki/lease_input.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
#include <ciuki/input.h>
#include <ciuki/work.h>
#include <ciuki/timing.h>
#include <ciuki/w32_objects.h>
#include "../drivers/pointer_track_core.h"
#pragma weak klog
extern bool display_present_holder(uint32_t pid) __attribute__((weak));
bool input_secure_trusted(void); /* drivers/i8042.c */
extern bool display_dos_fullscreen_active(void) __attribute__((weak));
extern void w32_changed_wake(void) __attribute__((weak));
extern void pointer_track_route(int32_t, int32_t) __attribute__((weak)); /* fx-gamecursor */
extern bool security_same(const struct process *, const struct process *) __attribute__((weak));
/* fx-gamekeys: keys keep the desktop path, but one line per lease proves on
 * a hardware log what the keyboard did meanwhile (drivers/i8042.c
 * input_key_snapshot, ciuki/input.h). */
static struct input_key_stats key_base, key_end;
static uint32_t key_holder;
static bool key_record_due;

/* 1024 records: about 2.5 s of a 100 Hz PS/2 mouse (four records a packet)
 * while the game loads or stalls; the oldest motion/wheel records are
 * dropped and counted, button transitions are kept. */
#define LEASE_RING 1024u
static struct {
    bool armed, relative, swap, cover;
    /* fx-hlmenu4 round 4 (review F2): an absolute pointer (USB tablet,
     * INPUT_POINTER_ABS) moved since the arm. It is not routed: the desktop
     * and the tracker follow it, and lease.pos does not. */
    bool absolute;
    uint32_t holder, holder_slot, buttons, read_buttons, sequence, delivered, lost, arms, window;
    uint64_t tick;
    int32_t origin_x, origin_y;
    uint32_t scale;
    struct ptrack pos;
    unsigned head, count, asked;
    bool warped;                      /* fx-wormsmouse: a SetCursorPos since the arm */
    int32_t warp_x, warp_y;           /* its client position */
    uint32_t warp_sequence;           /* the route's record sequence at that warp */
} lease;
static struct lease_buffers {
    struct ciuki_input_event ring[LEASE_RING];
    uint64_t queued_at[LEASE_RING];   /* fx-scperf: stamp_now() of each record */
    /* fx-sclat: stamp_now() of the first message call of the program that
     * could have taken the record; set for the first `asked` records from
     * head (queueing order: always a prefix of the ring). */
    uint64_t asked_at[LEASE_RING];
} *lease_buffers;
int lease_input_reserve(void)
{
    if (lease_buffers) return 0;
    lease_buffers=kpages_alloc(sizeof(*lease_buffers));
    return lease_buffers ? 0 : -ENOMEM;
}
/* fx-sclat: the holder's threads that make message calls, by Win32 thread
 * id: when each one's last call ended, and whether it waits for messages
 * now. Least recently used replaced; a thread seen for the first time
 * passes nothing until its second call (its first one's start is unknown). */
#define LEASE_POLLERS 4u
static struct lease_poller { uint32_t tid; bool waiting; uint64_t end; } pollers[LEASE_POLLERS];
/* fx-scperf round 3: queue-to-read latency of the routed records. window:
 * the current 2 s record; total: the whole route (the disarm records).
 * fx-sclat: reading/not_reading split the records by the program's part of
 * the wait (before its first message call that could take the record); ours
 * is the rest (after that call, to the read). */
struct lease_latency {
    uint64_t start, sum_us, reading_sum_us;
    uint32_t records, reads, max_us, over1, over4, over16, renews;
    uint32_t reading, reading_max_us, reading_over16;
    uint32_t not_reading, not_reading_max_us, ours_max_us, ours_over4;
};
static struct lease_latency lat_window, lat_total;
#define LEASE_LATENCY_WINDOW_MS 2000u
/* fx-sclat: a program that asks for its next message within 100 ms (ten
 * frames a second) of a record's queueing is reading; a longer program
 * part means it was elsewhere (loading, fading, blocked in its own call). */
#define LEASE_NOT_READING_US 100000u
/* core/mtrr.c: the TSC read the presenter's records use (display_present.c). */
extern uint64_t framebuffer_cycles(void) __attribute__((weak));
static bool stamp_tsc(void) { return g_cpu_tsc && g_tsc_per_ms && framebuffer_cycles; }
static uint64_t stamp_now(void) { return stamp_tsc() ? framebuffer_cycles() : g_ticks; }
static uint32_t stamp_us(uint64_t from, uint64_t to)
{
    if (to <= from) return 0;
    uint64_t us = stamp_tsc() ? (to - from) * 1000u / g_tsc_per_ms : (to - from) * 1000u;
    return us > UINT32_MAX ? UINT32_MAX : (uint32_t)us;
}
/* us: queue to read; ours: from the first message call that could have
 * taken the record to the read (0 when the read was that call). */
static void latency_add(struct lease_latency *l, uint32_t us, uint32_t ours)
{
    l->records++; l->sum_us += us;
    if (us > l->max_us) l->max_us = us;
    if (us > 1000u) l->over1++;
    if (us > 4000u) l->over4++;
    if (us > 16000u) l->over16++;
    if (ours > us) ours = us;
    if (us - ours >= LEASE_NOT_READING_US) {
        l->not_reading++;
        if (us > l->not_reading_max_us) l->not_reading_max_us = us;
    } else {
        l->reading++; l->reading_sum_us += us;
        if (us > l->reading_max_us) l->reading_max_us = us;
        if (us > 16000u) l->reading_over16++;
    }
    if (ours > l->ours_max_us) l->ours_max_us = ours;
    if (ours > 4000u) l->ours_over4++;
}
static uint32_t latency_avg(const struct lease_latency *l)
{ return l->records ? (uint32_t)(l->sum_us / l->records) : 0; }
static uint32_t reading_avg(const struct lease_latency *l)
{ return l->reading ? (uint32_t)(l->reading_sum_us / l->reading) : 0; }
/* fx-sclat: the split in its own line after "[input] lease latency" and
 * after each disarm record (kind "split" / "route-split"): klog's line is
 * 256 bytes, and the earlier records keep their exact form. */
static void split_record(const char *kind, uint32_t holder, const struct lease_latency *l)
{
    if (!klog) return;
    klog("[input] lease %s holder=%u reading=%u reading_avg_us=%u reading_max_us=%u reading_over16ms=%u "
         "not_reading=%u not_reading_max_us=%u ours_max_us=%u ours_over4ms=%u", kind, holder, l->reading,
         reading_avg(l), l->reading_max_us, l->reading_over16, l->not_reading, l->not_reading_max_us,
         l->ours_max_us, l->ours_over4);
}
/* fx-sclat: the records queued before `before` (a prefix of the ring, in
 * queueing order) that no message call had passed yet: asked for at `at`. */
static void mark_asked(uint64_t before, uint64_t at)
{
    while (lease.asked < lease.count) {
        unsigned i = (lease.head + lease.asked) % LEASE_RING;
        if (lease_buffers->queued_at[i] >= before) break;
        lease_buffers->asked_at[i] = at; lease.asked++;
    }
}
static bool poller_waiting(void)
{
    for (unsigned i = 0; i < LEASE_POLLERS; i++) if (pollers[i].tid && pollers[i].waiting) return true;
    return false;
}
static void pollers_reset(void)
{
    for (unsigned i = 0; i < LEASE_POLLERS; i++) pollers[i] = (struct lease_poller){ 0 };
}
/* fx-wormsmouse: the holder's cursor calls and the route's ballistics.
 * accel: per hardware motion of one axis, |applied| against |raw|: 0, below
 * 1x, exactly 1x, (1x,2x), [2x,4x), 4x and more (Microsoft Learn,
 * mouse_event: Windows doubles a motion above MouseThreshold1 and doubles
 * again above MouseThreshold2, "up to four times"). */
#define LEASE_ACCEL_BUCKETS 6u
struct lease_cursor_stats {
    uint64_t start;
    uint32_t warps, races, superseded, appended, refused, gets, records, motions;
    uint32_t get_dx, get_dy, msg_dx, msg_dy;
    uint32_t accel[LEASE_ACCEL_BUCKETS];
};
static struct lease_cursor_stats cur_window, cur_total;
static uint32_t distance(int32_t a, int32_t b)
{ int64_t d = (int64_t)a - b; return (uint32_t)(d < 0 ? -d : d > UINT32_MAX ? UINT32_MAX : d); }
static void cursor_max(uint32_t *field, uint32_t value) { if (value > *field) *field = value; }
static void cursor_record(bool final);
static unsigned accel_bucket(int32_t raw, int32_t applied)
{
    uint64_t r = distance(raw, 0), a = distance(applied, 0);
    return !a ? 0 : a < r ? 1 : a == r ? 2 : a < 2 * r ? 3 : a < 4 * r ? 4 : 5;
}

/* The Win32 publication of the route: the holder's enrolled waits
 * (w32_service_ready reads lease_input_pending) and its queue status page
 * (CIUKI_W32_QUEUE_LEASE, which USER's pump tests before it reads the ring;
 * CIUKI_W32_QUEUE_LEASE_COVER, fx-scperf, the route's kind). It runs on the
 * device worker because the records are queued with interrupts off.
 * fx-w32wake round 2: through a latch (ciuki/work.h), not a ring entry. A
 * full work ring dropped the entry (kwork_queue false, `[work] lost=`) and
 * nothing asked again while the route's ring stayed non-empty: the program
 * saw its input at the next unrelated Win32 change or at USER's 3 s full
 * call. The latch's raised bit cannot be dropped, and the worker clears it
 * before this callback, so a publication asked for from then on is a new
 * turn; the callback reads the level (lease.count, lease.cover), not the
 * event that raised it. */
static void wake_work(void *arg)
{
    (void)arg;
    if (w32_changed_wake) w32_changed_wake();
}
static struct kwork_latch wake_latch = KWORK_LATCH(wake_work, 0);
/* Called with interrupts off (the input queue's exclusion and the route's
 * own); the raise is safe in an interrupt. */
static void wake_locked(void)
{
    kwork_latch_raise(&wake_latch);
}
/* The ring is full: free one slot. The oldest record that is not a button
 * transition goes (the older records move up one place to close the gap);
 * only a ring made of button records gives up its oldest. */
static void make_room(void)
{
    unsigned victim = 0;
    while (victim < lease.count && lease_buffers->ring[(lease.head + victim) % LEASE_RING].type == CIUKI_INPUT_BUTTON) victim++;
    if (victim == lease.count) victim = 0;
    for (unsigned k = victim; k > 0; k--) {
        lease_buffers->ring[(lease.head + k) % LEASE_RING] = lease_buffers->ring[(lease.head + k - 1) % LEASE_RING];
        lease_buffers->queued_at[(lease.head + k) % LEASE_RING] = lease_buffers->queued_at[(lease.head + k - 1) % LEASE_RING];
        lease_buffers->asked_at[(lease.head + k) % LEASE_RING] = lease_buffers->asked_at[(lease.head + k - 1) % LEASE_RING];
    }
    if (victim < lease.asked) lease.asked--;   /* fx-sclat: the asked prefix loses the victim */
    lease.head = (lease.head + 1) % LEASE_RING; lease.count--; lease.lost++;
}
static void push(uint32_t type, int32_t code, int32_t value, int32_t value2, uint64_t tick)
{
    lease.tick = tick;
    if (lease.count == LEASE_RING) make_room();
    unsigned at = (lease.head + lease.count) % LEASE_RING;
    /* fx-scperf: generation names the route's target window (abi.h). */
    lease_buffers->ring[at] = (struct ciuki_input_event){
        .sequence = ++lease.sequence, .source = CIUKI_INPUT_SOURCE_LEASE, .generation = lease.window, .type = type,
        .monotonic_ns = tick * UINT64_C(1000000), .code = code, .value = value, .value2 = value2 };
    uint64_t now = stamp_now();
    lease_buffers->queued_at[at] = now;
    lease.count++;
    /* fx-sclat: a thread of the holder waits for messages: this record (and
     * any older one not yet passed) is asked for from now; what follows is
     * the wake and USER's pump. */
    if (poller_waiting()) mark_asked(UINT64_MAX, now);
}
static int32_t client(int32_t screen, int32_t origin)
{ return (screen - origin) / (int32_t)(lease.scale ? lease.scale : 1u); }

/* fx-cursorshm: publish now, even when the ring was already nonempty.
 * Resolve the frame under the same IRQ exclusion as w32_status_unmap.
 * A reused process slot must never receive the old holder's position. */
static void cursor_publish_locked(bool armed, int32_t x, int32_t y)
{
    struct process *p = proc_at_slot(lease.holder_slot);
    if (!p || p->pid != lease.holder || p->state != PROC_LIVE || !p->w32) return;
    uint32_t frame = p->w32->status_frame;
    if (frame) lease_cursor_publish(P2V(frame), armed, lease.window, x, y);
}

bool lease_input_divert(uint16_t type, uint16_t code, int32_t value, uint64_t tick)
{
    if (!lease.armed) return false;
    bool was_empty = !lease.count;
    if (type == INPUT_REL && (code == INPUT_X || code == INPUT_Y)) {
        /* apps/desktop/input.c CIUKI_INPUT_MOTION: RELATIVE_EVENT with the raw
         * delta first, then the scaled, clamped position to the captor. */
        if (lease.relative)
            push(CIUKI_INPUT_MOTION, 1, code == INPUT_X ? value : 0, code == INPUT_Y ? value : 0, tick);
        int32_t before = code == INPUT_Y ? lease.pos.y : lease.pos.x;
        ptrack_apply(&lease.pos, code == INPUT_Y, value);
        if (value) {   /* fx-wormsmouse: the multiplier this motion got */
            unsigned b = accel_bucket(value, (code == INPUT_Y ? lease.pos.y : lease.pos.x) - before);
            cur_window.accel[b]++; cur_total.accel[b]++; cur_window.motions++; cur_total.motions++;
        }
        int32_t x = client(lease.pos.x, lease.origin_x), y = client(lease.pos.y, lease.origin_y);
        push(CIUKI_INPUT_MOTION, 0, x, y, tick);
        cursor_publish_locked(true, x, y);
        /* fx-gamecursor: a shown lease pointer follows the routed mouse. */
        if (pointer_track_route) pointer_track_route(lease.pos.x, lease.pos.y);
    } else if (type == INPUT_REL && (code == INPUT_WHEEL || code == INPUT_HWHEEL)) {
        push(code == INPUT_WHEEL ? CIUKI_INPUT_WHEEL : CIUKI_INPUT_HWHEEL, 0, value, 0, tick);
    } else if (type == INPUT_BTN && code <= INPUT_MIDDLE) {
        int32_t button = (int32_t)code + 1;
        if (lease.swap && button != 3) button = button == 1 ? 2 : 1;
        uint32_t mask = 1u << (button - 1);
        if (value) lease.buttons |= mask; else lease.buttons &= ~mask;
        push(CIUKI_INPUT_BUTTON, button, value ? 1 : 0, 0, tick);
    } else {
        /* keys, text, extra buttons, absolute tablets: the desktop. A tablet's
         * position is then the desktop's, not the route's (fx-hlmenu4 round 4). */
        if (type == INPUT_POINTER_ABS) lease.absolute = true;
        return false;
    }
    if (was_empty) wake_locked();
    return true;
}

/* fx-hlmenu4: the routed pointer's position while the route carries the
 * mouse (drivers/pointer_track.c pointer_track_publish takes it instead of
 * the desktop's, which reads no motion meanwhile). Any context.
 * Round 4 (review F2): not once an absolute pointer moved during the route.
 * Its motion is not diverted (lease_input_divert), so the desktop's
 * mouse_x/mouse_y and the tracker follow the tablet while lease.pos stays
 * where the route was armed; the desktop's publication is right then (and
 * the tracker replays the tablet's unread positions after it). */
bool lease_input_route_position(int32_t *x, int32_t *y)
{
    uint32_t f = irq_save();
    bool armed = lease.armed && !lease.absolute;
    if (armed) { *x = lease.pos.x; *y = lease.pos.y; }
    irq_restore(f);
    return armed;
}
static void state_out(struct ciuki_input_lease *s)
{
    s->flags = (lease.armed ? CIUKI_INPUT_LEASE_ARM : 0) | (lease.relative ? CIUKI_INPUT_LEASE_RELATIVE : 0) |
        (lease.pos.clip ? CIUKI_INPUT_LEASE_CLIP : 0) | (lease.swap ? CIUKI_INPUT_LEASE_SWAP : 0) |
        (lease.armed && lease.cover ? CIUKI_INPUT_LEASE_COVER : 0);
    s->holder = lease.holder; s->buttons = lease.buttons; s->window = lease.window;
    s->x = lease.pos.x; s->y = lease.pos.y; s->rx = lease.pos.rx; s->ry = lease.pos.ry;
    s->delivered = lease.delivered; s->lost = lease.lost;
}
static void disarm_locked(void)
{
    if (lease.armed) {
        cursor_publish_locked(false, 0, 0);
        input_key_snapshot(&key_end); key_holder = lease.holder; key_record_due = true;
    }
    lease.armed = false;
    lease.head = lease.count = lease.asked = 0;   /* a revoked route delivers nothing more */
    pollers_reset();   /* fx-sclat */
}
/* fx-gamekeys: presses/releases/repeats are key edges and autorepeats queued
 * during the lease, coalesced the autorepeats folded into an unread one,
 * held the keys still down at the end (the desktop releases them for the
 * program: synthesised key-ups), overruns/resyncs/overflow/forgotten the
 * keyboard bytes or queue records lost meanwhile. */
static void key_record(void)
{
    uint32_t f = irq_save();
    bool due = key_record_due; key_record_due = false;
    struct input_key_stats a = key_base, b = key_end; uint32_t holder = key_holder;
    irq_restore(f);
    if (!due || !klog) return;
    klog("[input] lease keys holder=%u presses=%llu releases=%llu repeats=%llu coalesced=%llu held=%u "
         "overruns=%llu resyncs=%llu overflow=%llu forgotten=%llu", holder,
         (unsigned long long)(b.presses - a.presses), (unsigned long long)(b.releases - a.releases),
         (unsigned long long)(b.repeats - a.repeats), (unsigned long long)(b.coalesced - a.coalesced),
         b.keys_down, (unsigned long long)(b.overruns - a.overruns),
         (unsigned long long)(b.resync - a.resync), (unsigned long long)(b.overflow - a.overflow),
         (unsigned long long)(b.forgotten - a.forgotten));
}
/* IRQ-safe (secure attention arrives in the keyboard IRQ): no log here; the
 * desktop's next ROUTE call records the kernel's reason once. */
static const char *kernel_reason;
void lease_input_disarm(const char *reason)
{
    uint32_t f = irq_save();
    if (lease.armed) kernel_reason = reason;
    disarm_locked();
    irq_restore(f);
}
int lease_input_route(struct process *desktop, struct ciuki_input_lease *s)
{
    if (!lease_buffers) return -ENOMEM;
    if (!desktop || (s->size != sizeof(*s) && s->size != CIUKI_INPUT_LEASE_V1_SIZE)) return -EINVAL;
    if (s->size==sizeof(*s) && (s->threshold1>INT32_MAX || s->threshold2>INT32_MAX || s->acceleration>2)) return -EINVAL;
    uint32_t g = irq_save();
    const char *reason = kernel_reason; kernel_reason = 0;
    irq_restore(g);
    if (reason && klog) klog("[input] lease route=disarmed holder=%u reason=%s delivered=%u lost=%u cover=%u "
                             "latency_avg_us=%u latency_max_us=%u over4ms=%u renews=%u",
                             lease.holder, reason, lease.delivered, lease.lost, lease.cover,
                             latency_avg(&lat_total), lat_total.max_us, lat_total.over4, lat_total.renews);
    if (reason) { split_record("route-split", lease.holder, &lat_total); key_record(); cursor_record(true); }
    if (!(s->flags & CIUKI_INPUT_LEASE_ARM)) {
        uint32_t f = irq_save();
        bool was = lease.armed, cover = lease.cover; uint32_t holder = lease.holder;
        struct lease_latency total = lat_total;
        uint32_t unread = was ? (lease.read_buttons ^ lease.buttons) & 7u : 0;
        disarm_locked(); state_out(s);
        if (was && cover) wake_locked();   /* fx-scperf: the status pages drop LEASE_COVER */
        /* The holder never read these transitions: the desktop's own path
         * carries the net result to the program, in order, once. */
        if (unread)
            for (unsigned b = 0; b < 3; b++) if (unread & (1u << b)) {
                unsigned phys = lease.swap && b != 2 ? 1u - b : b;
                input_lease_handback((uint16_t)phys, (lease.buttons & (1u << b)) != 0, lease.tick);
            }
        irq_restore(f);
        if (was && klog) klog("[input] lease route=disarmed holder=%u reason=desktop delivered=%u lost=%u cover=%u "
                              "latency_avg_us=%u latency_max_us=%u over4ms=%u renews=%u",
                              holder, s->delivered, s->lost, cover, latency_avg(&total), total.max_us, total.over4,
                              total.renews);
        if (was) { split_record("route-split", holder, &total); key_record(); cursor_record(true); }
        return 0;
    }
    if (s->flags & ~(CIUKI_INPUT_LEASE_ARM | CIUKI_INPUT_LEASE_RELATIVE | CIUKI_INPUT_LEASE_CLIP | CIUKI_INPUT_LEASE_SWAP |
                     CIUKI_INPUT_LEASE_COVER))
        return -EINVAL;
    /* Check ownership and save the slot in the same exclusion as the
     * first publication. A revoke must not slip between them. */
    uint32_t f = irq_save();
    struct process *h = proc_find(s->holder);
    /* The holder of the active lease, a live Win32 program of the desktop's
     * session; never with the trusted console or a DOS full screen. */
    if (!h || h->state != PROC_LIVE || h->personality != PROC_WIN32 || h == desktop ||
        !display_present_holder || !display_present_holder(s->holder) || (security_same && !security_same(desktop, h))) {
        irq_restore(f);
        return -EPERM;
    }
    /* q3vid (T23 a92b2aa0, Quake III): display_fullscreen_active() is also
     * true for the present lease itself whenever a native driver set its
     * mode (display.c present_provider), so every Savage lease refused the
     * route with EBUSY and the desktop carried the mouse for the whole game.
     * Only a DOS full screen (a VM owns the screen and the mouse) refuses. */
    if (input_secure_trusted() || (display_dos_fullscreen_active && display_dos_fullscreen_active())) {
        irq_restore(f);
        return -EBUSY;
    }
    /* Arm now converts the position immediately. The desktop intersects
     * the clip with the screen, and screen - origin must fit in int32_t. */
    if (s->width <= 0 || s->height <= 0 || s->x < 0 || s->y < 0 || s->x >= s->width || s->y >= s->height ||
        s->origin_x < s->width - 1 - INT32_MAX || s->origin_y < s->height - 1 - INT32_MAX ||
        !s->speed || s->speed > 64 || !s->scale || s->scale > 8 ||
        ((s->flags & CIUKI_INPUT_LEASE_CLIP) && (s->clip_w <= 0 || s->clip_h <= 0 || s->clip_x < 0 || s->clip_y < 0 ||
          s->clip_w > s->width - s->clip_x || s->clip_h > s->height - s->clip_y)) ||
        ((s->flags & CIUKI_INPUT_LEASE_COVER) && !s->window)) {   /* fx-scperf: a COVER route names its window */
        irq_restore(f);
        return -EINVAL;
    }
    bool renew = lease.armed && lease.holder == s->holder;
    bool resized = renew && !lease.absolute &&
        (lease.pos.width != s->width || lease.pos.height != s->height);
    if (!renew && input_buttons_pending()) {
        /* A button transition is still unread in the desktop's queue: it
         * will reach the program on the desktop's channel, so a transition
         * routed from now on could overtake it. The desktop asks again. */
        irq_restore(f);
        return -EAGAIN;
    }
    if (!renew) {
        if (lease.armed) cursor_publish_locked(false, 0, 0);
        lease.head = lease.count = lease.asked = 0; lease.arms++;
        pollers_reset();   /* fx-sclat: another holder's threads */
        input_key_snapshot(&key_base);   /* fx-gamekeys */
        key_record_due = false;
        /* The desktop's state is the starting point; while armed the kernel's
         * position, remainders and buttons are authoritative. */
        lease.pos = (struct ptrack){ .armed = true };
        lease.pos.x = s->x; lease.pos.y = s->y; lease.pos.rx = s->rx; lease.pos.ry = s->ry;
        lease.buttons = lease.read_buttons = s->buttons & 7u;
        lat_window = lat_total = (struct lease_latency){ .start = g_ticks };   /* fx-scperf */
        cur_window = cur_total = (struct lease_cursor_stats){ .start = g_ticks };   /* fx-wormsmouse */
        lease.warped = false;
        lease.absolute = false;   /* fx-hlmenu4 round 4 */
    }
    /* fx-scperf: COVER (the target covers the leased screen) or a captured
     * route; a change of kind is a renewal like any other. */
    bool cover = (s->flags & CIUKI_INPUT_LEASE_COVER) != 0;
    if (renew && cover != lease.cover) lat_total.renews++;
    if (!renew || cover != lease.cover) wake_locked();
    lease.cover = cover; lease.window = s->window;
    lease.holder = s->holder;
    lease.holder_slot = h->slot;
    lease.relative = (s->flags & CIUKI_INPUT_LEASE_RELATIVE) != 0;
    lease.swap = (s->flags & CIUKI_INPUT_LEASE_SWAP) != 0;
    lease.pos.threshold1=s->size==sizeof(*s) ? s->threshold1 : 0;
    lease.pos.threshold2=s->size==sizeof(*s) ? s->threshold2 : 0;
    lease.pos.acceleration=s->size==sizeof(*s) ? s->acceleration : 0;
    lease.pos.num = s->speed; lease.pos.width = s->width; lease.pos.height = s->height;
    lease.pos.clip = (s->flags & CIUKI_INPUT_LEASE_CLIP) != 0;
    lease.pos.clip_x = s->clip_x; lease.pos.clip_y = s->clip_y; lease.pos.clip_w = s->clip_w; lease.pos.clip_h = s->clip_h;
    lease.origin_x = s->origin_x; lease.origin_y = s->origin_y; lease.scale = s->scale;
    lease.armed = true;
    if (resized || (lease.pos.clip && !lease.absolute)) {
        /* A mode replacement or ClipCursor can confine the position
         * before the next physical move (fx-hlmenu5, fx-cursorshm).
         * Tablets remain on the desktop's absolute-position path. */
        int32_t x = lease.pos.x, y = lease.pos.y;
        ptrack_apply(&lease.pos, 0, 0);
        if (x != lease.pos.x || y != lease.pos.y) {
            bool empty = !lease.count;
            push(CIUKI_INPUT_MOTION, 0, client(lease.pos.x, lease.origin_x),
                 client(lease.pos.y, lease.origin_y), g_ticks);
            if (pointer_track_route) pointer_track_route(lease.pos.x, lease.pos.y);
            if (empty) wake_locked();
        }
    }
    cursor_publish_locked(true, client(lease.pos.x, lease.origin_x), client(lease.pos.y, lease.origin_y));
    state_out(s);
    irq_restore(f);
    if (!renew && klog) klog("[input] lease route=armed holder=%u relative=%u clip=%u speed=%u arms=%u cover=%u window=%u",
                             s->holder, lease.relative, lease.pos.clip, s->speed, lease.arms, lease.cover, lease.window);
    return 0;
}
bool lease_input_pending(const struct process *p)
{
    return p && lease.armed && lease.holder == p->pid && lease.count;
}
bool lease_input_cover(const struct process *p)
{
    return p && lease.armed && lease.cover && lease.holder == p->pid;
}
/* fx-sclat: a message call of the holder's thread `tid` ended (END: an
 * empty PeekMessage's yield, a SELECT that returned a message), began a
 * message wait (WAIT, also the end of the GetMessage pass before it) or
 * returned from it (WOKEN: the thread's next call starts now). Task
 * context; the yield path runs it at every empty PeekMessage, so the cost
 * is a pid check, then four slots. */
void lease_input_message_call(const struct process *p, uint32_t tid, unsigned kind)
{
    if (!p || !tid || !lease.armed || lease.holder != p->pid || kind > LEASE_CALL_WOKEN) return;
    uint64_t now = stamp_now();
    uint32_t f = irq_save();
    if (lease.armed && lease.holder == p->pid) {
        /* The thread's slot; else a free one; else the least recently
         * used one that is not waiting (all waiting: the first). */
        struct lease_poller *q = 0, *spare = 0;
        for (unsigned i = 0; i < LEASE_POLLERS && !q; i++) {
            struct lease_poller *e = &pollers[i];
            if (e->tid == tid) q = e;
            else if (!e->tid) { if (!spare || spare->tid) spare = e; }
            else if (!e->waiting && (!spare || (spare->tid && e->end < spare->end))) spare = e;
        }
        if (!q) { q = spare ? spare : &pollers[0]; *q = (struct lease_poller){ .tid = tid }; }
        if (kind == LEASE_CALL_WOKEN) q->waiting = false;
        else if (kind == LEASE_CALL_WAIT) {
            /* Waiting for messages: every pending record is asked for. */
            q->waiting = true; mark_asked(UINT64_MAX, now);
        } else if (q->end)
            mark_asked(q->end, now);   /* began after the previous call ended: passed all before it */
        q->end = now;
    }
    irq_restore(f);
}
/* fx-scperf: one "[input] lease latency" record per 2 s of reads (the
 * reader's syscall, no interrupt state held). */
static void latency_record(void)
{
    uint32_t f = irq_save();
    bool due = lat_window.records && g_ticks - lat_window.start >= LEASE_LATENCY_WINDOW_MS;
    struct lease_latency w = lat_window; uint32_t holder = lease.holder; bool cover = lease.cover;
    uint32_t lost = lease.lost;
    if (due) lat_window = (struct lease_latency){ .start = g_ticks };
    irq_restore(f);
    if (!due || !klog) return;
    klog("[input] lease latency holder=%u cover=%u window_ms=%llu records=%u reads=%u avg_us=%u max_us=%u "
         "over1ms=%u over4ms=%u over16ms=%u lost=%u", holder, cover, (unsigned long long)(g_ticks - w.start),
         w.records, w.reads, latency_avg(&w), w.max_us, w.over1, w.over4, w.over16, lost);
    split_record("split", holder, &w);
}
/* fx-wormsmouse: "[input] lease cursor" once per 2 s of the holder's reads
 * and cursor calls, or the route's totals (final) at its disarm. */
static void cursor_record(bool final)
{
    uint32_t f = irq_save();
    struct lease_cursor_stats w = final ? cur_total : cur_window;
    bool due = final ? (w.warps || w.gets || w.refused) :
               (w.warps || w.gets || w.refused || w.motions) && g_ticks - w.start >= LEASE_LATENCY_WINDOW_MS;
    uint32_t holder = lease.holder, speed = lease.pos.num;
    if (due && !final) cur_window = (struct lease_cursor_stats){ .start = g_ticks };
    irq_restore(f);
    if (!due || !klog) return;
    klog("[input] lease cursor holder=%u %s=%llu warps=%u races=%u superseded=%u appended=%u refused=%u gets=%u "
         "get_max_dx=%u get_max_dy=%u records=%u msg_max_dx=%u msg_max_dy=%u speed=%u motions=%u "
         "accel=x0:%u,lt1:%u,x1:%u,gt1:%u,x2:%u,x4:%u", holder, final ? "total_ms" : "window_ms",
         (unsigned long long)(g_ticks - w.start), w.warps, w.races, w.superseded, w.appended, w.refused, w.gets,
         w.get_dx, w.get_dy, w.records, w.msg_dx, w.msg_dy, speed, w.motions,
         w.accel[0], w.accel[1], w.accel[2], w.accel[3], w.accel[4], w.accel[5]);
}
static int read_records(struct process *p, uint32_t events, uint32_t capacity, bool cover_only);
int lease_input_read(struct process *p, uint32_t events, uint32_t capacity)
{ return read_records(p, events, capacity, false); }
/* fx-scperf: CIUKI_INPUT_LEASE_COVER_FD, USER's read without a capture: only
 * while the route is a COVER route, so a captured route's records are never
 * taken by a reader that would have to drop them (their unread buttons go
 * back to the desktop at its disarm). */
int lease_input_read_cover(struct process *p, uint32_t events, uint32_t capacity)
{ return read_records(p, events, capacity, true); }
static int read_records(struct process *p, uint32_t events, uint32_t capacity, bool cover_only)
{
    if (!capacity || capacity > CIUKI_INPUT_READ_MAX) return -EINVAL;
    if (!lease.armed || lease.holder != p->pid || (cover_only && !lease.cover)) return -ENODEV;
    struct ua_pin pin;
    int err = ua_pin(p->memory, &pin, events, capacity * sizeof(struct ciuki_input_event), true);
    if (err) return err;
    unsigned count = 0;
    while (count < capacity) {
        struct ciuki_input_event e;
        uint32_t f = irq_save();
        bool have = lease.armed && lease.holder == p->pid && lease.count && (!cover_only || lease.cover);
        uint32_t was_read = lease.read_buttons;
        uint64_t queued = 0, asked = 0;
        bool position = false;   /* fx-wormsmouse: a position record after a warp */
        int32_t warp_x = 0, warp_y = 0;
        if (have) {
            queued = lease_buffers->queued_at[lease.head];
            if (lease.asked) { asked = lease_buffers->asked_at[lease.head]; lease.asked--; }   /* fx-sclat */
            e = lease_buffers->ring[lease.head]; lease.head = (lease.head + 1) % LEASE_RING; lease.count--; lease.delivered++;
            if (e.type == CIUKI_INPUT_BUTTON && e.code >= 1 && e.code <= 3) {
                uint32_t mask = 1u << (e.code - 1);
                if (e.value) lease.read_buttons |= mask; else lease.read_buttons &= ~mask;
            }
            /* fx-wormsmouse: how far from the last SetCursorPos the position
             * the program reads is (a recentring game's delta), against the
             * warp in force when the record left the ring. Counted below,
             * once the copy succeeded (round 3, review finding 4). */
            if (e.type == CIUKI_INPUT_MOTION && !e.code && lease.warped) {
                position = true; warp_x = lease.warp_x; warp_y = lease.warp_y;
            }
        }
        irq_restore(f);
        if (!have) break;
        err = copy_to_user(events + count * sizeof(e), &e, sizeof(e));
        if (err) {
            /* The record did not reach the program: it stays the next one. */
            f = irq_save();
            lease.read_buttons = was_read; lease.delivered--;
            if (lease.armed && lease.holder == p->pid && lease.count < LEASE_RING) {
                /* fx-sclat: the oldest record again, so asked stays a
                 * prefix: a call that passed the newer records during the
                 * copy passed this older one too (their stamp). */
                if (!asked && lease.asked) asked = lease_buffers->asked_at[lease.head];
                lease.head = (lease.head + LEASE_RING - 1) % LEASE_RING; lease_buffers->ring[lease.head] = e; lease.count++;
                lease_buffers->queued_at[lease.head] = queued;
                if (asked) { lease_buffers->asked_at[lease.head] = asked; lease.asked++; }
            } else lease.lost++;
            irq_restore(f);
            break;
        }
        /* fx-scperf: the record reached the program; its queue-to-read time.
         * fx-sclat: ours is the part after the program first asked for it. */
        uint64_t now = stamp_now();
        uint32_t us = stamp_us(queued, now), ours = asked ? stamp_us(asked, now) : 0;
        f = irq_save();
        latency_add(&lat_window, us, ours); latency_add(&lat_total, us, ours);
        /* fx-wormsmouse round 3: a position the program received; a failed
         * copy (the record pushed back, read again or superseded by a warp)
         * counted nothing. */
        if (position) {
            cur_window.records++; cur_total.records++;
            cursor_max(&cur_window.msg_dx, distance(e.value, warp_x));
            cursor_max(&cur_window.msg_dy, distance(e.value2, warp_y));
            cursor_max(&cur_total.msg_dx, distance(e.value, warp_x));
            cursor_max(&cur_total.msg_dy, distance(e.value2, warp_y));
        }
        irq_restore(f);
        count++;
    }
    ua_unpin(p->memory, &pin);
    if (count) {
        uint32_t f = irq_save(); lat_window.reads++; lat_total.reads++; irq_restore(f);
        task_input_delivered(g_current);
        latency_record();
        cursor_record(false);
    }
    return count ? (int)count : err ? err : -EAGAIN;
}
/* fx-wormsmouse: a warp to the route's client position (cx, cy). Called
 * with interrupts off, armed. The position is clamped as motion is
 * (ptrack_apply: screen, then the route clip); the remainders stay, as the
 * desktop's DESK_V3_WARP keeps them. */
static void warp_locked(int32_t cx, int32_t cy)
{
    int64_t scale = lease.scale ? lease.scale : 1u;
    struct ptrack *t = &lease.pos;
    t->x = ptrack_clamp((int64_t)lease.origin_x + (int64_t)cx * scale, 0, t->width - 1);
    t->y = ptrack_clamp((int64_t)lease.origin_y + (int64_t)cy * scale, 0, t->height - 1);
    if (t->clip) {
        t->x = ptrack_clamp(t->x, t->clip_x, t->clip_x + t->clip_w - 1);
        t->y = ptrack_clamp(t->y, t->clip_y, t->clip_y + t->clip_h - 1);
    }
    int32_t x = client(t->x, lease.origin_x), y = client(t->y, lease.origin_y);
    /* Wine merge_mousemove: the newest unread WM_MOUSEMOVE, past the raw
     * WM_INPUT records after it, takes the new position and time and moves
     * to the tail; without one, set_cursor_pos queues a new one. Here the
     * unread position records after the ring's last button or wheel record
     * are superseded: they leave the ring (the raw DirectInput records
     * between them stay, in order, with their stamps) and one position
     * record at the new position is queued now. fx-sclat round 2: so a
     * superseded record is never read, nor counted as read late with its
     * old queueing stamp, and queued_at stays in queueing order and the
     * asked records a prefix (push asks for the new one when a thread of
     * the holder waits for messages). */
    unsigned seg = lease.count, keep, merged = 0, hardware = 0, asked_gone = 0;
    while (seg && lease_buffers->ring[(lease.head + seg - 1) % LEASE_RING].type == CIUKI_INPUT_MOTION) seg--;
    keep = seg;
    for (unsigned k = seg; k < lease.count; k++) {
        unsigned i = (lease.head + k) % LEASE_RING;
        const struct ciuki_input_event *e = &lease_buffers->ring[i];
        if (!e->code) {
            merged++;
            if (k < lease.asked) asked_gone++;
            /* A race: a hardware motion queued since the previous warp (the
             * record that warp queued is no race). */
            if (!lease.warped || ptrack_after(e->sequence, lease.warp_sequence)) hardware++;
            continue;
        }
        if (keep != k) {
            unsigned j = (lease.head + keep) % LEASE_RING;
            lease_buffers->ring[j] = *e; lease_buffers->queued_at[j] = lease_buffers->queued_at[i]; lease_buffers->asked_at[j] = lease_buffers->asked_at[i];
        }
        keep++;
    }
    bool was_empty = !lease.count;
    lease.count = keep; lease.asked -= asked_gone;
    push(CIUKI_INPUT_MOTION, 0, x, y, g_ticks);
    if (!merged) { cur_window.appended++; cur_total.appended++; }
    if (was_empty) wake_locked();
    lease.warp_sequence = lease.sequence;
    if (hardware) {
        cur_window.races++; cur_total.races++;
        cur_window.superseded += hardware; cur_total.superseded += hardware;
    }
    cur_window.warps++; cur_total.warps++;
    lease.warped = true; lease.warp_x = x; lease.warp_y = y;
    cursor_publish_locked(true, x, y);
    /* fx-gamecursor: a shown lease pointer follows the routed position. */
    if (pointer_track_route) pointer_track_route(t->x, t->y);
}
int lease_input_cursor(struct process *p, uint32_t address, uint32_t bytes)
{
    struct ciuki_input_lease_cursor c;
    if (!p || bytes != sizeof(c)) return -EINVAL;
    struct ua_pin pin;
    int err = ua_pin(p->memory, &pin, address, bytes, true);
    if (err) return err;
    err = copy_from_user(&c, address, bytes);
    if (!err && (c.size != sizeof(c) || (c.flags & ~CIUKI_INPUT_LEASE_CURSOR_WARP))) err = -EINVAL;
    if (!err) {
        uint32_t f = irq_save();
        if (!lease.armed || lease.holder != p->pid) err = -ENODEV;
        else {
            if (!(c.flags & CIUKI_INPUT_LEASE_CURSOR_WARP)) {
                int32_t x = client(lease.pos.x, lease.origin_x), y = client(lease.pos.y, lease.origin_y);
                cur_window.gets++; cur_total.gets++;
                if (lease.warped) {
                    cursor_max(&cur_window.get_dx, distance(x, lease.warp_x));
                    cursor_max(&cur_window.get_dy, distance(y, lease.warp_y));
                    cursor_max(&cur_total.get_dx, distance(x, lease.warp_x));
                    cursor_max(&cur_total.get_dy, distance(y, lease.warp_y));
                }
            } else if (c.window != lease.window) {
                err = -EAGAIN;   /* the program converted with another window's origin */
                cur_window.refused++; cur_total.refused++;
            } else warp_locked(c.x, c.y);
            c.x = client(lease.pos.x, lease.origin_x); c.y = client(lease.pos.y, lease.origin_y);
            c.window = lease.window; c.sequence = lease.sequence;
        }
        irq_restore(f);
        if (!err || err == -EAGAIN) {
            int copied = copy_to_user(address, &c, bytes);
            if (copied) err = copied;
        }
    }
    ua_unpin(p->memory, &pin);
    if (err != -ENODEV && err != -EINVAL) cursor_record(false);
    return err;
}
