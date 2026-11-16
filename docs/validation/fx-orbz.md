# Shell stacking, caption icons and installer input

Research checked against the implementation before changes:

- Microsoft [ABN_FULLSCREENAPP](https://learn.microsoft.com/en-us/windows/win32/shell/abn-fullscreenapp)
  requires an appbar to drop below a full-screen application and restore its
  position afterwards. The Start artwork must share the bar's stack position,
  including any pixels extending outside the bar. Maximization retains the
  existing work-area calculation. Explicit shell foreground activation can
  raise the bar; full-screen display leases and screen savers retain ownership.
- Microsoft [WM_GETICON](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-geticon)
  specifies window, class and LoadIcon fallback. Keep the directive's existing
  executable-first-group fallback before IDI_APPLICATION. `find(NULL)` currently
  matches an unused zero-initialized icon slot: reject null handles before
  searching. Dialog captions without a system menu must omit their icon.
- Microsoft [WM_SETCURSOR](https://learn.microsoft.com/en-us/windows/win32/menurc/wm-setcursor)
  specifies parent forwarding, client class cursor and non-client arrow.
  [Setting the cursor image](https://learn.microsoft.com/en-us/windows/win32/learnwin32/setting-the-cursor-image)
  specifies arrow fallback and resetting the image on mouse movement. Ordinary
  top-level input currently queues mouse movement without this notification;
  DefWindowProc also fails to reset a cursor when the class has no cursor.
  Cursor handle and [ShowCursor](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showcursor)
  count belong to each USER input thread rather than process-global storage.
- Microsoft [STARTUPINFO](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-startupinfoa)
  ends feedback on GetMessage and defines bounded startup stages;
  [WaitForInputIdle](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-waitforinputidle)
  latches the first idle GUI thread. Preserve the existing bounded shell policy,
  and clear kernel feedback at that idle transition as well as GetMessage.
- Microsoft [EM_SETTABSTOPS](https://learn.microsoft.com/en-us/windows/win32/controls/em-settabstops)
  defines default 32-dialog-unit tabs and explicit/repeating tab stops.
  EDIT currently stores the stops but sends tabs directly to the glyph renderer.
  [Code page identifiers](https://learn.microsoft.com/en-us/windows/win32/intl/code-page-identifiers)
  identifies 1252 as Western European ANSI. Preserve ANSI text and printable
  code-page mapping; handle layout controls before glyph rendering.

The owner's screenshot was inspected. The Windows 98 Resource Kit's
`wrkapph_3.htm` confirms configurable pointers and animated hourglass support;
`wrkc06_2.htm` describes Start as part of the taskbar. It does not specify
cursor-message dispatch or full-screen stacking, so the SDK sources above
govern those details. Validation commands, reviewed frames and limitations
are recorded in `build/codex/fx-orbz-report.md`.

The original installer licence was inspected read-only from the owner's local
media. The character at offset 795 in its 10,783-byte ANSI text is **TAB (09)**,
followed by `31 2e 20` (the numbered paragraph). It is not a missing printable
CP1252 glyph. Only those diagnostic bytes are recorded; no licence payload is
added to the repository. The small temporary extraction follows the IS5 file
descriptor and chunk format in upstream
[Unshield file.c](https://github.com/twogood/unshield/blob/master/lib/file.c)
and [cabfile.h](https://github.com/twogood/unshield/blob/master/lib/cabfile.h).

The parent-notification check also consulted upstream Wine's
[default window procedure](https://github.com/wine-mirror/wine/blob/master/dlls/win32u/defwnd.c):
the input HWND in wParam identifies the class whose cursor applies. A parent's
application handler can accept the notification; its default must not substitute
the parent's class cursor for the child's. The host regression covers both paths.

Host evidence: USER and the kernel core pass ASan/UBSan, as do the 64 pinned
Start/stacking frames and the EDIT/RichEdit regressions. The complete compositor
replay matched 12,819 frames, and the final focused full-screen/owned-dialog/
partial-overlap replay matched 35 frames on five presenters; both commands then
failed at LeakSanitizer shutdown because the sandbox prevents its ptrace scan.
Leak detection was retained. The required ABI command is separately blocked by
the branch's pre-existing `CP_PAGES == 30` assertion (actual value 33). These
failures must be resolved by the lead before recording a green integration gate.
