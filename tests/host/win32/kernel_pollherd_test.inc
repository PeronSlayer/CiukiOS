/* fx-pollherd: which native poll()/select() caller each kernel event makes
 * runnable, on the production channel, anonymous pipe, named pipe, mailslot,
 * listening-descriptor and Win32 service code (docs/validation/fx-pollherd.md).
 *
 * A poller is modelled as net_poll (lwip/sockets.c) registers it: one poll
 * entry per descriptor on the head the production channel_poll_head()
 * returns, keyed with the requested events | POLLERR | POLLHUP
 * (ciuki/pollwait.h). Its table's wake is the call's own wait being made
 * runnable. The CPU is one: a runnable poller runs after the waker's call
 * returns (herd_settle), however often it was woken meanwhile (a READY task
 * is not queued twice, core/sync.c wait_wake); it then scans with the
 * production readiness (channel_poll_events, channel_listen_poll_events)
 * and, with nothing ready, sleeps again: that wake is counted `spurious`.
 * The thread that makes a call is not asleep in poll during it. A woken
 * poller's next step (the read) is done on its behalf and it is re-armed:
 * `triggered` cleared, nothing ready.
 *
 * POLLHERD_BASELINE builds this file against the kernel before fx-pollherd
 * (the storm measurement only): every channel send and receive then called
 * net_fd_changed(0, 0), whose lwIP definition (sockets.c, sys_arch.c
 * cu_changed: sequence++, kwait_wake_all on the shared change queue) made
 * every sleeping poller runnable. That definition is reproduced below.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef POLLHERD_BASELINE
#include <ciuki/pollwait.h>
#endif
#define HERD_FDS 4
struct herd_poller {
    const char *name;
    struct process *process;
    unsigned count;
    int32_t fds[HERD_FDS];
    uint16_t events[HERD_FDS];
    struct desktop_description *desc[HERD_FDS];
    bool parked, awake, returned;      /* runnable; ran and found a descriptor ready */
    unsigned awake_bucket;
#ifndef POLLHERD_BASELINE
    struct poll_table table;
    struct poll_entry entries[HERD_FDS];
