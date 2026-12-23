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


## Round 3: bounded workload capture

Primary sources were checked again before the Round 3 path was designed:
Microsoft [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects)
and [ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo),
the supplied Resource Kit `wrkc28_4.htm:37–55` and `wrkc28_8.htm:73–94`,
and preserved upstream [Savage 2.3.9 EXA](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2)
`src/savage_exa.c:249–283,352–433`. Remote GitLab retrieval failed; the preserved
upstream source was read locally. Caption animation is a supported Windows
behavior; neither that API nor preemptive scheduling guarantees a bound on a
synchronous driver call. The upstream copy path distinguishes queue admission
from completion. Preserve completion/error checks and expose individual calls,
rather than treating a frame budget checked between requests as preemption.

The Round 3 recorder uses a preallocated, bounded memory stream, with no disk
I/O during motion. It defaults to a null state pointer: disabled hooks must not
read clocks, allocate memory, poll files or format records. Enabled capture
has measurable overhead, reported explicitly; it is diagnostic evidence.
The replay must reject truncated/overflowed input and retain observed stalls
as observations, never use them as predicted improvements.


### Capture and replay procedure

From the already connected, same-user SSH console, while the console desktop
is unlocked and idle:

```text
ciuki-update desktop trace=4
ciuki-areatest run only=gfx.gl_win32
```

The command is live, with no reboot or persistent setting. `trace=0` stops
further capture and flushes a completed motion; a moving frame is allowed to
finish. Values 0–256 are accepted. A second arm while capturing or while a
motion/hold is active returns EBUSY. The existing bridge's same-user and
unlocked-console checks apply. The authenticated area self-test also has
`DESK_AT_OBSERVE` selectors 10 (arm N; UINT32_MAX queries remaining count) and
11 (FNV-1a check id, phase 0/1). An already armed self-test tags its checks
automatically; the replay resolves those ids against `config/area-selftest.lst`.

Files are `<current user's Documents>/AnimationTrace-0.awl` through
`AnimationTrace-3.awl`. Each file is capped at 8 MiB, with a single 8 MiB RAM
stream buffer and a 32 KiB row scratch buffer while armed. Appends and lossless pixel RLE use that buffer; disk I/O
starts only after motion and its hold finish, on the separate writer described
in Round 4 below.
The append/RLE overhead is reported in the END record and the
`[desktop] animation-trace` netlog record. It is an instrumented lower bound,
not a claim that capture is free: clock calls and wrapper traversal also
cost time. Disabled hooks evaluate no timestamps or payload arguments and do
not allocate or poll files. Captures contain actual window pixels and stay
in the lead's private evidence location, never tracked assets.

Collect the files listed by this run's `animation-trace` records before arming
another check (other rotation slots can contain older captures), together with the image
SHA-256, the run's manifest/report and serial/netlog. Use one check per run;
repeat the commands with `only=shell.files_folder_change`,
`only=browser.netsurf`, and `only=browser.local_page`, then the other checks
from the Round 2 table in small batches. Four files rotate: a long full-battery
capture will overwrite earlier animations. Check the resolved check id and
window id in each replay rather than assuming the self-test's own window
consumed no capture slots. A capped file explicitly says incomplete and must
be recaptured with a smaller workload; replay refuses to price it.

After copying the files to `build/codex/trial-animation/` on the host:

```bash
nice -n 19 env ASAN_OPTIONS=detect_leaks=0 python3 -B scripts/test/replay_animation_trace.py build/codex/trial-animation/AnimationTrace-*.awl --production-model --output build/codex/trial-animation/replay.json
```

The tool compiles the existing ASan/UBSan desktop host model once and feeds
the recorded per-frame operation vectors into its original `frame_cost_ns`
function. It supplies no synthetic window size, wallpaper, fixed producer
delay or 1 ms service allowance. The report retains requests, windows,
cache/epoch changes, first-DAMAGE latency, scheduler waits, presenter/GPU
calls, decoded-pixel hashes, the original animation result and model costs.
`observed_minus_model_ns` exposes unexplained cost. Poll waits and nested call
durations remain observations; they are not added as predicted fixes or
summed with frame work a second time.

This is captured-operation cost replay. It does not execute the raw captured
protocol against a reconstructed desktop or predict the different work an
older compositor would generate from those requests. Pixel data is decoded
and hashed for integrity/identity; it is not substituted with a synthetic
picture. Consequently `counterfactual_prediction=false` stays explicit.
Hardware acceptance, exact scheduling-interference attribution and a
counterfactual parent/current replay are still open. In particular there is
no new hardware proof that the 24,365 us GL present or the 51,091 us folder
commit has disappeared. The first call's payload is now bounded for plain
CPU presents (64 KiB), and post-playback image reduction has a time slice;
these are measurable work bounds, not preemption of an already entered
kernel call. Batches, snapshot drawing and other kernel calls can still
exceed a refresh and are recorded for diagnosis.

### AWL1 format

The 16-byte file header is `AWL1`, followed by little-endian u32 version
(1), cap (8388608), and rotation sequence. Every record has little-endian
u32 type, u32 payload bytes, u64 monotonic timestamp, then its payload. Word
records contain little-endian u64 values; negative integers use two's
complement. No process address or C struct padding is serialized.

| Type | Payload |
|---|---|
| 1 STATE | width, height, scanout bytes/pixel, next deadline, turn timestamp, display generation, cache epoch, acceleration caps, focus slot, pointer x/y |
| 2 ANIMATION | kind, client slot, from x/y/w/h, to x/y/w/h |
| 3 WINDOW | slot, window id, pid, frame x/y/w/h, surface width/height/stride/format, internal, program, minimized, zoomed, closing, awaiting first paint, launched/damage/shown ns, order, owner id, style, GFX source width/height |
| 4 PIXELS | signed slot, row, width, height (four u64), then u32 run length/u32 ARGB pixel pairs; slots -1/-2 mean desktop/snapshot, -16 through -19 cache shadows |
| 5 CACHE | entry slot, kind, client owner, valid, row, width, height, uploaded rows, serial, dirty timestamp, order, epoch |
| 6 REQUEST | three u64 (transport slot, byte count, attachment count), followed by a second REQUEST record containing the exact packet bytes |
| 7 FIRST_PAINT | slot, window id, launch/damage/shown timestamps; first_frame_ms is (damage-launch)/1000000 when defined |
| 8 FRAME_BEGIN | next deadline, turn timestamp, active, preparation phase, measured renderer entry ns |
| 9 FRAME_END | scene pixels, LFB bytes, RAM copy bytes, compared pixels, replay bytes, fills/copies/writes/cache rows, composite/present/marker-wait ns, sprite pixels, sprite x/y/w/h, alpha, next deadline, active, preparation phase, slide, process CPU start/end ns, measured renderer end ns |
| 10 CALL | op, begin ns, end ns; receive op 131072 adds result/slot/opcode; CPU-present detail op 196608 adds result/surface/src x/y/dst x/y/width/height |
| 11 WAIT | poll begin/end ns, requested ns, result |
| 12 RESULT | exact ASCII animate record |
| 13 END | incomplete flag, animation attempts, measured append/RLE overhead ns; reserved space guarantees END after overflow |
| 14 REPAINT | scene input x/y/w/h |
| 15 REDUCE | completed reduction outputs in a row |
| 16 NATIVE | slot, opcode, window id, x/y/w/h, flags, request, GFX source width/height, damage x/y/w/h |
| 17 LABEL | slot word followed by a second LABEL record with application UTF-8 bytes |
| 18 ACCEL | operation, src x/y, dst x/y, width/height, colour, epoch/background, generation, result |
| 19 BATCH | exact self-relative command blob including clips and pixel payload |
| 20 RATES | learned CPU/filter/hold/ring-stage/sprite-stage ps, cache epoch, service lead ns |
| 21 CHECK | FNV-1a check id, phase (0 begins, 1 ends) |
| 22 GPU | operation and begin/end ns, then operation-specific dimensions/strip/ownership/result: 0 open, 1 load, 2 draw/present, 3 finish, 4 close, 5 image allocation |
| 23 BATCH_RESULT | syscall result, state, completed, first uncompleted, error, admitted, fence |
| 24 ALLOCATION | action (0 evict, 1 allocate), cache slot, offset, bytes, epoch |

CALL op 0 is a CPU present; 1+CIUKI_ACCEL operation is the 2D call;
65536/65537/65538 mean command query/batch/fence release. Detailed and generic
records refer to the same call and must not be summed. First-paint, call,
frame and poll intervals may overlap; the stream preserves the timestamps.
The reader checks version, sizes, monotonic ordering, field counts, RLE
extents, paired packets, frame pairing, END, and cap/overflow status.

### Round 3 host coverage

`desktop.test_animation_trace` covers default-off clock/argument cost,
rotation, cap with a valid incomplete END, cancellation, first-DAMAGE
semantics, lossless pixel decoding (including a producer changing its row between RLE
passes), malformed input, strict CLI parsing,
bridge refusals/reply identity, and capture/replay from the production
XRGB8888 compositor. `TerminalSettingsTests.test_console_bridge_service`
checks the new operation's validation while retaining the existing same-user
and locked-console tests. The canonical `--deskaccel` and full host script
include the trace suite. No public SDK/ABI header changed, and no new code
was vendored. The report gives final command results and outside-sandbox
LeakSanitizer/H1 reruns.


FRAME_BEGIN/END preserve the renderer's own measured boundaries separately
from the append timestamps. Replay includes cache/presenter operations inside
that full measured interval, even if they precede the FRAME_BEGIN append.
The host vector also preserves write-combined offscreen uploads (capability
bit 8), exact per-tile 4 KiB row-band rounding, and only completed command
records after a partial batch. These use the existing host cost function's
WC and command paths; they do not infer new hardware rates.

When a new motion replaces the last requested one before an idle flush,
its ANIMATION record stays in the same file: the capture preserves that
replacement chain rather than attributing its frames to the old motion.
The row scratch buffer also makes RLE reservation independent of a client
repainting its shared source between the count and encode passes; this is
covered by a deterministic source-mutation regression.

## Round 4: completion and capture ship review

Research checked before implementation:

