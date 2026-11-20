/* fx-gap61 w32r3: production call-105 mailslots (channel_mailslot.inc) on the
 * process/desktop RAM fixture: name registry, message boundaries, maximum
 * size, read timeouts, GetMailslotInfo fields, close semantics, bounds, poll,
 * interruption, cancellation and reclamation.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_DESKTOP_HOST_MAIN mailslot_desktop_fixture_main
#include "desktop_test.c"
#define REC BUFFER
#define NAME (BUFFER + 512)
#define DATA (BUFFER + 1024)
static uint32_t big_base; /* 4 mapped pages in each process */
#define BIG big_base
static struct proc_thread *server_thread, *client_thread;
static struct process *server, *client;

static int mc(struct process *p, struct ciuki_mailslot_args *a)
{
    struct task *back = g_current; enum task_state state = back->state;
    desktop_select(p == server ? server_thread : client_thread);
    a->version = CIUKI_MAILSLOT_VERSION; a->size = sizeof(*a);
    CHECK(!ua_write(p->memory, REC, a, sizeof(*a)));
    struct trap_frame f = { .eax = CIUKI_SYS_MAILSLOT, .ebx = REC };
    int r = desktop_syscall(&f);
    CHECK(!ua_read(p->memory, a, REC, sizeof(*a)));
    g_current = back; back->state = state;
    return r;
}
static struct ciuki_mailslot_args named(struct process *p, unsigned action, const char *name)
{
    CHECK(!ua_write(p->memory, NAME, name, strlen(name)));
    return (struct ciuki_mailslot_args){ .action = action, .name = NAME, .name_bytes = (uint32_t)strlen(name) };
}
static int ms_create(struct process *p, const char *name, uint32_t max, uint32_t timeout, uint32_t mode, int32_t *fd)
{
    struct ciuki_mailslot_args a = named(p, CIUKI_MAILSLOT_CREATE, name);
    a.max_message = max; a.timeout = timeout; a.mode = mode;
    int r = mc(p, &a); if (!r) *fd = a.fd; return r;
}
static int ms_open(struct process *p, const char *name, uint32_t mode, int32_t *fd)
{
    struct ciuki_mailslot_args a = named(p, CIUKI_MAILSLOT_OPEN, name); a.mode = mode;
    int r = mc(p, &a); if (!r) *fd = a.fd; return r;
}
static int ms_info(struct process *p, int32_t fd, struct ciuki_mailslot_args *out)
{
    struct ciuki_mailslot_args a = { .action = CIUKI_MAILSLOT_INFO, .fd = fd };
    int r = mc(p, &a); if (out) *out = a; return r;
}
static int ms_write(struct process *p, int32_t fd, const void *data, uint32_t bytes)
{
    uint32_t at = bytes > 2048 ? BIG : DATA;
    if (bytes) CHECK(!ua_write(p->memory, at, data, bytes));
    struct ciuki_mailslot_args a = { .action = CIUKI_MAILSLOT_WRITE, .fd = fd, .buffer = at, .bytes = bytes };
    int r = mc(p, &a); if (!r) CHECK(a.result == bytes); return r;
}
static int ms_read(struct process *p, int32_t fd, uint32_t bytes, uint32_t mode, struct ciuki_mailslot_args *out)
{
    struct ciuki_mailslot_args a = { .action = CIUKI_MAILSLOT_READ, .fd = fd, .buffer = bytes > 2048 ? BIG : DATA, .bytes = bytes, .mode = mode };
    int r = mc(p, &a); if (out) *out = a; return r;
}
static void expect_read(struct process *p, int32_t fd, uint32_t bytes, const char *want)
{
    struct ciuki_mailslot_args a; CHECK(!ms_read(p, fd, bytes, 0, &a));
    char got[64] = { 0 }; CHECK(a.result == strlen(want) && a.result < sizeof(got));
    if (a.result) CHECK(!ua_read(p->memory, got, DATA, a.result));
    CHECK(!memcmp(got, want, a.result));
}
static void expect_info(struct process *p, int32_t fd, uint32_t max, uint32_t next, uint32_t count, uint32_t timeout)
{
    struct ciuki_mailslot_args a; CHECK(!ms_info(p, fd, &a));
    CHECK(a.max_message == max && a.next_size == next && a.count == count && a.timeout == timeout);
}

