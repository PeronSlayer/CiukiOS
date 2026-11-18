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
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/abi.h>
#include <ciuki/process.h>
#include <ciuki/task.h>
#include <ciuki/uaddr.h>
#include <ciuki/lease_input.h>
#include <ciuki/input.h>
#include <ciuki/work.h>
#include "../drivers/pointer_track_core.h"
#pragma weak klog
extern bool display_present_holder(uint32_t pid) __attribute__((weak));
bool input_secure_trusted(void); /* drivers/i8042.c */
extern bool display_fullscreen_active(void) __attribute__((weak));
extern void w32_changed_wake(void) __attribute__((weak));
extern bool security_same(const struct process *, const struct process *) __attribute__((weak));

/* 1024 records: about 2.5 s of a 100 Hz PS/2 mouse (four records a packet)
 * while the game loads or stalls; the oldest are dropped and counted. */
#define LEASE_RING 1024u
static struct {
    bool armed, relative, swap, wake_queued;
    uint32_t holder, buttons, sequence, delivered, lost, arms;
    int32_t origin_x, origin_y;
    uint32_t scale;
    struct ptrack pos;
    struct ciuki_input_event ring[LEASE_RING];
    unsigned head, count;
} lease;

static void wake_work(void *arg)
{
    (void)arg;
    uint32_t f = irq_save(); lease.wake_queued = false; irq_restore(f);
    if (w32_changed_wake) w32_changed_wake();
}
static void push(uint32_t type, int32_t code, int32_t value, int32_t value2, uint64_t tick)
{
    if (lease.count == LEASE_RING) { lease.head = (lease.head + 1) % LEASE_RING; lease.count--; lease.lost++; }
    lease.ring[(lease.head + lease.count) % LEASE_RING] = (struct ciuki_input_event){
        .sequence = ++lease.sequence, .source = CIUKI_INPUT_SOURCE_LEASE, .type = type,
        .monotonic_ns = tick * UINT64_C(1000000), .code = code, .value = value, .value2 = value2 };
    lease.count++;
}
static int32_t client(int32_t screen, int32_t origin)
{ return (screen - origin) / (int32_t)(lease.scale ? lease.scale : 1u); }

bool lease_input_divert(uint16_t type, uint16_t code, int32_t value, uint64_t tick)
{
    if (!lease.armed) return false;
    bool was_empty = !lease.count;
    if (type == INPUT_REL && (code == INPUT_X || code == INPUT_Y)) {
        /* apps/desktop/input.c CIUKI_INPUT_MOTION: RELATIVE_EVENT with the raw
         * delta first, then the scaled, clamped position to the captor. */
        if (lease.relative)
            push(CIUKI_INPUT_MOTION, 1, code == INPUT_X ? value : 0, code == INPUT_Y ? value : 0, tick);
        ptrack_apply(&lease.pos, code == INPUT_Y, value);
        push(CIUKI_INPUT_MOTION, 0, client(lease.pos.x, lease.origin_x), client(lease.pos.y, lease.origin_y), tick);
    } else if (type == INPUT_REL && (code == INPUT_WHEEL || code == INPUT_HWHEEL)) {
        push(code == INPUT_WHEEL ? CIUKI_INPUT_WHEEL : CIUKI_INPUT_HWHEEL, 0, value, 0, tick);
    } else if (type == INPUT_BTN && code <= INPUT_MIDDLE) {
        int32_t button = (int32_t)code + 1;
        if (lease.swap && button != 3) button = button == 1 ? 2 : 1;
        uint32_t mask = 1u << (button - 1);
        if (value) lease.buttons |= mask; else lease.buttons &= ~mask;
        push(CIUKI_INPUT_BUTTON, button, value ? 1 : 0, 0, tick);
    } else return false;   /* keys, text, extra buttons, absolute tablets: the desktop */
    if (was_empty && !lease.wake_queued && kwork_queue(wake_work, 0)) lease.wake_queued = true;
    return true;
}

