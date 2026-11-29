/* Native descriptor tokens, not POSIX select bit positions.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_EVENTS_H
#define CIUKI_XDDX_EVENTS_H
#include "xddx.h"
#define XDDX_EVENT_FDS 128u
struct xddx_fd_set {
    unsigned count;
    int fd[XDDX_EVENT_FDS];
};
static inline Bool xddx_fd_isset(int fd, const struct xddx_fd_set *set)
{
    if (set) for (unsigned i = 0; i < set->count && i < XDDX_EVENT_FDS; i++)
        if (set->fd[i] == fd) return TRUE;
    return FALSE;
}
void xddx_events_release(unsigned long owner);
Bool xddx_events_run(Bool wakeup, struct timeval **timeout, int result, pointer mask);
unsigned xddx_events_references(uint32_t lo, uint32_t hi);
#endif
