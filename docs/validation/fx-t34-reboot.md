# fx-t34-reboot: a deterministic end for a restart past the storage stop

- **Directive:** `docs/directives/fx-t34-reboot.md` (2026-11-10).
- **Evidence:** T23 trial of image 6413fdaf and its two SSH updates (9cc5e956,
  05314a58), network logs of boots 1, 2, 3, 5 and 7 (private, under
  `legacy/local/physical/242560ce/net/`; facts only below, no log text).
- **Scope:** call 73 REBOOT/OFF past the point of no return, `kernel_reboot`,
  the terminal quiesce, the display acceleration attempt markers.

## What the evidence shows

1. **The last durable record is the same for a hang and a success.** In the
   next boot's black-box replay, the restart that worked (boot 5, replayed in
   boot 7) and the ones that hung end identically: the end stage
   (`not drained`, `retained=1`), `[storage] shutdown requested`, the pager
   shutdown, the C: and D: completions, `[storage] shutdown complete`. The
   success path's own `[power] stage=reset ...` record never reaches the
   disk either: after the storage stop the old sequence wrote no checkpoint
   before the ATA fence (the last terminal step), and after the fence nothing
   can be durable. Nothing distinguished "stopped in the network stop" from
   "stopped in the firmware after the reset".
2. **The reset was a CPU INIT only.** `kernel_reboot` pulsed the 8042 first
   and wrote the Intel 0CF9h hard reset only 100 port-80h delays later
   (`core/reboot.c` at HEAD 30637486e, lines 22-36). On the ICH3-M the
   keyboard controller's RCIN# only drives INIT# for 16 PCI clocks
   (datasheet 290716-001, RCIN# in Table 2-11 "Processor Interface Signals" and 5.11.1.2
   Table 5-30); PCIRST# is asserted only by the CF9h hard reset or power-up
   (Table 2-5 PCI Interface Signals, PCIRST#). So on the T23 every restart reached the firmware with
   the 8255x receive DMA, the AC'97 and UHCI bus masters and the Savage engine
   in their desktop state. The apply boot's restart, with few devices active,
   always worked; the desktop restarts hung 2 times out of 3 with the last
   frame still scanned out, which is what a video POST running on a chip left
   in its accelerated state looks like (fx-q3vbe already found that the T23's
   video BIOS must find the chip the way it left it).
3. **The old CF9h sequence itself was questionable on an ICH.** It wrote
   02h, then 06h (HEAD line 90). ICH3-M Table 5-30 lists "PORTCF9 write, where
   RST_CPU (bit 2) was a 0 and SYS_RST (bit 1) transitions from 0 to 1" as an
   INIT# source: on the literal reading the first write is itself a soft
   reset. The datasheet's own hard reset without power cycling is "a write to
   the CF9h register with bits 2:1 set to 1, but bit 3 set to 0" (5.17.6.1 Table 5-93 SMBus slave
   command 3) and RST_CNT (9.7.5) needs only RST_CPU rising with SYS_RST set.
4. **The retained acceleration attempt was not caused by the hang.** Boot 5
   and boot 7 both reported the Savage 3D attempt file retained, so 2D was
   off too (the s3savage declaration has no `attempt_3d_mask`, and the mask
   exempts only after a same-boot recovery, display-driver-model DM8). The
   marker was retained by boot 3 itself, at logon, 0.65 s into its 3D
   qualification: the mandatory "minimum" phase ended with `budget_phase`
   (534 ms against the 500 ms phase allowance; 497 ms of it in readback, of
   which 485 ms were 48 scheduler yields at P_IDLE), and a mandatory-phase
   overrun keeps the marker (`savage3d_owner.c` line 1216, `!budget_reason`).
   No restart path involved. Nothing clears a retained marker except the
   user's retry, so every later boot (5 and 7) stayed without acceleration.
   This is the same class as fx-t30 and fx-t34-3d (scheduler latency charged
   to a hardware allowance) in the minimum phase, which fx-t34-3d did not
   cover; it is reported to the lead for the 3D track, not changed here.
   Separately, an attempt that *is* in progress when storage stops would be
   read the same way at the next boot; that is fixed below.
