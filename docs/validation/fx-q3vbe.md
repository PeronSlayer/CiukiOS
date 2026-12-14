# fx-q3vbe: firmware VBE timeout after a Savage activation

Directive: fx-q3vbe (`docs/directives/fx-q3vbe.md`, in git history). Evidence: the private T23
disk log of image `712f000a` (SuperSavage IX/C, PCI 5333:8C2E), read in place.

## What the log shows

- Quake III's lease set mode 274 (112h, 640x480x32) through the video BIOS
  (`mode_path ... path=firmware-vbe result=0`, the Display syscall 1193 ms).
  The production Savage activation then ran in that mode (`EngineConfig`,
  marker write, CR66 reset, BCI enable, BCI self-test, `ready`). No `[3d]`
  record follows: the 3D owner never qualified or attached in this session.
- The lease's first frame never arrived; 10 s later the revoke returned the
  desktop's mode 280 (118h, 1024x768x32). `fbdev_change_begin` stopped the
  accelerator (no `stop_step` failure), then `biosvm_video_switch` issued
  4F02 BX=4118h. The BIOS was still executing at C000:01BF when the 2000 ms
  deadline fired (vector 32, timer; `reason=timeout`, not a port denial or a
  fault). Registers at the stop: EAX=1, DX=001Ah, SI=011Dh, ES=C000h,
  BP=0F6Ch (a stack frame in the 1100h stack segment).
- `family_quarantine family=video` then refused the restore to 274 and every
  later firmware mode set.
- The same session's DOS full screens made firmware calls after Savage stops
  that succeeded, but slowly: 4F02(101h) 1086 ms, mode 13h 461–495 ms, the
  4F04 save 106–122 ms. A real BIOS does these in milliseconds to tens of ms.

## The loop at C000:01BF

No T23 option ROM image exists locally (searched `legacy/local/physical/*`,
`third_party/`, `build/`); the kernel logged only 4 of the 15 bytes it read.
`83 C2 02` is `add dx,2`; `F7` starts a group-3 instruction (TEST/NOT/NEG/
MUL/DIV r/m16), not an I/O read, so the polled source is not visible in the
captured bytes. With DX=001Ah the register is unlikely to be a VGA port at
that instant (a counter, a table index or an offset is as likely).
**What the BIOS waited for is not established.** Candidates, none proven:

1. A chip state left by the activation that the stop did not give back.
   The production stop (`stop_engine`) proved idle, disabled the BCI and
   restored GBD, CR31/45/50/55, CR40 bit 0 and the COB, but not the VGA keys
   (CR38/CR39), SR08, the SuperSavage pipe selector SR26, the VGA enable and
   I/O select (3C3h/MISC bit 0), or the BCI status thresholds and shadow
   status control (MM48C10/MM48C0C) that the activation programs.
2. The BIOS clearing display memory and waiting on whatever it uses for that.
   CiukiOS asked for a clear (BX=4118h, D15=0). Both reference drivers never
   do: X.Org `SavageWriteMode` calls `SavageSetVESAMode(psav, restore->mode
   | 0x8000, ...)` ("Don't clear video RAM"), and S3's own SuperSavage
   Windows XP miniport (`s3ssavm.sys` 6.13.10.1270 in the supplied driver
   pack, `UIU/A2`) builds 4F02 with `or eax,8000h` unconditionally in its
   set-mode routine (image offset 1D537h), after CR58=13h, SR08=06h, a
   screen-off SR01 bit 5 write, and optionally CRC3 bit 7.
3. Firmware time stretched by the firmware monitor. `v86.c` emulates port
   61h bit 4 (refresh toggle) from the 1 ms tick; real hardware toggles it
   every 15.085 µs, so a BIOS delay that counts refresh toggles runs about 66
   times longer. The slow DOS full-screen calls above fit this, and the T23
   input family already timed out in exactly such a loop (`e4 61 24 10` at
   F000:3F7B, image 6c3b7800). If the 640x480→1024x768 panel path counts more
   delay than the 2 s budget allows, no Savage change helps.

The next trial records enough to decide: a failed video call now logs the 48
ROM bytes around the stop and the first 8 distinct ports the call used with
counts and last values (`step=fault_window`, `step=fault_port`); the private
boot log keeps them, never a tracked file.

## References

- X.Org xf86-video-savage master,
  [savage_driver.c](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/master/src/savage_driver.c):
  `SavageWriteMode` (BIOS path: `SavageSetVESAMode(mode | 0x8000)`, then
  `SavageInitialize2DEngine`; the non-BIOS path resets the GE with CR66
  bit 1 first), `SavageGEReset`, `SavageEnableMMIO`/`SavageDisableMMIO`
  (CR40 bit 0), `SavageLeaveVT` (streams off, `SavageWriteMode`, reset
  streams, disable MMIO). Mobile chips (MX, SuperSavage) skip the 2D
  re-initialisation on entry.
- [savage_vbe.c](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/master/src/savage_vbe.c):
  `SavageSetVESAMode` (4F14h refresh, device set, 4F02), `SavageSetVESAModeCrtc1`
  (SR01 screen off before 4F02).
- [savage_accel.c](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/master/src/savage_accel.c):
  `SavageInitialize2DEngine` (SuperSavage: BCI disable, COB, MM48C10
  thresholds, MM48C0C shadow status, BCI enable).
- [savage_regs.h](https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/blob/master/src/savage_regs.h):
  `SELECT_IGA1` 4026h / `SELECT_IGA2_READS_WRITES` 4F26h (SR26).
