# fx-acc3fix: Codex review findings on the lead's acceptance round 3/4 commits

- **Written:** 2026-10-29 21:12 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-acc3fix`, branch `wt/fx-acc3fix` from `wt/integ11b`.
- **Review:** `build/lead-scratch/integ11b-review-2059.md` in the main checkout; read it first.
- **Commits already judged fine:** 535a79ae3 (scheduler), 70a2e6832 (self-test) and 4aec83cb0 (CD Player).
- **Parallel work:** a Claude agent on `wt/fx-acc4` is changing the Warcraft II full-screen return and the Quake III responsiveness. Do not edit `dosvm_fullscreen.c` or the window video records. `tests/suites/acc-t23.json` may get small edits from both branches.

## Items

1. **[P1] The logon power retry must respect irreversible progress.**
   - Problem: `apps/logon/coordinator.c` retries every `EBUSY`, but `src/kernel/core/power.c` also returns `EBUSY` after storage stopped and native quiescence failed, with `UNCERTAIN` latched. Returning to Welcome then allows a logon after an irreversible shutdown step, which breaks the call 73 contract (`sdk/sysroot-overlay/include/ciuki/power.h`).
   - Fix:
     - expose QUERY through `lgn_sys`;
     - after a failed request, retry only an `EBUSY` without progress bits;
     - keep STOPPED and UNCERTAIN terminal, with the shutdown or reset diagnostic the desktop uses (`apps/desktop/client.c` around the power sequence).
   - Tests: separate no-progress, STOPPED and UNCERTAIN cases in `tests/host/security/logon_service_test.c`.
2. **[P2] An unreadable 3C3h must not corrupt the captured state.**
   - Problem: `src/kernel/vm/vga_hardware.c:57` stores the 00h that QEMU returns into `v->enable`. `virtual_vga.c` then reports a blank display (line 515) and rejects aperture accesses (line 379) after a full-screen capture or return.
   - Fix:
     - make a readable Video Subsystem Enable an adapter capability;
     - when the readback is unavailable, preserve the modelled enable state.
   - Tests:
     - extend the regression through capture and windowed rendering on the QEMU-like bus (`tests/host/dosvm_fullscreen_test.inc`; the capture at line 76 uses `card_bus`);
     - the QEMU fake also ignores 3C3h writes.
3. **[P2] The acceptance tolerates the transient concurrent-sequence `EBUSY`.**
   - Problem: four power steps in `tests/suites/acc-t23.json` fail immediately on `request by pid … refused` (power.c:750). A later successful retry should pass.
   - Fix: allow that transient refusal. Keep the native-quiescence failures, the terminal logon refusals and the completion deadlines.
   - Tests: runner coverage for a refusal followed by completion, and for a refusal without completion.
   - Edit the JSON as text, keeping its formatting.
4. **[P2] Setup power requests retry like the desktop.**
   - Problem: `apps/setup/app.c:432` (OFF) and `:616` (restart), and `sdk/libsetup/txn.c:647`, each make one request.
   - Fix:
     - add bounded retries for a no-progress `EBUSY`;
     - handle irreversible progress as terminal;
     - normalize the error reporting.
   - Tests: busy-then-success and persistent-busy, for both actions.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially, with `nice -n 19`:
  - `tests.host.security.test_logon`;
  - `tests.host.test_acceptance`;
  - the Setup host tests;
  - the dosvm full-screen tests (`scripts/test/host_kernel_tests.sh` dosvm section, or the narrowest harness that covers them).
- Write the report to `build/codex/fx-acc3fix-report.md`.