static int32_t hook_fd, hook_second;
static void hook_write_hello(void)
{
    on_schedule = 0;
    CHECK(!ms_write(client, hook_fd, "late", 4));
}
static void hook_cancel(void)
{
    on_schedule = 0;
    struct ciuki_mailslot_args a = { .action = CIUKI_MAILSLOT_CANCEL, .fd = hook_fd };
    CHECK(!mc(server, &a) && a.cancel);
}

static void mailslot_registry(void)
{
    int32_t s, c, c2, x;
    unsigned pages = desktop_objects.pages;
    CHECK(!ms_create(server, "Test\\Slot", 0, CIUKI_MAILSLOT_WAIT_FOREVER, 0, &s));
    CHECK(desktop_fcntl(server, s, F_GETFD, 0) == 0 && desktop_fcntl(server, s, F_GETFL, 0) == O_RDONLY);
    CHECK(ms_create(client, "test\\slot", 0, 0, 0, &x) == -EEXIST);               /* names are global and case-insensitive */
    CHECK(ms_create(server, "x", 0, 0, 0x8000, &x) == -EINVAL);
    char longname[CIUKI_MAILSLOT_NAME_MAX + 2]; memset(longname, 'a', sizeof(longname) - 1); longname[sizeof(longname) - 1] = 0;
    CHECK(ms_create(server, longname, 0, 0, 0, &x) == -ENAMETOOLONG);
    longname[CIUKI_MAILSLOT_NAME_MAX] = 0; CHECK(!ms_create(server, longname, 0, 0, CIUKI_MAILSLOT_CLOEXEC, &x));
    CHECK(desktop_fcntl(server, x, F_GETFD, 0) == FD_CLOEXEC); CHECK(!desktop_close(server, x));
    struct ciuki_mailslot_args a = named(server, CIUKI_MAILSLOT_CREATE, ""); CHECK(mc(server, &a) == -EINVAL);
    CHECK(ms_open(client, "absent", 0, &c) == -ENOENT);
    CHECK(!ms_open(client, "TEST\\SLOT", 0, &c));
    CHECK(desktop_fcntl(client, c, F_GETFL, 0) == O_WRONLY);
    CHECK(!ms_open(client, "test\\slot", CIUKI_MAILSLOT_CLOEXEC, &c2));            /* any number of writers */
    CHECK(desktop_fcntl(client, c2, F_GETFD, 0) == FD_CLOEXEC);
    /* Direction: only the server reads, only clients write (Wine: STATUS_INVALID_PARAMETER). */
    CHECK(ms_write(server, s, "x", 1) == -EINVAL && ms_read(client, c, 8, 0, 0) == -EINVAL);
    CHECK(ms_info(client, c, 0) == -EINVAL);

    /* An empty mailslot: GetMailslotInfo reports MAILSLOT_NO_MESSAGE. */
    expect_info(server, s, 0, CIUKI_MAILSLOT_NO_MESSAGE, 0, CIUKI_MAILSLOT_WAIT_FOREVER);
    CHECK(channel_poll_events(desktop_fd(server, s)) == 0 && channel_poll_events(desktop_fd(client, c)) == POLLOUT);

    /* Message boundaries: every write is one message, in order, zero length included. */
    CHECK(!ms_write(client, c, "hello", 5)); CHECK(!ms_write(client, c2, "", 0)); CHECK(!ms_write(client, c, "world!", 6));
    expect_info(server, s, 0, 5, 3, CIUKI_MAILSLOT_WAIT_FOREVER);
    CHECK(channel_poll_events(desktop_fd(server, s)) == POLLIN);
    CHECK(desktop_objects.pages == pages + 2);                                      /* one page per non-empty message */
    struct ciuki_mailslot_args r;
    CHECK(ms_read(server, s, 4, 0, &r) == -EMSGSIZE && r.next_size == 5 && !r.result);   /* too small: stays queued */
    expect_info(server, s, 0, 5, 3, CIUKI_MAILSLOT_WAIT_FOREVER);
    expect_read(server, s, 5, "hello");                                             /* exactly its size */
    expect_info(server, s, 0, 0, 2, CIUKI_MAILSLOT_WAIT_FOREVER);
    expect_read(server, s, 0, "");                                                  /* the empty message */
    expect_read(server, s, 64, "world!");
    CHECK(desktop_objects.pages == pages);
    expect_info(server, s, 0, CIUKI_MAILSLOT_NO_MESSAGE, 0, CIUKI_MAILSLOT_WAIT_FOREVER);

    /* Read timeout: 0 returns at once, N waits N ms, SetMailslotInfo changes it. */
    struct ciuki_mailslot_args t = { .action = CIUKI_MAILSLOT_SET_TIMEOUT, .fd = s, .timeout = 0 };
    CHECK(!mc(server, &t)); expect_info(server, s, 0, CIUKI_MAILSLOT_NO_MESSAGE, 0, 0);
    uint64_t start = g_ticks; CHECK(ms_read(server, s, 8, 0, 0) == -ETIMEDOUT && g_ticks - start < 5);
    t.timeout = 20; CHECK(!mc(server, &t));
    start = g_ticks; CHECK(ms_read(server, s, 8, 0, 0) == -ETIMEDOUT && g_ticks >= start + 20);
    t.timeout = CIUKI_MAILSLOT_WAIT_FOREVER; CHECK(!mc(server, &t));
    CHECK(ms_read(server, s, 8, CIUKI_MAILSLOT_NOWAIT, 0) == -EAGAIN);
    t.fd = c; CHECK(mc(client, &t) == -EINVAL);
    /* MAILSLOT_WAIT_FOREVER: a writer in another thread ends the wait. */
    hook_fd = c; on_schedule = hook_write_hello;
    expect_read(server, s, 8, "late");
    CHECK(!on_schedule);

    /* The maximum message size of the mailslot. */
    CHECK(!ms_create(server, "small", 8, 0, 0, &x));
    CHECK(!ms_open(client, "small", 0, &hook_second));
    CHECK(ms_write(client, hook_second, "123456789", 9) == -EINVAL);
    CHECK(!ms_write(client, hook_second, "12345678", 8));
    expect_info(server, x, 8, 8, 1, 0);
    expect_read(server, x, 8, "12345678");
    CHECK(!desktop_close(client, hook_second)); CHECK(!desktop_close(server, x));
    /* No limit means up to CIUKI_MAILSLOT_MESSAGE_MAX bytes: multi-page messages round-trip. */
    static uint8_t big[4 * 4096], back[4 * 4096];
    const uint32_t span = 3 * 4096 + 7;
    for (unsigned i = 0; i < sizeof(big); i++) big[i] = (uint8_t)(i * 13 + 5);
    CHECK(!ms_write(client, c, big, span));
    CHECK(desktop_objects.pages == pages + 4);
    CHECK(ms_read(server, s, 2049, 0, &r) == -EMSGSIZE && r.next_size == span);
    struct ciuki_mailslot_args rb; CHECK(!ms_read(server, s, span, 0, &rb) && rb.result == span);
    CHECK(!ua_read(server->memory, back, BIG, span) && !memcmp(back, big, span));
    struct ciuki_mailslot_args over = { .action = CIUKI_MAILSLOT_WRITE, .fd = c, .buffer = BIG, .bytes = CIUKI_MAILSLOT_MESSAGE_MAX + 1 };
    CHECK(mc(client, &over) == -EINVAL);                                            /* never reads the buffer */

    /* Bounds: queued messages, queued pages, mailslot names. */
    for (unsigned i = 0; i < CIUKI_MAILSLOT_QUEUE_MAX; i++) CHECK(!ms_write(client, c, "", 0));
    CHECK(ms_write(client, c, "x", 1) == -ENOSPC && channel_poll_events(desktop_fd(client, c)) == 0);
    for (unsigned i = 0; i < CIUKI_MAILSLOT_QUEUE_MAX; i++) CHECK(!ms_read(server, s, 0, 0, 0));
    CHECK(channel_poll_events(desktop_fd(client, c)) == POLLOUT);
    for (unsigned i = 0; i < CIUKI_MAILSLOT_PAGES_MAX / 4; i++) CHECK(!ms_write(client, c, big, 4 * 4096));
    CHECK(ms_write(client, c, "x", 1) == -ENOSPC);
    for (unsigned i = 0; i < CIUKI_MAILSLOT_PAGES_MAX / 4; i++) CHECK(!ms_read(server, s, 4 * 4096, 0, 0));
    CHECK(desktop_objects.pages == pages);
    int32_t extra[CIUKI_MAILSLOTS_MAX]; unsigned made = 0; int e = 0;
    for (; made < CIUKI_MAILSLOTS_MAX && !e; made++) { char n[16]; snprintf(n, sizeof(n), "bulk%u", made); e = ms_create(server, n, 0, 0, 0, &extra[made]); if (e) break; }
    CHECK(e == -ENOSPC && made == CIUKI_MAILSLOTS_MAX - 1);                         /* "Test\Slot" is one of the 64 */
    for (unsigned i = 0; i < made; i++) CHECK(!desktop_close(server, extra[i]));

    /* Closing the server ends the mailslot: the name goes with its queued messages; writers fail. */
    CHECK(!ms_write(client, c, "pending", 7)); CHECK(!ms_write(client, c2, "more", 4));
    CHECK(desktop_objects.pages == pages + 2);
    CHECK(!desktop_close(server, s));
    CHECK(desktop_objects.pages == pages);
    CHECK(ms_write(client, c, "dead", 4) == -ENOENT && (channel_poll_events(desktop_fd(client, c)) & POLLHUP));
    CHECK(ms_open(client, "test\\slot", 0, &x) == -ENOENT);
    CHECK(!ms_create(server, "Test\\Slot", 0, 0, 0, &s));                            /* the name is free again */
    expect_info(server, s, 0, CIUKI_MAILSLOT_NO_MESSAGE, 0, 0);
    CHECK(ms_write(client, c, "dead", 4) == -ENOENT);                               /* a writer of the old mailslot stays dead */
    CHECK(!desktop_close(client, c)); CHECK(!desktop_close(client, c2)); CHECK(!desktop_close(server, s));
    CHECK(desktop_objects.pages == pages);
    puts("PASS mailslot registry: names, message boundaries, maximum size, read timeouts, info, bounds, close semantics, poll");
}

