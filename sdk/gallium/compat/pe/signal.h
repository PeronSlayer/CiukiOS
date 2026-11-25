/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: msvcrt's <signal.h> (signal, raise), the
 * sigset names u_thread_create uses (pthread.h), and the POSIX sigaction
 * names hud_context.c's GALLIUM_HUD_TOGGLE_SIGNAL handler needs. A Win32
 * process receives no POSIX signals: sigaction answers -1 with ENOSYS and
 * the HUD stays toggled by its environment variable only. */
#ifndef CIUKI_GALLIUM_PE_SIGNAL_H
#define CIUKI_GALLIUM_PE_SIGNAL_H
#include_next <signal.h>
#include "pthread.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { int si_signo, si_code, si_errno; } siginfo_t;
struct sigaction {
    union { void (*sa_handler)(int); void (*sa_sigaction)(int, siginfo_t *, void *); };
    sigset_t sa_mask;
    int sa_flags;
};
#define SA_SIGINFO 4
#define SA_RESTART 0x10000000
int sigaction(int, const struct sigaction *, struct sigaction *);
int sigemptyset(sigset_t *);
#ifdef __cplusplus
}
#endif
#endif
