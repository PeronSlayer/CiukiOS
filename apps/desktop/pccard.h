/* SPDX-License-Identifier: MIT
 * fx-cardbus round 2: the desktop's side of call 107 (pccard.c). */
#ifndef CIUKI_DESKTOP_PCCARD_H
#define CIUKI_DESKTOP_PCCARD_H
#include <stdint.h>
#include <ciuki/abi.h>
struct desktop;
/* Call 107: 0 or -errno. Swappable for tests (the resources.c pattern);
 * the native build calls ciuki_pccard. */
extern int (*desk_pccard_call)(struct ciuki_pccard_control *);
/* Once per loop turn: adopts a finished QUERY or STOP, starts the Stop the
 * shell asked for (want_pccard_stop) or the next due QUERY. Both run on a
 * job thread (STOP blocks up to CIUKI_PCCARD_STOP_MS, QUERY takes a socket's
 * mutex); a desktop without a wait set (host models) runs them inline. */
void desk_pccard_service(struct desktop *);
/* The next QUERY's time for the loop's wait, UINT64_MAX when none is due
 * (no PC Card sockets, or a call in flight: its completion wakes the loop). */
uint64_t desk_pccard_deadline(const struct desktop *);
/* Shutdown: 1 once no call is in flight (joins a finished one). */
int desk_pccard_idle(void);
#endif
