# Kernel compilation views of pinned Glide h5

## fx-tdfxfin Parts 11/12: inherited SLI/AA adoption caller (2026-12-21)

Pin, generated views (`gen/napalm_upstream.c`, `gen/napalm_pack_upstream.c`)
and the 106-function original inventory are unchanged; no original body was
edited for this record.

- New production caller of the original disable branch: the tdfx display
  driver's `board_adopt` (`src/kernel/drivers/video/tdfx/driver.c`) runs the
  complete original `hwcSetSLIAAMode` (`h5/minihwc/lin_mode.c:629`) with
  sliEnable = aaEnable = 0, whose `else` branch (`lin_mode.c:1514-1549`)
  clears every die's snoop, SLI/AA LFB, misc and video controls and kills
  the slaves' DAC and video processor. It runs inside
  `tdfx_port_napalm_begin`'s capture/rollback (`napalm.c`), through the
  driver's checked board I/O, before the DDX reads the master. Every failure
  before commit restores the inherited configuration exactly.
- Device-free evaluation of the same branch: `tdfx_port_napalm_mode` runs
  over `baseline_io`, whose configuration reads and writes are the captured
  firmware configuration and whose register and port accesses read zero and
  drop writes. The result is the configuration that the driver's handback
  restores after commit: the board as Glide's `hwcRestoreVideo` leaves it.
- Part 13 (review r1 findings 1, 9, 10, 11): the DOS native-mode provider
  requires a normalized board; a slave whose FIFO is not idle before
  `mapSlavePhysical` relocation refuses adoption without mutation; the die
  check covers every field the disable branch and X's `TDFXDisableSLI`
  write; probe fills a caller-owned topology that start snapshots once.

Rejected alternatives and sources are in docs/design/tdfx-ddx-port.md and
the family contract (docs/design/f7-family-3dfx-voodoo.md).

## fx-tdfxfin Part 11: returned-pointer LFB trap (2026-12-21)

Pin, generated views and the 106-function original inventory are unchanged.
The kernel READ_BUFFER boundary keeps the Part 9 third-color correction for
its own copied reads. Client patches 0010 and 0011 (listed in
sdk/voodoo/glide/PATCHES.md) are removed: application pointers returned by
grLfbLock now fault into the kernel instruction executor, so the original
CVG Glide3 glfb.c raw-read refusal and grLfbReadRegion swap correction run
unchanged, and no copied value is corrected twice.

## fx-tdfxfin Part 9: monitor roles and third-color storage (2026-12-21)

Pin and original function inventory remain unchanged: 106 complete original
functions from sezero/glide 2f226f0f9225ce8ee83e6a4a7042981e719d19ee.
`generate_init.py` still hash-checks every original input and retains its notice.

- Production OPEN executes both original CVG monitor detectors after both
  original video entries and before paired setup. Its private logical screen
  normalizes the monitor-bearing physical master using gsst.c:820–1005's
  selection rule; no monitor means the original first-card default. Complete
  hardware/parser objects and their callbacks/reserved bases move together.
  The relay remains with the desktop until the presenter grants it. Both
  outputs are returned on failure; complete shutdown restores enumeration
  order. The same selection handles an explicitly SLI-disabled physical pair.
- Original SST-1 `sst1InitSetTripleBuffering` now has its live pre-video caller.
  The actual requested counts cross the copied boundary. Three colors use
  the auxiliary slot; three colors plus auxiliary is unrepresentable on
  SST-1. The original presence-based SST_TRIPLE_BUFFER override is preserved,
  and cannot fabricate an independent depth/alpha attachment.
- Listed generated-view storage corrections to complete original SST-1
  video.c/sli.c: the low-memory FIFO base includes every owned color/auxiliary
  slot, including triple color; original front/back clearing is extended by
  a back clear between original synchronized swaps, returning to the same
  front after three rotations. This clears color 2, which cannot be cleared
  as auxiliary while triple mode is enabled. Checked access/failure latching
  applies to every added use of these original commands. The actual FIFO
  base and mapper spacing are checked before client admission. The nine-bit
  spacing field is bounded before the original register write.
- Lead decision (docs/directives/fx-tdfxfin.md Part 13, item 9): the
  third-colour clear and three-slot memOffset above stay as recorded
  CiukiOS glue, not upstream logic.
- The copied read boundary executes the original CVG third-color tile
  workaround for front/back reads. It retains original AllocBuffers(3,0)
  and restore when a CVG auxiliary is allocated; tile inversion is applied
  per requested pixel, including subrectangles. Original g2 SST-1 gsst.c
  explicitly identifies the same read defect. All participating readers
  are fenced, and selector restoration must succeed before publishing output.
  Client patches 0009–0014, listed in sdk/voodoo/glide/PATCHES.md, connect
  the formerly refused triple open, retain actual owned counts/display
  selection, and avoid applying the workaround twice.
- Original SST-1 status sections 5.1, 5.24 and 6.22 distinguish engine idle
  from pending triple-buffer display swaps. The owner waits for both actual
  pending counters and consistent completed selectors before publishing
  OPEN or reading. The deadline and frozen-clock read cap remain bounded;
  failed completion returns the relay and retains an unresolved pair.

No new original `.c` inclusion, public SDK/ABI record or generic library
symbol is introduced. Existing raw-object nm checks still cover the included
INI source in both namespaces. Exact arbitrary pointer accesses, explicit
GL/WGL multisample semantics and inherited active VSA adoption remain open;
these changes do not make the baseline/sentinel LFB mechanism exact.

## fx-tdfxfin Part 8: production paired authority (2026-12-21)

Pin remains sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`.
No original bytes, hashes or function inventory change. The production
Voodoo1/2 binding reserves/maps two same-chip PCI apertures before either
original initializer executes. The real board count, independent parser/
DAC state and copied original settings are present at first discovery.
The original video entries and original paired setup/shutdown/PCI-owner
routines execute under one owner's request exclusion. Capture their final
buffer-spacing field for verification/FIFO placement; do not recalculate
the SST-1 rounding. Both CVG ring readers must complete before handback.
SST-1 BAR writes are restricted to its owned peer and the two reserved
bases, with readback, shared-aperture mapping and original restore proof.
An unresolved peer retains both claims and mappings and cannot be reopened
as a fresh single card. Registry/map rollback happens before hardware use.

One generator correction preserves original optional NULL semantics:
`if(!sst)` becomes the equivalent token test `if(!sstbase)`, rather than a
checked-access failure. CVG `video.c:738-766` deliberately attempts the
not-yet-selected SLI slave from AllocBuffers and ignores its false return.
The original subsequent CheckBoard and every actual access remain checked.
The optional-slave operand also checks reciprocal peer/base authority:
an absent peer still latches the original owner refusal. This preserves
the existing missing-authority test while permitting an owned, not-yet-
selected slave during initial video setup.
This changes no original source and adds no successful stub.

The settings inventory now covers all seven original init units per chip
(video, sst1init, info, util, dac, gamma, sli): 164 literal names. Private
QUERY_VIDEO carries the same resolved settings during discovery, with
independent cleanup and no session created. OPEN_VIDEO retains the owned
copy and separate original parser instances. The paired client consumes
the peer-video result only for exactly that transaction's immutable input;
PAIR_READY additionally proves all participating engines idle. Source
programming remains entirely in the original functions.

Native fixtures cover both production bindings, independent packed
memories, readback and texture delivery, clean decode/claim handback,
unconnected cards, second-claim/map failures and retained slave hangs.
All four original client adapters exercise discovery and paired video
entry/cleanup. Complete i386 Glide/fxMesa execution remains an external
sandbox gate. SST-1 triple-buffer storage, alternate monitor-master
selection, exact arbitrary LFB events, explicit multisample semantics and
inherited active VSA state remain open; see the Part 8 report.

## fx-tdfxfin Part 7: original paired initialization (2026-12-21)

Pin: sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`.
No original file, notice or SHA256SUMS entry changes. The same hash-checked
generate_init.py retains six further complete functions (106 total):

