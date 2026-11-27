# fx-deskaccel — desktop composited through the 2D engine when available (owner 2026-11-18 23:04)

Owner: "moving some windows that contain images still lags; movements must be fluid; when available the desktop must
be rendered entirely in hardware, for fluidity." Windows 98 does this through the display driver: GDI's
screen-to-screen BitBlt, off-screen bitmaps and solid fills go to the accelerator (DIB engine only as fallback).

Driver method (AGENTS.md rule 3, owner mandatory): 2D comes from the X.Org DDX driver. For the Savage this is
xf86-video-savage's EXA path (`src/savage_exa.c`, `savage_accel.c`, `savage_bci.h`; cite the version) on the existing
CiukiOS Savage 2D/BCI ownership (f1-26, f1-88, f1-95, f2-112 records). Port the EXA acceleration hooks as a whole
(PrepareSolid/Solid, PrepareCopy/Copy, UploadToScreen/DownloadFromScreen, the off-screen memory manager), then make the
desktop compositor use them; never a hand-made subset of register writes.

Required:
1. Measure first (host frame harness and the T23 `[3d]`/desktop timing records): per-frame CPU bytes copied and time
   for window drag of a window with a large image, Files thumbnails, desktop wallpaper exposure, scrolling.
2. Window contents and the wallpaper live in video memory (off-screen) when VRAM allows; a window move is a
   screen-to-screen copy plus exposure of the uncovered area from the off-screen wallpaper copy; scrolling is a
   screen-to-screen copy; fills go to the engine; uploads only for changed client pixels. Fallback to the current
   software path, chosen at run time, when there is no accelerator or the engine is quarantined (keep the existing
   hang/timeout detection, rule 1).
3. The same model behind a driver interface usable by the other families (Rage 128, SiS, i810, VESA without accel).
4. Full-drag window movement at the display's refresh rate on the trial machine with a 1024x768 image window, no tearing
   (synchronise with vertical blank as the DDX does), measured.
5. Host tests: an engine model of the EXA operations with pixel results equal to the software path (diagnostic, not a
   gate per rule 1), compositor tests for move/scroll/expose, fallback tests.

Report build/codex/fx-deskaccel-report.md with a before/after table and the exact T23 records to read.
