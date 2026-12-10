# fx-taskmgr: native captions and Task Manager launch reuse

Research checked on 2026-11-13 before implementation. Directive:
`docs/directives/fx-taskmgr.md` (in git history).

## Sources and implementation decision

- The owner's Windows 98 Resource Kit, chapter 25, “Win32-based Applications”
  (`build/rskt/wrkc25_5.htm`, paragraphs around lines 49–80, read from the
  lead's read-only extraction), describes Ctrl+Alt+Del opening Close Program
  and closing an unresponsive application without affecting other tasks.
  Preserve the existing close request, save prompt and explicit termination
  authority paths. This is Windows 98 behavior; the additional Processes and
  Performance pages and Ctrl+Shift+Esc are CiukiOS features.
- [Microsoft: About Windows, Main Window Creation](https://learn.microsoft.com/en-us/windows/win32/winmsg/about-windows#main-window-creation)
  describes single-instance admission; its Window Handle section describes
  finding an existing window. [ShowWindow, SW_RESTORE](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)
  specifies restoring and activating a minimized window. CiukiOS already owns
  launch admission and authenticated application identities in the desktop:
  reuse that identity for Task Manager, including launches still in flight,
  rather than matching a translated caption or introducing a second authority.
- [Unicode, section 3.9, UTF-8](https://www.unicode.org/versions/Unicode17.0.0/core-spec/chapter-3/)
  defines well-formed sequences, excluding overlong encodings, surrogates and
  values above U+10FFFF. Reuse `desk_utf8_valid` for native CREATE_WINDOW and
  SET_TITLE, as owned native windows and v3 already do. Retain the existing
  title byte limit and rejection of embedded NUL/control characters. Validate
  toolkit titles before queueing them too. This fixes the whole native caption
  class, including translated dynamic titles.
- [GNU C Library: Error Codes, EPIPE](https://sourceware.org/glibc/manual/latest/html_node/Error-Codes.html#index-EPIPE)
  explains the closed-peer failure. `window_open` flushes queued startup
  messages without waiting for CONFIGURE. Rejection of CREATE_WINDOW can
  therefore appear during that flush or in the first subsequent window turn.

## Diagnosis against the repository

Task Manager passes its translated title to `du_window_open_resizable`.
The Italian catalog contains an accented final character. Native main-window
CREATE_WINDOW and SET_TITLE allowed only printable ASCII, although owned
windows and v3 accepted UTF-8. `desk_receive` rejects an invalid CREATE_WINDOW
and closes the connection. The private trial evidence is consistent with this
race: startup can finish queueing before rejection, or observe a closed peer
while still flushing. Startup logging does not establish successful window
creation. No single-instance refusal exists in this path.

The shortcut handlers reuse an existing Task Manager window, but the shared
launcher does not; menu and Run therefore can start another copy. Reuse must
also cover a reserved asynchronous launch slot before it has a PID or window.

Checked the integrated changes: fx-themes changes appearance/input settings
and icon-position retention, fx-deskicons changes desktop icon interaction,
and fx-userr7 changes v3 activation/thread metadata and captionless resize
geometry. None changes the native caption rejection above. This is an older
protocol/localization mismatch exposed by the Italian UI.

The list-capacity audit also found `tm_window_info` using a 32-bit arrival
bitmap after `TM_WINDOWS` grew to 320: index 319 triggers UBSan before a
complete list can be installed. Replace it with bounded per-row arrival
tracking and a distinct-row count. The desktop's 64-message transmit ring
also requires streaming snapshots larger than one ring without waiting on
the client or publishing a partial/mixed-generation list.

## Implemented behavior and host evidence

Native captions use strict UTF-8 at both ends of the channel. A failed startup
flush tears down toolkit resources before returning its error. Catalogue,
keyboard and resolved-shortcut launch routes reuse the trusted Task Manager
connection, including a spawn before PID/window creation; an existing window
is restored/unshaded and activated. Termination authority and close/save
semantics are unchanged.

Window snapshots retain the legacy ASCII projection. Each requester holds at
most one immutable snapshot (at most 24,332 bytes for 320 rows), drained through
the existing 64-message FIFO without blocking. Retry replaces its unsent tail;
queued rows keep their original serial, and disconnect frees the snapshot.
The model publishes a list only after receiving every distinct row.

Old-code regressions were run before implementation: the production desktop
rejects a translated SET_TITLE; real Task Manager main creates no Italian
window/first frame on either skin and repeats the English launch; the model
triggers UBSan at window index 319. The new fixtures also exercise malformed
UTF-8, local validation, startup EPIPE cleanup, pending admission, trusted
identity, retry/disconnect and a 320-row snapshot under backpressure.

All commands below ran sequentially with their repository sanitizer settings.

| Command | Result |
| --- | --- |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_tasks` | PASS: 5 passed, 1 skipped (payload manifest absent). Four real-main combinations: English/Italian × Ciuki Blue/Platinum, list/actions/cleanup. |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_desktop.DesktopTests.test_native_production_model` | PASS: caption/admission/320-row fixtures and existing desktop model. |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_deskui.DeskuiTests.test_toolkit_widgets_and_frames` | PASS: startup failure lifetimes and existing toolkit/resize/pinned-frame checks. |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_win32_adapter.Win32AdapterTests.test_native_desktop_service_and_shutdown_wiring` | PASS: shortcut admission and existing service/shutdown wiring. |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_taskbar` | PASS: shortcuts, Close Program and 140 incremental/full-frame comparisons. |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_owned_dialogs` | PASS: native/Win32 owned, modal, popup and restore behavior. |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_v3` | PASS: 4 host tests, including presenter and host-executed guest fixtures. |
| `nice -n 19 python3 -m unittest tests.host.desktop.test_desktop.AppCaseReplayTests.test_tasks_case_replay` | PASS: normal, measured and delayed startup models reach Tasks stage 7, including demo termination/reaping; host replay only. |

Total: 15 tests passed, 1 skipped. `git diff --check` passes. Existing frame
pins were not changed. Generated v3 captures and disposable v3/native-service
build directories were removed after verification.

A standalone leak-enabled development run reached its functional assertions
but LeakSanitizer could not inspect threads under this sandbox's ptrace
restrictions. The final Task Manager runs use its pre-existing `run_native`
helper and sanitizer policy; no leak-enabled repository test was relaxed.
No public ABI/SDK header changed and no new panic path was added.

No QEMU/image build or hardware validation was run here. Lead integration and
hardware checks must confirm first-frame delivery, one process across all
launch routes (including a cold double launch), minimize/shade restoration,
graceful/forced End Task, confirmed End Process, protected system processes
and unrelated-program survival. The handoff report is
`build/codex/fx-taskmgr-report.md`.
