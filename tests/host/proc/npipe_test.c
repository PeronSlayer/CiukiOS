/* fx-bc-ax8 round 4: production call-102 named pipes (channel_npipe.inc) on
 * the process/desktop RAM fixture: name registry, instances, byte and
 * message modes, streaming, listen/disconnect/close states, WaitNamedPipe,
 * peek, cancel, interruption, poll and reclamation.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_DESKTOP_HOST_MAIN npipe_desktop_fixture_main
#include "desktop_test.c"
#define REC BUFFER
#define NAME (BUFFER + 512)
#define DATA (BUFFER + 1024)
static uint32_t big_base; /* 4 mapped pages in each process */
#define BIG big_base
static struct proc_thread *server_thread, *client_thread;
static struct process *server, *client;
/* Calls as process p's thread, then returns to the caller's context (a
 * hook may run inside another thread's blocked call). */
static int npc(struct process *p, struct ciuki_npipe_args *a)
{
    struct task *back = g_current; enum task_state state = back->state;
    desktop_select(p == server ? server_thread : client_thread);
    a->version = CIUKI_NPIPE_VERSION; a->size = sizeof(*a);
    CHECK(!ua_write(p->memory, REC, a, sizeof(*a)));
    struct trap_frame f = { .eax = CIUKI_SYS_NPIPE, .ebx = REC };
    int r = desktop_syscall(&f);
    CHECK(!ua_read(p->memory, a, REC, sizeof(*a)));
    g_current = back; back->state = state;
    return r;
}
static struct ciuki_npipe_args named(struct process *p, unsigned action, const char *name)
{
    CHECK(!ua_write(p->memory, NAME, name, strlen(name)));
    return (struct ciuki_npipe_args){ .action = action, .name = NAME, .name_bytes = (uint32_t)strlen(name) };
}
static int create(struct process *p, const char *name, uint32_t mode, uint32_t max, uint32_t out, uint32_t in, int32_t *fd)
{
    struct ciuki_npipe_args a = named(p, CIUKI_NPIPE_CREATE, name);
    a.mode = mode; a.instances = max; a.out_quota = out; a.in_quota = in;
    int r = npc(p, &a); if (!r) *fd = a.fd; return r;
}
static int open_pipe(struct process *p, const char *name, uint32_t mode, int32_t *fd)
{
    struct ciuki_npipe_args a = named(p, CIUKI_NPIPE_OPEN, name); a.mode = mode;
    int r = npc(p, &a); if (!r) *fd = a.fd; return r;
}
static int fd_call(struct process *p, unsigned action, int32_t fd, uint32_t mode, struct ciuki_npipe_args *out)
{
    struct ciuki_npipe_args a = { .action = action, .fd = fd, .mode = mode };
    if (out) { a.buffer = out->buffer; a.bytes = out->bytes; a.cancel = out->cancel; }
    int r = npc(p, &a); if (out) *out = a; return r;
}
static int xfer(struct process *p, int32_t fd, bool write, const void *data, uint32_t bytes, struct ciuki_npipe_args *out)
{
    if (write && bytes) CHECK(!ua_write(p->memory, bytes > 2048 ? BIG : DATA, data, bytes));
    struct ciuki_npipe_args a = { .action = write ? CIUKI_NPIPE_WRITE : CIUKI_NPIPE_READ, .fd = fd,
        .buffer = bytes > 2048 ? BIG : DATA, .bytes = bytes };
    int r = npc(p, &a); if (out) *out = a; return r;
}
static void expect_read(struct process *p, int32_t fd, uint32_t bytes, const char *want, bool more)
{
    struct ciuki_npipe_args a; CHECK(!xfer(p, fd, false, 0, bytes, &a));
    char got[64] = { 0 }; CHECK(a.result == strlen(want) && a.result < sizeof(got));
    if (a.result) CHECK(!ua_read(p->memory, got, DATA, a.result));
    CHECK(!memcmp(got, want, a.result) && !!(a.state & CIUKI_NPIPE_MORE) == more);
}
static void put(struct process *p, int32_t fd, const char *s)
{ struct ciuki_npipe_args a; CHECK(!xfer(p, fd, true, s, (uint32_t)strlen(s), &a) && a.result == strlen(s)); }
static int state_of(struct process *p, int32_t fd)
{ struct ciuki_npipe_args a; CHECK(!fd_call(p, CIUKI_NPIPE_INFO, fd, 0, &a)); return (int)a.state; }

static int32_t hook_fd, hook_result;
static char hook_name[32];
static void hook_open_client(void)
{
    on_schedule = 0;
    CHECK(!open_pipe(client, hook_name, CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND, &hook_fd));
}
static void hook_drain(void)
{
    on_schedule = 0;
    struct ciuki_npipe_args a; CHECK(!xfer(server, hook_fd, false, 0, 8192, &a));
    CHECK(a.result == 4096 && (a.state & CIUKI_NPIPE_MORE) && a.message == 6000 - 4096);
    uint8_t got[4096]; CHECK(!ua_read(server->memory, got, BIG, sizeof(got)));
    for (unsigned i = 0; i < sizeof(got); i++) CHECK(got[i] == (uint8_t)(i * 7));
}
static void hook_cancel(void)
{
    on_schedule = 0;
    struct ciuki_npipe_args a; CHECK(!fd_call(proc_current(), CIUKI_NPIPE_CANCEL, hook_fd, 0, &a));
    hook_result = (int32_t)a.cancel;
}

