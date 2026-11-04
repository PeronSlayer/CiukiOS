# fx-savage-probe2: SuperSavage minimum command audit

## integ19 conflict round 1: combined evidence and diagnostics

Integration research checked on 2026-11-04 (`date -Is` before writing).
The [S3 RE046-B register manual](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf)
still defines destination format with bit 31; preserve probe2's correction
and its independent per-round predicates. The retained versioned
[Linux v6.1 BCI source](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c)
separates FIFO availability from completion events; preserve all existing
WAIT/event/idle proofs. The upstream web fetch failed; the local primary
copy under `build/downloads/f7-sources/linux-6.1-savage/` was rechecked.
The Mesa and X.Org archive fetches also failed; retained versioned sources
and both branches' command audits remain the programming references.

[Microsoft resource locking](https://learn.microsoft.com/en-us/windows/win32/direct3d9/locking-resources)
requires serialized accelerator and CPU access. The Resource Kit sections
`wrkc26_5.htm` and `wrkc28_8.htm`, read in place, and Microsoft's
[OpenGL implementation overview](https://learn.microsoft.com/en-us/windows/win32/opengl/generic-implementation-and-hardware-implementations)
support retaining software fallback and independent acceleration gates.
No new MMIO programming, memory-ordering policy or admission rule is needed.

Merge decision before implementation: keep both branches' buffered evidence
formats and tests. Use probe2's `minimum_result` as the pixel decision,
then perfgl's two diagnostic-only draws on a restored mismatch; preserve
the original expected/actual pair and contained refusal across auxiliary
budget expiry. Keep all buffered output after finalized deadline, marker
and qualification decisions. Keep perfgl owner variants 31–36 and move
probe2's slow-output variants to 37–38 so both regression sets execute.
Host checks and remaining lead validation are recorded per conflict round
in `build/codex/integ19-merge.md` and `build/codex/beta-img19-report.md`.

Research checked on 2026-11-04 (`date -Is` before writing). Directive:
[`fx-savage-probe2`](../directives/fx-savage-probe2.md), read completely;
the supplied file has 21 lines and no separate amendments or lead notes.
The launch script's restrictions match the implementer's explicit instructions.

## Evidence and pre-implementation decisions

The img18 first job completed its state, draw and copy packets, with status
07e00000, FIFO zero and advancing MM48C64 events; restoration succeeded.
The final `expected=004080c0 actual=00000000` does not identify which color
attachment failed: the old decision overwrites the color sample with the
copy sample. Its unchanged color expectation implies the checked D16 sample
was within 16383..16385. This is evidence against calling the whole 3D
engine clock-gated, not proof that its color pipeline works.

Primary references checked before code changes:

- S3 [Savage4 Registers RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  especially printed pp. 188–207, 228 and the BCI command definitions.
  The bitsavers URL in earlier records failed (403); the vendor manual
  was also read from the retained PDF in the integration checkout's
  `build/lead-scratch/savage-doc/`. No register PDF was present in this
  worktree's `third_party/`; the owner's original driver pack is readable
  in the integration checkout's ignored `third_party/`.
- [Mesa 7.7](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  `savage_3d_reg.h`, `savagestate.c`, `savagetex.c`, `savagerender.c` and
  `savage_bci.h`; [Linux v6.1 Savage DRM](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/savage),
  `savage_drv.h`, `savage_state.c`, `savage_bci.c`; [X.Org Savage 2.3.9](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `savage_bci.h`, `savage_accel.c`, `savage_dri.c`. Archive/raw web fetches
  failed; used the retained versioned primary sources under the integration
  checkout's `build/downloads/f7-sources/`.
- S3 `UIU/A1/s3ssav.dll` and its SZDD-compressed `ssicdnt.dl_` in the
  supplied Ultimate Windows Driver Pack. Locally expanded ICD is 754176
  bytes; no vendor code or binary is added to the repository. Display
  driver VA 2f5c8 writes MM48C24=1f17. ICD VA 6957f2a3..6957f2ec sets or
  clears **destination bit 31** for 32/16-bit formats and computes width
  in 32/64-pixel tiles; 6957f477..6957f524 encodes the destination address
  as `(base >> 3) & 003fff00` and emits BCI 96020033 (Z/destination).
  6957dd80..6957ddb0 and 6957e021 emit watermark state. Some display-driver
  routines use Savage3D registers/vertex formats; do not transplant those
  into the Savage4/SuperSavage path.
- Intel [SDM volume 3A](https://cdrdv2.intel.com/v1/dl/getContent/671190),
  memory types/strong UC ordering (current edition §14.3). Keep the existing
  volatile integer accessors, UC owner mappings and posted-write drain;
  CPU ordering alone does not establish completion of GPU work. Keep the
  existing WAIT 2D|3D + MM48C64 event and MM48C60 idle proof.
- Windows 98 Resource Kit, local `wrkc26_5.htm`, `wrkc28_8.htm` in
  `/home/peronslayer/Desktop/CiukiOS/build/rskt`: hardware acceleration is
  a driver responsibility and can fail independently of the DIB fallback.
  Microsoft [OpenGL implementations](https://learn.microsoft.com/en-us/windows/win32/opengl/generic-implementation-and-hardware-implementations)
  and [resource locking](https://learn.microsoft.com/en-us/windows/win32/direct3d9/locking-resources):
  retain software fallback and serialize CPU inspection with the accelerator.
  The latter documents the ownership principle, not S3 register programming.

### Command-by-command comparison

| Operation / BCI selector | img18 versus primary sources | Decision |
| --- | --- | --- |
| MM48C24 power | Same 1f17 as S3 display driver; bits 3:0/11:8 match on T23; bit 13 is reserved | Preserve existing vendor value and documented readback mask; no new reserved-bit programming or speculative delay |
| MM850C / MM485xx | SuperSavage X.Org PM/display driver do not need MM850C; ICD writes 3D state via BCI | Keep MM850C read-only evidence; never use dead MM485xx reads to verify state |
| D7 write mask | 960100d7, ffffffff matches DRM/ICD clear | Keep |
| Color / depth clear | 4bcc8c00, inline PBD, color, origin, width/height matches DRM and ICD; inverted integer depth | Keep; sample both attachments before/after clear |
| 1e draw local | c4000010 plus depth/alpha/blend bits: draw enable, both flushes, Gouraud, ONE/ZERO matches Mesa fields | Keep; no destination/Z write-low watermarks while flush bits are set |
| 20/21 texture control | Bias 8, max level 15, clamp/filter fields derived from Mesa; unused second unit retains deterministic state | Keep |
| 22/23 texture address | Local VRAM base OR 2 matches Mesa's local-memory branch | Keep; record uploaded texture samples |
| 24/25 blend | Texture modulation when enabled; 00850405 / 00870407 when disabled matches Mesa NoTexMap/NoTexMap1 | Keep; golden-test both texture enable and disable |
| 27 texture descriptor | Size/format + bit 25 for unit 0; no unit-1 enable/loop for minimum; palette size 256 | Keep; no perspective-disable/reserved bit 27 |
| 30 fog / 31 stencil | Fog off, stencil disabled with full masks, matching Mesa | Keep |
| 32 Z control | Integer Z, reversed comparison GREATER for logical LESS, depth enabled, Z/W select bit 31 | Keep; first job's original checked depth passed |
| 33 Z buffer | Base in 2 KiB, D16 width in 64-pixel tiles, D24S8 width in 32-pixel tiles | Keep; matches vendor ICD and Mesa |
| 34 destination | **Bug:** bit 31 always set; reserved bit 7 used to distinguish RGB565/8888. Vendor ICD, RE046-B and Mesa format field use bit 31 | Use bit 31 only for XRGB8888, clear it for RGB565; do not set reserved bit 7. Mesa's initial-state `1<<7` is an unexplained reserved-bit write, not a format definition |
| 35/36 draw control | Origin zero, inclusive 63x63 scissors, performance bit 11, culling disabled (01), normalized coordinates; no XY offset because vertices include bias | Keep |
| 37/38 watermarks | Z read 24/24, write 0/0, destination flush 01, texture read 15, destination write-low zero match Mesa flush configuration | Keep. S3 display driver's 16001808/40800800 are a different no-flush configuration; do not mix with our local flush bits |
| 800300c8 draw | Three inline vertices; no specular and no UV1, seven words each; XY sample bias and integer Z reversal follow Mesa/DRM | Keep; golden-check header and all vertex words |
| 4bcc14c0 copy | DRM uses source PBD_NEW to retained GBD; this path adds inline SBD_NEW for an owned linear scratch target | Valid X.Org/BCI selector combination; keep GBD untouched; inspect source before copy and both targets after copy |
| WAIT/event | Vendor ICD/DRM wait before global state; our previous packet's trailing c0030000 + event proves both engines idle before next packet | Keep stronger serialized proof; no DMA/COB changes |
| MM48C40 alias | X.Org SuperSavage uses base shift 6 instead of other chips' 5; 16/32-bit modes use 4/8 KiB alias pitch | Keep; compare aperture and raw physical destination samples |
| Destination tiling | 128-byte rows, 16 rows/tile, padded stride; TILE_DESTINATION=1 on SuperSavage, unlike Savage4 TILE_16/32=2/3 | Keep |
| Texture tiling | Mesa selects `tileInfo_pro` after Savage4: 32x16 ARGB tile containing eight row-major 8x8 subtiles; 16-bit is 64x16 | Keep; golden-test subtile boundaries and rows, independent of destination tiling |
| Restoration | Local owner restores mask, PBD/SBD, tile and power; upstream persistent X server context differs | Keep containment, guards and budgets; emit logs only after ownership is released |

The proven format correction affects RGB565 and removes an undocumented
bit from the 32-bit minimum. It does **not** prove the cause of the img18
32-bit pixel failure. Independent staged evidence is required on silicon.

## Implemented observations and decision table

Only the first 64x64 qualification job adds CPU observations. Four windows,
`before_clear`, `after_clear`, `after_draw`, `after_copy`, sample (16,16),
(48,12), (12,48), (63,63). Each window requires the existing engine-idle
proof, uses at most 20 VRAM loads (16 after the first), and restores
MM48C40 before the next command or return. It uses the existing 1 ms CPU
readback limit. A late window returns -ETIMEDOUT for the owner's existing
clean deferral handling; a failed tile operation uses normal restoration
and containment. Neither condition can qualify the minimum. A partial
snapshot has per-resource validity and an error, so zeros cannot be
mistaken for complete evidence.

The color sample is read through both the tiled aperture and the physical
128-byte-by-16-row layout in linear VRAM. Copy samples are native linear
VRAM. `z_native` is the inverted D16 word; canonical `z` in the result is
65535 minus that word. Four uploaded texture samples span distinct 8x8
subtiles. All attachment bases, the 17 successfully emitted state values
and the 22 first-triangle words are retained. Logging is after engine
ownership, grouped below the 256-byte production line limit. No new draw,
copy, WAIT or DMA commands are introduced.

Each of the existing three qualification rounds records its color, copy,
canonical depth, texture-edge color and outside color/depth separately.
The result mask reports all failed predicates; `expected/actual` keeps the
first one in the table's order. Full color/copy equality, depth and outside
preservation are now checked on every round, catching a farther triangle
that wrongly changes depth while leaving color unchanged.

| Mask | Predicate |
| --- | --- |
| 01 | Primary textured color differs |
| 02 | Copied primary textured color differs |
| 04 | Canonical depth outside 16383..16385 |
| 08 | First-round texture-edge sample differs from c04080 |
| 10 | Outside color changed from zero |
| 20 | Outside depth changed from 65535 |
| 40 | Third-round Gouraud channels differ by more than two levels |
| 80 | Any color/copy pixel differs (RGB) |

For example, good color plus zero copy reports 82; zero color plus a good
copy reports 81. Z can pass independently in either case. A second-round
04 identifies a depth rejection/write defect, while the first round's
source/copy results remain intact. The success-only phase-reset condition
also preserves the actual failed phase on a clean timeout or busy return.

### Review P2: diagnostic output and deadline accounting

Follow-up checked on 2026-11-04 (`date -Is` before writing). The lead's
`fx-savage-probe2-review-1505.md` reproduces a successful minimum becoming
`budget_phase` after a sample log consumes 600 ms. Production
`src/kernel/core/output.c` can wait for serial evidence capacity. This is
output latency, not GPU execution or CPU inspection time.

The [Linux v6.1 Savage BCI implementation](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c)
distinguishes completion events from FIFO availability; the retained primary
source was rechecked. The existing [Microsoft locking guidance](https://learn.microsoft.com/en-us/windows/win32/direct3d9/locking-resources)
also requires accelerator operations to finish before CPU access. Neither
changes here: all sampling, idle proofs, restoration and execution deadlines
stay in their original locations. The Resource Kit graphics compatibility
sections were rechecked in place; a serial delay supplies no evidence to
disable otherwise qualified acceleration.

Decision before implementation: emit the already buffered register/sample
dump after the final result, once deadline accounting, marker clearing or
retention, claim/cache cleanup and the qualification report are complete.
Do not pause the clock, increase budgets, bypass a real timeout, or remove
evidence. Regressions must cover 600 ms during first qualification and slow
dump output during cached revalidation (50 ms bound), including output
slower than the phase and total budgets. These delays must preserve a passing
result, a cleared marker, released claims and independent 2D acceleration.

Implemented: the dump follows the final `[3d] probe result=...` record.
It is emitted only when this attempt actually ran the minimum, avoiding
stale evidence on an earlier preflight refusal. Owner variants 31/32
reproduce failures with the former placement and pass with the new one:
600 ms on first qualification, then 51 ms, 600 ms and 5001 ms across cached
mode revalidations. At the sample log they verify that the report is already
qualified, the marker clear, claims released and the display pin released.
The pre-existing real revalidation-timeout and mandatory-overrun cases still
pass, so execution timeouts retain their original policy. The dump changes
record order only; the snapshot stage names retain the sampling chronology.

### Next integration and hardware trial (lead only; not run by Codex)

The exact required acceptance invocation, after the lead's canonical build:

```bash
nice -n 19 bash scripts/test/acceptance.sh --image build/f0/ciukios.img
```

Focused Quake acceptance (does not replace the full gate):

```bash
nice -n 19 bash scripts/test/acceptance.sh --image build/f0/ciukios.img --case acc-quake3
```

QEMU `qemu-t23` has standard VGA and **cannot execute this SuperSavage
backend**. Acceptance verifies integration/fallback, not Savage silicon.
The lead should preserve the runner's actual `qemu` argv in its result.json,
the canonical SHA-256 and the next physical T23 serial capture. The following
fully specified normal-boot QEMU command describes the profile's GPU/CPU
and disk path for a prepared COW overlay, launched by the lead under its
normal caps (the runner also adds case-specific media/input/QMP steps):

```bash
nice -n 19 systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  qemu-system-i386 -machine pc-i440fx-9.2 -cpu pentium3 -accel tcg \
  -m 512 -smp 1 -bios /usr/share/qemu/bios-256k.bin \
  -display none -monitor none -nic none -no-shutdown -S \
  -drive file=overlay.qcow2,format=qcow2,if=ide,index=0,media=disk,cache=writeback,rerror=report,werror=report \
  -vga std -qmp unix:q,server=on,wait=off -no-reboot \
  -icount shift=1,sleep=on -d nochain -serial file:serial.fifo \
  -audiodev none,id=silent -device AC97,audiodev=silent
```

This manual form needs an existing private runner directory, overlay, BIOS,
serial FIFO collector and QMP controller (`-S` stops until QMP `cont`). Use
the acceptance script for executable trial orchestration; do not use a raw
writable image or attempt a Savage hardware claim with `-vga std`.

On the physical T23 boot, with the existing `3d=probe` policy enabled and
without a retained failed-operation marker, retain these records:

```text
[3d] probe phase=targets color=... depth=... texture=... copy=... size=64x64 native_z=inverted_d16
[3d] probe phase=texture_uploaded xy=0:0,8:8,16:0,24:8 values=ff4080c0,ff4080c0,ffc04080,ffc04080 layout=pro_8x8
[3d] probe phase=state_words first=0 count=4 values=...
[3d] probe phase=vertex_words first=0 count=4 values=800300c8,...
[3d] probe phase=sample stage=before_clear valid=7 status=... fifo=0 event=... tile_color=... tile_depth=... us=... error=0
[3d] probe phase=sample stage=after_clear valid=7 status=... fifo=0 event=... tile_color=... tile_depth=... us=... error=0
[3d] probe phase=pixel stage=after_clear xy=16:16 color=00000000 physical=00000000 copy=... z_native=0000
[3d] probe phase=sample stage=after_draw valid=7 status=... fifo=0 event=... tile_color=... tile_depth=... us=... error=0
[3d] probe phase=pixel stage=after_draw xy=16:16 color=ff4080c0 physical=ff4080c0 copy=... z_native=bfff
[3d] probe phase=sample stage=after_copy valid=7 status=... fifo=0 event=... tile_color=... tile_depth=... us=... error=0
[3d] probe phase=pixel stage=after_copy xy=16:16 color=ff4080c0 physical=ff4080c0 copy=ff4080c0 z_native=bfff
[3d] probe phase=minimum_result round=1 color=004080c0 copy=004080c0 z=16384 edge=00c04080 outside=00000000 outside_z=65535 failures=00
```

The native color's unused alpha byte is diagnostic, not an admission
predicate: RGB must match; D16 accepts ±1. There are four `sample` records,
16 `pixel` records, five state groups and six vertex groups if the first
job completes. On success, minimum results for rounds 2 and 3 have mask
00 as well. The final qualification/refusal, restored-power, marker and
2D summary records remain mandatory.

- First change after clear: clear/descriptor/layout stage.
- Clear good, color wrong after draw with correct depth: color/texture
  pipeline or state; inspect uploaded subtiles, state and vertex words.
- Aperture versus physical disagreement: tile alias/addressing stage.
- Source correct after draw, copy wrong after copy: copy stage.
- Source changes during copy: source/destination descriptor or copy overrun.
- Both native paths correct, final restored readback wrong: readback/alias
  restoration stage.
- `valid!=7` or `error!=0`: incomplete diagnostic window; its phase and
  restoration/containment records take precedence over pixel values.

No current host result establishes successful drawing on 5333:8c2e rev 5.

## Host verification

- `nice -n 19 python3 -B tests/host/test_render3d.py
  RenderTests.test_t23_probe_command_golden`: PASS after the fixture repair,
  including all 24 literal packets, texture/depth disable, RGB565 format
  and packed pixels, ten independent decision faults, two partial-snapshot
  failures and all 2048 subtile offsets.
- `nice -n 19 python3 -B tests/host/test_render3d.py`: 25/26 passed in
  1204.243 s. The sole failure was the new fixture reusing an old trailing
  guard after changing physical layout; production code passed the existing
  RGB565 tests. Marking those fixture resources nonresident initializes
  their new guards, and the affected golden test then passed. The other
  25 cases were not repeated; this command's status is not claimed green.
- The broad run passed all three full sizes, 13 injected full-size faults,
  D24/S8 and RGB565 attachments, scheduling, ownership, shared transport,
  sampling and restoration. i686: 15 production objects, 116 unique external
  definitions, stack-frame limit and no renderer FP/SIMD instructions PASS.
- Base `97f155196` production code compiled with current fixtures rejects
  `probe2-format` and `probe2-decisions` (program exit 1); current code passes
  both (exit 0). Compilation failures are not accepted as rejection proof.
- `nice -n 19 python3 -B tests/host/test_savage_family.py`: PASS;
  `nice -n 19 python3 -B tests/host/test_savage_qualification.py`: 12 PASS.
- `CIUKI_DISPLAY_ASAN=1 nice -n 19 python3 -B
  tests/host/test_render3d.py RenderTests.test_t23_probe_command_golden
  RenderTests.test_t23_state_block_power RenderTests.test_owner`: BLOCKED
  at LeakSanitizer exit in this sandbox (ptrace/ptrace_scope restriction),
  not a sanitizer pass. Golden/power functional checks complete, owner
  stops at variant 0 exit. Leak detection was not disabled. Lead rerun
  outside the sandbox is outstanding.

The worktree report `build/codex/fx-savage-probe2-report.md` contains exact
commands, log paths, old/new harness and integration handoff. No ABI/public
SDK change, vendor code, new panic path, image build or QEMU run is included.
