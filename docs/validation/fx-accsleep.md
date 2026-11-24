# Acceptance step timeouts do not charge scripted settle/sleep time

Directive: `docs/directives/fx-accsleep.md` (2026-11-24). Host evidence only;
no QEMU run and no image build was part of this change.

## Defect

The acc-t23 run on image 161aa55a (build 1f26524ed, still in progress when
read) failed DOS cases with
`step start-game|enter-game|begin-game: timeout after 60 s waiting for ?`
(nine at 2026-11-24 22:50: acc-dos-biomenace, cosmo, descent, duke2, hexen,
jazz, raptor, terminal, wacky; read from `build/test-runs/acc-t23/*/result.json` of the
`CiukiOS-wt-beta-img53L` worktree). Those steps have no `wait`; their scripted
settle and sleeps exceed the default 60 s timeout (acc-dos-hexen `start-game`:
`sleep 120` then Enter; `enter-game`: settle 5, sleeps 45+4+4+4+12).

fx-cxaccrun (commit 34091423e) added to `Session._advance` an expiry check in
the `settle`, `actions` and `fallback` phases, so a step's scripted time was
charged to its timeout. Before that commit the timeout was checked only where
the runner waits for the guest. A scan of `tests/suites/acc-t23.json` finds 24
steps whose settle + action sleeps/pauses exceed their timeout, all
action-only (23 DOS steps plus `acc-uninstall-dos-custom dos-commands`).

## Semantics (restored, inside the guest-time model)

The QEMU icount documentation
(<https://www.qemu.org/docs/master/system/invocation.html#icount>, already
cited by `fx-cxaccrun.md`) is why step budgets are guest time: virtual time
under TCG/icount differs from host time. That model is kept unchanged
(`GuestTime`, its 0.1–4 rate bounds, the SysRq-T timeout dumps). What changes
is where a step budget is armed and checked:

| What | Budget | Starts | Checked |
| --- | --- | --- | --- |
| `wait`, `wait_event` | step `timeout` | step start (before settle/actions) | wait phase |
| fallback | `fallback.timeout` | fallback begins (after its dump) | the fallback's re-wait |
| low-resource dismissal, DOS `play` audio window | step `timeout` | step start | as before fx-cxaccrun |
| `wait_screen`, `screen_settle`, wizard page | their own `timeout` | when that wait starts | unchanged |
| `settle`, action `sleep`/pauses/holds | none | — | never |

`Session._arm(now)` sets the nominal host deadline to exactly
`now + seconds`, so `GuestTime.expired`'s start (`deadline - seconds`) is the
instant the wait began. No scripted time is ever added to an armed deadline;
that arithmetic was the naive fix that broke two existing tests and, with a
slow guest, moved the guest-time start to a host instant the conversion did
not describe.

A guest that stalls during scripted time is caught at the next wait: its
budget is armed at that wait's start and the stalled clock extrapolates at the
last measured rate (bounded), after which the timeout dump is requested and
collected as before.

Two behaviours are kept as they were before fx-cxaccrun because existing
tests pin them: the fallback budget includes the fallback's own actions
(`test_fallback_waits_for_dump_and_final_timeout_requests_another`), and the
low-resource dismissal counts from step start, so a `desktop` step's settle
counts against it (`test_dismissal_deadline_and_existing_failure_remain_effective`,
fx-acc-lowdisk 2026-11-04). The DOS `play` check keeps its step-start budget
(300 s covering ~33–50 s of play actions plus the audio window).

## Tests (tests/host/test_acceptance.py, GuestTimeTests)

Removed `test_action_only_step_stalls_fail_and_keep_diagnostics`, which pinned
the regression. Added:

- `test_action_only_step_sleeps_beyond_timeout_pass`: timeout 2 with
  `sleep 30`, `settle 30`, and settle 5 + 20 + key + 20, each on a fast
  (rate 4) and a slow (rate 0.5) guest emitting `tick_ms` every host second:
  the step passes after its whole script, with no dump request.
- `test_acc_dos_hexen_start_and_enter_game_shapes_pass`: the exact
  `start-game`, `graphics`, `fullscreen`, `enter-game` steps of acc-dos-hexen
  loaded from `tests/suites/acc-t23.json` (shape asserted), replayed through
  `Session` with the fullscreen records at host 124/125 s, fast and slow guest:
  all four pass, keys Enter, Esc, Enter, Enter, Enter, no dump. On the
  pre-change runner the same replay fails with
  `step start-game: timeout after 60 s waiting for ?`, the production text.
- `test_stalled_guest_fails_at_the_next_wait_with_dump`: an action-only step
  (timeout 2, sleep 30) on a guest that stops emitting at host 3 passes; the
  next step's `^never$` wait does not fail before start + 3.9 s and fails at
  start + 4 s (2 guest s at the last rate 0.5) with a complete timeout dump,
  then the screenshot.

All nine new subtests fail against the pre-change `acceptance.py` and pass
after it. Results are in `build/codex/accsleep-report.md`.
