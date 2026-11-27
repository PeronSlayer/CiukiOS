# fx-t20-savage-color: preserve the rendered source during BCI copies

Research checked on 2026-11-04 after `date -Is`. Read all of `AGENTS.md`,
the supplied 17-line `fx-t23-img20.md` (no amendments or lead notes in that
file), and the lead's eight-line `launch-codex.sh`. Scope: savage-color.

## Evidence and decision before implementation

The directive's final-zero diagnosis omits a decisive intermediate stage.
In `t23-img20-BOOT.LOG` lines 403–406, **after_draw** has aperture colors
`ff4181c3`, `ffc34082`, `ff4181c3`, then zero outside. Native depth is
`bfff` inside and zero outside (canonical 16384 and 65535). After **copy**,
all those color samples become zero, including the physical sample at
(48,12) that was nonzero before copy. The final minimum and both diagnostic
draws are observed after their copies. They do not prove suppressed color
writes by the rasterizer. They point to a destructive copy.

### Primary sources rechecked

- [S3 Savage4 Registers RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  printed pp. 149–150, 188–189, 195–205 and 229: PBD/SBD byte offsets,
  draw enable, alpha/blend, destination format/address, scissor and aperture
  fields. Opened online and read from the retained vendor PDF in the lead's
  `build/lead-scratch/savage-doc/`. This is a Savage4 manual; SuperSavage
  differences need the chip-specific driver, rather than guessing from it.
- [Mesa 7.7 upstream archive](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  retained under `build/downloads/f7-sources/mesa-7.7/Mesa-7.7/`:
  `savage_3d_reg.h`, `savagestate.c`, `savagetex.c`, `savage_bci.h`,
  `savagespan.c`. Followed the Savage4 path, including the color-mask
  implementation, destination initialization and texture selectors.
- [Linux v6.1 Savage DRM state](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_state.c),
  [BCI](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_bci.c)
  and [register definitions](https://github.com/torvalds/linux/blob/v6.1/drivers/gpu/drm/savage/savage_drv.h):
  retained versioned sources under `build/downloads/f7-sources/linux-6.1-savage/`.
  Checked clear, swap, chipset-specific bitmap layout and completion events.
- [X.Org Savage 2.3.9 upstream archive](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  retained extracted source: `savage_xaa.c:459–521` constructs
  DEST_PBD_NEW | SRC_SBD_COLOR_NEW and sends destination PBD, then source
  SBD. `savage_exa.c:350–396` independently names PBD as destination and
  SBD as source. `savage_accel.c:1067–1088` programs SuperSavage aperture
  offsets with `>>6`; `savage_bci.h` and Linux agree on TILE_DESTINATION=1.
  The corresponding [upstream XAA source mirror](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_xaa.c)
  was readable online. Mesa archives and Linux raw/GitHub URLs failed
  through the web tool; the retained primary copies were read instead.
- Owner-supplied S3 `UIU/A1/s3ssav.dll` and SZDD `ssicdnt.dl_`, in the
  lead's ignored Ultimate Windows Driver Pack. The expanded ICD is 754176
  bytes, SHA-256
  `e4e1de7c85eb784c451721842f7869c7992427b04a3533d9c5cc59cfda0ccc6a`.
  Inspected with `objdump -d -Mintel`, without importing vendor code.
  Display-driver VA `152a0–152db` and `45a9a–45aba` emit `4bcc0d40`,
  destination base/descriptor, source base/descriptor, source XY,
  destination XY, width/height. VA `27717–27769` confirms that command
  with different tiled/linear descriptors. ICD VA `6957f2a3–6957f2ec`
  uses destination bit 31 for 32-bit format; `6957f477–6957f524` computes
  `(base >> 3) & 003fff00` and sends selectors 33/34. Its clear at
  `69595e95–69595ed4` matches our six-word clear.
- Windows 98 Resource Kit, `wrkc26_5.htm` and graphics paragraphs in
  `wrkc28_8.htm`, read in place at the supplied read-only path: driver
  acceleration and software fallback remain independently controlled.
  No admission gate should be relaxed to conceal a broken copy or colors.

### Command-by-command audit

| Stage / candidate | Source comparison and img20 evidence | Decision |
| --- | --- | --- |
| Power, mask, clear | MM48C24 vendor value; D7 full write mask and six-word 4bcc8c00 clear match ICD/DRM. Clear yields zero color and native zero depth. | Keep. |
| 1e local control / color mask | cc000010 has draw-update bit 26 set, Z update enabled, ONE/ZERO blending. Mesa's Savage4 color-mask code uses bit 26. | Keep; color is visible before copy. |
| 20/21, 22/23, 24/25, 27 textures | Existing control, local base, modulate/pass-through selectors and ARGB8888 descriptor follow Mesa's Savage4 path. Uploaded samples and post-draw colors are nonblack. | Keep; no source proves a black texture-stage failure. |
| 30/31/32/33 fog, stencil, Z | Fog/stencil off; reversed D16 comparison and Z offset/width agree with Mesa/ICD. Observed depth survives copy. | Keep. |
| 34 destination base / format | `(00301000 >> 3) & 003fff00 = 00060200`; add bit 31 and two tiles: 80060202. Equivalent to Mesa's `(base >> 11) << 8`. PBD/SBD offsets, separately, are byte addresses. | Keep; do not multiply/divide the color base again. |
| MM48C40 alias / bitmap tile format | SuperSavage uses base >>6 and TILE_DESTINATION=1 per X.Org/Linux. Format and width are consistent with the chip-specific paths. | Keep. |
| 35/36 draw control | Origin/scissor, D performance bit, no alpha test or dither, no culling agree with Mesa. | Keep; no discard explains nonzero post-draw colors. |
| 37/38 watermarks | Existing flush-compatible values match the preceding probe audit. | Keep; no unrelated watermark experiment. |
| 800300c8 vertices | Seven-word XYZW/ARGB/UV layout; white ARGB diffuse and integer Z reversal agree with Mesa/DRM. | Keep. |
| **4bcc14c0 copy** | Header selects **source PBD, destination SBD**. Payload instead supplies the linear destination first and tiled source second. Vendor/XAA use **4bcc0d40**, destination PBD then source SBD, for exactly that payload. Both offscreen COPY and native scanout have the mismatch. | **Use vendor/XAA 4bcc0d40 at both sites.** Keep both owned descriptors and retained GBD. |
| WAIT/event/restore | Existing both-engine completion fence, event, idle checks, saved PBD/SBD, mask, tile and power restore remain required. | Keep, including contained refusal and all diagnostics. |

Implementation decision: change only the two copy selectors and their
descriptions. Fix the independent host interpreter to load inline PBD then
SBD and resolve their source/destination roles from the header. Regressions
must preserve all source pixels while copying into the linear target and
current framebuffer at both color depths, and reject the original code.

The physical 128-byte-by-16-row diagnostic disagrees with the aperture at
(16,16) and (12,48), while matching at (48,12). Also post-draw RGB differs
from the exact expected texture color by up to three channel levels. The
checked sources do not establish the cause of either observation. Keep
these samples and the exact qualification comparisons; do not change tile
geometry, tolerances or arithmetic speculatively. A corrected copy is not
yet evidence that SuperSavage passes the complete qualification.

## Lead integration and next hardware trial

No QEMU, systemd scope or image build is run by the implementer. After the
lead's canonical build and review, the required acceptance commands are:

```bash
nice -n 19 bash scripts/test/acceptance.sh --image build/f0/ciukios.img
nice -n 19 bash scripts/test/acceptance.sh --image build/f0/ciukios.img --case acc-quake3
```

The first is the full gate; the second is an optional focused repeat. Keep
the image SHA-256 and runner `result.json` with the actual QEMU argv. The
profile has standard VGA and cannot execute a SuperSavage driver. Its exact
normal-boot argv, for a prepared runner COW overlay/FIFO/QMP directory, is:

```bash
nice -n 19 systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  qemu-system-i386 -machine pc-i440fx-9.2 -cpu pentium3 -accel tcg \
  -m 512 -smp 1 -bios /usr/share/qemu/bios-256k.bin \
  -display none -monitor none -nic none -no-shutdown -S \
  -drive file=run.qcow2,format=qcow2,if=ide,index=0,media=disk,cache=writeback,rerror=report,werror=report \
  -vga std -qmp unix:q,server=on,wait=off -no-reboot \
  -icount shift=1,sleep=on -d nochain -serial file:serial.fifo \
  -audiodev none,id=silent -device AC97,audiodev=silent
```

Use the runner for executable orchestration: it creates the overlay,
collects the FIFO and issues QMP `cont` for `-S`. Case-specific media and
input/audio devices can add argv entries. Never use a raw writable image.

On the physical reference machine, use the existing `3d=probe` policy and
the normal failed-attempt marker policy. Retain all four stage records,
all 16 pixels, texture/state/vertex dumps, three minimum-round results if
reached, final result, power restoration, marker and independent 2D state.
In particular, the next serial capture must show:

```text
[3d] probe phase=step index=7 name=copy reg=4bcc0d40 value=00000008 ... error=0
[3d] probe phase=sample stage=after_draw valid=7 ... error=0
[3d] probe phase=pixel stage=after_draw xy=16:16 color=... physical=... copy=... z_native=bfff
[3d] probe phase=sample stage=after_copy valid=7 ... error=0
[3d] probe phase=pixel stage=after_copy xy=16:16 color=... physical=... copy=... z_native=bfff
[3d] probe phase=minimum_result round=1 color=004080c0 copy=004080c0 z=16384 edge=00c04080 outside=00000000 outside_z=65535 failures=00
```

For each sampled coordinate, **after_copy color must equal after_draw
color**, physical samples must also survive, and copy must equal the
aperture source (unused alpha is diagnostic). These relations isolate the
copy fix even if texture precision still refuses admission. A fully passing
minimum also needs the exact RGB expectations above (D16 retains its
existing ±1 bound), round 2 depth rejection and round 3 Gouraud/copy checks.
Do not claim qualification from nonzero pixels alone. If RGB remains
`4181c3`/`c34082`, preserve the contained refusal and research that separate
precision discrepancy; if aperture/physical disagreement persists, retain
both readings for a source-backed SuperSavage layout audit. The diagnostic
draws must remain `admission=refused` after an original minimum failure.

Host commands, results and old-code regression evidence are recorded in
`build/codex/fx-t20-savage-color-report.md`. Lead build, acceptance and
physical evidence are still required; no new image qualification is claimed.

## Host results

- UBSan: the golden probe/native scanout, backend, owner, dead-state-block
  power, shared transport and deadline cases pass. Owner variants 0–38
  and 24 allocation failures preserve their containment/cleanup results.
- Both old production headers fail with the final independent interpreter;
  reverting only native scanout also fails the framebuffer checks. Both
  mutation binaries compile successfully before their executable failures.
- Optional RGB565/D24S8 formats and full 1024x768 D24S8 qualification pass
  with and without pacing, including six attachment fault classes.
- Savage family and qualification utility suites pass (1 and 12 tests).
- i686: 15 production objects, 116 unique external definitions, frame-size
  limit and no renderer FP/SIMD instructions pass. `git diff --check` passes.
- ASan/LSan: both focused functional cases complete, then LeakSanitizer
  fails at process exit because this sandbox restricts ptrace. Leak
  detection remains enabled; lead rerun outside the sandbox is outstanding.

No public ABI/SDK header, vendor source, panic path or diary entry changed.
