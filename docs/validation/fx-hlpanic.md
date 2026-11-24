# fx-hlpanic — "sync: blocking operation outside thread context" during Half-Life

Directive: `docs/directives/fx-hlpanic.md`. Integration head 710c8242e (upd12r), trial machine boot 73,
2026-11-24. Code: `src/kernel/core/render3d_transport.c` (the fix), `src/kernel/core/output.c` (panic
records), contract comments in `drivers/video/render3d.h`, `drivers/video/render3d_native.c`,
`drivers/video/s3savage/savage3d_owner.c`, `drivers/video/unichrome/unichrome3d_owner.c`,
`drivers/fbdev.c`. Host tests: `tests/host/render3d_atomic_test.c` with `render3d_atomic_sync.c`
(`tests/host/test_render3d.py` `test_admission_atomic_context`), `tests/host/render3d_worker_test.c`,
`tests/host/panic_records_test.c` (`scripts/test/host_kernel_tests.sh`).

## 1. Evidence

Boot 73's network log and boot 74's `[prevboot] [blackbox]` (private logs, not in the tree):

- Half-Life (pid 56) left its launcher's "new game" dialog; the menu's present lease was revoked
  (`present_lease=revoke token=40638`), the desktop granted the engine a 640x480x16 lease
  (`present_lease=grant ... token=44311 mode=273`, the desktop's `Display op=513` call took 1718 ms),
  the engine presented its first CPU frame, and the display-marker task ran the Savage 2D activation
  for the new mode, ending with `[accel] savage ready us=1018193 ... poll_us=18612323`.
- The black box ends there; the network log's emergency drain lost 304 records after it, then shows
  the engine's QGL lookups of every `opengl32.dll` export, the last `wglSwapBuffers`, then
  `CIUKI_TEST ... probe=panic event=PANIC vector=none reason=sync:_blocking_operation_outside_thread_context`.
  The next step of a Quake-family GL start after its lookups is the pixel format and
  `wglCreateContext`, whose metadata QUERY (fx-glqual) enters `w32_render3d_call`.
- The PANIC record named no task and no caller (fixed by section 4).
- No paging in that boot: every `[pager] stats` has `out=0 in=0`, `[mem] ledger ... swap_used=0`.

## 2. Cause

`sync.c` `thread_context()` panics when a kmutex or kwait primitive runs with IF clear or without a
running task. fx-cxrevdisp (8ee9a13fb, merged 19f156f86 on 2026-11-24) moved the bound owner's
admission answer into `irq_save` sections of `core/render3d_transport.c`:

- `admission_unpublished()` wrapped `admission_pending()` in its own `irq_save`;
- `w32_render3d_call`'s cached QUERY called it inside the snapshot section;
- `w32_render3d_poll` called it inside the QUERY completion section and called `admission_pending()`
  inside the end-of-poll section.

`admission_pending()` → `render3d_native_pending()` → `render3d_backend.admission_pending` =
`savage3d_owner_admission_pending()` (Unichrome: `uc3d_owner_admission_pending()`), whose last step is
`fbdev_render3d_mode_refused()`, which takes the fbdev presenter kmutex. It reaches that step while the
current mode's admission is in progress (a 2D activation or 3D pin, the owner's own revalidation, or the
boot qualification): exactly the state after the engine's mode change and the Savage 2D activation.
Both owners documented the predicate as "no wait".

The upd12r kernel (`build/f0/VMM.ELF` of 710c8242e, `objdump -d`) shows the chain:
`admission_unpublished` c02da860 `pushf; pop %esi; cli` ... `call render3d_native_pending` (c02da895);
`render3d_native_pending` c03e91a0 `call *%eax`; `savage3d_owner_admission_pending` c0423f00
`call fbdev_render3d_mode_refused` (c0423ffd); `fbdev_render3d_mode_refused` c0329280 `call kmutex_lock`
(c0329296); `kmutex_lock` c02ed740 → `mutex_acquire` c02ed220 (`thread_context` inlined) → `panic`.

## 3. Fix