| Original source | Additional complete functions |
| --- | --- |
| glide3x/cvg/init/sli.c | sst1InitSli, sst1InitShutdownSli |
| glide3x/sst1/init/initvg/sli.c | sst1InitSli, sst1InitShutdownSli, sst1InitSliPciOwner |
| glide3x/sst1/init/initvg/video.c | sst1InitSetTripleBuffering |

Platform adaptations:

- Original master/slave pointers become distinct owned instance tokens.
  Explicit CheckBoard selects the original current-board/configuration
  record; register addressing alone does not. Retain all original field
  accesses, clock/minimum-memory logic, mux/delay branches and retries.
  Information-record field conversion covers the original local aliases
  too, without renaming identically spelled register members.
  Original proxy-DAC board-array indexing resolves to owned root/peer
  records, retaining recursive clock selection and current-board changes.
- Store selected mutable timing values in the board record; the pairing
  caller must retain the original shared timing identity. SST-1's static
  masterIsOwner and global SLI state are private transaction/board state.
  PCI BAR writes are limited to the owned SST-1 slave's two reserved bases.
  CVG snooping names only the owned master's 16 MiB decode. No user
  pointer, unowned BAR or broad configuration write is accepted.
  DAC save/remap/restore callbacks preserve existing pair topology bits
  but cannot introduce or change them. This permits the original CVG
  mismatched-clock reconciliation to reprogram both boards' clocks.
- Every original retrace wait has the same checked poll boundary as the
  idle waits. A callback failure on either board suppresses both domains;
  one monotonic clock supervises a pair. The separate relay-safe exit
  remains the caller's fault action, with resources retained.
- Private voodoo_sli_setup/shutdown/pci_owner wrappers call these complete
  bodies and cannot publish success over either board's error latch.
  They require the caller's reciprocal owned peer records and bases;
  they grant no resource claim. The production add-in binding still
  reserves one board, so these APIs do not establish live paired admission.
- CVG's actual Glide2x/Glide3x AllocBuffers caller now crosses a private
  copied request to the existing complete original AllocBuffers body.
  InitVideoBuffers already allocated storage: the selector can use any
  of the four layouts fitting that reservation, cannot move its FIFO or
  acquire storage beyond OPEN, and retains the complete verifier shadow.
  All outstanding client traffic is drained first. A live LFB lock refuses
  changing its layout; a successful selection invalidates the client's
  cached attachment image. Missing peer authority is still a failure.

Native fixtures cover both chip variants, separate register/configuration
selection, original setup/shutdown, whole two-board low-power shutdown,
SST-1 PCI-owner changes, the triple-buffer flag, invalid address authority,
original compatibility/INI/video branches, CVG clock/memory reconciliation
and proxy-DAC selection, frozen/reversed/expired clocks and access-failure
sweeps. Actual CVG
client/owner fixtures cover all four buffer selectors, aux-base changes,
unchanged FIFO/shadows, malformed/foreign/unowned-storage refusals and a
bounded lost session. Canonical no-FPU/frame and nm namespace checks remain
required. Paired PCI/BAR/lease binding, live rendering/storage/handback,
SST-1 triple-buffer storage, exact LFB events, explicit multisample and
inherited live VSA state remain incomplete. No tier promotion.

## fx-tdfxfin Part 6: original video caller transport (2026-12-21)

Pin unchanged: sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`.
No additional upstream function is transcribed or imported. The existing
100 complete original functions remain the programming implementation.

- `generate_init.py` now also extracts the 75 literal GETENV names from
  hash-checked `glide3x/cvg/init/video.c` and
  `glide3x/sst1/init/initvg/video.c` into `gen/video_settings.h`.
  Both kernel and client use this single private string inventory. Original
  string spelling is retained, including mixed-case resolution suffixes.
- The generated `sst1InitUseVoodooFile` predicate tests actual DAC presence,
  rather than equating a parsed CFG-only file with a custom DAC. Original
  timing/clock/clear function bodies are otherwise unchanged. The owner
  uses the same predicate at built-in/custom DAC service boundaries.
- The platform owner receives raw original ordinals, all alternate timing
  fields and binary32 clock bits, resolved strings and original INI text.
  It validates the complete record before access and retains its own copy
  through the session for later monitor/shutdown calls. Failed OPEN, CLOSE
  and process exit retire the copy and parser. No client pointer survives.
- The original video entry receives a mutable per-call timing copy; all
  existing final mapper/storage checks, mandatory fresh-storage clearing,
  bounded access supervision and deferred relay ownership remain. A copied
  alternate does not grant a broader MMIO/PCI mapping or skip those checks.
- Actual Glide2/3 SST-1/CVG init adapters now serialize their original types
  instead of normalizing video selection independently. SST-1's timing has
  `vFifoThreshold` but no `miscCtrl`/`refreshRate`/`tilesInX`; CVG has no
  `tilesInX_Over2`/per-memory FIFO-entry fields. All present fields cross
  the boundary. The original routines retain override precedence.
- OPEN_VIDEO returns the original default gamma's actual control points,
  keeping partial client GammaTable updates coherent even before an
  explicit scalar/RGB call. The native fixture checks unchanged entries.
- CFG-only client files now reach QUERY_INI/OPEN_INI as well. Their parser
  supplies settings while original built-in DAC routines remain selected.
  Payload cache inputs include the generated inventory.

Native four-client fixtures exercise the real adapters, original bodies,
copied owner lifetime, all 75 string slots, optional FIFO/buffer/clock/
monitor paths, malformed records and allocation cleanup. The canonical
i686/no-FPU and nm namespace checks remain required. This closes the
missing video caller transport, not paired Voodoo1/2 authority, exact LFB
events, explicit multisample semantics or inherited live VSA state.

## fx-tdfxfin Part 4: original register, information and clock lifecycle (2026-12-20)

Pin: sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`. The same
hash-checking `generate_init.py` now retains 43 more complete per-chip
functions (83 total in the two generated views). Original files and
`SHA256SUMS` are unchanged. Each original unit's notice is retained.

