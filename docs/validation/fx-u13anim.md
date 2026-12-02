# Animation pacing and bounded preparation (fx-u13anim)

Round 4 decisions (2026-12-02; results in the report above):

- Keep the strict publication gate at one refresh plus the existing 1 ms
  polling allowance, and keep the separate one-refresh recovery-cost gate.
  Start-phase pacing adds changes in composition/publication cost to the
  interval between completed images. Reserve the next image's work before
  its publication deadline: price growth from the measured current frame;
  retain the larger estimate when shrinking; reserve the CPU-image budget
  before a GPU-to-CPU fade. Keep the existing 4 ms other-work allowance for
  native service work, polling and device-level work. This is completion-based
  scheduling on the fallback clock, with no busy wait or extra service turn.
  A queued GPU submission is an earlier bound on publication; its next-frame
  fence retains completion backpressure, and the gate still measures the
  actual deferred publication event.
  It can prepare more than 60 images per second; it does not change the panel's
  refresh rate or claim physical vertical-blank synchronisation.
- A close's choice of ring versus CPU must use the existing protected CPU
  budget (13/16 of a refresh), rather than the unreserved 15/16 budget. Otherwise
  a rate learned from earlier small frames can select an uncapped large cold
  close whose first image leaves no time for other work. The image, duration
  and gate remain; use the existing ring when that CPU choice is too costly.
