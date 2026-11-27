# fx-q3front — Quake III on the Savage: Mesa front buffer is not the scanout (black screen, sound plays), 16 fps

Trial machine after upd5 (build 7f0764fa9, fx-q3native merged), log `build/codex/q3-upd5-t23.log`:
- Native mode works now: `[display] mode_path mode=274 path=native-driver result=0`, lease granted, `[3d] probe
  phase=mode_ready ... result=0`, `[3d] admission ... hardware=1`.
- `[3d] mesa open width=640 height=480 color=32 depth=24 front=0012d000 back=0025b000 zbuf=00389000 texture=004bf000 ...
  pitch=2560`, `[gl] mesa phase=open result=opened`, `[3d] present method=blit reason=drm-swap`,
  `present_lease=first-frame ... path=mesa`.
- The owner sees a BLACK screen while the game runs (sound OK). Periodic `[3d] mesa frame=600 front=dca10000
  back=dca10000 screen=dca10000 read=0 ...` and `[gl] second ... frames=16`, and the `display-#83` kernel task uses
  ~700 ms of every second.
Hypothesis to verify: the DDX scans out from fbOffset 0 (SavageScreenInit / display start), while our glue placed the
Mesa front buffer at 0x12d000 (after a 640x480x4 region) so the DRM swap blits into memory that is not displayed. In
xf86-video-savage + Mesa savage DRI the front buffer IS the screen framebuffer (SAVAGEDRIRec frontOffset = fbOffset,
backOffset/depthOffset after it; savage_dri.c SAVAGEDRIScreenInit, savage_drm SAVAGE_INIT_BCI frontOffset/frontPitch).
Required:
1. Confirm from code why front=0x12d000 and what the CRTC display start is in the lease (log both), and make the Mesa
   front/back/depth layout the one the upstream DDX/DRI publishes for the mode (front = displayed surface), via the glue
   only (render3d/savage3d_owner/mesa_drm/ddx platform); list any upstream change.
2. Explain the ~700 ms/s display task and the 16 fps (what the display worker does per frame on the mesa path: composites,
   copies, waits) and remove the avoidable work: on a full-screen lease with drm-swap nothing should copy the frame.
3. Host tests reproducing the offset mismatch (fails on old code), render3d/savage/mesa suites relevant cases green.
No QEMU, no image builds, no commits. Report: build/codex/fx-q3front-report.md with the records expected on hardware
(front offset == display start, fps, display task time).
