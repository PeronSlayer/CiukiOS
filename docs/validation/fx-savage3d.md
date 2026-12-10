# fx-savage3d: the Savage 3D boot probe on the SuperSavage IX/C

Directive: fx-savage3d (`docs/directives/fx-savage3d.md`, in git history). Hardware: the T23's
S3 SuperSavage IX/C, PCI 5333:8C2E revision 5, BAR0 C0100000h (MMIO,
512 KiB), BAR1 E8000000h (frame buffer), BAR2 E4000000h (tiled aperture).
Evidence: the private T23 disk logs of images `6c3b7800`, `74f361b1`,
`712f000a` (img8) and `93d20d3f` (img9), read in place; only the figures
already quoted in the directive and short register values appear here.

## The six blockers are three facts

| Image | Result | What it was |
| --- | --- | --- |
| 6c3b7800 | `mode_changed` -19 | The desktop presented another generation before the probe started; a probe for the new mode followed. Not a defect. |
| 6c3b7800 | `scratch` -12 (three boots) | Scratch allocations above the kernel heap classes; fixed by fx-r3dalloc (`eef0ea71c`). |
| 74f361b1 | `budget_phase` -110 | Preparation took 500 ms of idle-priority time during boot; fx-accellost defers and retries it once. |
| 74f361b1 | `engine_probe` -5, phase 1 | The minimum's first read of MM48584 returned FFFFFFFFh. The code of that image returned -EIO and quarantined (fx-accellost changed this to a clean refusal). |
| 712f000a | `marker_clear` -205, phase 1, expected 00048584, actual FFFFFFFFh | The same read refused cleanly (-6), then the durable marker CLEAR timed out after 3.74 s (`-VFS_ETIMEOUT`) while the first boot provisioned accounts and grew the pager. The marker stayed retained, so 3D was refused on every later boot. |
| 93d20d3f | `state_unreadable` -6, phase 1, expected 00048584, actual FFFFFFFFh | The same read. The CLEAR took 974 ms of its 1 s budget. |

The probe has reached hardware three times. Each time it stopped at the
same register, before the first write (packets=0). The other three
outcomes were software defects before any hardware access; two are
already fixed and the CLEAR is fixed here.

## The register that reads FFFFFFFFh

`save_state` read the 17 3D state registers at `0x4850C + selector*4`
through the 2D owner's BAR0 mapping. For selector 1Eh (Draw Local Control)
that is BAR0 + 48584h. RE046-B §10 lists MM48584 with `BCI: 1EH`, so the
offset and the BAR are right for the documented Savage4 register file. In
the same boots, MM48C18, MM48C60, MM48C64, MM48C10, MM48C0C and MM816C
read back normally (2D `[accel]` records). Only the 3D block answers
all ones. The read is therefore not a wrong offset or a wrong BAR.

No reference reads this block on any Savage4-class chip, and none reads it
on the SuperSavage:

- RE046-B §10 (printed p. 187): "All 3D engine registers described below
  are normally accessed via the BCI. However, they can be directly
  accessed via memory-mapped I/O." This is the Savage4 manual. It does not
  cover SuperSavage silicon (as f1-88 and f2-112 already recorded).
- RE046-B MM48C24, BCI Power Management (printed p. 228, `BCI: 5FH`):
  "With automatic clock management and BCI operation enabled for a
  particular block, the clock to that block is turned off when the block
  is idle." Bit 0 (A3D) enables automatic 3D clock management. Bit 8
  controls the 3D clock when A3D is clear.
- S3's own SuperSavage/IXC display driver writes `MM48C24 = 00001F17h`
  right after it enables the BCI and COB (MM48C18 |= 0Ch, MM48C10 =
  10001100h, MM48C0C). The value sets A3D, A2D, AMC and the engine enables.
  The same write appears in both copies of the driver in the supplied pack:
  - `UIU/A1/s3ssav.dll`, 6.13.10.1290 for the IBM subsystem 1014:01FC
    (`SSAV1014.INF`, the T23), SHA-256 `2f3afdef94a84fb1…`: at addresses
    2F5C8h and 400FEh (image base 10000h);
  - `UIU/A2/s3ssav.dll`, 6.13.10.1270 (`ssav1179.inf`), SHA-256
    `99dbb8077cb41314…`: at addresses 2F896h and 4053Dh.
- Neither display driver contains a single MMIO access to MM485xx. Its
  OpenGL ICD (`ssicdnt.dll`) contains none either, and touches only
  MM48C44 directly. The miniport (`s3ssavm.sys`) does not access MM48C24.
  They were disassembled locally with objdump only, and nothing was
  copied.
