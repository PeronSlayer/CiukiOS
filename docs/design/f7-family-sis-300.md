# SiS 300 generation: MMIO 3D backend

Research date: 2026-10-26 (`date` on the workstation). Directive:
[f7-29](../directives/f7-29-sis-300.md). This is a source-derived implementation
and host-model design, not silicon qualification. The current tree has the
Savage record hook, not f7-13's background qualification worker.

## Sources and provenance

All Mesa paths below are relative to `src/mesa/drivers/dri/sis/` in
[Mesa 7.11.2](https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2),
SHA-256 `57746aa8c60bc6f5596ec6c6c7274de40fa12edce5ec33fe899e704fa00b5357`.
The archive and extracted source are reused read-only from the lead's downloads.
Additional reviewed UTF-8 snapshots are in `build/downloads/f7-sources/sis300/`;
hashes identify the connector snapshots, including their terminal newline.

| Snapshot | Pinned primary URL | SHA-256 |
| --- | --- | --- |
| sis_mm-v6.1.c | [Linux v6.1 sis_mm.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/sis/sis_mm.c) | `17f4febcca3079d737055d2a456f3f6efa89aea393506ab457c31677254d787b` |
| sis_drv-v6.1.c | [Linux v6.1 sis_drv.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/sis/sis_drv.c) | `b6cfbc3df9393634ba94e17ee03041a1c6c80d9c502c96209d7d77a2d348ea35` |
| sis_accel-v6.12.h | [Linux v6.12 sis_accel.h](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/sis/sis_accel.h) | `e6cc3d4bad02ee384bdbc846990c9b9531bae3955e138c4b21ff84d4bdbf3723` |
| sis300_accel.c | [X.Org pinned source](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis300_accel.c) | `af6ba538b639cf96d93fb15facba92bc7ebb63f5e051888721648bcbeffa0803` |
| sis300_accel.h | [X.Org pinned header](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis300_accel.h) | `c53727f793aaddbc47265fa866b6b2a5b3e6152cd93d04329d32a19b189eff6f` |
| sis_regs.h | [X.Org pinned registers](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis_regs.h) | `6f3e200da68cec3d2b9b241ca568542969a236ca4a89082ea12eae1c9c024541` |
| sis_main-v6.12.c | [Linux v6.12 sis_main.c](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/sis/sis_main.c) | `4403935e693b38599a750e0fc0eb6a442bdda3c818815c6c42ab1184c6e165ba` |
| sis-v6.12.h | [Linux v6.12 sis.h](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/sis/sis.h) | `26ba62b113642fb1b1fc0fb352dc10eeacfe682e92fc8dab8eb419554dac919b` |
| sis_driver.c | [X.Org pinned owner](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis_driver.c) | `990d160c1abf59cea563ec123921a5ba0d36b8cb89e67878ad98a9df76475002` |
| sis_dri.c | [X.Org pinned DRI owner](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis_dri.c) | `a4528327c29c3a971e0d366f0e179092f5b3ee8f9c578d5913dd0e436b22972e` |
| init-v6.12.c | [Linux v6.12 init.c](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/sis/init.c) | `4130de1e6593565d80d592075ef75b4496d72b708fbce7d3a751c1349f63825b` |

Direct shell networking is unavailable. The pinned Linux and X.Org sources
were fetched through the GitHub connector. No proprietary driver source or
binary is imported. The filenames in `third_party/drivers/` contain no SiS 300
manual. The Windows 98 Resource Kit is an OS reference, not a register source.
Linux DRM supplies allocation/ownership and a 315-only idle ioctl, not a 300
command validator or submission engine (`sis_mm.c:72-167,252-306`).

## Identity and feature boundary

