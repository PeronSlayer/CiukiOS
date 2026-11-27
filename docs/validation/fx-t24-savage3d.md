# SuperSavage copy and 3D submission audit

Current policy: the [round-3 decision](#round-3-decision-measured-savage-colour-tolerance)
accepts three levels per channel; it closes the round-2 precision question.

Research started 2026-11-05, after `date -Is`. Scope is item 1 of
`fx-t23-img23.md` and the owner's extended probe/admission/runtime audit.

Round 2 research (2026-11-05): the lead explicitly authorizes destination
bit 7 as a diagnostic candidate only, and selects this sweep for integration.
This supersedes the round-one exclusion below. Mesa's `savageDDInitState_s4`
sets bit 7 and enables both texture transparency controls; RE046-B p. 204
still labels bit 7 reserved. The experiment resets the emitted destination
word with bit 7 clear under the existing idle proof and completion fence,
including a contained sampling timeout. Normal admission/runtime never sets it.
The documented MM485E4 bit 24 dither switch is a separate candidate, also reset.

Historical round-2 precision cross-check (superseded by round 3): `savage-fullsize-admission.md` specifies two channel
levels for scalar/full-size comparison, but the 23-phase sample oracle permits
only one final channel level after its common UV/LOD witness. Constant nearest
texels have no sampling-position envelope to spend. The minimum will use the
existing two-level scalar comparison for RGB; full-copy, outside-clear and
coverage checks stay exact. The sweep uses the same rule for rendered RGB,
with exact copy preservation and CPU-only reads. The CPU/3D blend adds
`102030`, larger than that tolerance, so skipped writes cannot pass.

The reported `4080c0 -> 4181c3` and `c04080 -> c34082` each include a
three-level error. RE046-B p. 205 documents the dither enable, and Mesa exposes
it, but neither specifies a SuperSavage 8-bit expansion formula admitting
those values with dithering disabled. The two-level bound still refuses them.
No invented expansion rule or widened 23-phase policy is justified by these
sources; this discrepancy was sent to the lead for clarification.

The img23 log disproves the description “colour never written”: at
`after_draw` the aperture contains `ff4181c3`, `ffc34082`, `ff4181c3`;
`after_copy` contains zero. Native depth remains `bfff`. Colour production,
colour preservation and colour arithmetic must be tested independently.

Primary sources read before implementation:

- [S3 RE046-B register manual](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  sections 7, 10 and 13. Internet copy opened; retained PDF read locally.
- [X.Org Savage 2.3.9](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `savage_exa.c:350–440`, `savage_xaa.c:450–521`, `savage_bci.h`,
  `SAVAGEDRISetupTiledSurfaceRegs`. The [XAA upstream mirror](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_xaa.c)
  was also read online. XAA supplies **identical** source/destination
  descriptors; it cannot establish the inline operand order. EXA explicitly
  writes SBD=source, PBD=destination and uses retained-selector `4bcc0900`.
- [Linux v6.1 Savage DRM](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/savage),
  retained `savage_state.c`, `savage_bci.c`, `savage_drv.h`. Web retrieval
  failed. Clear has one inline destination; swap has one inline source
  and retained GBD destination. Neither proves two-inline-descriptor order.
- [Mesa 7.7](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  retained Savage DRI `savage_3d_reg.h`, `savage_bci.h`, `savagestate.c`,
  `savagetex.c`, `savagespan.c`, `savagetris.c`. Web retrieval failed.
- Owner-supplied SuperSavage `UIU/A1/s3ssav.dll` and `ssicdnt.dl_`.
  Expanded ICD SHA-256:
  `e4e1de7c85eb784c451721842f7869c7992427b04a3533d9c5cc59cfda0ccc6a`.
  Local disassembly only, no vendor code imported. Display driver VA
  `275bd–275d3` programs the 3D destination from global `656e4`; following
  triangles, `27717–27769` emits `4bcc0d40`, **that tiled source first**,
  then the linear destination. Earlier reports inferred PBD-first without
  tracing the operand provenance. That inference and the matching host
  interpreter are wrong. ICD `6957f2a3–6957f2ec` and
  `6957f477–6957f524` confirm destination format bit 31 and offset bits
  21:8 in 2 KiB units.

Decision: use explicit E2–E5 register writes followed by retained PBD/SBD
copy for every runtime/admission/probe copy and native presentation. Keep
the complete command in one bounded transport packet and its existing
WAIT/event. This removes dependence on inline ordering and preserves GBD.
Correct the independent interpreter and require asymmetric source/destination
patterns, strides and coordinates; both previous inline packets must
reproduce the destructive transition. Round 3 separately updates the numeric threshold as recorded below.

The observed RGB deltas and disagreement with the diagnostic's presumed raw
tile offsets are separate unresolved observations, not evidence that the
rasterizer never ran. The bounded diagnostic must preserve those samples
and distinguish draw, copy and shader results without admitting a failed
configuration.

The runtime audit also found missing texture transparency enable (ETT,
MM4858C/90 bit 21). Mesa `savageDDInitState_s4` explicitly requires it for
alpha test/blend; ICD `6957d9e7–6957d9f7` sets it on both units. Ciuki's
per-draw reconstruction omitted it. Set it for both units, leaving colour
compare bit 20 disabled. Model disabled texture transparency as opaque alpha
and require the existing translucent-texture equivalence tests to fail before
the fix. This applies to every state emission, including full-size/runtime.

ICD initialization `6957d948` also sets destination bit 7, like Mesa. This
contradicts earlier claims that the ICD did not set it. RE046-B and Mesa's
field declaration still mark it reserved. The lead's round-2 decision permits it only in sweep case 12, paired with the
normal textured case 0. It is cleared with a completed BCI event before
returning the owner, including after a contained timeout; normal state words
keep it zero. No other reserved bit is tried.

## Command comparison

The minimum, full-size, precision/optional-format admission and runtime use
the same `execute`, `state`, `draw_packet` and `copy_resource` functions.
The probe wrapper adds paced transfers, guards, readback and checkpoints;
it does not have a separate hardware command generator. Runtime presentation
now also calls `copy_resource`. This is why both corrections reach Quake III
submissions after admission, rather than only making a synthetic test pass.

The following is the first 64x64 job, using the img23 VRAM addresses for
readability. `960100xx` denotes one SETREG; source operands are derived from
the owned resource rather than these literal addresses. Full-size/runtime
vary dimensions, addresses and requested state through the same encoders.

| Command / field | Corrected minimum | Primary comparison and runtime implication |
| --- | --- | --- |
| Save/claim and power | Save PBD/SBD, mask, tile, power; MM48C24=`1f17` only if needed | Display driver `s3ssav.dll` VA `2f5c8`; exact restoration remains. No new MM850C write, DMA or COB setup. |
| `960100d7` | `ffffffff` plane mask | ICD `69595e1d`, Linux clear and X.Org EXA. Restored after every job, including scanout. |
| `4bcc8c00` colour clear | PBD base `00301000`, BD `11200040`, zero, origin, `00400040` | Linux `savage_dispatch_clear`, ICD `69595e95–69595ed4`. Only one inline descriptor; no operand-order ambiguity. |
| `4bcc8c00` Z clear | PBD base `00307000`, BD `11100040`, native zero | Canonical D16 `ffff` is inverted for integer hardware depth. D24/S8 clear separately masks depth/stencil writes. |
| `9601001e` local draw | `cc000010` | Mesa `savageDDInitState_s4`: colour update, Z update, ONE/ZERO blend, both pending-write flushes. ICD state emitter `6957dbca`. Alpha-tested runtime writes Z after the alpha test. |
| `96010020`, `21` texture controls | **`0025f040` on both units** | ICD `6957d9e7–6957d9f7`, Mesa `texXprEn=TRUE`. Previous `0005f040` omitted ETT. Filtering, wrap and mip bias are still requested per draw. |
| `96010022`, `23` texture addresses | `00c0f002`, valid disabled-unit base `00301002` | Mesa local-memory selector 2; ICD initialization also uses 2. Texture layout follows the post-Savage4 8x8 subtile path; no AGP selector. |
| `96010024`, `25` combiners | `00110011`, `00870407` | Mesa MODULATE and NoTexMap1. Runtime NoTexMap, REPLACE, DECAL, ADD and two-stage CURRENT sources checked against the enum equations; RGBA ADD is not the intensity-only AddAlpha operation. |
| `96010027` texture descriptor | `62000345` | 32x16 ARGB8888, unit 0 enabled, palette size field 3. ICD emitter `6957db47`; Mesa matching format/enable/loop fields. Runtime 4444/565 and second-unit loop remain separate. |
| `96010030` fog | zero | Disabled; no fog table or blend constant consumed by these combiners. ICD emits the same selector at `6957dbaa`. |
| `96010031` stencil | `000ffff7` | Disabled, KEEP operations and full masks. Runtime D24/S8 uses the same documented fields and remains independently gated. ICD emitter `6957dd3f`. |
| `96010032` Z control | `80000024` | Integer depth, reversed LESS, Z enabled. Mesa Z conversion and DRM state; ICD `6957d955` and emitter `6957dd1b`. |
| `96010033` Z base/width | `0200060e` | Base in 2 KiB units, one 64-pixel D16 tile. ICD `6957f509` emits Z and colour descriptors together. Width/format change for D24; no alias with colour. |
| `96010034` destination | `80060202` | RGB8888 bit 31, two 32-pixel tiles, base in 2 KiB units at bits 21:8. ICD `6957f2a3–6957f2ec`, `6957f477–6957f524`. **Bit 7 stays zero** except in diagnostic case 12, as authorized above. |
| `96010035` draw control 0 | `00000800` | DP enabled, zero left/top scissor; Mesa and ICD `6957d9ad`. Sweep alone also tries documented DP=0. |
| `96010036` draw control 1 | `0403f03f` | Right/bottom=63, culling disabled, normalized UV, alpha test/dither disabled. ICD `6957da2c–6957da38`, emitter `6957dcee`; runtime derives clip extents and alpha comparison. |
| `96010037` Z watermarks | `00001818` | Mesa active configuration. ICD initializes `16001808`, also present as a commented Mesa alternative; no source proves it causes this observed post-copy erasure. Keep the consistent existing Mesa configuration. |
| `96010038` destination/texture watermarks | `4f000000` | Both Mesa and ICD `6957d9a0`, emitted at `6957dda1`. Local pending-write flushes remain enabled. |
| `800300c8` triangle | X,Y,Z,W,ARGB,U,V; 22 words | DRM `savage_dispatch_vb_prim`, Mesa vertex layout. XY bias and inverted integer Z unchanged; W=1 and white diffuse for minimum. Runtime packs whole triangle batches with the same encoder and skips only absent fields. |
| **`960400e2` bitmap setup** | **PBD=`0030b000,10200040`; SBD=`00301000,11200040`** | X.Org `SavagePrepareCopy`, `savage_exa.c:350–396`: explicit destination PBD and source SBD. No GBD mutation. |
| **`4bcc0900` copy** | **source XY=0, destination XY=0, extent=`00400040`** | X.Org `SavageCopy`; same retained selectors for offscreen and scanout. Together with SETREG this is one 9-word packet. Old 8-word payload loaded the two inline descriptors in reverse roles. |
| Completion | Existing WAIT_2D/3D + ordered event | Linux `savage_bci.c:savage_bci_emit_event`; ICD full-state emitter starts with WAIT_3D at `6957de27`. Ciuki fences each state packet, preserving global-register ordering. Same owner and execution limits. |
| Restore | Mask, E2–E5, tile, power; checked reads | 3D state block is reconstructed on the next job, not restored via unreadable MM485xx. Shared 2D state is restored on an idle proof; existing fault containment remains. |

The golden host oracle records 25 commands in 24 transport packets. It
checks every word, independently of producer helper functions. The copy
regression first replays **both** previous headers, `4bcc14c0` and
`4bcc0d40`, with destination-first operands: both erase the tiled source
from a zero linear buffer while leaving native Z `bfff` intact. The explicit
EXA stream then preserves/copies 4096 asymmetric pixels at 16 and 32 bpp.
Native presentation additionally covers different source/destination pitches,
nonzero destination coordinates and border clearing. This corrects the
host interpreter's previous matching mistake as well as the producer.

Source identities used for the local audit:

| File | SHA-256 |
| --- | --- |
| `s3ssav.dll` | `2f3afdef94a84fb13c143f0ea0688705e027056c45d4fe2ac626b3337c5be4c2` |
| Mesa `savagestate.c` | `ef79ec8a2aae848ea1822dbfe4134064538c28281bec30513042c387962bd73f` |
| Linux `savage_state.c` | `c8bb7d1347327d904d9310a9ff4a524a2ebe64a81f0653ee8fa2528e2a8d855d` |
| X.Org `savage_exa.c` | `623c6091be4e06945b25205882f0039b5d3c0873f0f923135434bf7d2d345c35` |

The Mesa initialization is also readable in the
[upstream Chromium Mesa mirror](https://chromium.googlesource.com/chromium/deps/mesa/+/6da96107e2467063c72e1ec5804f0618a6ce83d3/src/mesa/drivers/dri/savage/savagestate.c).
The owner-supplied Windows 98 Resource Kit `wrkc26_5.htm` was read at the
specified read-only location for acceleration/fallback policy; it does not
specify Savage registers. No vendor binary or disassembly is retained as a
project asset, and no external source code is imported.

## Bounded fallback diagnostic

On a contained pixel mismatch in any minimum round, run these cases at most
once in the existing minimum attempt. Successful admission runs none. The
original mismatch, expected/actual values and refusal are retained even if
a diagnostic configuration works. No candidate sets hardware capability bits.

| Index | Serial name | Single controlled change / purpose |
| --- | --- | --- |
| 0 | `texture_modulate` | Corrected normal textured state; alpha test/blend disabled. |
| 1 | `texture_replace` | Bypass diffuse modulation, retain the same texture. |
| 2 | `vertex_color_z` | No texture; vertex colour plus depth. |
| 3 | `vertex_color_no_z` | Vertex colour without depth reads/writes. |
| 4 | `flat_color` | Flat instead of Gouraud constant colour. |
| 5 | `dp_disabled` | Documented draw-control DP bit cleared. |
| 6 | `rgb_plane_mask` | RGB-only `00ffffff` instead of all planes. |
| 7 | `vertex_alpha` | Alpha `80` instead of `ff`, blend/test still disabled. |
| 8 | `z_then_color` | First colour-update disabled with Z writes; then EQUAL colour draw preserving Z. |
| 9 | `rgb565` | Documented 16-bit destination, tile width, copy descriptor and pixel conversion together. |
| 10 | `cpu_dest_read3d` | CPU pattern through tiled aperture; ONE/ONE blending adds RGB `102030` through 3D, writes Z, then copies. |
| 11 | `cpu_linear_copy` | CPU linear pattern and documented linear 2D source descriptor; isolates the 2D reader. |
| 12 | `dest_bit7` | Case 0 with destination bit 7 set as in both reference drivers; no default change. Reset bit 7 under a completed fence before returning. |
| 13 | `dither_enabled` | Case 2 with documented MM485E4 bit 24 enabled; reset before returning. |

Every case samples four points before/after copy, the linear copy and D16,
plus the raw linear view as evidence. Points 0–3 are (16,16), (48,12),
(12,48), (63,63). Each sample borrow restores MM48C40
and has the existing 1 ms bound. Guard verification, per-job engine limits,
paced transfers, phase/total deadlines, durable marker reserve and owner
claim remain in force. No allocations are added. RGB565 uses a smaller
layout entirely inside the same owned allocation and restores metadata on
all exits. No engine access follows an uncontained failure. UART records
are emitted after claims are released and the result/marker is finalized.

Transfer review: img23's original minimum and two diagnostic draws took
124433 us (the 1656055 us final figure includes preparation and durable
marker I/O). Fourteen further full shadow downloads could consume the
500000 us minimum-phase budget. The sweep needs only its bounded samples;
retain complete guard checks but skip those redundant full shadow downloads.
CPU pattern seeding must likewise use at most 64 writes per tile borrow,
restore before yielding, and enforce the existing 1 ms window limit. This
changes diagnostic evidence collection only, not admission readback or the
runtime transfer policy.
The CPU/3D case deliberately adds a nonzero constant instead of using an
identity ZERO/ONE blend: an unchanged buffer alone could hide a skipped
colour write or an optimized identity operation. Interior samples must
contain the pattern plus `102030`, while the outside sample stays unchanged.

`sweep_summary.working_mask` names successful cases by index. `sweep_pixel`
separates production, preservation, copy and depth. Failure bits are 1 RGB
mismatch, 2 source changed by copy, 4 copy mismatch, 8 depth mismatch,
16 incomplete samples; transport/deadline failures also have `error` and
do not count as working. Rendered RGB uses the minimum's three-level scalar
tolerance, including RGB565 after deterministic packing/expansion. CPU-only data and outside pixels stay
exact. Source preservation and copying always stay exact. `reset=1` records a
completed bit-7 reset; `reset=2` records a completed dither reset. A failed reset
is an engine fault, never a clean refusal. The diagnostic grants no admission.

Some requested alternatives are not distinct legal hardware settings:

- This SuperSavage destination uses tiles; no source-backed linear **3D**
  destination selector exists. The linear case therefore tests 2D reading,
  while the tiled CPU pattern tests the actual 3D destination reader.
- SuperSavage TILE_DEST is 1. Values 2/3 describe Savage4 layouts and are
  not tried on this PCI device. The aperture shift remains the X.Org
  SuperSavage shift 6, independently of the bitmap selector.
- `(base >> 11) << 8` equals `(base >> 3) & 003fff00` for these owned,
  aligned bases. Both encodings are logged, rather than programming a
  different address outside the owned allocation. Alignment is already
  stricter than the 2 KiB requirement.
- Destination bit 31 selects RGB565/RGB8888; there is no separate
  documented alpha-only destination-format switch. Alpha input, blending,
  masks and texture transparency are tested through their actual fields.
- Destination bit 7 is the sole lead-authorized exception to the reserved-bit
  rule, in case 12 only. All other reserved destination fields remain zero.

Host fault cases verify fourteen-case termination, preserved initial refusal,
working mask `00002ffc` when texture sampling is black, and `00003ffc` when
bit 7 fixes the modeled texture path. They verify RGB565/mask restoration,
a sampling timeout in case 1, bit-7 reset after a case-12 timeout, quarantine
after reset-completion failure, and no sweep after an uncontained fault.
Owner tests verify one summary, fourteen state/case records, 56 pixel
records, no logging under the claim and bounded line size.
Final transfer tests also bound the whole sweep to at most 256 aperture
sample reads and inject a 1.1 ms CPU seed stall: the seed stops before
drawing that case, restores the tile/claim and does not run the next case.

## Next hardware evidence and limits

Capture the image SHA-256 with the whole result/step/sample/sweep sequence.
With the img23 allocation the normal first copy must report
`960400e2,0030b000,10200040,00301000,11200040,4bcc0900,00000000,00000000,00400040`.
`state_words` must show ETT in both texture controls. `after_copy` must
preserve `after_draw` colour and agree with the linear destination. The
minimum's three rounds must pass before full-size and precision/format gates
can grant their respective hardware capabilities.

If a minimum mismatch remains, retain `sweep_summary`, every `sweep`,
`sweep_state` and `sweep_pixel`, including non-working cases and any timeout.
These records identify a documented working case if one exists; they cannot
guarantee that one of fourteen configurations works on unknown hardware.
2D must remain active, shared state restored and the durable marker clear
for a contained pixel refusal. A failed restore must retain the existing
fault outcome, not a success marker.

The img23 pre-copy RGB deviations (`4080c0` versus `4181c3`, `c04080`
versus `c34082`) are accepted by the lead's round-3 three-level bound below.
Minimum and full-size regressions accept three levels and still reject four
levels, missing/wrong colour and a one-bit copy error. Outside writes, depth,
coverage and guards stay exact or retain their existing independent bound.
The 23-phase oracle is unchanged; no undocumented expansion formula is claimed.

Production readback uses the X.Org aperture mapping, not the old diagnostic's
guessed physical offsets. REPLACE/vertex/flat/DP/565/bit7/dither sweep results
separate the remaining cases. Hardware Quake III rendering still requires
successful minimum, full-size and relevant precision/format admission, then
actual runtime frames and native presentation. Host emulation is not that
evidence. `sdk/win32/opengl32/provider.inc:submit_request` and `encode.h`
feed the shared `render3d_step -> backend.execute -> state/copy_resource`
path; native scanout also calls `copy_resource`. Neither path contains a
probe-only copy or alpha fix.

Current exact test commands/results and success-record templates are in
`build/codex/fx-t24-savage3d-report.md` in the implementation worktree.

Final round-2 host verification: the full renderer suite passes (26 tests,
1278.447 s), including all three full-size modes, the 23-phase oracle,
attachment/shader/copy/owner fault cases and 15 i686 production objects
(116 unique external definitions). The family suite (1 test) and qualification
parser suite (12 tests) also pass. No QEMU, image build or hardware run was
performed. The +3 colour-policy question was subsequently resolved in round 3 below.

## Round 3 decision: measured Savage colour tolerance

2026-11-05: the lead accepts the img23 pre-copy `4080c0 -> 4181c3`
and `c04080 -> c34082` as SuperSavage hardware behaviour. The independent
read-only analysis in `wt/fx-claude-savage/docs/validation/fx-claude-savage.md`
confirms the same samples and position-dependent approximately 1.5% gain;
no documented arithmetic or universal multiplier is claimed. This decision
supersedes the round-2 open colour-policy item above: the Savage family's
minimum colour/copy/edge and scalar full-size comparisons allow **three
levels per channel**, through the shared private `SAVAGE3D_COLOR_ERROR`.
The sweep's rendered-colour checks inherit that bound. Full-copy equality,
CPU-only data, clear/coverage, depth and guards remain unchanged. The separate
23-phase common UV/LOD witness and final one-level allowance remain unchanged.
Four-level deviations and missing/wrong colour must still refuse admission.

Before implementation, rechecked img23 log lines 368–376 and the independent
vendor provenance (display-driver VA 15137/151cd/152a0 and 27717–27769).
The [S3 manual](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf)
and [Mesa state initialization](https://chromium.googlesource.com/chromium/deps/mesa/+/6da96107e2467063c72e1ec5804f0618a6ce83d3/src/mesa/drivers/dri/savage/savagestate.c)
were reopened online. X.Org/Linux online retrieval failed; the pinned
X.Org `savage_exa.c:350–426`, Mesa `savagestate.c:1425–1485` and Linux
`savage_state.c:874–899` were reread locally. These establish state and
copy roles, not a three-level silicon precision specification. The tolerance
is the lead's measured acceptance policy. Resource Kit `wrkc26_5.htm`
confirms acceleration/fallback policy, not GPU arithmetic.

The VM `copy_rectangle` also sends destination first under `4bcc0d40`.
Correct it to source pair then destination pair, retaining the existing
packet size, coordinates, wait/restore and ownership rules. Correct its
independent host decoder's operand roles and PBD/SBD register updates too.
No external code is imported and no public ABI is changed.

Round-3 verification is complete: focused renderer tests pass (6 tests,
35.236 s), including the new minimum and full-size boundary regressions;
full-size suite passes (777.786 s) at 640x480, 800x600 and 1024x768 plus
all 17 fault/boundary cases. Family (1 test), qualification parser (12 tests)
and VM protocol (692 scenarios) pass. The old two-level bound fails the new
minimum/full-size acceptance tests; the old VM COPY producer fails its
bind-time self-test with the corrected independent decoder. Production
compilation passes for 15 i686 kernel units (116 unique external definitions)
and the VM backend. `git diff --check` passes. Exact commands and results are
in `build/codex/fx-t24-savage3d-report.md`.

No decisions remain open for round 3. Lead review/integration, canonical
build, required acceptance and physical T23 trial remain; no hardware or
actual game-rendering success is inferred from host emulation. Next-trial
minimum RGB may differ by three levels, full-size `channel_error` may be
0–3, and source/copy equality must still be exact. Precision/format gates
and runtime frame evidence remain required as described above.
