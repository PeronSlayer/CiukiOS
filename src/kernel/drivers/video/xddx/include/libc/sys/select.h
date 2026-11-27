/* Private X server wakeup-mask vocabulary. No process select ABI.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_SELECT_H
#define CIUKI_XDDX_SELECT_H
#define FD_SETSIZE 1024
typedef struct { unsigned long bits[FD_SETSIZE / (8 * sizeof(unsigned long))]; } fd_set;
static inline int xddx_fd_isset(int fd, const fd_set *set)
{
    return set && fd >= 0 && fd < FD_SETSIZE &&
        !!(set->bits[(unsigned)fd / (8 * sizeof(unsigned long))] &
           (1ul << ((unsigned)fd % (8 * sizeof(unsigned long)))));
}
#define FD_ISSET(fd, set) xddx_fd_isset((fd), (set))
#endif
