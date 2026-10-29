# fx-acc-round2 A: Quake III installer and Start menu

## Sources and implementation decisions

- [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
  distinguishes the current user's Programs folder from common program groups.
  [Shell Links](https://learn.microsoft.com/en-us/windows/win32/shell/links)
  describes links as references to their actual target objects. The captured
  VISE output is a personal `quake3.lnk` targeting `c:\Q3Ademo\quake3.exe`.
  Keep that shortcut and the exact executable-start predicate. Initialize the
  profile before starting the desktop shortcut worker, which copies the
  personal Programs path once. Inventory links under personal profiles as
  well as the common Start menu; retain the file size/hash requirements.
- [Microsoft IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow)
  defines the five-second message-retrieval criterion, excluding startup and
  input waits. [Hang guidance](https://learn.microsoft.com/en-us/windows/win32/win7appqual/preventing-hangs-in-windows-applications)
  describes responsiveness per window thread. Its later DWM implementation
  is not a Windows 98 architectural requirement.
- [Microsoft PeekMessageA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-peekmessagea)
  retrieves the calling thread's messages and services synchronous messages.
  [WM_CREATE](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-create)
  runs before CreateWindow returns. A live owner pumping during creation
  must acknowledge a heartbeat, even while application events await completed
  window creation. A different thread cannot acknowledge it on the owner's
  behalf. Keep serial matching, five seconds and the desktop receive budget.
  The production USER regression fails before the fix: a PING is deferred
  solely because `w->creating` is set, although the owner is retrieving
  messages. Service that owner's PING during creation and let deferred PINGs
  pass application events awaiting creation. Keep application events in FIFO
  order and defer foreign-thread PINGs to their actual owner.
- The owner's local Windows 98 Resource Kit, `build/rskt/wrkc28_8.htm`,
  **User**, describes asynchronous input and separate Win32 thread queues.
  It was read in place from the main clone; no private book text is copied.

## Captured evidence

Run `7726b439`, image SHA-256
`7d71f0d5dd8c8e0ba8206e3719325eed2fa2d906042445171d6e581ab5f67394`:

- Serial 294 starts the shortcut worker before serial 297 records the loaded
  profile. The old `shell_setup` calls `links_start` before
  `desk_logon_profile`; later scans retain the worker's empty personal root.
- The read-only overlay contains ten VISE links below
  `C:\WINDOWS\Profiles\u000003e8\Start Menu\Programs\Quake 3 Arena Demo`.
  `quake3.lnk` targets `c:\Q3Ademo\quake3.exe`. The independent inventory
  omitted all personal links. Both installed payload hashes pass.
- Serial 5229 launches **Calculator**, pid 14, after the Start menu key
  sequence encounters a menu without the installed group. Serial 5646 starts
  `C:\Q3Ademo\quake3.exe`, pid 16, after the diagnostic Run fallback;
  its first frame and normal exit do not qualify the failed Start menu step.
- The installer exits normally at serial 5090. There are 87 installer timeout
  transitions and 77 recoveries, plus 14 game timeouts and 14 recoveries:
  these make the figure's 192 lines. That figure includes both processes.
  The original log contains no PING/PONG serials or owner PeekMessage times;
  it cannot attribute every interval to creation, file-copy message pumping,
  or desktop scheduling. Do not treat a production host reproduction of one
  defect as proof that every captured transition has that cause.

Timeout/recovery records now also include the outstanding PING serial, actual
send time, transport empty-read time and current monotonic time. The lead's
next acceptance capture can correlate these without per-heartbeat log spam.

Exact host commands, reproduction outcomes and remaining guest evidence are
recorded in `build/codex/fx-acc2-q3-report.md`.
