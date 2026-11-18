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

static struct process desktop_proc, game_proc, other_proc;
static bool lease_held = true;
static unsigned delivered_tasks, w32_wakes;
void w32_changed_wake(void) { w32_wakes++; }
struct process *proc_find(uint32_t pid)
{
    return pid == desktop_proc.pid ? &desktop_proc : pid == game_proc.pid ? &game_proc :
           pid == other_proc.pid ? &other_proc : NULL;
}
bool display_present_holder(uint32_t pid) { return lease_held && pid == game_proc.pid; }
int ua_pin(struct uaddr *u, struct ua_pin *pin, uint32_t base, uint32_t bytes, bool write)
{ (void)u; (void)pin; (void)base; (void)bytes; (void)write; return 0; }
void ua_unpin(struct uaddr *u, struct ua_pin *pin) { (void)u; (void)pin; }
#define USER_BASE 0x10000u
static struct ciuki_input_event user_events[CIUKI_INPUT_READ_MAX];
int copy_to_user(uint32_t dst, const void *src, uint32_t bytes)
{
    CHECK(dst >= USER_BASE && dst + bytes <= USER_BASE + sizeof(user_events));
    memcpy((uint8_t *)user_events + (dst - USER_BASE), src, bytes);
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

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    test_lease_routing();
    printf("lease input: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
