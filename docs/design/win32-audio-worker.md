# Win32 audio worker waits (fx-w32audio)

Research and implementation decision, 2026-10-29.

The original worker in `sdk/win32/audio/runtime.c` ran at relative priority
15 and called `Sleep(1)` after every pass. `timers.c` acquired the guard for
each of its 16 slots. `wa_pump` submits at most 256 frames per call, against
a maximum 512-frame lead; the kernel renders 256 output-frame quanta and
retires source frames according to their rate and rational resampling phase.

Primary sources reviewed:

- Windows 98 Resource Kit, local read-only `build/rskt/wrkc12_1.htm`,
  “Overview of Multimedia”, DirectX and WDM Audio: DirectSound exposes
  mixing/playback/capture; WDM provides kernel mixing shared by DirectSound,
  DirectShow and MMSYS. This chapter does not specify numeric worker priorities.
- Microsoft [Using Streaming Buffers](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee419014(v=vs.85)):
  use the play cursor or notifications to determine when to refill.
- Microsoft [waveOutOpen](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutopen):
  `CALLBACK_EVENT` signals buffer-state changes and supports waiting on events.
- Microsoft [waveOutGetPosition](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutgetposition):
  playback position is the completion clock.
- Wine 10.0 [dsound/mixer.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dsound/mixer.c),
  `DSOUND_mixthread`: event wait with a fallback timeout, followed by mixing.
- Wine 10.0 [dsound/dsound.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/dsound/dsound.c),
  `DirectSoundDevice_Create`: time-critical mixer priority.
- Wine 10.0 [winmm/waveform.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/winmm/waveform.c),
  `WINMM_DevicesThreadProc`/`WINMM_StartDevicesThread`: device events and messages,
  infinite wait, inherited thread priority (no SetThreadPriority).
- Wine 10.0 [winmm/time.c](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/winmm/time.c),
  `TIME_MMSysTimeThread`/`TIME_MMTimeStart`: earliest timer deadline, condition
  variable wake on changes, time-critical priority, callbacks outside the lock.

Wine 10.0 is implementation evidence, not proof of Windows 98 internals.
The Microsoft APIs permit position polling as well as notifications. Neither
these sources nor the Resource Kit establish an exact Win98 worker priority.

## Decision

Keep the existing stream, source limits, consumed-frame clock and kernel
f1-101 producer registration/lead reporting. Amendment 1 selects relative
priority **15** for the event-driven worker, superseding priority 2 plus the
bounded producer boost: the comparisons below show that priority 2 loses
continuity even after the target correction and delays output-free service.
The sleeping worker spends only the bounded pass on audio/timer/capture work.
The kernel's independent lead reporting and shared producer budget remain.
This follows Wine's time-critical dsound mixer and winmm timer service; it
is not a claim that every Windows 98 audio path uses one user-mode priority.
Microsoft's [DirectSound Driver Models](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/bb318679(v=vs.85))
also distinguishes VxD mixing in Dsound.vxd from WDM's shared kernel mixer.

Use an auto-reset event for API changes. Signal under the guard on API unlock;
the worker resets it under the same guard before observing state. An API
change after observation remains signalled through the following wait. The
worker itself uses the guard directly and does not signal its own pass;
reentrant application callbacks can signal an extra pass. Read-only API
unlocks also signal conservatively, preserving the frozen cross-DLL boundary.

Refill up to two existing 256-frame quanta per pass, stopping on errors or no
progress. Refill whenever any source frames have retired. At 44.1 kHz a
256-output-frame quantum retires 235 or 236 source frames, leaving about
277 queued: the old <=256 refill trigger repeatedly woke at 1 ms until the
next output quantum. Compute the next wait from the consumed-frame lead with
one quantum of safety reserve: floor((lead - 256) * 1000 / rate), at least 1 ms. At 48 kHz
a full lead yields 5 ms; waiting the entire 10.667 ms would empty the source
and leave no scheduling margin. Keep the 512-frame maximum and latency target.
Short writes/EAGAIN retry after 1 ms when the lead is below the reserve.
Callbacks due before the refill deadline shorten the wait.

The pass takes the guard once, services timers without a lock per unused
slot, and releases around foreign callbacks. Timer deadlines remain wrap-safe,
periodic missed ticks coalesce and preserve phase. Recompute the earliest
timer deadline after callbacks, and subtract time spent processing from the
refill deadline. Do not let shorter timers force unnecessary rendering.

The native capture and mixer-line APIs currently expose no waitable change
notification. Retain bounded fallback checks: active capture every 5 ms
(at most 240 incoming frames, below the existing 512-frame pass capacity),
and mixer lines every 100 ms as before. Idle timer-only clients therefore
check lines at 10 Hz, rather than spinning at 1 kHz. API start/stop/changes
interrupt those waits. The added native target declaration is specified below;
the cross-DLL WinMM/DirectSound interface is unchanged.

## Evidence

