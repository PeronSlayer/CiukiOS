# fx-tdfxops: FIFO containment and Mesa OPEN ownership

The lane is incomplete. The final integration preserves production
split-scanline SLI/forced-FSAA on independently owned VSA-100 dies and
composes reset retirement with returned resident heaps and shared DRM.
Saved continuation 12 connects original custom DAC transactions to the
kernel; fx-tdfxfin also replaces built-in DAC detection transcriptions with
complete original Glide routines. Explicit GL/WGL multisample semantics,
the remaining whole-init port, custom-only-DAC front/capability selection,
exact LFB access events and inherited active SLI/AA adoption remain open.
The final-round section supersedes earlier implementation remainders only
where stated. Earlier evidence tables are historical.
Design and primary-source links: [tdfx-ddx-port.md](../design/tdfx-ddx-port.md),
section fx-tdfxops. Complete historical obligation audit, exact commands,
sandbox exclusions and lead reruns: `build/codex/tdfxops-report.md`.
Current integration evidence: `build/codex/tdfxfin-report.md`.

## Source identity

The primary copies read for this change are already vendored; no source is
newly imported and no upstream file is modified.

| File | Version | SHA-256 |
| --- | --- | --- |
| `src/tdfx_priv.c` | xf86-video-tdfx 1.5.0 | `5a3a60ef1028ee9b00788989a258a6b41fd36e6340ca9891b227e374176d3bbc` |
| `src/tdfx_driver.c` | xf86-video-tdfx 1.5.0 | `b4f63b0c079a08f39461fe9624ef4cfecf710e263151226c7d674d1be3f551f2` |
| `src/tdfx_sli.c` | xf86-video-tdfx 1.5.0 | `68464f24b0de6e6de3b461e5d14e9cc7de0eb25ce84a93613f0120f3f8d3094d` |
| `glide3x/h5/minihwc/linhwc.c` | Glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee` | `7fc7d0bcd5f01b4bb29e8d1afaaa7ec78feddf14c6ff177a6fa510596029c1fe` |
| `glide3x/h5/minihwc/lin_mode.c` | same | `0d9d395f4300392dfc2088af816bc6fa562b6ea10f883a2d8545269f79c7fe9b` |
| `glide3x/h5/minihwc/minihwc.c` | same | `97c9da18ab31a6e5e7b496c06c84a9feca30d47489940b001ba416c37a9c3622` |
| `tdfx_drv.c` | Linux v6.2 | `d0d1d3b8ee9efac98f2abf4e6a6cb888797c93dcf599377556f4a5eb6f3eb498` |

Web research reached the official Mesa archive and Mesa 8.0 release notes
(which record removal of tdfx/DRI1). The pinned GitHub/Linux and X.Org fetches
returned tool access errors. Register and lifecycle decisions use the exact
local primary-source bytes above, not search snippets or a newer driver.

## New coverage

`test_tdfx_mesa_platform.py` runs the production platform and FIFO transport
under ASan/UBSan. Its register-model fixture `tdfx_fifo_bounds_test.c` covers
PCI FIFO room and command completion with advancing, frozen and reversed
clocks; dead MMIO; no MMIO or VRAM write after detected failure; retention
of the enabled command FIFO after an unproved drain; and refusal of a second
submission to that retained FIFO. Successful submissions retain their original
DDX install/NOP/shutdown protocol.

The platform fixture no longer supplies a pretend presenter owner around OPEN.
OPEN itself must acquire it; refused/stale acquisition touches no registers,
and an unreadable scanout preserves the previous owner snapshot and unlocks.
The existing concurrent desktop/two-submitter test still checks 2,400 balanced
FIFO lends/returns with no unlocked register access or overlap.

## Verification

Commands ran with `nice -n 19`, `ASAN_OPTIONS=detect_leaks=0`,
`CIUKI_SKIP_H1=1`, `CIUKI_SKIP_I386=1` and `CIUKI_DDX_NATIVE_ONLY=1`.
Scripts that explicitly enable LeakSanitizer were left unchanged. Exact
commands and per-command logs are in the report.

| Check | Result |
| --- | --- |
| Final `test_tdfx_mesa_platform.py` | 2 tests pass: FIFO fault fixtures and concurrent/refused/fault/transport cases |
| Final `test_tdfx.py` | 3 tests pass, including lifecycle scenarios and target objects |
| `test_tdfx_ddx.py` | 3 tests pass; 45 native golden digests, 45,801 model checks; target i686 objects without FP/SIMD; i386 execution excluded |
| `CIUKI_DISPLAY_ASAN=1 test_tdfx3d.py` | 4 tests pass under ASan/UBSan, leak inspection excluded by invocation |
| `test_mesa_tdfx.py`, independent `--ubsan`, final `--compile-only` | Pass; complete client sessions and kernel/Linux export and duplicate-symbol checks |
| `test_xddx.py`, `test_presenter_display.py` | 11 and 16 tests pass |
| Focused `test_render3d.py` | 9 tests pass: service, worker, atomic admission, scheduling, shared transport, deadlines, encoder capabilities, registry and target objects |
| `test_display_driver_model.py`, `test_display_driver_names.py` | 18 and 4 tests pass |
| `host_kmod_tests.sh --skip-h1` with relevant group selectors | 12 groups pass: tdfx/tdfx3d, native entries, render3d/lease epoch, probe worker, handback, attempt adoption, xddx, links, kernel compiles and add-in lifecycle |
| `host_kernel_tests.sh --abi` | 5,225 contract checks pass; 126 devctl commands and 130 desktop opcodes checked; i386 runtime probe unavailable, target/native oracle used |
| API reference generation and `--check`; log schema `--check`; `test_testerlogs.py` | Pass; 14 log-collector tests; no generated API/schema change |
| Ledger generate/check, current-family check, `test_hwledger.py` | Pass; 114 families, 874 ID entries, 16 tests |
| Regression sensitivity against pristine HEAD | Both new fixtures detect the original ownership defects (expected assertion failures) |

Voodoo kernel, page and DLL staging suites pass with their documented i386
exclusions. The Glide model and Mesa selection suites fail at their forced
LeakSanitizer teardown in the sandbox. Voodoo Direct3D's ASan run additionally
hits that restriction; its independent UBSan run has only the pre-existing
patch-pin failure below. The front-DLL runtime is entirely skipped. These are
not complete Voodoo runtime results.

The broad shared renderer run and broad kmod run were interrupted when they
entered long unrelated Savage/Radeon raster replays; neither has a full-suite
pass. The focused shared and module groups above completed separately. H1
and i386/LeakSanitizer rerun commands remain explicit in the report.

## Outstanding implementation

- VSA-100 slave resource claims, decode/BAR relocation, complete original
  non-DRI Glide slave/SLI/AA execution and verified rollback, connected to Mesa
  tdfx and its WGL present path. Current production still renders on the master.
- Original DDX reset recovery with retained 3D context/resource invalidation,
  bounded reset timing, register restore and idle proof, without changing mode.
- Verifier support for upstream tiled/compressed/multibase textures; the current
  grammar still refuses them. Full upstream feature completeness is unproved.
- Full Voodoo1/2 Glide/fxMesa runtime, WGL/H1 and LeakSanitizer reruns outside the
  sandbox; sandbox exclusions are verification work, not implementation decisions.
- The pre-existing Wine graphics patch/payload pin mismatch: HEAD's
  `ciuki-platform.patch` hashes to `9d007e1c6b1e530d481c01e2868be2480a1226b190897a47d82c9b24681aa19c`,
  while HEAD's `config/wine9-d3d.json` records
  `a81da83c42f53e912e9d87d12e0f7c54735994669796ff13bc2ad855d3a9610c`.
  The independent UBSan Voodoo Direct3D suite reproduces that mismatch;
  the pin needs reproducible payload builds, not a hash-only edit.

No QEMU, systemd scope, image build, commit, merge or diary edit is part of
this lane. No public ABI/SDK header changed, and no new panic path was added.
Hardware-support tiers are not promoted; the generator records the new platform
containment evidence and preserves VSA-100's partial status.

## Continuation: whole original routines and texture admission

The continuation adds three host-testable portions, in the requested order:

1. Complete original Glide VSA-100 slave setup, SLI/AA configuration and
   render-mask routines, compiled into the DDX port with checked owner
   callbacks. This is a programming primitive: production slave resource
   claims, rollback, command delivery and resolved present remain missing.
   The current production Mesa path still uses the master chip.
2. The complete original DDX ResetFifo primitive, with bounded reset delays,
   raw idle proof and readable 2D state restoration. Its host fixture recovers
   a hung model and draws again without changing scanout. Automatic recovery
   in driver.c and complete 3D invalidation are still missing.
3. Original Glide size/base/tiled-offset routines at the Mesa verifier's
   containment boundary. Valid compressed, tiled, split, multibase and TBIG
   layouts are admitted; hostile footprints remain atomic refusals. The
   previous larger-texture base arithmetic is corrected to Glide's 256 anchor.

Source-by-source decisions and links are in the design continuation.
`third_party/glide3x/ciuki/PATCHES.md`, its UPSTREAM/NOTICE record, the DDX
PATCHES/UPSTREAM record and the release-source notice inventory identify the
copied units and licences. No original vendored source is changed, no `.c`
file is included, and no public ABI/SDK header or panic path is added.

The ledger is regenerated through `scripts/hwledger.py` with the actual
primitive/integration distinction; VSA-100 remains partial. The round-1
obligation audit in the report is retained, with a continuation disposition
table and fresh command/results table. That report records sandbox-only
LeakSanitizer/i386/H1 omissions and exact lead reruns. This is not a claim
that the lane or operational dual-chip driver is complete.

Fresh continuation evidence: the final Napalm suite passes two tests,
including 1,512 independent layout sums; the final DDX suite passes four
checks (45,801 model assertions, all 45 native golden traces and i686
symbol/FPU audits). The original Mesa/Glide sessions and new texture
validator fixtures pass ASan/UBSan and the independent UBSan tier. Driver,
platform, 3D-owner, unified xddx, presenter, focused renderer, five selected
kmod groups, ABI, API reference and ledger checks pass. The log schema was
regenerated for one additional declared code literal; its check and all 14
collector tests pass. No implementation tier is promoted.

The Voodoo Glide/model and Mesa/selection suites remain non-green at forced
LeakSanitizer teardown in this sandbox; their script defaults are preserved.
The Voodoo Direct3D UBSan suite still fails only its existing Wine patch-pin
check. i386/H1 runtime is omitted as instructed. Exact invocations, results
and outside-sandbox commands are in the report's continuation tables.

## Continuation: production slave ownership and reset callers

The new binding calls the original `mapSlavePhysical` through
`tdfx_port_napalm_map` at production activation. Before its first PCI write,
all slave BAR0 decodes (32 MiB each) and the shared slave framebuffer decode
are exclusively claimed; only the required register pages are mapped.
COMMAND writes exclude W1C STATUS bits; readback excludes immutable BAR type
bits and the low FabID byte of `cfgInitEnable`. Failure and stop restore the
saved COMMAND, BARs, init and decode values before releasing claims. Failed
rollback or a live inherited slave FIFO retains the affected authority.
The DDX and firmware picture remain on the master. No SLI raster/present
claim follows from this ownership step.

The production 2D/FIFO failure path now calls the original DDX `ResetFifo`
with its bounded waits. A checkpoint taken before lending FIFO 0 supplies
the desktop's readable 2D state and Y origin; the original `TDFXInitFifo`
restores FIFO dispatch after a loan. Raw completion and state readback must
pass before CPU safety is restored. The interrupted command/fence still
fails and keeps its partial-damage receipt. The presenter acknowledges the
completed reset, invalidates the video cache epoch and permits subsequent
batches without a mode change. Failed reset keeps quarantine and claims.
Guard failures keep their original containment policy.

Native/DRM users are invalidated before reset. A reset epoch rejects an old
Mesa borrower before any access; repeated loss notifications do not charge
the recovered desktop again. Existing 3D contexts remain lost and their
allocations/markers retained. Fresh 3D service admission after reset is still
required; the reset caller does not silently clear that loss.

Primary sources remain the pinned [Glide board implementation](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c),
[Glide render masks](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsst.c),
[xf86-video-tdfx 1.5.0](https://www.x.org/releases/individual/driver/xf86-video-tdfx-1.5.0.tar.bz2)
`tdfx_priv.c`, and the complete [Linux v6.2 legacy module](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c).
The pinned GitHub files were read through the connector; the official Mesa
archive index was read online. The Resource Kit display-driver section was
read from the owner's read-only copy; it describes fallback, not SLI/reset.
No original upstream unit or generated compilation view changes here.

Coverage is in `tdfx_test.c` (two/four-die claims, assignment rollback,
resource/map/write/rollback failures, live slave writer, recovered and failed
reset, borrowed desktop context and the real Mesa transport failure),
`tdfx3d_owner_fixture.inc` (native/DRM invalidation and retained unproved
claims), `tdfx_mesa_platform_test.c` (epoch rejection/idempotent loss), and
`fbdev_test.c` (completed-reset acknowledgement, failed acknowledgement,
partial receipt and cache invalidation). Exact final commands, results and
outside-sandbox reruns are in `build/codex/tdfxops-report.md`.

## Continuation: individual-chip readback and fresh 3D admission

This section supersedes the earlier outstanding fresh-admission statement.
A completed original DDX reset now invalidates and retires the old service,
restores its full 3D baseline with a fence and independent 2D check, returns
its claims, and starts fresh background qualification at the same mode.
The worker preserves the handle/fence counters; old queued jobs and contexts
are never replayed. A failed reset/restore, guard violation, stale epoch or
mode, or live DRM request keeps admission closed. Marker errors remain
diagnostic under fx-gpugates. The Mesa platform clears its loss latch only
when a newly admitted owner has a different reset epoch.

Same-mode retirement also invalidates the transport's staged request epoch.
Fault-injection fixtures revoke after a control's copy, while it waits for
service ownership and before worker dispatch: all return EIO before any
client control. A fresh request succeeds. The real retirement advances the
epoch; exhaustion cannot wrap into an old identity. No wire record changes.
The TDFX pending callback reports initial/fresh Q1-Q4 as transient until the
worker completes. The source comparison is Linux v6.2
[`drm_ioctl.c`](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/drm_ioctl.c),
whose file identity remains held across copy and dispatch.

The complete original Glide `minihwc.c` readers and sample accumulator are
compiled into the existing kernel Napalm object. This adds the previously
missing per-chip BAR/SLI/AA readback transaction. The platform adapter
preflights owned extents, address/stride fields, scratch separation and
actual per-row sample contributors. It latches access errors and runs an
independent restore/readback transaction. An unsuccessful read never
publishes its partial result; failed rollback never authorizes release.
The original vendored bytes and hashes remain unchanged. The generated
view and listed source adaptations are checked and recorded in the port's
PATCHES/UPSTREAM records.

Primary sources rechecked online through the GitHub connector:
[Glide minihwc.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/minihwc.c)
(readers and `hwcAAReadRegion16`),
[lin_mode.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/minihwc/lin_mode.c)
(slave setup/mux),
[gsst.c](https://github.com/sezero/glide/blob/2f226f0f9225ce8ee83e6a4a7042981e719d19ee/glide3x/h5/glide3/src/gsst.c)
(render masks), and
[Linux v6.2 tdfx_drv.c](https://github.com/torvalds/linux/blob/v6.2/drivers/gpu/drm/tdfx/tdfx_drv.c)
(legacy registration, no family reset/resolve ioctl). The official
[Mesa 7.11.2 archive](https://archive.mesa3d.org/older-versions/7.x/7.11.2/)
was reachable. Hash-checked DDX 1.5.0 `TDFXResetFifo`/`TDFXSyncFifo` and
Mesa's required `grDRI*` calls were read locally. The read-only Windows 98
Resource Kit display overview was read again; it supplies fallback policy,
not an SLI or reset programming sequence. No private text is redistributed.

SLI rendering and both presentation paths are still incomplete. The new
readback API has no production Mesa caller; the DRI client, verifier and
transport still run the master-only geometry path. Complete multi-chip
command/buffer ownership, resolved present and handback remain mandatory.
No ledger tier is promoted. The report's continuation records exact final
host commands/results, sandbox reruns and every remaining implementation
item; it makes no LANE COMPLETE claim.

Final post-retirement-race checks pass: 11 focused shared renderer tests,
all four TDFX 3D tests, the completion/arena regression, and all 13 selected
kmod export/family/native-entry/unbind/lease/worker/handback/compile/add-in
groups with H1 omitted. Canonical i686 compilation covers 19 production
objects and 241 unique external definitions. Final schema, API reference,
native-layout (zero stale/unclassified records) and whitespace checks pass.
ABI target/native checks also pass; the i386 runtime remains an outside
sandbox rerun. Sanitizer overrides and exact commands are in the report.

The broader renderer/default-kmod attempts were explicitly interrupted in
unrelated raster matrices; they are not passing full-suite evidence. The
default kmod attempt also reports the Savage flip-fixture assertion at
`tests/host/savage2d_test.c:1061`. All 101 project compilation dependencies
of that test are byte-identical to HEAD; none of this lane's changed files
is compiled into it. No Savage code/test was changed. That failure, forced
LeakSanitizer teardown failures and the existing Wine pin mismatch remain
explicit in the report, together with outside-sandbox commands.

## Continuation: reversible mode state, final resolve packing and audited gaps

The new private `tdfx_port_napalm_begin/end` wraps the complete original
Glide mode routine with readable PCI/IO and VGA state capture, exclusive
selection of each shared VGA decoder, all-chip idle/FIFO checks and verified
restoration. A failed restore retains valid state for an independent retry.
The model covers all accepted original SLI/AA mux branches, 637 begin-failure
positions, 629 handback-failure positions, enabled rings, permanent access
failure and frozen/reversed clocks. This is a dependency, not a production
SLI owner. Write-only DRAM commands are not replayed as saved registers.

All nine original final output packers and the complete `hwcAAReadRegion`
format/dither dispatcher are now compiled into the DDX object. Caller-owned
component/output storage replaces allocation and hardware access in this
phase. The listed adaptations fix signed-mask shifts, final-row pointer
arithmetic and the RGB1555 dither red shift. Independent integer pixel-format
checks cover 72 combinations of source/output format, sample count, dither
and padded rows, plus atomic refusal. Original bytes, notices and versions
are retained; exact adaptations are in the Glide PATCHES/UPSTREAM records.

Mesa's tdfx colour spans now lock their actual read/draw renderbuffer; the
read selection no longer follows changes of the draw buffer. The full
Mesa/Glide/DRM chain checks distinct linear-front and tiled-back images on
all family identities. WGL windowed/fullscreen and clipped presentation
checks pass with the explicitly requested H1 omission.

Glide front DLLs now raise noncontinuable missing-entry/library errors in
the calling process instead of supplying zero results for unavailable APIs.
The native loader fixture exercises the real 32-bit wire on a low-address
native stack; generated PE thunks, imports, exports and payload reproduction
pass. The i386 runtime remains an explicit lead rerun.

Two independent Wine 9 graphics builds produced byte-identical DLL payloads;
`config/wine9-d3d.json` records those bytes and the actual current patch.
Intermediate static-archive hashes differ; the PE streams are identical and
both symbol audits have no duplicate external definitions. Scratch sources
and objects were removed. Runtime qualification stays false. The historical
absence of authored DirectDraw COM creation is superseded by the current
base's `ddraw/com.c` and board-initialization path; fresh COM/factory tests
cover these existing paths, including refusal and reference cleanup.

The full tdfx/DDX/platform/Mesa suites, WGL subset, selected kmod groups,
shared xddx/presenter, focused renderer and ABI/schema/API/layout/ledger
checks pass. The final target audit compiles 72 port objects, exports only
35 `tdfx_port_*` names, and finds no FPU/SIMD instructions. Two broader
Voodoo suites fail at their forced LeakSanitizer teardown in this sandbox;
their defaults were preserved. Exact commands/results and lead reruns are in
`build/codex/tdfxops-report.md` (continuation round 5).

Production SLI is still incomplete: the DRI client reports one chip; the
verifier and transport use the master's resources; the new mode and packing
APIs have no production paired-render/present caller. Full slave state and
resource authority, per-chip rendering/storage, resolved fullscreen/windowed
present and complete pair handback/reset remain mandatory. No ledger tier is
promoted. The Voodoo1/2 original-init/INI and LFB/model gaps also remain.


## Continuation round 6: per-die transport and production handback

The production single-chip submission now uses the group transport which
can coordinate independently owned one/two/four-die streams. The complete
board is preflighted and snapshotted before the first write. Each die's
FIFO/stream position and counters remain independent. No FIFO is disabled
or desktop state restored until every participant in that chunk completes;
failed completion retains ownership. Grammar errors in a late packet,
aliased die interfaces, inherited FIFO1 and inaccessible saved registers
refuse before any write. Readback detects a failed desktop-state restore.
This is the transport dependency; **the production multi-chip caller and
SLI pixel paths remain incomplete**.

Actual driver FIFO lending, reclaim and PCI assignment handback now prove
STATUS and both FIFO enable/depth pairs idle on every discovered die. A
failed proof or failed PCI rollback retains all mappings/claims and clears
CPU safety. The partial-start cleanup stops the master's DDX FIFO before
assignment rollback; the prior order kept that FIFO enabled during a
whole-board proof. Fixtures cover a busy slave, enabled FIFO1, queued
FIFO1 depth, failed lend/reclaim, and failure after each of four selected
PCI rollback writes (including writes that already reached the model).

`tdfx_fifo_group_test.c` uses independent register/VRAM fixtures for every
die, checks distinct packet effects, all-die completion and retirement
order, unequal stream lengths/chunking, frozen/reversed clocks, dead MMIO,
failed restore, retained rings and atomic malformed-tail refusals. The
Napalm fixture additionally faults each raw-idle read and every die's
STATUS/FIFO0/FIFO1/depth controls. These are command/ownership fixtures,
not a model of SLI triangle rasterization, FSAA or silicon timing.

Source versions, decisions and exact links are in the matching design
continuation in `tdfx-ddx-port.md`; Glide's PATCHES/UPSTREAM records describe
the private raw-idle entry. No upstream programming unit was rewritten,
newly vendored or included as a `.c` file. No public ABI/SDK header changed.
The VSA-100 ledger basis records these host results through hwledger and
retains its existing partial tier. Exact fresh commands, failure/skip
results and outside-sandbox reruns are in `build/codex/tdfxops-report.md`,
round 6. No image, QEMU, systemd scope, Git index/commit/merge or diary edit
is part of this continuation.


## Continuation round 7: production split-scanline SLI

The complete Mesa 7.11.2 tdfx/Glide3x client now reaches every VSA-100 die
through the real owner, platform and group transport. Each slave has an
independently reserved/mapped framebuffer decode and FIFO; textures are
replicated, while colour/depth rows are packed according to the original
Glide masks. Original `initSlave`, `_grEnableSliCtrl`, individual-chip
`hwcReadRegion*` and final packer bodies run whole. Both fullscreen and
clipped-window present resolve those actual per-die attachments. Cross-die
swaps and presentation are CPU copies, not GPU blit evidence.

The full source comparison, pinned links and ownership decisions are in
[the design continuation](../design/tdfx-ddx-port.md#fx-tdfxops-continuation-7-operational-split-scanline-mesa-provider).
In particular, upstream DRI and DDX force one logical chip; non-DRI Glide
supplies the actual multi-chip programming. CiukiOS keeps that logical DRI
screen and uses its checked kernel platform to translate attachment storage
and invoke the original masks. A private topology query supplies Glide's
original physical identity field. Read-only capability contexts have no
live kernel client and do not send this query. No public ABI/SDK changed.

Host register fixtures cover two/four dies, 16/32-bit colour, original slave
init/rollback and reset faults, independent memory/texture deliveries,
colour/depth fastfill, both Y origins at odd heights, LFB round trips, swaps,
fullscreen/clipped-window output, malformed-tail atomic refusal, failed
entry and retained slave writers. The actual `mesa_platform.c` fixture also
proves presenter/FIFO authority around original gather/pack calls. Complete
WGL sessions cover capability contexts, both pixel depths, window boxes,
fullscreen swaps, resident textures, shared contexts, Voodoo5 identity and
software-provider selection when the owner is unavailable. The triangle
model counts delivery; it does not rasterize triangles or prove timing.

Same-mode reset invalidates consumers first, runs original slave reset and
master DDX reset, proves idle and restores readable board state before fresh
service admission. It never resumes old contexts. Failed completion,
rollback or reset retains all resources and closes admission. Unchanged
master PLL values are not rewritten during restoration.

The report's round-7 table records exact sequential nice-19 commands and
results, including corrected development failures. Target namespace and
`nm` duplicate-symbol checks, no-FPU audit, ABI, log schema, API reference,
ledger and layout checks accompany the family/shared/module suites. Default
LeakSanitizer in the Voodoo Glide/model and Mesa selection scripts still
fails at sandbox teardown; the scripts were not weakened. H1/i386/default
sanitizer commands are listed for the lead's outside-sandbox rerun.

Remaining implementation: multisample visuals/production FSAA; Voodoo1/2
whole-source initialization, the non-Linux INI DAC parser/executor, exact
arbitrary LFB lock-pointer write tracking and the iterated-alpha/W LFB fog
model discrepancy. Inherited active SLI/AA firmware states retain their
existing refusal; no new evidence promotes that path. The ledger remains
partial. There is no new owner decision or evidence waiver. No image,
QEMU, systemd scope, Git index/commit/merge or diary edit was performed.

## Continuation 8: original FSAA configuration and LFB fog model

This continuation completes two FSAA dependencies, not production FSAA:

- `tdfx_port_napalm_aa_plan` captures the pinned original Glide jitter
  tables, old/new topology and table-remapping blocks, `_grAAOffsetValue`
  and `_grEnableSliCtrl`. It has no hardware access. Original decimal
  jitter defaults use exact integer 3.4 conversion, including the +8 term
  in `GLIDE_34GETENV`; deprecated binary defaults are not substituted.
- `tdfx_port_napalm_gather_samples` calls the complete original per-format
  readers for independently owned primary/secondary attachments. Actual
  per-row contributors are checked before reading; component sums and the
  sample shift follow the original read/pack interface. Four-chip
  forceOldAA exposes an upstream topology/mask discrepancy and cannot
  return a resolved image with the wrong number of samples.

Original source/version and adaptations are listed in
[tdfx-ddx-port.md](../design/tdfx-ddx-port.md#fx-tdfxops-continuation-8-original-fsaa-configuration),
`third_party/glide3x/ciuki/PATCHES.md` and `UPSTREAM.json`. The jitter block
was compared byte for byte with the pinned primary GitHub file; its hash
is checked by the generator. Original source files and their hashes stay
unchanged. No additional `.c` inclusion is introduced.

Host evidence: `test_tdfx_napalm.py` passes five tests; its focused FSAA
extension passes 120 exact sample-gather combinations, callback failure and
contributor/input bounds. Canonical no-FPU objects and duplicate-symbol
checks also pass. The DDX still passes
45 golden register digests and 45,801 native checks; its 72 target objects
export 42 private `tdfx_port_*` names. Complete paired Mesa/Glide/DRM and
the actual platform fixture pass. These are regressions of production
single-sample SLI, not a multisample production claim.

The manufacturer-manual source decision and exact LFB alpha/integer-W
model checks are in the family's
[continuation 8](../design/f7-family-3dfx-voodoo.md#fx-tdfxops-continuation-8-lfb-fog-source-audit).
The independent UBSan fixture passes on SST-1 and CVG. The repository's
default model test prints both assertion passes and then fails because its
forced LeakSanitizer cannot inspect threads in this sandbox. Its leak
policy was preserved, so this is not a full default-policy test pass.

The affected-area suites, selected four kmod groups with H1 omitted, ABI
(5,225 target/native checks), API/schema/layout and generated-ledger checks
are recorded with exact commands/results in report round 8. Unchanged
baselines from round 7 were not repeated, following the owner's verification
speed rule. H1/i386/default LeakSanitizer reruns remain explicit lead work.

Remaining implementation: live multisample selection, secondary attachment
allocation, per-sample draw/transfer/swap/resolve and WGL presentation;
whole-source Voodoo1/2 initialization and custom INI DAC parser/executor;
exact arbitrary returned-LFB-pointer store tracking; inherited active
SLI/AA firmware adoption. The alpha/W model discrepancy is superseded by
the manufacturer-source decision above. The ledger stays partial with
only its evidence basis updated through `hwledger.py`; no new operational
capability or evidence waiver is published. No new owner decision is needed.

## Continuation 9: production forced FSAA

The checked Mesa owner now negotiates forced FSAA before its first submission.
`FX_GLIDE_AA_SAMPLE` selects the original 2/4/8-sample modes supported by the
physical one/two/four-die topology; `FX_GLIDE_FORCE_OLD_AA` selects the original
legacy branch. An inconsistent original four-chip legacy topology refuses
atomically. Missing authority or secondary storage returns an error, never a
reduced sample count. Configuration allocates a replacement verifier before
publishing any layout or changing device state.

Secondary front/back/depth allocations lie inside the existing exclusive heap,
with guards and a reduced texture budget supplied before Mesa's texture manager
starts. The original captured AA/SLI controls program every physical die;
secondary address/stride selection follows `gsst.c:2883-2916`. CPU attachment
writes and masked packet-5 uploads reach all owning samples. Swaps preserve each
unresolved sample. Colour reads and both fullscreen/clipped-window presents use
original sample gather and format packing; depth reads select a primary sample.
One-chip VSA-100 now uses the same reversible offscreen snapshot without a slave
BAR relocation. All-die completion, retained faults and fresh-service recovery
remain the existing production policy.

Source/decision details are in [tdfx-ddx-port.md](../design/tdfx-ddx-port.md),
continuation 9. Original upstream units and generated views are unchanged;
Glide/DDX PATCHES and UPSTREAM records describe the live platform connections.
No public ABI or installed SDK header changes, new `.c` inclusion, kernel panic,
image, QEMU, systemd scope, Git index/commit/merge or diary edit is introduced.

Host fixtures cover independent primary/secondary bases and strides, actual
sample fastfill, both Y origins and odd heights, sample-specific readback and
swap/resolve, masked front uploads, replicated software spans, storage failure,
atomic configuration refusals and retained die faults. Complete Mesa/Glide and
WGL fixtures run 12 forced-AA chip/sample/depth combinations, including window
boxes, fullscreen frames, textures and shared contexts. The actual production
platform fixture covers the same legal sample counts under presenter/FIFO
exclusion. These fixtures deliver/count triangles but do not rasterize triangle
coverage or establish silicon timing/CRT behavior.

## Continuation 10: custom jitter and four-chip legacy AA

All 28 `FX_GLIDE_AA{2,4,8}_OFFSET_{X,Y}n` settings now reach the actual
kernel-owned configuration. The copied presence mask and seven-bit values
are checked before the verifier/layout changes; values remain immutable
through physical submit and resolve. Client conversion matches the original
Glide truncation, +8 bias and mask wherever signed-char conversion is
defined. Nonfinite/out-of-range inputs refuse without submissions or
quarantine. Both Y origins consume the retained settings.

The original four-chip `forceOldAA` path had mismatched allocation,
render masks and jitter tables. The listed generated-view corrections now
use its declared four SLI groups/two samples per chip and the existing
two-sample-per-chip jitter tables. No original vendored byte changes.
See [the source decision](../design/tdfx-ddx-port.md#fx-tdfxops-continuation-10-copied-jitter-overrides)
and `third_party/glide3x/ciuki/PATCHES.md`/`UPSTREAM.json`.

Host evidence, sequential nice 19 runs with 900-second per-suite bounds:

- Original FSAA capture/gather: 132 exact format/topology/band/origin cases,
  both legacy/default four-chip jitter tables, access faults and atomic
  refusals. The five-test Napalm suite passes, including canonical objects.
- Actual owner: 38 raw chip/sample/depth/height cases, copied jitter,
  malformed masks/values, both origins, independent sample contents,
  sample-preserving swap/read/fullscreen/window present and resource faults.
- Complete Mesa/Glide and WGL: 16 forced-AA sessions each, including
  two/four-chip legacy AA, custom negative fractional jitter, ten command
  frames per session, textures, LFB and shared contexts; ASan/UBSan and
  independent UBSan pass. Six invalid client jitter inputs refuse without
  submissions. The production platform fixture also passes.
- Four DDX tests (45,801 checks, 45 golden traces, 72 i686 objects,
  42 private exports, no FPU/SIMD), 11 linked-xddx tests, three platform
  tests, 5,225 target/native ABI checks and four selected module groups pass.
- API reference regenerated. The log schema initially required regeneration
  for the 28 setting-name code literals; generation/currentness and three
  schema/filter checks then pass. Layout and 16 ledger tests pass. The
  ledger's evidence basis changes through its generator; tiers stay partial.

Leak detection is excluded only by the explicitly authorized sandbox
invocation; repository policies are unchanged. H1/i386 runtime/default LSan
remain exact external reruns in `build/codex/tdfxops-report.md`. Triangles
are delivered/countable in the model; physical sample coverage, timing and
CRT behavior are not established. Unchanged Voodoo1/2 and presenter/render3d
baselines were not repeated under the verification-speed rule.

**Lane incomplete.** Explicit multisample GL/WGL visual and sample-state
semantics, complete original Voodoo1/2 initialization and INI integration,
exact LFB returned-pointer store tracking, and inherited active SLI/AA
adoption remain. The [ARB multisample specification](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_multisample.txt)
requires sample state and per-sample operations as well as visual counts;
the current tdfx loader has no such bridge. Microsoft's
[GetWriteWatch](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-getwritewatch)
reports written pages, so it cannot supply the missing ordered byte/word
store events. These are implementation gaps, not requests for decisions.

The report records final exact commands/results and unsandboxed LSan/i386/H1
reruns. Unchanged Voodoo1/2 baselines are carried from the previous round, not
rerun or claimed as new evidence. Remaining implementation: explicit multisample
visuals and arbitrary jitter overrides; original whole Voodoo1/2 init units;
original custom INI parser/executor connected to DAC detection/clocks/video;
exact arbitrary returned-LFB-pointer store events; inherited active firmware
SLI/AA adoption. The lane and the ledger's VSA-100 OpenGL tier remain partial.

## Continuation 11: original INI parser, executor and client CFG fallback

The original non-Linux SST-1 and CVG parser helpers, complete six-operation
DAC interpreter and complete 100-attempt detection search now compile from
the pinned original source through hash-checked generated views. Source
files, primary links, every safety/platform adaptation and license notices
are recorded in [the design continuation](../design/tdfx-ddx-port.md#fx-tdfxops-continuation-11-original-ini-parser-and-executor)
and `third_party/glide3x/ciuki/PATCHES.md`/`UPSTREAM.json`.

Actual Glide clients use the file/CFG fallback after the process environment
and CVG registry; SST-1 keeps its separate `[CFG]` casing and no Voodoo2
registry lookup. File discovery accepts explicit overrides and semicolon
search paths; CVG preserves the original `.var` priority and accepts the
documented `.ini` alias. Bind/unbind owns and retires the cache. Every new
compilation-view input participates in the DLL payload cache hash.

Host evidence for this continuation:

- Four native ASan/UBSan tests cover both complete original parser variants,
  actual binding/environment/registry/file precedence, file discovery and
  cache retirement, exact six-operation DAC traces, matching-key retries,
  callback faults, every allocation failure, malformed fields/integers,
  NUL/oversize input, all 16 stack entries, underflow/overflow before access,
  256-command lines, 2,000 hostile inputs per variant and concurrent instances.
- Both reusable parsers compile with canonical kernel i686 flags and have
  no FPU/SIMD or CRT allocation/tokenization/scanning import. This is a
  compile check, not a production kernel caller.
- Four Glide client PE profiles, four game DLLs/two front DLLs, and both
  Mesa modules compile/link. `llvm-nm` checks every new external against
  all companion Mesa core/fx/glue/Glide archives. The included `.c` file
  does not add a duplicate external symbol. Module exports/imports stay
  within their established contracts.
- Focused DLL payload import, reproducibility and cache tests pass without
  building a disk image. Target/native ABI checks pass; its unavailable
  i386 probe remains a lead rerun. Selected module groups pass.

API reference generation and the schema/filter checks pass. Schema
regeneration adds seven code literals; record tags, patterns, keys and
enums do not change. The ledger basis is regenerated through `hwledger.py`,
with every admission tier unchanged. Its edited prose required refreshing
one existing native-layout reference fingerprint; action/folders/reason
are unchanged. The final inventory has zero unclassified or stale entries.

The sandbox invocations explicitly use `ASAN_OPTIONS=detect_leaks=0`.
Repository scripts that force leak detection were not weakened or run with
it disabled. Full i386 Glide/Mesa execution, default LeakSanitizer and H1
remain external verification, with exact commands in the report. Earlier
tdfx/SLI/presenter/renderer baselines were not repeated.

**Lane incomplete.** The kernel still uses `voodoo_hw.c` initialization
transcriptions. Custom DAC scripts currently execute on checked native
callbacks only: their original remap/reset/idle, detection, graphics/video
clock and video-mode transactions have no production caller. Explicit
GL/WGL multisample semantics, exact arbitrary LFB returned-pointer store
events and inherited active SLI/AA adoption remain unchanged implementation
gaps. No new admission tier, physical raster/timing or handback evidence.


## fx-tdfxfin final integration

The integration retains the family's original-source DDX reset, slave/SLI,
forced-FSAA, sample resolve and texture-verifier paths beside the shared DRM
and display interfaces. The parked-heap lifecycle now retires after reset
without writing returned mappings. Active heaps retain the complete saved
baseline/fence/2D proof before retirement and fresh qualification. The
system-GL caps and resident-release hooks remain connected.

The saved continuation-12 custom INI requests already have a production
kernel caller and per-session ownership. The final round also connects the
original built-in ICS/ATT/TI detection routines for both Voodoo Graphics
and Voodoo2, replacing those detection transcriptions. New native fixtures
cover all six chip/DAC combinations, absent identity, exact restoration,
and failure at every callback; failed calls publish no DAC type. The
remaining initialization routines are still transcriptions.

Primary sources, adaptations and method boundaries are in
[the design record](../design/tdfx-ddx-port.md#fx-tdfxfin-original-default-dac-detection)
and Glide's `ciuki/PATCHES.md`/`UPSTREAM.json`/`NOTICE.txt`. Raw kernel/client
and complete Mesa archive `nm` audits cover the added private entry point;
no public ABI or installed SDK header is added. DLL payload reproducibility
is tested without an OS image.

The final report records every exact command, failures corrected during
integration, remaining implementation, and default-policy/i386/H1 reruns
for the lead. Explicit sandbox skips preserve target compilation and all
native portions; the default runners retain every test and sanitizer
policy. No admission tier, physical raster/timing or handback result is
promoted, and no QEMU or image build is part of this continuation.


Final host evidence under the explicit sandbox policy: the corrected full
Mesa/Glide SLI/FSAA and WGL paths pass; five original-INI/default-DAC tests
pass, including canonical arithmetic and raw-nm audits; four tdfx3d tests
and nine affected shared renderer tests pass with ASan/UBSan. The platform
and generic framebuffer fixtures pass, the latter with 69,648 reference
comparisons. All 14 selected kmod groups pass, with conditional/runtime
omissions retained explicitly in the report. The ABI gate passes 5,993
target/native contract checks, 139 distinct devctl commands and 132 desktop
opcodes; its i386 runtime probe is unavailable in this sandbox.

The full presenter sweep times out at 900 seconds. With its supported tdfx
lifecycle selector, 20 of 21 methods pass and the sole duplicate-helper
compile failure is corrected; that method then passes independently with
all render-node credential assertions retained. The collector similarly
passes 29 of 30 methods, then its ingest fixture passes after the generated
ledger is refreshed. API/schema/ledger currentness and the final native
layout inventory pass (zero unclassified/stale entries). LeakSanitizer,
i386 and H1 reruns remain external, with repository defaults unchanged.
These are host results and do not close the implementation gaps above.

## fx-tdfxfin Part 2: original programming and configured preselection

The seven complete original indexed-DAC, built-in graphics/video-clock and
video-mode bodies from each pinned Glide `dac.c` now run in production via
checked kernel callbacks. Native ASan/UBSan fixtures cover both chip
variants/all DACs, exact clock and mode results, nonzero/zero saved state,
every structural callback fault, first/middle/last settling-read faults and
atomic malformed-input refusal. The checked platform seam preserves the
500 ms settling deadline at the original 1024-read clock cadence. Tests
cover clock reversal, frozen-time completion at 200000 reads and suppression
of all accesses/unreset after a deadline error for built-in/custom programs.
Canonical target compilation and raw
kernel/client `nm` audits pass. The original source hashes are unchanged;
the generated-source adaptations are listed in Glide's PATCHES/UPSTREAM.

Front attach uses recorded PCI identity without I/O. OpenGL loads the
matching module and asks its actual INI-aware client for memory information
through a private procedure on the existing module boundary. A native
fixture linked with the production module frontend, loader, kernel owner
and register model proves custom-only detection after default detection
fails, and verifies complete temporary-resource cleanup. Front-loader,
WGL selection and original default/INI paths are covered separately;
full i386 module sessions remain external verification.

Both native custom-only probes pass in the final six-test INI suite.
Compile/link-only registry fixtures for both chips also pass after correcting
the module recipe to use C17 for private glue (`max_align_t`), with GNU C99
retained for upstream Glide. The updated live-session query-preservation
assertions are included in those i386 fixtures; their execution stays external.
The final PE module/nm and reproducible DLL payload tests pass. Presenter,
ABI (5,993 checks), 14 selected kmod groups and collector ingestion pass.
Schema/API/ledger currentness and the final layout inventory pass, with zero
unclassified/stale entries. Default Mesa selection/Glide-model LeakSanitizer
teardowns remain blocked by the sandbox; the separate UBSan WGL/Direct3D
checks pass. No sanitizer default or runtime skip was removed.

Research and exact source ranges are recorded in
[tdfx-ddx-port.md](../design/tdfx-ddx-port.md#fx-tdfxfin-part-2-original-built-in-programming-and-configured-selection).
The full Part 2 verification table, default-policy/i386/H1 commands and
remaining implementation are in `build/codex/tdfxfin-report.md`. Explicit
multisample semantics, other whole original initialization units, exact
returned-pointer LFB access events and inherited active SLI/AA remain
unfinished. The lane is incomplete independently of sandbox exclusions.

## fx-tdfxfin Part 3: further complete original initialization functions

The kernel now executes 40 complete original per-chip Glide functions for
rendering defaults, idle/reset, resolution, gamma tables and relay control,
plus CVG FIFO/LFB locking, silicon measurement, dynamic delay programming,
monitor detection and video shutdown. The complete original register
declarations supply the offsets. Source files, pinned version and every
adaptation are recorded in
[tdfx-ddx-port.md](../design/tdfx-ddx-port.md#fx-tdfxfin-part-3-remaining-original-initialization-bodies)
and Glide's `ciuki/PATCHES.md`/`UPSTREAM.json`. No original vendored byte
changes. The former transcriptions of these routines are removed.

The new native fixture exercises 36 operation/variant cases and injects
faults at every nonrepeating I/O seam and the first/middle/last of repeated
read runs. It checks original chip-specific defaults, gamma entries and
video-reset restoration, FIFO extents/locking, relay handback, silicon
timeouts, frozen/reversed clocks and no post-error callback. Full commands,
results and external default-policy/i386/H1 reruns are in the Part 3 section
of `build/codex/tdfxfin-report.md`; host results do not establish silicon
timing or raster accuracy.

Explicit multisample GL/WGL semantics, remaining whole original register/
information/video/shutdown initialization, exact arbitrary LFB pointer
access events and inherited live SLI/AA adoption are still incomplete.
The family tiers are retained. This section does not claim lane completion.

## fx-tdfxfin Part 4: original register, information and clock lifecycle

The kernel compilation views retain 43 additional complete original
per-chip Glide functions (83 total): register bring-up/shutdown, the
information and memory-sizing dependency closure, clock selection and
video-mode/clock wrappers, CVG buffer allocation and SLI detection. Their corresponding
transcriptions are removed. Original source identities and every platform
adaptation are recorded in Glide's `ciuki/PATCHES.md` (Part 4),
`UPSTREAM.json`, and
[tdfx-ddx-port.md](../design/tdfx-ddx-port.md#fx-tdfxfin-part-4-original-register-and-information-lifecycle).

The native fixture extends to 56 operation/variant cases and 2844 injected
access failures, plus configured/cached information, unsigned conversion,
per-chip mixed-revision policy and optional shutdown-clock scenarios.
All four original allocation layouts retain their 0/0/1/2 field values;
the 2C0Z/2C1Z alias is intentional. Invalid counts and a peer request
without authority are refused. Configured SLI cannot admit a one-board
owner as a working pair.
Missing optional INI entries retain their original false return. The
platform's SST-1 handback requires a separate register/relay/idle proof and
does not claim a missing 30 MHz program succeeded. Mandatory DAC settling
keeps independent supervision before the next ordinary wait interval.
Exact commands/results and default-policy/i386/H1 reruns are in the Part 4
section of `build/codex/tdfxfin-report.md`; the host model does not qualify
physical timing, memory, raster behavior or an OS image.

Remaining implementation: full original video/buffer/timing selection and
floating-point gamma entry points/arithmetic, exact returned-pointer LFB
events, explicit multisample GL/WGL semantics and inherited live SLI/AA
adoption. The existing one-board Voodoo1/2 resource authority is unchanged.
Support tiers are retained; this section makes no lane-completeness claim.

## fx-tdfxfin Part 11: inherited SLI/AA adoption and multisample contract

Host evidence only (chip model, no image or board). `tests/host/test_tdfx.py`
adds five scenarios: `inherited_1`, `inherited_2` and `inherited_4` adopt a
single, two- and four-die board left with snooping slaves, master swap
control, enhanced video, SLI/AA LFB routing, AA depth aperture and misc
control, and running slave DACs/video processors; every die is normalized
by the original disable branch before the DDX, 2D runs on the master, and
stop restores the firmware display and decodes with the normalized
controls. `inherited_write` (one failed `cfgSliLfbCtrl` write inside the
original branch) and `inherited_ddx` (the DDX refuses the kept frame)
restore the complete inherited configuration and slave registers and keep
the firmware path. `topology`/`identity` now prove that probing an
inherited board is read-only and logs no refusal; foreign SLI/AA adapters
are still refused.

`tests/host/test_mesa_tdfx_wgl.py` (and `--sli`, which includes the 32
forced-FSAA sessions) checks the upstream multisample contract in every WGL
session: zero sample buffers and samples, retained `GL_MULTISAMPLE` state,
no 3dfx or WGL multisample extension, and the original `aaCtrl` on every die
while `GL_MULTISAMPLE` alternates between frames. Design records:
[family contract](../design/f7-family-3dfx-voodoo.md#fx-tdfxfin-part-11) and
[port record](../design/tdfx-ddx-port.md#fx-tdfxfin-part-11-inherited-sliaa-adoption-and-multisample-contract).
Exact commands and exit codes are in `build/codex/tdfxfin-report.md`.
