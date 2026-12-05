# fx-q3cpu2 — the remaining CPU cost of a Quake III frame on a PIO-fed 3D engine, named and cut

Directive `docs/directives/fx-q3cpu2.md` (2026-12-04). Worktree `wt/q3cpu2` from `e02aaed65` (upd13h plus the
probe classification fix).

Evidence read: the trial machine's network log of package upd13h, boot 128 (private, read in place, never copied
here; the figures below are aggregates of its per-second records), and the symbol maps of the installed build
`be25f52ef`. The Quake III 1.32 session at 800x600x32 is 204 one-second records. Every figure under "expected" is
an expectation for the next package, not a measurement. Nothing here was run in QEMU or on hardware.

## 1. Sources

- Linux v6.1.100 `drivers/gpu/drm/savage/savage_bci.c`, pinned copy `third_party/linux-savage-drm/savage_bci.c`
  (<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1.100>):
  `savage_fake_dma_flush` 523-558 writes each faked-DMA page with one `BEGIN_BCI(n)` (the FIFO wait) and then one
  `BCI_WRITE` per word, with nothing between the stores. `savage_bci_wait_fifo_shadow` 53-79 is the only wait.
- Linux v6.1.100 `savage_state.c`, pinned copy `third_party/linux-savage-drm/savage_state.c`:
  `savage_dispatch_vb_prim` and `savage_dispatch_vb_idx` emit, for every vertex a primitive names, the dwords
  its skip mask leaves (`vtx_size = 8 or 10 - popcount(skip)`); `savage_bci_cmdbuf` copies the whole vertex buffer
  of every ioctl (`vb_size`) into kernel memory before the walk.
