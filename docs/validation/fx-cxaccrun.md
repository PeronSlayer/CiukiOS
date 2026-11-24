# Acceptance guest-time budgets and timeout task dumps

Directive: `docs/directives/fx-cxaccrun.md`.

QEMU's [icount documentation](https://www.qemu.org/docs/master/system/invocation.html#icount)
explains that instruction-count virtual time can differ from host time;
`sleep=on` does not force a busy guest to run at host speed. The previous
host-only acceptance budgets therefore rejected progressing guests under load
(the measured 0.47 rate in `fx-hungdump.md`).

Acceptance timeout budgets use serial absolute `tick_ms`, `window_tick_ms`,
`start_ms` and `end_ms` fields. Duration-only `ms` fields are excluded. Samples
use host monotonic arrival times, never the wall clock. The highest timestamp
on a line is used; older/duplicate timestamps cannot move the sample anchor
backwards. A loader CPU banner starts a new clock epoch; the previous measured
rate and accumulated case time survive reboot, while raw sample anchors reset.
At least one host second
between advancing samples is required to estimate a rate, avoiding FIFO batch
noise. Observed intervals are interpolated; only the unobserved tail is
extrapolated, so a new rate cannot reprice a whole earlier slow interval.
The conversion rate defaults to 1 until calibrated and is bounded to
0.1..4 guest seconds per host second: each budget is between one quarter and
ten times its nominal host duration, including a guest that stops emitting
records. This policy applies to the outer case budget, every step phase,
fallback waits, wizard page limits, visual barriers and screen-settle limits.
(fx-accsleep, 2026-11-24: a step's own settle and action sleeps are no longer
charged to its timeout; see `fx-accsleep.md`.)
Input pauses, key holds, visual stability/poll intervals and the diagnostic
collection window remain host time. Download progress retains its existing
payload-only renewal policy, with guest-rate conversion of its timeout.
`screen_settle` retains its existing pacing semantics: reaching its bound
records `screen_settle=timeout` and proceeds to the screen oracle. This is
not a failed step; failed visual barriers do request a dump.

The [QEMU 9.2 QAPI input schema](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/qapi/ui.json)
defines `send-key` with simultaneous qcode values and a millisecond hold time.
The [PS/2 implementation](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/input/ps2.c)
emits the special SysRq code for Print Screen while Alt is down; CiukiOS's
`drivers/i8042.c` maps that code and the existing hungtask filter consumes T.
Send `alt`, `print`, `t` in that order, and keep serial collection running for
up to ten host seconds before taking the failure screenshot. Retain the
request outcome and hungtask lines with each timed-out step; a missing dump
or QMP error must never turn a timeout into a pass. Existing private-input
screenshot suppression still applies. A fallback is a timeout attempt too:
collect its dump before issuing fallback actions.

Registry and accounts services join the existing 10-second critical-task
threshold because desktop and logon requests depend on them. No ABI change
or new panic path is needed.

The existing detector's dependent-wait classification follows Linux's
[hung-task detector](https://raw.githubusercontent.com/torvalds/linux/v6.12/kernel/hung_task.c).
Linux's [SysRq implementation](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/tty/sysrq.c)
maps T to task-state output and W to blocked tasks. Those mechanisms already
exist in CiukiOS; this change requests T and extends only the critical-name
policy, rather than changing wait classification or enabling panic behavior.