| Source under `glide3x/cvg/init` or `glide3x/sst1/init/initvg` | Additional original functions |
| --- | --- |
| `sst1init.c` (both) | `sst1InitRegisters`, `sst1InitShutdown` |
| `info.c` (both) | `readAndSum4x4`, `drawTriangle`, `initSumTables`, `unDither`, `getTmuConfigData`, `sense`, `sst1InitGetTmuMemory`, `sst1InitGetTmuInfo`, `fbiMemSize`, `sst1InitGetFbiInfo`, `sst1InitGetDeviceInfo`, `sst1InitFillDeviceInfo` |
| `dac.c` (both) | `sst1InitCalcGrxClk`, `sst1InitGrxClk` |
| `video.c` (both) | `sst1InitSetVidMode`, `sst1InitSetVidClk`, `sst1InitSetGrxClk` |
| `video.c` (CVG) | `sst1InitAllocBuffers`, `sst1InitAllocBuffersDirect` |
| `sli.c` (both) | `sst1InitSliDetect` |
| `sli.c` (CVG) | `sst1InitSliPaired` |

Additional platform adaptations:

- Map original information records to the private board record, including
  legacy memory-speed fields and original DAC type. Sum tables remain
  board-local; their existing 16-bit cells exactly hold the original
  domain (-1 and 0..255). Replace original direct LFB/texture lvalues with
  owned offset services, preserving 16-bit sizing stores and paired reads.
  The original 640x480/800x600 timing objects come from the existing
  hash-checked timing table conversion. No probe rasterizer is substituted.
- Original DAC detect and programmer callees reach the already retained
  complete per-chip DAC bodies through their existing checked services.
  Floating clock operands cross the existing original-search integer PLL
  boundary as kHz. No new PLL search or frequency approximation is added;
  arbitrary runtime PLL computation remains outside this closure.
- `pciOpen`/`pciClose` and physical unmapping become owner lifecycle
  boundaries: the binding already holds PCI/BAR authority and releases it
  after shutdown. Snoop reset writes are allowed only at 44h/48h and only
  with zero. VCLK disable is likewise zero-only. PCI revision comes from
  the immutable discovered identity. The independent single-board owner
  supplies one authorized board, with no second-board token. Original
  proxy/peer branches remain; an attempted absent-peer shutdown fails
  rather than claiming success. This adds no Voodoo1/2 paired-board support.
- SLI detection caches belong to the board. The actual original chip
  distinction is retained: SST-1 rejects unlike TMU revisions; CVG's
  original disabled revision restriction stays disabled upstream. Original
  user overrides, cached-information return and five-attempt sizing retry
  are retained. The wrapper faults if a required original function fails.
  The checked numeric service additionally handles the original `%u`
  decimal scans, retaining `%i` base inference, bounded output and
  unchanged destinations on conversion failure.
  Missing optional INI clock entries remain an original false result,
  distinct from latched access failure. CVG shutdown's original warning
  and continuation without a 30 MHz INI entry remain operational.
  SST-1's original shutdown still returns false in that case. Its existing
  platform policy permits handback only after separately proving reset/
  blank video, disabled refresh, VGA relay, cleared graphics/PCI reset and
  idle. A matching clock program that fails cannot take this exception.
  No original return is changed and no absent PLL programming is claimed.
- Original CVG buffer allocation retains all four 2C0Z/2C1Z/3C0Z/3C1Z
  logical layouts and invalid-count refusal. The original header shares
  encoding zero between 2C0Z/2C1Z; the other two encodings are one and two.
  The original peer callback bracket remains resource-checked.
- Unsigned register-mask literals eliminate upstream signed-shift UB
  (including `0x1ff << 23`) without changing bits. The generator renames
  the original local `u` in code tokens (preserving `%u` formats) before
  adding the context parameter, and adds
  that parameter only to the definition, preserving recursive calls.
- Ordinary waits keep their previous deadlines/read caps. The separate
  DAC service supervises its mandatory 200000 settling reads at its
  existing 500 ms bound. Its completed interval renews the next ordinary
  wait budget while retaining clock-reversal and latched-failure checks.
  A successful original shutdown is followed by the existing Linux sstfb
  platform handback (VCLK disable, initEnable zero); the explicit raw
  relay-safe fault exit remains separate.

`voodoo_hw.c` removes the corresponding transcriptions and supplies live
production callers. `sst1InitGrxClk` is compiled and directly host-tested;
the still-transcribed full video wrapper calls the original clock setter.
Full video initialization/timing selection and floating-point gamma entry
points remain to be ported. Explicit multisample GL/WGL semantics, exact
arbitrary returned-pointer LFB access events and inherited live VSA-100
SLI/AA adoption also remain incomplete. No whole-lane completion claim.

## fx-tdfxfin Part 3: further original Voodoo1/2 init functions (2026-12-20)

`generate_init.py` verifies every input against `SHA256SUMS`, preserving the
original sources at commit `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`.
It generates `gen/init_{sst1,cvg}_upstream.h` for the kernel owner only.
All original functions have internal linkage; no client or SDK symbol is
added. The complete original register declarations from CVG `cvgregs.h`
and SST-1 `sst.h` supply offsets through `offsetof`, with separate names.
Each input unit's copyright/license notice and the dated change notice
are retained in its compilation view.

Complete original functions, each from its own chip's source:

| Source under `glide3x/cvg/init` or `glide3x/sst1/init/initvg` | Functions |
| --- | --- |
| `sst1init.c` (both) | `sst1InitRenderingRegisters` |
| `util.c` (both) | `sst1InitIdle`, `sst1InitIdleLoop`, `sst1InitIdleFBI`, `sst1InitIdleFBINoNOP`, `sst1InitReturnStatus`, `sst1InitClearSwapPending`, `sst1InitVgaPassCtrl`, `sst1InitResetTmus` |
| `video.c` (both) | `sst1InitSetResolution` |
| `gamma.c` (both) | `sst1InitGammaTable` |
| `util.c` (CVG) | `sst1InitIdleNoNOP`, `sst1InitPciFifoIdleLoop`, `sst1InitResetFbi`, `sst1InitIdleWithTimeoutLoop`, `sst1InitIdleFBIWithTimeout`, `sst1InitCmdFifo`, `sst1InitCmdFifoDirect`, `sst1InitLfbLock`, `sst1InitLfbLockDirect`, `sst1InitLfbUnlock`, `sst1InitLfbUnlockDirect`, `sst1InitMeasureSiProcess`, `sst1InitCalcTClkDelay`, `sst1InitCheckTmuMemConst`, `sst1InitDrawRectUsingTris` |
| `video.c` (CVG) | `sst1InitVideoShutdown`, `sst1InitSetClkDelays`, `sst1InitMonitorDetect` |

Listed adaptations:

- Replace MMIO lvalues, physical pointers, config macros and delay sites
  with checked owner services. A private instance token replaces the base
  pointer. Every address comes from the original declarations; no client
  pointer grants authority. The one-board Voodoo1/2 contract supplies no
  SLI peer. Original peer branches remain present and cannot access an
  absent peer. PCI access is limited to initEnable, VCLK enable and the
  silicon counter, with initEnable's existing bit mask enforced.