The existing 2D table is authoritative: vendor 1039, devices 0300 (300/305),
5300 (540), 6300 (630 family). No 6326, 530 or additional PCI matches.
Mesa `sis_context.h:52-54` agrees. The seven existing 315/330 matches have a
separate `R3D_SOFTWARE_ONLY` descriptor and never nominate this backend.
[DRI's SiS status](https://dri.freedesktop.org/wiki/SiS/) explicitly excludes
315 and Xabre; a matching 2D register layout is insufficient evidence for 3D.

The 300 has triangle setup, Gouraud/flat colour, IEEE X/Y/Z/reciprocal-W and
two perspective texture coordinates (`sis_reg.h:73-110,302-353`,
`sis_tris.c:123-149`, `sis_tritmp.h:33-42`). Two units, eleven mip levels and
1024 maximum texture dimensions are recorded by `sis_context.c:242-250`.
Depth starts with normalized D16 (`sis_state.c:784-791`); D24/D32 and stencil
are not admitted. Blend factors and all eight depth/alpha functions have
source encodings (`sis_reg.h:426-451,473-484,643-674`). Fog exists
(`sis_fog.c`, `sis_reg.h:550-590`) but the shared request has no fog state;
the GL frontend retains software fog. No new public ABI is needed.

Texture source formats are decoded by the common service to canonical
ARGB8888 shadows. Hardware uploads use linear ARGB8888 for all six formats;
the combine state retains RGB-only/alpha-only semantics. MODULATE, REPLACE
and DECAL have donor combiner constants (`sis_reg.h:852-872`,
`sis_texstate.c:47-132,190-268`). ADD has no audited donor expression and is
refused before emission. This is a capability reduction, not a guessed
register value. NPOT, stencil, fog, unsupported state and requests outside
the measured precision/work envelope select whole-context software.

Layout models all eleven levels through 1024. The initial qualified sampling
snapshot admits textures through 256, the size exercised in both Q3 units;
larger textures remain software until that envelope is extended. The private
backend's `whole_context_fallback` policy makes an AUTO refusal permanent for
that context. Existing backends retain their current policy; hardware-required
GL/native adapters continue to handle refusal through their shared fallback.

## Register whitelist and serialization

Only the following registers may be emitted. To restore the vertex operands,
first select PrimitiveSet's explicit EngineFire trigger (which is never
written), restore the operands, then restore PrimitiveSet last. This prevents
restoring ARGBc from launching a primitive. SR1E is saved and restored too.

| Register group | Purpose and source |
| --- | --- |
| indexed SR1E | Save the module enable byte, OR 5Ah for the 300-specific engine modules, verify and restore after idle. Linux `init.c:1084-1104`; Linux `sis.h:184` confirms 40h alone enables only 2D. SR20, firmware, clocks and memory controller are untouched. |
| 8240 read | Shared queue length low 16 bits; all-engine idle E0000000. `sis_reg.h:251-253`, `sis_context.c:101-145`, `sis_context.h:425-438`. Reserve twenty entries before every write group, never unsigned-underflow the queue count. Linux `sis_accel.h:112-130` and X.Org `sis300_accel.h:94-119` require repeated idle observations. |
| 8804..8884, vertex stride 30h | Z, X, Y, ARGB, W, U0/V0/U1/V1. `sis_reg.h:74-108`, `sis_tris.c:123-149`. Final ARGBc fires, after all other components. `PrimitiveSet=04041102` selects triangle, Gouraud, second coordinates B and ARGBc fire (`sis_reg.h:306-353`). Flat colour is expanded to three equal colours. |
| 89F8 | PrimitiveSet, above. ParsingSet/AGP registers are never programmed in the MMIO path (`sis_tris.c:935-1012`). |
| 8A00/04 | TEnable/TEnable2, `sis_reg.h:366-421`, `sis_state.c:720-729`. Disable cull/fog/stencil, retain only explicit state. Cache clear is a SET then CLEAR of bit 40h (`sis_context.c:411-416,480-482`), not the 6326 path incorrectly cited at 605-608 in the directive. |
| 8A08/14 | ZSet (pitch in DWORDs, compare, normalized Z16), ZAddress in VRAM bytes. `sis_reg.h:426-466`, `sis_state.c:203-235,784-791`, `sis_context.c:425-430`. |
| 8A18 | AlphaSet, reference bits 16..23 and compare bits 24..26. `sis_reg.h:473-484`, `sis_state.c:54-94`. |
| 8A20/28 | DstSet: DWORD pitch, ARGB8888, ROP COPY; byte base. `sis_reg.h:494-546`, `sis_state.c:552-571,775-779`. |
| 8A50/54/58 | Blend factors and inclusive clip bottom/right. `sis_reg.h:643-689`, `sis_context.c:454-472`. |
| 8A7C/80, 8ADC/E0 | Unit dimensions/level/wrap/format and min/mag filters. `sis_reg.h:696-813`, `sis_texstate.c:335-455,479-482`. |
| 8A90..8AB8, 8AF0..8B18 | Eleven level bases, VRAM byte offsets. `sis_reg.h:175-185,206-216`, `sis_context.c:501-536,548-582`. |
| 8AC0..8AD4, 8B20..8B34 | Six pitch pairs per unit: even level in high half, odd in low half; pitch encoding `(pitch >> ctz(pitch)) | ctz(pitch)<<9`. `sis_reg.h:187-197,218-228`, `sis_texstate.c:510-555,704-712`. |
| 8B40/44/48/4C | Two colour and alpha combiners, `sis_reg.h:852-872`, `sis_context.c:585-590`. No environment-colour register needed for admitted modes. |
| 8200/04/06/08/0C/10/14/18/1C, 823C, 8240 write | Owned offscreen 2D clear/copy; operand widths, ROPs, direction and fire from Linux `sis_accel.h:39-111,112-244` and existing `sis/engine.c:168-235`. Save/restore all operands, never restore a fire register. 8240 writes zero to fire only. |

