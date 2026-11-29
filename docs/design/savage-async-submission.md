# Savage asynchronous PIO submission

Directive: [fx-q3async](../directives/fx-q3async.md). Contract prepared after
`date -Is`: 2026-11-16T00:33:43+01:00. Private driver interfaces only.

## Source comparison and decision

[Linux v6.1 Savage BCI](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c)
allocates nonzero 16-bit event tags and extends them with a software wrap.
Its fake-DMA flush feeds PIO without waiting for rendering. The
[state verifier](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_state.c)
flushes accepted commands and ages discarded buffers with an ordered event;
submission and completion are distinct. Online indexed upstream source was
researched; direct pinned URL fetches failed in the browsing proxy. The
repository's pinned original sources were inspected at the matching functions.

[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/),
`savageioctl.c:savageSwapBuffers/savageDDFinish`, waits for the previous swap
event to limit lag; only Finish explicitly waits for the current work.
`savagetex.c:savageTimestampTextures` ages textures before reuse. Keep these
semantics and the transactional verifier. The present Ciuki port instead
completes every stream, restores shared state, and marks every logical event
complete on return; all three assumptions must change together.

SuperSavage retains PIO/fake DMA. Command and vertex DMA remain disabled as
required by X.Org's chip-specific initialization and Mesa's SuperSavage path
(see [the existing source comparison](../validation/fx-q3perf.md)).
The supplied Windows 98 Resource Kit `wrkc26_5.htm:10-28` and
`wrkc28_8.htm:73-84` support preserving contained acceleration failure and
the generic drawing fallback; they do not specify Savage fence semantics.

## Ownership and submission

1. One Mesa client exclusively reserves the private heap. The first batch
   enters the existing framebuffer drawing domain, saves shared registers,
   enables the 3D clock, and retains that claim until completion and verified
   restoration. Saved state lives in the device, never on a returned stack.
2. Between calls, release the presenter mutex/preemption hold while keeping
   `drawing` and `accel_inflight`. A private resume reacquires presenter without
   new admission or a synchronous 2D sync. Other drawing, cursor, cache,
   qualification and mode operations cannot borrow the retained engine.
   Cleanup may resume after admission/lease revocation; it grants no new work.
   Resume checks the retained accelerator identity, framebuffer generation,
   `drawing` and `accel_inflight`; it cannot turn a stale pin into ownership.
3. Fully validate the entire staged stream before any write. Feed whole
   commands with the existing bounded FIFO credit algorithm, closing each
   bounded feed window with WAIT_2D|WAIT_3D and a driver-owned event tag.
   Return after posting; do not poll for completion on the normal submit path.
   The copied command/vertex arena may be reused after PIO posting, because
   the GPU references only retained private VRAM, never those CPU buffers.

## Events, back-pressure and CPU access

4. A fixed 64-entry completion ring stores physical tags, monotonically
   increasing 64-bit tickets and absolute completion deadlines. Tags skip
   zero and wrap 65535 to 1. Outstanding distance is below half the tag range.
   Observing a recorded tag completes its prefix. A repeated last completed
   tag is pending, not failure; zero/reset, all-ones or an unrecorded tag is
   never evidence of completion. The initial baseline tag may be zero.
5. Ring full waits for the oldest ticket only, with the existing 500 ms
   completion bound, poll limit and presenter-yield hook. FIFO-full waits
   retain their existing bounded pacing. Neither wait restarts a pending
   ticket's deadline. A periodic display-worker maintenance hook observes
   completion and retires an idle batch even without another client call.
6. DRM event emission allocates the original upstream 32-bit logical event
   and records its current physical tail ticket; it does not write an
   unrelated upstream tag into the physical ring. WAIT validates the issued
   logical event and waits for its ticket. A bounded logical-event ledger
   retires its oldest entry under pressure. Reject 32-bit exhaustion rather
   than aliasing a previous event. Synchronous host adapters remain supported
   explicitly when no asynchronous callbacks are supplied.
   Zero and counts with a zero low halfword were never issued and reject.
   A completed-prefix watermark preserves valid old events after ledger eviction.
