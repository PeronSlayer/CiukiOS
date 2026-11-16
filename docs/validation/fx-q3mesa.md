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