static void npipe_registry(void)
{
    int32_t s1, s2, s3, c1, c2, c3;
    const uint32_t duplex = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND;
    unsigned pages = desktop_objects.pages;
    CHECK(!create(server, "Test\\Pipe", duplex, 2, 100, 9000, &s1));
    CHECK(desktop_objects.pages == pages + 1 + 3); /* quotas 9000 inbound, 100 outbound */
    CHECK(desktop_fcntl(server, s1, F_GETFD, 0) == 0 && desktop_fcntl(server, s1, F_GETFL, 0) == O_RDWR);
    CHECK(create(server, "test\\pipe", duplex | CIUKI_NPIPE_FIRST, 2, 0, 0, &s3) == -EACCES);
    CHECK(create(server, "test\\pipe", CIUKI_NPIPE_INBOUND, 2, 0, 0, &s3) == -EACCES);
    /* The first instance's maximum governs; the type is per instance (Wine pipe.c). */
    CHECK(!create(server, "TEST\\PIPE", duplex | CIUKI_NPIPE_MESSAGE | CIUKI_NPIPE_CLOEXEC, 3, 0, 0, &s2));
    CHECK(desktop_fcntl(server, s2, F_GETFD, 0) == FD_CLOEXEC);
    CHECK(create(server, "test\\pipe", duplex, 2, 0, 0, &s3) == -EBUSY);
    CHECK(create(server, "x", duplex, 0, 0, 0, &s3) == -EINVAL);
    CHECK(create(server, "x", duplex, 256, 0, 0, &s3) == -EINVAL);
    CHECK(create(server, "x", 0, 1, 0, 0, &s3) == -EINVAL);
    CHECK(create(server, "x", duplex | CIUKI_NPIPE_READ_MESSAGE, 1, 0, 0, &s3) == -EINVAL);
    char longname[CIUKI_NPIPE_NAME_MAX + 2]; memset(longname, 'a', sizeof(longname) - 1); longname[sizeof(longname) - 1] = 0;
    CHECK(create(server, longname, duplex, 1, 0, 0, &s3) == -ENAMETOOLONG);
    longname[CIUKI_NPIPE_NAME_MAX] = 0; CHECK(!create(server, longname, duplex, 1, 0, 0, &s3)); CHECK(!desktop_close(server, s3));
    struct ciuki_npipe_args a = named(server, CIUKI_NPIPE_CREATE, ""); a.mode = duplex; a.instances = 1;
    CHECK(npc(server, &a) == -EINVAL);
    struct ciuki_npipe_args w = named(client, CIUKI_NPIPE_WAIT, "absent"); CHECK(npc(client, &w) == -ENOENT);
    w = named(client, CIUKI_NPIPE_WAIT, "TEST\\pipe"); CHECK(!npc(client, &w));
    CHECK(open_pipe(client, "absent", duplex, &c1) == -ENOENT);
    CHECK(!open_pipe(client, "tEsT\\PiPe", duplex, &c1));
    CHECK(state_of(server, s1) == CIUKI_NPIPE_CONNECTED || state_of(server, s2) == CIUKI_NPIPE_CONNECTED);
    int32_t first = state_of(server, s1) == CIUKI_NPIPE_CONNECTED ? s1 : s2, second = first == s1 ? s2 : s1;
    CHECK(first == s1);                               /* the instance listening longest */
    CHECK(!open_pipe(client, "test\\pipe", CIUKI_NPIPE_OUTBOUND, &c2));
    CHECK(desktop_fcntl(client, c2, F_GETFL, 0) == O_RDONLY);
    CHECK(open_pipe(client, "test\\pipe", duplex, &c3) == -EBUSY);
    w = named(client, CIUKI_NPIPE_WAIT, "test\\pipe"); w.timeout = 5; uint64_t start = g_ticks;
    CHECK(npc(client, &w) == -ETIMEDOUT && g_ticks >= start + 5);
    w.timeout = 0; start = g_ticks; CHECK(npc(client, &w) == -ETIMEDOUT && g_ticks >= start + 50); /* default 50 ms */
    struct ciuki_npipe_args info; CHECK(!fd_call(server, CIUKI_NPIPE_INFO, s1, 0, &info));
    CHECK(info.instances == 2 && info.result == 2 && info.out_quota == 100 && info.in_quota == 9000 && info.timeout == 50 &&
          (info.mode & CIUKI_NPIPE_SERVER) && (info.mode & duplex) == duplex && !(info.mode & CIUKI_NPIPE_MESSAGE));
    CHECK(!fd_call(client, CIUKI_NPIPE_INFO, c1, 0, &info) && !(info.mode & CIUKI_NPIPE_SERVER));
    /* Byte pipe data both ways, peek, listen on a connected instance. */
    CHECK(fd_call(server, CIUKI_NPIPE_LISTEN, first, 0, 0) == -EISCONN);
    put(client, c1, "0123456789");
    struct ciuki_npipe_args pk = { .buffer = DATA, .bytes = 4 };
    CHECK(!fd_call(server, CIUKI_NPIPE_PEEK, first, 0, &pk) && pk.result == 4 && pk.available == 10 && !pk.message);
    expect_read(server, first, 4, "0123", false); expect_read(server, first, 100, "456789", false);
    put(server, first, "pong"); expect_read(client, c1, 100, "pong", false);
    CHECK(xfer(client, c2, true, "x", 1, 0) == -EBADF);               /* opened for reading only */
    /* Native read()/write() on the ends. */
    CHECK(!ua_write(client->memory, DATA, "abc", 3));
    struct trap_frame f = { .eax = CIUKI_SYS_WRITE, .ebx = (uint32_t)c1, .ecx = DATA, .edx = 3 };
    desktop_select(client_thread); CHECK(desktop_fd_syscall(&f) && f.eax == 3);
    f = (struct trap_frame){ .eax = CIUKI_SYS_FSTAT, .ebx = (uint32_t)first, .ecx = DATA };
    desktop_select(server_thread); CHECK(desktop_fd_syscall(&f) && !f.eax);
    struct ciuki_stat st; CHECK(!ua_read(server->memory, &st, DATA, sizeof(st)) && (st.st_mode & 0170000) == 0010000);
    expect_read(server, first, 100, "abc", false);
    /* Poll readiness. */
    CHECK(channel_poll_events(desktop_fd(server, first)) == POLLOUT);
    put(client, c1, "z"); CHECK(channel_poll_events(desktop_fd(server, first)) == (POLLIN | POLLOUT));
    CHECK(!channel_poll_events(desktop_fd(server, second)) || state_of(server, second) == CIUKI_NPIPE_CONNECTED);
    /* The client closes: its data stays readable, then a broken pipe. */
    CHECK(!desktop_close(client, c1));
    CHECK(state_of(server, first) == CIUKI_NPIPE_CLOSING);
    CHECK(channel_poll_events(desktop_fd(server, first)) & POLLHUP);
    expect_read(server, first, 100, "z", false);
    CHECK(xfer(server, first, false, 0, 10, 0) == -EPIPE && xfer(server, first, true, "q", 1, 0) == -EPIPE);
    CHECK(fd_call(server, CIUKI_NPIPE_LISTEN, first, 0, 0) == -EPIPE);   /* ERROR_NO_DATA until disconnected */
    CHECK(!fd_call(server, CIUKI_NPIPE_DISCONNECT, first, 0, 0));
    CHECK(fd_call(server, CIUKI_NPIPE_DISCONNECT, first, 0, 0) == -ENOTCONN);
    CHECK(xfer(server, first, false, 0, 10, 0) == -ENOTCONN && channel_poll_events(desktop_fd(server, first)) == (POLLHUP | POLLERR));
    CHECK(open_pipe(client, "test\\pipe", duplex, &c3) == -EBUSY);   /* disconnected is not listening */
    /* A blocking listen returns when a client arrives. */
    strcpy(hook_name, "TEST\\PIPE"); on_schedule = hook_open_client;
    CHECK(!fd_call(server, CIUKI_NPIPE_LISTEN, first, 0, 0));
    CHECK(state_of(server, first) == CIUKI_NPIPE_CONNECTED && !server_thread->operation && !server_thread->cleanup);
    c1 = hook_fd;
    CHECK(state_of(server, second) == CIUKI_NPIPE_CONNECTED);
    /* The server closes with data buffered for the client. */
    put(server, first, "bye");
    CHECK(!desktop_close(server, first));
    CHECK(state_of(client, c1) == CIUKI_NPIPE_CLOSING);
    expect_read(client, c1, 10, "bye", false);
    CHECK(xfer(client, c1, false, 0, 10, 0) == -EPIPE && xfer(client, c1, true, "x", 1, 0) == -EPIPE);
    f = (struct trap_frame){ .eax = CIUKI_SYS_READ, .ebx = (uint32_t)c1, .ecx = DATA, .edx = 4 };
    desktop_select(client_thread); CHECK(desktop_fd_syscall(&f) && f.eax == 0);   /* POSIX end of file */
    CHECK(!fd_call(client, CIUKI_NPIPE_INFO, c1, 0, &info) && !info.result && info.instances == 0); /* its instance left the name */
    CHECK(!desktop_close(client, c1)); CHECK(!desktop_close(client, c2));
    CHECK(!desktop_close(server, second));
    w = named(client, CIUKI_NPIPE_WAIT, "test\\pipe"); CHECK(npc(client, &w) == -ENOENT);
    CHECK(open_pipe(client, "test\\pipe", duplex, &c1) == -ENOENT);
    CHECK(desktop_objects.pages == pages && !desktop_objects.channels);
    puts("PASS npipe registry: instances, quotas, case, WaitNamedPipe, byte data, peek, poll, close/disconnect/listen states");
}