5. **The T23 FADT is revision 1** (the boot log's ACPI S5 fallback record):
   no RESET_REG (introduced with FADT revision 2), so the ACPI reset is not
   available there; Intel bridges get the CF9h path.

## Unbounded waits after the storage stop (audit)

| Step | Code | Bound before | After |
| --- | --- | --- | --- |
| netlog flush | `net/lwip/netlog_udp.c` `netlog_flush` | 1 s deadline | unchanged; stage record first |
| bootstat clean shutdown | `core/bootstat.c` `store` (raw sector + FLUSH) | the ATA request's own timeout | unchanged; stage record first |
| DOS display owner | `vm/dosvm_fullscreen.c` `dosvm_fullscreen_prepare_power` | returns `-EBUSY` instead of waiting | unchanged |
| display accelerator | new `fbdev_power_stop` | (not stopped before) | 2 s for the 3D pin and the presenter lock; driver stops are bounded (fx-accellost) |
| network | `drivers/net.c` `net_power_quiesce`, `net_e100.c` `e100_stop` (selective reset, 100 x 1 ms) | 2 s deadline, counted loops | unchanged |
| audio | `audio/audio_dev.c` `audio_power_quiesce` (EC stop 500 ms, locks 2 s) | bounded | unchanged |
| USB | `usb/usb_core.c` `usb_power_quiesce` | 2 s per host | unchanged |
| ATA fence | `drivers/ata.c` `ata_power_quiesce`, `ata_dma.c` `ata_dma_revoke` | register writes, no waits; a failed bus-master revoke panics (line 330) | unchanged |
| reset | `core/reboot.c` | 8042 poll 10000, triple fault | hard reset first, then the same |
| **any of the above** | | a stuck step with interrupts on hung forever | **restart watchdog: 20 s, timer interrupt, `kernel_reboot`** |

The driver steps were already individually bounded by earlier audits
(f0-40, fx-hlautorun, fx-reboot-busy); what was missing was a bound on the
sequence as a whole and a reset that does not depend on the CPU INIT.

## Sources

- Intel 82801CAM ICH3-M datasheet, 290716-001:
  [PDF](https://edbatalha.info/compaq-n610c/Intel%2082801%20ICH3-M%2029071601.pdf)
  (also linked from `f0-30-irqoff-audit.md`): 9.7.5 RST_CNT; Table 5-30
  "INIT# Going Active"; Table 2-5 PCIRST#; Table 2-11 RCIN#; 5.17.6.1 Table 5-93
  SMBus commands 3/4 ("HARD RESET WITHOUT CYCLING ... equivalent to a write to
  the CF9h register with bits 2:1 set to 1, but bit 3 set to 0"); 9.9 TCO
  registers, NO_REBOOT strap (D31:F0 D4h bit 1), TCO1_TMR 0.6 s ticks
  (2.4-38 s), SECOND_TO_STS reboot by PCIRST#, first timeout SMI#.
- Linux [arch/x86/kernel/reboot.c](https://raw.githubusercontent.com/torvalds/linux/master/arch/x86/kernel/reboot.c):
  `native_machine_emergency_restart` order ACPI, KBD (10 pulses, `kb_wait`
  0x10000 polls), ACPI again, EFI, BIOS, CF9 (only when `port_cf9_safe`,
  set by the PCI type 1/2 probe, or `reboot=pci`; writes `cf9|2`, then
  `cf9|6` warm / `cf9|0x0e` cold), triple fault; `machine_real_restart`
  writes CMOS 0Fh = 0 ("Write zero to CMOS register number 0x0f, which the
  BIOS POST routine will recognize as telling it to do a proper reboot");
  the DMI table adds `reboot=pci` for machines whose keyboard reset hangs
  (no IBM/Lenovo entry); `native_machine_shutdown` stops the local APIC and
  restores the boot interrupt mode before any reset.
- Linux drivers/acpi/reboot.c history and LKML discussion
  ([2010-06 thread](https://lists.openwall.net/linux-kernel/2010/06/02/571),
  [commit "Make sure the FADT is at least rev 2 before using the reset register"](https://gitea.osmocom.org/dect/linux-2.6/commit/95cf3e12e7f659e536215b37c67d46f3e2ce95cc)):
  RESET_REG exists from FADT revision 2; ICH firmware points it at SystemIO
  0CF9h with value 06h (one write); Windows writes it as one byte and goes
  straight to the keyboard controller if it fails; PIIX needs two writes.
- Linux [drivers/watchdog/iTCO_wdt.c](https://github.com/torvalds/linux/blob/master/drivers/watchdog/iTCO_wdt.c)
  (TCO v1 for ICH..ICH5: clears NO_REBOOT at D31:F0 D4h, by default turns
  the TCO SMI off): consulted for the watchdog decision below.
- Windows 3.1/95 display driver model: GDI calls the driver's `Disable`
  when Windows exits, and the driver resets the display hardware to its
  pre-Windows state
  ([Windows 3.1 DDK, Enable/Disable](https://fragglet.github.io/dos-help-files/ddag31qh.hlp/dispenable.html),
  [hardware state](https://fragglet.github.io/dos-help-files/ddag31qh.hlp/disphardware.html),
  [Windows 95 DDK, enabling and disabling the physical device](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S27CD.HTM)).
  No primary source was found for the reset write Windows 98 itself uses;
  the RESET_REG behaviour above is reported for the NT line. CiukiOS follows
  the documented split: the display returns to its firmware state before the
  reset, and the reset is chipset-based.

## Decisions

1. **Reset order** (`core/reboot.c`, `ciuki/reboot.h`): disable (IF, CR4.PGE),
   CMOS shutdown status 0Fh = 0 (Linux `machine_real_restart`; a firmware
   call in the BIOS VM has unfiltered CMOS access through `fs_cmos_bios_data`,
   so a stale resume code cannot be ruled out), **then the qualified hard
   reset first** on an Intel ISA/LPC bridge, a 1 ms settle (PCIRST# lasts
   1 ms), then the 8042 pulse (bounded), then the triple fault, then
   `cli; hlt`. CF9h before the keyboard is what Linux's `reboot=pci` DMI
   quirks select for machines whose keyboard reset hangs, and what Windows
   does through RESET_REG on ICH firmware. FULL_RST stays clear (no power
   cycle: the EC of a laptop may treat SLP_S5# as an off request).
2. **CF9h writes** (`reboot_cf9_writes`): ICH, one write `base|06h` (after
   writing `base` when RST_CPU already reads 1); PIIX/PIIX3/PIIX4 keep
   `base|02h`, `base|06h`. Reserved bits are preserved, as Linux reads the
   register first.
3. **Restart watchdog** (`core/power_stage.c`, `arch/pic_pit.c`): armed by a
   REBOOT right after storage is durable and stopped, 20 s, checked on every
   timer interrupt; on expiry `kernel_reboot` (no lock, no log: the timer may
   have interrupted a record writer). Never armed for OFF (a power off that
   cannot finish keeps "It is now safe to turn off your computer"). 20 s
   covers the worst case of the bounded steps (netlog 1 s, the display stop
   2 s, network 2 s, audio 2 s, USB 2 s, the black-box checkpoints 2 s each).
4. **ICH TCO hardware watchdog: not used.** It would also cover a hang with
   interrupts off, but on the ICH3-M the first timeout raises an SMI# owned
   by the laptop firmware, whose handler is undocumented; making it reboot
   needs NO_REBOOT cleared (impossible when the SPKR strap is set) and the TCO
   SMI disabled in SMI_EN, a firmware policy change; and an armed timer
   survives an INIT-only reset into the next boot (the CF9h hard reset
   resets it), so the next boot would have to halt it before the second
   timeout. The steps after the storage stop run with interrupts on except
   short register sections, so the timer-interrupt watchdog covers the
   observed failure. Revisit only with hardware evidence of an interrupts-off
   hang.
5. **Stage records** (`core/power.c` `power_shutdown_stage`,
   `core/power_quiesce.c`): after the storage stop every stage first writes
   `[power] shutdown stage=<name> kind=<reboot|off>` and checkpoints the
   black box (its raw sectors stay writable until the ATA fence): `netlog`,
   `bootstat`, `dos-display`, `display` (restart only), `network`, `audio`,
   `usb`, `disk`. `disk` is the last durable record by construction. A CMOS
   NVRAM byte was rejected: bytes 0Eh-7Fh belong to the firmware (the
   checksum covers 10h-2Dh, and the ThinkPad firmware keeps state in the
   extended bank, e.g. the mixer byte 60h CiukiOS already reads); Linux's
   PM_TRACE uses the RTC time registers for the same reason and corrupts
   the clock.
6. **Reading at the next boot** (`power_previous_shutdown_report`, from
   `power_discover`): the previous boot is the black-box replay after its
   last boot banner (the whole replay when the ring wrapped inside it); the
   last stage record is printed. `final=1` means every device stop ran and
   the reset or soft-off followed, so a hang was in the reset or the
   firmware. An image without stage records reports `stage=storage-stopped`.
7. **Display stop for a restart** (`fbdev_power_stop`, called by
   `power_shutdown_display` after the DOS owner returned): the bound
   driver's stop as before a VBE mode change; best effort, never a refusal.
   Not for OFF (the desktop must still draw the safe-to-turn-off screen).
8. **Acceleration attempts** (`drivers/video/attempt.c`, `fbdev.c`,
   `power.c settle_display_attempts`): before the first final flush, after
   the end stage, the attempt store refuses every new BEGIN (`-ECANCELED`;
   CLEAR and diagnostics stay allowed), fbdev refuses new 3D pins and
   cancels the pin in progress (the owners' cancellation clears their
   marker), and the shutdown waits at most 2 s (a quarter of the request's
   remaining budget) while a 2D activation (`accel_queued`) or a 3D pin is in
   progress. A refusal before the flush reopens both. A hang after the
   storage stop cannot change a marker any more (nothing reaches the disk
   but the black box), so it is never counted as a failed attempt. Markers
   an owner retains on purpose (a failed or overrun qualification) are left
   alone and counted in the `[accel] shutdown attempts ... open=` record.
   Drivers with private marker I/O (trident, neomagic, rage128) are covered
   by the fbdev settle (their attempt runs under `accel_queued`), not by the
   BEGIN latch.

## Records the next T23 restart prints

The first boot of an image with this change, after a restart from img34,
reports `[power] previous shutdown stopped at stage=storage-stopped kind=unknown stages=0 final=0`.
A restart from this image then prints, in order (serial/netlog up to the
network stop, black box up to `disk`):

```
[accel] shutdown attempts busy=0 open=0 waited_ms=0 bound_ms=2000
[storage] shutdown requested
[storage] shutdown complete
[power] shutdown stage=netlog kind=reboot
[power] shutdown stage=bootstat kind=reboot
[power] shutdown stage=dos-display kind=reboot
[power] shutdown stage=display kind=reboot
[power] display stop result=0
[power] shutdown stage=network kind=reboot
[power] shutdown stage=audio kind=reboot
[power] shutdown stage=usb kind=reboot
[power] shutdown stage=disk kind=reboot
[power] stage=reset fallback=8042-triple-fault
```

and the next boot:

```
[power] previous shutdown stopped at stage=disk kind=reboot stages=8 final=1 (every device stop ran; the disk fence and the reset or soft-off followed, nothing later is durable)
```

A hang in a device step shows `final=0` and that step's name; the watchdog
then resets the machine within 20 s of the storage stop.

## Host evidence

- `tests/host/sweep_test.c` (via `tests/host/test_sweep.py`
  `test_production_parser_and_reboot`): hard reset before the pulse and
  after the firmware handoff, settle 1000 delays, the stuck/unqualified
  fallbacks, the PCI-only path; `reboot_cf9_writes` for all 256 register
  values (never SYS_RST alone on an ICH, reserved bits kept), PIIX order.
  Fails on HEAD's `reboot.c` (`hard` called after the pulse).
- `tests/host/reboot_serial_test.c`: serial drained before every reset op.
- `tests/host/power_stage_test.c`: replay parsing (banner bound, last
  stage, kind, final, img34 fallback, wrapped ring, bounded tokens) and the
  watchdog (deadline, one shot, disarm).
- `tests/host/power_runtime_test.c` `test_t34_reboot`: stage records
  durable and ordered after the storage stop, watchdog armed once after the
  flush for REBOOT only, display stop for REBOOT only (failure recorded,
  never a refusal), attempt settle before the flush, bounded, reopened on a
  refusal and not past the point of no return, boot report.
- `tests/host/power_sleep_test.c`: one stage record per terminal step in
  order, display stop after the DOS owner, none after a refusal or on the
  suspend/forced path.
- `tests/host/fbdev_test.c` `power_stop_tests`: stop under the presenter,
  3D pin cancelled and awaited, bounded wait refusal, failed stop kept,
  settle latch refuses pins and reopens.
- `tests/host/display_attempt_test.c` `shutdown_latch`: BEGIN refused with
  nothing written, CLEAR allowed, retained still reported, reopened, open
  count.