#endif
    unsigned runnable, spurious;                        /* since herd_reset */
    unsigned long total_runnable[3], total_spurious[3]; /* [0] other, [1] channel sends, [2] channel receives */
};
static struct herd_poller *herd[16];
static unsigned herd_count, herd_bucket;
static struct process *herd_running;                    /* the caller's process: not asleep in poll */
static unsigned long herd_global[3];                    /* baseline: net_fd_changed calls */
static unsigned herd_ready(struct herd_poller *h)
{
    unsigned ready = 0;
    for (unsigned i = 0; i < h->count; i++) {
        struct desktop_description *d = h->desc[i];
        int events = d->kind == DESKTOP_LISTEN ? channel_listen_poll_events(h->process, d) : channel_poll_events(d);
        ready += (events & (h->events[i] | POLLERR | POLLHUP)) != 0;
    }
    return ready;
}
static void herd_runnable(struct herd_poller *h)
{
    if (h->process == herd_running) {
#ifndef POLLHERD_BASELINE
        h->table.triggered = false;     /* no poll call of this thread is in progress */
#endif
        return;
    }
    if (h->awake) return;               /* already runnable */
    h->awake = true; h->awake_bucket = herd_bucket;
    h->runnable++; h->total_runnable[herd_bucket]++;
}
/* The runnable pollers run: each scans; with nothing ready it sleeps again. */
static void herd_settle(void)
{
    for (unsigned i = 0; i < herd_count; i++) {
        struct herd_poller *h = herd[i];
        if (!h->parked || !h->awake || h->returned) continue;
        if (herd_ready(h)) { h->returned = true; continue; }   /* the poll returns */
        h->spurious++; h->total_spurious[h->awake_bucket]++;
        h->awake = false;
#ifndef POLLHERD_BASELINE
        h->table.triggered = false;
#endif
    }
}
#ifdef POLLHERD_BASELINE
void net_fd_changed(struct process *p, unsigned fd)
{
    if (p && fd < CIUKI_OPEN_MAX) p->fd_generation[fd]++;
    herd_global[herd_bucket]++;
    for (unsigned i = 0; i < herd_count; i++) if (herd[i]->parked) herd_runnable(herd[i]);
}
#else
static void herd_table_wake(struct poll_table *t, bool any_context) { (void)any_context; herd_runnable(t->owner); }
#endif
/* net_poll's first blocking pass: entries joined, nothing ready, asleep. */
static void herd_park(struct herd_poller *h, struct process *p, const char *name, unsigned count,
                      const int32_t *fds, const uint16_t *events)
{
    *h = (struct herd_poller){ .name = name, .process = p, .count = count };
    for (unsigned i = 0; i < count; i++) {
        h->fds[i] = fds[i]; h->events[i] = events[i];
        h->desc[i] = desktop_fd(p, fds[i]);
        CHECK(h->desc[i] && (h->desc[i]->kind == DESKTOP_CHANNEL || h->desc[i]->kind == DESKTOP_LISTEN));
    }
#ifndef POLLHERD_BASELINE
    poll_table_setup(&h->table, herd_table_wake, h);
    uint32_t f = irq_save();
    for (unsigned i = 0; i < count; i++)
        poll_entry_add(&h->table, &h->entries[i], channel_poll_head(h->desc[i]),
                       ((uint32_t)h->events[i] & (POLLIN | POLLPRI | POLLOUT)) | POLLERR | POLLHUP);
    irq_restore(f);
#endif
    CHECK(!herd_ready(h));
    h->parked = true;
    CHECK(herd_count < ARRAY_SIZE(herd));
    herd[herd_count++] = h;
}
/* The poll returned (it had a ready descriptor) or was abandoned. */
static void herd_unpark(struct herd_poller *h)
{
#ifndef POLLHERD_BASELINE
    uint32_t f = irq_save();
    for (unsigned i = 0; i < h->count; i++) poll_entry_remove(&h->entries[i]);
    irq_restore(f);
#endif
    h->parked = false;
}
static void herd_reset(void)
{
    for (unsigned i = 0; i < herd_count; i++) herd[i]->runnable = herd[i]->spurious = 0;
}
/* The woken pollers scanned again after their reads: nothing is ready. */
static void herd_rearm(void)
{
    for (unsigned i = 0; i < herd_count; i++) {
        struct herd_poller *h = herd[i];
        if (!h->parked) continue;
        h->awake = h->returned = false;
#ifndef POLLHERD_BASELINE
        h->table.triggered = false;
#endif
        if (herd_ready(h)) { printf("fx-pollherd FAIL re-arm: %s is still ready\n", h->name); CHECK(false); }
    }
    herd_reset();
}
static void herd_end(void)
{
    for (unsigned i = 0; i < herd_count; i++) if (herd[i]->parked) herd_unpark(herd[i]);
    herd_count = 0;
}
static void herd_send(struct proc_thread *from, uint32_t fd, uint32_t flags)
{
    herd_bucket = 1; herd_running = from->process;
    wk_send_flags(from, fd, flags);
    herd_bucket = 0; herd_running = 0;
    herd_settle();
}
static int herd_recv(struct proc_thread *by, uint32_t fd)
{
    herd_bucket = 2; herd_running = by->process;
    int r = wk_recv(by, fd);
    herd_bucket = 0; herd_running = 0;
    herd_settle();
    return r;
}

#ifndef POLLHERD_BASELINE
#define HB(i) (1u << (i))
/* Exactly the pollers of `mask` were made runnable, once each, each with a
 * ready descriptor (`spurious_mask`: runnable once, nothing ready allowed);
 * nobody else was touched. */