- Original globals and board fields use explicit instance/owner fields.
  The original SST-1 gamma `calledBefore` belongs to the board. Debug-only
  unused locals are removed or marked unused. Selected functions are
  `noinline` to keep their original 3 KiB gamma scratch separate from the
  caller's expansion buffer and under the kernel's frame-size limit.
- All unbounded polls and fixed read loops stop on the latched failure.
  The platform adds the existing 200 ms deadline, monotonic reversal
  detection and four-million-step frozen-clock bound. Monitor detection
  retains its existing 800 ms total allowance. Original silicon-test
  timeouts return a negative test result without faulting the board;
  actual access/time supervision failures still fault it. The prior owner's
  six-attempt TMU-reset bound is retained around the original retry loop.
  Original
  processor-dependent 10000-iteration delays use the existing 100 us
  platform service at every original site.
- CVG's original idle calls select no additional direct-register NOP when
  the kernel's command FIFO is active: its transport already supplies the
  ordered NOP and drain. Original PCI-FIFO idle inside an LFB lock remains.
  The complete original FIFO allocation/programming and lock/unlock bodies
  run in production, after a page-extent preflight. FIFO callback addresses
  stay private tokens; no process callback or physical mapping is installed.
- INI setting lookup and checked integer conversion use the existing
  parsed owner input. The original colour conversion macros are retained
  whole. FT/TF diagnostic fields capture the original routine's outputs.
- Gamma requests contain 32 control points. Expand their storage for
  SST-1's original 256-entry/every-eighth-entry interface; CVG consumes the
  original 32-entry table directly. The original table loader now writes
  white to the 33rd entry for both default and explicit tables. This
  replaces the former default loader's red-only endpoint. Floating-point
  Gamma/GammaRGB entry points are not newly claimed as kernel ports.
- Keep the owner's independent relay-safe fault exit, monitor gamma
  restoration, session bookkeeping and final sstfb shutdown writes.
  These are platform lifecycle services, outside the generated algorithms.
  Ordinary owner reads, config accesses, delays and 16-bit LFB stores also
  honor the fault latch, so a still-transcribed caller cannot access hardware
  after a generated callee fails. Only the explicit relay-safe exit uses
  the raw callbacks on a faulted board.

`voodoo_hw.c` removes the corresponding transcriptions. The host owner
suite exercises the live callers, original per-chip defaults, whole
register-model sessions and canonical i686 objects without FPU/SIMD.
`voodoo_init_test.c` covers every selected dependency with access-failure
injection, frozen/reversed clocks, gamma reset/clock behavior and FIFO
extent refusal. Existing kernel/client direct-object and raw companion
archive `nm` audits remain required for the included `ini.c` implementation.

The original register bring-up, information/FBI/TMU sizing, complete video
setup/clock-selection wrappers and shutdown remain transcribed. This is
progress on whole initialization, not closure. Explicit GL/WGL multisample
semantics, exact arbitrary LFB pointer access events and inherited live
SLI/AA adoption remain incomplete. No hardware tier is promoted.

## fx-tdfxfin Part 2: original built-in DAC programming (2026-12-20)

`generate_ini_hardware.py` now retains the complete original
`sst1InitDacIndexedEnable`, `sst1InitSetVidClkATT/ICS`,
`sst1InitSetGrxClkATT/ICS` and `sst1InitSetVidModeATT/ICS` from **each**
pinned `glide3x/{cvg/init,sst1/init/initvg}/dac.c`. Source hashes and
original notices are preserved; generated headers carry the new dated
3.2(d) notice. No upstream byte is edited. These bodies now replace the
corresponding production `voodoo_hw.c` transcriptions.

Adaptations beyond the existing checked access seam: indexed addressing's
three static saved registers become fields of the explicit transaction
instance; the generated view restores a saved zero value too (upstream
incorrectly treats zero as "not saved"). Both enable/disable calls are
inside one private entry, and any access error suppresses later accesses.
Unused locals are removed. Integer clock inputs are the existing original
host-search outputs, not a new PLL search. The graphics-clock bodies retain
the complete 200000-read settling/reset sequence, bounded even with frozen
time, and stop on callback error. No drawing, MMIO or PCI privilege passes
to the client.

The host suite covers each chip and DAC, both clocks, both video modes,
nonzero/zero saved state, every structural callback failure, first/middle/
last settling-read failure, malformed inputs before access, target no-FPU
compilation and raw kernel/client plus Mesa-archive symbol audits. These
are portions of the original-init obligation; the remaining units still
need their complete original-source port.

The checked status-read seam also retains the kernel wrapper's existing
500 ms settling deadline and detects clock reversal. An optional private
monotonic-microsecond callback supplies time; the production kernel always
binds it. Consecutive status reads form one interval, reset by another
register/configuration/idle operation. Time is sampled every 1024 reads,
matching the replaced wrapper's cadence. Thus the original bodies keep their
full 200000-read settling loop while both built-in and custom transactions
retain the wall-clock bound. Timeout suppresses later reads/writes and
unreset; frozen time still ends at the original read cap. The native fixture
tests these cases on both chips/all DACs and custom programs.

## fx-tdfxfin: original default DAC detection (2026-12-20)

The production Voodoo1/2 owner now calls the same complete original
`sst1InitDacDetect`, `sst1InitDacDetectICS`, `sst1InitDacDetectATT`,
`sst1InitDacDetectTI` and DAC read/write bodies already retained by
`generate_ini_hardware.py`. Each variant comes from its own pinned
`glide3x/{cvg/init,sst1/init/initvg}/dac.c`. The former built-in detection
transcriptions in `voodoo_hw.c` are removed. A stack-owned private context
selects the original no-file branch; the owner maps its original DAC type
to the existing owner enumeration only after successful restoration.
Callback errors suppress later hardware accesses and leave output unchanged.
No original or generated upstream body changes, new hardware algorithm,
allocation, public SDK header or additional source inclusion is introduced.

The native fixture covers both chips and all three known DACs, absence,
register restoration and a failure at every callback in every successful
trace. Kernel/client symbol namespaces are separately checked with `nm`.
The remaining initialization units are still transcriptions; this closes
the default-detection portion of that obligation, not the whole-init gate.

## Continuation 12: original INI hardware transactions

`generate_ini_hardware.py` verifies `SHA256SUMS` and retains complete
`sst1InitDacRd`, `sst1InitDacWr`, `sst1InitDacDetect`,
`sst1InitDacDetectATT`, `sst1InitDacDetectTI`, `sst1InitDacDetectICS`,
`sst1InitSetVidClkINI`, `sst1InitSetGrxClkINI` and
`sst1InitSetVidModeINI` from each pinned `glide3x/cvg/init/dac.c` and
`glide3x/sst1/init/initvg/dac.c`. The generated
`gen/ini_{sst1,cvg}_hardware.h` carry their original license/copyright
and dated change notice. Constants come from each chip's own original
register/init headers, with dependency closure. No original file changes.

Listed platform adaptations:

- Explicit instance parameters replace process-global selected DAC and
  detected type. Debug-only first-call caches become local variables.
  The register base becomes a non-null private token; all register
  dereferences become checked offset callbacks (status, fbiInit0/1/2,
  dacData), configuration accesses become checked 40h callbacks, and all
  original idle calls use the bounded kernel idle proof.