static void npipe_messages(void)
{
    const uint32_t duplex = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND;
    int32_t s, c;
    CHECK(!create(server, "msg", duplex | CIUKI_NPIPE_MESSAGE | CIUKI_NPIPE_READ_MESSAGE, 255, 4096, 4096, &s));
    CHECK(!open_pipe(client, "MSG", duplex, &c));
    struct ciuki_npipe_args info; CHECK(!fd_call(client, CIUKI_NPIPE_INFO, c, 0, &info));
    CHECK(!(info.mode & CIUKI_NPIPE_READ_MESSAGE) && (info.mode & CIUKI_NPIPE_MESSAGE) && info.instances == 255);
    CHECK(fd_call(client, CIUKI_NPIPE_SET_STATE, c, CIUKI_NPIPE_READ_MESSAGE | 0x400, 0) == -EINVAL);
    CHECK(!fd_call(client, CIUKI_NPIPE_SET_STATE, c, CIUKI_NPIPE_READ_MESSAGE, 0));
    put(client, c, "hello"); put(client, c, ""); put(client, c, "world!");
    struct ciuki_npipe_args pk = { .buffer = DATA, .bytes = 64 };
    CHECK(!fd_call(server, CIUKI_NPIPE_PEEK, s, 0, &pk) && pk.result == 5 && pk.available == 11 && !pk.message);
    pk.bytes = 2; CHECK(!fd_call(server, CIUKI_NPIPE_PEEK, s, 0, &pk) && pk.result == 2 && pk.message == 3 && (pk.state & CIUKI_NPIPE_MORE));
    struct ciuki_npipe_args zero; CHECK(!xfer(server, s, false, 0, 0, &zero) && !zero.result && zero.message == 5 && (zero.state & CIUKI_NPIPE_MORE));
    expect_read(server, s, 3, "hel", true); expect_read(server, s, 10, "lo", false);
    expect_read(server, s, 10, "", false); expect_read(server, s, 10, "world!", false);
    /* Byte-read mode on a message pipe crosses message boundaries. */
    put(client, c, "ab"); put(client, c, ""); put(client, c, "cd");
    CHECK(!fd_call(server, CIUKI_NPIPE_SET_STATE, s, 0, 0));
    expect_read(server, s, 100, "abcd", false);
    CHECK(!fd_call(server, CIUKI_NPIPE_SET_STATE, s, CIUKI_NPIPE_READ_MESSAGE, 0));
    /* Messages larger than the 4 KiB ring stream through it. */
    uint8_t big[6000]; for (unsigned i = 0; i < sizeof(big); i++) big[i] = (uint8_t)(i * 7);
    hook_fd = s; on_schedule = hook_drain;
    struct ciuki_npipe_args a; CHECK(!xfer(client, c, true, big, sizeof(big), &a) && a.result == sizeof(big));
    CHECK(!client_thread->operation && !client_thread->cleanup);
    CHECK(!xfer(server, s, false, 0, 8192, &a) && a.result == 6000 - 4096 && !(a.state & CIUKI_NPIPE_MORE));
    uint8_t rest[6000 - 4096]; CHECK(!ua_read(server->memory, rest, BIG, sizeof(rest)));
    CHECK(!memcmp(rest, big + 4096, sizeof(rest)));
    /* Nonblocking message writes never leave half a message. */
    CHECK(!fd_call(client, CIUKI_NPIPE_SET_STATE, c, CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT, 0));
    CHECK(!xfer(client, c, true, big, 4000, &a) && a.result == 4000);
    CHECK(xfer(client, c, true, big, 200, 0) == -EAGAIN);
    struct ciuki_npipe_args got; CHECK(!xfer(server, s, false, 0, 8192, &got) && got.result == 4000);
    CHECK(!fd_call(server, CIUKI_NPIPE_SET_STATE, s, CIUKI_NPIPE_READ_MESSAGE | CIUKI_NPIPE_NOWAIT, 0));
    CHECK(xfer(server, s, false, 0, 10, 0) == -EAGAIN);
    /* Disconnection: the old client is cut off and never sees the next one. */
    put(server, s, "old");
    CHECK(!fd_call(server, CIUKI_NPIPE_DISCONNECT, s, 0, 0));
    CHECK(state_of(client, c) == CIUKI_NPIPE_DISCONNECTED);
    CHECK(xfer(client, c, false, 0, 10, 0) == -ENOTCONN && xfer(client, c, true, "x", 1, 0) == -ENOTCONN);
    CHECK(fd_call(client, CIUKI_NPIPE_SET_STATE, c, 0, 0) == -ENOTCONN);
    CHECK(fd_call(client, CIUKI_NPIPE_DISCONNECT, c, 0, 0) == -ENOTTY && fd_call(client, CIUKI_NPIPE_LISTEN, c, 0, 0) == -ENOTTY);
    /* PIPE_NOWAIT ConnectNamedPipe: success once after a disconnection, then "listening". */
    CHECK(!fd_call(server, CIUKI_NPIPE_LISTEN, s, 0, 0));
    CHECK(fd_call(server, CIUKI_NPIPE_LISTEN, s, 0, 0) == -EAGAIN);
    CHECK(fd_call(server, CIUKI_NPIPE_DISCONNECT, s, 0, 0) == -EINPROGRESS);
    CHECK(xfer(server, s, false, 0, 1, 0) == -EINPROGRESS && xfer(server, s, true, "x", 1, 0) == -EINPROGRESS);
    int32_t c2; CHECK(!open_pipe(client, "msg", duplex, &c2));
    CHECK(fd_call(server, CIUKI_NPIPE_LISTEN, s, 0, 0) == -EISCONN);
    CHECK(!fd_call(client, CIUKI_NPIPE_SET_STATE, c2, CIUKI_NPIPE_NOWAIT, 0));
    CHECK(xfer(client, c2, false, 0, 10, 0) == -EAGAIN);              /* "old" was discarded */
    CHECK(!desktop_close(client, c));                                  /* the stale end leaves c2 alone */
    CHECK(state_of(server, s) == CIUKI_NPIPE_CONNECTED);
    CHECK(!desktop_close(client, c2)); CHECK(!desktop_close(server, s));
    CHECK(!desktop_objects.channels);
    puts("PASS npipe messages: boundaries, empty messages, partial reads, peek, byte reads, streaming, nowait, disconnection");
}