7. Any CPU read/write of texture or attachment VRAM, guard sampling or heap
   initialization first drains pending work and restores shared state. This
   conservatively synchronizes the entire client heap (no unsafe inferred
   per-texture read set). Invalid requests reject before waiting or touching
   memory. Presentation drains before existing guard reads and GPU scanout;
   it adds no CPU attachment copy. Ordinary command submissions remain async.

## Retirement and failures

8. Lease revocation and process death stop admission through the existing
   authenticated framework. Close/reap resumes a retained claim without
   requiring a live lease, drains pending work, verifies restoration and full
   guards, then frees the client and releases its heap reservation. Mode
   teardown cannot overtake the retained drawing claim. No application pointer
   or application task owns the hardware claim after submit returns.
   OPEN's heap clearing and initial guards stay synchronous: any failed OPEN
   must have no asynchronous writer before the framework frees its partial
   client and unreserves the heap. Asynchronous admission begins only after
   initialization succeeds.
9. Timeout, dead/unexpected event, FIFO failure or failed restoration uses
   existing bounded hang/reset/quarantine paths. Never mark failed work
   complete, release its heap or create a panic path. A refused close retains
   the client and reservation; if a writer/restoration is unproven, retain
   exclusion as well. Existing proven offscreen/reset containment still
   controls whether the CPU desktop can safely resume.

## Read-only self-review

The directive's Codex self-review was completed before implementation. Its
findings were incorporated: synchronous initialization avoids a new failed-OPEN
writer; retained resume verifies pin identity; cleanup precedes the old idle and
guard retirement checks; live-client maintenance runs in the existing worker
before native refresh; the logical/physical namespaces remain separate; each new
batch reconciles tags changed by 2D/restore; reset never completes pending
tickets. Restoration has a private fixed mask/bitmap give-back operation so
revoked drawing qualification cannot prevent cleanup.

Residual risks requiring lead review are the new retained exclusion lifetime,
the conservative whole-heap CPU barriers, and performance sensitivity to
periodic retirement between submissions. Hardware completion timing and bus
costs remain unverified by host fixtures. Failed close retains client, heap and
unproven exclusion; recovery does not fabricate completed tickets.

## Required host evidence

Production FIFO/owner tests cover deferred completion, retained exclusion,
in-order and skipped-prefix completion, physical and logical wrap, invalid
tails, full rings, partial-event waits, CPU-access barriers, revocation and
process death mid-batch, periodic retirement, timeout/reset, failed restoration
and retained quarantine. Existing Mesa/WGL, owner/transport/scanout and canonical
i686 compilation/symbol checks run sequentially at nice 19. The real resident
Q3 replay records words/jobs before and after; an explicit PIII submission
model compares synchronous serialization with retained asynchronous posting.
The additional synthetic frame timeline includes assumed 10 ms game/TNL CPU,
5 us restore latency and 5/250/5000 us GPU work per observed submission,
with uniform payload within each frame. Additional silicon FIFO stalls are
unmodeled. Neither model is measured T23 frame time or a Linux parity claim.

## Command overflow buffer (fx-savagecob, 2026-11-17)

fx-q3async qualified this transport on an engine started with the upstream
DisableCOB option. It assumed three things that change with the COB:

- the shared 3D owner refused any engine with a COB (`s->cob_offset`);
- each status read credited at most the 32 on-chip entries;
- PIO bursts were capped at 32 words.

The upstream path on SuperSavage is the COB with PIO ("fake DMA"):
xf86-video-savage 2.3.9 leaves DisableCOB off ("3D requires the COB"),
disables command and vertex DMA on SuperSavage (`savage_driver.c` 1598-1603),
and Linux v6.1 `savage_bci.c` feeds the BCI from `savage_fake_dma_flush` with
`savage_bci_wait_fifo_s4` admitting n words while
`used <= cob_size + 32 - n`. The transport now does exactly that: the credit
is `32 + 32768` entries when the engine has a COB (none on Savage2000, whose
count is in COB-only qwords), and bursts are one Linux DMA page (1024 dwords)
from the BCI window start.

Why every guarantee above still holds:

- Ordering and completion. The COB extends the same FIFO. WAIT_2D|WAIT_3D then
  the event tag still proves the ordered prefix; tickets are unchanged.
