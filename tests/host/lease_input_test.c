#include "boot_buffers_fixture.h"
/* fx-dinputdirect: mouse input of the merged native queue routed to the
 * full-screen lease holder, through the production i8042 queue (PS/2 packets,
 * USB events, secure attention) and proc/lease_input.c. The i8042 harness
 * (tests/host/i8042_test.c, adapted as host_kernel_tests.sh does) supplies
 * the controller fakes; this file adds the process/user-copy stubs.
 * SPDX-License-Identifier: GPL-2.0-only */
/* fx-w32wake round 2: the route's Win32 wake is a latch of the production
 * device work queue (core/work.c), so this test runs that queue too: the
 * real ring, forced full, and the real worker turn. The i8042 fixture's own
 * kwork ring fakes keep serving the fixture and core/sync.c; they are renamed
 * for that include only.
 * Round 3: the PS/2 hand-off of drivers/i8042.c (input_irq -> input_work) is
 * a latch too, and here it is the production one: the fixture leaves
 * kwork_latch_raise to core/work.c, so a captured byte is decoded at a
 * worker turn of this test (work_turn), not when interrupts return. */
#define I8042_TEST_PRODUCTION_LATCH
#define kwork_init fixture_kwork_init
#define kwork_queue fixture_kwork_queue
#define kwork_yield fixture_kwork_yield
#define main i8042_fixture_main
#include "fwqueue_i8042_test.c"
#undef main
#undef kwork_init
#undef kwork_queue
#undef kwork_yield
static struct task work_task;
static struct task *work_task_create(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    CHECK(!strcmp(name, "device-work") && fn && !arg && prio == P_DEVICE);
    work_task = (struct task){ .state = T_BLOCKED };
    return &work_task;
}
#define task_create_kernel work_task_create
#include "src/kernel/core/work.c"
#undef task_create_kernel
#include "src/kernel/proc/lease_input.c"
/* fx-cursorshm (62cb1b433): test_cursor_page builds struct w32_process
 * itself, so this file names its header instead of relying on the includes
 * of the unit above (test_hlmenu5 links this file with the lease_input.c of
 * 0855ce06a, which predates that include). */
#include <ciuki/w32_objects.h>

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
/* fx-wormsmouse round 2: the line logged right after the newest one that
 * starts with prefix (the same 2 s read also logs the cursor record). */
static const char *test_log_next(const char *prefix)
{
    for (unsigned k = 1; k < 16 && k < test_log_count; k++) {
        const char *line = test_logs[(test_log_count - 1 - k) % 16];
        if (!strncmp(line, prefix, strlen(prefix))) return test_logs[(test_log_count - k) % 16];
    }
    return "";
}
static struct process desktop_proc, game_proc, other_proc;
static bool lease_held = true;
static unsigned delivered_tasks, w32_wakes;
static void (*wake_during)(void);   /* fx-w32wake round 2: runs once inside the next Win32 wake */
void w32_changed_wake(void)
{
    w32_wakes++;
    if (wake_during) { void (*fn)(void) = wake_during; wake_during = 0; fn(); }
}
/* fx-w32wake round 2: the device worker (core/work.c worker_main), one turn
 * at a time or until it has nothing left. */
static bool work_turn(void)
{
    struct task *old = g_current;
    CHECK(!kwork_init());
    g_current = &work_task; work_task.state = T_RUNNING;
    bool ran = kwork_run_one();
    g_current = old;
    return ran;
}
static unsigned work_turns(void)
{
    unsigned n = 0;
    while (work_turn()) { n++; CHECK(n < 4096); if (n >= 4096) break; }
    return n;
}
/* fx-gamecursor: the hardware pointer's tracker (drivers/pointer_track.c)
 * takes the route's position, in the desktop's coordinates. */
static unsigned route_moves; static int32_t route_x = -1, route_y = -1;
void pointer_track_route(int32_t x, int32_t y) { route_moves++; route_x = x; route_y = y; }
struct process *proc_find(uint32_t pid)
{
    return pid == desktop_proc.pid ? &desktop_proc : pid == game_proc.pid ? &game_proc :
           pid == other_proc.pid ? &other_proc : NULL;
}
struct process *proc_at_slot(unsigned slot)
{
    return slot == game_proc.slot ? &game_proc : slot == other_proc.slot ? &other_proc : NULL;
}
static bool other_holds;
bool display_present_holder(uint32_t pid) { return lease_held && pid == (other_holds ? other_proc.pid : game_proc.pid); }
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
static void (*copy_during)(void);   /* fx-sclat: runs once inside the next copy (a message call meanwhile) */
/* fx-wormsmouse: the holder's cursor record (CIUKI_INPUT_LEASE_CURSOR_FD). */
#define CURSOR_BASE 0x40000u
static struct ciuki_input_lease_cursor user_cursor;
int copy_to_user(uint32_t dst, const void *src, uint32_t bytes)
{
    if (copy_during) { void (*fn)(void) = copy_during; copy_during = 0; fn(); }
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
    mouse_byte(native_storage, b0, 1); mouse_byte(native_storage, (uint8_t)dx, 1); mouse_byte(native_storage, (uint8_t)dy, 1);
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
    CHECK(!w32_wakes && wake_latch.raised);        /* queued with interrupts off: raised, nothing ran */
    CHECK(work_turns() == 1);
    CHECK(w32_wakes == 1 && !wake_latch.raised);   /* the Win32 wait is woken through device work, once for 400 records */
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
    CHECK(!buttons && native_storage->queue.stats.buttons == 1);
    input_usb_event(INPUT_BTN, INPUT_LEFT, 0, 73, 11);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));
    for (unsigned i = 0; i < 8; i++) packet(1, 1, false);
    buttons = 0;
    while (input_read(&e)) if (e.type == INPUT_BTN) buttons++;
    CHECK(!buttons && !native_storage->queue.stats.buttons);

    /* The stick presses the button the USB mouse holds (the newest transition
     * owns it), then its stream loses sync: the USB mouse's hold stays. */
    input_usb_event(INPUT_BTN, INPUT_LEFT, 1, 73, 12);
    packet(0, 0, true);
    CHECK(input_read(&e) && e.value == 1 && input_read(&e) && !e.value && input_read(&e) && e.value == 1 && !input_read(&e));
    mouse_byte(native_storage, 0x00, 13);             /* a header without the always-one bit */
    CHECK(!input_read(&e) && native_storage->queue.stats.buttons == 1 && !native_storage->queue.native_buttons);
    input_usb_event(INPUT_BTN, INPUT_LEFT, 0, 73, 14);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));
    CHECK(!native_storage->queue.stats.buttons && !native_storage->queue.usb_buttons[INPUT_LEFT]);
    /* Without a USB holder the loss of sync still ends the stick's own hold. */
    packet(0, 0, true);
    CHECK(input_read(&e) && e.value == 1 && !input_read(&e));
    mouse_byte(native_storage, 0x00, 15);
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && !e.value && !input_read(&e));
    printf("lease input: PASS fx-phantomclick merge (USB release with a quiet stick, sync loss under a USB hold)\n");
}

/* fx-hlmenu4 round 4 (review F2): an absolute pointer (USB tablet) is not
 * routed, so the desktop and the tracker follow it while the route's
 * position stays where it was armed. From its first motion the route no
 * longer gives its position to the tracker's publications
 * (lease_input_route_position false), until the next arm; a relative mouse
 * on the route keeps the route's position (boot-151 fix). */
