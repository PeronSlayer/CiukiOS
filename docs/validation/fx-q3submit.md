# fx-q3submit — the FIFO wait of a PIO-fed 3D engine overlaps the client's next work

Directive `docs/directives/fx-q3submit.md` (2026-12-04). Worktree `wt/q3submit` from `7bef4623c` (upd13g).

Evidence read: the trial machine's network log of package upd13g, boot 124 (private, read in place, never copied
here; the figures below are aggregates of its per-second records). The Quake III 1.32 session at 1024x768x16 is
243 one-second records between the `scanout-front state=enter` and `state=close frames=7907` records. Every figure
under "expected" is an expectation for the next package, not a measurement. Nothing here was run in QEMU or on
hardware.

## 1. Sources

- Linux v6.1.100 `drivers/gpu/drm/savage/savage_bci.c`
  (<https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1.100>;
  pinned copy `third_party/linux-savage-drm/savage_bci.c`, line numbers of the pinned copy):
  - `savage_dma_alloc` 381-436 and `savage_dma_flush` 438-520: with command DMA the ioctl copies its verified
    words into DMA pages, tells the engine to fetch them (`BCI_DMA(len)`) and returns; the engine works while the
    caller goes on.
  - `savage_dma_wait` 353-378: the caller waits only for a page the engine still owes ("Faked DMA buffer pages
    don't age": no wait there).
  - `savage_fake_dma_flush` 523-558: without command DMA the same pages are written into the BCI by the CPU,
    each behind `BEGIN_BCI`, i.e. `savage_bci_wait_fifo_shadow` 53-79 (or `_s4` 103-123): a `DRM_UDELAY(1)` loop
    of up to one second in the calling process.
  - `savage_do_init_bci` 801-815 selects the faked buffer when the DDX gave no command DMA map.
- xf86-video-savage 2.3.9 `src/savage_driver.c` 1598-1603
  (<https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/xf86-video-savage-2.3.9/src/savage_driver.c>;
  pinned in `third_party/xf86-video-savage-2.3.9`): "DMA is not supported on SuperSavages"; Mesa 7.11.2
  `savage_xmesa.c` 506-507 the same. So on the trial machine's chip the faked DMA is upstream's path and stays.
- Mesa 7.11.2 `src/mesa/drivers/dri/savage/savageioctl.c` `savageSwapBuffers` 440-474
  (<https://gitlab.freedesktop.org/mesa/mesa/-/tree/mesa-7.11.2/src/mesa/drivers/dri/savage>): the swap waits for
  the previous swap's event only ("don't sync, but limit the lag to one frame"). This is the frame-level
  back-pressure and it is unchanged.
- OpenGL on Windows: `glFlush` "empties all these buffers, causing all issued commands to be executed as quickly
  as they are accepted by the actual rendering engine ... can return at any time. It does not wait until the
  execution of all previously issued OpenGL functions is complete"
  (<https://learn.microsoft.com/en-us/windows/win32/opengl/glflush>); only `glFinish` "does not return until the
  effects of all previously called OpenGL functions are complete"
  (<https://learn.microsoft.com/en-us/windows/win32/opengl/glfinish>). An ICD may therefore return from a flush
  with commands still queued for the engine; a wait is owed only where the application asks for completion.
- Windows 9x DirectDraw HAL: `IDirectDrawSurface7::Blt` `DDBLT_ASYNC` "Performs this bitblt asynchronously
  through the first in, first out (FIFO) hardware in the order received"; `DDBLT_WAIT` "Postpones the
  DDERR_WASSTILLDRAWING return value if the bitbltter is busy"
  (<https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-blt>). The Windows
  95/98 display driver model queues accelerator work in FIFO order and makes waiting the exception. This is the
  Win32 display model; nothing here involves DOS sessions (neither Windows 9x V86 nor NT NTVDM).
- Linux `Documentation/timers/timers-howto` (v6.1,
  <https://www.kernel.org/doc/html/v6.1/timers/timers-howto.html>): waits of 10 us - 20 ms in non-atomic context
  sleep (`usleep_range`), which is why our FIFO wait sleeps a tick (fx-q3disp, fx-savageagp).
- Earlier lanes: `docs/design/savage-async-submission.md` (fx-q3async: ring of fenced batches, tickets, CPU
  barriers), `docs/validation/fx-q3perf3.md`, `fx-q3fps30.md` (the frame budget of upd13f), `fx-q3scanout.md`
  (the swap writes the scanout; PRESENT publishes).

## 2. The frame at 1024x768x16 (trial machine, upd13g, boot 124)

Per-second medians over the 243 seconds (p10 - p90 in brackets):

| record | per second | per frame at the median 33 frames |
| --- | --- | --- |
| frames | 33 (24 - 42) | 30.2 ms (24.1 - 39.0) |
| `[3d] cpu game_us` | 663 ms (575 - 749) | 20.1 ms |
| `[3d] driver control_us` | 466 ms (363 - 542) | 14.1 ms |
| - of it `submit_us` | 383 ms (156 - 479) | 11.6 ms |
| - of it `verify_us` | 58 ms | 1.8 ms |
| `[3d] driver fifo_wait_us` (inside `submit_us`) | 132 ms (12 - 275) | 4.0 ms |
| `[3d] sleep fifo_sleeps` / `sleep_us` | 137 / 168 ms | 5.1 ms |
| `[3d] sleep fence_sleeps` | 0 (0 - 102) | the GPU-bound seconds only |
| `[3d] gpu busy_us` (a lower bound) | 365 ms (164 - 631) | 11.1 ms |
| `[gl] second vertex_bytes` | 7.5 MB (4.6 - 14.6) | about 57,000 BCI words |
| `[3d] cpu desktop_us` | 44 ms | 1.3 ms |

Reading:

- `submit_us` minus the sleeps is the PIO itself: about 215 ms a second for about 1.9 million words, 0.11 us a
  word. That is CPU time on the one processor; no queue can overlap it.
- `submit_us` is close to `busy_us` in most seconds: while it submits, the caller advances at the engine's pace
  once the 32 + 32768 entries are full. The engine is busy 36 % of the median second, so it has room; the caller
  nevertheless sleeps 4-5 ms of every frame waiting for it, because the frame's large operations come first and
  the cheap words queue behind them.
- In the 61 seconds with more than 250 ms of sleeps the frame rate is the highest (39-44): those are short
  frames whose time is the engine's (`fence_sleeps`, the swap's wait for the previous swap). They stay as they
  are.

## 3. Decision and design

The words the FIFO has no room for go into bounded kernel memory and the submission returns; they reach the BCI
later, in the same order, through the same write routine. The kernel memory stands for the command DMA pages the
SuperSavage cannot use: with them upstream's ioctl returns after `savage_dma_flush` and waits only in
`savage_dma_wait`; without them it waits in the caller for every page. Mesa and the Linux savage DRM are not
changed (`third_party/` is byte-identical to the base).

Common layer (every family's driver model):

- `src/kernel/drivers/video/drm/submitq.h` (new): the deferred submission queue. A word ring over the caller's
  storage and up to 64 fence records; an unfenced run joins the open batch at the tail, a fence closes it with the
  ticket and tag issued at acceptance. No reordering, no merging across a fence, refusal without a side effect
  when full. Family neutral, no allocation, no clock.
- `drm.h` `struct drm_driver` `drain` (optional, last member, so every positional driver table stays valid) and
  `drm.c` `drm_drain` / `drm_drains`: "hand the engine what fits now, never wait; > 0 while words still wait".
  A fault quarantines the service as a failed `poll` does.
- `src/kernel/core/render3d_transport.c` `w32_render3d_drain` (the submit worker's step) and
  `src/kernel/core/display.c` `watchdog_main`: between its polls the display worker asks the open client's driver
  once a tick for as long as it answers "words still wait". It takes the service reservation only when it is
  free (a request at work hands its own words over), never waits for the engine and does none of the poll's
  other work. A control of a client whose family has the hook arms it (`direct_control`); a family without the
  hook costs nothing.

Savage (the driver interface only):

- `owner.c` `savage2d_drm_queue` / `savage2d_drm_queue_more`: with the queue active, a FIFO credit read without
  room ends the direct feed (`bci_budget.nowait`, in `fifo_space` and `fifo_space_shadow`, before any wait is
  counted). The rest of the batch, from the very word, and its fence are accepted into the queue and the call
  returns `done = n`. A batch that arrives while words still wait is accepted whole behind them
  (`defer_before`, `defer_accept`). The ticket (`drm_tail`) and the hardware tag are issued at acceptance, so
  `mesa_tail`, Mesa's events, `present_ticket` and `drm_visible` mean what they meant.
- `owner.c` `defer_drain`: the hand-over, through `fifo_send_budget` (the same credit rule, page size and status
  source as before). Without a wait at every later entry of the transport (a submission, `savage2d_drm_poll`
  from the display worker's poll and from every iteration of a ticket wait, `savage3d_mesa_drain` from the
  submit worker). With the old bounded waits where the caller needs the words in the engine:
  - a full queue (the batch does not fit: back-pressure until it does);
  - `savage2d_drm_wait` for a ticket whose fence is still queued (Mesa's event waits, the swap's wait for the
    previous swap, PRESENT's wait);
  - `savage2d_drm_finish` (CPU transfers, texture uploads, the idle release, close, the synchronous
    presentation), which also covers unfenced words no ticket names.
  A fence is written whole (room for both words first); its ring slot, deadline and `gpu` proof start when it
  is written.
- Activation: only for an application client (`savage3d_owner.c` `mesa_defer_begin`) with one frame in flight
  (`present_overlap`, as on the trial machine) and a runtime job that may sleep; 262,144 words (1 MiB) from the
  service's ledger. Without storage, with `present_overlap` off, during qualification and probes, and for the
  desktop's own animation client the path is the old one, unchanged.

What is kept:

| requirement | how |
| --- | --- |
| upstream's word order | one FIFO; the host test compares the whole BCI stream with the old path's, word for word, fences and tags included |
| the verifier | untouched; it runs before the words are handed over, as before |
| guard pages | untouched (`present_guards` at the proven moment of the previous presentation) |
| hang containment | a ring slot's deadline starts when its fence is written; a FIFO that accepts no word for `RENDER3D_WAIT_US` (500 ms) across the hand-overs is `fifo_timeout` -> `render3d_hang`, the bound of the old wait; a hang or an engine restart drops the queue and its tickets never complete (as the ring's after a reset) |
| fences and tickets | `drm_tail` counts issued tickets; a ticket is unwritten while its fence is one of the queue's (`drm_unwritten`); `drm_done` only moves on an observed tag |
| fx-q3scanout ordering | the swap batch is still `drm_visible` and the presentation ticket from the moment it is accepted; the lease's pointer and the desktop's CPU presents wait for `drm_visible <= drm_done` as before; PUBLISH waits for the previous swap's ticket, which hands the queue over up to it |
| bounded memory, back-pressure | 1 MiB and 64 fences per client; a full queue waits as the old submission did; one frame in flight bounds the lag as upstream |

Decisions:

- **No device-priority feeder thread.** The display worker runs at normal priority, below a foreground game, so
  between two controls of a game that never blocks the engine is fed by the game's own controls (about eleven a
  frame) and by its waits. A `P_DEVICE` thread that preempts the game every tick would feed the engine through a
  long compute phase, but it would spend up to half of each tick in PIO at device priority, inside the device
  CPU budget the audio and network workers share. That needs a hardware measurement first: the new `dry` counter
  of `[3d] defer` says how often words waited while the engine had nothing to do.
- **The dry check is one MM48C60 read** (the register X's `WaitQueue4` reads) at a hand-over, at most once a
  tick, only while words wait. With the shadow status page on, `[3d] feed mmio_reads` is therefore no longer 0
  during play (up to about 1000 a second).
- **Not done: the desktop's turns under the lease.** `[desktop] lease-wakes` over the session: 2406 of 3561
  turns were woken by neither input, a client nor a timer: `links` 975 (4.0 a second: the links watch probes a
  missing root every 250 ms), `mixer` 961 (3.9 a second), `completion` 450. At about 3.2 ms a turn that is about
  25-30 ms a second, 0.8-0.9 ms a frame. The code is `apps/desktop/desktop.c`, which the fx-hlblack3 lane is
  changing; it was left for a lane of its own. The kernel profile addresses (`[3d] prof64`) could not be named:
  no kernel map of the upd13g build is in the worktree.

## 4. Expected effect at 1024x768x16

- Per frame: the FIFO wait (4.0 ms median, 0.4 - 6.8 across the seconds) leaves the game thread; the queue's
  copy costs an estimated 0.3-0.7 ms of it (at most the frame's 57,000 words copied once). **About 3.5 ms a
  frame** in the median second.
- Applied second by second to the log (frame time minus that second's FIFO wait plus 0.5 ms a frame of copy,
  never above what the engine's own busy time allows): **median about 37-38 frames a second (32.8 now), p10 about
  28 (25.7), seconds at 30 or more about 73 % (62 %)**. The seconds limited by the engine (fence sleeps) and the
  seconds limited by the game's own CPU do not change.
- The timed model (section 5) with the median second's shape: 31.7 ms -> 26.3 ms a frame (31.5 -> 38.0).
- The remaining distance to a stable 30: the p10 seconds are the game's and the PIO's CPU (`game_us` 750 ms),
  not waits.

## 5. Host tests

- `tests/host/drm_submitq_test.c` (new, in `test_mesa_savage.py`): the queue alone.
- `tests/host/savage_submit_defer_test.c` (new, in `test_mesa_savage.py`): the production owner on a timed
  bus/GPU model (32 + 32768 entries, the shadow status page, 0.11 us a word, a frame of 60,480 words whose
  engine time is mostly in its first operations, a 1 ms sleep hook). Without the queue's storage it runs the
  code path of before:
  - `overlap`: the old path sleeps 5 times a frame inside its submissions (`submit_sleeps=40` over 8 frames,
    `fifo_wait_us=5000`); with the queue 0 sleeps and 0 FIFO wait, the same 484,018 BCI words in the same order,
    frame 31,655 -> 26,270 us. **Fails on the old code** (no `savage2d_drm_defer_attach`; and with the storage
    left out the sleep assertions fail).
  - `backpressure`: a GPU-bound load with a 4096-word queue waits as before (24 back-pressure waits, 280
    sleeps), never above 32 + 32768 entries, same stream; with the full queue the waits are the swap's.
  - `tickets`: a wait for a queued fence writes and completes it and nothing behind it early; polls alone hand
    the rest over without one wait; fences in ticket order with consecutive tags.
  - `switches`: `present_overlap` off or no sleep hook keeps the waiting submission.
  - `hang`: an engine that stops consuming is quarantined after 500 ms of hand-overs, the queue dropped.
- `tests/host/drm_framework_test.c`: `drm_drain` / `drm_drains` for a family without the hook (nothing called,
  nothing changed), with it, under the lifetime exclusion, on a fault.
- `tests/host/render3d_worker_test.c` `drain_tests`: the submit worker asks once a tick only while words wait,
  never while a request holds the service, never waits, leaves another generation to the poll.

Results of the suites are in `build/codex/q3submit-report.md`.

## 6. To check on the trial machine

In a Quake III session at 1024x768x16 (the same demo or map as boot 124):

- `[3d] mesa defer state=open capacity_words=262144 fences=64 overlap=1 desktop=0` after the client opens.
- `[3d] defer pid=... words=... returns=... drains=... drained_words=... backpressure=... dry=... checks=... queued=... high=...`
  every second: `words` and `returns` above 0 in the seconds that used to sleep; `high` well under 262144;
  `backpressure` small in CPU-bound seconds; `dry` against `checks` (a `dry` share above a few percent means
  the engine ran out of work while words waited: the case for a feeder that preempts the game).
- `[3d] sleep fifo_sleeps` and `[3d] driver fifo_wait_us`: from 137 and 132 ms a second (medians) to near 0 in
  the CPU-bound seconds; `submit_us` down by the same; `fence_sleeps` may rise in GPU-bound seconds.
- `[3d] second frames`: median 37-38 expected (32.8), seconds at 30 or more about 73 % (62 %).
- `[3d] submit-worker drain_ticks=... busy=...`: the worker's ticks.
- `[3d] gpu busy_us` rises with the frame rate; `bound=` moves towards `mixed`/`gpu`.
- No `[accel] savage 3d-hang reason=fifo_timeout`, no `event-late`, `[3d] mesa close ... error=0`, and
  `[3d] mesa defer state=close ... dropped_words=0`.
- Visible: frames in order, no tearing other than before, pointer in the menus, Alt-Tab and quit as before
  (the queue is handed over by the close's idle proof).
