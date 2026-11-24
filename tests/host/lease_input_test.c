/* fx-dinputdirect: mouse input of the merged native queue routed to the
 * full-screen lease holder, through the production i8042 queue (PS/2 packets,
 * USB events, secure attention) and proc/lease_input.c. The i8042 harness
 * (tests/host/i8042_test.c, adapted as host_kernel_tests.sh does) supplies
 * the controller fakes; this file adds the process/user-copy stubs.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main i8042_fixture_main
#include "fwqueue_i8042_test.c"
#undef main
#include "src/kernel/proc/lease_input.c"

/* fx-scperf round 3: every kernel record (the fixture's klog keeps the last). */
static char test_logs[16][256];
static unsigned test_log_count;
void lease_test_log(const char *line)
{
    snprintf(test_logs[test_log_count % 16], sizeof(test_logs[0]), "%s", line);
    test_log_count++;
}
static const char *test_log_find(const char *prefix)
{
    for (unsigned k = 0; k < 16 && k < test_log_count; k++) {
        const char *line = test_logs[(test_log_count - 1 - k) % 16];
        if (!strncmp(line, prefix, strlen(prefix))) return line;
    }
    return "";
}
static struct process desktop_proc, game_proc, other_proc;
static bool lease_held = true;
static unsigned delivered_tasks, w32_wakes;
void w32_changed_wake(void) { w32_wakes++; }
/* fx-gamecursor: the hardware pointer's tracker (drivers/pointer_track.c)
 * takes the route's position, in the desktop's coordinates. */
static unsigned route_moves; static int32_t route_x = -1, route_y = -1;
void pointer_track_route(int32_t x, int32_t y) { route_moves++; route_x = x; route_y = y; }
struct process *proc_find(uint32_t pid)
{
    return pid == desktop_proc.pid ? &desktop_proc : pid == game_proc.pid ? &game_proc :
           pid == other_proc.pid ? &other_proc : NULL;
}
bool display_present_holder(uint32_t pid) { return lease_held && pid == game_proc.pid; }
/* q3vid: display.c's two predicates. A Win32 lease whose mode a native
 * driver set (Savage, T23 a92b2aa0) makes display_fullscreen_active() true
 * (present_provider); only a DOS full screen owns the mouse. */
static bool native_provider_lease, dos_fullscreen;
bool display_fullscreen_active(void) { return native_provider_lease || dos_fullscreen; }
bool display_dos_fullscreen_active(void) { return dos_fullscreen; }
int ua_pin(struct uaddr *u, struct ua_pin *pin, uint32_t base, uint32_t bytes, bool write)
{ (void)u; (void)pin; (void)base; (void)bytes; (void)write; return 0; }
void ua_unpin(struct uaddr *u, struct ua_pin *pin) { (void)u; (void)pin; }
#define USER_BASE 0x10000u
static struct ciuki_input_event user_events[CIUKI_INPUT_READ_MAX];
static bool copy_fail;
/* fx-wormsmouse: the holder's cursor record (CIUKI_INPUT_LEASE_CURSOR_FD). */
#define CURSOR_BASE 0x40000u
static struct ciuki_input_lease_cursor user_cursor;
int copy_to_user(uint32_t dst, const void *src, uint32_t bytes)
{
    if (copy_fail) return -EFAULT;
    if (dst == CURSOR_BASE && bytes == sizeof(user_cursor)) { memcpy(&user_cursor, src, bytes); return 0; }
    CHECK(dst >= USER_BASE && dst + bytes <= USER_BASE + sizeof(user_events));
    memcpy((uint8_t *)user_events + (dst - USER_BASE), src, bytes);
    return 0;
}
int copy_from_user(void *dst, uint32_t src, uint32_t bytes)
{
    if (copy_fail) return -EFAULT;
    CHECK(src == CURSOR_BASE && bytes == sizeof(user_cursor));
    memcpy(dst, &user_cursor, bytes);
    return 0;
}
void task_input_delivered(struct task *t) { (void)t; delivered_tasks++; }

static unsigned native_pending(void)
{
    struct input_stats s; input_snapshot(&s); return s.pending;
}
static void drain_native(void) { struct input_event e; while (input_read(&e)) ; }
static int read_lease(struct process *p) { return lease_input_read(p, USER_BASE, CIUKI_INPUT_READ_MAX); }
static struct ciuki_input_lease arm_state(uint32_t flags)
{
    return (struct ciuki_input_lease){ .size = sizeof(struct ciuki_input_lease), .flags = CIUKI_INPUT_LEASE_ARM | flags,
        .holder = game_proc.pid, .x = 400, .y = 300, .width = 800, .height = 600, .speed = 8,
        .clip_x = 0, .clip_y = 0, .clip_w = 800, .clip_h = 600, .origin_x = 0, .origin_y = 0, .scale = 1 };
}
/* A PS/2 three-byte packet: bit 3 always set, bit 0 left, bits 4/5 signs. */
static void packet(int dx, int dy, bool left)
{
    uint8_t b0 = 8 | (left ? 1 : 0) | (dx < 0 ? 0x10 : 0) | (dy < 0 ? 0x20 : 0);
    mouse_byte(&native, b0, 1); mouse_byte(&native, (uint8_t)dx, 1); mouse_byte(&native, (uint8_t)dy, 1);
}

