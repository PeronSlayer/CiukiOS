# fx-t29 item 1 (3d): full-size 3D refusal took 2D down

- **Written:** 2026-11-07, worktree `wt/fx-t29-3d` (based on `wt/beta-img29`).
- **Evidence:** hardware image `de346273…`, `legacy/local/physical/de346273/LOGS/BOOT.LOG`
  (read in place, not copied); comparison img26 `22238e8a` (BOOT1.LOG) and
  img25 `0855c176`.
- **Scope:** directive `docs/directives/fx-t29.md`, item 1. The mode-change and
  claim path (item 2, `disp`) is not changed here.

## What the records say

### 1. Phase index 4 was never compared: it is not a colour mismatch

`[3d] probe phase=fullsize index=N` counts `savage3d_fullsize_probe` scenes
from 1, so index 4 is scene 3 of `fullsize_scene()`: 256 separate textured
triangles, 16x16 pixels each, on a 16x16 grid over 640x480. Both texture
stages are used (the `0x80030008` command, 28 words), depth test and write at
z=4096, colour `ffc0e0a0`, no clear and no blend. That makes 7168 command
words in one list. Indexes 1–3 draw two triangles each, 56 words.

The `[3d] fullsize` record (line 344) is misread if `phase=4` and
`channel_error=3` are taken as a pixel failure of index 4:

- `phase=4` is `failed_phase`, the step inside `execute()`. 4 is the
  triangle draw, set just before the state packet and the list
  (`savage3d.c`, `d->failed_phase=4`). It is not the scene index.
- `cost_io=fullsize index=4 ... read_us=0 compare_us=1` (line 437): there
  was no readback and no comparison.
- `samples=59520` is exactly 3 x 640 x 31 sampled rows, the samples of
  indexes 1–3. Index 4 contributed none.
- `reference`/`hardware` (cd07bec5/283abec5) are written only when a
  comparison passes, so they belong to index 3. `channel_error` is the
  maximum over the passing scenes and equals the tolerance
  `SAVAGE3D_COLOR_ERROR` (3), which passes. The two FNV hashes agree in
  their low 16 bits. The low 16 bits of an FNV-1 state depend only on the
  low 16 bits of the inputs. So the blue/green bytes and every D16 word
  matched, and the ≤3 differences sit in the red/alpha bytes, as expected
  from MODULATE rounding.

The reference model and the colour/texture/blend/tile state are therefore
not implicated by this trial. Index 4 failed in transport: `error=-5` from
`savage2d_render3d_batch` with `reason=render3d_deadline`.

### 2. Why the engine was left at 07c00000 and the reset "failed"

`engine_us=62422` for index 4 is the sum of three waits:

- the old 20 ms whole-list budget;
- the CR66 pulse, 10 ms set plus 10 ms clear;
- a failing 20 ms post-reset idle wait.

The old `savage2d_render3d_batch` checked one 20 ms wall-clock budget
before every FIFO chunk, and also inside its FIFO waits. When the budget
ran out it stopped at a chunk boundary, which can fall inside a 28-word
triangle. It sent no closing `WAIT`/`EVENT`, then reset. That leaves the 3D
command parser fed part of a primitive and never fenced:

- `event_expected=012b event_actual=0000012a` (line 459): the batch's tag
  never arrived.
- `engine_hang ... status=07e00000` is not a fresh value. It is the status
  retained from the last completed wait (the state packet), because FIFO
  polls did not update `s->status`.
- After the CR66 pulse MM48C60 read `07c00000`. Bit 23 (graphics engine
  idle) was set, the FIFO count (bits 20:0) was zero, and bit 21 was clear.
  CiukiOS required the full X.Org `WaitIdleEmpty4` signature
  `(s & 00e1ffff) == 00e00000`, so the "reset" returned -5.
- X.Org's own vendor-reset routine `SavageGEReset` uses a different test.
  For the Savage4 family, SuperSavage included, a reset succeeds when
  `(ALT_STATUS_WORD0 & 0x0081ffff) == 0x00800000`: graphics engine idle and
  FIFO empty. `07c00000` passes that test. Only the unit behind bit 21 was
  still busy. Bit 21 is reserved in RE046-B. It is clear while any command
  runs (img26 showed `07400000` during a 2D clear) and set at idle.
- The CR66 pulse is the graphics-engine reset. Nothing in X.Org, Linux or
  Mesa resets the 3D setup unit separately. A part-written triangle left
  in it is the most direct reading of a bit 21 that stays clear after the
  pulse.

The recorded data cannot tell what consumed the 20 ms. Two causes fit:

- **a CPU stall:** an SMI on the ICH3-M (PERIODIC_EN and APMC_EN stay
  enabled, `smi_mitigate` line 154) or a long interrupt;
