# fx-q3mesa: Quake III per-frame CPU on the T23 versus Linux + Mesa 7.11.2 savage

Directive: `docs/directives/fx-q3mesa.md` (owner, 2026-11-16). Implementation
date 2026-11-16. Host evidence only; there was no QEMU, image build or hardware
run.

## 1. What the T23 logs show

**The img54 session is software, not hardware.** In the netlog the directive
names (`boot-000001-d5d3cc3b-…`, build `58b59fd2c6ac-dirty`), Quake III selects
`[gl] path=mmx-sse1 phase=select reason=target_unqualified` (line 5780). It
presents through `[display] present … path=copy` and gets 25 presents in about
20 s. At line 5960 the in-lease re-probe ends `probe result=blocked
reason=marker_clear`. Its records `game_us≈750 000/s`, `syscalls≈3 400/s` and
`user_ms≈700` describe the TinyGL software rasteriser. They cannot be compared
with Mesa savage. fx-3dgate addresses that re-probe.

**The only hardware session** is in `boot-000001-7cbb63e5-…` (build
`16ab570de58f-dirty`, with fx-q3async, without fx-q3perf3), pid 53:

- At line 20612: `[gl] path=render3d … reason=qualified`.
- At line 20649: `present_lease=first-frame … path=mesa`.
- Close record (lines 21876–21877): `frames=529 submissions=11887
  words=24626331 draws=33132` and `[3d] mesa cost transport=pio
  submit_us=7796738 transfer_us=1542833 present_us=2917027 idle_waits=21054
  poll_us=2476824 submit_jobs=9733`.
- The lease ran 973.4–1086.4 s, giving **4.7 frames/s** including menu and
  load. That is 46 553 words, 22.5 DRM controls and 14.7 ms of PIO submission
  per frame.
- In-game 2-s window (line 21123): `idle_pm=35`, `top=quake3.e#159:454k158s1,
  quake3.e#160:205k124s0, display-#76:106k106s14, audio-re#20:31k31s0,
  desktop#48:30k6s0`.
  - Task #160 starts right after `dsound.dll` loads. It is the priority-15
    WinMM mixer thread (`sdk/win32/audio/runtime.c`).
- The game thread's `[win32] activity` lines from 1040 to 1077 s show
  user ≈300, kernel ≈135 and blocked ≈400 ms/s. The longest call is
  `Render3D:514` (10–16 ms); one window names `WaitOnAddress:264`.

### Per-frame budget before (measured, 200 ms frame at ~5 frames/s)