static void test_lease_routing(void)
{
    reset_native(); lease_input_disarm("reset");
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 28, .state = PROC_LIVE, .personality = PROC_WIN32 };
    other_proc = (struct process){ .pid = 30, .state = PROC_LIVE, .personality = PROC_WIN32 };
    struct ciuki_input_lease s = arm_state(CIUKI_INPUT_LEASE_RELATIVE);

    /* Authority: only the active lease holder, a live Win32 process. */
    s.holder = other_proc.pid; CHECK(lease_input_route(&desktop_proc, &s) == -EPERM);
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE); lease_held = false;
    CHECK(lease_input_route(&desktop_proc, &s) == -EPERM); lease_held = true;
    s.size = 4; CHECK(lease_input_route(&desktop_proc, &s) == -EINVAL);
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE); s.speed = 0; CHECK(lease_input_route(&desktop_proc, &s) == -EINVAL);
    /* Never while the trusted console owns the input. */
    input_secure_domain(true, 0);
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE); CHECK(lease_input_route(&desktop_proc, &s) == -EBUSY);
    input_secure_domain(false, 0); drain_native();
    CHECK(read_lease(&game_proc) == -ENODEV);

    /* Armed: 100 PS/2 packets reach the game, none the desktop's queue. */
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE);
    CHECK(!lease_input_route(&desktop_proc, &s) && (s.flags & CIUKI_INPUT_LEASE_ARM));
    unsigned before = native_pending();
    for (unsigned i = 0; i < 100; i++) packet(3, -2, false);
    CHECK(native_pending() == before && !before);
    CHECK(lease_input_pending(&game_proc) && !lease_input_pending(&other_proc));
    if (input_deferred == wake_work) { input_deferred = 0; wake_work(0); }
    CHECK(w32_wakes >= 1 && !lease.wake_queued);   /* the Win32 wait is woken through device work */
    int32_t raw_x = 0, raw_y = 0, last_x = 0, last_y = 0; unsigned relative = 0, absolute = 0;
    for (;;) {
        int n = read_lease(&game_proc);
        if (n == -EAGAIN) break;
        CHECK(n > 0);
        if (n <= 0) break;
        for (int k = 0; k < n; k++) {
            const struct ciuki_input_event *e = &user_events[k];
            CHECK(e->source == CIUKI_INPUT_SOURCE_LEASE && e->type == CIUKI_INPUT_MOTION);
            if (e->code == 1) { relative++; raw_x += e->value; raw_y += e->value2; }
            else { absolute++; last_x = e->value; last_y = e->value2; }
        }
    }
    CHECK(relative == 200 && absolute == 200 && delivered_tasks);
    /* PS/2 Y is up-positive; the queue's REL Y is screen-down, as the desktop
     * receives it. Raw deltas sum exactly, the position is clamped at 800x600. */
    CHECK(raw_x == 300 && raw_y == 200);
    CHECK(last_x == 700 && last_y == 500);
    /* fx-gamecursor: every routed motion moved the pointer to the route's
     * position (origin 0, scale 1: the client position). */
    CHECK(route_moves == 200 && route_x == 700 && route_y == 500);
    CHECK(read_lease(&other_proc) == -ENODEV);

    /* Buttons and the wheel; the left button swapped for a left-handed user. */
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE | CIUKI_INPUT_LEASE_SWAP);
    CHECK(!lease_input_route(&desktop_proc, &s));  /* a renewal keeps the kernel position */
    CHECK(s.x == 700 && s.y == 500);
    packet(0, 0, true); packet(0, 0, false);
    input_usb_event(INPUT_REL, INPUT_WHEEL, -2, 73, 2);
    int n = read_lease(&game_proc);
    unsigned presses = 0, releases = 0, wheels = 0;
    for (int k = 0; k < n; k++) {
        const struct ciuki_input_event *e = &user_events[k];
        if (e->type == CIUKI_INPUT_BUTTON) { CHECK(e->code == 2); if (e->value) presses++; else releases++; }
        if (e->type == CIUKI_INPUT_WHEEL) { wheels++; CHECK(e->value == -2); }
    }
    CHECK(presses == 1 && releases == 1 && wheels == 1 && !native_pending());
    /* Keys stay on the desktop's path (switch keys, layouts, accessibility). */
    input_usb_event(INPUT_KEY, INPUT_KEY_A, 1, 73, 3);
    input_usb_event(INPUT_KEY, INPUT_KEY_A, 0, 73, 3);
    struct input_event e;
    CHECK(input_read(&e) && e.type == INPUT_KEY && e.value == 1);
    drain_native();
    CHECK(read_lease(&game_proc) == -EAGAIN);

    /* Revoke: input returns to the desktop at once; the desktop reads back
     * the final position, remainders and buttons. */
    packet(1, 0, false);
    lease_input_disarm("revoke");
    CHECK(!lease_input_pending(&game_proc) && read_lease(&game_proc) == -ENODEV);
    packet(4, 0, false);
    CHECK(input_read(&e) && e.type == INPUT_REL && e.code == INPUT_X && e.value == 4);
    drain_native();
    struct ciuki_input_lease off = { .size = sizeof(off) };
    CHECK(!lease_input_route(&desktop_proc, &off) && !(off.flags & CIUKI_INPUT_LEASE_ARM));
    CHECK(off.x == 701 && off.y == 500 && !off.buttons);

    /* Secure attention: the trusted console takes the mouse back first. */
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE);
    CHECK(!lease_input_route(&desktop_proc, &s));
    input_secure_domain(true, CIUKI_SECURITY_SECURE_ATTENTION);
    packet(2, 0, false);
    CHECK(!lease_input_pending(&game_proc));
    CHECK(input_read_domain(&e, true));            /* the RESYNC/attention of the trusted domain */
    while (input_read_domain(&e, true) && !(e.type == INPUT_REL && e.value == 2)) ;
    CHECK(e.type == INPUT_REL && e.value == 2);
    input_secure_domain(false, 0); drain_native();

    /* The desktop's own disarm. */
    s = arm_state(0);
    CHECK(!lease_input_route(&desktop_proc, &s));
    packet(1, 1, false);
    n = read_lease(&game_proc);
    CHECK(n == 2);                                 /* no relative copies without DirectInput's relative pointer */
    off = (struct ciuki_input_lease){ .size = sizeof(off) };
    CHECK(!lease_input_route(&desktop_proc, &off) && !(off.flags & CIUKI_INPUT_LEASE_ARM));
    packet(1, 0, false);
    CHECK(native_pending() == 1);
    drain_native();
    printf("lease input: PASS (authority, 100 packets with 0 desktop events, raw/position records, buttons/swap/wheel, keys to the desktop, revoke, secure attention, disarm)\n");
}

