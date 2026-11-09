/* fx-ota-rt: the SSH service's signal and timeout calls through the real SDK
 * libc (sdk/libciuki/signals.c, socket.c, time.c) into the real kernel
 * sigaction (src/kernel/proc/syscalls_signal.c, via signal_kernel_shim.c).
 *
 * img34 QEMU evidence: every re-exec'd session child logged
 * "[sshd] Early exit: signal() error" and the listener died the same way when
 * a child exited. Dropbear's commonsetup() and sigchld_handler() (svr-main.c)
 * fill a stack `struct sigaction` member by member (handler, SA_NOCLDSTOP,
 * sigemptyset) and leave the rest as it was; the old libc copied the whole
 * structure, so the kernel record's `reserved` word carried stack bytes and
 * proc_sigaction() answered EINVAL. The same class: struct timeval for
 * select() and SO_RCVTIMEO, struct timespec for nanosleep(), sin_zero for
 * bind(). Members the program never assigned are modelled by 0xA5 bytes, so
 * the result does not depend on what the compiler leaves on the stack.
 *
 * Built -m32 against sdk/sysroot-overlay + the installed SDK sysroot,
 * static, without a C library: this file supplies the few runtime symbols.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/runtime.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* An SDK without SA_NOCLDSTOP (before fx-ota-rt) gets the port's fallback
 * (apps/sshd/port/ciuki_port.h), so the test runs and fails there. */
#ifndef SA_NOCLDSTOP
#define SA_NOCLDSTOP 0
#endif

void shim_select_process(unsigned index);
int shim_kernel_action(unsigned index, unsigned signo, struct ciuki_sigaction *out);

