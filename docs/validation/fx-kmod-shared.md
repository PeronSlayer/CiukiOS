# fx-kmod K1, lane "shared": shared services of the module unload

Date: 2026-11-25. Contract: `docs/design/kernel-modules.md` KM10.4 step 4,
KM10.7, 10.7.1 ("Shared services"), KM12, section 6.

## Sources

- Linux v6.12 `kernel/time/timer.c` 1726-1762, `timer_shutdown_sync`: after
  it returns the timer is not queued, its callback is not running, and any
  attempt to rearm is silently ignored; it exists for teardown where a timer
  and a work item arm each other
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/kernel/time/timer.c).
- Linux v6.12 `kernel/workqueue.c` 4355-4370, `cancel_work_sync`: cancels the
  work and waits for a running execution to finish; sleepable context
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/kernel/workqueue.c).
- Contract KM10.7 rules 1 (copy on retain) and 3, and the 10.7.1 shared
  services table (registry, takeover successors, IRQ chain, lock-order names).
- CiukiOS `arch/isr.asm` `switch_context` (frame: edi, esi, ebx, ebp, return
  address) and `core/task.c` `prepare_stack` (first frame: `task_first_entry`
  over the trap frame whose ebx/esi are the thread entry and argument).

## Decisions

1. **Timer shutdown** (`core/sync.c`). `struct ktimer` gains `shutdown` and
   `refused`. `ktimer_arm` on a shut-down timer returns at once and counts
   `ktimer_stats.rearm_refused`. The one record per timer,
   `[kmod] rearm_refused name=<NAME.CKM|-> timer=<va>`, is formatted in
   task context: arming may run in an IRQ, so a ring of 8 (timer, callback)
   pairs is drained by a `kwork` item. `kmod_owner_of(callback)` names the
   module; `-` when the callback is built in. The wait of
   `ktimer_shutdown_sync` polls once per tick (a callback is bounded to 1 ms
   by `work.h`), at most one second; from the work thread itself it returns
   false (the thread would wait for its own callback). The logic that a
   harness extracts as "F0-46 timers" (seven host harnesses cut that region
   out of `sync.c`) stays free of `klog` and `kwait`: the record function and
   the wait sit after `End F0-46 timers`.
2. **Work** (`core/work.c`). `kwork_cancel_matching(fn, arg)` removes exact
   matches and keeps the order and the ring invariants; `kwork_flush_matching`
   waits on a `kwait` woken at the end of each callback while a waiter
   exists, one second at most, false from the worker. A ring cannot hold two
   identical `(fn, arg)` pairs (`kwork_queue` coalesces), so one call removes
   at most one entry per pair.
3. **Copy on retain.** `ksync_copy_text` (`sync.h`): bounded, NUL
   terminated, `~` as the last kept character when longer. Registry
   `res[].owner` points into a per-slot 32-byte copy (`res_owner[]`), so the
   public type is unchanged; `takeover_owner` and the IRQ members hold
   copies; `same_owner` compares both sides through the stored form;
   lock-order class names are 32-byte copies (`named` flag keeps the
   named/unnamed distinction); `hd.event_source`/`event_reason` are
   `char[16]`/`char[32]`; DRI1 slot owners are `char[32]`.
4. **Scanners.** `ktimer_references`, `kwork_references`,
   `irq_chain_references` (handler), `hangdiag_references` (display reporter,
   read once as the NMI does), `gameport_references` (io callbacks and
   context of a used port), `dri1_references` (slot device address, never
   dereferenced), `ksync_order_references`/`ksync_order_forget` (init site),
   `task_references` (control block, kstack base, first-frame entry and
   argument) and `task_stack_references` (saved return address and EBP chain
   of every task except the caller). A NULL pointer never counts.
5. **Task scanners in their own unit.** They live in `core/task_scan.c`
   (through `sched_tasks()`), not `task.c`: no host test compiles the
   production `task.c`, so a scanner there could not be tested. All
   comparisons are on `uint32_t` and a stack word is addressed by its offset
   from the task's `kstack`, so the walk cannot leave that stack and the
   unit also runs on a 64-bit host.
6. **KM12.** Hang-diagnostic stack records keep their line; a second line
   `[hangdiag] stack_modules <addr>=<NAME>+0x<off>` names frames inside
   module text through the NMI-safe `kmod_symbolize`.

## Known limits

- `registry_inventory` copies carry the registry's own per-slot text (stable,
  never module memory), not a private copy: `struct registry_inventory_copy`
  sits on 4 KiB kernel stacks in several callers and cannot grow. A slot
  reused later shows its new owner to a holder of an old copy; before this
  change the same holder saw the old literal.
- The poll granularity of the two waits is one tick.
