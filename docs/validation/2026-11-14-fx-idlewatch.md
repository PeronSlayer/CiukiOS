# Desktop idle watchdog fixture

## Research and decision

The relevant primary references are Microsoft's [WaitMessage documentation](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-waitmessage),
[The Update Region](https://learn.microsoft.com/en-us/windows/win32/gdi/the-update-region),
and the owner's Windows 98 Resource Kit, chapter 28, “The Process Scheduler”
(`build/rskt/wrkc28_4.htm`, read in the lead's checkout). WaitMessage blocks
until a new message requires processing; the Resource Kit describes background
threads preserving shell responsiveness. Update regions track invalid content
that needs repainting, independently of elapsed idle time. These references
do not define CiukiOS's watchdog threshold. The 500 ms threshold remains the
existing project policy.

Inspection of `apps/desktop/desktop.c` shows that `desktop_input_pending()`
and `desktop_watchdog_work()` start the frame-debt clock when the desktop
first owes input or visible work. Repeated publication while debt remains
must not restart that clock. Worker activity alone owes no visible frame.

The old `idle_wake_test()` ages a frame stamp while no debt exists, then
publishes first input and expects an immediate stall. That ordering predates
fx-deskstall2's fresh-debt timestamp and conflicts with the current policy.
Correct the fixture to publish input before aging it, retain the positive
stall assertion, and exercise fresh input, repeated debt publication and the
21,097 ms idle-stage stall through production watchdog functions. No production
timeout or exemption needs changing for this assertion.

Host command results and limitations are recorded in
`build/codex/fx-idlewatch-report.md`. Host replay can establish diagnostic
behavior, but cannot qualify hardware scheduling or prove the trial-machine
freeze itself has been eliminated.

## Host result

The original gate run reproduces both failures (12 tests, 2 failures). With
the fixture corrected, all 12 gate tests pass. The focused stall suite passes
both tests, including the new 21,097 ms replay, and both also pass during
the complete desktop run.

The full desktop suite completes 405 tests in 5141.679 s with 178 failures,
58 errors and 8 skips. It is not a clean integration gate: besides unavailable
LeakSanitizer inspection and missing SDK/NetSurf prerequisites, the run reports
a Files entry/list heap-use-after-free, frame-golden mismatches and socket
assertions. The report separates those findings for lead triage; no production
source, sanitizer setting or pinned frame was changed to accommodate them.