Linux forbids sleeping in atomic context: "Mutexes may not be used in hardware or software interrupt
contexts such as tasklets and timers" (https://docs.kernel.org/locking/mutex-design.html, Semantics);
functions that sleep "you can never call them while holding a spinlock, or with preemption disabled"
(https://docs.kernel.org/kernel-hacking/locking.html, "What Functions Are Safe To Call From
Interrupts?"). Where Linux needs, under a lock, a value whose reading may sleep, it reads it outside
the lock and rechecks inside (`futex_wait_setup`, kernel/futex/waitwake.c v6.1: "Access the page AFTER the
hash-bucket is locked", `futex_get_value_locked` with page faults disabled, `get_user` after
`futex_q_unlock` and retry).

`core/render3d_transport.c`:

- `admission_pending()` (the owner, may sleep) runs only with interrupts enabled. Its "pending"
  answer sets the tag (`admission_generation`) and counts `admission_marks` under its own short
  section.
- `admission_tagged(owner)` is the section-safe verdict: the owner's answer sampled by the caller, or
  the tag for the current generation. It never calls the owner.
- Cached QUERY: a zero-feature snapshot asks the owner after its section, then takes the snapshot
  again; the answer and its verdict still come from one section (two passes at most). A refresh
  between the passes is seen by the second snapshot (the new caps); after the verdict it changes
  nothing (fx-cxrevdisp's property).
- QUERY completion on the worker: the owner is asked before the section that binds the verdict to
  the reply; only the worker clears the tag, at the end of its poll.
- End of poll: the owner is asked before the section that publishes the caps and may clear the tag.
  A "pending" answer anyone got since the poll's first sample (`admission_marks`) keeps the tag: that
  admission may have finished after this poll's refresh. This is stricter than the in-section call it
  replaces (an admission that started and finished within one poll kept no tag before).

The contract is written where the predicate is declared and implemented: `render3d.h`
`admission_pending` "may sleep ... never inside an irq_save section", `render3d_native.c`, both owners,
`fbdev_render3d_mode_refused`.

## 4. Panic records

Every panic path (`panic`, `panic_frame`, `df_handler` in `core/output.c`) writes two DATA records
before its PANIC record; the PANIC record keeps its grammar and stays last. Both go through
`rec_emit_panicsafe`: the serial line, the black box (`blackbox_panic`) and the network log's panic slots
(`netlog_panic_record`, sent by the emergency drain), so the next boot's `[prevboot]` replays them.

```
CIUKI_TEST ... probe=panic event=DATA group=context task=<name>#<id> if=<IF at entry> state=<task state>
    crit=<function that opened the outermost irq_save section, or none> crit_site=<its address>
    crit_owner=<interrupt owner or -> holds=<preempt holds> sys=<last syscall nr>:<op> inside=<0|1>
CIUKI_TEST ... probe=panic event=DATA group=stack ebp=<frame> calls=<ret0>,<ret1>,...   (at most 8)
CIUKI_TEST ... probe=panic event=PANIC vector=none reason=...                            (unchanged)
```

- `if`, `state` and `crit` say which `thread_context` condition failed and in which section: for the
  trial's panic they would have read `if=0 crit=w32_render3d_call` (or `w32_render3d_poll`). `crit` is
  reported only when the panicking context had IF clear; with IF set the open section is `panic()`'s own
  `irq_save` and the record says `crit=none`.
- `calls`: the EBP walk of the current kernel stack, `panic()`'s caller first (an exception: the
  faulting EIP, then the faulting frame's chain; a user or V86 frame: the EIP only). The walk reads only
  frames inside the current task's `KSTACK_SIZE` stack (the boot stack before the scheduler), strictly
  upward, as `core/hangdiag.c`'s stack line, so it cannot fault on the panic path. Symbolise offline
  with the image's full ELF (`kernel_full_sha256` in `build-manifest.json`):
  `addr2line -f -i -e build/f0/VMM.ELF <calls...>`.
- Each record stays under the 240-byte record limit (the context text is cut at 170 bytes, least
  important fields last), so a long name never turns into `record_overflow`.
- Linux prints the equivalent facts for the same class ("BUG: sleeping function called from invalid
  context", `in_atomic()`, `irqs_disabled()`, pid, name, then `dump_stack()`; kernel/sched/core.c v6.1
  `__might_resched`), but warns and taints instead of stopping; see "Decision needed" below.

## 5. Class audit

Method (one-off scratch tool, not committed): `objdump -d` of the upd12r `VMM.ELF`; direct call graph
plus indirect calls resolved by the struct field named on the call's source line (`addr2line`) against
`.field = function` initialisers; the closure of functions that can reach `thread_context`
(`mutex_acquire`, `wait_until`, `kmutex_*`, `kwait_wait*`); per function a forward dataflow of IF
(`cli`/`sti`, `popf` of a tracked saved EFLAGS, irq_restore's `test $0x200` branch resolved from the
saved value through registers and frame slots); every call made with IF definitely clear to a function
of the closure is a candidate. `serial_evidence_begin` (waits only with IF set in a running task) and
the noreturn panic path are excluded.

- Validation on identical kernel flags (`scripts/build_kernel.py` CFLAGS): the 710c8242e
  `render3d_transport.c` object gives exactly the four sites of section 2; the fixed object gives none.
- Display, present, accel, render3d and lease code of the whole upd12r kernel: no other candidate.
  Three candidates there were rejected on review: the DOS full-screen VBE status chain
  (`dosvm_fullscreen_status` → `dosvm_vga_status` → `dosvm_vbe_update` → `display_fullscreen_vbe`) is
  infeasible (`dosvm_vga_status` calls `dosvm_vbe_update` only when `!fullscreen || !vbe_hardware`, the
  hardware call needs both); `kernel_reboot`'s `ops->record` and the V86 `ops.memory` matches were field
  names of unrelated structures.
- IRQ handlers (`irq_set_handler` and `irq_chain_add` registrations) entered with IF clear: no
  candidate. Timer callbacks run in the device-work task with IF set (`ktimer_run_one` returns at once
  when IF is clear), so they are not in this class.
- Elsewhere (63 candidates, not in this directive's scope): artifacts of the analysis where checked
  (`fs_lock_take` restores IF before `kwait_wait_ticket_until`; lwIP `event_wait` restores it through
  `sys_arch_unprotect`), and two same-class defects found by reading the source, listed under
  "Decisions needed" in `build/codex/fx-hlpanic-report.md`: `proc_wait_word` (`WaitOnAddress`) calls
  `copy_from_user` inside `irq_save` (it can page in, wait for an address-space mutation or take a
  section view's kmutex); `task_exit` calls `proc_task_exiting` → `w32_thread_died` after `cli()`.
  The DOS VM monitor paths (guest memory transfers that may page in, COM waits) need their owner's
  review.

## 6. Verification

See `build/codex/fx-hlpanic-report.md` (commands and exit codes). In short: the new harness stops with
the trial machine's panic text on the 710c8242e transport in all three scenarios and passes on the fix;
the worker harness's owner stub now asserts it is never called inside a section (it aborts on
710c8242e); the panic-records test covers `panic`, `panic_frame`, `df_handler`, bounds and sinks.
