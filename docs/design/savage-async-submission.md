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
