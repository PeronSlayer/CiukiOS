# Graphics admission audit

The fx-gpugates directive applies driver rule 1 to every display family:
functional bring-up on this machine authorizes the implemented paths. Board,
tester, raster-reference and previous-boot records are diagnostic information.
Actual command failures, bus faults, guard corruption and bounded wait failures
still refuse or quarantine the affected path for this boot. Ownership, memory
bounds, protocol support and incomplete implementations remain prerequisites.

## Research and implementation decisions

- [Linux 6.1 DRM initialization](https://docs.kernel.org/6.1/gpu/drm-internals.html#driver-initialization)
  registers an initialized device and separates framebuffer ownership from
  driver metadata. CiukiOS keeps its owner and generation checks; a test report
  cannot authorize or veto that ownership.
- [Linux 6.1 DRM ioctl errors](https://docs.kernel.org/6.1/gpu/drm-uapi.html#recommended-ioctl-return-values)
  distinguishes an uninitialized device, an unsupported feature and a dead GPU.
  CiukiOS retains these functional errors and quarantines unproved writers;
  a different rendered colour is logged without manufacturing a device error.
- The pinned Linux v6.1.100 i915 source used by the Intel family is identified
  in [its design record](../design/f7-family-intel-gen2-gen3.md), with the
  [upstream source](https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/i915?h=v6.1.100).
  The local selftest uses GEM submission, a breadcrumb wait and readback. The
  two guard dwords remain memory-containment checks; the 16 colour values
  become diagnostics. Ordinary desktop bring-up must schedule this probe,
  without requiring the hardware-check page to have run first.
- Mach64 uses the pinned [X.Org 6.9.7 DDX](https://www.x.org/releases/individual/driver/xf86-video-mach64-6.9.7.tar.bz2).
  Its existing activation already reports pixel differences through the shared
  diagnostic counter, but also returned EIO for them. Remove that second gate;
  preserve command, cursor, idle and restoration failures.
- [Mesa's source-tree description](https://docs.mesa3d.org/sourcetree.html)
  identifies the i915, nouveau, r300 and SVGA Gallium families and their winsys
  boundary. [Mesa's Amber record](https://docs.mesa3d.org/amber.html) distinguishes
  the classic DRI clients, including NV04–NV20, from the Gallium drivers. The
  audit preserves the repository's classic/Gallium dispatch and the parallel
  NV04–NV20 lane; a driver ID table is programming coverage, not board evidence.
- Windows 98 Resource Kit, local read-only `wrkc24_3.htm`, paragraphs headed
  “Graphics Support” (line 208) and “Hardware Acceleration” (line 351): the DIB
  engine handles operations the adapter does not accelerate; the acceleration
  setting is an explicit user control. This supports keeping real fallback
  and user settings, without treating a missing field report as missing code.

The web copies of the pinned i915 and Mach64 source pages were unavailable to
the research tool; the repository's pinned source and the official DRM
documentation above were inspected. No upstream code is changed or imported.

## Canonical-link ownership (Round 2 correction)

`NOUVEAU61_LINK` stays False: the owner decided on 2026-11-25 (dev diary
2026-11-25-02, clarified by the directive's Round 2 lead note) that
NV30/NV40/G7x hardware 3D turns on only when the X.Org nouveau DDX supplies
accelerated 2D too. The hold is lifted when that DDX lands, independently of
board/tester evidence. Its About row and module image notices follow the
switch and remain absent; the retained source notices stay in their trees.
Ledger hardware GL/Direct3D tiers are absent for the unlinked provider and
explicitly distinguish the implemented staged module from the DDX dependency.
The live bind/fence authority and diagnostic-only session markers are retained.

`RADEON_KMS_LINK` is restored to False, the integration baseline here.
fx-kmod K2 moves the staged Radeon KMS object into `RADEON.CKM` and owns that
switch. Runtime KMS/AGP admission conversions remain unchanged. Existing stage
checks still validate imports, duplicate symbols, frame sizes, statics and
FPU/SIMD use. No build variant is introduced.

Round 2 checked the official [Linux 6.1 driver initialization documentation](https://docs.kernel.org/6.1/gpu/drm-internals.html#driver-initialization),
[Mesa 21.3.9 release record](https://docs.mesa3d.org/relnotes/21.3.9.html) and
[X.Org driver archive](https://xorg.freedesktop.org/archive/individual/driver/)
against the pinned components and build switches. They describe separate DRM,
GL and DDX components; the requirement to ship accelerated nouveau 2D alongside
3D is the owner's project decision, not an upstream evidence requirement.

The shared native I2C/DDC service's descriptor opt-in requires owned pin
resources and bounded per-port callbacks. The generic protocol alone does not
supply that plumbing (including TV add-ons); these incomplete paths remain
unadvertised. Its old "not qualified" comment now names that implementation
boundary explicitly. VBE DDC and EDID validation remain available where their
transport exists.

Shared attempt BEGIN now rejects shutdown before retained/read-only-history
shortcuts; otherwise diagnostic history could mask cancellation. END cleanup
remains allowed. Host regressions cover both raw and session attempts.

## Coverage and verification

The per-family inventory, exact host commands, results, sandbox exclusions and
lead reruns are recorded in `build/codex/gpugates-report.md`. Historical design
sections describe their original evidence; the fx-gpugates amendments in the
family records supersede admission restrictions based on that evidence.

Focused native admission checks passed for Mach64, Intel and Radeon, including
functional refusal, bounded failures, retained records and unsafe-stop resource
retention. The NV30 owner fixture and its containment mutants passed. Intel's
21 module scenarios and classic Mesa end-to-end passed; target staging passed
for Intel and NV30. Shared display/attempt checks, ledger generation, Intel 2D,
I2C, render3d admission/precision cases and all 73 About frames passed. The
cross-module symbol check found 1413 unique strong external definitions, with
no duplicates across the shared DRM layer and the three staged modules.

These are host results with the requested sandbox leak-detection exception.
Radeon's i386 CP process and NV30's module process were blocked by sandbox
SIGSYS (31); H1 execution was excluded. They require the exact external reruns
listed in the report. No image, QEMU or hardware validation is claimed.

Round 2 verification: five focused admission tests, 16 ledger tests, the native
NV30 owner and containment mutants, 813 verifier checks, NV30's 257-unit target
staging, Radeon's compile-only staged-link suite, ledger check/generation and
all nine About tests (73 golden frames) passed. Both switches are restored to
False; NV30's staged module waits only for the owner's accelerated nouveau
DDX 2D dependency, and K2 owns Radeon packaging. No new ABI or vendor import
was introduced. External LSan/H1/i386 runtime reruns remain recorded in the
report; these sandbox exclusions do not require a new decision.