- The two existing pooled screen buffers can be shared output surfaces,
  allocated/mapped through the existing desktop surface hooks. A large ready
  hold exchanges its prepared surface with the output and copies only the
  complement of its frozen region. Preserve live releases, descriptor guards,
  mapping sizes and the heap fallback. Refuse exchange with pending moves,
  stale RAM, magnification or separately swapping GPU windows. Release the
  associated grants with the renderer; no buffer count or memory limit grows.
  Cursor save-under reads the cursor-free prepared scene: the new output after
  an exchange, and `next` on the ordinary copy path. Reading an already painted
  cursor back into save-under corrupts later viewport/scroll exposure.
  [DirectDraw 7 Flip](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
  supplies the contemporary principle of exchanging surface roles. Ciuki's
  exchange is between software composition surfaces, not a physical CRTC flip.
- A close replacing a drained final open reuses the already prepared saved
  underlay. Keep closing-owner damage attribution until the commit; clearing
  the sprite-hold tag early invalidates the entire saved scene when the closing
  window's own removal arrives. The new scene is still published by the normal
  compositor and checked against its scene oracle.
- Submission alone still establishes no coverage (Microsoft
  [glFinish](https://learn.microsoft.com/en-us/windows/win32/opengl/glfinish),
  [glFlush](https://learn.microsoft.com/en-us/windows/win32/opengl/glflush)).
  The deferred exact-copy fence, error, revocation and premature-copy negative
  control stay intact. Exchanging a prepared CPU surface does not authorise
  retaining or publishing unfinished GPU pixels.

Research date: 2026-12-02. The directive is `docs/directives/fx-u13anim.md`.
Host results and the per-check attribution are in `build/codex/u13anim-report.md`.

Primary sources read before implementation:

- Microsoft, [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects):
  USER animates the caption between two rectangles. This is not a specification
  for scaling an application's live content, or for waiting for its paint loop.
- Microsoft, [ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo):
  the animation preference controls minimise/restore effects.
- Microsoft, [AnimateWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-animatewindow):
  the duration describes playback (typically 200 ms); content comes through
  WM_PRINT/WM_PRINTCLIENT. Current Learn pages list Windows 2000 as their support
  floor; they do not prove the internal implementation of Windows 98 SE.
- Windows 98 Resource Kit, chapter 28, `wrkc28_4.htm`, “Process Scheduling and
  Multitasking”, supplied read-only extraction: preemptive Win32 threads permit
  background work without blocking other shell windows. Chapter 28,
  `wrkc28_8.htm`, “Core System Components” / graphics discussion:
  CPU-intensive GDI operations and optimised DIB drawing are separate from
  USER's small window-management operations. Chapter 26, `wrkc26_2.htm`,
  “Understanding System Performance”: locate and measure the limiting resource.
  The local licensed text is not copied into this repository.

CiukiOS keeps its own image motion, duration, palette, and identity, as required
by `docs/design/ciukios-design-language.md`. Windows 98 supplies the behavioural
reference, not evidence for a 60 Hz live-image zoom on this adapter.

Repository findings and implementation decisions:

1. `client.c animation_start_held` used the loop's old `now_ns` as the playback
   origin even after taking the image and preparing its hold. The reported
   preparation cost therefore consumed the animation duration. Playback must
   start after preparation; click-to-first-frame still includes preparation.
2. `compositor.c hold_stage` used a predicted pixel budget without checking
   elapsed time between scene/upload operations. A rate prediction is not a
   bound on a cold cache or a kernel wait. Compose/upload small bands and check
   the elapsed staging allowance between bands. Preserve pending damage and
   the exact eventual scene; do not lower any acceptance threshold.
3. Keep frame deadlines on their absolute phase. Millisecond waits and loop
   service work belong in the host replay, alongside the existing Pentium III-M
   / SuperSavage counted-work model. Report processing cost and cadence
   separately: a quick render does not prove that the display got every frame.
4. Kernel waits identified in `fx-kstall.md` and the S3 2D driver's waits are
   external dependencies. A user-space budget check cannot preempt a single
   blocking driver request. The Savage lane owns those changes.
5. A capped opening image used to upload all its off-screen cache rows before
   the first motion frame. Queue these transfers, service them in small bands
   using the staging allowance, and keep each row unclean until composition
   and transfer both finish. An interrupted motion still commits the exact
   scene. The image is already captured; this requires no application paint
   or disk I/O in an animation frame.
6. LOGON_UI froze its TSC calibration four seconds after starting. Share the
   desktop's bounded, continuously calibrated clock instead. The upstream
   [Linux timekeeping documentation](https://docs.kernel.org/timers/timekeeping.html)
   distinguishes clock sources from clock events and documents problems with
   frequency-dependent counters/delays. The existing precise-clock test drives
   the Pentium III-M frequency change and counter-reset cases. This repairs a
   measurement/timebase defect; it does not explain away the recorded 20 ms
   logon interval or relax its gate.
   Its native loop now schedules the next dissolve against the first
   presented frame's phase, reserving the measured render cost before that
   deadline. The session-start host replay uses the actual `pause_ms` function
   and millisecond sleep rather than an idealised fixed frame advance.
7. The driver's existing 300 ms post-check repaint grace was outside the
   check's log slice. Move its end marker after that grace so normal closing
   animations are attributed to the originating check. Preserve the existing
   timing figures and total delay. This repairs observed coverage (Task
   Manager's close immediately followed its end marker); a motion longer than
   the grace still needs a completion-aware measurement in a later interface.
8. The maximised RGB565 replay exposed a 16.94 ms exact final 3D open and a
   17.12 ms CPU fade handoff. The final exact copy may use the existing queued
   presenter, but its hold cannot commit or retain its textures until the next
   frame's fence proves completion. Reserve the capped CPU image margin when
   choosing the close's first fade frame too. Microsoft [glFlush](https://learn.microsoft.com/en-us/windows/win32/opengl/glflush)
   and [glFinish](https://learn.microsoft.com/en-us/windows/win32/opengl/glfinish)
   distinguish submission from completed effects; queue admission alone is
   never proof that the final pixels are ready.

No public ABI or SDK changes, new panic paths, acceptance threshold changes,
or driver-owned changes are required by these decisions.

Second-review decisions (same research date):

- A rendered preparation slice is not a playback frame. Held-scene staging
  runs against the frozen scene before the playback origin is set;
  the replay separately checks progress, holds, completion and preparation
  cost. A cold scene must not spend its playback repeating the old image.
  GPU texture loading and completion also precede playback: a first CPU
  fade followed by a pause for missing textures is not continuous motion.
  Set the playback origin to the next compositor phase once preparation
  succeeds. The exact image's successful fence ends its hold in that redraw;
  a failed fence resolves the lost-image state before composition as well.
  An opaque restore stays frozen until its first motion redraw. Preparation
  invalidated continuously falls back to the existing exact-scene commit at
  the motion-plus-extension bound, rather than holding the desktop forever.
- Preserve a newly opened window's frozen background in the existing second
  animation buffer. Image-only damage does not invalidate that background;
  real scene changes do. Finish invalidated background bands during opening
  preparation, so even an immediate close retains its two-refresh response.
  These bands now account scene pixels as they execute and check elapsed
  time between four-row pieces, including on the idle path. The buffer pool
  and memory limits are unchanged.
- The two browser shots have an 816x717 outer rectangle (806x707 frame,
  800x680 client with the current theme); they are ordinary windows. Replay
  that state with the recorded slow 3D rate, rather than a maximised window
  with resident textures. A partial ring whose CPU-only tail consumes the
  frame may borrow the wallpaper cache, just as the existing flip allocator
  does. The same allocation pool is used; no memory limit is increased.
- An unchanged rounded motion sample still consumes a frame phase. When no
  redraw is due, advance an overdue sampling deadline to a strictly future
  slot on that phase, preserving input wakeups and composed-lease wakeups.
  A hold left after its motion ends explicitly owes its final commit, even
  without damage. Idle-cache service cannot fence a motion early or recreate
  a cache borrowed by a hold. The window-model cache warmer now drains owed
  frames before warming caches, as the real desktop turn does.
- A composed lease means the desktop owns the composition work. The bounded
  animation boost applies there too, and ends for an exclusive lease or at
  its existing time limit. Microsoft [Priority Boosts](https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts)
  documents temporary responsiveness boosts and their decay; it is supporting
  modern guidance, not a claim about Windows 98 scheduler internals. The
  supplied Resource Kit chapter 28 remains the Windows 98 reference.
  The shared LOGON/libdeskui renderer has a weak no-op lease-update default;
  the full desktop keeps the merged client's strong implementation.
- The fake GPU must retain queued pixels off screen until simulated engine
  completion. Fence success alone may authorise the exact-frame hold commit;
  interruption, device loss and errors must keep the recovery ordering.
  Microsoft's glFlush/glFinish distinction above applies to the test oracle
  as well as the production path. Host cost evidence must include the
  completion time, not just queue-admission time.
  CPU capped-image and fade budgets reserve 3/16 of a refresh for other work;
  the 32-bit completion replay exposed a handoff above one period with the
  previous 2/16 reserve. This changes rendering work, not acceptance limits.
  The older replay now counts only playback in its frame totals and span;
  its maximum cost still includes every preparation slice.

Second-review host verification: 30 RGB565/WC animation replays have zero held
or repeated playback frames, with at most 15.764 ms of completed frame work.
The normal browser fallback keeps a moving image with 717 ring rows at the
recorded 35482 ps GPU rejection rate. The five-presenter window model compares
8,130 frames with a full redraw (all deterministic rows and one random sequence
per presenter). Desktop-loop, logon, self-test, acceleration, current Savage
backend/owner and graphics-wait host suites pass with ASan/UBSan and the
sandbox-required LeakSanitizer exclusion. The report lists exact commands and
outside-sandbox LeakSanitizer/H1 reruns.

This is bounded host work evidence, not a hardware fluidity qualification:
preparation reaches 349.045 ms, completed advancing images can be 28.814 ms
apart, and the fault/replacement escape paths take 24.614/169.280 ms. Savage
commit `832e75e73` is not integrated here; its connected waits/recovery replay
remains with the lead. The report retains these gaps and the finite 300 ms
self-test attribution grace instead of classifying them as passes.


Third-review continuation above `3e7197ede` (2026-12-02):

- Reconcile the opening window's geometry before any preparation return.
  Record the frame used by the snapshot, including contained moves and
  shrinks. An extended hold captures the newly protected frozen pixels
  before rendering; geometry changes invalidate the old scene and GPU
  textures. Retake and recap the image under that hold and complete the
  affected preparation before playback. The first playback sample still
  counts as preparation for this reconciliation if no image was drawn yet.
- Explicit finish is cancellation, independent of the playback clock:
  end GPU work, damage and free the sprite, clear animation/preparation and
  launch state, then release the hold and end its bounded boost. Cascade
  and tile use the same synchronous operation. Tests cover phases 1/2/3.
- Reserve outside damage (composition plus publication), measured overhead
  and elapsed frame work before assigning a preparation slice. There is no
  compulsory minimum slice when that remaining budget is empty. The saved
  underlay and GPU loader share the same deadline rather than each receiving
  an independent full allowance. Account their preparation as staging when
  learning other work. Once available, pair measured outside cost with its
  damage area instead of permanently charging a cold upload-rate estimate
  for a cheaper CPU repaint. A sustained real surface producer exercises
  these reservations in the production-compositor cost model.
- The About ordering test previously counted frozen preparation slices as
  playback frames. Count its playback frames separately while comparing
  frozen pixels on every frame; preserve its original 6–8 playback-frame
  bound and its unchanged total-response limit below 200 ms. Geometry
  reconciliation can legitimately require another frozen preparation slice.
- A one-period completed render is insufficient evidence of continuous
  motion. The cadence gate now permits one display period plus only the
  explicit 1 ms polling tolerance between advancing publication events.
  CPU publication is recorded at completed redraw; deferred GPU progress is
  recorded by the simulated scanout-completion event, never at submission.
  A final open's later hold bookkeeping is not another image advance.
  Exceeding that gate remains a product failure, not a pass attributed to
  another lane. Current host results belong in the implementation report.
- Fault and replacement frames have a separate one-period compositor-cost
  gate. The existing connected Savage owner/MMIO/restore fixture also checks
  fault containment separately: the current 500 ms stream deadline plus
  four 20 ms idle/reset allowances, not a refresh-rate claim. In the pinned
  X.Org 2.3.9 `SavageGEReset`, the successful first reset attempt itself
  contains four 10 ms sleeps. The upstream archive index is
  <https://xorg.freedesktop.org/releases/individual/driver/>; the local
  pristine source is `third_party/xf86-video-savage-2.3.9/upstream/src/savage_driver.c`.
  Direct archive/cgit retrieval failed in this session; the pinned pristine
  source was read in place. The renewed Microsoft
  [glFinish](https://learn.microsoft.com/en-us/windows/win32/opengl/glfinish)
  and [glFlush](https://learn.microsoft.com/en-us/windows/win32/opengl/glflush)
  contracts support the completion/publication distinction; they do not
  promise a particular recovery latency. The
  [Linux delay guidance](https://docs.kernel.org/timers/delay_sleep_functions.html)
  supports sleeping for long waits rather than spinning through them.
- No Savage lane was merged, no driver-owned file was edited, and no ABI or
  SDK layout changed. The lead must repeat the compositor and connected
  wait/recovery evidence after integrating `wt/u13savage`; the current
  connected fixture is not evidence for the unmerged driver implementation.
