/* Private X server select vocabulary for the freestanding DDX builds; no
 * process select ABI. The wakeup handlers' read mask is not this bitmap:
 * the server passes its native descriptor-token set (xddx_events.h struct
 * xddx_fd_set, read with xddx_fd_isset). SPDX-License-Identifier: MIT */
#ifndef XDDX_SELECT_H
#define XDDX_SELECT_H
#include <stdint.h>
#define FD_SETSIZE 1024
typedef struct { uint32_t bits[FD_SETSIZE / 32]; } fd_set;
#define FD_ZERO(set) __builtin_memset((set), 0, sizeof(*(set)))
#define FD_SET(fd, set) ((set)->bits[(unsigned)(fd)/32] |= 1u << ((unsigned)(fd)%32))
#define FD_ISSET(fd, set) ((unsigned)(fd) < FD_SETSIZE && ((set)->bits[(unsigned)(fd)/32] & (1u << ((unsigned)(fd)%32))))
#endif
