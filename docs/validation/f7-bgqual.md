# Background qualification of the unified 3D families

Implementation research, 2026-10-29. This records host evidence only; the lead
owns image integration and hardware qualification.

The binding policy is contract B.1 in
[the F7 contract](../design/f7-3d-acceleration-contract.md): follow the existing
Savage/VIA worker lifecycle, retain register programming and containment, and
refuse admission on a restored budget overrun.

Primary references checked before implementation:

- Microsoft [Scheduling Priorities](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities):
  background CPU work belongs below foreground/input work. The local Windows 98
  Resource Kit, chapter 25, `wrkc25_1.htm`, confirms preemptive scheduling of
  Win32 applications; chapter 28, `wrkc28_4.htm`, explicitly describes threads,
  time slices, responsiveness and background processing. Modern Windows priority documentation supplies context,
  not a replacement for Windows 98's resource model.
- X.Org [Savage acceleration source](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_accel.c):
  generation-specific surface and BCI programming remain the driver's job.
  This change adds no register recipes or new supported silicon.
- The contract also pins Linux v6.1 `savage_bci.c` (event wait and buffer
  retirement). The web fetch was unavailable; no new behavior is inferred
  from that unavailable source. Existing backend idle/restore proofs remain
  authoritative for this scheduling change.

Repository inspection found eight synchronous production owners: Intel gen2,
i810, Mach64, Radeon, Matrox, SiS300, 3dfx and VMware. Savage and VIA already
schedule idle workers. Rage128 has an inert compiler backend; ViRGE has a
testable backend but its production hook only records the missing typed
attachment/heap owner. Neither executes a qualification to move.

Implementation decision: share the worker/budget/marker/scratch mechanism
privately between the eight owners. Use the f7-13 lifecycle: first desktop
frame, idle priority, five seconds total and 1.5 seconds per gate, bounded
marker requests, checkpoints outside presenter ownership, existing per-scene
idle/restore transactions. Keep each existing marker identity and token gate.
The eight owners have no cross-mode evidence cache; their existing generation
and target-size checks remain current-mode only. Savage and VIA retain their
device/layout caches and short Q1 rechecks. No new cache or VRAM policy is
introduced.


The complete registry audit also includes NVIDIA TNT–GeForce6 (software-only),
RIVA128, i740, Intel gen3 and Trident (not implemented), plus Cirrus, Chips HiQV,
NeoMagic and Trio64 (no backend). None has a synchronous 3D qualification.
This covers all 22 descriptors in `video/registry.c`, including both SiS and
Intel descriptor pairs. `test_nv2d.NativeTests.test_software_3d` checks the
NVIDIA software-only path.


The shared worker snapshots its clock callback/context before sleeping and
pins the generation before preflight register reads. Foreground 2D work can
run between restored 3D scenes. Cleanup lets that owner retire in a bounded
1.5-second restoration window, without renewing qualification's deadline;
marker CLEAR keeps its independent 250-millisecond VFS request. Permanent
owner loss retains marker/heap and performs no further engine writes. Cursor
quarantine that may write registers still acquires the presenter, including
a numeric refusal discovered by CPU comparison after a minimum scene.


## Host outcome

The shared render3d suite passed 23 tests; the added deadline-control test
passed with the final Intel suite (6 tests combined). Final owner assertions/target
checks passed for all eight moved owners. Intel gen2, Mach64, SiS300 and
3dfx full suites passed; Rage128, ViRGE, Savage-family, NVIDIA software-3D,
the separate Mach64/SiS/VMware H1 suites and all 11 display-driver tests passed.
The VMware full suite passed 15 tests with one existing optional skip.
R100/R200 full-size precision passed at 640x480, 800x600 and 1024x768.
The Radeon differential/fault/owner/target rerun passed after keeping cursor
fault cleanup inside presenter ownership.

ASan/LSan settings were not relaxed. i810 executing fixtures and the ASan GL/H1
wrappers reached functional output but cannot complete LeakSanitizer shutdown
under this sandbox's ptrace restriction. The 25-test GL run has 22 failures,
all containing that fatal LeakSanitizer error. These are not leak-check passes.
The i810 target-object check passed; seven direct background scenarios
(normal, Q1, Q2, Q3, total, post-CLEAR expiry, stale mode) reached PASS before
the same shutdown failure. Final i686 checks preserve the frame/FP restrictions
and `nm` uniqueness; the Intel symbol oracles include the new callback.

The Radeon full suite also exposes an inherited packager-test mismatch:
`test_firmware` expects a four-entry dictionary, while the canonical
`firmware_payloads(folder=None)` returns a three-member tuple. Both forms are
already present at the base revision. Image/firmware policy was not changed
under this scheduling directive. The lead must reconcile that check and rerun
sanitizer suites outside tracing before declaring the entire host programme
green. The exact commands, results and local logs are recorded in
`build/codex/f7-bgqual-report.md` in this worktree. No QEMU, systemd scope,
image build, stage, commit, merge or diary edit was performed.