- Original DAC reads/writes execute the remapped dacData/fbiInit2 protocol.
  The complete original reset, video-reset, refresh-disable, remap,
  key-search, clock-settle, restoration and graphics-unreset sequences
  remain. The clock record holds only the integer MHz key consumed by
  the INI branch; no PLL search or floating-point arithmetic is introduced.
- A latched callback error suppresses all later hardware callbacks and
  ends search/settle loops. Original 100-attempt detection and 200000
  settling reads remain bounded. The owner marks the operation faulted
  and performs its existing relay-safe exit; this is never reported as
  successful register restoration. A missing shutdown 30 MHz program is
  a warning/continue outcome as in original sst1InitShutdown; other missing
  required programs fail bring-up or OPEN.
- Immutable source text is retained by the parser for copied
  QUERY_INI/OPEN_INI requests. The kernel reparses its own copy. A query
  destroys the copy after shutdown; a successful session retains it until
  CLOSE/process exit. No pending global configuration can affect another
  client's OPEN. Malformed input/allocation failure makes no hardware access.
- `voodoo_hw.c` includes the implementation once, with every external
  renamed `voodoo_ini_*`. The independent client uses `cg_ini_*`.
  Native combined-object and complete Mesa archive `nm` checks enforce
  distinct namespaces. Kernel parser nodes share aligned page blocks with
  a 16 MiB committed-memory ceiling, released when their last node retires.

The original INI sequences now have a production kernel caller. This does
not replace the other transcribed Voodoo1/2 init units, implement exact
returned-pointer store events, or teach the front/capability preselection
path to enumerate a DAC detectable only through a custom file.

## Continuation 11: original SST-1/CVG non-Linux INI parser

`generate_ini.py` verifies original inputs against `SHA256SUMS`, then retains
these **complete functions** from both `glide3x/sst1/init/initvg/parse.c`
and `glide3x/cvg/init/parse.c`: `sst1_isspace`, `sst1InitFgetc`,
`sst1InitFgets`, `sst1InitToLower`, `sst1InitParseFieldCfg`,
`sst1InitParseFieldDac`, `sst1InitParseDacRdWr`,
`sst1InitParseDacRdWrString`, `sst1InitParseSetVideoString`,
`sst1InitParseSetMemClkString`, `sst1InitParseSetVideoModeString`.
It also retains the **complete** `sst1InitExecuteDacRdWr` and
`sst1InitDacDetectINI` from the respective `dac.c`, and the original INI
record/type constants from CVG `sst1init.h`. Original copyright/license
notices and a dated modification notice are in each generated view.
Original vendored bytes and `SHA256SUMS` do not change.

Listed adaptations, with no new register or clock algorithm:

- Every routine receives an explicit private context. Original globals,
  static parser cursors, selected DAC, `strtok` cursor and interpreter
  stack belong to it. Separate contexts may run concurrently.
- All original routines have internal linkage. The eight `cg_ini_*`
  entries are the private platform API, not SDK exports. The SDK wrapper
  includes `ini.c` once; `test_voodoo_mesa.py` uses `llvm-nm` across the
  Mesa core/fx/glue/Glide archives to prove one definition of every new
  external. The four game DLLs also link through their actual recipes.
- File input is caller-owned immutable text. The original section loop
  is retained in `ini.c`; file discovery is in the SDK platform wrapper.
  SST-1 uses `[CFG]` and uppercase keys, CVG `[VOODOO2]` and lowercase
  keys. Values retain the original lowercase conversion and the first
  duplicate wins. A new `[DAC]` requires its own manufacturer.
- Allocations are zeroed, tracked and freed on all failures/destruction.
  The original fixed scratch/line arrays become allocated, length-checked
  storage. File/aggregate allocation bounds are 1/16 MiB, rejected without
  truncation; the documented 256-command sequences are tested beyond the
  original 1024/2048-byte arrays. EOF retains a final unterminated line;
  DOS text EOF is honored. Fixed environment/manufacturer/device fields
  reject overflow. Input text is never modified.
- `%i` uses checked 32-bit conversion and consumes the complete token.
  One-argument command closing parentheses are stripped before conversion;
  short names are length-checked before lookahead. DAC addresses reject
  values outside 0..3 before the original byte field can truncate them.
- The pop bound precedes the original decrement/read. Push checks precede
  access and all 16 declared entries are usable. Successful sequences retain
  original cross-call stack behavior; failed sequences restore their incoming
  stack before a possible detect retry. Callback failures stop later
  accesses, retain the exact error and clear selection on failed detect.
  Debug-printing/environment access is left to the platform; the pure
  interpreter has no process environment or logger of its own.

`sdk/voodoo/glide/ini.c` supplies explicit `VOODOO{,2}_FILE`, semicolon
`VOODOO{,2}_PATH`, current-directory and PATH discovery. CVG searches the
original non-Linux `voodoo2.var` name first, then the documented/example
`voodoo2.ini` alias. Missing explicit overrides do not select another
file. Environment (and CVG registry) precedes file settings. Concurrent
lookups publish one immutable cache with a pointer compare/exchange and
free losing candidates, without a lock or spin wait. Bind/unbind retires
the cache after callers retire. `environment_sst1.h` is force-included only into the
original SST-1 units, after the CRT declaration, so the hook is a local
function rather than a renamed PE import. The actual original initialization
units and the kernel DAC/clock/video caller are still missing; executable
parser/interpreter fixtures do not establish that production integration.

## FSAA configuration and independent-aperture gather continuation

Pinned commit and original inputs remain unchanged. `generate_napalm.py`
also compiles these original blocks/functions, in their entirety:

- `gpci.c` jitter-table initialization, `aaXOffset[1][0]` through the end
  of table 12 (original lines 1461-1734); its SHA-256 is
  `0ef0a3e377522f6513d8e9bb5f17ecec41531145b99e4ad047b9e3959d7a6d55`.
  The block was compared byte for byte with the pinned primary GitHub file.
  Unrelated listed identity hunks in the containing file do not bypass this
  block's integrity check. `h3defs.h` is checked against SHA256SUMS too.
- `gsst.c` complete old/new sample-configuration block through the end of
  the table-13/14 adjustments (original lines 1699-2023), wrapped as
  `tdfx_napalm_up_aa_configure` with private context inputs. Both original
  conditional branches and the four-chip special cases are retained.
- The complete `_grAAOffsetValue`, with private linkage name and the same
  register-capture seam used by `_grEnableSliCtrl`. The capture supplies
  `aaCtrl` versus `sliCtrl` by their original register names, not an
  independently encoded hardware value. Fog-cache invalidation is a no-op
  only in this pure capture, which has no client Glide context/cache.

The table defaults are converted from the original decimal strings at
generation time using exact decimal arithmetic and upstream's
`((signed char)(value*16)+8)&127` rule. The obsolete `*_DEF_VAL` constants
are explicitly different and are not used. An optional private callback
can supply the same encoded environment override. Every override is
checked for its seven-bit width; failure leaves the plan output unchanged.
`legacy_offsets` preserves the table-selection effect of an explicitly
present `FX_GLIDE_AA_SAMPLE`, including the upstream +3-index distinction.