static void test_absolute_route(void)
{
    struct input_event e;
    reset_native(); lease_input_disarm("reset"); drain_native();
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 28, .state = PROC_LIVE, .personality = PROC_WIN32 };
    struct ciuki_input_lease s = arm_state(0);
    int32_t x = -1, y = -1;
    CHECK(!lease_input_route_position(&x, &y));
    CHECK(!lease_input_route(&desktop_proc, &s));
    /* relative motion: the route carries the pointer (the boot-151 path) */
    packet(5, 0, false);
    CHECK(lease_input_route_position(&x, &y) && x > 400 && y == 300);
    int32_t routed_x = x;
    /* the tablet moves: its event goes to the desktop, the route's position is not the pointer's */
    unsigned pending = native_pending();
    input_usb_event(INPUT_POINTER_ABS, 0, (int32_t)(16384u | 49152u << 16), 73, 30);
    CHECK(native_pending() == pending + 1);
    CHECK(input_read(&e) && e.type == INPUT_POINTER_ABS && e.value == (int32_t)(16384u | 49152u << 16));
    x = y = -1;
    CHECK(!lease_input_route_position(&x, &y) && x == -1 && y == -1);
    /* relative motion of a second device still goes to the program; the
     * publication keeps the desktop's position for the rest of this arm */
    packet(1, 0, false);
    CHECK(!lease_input_route_position(&x, &y) && x == -1);
    /* a renewal of the same holder keeps it; a new arm starts clean */
    s = arm_state(0); CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(!lease_input_route_position(&x, &y));
    lease_input_disarm("test");
    CHECK(!lease_input_route_position(&x, &y));
    s = arm_state(0); CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(lease_input_route_position(&x, &y) && x == 400 && y == 300);
    lease_input_disarm("test"); drain_native();
    while (read_lease(&game_proc) > 0) ;
    printf("lease input: PASS fx-hlmenu4 round 4 absolute pointer (a tablet's motion during the route ends the "
           "route's position for publications until the next arm; relative mice keep it; routed x was %d)\n",
           (int)routed_x);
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
    key_transition(native_storage, 0x11, true, 1);
    for (unsigned i = 0; i < 10; i++) key_transition(native_storage, 0x11, true, 2 + i);
    keyboard_byte(native_storage, 0x00, 20);   /* set-2 overrun: W's key-up queued, mouse route intact */
    CHECK(lease.armed && lease.holder == 90);
    key_transition(native_storage, 0x11, true, 21);   /* still held: a fresh press */
    lease_input_disarm("revoke");
    struct ciuki_input_lease off = { .size = sizeof(off), .width = 800, .height = 600 };
    CHECK(!lease_input_route(&desktop_proc, &off) && !(off.flags & CIUKI_INPUT_LEASE_ARM));
    CHECK(strstr(last_log, "[input] lease keys holder=90 presses=2 releases=1 repeats=10 coalesced=9 held=1 "
                           "overruns=1 resyncs=1 overflow=0 forgotten=1"));
    /* The desktop reads the whole lease afterwards, in order. */
    struct input_event e; unsigned keys = 0, resyncs = 0, folded = 0;
    while (input_read(&e)) {
        if (e.type == INPUT_RESYNC) resyncs++;
        if (e.type == INPUT_KEY) { keys++; if (e.value == 2) folded = e.repeats; }
    }
    CHECK(keys == 4 && !resyncs && folded == 9);
    key_transition(native_storage, 0x11, false, 30); drain_native();
    /* A second lease ended by the desktop, one balanced tap: no record due
     * twice, nothing held. */
    s = arm_state(CIUKI_INPUT_LEASE_RELATIVE);
    CHECK(!lease_input_route(&desktop_proc, &s));
    key_transition(native_storage, 0x1E, true, 40); key_transition(native_storage, 0x1E, false, 41);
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
    work_turns();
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
    work_turns();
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

/* fx-sclat: the latency record's split by the program's message calls,
 * on the pattern of trial upd12t (StarCraft, pid 44, COVER route): a
 * PeekMessage loop that also draws frames, then a menu transition of 1.2 s
 * without any message call while the mouse keeps moving, then the cases
 * that are ours (a pending record a message call did not take, a record
 * that arrives while the reader waits in GetMessage). Host stamps are the
 * 1 ms tick (no TSC). */
