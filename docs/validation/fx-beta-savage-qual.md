# Savage physical qualification handoff

Current admission policy: [fx-3dgate](fx-3dgate.md). The original protocol
below predates functional admission: its pixel/precision thresholds and marker
state are now diagnostics. The inspector accepts trusted-target records and
continues to validate provenance, functional completion and real faults.

Directive: [fx-beta-savage-qual](../directives/fx-beta-savage-qual.md).
Research checked on 2026-11-03. Qualification remains **open**: the available
T23 evidence is the pre-repair minimum failure described in
[fx-savage3d2](fx-savage3d2.md), not a post-repair hardware pass.

## Source comparison and implementation decision

- S3 [RE046-B, printed pp. 134 and 228](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf):
  MM850C bits 15–10 are reserved; MM48C24 bit 8 disables the 3D clock when
  automatic management is disabled. This is the Savage4 manual, not proof
  that SuperSavage implements the same MMIO mirrors.
- [Linux v6.1 Savage commands](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/savage/savage_state.c?h=v6.1),
  `savage_dispatch_state`, `savage_dispatch_clear`, `savage_dispatch_swap`:
  BCI state, masked rectangle clears and bitmap copies, with engine waits.
- [X.Org 2.3.9](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `SavageSetGBD_PM` and `SAVAGEDRISetupTiledSurfaceRegs`: SuperSavage setup
  does not use the Twister MM850C write; tiled offsets use a six-bit shift.
- [Mesa 7.7](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
  `savageChooseVertexFormat_s4`: reciprocal W, diffuse colour and two texture
  stages belong to the Savage4 vertex format; independent projective texture
  coordinates have restrictions.
- The exact S3 SuperSavage display-driver/ICD sequence and version/address
  evidence are recorded in [fx-savage3d2](fx-savage3d2.md#cross-check-against-s3s-own-3d-driver).
  That earlier disassembly is inherited evidence; the proprietary binaries
  were not available for a fresh disassembly in this task.

The online manual was readable. Online upstream code/archive retrieval failed;
the named Linux, X.Org and Mesa functions were checked in the lead's pinned
`build/downloads/f7-sources` cache instead. Source hashes are in the task report.
Current `savage3d.c` and its owner already implement the repaired sequence and
independent mode/format gates. The old hardware log has firmware MM48C24=3F00h,
MM850C=0, a phase-2 error before any packets, and no later gates. There is no
new observed register failure to repair. Keep the current sequence, timing,
memory bounds and software fallback; implement an offline physical-trial
inspector, without changing runtime admission or the acceleration-loss work.

## Trial and evidence

The existing cold-boot probe is the hardware probe. On the exact T23
5333:8c2e revision 5, boot the canonical candidate with `3d=probe` (or the
unattended T self-test boot), and retain the complete byte-exact serial log.
Keep its image write/readback hashes and embedded build identity. Do not
combine records from several boots or attempts. Capture register/step records,
minimum completion, all three target sizes (640x480, 1024x768, 800x600), the
precision records and each required attachment result. A missing optional
gate is missing evidence; minimum qualification alone is insufficient.

`scripts/test/savage_qualification.py` inspects one explicitly selected attempt
in one boot. It checks the hardware identity, minimum completion, restoration,
mode-specific colour/depth tolerances, precision samples, attachment results
and final admission/marker/2D state. It does not require equal colour checksums:
the existing gate allows a two-level channel difference. It never grants the
driver capabilities. The output retains the original records for review.
An explicit format refusal is a failure for a requested format, even when
minimum/D16 admission remains available at run time. At 1024x768 D24/S8 may
not fit; do not require it unless the lead chooses that trial combination.

Example, using a private acquisition directory (no game media required):

```bash
nice -n 19 python3 scripts/test/savage_qualification.py \
  --capture /path/to/trial/f0.log --acquisition /path/to/trial/acquisition.json \
  --image-sha256 <canonical-sha256> --attempt 0 \
  --mode 640x480 --require-format D24S8 --require-format RGB565 \
  --output /path/to/trial/savage-640.json
```

Acquisition metadata uses the existing physical importer fields: `model`,
`unit_identity`, `bios_version`, `cpuid`, `installed_ram`, `pci_ids`,
`target_disk_identity`, `write_sha256`, `readback_sha256`, `capture_settings`,
`build_id`, `operator_confirmed: true`. Identity must describe the real T23;
the serial identity must independently match the PCI device and revision.
Run once per requested mode/format combination. A later attempt never supplies
missing records for an earlier one. Exit 1 means failed gates, exit 2 means
incomplete evidence; exit 0 means the requested silicon gates passed, **not**
playable-game qualification.

Only after the gates pass, launch the approved freely distributable OpenGL
demo through its ordinary menu entry and default pixel-format selection.
Record exact payload hash, scene and drawable size; verify actual hardware
work rather than the opt-in capability census (which estimates eligibility).
Measure frame intervals through a reviewed observer or the game's own frame
telemetry, CPU total/idle tick deltas through the existing process snapshot
API, and audio underruns/consumed-frame deltas through the existing audio
status API. Keep observation sources and screenshot/audio references private.
CPU figures describe the whole machine, including kernel/IRQ time. Do not
substitute host model timings, desktop presents, or an unrelated boot tone.

An optional `--measurements /path/to/measurements.json` computes average FPS,
nearest-rank frame p95, CPU busy permille and audio deltas from operator
observations. Its schema is documented by `measurement_summary` in the
inspector and the host fixture. It binds image, capture, payload and mode;
it requires operator confirmation and an observation-source description.
It does not invent an observer, verify the operator's observations, or supply
a default playability threshold. Missing observations remain unmeasured.
Playable qualification still needs reviewed game progress/input/audio,
hardware-path evidence, clean exit and lead-approved budgets (including the
existing Q7 duration/whole-case timeout conflict in the demo operator plan).

QEMU has no SuperSavage path and cannot close these gates. The lead's separate
candidate regression command is:

```bash
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  nice -n 19 python3 scripts/test/run.py acc-t23 --profile qemu-t23
```

Check host memory first and run it alone against the canonical image. This
command was not run by the implementer. Physical failures must be replayed
through the existing independent pixel/depth/texture oracle and guard/restore
host cases before any further driver fix is integrated.
