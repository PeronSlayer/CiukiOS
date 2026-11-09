/* SPDX-License-Identifier: MIT */
#include <ciuki/runtime.h>
#include <signal.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static sigset_t supported(void) { return CIUKI_SIGBIT(SIGINT)|CIUKI_SIGBIT(SIGILL)|CIUKI_SIGBIT(SIGABRT)|CIUKI_SIGBIT(SIGBUS)|CIUKI_SIGBIT(SIGFPE)|CIUKI_SIGBIT(SIGKILL)|CIUKI_SIGBIT(SIGUSR1)|CIUKI_SIGBIT(SIGSEGV)|CIUKI_SIGBIT(SIGUSR2)|CIUKI_SIGBIT(SIGPIPE)|CIUKI_SIGBIT(SIGTERM)|CIUKI_SIGBIT(SIGCHLD); }
static int valid(int s) { return s>0&&s<=(int)(sizeof(sigset_t)*8)&&(supported()&CIUKI_SIGBIT(s)); }
static int ret(uint32_t r) { int e=ciuki_error(r);if(e) { errno=e;return -1; }return r; }
int sigemptyset(sigset_t *s) { if(!s) { errno=EINVAL;return -1; }*s=0;return 0; }
int sigfillset(sigset_t *s) { if(!s) { errno=EINVAL;return -1; }*s=supported();return 0; }
int sigaddset(sigset_t *s,int n) { if(!s||!valid(n)) { errno=EINVAL;return -1; }*s|=CIUKI_SIGBIT(n);return 0; }
int sigdelset(sigset_t *s,int n) { if(!s||!valid(n)) { errno=EINVAL;return -1; }*s&=~CIUKI_SIGBIT(n);return 0; }
int sigismember(const sigset_t *s,int n) { if(!s||!valid(n)) { errno=EINVAL;return -1; }return !!(*s&CIUKI_SIGBIT(n)); }
/* fx-ota-rt: POSIX.1-2017 <signal.h> requires only sa_handler, sa_sigaction,
 * sa_mask and sa_flags in struct sigaction; portable programs set those and
 * leave everything else as it was (Dropbear's svr-main.c commonsetup() and
 * sigchld_handler() fill a stack variable member by member). The wire record
 * is therefore built here field by field: the restorer is the libc's own
 * trampoline and the kernel's reserved word is 0, never the caller's stack
 * bytes (the old copy=*a forwarded them and the kernel answered EINVAL,
 * syscalls_signal.c "action.reserved"). SA_NOCLDSTOP is a libc-level flag:
 * CiukiOS has no stop/continue job control, so SIGCHLD is only generated for
 * terminated children, which is exactly the SA_NOCLDSTOP behaviour; it is
 * accepted for every signal (POSIX gives it meaning only for SIGCHLD), kept in
 * this process's table for the old action and never sent to the kernel, whose
 * contract stays "flags 0 or SA_SIGINFO" (docs/design/execution-abi.md). */
static uint32_t libc_flags[SIGCHLD+1];
int sigaction(int s,const struct sigaction *a,struct sigaction *old) {
    _Static_assert(sizeof(struct sigaction)==sizeof(struct ciuki_sigaction),"signal action wire size");
    struct ciuki_sigaction wire={0},previous={0};
    uint32_t local=0;
    if(a) {
        wire.handler=CU_PTR(a->sa_handler);
        wire.flags=a->sa_flags&~(uint32_t)SA_NOCLDSTOP;
        wire.mask=a->sa_mask;
        wire.restorer=CU_PTR(__ciuki_sigreturn);
        wire.reserved=0;
        local=a->sa_flags&(uint32_t)SA_NOCLDSTOP;
    }
    /* a and old may be the same object: a is fully read above. */
    int r=ret(CU_CALL(SIGACTION,s,a?CU_PTR(&wire):0,old?CU_PTR(&previous):0,0,0,0));
    if(r<0)return r;
    int indexed=s>0&&s<=SIGCHLD;
    if(old) {
        memset(old,0,sizeof(*old));
        old->sa_handler=(__sighandler_t)(uintptr_t)previous.handler;
        old->sa_flags=previous.flags|(indexed?libc_flags[s]:0);
        old->sa_mask=previous.mask;
        old->sa_restorer=(void (*)(void))(uintptr_t)previous.restorer;
    }
    if(a&&indexed)libc_flags[s]=local;
    return 0;
}
int sigprocmask(int how,const sigset_t *s,sigset_t *old) { return ret(CU_CALL(SIGPROCMASK,how,CU_PTR(s),CU_PTR(old),0,0,0)); }
int kill(pid_t pid,int sig) { return ret(CU_CALL(KILL,pid,sig,0,0,0,0)); }
int _kill_r(struct _reent *r,int pid,int sig) { uint32_t v=CU_CALL(KILL,pid,sig,0,0,0,0);int e=ciuki_error(v);if(e) { r->_errno=e;return -1; }return v; }
int raise(int sig) { return ret(CU_CALL(THREAD_KILL,pthread_self(),sig,0,0,0,0)); }
__sighandler_t signal(int sig,__sighandler_t handler) { struct sigaction a={.sa_handler=handler},old;if(sigaction(sig,&a,&old)<0)return SIG_ERR;return old.sa_handler; }
void abort(void) {
    sigset_t set=CIUKI_SIGBIT(SIGABRT);(void)sigprocmask(SIG_UNBLOCK,&set,NULL);(void)raise(SIGABRT);
    struct sigaction action={.sa_handler=(__sighandler_t)SIG_DFL};(void)sigaction(SIGABRT,&action,NULL);(void)raise(SIGABRT);
    _exit(128+SIGABRT);
}

int _raise_r(struct _reent *r,int sig) { uint32_t v=CU_CALL(THREAD_KILL,pthread_self(),sig,0,0,0,0);int e=ciuki_error(v);if(e) { r->_errno=e;return -1; }return v; }
__sighandler_t _signal_r(struct _reent *r,int sig,__sighandler_t handler) { int saved=errno;__sighandler_t v=signal(sig,handler);if(v==SIG_ERR)r->_errno=errno;if(r!=__getreent())errno=saved;return v; }