static int read_cover_all(void)
{
    int total = 0;
    for (;;) {
        int n = lease_input_read_cover(&game_proc, USER_BASE, CIUKI_INPUT_READ_MAX);
        if (n <= 0) return n == -EAGAIN ? total : n;
        total += n;
    }
}
static void call_end(uint32_t tid) { lease_input_message_call(&game_proc, tid, LEASE_CALL_END); }
static void passes_twice(void) { g_ticks++; call_end(74); g_ticks++; call_end(74); }
static bool asked_prefix_ok(void)
{
    if (lease.asked > lease.count) return false;
    for (unsigned k = 0; k < lease.count; k++) {
        unsigned i = (lease.head + k) % LEASE_RING;
        if (k < lease.asked && lease_buffers->asked_at[i] < lease_buffers->queued_at[i]) return false;
        if (k && lease_buffers->queued_at[i] < lease_buffers->queued_at[(lease.head + k - 1) % LEASE_RING]) return false;
    }
    return true;
}
static void test_sclat_split(void)
{
    reset_native(); lease_input_disarm("reset"); drain_native();
    lease_held = true; copy_fail = false; g_ticks = 50000;
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 44, .state = PROC_LIVE, .personality = PROC_WIN32 };
    other_proc = (struct process){ .pid = 30, .state = PROC_LIVE, .personality = PROC_WIN32 };
    struct ciuki_input_lease s = arm_state(CIUKI_INPUT_LEASE_COVER); s.window = 1;
    s.holder = game_proc.pid;
    CHECK(!lease_input_route(&desktop_proc, &s) && lease_input_cover(&game_proc));
    work_turns();
    const uint32_t main_tid = 74;
    /* A: in its message loop. Every 10 ms a packet (two records); the game
     * peeks every millisecond (pump, then the empty PeekMessage's yield),
     * except every fifth step, when it draws a 6 ms frame first. */
    struct lease_latency a0 = lat_total;
    call_end(main_tid);
    for (unsigned i = 0; i < 200; i++) {
        g_ticks++; packet(3, -2, false);
        unsigned first = i % 5 == 4 ? 6 : 1;
        for (unsigned t = 1; t < 10; t++) {
            g_ticks++;
            if (t < first) continue;
            CHECK(read_cover_all() >= 0);
            call_end(main_tid);
        }
    }
    CHECK(lat_total.records - a0.records == 400 && lat_total.reading - a0.reading == 400);
    CHECK(lat_total.not_reading == a0.not_reading && lat_total.ours_max_us == 0 && lat_total.ours_over4 == 0);
    CHECK(lat_total.reading_max_us == 6000 && lat_total.reading_over16 == a0.reading_over16);
    CHECK(lat_total.reading_sum_us - a0.reading_sum_us == 320u * 1000u + 80u * 6000u);
    /* B: a click starts a transition. The game takes the click, then makes
     * no message call for 1.2 s (a palette fade polling GetTickCount, the
     * next screen loading) while 120 packets arrive; its first PeekMessage
     * after it reads them all. Honest and the game's: not_reading, no ours. */
    struct lease_latency b0 = lat_total;
    g_ticks++; packet(0, 0, true); packet(0, 0, false);
    g_ticks++; CHECK(read_cover_all() == 2); call_end(main_tid);
    uint64_t t1 = g_ticks;
    for (unsigned k = 1; k <= 120; k++) { g_ticks = t1 + 10u * k; packet(1, 0, false); }
    g_ticks = t1 + 1200;
    CHECK(read_cover_all() == 120); call_end(main_tid);
    CHECK(lat_total.records - b0.records == 122);
    CHECK(lat_total.not_reading - b0.not_reading == 110 && lat_total.not_reading_max_us == 1190000);
    CHECK(lat_total.reading - b0.reading == 12 && lat_total.reading_max_us == 90000 &&
          lat_total.reading_over16 - b0.reading_over16 == 8);
    CHECK(lat_total.max_us == 1190000 && lat_total.ours_max_us == 0 && lat_total.ours_over4 == 0);
    /* The 2 s record (the window that ends with B: its 120 records and one
     * more read 1 ms after queueing) and its split line right after it. */
    g_ticks += LEASE_LATENCY_WINDOW_MS; packet(1, 0, false); g_ticks++;
    CHECK(read_cover_all() == 1); call_end(main_tid);
    const char *line = test_log_find("[input] lease latency");
    CHECK(strstr(line, "[input] lease latency holder=44 cover=1 window_ms=3201 records=121 reads=3 ") &&
          strstr(line, " max_us=1190000 ") && strstr(line, " over16ms=118 lost=0") && strlen(line) < 254);
    line = test_log_find("[input] lease split");
    const char *want_split = "[input] lease split holder=44 reading=11 reading_avg_us=41000 reading_max_us=90000 "
                             "reading_over16ms=8 not_reading=110 not_reading_max_us=1190000 ours_max_us=0 ours_over4ms=0";
    if (strcmp(line, want_split)) printf("sclat split record: %s\n", line);
    CHECK(!strcmp(line, want_split) && !strcmp(test_log_next("[input] lease latency"), want_split));
    /* C: ours. A record is pending; USER's pump of two complete calls does
     * not take it (a skipped read); the read comes 30 ms after the second
     * call ended. The program asked 2 ms after queueing: reading, ours 30 ms. */
    struct lease_latency c0 = lat_total;
    g_ticks++; uint64_t t2 = g_ticks; packet(1, 0, false);
    g_ticks = t2 + 1; call_end(main_tid);
    CHECK(lease.asked == 0);                       /* that call may have begun before the record */
    g_ticks = t2 + 2; call_end(main_tid);
    CHECK(lease.asked == 1 && lease_buffers->asked_at[lease.head] == t2 + 2);
    lease_input_message_call(&other_proc, main_tid, LEASE_CALL_END);   /* another process: ignored */
    g_ticks = t2 + 32; CHECK(read_cover_all() == 1 && lease.asked == 0);
    CHECK(lat_total.reading - c0.reading == 1 && lat_total.ours_max_us == 30000 && lat_total.ours_over4 == 1);
    /* D: GetMessage. The reader blocks in a message wait; a record queued
     * meanwhile is asked for at once: the 5 ms to the read are ours. */
    g_ticks += 50; lease_input_message_call(&game_proc, main_tid, LEASE_CALL_WAIT);
    uint64_t t3 = g_ticks + 5; g_ticks = t3; packet(1, 0, false);
    CHECK(lease.asked == 1 && lease_buffers->asked_at[lease.head] == t3);
    g_ticks = t3 + 4; lease_input_message_call(&game_proc, main_tid, LEASE_CALL_WOKEN);
    g_ticks = t3 + 5; CHECK(read_cover_all() == 1);
    CHECK(lat_total.ours_over4 == 2 && lat_total.ours_max_us == 30000);
    /* A record after the wait returned waits for the next call again. */
    g_ticks++; packet(1, 0, false); CHECK(lease.asked == 0);
    g_ticks++; CHECK(read_cover_all() == 1);
    /* E: a full ring keeps the asked prefix. 1,100 motion records, the
     * first 600 passed by a call; make_room drops the oldest motion. */
    call_end(main_tid);
    uint64_t t4 = g_ticks + 1;
    for (unsigned k = 0; k < 600; k++) { g_ticks = t4 + k; packet(1, 0, false); }
    g_ticks++; call_end(main_tid);                 /* began after the previous end: nothing yet */
    g_ticks++; call_end(main_tid);                 /* passed all 600 */
    CHECK(lease.asked == 600 && lease.count == 600 && asked_prefix_ok());
    for (unsigned k = 0; k < 500; k++) { g_ticks++; packet(1, 0, false); }
    CHECK(lease.count == LEASE_RING && lease.asked == 600 - (1100 - LEASE_RING) && asked_prefix_ok());
    /* F: a failed copy puts the oldest record back, still asked. The read
     * 501 ms after the call that passed them: the 524 asked records have
     * 501 ms of ours, a program part of 601-k ms (k = 76..599, the queueing
     * tick from t4; not reading up to k = 501); the 500 later ones were
     * never passed (program part 501-j ms, not reading up to j = 401). */
    copy_fail = true;
    CHECK(lease_input_read_cover(&game_proc, USER_BASE, 1) == -EFAULT && lease.count == LEASE_RING &&
          lease.asked == 600 - (1100 - LEASE_RING) && asked_prefix_ok());
    copy_fail = false;
    struct lease_latency f0 = lat_total;
    g_ticks++; CHECK(g_ticks == t4 + 1102);
    CHECK(read_cover_all() == (int)LEASE_RING && lease.asked == 0 && lease.count == 0);
    CHECK(lat_total.reading_max_us == 600000);   /* k = 502: 600 ms, 501 of them ours */
    CHECK(lat_total.records - f0.records == LEASE_RING && lat_total.ours_max_us == 501000 &&
          lat_total.ours_over4 - f0.ours_over4 == 524 && lat_total.not_reading - f0.not_reading == 426 + 401);
    /* An unasked record goes back asked when a call passed the newer one
     * during the copy (that call passed the older one too). */
    g_ticks++; packet(1, 0, false); g_ticks++; packet(1, 0, false);
    CHECK(lease.asked == 0 && lease.count == 2);
    copy_during = passes_twice; copy_fail = true;
    CHECK(lease_input_read_cover(&game_proc, USER_BASE, 1) == -EFAULT);
    copy_fail = false;
    CHECK(lease.count == 2 && lease.asked == 2 && asked_prefix_ok());
    g_ticks++; CHECK(read_cover_all() == 2);
    /* G: thread slots: a waiting thread keeps its slot; the least recently
     * used of the others is replaced; a new thread passes nothing at once. */
    lease_input_message_call(&game_proc, 81, LEASE_CALL_WAIT);
    for (uint32_t tid = 82; tid <= 86; tid++) { g_ticks++; call_end(tid); }
    bool waiter = false, oldest = false;
    for (unsigned i = 0; i < LEASE_POLLERS; i++) {
        if (pollers[i].tid == 81 && pollers[i].waiting) waiter = true;
        if (pollers[i].tid == 82 || pollers[i].tid == main_tid) oldest = true;
    }
    CHECK(waiter && !oldest);
    lease_input_message_call(&game_proc, 81, LEASE_CALL_WOKEN);
    g_ticks++; packet(1, 0, false); CHECK(lease.asked == 0);   /* nobody waits now */
    g_ticks++; call_end(87); CHECK(lease.asked == 0);          /* first call of a new thread */
    g_ticks++; CHECK(read_cover_all() == 1);
    /* The disarm record: the route's split. */
    unsigned logs = test_log_count;
    (void)desktop_disarm();
    CHECK(test_log_count > logs);
    line = test_log_find("[input] lease route=disarmed");
    CHECK(strstr(line, "holder=44 reason=desktop ") && strstr(line, " latency_max_us=1190000 ") &&
          strstr(line, " renews=0") && !strstr(line, "reading"));   /* the earlier record, unchanged */
    line = test_log_find("[input] lease route-split");
    char want[256];
    snprintf(want, sizeof(want), "[input] lease route-split holder=44 reading=%u reading_avg_us=%u "
             "reading_max_us=600000 reading_over16ms=%u not_reading=%u not_reading_max_us=1190000 "
             "ours_max_us=501000 ours_over4ms=%u", lat_total.reading, reading_avg(&lat_total),
             lat_total.reading_over16, lat_total.not_reading, lat_total.ours_over4);
    if (strcmp(line, want)) printf("sclat route-split record: %s (want %s)\n", line, want);
    CHECK(!strcmp(line, want) && lat_total.ours_over4 == 2 + 524);
    CHECK(lease.asked == 0 && !pollers[0].tid && !pollers[1].tid && !pollers[2].tid && !pollers[3].tid);
    /* Disarmed: calls change nothing. */
    call_end(main_tid); CHECK(!pollers[0].tid);
    drain_native();
    printf("lease input: PASS fx-sclat (latency split by the program's message calls: frames, a 1.2 s transition "
           "not reading, a skipped record and a GetMessage wake ours, full ring, failed copy, thread slots)\n");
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
    CHECK(lease_buffers->ring[lease.head].code == 1 && lease_buffers->ring[lease.head].value == 4);   /* the raw delta stays */
    CHECK(lease_buffers->ring[(lease.head + 1) % LEASE_RING].code == 0 && lease_buffers->ring[(lease.head + 1) % LEASE_RING].value == 10);
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 900, -5, 9) == 0 &&
          lease.pos.x == 499 && lease.pos.y == 50 && user_cursor.x == 199 && user_cursor.y == 0);   /* clip */
    packet(0, 0, true);                                                /* a press: the merge stops at it */
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 50, 60, 9) == 0 && lease.count == 4);
    CHECK(lease_buffers->ring[(lease.head + 1) % LEASE_RING].value == 199);    /* before the press: history */
    CHECK(lease_buffers->ring[(lease.head + 3) % LEASE_RING].type == CIUKI_INPUT_MOTION &&
          lease_buffers->ring[(lease.head + 3) % LEASE_RING].value == 50 && lease_buffers->ring[(lease.head + 3) % LEASE_RING].value2 == 60);
    /* A second SetCursorPos before the game read the first one's record:
     * that record takes the new position; no race, no second record. */
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 60, 70, 9) == 0 && lease.count == 4 &&
          lease_buffers->ring[(lease.head + 3) % LEASE_RING].value == 60 && lease_buffers->ring[(lease.head + 3) % LEASE_RING].value2 == 70);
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