static void mailslot_security(void)
{
    /* Ends are bound to their opener's subject; names are global (one
     * \\.\mailslot namespace); records and descriptors are validated. */
    int32_t s, c, x;
    CHECK(!ms_create(server, "secure", 0, 0, 0, &s));
    CHECK(!ms_open(client, "secure", 0, &c));
    CHECK(ms_create(client, "SECURE", 0, 0, 0, &x) == -EEXIST);
    struct ciuki_mailslot_args bad = { .action = 99, .fd = s }; CHECK(mc(server, &bad) == -EINVAL);
    bad = (struct ciuki_mailslot_args){ .action = CIUKI_MAILSLOT_INFO, .fd = s };
    bad.version = 2; bad.size = sizeof(bad); CHECK(!ua_write(server->memory, REC, &bad, sizeof(bad)));
    struct trap_frame g = { .eax = CIUKI_SYS_MAILSLOT, .ebx = REC }; desktop_select(server_thread); CHECK(desktop_syscall(&g) == -EINVAL);
    bad.version = CIUKI_MAILSLOT_VERSION; bad.size = sizeof(bad) - 4; CHECK(!ua_write(server->memory, REC, &bad, sizeof(bad)));
    CHECK(desktop_syscall(&g) == -EINVAL);
    g.ebx = 0; CHECK(desktop_syscall(&g) == -EFAULT);
    CHECK(ms_info(server, 77, 0) == -EBADF);
    /* An anonymous pipe and a named pipe end are not mailslots. */
    int32_t fds[2]; CHECK(!channel_pipe_pair(server, fds));
    CHECK(ms_info(server, fds[0], 0) == -EBADF && ms_read(server, fds[0], 4, 0, 0) == -EBADF);
    CHECK(!desktop_close(server, fds[0])); CHECK(!desktop_close(server, fds[1]));
    /* A plain read()/write() on a mailslot end is one message (POSIX callers). */
    struct trap_frame w = { .eax = CIUKI_SYS_WRITE, .ebx = (uint32_t)c, .ecx = DATA, .edx = 3 };
    CHECK(!ua_write(client->memory, DATA, "abc", 3)); desktop_select(client_thread); CHECK(desktop_fd_syscall(&w) && w.eax == 3);
    struct trap_frame rd = { .eax = CIUKI_SYS_READ, .ebx = (uint32_t)s, .ecx = DATA + 100, .edx = 16 };
    desktop_select(server_thread); CHECK(desktop_fd_syscall(&rd) && rd.eax == 3);
    char got[3]; CHECK(!ua_read(server->memory, got, DATA + 100, 3) && !memcmp(got, "abc", 3));
    CHECK(!desktop_close(client, c)); CHECK(!desktop_close(server, s));
    puts("PASS mailslot security: names, end direction, record validation, descriptor kinds, plain read/write");
}

