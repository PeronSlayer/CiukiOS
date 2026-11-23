/* fx-picfreeze round 2: protection of the desktop's own display, input and
 * output descriptors from a stray close()/dup2() (fd_guard.c).
 * Weak: the guard is linked into the desktop program only (with
 * -Wl,--wrap=close,--wrap=_close_r,--wrap=dup2); demo, libdeskui users and host harnesses
 * that compile desktop.c or compositor.c see null functions.
 * SPDX-License-Identifier: MIT */
#ifndef DESK_FD_GUARD_H
#define DESK_FD_GUARD_H
enum { DESK_FD_DISPLAY = 1, DESK_FD_INPUT, DESK_FD_OUTPUT };
/* fd_guard.c defines DESK_FD_GUARD_IMPL: its definitions are strong and win over the empty weak ones of
 * compositor.c, which libdeskui users (logon-ui, demos) link without the guard: the SDK checker refuses
 * undefined weak symbols. */
#ifdef DESK_FD_GUARD_IMPL
#define DESK_FD_GUARD_LINK
#else
#define DESK_FD_GUARD_LINK __attribute__((weak))
#endif
void desk_fd_guard(int fd, unsigned role) DESK_FD_GUARD_LINK;
void desk_fd_unguard(int fd) DESK_FD_GUARD_LINK;
unsigned desk_fd_guarded(int fd) DESK_FD_GUARD_LINK;
unsigned desk_fd_guard_refusals(void) DESK_FD_GUARD_LINK;
#endif