`tdfx_port_napalm_gather_samples` calls the already compiled complete
`hwcReadRegion565/1555/8888` bodies for each actual contributing chip and
primary/secondary sample, through independent caller-owned aperture loads.
It validates geometry/output extents and actual per-row contributor counts
before reads, accumulates the original B/G/R/A sums and returns the sample
shift only on success. A failed read latches and suppresses further loads;
its partial output is invalid. No physical/process pointer or new `.c`
inclusion is introduced. Existing `tdfx_port_napalm_gather` and production
single-sample SLI behavior remain unchanged.

The original four-chip forceOldAA branch selects four SLI groups but
`_grEnableSliCtrl` still selects two; upstream labels the former as not
working. Capture preserves that discrepancy; the gather refuses the
inconsistent sample count before reading rather than returning an
incorrect resolved image. This is not a new working four-chip legacy mode.

Host evidence: `test_tdfx_napalm.py` covers the original configuration,
120 exact independent-aperture format/topology/band/origin combinations,
nonzero subrectangles, secondary samples, callback failures and malformed
inputs, plus canonical no-FPU objects and namespace checks. This closes
dependencies, not production FSAA: live sample/visual selection, secondary
attachment allocation, draw/swap/transfer and WGL presentation wiring
remain required. No operational capability is newly published.

## Operational split-scanline continuation

The continuation below supersedes older paragraphs in this record saying
the production multi-chip caller is missing. `tdfx/mesa_platform.c` and
`mesa_owner.c` now bind the original routines to two/four independently
owned register/FIFO/framebuffer interfaces. Mesa/Glide sees one virtual DRI
screen; the client sources and their GL state/geometry remain unchanged.

- `napalm.c` offscreen begin captures the same complete readable snapshot
  and calls the **complete original `initSlave`**. It preserves the master
  scanout and does not enable video muxing or address snooping. Independent
  CPU apertures and verified streams replace the bare-Linux shared/snooped
  aperture. Each slave BAR1 has a reserved independent decode before use.
- The complete original `_grEnableSliCtrl` can be captured without hardware
  access into a per-die mask array. Band log2 zero is now accepted: the
  original function supports it and `gsst.c` clamps to it for heights with
  no larger common power of two. This is not a new mask encoder. Odd-sized
  virtual drawables permute those original masks and adjust the owned
  physical Y origin; vertices, viewport and logical clipping are unchanged.
- The three **complete original** `hwcReadRegion565/1555/8888` bodies now
  have private external `tdfx_napalm_up_read*` names, rather than static
  linkage, so the checked independent-aperture gather can call them. Their
  original remapping/AA caller still uses those same functions. The new
  gather validates input/output extents and supplies only checked raw
  attachment reads. Production colour resolve and both present paths use
  that gather followed by the original pack dispatcher (one sample).
- Restore writes only changed readable controls, verified afterwards.
  In particular the unchanged master PLL is never rewritten. The legal
  `SST_CHIP_MASK_ALL_CHIPS` all-ones value is distinguished from bus loss
  by a separate STATUS read. `h3InitResetAll` is also called whole for an
  abandoned offscreen slave; raw queue/status proof follows. The master
  retains the original DDX reset, and old contexts remain retired.

Every original input, version, licence and generated-view notice below is
unchanged. No additional `.c` inclusion is introduced. Host coverage is in
`test_tdfx_napalm.py` and `test_mesa_tdfx.py --sli` (full Mesa/Glide/DRM
sessions, actual production platform, independent per-die memories and
register fixtures), plus `test_mesa_tdfx_wgl.py --sli` for the production
WGL front end, fullscreen/window swaps and shared contexts. FSAA visual
creation is still a separate unwired path;
this section claims operational split-scanline SLI, not complete AA admission.

Source: sezero/glide `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`.
Original source files and their `SHA256SUMS` entries are unchanged. The
generated views retain the 3dfx notice and the modification notice dated
2026-12-03 required by licence section 3.2(d). They retain the 3DFX GLIDE
Source Code General Public License; the MIT-labelled authority adapters
do not relabel the copied code.

`generate_napalm.py --check` verifies the original input hashes and exact
generated output:

- `minihwc/lin_mode.c`: its entire board section starting at `CFG_READ`,
  including `mapSlavePhysical`, `initSlave`, VGA mode capture/programming,
  and every enable/disable, digital/analog, one/two/four-chip SLI/AA branch
  of `hwcSetSLIAAMode`.
- `cinit/h3cinit.c`: complete `h3InitVga` and `h3InitResetAll`.
- `glide3/src/gsst.c`: complete `_grEnableSliCtrl` and `_grDisableSliCtrl`,
  including sample-count sharing and reversed compare masks for Y origin.
- `minihwc/minihwc.c`: complete `hwcReadRegion565`, `hwcReadRegion1555`,
  `hwcReadRegion8888`, `hwcAAReadRegion16`. Kernel compilation selects the
  original scalar branch (no MMX). LFB loads and memset use checked platform
  callbacks; offsets stay integers rather than fake pointers. The offscreen
  attachment supplies its format and raw-LFB stride explicitly, and uses
  the original per-chip accumulation path for 32-bit colour too (there is
  no scanout AA resolver for that target). The 16-bit initial X offset is
  corrected from x*4 to x*2. An owner-provided temporary BAR replaces the
  uninitialized memBase1[1] on a single-chip board. The adapter snapshots
  touched controls, checks the sample contributors for every scanline and
  performs independent rollback/readback after a latched access failure.
  Output and shift are published only after complete restoration. No
  draw, mode, configuration branch or supported sample count is removed.
  Trailing whitespace is normalized in the new reader compilation views;
  the original source bytes are retained unchanged in minihwc.c.

The platform header supplies only the fields these routines access and
routes configuration, I/O-register, port and 3D-register accesses through
checked owner callbacks. Physical addresses never become process pointers.
The map entry point requires reservation of the proposed decode ranges
before the first configuration write. It rejects address overflow and
unsupported mux combinations before writes. An atomic entry guard serializes
upstream statics; access failures latch and suppress subsequent callbacks.
PCI-room polls have a finite cap and a monotonic-clock deadline.

Production `tdfx/driver.c` now supplies the map routine's callbacks: all slave
register decodes and the common slave framebuffer decode are claimed before
PCI writes, original assignments are saved, and stop/failure rolls them back
before releasing claims. A failed rollback retains the mappings and leases.
The COMMAND register uses a 16-bit platform store to exclude W1C STATUS bits.
This connects slave resource ownership; it does not yet connect the mode and
render routines to dual-chip command execution or presentation.

Symbols from the original units have private `tdfx_napalm_up_*` names, then
the DDX partial link localizes everything except `tdfx_port_*`. The
`CFG_VIDEOCTRL*` macros cast each field operand to `FxU32`: the original
signed `0xff << 24` is undefined C; the unsigned cast retains the hardware
bits and permits UBSan. No branch or register value is removed.