X/Y have the donor half-pixel bias (`sis_context.h:116-117`,
`sis_state.c:441-454`). Positive and signed Q16.16 to IEEE conversion is
integer-only, round ties to even; normalized depth is Z/65535. No FPU/SIMD.

## Ownership, memory and completion

Reuse the 2D owner and presenter/engine lock order. The heap begins after
the complete 2D framebuffer lease, rounded to a page, and ends below the
measured cursor reserve. Never assume a VRAM size, including UMA devices.
Exclude every live registry reservation page-wise and refuse a truncated
inventory. Claim and map only the resulting contiguous run. Surfaces use
DWORD-aligned linear pitches and a guard page before and after; mip levels
have explicit per-level addresses and pitches. The common service provides
canonical shadows, immutable updates, fenced LRU texture eviction and
generation/sequence/ordinal fences. Completion requires all-engine idle,
readback/guard checks and verified state restoration before returning.

Every wait has a read cap, deadline and dead-MMIO detection, even with a
stuck clock. Qualification has a 30-second total clock budget; the scalar
reference yields between slices and each CPU transfer is timed in blocks.
No unbounded donor loops are copied. On timeout, attempt restore
only after a fresh idle proof; if the engine remains busy, retain the marker,
heap, shadows and mappings, and quarantine both domains. Writing saved base
addresses into a running engine would violate containment. A healthy numeric
qualification failure restores and refuses admission without quarantine.

## Boot Q1–Q4 and precision

Before any write: exact bound 300 owner, active healthy 2D engine, supported
32-bit RGB framebuffer, current generation, source audit, safe disjoint heap,
registry claim and durable fresh `3d-sis300` marker. `3d=probe` is required;
a retained marker refuses. The existing record hook is the integration point
until the lead merges f7-13; the owner must migrate it to that budgeted worker.

The kernel-only display descriptor now has three declared attempt slots, so
SiS keeps its legacy and 2D markers and declares
`C:/system/settings/accel-3d-sis300-1039-%04x.cfg`. The existing explicit
device-keyed retry clears all three without erasing another board's marker.
The slot count has a literal assertion in the ABI test; no syscall or SDK
record changes. The Resource Kit's read-only `wrkc12_1.htm:15-22` describes
offscreen DirectDraw versus adapter-specific 3D rendering, not register
programming; all emitted registers instead use the pinned sources above.

Q1 uses a 64-square target, D16, Gouraud, texture, farther-depth rejection,
clear, owned linear copy and guards. Q2 uses mode-sized clear, two textures,
depth rejection, blended mipmapped rectangles and 256 triangles with separate
restoration. Q3 uses the same 23 sample-envelope phases as Savage, including
both unit orders, mip LOD, filter fractions, projective/repeat coordinates,
alpha/blend and extreme clamp addresses. Channels tolerate two levels, depth
one; coverage, copy, guards and restoration are exact. Projective sample
limits use the existing fixed-point envelope and derivative/work admission
predicate. Q4 opens admission only after all three preceding phases pass in
this boot and the marker is durably cleared. Host fixtures cannot persist or
establish silicon qualification. Failed precision closes all hardware admission.

## Quake III and risks

World/lightmap MODULATE, depth LEQUAL, alpha test, conventional alpha and
destination-colour blending, bilinear/mip/trilinear sampling and two units
fit the source state set. ADD, fog, unqualified precision and oversized or
otherwise refused lists use the scalar renderer for the whole context.
H1 must record GPU and CPU counts through the decoded MMIO model; host
throughput is not a hardware claim. Integrated-memory bandwidth, queue
margin, real-chip sample origin/precision, idle/restore after faults and
missing 300 hardware remain qualification risks. No QEMU engine exists.

