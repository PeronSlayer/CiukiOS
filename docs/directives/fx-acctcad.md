# fx-acctcad: Esc on the Ctrl+Alt+Del security screen sometimes never returns to the session

- **Written:** 2026-11-03 20:55 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acctcad`, branch `wt/fx-acctcad` from `wt/beta-img16` (`dbc67398e`).

## Evidence

acc-t23 on beta-img16 (std `efc55365`), case `acc-accounts`, run `a7579c1d`. The case passed on beta-img15 (`a43d4e1c`, run `d0df3a7c` under `/home/peronslayer/Desktop/CiukiOS-wt-beta-img15/build/test-runs/acc-t23/`), so it is intermittent.

Copied, read-only, to `/home/peronslayer/Desktop/CiukiOS/build/codex/evidence-fx-acctcad/`:
- `serial.log`
- `qmp.log`
- `result.json`
- `screen-36-fail.png`

The steps are in `tests/suites/acc-t23.json` (search `cad-menu`, `cad-return`). Esc is sent once the `[logon] screen security` and `[logon-ui] view mode=security view=menu` records appear, after a 1 s settle. `cad-return` then waits 60 s for `[security] console leave session=<bob>` and `[logon] screen hidden`.

**Serial, lines 1954–1976.**
1. The session unlocks after the screen saver: `console leave session=2`, `screen hidden`, `console restored ms=77 count=3`.
2. About 0.1 s later, Ctrl+Alt+Del logs `[security] secure attention source=keyboard result=-16`.
3. Then, in this order:
   - `[logon] screen security`;
   - `[logon-ui] view … menu`;
   - only after those two: `[security] console enter session=2 reason=attention` and `console concealed … count=3`.

The view record precedes the console switch, so the harness's Esc can arrive while the secure console is still being entered. After that, nothing ever leaves the security screen.

Throughout the run, the limited user's desktop (pid 13) also logs `[win32] service pid=13 action=connect service=2 error=5` many times per second: 1,978 lines here, 830 on the passing img15 run. Find out what keeps retrying, and whether that load affects timing.

## Scope

1. **Find the root cause.**
   - What `result=-16` means here (EBUSY from a secure attention that overlaps the previous console restore?).
   - Why the security view is reported before the console is entered.
   - Where the Esc went: lost, delivered to the session desktop, or consumed by a view not yet focused.

   Compare with Windows NT/XP Winlogon: the SAS switches to the Winlogon desktop and only then shows the Security dialog; input reaches only the active desktop, and Cancel switches back. Microsoft's documentation on SAS, Winlogon desktops and `SwitchDesktop` is the reference. Cite it in `docs/validation/fx-acctcad.md`.
2. **Fix it in CiukiOS.**
   - A secure attention that arrives during a console transition is either queued or completed, never half-applied.
   - The security view is announced only once it can take input.
   - Keys typed during the transition reach the security view, or are discarded by a documented rule that the view's ready record makes observable.
   - Change the harness only if the defect is proven to be in the harness, and record the reasoning.
3. **Fix the `service=2` connect retry loop** of a limited user's desktop: bounded, backed-off or event-driven, with a correct Access Denied handling.
4. **Audit the class:** other console transitions (screen saver unlock, lock, logoff, switch user, shutdown dialog) for input delivered before the target is ready.
5. **Tests** (`nice -n 19`):
   - host tests for a SAS overlapping a console restore, and for Esc arriving before and after the view is ready;
   - the security and logon host suites;
   - `scripts/test/host_kernel_tests.sh`, if kernel files change.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-acctcad-report.md`.