/* fx-wormsmouse round 2 with fx-sclat: the latency split of the records a
 * SetCursorPos supersedes or queues. A warp supersedes the unread position
 * records after the ring's last button or wheel record: they leave the ring
 * (Wine merge_mousemove moves the merged WM_MOUSEMOVE to the tail with the
 * new time) and never reach the latency record; kept with their old stamps
 * they would be read "late", the wait before the warp counted as the
 * program's part or as ours. The record the warp queues is stamped at the
 * warp and asked for as any record is (at once while a thread of the holder
 * waits for messages). queued_at stays in queueing order and the asked
 * records a prefix (asked_prefix_ok) with raw DirectInput records left
 * between the superseded ones. */
static void test_wormsmouse_sclat(void)
{
    struct wa_game g;
    const uint32_t tid = 4601, waiter = 4602;
    /* 1. Trial upd12t's recentre race, with the program's message calls. */
    wa_arm(&g, true, 8);                       /* captured route, window 5: the start's warp queued one record */
    CHECK(lease.count == 1 && lease_buffers->queued_at[lease.head] == g_ticks && !lease.asked);
    g_ticks++; CHECK(read_lease(&game_proc) == 1); call_end(tid);
    struct lease_latency l0 = lat_total;
    /* A motion queued at t0, passed by two message calls that did not take
     * it (asked at t0 + 2); the game then handles its message for 148 ms,
     * calls SetCursorPos(centre) and reads at its next PeekMessage. */
    uint64_t t0 = ++g_ticks; packet(3, 0, false);
    g_ticks = t0 + 1; call_end(tid);
    g_ticks = t0 + 2; call_end(tid);
    CHECK(lease.count == 1 && lease.asked == 1 && lease_buffers->asked_at[lease.head] == t0 + 2);
    g_ticks = t0 + 150;
    CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 320, 240, 5));
    CHECK(lease.count == 1 && !lease.asked && lease_buffers->queued_at[lease.head] == t0 + 150 &&
          lease_buffers->ring[lease.head].code == 0 && lease_buffers->ring[lease.head].value == 320 &&
          lease_buffers->ring[lease.head].value2 == 240 && asked_prefix_ok());
    CHECK(cur_total.races == 1 && cur_total.superseded == 1 && cur_total.appended == 1);
    g_ticks = t0 + 151; CHECK(read_lease(&game_proc) == 1); call_end(tid);
    if (lat_total.max_us != 1000 || lat_total.ours_max_us)
        printf("wormsmouse/sclat: max_us=%u reading_max_us=%u ours_max_us=%u ours_over4=%u\n", lat_total.max_us,
               lat_total.reading_max_us, lat_total.ours_max_us, lat_total.ours_over4);
    CHECK(lat_total.records - l0.records == 1 && lat_total.reading - l0.reading == 1 &&
          lat_total.not_reading == l0.not_reading);
    CHECK(lat_total.max_us == 1000 && lat_total.reading_max_us == 1000 && !lat_total.ours_max_us &&
          !lat_total.ours_over4);                               /* not 151 ms, not 149 ms of ours */
    (void)desktop_disarm();

    /* 2. A relative route (DirectInput's raw copy): the superseded positions
     * leave the raw records in order, with their stamps and asked marks. */
    struct ciuki_input_lease s = { .size = sizeof(s), .flags = CIUKI_INPUT_LEASE_ARM | CIUKI_INPUT_LEASE_RELATIVE,
        .holder = game_proc.pid, .x = 320, .y = 240, .width = 640, .height = 480, .speed = 8, .scale = 1, .window = 5 };
    CHECK(!lease_input_route(&desktop_proc, &s));
    call_end(tid);
    uint64_t t1 = ++g_ticks; packet(3, -2, false);             /* raw x, position, raw y, position */
    g_ticks = t1 + 1; call_end(tid);
    g_ticks = t1 + 2; call_end(tid);                           /* passed all four: asked at t1 + 2 */
    CHECK(lease.count == 4 && lease.asked == 4);
    g_ticks = t1 + 3; packet(1, 0, false);                     /* raw x, position: not asked yet */
    CHECK(lease.count == 6 && lease.asked == 4 && asked_prefix_ok());
    g_ticks = t1 + 50;
    CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 100, 90, 5));
    CHECK(lease.count == 4 && lease.asked == 2 && asked_prefix_ok());
    for (unsigned k = 0; k < 3; k++) CHECK(lease_buffers->ring[(lease.head + k) % LEASE_RING].code == 1);
    CHECK(lease_buffers->ring[lease.head].value == 3 && lease_buffers->ring[(lease.head + 1) % LEASE_RING].value2 == 2 &&
          lease_buffers->ring[(lease.head + 2) % LEASE_RING].value == 1);
    CHECK(lease_buffers->queued_at[lease.head] == t1 && lease_buffers->queued_at[(lease.head + 1) % LEASE_RING] == t1 &&
          lease_buffers->queued_at[(lease.head + 2) % LEASE_RING] == t1 + 3 && lease_buffers->asked_at[lease.head] == t1 + 2 &&
          lease_buffers->asked_at[(lease.head + 1) % LEASE_RING] == t1 + 2);
    CHECK(lease_buffers->ring[(lease.head + 3) % LEASE_RING].code == 0 && lease_buffers->ring[(lease.head + 3) % LEASE_RING].value == 100 &&
          lease_buffers->ring[(lease.head + 3) % LEASE_RING].value2 == 90 && lease_buffers->queued_at[(lease.head + 3) % LEASE_RING] == t1 + 50);
    CHECK(cur_total.races == 1 && cur_total.superseded == 3 && !cur_total.appended);
    g_ticks = t1 + 51; CHECK(read_lease(&game_proc) == 4 && !lease.count && !lease.asked);
    /* The raw records waited for real (51, 51, 48 ms; 49 ms of it ours for
     * the two a call had passed); the warp's own record 1 ms. */
    CHECK(lat_total.records == 4 && lat_total.reading == 4 && lat_total.reading_max_us == 51000 &&
          lat_total.ours_max_us == 49000 && lat_total.ours_over4 == 2);

    /* 3. Another thread of the holder waits in GetMessage: the warp's record
     * is asked for at once and wakes the readers; superseded while asked,
     * its slot in the prefix goes with it. */
    lease_input_message_call(&game_proc, waiter, LEASE_CALL_WAIT);
    unsigned wakes = w32_wakes;
    uint64_t t2 = g_ticks + 10; g_ticks = t2;
    CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 200, 150, 5));
    CHECK(work_turns() == 1);
    CHECK(lease.count == 1 && lease.asked == 1 && lease_buffers->queued_at[lease.head] == t2 &&
          lease_buffers->asked_at[lease.head] == t2 && w32_wakes == wakes + 1);
    g_ticks = t2 + 1; packet(2, 0, false);                     /* raw, position: asked at once */
    CHECK(lease.count == 3 && lease.asked == 3);
    g_ticks = t2 + 2;
    CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 200, 150, 5));
    CHECK(lease.count == 2 && lease.asked == 2 && asked_prefix_ok() && lease_buffers->ring[lease.head].code == 1 &&
          lease_buffers->queued_at[lease.head] == t2 + 1 && lease_buffers->asked_at[(lease.head + 1) % LEASE_RING] == t2 + 2 &&
          lease_buffers->queued_at[(lease.head + 1) % LEASE_RING] == t2 + 2);
    CHECK(cur_total.warps == 3 && cur_total.races == 2 && cur_total.superseded == 4 && cur_total.appended == 1);
    g_ticks = t2 + 3; lease_input_message_call(&game_proc, waiter, LEASE_CALL_WOKEN);
    g_ticks = t2 + 4; CHECK(read_lease(&game_proc) == 2);
    /* The disarm: the route's split and cursor totals, one line each. */
    (void)desktop_disarm();
    const char *line = test_log_find("[input] lease route-split");
    const char *want = "[input] lease route-split holder=46 reading=6 reading_avg_us=26000 reading_max_us=51000 "
                       "reading_over16ms=3 not_reading=0 not_reading_max_us=0 ours_max_us=49000 ours_over4ms=2";
    if (strcmp(line, want)) printf("wormsmouse/sclat route-split: %s\n", line);
    CHECK(!strcmp(line, want));
    line = test_log_find("[input] lease cursor");
    printf("lease input: fx-wormsmouse round 2 total record: %s\n", line);
    CHECK(strstr(line, "[input] lease cursor holder=46 total_ms=") &&
          strstr(line, " warps=3 races=2 superseded=4 appended=1 refused=0 gets=0 "));
    drain_native();
    printf("lease input: PASS fx-wormsmouse with fx-sclat (superseded records never read late, the warp's record "
           "stamped and asked at the warp, raw records kept in order, asked prefix kept, split and cursor totals)\n");
}

