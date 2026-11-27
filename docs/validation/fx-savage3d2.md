# fx-savage3d2: the Savage 3D minimum after fx-savage3d, and 2D containment

Directive: [fx-savage3d2](../directives/fx-savage3d2.md). Hardware: the S3
SuperSavage IX/C, PCI 5333:8C2E revision 5, BAR0 C0100000h. Evidence: the
private real-hardware log of beta-img13 (hardware image `e53ffd38`, build
`a33d8d030`), read in place; only the register values already quoted in the
directive appear here. Previous analysis: [fx-savage3d](fx-savage3d.md).

## The three questions

### What bit 13 means, and what 3F00h says

RE046-B, MM48C24 BCI Power Management (printed p. 228, `BCI: 5FH`):

| Bits | Name | Meaning |
| --- | --- | --- |
| 0 | A3D | 1 = automatic 3D clock management (clock off when idle); 0 = bit 8 decides |
| 1 | A2D | the same for the 2D engine (bit 9) |
| 2 | AMC | the same for motion compensation (bit 10) |
| 3 | AMT | the same for the mastered-transfer engine (bit 11) |
| 7-4 | | reserved |
| 8 | 3D | **0 = clock to the 3D engine enabled, 1 = disabled** |
| 9 | 2D | 1 = 2D engine enabled |
| 10 | MC | 1 = motion compensation engine enabled |
| 11 | MT | 1 = mastered transfer engine enabled |
| 31-12 | | reserved |

- The firmware value `3F00h` has A3D=0 and bit 8=1, so the video BIOS left
  the **3D engine clock disabled** (2D, MC and MT enabled, no automatic
  management). This is case (b) of fx-savage3d. A block without a clock
  answering MMIO reads with all ones is the most likely reason for
  `mm48584=ffffffff mm485d4=ffffffff`; (a), a block the chip does not
  decode, cannot be excluded from the records, but the code no longer
  depends on either (fx-savage3d removed every MM485xx read except the
  evidence).
- **Bit 13 is reserved** in RE046-B. On this chip it reads back as 1
  whatever is written: firmware `3F00h` has it set, the write of S3's
  `1F17h` reads back `3F17h`. Bit 12 (also reserved, set by S3's value)
  follows the write. The documented bits 3-0 and 11-8 of the readback
  (`F07h`) match S3's value, so `power_on` accepted it correctly.
  `SAVAGE3D_POWER_DOCUMENTED` (F0Fh) already excluded the reserved bits.
- S3's driver writes `1F17h` once, unconditionally and without readback
  (`s3ssav.dll` 6.13.10.1290, address 2F5C8h, inside the surface/engine
  set-up after MM48C18/MM48C0C; also 400FEh), and never restores it.

### Why `restored` read all ones

`restored=ffffffff` was not a register read. The old evidence code wrote
the sentinel `UINT32_MAX` whenever `power_programmed` was still set at the
end of the job. The job failed in phase 2, and the old `execute` restored
state only for failures in phase 3 or later (or timeouts). So **MM48C24 was
never restored**: it stayed in S3's configuration (`3F17h`) for the rest of
the boot, after the probe had quarantined the 2D engine. Nothing else
changed it back: the 2D quarantine (`restore_mmio`) does not own MM48C24.

### Which step returned -5

In phase 2 (`failed_phase=2`, `packets=0`) the old minimum did exactly two
things: `power_on` (verified, see above) and `checked_mmio(MM850C,
agd | 8000h)`. `power_on` can return -EIO only when undoing a mismatched
write fails, and the write matched. The -5 is therefore **the readback of
the MM850C bit-15 write**: MM850C read `00000000` before the write and the
written bit did not stick.

Sources on MM850C for this chip:

- RE046-B (Savage4, printed p. 134), MM850C Advanced Function Control:
  bit 0 mirrors CR66_0 (2D/3D engine enable), bit 4 mirrors CR58_4 (linear
  addressing), **bits 15-10 are reserved**. On the T23 CR66 was `89h` and
  CR58 `13h` (both bits set) while MM850C read 0: this chip does not mirror
  them there, so MM850C is not the Savage4 register.
- X.Org xf86-video-savage 2.3.9 `savage_accel.c`: the MS-1 tile-mode bit
  MM850C[15] is set only in `SavageSetGBD_Twister` (Savage4, Twister,
  ProSavage) and `SavageSetGBD_3D`. `SavageSetGBD_PM`, the `S3_SUPERSAVAGE`
  path, never writes MM850C. `savage_dri.c` line 1030 writes it for every
  chip without readback, commenting "AGD: I don't think this does anything
  on 3D/MX/IX".
- S3's own SuperSavage display driver (`s3ssav.dll` 6.13.10.1290 and
  6.13.10.1270) has no MM850C access at all; it writes the tiled-surface
  registers MM48C40/MM48C44 directly.