- Linux v6.1 `savage_state.c` (`SAVE_STATE`, `SAVE_STATE_MASK`, lines
  123–133) keeps a software copy of what clients write; it never reads
  the registers back. `savage_bci.c` maps MMIO BAR0, the frame buffer BAR1
  and, for `S3_SUPERSAVAGE`, the aperture BAR2 (lines 602–625). The same
  layout is used here.
- Mesa 7.7 `savage_xmesa.c` (lines 849–862) re-emits every state group
  when the context was lost: "we don't care about 2d contexts, even if
  they perform accelerated commands". Mesa uses the Savage4 register paths
  for every `chipset >= S3_SAVAGE4`, SuperSavage included (`savagestate.c`
  line 807, `savage_xmesa.c` lines 336 and 414). `savage_bci.h` line 238
  names the register `CRI_BCI_Power = 0x5f`.
- X.Org 2.3.9 reads only MM850C (`savage_dri.c` line 1030) and writes the
  tiled-surface registers MM48C40–MM48C50 (`savage_regs.h` lines 170–182,
  `savage_accel.c` around line 1077). It never touches MM48C24 or the 3D
  block.

**Cause (high confidence):** the probe depended on reading back the 3D
register file through MMIO. That access is documented only for Savage4,
used by no driver for this chip family, and on the T23 it returns all
ones. The mechanism behind the all-ones value is still open, at medium
confidence:

- (a) The SuperSavage does not decode MMIO reads of MM485xx.
- (b) The 3D engine clock is off at the read: automatic clock management
  is set (A3D=1) and the engine is idle, or the firmware left the 3D clock
  disabled (A3D=0).

Both lead to the same fix. The value of MM48C24 that the BIOS leaves is
recorded on the next trial and tells (a) from (b).

## Audit of the sequence for this family

- **BAR and offsets:** BAR0 MMIO and BAR2 aperture follow Linux
  `savage_bci.c` for `S3_SUPERSAVAGE`. The identity check (BAR2 16 MiB
  aligned, BAR1 = framebuffer) is unchanged.
- **3D state save/restore:** removed (cause above). `state()` already
  emits all 17 registers through the BCI before every triangle. The 2D
  engine does not use them (Mesa). The job now saves and restores only the
  registers that the 2D owner shares:
  - BITPLANEWTMASK MM8128 and PBD/SBD MM8170–817C, read back by halfwords
    as before;
  - MM48C40 and MM850C, read and written through MMIO as X.Org does;
  - MM48C24.

  An all-ones read of any of these still refuses before the first write
  (`state_unreadable`, naming the register).
- **3D engine clock:** before the first command of a triangle job, MM48C24
  is set to S3's value 1F17h. This happens only if the firmware value
  differs from 1F17h in the documented bits (3–0 and 11–8). The new value
  is verified by readback. If the readback does not match, the write is
  undone and the job refuses cleanly (`power_unverified`) before any BCI
  command. `restore_state` gives the firmware value back after the job's
  last event fence. Outside a 3D job, the 2D owner and the firmware
  (fx-q3vbe handoff) see what the BIOS left. Clear-only and copy-only jobs
  are 2D commands and leave MM48C24 alone.
- **Marker CLEAR (973 ms and -205):** these times are not intrinsic. The
  2D marker CLEAR of the same boots took 17–36 ms. The 3D CLEAR is an
  idle-priority background request that ran during first-boot account
  provisioning, pager growth and the logon. The fix:
  - The first CLEAR keeps its 1 s reserve inside the 5 s total.
  - A failed CLEAR in the background worker (any error except a read-only
    or absent volume) is retried after the display pin and the claims are
    returned. There are up to 10 attempts, 1 s apart, each with its own
    1 s budget (`phase=marker_clear_retry`).
  - Admission stays closed while the marker is fresh, and a mode change
    is not held up.
  - The total budget is no longer charged for the CLEAR: every hardware
    write has ended by then.
  - A synchronous revalidation (the display worker) still makes one
    attempt.
- **Scratch and heap placement:** unchanged and consistent with the
  records: heap `[3145728, cursor page)` = 12,382,208 bytes, the minimum
  needs 8,183,808 bytes, and textures sit at the top of the heap. The
  fx-r3dalloc fix keeps scratch out of the kernel heap classes.