/* fx-wormsmouse round 3 (review finding 4): the cursor-delivery record
 * ("records", "msg_max_dx/dy") counts a position record when it reached the
 * program, as the latency split does (fx-scperf). Counted at dequeue, a
 * failed copy that pushes the record back counted it twice at the retry,
 * and a record superseded by a warp before its retry left a maximum for a
 * position the program never read. */
static void test_wormsmouse_copy_stats(void)
{
    struct wa_game g;
    wa_arm(&g, true, 8);                       /* the start's warp queued one record at the centre */
    CHECK(read_lease(&game_proc) == 1);
    uint32_t records = cur_total.records, window_records = cur_window.records;
    CHECK(records == 1 && !cur_total.msg_dx && !cur_total.msg_dy);
    /* A fast hand (40 counts), its copy refused: nothing reached the game. */
    packet(40, 0, false);
    CHECK(lease.count == 1 && lease_buffers->ring[lease.head].value == 360);
    copy_fail = true;
    CHECK(read_lease(&game_proc) == -EFAULT && lease.count == 1);
    copy_fail = false;
    if (cur_total.records != records || cur_total.msg_dx)
        printf("wormsmouse/copy: after a failed copy records=%u msg_max_dx=%u\n", cur_total.records, cur_total.msg_dx);
    CHECK(cur_total.records == records && cur_window.records == window_records && !cur_total.msg_dx &&
          !cur_window.msg_dx);
    /* The game recentres before it reads again: the warp supersedes the
     * unread record, which never reaches the game; no maximum of 40. */
    CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 320, 240, 5));
    CHECK(lease.count == 1 && lease_buffers->ring[lease.head].value == 320);
    CHECK(read_lease(&game_proc) == 1);
    CHECK(cur_total.records == records + 1 && !cur_total.msg_dx && !cur_total.msg_dy);
    /* A failed copy, then the retry: the packet's two position records (its
     * x, then its y motion), each counted once. */
    packet(3, -2, false);
    CHECK(lease.count == 2);
    copy_fail = true;
    CHECK(read_lease(&game_proc) == -EFAULT && lease.count == 2);
    copy_fail = false;
    CHECK(cur_total.records == records + 1);
    CHECK(read_lease(&game_proc) == 2);
    CHECK(cur_total.records == records + 3 && cur_total.msg_dx == 3 && cur_total.msg_dy == 2);
    (void)desktop_disarm();
    const char *line = test_log_find("[input] lease cursor");
    printf("lease input: fx-wormsmouse round 3 total record: %s\n", line);
    CHECK(strstr(line, " records=4 ") && strstr(line, " msg_max_dx=3 msg_max_dy=2 "));
    drain_native();
    printf("lease input: PASS fx-wormsmouse round 3 delivery statistics (a failed copy counts nothing, a retry "
           "counts once, a superseded undelivered position leaves no maximum)\n");
}

static void test_mouse_acceleration(void)
{
    reset_native(); lease_input_disarm("mouse-accel"); drain_native();
    struct ciuki_input_lease s=arm_state(CIUKI_INPUT_LEASE_RELATIVE);
    int32_t x=400,y=300;
    static const int dx[]={7,14,14},dy[]={11,22,44};
    for(unsigned level=0;level<3;level++) {
        s.threshold1=6; s.threshold2=10; s.acceleration=level;
        /* Renewal must retain the authoritative cursor and fractional
         * carry, even when the caller supplies an older position. */
        s.x=400; s.y=300; s.rx=7; s.ry=-7;
        if(!level) s.rx=s.ry=0;
        CHECK(!lease_input_route(&desktop_proc,&s));
        CHECK(s.x==x && s.y==y && !s.rx && !s.ry);
        packet(7,-11,false);
        int32_t rx=0,ry=0; unsigned raws=0;
        for(;;) {
            int n=read_lease(&game_proc); if(n==-EAGAIN) break; CHECK(n>0); if(n<=0) break;
            for(int i=0;i<n;i++) if(user_events[i].type==CIUKI_INPUT_MOTION && user_events[i].code==1) {
                rx+=user_events[i].value; ry+=user_events[i].value2; raws++;
            }
        }
        CHECK(raws==2 && rx==7 && ry==11); /* PS/2 Y is inverted before input delivery */
        x+=dx[level]; y+=dy[level];
        CHECK(lease.pos.x==x && lease.pos.y==y);
    }
    s=desktop_disarm(); CHECK(s.x==x && s.y==y); drain_native();
    puts("lease input: PASS fx-mouseaccel all levels, live renewal preserves cursor/carry, unchanged DirectInput raw counts");
}
/* fx-w32wake round 2: the route's Win32 wake cannot be dropped. Before, it
 * was a ring entry (kwork_queue(wake_work, 0)); with the device work ring
 * full the entry was refused and nothing asked again while the route's ring
 * stayed non-empty. Every channel send in the system used to repair that
 * within milliseconds (w32_changed_wake from proc/channel.c); fx-w32wake
 * removed that herd, so the delivery itself has to be certain. Here the
 * production ring (core/work.c) is filled to KWORK_CAPACITY and every
 * publication of the route is checked: it runs at the worker's next turn. */
