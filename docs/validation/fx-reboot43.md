# fx-reboot43: restart fallback after the terminal disk fence

Research checked on 2026-11-13. Directive: `docs/directives/fx-reboot43.md` (in git history).

## Evidence and prior history

The img43 private records were inspected in place. The firmware diagnostic
identifies ICH3-M and FADT revision 1, rather than the directive's approximate
ICH4 classification. Revision 1 has no ACPI reset register. The previous
shutdown's `disk` checkpoint precedes `ata_power_quiesce()`: it proves entry
into that fence, not completion of the fence or execution of a reset.

`fx-t34-reboot.md` records two different observations: desktop restarts hung
with the keyboard reset first; an update restart hung after switching CF9
first. The current implementation restored keyboard first, removed the
firmware handoff, and bypassed its tested CF9 write planner. One returned
triple-fault attempt then ended in a permanent `cli; hlt` loop.

## Primary sources and implementation decisions

- [Linux x86 reboot.c](https://raw.githubusercontent.com/torvalds/linux/master/arch/x86/kernel/reboot.c),
  `native_machine_emergency_restart`, `machine_real_restart`, and the DMI
  reboot table: ACPI, ten keyboard pulses, ACPI/keyboard again, EFI/BIOS,
  qualified CF9, triple fault; returning attempts advance, and a returned
  triple fault goes back to keyboard. Firmware preparation selects a cold
  POST in the BIOS data area and clears CMOS shutdown status. The BIOS path
  enters an identity-mapped real-mode trampoline and is not a protected-mode
  far jump. There is no matching ThinkPad-specific reboot quirk in that table.
  Decision: use the available ACPI/keyboard/CF9/triple methods with bounded
  polling and repeated passes; retain keyboard before CF9 for the recorded
  update-restart compatibility. Do not invent a machine-specific BIOS quirk
  or introduce an unbounded firmware call.
- [Linux ACPI reboot.c](https://raw.githubusercontent.com/torvalds/linux/master/drivers/acpi/reboot.c):
  revision >=2 and RESET_REG_SUP are required; the register may be SystemIO,
  SystemMemory or bus-0 PCI configuration. Linux waits 15 ms after a write
  before the next method. Decision: discover and map the register before
  shutdown, use a byte write and a bounded 15 ms settle, and fall through
  when unavailable. Reset must not depend on AML, a worker or allocation.
- [ACPI 6.5 section 4.8.3.6](https://uefi.org/specs/ACPI/6.5/04_ACPI_Hardware_Specification.html#reset-register)
  and [FADT section 5.2.9](https://uefi.org/specs/ACPI/6.5/05_ACPI_Software_Programming_Model.html#fixed-acpi-description-table-fadt):
  RESET_REG is an 8-bit register, offset zero, described at FADT offset 116;
  RESET_VALUE is at 128; feature flag bit 10 advertises support. Decision:
  validate the table bounds/checksum and GAS address before admitting it.
  Unsupported descriptions never become guessed ports or memory addresses.
- [Intel ICH3-M datasheet 290716-001](https://edbatalha.info/compaq-n610c/Intel%2082801%20ICH3-M%2029071601.pdf),
  9.7.5 RST_CNT and Table 5-30: RST_CPU rising with SYS_RST set requests
  the hard reset; FULL_RST controls the power cycle. Decision: connect the
  already tested `reboot_cf9_writes()` planner to the actual port writer,
  including rearming an already set RST_CPU and preserving reserved bits.
  ICH gets the single hard-reset write; PIIX retains the two-write sequence.

The Windows 98 Resource Kit, local read-only `build/rskt/wrkc27_2.htm`,
System Configuration troubleshooting options, documents reverting fast
shutdown for incompatible software. It does not prescribe chipset reset
writes; Linux and ACPI are the sources for those sequences. No private
Resource Kit text or physical log is copied into the repository.

## Last screen

Both the live stream and the next boot's replay show LOGON changing from
`ending` to `power`, but there is no corresponding presented power-frame
record. In `lgn_pass()`, session collection sets POWER and the same pass
immediately calls the synchronous kernel power operation; LOGON_UI is then
stopped with the services before it can query and draw that state. The
existing view already says `CiukiOS is restarting...` for POWER/RESTART.

[Microsoft WlxDisplayStatusMessage](https://learn.microsoft.com/en-us/windows/desktop/api/winwlx/nf-winwlx-wlxdisplaystatusmessage)
distinguishes successful display from requesting a message. This is the
existing LOGON subsystem's Windows XP status-screen model, not a Windows 98
reset mechanism. Decision: acknowledge the successfully presented POWER
frame through a private, UI-role-only command bound to the current console.
LOGON waits at most one second, then continues if the UI is unavailable.
Ordinary logoff, the session's save/veto sequence and the kernel power
authority checks remain in their existing paths. No public SDK ABI changes.

## Persistence constraint

`blackbox_checkpoint()` requires interrupts enabled and an operational disk.
The terminal ATA fence refuses subsequent commands, including the emergency
PIO writer. Firmware-owned CMOS bytes were explicitly rejected in the prior
validation. The implementation durably records the selected fallback
order before the fence and distinguish that plan from actual attempts emitted
over serial. Actual method attempts cannot survive a subsequent manual power
off through the existing persistence interfaces. An approved late persistent
store is a lead decision; reopening a fenced disk or allocating CMOS bytes
would change the shutdown/storage contract.

## Verification and qualification

The reset sequence regression fails against the original `reboot.c` (one
pulse instead of the bounded repeated keyboard passes). The updated sequence,
hardware writer fixture, FADT parser, serial entry points, stage parser,
power runtime and terminal/sleep tests pass with UBSan. The sweep Python
suite passes with its existing sanitizer policy. Kernel translation units
also compile with the canonical i686 flags, without linking an image.

The LOGON service and UI assertions pass with the repository's ASan/UBSan
flags. LeakSanitizer cannot attach inside this sandbox (`errno 1`), so these
are blocked sanitizer runs, not green sanitizer suites. UI frame hashes
are checked independently against the 22 unchanged goldens. Exact commands
and final results are in `build/codex/fx-reboot43-report.md`.

Hardware restart success, including both a desktop restart and an update
restart, remains for the lead to qualify. Host tests cannot prove that a
reset write takes effect or that firmware POST finishes. A reset that leaves
the CPU executing advances within finite polling/settle budgets; a CPU that
has already entered firmware or architectural shutdown cannot execute a
software fallback. BIOS/EFI reboot support is not added by this change.
