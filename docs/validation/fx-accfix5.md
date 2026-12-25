# fx-accfix5 acceptance corrections

Research and implementation decisions for the four defects in
`docs/directives/fx-accfix5.md` (in git history).

- Microsoft's [MCI open command](https://learn.microsoft.com/en-us/windows/win32/multimedia/open)
  initializes the drive; [status](https://learn.microsoft.com/en-us/windows/win32/multimedia/status)
  separately exposes media presence/readiness and track information. The existing
  `mcicd.c` already permits an empty tray, but its device control calls can wait.
  CD Player must show its window before device work and perform device commands
  on a serialized worker. Empty-media results belong in the display, without a
  modal error. Closing the window must not wait for outstanding device I/O.
  [CreateThread](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createthread)
  runs the request independently; a zero-timeout
  [WaitForSingleObject](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitforsingleobject)
  checks completion without waiting. The UI owns its model until it starts a
  worker snapshot and consumes that snapshot only after the thread signals.
  Close hides the window immediately and cancels further queries between
  in-flight commands. A worker closes the MCI device before destruction and
  [ExitProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess),
  so analog playback is stopped too. A close request never joins/waits on the
  UI thread and never displays the worker's late error.
- Microsoft's [Run history description](https://devblogs.microsoft.com/scripting/how-can-i-retrieve-a-list-of-the-commands-typed-into-the-run-dialog-box/)
  identifies per-user RunMRU entries, MRUList and the two-character suffix.
  [RegSetValueEx](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsetvalueexa)
  replaces a named value. Retrying this specific history update is safe when the
  whole sequence reloads its handles/state. Do not replay arbitrary registry
  mutations. Keep transient history work pending on the existing desktop worker
  and never turn history persistence failures into user notifications.
- The owner's Windows 98 Resource Kit, local read-only extraction
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc27_2.htm`, “Using Registry
  Checker” and Table 27.8, distinguishes the protected-mode ScanRegW backup
  from real-mode ScanReg restore, and specifies a backup after successful
  startup. `wrkc31_5.htm` describes user-specific RunMRU information.
  These are Windows 98 behaviors, independent of NT's NTVDM architecture.
- The failed self-test log reports an immediate ESRCH (`backup_ms=0`) after the
  DOS window closed, without a checker dispatch log. The Registry Checker
  client retains a service endpoint across unrelated calls from startup to the
  later self-test. Scope its endpoint to one complete checker operation, with
  no automatic replay of a backup whose outcome is unknown. Preserve all
  identity/lease checks; log their specific refusal reasons for integration
  evidence. The old log cannot establish which check revoked the endpoint.
- The native launch adapter returns a PID (nonnegative success) whereas the
  customization worker returns zero or a negative errno. Normalize at that
  boundary; keep negative launch errors intact.

Host verification and remaining integration evidence are recorded in
`build/codex/fx-accfix5-report.md`. No image or QEMU validation is performed by
the implementer.

## Amendment 1: bounded history and media replacement

Research checked on 2026-10-30 before implementation:

- Microsoft's [WM_ENDSESSION](https://learn.microsoft.com/en-us/windows/win32/shutdown/wm-endsession)
  covers both shutdown and Log Off, and recommends saving state frequently.
  The local Windows 98 Resource Kit `wrkc31_5.htm`, HKEY_USERS, confirms that
  RunMRU belongs to the current user's profile. Neither source specifies an
  Explorer MRU retry count or timeout. The directive's silent abandonment is
  implemented with project limits: four attempts, five seconds per pending
  update, and a two-second history drain shared by shutdown and Log Off.
  History failure must not obstruct either transition or a later save.
- Microsoft's [MCI info](https://learn.microsoft.com/en-us/windows/win32/multimedia/info)
  defines media identity independently of media presence; [status](https://learn.microsoft.com/en-us/windows/win32/multimedia/status)
  provides track positions, types and lengths. The existing CD driver refreshes
  its TOC when the kernel media generation changes, but returns NO_IDENTITY
  for the already parsed identity query. Supply an opaque TOC fingerprint
  through that existing command, without changing public headers. The worker
  checks it before and after requests, reloads a complete TOC on replacement,
  and refuses a Play selected from the previous disc. Bracket TOC loads with
  identity checks and invalidate every incomplete load, preserving the actual
  MCI error. This avoids rescanning every track on each position poll.

These are CiukiOS implementation limits and decisions, not measured Windows 98
Explorer timeout values. Round 2 host evidence is in
`build/codex/fx-accfix6-report.md`.
