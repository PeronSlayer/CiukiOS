# fx-t30 item 2 (3d): Quake III without hardware 3D on img30

- **Written:** 2026-11-07, worktree `wt/fx-t30-3d` (based on `wt/beta-img30`,
  which carries fx-t29 item 1: fenced whole-command stream windows, the
  X.Org `SavageGEReset` test, the re-run minimum after a contained hang).
- **Evidence:** hardware image `18cc885e…`,
  `legacy/local/physical/18cc885e/LOGS/BOOT.LOG` (read in place, never
  copied): the boot probe at lines 330–490, the re-validation before Quake
  III at 18853–18919. Comparison: img29 `de346273`, img26 `22238e8a`
  (BOOT1.LOG), img25 `0855c176`.
- **Scope:** directive `docs/directives/fx-t30.md`, item 2. The DOS
  full-screen VGA path (item 1) is not touched.

## Why fx-27-3d, fx-t26 item 1 and fx-t29 did not get 3D working

Every earlier fix repaired the one failure its trial showed, and every
trial then got one step further into the qualification chain and met the
next bound that had never run on this hardware:

| Image | How far the gate chain got | What stopped it | Fix of that trial |
| --- | --- | --- | --- |
| img25 | minimum qualified (line 323); the full-size gates never ran | `fullsize result=refused error=-110 … samples=0` at 640x480, 1024x768 and 800x600 (lines 335–350): the scalar reference's CPU time was charged to the hardware budget | fx-27-3d: CPU credit, phase allowances |
| img26 | first full-size clear at 640x480 | `error=-5 phase=3 … status=07400000` (BOOT1.LOG 333–335): the 20 ms clear wait had a 256-poll cap that expired after 1.3 ms; the plain `fault()` took 2D down for the boot | fx-t26 item 1: paced polls, the CR66 reset and containment |
| img29 | 640x480 index 4, the 256-triangle list | the single 20 ms stream budget, checked between FIFO chunks, cut a triangle in half, no fence, reset "failed" at 07c00000 (lines 344–350) | fx-t29: whole-command fenced windows, `ge_idle` |
| img30 | 640x480 index 4 streamed completely (2 windows, line 372); refused for colour; 1024x768 index 3 hung; the re-validation before Quake III timed out | (a) a gate fixture sampling on an edge; (b) and (d) two more flat bounds, the 20 ms fence wait and the absolute 50 ms re-validation deadline | this directive |

The common defect class, visible only now that the chain runs end to end
on the SuperSavage: **bounds taken from the 2D driver (the 20 ms fill
deadline) or from the wall clock (the 50 ms cached check) applied to 3D
work whose cost scales with the mode, the scene and the scheduler, and a
gate scene that depends on an undocumented sub-pixel convention.** None of
the three earlier fixes was wrong; each was necessary and each uncovered
the next bound. The lead's rule "never call it fixed until a T23 log shows
it" holds: this change is host-tested only and lists the exact records to
look for (section "Evidence for the next trial").

## (a) The 640x480 index 4 colour refusal: an edge tie, not a state error

Lines 343–345:

```
fullsize result=refused error=-84 width=640 height=480 samples=59535
  reference=cd07bec5 hardware=283abec5 channel_error=11 depth_error=0 phase=9
precision result=refused error=-84 … expected=bf1e2935 actual=ff23372a
```

- `phase=9` is the comparison step (`d->failed_phase=9` before
  `fullsize_compare`); unlike img29, the list had been drawn and read back
  (`cost_io=fullsize index=4 … engine_us=29721 read_us=106006`, line 429).
- `samples=59535` = 59520 (indexes 1–3: 3 x 640 x 31 sampled rows) + 15:
  the sixteenth sample of index 4 failed. Sampled row 0 is compared first,
  column by column, so the failing pixel is **(15, 0)**. `reference` and
  `hardware` are the hashes of indexes 1–3 (unchanged from img29).
- `expected=bf1e2935` is the reference word, `actual=ff23372a` the
  hardware word. Channels: alpha bf vs ff (+64), red 1e vs 23 (+5), green
  29 vs 37 (+14), blue 35 vs 2a (−11). `channel_error=11` is the blue
  delta, the first channel compared (`shift=0`) before the refusal.