- Mesa 7.11.2 `src/mesa/drivers/dri/savage` (<https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-7.11.2/src/mesa/drivers/dri/savage>):
  `savagetris.c` `savageChooseVertexState_s4` 1001-1120 builds the skip mask from the attributes the GL state
  needs (W only for projective textures and fog, C1 only for specular or fog, ST0/ST1 only for enabled units);
  `savageioctl.c` `savageFlushCmdBufLocked` 542-632 sends `vb_size = clientVtxBuf.total*4` (the buffer's capacity)
  with every command buffer and never discards the buffer while an indexed batch is open (`firstElt != -1`).
- xf86-video-savage 2.3.9 `savage_driver.c` 1598-1603: no command DMA on SuperSavages; the faked DMA is the
  upstream path (as in `fx-q3submit.md`).
- Windows shell change notifications: "If a change occurs after a call to FindFirstChangeNotification but before
  a call to FindNextChangeNotification, the operating system records the change. When FindNextChangeNotification
  is executed, the recorded change immediately satisfies a wait for the change notification."
  (<https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findnextchangenotification>);
  "multiple notifications can be combined into a single notification" (SHChangeNotifyRegister,
  <https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shchangenotifyregister>).
- Windows mixer notifications: `MM_MIXM_CONTROL_CHANGE` "is sent by a mixer device to notify an application that
  the state of a control associated with an audio line has changed. The application should refresh its display and
  cached values for the specified control."
  (<https://learn.microsoft.com/en-us/windows/win32/multimedia/mm-mixm-control-change>).
  This is the Win32 shell and multimedia model; nothing here involves DOS sessions (neither Windows 9x V86 nor NT
  NTVDM).
- CiukiOS: `docs/design/win98-class-resource-management.md` R1 (at most 1 ms between kernel safe points),
  `docs/validation/fx-kstall.md` and `fx-u13savage.md` (the safe points of the Savage waits and of the bulk
  store loop), `fx-q3submit.md` (the deferred queue), `fx-q3cpu.md` section 10 (the checks CiukiOS adds to the
  Linux verifier).

## 2. The second and the frame (trial machine, upd13h, boot 128, 800x600x32)

Medians of the per-second records; a frame is 39.5 ms at the median 25.3 frames a second. The kernel rows are the
1 kHz profile of the game's process (`[3d] prof`, `[3d] prof64`) resolved with `VMM.map` and the module's load base
(`[kmod] loaded name=SAVAGE.CKM ... ro=c1000000`).

| part | per second | per frame | whose |
| --- | --- | --- | --- |
| game and Mesa, user mode (`user_ms`) | 455 ms | 18.0 ms | |
| - `quake3.exe` itself | at least 82 ms (session average of the listed addresses) | 3.2 ms | the game |
| - `user32` `u32_display_cache` with `primary_qualifies`, `resident_abandon`, `w32_fill` | 14 ms | 0.55 ms | ours (section 5) |
| - `opengl32` `swizzle_copy` (texture uploads), `wsock32` `transfer_ex`, `msvcrt` `memmove` | 5 + 5 + 3.5 ms | 0.5 ms | ours and the game's |
| - Mesa TNL, clipping, vertex emission (`_tnl_draw_prims`, `savage_render_triangles_elts`, ...) | the rest, spread below the per-second top list | | upstream |
| kernel, in the game's process (`kernel_ms`) | 313 ms | 12.4 ms | |
| - `SAVAGE.CKM` `hw_write_bci` (c100ad00, c100ad40): the BCI stores and the loop around them | 113 ms | 4.5 ms | the device's stores; the loop's bookkeeping ours |
| - `ktime_cycles`, `ktime_tsc_per_ms` (c03adac0, c03ada80): two clock calls before every BCI store | 99 ms | 3.9 ms | **ours** |
| - `memcpy` (c057cec0): command and vertex buffers from the client, words into the deferred queue | 43 ms | 1.7 ms | upstream's copy, and the queue's |
| - `SAVAGE.CKM` `ciuki_savage_draw` (c103c500, c103c680): the per-vertex checks and the pixel bounds of every draw | 30 ms | 1.2 ms | **ours** |
| - `cpu_point` (c0331e40): the scheduler safe point every 64 BCI stores | 22 ms | 0.9 ms | **ours** |
| - everything else (`udelay` 2.7, the system call path, file locks) | about 6 ms | 0.2 ms | |
| desktop under the lease (`desktop_us`) | 49 ms | 1.9 ms | **ours** |
| - of it turns woken by a watch or a completion (19 of 20 turns, 3.7 ms each) | about 35 ms | 1.4 ms | |
| display worker (`display_us`, the queue's hand-over) | 10 ms | 0.4 ms | the queue's |
| sleeps (`sleep_us`), none of them for FIFO credit | 39 ms | 1.5 ms | the engine's |
| engine busy (`gpu busy_us`) | 386 ms | | the device's |

Seconds by bound: 150 CPU, 28 mixed, 26 GPU. The CPU-bound seconds are the target.

How the three hot kernel addresses were told apart: the installed build's `ktime_cycles` is 23 bytes at
c03adab0 with its `rdtsc` at +0x13; a sample taken during `rdtsc` shows the next instruction, c03adac5, which
is the 64-byte bucket c03adac0. The bucket's other occupant, `ktime_elapsed_us`, has no caller on this path.
`ciuki_savage_draw` compiled from the installed source has the installed size (2287 bytes): its bucket +0x470 is the
vertex memo loop, +0x5f0 the pixel-bounds loop.

Vertex words: Mesa's savage driver and the Linux verifier are byte-identical to upstream in `third_party/`, so the
skip mask and the dwords emitted per vertex are upstream's for the game's state; the port emits no vertex word
upstream would skip. On the copy side the port already does less than upstream: `sdk/mesa/drivers/savage/savage.c`
trims `vb_size` from the buffer's capacity to its used prefix (fx-t23q3). What remains is section 5's candidate.

## 3. What was removed

### 3.1 The clock calls and safe points inside the BCI store loop

`owner.c` `hw_write_bci` called `owner_wait_point()` before every store since fx-u13savage (2026-12-02): two calls
(`ktime_cycles`, `ktime_tsc_per_ms`) and, every 64 stores whatever the time, `hw_delay_point()` ->
`fbdev_hw_wait_point`/`kpreempt_point` -> `cpu_point`. At about a million words a second that is the 99 + 22 ms
above, more than the stores themselves cost, in a loop where upstream has nothing.

- `src/kernel/include/ciuki/hw_delay.h` `hw_poll_bulk_point` (new, lines 50-72): the safe point of a bulk store
  loop, offered once per `HW_POLL_BULK_WORDS` (32) stores. With a calibrated TSC the rule is the elapsed one alone
  (a safe point once 0.5 ms has passed since the last, as before); the 64-access cap stays the rule only while the
  TSC is not calibrated, when no time can be read.
- `src/kernel/drivers/video/s3savage/owner.c` `hw_write_bci` (2608-2622): the loop calls it at every 32nd word
  (and at the first word of every call, so many short writes are bounded like one long one).

R1 is kept: the point is observed at most 32 stores late, 16 us at the slowest UC bus recorded (0.45 us a store).
The latency suite's model (20 us a store, 5 pages under the presenter) still bounds the stretch (640 us against
its 2000 us limit). Word order, addresses and the absence of any status read are unchanged.

Expected: clock calls from about 2 per word to 1 per 32 words (99 -> about 3 ms a second); safe points from one
per 64 stores (about 17,000 a second) to one per 0.5 ms of stores (about 230 a second; 22 -> under 1 ms); the
loop itself loses the inlined budget arithmetic. **About 115 ms a second certain, up to about 150 with the loop's
part: 4.5 - 6 ms a frame.**

### 3.2 The pixel bounds of draws nobody asks for

`mesa_drm.c` `draw_planes` walked every index of every draw (two float-to-integer conversions and four
comparisons each) to tell the host which pixels of the lazily zeroed planes the draw touches. Once the planes have
been used (a game's first frames clear and draw them), `mesa_plane_use` returns at its first test and the bounds
are thrown away.

- `mesa_drm.h` `mesa_drm_set_plane_pending` (new, optional; a call of its own so no host table changes) and
  `savage3d_owner.c` `mesa_plane_pending` (2660-2668, set in `dri_screen`): nonzero while a colour or depth page
  still waits for its first use (the tests `mesa_plane_use` starts with), asked per plane: the private front
  plane of a client that swaps to the scanout is never used and stays stale, so only the draw's colour target
  and, with zBufEn, the depth plane are asked.
- `mesa_drm.c` `draw_planes` (430-446): the colour target is read first; without a front-plane hook for this draw
  and without pending pages the function returns before the walk. A draw into the front plane of an exclusive
  full-screen client keeps the walk (its empty-box rule decides whether the scanout is left). A host that sets no
  hook is asked for every draw, as before.
- `mesa_drm.c` `ciuki_savage_draw` (505-520): the vertex memo's table and stamp are loop constants (they were
  read from the client record for every index). Same checks, same order, same counters.
- `[3d] mesa close ... bounds= bounds_skipped=` reports the draws with and without the walk.

Expected: the bounds loop is about a quarter of the function's listed samples, the memo loop the rest:
**about 7 - 10 ms a second, 0.3 - 0.4 ms a frame.** No check of the security model is removed.

### 3.3 The desktop's wakes under an exclusive lease

In the 273 s of the lease the desktop's loop was woken 2347 times by something other than input, a client or a
timer: 1064 by a shortcut-folder watch, 805 by the mixer watch, 478 by a worker's completion. The folder watch is
not a probe timer: one watched subtree is wider than the kernel's directory list (`links watch ... wide=1`), so it
is signalled by every file the system writes on the volume (the log's storage barriers, twice a second). Each wake
is a whole turn (3.7 ms: `turns=20 busy_us=75000` per 2 s) to refresh a Start menu, a tray volume and a
notification that are not on the screen.

- `apps/desktop/lease_watch.h` (new): `desk_lease_watch_polled`. Under an exclusive lease (`v3_lease_state == 1`,
  nothing composed) the mixer watch and the shortcut-folder watches are left out of the poll set; both are
  level-triggered in the kernel (readable until the desktop re-arms or reads them), so the first turn after the
  lease serves every change in between with one read, as a Windows change notification handle and a posted mixer
  message do. Input, clients, completions, media, the Win32 listen and console descriptors, the spooler,
  SerialKeys, session and network state stay polled.
- `apps/desktop/desktop.c` main loop (6530-6535, 6552-6553): the two poll-set entries ask the policy.

Not suspended: completions. They carry the results of jobs (a client's launch among them); the 478 are expected to
fall with the wakes that started their jobs, and `[desktop] lease-wakes completion=` will say.

Expected: `links` and `mixer` wakes 0 under the lease; turns from about 20 to 4 - 6 per 2 s record;
**about 28 ms a second, 1.1 ms a frame**, and the game is preempted that much less often.

### 3.4 Sum

About 150 - 190 ms of the 1000: 6 - 7.5 ms of the 39.5 ms frame. Applied to the CPU-bound seconds: **median about
30 frames a second (25.3), p10 about 21 - 22 (18.3)**; the GPU-bound seconds (26 of 204) do not change, and the
mixed ones gain less. The game's settings, Mesa and the Linux DRM are untouched (`third_party/` is byte-identical
to the base).

## 4. Host tests

- `tests/host/savage_bulk_point_test.c` (new, in `test_mesa_savage.py`): the production `hw_write_bci`, cut out of
  `owner.c`, with the production `hw_poll_bulk_point` on a counted clock; only the bus cost of a store is modelled.
  One second's words (1,080,320) at 0.11 us a store: 33,996 TSC reads (the old loop: 1,080,320 and as many
  calibration reads), 236 safe points (the old loop: 16,880), longest gap between points 503 us; at 0.45 and at
  20 us a store the gap stays within 0.5 ms plus 32 stores; many 1-7 word writes are bounded alike; without a
  calibrated TSC a point every 64 stores, as before; the words reach ascending offsets from the window start.
  **Fails on the old code** at the clock assertion.
- `tests/host/mesa_anim3d_test.c` (the real Mesa driver through `drm.c` and the pinned verifier), new block
  "fx-q3cpu2 draw bounds": with `plane_pending` 0, 24 draws reach the engine unchanged (`check_frame` decodes them
  from the words), `plane` is not called, `bounds_skipped` counts them; with pages pending the footprints are
  those of before. **Does not compile on the old code** (no `mesa_drm_set_plane_pending`, no `bounds` counters).
- `tests/host/desktop/lease_watch_test.c`, `test_lease_watch.py` (new): the policy table; boot 128's pattern on a
  level-triggered model: 2341 lease wakes with every watch polled, 480 with the policy (the completions and three
  media changes), every watch served after the lease, nothing lost; the desktop loop's two poll-set entries use
  the policy and the media watch does not. **Fails on the old code** (no `lease_watch.h`).
- `tests/host/test_kernel_latency.py` `kstall_test.c` `bulk-ready`: the production bulk loop under the presenter
  with the scheduler model (unchanged test, new loop).

Results of the suites are in `build/codex/q3cpu2-report.md`.

## 5. Named, not removed

- **`user32` `u32_display_cache`** (`sdk/win32/user32/display.c:239`): about 14 ms a second of the game's user
  time (0.55 ms a frame) in a function that rebuilds the visible region and the lease snapshot of every window
  slot at every call; something calls it several times a frame during play (the lease acquire path at
  `display.c:427` and `u32_sync_window` both end in it without a change test). The file belongs to the lane working
  on Half-Life's start path (fx-hltrain); it was left alone and is named here for that lane or the next.
- **The vertex buffer's re-copied prefix.** About 9 MB of vertex data a second are copied for about 1.1 million
  queued BCI words (4.3 MB), each vertex emitted once per index that names it: at least half of the copied bytes
  are vertices an earlier command buffer of the same frame already sent (Mesa keeps the buffer until it is full
  and passes it whole; upstream copies even its unused capacity). About 15 - 18 ms a second of `memcpy`. Skipping
  the unchanged prefix needs the client to name it and the verifier to keep the previous copy in a fixed place:
  a wire change, to be sized first (a counter of the bytes below the previous submission's cursor in
  `[gl] second`).
- **The deferred queue's copy** (4.3 MB a second, about 8 ms): the price of fx-q3submit's missing FIFO sleeps.
- **Completion wakes under the lease** (section 3.3).
- Outside the lease the same log shows the shortcut worker scanning 42 directories every 250 ms for minutes at the
  desktop (`links-scan n=180`, about 230 ms each): the wide watch again, signalled by the system's own log
  writes. It does not cost the game anything (no scan ran during the lease) and belongs to a desktop lane.

## 6. To check on the trial machine

Quake III at 800x600x32, the same map as boot 128:

- `[3d] prof pid=` top list: `c03ad000` (boot 128: 99 a second) and `c0331000` (22) out of the first places; the
  module's first page (`...a000`, 113) lower. The addresses move with the build: name them with the new maps
  (`hw_write_bci`, `ktime_cycles`, `cpu_point`).
- `[3d] calls kernel_ms`: from 313 to about 180 - 200 (median); `[3d] driver submit_us`: from 235 to about
  110 - 130; `[3d] cpu game_us` down by the same.
- `[3d] second frames`: median about 30 (25.3), p10 about 21 - 22 (18.3).
- `[desktop] lease ... turns=` from about 20 to 4 - 6 per record, `busy_us` from about 75,000 to under 25,000;
  `[desktop] lease-wakes ... mixer=0 links=0` (or no such line); `[3d] cpu desktop_us` from 49 ms to about 20.
- `[3d] mesa close ... bounds=... bounds_skipped=...`: `bounds_skipped` close to `draws`.
- After the game: the tray volume and the Start menu follow a change made during the game within the first
  second (one `links watch` or `links-scan` record, the mixer read).
- Unchanged: `[3d] sleep fifo_sleeps=0`, no `[accel] savage 3d-hang`, no `event-late`, `[3d] mesa close ...
  error=0`, `[3d] mesa defer state=close ... dropped_words=0`, no `[audio] transport error-halt` during play
  (the safe points of the store loop are fewer; the audio refill must still find one every 0.5 ms).
- Visible: frame order, menus and pointer, level load, Alt-Tab and quit as before.