## Hardware qualification procedure

1. After lead review and host checks, the lead produces the canonical image
   and records its SHA-256. Use a supported 1039:0300/5300/6300 board, serial
   capture and a writable system settings volume. Record PCI revision,
   detected VRAM, mode/format and the complete 2D lease/reservations.
2. Boot normally with `safe=0 serial=1`, without `accel=0` or `3d=probe`.
   Confirm the native 2D driver is healthy and the 3D capability snapshot has
   zero hardware features. A 315/330 must always take this software path.
3. Add the exact `3d=probe` token to `BOOT.CFG` and reboot the same image.
   Qualification requires the healthy 32-bit RGB 2D owner and all preflight
   claims. Preserve `[3d] probe phase=identity/preflight/armed`, fullsize and
   precision records and the final `driver=sis300 result=... hardware=...`.
4. Accept hardware admission only with Q1 success, the current mode's Q2
   checks, all 23 Q3 phases, intact guards, restored state, a cleared keyed
   marker and the current generation's nonzero snapshot. Run admitted native
   GL scenes and verify continued 2D drawing, mode revocation and resource
   closure. Layout support for 1024 textures alone is not a capability claim.
5. A numeric mismatch or budget refusal must leave healthy 2D running and
   3D software. A stuck engine, corrupted guard or failed restore must close
   both hardware domains and retain the heap and marker. Never delete a
   retained marker automatically. An explicit Control Panel device-keyed
   retry may clear it; a subsequent reboot is required for a fresh attempt.
6. Capture the complete H1 replay separately from its world/entity prefix.
   With the current audited ADD restriction, full H1 contexts use software;
   this must not be reported as full Quake III hardware acceleration.
7. A subsequent boot without `3d=probe` must again advertise no hardware 3D:
   qualification is never persisted. The lead records image hash, serial and
   disk logs before making a silicon qualification claim. Codex ran no QEMU,
   image build or hardware test for this work.

## f7-unify2 integration audit

The integration preserves this design's source-derived register sequences,
Q1-Q4 gates and reduced capability snapshot. The shared service already has
the `whole_context_fallback` field and implementation; reuse them at their
existing location and remove the duplicate block produced by the old-branch
auto-merge. Main's lifecycle, download, scanout and revocable owner hooks
stay intact. No public ABI or SDK header changes are required.

Main's shared feature mask now includes stencil. Pin the private SiS mask to
the original seven pre-stencil operations (`R3D_FEATURES | R3D_TEXTURE1`)
in the validator and capability snapshots. The differential test retains
two-stage coverage and explicitly refuses both stencil bits without emission.
Do not advertise stencil through a widened common constant.

The scratch service has grown beyond the checked kernel heap request limit.
Qualification now uses the existing `desktop_buffer_alloc`/`MM_IO_REQUEST`
path from main's Savage owner, including allocation prefixes, page rounding,
backend staging and retained quarantine storage under the unchanged 32 MiB
render3d ceiling. Services, shadows and temporary mip staging share that
accounting. The owner model enforces the heap limit, verifies exact paired
page frees and zero live page charges on every healthy boot outcome, and
preserves retained storage on the stuck-engine path. No heap limit or VRAM
reservation is increased.

The unified GL family table selects the SiS fixture through
`GL_KERNEL_FAMILY_SIS300`; its standalone H1 runner delegates to the same
test class. The fixture retains copied presentation and three H1 scenarios,
without Savage-specific scanout or T23 lease assertions. Prefix success
remains separate from the complete-frame ADD fallback. The kernel host list
includes both the backend/owner tests and the H1 entry point.

Primary-source recheck: the Mesa archive SHA-256 above matches the local
read-only copy. `sis_context.c:242-250`, `sis_context.h:425-434` and
`sis_tris.c:123-149` confirm the unit/level limits, twenty-entry queue margin
and final ARGB write. The Linux and X.Org sources below were fetched at the
pinned refs using the GitHub connector; hashes cover the exact returned UTF-8
text, including terminal newlines, and its Git blob identities were verified.
These are integration snapshots, separate from the original snapshot hashes
above.