| Consumer | Share | ms/frame |
| --- | ---: | ---: |
| Quake III thread, user (Q3 + Mesa swtcl) | 29.6 % | 59 |
| Quake III thread, kernel | 15.8 % | 32 |
| WinMM mixer thread (#160), 12.4 % of it kernel | 20.5 % | 41 |
| display worker: DRM verifier, PIO, fences | 10.6 % | 21 |
| audio-render, desktop, device work, IRQ | 14.9 % | 30 |
| idle | 3.5 % | 7 |

## 2. Primary sources and the Linux reference

- **Quake III 1.32 source** (id Software, GPL): `code/win32/win_shared.c`
  `Sys_Milliseconds` calls `timeGetTime()` on every call. `code/win32/win_snd.c`
  calls the following every frame: `GetCurrentPosition` (SNDDMA_GetDMAPos);
  `GetStatus` plus `Lock` of the whole 64 KiB, 22 050 Hz, 16-bit stereo
  secondary buffer (SNDDMA_BeginPainting); and `Unlock` (SNDDMA_Submit).
  https://github.com/id-Software/Quake-III-Arena/tree/master/code/win32
- **John Carmack, "Optimizing OpenGL drivers for Quake3"**: during play 99.9 %
  of primitives go through `glDrawElements(GL_TRIANGLES, …, GL_UNSIGNED_INT)`
  with compiled vertex arrays. A driver that writes a small command FIFO
  directly reaches "about 2/3 or less" of the framerate of a decoupled DMA
  design. https://www.gamers.org/dEngine/quake3/johnc_glopt.html
- **Mesa 7.11.2** (`MesaLib-7.11.2.tar.bz2`, the tree's vendored copy):
  - `configure.ac` lines 404–409 and 460: on `i?86` Linux, `--enable-asm`
    defaults to yes and sets `-DUSE_X86_ASM -DUSE_MMX_ASM -DUSE_3DNOW_ASM
    -DUSE_SSE_ASM`.
  - `src/mesa/x86/` holds the SSE/3DNow! transforms and clip test.
    `tnl/t_vertex_sse.c` generates SSE vertex-emit code at run time.
  - `NDEBUG` is not defined by default.
  - The CiukiOS PE build (`sdk/mesa/build.py`) uses none of the assembly. It
    uses x87 C only (`-march=pentiumpro -mno-sse -mno-mmx`), as the opengl32
    ISA audit requires.
- **Linux DRM savage** (pinned `third_party/linux-savage-drm`, v6.1): the
  cmdbuf ioctl runs in the calling process's context and copies the
  client's commands to the BCI with `BCI_WRITE` (fake DMA on SuperSavage).
  CiukiOS passes each control to the display worker thread instead
  (`core/render3d_transport.c`).
- **DRI wiki S3Savage**: SuperSavage keeps PIO because vertex DMA locks up;
  it gives no frame rates. https://dri.freedesktop.org/wiki/S3Savage/
- **Linux T23 reference**: a debian-laptop post (2006-01) gives SuperSavage
  DRI glxgears at 231–236 frames/s with no game figures. A ThinkPads-forum
  post (search snippet; the page was 403 to the fetcher) gives a T22 Savage/IX
  under **Windows XP** with IBM's driver at 74–110 frames/s in a 640×480
  timedemo. **No published Linux + Mesa savage Quake III timedemo for this chip
  was found.** A matched reference needs a Linux live system with Mesa 7.11.2
  savage on the T23, run by the owner.
  https://lists.debian.org/debian-laptop/2006/01/msg00001.html
- **Microsoft**:
  - `KUSER_SHARED_DATA` (ntddk): the tick count is read from a per-process
    read-only page.
    https://learn.microsoft.com/windows-hardware/drivers/ddi/ntddk/ns-ntddk-kuser_shared_data
  - The critical section's `LockCount` and its waiter semantics (WinDbg,
    "Displaying a Critical Section").
    https://learn.microsoft.com/windows-hardware/drivers/debugger/displaying-a-critical-section
- **U. Drepper, "Futexes Are Tricky"** (mutex3: wake only from the "contended"
  state). https://www.akkadia.org/drepper/futex.pdf
- **Windows 98 Resource Kit** (read-only `build/rskt/wrkc12_1.htm` lines
  154–156): WDM audio uses kernel-mode sample-rate conversion and a kernel-mode
  system-wide mixer for DirectSound clients. An application's cursor reads do
  not run a user-mode mixing pass.

## 3. Avoidable costs found on our stack, and changes (our glue only)

1. **A kernel wake on every uncontended unlock.** This was the largest
   kernel-side cost.
   - `opengl32 gl_unlock` ran on every GL entry point.
   - `ntdll RtlLeaveCriticalSection` ran on every critical section: msvcrt heap,
     audio guard, the loader.
   - `gdi32 gdi_unlock` and `ddraw dd_unlock` / `dd_suspend` did the same.
   - Each one ended in `w32_ciuki_call(W32_WORD wake)`, which is `int 0x80`,
     record pin and copy, latency accounting and `proc_wake_word`, with no
     waiter. Quake III issues thousands of GL calls per frame.
   - Fix: opengl32 uses Drepper's three-state lock word. Critical sections use
     their existing `LockCount` waiter count: the owner clears with `XCHG`,
     then wakes only if `LockCount >= 0`. gdi32 and ddraw count waiters.
   - Uncontended paths now make no system call. Contended paths keep the same
     wait and wake semantics.
2. **GetTickCount / timeGetTime made a system call** (`W32_COUNTER`: seven PIT
   port accesses) on every call.
   - Callers include Q3's `Sys_Milliseconds` and five or more calls per WinMM
     mixer pass.
   - They now read the IRQ0-published `CIUKI_W32_SHARED` page (sequence plus
     64-bit interrupt time) with no call. The value is the counter's at the
     last tick boundary, `ticks·1193·1000/1193182`. It is never above
     QueryPerformanceCounter and is less than one tick behind it.
   - QueryPerformanceCounter keeps the PIT call (Windows 98 VTD semantics).
3. **DirectSound cursor reads, Lock and Unlock woke the priority-15 mixer
   thread.** Each `CiukiAudioUnlock` did `SetEvent`, so every such call
   preempted the game for a whole mixer pass.
   - `GetCurrentPosition` (success path), `Lock` and `Unlock` now leave the
     guard with the new private winmm export `CiukiAudioUnlockQuiet`.
   - `Play`, `Stop`, format, notification, waveOut and transport-error paths
     keep the signal. A playing source is never idle (`wa_idle`).
4. **The DRM control handoff ran at the worker's priority.** The priority-9
   game blocked on the priority-7 display worker behind desktop threads, on
   each of its ~22 controls per frame.
   - The completion queue now names the worker as its owner (`kwait_set_owner`,
     existing donation in `core/sync.c`). A caller blocked on its job lends its
     priority, as a Linux ioctl runs at the caller's priority.
5. **Telemetry**, so the next T23 run attributes the remaining CPU (section 5).

There was no change to upstream Mesa, the savage DRM verifier, savage2d.c,
`supersavage_*.c`, or the probe/gate code. Command and vertex DMA stay off on
SuperSavage.

## 4. Host measurements

`tests/host/q3mesa_bench.py` (new, not a gate) builds the real Mesa 7.11.2
savage swtcl, the DRI loader and the WGL path for i686 without sanitizers. It
replays 4 000 two-texture triangles per frame as 2 000 or 125
`glDrawElements` calls. Host: AMD Ryzen 7 7800X3D.

| Code generation | ns per glDrawElements | ns per triangle |
| --- | ---: | ---: |
| CiukiOS PE flags (x87, `-fno-builtin`, `-fno-jump-tables`) | 3 407 | 82.9 |
| Same i686 target with builtins and jump tables | 3 207 | 85.0 |

Our compile flags cost at most 6 % per draw. A gprof call-count run (`-pg`)
attributes per-draw time mostly to upstream Mesa TNL: `_tnl_import_array`
(32 per draw), `bind_inputs`, `cliptest_points4`,
`transform_points3_perspective`, the `insert_*` emitters, and
`savage_fake_dma_flush`. The opengl32 glue (`gl_lock`, `gl_current`,
`w32_gl_dispatch`, `cm_get_cost`) is about 10–15 % of the samples. These are
host nanoseconds. Scaling them to a 1 GHz PIII means assuming the clock and
IPC ratio (about 12–15×), which gives roughly 40–50 µs per draw and 1–1.25 µs
per triangle. That agrees in order of magnitude with the measured 59 ms of
user time per frame.

## 5. Per-frame budget after (model; frame rate not claimed)

| Consumer | Before ms/frame | After (estimate) | Basis |
| --- | ---: | ---: | --- |
| Q3 + Mesa user | 59 | 59 | upstream C path, unchanged |
| Q3 thread kernel | 32 | 5–12 | wake per GL call, counter calls and critical-section wakes removed; Render3D copies, pump and faults remain |
| WinMM mixer | 41 (20.5 %/s) | ≈8–10 %/s | about 11–12 → 4 calls per pass; no extra passes from Q3's cursor, Lock and Unlock calls |
| display worker (PIO) | 21 | 21 | same work as Linux's in-ioctl fake DMA |
| desktop, device, IRQ | ≈15 %/s | ≈15 %/s | to be attributed by `[3d] tasks` |

Planning projection: a critical path of about 88 ms per frame with about 75 %
of the CPU available gives roughly 8–9 frames/s in game, from about 5. A Linux
+ Mesa 7.11.2 savage model on the same chip gives about 12–13 frames/s. It
assumes the same Mesa C cost minus 10–15 % for the SSE assembly, PIO in the
ioctl, no user-mode mixer (Q3 mixes into the OSS mmap buffer) and an idle X
server. Both are models; the T23 records below are the measurement.

## 6. T23 records to read after the update

The image must reach `[gl] path=render3d … reason=qualified` (fx-3dgate).
Otherwise the figures are software figures again.

- `[3d] ops pid=<q3> other=N top=op.action:count/ms,…`, once per second:
  - `264.0` (WaitOnAddress) should be close to 0 with no contention.
  - `2.0` (Counter) should be about 0, since only QueryPerformanceCounter
    remains.
  - `514.x` (Render3D) should be about 22 per frame.
  - Native calls (audio device writes, channel I/O) appear as
    `65535.<call number>`.
- `[3d] calls … syscalls=` against the old ≈3 400/s; `kernel_ms` against the
  old ≈135 ms/s.
- `[3d] tasks pid=<q3> top=g:quake3.e#159:u/k,g:quake3.e#160:u/k,d:desktop#…,
  k:display-#…` gives per-task ticks for the game, the mixer, each desktop
  thread and the display worker. This explains the remaining desktop share.
- `[3d] prof pid=<q3> samples= user= kernel= replaced= top=page:count,…` lists
  the hot 4 KiB code pages of the game's threads:
  - `0040xxxx`–`007Dxxxx` is quake3.exe.
  - opengl32.dll (Mesa) and the other built-in DLLs sit at the bases listed
    in that image's Win32 store manifest (`scripts/win32/builtins.py` lays
    them out after the DLLs before them).
  - `c0xxxxxx` is the kernel; resolve it with `nm` on that build's `VMM.ELF`.
