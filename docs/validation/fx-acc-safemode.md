# fx-acc-round1 part B: Safe Mode acceptance ordering

## Research and decision

Microsoft's [WlxActivateUserShell documentation](https://learn.microsoft.com/en-us/windows/win32/api/winwlx/nf-winwlx-wlxactivateusershell)
and [Winlogon states](https://learn.microsoft.com/en-us/windows/win32/secauthn/winlogon-states)
describe starting the authenticated user's shell before entering the logged-on
state. Desktop preparation while the trusted screen is still visible is
consistent with that model. This does not specify CiukiOS serial messages;
their order is established by the production implementation below.

[ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex)
describes veto-aware termination of the interactive session and privileged
restart/power-off. Keep the desktop's save/veto phase, session collection and
LOGON's orderly power request. Safe Mode does not bypass these phases.

[KB814777](https://learn.microsoft.com/en-us/troubleshoot/windows-client/windows-security/access-computer-after-administrator-disabled)
documents password-authenticated access to a disabled Administrator in its
Server/RIS Safe Mode scenario; it does not establish universal XP defaults.
The binding CiukiOS policy remains `user-security-contract.md`: passworded
uid 500 can recover in Safe Mode, while the ready image's unset recovery
account remains hidden. Its blank CiukiUser is already an administrator
(uid 1000, groups 544 and 545); do not create an unauthenticated uid 500 path.

The local Windows 98 Resource Kit, chapter 27, `wrkc27_1.htm` (read-only
`/home/peronslayer/Desktop/CiukiOS/build/rskt/`), describes Safe Mode as a way
to isolate normal-startup drivers/software. It supplies no reason to prevent
ordinary session termination in that diagnostic environment.

## Evidence and production path

Run `80285757` used image SHA-256
`7c01ad465503f9ab8401f3c0e412eb85007b869bf5bc97b9319e1b2f6127bfd0`.
Its `serial.log` records:

| Line | Event |
|---|---|
| 237 | uid 1000 authenticated |
| 238 | session 1 created |
| 301 | desktop display start, mode 322, 640x480x32, saved=0, safe=1 |
| 315 | desktop session-ready message |
| 317 | LOGON reports session 1 running |

`result.json` times out at `s1-display`. `qmp.log` ends its keyboard input
with the Welcome authentication Enter; it contains no Ctrl+Esc or Restart
input. The restart step was never reached. Its configured input is Escape,
Escape, Ctrl+Esc, U, then R, Enter (Start > Shut Down > Restart).
The failure PPM was inspected with a host image reader: the 640x480 desktop
shows the Safe Mode information notice with its OK button, not a Shut Down
dialog or a failed restart screen.

In `apps/desktop/desktop.c`, `display_start_record` runs during startup,
before the rendered-frame readiness message. In `apps/logon/coordinator.c`,
`session_poll` waits for readiness/activation before `session_activate`
records the running session. The old `logon_steps` template consumed that
running record in its desktop step and then searched forward for the earlier
display record. The synthetic host fixture incorrectly put display last.

Decision: correct the typed-logon template to require creation/desktop launch,
then display initialization, then the running session, with settling only
after activation. Retain both observations and the current-boot forward-only
cursor. This applies to Safe Mode and explicit normal logon; no product
readiness or security policy change is warranted by this evidence.

The production shutdown route is `shell.c:shutdown_commit` -> G3 power
preparation -> `desktop.c:power_request` -> `logon_session.c:desk_logon_end`
-> authenticated `LGN_OP_SESSION_EVENT` -> LOGON session collection ->
LOGON's power provider. It has no Safe Mode refusal. Host tests exercise the
coordinator/account/kernel session path for Restart and Shut Down under both
Safe Mode administrator identities. Guest-frame/firmware reset and ACPI S5
confirmation remain with the lead's acceptance rerun.

## Host verification

The production-order fixture reproduces the old `s1-display` stall. With the
template correction, the case's own Restart key sequence and its power/reset
predicates complete against the host fake transport. Missing display,
missing activation, a previous boot's display and failed session startup
all prevent Restart input. Explicit normal logon uses the same correct order.
The 36 acceptance template/session/suite/record tests pass.

Four production LOGON/account/kernel scenarios pass their assertions for
Restart and Shut Down from both uid 1000 and recovery uid 500. They require
the expected administrator groups/flags, no premature power call, collection
of the session, the correct power action and exactly one provider call.
Their sanitized exits are blocked by LeakSanitizer's ptrace restriction in
the implementer sandbox; leak detection was left enabled. The full acceptance
suite also encounters two socket-permission errors in unrelated HTTP fixture
tests and the same LeakSanitizer limitation in its installer-bootstrap test.
These suites need a lead rerun outside those restrictions before integration
can claim green sanitized host evidence. Exact commands and outcomes are in
`build/codex/fx-acc-safemode-report.md`.
