# Integrated Savage review corrections

Directive: `docs/directives/fx-u13savage.md`. Research and host evidence recorded
on 2026-12-02; exact commands and exit codes are in
`build/codex/u13savage-report.md`.

The integration retains the other lanes' presentation, settings and accounting
changes. It changes no syscall or public SDK layout and adds no panic path.

The source decisions are in [savage-q3fps](../design/savage-q3fps.md).
The Windows 98 Resource Kit's relevant graphics compatibility section is
`wrkc26_5.htm`; `wrkc28_4.htm` covers scheduling. The former describes the
user's acceleration setting and DIB fallback, not an NT display timeout
mechanism. The policy here preserves that setting, contains diagnosed faults
and requires a healthy fallback close before ending its attempt.

A nontransient Mesa close destroys its CPU file and verifier once. A small
owner record keeps its configuration, AGP handle and attempt obligations.
Repeated reaps cannot re-enter that file. Returning the heap is deferred while
the service is quarantined. A later full idle and guard proof can requalify a
close refusal without a recorded device fault; a recorded fault keeps the
markers and failed service quarantined. GPU memory never becomes reusable
merely because its CPU file disappeared.

A reset which proves full idle can release a lost Mesa submission's parked
drawing claim even when its old shared state is dirty. Recovery reinitializes
the 2D engine before admission returns. A reset without that proof retains the
claim. The connected regression uses production fbdev, both Savage owners,
the Mesa verifier and the reaper: an accepted CLEAR queues a physical event,
an unissued event faults the queue, and recovery resumes accelerated drawing
in the same generation. It covers file close before and after recovery,
100 additional reaps, and failed reset with drawing/VRAM claims retained.
Hardware admission itself is pre-established in this host fixture; the fake
bus does not qualify Savage rasterization.

ShadowWait and ShadowWaitQueue now reach the same owner access/time budget as
MMIO, ports and bulk BCI emission. The status callback checks its deadline
after scheduling and after the observation. The production ascending bulk
loop checkpoints within each proven-credit window. The scheduler replay runs
the imported DDX waits with delayed and frozen shadow status under the actual
presenter mutex, and models slow UC stores inside the production bulk loop.
A competing device task attempts the presenter during checkpoints and must
remain blocked; transaction claims remain intact. MMIO/shadow fences retain
their separate drawing exclusion across their existing sleep adapter.
The host target is at most 2 ms per stretch, a 4 ms requested audio cadence,
no missed audio slots and no underruns; modeled bounds do not bound PCI hangs,
SMIs or physical cache flush latency.

The caller regression samples production udelay while it is active, compares
the saved field with the actual call instruction's return PC, and checks
restoration after both successful pacing and a frozen-clock failure.

Attempt replay now honors classified LOCKUP, STALL and GPU events regardless
of TCO breadcrumb availability. The regression uses the real disk-log parser
and classifier with absent/reset TCO state. It also replays the Savage terminal
`close_quarantined ... markers=retained` record. An AGP fallback followed by an
OPEN-time GPU failure retains its attempt; freeing a nonexistent AGP handle
cannot count as a clean session. Ordinary fallback/retry variants 76, 78, 80
and 82 complete all eight modes and common teardown.

The opt-in recorder consumes `capture=<frames>` before recording and records
only successfully verified kernel snapshots, including CONTROL_REF snapshots.
Its complete frame stream round-trips through `q3fps_bench.py`. Copies and
page retirement checkpoint in bounded chunks; kernel allocation avoids a
whole-buffer zero-fill. The requested diagnostic folder is created through
the ordinary VFS mkdir operation, exported on the kernel module boundary.
The shared-header ISO-mount suite also passes all four host tests. See the design
note for the one-shot setting, bounded storage and deferred retail/Linux
measurements. Synthetic CPU savings establish no hardware frame-rate floor.

The lead must rerun LeakSanitizer and the i386 H1 gates outside the sandbox.
Hardware qualification remains a long retail Quake III menu/match session,
context release and repeated restart without a display-mode change, followed
by timedemo demo four, captured-stream replay and same-chip Linux/Mesa timing.
The lead owns the package diary entry and image/integration gates.

Final host qualification: owner variants 0–91 and 24 allocation-failure cases,
connected fault/recovery and recorded-format replay, all 18 scheduler tests,
26 audio groups, 43 module export tests, the AGP/DDX/Mesa/WGL suites,
13,540 MTRR checks, nine framebuffer/console tests and four ISO-mount tests
pass. The ABI gate passes 5,238 target/native contracts; native m32 execution
remains sandbox-blocked. Canonical translation units and duplicate-symbol
audits pass; no OS image or guest was built or run.