static void herd_expect2(const char *event, unsigned mask, unsigned spurious_mask)
{
    herd_settle();
    for (unsigned i = 0; i < herd_count; i++) {
        struct herd_poller *h = herd[i];
        bool want = ((mask | spurious_mask) >> i) & 1u, may_spurious = (spurious_mask >> i) & 1u;
        if ((want ? h->runnable != 1 : h->runnable != 0) || (h->spurious && !may_spurious) ||
            (may_spurious && h->spurious != 1)) {
            printf("fx-pollherd FAIL %s: %s runnable=%u spurious=%u expected=%s\n", event, h->name, h->runnable,
                   h->spurious, want ? (may_spurious ? "once, nothing ready" : "once, ready") : "asleep");
            CHECK(false);
        }
    }
    checks++;
}
static void herd_expect(const char *event, unsigned mask) { herd_expect2(event, mask, 0); }
static void herd_pipe(struct proc_thread *t, int32_t fd, uint32_t bytes, bool write)
{
    unsigned state; struct task *saved = wk_enter(t, &state);
    CHECK(channel_pipe_rw(t->process, desktop_fd(t->process, fd), wk_buffer(t), bytes, write) == (int)bytes);
    wk_leave(t, saved, state);
}
/* Calls 102 (named pipes) and 105 (mailslots) with the record, the name and
 * the data in the thread's user memory. Returns the record. */
static struct ciuki_npipe_args herd_npipe(struct proc_thread *t, uint32_t action, int32_t fd, uint32_t mode, uint32_t bytes)
{
    uint32_t base = wk_buffer(t);
    struct ciuki_npipe_args a = { .version = CIUKI_NPIPE_VERSION, .size = sizeof(a), .action = action, .fd = fd,
        .name = base + 128, .name_bytes = 4, .mode = mode, .instances = 1, .out_quota = 4096, .in_quota = 4096,
        .buffer = base + 256, .bytes = bytes };
    CHECK(!ua_write(t->process->memory, base + 128, "herd", 4));
    CHECK(!ua_write(t->process->memory, base, &a, sizeof(a)));
    unsigned state; struct task *saved = wk_enter(t, &state);
    CHECK(!npipe_syscall(t->process, base));
    wk_leave(t, saved, state);
    CHECK(!ua_read(t->process->memory, &a, base, sizeof(a)));
    return a;
}
static struct ciuki_mailslot_args herd_mailslot(struct proc_thread *t, uint32_t action, int32_t fd, const char *name, uint32_t bytes)
{
    uint32_t base = wk_buffer(t);
    struct ciuki_mailslot_args a = { .version = CIUKI_MAILSLOT_VERSION, .size = sizeof(a), .action = action, .fd = fd,
        .name = base + 128, .name_bytes = (uint32_t)strlen(name), .timeout = 0, .buffer = base + 256, .bytes = bytes };
    CHECK(!ua_write(t->process->memory, base + 128, name, (uint32_t)strlen(name)));
    CHECK(!ua_write(t->process->memory, base, &a, sizeof(a)));
    unsigned state; struct task *saved = wk_enter(t, &state);
    CHECK(!mailslot_syscall(t->process, base));
    wk_leave(t, saved, state);
    CHECK(!ua_read(t->process->memory, &a, base, sizeof(a)));
    return a;
}