static void mailslot_waits(void)
{
    int32_t s, c;
    CHECK(!ms_create(server, "wait", 0, CIUKI_MAILSLOT_WAIT_FOREVER, 0, &s));
    CHECK(!ms_open(client, "wait", 0, &c));
    /* A blocked read is interrupted cleanly. */
    on_schedule = desktop_interrupt_wait;
    CHECK(ms_read(server, s, 8, 0, 0) == -EINTR); server_thread->interrupted = false;
    CHECK(!server_thread->operation && !server_thread->cleanup);
    /* CancelIo/CloseHandle: a cancel ends a blocked read as aborted. */
    hook_fd = s; on_schedule = hook_cancel;
    CHECK(ms_read(server, s, 8, 0, 0) == -ECANCELED);
    CHECK(!server_thread->operation && !server_thread->cleanup);
    struct ciuki_mailslot_args i; CHECK(!ms_info(server, s, &i) && i.cancel);
    CHECK(ms_read(server, s, 8, CIUKI_MAILSLOT_NOWAIT, 0) == -EAGAIN);               /* later reads are not cancelled */
    CHECK(!desktop_close(client, c)); CHECK(!desktop_close(server, s));
    /* Allocation failures leave nothing behind. */
    unsigned heap = heap_blocks, pages = pages_used;
    for (int fail = 0; fail < 12; fail++) {
        alloc_fail = fail; int e = ms_create(server, "oom", 0, 0, 0, &s); alloc_fail = -1;
        if (!e) {
            int32_t w; alloc_fail = fail; int e2 = ms_open(client, "oom", 0, &w); alloc_fail = -1;
            if (!e2) {
                alloc_fail = fail; int e3 = ms_write(client, w, "data", 4); alloc_fail = -1;
                CHECK(!e3 || e3 == -ENOMEM);
                CHECK(!desktop_close(client, w));
            } else CHECK(e2 == -ENOMEM || e2 == -ENFILE);
            CHECK(!desktop_close(server, s));
        } else CHECK(e == -ENOMEM || e == -ENFILE);
        CHECK(heap_blocks == heap && pages_used == pages && !desktop_objects.channels);
    }
    puts("PASS mailslot waits: interruption, cancellation, allocation failures");
}

int main(void)
{
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram); controller.state = T_RUNNING; g_current = &controller; proc_init();
    server_thread = make_process(proc_supervisor(), &server);
    client_thread = make_process(proc_supervisor(), &client);
    for (unsigned i = 0; i < 2; i++) {
        struct process *p = i ? client : server;
        struct ciuki_mmap_args m = map_args(4 * PAGE_SIZE, PROT_READ | PROT_WRITE);
        int32_t at = ua_mmap(p->memory, &m); CHECK(at > 0 && (!big_base || (uint32_t)at == big_base)); big_base = (uint32_t)at;
        static uint8_t zero[4 * PAGE_SIZE]; CHECK(!ua_write(p->memory, big_base, zero, sizeof(zero)));
    }
    unsigned heap = heap_blocks, pages = pages_used;
    desktop_select(server_thread);
    mailslot_registry(); desktop_select(server_thread);
    mailslot_security(); desktop_select(server_thread);
    mailslot_waits();
    CHECK(heap_blocks == heap && pages_used == pages);
    desktop_clean(client); desktop_clean(server);
    CHECK(!pages_used && !g_user_mappings && heap_blocks == 1); free(ram);
    return 0;
}