- CPU barriers. The idle proof (`00e1ffff/00e00000` on MM48C60) requires a
  zero used count, which includes COB entries.
- No bus retry. No word is written beyond the capacity a status read proved
  free, as before.
- Containment. Hang, reset (upstream SavageGEReset) and quarantine paths are
  unchanged. The COB range is an exclusive registry claim, released with the
  engine (stop) or quarantined if its release fails.
- Deadlines. The deepest backlog is one COB (about 1.4 Quake III frames, tens
  of ms of GPU work), far inside the 500 ms ticket bound.
- Qualification. The 3D layout key includes the COB offset, so the boot
  qualification runs again on the COB layout.

## Presentation with one frame in flight (fx-agpport Part B, 2026-11-17)

This section amends items 5 and 7 above; their other rules stand.

- Presentation no longer drains. As Mesa 7.11.2 `savageSwapBuffers`
  (savageioctl.c 440-474) waits only for the previous swap's event, the
  lease presentation waits only for the previous presentation copy's ticket,
  samples the plane guards at that proven point, and queues the
  front-to-scanout copy (write mask, optional border fill, EXA copy) into the
  same ordered Mesa ring. CPU reads and writes of VRAM, heap initialization,
  close and lease loss still drain first (item 7).
- Deadlines (item 5): a batch's completion bound is 500 ms from its own
  queueing, no longer the oldest pending batch's. When a poll observes a
  retired ticket, the new oldest batch gets the full bound from that
  observation; a poll without progress moves no deadline. Linux v6.1.100
  savage_bci.c bounds each event wait from its own start.
- A ring holding an unproven presentation copy targets the scanout:
  `savage2d.drm_visible` widens a hang's range so the offscreen-only proof
  is never claimed for it.

Details, model figures and evidence: `docs/validation/fx-agpport.md`.

## Native render3d jobs and the one-copy presentation (fx-glperf2, 2026-11-20)

Directive: [fx-glperf2](../directives/fx-glperf2.md). Amendment written
2026-11-20T16:32+01:00, before the code. It extends the retained ring of
items 1-9 above (and its fx-savagecob and fx-agpport Part B amendments) to
the native render3d client (TinyGL/opengl32 over `W32_RENDER3D`). It
replaces, for runtime native jobs with the switch on, the rule that "every
SetRegister packet is fenced to idle"
([architecture §9](savage-3d-architecture.md)): that rule stays for
qualification, diagnostics and the switch-off path.

### Upstream behaviour (primary sources)

- Linux v6.1.100 `drivers/gpu/drm/savage/savage_state.c`
  (`third_party/linux-savage-drm`, hashes in `UPSTREAM.json`):
  `savage_bci_cmdbuf` (997-1185) copies one command buffer, dispatches every
  command (state, clears, draws, `SAVAGE_CMD_SWAP`) into the same BCI stream
  and ends with `DMA_FLUSH()` (1182); it never waits for engine idle.
  Upstream `savage_dispatch_swap` (877-930, the `#else` branch) is one
  `BCI_CMD_RECT | SRC_PBD_COLOR_NEW | DEST_GBD`, ROP CCh, per clip box:
  back buffer to the **global bitmap descriptor, the screen**. There is no
  second presentation copy.
- `savage_bci.c`: the only CPU waits are FIFO space
  (`savage_bci_wait_fifo_s4`, 102-121, `used <= cob_size + 32 - n`) and
  event tags (`savage_bci_wait_event_reg`, 157-177, from the event-wait
  ioctl or DMA page ageing). SuperSavage takes `savage_fake_dma_flush`
  (523, 815): PIO, as CiukiOS.
- Mesa 7.11.2 `src/mesa/drivers/dri/savage/savageioctl.c`
  `savageSwapBuffers` (434-468): flush the batch, wait for the previous
  swap's event only (454-455), queue `SAVAGE_CMD_SWAP`, emit a new event
  without waiting ("don't sync, but limit the lag to one frame", 466-467).
  The front renderbuffer is the screen: `savage_xmesa.c` 608-613 maps it at
  `screen->frontOffset` through the aperture, so `glReadBuffer(GL_FRONT)`
  reads the scanout. (The older `savage_BCI_swap`, 232-268, flips the
  primary stream start for full screen; it is not the DRM path.)