static void npipe_security(void)
{
    /* Ends are bound to their opener's subject and connection generation;
     * names are global (NT has one \Device\NamedPipe namespace). */
    const uint32_t duplex = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND;
    int32_t s, c, x;
    CHECK(!create(server, "secure", CIUKI_NPIPE_INBOUND, 1, 0, 0, &s));
    CHECK(open_pipe(client, "secure", duplex, &c) == -EACCES);           /* inbound: the client may not read */
    CHECK(open_pipe(client, "secure", CIUKI_NPIPE_INBOUND | 0x8000, &c) == -EINVAL);
    CHECK(!open_pipe(client, "secure", CIUKI_NPIPE_INBOUND, &c));
    CHECK(desktop_fcntl(client, c, F_GETFL, 0) == O_WRONLY);
    CHECK(xfer(server, s, true, "x", 1, 0) == -EBADF && xfer(client, c, false, 0, 1, 0) == -EBADF);
    put(client, c, "in"); expect_read(server, s, 10, "in", false);
    /* Anonymous pipes accept PEEK only. */
    int32_t fds[2]; CHECK(!channel_pipe_pair(server, fds));
    CHECK(fd_call(server, CIUKI_NPIPE_INFO, fds[0], 0, 0) == -ENOTTY);
    struct ciuki_npipe_args pk = { .buffer = DATA, .bytes = 8 };
    CHECK(!fd_call(server, CIUKI_NPIPE_PEEK, fds[0], 0, &pk) && !pk.result && !pk.available);
    CHECK(!ua_write(server->memory, DATA, "anon", 4));
    struct trap_frame f = { .eax = CIUKI_SYS_WRITE, .ebx = (uint32_t)fds[1], .ecx = DATA, .edx = 4 };
    desktop_select(server_thread); CHECK(desktop_fd_syscall(&f) && f.eax == 4);
    pk = (struct ciuki_npipe_args){ .buffer = DATA + 100, .bytes = 2 };
    CHECK(!fd_call(server, CIUKI_NPIPE_PEEK, fds[0], 0, &pk) && pk.result == 2 && pk.available == 4);
    char got[2]; CHECK(!ua_read(server->memory, got, DATA + 100, 2) && !memcmp(got, "an", 2));
    CHECK(!desktop_close(server, fds[1]));
    pk.bytes = 8; CHECK(!fd_call(server, CIUKI_NPIPE_PEEK, fds[0], 0, &pk) && pk.result == 4);
    CHECK(!desktop_close(server, fds[0]));
    CHECK(fd_call(server, CIUKI_NPIPE_INFO, 77, 0, 0) == -EBADF);
    struct ciuki_npipe_args bad = { .action = 99, .fd = s }; CHECK(npc(server, &bad) == -EINVAL);
    bad = (struct ciuki_npipe_args){ .action = CIUKI_NPIPE_INFO, .fd = s };
    bad.version = 2; bad.size = sizeof(bad); CHECK(!ua_write(server->memory, REC, &bad, sizeof(bad)));
    struct trap_frame g = { .eax = CIUKI_SYS_NPIPE, .ebx = REC }; CHECK(desktop_syscall(&g) == -EINVAL);
    g.ebx = 0; CHECK(desktop_syscall(&g) == -EFAULT);
    /* A second process may create instances of the same global name. */
    CHECK(create(client, "SECURE", CIUKI_NPIPE_INBOUND, 1, 0, 0, &x) == -EBUSY);
    CHECK(!desktop_close(client, c)); CHECK(!desktop_close(server, s));
    CHECK(!create(client, "SECURE", CIUKI_NPIPE_INBOUND, 1, 0, 0, &x)); CHECK(!desktop_close(client, x));
    puts("PASS npipe security: access directions, end binding, anonymous peek, record validation");
}