/* ---- the minimal runtime the libc objects need ---- */
static int error_number;
static struct _reent reent;
int *__errno(void) { return &error_number; }
struct _reent *__getreent(void) { return &reent; }
pthread_t pthread_self(void) { return (pthread_t)1; }
__attribute__((noinline)) void __ciuki_sigreturn(void) { __asm__ volatile("ud2"); }
static long linux32(long nr, long a, long b, long c)
{
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
void _exit(int status) { linux32(1, status, 0, 0); for (;;) {} }
void *memset(void *d, int v, size_t n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)v; return d; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static void say(const char *s) { linux32(4, 1, (long)s, (long)strlen(s)); }
static void say_number(unsigned v)
{
    char b[12]; int i = 11; b[i] = 0;
    do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    say(b + i);
}
pid_t waitpid(pid_t pid, int *status, int options)
{
    uint32_t r = CU_CALL(WAITPID, pid, CU_PTR(status), options, 0, 0, 0);
    int e = ciuki_error(r);
    if (e) { errno = e; return -1; }
    return (pid_t)r;
}

static unsigned failures;
#define CHECK(x) do { if (!(x)) { say("FAIL line "); say_number(__LINE__); say(": " #x "\n"); failures++; } } while (0)

/* ---- Dropbear 2026.94 src/svr-main.c, the signal half of commonsetup() and
 * sigchld_handler(); `sa` stands for the function's stack variable, whose
 * unassigned members hold the caller's bytes. dropbear_exit() is a failure
 * return here. ---- */
static volatile int exitflag;
static void sigintterm_handler(int unused) { (void)unused; exitflag = 1; }
static void sigsegv_handler(int unused) { (void)unused; _exit(1); }
static const char *failed_call;
static void sigchld_handler(int unused);
static void dirty(struct sigaction *sa) { memset(sa, 0xA5, sizeof(*sa)); }

static int commonsetup_signals(void)
{
    struct sigaction sa_chld;
    dirty(&sa_chld);
    if (signal(SIGINT, sigintterm_handler) == SIG_ERR ||
        signal(SIGTERM, sigintterm_handler) == SIG_ERR ||
        signal(SIGPIPE, SIG_IGN) == SIG_ERR) { failed_call = "signal()"; return -1; }
    sa_chld.sa_handler = sigchld_handler;
    sa_chld.sa_flags = SA_NOCLDSTOP;
    sigemptyset(&sa_chld.sa_mask);
    if (sigaction(SIGCHLD, &sa_chld, NULL) < 0) { failed_call = "sigaction(SIGCHLD)"; return -1; }
    if (signal(SIGSEGV, sigsegv_handler) == SIG_ERR) { failed_call = "signal(SIGSEGV)"; return -1; }
    return 0;
}

static int handler_rearm_failed;
static void sigchld_handler(int unused)
{
    struct sigaction sa_chld;
    const int saved_errno = errno;
    (void)unused;
    dirty(&sa_chld);
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
    sa_chld.sa_handler = sigchld_handler;
    sa_chld.sa_flags = SA_NOCLDSTOP;
    sigemptyset(&sa_chld.sa_mask);
    if (sigaction(SIGCHLD, &sa_chld, NULL) < 0) handler_rearm_failed = errno;
    errno = saved_errno;
}

/* The kernel delivers a caught signal by building a frame and entering the
 * handler with the installed record; this is that call, after checking the
 * record the kernel would use. */
static void deliver(unsigned process, unsigned signo)
{
    struct ciuki_sigaction k;
    CHECK(shim_kernel_action(process, signo, &k) == 0);
    CHECK(k.handler > CU_PTR(SIG_IGN) && k.restorer == CU_PTR(__ciuki_sigreturn) && k.reserved == 0);
    if (k.handler > CU_PTR(SIG_IGN)) ((void (*)(int))(uintptr_t)k.handler)((int)signo);
}

/* The re-arm on its own: the handler is installed from a zeroed record (which
 * the old libc accepted), then every delivery re-arms from inside the
 * handler with Dropbear's partially assigned stack record. */
static void test_handler_rearm(void)
{
    struct sigaction clean;
    memset(&clean, 0, sizeof(clean));
    clean.sa_handler = sigchld_handler;
    shim_select_process(0);
    CHECK(sigaction(SIGCHLD, &clean, NULL) == 0);
    for (unsigned n = 0; n < 3; n++) {
        handler_rearm_failed = 0;
        deliver(0, SIGCHLD);
        if (handler_rearm_failed) { say("  re-arm in handler: errno "); say_number((unsigned)handler_rearm_failed); say("\n"); }
        CHECK(handler_rearm_failed == 0);
    }
}

static void test_listener_and_child(void)
{
    struct ciuki_sigaction k;
    /* The listener (supervisor-started service). */
    shim_select_process(0);
    failed_call = 0;
    CHECK(commonsetup_signals() == 0);
    if (failed_call) { say("  listener failed at "); say(failed_call); say(" errno "); say_number((unsigned)errno); say("\n"); }
    CHECK(shim_kernel_action(0, SIGCHLD, &k) == 0 && k.handler == CU_PTR(sigchld_handler) && k.flags == 0 && k.reserved == 0);
    CHECK(shim_kernel_action(0, SIGPIPE, &k) == 0 && k.handler == CU_PTR(SIG_IGN) && k.restorer == 0);

    /* The per-connection re-exec'd child: a fresh image, default actions. */
    shim_select_process(1);
    CHECK(shim_kernel_action(1, SIGCHLD, &k) == 0 && k.handler == CU_PTR(SIG_DFL));
    failed_call = 0;
    CHECK(commonsetup_signals() == 0);
    if (failed_call) { say("  child failed at "); say(failed_call); say(" errno "); say_number((unsigned)errno); say("\n"); }
    CHECK(shim_kernel_action(1, SIGCHLD, &k) == 0 && k.handler == CU_PTR(sigchld_handler) && k.reserved == 0);

    /* A session child exits: the listener's handler re-arms from inside the
     * handler (SIGCHLD, three times as in the log). */
    shim_select_process(0);
    for (unsigned n = 0; n < 3; n++) {
        handler_rearm_failed = 0;
        errno = 1234;
        deliver(0, SIGCHLD);
        CHECK(handler_rearm_failed == 0);
        CHECK(errno == 1234);
    }
}

static void test_posix_sigaction(void)
{
    struct sigaction sa, old;
    shim_select_process(0);
    /* SA_NOCLDSTOP is a POSIX base flag: accepted and reported back. */
    dirty(&sa); sa.sa_handler = sigchld_handler; sa.sa_flags = SA_NOCLDSTOP; sigemptyset(&sa.sa_mask);
    CHECK(sigaction(SIGCHLD, &sa, NULL) == 0);
    dirty(&old);
    CHECK(sigaction(SIGCHLD, NULL, &old) == 0);
    CHECK(old.sa_handler == sigchld_handler && (old.sa_flags & SA_NOCLDSTOP) && old.sa_mask == 0);
    /* Reinstalling without the flag clears it; old and new may alias. */
    sa.sa_flags = 0;
    CHECK(sigaction(SIGCHLD, &sa, &sa) == 0);
    CHECK(sa.sa_handler == sigchld_handler && (sa.sa_flags & SA_NOCLDSTOP));
    CHECK(sigaction(SIGCHLD, NULL, &old) == 0 && !(old.sa_flags & SA_NOCLDSTOP));
    /* SA_SIGINFO still reaches the kernel and comes back. */
    dirty(&sa); sa.sa_handler = sigchld_handler; sa.sa_flags = SA_SIGINFO; sigemptyset(&sa.sa_mask);
    CHECK(sigaction(SIGUSR1, &sa, NULL) == 0);
    CHECK(sigaction(SIGUSR1, NULL, &old) == 0 && old.sa_flags == SA_SIGINFO);
    /* The kernel contract is unchanged: an unknown flag and SIGKILL stay EINVAL. */
    dirty(&sa); sa.sa_handler = sigchld_handler; sa.sa_flags = 0x100; sigemptyset(&sa.sa_mask);
    errno = 0;
    CHECK(sigaction(SIGUSR2, &sa, NULL) == -1 && errno == EINVAL);
    sa.sa_flags = 0;
    errno = 0;
    CHECK(sigaction(SIGKILL, &sa, NULL) == -1 && errno == EINVAL);
    /* A handler outside the image is refused by the kernel, as before. */
    dirty(&sa); sa.sa_handler = (void (*)(int))(uintptr_t)0x10; sa.sa_flags = 0; sigemptyset(&sa.sa_mask);
    errno = 0;
    CHECK(sigaction(SIGUSR2, &sa, NULL) == -1 && errno == EINVAL);
    /* signal() returns the previous handler. */
    CHECK(signal(SIGTERM, SIG_DFL) == sigintterm_handler);
    CHECK(signal(SIGTERM, sigintterm_handler) == SIG_DFL);
}

static void test_timeouts_and_addresses(void)
{
    /* Dropbear common-session.c session_loop(): tv_sec and tv_usec only. */
    struct timeval timeout;
    memset(&timeout, 0xA5, sizeof(timeout));
    timeout.tv_sec = 1; timeout.tv_usec = 0;
    fd_set readfd; FD_ZERO(&readfd); FD_SET(4, &readfd);
    errno = 0;
    CHECK(select(5, &readfd, NULL, NULL, &timeout) == 1 && FD_ISSET(4, &readfd));
    timeout.tv_usec = 1000000;
    CHECK(select(5, &readfd, NULL, NULL, &timeout) == -1 && errno == EINVAL);
    /* svr-auth.c's failure delay: nanosleep(&delay, &delay). */
    struct timespec delay;
    memset(&delay, 0xA5, sizeof(delay));
    delay.tv_sec = 0; delay.tv_nsec = 250000000;
    CHECK(nanosleep(&delay, &delay) == 0);
    delay.tv_nsec = 1000000000;
    errno = 0;
    CHECK(nanosleep(&delay, NULL) == -1 && errno == EINVAL);
    /* SO_RCVTIMEO with a struct timeval. */
    memset(&timeout, 0xA5, sizeof(timeout));
    timeout.tv_sec = 5; timeout.tv_usec = 0;
    CHECK(setsockopt(3, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
    /* bind() with the POSIX members of sockaddr_in set, sin_zero untouched. */
    struct sockaddr_in a;
    memset(&a, 0xA5, sizeof(a));
    a.sin_family = AF_INET; a.sin_port = 22; a.sin_addr.s_addr = 0;
    CHECK(bind(3, (struct sockaddr *)&a, sizeof(a)) == 0);
    CHECK(a.sin_zero[0] == 0xA5); /* the caller's object is not modified */
}

int main(void)
{
    test_handler_rearm();
    test_listener_and_child();
    test_posix_sigaction();
    test_timeouts_and_addresses();
    say("signal_runtime_test: ");
    say_number(failures);
    say(failures ? " failures\n" : " failures PASS\n");
    return failures != 0;
}

__attribute__((naked, noreturn)) void _start(void)
{
    __asm__ volatile("andl $-16, %esp\n\tcall main\n\tmovl %eax, %ebx\n\tmovl $1, %eax\n\tint $0x80\n");
}
