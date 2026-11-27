# fx-q3lease2 — full-screen 3D app modes on the upstream Savage DDX (regression of fx-integgfx)

Owner report 2026-11-16 23:39 on the trial machine (S3 SuperSavage/IX `5333:8c2e`, 1024x768 TFT panel,
desktop mode 280 = 1024x768x32 set by the upstream Savage DDX at ScreenInit): Quake 3 Arena lags and
runs in a window. Before fx-integgfx the same game ran full screen with hardware 3D.

Evidence (T23 log, `build/codex/q3lease-t23.log`, boot excerpt `build/codex/q3lease-boot.log`):

1. Q3 asks a 640x480x32 lease (mode 274 = 0x112), then 0x111 (273) twice. Each time
   `[display] mode_path mode=27x path=native-driver result=-5`: `savage_display_begin` /
   `publish` / the size check in `display_set_impl` (src/kernel/core/display.c ~line 592-700) return -EIO.
   No line says which step failed. After three failures `strikes>=3` disables the provider.
2. The fourth request goes `path=firmware-vbe` (VESA 0x111 640x480x16, `[vesa]` lines), succeeds, but then
   `[accel] summary accelerated=0 driver=savage reason=framebuffer_absent` and
   `[accel] savage quarantined reason=framebuffer_absent`: 2D/3D acceleration is gone in the leased mode,
   the lease is revoked ~150 ms later (`display restore watchdog ... result=-110`), and Q3 falls back to a
   window on the 1024x768 desktop where every frame is read back (`[3d] runtime ... downloads=`), hence the lag.

## Goal

Q3 (and every Win32/OpenGL full-screen app) gets a full-screen lease at any listed mode (640x480,
800x600, 1024x768; 16 and 32 bpp) on the Savage with hardware 3D, through the upstream DDX path, the way
xf86-video-savage does it on a flat panel (SwitchMode/ModeInit with the panel: `UseBIOS`, BIOS mode
match, panel expansion; see `savage_driver.c` SavageModeInit / SavageSetVESAMode / SavageSwitchMode in the
ported tree under `third_party` and the glue in `src/kernel/drivers/video/s3savage/{platform.c,ddx.c}`).

## Required

1. Find the actual cause of -EIO for the app modes on a 1024x768 panel with the desktop already owned by
   the DDX (likely suspects: `savage_display_supported` refuses while `ddx` is set, so the provider path is
   entered in a state the glue does not expect; `platform_claim`/`platform_borrowed`; the published size
   check against the panel-expanded mode; `platform_alias` extra-framebuffer claim). Reproduce it in a host
   test of the glue (fake services), fix it in the glue, not by changing upstream logic. App modes must use the
   upstream SwitchMode path (`savage_display_set_mode` / LeaveVT-EnterVT model of fx-xddx), never a
   private reimplementation.
2. Every failing step of `savage_display_begin`/`set_timing`/`publish`/`end` logs one durable line
   (`[savage-ddx] step=<name> mode=<id> error=<e>`), so the next hardware log names the step.
3. A firmware-VBE lease (the fallback, and DOS) must not leave the Savage quarantined as
   `framebuffer_absent`: the 2D/3D owner revalidates against the leased framebuffer as it did before
   fx-integgfx (compare with `wt/beta-img54` / commit before the fx-integgfx merge 673473ef4), so a 3D app on a
   firmware mode keeps hardware 3D.
4. A transient native failure must not permanently disable the provider for the session after 3 strikes
   unless the DDX reports a real fault (`SAVAGE_DDX_FAULT`); a clean refusal falls back to firmware VBE
   immediately for that request.
5. Host tests: kernel display/savage glue suites green (`tests/host` relevant suites, frame-limit compile).
   Do not build images or run QEMU. Do not commit. Write a report in `build/codex/fx-q3lease-report.md`
   (cause, files changed, tests run, residual risk).

## Amendment 1 (23:55) — same class: DOS full-screen return hangs the machine

T23 crash at 23:45 (`build/codex/dosreturn-hang.log`, last lines of the boot log before the freeze): Duke Nukem 3D
in VESA 800x600x8 (mode 259 = 0x103 via firmware, `provider=firmware`) full screen, hotkey return to the desktop:
`fullscreen_watchdog ... cause=hotkey`, `guest-revoke`, `vga-capture`, `fullscreen_sr_restore guard=s3`,
`fullscreen_step=desktop-restore result=0` and then nothing: the machine froze (no further log, no watchdog).
Earlier returns in the same session from text mode logged `bios-call` 4F02 0x118, `bios-return` ~614 ms and
`desktop-restored`. The desktop is owned by the upstream Savage DDX (`mode_driver=s3savage`).

6. Make every DOS full-screen enter/return on a DDX-owned desktop follow the fx-xddx model (LeaveVT before the
   firmware/guest owns the CRTC, EnterVT to restore the desktop mode, no firmware 4F02 against a CRTC state the
   DDX still believes it owns), bounded by a deadline with a logged fallback, so a return can never freeze.
   Log each step (`[savage-ddx] step=leave_vt|enter_vt ... error=`). Host-test the sequence (VESA 0x103 guest,
   text-mode guest, repeated enter/return) with the fake services.