static void npipe_waits(void)
{
    const uint32_t duplex = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND;
    int32_t s, c;
    CHECK(!create(server, "wait", duplex, 1, 0, 0, &s));
    on_schedule = desktop_interrupt_wait;
    desktop_select(client_thread); CHECK(!open_pipe(client, "wait", duplex, &c));
    desktop_select(server_thread);
    CHECK(!desktop_close(client, c)); CHECK(!fd_call(server, CIUKI_NPIPE_DISCONNECT, s, 0, 0));
    CHECK(!fd_call(server, CIUKI_NPIPE_SET_STATE, s, 0, 0));
    struct ciuki_npipe_args l = { .action = CIUKI_NPIPE_LISTEN, .fd = s, .mode = CIUKI_NPIPE_NOWAIT };
    CHECK(npc(server, &l) == -EAGAIN && l.cancel);                    /* overlapped first attempt */
    on_schedule = desktop_interrupt_wait;
    CHECK(fd_call(server, CIUKI_NPIPE_LISTEN, s, 0, 0) == -EINTR);
    server_thread->interrupted = false; CHECK(!server_thread->operation && !server_thread->cleanup);
    /* CancelIo: a blocked call with the caller's generation is aborted. */
    hook_fd = s; on_schedule = hook_cancel;
    struct ciuki_npipe_args gen = { .cancel = l.cancel };
    CHECK(fd_call(server, CIUKI_NPIPE_LISTEN, s, 0, &gen) == -ECANCELED && (uint32_t)hook_result == l.cancel + 1);
    CHECK(!server_thread->operation && !server_thread->cleanup);
    strcpy(hook_name, "wait"); on_schedule = hook_open_client; c = -1;
    gen.cancel = (uint32_t)hook_result; CHECK(!fd_call(server, CIUKI_NPIPE_LISTEN, s, 0, &gen));
    c = hook_fd;
    /* A blocked reader and a blocked WaitNamedPipe are interrupted cleanly. */
    on_schedule = desktop_interrupt_wait; desktop_select(client_thread);
    CHECK(xfer(client, c, false, 0, 10, 0) == -EINTR); client_thread->interrupted = false;
    CHECK(!client_thread->operation && !client_thread->cleanup);
    hook_fd = c; on_schedule = hook_cancel;
    struct ciuki_npipe_args r = { .buffer = DATA, .bytes = 4 }; CHECK(!fd_call(client, CIUKI_NPIPE_INFO, c, 0, &r));
    r.buffer = DATA; r.bytes = 4; CHECK(fd_call(client, CIUKI_NPIPE_READ, c, 0, &r) == -ECANCELED);
    struct ciuki_npipe_args w = named(client, CIUKI_NPIPE_WAIT, "wait"); w.timeout = UINT32_MAX;
    on_schedule = desktop_interrupt_wait; CHECK(npc(client, &w) == -EINTR); client_thread->interrupted = false;
    CHECK(!desktop_close(client, c)); CHECK(!desktop_close(server, s));
    /* Allocation failures leave nothing behind. */
    unsigned heap = heap_blocks, pages = pages_used;
    for (int fail = 0; fail < 10; fail++) {
        alloc_fail = fail; int e = create(server, "oom", duplex, 1, 9000, 9000, &s); alloc_fail = -1;
        if (!e) CHECK(!desktop_close(server, s)); else CHECK(e == -ENOMEM || e == -ENFILE);
        CHECK(heap_blocks == heap && pages_used == pages && !desktop_objects.channels);
    }
    puts("PASS npipe waits: overlapped attempt generation, interruption, cancellation, allocation failures");
}

