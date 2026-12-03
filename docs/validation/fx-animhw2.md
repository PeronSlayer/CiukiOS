# Hardware animation replay (fx-animhw2)

**Status: open.** Round 1 synthetic timing success does not close the
check-specific reproduction or hardware acceptance requirements below.

## Round 1 implementation and research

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
- Round 1 changed the admitted-GPU battery to RGB565 and reduced the timed
  maximise/restore source to 300x200. Round 2 restores XRGB8888 and the
  original 400x300 workload. Their original assertions remain gates; an
  imageless fallback is not a successful moving-image regression.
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


## Round 2 research and decisions

The Microsoft and preserved X.Org primary sources above were rechecked.
The web attempts to retrieve the X.Org source failed again; the preserved
upstream `savage_exa.c` lines 352–433 were read directly. No driver sequences,
engine waits, completion rules, animation thresholds or duration limits are
changed in Round 2. Windows 98 Resource Kit `wrkc28_4.htm` lines 37–55 and
`wrkc28_8.htm` lines 73–94 describe preemptive Win32 threads, background shell
work and the generic DIB/minidriver division. They do not prove any bound on
a CiukiOS synchronous presenter call.

Repository comparison gives a more precise latency definition than Round 1:
`areatest_desk.c`, `DESK_AT_WINDOW`, computes `first_frame_ms` from
`damage_ns - launched_ns`. `client_frame_ready` assigns `damage_ns` before
starting snapshot/preparation work. Therefore it is first-DAMAGE latency,
not the first playback frame's duration, nor first publication. Moving
reduction into preparation cannot by itself improve this field. The new
host diagnostic records the actual production timestamps and separately
reports `first_publish_us` and charged preparation work. A hardware
first-DAMAGE delay supplied to the diagnostic is labelled an observed
input, not an independently predicted improvement.

The calibrated XRGB8888 model now charges the actual reduction allocation's
output area (four source reads plus one output write, with an explicit
45 ns/output arithmetic estimate), snapshot traffic and preparation engine
work. Its former fixed 72 ms preparation allowance is removed. The older
RGB565 sensitivity replay retains its old inputs. The arithmetic estimate
still requires an isolated hardware measurement; it is not fitted to each
check's outcome.

Receive admission now checks the frame deadline before the first request,
including before launch-origin queries. A due frame leaves the receive
cursor and unread/PONG evidence untouched. An in-progress call remains
non-preemptible. A 24.365 ms fake CPU present is deliberately retained as a
failed frame in the model. This is coverage of the outlier's severity, not
a causal reproduction or a claim that the hardware presenter is repaired.

`animate-time` adds `call_max_us/call_op` and
`receive_max_us/receive_type`. The former measures individual synchronous
CPU presents, acceleration calls, command queries, batches and batch fence
releases while a motion/hold is active. Operation 0 is CPU present;
1+`CIUKI_ACCEL_*` is an acceleration request; 65536/65537/65538 mean command
query/batch/fence release. Timed callbacks preserve errno. These maxima
include scheduling while inside the call, overlap existing stage totals,
and are not a complete account of kernel/driver or GPU execution.

## Frozen parent and per-check comparison

