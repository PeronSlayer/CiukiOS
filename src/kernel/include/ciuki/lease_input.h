/* fx-dinputdirect: mouse input of the merged queue routed to the full-screen
 * present-lease holder (proc/lease_input.c, abi.h INPUT_LEASE_ROUTE).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LEASE_INPUT_H
#define CIUKI_LEASE_INPUT_H
#include <stdbool.h>
#include <ciuki/abi.h>
struct process;
/* IRQ context, IRQs disabled, merged native queue only, never with the
 * trusted console: true when the event went to the armed holder. */
bool lease_input_divert(uint16_t type, uint16_t code, int32_t value, uint64_t tick);
/* fx-hlmenu4: the route's position (desktop space) while it is armed. */
bool lease_input_route_position(int32_t *x, int32_t *y);
/* The session desktop's ROUTE (grants.c, input grant checked). */
int lease_input_route(struct process *desktop, struct ciuki_input_lease *state);
/* The holder's read (CIUKI_SYS_INPUT_READ on CIUKI_INPUT_LEASE_FD). */
int lease_input_read(struct process *p, uint32_t events, uint32_t capacity);
/* Disarm without the desktop: secure attention, revoke, holder exit. */
void lease_input_disarm(const char *reason);
/* Records are pending for this process (Win32 waits, poll). */
bool lease_input_pending(const struct process *p);
/* fx-scperf: the route armed for this process is a COVER route (its target
 * window covers the leased screen; queue status CIUKI_W32_QUEUE_LEASE_COVER). */
bool lease_input_cover(const struct process *p);
/* fx-scperf: the read of CIUKI_INPUT_LEASE_COVER_FD: records only while the
 * route is a COVER route, -ENODEV otherwise. */
int lease_input_read_cover(struct process *p, uint32_t events, uint32_t capacity);
/* fx-wormsmouse: the holder's GetCursorPos/SetCursorPos on the routed
 * position (CIUKI_SYS_INPUT_READ on CIUKI_INPUT_LEASE_CURSOR_FD, record
 * struct ciuki_input_lease_cursor at address, bytes its size). */
int lease_input_cursor(struct process *p, uint32_t address, uint32_t bytes);
/* fx-cursorshm: single writer under the route's IRQ exclusion, or at
 * queue page creation. The release fence keeps the odd marker ahead of
 * the payload. Zero is reserved for legacy queue pages even at wrap. */
static inline void lease_cursor_publish(void *page, bool armed, uint32_t window, int32_t x, int32_t y)
{
    struct ciuki_w32_queue_cursor *c = (void *)((uint8_t *)page + CIUKI_W32_QUEUE_CURSOR);
    uint32_t seq = __atomic_load_n(&c->sequence, __ATOMIC_RELAXED);
    __atomic_store_n(&c->sequence, seq + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&c->armed, armed, __ATOMIC_RELAXED);
    __atomic_store_n(&c->window, armed ? window : 0, __ATOMIC_RELAXED);
    __atomic_store_n(&c->x, armed ? x : 0, __ATOMIC_RELAXED);
    __atomic_store_n(&c->y, armed ? y : 0, __ATOMIC_RELAXED);
    seq += 2;
    __atomic_store_n(&c->sequence, seq ? seq : 2, __ATOMIC_RELEASE);
}
/* fx-sclat: the message calls of the holder's threads, for the latency
 * record's split (proc/lease_input.c): END after the pump of a call that
 * returns (an empty PeekMessage's W32_S_YIELD_PROCESS, a SELECT that
 * returned a message), WAIT when a message wait that routed input ends
 * (W32_WAIT_SERVICES) begins, WOKEN when it returns. tid: the Win32 thread. */
#define LEASE_CALL_END 0u
#define LEASE_CALL_WAIT 1u
#define LEASE_CALL_WOKEN 2u
void lease_input_message_call(const struct process *p, uint32_t tid, unsigned kind);
#endif
