# fx-acc-round2 C: Control Panel launch and delayed close prompts

## Research and decision

The Windows 98/XP foreground-input model is the reference for part C.
[Microsoft SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow)
documents that activation redirects keyboard input, and restricts background
applications from taking the foreground while the user works elsewhere.
[Microsoft's foreground-activation explanation](https://devblogs.microsoft.com/oldnewthing/20090220-00/?p=19083)
distinguishes input-driven activation from a background message arriving later.
[Microsoft IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow)
documents the five-second responsiveness interval. These are primary Win32
sources; their later API requirements do not establish Windows 98 kernel
internals. The local Windows 98 Resource Kit, `wrkc28_8.htm`, User section,
describes asynchronous input and separate Win32 thread message queues.

Repository comparison: `desk_close_timeouts` opens an End Task dialog after
an ordinary window close has timed out. `desk_internal_open` focuses that
dialog even if the user has since opened Run. The dialog consumes C as its
Cancel mnemonic (`internal_key`), then returns focus to Run. Consequently the
user's command loses its first character. This happens before the native
launcher, session service or account policy sees a Control Panel request.

Decision: defer the automatic close-timeout prompt while its window is hidden
or minimized, another process or a shell dialog holds the foreground, or a
shell menu/switcher is active. Keep the pending close and the unresponsive
caption. Returning to a visible window of that process permits the prompt.
Apply the same eligibility rule to the close deadline so a deferred prompt
does not cause an expired-timer busy loop. Explicit End Task, a repeated close
request, and session shutdown retain their existing escalation paths.

The acceptance predicate and timeout remain unchanged.

## Original evidence

Run `d63b25c1`, `acc-accounts`, on image SHA-256
`7d71f0d5dd8c8e0ba8206e3719325eed2fa2d906042445171d6e581ab5f67394`.
The original `serial.log`, `qmp.log` and `result.json` are in
`/home/peronslayer/Desktop/CiukiOS-wt-integ11/build/test-runs/acc-t23/d63b25c1/`.

- Serial line 294 identifies desktop pid 7, uid 1000, groups 544 and 545.
- Lines 540–546 show CD Player pid 10 starting, its window becoming hidden,
  then the user opening Run (window 3).
- Lines 550–552 show the hidden CD Player window becoming unresponsive and
  the delayed End Task dialog (window 4) taking focus.
- Line 557 returns focus to Run. Line 560 records the shortened command
  `ontrol --panel=users` in the Run error message, with Invalid argument (22).
- QMP sent the C key followed by the rest of the command. The result records
  typing starting at host elapsed 156.823 s, Enter at 159.803 s, and the
  `cp1-window` timeout at 280.085 s. No successful Control Panel launch was
  recorded. The missing launch is input corruption before spawn, rather than
  a rejected administrator credential or slow Control Panel startup.

## Host verification

`nice -n 19 python3 -B tests/host/desktop/test_desktop.py DesktopTests.test_shell_launcher`
failed with the added regression before the product fix: its production input
and timeout paths delivered `ontrol --panel=users` to Run. After the fix the
same command passes. Native, Win32 and hidden Win32 windows retain the full
command and launch `/Programs/control` with `--panel=users` through the
production Run parser and launcher, with only the spawn syscall faked. The
replay also checks the absence of an overdue close deadline, no termination,
and the original prompt appearing when the application's visible window
regains focus. Existing End Task and end-session replays still pass.

The Win32 protocol/frame test and 39 focused acceptance host tests pass.
The full acceptance suite cannot be green in this checkout/sandbox: the
tracked self-test fixtures omit `t23.log`, socket creation is denied, and
LeakSanitizer cannot perform its exit scan under the sandbox's ptrace rules.
The account service harness reaches its Administrator, Standard user, Guest
and password-completion PASS records, but LeakSanitizer makes its tests fail
at exit. The broader security runner also has stale logon-template fixtures.
Exact commands, results and unresolved verification are in
`build/codex/fx-acc2-cpl-report.md`. No guest or hardware rerun was performed.