/* fx-kfix-r7 (review P1-2, P1-3, P2-5, P2-6): races at the blocking points.
 * ua_pin can wait (here: a protection transaction of another task, a
 * mutation pin over the buffer, uaddr.c wait_metadata); the hook runs as
 * another thread while it waits, then the call goes on. The old code
 * checked the ring before that pin and copied after it, and peeked through
 * a description it did not retain. */
static struct ua_pin race_pin;
static struct process *race_owner;
static void (*race_action)(void);
static int32_t race_fd, race_fd2;
static int race_result;
static void race_hook(void)
{
    on_schedule = 0;
    struct ua_pin **at = &race_owner->memory->pins;
    while (*at && *at != &race_pin) at = &(*at)->next;
    if (*at) *at = race_pin.next;
    race_action();
}
/* The next pin of [base, base+bytes) in p waits once, running action. */
static void race_arm(struct process *p, uint32_t base, uint32_t bytes, void (*action)(void))
{
    race_pin = (struct ua_pin){ .base = base, .end = base + bytes, .prepared_end = base & ~4095u, .mutation = true,
                                .task = &controller, .next = p->memory->pins };
    p->memory->pins = &race_pin; race_owner = p; race_action = action; on_schedule = race_hook;
}
static void race_disconnect(void) { CHECK(!fd_call(server, CIUKI_NPIPE_DISCONNECT, race_fd, 0, 0)); }
static void race_reader(void)
{
    struct ciuki_npipe_args a; CHECK(!xfer(server, race_fd, false, 0, 4, &a) && a.result == 4);
    char got[4]; CHECK(!ua_read(server->memory, got, DATA, 4) && !memcmp(got, "abcd", 4));
}
static void race_drain_one(void)
{
    on_schedule = 0;
    struct ciuki_npipe_args a; CHECK(!xfer(server, race_fd, false, 0, 1, &a) && a.result == 1);
    char got = 0; CHECK(!ua_read(server->memory, &got, DATA, 1) && got == 'x');
}
static void race_writer(void)
{
    struct ciuki_npipe_args a; CHECK(!xfer(client, race_fd2, true, "x", 1, &a) && a.result == 1);
    on_schedule = race_drain_one;      /* the outer write must wait for room */
}
static void race_close_both(void)
{
    CHECK(!desktop_close(client, race_fd2)); CHECK(!desktop_close(server, race_fd));
}
static int32_t anon_fds[2];
static void race_close_anon(void)
{
    CHECK(!desktop_close(server, anon_fds[1])); CHECK(!desktop_close(server, anon_fds[0]));
}
static void race_reconnect(void)
{
    on_schedule = 0;
    CHECK(!fd_call(server, CIUKI_NPIPE_DISCONNECT, race_fd, 0, 0));
    CHECK(fd_call(server, CIUKI_NPIPE_LISTEN, race_fd, CIUKI_NPIPE_NOWAIT, 0) == -EAGAIN);
    CHECK(!open_pipe(client, "race6", CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND, &race_fd2));
}
static void race_recreate(void)
{
    on_schedule = 0;
    CHECK(!desktop_close(client, race_fd2)); CHECK(!desktop_close(server, race_fd));
    race_result = create(server, "STALE", CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_FIRST, 2, 0, 0, &race_fd);
}
/* fx-kfix2 (review P2-4): PeekNamedPipe writes only the bytes it copies
 * (Wine kernelbase PeekNamedPipe: a temporary FILE_PIPE_PEEK_BUFFER, then
 * memcpy of the bytes read). A buffer whose declared size runs past the
 * mapping is no fault while the data fits; the old peek pinned the whole
 * declared window first and failed with EFAULT, even on an empty pipe. */
