# Acceptance power callers and VGA capture

Research and implementation decisions for `docs/directives/fx-acc3fix.md` (in git history).

- [QEMU 10.1 VGA source](https://raw.githubusercontent.com/qemu/qemu/v10.1.0/hw/display/vga.c),
  `vga_ioport_read` and `vga_ioport_write`: 3C3h has no handler; unhandled
  reads return zero and writes have no effect. A zero read therefore cannot
  establish that the guest disabled video. Make enable readback an explicit
  private transport capability, false unless the adapter supplies it, and
  preserve the incoming model state otherwise. Test both readable disabled
  video and unavailable readback through capture, aperture access and rendering.
- [Microsoft ExitWindowsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-exitwindowsex)
  distinguishes initiating shutdown from its completion, and describes safe
  manual power-off only after file buffers and processes have stopped. This
  supports checking actual progress rather than inferring it from a request's
  errno. CiukiOS call 73's existing `power.h` contract supplies the precise
  STOPPED/UNCERTAIN distinction: only a successful QUERY with neither bit
  permits retrying EBUSY. STOPPED is terminal with the desktop's safe-off
  diagnostic; UNCERTAIN is terminal and requires reset. A failed QUERY cannot
  prove that the session may resume and is treated conservatively as terminal.
- The local Windows 98 Resource Kit, `build/rskt/wrkc10_1.htm` ("Overview of
  Disks and File Systems", read from the lead checkout), describes the normal
  shutdown sequence and next-boot ScanDisk after an improper shutdown. No
  resource-kit text or media is redistributed here. No memory limits change.

Logon and Setup use a 250 ms retry interval within a five-second window,
only before irreversible progress. Setup's UI retries on its normal tick;
the private libsetup restart route uses its existing clock/sleep seam.
All power seams return negative errno consistently. The acceptance runner may
observe concurrent-sequence refusals but must still see completion before its
existing deadline; native-quiescence and terminal logon failures still fail.

Host verification and any integration limitations are recorded in
`build/codex/fx-acc3fix-report.md`. Guest and hardware validation belong to the lead.