- `[3d] cpu … game_us desktop_us display_us`, `[cpu] top=` (2-s windows),
  `[win32] activity` for the game thread (blocked_ms and longest
  `Render3D`), and `[3d] mesa close frames=` / `[3d] mesa cost` for
  frames/s over the lease.

## 7. Continuation (second session, 2026-11-16 evening)

The lead asked for the remaining avoidable costs in our glue. The single
hardware session shows the WinMM mixer thread at 20.5 % of the CPU, the
display worker at 10.6 % and the game thread at 45 % (16 % kernel). Its
per-second `[win32] activity` lines for the mixer (task 160) give 40–60 ms/s
user and 60–95 ms/s kernel time. Upstream Mesa and the pinned DRM verifier
are unchanged.

### 7.1 Mixer thread (WinMM worker, `sdk/win32/audio`)

**Per-frame renderer cost.** `wa_render` ran once per output frame. For each
frame it scanned all 64 source slots twice: one pass for the callback
reserve, with two wide divisions per playing source, and one pass to mix. It
also divided about a dozen times per frame: lerp, the advance quotient and
remainder, two line-gain `/100` and six master-volume `/65535`, even at unit
gain. `wa_consumed` replayed every consumed frame over all 64 slots, up to
256 × 64 ledger stamps per pass. The changes:

