# fx-savage2dq: queued desktop rectangles and bounded channel donation

The [kernel review correction](fx-revfix-kernel.md) restores v1 per-record
completion waits. The one-idle/event measurements below describe the earlier
implementation and do not qualify the corrected executor. Request batching
and bounded driver submission remain; current host evidence is in the
fx-revfix-kernel report.

Directive: `docs/directives/fx-savage2dq.md`, including its reference to the
fx-t23desk report and validation. Host work only; hardware evidence belongs
to the lead. Clock checked with `date -Is` before writing this record.

## Sources and implementation decisions

- X.Org **xf86-video-savage 2.3.9**, upstream
  [release archive](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2).
  The cached release under the lead checkout's
  `build/downloads/f7-sources/xf86-video-savage/xf86-video-savage-2.3.9/`
  identifies itself as 2.3.9 in `configure.ac`. Its `src/savage_exa.c`,
  `SavageSolid` and `SavageCopy`, reserve FIFO space and stream BCI words;
  `SavageDoneSolid` and `SavageDoneCopy` do not wait. `SavageEXASync`
  waits for idle at the access boundary. `src/savage_xaa.c` uses the same
  WaitQueue/BCI_SEND pattern and installs `SavageAccelSync` as XAA Sync.
  Online upstream source mirrors checked:
  [savage_xaa.c](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_xaa.c),
  [savage_accel.c](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_accel.c).
- That release's `src/savage_driver.c`, `WaitQueue4`, reads the FIFO used
  count. `ShadowWait` emits the 2D wait and a nonzero 16-bit event tag,
  skipping zero at wrap. The online
  [driver source](https://raw.githubusercontent.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-savage/master/src/savage_driver.c)
  confirms the sequence. CiukiOS retains its existing conservative 32-word
  no-COB capacity, status masks, bounded polling, event-MMIO completion on
  SuperSavage, and device fault containment. No shadow DMA is introduced.
- Microsoft [Priority Boosts](https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts)
  describes temporary dynamic boosts and their quantum decay.
  [Scheduling Priorities](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities)
  says high-priority work must be brief. These are scheduling policy
  references, not documentation of a Windows channel donation protocol.
  CiukiOS donation must retain only a live dependency, with immediate
  withdrawal at reply completion; existing input/I/O boost decay remains.

Repository comparison: Savage's legacy operations synchronously complete
each rectangle; the batch executor also syncs after every native record.
The desktop already has an ordered, retained-target batch API. Use it for
adjacent fills/copies, flushing before CPU presents and at frame end.
Only the Savage native batch callback defers completion; legacy entry points
keep their synchronous contract. Batch completion prefixes advance only
after a proven sync. CPU fallback always syncs first.

Ordinary channels cannot distinguish a callback from a reply by looking at
payload bytes. The W32 server's ordinary replies currently earn outbound
read credits, so its later idle read can donate back to the game. Introduce
an explicit reply-send flag: a successful reply consumes one peer request
credit and creates none for the replying side. Unmarked duplex callbacks
retain their existing behavior. Framed services already have an explicit
reply boundary and keep it.

Verification and benchmark results are recorded in
`build/codex/fx-savage2dq-report.md`.

## Host findings

The production compositor replay at 1024x768x32 preserves engine operation
counts and upload bytes. Platinum Start-menu open/hover/close falls from
37.9 to 22.2 requests per frame; the 760x520 drag falls from 10.4 to 8.4.
The earlier trial-rate model changes from 11.13 to 9.57 ms for the menu and
from 3.96 to 3.75 ms for the drag. These are modeled costs, not measured
hardware times. Ciuki Blue shows the same direction (39.6 to 23.1 menu
requests, 10.5 to 9.1 drag requests). CPU upload boundaries still require
synchronization, so a frame with interleaved uploads can contain several
native batches.

The register/presenter model submits 23 dependent rectangles with one idle
wait and one SuperSavage event at 16 and 32 bpp, with no FIFO overflow.
It also checks tag wrap, a delayed parser, wrong-event and full-FIFO faults,
offscreen fill-to-copy ordering, and overlapping copies. The executor tests
cover a conservative failure prefix, sync before CPU fallback, and clean
cancellation without quarantining a working engine. Visible-frame tests
compare queued and synchronous paths with the full software oracle; engine
operation counters remain separate from batched request counters.

The channel replay covers immediate withdrawal on reply enqueue, repeated
RPCs, overlapping old replies and new requests, and a subsequent idle
server read that lends no priority to the client. The scheduler replay
uses the trial task IDs 46 and 125 at inherited priority 15, checks three
seconds of CPU work at base priority after release, and retains a separate
live donor. Existing framed-service lifetime, duplex callback, cancellation,
exit and boost-decay checks remain in the suite.

Hardware qualification remains with the lead: menu/drag latency and frame
cadence, FIFO/event behavior on the T23, shared 2D/3D transitions, fault
containment and the absence of long-lived reverse W32-server donation.
