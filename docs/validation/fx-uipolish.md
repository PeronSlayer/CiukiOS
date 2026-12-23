# fx-uipolish: small visible desktop defects before 1.0.0-beta.1

Directive `docs/directives/fx-uipolish.md`, base a4446a3dd (2026-12-23). Host
evidence only; the report with commands, exit codes and logs is
`build/codex/uipolish-report.md` in the lane worktree.

## Sources (read 2026-12-23)

- Microsoft Learn, [Command Buttons](https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-command-buttons)
  (Windows 7 UX guidelines):
  - "The default command button is invoked when users press the Enter key. It
    is assigned by the developer, but any command button becomes the default
    when users tab to it."
  - "Select the safest (to prevent loss of data or system access) and most
    secure command to be the default."
- Microsoft Learn, [Dialog Box Programming Considerations](https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations):
  - ENTER "Sends a WM_COMMAND message to the dialog box procedure. The wParam
    parameter is set to IDOK or control identifier of the default push button."
  - "The control receiving the default input focus is always the first control
    specified in the template that is visible, not disabled, and has the
    WS_TABSTOP style." A dialog procedure may set another focus in
    WM_INITDIALOG ("it must return FALSE to prevent the system from setting the
    default focus").
- Microsoft Learn, [Dialog Boxes](https://learn.microsoft.com/en-us/windows/win32/uxguide/win-dialog-box)
  (Windows 7 UX guidelines): "Assign initial input focus to the control that
  users are most likely to interact with first, which is usually (but not
  always) the first interactive control."
- Windows 98 Resource Kit (`build/rskt`): `wrkappi_1.htm` (Welcome to Windows 98
  "appears automatically when you install Windows 98"), `wrkc03_2.htm` (setup
  scripts can hide the screen or its Register Now option), `wrkc27_2.htm` (the
  Maintenance Wizard can be launched from it). None of them describes the
  screen's keyboard focus or default button.
- Microsoft Learn, [Local accounts](https://learn.microsoft.com/en-us/windows/security/identity-protection/access-control/local-accounts):
  "Even when the Administrator account is disabled, you can still use it to
  gain access to a computer if you start it in safe mode." "If no other account
  is enabled, safe mode automatically enables the Administrator account." "When
  you start the computer in normal mode instead of safe mode, the Administrator
  account is disabled."
- KB 290109 (XP Home, Microsoft text on an archive mirror,
  <https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/290/109.HTM>):
  "The Administrator account is not displayed in User Accounts unless the
  computer is in Safe mode." Its steps read "Click Create a Password or Change
  my password.": XP's User Accounts names the password task after the
  account's state.
- KB 300489 (<https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/300/489.HTM>):
  "You can use the User Accounts tool in Control Panel to turn off the Guest
  account." and "In Windows XP Home Edition, you must access the Administrator
  account from Safe Mode."
- Not retrieved: the XP Help topic for "Remove the password" (the archived
  Microsoft product documentation is on web.archive.org, which refuses
  automated fetches). The rule that XP offers "Remove the password" only for an
  account that has a password is the directive's own statement, consistent
  with KB 290109's state-dependent task names.

## Item 1: Remove Password for an account without a password

Cause: the page greyed Remove only for `CPA_BLANK`, which mirrors
`acct_blank()`, true only for a stored empty verifier (`ACCT_PASSWORD_SET` with
`ACCT_BLANK` or `ACCT_READY_BLANK`). The ready image's CiukiAdministrator and
Guest have no password at all (`ACCT_PASSWORD_SET` clear), so neither mark was
set and Remove stayed enabled. Remove on such an account gave it the empty
password. Greying it is Windows XP fidelity, not a security control: the empty
password stays one step away through Set Password with both boxes empty or
`NET USER CiukiAdministrator ""`, as on XP Home (review rv-uipolish nit 5).

Change:
- ACCOUNT sets public flag bit 4, `ACCT_PUBLIC_NO_PASSWORD`
  (`apps/accounts/accounts.h`), for every record without `ACCT_PASSWORD_SET`
  (`service.c` `snapshot`); the LIST encoder passes it (`protocol.c`
  `acct_public_encode`). Contract amendment in
  `docs/design/user-security-contract.md` (LIST/LOOKUP replies).
- The Control Panel client keeps it as `CPA_NO_PASSWORD`
  (`accounts_client.c`); `cpa_has_password()` (`accounts_client.h`) is the
  account having a password to remove.
- User Accounts (`apps/control/accounts.inc`): `accounts_task_allowed()` is the
  one rule for the task buttons, their activation, Properties and the form's
  OK. Remove Password needs `cpa_has_password()`. The password state of such an
  account reads "This account has no password yet. Click Set Password to create
  one." (Italian in `apps/control/po/it.po`).

Host test: `test_control_panel_accounts.py test_remove_password_needs_a_password`
(scenario `control-panel-nopassword`, production ACCOUNT server, client and
page): on the ready image CiukiAdministrator and Guest carry the flag, Remove
is grey and an activation opens no task; a password set through the page makes
Remove available and removing it leaves the empty password (blank, never "no
password"). Revert row: with the base `accounts.inc` it fails at the first
account ("CiukiAdministrator: Remove Password is offered without a password").

## Item 2: Enter on the Welcome screen

Cause: `welcome_attach` focused the first item, Connect to the Internet, a push
button. As in Win32, Enter presses the focused push button, so Enter on the
opened window launched `control --panel=internet` (Internet Properties).

Change (`apps/accessories/welcome_view.c` `welcome_attach`): the keyboard
starts on Close, the window's default button; Connect to the Internet stays the
described item (fx-noregister). Enter or Space closes the window; Tab reaches
the items. This follows the guidelines above: Enter invokes the focused or
default button, and the default should be the safest command. The Windows 98
Resource Kit does not document the original screen's initial focus.

Host test: `test_accessories.py test_welcome` (`welcome_test.c`): Enter and
Space on a freshly opened window close it and launch nothing; Tab, Tab reaches
Connect, whose Enter is then the user's choice. Goldens: the six
`welcome-setupui-goldens.json` frames (EN/IT at 640x480, 800x600, 1024x768)
re-pinned; the only changed pixels are the focus rectangle inside Connect and
inside Close (1248 pixels per frame). Revert row: with the base
`welcome_view.c` it fails with "Enter on the opened Welcome window: launches=1
(control --panel=internet) closing=0".

Observation, unchanged: the Tab order is geometric (`du_nav_next`); Close
(y 352) precedes the check box (y 354) on the same visual row, so Tab from
Close goes to the check box first.

## Item 3: Turn off CiukiAdministrator in Safe Mode

Cause (fx-secusers2 review r1 Low): in a Safe Mode boot User Accounts shows a
CiukiAdministrator with a password as on (lead decision 4) and offered "Turn
off the account". Another administrator's request committed the stored flag
(already off on a ready installation), the page answered "The account was
turned on or off." and still showed the account on: the boot itself keeps it
on (M-Q1), as Windows keeps its Administrator usable in safe mode.

Change: the action is unavailable, with the reason.
- `cp_host.safe_mode` (`apps/control/control.h`), implemented in
  `apps/control/main.c` `accounts_safe_mode` from the recovery status
  (syscall 99 STATUS, `CIUKI_BOOT_SAFE_MODE`; readable by any live process).
  The page stores it with every adopted view (`account_safe`).
- `accounts_safe_recovery()` (`accounts.inc`): uid 500 shown on during Safe
  Mode. Its Turn off is grey (`accounts_task_allowed`), the Properties state
  line reads "The account is on and stays on in Safe Mode." and the page note
  adds "CiukiAdministrator stays on in Safe Mode. To turn it off, restart
  CiukiOS normally." Neither predicts the state after a normal restart: the
  page cannot tell an account on only because of Safe Mode from one an
  administrator turned on (review rv-uipolish Low 1; a service hint for the
  stored state is a follow-up after the beta).
- The service rules are unchanged (decision 4): a direct ACCOUNTS request is
  still decided by ACCOUNT. Guest's Turn on is still offered in Safe Mode.

Host test: `test_control_panel_accounts.py test_safe_mode_administrator_turn_off_unavailable`
(scenario `control-panel-safe`; the harness's `ciuki_recovery_status` now
reports the boot's flags): Alice in a Safe Mode boot sees CiukiAdministrator
on, the note, the grey Turn off and the state line; pressing Turn off opens no
task and changes no generation; Guest keeps Turn on. Revert rows: with the base
`accounts.inc` it fails at its first check, the page note (no Safe Mode
sentence); with that check made non-fatal for one run, it fails at the
Properties check, which reports "Turn off disabled=0, "The account is on."":
the base page offers Turn off and calls the account simply on.

## Item 4: clipping at 640x480 and 800x600

- Welcome: the window is 600x400 and its six setupui frames are centred
  screens at 640x480, 800x600 and 1024x768, EN and IT; viewed, nothing clipped
  or overlapping. New host check: every item description and all six tour
  pages fit their text box in both languages (`welcome_test.c`).
- User Accounts: the Control Panel canvas is 560x436 at every resolution. New
  `control_l10n.c` frames `accounts-nopassword`, `accounts-safe` and
  `accounts-safe-properties` (both schemes, both languages) go through the
  control-ui model checks and the l10n lane's fit check.
- No real clipping defect was found, so no layout changed.

## control-ui goldens: stale pins at base (pre-existing)

`tests/host/desktop/test_control_ui.py --fixture control_l10n` fails at base
a4446a3dd as well: 64 pins of `control-ui-goldens.json` no longer match, in
16 frame families (`control-devices`, `control-devices-action103`,
`control-devices-action131`, `control-devices-tab1` and its `-action103` and
`-action131`, `control-drivers-tab1`, `control-performance-tab1` and
`control-system-tab1` with the same two actions, `control-multimedia-action222`)
times the four scheme/language combinations. With the base Control Panel
sources every one of those frames renders the same image as with this change,
so the drift is not caused here. Only the 12 pins of the three new frames were
added; the 64 stale pins are left for the lead to re-pin or investigate.

## Test harness fix (pre-existing)

`test_control_panel_accounts.py` did not build since fx-isofollow (418b7d720):
the host branch of `apps/files/vfs.c` calls `realpath`, which glibc declares
only under `_DEFAULT_SOURCE`. vfs.c defines it, but `replay_base.h`, force
included first, has already read `<stdlib.h>` with POSIX only. The harness now
compiles vfs.c with `-D_DEFAULT_SOURCE`.