- Registered sources, their repeat bound and their line gains are taken once
  per call. None of them can change inside a call: the worker holds the
  guard and no callback runs there.
- Unit line and master gains skip their identity arithmetic, which is exact:
  `q·65535 + r·65535/65535 = m` and `v·100/100 = v`.
- A zero lerp phase returns the sample. The advance quotient (at most a few)
  uses subtraction.
- `notify` returns at once without notifications.
- `wa_consumed` scans back from the newest consumed frame per source. The
  ledger index repeats every `WA_LEAD` frames, so `WA_LEAD` stamps cover
  every entry the forward replay could have applied last.

Output, event order, ledger stamps and cursors are bit-identical. The new
`tests/host/win32/audio/mix_equivalence_test.c` runs the previous renderer
(`mix_oracle.c`, commit afa52e1c9) as the oracle over 400 random scenarios
(2.47 M frames). The scenarios cover formats, rates, frequencies up to
100 kHz, loops, wave chains with loop flags, notifications, pan/volume,
routes, gains and focus. It fails on a deliberately broken line gain and on a
broken consumed scan.

Measured cost of a Quake III-like stream: SNDDMA's 64-KiB, 22 050-Hz 16-bit
stereo looping secondary buffer in the 44.1-kHz engine (`win_snd.c`).

| Build | Before ns/output frame | After | Ratio |
| --- | ---: | ---: | ---: |
| host x86-64 -O2 | 67.3 | 12.9 | 5.2× |
| host i686 -O2 `-march=pentiumpro -mno-sse -mno-mmx` | 68.7 | 13.8 | 5.0× |

