# AutoPlay after a session launch

Research checked 2026-10-29 before implementation.

Primary sources:

- [Microsoft: Enabling and Disabling AutoRun](https://learn.microsoft.com/en-us/windows/win32/shell/autoplay-reg):
  per-user Explorer policy, CD-ROM exclusion bit 0x20, Shift suppression and
  foreground-window cancellation.
- [Microsoft: STARTUPINFOA](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-startupinfoa):
  startup feedback expires; it is not an indefinite claim on input.
- Windows 98 Resource Kit, Appendix G, `wrkappg_1.htm`, read from the owner's
  extracted book: holding Shift bypasses AutoRun for the inserted disc.

Repository comparison: `media_run` queries state, volumes and CD slots;
`media_poll` delivers the snapshot to the shell and AutoPlay. The kernel
permits these observation requests for live user sessions. The per-volume
choice uses the Desktop hive, which libreg resolves to the current profile.
There is no `NoDriveTypeAutoRun` implementation/default excluding CD-ROMs.

The LOGON-owned Windows server hands endpoints to `desk_w32_poll`, which marks
each accepted transport `awaiting_frame=1`, `launch_feedback_remote=1`.
Those flags can survive on a retained connection without a visible first
frame. `input_owned` in AutoPlay treats them as an unconditional, permanent
block before even submitting the probe. By comparison, `desk_cursor_update`
already bounds first-frame feedback to five seconds. A window hidden during
launch can likewise retain `launch_frame_pending`: completion clears that
flag only for visible, expanded windows.

Decision: bound AutoPlay's first-frame deferral by the same five-second
launch interval, require a live channel, and keep ordinary foreground,
menu, Run and drag ownership checks. Do not change the user's saved action,
the diagnostic record format, the acceptance case or security permissions.
The five-second interval is the existing CiukiOS feedback policy, not a
claim that Windows uses that exact interval for AutoPlay.

The supplied failing serial capture shows the probe worker idle, CD Player's
window hidden, then the insertion notification and a later CD Player hang
dialog. The retained-frame blocker is reproduced on the production AutoPlay
path with fake transport/storage boundaries. Re-running `acc-desktop-cd` on
the integrated image remains the lead's responsibility; host evidence alone
cannot establish that this was the only cause in that guest run.

Host verification: the new consumer regression fails on the original code
with the insertion still queued and no content probe, then passes with the
bounded wait. It covers both first-frame flags, the exact five-second
boundary, Run retaining input, desktop teardown/recreation with the same
profile and a second profile's independent saved action. The native Win32
lifecycle test also reproduces the producer through `desk_w32_start` and
`desk_w32_poll` with `logon_session=1`: the server reports no pending startup
while its accepted windowless connection still has `awaiting_frame=1`.

The production AutoPlay, desktop launcher (including media readiness and
retry), native desktop model, focused Win32 lifecycle and acceptance record
format checks pass. Security device, LOGON and identity suites were run with
their existing leak checks enabled; their runners fail because LeakSanitizer
cannot inspect processes under the sandbox's ptrace restriction. The wider
Win32 adapter suite has two failures for the same reason. These are blocked
checks, not passing security evidence. Exact commands/results and logs are
listed in `build/codex/fx-acc-autoplay-report.md` for the lead.
