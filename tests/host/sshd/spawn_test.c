/* fx-sshfix (docs/directives/fx-sshfix.md L2, L3): the SSH service's start
 * of a remote shell (apps/sshd/port/ciuki_spawn.c) against a scripted kernel:
 * - L3: the sessionless round-1 shell only when the kernel does not know the
 *   REMOTE session operations (CREATE and QUERY both "operation unknown");
 *   any other refusal fails the start with its errno and the text the
 *   Dropbear port sends on the client's stderr (ciuki_ssh_refusal_text),
 *   never a silent sessionless shell and never a process for it;
 * - L2: a session that ended between the service's check and its spawn
 *   (ESRCH) is replaced once by a fresh session; a second ESRCH is reported;
 * - no descriptor leaks on any path.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/sshd/port/ciuki_spawn.c"
#include <assert.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/mman.h>
/* The port passes record addresses as 32-bit values (CiukiOS is i686): the
 * test runs on a thread whose stack is mapped below 2 GiB (MAP_32BIT) in a
 * non-PIE binary, so every address the code takes fits. */

enum { OLD_KERNEL = 1 };
static struct {
    int old_kernel;              /* operations 19-21 unknown: EINVAL */
    int create_error;            /* CREATE refusal (errno), 0 success */
    unsigned create_calls, query_calls, spawn_calls, helper_calls;
    uint32_t next_session, active_session;   /* the session QUERY reports ACTIVE */
    int spawn_errors[4];         /* per SPAWN_REMOTE call: errno, 0 success */
    uint32_t spawn_sessions[4];
    char log[1024];
} k;
static void reset(void)
{
    memset(&k, 0, sizeof(k));
    k.next_session = 40;
    remote_session_id = 0;
}
void ciuki_ssh_log_line(int priority, const char *text)
{
    (void)priority;
    size_t n = strlen(k.log);
    snprintf(k.log + n, sizeof(k.log) - n, "%s\n", text);
}
static void handoff(const struct ciuki_spawn_args *spawn)
{
    const struct ciuki_spawn_fd *fds = (const struct ciuki_spawn_fd *)(uintptr_t)spawn->fd_list;
    for (uint32_t i = 0; i < spawn->fd_count; i++) {
        int dup_earlier = 0;
        for (uint32_t j = 0; j < i; j++) if (fds[j].source == fds[i].source) dup_earlier = 1;
        if (!dup_earlier) close(fds[i].source);   /* channel_endpoint_handoff moves the ends */
    }
}
int ciuki_security(struct ciuki_security_args *a)
{
    assert(a->version == CIUKI_SECURITY_VERSION && a->size == sizeof(*a));
    switch (a->operation) {
    case CIUKI_SECURITY_REMOTE_SESSION_QUERY: {
        k.query_calls++;
        if (k.old_kernel) { errno = EINVAL; return -1; }
        struct ciuki_security_remote *q = (struct ciuki_security_remote *)(uintptr_t)a->output_address;
        assert(a->output_bytes == sizeof(*q));
        memset(q, 0, sizeof(*q)); q->version = 1; q->size = sizeof(*q);
        if (a->session_id && a->session_id != k.active_session) { errno = ESRCH; return -1; }
        if (a->session_id) { q->kind = CIUKI_SECURITY_SESSION_KIND_REMOTE; q->session_id = a->session_id; q->uid = 1000; q->state = CIUKI_SECURITY_SESSION_ACTIVE; }
        return 0;
    }
    case CIUKI_SECURITY_REMOTE_SESSION_CREATE: {
        k.create_calls++;
        if (k.old_kernel) { errno = EINVAL; return -1; }
        const struct ciuki_security_remote *in = (const struct ciuki_security_remote *)(uintptr_t)a->spawn_address;
        assert(in->version == 1 && in->size == sizeof(*in) && !strcmp(in->peer, "192.0.2.5 port 2222"));
        if (k.create_error) { errno = k.create_error; return -1; }
        a->result = k.active_session = ++k.next_session;
        return 0;
    }
    case CIUKI_SECURITY_SPAWN_REMOTE: {
        unsigned n = k.spawn_calls++;
        assert(n < 4);
        k.spawn_sessions[n] = a->session_id;
        const struct ciuki_credential *c = (const struct ciuki_credential *)(uintptr_t)a->credential_address;
        assert(c->uid == 1000 && c->group_count == 2 && !c->session_id && !c->flags);
        if (k.spawn_errors[n]) {
            if (k.spawn_errors[n] == ESRCH) k.active_session = 0;   /* it ended meanwhile */
            errno = k.spawn_errors[n]; return -1;
        }
        handoff((const struct ciuki_spawn_args *)(uintptr_t)a->spawn_address);
        a->result = 700 + n;
        return 0;
    }
    default: assert(!"unexpected operation"); return -1;
    }
}
ciuki_pid_t ciuki_spawn(const char *path, char *const argv[], char *const envp[], const struct ciuki_spawn_fd *fds,
                        uint32_t count, uint32_t flags)
{
    (void)path; (void)argv; (void)envp; (void)fds; (void)count; (void)flags;
    k.helper_calls++;   /* the SYSTEM lineage never starts a program for the client */
    errno = EPERM; return -1;
}
static unsigned open_fds(void);
/* The start failed with error: no descriptor of ours left, the text names it. */
static void refused(int expected, int pty, const char *stage, unsigned before)
{
    char text[200];
    assert(errno == expected && open_fds() == before && !k.helper_calls);
    int n = ciuki_ssh_refusal_text(expected, pty, text, sizeof(text));
    assert(n > 0 && (size_t)n == strlen(text) && strstr(text, stage) && strstr(text, strerror(expected)));
    char code[24]; snprintf(code, sizeof(code), "(error %d).%s", expected, pty ? "\r\n" : "\n");
    assert(strstr(text, code) && !strcmp(text + n - strlen(code), code));
    assert(ciuki_ssh_refusal_text(expected, pty, text, 8) == -1);
}
static unsigned open_fds(void)
{
    unsigned n = 0;
    DIR *d = opendir("/proc/self/fd");
    assert(d);
    for (struct dirent *e; (e = readdir(d));) if (e->d_name[0] != '.') n++;
    closedir(d);
    return n;
}
static char *env[] = {"CIUKI_SSH_PEER=192.0.2.5 port 2222", "CIUKI_PTY=0", NULL};
static int start(int pty, struct ciuki_ssh_child *c)
{
    return ciuki_ssh_spawn_command("/WINDOWS/COMMAND/ciuki-shell", "dir", env, pty, 1000, c);
}
static void finish(struct ciuki_ssh_child *c)
{
    close(c->in_fd); close(c->out_fd); if (c->err_fd >= 0) close(c->err_fd);
}
/* The child's ends left in this process after a start: none. */
static void no_child_ends(struct ciuki_ssh_child *c, unsigned before)
{
    unsigned now = open_fds();
    assert(now == before + (c->err_fd >= 0 ? 3u : 2u));
}
static void *body(void *unused)
{
    (void)unused;
    struct ciuki_ssh_child c;
    unsigned base = open_fds();

    /* A session, then the spawn in it. */
    reset();
    assert(!start(0, &c) && c.pid == 700 && k.create_calls == 1 && k.spawn_sessions[0] == 41 && !k.helper_calls);
    no_child_ends(&c, base); finish(&c);
    /* The next channel reuses the ACTIVE session (QUERY), no CREATE. */
    assert(!start(1, &c) && k.create_calls == 1 && k.spawn_calls == 2 && k.spawn_sessions[1] == 41);
    no_child_ends(&c, base); finish(&c);

    /* L3: an old kernel (19 and 21 unknown): the round-1 sessionless shell. */
    reset(); k.old_kernel = 1;
    assert(!start(0, &c) && c.pid == 700 && k.spawn_sessions[0] == 0 && k.query_calls == 1 && !k.helper_calls);
    assert(strstr(k.log, "remote session not available (operation unknown)"));
    no_child_ends(&c, base); finish(&c);

    /* L3: a kernel that knows the operation refuses CREATE with EINVAL (a
     * validation refusal): no sessionless fallback; the start fails and the
     * client is told why. */
    reset(); k.create_error = EINVAL;
    assert(start(0, &c) == -1 && !k.spawn_calls && k.query_calls == 1);
    refused(EINVAL, 0, "the remote logon session was refused", base);
    assert(strstr(k.log, "remote session refused for uid=1000") && strstr(k.log, "(error 22)"));
    /* EAGAIN (the limit), EACCES (the account): reported, never a fallback. */
    reset(); k.create_error = EAGAIN;
    assert(start(1, &c) == -1 && !k.spawn_calls && !k.query_calls);
    refused(EAGAIN, 1, "the remote logon session was refused", base);
    reset(); k.create_error = EOPNOTSUPP;
    assert(start(0, &c) == -1 && !k.spawn_calls && k.query_calls == 1);
    refused(EOPNOTSUPP, 0, "the remote logon session was refused", base);

    /* L2: the session ended between the check and the spawn: once more in a
     * fresh session. */
    reset();
    assert(!start(0, &c)); finish(&c);
    k.spawn_errors[1] = ESRCH;
    assert(!start(0, &c) && c.pid == 702 && k.spawn_calls == 3 && k.spawn_sessions[1] == 41 && k.spawn_sessions[2] == 42);
    assert(k.create_calls == 2 && strstr(k.log, "remote session 41 ended before the spawn: retrying in a new session"));
    no_child_ends(&c, base); finish(&c);
    /* A second ESRCH is reported to the client. */
    reset(); k.spawn_errors[0] = ESRCH; k.spawn_errors[1] = ESRCH;
    assert(start(0, &c) == -1 && k.spawn_calls == 2);
    refused(ESRCH, 0, "the remote shell could not start", base);
    /* Any other spawn refusal (EACCES) is reported, not retried. */
    reset(); k.spawn_errors[0] = EACCES;
    assert(start(0, &c) == -1 && k.spawn_calls == 1);
    refused(EACCES, 0, "the remote shell could not start", base);
    puts("PASS sshd spawn: old-kernel fallback only on unknown operations, refusals failed with their reason for the client, ESRCH retried once in a fresh session, no process for a refusal, no descriptor leaks");
    return NULL;
}
int main(void)
{
    const size_t size = 1u << 20;
    void *stack = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    assert(stack != MAP_FAILED && (uintptr_t)stack + size <= UINT32_MAX);
    pthread_attr_t attr; pthread_t thread;
    assert(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr, stack, size));
    assert(!pthread_create(&thread, &attr, body, NULL) && !pthread_join(thread, NULL));
    return 0;
}
