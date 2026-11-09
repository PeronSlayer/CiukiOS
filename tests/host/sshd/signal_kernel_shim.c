/* fx-ota-rt: the kernel half of the libc/kernel signal-model regression
 * (tests/host/sshd/signal_runtime_test.c, driven by tests/host/test_sshd.py).
 *
 * Built -m32 with the kernel headers. The SDK libc's ciuki_syscall() lands
 * here: the signal calls go through the production dispatcher
 * proc_signal_syscall() and proc_sigaction() (src/kernel/proc/
 * syscalls_signal.c, compiled unchanged into this binary); the handler and
 * restorer checks use this executable's real text range, as the kernel uses
 * the process image. The other calls the test needs reproduce the kernel's
 * validation rule of the named source line, nothing more:
 *   NANOSLEEP  clock.c file_sleep_deadline  (reserved word must be 0)
 *   SOCKOPT    lwip/sockets.c option()       (SO_RCVTIMEO zero word must be 0)
 *   BIND       lwip/sockets.c address_check (sin_zero carrier must be 0)
 *   POLL       every requested event is ready
 *   WAITPID    no child to reap (ECHILD), as in sigchld_handler's loop end
 * Two process records model the SSH listener and its re-exec'd session
 * child (`sshd -i -2 3 -R -F`, ciuki_spawn.c): each has its own action
 * table, the child's starts all-default like a freshly spawned image.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/signal.h>

extern char __executable_start[], etext[];

struct task *g_current;
static struct process processes[2];
static struct ciuki_sigaction tables[2][SIGCHLD + 1];
static unsigned current;

void shim_select_process(unsigned index)
{
    current = index;
    processes[index].actions = tables[index];
    processes[index].personality = PROC_NATIVE;
}

int shim_kernel_action(unsigned index, unsigned signo, struct ciuki_sigaction *out)
{
    if (index > 1 || signo > SIGCHLD) return -1;
    *out = tables[index][signo];
    return 0;
}

struct process *proc_current(void) { return &processes[current]; }
struct proc_thread *proc_thread_for(const struct task *task) { (void)task; return 0; }
void proc_notify(void) {}
void proc_signal_refresh(struct process *p) { (void)p; }
void proc_signal_sigreturn(struct trap_frame *tf, uint32_t address) { (void)tf; (void)address; }
int proc_signal_kill(struct process *caller, int32_t pid, uint32_t signo) { (void)caller; (void)pid; (void)signo; return -ESRCH; }
int proc_signal_thread_kill(struct process *caller, uint32_t tid, uint32_t signo) { (void)caller; (void)tid; (void)signo; return -ESRCH; }
bool proc_signal_valid(uint32_t signo)
{
    return signo && signo <= SIGCHLD && (PROC_SIGNAL_SET & CIUKI_SIGBIT(signo));
}
bool sigframe_executable(const struct uaddr *u, uint32_t address, bool image_only)
{
    (void)u; (void)image_only;
    return address >= (uint32_t)(uintptr_t)__executable_start && address < (uint32_t)(uintptr_t)etext;
}

static void bytes(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = dst; const uint8_t *s = src;
    while (n--) *d++ = *s++;
}
int copy_from_user(void *dst, uint32_t src, uint32_t n)
{
    if (!src) return -EFAULT;
    bytes(dst, (const void *)(uintptr_t)src, n);
    return 0;
}
int copy_to_user(uint32_t dst, const void *src, uint32_t n)
{
    if (!dst) return -EFAULT;
    bytes((void *)(uintptr_t)dst, src, n);
    return 0;
}

uint32_t ciuki_syscall(uint32_t n, uint32_t b, uint32_t c, uint32_t d, uint32_t s, uint32_t i, uint32_t p)
{
    (void)s; (void)i; (void)p;
    switch (n) {
    case CIUKI_SYS_SIGACTION: case CIUKI_SYS_KILL: case CIUKI_SYS_THREAD_KILL: {
        struct trap_frame tf = { .eax = n, .ebx = b, .ecx = c, .edx = d };
        if (!proc_signal_syscall(&tf)) return (uint32_t)-ENOSYS;
        return tf.eax;
    }
    case CIUKI_SYS_NANOSLEEP: {
        struct ciuki_timespec t;
        if (copy_from_user(&t, b, sizeof(t))) return (uint32_t)-EFAULT;
        if (t.reserved || t.tv_sec < 0 || t.tv_nsec < 0 || t.tv_nsec >= 1000000000) return (uint32_t)-EINVAL;
        return 0;
    }
    case CIUKI_SYS_POLL: {
        struct ciuki_pollfd *fds = (struct ciuki_pollfd *)(uintptr_t)b;
        for (uint32_t k = 0; k < c; k++) fds[k].revents = fds[k].events;
        return c;
    }
    case CIUKI_SYS_SOCKOPT: {
        struct ciuki_socket_option r; struct ciuki_socket_timeval t;
        if (copy_from_user(&r, b, sizeof(r))) return (uint32_t)-EFAULT;
        if (r.operation == 1 && r.level == SOL_SOCKET && (r.name == SO_RCVTIMEO || r.name == SO_SNDTIMEO)) {
            if (r.length != sizeof(t) || copy_from_user(&t, r.value, sizeof(t))) return (uint32_t)-EINVAL;
            if (t.seconds < 0 || t.microseconds < 0 || t.microseconds >= 1000000 || t.zero) return (uint32_t)-EINVAL;
        }
        return 0;
    }
    case CIUKI_SYS_BIND: case CIUKI_SYS_CONNECT: {
        struct ciuki_sockaddr_in a;
        if (d < sizeof(a) || copy_from_user(&a, c, sizeof(a))) return (uint32_t)-EINVAL;
        for (unsigned k = 0; k < 8; k++) if (a.zero[k]) return (uint32_t)-EINVAL;
        return a.family == AF_INET ? 0 : (uint32_t)-EAFNOSUPPORT;
    }
    case CIUKI_SYS_WAITPID: return (uint32_t)-ECHILD;
    default: return (uint32_t)-ENOSYS;
    }
}