| Rechecked primary source | SHA-256 |
| --- | --- |
| [Linux v6.12 sis_accel.h](https://github.com/torvalds/linux/blob/v6.12/drivers/video/fbdev/sis/sis_accel.h), shared 8240 queue/idle rules | `a4f9b1da886991ef675415ac7d0647bece5a3445aef2e375300267d99b12dd2d` |
| [Linux v6.1 sis_mm.c](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/sis/sis_mm.c), allocation/ownership rather than submission | `ce0bf3601179fcfb05b1b11e4c3e41de4b50184a48f246d4d43c65e3cc0dfded` |
| [Pinned X.Org sis300_accel.h](https://github.com/freedesktop-unofficial-mirror/xorg__driver__xf86-video-sis/blob/0f50f8c3db2b9f1c9d4ecab8ad278e9db6418a92/src/sis300_accel.h), lines 94-119 repeated all-engine idle observations | `b5f48945acd2bd0c4fe5823d310898ecc5181625d93a19d51d6dccefe7bc1854` |

[DRI's SiS status](https://dri.freedesktop.org/wiki/SiS/) still excludes
315/Xabre. The Resource Kit's `wrkc12_1.htm:15-22` was rechecked read-only:
it distinguishes offscreen 2D operations from adapter-specific 3D APIs,
and supplies no SiS programming sequence. No silicon qualification or
expanded hardware support follows from this integration.


## f7-bgqual: background qualification (2026-10-29)

This amendment supersedes earlier notes leaving the background-hook adaptation
pending. `sis3d_boot_diagnostic()` in `sis/sis3d_owner.c` captures the owner and mode and queues an
idle-priority kernel task; it performs no qualification in `record()`. The task
waits for the first desktop-frame notification and refuses a stale generation
before touching the engine. It uses the private shared
`render3d_probe_worker.h`/`render3d_qualify.h` mechanism, following f7-13.

Budgets are five seconds total and 1.5 seconds per gate, including scalar
reference work and scratch preparation. CPU slices yield outside presenter
ownership; hardware scenes retain the existing bounded transactions and
restore proofs. A restored overrun refuses admission, clears the fresh durable
marker with its own bounded background VFS request, and leaves a healthy engine
out of quarantine. An unresolved writer still retains its marker/resources.
The existing `3d=probe` gate, marker identity, formats and silicon restrictions
are preserved. Qualification scratch is page-backed and charged with backend
residency under the existing render3d RAM ceiling.

SiS300 keeps **current-mode-only** qualification: it has no device/layout
raster-evidence cache, and its stop/generation/target-size checks revoke
admission after a mode change. It does not inherit Savage/VIA's cached Q2/Q3
results. A short Q1 recheck cannot establish an unmeasured full-size target.
The host owner fixtures cover deferred execution, stale queued work and
restored budget refusal; backend models remain host evidence, not silicon
qualification. See [research and validation](../validation/f7-bgqual.md).

## fx-gpugates: functional admission supersedes evidence holds

The owner's driver rule 1 and fx-gpugates supersede historical requirements in
this record to wait for a board, tester, qualified profile or pixel-reference
result. Implemented paths attempt bring-up on the running machine. Successful
command completion and safe ownership/restoration authorize use; bounded hangs,
bus faults and memory-containment failures quarantine the affected path for this
boot and keep unproved writers' resources retained. Attempts and fallback causes
are recorded. Comparisons and field reports remain diagnostics.

This amendment does not complete an absent port or invent a hardware capability.
Upstream chip tables describe programming differences, not tested-board lists;
explicit user settings and live resource/protocol checks still apply. See the
[source/decision record](../validation/fx-gpugates.md) and the family ledger in
`config/hardware-support.json` (implementation tiers are independent of report
status).

SiS 300 uses live 2D/3D bring-up, memory guards and timeout quarantine; precision comparisons are diagnostic. SiS 315 remains software-only for 3D because that port is incomplete. This amendment does not turn its potential descriptor into a hardware provider.

## fx-gpuhist round 26: conversion inside the family's copy

A 16-bit R5G6B5 client on a 16 bpp desktop of the other layout (X1R5G5B5) is not blitted: the 2D engine's ROP copy
(`sisCopyBuffer`) cannot convert. `sis3d.c sis3d_mesa_present_cpu` (called by `mesa_owner.c` with a `drm_convert_copy` sink) waits for the all-engine completion of an owner section
(`wait_queue` completion, the counterpart of `SiSSync`), reads the plane through the owner's claimed linear window
(`sis3d_device.view`, the mapping `memory.read/write` use) and calls `drm_convert_copy`; the screen is only written. The
layout never reaches the owner in production (`sis_mode_supported` publishes 16 bpp as R5G6B5 only): the path closes the
class. Record: `docs/validation/fx-gpuhist-r26-A2-convert.md`.
