# fx-w32audio: the Win32 audio worker sleeps until the mix needs it

- **Written:** 2026-10-29 22:40 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-w32audio`, branch `wt/fx-w32audio` from `wt/integ11b` (with fx-acc-round4 merged).
- **Evidence:** `../CiukiOS-wt-fx-acc4/build/codex/fx-acc4-report.md`, section B3. acc-t23 on integration 11b round 3, Quake III, run `b5a0666e`.

## Finding

During the Quake III intro cinematic, the game's window thread (`quake3.exe#68`) answered the desktop's pings only after 7.6, 11.4 and 28.4 s. That produced 11 real "not responding" records.

The thread was starved, not blocked:
- `top=quake3.e#70:536k…, quake3.e#68:117k…`;
- `boosts_starvation=224/224`.

Thread #70 is the Win32 audio worker in `sdk/win32/audio/runtime.c`. It runs at `SetThreadPriority(worker, 15)` in a 1 ms `Sleep(1)` loop that polls the device, lines, input and timers and mixes (`mix.c`). It used 54 % of the emulated CPU and was still behind (`[sched] audio_producer … boosts=87 over_budget=86`). The game thread got 10–12 %.

Windows 98's DirectSound and waveOut mixing is driven by the device's buffer position and notifications, not by a 1 ms poll at time-critical priority. Research it: Resource Kit under `build/rskt/`, Microsoft DirectSound and waveOut documentation, and the Wine 10.0 dsound and winmm mixer threads, already the source of the reused DLLs. Record the sources.

## Scope

1. The worker sleeps until the earliest of these events, instead of polling every 1 ms:
   - the mix lead needs refilling (`WA_LEAD` 512 frames ≈ 10.7 ms at 48 kHz);
   - a multimedia timer is due;
   - a buffer is played, stopped or changed (an event the API calls already signal);
   - input or a line change arrives.

   Take the lock once per pass, not once per timer slot. Keep the f1-101 producer contract with the kernel scheduler (`sched_audio_producer` and its lead reporting) and the existing latency targets.
2. Review the priority: time-critical 15 only while the lead is below target, or a lower normal-high class otherwise. Document the choice against Windows 98's dsound and winmm worker priorities.
3. Host tests:
   - with a steady stream, the worker wakes about once per refill period (count the wake-ups), not every millisecond;
   - timers still fire on time;
   - underruns do not increase in the existing audio replay models;
   - a CPU-share measurement in the T23 replay model (`tests/host/t23_audio_producer_test.c`) shows the worker's share falling.
4. Report the expected effect on the Quake III game thread's share. The lead verifies it on QEMU.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially, with `nice -n 19`:
  - the Win32 audio and winmm host tests;
  - `tests.host.win32.media`;
  - the kernel latency and producer replays (`discover -s tests/host -p test_kernel_latency.py`).
- Write the report to `build/codex/fx-w32audio-report.md`.
