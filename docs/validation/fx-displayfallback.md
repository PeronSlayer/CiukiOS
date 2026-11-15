# Exclusive display recovery

Research before implementation:

- Owner's Windows 98 Resource Kit, read-only `build/rskt/wrkc24_4.htm`,
  “Correcting Problems with the Display”: reduce resolution/depth, use the
  basic VGA driver when the accelerated display driver cannot operate, and
  report unsupported settings. `wrkc27_3.htm` describes Safe Mode's standard
  VGA display. This is a recovery-policy reference, not evidence that Windows
  98 automatically performs this exact live recovery ladder.
- [VESA VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2012/readings/hardware/vbe3.pdf),
  functions 01h/02h/03h: enumerate and validate supported modes, set through
  firmware and verify readback. VGA access requires VGA compatibility.
- [SeaBIOS 1.16.3 VGA BIOS](https://github.com/coreboot/seabios/blob/rel-1.16.3/vgasrc/vgabios.c#L487-L493),
  `handle_100f`: current mode in AL (D7 is the memory-preservation bit),
  text columns in AH and active display page in BH. Text fallback verifies
  all three before using the existing 80x25 console.
- Microsoft [RestoreDisplayMode](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-restoredisplaymode),
  [IsLost](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-islost)
  and [WM_ACTIVATEAPP](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-activateapp):
  restore the preceding desktop mode, invalidate old surfaces and preserve
  the existing application activation ordering.

Repository inspection: `display_present.c` retained a failed restore tuple but
stopped after three attempts. `fbdev_change_begin` waits for initialization and
stops the accelerator before revoking its framebuffer; firmware checks this
ownership before taking VGA leases. `display_set_impl` could roll back to the
exclusive app's mode after a failed restore. The desktop already relayouts its
windows when the physical display geometry changes.

Decision: keep these ownership checks, perform recovery inside one quiesced
transaction, try the saved desktop through firmware, then inventory-qualified
640x480/800x600 modes in depth order, then verified BIOS text mode. Publish a
versioned recovery status and an explicit Retry operation for the desktop.
Never reclaim quarantined leases or access VGA beside an initializing writer.
A physically nonresponsive writer/firmware cannot be made into a qualified reset
by software policy alone; retain responsive scheduling and bounded retries and
report that limit explicitly instead of claiming unconditional recovery.

Implementation:

- Normal restore retains the shared three-attempt budget and 50/100 ms backoff.
  The last failure enters the firmware recovery ladder. If ownership remains
  unsafe, later recovery is limited to one admission per second after the
  preceding attempt returns; each initialization wait is bounded by both
  elapsed time and 5,000 sleeps. Firmware mode transactions retain their
  existing two-second budget. No screen recovery can bypass admission.
- Recovery can resume a framebuffer whose previous transaction already
  quiesced/released it. It revalidates generation/state after yielding and
  never resumes a quarantined mapping. All safe-mode attempts share the same
  stopped accelerator and reinitialize 2D only when that transaction ends.
- Safe-mode candidates must be linear, present in the copied boot inventory
  and admitted by the monitor filter. Try 32/24/16/15/8 bpp, with 640x480 before
  800x600 at each depth; at most one candidate per geometry/depth. Firmware
  readback, mode decode and framebuffer commit must all succeed.
- VGA text uses the existing serialized BIOS VM, VGA leases and aperture
  cleanup. It checks controller VGA compatibility and verifies mode 3,
  80 columns and active page zero before the console writes text. Firmware
  family quarantine remains binding. The desktop suppresses pixel writes
  and retains the processes and their backing surfaces; F5 retries graphics.
- The safe-mode notice says “The video driver restored a safe display mode.”
  Retry invokes the privileged recovery operation; Close leaves the safe mode
  usable. Existing display relayout issues fresh CONFIGURE records; retained
  application window placement/sizes are scaled into the smaller work area
  and their old surfaces remain available to the compositor until replaced.
  The original desktop mode is preserved for Retry, not written as a new
  user preference. A failed Retry retains grant suspension and the watchdog
  retries without clearing quarantine or invalidating the recovery target.
- The old lease is invalid before any recovery call. Existing lost-surface
  events and application activation ordering are retained. New exclusive
  grants are refused while safe/text/blocked recovery is active.

Evidence and limits: see `build/codex/fx-displayfallback-report.md` for exact
host commands and outcomes. This change does not provide QEMU, hardware,
keyboard-controller or SSH runtime evidence. A permanently unsafe writer or
quarantined video firmware can still prevent every qualified recovery path;
resolving that case requires a device-specific idle/reset proof. Polling never
turns lack of such a proof into permission to write the hardware.