- [S3 Savage4 registers RE046-B](https://bitsavers.org/components/s3/Savage4/RE046-B_Savage4_Registers_199904.pdf):
  CR38/CR39 keys, CR40, CR66, MM48C18; SR26 is not in this document.
- [VESA BIOS Extension 3.0](https://courses.cs.washington.edu/courses/cse451/20wi/readings/vbe3.pdf),
  function 02h: BX D15 = 1 keeps display memory; function 03h reports it.
- Supplied driver pack: `s3ssavm.sys` (`ssav1179.inf`, DriverVer 06/13/2002
  6.13.10.1270), one `VideoPortInt10` call site behind a 4F14h filter
  (10926h); set-mode routines at 11526h and 1D2B8h. Disassembled locally
  with objdump only; nothing copied.

## Decisions and implementation

1. **Savage firmware handoff** (`savage2d.c`). The activation saves what the
   video BIOS left in 3C3h, MISC, CR38, CR39, SR08 and SR26 (read with SR08
   open, as `supersavage_mode_save` does), and MM48C10/MM48C0C after the
   engine reset. Every stop gives them back: the thresholds and shadow
   control right after the BCI disable, the ports after `restore_mmio` in the
   order of `supersavage_mode.c` `locks()`. A software refusal
   (`engine_disabled`) gives the ports back at once. An fx-accellost
   recovery carries these values like the existing CR/GBD ones, because the
   re-run activation would otherwise read its own programming. A quarantined
   engine whose leases were released is still never written (unchanged).
2. **Class invariant** (`fbdev_firmware_ready`, `biosvm.c` `video_owner`).
   Every firmware video entry (switch, DPMS, full-screen begin and end)
   refuses with `step=video_refused reason=accelerator_live` unless it runs
   inside a display change whose `fbdev_change_begin` stopped or abandoned
   the bound accelerator. The four call sites in `display.c` already did so;
   the check makes it binding for every accelerated family. Audit of the
   family stops: the command-interface families restore their transports
   (Intel ring/HWS/GTT, Riva PFIFO, NV, UniChrome); the MMIO/PIO families
   prove idle and hide the cursor (Radeon has no CP, Rage 128 refuses an
   active PM4, Mach64, Matrox, 3dfx, VMware SVGA). Savage was the one that
   left firmware-visible registers programmed.
3. **D15 for display-service mode sets.** `biosvm_video_switch` sets modes
   with BX = mode | C000h as both reference drivers do; `display.c apply()`
   blacks the committed mode with the CPU (`fbdev_change_clear`). The DOS
   full screen keeps the guest's clearing semantics (BX = mode | 4000h).
4. **Quarantine policy** (amendment to the f1-23/fx-biosvm rule that video
   timeouts quarantine until reboot; recorded in
   `device-firmware-ownership.md`). A video call that only ran out of time
   (`reason=timeout`: firmware still executing, no denied port, fault or HLT)
   keeps the VGA leases and arms one recovery
   (`step=video_recovery state=armed`). The next complete transaction is the
   proof: a 4F02/4F01/4F03 switch with the mode read back, or the full
   screen's 4F04 restore with 4F03/4F01. In the trial order this is the
   display's immediate restore of the previous mode. Success releases the
   leases (`state=recovered`); any failure of that transaction quarantines
   the family as before (`state=failed`). DPMS and a new full screen wait
   (EBUSY) while a recovery is armed; APM stays EBUSY as for any live video
   lease. Budget: two recoveries per boot, then the permanent quarantine.
   Re-POST stays forbidden (option-ROM initialisation, f1-23), and the native
   SuperSavage provider refuses the T23 panel head, so no other recovery
   path exists. A real fix of candidate 3 needs its own directive: emulate
   61h bit 4 and PIT channel 0 from a microsecond clock in the firmware
   monitor, and measure firmware call times on the T23.

## Host evidence (no QEMU, no image)

- `tests/host/savage_firmware_handoff_test.c` (via
  `test_display_driver_model.py`): production fbdev + Savage driver + register
  model. A modelled BIOS (not ROM code) polls 1 ms per read for the engine
  idle and empty with the BCI off and the firmware registers back. After an
  activation without a stop it spins the whole 2000 ms; after the production
  stop it completes at once, also with queued work and after an fx-accellost
  recovery (carried values). `fbdev_firmware_ready` is false before the stop
  and true after it; `fbdev_change_clear` blacks only visible bytes. A
  quarantined engine's stop writes no port (the recorded gap).
- `tests/host/v86_test.c`: armed recovery keeps the leases, refuses DPMS and
  full screen, the restore proves it, budget 2, a failed proof, a fault or a
  VBE error during the recovery stays quarantined; full-screen entry timeout
  recovered by the state restore; accelerator-live refusals before any lease
  or firmware entry; D15 on display switches and not on DOS full screens.
- `tests/host/savage2d_test.c`: activation reads and restores the firmware
  keys/pipe/VGA enable/MISC on stop and on the `engine_disabled` refusal.

## Open without hardware

- Whether any of the three candidates is the actual wait at C000:01BF. The
  new fault records answer it on the next T23 trial.
- Whether 4F02 with D15 behaves on the T23 BIOS as on the reference drivers
  (expected: it is S3's own driver's call), and how long a 640x480→1024x768
  panel switch takes in the firmware VM.
- A quarantined but proven-idle Savage engine still enters firmware with its
  BCI enabled (its leases were released at the quarantine).
