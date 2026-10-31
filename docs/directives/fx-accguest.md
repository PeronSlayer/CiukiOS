# fx-accguest: acc-accounts item 15 never resets the Guest password

- **Written:** 2026-10-31 17:40 by the lead. Implementer: the next free Claude agent, or Codex after 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-accguest`, branch `wt/fx-accguest` from `wt/integ-beta`.

## Evidence

The case `acc-accounts` fails item 15 on Beta images `847d5a3b` and `ee36794b`. Run `293306ac` (`/home/peronslayer/Desktop/CiukiOS-wt-beta-img5/build/test-runs/acc-t23/293306ac/`) stops at step `guest-pw-done`: no `[accounts] manage op=password caller=1000 target=501 type=guest result=0` record within 120 s.

The failure screen is `build/lead-scratch/acct-fail-293306ac.png` on main:
- User Accounts is open with "Guest (Guest, off)" selected, and the account is still off.
- No password dialog is open.
- "Change the name", "Change the account type" and "Delete the account" are disabled for Guest.

The case's route is `guest-select` (Tab Tab Down) followed by `guest-pw` (Tab ×4, Enter, then the password twice). The route assumes a fixed Tab order. Disabled buttons drop out of the Tab order, so four Tabs probably land on "Turn on the account", not "Reset the password".

## Scope

1. **Establish the intended Windows XP-class sequence** for the Guest account:
   - turn the account on;
   - set its password, if the user-security contract requires one (`docs/design/user-security-contract.md`, sec-user-04 and sec-user-06);
   - log on as Guest.

   Check what the dialog does on each of these steps, including focus after each step and the confirmation dialogs.
2. **Fix the case so it does not depend on disabled-button positions.** Options:
   - keyboard mnemonics or accelerators in User Accounts, as Windows dialogs have (preferred if missing, since that is also an accessibility gap);
   - or explicit waits for a `[control]` record naming the focused or activated control.

   Add the records the dialog needs, rate-limited and in the existing `[control] accounts` style. Fix any dialog defect found on the way, for example Enter on a focused button doing nothing.
3. **Make the following steps consistent:** `logon-power` and `sectest-guest`. Walk the whole Guest path in the code.
4. **Tests.** Run with `nice -n 19`:
   - `tests/host/security` (including `test_control_panel_accounts.py`);
   - the Control Panel desktop tests;
   - `test_runner_contract.py`;
   - the acceptance script tests;
   - `make CAP= apps` (the SDK is in `build/tools/ciuki-sdk`; copy it from main if missing).

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-accguest-report.md`.
