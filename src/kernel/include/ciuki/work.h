/* Bounded deferred work, one P_DEVICE kernel thread.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_WORK_H
#define CIUKI_WORK_H

#include <stdint.h>
#include <stdbool.h>
#include <ciuki/ckm_export.h>

#define KWORK_CAPACITY 64u
typedef void (*kwork_fn)(void *arg);
struct kwork_stats {
    uint64_t queued, completed, lost, yields, budget_violations;
    uint64_t max_run_us, max_service_us, service_violations, coalesced;
    unsigned pending;
    /* fx-w32wake round 2: latches raised (the bit was clear), raises folded
     * into a bit already set, latch callbacks completed, latches waiting. */
    uint64_t latched, latch_coalesced, latch_completed;
    unsigned latch_pending;
};

/* Call init once in thread context before publishing IRQ producers; repeat
 * calls are harmless. Queue never allocates or logs, and returns false on
 * overflow/uninitialized use (counted, reported by the worker). Callback
 * storage must remain valid until completion. Drivers carry their own
 * generation with each request and reject stale completions.
 *
 * Callbacks run with IF=1. Each must return or call kwork_yield within 1 ms;
 * this non-preemptible kernel cannot interrupt a single long callback.
 * The worker also yields after every callback, so short callbacks cannot
 * accumulate into an unbounded batch. */
int kwork_init(void);
CKM_EXPORT_RETAINS(kwork, kwork_cancel_matching) bool kwork_queue(kwork_fn fn, void *arg);
/* fx-kmod KM10.7, the analogue of Linux cancel_work_sync (kernel/workqueue.c
 * v6.12 4355-4370): kwork_cancel_matching removes the queued entries whose
 * callback and argument both match and returns how many (any context);
 * kwork_flush_matching waits (task context, bounded to one second) until the
 * entry the worker is running no longer matches. It returns false when called
 * from the worker itself or on timeout. Both ignore other entries. */
CKM_EXPORT unsigned kwork_cancel_matching(kwork_fn fn, void *arg);
CKM_EXPORT bool kwork_flush_matching(kwork_fn fn, void *arg);
/* fx-w32wake round 2: level-triggered deferred work that cannot be dropped.
 * kwork_queue needs a ring slot and returns false when the ring is full; a
 * caller that ignores that loses its notification. A latch is the caller's
 * own storage with a raised bit, as a Linux irq_work or tasklet (kernel/
 * irq_work.c v6.12 irq_work_claim: the PENDING flag; include/linux/
 * interrupt.h: "If tasklet_schedule() is called, then tasklet is guaranteed
 * to be executed ... at least once after this") and a Windows DPC object
 * (KeInsertQueueDpc queues the caller's object unless it is already queued):
 * kwork_latch_raise sets the bit, links the latch and wakes the worker. It
 * takes no ring slot, allocates and logs nothing and has no failure path;
 * any context, IF=0 included, also before kwork_init (the worker's first
 * turn finds it). Raises while the bit is set fold into it. The worker
 * clears the bit before the callback, so a raise from then on, also from the
 * callback itself, is a new turn: state published before a raise is always
 * seen by a callback that starts after it.
 * A raised latch runs at the worker's next turn; only a ring entry that
 * waited through a latch's turn goes before it (the two alternate while both
 * have work, so a latch that raises itself cannot keep the ring waiting).
 * The callback runs as any other work (IF=1, 1 ms budget, kwork_yield). The
 * latch and its callback are static kernel storage: there is no cancel, and
 * the service is not exported to modules. Initialise with KWORK_LATCH. */
struct kwork_latch {
    kwork_fn fn;
    void *arg;
    struct kwork_latch *next;      /* raised list; owned by core/work.c */
    bool raised;
};
#define KWORK_LATCH(fn_, arg_) { .fn = (fn_), .arg = (arg_) }
void kwork_latch_raise(struct kwork_latch *latch);
/* Count represented by the current callback, saturated at UINT32_MAX. A
 * notification during execution reserves a later turn rather than chaining. */
unsigned kwork_notifications(void);
/* IRQ notifications use this worker; its own serial records must not wait
 * for UART space and thereby block the notification consumer. */
bool kwork_current(void) __attribute__((weak));
void kwork_yield(void);
bool kwork_run_one(void);          /* worker step, also usable by host tests */
void kwork_snapshot(struct kwork_stats *out);

#endif
