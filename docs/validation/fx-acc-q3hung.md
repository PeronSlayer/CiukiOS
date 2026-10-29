# fx-acc-round1 D: installer responsiveness

## Sources and decision

[Microsoft IsHungAppWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-ishungappwindow)
defines a five-second interval without PeekMessage, excluding startup and input
waits. [Microsoft's hang guidance](https://learn.microsoft.com/en-us/windows/win32/win7appqual/preventing-hangs-in-windows-applications)
also describes detecting messages left unretrieved for five seconds. This later
Win32 API documentation supplies the directive's responsiveness rule; its DWM
ghost implementation is not a Windows 98 architectural requirement. The local
Windows 98 Resource Kit, `wrkc28_8.htm`, describes asynchronous input and queues
per Win32 thread.

Repository comparison: USER's `u32_pump` takes a window's PING on its owning
thread and sends the PONG there. Desktop `desk_flush` starts the five-second
clock only on successful PING delivery. Neither an unrelated process nor an
unrelated window thread is a valid source of that response. Retain these rules
and the acceptance assertion without increasing the timeout.

The desktop IPC loop takes at most 16 packets from each transport per turn.
It previously published a global `drain_ns` after every bounded pass, including
passes that stopped at the budget with an already transmitted PONG still
queued. This is not evidence that the application failed to retrieve messages.
An empty read of a different channel is not that evidence either.

Decision: retain the receive budget, track the last EAGAIN observation on each
transport, and require that observation after the PING deadline before marking
its windows unresponsive. Shared v3 windows use their transport anchor's
observation from the current receive turn. Clear the observation at each turn;
an earlier empty read cannot validate a later budget-limited pass. Evaluate
heartbeat timeouts after IPC, so a PONG queued since the preceding turn gets
its receive opportunity before the desktop declares a hang. EINTR and budget
exhaustion do not publish an empty read. Keep
the actual receive turn in the host replay so this property covers production
code rather than a reconstructed detector. Existing direct protocol fixtures
can still supply the explicit legacy drain clock when they bypass receiving.

## Recorded image and limits

The supplied run `f627080e` used image
`7c01ad465503f9ab8401f3c0e412eb85007b869bf5bc97b9319e1b2f6127bfd0`
from `c18eff9cb` plus the Wine refresh. Its manifest records
`sdk/win32/user32/messages.c` as
`a62df23dbb7dcf2f22fe7db9336ec14ede17dbe602dfc4704a57b50b7652c5dd`.
That revision still polls in ten-millisecond slices. The fx-w32idle merge
`33c953323` is later; its event-driven waits cannot be the cause of this run.

Serial lines 5430–5431 mark windows 3 and 6 unresponsive; 5506–5507 recover
both via PONG. Further transitions affect the background, progress and shell
folder windows (87 timeout entries, 77 PONG recoveries overall). Line 37904
records the installer's normal exit, code zero.
Those records establish timeout/recovery, not which packets remained queued:
the run has no receive-depth or PeekMessage timestamps. The host regression
proves the bounded-drain defect, but cannot prove that it explains every
transition in this original installer run. A lead-owned canonical image and
acceptance rerun remain necessary; do not report this as guest qualification.

Exact host commands and outcomes are recorded in
`build/codex/fx-acc-q3hung-report.md`.
