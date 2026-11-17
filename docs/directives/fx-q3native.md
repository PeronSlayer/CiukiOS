# fx-q3native — Quake III on the Savage: native DDX app modes and direct scanout (no per-frame VRAM round trip)

Owner 2026-11-17 11:08 on the trial machine (img55, build 47aafe067, fx-q3lease2 merged): "Quake 3 continua a laggare
ed avere framerate basso". Log of the session: `build/codex/q3-img55-t23.log` (10835 lines, storage removed).

What the log shows:
1. Full screen now works through the fallback: `[savage-ddx] step=screen-init mode=274 error=-22 state=4`,
   `leave_vt error=0`, `mode_path mode=274 path=native-failed-firmware-vbe result=0`, lease granted, `[3d] admission
   ... 640x480 ... hardware=1`. The restore to the desktop mode fails the same way: `step=screen-init mode=280
   error=-22`. At boot the desktop is attached (`mode_driver=s3savage`) without ScreenInit, so ScreenInit has never
   succeeded on this machine (SuperSavage/IX `5333:8c2e`, 1024x768 TFT panel, BIOS answers 014Fh for some listed modes).
2. Every frame is copied through system memory: `[3d] runtime state=release ... scanouts=0 downloads=48
   download_pixels=14745600 uploads=44 upload_pixels=13516800`. Seconds alternate between `game_us=807601` (3711
   syscalls, 13868 faults) and `display_us=525657` with the `display-#89` kernel task at ~586 ms; ops 257.0 and 514.0
   carry ~970/756 ms of kernel time. Uncached VRAM reads over PCI make this the frame-rate limit.

Required (research first: xf86-video-savage 2.3.9 SavageScreenInit/SavageModeInit/SavageSetVESAMode/panel handling,
Mesa 7.x savage DRI swap (savageSwapBuffers / BCI blits or page flip via the DRM `savage_bci` and SAREA), Linux
savage_drm; cite files and versions):
1. Find exactly which check returns -EINVAL in `savage_ddx_screen_init` (src/kernel/drivers/video/s3savage/ddx.c and
   the ported X driver) for 640x480x32 and 1024x768x32 on this panel/BIOS, reproduce it in a host test with this
   BIOS's mode list and panel size, and fix it the way the upstream driver behaves (glue only, list any upstream change).
2. The 3D present path in a full-screen lease (native or firmware-VBE) must put frames on screen without reading VRAM
   back: back buffer in VRAM, swap by BCI blit to the visible framebuffer or by display-start page flip at retrace, as
   the Mesa savage driver does (`scanouts>0`, `downloads=0` per frame). Find why render3d chooses download/upload here
   (render3d_scanout.h, render3d_transport.c, savage3d.c, the lease/scanout eligibility) and fix it for both paths.
3. Logs: one record per lease naming the present method (`[3d] present method=flip|blit|copy reason=...`).
4. Host tests failing on the old code for both items; savage/render3d/display suites green (render3d full run is long:
   run the relevant cases, and say which full suites the lead must run). No QEMU, no image builds, no commits.
   Do not touch dosvm full-screen VESA files (fx-dosvesa2 is working there). Report: build/codex/fx-q3native-report.md
   with the records expected on the trial machine. The lead ships it as an SSH update; the owner retests.