At 44 100 frames/s that is the measured 40–60 ms/s of mixer user time on the
T23 (about 12–15× the host cost), which should fall to about 8–12 ms/s.

**System calls per worker pass** (about 190 passes/s for a 44.1-kHz stream:
`WA_LEAD` 512, refill wait `(lead − 256)/rate`):

| Call | Before | After |
| --- | ---: | ---: |
| `ResetEvent(changed)` | every pass | only after a `SetEvent` under the guard (`change_signalled`) |
| `AUDIO_GET_STATUS` | 1 + 1 per pump (`wa_pump` re-polled) | 1 (`wa_pump_polled`) |
| `write` | 1 | 1 |
| `WaitForSingleObject` | 1 | 1 |
| `/dev/mixer` line poll (10 Hz) | open + 3 DEVCTL + close (path lookup; the close takes the kernel audio service lock) | 3 DEVCTL on one kept descriptor, dropped and reopened on a refused read |

That is about 5.5 → 3.2 calls per pass, or about 1 050 → 600 calls/s. The
kernel part of each `write` (the mixer service kick in `audio_write_user`) is
unchanged. It is the same quantum mixing the audio worker would otherwise do.

### 7.2 Game thread kernel time

**Heap segment churn (the largest find).** The chain:

- Mesa in `opengl32.dll` allocates through Wine's `msvcrt.dll`.
- Wine 10.0 `dlls/msvcrt/heap.c` `msvcrt_init_heap` (lines 830–837 of the
  tree `scripts/win32/build-wine-dlls.sh` builds) creates its own heap with
  `HeapCreate(0, 0, 0)` for `_MSVCR_VER <= 100`. Our `RtlCreateHeap` gives it a 4-KiB initial
  commit, so its allocations live in growth segments of 64 KiB or more.
- `free_locked` returned a growth segment to the system on the free that
  emptied it.

Mesa 7.11.2 TNL allocates per draw: `t_draw.c` `get_space`/`free_space`
(lines 41–60). Quake III's `GL_UNSIGNED_BYTE` colour array needs
`count·16` bytes of float space in `_tnl_import_array` (line 180). The Savage
wire encoder also `malloc`s a staging copy of each command buffer (up to
320 KiB, ~22 per frame).

So a steady alloc/free that missed the free blocks did, on every call:

- a `W32_VM_ALLOC` system call;
- a zeroed segment header;
- demand-zero faults on every touched page;
- a `W32_VM_FREE` system call.

A host replay of that pattern against the previous `heap.c` maps and unmaps
1 000 segments for 1 000 16-KiB alloc/free pairs. This matches the
~200–260 page faults/s and the `VirtualAlloc`/`VirtualFree` "longest" calls
in the T23 records.