- Alpha 0xbf = 191 = 0.75 x 255 is exactly the result of index 3 (scene
  phase 2) at that pixel: vertex alpha 0x80 blended SRC_ALPHA/INV_SRC_ALPHA
  over the alpha-ff result of phase 1 gives 0.5 x 0.5 + 1.0 x 0.5 = 0.75.
  The reference left (15, 0) **untouched** by index 4. Alpha 0xff is the
  index 4 triangle colour `0xffc0e0a0` modulated by two alpha-ff textures:
  the hardware **drew** (15, 0). The colour deltas follow from that (phase
  2's blended texel against phase 3's modulated texel); they are not a
  blend, texture-environment, dither, filter or LOD deviation. Indexes 1–3,
  which exercise blend, bilinear/mip/trilinear and repeat, passed within
  the tolerance of 3 (`channel_error=3` in img29 and here).
- Scene phase 3 (`fullsize_scene`): 256 triangles, each
  `(x0, y0), (x0+16, y0), (x0, y0+16)` with integer `x0, y0`. The
  hypotenuse is `x+y = x0+y0+16`. Pixel (15, 0) of triangle 0 has its
  centre at (15.5, 0.5): 15.5 + 0.5 = 16, **exactly on the edge**. Every
  triangle has one such pixel per row (4096 ties per mode).
- The scalar reference (`render3d_scalar.c`, "top-left coverage") samples
  pixel centres and excludes a tie on a right edge; the hypotenuse is a
  right edge, so the reference does not draw (15, 0).
- The hardware's sample point: CiukiOS gives the chip every vertex with
  Mesa 7.7's savage window-coordinate offsets, `SUBPIXEL_X -0.5` and
  `SUBPIXEL_Y -0.375` (`savagecontext.h` 318–319, applied in
  `savageCalcViewport`, `savagestate.c` 696–698; `savage3d.c`
  `savage3d_hw_triangle_packet`: `x-32768, y-24576`). Those constants
  mean the chip's native sample point for pixel (i, j), seen in GL window
  coordinates, is (i+0.5, j+0.375): an eighth of a pixel **above** the
  centre. For (15, 0) that is 15.5 + 0.375 = 15.875 < 16: inside. Mesa's
  Y offset is an empirical tie-breaker for a chip whose fill convention is
  not documented (RE046-B describes no rasterisation rule; the vendor ICD
  is not used). Whether the chip samples at (i+0.5, j+0.375) or samples at
  the centre and includes ties on this edge, the observation is the same
  and neither convention is "wrong": the gate scene was ill-conditioned.

**Decision 1 (fixture).** A qualification scene must not place a sampled
pixel centre within the sub-pixel uncertainty of an edge. The hypotenuse
corners of the 256 triangles now lie half a pixel further out
(`(x0+16.5, y0)` and `(x0, y0+16.5)`, Q16 `+32768`): the nearest sampled
centres are 0.5 px inside (`x+y = 16`) and 0.5 px outside (`x+y = 17`) in
the centre convention and 0.625/0.375 px in the Mesa convention, far above
any 1/16-px fixed-point quantisation. The grid pitch is `(w-17)/15` so the
last column's corners stay inside the validated `[0,w] x [0,h]` extent.
The top and left edges stay on integer coordinates (0.5 px from every
centre in both conventions). The full-screen quads of phases 0–2, the
precision phases and the attachment patch (63x59) have no pixel centre on
their diagonals at 640x480, 800x600 or 1024x768 (3x+4y+3.5 is never an
integer; the 63x59 diagonal's single tie at (31, 29) is on a planar quad
with continuous texture, so both triangles give the same pixel).

The reference model is not changed: emulating one chip's empirical
sub-pixel bias in the oracle would make it chip-specific, and the
precision phases that follow (23 phases, sub-texel LOD/filter checks)
keep their own tolerances.

**Diagnostic.** `[3d] fullsize result=… x=%u y=%u` and
`[3d] precision result=… x=%u y=%u` now name the refused sample, so the
next refusal is located without the sample arithmetic above.

## (b) The 1024x768 index 3 hang: a working engine killed at 20 ms

Lines 357–360 and 371:

