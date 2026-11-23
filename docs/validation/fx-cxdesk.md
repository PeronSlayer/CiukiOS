# fx-cxdesk validation

Research checked on 2026-11-23 before implementation:

- [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
  distinguishes the personal desktop directory from the common desktop. CiukiOS
  already stores a per-user hidden-name set for shared entries; apply that same
  set to shared cached links, preserving personal links with the same name.
- [Wine 10.0 desktop enumeration](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/shell32/shfldr_desktop.c#L288)
  builds desktop items through folder enumeration. CiukiOS has an additional
  shortcut-cache rendering path, so it must observe the same visibility rule.
  Wine does not establish CiukiOS's per-user hide policy.
- [Microsoft MoveFileA](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefilea)
  identifies source, destination and failure status.
  [Wine 10.0 MoveFileWithProgressW](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/kernelbase/file.c#L2344)
  traces both operands. CiukiOS's diagnostic formatter must reserve its metadata
  and quoting delimiters before splitting the remaining bytes between paths.
  The current implementation uses `repeated=N` with per-failure folding, replacing
  the review's older global `dropped=N`; retain the current format and semantics.
- [Microsoft message loops](https://learn.microsoft.com/en-us/windows/win32/winmsg/using-messages-and-message-queues)
  require the window thread to dispatch input and painting.
  [Microsoft thread creation](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-threads)
  checks creation failure and reports it. CiukiOS must report scheduling failure
  without performing synchronous mechanical device I/O on its window thread.
- The locally provided Windows 98 Resource Kit, `wrkc07_4.htm`, "Customizing
  the Desktop", describes profile folders plus registry settings defining the
  user's desktop. It supports keeping the hidden setting per user; its private
  source text is not redistributed here.

Host commands, regression evidence and integration follow-up are recorded in
`build/codex/cxdesk-report.md`.

All three regressions failed at their reported causes before the fixes. After
the fixes, the desktop suites passed (2 tests, including English and Italian),
the full Files/toolkit suite passed (46 tests, with existing frame pins), and the
production Win32/VFS file test passed both alone and in the Kernel32 suite.

The full Kernel32 suite returned 20 passes, 9 failures and 3 skips. Seven
failures are SIGSYS termination of Linux i386 runtime executables; two are fatal
LeakSanitizer ptrace/sandbox errors. Minimal empty C programs reproduce both
environment restrictions independently of CiukiOS code. The three skips are
the suite's existing guards for those same restrictions. Full qualification of
these cases remains with the lead outside this sandbox; sanitizer settings and
test outcomes were not altered.
