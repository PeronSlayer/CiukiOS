# fx-safefirst: first boot in Safe Mode, OWNER COMMIT held by a starved reader

Directive: `docs/directives/fx-safefirst.md` (in git history). Evidence: QEMU `acc-safe-restart-shutdown`
on image `080f5cac` (build `8030b9b2a`). It failed at `s1-welcome` at 04:25 and passed when
rerun on the same image at 05:13. The defect is a race.

## What the failing serial shows

- `[dosvm] image verify stage=start bytes=54710272` at about 7 s. The background UNIFIED.IMG
  check (fx-4b, `src/kernel/vm/dosvm_image.c`) runs in the kernel task `dos-image` at `P_IDLE`.
  It starts 5 s after the first full frame, which is the logon screen.
- `[owner] store open ... fresh=1`, then from about 18.5 s PID 1 writes the OWNER COMMIT (op=2).
  The OWNER service is served from PID 1's maintenance turn (`owner_service.c`, `supervisor_poll`).
- From about 25 s until the end of the run (more than 350 s):
  - `publication_retry task=pid1-reaper#2 op=truncate phase=guard` and
    `task=startup-log#17 op=write phase=guard`, about 1950 attempts per second each;
  - `writer_stall drive=C state=free hold=none turn=0/0 gate=2 queued=1 readers=1`;
  - `[cpu] idle_pm=0`: no `P_IDLE` task ran at all. The CPU was taken by pid1-reaper (34 %),
    startup-log (32 %) and the storage-writer (18 %).
- `[accounts] OWNER timeout op=2 ... elapsed_ms=60000` and `first-boot step=commit error=-11`.
  After that, accounts logs nothing more: its next C: operation waits behind the gate.
  Repeated `(step, errno)` pairs are logged only once.
- `[logon] screen unavailable` at 30 s, because ACCOUNT never answered.

The passing rerun (`5fbabc40`) has the same entropy-sid EAGAIN retry, the same three
`OWNER refused op=10 result=-2` (BINDING before the store exists) and the same `store open
fresh=1`, at the same serial lines (328 and 355). Those steps are identical in the passing and
failing runs, so they cannot be what decides the outcome. What differs is whether the verifier
is inside one of its 64 KiB reads of C: when the COMMIT's publication step runs. The verifier
pauses about 3× its read time between blocks, so the overlap happens or not by timing.

## Root cause

f1-89 Amendment 1 item 4 makes a publication step wait for in-flight open-file readers. A
refused step also closes reader admission (the fx-23 gate). Reservations, tickets and the
writer turn name their holder for priority inheritance (f1-98, `fs_depend` → `ksync_depend`).
In-flight readers named nobody (`drive_holder`: "nobody is named for them").

The losing interleaving:

1. `dos-image` (P_IDLE) is admitted and starts a C: read (`readers[C]=1`). It is preempted
   or completes its device wait, and is then ready at level 0.
2. PID 1's OWNER COMMIT truncate and the startup-log write reach their guard. `guard_busy`
   is true while `readers!=0`, so they open the gate and poll `transaction_guard_wait`.
3. The two pollers and the storage writer keep every normal level busy. `P_IDLE` has no
   starvation dispatch (`task.c starvation_eligible`), so the reader never runs again.
   `readers[C]` stays 1, and the gate keeps every later C: reader and ticket out.
4. PID 1 never returns from `owner_service_poll`, so no OWNER request is answered after that.
   Accounts times out at 60 s and then blocks on C: itself. Logon goes to "unavailable".

The drive writer turn is not involved (`turn=0/0`).

**Lanes.** None of the lanes merged since 2026-11-16 created the defect. The missing edge dates
from f1-89/f1-93/f1-98. The idle-class reader inside the first-boot window comes from fx-4b
(2026-10-23). fx-ownerlivelock (7ed37ff5e: digest passes rerun under the writer turn, up to 4
passes) and fx-ownertimeout (da1a741cf: 60 s OWNER waits, first-boot backoff) lengthen
first-boot OWNER work on C:. My inference, which no bisect confirmed, is that they made the
overlap more likely. In October the provisioning committed right after the verifier started.

## Fix