The fix: a wholly free growth segment is kept up to `RETAINED_FREE` (1 MiB)
per heap. The newest is kept, and the smallest other wholly free segments are
returned beyond the budget. Large-block segments (at or above the NT
VirtualAlloc threshold, `0x7f000`) are still returned at once. NT behaves the
same way: a heap gives memory back only beyond its `DeCommitTotalFreeThreshold`
(PE load configuration directory,
https://learn.microsoft.com/windows/win32/debug/pe-format#load-configuration-layout),
and large blocks are VirtualAlloc'ed and freed directly.

`tests/host/win32/heap_retain_test.c` (ASan/UBSan) checks:

- 1 000 × 16-KiB alloc/free pairs: 1 map, 0 unmaps;
- 2 × 1 000 varying 4–320-KiB requests: the second pass makes 0 maps and
  0 unmaps;
- 600-KiB blocks: unmapped on every free;
- 24 simultaneous 100-KiB segments: the kept total stays ≤ 1 MiB;
- `RtlValidateHeap` passes, and destroy returns every mapping.

**DirectInput buffered reads.** `GetDeviceData` ran a full USER pump (several
system calls) on every call. Quake III's `IN_DIMouse`
(https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_input.c) reads
one record per call until the buffer is empty: 17 pumps for 16 records. A
request the buffer already satisfies now returns the oldest records without
a pump. Size queries and flushes (no output buffer), zero counts and requests
the buffer cannot satisfy still pump first, so arrival order is kept.
`GetDeviceState` is unchanged. The new case in `session_test.c` drives the
production USER/v3 stack with packets left in the channel. It checks that the
records come back in order and that only the short request pumps (counted by
the device's notification event).

### 7.3 Display worker

Its per-frame cost is the PIO submission (14.7 ms/frame of `submit_us`) and
the engine polls (`poll_us`, 4.7 ms/frame over the session). Both are in
`savage2d.c`, which fx-savageddx owns and this lane must not touch. The
remaining glue on the worker, per job, is:

- the lease check: two `kmutex` sections;
- `drm_reap`/`mesa_poll`;
- `idle_trim`, the context scan and the caps snapshot;
- the staging verifier output: a 186-KiB copy per frame, which Linux also
  makes when it builds the BCI stream.

Each of these is microseconds against milliseconds of PIO. Nothing was
changed there without a measurement; `[3d] tasks`/`[3d] prof` from the next
T23 run will show whether any of it is visible.

**Finding for the savage2d.c owner (fx-savageddx); not changed here.** On
SuperSavage without a command overflow buffer, the BCI queue holds 32
entries, so the Mesa path (`savage2d_drm_queue` → `fifo_send_budget`) asks
`fifo_space` for room every 32 words or fewer. Whenever the previous status
read showed used entries (`fifo_busy`), `fifo_space` waits `POLL_US` = 5 µs
**before** its first status read, and 5 µs between reads. The pinned Linux
verifier's own wait, `savage_bci_wait_fifo_s4`
(`third_party/linux-savage-drm/savage_bci.c` lines 103–114), reads
`ALT_STATUS_WORD0` first and paces with `udelay(1)` only while the queue is
still too full. At 46.5 k words per frame that is about 1 450 queue checks,
or up to about 7 ms per frame of fixed delay, inside the measured 14.7 ms
of PIO submission per frame. That holds even when the engine already
drained. Reading first with Linux's 1-µs pacing would keep the same 32-entry
bound and the same deadlines and slices.

### 7.4 Records to compare on the next T23 run

- `[win32] activity` for the mixer thread: user_ms should be about 10 ms/s,
  down from 40–60. kernel_ms should be lower by the dropped status, reset and
  line-poll calls.
- `[3d] ops` for the game: `3.x` VirtualAlloc and `4.x` VirtualFree near 0 in
  game. `[3d] calls … faults=` should be far below ~200/s.
- `[3d] tasks`: the mixer's ticks, `[cpu] top=` and frames/s
  (`[3d] mesa close frames=` over the lease).

## 8. Third session (2026-11-16 evening): kernel glue per frame

Scope from the lead: the remaining kernel time in the game thread, the
texture upload path through our DRM glue, and lease presentation. Upstream
Mesa 7.11.2 and the pinned Linux Savage DRM files are unchanged;
`savage2d.c`, `supersavage_*.c` and the probe/gate code are untouched.

### 8.1 What the T23 hardware session shows (7cbb63e5, pid 53)

- Steady play (1028–1086 s), `[win32] activity` of the game thread:
  user ≈300, kernel ≈135, blocked ≈400 ms/s. The longest call is
  `Render3D:514` (10–23 ms) in almost every window.
- From 1015 s to 1027 s the game was still reading files (`file-cost-window`:
  2 663 calls, 548 ms kernel in 4 s). That is the level load, not play.
- `[3d] mesa cost` over the lease: `present_us` 5.5 ms, `transfer_us`
  2.9 ms, `submit_us` 14.7 ms, `poll_us` 4.7 ms and 40 idle waits per frame.
  `upload_bytes=0` in frame 60, so texture uploads happen while the level
  loads, not in steady play.
- The CPU is a single Pentium III. Every microsecond the display worker
  spends is taken from the game.

### 8.2 Finding: the worker released the engine between controls

- The display worker runs `w32_render3d_poll` before every job and every
  10 ms during a lease. Its `drm_reap` called the driver poll,
  `savage3d_mesa_poll`.
- Whenever the queued stream had drained, that poll finished it and called
  `mesa_release`. That restored the 2D state, set the 3D engine's power back
  to the firmware value and left the drawing claim.
- The client's next control then entered again (`savage3d_mesa_queue`
  setup), re-saved the shared state and powered the 3D engine on.
- A CPU-bound game drains the engine between most of its ~22 controls per
  frame, so most controls paid this cycle.
- On Linux the DRI client keeps the hardware lock context. Mesa 7.11.2
  `savage_xmesa.c` `savageGetLock` (lines 824–870) re-emits state only on
  real contention, and explicitly ignores 2D use of the engine.

Change (`savage3d.c`, `savage3d.h`): `savage3d_mesa_poll` still retires
completed tickets on every poll (`savage2d_drm_poll`). The ring's event
deadlines therefore stay current, the same as before. A drained claim is
released only after the client has submitted nothing for
`SAVAGE3D_MESA_HOLD_US` (20 ms, two worker periods).

The other paths are unchanged and still synchronize and release at once:

- presentation (every frame);
- CPU transfers;
- close and lease loss (`drm_reap` closes a dead lease first);
- mode teardown.

Host cost model (`tests/host/savage3d_async.inc`, production owner and
2D engine model, 22 drained controls then the frame barrier):

| Per frame | Before | After |
| --- | ---: | ---: |
| BCI words written | 418 | 187 |
| MM48C24 power writes | 44 | 2 |
| status/halfword register reads | 550 | 46 |
| event-status reads | 88 | 25 |

Every register read is an uncached PCI/AGP read. Intel SDM Vol. 3A §11.3:
UC accesses are not combined, reordered or speculated. Each completes
before the next one starts.

### 8.3 Lease presentation

- The owner's `mesa_present` used to call `savage3d_mesa_guards_sample`
  (barrier, claim, 128 sampled guard words) and then `savage3d_mesa_present`
  (barrier, claim, copy).
- After the copy, `scanout` checked both guard pages of the front buffer
  completely: 2 048 uncached reads every frame.
- Now one call makes one barrier and one claim. It samples all four planes,
  copies, and then samples the front buffer's pages at the same density
  (16 words per page, `sampled_guards`): 160 reads per frame instead of
  2 176.
- The copy's destination ends where the private heap begins (`heap_first`
  is the front guard page when the leased mode fills the framebuffer). An
  overrun therefore reaches the first sampled word.