/* fx-phantomclick: the route never invents or loses a button transition. */
static unsigned drain_buttons(struct process *p, unsigned *downs, unsigned *ups, unsigned *order_ok)
{
    unsigned total = 0; bool held = false;
    *downs = *ups = 0; *order_ok = 1;
    for (;;) {
        int n = read_lease(p);
        if (n <= 0) break;
        for (int k = 0; k < n; k++) {
            const struct ciuki_input_event *e = &user_events[k];
            if (e->type != CIUKI_INPUT_BUTTON) continue;
            total++;
            if (e->value) { (*downs)++; if (held) *order_ok = 0; held = true; }
            else { (*ups)++; if (!held) *order_ok = 0; held = false; }
        }
    }
    return total;
}
static void phantom_setup(uint32_t flags)
{
    reset_native(); lease_input_disarm("reset"); drain_native();
    lease_held = true; copy_fail = false;
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 28, .state = PROC_LIVE, .personality = PROC_WIN32 };
    struct ciuki_input_lease s = arm_state(flags);
    CHECK(!lease_input_route(&desktop_proc, &s));
}
static struct ciuki_input_lease desktop_disarm(void)
{
    struct ciuki_input_lease off = { .size = sizeof(off) };
    CHECK(!lease_input_route(&desktop_proc, &off) && !(off.flags & CIUKI_INPUT_LEASE_ARM));
    return off;
}
static void test_phantomclick(void)
{
    struct input_event e; unsigned downs, ups, order;

    /* 1. A press, then more motion than the ring holds, then its release: both
     * transitions reach the game; only motion is given up. */
    phantom_setup(CIUKI_INPUT_LEASE_RELATIVE);
    packet(0, 0, true);
    for (unsigned i = 0; i < 300; i++) packet(1, 1, true);
    packet(0, 0, false);
    CHECK(lease.lost > 0 && lease.count == LEASE_RING);
    CHECK(drain_buttons(&game_proc, &downs, &ups, &order) == 2 && downs == 1 && ups == 1 && order);
    CHECK(!lease.buttons && !lease.read_buttons);
    /* A click that both fell into the overflow is not lost either. */
    phantom_setup(CIUKI_INPUT_LEASE_RELATIVE);
    for (unsigned i = 0; i < 4; i++) { packet(0, 0, true); packet(0, 0, false); }
    for (unsigned i = 0; i < 300; i++) packet(1, 1, false);
    CHECK(lease.lost > 0);
    CHECK(drain_buttons(&game_proc, &downs, &ups, &order) == 8 && downs == 4 && ups == 4 && order);
    (void)desktop_disarm(); drain_native();

    /* 2. The desktop ends the route with a release the game never read: the
     * desktop's path carries it, once, in the physical numbering. */
    phantom_setup(0);
    packet(0, 0, true);
    CHECK(drain_buttons(&game_proc, &downs, &ups, &order) == 1 && downs == 1);
    packet(0, 0, false);                       /* unread */
    struct ciuki_input_lease off = desktop_disarm();
    CHECK(!off.buttons);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));
    CHECK(!lease_input_pending(&game_proc) && read_lease(&game_proc) == -ENODEV);
    packet(0, 0, false); CHECK(!input_read(&e));   /* nothing is invented afterwards */

    /* 3. Left-handed: the ring carries the swapped button, the hand-back the
     * physical one (the desktop swaps again when it reads it). */
    phantom_setup(CIUKI_INPUT_LEASE_SWAP);
    packet(0, 0, true);
    CHECK(drain_buttons(&game_proc, &downs, &ups, &order) == 1 && user_events[0].code == 2 && downs == 1);
    packet(0, 0, false);
    (void)desktop_disarm();
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));

    /* 4. A press the game never read is handed back as the press it was; the
     * physical release afterwards is the desktop's own. */
    phantom_setup(0);
    packet(0, 0, true);
    off = desktop_disarm();
    CHECK(off.buttons == 1);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && e.value == 1 && !input_read(&e));
    packet(0, 0, false);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));

    /* 5. Nothing unread, nothing handed back; a renewal keeps the state. */
    phantom_setup(0);
    packet(0, 0, true);
    CHECK(drain_buttons(&game_proc, &downs, &ups, &order) == 1);
    struct ciuki_input_lease s = arm_state(CIUKI_INPUT_LEASE_RELATIVE); s.speed = 4;
    CHECK(!lease_input_route(&desktop_proc, &s) && s.buttons == 1);
    CHECK(read_lease(&game_proc) == -EAGAIN);
    off = desktop_disarm();
    CHECK(off.buttons == 1 && !input_read(&e));
    packet(0, 0, false); drain_native();

    /* 6. Armed while the button is held: the arm is no transition; the release
     * is the first and only record. */
    reset_native(); lease_input_disarm("reset"); drain_native();
    packet(0, 0, true); drain_native();
    s = arm_state(0); s.buttons = 1;
    CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(read_lease(&game_proc) == -EAGAIN);
    packet(0, 0, false);
    CHECK(drain_buttons(&game_proc, &downs, &ups, &order) == 1 && !downs && ups == 1);
    (void)desktop_disarm(); drain_native();

    /* 7. The kernel's own disarm (revoke) hands nothing back. */
    phantom_setup(0);
    packet(0, 0, true);
    lease_input_disarm("revoke");
    off = desktop_disarm();
    CHECK(off.buttons == 1 && !input_read(&e));
    packet(0, 0, false); drain_native();

    /* 8. A record that did not reach the program stays the next one. */
    phantom_setup(0);
    packet(0, 0, true);
    unsigned lost_before = lease.lost, delivered_before = lease.delivered;
    copy_fail = true;
    CHECK(read_lease(&game_proc) == -EFAULT);
    CHECK(lease.count == 1 && lease.lost == lost_before && lease.delivered == delivered_before && !lease.read_buttons);
    copy_fail = false;
    CHECK(drain_buttons(&game_proc, &downs, &ups, &order) == 1 && downs == 1 && lease.read_buttons == 1);
    packet(0, 0, false); (void)drain_buttons(&game_proc, &downs, &ups, &order);
    (void)desktop_disarm(); drain_native();
    printf("lease input: PASS fx-phantomclick (overflow keeps transitions, unread transitions handed back once, swap, arm while held, kernel disarm, failed copy)\n");
}

/* fx-phantomclick: the arm race. A press queued in the desktop's queue just
 * before the route arms is forwarded by the desktop over its channel, its
 * release arrives after the arm and travels in the ring: two transports with
 * no common order. The kernel refuses to arm while the desktop's queue holds
 * a button transition (or a resync) it has not read, and accepts the arm once
 * the desktop has read it, so the unread press and its release are never
 * split between the transports. */
