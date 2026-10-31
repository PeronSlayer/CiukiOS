# fx-accguest: Guest turn-on route in User Accounts

## Cause (acc-accounts item 15, run 293306ac)

Disabled buttons leave the Tab order (`du_focusable`). With Guest selected, Rename, Type and Delete are
disabled, so `guest-pw` (Tab x4 from the list) landed on "Turn on the account", not "Reset the password".
Enter opened the Turn-on form; the typed password went nowhere; Tab + Enter pressed Cancel. The final
screen (task list, Guest off, no record) matches exactly.

## Windows XP behaviour used

- Guest is disabled by default; an administrator turns it on from User Accounts
  ([O'Reilly, XP Home, The Guest Account](https://oreilly.com/library/view/windows-xp-home/0596002602/ch16s05.html);
  [Petri, Guest account in XP](https://petri.com/disable_the_guest_account_in_windows_xp/);
  [Microsoft, Accounts: Guest account status](https://technet.microsoft.com/en-us/library/jj852219(v=ws.11).aspx)).
- Password before enablement is the CiukiOS contract (`docs/design/user-security-contract.md`, M-Q5, lines 211 and 282-283),
  so the sequence is: reset the password, turn on, log on as Guest (typed name, password).
- Keyboard access: Windows dialogs expose an underlined access key (Alt+letter) per command
  ([Microsoft Windows UX guide, Keyboard](https://learn.microsoft.com/en-us/windows/win32/uxguide/inter-keyboard);
  not re-fetched in this session). Disabled commands ignore the key. `du_ui` already implements Alt+&letter (f2-33);
  User Accounts task buttons simply had none.

## Changes

- `apps/control/accounts.inc`: mnemonics on the seven task buttons (Create r, Name n, Password p, Picture i,
  Type t, Turn on o / off f, Delete d) and `[control] accounts <select|open|refused|cancel|submit> task=<t> uid=<n> on=<0|1> allowed=<0|1>`
  records (at most 64 per process, no names or secrets), through the new `cp_host.accounts_trace` hook
  (`apps/control/control.h`, `apps/control/main.c`).
- `tests/suites/acc-t23.json`, `tests/suites/sec-users.json`: the Guest route is select (wait for `select uid=501`),
  `alt+p` (wait for `open task=password`), type, `alt+o` (wait for `open task=enable`), Enter. No Tab counting.
- Host tests: new label strings; an Alt+P / Alt+O / Alt+D check in `tests/host/desktop/control_test.c`.

Later steps (`lo3`, Guest logon, `stguest-*`, `logon-power`) need no change: the logon template types the user name,
and `wprestart` presses Up once from the first tile to Turn Off Computer whatever the tile count.