- OpenGL 1.1 §4.1.1 (pixel ownership): front-buffer pixels not owned by the
  context are undefined. Reading the presented frame back from the screen is
  therefore conformant, as in DRI1.

### Decision 1: one copy per frame (presentation copy deferred)

Option chosen: the colour buffer is presented directly; the linear front
copy is materialised only when the CPU needs it. No wire or ABI change: the
provider's `COPY` job (colour to the owned linear front) and `PRESENT` are
unchanged; the capability is internal (`render3d_backend.present_copy`, set
by the Savage backend only; every other family keeps the executed copy).

1. A job whose flags are exactly `R3D_COPY` (no draw, no clear), from a
   resident hardware colour target to a resident linear front of the same
   context, is completed without device access when the backend offers
   `present_copy`. The front records `front=DEFERRED` with its
   `copied_from` receipt.
2. `render3d_scanout` already copies `copied_from` (the colour target) to the
   framebuffer; after a successful scanout a deferred front becomes
   `front=SCANOUT`: its pixels are the screen's (Linux/Mesa front buffer).
3. The copy is materialised, inside the job's engine claim, before anything
   can destroy its source: a job that writes the source (draw or colour
   clear, hardware or scalar), an upload to it, or its destruction. It is
   also materialised when the front itself is read (CPU presentation path,
   `READ`, a scalar job referencing it).
4. Reading a `front=SCANOUT` front first copies the leased rectangle of the
   scanout back into it (one EXA copy, framebuffer to linear front, the same
   words as the scanout in the other direction), then downloads it. When the
   scanout no longer belongs to the qualified generation, nothing is copied
   and the front's content is undefined (pixel ownership), never an error.
5. Per-frame guard sampling moves with the copy: the scanout samples the
   guard pages of every resident attachment of the presenting service
   (16 words per page, both pages) instead of the `COPY` job sampling the
   job's references. Complete pages are still read by every download.

Page flipping (option a) is not taken: it needs CRTC start programming in
the lease presenter, a second scanout-sized buffer per mode and a hardware
trial of the SuperSavage primary-stream registers; the blit is the upstream
DRM path and needs no new register.

### Decision 2: native jobs on the retained ring (batched submission)

With `display3d.cfg present_overlap=1` (the fx-agpport switch; default off)
and the owner's park/resume hooks, runtime native jobs follow items 1-9
above exactly like the Mesa client:

6. Eligibility: a runtime job (no qualification, gate, diagnostic sweep or
   trace), no DRM client on the service, every referenced attachment and
   texture already resident. A job that needs a CPU upload first drains the
   ring (item 7) and runs the synchronous path unchanged.
7. The job's words (write mask, clears, the 17 state registers, the
   triangle list, an executed copy) are recorded through the same encoders
   and queued as one batch with `savage2d_drm_queue`: FIFO-credit feeding,
   WAIT_2D|WAIT_3D and an event tag per bounded window, no idle wait.
   The first batch saves the shared state into the retained claim, powers
   the 3D clock (idle proven by the drained engine) and publishes the whole
   private heap as the hang range. The render3d job completes when its batch
   is posted (item 3); `backend.idle` accepts a healthy retained claim.
8. Presentation (`scanout`) waits only for the previous presentation's
   ticket (Mesa `lastSwap`), samples the guards at that proven point (5),
   then queues the mask, border fill and copy with the scanout marked
   visible for hang classification (`drm_visible`). One frame in flight.
9. Every CPU access drains first and gives the shared state back
   (`savage2d_drm_finish` + verified restoration): uploads, downloads, the
   materialising copy and the scanout read-back of Decision 1, resource
   heap release (last context), detach. The display worker's maintenance
   hook (`render3d_backend.maintain`, every `render3d_step`) retires tickets
   and releases an idle claim after `SAVAGE3D_MESA_HOLD_US`, as for Mesa.