static unsigned ring_seen;
static void ring_work(void *arg) { (void)arg; ring_seen++; }
static void fill_work_ring(void)
{
    struct kwork_stats before, after;
    work_turns();
    kwork_snapshot(&before);
    uint32_t f = irq_save();
    for (unsigned i = 0; i < KWORK_CAPACITY; i++) CHECK(kwork_queue(ring_work, (void *)(uintptr_t)(i + 1)));
    /* Full: the entry the route's wake used to be is refused and counted. */
    CHECK(!kwork_queue(wake_work, 0));
    irq_restore(f);
    kwork_snapshot(&after);
    CHECK(after.pending == KWORK_CAPACITY && after.lost == before.lost + 1 && !after.latch_pending);
    ring_seen = 0;
}
static void read_then_packet(void)
{
    /* Inside the Win32 wake: the game (woken) reads the ring empty and the
     * next mouse packet arrives before the wake's callback has returned. */
    CHECK(read_lease(&game_proc) > 0 && !lease.count && !wake_latch.raised);
    packet(1, 0, false);
    CHECK(lease.count && wake_latch.raised);
}
static void test_wake_ring_full(void)
{
    reset_native(); lease_input_disarm("reset"); drain_native(); work_turns();
    lease_held = true; copy_fail = false; g_ticks = 90000;
    desktop_proc = (struct process){ .pid = 7, .state = PROC_LIVE, .personality = PROC_NATIVE };
    game_proc = (struct process){ .pid = 52, .state = PROC_LIVE, .personality = PROC_WIN32 };
    other_proc = (struct process){ .pid = 30, .state = PROC_LIVE, .personality = PROC_WIN32 };
    struct kwork_stats st;

    /* 1. Arming with the ring full: the status pages still learn the route. */
    fill_work_ring();
    unsigned wakes = w32_wakes;
    struct ciuki_input_lease s = arm_state(CIUKI_INPUT_LEASE_RELATIVE); s.holder = game_proc.pid;
    CHECK(!lease_input_route(&desktop_proc, &s) && wake_latch.raised && w32_wakes == wakes);
    CHECK(work_turn() && w32_wakes == wakes + 1 && !ring_seen);        /* the next turn, ahead of the 64 entries */
    CHECK(work_turns() == KWORK_CAPACITY && ring_seen == KWORK_CAPACITY && w32_wakes == wakes + 1);

    /* 2. The first routed record with the ring full (a PS/2 packet through
     * the production queue, interrupts off). The latch is raised once; the
     * records that follow add nothing; the worker's next turn publishes. */
    fill_work_ring();
    wakes = w32_wakes;
    packet(3, -2, false);
    kwork_snapshot(&st);
    CHECK(lease_input_pending(&game_proc) && wake_latch.raised && st.latch_pending == 1 &&
          st.pending == KWORK_CAPACITY && w32_wakes == wakes);
    uint64_t latched = st.latched, lost = st.lost;
    for (unsigned i = 0; i < 50; i++) packet(1, 1, false);
    kwork_snapshot(&st);
    CHECK(st.latched == latched && st.latch_pending == 1 && st.lost == lost);   /* no ring entry was asked for */
    CHECK(work_turn() && w32_wakes == wakes + 1 && !ring_seen && !wake_latch.raised);
    CHECK(lease_input_pending(&game_proc));           /* the level the woken waiter and the status page read */
    /* The ring is still full of the 64 entries; the game reads, the mouse
     * moves again: a second wake, again not behind the ring's backlog (one
     * entry that waited through the latch's turn goes first). */
    int n; unsigned records = 0;
    while ((n = read_lease(&game_proc)) > 0) records += (unsigned)n;
    CHECK(records == 4 * 51 && !lease_input_pending(&game_proc));
    packet(2, 0, false);
    CHECK(wake_latch.raised && w32_wakes == wakes + 1);
    CHECK(work_turn() && ring_seen == 1 && w32_wakes == wakes + 1);
    CHECK(work_turn() && ring_seen == 1 && w32_wakes == wakes + 2);
    CHECK(work_turns() == KWORK_CAPACITY - 1 && ring_seen == KWORK_CAPACITY && w32_wakes == wakes + 2);

    /* 3. A record queued while the wake's callback runs is a new turn: the
     * worker cleared the bit before the callback. */
    fill_work_ring();
    wakes = w32_wakes;
    CHECK(lease.count && !wake_latch.raised);          /* step 2's last packet, published and unread */
    CHECK(read_lease(&game_proc) > 0 && !lease.count);
    packet(1, 0, false);
    wake_during = read_then_packet;
    CHECK(work_turn() && w32_wakes == wakes + 1 && !wake_during && wake_latch.raised);
    CHECK(work_turn() && ring_seen == 1 && work_turn() && w32_wakes == wakes + 2 && !wake_latch.raised);
    CHECK(work_turns() == KWORK_CAPACITY - 1);

    /* 4. SetCursorPos on an empty route ring (fx-wormsmouse), ring full. */
    CHECK(read_lease(&game_proc) > 0 && !lease.count);
    fill_work_ring();
    wakes = w32_wakes;
    user_cursor = (struct ciuki_input_lease_cursor){ .size = sizeof(user_cursor), .flags = CIUKI_INPUT_LEASE_CURSOR_WARP,
                                                     .x = 100, .y = 100, .window = lease.window };
    CHECK(!lease_input_cursor(&game_proc, CURSOR_BASE, sizeof(user_cursor)) && lease.count == 1 && wake_latch.raised);
    CHECK(work_turn() && w32_wakes == wakes + 1 && !ring_seen);
    CHECK(work_turns() == KWORK_CAPACITY);

    /* 5. The route's kind (fx-scperf, CIUKI_W32_QUEUE_LEASE_COVER): a
     * renewal as a COVER route and the desktop's disarm of it, ring full. */
    fill_work_ring();
    wakes = w32_wakes;
    s = arm_state(CIUKI_INPUT_LEASE_COVER); s.holder = game_proc.pid; s.window = 9;
    CHECK(!lease_input_route(&desktop_proc, &s) && lease_input_cover(&game_proc) && wake_latch.raised);
    CHECK(work_turn() && w32_wakes == wakes + 1 && !ring_seen);
    struct ciuki_input_lease off = { .size = sizeof(off) };
    CHECK(!lease_input_route(&desktop_proc, &off) && !lease_input_cover(&game_proc) && wake_latch.raised);
    CHECK(work_turn() && ring_seen == 1 && work_turn() && w32_wakes == wakes + 2);
    CHECK(work_turns() == KWORK_CAPACITY - 1 && ring_seen == KWORK_CAPACITY);
    kwork_snapshot(&st);
    CHECK(!st.pending && !st.latch_pending && st.latched == st.latch_completed);
    drain_native();
    printf("lease input: PASS fx-w32wake round 2 (work ring full: arm, first record, record during the wake, "
           "SetCursorPos, route kind and disarm all published at the worker's next turn; "
           "the ring entry they used to be is refused)\n");
}

/* fx-w32wake round 3: the PS/2 interrupt's hand-off to the thread cannot be
 * refused. input_irq captured the byte into raw_input and asked for
 * input_work with kwork_queue, ignoring the result; so did input_work for
 * the bytes behind the one it took, and input_retry. With the device work
 * ring full the byte stayed in raw_input until the next byte's interrupt or
 * the next input_read asked again: the last byte of a key release, of a
 * mouse packet or of a button release waited for unrelated input. Here the
 * production ring (core/work.c) is full at every step and nothing follows
 * the bytes: no further interrupt, no input_read before the checks. */
static void ps2_irq(bool aux, uint8_t byte)
{
    unsigned irq = aux ? 12 : 1;
    fake_push(&hw, aux, byte, 0);
    CHECK(host_handlers[irq] != 0);
    if (!host_handlers[irq]) return;
    uint32_t f = irq_save();
    struct trap_frame tf = { .vector = 0x20 + irq };
    host_in_irq = true;
    host_handlers[irq](&tf);
    host_in_irq = false;
    irq_restore(f);
}
/* The level and its latch: while the raw FIFO holds a byte or a loss the
 * latch is raised (input_work, when it is the one running, raises it again
 * before it returns). Checked after every interrupt and every worker turn. */
static bool ps2_level_latched(void) { return !(raw_count || raw_lost) || input_latch.raised; }
static void fill_ps2_ring(void)
{
    fill_work_ring();
    struct kwork_stats before, after;
    kwork_snapshot(&before);
    uint32_t f = irq_save();
    CHECK(!kwork_queue(input_work, 0));     /* the entry the hand-off used to be: refused, counted */
    irq_restore(f);
    kwork_snapshot(&after);
    CHECK(after.pending == KWORK_CAPACITY && after.lost == before.lost + 1 && !after.latch_pending);
}
/* Runs once inside the next merged-queue event (drivers/i8042.c enqueue ->
 * task_input_raw): input_work is decoding, with its byte already taken. */