- Open and close still check the complete pages.
- The native (non-Mesa) scanout keeps its full check.

The new test case checks the read count, the copied pixel, the restored
state, and a sampled overrun (refused, `-EIO`, offset reported). It also
checks that an unsampled overrun is caught by the full check at close.

### 8.4 Texture upload records

- `sdk/mesa/device.c` split every texture upload into 64 KiB records.
- Each record is one `W32_RENDER3D` system call, one worker job and, on
  Savage, one engine barrier and claim (`savage3d_mesa_transfer` begins
  with `savage3d_mesa_sync`).
- The kernel's wire bound (`render3d_wire_valid`) and
  `savage3d_mesa_transfer` both accept 256 KiB. The other families' kernel
  transfers stop at 64 KiB (i810, matrox, sis).
- `struct cm_driver` now carries `transfer_bytes`: Savage 262 144, every
  other family 65 536, so they do not change.
- A 256×256 RGBA8888 mip chain is now 2 records instead of 6.
  `mesa_wgl_test` uploads 1 MiB + 2 KiB in 5 records (17 before).

Not changed:

- The upstream 2.2 upload synchronization (`savagetex.c` 1043–1047:
  flush, emit, wait idle).
- The per-dword uncached writes into the heap. The heap mapping is UC:
  `vmm_replace_mmio`, outside the framebuffer's MTRR write-combining range.
  See "Decisions".

### 8.5 Wire staging

`savage_wire.c` used to `malloc` and `free` a staging record (up to 320 KiB)
for every command buffer, through Wine msvcrt's private heap.
`cm_device_staging` now keeps one record per device and grows it to the
largest size used. It is freed when the device closes.

### 8.6 Records to read on the next T23 run

- `[3d] mesa cost`: `present_us` and `idle_waits` per frame should fall.
  The present no longer reads 2 048 guard words, and a frame should have
  about one release instead of one per control.
- `[3d] tasks`: the display worker's ticks per frame.
- `[win32] activity`: the game's `blocked_ms`.
- `[gl] second … upload_bytes=`: texture traffic during play. If it is
  not 0, the UC heap mapping is the next item.
- `[3d] mesa close frames=` over the lease: frames per second.