The implementation report in `build/codex/fx-w32audio-report.md` records exact
host commands, wake counts, timer timing, replay underruns and CPU shares.
Quake III CPU-share and hardware latency remain lead validation work.

## Amendment 1: reachable targets and independent urgency

Research was checked again against the same primary sources: Wine 10.0 `dsound/dsound.c:357-358`
and `winmm/time.c:198-205` explicitly request time-critical priority, while
`dsound/mixer.c:722-744` waits on a device event and `winmm/time.c` waits for
the earliest timer deadline. Microsoft's streaming-buffer documentation
permits cursor polling or notifications; waveOut completion follows the
playback position. The local Resource Kit `wrkc12_1.htm`, WDM Audio section,
describes shared kernel audio processing but gives no numeric priority.

Declare a per-stream target in output frames with the copied
`AUDIO_SET_PRODUCER_TARGET` control, before producing. The Win32 runtime
declares `512 * output_rate / engine_rate`. The kernel validates that it
exceeds one output quantum and fits the resampled ring. Behind means below
target minus 256 output frames; recovery means at least target. Undeclared
native producers keep 1536/1792; DOS SB16 thresholds are unchanged. Reset
retains the declaration; a format change requires redeclaring it. The
ordinary shared producer budget is unchanged.

Select priority 15 after comparing it with priority 2 plus producer boost.
Priority 15 also services timer-only and capture-only clients
without requiring an output producer. Work still has the existing fixed
bounds: two 256-frame render quanta, four 128-frame capture reads, 16 timer
slots and the bounded completion queue per pass. Application callbacks run
outside the guard and cannot have an unconditional CPU-time bound.
The evidence below distinguishes modeled per-pass cost from measured host
runtime cost and from the lead's pending T23/Quake III measurements.

The scheduler replay prices the original 17 guard pairs/pass versus one new
guard pair plus another pair's cost for event reset. Rendering is 2 us/frame,
fixed work is 90 us/pass and the guard-pair price sweeps 15/30/45 us. These
are CPU-cost assumptions, not hardware measurements. Each pass submits at
most two 256-frame batches; output consumption proceeds during work and
preemption. Results cover 43 s after a 3 s warm-up, with the existing T23
device workload, 10% compositor demand and a continuously runnable game:

| Guard pair | Poll at 15: worker / game | Wait at 2 + boost: worker / game / gaps | Wait at 15: worker / game / gaps |
| --- | --- | --- | --- |
| 15 us | 36.93% / 34.68% | 11.47% / 60.14% / 0 | 11.98% / 59.63% / 0 |
| 30 us | 51.10% / 20.51% | 12.02% / 59.59% / 3 | 12.57% / 59.04% / 0 |
| 45 us | 59.88% / 11.73% | 12.50% / 59.11% / 3 | 13.17% / 58.44% / 0 |

Priority 15 retains the amended worker/game shares and yields zero gaps.
Its maximum modeled pass CPU is 1144/1174/1204 us; the largest wall time is
1554 us, including preemption. With the deliberately unreduced 600 us fixed
cost plus 2 us/frame, priority 2 still has 3 gaps; priority 15 has zero,
maximum 1624 us CPU and 1974 us wall time. Stress worker/game shares are
18.70%/52.91% at priority 2 versus 21.50%/50.12% at 15: additional modeled
CPU cost necessarily lowers game share, so the normal 12-13% worker figure
must not be claimed for this stress case.

Output-free scheduler replays cover 1/2 ms timers and 5 ms capture service,
beside a runnable game, with and without recurring real input grants. With
100 us modeled service cost, priority 15 is at most 2 ms late; capture's
maximum service interval is 7 ms (336 incoming frames, below capacity 512).
Priority 2 is up to 23 ms late and capture can wait 25 ms with input boosts.
No output stream or producer registration is used in these cases.

The production runtime tests consume 48 kHz output quanta using rational
resampling, during processing and dispatch delay as well as waits. They
sweep 17 device phases and dispatch delays 0/500/1000/2000 us at input rates
11025/22050/44100/48000: 272 cases, zero gaps. The 11025 Hz application
format retains the existing 44100 Hz engine conversion; native mixer tests
also cover a genuine 11025 Hz kernel stream and its 2229-output-frame target.
Steady runtime wake counts are 200/100/200/200 per second (10 when idle),
with one guard acquisition per pass. Start-during-sleep and exactly-once
completion checks use the consumed-source clock after output resampling.

The report records actual host CPU measurements of 400 production passes
with all 64 PCM source slots populated: sanitized mean/max 576.8/1136 us,
optimized (-O2) mean/max 260.9/536 us, with a 5 ms host CPU regression
ceiling. These measurements, and the modeled
bounds above, exclude unbounded foreign callback execution and cannot be
promoted to a physical T23 timing guarantee. Read-only API calls can cause
extra wakes through the existing unlock boundary. The lead must measure
real Quake III continuity, game/worker CPU shares and ping response before
claiming the same figures for the cinematic.