`generate_texture.py --check` verifies the original input hashes and exact
generated output. It includes the complete original tables and
`_grTexTextureMemRequired` / `_grTexCalcBaseAddress` from `ditex.c`, and
`_grTexCalcMipmapLevelOffsetTiled` from `gtex.c`. Tables and routines have
internal linkage to coexist with the client Glide archive. The tiled
routine has an explicit tile-stride argument in place of its original
context lookup; its body, dimensions, parity and address calculations are
unchanged. The integer-only type environment supplies the original enum
values and the release build's disabled debug checks. The authority adapter
validates inputs before calling it.

These are standalone generated C/header units; no `.c` file is included.
`test_tdfx_napalm.py`, the DDX target gate, and `test_mesa_tdfx.py` check
linkage/exports and duplicate external symbols against the client archive.

The board entry points are a ported programming primitive. Production slave
leases, transaction rollback, dual-chip command delivery and resolved present
are still required before the driver can call them. Their host test does not
claim that the currently running Mesa DRI path uses two chips.

The authority adapter's `tdfx_port_napalm_begin/end` adds a caller-owned
mode snapshot around the same complete original `hwcSetSLIAAMode`. It captures
all modified readable PCI/IO controls (offsets from the original register
structures) and standard/extended VGA state before slave reset. Shared VGA
ports have exactly one enabled chip during each capture/restore. PCI STATUS
bits are excluded from command writes. Restore requires all chips idle with
both FIFOs disabled, restores output last and checks readable controls and
VGA data/selectors. Failed rollback retains valid state; a later independent
attempt may finish it. Command ports, including DRAM commands, are never
replayed as saved state. This is platform authority glue, not a replacement
SLI algorithm, and is not yet a production dual-chip renderer.

`generate_pack.py --check` checks the pinned minihwc.c hash and exact generated
view `gen/napalm_pack_upstream.c`. It keeps all nine complete original
`hwcCopyBuffer{8888,565,1555}{,Shifted,Dithered}` functions, scalar/MMX source
branches included (the kernel selects the scalar branch), and the complete
format/sample/dither dispatcher of `hwcAAReadRegion`. Caller-owned component
and output buffers replace the allocation/read/free platform steps; the
original per-chip readback remains the separate preceding transaction.
The offscreen source format replaces the desktop overlay query.

Listed source corrections in that compilation view:

- Unsigned `UINT32_MAX` replaces left-shifting signed -1 in the dither masks.
  Mask values and error diffusion are unchanged.
- Advance the end-of-line pointer only when another row remains. This avoids
  forming a pointer beyond the output allocation after the final row; visible
  bytes and row padding are unchanged.
- `hwcCopyBuffer1555Dithered` uses `rshift = 7 - aaShift`, as the original
  non-dithered 1555 path does. The original 8 shifted red into bits 11-15,
  rather than the format's 10-14, losing its low red bit and setting bit 15.

The adapter validates the source sums' actual sample range, integer-loop
bounds, strides, alignment, owned extents and input/output separation before
writing output. It does not impose a display-size cap. The exact upstream
row-spanning error diffusion and format dispatch remain in the copied bodies;
CiukiOS does not implement a second packing algorithm. Host tests use separate
integer pixel-format arithmetic over all source/target formats, sample counts,
dither settings and padded rows, plus atomic refusal cases. This closes the
packing dependency, not the production SLI submission/presentation bridge.


The private `tdfx_port_napalm_idle` entry exposes the mode transaction's
existing bounded raw proof independently of a mode change. The caller must
exclude every producer and own all register mappings. It checks every die's
STATUS and both FIFO enable/depth pairs with three stable idle samples,
clock-reversal/deadline/read limits and no writes. `tdfx/driver.c` now uses
it before granting a CPU/FIFO borrower, before reclaiming the desktop FIFO,
and before returning any relocated assignment. Failed proof retains all
claims and CPU exclusion. Partial-start cleanup first stops the master's
DDX FIFO; an enabled empty FIFO still belongs to that producer. This changes
only platform authority; the original Glide units and their hashes remain
unchanged.

## Production offscreen FSAA continuation

The existing complete AA capture/gather bodies now have live callers in
`tdfx/mesa_owner.c`, `mesa_sli.h` and `mesa_platform.c`. The private copied
`CM_TDFX_CONFIGURE_AA` request runs before any submission, reserves secondary
attachments inside the existing owned heap, creates the replacement verifier
before publishing the reduced texture extent, and refuses later reconfiguration.
Original `_grAAOffsetValue`/`_grEnableSliCtrl` output supplies physical state;
client SLI/AA registers remain outside client authority. Secondary bases and
strides follow original `gsst.c:2883-2916` and `SST_BUFFER_BASE_SELECT`.
Sample-preserving CPU swap, raw upload replication and original sample gather
connect colour reads and both present paths to the actual sample attachments.

`napalm.c` also allows a one-chip offscreen snapshot: the original slave-init
loop has zero iterations, while the same complete snapshot/rollback protects
the master's AA controls. No generated/original upstream programming body or
source hash changes. `sdk/mesa/drivers/tdfx/glue.c` keeps the original DRI RAM
screen single-sample when its checked kernel has negotiated physical FSAA;
the kernel owns all physical jitter and secondary buffers. This is a platform
mapping distinction, not a second GL renderer. `FX_GLIDE_AA_SAMPLE` and
`FX_GLIDE_FORCE_OLD_AA` reach negotiation; the original four-chip forceOldAA
inconsistency is refused before memory or device changes. Explicit multisample
visuals and arbitrary jitter overrides remain separately recorded in the report.
No new `.c` inclusion is introduced; canonical symbol/no-FPU checks accompany
the production fixtures. Voodoo1/2 whole-init, custom INI and exact pointer-store
tracking are unchanged and remain incomplete.

## Continuation 10: live jitter and four-chip legacy AA correction

This section supersedes the earlier missing-jitter and inconsistent-old-AA
statements. The original source pin remains
`2f226f0f9225ce8ee83e6a4a7042981e719d19ee`; no original vendored byte changes.

The private copied `cm_tdfx_aa` request now contains a presence mask and all
28 distinct AA2/AA4/AA8 X/Y offset values from `gpci.c`. Client conversion
uses the original `GLIDE_34GETENV` truncation/bias/mask on its defined input
domain. Nonfinite/out-of-range conversions fail before configuration; no
kernel floating point is introduced. The validated immutable values feed
the original capture for both Y origins and the production resolve caller.

Listed generated-view source corrections (`generate_napalm.py`):

- `gsst.c` four-chip/two-sample `forceOldAA` selects the original table 1
  (table 4 with the normal +3 adjustment), matching two samples per chip.
  The original table 7/10 described one sample per chip and did not match
  this branch's secondary-buffer allocation.
- Extend original legacy table 1's four entries periodically to eight, so
  the original per-chip offset function receives the same two sample
  positions on chips 2/3 as on chips 0/1. Corrected table 4 already repeats
  those pairs across all eight entries.