```
probe phase=fullsize index=3 state=end elapsed_us=754073 … error=-5
fullsize result=refused error=-5 width=1024 height=768 … phase=4
engine_hang gate=fullsize width=1024 height=768 phase=4 status=07800000
  reset=ok reset_error=0 minimum=kept scope=boot marker=clear
cost_io=fullsize index=3 width=1024 height=768 engine_us=45858
```

- Index 3 is scene phase 2: two full-screen triangles, blend
  SRC_ALPHA/INV_SRC_ALPHA, stage 0 bilinear-mip and stage 1 trilinear,
  16x repeat, both textures. At 640x480 the same scene passed with
  `engine_us=9562` (line 409). 1024x768 has 2.56x the pixels and, with
  16 repeats of a 64-texel texture over 1024 pixels, samples level 0 (no
  minification) where 640x480 sampled a minified level: about 25 ms of
  drawing was to be expected.
- `savage2d_render3d_stream` fed the 56 words, wrote the fence and waited
  in `wait_idle_budget` with the stream's `untimed` budget. That wait, and
  `fifo_space`, were bounded by `WAIT_US` = 20 ms, the 2D fill deadline
  of f1-55. After 20 ms the last status was `07800000`: bit 23 set (2D
  graphics engine idle, X.Org's `0x00800000`), bits 22 and 21 clear. In
  img26 a 2D clear in flight read `07400000` (bits 23 and 21 clear, 22
  set) and in img29 a half-fed triangle left `07c00000` (only bit 21
  clear). Bit 22 therefore clears only while the 3D unit draws; the vendor
  display driver tests bits 21, 22 and 23 separately (fx-t29). `07800000`
  is a SuperSavage drawing 3D, exactly what had been asked of it.
- The wait returned `idle_timeout` (the last read was not idle), the CR66
  pulse stopped the engine (`reset=ok`: strict idle after it), the gate
  was refused, the optional gates stopped for the boot and the minimum was
  kept (`result=requalify reason=engine_hang_reset`).
  `engine_us=45858` = 20 ms wait + 2 x 10 ms pulse + the post-reset idle
  check.
- The `[3d] stream` record (line 372) describes the 640x480 two-window
  list, not this hang: `stream_note` kept the first multi-window record
  of the attempt and a later failure could not replace it. The hang's own
  stream evidence was lost.

**Decision 2 (3D wait bound).** A 3D stream wait (`fifo_space` inside a
command and the closing `WAIT+EVENT` fence) is bounded by
`RENDER3D_WAIT_US` = 500 ms (`RENDER3D_POLLS` reads at 5 µs pacing), not
by the 2D 20 ms. Upstream bounds every 3D wait by seconds: Linux v6.1
`savage_bci.c` 40–41, `SAVAGE_DEFAULT_USEC_TIMEOUT` 1000000 for every
FIFO wait (`savage_bci_wait_fifo_s4`, 103) and `SAVAGE_EVENT_USEC_TIMEOUT`
5000000 for the event wait (`savage_bci_wait_event_reg`, 157); X.Org
`WaitIdleEmpty4` loops `MAXLOOP` = 0xffffff reads (`savage_regs.h` 210,
`savage_driver.c` 570). 500 ms is twenty times the worst measured
legitimate fence (about 25 ms) and equals the qualification's own
hardware window allowance (`SAVAGE3D_PROBE_PHASE_US`), so the stream's
watchdog fires before the probe's budget does and the containment path of
fx-t26/fx-t29 (reset, `ge_idle`, `render3d_fault` recovery) stays in
charge. The 20 ms window that closes a stream between whole commands is
unchanged; it bounds submission, not drawing. The 2D packets a 3D job
issues (clears, copies, state) keep the 2D bound: they are 2D operations
whose cost the 2D driver already relies on (a 1024x768 clear ≈ 7 ms, the
copy ≈ 10 ms, from `cost_io` of indexes 1–2).

**Decision 3 (job window after a stream).** A completed stream is fenced
and proven complete (fx-t29 decision 2); the job's following 2D packets
(copy, restore) start a new 20 ms engine window (`packet()`'s
`slice_started`). Without it a 25 ms fence would have refused the copy
with `-ETIMEDOUT`, moving the same failure one step later.

**Decision 4 (hang and budget).** A slice that ended in a detected hang
(`device.hang_gate`) was bounded by the stream's watchdog and the CR66
pulse; the probe's phase allowance is not a second refusal of it
(`probe_check`, `optional_contained`). Otherwise a hang in the mandatory
minimum would set `budget_phase`, and a budget overrun retains the
durable marker, refusing 3D on every later boot.

**Diagnostic.** `stream_note` lets a failed stream replace a kept
successful one (`stream_final`), so the `[3d] stream` record of the next
hang is the hang's own.

## (c) `savage quarantined … idle_timeout … ops=704 owner=render3d` at the first desktop frame

Line 487 is the deferred `fault_record()` of the 1024x768 hang, not new
render3d work: `fault()` sets `fault_pending` under the presenter and the
record is printed at the first presenter-free `savage2d_record()` call,
the desktop's first frame (fx-t29 showed the same for img26/img29 with
`ops=148`). The reason `idle_timeout` is the token of the fence wait that
timed out (`wait_idle_budget`: the last read `07800000` was not idle, so
not `event_timeout`); `ops=704` is `engine.operations`, the cumulative 2D
operations (the boot's fills and the probe's clears and copies, 224
packets and 9 copies by then); `status=07e00000 raw=07e00000` are the
values after the successful reset, while the hang's own status is in the
`engine_hang` record (`07800000`). The audit of fx-t29 stands: no path
submits render3d work after a refusal, and the recovery that follows
(`recover trigger=render3d_fault … scheduled`, `savage ready`,
`bci_test result=ok`, `accelerated=1`) is the fx-t29 2D recovery working.