**Decision:** the SuperSavage backend never writes MM850C (execute, scanout,
download and the qualification readback). The tiled aperture is set by
MM48C40 alone, with the SuperSavage offset shift of 6 (X.Org
`SAVAGEDRISetupTiledSurfaceRegs`). MM850C is still read once as evidence.

## The sequence the minimum now follows

| Step | What | Source |
| --- | --- | --- |
| save | MM8128 (halfwords), MM48C40, MM48C24, MM8170-817C | existing owner rule; X.Org MMIO access of MM48C40 |
| power | MM48C24 = 1F17h when the firmware value differs in bits 3-0/11-8, verified on those bits | S3 `s3ssav.dll` 2F5C8h; RE046-B p. 228 |
| write_mask | BCI set register D7h (BITPLANEWTMASK) = FFFFFFFFh | Linux v6.1 `savage_dispatch_clear` |
| clear_color / clear_depth | BCI RECT, ROP CCh, SEND_COLOR, DEST_PBD_NEW | Linux v6.1 `savage_state.c` lines 816-818 |
| state | 17 Savage4 3D registers through BCI set-register (no MMIO) | Mesa 7.7 `savage_3d_reg.h`, `savagestate.c`; Linux `savage_state.c` |
| draw | DRAW_PRIM TRILIST, NO_CS / NO_UV1 vertex format | Linux `savage_drv.h`; Mesa `savageChooseVertexFormat_s4` |
| copy | BCI RECT, SRC_PBD_COLOR_NEW, inline SBD | Linux `savage_dispatch_swap` |
| restore_bci, restore_mmio | write mask, PBD/SBD through BCI; MM48C40, MM48C24 through MMIO | this backend |

The wait mechanism is unchanged (`savage2d_render3d_packet`): after an
idle proof, each packet is followed in the same burst by a BCI WAIT for the
2D and 3D engines and an event tag (BCI 98000000h | tag); completion is the
tag in MM48C64 together with the MM48C60 idle signature, as in Linux
`savage_bci_emit_event` and X.Org `WaitIdleEmpty`. A wait that fails
quarantines the 2D engine inside the 2D owner itself (reason
`event_timeout`/`idle_timeout`, not `render3d_fault`): the shared engine is
then genuinely unusable.

### Cross-check against S3's own 3D driver

S3's OpenGL ICD for this chip is `ssicdnt.dl_` in the same driver pack
folders (`UIU/A1`, `UIU/A2`; an SZDD-compressed `ssicdnt.dll`, 754176
bytes). It was expanded and disassembled locally; only the command words
and register offsets below are recorded.

- **MMIO.** Its only direct register access is MM48C44 (two stores, the
  second tiled-surface register). It never touches MM48C24, MM850C or any
  MM485xx register: clock management stays with the display driver
  (`s3ssav.dll`, MM48C24 = 1F17h above).
- **Waits.** Before each group of 3D state registers it queues
  `BCI_CMD_WAIT | BCI_CMD_WAIT_3D` (C0010000h; Linux v6.1 `savage_drv.h`:
  `BCI_CMD_WAIT` C0000000h, `BCI_CMD_WAIT_3D` 00010000h, `BCI_CMD_WAIT_2D`
  00020000h), and a wait for both engines (C0030000h) before its writes to
  set-register indices B1h and ACh. Linux v6.1 `savage_state.c` does the
  same: `BCI_CMD_WAIT | BCI_CMD_WAIT_3D` before the scissor registers
  (`savage_emit_clip_rect_s4`, DRAWCTRL0/1) and before global state
  (`savage_dispatch_state`). Here every packet already
  starts from an event-proven idle of both engines, because the previous
  packet ended with WAIT 2D|3D and an event tag. That is stricter than the
  ICD's in-stream wait, so no extra word is added.
- **State registers.** It writes the same Savage4 register indices as
  Mesa/Linux, through BCI set-register words `96nn00ii` (nn registers from
  index ii): 1Eh (DRAWLOCALCTRL), 1Fh-27h (texture), 28h (fog table, 8),
  30h-32h (fog, stencil, Z buffer control), 33h-34h (Z buffer offset,
  destination control), 35h-36h (draw control), 37h-38h (watermarks) and
  39h (texture blend color). This backend's 17 selectors (1Eh, 20h-25h,
  27h, 30h-38h) are a subset of these indices. The ICD does not write fog
  or texture blend color for a plain triangle, and this backend does not
  either.
