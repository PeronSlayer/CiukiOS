# fx-savage3d2: the Savage 3D probe still fails on real hardware after fx-savage3d, and the failure quarantines 2D acceleration

- **Written:** 2026-11-02 17:55 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-savage3d2`, branch `wt/fx-savage3d2` from `wt/beta-img13` (`a33d8d030`).

## Evidence

**Trial.** The trial ran on real hardware with beta-img13: hardware image `e53ffd38`, build `a33d8d030`. The private log is read in place: `legacy/local/physical/e53ffd38/disk/LOGS/BOOT.LOG`. Use `/usr/bin/grep -a`. The 3D records are at about lines 318–354.

**The owner reports** the Quake III Arena demo still at 3–4 fps.

**Present is not the bottleneck.** fx-swpresent works:
- `[display] present … us≈21000–29000 bands=40 dst=640x480x32`, average 22–23 ms per frame;
- the game's main thread spends about 760 ms of user CPU per second, kernel 30 ms;
- OpenGL is therefore software-rasterized because the 3D probe fails.

**The probe** (fx-savage3d records, see `docs/validation/fx-savage3d.md`):
```
[3d] probe phase=registers bar0=c0100000 mm48c24=00003f00 mm48c18=00000008 mm48c60=07e00000 mm48c64=00000004 mm48c40=00000000 mm850c=00000000 mm48584=ffffffff mm485d4=ffffffff
[3d] probe phase=power firmware=00003f00 action=vendor wrote=00001f17 readback=00003f17 restored=ffffffff job_us=14 job_done=1 refusal=none
[3d] probe phase=minimum index=0 state=end elapsed_us=79550 total_us=631874 error=-5
[3d] probe result=failed reason=engine_probe error=-5 hardware=0 phase=2 expected=00000000 actual=00000000 guard=0 status=07e00000 packets=0 triangles=0 copies=0 marker=retained
[accel] savage quarantined reason=render3d_fault phase=draw ops=3 writes=0 status=07e00000 status_valid=1
[accel] summary accelerated=0 driver=savage reason=render3d_fault used=0
[accel] recover trigger=render3d_fault driver=s3savage result=scheduled
```

- **The BIOS value.** fx-savage3d asked for the BIOS-left MM48C24 value to tell (a) from (b): it is `00003F00`.
- **The power write does not read back.** The write of `1F17h` reads back `3F17h`, so bit 13 stays set. `restored=ffffffff` is suspicious.
- **The minimum still fails with -5 and no packets,** even though fx-savage3d stopped depending on MM485xx readback.
- **The failure then quarantines the 2D Savage acceleration,** so the desktop loses its BCI 2D path too (`accelerated=0`).

## Scope

1. **Decide (a) or (b) from `3F00h`.** Use the RE046 data book (printed p. 228, BCI Power Management), the S3 SuperSavage IX/C driver in the supplied driver pack (`third_party/Ultimate Windows Driver Pack`, `third_party/drivers`; S3 `s3ssavnt`/`ssicdnt` and the Win9x `s3ssav*.vxd`/`.drv` if present), and Linux/XFree86 `savage_drv`/`savage_bci`. Never invent register programming. Find out:
   - what bit 13 means;
   - why `restored` reads all ones;
   - what exactly fails inside the minimum job (which step returns -5).
2. **Make the minimum pass on this chip,** following exactly what S3's driver does before its first 3D BCI command on the SuperSavage IX/C:
   - power and clock enable;
   - Z and destination setup;
   - the order of the BCI command stream;
   - the wait mechanism.

   If the chip cannot do it, record why with evidence, and leave the software path.
3. **A failed 3D probe must never quarantine the 2D engine.** Audit the class: every render3d failure path, and which one charges `render3d_fault phase=draw ops=3 writes=0` to the 2D accel driver. Restore the 2D acceleration state the probe began with.
4. **Diagnostics for the next trial:**
   - each minimum step with its register reads;
   - the BCI status and the FIFO before and after each step;
   - which document the sequence follows.
5. **Tests** (`nice -n 19`):
   - `tests/host/savage3d_backend_test.c` (all variants, with a new one modelling `3F00h`, the bit-13 readback and the observed minimum failure);
   - the f7 / render3d host suites;
   - the display driver suites;
   - `scripts/test/host_kernel_tests.sh`.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-savage3d2-report.md`.
