# Integrated Savage review corrections

Directive: `docs/directives/fx-u13savage.md`. Research and host evidence recorded
on 2026-12-02; exact commands and exit codes are in
`build/codex/u13savage-report.md`.

The integration retains the other lanes' presentation, settings and accounting
changes. It changes no syscall or public SDK layout and adds no panic path.

The source decisions are in [savage-q3fps](../design/savage-q3fps.md).
Third-review source check (2026-12-02): [Linux DRM file destruction](https://raw.githubusercontent.com/torvalds/linux/v6.1/drivers/gpu/drm/drm_file.c)
unlinks and frees CPU file state separately from driver cleanup;
[Mesa Savage destruction](https://sources.debian.org/src/mesa/7.7.1-6/src/mesa/drivers/dri/savage/savage_xmesa.c)
flushes and waits for idle before freeing context storage. Accordingly, physical
retirement here uses a fresh pin of the current display and the original
resource handles/generations, independently of the faulted display generation.
Only transport consumers publish replacement readiness. Qualification-owned
scratch consumers must instead be closed and freed through their charged
allocator after physical retirement. The connected fixture drives the
ordinary background qualification worker and transport replacement, modeling
only raster probe results and bus/memory/scheduler boundaries.
The Windows 98 Resource Kit's relevant graphics compatibility section is
`wrkc26_5.htm`; `wrkc28_4.htm` covers scheduling. The former describes the
user's acceleration setting and DIB fallback, not an NT display timeout
mechanism. The policy here preserves that setting, contains diagnosed faults
and requires a healthy fallback close before ending its attempt.

Second-review continuation of `832e75e73` (2026-12-02): the lost service stays
faulted and quarantined until its CPU storage is collected. Recovery now records
the owner's recovery epoch at the fault. Only a later successful activation,
strict idle, a fresh pin of the current display, no DRM client/users or
queued/busy work and successful GPU cleanup can publish `hardware_retired` on that old service.
The transport closes its CPU resources and constructs a new service even in
the same framebuffer generation. The periodic worker publishes fresh cached
capabilities without depending on a new OPEN. Handle/fence numbering survives
replacement, including allocation/initialization failures; stale identifiers
cannot name new contexts. Explicit module unbind cancels background replacement
and frees any retired checkpoint reference. The ordinary background qualification runs
again; the old context is never re-admitted. Retirement preserves the original
lease generations and AGP handle even when a completed mode restoration has
advanced the framebuffer generation. Qualification-owned scratch consumers
are closed and freed through host_free after physical retirement instead of
being handed to the transport. Their resource arrays, hardware shadows and
probe_resident_bytes charge are collected before new qualification starts.
A failed reset keeps its parked drawing claim, GPU ranges and attempt obligations.

Terminal close after recovery is serviced from the owner's periodic record
hook under a fresh pin/idle proof. It therefore retires a retained 16 MiB AGP
allocation without requiring a second mode change. Fault attempt obligations
are sticky through that retirement. An AGP-free error keeps that allocation
and its record, while independently idle-proven VRAM leases still retire.
VRAM retirement errors propagate from stop; a full-idle successful stop leaves
neither conflicting VRAM range. Cleanup and fresh qualification wait until all
obligations settle.

The production UC memory-read callback now participates in the same owner's
elapsed/access budget as MMIO, shadow reads and bulk stores. This includes all
8,192 close-time guard reads while the presenter remains owned. The scheduling
replay runs the production Mesa close and a subsequent clean refused-close
requalification, including both complete retirement scans, with modeled 20 us
reads: 500 us maximum CPU stretch and 4,170 us maximum audio/device gap, zero
missed slots/underruns. Its uncooperative control stretches 327,680 us and
misses audio service. Completed hardware work and CPU-file/marker boundaries
are modeled; the close decision, guard loops, VRAM callback, presenter and
scheduler are production code.
The concurrent presenter contender stays excluded with all transaction claims.

The recorder regression now executes the exact kernel NORMAL-page allocator
and per-page free implementation with a fake PMM, rather than its hosted heap
alternative. It checks failed allocation, two/three-frame captures, enabled
CONTROL_REF capture with caller buffers overwritten after each staged copy,
byte-exact output, incomplete close, capacity and table/mkdir/open/truncate/
write/short-write/commit/close failures. Every successful allocation has one
claim and one complete free; durable consumption survives every failure and a
simulated reboot. The saved multi-frame output is replayed by both production
FIFO paths.

A nontransient Mesa close destroys its CPU file and verifier once. A small
owner record keeps its configuration, AGP handle and attempt obligations.
Repeated reaps cannot re-enter that file. Returning the heap is deferred while
the service is quarantined. A later full idle and guard proof can requalify a
close refusal without a recorded device fault; a recorded fault keeps the
markers and failed service quarantined until explicit physical retirement. The
retired service is then replaced; its quarantine is never lifted. GPU memory never becomes reusable
merely because its CPU file disappeared.

A reset which proves full idle can release a lost Mesa submission's parked
drawing claim even when its old shared state is dirty. Recovery reinitializes
the 2D engine before admission returns. A reset without that proof retains the
claim. The connected regression uses production fbdev, both Savage owners,
the Mesa verifier and the reaper: an accepted CLEAR queues a physical event,
an unissued event faults the queue, and recovery resumes accelerated drawing
in the same generation. Fresh Mesa OPEN/submission/completion and production transport
service replacement are also exercised. Only the initial boot admission is
pre-established. After a fault the periodic record automatically nominates a
real background worker; production qualification allocates scratch resources,
claims/maps/returns its heap, receives modeled raster probe results, publishes
admission and feeds production transport replacement. The nine scenarios cover
file close before/after recovery, framebuffer stop/commit/restoration before
terminal close (one AGP free), 100 extra reaps, failed reset with drawing/VRAM
claims retained, and a qualification fault with retained hardware shadows.
After recovery the last scenario requires balanced allocator calls, zero
probe_resident_bytes and successful fresh qualification/attachment. The bus
and raster outcome models do not qualify physical Savage rasterization.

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

The previous committed run recorded the following host qualification (the
continuation verification table and precise reruns are in the report): owner variants 0–91 and 24 allocation-failure cases,
connected fault/recovery and recorded-format replay, all 18 scheduler tests,
26 audio groups, 43 module export tests, the AGP/DDX/Mesa/WGL suites,
13,540 MTRR checks, nine framebuffer/console tests and four ISO-mount tests
pass. The ABI gate passes 5,238 target/native contracts; native m32 execution
remains sandbox-blocked. Canonical translation units and duplicate-symbol
audits pass; no OS image or guest was built or run.

Third-review verification uses the current lead integration at 16330b720,
which contains glerror be23776ec and anim 9f05e842b, with this continuation
overlaid on its unchanged owner/connected-test inputs. The input revision and
continuation hashes are recorded in build/codex/u13-third-inputs.json. Combined
presenter, animation, recovery and fence checks are recorded in the report;
they preserve separate lease membership/admission, AGES routing, the single
asserted USER teardown adapter, variant-86 logging and the exact queued versus
completed final frame. This supersedes the earlier snapshot evidence using
glerror 9b782966b. Final integration/image qualification remains the lead's gate.