- **an engine that stopped draining the FIFO.**

The old code kept no record of FIFO reads, words sent or time gaps. By the
design's own cost model (120 cycles per command word), 7168 words is under
1 ms of CPU work. The engine filled 300k textured pixels in about 6 ms in
index 2. Neither predicts 20 ms for 32k pixels. The new `[3d] stream`
record settles it on the next trial.

### 3. Who submitted render3d work after the refusal: nobody

`[accel] savage quarantined reason=render3d_deadline phase=draw ops=148
writes=1 status=07c00000` (line 459) is not a new submission. The record is
deferred: `fault()` marks `fault_pending` under the presenter, and
`fault_record()` prints it at the next presenter-free `savage2d_record()`
call. That call is the desktop's first frame after the boot probe, which is
why it appears right after the input-compositor worker starts. The record
carries:

- `phase=draw`, a constant of the format;
- the probe's own reason, `render3d_deadline`, which only the batch budget
  can set;
- the probe's tag 012b;
- `ops=148`, the 2D operations done before the probe.

img26 shows the same deferred line with the same `ops=148`
(BOOT1.LOG 423). The `stop_reset`, `lockup` and `recover ... refused`
records that follow belong to the bounded `render3d_fault` recovery,
started by the same record call.

The audit of every submission path found no client reaching the engine
after a refusal:

- `savage2d_render3d_packet`/`_batch`/`_stream` refuse unless the engine
  is active, not quarantined and `render3d_qualified`, on a SuperSavage
  without a COB.
- `execute`, `scanout` and `download` refuse a `lost`/`refused` device.
- `qualified()` requires all of the above.
- `savage3d_owner_prepare`/`attach` and `reserve_heap` refuse a lost or
  unqualified device.
- `savage3d_boot_diagnostic` schedules nothing more once the device is
  lost or refused for the boot.

The record now says `owner=render3d|2d` and gives the last raw status.

## Sources