static void test_arm_race(void)
{
    struct input_event e; unsigned downs, ups, order, arms0;
    reset_native(); lease_input_disarm("reset"); drain_native();
    arms0 = lease.arms;
    lease_held = true; copy_fail = false;
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 28, .state = PROC_LIVE, .personality = PROC_WIN32 };

    /* The press is queued natively, the desktop has not read it. */
    packet(0, 0, true);
    CHECK(input_buttons_pending());
    struct ciuki_input_lease s = arm_state(0);
    CHECK(lease_input_route(&desktop_proc, &s) == -EAGAIN);
    CHECK(!lease.armed && lease.arms == arms0);
    packet(0, 0, false);                         /* the release is native too: it must not be diverted */
    CHECK(native_pending() >= 2 && !lease.count);
    /* The desktop reads both (its own path carries them, in order). */
    unsigned seen_down = 0, seen_up = 0;
    while (input_read(&e)) if (e.type == INPUT_BTN) { if (e.value) seen_down++; else seen_up++; }
    CHECK(seen_down == 1 && seen_up == 1 && !input_buttons_pending());
    s = arm_state(0);
    CHECK(!lease_input_route(&desktop_proc, &s) && lease.armed && lease.arms == arms0 + 1);

    /* A press read by the desktop before the arm, released after it: the
     * desktop's state at the arm says held, the release is the first record. */
    (void)desktop_disarm(); drain_native();
    packet(0, 0, true);
    while (input_read(&e)) ;
    s = arm_state(0); s.buttons = 1;
    CHECK(!lease_input_route(&desktop_proc, &s));
    packet(0, 0, false);
    unsigned total = drain_buttons(&game_proc, &downs, &ups, &order);
    CHECK(total == 1 && !downs && ups == 1);   /* a release first: the arm itself was no transition */

    /* A renewal while a button is pending in the native queue is not an arm
     * (the holder keeps its route): only the first arm waits. */
    packet(0, 0, false);
    struct ciuki_input_lease renew = arm_state(CIUKI_INPUT_LEASE_RELATIVE);
    CHECK(!lease_input_route(&desktop_proc, &renew));
    (void)desktop_disarm(); drain_native();

    /* A resync carries the button state: it is unread state too. */
    reset_native(); lease_input_disarm("reset");
    for (unsigned i = 0; i < 4200; i++) input_usb_event(INPUT_REL, INPUT_X, 1, 73, 20 + i);
    CHECK(input_buttons_pending());
    s = arm_state(0);
    CHECK(lease_input_route(&desktop_proc, &s) == -EAGAIN);
    drain_native();
    s = arm_state(0);
    CHECK(!lease_input_route(&desktop_proc, &s));
    (void)desktop_disarm(); drain_native();
    printf("lease input: PASS fx-phantomclick arm race (a button the desktop has not read refuses the arm, the arm follows its read)\n");
}

/* fx-phantomclick: USB and PS/2 in one queue. A USB release while the PS/2
 * pointing stick reports no change is a release and nothing else; the PS/2
 * stream's loss of sync ends the stick's own holds, not the USB mouse's. */
static void test_merge(void)
{
    struct input_event e;
    reset_native(); lease_input_disarm("reset"); drain_native();
    input_usb_event(INPUT_BTN, INPUT_LEFT, 1, 73, 10);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && e.value == 1 && !input_read(&e));
    for (unsigned i = 0; i < 50; i++) packet(i & 3, -(int)(i & 1), false);   /* the stick moves, no button */
    unsigned buttons = 0;
    while (input_read(&e)) if (e.type == INPUT_BTN) buttons++;
    CHECK(!buttons && native.queue.stats.buttons == 1);
    input_usb_event(INPUT_BTN, INPUT_LEFT, 0, 73, 11);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));
    for (unsigned i = 0; i < 8; i++) packet(1, 1, false);
    buttons = 0;
    while (input_read(&e)) if (e.type == INPUT_BTN) buttons++;
    CHECK(!buttons && !native.queue.stats.buttons);

    /* The stick presses the button the USB mouse holds (the newest transition
     * owns it), then its stream loses sync: the USB mouse's hold stays. */
    input_usb_event(INPUT_BTN, INPUT_LEFT, 1, 73, 12);
    packet(0, 0, true);
    CHECK(input_read(&e) && e.value == 1 && input_read(&e) && !e.value && input_read(&e) && e.value == 1 && !input_read(&e));
    mouse_byte(&native, 0x00, 13);             /* a header without the always-one bit */
    CHECK(!input_read(&e) && native.queue.stats.buttons == 1 && !native.queue.native_buttons);
    input_usb_event(INPUT_BTN, INPUT_LEFT, 0, 73, 14);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));
    CHECK(!native.queue.stats.buttons && !native.queue.usb_buttons[INPUT_LEFT]);
    /* Without a USB holder the loss of sync still ends the stick's own hold. */
    packet(0, 0, true);
    CHECK(input_read(&e) && e.value == 1 && !input_read(&e));
    mouse_byte(&native, 0x00, 15);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));
    printf("lease input: PASS fx-phantomclick merge (USB release with a quiet stick, sync loss under a USB hold)\n");
}

/* q3vid (trial log a92b2aa0, Quake III on the Savage): the route was refused
 * with EBUSY for the whole game ("[desktop] lease ... route=refused:-16")
 * because the native driver's present lease counted as a full screen. */
static void test_native_provider_lease(void)
{
    reset_native(); lease_input_disarm("reset");
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 22, .state = PROC_LIVE, .personality = PROC_WIN32 };
    lease_held = true; native_provider_lease = true; dos_fullscreen = false;
    struct ciuki_input_lease s = arm_state(CIUKI_INPUT_LEASE_RELATIVE | CIUKI_INPUT_LEASE_CLIP);
    s.width = s.clip_w = 512; s.height = s.clip_h = 384; s.x = 256; s.y = 192;
    CHECK(!lease_input_route(&desktop_proc, &s) && (s.flags & CIUKI_INPUT_LEASE_ARM));
    packet(4, 0, false);
    CHECK(read_lease(&game_proc) == 2 && user_events[1].value == 260);
    struct ciuki_input_lease off = { .size = sizeof(off), .width = 512, .height = 384 };
    CHECK(!lease_input_route(&desktop_proc, &off) && !(off.flags & CIUKI_INPUT_LEASE_ARM));
    /* A DOS full screen still refuses: the VM owns the mouse. */
    dos_fullscreen = true;
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE); CHECK(lease_input_route(&desktop_proc, &s) == -EBUSY);
    dos_fullscreen = false; native_provider_lease = false; drain_native();
    printf("lease input: PASS q3vid native-driver lease arms the route, DOS full screen refuses\n");
}

