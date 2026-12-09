# fx-dsnotify: DirectSound notification positions as Windows allows them

Written 2026-12-09 by the fx-dsnotify implementer. Directive: `docs/directives/fx-dsnotify.md`.
Branch `wt/dsnotify`, base `11401a630`. Host evidence only: no image, QEMU or hardware run.

## Defect (from fx-dxextras)

- `IDirectSoundNotify::SetNotificationPositions` refused more than `WA_NOTIFICATIONS` (64) positions. The 64
  was counted across the whole process, and each source held a fixed array of 64.
- Wine 10.0 dmsynth's sink sets 100 positions.
- Measured on the img53L core with `tests/host/win32/dx81/dmusic_probe.c`:
  - 100 positions are refused with 0x80070057;
  - the performance cannot be released;
  - the device receives only ±1-LSB noise (936 nonzero frames, peak 1).

## Sources

| Source | What it establishes |
| --- | --- |
| [IDirectSoundNotify8::SetNotificationPositions](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418245(v=vs.85)) | Array of at most `DSBNOTIFICATIONS_MAX`. Errors listed: `DSERR_INVALIDPARAM`, `DSERR_OUTOFMEMORY`. "The buffer must be stopped when this method is called." `DSBPN_OFFSETSTOP` should be the last item. A new array replaces the previous one. |
| [Play Buffer Notification](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418746(v=vs.85)) | "any number of points within the buffer"; "You cannot do this while the buffer is playing." |
| [DSBPOSITIONNOTIFY](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416819(v=vs.85)) | `DSBPN_OFFSETSTOP` fires when playback or capture stops. |
| [Windows CE SetNotificationPositions](https://learn.microsoft.com/en-us/previous-versions/ms897941(v=msdn.10)) | The array must be sorted ascending (capture and playback). Count 0 with a NULL array clears it. |
| Wine 10.0 `include/dsound.h` L308, L1008 | `DSBNOTIFICATIONS_MAX 100000U`, `DSBPN_OFFSETSTOP -1`. |
| Wine 10.0 `dlls/dsound/buffer.c` L83–164 | Copies the table to `malloc(howmuch * ...)` and sorts it with `qsort`/`notify_compar`. Only NULL with a nonzero count is `DSERR_INVALIDPARAM`; a failed allocation is `DSERR_OUTOFMEMORY`. No cap, no playing check. |
| Wine 10.0 `dlls/dsound/buffer.c` L1160–1177, L1206–1255 | The table is freed with the buffer. A duplicate starts with `notifies = NULL, nrofnotifies = 0`. |
| Wine 10.0 `dlls/dsound/tests/dsound.c` L1204–1216 | A duplicated buffer fires no notifications. |
| Wine 10.0 `dlls/dsound/mixer.c` L212–278 | `DSOUND_CheckEvent` uses binary search over the sorted table, signals in offset order, and fires stop entries only on stop. |
| Wine 10.0 `dlls/dsound/capture.c` L160–196, L635–658 | Capture table: no cap, no size or playing check. |
| Wine 10.0 `dlls/dmsynth/synthsink.c` L28, L135–173, L238–282, L558 | `BUFFER_SUBDIVISIONS 100`. The buffer is `nSamplesPerSec * nChannels * 4` bytes, with one auto-reset event for all 100 positions. The sink renders one subdivision per notification. `synth_sink_wait_play_end` waits `INFINITE`. |
| Wine 10.0 `dlls/dmime/performance.c` `performance_GetTime` (GitHub mirror `wine-mirror/wine`, tag `wine-10.0`) | The performance's time comes from its master clock (`IDirectMusic_GetMasterClock`). |
| Wine 10.0 `dlls/winmm/time.c` L47, L281–289; `dlls/winmm/tests/timer.c` L216–223 | 16 `timeSetEvent` timers per process. Wine's test, which also runs on Windows, expects the 17th to fail. |
| Wine 10.0 `dlls/winmm/waveform.c` L66, L98, L2833–2891, L3495–3527 | `waveOutWrite` and `waveInAddBuffer` queue headers on an unbounded linked list. |
| [waveOutWrite](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutwrite), [timeSetEvent](https://learn.microsoft.com/en-us/previous-versions/dd757634(v=vs.85)) | Neither documents a queue-depth or timer-count limit. |
| [DSCAPS](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416821(v=vs.85)); Wine 10.0 `dlls/dsound/dsound.c` L380–383, L621 | Only hardware mixing is counted. Software buffers grow with `realloc`. |
| Windows 98 Resource Kit, chapter 12 "Overview of Multimedia" (`wrkc12_1.htm`) | "A kernel-mode system-wide software mixer, which supports DirectSound, DirectShow, and MMSYS clients". No count is given. |

Wine's GitLab raw files were read through `gitlab.winehq.org/wine/wine/-/raw/wine-10.0/`. The dmime file was read
through `raw.githubusercontent.com/wine-mirror/wine/wine-10.0/` because GitLab refused the automated fetch.

## Decisions

1. **Per-buffer table, allocated to the count given, up to `DSBNOTIFICATIONS_MAX`.** No per-process total.
   - DirectSound tables are title memory (`title_alloc`, the process heap), like the buffer's samples.
   - DirectSoundCapture tables come from the process heap (`HeapAlloc`), not the 4 MiB private budget.
   - `audio.h`: `WA_NOTIFICATIONS` became `WA_NOTIFICATIONS_MAX` (100000), and `wa_source.notify` is a pointer.
     This supersedes the "notification entries: 64 globally" quota of the frozen f5-12B boundary
     (`docs/validation/f5-12a-audio.md`).
2. **Errors.**
   - `DSERR_INVALIDPARAM`: a count above 100000, or a NULL array with a nonzero count. This is Microsoft's
     documented error.
   - `DSERR_OUTOFMEMORY` (E_OUTOFMEMORY): allocation failure, as Microsoft documents and Wine returns.
   - `DSERR_INVALIDCALL` while the buffer plays (the directive's choice):
     - Microsoft says "the buffer must be stopped" but names no error;
     - Wine does not check;
     - Wine's dmsynth stops the buffer before the call, so it is unaffected.
   - Kept from before, stricter than Wine: a NULL event, or an offset at or past the buffer size that is not
     `DSBPN_OFFSETSTOP`, is `DSERR_INVALIDPARAM`. Neither is valid input under Microsoft's documentation.
3. **The table is sorted** with a stable merge sort (`wa_notify_sort`).
   - Order: offset ascending, equal offsets in declaration order, stop entries last.
   - The mixer finds crossed positions by binary search (`wa_notify_lower`) per buffer-wrap segment, as Wine's
     `DSOUND_CheckEvent` does. Event order is unchanged: crossing order, then declaration order.
   - Capture's per-frame `dc_signal` uses the same search.
4. **Mixer reserve.**
   - Before: worst case = positions × buffer wraps per frame. Above 512 positions this exceeds the 512-event queue,
     so the renderer would stall for good.
   - Now: `wa_render` reserves exactly the events the next `frame()` queues (`crossings`, same advance and stop
     test).
   - A single frame needing more than the whole queue (more than 512 positions crowded into one frame's advance)
     renders once the queue is empty and keeps the first 512 events. Before, that case stalled the process's mixer.
5. **Lifetimes.**
   - The table is built and sorted before the audio guard is taken. The source's pointer and count are swapped
     under the guard, and the old table is freed after.
   - Readers (`wa_render`, `wa_stop`, the capture tick) all hold the guard.
   - Release frees the table after `voice_drop` has cancelled the buffer's queued events. Queued events copy the
     event handle, never the table.
   - A duplicate starts with no positions, as in Wine. Process exit takes the heap.
6. **Test oracle.** `mix_oracle.c` (the pre-fx-q3mesa renderer) now uses the new reserve rule in a naive form: the
   per-byte walk over the table. `mix_equivalence_test.c` therefore checks the production binary search against an
   independent implementation, including the queue-saturation states where the old rule diverged
   (scenario 376: 144 vs 135 frames).

## Audit of the other fixed `WA_*` limits

| Limit | CiukiOS | Windows 98 / Wine 10.0 | Reachable by a period program? | Action |
| --- | --- | --- | --- | --- |
| `WA_NOTIFICATIONS` 64 per process | refused >64 | `DSBNOTIFICATIONS_MAX` 100000 per buffer (dsound.h; MS docs) | yes: every DirectMusic title (dmsynth: 100) | **fixed** (playback and capture) |
| `WA_CALLBACKS` 512 event queue | internal queue | none (events are signalled directly) | before the fix: worst-case reserve above 512 positions stalled the mixer | **fixed**: exact reserve and the empty-queue rule. It is no longer an API limit. |
| `WA_TIMERS` 16 `timeSetEvent` | 17th returns 0 | Wine `time.c`: 16; Wine's test expects the same on Windows; MS documents no count | the same as Windows | none: matches |
| `WA_HEADERS` 64 queued `waveOutWrite` headers (per source **and** per process engine) | 65th: `MMSYSERR_ALLOCATED` | unbounded linked list (Wine `waveform.c`; MS documents no limit) | possible (a streamer with many small buffers, or several devices together); no known title | **reported**, decision 2 of the report |
| `WA_HEADERS` 64 `waveInPrepareHeader` / `waveInAddBuffer` | `MMSYSERR_NOMEM` / `WAVERR_STILLPLAYING` (33) | unbounded (Wine `waveInAddBuffer`) | as above, for recorders | **reported** |
| `WA_SOURCES` 64 sounding voices per engine | `DSERR_ALLOCATED` at Play when all 64 sound or are still being heard | software mixer has no count (RSKT ch. 12; Wine `realloc`; DSCAPS counts hardware only) | possible for a title playing more than 64 sounds at once; no known title (fx-wormsupd12u already decoupled buffers from voices) | **reported**: the ledger `[WA_LEAD][WA_SOURCES]` would need redesign |
| `WA_PRIVATE_LIMIT` 4 MiB | personality budget | design contract, not an API limit | n/a | none |
| `WA_QUANTUM` 256 / `WA_LEAD` 512 | latency | not API limits | n/a | none |

## Measurements (host)

- **Production DirectSound and engine** (`pcm_test.c` `dsnotify`):
  - 100 positions on a dmsynth-shaped buffer;
  - 100000 positions, one per frame, declared ascending and descending;
  - eight 100-position sinks together;
  - 600 equal offsets;
  - every pass renders a full 256-frame quantum.
- **Mutants.** Two mixer mutants (the old worst-case reserve; no empty-queue rule) fail that assertion.
- **Renderer cost on the host** (`-O2`, one looping 44.1-kHz stereo source):
  - no positions: 12.5 ns per output frame;
  - 100 positions: 37.5 ns;
  - 100000 positions: 132.7 ns.
- **DirectMusic on H1, production `dsound.dll`/`winmm.dll` of this tree on the img53L core**, with
  `dmusic_probe.c` waiting 2 s of real time:
  - 100, 64 and 100000 positions: S_OK;
  - the performance, segment, collection and loader releases return;
  - the device receives 169235 nonzero frames (first 514, last 328703), peak 889.
- **Same probe, img53L core:** 0x80070057, release skipped, 936 nonzero frames, peak 1.
- **Harness note.** The H1 model returns a main thread's `Sleep` after at most 10 ms
  (`tests/host/win32/installers/h1_game.c`, W32_WAIT without handles). The probe's `Sleep(300)`/`Sleep(1700)` had
  therefore played about 20 ms of real time. It now waits on `GetTickCount`.