- **Clear.** Its clear is `960100D7` (write mask) followed by a `4BCC8C00`
  rectangle (ROP CCh, SEND_COLOR, DEST_PBD_NEW). This backend's
  `write_mask` and `clear_color`/`clear_depth` steps use the same words in
  the same order.

Not verified against S3: the exact values S3 puts in each state register,
and its vertex format. The ICD computes them at run time from GL state.
Whether the Mesa/Linux Savage4 values draw on this chip is the hardware
question the next trial answers, step by step.

## A failed 3D probe no longer quarantines the 2D engine

The record `[accel] savage quarantined reason=render3d_fault phase=draw
ops=3 writes=0` came from `savage3d.c` `quarantine()` →
`savage2d_render3d_fault`. `phase=draw` is the fixed label of the 2D
owner's runtime fault record; `ops=3` are the three BCI operations of the
2D self-test, `writes=0` its host writes. The 3D probe charged it although
it had submitted no command. Then fx-accellost scheduled a 2D recovery,
which `display_attempt_prepare` refused because the 3D marker was retained
(`[accel] attempt retained ... accel-3d-s3savage-5333-8c2e.cfg`). The same
retained marker makes every later boot fall back to software 2D (DM8/f7-13
policy).

Audit of every Savage render3d failure path (before → now):

| Path | Before | Now |
| --- | --- | --- |
| `execute`, failure in phase 2 (no command) | no restore, 2D quarantined | MM48C24/MM48C40 restored by MMIO; contained |
| `execute`, failure after commands, engine idle | restore, 2D quarantined | restore; contained if verified |
| `execute`/`scanout`, restore not verified | 2D quarantined | unchanged (dirty) |
| `download`/`probe_read`, MM48C40 restore failed | 2D quarantined | unchanged (dirty) |
| guard page overwritten (engine wrote outside its attachment) | 2D quarantined | unchanged |
| packet without idle proof (2D wait failed, `cpu_safe=0`) | 2D quarantined | unchanged |
| minimum pixel/depth/copy mismatch, engine idle and restored | 2D quarantined | contained: 3D refused |
| `render3d_device_lost` at run time (generic service) | 2D quarantined | contained: 3D lost, 2D kept |
| owner `release_claims` failure | 2D flags written directly (no cursor hide, no record) | 2D fault path only without idle proof |

`contained` means: no shared register left changed (`dirty` = 0: MM48C40,
MM48C24, write mask, PBD/SBD all restored and verified), no guard overrun,
and a 2D engine that is active, not quarantined, `cpu_safe` and without a
pending event. Then:

- **during qualification** (minimum, revalidation, full-size, D24/S8,
  RGB565 gates) the device is `refused`: 3D off for this boot, no other mode
  probes again, the scratch, claims and borrowed cache are returned
  normally and the marker is cleared, so the next boot probes again. The
  result record is `result=refused ... contained=1 accel2d=1`;
- **at run time** the device is lost for the boot (the 3D service keeps its
  references), but the 2D engine keeps running.

Otherwise the previous containment applies unchanged: the 2D engine is
quarantined through its own fault path and the marker is retained.

Other families still charge their 2D engine on every render3d fault,
including a qualification refusal from a restored, idle engine. Each
`quarantine` callback calls the 2D fault path without a containment test:
`vmwaresvga3d.c` (`vmsvga_engine_quarantine`), `unichrome3d_backend.c`
(`uc_engine_quarantine`), `sis3d.c` (writes the 2D flags directly),
`intel3d.c` (`io.quarantine` → `intel_engine_quarantine`),
`i8103d_runtime.c` (`io.fault`), `virge3d.c` (`io.quarantine`),
`tdfx3d_backend.c` (`memory.quarantine`), plus `matrox3d.c`, `mach64_3d.c`
and `radeon3d.c`. Each family has its own shared-register set, so each needs
its own per-backend restore accounting and tests. None of them was the
cause of this trial's fault, so they are left for a separate directive, not
changed here.

## Records for the next trial

After `[3d] probe phase=registers ...` (unchanged):

