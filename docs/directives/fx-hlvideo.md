# fx-hlvideo — Half-Life on the Savage: video mode list not loaded, screen glitches, DirectDraw error, crash

Owner 2026-11-17 16:50 on the trial machine (upd6: native Savage DDX modes, Mesa savage for OpenGL, Q3 now playable):
"Half-Life purtroppo non ancora bene: lo schermo glitcha e non carica le modalità video; ha dato errore anche per
DirectDraw dopo un po'". Log: `build/codex/hl-upd6-1650.log` (19853 lines, storage removed). Seen:
`display request=refused ... size=800x600x16 error=-16 ... lease=0 holder=0`, then `mode_path mode=276 path=native-driver
result=0`, `present_lease=grant ... mode=276`, `present_lease=first-frame ... path=copy` (not mesa), `display request=refused ...
error=-1 ... lease=1 holder=24`, leave_vt/return OK, a second grant/revoke, again `refused ... 800x600x16 error=-16`, then
`[win32] crash pid=24 tid=44 code=c0000005 module=hl.exe+00044db2`.
Prior lanes for Half-Life: fx-hlmode, fx-hlrun, fx-hlis5 (docs/validation, docs/directives). Half-Life (GoldSrc 1998/2000)
offers Software / OpenGL / Direct3D renderers; its video options list comes from EnumDisplaySettings and, per renderer,
DirectDraw EnumDisplayModes (software uses DirectDraw full screen with 8/16 bpp surfaces) or the GL driver's modes.
Required:
1. From the log and code, explain each symptom: which renderer the game used, why its mode list is empty or wrong
   (EnumDisplaySettings / DirectDraw EnumDisplayModes answers on the native-DDX path: 640x480/800x600/1024x768 at 16 and 32 bpp
   and 8 bpp where the hardware path supports it), why the 800x600x16 request is refused with EBUSY at lease=0 holder=0,
   why first-frame uses path=copy (glitches), and what the DirectDraw error and the crash at hl.exe+0x44db2 follow from.
2. Fix them in our Win32 layer (ddraw/user32/opengl32/display.c lease rules) the way Windows 98 behaves, so Half-Life lists the
   modes, sets them, runs with the OpenGL renderer on Mesa savage (as Q3 now does) and with the software renderer on DirectDraw
   without glitches, and exits cleanly.
3. Host tests reproducing each failing sequence (fail on old code). Kernel files: run kernel_compile.py. No QEMU, no image
   builds, no commits. Report: build/codex/fx-hlvideo-report.md with the records expected on the trial machine.
