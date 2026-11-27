/* fx-picfreeze round 2: the desktop's display, input and output descriptors
 * are protected from close() and dup2() by the desktop's own code.
 *
 * Two trial boots (upd12o boot 63, upd12p boot 65) lost the desktop's
 * output surface descriptor right after a window opened: every present
 * answered EBADF and the screen froze while the kernel, SSH and input
 * stayed alive. The kernel holds nothing that removes that slot on its own
 * (surface.c, fdtable.c: every kernel-side close checks the object
 * identity), so a close() or dup2() of that number inside the desktop
 * process is the cause; its caller is not known yet.
 *
 * Windows gives a process the same protection for a handle it must keep:
 * SetHandleInformation(HANDLE_FLAG_PROTECT_FROM_CLOSE): "If this flag is
 * set, calling the CloseHandle function will not close the object handle"
 * (learn.microsoft.com/en-us/windows/win32/api/handleapi/
 * nf-handleapi-sethandleinformation). The desktop's link wraps close,
 * newlib's _close_r and dup2 (build_desktop.py: -Wl,--wrap=...; lld
 * redirects every undefined reference, the d->ops.close pointer included;
 * libciuki's close calls _close_r inside its own object): a close of
 * a protected number, or a dup2 onto it, is refused with EBADF and leaves
 * one record naming the role, the number and the callers' return addresses
 * (map them with build/apps/desktop/desktop.map), so the next occurrence
 * names the stray closer instead of freezing the screen. The desktop's own
 * replacement of its output (a mode change, the fx-picfreeze recovery)
 * lifts the protection of the old number first.
 *
 * Any thread may call close(): the table is a byte per number, read and
 * written atomically; protect/unprotect run on the input thread.
 * SPDX-License-Identifier: MIT */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <ciuki/abi.h>
#define DESK_FD_GUARD_IMPL
#include "fd_guard.h"

int __real_close(int fd);
int __real_dup2(int from, int to);

static uint8_t guard_role[CIUKI_OPEN_MAX];
static unsigned guard_refused;

void desk_fd_guard(int fd, unsigned role)
{
    if (fd >= 0 && fd < CIUKI_OPEN_MAX) __atomic_store_n(&guard_role[fd], (uint8_t)role, __ATOMIC_RELEASE);
}
void desk_fd_unguard(int fd)
{
    if (fd >= 0 && fd < CIUKI_OPEN_MAX) __atomic_store_n(&guard_role[fd], 0, __ATOMIC_RELEASE);
}
unsigned desk_fd_guarded(int fd)
{
    return fd >= 0 && fd < CIUKI_OPEN_MAX ? __atomic_load_n(&guard_role[fd], __ATOMIC_ACQUIRE) : 0u;
}
unsigned desk_fd_guard_refusals(void) { return __atomic_load_n(&guard_refused, __ATOMIC_RELAXED); }

static const char *role_name(unsigned role)
{
    return role == DESK_FD_DISPLAY ? "display" : role == DESK_FD_INPUT ? "input" : role == DESK_FD_OUTPUT ? "output" : "other";
}
/* The first 8 refusals and then every 64th: a looping closer cannot flood
 * the log. `frame` is the wrapper's own frame: its return address is the
 * code that called close/dup2 (or the d->ops.close pointer), and the SDK's
 * frame pointers (ciuki-cc: -fno-omit-frame-pointer) name three callers
 * above it; the walk stops at a frame pointer that does not move up the
 * stack by less than 1 MiB. `from` is dup2's source. */
static void refused(const char *op, int fd, int from, unsigned role, void *const *frame)
{
    unsigned n = __atomic_add_fetch(&guard_refused, 1, __ATOMIC_RELAXED);
    if (n > 8 && n % 64) return;
    const void *callers[4] = { 0 };
    for (unsigned k = 0; k < 4 && frame; k++) {
        callers[k] = frame[1];
        void *const *next = (void *const *)frame[0];
        if ((uintptr_t)next <= (uintptr_t)frame || (uintptr_t)next - (uintptr_t)frame > (1u << 20) ||
            ((uintptr_t)next & (sizeof(void *) - 1))) break;
        frame = next;
    }
    fprintf(stderr, "[desktop] fd-guard op=%s fd=%d from=%d role=%s caller=%p frames=%p,%p,%p refused=%u action=kept\n",
            op, fd, from, role_name(role), callers[0], callers[1], callers[2], callers[3], n);
}

__attribute__((noinline)) int __wrap_close(int fd)
{
    unsigned role = desk_fd_guarded(fd);
    if (role) {
        refused("close", fd, -1, role, __builtin_frame_address(0));
        errno = EBADF;
        return -1;
    }
    return __real_close(fd);
}
/* newlib's stdio (fclose, freopen) closes through _close_r, which the
 * desktop's link wraps too: the SDK target only (i686-unknown-elf); glibc
 * has no _close_r, and abi.h defines __CIUKIOS__ for host builds as well. */
#if defined(__i386__) && !defined(__linux__)
struct _reent;
int __real__close_r(struct _reent *r, int fd);
__attribute__((noinline)) int __wrap__close_r(struct _reent *r, int fd)
{
    unsigned role = desk_fd_guarded(fd);
    if (role) {
        refused("close_r", fd, -1, role, __builtin_frame_address(0));
        errno = EBADF;
        return -1;
    }
    return __real__close_r(r, fd);
}
#endif
__attribute__((noinline)) int __wrap_dup2(int from, int to)
{
    unsigned role = from != to ? desk_fd_guarded(to) : 0u;
    if (role) {
        refused("dup2", to, from, role, __builtin_frame_address(0));
        errno = EBADF;
        return -1;
    }
    return __real_dup2(from, to);
}