static void state_out(struct ciuki_input_lease *s)
{
    s->flags = (lease.armed ? CIUKI_INPUT_LEASE_ARM : 0) | (lease.relative ? CIUKI_INPUT_LEASE_RELATIVE : 0) |
        (lease.pos.clip ? CIUKI_INPUT_LEASE_CLIP : 0) | (lease.swap ? CIUKI_INPUT_LEASE_SWAP : 0);
    s->holder = lease.holder; s->buttons = lease.buttons;
    s->x = lease.pos.x; s->y = lease.pos.y; s->rx = lease.pos.rx; s->ry = lease.pos.ry;
    s->delivered = lease.delivered; s->lost = lease.lost;
}
static void disarm_locked(void)
{
    lease.armed = false;
    lease.head = lease.count = 0;   /* a revoked route delivers nothing more */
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
    if (!desktop || s->size != sizeof(*s)) return -EINVAL;
    uint32_t g = irq_save();
    const char *reason = kernel_reason; kernel_reason = 0;
    irq_restore(g);
    if (reason && klog) klog("[input] lease route=disarmed holder=%u reason=%s delivered=%u lost=%u",
                             lease.holder, reason, lease.delivered, lease.lost);
    if (!(s->flags & CIUKI_INPUT_LEASE_ARM)) {
        uint32_t f = irq_save();
        bool was = lease.armed; uint32_t holder = lease.holder;
        disarm_locked(); state_out(s);
        irq_restore(f);
        if (was && klog) klog("[input] lease route=disarmed holder=%u reason=desktop delivered=%u lost=%u",
                              holder, s->delivered, s->lost);
        return 0;
    }
    if (s->flags & ~(CIUKI_INPUT_LEASE_ARM | CIUKI_INPUT_LEASE_RELATIVE | CIUKI_INPUT_LEASE_CLIP | CIUKI_INPUT_LEASE_SWAP))
        return -EINVAL;
    struct process *h = proc_find(s->holder);
    /* The holder of the active lease, a live Win32 program of the desktop's
     * session; never with the trusted console or a DOS full screen. */
    if (!h || h->state != PROC_LIVE || h->personality != PROC_WIN32 || h == desktop) return -EPERM;
    if (!display_present_holder || !display_present_holder(s->holder)) return -EPERM;
    if (security_same && !security_same(desktop, h)) return -EPERM;
    if (input_secure_trusted() || (display_fullscreen_active && display_fullscreen_active()))
        return -EBUSY;
    if (s->width <= 0 || s->height <= 0 || s->x < 0 || s->y < 0 || s->x >= s->width || s->y >= s->height ||
        !s->speed || s->speed > 64 || !s->scale || s->scale > 8 ||
        ((s->flags & CIUKI_INPUT_LEASE_CLIP) && (s->clip_w <= 0 || s->clip_h <= 0)))
        return -EINVAL;
    uint32_t f = irq_save();
    bool renew = lease.armed && lease.holder == s->holder;
    if (!renew) {
        lease.head = lease.count = 0; lease.arms++;
        /* The desktop's state is the starting point; while armed the kernel's
         * position, remainders and buttons are authoritative. */
        lease.pos = (struct ptrack){ .armed = true };
        lease.pos.x = s->x; lease.pos.y = s->y; lease.pos.rx = s->rx; lease.pos.ry = s->ry;
        lease.buttons = s->buttons & 7u;
    }
    lease.holder = s->holder;
    lease.relative = (s->flags & CIUKI_INPUT_LEASE_RELATIVE) != 0;
    lease.swap = (s->flags & CIUKI_INPUT_LEASE_SWAP) != 0;
    lease.pos.num = s->speed; lease.pos.width = s->width; lease.pos.height = s->height;
    lease.pos.clip = (s->flags & CIUKI_INPUT_LEASE_CLIP) != 0;
    lease.pos.clip_x = s->clip_x; lease.pos.clip_y = s->clip_y; lease.pos.clip_w = s->clip_w; lease.pos.clip_h = s->clip_h;
    lease.origin_x = s->origin_x; lease.origin_y = s->origin_y; lease.scale = s->scale;
    lease.armed = true;
    state_out(s);
    irq_restore(f);
    if (!renew && klog) klog("[input] lease route=armed holder=%u relative=%u clip=%u speed=%u arms=%u",
                             s->holder, lease.relative, lease.pos.clip, s->speed, lease.arms);
    return 0;
}
bool lease_input_pending(const struct process *p)
{
    return p && lease.armed && lease.holder == p->pid && lease.count;
}
int lease_input_read(struct process *p, uint32_t events, uint32_t capacity)
{
    if (!capacity || capacity > CIUKI_INPUT_READ_MAX) return -EINVAL;
    if (!lease.armed || lease.holder != p->pid) return -ENODEV;
    struct ua_pin pin;
    int err = ua_pin(p->memory, &pin, events, capacity * sizeof(struct ciuki_input_event), true);
    if (err) return err;
    unsigned count = 0;
    while (count < capacity) {
        struct ciuki_input_event e;
        uint32_t f = irq_save();
        bool have = lease.armed && lease.holder == p->pid && lease.count;
        if (have) { e = lease.ring[lease.head]; lease.head = (lease.head + 1) % LEASE_RING; lease.count--; lease.delivered++; }
        irq_restore(f);
        if (!have) break;
        err = copy_to_user(events + count * sizeof(e), &e, sizeof(e));
        if (err) break;
        count++;
    }
    ua_unpin(p->memory, &pin);
    if (count) task_input_delivered(g_current);
    return count ? (int)count : err ? err : -EAGAIN;
}