**Diagnostic.** The record now ends with `deferred=1 age_us=<µs since the
fault> hang=<0|1> hang_status=<the failing wait's last read>`, so the next
reader sees that it describes an event 2.5 s old.

## (d) The re-validation before Quake III

Lines 18857–18902:

```
probe phase=marker_begin … state=end elapsed_us=2482696
probe phase=minimum … state=end elapsed_us=86550 error=-110
cost_io=minimum … engine_us=0 read_us=0 compare_us=0
cost_work=minimum … yields=1 yield_us=86474
probe result=blocked reason=budget_revalidate error=-110 … accel2d=1
```

- The cached check runs on the client's thread (`savage3d_owner_prepare`
  → `qualification()`, `revalidation_pending`) once the 640x480 mode is
  active. It armed `revalidate_deadline = now + 50 ms` **before** the
  minimum phase. The phase's first `probe_checkpoint` yields
  (`next_yield = phase_started`); with Quake III loading on three threads
  (`[win32] activity pid=18 … user_ms=600`, `syscall-slow … Service …
  ms=987`), the yield returned 86 ms later. `probe_check` then found the
  wall clock past the deadline: `budget_revalidate`, `-ETIMEDOUT`, without
  a single engine access. The boot minimum had passed with 51 yields and
  263 ms of yield time inside a 316 ms phase, because the boot run has no
  such deadline (`layout_key.valid` false). The 50 ms was never a
  statement about the hardware.
- `marker_begin` took 2.48 s inside its 4 s allowance
  (`SAVAGE3D_PROBE_BEGIN_US`): the VFS request waited behind the game's
  storage work (`vfs_hold drive=C … waiters=7`, line 18861; w32srv's
  Service task holding barriers of 291–987 ms, lines 18843, 18866, 18877).
  The `background` flag of the marker request lowers only read priority
  (`blkreq.c` 353) and does not apply to the marker write. The 2D
  activation's own `marker_clear` took 1.02 s just before (line 18852).
  That is storage contention outside this driver; it did not cause the
  refusal and the BEGIN allowance covered it (img25 line 7323 shows the
  same write failing after 3.26 s on first-boot provisioning: the
  allowance was raised then). It is reported to the lead, not changed.