**Kernel (`src/kernel/fs/vfs.c`, `vfs.h`).** Every wait caused by an in-flight read now lends
the waiter's priority to the reading task, using the f1-98 mechanism. This copies what Windows
and Linux do for the same priority inversion: boost the low-priority holder while a
higher-priority task waits for it. The changes:

- `struct vfs_reader` records `token=fs_task_token()`. `reader_end` calls
  `fs_depend_release(&v->readers[drive])`.
- `guard_depend` (new, used by `transaction_guard_wait`) names, in the order `guard_busy` checks
  them: the reservation or metadata holder, then the ticket served before the gate, then an
  in-flight reader.
- `reserve_file_request` also names reserved holders (express reservations), the gating step
  (`ticket_gated`), and readers for incompatible tickets.
- `file_wait_locked`, `vfs_file_wait_locked` and `wait_unturned` name the reader of a busy
  shared description, the holder or ticket, or the gating step.
- `guard_gate` records `gate_token[d]` (the task that opened the gate) and releases its edges
  when it closes the gate. Readers held back by the gate therefore lend to the step, which lends
  to the reader. ksync donation is transitive and refuses cycles.

The verifier keeps its idle class and its pacing. It is raised only while a waiter depends on its
read. Safe Mode semantics are unchanged.

**ACCOUNT (`apps/accounts/server.c`).** While closed, the service answers EAGAIN
(`acct_server_closed_status`) as long as no open attempt was refused for good. That covers a
first-boot provisioning in progress and transient refusals being retried. It answers EIO only
after a definitive refusal, as before. The first-boot backoff itself is unchanged. It retries
transient results with no deadline; in the trace it stopped only because ACCOUNT was blocked on
C: by the kernel defect above.

**LOGON (`apps/logon/coordinator.c`, `links.c`, `ui.c`).** A LIST answered EAGAIN by ACCOUNT
itself (`lgn_auth_request.answered`, so not a transport failure) keeps the starting screen with
"CiukiOS is preparing the user accounts. The first start can take a few minutes." (Italian
catalog updated). Transport silence shorter than `LGN_PREPARING_SILENCE_MS` (120 s, twice the
60 s OWNER work bound) after such an answer does not start the unavailable rule. Any other
ACCOUNT answer ends the preparing state, and EIO still reaches "Logon is not available" after
30 s.

## Sources

- Microsoft, Priority Inversion: Windows resolves it by boosting the low-priority ready threads
  that hold what others wait for. https://learn.microsoft.com/en-us/windows/win32/procthread/priority-inversion
- Microsoft, Priority Boosts. https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts
- Linux, RT-mutex implementation design: transitive priority inheritance to the owner of the
  awaited resource. https://docs.kernel.org/locking/rt-mutex-design.html
- CiukiOS f1-98 (`src/kernel/core/sync.c` `ksync_depend`, `src/kernel/fs/fs_port.h`
  `FS_DEPEND_*`): the existing mechanism reused here.

## Host evidence

- `tests/host/fs/test_reader_inheritance.c` (group `reader-inheritance` in
  `scripts/test/host_fs_tests.sh`) forces the losing interleaving deterministically. A writer is
  admitted and parked between steps, the "idle" reader parks inside its device read, and the
  writer is released into its guard. Six cases:
  - the data publication guard of the trace;
  - mkdir;
  - delete;
  - truncate;
  - a reader held back by the gate;
  - a busy shared description.

  Each must name its holder, and the holder must release the edge. With the old `vfs.c`, all 6
  fail (`named=0`). With the fix, all pass.
- `tests/host/scheduler_priorities_test.c` `idle_reader_inheritance_test`: on the production
  scheduler and sync graph, a P_IDLE reader beside a polling level-7 task never finishes its
  5 ms in 2 s without the edge, and finishes in 15 ms with it.
- `tests/host/security/logon_service_test.c` `safe-first-boot` uses the production LOGON,
  ACCOUNT and kernel host. In Safe Mode, the first-boot provisioning is refused transiently for
  45 s. ACCOUNT answers EAGAIN, LOGON stays starting with the preparing text and never shows
  unavailable, then shows Welcome after the commit. EIO still leads to unavailable. Against the
  old answer (EIO) the scenario fails.
