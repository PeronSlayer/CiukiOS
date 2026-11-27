# Savage fullscreen refusal after desktop revocation

Research checked 2026-10-30 18:53 CET, before implementation. Host evidence
does not qualify the T23 panel.

The supplied capture reaches `desktop-revoke` and immediately returns EIO,
without `native-claim`, `video-claim` or `bios-call`. In this source state the
call between those records is `fbdev_change_begin()`. Its EIO return wraps
`acceleration->stop()`; registry quiescence itself returns EINVAL or EFAULT,
and allocation failure returns ENOMEM. The failing boundary is therefore
the Savage accelerator stop, before any guest mode programming, aperture
mapping or first-frame watchdog. The capture lacks the accelerator's inner
stop result and cannot identify which hardware read or 3D-owner check failed.

An earlier session in the same capture completes mode 13h through
`provider=firmware-video`, then restores the desktop. Native save refuses
CR6B=02 (active LCD), in accordance with the fx-biosvm panel amendment.
That refusal must continue to select firmware; it does not justify admitting
an unqualified native panel sequence.

## Sources and implementation decision

- S3, [Savage4 Registers RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  printed pp. 224–225 and 230–232: command-buffer/engine state and parser
  event tags are separate completion observations. This is a Savage4 manual,
  not independent qualification of SuperSavage register encodings.
- X.Org, [`WaitIdleEmpty4`, `ShadowWait`, `SavageInitStatus`, `SavageGetPanelInfo`](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c):
  SuperSavage shares the Savage4 completion implementation; parser event tags
  follow an idle command. CR6B distinguishes LCD from CRT routing.
- Linux, [`savagefb_set_par_int`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/video/fbdev/savage/savagefb_driver.c):
  wait for the engine before programming a new mode or unlocking registers.
- Owner's driver pack (read-only),
  `Driver/D/A0400/SSAV1014.INF`, DriverVer 01/23/2003, 06.13.10.1290:
  PCI 5333:8C2E, subsystem 01FC:1014, and `PanelCenterExpandMode`.
  This installation metadata supplies no additional register sequence.
- Owner's Windows 98 Resource Kit, `build/rskt/wrkc25_3.htm`, "Running Games":
  managed video memory/port monitoring and ALT+ENTER fullscreen behavior.
  The previous [Warcraft II transport record](t23-war2-fullscreen-2026-10-25.md)
  and [BIOS state-buffer record](fx-biosvm2.md) remain applicable.

Use the existing bounded idle/event proof before the 3D-owner stop check,
while the framebuffer presenter excludes new work. Preserve the BCI disable,
saved-register restoration, resource release and firmware mode sequences.
Report the exact failing stop substep with cached completion/ownership state;
never add speculative register reads after an unproven writer. Preserve the
raw accelerator error at fbdev and commit the failed desktop-revoke outcome
through the existing entry checkpoint before returning windowed.

The missing drain is a host-testable ordering defect. It is a possible
explanation for this capture, not proof that the hardware failed that check.
The new stop diagnostics are required to distinguish a real engine/readback
failure, a 3D-owner refusal and a lease-release failure on the next T23 run.