```
[3d] probe phase=power firmware=00003f00 clock3d=off action=vendor wrote=00001f17 readback=00003f17 restored=00003f00 left=0 job_us=... job_done=1 refusal=none
[3d] probe phase=sequence power=s3ssav.dll-6.13.10.1290:MM48C24=1F17 mm850c=none:xorg-2.3.9-SetGBD_PM tile=MM48C40>>6:xorg-2.3.9 state=mesa-7.7-savage4 stream=linux-6.1-savage_state wait=bci-event:MM48C64 steps=N
[3d] probe phase=step index=I name=save|power|write_mask|clear_color|clear_depth|state|draw|copy|restore_bci|restore_mmio reg=... value=... status_before=... fifo_before=... status_after=... fifo_after=... event=... us=... error=...
[3d] probe result=qualified|refused|failed ... marker=clear|retained contained=0|1 accel2d=0|1 elapsed_us=...
```

- `restored=` is now the MM48C24 readback at the end of the job; `left=1`
  means it is still in S3's configuration because the engine never proved
  idle.
- Step `status_*` and `event` are the 2D owner's own last MM48C60/MM48C64
  reads (no extra MMIO); `fifo_*` is the used-entry field of MM48C60.
  BCI steps record the header word and the word count; MMIO steps the
  register and its readback.
- The first step with `error≠0` names the failing command. A `draw` step
  with error -5 and `fifo_after≠0` means the 3D engine did not consume the
  triangle; `result=refused reason=engine_probe phase=7` means the commands
  completed and the pixels differ (`expected`/`actual`).
- `[accel] summary accelerated=1` must stay after a refused or failed
  probe unless `contained=0`.

## Host evidence

- `tests/host/savage3d_backend_test.c power`:
  - `t23_img13_3d`: firmware 3F00h, bit 13 read back set, MM850C reads 0
    and keeps no write, MM485xx all ones. The minimum qualifies (3 draws, 3
    copies) without any MM850C write, records 11 steps, and MM48C24 ends at
    3F00h. With wrong pixels the minimum is refused, the 2D engine stays
    active and draws, MM48C24 is 3F00h again.
  - `t23_phase2_3d`: a run-time job whose MM48C40 upload write does not
    stick fails in phase 2 after MM48C24 was set: MM48C24 and MM48C40 are
    restored through MMIO, no BCI word is written, the device is lost and
    the 2D engine keeps drawing.
  - On the old `savage3d.c` (`a5fb03286`) these fail. This was checked by
    building the new `power` case against the old file, with the new-field
    checks removed. With the no-MM850C rule it fails at the first MM850C
    write. With MM850C writes tolerated, it still fails on behaviour:
    - the img13 minimum is not qualified (`e!=0`, 0 draws);
    - `power_restored` is not 3F00h;
    - a contained refusal quarantines the 2D engine, and `fill_rect`
      fails;
    - the phase-2 job leaves MM48C24 in S3's configuration and the 2D
      engine quarantined.
- Backend faults 2 and 3 (copy corruption, ignored depth test) are now
  contained refusals; faults 1 (guard) and 4 (dropped PBD/SBD restore) keep
  the 2D quarantine. The packet model rejects any MM850C write in every
  suite.
- `tests/host/savage3d_owner_test.c`: variants 10/17/18/19 now reach the
  first BCI command, which fails without an idle proof (left=1, failed,
  marker retained, 2D quarantined); variant 27 makes its non-idle engine
  explicit; new variant 30 runs the whole minimum on a readable register
  file with wrong pixels: refused, 2D active, MM48C24 restored, claims and
  cache returned, marker cleared, no second probe this boot.

## References

- S3, *Savage4 Registers* RE046-B (April 1999),
  [bitsavers](https://bitsavers.org/components/s3/Savage4/RE046-B_Savage4_Registers_199904.pdf):
  MM48C24 (printed p. 228), MM850C (printed p. 134), MM48C40-MM48C50.
- X.Org [xf86-video-savage 2.3.9](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2):
  `savage_accel.c` (`SavageSetGBD`, `_Twister`, `_3D`, `_PM`),
  `savage_dri.c` line 1030 (`SAVAGEDRISetupTiledSurfaceRegs`).
- Linux v6.1 [`drivers/gpu/drm/savage`](https://github.com/torvalds/linux/tree/v6.1/drivers/gpu/drm/savage):
  `savage_drv.h` (BCI command words), `savage_state.c` (clear, swap, state,
  `BCI_CMD_WAIT`), `savage_bci.c` (event tags).
- Mesa 7.7 [`savage` DRI driver](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2).
- Supplied driver pack, `UIU/A1/s3ssav.dll` 6.13.10.1290 (`SSAV1014.INF`)
  and `UIU/A2/s3ssav.dll` 6.13.10.1270, disassembled locally with objdump;
  only addresses and register values are recorded.