/* fx-gamekeys: keys keep the desktop path; the lease's end records what the
 * keyboard did during it, one line (T23 evidence): a key held across the
 * kernel revoke, its autorepeats folded for a stalled desktop, a device
 * overrun, and a desktop-ended lease with a balanced tap. */
static void test_gamekeys_lease(void)
{
    reset_native(); lease_input_disarm("reset");
    { struct ciuki_input_lease off = { .size = sizeof(off), .width = 800, .height = 600 };
      lease_input_route(&desktop_proc, &off); }
    drain_native();
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 90, .state = PROC_LIVE, .personality = PROC_WIN32 };
    lease_held = true; native_provider_lease = false; dos_fullscreen = false;
    struct ciuki_input_lease s = arm_state(CIUKI_INPUT_LEASE_RELATIVE | CIUKI_INPUT_LEASE_CLIP);
    CHECK(!lease_input_route(&desktop_proc, &s) && (s.flags & CIUKI_INPUT_LEASE_ARM));
    CHECK(strstr(last_log, "lease route=armed holder=90"));
    /* W held through the revoke; the desktop reads nothing meanwhile. */
    key_transition(&native, 0x11, true, 1);
    for (unsigned i = 0; i < 10; i++) key_transition(&native, 0x11, true, 2 + i);
    keyboard_byte(&native, 0x00, 20);   /* set-2 overrun: W forgotten, RESYNC queued */
    key_transition(&native, 0x11, true, 21);   /* still held: a fresh press */
    lease_input_disarm("revoke");
    struct ciuki_input_lease off = { .size = sizeof(off), .width = 800, .height = 600 };
    CHECK(!lease_input_route(&desktop_proc, &off) && !(off.flags & CIUKI_INPUT_LEASE_ARM));
    CHECK(strstr(last_log, "[input] lease keys holder=90 presses=2 releases=0 repeats=10 coalesced=9 held=1 "
                           "overruns=1 resyncs=1 overflow=0 forgotten=1"));
    /* The desktop reads the whole lease afterwards, in order. */
    struct input_event e; unsigned keys = 0, resyncs = 0, folded = 0;
    while (input_read(&e)) {
        if (e.type == INPUT_RESYNC) resyncs++;
        if (e.type == INPUT_KEY) { keys++; if (e.value == 2) folded = e.repeats; }
    }
    CHECK(keys == 3 && resyncs == 1 && folded == 9);
    key_transition(&native, 0x11, false, 30); drain_native();
    /* A second lease ended by the desktop, one balanced tap: no record due
     * twice, nothing held. */
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE);
    CHECK(!lease_input_route(&desktop_proc, &s));
    key_transition(&native, 0x1E, true, 40); key_transition(&native, 0x1E, false, 41);
    CHECK(!lease_input_route(&desktop_proc, &off));
    CHECK(strstr(last_log, "[input] lease keys holder=90 presses=1 releases=1 repeats=0 coalesced=0 held=0 "
                           "overruns=0 resyncs=0 overflow=0 forgotten=0"));
    last_log[0] = 0;
    CHECK(!lease_input_route(&desktop_proc, &off) && !last_log[0]);   /* idle disarm: no line */
    drain_native();
    printf("lease input: PASS fx-gamekeys per-lease key record (held across revoke, folded repeats, overrun, balanced tap)\n");
}

/* fx-scperf round 3: the COVER route (a full-screen window that covers the
 * leased screen, armed without a capture). Its records name the target
 * window; the cover-only read (USER without a capture) never takes a
 * captured route's records; a change of kind is a renewal that keeps the
 * kernel's position and buttons and wakes the queue status pages; the
 * latency record reports queue-to-read times every 2 s of reads, and the
 * disarm record the route's totals. */
