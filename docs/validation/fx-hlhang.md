# Half-Life display restore investigation

Research and implementation record for `docs/directives/fx-hlhang.md`.

## Primary sources and implementation decisions

- Microsoft [ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa): a NULL mode and zero flags restore the default display. Preserve the saved desktop mode across a failed restore.
- Microsoft [IDirectDraw7::RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode): restore the mode preceding exclusive mode. Invalidate presentation before restoring, but keep recovery ownership until restoration succeeds.
- Microsoft [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp): notify application activation/deactivation through the existing USER activation path; lease loss also invalidates DirectDraw surfaces through the existing lease event.
- Microsoft [CreateDialogParamA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createdialogparama): controls may be initialized in WM_INITDIALOG. Diagnose initialized static labels without collecting edit/password contents.
- Microsoft [LoadStringA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-loadstringa): loads numeric string resources from a module. Raw IDS_MAIN names alone do not establish that this API failed.
- Valve's [Half-Life SDK](https://github.com/ValveSoftware/halflife) is game-side source, not the complete original launcher/engine. Do not substitute invented strings for unresolved application resources.
- Linux man-pages [poll](https://man7.org/linux/man-pages/man2/poll.2.html): wait on descriptor readiness with a timeout and handle EINTR/descriptor errors. The Open Group specification URL was inaccessible (HTTP 403). Replace the native libreg client's periodic sleeps with readiness waits, preserving the RPC's single deadline and enabling the kernel's existing channel priority donation through REGISTRY to ACCOUNTS.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc12_1.htm` and `wrkc30_3.htm` in the lead checkout: DirectDraw acceleration and HAL/AGP video-memory ownership. This does not justify switching modes while driver initialization still owns hardware.

## Evidence

The supplied boot38 log records a mode 273 lease, asynchronous Savage 2D
initialization, a new modeless dialog, then a mode 280 restore refused with
`accel_init=1`. The kernel returns EIO and discards its owner; the desktop keeps
the tuple and retries it, receiving EACCES thousands of times. Accelerator
restart is scheduled intentionally by `fbdev_change_end()` after each mode set.

The fix must wait outside the presenter mutex for initialization, reserve the
mode-change admission while waiting, retain recovery state after restore
failure, and bound desktop retries by both time and attempt count. If hardware
continues refusing restoration, keep composition fenced and report a terminal
failure rather than allowing writes through an invalid display grant.

The 22 HL main-thread activity intervals naming REGISTRY before the menu cover
62950–89845 ms and aggregate 22398 blocked ms. Their longest individual waits
are 38–95 ms, not one second. `Service op=512 action=7` is w32srv's intentional
idle wait (`wait_work`), not a registry operation. The native REGISTRY client
polls ACCOUNTS using nanosleep; this cannot donate priority to its server.
Readiness waiting removes the timer-only wait and enables priority donation
without caching account authorization or weakening any per-request identity
check. Its effect on startup latency still requires the lead's trial.

## Recovery and diagnostics

Presentation is invalidated on the first revoke attempt, while the recovery
tuple remains valid for restoring the saved desktop mode. The kernel watchdog
and explicit revoke share three actual attempts, spaced by 50 and 100 ms. A
completed revoke for that tuple is idempotent. Other tokens remain refused.
Desktop composition stays suspended until the mode restore succeeds.

The desktop also limits revoke calls to three timed attempts. Its state 2 is
pending restoration; state 3 is a terminal refusal, with no further hardware
retries. A once-per-second ownership query can reconcile a successful kernel
recovery that raced the last reply. A permanent hardware failure remains
fenced; unconditional desktop recovery in that case is still a lead decision.
The existing two-second restore watchdog remains armed across retries. The
initialization wait can last five seconds per actual attempt, so the timeout
path is not a two-second recovery guarantee.

RT_DIALOG/RT_STRING lookup records now report module handle, name/ID, size,
success and error (128 records per process, no payload text). Dialog records
also capture the first nonempty visible static aggregate if it arrives after
the initial show; edit/password contents are excluded. These are diagnostic
changes. The original Half-Life string source and blank dialog have not been
identified: the actual installed binaries/resources are unavailable here.

Host commands and results, including the registry fixture's sandbox
LeakSanitizer shutdown failure, are recorded in
`build/codex/fx-hlhang-report.md`. No original-game or hardware result is claimed.
