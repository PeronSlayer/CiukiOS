# Acceptance serial statistics cap

Research and implementation decision, 2026-10-29, for
`docs/directives/fx-acc-serialcap.md` (in git history).

## Sources and decision

- Microsoft Windows 98 Resource Kit, chapter 26, “Tracking Performance with
  System Monitor”, local read-only `build/rskt/wrkc26_9.htm` in the lead's
  checkout: performance data collection and starting/stopping a log are
  separate operations; the update interval is configurable. This does not
  specify CiukiOS's logging interval.
- [Microsoft Virtual Device Adaptation Guide, Begin_Critical_Section](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/):
  a resource owner receives a temporary execution boost while holding the
  critical section. Repeated requests can legitimately produce repeated
  raises and withdrawals; they do not justify printing every task's
  unchanged priority state each time.
- [Linux printk documentation, excessive logging](https://docs.kernel.org/core-api/printk-basics.html#avoiding-lockups-from-excessive-printk-use):
  frequent console publications have execution costs; rate limiting and
  one-time diagnostics reduce those costs. No upstream code is copied.

Keep scheduler policy, donation lifetimes, accounting and the two-second
sampling/reset interval. In ordinary/acceptance boots, all automatic and
watchdog-triggered full CPU dumps share the existing one-minute budget.
Repeated watchdog requests during that budget must not wake the reporting
task. Explicit Logged/diagnostic/test boots retain their existing detailed
windows. Periodic memory snapshots move from 30 to 60 seconds; recurring
lifecycle profiles coalesce independently per profile for 60 seconds,
retaining the first captured state. Fault diagnostics retain their grammar;
repeated donation-cycle warnings receive a one-second global limit, matching
the existing pressure/context diagnostics. Evidence publications are outside
these statistics gates.

## Captured evidence

The lead's read-only `acc-t23/f627080e/serial.log` is 4,194,277 bytes for
image SHA-256
`7c01ad465503f9ab8401f3c0e412eb85007b869bf5bc97b9319e1b2f6127bfd0`.
Its last explicit guest tick is 1,215,000 ms. Rates below use that observed
boot-time span (the untimed tail makes them approximate), not host wall time
or the sum of emitted windows: suppressed windows still reset accounting.

| Record | Count | Approximate records/guest second | Emitter |
| --- | ---: | ---: | --- |
| `[cpu] task=` | 25,002 | 20.58 | `core/cpustat.c:cpu_emit` |
| desktop task subset | 6,744 | 5.55 | same full task-list traversal |
| storage task subset | 1,443 | 1.19 | same full task-list traversal |
| `[mem] ledger snapshot=` | 1,930 | 1.59 | `core/ledger.c:record_snapshot` |
| `[mem] activity snapshot=` | 1,150 | 0.95 | same snapshot |
| `[sched] inherit from=` | 937 | 0.77 | `core/cpustat.c:cpu_emit`, collected by `cpu_inherit` |
| storage-writer inheritance subset | 585 | 0.48 | same bounded inheritance buffer |
| `[desktop] stall` | 597 | 0.49 | desktop observer, requesting `cpu_stall_record` |

For a strictly timestamp-bracketed count, log lines 170 through 39,016 lie
between ledger ticks 1,737 and 1,215,000 (1,213.263 seconds). That interval
contains 6,702 desktop rows (5.524/s), 1,437 storage rows (1.184/s), 1,904
ledger rows (1.569/s), 1,134 activity rows (0.935/s), and 583 storage-writer
inheritance rows (0.481/s).

There are 481 emitted CPU windows. Of 6,744 desktop rows, 6,738 show base
and effective priority 7 with no boost. Per-task adjacent rows have only
nine observed state changes. The log is a repeated snapshot, not evidence
of thousands of desktop priority transitions. A host replay additionally
checks that repeated reservation polling does not recreate inheritance.

`8c81f8530` introduced the watchdog-forced CPU dump. `4604719f1` added the
per-task priority rows and `19362abc3` the 30-second ledger. `338ae94ff`
(merged by `6393a354a`) limited automatic normal-boot statistics but left
`forced || automatic || logged`: every watchdog request bypassed the
limit. The captured boot flags `0000012e` contain none of VERBOSE,
DIAG_VERBOSE or TEST_REQUEST. Its 72 memory snapshots comprise one
boot-end, 40 periodic and 31 audio-active snapshots, including repeated
audio-active captures about one second apart. There is no evidence that a
new security integration introduced a per-priority-change emitter.
The desktop observer's 500 ms repeat rule dates to `c349eeca1`; the CPU
emitter's latest change before this fix is the October 25 integration.
The earlier successful case's log was not supplied, so the change in
watchdog incidence between the two runs cannot be attributed to a specific
later security merge from this capture alone.

## Evidence compatibility and audit

`tests/suites/acc-t23.json` and `scripts/test/acceptance.py` consume loader,
kernel start, logon, desktop readiness/display/window/focus, application,
installer, inventory, media, security, power and DOS performance records.
They do not predicate on `[cpu]`, `[mem]` or `[sched]` statistics.
`scripts/test/selftest_report.py` consumes `CIUKI_TEST v=1 ... probe=selftest
event=BEGIN|DATA|PASS|FAIL|SKIP|END` records; `[selftest]` desktop submissions
remain separate. None of those formats or publication paths change.

All kernel emitters of the three audited prefixes are in `cpustat.c`,
`ledger.c`, `reclaim.c`, and `sync.c`. CPU task/summary and scheduler
overrun/inheritance/producer/share/firmware records share admitted windows.
Memory pressure and pinned-context diagnostics are already limited to one
per second; reclaim episodes already coalesce to one summary per second.
Accounting mismatch records report actual failures and stay protected.
Explicit boot/probe/hardware-check/VM-created/VM-teardown ledger requests
remain state-change/on-demand evidence. Lifecycle profiles are bounded
individually; pending captures are not overwritten by repeat events.

Host verification and remaining integration evidence are recorded in
`build/codex/fx-acc-serialcap-report.md`. The lead must rebuild and rerun
`acc-quake3`; host results do not demonstrate installer completion.