static void test_cover_route(void)
{
    reset_native(); lease_input_disarm("reset"); drain_native();
    lease_held = true; copy_fail = false; g_ticks = 10000;
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 28, .state = PROC_LIVE, .personality = PROC_WIN32 };
    other_proc = (struct process){ .pid = 30, .state = PROC_LIVE, .personality = PROC_WIN32 };
    struct ciuki_input_lease s = arm_state(CIUKI_INPUT_LEASE_COVER);
    CHECK(lease_input_route(&desktop_proc, &s) == -EINVAL);          /* COVER names its window */
    CHECK(!lease.armed && !lease_input_cover(&game_proc));
    s = arm_state(CIUKI_INPUT_LEASE_COVER | 64u); s.window = 77;
    CHECK(lease_input_route(&desktop_proc, &s) == -EINVAL);          /* unknown flags */
    unsigned wakes = w32_wakes;
    s = arm_state(CIUKI_INPUT_LEASE_COVER); s.window = 77;
    CHECK(!lease_input_route(&desktop_proc, &s) && (s.flags & CIUKI_INPUT_LEASE_COVER) && s.window == 77);
    if (input_deferred == wake_work) { input_deferred = 0; wake_work(0); }
    CHECK(w32_wakes > wakes);                                         /* the status pages learn the kind */
    CHECK(lease_input_cover(&game_proc) && !lease_input_cover(&other_proc) && !lease_input_cover(&desktop_proc));
    CHECK(strstr(test_log_find("[input] lease route=armed"), " cover=1 window=77"));
    /* A move, a click: positions, buttons, every record names window 77. */
    packet(2, 0, false); packet(0, 0, true); packet(0, 0, false);
    CHECK(native_pending() == 0 && lease_input_pending(&game_proc));
    g_ticks += 5;                                                      /* read 5 ms after queueing */
    int n = lease_input_read_cover(&game_proc, USER_BASE, CIUKI_INPUT_READ_MAX);
    CHECK(n >= 3);
    unsigned downs = 0, ups = 0, moves = 0;
    for (int k = 0; k < n; k++) {
        const struct ciuki_input_event *e = &user_events[k];
        CHECK(e->generation == 77 && e->source == CIUKI_INPUT_SOURCE_LEASE);
        if (e->type == CIUKI_INPUT_MOTION) { CHECK(e->code == 0); if (e->value == 402 && e->value2 == 300) moves++; }
        if (e->type == CIUKI_INPUT_BUTTON) { CHECK(e->code == 1); if (e->value) downs++; else ups++; }
    }
    CHECK(moves == 1 && downs == 1 && ups == 1);
    CHECK(read_lease(&other_proc) == -ENODEV && lease_input_read_cover(&other_proc, USER_BASE, 4) == -ENODEV);
    CHECK(lat_total.records == (unsigned)n && lat_total.max_us == 5000 && lat_total.over4 == (unsigned)n &&
          lat_total.over16 == 0 && latency_avg(&lat_total) == 5000);
    /* The program took the capture: a captured route. Its records wait for a
     * reader with the capture; the cover-only read refuses them. */
    wakes = w32_wakes;
    s = arm_state(0); s.window = 77;
    CHECK(!lease_input_route(&desktop_proc, &s) && !(s.flags & CIUKI_INPUT_LEASE_COVER) && s.x == 402);
    if (input_deferred == wake_work) { input_deferred = 0; wake_work(0); }
    CHECK(w32_wakes > wakes && !lease_input_cover(&game_proc) && lat_total.renews == 1);
    packet(0, 0, true);
    CHECK(lease_input_read_cover(&game_proc, USER_BASE, CIUKI_INPUT_READ_MAX) == -ENODEV && lease.count == 1);
    CHECK(read_lease(&game_proc) == 1 && user_events[0].type == CIUKI_INPUT_BUTTON && user_events[0].value == 1 &&
          user_events[0].generation == 77);
    /* Capture released over a covering window: COVER again, a renewal (the
     * kernel's position and held button stay), a new target window id. */
    unsigned arms = lease.arms;
    s = arm_state(CIUKI_INPUT_LEASE_COVER); s.window = 91; s.x = 10; s.y = 10; s.buttons = 0;
    CHECK(!lease_input_route(&desktop_proc, &s) && s.x == 402 && s.y == 300 && s.buttons == 1 && lat_total.renews == 2);
    CHECK(lease.arms == arms && lease_input_cover(&game_proc));       /* no new arm */
    packet(0, 0, false);
    CHECK(lease_input_read_cover(&game_proc, USER_BASE, CIUKI_INPUT_READ_MAX) == 1 &&
          user_events[0].type == CIUKI_INPUT_BUTTON && !user_events[0].value && user_events[0].generation == 91);
    /* 2 s of reads: one latency record. */
    g_ticks += LEASE_LATENCY_WINDOW_MS;
    packet(1, 0, false);
    CHECK(lease_input_read_cover(&game_proc, USER_BASE, CIUKI_INPUT_READ_MAX) == 1);
    char want[96];
    snprintf(want, sizeof(want), " records=%u reads=4 avg_us=%u max_us=5000 over1ms=%u over4ms=%u over16ms=0 ",
             (unsigned)n + 3u, (unsigned)(5000u * (unsigned)n / ((unsigned)n + 3u)), (unsigned)n, (unsigned)n);
    const char *line = test_log_find("[input] lease latency");
    if (!strstr(line, "[input] lease latency holder=28 cover=1 window_ms=2005 ") || !strstr(line, want))
        printf("latency record: %s (want %s)\n", line, want);
    CHECK(strstr(line, "[input] lease latency holder=28 cover=1 window_ms=2005 ") && strstr(line, want));
    CHECK(lat_window.records == 0 && lat_window.start == g_ticks);
    /* The desktop's disarm: the route's totals. */
    unsigned logs = test_log_count;
    (void)desktop_disarm();
    CHECK(test_log_count > logs);
    line = test_log_find("[input] lease route=disarmed");
    snprintf(want, sizeof(want), " cover=1 latency_avg_us=%u latency_max_us=5000 over4ms=%u renews=2",
             (unsigned)(5000u * (unsigned)n / ((unsigned)n + 3u)), (unsigned)n);
    if (!strstr(line, "reason=desktop") || !strstr(line, want)) printf("disarm record: %s (want %s)\n", line, want);
    CHECK(strstr(line, "reason=desktop") && strstr(line, want));
    CHECK(!lease_input_cover(&game_proc) && lease_input_read_cover(&game_proc, USER_BASE, 4) == -ENODEV);
    /* Never while a DOS full screen owns the mouse (its own path). */
    dos_fullscreen = true;
    s = arm_state(CIUKI_INPUT_LEASE_COVER); s.window = 77;
    CHECK(lease_input_route(&desktop_proc, &s) == -EBUSY && !lease.armed);
    dos_fullscreen = false; drain_native();
    printf("lease input: PASS fx-scperf (COVER route: window stamp, cover-only read, renewals, status wake, latency and disarm records, DOS full screen refused)\n");
}


/* fx-wormsmouse: Worms Armageddon's mouse look on the routed mouse.
 * wa.exe's game window procedure (0x48b060): a WM_MOUSEMOVE at the centre is
 * ignored; any other adds lParam minus the centre to the camera and calls
 * SetCursorPos(centre). USER posts one WM_MOUSEMOVE per routed position
 * record and the Win32 queue merges consecutive ones (merge_mousemove), so a
 * batch of records read together is one message at the last position. The
 * old USER sent SetCursorPos to the desktop only (DESK_V3_WARP), which the
 * routed mouse never sees: `fixed` false is that path, true is USER's call
 * on CIUKI_INPUT_LEASE_CURSOR_FD. */
struct wa_game {
    int32_t cx, cy;
    int64_t camera_x, camera_y;
    unsigned messages, ignored, recentres;
    uint32_t max_delta;
    bool fixed;
};
static int cursor_call(uint32_t flags, int32_t x, int32_t y, uint32_t window)
{
    user_cursor = (struct ciuki_input_lease_cursor){ .size = sizeof(user_cursor), .flags = flags,
        .x = x, .y = y, .window = window };
    return lease_input_cursor(&game_proc, CURSOR_BASE, sizeof(user_cursor));
}
static void wa_mousemove(struct wa_game *g, int32_t x, int32_t y)
{
    g->messages++;
    if (x == g->cx && y == g->cy) { g->ignored++; return; }
    int32_t dx = x - g->cx, dy = y - g->cy;
    g->camera_x += dx; g->camera_y += dy;
    uint32_t d = distance(dx, 0) > distance(dy, 0) ? distance(dx, 0) : distance(dy, 0);
    if (d > g->max_delta) g->max_delta = d;
    g->recentres++;
    if (g->fixed) CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, g->cx, g->cy, lease.window));
}
/* One pump: read what the route has, merge consecutive positions, deliver.
 * between(): hardware motion that arrives while the game handles the first
 * message (after the read, before its SetCursorPos). */