/* --pollherd: one event at a time, every poller class asleep at once. */
enum { HP_CHAN, HP_OUT, HP_YIN, HP_PIPE_R, HP_PIPE_W, HP_NPIPE, HP_MAIL, HP_LISTEN, HP_LISTEN2, HP_MULTI, HP_HUP, HP_IDLE, HP_COUNT };
static void test_pollherd_classes(void)
{
    wk_setup();
    static struct herd_poller pollers[HP_COUNT];
    const uint16_t in = POLLIN, out = POLLOUT;
    struct proc_thread *rt = wk_rt, *nt = wk_nt, *dt = wk_dt;
    struct process *r = wk_r, *n = wk_n, *desk = wk_desktop;
    /* Objects. Y: N's inbox is filled so the desktop's end is not writable. */
    int32_t y[2], v[2], z[2], u[2], p1[2], p2[2], p3[2], p4[2], listen = -1, listen2 = -1;
    CHECK(!channel_connect(n, desk, y) && !channel_connect(n, desk, v) && !channel_connect(r, desk, z) &&
          !channel_connect(r, desk, u));
    for (unsigned i = 0; i < CIUKI_CHANNEL_QUEUE_MAX; i++) wk_send(dt, (uint32_t)y[1]);
    {
        unsigned state; struct task *saved = wk_enter(rt, &state);
        CHECK(!channel_pipe_pair(r, p1) && !channel_pipe_pair(r, p2) && !channel_pipe_pair(r, p3) && !channel_pipe_pair(r, p4));
        wk_leave(rt, saved, state);
    }
    for (unsigned i = 0; i < 4096 / 64; i++) herd_pipe(rt, p2[1], 64, true);
    struct ciuki_npipe_args server = herd_npipe(rt, CIUKI_NPIPE_CREATE, -1, CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_NOWAIT, 0);
    struct ciuki_npipe_args client = herd_npipe(nt, CIUKI_NPIPE_OPEN, -1, CIUKI_NPIPE_INBOUND, 0);
    CHECK(server.fd >= 0 && client.fd >= 0);
    struct ciuki_mailslot_args slot = herd_mailslot(rt, CIUKI_MAILSLOT_CREATE, -1, "herd", 0);
    struct ciuki_mailslot_args slot_client = herd_mailslot(nt, CIUKI_MAILSLOT_OPEN, -1, "herd", 0);
    struct ciuki_mailslot_args slot2 = herd_mailslot(rt, CIUKI_MAILSLOT_CREATE, -1, "herd2", 0);
    struct ciuki_mailslot_args slot2_client = herd_mailslot(nt, CIUKI_MAILSLOT_OPEN, -1, "herd2", 0);
    CHECK(slot.fd >= 0 && slot_client.fd >= 0 && slot2.fd >= 0 && slot2_client.fd >= 0);
    /* The desktop's and w32srv's Win32 listening descriptors (fx-acceptwake),
     * and a Win32 program Z whose start-up links are accepted. */
    CHECK(!channel_service_listen(desk, W32_SERVICE_DESKTOP, true, &listen));
    CHECK(!channel_service_listen(wk_server, W32_SERVICE_W32SRV, true, &listen2));
    struct ciuki_w32_service_args a;

    herd_park(&pollers[HP_CHAN], n, "N:channel(POLLIN)", 1, (int32_t[]){ wk_native[0] }, &in);
    herd_park(&pollers[HP_OUT], desk, "desktop:channel(POLLOUT)", 1, (int32_t[]){ y[1] }, &out);
    /* The same end polled for POLLIN by another thread: the key filter. */
    herd_park(&pollers[HP_YIN], desk, "desktop:same-channel(POLLIN)", 1, (int32_t[]){ y[1] }, &in);
    herd_park(&pollers[HP_PIPE_R], r, "R:pipe-read(POLLIN)", 1, (int32_t[]){ p1[0] }, &in);
    herd_park(&pollers[HP_PIPE_W], r, "R:pipe-write(POLLOUT)", 1, (int32_t[]){ p2[1] }, &out);
    herd_park(&pollers[HP_NPIPE], r, "R:named-pipe(POLLIN)", 1, (int32_t[]){ server.fd }, &in);
    herd_park(&pollers[HP_MAIL], r, "R:mailslot(POLLIN)", 1, (int32_t[]){ slot.fd }, &in);
    herd_park(&pollers[HP_LISTEN], desk, "desktop:listen(POLLIN)", 1, (int32_t[]){ listen }, &in);
    herd_park(&pollers[HP_LISTEN2], wk_server, "w32srv:listen(POLLIN)", 1, (int32_t[]){ listen2 }, &in);
    herd_park(&pollers[HP_MULTI], r, "R:channel+pipe+mailslot(POLLIN)", 3, (int32_t[]){ z[0], p3[0], slot2.fd },
              (uint16_t[]){ POLLIN, POLLIN, POLLIN });
    herd_park(&pollers[HP_HUP], n, "N:channel-hangup(POLLIN)", 1, (int32_t[]){ v[0] }, &in);
    herd_park(&pollers[HP_IDLE], r, "R:idle channel+pipe(POLLIN)", 2, (int32_t[]){ u[0], p4[0] },
              (uint16_t[]){ POLLIN, POLLIN });
    herd_rearm();

    /* Channels. */
    wk_send(dt, (uint32_t)wk_native[1]);
    herd_expect("desktop -> N on N's polled end", HB(HP_CHAN));
    herd_reset();
    CHECK(wk_recv(nt, (uint32_t)wk_native[0]) == 1);
    herd_expect("N reads it (inbox not full)", 0);
    herd_rearm();
    wk_send(nt, (uint32_t)wk_native[0]);
    herd_expect("N -> desktop on an end nobody polls", 0);
    CHECK(wk_recv(dt, (uint32_t)wk_native[1]) == 1);
    herd_expect("the desktop reads it", 0);
    wk_send(dt, wk_a_desk_srv);
    CHECK(wk_recv(wk_at, wk_a_desk) == 1);
    herd_expect("desktop <-> Win32 program A on its link (no native poller)", 0);
    wk_send(wk_a3, wk_a_reg);
    CHECK(wk_recv(wk_st, wk_a_reg_srv) == 1);
    wk_send_flags(wk_st, wk_a_reg_srv, CIUKI_CHANNEL_REPLY);
    CHECK(wk_recv(wk_a3, wk_a_reg) == 1);
    herd_expect("w32srv request and reply", 0);
    {
        struct ciuki_w32_message_args m = wk_message(wk_a3, (struct ciuki_w32_message_args) { .action = W32_MSG_POST,
            .tid = wk_at->tid, .message = { .message = 0x401 } });
        CHECK(!m.error);
        m = wk_message(wk_at, (struct ciuki_w32_message_args) { .action = W32_MSG_SELECT, .token = W32_SELECT_REMOVE });
        CHECK(!m.error && m.result);
    }
    herd_expect("posted Win32 message", 0);
    CHECK(wk_recv(nt, (uint32_t)y[0]) == 1); /* N reads one of 64: the desktop's end is writable */
    herd_expect("N reads from a full inbox: the peer's POLLOUT (its POLLIN poller skipped by key)", HB(HP_OUT));
    CHECK(pollers[HP_YIN].table.filtered == 1 && !pollers[HP_YIN].table.wakes);
    herd_reset();
    wk_send(dt, (uint32_t)y[1]);
    herd_expect("the desktop refills it (POLLIN of an end nobody polls)", 0);
    herd_rearm();

    /* Anonymous pipes (Linux fs/pipe.c: readers when it was empty, writers when it was full). */
    herd_pipe(rt, p1[1], 1, true);
    herd_expect("pipe written while empty", HB(HP_PIPE_R));
    herd_reset();
    herd_pipe(rt, p1[1], 1, true);
    herd_pipe(rt, p1[0], 2, false);
    herd_expect("pipe written while not empty, then read while not full", 0);
    herd_rearm();
    herd_pipe(rt, p2[0], 1, false);
    herd_expect("full pipe read", HB(HP_PIPE_W));
    herd_reset();
    herd_pipe(rt, p2[1], 1, true);
    herd_expect("pipe filled again", 0);
    herd_rearm();

    /* Named pipe and mailslot: the instance's / mailslot's own pollers. */
    CHECK(herd_npipe(nt, CIUKI_NPIPE_WRITE, client.fd, 0, 4).result == 4);
    herd_expect("named pipe written by its client", HB(HP_NPIPE));
    herd_reset();
    CHECK(herd_npipe(rt, CIUKI_NPIPE_READ, server.fd, 0, 4).result == 4);
    herd_expect("named pipe read by its server (POLLOUT: nobody asked)", 0);
    herd_rearm();
    CHECK(herd_mailslot(nt, CIUKI_MAILSLOT_WRITE, slot_client.fd, "herd", 8).result == 8);
    herd_expect("mailslot written", HB(HP_MAIL));
    herd_reset();
    CHECK(herd_mailslot(rt, CIUKI_MAILSLOT_READ, slot.fd, "herd", 64).result == 8);
    herd_expect("mailslot read (POLLOUT: nobody asked)", 0);
    herd_rearm();

    /* Listening descriptors: one head per namespace and service (round 2).
     * A program's start offers a link to each server: both listeners are
     * ready, each woken once. A new desktop link alone: the desktop's
     * listener only (round 1's one listening class also woke w32srv's, which
     * scanned for nothing). */
    struct process *z_process; struct proc_thread *zt = object_process(proc_supervisor(), &z_process);
    herd_expect("a Win32 program starts (a pending link to each server)", HB(HP_LISTEN) | HB(HP_LISTEN2));
    herd_reset();
    while (w32_service_listen_ready(wk_server, W32_SERVICE_W32SRV)) {
        a = wk_service(wk_st, W32_SVC_ACCEPT, W32_SERVICE_W32SRV, 0, 0); CHECK(!a.error && a.result);
    }
    while (w32_service_listen_ready(desk, W32_SERVICE_DESKTOP)) {
        a = wk_service(dt, W32_SVC_ACCEPT, W32_SERVICE_DESKTOP, 0, 0); CHECK(!a.error && a.result);
    }
    wk_server->w32->service_pending = false;
    herd_expect("both servers accept", 0);
    herd_rearm();
    CHECK(z_process->w32->endpoint[W32_SERVICE_DESKTOP - 1]);
    CHECK(!desktop_close(z_process, (int32_t)z_process->w32->endpoint[W32_SERVICE_DESKTOP - 1] - 1));
    herd_expect("the program closes its desktop link (an end nobody polls)", 0);
    a = wk_service(zt, W32_SVC_CONNECT, W32_SERVICE_DESKTOP, 0, 0);
    CHECK(!a.error && a.result);
    herd_expect("the program connects to the desktop again (w32srv's listener untouched)", HB(HP_LISTEN));
    herd_reset();
    while (w32_service_listen_ready(desk, W32_SERVICE_DESKTOP)) {
        a = wk_service(dt, W32_SVC_ACCEPT, W32_SERVICE_DESKTOP, 0, 0); CHECK(!a.error && a.result);
    }
    herd_expect("the desktop accepts it", 0);
    herd_rearm();
    /* Round 2: a change of who serves a service (a role holder becoming
     * live, a Win32 registration) is published to every listener head;
     * with nothing pending both scan once for nothing. */
    channel_service_roles_changed();
    herd_expect2("a service role registered (nothing pending)", 0, HB(HP_LISTEN) | HB(HP_LISTEN2));
    herd_reset(); herd_rearm();

    /* One poll, three objects changed before it runs: one wake. */
    wk_send(dt, (uint32_t)z[1]);
    herd_pipe(rt, p3[1], 1, true);
    CHECK(herd_mailslot(nt, CIUKI_MAILSLOT_WRITE, slot2_client.fd, "herd2", 4).result == 4);
    herd_expect("channel, pipe and mailslot of one poll all change", HB(HP_MULTI));
    CHECK(pollers[HP_MULTI].table.wakes == 1 && herd_ready(&pollers[HP_MULTI]) == 3);
    herd_reset();
    CHECK(wk_recv(rt, (uint32_t)z[0]) == 1);
    herd_pipe(rt, p3[0], 1, false);
    CHECK(herd_mailslot(rt, CIUKI_MAILSLOT_READ, slot2.fd, "herd2", 64).result == 4);
    herd_expect("its three reads", 0);
    herd_rearm();

    /* Hang-ups: the peer's close; the write end's close. */
    CHECK(!desktop_close(desk, v[1]));
    herd_expect("the desktop closes its end of N's channel", HB(HP_HUP));
    herd_unpark(&pollers[HP_HUP]); herd_reset();
    {
        unsigned state; struct task *saved = wk_enter(rt, &state);
        CHECK(!desktop_close(r, p1[1]));
        wk_leave(rt, saved, state);
    }
    herd_expect("the pipe's write end is closed", HB(HP_PIPE_R));
    herd_unpark(&pollers[HP_PIPE_R]); herd_reset();
    puts("PASS fx-pollherd classes: an object nobody polls wakes nobody; every readiness change wakes its own poller "
         "once (channel POLLIN/POLLOUT, pipe was-empty/was-full, named pipe, mailslot, listener, hang-ups); "
         "Win32 traffic wakes no native poller; one poll on three changed objects wakes once");
    CHECK(pollers[HP_IDLE].total_runnable[0] + pollers[HP_IDLE].total_runnable[1] + pollers[HP_IDLE].total_runnable[2] == 0);
    herd_end();
    proc_discard(z_process);
    wk_teardown();
}
#endif