10. Containment is unchanged (driver rule 1: trust the hardware, contain real
   faults): a FIFO timeout, an event not seen within 500 ms of its batch, a
   dead or unexpected tag, a guard mismatch or a failed restoration take the
   existing hang/reset/quarantine paths; failed work is never marked
   complete; a refused release keeps exclusion. A guard overrun is detected
   at most one frame after it happened (the Mesa client's existing bound).

fx-gq3 amendment (2026-11-20, T23 `dc333585`, `docs/validation/fx-gq3.md`):
a runtime job (any job with the `stream_sleep` hook: the Mesa ring, the
native ring, a render3d stream) names a ring event once it is half its
500 ms bound late (`[accel] savage event-late`), and names a hung engine
(`[accel] savage 3d-hang ... reset=next`) before the CR66 reset touches the
chip. Each line is logged with the presenter and its preemption hold
released and the claim kept (`fbdev_render3d_notice`); the hang line is
followed by a 100 ms sleep so netlog sends it before the reset. A reset
that never returns now leaves its cause in the trial log. Containment
itself is unchanged.

fx-savageagp amendment (2026-11-21, `docs/validation/fx-savageagp.md`):
- **FIFO credit.** A runtime job's FIFO credit is Linux v6.1
  `savage_bci_wait_fifo_s4`: return as soon as the words fit. The fx-q3disp
  low-water mark is removed.
- **Sleeping.** A runtime job sleeps a scheduler tick (FIFO credit, ring
  event, final idle) only while the entries the status word shows queued
  cover two ticks at the fastest drain rate measured. Otherwise it polls
  every 5 us with the presenter-yield slices, as Linux does.
- **Audit.** Every status read of a runtime wait is classified from the
  hardware status word (engine busy / queued with idle engines / idle and
  empty). Every sleep is audited by the read after it (`[3d] feed`).
- **Hang record.** A hang is preceded by `[accel] savage feed-stop`
  (status word frozen or not, AGP heap bound or not).
- **Records.** They name the transport `fake-dma`
  (`savage_fake_dma_flush`); command and vertex DMA stay off on
  SuperSavage, as every upstream has them.
- **Unchanged.** Bounds, read caps and containment are unchanged.

With the switch off, runtime native jobs keep the synchronous per-packet
path; Decision 1 applies in both modes.

### Windowed swaps (fx-glwindow integration, 2026-11-20)

The render3d windowed swap (`render3d_scanout_window`,
`docs/design/gl-window-regions.md`) takes the same route as the lease
scanout: on the retained ring (item 8) its per-box copies (Linux v6.1
`savage_dispatch_swap`, one ROP CCh rectangle per clip box, no border fill)
are one batch queued behind the frame, after the previous presentation's
ticket and the guard sample of item 5; it then waits for its own ticket,
because the desktop may draw where a withdrawn box was as soon as the swap
returns (the Mesa windowed swap does the same). With the switch off the
ring is drained and the boxes are copied synchronously, followed by the
same guard sample. The source is the colour target, as for the lease
scanout, so a deferred front (item 1) stays `DEFERRED` after a windowed
swap: the screen holds only its visible boxes, which the read-back of item
4 cannot restore. `READ` or the next redraw of the source materialises it
(item 3), so a windowed render3d frame still costs the deferred copy plus
its box copies, the two copies fx-glwindow had before this integration.

## fx-gpuhist round 26: conversion inside the family's copy

A 16-bit R5G6B5 frame on an X1R5G5B5 desktop is not copied by the ring (the `0x4bcc0900` ROP copy cannot convert).
`savage3d.c mesa_present_cpu` (PRESENT, PRESENT_PLANE, PRESENT_WINDOW; the owner's sink is `drm_convert_copy`) proves the
lease and the boxes, drains the ring with `savage3d_mesa_sync` (the previous presentation's queued copy included: one
barrier, as the synchronous path), samples the plane guards at that moment, then reads the plane in pieces of at most 1024
pixels with `savage3d_mesa_transfer` (the CPU view through the tiled aperture) and writes the screen converted, with the
lease presentation's black border cleared by the CPU. Nothing is queued, so `R3D_WINDOW_ASYNC` returns 0. Cost: one
uncached 16-bit aperture read per source pixel. The engine path still refuses a 5:5:5 screen (`scanout_valid`). Record:
`docs/validation/fx-gpuhist-r26-A2-convert.md`.
