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
    /* fx-irqchain round 2: raised latches withdrawn by their owner
     * (kwork_latch_cancel, kwork_latch_cancel_sync), and raises dropped while
     * the owner's kwork_latch_cancel_sync had the latch disabled. At rest
     * latched == latch_completed + latch_cancelled + latch_pending. */
    uint64_t latch_cancelled, latch_dropped;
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
 * The callback runs as any other work (IF=1, 1 ms budget, kwork_yield).
 * Initialise with KWORK_LATCH; the latch and its callback must stay valid
 * while the latch is raised or its callback runs (the worker settles the
 * turn in the latch when the callback has returned).
 *
 * fx-irqchain round 2 (lead decision 2, docs/design/irq-continuations.md
 * section 9): a module may own a latch. The raise is exported and retains
 * the latch, its callback and its argument (KM10.7: kwork_references counts
 * a raised or running latch whose storage, callback or argument lies in the
 * module, and the unload is refused while it does); the owner releases it
 * with the calls below, the analogues of Linux v6.12 kernel/workqueue.c:
 *   kwork_latch_cancel       cancel_work ("If @work is pending, it's
 *     dequeued"; does not wait): withdraws a raised latch, any context;
 *     true when it was raised. A callback already running is not touched.
 *   kwork_latch_flush        flush_work ("Wait until @work has finished
 *     execution. @work is guaranteed to be idle on return if it hasn't been
 *     requeued since flush started"): task context; waits for the turn that
 *     is raised and the callback that is running when it is called, not for
 *     turns raised afterwards.
 *   kwork_latch_cancel_sync  cancel_work_sync ("Cancel @work and wait for
 *     its execution to finish. This function can be used even if the work
 *     re-queues itself ... On return ... @work is guaranteed to be not
 *     pending or executing ... as long as there aren't racing enqueues"):
 *     task context; withdraws the latch, waits for a running callback and,
 *     as __cancel_work_sync does with WORK_CANCEL_DISABLE, drops every raise
 *     made meanwhile (the callback's own included), then accepts raises
 *     again. The owner stops its interrupt source first; a raise after the
 *     return is a new turn.
 * The two waits are bounded to one second and return true when the latch is
 * quiet (for cancel_sync: neither raised nor running on return); false on
 * timeout or when called from the work thread for a callback it is itself
 * running, which it cannot wait for. Linux returns whether the work was
 * pending (cancel_work_sync) or whether it waited (flush_work); an unload
 * needs "quiet", and kwork_latch_cancel gives "was raised". The latch must
 * stay valid during a wait. A caller destroyed while kwork_latch_cancel_sync
 * waits (at most that second) leaves the latch disabled: raises are dropped
 * until its owner is unloaded. */
struct kwork_latch {
    kwork_fn fn;
    void *arg;
    struct kwork_latch *next;      /* raised list; owned by core/work.c */
    bool raised;
    uint8_t disabled;              /* kwork_latch_cancel_sync in progress (depth); owned by core/work.c */
    uint32_t settled;              /* turns run to their end or withdrawn; owned by core/work.c */
};
#define KWORK_LATCH(fn_, arg_) { .fn = (fn_), .arg = (arg_) }
CKM_EXPORT_RETAINS(kwork, kwork_latch_cancel_sync) void kwork_latch_raise(struct kwork_latch *latch);
CKM_EXPORT bool kwork_latch_cancel(struct kwork_latch *latch);
CKM_EXPORT bool kwork_latch_flush(struct kwork_latch *latch);
CKM_EXPORT bool kwork_latch_cancel_sync(struct kwork_latch *latch);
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
