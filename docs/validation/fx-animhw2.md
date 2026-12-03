# Hardware animation replay (fx-animhw2)

The private upd13c report and boot-000113 netlog are read in place. The
per-check attribution, source line numbers and lead verification commands
are in `build/codex/animhw2-report.md`; no private logs are vendored.

Research and implementation decision:

- Microsoft's [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects)
  describes a caption moving between rectangles, and
  [ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo)
  controls minimize/restore animation. Neither specifies a frame count or
  guarantees a refresh deadline. Preserve Ciuki's existing image, duration
  and acceptance thresholds; bound its work and remove missed wakeups.
- The supplied Windows 98 Resource Kit, `wrkc28_4.htm` lines 37–55, describes
  preemptive Win32 scheduling and background shell work. `wrkc28_8.htm`
  lines 73–94 separates generic DIB drawing from device-specific driver
  operations. The licensed text stays outside the repository.
- X.Org's [Savage EXA source](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/xf86-video-savage-2.3.9/src/savage_exa.c),
  inspected in the preserved upstream 2.3.9 source, uses
  PrepareCopy/Copy/DoneCopy and PrepareSolid/Solid/DoneSolid. Queue-space
  waits admit commands; CPU access requires synchronization. The existing
  kernel DDX and marked offscreen copies already implement these sequences.
  Its 32-bit solid refusal falls back to the same upstream driver's XAA
  solid operations, as the existing wrapper specifies.
  Keep those operations and their completion checks. Remote source retrieval
  was unavailable during this sandbox run; the report records that limit.
- Netlog lines 3501–3502: a seven-frame open takes 203 ms with 81,931 us
  of frame work and a 22,242 us maximum gap. Its image reaches 149,142 pixels
  and 13,858 us of image work. The previous host replay prices only RAM
  traffic and scanout, around 28 ns per RGB565 pixel, and immediately samples
  again after redraw. It omits scalar image work and the production
  post-redraw sleep decision.
- Netlog N626–627 and N716 explicitly identify a 32-bit scanout (4096-byte
  pitch, 3,145,728-byte scanout). The old u13anim replay forced RGB565. Use
  the recorded 32-bit format: its scanout traffic is twice as large.
- Replay an additional 45 ns per scaled image pixel (about 88 ns total), retaining
  the existing scene, upload, engine and copy prices. This is a conservative
  calibration of the image path, not a measurement of every instruction.
  Use 90 ns per pixel before the live learner has a sample. Separately
  replay work after redraw crossing the next frame deadline. An overdue
  deadline must sample motion before deciding whether there is no damage;
  drained damage from the previous frame proves nothing about the next one.
  The early trial records admit no 3D animation. Also stress what happens
  after idle GPU calibration: the 32-bit replay includes qualified GPU
  openings and close admission/fallback checks. The separate RGB565
  admitted-GPU regression retains its completion/error/revocation controls.
- The live IPC pass admits sixteen requests per transport and has no wall
  time budget. At N3494 the nineteen timed message handlers cost 103 ms.
  Bound an animation's receives by its frame deadline and a small shared
  time slice, resuming fairly at the next transport. A partial drain is
  never proof of a missing PONG. A single blocking handler or kernel call
  cannot be preempted by this user-space bound.
- Build the existing reduced snapshot before playback; lazily averaging the
  entire source image in a tiny first frame is unrelated to that frame's
  destination-pixel budget. Preserve its allocation ownership and fallback.
- Establish the initial retrace anchor during preparation. The older drag
  regression exposed a first 15.754 ms retrace wait followed by a 1.222 ms
  engine marker wait. Moving that one-time anchor establishment before
  playback preserves the real preparation latency, beam geometry and
  completion marker while keeping the wait out of a moving frame. The
  fake driver must advance time for that outside-frame wait too.
- Price GPU/CPU fade handoffs using the CPU budget rather than a fixed half
  of the motion's duration. Keep the opaque part on the prepared GPU path.
  In the replay, snapshot queued-image expectations and check actual scanout
  at completion. The pixel oracle must not force an artificial CPU wait
  after every submission: ordinary turn work can overlap GPU execution.
- The forced-qualified 32-bit cold close exposed an 18.811 ms publication
  gap; even a warm scene reached 18.089 ms. The GPU image's cost alone fits,
  but newly uncovered CPU rows run before that submission. A 32-bit close
  reserves a quarter refresh cold and an eighth hot, crediting prestaged
  pixels proportionally. Otherwise use the existing 2D ring. This prevents
  a newly calibrated device from reintroducing a slow path absent from the
  original early boot records.
- Keep the ring's existing 13/16 combined copy/image allowance; the CPU
  image alone reserves a quarter refresh. Reparameterize a capped shrinking
  ring image relative to its visible starting size, preserving the
  destination centre. Otherwise a tight cap leaves almost no geometric
  change before the old endpoint, repeating rounded positions. A positive
  budget smaller than the usual endpoint still gets a moving image.
- Retain the existing offscreen allocation for an uncached-upload fallback
  too. Its EXA upload is slower preparation, while playback still uses the
  engine copies. Queue adopted background uploads for bounded preparation
  on this path. Dropping its ring because WC is absent would turn a
  conservative CPU image cap into an imageless, slow whole-box commit.
- Keep fixture intent explicit: the legacy admitted-GPU battery runs at
  RGB565, while the new replay gates actual 32-bit admission and publication.
  The ordinary animation fixture uses the logged write-combined offscreen
  capability. A 300x200 source exercises admitted bilinear upscaling; the
  400x300 source still exercises the exact-scene fallback and original drag
  workload. The calibration-under-load fixture still checks rate recovery
  and timing at 32 bits; its recovered rate now correctly selects the ring
  under the combined GPU/CPU budget. Frame, cadence, pixel and completion
  thresholds are unchanged.
- The new `animate-time interval_max_us` measures the largest interval
  between completed redraws, including frame work and intervening turns.
  For the trial's synchronous CPU/2D paths this exposes the gap that a low
  `frame_max_us` can hide. For queued GPU images it is a CPU redraw interval,
  not proof of GPU publication or physical vertical-blank synchronization.
- Finalize a completed imageless fallback's record when its hold has
  already committed. The last clock tick otherwise sets `closing` with no
  image damage left to trigger the redraw that normally sets `ready`.
  The broad legacy replay reproduces `closing=1, frames=1, ready=0`; keep
  its record assertion and report the existing completed frame directly.

Hardware closure still requires new measurements. A model passing does not
establish that every hardware frame meets its refresh deadline.
