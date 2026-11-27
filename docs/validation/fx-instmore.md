# fx-instmore — installer failures on candidate B

Research and implementation record, 2026-11-27. Host evidence only; the lead
must rerun the three desktop acceptance cases on the integrated image.

## Sources and decisions

- [ECMA-119, second edition](https://ecma-international.org/wp-content/uploads/ECMA-119_2nd_edition_december_1987.pdf),
  sections 8.4/8.5 and 9.1: primary and supplementary descriptors have their
  own directory hierarchies and file identifiers.
- [Microsoft Joliet specification, version 1](https://pismotec.com/cfs/jolspec.html),
  Change Summary, SVD Escape Sequences, Wide Character Byte Ordering and
  Allowed Character Set: the Unicode hierarchy uses a recognized SVD escape
  sequence and big endian UCS-2; spaces and parentheses are allowed.
  `iso9660.c:mount_iso` already chooses that hierarchy and `record_named`
  preserves those characters. Do not replace its long names with PVD names.
  The local Windows 98 Resource Kit `wrkc28_5.htm`, “32-Bit CDFS”, describes
  the protected mode ISO 9660 driver; it does not specify the filename log.
- [Microsoft SHELLEXECUTEINFOA](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/ns-shellapi-shellexecuteinfoa),
  `lpDirectory`, and [Wine 10.0 shlexec.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/shell32/shlexec.c),
  `SHELL_ExecuteW`: an absent working directory keeps the current directory;
  Wine tests for a nonempty string before changing it. Normalize an empty
  ShellExecute directory to NULL before CreateProcess, including App Paths.
- [Microsoft UpdateWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-updatewindow):
  painting can run directly without retrieving the application's queued
  messages. An installer drawing unpacking progress need not drain internal
  renderer acknowledgements through GetMessage. USER's asynchronous desktop
  notifications must request no RESULT; synchronous requests retain theirs.
  Keep the existing bounded queues, hang detection and control overflow rules.

## Evidence and regression requirements

Gentee B starts pid 12 at serial line 841 and shows its modal licence window
at lines 1317–1320. `diagnostics.c:diag_path` replaces spaces and parentheses
with underscores only for the `exe=` serial token. The generated matcher
instead expected the original filename, so it never captured the process.
Match the exact diagnostic spelling. The screenshot shows focus on an
unchecked licence checkbox and disabled Next: wait for that modal window,
press Space once, then let the ordinary wizard press Enter.

Diablo serial lines 818–849 show SETUP.EXE starting and exiting 0 with no
child or window. Static inspection of the local wrapper's WinMain shows
ShellExecute(GetDesktopWindow(), NULL, sibling autorun.exe, "", "", 1).
`ShellExecuteExA` forwarded the empty directory to CreateProcess; kernel32
rejects the empty path before a child is created. Cover the ANSI, Unicode
and App Paths shell paths without changing CreateProcess's own contract.

Ghost serial lines 1273–1296 show `client_drop window=0 pending=128
silent_ms=5000`, closed splash/presetup windows and
`desktop-connection-lost`. It keeps running; later STDUIMainWindow and
DLG_LANGUAGE creations are destroyed without reaching a shown window.
There is no child, process exit, crash or static import refusal in the log.
USER sends DAMAGE/SCROLL/caret/sound/access/menu notifications without waiting,
but du3_request assigned tokens and the desktop queued RESULTs anyway.
Remove those unconsumed replies, without pumping application callbacks from
drawing calls. Test a progress storm with a blocked reply channel, then a
normal synchronous request; verify USER emits notifications with token zero.
SCROLL, caret and accessibility publications already had server paths without
a RESULT; the common notification API also removes their unused tokens. Menu
notices no longer request either a foreground snapshot or a RESULT. The queue
overflow in the supplied Ghost run is attributed to DAMAGE's unconditional
RESULT path; no individual queued-packet dump was supplied.

The Ghost acceptance operator also follows the existing H1 fixture's
`census.ANSWERS` sequence: Enter for language/welcome/readme, Tab and Space for
the licence, then Enter for Next/Finish. Splash and presetup windows do not
consume these answers. This is fixture parity, not new completion evidence.

## Host verification

- Shell: the empty-directory regression fails on the previous shell and
  passes for ANSI, Unicode and App Paths with the change; the independent
  filesystem/spawn manifest and ASan/UBSan run pass.
- Joliet: five tests pass, including an authored level-3 CD with the exact
  installer basename, long-name lookup, primary-name distinction and aliases.
- Desktop/USER: the previous server refuses the new notification and USER
  emits an unwanted nonzero token. With the fix, the complete desktop v3
  harness (including unchanged frame hashes) and USER harness pass. The
  focused replays cover 1024 paints with the server's reply transport blocked
  and 512 USER paints without pumping, followed by a synchronous request.
- Acceptance generator/driver: 61 host tests pass; 48 generated cases agree
  with the generator. Floors, exit codes, refusal assertions and disk gates
  are retained. The shared diagnostic-name rule also corrects the generated
  `Total_Annihilation.exe` matcher.
- Public SDK: `du3_notify` adds a function only, no records, constants or
  layout changes. Its signature is checked in `abi_layout_test.c`; all 5092
  target/native layout checks, opcode and devctl uniqueness checks pass.
  The i386 runtime probe is unavailable under seccomp (status -31); its
  compile and target extraction pass. The API reference is regenerated.

LeakSanitizer was disabled by the task's explicit sandbox exception; sanitizer
results here cover ASan/UBSan only. H1 and QEMU were not run. There is no new
image SHA or claim that the installers complete on the integrated guest.

Detailed commands, outcomes, limitations and lead reruns are recorded in
`build/codex/instmore-report.md`.
