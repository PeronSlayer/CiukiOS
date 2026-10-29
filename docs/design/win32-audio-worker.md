# Win32 audio worker waits (fx-w32audio)

Research and implementation decision, 2026-10-29.

The original worker in `sdk/win32/audio/runtime.c` ran at relative priority
15 and called `Sleep(1)` after every pass. `timers.c` acquired the guard for
each of its 16 slots. `wa_pump` submits at most 256 frames per call, against
a maximum 512-frame lead; the kernel consumes source frames in mixer quanta.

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
f1-101 producer registration/lead reporting. Use relative priority 2
(THREAD_PRIORITY_HIGHEST in the normal process class), with the existing
bounded kernel producer boost when the device reports insufficient lead.
Do not permanently request time-critical priority for timer scans, mixer-line
queries or application callbacks. This is a Ciuki policy choice informed by
the different Wine workers, not a claim that Windows 98 uses priority 2.

Use an auto-reset event for API changes. Signal under the guard on API unlock;
the worker resets it under the same guard before observing state. An API
change after observation remains signalled through the following wait. The
worker itself uses the guard directly and does not signal its own pass;
reentrant application callbacks can signal an extra pass. Read-only API
unlocks also signal conservatively, preserving the frozen cross-DLL boundary.

Refill up to two existing 256-frame quanta per pass, stopping on errors or no
progress. Compute the next wait from the consumed-frame lead with one quantum
of safety reserve: floor((lead - 256) * 1000 / rate), at least 1 ms. At 48 kHz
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
interrupt those waits. No new kernel or public SDK ABI is needed.

## Evidence

The implementation report in `build/codex/fx-w32audio-report.md` records exact
host commands, wake counts, timer timing, replay underruns and CPU shares.
Quake III CPU-share and hardware latency remain lead validation work.

The scheduler replay prices the original 17 guard pairs/pass versus one new
guard pair plus an extra pair's cost for resetting the event. Absolute CPU
costs are assumptions swept across three values, not hardware measurements.
It also retains a stress case holding pass cost at 600 microseconds despite
the removed locks: CPU share improves but source gaps occur once demand
exceeds the kernel producer boost budget. The priority choice therefore
requires the lead's Quake III continuity/CPU validation; host wake counts do
not establish a hardware underrun bound. Read-only API calls can cause extra
wakes through the existing unlock boundary, so a game issuing many audio
queries need not reproduce the isolated steady-stream wake count.
