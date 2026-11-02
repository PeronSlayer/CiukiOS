# fx-savage3d: the Savage 3D boot probe has never passed on the T23 (Quake III at 2 fps)

- **Written:** 2026-11-01 22:27 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-savage3d`, branch `wt/fx-savage3d` from `wt/beta-img9` (`124cae4fe`).

## Evidence (T23 trial of beta-img9, `93d20d3f`)

The owner reports that Quake III demo reaches its menu at about 2 fps. The hardware 3D backend is disabled at boot, so OpenGL runs in software. The probe records are:

```
[3d] probe phase=identity pci=5333:8c2e revision=5 bar0=c0100000 bar1=e8000008 bar2=e4000008 active=1 quarantine=0 idle_mask=00e1ffff idle_value=00e00000
[3d] probe phase=preflight vram=15532032 scanout=3145728 ... free_vram=12382208 required=8183808
[3d] probe phase=marker_begin ... elapsed_us=191680
[3d] probe phase=armed heap_first=3145728 heap_bytes=12382208 bar2_mapped=8388608 marker=durable
[3d] probe phase=minimum index=0 state=end elapsed_us=4882 error=-6
[3d] probe phase=marker_clear ... elapsed_us=973764
[3d] probe result=blocked reason=state_unreadable error=-6 hardware=0 phase=1 expected=00048584 actual=ffffffff guard=0 status=07e00000 packets=0 triangles=0 copies=0
```

In every T23 log kept so far, the probe has never passed. The recorded outcomes are:
- `budget_phase` (-110);
- `engine_probe` (-5);
- `scratch` (-12);
- `mode_changed` (-19);
- `marker_clear` (-205), on img8;
- `state_unreadable` (-6), on img9.

PCI 5333:8c2e is the SuperSavage IX/C. Its 2D acceleration works (`[accel] summary accelerated=1 driver=savage`). The QEMU f7 suites never run this hardware.

The private logs are read in place: `legacy/local/physical/93d20d3f/disk/LOGS/BOOT.LOG` and `legacy/local/physical/712f000a/disk/LOGS/BOOT.LOG`. Use `/usr/bin/grep -a`.

## Scope

1. **Find out why the minimum-phase read returns `ffffffff`.**
   - Which register is it (the expected value `00048584`), and through which BAR and offset?
   - Is the read legitimate for the SuperSavage family?
   - Check the family split in the Linux `savage` DRM (`savage_drv.h`: `S3_SAVAGE3D_SERIES`, `S3_SAVAGE4_SERIES`, `S3_SUPERSAVAGE`), the Mesa `savage` DRI driver and xf86-video-savage (`savage_driver.c` and `savage_accel.c`): the BCI and COB setup, the 3D register offsets and the status registers.
   - Use the Windows driver for this chip in the driver pack (`s3ssavm.sys` / SuperSavage miniport and its 3D DLL in `third_party/drivers` or `third_party/Ultimate Windows Driver Pack`). fx-q3vbe already disassembled the miniport.
   - Never invent register programming.
2. **Audit the whole probe sequence against those sources for the SuperSavage path**, not just this read. The six different blockers above point to a sequence that is wrong for this family. Check:
   - the marker writes and clears (973 ms for `marker_clear` is itself a defect);
   - the scratch and heap placement;
   - the budget;
   - the mode-change interaction.

   Record the findings in `docs/validation/fx-savage3d.md`.
3. **Fix the backend** so that, on this chip:
   - the probe passes, with the state readable and triangles and copies executed;
   - Quake III uses the hardware path.

   Keep the probe's safety model: background, budgeted, quarantine on genuine failure.
4. **Add hardware evidence for the next trial.** If the result cannot be proven without hardware, emit the records that will decide it: the register reads with BAR and offset, the BCI status, and the per-phase timings.
5. **Tests** (`nice -n 19`):
   - the f7 / Savage host suites (`rg -l savage tests/host`);
   - `scripts/test/host_kernel_tests.sh`;
   - the 3D family harness;
   - `tests/host/test_display_*.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-savage3d-report.md`.