`tests/host/desktop/test_animhw2.py` builds all desktop production sources
and headers from frozen parent `db7d46ed6d27067fbf672f89d145668001114108`
(Round 1's HEAD~1), without patching them. A harness-only adapter supplies
the absent wake API using that parent's exact native wake rule. Reused
non-desktop dependencies were unchanged by Round 1. This removes the old
wake-only negative control's ambiguity; the older negative control remains
a separate wake regression.

`animhw2_checks.json` records numeric observations and report/netlog line
references for 79 uncontaminated timing failures and three contaminated DOS
records. Missing observations remain missing. Optional private BMP captures
are decoded in temporary host-test storage and supply settled client pixels
and observed geometry; no captured image is installed or published. The
private replay uses:

```bash
nice -n 19 env ASAN_OPTIONS=detect_leaks=0 ANIMHW2_CAPTURE_ROOT=/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/upd13c/shots PYTHONPATH=tests/host python3 -B -m unittest desktop.test_animhw2
```

The comparison emits every check, parent/current predictions where
available, the existing area classification, and a declared numeric
comparison tolerance (10% fps, 15% maximum frame time, one frame per motion). Captured settled
pixels are not a first-paint or producer trace. Background windows, dirty
cache state, first-frame IPC requests and scheduler stalls cannot be
reconstructed from these snapshots and aggregate logs. Each result therefore
keeps `workload_equivalent=false`; unsupported cases and numeric misses are
reported instead of silently substituting another window or charging the
observed failure as a model prediction. The numerical parent reproduction test fails when any uncontaminated
record is missing, outside that tolerance, or disagrees on failure class
or image presence.
Even a future numerical pass still needs equivalent producer/scheduling
workloads and hardware evidence; the independent latency/outlier test is
only diagnostic integrity evidence.

The ignored `build/codex/animhw2-report.md` contains the exact commands,
results, remaining reproduction/production gaps and physical verification
requirements. No QEMU or image qualification is claimed here.


## Host verification status

The named host suite ran with AddressSanitizer/UBSan and the requested
sandbox leak setting:

```bash
nice -n 19 env ASAN_OPTIONS=detect_leaks=0 PYTHONPATH=tests/host python3 -B -m unittest desktop.test_deskaccel desktop.test_turncost desktop.test_deskopen desktop.test_desktop.DesktopTests.test_native_production_model
```

Result: 20/22 pass. `test_measurements` preserves the original 400x300
maximise/restore gate and fails with 11 frames / 133.3 ms (minimum 12 frames /
180 ms); the imageless fallback does not satisfy it. `test_anim3d` at the
restored XRGB8888 format reports 15 admission/path expectation failures;
several formerly admitted closes now choose the 2D ring. The four focused
receive/PONG/turn/replay tests pass. No timing threshold or assertion was
removed to turn these failures green. These are integration blockers in
addition to the parent reproduction gate, not sandbox limitations.

LeakSanitizer and the i386 H1 adapters were not run in this sandbox. Exact
outside-sandbox commands and the hardware netlog checks are in the report.
No new public ABI or SDK header was changed, and no new code was vendored.

## Round 2 continuation (2026-12-03)

The continuation preserves the frozen parent, hardware observations and numeric
reproduction gate. It also checks the current replay's area and refresh gates;
a match of the parent alone cannot close acceptance. Aggregate records and
settled captures still do not identify per-frame producer, IPC, cache or
scheduler histories. No observed outlier is injected as a predicted fix.

Research was repeated against Microsoft's
[DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects)
and [ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo),
the supplied Resource Kit `wrkc28_4.htm:37–55` and `wrkc28_8.htm:73–94`, and the
preserved [Savage 2.3.9 EXA source](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2)
(`savage_exa.c:249–349`, `352–459`). X.Org and mirror web retrieval failed;
the preserved upstream copy was read directly. Caption motion is supported by
the Microsoft API description. Neither that API nor preemptive scheduling
promises to interrupt an already entered synchronous call. The upstream
queue/completion distinction and CPU-access synchronization remain intact.

Production changes and their limits:

- When the full resize path cannot fit the measured image budget, maximise
  and restore move the snapshot's caption for the original 200 ms. The full
  window's hold, source geometry, staging and exact commit remain. This is a
  visible caption fallback, rather than reducing the 400x300 workload or
  shortening a program motion to the dialog's 120 ms duration.
- Fully staged or retained GPU images can use the existing GPU allowance.
  Admission also deducts the last playback frame's measured native
  service lead from the warm credit (bounded to a quarter refresh). Before
  any playback measurement, retain the conservative base allowance. A cold background without a
  retained image keeps the conservative reserve. Preparation must finish its
  background slices before playback; the completion/pixel oracles and
  XRGB8888 workloads remain gates.
- Closing GPU preparation fences its final texture load and shares the
  remaining slice with source reduction and background staging. When all
  prerequisites finish in that slice, it marks preparation ready immediately.
  This avoids a separate frame whose only purpose is noticing completion.
  Texture hashes and their unchanged-content proof remain intact.
- Exact opening images can leave valid retained textures without hashes.
  Idle slices now seed missing fingerprints from RAM only while no strip is
  stale and all plane rows are ready. A later invalidation can prove unchanged
  strips instead of reloading them merely because no fingerprint exists.
  Cold uploads and their costs remain; hash generation is priced at the
  existing rate and has the existing 4 ms idle budget.
- Source reduction moves from the first DAMAGE handler into preparation's
  residual row budget. An unfinished buffer is private; only the completed
  image becomes `half`. Cancellation frees it. Accounting charges completed
  outputs in each slice, not allocation, and a pixel oracle checks the
  completed image against the original snapshot. Reduction time belongs to
  preparation work, separately from the background composition rate learner. Existing post-playback
  geometry replacement retains its synchronous reduction; that is a remaining
  bounding limitation, not evidence that every handler is bounded.
- Receive telemetry now times a request that starts an animation during the
  call. Previously an inactive entry set the start timestamp to zero and
  omitted this first request. The regression explicitly retains a 25 ms
  first call as a visible overrun, rather than claiming the between-request
  budget interrupted it.

These changes do not identify the cause of N18188's 24,365 us present or
N3953's 51,091 us commit, nor independently predict launch-to-first-DAMAGE
latency. The continuation report contains the verification results, per-check
comparison, unresolved causal evidence and exact outside-sandbox reruns.
The optional `ANIMHW2_NETLOG` audit checks every numeric fixture against the
selected private animation/timing source lines, without copying the log.


Final continuation verification restores the original named host suite to
**22/22 green**, including the 400x300 maximise/restore and XRGB8888 GPU
battery. The private numeric audit matches **163/163** animation records.
The complete run is **24/25**; its only failure is the required frozen-parent
comparison. The final replay rerun is **2/3**, with the same required failure.
Only **4/156** parent motion records match the numeric, image and classification
gates together. The current model passes area thresholds for all 78 modeled
checks, but its static GL opening still misses cadence (29.715 ms motion gap),
and `cd.filedlg` has no replay. Workload equivalence remains unproved for all
79 clean checks. No hardware outlier or producer latency is declared fixed
from these host results. The continuation section in the report has all 79
per-check rows, exact commands, remaining causes and outside-sandbox reruns.