- **Budget:** the 500 ms preparation overrun (74f361b1) is boot contention
  and is deferred and retried by fx-accellost. Phase and total budgets are
  unchanged for every hardware phase.
- **Mode change:** `mode_changed` is a superseded probe. A stop during the
  CLEAR retries clears `device.qualified`, so a late successful CLEAR
  never qualifies a revoked generation.

## What the next T23 trial records

Each register is a BAR0 offset (BAR0 printed). The reads take place before
the first write of the first minimum job. The MM485xx reads repeat the
read that the T23 already answered twice without side effects.

```
[3d] probe phase=registers bar0=c0100000 mm48c24=… mm48c18=… mm48c60=… mm48c64=… mm48c40=… mm850c=… mm48584=… mm485d4=…
[3d] probe phase=power firmware=… action=vendor|kept wrote=00001f17 readback=… restored=… job_us=… job_done=1 refusal=none
[3d] probe phase=marker_clear_retry attempt=N error=… sleep_ms=1000 elapsed_us=…   (only after a failed CLEAR)
```

The phase records keep the per-phase timings. MM48C60/64 in the registers
record are the 2D owner's last idle-proof reads (no extra status read).

How to read them:

- `mm48c24` with bit 0 set and `mm48584=ffffffff`: automatic gating of an
  idle engine. With bit 0 clear, the clock state from bit 8 is not
  established. `readback` shows whether the vendor value holds.
- `result=qualified` with `triangles=` and `copies=`: the BCI 3D path works
  on this chip. The `[3d] fullsize`, `[3d] precision` and `[3d]
  attachment` records follow for 640x480, 1024x768 and 800x600. Then a
  Quake III session logs `[3d] runtime state=reserve`.
- A `failed` result after `power` names the phase. The existing
  quarantine and the fx-accellost recovery contain it.

## Host evidence (no QEMU, no image)

- `tests/host/savage3d_backend_test.c power` (`test_t23_state_block_power`):
  - MM485xx answers FFFFFFFFh with firmware MM48C24 values 0, 1F17h and
    300h. The minimum qualifies (3 draws, 3 copies). The evidence records
    the all-ones block. MM48C24 is written 6 times (0 times when the
    firmware already has the vendor value) and is restored. The packet
    model checks that every triangle rasterizes with MM48C24 in the vendor
    configuration.
  - When a write is not verified, the job is undone and refuses with
    `power_unverified` before any BCI write, and the engine is not
    quarantined.
- Backend fault 4 (`bad_restore3d`) now drops the PBD/SBD restore and is
  still contained by quarantine. Every job and checkpoint assertion that
  checked MM48584 now checks that MM48C24 is restored.
- `tests/host/savage3d_owner_test.c`:
  - Variant 7: a dead MMIO window is refused at MM48C40.
  - Variant 10: logs the `registers` and `power` records with BAR0.
  - Variant 29: a failed first CLEAR under the pin is retried after the
    pin is released and qualifies with the marker cleared.

## References

- S3, *Savage4 Registers* RE046-B (April 1999), [bitsavers copy](https://bitsavers.org/components/s3/Savage4/RE046-B_Savage4_Registers_199904.pdf):
  §10 introduction (printed p. 187), MM48584 (BCI 1Eh), MM48C24 BCI Power
  Management (printed p. 228, BCI 5Fh), MM48C40–MM48C50 tiled surfaces.
- Linux v6.1 [`drivers/gpu/drm/savage`](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/savage):
  `savage_drv.h` (family macros, lines 116–125; MMIO size, line 229;
  status registers, lines 241–243), `savage_bci.c` (BAR layout, lines
  602–625), `savage_state.c` (`SAVE_STATE`, lines 123–133). The local
  cache is `build/downloads/f7-sources/linux-6.1-savage`.
- Mesa 7.7 [`src/mesa/drivers/dri/savage`](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2):
  `savage_3d_reg.h` (S4 selectors, lines 603–623), `savage_bci.h` (line
  238), `savage_xmesa.c` (lines 336, 414, 849–862), `savagestate.c`
  (line 807).
- X.Org [xf86-video-savage 2.3.9](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2):
  `savage_regs.h`, `savage_dri.c`, `savage_accel.c`.
- Supplied driver pack (`third_party/Ultimate Windows Driver Pack …/UIU/A1`
  and `UIU/A2`): `s3ssav.dll` 6.13.10.1290 and 6.13.10.1270,
  `ssicdnt.dl_` (expanded) and `s3ssavm.sys`, all disassembled with
  objdump. Only addresses and register values are recorded here.