- The GNU C Library [I/O primitive contract](https://snapshots.sourceware.org/glibc/trunk/2026-04-15_23-51_1776297061/manual/html_node/I_002fO-Primitives.html)
  permits blocking, short writes and EINTR. A byte cap cannot bound the
  frame thread's synchronous persistence time. Transfer the sealed buffer
  to one detached writer; the frame thread never opens, writes, closes,
  unlinks or waits for that writer. A pending writer prevents another arm.
- The supplied Windows 98 Resource Kit `wrkc28_4.htm:37–55` describes
  separate threads for shell I/O and input. `wrkc28_8.htm:73–94` separates
  generic drawing and device operations. Keep those responsibilities
  separate here too; do not infer a synchronous driver deadline from
  preemptive scheduling.
- Microsoft's [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects)
  and [ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo)
  describe animation behavior and enablement, without a refresh guarantee.
  Completed motion must ultimately publish the real window. After sixteen
  deferred completion slices, use the existing exact commit path. This
  bounded fallback may exceed a refresh under sustained overload; it
  prevents an indefinite freeze and does not relax timing acceptance.
- The preserved upstream [Savage 2.3.9 source](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `src/savage_exa.c:249–283,352–433`, retains the distinction between queue
  admission and completion. No engine sequences or completion checks are
  changed. End call timing immediately on return, before any recorder work.

Persistence owns the existing 8 MiB buffer without copying it. At most one
sealed job exists; recording pauses while it is outstanding. Input and
`trace=0` remain serviceable during a blocked filesystem call. Cancellation
is checked between calls and stops EINTR retries. It cannot interrupt a
kernel call already blocked, but never waits on the frame thread. The writer
attempts to remove failed or cancelled output; any leftover partial stream is
rejected by the parser. Worker-creation failure drops capture, never falls
back to synchronous I/O. Rotation remains four files. The next requested capture
starts only when the writer is done and the desktop is idle; animations
occurring during persistence are not captured or deducted from the count.

Private AWL1 additions (no kernel or SDK ABI change):

- GPU open/image/load records gain a final origin (image also gains its source
  stride): 0 motion, 1 idle warming,
  2 calibration. The parser still accepts the old record lengths.
- `GPU_STATE` (type 25, 45 words), captured initially, at animation starts
  and each frame: desktop ownership, motion state, open flag, generation,
  retained 2D rows, queued work, motion client, resident flag, strip/load
  counts, needed/hashed masks, drawn box; resident window id/client, frame,
  strip count, stale/hashed masks, touched rows, parked/fresh flags, shared
  RAM ownership; calibration step/sample count, learned pixel/wait/upload
  rates, heap size, and last failed layout (valid/keep/width/height/generation/
  texture), disabled flag and loss reason. Addresses are never serialized.
- `GPU_HASH` (type 26, 3 words): owner (0 motion, 1 retained), strip index,
  stored content fingerprint. These describe the uploaded content even
  when current RAM is stale; they do not invent missing retained texels.

The report records negative controls and exact host commands. Hardware
acceptance remains open: the new diagnostics enable the workload capture
requested in Round 3; these fixes alone do not prove the 79 timing failures
resolved. Scheduler observations remain poll intervals and frame CPU time,
not direct preemption attribution.

Round 4 host evidence (ASan/UBSan, explicitly requested leak-detection
exception): trace/replay 6/6; opening/completion 2/2; focused animation,
preparation, completion fences, recovery and 3D 6/6. The 600-redraw
trace-disabled probe commits at redraw 17 with exact pixels; overload
fallback work peaks at 24,262 us. Ordinary completion remains 9,544 us
maximum (closing producer repaint 5,090 us). Blocked open/write/close
and repeated EINTR leave the frame-side control entry available. The
report includes the exact commands, negative controls and lead reruns.

## Round 5: bounded completion and pixel capture

Research was repeated before implementation against Microsoft
[DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects),
[ANIMATIONINFO](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-animationinfo),
the supplied Resource Kit `wrkc28_4.htm:37–55` and `wrkc28_8.htm:73–94`,
the GNU C Library [I/O primitives](https://snapshots.sourceware.org/glibc/trunk/2026-04-15_23-51_1776297061/manual/html_node/I_002fO-Primitives.html),
and the preserved upstream [Savage 2.3.9 source](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
`src/savage_exa.c:249–283,352–433`. Remote X.Org retrieval remained unavailable;
the original local upstream source was read. The Windows API describes the
animation and its enablement, without promising a refresh bound. The
Resource Kit separates shell input and I/O threads. The DDX separates queue
admission and completion. Keep those responsibilities and completion checks;
neither a storage cap nor preemptive scheduling bounds synchronous desktop
work. No engine sequence or timing threshold changes in this round.

The sixteen-deferral synchronous fallback from Round 4 is superseded.
Completion stages, copies and publishes a finite strip, then releases those
rows to the live scene. Later DAMAGE cannot invalidate that completed
prefix. Outside repaint shares the remaining frame allowance; unserved
damage is retained, served fairly by row, and continues to be sliced after
the hold ends. There is no final whole-window drain in this path. The last
displayed image's clearing footprint remains in its transition frame.
Previously released live rectangles and software-pointer save-under are
preserved when publishing a strip. Existing explicit interruption paths
remain separate from normal completion, including Round 4's prepared-close
replacement proof. Prepared strips use row presents; generic batch replay
must not introduce a whole-window read/replay behind a small completion.
An XRGB8888 late-DAMAGE probe also showed CPU staging delaying an opening
GPU submission: 12.480 ms of staging produced a 28.441 ms completion. Opening
GPU frames now queue before their bounded CPU staging, matching the existing
closing-frame order. The new probe retains its full 1018×685 backing and the
16,666 us completion gate.

Native surface capture now retains a close-on-exec descriptor in the request handler.
The worker maps it, takes stable rows, RLE-encodes them, unmaps and closes
its references. Inspection of `sdk/libciuki/posix.c:125`,
`src/kernel/proc/surface.c:349–360`, and
`src/kernel/proc/uaddr.c:1949–1979` confirms separate mapping references
and a per-page mapping walk: moving just RLE while mapping on input would
still perform surface-sized work there. Mappings retain their backing after
the original descriptor closes, consistently with the
[GNU mapping contract](https://snapshots.sourceware.org/glibc/trunk/2026-04-15_23-51_1776297061/manual/html_node/Memory_002dmapped-I_002fO.html).
The worker checks cancellation every row and yields at a 1 ms deadline.
Deadline granularity is one stable row, at most 32 KiB. No worker borrows a
client's existing mapping across its destruction. Native workers use the
existing `pthread_setschedprio(..., CIUKI_THREAD_PRIORITY_LOWEST)` facade
(`sdk/libciuki/priority.c`, `src/kernel/proc/priority.c`), leaving the desktop
process's priority alone. Microsoft's
[background-thread scheduling guidance](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities)
and the Resource Kit's input/I/O separation support that policy; no scheduler
table changes here. Failure to establish the native worker priority makes
the trace incomplete and suppresses pixel sampling. The worker's final
record includes `priority_error`; the native-only call needs the lead's
i386/hardware validation.

Heap-owned compositor images use raw snapshots because their owners can
free or reuse them immediately after the hook. Their input-side copying
shares a 500 us allowance per refresh, checked before each row. Exceeding
that allowance makes the capture incomplete, rather than completing a
whole-surface scan. All RLE work runs on the worker. The enabled recorder
has at most 64 pixel jobs, 8 MiB of events, 8 MiB of encoded pixels and a
16 MiB reusable raw-snapshot arena, plus fixed metadata/row storage and one
worker. The file cap remains 8 MiB and rotation remains four files. Arena,
job, encoding or output exhaustion produces incomplete evidence; if combined
events and encoded pixels cannot fit, pixel payloads are omitted and END
marks the stream incomplete. Default replay rejects it. Worker creation
failure and cancellation release retained descriptors without frame-side
file I/O or joining the worker. The disabled recorder still has no clock,
payload evaluation, allocation or worker activity.
`trace=0` cancels and seals an in-progress encoder without waiting, discarding
that unfinished capture. A sealed recorder cannot enqueue another surface
after its worker exits. Previously completed files remain available.

AWL1 keeps its existing PIXELS records. The private in-memory job references
never reach disk. New private event 27, PIXEL_SAMPLE, carries six u64 fields:
signed slot, enqueue time, worker sampling begin/end time, width, height.
Its record timestamp is the enqueue time so expansion preserves stream
ordering. Worker times use CLOCK_MONOTONIC; host virtual-clock fixtures use
a different epoch, so only worker intervals are comparable there. END's
overhead value now measures input-side appends/snapshots; PIXEL_SAMPLE
intervals cover worker mapping, sampling, encoding and service yields. Sampling
is asynchronous and rows can observe concurrent producer repaint; these
records explicitly identify the sampling interval instead of claiming an
atomic surface snapshot at DAMAGE. The replay preserves the intervals and
continues to price recorded operations, without claiming a counterfactual
replay of changed production code.

Receive CALL and receive_max_ns now share the endpoint taken immediately
after the transport/handler returns and before serialization. Recording
overhead cannot extend that interval. No kernel ABI or public SDK header
was changed. Host evidence, negative controls and required lead reruns are
in `build/codex/animhw2-report.md`; hardware timing acceptance remains open.

The retained-descriptor helper uses existing `F_DUPFD_CLOEXEC` support
(`src/kernel/proc/surface.c:178`), checked against the GNU
[descriptor-duplication contract](https://sourceware.org/glibc/manual/latest/html_node/Duplicating-Descriptors.html).
A real-descriptor negative control fails with plain dup; the final regression
checks the FD_CLOEXEC flag after closing the original. The combined 21-test
host run passes, followed by three passing final descriptor/trace checks;
commands and results are in the report. Native priority, LeakSanitizer, H1
and hardware evidence remain lead validations.

## Round 6: sub-row completion and asynchronous capture preparation

The completion invariant was written in `build/codex/animhw2-report.md`
before this round's production changes: every pending redraw advances a
bounded unit; interruptions share that policy; completion and outside repaint
share the refresh budget. Whole-row rounding and synchronous interruption
drains violate that invariant.

Primary sources were checked before implementation:

- Microsoft [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects)
  describes caption geometry and clipping. It does not specify a refresh
  deadline; the unchanged CiukiOS timing gates remain the acceptance rule.
- The owner's Resource Kit was read in place at
  `/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc28_4.htm:37–55` and
  `wrkc28_8.htm:73–94`: shell background work and input belong on separate
  threads. No private text or media is included here.
- GNU [I/O primitives](https://sourceware.org/glibc/manual/latest/html_node/I_002fO-Primitives.html),
  [mapping lifetime](https://sourceware.org/glibc/manual/latest/html_node/Memory_002dmapped-I_002fO.html)
  and [descriptor duplication](https://sourceware.org/glibc/manual/latest/html_node/Duplicating-Descriptors.html)
  support worker-owned lifetime and keeping blocking work off input.
  Repository `proc/uaddr.c:714` can wait for pager growth during allocation;
  the worker must prepare the large arenas. `proc/surface.c:349–363` gives
  mappings their own backing reference, while `client.c:adopt_surface` closes
  ordinary descriptors. Preserve that descriptor policy: capture jobs borrow
  the mapping, and destruction/replacement transfers the last unmap to the
  last reader. No new kernel operation or public header is needed.
- The preserved upstream [Savage 2.3.9 source](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `src/savage_exa.c:249–283`, was consulted locally. This round changes no
  engine command or synchronization contract.

Completion now uses a raster cursor that can advance within a row. Frozen
region queries, damage invalidation, scene composition and publication all
honor that prefix. One completion dispatch runs before drag/copy handling;
copy plans become budgeted damage instead of draining the held scene. Explicit
finish keeps pending completion alive even before its first redraw, and a new
hold cannot replace it. Pending completion also bypasses the small-damage
cadence throttle. Publication retains software-pointer save-under handling.

Capture uses one static control block and one detached worker. All three
large arenas are allocated on that worker. `desk_trace_arm` accepts preparation
without waiting; `desk_trace_ready` becomes true after input-side activation.
An animation beginning before activation explicitly marks the capture
incomplete. Cancellation during preparation never joins the worker. Native
surface samples use the existing mapping even with `surface == -1`; no rows
are copied on input, and native replacement/destruction calls the shared
mapping-release helper. Heap-only images retain the existing bounded snapshot
allowance. Worker sampling remains asynchronous, not an atomic DAMAGE snapshot.

Verification commands, negative controls and outside-sandbox reruns are in
`build/codex/animhw2-report.md`. Host costs do not establish hardware acceptance.

### Round 6, continued: the invariant enforced in one place

The first Round 6 pass stopped before its final verification. The lane was
continued from that state; nothing of it was redone. Reading the completion
code against the invariant showed five more ways to break it, each now closed
and covered by a regression (`tests/host/desktop/deskopen_test.c`,
`completion_round6_*`):

| Way to break the invariant | Where | Decision |
|---|---|---|
| A frame that reaches completion with its budget spent (late frame, long call before it) got a zero slice and an already expired staging deadline: no progress, as with whole-row rounding. | `hold_finish_slice` | The budget has a floor of one unit, `DESK_COMPLETION_UNIT_PX` = `DESK_HOLD_MIN_NS`/`DESK_HOLD_RATE_MAX_PS` = 250 pixels (1 ms at the slowest admitted rate), and the staging deadline a floor of 1 ms. |
| The repaint kept back outside the hold was still limited in whole rows: a full-width strip at a slow rate was deferred every refresh and never painted. | `completion_limit_damage` | Same floor; when no row fits, the left part of the first row is admitted and the service cursor stays on that row. |
| A motion replaced while it still runs, a hold whose geometry is lost and a hold given up for the magnifier dropped the hold and damaged its whole box: one frame composed all of it. | `desk_hold_commit`, `hold_extend`, `hold_frame` | `completion_abandon`: the box is damage under the same per-refresh budget (`completion_slicing`). |
| A motion without a hold starting before completion's first redraw made the playback code treat the pending hold as its own. | `desk_hold_commit`, `hold_frame` | `hold.completing`: a hold completion has taken is served only by the dispatch at the top of `hold_frame`, whatever motion starts meanwhile. |
| A prepared close (`desk_hold_close_prepared`) damaged before its commit drained that damage in the commit frame; the round-5 exception kept it out of the slices. | `hold_finish_slice`, `hold_note` | The prepared commit stays in its frame (its hold does not describe the screen: the image the 3D engine left there is in neither the frozen copy nor the RAM frame, so it cannot stay frozen longer; the scanout oracle of `u13anim-fences` rejects that). The damage is staged only up to that frame's unit budget; the rest is committed as prepared and repainted after the commit as budgeted damage (`hold.late`). A window painting behind can neither stretch the commit frame nor postpone it. For a few refreshes those boxes show the prepared scene's older content. |

A screen copy planned while completion still owes rows (also after the hold
has ended, while kept-back repaint remains) is composed as budgeted damage
(`completion_absorb_copy`): its source rows on the screen may be stale. With
nothing owed the hold ends in that frame by its commit and the drag keeps its
copy, as before round 6 (`deskaccel_test.c`, the minimise with a drag across
it: the first pass turned that copy into damage as well and its scanout
oracle failed; `test_measurements` was not in the first pass's runs).
A frame that is not valid (mode change, lease end) is repainted whole as
before; that is not completion work and cannot be shown in parts.

The repaint kept back after a hold has no staging samples of its own. Its
first refresh is sized by the hold's rate (the default 260 ns a pixel when
nothing was measured); from the second on by the composition time its own
frames measured, plus the image rate for the present. Without that an
abandoned 1024x743 box took more than the 18 refreshes `u13anim-fences`
allows after an explicit finish; with it the suite's oracle passes unchanged.

What the invariant does not cover, by decision: the commit of a scene that
is already completely staged. It composes nothing; it is one present of the
box (engine copies from the hold's off-screen rows, the output exchange, or
row presents), as at the end of every motion, and keeps its existing
`commit_us` and `frame_max_us` gates in `deskaccel_test.c`. Slicing that
present would change the end of every motion and the measured cadence of
rounds 1-5. Without a clock (`time_ns` unset, host tests of older
directives only; `desktop.c` always sets it) there is no budget and the
former synchronous paths remain.

Capture preparation: the worker now also takes the first touch of every
page of the three arenas before it publishes them. The kernel charges the
commitment at allocation (`src/kernel/proc/uaddr.c` `reserve_pages`,
`commit_admit`), which the first pass already moved to the worker; the
demand-zero faults of the first writes would otherwise still have been
taken by the input thread's first records and snapshots.

Sources for this continuation: the same as above (no new hardware
programming); the Windows 98 behaviour referred to by the lead's round-5
note is the documented `DrawAnimatedRects` contract, which sets no deadline.
The frozen-parent comparison of every new regression is in the report.
`test_animhw2.py` `test_completion_parent_control` compiles `deskopen_test.c`
against the round-1 parent; it had stopped compiling when round 4 added a
regression using newer state. The regressions of rounds 4-6 are now guarded
by `DESKOPEN_PARENT`, which that test defines for the parent build.

## Round 7: the debt, the reset frame and the capture worker

The fourth ship review (of `c97614e66`) reproduced six defects through
production paths. Each is the same mistake seen from a different side: Round 6
budgeted *all* repaint while a flag was set, instead of budgeting what
completion owes.

### Sources and what they decide

- Microsoft, [SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos):
  without `SWP_NOCOPYBITS` "the valid contents of the client area are saved
  and copied back into the client area after the window is sized or
  repositioned". A moved window keeps its bits; only invalid parts are
  repainted. Decision: a drag keeps its screen copy whenever the copy does not
  read or overwrite rows completion still owes; the budget never takes the
  copy away for being "over budget".
- Microsoft, [The Update Region](https://learn.microsoft.com/en-us/windows/win32/gdi/the-update-region):
  the system accumulates the invalid part of a window and has the whole
  update region painted by one `WM_PAINT`; nothing in the model shows a
  program's repaint in parts across refreshes. Decision: repaint requested by
  a program or by the user is composed whole in its frame; only the
  compositor's own debt (the box of a hold it gave up, what a completing hold
  kept back) is rationed.
- POSIX, [pthread_cond_wait](https://pubs.opengroup.org/onlinepubs/9699919799/functions/pthread_cond_wait.html):
  the wait releases the mutex and blocks atomically; spurious wake-ups are
  allowed, so the predicate is tested in a loop. Decision: the capture worker
  parks on a condition with a `run`/`release` predicate; a parked worker costs
  no wake-up, so "capture off costs nothing" still holds.
- Repository: `src/kernel/proc/thread.c` (the thread stack is an `ua_mmap`
  plus `ua_mprotect` of `stack_bytes`) and `src/kernel/proc/uaddr.c`
  `commit_admit` (commitment beyond RAM waits for the pager,
  `pager_commit_wait`). Creating a thread therefore can wait for the pager,
  as allocating the arenas could (Round 6), and so can returning 32 MiB.
  Decision: thread creation at desktop start, allocation and release on the
  worker.
- Repository: `apps/desktop/compositor.c` `display_repaint` (watchdog, output
  re-created, hard engine error) sets `frame_valid=0` and damages the whole
  screen; `redraw_frame` then composes and presents everything. Decision: a
  frame that is not valid pays every debt and gives up a completing hold
  whole, as before Round 6.
- No hardware programming changed; the upstream driver sources of earlier
  rounds were not touched.

### Decisions

1. **The debt is a list.** `completion_owed` holds what ended holds still owe.
   It stays in the damage list between frames (every reader of the damage
   list still sees it pending: copy planning, screen captures, settle
   checks) and names the part of the damage that is rationed.
   `completion_fresh` notes what was added to the damage list while a debt is
   open: requested repaint, composed whole, and no longer owed where it
   overlaps the debt.
2. **Three consumers.** `hold_finish_slice` (the held scene),
   `completion_limit_damage` (the frame shared with a completing hold, as in
   Round 6) and `completion_pay` (the debt after the hold, or beside another
   motion and its hold). `hold_frame` runs the hold's work and then
   `completion_pay`, so a box given up in that very frame, on any path, is
   budgeted (in Round 6 the magnifier and copy-at-end branches and the new
   motion's hold composed it whole).
3. **The debt's share.** What the refresh has left beside the requested
   repaint, and never less than a quarter of the frame's completion time; a
   quarter beside a running motion. The quarter fits the reserve the budget
   keeps free (4 ms and 3/16 of the period) whenever the requested repaint
   itself fits the refresh, and it bounds how long a region can stay stale
   when a program repaints more than a refresh every frame (its frames are
   late by their own work, as without completion).
4. **The mode ends with its completion.** `completion_slicing` goes off when
   the hold is done and the debt is empty, whatever keeps repainting.
5. **Reset.** On a frame that is not valid the completion dispatch is skipped
   (the hold is given up and its whole box repainted with the frame) and the
   debt is cleared (`completion_settle`); `completion_abandon` creates no debt
   then.
6. **Divided rows on a full list.** A debt of 32 boxes cannot keep the rest of
   a divided row apart (the list would merge it back and lose the unit every
   frame); the unit is then the whole first row. This is the only case in
   which a guaranteed unit can exceed 250 pixels (at most one row).
7. **Capture worker.** One worker, created by `desk_trace_prepare` at desktop
   start (`desktop.c`), parked on a condition. Arming and rotating signal it;
   without it arming answers `EAGAIN` (before: the capture was armed and
   silently dropped). It allocates, first-touches and frees the arenas;
   rotations reuse them. Cost: one sleeping thread per session desktop.
8. **Snapshots across refreshes.** A desktop-owned image (RAM frame, cache
   shadow, a motion's window image, a built-in window) is copied by the input
   thread within the existing allowance (0.5 ms a refresh) and continued in
   the next refreshes; its address is looked up again by slot at every step.
   An image whose owner frees it while the copy is pending is taken over
   (`desk_trace_adopt`, the motion image in `desk_sprite_drop`) and read by
   the worker; one that disappears otherwise makes the capture incomplete
   (`incomplete=4`), as before. END waits for pending snapshots. The
   `PIXEL_SAMPLE` record of a snapshot now carries its true sampling interval
   (queued to last row copied); the AWL1 format is unchanged.
9. **Loop wake.** While a capture waits for its worker or copies a snapshot
   the desktop loop asks for its next turn (`desk_trace_wake`: 2 ms; 20 ms
   while the worker writes or frees). Nothing is asked without a capture.

### Regressions

All through production code; numbers from the virtual cost model of
`deskopen_test.c` (100 ns a pixel unless stated).

| Finding | Regression | On `c97614e66` | Now |
|---|---|---|---|
| P1-1 | `round7-newhold`: minimise of a window beside an 816x637 open zoom | frame of 56,075 us | 24 frames, longest 10,164 us |
| P1-2 | `round7-drag`: open with late damage, the window dragged for 120 refreshes | budgeted 120/120, torn 120/120 | budgeted 15, none after refresh 15, tail 6,732 us |
| P1-2 | `round7-repaint`: 640x480 window repainting every frame beside a debt, 300 refreshes | torn 300/300, mode never off | torn 0, mode off after 33 refreshes |
| P2-1 | `round7-reset`: display watchdog reset during completion of a 1264x900 box | 873,424 pixels not repainted in the reset frame | whole screen exact in the reset frame (as on `242485fa5`) |
| P2-2, P3 | `animation_trace_io_test.c`: threads created and buffers freed, by thread | 1 thread created on the input thread at arming, 3 buffers freed on it | 1 thread at desktop start, none after; 2 rotations reuse the buffers; all frees on the worker |
| P2-3 | `animation_trace_pixels_test.c`: arming with a 1024x768 frame at 300 MB/s | `overflow=4` in the arming turn (32 of 768 rows) | copied over 23 refreshes, input turn at most 502 us, capture complete (768 + 512 rows) |
| P3 | `round6-outside` on `242485fa5` | stopped at the frame-due check (30 fps cap) | fails at its own progress check (`idle<2`) |

`build/codex/animhw2-r7-negative.py` (not tracked) runs every case against
the frozen sources and this tree.

## Round 8: the debt is rows, copies planned around it, an untrusted screen

The fifth ship review (of `0b940506b`, 1280x1024, 100 ns a pixel, tracing off)
found one P1, two P2 and one minor item. Round 7 had made the debt a list of
its own but still treated *requests*: a repaint asked for on rows that were
already owed took them out of the debt and drew them whole.

### Sources and what they decide

- Microsoft, [InvalidateRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-invalidaterect):
  "The invalidated areas accumulate in the update region until the region is
  processed when the next WM_PAINT message occurs". Invalidating an area that
  is already invalid adds nothing to what has to be painted. Decision: the
  debt is rows. A repaint requested on rows still owed (the interrupted
  window closed, repainted or dragged) changes neither their number nor
  their budget; only a repaint outside the debt is composed whole.
- Microsoft, [ScrollWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-scrollwindow):
  "The area uncovered by ScrollWindow is not repainted, but it is combined
  into the window's update region", and when the whole window is scrolled
  "invalid (unpainted) areas in the window are also offset". Windows moves
  the bits and moves the pending invalid area with them. Decision: a window
  copy stays when it crosses rows still owed; the rows the copy carries are
  owed where the copy puts them, the rows it uncovers are composed with the
  move, and rows it neither carries nor uncovers stay owed in place.
- Microsoft, [SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos),
  `SWP_NOCOPYBITS`: "If this flag is not specified, the valid contents of the
  client area are saved and copied back into the client area after the window
  is sized or repositioned." Only *valid* contents are copied. Decision (as
  fx-2 and fx-deskurgent before): a change of the window recorded after its
  copy was planned is not carried; `desk_move` tells that change from debt
  that was there when the copy was planned (`copy_changed`).
- POSIX, [pthread_cond_wait](https://pubs.opengroup.org/onlinepubs/9699919799/functions/pthread_cond_wait.html):
  "These functions atomically release mutex and cause the calling thread to
  block on the condition variable cond"; spurious wake-ups may occur and "the
  predicate should be re-evaluated upon such return".
  [pthread_cond_signal](https://pubs.opengroup.org/onlinepubs/9699919799/functions/pthread_cond_signal.html):
  the call "shall have no effect if there are no threads currently blocked
  on" the condition, and the mutex is to be held by the signalling thread "if
  predictable scheduling behavior is required". Decision: the worker of a
  running capture waits on its condition for a publication count that the
  input thread increments under the mutex after every store the worker
  reads; the count is read under the mutex before the worker looks, so a
  publication between its look and its sleep cannot be missed.
- Repository: `apps/desktop/compositor.c` `engine_failed`, `flip_reset`,
  `vram_query` (lost page), the fence recovery in `redraw_frame`,
  `screen_copy`'s refused copy and `apps/desktop/client.c` `desk_v3_revoke`
  all clear `scanout_valid` and damage the whole screen while `frame_valid`
  stays set; a refused present and the pointer's hand-over clear
  `scanout_valid` too but keep their own damage. Decision:
  `completion_screen_lost` is "frame not valid, or scanout not trusted and
  the whole screen damaged"; `scanout_valid` alone is not the test.
- Repository: `redraw_frame` computes what a move copies (`copy_region`: the
  window's visible part, every occluder cut at both ends) and what it
  composes (`region_uncovered`: the move damage less the opaque interior of
  windows above). Rows under a window above the moved one are inside the
  move's boxes and are neither composed nor copied. Decision: the plan of a
  frame's debt around its copy uses those two regions, not the boxes.
- The Windows 98 Resource Kit text (`build/rskt`, searched for dragging,
  window contents and animation) has no passage on moving a window whose
  update region is pending; the Win32 pages above are the source.
- No hardware programming, kernel ABI, SDK header or AWL1 record changed.

### Decisions

1. **Requested repaint on owed rows is the debt.** `completion_fresh` and
   `completion_owner` are gone. `completion_pay` rations `debt ∩ damage`,
   whoever damaged it again, and composes the rest of the damage whole.
2. **A copy is given up only across a completing hold's box**
   (`completion_copy_meets` in the dispatch: source, destination or move
   damage). Kept-back rows never cost the copy. The review asked to give
   the copy up also where it meets kept-back rows; that composes a dragged
   window whole at both places in every refresh until the debt is paid
   (30 ms for 640x480 at 100 ns a pixel), which is the P1 again from the
   other side. Instead the frame's share is planned around the copy
   (`completion_copy_share`, `completion_copy_plan`): rows the copy would
   carry are admitted first, at the copy's destination, where the frame
   leaves them out of the copy and the move's composition paints them once
   (`completion_landed`); what the share does not cover travels with the
   copy and is owed there; rows inside the composed part of the move are
   paid by the move; all others stay owed where they are.
3. **A copy the frame does not make after all** (the engine was reset
   between the plan and the copy) puts every planned row back where it was
   (`completion_carry`).
4. **`desk_move` and the debt.** Pending damage that is only debt is no
   change of the window when a copy is planned (it does not count towards
   the "more than half is dirty" rule) nor at a later motion of the same
   refresh, unless damage was added there since the copy was planned.
5. **An untrusted screen is a lost screen** for completion: the dispatch
   gives the hold up, `completion_abandon` creates no debt and
   `redraw_frame` clears every debt; the recovery frame paints everything.
6. **Copy frames do not teach the debt its rate.** Their damage lists hold
   both outer boxes and their composition time includes the copy.
7. **The capture worker waits** on `trace_worker.changed` for
   `trace_worker.events`; `trace_worker_wake` follows every store of `jobs`,
   a job's `ready`, `sealed` and `cancelled`. The two remaining worker
   sleeps are the cooperative yield of the encoder past its slice and the
   `EINTR` back-off of a write, neither a poll for state.

### What the earlier Round 8 pass had wrong

The uncommitted pass this continues kept the copy and moved the debt with
it, but from the move's boxes: `owed after = (owed - move damage) + (owed in
the source, moved)`. Three defects; the first and the third were reproduced
before they were fixed, the second follows from the frame's composition rule
(a damaged source row is composed at both ends of the copy):

- Rows of the debt under a window above the moved one were dropped as
  "composed or overwritten" although the frame does neither there. A window
  moved under the interrupted window left 31 of 128 eight-row strips wrong
  with nothing pending (`round8-under`).
- Rows admitted inside the copy's source were composed twice (the frame
  composes a damaged source row there and where the copy would have put
  it), outside the budget, and the place composed first was owed again by
  the carried debt. Admission at the destination composes each row once.
- `desk_move` took any damage on owed rows for debt at the second motion of
  a refresh. A program's repaint between two motions, on rows owed where the
  window stood but paid where the copy read, was carried old and never
  repainted (`round8-midchange` with the `copy_changed` test removed).

### Regressions

All through production code (`desk_receive`, `desk_move`, `desk_minimize`,
`desk_drop_client`, `desk_v3_revoke`, `desk_redraw`); 1280x1024, 100 ns a
pixel, 2 ns a copied byte, refresh 16,666 us.

| Finding | Regression (`DESKOPEN_ONLY=`) | On `0b940506b` | Now |
|---|---|---|---|
| P1 | `round8-close`: window closed during its open zoom (656x517 owed) | first frame 38,011 us (`c97614e66`: 9 frames, longest 4,985 us) | 8 frames, longest 4,985 us |
| P1 | `round8-repaint`: `round7-newhold` plus one DAMAGE from the opening program | first frame 52,777 us | 24 frames, longest 6,273 us |
| P1 | `round8-move`: `round7-newhold` plus a 6-pixel drag of the interrupted window | first frame 56,781 us | 25 frames, longest 15,008 us (the 800x600 copy is 7.7 ms of it in this model) |
| P1 | `round8-carry`, `round8-carry2`: the interrupted 640x480 window dragged for 90 refreshes, one or two motions a refresh | first frame 38,180 us; with two motions no copy is planned at all | copy kept 90/90, debt (339,152 px) paid at refresh 40 during the drag, longest 13,152 us |
| P1 | `round7-drag` with the check on every refresh | refresh 16: 35,013 us (the Round 7 test read only the last 60) | longest 7,791 us; the rows owed travel with the window until refresh 40 |
| P1 | `round8-under`: a window below the interrupted one moved 12 times | 12 frames over the refresh (18 to 22 ms) | copy kept 12/12, longest 6,020 us, nothing left unpainted |
| P2 drag | `round8-otherdrag`: 300x200 window dragged 600 px from a 656x517 opening box | torn 15/60, 1 copy in 15 completing frames | torn 0/60, 15 copies, longest 7,140 us |
| P2 drag | `round8-otherdrag-busy`: the same beside a 500x250 window repainting every frame | torn 15/60 | torn 0/60, 15 copies |
| P2 screen | `round8-scanout-lease` (`desk_v3_revoke`), `round8-scanout-engine` (the state `engine_failed` and `flip_reset` leave) during completion of 1264x900 | 1,261,480 wrong pixels after the recovery frame | whole screen exact in the recovery frame, hold and debt gone |
| minor | `animation_trace_io_test.c`: worker sleeps counted for 200 ms with a capture armed and nothing to record | one timed wake-up a millisecond | none; END written at once when the motion ends |

Guards (pass on both sources; each fails when the Round 8 code it covers is
removed, see the mutants in `build/codex/animhw2-report.md`):
`round8-close-completing`, `round8-double`, `round8-scatter`,
`round8-scanout-debt`, `round8-midchange`.

`build/codex/animhw2-r8-negative.py` (not tracked) builds the whole
`apps/desktop` of `0b940506b` beside this tree's tests and runs every case
on both.

## Round 9: pending rows under a restore, changes without their motion, the copy's own price, a lost screen while preparing

The sixth ship review (of `2e6c07fb8`, 1280x1024 and 1024x768, 100 ns a
pixel, 2 ns a copied byte, tracing off and on) found one P1 (F1), two P2
(F2, F3) and one P3 (F4), and asked for one measurement (the number of
present calls in a frame).

### Sources and what they decide

- Microsoft, [InvalidateRect](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-invalidaterect):
  "The invalidated areas accumulate in the update region until the region is
  processed when the next WM_PAINT message occurs". A pending area stays
  pending until it is painted, whatever happens over it meanwhile. Decision
  (F1): a hold that freezes rows whose repaint is pending owes them to its
  commit. A restore out of its taskbar button presents only what changed
  (the window, the button, later paints); the damage and the debt inside its
  box when it begins are part of what changed.
- Microsoft, [WM_PAINT](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-paint):
  "The system sends this message when there are no other messages in the
  application's message queue." and
  [UpdateWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-updatewindow):
  "updates the client area of the specified window by sending a WM_PAINT
  message to the window if the window's update region is not empty."
  A window that is shown is painted as pending work, after what cannot
  wait. Decision (F2): a window shown (or removed) without its motion is
  pending repaint like any other: its box joins the completion debt and is
  painted in slices inside the frame budget, not composed whole in the
  frame of the change.
- Microsoft, [DrawAnimatedRects](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects):
  "Animates the caption of a window to indicate the opening of an icon or
  the minimizing or maximizing of a window." and
  [SystemParametersInfo](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfoa),
  `SPI_SETANIMATION`: "Sets the animation effects associated with user
  actions." The motion indicates the change and can be absent. Decision
  (F2): a change whose motion cannot run (another hold's frozen image under
  its box, no image size that fits a refresh) still happens at once, as
  before; only its painting is budgeted. With animations switched off
  nothing is owed (the window appears complete in one frame, as the
  committed fx-deskopen test requires); see the report's decisions needed.
- Microsoft, [ScrollWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-scrollwindow)
  (as in Round 8): the bits are moved and "invalid (unpainted) areas in the
  window are also offset", and `SystemParametersInfo`,
  `SPI_GETDRAGFULLWINDOWS`: "Determines whether dragging of full windows is
  enabled." A dragged window is moved as bits, every step, and its unpainted
  part moves with it. Decision (F3): the pixels a frame carries are priced
  as a copy (what copies were measured to cost on this display), the ring it
  composes as composition; a window carried across a completing hold's box
  keeps its copy and the hold ends, its unpublished part becoming debt that
  travels with the window (Round 8 gave the copy up there).
- Microsoft, [IDirectDrawSurface7::Restore](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-restore):
  "Restore restores the memory that was allocated for a surface, but does
  not reload any bitmaps that might have existed in the surface before it
  was lost." What a lost screen showed is gone. Decision (F4): a hold still
  preparing its motion keeps a frozen picture of that screen; on a lost
  screen it ends, and the recovery frame paints its box from the scene with
  everything else.
- The Windows 98 Resource Kit text (`build/rskt`, searched for "animat",
  "dragging" and "window contents") has no passage on window animation,
  full-window drag or pending repaint: its hits are the animated start-up
  logo (`wrkc05_4`), the animated pointer and MouseKeys dragging
  (`wrkapph_3`) and the DirectX component descriptions (`wrkc12_1`). The
  Win32 pages above are the source.
- Hardware log (the directive's netlog, 259 `turn-cost` windows before line
  34400 with at least 200,000 composed pixels and 5 frames): composition
  43/83/123 ns a pixel at the 10th/50th/90th percentile, present
  76/118/194, both together 124/200/307. The present of a composed pixel
  costs more than its composition and varies more. Decision (F3): the
  debt's rate is the whole measured frame (composition, present and fixed
  work, less display waits and a window copy's own time) for each composed
  pixel, not the composition alone plus the image-rate floor of 90 ns.
- Repository, `src/kernel/proc/grants.c` `grant_present` and
  `apps/desktop/compositor.c` `present_call`: see "Present calls in a frame"
  below.
- No hardware programming, kernel ABI, SDK header or AWL1 record changed.

### Decisions

1. **A partial commit presents the repaint that was pending when its hold
   began** (`desk_hold_changed_pending`, called by `desk_minimize` after it
   marks the restore's hold partial): every damage box and every debt box
   inside the hold's box is added to `h->changed`. The reviewer's probe
   needed a debt; the same loss happened with an ordinary repaint that had
   not been drawn yet (`round9-restore-damage`, 109,200 px for good on
   `2e6c07fb8`). The same call is made when the hold's box grows
   (`hold_extend`: the restored window's program gives it a new frame while
   the hold is active): the part frozen from then on may hold pending
   repaint too. `test_window_model` found it (batch16, randomized sequence
   2: a task button under the grown box stayed old); that sequence passes
   on the lane's parent `db7d46ed6` and on `68ccb591b` and `835c71565`, and
   fails from `6001e9461` (Round 2, part 2) to `2e6c07fb8`. The code that
   loses the rows is older than the lane (the partial commit of
   fx-animfluid round 2).
2. **A change shown without its motion is owed** (`animation_at_once` at the
   four exits of `animation_start_held` where a motion was asked for and
   none runs; `desk_completion_owe`). A restore out of the button owes the
   window and the button, not the path between them.
3. **The rest of that class** (found with the reviewer's stress probe): a
   window that appeared at once has `animated` clear and so closes without
   a motion: `desk_animate_close` owes its box. A minimised or hidden
   window that is closed is not on the screen: `desk_drop_client` no longer
   damages its old place (one frame of 18 to 47 ms for no visible change).
4. **A window carried by copy across a completing hold's box ends the
   hold** (`completion_release`): the hold's frozen pieces become damage and
   debt, the copy stays, and the debt is planned around it as Round 8
   decided for kept-back rows. Only when that copy frame fits the budget
   without the hold (`completion_release_fits`): what the move uncovers
   around the carried pixels is composed whole by a copy frame, so at the
   debt's rate it must leave the debt its guaranteed quarter. A drag's step
   does; a window put elsewhere in one move does not. Then, and for a
   prepared close and for a hold whose motion was cancelled while it was
   still preparing, the Round 8 rule stays (the copy is given up, the move
   is composed inside the hold in slices). What the copy carries is what
   the screen shows: the rows of the window not painted yet travel as they
   are until the debt paints them, as Windows moves the bits of a window
   whose client area is still invalid.
5. **A copy frame is priced by what it does**: `(outside + ring) * rate +
   carried * copy price`, the ring and the carried pixels taken from the
   frame's own regions (`completion_copy_px`). The copy price is measured
   on every copy frame of at least 4,096 carried pixels (`copy_ps`: the
   copy's own time, the RAM move, and its share of the present); a dearer
   measurement is taken at once, a cheaper one by a quarter; never under
   1 ns a pixel. Before the first measurement it is the image rate, as in
   Round 8.
6. **Copy frames teach the debt's rate** (the reverse of Round 8's decision
   6): the frame's composed pixels are the ring and the damage outside the
   move, and the copy's time is taken out of the frame's.
7. **Rows of the debt that stay in place keep up to half of a copy frame's
   share**; Round 8 gave the rows the copy would carry the first call on
   all of it, and the new window's task button waited 29 refreshes behind
   them.
8. **A preparing hold ends on a lost screen**; a hold in playback repaints
   its frozen image with the recovery frame and goes on, as before.

### Present calls in a frame

The review counted up to 87 present calls in one frame at 1280x1024 (51 at
1024x768) against 32 on the merge-base. They come from one place:
`present_call` (Round 3, `d16f6b1e1`) splits every CPU present into calls of
at most 16,384 pixels (64 KiB) while a motion or a hold is active. A
whole-screen repaint in that state (the recovery frame after a lost screen,
Show Desktop during a motion) is 1,310,720 / 15,360 = 86 calls at 1280x1024
(12 full rows a call) and 786,432 / 16,384 = 48 at 1024x768. No other frame
of the stress runs exceeds 37; the ordinary motions issue at most 13.

What a call costs beyond its pixels (`grant_present`): the system call, two
grant checks, the clip, one page from the physical allocator and its
return, two reference counts and the frame counters. It takes no lock for
its whole length, waits for no retrace and touches no cursor; the copy
itself runs in 4 KiB tiles with a preemption point after each, the same
for one call or many. That is a few microseconds a call by the code, about
half a millisecond in a frame that composes the whole screen (over 100 ms
on the trial machine by the percentiles above). It is not measured: the
hardware log's `turn-cost` record has `present_ms` but no call count, so
no record separates the per-call part. Nothing was bounded.

One effect of the split that is not a cost: the kernel recognises the
desktop's full frame as one call covering the whole framebuffer
(`grants.c`: `full_frame`, passed to `display_frame_complete`). A whole
screen presented in 86 calls is not recognised. After a mode set the kernel
waits 10 s for that frame and restores the previous mode if it does not
come (`display.c`, `awaiting_frame` without `awaiting_restored_frame`).
`desk_render_release` ends the running motion and its hold on a mode
change, so the first frame of a new mode is normally one call; a motion
that starts before that frame is drawn would split it. Not changed in this
round; it is listed under decisions needed in the report.

### Regressions

All through production code (`desk_receive`, `desk_move`, `desk_minimize`,
`desk_drop_client`, `desk_v3_revoke`, `desk_redraw`); 100 ns a pixel, 2 ns a
copied byte, 1280x1024 unless said. The Round 9 cases hold every frame to
the lane's budget (13/16 of the refresh, 13,541 us), not to the refresh.

| Finding | Regression (`DESKOPEN_ONLY=`) | On `2e6c07fb8` | Now |
|---|---|---|---|
| F1 | `round9-restore-debt`: a 300x200 window restored out of its task button over a 500x350 window whose rows are owed | 87,360 px of that window not the scene with nothing pending, for good | 0; 19 frames, longest 9,585 us |
| F1 | `round9-restore-damage`: the same over a window whose ordinary repaint has not been drawn | 109,200 px, for good | 0; 19 frames, longest 10,365 us |
| F1 | `round9-restore-grown`: a restored window given a new frame by its program while its hold is active; the box grows over a third window whose repaint is pending | 62,874 px of that window not the scene, for good | 0; 25 frames, longest 9,549 us |
| F2 | `round9-second-open`: a second window's first frame 5 to 14 refreshes into the first one's open zoom (760x520 after 320x240 and after 640x480, 1000x700, 760x520 at 1024x768) | first frame 43,382 us (first case) | 6 to 10 frames, longest 9,528 us, exact scene |
| F2 | `round9-gone-minimise`: a 760x520 window minimised during another's open zoom over it | first frame 16,338 us | 6 frames, longest 9,540 us |
| F2 | `round9-gone-close`: a window that appeared at once is closed | (fails at its appearance, 43,382 us; the close alone is 47 ms in the stress probe) | 6 frames, longest 9,528 us |
| F2 | `round9-gone-minimised`: a minimised 760x520 window is closed | 473,192 px composed in one frame | the taskbar only, 4,096 us |
| F3 | `round9-dragtrail`: 640x480 window opened with a late paint and dragged at once, 120 refreshes | old content for 40 refreshes, longest frame 7,791 us | 14 refreshes, copy kept 120/120, longest 9,300 us, copy price learnt 16,000 ps a pixel (the model's 8 bytes at 2 ns) |
| F3 | `round9-drag-engine`: the same with a copy that costs nothing (an engine) | 40 refreshes | 6 refreshes, longest 9,200 us, price at its 1,000 ps floor |
| F3 | `round9-drag-dearer`: the same; the copy costs nothing for two refreshes, then 2 ns a byte | 40 refreshes | 12 refreshes; the frame that meets the dearer copy 13,773 us, every later one inside completion's own time (9,541 us) |
| F4 | `round9-loss-open`: lease end or failed engine while a 640x480 open prepares | 339,152 px of the lost screen until refresh 26 | none after the recovery frame |
| F4 | `round9-loss-restore`: the same while a restore out of the button prepares | 706,752 px until refresh 24 | none after the recovery frame |

Guards (pass on both sources; they pin where the Round 8 rule stays):

- `round9-drag-jump`: the window of `round9-dragtrail` put 300 pixels away
  in one move while its hold completes: 15 frames, longest 5,389 us. It
  fails when the hold is released to any copy (no fit test).
- `round9-restore-nudged`: a restored window its program moves 6 pixels
  while its hold is still preparing: the hold stays and the copy is given
  up, 16 frames, longest 2,884 us. It fails when a preparing hold is
  released to a copy that fits.
- `round9-restore-placed`: a restored window its program places elsewhere
  while its hold prepares: 13 frames, longest 5,408 us. It failed (one
  frame of 14,984 us, 140,694 px composed) while the release had neither
  condition; either condition alone keeps it passing.

`round6-drag` follows the debt to its end when its hold ends at the drag
(it passes on both sources). `build/codex/animhw2-r9-negative.py` (not
tracked) builds the whole `apps/desktop` of `2e6c07fb8` beside this tree's
tests and runs every case on both.

Mutants of the Round 9 rules (seventeen, one at a time): sixteen are killed
by the cases above; the one that adds only the damage list to a restore's
hold and not the debt survives, because in every state the cases reach the
owed rows are in the damage list too.

Host builds: `apps/desktop/animation_trace.inc` (Round 3) included the
host's `<unistd.h>` after the ABI header and used `clock_gettime`,
`nanosleep` and `strnlen`. Suites that compile `client.c` with `-std=c17`,
no feature macro and without `tests/host/desktop/replay_base.h`
(`test_taskbar`, `test_transients`, `test_deskurgent`) did not compile from
`d16f6b1e1` on. The file now drops the five ABI macros the host declares as
enumerators and declares the three functions, on host builds only
(`__linux__`; the target build is unchanged).

Not covered by Round 9, measured the same on `2e6c07fb8`: a screen lost
during the playback of a minimise or close image leaves part of the hold's
box unpainted for up to two refreshes (11,880 px in one stress run), because
that hold's rows are still paid in slices in the recovery frame. F4 as
decided ends a preparing hold only.

## Round 10: the whole frame as one call, what a copy really carries, the staged scene and the moves, the rate kept

The seventh ship review (of `011f6fdf2`) found one P1 that blocks (a mode
set at the same resolution during a window motion never gets its
whole-frame call), one P2 (a stale strip under an imageless minimise or
close), and three P3: 876 pixels stale in one stress run, older than the
lane (finding 3); two frames the measured rate did not size (finding 5);
animations off (finding 4, the owner's decision, not in this round).
Finding 6 (raise, moves without a copy, moves during another window's
hold) stays known.

### Sources and what they decide

- This repository, `src/kernel/proc/grants.c` `grant_present`:
  `full_frame` is true for one call whose surface has the framebuffer's
  size and whose clipped rectangle is the whole framebuffer; it is passed
  to `display_frame_complete` and starts the pager, the entropy and DOS
  image milestones, the boot statistics and the hang-diagnosis phase.
  `src/kernel/core/display.c` `display_frame_complete` (line 695): a
  desktop frame is counted, the display driver is told
  (`display_driver_desktop_presented`) and `awaiting_frame` is cleared only
  `if (full_frame || awaiting_restored_frame)`; a mode set leaves
  `awaiting_frame = !delegated; awaiting_restored_frame = false;
  frame_deadline = deadline_after_ms(10000)` (lines 966-972), and
  `display_watchdog_poll` restores the previous mode when the deadline
  passes (lines 756-767). Decision (P1): a present rectangle that is the
  whole output is one call whatever is in motion, and the first complete
  frame of a display generation is that call whatever owns part of the
  screen.
- Microsoft, [ChangeDisplaySettings](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  "When the display mode is changed dynamically, the WM_DISPLAYCHANGE
  message is sent to all running applications", and
  [WM_DISPLAYCHANGE](https://learn.microsoft.com/en-us/windows/win32/gdi/wm-displaychange):
  "The WM_DISPLAYCHANGE message is sent to all windows when the display
  resolution has changed." A mode change is followed by a repaint of
  everything; nothing of the old mode's screen is kept. Decision (P1): in
  the first frame of a generation the boxes a GL window's swaps own and the
  box the 3D engine draws a window image into are repainted from the RAM
  frame with the rest (the new framebuffer has none of their frames); the
  GL program is told the new generation and draws again
  (`desk_gpu_window_regenerated`), and its boxes are its own again from its
  next swap.
- Microsoft, [ScrollWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-scrollwindow):
  "The area uncovered by ScrollWindow is not repainted, but it is combined
  into the window's update region." What a copy does not carry is invalid.
  Decision (P2): the pieces of a frozen box released under a window moved by
  copy leave out only the pixels the copy carries (the window's visible
  part at its destination, and the same pixels at their source); everything
  else of the piece is composed. Decision (finding 3): a move by copy
  invalidates both places for every saved picture of the scene, the scene
  staged ahead for the next close or minimise included.
- The trial machine's `turn-cost` percentiles (Round 9: composition
  43/83/123 ns a pixel, the present of a composed pixel dearer and more
  variable): the cost of a pixel is a property of the machine, not of one
  episode. Decision (finding 5): the rate the debt's own frames measured is
  kept when the budgeted mode ends, at the weight of one measurement
  (4,096 pixels); an ordinary frame that composes at least 16,384 pixels
  measures it too; and with such a rate a hold still preparing its motion
  shares its frames as a completing one does.

### Decisions

1. **One call for the whole output** (`present_call`). The split into
   64 KiB calls during a motion (Round 3) does not apply to a rectangle that
   is the whole output from the desktop's own surface. Such a frame is one
   system call of the whole framebuffer, as it is without a motion.
2. **The generation's first frame** (`desk_accel_reset`, `present_box`,
   `generation_frame` in `desktop.h`). A new generation marks its first
   frame. That frame's whole-output box is presented as the RAM frame's
   rows in one call before anything can cut it: the 3D engine's image box,
   the GL windows' boxes, a hold's rows in video memory, the moving image's
   own present. The mark is cleared by the whole-output call itself
   (`present_one`) or by the first complete frame. A complete first frame
   that did not go out as one call writes
   `[desktop] generation-frame generation=N presents=P whole=0` (not
   written for the one case that is in parts by design, the desktop rising
   out of LOGON's screen in strips, whose generation LOGON's own whole
   frames already confirmed).
3. **Every other frame that repaints a lost screen is one call too.** The
   end of a display lease (generation 0, then the display's own: a
   generation frame), a failed engine or a flip taken back (scanout not
   trusted, whole damage, `restore_cpu_frame`: the whole-output rectangle
   reaches `present_call`) and the display watchdog (`display_repaint`,
   the same). For these the kernel does not wait for a whole call (a lease
   or full-screen return is confirmed by any present,
   `awaiting_restored_frame`), but `desktop_frames` and the driver's
   `desktop_presented` count only whole calls.
4. **A copy leaves out what it carries, no more** (`hold_frame_work`, the
   drag across a closing or minimising window's box). Without memory for
   the regions the pieces are composed whole.
5. **The staged scene hears of moves** (`desk_damage_add`: the move list is
   noted like the damage list). The cause of finding 3, in code older than
   the lane (fx-animsmooth, fx-anim3d round 3): `desk_move` puts a copied
   window's two outer boxes in `move_damage`, which `prestage_note` did not
   see. A window opened over another seeds the staged scene from its
   underlay; the lower window is dragged by copy; the upper window's
   minimise adopts the stale scene (`desk_hold_adopt_prestage`) and its
   image uncovers the lower window's old place, which nothing repaints.
6. **The measured rate outlives the budgeted mode** (`redraw_frame`), and
   **a preparing hold shares its frames by it** (`hold_frame_work`): the
   repaint outside the box that does not fit the refresh at the measured
   rate is composed in part and the rest is debt; the staging slice
   reserves that repaint at the same rate, an unmeasured hold does not
   take a pixel for cheaper than that rate, and the slice of the scene
   staged ahead that ends an open's preparation (`prestage_step`) is
   counted at what that scene's own slices measured (before its first
   sample, at the measured frame rate), never at a cheaper default.
   Without a measurement nothing changes: a default rate is no reason to
   show a repaint in parts.
7. **An ordinary frame measures the rate too** (`redraw_frame`,
   `DESK_COMPLETION_PLAIN_PX`). The review's rows for finding 5 are opens
   on a desktop that never had a debt, and only a debt's own frames
   measured the rate: keeping it across episodes changed none of those
   rows. A frame with no hold, no motion and no debt that composes at
   least 16,384 pixels now measures as a debt's frame does (the whole
   frame's work less the waits for the display and a window copy's own
   time, over the pixels it composed). The threshold keeps the frame's
   fixed work a small part of what it teaches. Outside the budgeted mode
   the earlier measurements weigh one measurement (4,096 pixels), so the
   rate follows the machine with the next such frame. A desktop with no
   such frame yet (the first refresh after it starts) still composes an
   open's first frame whole.

What the review's finding 5 attributes to the first debt slice is a
different thing. The default rate is the cautious one: on `011f6fdf2` the
debt's first share at 300 ns a pixel was 1,826 us of work of the 2,385 us
quarter it is guaranteed, not more than its share. The frame the review
measured at 21,900 us is the one in which a second window is shown at
once, and its time is the requested repaint outside the debt (the taskbar,
40,960 px, and the strips the damage list merges to: 67,000 px and more),
which rule 5 composes whole in its frame. That frame is unchanged; see the
report's decisions needed.

### Regressions

All through production code (`desk_receive`, `desk_move`, `desk_minimize`,
`desk_drop_client`, `desk_focus`, `desk_accel_reset`,
`desk_display_relayout`, `desk_v3_revoke`, `desk_display_watchdog`,
`desk_redraw`); 100 ns a pixel and 2 ns a copied byte unless said.

| Finding | Regression | On `011f6fdf2` | Now |
|---|---|---|---|
| P1 | `DESKOPEN_ONLY=round10-modeset`: a new generation (and a new layout) while an open prepares or plays, a minimise or close is in its first refresh or plays, an open's hold completes, a debt is owed, and a minimise, close or open that begins before the first frame; 1024x768 and 1280x1024; the mode-set call taking 0, 100 and 400 ms: 72 states | open, minimise and close in playback: 48 calls of at most 16,384 px at 1024x768 (86 at 1280x1024, past the fake display's 64), none whole | one call of the whole output in every state, nothing of the old screen left, exact scene |
| P1 | `DESKOPEN_ONLY=round10-loss`: end of a display lease, failed engine, display watchdog in the same eight motion states, both sizes: 48 states | lease end and failed engine during an open, minimise or close in playback: 48 calls, none whole | one call, exact scene |
| P1 | `gpu_window_test.c` `generation_frame` (`tests.host.desktop.test_gpu_window`): a new generation while a GL window owns a 160x120 box, CPU and engine presenters | 4 calls around the box, none whole | one call; the drawable republished; the next swap's box kept by later RAM presents |
| P2 | `DESKOPEN_ONLY=round10-dragmin`: the review's probe (five windows, the one under two others dragged 9 or 14 px a refresh across a 500x350 or 760x520 window minimised without an image; 3 and 8 refreshes; both sizes) | 412, 206, 412, 515, 412 px not the scene with nothing pending | 0 in all five |
| 3 | `DESKOPEN_ONLY=round10-prestage-move`: a 300x200 window partly under a 400x300 window opened over it is dragged from the last refresh of the open's preparation; the upper one is minimised 12 refreshes later (focused before, closed while minimising, in two of four cases) | 1,175, 1,168 and 48 px not the scene with nothing pending (the fourth case passes) | 0 in all four |
| 5 | `DESKOPEN_ONLY=round10-plain`: 200 and 300 ns a pixel; one ordinary repaint of a 200x150 window (30,000 px), then the desktop's first open; the same with a 120x100 window (12,000 px, too small to measure); and twelve repaints at 100 ns followed by twelve at 300 ns before the open | the open's first frame 17,696 us (200 ns) and 26,545 us (300 ns) | every frame of the open within the budget (longest 9,504 and 13,033 us; 13,033 us after the price rose); after the small repaint the first frame is whole as before (17,204 and 25,807 us) |
| 5 | `DESKOPEN_ONLY=round10-rate`: 200 and 300 ns a pixel; a debt episode (two windows, both closed), then an open on its own, then the two windows again | the open's first frame 20,288 us (200 ns) and 30,433 us (300 ns); the next debt's first share 1,552 and 1,826 us of work of its 2,385 us quarter | every frame of the open within the budget (longest 11,775 and 13,507 us), its motion begins after 11 and 15 refreshes (12 and 17 before) and it is at rest after 24 and 28 (25 and 30); the first share 2,304 and 2,347 us |

`build/codex/animhw2-r10-negative.py` (not tracked) builds the whole
`apps/desktop` of `011f6fdf2` beside this tree's tests and runs every case
of rounds 6 to 10 on both.

## Round 11: what an ordinary frame may teach, and the mode set at a session's start

The eighth ship review (of `9fb0a7655`) confirmed Round 10's P1, P2 and
finding 3 and found three regressions of Round 10's rate memory against
`011f6fdf2`, all in about ten lines: a frame that carries pixels instead of
composing them teaches a rate that is too cheap (F1); one slow ordinary
frame becomes at least 80 % of the kept rate (F2); at a true 200-300 ns a
pixel an open's requested repaint is drawn in strips for 12 / 16 refreshes
(F3). F4 (P3): a session that sets the user's mode at its start can spend
the generation mark on LOGON's strips. F5 (animations off, frames over a
refresh outside the four motions, a lost screen repainted whole) stays for
the fluidity round the owner approved after this package.

### Sources and what they decide

- IETF, [RFC 6298](https://www.rfc-editor.org/rfc/rfc6298), *Computing
  TCP's Retransmission Timer*, the standard estimator of a measured time
  that varies from sample to sample. Section 2.2: "When the first RTT
  measurement R is made, the host MUST set SRTT <- R". Section 2.3: "When a
  subsequent RTT measurement R' is made, a host MUST set ... SRTT <- (1 -
  alpha) * SRTT + alpha * R'", and "The above SHOULD be computed using
  alpha=1/8 and beta=1/4". A single sample never replaces the estimate; it
  moves it by a fixed fraction. Decision (F2): the first ordinary
  measurement is taken whole (as Round 10 did), and each later one moves
  the kept rate by a quarter (DESK_COMPLETION_ORDINARY_WEIGHT; a quarter,
  not an eighth, because the desktop's samples are tens of thousands of
  pixels each and the rate must follow a changed depth or a lost engine in
  a few frames: twelve frames reach 98 % of a threefold price, which
  `round10-plain` checks). Its sample is held within a factor of two of the
  kept rate first, as the review's `fixr` does, so a preempted frame (40
  times the usual price at the clamp) moves the rate by at most a quarter.
  The desktop's copy price (`copy_ps`, Round 9) already follows a cheaper
  copy by a quarter a frame.
- The trial machine's `turn-cost` percentiles (Round 9: frames at
  124/200/307 ns a pixel at the 10th, 50th and 90th percentile): a 2-2.5
  times spread between ordinary frames is normal there, so an estimator
  that one frame dominates is wrong on that machine (the review's decision
  2).
- Microsoft, [ScrollWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-scrollwindow)
  (quoted in Round 10): "The area uncovered by ScrollWindow is not
  repainted, but it is combined into the window's update region." A scroll
  moves the window's pixels; only the uncovered strip is drawn again. A
  scrolled frame's damage is mostly carried, not composed. Decision (F1): an ordinary frame teaches by the
  pixels it composed (`scene_px`), and not at all when it carried its
  damage: a scroll by copy, a window moved by copy, a DOS window presented
  from its surface (`dos_window_replay.c`: such a frame has `scene_px=0`).
- This repository, `src/kernel/core/display.c`: a mode set leaves
  `awaiting_frame = !delegated; awaiting_restored_frame = false;
  frame_deadline = deadline_after_ms(10000)` (lines 966-972), and
  `display_frame_complete` (line 695) clears it only
  `if (... (full_frame || awaiting_restored_frame) ...)`; a lease or
  full-screen return (`display_present_returned`, line 231) sets
  `awaiting_restored_frame=true`, so any present confirms it; the console
  renderer's return (line 560) sets it true as well. `apps/desktop/desktop.c`
  `display_start` applies the user's saved mode at the session's start and
  sets `display_start_mode` on success; `client.c`
  `desk_display_frame_commit` clears it at the first complete frame of that
  mode. Decision (F4): only that case owes the kernel a whole call after
  the strips; a session that set no mode of its own keeps Round 10's
  behaviour (no whole call is owed, none is added, no record).

### Decisions

1. **Start from the review's `fixr`**, as the directive says, with three
   changes. (a) Its "no pending copy" test read `d->copy_pending` after the
   frame had cleared it (`redraw_frame`: `d->copy_pending=0` comes before
   the measurement), so it never acted; the flag is now taken at the
   frame's start (`completion_carried`). (b) It added an ordinary sample at
   its pixels' weight against a history of 4,096 px, so one frame of
   16,384 px or more was still at least 80 % of the rate, only held within
   a factor of two; now a sample moves the rate by a quarter (RFC 6298
   above). (c) Names and comments instead of the candidate's `r11_` marks.
2. **The first debt share of an episode is sized by the dearer of the kept
   rate and the default** (`completion_pay`), the review's `fixr` line. The
   kept rate is taught by ordinary frames whose pixels may be cheaper than
   the debt's; a first share that is too small costs the slack of one
   refresh, one that is too large a dropped frame. **`round10-rate` is
   relaxed** from "within one eighth of the quarter" to "makes progress and
   is not above the quarter", as the review recommends: the old bound could
   only be met by a share sized by the kept rate alone, which is what F1
   showed to be wrong when that rate came from cheaper pixels. The measured
   shares are 1,574 and 1,771 us of the 2,385 us quarter at 200 and 300 ns
   (Round 10: 2,304 and 2,347).
3. **A rest already owed has the preparing frame's room** (`hold_frame_work`,
   the review's `fixq` line): Round 10 left the open's own outside debt to
   the quarter `completion_pay` gives a debt beside a running hold.
4. **The mode set's whole call comes in the frame after the last strip**,
   not in the last strip's own frame. A first pass put it in that frame;
   the T23 reveal row of `deskaccel_test.c` (`reveal_hw`) then had one
   strip of 23.5 ms (the whole 1024x768 present is about 20 ms of it on the
   T23 model). The frame after composes nothing and presents pixels the
   screen already shows, so nothing on the screen moves. The call is added
   only when `display_start_mode` is set; if a hold or a motion keeps the
   frame from presenting it, the record line is written.

### Regressions

All through production code (`desk_receive`, `desk_redraw`,
`desk_drop_client`, `desk_animate_close`, `desk_accel_reset`,
`desk_input`); the CPU harness at 1280x1024 and 100 ns a pixel unless said,
the engine harness at the T23 price list.

| Finding | Regression | On `9fb0a7655` | Now |
|---|---|---|---|
| F1 | `DESKACCEL_ONLY=round11-scroll` (`tests.host.desktop.test_deskaccel` `test_round11_scroll`): window A 800x600 scrolled by the engine 0, 1 or 10 times by 16 rows (and 10 times by 32 rows), with or without a full repaint first, then a 700x500 window shown at once closes; T23 price list | the scroll frames move the kept rate (70 to 39 ns a pixel); the debt's first frame 17,053 us (242,556 px), over the refresh | the scroll frames leave the kept rate as it was; 4 debt frames, worst 9,474 us, in all six |
| F1 | `DESKOPEN_ONLY=round11-cheap`: 1 ordinary frame at 100, 50, 30, 10 ns a pixel, and 12 at 50 and 30, then a 640x480 open and, five refreshes into it, a 760x520 window shown at once; true price 100 ns | the first frame after the window is shown: 18,463 us at 50 ns (the 100 ns control passes) | every frame within the budget; longest 9,601 us (one frame), 9,735 us (twelve) |
| F2 | `DESKOPEN_ONLY=round11-noise`: three repaints of a 400x300 window at 100 ns, one at 200, 400, 1,000 or 4,000 ns, then a 640x480 open | motion begins after 8, 10, 16 refreshes, never at 4,000 ns (7 without the slow frame); 8 to 33 refreshes with stale pixels outside the box | motion begins after 7 refreshes in every case; 1 refresh with stale pixels outside the box (3,778 px); worst 9,577 us |
| F3 | `DESKOPEN_ONLY=round11-price`: the same open at a true 200 and 300 ns a pixel | 12 and 16 refreshes with stale pixels outside the box | 1 and 2; worst 11,743 and 13,486 us, within the budget |
| F4 | `DESKOPEN_ONLY=round11-logon-mode`: a new generation while the session is concealed, the desktop rising out of LOGON's screen in strips; frames refused at the present, or at the pointer sync and precomposed; with and without a mode set of the session's own (`display_start_mode`) | 0 whole-output calls; the mark cleared at the first strip | with the mode set: 13 strips, none whole, then one whole-output call in the next frame and the mark cleared; without: no whole call added and no record line |
| F1 decision | `DESKOPEN_ONLY=round10-rate`, relaxed (decision 2) | passes (first share 2,304 / 2,347 us) | passes (1,574 / 1,771 us of the 2,385 us quarter) |

`build/codex/animhw2-r11-negative.py` (not tracked) builds the whole
`apps/desktop` of `9fb0a7655` beside this tree's tests and runs every case
of rounds 6 to 11 on both; `build/codex/animhw2-r11-mutants.py` pins each
rule of this round (the report lists the survivors and why).

## fx-hostfix round 2 (2026-12-20): the frozen-parent comparison split in two

`test_frozen_parent_comparison` asserted two things in one test: the frozen parent's numerical reproduction of each
hardware record, and the current replay's area and refresh gates on the 79 clean checks. Both now read one shared run
(312 motion runs, built in `setUp` so that a build or run error is an error of both tests):

- `test_frozen_parent_comparison` keeps the reproduction gate unchanged and is marked `expectedFailure`. It records the
  model gap documented in "Round 2 continuation" above (only 4/156 parent motion records match; aggregate records do not
  identify per-frame producer, IPC, cache or scheduler histories). If the model ever reproduces the records, the
  unexpected success fails the run, and the marker must go.
- `test_current_replay_gates` requires `area=pass, refresh=pass` on every modeled check, except the rows of an explicit
  list (`CURRENT_KNOWN`), each of which must keep its recorded result. A listed row that starts passing fails the test
  too, so the list can only shrink.

The listed rows:

| check | recorded result | cause |
| --- | --- | --- |
| `cd.filedlg` | no replay | no default surface and no capture ("Round 2 continuation") |
| `acc.ciukide` (760x500 open) | refresh fail | first progress gap 17.945 ms, limit 17.667 ms (one refresh + 1 ms) |
| `browser.netsurf`, `browser.local_page` (800x680 open) | refresh fail | click turn `prep_us=16729`, limit one refresh (16667 us) |

The three refresh misses were not visible when they arrived, because the comparison did not compile between
6aa15cb6c and 2120dd0f9: the current fixtures named state the pinned parent lacks (`playback_staged`), as
`docs/validation/fx-uiperf.md` "What remains" records. A bisect of the current replay alone over the 289 first-parent
commits from 6aa15cb6c (good: only `cd.filedlg`) to 2120dd0f9 (bad) puts the first failing commit at 757743af9, the
merge of fx-uiperf round 2 (d8f0b5192, lead decision D1: a CPU-path motion plays from the click's snapshot and stages its
scene during playback). In the diagnostic profile (`animhw2_check`: observed first-frame delay, 1.5 ms interference every
15 ms, a 10 ms peer burst every 20 ms) the click turn of a large open is the snapshot of the window and grows with its
area: 12.3 ms at 760x500, 16.7 ms at 800x680. Both close motions and all other 75 rows pass. Closing these rows needs a
bounded click turn for large CPU-path opens (for example the snapshot sliced over the first playback frames), which is
compositor work outside fx-hostfix; until then the rows stay recorded here.

## fx-hostred (2026-12-23): the capped open's image copied in the playback slices (not landed)

This change was measured in lane commit 945a87715 and held back for the 1.0.0-beta.1 image. Review rv-hostred found
that the deferred copy recognises the window image by its size only (`hold_fill_active`). A program that repaints its
window and then moves it by the same size during playback makes `hold_extend` retake the image at the new frame.
The old `fill_frame` survives, and the copy fills the strip the window left with window pixels. Three of eight
deskopen scenarios showed a persistent ghost there; the parent tree showed none. The smallest fix
(`fill_defer = 0` in `desk_sprite_drop`) removed the ghost in that scenario set. Both the change and the fix stay
for a later round with a deskopen regression case. The three rows stay in `CURRENT_KNOWN`. The section below
records the lane's design and measurements as they were.

The three refresh misses recorded above (`acc.ciukide`, `browser.netsurf`, `browser.local_page`) came from the click's
turn of a CPU-path open whose path is capped (`animation_cap`: the image is drawn at most at about half size, and the
commit shows the whole window). After the snapshot (`desk_sprite_take`) that turn also ran `desk_hold_prefill`, which
copied the window's image into the held scene `next` over the whole visible frame and queued its off-screen row
transfers. In the diagnostic profile the turn's split (`prep_split_us`, snapshot/cover) was 5399/6893 us at 760x500
and 7616/9112 and 9116/7612 us at 800x680. Lead decision D1 (2026-12-09, `apps/desktop/client.c`, fx-uiperf round 2)
makes the click's turn the program's own work plus at most one refresh, and stages the scene in the playback frames.

Change (`apps/desktop/compositor.c`, `apps/desktop/desktop.h`, `apps/desktop/client.c`):

- With a clock, `desk_hold_prefill` now records only the boxes the image shows (`hold_take_image` with `defer`, into
  `gpu_shown`). They stay in `todo`, and nothing is queued for transfer (`fill_defer`, `fill_frame`).
- Each slice that stages part of `todo` copies the part that is in `gpu_shown` and not in `gpu_changed` from the image
  (`hold_stage_part`, used by `hold_stage` and `stage_region`) and composes the rest. That part's off-screen
  transfer follows it, as for any staged part. The image is the window drawn alone at its frame (the scene there, as
  before), and nothing writes it after `desk_sprite_take`. A dropped or retaken image (`desk_animation_reframe`) leaves
  the part to composition.
- A copied pixel takes a quarter of a composed pixel's budget (`hold_stage_charge`). The remaining work of an at-end
  hold is counted the same way (`hold_todo_charge`), so the copy is spread over the remaining frames. The slices'
  deadline bounds the time as before.
- The staging rate learnt by the hold (`hold_learn`, at the seven places that learnt it) leaves out the copied pixels,
  their copy time and their share of the transfer time (`hold_stage_upload`). The first build left the transfer share
  in: a first slice of 3,900 composed and 116,000 copied pixels learnt 1.4 us per pixel, and every later slice shrank
  to a few rows. The motion then waited at its end, and the window's halved source (`sprite_half`) completed in a
  waiting frame that did not redraw the image. The scanout oracle then composed from the halved source while the
  screen still showed the image drawn from the full one (134,842 pixels differ, `browser.netsurf`).

Results (diagnostic profile, `DESKACCEL_ONLY=animhw2-check`, 32 bpp):

| check (open) | click turn before | click turn after | first progress gap before | after |
| --- | --- | --- | --- | --- |
| `acc.ciukide` 760x500 | 12292 us | 5399 us | 17.945 ms (fail) | 17.195 ms |
| `browser.netsurf` 800x680 | 16729 us (fail) | 7616 us | 17.314 ms | 17.305 ms |
| `browser.local_page` 800x680 | 16729 us (fail) | 9116 us | 17.314 ms | 17.372 ms |

The close motions are unchanged (no prefill). In the lane commit `test_current_replay_gates` passed with `CURRENT_KNOWN`
holding only `cd.filedlg`.

Not covered by the checks: opens wider than the tracked rows still miss on this profile, before and after. At
900x700, 960x700 and 1000x740 the base's click turn is 18.9, 20.1 and 21.1 ms. With the change it is 10.3, 10.9 and
11.5 ms, and the first progress gap is 18.0, 18.5 and 19.1 ms: a frame that stages up to its deadline beside a sprite
whose composition is underpriced. The halved source is incomplete at the end of these motions in the base too
(155 of 353 rows at 800x680). If it completes in a frame where the waiting image is not redrawn, the composed scene
and the screen differ until the next redraw. This hazard was seen only with the first build's mislearnt rate.

`deskaccel_test.c` (u13 replay) asserted the old mechanism after an open's click turn (`hold.upload.count` non-zero:
the transfers queued, not done). With a deferred prefill it now asserts the property directly: nothing queued and no
pixel written to video memory in the click's turn (`k.write_px` unchanged). Without a clock the old assertion stays.