**Decision 5 (re-validation bound).** The cached minimum's 50 ms bound is
engine time: `probe_check` compares `device.probe_cost[2]`, the minimum's
engine windows (802 µs on the boot minimum, `cost_io=minimum …
engine_us=802`, line 391), with `SAVAGE3D_REVALIDATE_US`. Scheduler
yields, CPU transfers and the marker I/O are bounded by their own
allowances (phase 500 ms, BEGIN 4 s, CLEAR 1 s, total 20 s) as at boot,
so **the re-validation succeeds whenever the boot minimum passed**: the
same work under the same bounds. The `[3d] probe phase=revalidate` record
adds `engine_us=`; `bound_us=50000` keeps its meaning as the engine bound
of `docs/design/savage-modes-vram.md` ("the cached minimum engine check
has an additional 50 ms deadline").

## What Quake III needs on the next boot

With (a) fixed the 640x480 full-size gate qualifies its four raster phases
and runs the 23 precision phases and the D24/S8 and RGB565 attachments
(each under the optional budget); with (b)–(d) fixed 1024x768 runs to the
end instead of hanging, 2D is never reset, and the Quake III attempt
re-validates the cached 640x480 target on the engine. The capabilities a
client sees (`savage3d.c`, `capabilities`: `max_width/max_height`,
`max_vertices`, `max_pixel_work`) carry the mode's size only when its
full-size gate passed (`select_target`); otherwise a 640x480 context falls
back to software. So (a) is the item that unblocks hardware 3D for Quake
III; (b)–(d) keep it from being lost again.

## Sources

- Mesa 7.7 `src/mesa/drivers/dri/savage`
  ([MesaLib-7.7.tar.bz2](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  local `build/downloads/f7-sources/mesa-7.7/`): `savagecontext.h`
  318–319 `SUBPIXEL_X -0.5`, `SUBPIXEL_Y -0.375`; `savagestate.c` 686–698
  `savageCalcViewport`; `savagetris.c` (hardware setup, no software
  rasterisation rule).
- Linux v6.1 `drivers/gpu/drm/savage/savage_bci.c`
  ([github](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c),
  local `build/downloads/f7-sources/linux-6.1-savage/`): 40–41 the 1 s and
  5 s timeouts; 96–115 `savage_bci_wait_fifo_s4`; 151–169
  `savage_bci_wait_event_reg`.
- X.Org xf86-video-savage 2.3.9
  ([archive](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  local `build/downloads/savage/`): `savage_driver.c` 559–571
  `WaitIdleEmpty4` (`00e1ffff/00e00000`, loop to `MAXLOOP`),
  `savage_regs.h` 210 `MAXLOOP 0xffffff`, 4393–4480 `SavageGEReset`
  (fx-t29).
- S3 Savage4 register reference RE046-B
  ([PDF](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf)):
  MM48C60 status (bit 21 reserved; the bit-22/23 reading above is from the
  img26/img29/img30 observations, not from the document); no
  rasterisation convention is documented.
- Vendor `S3SSAV.DLL` (driver pack, read only, fx-t29): tests bits 21, 22
  and 23 of MM48C60 separately. No vendor code is used.
- CiukiOS: `docs/validation/fx-t29-3d.md`, `fx-t26-3d.md`,
  `fx-26-3d.md`; `docs/design/savage-modes-vram.md` (the cached 50 ms
  engine check); `render3d_scalar.c` (top-left coverage).

## Review round (lead's independent review of b86cc0422)

- **F1 — enter wait charged as engine time.** `probe_draw` started the
  `probe_cost[2]` clock before `probe_enter()`, whose `-EBUSY` retries
  (drawing claim or display batch held while a game starts) go through
  `probe_checkpoint` → `task_yield`, so an 86 ms yield landed in
  `engine_us` and the cached re-validation could still refuse with
  `budget_revalidate`. Now the engine clock starts after `probe_enter`
  succeeds; the ownership wait is `probe_cost[5]`, printed as
  `cost_io=… enter_us=`. Regression: backend fault 27 (`img30-enter`,
  three refusals with an 86 ms yield each: `enter_us=259422
  engine_us=9430`); on b86cc0422 the 259 ms sit in `probe_cost[2]`.
- **F2 — a 3D wait must not spin the single CPU.** The stream ran with
  the presenter held and pause disabled, so a slow or hung 3D unit could
  spin up to three independent 500 ms waits. Now (lead decision) every
  untimed wait of a stream window (command FIFO waits and the fence)
  shares one deadline, `window start + RENDER3D_WAIT_US`, never
  restarted per wait; and once a window's wait has passed `WAIT_US`
  (20 ms) a runtime job yields the presenter every `SLICE_US` through
  `d->job_yield` (`fbdev_render3d_yield`: presenter released, drawing
  claim and `accel_inflight` kept, so no 2D command can interleave). The
  `savage2d` hook is `stream_yield/stream_yield_arg`, installed by
  `draw_stream` for runtime jobs only; qualification's engine windows do
  not yield (unchanged). `[3d] stream … yields=` counts them. Detection
  stays bounded: a hang is contained at 500 ms from the window start.
  Regressions (transport): `img30_fence` 24/60 ms complete with 4/40
  yields, none before 20 ms, gaps ≤ 1 ms; a dead fence is contained at
  500 000 µs with 480 yields; `img30_shared` (300 ms FIFO stall, then a
  dead fence) is contained at 500 005 µs — b86cc0422 takes 800 000 µs and
  never yields.
- **F3 — comment.** X.Org `WaitIdleEmpty4` loops `MAXLOOP` = 0xffffff
  reads (`savage_regs.h` 210), not 500000; fixed in `savage2d.c` and the
  transport test (this document already had the right value).
- **F4 — `x=/y=` only on a comparison refusal.** `fail_valid` is set by
  `fullsize_compare` and the precision compare only; the `fullsize`,
  `precision` and `attachment` records print `x=-1 y=-1` for every other
  outcome (a phase-4 hang, a timeout). `test_savage_qualification.py`
  uses its own synthetic lines (prefix match) and owner variant 61 does
  not read these fields.

## Primary-documentation round (RE046-B, SI052-A; `docs/design/savage-3d-architecture.md`)

- **H1 — the hang path had no 3D reset.** `reset_engine` pulses CR66
  bit 1, which RE046-B p. 89 (and MM8504 bit 15, p. 133) documents as the
  **2D** graphics engine software reset. The 3D engine software reset is
  CR3F bit 3 (p. 77) and takes effect only while CR6F bit 0 is set (p. 93:
  set only to program CR3F, cleared immediately after; CR6F also carries
  SGRAM timing bits). Linux savagefb `savage_init_hw`
  (`savagefb_driver.c` 1902–1913) pulses CR3F bit 3, 10 ms set and 10 ms
  clear, right after its CR66 pulse, on this chip. img29's `07c00000`
  after a CR66 pulse (bit 21 clear) fits a command parser still waiting
  for the rest of a half-sent triangle, which a 2D reset does not clear.
  Now `render3d_hang` and the stop's second reset (`stop_reset`) run
  `reset_engine3d` after the CR66 pulse: read CR6F, set bit 0, read CR3F,
  set bit 3, 10 ms, clear bit 3, 10 ms, write CR6F back with bit 0 clear,
  with readback of every step (`reset3d_readback_failed` otherwise; CR3F
  is unlocked by CR38=48h and CR6F by CR39=A0h, both written at
  activation). The strict idle after both pulses is `reset=ok`; the
  fx-t29 3D-only containment (`ge_idle`) is granted only if the 3D reset
  was applied. `reset3d_error`, `reset3d_cr3f/cr6f` are recorded.
- **H2 — status bits undocumented.** The bit 21/22/23 reading stays the
  observed one (RE046-B pp. 224 and 231 contradict each other). The raw
  MM48C60 is now kept at each step of a hang: before the resets, after
  the CR66 pulse, after the CR3F pulse, after the idle check
  (`reset_raw[0..3]`), printed as `[accel] savage reset3d applied= error=
  cr3f= cr6f= raw=a/b/c/d` after the deferred quarantined record and in
  `[3d] engine_hang … reset3d= cr3f= cr6f= raw=a/b/c/d`. The next T23
  hang says which pulse cleared which bit.
- **H3 — MM48C24 only with an idle command interface.** RE046-B p. 2 allows
  an MMIO write to 8C20h–8C24h only while the command interface is idle.
  Every MM48C24 write (`power_on`, the restores, `pending_restore`) now
  goes through `power_write`: one status read, the idle signature on it
  and the driver's own proof (last wait completed, no event pending); a
  busy interface refuses the write (`-EBUSY`, refusal `power_busy`, the
  raw status in `actual`, printed by `probe phase=power … refusal=`),
  `power_on` turns that into the clean `-ENXIO` refusal (nothing written,
  minimum kept).
- **H4 — stencil with alpha test.** RE046-B p. 201 forbids the stencil
  test together with the alpha test. `validate` refuses the combination
  with `-EOPNOTSUPP`; `render3d.c` (437) then draws it on the scalar path
  under `R3D_AUTO`, as for every other unsupported state. The D24/S8 gate
  no longer runs its former phase 33 (stencil test with alpha NEVER): 33
  phases remain. Quake III uses stencil only with `cg_shadows 2`.
- **H5 — destination control bit 7.** Mesa 7.7 `savagestate.c` 1429 sets
  it (`destCtrl.ui = 1<<7`, uncommented, under `#if 1`) and the S3 ICD
  too; RE046-B p. 204 (MM485DC) marks bit 7 reserved. Documented reason
  not to align: the register manual, and the T23 drew the minimum and
  full-size indexes 1–3 correctly with bit 7 = 0 (img30 BOOT.LOG
  386–429). It stays 0; the sweep's `SWEEP_DEST_BIT7` case remains the
  bounded hardware trial of the alternative (`savage3d.c` comment cites
  both lines).
- **SI052-A #42 (destination flush hang, ECLK > MCLK).** Requires MM485EC
  bits 31:30 = 01b and a zero destination-write low watermark (RE046-B
  pp. 188, 206). Our word is `4F000000` (`savage3d.c` state word 16): bits
  31:30 = 01b, low watermark 0. Satisfied; unchanged.

Regressions (new code passes, b86cc0422 tree `build/host/fx-t30r-old/`
with `-DFX_T30R_BEFORE` fails): transport `img30_fence(never)` with
`fence_only3d` (a 3D unit the CR66 pulse leaves running stops on the CR3F
pulse, CR6F bit 0 set around it and cleared after, `reset_raw` =
07800000/07800000/07e00000/07e00000); backend `img30-power` fault 28 (a
busy status read at the MM48C24 write: `-ENXIO power_busy`, nothing
written); backend `probe2-format` H4 (`validate` 0 → `-EOPNOTSUPP` with
alpha test → 0 without stencil).

## Second review (3d0506707)

1. **CR6F needs CR39 = A5h (blocker).** RE046-B p. 76 ("A5H allows CR36,
   CR37, CR68 and CR6F to be written") and p. 93 (CR6F "accessed only after
   A5H is written to CR39"); the activation writes A0h (`savage2d.c`
   `init_cr_write(s, 0x39, 0xa0)`), which opens CR40–CRFF but not CR6F, so
   on the T23 the CR6F bit-0 write would have been ignored, the gated
   readback failed on every hang and the fx-t29 containment withheld
   (`ge_idle = !e3d && …`), i.e. the img29 lockup again. `reset_engine3d`
   now saves CR39, writes A5h (still 101xxxxx, CR40–CRFF stay open;
   `supersavage_mode.c` already uses A5h on this chip), runs the sequence
   and restores CR39. Only the CR3F readbacks (asserted, cleared) and the
   delays decide `reset3d_error`; the CR6F gated/restored bytes are
   diagnostics. The transport mock now drops CR6F writes unless CR39
   (bit 3 masked: the hardware reads A0h back as A8h) is A5h and counts a
   CR3F pulse only while CR6F bit 0 is set: the 3D-only case fails on
   3d0506707 (gate dropped, pulse not gated, containment withheld) and
   passes now with CR39 restored.
2. **Diagnostics.** `reset3d_step` ("none", "cr3f_other_resets", "delay",
   "cr3f_assert", "cr3f_clear") and the four readback bytes (CR6F gated,
   CR3F asserted, CR3F cleared, CR6F restored) plus CR39 before the unlock
   are kept in the engine and printed in `[accel] savage reset3d applied=
   error= step= cr39= cr3f= cr6f= bytes=g/a/c/r raw=…` and in a separate
   `[3d] engine_hang_reset3d step= error= cr39= cr3f= cr6f= bytes= raw=`
   record; `[3d] engine_hang` carries only `reset3d=ok|failed|none` and
   stays under the klog line length. `render3d_hang` restoring `s->reason`
   no longer loses the step.
3. **Sequence.** CR6F bit 0 is cleared right after the CR3F deassert write,
   before the 10 ms settle (p. 93). If `cr3f & 0x37` is non-zero (bits 0
   memory interface, 1 PCI master, 2 AGP master, 4 master engine, 5
   MC/LPB already asserted) the reset is refused (`cr3f_other_resets`,
   `-EBUSY`) instead of pulsing those bits through the read-modify-write.
4. **MM48C24 guard.** `power_write` uses `savage2d_status_idle`, the
   waits' own `idle_status` (learns the mask on the first idle read, notes
   contradictions), so a mask of 0 can no longer pass vacuously (backend
   fault 29: idle mask unlearned, busy read → `power_busy`; 3d0506707
   wrote and qualified). In `restore_state` a refused (busy) write keeps
   `DIRTY_POWER` whatever the readback shows.

## Verification

Host only, `nice -n 19`, UBSan (ASan+UBSan for `savage2d_test`), no QEMU,
no image. Numbers and the old-code runs are in
`build/codex/fx-t30-3d.md`.

- `savage3d_transport_test` `img30_fence`: a two-triangle stream whose
  fence completes after 24 ms, 19.995 ms and 60 ms (status 07800000
  meanwhile) completes without a reset; one that never completes is
  contained after the 3D bound (`stream.us` ≥ 500 ms, one CR66 pulse,
  `hang_status=07800000`, reset proven idle). The frozen-clock FIFO wait
  of the batch variants now ends at the 3D read cap.
- `savage3d_backend_test img30`: fault 25 models the hardware's sample
  point ((x+0.5, y+0.375), raster gates only) at 640x480 and 1024x768:
  with the old scene (`-DFX_T30_BEFORE`) the gate refuses at phase 9 with
  `samples=59535` at 640x480, the img30 record's own figure (pixel 15:0;
  the fixture's ramp textures give smaller channel deltas than the T23's
  alpha-ff textures, so the words differ); with the new scene it
  qualifies with its precision phases. Fault 26 draws every 1024x768 list
  for 24 ms after its fence (`07800000`): the old code reports
  `error=-5 phase=4`, the img30 1024x768 record; the new code qualifies,
  four busy fences, no reset, no stream record. The same binary without
  decision 3 refused the copy after the fence (`error=-110 phase=5`).
- `savage3d_owner_test` variant 61: the cached minimum's first checkpoint
  yields 86 474 µs (the img30 figure) in each cached mode; the engine
  check charges 802 µs; `phase=revalidate … bound_us=50000 engine_us=802`
  and `result=qualified`. Variant 25 (the 50 ms overrun with a restored
  engine) now overruns the engine budget instead of the wall clock.
- Record formats: `[accel] savage quarantined … deferred=1 age_us= hang=
  hang_status=`; `[3d] fullsize/precision … x= y=`; `[3d] probe
  phase=revalidate … engine_us=`.

## Evidence for the next trial

On the next T23 boot the lead must see, in order:

1. `[3d] probe phase=fullsize index=4 state=end … error=0` and
   `[3d] fullsize result=qualified width=640 height=480` followed by
   `[3d] probe phase=precision index=1..23` and
   `[3d] precision result=qualified`; then the `d24s8`/`rgb565`
   attachment records for 640x480.
2. At 1024x768: `probe phase=fullsize index=3 state=end … error=0` with
   `cost_io=fullsize index=3 width=1024 height=768 engine_us=` around
   25 000–40 000, **no** `engine_hang`, **no** `[accel] savage
   quarantined`, and if a `[3d] stream` record appears it names the
   stream that actually failed or spanned windows.
3. No `budget_phase`/`budget_total` refusal caused by a hang; an optional
   gate may still be refused by `budget_total` once the 20 s are spent.
4. Before Quake III: `[3d] probe phase=revalidate layout= … bound_us=50000
   engine_us=<about 800>` and `[3d] probe result=qualified`, then Quake III
   on hardware (`[3d] runtime …` records, no `present_lease … path=copy`
   software fallback for its frames).
5. If the full-size gate is still refused at phase 9: the new `x= y=`
   fields of the `fullsize` record and the `expected/actual` words settle
   whether it is an edge again (alpha of the previous phase) or a colour
   deviation (same alpha, channel deltas).
6. If a hang is still declared: `[3d] stream … stage= us= raw= event=`
   now belongs to that stream; `us` near 500 000 with `raw=078xxxxx` means
   a 3D unit that never finished, and the fx-t29 containment applies.