static int32_t peek_fd2;
static void peek_grow(void) { on_schedule = 0; put(client, peek_fd2, "56789"); }
static void npipe_peek_window(void)
{
    const uint32_t duplex = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND;
    const uint32_t tail = BIG + 4 * PAGE_SIZE - 4;          /* the last 4 mapped bytes */
    uint8_t probe;
    CHECK(ua_read(server->memory, &probe, BIG + 4 * PAGE_SIZE, 1));   /* the next page is not mapped */
    int32_t s;
    CHECK(!create(server, "peekwin", duplex, 1, 4096, 4096, &s) && !open_pipe(client, "peekwin", duplex, &peek_fd2));
    struct ciuki_npipe_args pk = { .action = CIUKI_NPIPE_PEEK, .fd = s, .buffer = tail, .bytes = 4096 };
    CHECK(!npc(server, &pk) && !pk.result && !pk.available);                        /* empty pipe */
    put(client, peek_fd2, "abcd");
    pk = (struct ciuki_npipe_args){ .action = CIUKI_NPIPE_PEEK, .fd = s, .buffer = tail, .bytes = 4096 };
    CHECK(!npc(server, &pk) && pk.result == 4 && pk.available == 4);
    char got[8] = {0}; CHECK(!ua_read(server->memory, got, tail, 4) && !memcmp(got, "abcd", 4));
    /* More data arrives while the 4-byte pin waits: the peek looks again and
     * pins what is there now (9 bytes, past the mapping: EFAULT, as Windows'
     * copy of 9 bytes into a 4-byte buffer faults). Into BIG it copies 9. */
    race_arm(server, tail, 4, peek_grow);
    pk = (struct ciuki_npipe_args){ .action = CIUKI_NPIPE_PEEK, .fd = s, .buffer = tail, .bytes = 4096 };
    CHECK(npc(server, &pk) == -EFAULT && !on_schedule);
    pk = (struct ciuki_npipe_args){ .action = CIUKI_NPIPE_PEEK, .fd = s, .buffer = BIG, .bytes = 4096 };
    CHECK(!npc(server, &pk) && pk.result == 9 && pk.available == 9);
    CHECK(!ua_read(server->memory, got, BIG, 8) && !memcmp(got, "abcd5678", 8));
    CHECK(!server_thread->operation && !server_thread->cleanup);
    CHECK(!desktop_close(client, peek_fd2) && !desktop_close(server, s));
    /* Anonymous pipe: the same rule. */
    int32_t fds[2]; CHECK(!channel_pipe_pair(server, fds));
    pk = (struct ciuki_npipe_args){ .action = CIUKI_NPIPE_PEEK, .fd = fds[0], .buffer = tail, .bytes = 4096 };
    CHECK(!npc(server, &pk) && !pk.result && !pk.available);
    CHECK(!ua_write(server->memory, DATA, "anon", 4));
    struct trap_frame f = { .eax = CIUKI_SYS_WRITE, .ebx = (uint32_t)fds[1], .ecx = DATA, .edx = 4 };
    desktop_select(server_thread); CHECK(desktop_fd_syscall(&f) && f.eax == 4);
    CHECK(!ua_write(server->memory, tail, "....", 4));
    pk = (struct ciuki_npipe_args){ .action = CIUKI_NPIPE_PEEK, .fd = fds[0], .buffer = tail, .bytes = 4096 };
    CHECK(!npc(server, &pk) && pk.result == 4 && pk.available == 4);
    CHECK(!ua_read(server->memory, got, tail, 4) && !memcmp(got, "anon", 4));
    CHECK(!desktop_close(server, fds[1]) && !desktop_close(server, fds[0]));
    puts("PASS npipe peek window: PeekNamedPipe pins only the bytes it copies (empty pipe, data at the end of a "
         "mapping, data that grows while the pin waits, anonymous pipe)");
}
static void npipe_races(void)
{
    const uint32_t duplex = CIUKI_NPIPE_INBOUND | CIUKI_NPIPE_OUTBOUND;
    unsigned heap = heap_blocks, pages = pages_used;
    struct ciuki_npipe_args a, info, pk;
    char got[16] = {0};
    /* P1-2 read: a DisconnectNamedPipe while the reader's buffer pins. The
     * old reader then copied the discarded bytes and left bytes = -10. */
    CHECK(!create(server, "race1", duplex, 1, 4096, 4096, &race_fd) && !open_pipe(client, "race1", duplex, &race_fd2));
    put(client, race_fd2, "0123456789");
    race_arm(server, DATA, 10, race_disconnect);
    CHECK(xfer(server, race_fd, false, 0, 10, &a) == -ENOTCONN && !on_schedule);
    CHECK(!fd_call(server, CIUKI_NPIPE_INFO, race_fd, 0, &info) && info.available == 0 && info.state == CIUKI_NPIPE_DISCONNECTED);
    CHECK(!desktop_close(client, race_fd2) && !desktop_close(server, race_fd));
    /* P1-2 read: another reader (a second thread on the same handle) takes
     * four bytes meanwhile; this read gets the six that are left. */
    CHECK(!create(server, "race2", duplex, 1, 4096, 4096, &race_fd) && !open_pipe(client, "race2", duplex, &race_fd2));
    put(client, race_fd2, "abcdefghij");
    race_arm(server, DATA, 10, race_reader);
    CHECK(!xfer(server, race_fd, false, 0, 10, &a) && a.result == 6);
    CHECK(!ua_read(server->memory, got, DATA, 6) && !memcmp(got, "efghij", 6));
    CHECK(!fd_call(server, CIUKI_NPIPE_INFO, race_fd, 0, &info) && info.available == 0);
    CHECK(!desktop_close(client, race_fd2) && !desktop_close(server, race_fd));
    /* P1-2 write: a full-ring write whose source pins while another writer
     * adds one byte: it must wait for room, not write 4097 bytes into 4096. */
    CHECK(!create(server, "race3", duplex, 1, 4096, 4096, &race_fd) && !open_pipe(client, "race3", duplex, &race_fd2));
    static uint8_t pattern[4096]; for (unsigned i = 0; i < sizeof(pattern); i++) pattern[i] = (uint8_t)(i * 13 + 1);
    CHECK(!ua_write(client->memory, BIG, pattern, sizeof(pattern)));
    race_arm(client, BIG, sizeof(pattern), race_writer);
    struct ciuki_npipe_args w = { .action = CIUKI_NPIPE_WRITE, .fd = race_fd2, .buffer = BIG, .bytes = sizeof(pattern) };
    CHECK(!npc(client, &w) && w.result == sizeof(pattern) && !on_schedule);
    on_schedule = 0;
    CHECK(!fd_call(server, CIUKI_NPIPE_INFO, race_fd, 0, &info) && info.available == sizeof(pattern));
    struct ciuki_npipe_args r = { .action = CIUKI_NPIPE_READ, .fd = race_fd, .buffer = BIG, .bytes = sizeof(pattern) };
    CHECK(!npc(server, &r) && r.result == sizeof(pattern));
    static uint8_t back[4096]; CHECK(!ua_read(server->memory, back, BIG, sizeof(back)) && !memcmp(back, pattern, sizeof(back)));
    CHECK(!desktop_close(client, race_fd2) && !desktop_close(server, race_fd));
    /* P1-3: the last handles close while PeekNamedPipe's buffer pins. The
     * old peek read the freed pipe (AddressSanitizer: heap-use-after-free). */
    CHECK(!create(server, "race4", duplex, 1, 4096, 4096, &race_fd) && !open_pipe(client, "race4", duplex, &race_fd2));
    put(client, race_fd2, "peek");
    race_arm(server, DATA, 4, race_close_both);
    pk = (struct ciuki_npipe_args){ .action = CIUKI_NPIPE_PEEK, .fd = race_fd, .buffer = DATA, .bytes = 4 };
    CHECK(!npc(server, &pk) && pk.result == 4 && pk.available == 4);
    CHECK(!desktop_objects.channels && !server_thread->operation && !server_thread->cleanup);
    /* P1-3, anonymous pipe: both ends close while the peek pins. */
    int32_t fds[2]; CHECK(!channel_pipe_pair(server, fds));
    CHECK(!ua_write(server->memory, DATA, "anon", 4));
    struct trap_frame f = { .eax = CIUKI_SYS_WRITE, .ebx = (uint32_t)fds[1], .ecx = DATA, .edx = 4 };
    desktop_select(server_thread); CHECK(desktop_fd_syscall(&f) && f.eax == 4);
    race_arm(server, DATA + 64, 4, race_close_anon); anon_fds[0] = fds[0]; anon_fds[1] = fds[1];
    pk = (struct ciuki_npipe_args){ .action = CIUKI_NPIPE_PEEK, .fd = fds[0], .buffer = DATA + 64, .bytes = 4 };
    CHECK(!npc(server, &pk) && pk.result == 4 && pk.available == 4 && !on_schedule);
    CHECK(!ua_read(server->memory, got, DATA + 64, 4) && !memcmp(got, "anon", 4));
    CHECK(!desktop_objects.channels && !server_thread->operation && !server_thread->cleanup);
    /* The same class in channel_recv: its message buffer pinned before it
     * retained the borrowed description (heap-use-after-free on close). */
    int32_t ch[2]; CHECK(!channel_pair(server, ch));
    anon_fds[0] = ch[0]; anon_fds[1] = ch[1];
    race_arm(server, DATA, sizeof(struct ciuki_message), race_close_anon);
    desktop_select(server_thread);
    CHECK(channel_recv(server, ch[0], DATA, DONTWAIT) <= 0 && !on_schedule);
    CHECK(!desktop_objects.channels && !server_thread->operation && !server_thread->cleanup);
    /* P2-5: the instance is disconnected and connected again while a
     * server write streams a 6000-byte message into a 4096-byte ring. The
     * old writer went on into the new connection's ring. */
    CHECK(!create(server, "race6", duplex | CIUKI_NPIPE_MESSAGE, 1, 4096, 4096, &race_fd));
    int32_t first; CHECK(!open_pipe(client, "race6", duplex, &first));
    static uint8_t message[6000]; memset(message, 'm', sizeof(message));
    on_schedule = race_reconnect;
    CHECK(!xfer(server, race_fd, true, message, sizeof(message), &a) && a.result == 4096 && !on_schedule);
    CHECK(!fd_call(client, CIUKI_NPIPE_INFO, race_fd2, 0, &info) && info.available == 0);
    CHECK(!fd_call(client, CIUKI_NPIPE_SET_STATE, race_fd2, CIUKI_NPIPE_NOWAIT, 0));
    CHECK(xfer(client, race_fd2, false, 0, 100, 0) == -EAGAIN);       /* nothing of the old message */
    put(server, race_fd, "new"); expect_read(client, race_fd2, 100, "new", false);
    CHECK(xfer(client, first, false, 0, 10, 0) == -ENOTCONN);
    CHECK(!desktop_close(client, first) && !desktop_close(client, race_fd2) && !desktop_close(server, race_fd));
    /* P2-6: a name kept only by a WaitNamedPipe caller is gone: a new
     * CreateNamedPipe with FILE_FLAG_FIRST_PIPE_INSTANCE starts it again
     * with its own settings; the waiter learns the old name went away. */
    CHECK(!create(server, "stale", duplex | CIUKI_NPIPE_MESSAGE, 1, 100, 100, &race_fd));
    CHECK(!open_pipe(client, "stale", duplex, &race_fd2));
    struct ciuki_npipe_args wait = named(client, CIUKI_NPIPE_WAIT, "stale"); wait.timeout = UINT32_MAX;
    on_schedule = race_recreate; race_result = 1;
    CHECK(npc(client, &wait) == -ENOENT && !on_schedule);
    CHECK(race_result == 0);
    CHECK(!fd_call(server, CIUKI_NPIPE_INFO, race_fd, 0, &info));
    CHECK(info.instances == 2 && info.timeout == 50 && info.out_quota == 0 && (info.mode & duplex) == CIUKI_NPIPE_INBOUND &&
          !(info.mode & CIUKI_NPIPE_MESSAGE));
    CHECK(!desktop_close(server, race_fd));
    CHECK(!desktop_objects.channels && heap_blocks == heap && pages_used == pages);
    npipe_peek_window();
    CHECK(!desktop_objects.channels && heap_blocks == heap && pages_used == pages);
    puts("PASS npipe races:read/write re-checked after a blocking pin, peek and channel receive retain their pipe, "
         "a disconnection ends pending I/O, a name kept by waiters starts afresh");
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
    npipe_registry(); desktop_select(server_thread);
    npipe_messages(); desktop_select(server_thread);
    npipe_security(); desktop_select(server_thread);
    npipe_waits(); desktop_select(server_thread);
    npipe_races();
    CHECK(heap_blocks == heap && pages_used == pages);
    desktop_clean(client); desktop_clean(server);
    CHECK(!pages_used && !g_user_mappings && heap_blocks == 1); free(ram);
    return 0;
}