- `_grEnableSliCtrl` uses divisor one for that branch's four SLI groups,
  rather than unconditionally grouping every two chips. Other branches
  and every register-packing statement in the complete routine remain.

The upstream "doesn't work yet" note corresponds to a real mismatch:
otherwise four samples contribute to each row while the plan allocates
and resolves two. Fixtures now require exactly two contributions, default
and overridden jitter fields, all four independent scanline groups, both
origins and sample-preserving swap/read/fullscreen/window present. Original
table initialization, complete selection and register bodies remain in the
generated view with the original license and dated change notice.

Explicit multisample GL/WGL visual selection and sample-state semantics
remain incomplete; this correction and custom jitter do not implement them.
## fx-tdfxfin Part 5: original video, gamma and runtime clock searches (2026-12-20)

Same Glide pin `2f226f0f9225ce8ee83e6a4a7042981e719d19ee`. Original
files, notices and SHA256SUMS are unchanged. `generate_init.py` now retains
17 additional complete original functions, bringing its inventory to 100
(36 SST-1, 64 CVG):

| Original source | Additional complete functions |
| --- | --- |
| `video.c` (both init trees) | `sst1InitVideo`, `sst1InitFindVideoTimingStruct` |
| `video.c` (CVG) | `sst1InitVideoBuffers`, `sst1InitVideoBorder`, `sst1InitConvertRefreshRate` |
| `gamma.c` (both) | `sst1InitGamma`, `sst1InitGammaRGB` |
| `dac.c` (both) | `sst1InitComputeClkParams` |
| `dac.c` (CVG) | `sst1InitComputeClkParamsATT`, `sst1InitComputeClkParamsTI` |
| `canopus.c` (CVG) | `sst1InitComputeClkParamsATT_Int`, `sst1SetGrxClk_Canopus` |

The original complete video wrappers replace the handwritten register
sequence in `voodoo_hw.c`. The original runtime searches replace its clock
lookup boundary, including fractional video frequencies. The old clock
table stays as an independent host-verified reference. Original clock
records and searches now retain the upstream floating-point types. Their
arithmetic runs on the existing integer-only `xddx/softfloat.c` and the
single existing newlib 4.5.0.20241231 import (`e_pow.c`, `e_sqrt.c`,
`s_scalbn.c`, the existing IEEE pow entry). `voodoo/build.py` links them
privately with the hardware owner using the existing relocatable-library
helper, exporting only `voodoo_*`. No X server objects or generic math/
soft-float exports, FPU instruction, new vendored source or public ABI.
`VOODOO.CKM` names this recipe instead of compiling the hardware source twice.
Its internal module `private_recipes` list reuses the checked link helper
without changing membership or assumptions of the DDX/shared-server registry.
The private newlib consumer uses hash-checked complete generated pow/sqrt
views with unsigned exponent-field shifts (original negative signed-shift
UB). Newlib's own PATCHES.md/UPSTREAM.json records both exact expressions;
the shared X server source selection is unchanged.

Additional platform adaptations:

- Timing initializers retain their original fields/literals. Each selection
  copies the selected constant into transaction storage before any override.
  The disabled old CVG 512x384_60 table stays disabled; its original active
  PC-monitor replacement is selected. Logical outputs are translated to the
  owner's private mode record. Geometry/allocation extent checks precede
  the affected device writes; failed checks latch the existing error path.
- Original per-process gamma statics become per-board fields. Copied INI
  strings feed bounded decimal/scientific conversion; malformed/overflowing
  values fail without unsafe floating-to-integer conversions. The original
  FTOL conversion is checked for nonfinite/out-of-range output. Original
  control-point generation, per-chip override precedence and reset brackets
  remain. Pure CPU arithmetic consumes no device-busy wait budget.
- CVG GammaRGB has two listed original endpoint defects: its zero predicate
  is inverted, and green/blue use the red shift. The generated view corrects
  the predicate and channel shifts to the neighboring routine's endpoint
  convention and the original explanatory comment. Unit/nonlinear channel
  fixtures assert the white endpoint and the original control points.
- CVG's clock-dispatch wrapper drops the init7 bit that original
  `info.c:532–534` uses in board identity, making CANOPUS_ID unreachable.
  The generated wrapper retains that bit using the same owned read. Direct
  Canopus integer-search/programming fixtures cover that original branch.
- The mandatory video settling loop keeps all 200000 original reads, under
  a separate 500 ms interval like the existing DAC service. A completed
  interval starts the next ordinary bounded wait; faults are never renewed.
- SST-1's final relay call receives the same deferred-switch policy as
  CVG's `switchPassThru=false`; the add-in owner switches after qualification.
  The original call remains available to direct initialization callers.
  Existing post-diagnostic render-cache restoration is preserved.
- Newly assigned storage still requires initialization and clearing before
  a process receives it. The private owner context enforces that requirement
  through the original initialization/clear bodies; optional original
  no-clear/skip-video settings remain honored by direct initialization
  callers and cannot grant access to an earlier process's pixels.
- Original register constants use push/pop macro scopes. Canopus's unused
  diagnostic local is marked unused; clock temporaries are zero-initialized
  before their original field writers. Signed environment values are cast
  to unsigned before register-mask shifts, preserving bits without C UB.

Host evidence includes the canonical no-FPU/frame/symbol audit, both the
system-libm and privately namespaced production-fdlibm register fixtures,
nonlinear gamma/precedence, fractional PLL input, timing isolation, malformed
numeric/extent input and fault injection into complete video entries.
Native sanitizer objects retain their instrumentation metadata; only math
definitions/references are namespaced for comparison with the host libm.

This does not supply paired Voodoo1/2 board authority, exact arbitrary LFB
access capture, explicit GL/WGL multisample semantics or inherited live
SLI/AA adoption. The original one-board resource boundary remains. Complete
application scalar/RGB caller integration is supplied by the continuation
below. Complete
source compilation alone is not a host or physical admission claim for
every optional original branch. See the Part 5 report for exact results.

Part 5 continuation (2026-12-21): the actual Glide3x/Glide2x SST-1/CVG
init adapters now forward Gamma/GammaRGB through `CM_VOODOO_GAMMA_VALUE`.
The private copied record carries fixed-width binary64 encodings and four
resolved environment/registry/file strings, never process pointers. The
kernel validates the complete record and nonfinite/negative arguments
before I/O, drains the existing FIFO and calls these already-generated
complete original bodies. Zero gamma remains accepted by the original
arithmetic. The adapter supplies the string lookup service only; the
original functions retain scaling, channel/global precedence and caching.
The caller cache begins with the first application gamma entry after the
kernel's OPEN safety ramp. Copied client settings survive session reopen
and retire with their binding; SST-1 RGB does not initialize scalar's
environment cache. Original hardware failures still lose the session.
The reply contains actual loaded control points, keeping subsequent partial
GammaTable updates coherent. Client gamma arithmetic and handwritten
override policy are removed. Original source bytes and generated bodies
are unchanged. Native fixtures link the real four client adapters to the
kernel owner/model and exercise the copied request; target DLL/SDK and
no-FPU/module checks remain required. This closes that caller gap without
asserting the other obligations listed above.