static void (*queued_during)(void);
void task_input_raw(void)
{
    if (queued_during) { void (*fn)(void) = queued_during; queued_during = 0; fn(); }
}
static void late_key(void) { ps2_irq(false, 0x32); }    /* set 2 make of B, captured during the decode of A */
static void test_ps2_ring_full(void)
{
    reset_native(); lease_input_disarm("reset"); work_turns();
    CHECK(i8042_init() == 0 && host_handlers[1] && host_handlers[12]);
    drain_native(); work_turns();
    CHECK(!raw_count && !raw_lost && !input_latch.raised && !native_pending());
    struct kwork_stats st, st0; struct input_event e;

    /* 1. A key press: one byte, one interrupt, ring full. */
    fill_ps2_ring();
    kwork_snapshot(&st0);
    ps2_irq(false, 0x1C);                                   /* set 2 make of A */
    kwork_snapshot(&st);
    CHECK(input_latch.raised && raw_count == 1 && !native_pending());      /* captured, nothing decoded in the interrupt */
    CHECK(st.latched == st0.latched + 1 && st.latch_pending == 1 && st.pending == KWORK_CAPACITY && st.lost == st0.lost);
    CHECK(work_turn() && !ring_seen);                       /* the worker's next turn, ahead of the 64 entries */
    CHECK(!raw_count && !input_latch.raised && native_pending() == 2);
    CHECK(input_read(&e) && e.type == INPUT_KEY && e.code == INPUT_KEY_A && e.value == 1);
    CHECK(input_read(&e) && e.type == INPUT_TEXT && e.code == 'a' && !input_read(&e));

    /* 2. Its release, F0 1C: two interrupts fold into one raise; input_work
     * takes one byte a turn and raises the latch itself for the second. The
     * ring is still full: each latch turn lets one waiting entry go first,
     * no more. Before, input_work's own request for the second byte was the
     * refused one and the break code stayed in raw_input. */
    kwork_snapshot(&st0);
    ps2_irq(false, 0xF0); CHECK(ps2_level_latched());
    ps2_irq(false, 0x1C);
    kwork_snapshot(&st);
    CHECK(input_latch.raised && raw_count == 2 && st.latched == st0.latched + 1 &&
          st.latch_coalesced == st0.latch_coalesced + 1 && st.latch_pending == 1 && st.lost == st0.lost);
    CHECK(work_turn() && ring_seen == 1 && raw_count == 2 && ps2_level_latched());   /* the entry that waited through step 1's turn */
    CHECK(work_turn() && ring_seen == 1 && raw_count == 1 && input_latch.raised);    /* F0 taken; raised again for 1C */
    CHECK(!native_pending());
    CHECK(work_turn() && ring_seen == 2 && raw_count == 1 && ps2_level_latched());
    CHECK(work_turn() && ring_seen == 2 && !raw_count && !input_latch.raised);
    CHECK(native_pending() == 1 && input_read(&e) && e.type == INPUT_KEY && e.code == INPUT_KEY_A && e.value == 0);
    CHECK(!input_read(&e));
    CHECK(work_turns() == KWORK_CAPACITY - 2 && ring_seen == KWORK_CAPACITY);

    /* 3. A mouse packet (left button down, 3 right): three interrupts on
     * IRQ 12, then nothing. Its last byte completes the packet. */
    fill_ps2_ring();
    kwork_snapshot(&st0);
    ps2_irq(true, 0x09); ps2_irq(true, 3); ps2_irq(true, 0);
    kwork_snapshot(&st);
    CHECK(input_latch.raised && raw_count == 3 && st.latched == st0.latched + 1 && st.lost == st0.lost && !native_pending());
    CHECK(work_turn() && !ring_seen && raw_count == 2 && input_latch.raised);
    CHECK(work_turn() && ring_seen == 1 && work_turn() && raw_count == 1 && input_latch.raised && !native_pending());
    CHECK(work_turn() && ring_seen == 2 && work_turn() && !raw_count && !input_latch.raised);
    CHECK(native_pending() == 2);
    CHECK(input_read(&e) && e.type == INPUT_REL && e.code == INPUT_X && e.value == 3);   /* the packet's motion, then its button */
    CHECK(input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && e.value == 1 && !input_read(&e));
    /* The button release, the last input of the gesture. */
    ps2_irq(true, 0x08); ps2_irq(true, 0); ps2_irq(true, 0);
    CHECK(input_latch.raised && raw_count == 3 && !native_pending());
    unsigned turns = 0, entries = ring_seen;
    while (raw_count || input_latch.raised) {
        CHECK(work_turn() && ps2_level_latched());
        if (++turns > 8) break;
    }
    CHECK(turns == 6 && ring_seen == entries + 3);          /* three latch turns, one waiting entry before each */
    CHECK(native_pending() == 1 && input_read(&e) && e.type == INPUT_BTN && e.code == INPUT_LEFT && e.value == 0);
    CHECK(!input_read(&e));
    work_turns();

    /* 4. A byte captured while input_work is decoding (interrupts are on
     * there, and it has already found the FIFO empty behind its byte): the
     * worker cleared the bit before the callback, so the interrupt's raise
     * is a new turn. */
    fill_ps2_ring();
    kwork_snapshot(&st0);
    ps2_irq(false, 0x1C);
    queued_during = late_key;
    CHECK(work_turn() && !ring_seen && !queued_during);
    kwork_snapshot(&st);
    CHECK(raw_count == 1 && input_latch.raised && st.latched == st0.latched + 2 && st.latch_pending == 1 && st.lost == st0.lost);
    CHECK(native_pending() == 2);                           /* A and its text; B is still raw */
    CHECK(work_turn() && ring_seen == 1 && raw_count == 1 && ps2_level_latched());
    CHECK(work_turn() && ring_seen == 1 && !raw_count && !input_latch.raised && native_pending() == 4);
    CHECK(input_read(&e) && e.code == INPUT_KEY_A && e.value == 1 && input_read(&e) && e.type == INPUT_TEXT);
    CHECK(input_read(&e) && e.type == INPUT_KEY && e.code == 0x30 && e.value == 1);   /* set 1 position of B */
    CHECK(input_read(&e) && e.type == INPUT_TEXT && e.code == 'b' && !input_read(&e));
    work_turns();

    /* 5. The raw FIFO's own overflow is a level of the same latch: 70 bytes
     * with no worker turn keep 64 and count 6 lost; the next turn reports
     * the loss to the consumers (RESYNC) with the ring full. */
    fill_ps2_ring();
    kwork_snapshot(&st0);
    for (unsigned i = 0; i < ARRAY_SIZE(raw_input) + 6; i++) { ps2_irq(false, 0x1C); CHECK(ps2_level_latched()); }
    kwork_snapshot(&st);
    CHECK(raw_count == ARRAY_SIZE(raw_input) && raw_lost == 6 && st.latched == st0.latched + 1 &&
          st.latch_coalesced == st0.latch_coalesced + ARRAY_SIZE(raw_input) + 5 && st.lost == st0.lost);
    CHECK(work_turn() && !ring_seen && !raw_count && !raw_lost && !input_latch.raised);
    CHECK(input_read(&e) && e.type == INPUT_RESYNC && (e.flags & INPUT_F_RESYNC) && e.lost_count == ARRAY_SIZE(raw_input) + 6);
    drain_native();

    /* 6. The reader's observation (input_read -> input_retry) of a byte the
     * interrupt has already latched folds into the raised bit: one turn. */
    kwork_snapshot(&st0);
    ps2_irq(false, 0x1C);
    CHECK(!input_read(&e));                                 /* still raw: the worker has not run */
    kwork_snapshot(&st);
    CHECK(st.latched == st0.latched + 1 && st.latch_coalesced == st0.latch_coalesced + 1 && st.latch_pending == 1);
    CHECK(work_turn() && ring_seen == 1 && work_turn() && !raw_count && native_pending() == 2);
    drain_native();
    CHECK(work_turns() == KWORK_CAPACITY - 1 && ring_seen == KWORK_CAPACITY);
    kwork_snapshot(&st);
    CHECK(!st.pending && !st.latch_pending && st.latched == st.latch_completed && !raw_count && !raw_lost);
    struct i8042_stats is; i8042_snapshot(&is);
    CHECK(i8042_stop(is.generation) == 0);
    printf("lease input: PASS fx-w32wake round 3 (PS/2 hand-off with the work ring full: key press, key release, "
           "mouse packet, button release, a byte captured during the decode and a raw FIFO loss all reach the "
           "merged queue at the worker's turns with no further input; the ring entry they used to be is refused)\n");
}

