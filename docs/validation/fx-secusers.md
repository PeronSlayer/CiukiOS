# fx-secusers: sec-users failures on image 44d7c2bccd09f5cb

The release gate `sec-users` (`tests/suites/sec-users.json`) ran on the
release-candidate image 44d7c2bccd09f5cb667a1688d7255391e2c27f53d9aa37b5890ac69fe8d1c771
(build f3f4aa762) at 2026-12-19 09:07 CET. Verdict BLOCKED: 3 pass (su-03,
su-11, su-14), 6 fail (su-01, su-04, su-09, su-12, su-13, su-r2-gate) and 7
pending (not run). Evidence: `build/test-runs/sec-users/<run>/serial.log` in
the beta worktree, run ids below.

Each failure was traced from the serial capture to a cause.
- **Two product defects** (su-12, su-13). A host test reproduces each one and
  fails on f3f4aa762; it passes after the change.
- **Four stale suite steps** (su-01, su-04, su-09, su-r2-gate). The new host
  contract tests fail on the old suite file and pass on the new one.
- **One more stale step of the su-01 kind** (su-13 `b2-list`). The generic
  contract test found it; su-13 had stopped before reaching it.

## Sources

- Microsoft Learn, [Local Accounts](https://learn.microsoft.com/en-us/windows/security/identity-protection/access-control/local-accounts):
  "Even when the Administrator account is disabled, you can still use it to
  gain access to a computer if you start it in safe mode."
- KB 290109 (XP Home, Microsoft text on an archive mirror,
  <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/290/109.HTM>):
  "you can only use the Administrator account in Safe mode".
- KB 282866 and KB 305281 (Microsoft text on archive mirrors,
  <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/282/866.HTM>,
  <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/305/281.HTM>):
  - With the Welcome screen, XP logs on automatically only when "There must be
    only one user account on the computer" and "The user account must not have
    a password".
  - To stop it, "create a password for the user account".
- KB 315231 ([mirror](https://mskb.pkisolutions.com/kb/315231)) and
  Microsoft Learn, [Turn on automatic logon](https://learn.microsoft.com/en-us/troubleshoot/windows-server/user-profiles-and-logon/turn-on-automatic-logon):
  AutoAdminLogon applies at startup. After Log Off it logs on again only with
  ForceAutoLogon=1.
- Microsoft Learn, [About Menus, Standard Keyboard Interface](https://learn.microsoft.com/en-us/windows/win32/menurc/about-menus):
  an alphabetical key "Selects the first menu item with the specified
  character as its access key ... Otherwise, the menu item is chosen."
- The Windows 98 Resource Kit, appendix G (`wrkappg_2.htm`, General
  Keyboard-only Commands): "underlined letter in menu ... Carry out
  corresponding command".
- KB 294317 (Microsoft text on an archive mirror,
  <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/294/317.HTM>):
  - Lock Computer is reached from the Windows Security dialog (Ctrl+Alt+Del).
  - "the Windows logo key+L shortcut can lock the computer" in every
    configuration.
  - With Fast User Switching on, locking returns to the Welcome screen.
- Microsoft, [Default Access Control Settings in Windows 2000](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/bb742509(v=technet.10))
  and the XP Professional Resource Kit ([bb457115](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-xp/bb457115(v=technet.10))):
  "Users cannot modify ... program files"; Program Files is Read & Execute for
  Users, Modify for Power Users, Full Control for Administrators.
- Design: `docs/design/user-security-contract.md`:
  - 4.2 (Welcome and auto-logon): "Password/configuration replacement retires
    the exception persistently", and the uid 500 Safe Mode exception M-Q1.
  - 4.3 (Start > Lock) and 10.1 (SU-01..SU-14).
- `docs/design/test-architecture.md` (the records the cases assert on).

## su-12-recovery (run 4c9c547c): product, ACCOUNT LOOKUP

The case logs on as CiukiAdministrator (uid 500, recovery password) in Safe
Mode. AUTH admitted the session through M-Q1 (`auth.c`: uid 500 with a
password is usable in Safe Mode). Every registry call of that session failed:
- `[win32] restart logon admission ... error=-3`
- `end-session settings registry read error=-32`
- `Cannot open the games registry (error 3)`

Start > Log Off then stopped at "Registry changes could not be saved (error 11)",
with Force/Cancel.

Cause:
1. The registry broker admits a link only when ACCOUNT's LOOKUP (operation 1)
   returns the caller's record as enabled (`apps/registry/accounts.c`
   `rb_account_current`).
2. `snapshot()` (`apps/accounts/service.c`) skipped every stored-disabled
   record for any subject other than User Accounts. The stored uid 500 is
   disabled, so LOOKUP gave ESRCH.
3. The Safe Mode exception therefore existed in AUTH only.

Change:
- `acct_enabled_now()` (`apps/accounts/codec.c`) is the one rule: a stored
  enabled account, or uid 500 with a password during a Safe Mode boot.
- AUTH (`auth.c`) and every non-management LIST/LOOKUP (`service.c`) ask it.
- User Accounts (management) keeps the stored state, so the administrator
  still sees CiukiAdministrator as off.
- The stored flag never changes.

Host test: `accounts_test safe-recovery-lookup` (H03,
`test_accounts.py test_safe_mode_recovery_lookup`). Coverage:
- Registry broker peer (SYSTEM, ACCT_ROLE_REGISTRY): LOOKUP 500 is ESRCH in a
  normal boot, even with a password.
- In Safe Mode: enabled for the broker and for a Standard peer, stored-off
  for User Accounts, listed by AUTH. Guest and an unset uid 500 stay disabled.
- Fails on f3f4aa762 at the Safe Mode LOOKUP.

## su-13-crash (run 7f0a440f) and su-12 b3: product, LOGON candidacy

su-13:
1. The administrator gives CiukiUser a password; the account store retires the
   ready image's automatic-logon exception (`retire_blank`).
2. The power is cut and the next normal boot runs.
3. LOGON wrote `automatic logon requested` and originated AUTOLOGON, which
   ACCOUNT refused (retired tuple).
4. The suite's fail pattern stopped the case.

Cause: `list_reply` (`apps/logon/coordinator.c`) took any sole enabled
CiukiUser uid 1000 as a candidate. It never asked whether the exception was
still live.

Windows XP logs on automatically only to the sole account without a password
(KB 282866/305281), and the contract retires the exception for good on the
first password.

Change:
- ACCOUNT marks the LIST record it sends to LOGON (AUTH endpoint only) with
  `ACCT_PUBLIC_AUTOLOGON` while the store still holds the exception: uid 1000
  with READY_BLANK and the empty verifier, `auto_logon_uid` 1000, not retired.
- LOGON originates AUTOLOGON only for that mark. ACCOUNT still validates the
  whole tuple at AUTOLOGON.
- The mark is the store's own state, not the blank mark: a password set and
  later removed (fx-accounts2, `ACCT_BLANK`) leaves the account blank but the
  exception retired.

Host test: H12 `password-autologon` (`test_account_controls.py
test_password_ends_autologon_candidacy`).
- Ready boot: autologon requested once.
- Set Password: retired, and the next boot's LIST goes to Welcome with
  `automatic logon not applicable` and no new request. The owner logs on with
  the password.
- Remove the password: still not applicable on the following boot, and the
  owner logs on blank.
- Fails on f3f4aa762 at `account_controls_test.inc:339`.

A crash that lost the password change would leave the exception live and the
case would still fail on `automatic logon requested`, so the fix does not hide
a durability defect.

## su-01-ready (run 3e4438ef): suite, consumed Welcome record

- Step `welcome-list` waited for `view mode=welcome view=list ... accounts=1`
  and consumed line 1010, the only such record.
- The `logon` template's `again-welcome` waits for the same record after the
  cursor and timed out after 900 s.
- The product is right: Welcome lists the sole CiukiUser.

Change: `welcome-list` becomes two assertions over `lo1-done`..`again-welcome`:
- `welcome-lists-ciukiuser`: min 1, `accounts=1`.
- `welcome-lists-no-other-account`: max 0 for any other count.

Generic host check: `test_runner_contract.py
test_no_wait_takes_the_logon_templates_welcome_record` scans every suite. It
found the same defect in su-13 (`b2-list` before `ciuki-welcome`), which became
the assertions `coherent-store` (accounts 1 or 2) and `no-incoherent-store`.
The `store-open` window now ends at `ciuki-welcome`.

## su-04-roles (run e7195ee7): suite, profile leaf and the absent installer

- `stbob-done` waited for `profile=u[0-9a-f]{8}`. Since the native layout
  (fx-layout-l5, f61db6aa9) the product writes `profile=Bob`
  (`/CiukiOS/Users/Bob`). The capture is now `[^ ]+`; `profiles-differ`
  still compares Bob's leaf with Guest's.
- The installer checks gave `installer-store expect=deny result=-2 verdict=skip
  reason=absent`. fx-cdfit (860e61dbf) removed the Quake III demo, the only
  bundled installer, so `/Programs/Installers` is absent from the canonical
  image (build manifest of f3f4aa762: no `/Programs/Installers` entry).
- New `sectest --store` (`apps/systools/sectest_model.c`, `sectest_main.c`):
  - An administrator's run first creates `/Programs/Installers/Quake III Arena
    Demo` and `/Documents/Desktop/Quake III Arena Demo`, where the kernel
    policy protects an installer (`security_policy.c`: `/Programs` PROGRAM,
    anchored `/Documents/Desktop/Quake III Arena Demo` PROGRAM). It writes one
    record, `sectest store expect=allow result=0 verdict=pass`.
  - A Standard user or Guest does not attempt it.
  - The su-04 `stadmin` run uses it, before every installer assertion.
- The QEMU run creates the fixture on its copy-on-write overlay.
- H14 `sectest_test model`: the `admin store`, `admin store refused`,
  `admin store error` and `standard store` blocks.
- `test_runner_contract.py test_sec_users_sectest_profile_and_store` matches
  the records the product writes.

## su-09-lock (run f797b23a) and su-r2-gate (run 6397d973): suite, Start > Lock

- The steps pressed `l`, `l`, Enter for "the second entry starting with L".
- Since fx-w98audit (e8200fdc8) the Start menu items carry access keys:
  `&Log Off <name>...` (L) and `Loc&k` (K).
- A unique access key chooses its item at once (`menu_letter`, `shell.c`; the
  Win32 rule above). The first `l` therefore opened "Log Off CiukiOS" and
  Enter logged off.
- The steps now press `k` with no Enter.
- `test_start_menu_lock_by_its_access_key` reads the labels and `menu_letter`
  from `shell.c` and checks both steps.

## Pending cases

The release gate (`scripts/release_gates.py runner_result`) counts a not-run
case as incomplete. The 7 pending cases therefore keep `sec-users` incomplete
even after every runnable case passes. Each pending case's host evidence is
part of `host-sweep` (`make test-host`):

| Case | Host evidence (module) | Needs for a runtime run |
| --- | --- | --- |
| su-02-setup | H08 `test_provisioning.py`; f9-setup-install (CD install, user and recovery passwords, uid 1000 with 544, no autologon) | runner: CD install path in this suite (run.py loads only image `full`) |
| su-10-resume | H12 `test_account_controls.py` saver/resume | hardware: qemu-t23 has no Stand by/resume; a T23 record |
| su-r2-status | H03 `test_accounts.py` | runner: account-store fault selector |
| su-r2-profile | H11 `test_identity_facades.py`, `test_runtime_protocol.py` | runner or image: profile fault fixture |
| su-r1-dos | H06 `test_dos_identity.py` | image: DOS short-path fixture |
| su-r1-restart | H07 `test_registry_checker.py`, `test_win32_broker.py`; H09 `test_secure_gate.py` | runner: service kill/restart selector |
| su-r1-console | H11 + H07; machine-registry half runs in su-04 | runner: console/libreg fault fixture |

The lead decides how the gate should count them (see the report).

## Deviations from Windows

- Retirement of the ready image's automatic logon is permanent (contract 4.2).
  XP logs on automatically again whenever a sole account has no password
  (KB 282866). With fx-secusers a CiukiUser whose password was set and removed
  stays at Welcome, as the contract requires.
- Safe Mode enables CiukiAdministrator only when it has a password (M-Q1).
  Windows enables the built-in Administrator in Safe Mode when no other
  account is enabled (Local Accounts), and XP Home keeps it for Safe Mode use
  (KB 290109).
- Start > Lock has a Start menu item (Win+L and the Ctrl+Alt+Del security menu
  as well). XP had no Start menu Lock item; it locks through Win+L and the
  Windows Security dialog (KB 294317).
