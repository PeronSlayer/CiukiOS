# S3 SR08 firmware handoff in DOS full screen

Directive: `docs/directives/fx-cxrevsr08.md`, including the review in
`build/codex/review-sr08.md`. Research checked on 2026-11-23.

## Sources and decision

- [S3 Savage4 register reference RE046-B, section 3, printed page 39](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf#page=43)
  defines SR08 at sequencer index 08h: its low nibble must be 6 to unlock
  extended sequencer access. Use 06h during a firmware continuation.
- [XFree86/X.Org SavageSave and SavageWriteMode](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c)
  save SR08 before unlocking, program the extended sequencer with 06h,
  then restore the saved SR08. The repository's 2.3.9 import agrees
  (`third_party/xf86-video-savage-2.3.9/upstream/src/savage_driver.c`,
  SavageSave at 2310 and SavageWriteMode at 2809/2855).

The existing register-only VBE pin excludes the guest and the display
worker but leaves the armed direct VGA owner's SR08 lock in hardware.
Temporarily unlock SR08 inside that pin and restore the guest's exact SR08
and sequencer index before releasing it, including firmware failures.
Nested calls share the outer pin and must not overwrite its saved values.
Keep the sequencer guard armed and retain its original row snapshot;
register-only queries must not replace the session's recovery state.
Only an armed S3 direct VGA guard needs this handoff.

Entry and guest mode changes call the provider before arming the guard;
mode_begin restores the guard before the provider's mode transaction.
The palette firmware call in linear_palette is confined to VBE linear
owners, whose S3 guard is unarmed. Normal leave already restores the guard
before display_fullscreen_end. Failed entry must do the same at rollback,
whether failure occurs before or after guest-grant or watchdog-armed,
including power inhibition and aperture mapping failure.

## Evidence

The independent S3 register bus tests in
`tests/host/dosvm_t30dosvga_test.inc` exercise a real guest 4F01h query
with guest SR08 values 00h, 06h and 0Ah. The firmware stub sees 06h,
changes the lock and index, and succeeds, returns a BIOS error, or fails
at the transport boundary. Every return restores the original guest
lock/index. Nested and sleeping firmware pins retain the original guard
snapshot. Native S3, other chipsets and windowed VMs retain their policy.

The rollback tests inject vm-park, vga-save, vga-load, VGA readback,
guest-grant and watchdog-armed failures, power inhibition at grant and
watchdog, a missing aperture page table, and a provider restoration error.
The provider stub checks the restored lock, clock/panel rows and disarmed
guard before its restore starts. The tests also check PTEs, ownership,
hold state, error propagation and a successful retry.

`nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm-dosvga`
completed 2,641,633 DOS VGA functional checks, including these regressions
and fx-dosblack. Focused fullscreen, VGA transport, DOS VESA and VBE window
runs also completed their functional checks. Sanitized processes exited
with status 1 at shutdown: LeakSanitizer cannot use ptrace in this sandbox.
Leak detection remained enabled, so this is not sanitizer sign-off.
The VBE protected-mode ROM check and three title-contract tests passed
with status 0. Exact commands, results and the private beta game audit
are in `build/codex/cxrevsr08-report.md` (also under the directive's
`fx-cxrevsr08-report.md` name). The lead must rerun sanitizer checks in a
compatible environment and perform image/hardware validation.
