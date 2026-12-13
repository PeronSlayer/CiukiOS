# fx-hlmenu6m: page measurement boundaries

Research rechecked 2026-12-13 while resuming the interrupted implementation.
This change addresses only the two measurement findings on c73e7e0e9.

- [Wine 10.0 win32u/dce.c, window_surface_flush](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/win32u/dce.c#L553-L582)
  locks the surface, reads its dirty bounds, and resets them only after a
  successful flush. CiukiOS readiness harvests held-DC writes into damage.
  Decision: check that damage is empty after readiness has harvested, before
  completing a page summary, in both leased presentation and desktop
  composition. Preserve staging, submission, retry and readiness behavior.
- [Wine 10.0 server/window.c, expose_window](https://github.com/wine-mirror/wine/blob/wine-10.0/server/window.c#L1703-L1751)
  and [ReactOS winpos.c, exposure](https://github.com/reactos/reactos/blob/master/win32ss/user/ntuser/winpos.c#L2084-L2100)
  compute exposure from visible regions. These rules and the existing page
  painting behavior are outside this measurement correction.
- [Microsoft WaitOnAddress](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitonaddress)
  documents a wait that can end on a signal or timeout. This API is a modern
  CiukiOS implementation mechanism, not a Windows 98 API. Page attribution
  is our diagnostic policy: classify only the completed syscall's blocked
  ticks overlapping the page's BEGIN snapshot. Cap each page's charge by
  the owner task's cumulative blocked ticks since its own snapshot; use
  that same overlap for word/IPC totals and longest wait. Do not change
  scheduler accounting, syscall duration or wait behavior.

Repository check: `paint_record()` includes an owner's open blocked interval
in the BEGIN snapshot; `task_start()` commits that interval on wake, before
`w32_latency_record()` calls `w32_paint_blocked()`. Therefore the charge for
each page is `min(completed_syscall_blocked, max(0, blocked_end - blocked_start))`.
Each page computes its own overlap without truncating the duration used by
other pages. A page begun after the completed wait receives zero charge.

The display change moves only the diagnostic completion condition after the
existing harvest, including its equivalent desktop-composition condition.
It does not change painting, staging, readiness, submission or retries. No
public ABI, record format or generated input changes are required.

Host evidence, immutable-base regressions and exact outside-sandbox reruns
are recorded in `build/codex/hlmenu6m-report.md`.

Host results: all seven new immutable-base scenarios reject c73e7e0e9 at
their measurement assertion and pass with the correction. The three
late-harvest cases also pass in the alternate dialogs harness. Round 12,
round 13, USER32 (one i386 test skipped), GDI32 and the round 5/8/9/11
comparisons pass. The dialogs module passes 43 tests; its compiled-PE
fixture test reaches an i386 OpenWatcom compiler killed by sandbox SIGSYS
after restoring the missing local Wine header dependency. LeakSanitizer
and i386-dependent checks require the lead's outside-sandbox rerun.
Generated log-schema/API-reference checks and `git diff --check` pass.