/* Boot 164's retained route, with the old cursor outside the menu mode. */
static void test_hlmenu5_geometry(void)
{
    phantom_setup(0);(void)desktop_disarm();drain_native();
    struct ciuki_input_lease s=arm_state(CIUKI_INPUT_LEASE_COVER);
    s.width=1024;s.height=768;s.x=1000;s.y=700;s.window=76;
    CHECK(!lease_input_route(&desktop_proc,&s));
    s=arm_state(CIUKI_INPUT_LEASE_COVER);
    s.width=640;s.height=480;s.window=77;
    CHECK(!lease_input_route(&desktop_proc,&s));
    printf("TRACE fx-hlmenu5 input renewal position=%d,%d screen=%dx%d\n",s.x,s.y,s.width,s.height);
    CHECK(s.x==639 && s.y==479);
    CHECK(lease_input_divert(INPUT_BTN,INPUT_LEFT,1,g_ticks));
    CHECK(lease_input_divert(INPUT_BTN,INPUT_LEFT,0,g_ticks));
    int n=read_lease(&game_proc);CHECK(n==3);
    if(n==3) {
        CHECK(user_events[0].type==CIUKI_INPUT_MOTION && !user_events[0].code &&
              user_events[0].value==639 && user_events[0].value2==479 && user_events[0].generation==77);
        CHECK(user_events[1].type==CIUKI_INPUT_BUTTON && user_events[1].value==1);
        CHECK(user_events[2].type==CIUKI_INPUT_BUTTON && user_events[2].value==0);
        CHECK(user_events[0].sequence<user_events[1].sequence && user_events[1].sequence<user_events[2].sequence);
    }
    CHECK(!native_pending());
    CHECK(!lease_input_route(&desktop_proc,&s));
    CHECK(read_lease(&game_proc)==-EAGAIN); /* an ordinary renewal invents no move or button */
    lease_input_disarm("geometry-end");
    puts("lease input: PASS fx-hlmenu5 geometry: shrink queues the clamped position before a click with no hardware motion");
}

/* The route must publish without running the deferred Win32 wake or
 * draining the input ring. Use the i8042 fixture's real frame translation. */
static void test_cursor_page(void)
{
    phantom_setup(0); (void)desktop_disarm(); drain_native();
    struct w32_process game = {.status_frame = pmm_alloc()}, other = {.status_frame = pmm_alloc()};
    CHECK(game.status_frame && other.status_frame);
    game_proc.slot = 1; game_proc.w32 = &game;
    other_proc = (struct process){.pid = 30, .state = PROC_LIVE, .personality = PROC_WIN32, .slot = 2, .w32 = &other};
    uint8_t *page = P2V(game.status_frame), *second = P2V(other.status_frame);
    memset(page, 0, PAGE_SIZE); memset(second, 0, PAGE_SIZE);
    struct ciuki_w32_queue_cursor *c = (void *)(page + CIUKI_W32_QUEUE_CURSOR);
    struct ciuki_w32_queue_cursor *d = (void *)(second + CIUKI_W32_QUEUE_CURSOR);
    c->sequence = UINT32_MAX - 1;   /* wrap must skip the legacy-page sentinel */
    struct ciuki_input_lease s = arm_state(CIUKI_INPUT_LEASE_RELATIVE);
    s.origin_x = 100; s.origin_y = 50; s.scale = 2;
    CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(c->sequence == 2 && c->armed && !c->window && c->x == 150 && c->y == 125);
    packet(4, 0, false);
    CHECK(c->x == 152 && c->y == 125 && lease.count && !d->sequence);
    packet(2, 0, false);  /* ring already nonempty */
    CHECK(c->x == 153 && c->y == 125 && !(c->sequence & 1));
    s.window = 17; s.origin_x = 200; s.scale = 1;
    CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(c->window == 17 && c->x == 206 && c->y == 250);
    uint32_t seq = c->sequence;
    struct ciuki_input_lease bad = s;
    bad.origin_y = INT32_MIN;
    CHECK(lease_input_route(&desktop_proc, &bad) == -EINVAL && c->sequence == seq);
    bad = s; bad.flags |= CIUKI_INPUT_LEASE_CLIP; bad.clip_x = INT32_MAX;
    CHECK(lease_input_route(&desktop_proc, &bad) == -EINVAL && c->sequence == seq);
    CHECK(cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 1, 2, 16) == -EAGAIN && c->sequence == seq);
    CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 70, 90, 17));
    CHECK(c->x == 70 && c->y == 90 && c->sequence == seq + 2);
    s.flags |= CIUKI_INPUT_LEASE_CLIP;
    s.clip_x = 210; s.clip_y = 150; s.clip_w = 20; s.clip_h = 30;
    CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(s.x == 229 && s.y == 150 && c->x == 29 && c->y == 100);
    CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, -10, 500, 17));
    CHECK(c->x == 10 && c->y == 129 && user_cursor.x == c->x && user_cursor.y == c->y);
    s.flags &= ~CIUKI_INPUT_LEASE_CLIP;
    CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(!cursor_call(CIUKI_INPUT_LEASE_CURSOR_WARP, 70, 90, 17) && c->x == 70 && c->y == 90);
    s.width = 240; s.height = 120; s.x = 0; s.y = 0;
    CHECK(!lease_input_route(&desktop_proc, &s) && c->x == 39 && c->y == 69);
    CHECK(!d->sequence);
    other_holds = true;
    s = arm_state(0); s.holder = other_proc.pid; s.window = 22;
    CHECK(!lease_input_route(&desktop_proc, &s));
    CHECK(!c->armed && !c->window && !c->x && !c->y && !(c->sequence & 1));
    CHECK(d->armed && d->window == 22 && d->x == 400 && d->y == 300);
    (void)desktop_disarm();
    CHECK(!d->armed && !d->window && !d->x && !d->y);
    CHECK(!lease_input_route(&desktop_proc, &s));
    lease_input_disarm("revoke");
    CHECK(!d->armed && !d->window && !d->x && !d->y && !(d->sequence & 1));
    CHECK(!lease_input_route(&desktop_proc, &s));
    input_secure_domain(true, 0);
    CHECK(!d->armed && !d->window && !d->x && !d->y);
    input_secure_domain(false, 0); drain_native();
    CHECK(!lease_input_route(&desktop_proc, &s));
    seq = d->sequence;
    uint32_t frame = other.status_frame;
    other.status_frame = 0;
    packet(1, 0, false);
    CHECK(d->sequence == seq);    /* unmapped */
    other.status_frame = frame; other_proc.pid++;
    packet(1, 0, false);
    lease_input_disarm("exit");
    CHECK(d->sequence == seq);    /* slot reused */
    game_proc.w32 = other_proc.w32 = NULL; other_holds = false;
    pmm_free(game.status_frame); pmm_free(other.status_frame);
    puts("lease input: PASS fx-cursorshm publication, clip, handoff, revoke and teardown");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    test_lease_routing();
    test_wake_ring_full();
    test_ps2_ring_full();
    test_mouse_acceleration();
    test_cover_route();
    test_sclat_split();
    test_phantomclick();
    test_arm_race();
    test_merge();
    test_native_provider_lease();
    test_gamekeys_lease();
    test_wormsmouse();
    test_wormsmouse_sclat();
    test_wormsmouse_copy_stats();
    test_absolute_route();   /* fx-hlmenu4 round 4 */
    test_hlmenu5_geometry();
    test_cursor_page();
    printf("lease input: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