/* --pollherd-storm: fx-w32wake's desktop + Win32 message storm (1,000 rounds
 * of a window resize beside a native program that repaints) with three
 * native pollers asleep: the desktop's poll over its end of the native
 * program's channel and its two Win32 desktop links, the native program's
 * poll over its end, and an idle native program's poll over a channel and a
 * pipe of its own. Needed per round: the desktop twice (the program's
 * RESIZE, the native frame), the native program once (the acknowledgement). */
#define HERD_ROUNDS 1000u
static void test_pollherd_storm(void)
{
    wk_setup();
    static struct herd_poller desktop, native, idle;
    int32_t u[2], pipe[2];
    CHECK(!channel_connect(wk_r, wk_desktop, u));
    {
        unsigned state; struct task *saved = wk_enter(wk_rt, &state);
        CHECK(!channel_pipe_pair(wk_r, pipe));
        wk_leave(wk_rt, saved, state);
    }
    const uint16_t in3[3] = { POLLIN, POLLIN, POLLIN };
    herd_park(&desktop, wk_desktop, "desktop", 3,
              (int32_t[]){ wk_native[1], (int32_t)wk_a_desk_srv, (int32_t)wk_b_desk_srv }, in3);
    herd_park(&native, wk_n, "native-program", 1, (int32_t[]){ wk_native[0] }, in3);
    herd_park(&idle, wk_r, "idle-native-program", 2, (int32_t[]){ u[0], pipe[0] }, in3);
    herd_rearm();
    for (unsigned k = 0; k < 3; k++) herd_global[k] = 0;
    unsigned long sends = 0, receives = 0, posts = 0;
    for (unsigned round = 0; round < HERD_ROUNDS; round++) {
        /* 1. CONFIGURE to the program; its UI thread reads it */
        herd_send(wk_dt, wk_a_desk_srv, 0); sends++;
        CHECK(herd_recv(wk_at, wk_a_desk) == 1); receives++;
        herd_rearm();
        /* 2. the program asks w32srv; w32srv answers */
        herd_send(wk_a3, wk_a_reg, 0); sends++;
        CHECK(herd_recv(wk_st, wk_a_reg_srv) == 1); receives++;
        herd_rearm();
        herd_send(wk_st, wk_a_reg_srv, CIUKI_CHANNEL_REPLY); sends++;
        CHECK(herd_recv(wk_a3, wk_a_reg) == 1); receives++;
        herd_rearm();
        /* 3. USER posts WM_SIZE and WM_PAINT work to the UI thread */
        for (unsigned i = 0; i < 2; i++) {
            struct ciuki_w32_message_args m = wk_message(wk_a3, (struct ciuki_w32_message_args) { .action = W32_MSG_POST,
                .tid = wk_at->tid, .message = { .message = 0x400 + i } });
            CHECK(!m.error); posts++;
            m = wk_message(wk_at, (struct ciuki_w32_message_args) { .action = W32_MSG_SELECT, .token = W32_SELECT_REMOVE });
            CHECK(!m.error && m.result);
            herd_settle();
            herd_rearm();
        }
        /* 4. the program's RESIZE to the desktop and the acknowledgement */
        herd_send(wk_a3, wk_a_desk, 0); sends++;
        CHECK(herd_recv(wk_dt, wk_a_desk_srv) == 1); receives++;
        herd_rearm();
        herd_send(wk_dt, wk_a_desk_srv, CIUKI_CHANNEL_NOTIFY); sends++;
        CHECK(herd_recv(wk_at, wk_a_desk) == 1); receives++;
        herd_rearm();
        /* 5. the native program's frame and the acknowledgement */
        herd_send(wk_nt, (uint32_t)wk_native[0], 0); sends++;
        CHECK(herd_recv(wk_dt, (uint32_t)wk_native[1]) == 1); receives++;
        herd_rearm();
        herd_send(wk_dt, (uint32_t)wk_native[1], CIUKI_CHANNEL_NOTIFY); sends++;
        CHECK(herd_recv(wk_nt, (uint32_t)wk_native[0]) == 1); receives++;
        herd_rearm();
    }
#ifdef POLLHERD_BASELINE
    const char *build = "before";
#else
    const char *build = "after";
#endif
    struct herd_poller *all[3] = { &desktop, &native, &idle };
    unsigned long runnable[3] = { 0 }, spurious[3] = { 0 };
    printf("fx-pollherd storm %s: rounds=%u channel_sends=%lu channel_receives=%lu posted_messages=%lu native_pollers=3\n",
           build, HERD_ROUNDS, sends, receives, posts);
    for (unsigned i = 0; i < 3; i++) {
        const struct herd_poller *h = all[i];
        printf("fx-pollherd storm %s: poller=%s sends: runnable=%lu spurious=%lu | receives: runnable=%lu spurious=%lu | "
               "other: runnable=%lu spurious=%lu\n", build, h->name, h->total_runnable[1], h->total_spurious[1],
               h->total_runnable[2], h->total_spurious[2], h->total_runnable[0], h->total_spurious[0]);
        for (unsigned k = 0; k < 3; k++) { runnable[k] += h->total_runnable[k]; spurious[k] += h->total_spurious[k]; }
    }
    unsigned long total = runnable[0] + runnable[1] + runnable[2], wasted = spurious[0] + spurious[1] + spurious[2];
    printf("fx-pollherd storm %s: global wakes (net_fd_changed) sends=%lu receives=%lu other=%lu\n", build,
           herd_global[1], herd_global[2], herd_global[0]);
    printf("fx-pollherd storm %s: pollers made runnable=%lu of_which_with_nothing_ready=%lu needed=%lu\n", build,
           total, wasted, total - wasted);
    printf("fx-pollherd storm %s: per channel send: pollers_made_runnable=%.3f with_nothing_ready=%.3f\n", build,
           (double)total / sends, (double)wasted / sends);
    printf("fx-pollherd storm %s: per round: desktop=%.3f native-program=%.3f idle-native-program=%.3f, needed 2.000 1.000 0.000\n",
           build, (double)(desktop.total_runnable[0] + desktop.total_runnable[1] + desktop.total_runnable[2]) / HERD_ROUNDS,
           (double)(native.total_runnable[0] + native.total_runnable[1] + native.total_runnable[2]) / HERD_ROUNDS,
           (double)(idle.total_runnable[0] + idle.total_runnable[1] + idle.total_runnable[2]) / HERD_ROUNDS);
#ifndef POLLHERD_BASELINE
    /* The three needed wakes of a round remain and nothing else: no global
     * wake, no poller woken with nothing ready, the idle poller never. */
    CHECK(!herd_global[0] && !herd_global[1] && !herd_global[2] && !wasted);
    CHECK(total == 3 * HERD_ROUNDS && desktop.total_runnable[1] == 2 * HERD_ROUNDS &&
          native.total_runnable[1] == HERD_ROUNDS && !idle.total_runnable[0] && !idle.total_runnable[1] && !idle.total_runnable[2]);
    puts("PASS fx-pollherd storm: no global wake, no poller woken with nothing ready; desktop twice and the native program once per round");
#endif
    herd_end();
    wk_teardown();
}