- X.Org xf86-video-savage 2.3.9
  ([archive](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  [NetBSD mirror](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c)),
  read in the lead's read-only copy `build/downloads/savage/`:
  - `savage_driver.c` 4393–4480 `SavageGEReset`: the CR66 bit-1 pulse,
    up to nine tries, success
    `(ALT_STATUS_WORD0 & 0x0081ffff) == 0x00800000` for
    S4/ProSavage/Twister/SuperSavage, then the 2D state is reprogrammed;
  - 559–571 `WaitIdleEmpty4`: `00e1ffff/00e00000`, the S3 variant, with
    the commented `00a1ffff` alternative;
  - 608–620 `WaitIdle4`;
  - 501–516 `WaitQueue4`;
  - 407–425 `ResetBCI2K`;
  - `savage_accel.c` `SavageInitialize2DEngine`: BCI disable
    (`& 0x3FF0`), thresholds, re-enable.
- Linux v6.1 `drivers/gpu/drm/savage`
  ([savage_bci.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c),
  [savage_state.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_state.c)),
  read in `build/downloads/f7-sources/linux-6.1-savage/`:
  - `savage_bci_wait_fifo_s4` (96–115): every FIFO wait has its own bound
    (`SAVAGE_DEFAULT_USEC_TIMEOUT`, 1 s), never a whole stream;
  - `savage_bci_wait_event_reg` (151–169): 5 s;
  - `savage_bci_emit_event` (173–208): WAIT, then UPDATE_EVENT_TAG;
  - `savage_dispatch_vb_prim` (426–486): vertex sizes and skip flags. The
    `0xc8`/`0x08` skip masks give 7- and 9-word vertices, matching the
    22/28-word commands.
- Linux savagefb `savage4_waitidle` (`savagefb_driver.c` 291): `00a00000`.
- S3 Savage4 register reference RE046-B
  ([PDF](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf)),
  MM48C60. Bit 21 is reserved. The status layout follows the chip-specific
  upstream drivers, as recorded in `docs/design/savage-2d.md` (f1-55).
- Vendor driver `S3SSAV.DLL` (driver pack
  `third_party/Ultimate Windows Driver Pack…/Driver/D/A0400/`), read only:
  - it keeps the status pointer at `BAR0+0x48C60` (RVA `2ffa5`);
  - it masks the FIFO count with `0x1fffff` (more than 500 sites);
  - it tests bits 21, 22 and 23 separately.

  No vendor reset sequence beyond CR66 was found. No vendor code is used.
- Mesa 7.7 savage: the vertex formats were already pinned (fx-27-3d, f7-11).
  This change touches no state word.

## Decisions

1. **Whole commands only.** The 3D stream (`savage2d_render3d_stream`)
   checks its 20 ms window only between commands.
   - A started command is written completely, and so is the closing
     `WAIT(2D|3D)` + `EVENT`. Completion is then proven as before.
   - Each wait inside a command or the fence has its own 20 ms bound, as
     in Linux. The bound counts only waiting time.
   - Once that bound has passed, the wait still takes one final paced
     observation. A CPU stall between two reads cannot end a wait the
     engine has already satisfied.
   - A frozen clock is still bounded by the read caps (`SLICED_POLLS` per
     window and per command).

   This supersedes the f7-11 sentence "a single 20 ms deadline … cover FIFO
   back-pressure and final event completion together". That budget could
   cut a primitive in half. The lead rule "never renew a deadline inside a
   hardware wait" stands: no wait is renewed, and a new window starts only
   after the previous one is fenced and proven complete.
2. **Fenced windows.** `execute()` sends a list in fenced, completed
   windows (`draw_stream`), at most `SAVAGE3D_STREAM_WINDOWS` = 8. That
   admits 256 triangles at up to 625 µs of feeding each.
   - Between windows a runtime job yields only the presenter mutex
     (`fbdev_render3d_yield` keeps the drawing claim). Qualification does
     not yield, as for its other engine windows.
   - A list that still does not fit is refused with the engine proven idle
     (`-ETIMEDOUT`, contained). The full-size gate then refuses only itself
     and the minimum stays (decision 2026-11-07-01).
3. **Reset test.** After a 3D hang the CR66 pulse is also judged by X.Org
   `SavageGEReset`'s own test (`ge_idle`). With the whole-engine proof
   missing but `ge_idle` met, and the hung job proven to target offscreen
   3D memory only (fx-t26 proof), this is a 3D-only containment:
   - the CPU desktop draws, as in the fx-t26 lockup fallback;
   - the lost 3D owner no longer refuses the 2D stop; its claims stay
     quarantined in the registry;
   - the bounded `render3d_fault` recovery runs instead of `lockup`;
   - the re-activation accepts `SavageGEReset`'s test after its own CR66
     pulse, and runs `SavageInitialize2DEngine`'s BCI
     disable/program/enable;
   - it then requires the strict `WaitIdleEmpty4` proof before any
     command, and the BCI self-test decides 2D acceleration.

   This is directive point 3: 2D stays on whenever its own idle check and
   self-test pass. If they fail, 2D stays off, the CPU desktop keeps
   drawing and no lockup is recorded. A true lockup (the test is not met)
   keeps the fx-t26 rule.
4. **3D after a containment hang.** 3D stays off for the boot after a
   `ge_idle` hang, and the next boot qualifies again (the marker is
   cleared, as in fx-t26 decision 5). The registers the job borrowed
   (MM48C24, MM48C40) cannot be given back without a whole-engine idle
   proof, and the 3D unit itself is unproven. That is a real engine block
   charged to 3D, not a full-size failure. With decision 1 the img29
   sequence itself no longer reaches it: a stall or a slow list ends in a
   fenced, completed window. *For the lead:* re-admitting the cached
   minimum after a successful 2D re-initialisation would need the job's
   saved registers to outlive the job. It is not done here.
5. **Evidence for the next trial.**
   - `[3d] stream gate= width= height= stage= words=/total commands=
     windows= closed= reads= max_gap_us= us= raw= event=exp/act error=`:
     the first multi-window, refused or hung list of an attempt.
   - `engine_hang ... reset=ok|ge|failed`.
   - `stop_reset ... raw= ge_idle=`.
   - `quarantined ... owner=render3d|2d raw=`.

   These say whether a slow list was a CPU stall (a large `max_gap_us`,
   few reads) or an engine that stopped draining (thousands of paced
   reads, `raw` with FIFO entries).

## Verification

Host only, `nice -n 19`, UBSan, no QEMU, no image. The results and the
old-code runs are in `build/codex/fx-t29-3d.md`.

- **`savage3d_transport_test`:**
  - variants 4/5 now expect whole-triangle windows (before: a mid-stream
    hang);
  - `img29_stall`: 7168 words with a 25 ms CPU stall;
  - `img29_reset_status`: the post-reset statuses 07c00000, 07400000 and
    07c00001.
- **`savage_accellost_test`:** `img29_hang(true/false)`, the production
  fbdev recovery after a hang that leaves 07c00000.
- **`savage3d_backend_test img29`:** fault 23, the full-size gate with a
  25 ms stall in the 256-triangle list. It qualifies in two windows.
- **`savage3d_owner_test` variant 59:**
  - the img29 values (`phase=4`, `status=07e00000`, raw 07c00000,
    event 012b/012a);
  - the `engine_hang reset=ge` and `[3d] stream` records;
  - no further submission after the refusal;
  - a 2D stop that is not refused.