static void wa_pump(struct wa_game *g, void (*between)(void))
{
    int n = read_lease(&game_proc);
    if (n <= 0) return;
    bool pending = false; int32_t px = 0, py = 0;
    for (int k = 0; k < n; k++) {
        const struct ciuki_input_event *e = &user_events[k];
        if (e->type == CIUKI_INPUT_MOTION && !e->code) { pending = true; px = e->value; py = e->value2; continue; }
        if (e->type == CIUKI_INPUT_MOTION) continue;   /* DirectInput's raw copy */
        if (pending) { wa_mousemove(g, px, py); pending = false; }
    }
    if (pending) {
        if (between) {   /* the game still handles the message: the hand moves on */
            g->messages++;
            int32_t dx = px - g->cx, dy = py - g->cy;
            if (dx || dy) {
                g->camera_x += dx; g->camera_y += dy;
                uint32_t d = distance(dx, 0) > distance(dy, 0) ? distance(dx, 0) : distance(dy, 0);
                if (d > g->max_delta) g->max_delta = d;
                between();
                g->recentres++;
                if (g->fixed) CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, g->cx, g->cy, lease.window));
            } else g->ignored++;
        } else wa_mousemove(g, px, py);
    }
}
static void wa_arm(struct wa_game *g, bool fixed, uint32_t speed)
{
    reset_native(); lease_input_disarm("reset"); drain_native();
    lease_held = true; copy_fail = false; g_ticks = 50000;
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 46, .state = PROC_LIVE, .personality = PROC_WIN32 };
    other_proc = (struct process){ .pid = 30, .state = PROC_LIVE, .personality = PROC_WIN32 };
    /* upd12t: a captured route on the 640x480 lease, speed 8, window 5. */
    struct ciuki_input_lease s = { .size = sizeof(s), .flags = CIUKI_INPUT_LEASE_ARM, .holder = game_proc.pid,
        .x = 320, .y = 240, .width = 640, .height = 480, .speed = speed, .scale = 1, .window = 5 };
    CHECK(!lease_input_route(&desktop_proc, &s) && (s.flags & CIUKI_INPUT_LEASE_ARM));
    *g = (struct wa_game){ .cx = 320, .cy = 240, .fixed = fixed };
    if (fixed) CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 320, 240, 5));   /* the game's start (0x48b2a6) */
}
static void race_packet(void) { packet(5, 0, false); }
static void test_wormsmouse(void)
{
    struct wa_game g;
    /* 1. The trial's defect, on the production route: a steady hand moving
     * right 2 counts a packet, each message handled before the next packet.
     * The route never recentres, so every message carries the whole way
     * from the centre: 2, 4, 6 ... per message, clamped at the screen edge. */
    wa_arm(&g, false, 8);
    for (unsigned i = 0; i < 40; i++) { packet(2, 0, false); wa_pump(&g, 0); }
    CHECK(g.camera_x == 2 * (40 * 41 / 2) && g.max_delta == 80 && lease.pos.x == 400);
    for (unsigned i = 0; i < 40; i++) { packet(40, 0, false); wa_pump(&g, 0); }
    CHECK(g.max_delta == 319 && lease.pos.x == 639);                  /* fast hand: the camera jumps by the edge */
    int64_t legacy_camera = g.camera_x; uint32_t legacy_max = g.max_delta;
    (void)desktop_disarm();

    /* 2. Fixed: SetCursorPos reaches the route. The same steady hand moves the
     * camera exactly as far as the mouse moved, 2 counts a message. */
    wa_arm(&g, true, 8);
    for (unsigned i = 0; i < 40; i++) { packet(2, 0, false); wa_pump(&g, 0); }
    CHECK(g.camera_x == 80 && g.camera_y == 0 && g.max_delta == 2);
    for (unsigned i = 0; i < 40; i++) { packet(40, -3, false); wa_pump(&g, 0); }
    CHECK(g.camera_x == 80 + 1600 && g.camera_y == 120 && g.max_delta == 40 && lease.pos.x == 320);
    /* Bursts: several packets before the game reads (a slow frame) are one
     * merged message with their sum, never more. */
    for (unsigned i = 0; i < 10; i++) { for (unsigned j = 0; j < 4; j++) packet(-7, 2, false); wa_pump(&g, 0); }
    CHECK(g.camera_x == 1680 - 280 && g.camera_y == 120 - 80 && g.max_delta == 40);
    /* The recentres' own position records (none merged: the ring was empty)
     * are messages at the centre, which the game ignores. */
    wa_pump(&g, 0);
    CHECK(cur_total.appended == cur_total.warps && !cur_total.races && g.ignored > 0);
    /* Every hardware motion was scaled 1:1 at speed 8 (no 2x/4x jumps). */
    CHECK(cur_total.accel[2] == cur_total.motions && cur_total.motions == 40 + 80 + 80 &&
          !cur_total.accel[3] && !cur_total.accel[4] && !cur_total.accel[5]);
    CHECK(route_x == 320 && route_y == 240);                           /* the hardware pointer follows the warp */
    (void)desktop_disarm();
    const char *total = test_log_find("[input] lease cursor");
    printf("lease input: fx-wormsmouse game total record: %s\n", total);
    CHECK(strstr(total, "[input] lease cursor holder=46 total_ms=0 warps=91 races=0 superseded=0 appended=91 refused=0 ") &&
          strstr(total, " msg_max_dx=40 msg_max_dy=8 speed=8 motions=200 accel=x0:0,lt1:0,x1:200,gt1:0,x2:0,x4:0"));
    printf("lease input: PASS fx-wormsmouse loop (legacy route: camera %lld for 1680 counts of hand motion, max %u a message; "
           "fixed: exact camera, max 40)\n", (long long)legacy_camera, legacy_max);

    /* 3. The recentre race: motion that arrives after the game read its
     * message and before its SetCursorPos was computed from the old origin.
     * Without the merge it would be delivered after the recentre with the
     * old origin: the camera would count the first motion twice. The warp
     * gives it the new position (Wine merge_mousemove): never an overcount. */
    wa_arm(&g, true, 8);
    int64_t hand = 0;
    for (unsigned i = 0; i < 20; i++) { packet(3, 0, false); hand += 3; wa_pump(&g, race_packet); hand += 5; }
    wa_pump(&g, 0);
    CHECK(cur_total.races == 20 && cur_total.superseded == 20);
    CHECK(g.camera_x == 20 * 3 && g.camera_x <= hand && g.max_delta == 3);   /* 5-count raced moves dropped, as Wine does */
    (void)desktop_disarm();
    /* The same race on the old path: the raced record carries 3 + 5 and the
     * route's drift: an overcount every time. */
    wa_arm(&g, false, 8);
    hand = 0;
    for (unsigned i = 0; i < 5; i++) { packet(3, 0, false); hand += 3; wa_pump(&g, race_packet); hand += 5; }
    wa_pump(&g, 0);
    CHECK(g.camera_x > hand);
    (void)desktop_disarm();

    /* 4. The call itself: GetCursorPos reads the current position (unread
     * motion included), SetCursorPos clamps as motion does, a button ends
     * the merge, DirectInput's raw records stay, the window must match. */
    reset_native(); lease_input_disarm("reset"); drain_native(); g_ticks = 90000;
    struct ciuki_input_lease s = { .size = sizeof(s), .flags = CIUKI_INPUT_LEASE_ARM | CIUKI_INPUT_LEASE_RELATIVE |
        CIUKI_INPUT_LEASE_CLIP, .holder = game_proc.pid, .x = 140, .y = 90, .width = 800, .height = 600, .speed = 8,
        .clip_x = 100, .clip_y = 50, .clip_w = 400, .clip_h = 300, .origin_x = 100, .origin_y = 50, .scale = 2,
        .window = 9 };
    CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(cursor_call(0, 0, 0, 0) == 0 && user_cursor.x == 20 && user_cursor.y == 20 && user_cursor.window == 9);
    packet(4, 0, false);                                               /* unread: GetCursorPos already sees it */
    CHECK(cursor_call(0, 0, 0, 0) == 0 && user_cursor.x == 22 && lease.count == 2);
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 10, 10, 8) == -EAGAIN && user_cursor.window == 9 &&
          user_cursor.x == 22 && lease.pos.x == 144);                  /* another window's origin: nothing changes */
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 10, 10, 9) == 0 && user_cursor.x == 10 && user_cursor.y == 10 &&
          lease.pos.x == 120 && lease.pos.y == 70 && lease.count == 2);
    CHECK(lease.ring[lease.head].code == 1 && lease.ring[lease.head].value == 4);   /* the raw delta stays */
    CHECK(lease.ring[(lease.head + 1) % LEASE_RING].code == 0 && lease.ring[(lease.head + 1) % LEASE_RING].value == 10);
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 900, -5, 9) == 0 &&
          lease.pos.x == 499 && lease.pos.y == 50 && user_cursor.x == 199 && user_cursor.y == 0);   /* clip */
    packet(0, 0, true);                                                /* a press: the merge stops at it */
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 50, 60, 9) == 0 && lease.count == 4);
    CHECK(lease.ring[(lease.head + 1) % LEASE_RING].value == 199);    /* before the press: history */
    CHECK(lease.ring[(lease.head + 3) % LEASE_RING].type == CIUKI_INPUT_MOTION &&
          lease.ring[(lease.head + 3) % LEASE_RING].value == 50 && lease.ring[(lease.head + 3) % LEASE_RING].value2 == 60);
    /* A second SetCursorPos before the game read the first one's record:
     * that record takes the new position; no race, no second record. */
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 60, 70, 9) == 0 && lease.count == 4 &&
          lease.ring[(lease.head + 3) % LEASE_RING].value == 60 && lease.ring[(lease.head + 3) % LEASE_RING].value2 == 70);
    user_cursor.size = 4;
    CHECK(lease_input_cursor(&game_proc, CURSOR_BASE, sizeof(user_cursor)) == -EINVAL);
    CHECK(cursor_call(4u, 0, 0, 9) == -EINVAL);
    CHECK(lease_input_cursor(&game_proc, CURSOR_BASE, 8) == -EINVAL);
    user_cursor = (struct ciuki_input_lease_cursor){ .size = sizeof(user_cursor) };
    CHECK(lease_input_cursor(&other_proc, CURSOR_BASE, sizeof(user_cursor)) == -ENODEV);
    /* 2 s of calls: one cursor record per window. */
    g_ticks += LEASE_LATENCY_WINDOW_MS;
    CHECK(cursor_call(0, 0, 0, 0) == 0);
    const char *line = test_log_find("[input] lease cursor");
    if (!strstr(line, "[input] lease cursor holder=46 window_ms=2000 warps=4 races=1 superseded=1 appended=1 refused=1 gets=3 ") ||
        !strstr(line, " speed=8 motions=1 accel=x0:0,lt1:0,x1:1,gt1:0,x2:0,x4:0")) printf("cursor record: %s\n", line);
    CHECK(strstr(line, "[input] lease cursor holder=46 window_ms=2000 warps=4 races=1 superseded=1 appended=1 refused=1 gets=3 ") &&
          strstr(line, " speed=8 motions=1 accel=x0:0,lt1:0,x1:1,gt1:0,x2:0,x4:0"));
    printf("lease input: fx-wormsmouse window record: %s\n", line);
    /* The disarm: the route's totals. */
    (void)desktop_disarm();
    line = test_log_find("[input] lease cursor");
    printf("lease input: fx-wormsmouse total record: %s\n", line);
    CHECK(strstr(line, "[input] lease cursor holder=46 total_ms=") && strstr(line, " warps=4 races=1 superseded=1 "));
    CHECK(cursor_call(0, 0, 0, 0) == -ENODEV);                         /* disarmed: USER uses its own position */

    /* 5. The ballistics histogram: a speed numerator of 16 is a linear 2x;
     * the edge clamp shows as below 1x, then as no motion at all. */
    wa_arm(&g, false, 16);
    packet(3, 0, false); packet(127, 0, false); packet(100, 0, false); packet(10, 0, false);
    CHECK(cur_total.accel[4] == 2 && cur_total.accel[1] == 1 && cur_total.accel[0] == 1 && lease.pos.x == 639);
    (void)desktop_disarm(); drain_native();
    printf("lease input: PASS fx-wormsmouse race and call (raced moves superseded, GetCursorPos current, clamp/clip/scale, "
           "merge stops at a press, raw deltas kept, window check, cursor and total records, ballistics histogram)\n");
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    test_lease_routing();
    test_cover_route();
    test_phantomclick();
    test_arm_race();
    test_merge();
    test_native_provider_lease();
    test_gamekeys_lease();
    test_wormsmouse();
    printf("lease input: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
